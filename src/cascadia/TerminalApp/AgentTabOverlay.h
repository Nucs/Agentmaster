// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster: the per-tab "link badge" overlay (see doc/agentmaster/TAB_OVERLAY.md). A small,
// compact HUD pinned to the top-right of a Claude session's terminal, summarizing the tab <->
// Agentmaster link at a glance. Row 1 is a strip of DISCRETE, individually-tooltipped parts, in order:
// hook-driven status (color-matched to the Triage Board; LEFTMOST), the action buttons (folder / copy
// menu / pencil — ALWAYS shown for a LINKED session), Autorunner mode (Paused/Auto — a CLICKABLE button
// that flips the mode), queued (Pending) count, and link state (surfaced ONLY when NOT linked —
// "observe" / "unlinked"; a linked session shows nothing for link state).
// Row 2: "<root workdir folder>/<branch>" (dim; e.g. myworkdir/feature/issue123) so the session's place +
// branch read at a glance; the label is hidden when there's no dir/branch (and on observe badges). The
// row-1 action buttons (a LINKED session only) are: a folder
// button (Open Path — the working dir via explorer.exe) + a MAIL button (queue this session's UNSENT
// input-box draft into its prompt queue — Claude only, in every build since 2026-10-09; the Manager envelope's twin)
// + a copy button whose menu copies the Session Id
// / Copy Path (working dir) / Copy Branch Name / Claude Launch CLI / Codex Launch CLI (each the REAL full
// command — the live process commandline with hooks, or the builder Agentmaster would use) / Summary (the
// FULL textual session box — everything, even what the displayed panel trims) / Transcript (the whole
// conversation, user + assistant TEXT only) + a PENCIL button. A completed copy (and Open Path) plays a
// short confirmation chime. The buttons sit just to the RIGHT of the status part and are ALWAYS visible
// (no longer hover-only); the whole badge is dim at rest and brightens on hover. Built only for a LINKED
// session (Initialize), never an observe badge. The PENCIL toggles the SUMMARY PANEL — a SECOND overlay (its own slot, below the badge, max
// 20% of the pane) that renders a session-end.js-style box analyzed off-thread from the transcript via
// ProcessInspect::AnalyzeSessionTranscript. A pinned TITLE row (the tab/session name, SessionInfo.title) +
// the live "ago" times line head the panel; below them the DISPLAYED box is a TRIMMED view (Parent/Plan/
// Duration/Tasks/Messages/Skills Loaded/Files Created/Edited/Read) — it omits everything panel 1 (the badge) already shows
// (state, branch, dir/folder); the copy menu's "Summary" yields the COMPLETE box (id +
// resume CLI + dir + folder + branch + state header included). The toggle is a GLOBAL setting
// (AppSettings::showSummaryPanel) — shared across windows + persisted; the pencil on any tab flips every tab's panel.
//
// Built imperatively (no IDL/XAML markup), like AgentManagerContent. It is NOT an IPaneContent —
// it just produces a FrameworkElement the app installs into the pane's overlay slot
// (TerminalPaneContent::SetAgentOverlay). Ref-counted (winrt::implements) so the page can own it
// and the registry observer can get_weak() it; it detaches its observer on teardown (Rule #10).
//
// Agentmaster (UI_THREAD.md §20i item 6): the same class is also the side panel's summary area — a SUMMARY-ONLY overlay
// (the SummaryOnly constructor: no badge at all), one per window, REBOUND to the selected session (RebindSummary). Every
// summary panel sleeps while nobody can see it and paces its re-analyses (SetSummaryView, AgentMaster/SummaryPacing.h).

#pragma once

#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.System.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "AgentMaster/SummaryConversation.h" // SummaryConversationRow — the rows of the summary's current render (a light, WinRT-free engine header)
#include "AgentMaster/SummaryPacing.h" // SummaryView + the summary panel's pacing and sleep rules (UI_THREAD.md §20i item 6; pure, std-only)

namespace Agentmaster
{
    class SessionRegistry;
    struct SessionInfo; // _UpdateSummary takes a const& (full type in the .cpp via SessionRegistry.h)
}

namespace winrt::TerminalApp::implementation
{
    // Agentmaster (the summary's conversation chain): ONE row of the summary panel's conversation list —
    // a numbered PROMPT, or a SESSION SEPARATOR (sessionId non-empty) placed after the last prompt of an
    // earlier session the current one continues (in time order). Built off-thread by BuildSummaryConversation,
    // rendered to text by RenderSummaryBox (a prompt row is one " N. " line, numbered as ONE conversation; a
    // separator is a lone kSessionSepMark + id line) NEWEST FIRST (kSummaryListOrder, 2026-11-28: the latest
    // prompt on top, the numbers counting down), then matched back to its line, in that drawn order, by
    // _SetSummaryContent.
    // The type is ENGINE-owned (AgentMaster/SummaryConversation.h — light, no WinRT) so the m5 harness can
    // test the builder; the overlay keeps the rows of its current render as members under this name.
    using SummaryConversationRow = ::Agentmaster::SummaryConversationRow;

    class AgentTabOverlay : public winrt::implements<AgentTabOverlay, winrt::Windows::Foundation::IInspectable>
    {
    public:
        // Agentmaster (UI_THREAD.md §20i item 6, the owner's pick "A + incremental analysis"): the tag that makes a
        // SUMMARY-ONLY overlay — the side panel's ONE summary per window (TerminalPage::_SidePanelBindSummary), rebound to
        // the selected session (RebindSummary) instead of rebuilt at every tab switch. Such an overlay builds NO badge: no
        // rows, no action buttons and copy menu, no restart row, no root border (the side panel never mounts them), so a
        // registry notify refreshes only its summary and Root() is null for it. Pair it with SetSummaryFillHost (the layout)
        // before Initialize; ShowActivity is never called on it.
        struct SummaryOnly
        {
        };

        // Build a BADGE overlay (the per-tab link badge, TAB_OVERLAY.md): rows 1-3, the restart row and the root border are
        // made here, unbound — Initialize (a linked session) or ShowActivity (an observe badge) fills them. Call on the UI
        // thread: it takes this thread's dispatcher, which every marshaled refresh uses. Throws what XAML element creation
        // throws (winrt::hresult_error, std::bad_alloc).
        AgentTabOverlay();
        // Build a SUMMARY-ONLY overlay (see SummaryOnly): only the dispatcher is taken; Initialize builds the summary panel
        // and nothing else. Call on the UI thread. Never throws beyond DispatcherQueue::GetForCurrentThread's own failure.
        explicit AgentTabOverlay(SummaryOnly);
        ~AgentTabOverlay();

        // Wire to the shared registry + this session's id, render once, and start observing
        // (id-filtered, marshaled to the UI thread). Call on the UI thread.
        void Initialize(const std::wstring& sessionId, std::shared_ptr<::Agentmaster::SessionRegistry> registry);

        // Agentmaster (OBSERVER.md §4/§11d): render a registry-LESS "observe" badge for a tab the
        // Fleet Observer classified but that is NOT a linked Claude session — a shell (kind "pwsh" /
        // "cmd"), a never-prompted claude ("claude", no transcript id yet), or codex. Shows
        // "○ <kind> · unlinked" (gray); no registry observer (there is no session to track). Idempotent
        // by `kind` (a re-render is skipped when unchanged). The real Initialize-bound overlay replaces
        // it once a claude resolves a conversation id (its first prompt).
        void ShowActivity(const std::wstring& kind);

        // The FrameworkElement to install into the pane's overlay slot. ⚠ null for a SUMMARY-ONLY overlay (it has no badge):
        // only SummaryRoot() is mounted there.
        winrt::Windows::UI::Xaml::FrameworkElement Root() const { return _root; }

        // Agentmaster (TAB_OVERLAY.md summary panel): the FrameworkElement for the SECOND slot (below
        // the badge), installed via TerminalPaneContent::SetAgentSummaryOverlay. Built by Initialize;
        // shown only while the GLOBAL toggle (AppSettings::showSummaryPanel) is ON.
        winrt::Windows::UI::Xaml::FrameworkElement SummaryRoot() const { return _summaryRoot; }

        // Agentmaster (TAB_OVERLAY.md summary panel): the summary panel's visibility is a GLOBAL setting
        // (AppSettings::showSummaryPanel), not per-session. The page mirrors it in here — on attach (seed)
        // and on every pencil toggle (broadcast to every linked overlay in the window). Shows/hides +
        // (re)loads the panel. Call on the UI thread.
        void SetSummaryEnabled(bool on);
        // The pencil button flips the GLOBAL setting; the overlay can't reach AppSettings, so it calls
        // this handler (wired by the page) to do the freshest-disk read-modify-write + the live
        // broadcast. Set by _AttachClaudeOverlay.
        void SetSummaryToggleHandler(std::function<void()> handler);

        // Agentmaster (TAB_OVERLAY.md): the badge + summary panel REST (dim, at rest) and HOVER (bright,
        // on pointer-over / copy-menu-open) opacities are GLOBAL settings (AppSettings::tabOverlayRestOpacity
        // / tabOverlayHoverOpacity), mirrored in by the page — on attach (seed) and on cog Save / cross-
        // window broadcast. Re-applies live to the badge (at its current expanded state) + the summary panel.
        // Enforces rest <= hover defensively. Call on the UI thread.
        void SetOverlayOpacities(double rest, double hover);

        // Agentmaster (inferred working dir): the GLOBAL tab-color MODE (AppSettings::tabColorMode as
        // an int — ::Agentmaster::TabColorMode's numeric values; kept as int so this header stays
        // engine-include-free), mirrored in by the page — on attach (seed) and on cog Save / cross-
        // window broadcast (_ReapplyManagedTabColors). Row 2 (the "<workdir folder>/<branch>" subline),
        // Open Path, and Copy Path resolve the session's EFFECTIVE work dir through it
        // (EffectiveWorkingDir: the INFERRED dir under InferredWorkingDirectory when the scan detected
        // the session working outside its launch cwd, else the persisted workingDir) — so the badge
        // tells the same directory story as the tab color / board card / tree group. A change
        // re-renders a linked badge. Call on the UI thread.
        void SetTabColorMode(int mode);

        // Agentmaster (current-model adornment): the GLOBAL AppSettings::modelFamilies csv — the
        // Anthropic family words row 1's model shortener (ShortModelName) recognizes when the model
        // is a BARE --model alias (a full "claude-…" id shortens regardless). Mirrored in by the
        // page — on attach (seed) and on cog Save / cross-window broadcast (the SetTabColorMode
        // idiom); kept as the raw csv here (parsed per refresh — engine-include-free header). A
        // change re-renders a linked badge. Call on the UI thread.
        void SetModelFamilies(const std::wstring& familiesCsv);

        // Agentmaster (the GLOBAL PAUSE on the badge — DELIVERY.md §17.3, TAB_OVERLAY.md §3b): tell this
        // badge whether the Prompt Queue Runner is paused for EVERY session (the Agent Manager toolbar's
        // "Pause Prompt Queue Runner" button — Scheduler::GlobalPaused). The pause is a fact of the
        // process-wide scheduler, NOT of the session, so no registry notify ever carries it and the
        // badge cannot read it by itself: the page mirrors it in — on attach (the seed in
        // _AttachClaudeOverlay) and from the window's global-pause listener on every change
        // (TerminalPage::_ApplyGlobalPauseShown). While it is on:
        //   - row 1's mode button reads "<current> (Off globally)" — the session's own mode
        //     ("Auto", "Paused", "Paused -> Auto"), which is kept and still switchable, followed by
        //     the reason nothing goes out by itself;
        //   - row 3 shows no "settling" cue (no automatic send is being waited for), and its tooltip
        //     names the global pause instead of promising a send on the next turn-complete — unless
        //     a question hold is the reason on screen, which stays (it outlives a resume).
        // ⚠ A DISPLAY mirror only: this neither pauses nor resumes anything (the scheduler owns the
        // state), and a badge that is never told keeps showing the plain mode — so every code path
        // that creates a linked badge must seed it.
        // Change-gated (a repeated value costs nothing); a real change re-renders a LINKED badge. An
        // observe badge has no mode button, so it only stores the value.
        //   paused — true while the global pause is in force.
        //   returns — nothing.
        //   throws  — what a badge re-render can throw: winrt::hresult_error from a failing XAML call,
        //             std::bad_alloc. The page's caller contains it per badge (_ApplyGlobalPauseShown).
        // Call on the UI thread.
        void SetGlobalPauseShown(bool paused);

        // Agentmaster (TAB_OVERLAY.md summary panel): whether the panel preserves a message's real
        // newlines (true) or collapses each message to one line with a literal "\n" (false, the default
        // session-end.js look). A GLOBAL setting (AppSettings::summaryPanelWrapNewlines), mirrored in here
        // by the page — on attach (seed) and on every wrap-toggle (broadcast to every linked overlay in
        // the window). Re-renders the panel (the flag is baked into the rendered text). Call on the UI thread.
        void SetSummaryWrapNewlines(bool on);
        // The wrap-line toggle (right of the times bar) flips the GLOBAL setting; the overlay can't reach
        // AppSettings, so it calls this handler (wired by the page) to do the freshest-disk read-modify-
        // write + the live broadcast. Set by _AttachClaudeOverlay.
        void SetSummaryWrapToggleHandler(std::function<void()> handler);

        // Agentmaster (TAB_OVERLAY.md summary panel): TRUNCATE long messages — a GLOBAL setting
        // (AppSettings::summaryPanelTruncate), mirrored in by the page (seed on attach, broadcast on
        // toggle). OFF shows everything; ON limits each message (6 lines wrapped / 500 chars unwrapped).
        // Re-renders the panel (the flag is baked into the rendered text). Call on the UI thread.
        void SetSummaryTruncate(bool on);
        // The truncate toggle (left of the wrap toggle) flips the GLOBAL setting; the overlay can't reach
        // AppSettings, so it calls this handler (wired by the page) for the freshest-disk RMW + broadcast.
        void SetSummaryTruncateToggleHandler(std::function<void()> handler);

        // Agentmaster (the summary's conversation chain): SHOW THE WHOLE CONVERSATION — a GLOBAL setting
        // (AppSettings::summaryPanelShowHistory, default ON), mirrored in by the page (seed on attach,
        // broadcast on toggle). ON lists every earlier session this one continues (a fork's parent, a
        // plan-restart parent, a /clear predecessor or /handover origin) and every part a /compact
        // summarized away, numbered 1..N as ONE conversation with a session-id separator between
        // sessions; OFF lists only the part after the last compaction. Re-renders the panel (the flag
        // decides which rows are rendered). Call on the UI thread.
        void SetSummaryShowHistory(bool on);
        // The ⏮ toggle (leftmost in the times-bar strip) flips the GLOBAL setting; the overlay can't reach
        // AppSettings, so it calls this page-wired handler for the freshest-disk RMW + the broadcast.
        void SetSummaryHistoryToggleHandler(std::function<void()> handler);

        // Agentmaster (SIDE PANEL): switch the summary panel from its native ANCHORED-top-right,
        // content-hugging, grip-resizable layout to a FILL-THE-HOST layout for embedding in a fixed
        // slot the HOST sizes (the window side panel's bottom area). In fill mode the panel stretches
        // to the host width (MaxWidth = the pushed pane width, ignoring the global width fraction and
        // its 50% cap), the body ScrollViewer's MaxHeight tracks the pushed pane height minus the
        // panel's own chrome (title + times bar + padding), and the three resize GRIPS are never built
        // — the host owns sizing (its own splitters), so a grip would fight it and its drag-persist
        // would corrupt the GLOBAL per-tab fractions. It also draws NO frame — no border, square
        // corners, a transparent fill (still hit-testable, for the right-click menu) — because it
        // sits inside the host's area instead of floating over a terminal: the host's own background
        // shows through. ⚠ MUST be called BEFORE Initialize: the grips, the root's alignment and its
        // frame are decided when _BuildSummaryPanel constructs the tree, and there
        // is deliberately no dynamic un-build (the mode is fixed for the overlay's lifetime). A
        // fill-hosted overlay still honors every content flag (wrap/truncate/previous, SetSummary*)
        // and still needs OnSummaryPaneSize pushes — the HOST's slot size, not a terminal pane's.
        void SetSummaryFillHost();

        // Agentmaster (TAB_OVERLAY.md summary panel resize): the panel SIZE is a GLOBAL setting
        // (AppSettings::summaryPanelWidthFraction/HeightFraction), stored as FRACTIONS of the pane so it
        // scales with the window. The page seeds this overlay (on attach) and broadcasts (when ANY tab
        // resizes the panel); the overlay applies fraction*paneSize. 0 == "auto" (the original look).
        // A fill-hosted overlay (SetSummaryFillHost) ignores the fractions — the host slot sizes it.
        // Call on the UI thread.
        void SetSummarySize(double widthFraction, double heightFraction);
        // The host (TerminalPaneContent) pushes the live PANE size here — on its wrapper's SizeChanged
        // and once on wire — so the overlay can convert the size fractions to pixels and re-apply when
        // the window resizes (keeping the panel a constant % of the pane). Call on the UI thread.
        void OnSummaryPaneSize(double paneWidth, double paneHeight);
        // The resize grips flip the GLOBAL fractions; the overlay can't reach AppSettings, so on drag
        // release it calls this handler (wired by the page) to do the freshest-disk read-modify-write +
        // the live broadcast to every linked overlay in the window. Set by _AttachClaudeOverlay.
        void SetSummaryResizeHandler(std::function<void(double, double)> handler);

        // Agentmaster (SUMMARY_JUMP.md): a numbered prompt in the summary panel carries a JUMP button that
        // scrolls the session's terminal view to where that prompt is rendered. The overlay can't reach the
        // TermControl, so it calls this page-wired handler with the session's prompt list + the 0-based
        // index; the page resolves the tab's control and calls TermControl::JumpToConversationPrompt,
        // returning the buffer row jumped to (or -1 if not on screen). Set by _AttachClaudeOverlay.
        void SetJumpHandler(std::function<int(const std::vector<std::wstring>&, int)> handler);

        // Agentmaster (SUMMARY_JUMP.md): per-icon eligibility. The page resolves every prompt to a buffer
        // row (-1 == not on screen); the overlay dims the jump buttons whose prompt currently won't
        // resolve. Set by _AttachClaudeOverlay.
        void SetEligibilityHandler(std::function<std::vector<int>(const std::vector<std::wstring>&)> handler);

        // Agentmaster (SUMMARY_JUMP.md §7): the overlay's row-2 ↑/↓ buttons step to the previous / next
        // off-screen SENT prompt — same as alt+up / alt+down. The overlay can't reach the control, so it
        // calls this page-wired handler with the direction (true == up); the page runs the SAME
        // _ScrollAdjacentPrompt for this session (scroll + the summary highlight + the boundary sound at
        // the ends). Set by _AttachClaudeOverlay.
        void SetAdjacentPromptHandler(std::function<void(bool)> handler);

        // Agentmaster (PENDING_INPUT.md §8): the copy menu's "Copy Current Prompt" needs the UNSENT
        // draft as the input box holds it RIGHT NOW, and the overlay can't reach the TermControl — so
        // the page wires this reader (TerminalPage::_ReadLiveDraftForSession, itself fully wrapped:
        // any failure reads as ""). Unwired / empty simply falls back to the observer's recorded
        // SessionInfo::pendingInput inside CopySessionField. Set by _AttachClaudeOverlay.
        void SetLiveDraftHandler(std::function<std::wstring()> handler);

        // Agentmaster (PENDING_INPUT.md §8d): the MAIL button's default (plain) click REMOVES the draft
        // from the input box after queueing it (a move); Shift+Click keeps it. The overlay can't inject,
        // so the page wires this clearer (TerminalPage::_ClearLiveDraftForSession — the verified draft-swap
        // clear standing alone). Unwired => the box is simply left as-is (== Shift+Click). Set by
        // _AttachClaudeOverlay.
        void SetClearDraftHandler(std::function<void()> handler);

        // Agentmaster (PENDING_INPUT.md §8f): the MAIL button found a paste label in the draft whose text nobody has
        // any more, and queueing it would keep the label alone. The overlay cannot show a dialog, so the page asks
        // (TerminalPage::_AskQueueWithoutPaste).
        //   handler — called on the UI thread with the label ("[Pasted text #4 +8 lines]") and with what to run if the
        //             user says "Queue it anyway"; it runs nothing for any other answer.
        // Unwired => such a draft is not queued at all, and hooks.log says so. Set by _AttachClaudeOverlay.
        void SetQueueWithoutPasteHandler(std::function<void(const std::wstring&, std::function<void()>)> handler);

        // Agentmaster (transcript overlay — AgentTranscriptOverlay.h): the copy menu's "Transcript ▸ Show"
        // and the summary panel's right-click "Show Transcript" open THIS session's transcript in the
        // window-level reading view. The overlay belongs to the PAGE (it covers the whole window, not this
        // pane), so the page wires the opener (TerminalPage::_ShowTranscriptOverlayForSession). Unwired =>
        // both items are simply inert. Set by _AttachClaudeOverlay and the side panel's summary host.
        void SetShowTranscriptHandler(std::function<void()> handler);

        // Agentmaster (HOOKS.md "Connection lost mid-response — the automatic restart"; the user's pick of 2026-11-25, "Tab
        // badge countdown"): the restart row's two buttons. While the hosting window plans an automatic restart of this session
        // (SessionInfo::autoRestartDueUnixMs / autoRestartHold), the badge shows "⟳ restarts by itself in 4:26 · try 2 ·
        // Overloaded (529)" (or why it is held) with ⟳ Restart now and ✕ Stop auto-restart; the plan lives in the PAGE's track
        // (TerminalPage::_AutoRestartNow / _AutoRestartStop), so the page wires both. Unwired => the buttons are inert. Set by
        // _AttachClaudeOverlay. Call on the UI thread.
        //   restartNow — run the planned restart now (the wait skipped; a hold still holds).
        //   stop       — stop the automatic restart for this error (the error is the user's; no toast).
        void SetAutoRestartHandlers(std::function<void()> restartNow, std::function<void()> stop);

        // Agentmaster (SUMMARY_JUMP.md): highlight the summary row for the message we just jumped to —
        // via the ▸ button OR alt+up / alt+down nav (the page passes the landed 0-based message index). A
        // translucent band behind the row; it persists across panel re-renders and moves to the new
        // target on the next jump. Out-of-range, or the panel not built, == no-op. Call on the UI thread.
        void HighlightSummaryMessage(int index);

        // Agentmaster (SUMMARY_JUMP.md §4a / §7): re-resolve the summary panel's jump-icon eligibility
        // against the live buffer (dim the icons whose prompt isn't on screen right now). Invoked by the
        // page's 30 s focused refresh, on top of the panel's own visible-only 5 s tick. No-op when the panel
        // is closed / has no jump buttons. Call on the UI thread.
        void RefreshJumpData();

        // Agentmaster (SUMMARY_JUMP.md §4, perf): tell this overlay whether its tab is the window's
        // SELECTED one. The jump-eligibility resolve is expensive and only ever changes what a VISIBLE
        // panel renders, so the periodic refreshes run for the focused tab alone; switching TO a tab forces
        // one immediate resolve so its panel is accurate the moment you look at it. Page-driven from the
        // tab-selection funnel. Call on the UI thread.
        void SetTabFocused(bool focused);

        // Agentmaster (TAB_OVERLAY.md summary panel): a cheap, mtime-gated content re-read from the
        // freshest registry snapshot — the SAME reload the panel's own 5 s backstop timer performs.
        // Exposed so the page can kick it when this tab is FOCUSED (switching TO a background tab then
        // shows current content instead of up to ~5 s stale — the panel is a "here-and-now lens"). Unlike
        // the times-bar ↻ button (_RefreshSummary) this does NOT force: the mtime gate inside
        // _LoadSummaryAsync makes an unchanged transcript a cheap stat with NO re-render (no flicker /
        // scroll reset). No-op when the panel is off / no session / no registry. Call on the UI thread.
        // Agentmaster (UI_THREAD.md §20i item 6): also a no-op while the panel is Unseen (SetSummaryView) — not even the
        // registry copy; the move back into view catches up. Otherwise the request is PACED like every refresh: a growth
        // already seen waits for its gap (SummaryPacing.h).
        void RefreshSummaryContent();

        // Agentmaster (UI_THREAD.md §20i item 6, the owner's pick "A + incremental analysis"): tell the summary panel how much
        // of the user's view it has (::Agentmaster::SummaryView has the three rules; SummaryPacing.h the gaps). The page calls
        // it — for a tab badge from the tab-selection funnel and the window's (de)activation and minimize
        // (TerminalPage::_SyncOverlayFocusToTab, _SyncSummaryViews, and _AttachClaudeOverlay before Initialize), for the side
        // panel's summary from its collapse, the Sessions page and the window state (_SidePanelSyncSummaryView). Change-gated:
        // a repeated view costs nothing. Going Unseen stops the panel's 5-s timer (no times-line stat, no load); coming back
        // from Unseen restarts it, redraws the times line and CATCHES UP (one load, never paced); Background -> Foreground
        // re-checks at once against the shorter gap. A new overlay starts Foreground — the behavior from before the views — so
        // a page path that never calls this keeps its refreshes. May be called before Initialize (it then only stores the
        // view, so the first render already obeys it). Call on the UI thread.
        //   view — the panel's view now.
        // Throws what a summary refresh throws (winrt::hresult_error from a XAML call, std::bad_alloc); every page caller
        // contains it (Rule #18).
        void SetSummaryView(::Agentmaster::SummaryView view);

        // Agentmaster (UI_THREAD.md §20i item 6): point this overlay's summary at ANOTHER session, keeping every element — the
        // side panel's one summary per window follows the selected session this way instead of building a whole new overlay
        // (and destroying the old one) at every tab switch. The registry observer moves to the new id; every per-session fact
        // resets (the transcript path and its mtime gate, the times-line instants, the rows, the ▸ jump buttons, their
        // highlight and eligibility clock, the pacing); the body, the title and the times line clear, the ⏮ toggle hides and
        // the body scrolls to its top; then the new session renders as a first load (never paced). A load still running for
        // the previous session never lands in the new one: the overlay's generation number moves, and that load's completion
        // drops its result and leaves the loading latch alone (the new session's first load starts at once instead of
        // waiting for it). The page re-points its session-keyed handlers (jump, eligibility, adjacent prompt, draft,
        // transcript) itself, before or after. The same id = RefreshSummaryContent; an empty id is ignored.
        // ⚠ Meant for the SUMMARY-ONLY overlay: a tab badge belongs to its tab and is replaced, never rebound (on a badge this
        // would also redraw the rows for the new id, but its copy menu, restart row and page handlers would still name the old
        // session). Call on the UI thread, after Initialize.
        //   sessionId — the session to summarize now.
        // Throws winrt::hresult_error (a failing XAML call) and std::bad_alloc; the side panel's caller contains it and falls
        // back to a fresh overlay.
        void RebindSummary(const std::wstring& sessionId);

    private:
        // Rebuild the LINKED badge from the registry snapshot of this session: row 1 (model, status,
        // actions, the Prompt Queue Runner button, queued count, link state), row 2 (folder / branch) and
        // row 3 (the next queued prompt with its hold cue). A no-op for an observe badge and before
        // Initialize; an id the registry no longer knows collapses the badge. UI thread only.
        //   updateSummary — true (the default: every registry-driven refresh) also runs _UpdateSummary,
        //                   which shows / hides the summary panel and, while the panel is on, asks for an
        //                   off-thread transcript growth check (a path lookup and a stat for each call).
        //                   Pass false ONLY when the cause of the repaint cannot change anything the
        //                   panel shows — today the global pause (SetGlobalPauseShown), which reaches
        //                   every badge of a window at once and would start one check per badge.
        //   returns — nothing.
        //   throws  — winrt::hresult_error from a failing XAML call; std::bad_alloc.
        // Agentmaster (UI_THREAD.md §20i item 6): a SUMMARY-ONLY overlay (_summaryOnly) has no rows — it refreshes only its
        // summary, and while Unseen not even that (no registry copy: the move back into view catches up).
        void _Refresh(bool updateSummary = true);
        void _Detach(); // drop the registry observer
        // Agentmaster (UI_THREAD.md §20i item 6): build the BADGE's elements — rows 1-3, the restart row, the stack and the
        // root border — unbound and unmounted. The default constructor's body, moved here so a SUMMARY-ONLY overlay can skip
        // it. UI thread only. Throws what XAML element creation throws (winrt::hresult_error, std::bad_alloc).
        void _BuildBadgeElements();
        // Agentmaster (TAB_OVERLAY.md §13m, the owner's pick "Edit the rows in place", 2026-12-04): build row 1's KEPT parts and
        // row 3's runs, once, at the first _Refresh of a LINKED badge (Initialize has built _actions by then, so it takes its
        // place in the fixed order). Row 1 becomes [model][status][actions][sep][mode][sep][queue][sep][link], every part
        // collapsed until _Refresh writes it, each carrying its tooltip, the mode button its click, cursor and automation id —
        // so a repaint writes only the values that moved (_shown) and never tears the strip down again. Until 2026-12-04 every
        // repaint cleared row 1 and made 7 to 11 new elements, also on a tab nobody looked at.
        // No-op when built already or without a row 1 (a summary-only overlay; an observe badge never gets here: _Refresh
        // returns on _pending first, and ShowActivity owns its row 1).
        // ⚠ Only _Refresh writes these parts after this: ShowActivity clears row 1, so it must never run on a linked badge
        // (it does not: an observe badge is its own overlay, TerminalPage.AgentObserver.cpp's _pendingOverlays).
        // UI thread only. Throws what XAML element creation throws (winrt::hresult_error, std::bad_alloc).
        void _EnsureBadgeRowParts();
        // Agentmaster (UI_THREAD.md §20i item 6): register this overlay's id-filtered registry observer for the CURRENT
        // _sessionId (each notify of that session marshals one _Refresh to this UI thread; the callback holds the overlay
        // weakly). Initialize and RebindSummary call it; the caller detaches any previous observer first (_Detach), or two
        // observers would both refresh. The id is captured BY VALUE: a notify of the previous session that was already queued
        // when a rebind moved the observer still runs one _Refresh, which reads the NEW _sessionId — an early refresh of the
        // new session, never a render of the old one. No-op without a registry. Throws std::bad_alloc only.
        void _AttachObserver();
        // Agentmaster (UI_THREAD.md §20i item 6): start or stop the panel's 5-s timer so it runs exactly while the panel is
        // built, enabled AND seen (not Unseen). Change-gated through the timer's own IsEnabled: a Start on a running
        // DispatcherTimer would restart its interval. UI thread only. Throws only what DispatcherTimer's calls throw
        // (winrt::hresult_error).
        void _ApplySummaryTimer();
        void _WireHover(); // attach the pointer-over brighten handlers (idempotent; weak-captured)
        void _BuildActionsRow(); // lazily build the action buttons (folder + mail/queue + copy menu + pencil); placed in row 1 right after the status block by _Refresh, for a LINKED session
        void _SetExpanded(bool on); // dim<->bright the whole badge (driven by hover OR the copy-menu pinned state)
        void _CycleAutorunner(); // row-1 Autorunner button: flip this session's mode Paused <-> Auto (AutorunnerMode Off <-> Full); the user's explicit choice, so it cancels a pending interrupt resume, and a switch to Auto also resets the per-run send counter + releases the question-guard hold (mutates the shared registry; Rule #1). No-op with no live session. Throws std::bad_alloc only
        void _OpenFolder(); // row 3 folder button: open the session's working dir in Explorer (off-thread)
        void _QueueCurrentPrompt(bool clearBox); // row-1 MAIL button (between folder and copy): queue this session's UNSENT input-box draft into its Auto-Testing queue — the badge twin of the Manager compose row's envelope. Dev-or-debug + Claude only. clearBox (a PLAIN click) also REMOVES the draft from the input box after queueing (a move — PENDING_INPUT.md §8d); Shift+Click passes false to KEEP it (the historical copy, Rule #13)
        // The half of _QueueCurrentPrompt that queues and clears (PENDING_INPUT.md §8f): at once for a text that is whole, after the
        // user's "Queue it anyway" for one that still holds a paste label nobody can resolve. `text` = what the queue gets;
        // fromLive / pastesExpanded = for the log line only; clearBox = clear the input box once it is queued. UI thread.
        // Throws std::bad_alloc, and what _Refresh throws (winrt::hresult_error) — the prompt is queued by then.
        void _QueueDraftText(const std::wstring& text, bool fromLive, int pastesExpanded, bool clearBox);
        void _RefreshQueueButtonEnabled(const ::Agentmaster::SessionInfo& s); // _Refresh-driven: enable the MAIL button only while a draft actually exists (mirrors the "3 dots" / pendingInput), so a prominent toolbar button never silently no-ops on an empty box (the "dead button" trap)
        // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): keep row 3's "settling" cue honest when
        // the window simply RUNS OUT. The cue is drawn by _Refresh, which runs on registry notifies — but
        // the end of a settle window changes nothing in the registry, so without a wake-up the cue would
        // stay up after the hold released (until the send itself notified, or forever if another hold
        // took over). Arms a one-shot UI-thread timer that re-runs _Refresh just past the window's end;
        // remainingMs <= 0 stops a pending one. Restarting it on every _Refresh is intended: the newest
        // computation of the remaining time always wins. UI thread only; never throws (a timer failure
        // only costs the cue's self-clear and is logged).
        //   remainingMs — the settle time left for the next prompt (StateSettleRemainingMs), or 0.
        void _ArmSettleRefresh(int64_t remainingMs);
        // Agentmaster (the automatic restart's row, 2026-11-25): build the row's two buttons once, for a LINKED session (Initialize),
        // with weak-captured handlers that call the page's wired ones. Never throws past a logged catch (a failure only loses
        // the buttons; the row's text still shows the plan).
        void _BuildRestartRow();
        // Show, update or hide the restart row from the session's published plan (_Refresh-driven): visible while the session is
        // in Error with a due time or a hold; its countdown ticks once a second (_restartTimer) only while it waits for a time.
        //   s — the session's record.
        // Never throws past a logged catch.
        void _RefreshRestartRow(const ::Agentmaster::SessionInfo& s);
        // Write the row's text for NOW from the stored plan (the countdown's tick, and _RefreshRestartRow). Never throws past a
        // logged catch.
        void _UpdateRestartText();
        void _CopyField(int which); // row 3 copy menu: 0=Session Id 1=Copy Path 2=Copy Branch 3=Claude CLI 4=Codex CLI 5=Transcript 6=Summary (full textual box)
        void _BuildSummaryPanel(); // build the summary panel element (the 2nd slot), collapsed
        void _SetSummaryContent(const std::wstring& text); // fill the panel StackPanel: text runs -> TextBlocks (wrapping; the "* item" file/skill lists NoWrap + clipped), separator sentinels -> full-width Border rules, each numbered conversation line -> a row matched to _summaryPromptRows in the order the text drew them (kSummaryListOrder: newest first, so the top line is the LAST row; ▸ jump button when its headIndex >= 0), each session-separator line -> the clickable id rule matched the same way to _summarySeparatorRows
        // Agentmaster (the summary's conversation chain): build the clickable SESSION SEPARATOR drawn at the
        // boundary of an earlier session's last prompt — a thin rule carrying the first 8 characters of
        // `row.sessionId`, led by "fork " when the session that continued it is a fork of it (SummarySeparatorLabel).
        // The list reads newest first (kSummaryListOrder, 2026-11-28), so the session the rule names owns the part
        // BELOW it and its successor the part ABOVE it. A click copies the FULL id (with the copy chime) and pops the
        // tooltip "Copied the session id of the conversation below"; hovering shows which session the part below
        // belongs to and how the session above continued it (the side words from SummaryEarlierPartSide /
        // SummaryLaterPartSide). UI thread only; throws only what XAML element creation throws (the caller renders
        // on the UI thread).
        //   row — the separator row (sessionId non-empty; continuedBy picks the rule's "fork" word, and with
        //         the title feeds the hover text).
        // Returns the element to append to the panel body.
        winrt::Windows::UI::Xaml::UIElement _MakeSessionSeparator(const SummaryConversationRow& row);
        void _UpdateTimesLine(); // re-render the live "age / last user msg / last activity" ago line (DispatcherTimer-driven)
        void _ApplySummaryVisibility(); // show the 2nd pane only when enabled AND non-empty (content rows or a times line); else collapse it
        void _ApplySummarySize(bool forced = false); // re-apply the panel size from the size fractions + cached pane size: at rest MaxWidth/MaxHeight only (fit content); forced==true (mid grip-drag) ALSO pins explicit Width/Height so the panel grows PAST its own content up to the shared max, then snaps back on release
        double _CurrentSummaryWidthPx() const; // the panel's current effective max width in px (fraction*pane, or the 20% default)
        double _CurrentSummaryHeightPx() const; // the scroll viewport's current effective max height in px (fraction*pane, or min(480, 0.75*pane))
        void _OnSummaryDragMove(double pointerX, double pointerY); // live grip-drag: update the dragged size fraction(s) from the pointer delta + re-apply
        void _OnSummaryDragEnd(const winrt::Windows::Foundation::IInspectable& sender); // grip-drag release: release pointer capture + persist via the resize handler
        void _ToggleSummary(); // pencil button: invoke the page handler (flips the GLOBAL showSummaryPanel)
        void _ToggleSummaryWrap(); // wrap-line button: invoke the page handler (flips the GLOBAL summaryPanelWrapNewlines)
        void _UpdateSummaryWrapButtonVisual(); // recolor the wrap-line icon: dim (off) / lighter (on), per _summaryWrapNewlines
        void _ToggleSummaryTruncate(); // truncate button: invoke the page handler (flips the GLOBAL summaryPanelTruncate)
        void _UpdateSummaryTruncateButtonVisual(); // recolor the truncate icon: dim (off) / lighter (on), per _summaryTruncate
        std::wstring _SummarySelectedText(); // the text the user selected in the summary panel (title / times / body runs) — feeds + gates the context menu's "Copy Selected Text"
        void _WireSummaryContextMenu(const winrt::Windows::UI::Xaml::FrameworkElement& el, int promptIndex); // attach the shared summary context menu to one panel element, remembering WHICH numbered conversation row (an index into _summaryPromptRows; -1 == none) a right-click there is about — gates + feeds the menu's "Copy Prompt"
        void _ToggleSummaryHistory(); // ⏮ button: invoke the page handler (flips the GLOBAL summaryPanelShowHistory)
        void _UpdateSummaryHistoryButtonVisual(); // recolor the ⏮ icon: dim (off) / lighter (on), per _summaryShowHistory
        void _UpdateSummaryPencilVisual(); // recolor the badge PENCIL: dim (panel off) / lighter (on), per _summaryEnabled — the pencil always visibly answers its click, even on a tab whose panel has nothing to render
        void _EnsureSummaryPlaceholder(); // when the panel is ENABLED but has NOTHING to render (a never-prompted session has no transcript; an unreconciled Codex has no rollout), show ONE dim placeholder line instead of collapsing — an invisible toggle reads as a dead button
        void _RefreshSummary(); // refresh button: force a re-analyze+render NOW (reset the mtime gate + re-pull) — a local action, no global setting
        // _Refresh-driven: show/hide (per _summaryEnabled) + (re)load when grown.
        // Agentmaster (UI_THREAD.md §20i item 6): the request goes through DecideSummaryRefresh (SummaryPacing.h): an Unseen
        // panel sleeps (nothing at all — the title sync included), a load in flight takes the request over (AfterLoad), a
        // growth already seen waits for its gap (WaitForGap), otherwise a load starts with its "not before" tick so the worker
        // can defer the analysis (DecideSummaryLoad).
        //   s       — the session's record (a registry copy).
        //   catchUp — the panel just came back into view (SetSummaryView): never paced; while a load is in flight the
        //             completion's re-run inherits it (_summaryCatchUpPending).
        // Throws winrt::hresult_error (a XAML call) and std::bad_alloc.
        void _UpdateSummary(const ::Agentmaster::SessionInfo& s, bool catchUp = false);
        // analyze + render off-thread (wrapNewlines: preserve message newlines vs literal \n; truncate: limit each message; showHistory: list the WHOLE conversation — the earlier sessions (TranscriptTurns.h CollectConversationUpstream, cached engine-side per transcript) and the pre-/compact parts — numbered as one), set text on the UI thread. registry: the recorded-predecessor + title lookups (the /clear and /handover links live on the session records). forkParentId: a never-messaged fork has no own transcript yet — fall back to the parent's (the fork inherits it verbatim until its first message)
        // Agentmaster (UI_THREAD.md §20i item 6): notBeforeTick — the GetTickCount64 instant before which a GROWN transcript is
        // not analyzed (SummaryNextAnalysisTick; 0 = no wait: a catch-up, or no analysis yet): the worker defers past it
        // (DecideSummaryLoad), keeping the rendered content and write time, and the completion records the deferral. The
        // load also measures its analysis (the pacing's "last pass") and remembers the overlay's generation when it starts:
        // a completion whose generation moved (RebindSummary) drops its result untouched.
        winrt::fire_and_forget _LoadSummaryAsync(std::wstring transcriptPath, bool codex, std::wstring sessionId, std::wstring forkParentId, std::wstring cwd, std::wstring liveGlyph, std::wstring liveLabel, int64_t mtime, bool wrapNewlines, bool truncate, bool showHistory, std::shared_ptr<::Agentmaster::SessionRegistry> registry, uint64_t notBeforeTick);

        std::wstring _sessionId;
        bool _pending{ false }; // registry-less "observe" badge (a shell / unresolved claude — no linked session)
        bool _hovering{ false }; // pointer is currently over the badge
        bool _pinned{ false }; // the copy menu is open — keep expanded even after the pointer leaves
        bool _hoverWired{ false }; // _WireHover ran once (Initialize / first ShowActivity)
        double _restOpacity{ 0.50 }; // GLOBAL AppSettings::tabOverlayRestOpacity mirror (dim, at rest) — page-driven (seed + Save/broadcast)
        double _hoverOpacity{ 1.0 }; // GLOBAL AppSettings::tabOverlayHoverOpacity mirror (bright, on hover / copy-menu-open) — page-driven
        int _tabColorMode{ 0 }; // GLOBAL AppSettings::tabColorMode mirror as int (0 == WorkingDirectory) — page-driven; keys the EFFECTIVE work dir the subline/Open Path/Copy Path show (SetTabColorMode)
        std::wstring _modelFamiliesCsv; // GLOBAL AppSettings::modelFamilies mirror (raw csv; parsed per refresh) — page-driven; the family words row 1's model shortener recognizes for a bare --model alias (SetModelFamilies)
        bool _globalPauseShown{ false }; // Scheduler::GlobalPaused() mirror (the Manager toolbar's "Pause Prompt Queue Runner") — page-driven: seeded on attach, then set by the window's global-pause listener. true => row 1's mode button reads "<current> (Off globally)" and row 3 drops its "settling" cue. Display only; false until the page says otherwise (SetGlobalPauseShown)
        std::wstring _lastActivitySig; // last kind rendered by ShowActivity (skip redundant re-renders)
        std::shared_ptr<::Agentmaster::SessionRegistry> _registry;
        uint64_t _observerToken{ 0 }; // ::Agentmaster::ObserverToken (uint64_t; avoid the header here)
        winrt::Windows::System::DispatcherQueue _dispatcher{ nullptr };

        winrt::Windows::UI::Xaml::Controls::Border _root{ nullptr };
        winrt::Windows::UI::Xaml::Controls::StackPanel _stack{ nullptr }; // vertical: row 1 / row 2 / row 3
        winrt::Windows::UI::Xaml::Controls::StackPanel _row1{ nullptr }; // row 1: a horizontal strip of DISCRETE, individually-tooltipped parts (model · status · [actions] · Autorunner[button] · queue · link), kept and edited in place on a linked badge (_EnsureBadgeRowParts, TAB_OVERLAY.md §13m)
        winrt::Windows::UI::Xaml::Controls::StackPanel _row2{ nullptr }; // row 2: the dir/branch label only ("<root workdir folder>/<branch>")
        winrt::Windows::UI::Xaml::Controls::TextBlock _subline{ nullptr }; // row 2 label: "<root workdir folder>/<branch>"
        winrt::Windows::UI::Xaml::Controls::StackPanel _actions{ nullptr }; // row 1: folder + mail + copy + pencil buttons — ALWAYS shown, just after the status block
        winrt::Windows::UI::Xaml::Controls::Button _queueBtn{ nullptr }; // row 1: the MAIL button (queue the unsent draft); null on a release / Codex badge (never built). _Refresh enables it only while a draft exists (_RefreshQueueButtonEnabled)
        // Row 3 (Agentmaster): a preview of the NEXT queued prompt waiting to be sent — the hourglass +
        // the first line of the first Pending prompt (the one DecideAdvance would fire next), capped at
        // 300 chars (a longer first line, or any further lines, ends with "..."). Wraps + width-capped so
        // a long prompt can't balloon the HUD; hidden when nothing is queued (and on observe badges).
        winrt::Windows::UI::Xaml::Controls::TextBlock _promptLine{ nullptr };

        // Agentmaster (TAB_OVERLAY.md §13m, the owner's pick "Edit the rows in place", 2026-12-04): row 1's KEPT parts and row
        // 3's runs, built once by _EnsureBadgeRowParts (null until the first linked _Refresh, and on observe and summary-only
        // overlays). A part that has nothing to say is Collapsed — a StackPanel lays a collapsed child out at no size and UI
        // Automation leaves it out, exactly as the old rebuild left it out of the strip.
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1Model{ nullptr }; // the current model ("fable-5"), dim; collapsed until known
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1Status{ nullptr }; // the state glyph + label (two runs), one tooltip
        winrt::Windows::UI::Xaml::Documents::Run _row1StatusGlyph{ nullptr }; // the colored state glyph (StateGlyph, StateColor)
        winrt::Windows::UI::Xaml::Documents::Run _row1StatusLabel{ nullptr }; // " <state label>" in the badge's light text color
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1ModeSep{ nullptr }; // "  ·  " before the mode button; always shown
        winrt::Windows::UI::Xaml::Controls::Button _row1Mode{ nullptr }; // the Prompt Queue Runner button (am.badge.<key>.mode): a click flips Paused <-> Auto
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1ModeText{ nullptr }; // the button's content (click-through); its Foreground is the mode color
        winrt::Windows::UI::Xaml::Documents::Run _row1ModeCurrent{ nullptr }; // the mode words ("Auto", "Paused → Auto"); no color of its own (the TextBlock's)
        winrt::Windows::UI::Xaml::Documents::Run _row1ModeOffGlobally{ nullptr }; // " (Off globally)" in the Paused gray while the global pause is on; empty otherwise (an empty run draws and names nothing)
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1QueueSep{ nullptr }; // "  ·  " before ⏳N; shown with it
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1Queue{ nullptr }; // "⏳N" while prompts are Pending
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1LinkSep{ nullptr }; // "  ·  " before the link state; shown with it
        winrt::Windows::UI::Xaml::Controls::TextBlock _row1Link{ nullptr }; // "observe" / "unlinked" while not bound; collapsed for a linked session
        winrt::Windows::UI::Xaml::Documents::Run _promptCue{ nullptr }; // row 3's hold cue: "❓ held — answer the question  " (dark orange), "settling  " (steel blue) or empty
        winrt::Windows::UI::Xaml::Documents::Run _promptGlass{ nullptr }; // row 3's "⏳ " (goldenrod), constant
        winrt::Windows::UI::Xaml::Documents::Run _promptText{ nullptr }; // row 3's preview (the first line, ≤ 300 chars); the TextBlock's light gray

        // Agentmaster (TAB_OVERLAY.md §13m): what rows 1-3 SHOW now, so _Refresh writes a property only when its value moved
        // (the side panel's cards keep the same kind of record). Each field starts as the built element shows it, or at a
        // "nothing yet" value that makes the first repaint write it. ⚠ Only _Refresh writes the rows of a linked badge; a new
        // writer of these elements must update this record too, or the next repaint skips a value it thinks is shown.
        struct BadgeRowsShown
        {
            std::wstring model; // row 1's model text; empty = the part is collapsed (as built)
            int state{ -1 }; // row 1's status: the SessionState shown, as an int; -1 = nothing yet
            std::wstring modeText; // the mode words shown; written on the first repaint (empty is never a mode)
            uint32_t modeArgb{ 0 }; // the mode text's color, 0xAARRGGBB; 0 = nothing yet (every mode color is opaque)
            int offGlobally{ -1 }; // 1 = " (Off globally)" and the pause-first tooltip, 0 = neither, -1 = nothing yet
            int pauseCause{ -1 }; // the RunnerPauseCause the mode button's tooltip names, as an int; -1 = nothing yet
            int pending{ 0 }; // row 1's ⏳N: the count shown; 0 = the part and its separator collapsed (as built)
            int link{ 0 }; // row 1's link state: 0 = nothing shown (bound; as built), 1 = "observe", 2 = "unlinked"
            int queueEnabled{ -1 }; // the mail button's IsEnabled: 1 / 0; -1 = nothing yet (the button is built disabled)
            std::wstring subline; // row 2's text; empty = collapsed (as built)
            std::wstring sublineTip; // row 2's tooltip as last set
            int promptCue{ 0 }; // row 3's cue: 0 none (the cue run's empty text, as built), 1 held, 2 settling
            std::wstring promptPreview; // row 3's preview text; empty = the row is collapsed (as built)
            std::wstring promptTip; // row 3's tooltip as last set
        };
        BadgeRowsShown _shown;
        bool _actionsPlaced{ false }; // _actions sits in row 1 (right after the status): set by _EnsureBadgeRowParts, which places a late-built _actions on a later repaint

        // Summary panel (the 2nd slot): a scrollable box, shown while the global showSummaryPanel is ON.
        // The body is a StackPanel (not one TextBlock) so separators can be full-width Border rules.
        winrt::Windows::UI::Xaml::Controls::Border _summaryRoot{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock _summaryTitleText{ nullptr }; // pinned TOP row (above the times line + the numbered messages): the tab/session title (SessionInfo.title)
        winrt::Windows::UI::Xaml::Controls::TextBlock _summaryTimesText{ nullptr }; // pinned top (left): the live "ago" times line
        winrt::Windows::UI::Xaml::Controls::FontIcon _summaryWrapIcon{ nullptr }; // pinned top (right): the wrap-line toggle glyph — recolored by _UpdateSummaryWrapButtonVisual
        winrt::Windows::UI::Xaml::Controls::FontIcon _summaryTruncateIcon{ nullptr }; // pinned top (right, LEFT of the wrap toggle): the truncate toggle glyph — recolored by _UpdateSummaryTruncateButtonVisual
        winrt::Windows::UI::Xaml::Controls::FontIcon _summaryHistoryIcon{ nullptr }; // pinned top (right, LEFTMOST): the ⏮ whole-conversation toggle glyph — recolored by _UpdateSummaryHistoryButtonVisual
        winrt::Windows::UI::Xaml::Controls::Button _summaryHistoryBtn{ nullptr }; // the ⏮ toggle button — Collapsed unless the loaded summary HAS earlier history (an earlier session in the chain, or a part before a /compact)
        winrt::Windows::UI::Xaml::Controls::FontIcon _summaryPencilIcon{ nullptr }; // the badge action-row PENCIL glyph (summary-panel toggle) — recolored by _UpdateSummaryPencilVisual so the toggle state reads at the click point
        winrt::Windows::UI::Xaml::Controls::StackPanel _summaryStack{ nullptr };
        // Right-click "Copy Summary" context menu — built once (_BuildSummaryPanel) and shared as the
        // ContextFlyout of the panel root AND every selectable text block it renders (title / times line /
        // body runs), so a right-click anywhere on the panel offers the full-box copy (== _CopyField(6),
        // the same action as the badge copy menu's "Summary" item). Right-clicking a NUMBERED message row
        // additionally offers "Copy Prompt" (that one prompt, verbatim) — see _WireSummaryContextMenu.
        winrt::Windows::UI::Xaml::Controls::MenuFlyout _summaryContextMenu{ nullptr };
        // The numbered conversation row the LAST context-menu request landed on — an index into
        // _summaryPromptRows (-1 == the right-click wasn't on a numbered row) — written by
        // _WireSummaryContextMenu's per-element handler BEFORE it shows the menu, read by the menu's
        // Opening to gate + fill "Copy Prompt" (any row: an earlier session's prompt copies too).
        int _ctxPromptIndex{ -1 };
        winrt::Windows::UI::Xaml::DispatcherTimer _summaryTimer{ nullptr }; // drives the live times line; self-stops when the overlay is gone
        // One-shot re-draw at the end of a STATE SETTLE window (_ArmSettleRefresh, DELIVERY.md §16). Built
        // lazily on the first settling cue; like _summaryTimer its Tick captures only a weak ref and stops
        // itself once the overlay is gone, so the destructor never has to Stop() it off the UI thread.
        winrt::Windows::UI::Xaml::DispatcherTimer _settleTimer{ nullptr };
        std::wstring _summaryPath; // cached resolved transcript path (resolve once)
        int64_t _summaryMtime{ 0 }; // last-loaded transcript mtime — reload only when it grows
        int64_t _summaryCreatedMs{ 0 }; // times line: conversation start (unix ms) — "age"
        int64_t _summaryLastUserMs{ 0 }; // times line: last real user prompt (unix ms) — "last user msg"
        int64_t _summaryLastActivityMs{ 0 }; // times line: last transcript entry (unix ms) — "last activity"
        // Agentmaster (subagent activity): the registry's SUBAGENT-FOLDED last-activity
        // (SessionInfo::convLastActivityUnixMs) — captured synchronously by _UpdateSummary from the live
        // snapshot and max()'d into the "last activity" the times line shows. The panel's OWN sources
        // (_summaryLastActivityMs from the transcript tail + the parent file's mtime) read the PARENT
        // <id>.jsonl only, which stays quiescent while a Task/Agent subagent runs (its work streams to
        // <id>/subagents/*.jsonl) — so without this the times line froze ("looks idle while working")
        // even as the badge showed Running. 0 == unknown (a harmless no-op in the max).
        int64_t _summaryConvLastActivityMs{ 0 };
        bool _summaryLoading{ false }; // one analyze+render in flight at a time
        bool _summaryWrapDirty{ false }; // a wrap-mode toggle landed while a load was in flight — re-render when it completes
        bool _summaryTruncateDirty{ false }; // a truncate-mode toggle landed while a load was in flight — re-render when it completes
        bool _summaryHistoryDirty{ false }; // a ⏮ (whole-conversation) toggle landed while a load was in flight — re-render when it completes
        bool _summaryReloadPending{ false }; // a content refresh was requested (the transcript may have grown) WHILE a load was in flight — re-check on completion so the growth isn't dropped (the early-return otherwise relies on a "next _Refresh" that may never come once the session goes idle)
        bool _summaryEnabled{ false }; // mirror of the GLOBAL AppSettings::showSummaryPanel (page-driven)
        bool _summaryWrapNewlines{ false }; // mirror of the GLOBAL AppSettings::summaryPanelWrapNewlines (page-driven): preserve message newlines vs literal \n
        bool _summaryTruncate{ true }; // mirror of the GLOBAL AppSettings::summaryPanelTruncate (page-driven, default ON): ON=cap each message (6 lines if wrapped, else 500 chars); OFF=show every message in full
        bool _summaryShowHistory{ true }; // mirror of the GLOBAL AppSettings::summaryPanelShowHistory (page-driven, default ON): ON=list the WHOLE conversation (earlier sessions + pre-/compact parts) as one numbered list; OFF=only the part after the last compaction
        // Agentmaster (UI_THREAD.md §20i item 6, the owner's pick "A + incremental analysis"): the summary panel's view, pacing
        // and generation (SummaryPacing.h has the rules).
        bool _summaryOnly{ false }; // a SUMMARY-ONLY overlay (the side panel's; the SummaryOnly constructor): no badge element exists (_row1, _root, … stay null), Initialize builds only the summary panel, _Refresh refreshes only the summary
        ::Agentmaster::SummaryView _summaryView{ ::Agentmaster::SummaryView::Foreground }; // how much of the user's view the panel has (SetSummaryView); Unseen sleeps. Foreground by default = the behavior before the views
        bool _summaryGrowthDeferred{ false }; // the last completed load saw the transcript GROW but deferred its analysis (the gap had not passed): requests before _SummaryNextAnalysisTick start no load; the first tick past it analyzes
        bool _summaryCatchUpPending{ false }; // a CATCH-UP request (a move back into view) arrived while a load was in flight: that load's completion re-runs it as a catch-up (never paced)
        uint64_t _summaryAnalyzedAtTick{ 0 }; // GetTickCount64 at the END of this session's last analysis (0 = none yet): the pacing gap counts from it
        uint64_t _summaryLastPassMs{ 0 }; // how long that analysis took on the worker (the analysis and the text render), in ms — the gap is at least 4x it
        uint64_t _summaryGeneration{ 0 }; // bumped by RebindSummary; each load remembers it at its start, and a completion whose generation moved drops its result (it was for the previous session)
        // The pacing gap for the panel's CURRENT view and last analysis: SummaryAnalysisGapMs. Never throws.
        uint64_t _SummaryAnalysisGapMs() const noexcept;
        // The tick before which a grown transcript is not analyzed again: SummaryNextAnalysisTick (0 = no analysis yet). Never
        // throws.
        uint64_t _SummaryNextAnalysisTick() const noexcept;
        // (The earlier sessions are NOT memoized here: TranscriptTurns.h CollectConversationUpstream keeps
        // its own process-wide cache, keyed by the transcript and its recorded link — so the side panel,
        // whose one overlay is rebound to each selected session (RebindSummary), and every per-tab panel share
        // one walk per session.)
        std::function<void()> _onToggleSummary; // pencil -> page (flip the global setting + broadcast)
        std::function<void()> _onToggleSummaryWrap; // wrap-line icon -> page (flip the global newline setting + broadcast)
        std::function<void()> _onToggleSummaryTruncate; // truncate icon -> page (flip the global truncate setting + broadcast)
        std::function<void()> _onToggleSummaryHistory; // ⏮ icon -> page (flip the global whole-conversation setting + broadcast)

        // Agentmaster (SIDE PANEL): FILL-THE-HOST layout mode (SetSummaryFillHost — must be set before
        // Initialize builds the panel). true => stretch to the pushed pane (host slot) size, no grips,
        // fractions ignored; false (default) => the classic anchored/content-hugging per-tab panel.
        bool _summaryFillHost{ false };
        // Coalesces the fill mode's root-SizeChanged re-apply onto ONE clean dispatcher tick (the
        // _PositionTagBadges discipline): mutating MaxHeight synchronously inside a layout-driven
        // handler risks XAML's E_LAYOUTCYCLE fail-fast, so SizeChanged only queues; the tick applies.
        bool _summaryFillReapplyQueued{ false };

        // Summary panel RESIZE (TAB_OVERLAY.md): the panel is anchored top-right; left/bottom/corner
        // grips drag it bigger (left=width, bottom=height, corner=both). Size is kept as FRACTIONS of
        // the pane (0 == auto) so it scales with the window; the page persists them GLOBALLY.
        winrt::Windows::UI::Xaml::Controls::ScrollViewer _summaryScroll{ nullptr }; // the body scroller — its MaxHeight is the panel's height control
        double _summaryWidthFraction{ 0.0 }; // 0 == auto (20% cap); else explicit width fraction of the pane (0.08..0.5)
        double _summaryHeightFraction{ 0.0 }; // 0 == auto (content up to min(480,0.75*pane)); else explicit height fraction (0.06..0.75)
        bool _summarySizeLocalOverride{ false }; // a SHIFT-resize detached THIS tab from the shared/global size: it keeps its own size + ignores broadcasts until the next no-Shift drag re-attaches it
        double _summaryPaneW{ 0.0 }; // last pane width pushed by the host (px)
        double _summaryPaneH{ 0.0 }; // last pane height pushed by the host (px)
        bool _summaryDragging{ false }; // a grip drag is in flight
        bool _summaryDragLeft{ false }; // the in-flight drag adjusts width (left edge / corner)
        bool _summaryDragBottom{ false }; // the in-flight drag adjusts height (bottom edge / corner)
        bool _summaryDragShift{ false }; // SHIFT held at this drag's START => a LOCAL-only resize (ephemeral; not persisted, not broadcast)
        double _summaryDragStartX{ 0.0 }; // pointer X at press (island-relative)
        double _summaryDragStartY{ 0.0 }; // pointer Y at press
        double _summaryDragStartW{ 0.0 }; // panel width px at press
        double _summaryDragStartH{ 0.0 }; // scroll viewport height px at press
        std::function<void(double, double)> _onResizeSummary; // grip release -> page (persist the fractions globally + broadcast)

        // Agentmaster (SUMMARY_JUMP.md): the CURRENT session's analyzer prompt list (SessionSummary::userMsgs),
        // in order — the list the JUMP resolver and alt+up/down navigate, so a row's headIndex resolves to
        // the right prompt. Refreshed by _LoadSummaryAsync alongside the rendered text. Empty for Codex / no
        // transcript (no jump buttons then).
        std::vector<std::wstring> _summaryUserMsgs;
        // Agentmaster (the summary's conversation chain): the rows the CURRENT render was built from, split
        // by kind, each in TIME order — _summaryPromptRows[k] is the prompt numbered " k+1. " (what its Copy
        // Prompt copies), _summarySeparatorRows[j] the j-th separator of the conversation. The text draws them
        // in kSummaryListOrder (newest first since 2026-11-28: the top numbered line is the LAST prompt row);
        // _SetSummaryContent matches the drawn lines back to them in that drawn order (SummaryDisplayIndex). Set
        // by _LoadSummaryAsync's publish BEFORE _SetSummaryContent.
        std::vector<SummaryConversationRow> _summaryPromptRows;
        std::vector<SummaryConversationRow> _summarySeparatorRows;
        // Agentmaster (the summary's conversation chain): the text the panel body was last built from. A
        // reload whose text AND rows are unchanged (an assistant-only write: the prompts, files and tasks
        // read the same) skips the rebuild — with the whole conversation listed the body can hold many
        // hundreds of rows, and rebuilding them unchanged would also reset the panel's scroll position.
        std::wstring _summaryRenderedText;
        std::function<int(const std::vector<std::wstring>&, int)> _onJumpToPrompt; // jump button -> page (resolve control + center the view); returns the row or -1
        std::function<std::vector<int>(const std::vector<std::wstring>&)> _onResolveEligibility; // -> page: a row per prompt (-1 == not on screen), for icon dimming
        std::function<void(bool)> _onAdjacentPrompt; // row-2 ↑/↓ buttons -> page (_ScrollAdjacentPrompt: scroll to prev/next off-screen prompt + highlight + boundary sound)
        std::function<std::wstring()> _onReadLiveDraft; // copy menu "Copy Current Prompt" -> page (read this session's input box out of the live buffer; "" when unreadable — the remembered draft then wins)
        std::function<void()> _onClearDraft; // MAIL button (plain click) -> page (_ClearLiveDraftForSession: remove the draft from the input box after queueing — a move; Shift+Click skips this)
        std::function<void(const std::wstring&, std::function<void()>)> _onQueueWithoutPaste; // MAIL button -> page (_AskQueueWithoutPaste: the draft holds a paste label with no text behind it; the 2nd argument queues it anyway)
        std::function<void()> _onShowTranscript; // copy menu "Transcript ▸ Show" + summary panel "Show Transcript" -> page (_ShowTranscriptOverlayForSession: the window-level transcript reading view)
        // Agentmaster (the automatic restart's row, 2026-11-25 — the user's "Tab badge countdown"):
        winrt::Windows::UI::Xaml::Controls::StackPanel _restartRow{ nullptr }; // the row: its text, then (a linked session) ⟳ Restart now · ✕ Stop; collapsed without a plan
        winrt::Windows::UI::Xaml::Controls::TextBlock _restartText{ nullptr }; // "⟳ restarts by itself in 4:26 · try 2 · Overloaded (529)" / "⏸ restart waits: …"
        winrt::Windows::UI::Xaml::Controls::Button _restartNowBtn{ nullptr }; // ⟳ Restart now -> _onAutoRestartNow (built by _BuildRestartRow)
        winrt::Windows::UI::Xaml::Controls::Button _restartStopBtn{ nullptr }; // ✕ Stop auto-restart -> _onAutoRestartStop
        winrt::Windows::UI::Xaml::DispatcherTimer _restartTimer{ nullptr }; // the 1-s countdown, running ONLY while the row waits for a time (one tab at a time in practice); its Tick holds this overlay weakly and stops itself once the overlay is gone
        int64_t _restartDueUnixMs{ 0 }; // the published due time the countdown counts to (0 = none)
        int _restartTry{ 0 }; // the restart's number in its series
        std::wstring _restartHold; // why it is held ("" = waits for its time)
        std::wstring _restartLabel; // AutoRestartErrorLabel of the error ("Overloaded (529)")
        bool _restartInPlace{ false }; // 2026-12-21: the try CONTINUES the session in place (SessionInfo::autoRestartInPlace — its background work keeps running): "⟳ continues by itself in …", the button reads "⟳ Continue now"
        std::function<void()> _onAutoRestartNow; // ⟳ Restart now -> page (TerminalPage::_AutoRestartNow)
        std::function<void()> _onAutoRestartStop; // ✕ Stop auto-restart -> page (TerminalPage::_AutoRestartStop)
        // The jump buttons of the currently-rendered panel, paired with their prompt's index in _summaryUserMsgs
        // (a row's headIndex), so _RefreshJumpEligibility can dim the ones whose prompt no longer resolves.
        // Rebuilt each _SetSummaryContent.
        std::vector<std::pair<int, winrt::Windows::UI::Xaml::Controls::Button>> _jumpButtons;
        // Resolve all prompts -> set each jump button's opacity (match vs dim); SUMMARY_JUMP.md.
        // EXPENSIVE (O(prompts x 1.2M-char buffer window), ~0.3s on a 200+-prompt conversation), so the
        // periodic callers are gated: `force == false` runs ONLY on the FOCUSED tab and at most once per
        // kJumpEligibilityMinIntervalMs. `force == true` is for user actions + the focus transition, where
        // the answer must be current immediately (and is usually free — ControlCore's epoch cache returns
        // the previous rows outright when neither the buffer nor the prompt list moved).
        void _RefreshJumpEligibility(bool force = false);
        // The floor between two PERIODIC eligibility resolves (2m30s). Before this gate existed the panel's
        // own 5 s tick x every linked tab (the "visible-only" comment was never enforced) x a 244-prompt
        // conversation saturated the UI thread permanently — the 2026-07-19 release freeze.
        static constexpr int64_t kJumpEligibilityMinIntervalMs = 150'000;
        bool _tabFocused{ false }; // is this overlay's tab the window's selected one? (page-driven, SetTabFocused)
        std::chrono::steady_clock::time_point _lastJumpEligibilityRun{}; // last resolve; default == epoch, so the first call always runs
        // The numbered-message ROW containers (the 2-col Grid) that HAVE a prompt index in _summaryUserMsgs
        // (headIndex >= 0), paired with it, so HighlightSummaryMessage (fed by the ▸ button and alt+up/down,
        // both in _summaryUserMsgs indices) can paint a band behind the jumped-to row. A row of an earlier
        // session that this session's transcript does not hold is never a jump target, so it is not listed.
        // Rebuilt each _SetSummaryContent.
        std::vector<std::pair<int, winrt::Windows::UI::Xaml::Controls::Grid>> _summaryMsgRows;
        int _highlightedMsgIndex{ -1 }; // the last jumped-to message (0-based), re-applied across re-renders; -1 == none
        void _ApplySummaryHighlight(); // paint the band on _highlightedMsgIndex's row, clear the rest (SUMMARY_JUMP.md)
    };
}
