// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster per-tab link badge / overlay (4 partial files)
// The top-right terminal HUD on every classified tab + its pencil-toggled summary panel
// (TAB_OVERLAY.md). ONE class (AgentTabOverlay) split from the former 3221-line .cpp; all four
// share AgentTabOverlay.Internal.h.
//
// Partial files in this group (★ marks THIS file):
// ★ AgentTabOverlay.cpp          - CORE: ctor/dtor, Initialize/_Detach, ShowActivity (the observe badge), _Refresh (the linked badge), hover/expand, opacities, Autorunner
//   AgentTabOverlay.Internal.h   - shared file-local helpers: StateColor/Glyph/Label, the summary-box renderers, time formatting, launch-CLI + clipboard (anonymous namespace, a per-TU copy)
//   AgentTabOverlay.Actions.cpp  - the hover action row: the folder (Open Path) button, the copy menu, and the shared CopySessionField action
//   AgentTabOverlay.Summary.cpp  - the pencil-toggled summary panel: build/render/load off-thread, the times bar, resize grips, wrap/truncate/previous, JUMP, copy-summary
// ======================================================================================
//
// Agentmaster per-tab link badge / overlay (TAB_OVERLAY.md). CORE: ctor/dtor, Initialize/_Detach, ShowActivity (observe badge), _Refresh (the linked badge), hover/expand, opacities, Autorunner cycle. The action row + the summary panel live in sibling AgentTabOverlay.{Actions,Summary}.cpp TUs.
#include "pch.h"
#include "AgentTabOverlay.h"

#include "AgentCatchLog.h" // AgentLogCaughtException — Rule #18 forensics for the settle-cue re-draw timer
#include "AgentCopyActions.h" // the shared CopySessionField (reused by the Triage Board's Copy submenu)
#include "AgentStatusColors.h" // the ONE shared state->color palette (board / overlay / tab dot)
#include "AgentTipHelpers.h" // AgentSetTip — the Dark-pinned, fast-open, stuck-proof hover tooltip recipe (vs raw ToolTipService)
#include "AgentAutomation.h" // the mode button's AutomationId (E2E_TESTING.md §6.3)
#include "AgentMaster/Scheduler.h" // kAnswersQuestionOk — row 3 marks a queue HELD by the question-guard (DELIVERY.md §8)
#include "AgentMaster/ConnectionLostRestart.h" // AutoRestartErrorLabel / AutoRestartBadgeLine / AutoRestartHoldLine — the automatic restart's row (2026-11-25); AutoRestartBadgeTip + ClassifyAutoRestartError — its tooltip per error kind (2026-11-26)
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/ClaudeSpawn.h" // ResolveClaudeTranscriptPath / BuildClaude|CodexCommandline (row 3 CLI + transcript)
#include "AgentMaster/ProcessInspect.h" // ReadProcessCommandLine / ReadConversationText / Codex rollout resolve (row 3)
#include "AgentMaster/Persistence.h" // LoadAppSettings (skipPermissions, for the would-use CLI builder)
#include "AgentMaster/Engine.h" // SharedEngine (claudeExePath / codexExePath, for the real launch CLI)

#include <winrt/Windows.UI.h> // Color / ColorHelper / Colors
#include <winrt/Windows.UI.Core.h> // CoreWindow / CoreCursor (summary-panel resize-grip cursors)
#include <winrt/Windows.UI.Text.h> // FontWeights
#include <winrt/Windows.UI.Xaml.Documents.h> // Run / Inlines
#include <winrt/Windows.UI.Xaml.Input.h> // PointerRoutedEventArgs
#include <winrt/Windows.UI.Xaml.Media.h> // SolidColorBrush / FontFamily
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h> // FlyoutBase (Button.Flyout)
#include <winrt/Windows.ApplicationModel.DataTransfer.h> // Clipboard / DataPackage (row 3 copy)

#include <shellapi.h> // ShellExecuteExW (row 3 folder button)
#include <mmsystem.h> // PlaySoundW (row 3 copy/open confirmation chime)
#pragma comment(lib, "winmm.lib")

#include <algorithm> // std::clamp / std::min (summary-panel size fractions)
#include <cmath> // NAN (summary-panel "auto" size sentinel on drag release)
#include <chrono> // DispatcherTimer interval (summary times-line ticker)
#include <string>
#include <unordered_set> // summary file-list de-dup (Edited/Created take over Read)
#include <vector>

using namespace winrt::Windows::Foundation;
// Narrow using-DECLARATIONS for the color helpers: a `using namespace winrt::Windows::UI;` would
// also pull the nested `Text` namespace into scope and clash with the Text() helpers (see the
// AgentManagerContent gotcha / CLAUDE.md).
using winrt::Windows::UI::Color;
using winrt::Windows::UI::ColorHelper;
using winrt::Windows::UI::Core::CoreCursorType; // summary-panel resize-grip cursors
using namespace winrt::Windows::UI::Text; // FontWeights
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Documents; // Run / Inlines
using namespace winrt::Windows::UI::Xaml::Input; // PointerRoutedEventArgs
using namespace winrt::Windows::UI::Xaml::Media; // brushes
using namespace winrt::Windows::System; // DispatcherQueue
using namespace Agentmaster;
#include "AgentTabOverlay.Internal.h" // the shared file-local helpers (StateColor/renderers/CLI/...)

namespace winrt::TerminalApp::implementation
{
    AgentTabOverlay::AgentTabOverlay()
    {
        _dispatcher = DispatcherQueue::GetForCurrentThread();
        _BuildBadgeElements();
    }

    // Agentmaster (UI_THREAD.md §20i item 6): the side panel's SUMMARY-ONLY overlay — no badge element is made, so every badge
    // member stays null and every badge path either null-checks it or is never reached (Initialize skips the badge builders,
    // _Refresh refreshes only the summary).
    AgentTabOverlay::AgentTabOverlay(SummaryOnly)
    {
        _dispatcher = DispatcherQueue::GetForCurrentThread();
        _summaryOnly = true;
    }

    void AgentTabOverlay::_BuildBadgeElements()
    {
        // Row 1: a horizontal strip of DISCRETE parts (model · status · actions · Autorunner[button] ·
        // queue · link) so every part can carry its OWN tooltip and the Autorunner part can be a clickable
        // button. _EnsureBadgeRowParts (a linked badge, once: its kept parts, TAB_OVERLAY.md §13m) / ShowActivity (an observe
        // badge) fill _row1.Children(); right-aligned so the badge hugs the right edge.
        _row1 = StackPanel{};
        _row1.Orientation(Orientation::Horizontal);
        _row1.HorizontalAlignment(HorizontalAlignment::Right);

        // Row 2 label: "<root workdir folder>/<branch>" — secondary (smaller + dimmer), width-capped +
        // ellipsized so a long branch path can't balloon the HUD. Collapsed until _Refresh() fills it;
        // stays collapsed on the registry-less observe badge (no session). (The action buttons used to sit
        // to its left in row 2; they now live in row 1, right after the status block.)
        _subline = TextBlock{};
        _subline.FontSize(11);
        _subline.Foreground(Fill(0xFF, 0xB0, 0xB0, 0xB0));
        _subline.IsTextSelectionEnabled(false);
        _subline.TextWrapping(TextWrapping::NoWrap);
        _subline.TextTrimming(TextTrimming::CharacterEllipsis);
        _subline.VerticalAlignment(VerticalAlignment::Center);
        _subline.MaxWidth(380);
        _subline.Visibility(Visibility::Collapsed);

        // Row 2: just the "<root workdir folder>/<branch>" label, right-aligned so it hugs the right edge.
        // (The action buttons used to live here at index 0; they now sit in ROW 1, immediately after the
        // status block — see _BuildActionsRow / _Refresh.)
        _row2 = StackPanel{};
        _row2.Orientation(Orientation::Horizontal);
        _row2.HorizontalAlignment(HorizontalAlignment::Right);
        _row2.Margin(ThicknessHelper::FromLengths(0, 1, 0, 0)); // a 1px gap below row 1
        _row2.Children().Append(_subline);

        // Row 3: a preview of the NEXT queued prompt waiting to be sent (hourglass + the prompt's first
        // line, ≤300 chars). Filled by _Refresh for a LINKED session with a Pending prompt; collapsed
        // otherwise (and on observe badges, which never run _Refresh). WRAPS (so up to 300 chars can show
        // without a giant single line) but is width-capped so it can't span the terminal; right-aligned so
        // the badge stays right-anchored. The default Foreground is the text colour — the hourglass Run
        // overrides itself to amber in _Refresh.
        _promptLine = TextBlock{};
        _promptLine.FontSize(11);
        _promptLine.Foreground(Fill(0xFF, 0xC8, 0xC8, 0xC8)); // light gray (secondary; the hourglass run is amber)
        _promptLine.IsTextSelectionEnabled(false);
        _promptLine.TextWrapping(TextWrapping::Wrap);
        _promptLine.HorizontalAlignment(HorizontalAlignment::Right);
        _promptLine.MaxWidth(420);
        _promptLine.Margin(ThicknessHelper::FromLengths(0, 1, 0, 0)); // a 1px gap below row 2
        _promptLine.Visibility(Visibility::Collapsed);

        // Agentmaster (HOOKS.md "Connection lost mid-response — the automatic restart"; the user's pick of 2026-11-25, "Tab badge
        // countdown"): the RESTART ROW, between row 2 and the queued-prompt preview — shown only while the hosting window plans an
        // automatic restart of this session ("⟳ restarts by itself in 4:26 · try 2 · Overloaded (529)", or why it is held), so a
        // session that waits for its restart no longer looks stuck (this morning's bd8f5806 sat 4½ minutes on "API Error:
        // Overloaded" with its second restart already planned). Its buttons are added by _BuildRestartRow for a linked session.
        _restartText = TextBlock{};
        _restartText.FontSize(11);
        _restartText.Foreground(Fill(0xFF, 0xFF, 0xC8, 0xD0)); // a soft rose: the Error family, calmer than the crimson dot (it is being handled)
        _restartText.IsTextSelectionEnabled(false);
        _restartText.TextWrapping(TextWrapping::NoWrap);
        _restartText.TextTrimming(TextTrimming::CharacterEllipsis);
        _restartText.MaxWidth(420);
        _restartText.VerticalAlignment(VerticalAlignment::Center);
        _restartRow = StackPanel{};
        _restartRow.Orientation(Orientation::Horizontal);
        _restartRow.HorizontalAlignment(HorizontalAlignment::Right);
        _restartRow.Margin(ThicknessHelper::FromLengths(0, 1, 0, 0)); // a 1px gap below row 2
        _restartRow.Children().Append(_restartText);
        _restartRow.Visibility(Visibility::Collapsed);

        _stack = StackPanel{};
        _stack.Orientation(Orientation::Vertical);
        _stack.Children().Append(_row1);
        _stack.Children().Append(_row2);
        _stack.Children().Append(_restartRow); // the automatic restart's plan (collapsed without one)
        _stack.Children().Append(_promptLine); // row 3: the next-queued-prompt preview

        _root = Border{};
        // Dark, but FULLY OPAQUE: the badge's see-through-ness is owned SOLELY by _root.Opacity (the
        // GLOBAL "Overlay opacity" setting — tabOverlayRestOpacity/Hover, applied via SetOverlayOpacities).
        // A translucent background brush here (was 0xCC) would multiply with that Opacity, so the setting
        // could never reach a truly opaque badge — at "100%" the badge still showed the terminal through
        // its 80%-alpha fill. Opaque background => perceived opacity == the setting (100% = solid; the
        // dark #202020 still gives text contrast, and the default rest 0.50 keeps it translucent by default).
        _root.Background(Fill(0xFF, 0x20, 0x20, 0x20));
        _root.BorderBrush(Fill(0x40, 0xFF, 0xFF, 0xFF));
        _root.BorderThickness(ThicknessHelper::FromUniformLength(1));
        _root.CornerRadius(CornerRadiusHelper::FromUniformRadius(4));
        _root.Padding(ThicknessHelper::FromLengths(7, 2, 7, 2));
        _root.Opacity(_restOpacity); // dim at rest; brightens to _hoverOpacity on hover (the chosen interaction)
        _root.Child(_stack);

        // Hover handlers are wired in _WireHover() (from Initialize / first ShowActivity), NOT here:
        // they capture get_weak() so they can also reveal row 3 + honor the pinned (menu-open) state,
        // and get_weak() is only valid once the object is fully constructed + ref-counted.
    }

    // See AgentTabOverlay.h (TAB_OVERLAY.md §13m). Every look below is what the per-repaint rebuild gave each part (sizes,
    // colors, paddings, tooltips, the mode button's handlers and id), so a badge reads exactly as before; only the elements
    // stay. Runs from _Refresh, after its registry read: the mode button's click captures get_weak(), valid only once the
    // overlay is fully constructed.
    void AgentTabOverlay::_EnsureBadgeRowParts()
    {
        if (_row1Status)
        {
            // An _actions made AFTER the parts (no caller does that today: Initialize builds it before the first repaint)
            // still takes its place right after the status, where the old per-repaint append put it.
            if (_actions && !_actionsPlaced)
            {
                uint32_t at = 0;
                if (_row1.Children().IndexOf(_row1Status, at))
                {
                    _row1.Children().InsertAt(at + 1, _actions);
                    _actionsPlaced = true;
                }
            }
            return;
        }
        if (!_row1 || !_promptLine)
        {
            return; // no badge (a summary-only overlay never calls this; the check keeps a future caller safe)
        }
        const auto fg = Fill(0xFF, 0xEC, 0xEC, 0xEC);
        const std::wstring sepText = std::wstring{ L"  " } + kDot + L"  ";
        // One row-1 text part in the strip's look (12 px, no selection, one line, centered on the row), COLLAPSED until a
        // repaint gives it something to show.
        //   brush   — its text color.
        //   returns — the part, not yet in the strip.
        //   throws  — what XAML element creation throws (winrt::hresult_error, std::bad_alloc).
        const auto makeText = [](const SolidColorBrush& brush) {
            TextBlock tb{};
            tb.FontSize(12);
            tb.IsTextSelectionEnabled(false);
            tb.TextWrapping(TextWrapping::NoWrap);
            tb.VerticalAlignment(VerticalAlignment::Center);
            tb.Foreground(brush);
            tb.Visibility(Visibility::Collapsed);
            return tb;
        };
        // A tooltip-less separator ("  ·  ") in the label color, so the discrete parts still read as one line; collapsed
        // like the part it leads.
        //   returns — the separator. throws — as makeText.
        const auto makeSep = [&]() {
            auto tb = makeText(fg);
            tb.Text(winrt::hstring{ sepText });
            return tb;
        };

        // The current model, LEFT of the status: dimmer (metadata), its 2-px right padding the only separation from the
        // status (no · dot); collapsed until the session has a model to tell (a never-prompted bare launch has none).
        _row1Model = makeText(Fill(0xFF, 0xC8, 0xC8, 0xC8));
        _row1Model.Padding(ThicknessHelper::FromLengths(0, 0, 2.0, 0));
        AgentSetTip(_row1Model, winrt::hstring{
            L"Model \x2014 what this session's last reply actually ran on (read from the\n"
            L"transcript; a /model switch shows here on its next reply)." });

        // The status: the colored state glyph + its label, one tooltip for the pair; always shown (no Foreground of its own:
        // both runs carry theirs).
        _row1Status = TextBlock{};
        _row1Status.FontSize(12);
        _row1Status.IsTextSelectionEnabled(false);
        _row1Status.TextWrapping(TextWrapping::NoWrap);
        _row1Status.VerticalAlignment(VerticalAlignment::Center);
        _row1StatusGlyph = Run{};
        _row1StatusGlyph.FontWeight(FontWeights::SemiBold());
        _row1Status.Inlines().Append(_row1StatusGlyph);
        _row1StatusLabel = Run{};
        _row1StatusLabel.Foreground(fg);
        _row1Status.Inlines().Append(_row1StatusLabel);
        AgentSetTip(_row1Status, winrt::hstring{
            L"Live session status, colour-matched to the Triage Board\n"
            L"(running / waiting / needs-approval / error / done / idle)." });

        // The Prompt Queue Runner button and its separator, always shown. The words and the color are _Refresh's; the
        // tooltip too, since it leads with the global pause while that is on.
        _row1ModeSep = makeSep();
        _row1ModeSep.Visibility(Visibility::Visible);
        {
            Button b{};
            b.Background(Fill(0x00, 0, 0, 0)); // transparent — still hit-testable; the template gives a hover highlight ("appears clickable")
            b.BorderThickness(ThicknessHelper::FromUniformLength(0));
            b.Padding(ThicknessHelper::FromLengths(2, 0, 2, 0));
            b.MinWidth(0);
            b.MinHeight(0);
            b.IsTabStop(false); // never pull keyboard focus off the ConPTY
            b.VerticalAlignment(VerticalAlignment::Center);
            b.VerticalContentAlignment(VerticalAlignment::Center);
            _row1ModeText = TextBlock{};
            _row1ModeText.FontSize(12);
            _row1ModeText.VerticalAlignment(VerticalAlignment::Center);
            // Two runs ALWAYS: the mode words (no color of their own: the TextBlock's mode color) and the global pause's
            // " (Off globally)" in the Paused gray, empty while the pause is off. The plain badge rendered its words through
            // the Text property; one Run holding the same words draws the same glyphs, and the button's accessible name (the
            // TextBlock's text, the runs joined) is the same words — so the badge needs no Text/Inlines switch when the pause
            // flips (mixing the two would lean on how they interact, which nothing in this file relies on).
            _row1ModeCurrent = Run{};
            _row1ModeText.Inlines().Append(_row1ModeCurrent);
            _row1ModeOffGlobally = Run{};
            _row1ModeOffGlobally.Foreground(Fill(0xFF, 0xB0, 0xB0, 0xB0)); // the Paused gray: the runner is off, whatever color the mode word wears
            _row1ModeText.Inlines().Append(_row1ModeOffGlobally);
            // CLICK-THROUGH the label so a click on the text (not just the button background) still cycles the mode: the
            // on-top TextBlock would otherwise catch the glyph-area pointer without driving the ButtonBase click. The button
            // keeps hover + tooltip (AgentSetTip is on the button).
            _row1ModeText.IsHitTestVisible(false);
            b.Content(_row1ModeText);
            // Agentmaster (accessibility, E2E_TESTING.md §6.3): the button's text (the mode, "(Off globally)" while the global
            // pause is on) is its name already; the id lets a test find one tab's mode button among many.
            AgentSetAutomationId(b, AgentAutomationIdFor(L"am.badge.", _sessionId) + L".mode");
            const auto weak = get_weak();
            b.Click([weak](const IInspectable&, const RoutedEventArgs&) {
                if (auto self = weak.get())
                {
                    self->_CycleAutorunner();
                }
            });
            // "appear clickable on hover": a hand cursor over the button (the Button template adds the background
            // highlight). Restore the arrow on exit. CoreWindow drives the cursor (no per-element cursor in this XAML
            // projection — same approach as the summary-panel grips).
            b.PointerEntered([](const IInspectable&, const PointerRoutedEventArgs&) { ApplyCursor(CoreCursorType::Hand); });
            b.PointerExited([](const IInspectable&, const PointerRoutedEventArgs&) { ApplyCursor(CoreCursorType::Arrow); });
            _row1Mode = b;
        }

        // The queued count and the link state, each behind its own separator; collapsed until there is something to say.
        _row1QueueSep = makeSep();
        _row1Queue = makeText(fg);
        AgentSetTip(_row1Queue, winrt::hstring{ L"Prompts queued and waiting to be sent (Pending)." });
        _row1LinkSep = makeSep();
        _row1Link = makeText(fg);
        AgentSetTip(_row1Link, winrt::hstring{
            L"Link state \x2014 Agentmaster cannot drive this session.\n"
            L"observe: read-only (hosted elsewhere). unlinked: not bound." });

        // The strip in its fixed order. The Clear is the old rebuild's first step, kept as a belt: a linked badge's row 1
        // holds nothing before this (only ShowActivity fills a row 1 otherwise, and only on an observe badge).
        const auto children = _row1.Children();
        children.Clear();
        children.Append(_row1Model);
        children.Append(_row1Status);
        if (_actions)
        {
            children.Append(_actions); // the folder / mail / copy / pencil cluster, right after the status (§13d)
            _actionsPlaced = true;
        }
        children.Append(_row1ModeSep);
        children.Append(_row1Mode);
        children.Append(_row1QueueSep);
        children.Append(_row1Queue);
        children.Append(_row1LinkSep);
        children.Append(_row1Link);

        // Row 3's runs: the hold cue (empty until a hold), the goldenrod hourglass ("queued / pending", matching row 1's
        // ⏳N), and the preview, which takes the TextBlock's light gray.
        _promptCue = Run{};
        _promptLine.Inlines().Append(_promptCue);
        _promptGlass = Run{};
        _promptGlass.Text(winrt::hstring{ std::wstring{ kHourglass } + L" " });
        _promptGlass.Foreground(Fill(0xFF, 0xDA, 0xA5, 0x20)); // goldenrod
        _promptLine.Inlines().Append(_promptGlass);
        _promptText = Run{};
        _promptLine.Inlines().Append(_promptText);
    }

    AgentTabOverlay::~AgentTabOverlay()
    {
        _Detach();
    }

    void AgentTabOverlay::_Detach()
    {
        if (_registry && _observerToken)
        {
            _registry->RemoveObserver(_observerToken);
            _observerToken = 0;
        }
    }

    // See AgentTabOverlay.h. The body is Initialize's former observer block, unchanged, so a rebind (RebindSummary) registers
    // exactly what the first bind did.
    void AgentTabOverlay::_AttachObserver()
    {
        if (!_registry)
        {
            return;
        }
        auto weak = get_weak();
        auto disp = _dispatcher;
        const std::wstring id = _sessionId;
        // Id-filtered observer marshaled to THIS UI thread; self-detached in the dtor (Rule #10).
        _observerToken = _registry->AddObserver([weak, disp, id](const SessionInfo& s, HookEvent) {
            if (s.id != id)
            {
                return;
            }
            if (disp)
            {
                disp.TryEnqueue([weak]() {
                    if (auto self = weak.get())
                    {
                        self->_Refresh();
                    }
                });
            }
        });
    }

    void AgentTabOverlay::Initialize(const std::wstring& sessionId, std::shared_ptr<::Agentmaster::SessionRegistry> registry)
    {
        _sessionId = sessionId;
        _registry = std::move(registry);
        if (!_dispatcher)
        {
            _dispatcher = DispatcherQueue::GetForCurrentThread();
        }
        _AttachObserver(); // id-filtered, marshaled to THIS UI thread; self-detached in the dtor (Rule #10)
        // Agentmaster (UI_THREAD.md §20i item 6): a SUMMARY-ONLY overlay (the side panel's) has no badge, so none of the
        // badge's builders run — no hover wiring, no action buttons and copy menu, no restart row.
        if (!_summaryOnly)
        {
            _WireHover(); // pointer-over brighten (opacity)
            _BuildActionsRow(); // row-2 actions: folder + copy menu + pencil (linked sessions only), left of the dir/branch label
            _BuildRestartRow(); // the automatic restart row's ⟳ Restart now / ✕ Stop (linked sessions only; the row shows only with a plan)
        }
        _BuildSummaryPanel(); // the 2nd slot (summary panel), collapsed until the pencil toggles it on
        // No single line-wide tooltip here: _Refresh builds row 1 as DISCRETE parts, each with its OWN
        // concise tooltip (status / model·effort / Autorunner / queue / link); the row-2 label + action
        // buttons carry theirs too.
        _Refresh();
    }

    void AgentTabOverlay::ShowActivity(const std::wstring& kind)
    {
        // A tab the observer classified but that is NOT a linked Claude session: a shell ("pwsh" /
        // "cmd"), a never-prompted claude ("claude", no transcript id yet, §11d), or codex. Registry-
        // LESS static badge (no id to observe). The real Initialize()-bound overlay replaces this whole
        // element once a claude resolves its conversation id (first prompt).
        _pending = true;
        _sessionId.clear();
        if (!_dispatcher)
        {
            _dispatcher = DispatcherQueue::GetForCurrentThread();
        }
        _WireHover(); // observe badges still brighten on hover (no actions — that's linked-only)
        if (!_row1 || !_root)
        {
            return;
        }
        if (kind == _lastActivitySig)
        {
            return; // unchanged -> no XAML churn (this runs every probe tick)
        }
        _lastActivitySig = kind;
        _root.Visibility(Visibility::Visible);
        // An observe badge is ONE logical statement ("○ <kind> · unlinked"), so it stays a single
        // TextBlock with one tooltip (unlike the linked badge's per-part row-1 strip built in _Refresh).
        _row1.Children().Clear();
        TextBlock tb{};
        tb.FontSize(12);
        tb.IsTextSelectionEnabled(false);
        tb.TextWrapping(TextWrapping::NoWrap);
        tb.VerticalAlignment(VerticalAlignment::Center);
        Run glyph{};
        glyph.Text(winrt::hstring{ L"\x25CB" }); // ○ gray — observed, but not a linked session
        glyph.Foreground(Fill(0xFF, 0x9E, 0x9E, 0x9E)); // gray
        glyph.FontWeight(FontWeights::SemiBold());
        tb.Inlines().Append(glyph);
        Run text{};
        text.Text(winrt::hstring{ std::wstring{ L" " } + kind + L"  " + kDot + L"  unlinked" });
        tb.Inlines().Append(text);
        AgentSetTip(tb, winrt::hstring{
            L"Observed by Agentmaster, not a linked session. A claude links on its first prompt;\n"
            L"shells (pwsh/cmd) and external codex stay observe-only here." });
        _row1.Children().Append(tb);
    }

    void AgentTabOverlay::_Refresh(bool updateSummary)
    {
        if (_pending)
        {
            return; // a pending badge is static — it has no registry session to refresh from
        }
        if (_summaryOnly)
        {
            // Agentmaster (UI_THREAD.md §20i item 6): the side panel's summary-only overlay has no badge — every notify of its
            // session used to rebuild a never-mounted row 1 (a dozen XAML elements) before the summary. Now a notify refreshes
            // only the summary, and while the panel is Unseen not even that: no registry copy (the move back into view
            // catches up). A cause that cannot change the summary (updateSummary false) has nothing left to do.
            if (!updateSummary || !_registry || _sessionId.empty() || _summaryView == ::Agentmaster::SummaryView::Unseen)
            {
                return;
            }
            if (const auto info = _registry->Get(_sessionId))
            {
                _UpdateSummary(*info);
            }
            return; // an id the registry no longer knows keeps the last summary shown (a badge would collapse its rows)
        }
        if (!_row1 || !_registry)
        {
            return;
        }
        const auto info = _registry->Get(_sessionId);
        if (!info)
        {
            if (_root)
            {
                _root.Visibility(Visibility::Collapsed);
            }
            return;
        }
        if (_root)
        {
            _root.Visibility(Visibility::Visible);
        }
        const auto& s = *info;

        int pending = 0;
        for (const auto& p : s.queue)
        {
            if (p.status == PromptStatus::Pending)
            {
                ++pending;
            }
        }

        const bool bound = _registry->HasInjector(_sessionId);
        // Link state is surfaced ONLY when NOT linked (observe / unlinked). When linked (bound) the badge
        // shows NOTHING for link state — a managed tab's badge being present already implies the link, so
        // only the abnormal states are worth calling out.
        const std::wstring link = s.external ? std::wstring{ L"observe" } : std::wstring{ L"unlinked" };

        // Row 1: DISCRETE, individually-tooltipped parts — model · status · actions · Prompt Queue Runner[button] · queue ·
        // link — with tooltip-less separators ("  ·  ") so the strip reads as one line.
        // Agentmaster (TAB_OVERLAY.md §13m, the owner's pick "Edit the rows in place", 2026-12-04): the parts are KEPT
        // (_EnsureBadgeRowParts builds them once, in that order, with their tooltips and the mode button's handlers) and a
        // repaint writes only the values that moved (_shown). Until then every repaint cleared the strip and built 7 to 11
        // new elements — a measured TextBlock keeps ~17 KB of DirectWrite state, and every element made or torn down walks
        // XAML's event table (CLAUDE.md's gotchas "Per-tab XAML is multiplied by ~700", "XAML's event table is 32 linked
        // lists") — on every update of the session, on tabs nobody looked at too.
        _EnsureBadgeRowParts();

        // Agentmaster (current-model adornment): the CURRENT model, LEFT of the status indicator —
        // the transcript truth (SessionDisplayModel: what the session's last reply actually ran on,
        // scanner-fed SessionInfo.currentModel, so a mid-session /model switch shows on its next
        // reply; falls back to the launch-request `model`, also where a managed Codex's rollout model
        // lives), shortened for the HUD (ShortModelName: "fable-5" / "opus-4.6"; a Codex id passes
        // through verbatim). Dimmer than the status so it reads as metadata; hidden until known (a
        // never-prompted bare launch has no model to tell).
        if (_row1Model)
        {
            const std::wstring shortModel = ShortModelName(SessionDisplayModel(s), ParseModelFamilies(_modelFamiliesCsv));
            if (shortModel != _shown.model)
            {
                if (!shortModel.empty())
                {
                    _row1Model.Text(winrt::hstring{ shortModel });
                }
                // A model that goes away keeps its last text under the collapse: nothing draws or names a collapsed part.
                _row1Model.Visibility(shortModel.empty() ? Visibility::Collapsed : Visibility::Visible);
                _shown.model = shortModel;
            }
        }

        // Status: the colored state glyph + its label (one tooltip for the pair, set at build).
        if (_row1Status && static_cast<int>(s.state) != _shown.state)
        {
            _row1StatusGlyph.Text(winrt::hstring{ StateGlyph(s.state) });
            _row1StatusGlyph.Foreground(SolidColorBrush{ StateColor(s.state) });
            _row1StatusLabel.Text(winrt::hstring{ std::wstring{ L" " } + StateLabel(s.state) });
            _shown.state = static_cast<int>(s.state);
        }

        // Action buttons (folder / copy menu / pencil) sit immediately AFTER the status block, so the strip
        // reads status (leftmost) -> actions -> autorunner · queue · link. Built once by _BuildActionsRow
        // (a LINKED session only) and placed once by _EnsureBadgeRowParts.
        if (_actions)
        {
            // Enable the MAIL button (if built) only while an unsent draft exists, so it never
            // silently no-ops on an empty box — mirrors the "3 dots" (PENDING_INPUT.md §8).
            _RefreshQueueButtonEnabled(s);
        }

        // Prompt Queue Runner mode — in EVERY build since 2026-10-09 (until then the runner, under its old
        // name Tests Autorunner, was gated to the AgentmasterDev package or Debug Mode, and an ordinary
        // release tab's badge carried no runner control; see Engine.cpp). A CLICKABLE button that flips
        // Paused <-> Auto, colored by mode (gray Paused / green Auto) to match the Triage Board's
        // language. Its separator is always shown (_EnsureBadgeRowParts).
        if (_row1Mode)
        {
            const auto mode = s.autorunner.mode;
            // Agentmaster (DELIVERY.md §14, §22): an Off the runner went into by ITSELF never looks like one the
            // user chose. A pause that ends by itself (the user pressed Esc: until their next message; the session
            // stopped on an error: until it works again) reads "Paused -> Auto" in the color of the mode that comes
            // back. The one that waits for the user (a queued prompt did not arrive) reads "Paused" in the
            // goldenrod every surface uses for "waits for you" — it stood in the quiet gray of a choice until
            // 2026-12-25, and a queue behind it stayed unsent for hours before anybody looked.
            const auto pauseCause = ::Agentmaster::WhyRunnerPaused(s.autorunner);
            const auto comesBackAs = ::Agentmaster::RunnerComesBackAs(s.autorunner);
            const bool comesBack = comesBackAs != AutorunnerMode::Off;
            const auto colorMode = comesBack ? comesBackAs : mode;
            const uint32_t modeArgb = colorMode == AutorunnerMode::Full                          ? 0xFF3CB371u : // MediumSeaGreen (Auto)
                                      pauseCause == ::Agentmaster::RunnerPauseCause::Undelivered ? 0xFFDAA520u : // Goldenrod (Paused, waits for you)
                                                                                                   0xFFB0B0B0u; // gray (Paused)
            if (modeArgb != _shown.modeArgb)
            {
                _row1ModeText.Foreground(Fill(static_cast<uint8_t>(modeArgb >> 24), static_cast<uint8_t>(modeArgb >> 16), static_cast<uint8_t>(modeArgb >> 8), static_cast<uint8_t>(modeArgb)));
                _shown.modeArgb = modeArgb;
            }
            // "Paused -> Auto" for a pause that ends by itself (both words from the one display-name table).
            const std::wstring currentModeText = comesBack ? std::wstring{ ModeLabel(AutorunnerMode::Off) } + L" \x2192 " + ModeLabel(comesBackAs) :
                                                             std::wstring{ ModeLabel(mode) };
            if (currentModeText != _shown.modeText)
            {
                _row1ModeCurrent.Text(winrt::hstring{ currentModeText });
                _shown.modeText = currentModeText;
            }
            // Agentmaster (the GLOBAL PAUSE on the badge — DELIVERY.md §17.3): "<current> (Off globally)".
            // The Agent Manager toolbar's Pause holds EVERY session's automatic send, whatever the
            // session's own mode says, and until 2026-10-09 the badge could not show it: a tab read
            // a green "Auto" while nothing would ever go out. The session's own mode stays the first
            // word, in its own color — it is kept during the pause, the click still switches
            // it, and it is what applies again after a resume — and the reason follows in the Paused
            // gray, so the pair reads "this is set to Auto, but the runner is off for everyone".
            // The suffix is its own run (built gray), emptied while the pause is off.
            const int offGlobally = _globalPauseShown ? 1 : 0;
            if (offGlobally != _shown.offGlobally || static_cast<int>(pauseCause) != _shown.pauseCause)
            {
                _row1ModeOffGlobally.Text(_globalPauseShown ? winrt::hstring{ kOffGloballySuffix } : winrt::hstring{});
                // The tooltip LEADS with the global pause while it is on: it is the reason nothing goes out,
                // and the lines about this session's own mode stay true underneath it.
                std::wstring modeTip;
                if (_globalPauseShown)
                {
                    modeTip = L"Off globally \x2014 the Prompt Queue Runner is paused for EVERY session (the Agent Manager\n"
                              L"toolbar; its button now reads \"Resume Prompt Queue Runner\"). Nothing is sent on its\n"
                              L"own until it is resumed there. Send now (Agent Manager) still works. This session's\n"
                              L"own mode is kept, and you can still switch it here.\n\n";
                }
                // Then this session's own reason, when the engine paused it: the question a "Paused" the user did
                // not choose raises (DELIVERY.md §22).
                if (pauseCause != ::Agentmaster::RunnerPauseCause::None)
                {
                    modeTip += ::Agentmaster::RunnerPauseReason(s.autorunner);
                    modeTip += L"\n\n";
                }
                modeTip += L"Prompt Queue Runner \x2014 click to switch between Paused and Auto.\n"
                           L"Paused: nothing is sent on its own; the queue waits for you.\n"
                           L"Auto: the next queued prompt goes out by itself once the session is ready.\n"
                           L"Interrupting a turn (Esc) pauses it until your next message, an error in the\n"
                           L"session until it works again; then it returns to Auto by itself (\"Paused \x2192 Auto\").\n"
                           L"Setting the mode yourself cancels that.";
                AgentSetTip(_row1Mode, winrt::hstring{ modeTip });
                _shown.offGlobally = offGlobally;
                _shown.pauseCause = static_cast<int>(pauseCause);
            }
        }

        // queued (Pending) count — ⏳N. Shown in every build, whenever something is queued.
        if (_row1Queue && pending != _shown.pending)
        {
            if (pending > 0)
            {
                _row1Queue.Text(winrt::hstring{ std::wstring{ kHourglass } + std::to_wstring(pending) });
            }
            // A count that drops to 0 keeps its last text under the collapse (nothing draws or names a collapsed part).
            const auto shown = pending > 0 ? Visibility::Visible : Visibility::Collapsed;
            _row1QueueSep.Visibility(shown);
            _row1Queue.Visibility(shown);
            _shown.pending = pending;
        }

        // link state — surfaced ONLY when NOT linked (observe / unlinked); a linked session shows nothing.
        if (_row1Link)
        {
            const int linkShown = bound ? 0 : (s.external ? 1 : 2);
            if (linkShown != _shown.link)
            {
                if (!bound)
                {
                    _row1Link.Text(winrt::hstring{ link });
                }
                const auto shown = bound ? Visibility::Collapsed : Visibility::Visible;
                _row1LinkSep.Visibility(shown);
                _row1Link.Visibility(shown);
                _shown.link = linkShown;
            }
        }

        // Row 2: "<root workdir folder>/<branch>" — the leaf of the session's working dir joined with
        // its git branch (e.g. C:/folder/myworkdir + "feature/issue123" -> "myworkdir/feature/issue123").
        // Shows the session's EFFECTIVE work dir (EffectiveWorkingDir — the INFERRED dir when the
        // session infers (SessionInfersWorkingDir: the Inferred tab-color mode, or a home-dir launch
        // in ANY mode) and the scan detected it working OUTSIDE its launch cwd,
        // else the persisted M-axis workingDir); fall back to the live PEB cwd. Hidden when neither a
        // folder nor a branch is known.
        if (_subline)
        {
            const bool inferredShown = !s.inferredWorkingDir.empty() && ::Agentmaster::SessionInfersWorkingDir(static_cast<::Agentmaster::TabColorMode>(_tabColorMode), s);
            const std::wstring effDir = ::Agentmaster::EffectiveWorkingDir(static_cast<::Agentmaster::TabColorMode>(_tabColorMode), s);
            std::wstring dir = !effDir.empty() ? effDir : s.liveCwd;
            while (!dir.empty() && (dir.back() == L'/' || dir.back() == L'\\'))
            {
                dir.pop_back(); // strip trailing separators so the leaf isn't empty
            }
            std::wstring leaf = dir;
            if (const auto pos = dir.find_last_of(L"/\\"); pos != std::wstring::npos)
            {
                leaf = dir.substr(pos + 1);
            }
            std::wstring sub = leaf;
            if (!s.branch.empty())
            {
                sub = sub.empty() ? s.branch : (sub + L"/" + s.branch);
            }
            // Agentmaster (TAB_OVERLAY.md §13m): written only when it moved (_shown) — the text, the tooltip and the
            // visibility each on its own change. A row that empties keeps its last text under the collapse.
            if (sub.empty())
            {
                if (!_shown.subline.empty())
                {
                    _subline.Visibility(Visibility::Collapsed);
                    _shown.subline.clear();
                }
            }
            else
            {
                if (sub != _shown.subline)
                {
                    _subline.Text(winrt::hstring{ sub });
                }
                // Row 2 is width-capped + ellipsized and shows only the leaf folder; the tooltip names
                // what it is and reveals the FULL working path (+ branch) behind it (the Archive-page
                // reveal-behind-truncation pattern). When the shown dir is the INFERRED one, the tip
                // also carries the launch cwd so neither directory is ever hidden.
                std::wstring detail = dir;
                if (!s.branch.empty())
                {
                    detail = detail.empty() ? s.branch : (detail + L"  " + kDot + L"  " + s.branch);
                }
                std::wstring tip = std::wstring{ inferredShown ? L"Inferred working directory \x00B7 git branch\n" : L"Working directory \x00B7 git branch\n" } + detail;
                if (inferredShown && !s.workingDir.empty())
                {
                    tip += L"\nlaunched in " + s.workingDir;
                }
                if (tip != _shown.sublineTip)
                {
                    AgentSetTip(_subline, winrt::hstring{ tip });
                    _shown.sublineTip = std::move(tip);
                }
                if (_shown.subline.empty())
                {
                    _subline.Visibility(Visibility::Visible); // it was collapsed (as built, or emptied since)
                }
                _shown.subline = sub;
            }
        }

        // Row 3: a preview of the NEXT queued prompt waiting to be sent — the first Pending prompt (the
        // same one DecideAdvance would fire next), shown as "<hourglass> <first line, ≤300 chars>". This
        // is the per-tab echo of row 1's "⏳N" count: the count says HOW MANY are queued, this says WHAT
        // is next. Hidden when nothing is Pending.
        // Agentmaster (TAB_OVERLAY.md §13m): the row's three runs (cue, hourglass, preview) are kept and written only when they
        // move; _promptText is null only before _EnsureBadgeRowParts, which ran above.
        if (_promptLine && _promptText)
        {
            const QueuedPrompt* nextPrompt = nullptr;
            for (const auto& p : s.queue)
            {
                if (p.status == PromptStatus::Pending)
                {
                    nextPrompt = &p;
                    break;
                }
            }
            // Prefer the prompt body (what actually gets sent); fall back to its short label.
            const std::wstring body = nextPrompt ? (!nextPrompt->text.empty() ? nextPrompt->text : nextPrompt->label) : std::wstring{};
            const std::wstring preview = nextPrompt ? FirstLinePreview(body, 300) : std::wstring{};
            if (preview.empty())
            {
                if (!_shown.promptPreview.empty())
                {
                    // Nothing queued (or an empty prompt). The runs keep their last text under the collapse.
                    _promptLine.Visibility(Visibility::Collapsed);
                    _shown.promptPreview.clear();
                }
                _ArmSettleRefresh(0); // nothing queued -> nothing settling: drop any pending re-draw
            }
            else
            {
                // Agentmaster (DELIVERY.md §8 — make the question-guard HOLD visible where the user is
                // looking): when the agent's last turn ended on a clarifying question and the NEXT
                // prompt does not carry the answers-a-question opt-out, DecideAdvance parks the whole
                // queue — previously with the reason visible ONLY as an [advance-skip] line in
                // autorunner.log (the live report: "3 queued messages but none are auto-sending",
                // mode-cycling tried blind). Say so on the row itself, and teach the releases in the tip.
                const bool heldByQuestion = s.lastMessageWasQuestion &&
                                            nextPrompt->guardPattern != ::Agentmaster::kAnswersQuestionOk;
                // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): the same visibility for the settle
                // hold — the Prompt Queue Runner is deliberately waiting for this session's status to hold
                // steady (40 s from the later of its last status change and this prompt's queue time),
                // and a 40-second pause per prompt with nothing on screen reads as "the runner is
                // stuck" (the §8 lesson again). Computed by the SAME pure helper DecideAdvance uses, and
                // only where the scheduler would otherwise be ready to drive the session (open, launched
                // or adopted, runner on Auto, Idle / Waiting-for-you) and the question-guard isn't the hold
                // already shown — so the cue never claims a wait the scheduler isn't actually in. No
                // build gate since 2026-10-09: the scheduler now runs in every build, so the hold this
                // cue describes exists wherever the row is shown (the cue was dev-or-debug before,
                // because an ordinary release never started the scheduler).
                // The GLOBAL pause hides the cue (_globalPauseShown — the page mirrors it in, because it
                // lives in the scheduler and not on the session): DecideAdvance answers "global pause"
                // before it ever looks at the settle window, so nothing is waiting on the clock, and
                // row 1 already says why ("<current> (Off globally)"). Until 2026-10-09 the cue could not
                // see the pause, and a session read "settling" while the toolbar's Pause held every send.
                int64_t settleLeftMs = 0;
                if (!heldByQuestion && !_globalPauseShown && s.live && (s.started || s.external) && s.autorunner.mode != ::Agentmaster::AutorunnerMode::Off &&
                    (s.state == ::Agentmaster::SessionState::Idle || s.state == ::Agentmaster::SessionState::WaitingForInput))
                {
                    const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                              std::chrono::system_clock::now().time_since_epoch())
                                              .count();
                    settleLeftMs = ::Agentmaster::StateSettleRemainingMs(s, *nextPrompt, nowMs);
                }
                const bool settling = settleLeftMs > 0;
                // The cue run: the question hold, else the settle, else empty (an empty run draws nothing — the old
                // rebuild left the run out). Then the goldenrod hourglass (constant, built once) and the preview, which
                // inherits the TextBlock's light-gray foreground.
                const int cue = heldByQuestion ? 1 : (settling ? 2 : 0);
                if (cue != _shown.promptCue)
                {
                    if (cue == 1)
                    {
                        _promptCue.Text(L"\x2753 held \x2014 answer the question  "); // ❓
                        _promptCue.Foreground(Fill(0xFF, 0xFF, 0x8C, 0x00)); // dark orange — the NeedsApproval "needs you" tone
                    }
                    else if (cue == 2)
                    {
                        _promptCue.Text(L"settling  ");
                        _promptCue.Foreground(Fill(0xFF, 0x8F, 0xB7, 0xD9)); // soft steel blue — a calm "waiting on the clock", deliberately NOT a "needs you" tone
                    }
                    else
                    {
                        _promptCue.Text(winrt::hstring{});
                    }
                    _shown.promptCue = cue;
                }
                if (preview != _shown.promptPreview)
                {
                    _promptText.Text(winrt::hstring{ preview });
                }
                // The preview is the FIRST line trimmed to 300 chars; the tooltip names the row and reveals
                // the FULL prompt behind it (capped so a huge prompt can't make an unwieldy tooltip).
                std::wstring full = body;
                if (full.size() > 4000)
                {
                    full = full.substr(0, 4000) + L"\x2026"; // …
                }
                const std::wstring settleSeconds = std::to_wstring(::Agentmaster::kStateSettleMs / 1000);
                const std::wstring tip = heldByQuestion ?
                                             std::wstring{ L"Queue HELD \x2014 the agent's last message ended with a QUESTION, so auto-send waits (a planned prompt must not answer it blindly).\n"
                                                           L"Release: answer in the terminal, Send now, or switch the Prompt Queue Runner to Paused and back to Auto (an explicit re-arm clears the hold).\n\n"
                                                           L"Next queued prompt:\n" } +
                                                 full :
                                         // The global pause comes second: a question hold stays the more
                                         // specific reason (it still holds this queue after a resume), and
                                         // the default text below would promise a send that cannot happen.
                                         _globalPauseShown ?
                                             std::wstring{ L"Queue OFF GLOBALLY \x2014 the Prompt Queue Runner is paused for every session (the Agent Manager toolbar), so this prompt is not sent on its own.\n"
                                                           L"Resume it there (this session then follows its own mode again), or use Send now.\n\n"
                                                           L"Next queued prompt:\n" } +
                                                 full :
                                         settling ?
                                             std::wstring{ L"Queue SETTLING \x2014 the Prompt Queue Runner types the next prompt only after this session has held a sendable status (Idle / Waiting-for-you) for " } +
                                                 settleSeconds +
                                                 L" s, counted from the later of its last status change and when this prompt was queued. Any status change restarts the wait, so a status that is only passing through never gets a prompt typed into it.\n"
                                                 L"Send now skips the wait.\n\n"
                                                 L"Next queued prompt:\n" +
                                                 full :
                                             std::wstring{ L"Next queued prompt \x2014 sent on the next turn-complete (or via Send now).\n\n" } + full;
                if (tip != _shown.promptTip)
                {
                    AgentSetTip(_promptLine, winrt::hstring{ tip });
                    _shown.promptTip = tip;
                }
                if (_shown.promptPreview.empty())
                {
                    _promptLine.Visibility(Visibility::Visible); // it was collapsed (as built, or emptied since)
                }
                _shown.promptPreview = preview;
                // Re-draw when the window runs out (a settle ending changes nothing in the registry, so no
                // notify would clear the cue); 0 stops a pending re-draw once the cue is gone.
                _ArmSettleRefresh(settleLeftMs);
            }
        }

        // The automatic restart's row (2026-11-25): its plan as the hosting window published it.
        _RefreshRestartRow(s);

        // Summary panel (2nd slot): show/hide per the persisted toggle + (re)load when the transcript grew.
        // Skipped for a repaint whose cause cannot change anything the panel shows (updateSummary false —
        // the global pause): while the panel is on, each _UpdateSummary starts an off-thread growth check
        // (a transcript path lookup, which walks the project folders for a session that has no transcript
        // yet, and a stat), and a pause click repaints every badge of the window in one go.
        if (updateSummary)
        {
            _UpdateSummary(s);
        }
    }

    // See AgentTabOverlay.h.
    void AgentTabOverlay::SetAutoRestartHandlers(std::function<void()> restartNow, std::function<void()> stop)
    {
        _onAutoRestartNow = std::move(restartNow);
        _onAutoRestartStop = std::move(stop);
    }

    // See AgentTabOverlay.h.
    void AgentTabOverlay::_BuildRestartRow()
    {
        try
        {
            if (!_restartRow || _restartNowBtn || _sessionId.empty())
            {
                return; // built once, and only for a LINKED session (an observe badge has no session to restart)
            }
            // A small text button in the badge's own style: no chrome at rest (the default template still highlights on hover),
            // never a tab stop (a keyboard focus must never leave the ConPTY for the badge). The handlers reach the overlay through
            // a WEAK reference and the button through nothing (the gotcha "a handler that captures its own element is never freed").
            const auto mkTextBtn = [this](const wchar_t* text, const wchar_t* tip, std::wstring_view name, std::wstring_view element) {
                Button b{};
                b.Background(Fill(0x00, 0, 0, 0)); // transparent (alpha 0) — still hit-testable, unlike null
                b.BorderThickness(ThicknessHelper::FromUniformLength(0));
                b.Padding(ThicknessHelper::FromLengths(5, 0, 5, 0));
                b.Margin(ThicknessHelper::FromLengths(4, 0, 0, 0));
                b.MinWidth(0);
                b.MinHeight(0);
                b.IsTabStop(false);
                b.FontSize(11);
                b.Foreground(Fill(0xFF, 0xEC, 0xEC, 0xEC));
                b.Content(winrt::box_value(winrt::hstring{ text }));
                AgentSetTip(b, winrt::hstring{ tip });
                AgentSetAccessibleName(b, name);
                AgentSetAutomationId(b, AgentAutomationIdFor(L"am.badge.", _sessionId) + L"." + std::wstring{ element });
                return b;
            };
            auto weak = get_weak();
            _restartNowBtn = mkTextBtn(L"\x27F3 Restart now",
                                       L"Restart this session now instead of waiting \x2014 uninterrupted, the turn goes on (the automatic restart's own answer). "
                                       L"Anything that holds it (you typing in its box, background work) still holds it.",
                                       L"Restart now", L"restartnow");
            _restartNowBtn.Click([weak](const IInspectable&, const RoutedEventArgs&) {
                try
                {
                    if (const auto self = weak.get(); self && self->_onAutoRestartNow)
                    {
                        self->_onAutoRestartNow();
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay restart-now click");
                }
            });
            _restartStopBtn = mkTextBtn(L"\x2715 Stop",
                                        L"Stop the automatic restart for this error: the session waits for you, as without it. No toast follows. "
                                        L"A later error (after you act on this one) is restarted by itself again.",
                                        L"Stop automatic restart", L"restartstop");
            _restartStopBtn.Click([weak](const IInspectable&, const RoutedEventArgs&) {
                try
                {
                    if (const auto self = weak.get(); self && self->_onAutoRestartStop)
                    {
                        self->_onAutoRestartStop();
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay restart-stop click");
                }
            });
            _restartRow.Children().Append(_restartNowBtn);
            _restartRow.Children().Append(_restartStopBtn);
        }
        catch (...)
        {
            // Rule #18. Recovery: the row's text still shows the plan; only its buttons are missing.
            ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay::_BuildRestartRow");
        }
    }

    // See AgentTabOverlay.h.
    void AgentTabOverlay::_RefreshRestartRow(const SessionInfo& s)
    {
        try
        {
            if (!_restartRow)
            {
                return;
            }
            const bool planned = s.live && s.state == SessionState::Error && (s.autoRestartDueUnixMs > 0 || !s.autoRestartHold.empty());
            if (!planned)
            {
                if (_restartTimer)
                {
                    _restartTimer.Stop(); // nothing to count down (UI thread, so Stop is safe)
                }
                _restartDueUnixMs = 0;
                if (_restartRow.Visibility() != Visibility::Collapsed)
                {
                    _restartRow.Visibility(Visibility::Collapsed);
                }
                return;
            }
            _restartDueUnixMs = s.autoRestartDueUnixMs;
            _restartTry = s.autoRestartTry;
            _restartHold = s.autoRestartHold;
            _restartLabel = ::Agentmaster::AutoRestartErrorLabel(s.errorMessage, s.errorStatus);
            _restartInPlace = s.autoRestartInPlace; // 2026-12-21: "continues by itself" — its background work keeps running
            _UpdateRestartText();
            // The tooltip names what the restart does with THIS error (2026-11-26): a failed sign-in restarts once the shared Claude
            // login changes, at its own pace, every other kind on the 10-minute schedule — words written from the gate's own tables.
            // 2026-12-21: a continuation in place says that it restarts nothing. Set here, on a change of the session's record; the
            // countdown's per-second tick (_UpdateRestartText) never touches it.
            AgentSetTip(_restartText,
                        winrt::hstring{ ::Agentmaster::AutoRestartBadgeTip(::Agentmaster::ClassifyAutoRestartError(s.errorMessage, s.errorStatus), _restartLabel, _restartInPlace) });
            if (_restartNowBtn)
            {
                // The button says what it does (2026-12-21): a continuation in place restarts nothing. Change-gated: the record
                // changes far more often than the method, and a Content write re-measures the button.
                const wchar_t* const face = _restartInPlace ? L"\x27F3 Continue now" : L"\x27F3 Restart now";
                const auto current = _restartNowBtn.Content().try_as<winrt::Windows::Foundation::IReference<winrt::hstring>>();
                if (!current || std::wstring_view{ current.Value() } != face)
                {
                    _restartNowBtn.Content(winrt::box_value(winrt::hstring{ face }));
                    AgentSetTip(_restartNowBtn,
                                winrt::hstring{ _restartInPlace ? L"Continue this session now instead of waiting \x2014 in place: \x201C" L"Continue\x201D goes to the same claude through "
                                                                  L"the session link, and its background work keeps running. Anything that holds it (you typing in its box) still holds it." :
                                                                  L"Restart this session now instead of waiting \x2014 uninterrupted, the turn goes on (the automatic restart's own answer). "
                                                                  L"Anything that holds it (you typing in its box, background work) still holds it." });
                }
            }
            if (_restartRow.Visibility() != Visibility::Visible)
            {
                _restartRow.Visibility(Visibility::Visible);
            }
            // The countdown ticks once a second only while the row waits for a TIME (a hold has no countdown): one element's text,
            // on the one tab whose restart waits — never a storyboard (the gotcha "a running storyboard walks the whole tree").
            if (_restartHold.empty() && _restartDueUnixMs > 0)
            {
                if (!_restartTimer)
                {
                    _restartTimer = DispatcherTimer{};
                    _restartTimer.Interval(std::chrono::seconds(1));
                    // Weak capture (the _settleTimer idiom): a closed tab's overlay must not be kept alive by its countdown, and a
                    // Tick that finds it gone stops the timer itself — so the destructor never has to Stop() it.
                    _restartTimer.Tick([weak = get_weak()](const IInspectable& sender, const IInspectable&) {
                        try
                        {
                            if (auto self = weak.get())
                            {
                                self->_UpdateRestartText();
                            }
                            else if (const auto t = sender.try_as<DispatcherTimer>())
                            {
                                t.Stop();
                            }
                        }
                        catch (...)
                        {
                            ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay restart countdown tick");
                        }
                    });
                }
                if (!_restartTimer.IsEnabled())
                {
                    _restartTimer.Start();
                }
            }
            else if (_restartTimer)
            {
                _restartTimer.Stop();
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the row keeps its previous text until the next refresh.
            ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay::_RefreshRestartRow");
        }
    }

    // See AgentTabOverlay.h.
    void AgentTabOverlay::_UpdateRestartText()
    {
        try
        {
            if (!_restartText)
            {
                return;
            }
            const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            const std::wstring text = _restartHold.empty() ? ::Agentmaster::AutoRestartBadgeLine(_restartDueUnixMs, nowMs, _restartTry, _restartLabel, _restartInPlace) :
                                                             ::Agentmaster::AutoRestartHoldLine(_restartHold, _restartTry, _restartLabel);
            if (std::wstring_view{ _restartText.Text() } != text)
            {
                _restartText.Text(winrt::hstring{ text }); // change-gated: an unchanged second costs no text layout
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay::_UpdateRestartText");
        }
    }

    // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): see the header. The timer is one-shot by
    // construction (its Tick stops it first), and every _Refresh re-arms it with the freshest remaining
    // time — so a status change that restarted the window simply pushes the re-draw out with it.
    void AgentTabOverlay::_ArmSettleRefresh(int64_t remainingMs)
    {
        try
        {
            if (remainingMs <= 0)
            {
                if (_settleTimer)
                {
                    _settleTimer.Stop(); // no settling cue on screen -> no re-draw due (UI thread, so Stop is safe)
                }
                return;
            }
            if (!_settleTimer)
            {
                _settleTimer = DispatcherTimer{};
                // Weak capture (the _summaryTimer idiom): a closed tab's overlay must not be kept alive by a
                // pending re-draw, and a Tick that finds it gone stops the timer itself — so the destructor
                // never has to Stop() it, possibly off the UI thread (the destructor-cascade crash class).
                _settleTimer.Tick([weak = get_weak()](const IInspectable& sender, const IInspectable&) {
                    try
                    {
                        if (const auto t = sender.try_as<DispatcherTimer>())
                        {
                            t.Stop(); // one-shot: the _Refresh below re-arms it if a window is still running
                        }
                        if (auto self = weak.get())
                        {
                            self->_Refresh();
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. A throw out of a XAML event handler is an unhandled-exception path; here
                        // the only cost of containing it is a cue that stays up until the next notify.
                        ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay settle re-draw tick");
                    }
                });
            }
            // A small slack past the window's end, so the re-draw reads the hold as RELEASED instead of
            // racing it by a millisecond and re-arming for a 1 ms remainder.
            _settleTimer.Interval(std::chrono::milliseconds(remainingMs + 250));
            _settleTimer.Start(); // Start on a running timer restarts it: the newest remaining time wins
        }
        catch (...)
        {
            // Rule #18: the recovery is "no self-clear" (the cue clears on the next registry notify, which a
            // released hold's send produces anyway) — but the failure itself must not vanish.
            ::Agentmaster::AgentLogCaughtException(L"AgentTabOverlay::_ArmSettleRefresh");
        }
    }

    void AgentTabOverlay::_WireHover()
    {
        if (_hoverWired || !_root)
        {
            return;
        }
        _hoverWired = true;
        auto weak = get_weak();
        // Expanded == pointer over the badge OR the copy menu pinned open. Weak captures only, so the
        // handlers (owned by _root) never keep the overlay (which owns _root) alive -> no ref cycle.
        _root.PointerEntered([weak](const IInspectable&, const PointerRoutedEventArgs&) {
            if (auto self = weak.get())
            {
                self->_hovering = true;
                self->_SetExpanded(true);
            }
        });
        _root.PointerExited([weak](const IInspectable& sender, const PointerRoutedEventArgs& e) {
            if (PointerWithin(sender, e))
            {
                return; // a child's bubbled exit while the pointer is still on the badge — not a real leave
            }
            if (auto self = weak.get())
            {
                self->_hovering = false;
                self->_SetExpanded(self->_pinned); // stay open while the copy menu is up
            }
        });
    }

    void AgentTabOverlay::_SetExpanded(bool on)
    {
        // The action buttons are ALWAYS shown now (they live in row 1, right after the status block), so
        // this only dims/brightens the WHOLE badge: dim at rest, full on hover OR while the copy menu is
        // pinned open.
        if (_root)
        {
            _root.Opacity(on ? _hoverOpacity : _restOpacity);
        }
    }

    // Agentmaster (TAB_OVERLAY.md): adopt the GLOBAL rest/hover opacities (cog slider; seeded on attach,
    // broadcast on Save). Enforce rest <= hover defensively (the slider already does), then re-apply live:
    // the badge to its CURRENT expanded state (_hovering / copy-menu _pinned), and the summary panel to
    // rest (its own pointer-over handlers re-brighten it on the next move — and in practice nothing is
    // hovered when a cog Save lands, since the modal covers the window).
    void AgentTabOverlay::SetOverlayOpacities(double rest, double hover)
    {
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
        _restOpacity = rest;
        _hoverOpacity = hover;
        if (_root)
        {
            _SetExpanded(_hovering || _pinned);
        }
        if (_summaryRoot)
        {
            _summaryRoot.Opacity(_restOpacity);
        }
    }

    // Agentmaster (inferred working dir): adopt the GLOBAL tab-color MODE (seeded on attach, broadcast
    // by _ReapplyManagedTabColors on a cog Save / cross-window apply). It keys the EFFECTIVE work dir
    // the badge shows/acts on — row 2's "<workdir folder>/<branch>" subline, Open Path, and Copy Path
    // resolve through EffectiveWorkingDir, so under InferredWorkingDirectory they follow the dir the
    // session actually works in (the same dir its tab color / board card / tree group key on). A
    // change re-renders a LINKED badge (an observe badge shows no dir — nothing to redo).
    void AgentTabOverlay::SetTabColorMode(int mode)
    {
        if (_tabColorMode == mode)
        {
            return;
        }
        _tabColorMode = mode;
        // Agentmaster (UI_THREAD.md §20i item 6): a summary-only overlay has no row 2 to repaint — it only keeps the mode for
        // its copy menu's Copy Path (read at click time); a _Refresh would only start a needless summary check.
        if (!_pending && !_summaryOnly && !_sessionId.empty() && _registry)
        {
            _Refresh(); // repaint row 2 under the new mode
        }
    }

    // Agentmaster (current-model adornment): adopt the GLOBAL model-family list (seeded on attach,
    // broadcast alongside SetTabColorMode on a cog Save) — the words row 1's model shortener
    // recognizes when the model is a BARE --model alias. Kept as the raw csv (ShortModelName parses
    // via ParseModelFamilies at each refresh — a refresh is notify-driven and the list is tiny);
    // change-gated so the steady-state re-seed is a no-op.
    void AgentTabOverlay::SetModelFamilies(const std::wstring& familiesCsv)
    {
        if (_modelFamiliesCsv == familiesCsv)
        {
            return;
        }
        _modelFamiliesCsv = familiesCsv;
        // Agentmaster (UI_THREAD.md §20i item 6): a summary-only overlay has no row 1 — nothing to repaint.
        if (!_pending && !_summaryOnly && !_sessionId.empty() && _registry)
        {
            _Refresh(); // repaint row 1's model part under the new list
        }
    }

    // Agentmaster (the GLOBAL PAUSE on the badge — DELIVERY.md §17.3): adopt the scheduler's process-wide
    // pause state (seeded on attach, then pushed by the window's global-pause listener through
    // TerminalPage::_ApplyGlobalPauseShown). The header has the contract. The flag is a plain mirror:
    // _Refresh reads it for row 1's "<current> (Off globally)" label and for row 3's hold cue.
    //   paused — true while the Agent Manager toolbar's "Pause Prompt Queue Runner" is in force.
    void AgentTabOverlay::SetGlobalPauseShown(bool paused)
    {
        if (_globalPauseShown == paused)
        {
            return; // the seed of an unpaused badge, and a repeated broadcast, cost nothing
        }
        _globalPauseShown = paused;
        // Only a LINKED badge has a mode button and a row 3. An observe badge (_pending) and a badge
        // that Initialize has not bound yet keep the value for their first _Refresh, if one ever comes.
        if (!_pending && !_sessionId.empty() && _registry)
        {
            // Rows only (updateSummary false): the pause changes nothing that the summary panel shows, and
            // this call reaches every badge of the window at once — see _Refresh.
            _Refresh(false); // repaint row 1's mode button and row 3's hold cue under the new state
        }
    }

    // The row-1 Autorunner button: flip THIS session's mode Paused <-> Auto (Off <-> Full), mirroring
    // AgentManagerContent::_CycleAutorunner / _OnAutorunnerChanged. The overlay already holds the SHARED
    // registry, so we mutate it directly: SessionRegistry::Update fires observers, which (a) marshals our
    // own _Refresh to repaint the button and (b) wakes the scheduler's OnObserved — switching to Auto
    // while the session sits Idle/WaitingForInput naturally kicks a queued plan (Correctness Rule #1). No
    // new send path is invented (Rule #2); we only set the mode + reset the per-run backstops on arming.
    // (It cycled Off -> Semi-auto -> Full until the SemiAuto mode was removed on 2026-10-09.)
    void AgentTabOverlay::_CycleAutorunner()
    {
        if (!_registry || _sessionId.empty())
        {
            return;
        }
        const auto info = _registry->Get(_sessionId);
        if (!info || !info->live)
        {
            return; // nothing live to drive (same guard as the Manager's header toggle)
        }
        // An Off that would end by itself counts as Paused: a click on "Paused -> Auto" switches to Auto now.
        const AutorunnerMode next = (info->autorunner.mode == AutorunnerMode::Off) ? AutorunnerMode::Full : AutorunnerMode::Off;
        // Nav audit (the Manager's _OnAutorunnerChanged line, tagged with THIS surface): the overlay
        // cycle used to be the ONE mode-change path that logged nothing — the 2026-07-25 freeze
        // forensics had to infer the click from the [await-confirm] flood's start time.
        // The log keeps the machine words (Off / Full — AutorunnerModeLabel); only the UI says
        // Paused / Auto.
        // Agentmaster (the INTERRUPT HOLD — DELIVERY.md §14): a mode the USER sets cancels a pending
        // interrupt resume, whatever they pick (== _OnAutorunnerChanged — the two paths stay in step).
        const bool cancelsInterruptHold = ::Agentmaster::InterruptHoldActive(info->autorunner);
        ::Agentmaster::LogNav(L"autorunner " + ::Agentmaster::ShortId(_sessionId) + L" -> " +
                              ::Agentmaster::AutorunnerModeLabel(next) +
                              L" (overlay)" + (cancelsInterruptHold ? L" (cancels the interrupt hold)" : L""));
        _registry->Update(_sessionId, [&](SessionInfo& s) {
            s.autorunner.mode = next;
            ::Agentmaster::ClearInterruptHold(s.autorunner); // §14: the user's pick outranks the pending resume
            if (next != AutorunnerMode::Off)
            {
                // Arming resets the per-run backstop counter (== _OnAutorunnerChanged).
                s.autorunner.autoSendsThisRun = 0;
                // Agentmaster (DELIVERY.md §8): an explicit re-arm also releases the question-guard
                // latch — the human clicking Auto IS attending, so the "don't blindly answer a
                // question" hold no longer applies; the next question-ending Stop re-latches it.
                // (== _OnAutorunnerChanged — the two arming paths must stay in step.)
                s.lastMessageWasQuestion = false;
                // Agentmaster (DELIVERY.md §12): the re-arm also RE-STAMPS a blocked box-state clock,
                // so no automatic path ever measures a "held for N seconds" window from before the
                // human's explicit GO (== _OnAutorunnerChanged — kept in step). The state itself is
                // deliberately NOT cleared: a genuinely unreadable box must keep holding the advance
                // until the scan sees a box again.
                if (s.pendingBoxState == ::Agentmaster::InputBoxState::NoBox ||
                    s.pendingBoxState == ::Agentmaster::InputBoxState::MenuOpen)
                {
                    s.pendingBoxStateUnixMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                  std::chrono::system_clock::now().time_since_epoch())
                                                  .count();
                }
            }
        });
        _Refresh(); // immediate repaint (the async registry observer also refreshes)
    }

}
