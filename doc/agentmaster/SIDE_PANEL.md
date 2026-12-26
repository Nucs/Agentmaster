# The SIDE PANEL — a window-chrome fleet pane beside the terminal

A non-terminal, non-tab panel docked LEFT (the default) or RIGHT of the tab content — part of
the window itself (every tab shares it), giving the fleet + the current session a permanent home
next to whatever terminal you are working in. It deliberately REUSES the Agent Manager page's and the
per-tab overlay's components, so it carries their business logic verbatim instead of a parallel copy.

## 1. Layout

Shown in the DEFAULT dock (LEFT); the header's `⋯` ▸ **Dock on the right** flips it to the mirror image (dock
RIGHT), which also flips the header's line of tools, so `⋯` is always at the window's edge (§2i), and the collapse
symbols (the menu's `«` here and the collapsed leather card's chevron `›` — the collapse always points toward the docked edge, the card's chevron away from it).

Every button of that line is a picture (§2w). The sketches here draw them as `▤` **Sum** (a curled page: the summary area,
§2d) · `✕` **Closed** (a pile of closed cards: which sessions are listed — open, open and closed, only closed —, §2r, §2w) ·
`⌕` **Search** (a magnifier: shows and hides the filter box and the row under it, §2w) · `⏷` the **funnel** (the filters,
§2l) · `+` the **launcher** (§2e) and, at the terminal's end, `‹ ›`, Back and Forward (TAB_TRAIL.md).

```
┌ tab row ────────────────────────────────────────────────────────────┐
├───────────────────────────────┬──┬──────────────────────────────────┤
│ [⋯][▤][✕][⌕][⏷][+]    [‹][›]  │ ▌│                                  │  ← header line 1: the tools from the window's edge in (mirrored with the dock), ‹ › by the
│                               │ ▌│                                  │    terminal; the ⋯ menu (§2i) shows or hides every other one (§2w)
│ [filter sessions…]            │ ▌│                                  │  ← header line 2: the filter box, full width; ⌕ hides it with the two lines under it (§2w)
│ ● 4 ● 1 ● 5 ● 2   3 of 12      │ ▌│                                  │  ← the STATS LINE: always in card mode — a circle per state + "N of M" / "N sessions" (§2s)
│ [📁 x ✕][● Running ✕] Clear   │ ▌│        terminal content          │  ← the chips line: ONLY while a filter is picked or text typed (§2l)
│ ┌───────────────────────────┐ │ ▌│          (TabContent)            │
│ │ session CARDS             │ │ ▌│                                  │  ← TOP area (own scroll)
│ └───────────────────────────┘ │ ▌│                                  │
│ ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━ │ ▌│                                  │  ← horizontal splitter
│ ┌───────────────────────────┐ │ ▌│                                  │
│ │ selected sess.            │ │ ▌│                                  │  ← BOTTOM area (own scroll)
│ │    SUMMARY                │ │ ▌│                                  │
│ └───────────────────────────┘ │ ▌│                                  │
└───────────────────────────────┴──┴──────────────────────────────────┘
                                  ↑ vertical splitter (the resizable separator)
```

With **Sum** OFF (§2d) the bottom area and the horizontal splitter are gone, the cards fill the
whole body, and hovering a card opens that session's RICH card — the one a tab header shows — beside
the panel:

```
┌ tab row ────────────────────────────────────────────────────────────┐
├───────────────────────────────┬──┬──────────────────────────────────┤
│ [⋯][▤][✕][⌕][⏷][+]    [‹][›]  │ ▌│                                  │  ← "Sum" OFF (▤ not lit)
│ [filter sessions…]            │ ▌│                                  │
│ ● 4 ● 1 ● 5 ● 2   12 sessions  │ ▌│                                  │  ← the stats line (§2s); the chips line under it when filtered
│ (the chips line, when filtered)│ ▌│                                  │
│ ┌───────────────────────────┐ │ ▌│ ┌──────────────────────────────┐ │  ← hover a card: the session's RICH card
│ │ card                      │ │ ▌│ │ ● title         folder/branch│ │    opens beside the panel (left of it
│ │ card  (hovered)           │ │ ▌│ │ state · ago · why            │ │    when the panel is docked RIGHT),
│ │ card                      │ │ ▌│ │ claude · model · effort      │ │    vertically centered on the hovered
│ │ …                         │ │ ▌│ │ tags                         │ │    card — the card a tab shows on hover
│ │ (the cards fill           │ │ ▌│ │ ── Summary (wheel-scrolls) ──│ │
│ │  the whole body)          │ │ ▌│ └──────────────────────────────┘ │
│ └───────────────────────────┘ │ ▌│                                  │
└───────────────────────────────┴──┴──────────────────────────────────┘
```

With the filter box's **AI** toggle ON (§2h) the box is the AI search's request line, and the card area shows the
model's answer and its list of sessions instead of the session cards; the summary area stays below:

```
┌ tab row ────────────────────────────────────────────────────────────┐
├───────────────────────────────┬──┬──────────────────────────────────┤
│ [⋯][▤][✕][⌕][⏷][+]    [‹][›]  │ ▌│                                  │
│ [describe a session, Enter[AI]]│ ▌│                                  │  ← the filter box is the REQUEST line (AI checked)
│ 3 sessions found              │ ▌│                                  │  ← the count line speaks for the AI view (the stats + chips row hides)
│ ╭───────────────────────────╮ │ ▌│                                  │
│ │● ❯ the tab drag crash  [⊘]│ │ ▌│                                  │  ← the strip: request, plan / answer,
│ │  Three sessions are a… [⎘]│ │ ▌│                                  │    "thinking low  ctx 18K / 200K", ⊘ = start over, ⎘ = copy (§2h)
│ ╰───────────────────────────╯ │ ▌│                                  │
│ ┌ result card ──────────────┐ │ ▌│                                  │  ← the side panel's own card + the model's
│ │ ▏You asked: "dragging a…" │ │ ▌│                                  │    "why" under it (closed sessions read "closed")
│ └───────────────────────────┘ │ ▌│                                  │
│ ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━ │ ▌│                                  │
│ selected session's SUMMARY    │ ▌│                                  │  ← "Sum" works as always: a result click peeks it here
└───────────────────────────────┴──┴──────────────────────────────────┘
```

- `TerminalPage.xaml`'s content row became a 3-column `ContentArea` grid; code
  (`_SidePanelApplyDock`) assigns TabContent / splitter / panel to the columns per the GLOBAL
  dock side (`AppSettings::sidePanelOnLeft`, LEFT by default), so either dock is a pure column
  rotation — LEFT = `[panel][splitter][TabContent *]`, RIGHT = its mirror. Both extra columns are
  0 until `_InitAgentSidePanel` runs, so a build without the panel renders the pre-feature layout.
- The whole panel forces the Agentmaster DARK theme (explicit fills, `RequestedTheme(Dark)`).
- The header's line of buttons is **⋯** (§2i), **Sum** (the summary-area toggle, §2d), **Closed** (which sessions the list
  holds, in three steps — open, open and closed, only closed —, the closed ones loaded as the list scrolls; and its hover
  panel: the view, the history's count and the text's extra scopes — §2r, §2w), **Search** (shows and hides the filter box and
  the row under it, §2w), the **funnel** (the filters, §2l), **+** (the launcher, §2e) and, by the terminal, **‹ ›** (Back and
  Forward, §2w). The `⋯` menu holds **Scroll to the selected tab** (`⌖`: the card of the tab on screen is always in view, §2a,
  §2x), **Card scope ▸** (LOCAL /
  GLOBAL, §2), **Card order ▸** (§2), then the strip that shows or hides each of those buttons and what ‹ › go to (§2w), then
  **Dock on the right / left** (`⇄`) and
  **Collapse the side panel**, which gives the panel's whole column back to the terminal. What is left is a
  small LEATHER CARD (12 × 40 DIPs, 80 DIPs below the terminal's top, Cognac & Cream or Charcoal & Silver) that FLOATS
  over the terminal's docked edge and hides itself: it shows while the pointer is within 25 DIPs of it — of its edge band at
  any height, or, once the window's panel went unopened for more than 5 days of use, within 15 DIPs of the card itself
  (§2t) — and a click on it brings the panel back (§2m, §2q). Last, below another separator, **Sessions…** (the Sessions browser, the tab row
  `▾` menu's item copied — §2i *Sessions…*) and
  **Settings** (the Agent Manager's cog): Agentmaster's settings card over the tab on screen (§2i *Settings over the tab*;
  the tab row `▾` menu's and the `+` launcher footer's "Agentmaster settings" open it the same way since 2026-11-26).
- The header is **two lines** (one 2-row grid): the buttons — the tools at the panel's OUTER end (the window's edge), in a line
  that mirrors with the dock, so `⋯` is always outermost (§2i) and `+` innermost with the funnel beside it (the user's
  swap of 2026-11-10, §2l *The header's swap and one icon size*), and ‹ › at the terminal's end (§2w) — over the filter box,
  which spans every column and which the Search button takes away (§2w). Sharing one line with the buttons, the box was
  squeezed toward its minimum on a narrow panel while the buttons kept their natural widths. The line needs 237 DIPs with
  every button on it, less for each one the user hides, and the panel is never narrower than it (`_SidePanelMinWidthPx`) nor
  than 192, what a card needs (`kSidePanelMinPx`).
- **The auto-hiding tab row never comes out above the open panel** (2026-11-28, NOT BUILT yet; the user's request: "When
  sidemenu is open but top bar is auto-collapsed, dont let top bar open if its above side menu"; TAB_STRIP.md *Never from
  above the open side panel*): with `autoHideTabRow` on, the window's top edge above the EXPANDED panel's column and its
  splitter brings nothing (no rest, no finger's tap), so the header line right under it stays the header's. Above the
  terminal the edge works as before, and a row that came out stays while the pointer moves along it over the panel. Every
  layout apply re-tells the window host the panel's width and dock (`_SidePanelApplyLayout` → `_ApplyTabRowAutoHide` →
  `_TabRowNoRevealEnds`); a collapsed panel, and one under the Sessions page, quiets nothing.
- **Under the filter box, the stats row** (§2s): a circle per state with sessions — the tab's dot in the state's color —
  with its count, the closed sessions' half-filled dot, then "N sessions" / "N of M"; always in card mode, while the filter box
  is shown (the Search button hides both, §2w). A click on a
  circle toggles its state, or Closed tabs, in the funnel's By State. The chips line (§2l) sits under it while a filter is on.
- **The buttons are drawings on one grid** (2026-12-25, §2w *The pictures*): 16 × 16 DIPs each, so a tool is 26 × 20 DIPs with
  its air and border and an arrow 22 × 20. (Until then Sum and Closed were words at 11 px, `⋯` a 12 px character, and `+` and
  the funnel 12 px glyphs of the icon font: §2l *The header's swap and one icon size*. The collapsed card draws its chevron as
  a Path too, §2q.)
- **The two separators are 3 px thick** (`kSidePanelSplitterPx`: the vertical one's ContentArea
  column and the horizontal one's body row; 2026-10-05 — they were 6 px, the size of the per-tab
  overlay's resize grips, and read as heavy borders). They stay solid gray, `#3E3E3E` at rest and
  `#606060` under the pointer or during a drag. Each bar is its own grab area, so the drag target is
  3 px too; a wider invisible hit area would have to overlap the terminal's edge or the cards and
  take their pointer input.
- **Their tooltips open only after 7 s of rest** (`kSidePanelSplitterTipDelay`, 2026-10-06; the
  panel's buttons wait 3 s, next bullet, and most other Agentmaster tips open after ~133 ms). A tip
  that opened while the user aimed at a bar got in the way of the drag. Any move restarts the 7 s,
  and a drag never shows the tip: the press silences it (`AgentSuppressTip` — an open tip closes, a
  pending one is cancelled) and the drag's end (`endWidthDrag` / `endSplitDrag`, on release or
  capture loss) gives the text back.
- **The buttons' tooltips open only after 3 s of rest** (`kSidePanelButtonTipDelay`, 2026-10-10, commit
  952c246fa — the user's request; in production 0.6.8.19 since 2026-10-12 and in the v0.7.9
  pre-release): every button of the header (Closed opens its hover panel instead, §2r), every item of the `⋯` menu (§2i — the buttons it
  replaced waited 3 s too), and the collapsed leather card (§2q). Each tip is a paragraph, and at
  ~133 ms it opened over the panel whenever the pointer reached a button on its way to a click. Any
  move restarts the 3 s. A new button in the panel, or a new `⋯` menu item, must pass the constant to its
  `AgentSetTip` / `AgentSetTitledTip`. Not changed on purpose: the cards (4 s), the
  separators (7 s), the summary area's own buttons (the per-tab summary panel's, shared with every
  tab) and the `+` launcher card (the Agent Manager's own launch bar, §2e). Check after the build:
  the pointer still on each of the three header buttons and on each menu item opens its tip after ~3 s,
  a move restarts the wait, and a click before then shows no tip.
- **The filter box's tooltip waits 3 s too** (2026-11-06, NOT BUILT yet — the user's request: "the tooltip on the filter
  sessions text box must appear after 3s, it appears almost instantly"). It was the one header control left at the
  ~133 ms default, as "a text box, not a button"; it spans the panel's whole width under the buttons, so the pointer
  crosses it on its way to the cards, and its paragraph popped up over them. Both of its texts pass
  `kSidePanelButtonTipDelay`: the filter's ("Filter the cards"), set when the box is built, and the AI search's request
  line's ("AI search", §2h), swapped in by `_SidePanelSetAiMode` (the element keeps the delay it was given, so the
  second call is a belt). Check after the build: the pointer at rest on the box opens its tip after ~3 s, with AI off and
  on; a move inside the box restarts the wait.

## 2. TOP — the session cards (the Triage-Board integration, vertical)

- **Data**: `SessionRegistry::SnapshotLiveForCards()` (both kinds — the live sessions without their
  prompt queues and transcript texts, which no card shows; the unsent draft stays, for the dots, and the
  queue's numbers, for its mark: §2l *By Queue*),
  narrowed by the **card scope**:
  **LOCAL by default — only the sessions whose tab is hosted in THIS window**
  (`TerminalPage::_HostedSessionIds()`, the live `_claudeTabs` set — the SAME predicate the
  Explorer Tree's LOCAL scope provider reads, so the two surfaces can never disagree about what
  "here" means); the header's `⋯` ▸ **Card scope** ▸ LOCAL / GLOBAL (`_SidePanelSetScope`, §2i) widens THIS
  window's list to every window's sessions. It is a SEPARATE state from the Manager's tree/board
  scope (they answer different questions — the fleet lens vs. what sits beside your terminal) and
  is persisted **per window only** (§4). The list is **edited in place, never rebuilt** (§2c), and only
  the cards near the viewport exist (§2f, **virtualized**); it is updated off
  the page's already-batched registry drain, min-gap throttled (500ms), fully deferred while
  collapsed (the Manager-lens rebuild-tax discipline) — plus, while LOCAL, a per-tick **hosted-set
  diff** (`_SidePanelPeriodicTickImpl`): a tab docked into / torn out of the window changes
  `_claudeTabs` with NO registry notify (the moved session stays live + unchanged), so the drain
  trigger alone would leave a LOCAL list stale. After ~30 s with no update, the periodic tick runs
  the same in-place update for the "ago" texts: only the timing texts whose value moved are written
  — never a rebuild for a clock tick. The count words name the scope (`N of M sessions in this
  window` / `… across all windows`), so a short list reads as "this window", not "the fleet shrank" — since §2l
  (2026-11-08, NOT BUILT yet) as the filter box's UI Automation ItemStatus and the chips row's "N of M" tooltip, no longer
  as a line on the screen (the user's "replaced by a row only shown when filter is on"). The funnel's filters (§2l) narrow
  the list after the scope and the typed text.
- **Search** (the header's second line, full width — slim: FontSize 11 over a ~22px floor, the
  TextBox template's stock 32px lifted for this box alone by overriding `TextControlThemeMinHeight`
  in its own `Resources`, since a `MinHeight` on the control can't lower a template part's floor):
  the Sessions browser's grammar reused — `ParseSessionQuery` +
  `MatchesQueryText`/`MatchesPathQuery` over title / effective dir / branch / id;
  whitespace-split AND terms, "quoted phrase" exact, a bare whole GUID matches the session +
  its forks by IDENTITY. The **AI** toggle inside the box, at its right end (§2h; its tip waits the buttons' 3 s), turns
  it into the AI search's request line, and the card area then shows the model's list instead of these cards. The box's
  own tip waits 3 s as well (§1, 2026-11-06).
- **Pinned cards come first** (§2j, 2026-11-06, NOT BUILT yet): a card pinned with its menu's **Pin to Top** sits above
  every unpinned one, the newest pin on top; the order below applies to the rest (and to pins of one stamp).
- **Order** (`⋯` ▸ **Card order**, §2i): the SHARED `AppSettings::boardSort`, set by name through
  `AgentManagerContent::SetBoardSort` (the board's own `_CycleBoardSort` tail: persist through the settings sink,
  broadcast, re-sort the board) and applied with the board's own `MakeSortKey`/`SortKeyLess` — one sort
  spec, two surfaces, zero drift. The orders, in the board button's cycle sequence, are MOST ACTIVE · **MOST RECENT** ·
  NEWEST · OLDEST · A–Z; **MOST RECENT is the default** (`boardSort`'s, shared with the board; a profile that saved its
  settings keeps the order it stored). **MOST RECENT** orders by the newest **turn boundary** only — `SessionInfo::turnStartUnixMs`
  (the user's last prompt SENT: a prompt-carrying `UserPromptSubmit`, the scanner's pull-echo of a
  real prompt line, or the observer's transcript-tail read) and `turnEndUnixMs` (the assistant's
  last turn END: a real `Stop`, a terminal `stop_reason` line, or the `[Request interrupted…]`
  marker), every writer a monotonic max and both persisted — so mid-turn tool calls, subagent /
  teammate side-file writes, and the SessionStart / triage stamps that make MOST ACTIVE jumpy never
  move it, and there is no Running pin (a running session ranks by when its turn was sent). A
  session with no turn evidence yet falls back to the hook decay anchor so it isn't stranded at
  the bottom. The pure extractor is `TurnBoundariesFromTranscriptChunk` (unit-tested).
- **Needs approval counts as activity in MOST RECENT** (2026-11-21, the user's *"status 'needs
  approval' is considered a refresh of the latest activity/active in the session. That also includes
  AFTER answering the questions and status shifts aways from 'needs approval'"*). A third instant
  joins the two boundaries: `SessionInfo::needsApprovalEdgeUnixMs`, the newest moment the session
  ENTERED Needs approval (claude stopped to ask for a tool permission or a question's answer) or
  LEFT it (answered: claude works on, or the turn ends there). `MostRecentSortKeyMs` takes the newest
  of the three, so a card moves to the top when its session asks, and again when it is answered —
  before, a session whose turn began an hour ago and asked a minute ago sat an hour deep, and the
  card the user had just answered dropped back there.
  - **Stamped in one place:** `SessionRegistry::OnHookEvent`, after the ordered transition — where
    every state change of the one state machine lands: the permission hook, and the scanner's
    recon-block, recon-resume, recon-stop and their presence twins (HOOKS.md *The pull reconcilers*).
    The instant is the event's fire time (a synth's own detection time); a monotonic max, persisted
    (`needsApprovalEdgeUnixMs` in `sessions.db` / `sessions.json`, omitted while 0).
  - **Never stamped** (`IsNeedsApprovalEdge`, `HookEvents.h`): a restore (an `Upsert` of a persisted
    Needs approval is no new question), a triage move (an `Update`: the order already ignores the
    triage stamps), a dormant tab (a window-restored or parked tab: the scanner still releases a stale
    Needs approval there off the old transcript, which must not lift every such card at every start),
    an archived record, a `SessionEnd` (the claude exited while asking), a cut-off verdict (judged
    after the fact). A duplicate ask (a belt and the hook seeing one question) crosses nothing.
  - **Every MOST RECENT surface follows**, since they share the one key: the Triage Board, the tree,
    this panel, the Telegram topic list and its directory's Recent activity (MESSAGING.md §21.8), the
    AI search's `age` (SESSIONS.md §9.16). The ⋯ ▸ Card order tip and the board's and tree's sort
    tips name the approvals. Tests: `TestNeedsApprovalEdge` (the rule, its dormant test against
    `ScanSessionIsDormant` for all eight flag combinations, the registry end to end), the key's checks
    in `TestMessaging`, the round trip in `TestPersistence`.
- **A new session or fork starts at the TOP** (MOST ACTIVE and MOST RECENT). Both orders read the
  decay anchor `SessionInfo::lastActivityUnixMs` while a session has no transcript activity and no
  turn stamps — and a brand-new card has neither. So the launch seam (`_LaunchClaudeSession` /
  `_LaunchCodexSession`) stamps a NEW session's anchor with its **creation instant**: a fresh spawn
  ("Open New Session Here", the launch bar, a /handover successor) and every fork (the tab menu, a
  card menu, the Sessions page, an adopt-fork), Claude and Codex. The card then sits at the top — in
  MOST ACTIVE right under the Running cards that order pins above everything, in MOST RECENT at the
  very top — until another session's activity overtakes it. Before the stamp the anchor was 0 and the
  new card sat at the **bottom**: a fresh spawn until its first `SessionStart` hook, a fork until its
  own first hook, usually its first prompt (its startup `SessionStart` arrives under the SOURCE id and
  the fork-echo guard drops it whole), a managed Codex for good (no hooks; `_ReconcileManagedCodex` writes no time) — and since
  creating a tab selects it, the `⌖` reveal (§2a) scrolled the card list all the way down to it. A
  restore/resume is NOT stamped: it keeps its persisted anchor, and its transcript orders it.
- **A card**: title on a band painted the session's `ResolveSessionColorHex` color
  (WCAG-contrast text), the session's **bookmark-tag ribbons in the band's top-right corner**
  (§2b), a **pushpin** at the band's right end while the card is pinned to the top (§2j), the **tab strip's status icon** (§2g — the state dot with the tab's unsent-draft 3 dots,
  red flash ring and cache-warm spark crown) + `StateLabel` in the shared `AgentStatusColors` palette, a
  teal `codex` pill, the timing line, and a dim
  `leaf / branch` line with the Prompt Queue's mark at its right end while prompts wait or the last one failed
  (§2l *By Queue*, 2026-12-25, NOT BUILT yet).
- **The timing line** (2026-10-05) reads `created 4d1h, active 2m4s ago` — the same text as the
  Triage Board's cards and the Explorer tree's rows, from one pure formatter
  (`AgentMaster/SessionTimingText.h`, `FormatSessionTimingLine`, harness-tested):
  - **created** — how long ago the session was created, in years / days / hours (`y`, `d`, `h`),
    never minutes or seconds. Under an hour it is a word: `created recently`; under 5 minutes
    `created now`.
  - **active … ago** — how long ago it last did something, in `y` / `d` / `h` / `m` (minutes) /
    `s` (seconds only under an hour). Left out when it is 0: no recorded activity, or activity
    this very second.
  - There is no month unit, so `m` is always minutes. It replaced `-7h5m/7h6m/2m4s` (created ago /
    active span / last activity ago, with `m` meaning months before a `d`/`h` and minutes after
    one), which the user found unreadable.
  - It sits in the STAR column of the card's state line (`[ state row Auto ][ timing * ]`,
    `AgentSidePanelCardView::stateLine`), so on a narrow panel it ends in `…`. In the row's
    horizontal StackPanel it was offered unlimited width and was cut off mid-letter at the card's
    edge — and the new text is about twice as long as the old one.
- **Interactions** (Linked Lenses): click = select (drives `AgentManagerContent::SelectSession`,
  so the board/tree/Prompt Queue follow); double-click = `_ActivateClaudeSession` (jump to the
  tab, cross-window); right-click = **the** session context menu —
  `AgentManagerContent::BuildSessionMenuFor` (a public wrapper over `_MakeLazySessionMenu`), the
  exact lazily-filled flyout the board card shows, **anchored on the card** (its optional `anchor`
  argument, held weakly) so the menu's **Tags** item opens the tag panel right under the card,
  as on the board (without an anchor it opened at the window's top-left). Right under its **Jump to Tab**, the card's
  own two items (§2j, 2026-11-06, NOT BUILT yet): **Pin to Top**, and **Unpin** on a pinned card — the board card and
  the tree row do not have them. Its **Open New Session Here…** and **Fork session…** open their dialogs, and the new tab goes
  right after the card's tab, in the window that hosts that tab (§2k). Its **Rename** opens a small floating
  rename card under the card (§2o, 2026-11-18, NOT BUILT yet) — it opened the Explorer tree's editor on the hidden Agent
  Manager page before, so nothing showed. Below it, **Rename Automatically** has the AI write the title (§2v). The menu ends with
  **Deactivate ▸** over **Close ▸**, the WT tab menu's two submenus with its items in its order
  (2026-10-23, NOT BUILT yet; CLAUDE.md *C1 UI*, `AgentManagerContent::_MakeSessionScopeSubmenu`):
  Deactivate Tab / Close Tab · Tabs to the Left · Tabs to the Right · Other Tabs · Of Same Folder ·
  Other of Same Folder · All Tabs, and ★ Favorite & Close All Tabs under Close; a click on either line ITSELF runs its
  first item, Deactivate Tab / Close Tab (Close's since 2026-12-24, NOT BUILT yet; AGENT_MANAGER.md *Closing
  sessions*). Each runs on the
  card's session's own tab in the window that hosts it (`TerminalPage::_RunSessionMenuScope`), so on
  a GLOBAL list the card of another window's session acts in that window, and a Close there brings
  it to the front to ask. The strip items gray like the tab menu's when the tab is in this window;
  for another window's tab they stay enabled. Deactivate ▸ ends with its two state items (the tab menu
  has them too, CLAUDE.md *Deactivate ▸*), **Deactivate All Idle Tabs** (2026-10-24) and **Deactivate
  All Waiting-for-you** (2026-11-04, NOT BUILT yet), the items that do NOT follow the card's session:
  each runs in the window this panel is in — every tab of it whose session is Idle (the gray dot) /
  Waiting-for-you (the goldenrod dot, which a parked tab keeps) parks, every other one keeps running —
  and when other windows hold such tabs too it first asks there, "Deactivate idle tabs" / "Deactivate
  Waiting-for-you tabs": This window (N) · All windows (M) · Cancel
  (`TerminalPage::_DeactivateStateTabsAsking`); each grayed while no window holds one to park
  (`AgentManagerContent::SetStateTabsProvider`). Selection flows BOTH
  ways: the tab-switch funnel (`_SyncManagerSelectionToTab`) and the lens-changed push both
  select the card here, with same-id early-outs breaking the echo.
- **The tab strip follows a click only on the Agent Manager page.** While the Manager page is on screen, a
  card click also scrolls the tab strip to that session's tab — like a board card click, and even
  on a RE-click of the already-selected card (`_RevealClickedSessionTab`; the same-id early-outs
  above would otherwise swallow it). On any other tab a click is a PEEK (§3) and never moves the
  strip. A double-click's jump selects the tab, and the selection funnel scrolls it into view
  (`_RevealTabInStrip`, virtualization-aware — the strip derealizes far tabs and a bare
  `StartBringIntoView` can't reach them), including the tab you are already on, whose strip you
  may have scrolled away.

### 2a. The `⌖` toggle — the card of the tab on screen is always in view

The `⋯` menu's **Scroll to the selected tab** item (`⌖`, a check item — checked while it is on; §2i) switches everything §2x
describes: **selecting a tab takes the card list to that tab's card**, the card lights up, and while you stay in the tab it
sticks to the edge of the list when it leaves the view. It is a GLOBAL preference, `AppSettings::sidePanelTabCardInView`, **ON by
default**. §2x says what you see; this section says when the list moves, and when it does not. (2026-12-26, NOT BUILT yet: until
then the item was a plain scroll that stopped at the nearest edge.)

- **What moves it.** A tab selection — the one funnel (`_OnTabSelectionChanged` → `_ApplyAgentTabSelection` →
  `_SyncManagerSelectionToTab`, so a tab click, Ctrl+Tab, `switchToTab`, ‹ ›, a notification, a launch and a close successor all
  count) calls `_SidePanelRevealTabCard(id)`, even when the panel already had that card selected (you peeked it, scrolled away,
  then picked its tab). And a click on the stuck card (§2x).
- **What never moves it.** A list update (updates follow every fleet change and would fight your own scrolling), a card click (the
  card is already where you clicked it), a double-click on a card (it changes the tab, but the card is under your pointer), the
  end of a peek (§3: a click into the terminal leaves a list you scrolled by hand where it is), a Manager-side selection (the
  lens push), and the Agent Manager page itself (no tab is selected there).
- **An owed scroll.** `_SidePanelRevealTabCard` records the id (`_sidePanelRevealPendingId`) and queues ONE coalesced Low-priority
  tick (`_SidePanelQueueReveal` → `_SidePanelRevealPendingNow` → `_SidePanelRevealTabCardNow`), so rapid Ctrl+Tab cycling folds
  into one scroll to the LAST tab, and the tick measures the list after whatever list update / content swap ran first. The debt is
  paid by the first tick that finds the session **listed**, and survives until then: a just-launched session's card lands on the
  NEXT update (`_SidePanelRebuildCards` re-queues), a collapsed panel and a list the AI view covers pay it when they are back. A
  card that the typed text or a filter hides owes no scroll: it stands on top of the list (§2x).
- **Cancelling it.** A card click (the user's own pick outranks a pending scroll — cleared in `_SidePanelSelectSession` when
  `driveManagerLens`), selecting a tab with no card (pwsh / cmd / external), the Agent Manager page, the step to a list of closed
  sessions only (§2w), and turning the toggle off (here, or by another window's broadcast) all drop the debt, so a stale scroll
  can never yank the list to a tab you have already left.
- **Persistence + reach.** The click is a freshest-disk RMW of that ONE field (the dock flip's recipe) plus a LIVE
  `BroadcastSettingsChanged` of the struct just read from disk — never this window's copy, which can be stale on other out-of-cog
  fields — so every open window adopts it at once (`_ApplyBroadcastSettings` → `_SidePanelApplySettings` →
  `_SidePanelTabCardApplySetting`: off drops an owed scroll, the light and the stuck card; each window's `⋯` menu reads the new
  check at its next open). Turning it ON goes to the focused tab's card at once when that card is the selected one; during a live
  peek of another card the list stays, and the tab's card shows at the edge if it is out of view.
- **⚠ The setting is a new one, not the old scroll's** (`sidePanelScrollToSelectedTab`): an OFF stored for that one says nothing
  about this one, and the profile that asked for §2x held such an OFF. So the old key is not read, the new one starts ON, and the
  old one stays in the file for an older build (PERSISTENCE.md §17).
- **A PIN's scroll** (§2j) is another debt, paid by the same tick: the older, smallest scroll, whatever this toggle says.

### 2b. Bookmark tags — ribbons in the title bar's top-right corner

A tagged session's card shows its **bookmark tags as ribbons in the title band's top-right corner**,
hung from the band's top edge. The band becomes `[ title * ][ tag strip Auto ]`: the strip takes the
width its ribbons need and the title takes the rest, trimming with its ellipsis, so a long title can
never push the tags off the card. An untagged card's band is exactly the old title-only band.

```
┌──────────────────────────────────────────┐
│ Fix the flaky login…               ▮▮▮▮+2│  ← title band (folder color); ribbons hang from its top edge (6 tags: 4 + "+2")
│ ● Waiting  created 4d1h, active 2m4s ago │  ← state line: the timing text trims with "…" when the panel is narrow
│ Agentmaster / main                       │
└──────────────────────────────────────────┘
```

- **Top-right on the bar, not below it** (the ask). The Triage-Board card hangs its ribbons out of
  the band's BOTTOM edge (the tab badges' "bookmark out of the book" look); here they stay ON the
  bar, where the eye already reads the card's name and folder color, and the compact card body
  (a state row and a dir line, 10px text) keeps its spacing.
- **The same ribbon as everywhere**: the 6.5×9.3 swallowtail `Polygon` with a thin black
  outline (`SidePanelMakeTagRibbon`), in the order the tags were added, colored through the ONE
  `ResolveTagDisplayColor` (a user-picked `tag-colors.json` color, else the stable name hash) —
  a tag can never wear a different color here than on its tab or board card.
- **A capped footprint**: at most `kSidePanelCardTagSlots` (5) slots. With more tags the last
  slot becomes a `+N` in the title's own ink (dark on a light band, light on a dark one), whose
  tip names the hidden tags. Tighter than the board card's 8 because this list can be dragged
  down to 10% of the window — the Sessions browser Tags column's fixed-footprint idiom.
- **Hover** a ribbon = the SAME rich per-tag panel the tab badges, the board card and the
  Sessions Tags column open (`_OnTagBadgeHoverBegin/End`): every session carrying the tag (live
  first, then closed), and a click on a live row jumps to its tab, cross-window.
- **The card's tooltip names every tag** (a `tags: a · b · c` line) — the ribbons are colors only.
  With **Sum** OFF the card's tooltip is the rich session card (§2d), which shows every tag as a
  colored chip.
- **⚠ The strip is a tooltip-free zone for the card.** The card's one `AgentSetTip` tooltip covers
  its whole `Border`, pointer events bubble, and this panel has no LocalTooltip area — so without
  help a ribbon would also arm the card tip, which then floats at the pointer ON TOP of the hover
  panel. A ribbon's entry therefore cancels a pending card tip / closes an open one
  (`AgentCloseTipsIn`) and marks the event handled; the strip swallows the moves bubbling up from
  its children (each would re-arm the card tip); the `+N` hooks its own tip BEFORE marking its
  entry handled, so its tip opens while the card's cannot. Leaving the strip re-arms the card tip
  normally.
- **With Sum OFF** (§2d) the card's tooltip is a `ToolTip` that `ToolTipService` owns, and nothing
  may close it by writing `IsOpen`. So a ribbon's or the `+N`'s entry DETACHES it
  (`_SidePanelSuspendCardToolTip`; the framework then closes an open card and cancels a pending
  open itself), and the rich card never floats beside the panel while the tag hover panel is up.
  The next entry into the card's body attaches it again: the card push re-hosts whenever nothing is
  attached. The `+N` has no floating tip in this mode (the rich card lists every tag), and a mode
  switch rebuilds the strip so the `+N` always matches the mode.
- **Data + freshness**: the list keeps each listed row's tags in a per-row cache
  (`_sidePanelTagsById`; every row, realized or not, since every row keeps its model — §2f).
  `GetSessionTags` (SessionStore's (size,mtime)-validated record cache: one
  file stat) runs only for a row new to the list, and for every listed row once the
  **tag-change epoch** moved: `SessionTagsEpoch()`, a process-wide counter that SessionStore moves
  after every write that CHANGED a session's tag list or a tag's color. `LoadAllTagColors()` runs
  once per epoch, and only when a listed row is tagged. So an update with no tag change reads no
  tag file at all; it used to stat one record per rendered card, ~466 per update in the release's
  biggest window. The epoch is loaded BEFORE any tag read: a write that lands during the reads
  leaves the older epoch cached, and the next update reads again — a cache refreshed once too often,
  never kept stale. Tags live in the SessionStore, not the registry, so no drain reports a tag edit:
  the Tags panel's two mutation paths (`_ToggleSessionTag`, `_CommitTagEditorAdd`) call
  `_SidePanelNoteTagsChanged()` (update NOW past the min-gap; collapsed → just dirty) beside the
  board's `_RefreshManagerBoardTags`. (Since 2026-10-10, not built yet, the two paths reach both
  through `_QueueTagSurfacesRefresh`: ~40 ms after the last edit, so the Tags panel's own list is
  rebuilt first — UI_THREAD.md §11.) An edit made in **another window** or on the Sessions page
  moves the same epoch (every window runs in one process), and the periodic tick (~2.5 s) compares
  it, so every side panel follows within one tick. Before, another window's panel caught up only on
  its next unrelated rebuild. Not seen: a tag write by another PROCESS on the same profile (the
  profile mutex already warns about two instances on one profile, and the CLI only reads). Deleting
  a 0-carrier tag needs no refresh: no card can show a tag nothing carries.

### 2c. The card list is edited in place, never rebuilt

Each update brings the list up to date with the fewest XAML edits. The old update cleared the list and
built every card again: ~466 cards and ~940 composition nodes in the release's biggest window, up to
twice a second while sessions changed, and once more every 30 s to move the "ago" texts.

- **A model per row.** `SidePanelCardModelFor` computes everything a card shows from its live
  session — the title, the band color and ink, the state, the codex pill, the status icon's
  indicators (§2g: the draft dots with their color and whether they pulse, the flash ring, the
  spark crown with its color), the timing text, the dir line, the tags with their RESOLVED colors,
  the tooltip — into a plain `AgentSidePanelCardModel` (`TerminalPage.h`). Since §2f only the rows near
  the viewport have cards, but EVERY listed row keeps its model (`_sidePanelRowIds` /
  `_sidePanelRowModels`), so a row that a scroll realizes shows its current model at once. A card keeps
  the model it shows (`AgentSidePanelCardView::model`).
- **Only the differences are written.** `_SidePanelApplyCardModel` compares the new model with the one
  the card shows, value by value, and writes only what changed. An optional part (the codex pill, the
  timing text, the band's tag strip) is added or removed only when its presence
  changes; the status icon's indicators (§2g) are never added or removed, only shown or hidden. In the steady state (one session changed its state) the update writes one dot, one label
  and one border; a session that changed nothing costs its card nothing.
- **A card is built once per session.** `_SidePanelCreateCardView` builds the skeleton (band, title,
  state row, dir line) and wires the handlers once; the first model is applied with `fresh` (every
  value written). A card is never re-keyed: a session that leaves the list loses its card, and a session
  that comes back gets a new one.
- **The order changes with the fewest removes, inserts and moves.** `PlanKeyedListOps`
  (`AgentMaster/KeyedListDiff.h`, pure, header-only) diffs the shown order against the new one:
  removes first (highest index first), then the cards on the longest increasing subsequence of target
  positions stay where they are, and every other card is moved or inserted right before its target
  successor. That is the minimum (cards kept − LIS length). A card that jumps to the top, or sinks to
  the bottom, is ONE move. The plan's indexes are those of XAML's `UIElementCollection`: `Move` is a
  reorder of the panel's item array, with no `Unloaded`/`Loaded`, so a moved card keeps its elements,
  its pulsing dots and its hover state.
- **The mirror.** `_sidePanelCardOrder` (the shown order, as session ids) and `_sidePanelCardViews`
  (id → card) must match the panel's children exactly; every edit is made on both in step. Since §2f
  they hold the REALIZED rows only, and the panel's children are [top spacer][the realized cards]
  [bottom spacer], so every planned index is the mirror's + 1 and the spacers never move. Before an
  update edits anything, the panel size, the mirror and the map are compared; after it, the mirror
  must equal the new order and the panel must hold that many children. A mismatch, or a throw midway
  (a XAML edit refused, a torn-down tree), resets the list to empty (`_SidePanelResetCards`, logged
  `[sidepanel] … out of step` / `[exc] _SidePanelRebuildCards`) and marks it dirty; the next tick fills
  it from empty (front-to-back appends).
- **Lean inputs, read once per update:** `SnapshotLiveForCards` (no queues, no transcript texts), ONE
  `LoadDirColorIndex()` snapshot for every card's band color (`ResolveSessionColorHex`'s 3-argument
  overload — the same precedence as the 2-argument one, through one shared template), the tags from
  the per-card cache (§2b), the dots' color, and Windows' animation switch.
- **Hover reads the card's model**, not a registry copy: the hover ring takes the state
  color of the state the card shows, and the card remembers that it is hovered
  (`AgentSidePanelCardView::hovered`), so a state change repaints the ring in the new color. The selection
  ring is one soft white on every state (§2u), so a state change leaves it as it is.
- **The timing texts** ride the same update: the periodic tick runs it after ~30 s without one, and
  only the texts whose value moved are written.
- **Tested** (no build needed): `TestKeyedListDiff` (`tests/tests_sidepanel.cpp`) replays every plan
  and checks it against the target and against the minimum (an O(n²) LIS): the named shapes, all 120
  orders of five cards, 3000 random lists, and 466-card rotations (one move each). The lean snapshot,
  the tag epoch and the color index have their own checks (`TestRegistryLeanReads`,
  `TestSessionTags`, the color-index block of `TestTabColorModes`). The card code itself
  (`TerminalPage.AgentSidePanel.cpp`, commit `d99d18d6b`) is built and runs in the local release
  install 0.6.8.16 (2026-10-04; its `TerminalApp.dll` was linked after that commit). The live checks
  below are not done yet.
- **Check after the build:** a session that changes state repaints only its card (no flicker of the
  list); launch, close, filter and sort changes put the cards in the right order; a hovered card keeps
  its ring while another card moves; a card's draft dots keep pulsing when it moves; a tag added in
  another window shows on this window's card within ~2.5 s; no `[sidepanel] … out of step` line in
  hooks.log.

### 2d. The "Sum" toggle — no summary area, a rich card beside the panel instead

The header's **Sum** button (a real `ToggleButton` beside `⋯`, wearing the curled page 📃 since §2w — the word "Sum" is its
name still; checked = the summary area is shown, the default) hides the bottom summary area. The session cards then fill the whole
body, and **hovering a card opens that session's RICH card beside the panel** — the very card a tab
header shows when you hover it: same content, same lifecycle, same wheel scrolling. It opens to the
RIGHT of a left-docked panel and to the LEFT of a right-docked one.

> **⚠ As it runs (2026-10-24): NO rich card opens over a card, and that is now the intended behavior.** The e2e suite
> never saw one, on 0.8.0 or on the test build 0.8.1.1 (the same hover on the session's TAB opens the tab's rich card at
> once), and filed it as SP-K2; the user ruled it a FEATURE on 2026-10-24 ("Mark this as a feature and not a
> problem"). The design below is kept as the record of what was built: the hover host is still attached to every card
> and the log line still names the rich tooltip. Why it never opens was not looked into. Removing the unused host (and
> rewording the line) is the owner's call. [`flows/02-side-panel.md`](flows/02-side-panel.md) SP-04 and *Reclassified*.
>
> **2026-11-19 — in the user's own use it DOES open:** "when we hover (while Sum is off) then to the right of the
> sidemenu shows the tooltip". The same report asked for its wheel: the card "allows mouse hovering it but it does not
> allow scrolling" (and the tab's card the same). Windows keeps an open tooltip up while the pointer rests on it, but the
> card was click-through, so a notch over it went to the terminal beneath. Since then (NOT BUILT yet) the card's ToolTip
> is hit-testable and reads the wheel itself (HANDOVER_tab-tooltip.md §4b-bis, the "wheel hook" bullet below). The e2e
> desktop's no-card result (SP-K2) stands as measured there; nothing here changes whether the card opens.

- **The click** (`_SidePanelToggleSummary`): flips `_sidePanelSummaryHidden`, logs
  `[nav] sidepanel summary -> hidden (cards show the rich session tooltip)` / `-> shown`, re-pins the
  button (`_SidePanelUpdateSumButton` — the member is the truth, not the button's own flip), applies
  the layout, rebinds the summary, switches every card's tooltip mode, and persists like collapse
  (§4: this window's record + the last-change default for new windows).
- **The layout** (`_SidePanelApplyLayout`): hidden → the body rows are `*` / 0 / 0 and the horizontal
  splitter and the summary host are collapsed; shown → the split fraction as before.
- **The summary overlay works only while it can be seen**: `_SidePanelBindSummary` releases it while
  the area is hidden (its registry observer detaches, no more transcript analyses), and showing the
  area again rebinds the current selection (a peek included). With the area shown it still SLEEPS
  while the panel is collapsed, under the Sessions page or in a minimized window (§3, *It sleeps
  while nobody can see it*).

**One host, extracted from Tab — not a copy.** The tooltip LIFECYCLE that lived inside `Tab` is now
`AgentSessionToolTipHost` (`AgentSessionToolTip.{h,cpp}`), moved verbatim. `Tab` keeps one host for
its header (its old public methods forward to it), and each side-panel card keeps one for its
`Border` (`AgentSidePanelCardView::tipHost`). So both owners run the same code and keep the same
crash rules (HANDOVER_tab-tooltip.md §9–§10):

- **framework-managed**: `ToolTipService` opens and closes it; nothing writes `IsOpen`;
- **one reused `ToolTip`**, its `Content` swapped only while closed, with the one-shot open swap for
  the summary body that lands while you read;
- **the owner guard**: nothing is created or changed for an owner that is not loaded;
- **detach on `Unloaded`, re-attach on `Loaded`**, so a tooltip is always attached before a pointer
  can arrive (an attach during a hover does not open for that hover);
- **the hover hook**: `PointerEntered` re-anchors a CLOSED tooltip, then runs the page's build;
- **the wheel hook**: `PointerWheelChanged` read on the OWNER (`handledEventsToo`), acted on only
  while the card is open; the notch is marked handled only when the card's body has something to
  scroll (even at an end stop); logged `[tooltip-wheel] card: cb= tip= open=`. And on the open rich card
  ITSELF: its ToolTip is hit-testable (Windows keeps it open while the pointer rests on it), so a notch
  over the card scrolls its body too (`AgentSessionToolTipHost::_WireCardInput`); logged
  `[tooltip-wheel] card-tip: cb= open=`, then `<sid8> src=card-tip …`.

**One content push, shared.** `_PushSessionToolTipCard` (TerminalPage.AgentObserver.cpp) is the old
body of `_UpdateTabAgentToolTip`, now called by both surfaces: the strings, the change signature,
the 80%-of-window height budget, the tags, the cached Summary body, the scroll-piece adoption, and
the summary kick (mtime-gated, at most every 4 s, one load per session). `_UpdateTabAgentToolTip` and
`_UpdateSidePanelCardToolTip` are thin surfaces over it. The summary loader
`_EnsureTabTooltipSummary` is now per SESSION, not per tab: on arrival it re-hosts every surface that
waits for that session (`_tabTooltipSummaryWaiters[session][surface]`, each in its own catch) with
the open-swap grant and never kicks another analysis (the 2026-08-29 loop rule). The body's Messages are
the WHOLE conversation, numbered 1..N like the summary panel's (every part before each `/compact` and the
earlier sessions it continues, under labeled rules; HANDOVER_tab-tooltip.md §7) — until 2026-11-20 only the
part after the last `/compact`, so a card compacted since its last prompt listed none. Since 2026-11-28 (NOT
BUILT yet) the card draws them NEWEST FIRST like every summary (`N. … 1.`, each keeping its number; the wheel
reaches the older ones: TAB_OVERLAY.md §13e *Newest first*). The wheel's offset
math, scrollbar sync and fade are the shared `_ScrollSessionToolTipBody`.

**Surface keys.** The signature and the scroll state are kept per SURFACE: a tab's under its session
id, a card's under `"\x1F" "sidepanel:" <id>` (`SidePanelToolTipKey`). So the tab and the card of one
session never share a scroll position or a signature, while they DO share the one Summary cache.

**What differs on purpose:**

1. **Placement** (`_SidePanelCardToolTipPlacement`, the host's placement provider): a
   `PlacementRect` in the card's own coordinates that spans the whole panel plus its splitter
   horizontally and the card vertically, with `PlacementMode::Right` (left dock) or `Left` (right
   dock). WinUI adds its 20 px default mouse offset around the rect, docks the card outside it,
   centers it vertically on the hovered card, and slides it back inside the window when needed. The
   provider runs on every closed re-anchor, so a width drag or a dock flip applies at the next hover.
   A tab keeps the old default: `Bottom` under the tab's own bounds.
2. **The width budget** (`_SidePanelCardToolTipRoomWidth`): the content area minus the panel, the
   splitter, the 20 px gap and an 8 px margin — the room for the whole popup — and carried in the
   signature on a 50 px grain. The card's ToolTip is at most **384 px** wide: WinUI 2.8's `ToolTip` style
   caps every tooltip at 320 (`ToolTipMaxWidth`, padding 9,6,9,8), and since 2026-11-19 the host sets its
   ToolTip's `MaxWidth` locally to 384, 20% wider (the owner's "make the tooltip width 20% wider"; a tab's
   card the same). So `_PushSessionToolTipCard` gives the card the room minus the ToolTip's 20 px of chrome,
   capped at the ToolTip's 364 px content width and never under 320 (HANDOVER_tab-tooltip.md §6 *Sizing*).
   The note glyph's card (a Popup, no ToolTip cap) takes the room clamped to [320, 660].
3. **The wheel** stays with the card list's own `ScrollViewer` while the rich card is closed or its
   body fits, and it never sets `_tooltipWheelClaimed` (that flag de-dupes the tab ROW's belt
   handler only); its per-notch line reads `[tooltip-wheel] <sid8> src=card …` — `src=card-tip …` for a
   notch over the open rich card itself.
4. **The card's floating tips are silenced** in this mode: `AgentSuppressTip` (new in
   `AgentTipHelpers.h`) on the card and its timing text, and the `+N` gets none. The shared tip host
   would otherwise REPLACE the card's `ToolTip` on open (it attaches its own tip to the hovered
   element) and DETACH it on close. `AgentSuppressTip` keeps the element's "already wired" marker, so
   turning **Sum** back on just gives the texts back (from the card's current model).
5. **The tag strip suspends it** (§2b): a ribbon or `+N` entry detaches the rich card.
6. **No default tooltip to fall back to**: a session that is gone or archived at hover time clears
   the host; the next list update removes the card anyway. ⚠ That clear runs inside the card's own
   `PointerEntered` (the card of a session just closed from its menu is still listed for a moment), so
   it is safe only because the host takes the `ToolTip` off one dispatcher tick later
   (`AgentSessionToolTipHost::Detach`): taken off at once, it crashed production (2026-12-05,
   HANDOVER_tab-tooltip.md §9 crash #8 — XAML's ToolTipService handler for the same raise still ran,
   found no tooltip and fail-fasted the app).

**Cost.** When a card is created in this mode, or the mode turns on, `_SidePanelArmCardToolTip`
hosts a HEADER-ONLY card (no transcript read): enough for `ToolTipService` to have a tooltip
attached before the first hover. It is fed from the list update's lean row, or from ONE
`SnapshotLiveForCards` in the mode switch — never a whole-record copy per card (UI_THREAD.md §10g).
A hover reads `GetWithoutQueue`, rebuilds the card only when the signature changed or nothing is
attached, and kicks the Summary analysis, which is shared with the tab's tooltip (one cache entry per
session). No transcript is read for a card nobody hovers.

**Lifetime.** Before a card leaves the list (an update's Remove, or `_SidePanelResetCards`),
`_SidePanelDropCardToolTip` shuts its host down (detach + drop both callbacks) and forgets its
surface state: a `ToolTip` left on a dropped element is the islands leak class (AgentTipHelpers.h),
and the host's own `Unloaded` detach is deferred, so it can run after the card view is gone. A card
MOVED inside the list keeps its tooltip (`Move` raises no `Unloaded` / `Loaded`). A Summary load still
in flight finds the card by id when it lands (or finds none).

**Check after the build:** Sum OFF hides the summary and its splitter, and the cards fill the body;
hovering a card opens the rich card beside the panel, centered on the card's height, on the right of
a left-docked panel and on the left after a dock flip (`⋯` ▸ Dock on the right); the wheel scrolls its Summary body and, when it can't,
scrolls the card list; moved ONTO the open rich card, the pointer keeps it open and the wheel there scrolls its body too
(`card-tip`), while a click on it does nothing; a ribbon's hover panel never has the rich card behind it; a width drag or a
dock flip is followed at the next hover; Sum ON brings the summary and the small card tips back; a
reopened window keeps its own choice, and a new window takes the last one; measure the card's real
width (the rich card's ToolTip 384 px — a tab's card too — where a plain tooltip stays 320, and in a narrow
window no wider than the room beside the panel); no `[exc] Side-panel card …` lines in hooks.log.

### 2e. The "+" launcher — the Agent Manager's launch box, at the click

> **Since 2026-11-14 (NOT BUILT yet; the next build must PURGE) this card is THE LAUNCHER PANEL**, which the tab strip's
> `+` opens too — TAB_STRIP.md *The + button: the launcher* has the user's four picks and the whole design. What changed
> here, against the items below:
> - **Item 3 (what it shows):** the row's agent element is the **kind chip** (`#am.launcher.kind`, "What to launch:
>   <kind>") — a click opens Claude, Codex and every Windows Terminal profile (item 6's "Claude only" is gone: Codex and
>   the shells launch from here). Under the row, for a new Claude session only, the **MODEL** and **PRESET** pills
>   (Default lit at every open), then a footer (Sessions… · Agentmaster settings · Windows Terminal ⌄). Launch has no
>   hover menu in this card (item 8's hover menu stays the Agent Manager row's).
> - **Item 4 (the text):** the box opens on the **focused tab's folder** (the user's pick "Focused tab's folder", for both
>   `+`); the Agent Manager box's text is the fallback when the focused tab names none. Edits still mirror into it.
> - **Item 5 (the list):** still open with the card, but it hangs under the whole CARD (`AgentLaunchBarHost::
>   pickerAnchorBelow`), so the pills and the footer stay visible and clickable.
> - **E3 (Enter):** Enter in the box LAUNCHES what is lit (while Launch is enabled), on the key-up; it only committed the
>   path before.
> - **Item 7 (closing):** the `+` that opened the card is inside (its click toggles); the OTHER `+` is outside, so its
>   press closes the card and its click reopens it there. A dock move closes only a card the side panel's `+` opened.
>
> **Since 2026-12-25 (NOT BUILT yet; PURGE)** the card also takes the session's first **MESSAGE** and its **TITLE**, right under
> the launch row (AI_TITLES.md §14; TAB_STRIP.md has the picture), and it is the dialog of every menu's **Open New Session
> Here…** (§2k), opened at the pointer with the caret in the message. The folder list hangs from the CARD's left edge and is as
> wide as the card (the user's "have browse be vertically-left aligned"); it started at the box's edge before.

Built 2026-10-06 (commit f73481af7); in production 0.6.8.19 since 2026-10-12 and in the v0.7.9
pre-release. The fix of item 5 below (2026-10-12, commit bd9ba2eae) is in dev since 0.0.1.6 and in
production since 0.6.8.20. The folder list opening WITH the card (item 5, 2026-10-19) and the
one-click Launch (item 8, 2026-10-19) are in no build yet. The
header's **+** button (the innermost of the header's buttons, on the terminal's side — the leftmost docked
right, the user's "leftmost"; the rightmost docked left, where the line mirrors, §2i; beside **Sum** until the
funnel took that place in the user's swap of 2026-11-10, §2l) opens a small card AT THE CLICK that holds the Agent
Manager's own launch row, so a session starts from the side panel without leaving the tab:

```
  [+]  ← the click
     ┌───────────────────────────────────────────────────────────────────┐
     │ ● Claude   [ K:\source\Agentmaster           ]   [Launch Claude]  │
     │            ═════════ validation underline ════                    │
     └───────────────────────────────────────────────────────────────────┘
     ↑ the card's corner sits at the click; the card extends toward the window's center
       (Fork appears beside Launch only while the box holds a session id found on disk)
```

**The user's eight answers** (2026-10-06), and how each is met:

1. **Where:** `+` in header column 1, left of **Sum**; Sum, LOCAL / GLOBAL, the sort, `⌖`, `⇄` and
   the chevron each moved one column right (column 7 is new). An ICON button: 12 px like `⌖` / `⇄`,
   `IsTabStop` false like its siblings, an automation name ("Launch a session"). (Since §2i the line is
   `+` · Sum · `⋯`: LOCAL / GLOBAL, the sort, `⌖`, `⇄` and the chevron are the `⋯` menu's items. Since 2026-11-04 the
   line mirrors with the dock, `⋯` at the window's edge: `+` is column 1 docked right, left of Sum, and column 2 docked
   left, right of Sum — the innermost button either way, `_SidePanelApplyHeaderOrder`. From 2026-11-08 the funnel (§2l)
   was the innermost; the user's swap of 2026-11-10 made `+` the innermost again, the funnel between it and Sum, and
   gave `+` Segoe Fluent Icons' *Add* glyph, the funnel's icon font, so the two buttons are one size.)
2. **Placement — tooltip-like, but interactive.** The card's corner sits at the click point and the
   card extends toward the window's center: a click in the left half opens it rightward (its left
   edge at the click), in the right half leftward (its right edge at the click), and the same with
   top / bottom (`AgentMaster/PointerCardPlacement.h` `PlacePointerCard`, pure; the exact middle
   counts as left / top; a 2-DIP gap off the click pixel). It is clamped 8 DIP inside the window, a
   card larger than the window is pinned to the near margin, and an unmeasured window is not
   clamped. Nothing closes on pointer-leave: the pointer can move onto the card and work in it.
   - The point is read on the `+` button's **press** (`PointerPressed`, `handledEventsToo`): a
     `Click` carries no position. `PointerCaptureLost` drops a press that ended without a click, so a
     `Click` with no press of its own (UI Automation) anchors under the button instead.
   - Placed in the open's own tick at the card's measured size (no frame at a wrong spot), and again
     on the next tick after every size change of the card or the window
     (`_SidePanelQueueLaunchCardPlacement` — never inside `SizeChanged`, the `E_LAYOUTCYCLE` rule);
     the offsets are written only on a real move.
3. **What it shows:** `[● Claude] [ box ] [Launch Claude] [Fork]` — the Manager's row without its
   "launch a" / "session in" words.
4. **The text — "keep the last, same one we have in agent manager tab":** the card opens on the
   Agent Manager box's text (`AgentManagerContent::LaunchBoxText`), mirrors every edit into it live
   (the bar's `textEdited` → `SetLaunchBoxText`), and writes its last, normalized text back when it
   closes. So the two boxes always read the same; a tab switch then pre-aims the Manager's box as
   always (the card closes first, in `_ApplyAgentTabSelection`, before `_SyncManagerSelectionToTab`).
5. **Focus, and the folder list OPEN with the card (the user's rule, 2026-10-19, in production since 0.6.8.23 and dev since 0.0.1.31):**
   "That path selection menu's path textbox's dropdown menu is supposed to be open by default when +
   the menu is shown." One dispatcher tick after the open, `_SidePanelFinishLaunchCardOpen` runs three
   steps, in this order:
   1. **The card is laid out at its place:** one synchronous layout pass (`UpdateLayout` on the card).
      A popup's child moves to new offsets only in a layout pass (`CPopupRoot::ArrangeOverride`
      arranges it at `HorizontalOffset` / `VerticalOffset`), so before that pass the box still reads
      the card's previous place, or (0,0) on a window's first "+" — the 2026-10-12 report below. The
      call runs the pass XAML would run before its next frame anyway, and does nothing when that pass
      already ran (WinUI `CLayoutManager::UpdateLayout` returns at once when nothing is dirty).
   2. **The box gets PROGRAMMATIC focus:** the caret waits in it. A refused focus logs
      `[sidepanel] launcher card: its box did not take focus` (keys then still go to the terminal).
   3. **The box's folder list opens right below it** (`AgentLaunchBar::OpenPathPicker`, exactly what a
      click in the box does). The bar's re-anchor round after the next pass stays as the belt: the
      card re-places itself when its size settles, and a real move re-anchors the list.
   - **Before (2026-10-06 to 2026-10-19):** the drop-down stayed closed until a click in the box or a
     keystroke — the user's answer of 2026-10-06 ("put the cursor in the box, but do not open the
     folder list. Your click or first key opens it." — "true").
   - **What it changes:** Esc closes the list first (the box's own Esc, as on the Agent Manager page)
     and a second Esc closes the card. The list's rows read the disk at every "+" (the subfolders,
     each recent folder's git branch) — what a click in the box always cost. The Agent Manager page is
     unchanged: its box opens the list on a click, a Tab or a key.
   - **The fix of 2026-10-12 (in dev since 0.0.1.6, production since 0.6.8.20) — the user's
     report:** "In some cases when pressing + it causes the Browse which is top row to be over the
     path text box and so it hides the entire textbox and Launch Claude button." Two XAML facts, both
     read in the WinUI source, broke the rule of that time (the list closed until a click or a key):
     - XAML coerces a programmatic focus before `GotFocus` (`CFocusManager::CoerceFocusState`): after
       the "+" click the box's `FocusState` read **Pointer**, so `GotFocus` opened the list on every
       "+". The card's copy of the Agent Manager text did the same, through its late, asynchronous
       `TextChanged`.
     - That open came before the card was laid out at its place: a popup's child moves to new offsets
       only in the next layout pass (`CPopupRoot::ArrangeOverride`). The list read the card's
       previous place, or (0,0) on a window's first open, and covered the box and Launch. Whether
       the late focus event came before or after that pass decided "some cases".
   - **Since then** the bar reads how focus really arrived from the box's `GettingFocus` (synchronous,
     uncoerced; `_cwdBoxFocusArrival`), and a programmatic write (`SetBoxText`, a Browse… pick)
     opens no list (`_programmaticTextPending`). Both still hold with the list open by default: the
     card opens its list itself, after step 1, and a programmatic focus or write never does. An open
     list re-anchors after the next layout pass
     (`_ArmPathPickerReanchor`: a one-shot `LayoutUpdated`, then the queued re-fit), at every open
     and after every real card move (`_SidePanelPlaceLaunchCard` →
     `AgentLaunchBar::ReanchorPathPickerAfterLayout`). A re-anchor that moved the list writes
     `[launchbar] the folder list moved under its box after a layout pass (dx=… dy=… DIP)` to
     hooks.log.
   - **Side effects, both what the code's comments always said:** after Browse…, a closed list stays
     closed ("leave a closed one closed"), and on the Agent Manager page a selection that pre-aims
     the box no longer opens its list when the box happens to hold focus ("unfocused then, so no
     path-picker pop").
6. **Claude only.** The agent element is a fixed `● Claude` chip (the toggle's content, no button
   chrome, no click); its tooltip says Codex launches from here are planned. The bar never enters
   Codex mode.
7. **Closing:** a press OUTSIDE the card (a `Root()` `handledEventsToo` hook — the tag editor's
   recipe), Esc (with the drop-down closed), `+` again, a launch / resume / fork, a tab switch, a
   collapse, a dock flip (the `⋯` menu's dock item here, or a settings broadcast that moved the dock). INSIDE counts the
   card, its drop-down (a separate `Root()` popup), the `+` button (its click toggles), and the
   content of any other open popup — the **Specify a model** prompt the Launch hover menu opens is a
   `Root()` popup too, and a click in it must not close the card whose launch it is about to finish.
   Logged `[nav] sidepanel launcher open (at the click | under the + button)` /
   `[nav] sidepanel launcher close (<reason>)`.
8. **"Same functionalities exactly like in agent manager tab":** the row IS the Manager's code — the
   launch bar was moved VERBATIM out of `AgentManagerContent.Launch.cpp` (and the toolbar / drop-down
   blocks of `_BuildLayout`) into one shared class, **`AgentLaunchBar`** (`AgentLaunchBar.{h,cpp}`),
   which the Agent Manager now hosts too. The same validation underline (green = a found session id,
   amber = a folder Launch will create, red = Launch disabled), the same drop-down (Browse…, RECENT /
   RECENT MATCHES, GIT WORKTREES, MATCHES / SUBFOLDERS, sized against the window), the same keys in
   the box (Esc closes the drop-down, Enter commits without launching), the same Launch hover menu
   (Default · Specify… · models · presets — a hover opens it at once, 2026-10-10; a touch waits a
   450 ms hold, so a tap launches without it), the same launch / resume / fork / "Create & Launch".
   The card's host calls the very page seams the Manager's handlers call (`_SpawnClaudeSession`,
   `_ResumeSessionFromDisk`, `_ForkSessionFromDisk`), with the page's own "Claude not detected"
   notice (`_PromptClaudeMissing`). Both bars push into ONE recent-folders list
   (`AgentManagerContent::LaunchRecentDirs`).
   - **ONE click on Launch launches (2026-10-19, in production since 0.6.8.23 and dev since 0.0.1.31) — the user's report:** "Can Launch
     Claude work exactly like it does now but on a single-click … instead of double-click". The
     hover menu is a light-dismiss `MenuFlyout`, and XAML EATS the press that dismisses one: the
     press closed the menu and never reached Launch, and the next pointer move over the button
     reopened the menu (PointerEntered opens it at once), so only a double-click — no move between
     its presses — got through. The note of 2026-10-10 said every press passed through (read in the
     WinUI 3 source, where a transient flyout makes the root visual its pass-through element); the
     installed builds do not behave so, and even an explicit `OverlayInputPassThroughElement` could
     not reach the card's Launch, which sits in ANOTHER popup (WinUI's re-hit-test disables the whole
     popup root). Production's hooks.log of 08:53: the card opened, then closed 4 s later on an
     outside press, with no launch.
   - **Now** the menu's `Closing` (raised synchronously while the press is processed — WinUI
     `CPopupRoot::CloseTopmostPopup`) ARMS the press when the physical primary button is down
     (`GetAsyncKeyState`, `SM_SWAPBUTTON`; `_NoteLaunchMenuClosing`), keeping the cursor's screen
     position; the menu does not reopen while a press is armed; and the release on Launch
     (`PointerReleased`, handledEventsToo — ButtonBase never saw the press, so it raises no Click)
     completes the click when the press point, mapped into Launch's coordinates through the cursor's
     screen delta and the island's rasterization scale, lies on Launch (`_OnLaunchButtonReleased` →
     `ClickLaunch`). An arm lives 3 s at most (`kLaunchEatenPressMaxMs`). Logged
     `[launchbar] Launch clicked while its hover menu was up: …`.
   - **A double-click launches once:** `ClickLaunch` ignores a call within the system double-click
     time of the previous one (`GetDoubleClickTime`; logged `[launchbar] a second Launch click within
     the double-click time was ignored …`) — the habit the eaten click taught.
   - **Not covered:** a press that a busy UI thread processes only after the physical release reads
     "up" and stays eaten (`GetKeyState` would see it, but it may never be updated by the island's
     pointer input, and a stale "down" would arm every close); a touch or pen press (no mouse button
     state). The same light dismiss still eats a first click anywhere else (the box, a folder row)
     while the hover menu is up.
   - **SP-K1 — on 0.8.0 the CARD still needed two clicks** (2026-10-23, the e2e suite; the page's row
     took one). Fixed in code the same day (NOT BUILT yet; `AgentLaunchBar`, so both hosts get it):
     - **The arm also reads the pointer message being processed:** `GetPointerInfo` for the pointer last
       seen on Launch (the app calls `EnableMouseInPointer`, so the mouse is a pointer). When that message
       is the primary button going down, the close is a press even when the button already reads up — a
       busy UI thread, the first "Not covered" case above — and its own screen point is the press point.
     - **A release WATCH** (`_StartLaunchReleaseWatch` / `_OnLaunchReleaseWatchTick`: a 15 ms
       `DispatcherTimer` from the arm until the release, stopped by `ClickLaunch` and `Shutdown`)
       completes an armed press whose release never completed the click: once the physical button has
       read up twice (input outranks the timer, so the XAML release had its chance), it judges the press
       and the release (the cursor) with the last pointer sample on Launch (`_NoteLaunchPointerOnButton`,
       taken on its PointerEntered and PointerMoved: the menu's light dismiss keeps every later move from
       the button). A point at the sample is on Launch; any other is mapped by the screen delta and the
       rasterization scale.
     - **The release path needs no mapping for a click that did not move:** XAML routed the release to
       Launch, so a press at the release's own screen point (its pointer message's) was on Launch too.
     - **Every arm, completion and decline is a `[launchbar]` line** (`… closed on a press at (x, y) px:
       armed …`, `… its release on Launch completed the click`, `… the release watch completed the
       click`, `… began off it …: no click`, `… aged out …`).
     - **The cause, measured with the test build (2026-10-23, e2e run fix1):** the press is armed in both hosts
       (`… armed for its release (the button is down, point from the press message)`), but in the card NO release
       reaches Launch, and the watch completes the click (`… no release reached Launch; the release watch completed
       the click`); on the Agent Manager page the release does reach Launch (`… its release on Launch completed the
       click`). Checked by `e2e/suites/test_side_panel.py` `test_plus_card_launch_takes_one_click_with_its_menu_open` (until the
       launcher panel of 2026-11-14 took the card's hover menu away: now `test_plus_card_launch_has_no_hover_menu_and_takes_one_click`)
       (flows/02 SP-05 phase 5).
9. **Over the Agent Manager page, a launch from the card stays behind the page** (MGR-K1's fix,
   2026-10-23, NOT BUILT yet; flows/01 MGR-07): the card's spawn / resume / fork go through the page's
   `_LaunchFromManagerPage`, so with the page on screen the new tab opens in the background, its claude
   starts in place and the session is selected on the page (Home's `Jump back to <title>`), exactly as
   from the page's own row. Over a tab the new tab opens in front, as before, and the page's lens now
   follows it (`_NoteLaunchedSessionTab`). An id of a session that is already open still jumps to its tab.

**Keys act on the KEY-UP** (the `AgentModelPrompt.h` rule): the card's `PreviewKeyDown` arms
Escape (drop-down closed) or Enter on the focused Launch / Fork button and marks it handled; its
`PreviewKeyUp` acts. Closing the card moves focus to a terminal, and Windows still delivers the rest
of a keystroke — the CR of an Enter, the ESC of an Escape — to whatever holds focus next: a claude
would submit its unsent draft or interrupt its running turn. Ctrl / Alt chords are never ours.
Enter in the BOX stays the box's own commit (never a launch), as on the Agent Manager page. Tab
cycles inside the card.

**Focus back.** When the card held keyboard focus at its close (Esc, `+`, a launch, a press on a
surface that takes no focus), focus returns to the current tab on a Low-priority tick
(`_FocusCurrentTab`); a press on a focusable element (the terminal, a text box) keeps the focus it
took.

**The box width** is fixed while the card is open (Min = Max — the card does not grow while you
type): 504 DIP (the Manager's comfortable width), less when the window leaves less beside the chip,
Launch and Fork, never under 160 (`_SidePanelFitLaunchBox`).

**The look:** the tag editor's dark card (`#262626`, a `#3A3A3A` edge, 6 px corners), plus the
Agent Manager's six Button state brushes (`AgentLaunchBar::SeedButtonStateBrushes`): under the
forced-Dark theme the default `ButtonBackground*` brushes resolve to null, and a button would take a
click only on its text. The bar seeds its own drop-down panel with them too — that is what the
Manager's drop-down rows found on the Manager root before; in `Root()` there is none.

**Cost.** Built on the FIRST `+` click and kept for the window's life (`_SidePanelEnsureLaunchCard`);
a window that never opens it pays nothing. The two `Root()` hooks are inert while it is closed. A
press while it is open reads the open popups once and walks the press's ancestor chain once
(identities compared as raw `IUnknown` pointers).

**Check after the build:** `+` sits left of Sum and toggles the card; a click near the top-left
opens it down-right with its corner at the click, and after a dock flip (dock right) down-left; the card
opens with the caret in the box and its folder list OPEN right below the box (2026-10-19), never
over the box or Launch Claude, not even for one frame — the first "+" of a new window, a "+" after
selecting another tab (the Manager's text changed), a "+" after a dock flip, and a "+" while the box holds a
session id; a plain "+" writes no `[launchbar] the folder list moved under its box …` line to
hooks.log (one at every "+" would mean the layout pass before the open did not place the card);
Esc closes the list and keeps the card, a second Esc closes the card, and after that first Esc a
click in the box opens the list again; with the list open, a window resize that moves the card
and a typed session id that shows Fork keep the list under the box; after Browse… the list stays as
it was; the card
shows the Manager box's text and the same underline; typing opens the drop-down and mirrors into the
Manager's box (open the Agent Manager page beside it to watch); Browse… / a RECENT row / a GIT
WORKTREES row work; hovering Launch opens the model / preset menu at once (no wait), ONE click on
Launch while that menu is up launches the Default (2026-10-19: one
`[launchbar] Launch clicked while its hover menu was up …` line per such click in hooks.log), on
the card AND on the Agent Manager page, also with the pointer moved a little before the click; a
double-click starts ONE session (a `[launchbar] a second Launch click … ignored` line); a press on
Launch dragged off and released elsewhere launches nothing; and Specify… keeps the card open
until its pick launches; Launch, a typed session id's Resume and Fork each start the session and
close the card; Esc closes the drop-down first, then the card, and no ESC reaches the terminal (a
running claude keeps running); Enter on a focused Launch launches on the key-up and no CR reaches
the new tab; a click on the terminal, a tab, the side panel or `+` closes it; a window resize keeps
it inside the window; no `[exc] side panel launcher …` lines in hooks.log.

### 2f. Only the cards near the viewport exist, and a card adds no composition node (2026-10-20, in production since 0.6.8.23 and dev since 0.0.1.32)

The user's request, after the CPU report of UI_THREAD.md §13: "draw each card's rounded corners on a background
element instead of the card itself (about 80% of the redraw cost), then load only the cards on screen" — "Kindly
fix". Measured there on production 0.6.8.22: two windows show their panel GLOBAL, ~706 cards each, all built and
loaded even when scrolled out of view; every frame of a window walked 3,634 composition nodes, 81% of them
side-panel cards (two per card); the cards held ~224 MB of DirectWrite state. The why and the evidence:
UI_THREAD.md §14.

**1. The rounded shapes are childless.** XAML gives an element with a non-zero `CornerRadius` AND children its
own composition node, so that it can clip the children to the curve (WinUI `framework.cpp`,
`CFrameworkElement::UpdateRequiresCompNodeForRoundedCorners`), and every frame walks every node (§10h). The card
was a rounded `Border` holding the body, its band a rounded `Border` holding the title: two nodes per card. Now
each is a plain Grid with two layers in one cell:

```
card       (Grid, margin 4,2,4,2, NO corner radius)
├─ cardBack  (Border: #333 fill, 1 px border, radius 4, NO child)    ← the hover / selection ring is its BorderBrush
└─ body      (StackPanel, margin 1: inside the border, where the old Border laid out its child)
   ├─ bandArea  (Grid, NO corner radius)
   │  ├─ band     (Border: the folder color, top corners 3, NO child)
   │  └─ title    (margin 6,2,6,2 = the old band padding), or [ title * ][ tag strip ] in a grid with that margin
   ├─ state line
   └─ dir line
```

- A childless rounded Border draws the same shape as plain render data, with no node. Nothing needs the clip:
  the band rounds its own top corners, and no content reaches a corner.
- ⚠ Never give `cardBack` or `band` a child, and never set a `CornerRadius` on `card` or `bandArea`: a Grid has
  that property too, so the compiler would not object.

**2. Only the rows near the viewport have cards.** The list update still makes one model per LISTED session —
the rows (`_sidePanelRowIds` + `_sidePanelRowModels`, in sort order) — but only the rows of ONE contiguous range
have cards. The rows above that range are one top spacer of `first × stride` DIPs, the rows below it one bottom
spacer of `(count − last) × stride` (transparent Borders, so a wheel over a spacer still scrolls). The list is
therefore always `count × stride` tall: realizing other rows never changes the scroll extent, so a scroll in
flight (inertia, a thumb drag) is never disturbed.

- **The stride** is one row: a card's height + its 2 × 2 DIP vertical margins. Every card has the same shape
  (one-line texts of fixed sizes), and the stride is the MEDIAN of the realized cards' measured heights, so a card
  whose emoji title came from a taller fallback font cannot move it; it changes only when most cards change (a DPI
  or text-size change), by more than 0.05 DIP. Before any card was measured it is 60 DIPs
  (`kSidePanelCardDefaultStride`).
- **The policy** (`PlanRealizedRows`, `AgentMaster/VirtualListWindow.h`, pure): NEAR = the viewport ± max(half a
  viewport, 4 rows), FAR = the viewport ± max(one viewport, 8 rows). While the realized range covers the NEAR rows,
  nothing changes; otherwise the FAR rows are realized — so an edit runs about every half viewport of scrolling.
  A range larger than twice FAR (a viewport that shrank) is trimmed to FAR. A viewport with no height yet (the
  first update runs before the first layout) counts as 720 DIPs. For the release's 706-row list under a ~600 DIP
  viewport that is 20–30 cards instead of 706.
- **When it runs.** The ScrollViewer's `ViewChanged` plans on every offset change (a few multiplications) and edits
  the list only when the plan changed — synchronously: ViewChanged is raised after the offset changed, never
  inside a layout pass, and a queued edit would leave a frame of blank spacer during a fast wheel scroll. Its
  `SizeChanged` (the "Sum" toggle, a splitter drag, a window resize) queues one Low-priority re-check, and so does
  every pass that built cards (`_SidePanelQueueRealize`): their heights are known only after the next layout pass,
  and the re-check measures them. A list update plans too, and writes the new models into the realized cards that
  stay.
- **The edit** (`_SidePanelSyncRealizedCards`) is §2c's, over the realized rows. A row that leaves the range loses
  its card (with "Sum" off, its rich tooltip is shut down first — §2d); a row that enters gets a new card from its
  stored model (with "Sum" off, its rich tooltip is armed from `GetWithoutQueue`, a lean one-session read). A
  scroll pass writes no model (the realized cards already show their rows'). A mismatch or a throw resets the list
  to empty and marks it dirty, as in §2c (logged `[sidepanel] card list … pass ended out of step …` /
  `[exc] _SidePanelRunRealizePass`).
- **A scroll to a row without a card** first realizes the rows around it (`RowsAroundRow`: both
  viewports a minimum scroll can end in — the row at the top edge or at the bottom edge — plus the FAR margin).
  A pin's (§2j) then goes there with `StartBringIntoView` WITHOUT the animation: an animated scroll across hundreds
  of rows would realize and drop cards at every offset on its way. A tab change's (§2x) hops to within a view of its goal and
  glides the rest, over rows that already have their cards. The plan after such a scroll keeps the range, so it
  needs no second pass (tested).
- **What it changes elsewhere:** the selection restyle, the hover ring, the tag strip and the "Sum" switch act on
  the realized cards; a row realized later gets its look (selected or not) from its first, full apply. UI
  Automation (Narrator, Inspect) sees only the realized cards.
- **Known limits:**
  - The rows are taken to be equal. A card taller than the stride (a fallback-font title) shifts the content by
    the difference when it leaves the range ABOVE the viewport: a few DIPs, at most once per pass.
  - A stride change (DPI, text size) moves the content above the viewport by `first × Δstride`. Not compensated.
- **Tested** (no build): `TestVirtualListWindow` (`tests/tests_sidepanel.cpp`) — the row arithmetic at exact
  boundaries, the clamp of an offset the shrunk content no longer allows, the hysteresis on the release's shape
  (a range is kept for half a viewport of scrolling and not one DIP more), the trim, the reveal range and its
  no-second-pass property, the spacer total, the median stride; a 20,000-case reveal sweep, a 300-list × 400-step
  scroll simulation (every visible row always has its card, every plan is a fixed point, no plan larger than
  twice FAR) and one-row-per-step scrolls (at most one re-plan per 4 rows). The 17 translation units that include
  `TerminalPage.h` pass `cl /Zs`, with a negative control inside `_SidePanelSyncRealizedCards`.
- **Check after the build:**
  - The cards look as before: the border, the band's corners, the ring on hover and selection, the tag ribbons
    hung from the band's top edge.
  - In the 556-tab window's GLOBAL list, a wheel scroll, a thumb drag and a scroll by keyboard show no blank band
    and no jump; a tab change reaches a far tab's card with one hop and a short glide (§2x); a sort or filter change lands on the right cards; with
    "Sum" off a card scrolled into view shows its rich card on hover.
  - `tools/leakhunt/xamltree.py nodes` on a dump: no node on a side-panel card (production had 2 per card); the
    UI thread's frame walk (`stacksnap sample` + `uiclass.py`) far below ~250 ms/s.
  - No `[sidepanel] … out of step` line in hooks.log.

### 2g. The status icon is the tab's — the 3 dots, the red flash ring, the spark crown (2026-10-23, in production 0.8.0.11 and dev 0.0.1.43; the ring's size 2026-11-08, NOT BUILT)

The user's request: "The status icon in sidemenu should be supporting what tab supports: 3 dots when text present in
text editor of the claude code of the tab, red circle when tab is unread flashing, fire when tab is cached. All these
exist in tabs and simply needs to be copied to 100% to the sidemenu".

**What a card shows now.** The card's state dot is the tab strip's own status icon (TabHeaderControl.xaml's
`HeaderAgentStatusDotWrap`), rebuilt in code by `AgentStatusGlyph`: an 18 × 22 DIP icon — the 10 DIP dot with its 1 DIP
black stroke in an 18 DIP cell, over a 4 DIP band — with the tab's three indicators around the dot:

| Indicator | Shape (the XAML twin) | Shown when | Motion |
|---|---|---|---|
| **3 dots** | three 2.5 DIP dots, 1.5 apart, in the band under the dot (`HeaderPendingDots`) | the session has an unsent draft | the staggered opacity wave (`AgentDotsPulse`) — only once the session's tab has STARTED (a dormant tab's remembered draft stands still) and with Windows' animation effects on |
| **red flash ring** | a 13 DIP ellipse behind the dot, ~1.5 DIP of it showing around the black stroke (`HeaderAgentStatusFlashRing`), in the cog's "status flashing color"; the card's is a hair under 14 DIP: 14 px at 100%, 2 px of red on every side (*The ring's size*, below) | the session is UNREAD: its tab's ring flashes (the automatic "left Running while you weren't looking" flash, or a Mark Unread) | the 600 ms on / 600 ms off blink on the UI thread's ONE shared clock (`AgentLockstepBlink`) — so a card's ring blinks in lockstep with its tab's ring, in every window; an ALERT: it ignores the animation switch and dormancy |
| **fire** (spark crown) | a two-disc amber glow behind the dot (16 DIP at 0.5, 12.5 DIP at 0.55, the grid at 0.45 — `HeaderCacheWarmGlow`) and three embers rising off it (the 18 DIP `HeaderCacheWarmSparks` canvas) | `ServerCacheStillWarm` holds: the session is at rest and its last real API turn is younger than the server cache's lifetime (`serverCacheMinutes`, 0 → 5) | the glow's breath (`AgentMakeCacheWarmGlow` — the SAME recipe the tab header now builds its own from) and the rising embers (`AgentEmberSparks`), with Windows' animation effects on; off, the steady glow alone |

Before: an 8 DIP dot with no stroke, no ring, no crown, and the draft dots a separate `BuildPendingDots` cluster
(4 DIP dots) after the label. The board card keeps that cluster; only the side panel changed.

**Same facts as the tab, read the way the side panel can read them.**

| Indicator | The tab reads | The card reads | When the card follows |
|---|---|---|---|
| 3 dots | `SessionInfo::pendingInput` (the debounced draft, the pending scan `_PendingScanStarted`) | the same field (`SnapshotLiveForCards` keeps it) | the list update the draft's appear / clear notify triggers (500 ms min gap, else the next ~2.5 s tick) |
| flash ring | its window's `_flashingSessions ∪ _manualUnreadSessions` | the process-wide UNREAD CENSUS — every window publishes exactly that set (`PublishWindowUnreadSessions`), and `CurrentUnreadSessionIds` returns their union, sorted, so a GLOBAL list rings for other windows' tabs too | at once: the census's count sink hops into EVERY window, and the hop now also re-rings that window's cards (`_SidePanelNoteUnreadChanged`); a change that keeps the count (no sink hears it) is caught by the periodic tick |
| fire | `ServerCacheStillWarm(info, cacheMin, now)`, polled every ~2.5 s (`_ScanCacheWarmTabs`) — warmth ENDS on a clock, which nothing pushes | the same predicate at every list update, and on every periodic tick for the REALIZED cards with a fresh lean read each (`GetWithoutQueue`) — the tab's poll, same cadence, right after it in the same liveness probe | the same tick as the tab's crown; a row a scroll realizes shows the value of the last list update until the next tick |

Both clock- and census-driven indicators are re-derived IN PLACE by `_SidePanelRefreshIndicators`: the stored row model
and its card are patched, only the cards whose value moved are written, and no snapshot, sort or reorder runs. A full
list update recomputes all three from scratch.

**Colors.** A tab picks its dots' and its fire's color against its rendered tab color; a card's dot sits on the card
body, so the card picks against the body (`kSidePanelCardBodyColor`, #333333, the same constant `cardBack` is painted
with) with the tab's own rules: `PendingDotsColorFor` gives the configured LIGHT dots color (what the cards already
used), `CacheWarmSparkColorFor` the bright amber. The ring is painted with the window's ONE flash-ring brush, the very
instance its tabs' rings use, so a cog Save that changes the "status flashing color" re-colors the cards' rings in
place, with no update.

**Layout.** The icon is the state row's first child. A −4 DIP margin on both sides keeps the 10 DIP dot exactly where
the old dot's left edge was (aligned with the title's first letter) and the label 5 DIPs from it; the overhang stays
inside the card, and XAML adds no layout clip for it. The icon is top-aligned, and the label, the codex pill and the
timing text take the 4 DIP band as a bottom margin, so they center on the DOT, not on the whole icon. The state line's
top gap went from 3 to 1 DIP (the icon's cell holds 4 DIPs of air above the dot — the room the glow and the embers
use), so the dot stays ~5 DIPs under the title band and every card grows by ~6.7 DIPs (the band is FIXED, so a draft
appearing never moves anything — the tab's rule). The default stride before the first measurement went from 60 to 66
DIPs. The icon is not hit-testable: a press on it lands on the card's background and selects the card.

**The ring's size (2026-11-07 and 2026-11-08; the size NOT BUILT).** The user's corrections, for the side panel only.
On 2026-11-07: "The flashing unread red background for the status indicator in the sidemenu (sidemenu only) needs to
be moved -1 left and -1 top, as its not really centered to the circle so 1px left and 1px up". On 2026-11-08, after
seeing that change in production 0.8.0.11: "its still offset, add 1px width and 1px height".
- **Why the tab's ring is off center.** Centered in the 18 DIP cell, the 13 DIP ring sits at 2.5 DIP, and XAML's
  layout rounding takes a half pixel UP (`CFrameworkElement::ArrangeCore` rounds each offset with `XcpRound`, which is
  `floor(x + 0.5)`; `MeasureCore` and `GetMinMax` round each size). At 100% the ring draws 13 px at 3 px and the dot
  10 px at 4 px: 1 px of red left of and above the dot, 2 px right of and below it. A ring and a dot whose pixel sizes
  differ by an odd number cannot share a center on whole pixels, wherever the ring is placed.
- **The first try (2026-11-07, commit 9872d5d44, in production 0.8.0.11).** A 0.01 DIP margin pulled the 13 DIP
  ring's offset to 2.49 DIP, which rounds down to 2 px: 2 px of red left of and above the dot, 1 px right of and below
  it. The extra pixel only changed sides, and the user saw it "still offset".
- **What the card does now (2026-11-08).** Its ring is a hair under 14 DIP (`kRingDiameter` = 13.95 in
  `AgentStatusGlyph.cpp`), centered like the tab's with no offset of its own (the nudge is gone). XAML rounds the size
  to whole pixels: 14 px at 100%, at (18 − 14) / 2 = 2 px, with 2 px of red on every side of the dot — the 2 px spot of
  the first try plus the 1 px of width and height the user asked for. The hair keeps the ring's and the dot's pixel
  sizes an EVEN number apart at every standard scale. Where 14 DIP lands on a half pixel (125%: 17.5 px; 175%, 225%),
  the dot's 10 DIP does too and rounds up (12.5 → 13 px), so the ring must round down (17 px); a full 14 DIP rounds up
  as well (18 px, 5 more than the dot).
- **The replica.** A float32 replica of XAML's layout math (WinUI 3's `LayoutRoundHelper`, `MeasureCore`, `GetMinMax`,
  `ArrangeCore` and `ComputeAlignmentOffset`) gives, at the standard scales:

  | Scale | 100% | 125% | 150% | 175% | 200% | 225% | 250% | 300% | 350% | 400% | 450% | 500% |
  |---|---|---|---|---|---|---|---|---|---|---|---|---|
  | Tab (13 DIP), red left / right (px) | 1 / 2 | 2 / 1 | 2 / 3 | 2 / 3 | 3 / 3 | 3 / 3 | 4 / 4 | 4 / 5 | 6 / 5 | 6 / 6 | 7 / 7 | 7 / 8 |
  | First try (13 DIP + nudge) | 2 / 1 | 2 / 1 | 3 / 2 | 3 / 2 | 3 / 3 | 3 / 3 | 4 / 4 | 5 / 4 | 6 / 5 | 6 / 6 | 7 / 7 | 8 / 7 |
  | Card now (13.95 DIP), ring (px) | 14 | 17 | 21 | 24 | 28 | 31 | 35 | 42 | 49 | 56 | 63 | 70 |
  | Card now, red left / right (px) | 2 / 2 | 2 / 2 | 3 / 3 | 3 / 3 | 4 / 4 | 4 / 4 | 5 / 5 | 6 / 6 | 7 / 7 | 8 / 8 | 9 / 9 | 10 / 10 |

  Top / bottom read the same as left / right. A full 14 DIP is centered at 9 of the 12 scales (not 125%, 175% or
  225%). With the sizes' parity right, the old nudge does nothing at a standard scale and breaks centering at custom
  ones (100% to 500% in 1% steps: 160 scales centered with it, 191 without), so it was removed. Only the 100% column is
  exact arithmetic; the others hold as far as Windows' own XAML rounds like WinUI 3's.
- **The hair's window.** 13.91 to 13.99 DIP all center at every standard scale up to 500%. At 13.90 float error rounds
  the ring to 69 px at 500%, and a hair of 0.1 DIP or more stops a whole-pixel 14 DIP size (100%, 150%, 200% …) from
  rounding back to itself. 13.95 is the middle of the window.
- **The tab is unchanged** (the user's "sidemenu only"): its ring stays 13 DIP. The size is the one place the icon
  differs from its XAML twin, and both sides say so: a sync must carry neither size to the other.
- **Other ways to center it, not taken:** the ring off the pixel grid (`UseLayoutRounding` off for the ring alone: 1.5
  px of red all round, with a softer outer edge), or a 12 DIP ring (1 px of red all round at 100% and 125%, half a pixel
  off at 150%, 175%, 250%, 350% and 450%).

**Motions, and what they cost.** All composition (UI_THREAD.md §10a #1, §10i): no XAML frame and no UI-thread work per
blink or breath. When a motion may run is ONE rule, `AgentMaster/StatusIconMotion.h` (`DecideStatusIconMotion`), the one
TabHeaderControl's `_Update*Animation` methods apply — a change there is a change here, and the reverse. Every motion
also needs the icon in the live tree AND its host shown: a card scrolled out of the realized rows is gone, and a
COLLAPSED panel only collapses its content (the cards stay loaded), so the collapse toggle tells every realized card's
icon (`SetHostShown`) and nothing moves inside a collapsed panel. A card that leaves the list (§2f's Remove, a reset) is
shut down first (`AgentStatusGlyph::Shutdown`): its motions stop, and its ring gives back its hold on the shared blink
clock at once rather than at its glyph's destruction. A quiet card adds nothing to the frame walk (§2f's rule): the
anchors ask for the compositor only while the UI thread has none cached (a tab header always asked first), so no card
element gets a hand-out visual; the ring and the glow animate through XAML's own facade path, only while they run; and
the ember host gets its child visual on the card's first warm moment and is collapsed whenever the crown is.

**Not carried over** (the user named three indicators): the favorite crown / star and the dormant half-hollow dot of the
tab (a dormant session's card keeps the full dot, and its draft dots stand still as on the tab), and the tab dot's own
explanatory tooltip (a card has one tooltip for everything on it).

**Code.** `AgentStatusGlyph.{h,cpp}` (the icon: elements, brushes, the four motions, Loaded / Unloaded, `SetHostShown`,
`Shutdown` — each constant names its XAML twin, and TabHeaderControl.xaml points back), `AgentMaster/StatusIconMotion.h`
(the motion rule, pure), `AgentAmbientAnimation.{h,cpp}` (`AgentMakeCacheWarmGlow` + the shared `kAgentCacheWarmGlow*`
constants; `TabHeaderControl.cpp` builds its crown from them too), `AgentMaster/Engine.{h,cpp}` (`UnreadSessionUnion`,
`CurrentUnreadSessionIds`), `TerminalPage.h` (the model's `flashRing` / `cacheWarm` / `cacheWarmArgb` /
`animationsEnabled`, the view's `glyph`), `TerminalPage.AgentSidePanel.cpp` (`SidePanelCardModelFor`'s indicators, the
icon in `_SidePanelCreateCardView`, its setters in `_SidePanelApplyCardModel`, `_SidePanelRefreshIndicators`,
`_SidePanelNoteUnreadChanged`, the collapse gate, the shutdowns), `TerminalPage.AgentEngine.cpp` (the census-sink hop).

**Tested** (no build): `TestStatusIconMotion` (`tests/tests_sidepanel.cpp`: the named cases — a collapsed panel, a card
out of the tree, animation effects off, a dormant draft, the ring as an alert — and all 128 input combinations against
the tab header's conditions written one by one), `TestUnreadCensus` (`tests/tests_taskbar.cpp`: the union as a sorted
list, the census set read under the lock, a same-count change visible in the set though no sink is called). `cl /Zs`
with the last Debug build's recorded command lines over every TerminalAppLib unit plus the new one, with two negative
controls (an unknown member planted in the glyph and in `_SidePanelRefreshIndicators` failed at exactly those lines).

**Check after the build:**
- A card's dot is the tab's: 10 DIP with a black stroke, the label beside it centered on it, the timing text on the
  same line; cards a little taller, the list scrolls and realizes cards as before (no blank band, no jump).
- Type into a session's box without sending: the 3 dots appear under its card's dot within ~2.5 s, pulsing; on a
  dormant (never-entered) restored tab with a remembered draft they stand still; sent, they disappear.
- Let a background session finish a turn: its tab's ring and its card's ring blink TOGETHER, in every window whose list
  shows it (LOCAL and GLOBAL); visit the tab: both stop at once. Mark Unread from the tab menu: the card rings too.
- After a turn ends the card's crown glows with rising embers, and goes out on the same tick as its tab's crown
  (`serverCacheMinutes`, 5 by default). Windows "Animation effects" off: still dots, a steady glow, the ring still blinks.
- Change the "status flashing color" in the cog: the cards' rings take it at once.
- The ring's size: a ringing card shows 2 px of red on every side of its dot, on a 100% screen and on a 125% screen
  alike (3 px at 150%, as the replica predicts); its tab's ring is unchanged (13 DIP: at 100%, 1 px left and above,
  2 px right and below).
- Collapse the panel while cards ring / glow / pulse, expand it: they move again; no `[exc] status glyph …`,
  `[exc] _SidePanelRefreshIndicators` or `[sidepanel] … out of step` line in hooks.log.

### 2h. The AI search — the filter box's "AI" toggle (2026-10-31; the loading icon and the end-of-request list 2026-11-05; ⊘'s refill and the copy button 2026-11-10; the toggle's signals 2026-11-19)

The view of 2026-10-31 (commit 7bbb63137, and the box keeping its text, 7d8ed1043) is in dev 0.0.1.42 and production
0.8.0.9. The user's two requests of 2026-11-05 — "a loading icon while the assistant is running" and "the ai assistant
should update the list only at the end when the result is final" — are NOT BUILT yet (the strip's spinner, *The list
changes only at a request's end* below). So are the same day's two more: the AI strips' MOTION (the user's pick from five
animated options: a light sweeping along the strip's bottom edge, plus a breathing dot — *The strip's motion* below) and
"the cards in sidemenu with an explanation must not be trimmed and support multiline" (the whole why, *The results*).
The user's two requests of 2026-11-10 — ⊘ puts the newest request back into an empty box, and a copy button under ⊘
copies the conversation — are NOT BUILT yet (*⊘ and the copy button* below); the next build must purge (`TerminalPage.h`
gains a data member, `_sidePanelAiCopyBtn`). The user's request of 2026-11-19 — with the AI view off, the toggle itself
signals the conversation: one animation while a request runs, one when it is done — is NOT BUILT yet (*The AI toggle's
signals* below); the next build must purge (`TerminalPage.h` gains data members, `SessionSearchSnapshot` a field).

The user's request: "add a 'Search' area similarly how 'Sum' works … the same search agent we have, same lifecycle but
custom UI matching a sidemenu". Their answers to the four design questions (design-ask, 2026-10-31):

| Question | Answer |
|---|---|
| Where the search sits | **Replaces the cards** — and the trigger is an **"AI" button on the right inside the search box** (the filter box), not a header button; clicking it again brings the cards back |
| What a result looks like | **The side panel's own card + the model's why** under it |
| What a click does | **Like a card**: click = select + the summary area peeks it; double-click = jump to its tab, or resume a closed session as a new tab here; right-click = the session menu |
| When the process runs | **Only after a request**, with the park **configurable, 2 hours by default** |

**What it is.** The "AI" toggle (`_sidePanelAiBtn`, `am.side.ai`) is a sibling of the filter box in the box's grid cell,
drawn over its right end — the Sessions page's AI toggle, scaled to the slim box: 24 × 16 DIP, 10 px, flat at rest,
accent-filled when on. `_SidePanelAiFitToggleIntoBox` grows the box's right padding by the toggle's reserve (29 DIP) and
shifts the box's own clear button (the template part `DeleteButton`) left by the same amount, each once (the Sessions page's
§9.5 recipe). Clicking it runs `_SidePanelSetAiMode` on a clean tick:

- **The box keeps its text through the switch, both ways, and through ⊘** — the user's rule for the AI search box (the
  Sessions page's 7d8ed1043, same day: "the box is one box: the prompt line with AI on, the search box with AI off"). Only
  its placeholder and tip follow the mode, and only Enter sends or empties it. An EMPTY box is the one exception: ⊘ and the
  copy button under it put the newest request back into it (2026-11-10, *⊘ and the copy button* below). The nav lines
  carry the box's length: `[nav] sidepanel ai on box=N`, `… ai off box=N`, `… ai-reset box=N refill=M`.
- **On:** the box becomes the REQUEST line (placeholder "describe a session, then press Enter", its own tip; a typed filter
  waits as the request, and the card filter is dropped); the card list's ScrollViewer is collapsed and the AI view
  (`_sidePanelAiRoot`, built on the first AI-on) shows in the same cell of the cards area (`_sidePanelCardsHost`). The view
  adopts the conversation's current state (its last list comes back from the agent's stored view). A user's AI-on puts the
  caret in the box, after any kept text. Refused, with the "Claude not detected" notice, when no native claude.exe exists.
- **Off:** the box filters the cards again — its kept text at once, as if just typed; the cards come back and catch up
  (every update deferred while they were covered runs, and an owed ⌖ reveal is paid); the result cards are dropped. The
  conversation is kept.
- **The Search button takes the view with the box** (2026-12-25, §2w *The Search button*): hiding the box closes the view and
  showing it brings the view back as it was, its unsent request still in the box. That is no AI-off: the window's record keeps
  the view on, and no process starts.
- **Enter** in the box sends the request (`SessionSearchAgent::Ask`, with this window's id as `asked_from`) and empties the
  box (the strip shows the request); **Esc** stops a request that runs (only then is the key taken). Typing in AI mode
  filters nothing.

**The view** (rows: the strip, then the results):

- **The strip** — the Sessions page's strip for a narrow panel: the state dot (green answered / ready, red failed, gray
  idle) — and while the assistant works (a request runs, or its process starts) a spinning **loading icon** in the dot's
  place (`_sidePanelAiSpinner`, `am.side.ai.busy`, 12 DIP in the dot's own footprint so the text never moves; WinUI's
  `ProgressRing`, the one the tab header and the Sessions page's summary loader use, whose spin is a Composition
  animation, not a XAML storyboard: no XAML frame loop runs for it, UI_THREAD.md), "❯ the request" (one line), then the
  model's plan and what runs now (busy; "… — N candidates, choosing…" once a search returned rows), or its answer, or the
  failure, or how to start (selectable, wrapping, scrolling inside 150 DIP), and a footer "thinking <level>  ctx 18K / 200K"
  (the thinking toggle is the Sessions page's own rotation, `_CycleSessionsAiThinking`: low → medium → high → xhigh → max →
  low, no off since 2026-11-01, SESSIONS.md 9.1). ⊘ (`am.side.ai.reset`) throws the
  conversation away everywhere; the copy button under it (`am.side.ai.copy`) copies the conversation (*⊘ and the copy
  button* below). Its rounded look is a childless back Border behind the content (no composition node).
- **The results** — one card per listed session, in the model's order: the side panel's card skeleton
  (`_SidePanelBuildCardSkeleton`, the same builder as the session cards, so the two can never drift apart) — folder-color
  band with the title and tag ribbons, the status icon and its label, the timing line, the folder / branch line — plus the
  model's **why** under it — the WHOLE text, italic, wrapped over as many lines as it needs and never trimmed, beside a
  2 DIP quote bar as tall as the text (the user's rule of 2026-11-05; the card grows with it, and the tip repeats it). A session with a live tab shows
  its live state; one without reads **closed** in gray (`kSidePanelAiClosedColor`). An empty pick reads "No session fits
  this request."
- **The list changes only at a request's end** (the user's rule of 2026-11-05, "the ai assistant should update the list
  only at the end when the result is final"; `AgentMaster/SidePanelAiList.h`, `SidePanelAiListStepFor` /
  `SidePanelAiListDiffers`, applied by `_OnSidePanelAiEvent`): a running request's steps never reach the cards — not a
  search's candidates (only the strip counts them), not a show, which the model may follow with another one and which it
  still answers after. The event that ENDS the request (its answer, an interrupted request's partial answer, or a failure)
  puts up the conversation's list as it is then — the pick of its last show, this request's or an earlier one's — when it
  differs from the list on screen (the flag, a session, the order or a why), and the new list starts at its top; an answer
  in words leaves the cards and their scroll as they are. A reset (⊘ anywhere) clears them at once. Until the end, the
  last answer's cards stay on screen **dimmed** (`kSidePanelAiStaleListOpacity`, 0.55; still clickable) and the count line
  reads "AI search — searching…", so they never read as this request's result. The Sessions page's AI list keeps its own
  rule (it still previews a search's candidates, SESSIONS.md §9.5). The rule is pinned by `TestSidePanelAiList`
  (`tests_sidepanel.cpp`).
- **The loading icon spins only while it can be seen** (`_SidePanelAiShowWorking`, the status icons' host rule of §2g): AI
  mode on and the panel expanded; AI off and a collapse stop it (a ring left active would keep the compositor animating
  for nobody), and an expand repaints the strip from the conversation as it is then.
- **The strip's motion** (the user's pick of 2026-11-05 for both AI strips, the Sessions page's too: SESSIONS.md §9.1;
  `AgentWorkingIndicator` in `AgentAmbientAnimation.{h,cpp}`, `_sidePanelAiWorking`): while a request runs, a light 30% of
  the strip's width **sweeps** along its bottom edge, left to right every 1.4 s (`AgentSweepBar`: a gradient sprite in a
  clipped container of its own on a 2 DIP host just inside the border, `kSidePanelAiSweepInsetX` clear of the corner
  curves; its travel follows the strip's width live, through the host's `SizeChanged`), and the state dot **breathes**
  (Opacity 1 → 0.25 → 1 every 1.2 s) — but only while the dot is visible: the loading icon hides the dot while the
  assistant works, so the side panel shows the spinner and the sweep. It runs only while the view can be seen (switched
  last in every `_SidePanelAiUpdateStrip`; AI off and a collapse stop it, an expand starts it again) and costs the UI
  thread nothing per frame (Composition animations, UI_THREAD.md §10c).
- **The data of a card**: the registry's record when it has one (an open or a closed session: the managed title, its color,
  its state), else the index entry the agent sent with the list, else — a list restored when the window opens, before any
  search read the index — the entry read from disk off the UI thread (`_SidePanelAiFetchMissingEntries` →
  `LoadSessionIndexEntryById`, one fetch per list), showing "session <id8> — reading…" until it lands.
- **Gestures** (`_SidePanelAiCreateResultView`): click = `_SidePanelAiClickResult` (a session the registry knows is selected,
  so the summary area peeks it; an open one also drives the Manager lens and reveals its tab on the Agent Manager page; a
  session Agentmaster never opened has no summary record, so the click opens its transcript reading view instead);
  double-click = `_SidePanelAiOpenResult` on a clean tick (an open session's tab is activated, cross-window; a closed one is
  resumed as a new tab in this window through the Sessions page's `_ResumeSessionFromDisk`; a folder not known yet opens the
  transcript); right-click = the shared session menu for an open session, and for a closed one a lazy menu of its own
  (`_SidePanelAiMakeClosedResultMenu`): Resume here (Jump to Tab if it opened since) · Fork here… · Open New Session Here…
  (each opens its dialog, AI_TITLES.md §14) · Show Transcript · Copy ▸ Session Id / Folder Path. The selection ring follows
  `_sidePanelSelectedId` on the result cards too (`_SidePanelAiRestyleSelection`).
- **Freshness**: the result cards are rebuilt per list (a handful); a registry change while the view shows only OWES them a
  refresh, which the periodic tick pays (at most one per ~2.5 s tick, however busy the drain), and the tick refreshes every
  ~30 s on its own (the "ago" texts). A refresh re-reads each listed session's lean record and writes only what moved; the
  tags are re-read only when the tag epoch moved.

**One conversation, the Sessions page's.** The view is a listener on `SharedSessionSearchAgent` (its own token,
`_sidePanelAiListenerToken`, removed in `~TerminalPage`): a request asked here shows in a Sessions page with its AI search on,
and the reverse; the thinking level and ⊘ are shared too.

**⊘ and the copy button** (the user's two requests of 2026-11-10, NOT BUILT yet; the pure half is
`AgentMaster/SidePanelAiCopy.h`, pinned by `TestSidePanelAiCopy`). Their words: "when we click on circle icon that
cancels/clears the session, unless the prompt box has a prompt - copy the prompt that was sent (and was running) to the
prompt box", and "add a copy icon below the circle icon that copies to clipboard the prompt user sent + assistant answers and
additionally, if prompt box is empty, copy the prompt sent to prompt box". Their picks (design-ask, the same day): the
request comes back **whether it still ran or was already answered**, and the copy holds **the whole conversation and the
listed sessions** (of four layouts: the whole conversation or the newest exchange, each with or without the list).

- **⊘ refills an empty box.** The click reads the conversation's newest request (`SessionSearchSnapshot::question`)
  BEFORE `SessionSearchAgent::Reset` clears it. When the box holds nothing but white space (`SidePanelAiRefillText`), the
  request goes back into it on one line (a run of line breaks becomes one space: the box is a single-line TextBox) with the
  caret after it, and the box takes the keyboard as before — Enter asks it again in the new conversation, or the user edits
  it first. A box with words keeps them (the rule of 2026-10-31: what is typed there is often the next request itself). The
  Reset event's path never writes the box, so a ⊘ in another window or on the Sessions page refills nothing here.
  `[nav] sidepanel ai-reset box=N refill=M` (lengths only).
- **The copy button** (`_sidePanelAiCopyBtn`, `am.side.ai.copy`, named "Copy the conversation"): Segoe Fluent Icons' Copy
  under ⊘, both in the strip's right column (a vertical StackPanel, top-aligned like ⊘ alone was, one center line), flat at
  rest, no tab stop, its tip after 3 s of rest (`kSidePanelButtonTipDelay`), enabled with ⊘ (once the conversation has a
  request). A click runs `_SidePanelAiCopyConversation` on a clean tick:
  - **What it copies** — Markdown in Copy ▸ Transcript's style: `## AI search · N requests`; per request
    `### Request <id> · <local time>` ("Nov 10 14:02"), `**❯ User**` over the request as a quote, `**● Claude**` over the
    reply as a quote — `· failed` with the error's text for a failed request, "still running — no reply yet" for the running
    one, "no reply — the request was stopped before Claude answered" for one Esc stopped; then `### Listed sessions · N` with
    one numbered item per session on screen: the title in bold (the card's "session <id8>" when unknown), its state
    ("open · waiting-for-you", or "closed" — the card's words), its folder and branch, its id, and the model's why as a quote.
    "No session fits this request." for an empty pick; no list section before the model listed anything.
  - **Where it comes from** — the conversation's RECORD (`SessionSearchAgent::Record`, `SidePanelAiCopyExchanges`): a text
    block that a tool call follows was the model's plan and is left out, the text after a request's last call is its reply.
    A running request the harness has not recorded yet comes from the snapshot. The record keeps its newest 400 entries
    (`kHarnessMaxItems`): when it lost the first requests, the copy says so above the first one it has. The LIST is the one
    on screen (`_sidePanelAiShownIds`, with each session's facts by its result card's rules, `SidePanelAiCopyRowsFor`):
    while a request runs, it is the answer before it, and the copy says so under its heading.
  - **The box** — an empty one gets the newest request back by ⊘'s rule, but WITHOUT the keyboard: a click into the box is
    what starts the search's process (the lifecycle below), and a copy asks for none.
  - **Feedback** — the chime every Agentmaster copy plays once the clipboard took the text (the retry-looped
    `RobustCopyTextToClipboard`). `[nav] sidepanel ai-copy chars=N requests=R listed=L refill=M`, or `(nothing to copy)`,
    or `(the clipboard could not be opened)` — counts and lengths only, never the words.
- **Not the Sessions page.** The user asked for the side menu; the Sessions page's ⊘ (beside its search box) keeps its old
  behavior, and it has no copy button.

**The lifecycle — "only after a request".** A window that shows the AI view starts no process (a window can open in AI mode:
the mode is persisted). The process starts at the first click into the box (`GotFocus` → `Prewarm`) or at a request. The
park (`SessionSearchAgent::ParkProcessAfter`, `AppSettings::sessionsAiParkMinutes`, 2 hours by default, 1–1440) is armed
when THIS window's request ends (its Answer / Failed event), when the box loses focus with nothing running, when the AI view
closes, after ⊘, and when the window closes — but never while a Sessions page shows the AI search (its own rule holds the
process then: `_SessionsAiPagesShowingCount`) and never while a request runs (its end arms it). ⚠ Never arm the park right
after a Prewarm: `ParkAfter` drops a start that has not happened yet. The Sessions page's own park (the last page out) uses
the same setting since this change (it was a fixed 10 minutes). Logged `[ai-search] side panel (window …): the idle process
parks in N min (<why>)` and `[nav] sidepanel ai on box=N | ai off box=N | ai-ask turn=N chars=M | ai-stop | ai-reset box=N
refill=M | ai-copy chars=N requests=R listed=L refill=M | ai-open <sid8> -> jump | resume here | transcript`.

**The AI toggle's signals** (the user's request of 2026-11-19, NOT BUILT; the pure half is `AgentMaster/AiToggleSignal.h`,
pinned by `TestAiToggleSignal`). Their words: "When you deselect the 'AI' button and you now see the regular cards; while
the AI session is running, I want the AI to have two sets of animations. one while running and one when its done." Their
picks (design-ask with live, clickable mock-ups, the same day): of five running motions (the strip's breath + sweep, an
orbiting light, a shimmer, a spinner in place of the letters, breathing letters) the **orbiting light**; of four done
signals (a pulsing badge dot, glowing letters, a ripple then still, a blink with the unread rings) the **blink with the
unread rings**; the signals on **every AI toggle** (every window's side panel and Sessions page: the conversation is one);
and the waiting signal lasts **until you look**. The Sessions page's toggle does the same (SESSIONS.md §9.1).

- **What shows**, with the toggle's own AI view OFF and the toggle on screen:
  - a request of the conversation runs → the letters turn the working blue (#4EA1FF) and a light **orbits** the toggle's
    outline, one lap per 1.2 s: a head of 22% of the outline over a tail of 40% at 35%, 1.5 DIP wide, round ends;
  - the newest request ended while NO AI view showed the conversation → the toggle's **outline blinks**, 0.6 s on and 0.6 s
    off, on the unread flash rings' own clock (`AgentLockstepBlink`: in step with every unread tab's ring), green (#5CB85C,
    the letters #86DC86) when it was answered, red (#E5533D, the letters #FF8F7D) when it failed;
  - otherwise the plain toggle. With its AI view ON the toggle stays quiet: the strip speaks (its sweep and loading icon
    while a request runs, its dot's color after). A running request outranks a waiting outcome.
- **When an answer counts as read.** The agent decides it when the newest request ENDS (`SessionSearchAgent`, its
  `TurnCompleted` → `AiSearchUnseenAtTurnEnd`), so the end event already carries it and no window shows a blink that another
  window's view takes back a moment later: an end while some surface SHOWS the conversation (its AI view on AND on screen)
  leaves nothing waiting, and so does a stopped request (Esc, or a newer request that replaced it). Otherwise
  `SessionSearchSnapshot::unseen` holds Answered or Failed until any surface starts showing the conversation
  (`SessionSearchAgent::SetListenerShowing(token, true)` clears it and raises `StateChanged`, so every window's toggles stop
  together), a new request starts (`Ask`), or ⊘ resets the conversation. Not persisted: a restart starts with nothing
  waiting (the answer itself is in the conversation's view file).
- **Who reports "showing".** Each view through its own listener's flag: the side panel's `_SidePanelAiReportShowing` (AI mode
  on, the panel expanded, no Sessions page over it — that page overlays the whole content area, the panel included), called
  at every change of the three and when its listener appears; the Sessions page's in-use tally (`_SessionsAiSetInUse`: AI on
  and the page on screen). A closing window's listeners take their flags with them (`RemoveListener`), so a gone view never
  reads an answer for the user.
- **Which toggles.** Both toggles of every window. Each window has ONE listener more for them (`_aiSignalListenerToken`),
  apart from the two views' own — whose tokens mean "this view shows it", and whose park rules count a window's USE of the
  search. It attaches only once the process's agent EXISTS (`SharedSessionSearchAgentIfCreated`, which never creates it: the
  first creation reads the conversation's record, its view file and settings.json from disk) — at once when this window's
  own view attaches, else by the side panel's periodic tick (~2.5 s, whatever the panel's state) — and copies three facts per
  event (the epoch, busy, unseen), never the whole event. `_AiToggleSignalsRepaint` decides each toggle (`DecideAiToggleSignal`)
  and shows it (`AgentAiToggleSignal::Show`, change-gated) with its ItemStatus: "request running", "answer waiting", "failure
  waiting", none at rest (`AiToggleSignalStatus`; `am.side.ai`).
- **When a toggle can be seen.** The side panel's: the panel built and expanded, no Sessions page over it. The Sessions page's:
  the page on screen (not closed, not behind a tab — the tab-switch dismiss passes `shown` itself, since it runs before
  `_sessionsPageVisible` changes). A toggle nobody can see shows nothing, so nothing animates for nobody; an answer that
  still waits blinks again when the toggle comes back.
- **How it is drawn.** Two overlays over each toggle, in its cell after it, hit-test invisible (`AgentMakeAiToggleOverlays`: the
  toggle keeps its clicks and its tip): the orbit's host (the toggle's own size) and the outline (a childless rounded Border, 1 DIP
  larger on every side, 1.5 DIP thick, radius 4, Collapsed at rest). The orbit is `AgentOrbitLight` (`AgentAmbientAnimation`):
  two strokes of one rounded-rectangle path, each trimmed to its share, whose `TrimOffset` follows one "Progress" scalar that a
  linear loop runs 0 → 1 — Composition takes the trim window modulo 1, so the light passes the path's start without a seam.
  Composition animations only: no XAML storyboard and no per-frame UI-thread work (UI_THREAD.md §10c); the blink adds no
  clock while any tab is unread (the rings run it anyway). The letters' color is the toggle's LOCAL Foreground, which only its
  rest state shows (hover, pressed and checked keep their own ink), cleared at rest.
- **Logs** (hooks.log): `[ai-search] the request was answered while no AI view showed the conversation: every AI toggle
  signals it until a view shows it` ("failed" for a failure), `[ai-search] the waiting answer was seen (an AI view shows the
  conversation): the AI toggles stop signaling it`, and once per window `[ai-search] window <id8>: its AI toggles follow the
  conversation (signals)`.

**While the view shows, the card list rests like a collapsed one** (`_SidePanelCardsHidden`): its updates are owed
(`_SidePanelScheduleRebuild` / `_SidePanelRebuildCards` only mark it dirty — a forced one too, since it would write the
count line the AI view owns), its ⌖ reveal stays owed, and its status icons hold still (`SetHostShown`). The summary area
keeps refreshing. The count line speaks for the AI view ("3 sessions found", "no session fits", "AI search — searching…"
while a request runs, the idle hint).

**Persistence** — the "Sum" contract: per window (`WindowRecord::sidePanelAiMode`, tri-state) and the last change is the
new-window default (`AppSettings::sidePanelAiMode`), written outside the cog form (both cog-Save preserve blocks restore it).

**Tested** (no build): `tests_persistence.cpp` — the record's tri-state (round-trip, a legacy record, a committed false, a
non-bool value, the unset value omitted), the settings' round-trip and defaults, and `ClampSessionsAiParkMinutes` (0 → 120,
past a day → 1440, a hand-edited 0, a write of an unclamped value). `tests_sidepanel.cpp` `TestSidePanelAiCopy` (2026-11-10):
the refill (an empty or blank box, a box with words, no request, one line), the record's fold (the plan left out, two text
blocks joined, a failure, a stopped and a running request, one not recorded yet, the cap and its orphaned reply, a replaced
request's gap), the whole Markdown text byte for byte, its edges, the code spans and the local time's shape.
`TestAiToggleSignal` (2026-11-19): what a request's end leaves waiting (a view showing it or a stop: nothing; else answered
or failed), one toggle's signal for all 24 inputs against the rule stated again, the user's scenes in order, and the
ItemStatus words. The app units passed `cl /Zs` against a clean build's PCH, with two planted defects failing where planted.

**Check after the build:**
- The AI toggle sits inside the filter box at its right end; the box's text and its clear button end before it.
- AI on with a filter typed: the text stays (it is now the request; Enter sends it), the caret stays after it, and the card
  area shows the strip (hint text, a gray or green dot) over the conversation's last list; the count line reads the idle
  hint. hooks.log: `[nav] sidepanel ai on box=N`, then the agent's process start (`[harness] sessions-search: process up …`).
  AI off with text in the box: the text stays and filters the cards at once (`[nav] sidepanel ai off box=N`). ⊘ with text in
  the box: the conversation resets, the text stays (`ai-reset box=N refill=0`).
- ⊘ with an EMPTY box (2026-11-10): during a request and after an answer, the conversation resets and the newest request is
  back in the box on one line, the caret after it, the box focused (`ai-reset box=0 refill=M`); Enter asks it again and the
  strip shows it as the new conversation's first request. A box holding only spaces counts as empty.
- The copy button (2026-11-10) sits under ⊘ on one center line, disabled before the first request, its tip after 3 s. A
  click after two requests and a list: the chime, and the clipboard holds `## AI search · 2 requests`, both requests with
  their replies (no plan text), and `### Listed sessions` with each card's title, state, folder, id and why — paste it into
  a Markdown viewer to see the quotes and code spans. During a request: the running one reads "still running", and the
  list says it is the answer before it. With the box empty, the newest request is back in it but the caret stays where it
  was (no `process up` line after a park). hooks.log: `[nav] sidepanel ai-copy chars=N requests=2 listed=L refill=M`.
- A request: the loading icon spins where the dot was, the plan and "Searching …" in blue (then "… — N candidates,
  choosing…"), the count line "AI search — searching…", and the last answer's cards stay as they were, dimmed — no
  candidate ever shows. At the end the pick replaces them in one step (a why under each card, the list at its top), the
  answer shows in the strip, the green dot is back and the cards are bright again. A follow-up answered in words leaves the
  cards as they are. With the panel collapsed during a request, an expand shows the spinner again; the summary area still
  follows the focused tab. `am.side.ai.busy` is in the UI Automation tree only while the icon shows.
- The strip's motion: while the request runs a soft light sweeps along the strip's bottom edge, left to right, never past
  its rounded corners; it stops (and leaves nothing drawn) at the answer, at Esc, at AI off and at a collapse, and comes
  back at an expand while the request still runs. A why of two or three lines shows whole on its card, the bar beside
  every line.
- Click a result of an open session: the summary peeks it, the Manager lens follows; double-click: its tab comes up. A closed
  one: double-click resumes it as a new tab here; right-click shows the closed-session menu. A session never opened in
  Agentmaster: the click opens its transcript.
- Esc during a request stops it; ⊘ clears this view and a Sessions page's AI list too.
- AI off: the cards come back current (a session launched meanwhile is listed), and the list goes to the focused tab's card if the
  tab was changed meanwhile (§2a).
- A restart with AI mode on: the window opens on the last list with no claude.exe started (no `process up` line until a
  click into the box); the cards of sessions the registry does not know fill in from disk.
- The park: after a request, hooks.log says `parks in 120 min`; with a Sessions page showing the AI search, no side-panel
  park line; Settings ▸ Sessions ▸ AI SEARCH changes the minutes.
- The toggle's signals (2026-11-19): ask a request, then turn AI off while it runs — the letters turn blue and a light runs
  around the toggle (ItemStatus "request running"); AI on again: the toggle is accent-filled and still, the strip moves. Let
  it end with every AI view off: the outline blinks green in step with an unread tab's ring (ItemStatus "answer waiting";
  hooks.log `the request was answered while no AI view showed …`); a failed request blinks red. AI on anywhere — this panel,
  another window's, a Sessions page — stops every window's blink at once (`the waiting answer was seen`); so do a new request
  and ⊘. An answer that lands while some AI view is on screen leaves no blink anywhere. A collapse stops the panel's signal,
  an expand brings back a blink that still waits; a Sessions page over the panel moves the signal to the page's toggle. A
  window where nobody used the search follows within ~2.5 s of another window's first use (`its AI toggles follow …`).
  Hover the blinking toggle: the stock hover look; a click still turns AI on.
- No `[exc] _SidePanelAi…` / `[exc] side panel AI …` / `[exc] _AiToggleSignals…` / `[exc] AgentAiToggleSignal…` line in
  hooks.log.

### 2i. The `⋯` menu — the header's settings and the collapse (2026-11-03; the mirrored line and the dock item's place 2026-11-04; the strip of buttons and what ‹ › go to 2026-12-25)

The 2026-11-03 menu (commit a5191c30d) is in dev 0.0.1.42 and production 0.8.0.9; the 2026-11-04 changes below — the
line mirrors with the dock, and the dock item sits below the separator — are NOT BUILT yet.

The user's layout of 2026-11-03: the header's first line keeps **+** and **Sum** and ends in **⋯**, in the collapse
chevron's place. The other five buttons (LOCAL / GLOBAL, the sort, `⌖`, `⇄`, `«`) are its menu's items, so the line
reads `+ Sum ⋯` and fits a narrow panel (the sort button alone was up to 11 characters wide, and its width jumped as it
cycled). The user's changes of 2026-11-04: the dock item moved from the top of the menu to below the separator, just
above the collapse; and the whole line mirrors with the dock, so `⋯` is always at the window's edge — the LEFTMOST
button docked left (`⋯ Sum +`, left-aligned), the RIGHTMOST docked right (`+ Sum ⋯`, right-aligned, as before). The line has
grown since: §2w has today's eight buttons, their pictures and the menu's group that shows and hides them.

Docked LEFT (the default):

```
 [⋯][Sum][+]
 ┌───────────────────────────────────┐
 │  ✓  ⌖  Scroll to the selected tab │
 │     ⧉  Card scope: LOCAL        › │──► ✓ LOCAL — this window's sessions
 │     ⇅  Card order: MOST RECENT  › │      GLOBAL — every window's sessions
 │ ───────────────────────────────── │    Card order ›: MOST ACTIVE · ✓ MOST RECENT · NEWEST · OLDEST · A–Z
 │  Buttons on this line, in every … │
 │  [‹›][▤][✕][⌕][⏷][+]              │    (2026-12-25, NOT BUILT: a click shows or hides a button — §2w)
 │     ↹  ‹ › go to: the tab you w… ›│    (2026-12-25, NOT BUILT: TAB_TRAIL.md *What a click on ‹ › does*)
 │ ───────────────────────────────── │
 │     ⇄  Dock on the right          │
 │     «  Collapse the side panel    │
 │ ───────────────────────────────── │
 │     ☾  Keep awake [Off|Always|While running] │  (2026-12-04, NOT BUILT: the app-wide Keep Awake, a segmented row — below)
 │     ⟲  Sessions…                  │    (2026-11-24, NOT BUILT: the Sessions browser, the tab row ▾ menu's item — below)
 │     ⚙  Settings                   │    (2026-11-20, NOT BUILT: the Agent Manager's cog over this tab — below)
 └───────────────────────────────────┘
```

Docked RIGHT (the mirror; the menu hangs from `⋯`'s right edge):

```
                           [+][Sum][⋯]
 ┌───────────────────────────────────┐
 │  ✓  ⌖  Scroll to the selected tab │
 │     ⧉  Card scope: LOCAL        › │
 │     ⇅  Card order: MOST RECENT  › │
 │ ───────────────────────────────── │
 │  Buttons on this line, in every … │
 │  [‹›][▤][✕][⌕][⏷][+]              │
 │     ↹  ‹ › go to: the tab you w… ›│
 │ ───────────────────────────────── │
 │     ⇄  Dock on the left           │
 │     »  Collapse the side panel    │
 │ ───────────────────────────────── │
 │     ☾  Keep awake [Off|Always|While running] │
 │     ⟲  Sessions…                  │
 │     ⚙  Settings                   │
 └───────────────────────────────────┘
```

- **The items**, top to bottom in the user's order, each with its symbol LEFT of its text (the item's icon slot; Segoe UI
  Symbol, the font the panel's glyph buttons draw from, so `⇄`, `⌖` and `«` are the symbols the buttons wore; `⧉` and `⇅`
  are new):
  1. **Scroll to the selected tab** (`⌖`) — a check item, checked while the GLOBAL setting is on (§2a, §2x).
  2. **Card scope: LOCAL / GLOBAL ▸** (`⧉`) — two check entries, the current one checked (`_SidePanelSetScope`, per
     window, §2).
  3. **Card order: <the order> ▸** (`⇅`) — the five orders in the board cycle's sequence, the current one checked, each with
     a tooltip saying what it sorts by (`_SidePanelSetSort` → `AgentManagerContent::SetBoardSort`: GLOBAL, shared with the
     Triage Board, §2). MOST RECENT is the default (a profile that saved its settings keeps the order it stored). A stray
     stored BY PID reads MOST ACTIVE, as on the board, and a pick of MOST ACTIVE then sets it.
  4. a separator, then **the line's buttons side by side** (2026-12-25, NOT BUILT; the user's pick "Strip in the menu") — a
     click shows or hides that button in every window, and the menu STAYS OPEN (§2w *The buttons you see*).
  5. **‹ › go to: the tab you were at / the tab beside ▸** (`↹`; 2026-12-25, NOT BUILT) — two check entries: what a click on
     ‹ › does, on this line and in the tab row (`_SetTabArrowsNeighbor`, GLOBAL; TAB_TRAIL.md *What a click on ‹ › does*).
  6. a second separator, then **Dock on the right** / **Dock on the left** (`⇄`) — the dock flip (`_SidePanelFlipDock`, GLOBAL),
     worded as where the panel goes.
  7. **Collapse the side panel** (`«` docked left, `»` docked right — toward the docked edge, like the chevron it
     replaced); the leather card brings the panel back (§2q).
  8. a third separator, then **Keep awake** (2026-12-04, NOT BUILT; the user's request "In sidemenu 3 dots icon and top bar
     V button, add a tristate Keep Awake we have in agent manager tab", and their picks: a SEGMENTED row, right above
     Sessions…) — the app-wide Keep Awake (AGENT_MANAGER.md *Keep Awake*): "Keep awake" with the mode's icon (moon, power
     button, play — tinted green while the PC is held awake, amber while a mode asks but nothing is held; `☾` stands in for
     it in the sketches above) and three segments, **Off · Always · While running**, the current one filled like the Agent
     Manager button. A segment's click takes effect at once and the menu STAYS OPEN (unlike every other item here, it runs
     at the click: it changes only colors); ← / → step the segments when the row has the keyboard. The tab row's `▾` menu
     carries the same row above its own Sessions… (`_MakeKeepAwakeMenuItem` builds both). Ids `am.side.keepAwake` and
     `am.side.keepAwake.<off|always|whileRunning>`.
  9. **Sessions…** (2026-11-24, NOT BUILT) — the Sessions browser, the tab row `▾` menu's item
     copied (*Sessions…*, below). Its icon is that item's own (the icon font's History, U+E81C, `SidePanelMenuIconGlyph`;
     `⟲` stands in for it in the sketches above).
  10. **Settings** (`⚙`, 2026-11-20; in production 0.8.0.18, where it never opened over a tab — fixed 2026-11-26, NOT
     BUILT: *Settings over the tab*, *Why it never opened in 0.8.0.18*) — the Agent Manager's settings card over the tab
     on screen (*Settings over the tab*, below). Its icon is the Agent Manager page's own `⚙` (the icon font's Setting,
     U+E713, `SidePanelMenuIconGlyph` — not a Segoe UI Symbol text symbol like the five above).

  Above the first separator, the three items that change the card list; then the two about the line of buttons itself; then the
  two that move or shrink the panel (and the header the menu hangs from); below the last, the app's own — Keep awake (the PC's
  sleep, for the whole app), then its pages, the Sessions browser and the settings — not about the panel at all.
- **The line mirrors with the dock** (`_SidePanelApplyHeaderOrder`, run by every `_SidePanelApplyDock`: the panel's
  build — before its first frame, so a left-docked panel is never drawn with the build's docked-right seed —, a dock flip
  here and a settings broadcast that moved the dock): docked right `[ spacer * ][ + ][ Sum ][ ⋯ ]`, docked left
  `[ ⋯ ][ Sum ][ + ][ spacer * ]`, so `⋯` is the outermost button and `+` the innermost, on the terminal's side, in both.
  (§2l's funnel joined the line on 2026-11-08 as its innermost button; since the user's swap of 2026-11-10 it sits
  between `+` and Sum: `[ spacer * ][ + ][ ⏷ ][ Sum ][ ⋯ ]` / `[ ⋯ ][ Sum ][ ⏷ ][ + ][ spacer * ]`. Since 2026-12-25 there are
  nine columns and the places are `AgentMaster/SidePanelHeader.h`'s, hidden buttons included: §2w *The line*.)
  It moves grid columns only — which of the header's four columns is the star spacer, each button's `Grid.Column`, the
  menu's placement — never the header's children (appended `+ · Sum · ⋯`, so the UI Automation tree need not follow the
  screen: the e2e driver reads the line by position), every handler stays as built, and the filter box and the AI toggle,
  which span all four columns, do not move. Every write is
  change-gated, so a re-apply with an unchanged dock writes nothing; a failed write is logged
  (`[exc] _SidePanelApplyHeaderOrder`) and the next dock apply re-lays the line.
- **Built at every open** (`_SidePanelFillMoreMenu`, from the menu's `Opening`; the Agent Manager's lazy session menus'
  idiom): every text and check is read from the live settings then, so a change made in another window never leaves the
  menu stale, and nothing has to keep it in step. The submenu headers carry the current scope and order in their text,
  because the line no longer shows them. The handler reaches the menu through `sender` and the page through a weak
  reference: a menu that captured itself would never be freed.
- **Commands run one tick later** (`_SidePanelRunMenuCommand`, Normal priority): inside the Click the menu is still closing,
  and the collapse and the dock flip re-lay the header it is anchored to. Each command first re-checks the state its item
  was built for (the dock side, the `⌖` setting, an expanded panel; a scope or order already set does nothing), so a menu
  left open while another window changed a setting never inverts it. A failure is logged
  (`[exc] side panel more menu: <command>`; a fill that threw opens with the items built so far).
- **Placement:** below `⋯`, hanging from its OUTER edge — the left edges aligned docked left (`BottomEdgeAlignedLeft`), the
  right edges docked right (`BottomEdgeAlignedRight`) — so the menu spreads over the panel and never reaches past the
  window's edge (a flyout pushed off the window is slid or flipped by the framework, over the terminal). Set by
  `_SidePanelApplyHeaderOrder` with the dock, read at the next open; the build seeds the docked-right one.
- **The keyboard:** `⋯` is `IsTabStop` false like its siblings (a click never pulls focus out of the terminal by itself); the
  open menu holds the keyboard and hands it back as it closes — a hand-back, which keeps a card peek (§3). The "+"
  launcher card closes at the press on `⋯` (an outside press, §2e).
- **Tooltips:** `⋯` and every item wait `kSidePanelButtonTipDelay` (3 s), the panel buttons' rule (§1).
- **UI Automation** (E2E_TESTING.md §6.3): `⋯` is `am.side.more`, named "More options"; the items keep the ids of the buttons
  they replaced (`am.side.dock`, `am.side.scrollToTab`, `am.side.scope`, `am.side.sort`, `am.side.collapse` — ids are added,
  never renamed), the entries add `am.side.scope.<local|global>` and `am.side.sort.<active|recent|newest|oldest|alpha>`
  (the settings.json tokens), Settings is `am.side.settings` (2026-11-20) and Sessions… is `am.side.sessions` (2026-11-24;
  ⚠ not `am.side.sess`, the header's Sess toggle). The e2e driver
  (`e2e/amdriver/ui/sidepanel.py`) drives both header shapes — the menu when `am.side.more` exists, the 0.8.x buttons
  otherwise — and reads the line's order by screen position (`header_buttons`, `HEADER_ORDER`), since the tree order does
  not mirror; the flow is SP-10, its test `test_side_panel.py::test_more_menu_holds_the_header_controls`
  (`needs_fix("SP-F1")`: it checks the 2026-11-04 shape — the mirrored line in both docks, the menu's outer edge, the new
  item order — so a 2026-11-03 build fails it by design; since 2026-11-20 its list ends with Settings, SP-F5, so a build
  before that fails phase 2 too; since 2026-11-24 Sessions… stands right above Settings, SP-F7, so a build before that
  fails phase 2 as well; since 2026-12-25 it expects the eight buttons, the strip and ‹ › go to, SP-F8, and Keep awake, which
  the driver's list had left out since 2026-12-04). Settings itself is SP-19, Sessions… SP-20 (below) and the strip SP-25 (§2w).
- **Files:** `TerminalPage.AgentSidePanel.cpp` (the button, `_SidePanelFillMoreMenu`, `_SidePanelRunMenuCommand`,
  `_SidePanelApplyHeaderOrder`, `_SidePanelSetScope`, `_SidePanelSetSort`, the `kSidePanel*Glyph` symbols,
  `kSidePanelOrderChoices`; Settings: `_OpenAgentmasterSettingsInPlace`, `_ParkAgentmasterSettings`, the terminal column's focus
  guard in `_InitAgentSidePanel`, `SidePanelMenuIconGlyph`; Sessions…: `kSidePanelSessionsGlyph`, its item in
  `_SidePanelFillMoreMenu`, and the item it copies in `TerminalPage.AgentTabRow.cpp`'s `_TabRowMenuFill`; the page itself
  is `TerminalPage.AgentSessionsPage.cpp`'s `_ShowSessionsPage`), `TerminalPage.h` (`_sidePanelMoreBtn` replaced four button
  members on 2026-11-03, and `_sidePanelHeader` — the header grid, kept for the mirror — is new on 2026-11-04: TerminalPage
  layout changes, so the next build must purge), `AgentManagerContent.{h,Tree.cpp}` (`SetBoardSort`; Settings: the cog's
  move, `AgentManagerContent.Settings.cpp`), `TerminalPage.AgentEngine.cpp` (the park, in `_ApplyAgentTabSelection`).

**Check after the build** (a purged build: `TerminalPage.h`'s data members changed):
- Docked left the line reads `⋯ Sum +` from the window's left edge; docked right `+ Sum ⋯` against its right edge; both stay
  whole on a panel at its narrowest; `⋯`'s tip ("More options") opens after 3 s.
- `⋯` opens the menu below it, hanging from its outer edge (the left edges aligned docked left, the right edges docked
  right), inside the panel; the items read `⌖` · Card scope › · Card order › · a separator · Dock on the right / left ·
  Collapse · a separator · Sessions… · Settings; each item's symbol sits left of its text; the `⌖` item is checked while
  scroll-to-tab is on.
- Card scope ▸ GLOBAL: the count line reads `… across all windows` and the header text `Card scope: GLOBAL`; a new window
  still starts LOCAL.
- Card order ▸ NEWEST / OLDEST / A–Z: the cards re-sort at once, the Triage Board follows, settings.json `boardSort` changes,
  another window's list re-sorts (the broadcast); each order's tip says what it sorts by.
- Scroll to the selected tab: settings.json `sidePanelTabCardInView` (§2a) flips, every open window follows (its menu shows
  the check at the next open).
- Dock on the right: the panel moves, the line becomes `+ Sum ⋯` against the window's right edge, the item then reads
  "Dock on the left", the collapse symbol becomes `»`, and the menu now hangs from `⋯`'s right edge. Dock on the left
  mirrors it all back. A dock moved by another window's settings broadcast re-lays this window's line too.
- Collapse the side panel: the 20px strip; its chevron restores the panel.
- Esc closes the menu (and its submenu) without a change; no keystroke reaches the terminal; no
  `[exc] side panel more menu` line in hooks.log.

#### Sessions… (2026-11-24, NOT BUILT)

The user's request: "\"Sessions\" button in drop menu, please copy it to the side menu 3 dots menu, right above
Settings." The item is the tab row `▾` menu's **Sessions…** (`_TabRowMenuFill`; TAB_STRIP.md *Auto-hiding the tab row*),
copied right above Settings, below the separator the two share: like Settings, it is about the app, not the panel.

- **Copied whole**, so the three ways to the browser outside the Agent Manager page — the `▾` menu, the `+` launcher's
  footer and this one — read and act as one: the words `Sessions…`; the icon, the icon font's History (U+E81C, the `▾`
  item's and the footer's glyph: `kSidePanelSessionsGlyph`, drawn by `SidePanelMenuIconGlyph` like Settings' cog); the
  tip's sentence word for word ("Open the Sessions browser: every Claude Code session on disk, to resume or fork a closed
  one."); and the action, `_ShowSessionsPage`. ⚠ Change both items together (the `▾` item's comment says so too).
- **Its own** are only what this menu asks of every item: the id `am.side.sessions`, a titled tip ("Sessions") that waits
  the panel's 3 s (`kSidePanelButtonTipDelay`), and the one-tick defer (`_SidePanelRunMenuCommand(L"sessions", …)`; a
  failure logs `[exc] side panel more menu: sessions`). It keeps no state: the item is the same at every open.
- **What it opens:** the Sessions browser (SESSIONS.md), one per window, a `Root` child above `ContentArea` — so it covers
  the side panel and the terminal and leaves the tab row showing — from a tab and from the Agent Manager page alike. Over a
  tab, the tab stays selected under it (Home not lit, the window title the tab's), and its Back returns to the tab ("Close
  the Sessions browser and return to the tab you came from"). The page's own rules hold, unchanged: it builds and shows one
  tick after the call (the page-open crash class) and puts the keyboard in its search box; every tab switch collapses it,
  and, still logically open, it comes back the next time the Agent Manager page shows (`_DismissAgentPageOverlays` /
  `_RestoreAgentPageOverlays`).
- **The keyboard:** two hops — the menu's command tick, then the page's own deferred show — so the search box takes the
  keyboard only after the closing menu has handed the focus back (a menu returns the focus as it closes, right after the
  item's Click).
- **Not Sess:** the header's **Sess** toggle (§2r, `am.side.sess`) lists the closed sessions below the cards, inside the
  panel; this item opens the full-window page, with its search, filters and Resume here / Fork here.
- **Tests:** flow SP-20, `test_side_panel.py::test_more_menu_sessions_opens_the_browser` (`needs_fix("SP-F7")`; written
  2026-11-24, never run), and SP-10's item list (the driver's `MORE_ITEM_ORDER`).

**Check after the build:** `⋯` shows Sessions… right above Settings, the History clock left of its words, its tip after
3 s; from a tab it opens the Sessions browser over the window, the tab still selected and the keyboard in its search box (a
typed letter filters the rows); Back returns to the tab; from the Agent Manager page it opens over the page, as the
toolbar's "Sessions" does; no `[exc] side panel more menu: sessions` line in hooks.log.

#### Settings over the tab (2026-11-20; in production 0.8.0.18, where it never opened; fixed, and the `▾` menu and the launcher joined it, 2026-11-26, NOT BUILT)

The user's requests: "In sidemenu 3 dots, put last a Settings with cog icon like in agent manager tab. this will open
settings in the tab we are at" (2026-11-20), then "settings in sidemenu's menu just doesn't work. also the V at the top bar
(next to +) settings sends user to the agent manager page and it should not. In both cases have settings open in-place
page like it does in agent manager page" (2026-11-26). Every way to Agentmaster's settings outside the Agent Manager page's
own `⚙` now opens them IN PLACE, through one seam, `TerminalPage::_OpenAgentmasterSettingsInPlace(origin)`:

| Way | Item | Origin in the logs |
|---|---|---|
| the side panel's `⋯` menu | **Settings** (`am.side.settings`) | `side panel` |
| the tab row's `▾` menu | **Agentmaster settings** (`am.strip.menu.settings`, `TerminalPage.AgentTabRow.cpp`) | `tab row menu` |
| the `+` launcher card's footer | **Agentmaster settings** (`am.launcher.settings`) | `launcher` |

None of them switches what is on screen any more: on a tab the card opens over the tab, on the Agent Manager page it is
the page's own cog. Before 2026-11-26 the `▾` menu's and the launcher's items showed the Agent Manager page first and
opened its cog there.

##### Why it never opened in 0.8.0.18

Production 0.8.0.18 (built from 911912c7f on 2026-11-23) holds the 2026-11-20 code, and every `⋯ ▸ Settings` over a tab
logged, in `~\.agentmaster\hooks.log`:

```
[exc] ShowSettingsOverlayIn: the cog could not be shown over the window: swallowed winrt::hresult_error hr=0x800F1000 msg="Element is already the child of another element." tid=0x72B0 (no crash)
[nav] sidepanel settings open over the tab
```

(06:59:26 and 08:44:47 on 2026-11-26; the `[nav]` line follows the failure because the open contains it). The throw site,
symbolized against that build's `TerminalApp.pdb` (`tools/diasym.exe`), is the `Append` in
`AgentManagerContent::_MoveSettingsLayer`, called by `ShowSettingsOverlayIn` from `_SidePanelOpenSettings`.

**The cause:** the move asked `VisualTreeHelper::GetParent` which panel held the layer, took it out of that panel, then
appended it to `ContentArea`. In system XAML, `GetParent` (and `FrameworkElement::Parent`) answer NULL for an element whose
ancestors are out of the live tree, although the element is still in its panel's `Children`. The layer's home, the page's
`_root`, is out of the live tree whenever a tab is on screen, which is the only time the cog moves over a tab. So nothing
was removed, and the append of a still-parented element threw. `tools/xaml-offtree-parent-probe/` reproduces it in a hidden
XAML island: GetParent is null after the page is swapped out (and on a page never shown), `root.Children` still holds the
layer, and the move fails with the same 0x800F1000. The move works only while the page is on screen.

On the way back the move was right: the window's content area is always live, so `GetParent` names it there.
`ShowSettingsOverlayIn`'s catch put the cog back on the hidden page, so the click seemed to do nothing. The cog's
"Specify a model" prompt failed the same way over a tab (`_PlaceSpecifyModelLayer`, contained by `_PromptForModel`).

**The fix:** `_MoveSettingsLayer` (no longer static) takes the layer out of `_root` through `_root.Children()` first, and
asks the visual tree only when `_root` does not hold it (the window's live panel, on the way home). The 2026-11-20
check was a `cl /Zs` compile only (below), which cannot see this runtime behavior, and the e2e test SP-19 was never run.

```
┌ tab row (stays live) ──────────────────────────────────────────────────────┐
├────────────────────────────────────────────────────────────────────────────┤
│░░░░░░░░░░░░░░░ the dim: the side panel, the splitter, the terminal ░░░░░░░░░│
│░░┌ the description panel ┐ ┌ Agentmaster Settings (920 DIP) ───────────┐░░░│
│░░│ (the hovered control) │ │ [Sessions] Presets  Prompt Queue Runner … │░░░│  ← the keyboard on the first top tab
│░░└───────────────────────┘ │  …                                        │░░░│
│░░░░░░░░░░░░░░░░░░░░░░░░░░░░│                    [Reset] [Cancel] [Save]│░░░│
│░░░░░░░░░░░░░░░░░░░░░░░░░░░░└───────────────────────────────────────────┘░░░│
└────────────────────────────────────────────────────────────────────────────┘
```

- **It is THE cog, moved — never a copy** (one per window: AgentManagerContent owns it, with every control of its ten
  tabs and their state). `AgentManagerContent::ShowSettingsOverlayIn(ContentArea(), closed)` moves its overlay layer out of the page's
  `_root` into the window's `ContentArea` as its LAST child; the layer's own `Row 0 / RowSpan 99 / ColumnSpan 99` make it span
  the area's three columns, so it dims the terminal, the splitter and the side panel (its collapsed card included) and its
  920-DIP card centers in the window — where the card and its description panel (140 DIP left of it) fit better than on the
  page, whose column the side panel narrows. The tab row stays live: the tab stays selected, `_managerPageVisible` stays
  false, and the window title stays the tab's.
- **On the Agent Manager page** each of the three opens the page's own cog in place, exactly as its `⚙` does
  (`ShowSettingsOverlay`) — or does nothing when it is open already, so the user's unsaved edits are never refilled.
- **Over the Sessions browser** (2026-11-26): the browser is a `Root` child laid over rows 1-2, ABOVE `ContentArea`, so a
  cog opened in place under it would be unseen yet take the keyboard. The `▾` menu (the tab row stays live) and the launcher
  card (a popup) both reach the seam while it shows; `⋯` cannot, the browser covers the panel. The newest request wins: the
  browser closes as its Back closes it (`_HideSessionsPage`, `[nav] sessions-page close (agentmaster-settings from the …)`;
  its search, rows and selection stay in memory for its next open), and the settings open over what it covered — the tab,
  or the page. The focus capture then skips the browser (a box in a page about to collapse is no place to go back to).
  Before 2026-11-26 the `▾` menu's and the launcher's switch to the page brought a logically open browser back over the
  page (`_RestoreAgentPageOverlays`), and the cog opened under it.
- **No side panel, no card over a tab:** the terminal column's focus guard (below) is registered by `_InitAgentSidePanel`.
  In a window whose panel never got built (its build failed, logged there), the seam falls back to what the `▾` menu and the
  launcher did before: it shows the page, then its cog (`[nav] agentmaster-settings on the agent manager page (from the …;
  no side panel, so not over the tab)`). Never in practice: every window with a fleet builds the panel.
- **A fresh open fills every control from the settings** (`_ShowSettings`: the first top tab, the silent update check). A
  cog left OPEN on the page — the user left the page with it open, or a tab switch parked it (below) — moves over with its
  unsaved edits and is NOT refilled.
- **The keyboard** (TCM-K2's class: a keystroke that reaches the terminal under the card goes to claude — an Esc interrupts
  a running turn, Enter submits its draft):
  - **into the card at the open** — its active top tab's button, one dispatcher tick after the open
    (`_QueueSettingsKeyboardIn`); where it was is captured first (`AgentCaptureFocusReturn`), one tick after the click that
    asked, once the asking menu or card handed the focus back:
    - after `⋯`: normally the terminal (`⋯` is `IsTabStop` false, and its menu hands the focus back to it);
    - after `▾`: the `▾` button, which the click focused and its menu hands back to. It lies inside the tab strip
      (`TabView.TabStripFooter`), so the capture answers "the current tab", its terminal;
    - after the launcher: the terminal. The card's close (`_SidePanelCloseLaunchCard`) queues the keyboard's return to the
      current tab at LOW priority when the card held it. The footer queues the seam at Low too, after that return (one
      priority runs in queue order), so the capture sees the terminal;
  - **kept out of the terminal while the card shows** — the terminal column's FOCUS GUARD (a `GettingFocus` handler on
    `TabContent`, handledEventsToo, registered in `_InitAgentSidePanel`): every focus arrival in the column goes into the
    card instead (`AgentManagerContent::SettingsOverWindowFocusTarget`, null — the guard off — whenever the card is not on
    screen over the window, so it can never trap the keyboard behind a card nobody sees). It catches what hands the focus
    to "the current tab" on its own: a tab switch's `_UpdatedSelectedTab`, the command palette or the card's own "Specify a
    model" prompt closing, the Sessions page closing over the card;
  - **Tab and Shift+Tab cycle inside the card** (`TabFocusNavigation = Cycle` on the card — on the page too), so they never
    walk out into what the dim covers;
  - **back where it was at the close** — Save, Cancel or a click on the dim (`_HideSettings`): the stay ends (the guard
    off) and the card collapses, then the window's `closed` callback gives the keyboard back when the card still held it
    (`_ReturnKeyboardAfterPanel`: the terminal it came from, else the current tab; a `[focus] Agentmaster settings over the
    tab closed: …` line in hooks.log).
  - **Esc does nothing in the card** (as on the page: the cog has no Esc handling), and reaches nothing behind it.
- **A change of what is on screen parks it** (`_ApplyAgentTabSelection` → `_ParkAgentmasterSettings` →
  `AgentManagerContent::ParkSettingsOverlay`): a tab switch, a closed tab's successor, Home / the Agent Manager page shown,
  a Deactivate that shows the page — the card goes back onto the Agent Manager page STILL OPEN with its unsaved edits (never
  a Cancel: what was typed is never lost to a Ctrl+Tab; never a Save: a half-edited form is not committed by a switch).
  On the page it shows over the page at once; from a tab, the page shows it whenever the user comes back to it, and any of
  the three ways brings it over a tab again, edits and all. When the card held the keyboard as it moved (the guard kept the
  switch's own focus move out of the terminal), the keyboard goes to what is on screen now (`_FocusCurrentTab`; `[focus]
  Agentmaster settings parked: …`). A request while the card is already over the tab (the `▾` menu and the launcher stay
  reachable above its dim) only gives the keyboard back to the card. The Sessions page does NOT park it: it opens OVER the
  card (a Root child above `ContentArea`), the card waits under it, and the guard keeps the keyboard out of the terminal when
  the page closes.
- **Where the layer lives:** while it is over the window, `_settingsForeignHost` (a weak reference to `ContentArea`) and
  `_settingsForeignClosed` (the window's callback) say so — a close or a park clears both FIRST, before the keyboard moves.
  A closed card STAYS in `ContentArea`, collapsed: moving it at its own close would take it out of the tree inside its own
  Save / Cancel Click or its dim's Tapped (the tree-change-in-a-pointer-handler class). The next open moves it:
  `ShowSettingsOverlayIn` to the window's area, `_ShowSettings` (the page's `⚙`, `ShowSettingsOverlay`) back into `_root` —
  inserted right BELOW the "Claude not detected" gate and the "Specify a model" prompt (`_ReturnSettingsLayersHome`), its
  place since `_BuildLayout`, so those two still open over it. Every move is `_MoveSettingsLayer`'s, and it finds the panel
  that holds a layer through `_root.Children()` FIRST and the visual tree only after: the tree cannot name `_root` while it
  is off the live tree (*Why it never opened in 0.8.0.18*), and the window's area, where the layer sits on its way home, is
  always live.
- **What the card opens follows it** (the page's `_root` is out of the live tree while a tab shows; an element there has no
  `XamlRoot` when the page was never shown, and keeps a stale one when it was shown and then swapped out — the 2026-11-26
  probe's stage 2b — so neither is a window to open anything in):
  - its confirms (`_Confirm` / `_ConfirmChoice`: "Uninstall Agentmaster?", "Enable nightly updates?", the handover
    definitions' Reinstall) take the card's `XamlRoot` (`_DialogXamlRoot`); their bare `catch (...)` now logs (Rule #18);
  - its "Specify a model" prompt (the Commands tab's successor-model "Specify…") opens in the window's area OVER the card
    (`_PlaceSpecifyModelLayer`), and when it closes with the keyboard in it, the keyboard goes back into the card
    (`_HideSpecifyModel`) — without it the focus manager could drop the keyboard on the side panel or the tab strip;
  - the Tabs & Overlay tab's opacity slider measures its drag against its own track, not `_root`.
- **Logs** (2026-11-26; the origin is `side panel`, `tab row menu` or `launcher`): `[nav] agentmaster-settings open over the
  tab (from the <origin>)` / `closed over the tab (opened from the <origin>)` / `on the agent manager page (from the
  <origin>)` / `parked on the agent manager page, still open (<why>)`, and `[nav] sessions-page close (agentmaster-settings
  from the <origin>)` when the browser made way; the `[focus]` lines above; failures `[exc] side panel more menu: settings`,
  `tab row menu command: tab row menu: agentmaster settings`, `launcher: agentmaster settings in place`,
  `ShowSettingsOverlayIn: …`, `ParkSettingsOverlay: …`, `agentmaster settings over the tab: the terminal column's focus
  guard`. Before 2026-11-26 (0.8.0.18) the `[nav]` lines read `sidepanel settings …`.
- **Purge:** AgentManagerContent gained two data members (`_settingsForeignHost`, `_settingsForeignClosed`) on 2026-11-20:
  a build of the 2026-11-26 fix must purge anyway (several commits before it owe one). The fix itself adds no data member
  (it renames two TerminalPage members and makes `_MoveSettingsLayer` an instance member).
- **Verified without a build:** 2026-11-20, `cl /Zs` of the 4 changed units and 10 more that include the two changed headers
  against the release worktree's PCH (`Q:\tmp\am-release-wt`, ad89700e3), and 5 planted errors, each failing at its line.
  A compile check, it could not see the runtime failure above. 2026-11-26: `tools/xaml-offtree-parent-probe` proves the
  XAML behavior and the fixed move in a live island. The 4 changed units were `/Zs`-checked in two shadows (HEAD, and HEAD
  with the change) against that worktree's projection and a PCH rebuilt into scratch: no diagnostic in either, and one
  planted unknown member per unit failed with C2039 at its line. The e2e test (SP-19, `needs_fix("SP-F5")`) is still never
  run.

**Check after the build** (a purged build):
- `⋯` ends with a separator and **Settings**, its icon the Agent Manager's `⚙` (the same cog, not a text symbol); its tip
  waits 3 s.
- On a Claude tab: ⋯ ▸ Settings shows the card centered in the window, everything below the tab row dimmed (the side panel
  too); the tab stays selected, the window title stays the tab's, the Home button does not light.
- The keyboard is on the card's first top tab: typing does nothing, Esc does nothing, and a running turn goes on (nothing
  reaches claude); Tab cycles inside the card.
- Hover a control: its description shows in the panel left of the card.
- Commands tab ▸ a successor model's "Specify…": the prompt opens OVER the card; Esc / Cancel closes it and the keyboard is
  back in the card.
- About ▸ Uninstall (Cancel at the confirm) / Claude ▸ the handover definitions' Reinstall: the confirm shows.
- Tabs & Overlay ▸ drag both opacity dots: they move under the pointer.
- Cancel, Save, a click on the dim: the card goes, the tab is still on screen, the keyboard back in its terminal (type a
  letter: it lands in Claude's box); Save applied the change.
- With the card open: click another tab → the card goes, that tab's terminal has the keyboard; Home → the card is there over
  the page, the edits kept; ⋯ ▸ Settings there changes nothing; Cancel.
- Open it over a tab, then ▾ ▸ Sessions…: the Sessions page opens over it; close the page → the card is back over the tab,
  the keyboard in the card, not the terminal.
- On the Agent Manager page: ⋯ ▸ Settings opens the page's own cog (the side panel undimmed), exactly as `⚙`.
- 2026-11-26 — the same, from the tab row: on a Claude tab, `▾` ▸ Agentmaster settings opens the card over the tab (Home
  does not light, the tab stays selected); Cancel → the keyboard back in the tab's terminal. On the Agent Manager page it
  opens the page's own cog.
- From the launcher: the strip's `+` ▸ the footer's Agentmaster settings → the card closes and the settings card opens over
  the tab; Cancel → the keyboard in the terminal.
- With the card open over a tab, `▾` ▸ Agentmaster settings again: still one card, the keyboard in it.
- Over the Sessions browser (opened from a tab with `▾` ▸ Sessions…): `▾` ▸ Agentmaster settings closes the browser and
  shows the card over the tab; Cancel → the tab's terminal. The same from the Agent Manager page's Sessions: the page's
  cog shows, the browser gone.
- Commands ▸ a successor model's "Specify…" over a tab (the prompt's own path through `_MoveSettingsLayer`): it opens over
  the card.
- No `[exc]` line for any of it in hooks.log — above all no `ShowSettingsOverlayIn: … Element is already the child of
  another element.`

### 2j. Pin to Top — a card's right-click pins it at the top of the list (2026-11-06, NOT BUILT yet)

The user's request: "Add to side menu cards, a pin option where top-right of their title colored bar gets a pinned icon
when you pin and they appear. pinning puts on top and repinning will bring a tab to the top again. pinning can only
happen through right click. put pin below Jump to tab". Their answers the same day to the two design questions (asked
with mockups of the card):

| Question | Answer |
|---|---|
| How it relates to Telegram's `/pin` (MESSAGING.md §5.3: a pinned session is held in Waiting-for-you and never goes Idle) | **Separate: order only.** It moves the card and draws the pushpin; the session's state is untouched. Neither pin sets, reads or shows the other. |
| The icon | **The outline pushpin**: Segoe Fluent Icons' Pin glyph (U+E718), in the title's own ink |

```
┌──────────────────────────────────────────┐
│ Release notes for 0.8.2                 ⚲│  ← a pinned card: the pushpin at the band's right end
│ ● Running  created 2h, active 4s ago     │
├──────────────────────────────────────────┤
│ Fix the flaky login…           ▮▮▮▮+2   ⚲│  ← tagged and pinned: [ title * ][ ribbons ][ pushpin ]
│ ● Waiting  created 4d1h, active 2m4s ago │
├──────────────────────────────────────────┤
│ kvnode compaction bench                  │  ← the unpinned cards follow, in the chosen order
└──────────────────────────────────────────┘
   (⚲ stands for the icon font's pushpin; the cards' margins are left out)
```

- **The menu, and only the menu.** Right under **Jump to Tab**: **Pin to Top** on every live card — on a pinned card it
  is the user's "repinning will bring a tab to the top again" — and **Unpin** under it on a pinned card only. Nothing
  else pins or unpins: the pushpin is not a button (`IsHitTestVisible(false)`; a press on it selects the card like any
  press on the band). The items are the side panel's own, appended by the shared session menu's new host hook
  (`AgentManagerContent::BuildSessionMenuFor`'s `afterJumpToTab`, a `SessionMenuHostItems`; the board card, the tree row
  and the card's `⋯` button pass none) and filled at every open from the session as it is then
  (`_SidePanelAppendPinItems`, one lean `GetWithoutQueue`); a session closed since its card was drawn gets neither. Each
  runs one tick after its click (`_SidePanelRunMenuCommand`: the menu is still closing inside the Click). Their icons are
  the band's glyphs (Pin, and Unpin U+E77A); their tips use the menu's default delay, like Jump to Tab's.
- **The order** (`_SidePanelRebuildCards`): the pinned cards first, the NEWEST pin on top, then every other card in the
  board's shared order (§2) — `CompareSidePanelPins` before `SortKeyLess` in the one `std::stable_sort`, a lexicographic
  pairing that keeps the comparator a strict weak ordering; pins of one stamp keep the board's order. The scope and the
  filter apply first: a pinned card the filter hides stays hidden, and a LOCAL list shows this window's pins only. The
  Triage Board, the tree and the AI search's result list keep their own orders.
- **The stamp** — `SessionInfo::sidePanelPinnedAtUnixMs`, system-clock ms, 0 = not pinned (only a positive value is a pin,
  `IsSidePanelPinStamp`). A pin (or a pin again) takes `NextSidePanelPinStamp(now, the newest pin of every live
  session)`: the clock, but always past the newest pin, so the card is the top one at once in every window's GLOBAL list
  too, even after the clock stepped back or for two pins in one millisecond. Written through `SessionRegistry::Update`
  (`_SidePanelSetPinned`), so every window's panel re-sorts from its registry drain and sessions.json saves it; this
  window's list updates at once, past the drain's 500 ms throttle (the tag edit's way, `_SidePanelNoteTagsChanged`).
  An unpin writes 0. One `[nav] sidepanel pin-to-top <sid8>` / `[nav] sidepanel unpin <sid8>` line.
- **The list shows where the card went.** A pin from the session cards owes the list a reveal of the card at its new
  place, the top — a debt paid by §2a's tick, but a FORCED one (`_sidePanelRevealForced`) that is paid whatever the ⌖
  setting says, because it answers the user's own pin. The tick runs after the update, realizes the top rows when they
  had no cards (§2f) and jumps without the scroll animation, by the smallest way: it is not a tab change's scroll (§2x), and
  nothing lights up. A tab selection's own scroll or a card click replaces or
  drops it; ⌖ turning off (here or by a broadcast) keeps it. An unpin owes no scroll: the card drops back into the order
  while the user looks at the pins.
- **The band** (`_SidePanelApplyCardPin`, beside `_SidePanelApplyCardTags`): `[ title * ][ tag strip Auto ][ pushpin
  Auto ]`. The grid exists while the card is tagged OR pinned (`_SidePanelEnsureBandGrid`); when neither is left the band
  is the title alone again (`_SidePanelReleaseBandGridIfBare`) — an untagged pinned card keeps the grid for its pushpin,
  and an unpinned tagged one keeps it for its ribbons. The pushpin is a 10 DIP `FontIcon` ("Segoe Fluent Icons, Segoe
  MDL2 Assets": the MDL2 font has the same code points, for a Windows 10 without the Fluent font), vertically centered
  on the title's line, 5 DIP from the ribbons or the title's ellipsis, in the title's WCAG-picked ink (like the `+N`), so
  it reads on every folder color — where a colored emoji melts into a band of its own color. It never makes the band
  taller (the stride stays, §2f), and the band stays CHILDLESS (the grid sits beside it in the band area).
- **Words**: the card's tooltip adds `pinned to the top of this list (right-click ▸ Unpin)`; the title's item status
  adds `pinned to the top` (`kAgentStatusPinnedToTop`, AgentAutomation.h — not a bare "pinned", which the AI search's tab
  facts use for the never-idle pin).
- **The AI search's results** (§2h): a result card of an OPEN pinned session wears the pushpin too (the same skeleton and
  band code; a closed session keeps its stamp but has no card in the list a pin orders, so its card shows none), and its
  menu has the same two items. A pin made there owes no scroll — the cards list is behind the AI view — and the result
  cards are refreshed at once to show the pushpin; the hidden list catches up when the view closes.
- **Lifetime.** In sessions.json (`"sidePanelPinnedAtUnixMs"`, omitted while 0, so an untouched file is byte-unchanged; a
  zero, negative, string or null value reads as not pinned). Not on the older-writer repair's volatile list (PERSISTENCE.md
  §17): only the user's Unpin clears it. Kept while the session is closed — a resumed session comes back pinned. A
  restore, a resume and a restore-fresh keep it (the launch seams copy the saved record whole), and a Restart and a
  Deactivate keep it (they edit the record in place). When ONE tab
  switches conversation — a `/clear`, a `/resume`, a `/handover-here` successor, all through the re-home in
  `_BindClaudeSessionToTab` — the successor takes the pin (the newer of its own and the replaced one's,
  `SidePanelPinAfterRehome`; `[rehome] <id> keeps the side panel pin of <old>` in hooks.log) and the archived conversation
  gives it up, so resuming it later brings back no second pinned card: the user pinned the tab's card, not a conversation
  id. A fork, a `/handover` successor in a new tab and a new session start unpinned.
- **Cost:** one comparison of two integers per sort step, one lean read per menu open, one lean snapshot per pin click;
  the pushpin is built on its card's first pinned apply and dropped on unpin, nothing else is added to a card.
- **Tested** (no build): `TestSidePanelPins` (`tests_sidepanel.cpp`, 38 checks) — which stamps are pins, the comparison,
  a list sorted like the panel's with a pin again of the bottom pin on a stepped-back clock and an unpin, the
  comparator's strict weak ordering over seeded random rows, the stamp's edges (a burst of 1,000 pins in one millisecond,
  never below 1, no overflow), the re-home carry, the sessions.json key apart from the never-idle `pinned` (hand-edited
  values included), and the registry's lean copies; the whole m5 harness passes but for the 3 known taskbar-badge
  checks. `cl /Zs` (syntax and types, no objects) with the recorded lines of the 2026-11-06 Release worktree build
  (Q:\tmp\am-release-wt at f93329856: its PCH and generated projection; K:'s sources): all 17 agentmaster-cli units pass
  at their `/W4 /WX`; of the 121 TerminalAppLib units 114 pass, and 7 fail on that setup alone — a relative include of an
  upstream header (`../../inc/til/string.h`, `../inc/cppwinrt_utils.h`) reaches K:'s copy while the PCH holds the
  worktree's, so `#pragma once` sees two files (C2011 / C2084 / C2995 redefinitions). Five of them reach no changed header
  (the three palette units' whole include closure is byte-identical to f93329856, which built them); the two that do,
  `TabManagement.cpp` and `TerminalPage.cpp`, pass from an overlay copy of K:'s headers whose `../` includes point at
  the worktree's copies. Negative controls: an unknown name planted in `_SidePanelSetPinned` and one in
  `_SidePanelApplyCardPin` failed at exactly those lines, and one planted in the overlay's `TerminalPage.h` failed
  `TabManagement.cpp` at exactly that line. The e2e test `test_side_panel.py::test_pin_to_top` (flows/02 SP-11 phases 1–5, `needs_fix("SP-F2")`)
  is written and collects, never run (it needs a build).
- **Check after the build** (a PURGED build: `SessionModels.h`, `TerminalPage.h` and `AgentManagerContent.h` changed):
  - Right-click a card: **Pin to Top** sits right under Jump to Tab; Pin it: it moves to the top of the list, a pushpin
    at its band's right end (right of any ribbons), in dark ink on a light band and light ink on a dark one; the band is
    no taller. With the list scrolled down, the list jumps to the top to show it, ⌖ on or off.
  - Pin a second card: it goes above the first. Right-click the lower pinned card: **Pin to Top** and **Unpin**; Pin to
    Top brings it back above the other one; Unpin drops it back into the order and takes the pushpin away, without a
    scroll. Untag / tag a pinned card: the pushpin stays at the band's end.
  - The board card, the tree row and the board card's `⋯` menu have no pin items; a click on the pushpin selects the
    card; the card's tooltip says it is pinned.
  - Another window with its list on GLOBAL re-sorts within ~2.5 s (its registry drain, or the periodic tick when the
    drain's 500 ms throttle folded it there); settings.json is untouched, sessions.json has the
    stamp; after a restart the pinned cards are still on top. `/clear` in a pinned tab: its card stays pinned at the same
    place. A Telegram `/pin` neither moves nor marks the card, and a card pin never holds a session in Waiting-for-you.
  - The AI view: a pinned open session's result card wears the pushpin; Pin to Top from a result card shows the pushpin
    at once, and AI off shows the card at the top of the list.
  - No `[exc] _SidePanelSetPinned`, `[exc] session menu: the host's items under Jump to Tab` or `[sidepanel] … out of
    step` line in hooks.log.

### 2k. Open New Session Here and Fork session open next to the card's tab (2026-11-07) — through their dialogs (2026-12-25, NOT BUILT yet)

The user's rule: "When user right-click a sidemenu card and fork or open new, then the new tab must be created next to the
card's tab we right-clicked (and that tab's window obviously)". Before, a card menu's **Open New Session Here** and
**Fork session** went through the Agent Manager content's own handlers, which open the new tab at the END of the strip of
the window the user clicked in — for a GLOBAL list's card of another window's session, in the wrong window too. The WT tab
menu's own two items always placed the new tab right after the clicked tab (`TabViewIndex() + 1`); the card now does the
same, in the window that hosts the card's tab.

```
 window B's strip, before:   [ t1 ][ t2 (the card's session) ][ t3 ]
 a card menu's Fork session  [ t1 ][ t2 ][ t2 (fork) ][ t3 ]          ← right after t2, in window B, whichever window's
 or Open New Session Here    [ t1 ][ t2 ][ <folder>  ][ t3 ]            side panel the card was right-clicked in
```

- **The dialog opens where the user clicked, the tab where the card's tab is** (`_SidePanelLaunchNextToTab`; since 2026-12-25 the
  two lines are plain items ending in "…", AI_TITLES.md §14): the line only names the place (`LaunchPlace`: beside this session's
  tab), and the slot is looked up when the user LAUNCHES (`_LaunchSlotFor`), because the dialog can stand open while tabs move,
  close or leave for another window. This window hosts the card's tab then → right after it here (`_tabs.IndexOf(tab) + 1`).
  Another window hosts it → the whole answer (folder, model, title, message, a fork's choice: `DialogLaunch`, SessionOpening.h,
  as one string) goes there through the session-action fan-out (`_HandLaunchToHostingWindow` → `RequestSessionActionInWindows`,
  the words `sidepanel-new-session-next` / `sidepanel-fork-next`; `_RemoteSessionAction` → `_SidePanelLaunchNextToTabHere`), and
  that window comes to the FRONT (the session menu's cross-window Close recipe: restore, foreground, `SwitchToThisWindow`) and
  opens it right after the tab. No window hosts a tab of it — a live session adopted from a claude that no window has bound to
  its own ConPTY (no stdin injector), or one closed since the menu opened — → the old behavior: this window, at the end of the
  strip. A live MANAGED session always has a tab somewhere (a Close archives the record, a closing window archives its
  sessions), so the fan-out is used only when some window can answer; a tab that leaves every window during that hop (closed,
  mid tear-out) opens nothing. ⚠ A fork is handed over only beside its OWN source: the launcher card can be open on one
  session's folder while the user types another's id into it and forks that.
- **What opens:** a new session in the card session's EFFECTIVE working directory (the folder the menu's "Here" names; the card's
  box can still change it), or a fork through the fork dialog, which also asks about a turn the source is in the middle of
  (HOOKS.md *Interrupted turns*, `_ForkAskingAboutRunningTurn`, origin `side-panel`). A Codex card's **Open New Codex Session
  Here** and **Fork session** act at once. With the Agent Manager page on screen in the window that opens it, the new tab still
  opens behind the page and the page selects it (`_LaunchFromManagerPage`, MGR-K1); over a tab it opens in front.
- **How the card takes them over:** the shared session menu's host (`AgentManagerContent::SessionMenuHost`, §2j's hook
  grown into a struct) has two more optional members, `openNewSessionHere` and `forkSession`; when set, the menu's items
  call them instead of the content's `_openNewSessionHandler` / `_codexLaunchHandler` / `_forkManagedSessionHandler` — after the
  menu's one-tick defer and, for Claude, its claude.exe gate. The session cards and the AI search's result cards of OPEN
  sessions set both (a closed result's own menu, Fork here… / Open New Session Here…, has no tab to sit next to: this window, the
  end of the strip). The Triage Board card, its ⋯ button and the Explorer tree row pass no host: the same dialogs, the new tab at
  the end of the strip.
- **Log:** `[nav] sidepanel new-session|fork next to <sid8>` (the line), then the dialog's own lines (AI_TITLES.md §14e), then
  `[nav] new-session|fork next to <sid8> (side-panel) -> handed to the window that hosts its tab` and, there, `[nav]
  sidepanel-remote … (answered in another window)`; then the spawn / fork seams' own lines.
- **Tested** (no build): `cl /Zs` against the 2026-11-06 Release worktree build (§2j's recipe) of the six units that
  changed or call the menu (`TerminalPage.AgentSidePanel.cpp`, `.AgentMessaging.cpp`, `.AgentEngine.cpp`,
  `AgentManagerContent.Tree.cpp`, `.Board.cpp`, `AgentManagerContent.cpp`): all pass; six undeclared names planted in the new
  branches (the fork, the Here half, the no-tab fallback, both overrides' calls, the hosting window's dispatch) failed at
  exactly their lines. The e2e test `test_side_panel.py::test_card_menu_opens_next_to_its_tab`
  (flows/02 SP-12 phases 1–2, `needs_fix("SP-F3")`) is written, never run (it needs a build).
- **Check after the build** (a PURGED build: `TerminalPage.h` and `AgentManagerContent.h` changed):
  - Three tabs in one window, right-click the MIDDLE tab's card: **Open New Session Here…** and Launch open the new tab
    right after it (not at the strip's end), in front; **Fork session…** and Fork the same, the fork question in the dialog for a
    session in the middle of a turn.
  - The card list on GLOBAL in window A, right-click a card of window B's session: the dialog opens in window A; its launch
    brings window B to the front with the new tab (or the fork) right after that session's tab; window A's strip is unchanged.
  - On the Agent Manager page: the new tab opens behind the page right after the card's tab, and the page selects it.
  - A Codex card's **Open New Codex Session Here** and **Fork session** open next to its tab too.
  - The Triage Board card's and the tree row's **Open New Session Here** / **Fork session** still open at the end of the
    strip of the window they were used in.
  - No `[exc] _SidePanelLaunchNextToTab` line in hooks.log.

### 2l. The filters — the funnel, its panel, By Folder and the chips row (2026-11-08; in dev 0.0.1.44 and production 0.8.0.12) — By Folder's hover submenu (2026-11-10, NOT BUILT yet) — Pause filter, Resume filter and a chip's click (2026-11-12, NOT BUILT yet) — the card's Filter menu (2026-11-12, NOT BUILT yet) — the Folder line's own click and the tab menu's Filter (2026-11-14, NOT BUILT yet) — a pick from a card's or a tab's Filter menu ADDS to the filter (2026-11-28, NOT BUILT yet) — NOT: leave out, a ⊘ beside each row (2026-12-05, NOT BUILT yet) — Closed tabs, By State's seventh row (2026-12-24, NOT BUILT yet) — By Queue, a section about the Prompt Queue (2026-12-25, NOT BUILT yet)

The user's request: "In sidemenu, we need to introduce ability to filter, Filter by folder and even have like the +, but a
button for FILTER and in it have menu appear on click and then By Folder -> <the picker of +>. The row below the filter with
N sessions across all window, shall be replaced by a row only shown when filter is on and in that row we show what we filter
based on. Add other filterables." Their answers the same day to the four design questions (asked with mockups):

| Question | Answer |
|---|---|
| How By Folder reaches "the picker of +" | **By Folder… opens the + card** — the launcher's own box and drop-down, with Filter in Launch's place and a section of the folders the sessions work in |
| Which sessions a folder keeps | **The folder and its subfolders** — "And have some way to get Exactly that folder if user choses": the card's **Include subfolders** check box, checked at every open |
| The other filters | **By State** ("Multiselect enabled, menu shouldnt close on clicking"), **By Tag**, **the four flags** (the same words), **Active within** — not By Kind, not By Branch |
| The row under the filter box | **The count + a chip per filter + Clear**, kept per window |

Docked left, the line as it was then (docked right it mirrors; the funnel was the innermost until the user's swap of
2026-11-10, *The header's swap and one icon size* below; §2w has today's line and its Search button, which hides the box and
both lines under it while the filters keep filtering):

```
 [⋯][Sum][⏷][+]                       ⏷ = the funnel: lit (the accent) while a filter is on
 [filter sessions…                [AI]]
 3 of 12 [📁 Agentmaster ✕] [● Running or Waiting for you ✕] [“login” ✕]  Clear     ← the chips row: only while
 ┌─ card ─────────────────────┐                                                     something narrows the list
 …
      ┌──────────────────────────────┐   ← the funnel's PANEL, at the click (it stays open while you pick)
      │    📁 By Folder…           1 │   ← gives way to the FOLDER CARD below
      │ ⌄  ● By State          2 on  │   ← a section header: a click expands / folds it (in place of a submenu)
      │      ✓  ● Running          2 │
      │      ✓  ● Waiting for you  3 │
      │         ● Needs approval   1 │   (and Error · Idle · Done, then ◐ Closed tabs: its own section below)
      │ ›  ⏳ By Queue                │   ← how many prompts wait, how the queue goes (*By Queue* below)
      │ ›  🏷 By Tag                  │
      │ ›  ⏱ Active within      1 h  │
      │ ──────────────────────────── │
      │ ✓  ••• Unsent draft        3 │   ← the four flags: each one narrows
      │    ○   Unread              4 │
      │    📌  Pinned to top       1 │
      │    ★   Favorite            2 │
      │ ──────────────────────────── │
      │    ✕  Clear all filters      │
      └──────────────────────────────┘
      [📁 Folder] [ K:\source\Agentmaster\    ] [☑ Include subfolders] [Filter]     ← the FOLDER CARD (the + card's row)
                  Browse…
                  FOLDERS YOUR SESSIONS WORK IN   ● K:\source\Agentmaster — 2 sessions …
                  RECENT · GIT WORKTREES · SUBFOLDERS OF … (the + drop-down's own sections)
```

- **The funnel** (`_sidePanelFilterBtn`, `am.side.funnel`, named "Filter the cards"): the header line's FOURTH button,
  between `+` and Sum since the user's swap of 2026-11-10 (from 2026-11-08 it was the innermost, on the terminal's side of
  `+`). The header grid has five columns now; `_SidePanelApplyHeaderOrder` places the funnel in column 2 in both docks
  and `+` in column 1 docked right, column 3 docked left (the line mirrors, §2i). A ToggleButton for its accent alone:
  `IsChecked` is pinned to "a menu filter narrows the list" (`_SidePanelUpdateFilterButton`; its ItemStatus says "N
  filters on"), never the click's self-flip. Its face is Segoe Fluent Icons' Filter glyph (U+E71C) on the `+` button's
  own face (`SidePanelIconButtonFace`, 12 px — *The header's swap and one icon size* below; a drawing since §2w); its tip
  waits 3 s (§1);
  `IsTabStop` false like its siblings. A click opens the panel at the click (the `+` button's press-point recipe), a
  second click closes it.
- **The panel is a popup card, not a menu.** The user's "menu shouldnt close on clicking" rules out a MenuFlyout (a
  MenuFlyoutItem closes its menu at every click — `MenuFlyoutItem::Invoke`), and a light-dismiss Flyout eats the press that
  dismisses it and closes on Escape's KEY-DOWN, whose ESC character then reaches the terminal (a claude's interrupt). So the
  panel is a Root()-parented Popup with the `+` card's machinery: a press outside it closes it and goes on to its target (a
  card click closes the panel AND selects the card), Escape closes it on its KEY-UP, its first row takes the keyboard one
  tick after it opens (Up / Down walk the rows — XY focus —, Tab cycles inside, Enter / Space pick), and focus returns to
  the current tab when it closes while holding it. **A section opens in place of a submenu** — By State ▸, By Tag ▸ and
  Active within ▸ are header rows whose click (or Enter) expands or folds their rows under them (`⌄` / `›`), so a pick
  never closes or moves anything; which sections are open is ONE app-wide memory (*The sections remember*, below).
  The rows are rebuilt at every open from the live fleet (`_SidePanelFillFilterPanel`); a pick rewrites every row's check
  and count IN PLACE (`_SidePanelRefreshFilterPanel`), so the row under the pointer stays put. 248 DIP wide, scrolling
  inside the window's height (a long tag list). A pick runs one tick after its click (the clicked Button must not leave the
  tree inside its own Click).
- **The sections remember** (2026-12-04, NOT BUILT; the user's request: "make the expandable items in the sidemenu's filter
  to remember their collapsed/expanded state across all windows so if i open active it stays open for all windows", and
  "make Active within expanded by default"): which of By State, By Tag and Active within are open is ONE memory for every
  window and every start, the GLOBAL setting `sidePanelFilterSections` (SETTINGS.md) — a mask of the three sections' facet
  bits, stored as their tokens (`state tag active`; `""` = every section folded). **Default: Active within open**, By State
  and By Tag folded (`kDefaultSidePanelFilterSections`): a settings.json without the key opens Active within; a stored `""`
  is the user's own "all folded" and wins. A header's click (or Enter) folds or expands its section from the state THAT
  panel shows (`_SidePanelToggleFilterSection`: `SidePanelToggleFilterSection`, then a freshest-disk read-modify-write of
  the one field, then a broadcast of the struct just read), so every other window's panel opens the same way at its next
  open — a panel already open in another window keeps its rows until it reopens. Every fill reads the window's
  `_appSettings` (`_SidePanelFillFilterPanel`, `_SidePanelRefreshFilterPanel`); both cog-Save preserve blocks restore the
  field from disk (the cog never edits it). By Queue is a fourth section since 2026-12-25 (its token `queue`, between `state` and
  `tag`; folded by default). Logs `[nav] sidepanel filter section <token> -> open|folded`. Tests:
  `TestSidePanelFilters` (the toggle, the tokens both ways, every mask's round trip) and `TestAppSettings` (both default
  paths, a stored `""`, a damaged value, the stored form).
- **The counts** beside each row are faceted (`_SidePanelFilterCensus`): how many sessions of the panel's scope (LOCAL /
  GLOBAL) that pass the typed text would be listed with that pick, every OTHER filter as it is
  (`SidePanelPassesAllBut`). A section header shows what is picked in it ("2 on", "1 h"); By Folder… shows how many
  folders are picked. A picked tag no session carries any more keeps its row (count 0), so it can be unchecked.
- **The rules** (`AgentMaster/SidePanelFilters.h`, pure): different filters narrow together (AND); picks inside one filter
  add up (OR) — two states, two tags or Untagged, two folders; each of the four flags is a filter of its own (two checked =
  both must hold). By State's six states are the tab dot's (Running · Waiting for you · Needs approval · Error · Idle ·
  Done), and its seventh row, **Closed tabs**, is the sessions with no tab (*Closed tabs* below). By Tag lists every tag a counted session carries (most carried first, its ribbon color) and **Untagged**; tags
  compare case-insensitively (`FoldTagName`). The flags read the same facts as the card's icon: **Unsent draft** the draft
  (the 3 dots), **Unread** the process-wide unread census (the red ring), **Pinned to top** the §2j pin, **Favorite** the ★
  (`IsSessionFavorite`). **Active within** (Any time · 15 minutes · 1 hour · 24 hours · 7 days, one at a time) reads the
  card's "active … ago" source (the transcript's last activity, else the hook anchor); an unknown activity is never within
  a window.
- **By Folder… → the "+" picker** (the user's words). The panel closes and the **folder card** opens where it was: the `+`
  card's own launch row — the shared `AgentLaunchBar` — in its new **folder-pick mode** (`AgentLaunchBarHost::pickFolder`;
  the Agent Manager's bar and the `+` card are unchanged: every change is behind `_PickMode()`): the chip reads
  `[📁] Folder`; the box starts EMPTY and takes folders only (a bare word, a relative path or a session id turns it red and
  disables Filter; a folder not on disk turns it amber and is allowed — a session may still have worked there); **Filter**
  stands in Launch's place, with no hover menu, no Fork, no resume and no "Create & Launch"; a Browse… pick is not pushed
  into the recent folders (RECENT stays where you launched). Its drop-down is the `+` drop-down plus one section right under
  Browse…, **FOLDERS YOUR SESSIONS WORK IN** (`folderChoices` → `_SidePanelFolderChoices`): every working and inferred
  folder of the panel's scope that passes every filter but By Folder, most used first, with its tab color and "N sessions";
  narrowed by the box's text (a word: the path contains it; a path: the folder starts with it), 20 rows at most with a "N
  more" line. A row fills the box (drilling into it, as on `+`); **Filter** — or Enter in the box or on Filter, on its
  KEY-UP — adds the folder; Escape (with the list closed) closes the card. **Include subfolders** (checked at every open)
  decides that pick alone: checked = the folder and every folder under it at a segment boundary (`K:\src` covers
  `K:\src\app`, never `K:\srcfoo`; a drive root covers the drive), unchecked = exactly that folder (its chip says
  "(exactly)"); picking a folder already there in any spelling only changes its choice. A folder keeps a session when it
  covers the session's working folder OR its inferred one (the Sessions page's §10 rule). The card closes like the `+` card
  (an outside press, Escape, a tab switch, a collapse, a dock flip) and after its pick.
- **The chips row** (`_sidePanelFilterRow`, row 1 of the panel, in the count line's place; since §2s, 2026-11-26, the row is
  the STATS LINE — always shown in card mode, holding "N of M" after the state circles — over the CHIPS LINE, which keeps the
  rule below without the count): shown in card mode ONLY while
  something narrows the list — a filter, or text typed in the filter box — and then: **"N of M"** (its tip names the scope),
  **one chip per filter** in the facets' order — each picked folder (its leaf, "(exactly)" when unchecked), the states
  ("Running or Waiting for you"), the tags ("release or untagged"), each flag, the window ("active in 1 h"), the typed text
  ("“login”") — each with a glyph (the folder icon, the first state's dot, the first tag's ribbon, …), its full meaning in
  its tip and a **✕** that drops it (the text chip's ✕ empties the box), and **Clear** (every filter and the typed text).
  The chips wrap onto more lines on a narrow panel (`AgentSidePanelWrapPanel`, a code-only wrap layout — UWP has no
  WrapPanel). Each chip's rounded back is a CHILDLESS Border behind its content (§2f's composition-node rule). The row is
  rebuilt only when its content changed (`_sidePanelFilterRowSig`). Since 2026-11-12 a chip's body is a switch, a
  **Pause filter / Resume filter** link stands before Clear, and the row shows while a filter is PICKED, applied or not
  (*Pause filter, Resume filter and a chip's click* below).
- **The count line is gone from the card mode's screen** (the user's "shall be replaced"). Its words — "2 sessions in this
  window", "1 of 3 sessions across all windows" — live on as the filter box's UI Automation ItemStatus, kept in step by every
  list update, so a screen reader still hears how many cards the box left and the e2e driver still reads the scope from them
  (`count_line`). In AI mode the count line shows the AI view's words as before (§2h), and the chips row hides.
- **The record** (`_sidePanelFilters`, a `SidePanelFilters`): one per window, written by `_SidePanelSetFilters` alone
  (normalized, compared, persisted, the funnel re-pinned, the list rebuilt at once, an open panel refreshed), persisted per
  window only (§4: `WindowRecord::sidePanelFilters`, the `"sidePanelFilters"` object — folders with their `subfolders`
  choice, state TOKENS, tags, the flags, `activeWithinMinutes` —, omitted while empty, read back normalized: a relative
  folder, a duplicate, an unknown state, a non-bool flag or a bad window reads as "not set", never as a filter the row could
  not show). A new window starts unfiltered.
- **Freshness.** The registry drain re-filters as before (a state, a draft, a pin changes there). With **Unread** on, an
  unread-census change re-filters the list too (`_SidePanelNoteUnreadChanged`, throttled), not only the rings; with
  **Favorite** on, the periodic tick re-filters when the facts epoch moved (a ★ set anywhere in this process); **Active
  within** ages through the ~30 s timing pass; a tag change moves the tags epoch the tick already watches.
- **Cost.** An unfiltered window builds no matcher: its list update is as before. A filter compiles once per update
  (folder keys, folded tags, the update's clock); the tags and the ★ are read only while a filter needs them, through
  per-session caches dropped when their epoch moves (`_SidePanelSyncFactCaches`; the ★ cache is bounded at 4,096). The
  panel's census reads every session's tags and ★ in the scope at its open (one session-store stat each the first time); the
  tag cache is not pruned while the panel is open, so a pick never re-reads them.
- **Logs:** `[nav] sidepanel filter panel open (at the click | under the funnel)` / `… close (<reason>)`,
  `[nav] sidepanel filter <state | tag | untagged | flag | active-within | folder+ (with subfolders | exactly) | chip x |
  clear> -> N filter(s) on` (never a path or a tag name), `[nav] sidepanel filter folder card open` / `… close (<reason>)`,
  `[nav] sidepanel filter chip x text`; `[sidepanel] filter panel built` / `folder filter card built` once per window; the
  build line's `filters=N`.
- **UI Automation** (E2E_TESTING.md §6.3): `am.side.funnel`; the panel's rows
  `am.side.filter.{byFolder, section.<state|tag|active>, state.<token>, tag.<folded name>, untagged,
  active.<any|15|60|1440|10080>, flag.<draft|unread|pinned|favorite>, clear}` (a pick row's ItemStatus "checked"); the folder
  card's `am.side.folderCard.box` / `.subfolders` / `.filter`; the chips row's `am.side.filterRow.count` and
  `am.side.filterRow.clear`, each chip's words `am.side.chip.<folder.N | state | tag | draft | unread | pinned | favorite |
  active | text>` and its ✕ `<that id>.remove`. The containers themselves (the panel's and the folder card's Border, the
  row's Grid) carry no id: they have no automation peer, so a reader finds them by these controls.
- **Tested** (no build): `TestSidePanelFilters` (`tests_sidepanel.cpp`, 81 checks) — the facet bits and "every facet but
  one", the states' bits, the window's boundary, which records filter, the edits, the matcher (no filter lists all;
  subfolders vs exactly at a segment boundary, the inferred folder, a drive root; OR inside a facet, AND across; the flags;
  Untagged), the chips and each ✕, the record's JSON (round trip, tokens, tolerance) and the window record's conditional
  key. The whole m5 harness: 12,318 checks, the 3 known taskbar-badge failures only (a first run of the fresh build also
  failed the load-sensitive "woken tab" scheduler check, which passed on a rerun of the same exe on a wiped profile). `cl /Zs`
  against the Release worktree build of e7a8c3aa2 (§2j's recipe; no `.idl` or `pch.h` changed since) of the units that
  changed or include a changed header: `TerminalPage.AgentSidePanel.cpp`, `AgentLaunchBar.cpp`,
  `TerminalPage.AgentEngine.cpp`, `TerminalPage.AgentWindowRecord.cpp`, `AgentManagerContent.cpp`,
  `AgentManagerContent.Launch.cpp`, `AgentMaster/Persistence.cpp`, plus `TerminalPage.AgentSessions.cpp` and
  `TerminalPage.AgentObserver.cpp` (two more units of `TerminalPage.h`) and all 17 agentmaster-cli units at their `/W4 /WX`
  (they compile `Persistence.cpp`, which now includes `SidePanelFilters.h`) — all pass; two undeclared names planted in the
  new code (`_SidePanelSetFilters`, `_SidePanelUpdateFilterRow`) failed at exactly their lines. Not run: the e2e suite (the driver's
  `count_line`, `HEADER_ORDER` and SP-K3's outside click are updated for the new shape; no flow test of the filters yet).
- **Check after the build** (a PURGED build: `SessionModels.h` and `TerminalPage.h` changed):
  - The line reads `⋯ Sum + ⏷` docked left and `⏷ + Sum ⋯` docked right (`⋯ Sum ⏷ +` / `+ ⏷ Sum ⋯` from the swap of
    2026-11-10, *The header's swap and one icon size*); the funnel's tip opens after 3 s.
  - The funnel opens the panel at the click; a click on a state, a tag or a flag checks it, the cards re-filter at once,
    the counts change, and the panel stays open; a section header expands / folds its rows; the funnel again, Escape, or a
    click outside closes it (a click on a card closes it and selects the card); no ESC reaches the terminal.
  - By Folder… opens the folder card where the panel was, its box empty and focused, its list open with FOLDERS YOUR
    SESSIONS WORK IN first; a row fills the box, Filter or Enter adds the folder; unchecked Include subfolders gives
    "(exactly)"; Escape closes the list, then the card.
  - The chips row appears under the box with "N of M", a chip per filter and Clear; ✕ drops one; Clear drops all and empties
    the box; typing in the box alone shows the row with the text chip; with no filter and an empty box the row is gone.
  - AI on: the count line shows the AI words, the chips row hides; AI off: the chips are back.
  - A restart keeps this window's filters; a new window starts unfiltered; windows/<id>.json has `sidePanelFilters` only
    while a filter is set.
  - No `[exc] _SidePanel…Filter…` / `[exc] side panel filter …` / `[exc] side panel folder card …` line in hooks.log.

#### The By Folder submenu (2026-11-10, NOT BUILT yet)

The user's request, after using the built filters: "By Folder works great and as expected, keep By Folder AS IS, clickable,
but when hovered have a submenu with / Pick / --- / <each line is an item we picked, repicking moves to top>". Their answers
the same day to the two design questions (asked with mockups):

| Question | Answer |
|---|---|
| What a click on a folder line does | **Toggle** — ✓ marks a folder that filters this window now; a click on an unchecked line turns it on (it moves to the top at the next open), a click on a ✓ line turns it off; the submenu stays open, and its lines keep their place while it is open |
| Whose list it is | **One list for the app** — every window's submenu shows the same folders, the last picked anywhere on top, kept across restarts in a small profile file; each window still filters on its own (the ✓ marks follow the window) |

```
      ┌──────────────────────────────┐┌───────────────────────────────────────────────┐
      │    📁 By Folder…          2 › ││    📁 Pick…                                   │  ← what By Folder…'s click does
      │ ›  ● By State                ││ ──────────────────────────────────────────── │
      │ ›  🏷 By Tag                  ││ ✓  Agentmaster  K:\source\Agentmaster       2 │  ← ✓ = filters this window now
      │ ›  ⏱ Active within           ││ ✓  kvnode (exactly)  K:\source\kvnode       1 │
      │ ──────────────────────────── ││    webapp  K:\work\webapp                   1 │  ← a click turns it on (or off)
      │    …                          ││    source  K:\source                        4 │
      └──────────────────────────────┘└───────────────────────────────────────────────┘
```

- **By Folder… is unchanged when clicked** (the `+` card in folder-pick mode). It gains a `›` at its end, and its tip says
  that resting on it, or →, shows the folders picked before.
- **Opening and closing — the desktop menu's hover intent** (`_SidePanelFolderMenuHover`, one one-shot timer): the pointer
  RESTING on By Folder… for Windows' own menu delay (`SPI_GETMENUSHOWDELAY`, 400 ms by default, read at each arm, 5 s at
  most) opens the submenu; resting on ANOTHER row of the panel for the delay closes it; reaching the submenu meanwhile cancels
  that close (a diagonal move crosses By State on its way); leaving By Folder… before the delay drops a pending open. Touch
  never opens it (a finger has no hover). It also closes with the panel — every reason the panel closes (a press outside both
  cards, Escape, the funnel, By Folder… or Pick…, a tab switch, a collapse, a dock flip, AI mode). A press inside the submenu
  is inside the panel (the outside-press hook counts it, and lists it among the surfaces' own popups).
- **The card**: a second Root()-parented Popup in the panel's look (the dark card, 7 DIP corners, the Button brushes), 400 DIP
  wide, scrolling inside the window's height. **Placement** (`PlaceSubmenuCard`, pure, `PointerCardPlacement.h`): beside the
  panel's right edge when the whole card fits there inside the 8 DIP margin, else beside its left edge, else on the side
  with more room, clamped into the window; its first row level with By Folder… (By Folder…'s place read through its
  transform, scroll included); re-placed by every placement of the panel (a resize, a section that changes the panel's
  height) and by its own size change (queued: the layout-cycle rule).
- **The rows** (built at every open, `_SidePanelFillFolderMenu`): **Pick…** (`📁 Pick…` — closes the panel and opens the
  folder card, exactly By Folder…'s click), a separator, then one line per folder (`SidePanelFolderMenuLines`, pure): first
  every folder that filters THIS window but is missing from the history (a filter an older build saved, a folder the cap
  pushed out — it filters now, so it is listed, checked, on top), then the history, most recent pick first. A line reads
  `✓  <leaf>[ (exactly)]  <whole path, dim>  <count>`: the leaf and "(exactly)" are its chip's words
  (`SidePanelFolderLineName`), the path trims with "…", the tip has it whole with its choice. A checked line shows the
  window's own spelling and choice of the folder; an unchecked one the last pick's. With no line at all: "No folder picked
  yet — Pick… adds one here."
- **The count** of a line (`_SidePanelFolderMenuCounts`): the sessions of the panel's scope that pass the typed text and every
  filter BUT By Folder, and that this folder alone keeps (`SidePanelFolderLineCovers` — the matcher's own rule for one folder:
  the working or inferred folder, with or without its subfolders by the line's choice), so it says what turning that line on
  would list.
- **A click on a line** (one tick later, the pointer-handler rule; `SidePanelToggleFolderLine`, pure) is judged against the
  record AS IT IS: a folder the window filters by is dropped, one it does not is added with the line's choice — through
  `_SidePanelSetFilters`, so the cards re-filter, the chips row and the funnel follow and the window record is saved. The
  submenu stays open; its checks and counts are rewritten IN PLACE (`_SidePanelRefreshFolderMenu`, also run by every panel
  refresh), so the line under the pointer stays put; a line turned off keeps its words, so turning it back on restores the
  folder exactly as it was (`SidePanelSyncFolderMenuLine`).
- **The pick history** — `filter-folders.json` in the profile, `{"version":1,"folders":[{"path":…,"subfolders":…}]}`, most
  recent first, at most TEN folders (`kSidePanelFolderHistoryMax`), one list for every window of every install sharing the
  profile. A PICK goes on top in its spelling and choice, a repick moves the folder up (`SidePanelFolderHistoryAfterPicks`):
  every Filter of the folder card (a folder already filtering included) and every line turned ON in the submenu. Turning a
  line off is not a pick (the order stays). The submenu's open SEEDS the window's own filtering folders the history lacks
  (only missing ones, so an ordinary open writes nothing), so a folder an older build saved stays listed once turned off.
  Each read and write is a read-modify-write of the freshest file (`RememberFilterFolderPicks`, a process-wide lock around
  it): another window's pick a moment ago is there at the next open. Like every state document (PERSISTENCE.md §17): written
  through `WriteStateDocument` (the writer stamp, the residue, the shadow; `keepDropped` false — its loader drops past the
  cap on purpose), in the older-writer repair and the version-change snapshot; an unreadable file is never replaced (the
  submenu then lists the window's own filters alone).
- **Keys**: → on By Folder… opens the submenu with Pick… focused (on the key-down: focus moves into a popup of the panel and
  → writes no character); inside, ↑ / ↓ walk the rows, Enter / Space on a line toggles it (the Button's own key), Enter /
  Space on Pick… opens the folder card on the KEY-UP (the card's box takes the keyboard), ← closes the submenu and Escape
  does on its KEY-UP — both give the keyboard back to By Folder… BEFORE the close (a Popup closed while it holds focus drops
  it anywhere: the Gotcha); Escape in the panel while the submenu is open closes the submenu first, the next one the panel.
  Tab cycles inside the card.
- **Logs:** `[nav] sidepanel filter folder menu open (hover | keyboard)` / `… close (<reason>)`, `[nav] sidepanel filter
  folder+ (folder menu, with subfolders | exactly) -> N filter(s) on` / `folder- (folder menu) -> …` (never a path),
  `[sidepanel] filter folder menu built` once per window; a failure is an `[exc] … side panel folder menu: …` or
  `_SidePanel…FolderMenu…` line.
- **UI Automation** (E2E_TESTING.md §6.3): `am.side.filter.folderMenu.pick` and `am.side.filter.folderMenu.folder.<N>` (N = the
  line's place, 0 on top; named "<leaf>[ (exactly)], <whole path>"; ItemStatus "checked" while it filters the window). UI
  Automation cannot hover: a driver opens the submenu with → on `am.side.filter.byFolder`.
- **Tested** (no build): `TestSidePanelFilters` (`tests_sidepanel.cpp`) gained the pick history (a pick on top, a repick in any
  spelling moved up with its new choice, several picks at once, two picks of one folder, the seeding of missing folders only,
  the cap, the normalizing), its JSON and the `filter-folders.json` document, the file itself through the `...In` seams on a
  scratch profile (no file for a seeding that adds nothing, picks kept newest first, the seeding's answer, a repick in the file,
  the writer stamp), the submenu's lines (the record's unlisted folder first and checked, the history's order and choices, the
  record's spelling and choice on a checked line), the toggle judged against the record as it is, a line turned off turning
  back on as it was, a moved choice adopted, the removal by any spelling, the line's words, and a line's coverage equal to the
  matcher's By Folder verdict; `TestSubmenuCardPlacement` (new) pins `PlaceSubmenuCard` (both sides, the exact edge, neither
  side, a card wider than the window, a panel past the right edge, the vertical clamps, an unmeasured window, NaN / negative /
  reversed inputs, and a seeded 20,000-case sweep: inside the window, never over the panel while a side holds it, right first,
  exactly the gap off the panel). `cl /Zs` against the Release worktree build of ad89700e3 of `TerminalPage.AgentSidePanel.cpp`,
  `TerminalPage.AgentEngine.cpp`, `AgentMaster/Persistence.cpp`, `TerminalPage.AgentObserver.cpp`,
  `TerminalPage.AgentSessions.cpp` and `AgentManagerContent.cpp` (units of the changed `TerminalPage.h` / `Persistence.h`) and
  all 18 agentmaster-cli units at their `/W4 /WX` (they compile `Persistence.cpp`; the new code calls nothing they do not link
  already) — all pass; two undeclared names planted in the new code failed at exactly their lines; on d3e617f84 (§2h's copy
  button committed meanwhile) `TerminalPage.AgentSidePanel.cpp`, `TerminalPage.AgentSessions.cpp` and `Persistence.cpp`
  pass again. The whole m5 harness on `git archive` of d3e617f84 with only this change laid over it (other sessions' unfinished
  work was in the tree): 12,442 checks, the 3 known taskbar-badge failures only (on the live tree two real-time scheduler
  checks failed once at 64–79 % CPU and passed on a rerun at 16 %).
- **Check after the build** (a PURGED build: `TerminalPage.h` gains data members):
  - Hovering By Folder… opens the submenu after the menu delay, beside the panel, Pick… level with By Folder…; a click on By
    Folder… still opens the `+` folder card; resting on another row closes the submenu; a diagonal move into it keeps it.
  - Pick… opens the folder card; its pick shows on top at the next open; a line's click toggles its folder (✓, chip, cards)
    and the submenu stays open with its lines in place; a repick moves the folder up at the next open.
  - A second window shows the same lines with its own ✓ marks; a restart keeps the list (`filter-folders.json`).
  - →, ↑ / ↓, Enter, ← and Escape as above; no ESC or CR reaches the terminal.
  - Near the window's right edge the submenu opens on the panel's left.
  - No `[exc] … side panel folder menu …` / `_SidePanel…FolderMenu…` line in hooks.log.

#### The header's swap and one icon size (2026-11-10, NOT BUILT yet)

> **2026-12-25 (§2w):** every button of the header wears a drawing on one 16 DIP grid now, still 26 × 20 DIPs for these two.
> `SidePanelIconButtonFace` and `kSidePanelAddGlyph` are gone (the funnel's glyph stays as the menus' Filter icon). The ORDER
> below stands, with Search between Closed and the funnel.

The user's two requests the same evening: "1. the filter icon is not same size as the + button 2. Swap between filter and
+ button".

- **Why they differed — measured from the font files** (scratchpad `font_boxes.py`: each font's OS/2 / hhea line metrics,
  the glyph's advance and ink box, as DirectWrite reads them): a Button grows with its content, and a TextBlock's box is
  the glyph's advance × the font's line height. The `+` was the TEXT "+" in Segoe UI at 12 px — 8.21 × 15.96 px (Segoe UI's
  line is 1.33 em), ink 5.5 × 5.5 px — so its button was **22.2 × 20 DIPs**. The funnel was U+E71C in Segoe Fluent Icons at
  11 px — 11 × 11 px (the icon font's line is exactly one em), ink 11 × 10.3 px — so its button was **25 × 15 DIPs**: 5 DIPs
  shorter, 3 wider, with twice the ink.
- **The user's pick** (three options rendered with the real fonts at 1× and 3×, both docks, unlit and lit): **"Both from
  the icon font"** — the `+` becomes Segoe Fluent Icons' *Add* (U+E710, `kSidePanelAddGlyph`), the funnel's own icon font,
  both at 12 px, both buttons one box — over "Same box, glyphs kept" (both 25 × 20, the glyphs as they were) and "+ box,
  smaller funnel" (the funnel shrunk to 8 px to fit the `+` button).
- **The face** (`SidePanelIconButtonFace`): the icon (a 12 × 12 one-em square in either case) centered over an INVISIBLE
  text `+` that inherits the button's 12 px theme font (Opacity 0 — it keeps its layout box —, never hit-tested, out of
  UI Automation's views), so both faces are 12 × 15.96 and both buttons **26 × 20 DIPs**: as tall as the line's text
  buttons (`⋯`), and equal at every Windows text size because the sizer is text too. The icon glyph is out of the
  automation views as well (a private-use code point has no words); the buttons keep their names ("Launch a session",
  "Filter the cards"). The funnel lit (a filter on) keeps the ToggleButton's accent fill and its foreground.
- **The swap:** `+` is the innermost button again, the funnel between it and Sum — `⋯ Sum ⏷ +` docked left, `+ ⏷ Sum ⋯`
  docked right (`_SidePanelApplyHeaderOrder`: the funnel in column 2 in both docks, `+` in column 1 / 3; the build's
  docked-right seeds follow). Only grid columns move: the header's children keep their order, every handler and anchor is
  as before (both cards open at the click). The e2e driver's `HEADER_ORDER` follows.
- **Tested** (no build): nothing pure changed (the m5 harness has no XAML). `cl /Zs` against the Release worktree build
  of ad89700e3 of `TerminalPage.AgentSidePanel.cpp` and `TerminalPage.AgentSessions.cpp` (a `TerminalPage.h` unit): both
  pass; two undeclared names planted in the new face helper and the swapped placement failed at exactly their lines. The
  e2e driver and suite files parse. Not seen on screen; the e2e suite not run (its header test reads `HEADER_ORDER`).
- **Check after the build** (purged — §2l's submenu above needs it anyway):
  - The `+` shows the thin Fluent plus, the funnel the Fluent funnel, the two buttons the same width and height as each
    other and as tall as `⋯`; the funnel lit (a filter on) is the same size as unlit.
  - Docked left the line reads `⋯ Sum ⏷ +`, docked right `+ ⏷ Sum ⋯`; each card still opens at the click.
  - At a larger Windows text size both grow alike.

#### Pause filter, Resume filter and a chip's click (2026-11-12, NOT BUILT yet)

The user's request: "In sidemenu we have filter and below the filter prompt box we have the tags and a Clear button. Next
to the clear button add clickable 'pause filter' and 'resume filter' which disables toggles the filter". Their answers the
same day to the three design questions (asked with mockups):

| Question | Answer |
|---|---|
| What Pause filter switches off | **Everything in the row** — the typed text too (over "the funnel's filters only") — with the note "and clicking each filter item with x toggle it": every chip is a switch of its own |
| How the row looks while paused | **Dimmed chips** — the chips fade and the link reads Resume filter in Clear's blue (over an amber Resume filter, and over struck-through chips) |
| A pick while the filter is paused | **A pick resumes** — adding a filter applies the filter again at once; removing one leaves it paused (over "stays paused until Resume filter") |

```
  3 of 12 [📁 Agentmaster ✕] [● Running ✕] [“login” ✕]  Pause filter   Clear    ← every chip applies
  5 of 12 [📁 Agentmaster ✕] [● Running ✕] [“login” ✕]  Pause filter   Clear    ← a click on the Running chip: it is DIM, off
 12 of 12 [📁 Agentmaster ✕] [● Running ✕] [“login” ✕]  Resume filter  Clear    ← Pause filter: every chip DIM, every card listed
  5 of 12 [📁 Agentmaster ✕] [● Running ✕] [“login” ✕]  Pause filter   Clear    ← Resume filter: back as it was (Running still off)
```

- **Picked is not applied.** A pick has three states: not picked · picked and applied · picked and OFF. A pick that is off
  keeps its chip, dimmed, in its place, with its ✕; it constrains nothing. Two things switch a pick off, and they are
  kept apart on purpose: its own chip (a click on it), and the whole row's pause. Pause filter leaves every chip's own
  switch as it is, so Resume filter brings back exactly what applied before the pause.
- **A chip's click** (its body: the glyph and the words) switches that one filter off, or on again. Its ✕ still drops it.
  A folder chip switches its own folder alone (By Folder has a chip per folder; with every folder off, By Folder
  constrains nothing); the states chip, the tags chip, each flag's chip and the Active chip switch their whole facet; the
  text chip switches the typed text (the box keeps its words).
- **The link** sits right before Clear, in Clear's blue, and its words say what a click does. **Pause filter** while
  something in the row applies (a menu filter that is on, or the typed text): the click switches the WHOLE ROW off —
  every chip, the typed text too — and the list shows every session of the scope. **Resume filter** while nothing
  applies: the click lifts the pause, and the chips that were on before it apply again. When that would still apply
  nothing (every chip was switched off one by one, with or without a pause on top), Resume filter switches every chip on:
  its click always leaves something applied, never a row that still reads Resume filter.
- **A chip's click in a paused row** means "this one": the pause is lifted and the clicked chip ALONE applies. Every
  other chip is switched off (still picked, still in the row, a click away).
- **A pick resumes; a removal does not.** Whatever ADDS a filter — a state, a tag or Untagged checked, a flag turned on,
  an Active window set or moved, a folder picked (in the folder card or turned on in the submenu), a folder picked again
  with another Include-subfolders choice — switches that filter's chip on and resumes a paused row, so a pick always
  shows its effect. A folder picked again as it was while its chip is dim, or while the row is paused, counts too.
  Whatever only REMOVES — a row unchecked in the panel, a line turned off in the submenu, a chip's ✕, Active within set
  to Any time — leaves the switches and the pause as they are. Clear drops everything, the pause with it. A chip switched
  off by hand stays off when a pick in ANOTHER filter resumes the row.
- **Typing resumes.** The pause covers the typed text, so text typed into the box of a paused row lifts the pause: what is
  typed always filters. A changed text is a new filter: its chip is on, whatever the old text's chip was. Emptying the
  box (with the keyboard, the text chip's ✕ or the box's own ✕) resumes nothing; it only drops a pause that has nothing
  left to cover (no pick and no text).
- **What follows what APPLIES** (`SidePanelFiltersNarrow`, `SidePanelFacetInEffect`, `SidePanelTextInEffect`; the matcher
  compiles the record reduced by `SidePanelFiltersInEffect`): the card list; "N of M" (M of M while paused); the filter
  box's count words, which read like an unfiltered list's while nothing applies ("12 sessions in this window"); the
  funnel, lit only while a MENU filter narrows the list now; the Unread census hop and the Favorite epoch check
  (*Freshness* above), which re-filter only while their flag applies. A window whose picks are all off builds no matcher:
  it updates like an unfiltered one.
- **What follows the PICKS** (`SidePanelFiltersActive`): the chips row, which shows while a filter is picked or text is
  typed — a paused row stays on screen, with the way back in it; the funnel panel's checks and its section headers ("2
  on"); the submenu's ✓, which marks a folder picked for this window, on or off (a click on a ✓ line drops the folder,
  as before); the Clear row and Clear; what the window record saves.
- **The funnel's counts say what a pick would list** (`SidePanelFiltersForCounts`): the panel's row counts, the folder
  card's "N sessions" and the submenu's line counts ignore the pause (a pick resumes it) and leave out every chip
  switched off by hand, the text chip too (it stays off after a pick). A count never promises cards a pick would not
  show.
- **The double-click guard** (`_SidePanelFilterRowClickAllowed`). A toggle redraws the row under the pointer — the
  count's digits change, chips may wrap onto another line — and a ✕ slides the next chip under it, so the second click
  of a double-click can land on another control. Any click of the row within the system's double-click time
  (`GetDoubleClickTime`, 500 ms by default) of a toggle (a chip's body, the link) is ignored, a ✕ and Clear included: a
  double-click on a toggle switches once, and its echo never drops a filter. A toggle within that time of a ✕ or Clear is
  ignored too; a second ✕ is not (dropping chip after chip with quick clicks is as before). The link is always as wide as
  its longer wording (both are laid out in one cell, the one not in effect invisible), so Clear does not move when the
  words flip.
- **The look.** A chip that is off has its cell at 42 % opacity (`kSidePanelChipOffOpacity`): back, glyph, words and ✕
  fade as one. The chip's body is a flat, borderless, square Button over the chip's childless rounded back (§2f's
  composition-node rule: no rounded element with children); its padding is the chip's air, so the chip looks as before
  and all of it left of the ✕ takes the click. The Button's own hover and press fills are off (a square fill would stick
  out of the round ends): the pointer over a chip lifts the fill of its back instead (`kSidePanelChipHoverFill`, the
  cell's pointer handlers, which reach the back through `sender` and capture no element). The chip's tip adds what a
  click does now. No button of the row is a tab stop: a click never takes the keyboard from the terminal.
- **The record** (`SidePanelFilters`, SessionModels.h): `paused` (the whole row), `offFacets` (the `SidePanelFacetBit`
  bits of State, Tag, Draft, Unread, Pinned, Favorite and Active: `kSidePanelOffFacetBits`) and each folder's `off`.
  Normalizing drops the switch of a facet that holds no pick, so a pick made later in that facet starts on. Saved with
  the window's filters: a folder object's `"off": true`, the record's `"off": ["state", "favorite"]` (the facets' tokens,
  the chips' own id words) and `"paused": true`, each written only while set, so a window that never paused anything
  writes the object as before. Read back tolerantly: a non-bool value, an unknown token and a switch for a facet with no
  pick read as ON. A build that predates the switches ignores all three and applies every pick. The typed text's switch
  is `_sidePanelFilterTextOff`, beside the record and never saved, like the text; a pause that covers only the typed
  text is not saved either, and a pause with no pick is dropped at the load. By Folder's pick history never stores a
  switch: a folder switched off in one window enters the list every window shares ON.
- **One writer.** Every change goes through `_SidePanelSetFilters`, the pause and a chip's click included. It applies the
  resume rule to the picks (`SidePanelFiltersAfterPick`: judged on what the change adds, never on which button was
  used, so the panel's rows — which edit the record member by member — need no code of their own), normalizes, drops a
  pause with nothing left to cover (`SidePanelSettlePause`), saves the window record when the record moved, re-pins the
  funnel, re-filters the cards and refreshes an open panel. A change of the text chip's switch alone (not part of the
  record) refreshes the same way and saves nothing.
- **Logs:** `[nav] sidepanel filter pause -> 2 filters paused`, `... resume -> 2 filters on`, `... chip off -> 1 filter on,
  1 paused`, `... chip on -> ...`, `... chip on (alone, from a paused row) -> ...`, `... resume (typed in the filter box)
  -> ...`, `... resume (nothing left to pause) -> ...`. The tail of EVERY `[nav] sidepanel filter <what> -> ...` line is
  now `SidePanelFiltersStatusText`: "N filter(s) on", "N filter(s) paused" or "N filter(s) on, M paused" (counted per
  filter kind, as before: several folders are one filter, on while any of them is). A click the guard refused: `[nav]
  sidepanel filter toggle click ignored (...)` / `... remove click ignored (...)`. A failure is an `[exc]
  _SidePanelToggleFilterPause` / `_SidePanelToggleFilterChip` / `_SidePanelNoteFilterTextChanged` / `side panel filter
  chip: ...` / `side panel filter row: queue the pause` line.
- **UI Automation** (E2E_TESTING.md §6.3): the link `am.side.filterRow.pause` — ONE id for both states; its name is
  "Pause filter" or "Resume filter", its ItemStatus "paused" while nothing in the row applies. A chip's body
  `am.side.chip.<kind>.toggle`, named "Pause the filter <words>" or "Resume the filter <words>", ItemStatus "paused"
  while its filter is off. The chip's words keep `am.side.chip.<kind>` (now inside the body button) and the ✕
  `<that id>.remove`. The funnel's ItemStatus reads "N filters on", "N filters paused" or "N filters on, M paused".
- **Tested** (no build): `TestSidePanelFilters` (`tests_sidepanel.cpp`) gained the pause rules — what applies of a paused
  record and of one with chips off (the record, each facet, the folders, the typed text, the counts' view), the matcher
  compiling only what applies, the chips' dimming, Pause filter and Resume filter (the switches kept, restored; every chip
  switched on when nothing would apply), a chip's click (each kind, a chip the row no longer holds, the paused row's
  "this one alone"), the resume rule (each way to add, each way to remove, the pause itself passing through), typing and
  the emptied box, the status words, normalizing, the JSON (round trip, tokens, tolerance, a pause with no pick), the
  window record, and the pick history and the submenu's lines staying free of switches. The whole m5 harness on `git
  archive` of 9bb1cc9a9 with only this change laid over it (another session's unfinished work was in the tree), on a
  scratch profile: 12,804 checks, the 3 known taskbar-badge failures only. `cl /Zs` in a shadow of 9bb1cc9a9 against the
  Release worktree build of ad89700e3 (§2j's recipe; no `.idl`, `.xaml` or `pch.h` changed since) of
  `TerminalPage.AgentSidePanel.cpp`, `AgentMaster/Persistence.cpp`, `TerminalPage.AgentWindowRecord.cpp`,
  `TerminalPage.AgentEngine.cpp`, `TerminalPage.AgentSessions.cpp`, `TerminalPage.AgentObserver.cpp`, `TerminalPage.cpp`
  and `AgentManagerContent.cpp` (units of the changed `TerminalPage.h` / `SessionModels.h` / `SidePanelFilters.h`) and all
  18 agentmaster-cli units at their `/W4 /WX` (they compile `Persistence.cpp`; the new inline code calls nothing they do
  not link already) — all pass; two controls planted in `_SidePanelToggleFilterPause` failed as they must (an undeclared
  name: C2065 at its line; a probe on the new `SidePanelFolderFilter::off`: C2338, so the new header is the one read). The
  bytes checked are the bytes committed (compared file by file). Not seen on screen; the e2e suite not run (no SP-15
  test yet; the driver has its helpers: `pause_link`, `filter_paused`, `chip_toggle`, `paused_chips`).
- **Check after the build** (purged — §2l's submenu above needs it anyway; `SessionModels.h` and `TerminalPage.h`
  changed):
  - With a filter on, the row reads `N of M [chips] Pause filter Clear`; the pointer over a chip lifts its fill.
  - A click on a chip dims it and the list widens; a click again lights it; its ✕ still drops it.
  - Pause filter: every chip dims, the text chip too, every card of the scope is listed, the count reads M of M, the
    link reads Resume filter, the funnel is unlit. Resume filter: exactly the chips that were lit before are lit again.
  - In a paused row a click on one chip lights that chip alone, and the link reads Pause filter.
  - Paused, then funnel ▸ By State ▸ check a state: the row resumes with the new pick. Paused, then uncheck a row or
    click a chip's ✕: still paused.
  - Paused, then type in the box: the row resumes. Paused with only typed text, then empty the box: the row is gone, and
    the next text typed filters at once.
  - A double-click on Pause filter pauses (once); a double-click on a chip dims it (once); neither ever drops a filter.
  - Clear does not move when the link's words flip.
  - A restart keeps a paused row paused and a dimmed chip dimmed (`windows/<id>.json`: `"paused"`, `"off"`); a new
    window starts unfiltered.
  - AI on, then off: the row is back as it was left.
  - No `[exc] _SidePanelToggleFilter…` / `_SidePanelNoteFilterTextChanged` / `side panel filter chip: …` /
    `side panel filter row: queue the pause` line in hooks.log.

#### The card's Filter menu (2026-11-12, NOT BUILT yet)

> **2026-11-28: a pick no longer starts the filter over — it ADDS** (*A pick adds to the filter* below; the user's "ALL
> those filters there should not be replacing but appending themselves to existing filter"). The "Start over" answer, the
> checked "whole filter" line, the emptied filter box, the one-value Branch / Fork family and the `start over with …` log
> lines described in this subsection are superseded there; the lines, their order, the folders, the two facets' matching
> and the fork family's links are unchanged.

The user's request: "Now add filters to right-click menu on cards. You need to suggest me what we can put there". Six
suggestions were shown as mockups; their answers the same day:

| Question | Answer |
|---|---|
| What the menu offers (several could be picked) | **Folder, state, tags** (the funnel's three "By …" filters with THIS card's values) · **Parent folders too** (the card's folder and each folder above it, and "exactly") · **Pause / Resume and Clear** · **Branch and fork family** (two NEW kinds of filter). Not picked: the card's flags (Unsent draft, Unread, Pinned, Favorite), and "Hide sessions like this" (exclusions) |
| What a pick does to a filter already set | **Start over** — the pick replaces the WHOLE filter with that one thing; every other chip is dropped (over "narrow that kind to this card's value", and over "add, like a row of the funnel") |
| Where the lines sit | **Under Tags** — one "Filter" line with a submenu in the menu's second group (over "under Pin to Top", and over lines directly in the menu) |

```
 Jump to Tab
 Pin to Top
 ─────────────
 Rename (F2)
 Tags
 Filter                    ›  ┌─────────────────────────────┐
 Copy                      ›  │ 📁 Folder                  › │──┌──────────────────────────────────────────┐
 Show Transcript              │ ●  State: Waiting for you    │  │ 📁 e2e           K:\source\Agentmaster\e2e │
 ─────────────                │ 🏷 Tag: release              │  │ 📁 Agentmaster   K:\source\Agentmaster     │
 Open New Session Here…       │ 🏷 Tag: ui                   │  │ 📁 source        K:\source                 │
 …                            │ ⎇  Branch: agentmaster       │  │ ──────────────────────────────────────── │
                              │ ⧉  Fork family    3 sessions │  │ 📁 e2e (exactly)   without its subfolders  │
                              │ ─────────────────────────── │  └──────────────────────────────────────────┘
                              │ ⏸  Pause filter              │
                              │ ✕  Clear all filters         │
                              └─────────────────────────────┘
```

- **Whose menu.** The side panel's SESSION cards only. The shared session menu calls the card's host hook right under
  Tags (`SessionMenuHost::afterTags`, the twin of §2j's hook under Jump to Tab), which appends the one **Filter** line
  (`_SidePanelAppendFilterItems`). The board card, the tree row and the AI search's result cards pass no such hook (the
  list a result card's pick would filter is covered by the AI view). The submenu is filled at the menu's open, from the
  session as it is then. (The mock above shows the menu's order of 2026-11-12; since 2026-11-14 the shared menu reads
  in the tab menu's order, with Mark Unread, Open In Explorer and Favorite added and Filter still right under Tags —
  AGENT_MANAGER.md *The session menu*.)
- **The lines** — each stands for ONE thing (`SidePanelCardPick`):
  - **Folder ▸** — the card's folder and each folder above it, nearest first (`SidePanelFolderLevels`), each with
    WHERE it is, dim, at the line's end, then **`<folder> (exactly)`** for the card's folder without its subfolders. The
    folder is the card's EFFECTIVE one (the one its own folder line shows: the inferred folder while it infers, else the
    working folder). The drive's or the share's root is not offered — a filter on `K:\` lists nearly everything — unless
    it is the card's own folder; at most eight levels. A card with no absolute folder has no Folder line. A click on
    the Folder line ITSELF picks the first of them (2026-11-14: *The Folder line's own click, and the tab menu's Filter*
    below).
    The dim hint is the folder's path, a deep one cut in the middle (`SidePanelFolderHint`, at most 32 characters: the
    root with the first folder under it, an ellipsis, then as many whole trailing folders as fit —
    `K:\source\…\AgentMaster\tests`). ⚠ Why a cap: a menu is at most 456 DIPs wide and a menu line gives its hint
    column the width of the hint FIRST, so a long path would cut the folder's own name, the part the line is read by.
    The line's tooltip carries the whole path. (The 32 is reckoned from the menu's template, not measured on a build.)
  - **State: `<state>`** — the card's state now, with the state's dot.
  - **Tag: `<tag>`** — one line per tag the card carries; a card with none offers **Untagged**.
  - **Branch: `<branch>`** — the card's git branch, when it has one.
  - **Fork family** — the session, the session it was forked from, and their forks; its hint counts the family's cards
    as the list would show them ("3 sessions", "this session alone").
  - then, while the row holds a chip (a pick or typed text): **Pause filter** / **Resume filter** and **Clear all
    filters** — the chips row's two links (`_SidePanelToggleFilterPause`, `_SidePanelClearAllFilters`).
- **A pick starts the filter over** (`SidePanelApplyCardPick` → `_SidePanelApplyCardFilterPick`): the filter becomes
  EXACTLY that one thing — every other pick, every chip's switch and the pause go, and the filter box is emptied (its text
  is a chip too). The line that IS the whole filter (one chip, applied, no text typed) shows **✓**, and a click on it drops
  the filter: the app's other filter menus toggle the same way, and a pick that changed nothing would read as a dead
  line. Judged by identity, not spelling: a folder by its key, a tag by its folded name, a session id folded. To AND a
  second filter onto a card pick, add it in the funnel afterwards (a funnel pick adds, as before).
- **A card's menu closes at a pick.** It is a regular right-click menu (a MenuFlyout), and with "start over" each pick
  is the whole filter anyway — unlike the funnel's panel, whose picks add up and which therefore stays open.
- **A folder picked here is a pick**: it goes on top of By Folder's pick history (the submenu above), like one made in
  the folder card.
- **Branch — a new facet** (`SidePanelFacet::Branch`, `SidePanelFilters::branch`): only sessions on that git branch,
  compared exactly (git refs are case-sensitive, as the Sessions page's "By Same Branch" compares them). A session's
  branch is on its registry record — live from the transcript, saved in sessions.json for a tab not started yet; a
  session whose branch is unknown matches no branch. ⚠ The NAME alone: "main" lists the sessions on main of every
  repository; AND a folder in the funnel to narrow it.
- **Fork family — a new facet** (`SidePanelFacet::ForkFamily`, `SidePanelFilters::forkFamilyOf`). The record keeps the
  id of the session the family is OF, never the members: who is in it is worked out whenever the list updates
  (`SidePanelForkFamily`: every session reachable over the fork links in either direction — the Sessions page's "By Fork
  Family" rule — so two forks of one parent are one family even when the parent is closed), so a fork made later joins
  it and a restart needs only the id.
  - **Where the links come from.** ⚠ A fork's parent is NOT kept on its registry record: `SessionInfo::forkParentId` is
    cleared at the fork's first turn (it exists to re-fork a fork that has no transcript yet). The durable link is in the
    fork's transcript, which the process's session index holds for every session on disk
    (`SharedSessionCatalogKeeper` → `TranscriptStats::forkedFromId`, the index the AI search reads). So the family is
    worked out from the index AS IT IS PUBLISHED (`Current()`: reads nothing, waits for nothing) plus the links seen on
    the registry — a fork with no transcript yet, remembered from every list update's snapshot
    (`_SidePanelNoteForkLinks`) so the link outlives the registry clearing it, until the index has read the fork's
    transcript.
  - **Freshness.** A pick asks the index to refresh (`_SidePanelEnsureForkIndex`; in a process where no search ever
    ran, this starts the index's first build — the 40–60 MB it costs once, SESSIONS.md §9.13). While the facet applies
    and the cards are on screen, the periodic tick (the *Fork family belt*, beside the Favorites belt) does two things.
    It re-filters the list when a newer index is published — the index is read in the background and announces
    nothing — by comparing the newest index with the one the LIST was last judged with (the list's own stamps,
    `_sidePanelForkFamilyListBuiltMs` / `Size`, taken by every list update; ⚠ not the cache's stamps, which the
    funnel panel's counts also move, so a newer index consumed there would never reach the list). And it asks the
    index to refresh: at once when this window never asked (a window that opened with the filter saved), then at most
    once in FIVE MINUTES. ⚠ Not more often: a refresh lists every transcript on disk and copies the whole index (tens
    of megabytes), and an index is stale after 10 s, so every ask starts one. The usual fork never waits for that:
    a fork made in Agentmaster is seen by the list while it still carries its parent, and joins at once. The five
    minutes are for the forks only the index knows — one made by hand in a "+" tab, or made and first prompted while
    the panel was collapsed or behind the AI view. Until the first index is there, the family is the card and the
    fresh forks seen on the registry; members join as the index's steps are published (newest sessions first).
  - **Cost.** The filter's family is worked out once per change of the anchor, the index or the seen links
    (`_SidePanelForkFamilyIds`, called by `_SidePanelSyncFactCaches` before any session is judged): one pass over the
    index's entries and a walk of the links (`SidePanelWorkOutForkFamily`), about a millisecond for 4,500 sessions; a
    session then costs one set lookup. A window that filters by no family keeps no ids. The card menu's **Fork
    family** line works ITS card's family out by the same function into a set of its own, once per right-click, and
    never touches the filter's cached one (the card may be of another family).
- **The two chips** stand right after the folders' in the row: the branch (the ⎇ symbol and the name) and the fork
  family ("fork family: `<title>`" — the title of the session the family is of, read at each update so a rename shows,
  put on one line as the board's cards put it (`OneLine`: a title may hold line breaks); "fork family" when the
  registry no longer knows it). Each is a chip like the others: a click switches it off and on,
  its ✕ drops it, Pause filter covers it, the funnel's counts honor it. The funnel's panel has no row for either: both
  only make sense "like this card's".
- **The glyphs** were checked against this PC's font files (their cmap tables): the Filter, Folder, Tag, Pause, Play,
  Clear and Duplicate glyphs are in both icon fonts (Segoe Fluent Icons, Segoe MDL2 Assets). ⚠ NO branch glyph is
  (U+F1D3, U+F291, U+F292 are in neither), so the branch wears the text symbol ⎇ (U+2387) from Segoe UI Symbol, named
  explicitly so it is never drawn as an emoji; the fork family wears the session menu's own "Fork session" icon.
- **The record** (`SidePanelFilters`): `branch` and `forkFamilyOf`, each one trimmed line (`SidePanelOneLineOrEmpty`: a
  value with a line break, or past 255 / 128 characters, reads as "not set"). Saved with the window's filters as
  `"branch": "<name>"` and `"forkFamilyOf": "<session id>"`, each only while set; their chips' switches are the tokens
  `"branch"` and `"family"` in `"off"`. The two facets were added at the END of `SidePanelFacet` / `SidePanelChipKind`, so
  no earlier value moved (the row's order is `SidePanelFilterChips`' own, never the enum's).
- **Logs:** `[nav] sidepanel filter card menu: start over with <folder (with subfolders) | folder (exactly) | state | tag |
  untagged | branch | fork family> -> 1 filter on`, `... card menu: drop <kind> -> 0 filters on`, `... clear (card menu)
  -> 0 filters on`, and the pause's own lines (never a path, a tag or a branch name). The line is written also when
  the record itself did not change — the filter was that very pick plus typed text, or typed text alone was cleared:
  the caller tells the writer that the text chip went (`textChipMoved`). A failure is an `[exc]
  _SidePanelApplyCardFilterPick` / `_SidePanelClearAllFilters` / `_SidePanelNoteForkLinks` / `_SidePanelEnsureForkIndex` /
  `_SidePanelSyncFactCaches: the fork family` / `side panel fork family: the index belt` / `session menu: the host's items
  under Tags` line.
- **UI Automation** (E2E_TESTING.md §6.3): the line `am.side.cardFilter`; its lines `am.side.cardFilter.{folder,
  folder.<N>, folder.exact, state, tag.<folded name>, untagged, branch, family, pause, clear}` (N = the level, 0 = the
  card's own folder; a pick line's ItemStatus is "checked" while it is the whole filter); the two chips
  `am.side.chip.branch` and `am.side.chip.family` (with `.toggle` and `.remove`, like every chip).
- **Tested** (no build): the m5 harness on an isolated copy of HEAD's engine folder plus the three changed engine
  files — 12,942 checks, 3 failures, the three known `TestTaskbarBadge` ones; `TestSidePanelFilters` gained 60 CHECK
  statements (the two facets through every rule, the fork family, the folder levels and hints, the card picks). `cl /Zs`
  with each unit's recorded command line against the clean Release worktree's PCH (`ad89700e3`; no `.idl` / `.xaml` /
  `pch.h` changed since), from a shadow of HEAD plus the seven changed sources: the 26 hand-written `TerminalAppLib`
  units that include `TerminalPage.h`, `AgentManagerContent.h` or `SidePanelFilters.h`, directly or through
  `TerminalWindow.h` / `AppLogic.h` (`TerminalPage.AgentSidePanel.cpp` and `AgentManagerContent.Tree.cpp` among them),
  and the 18 `agentmaster-cli` units (/W4 /WX) all pass — the generated `XamlTypeInfo.g.cpp` cannot be pointed at the
  shadow and was not checked; three planted errors fail where planted (an undeclared name inside
  `SidePanelWorkOutForkFamily`; two `static_assert` probes that only the NEW `SidePanelFilters.h` and the NEW
  `TerminalPage.h` can reach). The glyphs were checked against the font files. ⚠ NOT tested: anything on screen — the
  menu's look (the hint column's width, the state dot keeping its color, the ✓ before a line's words), the two chips,
  the list following the index. No e2e test is written (flows/02 SP-17 is the spec).
- **Check after the build** (purged: `SessionModels.h` and `TerminalPage.h` changed again):
  - A right-click on a side panel card shows **Filter ›** under Tags; the board card's, the tree row's and an AI result
    card's menus do not.
  - Folder › lists the card's folder, then its parents with their paths at the right, then `<folder> (exactly)`; no
    drive root. On a card deep in a tree (a path past 32 characters) the hint is cut in the middle and the folder's
    name at the left is whole — if the name is still cut, lower `kSidePanelFolderHintMaxChars`.
  - A pick sets exactly one chip, whatever was filtering before; text typed in the box is emptied; a paused row comes
    back applied. The same line then shows ✓, and a click on it drops the filter.
  - With one chip set from a card AND text typed in the box, the same card line (no ✓ now) empties the box and keeps
    the chip, and hooks.log has its `card menu: start over with …` line.
  - The State line's dot keeps the state's color in the menu (also while the line is hovered).
  - State, Tag and Untagged pick what the card shows; a card with tags has no Untagged line.
  - Branch lists the sessions on that branch (other repositories' too); the chip shows ⎇ and the name.
  - Fork family: fork a session twice, right-click one fork → Fork family "3 sessions"; the pick lists the three, the
    chip reads "fork family: `<title>`" (on one line also for a title with a line break); a new fork of any of them
    joins the list by itself; after the forks' first turns and a restart the same three are listed (within seconds of
    the start, once the index is read). A fork made by hand in a "+" tab (`claude --resume <id> --fork-session`) joins
    within five minutes, or at the next Fork family pick.
  - Pause filter / Resume filter and Clear all filters show only while the row holds a chip, and do what the row's
    links do.
  - A folder picked from a card is on top of By Folder's submenu at its next open.
  - The two new chips dim on a click and on Pause filter, and their ✕ drops them.
  - No `[exc] … card menu …` / `_SidePanelApplyCardFilterPick` / `fork family` line in hooks.log.

#### The Folder line's own click, and the tab menu's Filter (2026-11-14, NOT BUILT yet)

> **2026-11-28:** where this subsection says a line "starts the filter over" or "drops" it, read *A pick adds to the
> filter* below: the Folder line's click ADDS the folder (a checked Folder line takes it out), and a tab menu's lines add
> as a card menu's do. The click itself, the submenu, the tab menu's line and "Show the result" are unchanged.

The user's two requests of 2026-11-14:
1. "In sidemenu, right clicking a card and clicking Filter->, If i click Folder -> then i should get the full working dir
   opened, i dont have to go to -> items."
2. "The filter, support that for the top tabs bar right click menu context, place below Tags. The filter from top bar
   works exactly like filter in card sidemenu menu items."

Their answers the same day (asked with mockups):

| Question | Answer |
|---|---|
| What a click on **Folder** itself filters by (resting on it still opens its submenu) | **Folder + subfolders**: the session's full working folder and every folder under it, the same as the submenu's first line (over "Exactly that folder") |
| What the tab menu's Filter does while the panel cannot show its cards (collapsed, or the AI search view on) | **Show the result**: a pick expands a collapsed panel and switches the AI view back to the cards; an unsent AI request in the box is never lost, so the AI view then stays (over "Just filter", and over "Hide Filter then") |

```
 a tab's right-click menu                      the Filter line's lines (the side panel card's, for this tab's session)
 Rename Tab                                    📁 Folder                 ›   ← a CLICK picks the full working folder
 Copy                          ›                                                (with subfolders); resting opens the
 Show Transcript                                                                submenu: the folders above it, "(exactly)"
 Mark Unread                                   ●  State: Waiting for you
 Open In Explorer                              🏷 Tag: release
 Favorite                                      ⎇  Branch: agentmaster
 Tags                                          ⧉  Fork family    3 sessions
 Filter                        ›  ─────────►   ───────────────────────────
 ───────────────                               ⏸  Pause filter       (while the row holds a chip)
 Split Tab                                     ✕  Clear all filters
```

- **The Folder line's own click.** A click on **Folder** (in a card's menu and in a tab's) closes the menu and picks the
  session's own folder WITH its subfolders (`SidePanelFolderLinePick`: the first level of `SidePanelFolderLevels` —
  the very pick of the submenu's first line). Like every line it starts the filter over, and it toggles: when that
  folder already is the whole filter, Folder shows **✓** (the submenu's first line does too: both name one filter), and
  a click drops the filter. Its tooltip names the folder the click picks. Resting on the line still opens the submenu
  (the item's own hover delay), for the folders above it and "(exactly)".
  - **How.** ⚠ A `MenuFlyoutSubItem` raises no Click: its class handlers take the press and open the submenu at the
    release, both marked handled, both before any handler of ours. So the line watches the pointer itself, with
    handledEventsToo (`AgentWireSubmenuHeaderClick`, `AgentMenuHeaderClick.h`, since the same day also behind both
    Deactivate ▸ lines and, since 2026-12-24, both Close ▸ lines — AGENT_MANAGER.md *Deactivating sessions*,
    *Closing sessions*): a LEFT press by a mouse or a pen arms; the release of
    that button on the line, while armed, picks
    — the whole menu is closed (`MenuFlyout::Hide`, which takes the submenu the item just opened with it) and the pick
    runs one tick later through `_SidePanelRunMenuCommand`, like every line. Leaving the line or a cancelled pointer
    disarms, and every release ends the arm, so a press that began on another line never picks here; a release off the
    line's bounds does not pick either. (Not a lost capture: an item that captured the pointer would lose it as it
    handles the release, before our handler, and a disarm there would eat the click.) The handlers hold the menu WEAKLY
    (it owns the line: a strong capture would be a cycle C++/WinRT never frees), the page weakly, the pick by value.
  - **What keeps the item's own behavior:** a finger's TAP (a finger cannot hover, so a tap is its only way to the
    submenu's other lines) and the keyboard (Enter, Space and → open the submenu, whose first line is this very pick).
- **The tab menu's Filter.** A tab's right-click menu has **Filter ▸** right under **Tags** (`Tab::AgentFilterSubMenu`,
  `_filterSubMenu`), shown only on a tab that hosts a managed session, like Tags. Its lines are the side panel card
  menu's, built by the same filler for the tab's session (`_SidePanelFillFilterLines`, which `_SidePanelAppendFilterItems`
  now wraps), so the two menus cannot drift apart. They filter the side panel of the window the tab is in.
  - **Filled at every open.** The tab builds the line EMPTY and collapsed with its menu; the flyout's Opening (in
    `_RegisterTabEvents`) calls `_SidePanelFillTabFilterMenu`, which drops the last open's lines, fills them from the
    session and the filter as they are now, and shows the line — or hides it for a shell tab, a session the registry no
    longer holds open, or a panel not built yet. Its tooltip and AutomationId are set by that fill (`AgentSetTip`, never
    a build-time ToolTip): a tab whose menu never opens carries neither (the strip holds hundreds of tabs). The last
    open's lines stay until the next open (no clear at the menu's Closed: its order against a quick re-open is not
    guaranteed, and a clear landing after the next fill would leave an empty Filter).
  - **Show the result** (`_SidePanelShowCardsForTabMenu`, the pure decision `SidePanelRevealForTabMenuPick`): after a
    line of the tab menu acted — a pick, a drop, Pause / Resume filter, Clear all filters —, the AI search view goes back
    to the session cards (the AI mode off, as its toggle would: saved for the window and as the default), unless the AI
    box holds a request that is not only blanks: switching the view off would make that text the filter box's text, and
    the pick's start over would empty it. The view then stays, the filter set behind it, and a `[nav]` line gives the
    request's length. Then a collapsed panel expands (saved the same way, like the strip's chevron) — also when the AI
    view stayed, so the user sees why no cards came. The AI view goes first: its close catches the card list up, and an
    expand that came first would refresh the AI results for nothing. A line of a CARD's menu never does this (a card's
    menu is only reachable while the cards show).
  - **The scope.** The tab is in this window, so its session is in the panel's LOCAL scope; the Fork family line counts
    the family's cards in the panel's scope, as in a card's menu.
- **Which menu** (`SidePanelFilterMenu`: `Card`, `Tab`): every line carries it by value into its deferred click.
  `SidePanelFilterMenuName` names it in the nav trail ("card menu" / "tab menu"); `SidePanelFilterMenuAutomationStem`
  gives the ids' stem ("am.side.cardFilter", unchanged / "am.tabmenu.filter").
- **Logs:** `[nav] sidepanel filter <card menu | tab menu>: the Folder line's own click`, then the pick's own line
  (`sidepanel filter tab menu: start over with folder (with subfolders) -> 1 filter on`, `... tab menu: drop ...`,
  `... clear (tab menu) -> 0 filters on`); for a tab menu line that brought the cards on screen, `sidepanel ai off
  box=0` and / or `sidepanel expand`, or `sidepanel filter tab menu: the AI view stays (its box holds a request of N
  characters)`. A failure is an `[exc] side panel filter menu: the Folder line`,
  `_SidePanelFillTabFilterMenu`, `_SidePanelShowCardsForTabMenu` or `side panel more menu: tab menu: …` line.
- **UI Automation** (E2E_TESTING.md §6.3): a card's menu keeps its ids; the Folder line's ItemStatus is now "checked"
  while its own pick is the whole filter. A tab's menu: `am.tabmenu.filter` and its lines `am.tabmenu.filter.{folder,
  folder.<N>, folder.exact, state, tag.<folded name>, untagged, branch, family, pause, clear}`.
- **Tested** (no build): the m5 harness on an isolated copy of HEAD's TerminalApp folder plus the two changed engine
  files — 13,101 checks, 3 failures, the known `TestTaskbarBadge` ones (`TestSidePanelFilters`: the Folder line's pick
  against the first line, its check and its drop, the menus' names and stems, the reveal's seven cases); `cl /Zs` of
  all 20 `TerminalAppLib` units that include a changed header (`Tab.cpp`, `TerminalPage.cpp` and
  `TerminalPage.AgentSidePanel.cpp` among them) from a shadow of HEAD plus the changed files, with the clean Release
  worktree's recorded lines and PCH, and agentmaster-cli's `Persistence.cpp` at /W4 /WX — all pass; four negative
  controls fail at their planted lines (C2039, C2338 ×3). ⚠ NOT tested: anything on screen.
- **Check after the build** (purged: `Tab.h` gained a data member):
  - Right-click a side panel card ▸ Filter ▸ click **Folder** (no waiting): the menu closes and the row shows ONE chip,
    the card's folder; sessions in its subfolders are listed. Right-click again: "✓ Folder", and the submenu's first
    line is checked too; a click on Folder drops the filter.
  - Rest on Folder: the submenu opens as before; its lines pick as before. Press Enter or → on Folder: the submenu
    opens, nothing is picked. On a touch screen, a tap on Folder opens the submenu.
  - Press on another line, drag onto Folder, let go there: nothing is picked. Press on Folder, drag off it, let go:
    nothing is picked.
  - Right-click a Claude tab: **Filter ›** right under Tags, with the card's lines for that session; a shell tab's menu
    has no Filter. Each line does what the card's does, and the nav line says "tab menu".
  - Collapse the panel, then pick from a tab's Filter: the panel expands with the filter applied. Turn the AI view on
    with an empty box, pick: the cards come back filtered (AI off). Type a request without sending it, pick: the AI view
    stays with the request in the box; turning AI off later shows the filter.
  - No `[exc] … Folder line …` / `_SidePanelFillTabFilterMenu` / `_SidePanelShowCardsForTabMenu` line in hooks.log.

#### A pick adds to the filter — a card's and a tab's Filter menus (2026-11-28, NOT BUILT yet)

The user's requests of 2026-11-28: "When I right click a card in sidemenu and pick filter, ALL those filters there should
not be replacing but appending themselves to existing filter", then, while it was being made, "Also tab menu context
filter should be fixed". It replaces the 11-12 "Start over" (*The card's Filter menu* above). Nothing was asked back:
"ALL" settled the one open point — Branch and Fork family held one value each, so a second pick of either would still
have replaced the first; both hold several values now — and the menu stays the regular right-click menu it was.

```
 before (11-12 "start over")                       now (a pick adds)
 row: [Running] [e2e] "login"                      row: [Running] [e2e] "login"
 a card ▸ Filter ▸ Tag: release                    a card ▸ Filter ▸ Tag: release
 row: [release]               (the box emptied)    row: [Running] [e2e] [release] "login"
 another card ▸ Filter ▸ Branch: main, then        another card ▸ Filter ▸ Branch: main, then
 a third ▸ Branch: agentmaster → [⎇ agentmaster]   a third ▸ Branch: agentmaster → [⎇ main or agentmaster]
```

- **What a line does** (`SidePanelApplyCardPick`, one rule for both menus; its answer `SidePanelCardPickOutcome`):
  - **Added** — the pick was not in the filter: it joins it, as a funnel pick would. Every other pick, every chip's switch
    and the typed text stay. A pick of a kind already picked WIDENS that kind (OR: "Running or Waiting for you", two
    folders, two tags, two branches, two families); a pick of another kind narrows the list together with the rest
    (AND). A folder already picked with its OTHER choice takes this one in its place (one folder is one pick, as in the
    folder card).
  - **Removed** — the pick was IN EFFECT (in the filter, its chip on, the row not paused): its line showed **✓**, and the
    click takes THAT pick out — one state, one tag, one folder, one branch, one family —, never the facet's other picks.
  - **SwitchedOn** — the pick was in the filter but off (its chip dimmed, or the row paused): its line showed no ✓, and the
    click switches its chip on.
  - Whatever is added or switched on also resumes a paused row (the user's "A pick resumes", 2026-11-12).
- **The check** (`SidePanelCardPickApplies`; `SidePanelCardPickPicked` for "in the filter at all"): ✓ on every line whose
  pick is in effect, several at once now (State, a Tag and Folder can all be checked); the Folder line itself and its
  submenu's first line together, as before. Judged by identity: a folder by its key AND its choice, a tag folded, a branch
  exactly, a fork family by any id it goes by. The line's tip says which of the three its click will do.
- **The typed text stays** in the filter box (the 11-12 rule emptied it, its text being a chip like the others), so the
  writer is never told that the text chip moved (`textChipMoved` false). The tab menu's "Show the result" still keeps an
  AI view whose box holds an unsent request: turning the view off would make that request the filter box's text, and the
  cards would be filtered by the words of a request nobody sent.
- **Branch and Fork family hold SEVERAL values** (`SidePanelFilters::branches`, `::forkFamiliesOf`; OR between them):
  - ONE chip each, naming them all ("⎇ main or agentmaster", "fork family: Login page or Summary panel"; among several, a
    family the registry no longer knows is named by its id's first 8 characters); its ✕ drops them all, like the State
    chip's; a Filter line takes one out;
  - the matcher lists a session on any picked branch (each still compared exactly); the families are the UNION of the
    anchors' families, worked out in ONE walk over the links whatever their number (`SidePanelForkFamilies`,
    `SidePanelWorkOutForkFamilies`), cached for the record's list of anchors (`_SidePanelForkFamilyIds`,
    `_sidePanelForkFamilyAnchors`); the chip's names are one lean registry read per picked family;
  - the **Fork family** line adds the card's own id. When the filter already names the card's family through other
    members (picked from another fork's card), those anchors are the line's too (`SidePanelCardPick::familyAnchors`, filled
    by the menu builder from the card's family): it reads ✓, and its click takes them ALL out — a family that two picks
    turned out to name (the session index read the link between them later) goes in one click, never two.
  - **Saved** (the window record's `sidePanelFilters`): ONE value exactly as before (`"branch": "main"`, `"forkFamilyOf":
    "<id>"`), so a single pick writes the file a build of the one-value record wrote. Two or more add the whole list beside
    the first: `"branches": ["main", "agentmaster"]`, `"forkFamiliesOf": [...]`. ⚠ Never the list alone and never
    `"branch"` retyped into an array (PERSISTENCE.md §17: a newer build adds a key, never retypes one): a build that knows
    only the one-value key reads — and filters by — the first value, and keeps the list as residue. The loader trusts the
    list only while its FIRST entry is the one-value key's value (the same branch exactly, the same id folded), so an
    older build's edit — another branch picked there (the head differs), the facet cleared there (no one-value key) — is
    read as that edit. The list key is asked for at every load (`StateCompat.h`'s `LookedKeys`), so a stale list is never
    kept as residue. Not caught: an older build that cleared the facet and then picked the list's first value again
    brings the list's other values back (each a visible chip the user can drop).
- **Logs:** `[nav] sidepanel filter <card menu | tab menu>: add <folder (with subfolders) | folder (exactly) | state | tag |
  untagged | branch | fork family> -> N filters on`, `... switch on <kind> -> ...`, `... take out <kind> -> ...` (the
  `start over with …` / `drop …` lines are gone); `... the Folder line's own click` and `clear (card menu)` as before. A
  failure is an `[exc] _SidePanelApplyCardFilterPick` line, and the record is left as it was (the rule edits a copy).
- **UI Automation** (E2E_TESTING.md §6.3): the ids are unchanged; a pick line's ItemStatus is "checked" while its pick is
  in effect, so several lines can be checked at once.
- **The menu still closes at each pick.** It is the shared right-click menu, and a MenuFlyout closes at every click: picks
  from one card take one right-click each. A Filter that stays open would be a popup card in the submenu's place (the
  funnel panel's recipe) — not built, not asked for.
- **Not changed:** the funnel's panel (its picks always added), the chips' ✕ and click, Pause filter / Resume filter,
  Clear all filters, the lines offered and their order, By Folder's pick history (a folder added or switched on from a
  menu goes on top; one taken out does not), the fork index's refresh at a family pick (added or switched on).
- **Tested** (no build): the m5 harness on an isolated copy of HEAD's TerminalApp folder with the six changed files
  (`TestSidePanelFilters`: +57 / −21 CHECK statements — every kind added beside a busy filter, the check, the take-out of
  one pick, the switch-on of a dimmed and of a paused pick, a folder's two lines, identity in any spelling, a family
  named through other members taken out in one click, several branches and families through the record, the matcher, the
  chips, the resume rule, the JSON — one value, several, a list an older build left stale or dropped, a list of the wrong
  type — and normalizing, the union of several families) — 16,757 checks, 3 failures, the known `TestTaskbarBadge`
  ones. `cl /Zs` with the clean Release worktree's recorded lines and a PCH rebuilt into scratch from its `/Yc` line:
  `TerminalPage.AgentSidePanel.cpp` (TerminalAppLib, `/W3 /WX` + the `/we` list) and agentmaster-cli's `Persistence.cpp`
  (`/W4 /WX`) — the only two units that include `SidePanelFilters.h` — pass; three planted controls fail where planted
  (C2039 inside the new pick handler, C2338 on a symbol only the new header and the new record have, in both units).
  ⚠ NOT tested: anything on screen, and no e2e test is written (flows/02 SP-17 and flows/23 TCM-10 are the specs).
- **Check after the build** (purged anyway: `SessionModels.h`'s `SidePanelFilters` and `TerminalPage.h`'s members changed
  — and earlier commits owe one):
  - With State set from a card, right-click a card in another state ▸ Filter ▸ State: one chip "`<a>` or `<b>`";
    right-click again: "✓ State: `<b>`"; its click leaves "`<a>`".
  - Type a word in the filter box, then pick Tag: `<tag>` from a card: the word stays in the box (its chip too) and the tag
    chip joins.
  - Folder ▸ e2e, then Folder ▸ Agentmaster on another card: two folder chips. Folder ▸ e2e (exactly) on a card whose e2e
    is picked with subfolders: the one e2e chip turns "(exactly)".
  - Branch from two cards on different branches: one chip "⎇ `<a>` or `<b>`", both branches' sessions listed; its ✕ drops
    both. Fork family from two unrelated forks: one chip naming both, both families listed; "✓ Fork family" on either
    takes only that family out.
  - Pause filter, then pick a line whose pick is in the filter: the row resumes. Dim a chip by a click, then pick its
    line: it lights again, and another dimmed chip stays dimmed.
  - From a tab's menu: all of the above, and the cards come on screen as before.
  - Restart a window filtered by two branches: both come back; `windows/<id>.json` holds `"branch"` and `"branches"`.
  - hooks.log: the nav lines read `add` / `switch on` / `take out`; no `[exc] _SidePanelApplyCardFilterPick`.

#### NOT: leave out — a ⊘ beside each row, NOT chips, the menus' Leave out, the stats circles' right-click (2026-12-05, NOT BUILT yet)

The user's request of 2026-12-05: "Suggest me via questions html tool how should we filter with a NOT, so we can NOT active
somehow". Their picks the same day, from four questions with live mockups (each page a working side panel and funnel):

| Question | Their pick | The others |
|---|---|---|
| How a NOT is set | **⊘ beside each row** — every pick row gets a ⊘ (dim until hovered); a filter can hold ✓ and ⊘ together | three-state rows (a 2nd click = NOT); an is / not switch on each chip; an "Inactive for" section for Active within only |
| The Active NOT's words | **"not active in 1 h"** — the ✓ chip's words with "not" in front | "inactive for 1 h+"; "last active over 1 h ago" |
| A NOT chip's look | **"not" + a red edge** | ⊘ on a red fill; a minus sign |
| Where else a NOT is set | **+ menu + stats circles** — a card's / tab's Filter menu gets a LEAVE OUT group, and a right-click on a stats circle leaves its state out | the funnel's panel only; + the card menu alone |

```
 funnel's panel                         chips line                                stats row
 ⌄ 🕐 Active within        not 1 h      ● 2  ● 4  ⊘● 2   7 of 12                  right-click ● Idle → ⊘● Idle 4
   ○ Any time                           [🕐 not active in 1 h ✕]  Pause filter  Clear
   ○ 15 minutes        3  ⊘
   ⊘ 1 hour            5  ⊘  ← lit      a card's right-click ▸ Filter ▸
   ○ 24 hours          8  ⊘               Folder ▸ · State: Done · Untagged · Branch: main · Fork family
   ○ 7 days           11  ⊘               ─ Leave out
                                          ⊘ Not in stoploss ▸ · ⊘ Not Done · ⊘ Not untagged · ⊘ Not on branch main · ⊘ Not this fork family
```

**THE RULE** (`SidePanelFilters.h`): every kind of filter has a ⊘ TWIN — a facet of its own (`SidePanelFacet::NotFolder …
NotForkFamily`, appended after `ForkFamily`; `SidePanelFacetTwin` pairs them) that hides EXACTLY the sessions the same ✓
pick alone would keep. So a closed session (in By State's Closed alone) is hidden by ⊘ Closed tabs and never by a ⊘ session
state, an unknown activity never by ⊘ Active within, an unknown branch never by ⊘ By Branch — the ✓ twin keeps none of them. A
⊘ narrows together (AND) with
everything else; several ⊘ of one kind each hide theirs ("not wip or bug" hides both). **A value is ✓ or ⊘, never both:**
every edit that picks one takes its twin out (`SidePanelToggleState` / `SidePanelToggleNotState`, `…Tag`, `…Untagged`,
`SidePanelToggleFlag` / `SidePanelToggleNotFlag`, `SidePanelAddFolderFilter` / `SidePanelAddNotFolderFilter`), so the newest
pick wins; normalizing a hand-edited record that holds both keeps the ✓ (`NormalizeSidePanelFilters`).

**THE RANGE** (the user's "NOT active"): ✓ Active within 24 h + ⊘ 1 h lists the sessions active today but quiet this hour.
A ⊘ window that is not SHORTER than the ✓ window would list nothing, so the newer pick replaces the older
(`SidePanelSetActiveWithin`, `SidePanelSetNotActiveWithin`), and normalizing drops such a ⊘.

- **The funnel's panel** (`_SidePanelFillFilterPanel`): every row that stands for a value — a state, a tag, Untagged, a flag,
  an Active within window (not "Any time") — gets a **⊘** at its right end (`SidePanelMakeNotButton`: the symbol font's
  U+2298, a flat square Button inside the row's Button, out of the tab order). Dim at rest (`kSidePanelNotRestOpacity`),
  bright while the pointer is over its row, **lit** (the NOT fill) while its value is left out; the row's check column then
  reads ⊘ and its words turn the NOT color (`SidePanelPaintRowWordsForNot`). Its click — or the **− key** (main or number
  pad) on a focused row — is `_SidePanelOnFilterRowNot`: each kind's pure ⊘ toggle through the one writer. A section's
  summary names its NOTs: "2 on, 1 not", "24 h, not 1 h". Ids: the row's id + `.not`.
- **The counts stay "what a ✓ click would list"**: the click picks the row's value AND lifts that value's ⊘, so a row's
  count leaves its facet and its twin out (`SidePanelPassesAllButMask(…, SidePanelFacetPairBits(…))`) — but keeps every OTHER
  ⊘ of its kind: a tag row skips a session carrying another ⊘ tag (`SidePanelFilterMatcher::CarriesOtherNotTag`), an Active
  row keeps a ⊘ window shorter than its own, a folder line skips a session another ⊘ folder covers (`OtherNotFolderCovers`),
  and the folder card offers a session a ⊘ folder hides only under the folder whose pick would bring it back. "Any time"
  drops the ✓ window alone, so it counts with the ⊘ window applied. A ⊘ tag keeps its row even when no counted session is
  left carrying it.
- **The chips** (`SidePanelFilterChips`): each ⊘ chip stands RIGHT AFTER its ✓ twin's place (folders, branch, family,
  states, tags, flags, window); its words are the twin's (`SidePanelFilterChip::text`), and the chip draws a bold "**not**"
  in the NOT color between its glyph and them, with the NOT edge (`kSidePanelNotEdge`) — the user's pick. Its whole words
  ("not active in 1 h", "not wip or untagged", "not Idle or Done") are `SidePanelChipWords`: the accessible names, never the
  nav trail. Its tooltip begins "Leaves out …". A ⊘ chip is a chip: its click switches it off and on (`offFacets`, a ⊘
  folder's own `off`), its ✕ drops its ⊘ picks alone, Pause filter pauses it, and a ⊘ added resumes a paused row
  (`SidePanelFiltersAfterPick`). Ids: `am.side.chip.notFolder.<n>`, `.notState`, `.notTag`, `.notDraft`, `.notUnread`,
  `.notPinned`, `.notFavorite`, `.notActive`, `.notBranch`, `.notFamily` (+ `.toggle` / `.remove`).
- **A card's and a tab's Filter menu** (`_SidePanelFillFilterLines`, 5b): under the ✓ lines, a separator and a disabled
  **Leave out** header, then the NOT twin of every line — **Not in `<folder>` ▸** (the card's folder and each folder above it,
  then "exactly"; a click on the line itself leaves out the card's whole working folder with its subfolders, the Folder
  line's own rule), **Not `<state>`**, **Not tagged `<tag>`** per tag (or **Not untagged**), **Not on branch `<branch>`**,
  **Not this fork family** — each with the ⊘ icon in the NOT color. The same three states as every line
  (`SidePanelApplyCardPick` on a `negated` pick): checked = in effect (its click takes the NOT out), held but off (switched
  on), else added — taking the value's ✓ out (a Fork family line takes out every anchor naming the card's family:
  `SidePanelCardPick::twinFamilyAnchors`). A ✓ line's add takes its ⊘ out the same way. A folder left out never joins By
  Folder's pick history. The 11-12 picks had declined "hide sessions like this"; this request brings it in. Ids: the stem +
  `.not`, `.not.folder`, `.not.folder.<N>`, `.not.folder.exact`, `.not.state`, `.not.tag.<folded>`, `.not.untagged`,
  `.not.branch`, `.not.family`.
- **The stats circles** (`SidePanelStats.h`): a **right-click** on a state's circle (`ContextRequested`: a mouse's right
  button, a pen's barrel, a finger's press-and-hold; marked handled) is `_SidePanelToggleStatsNotState` — the state row's ⊘.
  A left-out circle wears the NOT ring (bright while its ⊘ applies, faint while paused or its chip is off:
  `SidePanelStatsPick::NotApplied` / `NotOff`) over the NOT fill, a ⊘ before its number, and is never dimmed; its count is
  what a click would bring back; it keeps its place at 0. Every state circle's tooltip ends with what the right-click does;
  status "left out" / "left out; paused".
- **By Folder's submenu**: every folder line gets the ⊘ too (`_SidePanelOnFolderMenuNot` → `SidePanelToggleNotFolderLine`);
  a line shows ⊘ while its folder is left out, in the ⊘ pick's spelling and choice; the ⊘ folders the history lacks (a "Not
  in" from a card) are listed under the checked ones (`SidePanelFolderMenuLines`). A line's own click on a left-out folder
  picks it (its ⊘ goes).
- **The record and the window file** (`SessionModels.h`'s `SidePanelFilters`): `notFolders`, `notStates`, `notTags`,
  `notUntagged`, `notDraft` / `notUnread` / `notPinned` / `notFavorite`, `notActiveWithinMinutes`, `notBranches`,
  `notForkFamiliesOf` — each saved under a NEW key of the same name (lists from the start), so an older build keeps them as
  residue and applies none; a record with no ⊘ writes none of them. The ⊘ chips' switches go to their own **`"notOff"`**
  (`kSidePanelNotOffFacetTokens`), never into `"off"`: an older build rewrites `"off"` from the tokens it knows at every
  save, but keeps a key it never reads.
- **The fork families**: the ⊘ families' members are worked out like the ✓ families', into their own cache
  (`_SidePanelNotForkFamilyIds`, `_sidePanelNotForkFamily*` stamps); the index belt runs while either applies, and the
  closed-sessions history query carries both sets.
- **Tests:** `TestSidePanelFilters`' NOT blocks (the twins; THE RULE over 72,576 judged facts — every kind × every edge; the
  range; the edits; picked vs applied; the counts' helpers; normalizing; the chips; their click, ✕, Resume and pick; the
  JSON with an older build's view; the menu's LEAVE OUT lines; the submenu's lines) and `TestSidePanelStats`' NOT block.
- **Live checks owed** (nothing here was run on a build):
  - The funnel: ⊘ on 1 hour → the cards keep the ones quiet over an hour; the chip "🕐 **not** active in 1 h" with a red
    edge; the row's ⊘ lit, its check ⊘, its words red; ⊘ again brings them back. − on a focused row does the same.
  - ● 24 hours, then ⊘ 1 hour: a range (active today, quiet this hour); the section reads "24 h, not 1 h". ⊘ 24 hours over
    ● 1 hour: the ● goes.
  - ⊘ a tag, then ✓ another: "wip" ⊘ and "bug" ✓ in one By Tag; the bug row's count leaves out the bug+wip sessions.
  - The NOT chip's click dims it (and the list widens); its ✕ drops it alone; Pause filter dims it; a ⊘ added resumes.
  - Right-click a stats circle: the red ring and ⊘, the cards of that state gone, the circle's count kept; right-click
    again: back. No menu opens over it.
  - A card's right-click ▸ Filter ▸ Leave out ▸ Not Done / Not tagged … / Not in … ▸ (and the Not in line's own click) /
    Not on branch … / Not this fork family; ✓ on the line takes it out. The same from a tab's menu brings the cards on screen.
  - By Folder ▸ hover ▸ a line's ⊘: the folder left out, its line ⊘; a "Not in" folder from a card is listed there.
  - Restart the window: every NOT and its switch come back; `windows/<id>.json` holds the `not*` keys and `"notOff"`.
  - hooks.log: `sidepanel filter not state -> 1 filter on`, `card menu: add not state`, `stats not state`; no `[exc]`.

#### Closed tabs — By State's seventh row, and the stats line's closed circle (2026-12-24, NOT BUILT yet)

The user's request of 2026-12-24: "Add to sidemenu's filter a row for Closed Tabs which allows to only show closed tabs or
exclude filterwise closed tabs". Their answers the same day to the two questions (asked with working mockups):

| Question | Their answer | The others offered |
|---|---|---|
| Where the row sits | **Inside By State** — its seventh line, after Done; it adds up with the states (OR) and folds away with the section; the stats line's ◐ circle does the same (click, right-click) | a line of its own under By State · with the flags, narrowing like them |
| What ✓ Closed tabs does while **Closed** is off in the header | In their own words: **"it stays working as today while filter is ontop of it filtering it."** | the filter brings the closed tabs and takes them away again · the pick turns Closed on |

```
 ⌄ ● By State          Closed           ● 2  ● 4  ◉◐ 3315   3315 of 3321     ← Closed tabs picked, Closed on in the header:
   …                                    [◐ Closed ✕]  Pause filter  Clear       the closed sessions alone
   ● Done              1  ⊘             ● 2  ● 4  ⊘◐ 3315   6 of 3321        ← left out: the open cards alone
 ✓ ◐ Closed tabs    3315  ⊘             [◐ not Closed ✕]  Pause filter  Clear
```

**THE RULE.** By State has a seventh value, **Closed** (`kSidePanelClosedStateBit`): the sessions with no open tab, the ones the
header's Closed toggle (§2r) lists below the open cards.

- **It is picked like a state.** ✓ Closed tabs alone lists only them; ✓ Idle and ✓ Closed tabs list the idle cards and the closed
  sessions; ⊘ leaves them out. One chip names the picks together ("Idle or Closed", "not Closed"); its switch, its ✕, the pause
  and "a pick resumes" are By State's own, with no rule added (one more bit of `SidePanelFilters::states` / `notStates`).
- **A closed session is in Closed and in no session state**, whatever state its record carries (`SidePanelStateBitOf`): ✓ Idle
  alone hides every closed session, as before the row, and ⊘ Idle hides none.
- **The header's toggle decides, the filter narrows.** The toggle alone says whether closed sessions are in the list; the filter
  never moves it and it never moves the filter. So with Closed OFF the row counts 0, ⊘ changes nothing, and ✓ Closed tabs alone
  lists nothing — the list then ends with one dim line that says why: "No closed tabs: Closed is off in the header"
  (`SidePanelClosedOffHint`, in the closed list's last line, `am.side.history.footer`). Since 2026-12-25 the toggle has a third
  view, only closed sessions; there it is the other way round: a filter whose states keep no closed session leaves nothing, and
  the line reads "No open tabs: Closed lists only closed ones" (§2w *Closed's three views*).

**The list decides, not the query.** By State gives EVERY closed session the same verdict, so asking it per session on the
worker would buy nothing and cost the wait: a query walks the whole session index (30–350 ms on this PC, 4.6–12.4 s under load,
3,315 closed sessions). So the query is built from everything that applies BUT By State (`SidePanelHistoryQueryFilters`), and the
list update shows all of its rows or none (`SidePanelStatesKeepClosed`, through `SidePanelHistoryShownRows`: ⚠ whoever says how
many closed sessions are LISTED asks that, never the result's row count). Three things follow:

- a click on a state, on Closed tabs or on a ⊘ of theirs shows its effect in that very update;
- the rows already loaded by scrolling are there again when the closed sessions come back (the list key holds no state);
- a change of By State alone starts no query at all (`SidePanelHistoryAnswerMoved`, asked by `_SidePanelSetFilters`). Any other
  filter still asks, and so do the typed text's chip, a text emptied together with the chips (Clear), and a pick that resumes a
  paused row whose other filters or text then apply again.

**The counts.** The row's number and the ◐ circle's are one number: the closed sessions every filter but By State keeps, 0 while
Closed is off (`AgentSidePanelFilterCensus::closed`; `SidePanelStatsCounts::closed` = the query's row count). While a state pick
hides them the circle stays, dimmed, and still says how many a click brings back (before, it left the row).

**By Folder counts the closed sessions too** — a gap the row made visible: the folder card's FOLDERS YOUR SESSIONS WORK IN and the
submenu's lines counted open sessions alone, so with ✓ Closed tabs every folder read 0 although a pick listed cards. Both now walk
the list's closed sessions by the same two tests as the cards (`_SidePanelCountedHistory`, `_SidePanelClosedFilterFactsOf`); their
dots' colors come from the bands the query's worker resolved (⚠ a folder's color key probes the disk the first time it is asked:
never on the UI thread for a history's hundreds of folders).

**The look.** The tab's half-filled dot in the closed cards' gray, drawn by one helper for the row, the chip and the circle
(`SidePanelMakeClosedDot`: 8 DIPs in the row and the chip, 10 in the circle). A chip that names a session state too wears that
state's dot, as it does with several states.

**The stats line's ◐ circle** is a button like the others: the click is the row's click, the right-click its ⊘ (§2s's table).

**Saved** (`WindowRecord::sidePanelFilters`): `"closed": true` and `"notClosed": true`, keys of their own, never a word in
`"states"` / `"notStates"`. An older build writes those lists again from the words it knows and would drop the pick there; a key
it never asks for rides along as residue (PERSISTENCE.md §17). It applies such a record without the closed part. ⚠ A record that
holds nothing an older build knows reads as "no filter" to it, and its next save drops the whole object (true of the ⊘-only
records as well).

**UI Automation:** `am.side.filter.state.closed` (its ⊘ `.not`), `am.side.stats.closed` (now on the button, named "Closed, N
sessions", its ItemStatus as a state circle's), the chip's ids unchanged (`am.side.chip.state` / `.notState`).

**Tested** (no build): `TestSidePanelFilters`, `TestSidePanelHistory` and `TestSidePanelStats` (`tests_sidepanel.cpp`, 634 checks
together): the seventh bit, its words and its keys; what each mix of picks and ⊘ lists, every state open and closed; THE RULE's grid
with Closed alone and beside a state; the list's one answer equal to the matcher's over all 2,187 By State records, times the pause
and both chips' switches; the split query and list showing the very rows the whole filter would, over a grid of rows and records;
which changes ask the query again; the dim line; the circle's count equal to the funnel row's; the chips; the JSON over all 128 sets
of the seven values. 25 bugs planted one at a time in the three headers were each caught, the unplanted control passed. The whole m5
harness isolated (a `git archive` of HEAD with this change laid over it, a scratch profile): 228 tests, 19,247 checks, the 3 known
TaskbarBadge failures only. `cl /Zs` with the app's own flags (`/WX`): `TerminalPage.AgentSidePanel.cpp`,
`TerminalPage.AgentEngine.cpp` and `Persistence.cpp` (the CLI's `/W4` too) pass; three mistakes planted in the new app code failed at
their lines. The row, its two chips and the circle were DRAWN in a XAML island by the app's own `SidePanelMakeClosedDot` (100 %
scale): the half dot's center is the state dots' in the row, and level with the words in the chips. Not run: the app itself, SP-22.

**Check after the build** (PURGE: `TerminalPage.h` gained a data member in `AgentSidePanelFilterCensus`):
- Funnel ▸ By State: ◐ Closed tabs is the last row, its dot under the others', its number the closed sessions' (0 with Closed off).
- Closed on, click it: the open cards go and "CLOSED · N" starts the list, at once; the chip reads "◐ Closed"; the ◐ circle is
  ringed and the states' circles dim. Click ● Idle too: the idle cards come above, the chip reads "Idle or Closed".
- Its ⊘: the closed sessions go, the chip reads "◐ **not** Closed" with the red edge, the circle keeps its number under the ring.
- The ◐ circle: a click and a right-click do the same two things; no menu opens over it.
- Scroll deep into the closed cards, pick ● Running on the stats line, drop it: the closed cards are back at once, as many as
  were loaded, and hooks.log shows no `history query` for either click.
- Closed off with ✓ Closed tabs: an empty list with the one dim line; Closed on: the line goes and the sessions come.
- By Folder with ✓ Closed tabs: the card's folders and the submenu's lines have numbers, and a pick lists that many.
- Restart: the pick is back; `windows/<id>.json` holds `"closed": true`, and no `"states"` when it is the only pick.
- hooks.log: `sidepanel filter state -> …`, `stats state`, `stats not state`; no `[exc]`.

#### By Queue — how many prompts wait, how the queue goes, and the card's mark (2026-12-25, NOT BUILT yet)

The user's request of 2026-12-25: *"I want filters about queue, suggest via html questions"*. Their answers the same day to five
questions, asked with working mockups:

| Question | Their answer | The others offered |
|---|---|---|
| Which filters (several could be picked) | **Queued · On hold · On its way · Failed prompt · All sent · Runner paused**, and in their own words *"Add 0/1/2 queued items ... sub to Queued i guess"* | From Telegram |
| How 0, 1, 2 … look under Queued | **A line per number**: 0 · 1 · 2 · 3 or more | four small buttons in one line · a line for each number in use |
| Where they sit in the funnel | **A By Queue section**, right under By State | a line each beside the flags · a submenu like By Folder's |
| What a card shows about its queue | **A mark and a number**, at the end of its folder line | the next prompt's words · nothing, as before |
| Where else | **Counts line + right-click menus** | the counts line alone · nowhere |

```
 ⌄ ⏳ By Queue           1 on, 1 not      ┌─ card ─────────────────────────────┐
 ✓   ⏳ Queued                 8   ⊘      │ Fix the login                      │
         0                 1358   ⊘      │ ● waiting for you   created 4d1h … │
 ✓       1                    5   ⊘      │ app / main            ✕ failed ⏸ 3 │  ← ✕ failed (red) · ⏸ N on hold (amber)
 ✓       2                    2   ⊘      └────────────────────────────────────┘    · ⏳ N on its way (light)
 ✓       3 or more            1   ⊘
     ⏸ On hold                8   ⊘      ● 2  ● 4  ◐ 3315  ⏳ 8   3321 sessions   ← the counts line's ⏳, last
     ▶ On its way             0   ⊘
 ⊘   ✕ Failed prompt          2   ⊘      [⏳ queued ✕] [✕ not failed prompt ✕]     ← the chips, after the states' chip
     ✓ All sent             245   ⊘
     ⏸ Runner paused        111   ⊘
```

**TWO FILTERS IN ONE SECTION**, because they answer two questions (`AgentMaster/SidePanelQueue.h`):

- **How many prompts wait** (`SidePanelFacet::Queued`). Every session is in exactly one number, 0 · 1 · 2 · 3 or more. **Queued** is no
  value of its own: it stands for the three that are not 0. It shows ✓ with all three picked and – with one or two; a click picks the
  missing ones, the next one drops them all, and 0 is never touched. The section's "2 on" counts a full Queued as one pick.
- **How the queue goes** (`SidePanelFacet::QueueState`): five statuses. A session can be in several (a failed prompt, two more on hold
  behind it, a paused runner) or in none.

Picks of one question add up (OR); the two narrow the list together (AND): 2 and On hold lists the sessions with two prompts waiting
that nobody sends. Each row has its ⊘, and each question its chip, its switch and its NOT chip, by the rules of every other filter. A
⊘ status hides every session in it, whatever else it is in, so a status row's count leaves out a session that ANOTHER ⊘ status still
hides (`OtherNotQueueStateHides`).

| Status | A session is in it when |
|---|---|
| **On hold** | a prompt waits, and nothing sends it until somebody acts |
| **On its way** | a prompt waits and goes by itself: after the running turn, within a minute (the 40 s settle), or once its voice note is written out |
| **Failed prompt** | the LAST message that went to the session is a queued prompt that did not arrive. Whatever is sent or typed after it clears it: whoever wrote that saw the session, and a failure nobody could clear would keep its card there for good. "Last" is by the time it went, not by its place (Send now can send the third prompt first) |
| **All sent** | nothing waits, and the last queued prompt was sent; never for a session nobody queued for |
| **Runner paused** | the session's own runner is Paused, whatever paused it (also a pause that ends by itself, shown elsewhere as "Paused → Auto"), with or without a prompt waiting. Not Pause all, and never a Codex session: it has no runner |

**ON HOLD IS THE RUNNER'S OWN ANSWER** (`WhyQueueHolds`, `AgentMaster/QueueGlance.h`): the twin of the scheduler's `DecideAdvance`, in
its order, so the reason a card gives is the first one the runner meets. A hold stays until somebody acts: Pause all, the runner's
pause (named by its cause, DELIVERY.md §22), a closed tab, a tab that has not started, an approval or an answer the session waits
for, an error, a Claude that has ended, the run's limit of prompts, an input box that is not on the screen, a prompt that only Send
now sends, an open question. What passes by itself is none: the running turn, the settle, a prompt just sent, a delivery in flight,
the user's typing, a voice note still being written out. ⚠ A new hold in `DecideAdvance` needs its place there, or a queue that
stands still reads "on its way"; `TestSidePanelQueue` runs both over 23,040 sessions and fails when they part.

**HOW A LIST KNOWS.** The panel judges up to a thousand sessions twice a second, and a queue holds up to 200 prompts with their whole
texts, so no list copies or walks one. The registry works each queue out AT A GLANCE once per write of its record (`QueueGlanceOf`:
how many wait, what kind of prompt goes next, how the last one fared; cached on the record, dropped by `Mut()`) and hands it out with
every copy that leaves the queue out (`SessionInfo::queueGlance`: `GetWithoutQueue`, `GetForCards`, the three card snapshots). ⚠ Read
it through `QueueGlanceFor`: the member is empty in a FULL copy, whose queue says it all. The closed list's worker counts its queued
sessions itself (`AgentSidePanelHistoryResult::queued`), so the list update never walks thousands of closed rows.

**THE CARD'S MARK** (`_SidePanelApplyCardQueue`, `am.side.queue.<key>`): at the right end of the folder line, `✕ failed` in red, then
`⏸ N` in amber (on hold) or `⏳ N` in light gray (on its way). Both when both are true, the usual case: a failure pauses the runner, and
the rest of the queue waits behind it. The folder's words give it room and end in "…"; the mark is never cut. A card with neither has
no element for it. ⚠ Its line height is fixed (13 DIPs, under the folder line's own) whatever fonts its signs come from: the virtual
list counts every card as one height (§2f). Resting on it lists the prompt that failed, how many wait, what holds them or when they
go, and the first eight prompts (`SidePanelQueueTip`: the session's whole record, read once at the hover); meanwhile the card's own
tooltip stays quiet, the tag strip's "+N" recipe (§2b), and a press still selects the card. Closed cards and the AI view's result
cards wear it too.

**THE COUNTS LINE'S ⏳** (§2s) comes last, after the closed circle, while something waits: the Queued row's number, its click the
row's click, its right-click the row's ⊘. It answers to By Queue's numbers alone: ringed with all three picked, plain with one or two,
dimmed when "0" alone is picked; a state pick never dims it. ⚠ A queued session is in its state's circle as well: the circles add up
to the list WITHOUT the ⏳.

**A CARD'S AND A TAB'S FILTER MENU** (*The card's Filter menu* above): one line after State, "Queue: on hold", for the ONE status that
says most (failed prompt, on hold, on its way, runner paused, all sent, in that order; `SidePanelQueueMenuState`), and "Not on hold"
under Leave out. No line for a session in none.

**PAUSE ALL** puts every waiting prompt but the phone's on hold, and no session changes to say so: the pause's listener asks for a
list update (`_ApplyGlobalPauseShown`), so the marks turn in every window.

**Saved** under keys of its own (`"queued"`, `"queue"`, `"notQueued"`, `"notQueue"`: lists of the words `0 1 2 3+` and `hold way failed
sent paused`; `"queueOff"`: its chips switched off), for the reason `"notOff"` has one: an older build writes the lists it knows again
from the words it knows. The section's fold is the word `queue` in `sidePanelFilterSections` (*The sections remember* above), folded
by default like By State.

**Logs:** `[nav] sidepanel filter <queued | not queued | queue status | not queue status | stats queued | stats not queued> -> …`, and
`queue status` in the card menu's and the tab menu's own lines.

**UI Automation:** `am.side.filter.section.queue`; `am.side.filter.queued` and its numbers `am.side.filter.queued.<0|1|2|3+>` (named
"2 queued"); `am.side.filter.queue.<hold|way|failed|sent|paused>`; each + `.not`. Queued's ItemStatus is `partly checked` with some of
its numbers. The chips `am.side.chip.<queued|queue|notQueued|notQueue>`, the circle `am.side.stats.queued` ("Queued, 8 sessions"), the
menu lines `<stem>.queue` and `<stem>.not.queue`, the mark `am.side.queue.<key>`; a card's ItemStatus says "queue: a prompt failed,
3 prompts wait, on hold".

**The fleet that day** (production, 1,366 open tabs): 8 with a prompt waiting, every one of them on hold; 111 runners Paused; 2 failed
prompts with nothing sent since; 245 all sent.

**Tests** — written, NOT run, and nothing compiled (the user's rule of 2026-12-24: no tests or builds unless asked):
`TestSidePanelQueue` (`tests_sidepanel.cpp`): the tables and their stored words; the glance, and the registry's copies carrying it;
the verdict against `DecideAdvance` over the grid, reason by reason, every reason met; the facts, the mark, its words and its whole
tooltip; the edits, the matcher, each row's count held to what its click lists (96 records × 10 rows), the chips, the record's JSON
over every set of values, the menus' line, a closed session. `TestSidePanelStats` gained the ⏳ circle, `TestSidePanelFilters` the four
facets and the fourth section, `TestAppSettings` its word. Not written: an e2e test (flows/02 SP-26 is the spec).

**Check after the build** (PURGE: `SessionModels.h`, `SessionRegistry.h` and `TerminalPage.h` gained data members):
- Funnel: **By Queue** under By State, folded; open it: Queued with four numbers one level deeper, then five statuses with their signs.
  0 + 1 + 2 + 3 or more = the sessions listed; the numbers start under the word "Queued".
- Click Queued: the three numbers check, the chip reads "⏳ queued", the ⏳ circle is ringed. Click 2: Queued shows –, the chip reads
  "1 or 3 or more queued", the ring goes. ⊘ on Failed prompt: the chip "**not** failed prompt" with the red edge.
- Queue a prompt in a session whose runner is Paused: its card shows an amber `⏸ 1` at once. Set the runner to Auto while a turn runs:
  `⏳ 1`. The card is as tall as before, and on a narrow panel the folder ends in "…" while the mark stays whole.
- Rest on the mark: the reason and the prompts, and nothing else opens over it, with Sum on and off; a click there selects the card.
- Pause Prompt Queue Runner on the Agent Manager: every ⏳ turns into an amber ⏸ in every window, and back.
- The ⏳ circle: a click and a right-click do what the Queued row and its ⊘ do; ● Running picked leaves it undimmed.
- A card's and a tab's right-click ▸ Filter: "Queue: …" under State, "Not …" under Leave out; none for a session without a queue.
- Closed on: a closed session with a waiting prompt shows ⏸ and is counted. AI search: a result card of a queued session shows it too.
- Restart: the picks are back; `windows/<id>.json` holds `"queued"` / `"queue"` in `sidePanelFilters`.
- No `[exc] _SidePanelRefreshQueueTip`, `_SidePanelToggleStatsQueued` or `_ApplyGlobalPauseShown (side panel)` line in hooks.log.

### 2m. The collapsed strip hides itself — it floats in when the pointer comes within 40 DIPs (2026-11-12; in dev 0.0.1.45 and production 0.8.0.16)

> **2026-11-20: the strip became the LEATHER CARD (§2q)** — 12 × 40 DIPs, 80 DIPs below the content's top, the whole card
> the button — and the reach became the user's 25 DIPs. The rule below holds for the card: read "the strip" as "the
> card", "the chevron" as "the card", and 20 / 40 / 60 DIPs as 12 / 25 / 37.
>
> **2026-11-27: the reach narrows (§2t)** — a window whose panel went unopened for more than 5 days of use brings the card in
> only within 15 DIPs of the card itself; the whole-edge "near" below is the reach of its first 5 days. The rule's events are
> unchanged.

The user's request: "When sidemenu is collapsed, we get a small strip with a button. The strip should autohide. If mouse
comes close by 40pixels the strips appears." Their answer the same day to the one design question (asked with three live
mocks of the window, each following the mouse):

| Question | Answer |
|---|---|
| What comes back when the pointer is near: only the button as a small handle, the whole strip floating over the terminal's edge, or the strip in its own column again (the terminal 20 px narrower at every show) | **"The whole strip, floating"** — "and button inside" |

```
 collapsed, the pointer elsewhere                     the pointer within 40 DIPs of the strip's place
┌ tab row ───────────────────────────────────┐       ┌ tab row ───────────────────────────────────┐
├────────────────────────────────────────────┤       ├──┬─────────────────────────────────────────┤
│● I'll look at how the collapsed side panel │       │  │I'll look at how the collapsed side panel│
│                                            │       │  │                                         │
│● Read(src/cascadia/TerminalApp/…)          │       │[»]Read(src/cascadia/TerminalApp/…)         │  ← the strip, 20 DIPs, OVER the
│  ⎿  Read 412 lines                         │       │  │ ⎿  Read 412 lines                       │    terminal's first columns; the
│                                            │       │  │                                         │    terminal keeps its width
└────────────────────────────────────────────┘       └──┴─────────────────────────────────────────┘
 the terminal has the whole width                      │←20→│←── 40 ──→│  (the reach: 60 DIPs from the edge)
```

- **A collapsed panel takes no column.** `_SidePanelApplyLayout` gives the panel's column 0 px while collapsed (it was
  the strip's 20), so the content has the whole width whether the strip shows or not. The strip is
  `_sidePanelStripHost`: a child of `ContentArea` of its own, spanning all three columns, 20 DIPs wide
  (`kSidePanelStripPx`), aligned to the docked edge and appended LAST, so it draws over the tab content's edge. It is
  never a child of `TabContent` (every tab switch clears that grid). A strip in a column that came and went would resize
  the terminal — and re-lay Claude's screen — at every pass of the pointer along the edge: the third mock, not chosen.
- **What it is made of**: the panel's dark band (`#2E2E2E`, a CHILDLESS `Border` that takes no input) and, over it, the
  centered column with the expand chevron (the same `Button`, `am.side.expand`; » docked left, « docked right). It is a
  surface root of its own now, so it sets `RequestedTheme(Dark)` itself.
- **Hidden by opacity, never by `Visibility`.** While the panel is collapsed the strip host stays `Visible` and is
  hidden with `Opacity 0` + `IsHitTestVisible false` (the board card's hover button does the same); an implicit
  `OpacityTransition` of 120 ms fades it both ways (no Storyboard). So the chevron keeps its rectangle in the UI
  Automation tree: the e2e driver's `strip_button().click()` moves the real pointer there, which brings the strip in
  before the press; a screen reader's Invoke works on a hidden strip. UI Automation reports no opacity, so the chevron's
  ItemStatus reads `hidden` while the strip is hidden and is empty while it shows. The host is `Collapsed` only while
  the panel is expanded.
- **Near** (`SidePanelStripPointerNear`, pure): the pointer is inside the content area and at most
  `kSidePanelStripRevealDistance` = **40 DIPs from the strip** — measured from the strip's inner edge, so 60 DIPs from
  the docked edge of the content, inclusive. Only the horizontal distance counts: the strip is as tall as the content,
  so any height along that edge is near. A pointer outside the content area is never near — over the tab row, or past
  the window's edge: the strip's edge is usually the window's own, and a pointer that left through it must hide the strip.
- **The rule** (`NextSidePanelStripReveal`, pure; the strip's state is two flags, `shown` and `dismissed`):

  | Event | What the strip does |
  |---|---|
  | The pointer ARRIVES near it: a move, no button held, by a mouse or a pen in range | shows |
  | The pointer stays near | stays |
  | The pointer is away | hides, armed for the next approach |
  | A drag passes by (a move with a button held: a text selection dragged to the first column) | stays hidden, and stays away until the pointer has left and come back |
  | A press beside the chevron | hides at once — the band takes no input, so the press reaches the terminal's first columns (docked right: its scroll bar) — and stays away until the pointer has left and come back |
  | A press on the chevron | stays (its click expands the panel) |
  | A finger's tap near the edge (a finger cannot hover) | shows; a tap beside the chevron hides it; nothing else hides it |
  | The watch finds the cursor away (below) | hides, or arms a strip that had stepped aside. It never shows the strip |
  | Just collapsed | shows for 1.5 s wherever the pointer is (`kSidePanelStripCollapseLingerMs`), so the user sees where the panel went; a press anywhere but the chevron ends that at once |

- **Where the pointer is** — from the **message loop** for moves, from XAML for presses (UI_THREAD.md §20f, the owner's
  pick "The loop feeds both watches", 2026-12-04). A handler on an ancestor with `handledEventsToo` costs EVERY pointer
  move over the terminal a XAML raise (60–90 µs each in a VM, `tools/xaml-pointer-watch-probe`), so the card's two
  `ContentArea` handlers (`_sidePanelStripMoveHandler` / `_sidePanelStripPressHandler`, boxed once at the build; the
  terminal marks its moves and presses Handled, hence `handledEventsToo`) are attached ONLY while the panel is collapsed
  (`_SidePanelUpdatePointerWatch`, from every `_SidePanelApplyLayout`):
  - **Moves:** while collapsed the page answers `ContentPointerMovesWanted` true (raising
    `ContentPointerMovesWantedChanged`), and the window host's message loop hands it every `WM_POINTERUPDATE` of the
    window before XAML dispatches it (`WindowEmperor::_routeLoopPointerMove` → `AppHost::OnLoopPointerMove` →
    `TerminalWindow` → `TerminalPage::ContentPointerMoved`, in the island's DIPs). The page subtracts the area's cached
    origin in the island (`_sidePanelAreaOriginX/Y`: re-read at every layout apply while collapsed, corrected at every
    press from the event's two points) and judges only a move inside the area, as the old handler heard only those.
    The XAML move handler is the fallback: attached at a collapse only until the loop's first move reaches the page,
    which removes it for the window's life (`_sidePanelLoopFeedsMoves`).
  - **Presses:** the XAML press handler, while collapsed (it needs the event's own source: a press on the card's button).
  - One judge for both (`_SidePanelStripJudge`: the day of use first, then "near" under the window's reach, the rule).
  ⚠ A move over a popup above the area, or over the floating tab row, now counts (the loop sees every move of the
  window; the old handler heard only those that bubbled to `ContentArea`): harmless, the card's zone is the area's edge.
- **The watch** (`_SidePanelStripWatchTick`, a 200 ms `DispatcherTimer`): a pointer that leaves the window sends the
  content area no further event, so while the strip shows — or waits for the pointer to leave — the watch reads the mouse
  cursor (`_SidePanelStripCursorNear`: screen px → the window's client px → island DIPs → `ContentArea`-local,
  `_DockProbeHit`'s recipe) and applies the "away" half of the rule. It runs in those two states only: a hidden, armed
  strip runs no timer. When it cannot read the cursor it changes nothing. It never runs after a finger (the cursor is
  not where the finger was): a tap elsewhere hides a strip a tap brought in, and the next mouse or pen event over the
  content starts the watch again.
- **Nothing is persisted and nothing is logged per show or hide**: the collapsed flag is saved as before (§4), and a
  window that opens collapsed starts with the strip hidden. `~TerminalPage` stops the watch.
- **The words**: the `⋯` menu's **Collapse the side panel** tip says the strip hides itself and which edge of the
  terminal area brings it back — the one place that can tell a first-time user where the panel went.
- **What the strip covers while it shows**: docked left, the terminal's first 20 DIPs (two text columns); docked right,
  its scroll bar and the right end of the tab's badge (TAB_OVERLAY.md). A press there goes through and sends the strip
  away; the pointer leaving the 60 DIPs hides it.
- **Cost**: one flag read per pointer event while expanded; while collapsed one position read and the pure rule per
  event, and writes only when the strip's state changes; one composition node for the strip (its opacity transition).
- **Tested** (no build): `TestSidePanelStripReveal` (`tests_sidepanel.cpp`, 78 checks and 6 `static_assert`s) — the
  geometry (the 60 DIP boundary inclusive from both docks, any height, never outside the area, an unmeasured area, NaN /
  negative / infinite inputs, a seeded mirror sweep of 20,000 points), every named case of the rule's table, all 288
  combinations of its inputs against a second statement of the rule plus six invariants (never shown and stepped aside at
  once, the watch never shows, a mouse press never shows, nothing appears while the pointer is away, a press on the
  chevron changes nothing, an away pointer always leaves it hidden and armed), and one user's visit event by event.
  Twelve one-line mutations of the header (the boundary exclusive, the reach without the strip, outside the area
  counting, the watch showing, a drag showing, a dismissed strip returning at once, a press beside the chevron keeping
  it, a press on the chevron hiding it, a mouse press showing it, the linger ignored, the watch judging after a finger,
  "away" keeping the dismissal) each fail the test — four at a `static_assert`, eight on a named check — and the
  unmutated header passes through the same script. The whole m5 harness on an isolated copy of 2c4736020 plus the four
  changed files, on a scratch profile: 12,882 checks, the 3 known taskbar-badge failures only. `cl /Zs` in a shadow of
  2c4736020 against the Release worktree build of ad89700e3 (§2j's recipe; no `.idl`, `.xaml` or `pch.h` changed
  since): `TerminalPage.AgentSidePanel.cpp`, `TerminalPage.AgentEngine.cpp` and the 15 other units that include
  `TerminalPage.h` (`TerminalPage.cpp`, `TabManagement.cpp`, the nine other `TerminalPage.Agent*.cpp`,
  `AppActionHandlers.cpp`, `ActionPreviewHandlers.cpp`, `TerminalWindow.cpp`, `AppLogic.cpp`) all pass; three controls
  planted in the new code failed as they must (an undeclared name in `_SidePanelStripOnPointer`: C2065 at its line; a
  probe on `kSidePanelStripRevealDistance`: C2338, so the new header is the one read; a wrong argument count for
  `_SidePanelStripApply` in `_SidePanelStripWatchTick`: C2660). The bytes checked are the bytes committed (compared
  file by file). The e2e test `test_side_panel.py::test_collapsed_strip_hides_itself` (flows/02 SP-16 phases 1–6,
  `needs_fix("SP-F4")`) is written and collects, never run (it needs a build). Not seen on screen: what the strip looks
  like over a real terminal, the fade, and that UI Automation reports the opacity-hidden chevron as on screen are
  checks for the first build (below).
- **Check after the build** (purged: `TerminalPage.h` gained data members):
  - Collapse the panel (`⋯` ▸ Collapse the side panel): the terminal takes the whole width; the strip shows over its
    edge for about 1.5 s, then fades out. Click into the terminal during that time: the strip goes at once.
  - Move the pointer toward the docked edge: the strip fades in when the pointer is 40 DIPs from it (60 from the edge),
    at any height; the terminal's text does not move. Move away: it fades out.
  - Move the pointer out of the window through that edge: the strip goes within about a third of a second.
  - With the strip showing, click on its band beside the chevron: the strip goes, the click lands in the terminal (the
    caret / a selection starts there), and moving the pointer near the edge does not bring the strip back until the
    pointer has gone more than 60 DIPs away and returned.
  - Drag a text selection from the middle of the terminal to its first column: no strip appears during the drag, nor
    after the release until the pointer has left the edge and come back.
  - Click the chevron: the panel expands; its tooltip still opens after 3 s of rest on it.
  - Dock on the right, collapse: the same at the right edge, the chevron reads «; the scroll bar under the strip still
    takes a press (the strip goes).
  - The Agent Manager page (Home) with a collapsed panel: the strip floats over the page's edge the same way.
  - A window that opens with its panel collapsed shows no strip until the pointer comes near.
  - Inspect / Accessibility Insights: `am.side.expand` is in the tree while the strip is hidden, ItemStatus `hidden`;
    empty while it shows; IsOffscreen false in both states. The e2e flows that collapse and expand (SP-06, SP-10, the
    restart) depend on that last fact: their real click on the chevron refuses an element reported off screen.
  - No `[exc] sidepanel strip: …` line in hooks.log.

### 2n. The note glyph — a session's note, and the full session card on it (2026-11-16, NOT BUILT yet)

The whole feature is [`SESSION_NOTES.md`](SESSION_NOTES.md); what it changes on the cards (§4c there):

- **The band** of a card whose session has a note holds a small QuickNote glyph right after the title, left of the tag
  ribbons: the band grid is now `[ title * ][ note glyph Auto ][ tag strip Auto ][ pushpin Auto ]` (the strip moved to
  column 2, the pushpin to column 3) and exists while the card is noted, tagged or pinned. The card's height and stride
  do not change (§2f). `AgentSidePanelCardModel::hasNote` comes from a per-row cache refreshed by `SessionNotesEpoch()`
  (`_sidePanelNoteById`, the tags cache's recipe, §2b); the periodic tick has a notes belt. The card's ItemStatus reads
  `note`; the glyph is `am.side.note.<sid8>`.
- **Resting on the glyph** (160 ms) opens the session's FULL rich card — the tab's card, the note right under its title
  — beside the panel, through the TAG HOVER PANEL's Popup recipe, never a ToolTip host (the §2d host never opened on
  these cards: SP-K2). The pointer may cross into the card (a 300 ms grace close it cancels); the wheel scrolls its
  summary. The glyph is a tooltip-free zone for the card, like the ribbons (§2b): its entry closes the card's own tip and
  detaches the "Sum" off ToolTip. The card closes with its glyph when the note is removed (an element removed under the
  pointer is not sure to raise its `PointerExited`), and with its card when the card leaves the list.
- **The card's own 4 s tip** does not carry the note (the user deferred it: "Defer, i think its like the Full Session
  Card if Sum is off.").
- **The session menu** of every card has "Set Note… (F3)" / "Edit Note… (F3)" right under Rename.

### 2o. Rename on the card — a floating rename card (2026-11-18, NOT BUILT yet)

The user's report: "In sidemenu, the rename function doesn't work. please refactor the sidemenu's rename to be at the card
and update all (tab, telegram, like a regular rename does)". The cause: a card's right-click menu is the Agent Manager's
shared session menu (§2), and its **Rename** opened the Explorer tree's in-place editor (`AgentManagerContent::
_OnRenameSession`), which lives on the Agent Manager page — hidden behind the terminal tab the panel sits beside, so
nothing showed until the page was opened with Home (`BuildSessionMenuFor`'s documented caveat). Their pick the same day,
from three rendered mockups (the title band turning into the box · a box under the band · a floating card): **Floating
rename card**.

```
┌──────────────────────────────────────────┐
│ Fix the flaky login test               ▮ │  ← the side panel card: right-click ▸ Rename
│ ● Waiting  created 4d1h, active 2m4s ago │
│ webapp / fix-login                       │
└──────────────────────────────────────────┘
┌──────────────────────────────────────────────────┐
│ ✎  Rename · Fix the flaky login test             │  ← the rename card, floating under it
│ ┌──────────────────────────────────────────────┐ │
│ │ Fix the flaky login test                     │ │  ← the whole title, selected: the first key replaces it
│ └──────────────────────────────────────────────┘ │
│ Enter: rename · Shift+Enter: new line · Esc: cancel │
│                              [ Cancel ] [ Rename ] │
└──────────────────────────────────────────────────┘
```

- **What opens it.** The shared session menu's host (`AgentManagerContent::SessionMenuHost`, §2j / §2k) has two more
  optional members, `rename` and `renameTip`. When `rename` is set, the menu's **Rename** item calls it (after the menu's
  one-tick defer) instead of the content's `_OnRenameSession`, reads **Rename** — no "(F2)": F2 renames the focused TAB,
  which need not be the card's session — and shows `renameTip` (what the card does, and its keys). The side panel's
  session cards and its AI search result cards of OPEN sessions set both, each holding its card weakly (the card's subtree
  owns the menu); the Triage Board card, its ⋯ button and the Explorer tree row pass no host and keep the tree editor.
- **The open** (`_SidePanelOpenRenameCard`): the card's place is read at the click (the list edits its cards in place
  and virtualizes them, so the clicked card can be recycled by the next tick); one tick later the rename card is filled
  from the session as it is then (one lean `GetWithoutQueue`): the header "Rename · <the title's first line>", the box
  the whole title with every line break respelled as the TextBox's lone CR (`SessionTitleBoxText`: an LF shows as no
  break at all), so a two-line title shows both lines. One more tick later the box takes the keyboard with the whole
  title selected — the first key replaces it, the tab renamer's and the tree editor's way. A session closed since the menu
  opened opens nothing. A card open for ANOTHER session renames that one first (what was typed is never dropped); Rename
  again on the same session keeps what is typed.
- **The card** (`_SidePanelEnsureRenameCard`, built once): a Root()-parented `Popup` in the note editor's look
  (SESSION_NOTES.md §3c) — 300 DIP wide, `#262626` with a `#3A3A3A` border, always dark — under the side panel card's
  bottom-left, moved inside the window near its right or bottom edge (where it then covers its anchor, as the note
  editor does). The box wraps and grows to about five lines (`kSidePanelRenameBoxMaxHeight`), then scrolls its text.
  **Rename** wears the Agent Manager's accent blue (`PaintHoldButton`, so the color holds through hover and press), as in
  the mockup; **Cancel** the default face; both tips wait 3 s (`kSidePanelButtonTipDelay`).
- **The keys.** **Enter** renames and **Esc** cancels, both on the KEY-UP and only for a key whose key-down the card saw
  (the box arms Enter, the card's hook arms Esc): closing on the key-down would hand the keystroke's CR / ESC to the
  terminal that gets the keyboard back — a submit, an interrupt (TCM-K2). Enter without Shift is claimed in the box's
  TUNNELING `PreviewKeyDown`, before the box inserts a line break; an Enter on a focused button is that button's own
  click. **Shift+Enter** starts a new line: the box is `AcceptsReturn`, because a title can have two lines (187 of
  production's 1,731 titles on 2026-10-18 had a lone-CR break) and a single-line box shows and returns only the first
  line — its commit would cut the second one off. (The picked mockup called the box "one-line": it stays one line tall
  until a title needs a second.)
- **A press outside the card renames** (the mockup's "a click outside renames"; a tab rename's "clicking away always
  commits"): one handledEventsToo `PointerPressed` hook on Root(), inert while the card is closed, tells inside from
  outside with the bounded `AgentIsUnderElement` walk. A tab switch renames too (`_ApplyAgentTabSelection`, beside the note
  editor's close), and so does a collapse of the panel (a belt: the press on ⋯ already did it). **Cancel** drops the edit.
- **The commit writes only a change** (`AgentMaster/SessionTitleEdit.h`, pure — `SessionTitleToCommit`): the typed text
  without the spaces, tabs and line breaks at its ends (the set every rename path trims), its inner breaks kept. A blank
  box renames nothing (a title never goes empty). A text equal to the title the card OPENED with, its line breaks spelled
  any way (CR, LF, CR LF), renames nothing: a card closed untouched never rewrites a title for its breaks, and never undoes
  a rename made meanwhile on the tab, in another window or from Telegram; an edit wins like any later rename. A case-only
  change is a rename.
- **The rename is the one rename seam**, `TerminalPage::_RenameClaudeSession` (Rule #11), on its own dispatcher tick after
  the close (a close runs inside a key-up, a press or a tab switch): the registry title, which sessions.json saves and
  every window's cards, Triage Board and Explorer tree follow; this window's tab title at once (pinned, so the tab →
  registry mirror does not echo it), and the tab of a session another window hosts re-pinned there by that window's
  registry observer (`_SyncClaudeTabTitleFromRegistry`); the Telegram topic's name through the bot's topic sync (a `Rename`
  op once the session's title differs from the topic's, MESSAGING.md §21); a pending AI title stands down (the title
  moved, AI_TITLES.md); a window whose caption follows the focused tab shows the new title. This window's card list
  updates at once, past the drain's 500 ms throttle (`_SidePanelRenameSession`, the pin's way), so the card shows its new
  name while the user watches; behind the AI view the result cards refresh at once. A session closed meanwhile is renamed
  all the same (its record — the Sessions page's Edit Title renames closed sessions too); one gone from the registry is not.
- **The keyboard** goes back where it was when the card opened — normally the terminal beside the panel — when the card
  held it at the close (TCM-K2: `AgentCaptureFocusReturn` at the open, `AgentPanelHoldsKeyboard` before the close,
  `_ReturnKeyboardAfterPanel` after it); a press that closed the card keeps the focus that press gave.
- **Log:** `[nav] sidepanel rename card open <sid8>`; `[nav] sidepanel rename card close (<why>, <outcome>) <sid8>` — why:
  enter · esc · click outside · tab switch · rename button · cancel · panel collapsed · another session's rename; outcome:
  renaming · unchanged: nothing renamed · blank: nothing renamed · dropped —; then the seam's own `[nav] rename <sid8> ->
  "<title>"`. `[focus] the side panel's rename card closed: …` when it gave the keyboard back; `[sidepanel] rename card:
  <sid8> is gone from the registry (nothing renamed)`; `[nav] sidepanel rename card <sid8>: not opened (the session was
  closed or is gone)`.
- **Ids** (E2E_TESTING.md §6.3): the menu item `am.sessionmenu.rename` (on every surface), the card's `am.side.rename.box`,
  `am.side.rename.ok` and `am.side.rename.cancel`. The box is named by its placeholder, "The session's new title".
- **Tested** (no build): `TestSessionTitleEdit` (`tests_sidepanel.cpp`, 34 checks) — the trim, the box's CR breaks, the
  line-break-blind comparison, the commit's verdict (blank; untouched; an LF- and a CR LF-stored two-line title handed back
  with CRs; an edit; a case change; a second line added; two lines joined; an untitled session) and the header's first line.
  The whole m5 harness, isolated (HEAD + only this change, in a scratch folder with its own profile): 14,071 checks on
  3b7131d0d (13,826 on b1f8164e2), the 3 known TaskbarBadge failures only; a negative control (the comparison made
  line-break-sensitive) failed exactly the 3 line-break checks. `cl /Zs` against the 2026-11-10 Release worktree build's PCH (`Q:\tmp\am-release-wt`, ad89700e3), on
  a shadow of HEAD + this change: `TerminalPage.AgentSidePanel.cpp`, `AgentManagerContent.Tree.cpp`,
  `TerminalPage.AgentEngine.cpp` and `AgentManagerContent.cpp` pass; an unknown name planted in the rename card's build
  and one in the menu's host call failed at exactly those lines; `TerminalPage.AgentNotes.cpp` and `TerminalPage.cpp`
  fail with HEAD's own headers too, on members newer than that build's generated projection (the note action and
  `AgentNoteVisible`, `TabRowMenuButton`) — the same errors with and without this change. No e2e test is written (SP-18).
- **Check after the build** (a PURGED build: `TerminalPage.h` gained members and `AgentManagerContent.h`'s
  `SessionMenuHost` gained two): flows/02 SP-18 — right-click a card ▸ **Rename**: the card opens under it with the title
  selected; Enter renames (the card's band, the tab, the Agent Manager page's board and tree, another window's tab with
  the list on GLOBAL, the Telegram topic within a sync tick); Esc cancels and claude gets no ESC (a running turn keeps
  running); a click into the terminal renames and keeps the terminal's focus; Shift+Enter makes a two-line title, which
  reopens with both lines; an emptied or untouched box renames nothing (`blank` / `unchanged` in the close line); Ctrl+Tab
  renames; a card near the window's bottom or a right-docked panel keeps the rename card inside the window; an AI search
  result card of an open session opens the same card; the board card's and the tree row's Rename still open the tree's
  editor and read "Rename (F2)". No `[exc] _SidePanelOpenRenameCard`, `[exc] _SidePanelCloseRenameCard`, `[exc]
  _SidePanelRenameSession` or `[exc] session menu: Rename` line in hooks.log.

### 2p. Background cards — a Claude Code background session no tab shows sticks below its parent's card (2026-11-18, NOT BUILT yet)

The user's report: `/fork <text>` left a card "with guid as title" that had no tab and that a double-click could not
open (the whole incident: OBSERVER.md §21). Their pick the same day, from three rendered options (a card that opens
it · the External column only · a named card that cannot open): **Card that opens it**, with the note "the card should
be sticky below the parent card".

```
┌──────────────────────────────────────────┐
│ gaprush                                  │  ← the tab the /fork was typed in (it follows its moved conversation)
│ ● Running  created 1d, active 2s ago     │
└──────────────────────────────────────────┘
┌──────────────────────────────────────────┐
│ ⑂ Can text be fixed size and not res…    │  ← the forked task: Claude Code's own name for it, always right below
│ ● Needs approval                         │
│ background · gap-label-zoom / gap-label… │  ← "background ·" — no tab shows it
└──────────────────────────────────────────┘
```

- **Which cards:** a record the Fleet Observer marks `SessionInfo::bgDetached` — a Claude Code background job that no
  tab of ours shows (the task a `/fork` spun off, a `/bg` session nobody has open). Its title is Claude Code's name for
  the job, followed across Claude Code's renames until somebody renames the card (OBSERVER.md §21c.4).
- **Sticky:** after the sort and the pins, `_SidePanelRebuildCards` moves each such card right below the card it sticks
  under (`StickyChildOrder`, `AgentMaster/BackgroundSessions.h`): its parent conversation's own card (`bgParentId`) while
  that one is live, else the live card holding the parent's ConPTY — the TAB the task came from, whose conversation
  moved on under a new id (a park, a `/clear`). A card whose parent is filtered out or not listed keeps its sorted
  place; several cards under one parent keep their own order; a loop in the links is broken.
- **LOCAL scope:** such a card has no tab anywhere, so it belongs to the window that hosts the card it sticks under
  (`_HostedSessionIds` holds its parent's card); GLOBAL lists it like any card.
- **The card:** the folder line starts with "background · "; the tooltip says "runs in Claude Code's background (job
  <job>); no tab shows it" and "double-click to open it in a new tab (claude attach <job>)".
- **Double-click (and Jump, tree Enter, the board):** `_ActivateClaudeSession` finds no tab, and
  `_OpenBackgroundSessionTab` opens one in THIS window, right after the parent's tab when that tab is here: a resume
  of the record, which the spawn builder turns into `claude attach <job>` (OBSERVER.md §21c.7). From then on it is a
  normal tab and card (the mark goes, the stickiness with it).
- **Not changed:** the Triage Board and the Explorer tree list such a card like any other (no stickiness there).
- **Checks owed (NOT BUILT):** after a `/fork <task>` in a tab, the tab's card keeps its name and its live status, and
  the task's card — titled "⑂ <task>" — sits right below it in LOCAL and GLOBAL; a double-click opens a tab right after
  the tab, attached to the task; closing that tab brings the card back below its parent; no card titled with a GUID.

### 2q. The collapsed card — a stitched leather card, 12 × 40 DIPs, 80 DIPs below the terminal's top (2026-11-20, NOT BUILT yet)

The user's request: "The sidemenu collapse, it should not be a whole strip but a card you can click and it looks like a
leather tailored with stickes card - (show 8 designs in ask html question). it should be a 12x40 height, from 80px top of
the terminal". Asked the same day with eight rendered designs — each at true size over a terminal (hover and press it),
at 8×, as the real pixels of their 100% screens, with its hover / pressed / docked-right looks and all eight side by side
(the question tool takes six options, so two questions of four) — and one question on the auto-hide (three live mocks
following the pointer):

| Question | Answer |
|---|---|
| The leather, designs 1–4 | **1 Cognac & Cream** |
| The leather, designs 5–8 | **7 Charcoal Pebble & Silver** |
| What the card does when the panel is collapsed | **Auto-hide, as today** — "25 DIP" |
| Which one (a follow-up: both questions got a design) | **Both, switchable** — "Switchable in settings" |

```
 collapsed, the pointer near the docked edge (at any height)
┌ tab row ──────────────────────────────────────────┐
├───────────────────────────────────────────────────┤ ─┬─
│> collapse the side panel to a small leather card  │  │ 80 DIPs
│                                                   │  │
│● I'll look at how the collapsed side panel is…    │  │
│                                                   │ ─┴─
▐▌● Read(src/cascadia/TerminalApp/TerminalPage.…)   │  ← the card, 12 × 40 DIPs: square on the docked edge, its free
▐▌  ⎿  Read 412 lines                                │    corners rounded; cream (or silver) stitches, a debossed ›;
│                                                   │    the whole card is the button
│● Search(pattern: "_sidePanelStripHost", …)        │
```

- **What it is.** `_sidePanelStripHost` holds the card now: 12 × 40 DIPs (`kSidePanelCardWidth`, `kSidePanelCardHeight`),
  `VerticalAlignment Top` with a top margin of 80 DIPs (`kSidePanelCardTop`), on the docked side, over the content's edge
  as the strip was (a `ContentArea` child spanning its three columns, appended last). Its only child is
  `_sidePanelStripBtn`, and the whole card IS that button — `am.side.expand`, named "Expand the side panel", its 3 s
  tooltip unchanged: padding 0, border 0, no minimum size, no band around it, no glyph button inside. The numbers live
  in `AgentMaster/SidePanelLeatherCard.h` (pure, harness-tested).
- **How it is drawn** (`AgentLeatherCard.h`, the UI builder): the button's BACKGROUND is the leather's body, a vertical
  gradient. Its own PointerOver and Pressed states lighten it 13% and darken it 20% through the lightweight-styling keys
  `ButtonBackgroundPointerOver` / `ButtonBackgroundPressed` in its Resources (`AgentInstallLeatherBodyBrushes`), so the
  card answers the pointer with no handler of ours. ⚠ The brushes go in BEFORE the button's template is applied (the
  build skins the card before it enters the tree), and a leather switch retints the SAME brushes in place
  (`AgentRetintLeatherBodyBrush`): the states keep the brushes they resolved at the template's application. Its CONTENT
  is the face (`AgentBuildLeatherCardFace`, kept as `_sidePanelStripFace`): a gloss, the grain, the burnished 1 DIP rim,
  the thread's shadow (its holes) and the thread (two dashed Paths, flat ends), and a debossed chevron (a light lip
  under a dark stamp) pointing away from the docked edge. Every element of the face is childless or a Shape (no
  composition node of its own), and the face takes no input: a press anywhere on the card is the button's. A right dock
  mirrors the face (ScaleX −1 about its middle) and flips the button's corners (`AgentLeatherCardRadius`).
- **The grain** is value noise defined in DIPs (two octaves: the pebble, then its texture), written once per DEVICE pixel
  into a `WriteableBitmap` the card's own size (12 × 40 at 100%, 18 × 60 at 150%) as premultiplied white or black at
  the grain's strength (`FillSidePanelLeatherGrain`), laid over the body with an `ImageBrush` clipped by the face's
  rounded Border. So a pebble is the same size at every display scale, and a scale change (the window moved to another
  monitor) re-writes the bitmap before the card next shows.
- **The two leathers** (`SidePanelLeatherSpecFor`; every number is the chosen mock's, the session's `leather.js`):
  - **Cognac & Cream** (the default): a cognac gradient (`#B8743D` → `#8A4A20`), a 12% gloss, a fine grain, a dark brown
    rim, cream thread all round 2.5 DIPs in (1.7 DIP stitches, 1.3 DIP gaps) over its shadow, the chevron stamped in dark
    brown with a warm lip.
  - **Charcoal & Silver**: pebbled charcoal (`#4D4E54` → `#2A2B2F`, Agentmaster's own grey), a stronger, finer grain,
    silver thread on THREE sides (top, free side, bottom) running off the docked edge, as if the leather wrapped around
    the window's edge (1.3 / 1.2 DIP stitches, 0.9 DIP thread), the chevron stamped in near-black.
- **The setting**: `AppSettings::sidePanelCardLeather` (`sidePanelCardLeather`: `cognac` / `charcoal`, written as its
  word; a missing, empty or unknown word reads Cognac). The cog's Tabs & Overlay → **SIDE PANEL** → **Collapsed card**,
  with the card itself beside the box at twice its size, repainted at every pick before Save
  (`_UpdateSidePanelCardPreview`). GLOBAL: the Save sink and the cross-window broadcast both run
  `_SidePanelApplySettings` → `_SidePanelApplyDock` → `_SidePanelApplyLayout` → `_SidePanelStripSkin`, so every
  window's card changes leather live.
- **The skin** (`_SidePanelStripSkin`, change-gated on `_sidePanelStripSkinKey` — the leather, the dock, the display
  scale in hundredths): at the build, at every layout apply (a dock flip; the deferred SizeChanged ticks write nothing),
  before a show (a new display scale) and through the settings path above. The face is rebuilt only for a new leather or
  scale; a dock flip only mirrors it and turns the corners. A failed skin keeps the old key and is tried again (logged
  `[exc] sidepanel card: skin`).
- **The auto-hide** (§2m) is the same rule with the card's numbers: the card shows while the pointer is within **25 DIPs**
  of it horizontally — 37 DIPs from the docked edge — at ANY height (`kSidePanelStripRevealDistance`, the user's "25
  DIP"; the card itself is only 40 DIPs tall, so the reach is the edge band, not a box around the card; from a window's 6th
  day of use without opening its panel, only within 15 DIPs of the card itself, §2t), lingers 1.5 s
  after a collapse, steps aside at a press near the edge that is not on the card, and the watch hides it when the
  pointer leaves the window. A press on the card is the button's (`onButton`), and its click expands the panel.
- **What it covers while it shows**: 12 × 40 DIPs, 80 DIPs down. Docked left, the terminal's 8 DIP padding and the left
  4 DIPs of the first column on two or three lines; docked right, the scroll bar beside those lines (and, when the
  per-tab badge is tall, its lower right corner).
- **Names**: the auto-hide's members, the reveal header and its test keep their "strip" names
  (`_sidePanelStripHost`, `_SidePanelStripApply`, `SidePanelStripReveal.h`, …), and the e2e driver keeps `strip_button`
  / `strip_hidden`: the card took the strip's place in every caller, and `am.side.expand` is the same id (ids are never
  renamed).
- **Tested** (no build): `TestSidePanelLeatherCard` (`tests_sidepanel.cpp`) — the size and place; the settings word both
  ways (an unknown word, a wrong case, a cast integer: Cognac); each leather's numbers; the tones' exact bytes, the alpha
  kept, a press never lightening and a hover never darkening; both thread paths step by step, inside the card, the
  chevron between the thread's runs; the grain's hash, noise and values pinned to numbers computed from the mocks'
  JavaScript (a separate port, cross-checked against Node on the hash), the bitmap's size, refusals, premultiplied
  white-or-black pixels, both signs, the strength bound, determinism, each pixel equal to the noise at its center, and
  whole-bitmap fingerprints at 100% and 150%. `TestSidePanelStripReveal` moved to the card (12 + 25 = 37 DIPs, every
  boundary, the sweep, the visit). `TestAppSettings` round-trips the word. The whole m5 harness on an isolated copy of
  HEAD (6ce0e6b06) plus the changed files, on a scratch profile: 14,675 checks, the 3 known taskbar-badge failures only.
  A mutation run of that harness (Cognac's grain seed 11 → 12, the hover tone 0.13 → 0.15, the thread corner's floor
  0.8 → 0.9) failed exactly the 7 checks aimed at them. `cl /Zs` with no build, against the Release worktree's PCH
  (ad89700e3): all 116 TerminalAppLib units of its tlog — 107 pass; the 9 others fail on that worktree alone (the `../inc`
  path split; the session-notes IDL members newer than its projection). In a shadow tree (HEAD + these files, an empty
  `pch.h`) 7 of those 9 pass, as do `TerminalPage.AgentSidePanel.cpp`, `AgentManagerContent.Settings.cpp` and
  `TerminalPage.AgentTabRow.cpp` (newer than the worktree: a borrowed line); `Tab.cpp`, `TerminalPage.cpp` and
  `TerminalPage.AgentNotes.cpp` fail with exactly the errors of a HEAD-only shadow. The CLI's 18 units pass at `/W4 /WX` (the new header is in every one of them
  through `SessionModels.h`). Two planted errors failed at their lines: C2338 on a wrong `kSidePanelCardTop`, C2660 on a
  short `AgentBuildLeatherCardFace` call beside correct calls of every builder. Not seen on screen: the card itself, its
  states, the preview and the leather switch — the checks below, after a build.
- **Check after the build** (PURGE: `TerminalPage.h` and `AgentManagerContent.h` changed data members, and
  `SessionModels.h` changed):
  - Collapse the panel: the card appears at the left edge 80 DIPs below the terminal's top for about 1.5 s, then fades.
    Move toward the edge at any height: it fades in when the pointer is within about 37 DIPs of the edge. Over it, it
    lightens; pressed, it darkens; the click expands the panel.
  - Settings → Tabs & Overlay → SIDE PANEL: the preview shows the cognac card at 2×; pick Charcoal & Silver — the preview
    turns charcoal at once — and Save: every window's collapsed card is charcoal, silver thread on three sides.
  - ⋯ → Dock on the right, collapse: the card is on the right edge, square on the right, its chevron pointing left.
  - At 150% the grain's pebbles look the size they do at 100% (finer pixels), and the stitches stay crisp.
  - No `[exc] sidepanel card: skin` or `[exc] cog: the collapsed card's preview` line in hooks.log.

### 2r. "Sess" — the closed sessions below the open cards, loaded as you scroll (2026-11-23, NOT BUILT yet)

> **2026-12-25 (§2w *Closed's three views*):** the button is a picture, a pile of closed cards, and steps through THREE views:
> open sessions, open and closed (everything below), and ONLY closed ones. `_SidePanelToggleHistory` became
> `_SidePanelStepClosedView`, the ItemStatus adds `only`, and the hover panel says the view in words. The code and this section
> keep the name "Sess"; "on" below means a view that lists closed sessions.

The user's request of 2026-11-23: *"To the right to Sum, add Sess for Session. This will enable mode that also shows searches
tabs that are closed in this panel and so any filter i apply also applies on historical. and the side menu cards list will be
virtualized and as I scroll we scroll ahead of time (asyncly) and insert a range. The idea is make the sidemenu become the
sessions page just by searching."* Their picks the same day (design-ask with mockups, then a second question for the hover
panel):

| Question | Answer |
|---|---|
| Where the closed sessions go | **Below, closed only** — the open cards stay first, exactly as without Sess; a divider; then only the sessions with **no open tab anywhere** (a session open in another window shows in neither part while the scope is LOCAL; ⋯ ▸ Card scope ▸ GLOBAL lists it above) |
| What the typed text matches | **Names, folders, branches, ids** — the open cards' own rule — and *"When Sess is hovered, show a modal"* |
| What the hover panel holds | **Count, then scopes** — the history's count and the session index's state on top, then the Sessions page's optional scopes: touched files and folders, your prompts, Claude's replies and tool output, fuzzy |
| How history loads | **Grows as you scroll** — a first range at once; the next range appended when the viewport comes within a screen of the end; the scrollbar grows with it |
| How a closed card looks | **Dimmed** — the session card at 55 % opacity, its label "closed" |

```
┌ tab row ───────────────────────────────────────────────────────────┐
├───────────────────────────────┬──┬─────────────────────────────────┤
│ [⋯][Sum][Sess][⏷][+]          │ ▌│                                 │  ← "Sess" right of "Sum" (docked right: + ⏷ Sess Sum ⋯)
│ [filter sessions…]            │ ▌│  ┌ Sess panel (resting on Sess) ─┐
│ ┌───────────────────────────┐ │ ▌│  │ SESS · CLOSED SESSIONS        │
│ │ ● open card               │ │ ▌│  │ 1,284 closed sessions · 120   │
│ │ ● open card               │ │ ▌│  │ loaded · of 4,512 …           │
│ └───────────────────────────┘ │ ▌│  │ The session index is complete │
│ CLOSED · 1,284 ────────────── │ ▌│  │ ───────────────────────────── │  ← the divider band (on the first closed card)
│ ┌ closed card (dimmed) ─────┐ │ ▌│  │ THE TEXT ALSO MATCHES         │
│ │ ○ closed  created 3d …    │ │ ▌│  │ ✓ 📁📄 Files and folders …    │
│ └───────────────────────────┘ │ ▌│  │   👤 Your prompts   background│
│ … closed cards …              │ ▌│  │   🤖 Claude's replies …       │
│ Loading 40 more… (120 of 1,284)│ ▌│  │   (F) Fuzzy  letters in order │  ← the list's last line, while a range is due
└───────────────────────────────┴──┴─────────────────────────────────┘
```

**What it is.** The header's **Sess** (`_sidePanelSessBtn`, `am.side.sess`, named "Closed sessions"; ItemStatus `on` / `off`;
its face reads **Closed** since §2s, the user's rename of 2026-11-26) is a ToggleButton in Sum's worded look (11 px, padding
8,1,8,1), right of Sum: the line is `⋯ Sum Sess ⏷ +` docked left and
`+ ⏷ Sess Sum ⋯` docked right (`_SidePanelApplyHeaderOrder`, six columns now). It is appended to the header's children after
the funnel, so the order the e2e driver walked before it is kept (it reads the line by position; `HEADER_ORDER` has Sess).
A click (`_SidePanelToggleHistory`; since §2w `_SidePanelStepClosedView`) flips `_sidePanelHistoryOn`, logs `[nav] sidepanel
sess -> on (…)` / `-> off`, re-pins the button, persists like Sum (§4), and either asks for a query or drops the closed rows.

**The rows.** Without Sess the list is the open cards (scope, text, funnel, order, pins — unchanged). With Sess the list update
(`_SidePanelRebuildCards`) appends, below them, the latest query's first `loaded` closed rows, each with the card model the
worker built; `_sidePanelOpenRowCount` says where the open rows end. A row whose session has a tab NOW (resumed since the query,
in any window) is left out at once; the query that follows the live set's change brings the rest up to date (a signature of
every live id, compared at every update). The ids stay unique (the planner's contract).

**The query** (`_SidePanelHistoryStartQuery` → `_SidePanelHistoryQueryAsync` → `SidePanelBuildHistoryResult`, on a pool thread;
only a weak page reference crosses the hop): the closed sessions are every Claude Code session the process's session index
holds (`SharedSessionCatalogKeeper` — every transcript on disk, the Sessions page's universe; asked to refresh at most once a
minute from here, since a refresh copies the whole index) plus the registry's archived Claude records it does not hold yet
(`SessionRegistry::SnapshotArchivedForCards`, new: the archived records in the card copy — a session closed a minute ago shows
at once), minus every session with a live record and every one hidden from the Sessions page ("Hide from list",
`hiddenSessionIds`). A record that never had a turn (closed before its first prompt) is left out: there is nothing to resume or
read. A row takes the registry's record when it has one (the managed title, the effective folder, the draft, the turn
boundaries) and the transcript's own facts for the rest (`SessionSearchTitleOf` / `DirOf` / `CreatedMs` / `LastActivityMs`, the
branch, the fork parent); its tags, ★ and note come from the session store's scan cache (`LoadAllSessionTags`,
`LoadAllFavoriteSessions`, the `note` field). Then:

- **The text** (`SidePanelHistory.h`): every term must hit the title, the folder (slash-insensitive), the branch or the id — a
  whole GUID is an identity claim on the id or the fork parent — the open cards' rule term by term
  (`SidePanelHistoryTermHitsNames`, the twin of `SidePanelSessionMatches`; ⚠ change both together). With **📁📄** a term may
  also land on a touched path's folder or leaf (`SidePanelHistoryTermHitsPath`; the index's `pathsAccessed`, folded once per row
  and only when a term missed the names). With **Fuzzy** a plain term matches its letters in order (quoted phrases and GUIDs
  stay exact). The text is the text AS IT APPLIES (a paused row or a switched-off text chip constrains nothing, §2l).
- **The filters**: the funnel's record WITHOUT By State (`SidePanelHistoryQueryFilters`), judged by the same
  `SidePanelFilterMatcher` over `SidePanelHistoryFactsOf` — a closed session is never unread and never pinned (Unread and Pinned
  hide it), and its draft, ★, tags, activity (Active within), folders (By Folder, through its launch and inferred folders), branch
  and fork family are judged like an open card's (the family's members from the list's own cache). It has no live state
  (`SidePanelFilterFacts::closed`): of By State's values it is in **Closed** alone, so By State gives every closed session one
  verdict, which the list update asks once and applies to all of the query's rows (§2l *Closed tabs*: a pick of session states
  hides them, ✓ Closed tabs keeps them, ⊘ leaves them out).
- **The order**: the ⋯ ▸ Card order (`SidePanelHistoryLess`): MOST ACTIVE and BY PID by the last activity, MOST RECENT by the
  newest turn boundary (`MostRecentSortKeyMs` for a record the registry knows, the last activity otherwise), NEWEST / OLDEST by
  the creation time, A–Z by the title; an unknown time sorts last; ties by the title, then the id. Rows found only in a
  conversation (tier 1, below) come after every other row.
- **The models**: one `AgentSidePanelCardModel` per listed row (`SidePanelHistoryModelFor`: `closed` set, the band's color
  resolved like the AI view's, the draft's dots still, no ring, no crown, no pin, the tip naming the gestures). At most 10,000
  rows (`kSidePanelHistoryMaxRows`; the divider then reads "10,000+").

A query runs on Sess on, a window's open with Sess on, a filter change (`_SidePanelSetFilters`; not one of By State alone, which
the query knows nothing of: `SidePanelHistoryAnswerMoved`, §2l *Closed tabs*), a card order change, a settings broadcast, the AI view closing, an expand that owed one, typing (debounced: the next keystroke within 0.2 s restarts the wait),
a scope pick, the live set's change, and from the periodic tick's belt (`_SidePanelHistoryPeriodic`: a newer index published, a
tag / note / favorite changed anywhere, a minute passed — the closed cards' "ago" texts age). A result is applied only while its
generation is the newest; a window's first query, and any that took 250 ms or more, logs `[sidepanel] history query #N: …
listed of … matched, … closed in all (index …) in … ms`.

**"Grows as you scroll"** (`_SidePanelHistoryMaybeAppend`, `SidePanelHistoryNextLoaded`): the list holds the first 40 result rows
(`kSidePanelHistoryFirstRange`); after every scroll plan and every realize pass, when the realized rows reach within one viewport
of the last loaded row (the realized range already reaches a FAR margin past the viewport, so this is about two screens ahead)
and the result has more, ONE Low-priority tick appends the next 40 (`kSidePanelHistoryRangeStep`) through a list update — the
rows go at the END, so nothing above moves and a scroll in flight keeps its place; a thumb dragged to the end brings range after
range, a tick at a time. A re-query of the same list (same text, filters and order) keeps the rows loaded; a new list starts from
its first range. The list's LAST LINE (`_sidePanelCardsFooter`, the bottom spacer's child, `am.side.history.footer`) reads
"Reading the closed sessions…" until the first result lands, "Loading 40 more… (120 of 1,284)" while a range is due, and
"Searching the conversations… (N found so far)" while a content search runs; the realize pass adds its height to the bottom
spacer while it shows.

**The divider** ("CLOSED · 1,284", `SidePanelHistoryDividerText`, `am.side.history.divider`): a 20-DIP band in its own row over
the first closed card (`SidePanelApplyCardHeaderBand`: the card's root Grid gets two rows; the band is a plain, not
hit-testable Grid — no composition node, a press on it lands on the list). That card is the band's height taller than a row, so
the virtual list's geometry counts the band once (`SidePanelListGeometry`): the viewport's offset is turned into the uniform
offset the planner reads (`SidePanelUniformOffset`), the spacer on the band row's side holds the band while that row has no card
(`SidePanelSpacersWithHeader`), and the stride is measured without it — the list is count × stride + band tall whichever rows
are realized (tested), so the content never shifts when the first closed card enters or leaves the realized range.

**A closed card** is the session card (`_SidePanelCreateCardView`) with `model.closed`: its label reads **closed** in the AI
view's closed gray (`kSidePanelAiClosedColor`, its dot and its hover ring too, `SidePanelCardRingColor`; selected, it wears the
soft-white ring of §2u), the whole card is dimmed (ONE
group opacity of 0.55 on its root: one composition node per REALIZED closed card), its ItemStatus starts with "closed". Its
gestures are a closed session's, judged at the gesture from what the card SHOWS (so a card whose session opened or closed since
acts on what the user sees):

- **click** (`_SidePanelHistoryClick`): a session the registry knows is selected — the summary area peeks it (the Manager lens
  and the tab strip follow only one that is open now); one Agentmaster never opened opens its transcript in the reading view;
- **double-click** (`_SidePanelHistoryOpen`, on a clean tick): a session open now jumps to its tab; a closed one is resumed as a
  new tab in this window (`_ResumeSessionFromDisk`: transcript-gated, the "Claude not detected" gate); one whose folder is not
  known opens its transcript; `[nav] sidepanel history-open <id8> -> …`;
- **right-click**: the closed-session menu, now SHARED with the AI view's closed results (`_SidePanelMakeClosedSessionMenu`;
  `_SidePanelAiMakeClosedResultMenu` hands it the AI view's facts): Resume here (Jump to Tab once it opened) · Fork here… ·
  Open New Session Here… · Show Transcript · Copy ▸ Session Id / Folder Path, filled at open from the registry, else the
  history's row (`_SidePanelHistoryFactsOf`).

The tag ribbons and the note glyph work on a closed card as on an open one; ⌖ never targets one (a tab's session is open).
With **Sum off** a closed card shows no card on hover: the rich card is an open tab's (`_UpdateSidePanelCardToolTip` clears it
for an archived record), and the floating tip stays silent in that mode — a click shows the closed session's summary with Sum on.

**The open cards with Sess on**: the typed text follows the scopes for them too — Fuzzy in their own names rule
(`SidePanelSessionMatches`' new `fuzzy`), and an open session whose touched paths (judged by the query, on the record's names
plus the transcript's paths) or whose conversation (the content search) matched passes as well
(`_SidePanelHistoryOpenTextExtra`, only for the current query key).

**The content scopes** (Your prompts, Claude's replies and tool output: `_SidePanelHistoryMaybeStartContentSearch` →
`_SidePanelHistoryContentSearchAsync`): when the typed text has a plain term it was not searched for, a background search reads
`history.jsonl` first (the 👤 accelerator, `SearchHistoryPrompts`), then the index's transcripts newest first, 150 at a time
(`SearchTranscriptsSlow`, cancelled through a shared generation counter by a newer text, Sess off or the window's teardown);
every range's hits go to the UI thread before the next range starts (`_SidePanelHistoryContentHits`) and re-query the history,
so the sessions found join BELOW the others (tier 1) as they are found. `[nav] sidepanel sess content search -> N transcripts
(scopes: …)` and `… done (N sessions matched)`.

**The hover panel** (the user's "When Sess is hovered, show a modal"; their pick "Count, then scopes"): resting on Sess for
Windows' menu delay (`SPI_GETMENUSHOWDELAY`, By Folder's submenu's rule) opens a Root()-parented popup card under the button,
hung from its outer edge (`_SidePanelPlaceSessPanel`), clamped to the window. On top, "SESS · CLOSED SESSIONS" ("CLOSED
SESSIONS" and a line that names the view since §2w): the count
(`am.side.sess.count`: "1,284 closed sessions · 120 loaded · of 4,512 on this computer", or how they are listed while none are) and
the index's state (`am.side.sess.index`: being read / still being read (N so far) / complete (N); the content search's "N found");
under a rule, "THE TEXT ALSO MATCHES": four rows (`am.side.sess.scope.<token>`, ItemStatus `checked` / `unchecked`) —
📁📄 Files and folders it touched (instant), 👤 Your prompts (background), 🤖 Claude's replies and tool output (background,
slow), (F) Fuzzy (letters in order) — each a flat Button (IsTabStop false) whose click flips its scope IN PLACE: the panel stays
open while you pick (`_SidePanelToggleHistoryScope`, `[nav] sidepanel sess scope <token> on|off -> scopes: …`). The panel stays
while the pointer is over the button or the panel and closes 0.4 s after it left both (`kSidePanelSessCloseGraceMs`), on an
outside press (one handledEventsToo hook on Root()), a collapse and a dock flip. `[nav] sidepanel sess panel open (hover)` /
`close (<reason>)`. The scope rows exist only in the panel; the scopes apply only while Sess is on.

**The funnel's counts and the chips row** include the closed sessions while Sess is on (the user's "any filter i apply also
applies on historical"): every closed session the latest result's text passed is judged by the same matcher for every facet's
count (of By State's rows it counts in Closed tabs alone; never unread or pinned) and for By Folder's (the folder card's list and
the submenu's lines, §2l *Closed tabs*), and the chips row's "N of M" adds the closed rows the list shows and every closed
session ("…, closed ones included" in the filter box's ItemStatus words).

**Persistence** (§4): `WindowRecord::sidePanelHistory` / `sidePanelHistoryScopes` (tri-states, written only once the window made
its choice; the scopes as TOKENS, `"paths prompts replies fuzzy"`), `AppSettings::sidePanelHistory` / `sidePanelHistoryScopes`
(the last change, the new-window default; both cog-Save preserve blocks restore them from disk).

**Cost.** The query reads in-memory data on a worker (the index, the registry's lean copies, the store's scan caches); the UI
thread builds cards only for the realized rows, as always. A list update MOVES the closed rows it held over from the last update
when they come from the same result and the live set did not change (a pointer swap per string), and copies only the rows a new
range added; a new result, or a session that opened or closed, copies the loaded rows' models once. The content search reads transcripts on a worker, one range at a time, and stops at the next range when cancelled.

**Tests** (no build): `TestSidePanelHistory` (`tests_sidepanel.cpp`: the scopes' tokens for all sixteen masks, the text rule
and its paths, the closed facts against the matcher — an open card's verdicts unchanged —, every order with a strict-weak-ordering
check over a seeded mix, the ranges' rule, the divider's geometry with the extent constant for every realized range, the words),
`TestRegistryLeanReads` (`SnapshotArchivedForCards`), `TestWindowRecord` / `TestAppSettings` (the two fields, the tokens, the
tri-states).

**Limits.** With Sum off a closed card has no hover card (above). Codex sessions are not listed (no Claude transcript, no resume from here). A content search started before the index
reached old sessions does not search them (the next text does). A closed session open in ANOTHER window shows nowhere while the
scope is LOCAL (the user's pick); GLOBAL lists it above. The 10,000-row cap.

**Check after the build** (PURGE: `SessionModels.h`, `SessionRegistry.h` and `TerminalPage.h` changed):
- Sess right of Sum (docked left), mirrored docked right; a click lights it; the list ends with "Reading the closed sessions…"
  for a moment, then "CLOSED · N" and dimmed closed cards, newest activity first.
- Type a word: the open cards and the closed ones narrow together; pick a By State state: the closed ones go; Active within 24
  hours: only the recent closed ones stay; the funnel's counts include them.
- Scroll down: "Loading 40 more…" shows only when you outrun it; the scrollbar grows; no jump when the divider's card scrolls out
  above; drag the thumb to the end: ranges keep coming.
- Rest on Sess: the panel opens with the count; tick 👤 and type a word from an old prompt: "Searching the conversations…", then
  the session joins below the others.
- Double-click a closed card: it resumes in a new tab here, and its card moves above the divider. Right-click: the closed menu.
- Close a tab: its session appears at the top of the closed cards within a few seconds.
- No `[exc] … history` / `[exc] side panel sess panel` lines in hooks.log; `[sidepanel] history query #1` names its size and time.

### 2s. The stats row — a circle per state under the filter box, and "Sess" reads "Closed" (2026-11-26, NOT BUILT yet)

The user's request of 2026-11-26: *"In side menu, below the filter sessions text box, I would like to have a whole row
dedicated to stats: the 1119 of 1119 stays, rest moves to newline. "1119 of 1119" -> "o4 o1 o5 o2  1119 of 1119", each o is a
circle colored like in the card's status, colored by the status and numbered how many. suggest how and implement"*. Their
answers the same day to the four design questions (asked with mockups), and a note on all of them:

| Question | Answer |
|---|---|
| When the stats row shows | **Always, in card mode** — also with no filter (over "only while a filter is on", the chips row's rule) |
| What a click on a state's circle does | **Toggle that state filter** — the funnel's By State pick (over "nothing — stats only") |
| Closed sessions (Sess on) | **A gray 'closed' circle** — *"Same as in the tab status indicator"* (over "open sessions only") |
| Which circles show | **Only states with sessions** (over "all six, every time") |
| (their note) | *"Also, rename Sess button to "Closed" as it shows closed tabs."* |

Docked left (docked right the header line mirrors; the rows below do not):

```
 [⋯][Sum][Closed][⏷][+]
 [filter sessions…                [AI]]
 ● 4  ● 1  ● 5  ● 2  ◐ 1107   1119 of 1119             ← the STATS LINE: always (card mode). ● = the tab's state dot in the
 [📁 Agentmaster ✕] [“login” ✕]  Pause filter  Clear      state's color, ◐ = the tab's half-filled dot in the closed gray;
 ┌─ card ─────────────────────┐                           "N of M" while the chips line shows, else "N sessions"
                                                       ← the CHIPS LINE: only while a filter is picked or text is typed
 ◉ 4  ● 1  ● 5  ● 2   4 of 12                          ← Running clicked: its circle ringed, the others dimmed with
 [● Running ✕]  Pause filter  Clear                       their counts (a click adds them); the funnel's own state chip
```

**What it is.** Row 1 of the panel (`_sidePanelFilterRow`, in the count line's place; the AI view's count line keeps it in AI
mode, §2h) is a Grid of TWO lines:

- **The stats line** (`_sidePanelStatsLine`, the chips' code-only wrap layout): one circle per state in the board's order —
  Running · Waiting for you · Needs approval · Error · Idle · Done — then the closed sessions' circle, then the count. Shown in
  card mode always, from the panel's first list update on.
- **The chips line** (`_sidePanelFilterChips`, §2l): the chips, Pause filter / Resume filter and Clear, shown only while a filter
  is picked or text is typed (the chips row's old rule), 3 DIPs under the stats line (the chips' own line gap, a margin: a Grid
  keeps a row spacing even under a collapsed row).

**A circle** is the TAB's status dot (`TabHeaderControl.xaml` `HeaderAgentStatusDot`, the card's `AgentStatusGlyph` dot): 10
DIPs, a 1 DIP black stroke, the state's color from the board's palette (`StateColor`, AgentStatusColors.h's twin) — the user's
"colored like in the card's status" — with its count beside it (10.5 px, the chips' font; no thousands separator, as the user
wrote "1119 of 1119"). The **closed** circle is the tab's DORMANT half-filled dot (`HeaderAgentStatusDotHalfFill` +
`HeaderAgentStatusDotRing`: a ring in the color, its right half filled — the tab's sign of a session whose claude is not
running; the user's "Same as in the tab status indicator") in the closed cards' gray (`kSidePanelAiClosedColor`, §2r). Each
circle sits in a pill (8 DIP corners): a CHILDLESS rounded back Border, a second childless tint Border, and the face — never a
rounded element with children (§2f's composition-node rule).

**The counts are faceted** (`SidePanelStats.h`; gathered in `_SidePanelRebuildCards`'s one pass over the sessions, which judges
each with the list's own matcher anyway): a state's circle counts the in-scope sessions in that state that the typed text and
every filter BUT By State keep (`SidePanelFilterMatcher::Passed` + `SidePanelPassesAllBut(…, State)` — the funnel's By State
count). So with no state picked the circles count exactly the cards listed (with the closed circle they add up to the N of "N
of M"); with states picked, the picked circles count the cards listed and an unpicked circle says how many a click would add —
under every other filter. Only what APPLIES counts: a paused row and a switched-off chip narrow nothing (§2l). The closed circle
counts the closed sessions by the same rule since By State has a Closed tabs row (§2l *Closed tabs*, 2026-12-24): what the
closed list's query found, loaded or not, By State left out — so a state pick that hides them leaves the circle dimmed with its
number. It counts 0 while the header's Closed is off.

**Which circles show** (the user's "Only states with sessions"): a circle while it counts a session OR its state is picked or left
out (a picked state at 0 keeps its circle, so the pick can be dropped from the row); the closed circle by the same rule.
Every place keeps ONE cell, built with the panel (`_SidePanelBuildStatsLine`) and edited IN PLACE by every list update
(`_SidePanelUpdateStatsLine`): shown or collapsed, its number, its ring, its dimming and its texts, each written only when it
changed — never an element made or dropped per update (the list updates up to twice a second while the fleet changes, and an
element with handlers entering or leaving the tree walks XAML's process-wide event table, UI_THREAD.md §15). The wrap layout
skips a collapsed child (no place, no gap).

**A click on a state's circle** (the user's "Toggle that state filter"; `_SidePanelToggleStatsState`) is the funnel's By State row
click: `SidePanelToggleState` on a copy of the record, through the one writer, `_SidePanelSetFilters` — so a click that ADDS a
state switches the state chip on and resumes a paused row (§2l "A pick resumes"), one that drops a state leaves both alone, the
window's record is saved, the cards re-filter, an open funnel panel refreshes, and `[nav] sidepanel filter stats state -> N
filter(s) on` is logged. The circle's look follows the record:

| The circle | Its look | What a click does (its tooltip says so) |
|---|---|---|
| No state picked | plain | lists only that state ("click more circles to add their states"; in a paused row the paused filters apply again with it) |
| Picked, the state filter applies | a bright ring (the link blue) on the chips' fill | drops the state |
| Not picked, the state filter applies | dimmed (the off chip's 42 %), its count kept | adds the state |
| Picked, the filter paused or its chip off | a faint ring, nothing dimmed (every state is listed) | drops the state |
| Not picked beside held picks (paused / chip off) | plain | adds the state — with the held ones, never "only this one" |
| Closed | the half-filled dot, in every look above | the same, for the funnel's **Closed tabs** row (§2l *Closed tabs*); it never moves the header's Closed toggle, which its tooltip names. Until 2026-12-24 it was no button |
| The queue (2026-12-25, NOT BUILT yet) | ⏳ in place of a dot, last on the line; ringed with all of Queued's numbers picked, plain with some, dimmed by "0" alone, never by a state | the same, for the funnel's **Queued** row (§2l *By Queue*) |

The clicks go through the chips row's double-click guard as toggles (`_SidePanelFilterRowClickAllowed`): a toggle moves the
circles under the pointer, so the second click of a double-click is ignored. The circles are not tab stops (a click never takes
the keyboard from the terminal). The pointer over a state's circle tints its pill (the cell's pointer handlers write the tint
Border through `sender`: no element captured).

**The count** (`_sidePanelStatsCount`, after the circles with the user's two spaces of air): **"N of M"** while the chips line
shows — a filter picked or text typed, applied or not, so a paused row still reads "M of M" (the user's "1119 of 1119 stays") —
else **"N sessions"**. Its tooltip names the scope ("Cards listed of the sessions in this window (Card scope in the ⋯ menu)." /
"All the sessions across all windows, closed ones included (…)."). The filter box's ItemStatus keeps the old count line's words
(§2l), unchanged.

**The chips line is rebuilt only when its chips change** (`_sidePanelFilterRowSig`): the counts are no longer in it, so a session
changing state no longer rebuilds the chips.

**"Sess" reads "Closed"** (the user's note): the header toggle's face (§2r) is **Closed**; its id `am.side.sess`, its accessible
name "Closed sessions" and every name in the code stay. The hover panel's off line reads "click Closed". "Closed" is ~12 DIPs
wider than "Sess", so the panel's width floor (`kSidePanelMinPx`) is **192** DIPs (it was 180): measured from the font files, the
header line needs 190.7 DIPs at Windows' default text size (`⋯` 25.4, Sum 39.5, Closed 50.8, the funnel and `+` 26 each, five 3
DIP column gaps, 8 DIPs of padding; with "Sess" it was 178.8). The line reads `⋯ Sum Closed ⏷ +` docked left, `+ ⏷ Closed Sum ⋯`
docked right. (Until 2026-12-25: the buttons are pictures now, the line's own floor is 237 DIPs with all eight, and 192 is what a
card needs — §2w *Sizes and what is saved*.)

**UI Automation** (E2E_TESTING.md §6.3): a state's circle is a button `am.side.stats.<running | waiting | approval | error | idle |
done>` (the By State tokens), named "<State>, N sessions", its help text its tooltip, its ItemStatus `checked` (picked, applied),
`checked; paused` (picked, not applying) or `not listed` (dimmed); the closed circle is a button of the same kind,
`am.side.stats.closed`, named "Closed, N sessions" (until 2026-12-24 its number's text, "closed, N sessions"); the count keeps
the chips row's id, `am.side.filterRow.count`. A collapsed circle is absent from UI
Automation. The e2e driver reads them (`stats_circles`, `stats_count`, `stats_circle`; no flow test yet).

**Cost.** Nothing new is read: the counts come from the one pass that already judges every session (a `Passed` mask instead of
`Matches`, which is exactly "every bit"). An update writes only the circles and words that moved.

**Tested** (no build): `TestSidePanelStats` (`tests_sidepanel.cpp`, 44 checks): the places; the counts replayed on the pure matcher
with no filter, a folder, a folder AND a state, a paused row and an off state chip (adding up to the list; a picked circle equal
to the cards listed; an unpicked one counting what a click adds, under the folder); which circles show (only states with
sessions; a picked one at 0) and their rings and dimming (applied, paused, chip off, another chip off); the closed circle; the
count's words and tooltip; every circle's tooltip, name and status. The whole m5 harness isolated (a `git archive` of HEAD with
this change laid over it, a scratch profile): 15,596 checks, the 3 known TaskbarBadge failures only. `cl /Zs` against the
Release worktree build's line with a precompiled header rebuilt into scratch by the current compiler (`/WX`, `/we4100 /we4189
/we4244`): `TerminalPage.AgentSidePanel.cpp` and `TerminalPage.AgentEngine.cpp` pass; two controls planted in the new methods
failed at their lines (C2338 in `_SidePanelBuildStatsLine`, C2039 on `AgentSidePanelStatsCellView` in `_SidePanelUpdateStatsLine`,
read from K:'s `TerminalPage.h`). Not seen on screen.

**Check after the build** (PURGE: `TerminalPage.h` gained data members):
- With no filter, the line under the box reads `● 4  ● 1 …  12 sessions` in the cards' dot colors; a state no session is in has
  no circle; the closed half-dot shows with Closed on.
- A click on a circle lists only that state (ringed); the others dim with their counts; a click on a dim one adds it; a click on
  the ringed one drops it; the funnel's By State rows and the chips line agree each time.
- Pause filter: the rings go faint and nothing is dimmed; a click on a plain circle resumes the row.
- A filter on: the count reads "N of M" and the chips are on their own line below; Clear: the chips line goes, the count reads
  "N sessions".
- The header reads `⋯ Sum Closed ⏷ +`; at the narrowest panel no button is clipped.
- AI on: the row is the AI view's count line; AI off: the stats line is back.
- No `[exc] side panel stats circle …` / `_SidePanelToggleStatsState` line in hooks.log.

### 2t. The collapsed card's reach — the whole edge while you open the panel, only near the card after more than 5 days of use without it (2026-11-27, NOT BUILT yet)

The user's request: *"The sidemenu reacts onto the mouse on a full vertical bar. I want if user did not open it for more than 5
days (each distinct day used is) then stop using the vertical bar and only with proximity to the card."* Asked the same day with
two questions and live mocks (three windows over ten days of use, a cell per day; the card under the pointer with a day stepper
and its reach drawn dashed):

| Question | Answer |
|---|---|
| Count the days of use without opening once for the whole app, or in each window? | **Each window its own** (I had recommended one count for every window) |
| From the 6th day of use without opening, how close must the pointer come to the card? | **Within 25 DIPs of the card**, with the comment **"15 DIP"**: the reach around the card is 15 DIPs |

```
 days 0-5 of use without opening (§2m, §2q)        from the 6th day of use without opening
┌ tab row ──────────────────────────────┐          ┌ tab row ──────────────────────────────┐
├───────────────────────────────────────┤          ├───────────────────────────────────────┤
│░░░░░ I'll look at how the collapsed   │          │● I'll look at how the collapsed       │
│░░░░░                                  │          │░░░╮                                   │ ← 65 DIPs down
│▐▌░░░ Read(src/cascadia/…)             │          │▐▌░│● Read(src/cascadia/…)             │ ← the card, 80 to 120 DIPs down
│▐▌░░░   ⎿  Read 412 lines              │          │▐▌░│  ⎿  Read 412 lines                │
│░░░░░                                  │          │░░░╯                                   │ ← 135 DIPs down
│░░░░░ Search(pattern: …)               │          │● Search(pattern: …)                   │
└───────────────────────────────────────┘          └───────────────────────────────────────┘
 ░ = 37 DIPs from the docked edge, ANY height       ░ = within 15 DIPs of the card: 27 DIPs from the edge, the corners rounded
```

- **A day of use** (`AgentMaster/SidePanelCardReach.h`, pure): a LOCAL calendar day on which the pointer moved or pressed over
  the window's content area while its panel was collapsed. It counts once per day per window, however long the window was
  used; a day on which the window was not used (the app closed, the PC off, the window never touched) counts nothing — the
  user's "each distinct day used".
- **The count** (`SidePanelCardDays`: the days counted, and the local day it last moved) runs from the last day the panel was
  OPEN in that window. An expand starts it over — the card's click, or a tab menu's Filter pick that expands a collapsed panel
  (§2l) — and so does a COLLAPSE: it ends a time the panel was open, so its day is never a day of use without opening
  (`SidePanelCardDaysAfterOpen`). The clock going back (a time zone to the west, a fixed clock) re-anchors the count without
  counting (`SidePanelCardDaysAfterUse`: a clock once set far ahead would otherwise stop every count until it caught up); an
  unreadable date changes nothing.
- **The reach** (`SidePanelCardReachFor`): at most 5 days (`kSidePanelCardEdgeDays`) keep the whole edge band of §2m / §2q —
  25 DIPs from the card's inner edge, 37 from the docked edge, at any height. From the 6th day (the user's "more than 5 days")
  only a pointer within 15 DIPs of the card itself brings it in (`kSidePanelCardNearReach`, `SidePanelCardPointerNear`): the
  shortest distance from the pointer to the card's 12 × 40 rectangle, so the zone is the card with rounded 15 DIP margins —
  27 DIPs from the docked edge, 65 to 135 DIPs below the content's top. The zone lies inside the whole-edge band, and the
  card's own spot is in both, so the e2e driver's real click on the card still brings it in first.
- **Nothing else changes**: the linger after a collapse (the card shows wherever the pointer is), the press beside it that
  sends it away, a drag passing by, the watch that hides it when the pointer leaves the window — `NextSidePanelStripReveal`
  judges the same events; only its `nearStrip` comes from the reach's zone (`SidePanelCardPointerInReach`), which BOTH the
  pointer events (`_SidePanelStripOnPointer`) and the watch (`_SidePanelStripCursorNear`) read, so the watch never hides a card
  the pointer events keep.
- **Per window** (the user's pick): `WindowRecord::sidePanelCardLastDay` + `sidePanelCardDaysUnopened` in `windows/<id>.json`,
  as `"sidePanelCardLastDay": "2026-11-27"` (the local date in words) and `"sidePanelCardDaysUnopened": 6`, written together
  and only once the count moved, so a window whose card never counted a day keeps a byte-identical record. Absent or damaged
  values read 0 days — the whole edge (`SidePanelCardDayFromText` takes only `yyyy-mm-dd` of a real date in ASCII digits;
  `SidePanelCardDaysFromNumber` cuts a fraction and bounds the number). A NEW window starts at 0, so its card keeps the whole
  edge for its first 5 days of use. No AppSettings field and no broadcast: one window's habit never moves another window's card.
- **Where it runs** (`TerminalPage.AgentSidePanel.cpp`): `_SidePanelStripOnPointer` calls `_SidePanelCardNoteDayOfUse` before
  it judges "near" (so the first event of the 6th day already reads the card-only reach); its first test, the collapsed flag,
  already left an expanded panel out, and it reads the local date (`GetLocalTime`) at most once a minute
  (`kSidePanelCardDayCheckMs`), so every other event pays one tick compare. A counted day schedules the window record's save
  and writes one line, `[sidepanel] card reach: 2026-11-27, 6 days of use without opening the panel (window ab12cd34) -> only
  near the card`. `_SidePanelToggleCollapsed` calls `_SidePanelCardNotePanelOpen` after every flip; when that gives a counted
  window its edge back, `[sidepanel] card reach: the panel was expanded on 2026-11-27; the count of 6 days of use without
  opening starts over (window ab12cd34) -> the whole edge`. `_InitAgentSidePanel` seeds the two members from the claimed
  record; `_CaptureWindowRecord` writes them back.
- **The words**: the `⋯` menu's **Collapse the side panel** tip ends "Once this window's panel goes unopened for more than 5
  days of use, only the card's own spot brings it back." (the number is the rule's constant); the cog's **Collapsed card** tip
  says the same in brackets. UI Automation is unchanged: the card's ItemStatus is still `hidden` / empty (the e2e driver's
  `strip_hidden`); which reach applies shows in hooks.log and the record only.
- **Cost**: one `GetTickCount64` compare per pointer event over a collapsed panel's window; one `GetLocalTime` a minute while
  the pointer moves there; one record save and one log line per window per day of use.
- **Tested** (no build): `TestSidePanelCardReach` (`tests_sidepanel.cpp`) — the day numbers (Python datetime's counts, the
  leap rules, impossible dates refused, a 1970–2100 sweep that steps by one and reads each day back through its civil date
  and its text), the text both ways with every malformed text refused (full-width and Arabic-Indic digits included), the
  stored count's bounds, the count's events (once a day, a gap counts nothing, the clock going back, an unknown day, an open
  and its own day), 2000 seeded histories against a count from scratch, the 5-day line, the mock's three windows day by day
  (`1 2 3 4 5 6c 7c 8c 9c 10c`, `1 2 3 0 1 2 3 4 5 6c`, `1 2 3 4`), the zone (each side's 15 DIP boundary, the rounded
  corners — a box corner is away —, both docks, never outside the area, NaN and negative inputs, a 40,000-point sweep against
  a clamp-to-the-card statement and the mirror image, the zone inside the whole-edge band) and the dispatcher on a grid.
  `TestWindowRecord`: the two keys' round trip (`"2026-11-27"`, a number), omitted until moved, a count reset today still
  written, damaged values read as 0, a fraction cut, the cap. The header alone at `/W4 /WX /permissive-` after
  `<windows.h>`, with constexpr checks. The whole m5 harness isolated (a `git archive` of HEAD d78a67fb4 with this change
  laid over it, a scratch profile): 16,690 checks, the 3 known TaskbarBadge failures only. Ten one-line mutations of the
  header (a mini harness of this test linked with the full run's engine objects, `Persistence.cpp` recompiled each time):
  all caught — the 5-day line off by one and the reach 15 → 16 at a `static_assert`, the other eight by named checks (the
  same day counted again, an open that does not start over, a box for the rounded zone, any separator in the text, no
  re-anchor, the reaches swapped, the leap rule without the 400th year, the cap). `cl /Zs` (the Release worktree's recorded
  lines, its precompiled header rebuilt into scratch): `TerminalPage.AgentSidePanel.cpp`, `TerminalPage.AgentWindowRecord.cpp`
  and `TerminalPage.AgentEngine.cpp` pass; at the CLI's `/W4 /WX`, `Persistence.cpp` and `cli/agentcli.cpp` pass; two
  controls planted in a copy of the side panel's unit failed at their lines (C2338 on the reach — the new header is the one
  read —, C2065 on a misspelt member — K:'s `TerminalPage.h` is). Not seen on screen.
- **Check after the build** (PURGE: `TerminalPage.h` gained data members and `SessionModels.h`'s `WindowRecord` changed):
  - A collapsed window in its first 5 days of use: the card comes in along the whole edge as before (37 DIPs, any height).
  - With the app closed, give a window's `windows/<id>.json` `"sidePanelCardDaysUnopened": 6` and `"sidePanelCardLastDay":
    "<yesterday>"`, then start it and move over its content: hooks.log says `<today>, 7 days … -> only near the card`; moving
    along the edge far from the card brings nothing; within 15 DIPs of the card (65 to 135 DIPs down, 27 from the edge) it fades
    in; a click on it expands the panel and hooks.log says the count of 7 days starts over; collapse: the whole edge again.
  - Docked right: the same at the right edge.
  - Two windows: opening the panel in one leaves the other window's count and reach as they were.
  - The `⋯` ▸ Collapse tip's last line, and the cog's Collapsed card tip.
  - No `[exc] sidepanel card reach: …` line in hooks.log.

### 2u. The selected card's ring — 1 px of soft white (#DCDCDC) on every state (2026-12-01, NOT BUILT yet)

The user's request: *"When a card is selected in sidemenu, we need to have it shown selected. i consider 1.5px thick white
border, show me variations or other numbers or slightly grayer via html questions"*. Until then the selected card's 1 px
border took the card's STATE color, which all but vanished as a gray line on an idle card (3.4:1 against the panel) and as a
blue line on a blue band. Asked the same day with two questions. Each option was a page with two side panels drawn 1 DIP = 1
device pixel (one with a card per folder, one with a run of one folder's same-color cards), an ×8 view of the selected cards'
corners in true pixels, and a comparison table:

| Question | Answer |
|---|---|
| How thick should the ring around the selected card be? (1 px · 1.5, which draws 2 px · 1 px + a half-strength pixel outside the card · 3 px · today's 1 px in the state color) | **1 px** (I had recommended 1.5) |
| Which color should it be? (#FFFFFF · #F0F0F0, the titles' white · #DCDCDC · #C8C8C8 · #B4B4B4 · the state color, each at 2 px) | **#DCDCDC**, a soft white (my recommendation) |

```
 before: the state color                      now: #DCDCDC on every state
╭───────────────────────────────────╮         ╭───────────────────────────────────╮
│ Queue tickets              (band) │         │ Queue tickets              (band) │
│ ● idle  created 3d, active 2h ago │         │ ● idle  created 3d, active 2h ago │
│ queue-service / tickets           │         │ queue-service / tickets           │
╰───────────────────────────────────╯         ╰───────────────────────────────────╯
  a 1 px #808080 line: 3.4:1 on #2E2E2E       a 1 px #DCDCDC line: 9.9:1 on #2E2E2E
```

- **Why "1.5" was not a choice of its own.** XAML draws a Border's thickness in WHOLE pixels: WinUI's
  `CBorder::GetLayoutRoundedThickness` rounds it at the screen's scale (`XcpRound`, a half rounds up), and its renderers
  (`hwwalk.cpp`, `BaseContentRenderer.cpp`) draw the rounded value. At 100% — all three of the user's monitors, measured with
  `GetDpiForMonitor` that day — 1.5 and 2 both draw 2 px, and 2.5 and 3 both draw 3 px; at 125%, 1.5 draws 2 px and 2 draws
  3 px. The nearest thing to a real 1.5 px is a 1 px line with a half-strength pixel beside it (offered, not picked).
- **What it does.** `SidePanelStyleCardBorder` paints a selected card's constant 1 DIP border (`cardBack`'s `BorderBrush`) in
  `kSidePanelCardSelectedRingColor` (#DCDCDC, 9.9:1 against the panel's #2E2E2E). It is one color for every state, so the ring
  says "selected" and nothing else; the dot and the label say the state. Selected wins over hover, as before.
- **Not pure white.** #FFFFFF glares on the dark panel, and it is the color of Windows' keyboard-focus outline (a 2 px
  #FFFFFF ring in dark mode, which the panel's buttons and filter box show).
- **What stays.** The hover ring: the state color at half strength, or the closed gray at half strength on a closed card. The
  border's width: a selection change never resizes a card, so the list never moves. The card's ItemStatus (`selected`).
- **Where it applies.** Every card surface paints through that one function: the session cards, the closed cards below the
  CLOSED divider (§2r; their whole card is dimmed to 0.55, the ring with it), and the AI view's result cards (§2h,
  `_SidePanelAiRestyleSelection`). `SidePanelCardRingColor` and `SidePanelAiRingColor` now give only the hover ring's color.
- **Tested.** Not compiled (no build without the user's word): the change is one constant written like
  `kSidePanelCardBodyColor` beside it, and one brush built from it like the line it replaces. The previews' look was checked
  in a headless Chrome at a device scale of 1.
- **Check after the build** (no purge: no header, IDL or data member changed):
  - Select a tab: its card wears a thin light-gray line all round, on an idle (gray) card and on a running (blue) card with a
    blue band alike. A peeked card (a click) wears it; the card it left loses it.
  - Hover another card: its half-strength state-color line, as before. Hover the selected card: it keeps the soft white.
  - The AI view's result cards, and a selected closed card in the Closed list: the same ring (dimmed on the closed card).
  - No card moves by a pixel when the selection moves.

### 2v. A card's title pulses while the AI writes a new one (2026-12-24, NOT BUILT yet)

A card's right-click menu has **Rename Automatically** right under Rename (the shared session menu's line; AI_TITLES.md §13 has
the feature). While the new title is written, the card's title pulses, in every window that lists the session — the user's pick:
"The title pulses", "Also in the sidemenu panel cards. not on agent manager tab". Telegram's `/retitle` pulses it too.

- **The model's `titleWriting`** is set for every row of a list update after the open and the closed rows are assembled: a closed
  row's model is moved over from the last update, or comes from the history's worker, so its flag says what held then. Between two
  updates `_SidePanelRefreshIndicators` patches it in place beside the flash ring, so it follows within a tick of the job's start
  and the periodic tick is its belt. The AI view's result cards read it with the rest of their model.
- **The writer** is one call, `AgentSetTitlePulse(view.titlePulse, bandArea, title, titleWriting)`, after the title's text: the
  update that brings the new title also ends the pulse. The pulse is stopped before its card leaves the list, like the glyph.
- **The end** (`_SidePanelNoteRetitle`): a listed session's update runs at once, past the 500 ms throttle; a closed row re-asks the
  history, whose result holds its title. Collapsed, or under the AI view, the list only takes the pulse and stays dirty.
- The title is a TextBlock with no corner radius and one Composition loop while it pulses: no node and no frame at rest. In words
  the card's item status says `being renamed`.

### 2w. The header in pictures — a Search button that leaves only the cards, Closed's third view, ‹ ›, and a strip that shows or hides any button (2026-12-25, NOT BUILT yet)

The user's request of 2026-12-25: *"I would like you to make the search bar on the sidemenu can be hidden via a search icon. it
also hides the filters and only cards remain."* It grew with their answers the same day, in four rounds of questions, each asked
with live mockups of the panel:

| Question | Their answer | The others offered |
|---|---|---|
| What the filters that are on do while the bar is hidden | **Keep filtering** — "hiding is only visual: the same cards stay, with more room, and a blue dot on the icon says a filter or typed text is still on" | they rest until the bar is shown |
| Where the search icon goes | **Beside the funnel** — one new button between Closed and the funnel, and the funnel stays usable while the bar is hidden | the funnel hides too · the funnel moves down beside the box |
| Sum's picture (*"i want Sum to become a paper emoji"*) | **📃 Curled page** | 📄 · 📑 · 📖 · 🗒️ · 📋 · two white drawings |
| Closed's picture (*"give me creative new suggestions … (your own icons)"*) | **Pile of closed cards**, **Full color**, *"and X is colored half red half grey"* | a ✕ box with the pointer on it · a closed tab · a ghost · a closed sign · … ; the page's colors · white |
| Closed when it lists only closed sessions (*"a new tristate where it shows only closed"*) | **The ✕ fills up** — one picture for the three views: grey, half red, all red | a red pile · one big card · a box of cards · the pile with a funnel · … |
| The other buttons' pictures | **White with some color**, *"make the + smaller"* | color drawings · emoji · white as before |
| Where ‹ › go (*"lets add the < > buttons to the sidemenu"*) | **By the terminal** — at the far end of the line, where hiding them moves nothing else | beside ⋯ · at the window's edge |
| How the ⋯ menu shows and hides buttons (*"toggleable visibility from menu (and also toggleable visibility to any other which persists across all windows)"*) | **Strip in the menu** — all buttons side by side; a click shows or hides one in every window, and the menu stays open | a list with check marks and names |
| What a click on ‹ › does (their own note) | *"have a configuration if left and right actually on click moves to previous tab you were at or moves literally the left tab or right tab. where the default is previous approach and not left right."* | — |

```
 Docked LEFT                                      The box hidden: only the cards remain
┌─────────────────────────────────────────┐      ┌─────────────────────────────────────────┐
│ [⋯][▤][✕][⌕][⏷][+]              [‹][›]  │      │ [⋯][▤][✕][⌕]•[⏷][+]             [‹][›]  │  • the blue dot: what the hidden
│ [filter sessions…                 [AI]] │      │ ┌ card ───────────────────────────────┐ │    box holds still narrows the list
│ ● 4  ● 1  ● 5  ● 2   3 of 12            │      │ │ …                                   │ │
│ [● Running ✕]  Pause filter  Clear      │      └─────────────────────────────────────────┘
│ ┌ card ───────────────────────────────┐ │       Docked RIGHT: the tools mirror, ‹ › do not
│ │ …                                   │ │      ┌─────────────────────────────────────────┐
└─────────────────────────────────────────┘      │ [‹][›]              [+][⏷][⌕][✕][▤][⋯]  │
                                                 │ …                                       │
                                                 └─────────────────────────────────────────┘

 ⋯ the menu · ▤ Sum, the curled page · ✕ Closed, the pile of cards · ⌕ Search, the magnifier · ⏷ the funnel · + New
```

**The line** (`AgentMaster/SidePanelHeader.h`, pure; `_SidePanelApplyHeaderOrder` only writes what it says). Six TOOLS from the
window's edge in — `⋯`, Sum, Closed, Search, the funnel, `+` — that mirror with the dock (§2i), then the line's free room, then
**‹ ›** by the terminal: Back is left of Forward in BOTH docks, as in every browser. The header grid has nine columns: one per
button and the star between the tools and the arrows. A hidden button is collapsed (it waits in the star's column), and the tools
after it move up; the arrows keep their two columns whatever is hidden. Only columns, visibilities and the menu's placement move,
never the header's children, so every handler stays as the build made it and a reader of the line's order goes by position.

#### The pictures

Every button wears a drawing of 16 × 16 DIPs, one unit of it to a pixel at 100 % (`AgentSidePanelIcons.h`,
`AgentMakeHeaderPicture`), built twice: once on the button and once in the `⋯` menu's strip. Each shape is a Path as large as the
picture, so its geometry's coordinates are the picture's and layout rounding never moves a part of it. This replaces the words Sum
and Closed and the `+` / funnel glyph face of §2l (*The header's swap and one icon size*).

| Button | Its picture | Color |
|---|---|---|
| `⋯` | three dots | white |
| Sum | 📃, U+1F4C3, from the emoji font at 12 px; it keeps its size at a larger Windows text size, since the square is fixed | its own |
| Closed | three stacked cards, the front one with a ✕ | paper `#F3EEF8`, `#B0A6BD`, `#7D7489`; the ✕ red `#F03A3A` / grey `#9C94A6` |
| Search | a ring with a handle | white, blue glass `#5DB9FF` |
| Funnel | an outline, its lower part filled | white, gold `#F2B33D` |
| `+` | 8 × 8 and two pixels thick on whole-pixel lines (the mockup's was 12 × 12) | green `#58D873` |
| ‹ › | one stroke each | white |

- **On a lit button the white strokes turn black** (`AgentSetHeaderInk`: Search and the funnel): the fill is the light accent, and
  a Path does not take its button's foreground the way text does. ⚠ A new picture with white strokes on a button that lights needs
  its `ink` kept and set where the button's state is set.
- **The ✕ is two halves**, its left arms and its right arms, each with a brush of its own (`AgentPaintClosedPile`): a step
  recolors them, and the picture is never rebuilt.
- **One box for all** (`SidePanelDressHeaderButton`): a tool is 26 × 20 DIPs, an arrow 22 × 20. No button is a tab stop, so a click
  never takes the keyboard from the terminal by itself. Every button keeps its words for screen readers: Sum "Sum", Closed "Closed
  sessions", Search "Search box", the funnel "Filter the cards", `+` "Launch a session", `⋯` "More options", ‹ › "Back" / "Forward".

#### The Search button

`_sidePanelSearchBtn`, `am.side.search`, lit while the box shows. A click (`_SidePanelToggleSearchBar`, one tick later: it takes
away the row its own line stands on) hides the filter box, the stats line and the chips, or brings them back; the cards start right
under the buttons (the header's row gap goes with the box: XAML keeps a gap beside an empty row).

- **Hidden is only hidden.** The picked filters and the typed text narrow the list exactly as before. The funnel works too: a pick
  in its panel applies, and the box stays hidden.
- **The blue dot** over the button's corner says that something hidden still narrows the list (`SidePanelSearchDotShown`). It asks
  the chips' own question (`SidePanelAnyChipOn`), so a paused row, or one whose chips are all switched off, shows none. The tooltip
  says it in words, and so does the ItemStatus: `shown`, `hidden`, `hidden; still filtering`.
- **The keyboard.** Hiding hands it back to the terminal when the box holds it — first, before the box goes: collapsing a focused
  element drops the focus on whatever XAML finds next. Showing puts the caret in the box, ready to type.
- **The AI view lives in the box, so it goes and comes with it.** Hiding the box with AI on closes the view and brings the session
  cards back; showing it brings the view back, with the conversation and the unsent request still in the box
  (`_sidePanelAiWaits`). Meanwhile that text is a request and never a filter, nothing empties it, the AI toggle's signals rest, and
  the window's record still says AI is on. Coming back puts no caret in the box: focus there would start the search's claude.exe.
- **Nobody writes a hidden row.** The list update keeps the box's ItemStatus words and the dot current and leaves the row under
  the box alone; the update that brings it back writes it first, so a count from before the hide is never seen.

#### Closed's three views

Each click on **Closed** steps the list on (`_SidePanelStepClosedView`; §2r has the closed sessions themselves):

| View (`SidePanelClosedView`) | The list | The ✕ | The button | ItemStatus |
|---|---|---|---|---|
| open sessions | the open cards | grey | at rest | `off` |
| open and closed | the open cards, the divider, the closed ones | left half red | lit | `on` |
| **only closed** | the divider on the first row, then the closed ones | red | lit | `only` |

- **The third view asks no query of its own:** the closed rows are the second's, and the list update leaves the open ones out
  before it judges any. So the count, the stats line's circles, the funnel's counts and By Folder's speak of closed sessions alone.
- **They are every closed session on this computer, whatever the Card scope**, so the count's tooltip and the box's ItemStatus say
  "closed on this computer" there and name no scope.
- **A step to or from "only closed" scrolls the list to its top**: the cards that led it left, or came back. Closed sessions that
  join below the open cards move nothing.
- **By State can contradict it:** with ✓ Running (or ⊘ Closed tabs) and only closed sessions in the list, nothing is left. The
  list's last line says which button is in the way: "No open tabs: Closed lists only closed ones" (`SidePanelOnlyClosedHint`, the
  twin of §2l's "No closed tabs: Closed is off in the header").
- **The hover panel** starts with the view in words, since the button tells the three apart by color alone: the heading CLOSED
  SESSIONS, then what the list holds and what the next click brings ("Open and closed sessions. A click leaves only the closed
  ones."; `am.side.sess.view`), then the count and the scopes as before.
- **Stored as two booleans**, `sidePanelHistory` and, beside it, `sidePanelHistoryOnly`: a build from before the third view reads
  the first alone and lists open AND closed sessions — more cards, never fewer. A record that has only the first key means "open
  and closed" and never borrows an "only" from the defaults (`SidePanelClosedViewSeed`).

#### ‹ › in the header

The tab row's Back and Forward again (TAB_TRAIL.md): one wiring (`_TabTrailWireButton`) and one repaint (`_TabTrailRefreshButtons`)
serve both pairs, so they cannot come to differ — a click, the lists of a right-click and of press-and-hold (under the button that
was pressed), the graying. Their tips wait the panel's 3 s. **What a click goes to** — the tab you were at, or the tab on the left /
right — is one setting for both pairs in every window: TAB_TRAIL.md *What a click on ‹ › does*. The `⋯` menu has it right under the
strip (**‹ › go to: the tab you were at ▸**, `am.side.arrows`), and so has the cog.

#### The buttons you see

The `⋯` menu (§2i) has a new group between the card items and the dock: a STRIP of the line's buttons, then what ‹ › go to.

```
 │ ───────────────────────────────────────────────────────────── │
 │  Buttons on this line, in every window                        │
 │  ┌────────┐┌────────┐┌────────┐┌────────┐┌────────┐┌────────┐ │   lit: the button is on the line;
 │  │  ‹ ›   ││   ▤    ││   ✕    ││   ⌕    ││   ⏷    ││   +    │ │   dark, its picture faded: hidden
 │  │  Back  ││  Sum   ││ Closed ││ Search ││ Filter ││  New   │ │
 │  └────────┘└────────┘└────────┘└────────┘└────────┘└────────┘ │
 │  ↹  ‹ › go to: the tab you were at                          › │
 │ ───────────────────────────────────────────────────────────── │
```

- **A click shows or hides that button** (`_SidePanelToggleHeaderItem`) in every window at once and at every start, and the menu
  stays open: the cells are Buttons inside one tall menu item (the Keep awake row's way), and the row swallows the presses that no
  cell takes. ‹ and › are ONE cell: one arrow without the other is half a control.
- **A hidden button only leaves the line: what it switched on stays on.** A list that shows closed sessions keeps showing them with
  Closed hidden, and a box hidden by Search stays hidden with Search gone (its dot goes with it).
- **`⋯` has no cell:** it holds the way back.
- **The keyboard:** ↑ / ↓ reach the row, ← / → move between its cells (a white edge says where), Space or Enter switches one (a key
  held down switches once). ⚠ In the PREVIEW key events, or the menu item would take Enter and close the menu.
- If XAML refuses the row's template, the menu shows a plain submenu of check lines instead (logged once per open).

#### Sizes and what is saved

**The panel's narrowest width follows the line** (`_SidePanelMinWidthPx`): the larger of 192 DIPs, what a card needs, and the line's
own need, `SidePanelHeaderMinWidth` — **237** with every button on it, 193 without ‹ ›, 63 with `⋯` alone. So no drag pushes a
button out of the panel, and one put back can widen a narrow panel at once. (The line of words needed 190.7: §2s.)

| What | Where | Rule |
|---|---|---|
| the box hidden | `WindowRecord::sidePanelSearchHidden`, `AppSettings::sidePanelSearchHidden` (false = shown) | per window; the last change is the new windows' default (Sum's rule, §4) |
| Closed's view | `sidePanelHistory` + `sidePanelHistoryOnly`, in both | the same rule; the two always written together |
| the hidden buttons | `AppSettings::sidePanelHiddenButtons`: their words in the strip's order, `trail sum closed search filter new`; "" = every button | one state for every window, broadcast at once; a word this build does not know is kept |
| where ‹ › go | `AppSettings::tabArrowsNeighbor` (false = the tab you were at) | one state for every window, broadcast at once |

All of them are written outside the cog's form, so BOTH cog-Save preserve blocks keep them from disk. Damage never takes a button
away: a value of the wrong type reads as every button shown, the box shown, open and closed sessions, the trail.

**UI Automation** (E2E_TESTING.md §6.3): `am.side.search`; `am.side.back` / `am.side.forward` (ItemStatus empty when a click goes
somewhere, else `closed sessions only`, `no tab there` or `nothing`); `am.side.buttons` with `am.side.buttons.<trail | sum | closed |
search | filter | new>` (`shown` / `hidden`); `am.side.arrows` with `.trail` / `.neighbor`; `am.side.sess.view`. Closed keeps
`am.side.sess`, Sum its name.

**In hooks.log:** `[nav] sidepanel search box -> hidden|shown` (never the words in it), `sidepanel sess -> off|on|only (…)`,
`sidepanel header button <word> -> hidden|shown (every window)`, `tab arrows go to -> the tab beside|the tab you were at (<who>)`;
the build's `[sidepanel]` line names `search=`, `sess=`, `ai=waits` and `hidden-buttons=N`.

**Cost.** Pictures are Paths without a rounded parent, so a button adds no composition node of its own beyond its template's. A list
update repaints the Search button through compares alone, and writes nothing while nothing moved. The strip is built when the menu
opens and dropped at its next open.

**Written, NOT run** (nothing was compiled, no test was started): `TestSidePanelHeader` (the hidden buttons' words, every button's
column in both docks for every set of hidden ones, the widths, the strip's keys, the Search button's dot and words), the three views
and the only-closed line in `TestSidePanelHistory`, the count's tooltip in `TestSidePanelStats` (`tests_sidepanel.cpp`),
`TestTabArrowNeighbor` (`tests_tabtrail.cpp`), the new keys in `TestWindowRecord` and `TestAppSettings` (`tests_persistence.cpp`); the
e2e driver's new helpers and SP-23, SP-24, SP-25 (flows/02-side-panel.md; `needs_fix("SP-F8")`).

**Check after the build** (PURGE: `TerminalPage.h` and `SessionModels.h` gained data members):
- The line reads `⋯ 📃 pile 🔍 funnel +` from the window's edge and `‹ ›` by the terminal, in both docks (Back on the left in both);
  the white strokes are black on a lit button; the `+` is small, green and sharp. At the narrowest panel nothing is cut.
- The magnifier: the box, the counts and the chips go and the cards start right under the buttons; again, and all is back with the
  caret in the box. Type a word, hide: the same cards and the blue dot; pause the filter first: no dot. The keyboard is in the
  terminal after hiding from inside the box.
- With the box hidden, pick a state in the funnel: the cards narrow and the dot appears; the box stays hidden.
- AI on with an unsent request, hide: the session cards, all of them; show: the AI view and the request are back, and no claude.exe
  started.
- Closed, three clicks: the ✕ goes grey → half red → red → grey, the list as in the table. Only closed: the list starts with
  "CLOSED · N", the count reads N sessions, the circles are the closed one alone; ✓ Running then leaves the one dim line. Resting on
  the button says the view in words.
- `⋯`: the strip has six lit cells; Closed's: it goes dark, the button leaves the line in every window, the menu stays open and the
  closed sessions stay listed; again: it is back. ← → and Space do the same. Esc closes the menu.
- Drag the panel to its narrowest, hide ‹ ›: it can go narrower; show them: it widens.
- Restart: the box, the view and the buttons are as they were; a new window opens like the last change.
- ‹ › as in TAB_TRAIL.md §6; a right-click on one opens its list there.
- hooks.log: the lines above and no `[exc]`.

### 2x. The card of the tab on screen is always in view — a tab change glides the list to it, and it sticks to the edge it leaves by (2026-12-26, NOT BUILT yet)

The user's request of 2026-12-26: *"When user changes the selected tab, the cards in sidemenu needs to scroll to the selected to
have it in view. suggest how as html questions"*. Four questions, each asked with a working mockup of the panel:

| Question | Their answer | The others offered |
|---|---|---|
| Where the tab's card stops | **A third down, if needed** — "Out of view: the list glides and stops with the card a third of the way down, its neighbors in sight. Already in view: nothing moves." | always a third down · the nearest edge, as `⌖` did · first in view |
| How the list gets there, and how the eye finds the card | **Glide, then a glow** — "A short glide shows which way the list went, then the card lights up for a second, also when the list did not have to move." | a glide · a jump and a glow · a jump |
| While you stay in the tab, its card can leave the view (a prompt you send moves it to the top) | **Stick it to the edge** — "The list never moves by itself. The card stays stuck to the edge it left by, so it is always in sight, and takes one card's room there." | the list follows the card · it follows, with a button to go back · it stays, as it did |
| What the list shows when a filter hides the card | **Its card on top**, *"as its sticked to the edge without filter or search. and dont say 'your tab ...'"* | the card kept in the list, a dashed ring round it · a line that says why, with a Show button · nothing, as it did |

So ONE stuck card serves the last two: it looks the same at an edge and on top, and no text says whose tab it is.

```
 The tab changed                        Its card left the view                 The typed text or a filter hides it
┌──────────────────────────────────┐   ┌──────────────────────────────────┐   ┌──────────────────────────────────┐
│ ┌ card ────────────────────────┐ │   │ ┌ the tab's card ────────────▲─┐ │   │ ┌ the tab's card ──────────────┐ │
│ └──────────────────────────────┘ │   │ └──────────────────────────────┘ │   │ └──────────────────────────────┘ │
│ ╔ the tab's card ══════════════╗ │   │ ░░░░░░░░░░ its shadow ░░░░░░░░░░ │   │ ░░░░░░░░░░ its shadow ░░░░░░░░░░ │
│ ╚══════════════════════════════╝ │   │ ┌ card ────────────────────────┐ │   │ ┌ card: the first one listed ──┐ │
│ ┌ card ────────────────────────┐ │   │ └──────────────────────────────┘ │   │ └──────────────────────────────┘ │
│ └──────────────────────────────┘ │   │ ┌ card ────────────────────────┐ │   │ ┌ card ────────────────────────┐ │
└──────────────────────────────────┘   └──────────────────────────────────┘   └──────────────────────────────────┘
 a third of the view above it, lit      over the list's edge; ▲ or ▼ is the     in a room of its own above the first
 for a second                           way to its place: a click goes there    card, without an arrow
```

#### A tab change

`_SidePanelRevealTabCardNow` pays the scroll that §2a owes; where to is `PlanSidePanelTabCardScroll`.

- **Out of view:** the list glides until a third of the view is above the card. A card that is cut off by more than 2 DIPs counts as
  out of view. Near the list's ends the card stands higher or lower than a third: the first card stays the first. The glide is the
  ScrollViewer's own animated scroll (`ChangeView`), so it moves like every other scroll in Windows.
- **Far away** (more than 1.3 views): the list first HOPS to 0.8 of a view before its goal, on the side it comes from, and glides the
  rest. The way it went still shows, and no glide has to pass, and build, hundreds of cards. The rows around the goal get their
  cards before the hop (§2f), so no empty stretch is ever on screen. ⚠ The hop and the glide are two ticks: a jump takes effect at
  the next layout, and an animated scroll asked for before that would start from the old place.
- **In view:** nothing moves.
- **Then the card lights up**, in all three cases: a white ring of 2 DIPs on its edge and a shine that falls 24 DIPs inward from it.
  It is there at once, stays full for 0.4 s and is gone after 1.25 s: a composition animation of one overlay's opacity
  (`SidePanelMakeCardGlow`, `AgentOpacityRun`), which also ends on the right value when it is cut short. It waits for the glide to
  end: at the goal, or, when the user took the wheel meanwhile, once the list stood still for 200 ms
  (`NextSidePanelTabCardGlideStep`). With Windows' animations off it stands still for a second.
- **A double-click on a card in the list changes the tab and nothing else:** the card is under the pointer, so nothing moves and
  nothing lights up (`_SidePanelTabCardNoteJump`; it answers for the one tab change it brings, within 5 s).

#### The stuck card

A second card of the session, made by the list card's own builder and wired by the list card's own handlers
(`_SidePanelBuildCardSkeleton`, `_SidePanelWireCardHandlers`, the view's `tabCard`), and fed with the model of the session's row. So
its status icon with every motion, its ribbons, note, queue mark and pushpin, its hover and its right-click menu are the card's.
What is its own:

- **Where it is** (`SidePanelTabCardPlaceFor`, asked at every scroll step, list update and layout): at the edge its row is past; on
  top of the list when the typed text or a filter keeps the card out; nowhere while the card itself shows whole.
- **It lies OVER the list**, on a strip in the list's color, and casts a shadow of 18 DIPs on the cards beside it; without the
  shadow it would read as the next card in line. At an edge it takes no room: it covers the card under it, and no row moves. On
  top a room of one row is made for it above the first card (the ScrollViewer's top `Padding`), so it covers none.
- **The arrow**, ▲ or ▼ at the right end of its band, says which way its place in the list is. A **click** selects the session, like
  a click on any card, and goes there the way a tab change does. On top there is no arrow and the click only selects: a card that
  is hidden has no place in the list.
- **Its tooltip** is the card's, with another last paragraph: which way its place is and what a click does, or that the typed text
  or a filter hides it. Nothing else explains the card, by the user's comment.
- **The wheel over it turns the list, and the scroll bar lies over it:** its frame hangs inside the cards ScrollViewer's own
  template, right after the `ScrollContentPresenter` (`_SidePanelTabCardEnsureHost`, looked up at every appearance; a template
  without that part puts it over the ScrollViewer instead, where the wheel does not reach the list).
- **There is none** with ⌖ off, on the Agent Manager page and in a tab without a session, on a collapsed panel and under the AI view,
  in the list of closed sessions only (§2w: a view, not a filter), and in a list less than two cards tall, which it would mostly
  cover.

#### What keeps it quiet

- **Between a list update and its layout the stuck card neither comes nor goes.** Until then a row's place is its number times the
  row height, which taller cards above it (an emoji title's) put a few DIPs off: enough to part "whole" from "cut off", so the
  stuck card would flash at every update.
- **A double-click on a listed card while a hidden card stands on top:** the new tab's card is in the list, so the room on top is not
  needed any more, but it stays until the pointer has left the list. Taken away at once, every card would jump up by one row
  under the pointer. From one hidden card to the next the room stays as well.
- **After a click on the stuck card** a press on a list card within the double-click time is ignored: the list has moved under the
  pointer, and it is the second press of a double-click that was meant for the stuck card.
- **A tab that goes on with another session** (a `/clear`, a `/resume`, a `/handover-here`, the bind of a typed claude) is followed by
  the next list update without a scroll (`_SidePanelTabCardFollowTab`): the tab did not change. A window that opens does not glide
  either; the stuck card shows if the restored tab's card is out of view.

#### The rules, what is saved, the logs

**The rules are pure** (`AgentMaster/SidePanelTabCard.h`): `SidePanelTabCardSideOf` (does a row show whole, and which way is it if
not) serves both the scroll and the stuck card, so a card the list was just taken to can never also stand at an edge. The page reads
the ScrollViewer, moves it and draws (`TerminalPage::_SidePanelTabCard*`, over one `AgentSidePanelTabCard` per window).

**Saved:** the switch alone, `AppSettings::sidePanelTabCardInView` (§2a, §4). Each window keeps the card of its own tab.

**UI Automation** (E2E_TESTING.md §6.3): the stuck card's title is `am.side.tabcard.<key>`, with a list card's ItemStatus; its arrow
`am.side.tabcard.arrow` is named "Its place is further up" / "Its place is further down" and is out of the tree on top of the list;
its note glyph and queue mark are `am.side.tabcard.note.<key>` and `am.side.tabcard.queue.<key>`. The light has no element.

**In hooks.log**, a line per tab change: `[sidepanel] tab card <sid8>: row 3, 0 -> 98 (window <w8>)` (the row, and the glide's two
offsets in DIPs), `… row 31, 1366 -> 1846 after a hop` (from where the hop landed), `… row 2 is in view`, `… hidden by the text or a
filter, so on top of the list`; `… in one jump` when the hop had no effect. A click on the stuck card: `[nav] sidepanel tab card -> its place <sid8>`; the switch: `[nav] sidepanel scroll-to-tab ->
on|off`, and `scroll-to-tab=` in the panel's build line.

**Cost.** At rest nothing runs. A scroll step costs one row lookup (a remembered row, nearly always right) and a few comparisons; a
list update one string comparison per session that the text or a filter drops. The stuck card is one card more per window, built the
first time it is needed and kept; its rounded shapes are childless like every card's, so it adds no composition node. The light is
one overlay for a second, with a node of its own while its opacity moves. A 120 ms clock ends the glide and the light; it runs only
while one of them is under way, and `~TerminalPage` stops it.

**Written, NOT run** (nothing was compiled, no test was started): `TestSidePanelTabCard` (`tests_sidepanel.cpp`: the slack at both
edges, the rest a third down, the list's ends, lists lower than a card, the hop and the glide after it, every place of the stuck card,
the glide's end, and 40,000 random tab changes held against the list's own planner — no scroll for a card in view, always one for a
card that is not, never a stuck card beside a card that shows whole, never a row without a card where a hop lands), the key in
`tests_persistence.cpp`, and SP-03's e2e test (`test_side_panel.py::test_the_tabs_card_stays_in_view`, `needs_fix("SP-F9")`). What
did run is a copy of the rules in Python: it gave every number the unit test expects.

**Check after the build** (PURGE: `TerminalPage.h` and `SessionModels.h` changed their data members):
- Change tabs in every way (the strip, Ctrl+Tab, ‹ ›, a notification): the list glides, the card stands a third of the way down with
  cards above and below it, and lights up once. A tab whose card is in view: only the light. The keyboard stays in the terminal.
- In a GLOBAL list of 1,000+ cards, a tab at the far end: a hop, a short glide, no empty stretch, no pause in a terminal that is
  writing (`[ui-latency]`).
- Double-click a card: its tab comes up; the list stays as it is, and nothing lights up.
- Scroll the tab's card out of view with the wheel, the scroll bar and a finger: it sticks to the edge as its row passes it, without
  a flash and without moving a card; back in view, it is gone. The shadow falls on the list's side; the arrow reads on a light and
  on a dark band; the scroll bar is over the card; the wheel over the card turns the list.
- With MOST RECENT, scroll down and send a prompt from the tab: the list stays, the card sticks to the top edge with ▲. A click on it:
  the list goes to its place, and the card there lights up. A right-click: the card's menu; Rename and Tags open at the stuck card.
- Type a text that hides the tab's card, then pick a filter that does: the card stands on top, one row above the first card, no
  arrow, no words; empty the box: it is gone and the first card is back at the top. Change to another hidden tab meanwhile: the
  cards below do not move. Double-click a listed card: they stay until the pointer leaves the list.
- `/clear` in the tab: the stuck card goes on with the new conversation, the list stays. A shell's tab and the Agent Manager page:
  no stuck card. Closed ▸ only closed sessions: none. A panel dragged so low that less than two cards show: none.
- `⋯` ▸ Scroll to the selected tab off, with two windows open: no scroll, no light and no stuck card in either; on: the list goes to
  the tab's card at once. The first start of this build: it is on, whatever the old scroll's switch said.
- Windows' animations off: the list still gets there, and the light stands still for a second.
- hooks.log: the lines above and no `[exc]`.

## 3. BOTTOM — the selected session's summary (a fill-hosted AgentTabOverlay)

The bottom area hosts a REAL `AgentTabOverlay` whose summary panel is switched into the new
**fill-host mode** (`SetSummaryFillHost`, called before `Initialize`): the per-tab pencil
panel's entire pipeline — off-thread `AnalyzeSessionTranscript` + `RenderSummaryBox`/
`RenderCodexSummary`, the live times bar, the wrap/truncate/whole-conversation toggles, the JUMP
buttons, the context menus — reused verbatim, with four differences:

- it stretches to the HOST slot (fractions + the 50%-of-pane cap ignored; the body viewport's
  MaxHeight tracks the slot height minus the panel's own chrome, change-gated + re-applied on a
  deferred tick so it can never layout-cycle);
- the resize GRIPS are never built (the panel's splitters own sizing; a grip's drag-persist
  would corrupt the per-tab GLOBAL fractions);
- it is never dimmed (`SetOverlayOpacities(1,1)`) and always enabled — independent of the
  per-tab pencil global;
- it draws NO FRAME (2026-10-05): no border, square corners, and a transparent fill, so the
  bottom area's own `#252525` shows through and the summary reads as the area's content. The
  per-tab panel keeps its 1 px 25%-white border, 4 px rounded corners and `#202020` fill, which
  mark a card floating over a terminal. The fill is transparent, not null: a `Border` without a
  background is not hit-testable in its empty parts, and the right-click menu must still open on
  the gaps between rows. Square corners also drop the rounded-corner clip, which XAML backs with a
  composition node (UI_THREAD.md §10h).

With **Sum** OFF (§2d) this area and its splitter are hidden and the overlay is RELEASED (no
registry observer, no analyses); turning **Sum** back on rebinds it to the current selection.

It is DELIBERATELY not in `_claudeOverlays` (that map is keyed by session id and may already
hold the session's own per-tab overlay), so `_ToggleSummaryWrap`/`Truncate`/`History` and the
settings broadcast push the flags to it explicitly (`_SidePanelApplySettings`). A same-id bind
just kicks the cheap mtime-gated `RefreshSummaryContent`.

**One overlay per window, rebound** (UI_THREAD.md §20i item 6, the owner's pick "A + incremental
analysis"; NOT BUILT yet). The overlay is **summary-only** (`AgentTabOverlay(SummaryOnly)`): it
builds no badge — no rows, no copy menu, no restart row, which this area never showed but which
were built, and rebuilt at every change of the shown session. The first bind makes it; every bind
to another session **rebinds** it (`AgentTabOverlay::RebindSummary`): the registry observer moves
to the new id, every per-session fact resets (the transcript path and its mtime gate, the times,
the rows, the ▸ buttons and their highlight, the pacing), the body clears and scrolls to its top,
and the new session renders as a first load. A load still running for the previous session never
lands: the overlay's generation number moves and that load's completion drops its result. The
session-keyed page handlers (▸ jump, eligibility, adjacent prompt, draft, Show Transcript) are
re-pointed first (`_SidePanelWireSummaryHandlers`). A rebind that throws half-way drops the
overlay and makes a fresh one (logged). A tab switch therefore no longer makes and destroys ~120
XAML objects.

**It sleeps while nobody can see it, and paces its re-analyses** (the same rules as every tab
badge's panel, TAB_OVERLAY.md §13e *The view and the pacing*): its view
(`_SidePanelSummaryView`) is **Unseen** while the panel is collapsed, under the Sessions page, or
its window is minimized — no 5-s timer, no registry copy, no transcript read; the view coming back
(an expand, the Sessions page closing, the window restored) catches it up at once. Shown, it is
**Foreground** in the active window (a grown transcript re-analyzed at most every max(5 s, 4 × the
last analysis)) and **Background** in another window (at most every max(30 s, 4 × …)).
`_SidePanelSyncSummaryView` re-tells it after a collapse / expand, the Sessions page's show, hide,
dismiss and restore, the window's (de)activation and minimize (`_SyncSummaryViews`), and every
bind.

**The whole conversation.** The Messages list reads as ONE conversation: every prompt of the
sessions this one continues — a fork's parent, a plan-mode restart's parent, a `/clear`
predecessor, a `/handover` origin, followed **upstream only** — numbered 1..N straight through,
with a thin separator naming each earlier session's id (first 8 characters) at the boundary of
its last prompt. Since 2026-11-28 (the owner's request, NOT BUILT yet) the list is drawn NEWEST
FIRST — the latest message right under the Recap, `N. … 2. 1.` down the area, each message
keeping its number, the older ones reached by scrolling — so a separator sits ABOVE the earlier
session's part it names. Clicking a separator copies that full id and pops "Copied the session id
of the conversation below" (TAB_OVERLAY.md §13e *Newest first*).
Wherever a `/compact` cut the conversation, a dim, unclickable rule says so between the prompts
it separated — `─ compacted · auto · 923k→27k ─────` (2026-11-20, NOT BUILT yet; several in a row
share one `×N` line, and the numbers run straight past it). The Sum-off rich card (the tab's card,
beside the panel) shows the same lines, and lists its Skills / Files one line per item.
Because the side panel's one overlay is rebound to each selected session (above), the chain walk is
cached engine-side (`CollectConversationUpstream`'s process-wide cache), never per overlay —
re-selecting a card re-reads nothing. TAB_OVERLAY.md §13e has the rules (*Compaction lines* for the
new marks).

### Which session the summary shows — FOLLOW the terminal vs PEEK a card

The bottom summary tracks **the session you are working IN by default, and the card you click
when you deliberately peek another.** Two inputs drive the one selection (`_sidePanelSelectedId`
= card highlight + summary):

- **FOLLOW (default)** — the summary shows the **focused terminal tab's** session. On a tab
  switch this rides the existing `_SyncManagerSelectionToTab`; and — the key case — whenever you
  **re-engage the terminal content** (a click into it, or focus landing inside it),
  `_SidePanelFollowFocusedTab` snaps the summary + card highlight back to the focused tab. It is
  hooked to `TabContent`'s `PointerPressed` (`AddHandler`, `handledEventsToo` — `TermControl`
  marks its presses Handled) plus its bubbling `GotFocus`. The panel's OWN controls live in a
  SIBLING `ContentArea` column (not under `TabContent`), so touching cards / search / the summary
  never fires these — only touching the terminal does, which is exactly what ends a peek. The card
  list stays where it is (2026-12-26, NOT BUILT yet; it scrolled to the focused tab's card before): when that
  card is out of view it is stuck to the list's edge (§2x).
- **Focus that is HANDED BACK is not a touch** (2026-10-24, NOT BUILT yet; the user's two reports
  that day: "Move to Idle/Done" in the 5th card's menu selected the TOP card and jumped the list to
  the top, and closing the menu WITHOUT a choice jumped it too). A card's context menu takes
  keyboard focus when it opens (`MenuFlyout::ShowAt`, the standard show mode), and when it closes
  WinUI gives focus back to the element that had it, the terminal. That return raised the
  terminal's `GotFocus`, so every way of closing the menu — an item, Esc, a click outside it —
  ended the peek of the very card it was opened on and, with ⌖ on, scrolled the list to the
  focused tab's card (§2a). Now the `GotFocus` follows only when focus came from the terminal
  column itself (another pane) or from the side panel's own controls (its filter box). Everything
  else keeps the peek, so the selection and the list stay where they were: focus arriving from
  NOWHERE, focus handed back by a page overlay (the transcript reading view of the same menu's
  **Show Transcript**, the command palette), focus from the title bar's tab strip, and focus from
  an element already gone (a tab switch's previous terminal, whose own funnel moved the selection
  already).
  - **Why "from nowhere" is the menu's case** (read in WinUI's source — microsoft-ui-xaml
    `Popup.cpp`, `Control.cpp`, `FocusMgr.cpp`): `CPopup::Close` first takes the popup's content
    out of the tree. The focused element in it (a menu item, or the menu itself) leaves, and its
    `CControl::LeaveImpl` asks `CFocusManager::SetFocusOnNextFocusableElement` for a new home.
    While the menu is still listed open, every candidate lies in the closing popup (its next tab
    stop, or the popup itself, which `GetFirstFocusableElement` returns while a light-dismiss
    popup is open), so focus ends on the popup or nowhere. Only then does `Close` give focus back
    to the element that held it before the popup opened — and only in those two states ("nothing
    now has focus", or the popup still holds it). The terminal's `GettingFocus` therefore names
    no previous element, or one inside the closed popup, never one under the terminal column or
    the panel.
  - **The first version of this rule** (a0e892b90, never built) read "from nowhere" as the window
    regaining activation and FOLLOWED, so it fixed neither report. A window coming back to the
    foreground keeps the peek now too: it is not a touch of the terminal either. (Before
    a0e892b90 every `GotFocus` followed; the original rule named the window regaining activation
    as one of its cases — whether XAML Islands raises the terminal's `GotFocus` then was never
    measured.)
  - **How it is wired:** `TabContent`'s `GettingFocus` (`AddHandler`, `handledEventsToo`; raised
    synchronously, while the element losing focus can still be asked where it lives) records
    whether the arrival ends a peek (`SidePanelFocusArrivalEndsPeek`) and, for a kept peek, where
    focus came from (`SidePanelFocusOriginText`: "nowhere", or the element's runtime class and
    `x:Name`); the `GotFocus` that follows consumes both.
  - **The log line:** a kept peek that the follow would have ended writes one hooks.log line,
    naming where focus came from — the evidence, on a real build, of which case a hand-back was:
    `[sidepanel] focus came back to the terminal from <nowhere (…) | a runtime class, e.g.
    Windows.UI.Xaml.Controls.MenuFlyoutPresenter>, not by a click into it: the selection stays on
    <sid8> (the focused tab shows <sid8>; a click into the terminal ends the peek)`.
  - **A press that only closes a light-dismiss menu** is not a terminal click either, even one on
    the terminal: while such a popup is open its popup root hit-tests every point of the window
    (`CPopupRoot::HitTestLocalInternalImpl`), and `CPopupRoot::OnPointerPressed` closes the menu
    and marks the press handled, so it reaches no element and `TabContent`'s `PointerPressed`
    never sees it. The next click into the terminal ends the peek.
- **PEEK** — clicking a **card** pins the summary to THAT session (drives the Manager lens too,
  "like the board card"); it holds until you re-engage the terminal. Because a non-focusable card
  `Border` doesn't move keyboard focus off the terminal, `PointerPressed` (not `GotFocus`) is the
  reliable "back to work" trigger.

`_SidePanelFollowFocusedTab` is gated on `StartupState::Initialized` (never clobber the
restore-seeded selection) and on the focused tab being a managed session (the Agent Manager page — no tab at all / a
`pwsh`·`cmd`·external shell resolve empty → the current peek is kept, nothing to summarize). It
passes `driveManagerLens=false`, so a terminal click moves ONLY the side panel — the Manager
board/tree/Prompt Queue keeps its own deliberate selection. The same-id early-out in
`_SidePanelSelectSession` makes the steady state (already on the focused tab) free, so hooking
these high-frequency events costs nothing at rest.

## 4. Persistence — per window, last-one-wins defaults

The user contract: **both separators persist PER WINDOW (not per tab), and the last one to
resize sets the default for new windows.** Collapse and the **Sum** summary area follow the same
rule; the dock side is GLOBAL-only; the **card scope is per-window ONLY** (no global default — see
below).

| state | per-window (windows/<id>.json) | global default (settings.json) |
|---|---|---|
| panel width | `WindowRecord::sidePanelWidthFraction` (0 = unset) | `AppSettings::sidePanelWidthFraction` (0.22) |
| cards/summary split | `WindowRecord::sidePanelSplitFraction` (0 = unset) | `AppSettings::sidePanelSplitFraction` (0.5) |
| collapsed | `WindowRecord::sidePanelCollapsed` (-1 = unset) | `AppSettings::sidePanelCollapsed` (false) |
| summary area hidden (**Sum** off, §2d) | `WindowRecord::sidePanelSummaryHidden` (-1 = unset; written only when set; a non-bool value reads unset) | `AppSettings::sidePanelSummaryHidden` (false = **shown, the default** — the pre-toggle layout) |
| dock side | — | `AppSettings::sidePanelOnLeft` (true = **left, the default**; false = right) |
| card scope (LOCAL/GLOBAL) | `WindowRecord::sidePanelGlobal` (absent = LOCAL; written only when GLOBAL) | — **none by design**: every new window starts LOCAL |
| `⌖` scroll to the selected tab: the card of the tab on screen is always in view (§2a, §2x) | — | `AppSettings::sidePanelTabCardInView` (true = **ON, the default**; absent key = ON) — a GLOBAL preference, broadcast live to every open window. The older scroll's key, `sidePanelScrollToSelectedTab`, is not read (§2a) |
| the filter box's **AI** toggle (§2h) | `WindowRecord::sidePanelAiMode` (-1 = unset; written only when set; a non-bool value reads unset) | `AppSettings::sidePanelAiMode` (false = **the session cards, the default**) |
| the header's **Closed** button (§2r) and its third view (§2w) | `WindowRecord::sidePanelHistory` + `sidePanelHistoryOnly` (-1 = unset; written only when set; a non-bool value reads unset; the second is read only beside the first) | `AppSettings::sidePanelHistory` + `sidePanelHistoryOnly` (false = **the open cards alone, the default**; the two always written together) |
| the header's **Search** button (§2w) | `WindowRecord::sidePanelSearchHidden` (-1 = unset; written only when set; a non-bool value reads unset) | `AppSettings::sidePanelSearchHidden` (false = **the filter box shown, the default**) |
| the header's **hidden buttons** (§2w *The buttons you see*) | — | `AppSettings::sidePanelHiddenButtons` (words, `"sum closed"`; `""` = **every button, the default**) — GLOBAL, broadcast live to every open window; an unknown word is kept and hides nothing |
| what a click on **‹ ›** goes to (TAB_TRAIL.md) | — | `AppSettings::tabArrowsNeighbor` (false = **the tab you were at, the default**) — GLOBAL, broadcast live; also in the cog |
| the Sess hover panel's scopes (§2r) | `WindowRecord::sidePanelHistoryScopes` (-1 = unset; written only when set, as TOKENS — `"paths prompts replies fuzzy"`, `""` = none chosen; a non-string value reads unset, an unknown token is skipped) | `AppSettings::sidePanelHistoryScopes` (no scope = **names, folders, branches, ids — the default**; stored as tokens) |
| a card's **Pin to Top** (§2j) | — | — **per SESSION instead**: sessions.json's `SessionInfo::sidePanelPinnedAtUnixMs` (absent / 0 = not pinned), so the pin follows the session into every window's list and through a restart |
| the card list's **filters** (the funnel, §2l) | `WindowRecord::sidePanelFilters` (the `"sidePanelFilters"` object; absent = no filter; written only while a filter is set; read back normalized — a malformed part reads as "not set"). The pause and the chips switched off (§2l *Pause filter, Resume filter and a chip's click*) ride in the same object — `"paused"`, `"off"` (facet tokens), a folder's `"off"` — each only while set; a malformed switch reads as ON. The two filters a card's menu sets (§2l *The card's Filter menu*) are `"branch"` (the branch's name) and `"forkFamilyOf"` (the id of the session the fork family is of — never its members, which are worked out at every update); since 2026-11-28 each may hold several values (§2l *A pick adds to the filter*): the first stays in that key, and two or more add the whole list as `"branches"` / `"forkFamiliesOf"`, trusted only while its first entry is that key's value. By State's Closed tabs is `"closed"` (its ⊘ `"notClosed"`), a flag beside the `"states"` list, never a word in it (§2l *Closed tabs*); By Queue has five keys of its own, `"queued"`, `"queue"`, `"notQueued"`, `"notQueue"` and `"queueOff"` (§2l *By Queue*) | — **none by design**, like the scope: every new window starts unfiltered. The typed text of the filter box is not kept (the box starts empty, as before), and neither is its chip's switch |
| the collapsed card's **reach** count (§2t) | `WindowRecord::sidePanelCardLastDay` (`"yyyy-mm-dd"`, the local day the count last moved) + `sidePanelCardDaysUnopened` (the distinct days of use with the panel collapsed since it was last open), written together and only once the count moved; absent or damaged = 0 days, the whole edge | — **none by design** (the user's "Each window its own"): a new window starts at 0 |

- **The card scope is the one field with NO last-one-wins export**: `_SidePanelSetScope`
  persists it through the window-record autosave alone — never `_SidePanelPersistDefaults`, and
  there is no `AppSettings` field to seed from. A window that flips to GLOBAL keeps that for
  itself; a new window (or a pre-feature record, where the key is absent) starts LOCAL. This is
  what guarantees one window's fleet-wide view can never leak into another window's list — the
  bug that motivated the scope ("the upper list shows the tabs of a different window").
- **The filters follow the scope's rule** (§2l): `_SidePanelSetFilters` persists them through the window-record autosave
  alone, and nothing seeds a new window with another window's filters. The record's key is CONDITIONAL (written only while
  a filter is set), so — like the panel's other per-window keys — a build from before the filters that rewrites the record
  drops it, and the older-writer repair cannot bring it back (PERSISTENCE.md §17, "What is still not covered").

- **The collapsed card's showing is not state** (§2m): only the collapsed flag is saved, as before. Whether the
  floating card shows follows the pointer, and a window that opens collapsed starts with it hidden. Its leather is the
  GLOBAL cog setting `sidePanelCardLeather` (§2q), not a per-window value. What IS kept per window is its reach count
  (§2t): the days of use without opening the panel, which decide whether the whole edge or only the card's neighborhood
  brings the card in — moved by `_SidePanelCardNoteDayOfUse` / `_SidePanelCardNotePanelOpen`, saved by the record autosave
  alone (never `_SidePanelPersistDefaults`).
- Every drag release / collapse toggle / **Sum** click: update the live members → the window-record
  autosave captures them (`_CaptureWindowRecord`) → a GRANULAR freshest-disk RMW exports ONLY the
  adjusted field as the new global default (`_SidePanelPersistDefaults` — a width drag never
  exports this window's collapse state, and a **Sum** click exports only `sidePanelSummaryHidden`).
- A new window (or a pre-feature record's unset field) seeds from the globals at
  `_InitAgentSidePanel`; a window that made its own choice keeps it.
- Bands everywhere (drag clamps == load-time checks): width (0.10, 0.50], split (0.15, 0.85).
  A record's out-of-band value degrades to UNSET (the global default); a settings out-of-band
  value degrades to the shipped default — a corrupt file can never collapse the terminal.
- Every AppSettings field in the table is written OUTSIDE the cog's form (the cog's own box for ‹ › applies at once, not with
  Save), so BOTH cog-Save preserve blocks (content + page sink) restore them from disk. For the `⌖` toggle the page sink's line is
  load-bearing beyond the cog: the board sort (the board header's cycle AND this panel's `⋯` ▸ Card
  order, `SetBoardSort`) saves through that sink carrying the Manager content's `AppSettings` copy, which never
  learns of THIS window's own `⌖` flip (the toggle lives on the page; the content only hears other
  windows' broadcasts) — without the preserve line, the next order change in this window would
  silently turn the toggle back.
- **The dock side defaults to LEFT** (it was RIGHT when the panel first landed). The struct
  default and `AppSettingsFromJson`'s absent-key fallback deliberately agree, so a fresh install
  and a settings.json from before the key both dock left. A PRESENT value always wins, `false`
  included — and because every settings write serializes the WHOLE struct, an install that ran
  the original RIGHT-default build and saved anything since stores `false`, which is
  indistinguishable from choosing RIGHT on purpose. It is honored, never migrated: one dock flip
  (`⋯` ▸ Dock on the left) moves it (and persists). The RIGHT default never shipped in a public release, so only
  locally-built installs can carry one.

## 5. Perf + safety rules upheld

- The list is VIRTUALIZED (§2f): only the cards near the viewport exist (20–40 in a ~600 DIP list,
  whatever the session count), and a scroll edits the list only about every half viewport. The card's
  and the band's rounded backgrounds are CHILDLESS Borders, so a card adds no composition node to the
  walk XAML runs on every frame of the window (UI_THREAD.md §14).
- Updates: batched-drain trigger + 500ms min gap + collapsed-defers; the list is edited in place
  with the fewest removes / inserts / moves, and a card gets only its changed values written (§2c) —
  never `Children().Clear()` + rebuild (the reset after a failed edit is the one exception); the
  timing refresh is the same in-place update; no eager flyouts on cards (menus built at
  right-click); `SnapshotLiveForCards` only (never `Snapshot`, never a per-card `Get`); ONE
  `LoadDirColorIndex()` snapshot per update for every card's color; the tags from a per-card cache,
  re-read only when `SessionTagsEpoch` moved or for a card new to the list, with `tag-colors.json`
  read once per epoch and only when a rendered card is tagged (§2b); hover and selection restyle from
  the card's own model, with no registry read per pointer event.
- The card of the tab on screen (§2a, §2x): one coalesced Low-priority tick per tab selection (a second one after a hop), never a
  per-update re-scroll, and never a focus move — the terminal keeps typing focus. The glide is the ScrollViewer's own, the light
  a composition animation that ends by itself; one 120 ms clock runs only while one of them is under way. The stuck card is one
  card per window, its place a few comparisons per scroll step.
- Layout mutations from layout-driven triggers (ContentArea/root SizeChanged) go through
  coalesced dispatcher ticks with change-gated writes (the E_LAYOUTCYCLE lesson); pointer-drag
  applies synchronously (input, not layout).
- Card hover handlers reach the card only via `sender` — capturing the element in its own
  handler is a self-cycle that leaks every card ever dropped from the list (the board's
  weak-capture lesson). A sender that is not the card registered for its session (a card already
  dropped, or replaced by a reset) is ignored.
- The periodic tick is a terminate-netted `fire_and_forget` over an awaitable Impl
  (`resume_foreground` first), the `_ScanCacheWarmTabs` idiom.
- The status icon (§2g): its motions are composition animations (no per-frame UI-thread work), run only
  while the icon is loaded and the panel is not collapsed, and stop before a card leaves the list
  (`Shutdown`); its handlers hold the icon weakly (no element -> handler -> icon -> element cycle); its
  per-tick refresh reads the census once (sorted, binary-searched per row) and one lean record per
  REALIZED card, and writes only the cards whose ring or crown changed — never a snapshot or a re-sort.
- Tooltips via `AgentSetTip`/`AgentSetTitledTip` only (the per-element ToolTip leak rule) — with ONE
  exception: the rich card of the **Sum** OFF mode (§2d), a `ToolTip` attached to the card for its
  life through `AgentSessionToolTipHost`, the tab tooltip's own crash-hardened lifecycle. It is shut
  down (detached) before its card leaves the list or the list resets, its floating tips are silenced
  meanwhile (`AgentSuppressTip`), its arm-build reads no transcript, and every handler it wires holds
  the page and the host weakly.
- The collapsed strip (§2m): it floats over the content, so showing and hiding it never resizes a terminal; an
  expanded panel pays one flag read per pointer event over the content, a collapsed one a position read and a pure
  rule, with XAML written only when the strip's state changes; its fade is an implicit opacity transition (no
  Storyboard); its 200 ms watch runs only while the strip shows or waits for the pointer to leave, holds the page
  weakly and is stopped by `~TerminalPage`; the strip is hidden by opacity, never `Visibility`, so its chevron stays in
  the UI Automation tree. The leather card that replaced it (§2q) keeps all of that; its look costs one button
  and seven childless elements or Shapes, a grain bitmap of the card's own pixels (12 × 40 at 100%), and a skin pass
  that writes nothing unless the leather, the dock or the display scale changed (`_sidePanelStripSkinKey`). Its reach
  (§2t) adds one tick compare per pointer event over a collapsed panel's window, one `GetLocalTime` a minute while the
  pointer moves there, and one record save and log line per window per day of use; the zone itself is arithmetic.
- Pin to Top (§2j): one integer comparison per sort step, one lean read per menu open, one lean snapshot per pin click;
  the pushpin exists only on a pinned card (built at its first pinned apply, dropped at unpin), is not hit-testable and
  adds no handler, and the band's rounded shape stays childless.
- The AI search (§2h): its view is built on the first AI-on; while it shows, the card list rests like a collapsed one
  (updates owed, reveal owed, icons still); its result cards are the model's handful, rebuilt per list and refreshed at
  most once per periodic tick; its disk reads run on a pool thread that holds the page weakly; its claude.exe starts only
  at a click into the box or a request, and parks after `sessionsAiParkMinutes`.
- The rename card (§2o) is ONE popup per window, built at the first Rename and never rebuilt; it costs a card nothing
  (no element, handler or flyout per card — the menu's host holds its card weakly); its keys act on the KEY-UP; its
  outside-press hook is one handler on Root(), inert while it is closed; the rename runs on its own dispatcher tick,
  never inside the key, press or tab-switch handler that closed the card.
- The `+` launcher card (§2e) is built on the first click and never rebuilt; its placement runs on a
  coalesced dispatcher tick (never inside `SizeChanged`), writes the popup offsets only on a real
  move, and its keys act on the KEY-UP, so no CR / ESC of a key that closes the card can reach a
  terminal. Every handler it wires holds the page weakly; the launch bar's own handlers hold the bar
  weakly; `~TerminalPage` runs the bar's noexcept `Shutdown` (its hover timer and hover menu are
  UI-affine).

## 6. Files

- **The card of the tab on screen (§2a, §2x):** `AgentMaster/SidePanelTabCard.h` (new, pure: is a row in view, where a tab change
  takes the list, where the stuck card is, when a glide is over), `AgentAmbientAnimation.{h,cpp}` (`AgentOpacityRun`: an opacity
  animation that runs once), `AgentMaster/SessionModels.h` + `Persistence.cpp` (`sidePanelTabCardInView`), `TerminalPage.h` (the
  state's pointer, the card view's `tabCard` and `bandEndInset`, the declarations with their contracts),
  `TerminalPage.AgentSidePanel.cpp` (`AgentSidePanelTabCard`, `_SidePanelRevealTabCard`, `_SidePanelRevealTabCardNow`,
  `_SidePanelTabCard*`, `SidePanelMakeCardGlow`; the hooks in the list update, the realize tick, the cards' ViewChanged, the card
  handlers, the collapse, the AI view and the indicators' tick), `TerminalPage.AgentEngine.cpp` (the selection funnel, the
  preserve, the destructor), `AgentManagerContent.Settings.cpp` (the preserve), `TerminalAppLib.vcxproj` (the header),
  `tests/tests_sidepanel.cpp` (`TestSidePanelTabCard`), `tests/tests_persistence.cpp`, `tests/m5_tests.{h,cpp}`,
  `tests/run-m5-tests.bat`, `e2e/amdriver/ui/sidepanel.py` (`tab_card`), `e2e/suites/test_side_panel.py` (SP-03, SP-10).
- **By Queue (§2l):** `AgentMaster/SidePanelQueue.h` (new, pure: the numbers, the statuses, their words and signs, a session's queue
  facts, the card's mark and its tooltip), `AgentMaster/QueueGlance.h` (new, pure: a queue at a glance, on hold or on its way and why),
  `AgentMaster/SessionModels.h` (`QueueGlance`, `SessionInfo::queueGlance`, the record's four masks), `AgentMaster/SessionRegistry.{h,cpp}`
  (`Record::Glance`, the copies that carry it), `AgentMaster/SidePanelFilters.h` (the four facets, the section, the edits, the matcher,
  the chips, the JSON, the menu pick), `AgentMaster/SidePanelStats.h` (the ⏳ circle), `AgentMaster/SidePanelHistory.h` (a closed row's
  queue), `TerminalPage.h` (the card model and view, the funnel's row kinds and counts, the declarations),
  `TerminalPage.AgentSidePanel.cpp` (the rows, the counts, the chips, the circle, the menus' line, the mark and its tooltip),
  `TerminalPage.AgentEngine.cpp` (Pause all's update), `TerminalAppLib.vcxproj` (the headers), `tests/tests_sidepanel.cpp`
  (`TestSidePanelQueue`), `tests/tests_persistence.cpp`, `tests/m5_tests.{h,cpp}`.
- **The header in pictures (§2w):** `AgentMaster/SidePanelHeader.h` (new, pure: the buttons, the items the strip hides and their
  stored words, every button's column in both docks, the widths, the strip's keys, the Search button's dot and words),
  `AgentSidePanelIcons.h` (new: the pictures as XAML shapes, their colors, the strokes that turn black on a lit button, the ✕ that
  fills up), `AgentMaster/SidePanelHistory.h` (`SidePanelClosedView`: the step, the seed, the words; `SidePanelOnlyClosedHint`),
  `AgentMaster/SidePanelStats.h` (the count's tooltip without a scope), `AgentMaster/SessionModels.h` + `Persistence.cpp` (the four
  settings, the two window-record fields), `TerminalPage.h` (the members and declarations), `TerminalPage.AgentSidePanel.cpp` (the
  buttons in `_InitAgentSidePanel` through `SidePanelDressHeaderButton`, `_SidePanelApplyHeaderOrder`, `_SidePanelMinWidthPx`,
  `_SidePanelToggleSearchBar` / `_SidePanelApplySearchBar` / `_SidePanelUpdateSearchButton`, `_SidePanelStepClosedView` /
  `_SidePanelClosedView`, `_SidePanelToggleHeaderItem` / `_SidePanelMakeButtonsStrip` / `_SidePanelPaintButtonsStrip`,
  `_SidePanelShowTrailButton`, the menu's new group), `TerminalPage.AgentTabTrail.cpp` + `AgentMaster/TabTrail.h` +
  `TabManagement.cpp` (‹ › and what a click on them goes to: TAB_TRAIL.md), `TerminalPage.AgentSessionsAi.cpp` (the AI toggle's signals rest under a hidden box),
  `TerminalPage.AgentWindowRecord.cpp` (capture), `TerminalPage.AgentEngine.cpp` (the cog's handler, the preserve, the broadcast's
  repaint), `AgentManagerContent.{h,cpp,Settings.cpp}` (the cog's box and the preserve), `TerminalAppLib.vcxproj` (the headers),
  `tests/tests_sidepanel.cpp`, `tests/tests_tabtrail.cpp`, `tests/tests_persistence.cpp`, `tests/m5_tests.{h,cpp}`,
  `e2e/amdriver/ui/sidepanel.py`, `e2e/suites/test_side_panel.py` (SP-10, SP-23, SP-24, SP-25).
- **Sess (§2r):** `AgentMaster/SidePanelHistory.h` (new, pure: the scopes and their tokens, the text rule over a closed row's
  names and touched paths, the closed facts, the order, the ranges, the divider's geometry, the words), `AgentMaster/SidePanelFilters.h`
  (`SidePanelFilterFacts::closed`, the State facet's verdict), `AgentMaster/SessionRegistry.{h,cpp}` (`SnapshotArchivedForCards`),
  `AgentMaster/SessionModels.h` + `Persistence.cpp` (the two settings and the two window-record fields, the scopes as tokens),
  `TerminalPage.h` (the card model's `closed` / `header`, the card view's divider band, `AgentSidePanelClosedFacts`, the
  members and declarations), `TerminalPage.AgentSidePanel.cpp` (the button, the six-column line, the history's state, query,
  worker, ranges, footer, content search, closed gestures, the shared closed-session menu, the hover panel, the merge into the
  list update and the divider's geometry in the realize pass), `TerminalPage.AgentWindowRecord.cpp` (capture),
  `TerminalPage.AgentEngine.cpp` (the destructor's `_SidePanelHistoryShutdown`, the cog preserve),
  `AgentManagerContent.Settings.cpp` (the cog preserve), `tests/tests_sidepanel.cpp` (`TestSidePanelHistory`),
  `tests/tests_state.cpp` (`SnapshotArchivedForCards`), `tests/tests_persistence.cpp` (the fields), `e2e/amdriver/ui/sidepanel.py`
  (`HEADER_ORDER`, `SESS_ID`).
- `TerminalPage.AgentSidePanel.cpp` (new TU; includes `AgentManagerContent.Internal.h` for the
  board's shared helpers), `TerminalPage.xaml` (the ContentArea wrapper), `TerminalPage.h`
  (members + decls, and the card's `AgentSidePanelCardModel` / `AgentSidePanelCardView` structs —
  §2c), seams in `TerminalPage.cpp` (`_OnFirstLayout`),
  `TerminalPage.AgentEngine.cpp` (drain / liveness / funnels / sink / broadcast),
  `TerminalPage.AgentObserver.cpp` (toggle loops + the Tags panel's `_SidePanelNoteTagsChanged`
  calls), `TerminalPage.AgentWindowRecord.cpp` (capture), `AgentManagerContent.h` (the two public
  wrappers — `BuildSessionMenuFor` takes the card as its Tags-panel anchor),
  `AgentManagerContent.Settings.cpp` (cog preserve), `AgentTabOverlay.{h,Summary.cpp}`
  (fill-host mode), `AgentMaster/SessionModels.h` + `Persistence.cpp` (fields + JSON),
  `tests/tests_persistence.cpp` (round-trip / defaults / bands). The in-place card list (§2c):
  `AgentMaster/KeyedListDiff.h` (the planner, pure), `AgentMaster/SessionRegistry.{h,cpp}`
  (`SnapshotLiveForCards`), `AgentMaster/SessionStore.{h,cpp}` (`SessionTagsEpoch`),
  `AgentMaster/Persistence.{h,cpp}` (`DirColorIndex` / `LoadDirColorIndex` + the 3-argument
  `ResolveSessionColorHex`), `tests/tests_sidepanel.cpp` (`TestKeyedListDiff`). The **Sum** mode
  and its rich card (§2d): `AgentSessionToolTip.{h,cpp}` (the tooltip lifecycle host, extracted from
  `Tab`), `Tab.{h,cpp}` (now forwarders over one host), `TerminalPage.AgentObserver.cpp`
  (`_PushSessionToolTipCard`, `_ScrollSessionToolTipBody`, the per-session summary waiters, the
  surface-keyed signature + scroll state, `TtBuildTooltipCard`'s width parameter),
  `AgentTipHelpers.h` (`AgentSuppressTip`), `TerminalAppLib.vcxproj` (the new TU),
  `AgentMaster/SessionModels.h` + `Persistence.cpp` (`sidePanelSummaryHidden`, both halves) +
  `tests/tests_persistence.cpp` (round-trip, legacy absent, committed false, non-bool, unset
  omitted, settings default). The timing line (§2): `AgentMaster/SessionTimingText.h` (the pure
  formatter), `AgentManagerContent.Internal.h` (`FormatSessionTiming` — the wall-clock wrapper every
  card and row calls — and the `kTimingTooltip` text), `tests/tests_sidepanel.cpp`
  (`TestSessionTimingText`). The `+` launcher (§2e): `AgentLaunchBar.{h,cpp}` (the shared launch
  bar — the Agent Manager's launch row, moved out of `AgentManagerContent.Launch.cpp` and
  `_BuildLayout`), `AgentManagerContent.Launch.cpp` (now the Manager's HOST half: `_MakeLaunchBarHost`,
  the forwarders, `LaunchBoxText` / `SetLaunchBoxText`), `AgentManagerContent.{h,cpp}` (the bar
  member, the shared `LaunchRecentDirs`), `AgentMaster/PointerCardPlacement.h` (the placement, pure),
  `TerminalPage.AgentSidePanel.cpp` (the button, the card, its keys, hooks, fit and placement),
  `TerminalPage.AgentEngine.cpp` (the tab-switch close, the destructor's `Shutdown`),
  `TerminalPage.h` (members + decls), `TerminalAppLib.vcxproj` (the new TU + headers),
  `tests/tests_sidepanel.cpp` (`TestPointerCardPlacement`). The virtualized list and the childless
  rounded shapes (§2f): `AgentMaster/VirtualListWindow.h` (the realized-rows policy, pure),
  `TerminalPage.AgentSidePanel.cpp` (`_SidePanelSyncRealizedCards`, the scroll / measure / reveal passes,
  the spacers, the card's two layers), `TerminalPage.h` (the rows, the spacers, the realized range, the
  stride, the card view's `cardBack` / `bandArea`), `tests/tests_sidepanel.cpp` (`TestVirtualListWindow`).
  The status icon (§2g): `AgentStatusGlyph.{h,cpp}` (the icon, new TU), `AgentMaster/StatusIconMotion.h`
  (the motion rule, pure), `AgentAmbientAnimation.{h,cpp}` (`AgentMakeCacheWarmGlow` + the shared glow
  constants, also used by `TabHeaderControl.cpp`), `TabHeaderControl.xaml` (a comment naming the code twin),
  `AgentMaster/Engine.{h,cpp}` (`UnreadSessionUnion` / `CurrentUnreadSessionIds`),
  `TerminalPage.AgentSidePanel.cpp` (the model's indicators, `_SidePanelRefreshIndicators`,
  `_SidePanelNoteUnreadChanged`, the collapse gate, the shutdowns), `TerminalPage.AgentEngine.cpp` (the
  census-sink hop), `TerminalPage.h` (the model / view fields, the two declarations), `TerminalAppLib.vcxproj`
  (the new TU + headers), `tests/tests_sidepanel.cpp` (`TestStatusIconMotion`), `tests/tests_taskbar.cpp`
  (`TestUnreadCensus`'s set checks).
  The AI search (§2h): `TerminalPage.AgentSidePanel.cpp` (the toggle in the filter box, the box's keys and focus hooks,
  the cards host, `_SidePanelBuildCardSkeleton` + `_SidePanelWireCardHandlers` split out of `_SidePanelCreateCardView`,
  the AI section — the mode switch, the view, the listener, the lifecycle, the result cards and their menus — and the
  gates in the card list's update, reveal and periodic tick), `TerminalPage.AgentSessionsAi.cpp`
  (`_SessionsAiPagesShowingCount`, `_SessionsAiParkDelayMs`: the Sessions page's park reads the setting too),
  `TerminalPage.h` (`AgentSidePanelAiResultView`, the members, the declarations), `TerminalPage.AgentWindowRecord.cpp`
  (capture), `TerminalPage.AgentEngine.cpp` (`~TerminalPage`'s `_SidePanelAiDetach`, the cog-Save preserve),
  `AgentManagerContent.Settings.cpp` + `AgentManagerContent.h` (the AI SEARCH park field, the preserve),
  `AgentMaster/SessionModels.h` + `Persistence.cpp` (`sidePanelAiMode` both halves, `sessionsAiParkMinutes`,
  `ClampSessionsAiParkMinutes`), `AgentMaster/SessionSearchAgent.{h,cpp}` (`LoadSessionIndexEntryById`),
  the loading icon and the end-of-request list (2026-11-05): `AgentMaster/SidePanelAiList.h` (the list rule, pure),
  `TerminalPage.AgentSidePanel.cpp` (`_sidePanelAiSpinner` beside the dot, `_SidePanelAiShowWorking`, the rule in
  `_OnSidePanelAiEvent`, the dim and the candidate count in `_SidePanelAiUpdateStrip`, the collapse's strip repaint),
  `TerminalPage.h` (`_sidePanelAiSpinner` + `_sidePanelAiCandidateCount` in place of the preview's two members),
  `tests/tests_sidepanel.cpp` (`TestSidePanelAiList`),
  `tests/tests_persistence.cpp`;
  the strip's motion and the whole why (2026-11-05): `AgentAmbientAnimation.{h,cpp}` (`AgentSweepBar`,
  `AgentWorkingIndicator`), `TerminalPage.AgentSidePanel.cpp` (the sweep host in `_SidePanelAiEnsureView`, the switch at
  the end of `_SidePanelAiUpdateStrip`, in `_SidePanelSetAiMode` and in `_SidePanelToggleCollapsed`; the why's wrap in
  `_SidePanelAiApplyResultModel`), `TerminalPage.h` (`_sidePanelAiWorking`);
  ⊘'s refill and the copy button (2026-11-10): `AgentMaster/SidePanelAiCopy.h` (the refill, the record's fold, the Markdown,
  pure; new), `TerminalPage.AgentSidePanel.cpp` (the ⊘ handler and the copy button in `_SidePanelAiEnsureView`, the enabled
  state in `_SidePanelAiUpdateStrip`, `_SidePanelAiCopyConversation`, `_SidePanelAiWriteRefill`, `SidePanelAiCopyRowsFor`,
  `kSidePanelAiCopyGlyph`), `TerminalPage.h` (`_sidePanelAiCopyBtn`, the declarations), `TerminalAppLib.vcxproj` (the
  header), `tests/tests_sidepanel.cpp` (`TestSidePanelAiCopy`), `tests/m5_tests.{h,cpp}`;
  the toggle's signals (2026-11-19): `AgentMaster/AiToggleSignal.h` (what a request's end leaves waiting, one toggle's
  signal, its ItemStatus words; pure, new), `AgentMaster/SessionSearchAgent.{h,cpp}` (`SessionSearchSnapshot::unseen`, the
  listeners' showing flags, `SetListenerShowing`, the turn end's decision, `Ask`'s clear, `SharedSessionSearchAgentIfCreated`),
  `AgentAmbientAnimation.{h,cpp}` (`AgentOrbitLight`, `AgentAiToggleSignal`, `AgentMakeAiToggleOverlays`),
  `TerminalPage.AgentSessionsAi.cpp` (the window's signal listener: `_AiToggleSignalsAttach` / `Detach`,
  `_OnAiToggleSignalsEvent`, `_AiToggleSignalsRepaint`; the page's overlays in `_BuildSessionsAiHeader`; its showing report in
  `_SessionsAiSetInUse`; `_SessionsAiNotePageShown`), `TerminalPage.AgentSidePanel.cpp` (the overlays beside `_sidePanelAiBtn`,
  `_SidePanelAiReportShowing`, the calls in `_SidePanelSetAiMode`, `_SidePanelToggleCollapsed` and `_SidePanelAiAttach`, the
  belt in `_SidePanelPeriodicTickImpl`), `TerminalPage.AgentEngine.cpp` (the detach in `~TerminalPage`), `TerminalPage.h`,
  `TerminalAppLib.vcxproj` (the header), `tests/tests_sidepanel.cpp` (`TestAiToggleSignal`), `tests/m5_tests.{h,cpp}`.
  The `⋯` menu (§2i): `TerminalPage.AgentSidePanel.cpp` (the button and its lazily filled menu, `_SidePanelFillMoreMenu`,
  `_SidePanelRunMenuCommand`, `_SidePanelSetScope` in place of the scope toggle, `_SidePanelSetSort`, the menu's symbols
  and `kSidePanelOrderChoices`), `TerminalPage.h` (`_sidePanelMoreBtn` in place of the four button members, the
  declarations), `AgentManagerContent.{h,Tree.cpp}` (`SetBoardSort`, the order by name), `e2e/amdriver/ui/sidepanel.py`
  (the menu by AutomationId, both header shapes), `e2e/suites/test_side_panel.py` (SP-10). The mirrored line and the dock
  item's place (2026-11-04): `TerminalPage.AgentSidePanel.cpp` (`_SidePanelApplyHeaderOrder`, called by
  `_SidePanelApplyDock`; the dock item moved in `_SidePanelFillMoreMenu`), `TerminalPage.h` (`_sidePanelHeader`, the
  declaration), `e2e/amdriver/ui/sidepanel.py` (`header_buttons`, `HEADER_ORDER`, `MORE_ITEM_ORDER`),
  `e2e/suites/test_side_panel.py` (the line in both docks, the menu's outer edge).
  Pin to Top (§2j): `AgentMaster/SidePanelPins.h` (the order, the stamp and the re-home carry, pure; new),
  `AgentMaster/SessionModels.h` (`SessionInfo::sidePanelPinnedAtUnixMs`) + `Persistence.cpp` (the sessions.json key),
  `AgentManagerContent.{h,Tree.cpp}` (`SessionMenuHostItems`, the `afterJumpToTab` hook of `BuildSessionMenuFor` /
  `_MakeLazySessionMenu` / `_PopulateSessionMenu`), `TerminalPage.AgentSidePanel.cpp` (`_SidePanelAppendPinItems`,
  `_SidePanelSetPinned`, the pinned-first sort, `_SidePanelApplyCardPin` + `_SidePanelEnsureBandGrid` +
  `_SidePanelReleaseBandGridIfBare` beside `_SidePanelApplyCardTags`, the forced reveal, the AI result cards' pushpin and
  items, the `kSidePanelPin*` constants), `TerminalPage.h` (the model's `pinned`, the view's `pinIcon`,
  `_sidePanelRevealForced`, the declarations), `TerminalPage.AgentObserver.cpp` (the re-home carry in
  `_BindClaudeSessionToTab`), `AgentAutomation.h` (`kAgentStatusPinnedToTop`), `TerminalAppLib.vcxproj` (the header),
  `tests/tests_sidepanel.cpp` (`TestSidePanelPins`), `tests/m5_tests.{h,cpp}`. The filter box's 3 s tip (§1, the same
  day): `TerminalPage.AgentSidePanel.cpp` (the box's build and `_SidePanelSetAiMode`; `kSidePanelButtonTipDelay`'s
  comment).
  Open New Session Here / Fork session next to the card's tab (§2k): `AgentManagerContent.{h,Tree.cpp}` (`SessionMenuHost`
  with `openNewSessionHere` / `forkSession`, used by the Open New … Here and Fork session items of `_PopulateSessionMenu`),
  `TerminalPage.AgentSidePanel.cpp` (`_SidePanelLaunchNextToTab`, `_SidePanelLaunchNextToTabHere`; both card menus' hosts),
  `TerminalPage.AgentLaunchDialogs.cpp` (where a launch goes), `TerminalPage.AgentMessaging.cpp` (`_RemoteSessionAction`'s two
  words), `TerminalPage.h` (the declarations, `kSidePanelNewSessionNextAction` / `kSidePanelForkNextAction`),
  `TerminalPage.AgentEngine.cpp` (the spawn handler's comment), `e2e/suites/test_side_panel.py` (SP-12).
  The filters (§2l): `AgentMaster/SidePanelFilters.h` (the facets, the six states and four windows, the edits, the matcher,
  the chips and their ✕, the record's JSON — pure; new), `AgentMaster/SessionModels.h` (`SidePanelFolderFilter`,
  `SidePanelFilters`, `WindowRecord::sidePanelFilters`), `Persistence.cpp` (the record's conditional key, both halves),
  `AgentLaunchBar.{h,cpp}` (folder-pick mode: `AgentLaunchBarHost::pickFolder` / `pickLabel` / `pickTip` /
  `folderChoices` / `folderChoicesLabel`, `AgentLaunchFolderChoice`, `_PickMode`, `_ValidatePickBox`, `_OnPickFolder`,
  `_AppendFolderChoices`, `_MakeFolderChoiceRow`, and the launch-only paths standing aside), `TerminalPage.AgentSidePanel.cpp`
  (the funnel, the five-column header line, `AgentSidePanelWrapPanel`, the filters section — the panel, its rows and
  census, the folder card, the chips row, `_SidePanelSetFilters` — the filtering in `_SidePanelRebuildCards`, the closes at
  the collapse / dock flip / settings dock move / AI-on, the Unread and Favorite belts), `TerminalPage.h` (the row view and
  census structs, the members, the declarations, two forward declarations), `TerminalPage.AgentEngine.cpp` (the tab-switch
  close, the folder bar's `Shutdown`), `TerminalPage.AgentWindowRecord.cpp` (capture), `TerminalAppLib.vcxproj` (the
  header), `tests/tests_sidepanel.cpp` (`TestSidePanelFilters`), `tests/m5_tests.{h,cpp}`,
  `e2e/amdriver/ui/sidepanel.py` (`FUNNEL_ID`, `HEADER_ORDER`, `count_line` from the box's ItemStatus, `funnel`,
  `filter_chips`), `e2e/suites/test_side_panel.py` (the header line with the funnel; SP-K3's outside click).
  Pause filter, Resume filter and a chip's click (§2l): `AgentMaster/SessionModels.h` (`SidePanelFilters::paused` /
  `offFacets`, `SidePanelFolderFilter::off`), `AgentMaster/SidePanelFilters.h` (picked vs applied:
  `SidePanelFacetInEffect`, `SidePanelFiltersNarrow`, `SidePanelTextInEffect`, `SidePanelAnyChipOn`,
  `SidePanelFiltersInEffect`, `SidePanelFiltersForCounts`, `SidePanelFiltersStatusText`; the edits `SidePanelPauseAll`,
  `SidePanelResumeAll`, `SidePanelToggleChip`, `SidePanelFiltersAfterPick`, `SidePanelSettlePause`,
  `SidePanelFiltersAfterTextChange`; `SidePanelFilterChip::off`; the matcher compiling only what applies; the switches in
  the record's JSON), `TerminalPage.AgentSidePanel.cpp` (the row's chip buttons, the link and its guard,
  `_SidePanelToggleFilterPause`, `_SidePanelToggleFilterChip`, `_SidePanelFilterRowClickAllowed`,
  `_SidePanelNoteFilterTextChanged`; `_SidePanelSetFilters`' resume rule; what applies in `_SidePanelRebuildCards`, the
  funnel and the two belts; the counts' view in the census, the folder card and the submenu), `TerminalPage.h` (the
  members, the declarations, a forward declaration), `tests/tests_sidepanel.cpp` (`TestSidePanelFilters`),
  `e2e/amdriver/ui/sidepanel.py` (`filter_chips` without the new ids, `pause_link`, `filter_paused`, `chip_toggle`,
  `paused_chips`), `e2e/README.md` (the driver's table).
  The card's Filter menu (§2l): `AgentManagerContent.{h,Tree.cpp}` (`SessionMenuHost::afterTags`, called right under the
  Tags item of `_PopulateSessionMenu`), `AgentMaster/SessionModels.h` (`SidePanelFilters::branches` / `forkFamiliesOf`,
  several values each since 2026-11-28), `AgentMaster/SidePanelFilters.h` (the facets `Branch` and `ForkFamily` — their
  bits, chips, switches and JSON —, `SidePanelOneLineOrEmpty`, `SidePanelFoldId`, `SidePanelForkLink` /
  `SidePanelForkFamilies` / `SidePanelForkFamily`, `SidePanelFolderLevels`, `SidePanelFolderHint`, `SidePanelCardPick` /
  `SidePanelCardPickFacet` / `SidePanelFiltersForCardPick` / `SidePanelCardPickPicked` / `SidePanelCardPickApplies` /
  `SidePanelApplyCardPick` (a pick adds, since 2026-11-28); the matcher's two new facts), `TerminalPage.AgentSidePanel.cpp`
  (`_SidePanelAppendFilterItems`, `_SidePanelApplyCardFilterPick`, `_SidePanelClearAllFilters`, `_SidePanelNoteForkLinks`,
  `_SidePanelForkFamilyIds`, `_SidePanelEnsureForkIndex`, the file-local `SidePanelWorkOutForkFamilies` /
  `SidePanelWorkOutForkFamily`; the card's `afterTags` hook; the fork family
  in `_SidePanelSyncFactCaches`, `_SidePanelFilterFactsOf`, the list update's own index stamps and the periodic tick's
  belt; the two chips' glyphs and ids), `TerminalPage.h` (the fork family's cache members and the list's stamps, the
  declarations, a forward declaration), `tests/tests_sidepanel.cpp`
  (`TestSidePanelFilters`), `e2e/amdriver/ui/sidepanel.py` (`CARD_FILTER_ID` and its lines' ids).
  The Folder line's own click and the tab menu's Filter (§2l): `AgentMaster/SidePanelFilters.h`
  (`SidePanelFolderLinePick`, `SidePanelFilterMenu` with `SidePanelFilterMenuName` / `SidePanelFilterMenuAutomationStem`,
  `SidePanelTabMenuReveal` / `SidePanelRevealForTabMenuPick`), `TerminalPage.AgentSidePanel.cpp` (`_SidePanelFillFilterLines`
  — the one builder of both menus' lines, the Folder line's pointer handlers —, `_SidePanelAppendFilterItems` around it,
  `_SidePanelFillTabFilterMenu`, `_SidePanelShowCardsForTabMenu`; `_SidePanelApplyCardFilterPick` and
  `_SidePanelClearAllFilters` take the menu), `TerminalPage.h` (the declarations, the opaque `SidePanelFilterMenu`),
  `Tab.{h,cpp}` (`_filterSubMenu` right under Tags, `AgentFilterSubMenu`), `TerminalPage.cpp` (the tab menu's Opening
  fills it), `tests/tests_sidepanel.cpp` (`TestSidePanelFilters`).
  Closed tabs (§2l): `AgentMaster/SidePanelFilters.h` (`kSidePanelClosedStateBit` and its words and keys,
  `SidePanelStateWords`, `SidePanelStateBitOf`, `SidePanelStatesKeepClosed`; the matcher's two state tests, the chips' words
  and tooltips, the JSON), `AgentMaster/SidePanelHistory.h` (`SidePanelHistoryQueryFilters`, `SidePanelHistoryAnswerMoved`,
  `SidePanelClosedOffHint`), `AgentMaster/SidePanelStats.h` (the closed circle as a state's), `AgentMaster/SessionModels.h`
  (the two masks' comments), `TerminalPage.AgentSidePanel.cpp` (the row, `SidePanelMakeClosedDot`,
  `SidePanelHistoryShownRows` in the list's merge, the ranges, the last line and the hover panel, `_SidePanelCountedHistory` /
  `_SidePanelClosedFilterFactsOf` in the census, the folder card and the submenu, the circle's button, the requery's rule in
  `_SidePanelSetFilters`), `TerminalPage.h` (`AgentSidePanelFilterCensus::closed`, the two declarations, a forward
  declaration), `tests/tests_sidepanel.cpp` (`TestSidePanelFilters`, `TestSidePanelHistory`, `TestSidePanelStats`),
  `e2e/amdriver/ui/sidepanel.py` (the ids' and helpers' descriptions).
  The self-hiding collapsed strip (§2m): `AgentMaster/SidePanelStripReveal.h` (near, and the strip's next state for one
  pointer event — pure; new), `TerminalPage.AgentSidePanel.cpp` (`_sidePanelStripHost` built in `_InitAgentSidePanel` with
  its band and fade, the two `ContentArea` pointer handlers (attached while collapsed, the move one until the message
  loop feeds the window: `_SidePanelUpdatePointerWatch`, `ContentPointerMoved`, UI_THREAD.md §20f), the collapsed column at 0 and the host's side in
  `_SidePanelApplyLayout`, the linger in `_SidePanelToggleCollapsed`, `_SidePanelStripOnPointer`, `_SidePanelStripApply`,
  `_SidePanelStripWatchTick`, `_SidePanelStripCursorNear`, `_SidePanelStripShowAfterCollapse`, `_SidePanelStripLingering`,
  the collapse item's tip, `kSidePanelStripFade` / `kSidePanelStripWatchInterval` / `kSidePanelStripHiddenStatus`),
  `TerminalPage.h` (the host, the two state flags, the last device, the linger deadline, the watch, the declarations),
  `TerminalPage.AgentEngine.cpp` (`~TerminalPage` stops the watch), `TerminalAppLib.vcxproj` (the header),
  `tests/tests_sidepanel.cpp` (`TestSidePanelStripReveal`), `tests/m5_tests.{h,cpp}`, `e2e/amdriver/ui/sidepanel.py`
  (`strip_hidden`, `wait_strip`), `e2e/suites/test_side_panel.py` (SP-16).
  The leather card (§2q): `AgentMaster/SidePanelLeatherCard.h` (the size and place, the two leathers and their
  settings word, the tones, the thread's path, the grain — pure; new), `AgentLeatherCard.h` (the XAML builder: the
  body brushes, the corners, the face, the mirror, the cog's preview; new), `TerminalPage.AgentSidePanel.cpp` (the card
  in `_InitAgentSidePanel`, `_SidePanelStripSkin`, the skin from `_SidePanelApplyLayout` and before a show, the card's
  width in the two near tests, the collapse item's tip), `TerminalPage.h` (`_sidePanelStripFace`,
  `_sidePanelStripSkinKey`, `_SidePanelStripSkin`), `SessionModels.h` (`AppSettings::sidePanelCardLeather`),
  `Persistence.cpp` (its word), `AgentManagerContent.{h,Settings.cpp}` (the SIDE PANEL row and its preview),
  `TerminalAppLib.vcxproj` (the two headers), `tests/tests_sidepanel.cpp` (`TestSidePanelLeatherCard`, the 25 DIP
  reach in `TestSidePanelStripReveal`), `tests/tests_persistence.cpp` (the word), `tests/m5_tests.{h,cpp}`.
  The card's reach (§2t): `AgentMaster/SidePanelCardReach.h` (the local day numbers and their text, the count's two events,
  the 5-day line, the zone around the card, the dispatcher both "near" reads use — pure; new), `TerminalPage.AgentSidePanel.cpp`
  (`kSidePanelCardDayCheckMs`, `SidePanelCardLocalToday`, the seed in `_InitAgentSidePanel`, `_SidePanelCardNotePanelOpen` in
  `_SidePanelToggleCollapsed`, `_SidePanelCardNoteDayOfUse` and the reach's "near" in `_SidePanelStripOnPointer`, the same
  "near" in `_SidePanelStripCursorNear`, the collapse item's tip), `TerminalPage.h` (`_sidePanelCardLastDay`,
  `_sidePanelCardDaysUnopened`, `_sidePanelCardDayCheckDueTick`, the two declarations), `TerminalPage.AgentWindowRecord.cpp`
  (the capture), `SessionModels.h` (`WindowRecord::sidePanelCardLastDay` / `sidePanelCardDaysUnopened`), `Persistence.cpp`
  (the record's two keys), `AgentManagerContent.Settings.cpp` (the Collapsed card tip), `TerminalAppLib.vcxproj` (the header),
  `tests/tests_sidepanel.cpp` (`TestSidePanelCardReach`), `tests/tests_persistence.cpp` (`TestWindowRecord`'s two keys),
  `tests/m5_tests.{h,cpp}`.
  The rename card (§2o): `AgentMaster/SessionTitleEdit.h` (the trim, the box's copy of a title, the line-break-blind
  comparison and the commit's verdict — pure; new), `AgentManagerContent.{h,Tree.cpp}` (`SessionMenuHost::rename` /
  `renameTip`, used by `_PopulateSessionMenu`'s Rename item, which also gained the id `am.sessionmenu.rename` and a
  contained, deferred click), `TerminalPage.AgentSidePanel.cpp` (both card menus' hosts, `_SidePanelOpenRenameCard`,
  `_SidePanelEnsureRenameCard`, `_SidePanelCloseRenameCard`, `_SidePanelRenameSession`, the collapse's close, the
  `kSidePanelRename*` constants), `TerminalPage.h` (the declarations and members), `TerminalPage.AgentEngine.cpp` (the
  tab-switch close), `TerminalAppLib.vcxproj` (the header), `tests/tests_sidepanel.cpp` (`TestSessionTitleEdit`),
  `tests/m5_tests.{h,cpp}`.
