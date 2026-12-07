// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the TRANSCRIPT OVERLAY: a session's conversation, rendered as Markdown, in a reading
// view laid over the whole window. Opened by "Show Transcript" (directly below "Copy ▸" in the WT tab
// menu and the Agent Manager's board / tree / side-panel session menu, below "Copy Session Id" in the
// EXTERNAL tree menu, in the summary panel's right-click menu) and by "Copy ▸ Transcript ▸ Show" (the
// first item of every Transcript submenu, the per-tab badge's included). doc/agentmaster/
// TRANSCRIPT_OVERLAY.md is the full description (entries, rendering rules, closing, logs, limits).
//
// Shape: a card 90% of the window wide and 80% tall, centered over a dimmed backdrop that covers the
// page (the terminal, the Agent Manager page, or the Sessions page — "wherever you are"). The card has a
// header (title · Code colors · Chain · Wrap · Copy · Refresh · Full screen · Close), one TAB per transcript detail level in the Copy menu's
// order (Default · Max · Full · Compact · Minimal), a separator, the three BOX TABS (Custom · User Only ·
// Assistant Only — below), a second separator, the DIFF tab (below), the (i) level guide, an "Expand all" switch for
// the level's folded tool calls,
// the box tabs' row of check boxes (shown only on those tabs), and a scrolling body with the two JUMP
// buttons in its bottom-right corner (below). It opens at the tab the user LAST PICKED, in any window: every tab pick
// is remembered in settings.json (AppSettings::transcriptOverlayLevel, a freshest-disk read-modify-write
// done here) and every open reads it back fresh — Default until a first pick.
//
// THE BOX TABS (TRANSCRIPT_OVERLAY.md §3j; the rules in AgentMaster/TranscriptViews.h): Custom shows both sides of
// each turn, User Only the user's own messages (no final reply, no teammate's message; a turn with nothing of
// theirs is skipped), Assistant Only Claude's side (no message that reached a turn) — each starting from Minimal.
// Above the body a row of TWELVE BOXES, one per feature the higher levels add, grouped by the level they come from
// (Compact · Default · Full · Max), adds any of them to the tab on screen; every box ticked on Custom is exactly Max.
// A box that would change nothing is greyed with its tick kept (the Full / Max call details while the full call
// lines are off; the one-line call reasons while they are on). Each tab keeps its OWN boxes, remembered in
// settings.json for every window (AppSettings::transcriptOverlay<Tab>Boxes, the same freshest-disk RMW per click).
// A click re-renders that tab off the UI thread and keeps the reader on the same turn: the turn whose heading was at
// the top of the view is scrolled back to the top the moment the new render builds it (_ToggleBox → _Pump).
//
// THE DIFF TAB (TRANSCRIPT_OVERLAY.md §3l; after a second separator, key 9): the conversation with the code it changed.
// Its text is TranscriptTurns.h RenderTranscriptDiffFile's Markdown - every turn as Minimal draws it, one "`$` reason ×N"
// row per different Bash reason, one ```diff block per file the turn changed (its NET change, TranscriptDiff.h) - and the
// build draws that text differently: the Bash rows as chips with a count pill, each diff block as a GitHub-style card
// (_BuildDiffCard: a header bar with the file, +a -d, a Viewed box; numbered rows on red / green bands; an expand row
// above each hunk and below the last that reveals more lines read from the file AS IT IS NOW, marked with a yellow edge).
// Diff code WRAPS like every other line (the user's "word wrap without horizontal scrollbar"): each line is a grid row, its
// numbers cell beside a wrapping code cell, so a long line continues under its own code; no card scrolls sideways (with
// the ↵ toggle off, long lines are cut at the right edge like every other line). Left of the page an OUTLINE lists the
// turns that changed files with their files; a click jumps there, and the entry of the turn on top of the page is lit as
// it scrolls.
//
// THE JUMP BUTTONS: two small round buttons stacked in the body's bottom-right corner — ↑ (to the top) shows while
// the view is scrolled down from the top, ↓ (to the bottom) while there is more below; neither shows on a view too
// short to scroll. They show and hide through Opacity + IsHitTestVisible + IsTabStop, never Visibility, so the body
// never re-lays out for them. A ↓ FOLLOWS the real end until the last items are built and measured (the views are
// virtualized, so the end's height is an estimate until then; a wheel, a press or an upward key in the view cancels
// that), so it lands on the real last line.
//
// LINE WRAP: the header's ↵ toggle (the first of its buttons, ON by default) decides what a line wider
// than the body does. ON, it wraps at the body's right edge. OFF, it keeps its length and the part past
// the right edge is HIDDEN — not a sideways scroll away; real line breaks still break, and Copy still
// copies every character. The mechanism is one property per level view (ApplyWrapMode in the .cpp): the
// scroll view either hands its content the viewport's width or measures it at infinite width and clips
// it. Like the level it is GLOBAL: remembered in settings.json (AppSettings::transcriptOverlayWrapLines,
// the same freshest-disk read-modify-write) and read back on every open, in any window. A switch keeps the
// reader on the same passage (_SyncWrapMode), and a level that was hidden at the switch catches up — with
// its own passage kept — when it is shown again.
//
// FULL SCREEN (TRANSCRIPT_OVERLAY.md §3n; the user's picks of 2026-11-26): the header's ⛶ button, right before ✕ (and F11
// while the overlay is open, routed by the page), makes the transcript cover the WHOLE MONITOR its window is on, "like
// fullscreen does": the card spans every cell of the host (no margins, no rounded corners) and the page — told through
// SetFullScreenHandler — puts the window into Windows Terminal's own full screen for as long as the transcript holds it,
// restoring the window exactly as it was when the transcript leaves full screen or closes. The button's glyph turns into
// "Leave full screen". Like ↵ Wrap it is GLOBAL — remembered in settings.json (AppSettings::transcriptOverlayFullScreen,
// the same freshest-disk read-modify-write) and read back on every FRESH open, in any window. Esc steps back: in full
// screen the first Esc returns to the card (LeaveFullScreen; the remembered choice is left as it was), the next one
// closes. Only the button and F11 change what is remembered.
//
// FOLDED TOOL CALLS: at Default, Full and Max, in every turn the list of tool calls and remarks under
// "**● Claude**" (and under an agent entry's header) is folded into ONE summary row ("▸ 4 tool calls:
// Bash ×3, Write · 2 remarks", AgentMaster/MarkdownBlocks.h MdFindToolAreas); the reply under it stays
// open, so those views read like Compact with every call one click away. A click on the row opens /
// closes that list; "Expand all" opens every list of the level (and the lists built after it). A list
// with no call or remark (answers, compactions, an agent's messages) stays open, and a "(no tool calls)"
// list becomes a one-line note. Compact and Minimal never fold: Compact's lists ARE its point - each
// call's one-line reason (transcript_turns v10) - so the fold areas are found only from Default up.
//
// SESSION CHAIN LINKS: a transcript that continues earlier sessions (a fork, a plan restart) opens with
// the "Session chain" list — "session 1 · <id> — started …", "session 2 · <id> — forked from session 1 …"
// — and each session's part starts with a heading "Session N of M · …". Every "session N" in that list
// is a hyperlink: a click scrolls session N's heading to the top of the view (_JumpToSession) - the view
// is virtualized, so the jump goes by the estimated heights first and corrects itself to the heading's
// measured place once it is built there. Only a session with a heading gets a link (a one-session chain has none).
// The list, the headings and the mentions come from AgentMaster/MarkdownBlocks.h (MdFindSessionChain /
// MdFindSessionRefs / MdSessionHeadingNumber), found off the UI thread with the parse.
//
// THE CHAIN BUTTON (TRANSCRIPT_OVERLAY.md §3p; the user's ask of 2026-12-07 and picks): the header's chain toggle, left of
// ↵ Wrap, CHECKED by default - every session of the chain shows, as above. Unchecked, every tab shows the CURRENT session
// alone (TranscriptTurns.h TurnsSelection::currentSessionOnly): its own "Session N of M" heading on top, its turns keeping
// their numbers in the whole conversation, the chain list and the earlier sessions' turns gone - "everything above this
// session's heading folded away"; the status counts the sessions hidden. A click re-renders every tab from the open's one
// load (no new parse) and keeps each reader on the turn they were on (or the first one the new view has). GLOBAL like ↵
// Wrap: remembered in settings.json (AppSettings::transcriptOverlayShowChain) and read back on every open. A conversation
// that continues no earlier session - most of them, and every Codex session - DIMS the button in place: a click does
// nothing, its tip says why (the user's pick "Dimmed"). The Diff outline's temp and sync buttons follow the same rule (the
// user's "also other toggle icons please"): with nothing to act on - no temporary file on the page, no turn in the outline -
// they stay in place, dimmed, instead of hiding or looking lit.
//
// THE LEVEL GUIDE: an (i) button right after the level tabs opens a panel (a Flyout) comparing every level
// side by side - a row per thing a transcript can show, a check mark under each level that shows it, the
// current level's column highlighted - plus what every level shows and what no level shows. Each level
// tab's tooltip is that level's cheat sheet: what it adds over the level below and what it still leaves
// out. Both are drawn from ONE table, AgentMaster/TranscriptLevelGuide.h, whose rows the m5 harness checks
// against TurnsOptionsForLevel - the guide can never disagree with what a level renders. Esc closes an
// open guide first (DismissLevelGuide), the overlay on the next Esc.
//
// A FORK WITH NO MESSAGES YET: a fork has no transcript of its own until its first message, and until
// then its conversation is the one it was forked from. The overlay shows that source's transcript, under
// a dim one-line note naming the source (ClaudeSpawn.h ResolveClaudeDisplayTranscript /
// ForkSourceTranscriptNote — the SAME text Copy ▸ Transcript copies for it), instead of "nothing to show".
//
// How it renders (the expensive part, all of it off the UI thread except the XAML itself):
//   1. a pool thread renders the level — TranscriptTurns for a Claude transcript (the very text
//      "Copy ▸ Transcript ▸ <level>" copies; every view of one open from ONE loaded transcript, which the
//      first view's render reads and parses and the others reuse while the file is unchanged -
//      TranscriptLoad, TRANSCRIPT_PERF.md P5), the plain conversation readers for a Codex rollout —
//      parses it into flat render blocks (AgentMaster/MarkdownBlocks.h, cmark), and turns the blocks into
//      ITEMS (AgentMaster/TranscriptItems.h: what the old sequential build carried from block to block - the
//      quote bar's speaker, the fold, the chain rows, the turn and session headings, the Diff tab's special
//      forms - made once, per item) with the Diff tab's card models;
//   2. the UI thread shows each view as a VIRTUALIZED list (AgentVirtualItems.h; TRANSCRIPT_PERF.md P1): only
//      the items near the viewport have elements, a spacer above and one below stand for the rest (each
//      item's height measured once it was laid out, estimated until then), built a TIME SLICE at a time
//      (low-priority dispatcher items with a time and a work budget, P3), nearest the viewport first - the
//      screen first, the margins after. Scrolling builds what comes into view and releases what leaves it;
//      XAML's scroll anchoring keeps the line the reader is on in place through every height correction.
//      A view of any size costs a few screens of elements, on screen, in memory and at its close. Each level
//      keeps its own scroll view, so switching tabs back is instant and keeps that level's scroll position.
// Every text block is selectable (right-click → Copy / Select All, the WT TextMenuFlyout — never the
// per-thread default text flyout, which GH#18599 makes unsafe with several windows on one thread).
// Selection does not span blocks; the header's Copy button copies the whole level's Markdown.
//
// It closes on: a click on the backdrop (outside the card), Esc, the ✕ button, and — driven by the
// page — any tab switch, tab move or tab drag (TerminalPage::_CloseTranscriptOverlay). While open it
// keeps keyboard focus inside the card (a programmatic focus grab by the page behind it — the Manager's
// refresh re-focusing a card, a terminal — is refused), so nothing typed reaches a session hidden
// under it; Esc is also caught page-wide (TerminalPage::_ManagerPaneNavPreviewKeyDown) for the same
// reason — an Esc that reached claude would interrupt its turn.
//
// Ownership: one instance per window, created lazily by the page (TerminalPage::_EnsureTranscriptOverlay)
// and parented into the page's Root grid; ref-counted (winrt::implements) so the background render can
// hold a weak reference and drop a result that lands after a retarget, a close or the window's death.
// UI thread only, except _LoadLevelAsync's background half (which touches no member).

#pragma once

#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.System.h>
#include <winrt/Microsoft.Terminal.UI.h> // TextMenuFlyout — the multi-window-safe text context menu

#include "AgentMaster/CodeHighlight.h" // CodeRun / CodeTheme — the code highlighting's runs and themes (TRANSCRIPT_OVERLAY.md §3o)
#include "AgentMaster/CodeHighlighter.h" // CodeJob / CodeJobResult — what a view asks the highlighter thread and gets back
#include "AgentMaster/MarkdownBlocks.h" // MdBlock — the render blocks a level is built from
#include "AgentMaster/TranscriptDiff.h" // DiffHunk — the Diff tab's cards (TRANSCRIPT_OVERLAY.md §3l)
#include "AgentMaster/TranscriptItems.h" // TranscriptItemModel — a view's items, each buildable alone (TRANSCRIPT_PERF.md P1)
#include "AgentMaster/TranscriptTurns.h" // LoadedTranscript — the open's one parse, shared by every view's render (TRANSCRIPT_PERF.md P5)
#include "AgentMaster/TranscriptViews.h" // kTranscriptViewCount / kTranscriptViewBoxes / TurnsOptions — the tabs, the boxes, a view's render options
#include "AgentVirtualItems.h" // AgentVirtualItems — the virtualized list every view is (TRANSCRIPT_PERF.md P1)

#include <array>
#include <atomic> // LevelView::codeCancel - the highlighter's batches are cancelled through a shared flag
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex> // TranscriptLoad::lock - the renders of one open share its load
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace winrt::TerminalApp::implementation
{
    // WHICH conversation the overlay shows and how to find its transcript. Built by the page from the
    // registry (a managed session) or by the Manager from an EXTERNAL row.
    struct TranscriptOverlaySource
    {
        // The session's id: a Claude conversation id (its transcript is <id>.jsonl, found by
        // ResolveClaudeTranscriptPath), or — for Codex — the managed handle / rollout id, used only for
        // the header and the logs. Retargeting compares it, so it must identify the conversation.
        std::wstring sessionId;
        // A Codex rollout, rendered through the plain conversation readers (Codex has no turns view):
        // Minimal / Compact show the per-turn brief, Default / Full / Max the whole conversation —
        // exactly what the Copy menu's levels copy for a Codex session.
        bool codex = false;
        // Codex only: the rollout uuid (SessionInfo::codexSessionId, or an external row's id). Empty
        // for a codex that was never prompted — the overlay then says there is nothing to show yet.
        std::wstring codexRolloutId;
        // The display title for the header (SessionInfo::title or the external row's title). May be
        // empty — the header then shows the short id alone.
        std::wstring title;
        // Claude only: the session's fork source (SessionInfo::forkParentId, read from the registry when
        // the overlay is opened; empty for any other session, an external row and Codex). A fork that
        // has no messages of its own has no transcript yet, so the overlay renders this source's
        // transcript under a note saying so (ResolveClaudeDisplayTranscript / ForkSourceTranscriptNote)
        // instead of "nothing to show". The session's own transcript, once it exists, always wins.
        std::wstring forkParentId;
    };

    class AgentTranscriptOverlay : public winrt::implements<AgentTranscriptOverlay, winrt::Windows::Foundation::IInspectable>
    {
    public:
        // Show's `level` for "open at the tab the user last picked" — a level or a box tab
        // (AppSettings::transcriptOverlayLevel, read fresh from settings.json at that moment) — what every menu passes.
        static constexpr int kRememberedLevel = -1;

        AgentTranscriptOverlay();
        // Drops the XAML references only — never calls a UI-affine method, because a page torn down
        // off the UI thread (the fire_and_forget last-ref gotcha) destroys its members wherever it
        // dies. The host stays in the page's Root until the page itself goes. The open's loaded
        // transcript (a window closed with the overlay open) goes to a pool thread (_DropTranscriptLoad).
        ~AgentTranscriptOverlay();

        // Build the overlay's XAML (collapsed) and parent it into the page's Root grid, spanning every
        // row and drawn above Root's other children (Canvas.ZIndex). Idempotent: a second call is a
        // no-op. UI thread.
        // Parameters:
        //   pageRoot — TerminalPage::Root(). Kept (strong ref) as the boundary of the focus guard: a
        //              focus move to an element under it but outside the overlay is refused while open.
        // Throws winrt::hresult_error when the XAML can't be created or parented (the page's caller
        // contains it — the overlay is then simply unavailable).
        void Attach(const winrt::Windows::UI::Xaml::Controls::Grid& pageRoot);

        // Open the overlay on `source` at `level`, or — when it is already open on the same
        // conversation — just switch to `level` (the levels already rendered stay). A DIFFERENT
        // conversation discards every rendered level and starts over, and reads the box tabs' remembered
        // boxes fresh (an overlay already open keeps its own). Takes keyboard focus (one
        // dispatcher tick later, once the view is laid out). UI thread. No-op before Attach.
        // Parameters:
        //   source — the conversation (see TranscriptOverlaySource).
        //   level  — a VIEW index 0..8 (TranscriptViews.h TranscriptView: a TurnsLevel value 0..4 for
        //            Minimal..Max, then 5 Custom, 6 User Only, 7 Assistant Only, 8 Diff; above 8 is clamped), or
        //            kRememberedLevel (any negative value) for the tab last picked in any window — read from
        //            settings.json right now, Default when nothing was picked yet or the stored name is
        //            unknown. The menus pass kRememberedLevel. Opening does NOT itself remember anything:
        //            only a tab pick does.
        // Never throws: a XAML failure is logged (Rule #18) and the overlay stays closed.
        void Show(const TranscriptOverlaySource& source, int level) noexcept;

        // Close the overlay. No-op when it is closed. Cancels every render / layout still running for
        // it (a result that lands later is dropped) and releases the rendered XAML on a later
        // low-priority tick, so a big transcript's teardown never delays whatever closed it.
        // Parameters:
        //   reason       — why, for the [nav] transcript-close line ("esc", "tab switch", ...).
        //   restoreFocus — hand keyboard focus back to the page (the closed handler) — true when the
        //                  overlay closed ITSELF (Esc, backdrop, ✕); false when the page closed it in
        //                  the middle of its own focus work (a tab switch selects and focuses a tab).
        // Never throws.
        void Close(std::wstring_view reason, bool restoreFocus) noexcept;

        // Whether the overlay is open (shown). The page reads it to route Esc and to skip closes.
        bool IsOpen() const noexcept
        {
            return _open;
        }

        // The page's "give focus back" callback, run after a self-initiated close (see Close). The
        // page wires TerminalPage::_FocusCurrentTab — the active terminal, or the Agent Manager page.
        void SetClosedHandler(std::function<void()> handler);

        // The page's full-screen hook (TRANSCRIPT_OVERLAY.md §3n): called with true when the transcript's full-screen view
        // comes on (the ⛶ button, F11, or a fresh open while full screen is remembered) and with false when it goes off (the
        // button or F11 again, Esc's step back, any close, a failed open). The page answers by putting its WINDOW into
        // Windows Terminal's full screen and back (TerminalPage::_SetTranscriptWindowFullscreen); the overlay never touches
        // the window itself. Calls come in pairs — never two trues or two falses in a row — and always on the UI thread,
        // sometimes from inside an input handler or Close, so the page must not re-enter the overlay from it.
        // Parameters: handler — the hook (empty = the view still fills the window, but the window keeps its mode).
        void SetFullScreenHandler(std::function<void(bool)> handler);

        // Flip the full-screen view (the ⛶ button's click; the page's F11 while the overlay is open) and REMEMBER the new
        // state for every window's next open (settings.json, like ↵ Wrap). No-op while closed.
        // Parameters: why — what flipped it, for the [nav] transcript-fullscreen line ("button", "toggleFullscreen").
        // Never throws: a failed repaint or settings write is logged (Rule #18); the view and the window have switched.
        void ToggleFullScreen(std::wstring_view why) noexcept;

        // Esc's step back (the user's pick "Esc steps back"): leave the full-screen view for the card WITHOUT changing what
        // is remembered, so the next open is full screen again while the choice says so. Both Esc paths call it after
        // DismissLevelGuide and before closing — the card's own KeyDown and the page's tunneling handler.
        // Parameters: why — for the [nav] line ("esc").
        // Returns true when the view WAS full screen and is now the card (the key is used up), false when it was not
        // (the caller then closes the overlay). Never throws: a failure is logged and reported as "was not", so the Esc
        // then closes the overlay — and Close leaves full screen too.
        bool LeaveFullScreen(std::wstring_view why) noexcept;

        // Whether the overlay is open AND showing its full-screen view. UI thread.
        bool IsFullScreen() const noexcept
        {
            return _open && _fullScreen;
        }

        // Esc closes the TOPMOST thing first: when the level guide (the (i) panel after the tabs) is open,
        // close it and report that the key was used, so the caller does not also close the overlay. Both Esc
        // paths call it first - the card's own KeyDown and the page's tunneling handler
        // (TerminalPage::_DismissTranscriptLevelGuide), since which of them sees a key pressed while the
        // guide is up depends on where keyboard focus sits (inside the guide's popup, or still on the (i)).
        // Returns true when a guide was open and is now closing; false when none was open (the caller then
        // closes the overlay as before). UI thread. Never throws: a failed hide is logged (Rule #18) and
        // reported as "nothing was open", so the Esc still closes the overlay - which hides the guide too.
        bool DismissLevelGuide() noexcept;

    private:
        // The lifecycle of one level's view. Only the CURRENT level's view builds (its virtualized list's ticks); a view
        // left and selected again goes on building what its viewport needs.
        enum class LevelState : uint8_t
        {
            Idle, // never requested (no view yet, or released)
            Loading, // the background render is running
            Done, // the render landed: the view's items exist, built near the viewport as the reader scrolls
            Empty, // nothing to show (no transcript yet / unreadable / an empty level) — `message` says which
        };

        // The Diff tab's OUTLINE (TRANSCRIPT_OVERLAY.md §3l): every turn that changed files, with its files - computed off the
        // UI thread from the parsed blocks (_RenderLevel), drawn in the column left of the page when the render lands.
        struct DiffOutlineFile
        {
            std::wstring path; // as the card names it
            std::wstring fullPath; // the file on disk (the diff's "+++" side; "" for none): the entry's tooltip adds it when it differs
            int added = 0;
            int removed = 0;
            size_t block = 0; // the card's block index (the jump target, LevelView::diffCards)
            bool temp = false; // a TEMPORARY file ("temp/...", TranscriptDiff.h IsDiffTempPath): the temp button hides its entry
        };
        // The part of a Diff turn heading's counts ("· 3 files · +60 -2") that TEMPORARY files make (TRANSCRIPT_OVERLAY.md §3l
        // "Temp files"): with the temp button off, the heading is drawn with these taken off (_BuildDiffHeading), so it counts
        // what the page shows. Made on the render's pool thread (_ScanDiffItems), one per heading whose turn changed a
        // temporary file.
        struct DiffTempTally
        {
            size_t item = 0; // the heading's item (a DiffHeading, or the "Work before the first prompt" heading's Block)
            int files = 0; // its temporary files with a card, each once (a file shown edit by edit counts once, as the heading does)
            int added = 0; // their +a
            int removed = 0; // their -d
        };
        struct DiffOutlineTurn
        {
            int number = 0; // the turn's number in the whole conversation (0 = the work before the first prompt)
            std::wstring title; // the first line of the user's message that started it, cut to fit
            std::vector<DiffOutlineFile> files;
            // Its heading's block index: the entry finds its heading ITEM by it (LevelView::outlineTurnItems), which the
            // scroll sync's dominant-turn rule speaks in. npos when unknown.
            size_t headingBlock = static_cast<size_t>(-1);
        };

        // One GitHub-style DIFF CARD of the Diff tab (_BuildDiffCard): what it shows, what the reader did to it, and - while it
        // is realized - the parts its clicks change. Its MODEL (everything above the XAML members) is made on the render's pool
        // thread (_PrepareDiffCards) and lives as long as its view (LevelView::diffCards); the virtualized view builds its
        // XAML when it comes near the viewport and releases it when it leaves (_ReleaseDiffCardXaml), and every rebuild draws
        // the card as the reader left it: open or closed, Viewed, every line Expand revealed. Every handler on the card reaches
        // it through a weak_ptr, so no delegate keeps the card - or its XAML - alive (the CLAUDE.md "handler that captures its
        // own element" gotcha).
        struct DiffCard
        {
            size_t block = 0; // its block index in the view (the outline's jump target)
            size_t item = 0; // its item in the view's items (the virtualized list's index)
            std::wstring filePath; // the file on disk ("+++" side) Expand reads; "" when there is none (nothing to expand from)
            std::wstring shown; // the file as the header names it (the fence's info, else the path, else "(a file)")
            std::wstring meta; // what the block is ("2 edits", "new file"), from the fence's info
            int added = 0; // the header's +a
            int removed = 0; // the header's -d
            std::vector<::Agentmaster::DiffHunk> hunks; // the parsed hunks (numbered; an unnumbered card has no Expand)
            bool numbered = true; // false: the change carried no line numbers (an older Claude Code): no Expand
            bool truncated = false; // the block was cut at the view's block-size cap: its last hunk is partial (a note says so)
            bool bodyBuilt = false; // the CURRENT XAML has its body (a big card builds it on its first open; a release clears it)
            bool open = true; // the body shows (starts closed past kDiffCardOpenRows lines)
            bool isViewed = false; // the reader ticked "Viewed" (kept while the card's XAML comes and goes)
            int numberDigits = 3; // the digits every line number is padded to (DiffNumberDigits of the card's biggest number, expansions included): the numbers column's width
            winrt::Windows::UI::Xaml::FrameworkElement root{ nullptr }; // the whole card (what the outline scrolls to)
            winrt::Windows::UI::Xaml::Controls::StackPanel body{ nullptr }; // the hunks' panels, expand rows and notes
            winrt::Windows::UI::Xaml::Controls::FontIcon chevron{ nullptr }; // ▾ open / ▸ closed
            winrt::Windows::UI::Xaml::Controls::CheckBox viewed{ nullptr }; // GitHub's "Viewed": ticked closes the card
            // Per hunk: the panel holding its header row and its lines - context revealed from the file goes in at its top
            // (above the header row) or its bottom - and how many lines above / below it were already revealed (the MODEL:
            // kept across releases; a rebuilt body shows them again from the file read for the open, _ReapplyDiffReveals).
            std::vector<winrt::Windows::UI::Xaml::Controls::StackPanel> hunkPanels;
            std::vector<int> revealedAbove;
            std::vector<int> revealedBelow;
            // The expand rows and their labels: index h is the row ABOVE hunk h (the gap from the previous hunk, or the file's
            // start); index hunks.size() is the row below the last hunk. A row that has nothing (more) to show is collapsed;
            // a null entry was never built (an unnumbered card, no file).
            std::vector<winrt::Windows::UI::Xaml::Controls::Button> expandRows;
            std::vector<winrt::Windows::UI::Xaml::Controls::TextBlock> expandLabels;
            // Where each hunk's new side sits in the file as it is now (LocateHunkNewSide): -2 not looked up yet, -1 not
            // there (the file changed since), else the 0-based line.
            std::vector<int> located;
            // The card's legend under the hunks ("yellow edge: from the file now", "the file cannot be read"), made on the
            // first expansion that needs it.
            winrt::Windows::UI::Xaml::Controls::TextBlock note{ nullptr };
            // --- code highlighting (TRANSCRIPT_OVERLAY.md §3o): part of the MODEL, kept across the XAML's releases ---
            // The highlight.js language of the card's file (CodeLanguageForPath; "" = drawn plain, never guessed), set on the
            // render's pool thread.
            std::string language;
            // Per hunk, which row each line of a side's text is ([0] the new side, [1] the old: DiffHunkSideText's
            // rowOfLine), made with the jobs on the render's pool thread - so an answer's lines (cut per line on the
            // highlighter thread, CodeJob::splitLines) reach their rows with no text work on the UI thread. Empty for a card
            // of no language.
            std::vector<std::array<std::vector<size_t>, 2>> sideRows;
            // Per hunk, per row (hunks[h].rows' order), the row's code runs: the new side's for context and added rows, the old
            // side's for removed rows - each side highlighted whole (DiffHunkSideText), so a comment or a string spanning
            // rows is colored as one. Empty until the highlighter's answer arrives (_ApplyCodeHighlights).
            std::vector<std::vector<std::vector<::Agentmaster::CodeRun>>> rowRuns;
            // --- code highlighting, the XAML half (released with the card's XAML, _ReleaseDiffCardXaml) ---
            // Per hunk, per row, the row's CODE text block as built (null for a "\ No newline" row, whose text is the diff's
            // own note): colors that arrive later are set on these IN PLACE (_RecolorCardRows) - no rebuild of the card.
            std::vector<std::vector<winrt::Windows::UI::Xaml::Controls::TextBlock>> rowCode;
            // The code text blocks of the lines Expand revealed, each with its file line (0-based), for the file's own colors
            // in place (_RecolorRevealedCode).
            std::vector<std::pair<int, winrt::Windows::UI::Xaml::Controls::TextBlock>> revealedCode;
        };

        // One tab's state + view: a detail level's, or a box tab's. Indexed by VIEW (TranscriptViews.h TranscriptView: the
        // TurnsLevel value 0 Minimal .. 4 Max, then 5 Custom, 6 User Only, 7 Assistant Only, then 8 Diff).
        struct LevelView
        {
            LevelState state = LevelState::Idle;
            // The rendered Markdown — what the header's Copy button copies (the WHOLE text, even past
            // the view's caps). Empty until the render lands.
            std::wstring markdown;
            // The parsed blocks, kept for the view's life: any item is built again from them when it comes back into view.
            std::vector<::Agentmaster::MdBlock> blocks;
            // The view's ITEMS (AgentMaster/TranscriptItems.h, made on the render's pool thread): what the virtualized list
            // builds and releases, each with what the old sequential build carried to it (its quote bar's speaker, its
            // fold, its chain row, its turn and session numbers, the Diff tab's special forms), plus the lookups the jumps
            // use (model.turns, model.sessions, model.cards) and each item's shape for its height estimate.
            ::Agentmaster::TranscriptItemModel model;
            // The VIRTUALIZED list over the items (AgentVirtualItems.h): only the items near the viewport have elements,
            // between two spacers standing for the rest. Made with the view (_EnsureLevelView); its content sits in
            // `content`, its ticks run in _Pump for the CURRENT view only.
            std::unique_ptr<AgentVirtualItems> virt;
            // The typography and the column width the list's ESTIMATES use (_ItemMetrics), taken before every Reset and
            // Reestimate, so the thousands of estimates of one pass read no XAML property each.
            ::Agentmaster::TranscriptItemMetrics estimateMetrics;
            // The parse stopped at the block cap / the input was cut at the character cap: a closing
            // note tells the reader the view ends early (Copy still has everything).
            bool truncated = false;
            // The parse failed part-way (already logged): a closing note says the view is incomplete.
            bool failed = false;
            // Lines in `markdown`, for the status line.
            size_t lines = 0;
            // How long the background render + parse took, for the status line and the log.
            int64_t renderMs = 0;
            // The text the body shows instead of content (Loading / Empty), or empty.
            std::wstring message;
            // This level's scroll view (one per level — it keeps its own scroll position).
            winrt::Windows::UI::Xaml::Controls::ScrollViewer scroll{ nullptr };
            // The scroll content: the placeholder while Loading / Empty, then the virtualized list's content alone (its
            // coordinates are the scroll view's - the jumps read positions in them).
            winrt::Windows::UI::Xaml::Controls::StackPanel content{ nullptr };
            // The placeholder TextBlock showing `message` while Loading / Empty (removed when the items arrive).
            winrt::Windows::UI::Xaml::Controls::TextBlock messageText{ nullptr };
            // The level's tool areas (MdFindToolAreas, found with the parse), kept for the view's life: a fold row's
            // summary is read off its area each time the row is built.
            std::vector<::Agentmaster::MdToolArea> areas;
            // Each fold's state (model.folds order): open (1) or folded (0). Starts at expandAll; a row's click flips one,
            // "Expand all" all of them; kept while the rows' XAML comes and goes.
            std::vector<uint8_t> foldOpen;
            // "Expand all" is on for this level: every fold flips open, and a view rendered again (a Refresh, a box click)
            // starts with its folds open. A single fold's own click never changes it. Kept across a Refresh.
            bool expandAll = false;
            // The level has at least one foldable area — shows the "Expand all" switch while current.
            bool hasFolds = false;
            // The line-wrap mode this level's scroll view is set to. It lags _wrapLines while the level is
            // hidden — a switch re-lays out only the level on screen — and _SelectLevel catches it up when the level is
            // shown again.
            bool wrapLines = true;
            // The level's session chain (MdFindSessionChain, found with the parse), kept for the view's life: which blocks
            // form the "Session chain" list - their "session N" mentions become links each time a row is built - and which
            // block holds each session's heading (the model's sessions lookup names its item).
            ::Agentmaster::MdSessionChain chain;
            // A box click re-rendered this view while the reader was on turn N: the moment the render lands, the first turn
            // heading numbered N or later goes to the top (later, because the new view may skip turn N - User Only skips a
            // turn with nothing of the user's; none later: the last turn the view has). 0 == none. Dropped by a switch to
            // another tab and by a jump button (an explicit move outranks it). A click on the chain button sets it too, on every
            // view it re-renders (the current session alone starts at a later turn when the reader was in an earlier session).
            int pendingTurnJump = 0;
            // How many EARLIER sessions of the chain this view's render left out (TRANSCRIPT_OVERLAY.md §3p: the chain button was
            // unchecked when it rendered, and its conversation continues that many sessions): the status says "· N earlier
            // sessions hidden". 0 for a view rendered with the chain shown, or one whose conversation continues nothing.
            int chainHidden = 0;
            // --- the Diff tab only (TRANSCRIPT_OVERLAY.md §3l) ---
            // This view is the Diff tab: its frame holds the outline beside the page, its code blocks of language "diff"
            // become diff cards, its Bash rows become chips.
            bool isDiff = false;
            // What the body holds for this view: the scroll view itself, or (the Diff tab) a grid of the outline and the
            // scroll view. _SelectLevel shows / hides it; _ResetView takes it out of the tree.
            winrt::Windows::UI::Xaml::FrameworkElement frame{ nullptr };
            // The outline column (the Diff tab): its own scroll view and the stack its entries go in.
            winrt::Windows::UI::Xaml::Controls::ScrollViewer outlineScroll{ nullptr };
            winrt::Windows::UI::Xaml::Controls::StackPanel outline{ nullptr };
            // The outline's turn entries with their turn numbers, in rising order (the highlight follows the turn on top of
            // the page), and the file entries by their card's block index, in rising order (a card ticked "Viewed" dims its
            // entry).
            std::vector<std::pair<int, winrt::Windows::UI::Xaml::Controls::Button>> outlineTurns;
            std::vector<std::pair<size_t, winrt::Windows::UI::Xaml::Controls::Button>> outlineFiles;
            // The outline entry highlighted now (an index into outlineTurns; -1 none).
            int outlineLit = -1;
            // Every diff card's model, in the order of model.cards (shared: their handlers hold weak_ptrs), made on the
            // render's pool thread; each card's XAML exists only while its item is realized.
            std::vector<std::shared_ptr<DiffCard>> diffCards;
            // The status line's words for a Diff view that is done ("23 turns · 9 with changes · 14 files · +412 -87").
            std::wstring diffSummary;
            // --- the Diff tab's TEMPORARY files (TRANSCRIPT_OVERLAY.md §3l "Temp files"; the sixteenth ask) ---
            // The view's items are laid out for the temp button OFF (true: temporary files hidden) - the state its list was
            // last brought to (_ApplyDiffTempVisibility), lagging the overlay's _diffShowTemp only inside that call; read by
            // _ItemShown, so the list's estimates and builds follow it.
            bool diffHideTemp = false;
            // The items a temporary file makes, in rising order (a binary search in _ItemShown): its cards and its
            // "changed and changed back" notes. Hidden together while the temp button is off.
            std::vector<size_t> diffTempItems;
            // Per turn heading whose turn changed temporary files, their share of its counts (rising by item).
            std::vector<DiffTempTally> diffTempHeadings;
            // The status line's words with the temporary files left out (and how many are hidden), shown while they are.
            std::wstring diffSummaryNoTemp;
            // How many different temporary files the view's cards change (the temp button's tip).
            size_t diffTempFiles = 0;
            // The outline column's fixed header: its words ("CHANGED FILES BY TURN", or why nothing is listed) and, at its
            // right end, the TEMP button - a text toggle on a childless rounded face, shown only while the view has
            // temporary files (_UpdateDiffTempButton).
            winrt::Windows::UI::Xaml::Controls::TextBlock outlineTitle{ nullptr };
            winrt::Windows::UI::Xaml::Controls::Button diffTempButton{ nullptr };
            winrt::Windows::UI::Xaml::Controls::Border diffTempFace{ nullptr };
            winrt::Windows::UI::Xaml::Controls::TextBlock diffTempLabel{ nullptr };
            // The outline's first line while temporary files are hidden: "2 temp files hidden - the temp button shows them".
            winrt::Windows::UI::Xaml::Controls::TextBlock outlineTempNote{ nullptr };
            // The outline entries the temp button hides: every temporary file's entry and every turn entry whose files are
            // all temporary (its turn changed nothing else the page shows).
            std::vector<winrt::Windows::UI::Xaml::Controls::Button> outlineTempEntries;
            // --- the Diff tab's SCROLL SYNC (TRANSCRIPT_OVERLAY.md §3l "Scroll sync"; the sixteenth ask's second change) ---
            // Every turn heading's item, rising (a DiffHeading, or the "Work before the first prompt" heading's Block): turn k
            // spans from its heading to the next one's (the last to the page's end). Found off the UI thread (_ScanDiffItems).
            std::vector<size_t> diffTurnItems;
            // Per outline turn entry (outlineTurns' order), its heading's item - npos when the render gave none.
            std::vector<size_t> outlineTurnItems;
            // The turn that dominates the page now (an index into diffTurnItems; npos = none on screen): the dominant-turn
            // rule's memory, so the lit turn keeps the light until another clearly dominates (DiffDominantTurn).
            size_t diffDominant = static_cast<size_t>(-1);
            // The SYNC button at the outline header's right end (after temp): a glyph toggle on a childless rounded face,
            // tinted while the outline follows the page (_UpdateDiffSyncButton).
            winrt::Windows::UI::Xaml::Controls::Button diffSyncButton{ nullptr };
            winrt::Windows::UI::Xaml::Controls::Border diffSyncFace{ nullptr };
            winrt::Windows::UI::Xaml::Controls::FontIcon diffSyncGlyph{ nullptr };
            // The outline column (its width is dragged and remembered: _ApplyDiffOutlineWidth), the hairline right of it
            // (lit while the splitter is hovered or dragged), and the splitter: a near-invisible hit strip over the
            // hairline, wider than it, the resize cursor and the drag on it.
            winrt::Windows::UI::Xaml::Controls::ColumnDefinition outlineColumn{ nullptr };
            winrt::Windows::UI::Xaml::Controls::Border outlineRule{ nullptr };
            winrt::Windows::UI::Xaml::Controls::Border outlineSplitter{ nullptr };
            // A drag of the splitter in progress: where it started (the pointer's x in the frame) and the width it started
            // from (every move sets the width from these, so the column tracks the pointer 1:1, never its own re-layout).
            bool outlineDragging = false;
            double outlineDragStartX = 0.0;
            double outlineDragStartWidth = 0.0;
            // --- code highlighting (TRANSCRIPT_OVERLAY.md §3o; the sixteenth ask's fourth change) ---
            // The cancel flag of the batch the highlighter is working on for this view: set when the view goes (a reset, a
            // Refresh, a close, another conversation), so the thread stops spending time on code nobody will see.
            std::shared_ptr<std::atomic<bool>> codeCancel;
            // Each highlighted code block's runs, by its item (cards keep theirs in DiffCard::rowRuns).
            std::unordered_map<size_t, std::vector<::Agentmaster::CodeRun>> codeRuns;
            // Each BUILT code block's text block, by its item (set by _BuildItem, dropped by _ItemReleased and at a new
            // render): colors that arrive later, and a theme pick, are set on it IN PLACE (_SetCodeBlockText) - no rebuild.
            std::unordered_map<size_t, winrt::Windows::UI::Xaml::Controls::TextBlock> codeTexts;
            // The code theme this view's BUILT items are drawn in (the overlay's _codeTheme when they were built). A view
            // hidden through a theme pick catches up at its next pump on screen (_SyncCodeTheme), so a pick recolors only the
            // view the reader sees at once.
            const ::Agentmaster::CodeTheme* codeTheme = nullptr;
        };

        // What the background render hands the UI thread for one level.
        struct LevelRender
        {
            std::wstring markdown; // the full rendered text (Copy)
            std::vector<::Agentmaster::MdBlock> blocks; // the parsed blocks (possibly capped)
            bool truncated = false; // blocks or input were capped
            bool failed = false; // the parse failed part-way
            size_t lines = 0; // lines in `markdown`
            int64_t elapsedMs = 0; // render + parse time
            std::wstring message; // why there is nothing to show (blocks empty), or empty
            std::wstring path; // the transcript / rollout read, for the log ("" when none was found)
            std::wstring forkSourceId; // set when `path` is the FORK SOURCE's transcript (the session has none of its own yet), for the log
            std::vector<::Agentmaster::MdToolArea> areas; // the tool areas among `blocks` (MdFindToolAreas)
            ::Agentmaster::MdSessionChain chain; // the Session chain list + the session headings among `blocks` (MdFindSessionChain)
            std::vector<DiffOutlineTurn> outline; // the Diff tab: its turns that changed files, with their files (BuildDiffOutline)
            std::wstring diffSummary; // the Diff tab: its status line's words
            std::wstring diffSummaryNoTemp; // the Diff tab: the words with its temporary files left out (_ScanDiffOutline)
            size_t diffTempFiles = 0; // the Diff tab: how many different temporary files its cards change (_ScanDiffOutline)
            std::vector<size_t> diffTempItems; // the Diff tab: the items temporary files make, rising (_ScanDiffItems)
            std::vector<DiffTempTally> diffTempHeadings; // the Diff tab: the headings' temporary shares, rising (_ScanDiffItems)
            std::vector<size_t> diffTurnItems; // the Diff tab: every turn heading's item, rising - the scroll sync's turns (_ScanDiffItems)
            std::vector<::Agentmaster::CodeJob> codeJobs; // every view: its code to highlight, in document order (_CollectCodeJobs)
            ::Agentmaster::TranscriptItemModel model; // the items (BuildTranscriptItems over blocks, areas, chain)
            std::vector<std::shared_ptr<DiffCard>> diffCards; // the Diff tab: every card's model, in model.cards order (_PrepareDiffCards)
            // For the log line: how this render came by its parsed transcript (P5) - " loaded in 12345ms", " (the open's load
            // reused)", " (loaded again: the file changed)"; empty for a Codex rollout (no load).
            std::wstring loadNote;
            // --- the session chain (TRANSCRIPT_OVERLAY.md §3p: the chain button) ---
            // The render was asked for the CURRENT session alone (the chain button unchecked when it started).
            bool currentSessionOnly = false;
            // The render read the conversation's chain (a Claude turns view or Diff document that rendered: its
            // TurnsRenderFacts) - only then do `chained` / `chainSessions` say anything; a Codex rollout, a box tab of Codex,
            // an unreadable transcript leave it false and the overlay's knowledge as it was (Codex has none: Show says so).
            bool chainKnown = false;
            // The conversation HAS a chain (TurnsRenderFacts::chained): the chain button acts; without one it is dimmed.
            bool chained = false;
            // The sessions of its chain (TurnsRenderFacts::chainSessions: 1 = the transcript alone).
            int chainSessions = 0;
        };

        // The open's ONE loaded transcript (TRANSCRIPT_PERF.md P5, the owner's "Parse once per open"): the first view rendered
        // in an open reads and parses the transcript, its chain followed (LoadTranscriptForRender), and every later view of
        // the same open - each level, each box tab, the Diff tab - renders from that same load, so another tab of a 500 MB
        // session costs its own render instead of another 10-13 s read and parse. Shared through a shared_ptr by the open's
        // renders on pool threads (each holds it while it runs) and by the overlay (_load), which drops its reference at a
        // close, a Refresh and a new conversation (_DropTranscriptLoad); whoever drops the last one frees it on a pool thread,
        // never the UI thread (a parsed 500 MB transcript is ~2 GB of small blocks).
        // ⚠ Fresh, not frozen: a render whose transcript is another file (a fork's first message gives it its own) or whose
        // file changed since the load (a live session wrote more) loads again - no view shows less than the file held when
        // it was rendered, as before the cache. Only the head transcript is compared: the part of an earlier session of the
        // chain that a render shows ends where the next session began, so that session's later lines change nothing.
        struct TranscriptLoad
        {
            // Held while a render checks or makes the load: a view rendered while another view's load is under way waits
            // for that load here, on its pool thread, instead of parsing the same file beside it.
            std::mutex lock;
            // The file loaded, and its size and last write time as read BEFORE the load (a line written during the read makes
            // the next render load again: never too old, at worst one parse too many).
            std::wstring path;
            uint64_t size = 0;
            int64_t writeTime = 0;
            // The load; null before the open's first render and after a failed load (the next render tries again).
            std::shared_ptr<const ::Agentmaster::LoadedTranscript> loaded;
        };

        // Build every piece of the overlay's XAML (Attach). Throws winrt::hresult_error on a XAML failure.
        void _BuildUi();
        // Make `level` (a view index) current: drop the left view's pending session jump, pending turn jump and
        // end-follow (each would fire when the reader comes back), tab visuals, the box row (_SyncBoxesRow — shown and
        // filled for a box tab, hidden for a level), view visibility, bring its view up to the current line-wrap mode
        // (_SyncWrapMode — a view laid out under the other mode re-lays out at once, keeping its passage), start its
        // render or resume its build, the jump buttons (_UpdateJumpButtons), and (focusBody) move keyboard focus into its
        // scroll view on the next tick.
        void _SelectLevel(int level, bool focusBody);
        // A tab button / digit key: select the view at TAB POSITION `position` (0 == the first tab,
        // Default), log the switch, and REMEMBER the view for the next open in any window
        // (_RememberLevel — on every pick, the tab already showing included). Out-of-range positions are
        // ignored.
        void _SelectTabPosition(size_t position);
        // The tab the user last picked (AppSettings::transcriptOverlayLevel, read fresh from settings.json) as a view
        // index (TranscriptViewFromName: a level's or a box tab's name); Default when the stored name is empty / unknown
        // or the read fails (logged). UI thread (a small file read, the ColorPickupFlyout idiom).
        static int _RememberedLevel() noexcept;
        // Store `level` (a view index) as the tab the next open uses, by its name (TranscriptViewName): a FRESHEST-DISK
        // read-modify-write of just that field (never a stale in-memory copy — a cog Save or another window's pick is
        // never clobbered), skipped when the file already holds it. Best-effort: a failed write (logged) costs only the
        // remembered tab, never the switch the user just made.
        // Parameters: level — the view index picked (0..8).
        static void _RememberLevel(int level) noexcept;
        // The ticked boxes of the box tab `view` (the in-memory copy Show read from settings.json and each click updates).
        // Parameters: view — a box tab's view index (5..7); any other view reads as an empty list.
        // Returns the tab's ticked names (or a static empty list). Never throws.
        const std::vector<std::wstring>& _BoxesOf(int view) const noexcept;
        // The render options of `view`: a level's own (TurnsOptionsForLevel), or a box tab's from its ticked boxes and its
        // sides (TranscriptViewOptions). Never throws.
        ::Agentmaster::TurnsOptions _ViewOptions(int view) const noexcept;
        // Show or hide the box row for the CURRENT view: hidden on a level; on a box tab shown, every box's check set to
        // the tab's own ticks, and each box enabled only while it would change the render (TranscriptViewBoxTakesEffect;
        // a Codex session has no turns view, so every box is disabled there). Programmatic IsChecked changes raise no
        // Click, so this never re-enters _ToggleBox. No-op before _BuildUi made the row.
        // Throws winrt::hresult_error on a XAML failure (every caller contains it).
        void _SyncBoxesRow();
        // A click on box `index` (kTranscriptViewBoxes) of the box tab on screen: the CheckBox already flipped itself, so
        // its IsChecked is the new state. Updates the tab's ticks, remembers the click for every window (_RememberBox),
        // re-greys the dependent boxes (_SyncBoxesRow), then re-renders the tab (_ResetView + _SelectLevel) with the
        // turn at the top of the view as its pending turn jump — the reader stays on the same turn. Keyboard focus stays
        // on the box, so several boxes can be clicked or toggled with Space in a row. Deliberately unlogged — a view
        // toggle like ↵ Wrap (the CLAUDE.md logging convention); the re-render's [transcript] line names the boxes.
        // Parameters: index — the box's position in kTranscriptViewBoxes.
        // Throws winrt::hresult_error on a XAML failure (the box's Click handler contains it).
        void _ToggleBox(size_t index);
        // The three box tabs' ticked lists as settings.json holds them now (fresh from disk), in view order (Custom, User
        // Only, Assistant Only). Every list empty when the read fails (logged) — every box clear, the tabs' Minimal sides.
        // UI thread (a small file read, the ColorPickupFlyout idiom).
        static std::array<std::vector<std::wstring>, ::Agentmaster::kTranscriptBoxViewCount> _RememberedBoxes() noexcept;
        // Store one click on a box for every window's next open: a FRESHEST-DISK read-modify-write of just that tab's list
        // — the box's own name added or removed (TranscriptViewWithBox), every other entry kept, so another window's ticks
        // and a newer build's unknown names survive — skipped when the file already says so. Best-effort: a failed write
        // (logged) costs only the remembered tick; the view on screen has already changed.
        // Parameters: view — the box tab (5..7); name — the box's name; on — its new state.
        static void _RememberBox(int view, std::wstring_view name, bool on) noexcept;
        // Discard ONE view's render and XAML so it renders anew — a box click changed what it shows. Its frame (its scroll
        // view; the Diff tab's grid) leaves the screen at once (Collapsed) and the tree on a later LOW-priority tick; its
        // "Expand all" is kept; its epoch is bumped, so a render still running for the old boxes is dropped when it lands
        // (_ApplyLevelRender). The other views are untouched.
        // Parameters: view — the view index (0..8).
        // Never throws: a XAML failure is logged (Rule #18); the view is reset either way.
        void _ResetView(int view) noexcept;
        // The number of the turn the reader is on in `view`: the last turn heading at or above the top edge of the view
        // (a few DIPs below it, so a heading a jump put there counts), read off the view's items: the item at the top
        // from the virtualized list's tree, then the last turn heading item at or before it (a binary search over
        // model.turns). 0 when the view sits at its top or the top edge is above the first turn (the chain list, the notes
        // before the first turn).
        // Parameters: view — the CURRENT view.
        // Never throws: a failure is logged (Rule #18) and answers 0 (the re-render then starts at the top).
        int _TopTurnNumber(LevelView& view) noexcept;
        // Scroll `view` so `item`'s element sits kSessionJumpGap below the top edge: the list jumps by its tree (estimates
        // above it), then corrects to the item's measured place after its first layout, the item anchored meanwhile
        // (AgentVirtualItems::JumpToItem). Keyboard focus is not moved (a box that asked for it keeps it). Then one build
        // tick runs at once, so the target's screen is built in this very callback.
        // Parameters: view — the current view; item — the target (out of range: no-op).
        // Never throws: a failure is logged (Rule #18) and the view stays where it was.
        void _JumpToItem(LevelView& view, size_t item) noexcept;
        // The item of turn `number`'s heading in `view` (model.turns), or — `orLater` — of the first turn numbered
        // `number` or later, else the last turn the view has (a box click's keep-the-turn: User Only may skip turn N).
        // Parameters: view — the view; number — N (> 0); orLater — see above.
        // Returns the item, or AgentVirtualItems::kNone when the view has no such heading. Never throws.
        static size_t _TurnItem(const LevelView& view, int number, bool orLater) noexcept;
        // A jump button's click: scroll the current view to its top (`toEnd` false) or to its last line (`toEnd` true),
        // with no animation, and move keyboard focus to the view (Home / End / PageUp keep working, and the button that
        // is about to hide never keeps focus). An explicit jump drops the view's pending turn jump. ↓ follows the REAL end
        // until the last items are built and measured (AgentVirtualItems::JumpToEnd); ↑ stops that.
        // Parameters: toEnd — true for ↓ (the bottom), false for ↑ (the top).
        // Throws winrt::hresult_error on a XAML failure (the button's Click handler contains it).
        void _JumpToEdge(bool toEnd);
        // Show or hide the two jump buttons for the CURRENT view: ↑ while it is scrolled down from the top, ↓ while there is
        // more below (not while the view follows its end — the next tick would only hide it again). Opacity +
        // IsHitTestVisible + IsTabStop only, each set only when it changes, so it is cheap enough for every ViewChanged /
        // SizeChanged and never re-lays anything out. Both hidden while the overlay is closed or the view has no scroll.
        // Never throws: a failure is logged (Rule #18) and the buttons keep their last state.
        void _UpdateJumpButtons() noexcept;
        // The reader moved the view whose scroll view is `scroll` themself (a wheel turn, a press — the scroll bar, a
        // touch, a link — or an upward key): stop that view's end-follow and any jump still correcting itself, so the
        // next tick does not drag them back. Called from the view's input handlers (handledEventsToo: the scroll view
        // handles all of them).
        // Parameters: scroll — the event's sender.
        // Never throws.
        void _CancelFollowEnd(const winrt::Windows::Foundation::IInspectable& scroll) noexcept;

        // ---- the Diff tab (TRANSCRIPT_OVERLAY.md §3l) ----

        // Fill the Diff view's outline column from its render's turns: per turn a button ("Turn 4 · <its message's first
        // words>", the files' total +/-) and under it a button per file (its path, +a -d). A click scrolls the page to that
        // turn's heading or that file's card (the virtualized list jumps there and builds it). Built once per render (the
        // outline is short: one entry per changed file); a turn without changes is not listed - it stays in the page as its
        // messages. The column's fixed header gets its words (the list's title, or why it is empty). A temporary file's
        // entry reads "temp/<name>" ("temp/…/<name>" when deeper: DiffOutlineFileName) with "temp/" in the accent, and it -
        // with every turn entry whose files are all temporary - is collected for the temp button (outlineTempEntries) and
        // starts hidden when the view hides temporary files; the list opens with the "N temp files hidden" line then.
        // Parameters: view — the Diff view; turns — its outline (LevelRender::outline).
        // Throws winrt::hresult_error / std::bad_alloc (_ApplyLevelRender's callers contain them).
        void _BuildDiffOutline(LevelView& view, const std::vector<DiffOutlineTurn>& turns);
        // Light the outline entry of the turn that DOMINATES the Diff page's screen (_DominantDiffTurn: the turn covering the
        // most of the viewport, the lit one keeping the light until another clearly dominates - the user's pick "Most of the
        // screen") - only its own entry: a turn without changes has no entry (and a turn of only hidden temporary files a
        // hidden one), and lighting a neighbour would say the reader is somewhere they are not - and, while the sync button
        // is on, glide that entry to the outline's top third (_GlideDiffOutlineTo). Runs on the page's ViewChanged and
        // after every build tick; sets and glides only on a change.
        // Never throws: a failure is logged (Rule #18) and the highlight stays as it was.
        void _UpdateDiffOutlineHighlight() noexcept;
        // An outline turn entry's click: jump the Diff page to turn `number`'s heading item (_JumpToItem). "Work before the
        // first prompt" has no number (0): its first file's card is the target instead (`firstBlock`).
        // Parameters: number — the turn's number (0: the work before the first prompt); firstBlock — that turn's first card's
        //             block index.
        // Throws winrt::hresult_error on a XAML failure (the entry's Click handler contains it).
        void _JumpToDiffTurn(int number, size_t firstBlock);
        // An outline file entry's click: jump the Diff page to the card of block `block` (its item in model.cards).
        // Parameters: block — the card's block index.
        // Throws winrt::hresult_error on a XAML failure (the entry's Click handler contains it).
        void _JumpToDiffCard(size_t block);
        // A turn heading of the Diff page ("### Turn 4 · <times> · 2 files · +9 -1"): the heading as every view draws it, with
        // its trailing counts drawn the GitHub way - the "2 files" dim, "+9" green, "-1" red. A heading without counts (a turn
        // that changed nothing, a session heading) is drawn as usual. (The speaker reset a heading makes is the item model's.)
        // With temporary files hidden, `hidden` (the turn's temporary share) is taken off the counts, so the heading counts
        // what the page shows; a turn that changed ONLY temporary files then reads like a turn that changed nothing.
        // Parameters: block — the heading; hidden — the share to take off, or null (temp files shown, or none in the turn).
        // Returns the heading's text block. Throws winrt::hresult_error / std::bad_alloc (the item build contains them).
        winrt::Windows::UI::Xaml::FrameworkElement _BuildDiffHeading(const ::Agentmaster::MdBlock& block, const DiffTempTally* hidden);
        // Read a Diff document's per-item facts, on the render's pool thread, once its items and card models exist - one walk:
        //   * its TURNS: every turn heading's item (a DiffHeading, or the "Work before the first prompt" heading's Block) goes
        //     into `diffTurnItems` - the scroll sync's turns, each spanning to the next heading;
        //   * its TEMPORARY files: every card whose file is temporary (IsDiffTempPath of its shown name) and every temporary
        //     file's "changed and changed back" note (DiffNoNetChangeNotePath) go into `diffTempItems`; each turn heading whose
        //     turn has such cards gets its share of the counts (`diffTempHeadings`: the files once each, their +/-).
        // Static: no member, no XAML.
        // Parameters: blocks — the parsed document; model — its items; cards — its card models (model.cards order:
        //             _PrepareDiffCards' output); out — receives diffTurnItems, diffTempItems and diffTempHeadings.
        // Throws std::bad_alloc only (_RenderLevel's net contains it).
        static void _ScanDiffItems(const std::vector<::Agentmaster::MdBlock>& blocks,
                                   const ::Agentmaster::TranscriptItemModel& model,
                                   const std::vector<std::shared_ptr<DiffCard>>& cards,
                                   LevelRender& out);
        // The turn that dominates the current Diff page's screen now (the user's pick "Most of the screen"): each turn on
        // screen - found by a binary search of the turns' tops in the list's tree (measured heights where built, estimates
        // elsewhere) and a walk down to the viewport's bottom - with the share of the viewport it covers, judged by
        // DiffDominantTurn against the turn lit before (LevelView::diffDominant), which it updates.
        // Parameters: view — the current Diff view (its list and scroll view exist).
        // Returns an index into view.diffTurnItems, or npos when no turn is on screen. Never throws (a failure answers the
        // turn lit before, logged).
        size_t _DominantDiffTurn(LevelView& view) noexcept;
        // Glide the outline so `entry` sits a third of the way down its viewport (DiffOutlineTopThirdOffset; the user's
        // "Glide to the top third"): ScrollViewer::ChangeView with its own animation, so the move is a short smooth scroll.
        // A no-op while the sync button is off, or for an entry not laid out yet.
        // Parameters: view — the Diff view; entry — the lit turn entry.
        // Never throws (a failure leaves the outline where it is, logged).
        void _GlideDiffOutlineTo(LevelView& view, const winrt::Windows::UI::Xaml::Controls::Button& entry) noexcept;
        // The SYNC button's click: the outline follows the page (`on` true: the dominant turn's entry glides to the top
        // third of the outline on every change) or stays where the reader leaves it (the entry is still lit). Remembered for
        // every window when asked; turning it on glides at once.
        // Parameters: on — the state wanted; remember — write it to settings.json (the button) or not (an open following
        //             the remembered state); why — for the [nav] transcript-diff-sync line.
        // Never throws: every step is contained and logged (Rule #18); the flag moves first.
        void _SetDiffSyncOutline(bool on, bool remember, std::wstring_view why) noexcept;
        // Paint the Diff view's SYNC button for _diffSyncOutline: the tinted face (the ↵ toggle's ON look) while the outline
        // follows the page, a hairline frame and a dim glyph while it does not; its tip says which and what a click does.
        // DIMMED in place - the hairline frame, the faint inactive glyph, a click doing nothing (the user's "also other toggle
        // icons please", TRANSCRIPT_OVERLAY.md §3p) - while the outline shows no turn to follow (_DiffOutlineFollowable: no
        // turn changed a file, every entry hidden by the temp button, or no render yet); its tip then says so, and what the
        // remembered state is. No-op before the view's frame exists.
        // Parameters: view — the Diff view.
        // Throws winrt::hresult_error on a XAML failure (every caller contains it).
        void _UpdateDiffSyncButton(LevelView& view);
        // Whether the Diff view's outline shows at least one TURN entry - something for the sync button to follow (its
        // entries exist once the render landed; the temp button may hide the ones whose files are all temporary). A view
        // with none dims its sync button.
        // Parameters: view — the Diff view.
        // Returns true when a turn entry shows. Never throws (a failed read answers false: the button then dims, and the
        // next paint asks again).
        static bool _DiffOutlineFollowable(const LevelView& view) noexcept;
        // The sync button's state last chosen in ANY window (AppSettings::transcriptOverlayDiffSyncOutline, read fresh -
        // the _RememberedWrapLines recipe). Returns true (following, the default) also when the read fails (logged).
        static bool _RememberedDiffSyncOutline() noexcept;
        // Store `on` for every window's next open: the freshest-disk RMW of just that field, skipped when the file holds it.
        // Best-effort: a failed write (logged) costs only the remembered state.
        // Parameters: on — the state just chosen.
        static void _RememberDiffSyncOutline(bool on) noexcept;
        // Give the Diff view's outline column the width _diffOutlineWidth asks for, clamped to the body
        // (ClampDiffOutlineWidth: at least kDiffOutlineMinWidth, at most kDiffOutlineMaxShare of the body). No-op before
        // the view's frame exists.
        // Parameters: view — the Diff view.
        // Throws winrt::hresult_error on a XAML failure (every caller contains it).
        void _ApplyDiffOutlineWidth(LevelView& view);
        // The outline width last dragged in ANY window (AppSettings::transcriptOverlayDiffOutlineWidth, read fresh; 0 =
        // never dragged = the default), already clamped as a width (the body unknown). Returns the default also when the
        // read fails (logged).
        static double _RememberedDiffOutlineWidth() noexcept;
        // Store `width` for every window's next open: the freshest-disk RMW of just that field, skipped when the file
        // holds it (a drag that ended where it began writes nothing). Best-effort: a failed write (logged) costs only the
        // remembered width.
        // Parameters: width — the width just dragged to (DIPs; the default after a double-click).
        static void _RememberDiffOutlineWidth(double width) noexcept;
        // ---- code highlighting (TRANSCRIPT_OVERLAY.md §3o; the sixteenth ask's fourth change) ----

        // Collect a rendered view's code to highlight, on the render's pool thread, in document order: every Diff card's hunks
        // (each side whole, DiffHunkSideText; the card's language from its file, CodeLanguageForPath - a file of unknown kind
        // stays plain) and every other code block (its fence's language, CodeFenceLanguage; a fence that names none is
        // guessed only within CodeGuessable's bounds; "plaintext" never). Static: no member, no XAML.
        // Parameters: blocks — the parsed view; model — its items; cards — its card models (their `language` is set here);
        //             out — receives codeJobs.
        // Throws std::bad_alloc only (_RenderLevel's net contains it).
        static void _CollectCodeJobs(const std::vector<::Agentmaster::MdBlock>& blocks,
                                     const ::Agentmaster::TranscriptItemModel& model,
                                     const std::vector<std::shared_ptr<DiffCard>>& cards,
                                     LevelRender& out);
        // Hand view `level`'s jobs to the highlighter thread (SubmitCodeBatch) with a fresh cancel flag (an older batch of the
        // view is cancelled first); its answers come back, chunk by chunk, through the dispatcher to _ApplyCodeHighlights.
        // The batch is done in order, so the code the reader sees first goes first: document order for a view that opens at
        // its top, rotated to start at the reader's turn for one a box click re-rendered (LevelView::pendingTurnJump).
        // Parameters: level — the view (its render just landed); jobs — its code (moved from).
        // Throws std::bad_alloc only (_ApplyLevelRender contains it).
        void _SubmitCodeHighlights(int level, std::vector<::Agentmaster::CodeJob>&& jobs);
        // A chunk of highlighter answers for view `level` (UI thread): unless the overlay was retargeted, refreshed or closed
        // since (`generation`) or the view reset (`epoch`), each answer's runs go into the model - a card's rows
        // (DiffCard::rowRuns: a side's lines, already cut on the highlighter thread, moved to their rows by
        // DiffCard::sideRows) or a block's (LevelView::codeRuns) - and the code of the items that are BUILT is recolored IN
        // PLACE (_SetCodeBlockText, _RecolorCardRows): the same characters in colored runs, so nothing is released, rebuilt,
        // re-measured or re-anchored (monospace: a bold or italic style keeps the widths). Hidden views too - no layout is
        // read. An item not built takes its colors at its build.
        // Parameters: level, generation, epoch — the batch's view and the stamps it was submitted under; results — the chunk.
        // Never throws: a failure is logged (Rule #18) and the code stays as it is drawn.
        void _ApplyCodeHighlights(int level, uint64_t generation, uint64_t epoch, std::vector<::Agentmaster::CodeJobResult>&& results) noexcept;
        // Expand's lines read from the file NOW (§3l) get colors too: when a file is read for Expand, its whole text (within
        // kCodeHighlightMaxChars) goes to the highlighter as a one-job batch answered per line (CodeJob::splitLines); the
        // lines become _diffFileRuns and the revealed lines of every built card of that file are recolored in place.
        // Parameters: path — the file as the cards name it; lines — its lines as read.
        // Never throws (contained + logged): the revealed lines then stay plain.
        void _SubmitFileHighlight(const std::wstring& path, const std::shared_ptr<const std::vector<std::wstring>>& lines) noexcept;
        // A file's highlight answer (UI thread): unless the overlay moved on since (`generation`), its lines (cut on the
        // highlighter thread) become _diffFileRuns, and the revealed lines of every built Diff card of that file are
        // recolored in place (_RecolorRevealedCode).
        // Parameters: generation — the stamp the job was submitted under; results — the answer (one job).
        // Never throws: a failure is logged (Rule #18) and the revealed lines stay plain.
        void _ApplyFileHighlight(uint64_t generation, std::vector<::Agentmaster::CodeJobResult>&& results) noexcept;
        // Bring a view up to the overlay's code theme: when its built items were drawn in another theme (it was hidden when the
        // theme was picked: LevelView::codeTheme), its built code is recolored in place (_RecolorRealizedCode). Called by the
        // pump (the view on screen) and by a theme pick (the view on screen). A no-op for a view in the theme, and for one not
        // Done.
        // Parameters: view - the view.
        // Never throws: a failure is logged (Rule #18) and the view stays marked, so its next pump tries again.
        void _SyncCodeTheme(LevelView& view) noexcept;
        // The per-line runs of file lines [first, last) of `path` (clamped), for revealed rows; empty when the file has none
        // (not highlighted, not yet, or of unknown kind).
        // Parameters: path — the file; first, last — the lines (0-based).
        // Returns one vector per line, or none. Throws std::bad_alloc only.
        std::vector<std::vector<::Agentmaster::CodeRun>> _FileLineRuns(const std::wstring& path, int first, int last) const;
        // Fill a text block with `code` in the code theme: each run in its resolved look (ResolveCodeStyle: color, weight,
        // slant, underline), the text between runs in the theme's text color; no runs = one plain string (the fast path).
        // Run offsets past the text (a line DiffDisplayLine cut) are clipped. Used both to build a text block and to
        // RECOLOR a built one in place (whatever it held - plain text or another theme's runs - is replaced).
        // Parameters: text — the block (its Text / Inlines are replaced); code — the text to show; runs — its runs or null.
        // Throws winrt::hresult_error / std::bad_alloc (every caller's build contains them).
        void _SetCodeText(const winrt::Windows::UI::Xaml::Controls::TextBlock& text,
                          std::wstring_view code,
                          const std::vector<::Agentmaster::CodeRun>* runs) const;
        // A CODE BLOCK's text block: _SetCodeText of the block's code, plus the "cut" note when the view capped the block
        // (MdBlock::truncated) - one recipe for its build and its recolor in place.
        // Parameters: text — the block's text block; block — the code block; runs — its runs or null.
        // Throws winrt::hresult_error / std::bad_alloc (the callers contain them).
        void _SetCodeBlockText(const winrt::Windows::UI::Xaml::Controls::TextBlock& text,
                               const ::Agentmaster::MdBlock& block,
                               const std::vector<::Agentmaster::CodeRun>* runs) const;
        // Recolor in place the built code rows of hunk `hunk` of `card` (DiffCard::rowCode) from its model
        // (DiffCard::rowRuns; a row without runs is drawn in the theme's text color). A no-op for a card not built.
        // Parameters: card — the card; hunk — the hunk's index; side — 0: only the new side's rows (context, added), 1: only
        //             the old side's (removed) - the rows one answer colored -, -1: every row (a theme pick).
        // Throws winrt::hresult_error / std::bad_alloc (the callers contain them).
        void _RecolorCardRows(DiffCard& card, size_t hunk, int side) const;
        // Recolor in place the lines Expand revealed on `card` (DiffCard::revealedCode) from its file's highlight
        // (_diffFileRuns; none yet = the theme's text color). A no-op for a card with no revealed line built.
        // Parameters: card — the card.
        // Throws winrt::hresult_error / std::bad_alloc (the callers contain them).
        void _RecolorRevealedCode(DiffCard& card) const;
        // Record the code text blocks of revealed lines just built (DiffCard::revealedCode), each with its file line: the
        // k-th is line max(firstLine, 0) + k - DiffRevealRows' and _FileLineRuns' clamp, so the three stay parallel.
        // Parameters: card — the card; firstLine — the first file line asked for; texts — _MakeDiffLines' code text blocks.
        // Throws std::bad_alloc only.
        static void _NoteRevealedCode(DiffCard& card, int firstLine, const std::vector<winrt::Windows::UI::Xaml::Controls::TextBlock>& texts);
        // The code theme's plain text brush (made on first use; replaced when the theme changes).
        // Returns the brush. Throws winrt::hresult_error on a XAML failure.
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _CodeTextBrush() const;
        // Switch the code theme (the header's palette menu, or an open following another window's pick): the looks are
        // made again, the code of the view on screen is recolored in place in the new colors (a hidden view catches up when
        // it is shown: _SyncCodeTheme), and the pick is remembered for every window when asked. An unknown id is the default
        // theme (FindCodeTheme).
        // Parameters: id — the theme's id; remember — write it to settings.json (a pick) or not (an open); why — the [nav] line's.
        // Never throws: every step is contained and logged; the theme moves first.
        void _SetCodeTheme(std::wstring_view id, bool remember, std::wstring_view why) noexcept;
        // Recolor in place every BUILT code text block of `view` - its code blocks (LevelView::codeTexts) and its built Diff
        // cards' rows and revealed lines - in the current theme, from the runs the model holds. Nothing is released or
        // rebuilt, so the reader's line never moves.
        // Parameters: view — the view (nothing built: nothing to do).
        // Throws winrt::hresult_error / std::bad_alloc (callers contain them).
        void _RecolorRealizedCode(LevelView& view);
        // Fill the palette button's menu at each open: a checked item per theme (kCodeThemes order, the current one ticked).
        // Parameters: menu — the menu (its items are replaced).
        // Throws winrt::hresult_error / std::bad_alloc (the menu's Opening handler contains them).
        void _FillCodeThemeMenu(const winrt::Windows::UI::Xaml::Controls::MenuFlyout& menu);
        // The code theme last picked in ANY window (AppSettings::transcriptOverlayCodeTheme, read fresh - the
        // _RememberedWrapLines recipe). Returns the default's id also when the read fails (logged).
        static std::wstring _RememberedCodeTheme() noexcept;
        // Store `id` for every window's next open: the freshest-disk RMW of just that field, skipped when the file holds it.
        // Best-effort: a failed write (logged) costs only the remembered pick.
        // Parameters: id — the theme just picked.
        static void _RememberCodeTheme(std::wstring_view id) noexcept;
        // Stop the highlighter's work for `view` (its batch's cancel flag) - before the view is reset or released.
        // Parameters: view — the view. Never throws.
        static void _CancelCodeWork(LevelView& view) noexcept;
        // The splitter between the outline and the page (the user's "The vertical line splitting between left and right
        // size should be resizable with drag and drop"): a press captures the pointer and pins the start (x, width); each
        // move sets the width from those (1:1 with the pointer, clamped); the release or a lost capture ends it and
        // remembers the width for every window; a double-click puts the default back. The resize cursor shows while the
        // pointer is over it or dragging, and the hairline lights up.
        // Parameters: view — the Diff view (its frame and splitter exist).
        // Throws winrt::hresult_error on a XAML failure (the view's build contains it).
        void _WireDiffOutlineSplitter(LevelView& view);
        // The TEMP button's click (and a fresh open reading another window's choice): show (`show` true) or hide every
        // temporary file of the Diff tab - its cards, its changed-back notes, its outline entries - and remember the choice
        // for every window when asked (the user's "Add a toggle for showing/hiding temp files, through temp button").
        // Parameters: show — the state wanted; remember — write it to settings.json (the button) or not (an open following
        //             the remembered state); why — for the [nav] transcript-diff-temp line.
        // Never throws: every step is contained and logged (Rule #18); the flag moves first, so the next build of the page
        // follows it even when a repaint failed.
        void _SetDiffShowTemp(bool show, bool remember, std::wstring_view why) noexcept;
        // Bring the Diff view `view` up to _diffShowTemp: its temporary items take room again or none (the reader's top line
        // kept where it is, AgentVirtualItems::KeepTopThrough), the headings whose counts change are built again, the
        // outline's temporary entries and its "N temp files hidden" line show or go, the button and (for the current view)
        // the status follow. A no-op for the items when the view already is in that state.
        // Parameters: view — the Diff view (a view never rendered only records the state).
        // Throws winrt::hresult_error / std::bad_alloc (_SetDiffShowTemp and _ApplyLevelRender contain them).
        void _ApplyDiffTempVisibility(LevelView& view);
        // Paint the Diff view's TEMP button for _diffShowTemp: a tinted face (the ↵ toggle's ON look) while temporary files
        // show, a hairline frame and dim words while they are hidden; its tip says which, how many files, and that a click
        // flips it for every window. While the view has no temporary file (or no render yet) it stays in its place DIMMED -
        // the hairline frame and the faint inactive word, a click doing nothing, its tip saying there is none (the user's
        // "also other toggle icons please", TRANSCRIPT_OVERLAY.md §3p) - where it used to be collapsed. No-op before the view's
        // frame exists.
        // Parameters: view — the Diff view.
        // Throws winrt::hresult_error on a XAML failure (every caller contains it).
        void _UpdateDiffTempButton(LevelView& view);
        // The temp button's state last chosen in ANY window (AppSettings::transcriptOverlayDiffShowTemp, read fresh from
        // settings.json - the _RememberedWrapLines recipe). Returns true (temporary files shown, the default) also when the
        // read fails (logged).
        static bool _RememberedDiffShowTemp() noexcept;
        // Store `show` as the state every window's next open uses: the freshest-disk read-modify-write of just that field,
        // skipped when the file already holds it (the _RememberWrapLines recipe). Best-effort: a failed write (logged)
        // costs only the remembered state.
        // Parameters: show — the state just chosen (true = temporary files shown).
        static void _RememberDiffShowTemp(bool show) noexcept;
        // A Bash row of the Diff page ("- `$` <reason> ×N", IsTranscriptDiffBashRow): a "$" chip, the reason (its own styled
        // runs: a command shown as code stays code), and - for a reason repeated in the turn - a "×N" pill. No list marker:
        // the chip is the row's mark.
        // Parameters: block — the row's list-item paragraph.
        // Returns the row. Throws winrt::hresult_error / std::bad_alloc (the item build contains them).
        winrt::Windows::UI::Xaml::FrameworkElement _BuildDiffBashRow(const ::Agentmaster::MdBlock& block);
        // Make the MODELS of every card of a Diff document, on the render's pool thread: per card item (model.cards order)
        // its hunks (ParseUnifiedDiff), the file Expand reads, the header's words and counts, the number column's digits and
        // whether it starts open (at most kDiffCardOpenRows lines). Static: it touches no member and no XAML.
        // Parameters: blocks — the parsed document; model — its items; out — receives one card per model.cards entry.
        // Throws std::bad_alloc only (_RenderLevel's net contains it).
        static void _PrepareDiffCards(const std::vector<::Agentmaster::MdBlock>& blocks, const ::Agentmaster::TranscriptItemModel& model, std::vector<std::shared_ptr<DiffCard>>& out);
        // Build the XAML of DIFF CARD `card` (the card's model is kept; this draws it as the reader left it): a header bar
        // (chevron, the file as shown, its +a -d with five bars, what the block is, a "Viewed" box, ticked when it was) over
        // the hunks - each hunk's header row, its lines with the old and new line numbers on red / green bands, the lines
        // Expand revealed so far - and an expand row above every hunk and below the last one. A closed card has no body
        // until it is opened.
        // Parameters: card — the card's model (its XAML members are null: a fresh build, or released before).
        // Returns the card's root element. Throws winrt::hresult_error / std::bad_alloc (the item build contains them).
        winrt::Windows::UI::Xaml::FrameworkElement _BuildDiffCard(const std::shared_ptr<DiffCard>& card);
        // Drop every XAML reference of a card whose item left the virtualized list: its parts, its rows, its note - the
        // model (open, Viewed, the revealed counts, the located hunks) stays for the next build.
        // Parameters: card — the card. Never throws.
        static void _ReleaseDiffCardXaml(DiffCard& card) noexcept;
        // Build a card's body: per hunk its expand row (only where lines can lie above it: a hunk at the file's start has
        // none), its header row and its lines - and the lines Expand revealed above and below it, shown again from the file
        // read for this open (_ReapplyDiffReveals) -; then the expand row below the last hunk, and the note of a card cut at
        // the block cap or without line numbers. No horizontal scroll view: the code WRAPS (the user's ask) - with the ↵
        // toggle on, a long line continues on the next visual line under its own code; with ↵ off the page measures it at
        // its full width and cuts it at the right edge like every other line. At the card's build, or on its first open.
        // Parameters: card — the card (its hunks parsed). Throws winrt::hresult_error / std::bad_alloc.
        void _BuildDiffCardBody(const std::shared_ptr<DiffCard>& card);
        // Show again, in a freshly built body, the lines Expand had revealed (card.revealedAbove / revealedBelow, counted
        // per hunk), read from the file as it was read for this open (_diffFiles) at the places LocateHunkNewSide found -
        // one run of lines above and one below each hunk (the clicks' several runs, drawn alike), with the yellow edge and
        // the card's legend. Nothing to do for a card nothing was revealed in (or whose file is no longer cached).
        // Parameters: card — the card (its body just built). Throws winrt::hresult_error / std::bad_alloc.
        void _ReapplyDiffReveals(DiffCard& card);
        // A run of diff lines as ONE grid: a row per line, each row a numbers cell (DiffNumbersText: old number, new number,
        // +/- mark, in a monospace font) and a WRAPPING code cell, so a long line's continuation hangs under its own code
        // and its numbers stay level with its first visual line; under them childless bands spanning a run's rows (green
        // under added lines, red under removed ones, a stronger tint under their numbers). Two text blocks per line and a
        // row definition - never a grid per line. The code cells are selectable with the shared text menu (a line copies as
        // code, without its numbers or mark); a selection stays inside one line. Lines read from the file as it is now
        // (`fromFileNow`) carry a yellow left edge. A line with its code RUNS (§3o) is drawn in the code theme's colors
        // (_SetCodeText); one without them - not highlighted yet, or never - in the theme's plain text color.
        // Parameters: rows — the lines (NumberHunkRows' numbering: 0 = no number on that side); digits — the card's
        //             numberDigits; fromFileNow — see above; rowRuns — each line's runs, parallel to `rows` (null, or a
        //             shorter vector: the rest plain); codeTexts — receives each line's CODE text block, parallel to `rows`
        //             (a null one for a "\ No newline" row), for the recolor in place (DiffCard::rowCode / revealedCode), or
        //             null.
        // Returns the grid. Throws winrt::hresult_error / std::bad_alloc.
        winrt::Windows::UI::Xaml::FrameworkElement _MakeDiffLines(const std::vector<::Agentmaster::DiffRow>& rows,
                                                                  int digits,
                                                                  bool fromFileNow,
                                                                  const std::vector<std::vector<::Agentmaster::CodeRun>>* rowRuns = nullptr,
                                                                  std::vector<winrt::Windows::UI::Xaml::Controls::TextBlock>* codeTexts = nullptr) const;
        // Build expand row `row` of `card` (a full-width button: an arrow and its label) and record it in card.expandRows /
        // card.expandLabels; its click runs _ExpandDiffCard. Its label says what a click shows - before the file is read, as
        // much as the hunks' own numbers tell (_SyncDiffExpandRows refines it once the file is known).
        // Parameters: card — the card; row — h for the row above hunk h, hunks.size() for the row below the last.
        // Returns the button. Throws winrt::hresult_error / std::bad_alloc.
        winrt::Windows::UI::Xaml::Controls::Button _MakeDiffExpandRow(const std::shared_ptr<DiffCard>& card, size_t row);
        // Open or close a card: its body's visibility and its chevron, building the body first when it was never built.
        // Parameters: card — the card; open — the new state. Throws winrt::hresult_error / std::bad_alloc.
        void _SetDiffCardOpen(const std::shared_ptr<DiffCard>& card, bool open);
        // The "Viewed" box's click (GitHub's: a file the reader is done with): ticked closes the card and dims its outline
        // entry; unticked opens it again. Lives as long as the overlay's view (never remembered across opens).
        // Parameters: card — the card; viewed — the box's new state. Throws winrt::hresult_error / std::bad_alloc.
        void _SetDiffCardViewed(const std::shared_ptr<DiffCard>& card, bool viewed);
        // An expand row's click: reveal more lines around a hunk from the file AS IT IS NOW (the user's pick): the file's
        // lines when already read, else a read off the UI thread first (_LoadDiffFileAsync), the expansion queued for it
        // (one read per file however many clicks wait for it).
        // Parameters: card — the card; row — the expand row's index (h: above hunk h; hunks.size(): below the last).
        // Never throws: a failure is logged (Rule #18) and the card stays as it was.
        void _ExpandDiffCard(const std::shared_ptr<DiffCard>& card, size_t row) noexcept;
        // Apply one expansion with the file's lines known: find each hunk in the file (LocateHunkNewSide, once per hunk),
        // then insert up to kDiffExpandStep lines - going up from the hunk (a gap between two hunks of at most
        // kDiffGapExpandAll lines opens whole), or down from the last one - numbered from the hunk's own numbers and marked
        // "from the file now". A hunk the file no longer holds, or a file that cannot be read, turns the rows into a dim
        // note saying so (_SyncDiffExpandRows). A card whose XAML is not built (released by the virtualized list) only
        // counts the lines: its next build shows them.
        // Parameters: card — the card; row — as for _ExpandDiffCard; fileLines — the current file (null: it cannot be read).
        // Throws winrt::hresult_error / std::bad_alloc (_ExpandDiffCard and _OnDiffFileLoaded contain them).
        void _ApplyDiffExpansion(DiffCard& card, size_t row, const std::shared_ptr<const std::vector<std::wstring>>& fileLines);
        // Bring every expand row of `card` in line with what is known: with the file read (`fileLines`), each row's label
        // counts the lines it can still show and a row with none left is collapsed; a row whose hunk is no longer in the file
        // (or a file that cannot be read) is disabled with a dim label saying why. Without the file, the hunks' numbers
        // decide (a gap of 0 lines has no row).
        // Parameters: card — the card; fileLines — the current file, or null when it is not read yet / cannot be read;
        //             readFailed — true when it was read and could not be.
        // Throws winrt::hresult_error / std::bad_alloc.
        void _SyncDiffExpandRows(DiffCard& card, const std::vector<std::wstring>* fileLines, bool readFailed);
        // Read a file's current lines on a pool thread (UTF-8, a BOM dropped, at most kDiffFileMaxBytes), then hand them to the
        // UI thread (_OnDiffFileLoaded). Static, holding only `weak` (the last-ref-on-a-pool-thread gotcha); never lets an
        // exception escape (a fire_and_forget escape is a process kill).
        // Parameters: weak / dispatcher — the overlay and its UI thread; path — the file; generation — the overlay's stamp.
        static winrt::fire_and_forget _LoadDiffFileAsync(winrt::weak_ref<AgentTranscriptOverlay> weak,
                                                         winrt::Windows::System::DispatcherQueue dispatcher,
                                                         std::wstring path,
                                                         uint64_t generation);
        // A file read landed: cache its lines (null for a file that could not be read) and run every expansion that waited
        // for it, in click order. A result for an older generation (the overlay was retargeted, refreshed or closed) is dropped.
        // Parameters: path — the file; lines — its lines, or null; generation — the stamp the read started under.
        // Never throws: a failure is logged (Rule #18).
        void _OnDiffFileLoaded(const std::wstring& path, std::shared_ptr<const std::vector<std::wstring>> lines, uint64_t generation) noexcept;
        // Create `level`'s scroll view + content stack (once), set to the current line-wrap mode
        // (_wrapLines), and put it in the body.
        void _EnsureLevelView(int level);
        // Show `text` in place of `level`'s content (Loading / Empty), creating the placeholder once.
        void _SetLevelMessage(int level, const std::wstring& text);
        // Start `level`'s (a view's) background render (state Loading), with the view's render options as they stand now
        // (_ViewOptions — a box tab's ticks are read HERE, on the UI thread, never by the pool thread), the chain button's
        // state (!_showChain: the current session alone, §3p), its epoch, and the open's loaded transcript (_load, made here
        // at the open's first render).
        void _StartLoad(int level);
        // The background half: render + parse on a pool thread, then hand the result to
        // _ApplyLevelRender on the UI thread. Static so it holds NO reference to the overlay while off
        // the UI thread — only `weak`, resolved back on the UI thread (the last-ref-on-a-pool-thread
        // teardown gotcha). Never lets an exception escape (a fire_and_forget escape is a process kill).
        // Parameters: weak / dispatcher — the overlay and its UI thread; source — the conversation; level — the view
        //   index; generation / epoch — the overlay's and the view's stamps at the start (_ApplyLevelRender drops a
        //   result whose stamps are stale); options — the view's render options (a copy: the pool thread owns it);
        //   currentSessionOnly — the chain button was unchecked when the render started: the current session alone (§3p);
        //   load — the open's loaded transcript (P5), held for the render's length; null renders from the file alone.
        static winrt::fire_and_forget _LoadLevelAsync(winrt::weak_ref<AgentTranscriptOverlay> weak,
                                                      winrt::Windows::System::DispatcherQueue dispatcher,
                                                      TranscriptOverlaySource source,
                                                      int level,
                                                      uint64_t generation,
                                                      uint64_t epoch,
                                                      ::Agentmaster::TurnsOptions options,
                                                      bool currentSessionOnly,
                                                      std::shared_ptr<TranscriptLoad> load);
        // Render view `level` of `source` into `out` (path resolve, the view's text under `options`, the block parse; the
        // tool areas are folded wherever the full call lines show — options.ops, which is exactly Default, Full and Max
        // among the levels). A Claude transcript renders from the open's load (`load`: _TakeLoadedTranscript - the first
        // render of the open makes it, the others reuse it), or from its file when `load` is null. With `currentSessionOnly`
        // (the chain button unchecked, §3p) the turns view and the Diff document print the current session alone
        // (TurnsSelection::currentSessionOnly); either way the render's facts say whether the conversation has a chain and how
        // long it is (LevelRender::chainKnown / chained / chainSessions) - the chain button's look and the status words. A
        // box tab of a Codex session has nothing to render (Codex has no turns view): `out` gets a message saying so. Runs on
        // the pool thread; touches no member. Never throws (contained + logged).
        static void _RenderLevel(const TranscriptOverlaySource& source,
                                 int level,
                                 const ::Agentmaster::TurnsOptions& options,
                                 bool currentSessionOnly,
                                 TranscriptLoad* load,
                                 LevelRender& out) noexcept;
        // The open's loaded transcript for the file at `path` (P5): the one already in `load` when it is that file, unchanged
        // since (its size and last write time), else a new load that replaces it. Under `load.lock`, so renders started together
        // make ONE load: the first loads, the others wait and reuse it. The replaced load is released after the lock (on this
        // pool thread). Pool thread only (it reads and parses the file).
        // Parameters: load — the open's slot; path — the transcript the render reads; note — receives the log line's words
        //   (LevelRender::loadNote).
        // Returns the load, or null when the transcript can't be read (gone, locked, never written) or the load failed
        // (logged). Never throws.
        static std::shared_ptr<const ::Agentmaster::LoadedTranscript> _TakeLoadedTranscript(TranscriptLoad& load, const std::wstring& path, std::wstring& note) noexcept;
        // Drop the overlay's reference to the open's loaded transcript (_load) - at a close, a Refresh and a new conversation
        // - handing it to a pool thread (_ReleaseTranscriptLoadAsync): the last reference to a parsed 500 MB transcript frees
        // ~2 GB of small blocks, seconds the UI thread must never spend inside a close or a click. A render still running
        // keeps the load alive until it ends (and frees it then, on its own pool thread). UI thread. Never throws.
        void _DropTranscriptLoad() noexcept;
        // Release `load` on a pool thread (see _DropTranscriptLoad). Static and holding nothing of the overlay; never lets an
        // exception escape (a fire_and_forget escape is a process kill) - a failed hop releases on the calling thread.
        // Parameters: load — the reference to release (moved in).
        static winrt::fire_and_forget _ReleaseTranscriptLoadAsync(std::shared_ptr<TranscriptLoad> load);
        // The Diff tab's OUTLINE and status words, read off its parsed blocks on the pool thread (_RenderLevel): every top-level
        // turn heading starts a turn (TurnHeadingNumber; "Work before the first prompt" is turn 0); the first line of the first
        // message quoted under a "❯" or "✉" label is its title; every top-level ```diff block is one of its files - its shown
        // path from the fence's info, its +/- from its rows (ParseUnifiedDiff). A turn with no diff block is counted but left
        // out of the outline. The words: "23 turns · 9 with changes · 14 files · +412 −87" (files counted once each, by path).
        // A file whose shown name is temporary ("temp/...", IsDiffTempPath) is marked so on its entry, and the words are made a
        // second time with the temporary files left out ("… · 12 files · +400 −80 · 2 temp files hidden"), for while the
        // temp button hides them.
        // Parameters: blocks — the parsed Diff document; out — receives `outline`, `diffSummary`, `diffSummaryNoTemp` and
        //             `diffTempFiles`.
        // Throws std::bad_alloc only (_RenderLevel's net contains it).
        static void _ScanDiffOutline(const std::vector<::Agentmaster::MdBlock>& blocks, LevelRender& out);
        // UI thread: adopt a finished render — unless the overlay was retargeted, refreshed or closed
        // since (`generation` mismatch) or this one view was reset by a box click (`epoch` mismatch): its blocks, items,
        // areas, chain and card models become the view's, its virtualized list starts over on them (every item estimated),
        // a box click's pending turn jump lands, and the build ticks begin.
        void _ApplyLevelRender(int level, uint64_t generation, uint64_t epoch, LevelRender&& render);
        // Queue one build tick (Low priority), unless one is already queued.
        void _SchedulePump();
        // One build tick: the CURRENT view's virtualized list builds what its viewport needs within kSliceBudget /
        // kSliceUnits (nearest the viewport first; a jump's or the end-follow's correction first), then the jump buttons
        // and the Diff outline's highlight follow, and another tick is queued while the list has more to do. Stale
        // (`generation` mismatch) or closed: does nothing.
        void _Pump(uint64_t generation);
        // Run one build tick for the current view NOW, inside the calling handler (a fold toggled, a jump made): the screen it
        // changed is built before the next frame, never a blank viewport for one. Never throws (contained + logged).
        void _PumpNow() noexcept;
        // Build item `item` of view `level` (the virtualized list's build callback): a Block as the overlay always drew it
        // (its quote bars in its speaker's color, its list markers, its gap above - none for a fold's first block, which
        // carries the old fold panel's top margin instead - a chain row's links), a fold row, an empty area's note, the
        // Diff tab's card / Bash row / heading, the closing note.
        // Parameters: level — the view; item — an index into its model.items.
        // Returns the element. Throws winrt::hresult_error / std::bad_alloc (the list contains them: a note in its place).
        winrt::Windows::UI::Xaml::FrameworkElement _BuildItem(int level, size_t item);
        // The typography and the column the estimates of view `view` use: the overlay's sizes, the text column's width (the
        // virtualized list's panel once laid out, else the scroll view's width less its padding) and the wrap mode.
        // Never throws (a failed read gives the defaults).
        ::Agentmaster::TranscriptItemMetrics _ItemMetrics(const LevelView& view) const noexcept;
        // View `level`'s scroll view changed size (the window, full screen, the box row): when the text column's width
        // changed, every item not built is estimated again for it (AgentVirtualItems::Reestimate); either way a build tick
        // is asked for (a taller viewport needs more items). Never throws (contained + logged).
        void _OnViewResized(int level) noexcept;
        // Whether item `item` of `view` takes room: not a block of a closed fold, nor - while the Diff view hides them
        // (LevelView::diffHideTemp) - a temporary file's card or changed-back note (LevelView::diffTempItems). Never throws.
        static bool _ItemShown(const LevelView& view, size_t item) noexcept;
        // Item `item`'s work units for a build tick's budget (P3): an open diff card counts its lines, everything else 1.
        // Never throws.
        static size_t _ItemCost(const LevelView& view, size_t item) noexcept;
        // Item `item` of `view` left the virtualized list: a card forgets its XAML (its model stays). Never throws.
        static void _ItemReleased(LevelView& view, size_t item) noexcept;
        // The card model of card item `item` (its place in model.cards), or null. Never throws.
        static std::shared_ptr<DiffCard> _CardOfItem(const LevelView& view, size_t item) noexcept;
        // The summary row of fold `fold` of view `level` (a button: chevron + MdToolAreaSummary of its area), its chevron
        // and its click following the fold's state (view.foldOpen).
        // Parameters: level — the view; fold — an index into model.folds; firstBlock / above — the area's first block and
        //             the block above it (the gap above the row).
        // Returns the row. Throws winrt::hresult_error / std::bad_alloc.
        winrt::Windows::UI::Xaml::FrameworkElement _BuildFoldRow(int level, size_t fold, const ::Agentmaster::MdBlock& firstBlock, const ::Agentmaster::MdBlock* above);
        // The one-line note an EMPTY area becomes ("no tool calls", from its single item, lined up with
        // the fold rows' text).
        // Parameters: firstBlock — the area's only block; above — the block above it (the gap), or nullptr.
        winrt::Windows::UI::Xaml::FrameworkElement _BuildEmptyAreaNote(const ::Agentmaster::MdBlock& firstBlock, const ::Agentmaster::MdBlock* above);
        // The note closing a view cut at a cap or whose parse failed part-way (the Closing item).
        // Parameters: view — the view (its truncated / failed flags say which note). Throws winrt::hresult_error.
        winrt::Windows::UI::Xaml::FrameworkElement _BuildClosingNote(const LevelView& view);
        // Open or close fold `fold` of view `level`: its state, its blocks shown or hidden in the virtualized list, its row
        // rebuilt (the chevron), the line at the top of the view kept where it is, the changed screen built at once.
        // Parameters: level — the view; fold — the fold; open — the new state.
        // Throws winrt::hresult_error (the row's click contains it).
        void _SetFoldOpen(int level, size_t fold, bool open);
        // The "Expand all" switch: flip the current level's expandAll and open / close every fold of it (the line at the top
        // of the view kept where it is).
        void _ToggleExpandAll();
        // Show the "Expand all" switch only while the current level has folds, labelled for what a click
        // does next ("Expand all" / "Collapse all").
        void _UpdateExpandAllButton();
        // The header's ↵ LINE-WRAP toggle: flip _wrapLines, re-lay out the level on screen under the new
        // mode while keeping the reader on the same passage (_SyncWrapMode; a hidden level catches up when
        // it is next shown), remember the choice for every window's next open (_RememberWrapLines), then
        // repaint the toggle. Deliberately unlogged — a pure view toggle (the CLAUDE.md logging convention).
        // Throws winrt::hresult_error only from the repaint (the toggle's Click handler contains it); the
        // mode is already applied and remembered by then.
        void _ToggleWrapLines();
        // Paint the toggle for _wrapLines: ON = an accent-tinted face with an accent hairline and a bright
        // glyph; OFF = no face and a dim glyph. The tooltip and the screen-reader name state the mode and
        // what a click does. No-op before _BuildUi made the toggle.
        // Throws winrt::hresult_error on a XAML failure (every caller contains it).
        void _UpdateWrapButton();
        // Bring `view`'s scroll view to _wrapLines, keeping the reader on the same passage: switch the mode, then every item
        // not built gets a fresh estimate for the new column (AgentVirtualItems::Reestimate) while the built ones are laid out
        // again by XAML - a few screens of them, not the whole view - and report their new heights; the scroll view's
        // anchoring keeps the line at the top in place through it. No-op when the view has no scroll view yet or already has
        // the mode. Call it for the VISIBLE level (a hidden one catches up when it is shown again).
        // Parameters: view — the level to bring up to date (the current one).
        // Never throws: a failure is logged (Rule #18); view.wrapLines then says which mode the view
        // really has, so the next select retries a switch that never applied.
        void _SyncWrapMode(LevelView& view) noexcept;
        // The line-wrap state last chosen in ANY window (AppSettings::transcriptOverlayWrapLines, read fresh
        // from settings.json — a small file read on the UI thread, the ColorPickupFlyout idiom).
        // Returns true (wrap, the default) when long lines should wrap — also when the read fails (logged).
        static bool _RememberedWrapLines() noexcept;
        // Store `wrap` as the state every window's next open uses: a FRESHEST-DISK read-modify-write of just
        // that field (never a stale in-memory copy over a cog Save or another window's change), skipped when
        // the file already holds it. Best-effort: a failed write (logged) costs only the remembered state —
        // the view on screen has already switched.
        // Parameters: wrap — the state just chosen (true == long lines wrap).
        static void _RememberWrapLines(bool wrap) noexcept;
        // ---- the chain button (TRANSCRIPT_OVERLAY.md §3p; the user's ask of 2026-12-07) ----
        // The header's CHAIN toggle was clicked: flip what every tab shows - the whole session chain, or the current session
        // alone (_SetShowChain, remembered for every window). A no-op while the button is dimmed: the conversation is known to
        // continue no earlier session (or is a Codex session), so there is nothing to hide or show (the user's pick
        // "Dimmed"). Keyboard focus stays on the button (like a box's), so a second click is one key away.
        // Never throws: every step is contained and logged (Rule #18).
        void _ToggleShowChain() noexcept;
        // Switch the chain view to `show` (TRANSCRIPT_OVERLAY.md §3p): the flag first, then - when it changed and the overlay is
        // open - every rendered view re-rendered under it (_RerenderForChain: each reader kept on their turn), the choice
        // remembered for every window when asked, the button repainted, one [nav] line. Show calls it with remember = false
        // to follow another window's choice (a view of this conversation already rendered here is rendered again).
        // Parameters:
        //   show     — true: every session of the chain shows (the default); false: the current session alone.
        //   remember — write it to settings.json (the button) or not (an open following the remembered state).
        //   why      — for the [nav] transcript-chain line ("button", "remembered").
        // Never throws: every step is contained and logged; the flag moves first, so the next render follows it whatever failed.
        void _SetShowChain(bool show, bool remember, std::wstring_view why) noexcept;
        // Render every view that HAS a render (Loading, Done or Empty) again under the chain button's new state: each one's
        // turn at the top is kept as its pending turn jump (_TopTurnNumber, or the jump a box click left pending), the view is
        // reset (_ResetView: its old XAML leaves the screen at once and the tree on a later low-priority tick; its epoch drops
        // a render still running), and the CURRENT one renders again at once (_SelectLevel) - from the open's one load, so a
        // click costs renders, never a new parse. A view never rendered (Idle) is left alone: it renders under the new state
        // when it is first selected. No-op while closed.
        // Never throws: a failure is logged (Rule #18); a view that could not be reset keeps its old render until a Refresh.
        void _RerenderForChain() noexcept;
        // Paint the chain toggle: CHECKED (every session shows) = the ↵ toggle's tinted face and a bright glyph; UNCHECKED = no
        // face, a dim glyph; DIMMED (the conversation is known to continue no earlier session, or a Codex one: nothing to
        // hide) = no face and the faint inactive glyph, whatever the remembered state. The tip and the screen-reader name say
        // which, how many sessions an unchecked button hides, and that the choice is every window's. Before the open's
        // first render lands the button shows the remembered state (most opens learn in a second whether there is a chain).
        // Throws winrt::hresult_error on a XAML failure (every caller contains it). No-op before _BuildUi made the toggle.
        void _UpdateChainButton();
        // The chain button's state last chosen in ANY window (AppSettings::transcriptOverlayShowChain, read fresh from
        // settings.json - the _RememberedWrapLines recipe). Returns true (every session shows, the default: "checked by
        // default") also when the read fails (logged).
        static bool _RememberedShowChain() noexcept;
        // Store `show` for every window's next open: the freshest-disk read-modify-write of just that field, skipped when the
        // file already holds it (the _RememberWrapLines recipe). Best-effort: a failed write (logged) costs only the
        // remembered state; the views on screen have already switched.
        // Parameters: show — the state just chosen (true = every session of the chain shows).
        static void _RememberShowChain(bool show) noexcept;
        // Switch the full-screen view to `on` (TRANSCRIPT_OVERLAY.md §3n): lay the card out for it (_ApplyFullScreenLayout),
        // tell the page (_onFullScreenChanged — the WINDOW's full screen), remember it when asked, log one [nav] line and
        // repaint the ⛶ button. A no-op when the view already is `on`, so the page's hook is never called twice the same way.
        // Parameters:
        //   on       — the state wanted (true = the whole monitor).
        //   remember — write it to settings.json for every window's next open (the toggle) or not (Esc's step back,
        //              a close, a fresh open reading the remembered state).
        //   why      — for the [nav] transcript-fullscreen line.
        // Never throws: every step is contained and logged (Rule #18); the state flag moves first, so a failed repaint
        // never leaves the page and the overlay disagreeing about full screen.
        void _SetFullScreen(bool on, bool remember, std::wstring_view why) noexcept;
        // Lay the card out for _fullScreen: full screen = the card spans the host's every row and column (it covers the
        // backdrop, so a "click outside" has nowhere to land) with square corners and no border; the card = the middle
        // cell of the 3x3 star grid with its rounded border. Layout alone — no size math, so it follows every resize and
        // the window's own switch to full screen. No-op before _BuildUi.
        // Throws winrt::hresult_error on a XAML failure (every caller contains it).
        void _ApplyFullScreenLayout();
        // Paint the ⛶ button and the ✕ button's tip for _fullScreen: the FullScreen glyph and "Full screen (F11)" while
        // the card shows; the BackToWindow glyph and "Leave full screen" while full screen (✕'s tip then says that Esc
        // steps back first). The screen-reader name states what a click does. No-op before _BuildUi.
        // Throws winrt::hresult_error on a XAML failure (every caller contains it).
        void _UpdateFullScreenButton();
        // The full-screen state last chosen in ANY window (AppSettings::transcriptOverlayFullScreen, read fresh from
        // settings.json — the _RememberedWrapLines recipe). Returns false (the card, the default) also when the read fails
        // (logged).
        static bool _RememberedFullScreen() noexcept;
        // Store `on` as the state every window's next open uses: the freshest-disk read-modify-write of just that field,
        // skipped when the file already holds it (the _RememberWrapLines recipe). Best-effort: a failed write (logged) costs
        // only the remembered state.
        // Parameters: on — the state just chosen (true = full screen).
        static void _RememberFullScreen(bool on) noexcept;
        // Build the XAML for one block, wrapped in its containers (quote bars, list indents + markers),
        // with the gap above it from MdGapAbove placed so shared quote bars run through it.
        // Parameters: block / prev — the block, the block drawn above it (nullptr for none: a fold's first block);
        //   speakerBar — the outermost quote bar's brush (the item's speaker; null: the neutral bar);
        //   sessionRefs — the block's "session N" mentions to draw as links (a Session chain row), or nullptr;
        //   codeRuns — a code block's highlight runs (§3o; LevelView::codeRuns), or nullptr (plain);
        //   codeText — receives a code block's text block (for its recolor in place, LevelView::codeTexts), or nullptr.
        winrt::Windows::UI::Xaml::FrameworkElement _BuildBlockElement(const ::Agentmaster::MdBlock& block,
                                                                      const ::Agentmaster::MdBlock* prev,
                                                                      const winrt::Windows::UI::Xaml::Media::Brush& speakerBar,
                                                                      const std::vector<::Agentmaster::MdSessionRef>* sessionRefs = nullptr,
                                                                      const std::vector<::Agentmaster::CodeRun>* codeRuns = nullptr,
                                                                      winrt::Windows::UI::Xaml::Controls::TextBlock* codeText = nullptr);
        // Build the bare content of a block (TextBlock / code panel / rule / table), without containers. A code block is drawn
        // in the code theme (§3o): its runs' colors when it has them, the theme's text color when not.
        // Parameters: block — the block; sessionRefs, codeRuns, codeText — as for _BuildBlockElement.
        winrt::Windows::UI::Xaml::FrameworkElement _BuildBlockContent(const ::Agentmaster::MdBlock& block,
                                                                      const std::vector<::Agentmaster::MdSessionRef>* sessionRefs = nullptr,
                                                                      const std::vector<::Agentmaster::CodeRun>* codeRuns = nullptr,
                                                                      winrt::Windows::UI::Xaml::Controls::TextBlock* codeText = nullptr);
        // The brush of a speaker's quote bar (TranscriptItem::speaker): the user's, Claude's, a teammate's, or null for the
        // neutral bar. Never throws.
        winrt::Windows::UI::Xaml::Media::Brush _SpeakerBarBrush(::Agentmaster::TranscriptSpeaker speaker) const noexcept;
        // Build a Markdown TABLE block (MdBlockKind::Table - a GitHub-style pipe table, which MarkdownBlocks finds with
        // MdParseOptions::tables): a Grid in a hairline frame, the header row bold on a lighter band, body rows striped,
        // each cell a selectable text block with its inline styles and its column's alignment. Columns are STAR widths
        // weighted by their natural (one-line) widths and the grid is capped at their sum, so a wide view shows the
        // table at its natural size and a narrow one shrinks it and wraps its cells; a column never shrinks below
        // kTableMinColumnWidth (or its own width, when smaller). The natural widths come from measuring each cell of the
        // first kTableMeasuredRows rows once, detached, on the UI thread - the cost of a table is one text layout per
        // cell, paid only for tables. A table cut at the block cap gets the cut note as a last row.
        // Parameters: block - the Table block (tableAlign gives the column count; every row holds that many cells).
        // Returns the framed table. Throws winrt::hresult_error / std::bad_alloc (the build's catch contains it).
        winrt::Windows::UI::Xaml::FrameworkElement _BuildTable(const ::Agentmaster::MdBlock& block);
        // Append a table cell's runs to its text block: bold, italic, monospace code and links exactly as a paragraph
        // draws them (only http(s) links are clickable), without what only a paragraph has (a speaker label's tint, a
        // Session chain row's links, raw HTML's dimming).
        // Parameters: text - the cell's text block; runs - the cell's styled runs (MdTableCell).
        // Throws winrt::hresult_error / std::bad_alloc (the build's catch contains it); a malformed link URL is logged
        // and drawn as link-colored text.
        void _AppendCellRuns(const winrt::Windows::UI::Xaml::Controls::TextBlock& text, const std::vector<::Agentmaster::MdRun>& runs) const;
        // Append run `source` of a Session chain row to `text` with its "session N" mentions as hyperlinks
        // (each a Hyperlink whose Click calls _JumpToSession) and the text around them as plain runs in the
        // run's own bold / italic style. A row is never a speaker label, so no label tint is involved.
        // Parameters:
        //   text     — the row's TextBlock.
        //   source   — the run to append.
        //   runIndex — its index in the block's runs (MdSessionRef::run).
        //   refs     — the row's mentions (MdFindSessionRefs, filtered to sessions with a heading).
        // Returns false, appending nothing, when no mention lies in this run — the caller then builds the
        // run as usual. Throws winrt::hresult_error / std::bad_alloc (the build's catch contains it).
        bool _AppendSessionLinks(const winrt::Windows::UI::Xaml::Controls::TextBlock& text, const ::Agentmaster::MdRun& source, size_t runIndex, const std::vector<::Agentmaster::MdSessionRef>& refs);
        // A Session chain link was clicked: jump the CURRENT level to the heading item of `session` (model.sessions;
        // _JumpToItem), then move keyboard focus to the scroll view: the clicked link, left focused and scrolled out of
        // view, would otherwise be brought back into view — dragging the reader back to the list — the next time focus
        // returns to it (the scroll view's BringIntoViewOnFocusChange; a window activation restores focus). Only the level
        // on screen can be clicked, so the current level is always the link's level.
        // Parameters: session — N of the clicked "session N" (1-based).
        // Throws nothing in practice: the jump contains its own failures (_JumpToItem). Not marked noexcept only so the
        // link's Click handler keeps its belt catch.
        void _JumpToSession(size_t session);
        // A selectable, wrapping TextBlock with the shared text context menu — the base of every text
        // element the overlay draws.
        winrt::Windows::UI::Xaml::Controls::TextBlock _MakeTextBlock(double fontSize) const;
        // Build the level guide's panel (the (i) Flyout's content) for the CURRENT level: a title, the
        // comparison table from AgentMaster/TranscriptLevelGuide.h (a row per kTranscriptLevelGuide entry; a
        // column per level, least detailed first so the check marks rise as a staircase, each headed by its
        // label and the digit key that picks its tab; the current level's column tinted and its head in the
        // accent), then "Also in every level", "In no level", the Codex note and a keyboard footer. Rebuilt
        // on every open (the Flyout's Opening), so the highlighted column always follows the tab on screen;
        // ~100 small elements, built only when the user asks for the guide.
        // Returns the panel's root element (a StackPanel), its brushes explicit (the overlay is always dark).
        // Throws winrt::hresult_error on a XAML failure and std::bad_alloc (the Opening handler contains both:
        // the guide then opens with whatever content it last had).
        winrt::Windows::UI::Xaml::FrameworkElement _BuildLevelGuidePanel() const;
        // The status line under the tabs, from the current level's state.
        void _UpdateStatus();
        // The header's session line (title · short id · Codex).
        void _UpdateTitle();
        // Repaint the tab row: the current level's tab bright + underlined, the others dim.
        void _UpdateTabVisuals();
        // Drop every level's view and render (the XAML leaves the body). UI thread.
        void _ReleaseLevels() noexcept;
        // Move keyboard focus into the current level's scroll view on the next tick (its first layout
        // must happen before Focus can land).
        void _FocusBodyDeferred();
        // The header's Copy: the current level's whole Markdown to the clipboard (+ chime + [nav]).
        void _CopyCurrentLevel();
        // The header's Refresh: discard every rendered level and render the current one again (the
        // transcript keeps growing while a session works).
        void _Refresh();
        // Is `element` `ancestor` or under it in the visual tree? The focus guard's test.
        static bool _IsUnder(const winrt::Windows::UI::Xaml::DependencyObject& element, const winrt::Windows::UI::Xaml::DependencyObject& ancestor) noexcept;

        winrt::Windows::System::DispatcherQueue _dispatcher{ nullptr }; // this window's UI thread (captured at construction — the overlay is built on it)
        winrt::Windows::UI::Xaml::Controls::Grid _pageRoot{ nullptr }; // the page's Root (the focus guard's boundary)
        winrt::Windows::UI::Xaml::Controls::Grid _host{ nullptr }; // the full-page layer (backdrop + card), Collapsed while closed
        winrt::Windows::UI::Xaml::Controls::Border _backdrop{ nullptr }; // the dim surface outside the card — a press here closes
        winrt::Windows::UI::Xaml::Controls::Border _card{ nullptr }; // the reading card (94% x 84% via the host's star grid; every cell of it while full screen, _ApplyFullScreenLayout)
        winrt::Windows::UI::Xaml::Controls::Grid _headerRow{ nullptr }; // icon · title · session line · Code colors / Chain / Wrap / Copy / Refresh / Full screen / Close
        winrt::Windows::UI::Xaml::Controls::TextBlock _subtitleText{ nullptr }; // the session line
        winrt::Windows::UI::Xaml::Controls::Button _wrapButton{ nullptr }; // the header's ↵ line-wrap toggle, first of its buttons (_ToggleWrapLines)
        // That toggle's FACE, its whole content: tinted with an accent hairline while ON. Inside the content
        // (not the button's own background) because the button template's hover / press states set that
        // background through visual-state setters, which outrank a local value — an ON fill drawn there
        // would vanish under the pointer.
        winrt::Windows::UI::Xaml::Controls::Border _wrapButtonFace{ nullptr };
        winrt::Windows::UI::Xaml::Controls::FontIcon _wrapGlyph{ nullptr }; // that toggle's ↵ glyph: bright while ON, dim while OFF
        // The header's CHAIN toggle, left of ↵ (TRANSCRIPT_OVERLAY.md §3p; _ToggleShowChain), built like ↵: its face (the tinted
        // ON look, inside the content for the reason _wrapButtonFace gives) and its Segoe Fluent "Link" glyph - bright while
        // checked, dim while unchecked, faint while there is no chain to hide (_UpdateChainButton).
        winrt::Windows::UI::Xaml::Controls::Button _chainButton{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Border _chainButtonFace{ nullptr };
        winrt::Windows::UI::Xaml::Controls::FontIcon _chainGlyph{ nullptr };
        // The header's ⛶ FULL-SCREEN toggle, right before ✕ (TRANSCRIPT_OVERLAY.md §3n; ToggleFullScreen) and its glyph:
        // FullScreen while the card shows, BackToWindow while full screen (_UpdateFullScreenButton).
        winrt::Windows::UI::Xaml::Controls::Button _fullScreenButton{ nullptr };
        winrt::Windows::UI::Xaml::Controls::FontIcon _fullScreenGlyph{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Button _closeButton{ nullptr }; // the header's ✕ — a member only so its tip can say that Esc steps back first in full screen
        winrt::Windows::UI::Xaml::Controls::Grid _tabsRow{ nullptr }; // the level tabs + the status line
        std::vector<winrt::Windows::UI::Xaml::Controls::Button> _tabButtons; // one per tab: the kTranscriptCopyMenu levels in its order, then Custom, User Only, Assistant Only, then Diff
        std::vector<winrt::Windows::UI::Xaml::Controls::TextBlock> _tabLabels; // each tab's label (dim / bright)
        std::vector<winrt::Windows::UI::Xaml::Controls::Border> _tabUnderlines; // each tab's underline (accent when current)
        std::vector<int> _tabViews; // the VIEW index behind each tab position (a TurnsLevel value, a box tab's 5..7, or the Diff tab's 8) — the digit keys and the guide's "key N" read it
        // The BOX ROW under the tabs (TRANSCRIPT_OVERLAY.md §3j): "Also show:" and the twelve boxes grouped by level, in a
        // wrapping panel. Collapsed unless a box tab is current (_SyncBoxesRow); built once with the overlay.
        winrt::Windows::UI::Xaml::Controls::Grid _boxesRow{ nullptr };
        std::vector<winrt::Windows::UI::Xaml::Controls::CheckBox> _boxChecks; // one per kTranscriptViewBoxes entry, in its order
        // Each box tab's ticked box names, in view order (Custom, User Only, Assistant Only): read fresh from settings.json by
        // every Show of a new conversation (_RememberedBoxes), changed by every box click (_ToggleBox) — the in-memory copy the
        // renders use; settings.json gets each click through its own RMW (_RememberBox).
        std::array<std::vector<std::wstring>, ::Agentmaster::kTranscriptBoxViewCount> _boxes{};
        // Each view's render epoch: bumped by _ResetView (a box click re-renders ONE view), carried by its render, and checked
        // when the render lands — the overlay-wide _generation would also throw away the other views' renders. Never reset
        // with the views, so an epoch never repeats while the overlay lives.
        std::array<uint64_t, ::Agentmaster::kTranscriptViewCount> _viewEpochs{};
        // The body's layer: the level views' host (_bodyHost) with the jump buttons drawn over its bottom-right corner. A
        // separate grid, so releasing the views (_bodyHost's Clear) never takes the buttons with them.
        winrt::Windows::UI::Xaml::Controls::Grid _bodyLayer{ nullptr };
        // The JUMP buttons, stacked at the body's bottom-right: ↑ to the top, ↓ to the bottom (_JumpToEdge). Hidden until the
        // current view can be scrolled that way (_UpdateJumpButtons).
        winrt::Windows::UI::Xaml::Controls::Button _jumpTopButton{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Button _jumpEndButton{ nullptr };
        // What each jump button was last set to (-1 never, 0 hidden, 1 shown), so an update that changes nothing sets nothing.
        int8_t _jumpTopShown = -1;
        int8_t _jumpEndShown = -1;
        // The Diff tab's Expand (TRANSCRIPT_OVERLAY.md §3l): every file read so far, by its path as the card names it - its
        // current lines, or null for a file that could not be read (gone, locked, too big) - kept for the overlay's open (a
        // Refresh, a close or another conversation clears it: the file may have changed); and the expansions waiting for a
        // read still in flight (the path, the card, the expand row).
        std::unordered_map<std::wstring, std::shared_ptr<const std::vector<std::wstring>>> _diffFiles;
        std::vector<std::tuple<std::wstring, std::weak_ptr<DiffCard>, size_t>> _diffExpandWaiting;
        // Code highlighting (TRANSCRIPT_OVERLAY.md §3o): the files read for Expand, highlighted whole - each one's per-line runs
        // by its path (_SubmitFileHighlight), the paths asked for (a file job's key is its index here), and the cancel flag
        // those jobs share (set when the open's files are dropped: a Refresh, a close, another conversation).
        std::unordered_map<std::wstring, std::shared_ptr<const std::vector<std::vector<::Agentmaster::CodeRun>>>> _diffFileRuns;
        std::vector<std::wstring> _diffFileCodePaths;
        std::shared_ptr<std::atomic<bool>> _diffFileCodeCancel;
        // The code theme (the user's pick: JetBrains Rider Dark by default, others from the header's palette menu), read on
        // every open (AppSettings::transcriptOverlayCodeTheme), and the looks made from it: per (scope, outer) pair a brush and
        // the flags, made on first use (mutable: drawing code is a const build step), dropped when the theme changes.
        const ::Agentmaster::CodeTheme* _codeTheme = nullptr;
        struct CodeLook
        {
            winrt::Windows::UI::Xaml::Media::SolidColorBrush brush{ nullptr };
            uint8_t flags = 0;
        };
        mutable std::vector<CodeLook> _codeLooks;
        mutable winrt::Windows::UI::Xaml::Media::SolidColorBrush _codeThemeTextBrush{ nullptr };
        // The header's palette button (its MenuFlyout lists the themes, filled at each open: _FillCodeThemeMenu).
        winrt::Windows::UI::Xaml::Controls::Button _codeThemeButton{ nullptr };
        // The level guide: the (i) button right after the last level tab, and the Flyout it opens (its
        // Button::Flyout, so a click or Enter / Space opens it with no handler of ours). The Flyout is built
        // once with the overlay and refills its content on every Opening (_BuildLevelGuidePanel).
        winrt::Windows::UI::Xaml::Controls::Button _guideButton{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Flyout _guideFlyout{ nullptr };
        // Whether that Flyout is open, kept from its Opened / Closed events (DismissLevelGuide reads it to let
        // Esc close the guide before the overlay; Close hides an open guide).
        bool _guideOpen = false;
        winrt::Windows::UI::Xaml::Controls::TextBlock _statusText{ nullptr }; // right of the tabs: progress / size / timing
        winrt::Windows::UI::Xaml::Controls::Button _expandAllButton{ nullptr }; // far right of the tabs row: "Expand all" / "Collapse all" (only while the level has folds)
        winrt::Windows::UI::Xaml::Controls::TextBlock _expandAllLabel{ nullptr }; // that switch's text
        winrt::Windows::UI::Xaml::Controls::Grid _bodyHost{ nullptr }; // holds every level's scroll view (one visible)
        winrt::Microsoft::Terminal::UI::TextMenuFlyout _textMenu{ nullptr }; // ONE shared Copy / Select All menu for every text block

        // Shared brushes / fonts — created once, referenced by thousands of elements.
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _bodyBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _dimBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _inlineCodeBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _linkBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _markerBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _codeTextBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _codeBackBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _codeBorderBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _ruleBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _quoteBarBrush{ nullptr }; // the neutral quote bar
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _userBrush{ nullptr }; // "❯" speaker: label text
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _userBarBrush{ nullptr }; // "❯" speaker: quote bar
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _claudeBrush{ nullptr }; // "●" speaker: label text
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _claudeBarBrush{ nullptr }; // "●" speaker: quote bar
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _peerBrush{ nullptr }; // "✉" speaker: label text
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _peerBarBrush{ nullptr }; // "✉" speaker: quote bar
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _accentBrush{ nullptr }; // the current tab's underline (system accent)
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _toggleOnBrush{ nullptr }; // an ON toggle's face: the accent at ~28% — a tint on the dark card, never a solid accent block
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _toggleOnBorderBrush{ nullptr }; // an ON toggle's hairline: the accent at ~70%, what makes ON read at a glance
        // A toggle with NOTHING TO ACT ON (§3p, the user's pick "Dimmed"): its glyph or word, fainter than an OFF toggle's dim
        // one (#555 on the #1e1e1e card) - the chain button without a chain, the Diff temp button without a temp file, the sync
        // button without a turn to follow.
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _inactiveBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::SolidColorBrush _transparentBrush{ nullptr };
        winrt::Windows::UI::Xaml::Media::FontFamily _monoFont{ nullptr };
        // The Diff tab's colors (TRANSCRIPT_OVERLAY.md §3l: GitHub's dark diff palette), made once in _BuildUi and shared by
        // every card, line run, chip and outline entry - a brush per element would multiply objects by the line count.
        struct DiffPalette
        {
            winrt::Windows::UI::Xaml::Media::SolidColorBrush card{ nullptr }; // a card's face (#0d1117)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush border{ nullptr }; // a card's frame and its header's rule (#30363d)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush head{ nullptr }; // a card's header bar (#161b22)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush code{ nullptr }; // the path and the code (#e6edf3)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush plus{ nullptr }; // "+a", an added square (#3fb950)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush minus{ nullptr }; // "-d", a removed square (#f85149)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush meta{ nullptr }; // what a card is, "Viewed", the hunk header (#8b949e)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush number{ nullptr }; // the line numbers (#6e7681)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush addBand{ nullptr }; // under an added line
            winrt::Windows::UI::Xaml::Media::SolidColorBrush addNumberBand{ nullptr }; // under an added line's numbers (stronger)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush removeBand{ nullptr }; // under a removed line
            winrt::Windows::UI::Xaml::Media::SolidColorBrush removeNumberBand{ nullptr }; // under a removed line's numbers (stronger)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush hunkBand{ nullptr }; // under a hunk's "@@" header row
            winrt::Windows::UI::Xaml::Media::SolidColorBrush expandBand{ nullptr }; // an expand row's face
            winrt::Windows::UI::Xaml::Media::SolidColorBrush expandText{ nullptr }; // an expand row's words and arrow (#9ecbff)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush now{ nullptr }; // the yellow edge of lines read from the file now (#d29922)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush chipBorder{ nullptr }; // a Bash row's "$" chip frame (#3a3a3a)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush chipText{ nullptr }; // the "$" (#8a8a8a)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush reason{ nullptr }; // a Bash row's reason (#c8c8c8)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush count{ nullptr }; // a Bash row's "×N" (#9ecbff)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush outlineRule{ nullptr }; // the line between the outline and the page (#2c2c2c)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush outlineTurn{ nullptr }; // an outline turn entry's words (#cfcfcf)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush outlineFile{ nullptr }; // an outline file entry's name (#a8a8a8)
            winrt::Windows::UI::Xaml::Media::SolidColorBrush outlineLit{ nullptr }; // the lit turn entry's face (the accent at ~18%)
        };
        DiffPalette _diff;

        std::array<LevelView, ::Agentmaster::kTranscriptViewCount> _levels{}; // by view index (TranscriptViews.h: the five levels, then the three box tabs, then the Diff tab)
        TranscriptOverlaySource _source; // what is shown
        int _current = 2; // the current view (TurnsLevel::Default)
        // Whether long lines WRAP (true, the default) or keep their length and are cut off at the body's
        // right edge. GLOBAL: Show reads it from settings.json on every open
        // (AppSettings::transcriptOverlayWrapLines) and the ↵ toggle writes it, so every window opens with
        // the last choice; an overlay already open in another window keeps its own state until it is opened
        // again. Each level view follows it through LevelView::wrapLines (_SyncWrapMode).
        bool _wrapLines = true;
        // Whether every tab shows the WHOLE session chain (true, the default: "checked by default") or the current session
        // alone (TRANSCRIPT_OVERLAY.md §3p). GLOBAL like _wrapLines: Show reads it from settings.json on every open
        // (AppSettings::transcriptOverlayShowChain) and the chain toggle writes it. Each render takes it when it starts
        // (_StartLoad), so a view rendered under the other state is rendered again by the click that changed it
        // (_RerenderForChain).
        bool _showChain = true;
        // What the OPEN knows about its conversation's session chain - the chain toggle's look: Unknown until a Claude render
        // of the open lands (then the latest render's facts: a Refresh may find a chain where there was none - a fork's first
        // message gives it a transcript of its own, chained to its source), None for a conversation that continues no earlier
        // session and for every Codex session (dimmed: nothing to hide), Chained otherwise.
        enum class ChainKnowledge : uint8_t
        {
            Unknown, // no render has landed for this conversation yet: the button shows the remembered state
            None, // nothing to hide: the button is dimmed and does nothing
            Chained, // a fork or plan-restart chain (or a lone session whose plan parent is gone: its chain list hides)
        };
        ChainKnowledge _chainKnown = ChainKnowledge::Unknown;
        // The sessions of the chain while Chained (TurnsRenderFacts::chainSessions; 1 = a lone session whose plan parent is
        // gone): the button's tip says how many an unchecked button hides (chainSessions - 1).
        int _chainSessions = 0;
        // Whether the open overlay shows its FULL-SCREEN view (TRANSCRIPT_OVERLAY.md §3n): the card spans the whole host and
        // the page holds the window in full screen. Set on a fresh open from the remembered choice
        // (AppSettings::transcriptOverlayFullScreen), flipped by the ⛶ button and F11 (which also remember it), cleared by
        // Esc's step back (which does not) and by every close. _onFullScreenChanged is called on every change of it, so the
        // page's window state always follows it.
        bool _fullScreen = false;
        // Whether the Diff tab SHOWS its temporary files (TRANSCRIPT_OVERLAY.md §3l "Temp files": a session's scratchpad and
        // %TEMP% files, named "temp/..."): the outline's temp button. GLOBAL like _wrapLines - read on every open
        // (AppSettings::transcriptOverlayDiffShowTemp), written by the button - and followed by the Diff view through
        // LevelView::diffHideTemp (_ApplyDiffTempVisibility). Default true: every file shows.
        bool _diffShowTemp = true;
        // Whether the Diff tab's outline FOLLOWS the page (TRANSCRIPT_OVERLAY.md §3l "Scroll sync"): its sync button. On, every
        // change of the dominant turn glides that turn's entry to the outline's top third; off, the outline stays where the
        // reader leaves it (the entry is still lit). GLOBAL like _diffShowTemp (AppSettings::transcriptOverlayDiffSyncOutline,
        // read on every open, written by the button). Default true ("checked by default").
        bool _diffSyncOutline = true;
        // The Diff tab's outline column width (DIPs), as last dragged in any window (AppSettings::transcriptOverlayDiffOutlineWidth,
        // read on every open; the default kDiffOutlineDefaultWidth). Clamped to the body when applied (_ApplyDiffOutlineWidth).
        double _diffOutlineWidth = 240.0;
        bool _open = false; // shown
        bool _pumpQueued = false; // a build slice is already queued (one at a time)
        // Bumped by every Show-for-a-new-conversation, Refresh and Close: a background render or a
        // queued build slice carrying an older value belongs to a view that no longer exists.
        uint64_t _generation = 0;
        // The open's loaded transcript (TranscriptLoad, P5): made at the open's first render (_StartLoad), handed to every
        // view's render, dropped - off the UI thread - at a close, a Refresh and a new conversation (_DropTranscriptLoad).
        // ⚠ Never reset it directly on the UI thread: the last reference frees the whole parsed transcript where it drops.
        std::shared_ptr<TranscriptLoad> _load;
        std::function<void()> _onClosed; // the page's focus-restore (SetClosedHandler)
        std::function<void(bool)> _onFullScreenChanged; // the page's window full screen (SetFullScreenHandler): called on every change of _fullScreen
    };
}
