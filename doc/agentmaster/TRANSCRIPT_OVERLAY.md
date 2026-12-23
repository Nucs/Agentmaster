# Agentmaster — the Transcript Overlay ("Show Transcript")

A session's conversation, rendered as Markdown, in a reading view laid over the window. Status:
**written 2026-10-03, NOT BUILT** (no compile, no deploy — see §9 for the verification checklist). Same day,
second pass: 85% wide, folded tool calls (§3b), the remembered level (§3a) — also not built; then 90% wide
(third ask, same day, not built). 2026-10-05: the ↵ line-wrap toggle (§3c, fourth ask) — not built; then
the Session chain links (§3d, fifth ask, same day) — not built; then a fork with no messages yet shows the
transcript it was forked from (§3e, a sixth report, same day) — not built. 2026-10-31: the (i) level guide and
the tabs' cheat-sheet tooltips (§3f, the seventh ask), Compact's reason lines (§3g, the eighth), plain dashes
(§3h, the ninth) and Markdown tables (§3i, the tenth) — not built. 2026-11-18: the box tabs Custom · User Only ·
Assistant Only after a separator, with their row of twelve boxes (§3j, the eleventh ask), and the ↑ / ↓ jump buttons
(§3k) — not built; then the Diff tab after a second separator (§3l, the twelfth ask, same day) — not built.
2026-11-19: the Diff tab's code wraps, no horizontal scroll bar (§3l, the thirteenth ask) — not built.
2026-11-26: F4 shows the focused tab's transcript and F4 again closes it; the tab menu's item reads "Show Transcript
(F4)" (§3m, the fourteenth ask) — not built. Same day: the ⛶ full-screen button, the whole monitor like F11 (§3n, the
fifteenth ask) — not built. 2026-12-05: the Diff tab names temporary files `temp/…` and its outline's **temp** button
shows or hides them (§3l *Temp files*, the first of the sixteenth ask's four) — not built; then the outline follows the
page — the dominant turn lit, its entry gliding to the top third, a sync button, a draggable splitter (§3l *Scroll
sync*, the second) — not built; then the card grows to 94% × 84% (§3, the third) — not built; then every code block and
every Diff card's code is highlighted — highlight.js's 192 languages in QuickJS-ng on a thread of its own, JetBrains Rider
Dark by default, seven other themes in the header's palette menu (§3o, the fourth) — not built; then its colors land in
place on the built code, with nothing rebuilt (§3o *On the UI thread*, the user's follow-up) — not built. 2026-12-07: the
chain button — checked by default; unchecked, every tab shows the current session alone, its turns keeping their numbers —
and the Diff outline's temp and sync buttons dimmed in place when they have nothing to act on (§3p, the seventeenth ask) —
not built (the engine half passes the m5 harness; ⚠ `SessionModels.h` changed: the first build must be PURGED).

## 1. The ask (verbatim)

> I would like you to introduce an overlay ontop of a terminal pane, that is going to show the default
> transcript (with tabs to switch to other levels).
> The overlay will occupy 80% height and 60% width of the window.
> In there rendered markdown of the selected transcript mode in a readable way with scrolling.
> The overlay is Transcript->Show which is the top option, then seperator then the rest.
> In menu items, add below Copy, "Show Transcript" which opens the overlay where ever you are.
> Moving a tab closes the overlay, clicking outside the overlay closes the overloay.

The follow-up, same day:

> 1. Make wider to 85%
> 2. The area below "Claude · * Bash — Read memory notes on past release CPU and GPU issues: cat "…"; echo =… · ok"
>    all bash area (not last turn text content) needs to be collapsible so its closer looking to Compact version.
> 3. If user picks Compact, persist the Compact globally as the picked and next transcript opened is going
>    to be opened at Compact tab in any window.

And the third:

> The card is now 85% of the window wide. do 90%.

And the fourth (2026-10-05):

> On top-right add a button for breakline, by default true, but if disabled then text overflowing right
> border is invisible/hidden
> Have it's state persist across all windows

And the fifth (2026-10-05), with a screenshot of a five-session chain — the "Session chain" list, then the
heading "Session 1 of 5 · 26c59294 · started Oct 01 21:25":

> the sessions N in this list should be hyperlinks to viewing the title (session row as in the image appears
> at the top when session 1 is clicked.

And a sixth, a report (2026-10-05), about the release tab "sidemenu tooltip (fork) this one!" (session
`1b114791`, a fork of `e897bda5` that had no message yet):

> If I fork a session and don't send a prompt and try to see a summary (requires session id) or open Show
> Transcript then nothing shows: "this one!" in the title so you can find the tab

And the seventh (2026-10-31), after a session compared the five levels in a table (what each shows, what every
level shows, what no level shows):

> add a (i) after the levels tabs so user can see what each tab and the comparison you did
> and tooltips showing info of each level tab that will show like a cheatsheet.

And the eleventh (2026-11-18):

> In Transcript panel after Minimal add a new named "User Only" and "Assistant Only" which are inherietly minimal by
> default but they get checkboxes at the top that enable different visibility that belong to other layers (not Minimal
> ones)
> Also add to bottom-right corner absolute position "<Down arrow>" Jumps to bottom.

The user's picks, from two rounds of mockups the same day:

- **The boxes:** "Same 12 on both tabs" — every feature Compact, Default, Full and Max add; each tab only drops the other
  side's MINIMAL part, and a box from the other side brings that piece in anyway. With it: *"Also add tab "Custom" which has
  Max tab's capabilities but in checkboxes … and custom checkboxes (and user and assistant only tabs also) persist globally.
  Add a separator to the left of User Only and between separator and User Only add the All"* — then, asked whether Custom
  and All are one tab: one tab, *"Name it Custom"*. It starts as Minimal (every box clear), like the two side tabs.
- **Remembered:** per tab, in every window (like ↵ Wrap and the level).
- **The ↓ button:** shown only while there is more below; *"Also a button at the top"* — ↑ stacked right above ↓, *"make
  them 40% smaller and more to right bottom"*.
- **Teammates' messages in User Only:** left out — only what the user typed; a turn only a teammate started is skipped.

And the twelfth (2026-11-18, the same session):

> What about Diff tab, that is a page that helps go over the diffs made per turn, showing the user and assistant messages
> (like minimal) and shows only the reason of bash calls (deduplicated to x5 in one row for example)
> This way we can see the conversation and code changes. the code changes should be shown formatted in a diff block with
> ability to expand code area like on github review
> Propose me designs in ask user questions html tool

The user's picks, from one round of mockups (four questions, each option a drawn page):

- **Layout:** "Outline + long page" — an outline column on the left lists the turns that changed files and their files,
  like GitHub's file tree; one long page on the right.
- **Grouping:** "Net diff per file" — each turn shows, per file, its NET change (like a commit), not every edit in order.
- **Bash rows:** "Row per reason, ×N" — one row per different reason the turn's Bash calls gave, a repeat counted.
- **Expand:** "The file as it is now" — the lines around a change are read from the file on disk now, marked as such
  (a later turn may have changed them); no rewinding of the file to the turn.

And the thirteenth (2026-11-19), about the first Diff tab's cards (their code never wrapped; a long line scrolled the
card sideways):

> In transcript tabs, File diff areas must word wrap without horizontal scrollbar

And the fourteenth (2026-11-26):

> Set F4 as default to opening the transcript of current claude tab we are focused on. (same as right click menu context
> on tab and Show Transcript)

And the fifteenth (2026-11-26, the same session):

> Add full screen button to transcript page (UI) which opens the page ontop of entire current screen its already at, like
> fullscreen does.

The user's picks, from one round of mockups (four questions, each option a drawn page):

- **Covers:** "Whole monitor, like F11" — the window enters Windows Terminal's own full screen on the monitor it is on
  and the transcript fills it edge to edge; leaving or closing restores the window exactly as it was.
- **Remembered:** "Remembered, like ↵ Wrap" — in settings.json for every window, so every later open opens full screen
  until the user goes back to the card. With it: *"And F4 also closes when page gets the F4 event"* (it does: §3m).
- **Esc:** "Esc steps back" — the first Esc returns to the card, the next one closes; F11 toggles full screen while the
  transcript is open; F4 closes from either.
- **The button:** "Right before ✕" — ↵ Wrap · Copy · Refresh · ⛶ · ✕, where a window keeps its maximize button.

And the sixteenth (2026-12-05), four changes to the Diff tab, to be done one by one, each designed with the user first:

> I have a bunch of requirement changes, go one by one completing each, asking me how you will do it using ask html questions tool
> The transcript Diff:
> 1. any files in scratchpad folder should be prefixed temp/, same about %TEMP%
> 2. syncronize between scrolling on right side and sidemenu left side, have a button on top right that is checked by default - but do it gently when passing a threshold where another turn is not dominant on the screen
> 3. increase the window default size by 10% of current rounded to all directions.
> 4. I want the code styled and highlighted, get one that supports many many languages.

The user's pick for the first, from one question (each option a drawn page):

- **Names:** "Scratchpad = temp/" — a scratchpad file is `temp/` + its path inside the scratchpad, any other file under
  %TEMP% `temp/` + its path inside %TEMP% (a session's `tasks\…` outputs keep the long `claude/<project>/<session>/`
  middle). With it: *"But also on sidemenu."* and *"Add a toggle for showing/hiding temp files, through temp button"*.

The user's picks for the second, from four questions (each option a live mockup: a fake Diff page to scroll or play):

- **Threshold:** "Most of the screen" — the lit turn is the one covering the most of the page on screen; another takes
  over only when it clearly dominates (15 % more of the screen than the lit one) or the lit one leaves the screen.
- **Follow:** "Glide to the top third" — every change glides the outline so the lit entry sits a third of the way down.
- **Button:** "Outline header, right" — `CHANGED FILES BY TURN [temp] [sync]`, on by default, remembered.
- **Direction:** "Page drives the outline" — scrolling the outline moves only the outline.
- With them: *"The vertical line splitting between left and right size should be resizable with drag and drop"*.

The user's pick for the third, from one question (each option the card drawn over a window, today's dashed): "94% x 84%
(+10% area)" — over "99% x 88%" (+10% of each side) and "100% x 90%" (+10 points): the card's area grows by 10%,
centered, with the backdrop still visible all around.

The user's picks for the fourth, from three questions (each option a drawn page: the engines' languages, speed, size and
cost; each theme's colours; each scope on the overlay):

- **Engine:** "highlight.js + QuickJS-ng (Recommended)" — ~190 languages, the language from the file's extension or the
  fence, a guess for an unnamed block — over Prism + QuickJS-ng (~300 languages, no guessing, version 1 frozen), VS Code's
  TextMate grammars (a TextMate engine to write, ~10 MB of grammars) and Lexilla (~130 native lexers, about 25 colored
  well). With it: *"run in a separate thread, dont get the ui thread stuck"*.
- **Theme:** "JetBrains Rider Dark" — over GitHub Dark (the recommendation) and VS Code Dark+. With it: *"as default, and
  allow picking others"*.
- **Scope:** "Diff cards + every code block" — over the Diff cards alone (the recommendation): every fenced code block in
  every tab too, its language from the fence, else guessed, else plain.

Then, after the first version was committed, the user asked:

> In your changes, Hows the load on UI thread, low?

The answer: the highlighting itself never ran there, but the colors were applied by REBUILDING the visible items, 2–4
times right after an open. Asked how to apply them (each option drawn as the first second's timeline), the user picked
**"Recolor in place (Recommended)"** — over "One rebuild per screen" and leaving it as it was (§3o *On the UI thread*).

And the seventeenth (2026-12-07):

> The transcript panel, it shows sessions and their parents. I want a chain icon on top right that checked by default. If
> unchecked then we only show the current session's transcript (although we do maintain original turn numbers and others)

The user's picks, from one round of mockups (four questions, each option a drawn page of the card or its header):

- **Chain off:** "This session's heading (Recommended)" — the page opens with "Session 3 of 3 · a4a4a4a4 · forked from
  session 2 … · this session", the heading the chain-on view already shows above this session's part, then its turns
  numbered as in the whole conversation — over "Turns only" (what the CLI's `show --last` prints), "A note line" and "Keep
  the chain list".
- **Placement:** "Left of ↵ Wrap (Recommended)" — palette · ⛓ · ↵ · Copy · Refresh · ⛶ · ✕, the two view toggles side by side
  — over "Right of ↵ Wrap" and "First, left of the palette".
- **No chain:** "Dimmed (Recommended)" — on a conversation that continues no earlier session the button stays in place,
  dimmed, a click doing nothing, its tip saying why — over "Hidden". With it: *"also other toggle icons please"*; asked
  which (each drawn today and dimmed), the user ticked **Diff: temp** (hidden today when the page has no temp file) and
  **Diff: sync** (lit today even when the outline lists no turn), not Expand all / Collapse all.
- **Remembered:** "Remembered, like ↵ Wrap (Recommended)" — over "Every open starts checked".

## 2. Where it opens

Every entry opens the overlay over **whatever is on screen** (a terminal tab, the Agent Manager page, the
Sessions page), at the tab the user **last picked** — a level or a box tab (§3j) — in any window (§3a — Default
until a first pick):

| Menu | Entry |
|---|---|
| WT tab right-click menu | **Show Transcript (F4)** directly below **Copy ▸** (`kShowTranscriptTabMenuLabel`, naming the key as "Rename tab (F2)" names F2); **Copy ▸ Transcript ▸ Show** (session tabs only — both follow the Copy submenu's visibility, `Tab::SetAgentCopyMenuVisible`) |
| The keyboard | **F4** (the `agentShowSessionTranscript` action, §3m): the FOCUSED tab's session, as its menu item would; the command palette's "Show session transcript" does the same |
| Agent Manager session menu (board card ⋯ / right-click, Explorer-tree row, side-panel card — one `_PopulateSessionMenu`) | **Show Transcript** directly below **Copy ▸**; **Copy ▸ Transcript ▸ Show** |
| Explorer-tree EXTERNAL row menu | **Show Transcript** below **Copy Session Id** (disabled with a reason when the row has no id yet) |
| Per-tab badge copy button | **Transcript ▸ Show** |
| Summary panel right-click (per-tab and side panel) | **Show Transcript** below **Copy Summary** |

In every Transcript submenu, **Show** is the first item, then a separator, then the five copy levels.
Labels, tooltip and glyph (`\xE736` ReadingMode) are shared constants in `AgentCopyActions.h`
(`kTranscriptShowMenuLabel`, `kShowTranscriptMenuLabel`, `kShowTranscriptMenuTip`, `kShowTranscriptMenuGlyph`).

## 3. What it looks like

- A card **94% of the window wide and 84% tall**, centered, over a 40%-black backdrop that covers the whole
  page (all of Root's rows). The size comes from a 3×3 star grid (8:84:8 rows, 3:94:3 columns) — no size
  code, it follows every resize through layout. (60% wide at first, then 85%, then 90% × 80%, then 94% × 84% —
  the follow-ups; the last one the sixteenth ask's third change, "increase the window default size by 10% of
  current rounded to all directions", the user's pick "94% x 84% (+10% area)": the AREA grows 10%, each side
  ×1.049 rounded, centered so it grows the same in every direction.) Full screen (§3n) is unchanged.
- **Header**: reading-mode icon · "Transcript" · the session line (title · short id · "Codex") · then, at
  the top-right, **🎨 Code colors** (the palette menu of code themes, §3o) · **⛓ Session chain** (§3p) · **↵ Wrap** (§3c) ·
  Copy · Refresh · **⛶ Full screen** (§3n) · Close (✕).
- **Tabs**, one per level in the Copy menu's order — **Default · Max · Full · Compact · Minimal** — then a
  hairline separator and the three **box tabs — Custom · User Only · Assistant Only** (§3j), then a second separator
  and the **Diff** tab (§3l) — the current one
  bright with an accent underline, then the **(i) level guide** (§3f). Each level tab's tooltip is that
  level's cheat sheet (§3f), each box tab's says which side it shows, Diff's what it shows, all with their digit key. A
  status line to the right shows progress, then
  "N lines · rendered in X" (on Diff: "23 turns · 9 with changes · 14 files · +412 −87 · rendered in X"). At the far
  right, **Expand all / Collapse all** (link-colored) — shown only
  while the current level has folded tool calls (§3b).
- **The box row** (box tabs only, §3j): "Also show:" and twelve check boxes, grouped Compact · Default · Full ·
  Max, wrapping onto a second line on a narrow window.
- **Body**: one scroll view per tab (each keeps its own scroll position; switching back is instant), with the
  **↑ / ↓ jump buttons** stacked in its bottom-right corner (§3k).
- **Keyboard**: Esc closes — in full screen it first steps back to the card (§3n) — and so does F4, the key that opens it
  (§3m); F11 toggles full screen (§3n); 1–9 pick a tab by position; PageUp / PageDown / Home / End / arrows scroll;
  Tab cycles inside the card (through the boxes and the fold rows too — Enter / Space opens a fold, Space
  ticks a box — and the Session chain links, §3d); the app's
  tab-switching chords (Ctrl+Tab, …) still work — and close it.
- Always dark (the Agentmaster surface convention), explicit brushes.

### 3a. The remembered level

- Every tab pick — a click or a digit key, **the tab already showing included** — is written to
  settings.json as `AppSettings::transcriptOverlayLevel`: the level's NAME (`minimal` / `compact` /
  `default` / `full` / `max`, `TurnsLevelName`), or a box tab's (`custom` / `user-only` / `assistant-only`,
  `TranscriptViewName`, §3j), or the Diff tab's (`diff`, §3l), so a future reorder of the levels can't remap a saved
  choice. A build older than these tabs reads their names as unknown and opens at Default. The write is a **freshest-disk read-modify-write of that one field**
  (`AgentTranscriptOverlay::_RememberLevel`, the `ColorPickupFlyout` idiom), skipped when the file already
  holds it — never a stale in-memory copy over a cog Save or another window's change.
- Every open (`Show(source, kRememberedLevel)` — what every menu passes) **reads it fresh from disk**
  (`_RememberedLevel`), so a pick in one window decides the next open in every window, and survives a
  restart. An empty / unknown name (absent key, hand edit) or a failed read opens at **Default**.
- Opening never remembers anything; only a pick does. The cog form never edits the field, so **both cog-Save
  preserve blocks restore it from disk** (`AgentManagerContent.Settings.cpp`, the page's settings handler
  in `TerminalPage.AgentEngine.cpp`) — a Save made with the modal open can't reset a pick.

### 3b. Folded tool calls

In the turns view every speaker part is a header (`**● Claude**`, or an agent entry's
`**● finder-a** · teammate · …`), then ONE bullet list — the tool calls, the remarks between them, the
messages that reached an agent, its brief, compaction markers, with each call's output / background /
answer lines nested under it — then the reply quote. At Default, Full and Max the overlay **folds each such
list into one summary row** and keeps the reply open (Compact and Minimal never fold — below):

    ● Claude
      ▸ 4 tool calls: Bash ×3, Write · 2 remarks
    │ Done: 2 files; the scan failed …

- The areas are found off the UI thread with the parse (`MdFindToolAreas`, `MarkdownBlocks.h`): a
  top-level list whose first item starts right after a **speaker header** — a top-level paragraph whose
  first visible character is `●` in a bold run. The "Session chain" list (under a plain paragraph) and any
  list inside a quoted message are never areas.
- Items are counted by their leading mark (`TranscriptTurns.cpp` `EventLines`): a bold tool name = a call
  (the name is the bold run), `💬` a remark, `✉` a message, a top-level `❯` a prompt / brief, `🗜` a
  compaction, a `❯` nested under a call an answer. `MdToolAreaSummary` names every non-zero count —
  "N tool calls: Bash ×3, Write, … +N more · 2 remarks · 1 answer · 1 compaction" (5 tool names at most,
  most-called first, a name over 40 characters cut with an ellipsis).
- **Folded** (`MdToolAreaFoldable`): a list holding at least one call or remark. A list of only messages /
  prompts / compactions / answers stays open.
- **Only from Default up** (`_RenderLevel` looks for areas at Default, Full and Max only, 2026-10-31): since
  `transcript_turns` v10 Compact lists every call as a one-line REASON (`**Bash**: List the files`) — calls by
  the rule above, but the very thing that level exists to show at a glance — so Compact never folds, and
  Minimal has no lists. (Before v10 Compact's lists held no call, so it never folded by content.)
- A list that is only "(no tool calls)" becomes a one-line dim note ("no tool calls"), lined up with the
  fold rows' text.
- A click on a row (or Enter / Space) opens / closes that list (chevron ▸ / ▾). **Expand all** opens every
  fold of the current level; **Collapse all** closes them. Each level keeps its own Expand-all state (kept
  across ↻ Refresh and a box click: a view rendered again starts with its folds as the switch says); every
  open starts folded.
- Mechanics (`BuildTranscriptItems` in `AgentMaster/TranscriptItems.h`, `_BuildFoldRow`, `_SetFoldOpen`): the
  views are virtualized (§4), so the summary row is an ITEM of its own and the area's blocks follow as items
  marked with the fold, zero-height while it is closed. An open fold's blocks are built only as they come
  near the viewport (one real turn held 243 calls — over 1,000 elements at Max). A click flips the fold in
  the view's model (`LevelView::foldOpen`), shows or hides its blocks in the virtualized list, rebuilds its
  row with the other chevron and builds the changed screen in the same callback, with the line at the top of
  the view kept where it was (`AgentVirtualItems::KeepTopThrough`). Expand all does the same for every fold
  whose state differs.
- Checked without a compile (2026-10-03): a Python port of the flattener's shape (markdown-it, CommonMark)
  plus a line-by-line port of the three area functions agreed with every expectation in
  `tests_markdown.cpp`, classified every item of all 55 goldens and of the 12 most recent real sessions at
  Default and Max (zero unknown items), and folded nothing at Compact / Minimal.

### 3c. Line wrap (the ↵ toggle)

- The first of the header's buttons, at the top-right, is **↵** — Segoe Fluent Icons `\xE751` (ReturnKey),
  the summary panel's wrap symbol drawn from the header's own icon font. That font's 1-em line box keeps the
  toggle exactly as tall as Copy / Refresh / Close; Segoe UI Symbol's ↵ (the summary panel's) would be
  ~4.6 px taller at 14 px and grow the header row.
- **ON (the default)**: a tinted face with an accent hairline and a bright glyph. A line wider than the body
  continues on the next line — the view as it was before the toggle existed.
- **OFF**: no face, a dim glyph. Every line keeps its length, and the part past the body's right edge is
  **hidden** — not a sideways scroll away. Real line breaks still break, and the header's Copy still copies
  every character. Code panels, quote bars and rules stretch to the content's width, so their right edges
  are cut off with the text.
- The tooltip and the screen-reader name (a Button has no toggle state) say which mode is on and what a
  click does.
- **Mechanism — one property per level view** (`ApplyWrapMode`): ON sets the scroll view's horizontal
  scroll bar to `Disabled`, which hands the content the viewport's width, so every TextBlock wraps to it.
  OFF sets it to `Hidden`, which measures the content at INFINITE width and shows no bar; the scroll
  presenter clips at its edge. Read off the WinUI source (`ScrollViewer::UpdateCanScroll` sets
  `CanHorizontallyScroll` from the bar visibility alone; `ScrollContentPresenter::MeasureOverride` then
  gives the child an infinite width; `UpdateClip` clips it). The horizontal scroll MODE stays `Disabled`
  (set once in `_EnsureLevelView`): touch, the wheel and the keyboard all reach the view through
  DirectManipulation, which that mode keeps from panning sideways.
- **Global**: `AppSettings::transcriptOverlayWrapLines` (default true). Every click writes it with the same
  freshest-disk read-modify-write as the level (`_RememberWrapLines`); every open reads it back
  (`_RememberedWrapLines`); both cog-Save preserve blocks restore it. So the choice made in one window is
  the one every window opens with, and it survives a restart. An overlay that is already open in another
  window keeps its own state until it is opened again (there is no live broadcast).
- **The reader stays on the same passage.** The views are virtualized (§4): a switch lays out again only the
  items built near the viewport (a few screens), and every other item gets a fresh height estimate for the
  new mode (`AgentVirtualItems::Reestimate`). XAML's own scroll anchoring keeps the line at the top in place
  through the new heights: every built item is a `CanBeScrollAnchor` candidate, the anchor point is the
  viewport's top edge (`VerticalAnchorRatio` 0), and the scroll view shifts its offset inside its own
  `ArrangeOverride` whenever a layout change moves the anchor — the same pass, so nothing jumps for a frame.
  (The old fully-built view re-measured every block at a switch: 4.4 minutes on a 73-turn Diff tab,
  TRANSCRIPT_PERF.md.)
- Only the level on screen switches at a click. A hidden level switches when it is shown again
  (`_SelectLevel` → `_SyncWrapMode`).
- Unlogged, like the folds and Expand all — a pure view toggle (the CLAUDE.md logging convention).

### 3d. Session chain links

A transcript that continues earlier sessions (a fork, a plan restart — `TranscriptTurns`' chain,
`ChainBlock` / `SessionHeader`) opens with the chain list, and each session's part starts with a heading:

    Session chain, oldest first (the last one is this session):
    • session 1 · 26c59294-… — started Oct 01 21:25
    • session 2 · f48cd627-… · “its title” — forked from session 1 on Oct 04 08:09
    …
    Session 1 of 5 · 26c59294 · started Oct 01 21:25

- **Every "session N" in the list is a link** (link-colored, like the transcript's other links). A click
  scrolls the view so session N's heading is at the top, 8 px below the edge (`kSessionJumpGap`), with no
  animation. The links: each row's own label ("session 2"), "forked from session N", "restarted from
  session N", and the gone-parent row's "session 1 was restarted from it".
- **Never a link**: "this session" (no number); anything inside the row's quoted title (“…” — a title may
  say "fix session 9"); a code span (the ids); text outside the list — the headings' own "forked from
  session N" included, since the headings are the targets.
- **Only a session with a heading gets a link.** `TranscriptTurns` heads a session from its first turn, so
  a session with no turns of its own has no heading: a fork that was forked again at once, or "this
  session" before its first message (2 of 25 real chains, 2026-10-05). Its row label stays plain text. A
  one-session chain (a plan restart whose parent transcript is gone) has no headings at all, so nothing in
  it links.
- **A heading that is not built**: the view is virtualized (§4), so a session's heading thousands of blocks
  down has no element until it comes near the viewport — but its ITEM is known the moment the render lands
  (`TranscriptItemModel::sessions`). A click jumps there at once: by the estimated heights of the items above
  it first, then, once the heading is built there and laid out, corrected to its measured place
  (`AgentVirtualItems::JumpToItem`; the heading is the scroll view's anchor meanwhile, so the items above it
  being measured do not move it). The reader's own scroll (a wheel turn, a press, an upward key) ends a
  correction still running.
- **Mechanics**:
  - `MdFindSessionChain` (`MarkdownBlocks.h`) runs off the UI thread with the parse, once per level. The
    list is the top-level list right under the top-level paragraph whose first run is the bold "Session
    chain". Each session's target is its FIRST top-level heading that starts "Session N of M"
    (`MdSessionHeadingNumber`), so a heading a user typed into a quoted message never counts. N is
    1..4096 (`kMdMaxSessionNumber`).
  - The item model (`BuildTranscriptItems`, off the UI thread with the parse) marks the list's rows
    (`TranscriptItem::chainRow`) and each session's heading item; `_BuildItem` scans a row's mentions
    (`MdFindSessionRefs`, the plain runs only) each time the row is built and keeps the ones whose session
    has a heading.
  - `_AppendSessionLinks` splits a run around its mentions into plain Runs and Hyperlinks. A link has no
    NavigateUri; its Click calls `_JumpToSession` through a weak reference, and its screen-reader name is
    "Go to session N". A Hyperlink is a tab stop, so Tab reaches the links.
  - `_JumpToSession` → `_JumpToItem`: the virtualized list's jump (above), then one build tick runs in the
    click itself, so the target's screen is built before the next frame. It then moves keyboard focus to the
    scroll view: the clicked link, left focused and scrolled out of view, would otherwise be brought back
    into view (the scroll view's BringIntoViewOnFocusChange) the next time focus returns to it, e.g. on a
    window activation. Every step contains its own failures (logged): a failed jump leaves the view where it
    was.
- Each level has its own links and targets: each level's blocks are scanned on their own, so a link always
  points into the level it is drawn in. (In the goldens and the real chains above, every level heads the
  same sessions.)
- The header's **⛓ chain button** (§3p), unchecked, leaves the list out with the earlier sessions: every tab then opens with
  the current session's own heading, so nothing links.
- Unlogged, like the folds and Expand all — pure view navigation (the CLAUDE.md logging convention).
- Checked without a compile (2026-10-05): a Python port (markdown-it) of the flattener's shape, the three
  helpers and the overlay's link rule passed the inline fixture and the edge cases of `tests_markdown.cpp`,
  the 15 chain goldens (a4 and b2: every row label + every "from session N"; b3: nothing) and the 40 other
  goldens (no chain, no link), and 27 renders of 25 real chained transcripts (up to 5 sessions): every row
  whose session has a heading links its label, and nothing inside a title links.

### 3e. A fork with no messages yet

- **What was wrong**: `claude --resume <src> --fork-session --session-id <fork>` writes no `<fork>.jsonl`
  until the fork's first message (CLAUDE.md Gotchas). The overlay resolved only the fork's own id, so it
  said "Nothing to show yet — this session has not been prompted". Read-only check on the reported tab: the
  record has `forkParentId: e897bda5…`, `projects\*\1b114791….jsonl` does not exist, and the source's
  transcript does.
- **Now**: the overlay renders the SOURCE's transcript under one dim italic line: *No messages in this fork
  yet. Below is the transcript of session e897bda5, the session it was forked from.* Until its first
  message, the fork holds that conversation.
- **One resolver for every display surface**: `ResolveClaudeDisplayTranscript(id, forkParentId)`
  (`AgentMaster/ClaudeSpawn.{h,cpp}`) returns the session's own transcript, else its fork source's, flagged
  with the source id. The note is `ForkSourceTranscriptNote`. The same pair serves:
  - **Copy ▸ Transcript ▸ <level>** (`CopyTranscriptTurnsAsync`): the same note in front, so Show and Copy
    stay one text.
  - **Copy ▸ Summary** (`CopySummaryAsync`), the older copy codes 5 / 8 (`CopyConversationAsync`), the
    **Agent Manager's Summary pane** (`_LoadSummaryForSession`) and the **tab hover card**
    (`_EnsureTabTooltipSummary`): no note — they summarize the source silently, as the per-tab / side-panel
    summary panel has done since 88cb5e415.
- **The fork link comes from the registry** (`SessionInfo::forkParentId`, kept until the fork's first
  content-producing hook). The overlay reads it in `_ShowTranscriptOverlay`, the one function every menu
  goes through; the copy menus and the summaries read it from the record they already hold.
- **The fork's own transcript wins.** A ↻ Refresh re-resolves, so after the fork's first message it shows the
  fork's own transcript. The hover card never caches a fallback path (the panel never did), so its next
  hover switches too.
- Claude only: a never-prompted Codex fork has no rollout either, but its source rollout id is not kept.
- Logged on the existing lines: `[transcript] <sid8> show <Level>: … rendered in Xms from the fork source
  <src8>'s transcript (this fork has no messages yet)`, and `… copy <level>: chars=N rendered in Xms from the
  fork source <src8>'s transcript`.

### 3f. The level guide (i) and the tab cheat sheets

- **The (i)** sits right after the last level tab (inside the tabs' own stack, so it always follows them):
  Segoe Fluent Icons' Info glyph (`\xE946`), dim, lined up with the tab labels. Its tooltip says what it
  opens; its screen-reader name is "What each level shows". A click, Enter or Space opens its **Flyout** (the
  button's own `Button::Flyout`, placed `BottomEdgeAlignedLeft`).
- **The panel** (`_BuildLevelGuidePanel`, rebuilt on every `Opening`, so it always follows the tab on screen):
  - "What each level shows" and one line on reading it (each level shows everything to its left, and more).
  - **The comparison table**: a row per thing a transcript can show, a column per level LEAST detailed first
    (Minimal · Compact · Default · Full · Max — the check marks rise as a staircase), each column headed by
    its label and "key N" (the digit that picks its tab: the tabs run in the Copy menu's order, so the key
    is looked up, not derived from the column). ✓ where the level shows the row, a dim · where it does not.
    The current level's column is tinted with the accent (~15%) and its head drawn in the accent; every
    other row carries a faint wash (~5%), so a row is easy to follow across.
  - **Also in every level** (the turn headers, what was typed while Claude worked, teammates' messages, the
    sessions it was forked or restarted from, the history before each compaction) and **In no level**
    (Claude's thinking, tool output past its first line, an Edit's text, images, reminders / skill text /
    hook output / the compaction summary, rewound prompts and filler lines, long arguments of other tools).
  - A note on Codex (no turns view), and a footer: keys 1–5, the remembered level, "hover a tab".
  - Sizes: up to 780 × 640 DIPs (a Flyout's default 456 is too narrow for six columns); it scrolls past that,
    and the Flyout keeps it inside the window. Dark with explicit brushes through `FlyoutPresenterStyle` —
    a Flyout renders in the popup root, where the card's `RequestedTheme` does not reach.
- **Each tab's tooltip** is that level's cheat sheet (`TranscriptLevelTip`), through the shared tip host
  (`AgentSetTip`) like every other tip:

      Compact (key 4)
      Everything in Minimal, plus:
        ✓ slash commands you ran outside a turn
        ✓ compaction markers
        ✓ your answers to Claude's questions
        ✓ each agent's brief and final report
        ✓ every tool call, with the reason Claude gave
      Leaves out:
        · each call's arguments and outcome (from Default)
        · … (each with the level that first shows it)
      The ⓘ after the tabs compares every level.

  Minimal says "Shows:" instead of "Everything in …, plus:"; Max says "Leaves out nothing another level
  shows." The Copy menu keeps its one-line descriptions (`kTranscriptCopyMenu`); the tabs no longer use them.
- **One table** behind both, `AgentMaster/TranscriptLevelGuide.h` (pure, harness-tested):
  `kTranscriptLevelGuide` — each row's panel text, its tooltip brief, its FIRST level (the levels are
  cumulative, so one level places a row in all five columns) and the `TurnsOptions` member that decides it —
  plus `kTranscriptLevelGuideEveryLevel`, `kTranscriptLevelGuideNoLevel` and the Codex note.
  `TestTranscriptLevelGuide` requires `TurnsOptionsForLevel` to turn each row's option on at exactly its first
  level and above, every ladder feature to have a row, and every level to add one — so the guide can never
  promise what a level does not render. ⚠ A level label lives twice (the menu table for the tabs, the guide
  for the tooltips and the column heads): rename both.
- **Esc closes the guide first.** An open guide closes alone (`DismissLevelGuide`), and the next Esc closes
  the overlay — on both Esc paths, the card's `KeyDown` and the page's tunneling handler
  (`TerminalPage::_DismissTranscriptLevelGuide`), since which one sees the key depends on where focus sits.
  A click outside the guide closes only the guide (a light-dismiss flyout eats the press that dismisses it).
  `Close` hides an open guide (a popup outlives its collapsed owner otherwise). Keyboard focus moves into the
  guide (the focus guard lets a move into a popup through) and back to the (i) when it closes.
- Unlogged, like the folds and the wrap toggle — a pure view action; a failed build of the panel or a failed
  hide is an `[exc]` line (`AgentTranscriptOverlay level guide` / `… dismiss level guide`).

### 3g. Compact lists every tool call with its reason (transcript_turns v10)

The eighth ask (2026-10-31):

> I want to improve Compact level to include 'reason' column for tool calls and having "* Bash: <reason>". On
> >Compact level, show as we do now.

- **What Compact shows now**, in every turn and every agent entry, in order with the answers and compactions:

      ● Claude
      - **Bash**: Count lines of transcript sources and grep messaging doc
      - **Read**: `TRANSCRIPT_OVERLAY.md`
      - **Agent**: Finder A: scan the diff · → ● finder-a
      - **Bash**: Run the old script
        - ❯ rejected — the user said: **use new.py instead**
      - ❯ Which island first? → **A**
      > the final reply

  - The reason is the call's own `description` — what Claude wrote to explain it (Bash, Agent / Task, any tool
    that takes one), whitespace-collapsed, at most 200 characters.
  - A call without one shows what it acted on: a file's NAME (Read / Write / Edit / MultiEdit / NotebookEdit;
    the path is in Default), a pattern (Grep, Glob), a query (ToolSearch, WebSearch), a URL, a skill, "N items"
    (TodoWrite), "→ to: what" (SendMessage), the command's first 80 characters (a Bash without a
    description); else the bare tool (`**mcp__catalog__catalog_whereis**`).
  - AskUserQuestion gets no line of its own: its answer line names the question, as before. A reply to any other
    call (a rejection with words) nests under that call's line, as it does under a full call line.
  - Default, Full and Max are unchanged, byte for byte: a full call line already carries the description.
- **Where it comes from**: the reference `transcript_turns.py` v10 (feature `reasons`, on the ladder from
  `--compact` up, shown only while the call list is off; a level never turns on a feature newer than its
  `--preset`, so `--preset v9 --compact` is v9's view), ported to `TranscriptTurns` (`TurnsOptions::reasons`,
  `OpReason` / `OpSubject` / `BaseName`); the port's goldens moved to `--preset v10` (only the 9 Compact
  goldens with calls changed).
- **Every surface follows the level**: Copy ▸ Transcript ▸ Compact, Show Transcript's Compact tab (which never
  folds, §3b), Telegram's `/transcript compact` and All Screen's Compact (with File Diffs, each diff nests under
  its reason line; the picker hint reads "+ call reasons & answers"). **Except the AI search's `read`**
  (`SessionSearchTools`, Compact by default): it keeps `reasons` off — its eval-scored prompt describes the v9
  compact view, and its 6,000 characters per session would cover less of each conversation; turning them on is a
  prompt change, which needs a new eval (SESSIONS.md §9.15).
- **Size** (lines · KB, v9 → v10; Default for scale): a 14-turn session 444 · 32 → 1,021 · 62 (1,148 · 136); a
  2-turn one 110 · 12 → 606 · 36 (618 · 84); a 6-turn one 329 · 29 → 1,125 · 67 (1,199 · 137). About as many
  lines as Default (one per call), about half its bytes. In the overlay Compact can be the LONGER view: Default
  folds its calls (§3b), Compact shows every reason line.
- The level guide (§3f) gained the row, and its Default rows say "each call's arguments and outcome" and "when
  background tasks finished" (an agent's calls show at Compact now, as reason lines).

### 3h. Plain dashes (transcript_turns v11)

The ninth ask (2026-10-31): "In the transcripts, use regular dash, not em".

- **Every dash the turns view writes ITSELF is now the plain hyphen**, at every level (`TurnsOptions::plainDashes`,
  not a ladder feature): ``**Bash** - why: `cmd` ``, `**Agent** - what for (type)`, `**AskUserQuestion** - which?`,
  `rejected - the user said: …`, `no answer - …`, the notes' `10:00 - the user ran …`,
  `(no text - the turn ended on a tool call)`, the Session chain list's ``session 2 · `id` - forked …`` and its
  gone-parent row, and a read's range `lines 10-14` (the en dash went too: "regular dash").
- **The session's own text is never rewritten**: a prompt, a reply, a remark, a description or a tool's output
  keeps whatever it holds, em dashes included (a v11 render of this session keeps them in Claude's replies and in
  the first output lines).
- The overlay's own texts in the reading view follow: the cut note (`… (cut here - the header's Copy button …)`),
  "Nothing to show yet - …", "Nothing to show - …", "The view stops here - …", and the Copy / Refresh tooltips.
- Where it comes from: the reference `transcript_turns.py` v11 (feature `plain-dashes`, `Renderer.dash` /
  `range_dash`), ported as `Renderer::Dash()` / `RangeDash()`; the port's goldens moved to `--preset v11` (42 of
  the 55 changed, every changed line a dash). Telegram's own texts (the card, the bot's lines) are not
  transcripts and keep theirs.

### 3i. Markdown tables

The tenth ask (2026-10-31), about a comparison table in one of Claude's replies in session `9ca8c828`:

> This did not plot into a table if we support markdown tables rendering in the transcript ui

- **What was wrong**: cmark is CommonMark only — no GFM tables — so a pipe table reached the view as a paragraph
  of `| a | b |` lines.
- **Now**: `MarkdownBlocks` finds GitHub-style pipe tables (`MdParseOptions::tables`, which the overlay turns on)
  and emits `MdBlockKind::Table` blocks (`tableAlign` + `tableRows`, the header first); the overlay draws each as a
  grid (`_BuildTable`):
  - a hairline frame (square: a framed element with children must not be rounded), the header row SemiBold on a
    lighter band, the body rows striped faintly, a hairline under every row;
  - each cell a selectable text block (the shared Copy / Select All menu) with its inline styles — bold, italic,
    code, http(s) links (`_AppendCellRuns`) — and its column's alignment (`:--` / `:-:` / `--:`);
  - columns as STAR widths weighted by their natural one-line widths (measured once per cell of the first 300
    rows, detached), the grid capped at their sum: a wide view shows the table at its natural size, a narrow one
    shrinks the columns in proportion and wraps their text, a column never going below 96 DIPs (or its own width
    when smaller) — so the long text column of a comparison gives way and the check-mark columns keep theirs;
  - with line wrap OFF (§3c) the table keeps its natural width and the part past the right edge is hidden, like
    every other block; a table cut at the block cap ends with the cut note as a last row.
- **GFM's rules**, read from each paragraph's RAW source lines (cmark keeps a block's line range; the merged text
  nodes could not tell an escaped `\|` from a border): the header row is the first line followed by a delimiter
  row (`|---|:-:|`) of the SAME cell count, one of the two holding an unescaped `|`; lines above the header stay a
  paragraph; every later line of the paragraph is a body row, padded or cut to the header's cell count; `\|` is a
  literal pipe, inside a code span too; a cell that would read as a block on its own (`- x`, `# x`, `<div>`) shows
  as written. A table inside a quote — every reply in the turns view is one — or a list item is found the same way
  (the continuation lines' `>` markers and item indents are stripped).
- **Opt-in** (`MdParseOptions::tables`, default off): the overlay turns it on, and so do 📜 All Screen's pictures
  (ConversationImage, since 2026-11-17), which draw a table as Claude Code's own box (MESSAGING.md §21.39.1). A caller
  that leaves it off keeps its blocks byte for byte.

### 3j. The box tabs: Custom, User Only, Assistant Only

The eleventh ask (§1, with the user's picks). After Minimal, a hairline separator, then three tabs that each start
from **Minimal** and add what the user ticks in a row of boxes:

    Default · Max · Full · Compact · Minimal │ Custom · User Only · Assistant Only  ⓘ
    Also show:  COMPACT ☐ Slash commands ☐ Compaction markers ☐ Your answers ☐ Agents ☐ Tool calls with reasons
                DEFAULT ☐ Tool calls with outcome ☐ Remarks between calls
                FULL ☐ Exact Bash commands ☐ First output line ☐ Call durations   MAX ☐ Written files ☐ Stats per turn

- **What each tab shows of every turn** (the turn headings, the Session chain list and the session headings stay):
  - **Custom** — both sides: the user's messages and each turn's final reply. **Every box ticked is exactly Max**, and a
    level's own boxes ticked are exactly that level (the m5 harness renders all 55 goldens that way, byte for byte).
  - **User Only** — what the user said: their messages and what they typed while Claude worked (the "_This transcript
    opens mid-turn_" note too, where their lost prompt was). **No final reply, and no message a teammate or another
    session sent** (✉ <name>). A turn left with nothing — one a teammate started and Claude answered — is **skipped**,
    heading and all; the others keep their numbers in the whole conversation, so the gap shows where it was.
  - **Assistant Only** — Claude's side: no message that reached a turn, the user's or anyone else's. Every turn stays.
- **The same twelve boxes on all three tabs** — one per feature a higher level adds (the user's pick "Same 12 on both
  tabs"), grouped under the level that first shows it. A box from the OTHER side brings that piece in anyway: User Only +
  "Tool calls with reasons" lists Claude's calls under "● Claude" with no reply; User Only + "Your answers" shows "● Claude"
  with the user's answers to its questions; Assistant Only + "Slash commands" shows the user's command notes.
  Claude's part on User Only is drawn only when a box leaves something under its label.
- **Greyed boxes** keep their tick but change nothing: the Full / Max call details (exact Bash, first output line,
  durations, written files) print only under a call's full line, so they wait for "Tool calls with outcome"; "Tool calls
  with reasons" is the one-line form of those lines, so it gives way to them. A Codex session greys every box: it has no
  turns view, and the three tabs say so in the body instead of showing a level's text under a tab that promises a side.
- **Folds**: a box tab folds its tool-call lists exactly when "Tool calls with outcome" is ticked — the rule the levels
  follow (Default, Full, Max fold; Compact, Minimal never), now read off the options (`TurnsOptions::ops`).
- **A click re-renders that tab** (off the UI thread, like any level) and **keeps the reader on the same turn**: the turn
  whose heading was at the top of the view (`_TopTurnNumber`, a binary search over the built headings) is scrolled back
  to the top the moment the new render builds it — or the first later turn when the new view skips it, or the last turn
  when it skips every later one. Keyboard focus stays on the box, so several boxes can be ticked in a row. The tab's old
  view leaves the screen at once and the tree on a later low-priority tick (a long view's teardown must not stall the
  click); a render still running for the old boxes is dropped when it lands (a per-view epoch, `_viewEpochs`).
- **Remembered per tab, in every window**: `AppSettings::transcriptOverlayCustomBoxes` / `…UserOnlyBoxes` /
  `…AssistantOnlyBoxes`, each the ticked boxes' NAMES (the `TurnsOptions` member each turns on: `ops`, `narration`, …).
  Every click is a freshest-disk read-modify-write of that one tab's list that adds or removes that one name
  (`TranscriptViewWithBox`): another window's ticks and a newer build's unknown names survive. Every open of a new
  conversation reads all three back; both cog-Save preserve blocks keep them. Empty (the default) = every box clear.
- **How it renders**: three Agentmaster-only switches of `TranscriptTurns` (`TurnsOptions::userInputs`, `peerInputs`,
  `finalReplies`; on in every level and preset, so every level is still the reference's text, byte for byte) and the
  ladder features. `AgentMaster/TranscriptViews.h` (pure, harness-tested) holds the views, their settings names, the
  twelve boxes with their groups and gates, `TranscriptViewOptions` (a tab's render options from its ticks), the ticks a
  click leaves and the tooltips (a box's tooltip is the level guide's own sentence for its feature, its level, and when
  it is greyed).
- **The header's Copy** copies the tab's text as rendered (with its boxes); the Copy ▸ Transcript menus keep the five
  levels. The (i) guide's table stays the five levels (no column is tinted while a box tab shows); a paragraph under it
  describes the three tabs (and one more the Diff tab, §3l), and its footer says "Keys 1-9".
- Unlogged clicks, like ↵ Wrap and the folds — a pure view toggle; the re-render's `[transcript] … show user-only
  boxes=answers,ops: …` line names the boxes it rendered with.

### 3k. The jump buttons (↑ / ↓)

- Two small round buttons (20 DIPs, Segoe Fluent Icons' Up / Down arrows) stacked in the **body's bottom-right corner**,
  ↑ right above ↓, 16 DIPs in from the right (clear of the vertical scroll bar's widest state) and 10 up from the
  bottom — the user's picks: stacked, "40% smaller and more to right bottom".
- **↓ shows while there is more below**, **↑ while the view is scrolled down from the top**; neither shows on a view too
  short to scroll, while loading, or on an empty tab. They show and hide through Opacity + hit testing + tab stop, never
  Visibility, so the body never re-lays out for them; each update sets only what changed, so it can run on every
  `ViewChanged` / `SizeChanged` of the view (the view's offset, its extent, its viewport) and after every build tick.
- **A click** scrolls the tab on screen to its top or its last line with no animation, moves keyboard focus into the view
  (Home / End / PageUp go on from there) and drops a box click's keep-the-turn jump still waiting for its render.
- **↓ FOLLOWS the real end**: the views are virtualized (§4), so the items near the end are estimated until they are
  built; ↓ (and End, whose own scroll goes to the estimated end) puts the view on the end and keeps it there while the
  last items are built and measured (`AgentVirtualItems::JumpToEnd`: each tick pins the end again, the last item the
  scroll view's anchor meanwhile; ~3 s at most). The reader's own move stops it — a wheel turn, a press in the view (the
  scroll bar, a touch, a link, a selection), an upward key (Up, PageUp, Home) — and so do ↑ and a switch to another tab. ↓
  hides while it follows.
- Tooltips: "Jump to the top (Home)" / "Jump to the bottom (End) - …"; screen-reader names "Jump to the top" / "Jump
  to the bottom". Unlogged — pure view navigation.

### 3l. The Diff tab

The twelfth ask (§1, with the user's picks). After the box tabs a second hairline separator, then **Diff** (key 9): the
conversation with the code it changed.

    … Assistant Only │ Diff  ⓘ                      23 turns · 9 with changes · 14 files · +412 −87 · rendered in 1.2 s
    ┌ CHANGED FILES BY TURN ──┐ ### Turn 4 · Nov 18 10:02 → last reply 10:09 · 2 files · +9 −1
    │ Turn 2 · make the scan… │ ❯ User
    │   scan.py       +40 −6  │ ┃ The scan crashes on empty lines - fix it and add a test.
    │▌Turn 4 · the scan cras… │ [$] Run the scan tests  ×3
    │   scan.py        +3 −1  │ [$] Commit the fix
    │   test_scan.py      +6  │ ┌──────────────────────────────────────────────────────────────────────┐
    │ Turn 7 · speed it up    │ │ ▾ +3 −1 ■■■■□ src/scan.py                          2 edits ☐ Viewed │
    │   …                     │ │ ↑ Show 20 more lines above (from the file now)                       │
    │                         │ │ @@ -38,7 +38,9 @@ def scan(rows):                                     │
    │                         │ │ 39  39    for row in rows:                                           │
    │                         │ │ 40      -     value = parse(row)                                     │
    │                         │ │     40  +     if not row.strip():                                    │
    │                         │ │ ↓ Show the last 4 lines (from the file now)                          │
    └─────────────────────────┘ ● Claude ┃ Fixed: empty rows are skipped before parsing, and a test covers it.

- **The page is a document of its own** (`TranscriptTurns.h` `RenderTranscriptDiffFile`, Agentmaster's, not part of the
  port; `DiffDocument`): every turn as Minimal draws it — the user's message(s), then Claude's final reply — and between
  them the turn's **Bash rows** and its **diff blocks**. Its options are Minimal's with the agents on, so a turn's file
  changes include the ones its agents made (each card says "by <agent>"). The header's Copy copies this document.
- **Bash rows** (the pick "Row per reason, ×N"): one row per DIFFERENT reason the turn's Bash calls gave (`description`,
  whitespace-collapsed, ≤ 200 characters; a call with none shows its command as code, ≤ 80), in first-seen order, a
  repeated one with "×N" (`DedupeInOrder`). In the Markdown: `- `$` Run the tests ×3`. The build draws each as a "$"
  chip (a childless rounded frame behind the "$") and the reason with its own styles, the count in the accent blue.
- **One ```diff block per file** (the pick "Net diff per file"): the turn's NET change to it — `TranscriptDiff.h`'s
  `TurnFileComposer` replays the turn's edits (Claude Code's `structuredPatch` hunks, each numbered against the file right
  before that edit, with 3 lines of context) on a SPARSE model of the file: only the lines some hunk showed are known,
  every other line is a run of known length but unknown text. The net change reads off the model: the original lines
  removed, the lines added and still there, with up to 3 KNOWN lines of context (fewer where no hunk showed the
  neighbours). No file content is needed; when Claude Code kept the whole original (`originalFile`, files under 10 KB),
  the model starts from it and every context line is there.
  - A file the turn **created** (its first change a `Write` of type `create`) is all added lines from `/dev/null`.
  - A file the turn **changed back** gets no card but a note: "_other.py: changed and changed back in this turn - no net
    change._".
  - When the edits **do not fit together** — a hunk's context or removed lines differ from what an earlier hunk showed
    (the file changed between two edits: a shell command, an editor, a formatter) — or an edit carries **no line
    numbers** (an older Claude Code, a NotebookEdit's source), the composition is void and the file's edits show **one
    by one**, each as Claude Code recorded it ("edit 2 of 3").
  - A `Write` over an existing file with no hunks changed nothing (Claude Code's own verdict) and is left out; a refused
    or unanswered call changed nothing.
  - The fence's info after `diff` is the file's SHOWN name (`DiffShownPath`: relative to the session's folder when inside
    it, `temp/…` for a temporary file — *Temp files* below — else whole) and what the block is: `new file`, `N edits`,
    `by <agent>`, `edit k of N`. The `+++` line keeps the real path (Expand reads it). A file name holding a backtick gets
    a tilde fence (CommonMark refuses a backtick fence whose info holds one); MarkdownBlocks keeps the info after its
    first word (`MdBlock::infoRest`).
- **The turn headings** end with their files and net counts: "### Turn 4 · … · 2 files · +9 -1" — drawn with the files
  dim, "+9" green and "−1" red. "### Work before the first prompt" (a transcript that opens mid-turn) is drawn the same
  way: the item model keeps it a plain block (it has no number to jump by), and the build draws it as a turn heading
  (`IsDiffWorkBeforeHeading` → `_BuildDiffHeading`).
- **Temp files** (the sixteenth ask's first change; the user's pick "Scratchpad = temp/"): a TEMPORARY file is named
  `temp/…` — on its card, its outline entry and its changed-back note — and the outline's **temp** button shows or hides
  every one of them.
  - **The names** (`TranscriptDiff.h` `DiffShownPath`, harness-tested): a file in a Claude Code session's SCRATCHPAD —
    `…/claude/<project>/<session id>/scratchpad/` (the project a hash or the folder spelled with dashes, the session id a
    GUID: `DiffScratchpadRestStart`, known by that shape, never by the name alone) — is `temp/` + its path inside the
    scratchpad, wherever the scratchpad lies and wherever the session works. Any other file is named by the MOST SPECIFIC
    folder that holds it: the session's folder (relative, as before) or a temp folder — %TEMP% and %TMP% as the process
    has them, each also in its long form (`TranscriptTurns.cpp` `DiffTempRoots`, read once; ⚠ never `GetTempPathW`, which
    answers %USERPROFILE% when neither is set), or any account's default `<drive>:\Users\<someone>\AppData\Local\Temp`
    (`DiffUserTempRootLength`: a session run under another account, a TEMP recorded in its 8.3 short form) — giving
    `temp/` + the path inside it. So a session working in its home folder still shows its %TEMP% files as `temp/…`, while
    a session working INSIDE %TEMP% (a probe, a test fixture) keeps its own files relative; a tie (it works in %TEMP%
    itself) is temporary. A session's other temp folders (`tasks`, where a background command's output goes) are plain
    %TEMP% files: `temp/claude/<project>/<session>/tasks/…`. A file of the session's own folder whose name would start
    with `temp/` (a project's own `temp` or `Temp` folder) is shown as `./temp/…`, so `temp/` marks a temporary file and
    nothing else (`IsDiffTempPath`, `kDiffTempPrefix`).
  - **Drawn:** the card's header shows "temp/" semibold in the accent blue (#9ecbff), then the rest of the name; the
    outline entry reads `temp/<name>`, or `temp/…/<name>` when it lies deeper (`DiffOutlineFileName`), "temp/" in the
    accent. Every outline file entry's tooltip adds the file's real path on its own line when the shown name is not the
    whole path; the card's tooltip already names it.
  - **The temp button**: the outline column's header is FIXED above its list — the words ("CHANGED FILES BY TURN", or
    why nothing is listed) and, at its right end, a "temp" toggle in the code font on a childless rounded face (the ↵
    toggle's tinted face while temporary files show; a hairline frame and dim words while hidden). Always in its place:
    while the view has no temporary file (a card or a changed-back note) — and before its render lands — it is DIMMED (a
    hairline frame, the faint inactive word, a click doing nothing, its tip saying there is none and what the remembered
    choice does where there are some; the seventeenth ask's "also other toggle icons please", §3p — it used to collapse).
    Lit, its tip names the count and says a click flips it for every window. OFF hides every temporary file's card and
    changed-back note (`_ItemShown`: they take no room and are
    never built; `LevelView::diffTempItems`, found off the UI thread by `_ScanDiffTempItems` — a note by its words,
    `DiffNoNetChangeNotePath` / `kDiffNoNetChangeTail`, one constant for the document and the overlay), every temporary
    file's outline entry and every turn entry whose files are all temporary (never lit then). The headings count what the
    page shows: each turn's temporary share (`DiffTempTally`: its temporary files once each and their lines) is taken off
    its "N files · +A −D", and a turn left with none reads like a turn that changed nothing. The outline opens with "N
    temp files hidden - the temp button shows them", and the status counts without them, then "· N temp files hidden".
    The flip keeps the reader's line in place (the fold toggles' `KeepTopThrough`); a reader INSIDE a temporary card
    that just went lands at what followed it.
  - **Remembered** like ↵ Wrap: `transcriptOverlayDiffShowTemp` (default ON) in settings.json, a freshest-disk RMW at each
    click, read at every open (a Diff view already built is brought up to it in place); both cog-Save preserve blocks keep
    it. Logs `[nav] transcript-diff-temp <sid8> shown|hidden (button, remembered)` (or `(remembered)` when an open
    followed another window's choice).
- **Each block is a GitHub-style card** (`_BuildDiffCard`, GitHub's dark palette): a header bar — a chevron, "+a −d",
  five diffstat squares (one per line up to five, else in proportion), the file, what the block is, and a **Viewed** box
  (GitHub's: ticked closes the card and dims its outline entry; for this open of the transcript only) — over the hunks:
  each hunk's "@@ … @@" row on a blue band, then its lines with the OLD and NEW line numbers, removed lines on red bands
  and added ones on green (a stronger tint under their numbers). A click on the header opens / closes the card. A card of
  more than 300 lines starts closed and builds its lines on its first open (GitHub's "large diffs are not rendered by
  default").
  - **Code WRAPS, no horizontal scroll bar** (the thirteenth ask, the same week: *"In transcript tabs, File diff areas
    must word wrap without horizontal scrollbar"*): a run of lines is ONE grid with a row per line — a numbers cell (the
    old number, the new number and the +/- mark in one monospace text, `DiffNumbersText`, padded to the card's digits
    so every line lines up) and a code cell that wraps at the card's edge (word boundaries first; a long token is broken
    when it must). A wrapped line's row grows to its visual lines, its continuation hangs under its own code, and its
    numbers stay level with its first visual line; every visual line is 19 DIPs (`LineStackingStrategy::BlockLineHeight`).
    The bands are childless Borders spanning a run's rows (`RowSpan`), so they follow the wrapped heights by themselves.
    Two text blocks and a row definition per line — never a grid per line (CLAUDE.md "Per-tab XAML is multiplied").
    The "@@" rows wrap too. With ↵ off the page measures everything at its full width, so a long line is cut at the
    right edge like every other line — still no scroll bar.
  - The code cells are selectable (a line copies as code, without its numbers or mark); a selection stays inside one
    line. A line longer than 2,000 characters is drawn cut with an ellipsis, and any character a text block would break
    a line at is drawn as its control picture (␍, ␤, …).
- **Expand** (the pick "The file as it is now"): an expand row above each hunk (where lines lie above it) and one below
  the last. A click reads the file from disk NOW (off the UI thread, once per file per open: `_LoadDiffFileAsync`, ≤ 32 MB,
  UTF-8 or the ANSI code page), finds the hunk's new side in it by its text (`LocateHunkNewSide`: of several places, the
  one nearest the hunk's own number) and reveals up to 20 lines — upwards from the hunk; a gap between two hunks of at
  most 40 lines opens whole (GitHub's way) — numbered from the hunk's own numbers. It never reveals more than the hunks'
  numbers say lay there (a later turn's inserted lines never push a number below 1 or past the gap). Revealed lines carry
  a **yellow left edge** and the card gains a legend: "Lines with a yellow edge are read from the file as it is now - a
  later turn may have changed them since this turn." A row's label counts what it can still show ("Show the 12 lines
  hidden here", "Show 20 more lines above", "Show the last 4 lines", all "(from the file now)"); a row with nothing left
  goes, and its two sides meet. A hunk the file no longer holds says "These lines are no longer in the file - it changed
  after this turn"; a file that cannot be read (moved, deleted, locked, too big) says so. An unnumbered card has no
  expand rows and says why. The arithmetic is `TranscriptDiff.h`'s (`DiffRemainingAbove`, `DiffRemainingBelow`,
  `DiffExpandTake`, `DiffExpandLabel`), harness-tested.
- **The outline** (the pick "Outline + long page"): a column left of the page (240 DIPs until dragged: *Scroll sync*
  below) under a fixed header ("CHANGED FILES BY TURN", the temp button, *Temp files* above, and the sync button) — per
  turn that changed files "Turn 4 · <its message's first line>" and under it each file's NAME with its "+a −d" (the shown
  name and the real path in its tooltip). A click on a turn scrolls its heading to the top of the page, on a file its
  card — at once, built or not: the virtualized page jumps to the item (known from the render, `TranscriptItemModel::turns`
  / `cards`), builds it there and corrects to its measured place. The entry of the turn that DOMINATES the screen is lit
  (the accent at ~18 %) as the page scrolls, and the outline glides to keep it a third of the way down (*Scroll sync*); a
  turn with no change has no entry, so nothing is lit while the reader is in one. Computed off the UI thread with the
  parse (`_ScanDiffOutline`); at most 3,000 entries.
- **Scroll sync** (the sixteenth ask's second change; the user's picks "Most of the screen", "Glide to the top third",
  "Outline header, right", "Page drives the outline", with the note *"The vertical line splitting between left and right
  size should be resizable with drag and drop"*):
  - **Which turn is lit:** the one that covers the MOST of the page's viewport (`_DominantDiffTurn` → `TranscriptDiff.h`
    `DiffDominantTurn`, harness-tested). Each turn spans from its heading to the next one's (the "Work before the first
    prompt" heading counts as a turn: its entry lights too); the spans come from the virtualized list's tree
    (`AgentVirtualItems::ItemOffset`: measured where built, estimated elsewhere), the ones on screen found by a binary
    search of the turns' tops, so a long session costs a few tree reads per frame. The gentle threshold: the lit turn keeps
    the light while it is on screen and the best one covers less than 15 % of the viewport more than it
    (`kDiffDominanceMargin`); a turn that left the screen hands over at once. A short turn passing through never steals the
    light; a long turn keeps it while it is read. What comes before the first turn (the Session chain list) competes as a
    turn without an entry, so nothing is lit while it fills the screen.
  - **How the outline follows:** each change of the lit entry glides it to the outline's top third
    (`DiffOutlineTopThirdOffset`, the ScrollViewer's own animated `ChangeView`: a short smooth scroll; `_GlideDiffOutlineTo`).
    Only the page drives: scrolling the outline moves only the outline (browse the list without losing your place), and a
    click on an entry still jumps the page.
  - **The sync button**, right of temp in the outline's header: the Segoe Fluent Sync glyph on a childless rounded face,
    tinted while ON (the default: "checked by default"). OFF: the entry is still lit, but the outline stays where the
    reader leaves it; turning it ON glides at once. Remembered for every window: `transcriptOverlayDiffSyncOutline`. While
    the outline shows no turn to follow (no turn changed a file, the temp button hides every entry, or nothing has rendered
    yet: `_DiffOutlineFollowable`) it is DIMMED in place like temp — a click does nothing, its tip says so (§3p).
  - **The splitter:** the hairline between the outline and the page is draggable — a near-invisible 9 DIP strip over it
    (one DIP over the outline, the rest over the page's empty left padding, so it never covers the outline's scroll bar),
    the resize cursor while hovered or dragged (through the thread's CoreWindow, as the Agent Manager page's splitters do)
    and the hairline lit in the accent. A drag sets the outline's width 1:1 with the pointer (`ClampDiffOutlineWidth`: at
    least 150 DIPs, at most 60 % of the body; a narrower window re-clamps it one tick after the frame's resize); the
    release remembers it for every window (`transcriptOverlayDiffOutlineWidth`, 0 = never dragged = 240); a double-click
    puts 240 back.
  - Logs: `[nav] transcript-diff-sync <sid8> on|off (button, remembered)`, `[nav] transcript-diff-outline-width <sid8> <N>
    (dragged, remembered)` / `default (double-click, remembered)`.
- **Status**: "23 turns · 9 with changes · 14 files · +412 −87 · rendered in X" (files counted once each by path); with
  temporary files hidden, the same counts without them, then "· 2 temp files hidden".
- **Not on Diff**: the box row, Expand all (nothing folds). A Codex session has no Claude Code edit record: the tab says so.
- Logs: the render's `[transcript] <sid8> show diff: chars=… blocks=… (23 turns · …) rendered in …` and each file read
  `[transcript] <sid8> diff expand read N lines path=…` (or `nothing (the file cannot be read)`), and each flip of the temp
  button `[nav] transcript-diff-temp …`. Card clicks, Viewed and the outline are unlogged view actions; their failures are
  `[exc]` lines (`AgentTranscriptOverlay diff …`).

### 3m. F4 — the focused tab's transcript

The fourteenth ask (§1): a key for the tab menu's Show Transcript. F4, after F2's rename and F3's note
([SESSION_NOTES.md](SESSION_NOTES.md) §3b), whose recipe it follows.

- **The action.** A no-argument Windows Terminal action, **`agentShowSessionTranscript`** (ShortcutAction
  `AgentShowSessionTranscript`, command id `Agentmaster.ShowSessionTranscript`), bound to **`f4`** in `defaults.json` right
  after F3's line. Its name in the command palette and the settings UI is "Show session transcript"
  (`AgentShowSessionTranscriptCommandKey`, en-US only). Registered like `agentOpenSessionNote`: `AllShortcutActions.h`,
  `ActionAndArgs.cpp` (`AgentShowSessionTranscriptKey`), `ActionMap.cpp` (the name), the resw, `defaults.json`; the
  dispatcher's event and the `_HandleAgentShowSessionTranscript` declaration come from the X-macros. ⚠ The ShortcutAction
  enum is an IDL type: the first build after it must be PURGED. Windows Terminal binds no F4 (only `alt+f4`, the window's
  close), so the key takes nothing it ships (the rule of 2026-09-25).
- **A toggle** (`TerminalPage::_HandleAgentShowSessionTranscript`, `TerminalPage.AgentTranscript.cpp`):
  - The view is CLOSED: on a tab that hosts a managed session (Claude or Codex — `_ClaudeSessionForTab`, the tab menu's
    own lookup), the view opens on that session exactly as the menu item opens it (`_ShowTranscriptOverlayForSession`,
    one dispatcher tick later, at the tab last picked) and the key is handled. Anywhere else the action is NOT handled
    and the key goes on: a shell tab keeps its own F4 (cmd.exe asks for a character to delete up to), a claude not yet
    bound to its tab gets the key, and on the Agent Manager page (no tab is focused there) a focused ComboBox opens its
    list.
  - The view is OPEN: F4 closes it — whatever conversation it shows (a menu may have opened it on another session) — and
    the keyboard goes back to the focused tab (`_FocusCurrentTab`). Closing on the key-DOWN is safe, unlike Esc or Enter:
    F4 makes no character, so nothing of the keystroke follows the keyboard into claude.
- **Where the key is seen.** With the view closed, through Windows Terminal's own key-binding paths: the terminal's
  (`TermControl`), the tab row's (a focused tab header acts on the key's release, Windows Terminal's `TabRow`
  `KeyUp` wiring), the Agent Manager page root's, and the command palette. With the view OPEN every key lands in its
  card, which hands none to the app, so the window's tunneling handler on Root, `_ManagerPaneNavPreviewKeyDown`, takes
  the action there (beside Esc and the tab-switching chords) — only while the view is open, so the page's ComboBoxes
  keep their F4. The `+` button keeps its own F4 (its PreviewKeyDown opens the launcher, TAB_STRIP.md).
- **A held key.** A held key repeats its key-down. Both halves of the toggle take only the first press: while the view
  is open, the tunneling handler swallows the key's repeats (`KeyStatus().WasKeyDown`), so a long press that OPENED it
  does not close it again; and a press that CLOSED it latches its key (`TerminalPage::_transcriptKeyRepeatLatchVk`): its
  repeats are swallowed at the top of the same handler, before the terminal under the closed view could take one as a
  new press and open the view again. Any other key-down, a fresh press of F4 included (its first key-down is no
  repeat), clears the latch, so it never eats a real press.
- **The tab menu says it**: "Show Transcript (F4)" (`kShowTranscriptTabMenuLabel`, `AgentCopyActions.h`), as "Rename tab
  (F2)" and "Set Note… (F3)" name their keys in the same menu. The other menus keep "Show Transcript": F4 would not act
  on a board card's, a tree row's, a side-panel card's or a summary panel's session.
- **Logs.** `[nav] transcript-show <sid8> (from agentShowSessionTranscript)` and `[nav] transcript-close <sid8>
  (agentShowSessionTranscript)`; a failure is an `[exc]` line (`_HandleAgentShowSessionTranscript`). The reason names
  the action, not the key: the user may rebind it or run it from the palette.

### 3n. Full screen — the whole monitor, like F11

The fifteenth ask (§1, with the user's four picks): a button that puts the transcript over the entire screen the window
is on, "like fullscreen does".

- **The button**: **⛶** right before ✕ (Segoe Fluent's FullScreen, `\xE740`; tip "Full screen (F11): …"); while full
  screen it is **BackToWindow** (`\xE73F`, "Leave full screen (F11): …") and ✕'s tip says that Esc steps back first. An
  icon button like Copy / Refresh: its state is its glyph, not a tinted face (`AgentTranscriptOverlay::_UpdateFullScreenButton`).
- **The view** (`_ApplyFullScreenLayout`): the card spans every cell of the host's 3×3 grid instead of the middle one —
  square corners, no border — so it covers the backdrop (in full screen there is no "outside" to click). Layout alone: the
  window's own switch to full screen a tick later, and every resize, re-lay it out.
- **The window** (`TerminalPage::_SetTranscriptWindowFullscreen` → `_ApplyTranscriptWindowFullscreen`): the overlay
  reports every change of its view (`SetFullScreenHandler`, calls in pairs), and the page makes the window follow in ONE
  coalesced dispatcher tick — never in the caller's frame, which can be an input handler or `Close` from a tab switch's
  `SelectionChanged`. Taking it: the window's record geometry is captured first, then `SetFullscreen(true)` — F11's own
  path, which hides the tab row and has the window take its monitor. Giving it back: `SetFullscreen(false)` (the window
  returns exactly as it was, windowed or maximized), only when the transcript made it full screen. A window the user had
  made full screen first (F11) is left full screen afterwards.
- **The window record** (PERSISTENCE.md): while the transcript holds the window, `_CaptureWindowRecord` saves the geometry
  captured before (`_TranscriptHoldsWindowFullscreen`), so an autosave, a quit or a crash mid-read never brings the window
  back full screen or at the monitor's size.
- **Remembered, like ↵ Wrap**: `AppSettings::transcriptOverlayFullScreen` (default false), a freshest-disk RMW by the
  overlay (`_RememberFullScreen`; both cog-Save preserve blocks keep it), read on every FRESH open (`Show` with the
  overlay closed — a retarget or a level switch keeps the view it has), before the host shows, so the card never flashes
  at 94% × 84% first. **Only the ⛶ button and F11 write it**: Esc's step back, a close (✕, F4, a tab switch, the Agent
  Manager page) and a failed open leave the choice as it was — with it on, every open (F4, a menu, any window) takes the
  monitor until the button or F11 turns it off.
- **Keys** (both Esc paths — the card's `KeyDown` and the page's tunneling `_ManagerPaneNavPreviewKeyDown` — keep one
  order): an open (i) guide closes first; then, in full screen, Esc steps back to the card (`LeaveFullScreen`; the window
  is given back); then Esc closes. **F11** — Windows Terminal's `toggleFullscreen`, F11 and alt+enter by default — flips
  the transcript's full screen while it is open (`_ToggleTranscriptFullScreen`), taken in the tunneling handler and never
  dispatched (the action's own handler would make the window full screen behind a 94% × 84% card); a held key's repeats
  are swallowed. With the transcript closed the key keeps its own meaning. **F4** closes from either view (§3m), and
  every close gives the window back.
- **Logs**: `[nav] transcript-fullscreen <sid8> on (button, remembered)` / `on (remembered)` (a fresh open) / `off (esc)`
  / `off (close)` / `on (toggleFullscreen, remembered)`; the page's `[nav] transcript-fullscreen window full screen`,
  `… window restored` and `… window was already full screen (left as it is)`. Failures are `[exc]` lines
  (`AgentTranscriptOverlay full screen layout` / `… full screen handler` / `… full screen button` / `… remembered full
  screen` / `… remember full screen`, `_SetTranscriptWindowFullscreen`, `_ApplyTranscriptWindowFullscreen[ geometry]`).

### 3o. Code highlighting

The sixteenth ask's fourth change (§1, with the user's three picks): "I want the code styled and highlighted, get one that
supports many many languages" — highlight.js (192 languages) run by QuickJS-ng on a thread of its own, JetBrains Rider
Dark by default with other themes to pick, on the Diff cards and every code block.

- **What is colored.** Every fenced CODE BLOCK in every tab — its language from the fence's first word
  (`CodeFenceLanguage`: lower case, `{.python}` braces dropped, `c++` / `c#` spelled as highlight.js knows them; "text",
  "plain", "plaintext", "txt", "output", "console" and "log" ask for plain text and are never colored). A fence that names
  no language is GUESSED (highlight.js's `highlightAuto` over 25 common languages, the glue's `GUESS_SUBSET`) only between
  40 and 6,000 characters and up to 120 lines (`CodeGuessable`), and a guess counts only at a relevance of 5 or more — a
  two-word block guesses wrong and a 10-line guess costs ~150 ms. Every DIFF CARD's rows — the language of its file
  (`CodeLanguageForPath`: the file on disk, else the name the card shows; mapped where highlight.js knows the language by
  another name — `.h` C++, `.xaml` and every MSBuild / manifest file XML, `.ps1` PowerShell, `.bat` batch, `.toml` INI —,
  special names: Dockerfile, makefiles, CMakeLists.txt). A file of unknown kind or plain text (`.txt`, `.log`, `.csv`,
  `.lock`, …) stays plain and is never guessed. Past 120,000 characters a text is drawn plain (`kCodeHighlightMaxChars`).
- **A hunk is highlighted by SIDE, whole** (`DiffHunkSideText`): its context and added rows as the new side, its context and
  removed rows as the old side, so a string or a comment spanning rows is colored as one; a context or added row then
  wears the new side's colors, a removed row the old side's. The side is answered PER LINE (`CodeJob::splitLines`: the
  highlighter thread cuts it, `SplitCodeRunsByLine`) and which row each line is was recorded with the job
  (`DiffCard::sideRows`, the render's pool thread), so the UI thread only moves vectors. Lines revealed by **Expand**
  (§3l) come from the file as it is now: the whole file is highlighted once per read, answered per line
  (`_SubmitFileHighlight`), and the revealed lines of every built card of that file are recolored in place.
- **The thread** (`AgentMaster/CodeHighlighter.{h,cpp}`; the user's *"run in a separate thread, dont get the ui thread
  stuck"*): ONE thread of its own, started by the first batch — an 8 MB stack reservation (QuickJS's JS stack limit is
  half of it), below-normal priority, "Agentmaster code highlighter" in a debugger. It loads the script once
  (`CodeHighlightBundle.h`: ~0.13–0.21 s measured), takes the NEWEST batch first (the view the reader just opened), and
  answers in CHUNKS (24 results, or 60 ms after the last chunk) that the overlay posts to its UI thread at low priority;
  after 5 idle minutes it ends, freeing the engine (~11 MB). One job is stopped after 4 s (QuickJS's interrupt handler: a
  pathological regular expression), the engine's heap is capped at 256 MB, and a batch whose view went (a box click's
  reset, a Refresh, a close, another conversation) is cancelled through its flag — between jobs and inside one. Nothing
  waits for it: a failure (a script that does not load, a job stopped) leaves that code plain.
- **On the UI thread** (`AgentTranscriptOverlay`): a view's jobs are collected off the UI thread with its items
  (`_CollectCodeJobs`, the render's pool thread) and submitted when its render lands (`_SubmitCodeHighlights`) — in
  document order, since a view opens at its top, rotated to start at the reader's turn when a box click re-rendered it.
  The page shows its code plain at once, in the theme's text color; each chunk's runs go into the model
  (`DiffCard::rowRuns`, `LevelView::codeRuns`, kept across the virtualized list's releases) and land IN PLACE on the code
  text blocks that are built (`LevelView::codeTexts`, `DiffCard::rowCode` / `revealedCode`, kept while their item is
  built): the same characters, swapped for colored runs (`_SetCodeBlockText`, `_RecolorCardRows`,
  `_RecolorRevealedCode`). Nothing is released, rebuilt or re-anchored, and no height changes (the code is monospace: a
  bold or italic style keeps the widths), so the reader's line never moves — on a hidden tab too (no layout is read); an
  item not built takes its colors at its build. The user's pick when asked how loaded the UI thread was ("Recolor in
  place", over "One rebuild per screen" and leaving the first version's 2–4 rebuilds of the visible items after an open;
  each option drawn as the first second's timeline): the UI thread's share of a screen's colors is estimated at 5–20 ms
  once, against 2–4 rebuilds of 20–70 ms (estimates from the comptree probe's cost per text block, TRANSCRIPT_PERF.md,
  not measurements).
- **The runs**: highlight.js answers with its HTML (`<span class="hljs-keyword">def</span> …`); `ParseHighlightHtml`
  (pure, `AgentMaster/CodeHighlight.h`) turns it into the text and its runs — UTF-16 offsets, each run's scope and the
  scope of the span around it — and refuses anything else (the code is then plain). A run's look is resolved as CSS would
  (`ResolveCodeStyle`): its scope, else its base ("hljs-title function_" is also `.hljs-title`), else the enclosing span's
  scope and its base, else the theme's text. The code's TextBlock gets one XAML `Run` per run; a brush per look (scope ×
  enclosing scope) is made once and shared (`_codeLooks`), with bold, italic or underline where the theme says.
- **Themes** (`AgentMaster/CodeHighlightThemes.h`, generated): **JetBrains Rider Dark** (the default, the user's pick;
  hand-made from Rider's dark scheme), GitHub Dark, VS Code Dark+ (hand-made), One Dark, Monokai, Dracula, Nord and Tokyo
  Night (parsed from highlight.js's own CSS). The header's **palette button** (Segoe Fluent's Color, `\xE790`, before ↵)
  opens a menu of them, the current one ticked (`_FillCodeThemeMenu`, filled at each open); a pick recolors the built code
  of the tab on screen in place at once, and every hidden tab's at its next showing (`_SetCodeTheme`, `_SyncCodeTheme`,
  `_RecolorRealizedCode`; `LevelView::codeTheme` says which theme a view's built code wears). **Remembered for every window**:
  `AppSettings::transcriptOverlayCodeTheme` (an id, default `rider-dark`), a freshest-disk RMW by the overlay
  (`_RememberCodeTheme`; both cog-Save preserve blocks keep it), read on every open; an id this build does not know (a
  newer build's theme, a hand edit) draws in the default and stays on disk.
- **The script** (`AgentMaster/CodeHighlightBundle.h`, generated, 1.2 MB): a console stub, highlight.js 11.11.1's core,
  all 192 of its languages and Agentmaster's glue `__amHighlight(code, language, guess)` → `"<language>\n<HTML>"` or null,
  as string pieces under MSVC's literal limits. `python tools/code-highlight/code_highlight.py gen` writes both generated
  headers from the pinned release (its tarball's SHA-256 checked; the cache is `obj/code-highlight`), `check` regenerates
  in memory and fails on a difference, and the m5 harness checks the script's size and SHA-256 (`TestCodeHighlight`).
  ⚠ Change the generator, never the headers; a new scope goes LAST in `CodeScope` and in the generator's `SCOPES`.
- **The engine**: QuickJS-ng 0.11.0 from vcpkg (`quickjs-ng`, the manifest's "terminal" feature, a static library like
  cmark and SQLite, auto-linked into TerminalApp.dll). Licenses: highlight.js BSD-3-Clause and QuickJS-ng MIT, in
  `NOTICE.md` and `THIRD-PARTY-NOTICES.txt`.
- **Measured** (a scratch probe over the real bundle, before the overlay's code): a 300-line Python file 75 ms, C++ 67 ms,
  C# 58 ms, TypeScript 237 ms; a 10-line guess ~146 ms; the engine ~10.6 MB.
- **Logs** (hooks.log): `[code-highlight] highlight.js 11.11.1 loaded: 192 languages in N ms` once per thread start, or
  `… could not be loaded: <why> - code stays plain until the highlighter restarts`; a line per big or slow batch
  (`[code-highlight] transcript <sid8> <view>: N texts, M highlighted[, K stopped (deadline / memory)] in X ms`: 50 texts
  or more, 2 s or more, or any stopped job); `[nav] transcript-code-theme <sid8> <id> (menu, remembered)` / `(remembered)`.
  Failures are `[exc]` lines (`AgentTranscriptOverlay code highlight submit` / `… apply`, `… file highlight submit` /
  `… apply`, `… code theme` / `… sync code theme` / `… code theme menu`, `… remembered code theme` / `… remember code
  theme`; the thread's `code highlight deliver` / `… batch` / `… thread`, `SubmitCodeBatch`).

### 3p. The chain button — the whole chain, or this session alone

The seventeenth ask (§1, with the user's four picks): "a chain icon on top right that checked by default. If unchecked then
we only show the current session's transcript (although we do maintain original turn numbers and others)".

    🎨 ⛓ ↵ ⧉ ↻ ⛶ ✕                       (⛓ checked: the whole chain - today's view)

    ## Session 3 of 3 · `a4a4a4a4` · forked from session 2 on Jan 10 12:00 · this session      (⛓ unchecked)
    ### Turn 5 · Jan 10 12:05 → last reply Jan 10 12:05
    …

- **The button**: **⛓** (Segoe Fluent's Link, `\xE71B`) LEFT of ↵ Wrap — the two view toggles side by side (the pick "Left
  of ↵ Wrap") — built exactly like ↵ (a face inside the content carrying the padding, click-through glyph and face), so the
  two are one size: **checked** (the default, "checked by default") = ↵'s tinted face and a bright glyph; **unchecked** = no
  face, a dim glyph. Its tip and screen-reader name say which, how many sessions an unchecked button hides, and that the
  choice is every window's (`ChainButtonTip`, `_UpdateChainButton`).
- **Checked**: every tab as before — the Session chain list (§3d) and each session under its own heading, numbered as one
  conversation. Byte for byte the text it was before the button existed (the default selection).
- **Unchecked** (the pick "This session's heading"): every tab — the five levels, the three box tabs, the Diff tab — shows the
  CURRENT session alone: its own "## Session N of M · … · this session" heading on top (the heading the checked view already
  draws above that part, so the view reads as everything above this heading folded away), then its turns, each keeping its
  number in the whole conversation ("Turn 5", never "Turn 1"). The chain list goes, and so do the earlier sessions' turns and
  headings and the notes before the first turn (they belong to the conversation's first entry); the notes after the last
  turn stay. The status adds "· 2 earlier sessions hidden" (like the Diff tab's "· 2 temp files hidden"); the header's Copy
  copies what the tab shows (the Copy ▸ Transcript menus keep the whole chain).
- **Which turns are the current session's** (`TranscriptTurns.cpp` `InCurrentSession`): the turns that BEGAN in it — the
  merged chain's line origins (`Turn::origin`, a line's session = the file its uuid first appears in), the rule the checked
  view's headings follow — plus a turn it CONTINUED: a fork made mid-turn whose claude went on with the turn its parent had
  started writes assistant lines into it (`Turn::lastWorkOrigin`, recorded by the parse, printed by nothing). That turn is
  shown whole, under the current session's heading (the checked view heads it with the parent's). A fork that did not go on
  writes no assistant line into its parent's last turn (Claude Code's resume filler is skipped as synthetic), so its view
  starts at its own first prompt. A transcript that continues nothing — or a lone session whose plan parent's transcript is
  gone — is one session: everything shows (that lone session loses only its chain list).
- **Mechanics**: `TranscriptTurns.h` `TurnsSelection::currentSessionOnly` (the CLI's selection struct, CLI.md §5a — it says
  WHICH turns print; Agentmaster's, not the port's), honored by `Renderer::Document` and by the Diff tab's `DiffDocument`
  alike (one pick rule; with a count or a turn number too, both must pass and the heading goes); `TurnsRenderFacts` reports
  the conversation's chain whatever was printed (`chainSessions`, `chained`). The overlay passes the selection to
  `RenderTranscriptTurnsLoaded` / `RenderTranscriptDiffLoaded` (new parameters; their defaults keep every other caller's text)
  and reads the facts back (`LevelRender::chainKnown` / `chained` / `chainSessions`): `_StartLoad` takes the button's state
  when a render starts, as it takes a box tab's ticks.
- **A click** (`_ToggleShowChain` → `_SetShowChain` → `_RerenderForChain`) re-renders every tab that has a render — from the
  open's one load (§4, P5), so it costs renders, never a new parse — and keeps each reader on the turn they were on: the turn
  at the top of each view becomes its pending turn jump (the box click's mechanism, §3j), so the new render scrolls to that
  turn, or to the first one it has after it (unchecking while reading session 1 lands on this session's first turn). The view
  on screen renders at once, the others when they are shown; keyboard focus stays on the button.
- **No chain: dimmed** (the pick "Dimmed"): until a render of the open lands, the button shows the remembered state; once the
  render says the conversation continues no earlier session (and from the start for a Codex session), the button stays in
  place DIMMED — no face, a faint glyph (`_inactiveBrush`, #555) whatever the remembered state — a click does nothing (not
  even the remembered choice moves), and its tip says this session continues no earlier one. A Refresh may light it: a fork's
  first message gives it a transcript of its own, chained to its source (`_chainKnown` follows the latest render).
- **Dimmed, the other toggles too** (*"also other toggle icons please"*; the user ticked these two): the Diff outline's
  **temp** button no longer collapses on a page without a temporary file, and its **sync** button no longer looks lit when the
  outline lists no turn — both stay in place DIMMED, the click doing nothing, the tip saying why and what the remembered
  choice does elsewhere (§3l). Expand all / Collapse all keeps disappearing on a tab that folds nothing (not ticked).
- **Remembered** (the pick "Remembered, like ↵ Wrap"): `AppSettings::transcriptOverlayShowChain` (default true), a
  freshest-disk RMW by the overlay (`_RememberShowChain`; both cog-Save preserve blocks keep it), read on every open
  (`_RememberedShowChain`) before a render starts; an overlay already open on the same conversation renders again when the
  choice changed in another window.
- **An empty view**: when the current session alone prints nothing on a tab (it has no turn of its own yet, or the tab's
  side leaves its turns empty), the tab says "Nothing to show from this session alone on this tab (N earlier sessions
  hidden). The chain button, left of ↵, shows the whole chain."
- **Logs**: `[nav] transcript-chain <sid8> shown|this session only (button, remembered)` (or `(remembered)` when an open
  followed another window's choice); a render of the current session alone names it in its `[transcript] … show <view>
  this-session-only (N earlier sessions hidden): …` line. Failures are `[exc]` lines (`AgentTranscriptOverlay chain button` /
  `… chain button (open)` / `… chain button (render)` / `… chain re-render` / `… chain re-render view` / `… chain log` /
  `… remembered chain` / `… remember chain` / `… diff outline followable`).
- **Checked** (2026-12-07, no app build): the m5 harness's `TestTranscriptTurnsCurrentSession` — all 11 reference fixtures at
  the 5 levels against their goldens (a chained golden alone = its text from its last session heading on; a lone session
  whose plan parent is gone = its golden without the chain list; any other = the golden itself), the loaded and file renders
  equal with their facts, the Diff document the same way, the composition with a count and a turn number, and a synthetic
  fork made mid-turn (its continued Turn 2 under its own heading, Turn 1 out): 127 cases, 0 failed, the suite's baseline
  otherwise. The changed app units pass a `/Zs` compile under the app's own flags, with a planted negative control failing
  at its line.

## 4. Rendering

1. **Off the UI thread** (`AgentTranscriptOverlay::_LoadLevelAsync`, holding only a weak reference): the
   level's text is exactly what **Copy ▸ Transcript ▸ <level>** copies — `RenderTranscriptTurnsFile` for a
   Claude transcript (local time; for a fork with no messages yet, its source's transcript under the §3e
   note), and for a Codex rollout `ReadConversationFollowupText` (Minimal /
   Compact) or `ReadConversationText` (Default / Full / Max). A box tab (§3j) is the same turns view under
   the options its boxes and its side make (`TranscriptViewOptions`, taken on the UI thread when the render
   starts); the Diff tab (§3l) is `RenderTranscriptDiffFile`'s own document, whose outline and status words
   are read off its parsed blocks here too (`_ScanDiffOutline`). **One parse per open** (TRANSCRIPT_PERF.md P5): the
   open's first render reads and parses the transcript, its chain followed (`LoadTranscriptForRender`), and every
   later view of the open renders from that same load (`RenderTranscriptTurnsLoaded` / `RenderTranscriptDiffLoaded`,
   byte for byte the file renders' text), so another tab of a ~500 MB session costs its own render instead of another
   10–13 s parse. The load is checked against the file each time (its path, size and last write time, read before the
   load): another file (a fork's first message) or a file that changed (a live session wrote more) is loaded again, so
   no view is older than it would have been without the load. Views rendered at the same time make one load (the
   others wait for it). The load is dropped — on a pool thread, never the UI thread — at the close, ↻ Refresh and a
   new conversation (`_DropTranscriptLoad`). Then `ParseMarkdownBlocks`
   (`AgentMaster/MarkdownBlocks.{h,cpp}`, cmark) flattens it into render blocks, `MdFindToolAreas`
   marks the tool-call lists to fold (§3b; wherever the full call lines show), and `MdFindSessionChain` finds the Session chain list and the
   session headings its links point to (§3d). Then `BuildTranscriptItems` (`AgentMaster/TranscriptItems.h`) turns the
   blocks into ITEMS — the units the view builds and releases, each carrying what the old sequential build carried
   from block to block (its quote bar's speaker, its fold, its chain row, its turn and session numbers, the Diff tab's
   card / Bash row / heading forms) and its SHAPE for a height estimate — and on the Diff tab `_PrepareDiffCards` parses
   every card's diff into its model.
2. **On the UI thread, VIRTUALIZED** (`AgentVirtualItems.h`; TRANSCRIPT_PERF.md P1 + P3): each view is a list whose
   items near the viewport have elements, between a spacer above and one below standing for the rest — every item's
   height kept in a Fenwick tree (`AgentMaster/TranscriptVirtualList.h`), MEASURED once it was laid out, ESTIMATED
   until then (`EstimateTranscriptItemHeight`). A tick (`_Pump`, a low-priority dispatcher item; only the CURRENT
   level ticks) plans which items the viewport needs (the side panel's NEAR / FAR margins, in DIPs), releases the rest
   and builds the missing ones nearest the viewport first — the screen first, the margins after — until ~12 ms or 400
   work units are spent (a diff card counts its lines; every item is measured inside its tick, so the budget pays for
   its text layout too). Scrolling builds what comes into view and releases what leaves it; XAML's own scroll anchoring
   (`CanBeScrollAnchor` on every built item, the anchor point at the top edge) keeps the reader's line in place through
   every height correction, in the same layout pass. A jump (a chain link, an outline entry, a box click's kept turn)
   goes by the estimates, then corrects to its target's measured place. A view of any size costs a few screens of
   elements — on screen, in memory, at its close — and a UI Automation walk over the window meets a few screens of
   items, never the 22,231-block flat list that froze every window for 40+ minutes on 2026-11-07 (UI_THREAD.md §16).
   A Diff card's model (open, Viewed, what Expand revealed) survives its XAML being released and rebuilt.
3. **Caps** (a pathological session degrades to "the view stops here", never a stall): 8 M characters
   parsed, 25,000 blocks, 150,000 characters per block (a huge written file). A closing note says
   when the view was cut; **Copy always copies the whole level**.

Measured inputs (this machine, 2026-10-03, the Python reference): the largest session (29.5 MB transcript)
renders to 345 KB / 3.7 k lines at Default and 1.5 MB / 22.6 k lines / 619 code blocks at Max. Sessions have grown since:
2026-12-04 this PC held transcripts of 481–496 MB (150–200 turns, 4,000–8,000 recorded edits); what each step costs on
them, timed and profiled in the app, is [TRANSCRIPT_PERF.md](TRANSCRIPT_PERF.md).

### Markdown → XAML rules (`MarkdownBlocks.h` + `_BuildBlockElement`)

- **Flat blocks, full context**: each block carries its quotes and list items outermost-first, with ids.
  The gap above a block goes INSIDE the containers it shares with the block above, so a quote's bar runs
  unbroken through the gap between two paragraphs of one quote, and a new quote starts below the gap.
- **Quotes** draw a 3 px bar. The outermost bar takes the current **speaker's** color, set by the last
  speaker label: `**❯ User**` blue, `**● Claude**` orange, `**✉ name**` purple; a heading (a new turn)
  resets it. The label line itself is tinted the same way; lines folded under it (the Full / Max stats
  line) are dimmed. A paragraph that is entirely italic (notes, stats) is dimmed.
- **Lists**: a marker column whose width fits the list's widest marker, so wrapped and continuation text
  hangs aligned. Bullets •, ◦, ▪ by depth; **ordered lists keep their numbers**. Tight lists are packed.
- **Code blocks**: a dark rounded panel, monospace, wrapping while line wrap is ON (§3c), selectable.
- **Tables** (GitHub-style pipe tables, §3i): a framed grid, the header bold on a lighter band, rows striped,
  cells selectable with their inline styles and alignment; star columns weighted by natural width, capped at
  their sum, shrinking and wrapping in a narrow view.
- **Raw HTML is kept as text** (inline: plain; block: monospace dim) — `List<int>` or a quoted
  `<system-reminder>` would otherwise vanish.
- **Soft line breaks are real line breaks** (a prompt typed on three lines shows as three lines), kept as
  `\n` inside one Run — a 10,000-line pasted log is one Run, not 20,000 inline objects.
- **Links**: only `http(s)://` become clickable Hyperlinks; any other scheme renders link-colored text.
- **Images are never fetched**: `[image: alt]`, linked to the URL.
- Every text block is selectable with the WT `TextMenuFlyout` (Copy / Select All) — never the per-thread
  default text flyout (GH#18599); the touch selection flyout is off. Selection does not span blocks.

## 5. Closing

| Trigger | Where |
|---|---|
| Click on the backdrop (outside the card) | the backdrop's `PointerPressed` (a sibling of the card, so presses inside never reach it); the close is deferred one tick (no tree mutation inside a pointer handler) |
| Esc | the card's `KeyDown`, AND page-wide in `TerminalPage::_ManagerPaneNavPreviewKeyDown` (tunneling, on Root) — an Esc must never fall through to a terminal behind the overlay, where it would interrupt claude's turn. An open command palette / suggestions box keeps its own Esc. An open level guide (§3f) closes first, on either path; in full screen (§3n) Esc then steps back to the card (not a close); the next Esc closes the overlay |
| ✕ | the header button |
| F4 (the key that opens it, `agentShowSessionTranscript`, §3m) | `TerminalPage::_ManagerPaneNavPreviewKeyDown` (tunneling, on Root) dispatches the action while the view is open → `_HandleAgentShowSessionTranscript` → `_CloseTranscriptOverlay`; on the key-down (F4 makes no character); a held key's repeats are swallowed on both sides of the toggle |
| Any tab switch, close successor, Agent Manager page shown / left | `_ApplyAgentTabSelection` → `_CloseTranscriptOverlay` |
| Tab move (moveTab action, Move to start/end, a drag's commit) | `_TryMoveTab` — explicit, because moving the already-selected tab raises no SelectionChanged |
| Tab drag starts | `_TabReorderActivate`; a tab leaving the window: `_sendDraggedTabToWindow` |

**Full screen** (§3n): every close — any row above — also gives the window back from the transcript's full screen (one
dispatcher tick later, the page's `_ApplyTranscriptWindowFullscreen`), and lays the hidden card out as the card again;
in full screen there is no backdrop left to click.

**Focus**: while open the card refuses a focus move to anything else under the page's Root
(`LosingFocus` → `TryCancel`) — a Manager refresh re-focusing a card or a terminal grabbing focus would
otherwise let keystrokes reach a session hidden behind the overlay. Popups (the text context menu) and
leaving the window are allowed. Because the guard also refuses the focus move a closing tab switch makes,
every close hands focus back through `_FocusCurrentTab(true)` (the focused tab, or the Manager page).

## 6. Logging

- `[nav] transcript-show <sid8> [codex] (from <menu>)` — `tab menu`, `session menu`, `tab badge`,
  `side panel summary`, `agentShowSessionTranscript` (F4 or the command palette, §3m).
- `[nav] transcript-level <sid8> <name>`, `[nav] transcript-copy <sid8> <name> chars=N`,
  `[nav] transcript-refresh <sid8> <name>` — `<name>` the tab's settings name (`compact`, `user-only`, …) —
  `[nav] transcript-close <sid8> (<reason>)` — reasons
  `esc`, `click outside`, `close button`, `tab switch`, `agent manager page`, `tab move`, `tab drag`,
  `tab moved to another window`, `agentShowSessionTranscript` (F4 again, §3m).
- `[nav] transcript-chain <sid8> shown|this session only (<why>[, remembered])` — `button`, `remembered` (an open that
  followed another window's choice) — the chain button (§3p); a render of the current session alone adds
  ` this-session-only (N earlier sessions hidden)` to its view name in the `[transcript] … show …` line below.
- `[nav] transcript-fullscreen <sid8> on|off (<why>[, remembered])` — `button`, `toggleFullscreen` (F11), `esc`,
  `close`, `remembered` (a fresh open), `failed open`; `, remembered` when the choice was written to settings.json — and
  the page's `[nav] transcript-fullscreen window full screen` / `window restored` / `window was already full screen (left
  as it is)` (§3n).
- `[transcript] <sid8> show <name>: chars=N blocks=M rendered in Xms` — a box tab's name followed by
  ` boxes=<its ticked names, or none>`; the Diff tab's line carries its status words before "rendered":
  ` (23 turns · 9 with changes · 14 files · +412 −87)` — (+ `(capped)` /
  `(parse failed part-way)`, + ` from the fork source <src8>'s transcript (this fork has no messages yet)`
  for §3e), or `: nothing to show (<why>) path=…`. After "rendered in Xms" (or the "nothing to show" reason), how the
  render came by its parsed transcript (§4, P5): ` (the transcript loaded in Nms)` (part of X) — with `: another file` or
  `: the file changed` when it replaced an earlier load of the open —, ` (the open's load reused)`, or ` (the transcript
  could not be loaded)`; nothing for a Codex rollout. A Copy ▸ Transcript of such a fork ends its
  `[transcript] <sid8> copy <level>: chars=N …` line with ` from the fork source <src8>'s transcript`.
- A level pick is the `transcript-level` line (the remembered-level write adds no line; a failed write is
  an `[exc]` line). Opening / closing a fold, Expand all, the ↵ line-wrap toggle, a box click (§3j), the ↑ / ↓
  jump buttons (§3k) and a Session chain link
  click are pure view actions and are deliberately unlogged (the CLAUDE.md logging convention); a failed box read
  or write, re-render or jump is an `[exc]` line (`AgentTranscriptOverlay remembered boxes` / `remember box` /
  `box click` / `reset view` / `release reset view` / `top turn` / `turn jump` / `scroll to end` / `jump button` /
  `jump buttons` / `follow key`); a failed
  wrap-state read or write, or a failed re-layout, is an `[exc]` line (`AgentTranscriptOverlay remembered
  wrap` / `remember wrap` / `sync wrap mode` / `find scroll anchor` / `restore scroll anchor`), and so is a
  failed session jump (`AgentTranscriptOverlay session jump`, the view stays where it was; `AgentTranscriptOverlay
  session link`, the click handler's belt) or a failed chain scan (`MdFindSessionChain` / `MdFindSessionRefs`
  — what was found so far still links).
- The Diff tab (§3l): each file Expand reads is one line, `[transcript] <sid8> diff expand read N lines path=<file>` (or
  `read nothing (the file cannot be read)`; `[transcript] diff expand: the window closed before the file was read` when
  the window went first). A card's open / close, Viewed, an expand click and the outline's jumps are unlogged view
  actions; their failures are `[exc]` lines (`AgentTranscriptOverlay diff outline` / `diff outline (empty)` / `diff
  outline turn` / `diff outline file` / `diff outline highlight` / `diff card jump` / `diff card toggle` / `diff card
  viewed` / `diff expand row` / `diff expand` / `diff expansion` / `diff file loaded` / `read diff file` /
  `::_LoadDiffFileAsync`).

## 7. Files

- `src/cascadia/TerminalApp/AgentMaster/MarkdownBlocks.{h,cpp}` — the pure flattener (cmark; plain C++,
  no PCH), with the GFM pipe-table finder (`MdParseOptions::tables`, §3i; harness: `tests_markdown.cpp`'s "md
  tables" checks — the rules, a quoted table, an item's table, the cap, the user's own comparison table). cmark comes from the vcpkg manifest's `terminal` feature (UIMarkdown's port) and is auto-linked
  into TerminalApp.dll.
- `src/cascadia/TerminalApp/AgentTranscriptOverlay.{h,cpp}` — the overlay (`winrt::implements`); its one parse per open
  (§4) is `TranscriptLoad` + `_TakeLoadedTranscript` / `_DropTranscriptLoad` over `TranscriptTurns`'
  `LoadTranscriptForRender` / `RenderTranscriptTurnsLoaded` / `RenderTranscriptDiffLoaded` (Agentmaster's, not part of the
  port; harness: `tests/tests_turns.cpp` `TestTranscriptTurnsLoaded` — one load per fixture rendered at every level, box
  tab and the Diff tab equals the file render for all 11 fixtures, also from 8 threads at once).
- `src/cascadia/TerminalApp/AgentMaster/TranscriptViews.h` — the box tabs (§3j), pure: the views and their settings
  names, the twelve boxes (`kTranscriptViewBoxes`: name, label, feature, group, gate), `TranscriptViewOptions`,
  `TranscriptViewWithBox`, the box and tab tooltips, the guide's paragraph. The one-sided switches live in
  `TranscriptTurns` (`TurnsOptions::userInputs` / `peerInputs` / `finalReplies`: `RenderTurn`, `SpeakerBlock`'s
  `withReply`, `Document`'s skipped turns). Harness: `tests/tests_turns.cpp` (`TestTranscriptTurnsSides`: both one-sided
  renders against all 55 goldens and the synthetic cases; `TestTranscriptViews`: names, boxes vs the ladder, options,
  ticks, tips, Custom with each level's boxes == that level's golden for all 55) and `tests/tests_persistence.cpp` (the
  three lists' round trip, an unknown name kept, and their empty defaults).
- `src/cascadia/TerminalApp/AgentMaster/TranscriptDiff.h` — the Diff tab's pure half (§3l): unified diff text read and
  written (`ParseUnifiedDiff`, `FormatHunkHeader`, `UnifiedDiffText`), each hunk row's numbers (`NumberHunkRows`), the
  per-turn net change (`TurnFileComposer`: the sparse file model), the Bash reasons once each (`DedupeInOrder`), where a
  hunk sits in the file now (`LocateHunkNewSide`), and the cards' arithmetic (`DiffRemainingAbove` / `…Below`,
  `DiffExpandTake`, `DiffExpandLabel`, `DiffDisplayLine`, `SplitDiffInfo`, `TakeDiffRepeatCount`, `DiffBarSquares`,
  `DiffOutlineTitle`). Its document is `TranscriptTurns`' (`RenderTranscriptDiff` / `RenderTranscriptDiffFile` →
  `Renderer::DiffDocument` / `DiffTurn` / `TurnFileDiffs` / `DiffFence`: Agentmaster's, not part of the port). Harness:
  `tests/tests_turns.cpp` (`TestTranscriptDiff`: the pure half case by case, the document of a synthetic session — Bash
  rows, a net diff of two edits, a created file, a file changed back, misfit edits one by one, a tilde fence, the
  headings' counts — and of the editDiffs one; `TestTranscriptViews`: the tab's name, label, options and tip) and
  `tests/tests_markdown.cpp` (`MdBlock::infoRest`).
- `src/cascadia/TerminalApp/AgentMaster/TranscriptLevelGuide.h` — the level guide's one table (§3f): the
  (i) panel's rows, every-level and no-level lists, the Codex note, `TranscriptLevelTip` (a tab's cheat sheet).
  Harness: `tests/tests_turns.cpp` (`TestTranscriptLevelGuide`: each row's option against
  `TurnsOptionsForLevel`, the ladder covered, the order, no em dash, the tips' shape). The page's Esc seam:
  `TerminalPage::_DismissTranscriptLevelGuide` (`TerminalPage.AgentTranscript.cpp`, called from
  `_ManagerPaneNavPreviewKeyDown`).
- `src/cascadia/TerminalApp/TerminalPage.AgentTranscript.cpp` — the page side (build, open, close; reads
  the fork link for §3e; F4's handler `_HandleAgentShowSessionTranscript`, §3m).
- F4 (§3m): the action's registration in `src/cascadia/TerminalSettingsModel/` (`AllShortcutActions.h`,
  `ActionAndArgs.cpp`, `ActionMap.cpp`, `Resources/en-US/Resources.resw`, `defaults.json`); its routing while the view
  is open and the held-key latch in `TerminalPage.cpp` (`_ManagerPaneNavPreviewKeyDown`) + `TerminalPage.h`
  (`_transcriptKeyRepeatLatchVk`); the tab menu's label `kShowTranscriptTabMenuLabel` (`AgentCopyActions.h`, used by
  `Tab.cpp`); the e2e suite's two forms of the label (`e2e/suites/test_tab_menu.py`).
- Full screen (§3n): the button, the view, the remembered state and the keys' seams in `AgentTranscriptOverlay.{h,cpp}`
  (`ToggleFullScreen`, `LeaveFullScreen`, `SetFullScreenHandler`, `_SetFullScreen`, `_ApplyFullScreenLayout`,
  `_UpdateFullScreenButton`, `_RememberedFullScreen` / `_RememberFullScreen`); the window's follow and the keys' page side in
  `TerminalPage.AgentTranscript.cpp` (`_SetTranscriptWindowFullscreen`, `_ApplyTranscriptWindowFullscreen`,
  `_TranscriptHoldsWindowFullscreen`, `_ToggleTranscriptFullScreen`, `_LeaveTranscriptFullScreen`) + `TerminalPage.h`
  (`_transcriptWindowFullscreen`); Esc and F11 in `TerminalPage.cpp` (`_ManagerPaneNavPreviewKeyDown`); the record's
  geometry in `TerminalPage.AgentWindowRecord.cpp`; the setting `AppSettings::transcriptOverlayFullScreen`
  (`SessionModels.h`, `Persistence.cpp`, the two cog-Save preserve blocks, `tests/tests_persistence.cpp`'s round trip and
  default).
- Code highlighting (§3o): `src/cascadia/TerminalApp/AgentMaster/CodeHighlight.h` — the pure half (the scopes,
  `CodeScopeOfClass`, `ParseHighlightHtml`, `SplitCodeRunsByLine`, `DiffHunkSideText`, `CodeLanguageForPath`,
  `CodeFenceLanguage`, `CodeGuessable`, `CodeTheme` / `ResolveCodeStyle`); `CodeHighlightThemes.h` and
  `CodeHighlightBundle.h` — GENERATED by `tools/code-highlight/code_highlight.py` (`gen` / `check`); `CodeHighlighter.{h,cpp}`
  — the thread (QuickJS-ng from vcpkg: `vcpkg.json`'s `quickjs-ng`, `TerminalAppLib.vcxproj`'s entries). The overlay's half
  in `AgentTranscriptOverlay.{h,cpp}` (`_CollectCodeJobs`, `_SubmitCodeHighlights`, `_ApplyCodeHighlights`,
  `_SubmitFileHighlight`, `_ApplyFileHighlight`, `_FileLineRuns`, `_SetCodeText`, `_SetCodeBlockText`, `_RecolorCardRows`,
  `_RecolorRevealedCode`, `_NoteRevealedCode`, `_SetCodeTheme`, `_SyncCodeTheme`, `_RecolorRealizedCode`,
  `_FillCodeThemeMenu`, `_RememberedCodeTheme` / `_RememberCodeTheme`, `_CancelCodeWork`; the text blocks kept in
  `LevelView::codeTexts`, `DiffCard::rowCode` / `revealedCode`, the side-to-row maps in `DiffCard::sideRows`); the setting
  `AppSettings::transcriptOverlayCodeTheme` (`SessionModels.h`,
  `Persistence.cpp`, the two cog-Save preserve blocks). Harness: `tests/tests_code_highlight.cpp` (`TestCodeHighlight`:
  the pure half case by case, the themes, the script's size and SHA-256) and `tests/tests_persistence.cpp` (the theme's
  round trip with an unknown id kept, and its default). Licenses: `NOTICE.md`, `THIRD-PARTY-NOTICES.txt`.
- The chain button (§3p): `TranscriptTurns.h` (`TurnsSelection::currentSessionOnly`, `TurnsRenderFacts::chainSessions` /
  `chained`, the selection and facts parameters of `RenderTranscriptTurnsLoaded` / `RenderTranscriptDiffLoaded` /
  `RenderTranscriptDiffFile`) and `TranscriptTurns.cpp` (`Turn::lastWorkOrigin` set by `ParseTurns`, `InCurrentSession`, the
  pick in `Renderer::Document` and `DiffDocument`, `RenderDiffHistory`'s selection); the overlay in
  `AgentTranscriptOverlay.{h,cpp}` (`_ToggleShowChain`, `_SetShowChain`, `_RerenderForChain`, `_UpdateChainButton`,
  `_RememberedShowChain` / `_RememberShowChain`, `ChainButtonTip`, `EarlierSessionsWords`, `ChainKnowledge`,
  `LevelView::chainHidden`, the `LevelRender` chain facts, `_DiffOutlineFollowable` and the dimmed temp / sync paints); the
  setting `AppSettings::transcriptOverlayShowChain` (`SessionModels.h`, `Persistence.cpp`, the two cog-Save preserve blocks,
  `tests/tests_persistence.cpp`'s round trip and default). Harness: `tests/tests_turns.cpp` `TestTranscriptTurnsCurrentSession`.
- `src/cascadia/TerminalApp/AgentMaster/ClaudeSpawn.{h,cpp}` — `ResolveClaudeDisplayTranscript` +
  `ForkSourceTranscriptNote` (§3e), shared with the copy actions (`AgentTabOverlay.Actions.cpp`,
  `AgentTabOverlay.Internal.h`), the Manager's Summary pane (`AgentManagerContent.AutoTesting.cpp`) and the
  tab hover card (`TerminalPage.AgentObserver.cpp`). Harness: `tests/tests_spawn_sched.cpp`
  (`TestSpawnBuilders`: the fallback, the own-transcript win, no link / self link / gone source / empty id,
  the note's shape).
- Wiring: `Tab.{h,cpp}` (`ShowTranscriptRequested`, the item + the submenu's Show), `TerminalPage.cpp`
  (the tab event, the Esc / chord routing, the tear-out close), `TabManagement.cpp` (`_TryMoveTab`),
  `TerminalPage.AgentEngine.cpp` (the funnel + drag closes, the Manager handler), `AgentManagerContent.*`
  (`SetShowTranscriptHandler`, the session + external menus), `AgentTabOverlay.*`
  (`SetShowTranscriptHandler`, the badge submenu + the summary menu), `TerminalPage.AgentObserver.cpp` /
  `TerminalPage.AgentSidePanel.cpp` (the badge / side-panel wiring), `AgentCopyActions.h` (the labels).
- The remembered level, the line-wrap state and the box tabs' boxes: `AgentMaster/SessionModels.h`
  (`AppSettings::transcriptOverlayLevel`, `AppSettings::transcriptOverlayWrapLines`,
  `AppSettings::transcriptOverlayCustomBoxes` / `…UserOnlyBoxes` / `…AssistantOnlyBoxes`),
  `AgentMaster/Persistence.cpp` (the `transcriptOverlayLevel`, `transcriptOverlayWrapLines` and the three `…Boxes` keys), and
  the two cog-Save preserve blocks (`AgentManagerContent.Settings.cpp`, `TerminalPage.AgentEngine.cpp`).
- Harness: `tests/tests_markdown.cpp` (`TestMarkdownBlocks`, incl. the tool areas over an inline fixture and
  five goldens, and the Session chain links over an inline fixture, the edge cases and four chain goldens —
  its `OverlaySessionLinks` mirrors `_BuildNext`'s link rule, so keep the two in step) — compiled by
  `run-m5-tests.bat` only when `obj\x64\vcpkg\x64-windows-static` holds cmark
  (defines `AM_HAVE_CMARK`); otherwise it reports a skip. `tests/tests_persistence.cpp` pins both settings'
  round trips and their defaults ("default" / true).

## 8. Known limits / follow-ups

- Text selection is per block (a paragraph, a code panel); the header Copy is the whole-level copy.
- No live refresh: the view is a snapshot; ↻ re-renders (a working session keeps writing). A tab first opened later in
  the same open renders the file as it is then (§4: a changed file is loaded again), so two tabs of a working session
  can show different moments until ↻.
- No find-in-transcript yet.
- A Codex rollout is plain conversation text parsed as Markdown (Codex has no turns view) — it has no
  speaker headers, so nothing folds.
- A Markdown table's cells are one flat UI Automation list under their item (UI_THREAD.md §16d): a table of thousands
  of cells costs that many steps per sibling move inside it (a table is one item: built whole when it comes near the
  viewport).
- Virtualized (§4): the items near the viewport are built, the rest stand behind two spacers at their estimated
  heights. So the scroll bar's thumb and a jump's first landing are as good as the estimates (a jump then corrects
  itself to its target's measured place, and the thumb settles as items get measured); an item is built whole, so a
  single huge item (an opened card of thousands of lines, a 150,000-character code block) costs its whole build when
  it comes into view; a text selection does not survive its item's release (it never spanned two blocks anyway). The
  25,000-block cap remains (the model costs an `MdBlock` per block). This replaced the fully built views whose Diff tab
  on big sessions loaded in 3–4 minutes (a 152-turn one in 22), held 2–4 GB and froze every window 7–105 s at its close
  ([TRANSCRIPT_PERF.md](TRANSCRIPT_PERF.md), measured 2026-12-04 on worker2; the same kit measures the virtualized
  views once they are built).
- One parse per open (§4, P5): the open holds its loaded transcript until it closes — ~4× the file's bytes, ~2 GB for a
  500 MB session — and still parses again when the file changed since (a live session: each new tab is a new read and
  parse, as before). A reopen parses again (the load is released at every close). Only the head transcript is compared;
  an earlier session of the chain renamed meanwhile keeps its old heading title until ↻ Refresh.
- Which folds are open, and Expand all, are not remembered across opens (every open starts folded); only
  the level and the line-wrap state are remembered.
- A line-wrap click updates the overlay it was made in; an overlay already open in another window keeps
  its state until it is opened again (no cross-window broadcast — each window has at most one overlay, and
  the next open there reads the new state).
- With line wrap OFF, the hidden part of a line is still in its text block: the block's right-click Select
  All + Copy take it, and the header's Copy takes the whole level. Turning wrap back on is the way to READ
  it — the view never scrolls sideways.
- Session chain links (§3d) are drawn only in the chain list: a heading's "forked from session N" and any
  "session N" in the conversation stay plain text. A session with no turns of its own has no heading, so its
  row label stays plain.
- A session near the END of a level can't reach the top edge: `ChangeView` clamps to the extent, so a jump
  to a short last part (often "this session") shows its heading lower down, with the end of the level below
  it.
- A jump's correction (§3d) stops at the reader's own move (a wheel turn, a press, an upward key) and at a switch to
  another level; a target past the 25,000-block cap has no item, so its link is never drawn.
- There is no "back" after a jump; Home (the scroll view has keyboard focus after a jump) returns to the
  list at the top.
- A fork with no messages yet (§3e) shows its source's WHOLE transcript. A RUNNING fork holds only the
  source's lines written before its claude started, so turns the source added after that show although the
  fork does not have them. A dormant fork (after a restart or a Deactivate) re-forks from the source's current
  transcript when it wakes, so for it the view is exact. A cut at the fork's process start is possible
  (`AnalyzeSessionTranscript` takes a byte limit; the turns view would need one) but is not done.
- The Agent Manager's Summary pane caches the fork's summary by (id, last activity): a source that grows
  while the fork stays unprompted does not refresh it. The fork's first message does.
- Codex forks (§3e) are not covered, and neither is alt+↑ / alt+↓ prompt navigation in a fresh fork's
  terminal (it reads the fork's own transcript, so it finds no prompts until the first message).
- The box tabs (§3j) are the overlay's only: the Copy ▸ Transcript menus, Telegram's `/transcript` and All Screen keep
  the five levels. A Codex session has no turns view, so its three box tabs show a message instead.
- A box click renders the tab again (off the UI thread) and, the moment that render lands, jumps the reader's turn back
  to the top (its item is known at once). The place kept is the TURN, not the line inside it.
- A box tab's text is never skipped to match the boxes BEFORE a turn: a turn with only a note before it (a slash
  command the user ran) stays on User Only with its heading and nothing under it.
- The ↓ end-follow (§3k) learns the reader moved only from their input on the view (wheel, press, Up / PageUp / Home);
  dragging the scroll bar's thumb starts with a press, so it counts, but a scroll caused by anything else (a screen
  reader's scroll pattern) does not stop it before the end settles (~3 s at most).
- The Diff tab (§3l) shows only what Claude Code RECORDED as an edit (Edit, MultiEdit, Write, NotebookEdit): a file a
  shell command changed (`sed -i`, a formatter, `git checkout`) has no card — its Bash row is the only trace — and such a
  change between two edits voids that file's net diff (shown edit by edit instead).
- The net diff's context is what the hunks showed: without Claude Code's copy of the original (files of 10 KB and up),
  two changes far apart are two hunks with an unknown gap between them, and a change at a hunk's edge can have fewer than
  3 context lines on that side. Expand fills in from the file as it is NOW, not as it was then.
- Expand's lines may be newer than the turn (the user's pick); a hunk the file no longer holds verbatim cannot be found,
  so it cannot expand (it says so). Two places holding the same lines: the one nearest the hunk's own number wins, which
  can pick the wrong one in a heavily reshuffled file. Files over 32 MB, and paths past MAX_PATH, are not read. A file
  is read once per open of the transcript: ↻ Refresh reads again.
- "Viewed" lives as long as this open of the transcript (no remembered review state), and so do opened / closed cards.
- Diff code wraps (↵ on); a line longer than 2,000 characters is still cut there with an ellipsis (Copy on the header
  still has the whole text). A selection stays inside one line's code cell: copying several lines of a hunk at once is
  the header's Copy (the whole tab) or one line at a time.
- The outline lists a file by its name (the folder is in the tooltip); its highlight follows the TURN at the top of the
  page, not the file. A turn without changes has no entry.
- Agents' edits are folded into their turn's net change ("by <agent>" on the card); an agent that edited a file the
  main session edited too in the same turn is composed with it in time order, which voids the composition when they
  raced.
- The Diff tab's Telegram twin does not exist (`/transcript` and All Screen keep the levels).
- Each line of an OPEN card is two text blocks and a grid row (the price of wrapping with its numbers kept level): a
  session with thousands of changed lines pays thousands of them while the tab is open; cards over 300 lines start
  closed and pay nothing until opened.
- F4 (§3m) opens only the FOCUSED tab's transcript. With the keyboard in an Agentmaster surface that does not pass keys
  to Windows Terminal's bindings — the side panel's boxes, the `+` launcher card, the note editor, the Sessions page — it
  does nothing, like F2 and F3; on the Agent Manager page it does nothing either (no tab is focused there: the selected
  card's transcript is its menu's Show Transcript). The Explorer tree's rows answer F2 and F3 themselves but not F4.
- The tab menu's "(F4)" is static text, like "Rename tab (F2)" and "Set Note… (F3)": a user who binds the action to
  another key still reads F4 there (the command palette shows the real binding).
- With keyboard focus inside the open (i) level guide (§3f, a flyout in its own popup), F4 may not reach the window's
  tunneling handler (not checked): Esc closes the guide, then F4 closes the view.
- Full screen (§3n) is REMEMBERED: once turned on, every transcript opened afterwards — F4, any menu, any window — takes
  the whole monitor until the ⛶ button or F11 turns it off; Esc's step back is for that one view only (the user's picks).
- While the transcript is open, F11 (and alt+enter, the same action) is the transcript's: it cannot leave or enter the
  WINDOW's own full screen alone — close the transcript first. A window already full screen by F11 stays so when the
  transcript leaves full screen.
- In full screen the tab row is hidden (Windows Terminal's full screen); Ctrl+Tab and the other tab chords still switch
  tabs, and a switch closes the transcript and gives the window back.
- The chain button (§3p) decides the session of a turn by where the turn BEGAN (and, for a turn a fork went on with, by the
  fork's own assistant lines): a turn a fork continued is shown WHOLE with the fork alone — its prompt and the work its parent
  did before the fork too. Which session wrote a note (a slash command between turns) is not known: the notes before the
  first turn go with the earlier sessions, a note just before this session's first turn stays with that turn.
- Unchecked, the header's Copy copies the current session alone (it copies what the tab shows); Copy ▸ Transcript, Telegram's
  `/transcript` and All Screen keep the whole chain, and the CLI has no such switch (`TurnsSelection::currentSessionOnly` is
  there for it to use).
- The chain button learns whether a conversation has a chain from its first render: before that it shows the remembered
  state even on a conversation without one, and a click then is remembered (the render it restarts dims it a moment later).
- Windows Terminal's OWN window-layout save (`PersistState`, used only with `firstWindowPreference:
  persistedWindowLayout`, which Agentmaster's DefaultProfile mode does not use) still records a full screen the
  transcript held at a quit; Agentmaster's window record does not (PERSISTENCE.md).

## 9. Verification checklist (nothing here has been built)

1. `tests\run-m5-tests.bat` → `[MarkdownBlocks]` passes (or `[info] skipped` without the vcpkg tree).
2. Lib compile-check, then a dev deploy (user's permission first — CLAUDE.md *Development Rules*).
3. Open from each entry in §2: a Claude tab, a forked tab, a team lead (agents), a Codex tab, an external
   row. Check: the remembered level selected (Default on a first run), the 94% × 84% size, the five tabs,
   scrolling, the status line.
4. Close with Esc, a click outside, ✕, Ctrl+Tab, a click on another tab, a tab drag, Move to start.
   Each time keyboard focus must land back in the terminal (type a key) — or on the Manager page.
5. A Max level of a big session: the top appears at once and the window stays responsive while it fills.
6. hooks.log: the `[nav] transcript-*` and `[transcript] … show …` lines.
7. Folds: at Default every turn reads "● Claude · ▸ N tool calls: … · reply"; a click opens one list, a
   second click folds it; Expand all / Collapse all flip every list of the level; a "(no tool calls)" turn
   shows the dim note; the Compact and Minimal tabs fold nothing; an agent entry folds its own list.
8. Remembered level: pick Compact, close, reopen from another window → Compact; restart the app → still
   Compact; open the cog, Save → still Compact (`transcriptOverlayLevel` in settings.json).
9. Line wrap: the ↵ toggle is the first button at the top-right, the same size as Copy / Refresh / Close
   (the header row must not grow), tinted while ON. Scroll halfway down a Max level with long lines, click
   it: lines stop wrapping, the part past the right edge is hidden (no horizontal bar, no sideways scroll by
   wheel, touch or arrow keys), code panels run off the edge, and the view still shows the same passage.
   Switch to another level (it catches up, keeping its own place), click again to wrap. Close, reopen in
   another window → the same state; restart → still; a cog Save → still (`transcriptOverlayWrapLines` in
   settings.json). Hover the toggle: the tooltip names the mode.
10. Session chain links: open a session forked several times (the screenshot's five-session chain). In the
    "Session chain" list every "session N" and every "from session N" is link-colored; "this session" and
    the quoted titles are not. Click "session 1" → the "Session 1 of 5" heading sits at the top of the view.
    Open the Max level of a big chain and at once click the last session's link → the view jumps there at once and
    settles with the heading exactly at the top (a correction after its first layout; nothing jumps after that).
    A session with no turns of its own (a fork forked again at once) has a plain label. Tab reaches
    the links; check that Enter follows one. After a jump, switch to another window and back → the view
    stays on the heading (focus moved to the scroll view).
11. A fork with no messages yet (§3e): fork a session (tab menu → Fork session) and send nothing. Show
    Transcript → the dim note "No messages in this fork yet. Below is the transcript of session <src8>…",
    then the source's turns, at every level. Copy ▸ Transcript ▸ Default → the same text with the note on
    top. Copy ▸ Summary, the Agent Manager's Summary pane (select the fork), the tab hover card and the
    summary panel all show the source's messages. Send the fork a message, then ↻ Refresh the overlay → the
    fork's own transcript (with its Session chain), no note. hooks.log: the `[transcript] … from the fork
    source …` lines.
12. The level guide (§3f): an (i) right after "Minimal", level with the tab labels. Hover it → its tooltip.
    Click it → the panel opens below it, dark, wider than a normal flyout: the table's five columns run
    Minimal → Max with "key 5", "key 4", "key 1", "key 3", "key 2" under them, the current level's column
    tinted and its head in the accent, the check marks rising as a staircase, every other row washed; then
    "Also in every level", "In no level", the Codex note and the footer. Switch to another tab, reopen → the
    tint follows. Esc → only the panel closes, focus back on the (i); Esc again → the overlay closes. Click
    outside the panel → only the panel closes. With the panel open press Ctrl+Tab → the overlay and the panel
    close together. Keyboard only: Tab to the (i), Enter → the panel opens. Hover each tab → its cheat sheet
    (Minimal "Shows:", Max "Leaves out nothing another level shows.", the others "Everything in …, plus:"
    and "Leaves out:" with "(from <level>)"), dark, wrapped inside the tip's width.
13. Compact's reason lines (§3g): open a session with Bash, Read and Edit calls at the Compact tab → every turn
    lists "Bash: <its description>", "Read: `<file name>`", … unfolded (no "▸ N tool calls" row), then the
    reply; Default still folds. Copy ▸ Transcript ▸ Compact → the same text. Telegram: `/transcript compact`
    has the lines; 📜 All Screen ▸ Compact draws them (with File Diffs, each diff under its reason line); the
    picker's Compact button reads "+ call reasons & answers". The Sessions page's AI search still reads compact
    sessions without them.
14. Plain dashes (§3h): at every tab, a call line reads "Bash - <description>: `<command>`", a note
    "10:00 - the user ran …", a chain row "session 2 · `<id>` - forked …"; Claude's replies keep their own em
    dashes. Copy ▸ Transcript copies the same. A pathological level's closing note reads "The view stops here - …".
15. Tables (§3i): open session `9ca8c828` (this feature's own session) → the comparison reply shows a framed
    table: "Content" bold on the lighter header band, the five level columns centered with their ✓ / ·, the rows
    striped. Narrow the window → the Content column wraps while the level columns keep their width; turn ↵ wrap
    OFF → the table keeps its full width, cut at the right edge. Select a cell's text → Copy works. A code span
    or a link inside a cell keeps its style.
16. The box tabs (§3j): the tab row reads "Default Max Full Compact Minimal │ Custom User Only Assistant Only ⓘ";
    keys 6 / 7 / 8 pick the three; each tab's tooltip names its side and its key. On a box tab the "Also show:" row
    shows twelve boxes under COMPACT / DEFAULT / FULL / MAX (a narrow window wraps them); on a level it is gone.
    - User Only, every box clear: only "❯ User" messages under the turn headings, no "● Claude"; in a team lead's
      session the turns a teammate started are missing and the numbers jump. Assistant Only: only "● Claude" with its
      replies, every turn there. Custom, every box clear: exactly the Minimal tab.
    - Tick "Tool calls with outcome" on Custom: the folds appear as at Default, and "Exact Bash commands", "First
      output line", "Call durations" and "Written files" turn from grey to live while "Tool calls with reasons" greys.
      Tick all twelve: the tab reads exactly like Max (Copy both and compare).
    - Scroll to the middle of a long session's tab, tick a box: the view re-renders and comes back to the same turn at
      the top; keyboard focus stays on the box (Tab to the next, Space ticks it).
    - Close, reopen in another window → each tab's boxes as left; restart → still; a cog Save → still
      (`transcriptOverlayCustomBoxes` / `…UserOnlyBoxes` / `…AssistantOnlyBoxes` in settings.json). Pick User Only,
      reopen → it opens on User Only (`transcriptOverlayLevel` = `user-only`).
    - A Codex tab: the three box tabs show the "need Claude's turns view" message, every box greyed.
    - hooks.log: `[transcript] <sid8> show user-only boxes=…: chars=…`.
17. The jump buttons (§3k): on a long level, at the top only ↓ shows, in the middle both (↑ right above ↓, small,
    in the corner, clear of the scroll bar even while hovered), at the end only ↑; a short level shows neither.
    Click ↓ → the last line; ↑ → the first; then Home / End still work (focus is in the view). Open a big Max level
    and click ↓ (or press End) → the view lands on the real last line within a moment, the scroll bar's thumb at the
    bottom; do it again and turn the wheel up at once → the following stops there.
    Tab reaches a button only while it shows.
18. The Diff tab (§3l): the tab row ends "… Assistant Only │ Diff ⓘ"; key 9 picks it; its tooltip says what it shows.
    Open a session that edited files across several turns:
    - The status reads "N turns · M with changes · F files · +a −d · rendered in …"; the outline lists only the turns
      with changes, each with its files' names and counts; hover a file → its full path.
    - Each turn: its heading with "· 2 files · +9 −1" (green / red), the user's message, the Bash rows ("$" chip, a
      repeated reason once with "×3"), a card per changed file, then Claude's reply. A file edited twice in one turn is
      ONE card ("2 edits") with the net change; a file created in the turn reads "new file", all green from line 1; a
      line added and removed again in one turn leaves the dim "changed and changed back" note.
    - A card: click its header → it closes / opens; tick Viewed → it closes and its outline entry dims; untick → opens.
      A card of more than 300 lines starts closed and opens on a click.
    - Expand: click "Show 20 more lines above" → 20 lines with a yellow edge appear under the "@@" row, numbered on
      from the hunk, and the legend appears under the card; the row's count drops; a gap of ≤ 40 lines opens whole and
      its row goes; "Show the last N lines" reaches the end of the file. Edit the file so a hunk's lines change, ↻
      Refresh, expand → "These lines are no longer in the file"; rename the file → "The file cannot be read now".
    - A long line WRAPS inside its card (↵ on): its continuation lines start under its own code, its numbers stay on its
      first line, the band (green / red) covers all its visual lines, and no card shows a horizontal scroll bar; narrow
      the window → the lines re-wrap. A long "@@ … @@ section" row wraps too. With ↵ off a long line is cut at the right
      edge (no scroll bar). Select a line's code → Copy gives it without its numbers or +/- mark.
    - Scroll the page → the outline lights the turn on top and follows it; click a file entry far down (a big session) →
      the page jumps there at once and settles on the card.
    - The virtualized page (§4): open a 50+-turn session's Diff tab → its first screen shows within a second or two of
      "rendered in …"; scroll fast with the wheel and drag the thumb → cards appear as they come into view, the window
      keeps answering, and the line under the pointer does not jump when cards above it finish measuring; open a card,
      tick Viewed on another, Expand a third, scroll far away and back → each is as it was left; toggle ↵ in the middle
      → the same passage stays on top; close → instant, every window answers.
    - One parse per open (§4): on a big FINISHED session open the Diff tab, then Minimal, Default and a box tab, and tick
      a box → hooks.log's first `[transcript] … show` line ends `(the transcript loaded in Nms)`, every later one `(the
      open's load reused)`, and each later tab shows in a fraction of the first one's time. On a session that is
      working, a tab opened after it wrote more says `: the file changed`. ↻ Refresh and a reopen load again; the close
      stays instant and the process's private bytes drop back within seconds (the load released on a pool thread).
    - A Codex tab → the Diff tab's message; a session that never edited a file → "No turn changed a file …" in the
      outline and every turn's messages on the page.
    - hooks.log: `[transcript] <sid8> show diff: … (N turns · …) rendered in …`, and a `diff expand read` line per file.
19. F4 (§3m) — the first build after it is a PURGED one (a new ShortcutAction). No e2e flow yet; `test_tab_menu.py`
    only accepts the new label.
    - A Claude tab focused (the keyboard in its terminal): F4 → the view opens at the tab last picked, on that tab's
      session; F4 again → it closes and the next key typed reaches claude (no "F4" or stray character in its box). The
      same from a Codex tab. hooks.log: `[nav] transcript-show <sid8> (from agentShowSessionTranscript)`, then
      `[nav] transcript-close <sid8> (agentShowSessionTranscript)`.
    - Open the view from a side-panel card's menu on ANOTHER session, press F4 → it closes.
    - Inside the open view, Tab to a box, a fold row, a chain link, ↑ / ↓: F4 closes it from each. With the (i) guide
      open: Esc first (the guide), then F4.
    - Hold F4 for two seconds on a Claude tab → the view opens once and stays open (no blinking); release, hold F4 again
      for two seconds → it closes once and stays closed; tap F4 → it opens. Same with the keyboard's repeat delay set
      shortest (Settings ▸ Bluetooth & devices ▸ Keyboard).
    - A PowerShell tab: F4 → nothing of Agentmaster's (PSReadLine gets the key); a cmd.exe tab: F4 → "Enter char to
      delete up to:" (cmd's own F4).
    - The Agent Manager page: F4 opens nothing; with a ComboBox focused there (the cog's), F4 opens its list.
    - Tab the focus to the `+` button, F4 → the launcher opens (not the transcript).
    - The tab menu of a session tab reads "Show Transcript (F4)"; a shell tab's has no such item; the command palette
      lists "Show session transcript" with F4; Settings ▸ Actions shows it and lets it be rebound — rebound to another
      key, that key toggles the view and F4 no longer does.
20. Full screen (§3n) — the first build after it is a PURGED one (`SessionModels.h`, `TerminalPage.h`). No e2e flow yet.
    - The header reads ↵ · Copy · Refresh · ⛶ · ✕, the ⛶ as tall as its neighbors; hover → "Full screen (F11): …".
    - A windowed window on a second monitor: ⛶ → the transcript fills THAT monitor edge to edge (no title bar, tab row or
      taskbar, square corners); the glyph is BackToWindow, its tip "Leave full screen". Click it → the card, and the window
      back at its place and size. Same from a maximized window (comes back maximized).
    - Full screen, Esc → the card (window restored); Esc → closed. Full screen, F4 → closed and the window restored; F4
      again → opens FULL SCREEN (remembered). Turn it off with ⛶ → close → F4 → the card. Another window's next open
      follows the last choice; a cog Save in between keeps it (`transcriptOverlayFullScreen` in settings.json).
    - F11 while the transcript is open toggles its full screen (hold F11: no blinking); alt+enter too. With the transcript
      closed F11 is the window's own again.
    - Press F11 first (the window full screen), open the transcript, ⛶ on and off → the window stays full screen.
    - Full screen, Ctrl+Tab → the next tab, the transcript closed, the window restored with its tab row.
    - Full screen, wait 2 s (going full screen resizes the window, which schedules a record save) → `windows\<id>.json`
      keeps the launchMode, size and place it had before. Quit while full screen, restart → the window comes back windowed
      at its old size.
    - The (i) guide open in full screen: Esc → the guide closes; Esc → the card; Esc → closed.
    - hooks.log: the `[nav] transcript-fullscreen …` lines of §6.
21. Temp files on the Diff tab (§3l *Temp files*) — the first build after it is a PURGED one (`SessionModels.h`). No e2e
    flow yet. Open the Diff tab of a session that wrote files in its scratchpad and elsewhere in %TEMP% (most long
    sessions here do):
    - A scratchpad file's card reads `temp/<its path inside the scratchpad>`, "temp/" bold and blue; a %TEMP% file's
      `temp/<its path inside %TEMP%>` (a background task's output `temp/claude/<project>/<session>/tasks/…`); a file of a
      project's own `temp` folder `./temp/…`; the card's tooltip shows the real path, and Expand still reads the file.
    - The outline: "CHANGED FILES BY TURN" stays put while the list scrolls; a temp file's entry reads `temp/<name>` or
      `temp/…/<name>`, its tooltip the shown name and the real path; the "temp" button at the header's right end is tinted
      (on); a session that changed no temp file shows no button.
    - Click temp → every temp card and changed-back note leaves the page, the reader's line stays where it was (inside a
      temp card: the page starts at what followed it); the temp entries leave the outline, with every turn entry whose files
      were all temp; the list opens with "N temp files hidden - the temp button shows them"; a heading that counted temp
      files counts the rest ("3 files · +60 −2" → "1 file · +8 −2"), one with only temp files has no counts; the status
      ends "… · N temp files hidden · rendered in …". Scroll through a hidden turn → no entry lit. Click again → all back.
    - Close, reopen (another window too) → the button is as left; a cog Save in between keeps it
      (`transcriptOverlayDiffShowTemp` in settings.json). Turn it off in window A, open the transcript in window B whose
      Diff view was built before → B follows at its open.
    - hooks.log: `[nav] transcript-diff-temp <sid8> hidden (button, remembered)` per click; `… (remembered)` when an open
      followed another window's choice.
22. Scroll sync on the Diff tab (§3l *Scroll sync*) — the first build after it is a PURGED one (`SessionModels.h`). No e2e
    flow yet. Open the Diff tab of a session with long and short turns:
    - The outline's header reads `CHANGED FILES BY TURN [temp] [sync]`, sync tinted (on).
    - Scroll the page slowly down through a LONG turn: its entry stays lit the whole time, even when the next turn's
      heading reaches the top; the next entry lights only once that turn covers clearly more of the screen. A short turn
      that only passes through never lights. Each change glides the outline (a short smooth scroll) so the lit entry sits
      a third of the way down. A turn without changes (no entry) lights nothing while it fills the screen; neither does
      the Session chain list at the top of a forked session's page.
    - Scroll the OUTLINE with the wheel → the page does not move; scroll the page again → the outline glides back to the
      lit entry at the next change. Click an entry → the page jumps there and the entry glides to the top third.
    - Click sync → off (a hairline frame): the entry still lights as the page scrolls, the outline stays put. Click → on:
      the lit entry glides into place at once. Close, reopen (another window too) → as left; a cog Save keeps it
      (`transcriptOverlayDiffSyncOutline`).
    - Hover the hairline between the outline and the page → the resize cursor, the line lit blue; drag right → the outline
      widens with the pointer (long file names show whole), the page re-wraps; drag far → it stops at 60 % of the body;
      drag left → it stops at 150 DIPs. Release over the page → the arrow cursor, the line plain again. Double-click the
      line → 240 again. Reopen → the dragged width (`transcriptOverlayDiffOutlineWidth`); narrow the window → a wide outline
      shrinks to 60 % of the body.
    - hooks.log: `[nav] transcript-diff-sync …` per click, `[nav] transcript-diff-outline-width <sid8> <N> (dragged,
      remembered)` per drag.
23. Code highlighting (§3o) — the first build after it is a PURGED one (`SessionModels.h`) and installs a new vcpkg port
    (`quickjs-ng`: the build's vcpkg restore runs; the arm64 release build is its first arm64 build here — QuickJS-ng's
    own CI builds Windows arm64 with MSVC). No e2e flow yet.
    - Open the transcript of a session whose replies hold ```` ```python ```` / ```` ```cpp ```` blocks → each block shows
      plain for a moment, then in Rider's colors (blue keywords, amber strings, green comments, purple types); hooks.log
      has `[code-highlight] highlight.js 11.11.1 loaded: 192 languages in N ms` once. The colors land IN PLACE: nothing on
      the page jumps, blinks or scrolls when they arrive (read a line in the middle of the screen while they do). The
      window stays responsive while a huge session colors (type in another tab during it; `[ui-latency]` shows nothing
      new).
    - A block with no language (a pasted log, a short snippet) stays plain unless it clearly reads as code; a ```` ```text
      ```` / ```` ```console ```` block stays plain.
    - The Diff tab: a `.cs` / `.py` / `.ts` card is colored on top of its green / red bands, a removed row in the old
      side's colors, a string spanning several rows colored as one; a `.txt` / `.log` / `.csv` card stays plain; Expand on a
      colored card → the revealed lines (yellow edge) color a moment later.
    - The palette button left of ↵: its menu lists eight themes, Rider ticked; pick Monokai → the code on screen recolors at
      once, in place (nothing moves); switch to another tab → its code is in Monokai too. Close, reopen (another window too)
      → Monokai; a cog Save keeps it (`transcriptOverlayCodeTheme` in settings.json). A hand-written unknown id → Rider,
      and the id stays in the file.
    - Switch tabs while a big session is still coloring → the new tab colors first (the newest batch first); come back →
      the first tab finished meanwhile, its code colored.
    - Leave the transcript closed 5 minutes → the highlighter's thread is gone (no "Agentmaster code highlighter" thread in
      `tools/threadcensus.cs`); the next open loads it again (one more `loaded` line).
    - hooks.log: `[nav] transcript-code-theme <sid8> monokai (menu, remembered)` per pick; a big session's
      `[code-highlight] transcript <sid8> <view>: N texts, M highlighted in X ms`.
24. The chain button (§3p) — the first build after it is a PURGED one (`SessionModels.h`). No e2e flow yet.
    - Open the transcript of a fork of a fork (three sessions; the tab menu's Fork session twice, a message in each) → the
      ⛓ button sits left of ↵, tinted (checked), its tip naming 2 earlier sessions; the page shows the Session chain list and
      all three sessions, as before.
    - Click ⛓ → it untints; the page opens with "Session 3 of 3 · … · this session", then that session's turns with their
      numbers in the whole conversation (Turn 5, not Turn 1); no chain list, no Turn 1-4; the status ends "· 2 earlier sessions
      hidden". Every tab follows (a level, User Only, Diff: its outline lists only this session's turns). Scroll to the middle
      first and click again → the view comes back on the same turn. Copy → only this session's text.
    - Close, reopen in another window → unchecked still; restart → still; a cog Save → still (`transcriptOverlayShowChain` in
      settings.json). Check it again → every session back.
    - A session that was never forked → ⛓ is dimmed (no face, a faint glyph), a click does nothing, its tip says this
      session continues no earlier one; a Codex session → dimmed from the start.
    - A fork made mid-turn (Fork session ▸ uninterrupted on a running session), unchecked → its first view shows the
      continued turn (with its parent's prompt) under the fork's heading, then its own turns.
    - The Diff tab of a session with no temp file → the outline's **temp** button stays in place, dimmed (it used to vanish),
      a click does nothing; a session whose turns changed no file → the **sync** button dims too.
    - hooks.log: `[nav] transcript-chain <sid8> this session only (button, remembered)` per click; the renders'
      `[transcript] <sid8> show default this-session-only (2 earlier sessions hidden): …` lines.
