// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the transcript overlay (AgentTranscriptOverlay.h has the design: what it shows, how it
// renders, what closes it). This file is the whole implementation:
//   * _BuildUi            — the host layer (backdrop + card), header (with the ↵ line-wrap toggle), level
//                           tabs, the separator and the three box tabs + "Expand all", the box row, body
//                           (with the ↑ / ↓ jump buttons over its bottom-right corner);
//   * Show / Close        — open / retarget / close, the focus hand-offs; the remembered tab
//                           (_RememberedLevel on open, _RememberLevel on every tab pick — settings.json);
//   * _ToggleBox          — a box tab's box click: its ticks (_RememberBox — settings.json, per tab), the
//                           dependent boxes greyed (_SyncBoxesRow), the tab re-rendered (_ResetView) with
//                           the reader kept on the same turn (_TopTurnNumber → the pending turn jump);
//   * _JumpToEdge         — the ↑ / ↓ buttons (shown by _UpdateJumpButtons), the ↓ end-follow until the real
//                           end is built and measured (AgentVirtualItems), stopped by the reader's own scroll
//                           (_CancelFollowEnd);
//   * _ToggleWrapLines    — the line-wrap toggle: ApplyWrapMode per level view, every unbuilt item estimated
//                           again (_SyncWrapMode), the reader's place kept by XAML's scroll anchoring, the
//                           state remembered for every window (_RememberedWrapLines on open, _RememberWrapLines);
//   * _ToggleShowChain    — the chain toggle (TRANSCRIPT_OVERLAY.md §3p): the whole session chain or the current session
//                           alone (TurnsSelection::currentSessionOnly), every rendered view rendered again with each
//                           reader kept on their turn (_RerenderForChain), remembered for every window
//                           (_RememberedShowChain / _RememberShowChain), dimmed in place without a chain
//                           (_UpdateChainButton; the Diff outline's temp and sync buttons dim the same way);
//   * _LoadLevelAsync     — the pool-thread render (TranscriptTurns / the Codex readers + MarkdownBlocks, the
//                           tool areas to fold, MdFindToolAreas, the ITEMS, BuildTranscriptItems, and the Diff
//                           tab's card models, _PrepareDiffCards), every view of an open rendered from ONE
//                           loaded transcript (TRANSCRIPT_PERF.md P5: _TakeLoadedTranscript, released off the
//                           UI thread by _DropTranscriptLoad at a close, a Refresh and a new conversation);
//   * _Pump / _BuildItem  — the UI-thread build of a VIRTUALIZED view (TRANSCRIPT_PERF.md P1 + P3): each tick
//                           the view's AgentVirtualItems list builds what its viewport needs, nearest first,
//                           within a time and a work budget; _BuildItem draws one item - a block, a fold row
//                           (_BuildFoldRow; its blocks are items of their own, hidden while it is closed), an
//                           empty area's note, a Diff card / Bash row / heading, the closing note;
//   * _BuildBlockElement  — one MdBlock -> one element: text / code / rule, wrapped in its quote bars
//                           and list indents; a Session chain row's "session N" become hyperlinks
//                           (_AppendSessionLinks), each jumping to session N's heading (_JumpToSession ->
//                           _JumpToItem: by the estimates first, then corrected to the measured place);
//   * _BuildDiffCard      — the Diff tab (TRANSCRIPT_OVERLAY.md §3l): a ```diff block as a GitHub-style card
//                           (_BuildDiffCardBody, _MakeDiffLines: a grid row per line - a numbers cell and a
//                           WRAPPING code cell - over childless bands spanning rows; no horizontal scroll), the
//                           Bash rows as chips (_BuildDiffBashRow), the turn headings'
//                           counts (_BuildDiffHeading), the outline beside the page (_ScanDiffOutline on the
//                           pool thread, _BuildDiffOutline, _UpdateDiffOutlineHighlight, the jumps) and Expand
//                           from the file as it is now (_ExpandDiffCard -> _LoadDiffFileAsync ->
//                           _OnDiffFileLoaded -> _ApplyDiffExpansion / _SyncDiffExpandRows).
#include "pch.h"
#include "AgentTranscriptOverlay.h"

#include "AgentCatchLog.h" // AgentLogCaughtException — Rule #18 forensics for every contained failure
#include "AgentClipboard.h" // RobustCopyTextToClipboard — the retry-looped Win32 clipboard writer every Agentmaster copy uses
#include "AgentCopyActions.h" // kTranscriptCopyMenu — the levels (order, labels, descriptions) the tabs mirror
#include "AgentTipHelpers.h" // AgentSetTip / AgentCloseTipsIn — the islands-safe tooltip host
#include "AgentMaster/ClaudeSpawn.h" // ResolveClaudeDisplayTranscript / ForkSourceTranscriptNote / LogNav / ShortId / AppendStateLog
#include "AgentMaster/CodeHighlightThemes.h" // kCodeThemes / FindCodeTheme / kDefaultCodeThemeId - the code highlighting's themes (§3o)
#include "AgentMaster/Persistence.h" // Load/SaveAppSettings — the remembered level (AppSettings::transcriptOverlayLevel)
#include "AgentMaster/ProcessInspect.h" // ReadConversationText / ReadConversationFollowupText / the Codex rollout resolve
#include "AgentMaster/TranscriptLevelGuide.h" // kTranscriptLevelGuide / TranscriptLevelTip — the (i) panel and the tabs' cheat-sheet tooltips
#include "AgentMaster/TranscriptTurns.h" // LoadTranscriptForRender / RenderTranscriptTurnsLoaded / RenderTranscriptDiffLoaded (one parse per open) / TurnsOptionsForLevel / TurnsLevelName
#include "AgentMaster/TranscriptViews.h" // the box tabs: kTranscriptViewBoxes, TranscriptViewOptions / Name / Tip, the box rules

#include <winrt/Windows.UI.Xaml.Automation.h> // AutomationProperties (button names for screen readers)
#include <winrt/Windows.UI.Core.h> // CoreWindow / CoreCursor - the Diff outline splitter's resize cursor

#include <mmsystem.h> // PlaySoundW — the copy chime every Agentmaster copy plays
#pragma comment(lib, "winmm.lib")

#include <algorithm>
#include <chrono>
#include <cmath> // std::lround - the Diff cards' five diffstat squares (DiffBarSquares)
#include <cwctype> // iswspace / towlower
#include <limits> // std::numeric_limits - a table cell measured at an unbounded size (_BuildTable)

// Every XAML event handler below (clicks, key presses, pointer presses, focus changes) and every
// dispatcher item contains its own exceptions: one escaping a routed-event handler comes back as a
// stowed-exception fail-fast (0xC000027B) — the whole process, every window — for what is at worst
// a reading view that failed to update (the CLAUDE.md tag-popup gotcha).

using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Documents;
using namespace winrt::Windows::UI::Xaml::Input;
using namespace winrt::Windows::UI::Xaml::Media;
// Narrow using-DECLARATIONS for the color helpers: `using namespace winrt::Windows::UI;` would also pull
// the nested Text namespace into scope (the CLAUDE.md XAML name-clash gotcha).
using winrt::Windows::UI::Color;
using winrt::Windows::UI::ColorHelper;
using winrt::Windows::System::DispatcherQueue;
using winrt::Windows::System::DispatcherQueuePriority;
using winrt::Windows::System::VirtualKey;

namespace
{
    // Above every other child of the page's Root (the Sessions page host, the command palette, the
    // dialogs' row-2 placeholders): the overlay must cover whatever is on screen.
    constexpr int32_t kHostZIndex = 900;

    // The input caps (see MdParseOptions). A Max-level render of the largest session on this machine
    // (a 29.5 MB transcript) was 1.5 M characters / ~10 k blocks; the caps sit well above real sessions
    // and exist only so a pathological one degrades into "the view stops here" instead of a stall.
    constexpr size_t kMaxMarkdownChars = 8'000'000; // characters parsed (the rest is still copyable)
    constexpr size_t kMaxBlocks = 25'000; // blocks built into XAML
    constexpr size_t kMaxBlockChars = 150'000; // characters in one block (a huge written file)

    // The build's time slicing (P3, TRANSCRIPT_PERF.md): each low-priority dispatcher item builds the current view's items
    // until this budget is spent OR kSliceUnits of work were built (a diff card counts its lines, anything else 1), at least
    // one item per tick so a slow machine still progresses, then yields — input and rendering run between ticks. Every
    // item is measured inside its tick (AgentVirtualItems), so the budget pays for its text layout too, and the frame after
    // a tick reuses those measures instead of laying the tick's work out a second time.
    //
    // The views are virtualized (AgentVirtualItems.h): a tick builds only what the viewport needs, so a view of any size
    // holds a few screens of elements - and a UI Automation walk over the window meets a few screens of items, never the
    // 22,231-block flat list that froze every window for 10+ minutes on 2026-11-07 (UI_THREAD.md §16; the chunk panels
    // with their own automation peers that bounded it are not needed any more).
    constexpr auto kSliceBudget = std::chrono::milliseconds(12);
    constexpr size_t kSliceUnits = 400;

    // Typography (DIPs).
    constexpr double kBodyFontSize = 14.0;
    constexpr double kCodeFontSize = 12.5;
    constexpr double kStatusFontSize = 12.0;
    constexpr double kQuoteBarWidth = 3.0;
    constexpr double kQuotePadding = 10.0;

    // The text appended where a block was cut at kMaxBlockChars.
    constexpr const wchar_t* kCutNote = L"\n\x2026 (cut here - the header's Copy button copies the whole text)";

    // A Markdown TABLE (MdBlockKind::Table, _BuildTable): each cell's padding, the narrowest a column shrinks to when
    // the view is narrower than the table (a column whose own content is narrower keeps its natural width), and how
    // many rows are measured to size the columns - a table longer than that is sized by its first rows (a measure is
    // a text layout; a pathological table must not cost one per cell).
    constexpr double kTableCellPadX = 10.0;
    constexpr double kTableCellPadY = 4.0;
    constexpr double kTableMinColumnWidth = 96.0;
    constexpr size_t kTableMeasuredRows = 300;

    // A FOLD's summary row (a folded tool area): the chevron glyphs (Segoe Fluent Icons ChevronRight /
    // ChevronDown), the row text size, and where the row's text starts — the button's left padding (2)
    // + the chevron's width (12) + the gap after it (6). The "(no tool calls)" note starts at the same
    // x, so every turn's line under "● Claude" lines up whether it folds or not.
    constexpr const wchar_t* kFoldClosedGlyph = L"\xE76C";
    constexpr const wchar_t* kFoldOpenGlyph = L"\xE70D";
    constexpr double kFoldFontSize = 13.0;
    constexpr double kFoldChevronWidth = 12.0;
    constexpr double kFoldChevronGap = 6.0;
    constexpr double kFoldRowPaddingLeft = 2.0;
    constexpr double kFoldRowPaddingTop = 2.0;
    constexpr double kFoldTextIndent = kFoldRowPaddingLeft + kFoldChevronWidth + kFoldChevronGap;

    // The header's LINE-WRAP toggle. The glyph is Segoe Fluent Icons' ReturnKey (↵) — the same symbol the
    // summary panel's wrap toggle shows, but from the header's own icon font, whose 1-em line box keeps the
    // toggle exactly as tall as Copy / Refresh / Close (Segoe UI Symbol's ↵ would be ~4.6 px taller at
    // 14 px and grow the header row). The tooltips state the mode, what a click does, and that the choice
    // follows the user into every window.
    constexpr const wchar_t* kWrapGlyph = L"\xE751";
    constexpr const wchar_t* kWrapOnTip = L"Wrap long lines: ON. A line wider than the view continues on the next line.\n"
                                          L"Click to turn it off: long lines then stop at the right edge, and the rest of each line is hidden.\n"
                                          L"Your choice applies to the transcript in every window.";
    constexpr const wchar_t* kWrapOffTip = L"Wrap long lines: OFF. A line wider than the view stops at the right edge, and the rest of it is hidden "
                                           L"(the Copy button still copies every character).\n"
                                           L"Click to turn it on: long lines then continue on the next line.\n"
                                           L"Your choice applies to the transcript in every window.";
    // The header's CHAIN toggle (TRANSCRIPT_OVERLAY.md §3p; the user's "a chain icon on top right that checked by default"),
    // left of ↵ (the user's pick "Left of ↵ Wrap"): Segoe Fluent Icons' Link glyph - a chain link - in the header's own icon
    // font, so it is exactly as tall as ↵ and the icon buttons.
    constexpr const wchar_t* kChainGlyph = L"\xE71B";

    // "1 earlier session" / "3 earlier sessions": how many sessions an unchecked chain button hides (the tip and the status).
    // Parameters: count - the sessions hidden (> 0). Throws std::bad_alloc only.
    std::wstring EarlierSessionsWords(int count)
    {
        return std::to_wstring(count) + (count == 1 ? L" earlier session" : L" earlier sessions");
    }

    // The chain toggle's tip: what the transcript shows now, what a click does, and that the choice is every window's - or, while
    // the button is DIMMED, why there is nothing to hide (the user's pick "Dimmed ... its tip says this session continues no
    // earlier one"), and what the remembered choice is for the transcripts that do have a chain.
    // Parameters: show - the chain shows (checked); hidden - the sessions an unchecked button hides (0 = unknown or none);
    //             dimmed - nothing to hide; codex - a Codex session (it has no chain at all). Throws std::bad_alloc only.
    std::wstring ChainButtonTip(bool show, int hidden, bool dimmed, bool codex)
    {
        if (dimmed)
        {
            if (codex)
            {
                return L"Session chain: a Codex session has no session chain - nothing to hide.";
            }
            return std::wstring{ L"Session chain: this session continues no earlier session (it was not forked or restarted from "
                                 L"another one) - nothing to hide.\nOn a fork or a plan restart this button shows the whole chain or "
                                 L"this session alone - " } +
                   (show ? L"checked now: the whole chain." : L"unchecked now: this session alone.") + L" Remembered for every window.";
        }
        if (show)
        {
            return std::wstring{ L"Session chain: ON. Every session this one continues shows - the sessions it was forked or restarted "
                                 L"from, each under its own heading, the turns numbered as one conversation.\nClick to show this "
                                 L"session alone" } +
                   (hidden > 0 ? L" (the " + EarlierSessionsWords(hidden) + L" before it hidden)" : std::wstring{}) +
                   L", its turns keeping their numbers. Your choice applies to the transcript in every window.";
        }
        return std::wstring{ L"Session chain: OFF. Only this session shows, under its own heading, its turns numbered as in the whole "
                             L"conversation" } +
               (hidden > 0 ? L"; the " + EarlierSessionsWords(hidden) + L" before it " + (hidden == 1 ? L"is" : L"are") + L" hidden" : std::wstring{}) +
               L".\nClick to show the whole chain again. Your choice applies to the transcript in every window.";
    }
    // The header's FULL-SCREEN toggle (TRANSCRIPT_OVERLAY.md §3n), right before ✕ like a window's maximize button: Segoe
    // Fluent Icons' FullScreen while the card shows, BackToWindow while full screen — the pair Windows' own media views
    // use. The tips name F11 (Windows Terminal's full-screen key, which the page routes here while the transcript is open)
    // and, like ↵ Wrap's, say that the choice follows the user into every window.
    constexpr const wchar_t* kFullScreenGlyph = L"\xE740";
    constexpr const wchar_t* kLeaveFullScreenGlyph = L"\xE73F";
    constexpr const wchar_t* kFullScreenTip = L"Full screen (F11): the transcript covers the whole monitor this window is on, like Windows Terminal's "
                                              L"own full screen.\nLeaving it (this button, F11 or Esc) or closing the transcript puts the window back as it was.\n"
                                              L"Your choice applies to the next transcript you open, in every window.";
    constexpr const wchar_t* kLeaveFullScreenTip = L"Leave full screen (F11): back to the card, and the window back as it was.\n"
                                                   L"Esc leaves full screen too, without changing your choice for the next transcript.";
    // ✕'s tip in each view: Esc closes the card, but in full screen it steps back to the card first (the user's pick).
    constexpr const wchar_t* kCloseTip = L"Close (Esc, or click outside the transcript)";
    constexpr const wchar_t* kCloseFullScreenTip = L"Close (F4). In full screen Esc first goes back to the card; the next Esc closes.";
    // An ON toggle's face: the accent as a translucent tint (~28%) with a stronger hairline (~70%) — on the
    // dark card that reads as "pressed / on" without a solid accent block next to the plain icon buttons.
    constexpr uint8_t kToggleOnFillAlpha = 0x47;
    constexpr uint8_t kToggleOnBorderAlpha = 0xB3;

    // The LEVEL GUIDE (the (i) right after the level tabs; TRANSCRIPT_OVERLAY.md 3f). The glyph is Segoe
    // Fluent Icons' Info, a circled i. The panel is wider than a Flyout's default 456 DIPs (its table holds a
    // text column and five level columns) and as tall as the guide needs before it scrolls; the Flyout's own
    // placement keeps it inside the window either way. Each level column fits its head ("Compact") and the
    // "key 4" line under it.
    constexpr const wchar_t* kGuideGlyph = L"\xE946";
    constexpr const wchar_t* kGuideTip = L"What each level shows - click to compare every level, and to see what no level shows";
    constexpr double kGuideMaxWidth = 780.0;
    constexpr double kGuideMaxHeight = 640.0;
    constexpr double kGuideLevelColumnWidth = 68.0;
    constexpr double kGuideTextFontSize = 13.0;
    constexpr double kGuideSmallFontSize = 11.5;
    // The current level's column is a light accent tint behind its cells (~15%), and every other row a faint
    // white wash (~5%) - both translucent, so where they cross both still show.
    constexpr uint8_t kGuideCurrentColumnAlpha = 0x26;
    constexpr uint8_t kGuideStripeAlpha = 0x0D;

    // A Session chain link scrolls its session's heading to the top of the view, this many DIPs below the
    // edge — a hair of air, so the heading never reads as cut off. A box click's keep-the-turn jump uses it too.
    constexpr double kSessionJumpGap = 8.0;

    // The SEPARATOR between the five level tabs and the three box tabs (TRANSCRIPT_OVERLAY.md §3j): a hairline as tall as a
    // tab's label, level with it (a tab is 5 DIPs of padding over its 13 DIP label), with air on both sides.
    constexpr double kTabSeparatorHeight = 16.0;
    constexpr double kTabSeparatorTop = 6.0;
    constexpr double kTabSeparatorGap = 6.0;

    // The BOX ROW: its text sizes (a box's words, a level group's caption) and the gaps of its wrapping panel - between two
    // items of a line, and between two lines.
    constexpr double kBoxFontSize = 12.5;
    constexpr double kBoxGroupFontSize = 11.0;
    constexpr float kBoxGapX = 12.0f;
    constexpr float kBoxGapY = 2.0f;
    // A group caption's extra air on its left, so "Default", "Full" and "Max" read as the start of a new group.
    constexpr double kBoxGroupGapLeft = 10.0;
    // What the row says before its boxes.
    constexpr const wchar_t* kBoxRowLead = L"Also show:";

    // The JUMP buttons (↑ to the top, ↓ to the bottom), stacked at the body's bottom-right corner: small round faces (the
    // user's "40% smaller" than the first 34 DIP design), a gap between them, and the corner margins - right of the body's
    // text column but left of the vertical scroll bar's widest (hovered) state, so neither covers the other. The glyphs are
    // Segoe Fluent Icons' Up and Down arrows.
    constexpr double kJumpButtonSize = 20.0;
    constexpr double kJumpGlyphSize = 10.0;
    constexpr double kJumpButtonGap = 4.0;
    constexpr double kJumpMarginRight = 16.0;
    constexpr double kJumpMarginBottom = 10.0;
    constexpr const wchar_t* kJumpTopGlyph = L"\xE74A";
    constexpr const wchar_t* kJumpEndGlyph = L"\xE74B";
    constexpr const wchar_t* kJumpTopTip = L"Jump to the top (Home)";
    constexpr const wchar_t* kJumpEndTip = L"Jump to the bottom (End) - while the view is still being laid out, it follows the end until the last line is there";
    // How far from an edge still counts as AT that edge (DIPs): a fractional offset left by a layout rounding never shows a
    // button that would scroll a pixel.
    constexpr double kJumpEdgeSlack = 1.0;

    // The DIFF tab (TRANSCRIPT_OVERLAY.md 3l): the outline column's width and the most entries it lists (a pathological
    // session must not cost thousands of buttons at once); a card's line limit before it starts closed (its body is then
    // built on its first open - GitHub's "large diffs are not rendered by default"; a line costs two text blocks and a
    // grid row, so the limit keeps one card's build near a build slice); the biggest file Expand reads; the advance of one
    // character of the 12 DIP monospace font (Cascadia Mono's 0.586 em is 7.03 DIPs, Consolas' 6.6: rounded up, so the
    // numbers cell never cuts its mark) and the numbers cell's padding; the pitch of every visual line (wrapped code
    // included); the code's text size. (The Expand step, the gap opened whole and the longest line drawn are
    // TranscriptDiff.h's: kDiffExpandStep, ....)
    // (The outline's DEFAULT width: the reader drags it wider or narrower - the scroll sync's splitter - within
    // TranscriptDiff.h's limits, ClampDiffOutlineWidth; one constant for both.)
    constexpr double kDiffOutlineWidth = ::Agentmaster::kDiffOutlineDefaultWidth;
    constexpr size_t kDiffOutlineMaxEntries = 3000;
    constexpr size_t kDiffCardOpenRows = 300;
    constexpr uint64_t kDiffFileMaxBytes = 32ull * 1024 * 1024;
    constexpr double kDiffCharWidth = 7.3;
    constexpr double kDiffNumbersPadLeft = 6.0;
    constexpr double kDiffNumbersPadRight = 6.0;
    constexpr double kDiffLineHeight = 19.0;
    constexpr double kDiffFontSize = 12.0;
    // Segoe Fluent Icons for the expand rows: Up, Down, and the double arrow between two hunks.
    constexpr const wchar_t* kDiffExpandUpGlyph = L"\xE74A";
    constexpr const wchar_t* kDiffExpandDownGlyph = L"\xE74B";
    constexpr const wchar_t* kDiffExpandBothGlyph = L"\xE8CB";
    // What an expand row says before a click (its tooltip) and the card's legend once it showed lines from the file.
    constexpr const wchar_t* kDiffExpandTip = L"Show more of the file around this change. The lines are read from the file as it is NOW - a later turn, "
                                              L"or you, may have changed them since this turn. They carry a yellow edge.";
    constexpr const wchar_t* kDiffNowNote = L"Lines with a yellow edge are read from the file as it is now - a later turn may have changed them since this turn.";

    // The Diff tab's card arithmetic lives in AgentMaster/TranscriptDiff.h (pure, so the m5 harness tests it); this unit
    // calls it unqualified like its own helpers.
    using ::Agentmaster::DiffBarSquares;
    using ::Agentmaster::DiffDisplayLine;
    using ::Agentmaster::DiffExpandLabel;
    using ::Agentmaster::DiffExpandTake;
    using ::Agentmaster::DiffLinesAboveHunk;
    using ::Agentmaster::DiffNewFirst;
    using ::Agentmaster::DiffNumberDigits;
    using ::Agentmaster::DiffNumbersText;
    using ::Agentmaster::DiffOldFirst;
    using ::Agentmaster::DiffOutlineTitle;
    using ::Agentmaster::DiffRemainingAbove;
    using ::Agentmaster::DiffRemainingBelow;
    using ::Agentmaster::DiffSideCount;
    using ::Agentmaster::kDiffExpandStep;
    using ::Agentmaster::SplitDiffInfo;
    using ::Agentmaster::TakeDiffRepeatCount;
    // Temporary files (TRANSCRIPT_OVERLAY.md 3l "Temp files"): the "temp/" mark the document gives them, the outline's
    // short form of a name, and the changed-back note's file.
    using ::Agentmaster::DiffNoNetChangeNotePath;
    using ::Agentmaster::DiffOutlineFileName;
    using ::Agentmaster::IsDiffTempPath;
    using ::Agentmaster::kDiffTempPrefix;
    // The temp button's tips: what "temp" means, what a click does, and that the choice is every window's.
    constexpr const wchar_t* kDiffTempShownTip = L"Temp files are shown: files in a session's scratchpad or in %TEMP%, named temp/\x2026";
    constexpr const wchar_t* kDiffTempHiddenTip = L"Temp files are hidden: files in a session's scratchpad or in %TEMP%, named temp/\x2026";
    constexpr const wchar_t* kDiffTempClickHideTip = L"Click to hide them - their cards, notes and outline entries. Remembered for every window.";
    constexpr const wchar_t* kDiffTempClickShowTip = L"Click to show them again. Remembered for every window.";
    // The scroll sync (TRANSCRIPT_OVERLAY.md 3l "Scroll sync"): which turn dominates the screen, where the outline glides to,
    // how wide the outline may be dragged.
    using ::Agentmaster::ClampDiffOutlineWidth;
    using ::Agentmaster::DiffDominantTurn;
    using ::Agentmaster::DiffOutlineTopThirdOffset;
    using ::Agentmaster::DiffSpanShare;
    using ::Agentmaster::DiffTurnOnScreen;
    // The sync button's glyph (Segoe Fluent "Sync": two arrows chasing each other) and its tips; the splitter's tip.
    constexpr const wchar_t* kDiffSyncGlyph = L"\xE895";
    constexpr const wchar_t* kDiffSyncOnTip = L"The outline follows the page: the turn that fills most of the screen is lit, and its entry glides to the top third of this list.\n"
                                              L"Click to keep the list where you leave it (the turn stays lit). Remembered for every window.";
    constexpr const wchar_t* kDiffSyncOffTip = L"The outline stays where you leave it; the turn that fills most of the screen is still lit.\n"
                                               L"Click to make the list follow the page again. Remembered for every window.";
    constexpr const wchar_t* kDiffSplitterTip = L"Drag to make the outline wider or narrower. Double-click: back to its default width. Remembered for every window.";

    // CODE HIGHLIGHTING (TRANSCRIPT_OVERLAY.md §3o): the header's palette button (Segoe Fluent "Color") and the shape of a job's
    // key - its kind in the top 4 bits, then a hunk index (20 bits) and an item (or a file's index) in the low 32. Every
    // answer names its job by this key, so a chunk can be applied however it is split.
    constexpr const wchar_t* kCodeThemeGlyph = L"\xE790";
    // The palette button's tip: the theme in use and what a click does (set at the build and at every theme change, so the
    // two never word it differently). Parameters: theme - the theme in use. Throws std::bad_alloc only.
    std::wstring CodeThemeTip(const ::Agentmaster::CodeTheme& theme)
    {
        return L"Code colors: " + std::wstring{ theme.name } + L".\nClick to pick another theme - remembered for every window.";
    }
    constexpr uint64_t kCodeKeyBlock = 1; // a code block: the item
    constexpr uint64_t kCodeKeyCardNew = 2; // a Diff card hunk's new side: the card's item, the hunk
    constexpr uint64_t kCodeKeyCardOld = 3; // a Diff card hunk's old side
    constexpr uint64_t kCodeKeyFile = 4; // a file read for Expand: its index in _diffFileCodePaths

    // A job's key from its parts (see above). Never throws.
    constexpr uint64_t CodeKey(uint64_t kind, uint64_t item, uint64_t hunk) noexcept
    {
        return (kind << 60) | ((hunk & 0xFFFFFull) << 32) | (item & 0xFFFFFFFFull);
    }
    // A key's kind, item and hunk (CodeKey's inverse). Never throws.
    constexpr uint64_t CodeKeyKind(uint64_t key) noexcept
    {
        return key >> 60;
    }
    constexpr size_t CodeKeyItem(uint64_t key) noexcept
    {
        return static_cast<size_t>(key & 0xFFFFFFFFull);
    }
    constexpr size_t CodeKeyHunk(uint64_t key) noexcept
    {
        return static_cast<size_t>((key >> 32) & 0xFFFFFull);
    }
    // The code-highlighting helpers the overlay calls unqualified like its own (AgentMaster/CodeHighlight.h, pure).
    using ::Agentmaster::CodeFenceLanguage;
    using ::Agentmaster::CodeGuessable;
    using ::Agentmaster::CodeLanguageForPath;
    using ::Agentmaster::DiffHunkSideText;
    using ::Agentmaster::SplitCodeRunsByLine;

    // Show the left-right resize cursor (`resize`) or the arrow, through the thread's CoreWindow - the way the Agent
    // Manager page's splitters do it (a UWP XAML element has no cursor property of its own). Never throws: a cursor that
    // cannot be set is only a missing hint.
    void SetDiffSplitterCursor(bool resize) noexcept
    {
        try
        {
            if (const auto window = winrt::Windows::UI::Core::CoreWindow::GetForCurrentThread())
            {
                window.PointerCursor(winrt::Windows::UI::Core::CoreCursor{ resize ? winrt::Windows::UI::Core::CoreCursorType::SizeWestEast :
                                                                                    winrt::Windows::UI::Core::CoreCursorType::Arrow,
                                                                           0 });
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the cursor stays as it was; the drag still works.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff splitter cursor");
        }
    }
    // The block helpers the overlay shares with its item model (AgentMaster/TranscriptItems.h: a label's speaker glyph, a
    // turn heading's number, the Diff tab's Bash rows, the heading sizes, a list marker's column).
    using ::Agentmaster::IsTranscriptDiffBashRow;
    using ::Agentmaster::TranscriptHeadingFontSize;
    using ::Agentmaster::TranscriptLabelGlyph;
    using ::Agentmaster::TranscriptMarkerColumnWidth;
    using ::Agentmaster::TranscriptTurnHeadingNumber;

    // The text of a block's runs, joined (a heading's or a paragraph's words). Throws std::bad_alloc only.
    std::wstring BlockText(const ::Agentmaster::MdBlock& block)
    {
        std::wstring text;
        for (const auto& run : block.runs)
        {
            text += run.text;
        }
        return text;
    }

    // Whether `block` is the Diff document's "### Work before the first prompt" heading (TranscriptTurns' DiffTurn heads the
    // work a transcript opens with that way): top-level, level 3, no turn number, those words first. The item model keeps
    // it a plain Block (it has no number to jump by), but its counts are a turn heading's - so the overlay draws it as one
    // (_BuildDiffHeading: the counts GitHub's way, the temporary share taken off while hidden) and scans its share.
    // Parameters: block - the block.
    // Returns true for that heading. Throws std::bad_alloc only (the words are joined to read them).
    bool IsDiffWorkBeforeHeading(const ::Agentmaster::MdBlock& block)
    {
        return block.kind == ::Agentmaster::MdBlockKind::Heading && block.headingLevel == 3 && block.containers.empty() &&
               TranscriptTurnHeadingNumber(block) == 0 && BlockText(block).rfind(L"Work before the first prompt", 0) == 0;
    }

    // A file's current lines, for the Diff tab's Expand: read whole (at most kDiffFileMaxBytes), UTF-8 with a BOM dropped
    // (bytes that are not UTF-8 are read as the ANSI code page), split at "\n" with each line's trailing CR dropped; a final
    // line break makes no empty last line. Shared reads: an editor holding the file open does not block it.
    // Parameters: path - the file (either separator).
    // Returns the lines, or null when the file cannot be opened or read, or is bigger than the cap. Throws std::bad_alloc only.
    std::shared_ptr<const std::vector<std::wstring>> ReadDiffFileLines(const std::wstring& path)
    {
        wil::unique_hfile file{ ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) };
        if (!file)
        {
            return nullptr;
        }
        LARGE_INTEGER size{};
        if (!::GetFileSizeEx(file.get(), &size) || size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) > kDiffFileMaxBytes)
        {
            return nullptr;
        }
        std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
        size_t done = 0;
        while (done < bytes.size())
        {
            DWORD got = 0;
            const DWORD want = static_cast<DWORD>(std::min<size_t>(bytes.size() - done, 1u << 24));
            if (!::ReadFile(file.get(), bytes.data() + done, want, &got, nullptr) || got == 0)
            {
                break; // a file that shrank while read: what was read is the file
            }
            done += got;
        }
        bytes.resize(done);
        std::string_view view{ bytes };
        if (view.size() >= 3 && static_cast<unsigned char>(view[0]) == 0xEF && static_cast<unsigned char>(view[1]) == 0xBB && static_cast<unsigned char>(view[2]) == 0xBF)
        {
            view.remove_prefix(3);
        }
        std::wstring text;
        if (!view.empty())
        {
            const int length = static_cast<int>(std::min<size_t>(view.size(), INT_MAX));
            UINT codePage = CP_UTF8;
            int wide = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, view.data(), length, nullptr, 0);
            if (wide <= 0)
            {
                codePage = CP_ACP; // not UTF-8: the machine's ANSI code page reads every byte
                wide = ::MultiByteToWideChar(CP_ACP, 0, view.data(), length, nullptr, 0);
            }
            if (wide > 0)
            {
                text.resize(static_cast<size_t>(wide));
                ::MultiByteToWideChar(codePage, 0, view.data(), length, text.data(), wide);
            }
        }
        auto lines = std::make_shared<std::vector<std::wstring>>();
        size_t start = 0;
        while (start < text.size())
        {
            size_t end = text.find(L'\n', start);
            if (end == std::wstring::npos)
            {
                end = text.size();
            }
            size_t stop = end;
            if (stop > start && text[stop - 1] == L'\r')
            {
                --stop;
            }
            lines->emplace_back(text, start, stop - start);
            start = end + 1;
        }
        return lines;
    }

    // A diff card's numbers column width: room for its numbers cell (DiffNumbersText - two numbers of `digits` digits, the
    // blanks between them and the mark: 2 * digits + 4 characters) in the 12 DIP monospace font, plus the cell's padding.
    // The expand rows' arrow and the hunk header rows' words line up with it.
    // Parameters: digits - the card's numberDigits (DiffNumberDigits).
    // Returns the width in DIPs. Never throws.
    double DiffNumbersColumnWidth(int digits) noexcept
    {
        return kDiffCharWidth * static_cast<double>(2 * std::max(digits, 1) + 4) + kDiffNumbersPadLeft + kDiffNumbersPadRight;
    }

    // The lines Expand reveals around a hunk, as diff rows "from the file now": file lines [first, last) (clamped to the
    // file), numbered from the hunk's own numbers - above the hunk counting back from its new / old first line, below it
    // counting on from its end. One click's step and a rebuilt card's whole reveal (_ReapplyDiffReveals) both come from here.
    // Parameters: hunk - the hunk; lines - the file as it is now; at - where the hunk's new side starts in it
    //             (LocateHunkNewSide); first, last - the file lines; oldSide - the change had an old side (a file it CREATED
    //             gets no old numbers); above - the lines lie above the hunk (else below it).
    // Returns the rows (unchanged context, ' '). Throws std::bad_alloc only.
    std::vector<::Agentmaster::DiffRow> DiffRevealRows(const ::Agentmaster::DiffHunk& hunk, const std::vector<std::wstring>& lines, int at, int first, int last, bool oldSide, bool above)
    {
        std::vector<::Agentmaster::DiffRow> rows;
        const int end = at + DiffSideCount(hunk, L'+'); // the file line right after the hunk
        for (int j = (std::max)(first, 0); j < last && j < static_cast<int>(lines.size()); ++j)
        {
            ::Agentmaster::DiffRow line;
            line.kind = L' ';
            line.text = lines[static_cast<size_t>(j)];
            if (above)
            {
                line.newNo = DiffNewFirst(hunk) - (at - j);
                line.oldNo = oldSide ? DiffOldFirst(hunk) - (at - j) : 0;
            }
            else
            {
                line.newNo = DiffNewFirst(hunk) + DiffSideCount(hunk, L'+') + (j - end);
                line.oldNo = oldSide ? DiffOldFirst(hunk) + DiffSideCount(hunk, L'-') + (j - end) : 0;
            }
            rows.push_back(std::move(line));
        }
        return rows;
    }

    // Point a level's scroll view at a line-wrap mode — the whole mechanism of the ↵ toggle, one property:
    //   wrap ON  -> HorizontalScrollBarVisibility DISABLED: the content is measured at the viewport's width,
    //               so every text block (TextWrapping::Wrap) wraps to it — the view as it always was;
    //   wrap OFF -> HIDDEN: the content is measured at INFINITE width, so no text block wraps (only real line
    //               breaks break), no bar shows, and the scroll presenter clips whatever runs past the right
    //               edge.
    // HorizontalScrollMode stays Disabled (set once in _EnsureLevelView), so touch and the mouse wheel can't
    // pan the clipped part into view: OFF means hidden, not a sideways scroll away. Stretched elements (code
    // panels, quote bars, rules) take the content's width, so with wrap OFF their right edges are cut off
    // too, exactly like the text.
    // Parameters: scroll — the level's scroll view; wrap — true for the wrapping view.
    // Throws winrt::hresult_error on a XAML failure (callers contain it).
    void ApplyWrapMode(const ScrollViewer& scroll, bool wrap)
    {
        scroll.HorizontalScrollBarVisibility(wrap ? ScrollBarVisibility::Disabled : ScrollBarVisibility::Hidden);
    }

    // The view keeps one LevelView per VIEW in a fixed array: the five TranscriptTurns levels by their TurnsLevel value, then
    // the three box tabs, then the Diff tab (TranscriptViews.h); settings.json stores the remembered tab by NAME
    // (TranscriptViewName). Both assume these counts - a new level or tab must update TranscriptViews.h's table and names first.
    static_assert(::Agentmaster::kTurnsLevelCount == 5, "AgentTranscriptOverlay::_levels starts with the 5 levels; update it with the TurnsLevel set");
    static_assert(::Agentmaster::kTranscriptViewCount == 9, "AgentTranscriptOverlay::_levels holds 9 views (5 levels + 3 box tabs + Diff); update it with TranscriptView");

    // The BOX ROW's layout: a code-only Panel that lays its children out left to right and WRAPS onto a new line when the next
    // one does not fit - UWP XAML has no WrapPanel, and a horizontal StackPanel would cut the last boxes off on a narrow
    // window (twelve boxes and four group captions need ~1,300 DIPs on one line). Every child keeps its desired size; a child
    // wider than the whole line gets a line of its own at the line's width. Each line's children are centered vertically,
    // so a caption sits level with the boxes beside it. Its own copy of the side panel's chips-row panel
    // (TerminalPage.AgentSidePanel.cpp AgentSidePanelWrapPanel, local to that unit) with this row's gaps.
    // Code-only (no IDL, never named in markup — the AgentTranscriptChunkPanel idiom): winrt::make returns it as a Panel.
    struct AgentTranscriptBoxWrapPanel : PanelT<AgentTranscriptBoxWrapPanel>
    {
        // Measure every child against the line's width and stack the lines.
        //   available - the room the row gives (its width bounds a line; the height is unbounded in practice).
        //   returns   - the widest line and the lines' total height.
        //   throws    - nothing of its own; a child's Measure that throws fails XAML's layout pass (plain check boxes and
        //               text blocks: never seen).
        winrt::Windows::Foundation::Size MeasureOverride(const winrt::Windows::Foundation::Size& available)
        {
            const float lineWidth = available.Width;
            const winrt::Windows::Foundation::Size childAvailable{ lineWidth, std::numeric_limits<float>::infinity() };
            float x = 0.0f;
            float y = 0.0f;
            float lineHeight = 0.0f;
            float widest = 0.0f;
            for (const auto& child : Children())
            {
                child.Measure(childAvailable);
                const auto desired = child.DesiredSize();
                const float w = std::min(desired.Width, lineWidth);
                if (x > 0.0f && x + w > lineWidth)
                {
                    // The next line. Never before the line's first child: a child wider than the line still gets placed.
                    y += lineHeight + kBoxGapY;
                    x = 0.0f;
                    lineHeight = 0.0f;
                }
                x += w;
                widest = std::max(widest, x);
                x += kBoxGapX;
                lineHeight = std::max(lineHeight, desired.Height);
            }
            return winrt::Windows::Foundation::Size{ widest, y + lineHeight };
        }

        // Arrange every child where MeasureOverride's walk put it, against the final width.
        //   finalSize - the room the row arranged the panel in.
        //   returns   - finalSize (the panel takes what it was given).
        //   throws    - nothing of its own (see MeasureOverride).
        winrt::Windows::Foundation::Size ArrangeOverride(const winrt::Windows::Foundation::Size& finalSize)
        {
            const float lineWidth = finalSize.Width;
            // Two passes over each line: one to learn the line's height (its children are centered in it), one to place.
            // A line is the run of children MeasureOverride's rule puts together.
            std::vector<UIElement> line;
            float x = 0.0f;
            float y = 0.0f;
            float lineHeight = 0.0f;
            const auto place = [&]() {
                float cx = 0.0f;
                for (const auto& child : line)
                {
                    const auto desired = child.DesiredSize();
                    const float w = std::min(desired.Width, lineWidth);
                    const float top = y + (lineHeight - desired.Height) / 2.0f;
                    child.Arrange(winrt::Windows::Foundation::Rect{ cx, top, w, desired.Height });
                    cx += w + kBoxGapX;
                }
            };
            for (const auto& child : Children())
            {
                const auto desired = child.DesiredSize();
                const float w = std::min(desired.Width, lineWidth);
                if (x > 0.0f && x + w > lineWidth)
                {
                    place();
                    y += lineHeight + kBoxGapY;
                    line.clear();
                    x = 0.0f;
                    lineHeight = 0.0f;
                }
                line.push_back(child);
                x += w + kBoxGapX;
                lineHeight = std::max(lineHeight, desired.Height);
            }
            place();
            return finalSize;
        }
    };

    // The settings list that remembers box tab `view`'s ticks (TRANSCRIPT_OVERLAY.md §3j): one AppSettings field per tab.
    // Parameters: settings — the settings to read or change; view — a view index.
    // Returns the tab's list inside `settings`, or nullptr for a view that is no box tab. Never throws.
    std::vector<std::wstring>* RememberedBoxesField(::Agentmaster::AppSettings& settings, int view) noexcept
    {
        switch (static_cast<::Agentmaster::TranscriptView>(view))
        {
        case ::Agentmaster::TranscriptView::Custom:
            return &settings.transcriptOverlayCustomBoxes;
        case ::Agentmaster::TranscriptView::UserOnly:
            return &settings.transcriptOverlayUserOnlyBoxes;
        case ::Agentmaster::TranscriptView::AssistantOnly:
            return &settings.transcriptOverlayAssistantOnlyBoxes;
        default:
            return nullptr;
        }
    }

    // The note an EMPTY tool area becomes: its single item's text without the surrounding blanks and
    // parentheses — "(no tool calls)" -> "no tool calls". Falls back to "no tool calls" for an item with
    // no text. Throws std::bad_alloc only.
    std::wstring EmptyAreaNoteText(const ::Agentmaster::MdBlock& block)
    {
        std::wstring text;
        for (const auto& run : block.runs)
        {
            text += run.text;
        }
        const auto first = text.find_first_not_of(L" \t\r\n(");
        const auto last = text.find_last_not_of(L" \t\r\n)");
        if (first == std::wstring::npos || last == std::wstring::npos || last < first)
        {
            return L"no tool calls";
        }
        return text.substr(first, last - first + 1);
    }

    // One solid brush from ARGB bytes. The overlay makes each color ONCE (in _BuildUi) and shares the
    // brush across every element — a brush per element would multiply objects by the block count.
    SolidColorBrush MakeBrush(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
    {
        return SolidColorBrush{ ColorHelper::FromArgb(a, r, g, b) };
    }

    // Only plain web links become clickable Hyperlinks. A transcript quotes whatever its messages held;
    // a file:, ms-settings: or custom-protocol link launching on one stray click is not a reading
    // view's business, so those render as link-colored text (still visible, still copyable).
    bool IsWebUrl(const std::wstring& url) noexcept
    {
        const auto startsWith = [&url](std::wstring_view prefix) {
            if (url.size() < prefix.size())
            {
                return false;
            }
            for (size_t i = 0; i < prefix.size(); ++i)
            {
                if (towlower(url[i]) != prefix[i])
                {
                    return false;
                }
            }
            return true;
        };
        return startsWith(L"https://") || startsWith(L"http://");
    }

    // 12345 -> "12,345" for the status line.
    std::wstring WithThousands(size_t value)
    {
        std::wstring digits = std::to_wstring(value);
        for (ptrdiff_t at = static_cast<ptrdiff_t>(digits.size()) - 3; at > 0; at -= 3)
        {
            digits.insert(static_cast<size_t>(at), 1, L',');
        }
        return digits;
    }

    // A duration for the status line: "640 ms" under a second, "2.4 s" above.
    std::wstring FormatDurationMs(int64_t ms)
    {
        if (ms < 1000)
        {
            return std::to_wstring(std::max<int64_t>(ms, 0)) + L" ms";
        }
        const int64_t tenths = (ms + 50) / 100;
        return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10) + L" s";
    }

    // Every run of the block is italic (or blank): transcript_turns' notes and stats lines
    // ("_4 tool calls · 1m 30s · …_"). They render dimmed — secondary information, still readable.
    bool AllItalic(const ::Agentmaster::MdBlock& block) noexcept
    {
        bool sawItalic = false;
        for (const auto& run : block.runs)
        {
            bool blank = true;
            for (const wchar_t ch : run.text)
            {
                if (!iswspace(ch))
                {
                    blank = false;
                    break;
                }
            }
            if (blank)
            {
                continue;
            }
            if ((run.style & ::Agentmaster::kMdItalic) == 0)
            {
                return false;
            }
            sawItalic = true;
        }
        return sawItalic;
    }

    // Add to an element's margin (keeping what is already there): the block builder layers a list
    // indent and a top gap onto the same element in separate steps.
    void AddMargin(const FrameworkElement& element, double left, double top)
    {
        auto margin = element.Margin();
        margin.Left += left;
        margin.Top += top;
        element.Margin(margin);
    }

    // The size and last write time of the file at `path` now - one attribute read, no open of the file - which the open's
    // loaded transcript (P5) is compared with to tell whether the transcript changed since it was loaded. Accurate for a file
    // another process is appending to (the attribute query asks the file system, never the lazily updated directory entry).
    // Parameters: path - the transcript; size / writeTime - receive them (writeTime: the FILETIME as one 100-ns count).
    // Returns false when the file can't be read (gone, no access) - the caller then loads again. Never throws.
    bool ReadTranscriptStamp(const std::wstring& path, uint64_t& size, int64_t& writeTime) noexcept
    {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        {
            return false;
        }
        size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        writeTime = static_cast<int64_t>((static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime);
        return true;
    }
}

namespace winrt::TerminalApp::implementation
{
    AgentTranscriptOverlay::AgentTranscriptOverlay() :
        // The page constructs the overlay on its UI thread, so this is that thread's queue — every
        // build slice and render hand-off is posted to it.
        _dispatcher{ DispatcherQueue::GetForCurrentThread() }
    {
    }

    AgentTranscriptOverlay::~AgentTranscriptOverlay()
    {
        // A window closed with the overlay open: its loaded transcript (P5) must not be freed here, inside the window's
        // teardown on its UI thread - it goes to a pool thread like at any close (noexcept; a no-op when nothing is loaded).
        _DropTranscriptLoad();
    }

    void AgentTranscriptOverlay::SetClosedHandler(std::function<void()> handler)
    {
        _onClosed = std::move(handler);
    }

    void AgentTranscriptOverlay::SetFullScreenHandler(std::function<void(bool)> handler)
    {
        _onFullScreenChanged = std::move(handler);
    }

    void AgentTranscriptOverlay::Attach(const Grid& pageRoot)
    {
        if (_host || !pageRoot)
        {
            return;
        }
        _pageRoot = pageRoot;
        _BuildUi();
        // Span EVERY row of the page (tab row when it isn't in the titlebar, infobars, content) so the
        // card's 94% x 84% is of the window, and the backdrop catches every click outside it.
        const auto rows = pageRoot.RowDefinitions().Size();
        Grid::SetRow(_host, 0);
        Grid::SetRowSpan(_host, static_cast<int32_t>(std::max<uint32_t>(rows, 1)));
        Canvas::SetZIndex(_host, kHostZIndex);
        pageRoot.Children().Append(_host);
    }

    void AgentTranscriptOverlay::_BuildUi()
    {
        // --- shared brushes + fonts (one instance each, referenced by every element) ---
        _bodyBrush = MakeBrush(0xFF, 0xE6, 0xE6, 0xE6);
        _dimBrush = MakeBrush(0xFF, 0x9E, 0x9E, 0x9E);
        _inlineCodeBrush = MakeBrush(0xFF, 0xE2, 0xC0, 0x8D);
        _linkBrush = MakeBrush(0xFF, 0x6C, 0xB8, 0xFF);
        _markerBrush = MakeBrush(0xFF, 0x9A, 0x9A, 0x9A);
        _codeTextBrush = MakeBrush(0xFF, 0xD4, 0xD4, 0xD4);
        _codeBackBrush = MakeBrush(0xFF, 0x14, 0x14, 0x14);
        _codeBorderBrush = MakeBrush(0xFF, 0x2E, 0x2E, 0x2E);
        _ruleBrush = MakeBrush(0xFF, 0x3A, 0x3A, 0x3A);
        _quoteBarBrush = MakeBrush(0xFF, 0x55, 0x55, 0x55);
        _userBrush = MakeBrush(0xFF, 0x7F, 0xC1, 0xF0);
        _userBarBrush = MakeBrush(0xFF, 0x3E, 0x8E, 0xD0);
        _claudeBrush = MakeBrush(0xFF, 0xF0, 0xA0, 0x60);
        _claudeBarBrush = MakeBrush(0xFF, 0xC8, 0x74, 0x2C);
        _peerBrush = MakeBrush(0xFF, 0xB9, 0xA0, 0xEE);
        _peerBarBrush = MakeBrush(0xFF, 0x8A, 0x6C, 0xD0);
        _transparentBrush = MakeBrush(0x00, 0x00, 0x00, 0x00);
        auto accent = ColorHelper::FromArgb(0xFF, 0x3B, 0x82, 0xF6); // fallback when the theme has no accent
        try
        {
            if (const auto value = Application::Current().Resources().TryLookup(winrt::box_value(L"SystemAccentColor")))
            {
                accent = winrt::unbox_value_or<Color>(value, accent);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay accent lookup"); // the fallback blue stays
        }
        _accentBrush = SolidColorBrush{ accent };
        _toggleOnBrush = SolidColorBrush{ ColorHelper::FromArgb(kToggleOnFillAlpha, accent.R, accent.G, accent.B) };
        _toggleOnBorderBrush = SolidColorBrush{ ColorHelper::FromArgb(kToggleOnBorderAlpha, accent.R, accent.G, accent.B) };
        // A toggle with nothing to act on (§3p): fainter than an OFF toggle's dim glyph, still visible on the #1e1e1e card.
        _inactiveBrush = MakeBrush(0xFF, 0x55, 0x55, 0x55);
        _monoFont = FontFamily{ L"Cascadia Mono, Cascadia Code, Consolas" };
        _textMenu = winrt::Microsoft::Terminal::UI::TextMenuFlyout{};
        // The Diff tab's palette: GitHub's dark diff colors (the user picked "like GitHub review"); the translucent bands as
        // GitHub's alphas (.15 = 0x26, .3 = 0x4D, .1 = 0x1A, .06 = 0x0F). DiffPalette in the header says what each colors.
        _diff.card = MakeBrush(0xFF, 0x0D, 0x11, 0x17);
        _diff.border = MakeBrush(0xFF, 0x30, 0x36, 0x3D);
        _diff.head = MakeBrush(0xFF, 0x16, 0x1B, 0x22);
        _diff.code = MakeBrush(0xFF, 0xE6, 0xED, 0xF3);
        _diff.plus = MakeBrush(0xFF, 0x3F, 0xB9, 0x50);
        _diff.minus = MakeBrush(0xFF, 0xF8, 0x51, 0x49);
        _diff.meta = MakeBrush(0xFF, 0x8B, 0x94, 0x9E);
        _diff.number = MakeBrush(0xFF, 0x6E, 0x76, 0x81);
        _diff.addBand = MakeBrush(0x26, 0x2E, 0xA0, 0x43);
        _diff.addNumberBand = MakeBrush(0x4D, 0x3F, 0xB9, 0x50);
        _diff.removeBand = MakeBrush(0x1A, 0xF8, 0x51, 0x49);
        _diff.removeNumberBand = MakeBrush(0x4D, 0xF8, 0x51, 0x49);
        _diff.hunkBand = MakeBrush(0x1A, 0x38, 0x8B, 0xFD);
        _diff.expandBand = MakeBrush(0x0F, 0x38, 0x8B, 0xFD);
        _diff.expandText = MakeBrush(0xFF, 0x9E, 0xCB, 0xFF);
        _diff.now = MakeBrush(0xFF, 0xD2, 0x99, 0x22);
        _diff.chipBorder = MakeBrush(0xFF, 0x3A, 0x3A, 0x3A);
        _diff.chipText = MakeBrush(0xFF, 0x8A, 0x8A, 0x8A);
        _diff.reason = MakeBrush(0xFF, 0xC8, 0xC8, 0xC8);
        _diff.count = MakeBrush(0xFF, 0x9E, 0xCB, 0xFF);
        _diff.outlineRule = MakeBrush(0xFF, 0x2C, 0x2C, 0x2C);
        _diff.outlineTurn = MakeBrush(0xFF, 0xCF, 0xCF, 0xCF);
        _diff.outlineFile = MakeBrush(0xFF, 0xA8, 0xA8, 0xA8);
        _diff.outlineLit = SolidColorBrush{ ColorHelper::FromArgb(0x2E, accent.R, accent.G, accent.B) };

        // --- the host: a 3x3 star grid whose middle cell IS the card's 94% x 84% (no size math, no
        // SizeChanged handler — it follows every window resize through layout alone). The card grew from 90% x 80% by 10%
        // of its AREA, centered (each side x1.049, rounded; the sixteenth ask's third change, the user's pick "94% x 84%
        // (+10% area)" - TRANSCRIPT_OVERLAY.md §3) ---
        _host = Grid{};
        _host.RequestedTheme(ElementTheme::Dark); // Agentmaster surfaces are always dark (CLAUDE.md conventions)
        _host.Visibility(Visibility::Collapsed);
        for (const double weight : { 8.0, 84.0, 8.0 }) // 8% · 84% · 8% of the height
        {
            RowDefinition row;
            row.Height(GridLength{ weight, GridUnitType::Star });
            _host.RowDefinitions().Append(row);
        }
        for (const double weight : { 3.0, 94.0, 3.0 }) // 3% · 94% · 3% of the width
        {
            ColumnDefinition column;
            column.Width(GridLength{ weight, GridUnitType::Star });
            _host.ColumnDefinitions().Append(column);
        }

        // The backdrop: a SIBLING of the card (not its parent), so a press inside the card never
        // bubbles to it — only a press that lands outside the card reaches this handler.
        _backdrop = Border{};
        _backdrop.Background(MakeBrush(0x66, 0x00, 0x00, 0x00));
        Grid::SetRowSpan(_backdrop, 3);
        Grid::SetColumnSpan(_backdrop, 3);
        _backdrop.PointerPressed([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const PointerRoutedEventArgs& e) {
            try
            {
                e.Handled(true); // the page behind must not see a press meant to close us
                const auto self = weak.get();
                if (!self || !self->_open)
                {
                    return;
                }
                // Deferred: collapsing the very layer under the pointer INSIDE its own press handler is the
                // tree mutation the pointer-handler rule forbids (the Archive / Sessions page lessons).
                self->_dispatcher.TryEnqueue([weak]() {
                    if (const auto overlay = weak.get())
                    {
                        overlay->Close(L"click outside", true);
                    }
                });
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay backdrop press");
            }
        });
        _host.Children().Append(_backdrop);

        _card = Border{};
        _card.Background(MakeBrush(0xFF, 0x1E, 0x1E, 0x1E));
        _card.BorderBrush(MakeBrush(0xFF, 0x3C, 0x3C, 0x3C));
        _card.BorderThickness(Thickness{ 1, 1, 1, 1 });
        _card.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
        Grid::SetRow(_card, 1);
        Grid::SetColumn(_card, 1);
        // Tab cycles inside the card: the overlay is modal, so keyboard focus must not walk out into
        // the page hidden behind it.
        _card.TabFocusNavigation(KeyboardNavigationMode::Cycle);
        _host.Children().Append(_card);

        // The card's rows: 0 the header, 1 the tabs, 2 the box row (box tabs only), 3 the divider, 4 the body.
        Grid layout;
        for (const auto height : { GridLength{ 0, GridUnitType::Auto }, GridLength{ 0, GridUnitType::Auto }, GridLength{ 0, GridUnitType::Auto }, GridLength{ 0, GridUnitType::Auto }, GridLength{ 1, GridUnitType::Star } })
        {
            RowDefinition row;
            row.Height(height);
            layout.RowDefinitions().Append(row);
        }
        _card.Child(layout);

        // --- header: [icon] Transcript  <session line ...>  [Wrap] [Copy] [Refresh] [Close] ---
        _headerRow = Grid{};
        for (const auto width : { GridLength{ 0, GridUnitType::Auto }, GridLength{ 0, GridUnitType::Auto }, GridLength{ 1, GridUnitType::Star }, GridLength{ 0, GridUnitType::Auto } })
        {
            ColumnDefinition column;
            column.Width(width);
            _headerRow.ColumnDefinitions().Append(column);
        }
        _headerRow.Margin(Thickness{ 0, 4, 0, 0 });
        {
            FontIcon icon;
            icon.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            icon.Glyph(L"\xE736"); // ReadingMode — the same glyph as the menus' "Show Transcript"
            icon.FontSize(16);
            icon.Foreground(_bodyBrush);
            icon.Margin(Thickness{ 16, 0, 10, 0 });
            icon.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(icon, 0);
            _headerRow.Children().Append(icon);

            TextBlock title;
            title.Text(L"Transcript");
            title.FontSize(15);
            title.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            title.Foreground(_bodyBrush);
            title.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(title, 1);
            _headerRow.Children().Append(title);

            _subtitleText = TextBlock{};
            _subtitleText.FontSize(13);
            _subtitleText.Foreground(_dimBrush);
            _subtitleText.TextWrapping(TextWrapping::NoWrap);
            _subtitleText.TextTrimming(TextTrimming::CharacterEllipsis);
            _subtitleText.VerticalAlignment(VerticalAlignment::Center);
            _subtitleText.Margin(Thickness{ 12, 0, 12, 0 });
            Grid::SetColumn(_subtitleText, 2);
            _headerRow.Children().Append(_subtitleText);

            StackPanel buttons;
            buttons.Orientation(Orientation::Horizontal);
            buttons.Spacing(2);
            buttons.Margin(Thickness{ 0, 6, 8, 6 });
            const auto makeIconButton = [this](const wchar_t* glyph, const wchar_t* tip, const wchar_t* name) {
                Button b;
                b.Background(_transparentBrush); // transparent (not null) — still hit-testable, the template still highlights hover
                b.BorderThickness(Thickness{ 0, 0, 0, 0 });
                b.Padding(Thickness{ 9, 6, 9, 6 });
                b.MinWidth(0);
                b.MinHeight(0);
                FontIcon glyphIcon;
                glyphIcon.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
                glyphIcon.Glyph(glyph);
                glyphIcon.FontSize(14);
                // Click-through glyph: a hit-testable FontIcon on a transparent button swallows presses
                // landing on its own pixels (the badge's mkIconBtn lesson) — the button must be the only target.
                glyphIcon.IsHitTestVisible(false);
                b.Content(glyphIcon);
                AgentSetTip(b, winrt::hstring{ tip });
                winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(b, winrt::hstring{ name });
                return b;
            };
            // The CODE THEME button (TRANSCRIPT_OVERLAY.md §3o; the user's "JetBrains Rider Dark as default, and allow picking
            // others") - first in the group, a view setting like ↵: the palette glyph, its Flyout a menu of every theme, filled
            // at each open with the current one ticked (_FillCodeThemeMenu). The menu reaches the overlay weakly and its
            // handler takes the menu as `sender` (no handler holds its own element).
            _codeTheme = &::Agentmaster::FindCodeTheme(::Agentmaster::kDefaultCodeThemeId); // until Show reads the remembered pick
            const std::wstring themeTip = CodeThemeTip(*_codeTheme);
            _codeThemeButton = makeIconButton(kCodeThemeGlyph, themeTip.c_str(), L"Code colors");
            {
                MenuFlyout themeMenu;
                themeMenu.Opening([weak = get_weak()](const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable&) {
                    try
                    {
                        const auto self = weak.get();
                        const auto menu = sender.try_as<MenuFlyout>();
                        if (self && menu)
                        {
                            self->_FillCodeThemeMenu(menu);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the menu shows what it held before (or nothing); a pick still works.
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay code theme menu");
                    }
                });
                _codeThemeButton.Flyout(themeMenu);
            }
            buttons.Children().Append(_codeThemeButton);
            // The CHAIN toggle (TRANSCRIPT_OVERLAY.md §3p; the user's "a chain icon on top right that checked by default" and the
            // pick "Left of ↵ Wrap"): the two view toggles side by side. CHECKED (the default): every session of the chain shows.
            // UNCHECKED: every tab shows the current session alone - its own heading, its turns keeping their numbers. GLOBAL -
            // remembered in settings.json and read back on every open, in any window (_SetShowChain / Show). Built exactly like
            // the ↵ toggle below (a face inside the content carrying the padding, a click-through glyph and face), so the two are
            // one size and one look; a conversation with no chain dims it in place (_UpdateChainButton).
            _chainGlyph = FontIcon{};
            _chainGlyph.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            _chainGlyph.Glyph(kChainGlyph);
            _chainGlyph.FontSize(14);
            _chainGlyph.IsHitTestVisible(false); // the button must be the only target (the badge's mkIconBtn lesson)
            _chainButtonFace = Border{};
            _chainButtonFace.BorderThickness(Thickness{ 1, 1, 1, 1 }); // always 1 px: a flip only recolors it, so nothing moves
            _chainButtonFace.CornerRadius(CornerRadius{ 4, 4, 4, 4 }); // the button template's corner radius (ControlCornerRadius)
            _chainButtonFace.Padding(Thickness{ 8, 5, 8, 5 }); // 1 px hairline + 8 / 5 == the icon buttons' 9 / 6
            _chainButtonFace.IsHitTestVisible(false); // a TINTED Border would take the press itself
            _chainButtonFace.Child(_chainGlyph);
            _chainButton = Button{};
            _chainButton.Background(_transparentBrush); // transparent (not null) — still hit-testable, the template still highlights hover
            _chainButton.BorderThickness(Thickness{ 0, 0, 0, 0 });
            _chainButton.Padding(Thickness{ 0, 0, 0, 0 }); // the face carries the padding
            _chainButton.MinWidth(0);
            _chainButton.MinHeight(0);
            _chainButton.Content(_chainButtonFace);
            _chainButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                if (const auto self = weak.get())
                {
                    // noexcept: every step is contained and logged inside; a Click handler must never let a throw escape.
                    self->_ToggleShowChain();
                }
            });
            buttons.Children().Append(_chainButton);
            _UpdateChainButton(); // the default look (checked) until Show reads the remembered state
            // The ↵ LINE-WRAP toggle — after the code colors: a view setting, before the actions. ON (the
            // default): long lines wrap at the body's right edge. OFF: every line keeps its length and the
            // part past the right edge is hidden. GLOBAL — remembered in settings.json and read back on every
            // open, in any window (_ToggleWrapLines / Show). Built by hand, not by makeIconButton: its ON
            // state is a tinted FACE inside the content (see _wrapButtonFace), so the face carries the
            // padding the button carries elsewhere — 1 px hairline + 8 / 5 padding == the icon buttons'
            // 9 / 6, so the toggle is exactly their size.
            _wrapGlyph = FontIcon{};
            _wrapGlyph.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            _wrapGlyph.Glyph(kWrapGlyph);
            _wrapGlyph.FontSize(14);
            _wrapGlyph.IsHitTestVisible(false); // the button must be the only target (the badge's mkIconBtn lesson)
            _wrapButtonFace = Border{};
            _wrapButtonFace.BorderThickness(Thickness{ 1, 1, 1, 1 }); // always 1 px: a flip only recolors it, so nothing moves
            _wrapButtonFace.CornerRadius(CornerRadius{ 4, 4, 4, 4 }); // the button template's corner radius (ControlCornerRadius)
            _wrapButtonFace.Padding(Thickness{ 8, 5, 8, 5 });
            // Click-through too: a TINTED Border is hit-testable and would take the press itself; the
            // button's transparent background already makes its whole area the target.
            _wrapButtonFace.IsHitTestVisible(false);
            _wrapButtonFace.Child(_wrapGlyph);
            _wrapButton = Button{};
            _wrapButton.Background(_transparentBrush); // transparent (not null) — still hit-testable, the template still highlights hover
            _wrapButton.BorderThickness(Thickness{ 0, 0, 0, 0 });
            _wrapButton.Padding(Thickness{ 0, 0, 0, 0 }); // the face carries the padding (see above)
            _wrapButton.MinWidth(0);
            _wrapButton.MinHeight(0);
            _wrapButton.Content(_wrapButtonFace);
            _wrapButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                try
                {
                    if (const auto self = weak.get())
                    {
                        self->_ToggleWrapLines();
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: none needed — the mode is applied and remembered before the only
                    // step that can throw here (the toggle's repaint); a stale toggle look fixes itself on
                    // the next click or open.
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay wrap toggle");
                }
            });
            buttons.Children().Append(_wrapButton);
            _UpdateWrapButton(); // the default look (ON) until Show reads the remembered state
            auto copyButton = makeIconButton(L"\xE8C8", L"Copy this level's whole transcript as Markdown - everything, even past where a very long view stops", L"Copy transcript");
            copyButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                try
                {
                    if (const auto self = weak.get())
                    {
                        self->_CopyCurrentLevel();
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay copy"); // no copy, no chime
                }
            });
            buttons.Children().Append(copyButton);
            auto refreshButton = makeIconButton(L"\xE72C", L"Render the transcript again - a working session keeps adding to it", L"Refresh transcript");
            refreshButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                try
                {
                    if (const auto self = weak.get())
                    {
                        self->_Refresh();
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay refresh"); // the view stays as it was
                }
            });
            buttons.Children().Append(refreshButton);
            // The ⛶ FULL-SCREEN toggle (TRANSCRIPT_OVERLAY.md §3n), right before ✕ — where a window keeps its maximize
            // button (the user's pick). An icon button like Copy / Refresh: its state is the glyph (FullScreen / BackToWindow,
            // _UpdateFullScreenButton), not a tinted face, so it needs no face of its own. The glyph is kept to swap it.
            _fullScreenButton = makeIconButton(kFullScreenGlyph, kFullScreenTip, L"Full screen");
            _fullScreenGlyph = _fullScreenButton.Content().as<FontIcon>();
            _fullScreenButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                if (const auto self = weak.get())
                {
                    // noexcept: a failed step is logged inside; a Click handler must never let a throw escape.
                    self->ToggleFullScreen(L"button");
                }
            });
            buttons.Children().Append(_fullScreenButton);
            _closeButton = makeIconButton(L"\xE711", kCloseTip, L"Close transcript");
            _closeButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                if (const auto self = weak.get())
                {
                    self->Close(L"close button", true);
                }
            });
            buttons.Children().Append(_closeButton);
            Grid::SetColumn(buttons, 3);
            _headerRow.Children().Append(buttons);
        }
        Grid::SetRow(_headerRow, 0);
        layout.Children().Append(_headerRow);

        // --- the level tabs (the Copy menu's order — Default first) + the status line + "Expand all" ---
        _tabsRow = Grid{};
        for (const auto width : { GridLength{ 0, GridUnitType::Auto }, GridLength{ 1, GridUnitType::Star }, GridLength{ 0, GridUnitType::Auto } })
        {
            ColumnDefinition column;
            column.Width(width);
            _tabsRow.ColumnDefinitions().Append(column);
        }
        _tabsRow.Margin(Thickness{ 8, 0, 16, 0 });
        StackPanel tabs;
        tabs.Orientation(Orientation::Horizontal);
        tabs.Spacing(2);
        // Every tab, in the row's order: the five levels in the Copy menu's order (Default first, its words from the menu's
        // own table), then — after a separator — the three box tabs (TRANSCRIPT_OVERLAY.md §3j; their words from
        // TranscriptViews.h), then — after a second separator — the Diff tab (§3l). A tab's position is its digit key (1-9).
        struct TabEntry
        {
            const wchar_t* label;
            int view;
        };
        std::vector<TabEntry> entries;
        for (const auto& item : kTranscriptCopyMenu)
        {
            entries.push_back(TabEntry{ item.label, item.which - kCopyFieldTranscriptLevelBase });
        }
        for (int view = ::Agentmaster::kTranscriptFirstBoxView; view < ::Agentmaster::kTranscriptViewCount; ++view)
        {
            entries.push_back(TabEntry{ ::Agentmaster::TranscriptViewLabel(view), view });
        }
        size_t position = 0;
        for (const auto& item : entries)
        {
            const int level = item.view;
            if (level == ::Agentmaster::kTranscriptFirstBoxView || ::Agentmaster::IsTranscriptDiffView(level))
            {
                // The SEPARATOR the user asked for left of the box tabs: the five levels on its left, the tabs whose boxes
                // the user picks on its right; and a second one left of the Diff tab, which is neither (a page of its own
                // over the same conversation). A childless Border (no composition node), out of the tab order and of what
                // a screen reader reads (Raw).
                Border separator;
                separator.Width(1);
                separator.Height(kTabSeparatorHeight);
                separator.Background(_ruleBrush);
                separator.VerticalAlignment(VerticalAlignment::Top);
                separator.Margin(Thickness{ kTabSeparatorGap, kTabSeparatorTop, kTabSeparatorGap, 0 });
                winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetAccessibilityView(separator, winrt::Windows::UI::Xaml::Automation::Peers::AccessibilityView::Raw);
                tabs.Children().Append(separator);
            }
            Button tab;
            tab.Background(_transparentBrush);
            tab.BorderThickness(Thickness{ 0, 0, 0, 0 });
            tab.Padding(Thickness{ 10, 5, 10, 0 });
            tab.MinWidth(0);
            tab.MinHeight(0);
            // The selection underline lives INSIDE the content, not on the button's border: the button
            // template's hover / press states set its BorderBrush, and a visual-state setter outranks a
            // local value — an underline drawn there would vanish under the pointer.
            StackPanel inner;
            TextBlock label;
            label.Text(item.label);
            label.FontSize(13);
            label.Foreground(_bodyBrush);
            Border underline;
            underline.Height(2);
            underline.CornerRadius(CornerRadius{ 1, 1, 1, 1 });
            underline.Margin(Thickness{ 0, 5, 0, 0 });
            underline.Background(_transparentBrush);
            inner.Children().Append(label);
            inner.Children().Append(underline);
            tab.Content(inner);
            // The tab's tooltip is that level's CHEAT SHEET (what it adds over the level below, what it
            // still leaves out and where each of those first shows), built from the same table as the (i)
            // panel - not the Copy menu's one-line description - so the two can never disagree. A box tab's
            // says which side it shows and how its boxes work (TranscriptViewTip hands a level to TranscriptLevelTip).
            AgentSetTip(tab, winrt::hstring{ ::Agentmaster::TranscriptViewTip(level, position + 1) });
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(tab, winrt::hstring{ std::wstring{ item.label } + L" transcript" });
            tab.Click([weak = get_weak(), position](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                try
                {
                    if (const auto self = weak.get())
                    {
                        self->_SelectTabPosition(position);
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay tab click"); // the current level stays
                }
            });
            tabs.Children().Append(tab);
            _tabButtons.push_back(tab);
            _tabLabels.push_back(label);
            _tabUnderlines.push_back(underline);
            _tabViews.push_back(level);
            ++position;
        }
        // The LEVEL GUIDE: an (i) right after the last tab - inside the tabs' own stack, so it always follows
        // them - whose Flyout compares every level side by side (_BuildLevelGuidePanel). It is the button's
        // own Flyout, so a click, Enter or Space opens it with no handler of ours, and keyboard focus moves
        // into it (the focus guard below lets a move into a popup through).
        {
            FontIcon guideGlyph;
            guideGlyph.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
            guideGlyph.Glyph(kGuideGlyph);
            guideGlyph.FontSize(14);
            guideGlyph.Foreground(_dimBrush);
            guideGlyph.IsHitTestVisible(false); // the button must be the only target (the badge's mkIconBtn lesson)
            _guideButton = Button{};
            _guideButton.Background(_transparentBrush); // transparent (not null) — hit-testable, hover still highlights
            _guideButton.BorderThickness(Thickness{ 0, 0, 0, 0 });
            // On the tab labels' line: a tab is 5 DIPs of padding over its 13 DIP label (the underline below
            // it), so the glyph's 14 DIP box starts 2 DIPs lower to sit level with the words.
            _guideButton.Padding(Thickness{ 8, 7, 8, 7 });
            _guideButton.MinWidth(0);
            _guideButton.MinHeight(0);
            _guideButton.VerticalAlignment(VerticalAlignment::Top);
            _guideButton.Content(guideGlyph);
            AgentSetTip(_guideButton, winrt::hstring{ kGuideTip });
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(_guideButton, winrt::hstring{ L"What each level shows" });

            _guideFlyout = Flyout{};
            _guideFlyout.Placement(Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
            // The presenter: wider and taller than a Flyout's defaults (the table needs the room), and dark
            // with explicit brushes - a Flyout renders in the popup root, where the overlay's RequestedTheme
            // does not reach, and theme inheritance into popups is unreliable under XAML Islands (the reason
            // AgentSetTip pins its tips dark).
            Style presenter{ winrt::xaml_typename<FlyoutPresenter>() };
            const auto setters = presenter.Setters();
            setters.Append(Setter{ FrameworkElement::MaxWidthProperty(), winrt::box_value(kGuideMaxWidth) });
            setters.Append(Setter{ FrameworkElement::MaxHeightProperty(), winrt::box_value(kGuideMaxHeight) });
            setters.Append(Setter{ FrameworkElement::RequestedThemeProperty(), winrt::box_value(ElementTheme::Dark) });
            setters.Append(Setter{ Control::BackgroundProperty(), MakeBrush(0xFF, 0x25, 0x25, 0x26) });
            setters.Append(Setter{ Control::BorderBrushProperty(), MakeBrush(0xFF, 0x48, 0x48, 0x48) });
            setters.Append(Setter{ Control::BorderThicknessProperty(), winrt::box_value(Thickness{ 1, 1, 1, 1 }) });
            setters.Append(Setter{ Control::PaddingProperty(), winrt::box_value(Thickness{ 18, 14, 18, 16 }) });
            _guideFlyout.FlyoutPresenterStyle(presenter);
            // Refilled on EVERY open, so the highlighted column is always the level on screen (a tab switch
            // between two opens changes it). A failed build keeps whatever the guide showed last.
            _guideFlyout.Opening([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                try
                {
                    if (const auto self = weak.get(); self && self->_guideFlyout)
                    {
                        self->_guideFlyout.Content(self->_BuildLevelGuidePanel());
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: the guide opens with its previous content (empty on a first open).
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay level guide");
                }
            });
            // Kept from the events rather than read off the Flyout, so DismissLevelGuide and Close know
            // whether a hide is needed without asking a popup that may be mid-animation.
            _guideFlyout.Opened([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                if (const auto self = weak.get())
                {
                    self->_guideOpen = true;
                }
            });
            _guideFlyout.Closed([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                if (const auto self = weak.get())
                {
                    self->_guideOpen = false;
                }
            });
            _guideButton.Flyout(_guideFlyout);
            tabs.Children().Append(_guideButton);
        }
        Grid::SetColumn(tabs, 0);
        _tabsRow.Children().Append(tabs);
        _statusText = TextBlock{};
        _statusText.FontSize(kStatusFontSize);
        _statusText.Foreground(_dimBrush);
        _statusText.HorizontalAlignment(HorizontalAlignment::Right);
        _statusText.VerticalAlignment(VerticalAlignment::Center);
        _statusText.TextWrapping(TextWrapping::NoWrap);
        _statusText.TextTrimming(TextTrimming::CharacterEllipsis);
        _statusText.Margin(Thickness{ 12, 0, 0, 0 });
        Grid::SetColumn(_statusText, 1);
        _tabsRow.Children().Append(_statusText);
        // "Expand all" / "Collapse all": opens (or folds back) every tool-call list of the CURRENT level.
        // Link-colored text, so it reads as an action next to the dim status; Collapsed until the current
        // level turns out to have folds (_UpdateExpandAllButton).
        _expandAllLabel = TextBlock{};
        _expandAllLabel.FontSize(kStatusFontSize);
        _expandAllLabel.Foreground(_linkBrush);
        _expandAllLabel.Text(L"Expand all");
        _expandAllButton = Button{};
        _expandAllButton.Background(_transparentBrush); // transparent (not null) — hit-testable, hover still highlights
        _expandAllButton.BorderThickness(Thickness{ 0, 0, 0, 0 });
        _expandAllButton.Padding(Thickness{ 10, 4, 0, 4 });
        _expandAllButton.MinWidth(0);
        _expandAllButton.MinHeight(0);
        _expandAllButton.VerticalAlignment(VerticalAlignment::Center);
        _expandAllButton.Visibility(Visibility::Collapsed);
        _expandAllButton.Content(_expandAllLabel);
        AgentSetTip(_expandAllButton, winrt::hstring{ L"Open or fold back every turn's tool calls at this level. A click on one turn's summary line opens just that turn." });
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(_expandAllButton, winrt::hstring{ L"Expand all" });
        _expandAllButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            try
            {
                if (const auto self = weak.get())
                {
                    self->_ToggleExpandAll();
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay expand all"); // the folds stay as they were
            }
        });
        Grid::SetColumn(_expandAllButton, 2);
        _tabsRow.Children().Append(_expandAllButton);
        Grid::SetRow(_tabsRow, 1);
        layout.Children().Append(_tabsRow);

        // --- the BOX ROW (TRANSCRIPT_OVERLAY.md §3j): "Also show:", then the twelve boxes, each level's group under its
        // caption (Compact · Default · Full · Max), in a panel that wraps on a narrow window. Built once; shown, filled and
        // greyed for the box tab on screen by _SyncBoxesRow, Collapsed on a level. Real CheckBoxes: a screen reader and the
        // e2e driver get the Toggle pattern and the state for free, and the dark theme above draws them dark. ---
        _boxesRow = Grid{};
        _boxesRow.Visibility(Visibility::Collapsed);
        _boxesRow.Margin(Thickness{ 18, 0, 16, 4 });
        {
            ColumnDefinition leadColumn;
            leadColumn.Width(GridLength{ 0, GridUnitType::Auto });
            ColumnDefinition boxesColumn;
            boxesColumn.Width(GridLength{ 1, GridUnitType::Star });
            _boxesRow.ColumnDefinitions().Append(leadColumn);
            _boxesRow.ColumnDefinitions().Append(boxesColumn);
            TextBlock lead;
            lead.Text(kBoxRowLead);
            lead.FontSize(kBoxFontSize);
            lead.Foreground(_dimBrush);
            // Level with the words of the first line's boxes (a CheckBox's template is 32 DIPs tall, its words near the
            // middle), and the lead stays at the top when the boxes wrap onto a second line.
            lead.VerticalAlignment(VerticalAlignment::Top);
            lead.Margin(Thickness{ 0, 7, 12, 0 });
            Grid::SetColumn(lead, 0);
            _boxesRow.Children().Append(lead);
            const auto boxPanel = winrt::make<AgentTranscriptBoxWrapPanel>();
            Grid::SetColumn(boxPanel, 1);
            int group = -1; // the level whose caption was added last (-1: none yet)
            for (size_t index = 0; index < std::size(::Agentmaster::kTranscriptViewBoxes); ++index)
            {
                const auto& box = ::Agentmaster::kTranscriptViewBoxes[index];
                if (static_cast<int>(box.level) != group)
                {
                    // A level's caption opens its group: the boxes after it are what that level adds.
                    group = static_cast<int>(box.level);
                    TextBlock caption;
                    caption.Text(::Agentmaster::TranscriptLevelLabel(box.level));
                    caption.FontSize(kBoxGroupFontSize);
                    caption.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
                    caption.Foreground(_dimBrush);
                    caption.Margin(Thickness{ index == 0 ? 0.0 : kBoxGroupGapLeft, 0, 0, 0 });
                    boxPanel.Children().Append(caption);
                }
                CheckBox check;
                // A CheckBox's theme minimums (120 x 32) would give twelve boxes a row each on most windows: as wide as its
                // words instead. Its words are its content - and so its name for a screen reader.
                check.MinWidth(0);
                check.MinHeight(0);
                check.FontSize(kBoxFontSize);
                check.Content(winrt::box_value(winrt::hstring{ box.label }));
                // The tooltip says what the box shows (the level guide's own sentence), where it comes from, and when it
                // has no effect.
                AgentSetTip(check, winrt::hstring{ ::Agentmaster::TranscriptViewBoxTip(box) });
                // Click, never Checked / Unchecked: Click comes only from the user (a press, Space), so _SyncBoxesRow can
                // set IsChecked for another tab without re-entering here.
                check.Click([weak = get_weak(), index](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                    try
                    {
                        if (const auto self = weak.get())
                        {
                            self->_ToggleBox(index);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: none needed - the view keeps what it showed; the box's own check may now
                        // disagree with it until the next tab switch re-syncs the row.
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay box click");
                    }
                });
                boxPanel.Children().Append(check);
                _boxChecks.push_back(check);
            }
            _boxesRow.Children().Append(boxPanel);
        }
        Grid::SetRow(_boxesRow, 2);
        layout.Children().Append(_boxesRow);

        Border divider;
        divider.Height(1);
        divider.Background(_ruleBrush);
        Grid::SetRow(divider, 3);
        layout.Children().Append(divider);

        // --- the body: the level views' host, and over its bottom-right corner the two JUMP buttons, ↑ stacked on ↓ (the
        // user's picks: stacked, "40% smaller and more to right bottom"). A layer of its own, so _ReleaseLevels' Clear of
        // the views' host never takes the buttons with it; the buttons come last, so they draw over the views. ---
        _bodyLayer = Grid{};
        Grid::SetRow(_bodyLayer, 4);
        _bodyHost = Grid{};
        _bodyLayer.Children().Append(_bodyHost);
        {
            StackPanel jumps;
            jumps.Orientation(Orientation::Vertical);
            jumps.Spacing(kJumpButtonGap);
            // No background: only the buttons take presses; the gap between them and the rest of the corner pass through
            // to the view under them.
            jumps.HorizontalAlignment(HorizontalAlignment::Right);
            jumps.VerticalAlignment(VerticalAlignment::Bottom);
            jumps.Margin(Thickness{ 0, 0, kJumpMarginRight, kJumpMarginBottom });
            const auto faceBrush = MakeBrush(0xF2, 0x2D, 0x2D, 0x2D);
            const auto edgeBrush = MakeBrush(0xFF, 0x4A, 0x4A, 0x4A);
            const auto makeJump = [this, &faceBrush, &edgeBrush](const wchar_t* glyph, const wchar_t* tip, const wchar_t* name, bool toEnd) {
                FontIcon arrow;
                arrow.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
                arrow.Glyph(glyph);
                arrow.FontSize(kJumpGlyphSize);
                arrow.Foreground(_bodyBrush);
                arrow.IsHitTestVisible(false); // the button must be the only target (the badge's mkIconBtn lesson)
                Button jump;
                jump.Width(kJumpButtonSize);
                jump.Height(kJumpButtonSize);
                jump.MinWidth(0);
                jump.MinHeight(0);
                jump.Padding(Thickness{ 0, 0, 0, 0 });
                jump.CornerRadius(CornerRadius{ kJumpButtonSize / 2, kJumpButtonSize / 2, kJumpButtonSize / 2, kJumpButtonSize / 2 });
                jump.Background(faceBrush);
                jump.BorderBrush(edgeBrush);
                jump.BorderThickness(Thickness{ 1, 1, 1, 1 });
                jump.HorizontalContentAlignment(HorizontalAlignment::Center);
                jump.VerticalContentAlignment(VerticalAlignment::Center);
                jump.Content(arrow);
                AgentSetTip(jump, winrt::hstring{ tip });
                winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(jump, winrt::hstring{ name });
                // Hidden until the view can be scrolled that way (_UpdateJumpButtons): Opacity + hit testing + tab stop, never
                // Visibility, so showing one never re-lays the body out.
                jump.Opacity(0.0);
                jump.IsHitTestVisible(false);
                jump.IsTabStop(false);
                jump.Click([weak = get_weak(), toEnd](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                    try
                    {
                        if (const auto self = weak.get())
                        {
                            self->_JumpToEdge(toEnd);
                        }
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay jump button"); // the view stays where it was
                    }
                });
                return jump;
            };
            _jumpTopButton = makeJump(kJumpTopGlyph, kJumpTopTip, L"Jump to the top", false);
            _jumpEndButton = makeJump(kJumpEndGlyph, kJumpEndTip, L"Jump to the bottom", true);
            jumps.Children().Append(_jumpTopButton);
            jumps.Children().Append(_jumpEndButton);
            _bodyLayer.Children().Append(jumps);
        }
        layout.Children().Append(_bodyLayer);

        // --- keyboard: Esc closes; 1..9 pick a tab by position (bubbling from whatever inside the card
        // has focus — the scroll view, a selected text block, a button, a box) ---
        _card.KeyDown([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const KeyRoutedEventArgs& e) {
            try
            {
                const auto self = weak.get();
                if (!self || !self->_open)
                {
                    return;
                }
                const auto key = e.Key();
                if (key == VirtualKey::Escape)
                {
                    e.Handled(true);
                    // The topmost thing first: an open level guide closes alone; then, in full screen, Esc steps back to the
                    // card (the user's pick "Esc steps back", TRANSCRIPT_OVERLAY.md §3n); the overlay closes on the next Esc.
                    // The page's tunneling handler (TerminalPage::_ManagerPaneNavPreviewKeyDown) keeps the same order.
                    if (!self->DismissLevelGuide() && !self->LeaveFullScreen(L"esc"))
                    {
                        self->Close(L"esc", true);
                    }
                    return;
                }
                // Plain digits only: a Ctrl / Alt chord with a digit belongs to the app (switchToTab).
                if ((GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000))
                {
                    return;
                }
                int tabPosition = -1; // (not `position`: /W4 + warnings-as-errors flags shadowing the loop counter above)
                if (key >= VirtualKey::Number1 && key <= VirtualKey::Number9)
                {
                    tabPosition = static_cast<int>(key) - static_cast<int>(VirtualKey::Number1);
                }
                else if (key >= VirtualKey::NumberPad1 && key <= VirtualKey::NumberPad9)
                {
                    tabPosition = static_cast<int>(key) - static_cast<int>(VirtualKey::NumberPad1);
                }
                if (tabPosition >= 0 && static_cast<size_t>(tabPosition) < self->_tabViews.size())
                {
                    e.Handled(true);
                    self->_SelectTabPosition(static_cast<size_t>(tabPosition));
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay key");
            }
        });

        // --- the focus guard: while open, refuse a focus move from inside the card to anything else on
        // the PAGE (the terminal behind us, a Manager card its refresh re-focuses). Leaving the window,
        // or moving into a popup (the text context menu renders in the popup root, outside the page),
        // is allowed — and once closed (_open is cleared FIRST in Close) everything is allowed again. ---
        _card.LosingFocus([weak = get_weak()](const UIElement&, const LosingFocusEventArgs& args) {
            const auto self = weak.get();
            if (!self || !self->_open)
            {
                return;
            }
            try
            {
                const auto next = args.NewFocusedElement();
                if (!next || _IsUnder(next, self->_host) || !_IsUnder(next, self->_pageRoot))
                {
                    return;
                }
                args.TryCancel();
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay focus guard"); // the focus move simply proceeds
            }
        });
    }

    void AgentTranscriptOverlay::Show(const TranscriptOverlaySource& source, int level) noexcept
    {
        try
        {
            if (!_host)
            {
                return;
            }
            const bool sameConversation = _open && source.sessionId == _source.sessionId && source.codex == _source.codex &&
                                          source.codexRolloutId == _source.codexRolloutId;
            // A FRESH open (the overlay was closed) takes the remembered full-screen choice below; an overlay already open —
            // retargeted or switched to another level — keeps the view it has (TRANSCRIPT_OVERLAY.md §3n).
            const bool opening = !_open;
            if (!sameConversation)
            {
                // A different conversation (or a fresh open): nothing rendered so far applies. Bumping the
                // generation first makes any render / build slice still in flight for the old view a no-op.
                ++_generation;
                _ReleaseLevels();
                // ...and the old conversation's loaded transcript (P5) goes too, off the UI thread (a close already
                // dropped it: a no-op then); this open's first render loads its own.
                _DropTranscriptLoad();
                _source = source;
                // The box tabs' boxes are, like the tab and the wrap state, the ones last ticked in ANY window — read
                // fresh with every new view of a conversation, before _SelectLevel renders one. An overlay already open
                // on this conversation keeps its own (the same-conversation path below): its views were rendered with them.
                _boxes = _RememberedBoxes();
                // The new conversation's session chain is not known until its first render lands (§3p) - except a Codex
                // session's: it has none, so its chain button is dimmed from the start.
                _chainKnown = _source.codex ? ChainKnowledge::None : ChainKnowledge::Unknown;
                _chainSessions = 0;
            }
            else if (!source.title.empty())
            {
                _source.title = source.title; // a rename since the last open
            }
            _open = true;
            _UpdateTitle();
            // The line-wrap state is, like the level, the one last chosen in ANY window — read fresh now, so
            // a click on the ↵ toggle in another window since this one last opened counts. Read BEFORE
            // _SelectLevel, which brings an already-built view of this conversation up to it.
            _wrapLines = _RememberedWrapLines();
            _UpdateWrapButton();
            // The CHAIN toggle (TRANSCRIPT_OVERLAY.md §3p; the user's pick "Remembered, like ↵ Wrap"): the choice last made in
            // ANY window, read fresh on every open, BEFORE _SelectLevel starts a render (each render takes the state it starts
            // with). For a new conversation nothing is rendered yet, so only the flag moves; for this conversation already
            // open here, the views rendered under the other state are rendered again (_SetShowChain → _RerenderForChain).
            // Never remembered from here: this only follows the choice.
            if (const bool showChain = _RememberedShowChain(); showChain != _showChain)
            {
                _SetShowChain(showChain, false, L"remembered"); // noexcept
            }
            else
            {
                try
                {
                    _UpdateChainButton(); // the new conversation's look (dimmed for Codex, the remembered state otherwise)
                }
                catch (...)
                {
                    // Rule #18. Recovery: the button keeps its last look until the first render lands and repaints it.
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay chain button (open)");
                }
            }
            // FULL SCREEN (TRANSCRIPT_OVERLAY.md §3n; the user's "Remembered, like ↵ Wrap"): the choice last made in ANY
            // window, read fresh on a fresh open and applied BEFORE the host shows, so the card never flashes at 94% × 84%
            // first. On, it also asks the page for the window's full screen (one tick later, the page's own pace). Never
            // remembered from here: this only follows the choice.
            if (opening)
            {
                _SetFullScreen(_RememberedFullScreen(), false, L"remembered"); // noexcept; a no-op when the choice is the card
            }
            // The Diff tab's TEMP button (TRANSCRIPT_OVERLAY.md §3l "Temp files"): the choice last made in ANY window, read
            // fresh on every open like ↵ Wrap; a Diff view already built for this conversation is brought up to it (its
            // temporary items shown or hidden in place). Never remembered from here: this only follows the choice.
            if (const bool showTemp = _RememberedDiffShowTemp(); showTemp != _diffShowTemp)
            {
                _SetDiffShowTemp(showTemp, false, L"remembered"); // noexcept
            }
            // Its SYNC button and its outline's dragged width (§3l "Scroll sync"): the same - the choices last made in any
            // window, read fresh on every open; a Diff view already built takes them in place.
            if (const bool sync = _RememberedDiffSyncOutline(); sync != _diffSyncOutline)
            {
                _SetDiffSyncOutline(sync, false, L"remembered"); // noexcept
            }
            _diffOutlineWidth = _RememberedDiffOutlineWidth(); // noexcept
            try
            {
                _ApplyDiffOutlineWidth(_levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)]);
            }
            catch (...)
            {
                // Rule #18. Recovery: a built Diff view keeps the width it had; the open goes on.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline width (open)");
            }
            // The CODE THEME (§3o): the pick last made in any window, read fresh on every open; code a view already drew is
            // built again in it. Never remembered from here: this only follows the pick.
            if (const std::wstring theme = _RememberedCodeTheme(); !_codeTheme || theme != _codeTheme->id)
            {
                _SetCodeTheme(theme, false, L"remembered"); // noexcept
            }
            _host.Visibility(Visibility::Visible);
            // kRememberedLevel (any negative value): the tab last picked in ANY window — a level or a box tab — read
            // fresh from settings.json now; a pick made in another window since this one last opened counts.
            const int wanted = level < 0 ? _RememberedLevel() : level;
            _SelectLevel(std::clamp(wanted, 0, ::Agentmaster::kTranscriptViewCount - 1), true);
        }
        catch (...)
        {
            // Rule #18. Recovery: stay closed — a half-built overlay must not sit over the page eating clicks.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::Show");
            _open = false;
            // ...and hand the window back: a failed open must not leave the window full screen with nothing over it
            // (noexcept; a no-op when the open never reached full screen).
            _SetFullScreen(false, false, L"failed open");
            try
            {
                if (_host)
                {
                    _host.Visibility(Visibility::Collapsed);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::Show collapse");
            }
        }
    }

    void AgentTranscriptOverlay::Close(std::wstring_view reason, bool restoreFocus) noexcept
    {
        if (!_open)
        {
            return;
        }
        // Cleared FIRST: the focus guard reads it, and collapsing the host while focus is inside moves
        // focus out — which must be allowed now.
        _open = false;
        ++_generation;
        try
        {
            // Tooltips live in the shared host's popup, which a collapsed parent does not hide.
            if (_headerRow)
            {
                AgentCloseTipsIn(_headerRow);
            }
            if (_tabsRow)
            {
                AgentCloseTipsIn(_tabsRow);
            }
            // The box row's tips and the jump buttons' tips live in that same popup.
            if (_boxesRow)
            {
                AgentCloseTipsIn(_boxesRow);
            }
            if (_bodyLayer)
            {
                AgentCloseTipsIn(_bodyLayer);
            }
            // The level guide is a popup of its own, so collapsing the host would leave it floating over
            // the page with nothing under it: hide it with the overlay.
            if (_guideFlyout && _guideOpen)
            {
                _guideFlyout.Hide();
            }
            if (_host)
            {
                _host.Visibility(Visibility::Collapsed);
            }
            // The open's loaded transcript (P5: ~2 GB for a 500 MB session) is released with the open - on a pool thread, so
            // the close stays instant; a render still running holds it until it ends (noexcept).
            _DropTranscriptLoad();
            ::Agentmaster::LogNav(L"transcript-close " + ::Agentmaster::ShortId(_source.sessionId) + L" (" + std::wstring{ reason } + L")");
            // Release the rendered XAML LATER, at low priority: tearing down a long transcript's elements
            // here would delay whatever closed us (a key press, a tab switch). A reopen before it runs
            // finds _open set (or a newer generation) and keeps its own views.
            if (_dispatcher)
            {
                _dispatcher.TryEnqueue(DispatcherQueuePriority::Low, [weak = get_weak(), generation = _generation]() {
                    const auto self = weak.get();
                    if (self && !self->_open && self->_generation == generation)
                    {
                        self->_ReleaseLevels();
                    }
                });
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::Close");
        }
        // FULL SCREEN (TRANSCRIPT_OVERLAY.md §3n): every close hands the window back — the page restores it as it was — and
        // lays the hidden card out as the card again. Outside the try above, so a failed collapse step can never keep the
        // window full screen. Not remembered: a close is no choice about the next open (noexcept; a no-op on the card).
        _SetFullScreen(false, false, L"close");
        if (restoreFocus && _onClosed)
        {
            try
            {
                _onClosed();
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay closed handler");
            }
        }
    }

    bool AgentTranscriptOverlay::DismissLevelGuide() noexcept
    {
        if (!_open || !_guideFlyout || !_guideOpen)
        {
            return false;
        }
        try
        {
            // Hide starts the close; Closed clears _guideOpen. Keyboard focus goes back to the (i) button,
            // inside the card, so the next Esc reaches the overlay's own handlers and closes it.
            _guideFlyout.Hide();
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: report "nothing was open", so this Esc closes the overlay instead - and
            // Close hides the guide (or the guide closes with its popup's owner).
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay dismiss level guide");
            return false;
        }
    }

    void AgentTranscriptOverlay::ToggleFullScreen(std::wstring_view why) noexcept
    {
        if (!_open)
        {
            return; // a stray F11 after the close, or a click that raced it: nothing to fill the screen with
        }
        // The toggle is the CHOICE (the user's "Remembered, like ↵ Wrap"): remembered for every window's next open.
        _SetFullScreen(!_fullScreen, true, why);
    }

    bool AgentTranscriptOverlay::LeaveFullScreen(std::wstring_view why) noexcept
    {
        if (!_open || !_fullScreen)
        {
            return false; // nothing to step back from: the caller closes the overlay
        }
        // A step back, not a choice: the remembered state stays, so the next open is full screen again while it says so.
        _SetFullScreen(false, false, why);
        return true;
    }

    void AgentTranscriptOverlay::_SetFullScreen(bool on, bool remember, std::wstring_view why) noexcept
    {
        if (_fullScreen == on)
        {
            return; // already there: the page's hook is never called twice the same way
        }
        // The flag FIRST: every later step may fail on its own, and the page and the overlay must agree on the state.
        _fullScreen = on;
        try
        {
            _ApplyFullScreenLayout();
        }
        catch (...)
        {
            // Rule #18. Recovery: the card keeps the size it had; the window still follows the state below, and the next
            // switch lays the card out again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay full screen layout");
        }
        if (_onFullScreenChanged)
        {
            try
            {
                _onFullScreenChanged(on);
            }
            catch (...)
            {
                // Rule #18. Recovery: the transcript still fills (or leaves) the window; only the window's own full screen
                // did not follow.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay full screen handler");
            }
        }
        if (remember)
        {
            _RememberFullScreen(on); // noexcept: a failed write is logged and costs only the remembered state
        }
        try
        {
            ::Agentmaster::LogNav(L"transcript-fullscreen " + ::Agentmaster::ShortId(_source.sessionId) + (on ? L" on (" : L" off (") +
                                  std::wstring{ why } + (remember ? L", remembered)" : L")"));
            _UpdateFullScreenButton();
        }
        catch (...)
        {
            // Rule #18. Recovery: the button keeps its old glyph and tip until the next switch repaints it.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay full screen button");
        }
    }

    void AgentTranscriptOverlay::_SelectTabPosition(size_t position)
    {
        if (position >= _tabViews.size())
        {
            return;
        }
        const int level = _tabViews[position];
        if (level != _current)
        {
            // The view's settings name: a level's ("compact") or a box tab's ("user-only").
            ::Agentmaster::LogNav(L"transcript-level " + ::Agentmaster::ShortId(_source.sessionId) + L" " + ::Agentmaster::TranscriptViewName(level));
        }
        _SelectLevel(level, true);
        // Every pick — the tab already showing included — is the level the next open uses, in any window
        // ("if the user picks Compact, the next transcript opens at Compact"). Another window may have
        // remembered a different level since this overlay opened, so even a re-pick writes.
        _RememberLevel(level);
    }

    int AgentTranscriptOverlay::_RememberedLevel() noexcept
    {
        try
        {
            // A level's name or a box tab's ("custom" / "user-only" / "assistant-only"); -1 for an empty or unknown one.
            const int level = ::Agentmaster::TranscriptViewFromName(::Agentmaster::LoadAppSettings().transcriptOverlayLevel);
            if (level >= 0)
            {
                return level;
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: open at Default — a failed settings read never blocks the overlay.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered level");
        }
        return static_cast<int>(::Agentmaster::TurnsLevel::Default);
    }

    void AgentTranscriptOverlay::_RememberLevel(int level) noexcept
    {
        try
        {
            const std::wstring name{ ::Agentmaster::TranscriptViewName(level) };
            // FRESHEST disk, one field (the ColorPickupFlyout idiom): never write a stale in-memory copy
            // over a cog Save or another window's settings change.
            auto settings = ::Agentmaster::LoadAppSettings();
            if (settings.transcriptOverlayLevel != name)
            {
                settings.transcriptOverlayLevel = name;
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing — the switch already happened; only the remembered level is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember level");
        }
    }

    const std::vector<std::wstring>& AgentTranscriptOverlay::_BoxesOf(int view) const noexcept
    {
        // A level has no boxes: an empty list, the same object for every caller (an empty vector's construction never
        // throws, and a function-local static is built once, thread-safely).
        static const std::vector<std::wstring> kNoBoxes;
        if (!::Agentmaster::IsTranscriptBoxView(view))
        {
            return kNoBoxes;
        }
        return _boxes[static_cast<size_t>(view - ::Agentmaster::kTranscriptFirstBoxView)];
    }

    ::Agentmaster::TurnsOptions AgentTranscriptOverlay::_ViewOptions(int view) const noexcept
    {
        return ::Agentmaster::TranscriptViewOptions(view, _BoxesOf(view));
    }

    void AgentTranscriptOverlay::_SyncBoxesRow()
    {
        if (!_boxesRow)
        {
            return;
        }
        const bool boxTab = ::Agentmaster::IsTranscriptBoxView(_current);
        const auto wanted = boxTab ? Visibility::Visible : Visibility::Collapsed;
        if (_boxesRow.Visibility() != wanted)
        {
            _boxesRow.Visibility(wanted); // a tab switch between two levels never touches the row's layout
        }
        if (!boxTab)
        {
            return;
        }
        const auto& ticked = _BoxesOf(_current);
        for (size_t index = 0; index < _boxChecks.size() && index < std::size(::Agentmaster::kTranscriptViewBoxes); ++index)
        {
            const auto& box = ::Agentmaster::kTranscriptViewBoxes[index];
            const auto& check = _boxChecks[index];
            // The tab's own tick. Set only when it differs (an IsChecked change runs the box's visual-state change); a
            // programmatic change raises Checked / Unchecked, never the Click _ToggleBox listens to.
            const bool on = ::Agentmaster::TranscriptViewTicks(ticked, box.name);
            const auto shown = check.IsChecked();
            if ((shown && shown.Value()) != on)
            {
                check.IsChecked(on);
            }
            // Greyed while it would change nothing - its tick kept, so it comes back as it was the moment it matters again.
            // A Codex session has no turns view (the body says so): every box is greyed there.
            const bool enabled = !_source.codex && ::Agentmaster::TranscriptViewBoxTakesEffect(box, ticked);
            if (check.IsEnabled() != enabled)
            {
                check.IsEnabled(enabled);
            }
        }
    }

    void AgentTranscriptOverlay::_ToggleBox(size_t index)
    {
        const int view = _current;
        if (!_open || !::Agentmaster::IsTranscriptBoxView(view) || index >= _boxChecks.size() || index >= std::size(::Agentmaster::kTranscriptViewBoxes))
        {
            return;
        }
        const auto& box = ::Agentmaster::kTranscriptViewBoxes[index];
        // The CheckBox flipped itself before it raised Click: its state IS the user's choice.
        const auto checked = _boxChecks[index].IsChecked();
        const bool on = checked && checked.Value();
        auto& ticked = _boxes[static_cast<size_t>(view - ::Agentmaster::kTranscriptFirstBoxView)];
        if (::Agentmaster::TranscriptViewTicks(ticked, box.name) == on)
        {
            return; // the tab already says so - nothing to render again
        }
        ticked = ::Agentmaster::TranscriptViewWithBox(std::move(ticked), box.name, on);
        // Every window's next open (settings.json: this tab's list, this one name). Never throws.
        _RememberBox(view, box.name, on);
        // The dependent boxes' grey follows the full call lines' box ("ops").
        _SyncBoxesRow();
        // Render the tab again with its new boxes, the reader kept on the turn at the top of the view. A view that is still
        // loading has no headings yet: a turn jump left pending by the previous click carries over instead.
        auto& shown = _levels[static_cast<size_t>(view)];
        const int turn = shown.pendingTurnJump > 0 ? shown.pendingTurnJump : _TopTurnNumber(shown);
        _ResetView(view);
        _levels[static_cast<size_t>(view)].pendingTurnJump = turn;
        // The same tab again: nothing pending is dropped (the turn jump just set survives), the new view starts its render,
        // and the box keeps keyboard focus (no focusBody) so the next box is one Tab away.
        _SelectLevel(view, false);
    }

    std::array<std::vector<std::wstring>, ::Agentmaster::kTranscriptBoxViewCount> AgentTranscriptOverlay::_RememberedBoxes() noexcept
    {
        std::array<std::vector<std::wstring>, ::Agentmaster::kTranscriptBoxViewCount> boxes{};
        try
        {
            auto settings = ::Agentmaster::LoadAppSettings();
            for (int view = ::Agentmaster::kTranscriptFirstBoxView; view < ::Agentmaster::kTranscriptViewCount; ++view)
            {
                if (auto* list = RememberedBoxesField(settings, view))
                {
                    boxes[static_cast<size_t>(view - ::Agentmaster::kTranscriptFirstBoxView)] = std::move(*list);
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: every box clear (each tab's Minimal side) - a failed settings read never blocks the overlay.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered boxes");
            boxes = {};
        }
        return boxes;
    }

    void AgentTranscriptOverlay::_RememberBox(int view, std::wstring_view name, bool on) noexcept
    {
        try
        {
            // FRESHEST disk, one tab's list, one name (the ColorPickupFlyout idiom, as _RememberLevel): never a stale
            // in-memory copy over a cog Save, another window's ticks or a newer build's names.
            auto settings = ::Agentmaster::LoadAppSettings();
            auto* list = RememberedBoxesField(settings, view);
            if (!list || ::Agentmaster::TranscriptViewTicks(*list, name) == on)
            {
                return; // not a box tab, or the file already says so (another window ticked it too)
            }
            *list = ::Agentmaster::TranscriptViewWithBox(std::move(*list), name, on);
            ::Agentmaster::SaveAppSettings(settings);
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing - the view already changed; only the remembered tick is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember box");
        }
    }

    void AgentTranscriptOverlay::_ResetView(int view) noexcept
    {
        if (view < 0 || view >= static_cast<int>(_levels.size()))
        {
            return;
        }
        auto& stale = _levels[static_cast<size_t>(view)];
        const bool expandAll = stale.expandAll; // the reader's choice, not the text's: kept, as a Refresh keeps it
        // What the body holds for the view: its frame (the Diff tab's grid), else its scroll view.
        FrameworkElement oldFrame{ nullptr };
        if (stale.frame)
        {
            oldFrame = stale.frame;
        }
        else if (stale.scroll)
        {
            oldFrame = stale.scroll;
        }
        // The epoch FIRST: a render still running for the old boxes is dropped when it lands (_ApplyLevelRender).
        ++_viewEpochs[static_cast<size_t>(view)];
        // The highlighter stops coloring the old view (§3o); a chunk already queued is dropped by its epoch.
        _CancelCodeWork(stale);
        stale = LevelView{};
        stale.expandAll = expandAll;
        if (!oldFrame)
        {
            return;
        }
        try
        {
            // Off the screen at once: the new view is made beside it right away (_EnsureLevelView), in the body's one cell.
            oldFrame.Visibility(Visibility::Collapsed);
            if (_dispatcher)
            {
                // Out of the tree LATER, at low priority: a long view's thousands of elements cost their teardown on the UI
                // thread (XAML's event-table walk per element, CLAUDE.md "XAML's event table"), which must not stall the
                // click. Weak both ways: the overlay may close first (its _ReleaseLevels' Clear then took the view out).
                _dispatcher.TryEnqueue(DispatcherQueuePriority::Low, [weak = get_weak(), weakFrame = winrt::make_weak(oldFrame)]() {
                    try
                    {
                        const auto self = weak.get();
                        const auto frame = weakFrame.get();
                        if (!self || !frame || !self->_bodyHost)
                        {
                            return;
                        }
                        uint32_t at = 0;
                        if (self->_bodyHost.Children().IndexOf(frame, at))
                        {
                            self->_bodyHost.Children().RemoveAt(at);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the collapsed view stays in the tree until the overlay's next release.
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay release reset view");
                    }
                });
            }
            else
            {
                uint32_t at = 0;
                if (_bodyHost && _bodyHost.Children().IndexOf(oldFrame, at))
                {
                    _bodyHost.Children().RemoveAt(at);
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the view is reset either way; the old XAML leaves with the overlay's next release.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay reset view");
        }
    }

    int AgentTranscriptOverlay::_TopTurnNumber(LevelView& view) noexcept
    {
        try
        {
            if (!view.scroll || !view.virt || view.model.turns.empty())
            {
                return 0;
            }
            if (view.scroll.VerticalOffset() < kJumpEdgeSlack)
            {
                return 0; // at the top: the new render starts there anyway
            }
            // The item at the top edge, read a few DIPs below it: a heading a jump put at the top sits kSessionJumpGap below
            // the edge and must still count as the turn on top. The view's items sit where its tree says (the virtualized
            // list keeps the spacers to it), so the tree's answer is the reader's line, built or not.
            const size_t top = view.virt->ItemAtTop(kSessionJumpGap + kJumpEdgeSlack);
            if (top == AgentVirtualItems::kNone)
            {
                return 0;
            }
            // The last turn heading at or above that item: model.turns is in item order (and so in rising numbers).
            const auto after = std::upper_bound(view.model.turns.begin(), view.model.turns.end(), top, [](size_t item, const std::pair<int, uint32_t>& entry) {
                return item < entry.second;
            });
            return after == view.model.turns.begin() ? 0 : std::prev(after)->first;
        }
        catch (...)
        {
            // Rule #18. Recovery: no turn - the re-render starts at the top.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay top turn");
        }
        return 0;
    }

    size_t AgentTranscriptOverlay::_TurnItem(const LevelView& view, int number, bool orLater) noexcept
    {
        const auto& turns = view.model.turns;
        if (turns.empty() || number <= 0)
        {
            return AgentVirtualItems::kNone;
        }
        // The turns are in item order and their numbers rise with it (TranscriptTurns numbers them across the conversation).
        const auto at = std::lower_bound(turns.begin(), turns.end(), number, [](const std::pair<int, uint32_t>& entry, int wanted) {
            return entry.first < wanted;
        });
        if (at != turns.end() && (at->first == number || orLater))
        {
            return at->second;
        }
        // No heading of that number (or a later one): a keep-the-turn jump takes the last turn the view has.
        return orLater ? turns.back().second : AgentVirtualItems::kNone;
    }

    void AgentTranscriptOverlay::_JumpToItem(LevelView& view, size_t item) noexcept
    {
        try
        {
            if (!view.virt || item == AgentVirtualItems::kNone)
            {
                return;
            }
            view.virt->JumpToItem(item, kSessionJumpGap);
            // The target's screen now, in this very callback: the jump never shows a blank viewport for a frame.
            _PumpNow();
        }
        catch (...)
        {
            // Rule #18. Recovery: the view stays where it was.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay jump to item");
        }
    }

    void AgentTranscriptOverlay::_JumpToEdge(bool toEnd)
    {
        if (!_open)
        {
            return;
        }
        auto& view = _levels[static_cast<size_t>(_current)];
        if (!view.scroll || !view.virt)
        {
            return;
        }
        // An explicit jump outranks a box click's keep-the-turn jump still waiting for its render: the reader asked for an edge.
        view.pendingTurnJump = 0;
        if (toEnd)
        {
            // The REAL end: the list follows it until the last items are built and measured (their heights are estimates
            // until then), and the next ticks pin the view there.
            view.virt->JumpToEnd();
        }
        else
        {
            view.virt->JumpToTop();
        }
        _PumpNow();
        // The keyboard into the view: Home / End / PageUp go on from here, and the button about to hide keeps no focus.
        view.scroll.Focus(FocusState::Programmatic);
        _UpdateJumpButtons();
    }

    void AgentTranscriptOverlay::_UpdateJumpButtons() noexcept
    {
        try
        {
            bool showTop = false;
            bool showEnd = false;
            if (_open && _current >= 0 && _current < static_cast<int>(_levels.size()))
            {
                const auto& view = _levels[static_cast<size_t>(_current)];
                if (view.scroll)
                {
                    const double offset = view.scroll.VerticalOffset();
                    const double scrollable = view.scroll.ScrollableHeight();
                    showTop = offset > kJumpEdgeSlack;
                    // Not while the view follows its end: each tick would show it, and the next pin hide it again.
                    const bool following = view.virt && view.virt->FollowingEnd();
                    showEnd = !following && scrollable > kJumpEdgeSlack && offset < scrollable - kJumpEdgeSlack;
                }
            }
            // Only what changed: this runs for every ViewChanged / SizeChanged of the view on screen.
            const auto apply = [](const Button& button, bool shown, int8_t& last) {
                const int8_t state = static_cast<int8_t>(shown ? 1 : 0);
                if (!button || last == state)
                {
                    return;
                }
                last = state;
                button.Opacity(shown ? 1.0 : 0.0);
                button.IsHitTestVisible(shown);
                button.IsTabStop(shown);
            };
            apply(_jumpTopButton, showTop, _jumpTopShown);
            apply(_jumpEndButton, showEnd, _jumpEndShown);
        }
        catch (...)
        {
            // Rule #18 (the reporter is throttled). Recovery: the buttons keep their last state until the next update.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay jump buttons");
        }
    }

    void AgentTranscriptOverlay::_CancelFollowEnd(const winrt::Windows::Foundation::IInspectable& scroll) noexcept
    {
        for (auto& view : _levels)
        {
            // Identity: the event's sender is the view's own scroll view (a reset view's old scroll matches no view).
            if (view.scroll && view.scroll == scroll)
            {
                if (view.virt)
                {
                    const bool wasFollowing = view.virt->FollowingEnd();
                    // The reader's own move: no end-follow, no jump still correcting itself toward its target.
                    view.virt->CancelMotion();
                    if (wasFollowing)
                    {
                        _UpdateJumpButtons(); // the ↓ comes back: the reader is above the end now
                    }
                }
                return;
            }
        }
    }

    void AgentTranscriptOverlay::_SelectLevel(int level, bool focusBody)
    {
        // A box click's keep-the-turn jump still waiting on the level being LEFT, its ↓ end-follow and a jump still
        // correcting itself are dropped: each belongs to the moment the reader left, and would scroll the view when they
        // come back to it — away from wherever they are reading by then.
        if (level != _current && _current >= 0 && _current < static_cast<int>(_levels.size()))
        {
            auto& left = _levels[static_cast<size_t>(_current)];
            left.pendingTurnJump = 0;
            if (left.virt)
            {
                left.virt->CancelMotion();
            }
        }
        _current = level;
        _UpdateTabVisuals();
        // The box row follows the tab - shown and filled for a box tab, hidden for a level - before the view is made, so
        // the body is laid out once, under the row's final height.
        _SyncBoxesRow();
        _EnsureLevelView(level);
        for (int i = 0; i < static_cast<int>(_levels.size()); ++i)
        {
            // The view's FRAME is what the body holds: its scroll view, or the Diff tab's grid of the outline and the page.
            const auto& entry = _levels[i];
            FrameworkElement shown{ nullptr };
            if (entry.frame)
            {
                shown = entry.frame;
            }
            else if (entry.scroll)
            {
                shown = entry.scroll;
            }
            if (shown)
            {
                shown.Visibility(i == level ? Visibility::Visible : Visibility::Collapsed);
            }
        }
        auto& view = _levels[level];
        // A view last laid out under the other line-wrap mode — it was hidden when the ↵ toggle was clicked,
        // or another window changed the mode before this open — catches up now that it is visible, keeping
        // its reading position. A new view already has the mode (_EnsureLevelView): a no-op.
        _SyncWrapMode(view);
        if (view.state == LevelState::Idle)
        {
            _StartLoad(level);
        }
        else if (view.state == LevelState::Done)
        {
            _SchedulePump(); // its list builds what its viewport needs again (only the view on screen ticks)
        }
        _UpdateStatus();
        // The jump buttons follow the view on screen: a view kept from before has its own place, a new one none yet.
        _UpdateJumpButtons();
        if (focusBody)
        {
            _FocusBodyDeferred();
        }
    }

    void AgentTranscriptOverlay::_EnsureLevelView(int level)
    {
        auto& view = _levels[level];
        if (view.scroll)
        {
            return;
        }
        // The Diff tab: its frame holds an outline column beside the page, and its build draws cards and chips (§3l).
        const bool diff = ::Agentmaster::IsTranscriptDiffView(level);
        view.isDiff = diff;
        view.content = StackPanel{};
        view.scroll = ScrollViewer{};
        view.scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        // Never a sideways scroll. With line wrap ON the content takes the viewport's width, so every text
        // block WRAPS to it instead of running off to the right; with it OFF the lines keep their length and
        // the part past the right edge is cut off — hidden, since this mode keeps touch and the mouse wheel
        // from panning it into view (ApplyWrapMode has the details).
        view.scroll.HorizontalScrollMode(ScrollMode::Disabled);
        ApplyWrapMode(view.scroll, _wrapLines);
        view.wrapLines = _wrapLines;
        view.codeTheme = _codeTheme; // nothing built yet: every item it builds is drawn in the theme of now (§3o)
        view.scroll.ZoomMode(ZoomMode::Disabled);
        view.scroll.IsTabStop(true); // focusable, so PageUp / PageDown / Home / End / arrows scroll it
        view.scroll.Padding(Thickness{ 24, 14, 24, 18 });
        view.scroll.Content(view.content);
        // The VIRTUALIZED list over the view's items (AgentVirtualItems.h; TRANSCRIPT_PERF.md P1): its content is the scroll
        // content's only child once the render lands (the Loading / Empty placeholder goes above it until then). Its
        // callbacks reach the overlay through `this` - safe: the list is owned by this very view (LevelView::virt) and dies
        // with it, before the overlay - and look the view up by `level` each time, so a view reset by a box click (a new
        // LevelView in the same slot, a new list) is never confused with the old one. Its own XAML handlers hold only a
        // weak pointer to its state.
        view.virt = std::make_unique<AgentVirtualItems>();
        view.content.Children().Append(view.virt->Content());
        {
            AgentVirtualItemsSource source;
            source.count = [this, level]() { return _levels[level].model.items.size(); };
            source.shown = [this, level](size_t item) { return _ItemShown(_levels[level], item); };
            source.estimate = [this, level](size_t item) {
                const auto& v = _levels[level];
                const auto card = _CardOfItem(v, item);
                return ::Agentmaster::EstimateTranscriptItemHeight(v.model, item, v.blocks, v.estimateMetrics, card ? card->open : true);
            };
            source.build = [this, level](size_t item) { return _BuildItem(level, item); };
            source.cost = [this, level](size_t item) { return _ItemCost(_levels[level], item); };
            source.released = [this, level](size_t item) { _ItemReleased(_levels[level], item); };
            source.wake = [this]() { _SchedulePump(); };
            view.virt->Bind(view.scroll, std::move(source));
        }
        // The JUMP buttons follow this view while it is on screen: its offset (ViewChanged - a scroll, a jump, a clamp), its
        // extent (the content's SizeChanged) and its viewport (its own SizeChanged - a window resize, the box row showing).
        // _UpdateJumpButtons reads the CURRENT view and sets only what changed, so a hidden view's events cost a comparison.
        // Every move of the view also asks for a build tick: the items it brings near the viewport get built, the ones it
        // leaves behind released. Each handler reaches the overlay weakly and none captures its own element (a delegate that
        // holds its element keeps it alive - CLAUDE.md "A handler that captures its own element").
        view.scroll.ViewChanged([weak = get_weak(), diff](const winrt::Windows::Foundation::IInspectable&, const ScrollViewerViewChangedEventArgs&) {
            if (const auto self = weak.get())
            {
                self->_UpdateJumpButtons(); // noexcept: contains its own failures
                if (diff)
                {
                    // The Diff outline lights the turn on top of the page as it scrolls (noexcept too).
                    self->_UpdateDiffOutlineHighlight();
                }
                try
                {
                    self->_SchedulePump();
                }
                catch (...)
                {
                    // Rule #18. Recovery: the next view change or measured height asks again.
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay view changed");
                }
            }
        });
        view.scroll.SizeChanged([weak = get_weak(), level](const winrt::Windows::Foundation::IInspectable&, const SizeChangedEventArgs&) {
            if (const auto self = weak.get())
            {
                self->_UpdateJumpButtons();
                // A resize (the window, full screen, the box row): a new column width re-estimates the items not built, a
                // taller viewport needs more of them.
                self->_OnViewResized(level); // noexcept
            }
        });
        view.content.SizeChanged([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const SizeChangedEventArgs&) {
            if (const auto self = weak.get())
            {
                self->_UpdateJumpButtons();
            }
        });
        // The reader moving the view THEMSELF stops a ↓'s end-follow and a jump still correcting itself (the list's motion,
        // AgentVirtualItems::CancelMotion): a wheel turn, a press (the scroll bar, a touch, a link, a text selection) or an
        // upward key. handledEventsToo - the scroll view handles every one of them itself. The list's own ChangeView raises
        // none of these, which is why ViewChanged cannot tell them apart. End does the opposite: the scroll view's own End
        // goes to the ESTIMATED end, so the list follows the real one from there.
        view.scroll.AddHandler(UIElement::PointerWheelChangedEvent(),
                               winrt::box_value(PointerEventHandler{ [weak = get_weak()](const winrt::Windows::Foundation::IInspectable& sender, const PointerRoutedEventArgs&) {
                                   if (const auto self = weak.get())
                                   {
                                       self->_CancelFollowEnd(sender);
                                   }
                               } }),
                               true /* handledEventsToo */);
        view.scroll.AddHandler(UIElement::PointerPressedEvent(),
                               winrt::box_value(PointerEventHandler{ [weak = get_weak()](const winrt::Windows::Foundation::IInspectable& sender, const PointerRoutedEventArgs&) {
                                   if (const auto self = weak.get())
                                   {
                                       self->_CancelFollowEnd(sender);
                                   }
                               } }),
                               true /* handledEventsToo */);
        view.scroll.AddHandler(UIElement::KeyDownEvent(),
                               winrt::box_value(KeyEventHandler{ [weak = get_weak()](const winrt::Windows::Foundation::IInspectable& sender, const KeyRoutedEventArgs& e) {
                                   try
                                   {
                                       const auto key = e.Key();
                                       const auto self = weak.get();
                                       if (!self)
                                       {
                                           return;
                                       }
                                       if (key == VirtualKey::End)
                                       {
                                           // The scroll view went to the end of the EXTENT, whose unbuilt part is estimated:
                                           // follow the real end until the last items are built and measured.
                                           for (auto& candidate : self->_levels)
                                           {
                                               if (candidate.scroll && candidate.scroll == sender && candidate.virt)
                                               {
                                                   candidate.virt->JumpToEnd();
                                                   self->_SchedulePump();
                                                   break;
                                               }
                                           }
                                           return;
                                       }
                                       // Only a key that moves the view UP leaves the end; Down and PageDown keep following it.
                                       if (key != VirtualKey::Up && key != VirtualKey::PageUp && key != VirtualKey::Home && key != VirtualKey::GamepadDPadUp)
                                       {
                                           return;
                                       }
                                       self->_CancelFollowEnd(sender);
                                   }
                                   catch (...)
                                   {
                                       // Rule #18. Recovery: the end-follow goes on until the end is built (or stays off).
                                       ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay follow key");
                                   }
                               } }),
                               true /* handledEventsToo */);
        if (!diff)
        {
            view.frame = view.scroll;
            _bodyHost.Children().Append(view.scroll);
            return;
        }
        // The Diff tab's frame (the user's "Outline + long page"): [outline | hairline | the page]. The outline scrolls on
        // its own - it never sideways (its entries trim) - and is filled when the render lands (_BuildDiffOutline).
        Grid frame;
        for (const auto width : { GridLength{ kDiffOutlineWidth, GridUnitType::Pixel }, GridLength{ 1, GridUnitType::Pixel }, GridLength{ 1, GridUnitType::Star } })
        {
            ColumnDefinition column;
            column.Width(width);
            frame.ColumnDefinitions().Append(column);
        }
        // The outline's column is the one the splitter drags (its width: the remembered one, applied once the frame is built).
        view.outlineColumn = frame.ColumnDefinitions().GetAt(0);
        // The outline column: a FIXED header - the list's words and, at its right end, the TEMP button (the sixteenth ask:
        // "Add a toggle for showing/hiding temp files, through temp button") - over the list's own scroll view, so the button
        // never scrolls away with the entries.
        Grid side;
        {
            RowDefinition headRow;
            headRow.Height(GridLength{ 0, GridUnitType::Auto });
            RowDefinition listRow;
            listRow.Height(GridLength{ 1, GridUnitType::Star });
            side.RowDefinitions().Append(headRow);
            side.RowDefinitions().Append(listRow);
        }
        Grid header;
        // Where the words sat when they were the list's first line (its 8 DIP padding + their 6 DIP margin; 10 from the top).
        header.Margin(Thickness{ 14, 10, 8, 6 });
        {
            // [the words | temp | sync]: the two buttons keep their size, the words wrap into what is left.
            ColumnDefinition wordsColumn;
            wordsColumn.Width(GridLength{ 1, GridUnitType::Star });
            ColumnDefinition buttonColumn;
            buttonColumn.Width(GridLength{ 0, GridUnitType::Auto });
            ColumnDefinition syncColumn;
            syncColumn.Width(GridLength{ 0, GridUnitType::Auto });
            header.ColumnDefinitions().Append(wordsColumn);
            header.ColumnDefinitions().Append(buttonColumn);
            header.ColumnDefinitions().Append(syncColumn);
        }
        view.outlineTitle = TextBlock{};
        view.outlineTitle.Text(L"CHANGED FILES BY TURN");
        view.outlineTitle.FontSize(11);
        view.outlineTitle.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        view.outlineTitle.Foreground(_dimBrush);
        view.outlineTitle.TextWrapping(TextWrapping::Wrap); // "No turn changed a file with …" takes two lines
        view.outlineTitle.VerticalAlignment(VerticalAlignment::Center);
        Grid::SetColumn(view.outlineTitle, 0);
        header.Children().Append(view.outlineTitle);
        // The TEMP button: the word "temp" on a face that is tinted while temporary files show (the ↵ toggle's ON look) and
        // a hairline frame while they are hidden. The face is a CHILDLESS rounded Border under the word in one Grid cell (a
        // rounded element with children is a composition node every frame walks - CLAUDE.md), and neither takes hits: the
        // button is the only target (the badge's mkIconBtn lesson).
        view.diffTempLabel = TextBlock{};
        view.diffTempLabel.Text(L"temp");
        view.diffTempLabel.FontFamily(_monoFont); // the cards name temporary files "temp/..." in the code font: the same word
        view.diffTempLabel.FontSize(11);
        view.diffTempLabel.Margin(Thickness{ 7, 1, 7, 2 });
        view.diffTempLabel.VerticalAlignment(VerticalAlignment::Center);
        view.diffTempLabel.IsHitTestVisible(false);
        view.diffTempFace = Border{};
        view.diffTempFace.BorderThickness(Thickness{ 1, 1, 1, 1 }); // always 1 px: a flip only recolors it, so nothing moves
        view.diffTempFace.CornerRadius(CornerRadius{ 4, 4, 4, 4 });
        view.diffTempFace.IsHitTestVisible(false);
        Grid tempFaceCell;
        tempFaceCell.Children().Append(view.diffTempFace);
        tempFaceCell.Children().Append(view.diffTempLabel);
        view.diffTempButton = Button{};
        view.diffTempButton.Background(_transparentBrush); // transparent (not null): hit-testable, the template still shows hover
        view.diffTempButton.BorderThickness(Thickness{ 0, 0, 0, 0 });
        view.diffTempButton.Padding(Thickness{ 0, 0, 0, 0 }); // the word's margin is the padding (the face spans the cell)
        view.diffTempButton.MinWidth(0);
        view.diffTempButton.MinHeight(0);
        view.diffTempButton.Margin(Thickness{ 8, 0, 0, 0 });
        view.diffTempButton.VerticalAlignment(VerticalAlignment::Center);
        view.diffTempButton.Content(tempFaceCell);
        // Always in its place (the user's "also other toggle icons please", TRANSCRIPT_OVERLAY.md §3p): DIMMED until a render
        // with temporary files lands, and on a page that has none (_UpdateDiffTempButton) - never collapsed, so the outline's
        // header looks the same on every Diff page.
        view.diffTempButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weak.get())
            {
                // Dimmed (no temporary file on the page): nothing to show or hide, so the click changes nothing - not even the
                // remembered choice, which the pages that do have temporary files follow.
                if (self->_levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)].diffTempItems.empty())
                {
                    return;
                }
                // noexcept: every step is contained and logged inside; a Click handler must never let a throw escape.
                self->_SetDiffShowTemp(!self->_diffShowTemp, true, L"button");
            }
        });
        Grid::SetColumn(view.diffTempButton, 1);
        header.Children().Append(view.diffTempButton);
        // The SYNC button (the sixteenth ask's second change: "have a button on top right that is checked by default"; the
        // user's pick "Outline header, right"): the Segoe Fluent Sync glyph on the same kind of childless rounded face as
        // temp, tinted while the outline follows the page. Always in its place on the Diff tab; DIMMED - a click doing
        // nothing - while the outline shows no turn to follow (§3p, the user's "also other toggle icons please").
        view.diffSyncGlyph = FontIcon{};
        view.diffSyncGlyph.FontFamily(winrt::Windows::UI::Xaml::Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        view.diffSyncGlyph.Glyph(kDiffSyncGlyph);
        view.diffSyncGlyph.FontSize(12);
        view.diffSyncGlyph.Margin(Thickness{ 6, 3, 6, 3 });
        view.diffSyncGlyph.VerticalAlignment(VerticalAlignment::Center);
        view.diffSyncGlyph.IsHitTestVisible(false);
        view.diffSyncFace = Border{};
        view.diffSyncFace.BorderThickness(Thickness{ 1, 1, 1, 1 }); // always 1 px: a flip only recolors it
        view.diffSyncFace.CornerRadius(CornerRadius{ 4, 4, 4, 4 });
        view.diffSyncFace.IsHitTestVisible(false);
        Grid syncFaceCell;
        syncFaceCell.Children().Append(view.diffSyncFace);
        syncFaceCell.Children().Append(view.diffSyncGlyph);
        view.diffSyncButton = Button{};
        view.diffSyncButton.Background(_transparentBrush); // transparent (not null): hit-testable, the template still shows hover
        view.diffSyncButton.BorderThickness(Thickness{ 0, 0, 0, 0 });
        view.diffSyncButton.Padding(Thickness{ 0, 0, 0, 0 });
        view.diffSyncButton.MinWidth(0);
        view.diffSyncButton.MinHeight(0);
        view.diffSyncButton.Margin(Thickness{ 4, 0, 0, 0 });
        view.diffSyncButton.VerticalAlignment(VerticalAlignment::Center);
        view.diffSyncButton.Content(syncFaceCell);
        view.diffSyncButton.Click([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            if (const auto self = weak.get())
            {
                // Dimmed (the outline shows no turn to follow): the click changes nothing - not even the remembered choice,
                // which the pages that do have turns in their outline follow. (noexcept: contains its own failures.)
                if (!_DiffOutlineFollowable(self->_levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)]))
                {
                    return;
                }
                // noexcept: every step is contained and logged inside; a Click handler must never let a throw escape.
                self->_SetDiffSyncOutline(!self->_diffSyncOutline, true, L"button");
            }
        });
        Grid::SetColumn(view.diffSyncButton, 2);
        header.Children().Append(view.diffSyncButton);
        Grid::SetRow(header, 0);
        side.Children().Append(header);
        view.outline = StackPanel{};
        view.outline.Padding(Thickness{ 8, 0, 8, 14 }); // the header above carries the top air
        view.outlineScroll = ScrollViewer{};
        view.outlineScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        view.outlineScroll.HorizontalScrollMode(ScrollMode::Disabled);
        view.outlineScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        view.outlineScroll.ZoomMode(ZoomMode::Disabled);
        view.outlineScroll.IsTabStop(false); // its entries are the stops; the column itself is no place to rest
        view.outlineScroll.Content(view.outline);
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(view.outlineScroll, winrt::hstring{ L"Turns that changed files" });
        Grid::SetRow(view.outlineScroll, 1);
        side.Children().Append(view.outlineScroll);
        Grid::SetColumn(side, 0);
        frame.Children().Append(side);
        view.diffHideTemp = !_diffShowTemp;
        _UpdateDiffTempButton(view); // its look for the state now (collapsed: no render yet)
        Border rule; // childless: no composition node
        rule.Background(_diff.outlineRule);
        Grid::SetColumn(rule, 1);
        frame.Children().Append(rule);
        view.outlineRule = rule; // lit while the splitter over it is hovered or dragged
        Grid::SetColumn(view.scroll, 2);
        frame.Children().Append(view.scroll);
        // The SPLITTER (the user's "The vertical line splitting between left and right size should be resizable with drag and
        // drop"): a near-invisible, hit-testable strip over the 1 px hairline, 9 DIPs wide - its negative margins widen its
        // slot past the hairline's column, mostly over the page's left padding (24 DIPs of nothing), so it never covers the
        // outline's scroll bar. Childless (no composition node), and LAST, so it is above both neighbors for hit testing.
        view.outlineSplitter = Border{};
        view.outlineSplitter.Background(SolidColorBrush{ ColorHelper::FromArgb(0x01, 0x80, 0x80, 0x80) }); // ~invisible, yet hit-testable
        view.outlineSplitter.Margin(Thickness{ -1, 0, -7, 0 }); // [-1, 8) around the hairline at [0, 1): one DIP over the outline
        view.outlineSplitter.Width(9);
        view.outlineSplitter.HorizontalAlignment(HorizontalAlignment::Left);
        view.outlineSplitter.VerticalAlignment(VerticalAlignment::Stretch);
        AgentSetTip(view.outlineSplitter, winrt::hstring{ kDiffSplitterTip });
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(view.outlineSplitter, winrt::hstring{ L"Resize the outline" });
        Grid::SetColumn(view.outlineSplitter, 1);
        frame.Children().Append(view.outlineSplitter);
        _WireDiffOutlineSplitter(view);
        // A narrower window may leave a dragged outline wider than the body allows (kDiffOutlineMaxShare): the width is
        // clamped again after each size change of the frame - one tick LATER (a layout-driven handler must not change the
        // layout it is reporting: CLAUDE.md "mutating synchronously inside a layout-driven handler").
        frame.SizeChanged([weak = get_weak()](const winrt::Windows::Foundation::IInspectable&, const SizeChangedEventArgs&) {
            try
            {
                const auto self = weak.get();
                if (!self || !self->_dispatcher)
                {
                    return;
                }
                self->_dispatcher.TryEnqueue(DispatcherQueuePriority::Low, [weak = self->get_weak()]() {
                    try
                    {
                        if (const auto later = weak.get())
                        {
                            later->_ApplyDiffOutlineWidth(later->_levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)]);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the outline keeps its width until the next resize or drag.
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline width (resize)");
                    }
                });
            }
            catch (...)
            {
                // Rule #18. Recovery: the outline keeps its width until the next resize or drag.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff frame resized");
            }
        });
        view.frame = frame;
        _bodyHost.Children().Append(frame);
        _ApplyDiffOutlineWidth(view); // the width last dragged in any window (the frame's own width is not known yet: capped)
        _UpdateDiffSyncButton(view);
    }

    void AgentTranscriptOverlay::_SetLevelMessage(int level, const std::wstring& text)
    {
        auto& view = _levels[level];
        view.message = text;
        if (!view.content)
        {
            return;
        }
        if (!view.messageText)
        {
            view.messageText = TextBlock{};
            view.messageText.FontSize(13);
            view.messageText.Foreground(_dimBrush);
            view.messageText.TextWrapping(TextWrapping::Wrap);
            view.messageText.Margin(Thickness{ 0, 6, 0, 0 });
            view.content.Children().InsertAt(0, view.messageText);
        }
        view.messageText.Text(winrt::hstring{ text });
    }

    void AgentTranscriptOverlay::_StartLoad(int level)
    {
        auto& view = _levels[level];
        view.state = LevelState::Loading;
        _SetLevelMessage(level, L"Rendering the transcript\x2026");
        // The open's ONE loaded transcript (P5): the slot is made by the open's first render and shared by every later one
        // (each view's render then loads only when the slot holds nothing yet, another file, or a file that changed).
        if (!_load)
        {
            _load = std::make_shared<TranscriptLoad>();
        }
        // The view's options are taken NOW, on the UI thread (a box tab's ticks live here), and travel with the render, as
        // does the view's epoch: a box click while it runs re-renders the view, and this result must then be dropped. So does
        // the chain button's state (§3p): a click while it runs re-renders the view (_RerenderForChain bumps its epoch).
        _LoadLevelAsync(get_weak(), _dispatcher, _source, level, _generation, _viewEpochs[static_cast<size_t>(level)], _ViewOptions(level), !_showChain, _load);
    }

    winrt::fire_and_forget AgentTranscriptOverlay::_LoadLevelAsync(winrt::weak_ref<AgentTranscriptOverlay> weak,
                                                                   DispatcherQueue dispatcher,
                                                                   TranscriptOverlaySource source,
                                                                   int level,
                                                                   uint64_t generation,
                                                                   uint64_t epoch,
                                                                   ::Agentmaster::TurnsOptions options,
                                                                   bool currentSessionOnly,
                                                                   std::shared_ptr<TranscriptLoad> load)
    {
        // Every parameter is BY VALUE: the coroutine outlives the call that started it. It holds NO
        // strong reference to the overlay while on the pool thread — only `weak` — so the overlay (and
        // the page that owns it) can never be destroyed here, off its UI thread. `load` keeps the open's
        // loaded transcript alive while this render reads it; when the overlay dropped it meanwhile (a close),
        // this frame's end releases it here, on the pool thread.
        try
        {
            co_await winrt::resume_background(); // reads + renders the transcript: never on the UI thread
            auto render = std::make_shared<LevelRender>();
            const auto started = std::chrono::steady_clock::now();
            _RenderLevel(source, level, options, currentSessionOnly, load.get(), *render);
            render->elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            const bool queued = dispatcher && dispatcher.TryEnqueue([weak, render, level, generation, epoch]() {
                // A throw escaping a DispatcherQueue handler is reported against the UI thread: contain it.
                try
                {
                    if (const auto self = weak.get())
                    {
                        self->_ApplyLevelRender(level, generation, epoch, std::move(*render));
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay apply render");
                }
            });
            if (!queued)
            {
                // No dispatcher, or it refused: the window closed while the transcript was rendering.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[transcript] " + ::Agentmaster::ShortId(source.sessionId) +
                                                                L" show: the window closed before the render finished\n");
            }
        }
        catch (...)
        {
            // Rule #18 — and the terminate-net every fire_and_forget needs (an escape IS winrt::terminate()).
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_LoadLevelAsync");
        }
    }

    void AgentTranscriptOverlay::_RenderLevel(const TranscriptOverlaySource& source,
                                              int level,
                                              const ::Agentmaster::TurnsOptions& options,
                                              bool currentSessionOnly,
                                              TranscriptLoad* load,
                                              LevelRender& out) noexcept
    {
        try
        {
            out.currentSessionOnly = currentSessionOnly;
            const bool boxTab = ::Agentmaster::IsTranscriptBoxView(level);
            const bool diffTab = ::Agentmaster::IsTranscriptDiffView(level);
            // The level a Codex rollout is read at (a box tab and the Diff tab never read one: below).
            const auto turnsLevel = static_cast<::Agentmaster::TurnsLevel>(std::clamp(level, 0, ::Agentmaster::kTurnsLevelCount - 1));
            if (source.codex && boxTab)
            {
                // A box tab builds on Claude's turns view (sides, boxes), which a Codex rollout does not have - its levels read
                // its plain conversation instead. Say so rather than show a level's text under a tab that promises a side.
                out.message = L"Custom, User Only and Assistant Only need Claude's turns view, which a Codex session does not have - "
                              L"its Minimal and Compact tabs show each of your messages with its final reply, Default, Full and Max the whole conversation.";
                return;
            }
            if (source.codex && diffTab)
            {
                // The Diff tab reads Claude Code's own record of each edit (its hunks), which a Codex rollout does not keep.
                out.message = L"Diff needs Claude Code's record of each edit, which a Codex session does not have - "
                              L"its Default, Full and Max tabs show the whole conversation, its patches included.";
                return;
            }
            if (source.codex)
            {
                if (!source.codexRolloutId.empty())
                {
                    out.path = ::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), source.codexRolloutId);
                }
            }
            else if (!source.sessionId.empty())
            {
                // The session's own transcript, else — for a fork with no messages yet — the one it was
                // forked from (the fork holds that conversation until its first message writes its own).
                auto display = ::Agentmaster::ResolveClaudeDisplayTranscript(source.sessionId, source.forkParentId);
                out.path = std::move(display.path);
                out.forkSourceId = std::move(display.forkSourceId);
            }
            if (out.path.empty())
            {
                out.message = source.codex ?
                                  L"Nothing to show yet - this Codex session has not been prompted, so it has no rollout." :
                                  L"Nothing to show yet - this session has not been prompted, so it has no transcript.";
                return;
            }
            // The SAME text the Copy menu's level copies (CopyTranscriptTurnsAsync): the turns view for
            // Claude; for a Codex rollout the brief (Minimal / Compact) or the whole conversation. A box tab is the
            // turns view under the options its boxes and its sides make (TranscriptViewOptions, taken on the UI thread).
            // With the chain button unchecked (§3p) every Claude view prints the CURRENT session alone - its own heading, its
            // turns keeping their numbers (TurnsSelection::currentSessionOnly); checked, the selection is the default one and
            // the text is exactly what it was before the button existed. Either way the render's facts tell the button whether
            // the conversation has a chain to hide (chainFacts, read below).
            ::Agentmaster::TurnsSelection select;
            select.currentSessionOnly = currentSessionOnly;
            ::Agentmaster::TurnsRenderFacts chainFacts;
            bool factsRead = false; // a Claude render ran (whatever it found): only then do chainFacts describe the conversation
            std::wstring text;
            if (source.codex)
            {
                const bool brief = turnsLevel == ::Agentmaster::TurnsLevel::Minimal || turnsLevel == ::Agentmaster::TurnsLevel::Compact;
                text = brief ? ::Agentmaster::ReadConversationFollowupText(out.path, true, 0 /* whole file */) :
                               ::Agentmaster::ReadConversationText(out.path, true, 0 /* whole file */);
            }
            else if (load != nullptr)
            {
                // ONE parse per open (TRANSCRIPT_PERF.md P5): the open's loaded transcript - made by the first view rendered,
                // or made again here when this is another file or the file changed since - rendered at this view. The same
                // text as the file renders below (TestTranscriptTurnsLoaded holds the two equal); null = unreadable, which
                // leaves `text` empty like a failed file render.
                const auto loaded = _TakeLoadedTranscript(*load, out.path, out.loadNote);
                if (loaded && diffTab)
                {
                    // The Diff tab's own document; its options are its own (Minimal + agents), so `options` is not read. The
                    // selection is (the chain button reaches the Diff tab too).
                    const auto rendered = ::Agentmaster::RenderTranscriptDiffLoaded(*loaded, /*utc*/ false, select, &chainFacts);
                    factsRead = rendered.has_value();
                    text = rendered.value_or(std::wstring{});
                }
                else if (loaded)
                {
                    const auto rendered = ::Agentmaster::RenderTranscriptTurnsLoaded(*loaded, options, /*utc*/ false, select, &chainFacts);
                    factsRead = rendered.has_value();
                    text = rendered.value_or(std::wstring{});
                }
            }
            else if (diffTab)
            {
                // No open to share a load with (never from _LoadLevelAsync, which always passes the open's slot): the file.
                // The Diff tab's own document (TranscriptTurns.h): Minimal's turns with each turn's Bash reasons and the net
                // change to every file it touched, as ```diff blocks the build draws as cards. Its options are its own
                // (Minimal + agents), so `options` is not read.
                const auto rendered = ::Agentmaster::RenderTranscriptDiffFile(out.path, /*utc*/ false, {}, select, &chainFacts);
                factsRead = rendered.has_value();
                text = rendered.value_or(std::wstring{});
            }
            else
            {
                const auto rendered = ::Agentmaster::RenderTranscriptTurnsFileSelected(out.path, options, select, /*utc*/ false, &chainFacts);
                factsRead = rendered.has_value();
                text = rendered.value_or(std::wstring{});
            }
            if (factsRead)
            {
                // What the chain button and the status need (TurnsRenderFacts): whether there is a chain, and how long it is.
                out.chainKnown = true;
                out.chained = chainFacts.chained;
                out.chainSessions = chainFacts.chainSessions;
                if (currentSessionOnly && chainFacts.chainSessions >= 2 && chainFacts.shownTurns.empty())
                {
                    // The current session alone printed no entry on this tab (it has no turn of its own yet, or the tab's side
                    // leaves its turns empty): say why instead of a bare "nothing to show", and how to see the rest.
                    out.message = L"Nothing to show from this session alone on this tab (" + EarlierSessionsWords(chainFacts.chainSessions - 1) +
                                  L" before it hidden). The chain button, left of \x21B5, shows the whole chain.";
                    return;
                }
            }
            if (text.empty())
            {
                out.message = boxTab  ? L"Nothing to show - the transcript could not be read, or it holds nothing for this tab." :
                              diffTab ? L"Nothing to show - the transcript could not be read, or it holds no turns yet." :
                                        L"Nothing to show - the transcript could not be read, or it holds no messages at this level.";
                return;
            }
            if (!out.forkSourceId.empty())
            {
                // The fork's turns are its SOURCE's: say so above them. Prepended to the text itself (not
                // drawn beside it) so the header's Copy copies exactly what Copy ▸ Transcript copies for
                // this fork (CopyTranscriptTurnsAsync prepends the same note).
                text.insert(0, ::Agentmaster::ForkSourceTranscriptNote(out.forkSourceId));
            }
            out.lines = 1 + static_cast<size_t>(std::count(text.begin(), text.end(), L'\n'));
            std::wstring_view toParse{ text };
            if (toParse.size() > kMaxMarkdownChars)
            {
                // Cut at a line boundary so the last parsed line isn't half a construct.
                const auto cut = toParse.rfind(L'\n', kMaxMarkdownChars);
                toParse = toParse.substr(0, cut == std::wstring_view::npos ? kMaxMarkdownChars : cut);
                out.truncated = true;
            }
            ::Agentmaster::MdParseOptions parseOptions; // (not `options`: that is the render's, a parameter)
            parseOptions.maxBlocks = kMaxBlocks;
            parseOptions.maxBlockChars = kMaxBlockChars;
            // GitHub-style pipe tables become Table blocks (drawn by _BuildTable) instead of paragraphs of '|' lines -
            // Claude writes its comparisons that way, and cmark alone is CommonMark only.
            parseOptions.tables = true;
            auto parsed = ::Agentmaster::ParseMarkdownBlocks(toParse, parseOptions);
            out.blocks = std::move(parsed.blocks);
            out.truncated = out.truncated || parsed.truncatedBlocks;
            out.failed = parsed.failed;
            out.markdown = std::move(text); // after the parse — `toParse` viewed it
            // The tool-call lists the build folds (here, off the UI thread, with the parse: one linear pass
            // over the blocks, and the UI thread then only follows the indices). Only where the FULL call lines
            // show (options.ops: among the levels exactly Default, Full and Max; a box tab with "Tool calls with
            // outcome" ticked): Compact's lists hold its calls' REASON lines (transcript_turns v10) - the very thing
            // that level exists to show at a glance, so folding them would hide its point - and Minimal has no lists
            // at all. A Codex rollout has no speaker headers, so nothing would fold there anyway.
            if (options.ops)
            {
                out.areas = ::Agentmaster::MdFindToolAreas(out.blocks);
            }
            // The Session chain list and the session headings its links point to (one more linear pass;
            // an ordinary one-session transcript yields an empty chain).
            out.chain = ::Agentmaster::MdFindSessionChain(out.blocks);
            if (diffTab)
            {
                // The outline column and the status words, read here off the UI thread like the areas and the chain.
                _ScanDiffOutline(out.blocks, out);
            }
            // The ITEMS (AgentMaster/TranscriptItems.h; TRANSCRIPT_PERF.md P1): the old sequential build's walk made once,
            // here, so the UI thread's virtualized view can build any item alone, in any order; a cut or failed view ends with
            // its closing note. And the Diff tab's card models: every diff parsed here, never on the UI thread.
            out.model = ::Agentmaster::BuildTranscriptItems(out.blocks, out.areas, out.chain, diffTab, out.truncated || out.failed);
            if (diffTab)
            {
                _PrepareDiffCards(out.blocks, out.model, out.diffCards);
                // The temporary files' items and the headings' shares of them (the temp button), read here too.
                _ScanDiffItems(out.blocks, out.model, out.diffCards, out);
            }
            // Every view's code to highlight (§3o: the user's "Diff cards + every code block"), collected here off the UI
            // thread with the items; the highlighter thread gets it when the render lands (_SubmitCodeHighlights).
            _CollectCodeJobs(out.blocks, out.model, out.diffCards, out);
            if (out.blocks.empty())
            {
                // A failed parse already logged its exception (ParseMarkdownBlocks, Rule #18) — say so
                // instead of claiming the level is empty. A box tab can be empty for real: User Only of a
                // conversation whose every turn a teammate started, with no box adding anything.
                out.message = out.failed ? L"The transcript could not be rendered (the details are in hooks.log)." :
                              boxTab     ? L"Nothing to show on this tab - the boxes above can add more." :
                              diffTab    ? L"Nothing to show on this tab." :
                                           L"Nothing to show at this level.";
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: whatever was produced, plus a message saying the render failed.
            out.failed = true;
            if (out.message.empty() && out.blocks.empty())
            {
                out.message = L"The transcript could not be rendered (the details are in hooks.log).";
            }
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_RenderLevel");
        }
    }

    std::shared_ptr<const ::Agentmaster::LoadedTranscript> AgentTranscriptOverlay::_TakeLoadedTranscript(TranscriptLoad& load, const std::wstring& path, std::wstring& note) noexcept
    {
        try
        {
            // ONE render at a time looks at the slot: a render that comes while another one loads waits here for that load
            // (its pool thread blocked, never the UI thread) and then reuses it - two views clicked in a row parse once.
            std::lock_guard<std::mutex> guard{ load.lock };
            // The file as this render finds it, read under the lock and before any load (P5's freshness rule: a line
            // written after this read makes the NEXT render load again).
            uint64_t size = 0;
            int64_t writeTime = 0;
            const bool stamped = ReadTranscriptStamp(path, size, writeTime);
            if (load.loaded && stamped && load.path == path && load.size == size && load.writeTime == writeTime)
            {
                note = L" (the open's load reused)";
                return load.loaded;
            }
            // Nothing loaded yet (the open's first render, or the last load failed), another file (a fork's first message
            // gave it its own transcript), or the file changed (a live session wrote more): load. The old load goes FIRST,
            // so two parsed copies of a huge transcript never coexist on its account - freed here, on this pool thread,
            // unless a render still running holds it (it is freed when that render ends).
            const wchar_t* why = !load.loaded ? L"" : (load.path != path ? L": another file" : L": the file changed");
            load.loaded.reset();
            const auto started = std::chrono::steady_clock::now();
            load.loaded = ::Agentmaster::LoadTranscriptForRender(path);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            load.path = path;
            // An unstamped file (it vanished between the stamp and the read) records nothing to compare: the next render
            // finds no match and loads again.
            load.size = stamped ? size : 0;
            load.writeTime = stamped ? writeTime : 0;
            note = (load.loaded ? L" (the transcript loaded in " + std::to_wstring(ms) + L"ms" : std::wstring{ L" (the transcript could not be loaded" }) + why + L")";
            return load.loaded;
        }
        catch (...)
        {
            // Rule #18. Recovery: no load - the view says the transcript could not be read; the next render tries again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_TakeLoadedTranscript");
            return nullptr;
        }
    }

    void AgentTranscriptOverlay::_DropTranscriptLoad() noexcept
    {
        if (!_load)
        {
            return;
        }
        try
        {
            // Moved into the release: `_load` is null from here on, so the next render of an open makes a new slot.
            _ReleaseTranscriptLoadAsync(std::move(_load));
        }
        catch (...)
        {
            // Rule #18 (the coroutine's frame could not be allocated). Recovery: the reference was already moved into the
            // call's argument and went with it, on this thread - one slow release instead of a lost one.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_DropTranscriptLoad");
        }
        _load = nullptr; // a moved-from shared_ptr is empty already; said here so no path can keep it
    }

    winrt::fire_and_forget AgentTranscriptOverlay::_ReleaseTranscriptLoadAsync(std::shared_ptr<TranscriptLoad> load)
    {
        try
        {
            co_await winrt::resume_background();
            // The overlay's reference ends here, on the pool thread: the last one frees the parsed transcript now; a render
            // still running holds its own and frees it when it ends (on its own pool thread).
            load.reset();
        }
        catch (...)
        {
            // Rule #18 - and the terminate-net every fire_and_forget needs. Recovery: the reference goes with this frame,
            // wherever it ends.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_ReleaseTranscriptLoadAsync");
        }
    }

    void AgentTranscriptOverlay::_ApplyLevelRender(int level, uint64_t generation, uint64_t epoch, LevelRender&& render)
    {
        if (generation != _generation || !_open || level < 0 || level >= static_cast<int>(_levels.size()))
        {
            return; // retargeted, refreshed or closed since this render started: it describes nothing on screen
        }
        if (epoch != _viewEpochs[static_cast<size_t>(level)])
        {
            return; // a box click re-rendered this one view since: the result shows the OLD boxes
        }
        auto& view = _levels[level];
        if (view.state != LevelState::Loading)
        {
            return;
        }
        view.markdown = std::move(render.markdown);
        view.renderMs = render.elapsedMs;
        view.lines = render.lines;
        view.truncated = render.truncated;
        view.failed = render.failed;
        view.diffSummary = std::move(render.diffSummary); // the Diff tab's status words ("" for every other view)
        // Its temporary files (TRANSCRIPT_OVERLAY.md §3l "Temp files"): the words without them, how many there are, and the
        // temp button's state the new items are laid out for - set BEFORE the outline is built and the list estimated.
        view.diffSummaryNoTemp = std::move(render.diffSummaryNoTemp);
        view.diffTempFiles = render.diffTempFiles;
        view.diffHideTemp = !_diffShowTemp;
        // The session chain (TRANSCRIPT_OVERLAY.md §3p): how many earlier sessions this render left out (the status words), and
        // - from any render that read the conversation - what the open knows about its chain, which the chain button shows
        // (dimmed without one). The latest render wins: a Refresh may find a chain the first open did not have (a fork's first
        // message gives it a transcript of its own, chained to its source).
        view.chainHidden = render.chainKnown && render.currentSessionOnly && render.chainSessions >= 2 ? render.chainSessions - 1 : 0;
        if (render.chainKnown)
        {
            _chainKnown = render.chained ? ChainKnowledge::Chained : ChainKnowledge::None;
            _chainSessions = render.chainSessions;
            try
            {
                _UpdateChainButton();
            }
            catch (...)
            {
                // Rule #18. Recovery: the button keeps its last look; a click still acts by the knowledge just recorded.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay chain button (render)");
            }
        }
        // The view's settings name ("compact", "user-only"); a box tab also names the boxes it was rendered with, so a
        // report about a box tab's text can be read back in hooks.log ("boxes=ops,narration", "boxes=none").
        std::wstring viewName{ ::Agentmaster::TranscriptViewName(level) };
        if (::Agentmaster::IsTranscriptBoxView(level))
        {
            std::wstring names;
            for (const auto& name : _BoxesOf(level))
            {
                names += (names.empty() ? L"" : L",") + name;
            }
            viewName += L" boxes=" + (names.empty() ? std::wstring{ L"none" } : names);
        }
        // A render of the current session alone says so (and how many sessions it left out), so a report about a view that
        // "starts at Turn 12" can be read back in hooks.log.
        if (view.chainHidden > 0)
        {
            viewName += L" this-session-only (" + EarlierSessionsWords(view.chainHidden) + L" hidden)";
        }
        const std::wstring head = L"[transcript] " + ::Agentmaster::ShortId(_source.sessionId) + L" show " + viewName + L": ";
        if (render.blocks.empty())
        {
            view.state = LevelState::Empty;
            // Nothing will be built: a box click's keep-the-turn jump has no turn to land on.
            view.pendingTurnJump = 0;
            if (view.isDiff)
            {
                // The Diff tab's outline column still says why it lists nothing (never a blank column beside the message).
                try
                {
                    _BuildDiffOutline(view, {});
                    _UpdateDiffTempButton(view); // no temporary file: the button dims in place (§3p)
                    _UpdateDiffSyncButton(view); // no turn to follow: the sync button dims too
                }
                catch (...)
                {
                    // Rule #18. Recovery: the column stays blank; the page's message says what happened.
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline (empty)");
                }
            }
            _SetLevelMessage(level, render.message.empty() ? std::wstring{ L"Nothing to show at this level." } : render.message);
            ::Agentmaster::AppendStateLog(L"hooks.log", head + L"nothing to show (" + view.message + L")" + render.loadNote +
                                                            (render.path.empty() ? std::wstring{} : L" path=" + render.path) + L"\n");
        }
        else
        {
            view.blocks = std::move(render.blocks);
            view.areas = std::move(render.areas);
            view.hasFolds = std::any_of(view.areas.begin(), view.areas.end(), [](const ::Agentmaster::MdToolArea& area) {
                return ::Agentmaster::MdToolAreaFoldable(area);
            });
            view.chain = std::move(render.chain);
            view.model = std::move(render.model);
            view.diffCards = std::move(render.diffCards);
            view.diffTempItems = std::move(render.diffTempItems);
            view.diffTempHeadings = std::move(render.diffTempHeadings);
            // The scroll sync's turns (before the outline is built: its entries find their headings' items in them), and no
            // turn dominating yet (the first highlight pass judges from nothing).
            view.diffTurnItems = std::move(render.diffTurnItems);
            view.diffDominant = static_cast<size_t>(-1);
            // Every fold starts as "Expand all" says (a Refresh and a box click keep the switch, so a view rendered again
            // opens its folds as the reader left them all).
            view.foldOpen.assign(view.model.folds.size(), static_cast<uint8_t>(view.expandAll ? 1 : 0));
            if (view.isDiff)
            {
                // The outline column, all of it now (its entries are few - one per changed file - and a click on one jumps
                // the virtualized page to its item, built there).
                try
                {
                    _BuildDiffOutline(view, render.outline);
                    _UpdateDiffTempButton(view); // lit in the remembered state when the view has temporary files, else dimmed (§3p)
                    _UpdateDiffSyncButton(view); // lit when the outline lists a turn to follow, else dimmed (§3p)
                }
                catch (...)
                {
                    // Rule #18. Recovery: the page still builds - with the part of the outline that was made, or none.
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline");
                }
            }
            // The placeholder gives way to content: the virtualized list's content is then the scroll content's only child,
            // so the list's own coordinates are the scroll view's (its jumps read positions in them).
            if (view.messageText && view.content)
            {
                uint32_t index = 0;
                if (view.content.Children().IndexOf(view.messageText, index))
                {
                    view.content.Children().RemoveAt(index);
                }
                view.messageText = nullptr;
            }
            view.message.clear();
            // The list starts over on the new items: every item estimated for the column as it is now, nothing built, the
            // view at its top - the first ticks build the first screen.
            view.estimateMetrics = _ItemMetrics(view);
            if (view.virt)
            {
                view.virt->Reset();
            }
            // The code colors of an earlier render (item numbers of other items) go, with any text block still listed; nothing
            // is built yet, so the theme of now is the one its items will be drawn in (§3o).
            view.codeRuns.clear();
            view.codeTexts.clear();
            view.codeTheme = _codeTheme;
            view.state = LevelState::Done;
            // The view's code goes to the highlighter thread now (§3o): it shows plain at once, its colors arrive behind it.
            try
            {
                _SubmitCodeHighlights(level, std::move(render.codeJobs));
            }
            catch (...)
            {
                // Rule #18. Recovery: this view's code stays plain; the next render (a Refresh) asks again.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay code highlight submit");
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", head + L"chars=" + std::to_wstring(view.markdown.size()) + L" blocks=" +
                                                            std::to_wstring(view.blocks.size()) + L" items=" + std::to_wstring(view.model.items.size()) +
                                                            (view.truncated ? L" (capped)" : L"") + (view.failed ? L" (parse failed part-way)" : L"") +
                                                            (view.diffSummary.empty() ? std::wstring{} : L" (" + view.diffSummary + L")") + L" rendered in " +
                                                            std::to_wstring(view.renderMs) + L"ms" +
                                                            // How the render came by its parsed transcript (P5): loaded in N ms
                                                            // (part of the time above), or the open's load reused.
                                                            render.loadNote +
                                                            (render.forkSourceId.empty() ? std::wstring{} :
                                                                                           L" from the fork source " + ::Agentmaster::ShortId(render.forkSourceId) +
                                                                                               L"'s transcript (this fork has no messages yet)") +
                                                            L"\n");
            if (level == _current)
            {
                // A box click re-rendered this view while the reader was on turn N: that turn (or the next one the new view
                // has, or its last) goes to the top - the jump builds its screen at once.
                if (const int turn = view.pendingTurnJump; turn > 0)
                {
                    view.pendingTurnJump = 0;
                    _JumpToItem(view, _TurnItem(view, turn, true));
                }
                _SchedulePump();
            }
        }
        if (level == _current)
        {
            _UpdateStatus();
        }
    }

    void AgentTranscriptOverlay::_SchedulePump()
    {
        if (_pumpQueued || !_dispatcher)
        {
            return;
        }
        _pumpQueued = true;
        // LOW priority: input, layout and rendering all go first — the build only uses the idle time
        // between them, which is what keeps the window responsive while a long level lays out.
        const bool queued = _dispatcher.TryEnqueue(DispatcherQueuePriority::Low, [weak = get_weak(), generation = _generation]() {
            try
            {
                if (const auto self = weak.get())
                {
                    self->_Pump(generation);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay pump item"); // the build stops; what is built stays
            }
        });
        if (!queued)
        {
            _pumpQueued = false;
        }
    }

    void AgentTranscriptOverlay::_Pump(uint64_t generation)
    {
        _pumpQueued = false;
        if (!_open || generation != _generation)
        {
            return;
        }
        auto& view = _levels[_current];
        if (view.state != LevelState::Done || !view.virt)
        {
            return;
        }
        // Its code drawn in another theme (picked while this view was hidden, §3o): recolored in place first, so a pick never
        // recolors the hidden views at once. A no-op otherwise (noexcept).
        _SyncCodeTheme(view);
        bool more = false;
        try
        {
            // The view's list builds what its viewport needs within the budget (P3), nearest first; a jump or the end-follow
            // corrects itself first.
            more = view.virt->Tick(kSliceBudget, kSliceUnits);
        }
        catch (...)
        {
            // Rule #18. Recovery: what is built stays; the next view change or measured height asks for another tick.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_Pump");
        }
        // The view grew or moved: the buttons and the outline's highlight follow (both noexcept).
        _UpdateJumpButtons();
        if (view.isDiff)
        {
            _UpdateDiffOutlineHighlight();
        }
        if (more)
        {
            _SchedulePump();
        }
    }

    void AgentTranscriptOverlay::_PumpNow() noexcept
    {
        try
        {
            if (!_open || _current < 0 || _current >= static_cast<int>(_levels.size()))
            {
                return;
            }
            auto& view = _levels[static_cast<size_t>(_current)];
            if (view.state != LevelState::Done || !view.virt)
            {
                return;
            }
            // One tick in the caller's own callback (a click), so what it changed is built before the next frame; whatever is
            // left goes to the queued ticks.
            if (view.virt->Tick(kSliceBudget, kSliceUnits))
            {
                _SchedulePump();
            }
            _UpdateJumpButtons();
        }
        catch (...)
        {
            // Rule #18. Recovery: the queued ticks build it instead (one frame later).
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay pump now");
            try
            {
                _SchedulePump();
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay pump now (queue)");
            }
        }
    }

    ::Agentmaster::TranscriptItemMetrics AgentTranscriptOverlay::_ItemMetrics(const LevelView& view) const noexcept
    {
        ::Agentmaster::TranscriptItemMetrics metrics;
        // The overlay's own typography (the defaults are the overlay's sizes; the ones it sets itself are repeated here).
        metrics.bodyFontSize = kBodyFontSize;
        metrics.codeFontSize = kCodeFontSize;
        metrics.noteFontSize = kFoldFontSize;
        metrics.statusFontSize = kStatusFontSize;
        metrics.diffLineHeight = kDiffLineHeight;
        metrics.diffAdvance = kDiffCharWidth;
        metrics.wrap = view.wrapLines;
        try
        {
            // The text column: the scroll view's viewport (inside its padding: what the content gets under wrap), else - not
            // laid out yet - its width less that padding (24 + 24), else the defaults' 800. Never the content's own width:
            // right after a wrap toggle it still has the other mode's last layout (under wrap OFF, the widest line).
            double width = 0.0;
            if (view.scroll)
            {
                width = view.scroll.ViewportWidth();
                if (!(width > 0.0))
                {
                    width = view.scroll.ActualWidth() - 48.0;
                }
            }
            if (width > 0.0)
            {
                metrics.width = width;
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the defaults' width; the measured heights replace the estimates anyway.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay item metrics");
        }
        return metrics;
    }

    void AgentTranscriptOverlay::_OnViewResized(int level) noexcept
    {
        try
        {
            if (level < 0 || level >= static_cast<int>(_levels.size()))
            {
                return;
            }
            auto& view = _levels[static_cast<size_t>(level)];
            if (view.state != LevelState::Done || !view.virt)
            {
                return;
            }
            const auto metrics = _ItemMetrics(view);
            if (std::fabs(metrics.width - view.estimateMetrics.width) > 0.5 || metrics.wrap != view.estimateMetrics.wrap)
            {
                // A new column: every item not built is estimated for it (the built ones are laid out again by XAML and
                // report their heights); the reader's line stays put by the scroll view's anchoring.
                view.estimateMetrics = metrics;
                view.virt->Reestimate();
            }
            if (level == _current)
            {
                _SchedulePump();
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the old estimates stay until the next resize; the measured heights still correct them.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay view resized");
        }
    }

    bool AgentTranscriptOverlay::_ItemShown(const LevelView& view, size_t item) noexcept
    {
        if (item >= view.model.items.size())
        {
            return false;
        }
        const auto& entry = view.model.items[item];
        // A block of a fold takes room only while its fold is open; its fold ROW always shows.
        if (entry.kind == ::Agentmaster::TranscriptItemKind::Block && entry.fold >= 0)
        {
            const size_t fold = static_cast<size_t>(entry.fold);
            return fold < view.foldOpen.size() && view.foldOpen[fold] != 0;
        }
        // The Diff tab with its temp button off: a temporary file's card or changed-back note takes no room (and is never
        // built). The list is rising, so a binary search - this runs for every item at every estimate pass.
        if (view.diffHideTemp && std::binary_search(view.diffTempItems.begin(), view.diffTempItems.end(), item))
        {
            return false;
        }
        return true;
    }

    size_t AgentTranscriptOverlay::_ItemCost(const LevelView& view, size_t item) noexcept
    {
        if (item >= view.model.items.size())
        {
            return 1;
        }
        const auto& entry = view.model.items[item];
        if (entry.kind == ::Agentmaster::TranscriptItemKind::DiffCard)
        {
            // An open card is its lines (two text blocks and a grid row each); a closed one its header bar.
            const auto card = _CardOfItem(view, item);
            return card && !card->open ? 1 : (std::max)(size_t{ 1 }, static_cast<size_t>(entry.lineCount));
        }
        return 1;
    }

    void AgentTranscriptOverlay::_ItemReleased(LevelView& view, size_t item) noexcept
    {
        // A code block's text block leaves with its item (§3o): the colors stay in the model (codeRuns) for its next build.
        // (erase is noexcept for a key that is not there; the hash of a size_t cannot throw.)
        view.codeTexts.erase(item);
        if (const auto card = _CardOfItem(view, item))
        {
            // The card's XAML leaves with its item; its model (open, Viewed, what Expand revealed) stays for the next build.
            _ReleaseDiffCardXaml(*card);
        }
    }

    std::shared_ptr<AgentTranscriptOverlay::DiffCard> AgentTranscriptOverlay::_CardOfItem(const LevelView& view, size_t item) noexcept
    {
        if (view.diffCards.empty() || item >= view.model.items.size() || view.model.items[item].kind != ::Agentmaster::TranscriptItemKind::DiffCard)
        {
            return nullptr;
        }
        // model.cards is in item order: its position is the card's ordinal in diffCards (made in the same order).
        const auto& cards = view.model.cards;
        const auto at = std::lower_bound(cards.begin(), cards.end(), item, [](const std::pair<size_t, uint32_t>& entry, size_t wanted) {
            return entry.second < wanted;
        });
        if (at == cards.end() || at->second != item)
        {
            return nullptr;
        }
        const size_t ordinal = static_cast<size_t>(at - cards.begin());
        return ordinal < view.diffCards.size() ? view.diffCards[ordinal] : nullptr;
    }

    winrt::Windows::UI::Xaml::Media::Brush AgentTranscriptOverlay::_SpeakerBarBrush(::Agentmaster::TranscriptSpeaker speaker) const noexcept
    {
        switch (speaker)
        {
        case ::Agentmaster::TranscriptSpeaker::User:
            return _userBarBrush;
        case ::Agentmaster::TranscriptSpeaker::Claude:
            return _claudeBarBrush;
        case ::Agentmaster::TranscriptSpeaker::Peer:
            return _peerBarBrush;
        case ::Agentmaster::TranscriptSpeaker::None:
        default:
            return nullptr;
        }
    }

    FrameworkElement AgentTranscriptOverlay::_BuildItem(int level, size_t item)
    {
        auto& view = _levels[static_cast<size_t>(level)];
        const auto& entry = view.model.items.at(item); // at(): a stale index throws, contained by the list (a note instead)
        const auto& blocks = view.blocks;
        const size_t index = entry.block;
        // The block drawn above this one (the gap above it): none at the top.
        const ::Agentmaster::MdBlock* above = index > 0 && index - 1 < blocks.size() ? &blocks[index - 1] : nullptr;
        // A Diff turn heading's TEMPORARY share of its counts, while the temp button hides temporary files (null: shown, or
        // the turn changed none) - a binary search of the view's rising tallies by this item.
        const auto hiddenTempShare = [&view, item]() -> const DiffTempTally* {
            if (!view.diffHideTemp)
            {
                return nullptr;
            }
            const auto it = std::lower_bound(view.diffTempHeadings.begin(), view.diffTempHeadings.end(), item, [](const DiffTempTally& tally, size_t wanted) {
                return tally.item < wanted;
            });
            return it != view.diffTempHeadings.end() && it->item == item ? &*it : nullptr;
        };
        switch (entry.kind)
        {
        case ::Agentmaster::TranscriptItemKind::FoldRow:
            return _BuildFoldRow(level, static_cast<size_t>(entry.fold), blocks.at(index), above);
        case ::Agentmaster::TranscriptItemKind::EmptyNote:
            // "(no tool calls)": the note says the same in one dim line, lined up with the fold rows.
            return _BuildEmptyAreaNote(blocks.at(index), above);
        case ::Agentmaster::TranscriptItemKind::Closing:
            return _BuildClosingNote(view);
        case ::Agentmaster::TranscriptItemKind::DiffCard:
        {
            const auto card = _CardOfItem(view, item);
            if (!card)
            {
                throw std::logic_error("a diff card item without its card model");
            }
            FrameworkElement element = _BuildDiffCard(card);
            AddMargin(element, 0, ::Agentmaster::MdGapAbove(above, blocks.at(index)));
            return element;
        }
        case ::Agentmaster::TranscriptItemKind::DiffBashRow:
        {
            FrameworkElement element = _BuildDiffBashRow(blocks.at(index));
            AddMargin(element, 0, ::Agentmaster::MdGapAbove(above, blocks.at(index)));
            return element;
        }
        case ::Agentmaster::TranscriptItemKind::DiffHeading:
        {
            FrameworkElement element = _BuildDiffHeading(blocks.at(index), hiddenTempShare());
            AddMargin(element, 0, ::Agentmaster::MdGapAbove(above, blocks.at(index)));
            return element;
        }
        case ::Agentmaster::TranscriptItemKind::Block:
        default:
            break;
        }
        const auto& block = blocks.at(index);
        // The Diff tab's "Work before the first prompt" heading: a Block in the item model (no number to jump by) with a turn
        // heading's counts - drawn as one (_BuildDiffHeading: the counts GitHub's way, the temporary share taken off while
        // the temp button hides it), so its turn reads like every other.
        if (view.isDiff && entry.fold < 0 && IsDiffWorkBeforeHeading(block))
        {
            FrameworkElement element = _BuildDiffHeading(block, hiddenTempShare());
            AddMargin(element, 0, ::Agentmaster::MdGapAbove(above, block));
            return element;
        }
        // A row of the Session chain list: its "session N" mentions become links — only those whose session has a heading
        // in this level (a one-session chain has none, so nothing there links). Only the list's few rows pay for the scan.
        std::vector<::Agentmaster::MdSessionRef> sessionRefs;
        if (entry.chainRow)
        {
            for (const auto& ref : ::Agentmaster::MdFindSessionRefs(block))
            {
                if (ref.session < view.chain.headings.size() && view.chain.headings[ref.session] != ::Agentmaster::kMdNoBlock)
                {
                    sessionRefs.push_back(ref);
                }
            }
        }
        // The first block of a fold starts flush under its row (no block above it: the row took the gap), with the old fold
        // panel's air above it (kTranscriptFoldFirstGap) so an opened list does not touch its row.
        // A code block's colors, once the highlighter answered for it (§3o); until then it is drawn plain. Its text block is
        // kept while the item is built (LevelView::codeTexts; _ItemReleased drops it), so colors arriving later land on it in
        // place.
        const auto codeRuns = view.codeRuns.find(item);
        TextBlock codeText{ nullptr };
        FrameworkElement element = _BuildBlockElement(block,
                                                      entry.firstInFold ? nullptr : above,
                                                      _SpeakerBarBrush(entry.speaker),
                                                      sessionRefs.empty() ? nullptr : &sessionRefs,
                                                      codeRuns == view.codeRuns.end() ? nullptr : &codeRuns->second,
                                                      &codeText);
        if (codeText)
        {
            view.codeTexts[item] = codeText;
        }
        if (entry.firstInFold)
        {
            AddMargin(element, 0, ::Agentmaster::kTranscriptFoldFirstGap);
        }
        return element;
    }

    FrameworkElement AgentTranscriptOverlay::_BuildClosingNote(const LevelView& view)
    {
        auto note = _MakeTextBlock(kStatusFontSize);
        note.Foreground(_dimBrush);
        note.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
        note.Margin(Thickness{ 0, 16, 0, 0 });
        note.Text(view.failed ? winrt::hstring{ L"The rest of this level could not be rendered (the details are in hooks.log). The header's Copy button still copies the whole text." } :
                                winrt::hstring{ L"The view stops here - this level is too long to show in full. The header's Copy button copies the whole text." });
        return note;
    }

    FrameworkElement AgentTranscriptOverlay::_BuildFoldRow(int level, size_t fold, const ::Agentmaster::MdBlock& firstBlock, const ::Agentmaster::MdBlock* above)
    {
        const auto& view = _levels[static_cast<size_t>(level)];
        const bool open = fold < view.foldOpen.size() && view.foldOpen[fold] != 0;
        std::wstring summary;
        if (fold < view.model.folds.size() && view.model.folds[fold].area < view.areas.size())
        {
            summary = ::Agentmaster::MdToolAreaSummary(view.areas[view.model.folds[fold].area]);
        }
        if (summary.empty())
        {
            summary = L"Tool calls"; // the summary failed (already logged): still a row that opens the list
        }

        // The row: [chevron | summary], the summary wrapping in its own column on a narrow window. Neither
        // child takes hits — the button must be the only target (the badge's mkIconBtn lesson).
        FontIcon chevron;
        chevron.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        chevron.Glyph(open ? kFoldOpenGlyph : kFoldClosedGlyph);
        chevron.FontSize(9);
        chevron.Width(kFoldChevronWidth);
        chevron.Foreground(_dimBrush);
        chevron.VerticalAlignment(VerticalAlignment::Top);
        chevron.Margin(Thickness{ 0, 4, kFoldChevronGap, 0 }); // centered on the summary's FIRST line
        chevron.IsHitTestVisible(false);
        Grid::SetColumn(chevron, 0);

        TextBlock label;
        label.Text(winrt::hstring{ summary });
        label.FontSize(kFoldFontSize);
        label.Foreground(_dimBrush);
        label.TextWrapping(TextWrapping::Wrap);
        label.IsHitTestVisible(false);
        Grid::SetColumn(label, 1);

        Grid content;
        ColumnDefinition chevronColumn;
        chevronColumn.Width(GridLength{ 0, GridUnitType::Auto });
        ColumnDefinition labelColumn;
        labelColumn.Width(GridLength{ 1, GridUnitType::Star });
        content.ColumnDefinitions().Append(chevronColumn);
        content.ColumnDefinitions().Append(labelColumn);
        content.Children().Append(chevron);
        content.Children().Append(label);

        Button row;
        row.Background(_transparentBrush); // transparent (not null): hit-testable, and the template still shows hover
        row.BorderThickness(Thickness{ 0, 0, 0, 0 });
        row.Padding(Thickness{ kFoldRowPaddingLeft, kFoldRowPaddingTop, 8, kFoldRowPaddingTop });
        row.MinWidth(0);
        row.MinHeight(0);
        row.HorizontalAlignment(HorizontalAlignment::Left);
        row.HorizontalContentAlignment(HorizontalAlignment::Left);
        row.Content(content);
        // The gap the area's first block would have had under its header sits above the row instead.
        row.Margin(Thickness{ 0, ::Agentmaster::MdGapAbove(above, firstBlock), 0, 0 });
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(row, winrt::hstring{ L"Tool calls: " + summary });
        // The overlay WEAKLY, and the view by its slot and epoch: a view reset by a box click since (a new render in the same
        // slot, its own folds) must not be toggled by a row of the old one that is still being torn down.
        row.Click([weak = get_weak(), level, fold, epoch = _viewEpochs[static_cast<size_t>(level)]](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            try
            {
                const auto self = weak.get();
                if (!self || self->_viewEpochs[static_cast<size_t>(level)] != epoch)
                {
                    return;
                }
                const auto& state = self->_levels[static_cast<size_t>(level)].foldOpen;
                if (fold < state.size())
                {
                    self->_SetFoldOpen(level, fold, state[fold] == 0);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay fold toggle"); // the fold stays as it was
            }
        });
        return row;
    }

    FrameworkElement AgentTranscriptOverlay::_BuildEmptyAreaNote(const ::Agentmaster::MdBlock& firstBlock, const ::Agentmaster::MdBlock* above)
    {
        TextBlock note;
        note.Text(winrt::hstring{ EmptyAreaNoteText(firstBlock) });
        note.FontSize(kFoldFontSize);
        note.Foreground(_dimBrush);
        note.TextWrapping(TextWrapping::Wrap);
        // Where a fold row's TEXT starts (past its padding + chevron), and as far down as that text sits.
        note.Margin(Thickness{ kFoldTextIndent, ::Agentmaster::MdGapAbove(above, firstBlock) + kFoldRowPaddingTop, 0, kFoldRowPaddingTop });
        return note;
    }

    void AgentTranscriptOverlay::_SetFoldOpen(int level, size_t fold, bool open)
    {
        if (level < 0 || level >= static_cast<int>(_levels.size()))
        {
            return;
        }
        auto& view = _levels[static_cast<size_t>(level)];
        if (fold >= view.foldOpen.size() || fold >= view.model.folds.size() || !view.virt || (view.foldOpen[fold] != 0) == open)
        {
            return;
        }
        const auto range = view.model.folds[fold];
        // The line at the top stays put: the change releases the row and everything built after it, and the jump that follows
        // puts the top line back where the reader had it.
        view.virt->KeepTopThrough([&]() {
            view.foldOpen[fold] = static_cast<uint8_t>(open ? 1 : 0);
            // Its blocks take room (estimated until built) or none; its row is drawn again with the other chevron.
            view.virt->SetShown(range.first, range.end);
            view.virt->Invalidate(range.row);
        });
        if (level == _current)
        {
            _PumpNow();
        }
    }

    void AgentTranscriptOverlay::_ToggleExpandAll()
    {
        auto& view = _levels[_current];
        view.expandAll = !view.expandAll;
        if (view.virt && !view.model.folds.empty())
        {
            view.virt->KeepTopThrough([&]() {
                for (size_t f = 0; f < view.model.folds.size() && f < view.foldOpen.size(); ++f)
                {
                    const uint8_t state = static_cast<uint8_t>(view.expandAll ? 1 : 0);
                    if (view.foldOpen[f] == state)
                    {
                        continue; // a fold the reader already opened (or closed) by hand keeps its height as it is
                    }
                    view.foldOpen[f] = state;
                    const auto& range = view.model.folds[f];
                    view.virt->SetShown(range.first, range.end);
                    view.virt->Invalidate(range.row);
                }
            });
        }
        _UpdateExpandAllButton();
        _PumpNow();
    }

    void AgentTranscriptOverlay::_UpdateExpandAllButton()
    {
        if (!_expandAllButton || !_expandAllLabel)
        {
            return;
        }
        const auto& view = _levels[_current];
        _expandAllButton.Visibility(view.hasFolds ? Visibility::Visible : Visibility::Collapsed);
        const winrt::hstring label{ view.expandAll ? L"Collapse all" : L"Expand all" };
        _expandAllLabel.Text(label);
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(_expandAllButton, label);
    }

    void AgentTranscriptOverlay::_ToggleWrapLines()
    {
        _wrapLines = !_wrapLines;
        // The level on screen re-lays out now, keeping the reader on the same passage; a hidden level
        // catches up when it is next shown (_SelectLevel). Neither step throws.
        _SyncWrapMode(_levels[_current]);
        // Every window's next open uses it (Show reads it back). Also noexcept.
        _RememberWrapLines(_wrapLines);
        // Last: the only step that can throw, so a failed repaint never costs the switch itself.
        _UpdateWrapButton();
    }

    void AgentTranscriptOverlay::_UpdateWrapButton()
    {
        if (!_wrapButton || !_wrapButtonFace || !_wrapGlyph)
        {
            return;
        }
        _wrapButtonFace.Background(_wrapLines ? _toggleOnBrush : _transparentBrush);
        _wrapButtonFace.BorderBrush(_wrapLines ? _toggleOnBorderBrush : _transparentBrush);
        _wrapGlyph.Foreground(_wrapLines ? _bodyBrush : _dimBrush);
        // Re-setting a tip only updates its text (and the open tip's content, when this toggle's tip is the
        // one showing) — AgentSetTip wires its pointer handlers once per element.
        AgentSetTip(_wrapButton, winrt::hstring{ _wrapLines ? kWrapOnTip : kWrapOffTip });
        // A Button has no toggle state for a screen reader, so the name carries it.
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(_wrapButton, winrt::hstring{ _wrapLines ? L"Wrap long lines: on" : L"Wrap long lines: off" });
    }

    void AgentTranscriptOverlay::_SyncWrapMode(LevelView& view) noexcept
    {
        try
        {
            if (!view.scroll || view.wrapLines == _wrapLines)
            {
                return;
            }
            ApplyWrapMode(view.scroll, _wrapLines);
            view.wrapLines = _wrapLines; // after the apply: a throw above leaves the old value, so the next select retries
            if (view.virt && view.state == LevelState::Done)
            {
                // The built items (a few screens) are laid out again by XAML under the new rule and report their heights;
                // every other item gets the estimate for the new rule. The scroll view's anchoring keeps the line at the
                // top in place through all of it - where the old view re-measured every block of the level at once (4.4
                // minutes on a 73-turn Diff tab, TRANSCRIPT_PERF.md).
                view.estimateMetrics = _ItemMetrics(view);
                view.virt->Reestimate();
                _SchedulePump();
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the view keeps the mode it reached (view.wrapLines says which); its items follow on their
            // next layout.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay sync wrap mode");
        }
    }

    bool AgentTranscriptOverlay::_RememberedWrapLines() noexcept
    {
        try
        {
            return ::Agentmaster::LoadAppSettings().transcriptOverlayWrapLines;
        }
        catch (...)
        {
            // Rule #18. Recovery: wrap (the default) — a failed settings read never blocks the overlay.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered wrap");
        }
        return true;
    }

    void AgentTranscriptOverlay::_RememberWrapLines(bool wrap) noexcept
    {
        try
        {
            // FRESHEST disk, one field (the ColorPickupFlyout idiom, as _RememberLevel): never write a stale
            // in-memory copy over a cog Save or another window's settings change.
            auto settings = ::Agentmaster::LoadAppSettings();
            if (settings.transcriptOverlayWrapLines != wrap)
            {
                settings.transcriptOverlayWrapLines = wrap;
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing — the view already switched; only the remembered state is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember wrap");
        }
    }

    // ---- the chain button (TRANSCRIPT_OVERLAY.md §3p) ----

    void AgentTranscriptOverlay::_ToggleShowChain() noexcept
    {
        if (!_open)
        {
            return;
        }
        // Dimmed (the user's pick): a conversation known to continue no earlier session - every Codex session among them - has
        // nothing to hide, so a click changes nothing, not even the remembered choice the chained conversations follow.
        if (_chainKnown == ChainKnowledge::None)
        {
            return;
        }
        // Unknown (the open's first render has not landed) acts like a chain: the click is remembered, and the render under
        // way is started again under the new state - its facts then say whether there was anything to hide.
        _SetShowChain(!_showChain, true, L"button"); // noexcept
    }

    void AgentTranscriptOverlay::_SetShowChain(bool show, bool remember, std::wstring_view why) noexcept
    {
        const bool changed = show != _showChain;
        // The flag FIRST: every render started from here on takes it (_StartLoad), whatever fails below.
        _showChain = show;
        if (remember)
        {
            _RememberShowChain(show); // noexcept: a failed write is logged and costs only the remembered state
        }
        if (changed && _open)
        {
            _RerenderForChain(); // noexcept: each view's failure is contained and logged inside
        }
        try
        {
            _UpdateChainButton();
        }
        catch (...)
        {
            // Rule #18. Recovery: the button keeps its old look until the next click, open or render; the views already follow
            // the flag.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay chain button");
        }
        if (changed)
        {
            try
            {
                ::Agentmaster::LogNav(L"transcript-chain " + ::Agentmaster::ShortId(_source.sessionId) + (show ? L" shown (" : L" this session only (") +
                                      std::wstring{ why } + (remember ? L", remembered)" : L")"));
            }
            catch (...)
            {
                // Rule #18. Recovery: none needed - only the trail line is missing.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay chain log");
            }
        }
    }

    void AgentTranscriptOverlay::_RerenderForChain() noexcept
    {
        if (!_open)
        {
            return;
        }
        bool currentReset = false;
        for (int view = 0; view < static_cast<int>(_levels.size()); ++view)
        {
            try
            {
                auto& stale = _levels[static_cast<size_t>(view)];
                if (stale.state == LevelState::Idle)
                {
                    continue; // never rendered (or released): its first render takes the new state by itself
                }
                // Each reader stays on the turn they were on: the turn at the top of the view (or the jump a box click left
                // pending for a view still loading) is the new render's pending turn jump - the first turn numbered that or
                // later goes to the top when it lands (the current session alone starts later: a reader in an earlier session
                // lands on its first turn). _TopTurnNumber is noexcept; 0 = the top of the view.
                const int turn = stale.pendingTurnJump > 0 ? stale.pendingTurnJump : _TopTurnNumber(stale);
                _ResetView(view); // noexcept: the epoch first (a render still running is dropped), the old XAML off screen
                _levels[static_cast<size_t>(view)].pendingTurnJump = turn;
                currentReset = currentReset || view == _current;
            }
            catch (...)
            {
                // Rule #18. Recovery: this view keeps the render it has (under the old state) until a Refresh or a reopen.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay chain re-render view");
            }
        }
        if (!currentReset)
        {
            return;
        }
        try
        {
            // The view on screen renders again now - from the open's one load (P5), so a click costs renders, never a parse -
            // and keyboard focus stays on the button (no focusBody), like a box click's.
            _SelectLevel(_current, false);
        }
        catch (...)
        {
            // Rule #18. Recovery: the view stays reset (its placeholder) until the reader switches tabs or refreshes - either
            // starts its render again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay chain re-render");
        }
    }

    void AgentTranscriptOverlay::_UpdateChainButton()
    {
        if (!_chainButton || !_chainButtonFace || !_chainGlyph)
        {
            return;
        }
        const bool dimmed = _chainKnown == ChainKnowledge::None;
        // How many sessions an unchecked button hides (its tip): known once a render read the chain.
        const int hidden = _chainKnown == ChainKnowledge::Chained && _chainSessions >= 2 ? _chainSessions - 1 : 0;
        if (dimmed)
        {
            // Nothing to hide (the user's pick "Dimmed"): no face and the faint inactive glyph whatever the remembered state, so
            // it never reads as "on" or "off" for a conversation it cannot change.
            _chainButtonFace.Background(_transparentBrush);
            _chainButtonFace.BorderBrush(_transparentBrush);
            _chainGlyph.Foreground(_inactiveBrush);
        }
        else
        {
            // The ↵ toggle's looks: CHECKED = a tinted face with an accent hairline and a bright glyph; UNCHECKED = no face, a
            // dim glyph.
            _chainButtonFace.Background(_showChain ? _toggleOnBrush : _transparentBrush);
            _chainButtonFace.BorderBrush(_showChain ? _toggleOnBorderBrush : _transparentBrush);
            _chainGlyph.Foreground(_showChain ? _bodyBrush : _dimBrush);
        }
        // Re-setting a tip only updates its text (AgentSetTip wires its handlers once per element).
        AgentSetTip(_chainButton, winrt::hstring{ ChainButtonTip(_showChain, hidden, dimmed, _source.codex) });
        // A Button has no toggle state for a screen reader, so the name carries it (the ↵ toggle's way).
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(_chainButton,
                                                                            winrt::hstring{ dimmed ? L"Session chain: no earlier session" :
                                                                                            _showChain ? L"Session chain: on" :
                                                                                                         L"Session chain: off, this session only" });
    }

    bool AgentTranscriptOverlay::_RememberedShowChain() noexcept
    {
        try
        {
            return ::Agentmaster::LoadAppSettings().transcriptOverlayShowChain;
        }
        catch (...)
        {
            // Rule #18. Recovery: the whole chain (the default: "checked by default") - a failed settings read never hides a
            // session.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered chain");
        }
        return true;
    }

    void AgentTranscriptOverlay::_RememberShowChain(bool show) noexcept
    {
        try
        {
            // FRESHEST disk, one field (the _RememberWrapLines recipe): never write a stale in-memory copy over a cog Save or
            // another window's settings change.
            auto settings = ::Agentmaster::LoadAppSettings();
            if (settings.transcriptOverlayShowChain != show)
            {
                settings.transcriptOverlayShowChain = show;
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing - the views already switched; only the remembered state is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember chain");
        }
    }

    void AgentTranscriptOverlay::_ApplyFullScreenLayout()
    {
        if (!_card)
        {
            return;
        }
        // Spans, not star weights: the host's 3x3 grid stays as built (1:8:1 rows, 5:90:5 columns), and full screen simply
        // lets the card cover all of it — the backdrop under it then has nowhere left to be pressed, which is right: there
        // is no "outside" to click in full screen. Layout alone, so the window's own switch to full screen (a tick later,
        // the page's) and every resize after it re-lay the card out with no code of ours.
        Grid::SetRow(_card, _fullScreen ? 0 : 1);
        Grid::SetRowSpan(_card, _fullScreen ? 3 : 1);
        Grid::SetColumn(_card, _fullScreen ? 0 : 1);
        Grid::SetColumnSpan(_card, _fullScreen ? 3 : 1);
        // Edge to edge: square corners and no hairline in full screen (a rounded, bordered card is a card in a window, not
        // the screen); the card's usual 8 px corners and 1 px border otherwise — the values _BuildUi gives it.
        _card.CornerRadius(_fullScreen ? CornerRadius{ 0, 0, 0, 0 } : CornerRadius{ 8, 8, 8, 8 });
        _card.BorderThickness(_fullScreen ? Thickness{ 0, 0, 0, 0 } : Thickness{ 1, 1, 1, 1 });
    }

    void AgentTranscriptOverlay::_UpdateFullScreenButton()
    {
        if (!_fullScreenButton || !_fullScreenGlyph)
        {
            return;
        }
        _fullScreenGlyph.Glyph(_fullScreen ? kLeaveFullScreenGlyph : kFullScreenGlyph);
        // Re-setting a tip only updates its text (AgentSetTip wires its pointer handlers once per element).
        AgentSetTip(_fullScreenButton, winrt::hstring{ _fullScreen ? kLeaveFullScreenTip : kFullScreenTip });
        // A Button has no toggle state for a screen reader, so the name says what a click does now.
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(_fullScreenButton, winrt::hstring{ _fullScreen ? L"Leave full screen" : L"Full screen" });
        if (_closeButton)
        {
            AgentSetTip(_closeButton, winrt::hstring{ _fullScreen ? kCloseFullScreenTip : kCloseTip });
        }
    }

    bool AgentTranscriptOverlay::_RememberedFullScreen() noexcept
    {
        try
        {
            return ::Agentmaster::LoadAppSettings().transcriptOverlayFullScreen;
        }
        catch (...)
        {
            // Rule #18. Recovery: the card (the default) — a failed settings read never takes the screen.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered full screen");
        }
        return false;
    }

    void AgentTranscriptOverlay::_RememberFullScreen(bool on) noexcept
    {
        try
        {
            // FRESHEST disk, one field (the _RememberWrapLines recipe): never write a stale in-memory copy over a cog Save
            // or another window's settings change.
            auto settings = ::Agentmaster::LoadAppSettings();
            if (settings.transcriptOverlayFullScreen != on)
            {
                settings.transcriptOverlayFullScreen = on;
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing — the view already switched; only the remembered state is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember full screen");
        }
    }

    // ---- the Diff tab's temporary files (TRANSCRIPT_OVERLAY.md §3l "Temp files") ----

    void AgentTranscriptOverlay::_SetDiffShowTemp(bool show, bool remember, std::wstring_view why) noexcept
    {
        const bool changed = show != _diffShowTemp;
        // The flag FIRST: whatever fails below, the Diff view's next render (or build) follows it.
        _diffShowTemp = show;
        if (remember)
        {
            _RememberDiffShowTemp(show); // noexcept: a failed write is logged and costs only the remembered state
        }
        try
        {
            _ApplyDiffTempVisibility(_levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)]);
        }
        catch (...)
        {
            // Rule #18. Recovery: the page keeps what it showed until the next render of the Diff tab (a Refresh, a reopen)
            // lays it out for the flag; the next click tries again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff temp");
        }
        if (changed)
        {
            try
            {
                ::Agentmaster::LogNav(L"transcript-diff-temp " + ::Agentmaster::ShortId(_source.sessionId) + (show ? L" shown (" : L" hidden (") +
                                      std::wstring{ why } + (remember ? L", remembered)" : L")"));
            }
            catch (...)
            {
                // Rule #18. Recovery: none needed - only the trail line is missing.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff temp log");
            }
        }
    }

    void AgentTranscriptOverlay::_ApplyDiffTempVisibility(LevelView& view)
    {
        const bool hide = !_diffShowTemp;
        if (view.diffHideTemp != hide)
        {
            // Items laid out for the other state: flip them where the reader is. The line at the top of the page stays put
            // (the change may release the very element XAML's anchoring would have kept - the fold toggles' way), each
            // temporary item takes room again (estimated until built) or none, and each heading whose counts change is
            // built again.
            if (view.virt && view.state == LevelState::Done && (!view.diffTempItems.empty() || !view.diffTempHeadings.empty()))
            {
                // The item at the top edge, read before the change (KeepTopThrough's own anchor).
                const size_t top = hide ? view.virt->ItemAtTop(0.0) : AgentVirtualItems::kNone;
                view.virt->KeepTopThrough([&]() {
                    view.diffHideTemp = hide; // _ItemShown reads it: inside the change, after the top line was read
                    for (const size_t item : view.diffTempItems)
                    {
                        view.virt->SetShown(item, item + 1);
                    }
                    for (const auto& tally : view.diffTempHeadings)
                    {
                        view.virt->Invalidate(tally.item);
                    }
                });
                // The reader was INSIDE a temporary card (or note) that just went: its place is gone, so the page starts at
                // what followed it - KeepTopThrough alone would keep them as far into the next item as they were into the
                // card. The target is the next item that still SHOWS: a hidden one is never built, and the list drops a
                // jump to it uncorrected (AgentVirtualItems' CorrectMotion), so only a shown target lands on its measured
                // place. None after it (the card was the last thing): the end.
                if (top != AgentVirtualItems::kNone && std::binary_search(view.diffTempItems.begin(), view.diffTempItems.end(), top))
                {
                    size_t next = top + 1;
                    while (next < view.model.items.size() && !_ItemShown(view, next))
                    {
                        ++next;
                    }
                    if (next < view.model.items.size())
                    {
                        view.virt->JumpToItem(next, 0.0);
                    }
                    else
                    {
                        view.virt->JumpToEnd();
                    }
                }
            }
            view.diffHideTemp = hide;
            // The outline's temporary entries (files, and turns that changed only temporary files) and its "N hidden" line.
            for (const auto& entry : view.outlineTempEntries)
            {
                if (entry)
                {
                    entry.Visibility(hide ? Visibility::Collapsed : Visibility::Visible);
                }
            }
            if (view.outlineTempNote)
            {
                view.outlineTempNote.Visibility(hide && view.diffTempFiles > 0 ? Visibility::Visible : Visibility::Collapsed);
            }
            // A lit entry may have just been hidden: the highlight is worked out again from nothing.
            if (view.outlineLit >= 0 && view.outlineLit < static_cast<int>(view.outlineTurns.size()))
            {
                const auto& lit = view.outlineTurns[static_cast<size_t>(view.outlineLit)].second;
                if (lit)
                {
                    lit.Background(_transparentBrush);
                    if (const auto label = lit.Content().try_as<TextBlock>())
                    {
                        label.Foreground(_diff.outlineTurn);
                    }
                }
            }
            view.outlineLit = -1;
        }
        _UpdateDiffTempButton(view);
        // The outline's turn entries may have just come or gone (a turn of only temporary files): the sync button dims while
        // none shows - nothing to follow - and lights again when one does (§3p).
        _UpdateDiffSyncButton(view);
        if (_open && _current == static_cast<int>(::Agentmaster::TranscriptView::Diff))
        {
            _UpdateStatus();
            _UpdateDiffOutlineHighlight(); // noexcept
            _PumpNow(); // noexcept: the screen the change opened up (or filled) is built before the next frame
        }
    }

    void AgentTranscriptOverlay::_UpdateDiffTempButton(LevelView& view)
    {
        if (!view.diffTempButton || !view.diffTempFace || !view.diffTempLabel)
        {
            return;
        }
        // Only a view with temporary files has something for the button to do (a notes-only view counts: its notes hide).
        // ⚠ The items alone decide, never the view's state: _ApplyLevelRender paints the button BEFORE it marks the view
        // Done, and a view that has not landed has no items (a reset view is a fresh LevelView).
        const bool any = !view.diffTempItems.empty();
        if (!any)
        {
            // DIMMED in place (the user's "also other toggle icons please", TRANSCRIPT_OVERLAY.md §3p; it used to collapse): a
            // hairline frame and the faint inactive word, whatever the remembered state - nothing to show or hide on this page,
            // and the click handler does nothing. The tip says so, and what the remembered choice does where there are some.
            view.diffTempButton.Visibility(Visibility::Visible);
            view.diffTempFace.Background(_transparentBrush);
            view.diffTempFace.BorderBrush(_diff.border);
            view.diffTempLabel.Foreground(_inactiveBrush);
            AgentSetTip(view.diffTempButton, winrt::hstring{ std::wstring{ L"No temp files on this page - nothing for this button to show or hide (files in a "
                                                                           L"session's scratchpad or in %TEMP%, named temp/\x2026).\n" } +
                                                             (_diffShowTemp ? L"Where there are some, they show - remembered for every window." :
                                                                              L"Where there are some, they are hidden - remembered for every window.") });
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(view.diffTempButton, winrt::hstring{ L"Temp files: none on this page" });
            return;
        }
        view.diffTempButton.Visibility(Visibility::Visible);
        // ON (shown): the ↵ toggle's tinted face. OFF (hidden): a hairline frame and dim words - still a button, plainly off.
        view.diffTempFace.Background(_diffShowTemp ? _toggleOnBrush : _transparentBrush);
        view.diffTempFace.BorderBrush(_diffShowTemp ? _toggleOnBorderBrush : _diff.border);
        view.diffTempLabel.Foreground(_diffShowTemp ? _bodyBrush : _dimBrush);
        const size_t count = view.diffTempFiles;
        const std::wstring files = count == 0 ? std::wstring{} : L" (" + std::to_wstring(count) + (count == 1 ? L" file)" : L" files)");
        AgentSetTip(view.diffTempButton, winrt::hstring{ std::wstring{ _diffShowTemp ? kDiffTempShownTip : kDiffTempHiddenTip } + files + L".\n" +
                                                         (_diffShowTemp ? kDiffTempClickHideTip : kDiffTempClickShowTip) });
        // The screen reader's name states the state (a click flips it), like the ↵ toggle's.
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(view.diffTempButton,
                                                                            winrt::hstring{ _diffShowTemp ? L"Temp files: shown" : L"Temp files: hidden" });
    }

    bool AgentTranscriptOverlay::_RememberedDiffShowTemp() noexcept
    {
        try
        {
            return ::Agentmaster::LoadAppSettings().transcriptOverlayDiffShowTemp;
        }
        catch (...)
        {
            // Rule #18. Recovery: shown (the default) - a failed settings read never hides a file.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered diff temp");
        }
        return true;
    }

    void AgentTranscriptOverlay::_RememberDiffShowTemp(bool show) noexcept
    {
        try
        {
            // FRESHEST disk, one field (the _RememberWrapLines recipe): never write a stale in-memory copy over a cog Save
            // or another window's settings change.
            auto settings = ::Agentmaster::LoadAppSettings();
            if (settings.transcriptOverlayDiffShowTemp != show)
            {
                settings.transcriptOverlayDiffShowTemp = show;
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing - the page already switched; only the remembered state is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember diff temp");
        }
    }

    // ---- the Diff tab's scroll sync and its splitter (TRANSCRIPT_OVERLAY.md §3l "Scroll sync") ----

    size_t AgentTranscriptOverlay::_DominantDiffTurn(LevelView& view) noexcept
    {
        constexpr size_t none = static_cast<size_t>(-1);
        try
        {
            const auto& turns = view.diffTurnItems;
            if (turns.empty() || !view.virt || !view.scroll)
            {
                view.diffDominant = none;
                return none;
            }
            // The list's own coordinates (the ones ItemAtTop and its jumps speak): the turns' tops from its tree - measured
            // where built, estimated elsewhere - against the scroll view's offset and viewport.
            const double viewTop = view.scroll.VerticalOffset();
            const double viewHeight = view.scroll.ViewportHeight();
            const double end = view.virt->TotalHeight();
            const auto topOf = [&](size_t k) { return view.virt->ItemOffset(turns[k]); };
            const auto bottomOf = [&](size_t k) { return k + 1 < turns.size() ? topOf(k + 1) : end; };
            // The first turn that ends below the viewport's top (the tops rise with the items): a binary search, so a
            // thousand-turn session costs a few tree reads per frame of a scroll, never a walk of every turn.
            size_t lo = 0;
            size_t hi = turns.size();
            while (lo < hi)
            {
                const size_t mid = lo + (hi - lo) / 2;
                if (bottomOf(mid) <= viewTop)
                {
                    lo = mid + 1;
                }
                else
                {
                    hi = mid;
                }
            }
            std::vector<DiffTurnOnScreen> onScreen;
            onScreen.reserve(4);
            // What comes BEFORE the first turn (the Session chain list, a fork's note) competes too, as the pseudo-turn
            // turns.size(): while it fills most of the screen no turn is lit, as before the first heading reached the top.
            if (const double firstTop = topOf(0); firstTop > viewTop)
            {
                onScreen.push_back(DiffTurnOnScreen{ turns.size(), DiffSpanShare(0.0, firstTop, viewTop, viewHeight) });
            }
            for (size_t k = lo; k < turns.size(); ++k)
            {
                const double top = topOf(k);
                if (top >= viewTop + viewHeight)
                {
                    break; // below the screen: so is every later turn
                }
                onScreen.push_back(DiffTurnOnScreen{ k, DiffSpanShare(top, bottomOf(k), viewTop, viewHeight) });
            }
            view.diffDominant = DiffDominantTurn(onScreen, view.diffDominant);
            return view.diffDominant;
        }
        catch (...)
        {
            // Rule #18 (throttled). Recovery: the turn lit before keeps the light until the next scroll.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff dominant turn");
            return view.diffDominant;
        }
    }

    void AgentTranscriptOverlay::_GlideDiffOutlineTo(LevelView& view, const Button& entry) noexcept
    {
        try
        {
            if (!_diffSyncOutline || !view.outlineScroll || !view.outline || !entry || entry.ActualHeight() <= 0.0)
            {
                return; // following is off, or the entry has no place yet (not laid out, or hidden)
            }
            const double y = entry.TransformToVisual(view.outline).TransformPoint(winrt::Windows::Foundation::Point{ 0.0f, 0.0f }).Y;
            const double target = DiffOutlineTopThirdOffset(y, view.outlineScroll.ViewportHeight(), view.outlineScroll.ScrollableHeight());
            if (std::fabs(target - view.outlineScroll.VerticalOffset()) < 1.0)
            {
                return; // already there: no animation started for nothing
            }
            // WITH the scroll view's own animation (disableAnimation false): the outline glides - the "gently" of the ask -
            // where the page itself never animates (its jumps must land at once to be corrected).
            view.outlineScroll.ChangeView(nullptr, target, nullptr, false);
        }
        catch (...)
        {
            // Rule #18 (throttled). Recovery: the outline stays where it is; the next change of the lit turn glides again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline glide");
        }
    }

    void AgentTranscriptOverlay::_SetDiffSyncOutline(bool on, bool remember, std::wstring_view why) noexcept
    {
        const bool changed = on != _diffSyncOutline;
        _diffSyncOutline = on; // FIRST: the next highlight pass follows it, whatever fails below
        if (remember)
        {
            _RememberDiffSyncOutline(on); // noexcept: a failed write is logged and costs only the remembered state
        }
        try
        {
            auto& view = _levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)];
            _UpdateDiffSyncButton(view);
            // Turned on: catch up at once - the lit entry glides to the top third now, not at the next change of turn.
            if (on && changed && view.outlineLit >= 0 && view.outlineLit < static_cast<int>(view.outlineTurns.size()))
            {
                _GlideDiffOutlineTo(view, view.outlineTurns[static_cast<size_t>(view.outlineLit)].second); // noexcept
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the button keeps its old look until the next flip or open; the flag already moved.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff sync");
        }
        if (changed)
        {
            try
            {
                ::Agentmaster::LogNav(L"transcript-diff-sync " + ::Agentmaster::ShortId(_source.sessionId) + (on ? L" on (" : L" off (") +
                                      std::wstring{ why } + (remember ? L", remembered)" : L")"));
            }
            catch (...)
            {
                // Rule #18. Recovery: none needed - only the trail line is missing.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff sync log");
            }
        }
    }

    void AgentTranscriptOverlay::_UpdateDiffSyncButton(LevelView& view)
    {
        if (!view.diffSyncButton || !view.diffSyncFace || !view.diffSyncGlyph)
        {
            return;
        }
        if (!_DiffOutlineFollowable(view))
        {
            // DIMMED in place (the user's "also other toggle icons please", TRANSCRIPT_OVERLAY.md §3p): the outline shows no
            // turn to follow (no turn changed a file, the temp button hides every entry, or nothing has rendered yet) - a
            // hairline frame and the faint inactive glyph, whatever the remembered state; the click handler does nothing.
            view.diffSyncFace.Background(_transparentBrush);
            view.diffSyncFace.BorderBrush(_diff.border);
            view.diffSyncGlyph.Foreground(_inactiveBrush);
            AgentSetTip(view.diffSyncButton, winrt::hstring{ std::wstring{ L"The outline lists no turn on this page - nothing for it to follow.\n" } +
                                                             (_diffSyncOutline ? L"Where it lists turns, it follows the page - remembered for every window." :
                                                                                 L"Where it lists turns, it stays where you leave it - remembered for every window.") });
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(view.diffSyncButton, winrt::hstring{ L"Outline follows the page: nothing to follow" });
            return;
        }
        // ON: the ↵ toggle's tinted face (and the temp button's). OFF: a hairline frame and a dim glyph.
        view.diffSyncFace.Background(_diffSyncOutline ? _toggleOnBrush : _transparentBrush);
        view.diffSyncFace.BorderBrush(_diffSyncOutline ? _toggleOnBorderBrush : _diff.border);
        view.diffSyncGlyph.Foreground(_diffSyncOutline ? _bodyBrush : _dimBrush);
        AgentSetTip(view.diffSyncButton, winrt::hstring{ _diffSyncOutline ? kDiffSyncOnTip : kDiffSyncOffTip });
        // The screen reader's name states the state (a click flips it), like the ↵ and temp toggles'.
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(view.diffSyncButton,
                                                                            winrt::hstring{ _diffSyncOutline ? L"Outline follows the page: on" :
                                                                                                               L"Outline follows the page: off" });
    }

    bool AgentTranscriptOverlay::_DiffOutlineFollowable(const LevelView& view) noexcept
    {
        try
        {
            // A turn entry that SHOWS: the temp button collapses the entries of turns whose files are all temporary, so a page
            // whose every change is a temporary file has entries, none of them on screen - nothing to follow either.
            return std::any_of(view.outlineTurns.begin(), view.outlineTurns.end(), [](const std::pair<int, Button>& entry) {
                return entry.second && entry.second.Visibility() == Visibility::Visible;
            });
        }
        catch (...)
        {
            // Rule #18 (throttled). Recovery: "nothing to follow" - the button dims until its next paint asks again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline followable");
            return false;
        }
    }

    bool AgentTranscriptOverlay::_RememberedDiffSyncOutline() noexcept
    {
        try
        {
            return ::Agentmaster::LoadAppSettings().transcriptOverlayDiffSyncOutline;
        }
        catch (...)
        {
            // Rule #18. Recovery: following (the default) - "checked by default".
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered diff sync");
        }
        return true;
    }

    void AgentTranscriptOverlay::_RememberDiffSyncOutline(bool on) noexcept
    {
        try
        {
            // FRESHEST disk, one field (the _RememberWrapLines recipe).
            auto settings = ::Agentmaster::LoadAppSettings();
            if (settings.transcriptOverlayDiffSyncOutline != on)
            {
                settings.transcriptOverlayDiffSyncOutline = on;
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing - the outline already switched; only the remembered state is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember diff sync");
        }
    }

    void AgentTranscriptOverlay::_ApplyDiffOutlineWidth(LevelView& view)
    {
        if (!view.outlineColumn)
        {
            return;
        }
        // The body's width when it is known (the frame laid out), else 0: ClampDiffOutlineWidth then caps at its absolute
        // limit, and the frame's first SizeChanged clamps it to the body.
        const double body = view.frame ? view.frame.ActualWidth() : 0.0;
        const double width = ClampDiffOutlineWidth(_diffOutlineWidth, body);
        const auto current = view.outlineColumn.Width();
        if (current.GridUnitType == GridUnitType::Pixel && std::fabs(current.Value - width) < 0.5)
        {
            return; // unchanged: no re-layout (a resize asks this at every step)
        }
        view.outlineColumn.Width(GridLength{ width, GridUnitType::Pixel });
    }

    double AgentTranscriptOverlay::_RememberedDiffOutlineWidth() noexcept
    {
        try
        {
            return ClampDiffOutlineWidth(::Agentmaster::LoadAppSettings().transcriptOverlayDiffOutlineWidth, 0.0);
        }
        catch (...)
        {
            // Rule #18. Recovery: the default width.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered diff outline width");
        }
        return kDiffOutlineWidth;
    }

    void AgentTranscriptOverlay::_RememberDiffOutlineWidth(double width) noexcept
    {
        try
        {
            // FRESHEST disk, one field (the _RememberWrapLines recipe); the default is stored as itself (a double-click
            // back to it is a choice too), rounded to a whole DIP so a sub-pixel jiggle writes nothing.
            const double rounded = std::round(width);
            auto settings = ::Agentmaster::LoadAppSettings();
            if (std::fabs(settings.transcriptOverlayDiffOutlineWidth - rounded) >= 0.5)
            {
                settings.transcriptOverlayDiffOutlineWidth = rounded;
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing - the outline already has its width; only the remembered width is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember diff outline width");
        }
    }

    void AgentTranscriptOverlay::_WireDiffOutlineSplitter(LevelView& view)
    {
        if (!view.outlineSplitter)
        {
            return;
        }
        // Every handler reaches the overlay weakly and the Diff view by its slot (_levels[Diff]: a view reset by ↻ is a new
        // LevelView in the same slot, with a new splitter - an old one out of the tree raises nothing), and none captures its
        // own element (CLAUDE.md "A handler that captures its own element"): the splitter comes as `sender`.
        const auto diffView = [](AgentTranscriptOverlay& self) -> LevelView& { return self._levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)]; };
        // Hover: the resize cursor and the hairline lit, so the line reads as something to grab.
        view.outlineSplitter.PointerEntered([weak = get_weak(), diffView](const winrt::Windows::Foundation::IInspectable&, const PointerRoutedEventArgs&) {
            try
            {
                if (const auto self = weak.get())
                {
                    SetDiffSplitterCursor(true);
                    if (auto& v = diffView(*self); v.outlineRule)
                    {
                        v.outlineRule.Background(self->_toggleOnBorderBrush);
                    }
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff splitter enter"); // only the hover look is missing
            }
        });
        view.outlineSplitter.PointerExited([weak = get_weak(), diffView](const winrt::Windows::Foundation::IInspectable&, const PointerRoutedEventArgs&) {
            try
            {
                if (const auto self = weak.get())
                {
                    auto& v = diffView(*self);
                    if (v.outlineDragging)
                    {
                        return; // mid-drag the pointer runs ahead of the thin strip: keep the cursor and the light
                    }
                    SetDiffSplitterCursor(false);
                    if (v.outlineRule)
                    {
                        v.outlineRule.Background(self->_diff.outlineRule);
                    }
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff splitter exit"); // the hover look may linger until the next exit
            }
        });
        // Press: pin the start - the pointer's x in the frame and the column's width - and capture the pointer, so the drag
        // follows it beyond the strip (over the page, over the outline) until the release. Left button (or a touch / pen).
        view.outlineSplitter.PointerPressed([weak = get_weak(), diffView](const winrt::Windows::Foundation::IInspectable& sender, const PointerRoutedEventArgs& e) {
            try
            {
                const auto self = weak.get();
                const auto strip = sender.try_as<UIElement>();
                if (!self || !strip)
                {
                    return;
                }
                auto& v = diffView(*self);
                if (!v.frame || !v.outlineColumn)
                {
                    return;
                }
                const auto point = e.GetCurrentPoint(v.frame);
                if (!point.Properties().IsLeftButtonPressed())
                {
                    return; // a right or middle press is no drag (a finger's or a pen's contact reads as the left button)
                }
                v.outlineDragging = true;
                v.outlineDragStartX = point.Position().X;
                v.outlineDragStartWidth = v.outlineColumn.ActualWidth();
                strip.CapturePointer(e.Pointer());
                SetDiffSplitterCursor(true);
                e.Handled(true);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff splitter press"); // no drag starts
            }
        });
        // Move: the width from the pinned start (1:1 with the pointer, never from the column's own re-layout), clamped.
        view.outlineSplitter.PointerMoved([weak = get_weak(), diffView](const winrt::Windows::Foundation::IInspectable&, const PointerRoutedEventArgs& e) {
            try
            {
                const auto self = weak.get();
                if (!self)
                {
                    return;
                }
                auto& v = diffView(*self);
                if (!v.outlineDragging)
                {
                    SetDiffSplitterCursor(true); // hovering: re-assert the resize cursor (an element below may have set another)
                    return;
                }
                if (!v.frame || !v.outlineColumn)
                {
                    return;
                }
                const double x = e.GetCurrentPoint(v.frame).Position().X;
                const double width = ClampDiffOutlineWidth(v.outlineDragStartWidth + (x - v.outlineDragStartX), v.frame.ActualWidth());
                if (std::fabs(width - self->_diffOutlineWidth) >= 0.5)
                {
                    self->_diffOutlineWidth = width;
                    v.outlineColumn.Width(GridLength{ width, GridUnitType::Pixel });
                }
                e.Handled(true);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff splitter move"); // the width stays where it got to
            }
        });
        // The end - a release, or a lost capture (Alt+Tab, a dialog): the width is remembered for every window, the strip
        // lets go of the pointer, and the hover look stays only while the pointer is still on the strip.
        const auto endDrag = [weak = get_weak(), diffView](const winrt::Windows::Foundation::IInspectable& sender, const PointerRoutedEventArgs& e) {
            try
            {
                const auto self = weak.get();
                if (!self)
                {
                    return;
                }
                auto& v = diffView(*self);
                if (!v.outlineDragging)
                {
                    return; // the capture-lost echo of our own release, or a stray event
                }
                v.outlineDragging = false; // FIRST: the re-entrant CaptureLost of the release below is then a no-op
                if (const auto strip = sender.try_as<UIElement>())
                {
                    strip.ReleasePointerCaptures();
                }
                if (std::fabs(self->_diffOutlineWidth - v.outlineDragStartWidth) >= 0.5)
                {
                    _RememberDiffOutlineWidth(self->_diffOutlineWidth); // noexcept
                    ::Agentmaster::LogNav(L"transcript-diff-outline-width " + ::Agentmaster::ShortId(self->_source.sessionId) + L" " +
                                          std::to_wstring(std::lround(self->_diffOutlineWidth)) + L" (dragged, remembered)");
                }
                // Still over the strip: keep the resize cursor and the light; off it: the arrow and the plain hairline.
                bool over = false;
                if (const auto strip = sender.try_as<FrameworkElement>())
                {
                    const auto p = e.GetCurrentPoint(strip).Position();
                    over = p.X >= 0 && p.Y >= 0 && p.X < strip.ActualWidth() && p.Y < strip.ActualHeight();
                }
                SetDiffSplitterCursor(over);
                if (v.outlineRule && !over)
                {
                    v.outlineRule.Background(self->_diff.outlineRule);
                }
                e.Handled(true);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff splitter release"); // the drag ended; the width may not be remembered
            }
        };
        view.outlineSplitter.PointerReleased(endDrag);
        view.outlineSplitter.PointerCaptureLost(endDrag);
        // A double-click puts the default width back (and remembers it: the default is a choice too).
        view.outlineSplitter.DoubleTapped([weak = get_weak(), diffView](const winrt::Windows::Foundation::IInspectable&, const DoubleTappedRoutedEventArgs& e) {
            try
            {
                if (const auto self = weak.get())
                {
                    self->_diffOutlineWidth = kDiffOutlineWidth;
                    self->_ApplyDiffOutlineWidth(diffView(*self));
                    _RememberDiffOutlineWidth(kDiffOutlineWidth); // noexcept
                    ::Agentmaster::LogNav(L"transcript-diff-outline-width " + ::Agentmaster::ShortId(self->_source.sessionId) + L" default (double-click, remembered)");
                    e.Handled(true);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff splitter double-click"); // the width stays
            }
        });
    }

    // ---- code highlighting (TRANSCRIPT_OVERLAY.md §3o) ----

    void AgentTranscriptOverlay::_CollectCodeJobs(const std::vector<::Agentmaster::MdBlock>& blocks,
                                                  const ::Agentmaster::TranscriptItemModel& model,
                                                  const std::vector<std::shared_ptr<DiffCard>>& cards,
                                                  LevelRender& out)
    {
        out.codeJobs.clear();
        size_t nextCard = 0; // cards are in model.cards order = item order: walked side by side with the items
        for (size_t i = 0; i < model.items.size(); ++i)
        {
            const auto& item = model.items[i];
            if (item.kind == ::Agentmaster::TranscriptItemKind::DiffCard)
            {
                // (A null entry - never made by _PrepareDiffCards - is stepped over, so it cannot stall the walk.)
                while (nextCard < cards.size() && (!cards[nextCard] || cards[nextCard]->item < i))
                {
                    ++nextCard;
                }
                if (nextCard >= cards.size() || cards[nextCard]->item != i)
                {
                    continue;
                }
                auto& card = *cards[nextCard];
                // The card's language from its file on disk, else from the name it shows ("temp/x.py" keeps its extension).
                // A file of unknown kind stays plain: a guess on a log's diff would color nonsense.
                card.language = CodeLanguageForPath(card.filePath.empty() ? card.shown : card.filePath);
                if (card.language.empty())
                {
                    continue;
                }
                card.sideRows.assign(card.hunks.size(), {});
                for (size_t h = 0; h < card.hunks.size(); ++h)
                {
                    const auto& rows = card.hunks[h].rows;
                    bool hasNew = false;
                    bool hasOld = false;
                    for (const auto& row : rows)
                    {
                        const wchar_t mark = row.empty() ? L' ' : row[0];
                        hasNew = hasNew || mark == L' ' || mark == L'+';
                        hasOld = hasOld || mark == L'-';
                    }
                    // Each side whole, so a string or a comment spanning rows is one; only the sides some row draws. Answered
                    // per line (splitLines: the cut is made on the highlighter thread), and which row each line is stays in the
                    // card's model (sideRows), so the UI thread only moves the lines to their rows.
                    if (hasNew)
                    {
                        out.codeJobs.push_back(::Agentmaster::CodeJob{ CodeKey(kCodeKeyCardNew, i, h), DiffHunkSideText(rows, true, card.sideRows[h][0]), card.language, false, true });
                    }
                    if (hasOld)
                    {
                        out.codeJobs.push_back(::Agentmaster::CodeJob{ CodeKey(kCodeKeyCardOld, i, h), DiffHunkSideText(rows, false, card.sideRows[h][1]), card.language, false, true });
                    }
                }
                continue;
            }
            if (item.kind != ::Agentmaster::TranscriptItemKind::Block || item.block >= blocks.size())
            {
                continue;
            }
            const auto& block = blocks[item.block];
            if (block.kind != ::Agentmaster::MdBlockKind::Code || block.code.empty())
            {
                continue;
            }
            // The fence's language; a fence that names none is guessed within the guess bounds, "plaintext" never.
            std::string language = CodeFenceLanguage(block.info);
            const bool guess = language.empty() && CodeGuessable(block.code);
            if (language == "plaintext" || (language.empty() && !guess))
            {
                continue;
            }
            out.codeJobs.push_back(::Agentmaster::CodeJob{ CodeKey(kCodeKeyBlock, i, 0), block.code, std::move(language), guess });
        }
    }

    void AgentTranscriptOverlay::_SubmitCodeHighlights(int level, std::vector<::Agentmaster::CodeJob>&& jobs)
    {
        auto& view = _levels[static_cast<size_t>(level)];
        _CancelCodeWork(view); // an older batch of this view (a box click re-rendered it) has nothing left to color
        if (jobs.empty() || !_dispatcher)
        {
            return;
        }
        // The code the reader sees first goes first (the thread works the batch in order): a view opens at its top, which
        // document order already serves - except one a box click re-rendered, which opens at the reader's turn: its jobs are
        // rotated to start there, the code above it last.
        if (view.pendingTurnJump > 0)
        {
            if (const size_t start = _TurnItem(view, view.pendingTurnJump, true); start != AgentVirtualItems::kNone)
            {
                const auto first = std::find_if(jobs.begin(), jobs.end(), [start](const ::Agentmaster::CodeJob& job) { return CodeKeyItem(job.key) >= start; });
                std::rotate(jobs.begin(), first, jobs.end());
            }
        }
        view.codeCancel = std::make_shared<std::atomic<bool>>(false);
        auto batch = std::make_shared<::Agentmaster::CodeBatch>();
        batch->jobs = std::move(jobs);
        batch->cancelled = view.codeCancel;
        batch->label = L"transcript " + ::Agentmaster::ShortId(_source.sessionId) + L" " + std::wstring{ ::Agentmaster::TranscriptViewName(level) };
        // Called on the HIGHLIGHTER thread: it only queues a dispatcher item - the chunk is applied on the UI thread, checked
        // there against the stamps it was submitted under (the overlay may have moved on). Holds the overlay weakly.
        batch->deliver = [weak = get_weak(), dispatcher = _dispatcher, level, generation = _generation, epoch = _viewEpochs[static_cast<size_t>(level)]](
                             std::vector<::Agentmaster::CodeJobResult>&& results, bool) {
            if (results.empty())
            {
                return;
            }
            auto chunk = std::make_shared<std::vector<::Agentmaster::CodeJobResult>>(std::move(results));
            dispatcher.TryEnqueue(DispatcherQueuePriority::Low, [weak, level, generation, epoch, chunk]() {
                if (const auto self = weak.get())
                {
                    self->_ApplyCodeHighlights(level, generation, epoch, std::move(*chunk)); // noexcept
                }
            });
        };
        ::Agentmaster::SubmitCodeBatch(std::move(batch)); // noexcept: returns at once
    }

    void AgentTranscriptOverlay::_ApplyCodeHighlights(int level, uint64_t generation, uint64_t epoch, std::vector<::Agentmaster::CodeJobResult>&& results) noexcept
    {
        try
        {
            if (generation != _generation || level < 0 || level >= static_cast<int>(_levels.size()) || epoch != _viewEpochs[static_cast<size_t>(level)])
            {
                return; // retargeted, refreshed, closed or re-rendered since: these colors describe nothing on screen
            }
            auto& view = _levels[static_cast<size_t>(level)];
            if (view.state != LevelState::Done)
            {
                return;
            }
            for (auto& result : results)
            {
                if (!result.highlighted)
                {
                    continue;
                }
                const uint64_t kind = CodeKeyKind(result.key);
                const size_t item = CodeKeyItem(result.key);
                if (kind == kCodeKeyBlock)
                {
                    auto& runs = view.codeRuns[item];
                    runs = std::move(result.runs);
                    // Built: its text block takes the colors where it stands - the same characters, so nothing moves.
                    if (const auto built = view.codeTexts.find(item); built != view.codeTexts.end() && built->second && item < view.model.items.size() &&
                                                                      view.model.items[item].block < view.blocks.size())
                    {
                        try
                        {
                            _SetCodeBlockText(built->second, view.blocks[view.model.items[item].block], &runs);
                        }
                        catch (...)
                        {
                            // Rule #18 (throttled). Recovery: this block keeps its look until its next build (the model has
                            // its colors); the rest of the chunk still applies.
                            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay code recolor");
                        }
                    }
                    continue;
                }
                if (kind != kCodeKeyCardNew && kind != kCodeKeyCardOld)
                {
                    continue;
                }
                const auto card = _CardOfItem(view, item);
                const size_t h = CodeKeyHunk(result.key);
                if (!card || h >= card->hunks.size() || h >= card->sideRows.size())
                {
                    continue;
                }
                const auto& rows = card->hunks[h].rows;
                if (card->rowRuns.size() != card->hunks.size())
                {
                    card->rowRuns.assign(card->hunks.size(), {});
                }
                auto& hunkRuns = card->rowRuns[h];
                if (hunkRuns.size() != rows.size())
                {
                    hunkRuns.assign(rows.size(), {});
                }
                // The side's lines (cut on the highlighter thread) to their rows (sideRows, made with the job): a context row
                // takes the new side's (it is in both), a removed row the old side's. Moves only - no text work here.
                const bool newSide = kind == kCodeKeyCardNew;
                const auto& rowOfLine = card->sideRows[h][newSide ? 0 : 1];
                for (size_t line = 0; line < result.lines.size() && line < rowOfLine.size(); ++line)
                {
                    const size_t row = rowOfLine[line];
                    if (row >= rows.size())
                    {
                        continue;
                    }
                    const wchar_t mark = rows[row].empty() ? L' ' : rows[row][0];
                    if (newSide ? (mark == L' ' || mark == L'+') : mark == L'-')
                    {
                        hunkRuns[row] = std::move(result.lines[line]);
                    }
                }
                // Built: this side's rows take the colors in place (a card not built - or one whose body waits for its first
                // open - draws them at its build).
                try
                {
                    _RecolorCardRows(*card, h, newSide ? 0 : 1);
                }
                catch (...)
                {
                    // Rule #18 (throttled). Recovery: these rows keep their look until the card's next build (the model has
                    // their colors); the rest of the chunk still applies.
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay card recolor");
                }
            }
        }
        catch (...)
        {
            // Rule #18 (throttled). Recovery: the code keeps the look it has; the model holds what was applied, so its next
            // build (a scroll back to it) draws those colors.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay code highlight apply");
        }
    }

    void AgentTranscriptOverlay::_SubmitFileHighlight(const std::wstring& path, const std::shared_ptr<const std::vector<std::wstring>>& lines) noexcept
    {
        try
        {
            if (!lines || lines->empty() || !_dispatcher || _diffFileRuns.find(path) != _diffFileRuns.end())
            {
                return; // nothing read, or this file was asked for already
            }
            const std::string language = CodeLanguageForPath(path);
            if (language.empty())
            {
                return; // a file of unknown kind: its revealed lines stay plain
            }
            // The whole file as one text (its lines were split at '\n' with their CR dropped), within the highlight bound.
            size_t total = 0;
            for (const auto& line : *lines)
            {
                total += line.size() + 1;
                if (total > ::Agentmaster::kCodeHighlightMaxChars)
                {
                    return; // too big to color: its revealed lines stay plain
                }
            }
            std::wstring text;
            text.reserve(total);
            for (size_t i = 0; i < lines->size(); ++i)
            {
                if (i > 0)
                {
                    text += L'\n';
                }
                text += (*lines)[i];
            }
            if (!_diffFileCodeCancel)
            {
                _diffFileCodeCancel = std::make_shared<std::atomic<bool>>(false);
            }
            const size_t index = _diffFileCodePaths.size();
            _diffFileCodePaths.push_back(path);
            _diffFileRuns[path] = nullptr; // asked: no second job for it while this one runs
            auto batch = std::make_shared<::Agentmaster::CodeBatch>();
            // Answered per line (splitLines): the file's lines are what the revealed rows draw, and the cut is made on the
            // highlighter thread.
            batch->jobs.push_back(::Agentmaster::CodeJob{ CodeKey(kCodeKeyFile, index, 0), std::move(text), language, false, true });
            batch->cancelled = _diffFileCodeCancel;
            batch->label = L"transcript " + ::Agentmaster::ShortId(_source.sessionId) + L" expand file";
            batch->deliver = [weak = get_weak(), dispatcher = _dispatcher, generation = _generation](std::vector<::Agentmaster::CodeJobResult>&& results, bool) {
                if (results.empty())
                {
                    return;
                }
                auto chunk = std::make_shared<std::vector<::Agentmaster::CodeJobResult>>(std::move(results));
                dispatcher.TryEnqueue(DispatcherQueuePriority::Low, [weak, generation, chunk]() {
                    if (const auto self = weak.get())
                    {
                        self->_ApplyFileHighlight(generation, std::move(*chunk)); // noexcept
                    }
                });
            };
            ::Agentmaster::SubmitCodeBatch(std::move(batch)); // noexcept
        }
        catch (...)
        {
            // Rule #18. Recovery: this file's revealed lines stay plain.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay file highlight submit");
        }
    }

    void AgentTranscriptOverlay::_ApplyFileHighlight(uint64_t generation, std::vector<::Agentmaster::CodeJobResult>&& results) noexcept
    {
        try
        {
            if (generation != _generation || !_open)
            {
                return;
            }
            for (auto& result : results)
            {
                if (!result.highlighted || CodeKeyKind(result.key) != kCodeKeyFile)
                {
                    continue;
                }
                const size_t index = CodeKeyItem(result.key);
                if (index >= _diffFileCodePaths.size())
                {
                    continue;
                }
                const std::wstring path = _diffFileCodePaths[index];
                if (_diffFiles.find(path) == _diffFiles.end())
                {
                    continue; // the read was dropped since (a release): nothing shows its lines
                }
                // The file's lines, already cut on the highlighter thread (CodeJob::splitLines) - moved, no text work here.
                _diffFileRuns[path] = std::make_shared<const std::vector<std::vector<::Agentmaster::CodeRun>>>(std::move(result.lines));
                // Every BUILT card of this file recolors its revealed lines in place (hidden or not: no layout is read).
                auto& view = _levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)];
                if (view.state != LevelState::Done)
                {
                    continue;
                }
                for (const auto& card : view.diffCards)
                {
                    if (card && card->filePath == path && !card->revealedCode.empty())
                    {
                        try
                        {
                            _RecolorRevealedCode(*card);
                        }
                        catch (...)
                        {
                            // Rule #18 (throttled). Recovery: this card's revealed lines keep their look until its next build;
                            // the other cards of the file still recolor.
                            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay revealed recolor");
                        }
                    }
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the revealed lines stay plain.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay file highlight apply");
        }
    }

    std::vector<std::vector<::Agentmaster::CodeRun>> AgentTranscriptOverlay::_FileLineRuns(const std::wstring& path, int first, int last) const
    {
        std::vector<std::vector<::Agentmaster::CodeRun>> out;
        const auto known = _diffFileRuns.find(path);
        if (known == _diffFileRuns.end() || !known->second)
        {
            return out;
        }
        const auto& lines = *known->second;
        // The same clamp as DiffRevealRows: the rows and their runs stay parallel.
        for (int j = (std::max)(first, 0); j < last && j < static_cast<int>(lines.size()); ++j)
        {
            out.push_back(lines[static_cast<size_t>(j)]);
        }
        return out;
    }

    SolidColorBrush AgentTranscriptOverlay::_CodeTextBrush() const
    {
        if (!_codeThemeTextBrush)
        {
            const auto& theme = _codeTheme ? *_codeTheme : ::Agentmaster::FindCodeTheme(::Agentmaster::kDefaultCodeThemeId);
            _codeThemeTextBrush = SolidColorBrush{ ColorHelper::FromArgb(static_cast<uint8_t>(theme.text >> 24), static_cast<uint8_t>(theme.text >> 16),
                                                                         static_cast<uint8_t>(theme.text >> 8), static_cast<uint8_t>(theme.text)) };
        }
        return _codeThemeTextBrush;
    }

    void AgentTranscriptOverlay::_SetCodeText(const TextBlock& text, std::wstring_view code, const std::vector<::Agentmaster::CodeRun>* runs) const
    {
        text.Foreground(_CodeTextBrush());
        if (!runs || runs->empty())
        {
            text.Text(winrt::hstring{ code });
            return;
        }
        const auto& theme = _codeTheme ? *_codeTheme : ::Agentmaster::FindCodeTheme(::Agentmaster::kDefaultCodeThemeId);
        constexpr size_t scopes = ::Agentmaster::kCodeScopeCount;
        if (_codeLooks.size() != scopes * scopes)
        {
            _codeLooks.assign(scopes * scopes, CodeLook{});
        }
        auto inlines = text.Inlines();
        // A recolor in place: whatever the block holds - its plain text (one implicit run) or another theme's runs - goes
        // first, or the colored runs would be appended after it.
        inlines.Clear();
        const auto appendPlain = [&inlines, code](size_t from, size_t to) {
            if (to > from)
            {
                Run run;
                run.Text(winrt::hstring{ code.substr(from, to - from) });
                inlines.Append(run); // the block's Foreground: the theme's text
            }
        };
        size_t at = 0;
        for (const auto& coded : *runs)
        {
            const size_t start = (std::max)(at, (std::min)(static_cast<size_t>(coded.start), code.size()));
            const size_t end = (std::min)(static_cast<size_t>(coded.start) + coded.length, code.size());
            if (end <= start)
            {
                continue; // clipped away (a cut line), or overlapping the run before (never from ParseHighlightHtml)
            }
            appendPlain(at, start);
            const auto scope = static_cast<size_t>(coded.scope);
            const auto outer = static_cast<size_t>(coded.outer);
            if (scope >= scopes || outer >= scopes)
            {
                appendPlain(start, end);
                at = end;
                continue;
            }
            // One brush per (scope, outer) look of the theme, made on first use and shared by every run of it.
            auto& look = _codeLooks[scope * scopes + outer];
            if (!look.brush)
            {
                const auto style = ::Agentmaster::ResolveCodeStyle(theme, coded.scope, coded.outer);
                look.brush = SolidColorBrush{ ColorHelper::FromArgb(static_cast<uint8_t>(style.argb >> 24), static_cast<uint8_t>(style.argb >> 16),
                                                                    static_cast<uint8_t>(style.argb >> 8), static_cast<uint8_t>(style.argb)) };
                look.flags = style.flags;
            }
            Run run;
            run.Text(winrt::hstring{ code.substr(start, end - start) });
            run.Foreground(look.brush);
            if ((look.flags & ::Agentmaster::kCodeBold) != 0)
            {
                run.FontWeight(winrt::Windows::UI::Text::FontWeights::Bold());
            }
            if ((look.flags & ::Agentmaster::kCodeItalic) != 0)
            {
                run.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            }
            if ((look.flags & ::Agentmaster::kCodeUnderline) != 0)
            {
                run.TextDecorations(winrt::Windows::UI::Text::TextDecorations::Underline);
            }
            inlines.Append(run);
            at = end;
        }
        appendPlain(at, code.size());
    }

    void AgentTranscriptOverlay::_SetCodeTheme(std::wstring_view id, bool remember, std::wstring_view why) noexcept
    {
        try
        {
            const auto& theme = ::Agentmaster::FindCodeTheme(id);
            const bool changed = _codeTheme != &theme;
            _codeTheme = &theme; // FIRST: whatever fails below, the next build draws in it
            if (remember)
            {
                _RememberCodeTheme(theme.id); // noexcept
            }
            if (!changed)
            {
                return;
            }
            _codeLooks.clear();
            _codeThemeTextBrush = nullptr;
            if (_codeThemeButton)
            {
                AgentSetTip(_codeThemeButton, winrt::hstring{ CodeThemeTip(theme) });
            }
            ::Agentmaster::LogNav(L"transcript-code-theme " + ::Agentmaster::ShortId(_source.sessionId) + L" " + std::wstring{ theme.id } + L" (" +
                                  std::wstring{ why } + (remember ? L", remembered)" : L")"));
            // The view on screen is recolored now, in place (each view's codeTheme still names the old theme, so this one
            // differs); every hidden one catches up at its first pump on screen.
            if (_open && _current >= 0 && _current < static_cast<int>(_levels.size()))
            {
                _SyncCodeTheme(_levels[static_cast<size_t>(_current)]); // noexcept
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the theme already moved; the code on screen catches up at its next build.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay code theme");
        }
    }

    void AgentTranscriptOverlay::_SyncCodeTheme(LevelView& view) noexcept
    {
        try
        {
            if (view.codeTheme == _codeTheme || view.state != LevelState::Done)
            {
                return;
            }
            _RecolorRealizedCode(view);
            view.codeTheme = _codeTheme; // after the recolor: a throw above leaves the mark, so the next pump retries
        }
        catch (...)
        {
            // Rule #18. Recovery: the view keeps the colors it has; it stays marked, so its next pump tries again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay sync code theme");
        }
    }

    void AgentTranscriptOverlay::_RecolorRealizedCode(LevelView& view)
    {
        if (view.state != LevelState::Done)
        {
            return;
        }
        // The built code blocks: their text blocks, each from its block and its runs (none yet: the theme's text color).
        for (const auto& [item, text] : view.codeTexts)
        {
            if (!text || item >= view.model.items.size() || view.model.items[item].block >= view.blocks.size())
            {
                continue;
            }
            const auto runs = view.codeRuns.find(item);
            _SetCodeBlockText(text, view.blocks[view.model.items[item].block], runs == view.codeRuns.end() ? nullptr : &runs->second);
        }
        // The built Diff cards: every row of every hunk, and the revealed lines (a card not built has no text blocks).
        for (const auto& card : view.diffCards)
        {
            if (!card || card->rowCode.empty())
            {
                continue;
            }
            for (size_t h = 0; h < card->rowCode.size(); ++h)
            {
                _RecolorCardRows(*card, h, -1);
            }
            _RecolorRevealedCode(*card);
        }
    }

    void AgentTranscriptOverlay::_SetCodeBlockText(const TextBlock& text, const ::Agentmaster::MdBlock& block, const std::vector<::Agentmaster::CodeRun>* runs) const
    {
        if (runs && !runs->empty())
        {
            _SetCodeText(text, block.code, runs);
            if (block.truncated)
            {
                // The view capped the block: its note after the colored code, in the theme's text color.
                Run cut;
                cut.Text(winrt::hstring{ kCutNote });
                text.Inlines().Append(cut);
            }
            return;
        }
        text.Foreground(_CodeTextBrush());
        text.Text(block.truncated ? winrt::hstring{ block.code + kCutNote } : winrt::hstring{ block.code });
    }

    void AgentTranscriptOverlay::_RecolorCardRows(DiffCard& card, size_t hunk, int side) const
    {
        if (hunk >= card.rowCode.size() || hunk >= card.hunks.size())
        {
            return; // not built (or no such hunk)
        }
        const auto& rows = card.hunks[hunk].rows;
        const auto& texts = card.rowCode[hunk];
        const std::vector<std::vector<::Agentmaster::CodeRun>>* runs = hunk < card.rowRuns.size() && card.rowRuns[hunk].size() == rows.size() ? &card.rowRuns[hunk] : nullptr;
        for (size_t r = 0; r < texts.size() && r < rows.size(); ++r)
        {
            if (!texts[r])
            {
                continue; // a "\ No newline" row: the diff's own note, never code
            }
            const wchar_t mark = rows[r].empty() ? L' ' : rows[r][0];
            // Only the rows the answer colored: the new side is its context and added rows, the old side its removed rows.
            if ((side == 0 && mark != L' ' && mark != L'+') || (side == 1 && mark != L'-'))
            {
                continue;
            }
            // The text exactly as _MakeDiffLines drew it (the row without its mark, through DiffDisplayLine), so the runs'
            // offsets fall on the same characters.
            const std::wstring_view source = rows[r].empty() ? std::wstring_view{} : std::wstring_view{ rows[r] }.substr(1);
            _SetCodeText(texts[r], DiffDisplayLine(source), runs ? &(*runs)[r] : nullptr);
        }
    }

    void AgentTranscriptOverlay::_RecolorRevealedCode(DiffCard& card) const
    {
        if (card.revealedCode.empty())
        {
            return;
        }
        const auto file = _diffFiles.find(card.filePath);
        if (file == _diffFiles.end() || !file->second)
        {
            return; // the read is gone (a release): its lines are not on screen either
        }
        const auto runs = _diffFileRuns.find(card.filePath);
        const auto* lineRuns = runs != _diffFileRuns.end() && runs->second ? runs->second.get() : nullptr;
        const auto& lines = *file->second;
        for (const auto& [line, text] : card.revealedCode)
        {
            if (!text || line < 0 || static_cast<size_t>(line) >= lines.size())
            {
                continue;
            }
            const auto at = static_cast<size_t>(line);
            _SetCodeText(text, DiffDisplayLine(lines[at]), lineRuns && at < lineRuns->size() ? &(*lineRuns)[at] : nullptr);
        }
    }

    void AgentTranscriptOverlay::_NoteRevealedCode(DiffCard& card, int firstLine, const std::vector<TextBlock>& texts)
    {
        const int first = (std::max)(firstLine, 0); // DiffRevealRows' and _FileLineRuns' clamp: the k-th text is this + k
        for (size_t k = 0; k < texts.size(); ++k)
        {
            if (texts[k])
            {
                card.revealedCode.emplace_back(first + static_cast<int>(k), texts[k]);
            }
        }
    }

    void AgentTranscriptOverlay::_FillCodeThemeMenu(const MenuFlyout& menu)
    {
        menu.Items().Clear();
        for (const auto& theme : ::Agentmaster::kCodeThemes)
        {
            ToggleMenuFlyoutItem entry;
            entry.Text(winrt::hstring{ theme.name });
            entry.IsChecked(_codeTheme == &theme);
            entry.Click([weak = get_weak(), id = std::wstring{ theme.id }](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                if (const auto self = weak.get())
                {
                    self->_SetCodeTheme(id, true, L"menu"); // noexcept
                }
            });
            menu.Items().Append(entry);
        }
    }

    std::wstring AgentTranscriptOverlay::_RememberedCodeTheme() noexcept
    {
        try
        {
            return ::Agentmaster::LoadAppSettings().transcriptOverlayCodeTheme;
        }
        catch (...)
        {
            // Rule #18. Recovery: the default theme.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remembered code theme");
        }
        return std::wstring{ ::Agentmaster::kDefaultCodeThemeId };
    }

    void AgentTranscriptOverlay::_RememberCodeTheme(std::wstring_view id) noexcept
    {
        try
        {
            // FRESHEST disk, one field (the _RememberWrapLines recipe).
            auto settings = ::Agentmaster::LoadAppSettings();
            if (settings.transcriptOverlayCodeTheme != id)
            {
                settings.transcriptOverlayCodeTheme = std::wstring{ id };
                ::Agentmaster::SaveAppSettings(settings);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing - the code already switched; only the remembered pick is lost.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay remember code theme");
        }
    }

    void AgentTranscriptOverlay::_CancelCodeWork(LevelView& view) noexcept
    {
        if (view.codeCancel)
        {
            view.codeCancel->store(true, std::memory_order_relaxed);
            view.codeCancel.reset();
        }
    }

    TextBlock AgentTranscriptOverlay::_MakeTextBlock(double fontSize) const
    {
        TextBlock text;
        text.FontSize(fontSize);
        text.Foreground(_bodyBrush);
        text.TextWrapping(TextWrapping::Wrap);
        text.IsTextSelectionEnabled(true);
        // The WT text menu (Copy / Select All), never the default: the default text flyout exists ONCE
        // PER THREAD in WinUI 2, and with several windows on this one thread it misbehaves or crashes
        // once the window that first opened it is gone (GH#18599 — why WT made TextMenuFlyout).
        text.ContextFlyout(_textMenu);
        // The touch/pen selection flyout is that same per-thread default: off.
        text.SelectionFlyout(nullptr);
        return text;
    }

    void AgentTranscriptOverlay::_AppendCellRuns(const TextBlock& text, const std::vector<::Agentmaster::MdRun>& runs) const
    {
        for (const auto& source : runs)
        {
            if (source.text.empty())
            {
                continue;
            }
            Run run;
            run.Text(winrt::hstring{ source.text });
            if (source.style & ::Agentmaster::kMdBold)
            {
                run.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            }
            if (source.style & ::Agentmaster::kMdItalic)
            {
                run.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            }
            if (source.style & ::Agentmaster::kMdCode)
            {
                run.FontFamily(_monoFont);
                run.Foreground(_inlineCodeBrush);
            }
            if (source.style & ::Agentmaster::kMdLink)
            {
                // Only plain web links are clickable, as in a paragraph (IsWebUrl); any other scheme is link-colored text.
                winrt::Windows::Foundation::Uri uri{ nullptr };
                if (IsWebUrl(source.url))
                {
                    try
                    {
                        uri = winrt::Windows::Foundation::Uri{ winrt::hstring{ source.url } };
                    }
                    catch (...)
                    {
                        // A malformed URL in a quoted table: logged (throttled), rendered as plain link text.
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay table link uri");
                    }
                }
                if (uri)
                {
                    Hyperlink link;
                    link.NavigateUri(uri);
                    link.Foreground(_linkBrush);
                    link.Inlines().Append(run);
                    text.Inlines().Append(link);
                    continue;
                }
                if ((source.style & ::Agentmaster::kMdCode) == 0)
                {
                    run.Foreground(_linkBrush);
                }
            }
            text.Inlines().Append(run);
        }
    }

    FrameworkElement AgentTranscriptOverlay::_BuildTable(const ::Agentmaster::MdBlock& block)
    {
        const size_t columns = block.tableAlign.size();
        Grid grid;
        // Left-aligned and capped at its natural width (set below): a short table stays as narrow as its content
        // instead of stretching across the view.
        grid.HorizontalAlignment(HorizontalAlignment::Left);
        for (size_t row = 0; row < block.tableRows.size() + (block.truncated ? 1 : 0); ++row)
        {
            RowDefinition definition;
            definition.Height(GridLength{ 0, GridUnitType::Auto });
            grid.RowDefinitions().Append(definition);
        }
        // Each row first gets one childless background band spanning every column (no composition node, the
        // rounded-element gotcha does not apply to a plain rectangle either way): the header a shade lighter, the
        // body rows alternating with a faint wash, every row with a hairline under it.
        const auto headerBrush = MakeBrush(0xFF, 0x2A, 0x2A, 0x2A);
        const auto stripeBrush = MakeBrush(0x0D, 0xFF, 0xFF, 0xFF);
        for (size_t row = 0; row < block.tableRows.size(); ++row)
        {
            Border band;
            band.Background(row == 0 ? Brush{ headerBrush } : row % 2 == 0 ? Brush{ stripeBrush } : Brush{ _transparentBrush });
            band.BorderBrush(_ruleBrush);
            band.BorderThickness(Thickness{ 0, 0, 0, 1 });
            Grid::SetRow(band, static_cast<int32_t>(row));
            Grid::SetColumnSpan(band, static_cast<int32_t>(std::max<size_t>(columns, 1)));
            grid.Children().Append(band);
        }
        // The cells. Each column's NATURAL width - its widest cell laid out on one line - is measured here, on detached
        // text blocks (a measure needs no tree), from the first kTableMeasuredRows rows.
        std::vector<double> natural(columns, 0.0);
        const winrt::Windows::Foundation::Size unbounded{ std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity() };
        for (size_t row = 0; row < block.tableRows.size(); ++row)
        {
            const auto& cells = block.tableRows[row].cells;
            for (size_t column = 0; column < columns && column < cells.size(); ++column)
            {
                auto text = _MakeTextBlock(kBodyFontSize);
                if (row == 0)
                {
                    text.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
                }
                switch (block.tableAlign[column])
                {
                case ::Agentmaster::MdAlign::Center:
                    text.TextAlignment(TextAlignment::Center);
                    break;
                case ::Agentmaster::MdAlign::Right:
                    text.TextAlignment(TextAlignment::Right);
                    break;
                case ::Agentmaster::MdAlign::Left:
                case ::Agentmaster::MdAlign::Default:
                default:
                    break;
                }
                text.Margin(Thickness{ kTableCellPadX, kTableCellPadY, kTableCellPadX, kTableCellPadY });
                _AppendCellRuns(text, cells[column]);
                if (row < kTableMeasuredRows)
                {
                    // Measured on ONE line (NoWrap at an unbounded size: the desired width is the whole line), then
                    // set back to wrapping for the layout, where a narrow view wraps the cell instead of cutting it.
                    text.TextWrapping(TextWrapping::NoWrap);
                    text.Measure(unbounded);
                    natural[column] = std::max(natural[column], static_cast<double>(text.DesiredSize().Width));
                    text.TextWrapping(TextWrapping::Wrap);
                }
                Grid::SetRow(text, static_cast<int32_t>(row));
                Grid::SetColumn(text, static_cast<int32_t>(column));
                grid.Children().Append(text);
            }
        }
        // The columns: STAR widths weighted by each column's natural width, never below the column's own width or
        // kTableMinColumnWidth (whichever is smaller), and the whole grid capped at the sum of the natural widths.
        // So a view wide enough shows every column at its natural width (each star share == its weight), and a
        // narrower one shrinks the columns in proportion and wraps their text - the long text column gives way, the
        // narrow ones (a check mark, a level name) keep their width through MinWidth. With line wrap OFF the view
        // measures at an unbounded width, where star columns size to their content: the table keeps its natural
        // width and the part past the right edge is hidden, like every other block.
        double total = 0.0;
        for (size_t column = 0; column < columns; ++column)
        {
            const double width = std::max(natural[column], 1.0);
            ColumnDefinition definition;
            definition.Width(GridLength{ width, GridUnitType::Star });
            definition.MinWidth(std::min(width, kTableMinColumnWidth));
            grid.ColumnDefinitions().Append(definition);
            total += width;
        }
        if (total > 0.0)
        {
            grid.MaxWidth(total);
        }
        if (block.truncated)
        {
            // Rows past the block's character cap were left out (the Copy button still copies them).
            auto note = _MakeTextBlock(kBodyFontSize);
            note.Text(winrt::hstring{ kCutNote });
            note.Foreground(_dimBrush);
            note.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            note.Margin(Thickness{ kTableCellPadX, kTableCellPadY, kTableCellPadX, kTableCellPadY });
            Grid::SetRow(note, static_cast<int32_t>(block.tableRows.size()));
            Grid::SetColumnSpan(note, static_cast<int32_t>(std::max<size_t>(columns, 1)));
            grid.Children().Append(note);
        }
        // The frame: a hairline around the whole table. Square corners - the frame holds children, and a rounded
        // element with children is a composition node every frame walks.
        Border frame;
        frame.BorderBrush(_ruleBrush);
        frame.BorderThickness(Thickness{ 1, 1, 1, 1 });
        frame.HorizontalAlignment(HorizontalAlignment::Left);
        frame.Child(grid);
        return frame;
    }

    FrameworkElement AgentTranscriptOverlay::_BuildBlockContent(const ::Agentmaster::MdBlock& block,
                                                                const std::vector<::Agentmaster::MdSessionRef>* sessionRefs,
                                                                const std::vector<::Agentmaster::CodeRun>* codeRuns,
                                                                TextBlock* codeText)
    {
        switch (block.kind)
        {
        case ::Agentmaster::MdBlockKind::Rule:
        {
            Border rule;
            rule.Height(1);
            rule.Background(_ruleBrush);
            rule.Margin(Thickness{ 0, 4, 0, 4 });
            return rule;
        }
        case ::Agentmaster::MdBlockKind::Code:
        {
            Border box;
            box.Background(_codeBackBrush);
            box.BorderBrush(_codeBorderBrush);
            box.BorderThickness(Thickness{ 1, 1, 1, 1 });
            box.CornerRadius(CornerRadius{ 4, 4, 4, 4 });
            box.Padding(Thickness{ 10, 7, 10, 7 });
            auto text = _MakeTextBlock(kCodeFontSize);
            text.FontFamily(_monoFont);
            // In the code theme (§3o): its runs' colors once the highlighter answered, the theme's text color until then
            // (or for good: a block of no language) - and the text block handed back, so later colors land on it in place.
            _SetCodeBlockText(text, block, codeRuns);
            if (codeText)
            {
                *codeText = text;
            }
            box.Child(text);
            return box;
        }
        case ::Agentmaster::MdBlockKind::Table:
            return _BuildTable(block);
        case ::Agentmaster::MdBlockKind::Heading:
        case ::Agentmaster::MdBlockKind::Paragraph:
        default:
            break;
        }

        const bool heading = block.kind == ::Agentmaster::MdBlockKind::Heading;
        auto text = _MakeTextBlock(heading ? TranscriptHeadingFontSize(block.headingLevel) : kBodyFontSize);
        // A LABEL paragraph's first line is tinted with its speaker's color, and the lines under it (the
        // Full / Max stats line folded into the same paragraph) are dimmed — set per run below.
        Brush labelBrush{ nullptr };
        if (heading)
        {
            // (A heading also starts a new turn / section with no speaker yet: the item model's speaker, BuildTranscriptItems.)
            text.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        }
        else if (block.rawHtml)
        {
            // Raw HTML kept as text (MarkdownBlocks.h): monospace + dim, so markup reads as markup.
            text.FontFamily(_monoFont);
            text.FontSize(kCodeFontSize);
            text.Foreground(_dimBrush);
        }
        else if (::Agentmaster::MdIsLabelParagraph(block))
        {
            // A speaker label ("**❯ User**", "**● Claude**", "**✉ finder-a**"): tint it. The quote that follows (their
            // message / reply) wears a matching bar - the item model carries the speaker to it (TranscriptItem::speaker).
            switch (TranscriptLabelGlyph(block))
            {
            case L'\x276F':
                labelBrush = _userBrush;
                break;
            case L'\x25CF':
                labelBrush = _claudeBrush;
                break;
            case L'\x2709':
                labelBrush = _peerBrush;
                break;
            default:
                break;
            }
        }
        else if (AllItalic(block))
        {
            text.Foreground(_dimBrush); // notes / stats lines: secondary
        }

        bool inFirstLine = true; // for a label paragraph: still on the label line
        for (size_t runIndex = 0; runIndex < block.runs.size(); ++runIndex) // indexed: a session link names its run by index
        {
            const auto& source = block.runs[runIndex];
            if (source.text.empty())
            {
                continue;
            }
            // A Session chain row: a run holding "session N" goes in as plain pieces around hyperlinks
            // (_AppendSessionLinks). Such rows are never label paragraphs, so the label tint is not involved;
            // the first-line flag is kept honest anyway.
            if (sessionRefs && _AppendSessionLinks(text, source, runIndex, *sessionRefs))
            {
                if (source.text.find_first_of(L"\r\n") != std::wstring::npos)
                {
                    inFirstLine = false;
                }
                continue;
            }
            Run run;
            run.Text(winrt::hstring{ source.text });
            if (labelBrush && (source.style & (::Agentmaster::kMdCode | ::Agentmaster::kMdLink)) == 0)
            {
                run.Foreground(inFirstLine ? labelBrush : Brush{ _dimBrush });
            }
            if (source.text.find_first_of(L"\r\n") != std::wstring::npos)
            {
                inFirstLine = false; // the label line ended inside this run; everything after is "the rest"
            }
            if (source.style & ::Agentmaster::kMdBold)
            {
                run.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            }
            if (source.style & ::Agentmaster::kMdItalic)
            {
                run.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            }
            if (source.style & ::Agentmaster::kMdCode)
            {
                run.FontFamily(_monoFont);
                if (!block.rawHtml)
                {
                    run.Foreground(_inlineCodeBrush);
                }
            }
            if (source.style & ::Agentmaster::kMdLink)
            {
                winrt::Windows::Foundation::Uri uri{ nullptr };
                if (IsWebUrl(source.url))
                {
                    try
                    {
                        uri = winrt::Windows::Foundation::Uri{ winrt::hstring{ source.url } };
                    }
                    catch (...)
                    {
                        // A malformed URL in a quoted message: logged (throttled), rendered as plain link text.
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay link uri");
                    }
                }
                if (uri)
                {
                    Hyperlink link;
                    link.NavigateUri(uri);
                    link.Foreground(_linkBrush);
                    link.Inlines().Append(run);
                    text.Inlines().Append(link);
                    continue;
                }
                if ((source.style & ::Agentmaster::kMdCode) == 0)
                {
                    run.Foreground(_linkBrush);
                }
            }
            text.Inlines().Append(run);
        }
        if (block.truncated)
        {
            Run note;
            note.Text(kCutNote);
            note.Foreground(_dimBrush);
            note.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            text.Inlines().Append(note);
        }
        return text;
    }

    FrameworkElement AgentTranscriptOverlay::_BuildBlockElement(const ::Agentmaster::MdBlock& block,
                                                                const ::Agentmaster::MdBlock* prev,
                                                                const Brush& speakerBar,
                                                                const std::vector<::Agentmaster::MdSessionRef>* sessionRefs,
                                                                const std::vector<::Agentmaster::CodeRun>* codeRuns,
                                                                TextBlock* codeText)
    {
        FrameworkElement element = _BuildBlockContent(block, sessionRefs, codeRuns, codeText);
        const double gap = ::Agentmaster::MdGapAbove(prev, block);
        // The gap goes INSIDE the containers this block shares with the one above it: a quote bar they
        // share then runs unbroken through the gap, while a quote that STARTS here begins below it.
        const size_t shared = prev ? ::Agentmaster::MdSharedContainerDepth(*prev, block) : 0;
        const size_t depth = block.containers.size();
        if (shared >= depth)
        {
            AddMargin(element, 0, gap);
        }
        // Wrap from the innermost container out. Item indents with no marker on this block are not
        // wrappers — they fold into a left margin (`pendingIndent`) until the next real wrapper (a marker
        // column or a quote bar) or the outermost level takes them: a continuation line costs no Grid.
        double pendingIndent = 0.0;
        size_t quoteOrdinal = 0; // quotes outside position i, counted below (outermost == 0)
        for (size_t i = 0; i < depth; ++i)
        {
            if (block.containers[i].kind == ::Agentmaster::MdContainerKind::Quote)
            {
                ++quoteOrdinal;
            }
        }
        for (size_t i = depth; i-- > 0;)
        {
            const auto& container = block.containers[i];
            if (container.kind == ::Agentmaster::MdContainerKind::Item)
            {
                const double width = TranscriptMarkerColumnWidth(container);
                if (container.marker.empty())
                {
                    pendingIndent += width;
                }
                else
                {
                    // This block is the item's FIRST: a [marker | content] grid. The marker can't sit
                    // in a margin — it needs its own column so wrapped lines hang under the text, not it.
                    if (pendingIndent > 0)
                    {
                        AddMargin(element, pendingIndent, 0);
                        pendingIndent = 0;
                    }
                    Grid row;
                    ColumnDefinition markerColumn;
                    markerColumn.Width(GridLength{ width, GridUnitType::Pixel });
                    ColumnDefinition contentColumn;
                    contentColumn.Width(GridLength{ 1, GridUnitType::Star });
                    row.ColumnDefinitions().Append(markerColumn);
                    row.ColumnDefinitions().Append(contentColumn);
                    TextBlock marker;
                    marker.Text(winrt::hstring{ container.marker });
                    marker.FontSize(kBodyFontSize);
                    marker.Foreground(_markerBrush);
                    marker.VerticalAlignment(VerticalAlignment::Top);
                    // A code panel's text starts below its padding, a table's first row below its cell padding: line the
                    // marker up with that text.
                    marker.Margin(Thickness{ 0, block.kind == ::Agentmaster::MdBlockKind::Code ? 7.0 : block.kind == ::Agentmaster::MdBlockKind::Table ? kTableCellPadY + 1.0 : 0.0, 0, 0 });
                    Grid::SetColumn(marker, 0);
                    row.Children().Append(marker);
                    Grid::SetColumn(element, 1);
                    row.Children().Append(element);
                    element = row;
                }
            }
            else
            {
                --quoteOrdinal; // now the ordinal of THIS quote
                if (pendingIndent > 0)
                {
                    AddMargin(element, pendingIndent, 0);
                    pendingIndent = 0;
                }
                Border bar;
                bar.BorderThickness(Thickness{ kQuoteBarWidth, 0, 0, 0 });
                // The outermost quote wears the current speaker's color (their message / reply); quotes
                // nested inside a message stay neutral.
                bar.BorderBrush(quoteOrdinal == 0 && speakerBar ? speakerBar : Brush{ _quoteBarBrush });
                bar.Padding(Thickness{ kQuotePadding, 0, 0, 0 });
                bar.Child(element);
                element = bar;
            }
            if (i == shared)
            {
                AddMargin(element, 0, gap);
            }
        }
        if (pendingIndent > 0)
        {
            AddMargin(element, pendingIndent, 0);
        }
        return element;
    }

    bool AgentTranscriptOverlay::_AppendSessionLinks(const TextBlock& text, const ::Agentmaster::MdRun& source, size_t runIndex, const std::vector<::Agentmaster::MdSessionRef>& refs)
    {
        // One plain piece of the run, in the run's own bold / italic style (a mention never sits in a code or
        // link run — MdFindSessionRefs skips those).
        const auto makeRun = [&source](std::wstring_view piece) {
            Run run;
            run.Text(winrt::hstring{ piece });
            if (source.style & ::Agentmaster::kMdBold)
            {
                run.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            }
            if (source.style & ::Agentmaster::kMdItalic)
            {
                run.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            }
            return run;
        };
        const std::wstring_view whole{ source.text };
        bool any = false;
        size_t at = 0; // the first unit of the run not appended yet
        for (const auto& ref : refs)
        {
            // Another run's mention — or a range that would overlap / overrun this one (refs come in text
            // order from this very block, so never; the check keeps a bad range from slicing past the end).
            if (ref.run != runIndex || ref.offset < at || ref.length > whole.size() || ref.offset > whole.size() - ref.length)
            {
                continue;
            }
            any = true;
            if (ref.offset > at)
            {
                text.Inlines().Append(makeRun(whole.substr(at, ref.offset - at)));
            }
            Hyperlink link;
            link.Foreground(_linkBrush);
            link.Inlines().Append(makeRun(whole.substr(ref.offset, ref.length)));
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(link, winrt::hstring{ L"Go to session " + std::to_wstring(ref.session) });
            // No NavigateUri: Click is the whole behavior. A WEAK reference — the handler lives on the link,
            // and the overlay must never be kept alive by its own XAML.
            link.Click([weak = get_weak(), session = ref.session](const Hyperlink&, const HyperlinkClickEventArgs&) {
                try
                {
                    if (const auto self = weak.get())
                    {
                        self->_JumpToSession(session);
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay session link"); // the view stays where it was
                }
            });
            text.Inlines().Append(link);
            at = ref.offset + ref.length;
        }
        if (!any)
        {
            return false;
        }
        if (at < whole.size())
        {
            text.Inlines().Append(makeRun(whole.substr(at)));
        }
        return true;
    }

    void AgentTranscriptOverlay::_JumpToSession(size_t session)
    {
        auto& view = _levels[_current];
        // The heading's item (model.sessions; kNoTranscriptItem for a session without a heading in this level - no link was
        // drawn for one, so a click never asks for it).
        if (session >= view.model.sessions.size() || view.model.sessions[session] == ::Agentmaster::kNoTranscriptItem)
        {
            return;
        }
        _JumpToItem(view, view.model.sessions[session]);
        try
        {
            // Focus to the scroll view: the clicked link, left focused but scrolled away, would be brought back into view the
            // next time focus returns to it (BringIntoViewOnFocusChange — e.g. on a window activation).
            if (view.scroll)
            {
                view.scroll.Focus(FocusState::Programmatic);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the view jumped; the link keeps the keyboard.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay session jump focus");
        }
    }

    FrameworkElement AgentTranscriptOverlay::_BuildLevelGuidePanel() const
    {
        using ::Agentmaster::TurnsLevel;
        StackPanel panel;
        panel.RequestedTheme(ElementTheme::Dark);

        // A plain text line of the panel: explicit brush (the popup root is not themed by the card) and
        // wrapping, so a narrow window folds the guide's sentences instead of cutting them off.
        const auto addText = [&panel](std::wstring_view text, double size, const Brush& brush, const Thickness& margin) {
            TextBlock line;
            line.Text(winrt::hstring{ text });
            line.FontSize(size);
            line.Foreground(brush);
            line.TextWrapping(TextWrapping::Wrap);
            line.Margin(margin);
            panel.Children().Append(line);
            return line;
        };

        const auto title = addText(L"What each level shows", 15.0, _bodyBrush, Thickness{ 0, 0, 0, 0 });
        title.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        addText(L"Each level shows everything the level to its left shows, and more. \x2713 marks what a level shows.",
                12.5,
                _dimBrush,
                Thickness{ 0, 4, 0, 10 });

        // --- the comparison table: a text column, then one column per level, least detailed first ---
        constexpr int levelCount = ::Agentmaster::kTurnsLevelCount;
        // The column of the level on screen; none (-1) while a box tab is on screen - those tabs are no column of the table
        // (the paragraph under it describes them).
        const int current = (_current >= 0 && _current < levelCount) ? _current : -1;
        const auto rowCount = static_cast<int32_t>(std::size(::Agentmaster::kTranscriptLevelGuide));
        Grid table;
        {
            ColumnDefinition textColumn;
            textColumn.Width(GridLength{ 1, GridUnitType::Star });
            table.ColumnDefinitions().Append(textColumn);
            for (int level = 0; level < levelCount; ++level)
            {
                ColumnDefinition column;
                column.Width(GridLength{ kGuideLevelColumnWidth, GridUnitType::Pixel });
                table.ColumnDefinitions().Append(column);
            }
            for (int32_t row = 0; row <= rowCount; ++row) // the head row + one per guide row
            {
                RowDefinition definition;
                definition.Height(GridLength{ 0, GridUnitType::Auto });
                table.RowDefinitions().Append(definition);
            }
        }
        // The current level's column: one tinted band behind its head and every cell (added first, so the
        // text draws over it). Childless, so it costs no composition node (the rounded-element gotcha). No band
        // while a box tab is on screen.
        if (current >= 0)
        {
            const auto accent = _accentBrush.Color();
            Border band;
            band.Background(SolidColorBrush{ ColorHelper::FromArgb(kGuideCurrentColumnAlpha, accent.R, accent.G, accent.B) });
            Grid::SetColumn(band, 1 + current);
            Grid::SetRowSpan(band, rowCount + 1);
            table.Children().Append(band);
        }
        // The heads: each level's label, and under it the digit that picks its tab. The tabs run in the Copy
        // menu's order (Default first), so the key is looked up by level rather than derived from the column.
        for (int level = 0; level < levelCount; ++level)
        {
            const bool isCurrent = level == current;
            StackPanel head;
            head.Margin(Thickness{ 0, 4, 0, 6 });
            TextBlock label;
            label.Text(::Agentmaster::TranscriptLevelLabel(static_cast<TurnsLevel>(level)));
            label.FontSize(12.5);
            label.Foreground(isCurrent ? static_cast<Brush>(_accentBrush) : static_cast<Brush>(_bodyBrush));
            label.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            label.HorizontalAlignment(HorizontalAlignment::Center);
            head.Children().Append(label);
            const auto tab = std::find(_tabViews.begin(), _tabViews.end(), level);
            if (tab != _tabViews.end())
            {
                TextBlock key;
                key.Text(L"key " + winrt::to_hstring(static_cast<int64_t>(tab - _tabViews.begin()) + 1));
                key.FontSize(kGuideSmallFontSize);
                key.Foreground(_dimBrush);
                key.HorizontalAlignment(HorizontalAlignment::Center);
                head.Children().Append(key);
            }
            Grid::SetColumn(head, 1 + level);
            table.Children().Append(head);
        }
        // The rows: the text, a faint wash on every other row (easier to follow a row across), and a check
        // mark or a dim dot under each level.
        const auto stripeBrush = MakeBrush(kGuideStripeAlpha, 0xFF, 0xFF, 0xFF);
        int32_t gridRow = 1;
        for (const auto& row : ::Agentmaster::kTranscriptLevelGuide)
        {
            if (gridRow % 2 == 0)
            {
                Border stripe;
                stripe.Background(stripeBrush);
                Grid::SetRow(stripe, gridRow);
                Grid::SetColumnSpan(stripe, 1 + levelCount);
                table.Children().Append(stripe);
            }
            TextBlock text;
            text.Text(row.text);
            text.FontSize(kGuideTextFontSize);
            text.Foreground(_bodyBrush);
            text.TextWrapping(TextWrapping::Wrap);
            text.Margin(Thickness{ 8, 5, 12, 5 });
            text.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetRow(text, gridRow);
            table.Children().Append(text);
            for (int level = 0; level < levelCount; ++level)
            {
                const bool shows = ::Agentmaster::TranscriptLevelShows(row, static_cast<TurnsLevel>(level));
                TextBlock mark;
                mark.Text(shows ? L"\x2713" : L"\x00B7");
                mark.FontSize(kGuideTextFontSize);
                mark.Foreground(shows ? _bodyBrush : _dimBrush);
                mark.HorizontalAlignment(HorizontalAlignment::Center);
                mark.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetRow(mark, gridRow);
                Grid::SetColumn(mark, 1 + level);
                table.Children().Append(mark);
            }
            ++gridRow;
        }
        panel.Children().Append(table);

        // --- what every level shows beyond the first row, and what no level shows ---
        const auto addList = [&](const wchar_t* heading, const auto& items) {
            const auto head = addText(heading, kGuideTextFontSize, _bodyBrush, Thickness{ 0, 14, 0, 2 });
            head.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            for (const wchar_t* item : items)
            {
                addText(std::wstring{ L"\x2022  " } + item, 12.5, _bodyBrush, Thickness{ 8, 2, 0, 0 });
            }
        };
        addList(L"Also in every level", ::Agentmaster::kTranscriptLevelGuideEveryLevel);
        addList(L"In no level", ::Agentmaster::kTranscriptLevelGuideNoLevel);
        // The box tabs after the separator (TRANSCRIPT_OVERLAY.md §3j): no column of the table, one paragraph of their own.
        {
            const auto head = addText(L"Custom, User Only and Assistant Only", kGuideTextFontSize, _bodyBrush, Thickness{ 0, 14, 0, 2 });
            head.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            addText(::Agentmaster::kTranscriptViewsGuideNote, 12.5, _bodyBrush, Thickness{ 8, 2, 0, 0 });
        }
        // The Diff tab after the second separator (TRANSCRIPT_OVERLAY.md §3l): no column of the table either.
        {
            const auto head = addText(L"Diff", kGuideTextFontSize, _bodyBrush, Thickness{ 0, 14, 0, 2 });
            head.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            addText(::Agentmaster::kTranscriptDiffGuideNote, 12.5, _bodyBrush, Thickness{ 8, 2, 0, 0 });
        }
        addText(::Agentmaster::kTranscriptLevelGuideCodexNote, 12.0, _dimBrush, Thickness{ 0, 14, 0, 0 });
        addText(L"Keys 1-" + std::to_wstring(_tabViews.size()) +
                    L" pick a tab. The tab you pick is the one the transcript opens at next time, in every window. Hover a tab for its own list.",
                12.0,
                _dimBrush,
                Thickness{ 0, 6, 0, 0 });
        return panel;
    }

    void AgentTranscriptOverlay::_UpdateStatus()
    {
        // The "Expand all" switch follows the same moments the status does: a level switch, a render
        // landing, a build slice.
        _UpdateExpandAllButton();
        if (!_statusText)
        {
            return;
        }
        const auto& view = _levels[_current];
        std::wstring status;
        switch (view.state)
        {
        case LevelState::Loading:
            status = L"Rendering\x2026";
            break;
        case LevelState::Done:
            // (No "Laying out N of M": the view is virtualized, so it is ready once its first screen is built - the render's
            // time is the reader's wait.)
            // The Diff tab counts what it is about - turns, the ones that changed files, the files, the lines - where the
            // other views count the text's lines; with the temp button off it counts what the page shows, and how many
            // temporary files it hides.
            status = (view.diffSummary.empty()                               ? WithThousands(view.lines) + L" lines" :
                      view.diffHideTemp && !view.diffSummaryNoTemp.empty() ? view.diffSummaryNoTemp :
                                                                               view.diffSummary) +
                     L" \x00B7 rendered in " + FormatDurationMs(view.renderMs);
            // The chain button unchecked (§3p): how many sessions the view leaves out, beside what it counts - like the Diff
            // tab's "· 2 temp files hidden", so a view that starts at Turn 12 says why.
            if (view.chainHidden > 0)
            {
                status += L" \x00B7 " + EarlierSessionsWords(view.chainHidden) + L" hidden";
            }
            if (view.truncated)
            {
                status += L" \x00B7 the view is cut short";
            }
            if (view.failed)
            {
                status += L" \x00B7 incomplete";
            }
            break;
        case LevelState::Idle:
        case LevelState::Empty:
        default:
            break;
        }
        _statusText.Text(winrt::hstring{ status });
    }

    void AgentTranscriptOverlay::_UpdateTitle()
    {
        if (!_subtitleText)
        {
            return;
        }
        std::wstring line;
        if (!_source.title.empty())
        {
            line = _source.title + L"  \x00B7  ";
        }
        line += ::Agentmaster::ShortId(_source.sessionId);
        if (_source.codex)
        {
            line += L"  \x00B7  Codex";
        }
        _subtitleText.Text(winrt::hstring{ line });
    }

    void AgentTranscriptOverlay::_UpdateTabVisuals()
    {
        for (size_t i = 0; i < _tabViews.size(); ++i)
        {
            const bool current = _tabViews[i] == _current;
            // Opacity + underline only — no weight change, which would shift every tab to its right.
            _tabLabels[i].Opacity(current ? 1.0 : 0.62);
            _tabUnderlines[i].Background(current ? Brush{ _accentBrush } : Brush{ _transparentBrush });
        }
    }

    void AgentTranscriptOverlay::_ReleaseLevels() noexcept
    {
        try
        {
            if (_bodyHost)
            {
                _bodyHost.Children().Clear();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay release views");
        }
        for (auto& view : _levels)
        {
            // The highlighter stops working for a view nobody will see (§3o) - before the view and its flag go.
            _CancelCodeWork(view);
            view = LevelView{};
        }
        // The Diff tab's file reads go with the views: the next render may be minutes later and the files changed since (a
        // Refresh exists for exactly that). A read still in flight lands under an older generation and is dropped.
        _diffFiles.clear();
        _diffExpandWaiting.clear();
        // And their colors (§3o): the files' highlights stop and go with the files.
        if (_diffFileCodeCancel)
        {
            _diffFileCodeCancel->store(true);
            _diffFileCodeCancel.reset();
        }
        _diffFileRuns.clear();
        _diffFileCodePaths.clear();
    }

    void AgentTranscriptOverlay::_FocusBodyDeferred()
    {
        if (!_dispatcher)
        {
            return;
        }
        // Next tick: a scroll view created this tick has not had its first layout, and Focus on it
        // would silently do nothing.
        _dispatcher.TryEnqueue([weak = get_weak(), generation = _generation]() {
            const auto self = weak.get();
            if (!self || !self->_open || self->_generation != generation)
            {
                return;
            }
            try
            {
                if (const auto& scroll = self->_levels[self->_current].scroll)
                {
                    scroll.Focus(FocusState::Programmatic);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay focus body");
            }
        });
    }

    void AgentTranscriptOverlay::_CopyCurrentLevel()
    {
        const auto& view = _levels[_current];
        // The view's settings name: a level's ("compact") or a box tab's ("user-only") - its text is what the boxes made it.
        const auto levelName = ::Agentmaster::TranscriptViewName(_current);
        if (view.markdown.empty())
        {
            ::Agentmaster::LogNav(L"transcript-copy " + ::Agentmaster::ShortId(_source.sessionId) + L" " + levelName + L" (nothing rendered yet)");
            return;
        }
        if (RobustCopyTextToClipboard(view.markdown))
        {
            ::PlaySoundW(L"SystemAsterisk", nullptr, SND_ALIAS | SND_ASYNC); // the chime every Agentmaster copy plays
            ::Agentmaster::LogNav(L"transcript-copy " + ::Agentmaster::ShortId(_source.sessionId) + L" " + levelName + L" chars=" + std::to_wstring(view.markdown.size()));
        }
        else
        {
            ::Agentmaster::LogNav(L"transcript-copy " + ::Agentmaster::ShortId(_source.sessionId) + L" " + levelName + L" (the clipboard could not be opened)");
        }
    }

    void AgentTranscriptOverlay::_Refresh()
    {
        ::Agentmaster::LogNav(L"transcript-refresh " + ::Agentmaster::ShortId(_source.sessionId) + L" " + ::Agentmaster::TranscriptViewName(_current));
        ++_generation; // a render still running for the old views is dropped when it lands
        // A Refresh reads the transcript again: the open's load (P5) goes - off the UI thread - and the next render makes a
        // new one (a load would also notice a grown file by itself; a Refresh must not depend on that stamp).
        _DropTranscriptLoad();
        // A refresh re-renders the text, not the reader's choice: each view keeps its "Expand all" (and a box tab its
        // boxes, which live outside the views).
        std::array<bool, static_cast<size_t>(::Agentmaster::kTranscriptViewCount)> expandAll{}; // == _levels.size() (static_assert above)
        for (size_t i = 0; i < _levels.size(); ++i)
        {
            expandAll[i] = _levels[i].expandAll;
        }
        _ReleaseLevels();
        for (size_t i = 0; i < _levels.size(); ++i)
        {
            _levels[i].expandAll = expandAll[i];
        }
        _SelectLevel(_current, true);
    }

    // ---- the Diff tab (TRANSCRIPT_OVERLAY.md §3l) ----

    void AgentTranscriptOverlay::_ScanDiffOutline(const std::vector<::Agentmaster::MdBlock>& blocks, LevelRender& out)
    {
        std::vector<DiffOutlineTurn> turns;
        DiffOutlineTurn current;
        bool inTurn = false; // a turn heading was seen: the blocks below belong to it
        bool wantTitle = false; // a "❯" / "✉" label was seen in this turn: the next quoted block is its message
        int turnCount = 0; // numbered turns ("Work before the first prompt" is no turn of the user's)
        int plus = 0;
        int minus = 0;
        std::vector<std::wstring> files; // every changed file once, by its lower-cased shown path (few: a linear find is fine)
        // The same counts with the TEMPORARY files left out (the status while the temp button hides them): the turns that
        // changed some other file, the other files' lines, and how many different temporary files there are.
        int turnsNoTemp = 0;
        int plusNoTemp = 0;
        int minusNoTemp = 0;
        size_t tempFiles = 0;
        const auto flush = [&]() {
            if (inTurn && !current.files.empty())
            {
                if (std::any_of(current.files.begin(), current.files.end(), [](const DiffOutlineFile& file) { return !file.temp; }))
                {
                    ++turnsNoTemp;
                }
                turns.push_back(std::move(current));
            }
            current = DiffOutlineTurn{};
        };
        for (size_t index = 0; index < blocks.size(); ++index)
        {
            const auto& block = blocks[index];
            if (block.kind == ::Agentmaster::MdBlockKind::Heading && block.headingLevel == 3 && block.containers.empty())
            {
                const int number = TranscriptTurnHeadingNumber(block);
                // DiffTurn's other turn heading: the work a transcript opens with, before any prompt of its own.
                const bool before = number == 0 && BlockText(block).rfind(L"Work before the first prompt", 0) == 0;
                if (number > 0 || before)
                {
                    flush();
                    inTurn = true;
                    wantTitle = false;
                    current.number = number;
                    current.headingBlock = index; // its entry finds its heading item by it (the scroll sync)
                    if (number > 0)
                    {
                        ++turnCount;
                    }
                    else
                    {
                        current.title = L"Work before the first prompt";
                    }
                    continue;
                }
            }
            if (!inTurn)
            {
                continue; // the Session chain list, a fork note: before any turn
            }
            if (block.containers.empty() && ::Agentmaster::MdIsLabelParagraph(block))
            {
                // The user's own message ("❯") or a teammate's ("✉") titles the turn; Claude's reply ("●") never does.
                const wchar_t glyph = TranscriptLabelGlyph(block);
                wantTitle = current.title.empty() && (glyph == L'\x276F' || glyph == L'\x2709');
                continue;
            }
            if (wantTitle && !block.containers.empty() && block.containers.front().kind == ::Agentmaster::MdContainerKind::Quote)
            {
                wantTitle = false;
                current.title = DiffOutlineTitle(block.kind == ::Agentmaster::MdBlockKind::Code ? block.code : BlockText(block));
                continue;
            }
            if (block.kind == ::Agentmaster::MdBlockKind::Code && block.containers.empty() && block.info == L"diff")
            {
                wantTitle = false;
                const auto parsed = ::Agentmaster::ParseUnifiedDiff(block.code);
                DiffOutlineFile file;
                std::wstring meta;
                SplitDiffInfo(block.infoRest, file.path, meta);
                if (file.path.empty())
                {
                    file.path = parsed.newPath; // a fence without its info: the diff's own "+++" path
                }
                if (parsed.newPath != L"/dev/null")
                {
                    file.fullPath = parsed.newPath; // the real path ("temp/x" names it; the tooltip says where it is)
                }
                file.added = parsed.added;
                file.removed = parsed.removed;
                file.block = index;
                // A temporary file's shown name starts "temp/" (TranscriptDiff.h DiffShownPath: nothing else does).
                file.temp = IsDiffTempPath(file.path);
                plus += parsed.added;
                minus += parsed.removed;
                if (!file.temp)
                {
                    plusNoTemp += parsed.added;
                    minusNoTemp += parsed.removed;
                }
                std::wstring key = file.path;
                std::transform(key.begin(), key.end(), key.begin(), [](wchar_t ch) { return static_cast<wchar_t>(towlower(ch)); });
                if (std::find(files.begin(), files.end(), key) == files.end())
                {
                    files.push_back(std::move(key));
                    if (file.temp)
                    {
                        ++tempFiles;
                    }
                }
                current.files.push_back(std::move(file));
            }
        }
        flush();
        std::wstring summary = std::to_wstring(turnCount) + (turnCount == 1 ? L" turn" : L" turns");
        if (files.empty())
        {
            summary += L" \x00B7 no file changed";
        }
        else
        {
            summary += L" \x00B7 " + std::to_wstring(turns.size()) + L" with changes \x00B7 " + std::to_wstring(files.size()) +
                       (files.size() == 1 ? L" file" : L" files") + L" \x00B7 +" + std::to_wstring(plus) + L" \x2212" + std::to_wstring(minus);
        }
        // The words while the temp button hides temporary files: the same counts without them, then how many are hidden (so
        // the status never claims fewer files changed than the session changed without saying why).
        std::wstring summaryNoTemp = std::to_wstring(turnCount) + (turnCount == 1 ? L" turn" : L" turns");
        const size_t otherFiles = files.size() - tempFiles;
        if (otherFiles == 0)
        {
            summaryNoTemp += L" \x00B7 no file changed";
        }
        else
        {
            summaryNoTemp += L" \x00B7 " + std::to_wstring(turnsNoTemp) + L" with changes \x00B7 " + std::to_wstring(otherFiles) +
                             (otherFiles == 1 ? L" file" : L" files") + L" \x00B7 +" + std::to_wstring(plusNoTemp) + L" \x2212" +
                             std::to_wstring(minusNoTemp);
        }
        if (tempFiles > 0)
        {
            summaryNoTemp += L" \x00B7 " + std::to_wstring(tempFiles) + (tempFiles == 1 ? L" temp file hidden" : L" temp files hidden");
        }
        out.outline = std::move(turns);
        out.diffSummary = std::move(summary);
        out.diffSummaryNoTemp = std::move(summaryNoTemp);
        out.diffTempFiles = tempFiles;
    }

    void AgentTranscriptOverlay::_BuildDiffOutline(LevelView& view, const std::vector<DiffOutlineTurn>& turns)
    {
        view.outlineTurns.clear();
        view.outlineTurnItems.clear();
        view.outlineFiles.clear();
        view.outlineTempEntries.clear();
        view.outlineTempNote = nullptr;
        view.outlineLit = -1;
        if (!view.outline)
        {
            return;
        }
        view.outline.Children().Clear();
        const bool hideTemp = view.diffHideTemp; // the temp button's state the entries start in (_ApplyDiffTempVisibility flips them)
        // A turn's heading ITEM from its heading's block (the scroll sync lights an entry by its turn's item): the turns'
        // items rise with their blocks, so a binary search of view.diffTurnItems by block. npos when it has none.
        const auto headingItemOf = [&view](size_t headingBlock) {
            const auto& items = view.diffTurnItems;
            const auto it = std::lower_bound(items.begin(), items.end(), headingBlock, [&view](size_t item, size_t block) {
                return item < view.model.items.size() && view.model.items[item].block < block;
            });
            return it != items.end() && *it < view.model.items.size() && view.model.items[*it].block == headingBlock ? *it : static_cast<size_t>(-1);
        };
        // An entry: a plain, square button (a stock rounded template is a composition node per instance - CLAUDE.md "A
        // rounded element WITH children"), its words trimmed to the column.
        const auto makeEntry = [this](const UIElement& content, const Thickness& padding) {
            Button entry;
            entry.Background(_transparentBrush); // transparent (not null): hit-testable, and the template still shows hover
            entry.BorderThickness(Thickness{ 0, 0, 0, 0 });
            entry.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
            entry.Padding(padding);
            entry.MinWidth(0);
            entry.MinHeight(0);
            entry.HorizontalAlignment(HorizontalAlignment::Stretch);
            entry.HorizontalContentAlignment(HorizontalAlignment::Stretch);
            entry.Content(content);
            return entry;
        };
        // The list's words live in the column's FIXED header (made with the frame, _EnsureLevelView), beside the temp button:
        // its title, or why nothing is listed.
        if (view.outlineTitle)
        {
            view.outlineTitle.Text(turns.empty() ? L"No turn changed a file with Edit, MultiEdit, Write or NotebookEdit." : L"CHANGED FILES BY TURN");
        }
        // The list's first line while the temp button hides temporary files: how many, and how to get them back (the
        // reader of a list that shrank by itself should never wonder where the files went).
        {
            const size_t count = view.diffTempFiles;
            view.outlineTempNote = TextBlock{};
            view.outlineTempNote.Text(winrt::hstring{ std::to_wstring(count) + (count == 1 ? L" temp file hidden" : L" temp files hidden") +
                                                      L" - the temp button shows them" });
            view.outlineTempNote.FontSize(12);
            view.outlineTempNote.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            view.outlineTempNote.Foreground(_dimBrush);
            view.outlineTempNote.TextWrapping(TextWrapping::Wrap);
            view.outlineTempNote.Margin(Thickness{ 6, 0, 0, 6 });
            view.outlineTempNote.Visibility(hideTemp && count > 0 ? Visibility::Visible : Visibility::Collapsed);
            view.outline.Children().Append(view.outlineTempNote);
        }
        size_t entries = 0;
        for (size_t t = 0; t < turns.size(); ++t)
        {
            const auto& turn = turns[t];
            if (entries >= kDiffOutlineMaxEntries)
            {
                // A pathological session: the page still holds every card; the outline stops listing them.
                TextBlock more;
                more.Text(L"+ " + std::to_wstring(turns.size() - t) + L" more turns with changes - scroll the page to see them");
                more.FontSize(12);
                more.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
                more.Foreground(_dimBrush);
                more.TextWrapping(TextWrapping::Wrap);
                more.Margin(Thickness{ 6, 8, 0, 0 });
                view.outline.Children().Append(more);
                break;
            }
            // The turn: "Turn 4 · <its message's first words>" (the work before the first prompt has its own words).
            const std::wstring words = turn.number > 0 ? L"Turn " + std::to_wstring(turn.number) + (turn.title.empty() ? std::wstring{} : L" \x00B7 " + turn.title) :
                                                         turn.title;
            TextBlock label;
            label.Text(winrt::hstring{ words });
            label.FontSize(12.5);
            label.Foreground(_diff.outlineTurn);
            label.TextWrapping(TextWrapping::NoWrap);
            label.TextTrimming(TextTrimming::CharacterEllipsis);
            const auto entry = makeEntry(label, Thickness{ 6, 4, 6, 4 });
            entry.Margin(Thickness{ 0, t == 0 ? 0.0 : 6.0, 0, 0 });
            AgentSetTip(entry, winrt::hstring{ words + L"\nClick to scroll the page to this turn." });
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(entry, winrt::hstring{ words });
            // By value: the turn's number and its first card (the jump target of the work before the first prompt). The
            // overlay weakly; no element is captured (CLAUDE.md "A handler that captures its own element").
            entry.Click([weak = get_weak(), number = turn.number, firstBlock = turn.files.empty() ? size_t{ 0 } : turn.files.front().block](
                            const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                try
                {
                    if (const auto self = weak.get())
                    {
                        self->_JumpToDiffTurn(number, firstBlock);
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline turn"); // the page stays where it was
                }
            });
            view.outline.Children().Append(entry);
            view.outlineTurns.emplace_back(turn.number, entry);
            view.outlineTurnItems.push_back(headingItemOf(turn.headingBlock));
            ++entries;
            // A turn whose files are ALL temporary changed nothing the page shows while they are hidden: its entry goes with
            // them (and is never lit then: _UpdateDiffOutlineHighlight skips a hidden entry).
            if (!turn.files.empty() && std::all_of(turn.files.begin(), turn.files.end(), [](const DiffOutlineFile& file) { return file.temp; }))
            {
                view.outlineTempEntries.push_back(entry);
                if (hideTemp)
                {
                    entry.Visibility(Visibility::Collapsed);
                }
            }
            for (const auto& file : turn.files)
            {
                // The file: its NAME (the folder is in the tooltip - the column is narrow, and a trimmed path would lose the
                // name) and its +a -d. A temporary file says so first: "temp/" in the accent (the user's "But also on
                // sidemenu"), then its name - "temp/…/<name>" when it lies deeper (DiffOutlineFileName).
                const std::wstring words = DiffOutlineFileName(file.path);
                TextBlock name;
                if (file.temp && words.size() > kDiffTempPrefix.size())
                {
                    Run tempRun;
                    tempRun.Text(winrt::hstring{ kDiffTempPrefix });
                    tempRun.Foreground(_diff.expandText);
                    name.Inlines().Append(tempRun);
                    Run nameRun;
                    nameRun.Text(winrt::hstring{ words.substr(kDiffTempPrefix.size()) });
                    name.Inlines().Append(nameRun);
                }
                else
                {
                    name.Text(winrt::hstring{ words });
                }
                name.FontFamily(_monoFont);
                name.FontSize(11.5);
                name.Foreground(_diff.outlineFile);
                name.TextWrapping(TextWrapping::NoWrap);
                name.TextTrimming(TextTrimming::CharacterEllipsis);
                Grid::SetColumn(name, 0);
                TextBlock counts;
                counts.FontSize(11.5);
                counts.Margin(Thickness{ 8, 0, 0, 0 });
                if (file.added > 0 || file.removed == 0)
                {
                    Run added;
                    added.Text(L"+" + std::to_wstring(file.added));
                    added.Foreground(_diff.plus);
                    counts.Inlines().Append(added);
                }
                if (file.removed > 0)
                {
                    Run removed;
                    removed.Text(std::wstring{ file.added > 0 ? L" " : L"" } + L"\x2212" + std::to_wstring(file.removed));
                    removed.Foreground(_diff.minus);
                    counts.Inlines().Append(removed);
                }
                Grid::SetColumn(counts, 1);
                Grid line;
                ColumnDefinition nameColumn;
                nameColumn.Width(GridLength{ 1, GridUnitType::Star });
                ColumnDefinition countsColumn;
                countsColumn.Width(GridLength{ 0, GridUnitType::Auto });
                line.ColumnDefinitions().Append(nameColumn);
                line.ColumnDefinitions().Append(countsColumn);
                line.Children().Append(name);
                line.Children().Append(counts);
                const auto fileEntry = makeEntry(line, Thickness{ 20, 2, 6, 2 });
                // The name as the card shows it, then - when that is not the whole path (a file of the session's folder, a
                // temporary file's "temp/..." name) - where the file is.
                const bool showWhere = !file.fullPath.empty() && file.fullPath != file.path;
                AgentSetTip(fileEntry, winrt::hstring{ file.path + (showWhere ? L"\n" + file.fullPath : std::wstring{}) +
                                                       L"\nClick to scroll the page to this file's changes." });
                winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(fileEntry, winrt::hstring{ file.path });
                fileEntry.Click([weak = get_weak(), block = file.block](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
                    try
                    {
                        if (const auto self = weak.get())
                        {
                            self->_JumpToDiffCard(block);
                        }
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline file"); // the page stays where it was
                    }
                });
                view.outline.Children().Append(fileEntry);
                view.outlineFiles.emplace_back(file.block, fileEntry);
                if (file.temp)
                {
                    view.outlineTempEntries.push_back(fileEntry);
                    if (hideTemp)
                    {
                        fileEntry.Visibility(Visibility::Collapsed);
                    }
                }
                ++entries;
            }
        }
    }

    void AgentTranscriptOverlay::_UpdateDiffOutlineHighlight() noexcept
    {
        try
        {
            if (!_open || _current < 0 || _current >= static_cast<int>(_levels.size()))
            {
                return;
            }
            auto& view = _levels[static_cast<size_t>(_current)];
            if (!view.isDiff || view.outlineTurns.empty() || !view.scroll)
            {
                return;
            }
            // The turn that DOMINATES the screen (the user's pick "Most of the screen"; the sixteenth ask's "do it gently when
            // passing a threshold where another turn is not dominant on the screen"), and its entry - matched by the
            // heading's item, so "Work before the first prompt" entries (number 0, anywhere in a chain) light too.
            const size_t dominant = _DominantDiffTurn(view); // noexcept
            int lit = -1;
            if (dominant < view.diffTurnItems.size())
            {
                const size_t headingItem = view.diffTurnItems[dominant];
                // Linear: the entries are few (at most kDiffOutlineMaxEntries), and this runs only per frame of a scroll.
                for (size_t i = 0; i < view.outlineTurnItems.size() && i < view.outlineTurns.size(); ++i)
                {
                    if (view.outlineTurnItems[i] == headingItem)
                    {
                        lit = static_cast<int>(i);
                        break;
                    }
                }
            }
            // A turn entry the temp button hid (its turn changed only temporary files) is no place to light: the reader is in
            // a turn whose changes the page does not show, like a turn without changes - none is lit.
            if (lit >= 0)
            {
                const auto& candidate = view.outlineTurns[static_cast<size_t>(lit)].second;
                if (candidate && candidate.Visibility() == Visibility::Collapsed)
                {
                    lit = -1;
                }
            }
            if (lit == view.outlineLit)
            {
                return; // the same entry (or none) - ViewChanged fires every frame of a scroll: set nothing
            }
            const auto paint = [this](const Button& entry, bool on) {
                if (!entry)
                {
                    return;
                }
                entry.Background(on ? Brush{ _diff.outlineLit } : Brush{ _transparentBrush });
                if (const auto label = entry.Content().try_as<TextBlock>())
                {
                    label.Foreground(on ? _bodyBrush : _diff.outlineTurn);
                }
            };
            if (view.outlineLit >= 0 && view.outlineLit < static_cast<int>(view.outlineTurns.size()))
            {
                paint(view.outlineTurns[static_cast<size_t>(view.outlineLit)].second, false);
            }
            view.outlineLit = lit;
            if (lit < 0)
            {
                return;
            }
            const auto& entry = view.outlineTurns[static_cast<size_t>(lit)].second;
            paint(entry, true);
            // The outline follows (the user's pick "Glide to the top third"): the lit entry glides to the outline's top
            // third - a smooth scroll, only on a change of the lit entry (we got here), and only while the sync button is on
            // (off: the list stays where the reader left it; the entry is still lit).
            _GlideDiffOutlineTo(view, entry); // noexcept
        }
        catch (...)
        {
            // Rule #18 (throttled). Recovery: the highlight stays as it was until the next scroll.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff outline highlight");
        }
    }

    void AgentTranscriptOverlay::_JumpToDiffTurn(int number, size_t firstBlock)
    {
        if (!_open)
        {
            return;
        }
        auto& view = _levels[static_cast<size_t>(_current)];
        if (!view.isDiff)
        {
            return;
        }
        if (number <= 0)
        {
            _JumpToDiffCard(firstBlock); // the work before the first prompt has no numbered heading: its first card
            return;
        }
        // An explicit move: a box click's turn still waiting is dropped. The heading's item is known whether it is built or
        // not: the list jumps there and builds it.
        view.pendingTurnJump = 0;
        _JumpToItem(view, _TurnItem(view, number, false));
    }

    void AgentTranscriptOverlay::_JumpToDiffCard(size_t block)
    {
        if (!_open)
        {
            return;
        }
        auto& view = _levels[static_cast<size_t>(_current)];
        if (!view.isDiff)
        {
            return;
        }
        view.pendingTurnJump = 0;
        // model.cards is in block order too (items follow their blocks): the card of `block` by a binary search.
        const auto& cards = view.model.cards;
        const auto at = std::lower_bound(cards.begin(), cards.end(), block, [](const std::pair<size_t, uint32_t>& entry, size_t wanted) {
            return entry.first < wanted;
        });
        if (at != cards.end() && at->first == block)
        {
            _JumpToItem(view, at->second);
        }
    }

    FrameworkElement AgentTranscriptOverlay::_BuildDiffHeading(const ::Agentmaster::MdBlock& block, const DiffTempTally* hidden)
    {
        // (A heading starts a new turn with no speaker yet: the item model's speaker, BuildTranscriptItems.)
        auto text = _MakeTextBlock(TranscriptHeadingFontSize(block.headingLevel));
        text.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        const std::wstring all = BlockText(block);
        // DiffTurn ends the heading of a turn that changed files with " · N file(s) · +A -D". Read it off the end; anything
        // that does not match exactly is drawn as it is.
        const size_t plusAt = all.rfind(L" \x00B7 +");
        if (plusAt != std::wstring::npos && plusAt > 0)
        {
            const std::wstring tail = all.substr(plusAt + 4); // "A -D"
            const size_t space = tail.find(L" -");
            const auto digits = [](std::wstring_view part) {
                return !part.empty() && std::all_of(part.begin(), part.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; });
            };
            const size_t filesAt = all.rfind(L" \x00B7 ", plusAt - 1);
            if (space != std::wstring::npos && digits(std::wstring_view{ tail }.substr(0, space)) && digits(std::wstring_view{ tail }.substr(space + 2)) &&
                filesAt != std::wstring::npos)
            {
                std::wstring files = all.substr(filesAt + 3, plusAt - (filesAt + 3)); // "N files"
                if (files.size() > 5 && (files.ends_with(L" file") || files.ends_with(L" files")))
                {
                    std::wstring addedCount = tail.substr(0, space);
                    std::wstring removedCount = tail.substr(space + 2);
                    // The temp button hides temporary files: take their share off, so the heading counts what the page shows.
                    // A turn left with no file reads like a turn that changed nothing (the heading alone). Every number is
                    // checked digits first; a count that does not parse leaves the heading as the document wrote it.
                    if (hidden && hidden->files > 0)
                    {
                        const size_t countEnd = files.find(L' ');
                        const std::wstring countText = countEnd == std::wstring::npos ? std::wstring{} : files.substr(0, countEnd);
                        if (digits(countText) && countText.size() <= 9 && addedCount.size() <= 9 && removedCount.size() <= 9)
                        {
                            const int shownFiles = std::stoi(countText) - hidden->files;
                            if (shownFiles <= 0)
                            {
                                text.Text(winrt::hstring{ all.substr(0, filesAt) });
                                return text;
                            }
                            files = std::to_wstring(shownFiles) + (shownFiles == 1 ? L" file" : L" files");
                            addedCount = std::to_wstring((std::max)(0, std::stoi(addedCount) - hidden->added));
                            removedCount = std::to_wstring((std::max)(0, std::stoi(removedCount) - hidden->removed));
                        }
                    }
                    Run headRun;
                    headRun.Text(winrt::hstring{ all.substr(0, filesAt) });
                    text.Inlines().Append(headRun);
                    // The counts the GitHub way: the files dim, "+A" green, "−D" red - a lighter weight than the heading.
                    Run filesRun;
                    filesRun.Text(winrt::hstring{ L" \x00B7 " + files + L" \x00B7 " });
                    filesRun.Foreground(_dimBrush);
                    filesRun.FontWeight(winrt::Windows::UI::Text::FontWeights::Normal());
                    text.Inlines().Append(filesRun);
                    Run added;
                    added.Text(winrt::hstring{ L"+" + addedCount });
                    added.Foreground(_diff.plus);
                    added.FontWeight(winrt::Windows::UI::Text::FontWeights::Normal());
                    text.Inlines().Append(added);
                    Run removed;
                    removed.Text(winrt::hstring{ L" \x2212" + removedCount });
                    removed.Foreground(_diff.minus);
                    removed.FontWeight(winrt::Windows::UI::Text::FontWeights::Normal());
                    text.Inlines().Append(removed);
                    return text;
                }
            }
        }
        text.Text(winrt::hstring{ all });
        return text;
    }

    FrameworkElement AgentTranscriptOverlay::_BuildDiffBashRow(const ::Agentmaster::MdBlock& block)
    {
        // The reason's runs: everything after the "$" code span (IsDiffBashRow found it first), its leading blank dropped,
        // and the " ×N" DiffTurn appends to a repeated reason taken off the end into the count.
        std::vector<::Agentmaster::MdRun> runs;
        bool sawChip = false;
        for (const auto& run : block.runs)
        {
            if (!sawChip)
            {
                if (run.text.find_first_not_of(L" \t") != std::wstring::npos)
                {
                    sawChip = true; // the "$" itself: drawn as the chip
                }
                continue;
            }
            runs.push_back(run);
        }
        while (!runs.empty())
        {
            auto& first = runs.front();
            const size_t at = first.text.find_first_not_of(L" \t");
            if (at == std::wstring::npos)
            {
                runs.erase(runs.begin());
                continue;
            }
            first.text.erase(0, at);
            break;
        }
        int count = 1;
        if (!runs.empty() && (runs.back().style & ::Agentmaster::kMdCode) == 0)
        {
            count = TakeDiffRepeatCount(runs.back().text);
        }
        Grid row;
        ColumnDefinition chipColumn;
        chipColumn.Width(GridLength{ 0, GridUnitType::Auto });
        ColumnDefinition reasonColumn;
        reasonColumn.Width(GridLength{ 1, GridUnitType::Star });
        row.ColumnDefinitions().Append(chipColumn);
        row.ColumnDefinitions().Append(reasonColumn);
        // The "$" chip: a childless rounded frame BEHIND the text in the same cell (a rounded element WITH children is a
        // composition node every frame walks - CLAUDE.md), level with the reason's first line.
        Grid chip;
        chip.VerticalAlignment(VerticalAlignment::Top);
        chip.Margin(Thickness{ 0, 2, 8, 0 });
        Border frame;
        frame.BorderBrush(_diff.chipBorder);
        frame.BorderThickness(Thickness{ 1, 1, 1, 1 });
        frame.CornerRadius(CornerRadius{ 3, 3, 3, 3 });
        TextBlock dollar;
        dollar.Text(L"$");
        dollar.FontFamily(_monoFont);
        dollar.FontSize(11);
        dollar.Foreground(_diff.chipText);
        dollar.Margin(Thickness{ 5, 0, 5, 1 });
        chip.Children().Append(frame);
        chip.Children().Append(dollar);
        Grid::SetColumn(chip, 0);
        row.Children().Append(chip);
        // The reason: selectable, its own styles (a command shown as code stays code) - a table cell's run rules.
        auto reason = _MakeTextBlock(12.5);
        reason.Foreground(_diff.reason);
        _AppendCellRuns(reason, runs);
        if (count > 1)
        {
            Run times;
            times.Text(winrt::hstring{ L"  \x00D7" + std::to_wstring(count) });
            times.Foreground(_diff.count);
            times.FontSize(11.5);
            times.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            reason.Inlines().Append(times);
        }
        Grid::SetColumn(reason, 1);
        row.Children().Append(reason);
        return row;
    }

    void AgentTranscriptOverlay::_PrepareDiffCards(const std::vector<::Agentmaster::MdBlock>& blocks,
                                                   const ::Agentmaster::TranscriptItemModel& model,
                                                   std::vector<std::shared_ptr<DiffCard>>& out)
    {
        out.clear();
        out.reserve(model.cards.size());
        for (const auto& [blockIndex, item] : model.cards)
        {
            auto card = std::make_shared<DiffCard>();
            card->block = blockIndex;
            card->item = item;
            if (blockIndex < blocks.size())
            {
                const auto& block = blocks[blockIndex];
                auto parsed = ::Agentmaster::ParseUnifiedDiff(block.code);
                card->hunks = std::move(parsed.hunks);
                card->numbered = !parsed.unnumbered;
                card->truncated = block.truncated;
                card->added = parsed.added;
                card->removed = parsed.removed;
                // The file Expand reads: the "+++" side - none for "/dev/null" (nothing is left of it).
                if (!parsed.newPath.empty() && parsed.newPath != L"/dev/null")
                {
                    card->filePath = parsed.newPath;
                }
                SplitDiffInfo(block.infoRest, card->shown, card->meta);
                if (card->shown.empty())
                {
                    card->shown = card->filePath.empty() ? std::wstring{ L"(a file)" } : card->filePath;
                }
            }
            size_t lineCount = 0;
            int largest = 0;
            for (const auto& hunk : card->hunks)
            {
                lineCount += hunk.rows.size();
                largest = (std::max)({ largest, hunk.oldStart + hunk.oldLines, hunk.newStart + hunk.newLines });
            }
            // Room for the numbers a few expansions below the last hunk reach too, so the numbers column never widens mid-card.
            card->numberDigits = DiffNumberDigits(largest + 4 * kDiffExpandStep);
            // GitHub's "large diffs are not rendered by default": a long card starts closed and builds its body on its first open.
            card->open = lineCount <= kDiffCardOpenRows;
            // What Expand reveals is counted per hunk in the model (kept while the card's XAML comes and goes), and each hunk's
            // place in the file is looked up once (-2: not yet).
            card->revealedAbove.assign(card->hunks.size(), 0);
            card->revealedBelow.assign(card->hunks.size(), 0);
            card->located.assign(card->hunks.size(), -2);
            out.push_back(std::move(card));
        }
    }

    void AgentTranscriptOverlay::_ScanDiffItems(const std::vector<::Agentmaster::MdBlock>& blocks,
                                                const ::Agentmaster::TranscriptItemModel& model,
                                                const std::vector<std::shared_ptr<DiffCard>>& cards,
                                                LevelRender& out)
    {
        out.diffTurnItems.clear();
        out.diffTempItems.clear();
        out.diffTempHeadings.clear();
        DiffTempTally tally; // the turn being walked (its heading's item, its temporary share so far)
        bool inTurn = false; // a turn heading was seen: the cards below belong to it
        std::vector<std::wstring> turnFiles; // the turn's temporary files counted so far (few: a linear find is fine)
        const auto flush = [&]() {
            if (inTurn && tally.files > 0)
            {
                out.diffTempHeadings.push_back(tally);
            }
        };
        size_t nextCard = 0; // cards are in model.cards order = item order: walked side by side with the items
        for (size_t i = 0; i < model.items.size(); ++i)
        {
            const auto& item = model.items[i];
            if (item.kind == ::Agentmaster::TranscriptItemKind::DiffCard)
            {
                // Its model: the card made for this item (the two lists are in the same order; a mismatch skips it).
                // (A null entry - never made by _PrepareDiffCards - is stepped over, so it cannot stall the walk.)
                while (nextCard < cards.size() && (!cards[nextCard] || cards[nextCard]->item < i))
                {
                    ++nextCard;
                }
                if (nextCard >= cards.size() || cards[nextCard]->item != i)
                {
                    continue;
                }
                const auto& card = *cards[nextCard];
                if (!IsDiffTempPath(card.shown))
                {
                    continue;
                }
                out.diffTempItems.push_back(i);
                if (inTurn)
                {
                    // The heading counts a file once however many blocks show it (one per edit when they did not compose),
                    // and every block's lines.
                    if (std::find(turnFiles.begin(), turnFiles.end(), card.shown) == turnFiles.end())
                    {
                        turnFiles.push_back(card.shown);
                        ++tally.files;
                    }
                    tally.added += card.added;
                    tally.removed += card.removed;
                }
                continue;
            }
            if (item.block >= blocks.size())
            {
                continue; // the closing note (its "block" is the block count)
            }
            const auto& block = blocks[item.block];
            if (item.kind == ::Agentmaster::TranscriptItemKind::DiffHeading ||
                (item.kind == ::Agentmaster::TranscriptItemKind::Block && item.fold < 0 && IsDiffWorkBeforeHeading(block)))
            {
                flush();
                // A turn of the scroll sync: it spans from this heading to the next one's.
                out.diffTurnItems.push_back(i);
                tally = DiffTempTally{};
                tally.item = i;
                inTurn = true;
                turnFiles.clear();
                continue;
            }
            // A temporary file the turn changed back: its note ("_temp/x: changed and changed back in this turn - no net
            // change._", a top-level paragraph) goes with the file's cards. The heading never counted it.
            if (item.kind == ::Agentmaster::TranscriptItemKind::Block && item.fold < 0 && block.kind == ::Agentmaster::MdBlockKind::Paragraph &&
                block.containers.empty() && IsDiffTempPath(DiffNoNetChangeNotePath(BlockText(block))))
            {
                out.diffTempItems.push_back(i);
            }
        }
        flush();
    }

    void AgentTranscriptOverlay::_ReleaseDiffCardXaml(DiffCard& card) noexcept
    {
        // The XAML goes with the card's item; nothing here is UI-affine (dropping references only), and the model stays.
        card.bodyBuilt = false;
        card.root = nullptr;
        card.body = nullptr;
        card.chevron = nullptr;
        card.viewed = nullptr;
        card.note = nullptr;
        card.hunkPanels.clear();
        card.expandRows.clear();
        card.expandLabels.clear();
        card.rowCode.clear(); // the code text blocks (§3o): their colors stay in the model (rowRuns), for the next build
        card.revealedCode.clear();
    }

    FrameworkElement AgentTranscriptOverlay::_BuildDiffCard(const std::shared_ptr<DiffCard>& card)
    {
        // A card built again after its release starts from no XAML at all (the model says how to draw it).
        _ReleaseDiffCardXaml(*card);

        // --- the frame: square - a rounded element with children is a composition node every frame walks ---
        Border frame;
        frame.Background(_diff.card);
        frame.BorderBrush(_diff.border);
        frame.BorderThickness(Thickness{ 1, 1, 1, 1 });
        StackPanel stack;
        frame.Child(stack);

        // --- the header bar: [the toggle: chevron · +a -d · five squares · path · what it is] [Viewed] ---
        Grid head;
        head.Background(_diff.head);
        {
            ColumnDefinition toggleColumn;
            toggleColumn.Width(GridLength{ 1, GridUnitType::Star });
            ColumnDefinition viewedColumn;
            viewedColumn.Width(GridLength{ 0, GridUnitType::Auto });
            head.ColumnDefinitions().Append(toggleColumn);
            head.ColumnDefinitions().Append(viewedColumn);
        }
        // Nothing inside the toggle takes hits: the button must be the only target (the badge's mkIconBtn lesson).
        FontIcon chevron;
        chevron.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        chevron.Glyph(card->open ? kFoldOpenGlyph : kFoldClosedGlyph);
        chevron.FontSize(9);
        chevron.Width(kFoldChevronWidth);
        chevron.Foreground(_diff.meta);
        chevron.VerticalAlignment(VerticalAlignment::Center);
        chevron.IsHitTestVisible(false);
        Grid::SetColumn(chevron, 0);
        TextBlock counts;
        counts.FontSize(12);
        counts.VerticalAlignment(VerticalAlignment::Center);
        counts.Margin(Thickness{ 8, 0, 0, 0 });
        counts.IsHitTestVisible(false);
        if (card->added > 0 || card->removed == 0)
        {
            Run added;
            added.Text(L"+" + std::to_wstring(card->added));
            added.Foreground(_diff.plus);
            counts.Inlines().Append(added);
        }
        if (card->removed > 0)
        {
            Run removed;
            removed.Text(std::wstring{ card->added > 0 ? L" " : L"" } + L"\x2212" + std::to_wstring(card->removed));
            removed.Foreground(_diff.minus);
            counts.Inlines().Append(removed);
        }
        Grid::SetColumn(counts, 1);
        // GitHub's five diffstat squares: childless (rounded but childless is no composition node of its own).
        StackPanel bars;
        bars.Orientation(Orientation::Horizontal);
        bars.Spacing(1);
        bars.VerticalAlignment(VerticalAlignment::Center);
        bars.Margin(Thickness{ 6, 0, 10, 0 });
        bars.IsHitTestVisible(false);
        {
            const auto [green, red] = DiffBarSquares(card->added, card->removed);
            for (int square = 0; square < 5; ++square)
            {
                Border cell;
                cell.Width(7);
                cell.Height(7);
                cell.CornerRadius(CornerRadius{ 1, 1, 1, 1 });
                cell.Background(square < green ? _diff.plus : square < green + red ? _diff.minus : _diff.border);
                bars.Children().Append(cell);
            }
        }
        Grid::SetColumn(bars, 2);
        TextBlock path;
        if (IsDiffTempPath(card->shown))
        {
            // A TEMPORARY file (a session's scratchpad, %TEMP%): its "temp/" in the accent and semibold, so a card the temp
            // button would hide reads as one at a glance; the rest of the name as every card draws it.
            Run tempRun;
            tempRun.Text(winrt::hstring{ kDiffTempPrefix });
            tempRun.Foreground(_diff.expandText);
            tempRun.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            path.Inlines().Append(tempRun);
            Run nameRun;
            nameRun.Text(winrt::hstring{ std::wstring_view{ card->shown }.substr(kDiffTempPrefix.size()) });
            path.Inlines().Append(nameRun);
        }
        else
        {
            path.Text(winrt::hstring{ card->shown });
        }
        path.FontFamily(_monoFont);
        path.FontSize(12);
        path.Foreground(_diff.code);
        path.TextWrapping(TextWrapping::NoWrap);
        path.TextTrimming(TextTrimming::CharacterEllipsis);
        path.VerticalAlignment(VerticalAlignment::Center);
        path.IsHitTestVisible(false);
        Grid::SetColumn(path, 3);
        TextBlock what;
        what.Text(winrt::hstring{ card->meta });
        what.FontSize(11.5);
        what.Foreground(_diff.meta);
        what.TextWrapping(TextWrapping::NoWrap);
        what.VerticalAlignment(VerticalAlignment::Center);
        what.Margin(Thickness{ 10, 0, 0, 0 });
        what.IsHitTestVisible(false);
        Grid::SetColumn(what, 4);
        Grid toggleContent;
        for (const auto width : { GridLength{ 0, GridUnitType::Auto }, GridLength{ 0, GridUnitType::Auto }, GridLength{ 0, GridUnitType::Auto }, GridLength{ 1, GridUnitType::Star }, GridLength{ 0, GridUnitType::Auto } })
        {
            ColumnDefinition column;
            column.Width(width);
            toggleContent.ColumnDefinitions().Append(column);
        }
        toggleContent.Children().Append(chevron);
        toggleContent.Children().Append(counts);
        toggleContent.Children().Append(bars);
        toggleContent.Children().Append(path);
        toggleContent.Children().Append(what);
        Button toggle;
        toggle.Background(_transparentBrush); // transparent (not null): hit-testable, and the template still shows hover
        toggle.BorderThickness(Thickness{ 0, 0, 0, 0 });
        toggle.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
        toggle.Padding(Thickness{ 10, 6, 10, 6 });
        toggle.MinWidth(0);
        toggle.MinHeight(0);
        toggle.HorizontalAlignment(HorizontalAlignment::Stretch);
        toggle.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        toggle.Content(toggleContent);
        AgentSetTip(toggle, winrt::hstring{ (card->filePath.empty() ? card->shown : card->filePath) + L"\nClick to open or close this file's changes." });
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(toggle, winrt::hstring{ L"Changes to " + card->shown + (card->meta.empty() ? std::wstring{} : L", " + card->meta) });
        Grid::SetColumn(toggle, 0);
        head.Children().Append(toggle);
        CheckBox viewed;
        viewed.Content(winrt::box_value(winrt::hstring{ L"Viewed" }));
        viewed.FontSize(11.5);
        viewed.Foreground(_diff.meta);
        viewed.MinWidth(0);
        viewed.MinHeight(0);
        viewed.VerticalAlignment(VerticalAlignment::Center);
        viewed.Margin(Thickness{ 6, 0, 10, 0 });
        // Ticked when the reader ticked it before this card's XAML was released (a programmatic IsChecked raises no Click).
        viewed.IsChecked(card->isViewed);
        AgentSetTip(viewed, winrt::hstring{ L"Viewed: closes this file's changes and dims it in the outline, while the transcript stays open." });
        Grid::SetColumn(viewed, 1);
        head.Children().Append(viewed);
        stack.Children().Append(head);

        // --- the body: the header's rule, then the hunks (built now, or on the first open of a long card) ---
        StackPanel body;
        body.Visibility(card->open ? Visibility::Visible : Visibility::Collapsed);
        Border headRule; // childless: no composition node
        headRule.Height(1);
        headRule.Background(_diff.border);
        body.Children().Append(headRule);
        stack.Children().Append(body);

        card->root = frame;
        card->body = body;
        card->chevron = chevron;
        card->viewed = viewed;
        if (card->open)
        {
            _BuildDiffCardBody(card);
        }
        // The handlers reach the overlay and the card WEAKLY: the card owns its XAML, the XAML owns the handlers - a strong
        // reference here would be a cycle nothing frees (CLAUDE.md "A handler that captures its own element").
        toggle.Click([weak = get_weak(), weakCard = std::weak_ptr<DiffCard>{ card }](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            try
            {
                const auto self = weak.get();
                const auto target = weakCard.lock();
                if (self && target)
                {
                    self->_SetDiffCardOpen(target, !target->open);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff card toggle"); // the card stays as it was
            }
        });
        // Click, never Checked / Unchecked: only the user's own click (a press, Space) means "viewed".
        viewed.Click([weak = get_weak(), weakCard = std::weak_ptr<DiffCard>{ card }](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            try
            {
                const auto self = weak.get();
                const auto target = weakCard.lock();
                if (self && target && target->viewed)
                {
                    const auto checked = target->viewed.IsChecked();
                    self->_SetDiffCardViewed(target, checked && checked.Value());
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff card viewed"); // the card stays as it was
            }
        });
        return frame;
    }

    void AgentTranscriptOverlay::_BuildDiffCardBody(const std::shared_ptr<DiffCard>& card)
    {
        if (!card || card->bodyBuilt || !card->body)
        {
            return;
        }
        // Marked FIRST: a failure part-way leaves what was built, never a second copy on the next open.
        card->bodyBuilt = true;
        const size_t count = card->hunks.size();
        card->hunkPanels.assign(count, StackPanel{ nullptr });
        // The MODEL's counts (what Expand revealed, where each hunk is in the file) are kept across releases
        // (_PrepareDiffCards sized them); only a card that never had them gets them here.
        if (card->revealedAbove.size() != count || card->revealedBelow.size() != count || card->located.size() != count)
        {
            card->revealedAbove.assign(count, 0);
            card->revealedBelow.assign(count, 0);
            card->located.assign(count, -2);
        }
        card->expandRows.assign(count + 1, Button{ nullptr });
        card->expandLabels.assign(count + 1, TextBlock{ nullptr });
        // Each hunk's code text blocks as built (§3o: colors that arrive later go onto them in place) and the revealed lines'
        // (filled by _ReapplyDiffReveals below, and by every Expand click).
        card->rowCode.assign(count, {});
        card->revealedCode.clear();
        // Expand reads the file as it is now (the user's pick), so it needs a file and line numbers to find the hunk by.
        const bool expandable = card->numbered && !card->filePath.empty();
        // The hunks go straight into the body: no horizontal scroll view - the code WRAPS (the user's "word wrap without
        // horizontal scrollbar"), each line in its own grid row (_MakeDiffLines), so the page's width is the card's.
        const double numbersWidth = DiffNumbersColumnWidth(card->numberDigits);
        for (size_t h = 0; h < count; ++h)
        {
            const auto& hunk = card->hunks[h];
            // An expand row only where lines lie above the hunk (one at the file's first line has none).
            if (expandable && DiffLinesAboveHunk(card->hunks, h) > 0)
            {
                card->body.Children().Append(_MakeDiffExpandRow(card, h));
            }
            StackPanel hunkPanel;
            if (card->numbered)
            {
                // GitHub's "@@" row on its blue band, its words where the code starts - wrapping too (a long function name
                // in its section), a line high at least.
                Grid header;
                header.Background(_diff.hunkBand);
                header.MinHeight(kDiffLineHeight);
                TextBlock words;
                words.Text(winrt::hstring{ DiffDisplayLine(::Agentmaster::FormatHunkHeader(hunk)) });
                words.FontFamily(_monoFont);
                words.FontSize(kDiffFontSize);
                words.Foreground(_diff.meta);
                words.TextWrapping(TextWrapping::Wrap);
                words.LineHeight(kDiffLineHeight);
                words.LineStackingStrategy(LineStackingStrategy::BlockLineHeight);
                words.VerticalAlignment(VerticalAlignment::Center);
                words.Margin(Thickness{ numbersWidth + 4.0, 0, 12, 0 });
                header.Children().Append(words);
                hunkPanel.Children().Append(header);
            }
            // The hunk's rows in the code theme's colors once the highlighter answered (§3o; DiffCard::rowRuns, a row per hunk
            // row) - and their code text blocks kept (DiffCard::rowCode), so colors arriving later are set on them in place.
            const auto* rowRuns = card->rowRuns.size() == count && card->rowRuns[h].size() == hunk.rows.size() ? &card->rowRuns[h] : nullptr;
            hunkPanel.Children().Append(_MakeDiffLines(::Agentmaster::NumberHunkRows(hunk), card->numberDigits, false, rowRuns, &card->rowCode[h]));
            card->body.Children().Append(hunkPanel);
            card->hunkPanels[h] = hunkPanel;
        }
        if (expandable && count > 0)
        {
            card->body.Children().Append(_MakeDiffExpandRow(card, count));
        }
        const auto addNote = [this, &card](std::wstring_view words) {
            TextBlock note;
            note.Text(winrt::hstring{ words });
            note.FontSize(11.5);
            note.Foreground(_diff.meta);
            note.TextWrapping(TextWrapping::Wrap);
            note.Margin(Thickness{ 10, 4, 10, 6 });
            card->body.Children().Append(note);
        };
        if (!card->numbered)
        {
            addNote(L"No line numbers: Claude Code recorded only the replaced text of this change, so nothing around it can be shown.");
        }
        if (card->truncated)
        {
            addNote(L"This change is cut here - it is too long to show in full. The header's Copy button copies the whole text.");
        }
        // A card built again (its XAML was released when it left the viewport) shows again what Expand had revealed.
        _ReapplyDiffReveals(*card);
        // The file may be read already (another card of it expanded): the rows say what they can show right away.
        if (expandable)
        {
            if (const auto known = _diffFiles.find(card->filePath); known != _diffFiles.end())
            {
                _SyncDiffExpandRows(*card, known->second.get(), known->second == nullptr);
            }
        }
    }

    void AgentTranscriptOverlay::_ReapplyDiffReveals(DiffCard& card)
    {
        const size_t count = card.hunks.size();
        if (count == 0 || !card.bodyBuilt || card.hunkPanels.size() != count || card.located.size() != count)
        {
            return;
        }
        const bool any = std::any_of(card.revealedAbove.begin(), card.revealedAbove.end(), [](int n) { return n > 0; }) ||
                         std::any_of(card.revealedBelow.begin(), card.revealedBelow.end(), [](int n) { return n > 0; });
        if (!any)
        {
            return;
        }
        // Revealed lines came from the file as it was read for this open; it is cached until the overlay closes, refreshes or
        // retargets - and those drop the card models too, so a reveal always finds its file here.
        const auto known = _diffFiles.find(card.filePath);
        if (known == _diffFiles.end() || !known->second)
        {
            return;
        }
        const auto& lines = *known->second;
        for (size_t h = 0; h < count; ++h)
        {
            const int at = card.located[h];
            if (at < 0 || !card.hunkPanels[h])
            {
                continue;
            }
            const auto& hunk = card.hunks[h];
            // A file the change CREATED had no old side: its revealed lines get no old numbers.
            const bool oldSide = DiffSideCount(hunk, L'-') > 0;
            if (const int above = card.revealedAbove[h]; above > 0)
            {
                // Under the hunk's "@@" row: the lines [at - above, at), read upwards by the clicks, drawn as one run - in the
                // file's own colors when it was highlighted (§3o).
                const auto rows = DiffRevealRows(hunk, lines, at, at - above, at, oldSide, true);
                const auto runs = _FileLineRuns(card.filePath, at - above, at);
                std::vector<TextBlock> texts; // the lines' code text blocks: the file's colors land on them in place later
                card.hunkPanels[h].Children().InsertAt(card.numbered ? 1u : 0u, _MakeDiffLines(rows, card.numberDigits, true, runs.empty() ? nullptr : &runs, &texts));
                _NoteRevealedCode(card, at - above, texts);
            }
            if (const int below = card.revealedBelow[h]; below > 0)
            {
                const int end = at + DiffSideCount(hunk, L'+'); // the file line right after the hunk
                const auto rows = DiffRevealRows(hunk, lines, at, end, end + below, oldSide, false);
                const auto runs = _FileLineRuns(card.filePath, end, end + below);
                std::vector<TextBlock> texts;
                card.hunkPanels[h].Children().Append(_MakeDiffLines(rows, card.numberDigits, true, runs.empty() ? nullptr : &runs, &texts));
                _NoteRevealedCode(card, end, texts);
            }
        }
        if (!card.note && card.body)
        {
            // The legend, once per card: what the yellow edge means.
            card.note = TextBlock{};
            card.note.Text(kDiffNowNote);
            card.note.FontSize(11.5);
            card.note.Foreground(_diff.meta);
            card.note.TextWrapping(TextWrapping::Wrap);
            card.note.Margin(Thickness{ 10, 4, 10, 6 });
            card.body.Children().Append(card.note);
        }
    }

    FrameworkElement AgentTranscriptOverlay::_MakeDiffLines(const std::vector<::Agentmaster::DiffRow>& rows,
                                                            int digits,
                                                            bool fromFileNow,
                                                            const std::vector<std::vector<::Agentmaster::CodeRun>>* rowRuns,
                                                            std::vector<TextBlock>* codeTexts) const
    {
        if (codeTexts)
        {
            codeTexts->clear();
            codeTexts->reserve(rows.size());
        }
        // [numbers | code]: the numbers cell a fixed width (its text is monospace and padded, DiffNumbersText), the code a
        // star - so it takes the rest of the card's width, WRAPS inside it, and the bands below reach the card's right edge.
        Grid grid;
        ColumnDefinition numbersColumn;
        numbersColumn.Width(GridLength{ DiffNumbersColumnWidth(digits), GridUnitType::Pixel });
        ColumnDefinition codeColumn;
        codeColumn.Width(GridLength{ 1, GridUnitType::Star });
        grid.ColumnDefinitions().Append(numbersColumn);
        grid.ColumnDefinitions().Append(codeColumn);
        // One Auto row per line: a wrapped line's row grows to its visual lines, and the next line starts below it - the
        // numbers of every line stay level with that line's FIRST visual line, whatever the width.
        const auto count = static_cast<int32_t>(rows.size());
        for (int32_t line = 0; line < count; ++line)
        {
            RowDefinition definition;
            definition.Height(GridLength{ 0, GridUnitType::Auto });
            grid.RowDefinitions().Append(definition);
        }
        // The bands first (drawn under the text): one per run of added / removed lines, spanning the run's rows across both
        // columns, and a stronger one under their numbers. Childless and never hit-tested; a band spans rows (RowSpan), so it
        // follows the lines' wrapped heights by itself.
        for (size_t first = 0; first < rows.size();)
        {
            const wchar_t kind = rows[first].kind;
            size_t end = first + 1;
            while (end < rows.size() && rows[end].kind == kind)
            {
                ++end;
            }
            if (kind == L'+' || kind == L'-')
            {
                const bool added = kind == L'+';
                const auto top = static_cast<int32_t>(first);
                const auto span = static_cast<int32_t>(end - first);
                Border band;
                band.Background(added ? _diff.addBand : _diff.removeBand);
                band.IsHitTestVisible(false);
                Grid::SetRow(band, top);
                Grid::SetRowSpan(band, span);
                Grid::SetColumnSpan(band, 2);
                grid.Children().Append(band);
                Border numbers;
                numbers.Background(added ? _diff.addNumberBand : _diff.removeNumberBand);
                numbers.IsHitTestVisible(false);
                Grid::SetRow(numbers, top);
                Grid::SetRowSpan(numbers, span);
                grid.Children().Append(numbers);
            }
            first = end;
        }
        if (fromFileNow && count > 0)
        {
            // The yellow edge of lines read from the file as it is now (they may be newer than the turn): every row.
            Border edge;
            edge.Width(3);
            edge.HorizontalAlignment(HorizontalAlignment::Left);
            edge.Background(_diff.now);
            edge.IsHitTestVisible(false);
            Grid::SetRowSpan(edge, count);
            grid.Children().Append(edge);
        }
        // Each line: its numbers cell and its code cell, both one pitch per visual line (BlockLineHeight) and top-aligned, so
        // the numbers sit on the code's first line whatever font fallback a character needs.
        for (int32_t line = 0; line < count; ++line)
        {
            const auto& row = rows[static_cast<size_t>(line)];
            TextBlock numbers;
            numbers.Text(winrt::hstring{ DiffNumbersText(row, digits) });
            numbers.FontFamily(_monoFont);
            numbers.FontSize(kDiffFontSize);
            numbers.Foreground(_diff.number);
            numbers.TextWrapping(TextWrapping::NoWrap);
            numbers.LineHeight(kDiffLineHeight);
            numbers.LineStackingStrategy(LineStackingStrategy::BlockLineHeight);
            numbers.VerticalAlignment(VerticalAlignment::Top);
            numbers.Padding(Thickness{ kDiffNumbersPadLeft, 0, kDiffNumbersPadRight, 0 });
            Grid::SetRow(numbers, line);
            grid.Children().Append(numbers);
            // The code: selectable with the shared text menu (a line copies as code, without its numbers or mark), WRAPPING
            // at the card's edge (the text block's own Wrap: word boundaries first, a long token broken when it must). At
            // least a line high, so an empty line keeps its row.
            auto code = _MakeTextBlock(kDiffFontSize);
            if (row.kind == L'\\')
            {
                // "\ No newline at end of file": the diff's own note, never code.
                code.Text(winrt::hstring{ L"\\" + DiffDisplayLine(row.text) });
                code.Foreground(_diff.meta);
                if (codeTexts)
                {
                    codeTexts->push_back(TextBlock{ nullptr }); // no code to recolor - the slot keeps the rows parallel
                }
            }
            else
            {
                // The code in the code theme (§3o): its runs' colors once highlighted (offsets match the displayed line, which
                // DiffDisplayLine changes only character for character - a cut line's runs are clipped), else the theme's text.
                const auto* runs = rowRuns && static_cast<size_t>(line) < rowRuns->size() ? &(*rowRuns)[static_cast<size_t>(line)] : nullptr;
                _SetCodeText(code, DiffDisplayLine(row.text), runs);
                if (codeTexts)
                {
                    codeTexts->push_back(code); // colors arriving later land on it in place (_RecolorCardRows / _RecolorRevealedCode)
                }
            }
            code.FontFamily(_monoFont);
            code.LineHeight(kDiffLineHeight);
            code.LineStackingStrategy(LineStackingStrategy::BlockLineHeight);
            code.MinHeight(kDiffLineHeight);
            code.VerticalAlignment(VerticalAlignment::Top);
            code.Padding(Thickness{ 4, 0, 12, 0 });
            Grid::SetRow(code, line);
            Grid::SetColumn(code, 1);
            grid.Children().Append(code);
        }
        return grid;
    }

    Button AgentTranscriptOverlay::_MakeDiffExpandRow(const std::shared_ptr<DiffCard>& card, size_t row)
    {
        const size_t count = card->hunks.size();
        const bool below = row >= count;
        const bool first = row == 0 && !below;
        // Before the file is read, the hunks' numbers say how many lines lie above (a gap or the file's start); below the
        // last hunk nothing is known yet.
        const std::wstring words = below ? DiffExpandLabel(true, false, -1) : DiffExpandLabel(false, first, DiffLinesAboveHunk(card->hunks, row));
        FontIcon arrow;
        arrow.FontFamily(FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        arrow.Glyph(below ? kDiffExpandDownGlyph : first ? kDiffExpandUpGlyph : kDiffExpandBothGlyph);
        arrow.FontSize(10);
        arrow.Foreground(_diff.expandText);
        arrow.HorizontalAlignment(HorizontalAlignment::Center);
        arrow.VerticalAlignment(VerticalAlignment::Center);
        arrow.IsHitTestVisible(false); // the button must be the only target (the badge's mkIconBtn lesson)
        Grid::SetColumn(arrow, 0);
        TextBlock label;
        label.Text(winrt::hstring{ words });
        label.FontSize(12);
        label.Foreground(_diff.expandText);
        label.TextWrapping(TextWrapping::NoWrap);
        label.VerticalAlignment(VerticalAlignment::Center);
        label.IsHitTestVisible(false);
        Grid::SetColumn(label, 1);
        Grid content;
        ColumnDefinition arrowColumn; // the numbers' width: the arrow sits in the numbers column, the words where code starts
        arrowColumn.Width(GridLength{ DiffNumbersColumnWidth(card->numberDigits), GridUnitType::Pixel });
        ColumnDefinition labelColumn;
        labelColumn.Width(GridLength{ 1, GridUnitType::Star });
        content.ColumnDefinitions().Append(arrowColumn);
        content.ColumnDefinitions().Append(labelColumn);
        content.Children().Append(arrow);
        content.Children().Append(label);
        Button button;
        button.Background(_diff.expandBand);
        button.BorderThickness(Thickness{ 0, 0, 0, 0 });
        button.CornerRadius(CornerRadius{ 0, 0, 0, 0 }); // square: a rounded template is a composition node per row
        button.Padding(Thickness{ 0, 3, 0, 3 });
        button.MinWidth(0);
        button.MinHeight(0);
        button.HorizontalAlignment(HorizontalAlignment::Stretch);
        button.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        button.Content(content);
        AgentSetTip(button, winrt::hstring{ kDiffExpandTip });
        winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(button, winrt::hstring{ words });
        // The row by its INDEX and the card weakly (the card owns the button: a strong reference would be a cycle).
        button.Click([weak = get_weak(), weakCard = std::weak_ptr<DiffCard>{ card }, row](const winrt::Windows::Foundation::IInspectable&, const RoutedEventArgs&) {
            try
            {
                const auto self = weak.get();
                const auto target = weakCard.lock();
                if (self && target)
                {
                    self->_ExpandDiffCard(target, row);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff expand row"); // the card stays as it was
            }
        });
        if (row < card->expandRows.size())
        {
            card->expandRows[row] = button;
            card->expandLabels[row] = label;
        }
        return button;
    }

    void AgentTranscriptOverlay::_SetDiffCardOpen(const std::shared_ptr<DiffCard>& card, bool open)
    {
        if (!card)
        {
            return;
        }
        if (open && !card->bodyBuilt)
        {
            _BuildDiffCardBody(card); // a long card's first open: its body is made now
        }
        card->open = open;
        if (card->body)
        {
            card->body.Visibility(open ? Visibility::Visible : Visibility::Collapsed);
        }
        if (card->chevron)
        {
            card->chevron.Glyph(open ? kFoldOpenGlyph : kFoldClosedGlyph);
        }
    }

    void AgentTranscriptOverlay::_SetDiffCardViewed(const std::shared_ptr<DiffCard>& card, bool viewed)
    {
        if (!card)
        {
            return;
        }
        // In the model, so a card built again after its XAML was released shows the box as the reader left it.
        card->isViewed = viewed;
        // GitHub's rule: a file marked viewed folds away; unmarked, it opens again.
        _SetDiffCardOpen(card, !viewed);
        // Its outline entry dims while it is viewed (only the Diff view has cards).
        const auto& view = _levels[static_cast<size_t>(::Agentmaster::TranscriptView::Diff)];
        for (const auto& entry : view.outlineFiles)
        {
            if (entry.first == card->block && entry.second)
            {
                entry.second.Opacity(viewed ? 0.45 : 1.0);
                break;
            }
        }
    }

    void AgentTranscriptOverlay::_ExpandDiffCard(const std::shared_ptr<DiffCard>& card, size_t row) noexcept
    {
        try
        {
            if (!_open || !card || card->filePath.empty() || !card->numbered || row > card->hunks.size())
            {
                return;
            }
            if (const auto known = _diffFiles.find(card->filePath); known != _diffFiles.end())
            {
                _ApplyDiffExpansion(*card, row, known->second);
                return;
            }
            // Not read yet: this click waits for the read - one read per file, however many clicks queue behind it.
            const bool reading = std::any_of(_diffExpandWaiting.begin(), _diffExpandWaiting.end(), [&card](const auto& waiting) {
                return std::get<0>(waiting) == card->filePath;
            });
            _diffExpandWaiting.emplace_back(card->filePath, std::weak_ptr<DiffCard>{ card }, row);
            if (row < card->expandLabels.size() && card->expandLabels[row])
            {
                card->expandLabels[row].Text(L"Reading the file\x2026");
            }
            if (!reading)
            {
                _LoadDiffFileAsync(get_weak(), _dispatcher, card->filePath, _generation);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the card stays as it was; another click tries again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff expand");
        }
    }

    void AgentTranscriptOverlay::_ApplyDiffExpansion(DiffCard& card, size_t row, const std::shared_ptr<const std::vector<std::wstring>>& fileLines)
    {
        const size_t count = card.hunks.size();
        if (count == 0 || row > count || card.located.size() != count || card.revealedAbove.size() != count || card.revealedBelow.size() != count)
        {
            return;
        }
        // The card's XAML may have been released while its file was read (the reader scrolled on): the MODEL still counts the
        // step, and the card's next build shows it (_ReapplyDiffReveals). Only a built body gets the rows now.
        const bool built = card.bodyBuilt && card.hunkPanels.size() == count;
        if (!fileLines)
        {
            if (built)
            {
                _SyncDiffExpandRows(card, nullptr, true); // the file cannot be read: every row says so
            }
            return;
        }
        const auto& lines = *fileLines;
        // Every hunk's place in the file now, once: a gap's count needs the hunk above it too.
        for (size_t h = 0; h < count; ++h)
        {
            if (card.located[h] == -2)
            {
                card.located[h] = ::Agentmaster::LocateHunkNewSide(lines, card.hunks[h]);
            }
        }
        const size_t h = row < count ? row : count - 1;
        const auto& hunk = card.hunks[h];
        const int at = card.located[h];
        bool revealed = false;
        if (at >= 0)
        {
            // A file the change CREATED had no old side: its expanded lines get no old numbers.
            const bool oldSide = DiffSideCount(hunk, L'-') > 0;
            if (row < count)
            {
                const int remaining = DiffRemainingAbove(card.hunks, card.located, card.revealedAbove, h);
                if (remaining > 0)
                {
                    // A short gap between two hunks opens whole (GitHub's way); otherwise one step, read upwards.
                    const int take = DiffExpandTake(remaining, h > 0);
                    const int end = at - card.revealedAbove[h]; // one past the last line this step shows
                    if (built && card.hunkPanels[h])
                    {
                        // Under the hunk's "@@" row, above the lines shown before: the file is read upwards (in its own colors
                        // when it was highlighted, §3o).
                        const auto rows = DiffRevealRows(hunk, lines, at, end - take, end, oldSide, true);
                        const auto runs = _FileLineRuns(card.filePath, end - take, end);
                        std::vector<TextBlock> texts;
                        card.hunkPanels[h].Children().InsertAt(card.numbered ? 1u : 0u, _MakeDiffLines(rows, card.numberDigits, true, runs.empty() ? nullptr : &runs, &texts));
                        _NoteRevealedCode(card, end - take, texts);
                    }
                    card.revealedAbove[h] += take;
                    revealed = true;
                }
            }
            else
            {
                const int end = at + DiffSideCount(hunk, L'+'); // the file line right after the hunk
                const int remaining = DiffRemainingBelow(lines.size(), at, hunk, card.revealedBelow[h]);
                if (remaining > 0)
                {
                    const int take = DiffExpandTake(remaining, false);
                    const int first = end + card.revealedBelow[h];
                    if (built && card.hunkPanels[h])
                    {
                        const auto rows = DiffRevealRows(hunk, lines, at, first, first + take, oldSide, false);
                        const auto runs = _FileLineRuns(card.filePath, first, first + take);
                        std::vector<TextBlock> texts;
                        card.hunkPanels[h].Children().Append(_MakeDiffLines(rows, card.numberDigits, true, runs.empty() ? nullptr : &runs, &texts));
                        _NoteRevealedCode(card, first, texts);
                    }
                    card.revealedBelow[h] += take;
                    revealed = true;
                }
            }
        }
        if (!built)
        {
            return; // the next build draws the rows, their labels and the legend from the model
        }
        if (revealed && !card.note && card.body)
        {
            // The legend, once per card: what the yellow edge means.
            card.note = TextBlock{};
            card.note.Text(kDiffNowNote);
            card.note.FontSize(11.5);
            card.note.Foreground(_diff.meta);
            card.note.TextWrapping(TextWrapping::Wrap);
            card.note.Margin(Thickness{ 10, 4, 10, 6 });
            card.body.Children().Append(card.note);
        }
        _SyncDiffExpandRows(card, &lines, false);
    }

    void AgentTranscriptOverlay::_SyncDiffExpandRows(DiffCard& card, const std::vector<std::wstring>* fileLines, bool readFailed)
    {
        const size_t count = card.hunks.size();
        if (count == 0 || card.located.size() != count)
        {
            return;
        }
        if (fileLines)
        {
            for (size_t h = 0; h < count; ++h)
            {
                if (card.located[h] == -2)
                {
                    card.located[h] = ::Agentmaster::LocateHunkNewSide(*fileLines, card.hunks[h]);
                }
            }
        }
        for (size_t row = 0; row <= count && row < card.expandRows.size() && row < card.expandLabels.size(); ++row)
        {
            const auto& button = card.expandRows[row];
            const auto& label = card.expandLabels[row];
            if (!button || !label)
            {
                continue; // no row there (a hunk at the file's start)
            }
            const bool below = row >= count;
            const size_t h = below ? count - 1 : row;
            int remaining = -1; // -1: not known yet
            std::wstring why; // set: the row can show nothing, and says why
            if (readFailed)
            {
                why = L"The file cannot be read now - it was moved, deleted or is locked";
            }
            else if (fileLines)
            {
                if (card.located[h] < 0)
                {
                    why = L"These lines are no longer in the file - it changed after this turn";
                }
                else if (below)
                {
                    remaining = DiffRemainingBelow(fileLines->size(), card.located[h], card.hunks[h], card.revealedBelow[h]);
                }
                else
                {
                    remaining = DiffRemainingAbove(card.hunks, card.located, card.revealedAbove, h);
                }
            }
            else if (!below)
            {
                remaining = std::max(DiffLinesAboveHunk(card.hunks, h) - card.revealedAbove[h], 0);
            }
            if (why.empty() && remaining == 0)
            {
                // Nothing (more) to show: the row goes, and the lines on both sides of it meet.
                if (button.Visibility() != Visibility::Collapsed)
                {
                    button.Visibility(Visibility::Collapsed);
                }
                continue;
            }
            const std::wstring words = why.empty() ? DiffExpandLabel(below, row == 0, remaining) : why;
            label.Text(winrt::hstring{ words });
            label.Opacity(why.empty() ? 1.0 : 0.6);
            button.IsEnabled(why.empty());
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(button, winrt::hstring{ words });
        }
    }

    winrt::fire_and_forget AgentTranscriptOverlay::_LoadDiffFileAsync(winrt::weak_ref<AgentTranscriptOverlay> weak,
                                                                       DispatcherQueue dispatcher,
                                                                       std::wstring path,
                                                                       uint64_t generation)
    {
        // Every parameter BY VALUE (the coroutine outlives its caller) and only a WEAK overlay off the UI thread - the
        // last reference must never drop on a pool thread (CLAUDE.md "A fire_and_forget coroutine can drop the LAST page
        // reference").
        try
        {
            co_await winrt::resume_background(); // a file of up to 32 MB: never on the UI thread
            std::shared_ptr<const std::vector<std::wstring>> lines;
            try
            {
                lines = ReadDiffFileLines(path);
            }
            catch (...)
            {
                // Rule #18. Recovery: null - the card says the file cannot be read.
                ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay read diff file");
            }
            const bool queued = dispatcher && dispatcher.TryEnqueue([weak, path, lines, generation]() {
                if (const auto self = weak.get())
                {
                    self->_OnDiffFileLoaded(path, lines, generation); // noexcept: contains its own failures
                }
            });
            if (!queued)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[transcript] diff expand: the window closed before the file was read path=" + path + L"\n");
            }
        }
        catch (...)
        {
            // Rule #18 - and the terminate-net every fire_and_forget needs (an escape IS winrt::terminate()).
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_LoadDiffFileAsync");
        }
    }

    void AgentTranscriptOverlay::_OnDiffFileLoaded(const std::wstring& path, std::shared_ptr<const std::vector<std::wstring>> lines, uint64_t generation) noexcept
    {
        try
        {
            if (generation != _generation || !_open)
            {
                return; // the overlay was retargeted, refreshed or closed since: the cards it was read for are gone
            }
            _diffFiles[path] = lines;
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[transcript] " + ::Agentmaster::ShortId(_source.sessionId) + L" diff expand read " +
                                                            (lines ? std::to_wstring(lines->size()) + L" lines" : std::wstring{ L"nothing (the file cannot be read)" }) +
                                                            L" path=" + path + L"\n");
            // Its lines get colors too (§3o): the whole file goes to the highlighter; the lines revealed meanwhile are drawn
            // plain and built again when the answer arrives (noexcept).
            _SubmitFileHighlight(path, lines);
            // The expansions that waited for this file, in click order; the others keep waiting for theirs.
            std::vector<std::tuple<std::wstring, std::weak_ptr<DiffCard>, size_t>> ready;
            for (auto it = _diffExpandWaiting.begin(); it != _diffExpandWaiting.end();)
            {
                if (std::get<0>(*it) == path)
                {
                    ready.push_back(std::move(*it));
                    it = _diffExpandWaiting.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            for (const auto& item : ready)
            {
                const auto card = std::get<1>(item).lock();
                if (!card)
                {
                    continue; // its view was released since
                }
                try
                {
                    _ApplyDiffExpansion(*card, std::get<2>(item), lines);
                }
                catch (...)
                {
                    // Rule #18. Recovery: that card stays as it was; the next waiting expansion still runs.
                    ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff expansion");
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the waiting cards keep their rows; another click reads again.
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay diff file loaded");
        }
    }

    bool AgentTranscriptOverlay::_IsUnder(const DependencyObject& element, const DependencyObject& ancestor) noexcept
    {
        if (!element || !ancestor)
        {
            return false;
        }
        try
        {
            DependencyObject current = element;
            // A focused Hyperlink is a TextElement, not a visual: VisualTreeHelper can't walk it, so start
            // from the text control that hosts it.
            if (const auto textElement = current.try_as<TextElement>())
            {
                current = textElement.ElementStart().VisualParent();
            }
            for (int guard = 0; current && guard < 1024; ++guard)
            {
                if (current == ancestor)
                {
                    return true;
                }
                current = VisualTreeHelper::GetParent(current);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentTranscriptOverlay::_IsUnder");
        }
        return false;
    }
}
