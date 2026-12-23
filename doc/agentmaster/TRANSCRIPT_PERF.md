# The transcript overlay on huge sessions: what it costs, measured

A measurement of Show Transcript (TRANSCRIPT_OVERLAY.md) on real, big sessions, 2026-12-04, asked as:

> On worker2 measure how long it takes to load a diff of a 50+ turns session of working on a project,
> It should have so much and it takes so much time that we must improve performance of transcript tab, find all hotspots
> with huge sessions

Nothing in the app was changed: this is the measurement and the hotspot list. The fixes are proposals (*What to change*),
for the owner to pick. The kit that made every number here is [`tools/transcript-perf`](../../tools/transcript-perf/README.md)
(timed opens in a disposable desktop, WPR traces, a symbolized profiler); the XAML experiment behind *What does not help* is
[`tools/xaml-comptree-probe`](../../tools/xaml-comptree-probe/README.md).

**The answer in one line:** a 50-to-73-turn working session's **Diff tab takes 3 to 4 minutes to load** (175 s and
192–224 s), a 152-turn one **22 minutes**; once built, every scroll notch costs ~180 ms of the UI thread and the ↵ wrap
toggle froze the app for 4.4 minutes; **closing** it freezes every window for 7–25 s (105 s for the 152-turn one); the UI
thread spends ~5 % of the load in Agentmaster's own code and the rest in XAML keeping ~100,000 live text blocks composed,
a cost that grows with every line already built.

## Ranked

| # | Hotspot | Measured (worker2) | Where | Lever |
|---|---|---|---|---|
| 1 | **The Diff tab builds every changed line as live XAML, and each frame costs O(everything built)**: the build is quadratic | 73-turn session: 192 / 217 / 224 s (120 s in the one traced run); 50-turn KvNode: 175 s; 152-turn NumSharp: 1,308 s. The UI thread busy 99–100 % throughout; 82 % of it XAML's frame (composition sync 45 %, rising from ~40 to ~900 ms of every second), Agentmaster's own building ~5 % | `_MakeDiffLines` (two text blocks + a grid row per line), `_Pump` | virtualize the view (P1); build card bodies lazily (P2); fewer elements per line (P7) |
| 2 | **Closing a built Diff view freezes every window** (one UI thread) | 73-turn: 24.5 s (22.5 s of UI CPU), or 7.4 s until it answers with key waits up to 3.0 s and 16 s more of work (53.6 s, one 32-s wait, after two wrap re-layouts); 152-turn: ~105 s, the app's own `[ui-stall]` watchdog firing ("NOT pumped for ~21s", input waits of 10 s+). A third of it is shared brushes / font / menu finding each leaving element in a parent list (`RemoveParent`, quadratic) | `Close` → `_ReleaseLevels` → `_bodyHost.Children().Clear()`; any tab switch, Esc, click outside, F4 | P1; tear down in slices (P4) |
| 2b | **A change of width re-measures every built text block: the ↵ wrap toggle froze the app for 4.4 minutes** | on the built 73-turn Diff view: 263 s until the window answered, ONE key wait of 254 s, then ≥ 300 s more of a busy UI thread (516 s of UI CPU in all); back on: 265 s, one 257-s wait, 520 s; private 2.2 → 3.2 GB | `_ToggleWrapLines` → `_SyncWrapMode` → `UpdateLayout()` (the view on screen: every text block measured again at once); by the same mechanism, not timed: ⛶ full screen, a window resize, maximize / restore while the view is open | P1 (only the realized blocks re-measure) |
| 3 | **Typing waits up to 1.6–2.7 s during the build** | 73-turn: 19–35 waits ≥ 100 ms a minute, the longest 1,070–1,607 ms; 152-turn: 74 `[ui-latency]` lines in 22 min, waits up to 2.7 s | a slice builds at least `kMinBlocksPerSlice = 16` blocks, and a diff card (up to 300 lines) is ONE block | budget a slice by lines (P3) |
| 4 | **A built Diff view holds 2–4 GB** | 73-turn 2.1 GB private, 50-turn 2.2 GB, 152-turn 3.7 GB (an idle instance: ~200 MB) | the same live elements (#1) | P1, P2, P7 |
| 5 | **Every tab open re-reads and re-parses the whole transcript** (off the UI thread) | 2.2–3.6 s per open at 126 MB; 10.3–13.4 s at ~500 MB (NumSharp's Minimal: 10.3 s to show 226 K characters); peak working set 2.5 GB | `RenderTranscriptTurnsFile` / `RenderTranscriptDiffFile` → `LoadHistory` → `ParseTranscriptJsonl`: the base64 scrub 30 % (2.8 s of it a 500 MB string regrowing), the JSON DOM of every line 35 %, the read 11 % | parse once per open, share across tabs (P5); reserve the scrub's output; a lighter parse |
| 6 | **Once built, every change costs O(everything built) — scrolling included** | the built 73-turn view: 179 ms of UI-thread CPU per wheel notch (40 notches: 7.2 s, the UI thread at 100 %: ~5 frames a second); probe: 13 ms per one-word change with 25,600 text blocks, 66 ms with 76,800 | any frame: a scroll (`ViewChanged` → the jump buttons, the outline's highlight), the status line, a hover | P1 |
| 7 | **The status line says "rendered in 2.9 s" for a 220-s load** | — | `_UpdateStatus` shows `renderMs` (the off-thread render only); nothing logs the build's end | say what the reader waited (P6) |
| 8 | **The giants hit the caps** | NumSharp / KvNode Default: 25,000 blocks, "the view stops here"; NumSharp Diff: 16.3 M characters, the first 8 M parsed | `kMaxBlocks`, `kMaxMarkdownChars` | P1 lets the caps go |
| 9 | **A UI Automation search that finds nothing crawled for 10+ minutes** after a big view closed | ~35 % of the UI thread for the whole time (the measuring script's own search) | XAML's sibling walk (`NavigateCoreImpl` → `GetChildren`, UI_THREAD.md §16) | P1 bounds the tree |

What is NOT a hotspot: Agentmaster's own element building (~5 % of the UI thread: `_MakeDiffLines` 1.5 s, `_AppendElement`
1.6 s, the text blocks' creation ~1.7 s of 129 s); the Diff document's composition off the UI thread (`RenderDiffHistory`
0.38 s, `TurnFileComposer` 0.05 s for the 73-turn session); the Markdown parse (`ParseMarkdownBlocks` 0.10 s); the outline,
area and chain scans; the outline column (444 entries built at once, 0.14 s). The text levels of a 73-turn session are
fine: Default 5.5 s, Max 7.1 s, Compact 8.3 s, Minimal 4.1 s, User Only 2.3 s — they fold their tool calls into collapsed
panels, and collapsed XAML is neither laid out nor rendered nor composed.

## The setup

- **Where:** a claude-fleet Windows 11 desktop on worker2 (Tiny11 25H2, build 26200; 2× Xeon Platinum 8269CY, 2.5 GHz
  base / 3.8 GHz turbo; the desktop 8 vCPU, 16 GB, 1920 × 1080, no GPU: WARP draws). The host was idle (load 1.6 of 104
  threads).
- **What:** production's own build, `x20261204-2` (0.8.0.21, commit `9f04969ff`; no transcript code changed after it),
  its portable zip unpacked, the `.portable` marker removed, its own profile (`AGENTMASTER_PROFILE`), the window
  maximized (1920 × 1032), ↵ Wrap on, the card (not full screen).
- **How:** a session's closed card in the side panel's **Closed** list opens its transcript on a click (no Claude Code
  in the guest); `transcriptOverlayLevel` in settings.json picks the tab. A script clicks the card and follows the
  overlay's status by UI Automation: the click → "Laying out …" (the off-thread render landed) → "… rendered in …" (every
  block built), the UI thread's CPU, the memory after, the app's own `[transcript]` and `[ui-latency]` lines. A close is
  timed with WM_NULL pings. The 73-turn Diff open, NumSharp's Default open and one close ran inside `wpr -start CPU`;
  `etlprof.cs` symbolized them with the build's PDBs and Microsoft's.
- **The sessions** (real ones from this PC; the desktop and its files were deleted afterwards):

| | Session | Transcript | Typed prompts | Recorded edits | Its Diff document |
|---|---|---|---|---|---|
| S | Agentmaster `0fcfcae8` | 10.2 MB (+2.3 MB agents) | 50 | 152 | 0.40 M chars, 1,084 blocks; 44 turns, 22 with changes, 27 files, +2,489 −161 |
| M | KvNode `8da2a63d` | 89.8 MB | 50 | 1,567 | 4.68 M chars, 4,284 blocks; 38 turns, 20 with changes, 838 files, +69,993 −2,532 |
| L | TraderLab-options `b8bba36f` | 125.7 MB (+2.7 MB) | 73 | 1,737 | 5.43 M chars, 5,833 blocks; 54 turns, 51 with changes, 393 files, +78,348 −2,559 |
| XXL | NumSharp `7bc49f4b` | 496 MB (+73 MB agents) | 152 | 4,387 | 16.3 M chars (the first 8 M parsed), 11,942 blocks; 65 turns, 32 with changes, 1,057 files, +78,850 −6,642 |
| XL | KvNode `9ad57a4c` | 481 MB (+1.8 MB) | 207 | 8,142 | (its Diff tab was stopped after its trend was clear) |

- **Caveats:** worker2's cores are ~1.6–2× slower one-thread than the owner's i9-13900K, and the desktop has no GPU. The
  growing cost is UI-thread CPU (composition sync, layout), so on the PC expect roughly half these times — still minutes
  for L and M. The same open varied: L's Diff took 217 s, 120 s, 224 s and 192 s (the 120-s run was the traced one; WPR
  does not change the timer resolution, 15.625 ms either way; unexplained). The headline numbers are the untraced ones.

## The numbers

| Session | Tab | Render (off the UI thread) | UI build | Click → done | UI-thread CPU | Private after |
|---|---|---|---|---|---|---|
| S | Diff | 0.36 s | 2.9 s | **3.3 s** | 2.9 s | 341 MB |
| S | Minimal | 0.39 s | 0.9 s | 1.3 s | 1.1 s | 254 MB |
| M | Diff | 2.5 s | 172 s | **175 s** | 172 s | 2,176 MB |
| L | Diff | 2.7–3.6 s | 115–220 s | **217 / 120 (traced) / 224 / 192 s** | 113–219 s | 2.1–2.2 GB |
| L | Default | 2.5 s | 3.0 s | 5.5 s | 3.1 s | 326 MB |
| L | Max | 3.0 s | 4.1 s | 7.1 s | 4.0 s | 384 MB |
| L | Compact | 2.3 s | 6.0 s | 8.3 s | 6.0 s | 350 MB |
| L | Minimal | 2.3 s | 1.8 s | 4.1 s | 1.8 s | 231 MB |
| L | User Only | 2.2 s | 0.1 s | 2.3 s | 0.2 s | — |
| XXL | Minimal | 10.3 s | 1.4 s | 11.7 s | 1.5 s | 240 MB |
| XXL | Default | 11.1 s | 4.7 s | 15.7 s (capped: 25,000 blocks) | 4.7 s | 373 MB |
| XL | Default | 13.4 s | 5.5 s | 18.9 s (capped: 25,000 blocks) | 5.4 s | 368 MB |
| XXL | Diff | 13.3 s | 1,294 s | **1,308 s (21.8 min)** | 1,288 s | 3,739 MB |

The status line shows only the render column ("rendered in 2.9 s").

## 1. The Diff tab: every line stays live, and every frame pays for all of them

The traced 73-turn open: the UI thread used 129.3 s of CPU.

- **XAML's frame, 82.5 % (106.7 s)** — `CXcpBrowserHost::OnTick` → `CCoreServices::NWDrawTree`, with no frame of
  Agentmaster's on the stack:
  - **composition sync 50 % (65.2 s)**: `SubmitPrimitiveCompositionCommands` → `HWCompTreeNodeWinRT::UpdateTreeChildren`
    45 % (58.6 s), which walks a composition node's children every frame: CoreMessaging's `AllocateItemForPeer` 32.4 s
    (its `SparseItemTable::InternalEnumerator::MoveNext` 28.4 s self), DComp's `ContainerVisual::get_Children` 21.1 s,
    `VisualCommon::get_IsVisible` 16.1 s, critical sections ~20 s self;
  - **the render walk 19 % (24.4 s)**: `HWWalk::Render`, mostly `CTextBlock::HWRenderContent` (20.6 s);
  - **layout 13 % (16.3 s)**: `CUIElement::Measure` 15.2 s, `CGrid::MeasureOverride` 14.4 s (the per-line Auto rows).
- **Agentmaster's build, 5 % (6.5 s)**: `_Pump` → `_BuildNext` → `_BuildDiffCard` / `_MakeDiffLines` / `_AppendElement`.
- **It grows with what is built:** `UpdateTreeChildren`'s CPU in each second of the build rose from 20–60 ms (seconds 8–12)
  to 600–980 ms (the last minute), while the render walk and layout stayed flat. The build runs at Low priority between
  frames, so as each frame gets longer the build gets fewer chances: `_Pump`'s share fell from ~300 ms a second to ~50.
  The status bears it out: blocks 0 → 2,066 took 22 s, 4,368 → 5,833 took 90 s.
- **The page:** a card is a header (a Button, a CheckBox, five squares, four text blocks) over its hunks, each line a grid
  row with TWO text blocks (the numbers, and the selectable code: `IsTextSelectionEnabled`, the shared text menu) and a band
  per +/- run. Cards over 300 lines start closed and build on their first open; everything else is built and on the page.
  With ~80 k changed lines (+78,348 for L) that is on the order of 100 k text blocks.
- **The probe reproduces it without any Agentmaster code** (`tools/xaml-comptree-probe`: the same cards and the same pump in
  a bare XAML island, same worker2 desktop): 200 cards × 60 lines (25,600 text blocks) built in 7.6 s; 600 × 60 (76,800) in
  45.3 s — 3× the content, 6× the time — the gap between slices rising steadily from 80 to 419 ms; its trace shows the
  same `UpdateTreeChildren` climb (from ~20 to ~650 ms of each second). The cost is XAML's, for keeping that many live
  elements in one view; any view that holds them pays it.

## 2. The close: the teardown runs on the UI thread

`Close` (any reason: Esc, ✕, a click outside, a tab switch, F4) calls `_ReleaseLevels`, which clears the body host's
children: XAML destroys every element of every built view at once, on the UI thread, and the composition tree removes
their visuals one by one (`DirectComposition::CVisualMarshaler::RemoveChild` in the probe's trace). Measured:

| The view closed | Until the window answers | Longest key wait | UI-thread CPU | Memory |
|---|---|---|---|---|
| L Diff (closed through UI Automation's Invoke of ✕) | 24.5 s | — | 22.5 s | 2,099 → 215 MB |
| L Diff (a click on the backdrop) | 7.4 s, then 16.2 s more of work | 3.0 s | 22.0 s | 2,116 → 242 MB |
| XXL Diff (a click on the backdrop) | ~105 s of a busy UI thread | 10 s+ (six times; `[ui-stall]` "RECOVERED after ~75s") | ~105 s | 3.7 GB → 263 MB |
| L Diff after the two wrap re-layouts (traced) | 53.6 s | 32.2 s | 55 s | 2,271 → 358 MB |
| probe 600 × 60 | `Clear()` 6.8 s, idle after 11.8 s | — | — | 1,652 → 447 MB |

Every window of the instance shares that UI thread, so all of them stop: a closed transcript freezes the whole app.

**What the close spends it on** (the traced close, 55 s of UI CPU): `CCollection::Clear` → the elements' destructors 71 %;
inside it **`CMultiParentShareableDependencyObject::RemoveParent` 18.5 s (34 %)**, called from
`CFrameworkElement::ResetReferenceFromChild` as each element lets go of the SHARED objects it references — the overlay
gives every line the same brush objects (`_diff.code`, `_diff.number`, the bands'), the same `_monoFont` and the same
`_textMenu` — and a shared object finds the leaving parent in its parent list by a linear search: ~100,000 elements on a
handful of shared brushes make the teardown quadratic too. Then `~CDependencyObject` 6.6 s self, DComp's
`CVisualMarshaler::RemoveChild` 5.2 s, the heap 2.2 s. Sliced teardown (P4) spreads that work over idle time but does not
shrink it; fewer live elements (P1) does.

## 2b. A change of width: the ↵ wrap toggle

The ↵ toggle sets the view on screen's horizontal scroll bar mode and lays it out at once (`_ToggleWrapLines` →
`_SyncWrapMode` → `view.scroll.UpdateLayout()`, TRANSCRIPT_OVERLAY.md §3c; a hidden view catches up when it is next
shown): OFF measures the content at an infinite width, ON at the view's width, so every built text block of that view is
measured — then rendered and composed — again, in one go on the UI thread. On the built 73-turn Diff view (`guest\click-freeze.ps1`, a real
click on ↵ at 19:53:56): the window answered a WM_NULL again only after **263 s**, the longest single wait **254 s**, and
the UI thread was still busy 300 s later (the script's limit; 516 s of UI CPU in all); the app's monitor logged
`[ui-latency] … did not answer for 10000 ms or more`. Private memory grew from 2.2 to 3.2 GB (the text layouts at an
infinite width). Turning it back on (20:03:23) cost the same: **265 s** until the window answered, one wait of **257 s**,
520 s of UI CPU — each toggle keeps the UI thread busy ~9 minutes. Anything that changes the view's width does the same
by the same mechanism (not timed separately): ⛶ full screen (§3n), a window resize, maximize / restore with the view open.

## 3. Input during the build

The build yields after `kSliceBudget` (12 ms) — but only after at least `kMinBlocksPerSlice` (16) blocks, and on the Diff
tab one block can be a whole card of up to 300 lines (600 text blocks, 300 grid rows, the bands). Sixteen such cards are
built in one slice, and the next frame lays out and composes all of them at once. The app's own monitor logged, during the
73-turn Diff: 33 waits of 100 ms or more in one minute (19 of them 250 ms+), the longest 1,070 ms, later 1,185 and
1,607 ms; during the 152-turn one, 74 `[ui-latency]` lines over 22 minutes, single waits of 2.0–2.7 s near the end.

## 4. Memory

The same elements: 2.1 GB private for the 73-turn Diff view, 2.2 GB for the 50-turn KvNode one, 3.7 GB for NumSharp's
(an idle instance with the side panel: ~200 MB). The probe: 605 MB for 25,600 text blocks, 1,652 MB for 76,800 — ~17–20 KB
per text block with its share of the page (the CLAUDE.md figure for a measured TextBlock's DirectWrite state is ~17 KB).
Every tab visited during one open keeps its built view until the close.

## 5. The render off the UI thread: one whole-file parse per tab open

Each tab's render (`_RenderLevel` on a pool thread) reads the whole transcript, scrubs its base64, parses EVERY line into
a JSON DOM, follows the chain and the agents, renders the level's Markdown, and parses that with cmark. Nothing is shared
between tabs or kept between opens.

- **73-turn (126 MB), traced Diff render, 3.3 s:** `ParseTranscriptJsonl` 2.35 s (68 %) — `ScrubLargeBase64Payloads`
  0.95 s, the JSON DOM 1.13 s, `ReadAllBytes` 0.31 s; `RenderDiffHistory` 0.38 s; `ParseMarkdownBlocks` 0.10 s.
- **152-turn (496 MB + 73 MB of agents), traced Default render, 14.6 s:** `ParseTranscriptJsonl` 10.1 s (69 %) —
  `ScrubLargeBase64Payloads` 4.4 s, of which `std::string::append` and its regrowth 2.8 s: the scrub reserves a quarter of
  the input for its output (`out.reserve(n / 4 + 64)`, "image-heavy files shrink drastically"), and a transcript whose
  images are a small part regrows a ~500 MB string four or five times, copying it each time; the JSON DOM 5.1 s
  (`Parser::Str` 2.9 s); `ReadAllBytes` 1.6 s; `RenderHistory` 3.4 s (`AttachAgents` 1.6 s, `ParseTurns` 0.9 s); the DOM's
  destructors ~1 s. Peak working set 2.5 GB.
- So every tab of a giant session costs 10–13 s before its first line shows, even Minimal's 1,604 blocks.

## 6. Once built

The probe changed one word in the first card every 50 ms for 3 s with the whole page built: 13 ms of UI CPU per change
with 25,600 text blocks, 66 ms with 76,800 (0.3–0.5 ms when the card bodies were collapsed). Anything that changes while a
big view is open pays it: the status line, a hover's visual state, the outline's highlight, the jump buttons.

**Scrolling** the built 73-turn Diff view (40 real wheel notches 100 ms apart over the page, `guest\scroll-test.ps1`):
7.2 s, the UI thread busy 7.17 s of it — **179 ms of UI CPU per notch**, the window drawing ~5 frames a second while it
scrolls (each notch's `ViewChanged` updates the jump buttons and the outline's highlight; each frame then pays for every
live element). A WM_NULL right after each notch waited 26 ms (median), 59 ms at most: input is served between the frames,
the frames themselves are what is slow.

## What does not help (measured with the probe)

| Variant (600 cards × 60 lines, 76,800 text blocks) | Build | Gap first → last tenth | One small change | Teardown | Private |
|---|---|---|---|---|---|
| as the overlay builds it | 45.3 s | 80 → 419 ms | 66 ms | 11.8 s | 1,652 MB |
| a composition node per card (`ElementCompositionPreview::GetElementVisual`) | 46.4 s | 75 → 463 ms | 67 ms | 7.3 s | 1,648 MB |
| code cells not selectable | 35.7 s | 84 → 457 ms | 68 ms | 10.8 s | 1,600 MB |
| card bodies built but Collapsed | 4.9 s | 14 → 24 ms | 0.5 ms | 4.4 s | 345 MB |
| one text block per card (no per-line grid) | 8.0 s | 128 → 147 ms | 29 ms | 0.95 s | 689 MB |

At 200 × 60: as built 7.6 s; a composition node per card 6.6 s, per chunk 5.9 s; not selectable 5.4 s; collapsed 1.6 s; one
text block per card 2.1 s. **Splitting the composition tree does not change the curve, and neither does selection:** the
cost follows the number of live elements. Collapsed content is nearly free to keep but still costs its build and its
teardown; content never built costs nothing.

## The owner's picks (2026-12-04)

From one round of drawn options (the comparison table of *What to change*): the main fix **"Virtualize every tab (P1)"**,
and with it the quick wins **"Parse once per open (P5)"**, **"Close without the freeze (P4)"** and **"Budget slices by
lines (P3)"**. Not picked: "An honest status line (P6)" (with P1 a view is ready once its first screen is built, so the
status's render time and the reader's wait become one), "Lazy card bodies", "Big diffs open closed", "Fewer elements per
line".

## The design of the picks (P1 with P3, P4, P5)

The plan the implementation follows, milestone by milestone. Milestones 1-5 are in the code (below; NOT BUILT yet: the
numbers above are still the old, fully built views'): the pure header and its tests, the item model, the overlay on a
virtualized list for every tab - the text levels, the box tabs and the Diff tab - with P3's budget; P4's close needs
nothing more (a view holds a few screens of elements, and the close already hides at once and releases at Low priority);
and P5's one parse per open. Milestone 6 (a build, the kit's queue on worker2) is open.

**The model (P1).** When a view's render lands, its blocks become ITEMS — the units the view realizes or releases: one
top-level block, a whole fold (its summary row and its area's blocks), an empty area's note (its area), and on the Diff
tab a card, a Bash row or a heading (one block each). Everything today's sequential build carries from block to block is
computed once per item, so any item can be built alone: the outermost quote bar's speaker color (today `view.speakerBar`,
set by the last speaker label built), the item's turn number and session heading number, its chain links, its fold area,
its diff card. What a reader changes stays in the model when an item's XAML goes: a fold open or closed (and Expand
all), a card open, Viewed, its revealed lines; a text selection does not survive (accepted: it is per block today too).

**The window (P1).** A new pure header (`TranscriptVirtualList.h`, harness-tested like `VirtualListWindow.h`) keeps every
item's height — MEASURED once the item has been laid out, else ESTIMATED — in a Fenwick tree: the offset of any item and
the item at any offset in O(log n), one height updated in O(log n). The view's content is a top spacer, the realized
items, and a bottom spacer, the spacers as tall as the items they stand for. The plan uses `VirtualListWindow.h`'s two
margins (NEAR: what must exist now; FAR: what is realized when NEAR is not covered), in DIPs. It runs on the view's
`ViewChanged` and its viewport's size change; the difference is realized nearest-first within the per-tick budget (P3)
and released through the sliced teardown (P4). A realized item's first layout records its height; a height that differs
from its estimate ABOVE the reader's anchor moves the offset by the difference (or `ScrollViewer`'s own
`VerticalAnchorRatio` / `CanBeScrollAnchor` anchoring, whichever a probe shows steadier), so the page does not jump.

**The estimates.** Pure, in the same header: a paragraph's characters at the font's average advance against the
viewport's width (line count × line height, plus its gap), a code block's lines (wrapped the same way), a diff card's
header plus its rows at 19 DIPs (only when open), a table's rows, a fold's summary row (or its blocks when open), a
heading's height. A change of width (the ↵ toggle, full screen, a resize) re-estimates every unmeasured item and marks
every measured but released item's height stale; only the realized items are laid out again — bounded by the screen.

**What each feature becomes.**
- The status: no "Laying out N of M"; a view is ready once its first screen is realized.
- Every jump — the outline's turn and file entries, a chain link, a box click's keep-the-turn, ↓ / ↑, the pending
  jumps — scrolls to the target's offset, realizes there, and corrects to the measured place after that layout.
- `_TopTurnNumber` and the outline's highlight read the item at the viewport's top from the tree (no TransformToVisual
  walk over built headings).
- Expand all flips the model's folds: the realized ones are rebuilt, the others re-estimated.
- The caps: no block cap (the model costs an `MdBlock` per block); the parse's character cap rises (the parse runs off
  the UI thread; memory is its limit).
- UI Automation: the realized items only.

**P3 — the per-tick budget.** Realization counts work, not blocks: a diff card counts its lines, a code block its lines,
anything else 1; a tick stops at ~400 units or ~12 ms, whichever comes first, and a card over the budget builds its rows
across ticks. No tick, and no frame after it, holds the UI thread much past ~50 ms.

**P4 — the close.** `Close` hides the overlay at once and moves its views out of the tree into a list torn down at Low
priority, one realized chunk per tick (with P1 there are few); the models go with the last one. A reopen meanwhile builds
fresh views beside it.

**P5 — one parse per open.** The open holds one loaded transcript (its path, size and write time, the parsed lines and
the chain), and every tab's render takes it (`RenderTranscriptTurns` / `RenderTranscriptDiff` over a loaded transcript),
so the second tab costs only its own render; it is released at the close (its memory — ~2 GB for a 500 MB transcript —
stays while the overlay is open: the price of the pick). `ScrubLargeBase64Payloads` reserves the input's size: at most one
copy, never a regrow (as built: no copy at all - it compacts the input in place, below).

**Milestones.** (1) `TranscriptVirtualList.h` + its harness tests; (2) the item model and the realization for the text
levels and box tabs (folds, chain, turn headings, jumps, Expand all, wrap); (3) the Diff tab (cards, outline, Expand);
(4) P3's budget and P4's close; (5) P5; (6) a build, then the kit's queue again on worker2 against the numbers above.

**Milestone 1, as built.** `AgentMaster/TranscriptVirtualList.h` (pure, header-only): `ItemHeights` (the Fenwick tree:
`Assign` the estimates, `Set` a height - a measurement replaces an estimate, an estimate never replaces a measurement
unless forced, a change under 0.05 DIP is none -, `OffsetOf`, `ItemAt`, which steps over zero-height items, so a closed
fold's hidden blocks are never "the item at the top"); `PlanRealizedItems` (the side panel's NEAR / FAR policy in DIPs:
NEAR max(half a viewport, 300), FAR max(a viewport, 600), a kept range trimmed past twice FAR's span); `ItemsAroundItem`
(a jump); `TranscriptSpacersFor`; `AnchorShift`; the growth of a plan one item at a time (`KeptRealizedItems` keeps the
realized items the plan holds while some are on screen, else starts again at the viewport; `NextRealizeStep` grows the
nearer end first, a tie downward); the estimators (`EstimateVisualLines`, `EstimateLinesHeight`). An open fold's blocks are
items of their own (zero-height while it is closed), not one whole-fold item: a fold of 243 calls is virtualized like the
rest. `TestTranscriptVirtualList` (tests_turns.cpp, 95 checks) holds the tree to naive sums over seeded lists, every
equal-height plan to the side panel's `PlanRealizedRows`, the anchor shift to an exact sweep, and the growth to "nearest
first, ending at the plan"; four planted bugs were each caught.

**Milestone 2's pure half, as built.** `AgentMaster/TranscriptItems.h` (pure; it calls MarkdownBlocks' helpers):
`BuildTranscriptItems` makes the old build's walk ONCE, off the UI thread, into items - `Block`, `FoldRow` (a foldable
tool area's row; its blocks follow as `Block` items marked with the fold, zero-height while it is closed; the first one
carries the old fold panel's 3-DIP top margin, `kTranscriptFoldFirstGap`), `EmptyNote` ("no tool calls"; its blocks get
no items), the Diff tab's `DiffCard` / `DiffBashRow` / `DiffHeading` (top-level, outside a fold) and `Closing` (a cut or
failed view's note). Each item carries what the sequential build carried to it: its quote bar's speaker (a heading resets
it, a non-HTML label with a known glyph sets it, recorded after the block's own change), its fold and whether it opens the
fold, its turn number, its session number, whether it is a Session chain row, its gap above, its indent, and its SHAPE (its
hard lines' lengths, so a change of width re-estimates with arithmetic only). The model also lists the folds, the turn
headings, the session headings and the cards. `EstimateTranscriptItemHeight` estimates an item as shown from its shape and
`TranscriptItemMetrics` (the overlay's typography; a closed card is its header bar). The overlay's pure block helpers moved
there too (`TranscriptLabelGlyph`, `TranscriptTurnHeadingNumber`, `IsTranscriptDiffBashRow`, `IsTranscriptDiffCardBlock`,
`TranscriptHeadingFontSize`, `TranscriptMarkerColumnWidth`; the overlay uses them). `TestTranscriptItems`
(tests_markdown.cpp, with cmark) holds the model item by item to a restatement of the old `_BuildNext` walk over an inline
fixture, a Diff tab fixture and all 55 turns goldens.

**Milestones 2-4, the overlay, as built.** `AgentVirtualItems.h` (TerminalApp, header-only XAML): the list every view is -
[top spacer][realized items][bottom spacer] in the view's scroll content; `Tick(budget, units)` plans (`PlanRealizedItems`),
keeps (`KeptRealizedItems`), releases, and grows nearest the viewport first until ~12 ms or 400 units are spent (a card counts
its lines), each new element MEASURED right after its insertion (`Measure` at the viewport's width, or infinite under wrap
off) so the tick pays its text layout and the tree holds its real height at once; every later size change comes through the
element's `SizeChanged`. The reader's place is XAML's own scroll anchoring (`CanBeScrollAnchor` on every realized element,
`VerticalAnchorRatio` 0): it shifts the offset inside `ScrollViewer::ArrangeOverride`, the same layout pass, so a height
correction above the reader never shows for a frame and touch / wheel inertia is not cut off. A jump (`JumpToItem`) goes by
the tree, then corrects to the target's measured place after its layout, the target the anchor meanwhile (`AnchorRequested`);
`JumpToEnd` pins the real end until the last items are measured (~3 s cap); `KeepTopThrough` keeps the top line through a
fold toggle or Expand all. The overlay: `_RenderLevel` makes the items and the Diff tab's card models
(`_PrepareDiffCards`) on the pool thread; `_ApplyLevelRender` hands them to the view's list (`Reset`) - the state is Done at
once (no "Laying out N of M"); `_Pump` ticks the current view; `_BuildItem` draws one item (a block with its item's speaker
bar, a fold row, an empty area's note, a card / Bash row / heading, the closing note); the folds' state lives in
`LevelView::foldOpen`; a card's model keeps open / Viewed / what Expand revealed across its XAML's release
(`_ReleaseDiffCardXaml`, `_ReapplyDiffReveals`; an expansion whose card was released meanwhile is counted in the model);
`_SyncWrapMode` re-estimates instead of re-measuring every block; the chunk panels and the hand-made reading-position walk
(`FindScrollAnchor` / `RestoreScrollAnchor`) are gone. Checked without a build: `cl /Zs` of the overlay and every unit that
includes it, with planted-bug controls.

**Milestone 5 (P5), as built.** `TranscriptTurns` gains a LOADED transcript (`LoadedTranscript`: `load_history()`'s result
with the chain followed, opaque, only read once made) - `LoadTranscriptForRender` loads one, `RenderTranscriptTurnsLoaded` /
`RenderTranscriptDiffLoaded` render it (byte for byte the file renders' text; options with the chain off read the head
alone again, as the file render does). The overlay keeps one per open (`TranscriptLoad`: the load plus the head file's
path, size and last write time, read before the load; a mutex), handed to every view's render: `_TakeLoadedTranscript`
reuses it when the render's transcript is that file, unchanged; otherwise - the open's first render, another file (a fork's
first message), a file that changed (a live session wrote more) - it drops the old load first (never two parsed copies at
once on its account) and loads again, under the lock, so views rendered together make one load. A live session therefore
still parses per tab, as before; a finished one parses once. The overlay's reference goes at the close, ↻ Refresh, a new
conversation and the overlay's destruction (`_DropTranscriptLoad`), always on a pool thread (`_ReleaseTranscriptLoadAsync`):
the last reference to a parsed 500 MB transcript frees ~2 GB of small blocks. The `[transcript] … show` line says how each
render came by its load (` (the transcript loaded in Nms)`, ` (the open's load reused)`), so the kit's queue can read P5
back. `ScrubLargeBase64Payloads` compacts IN PLACE (every elision writes a placeholder shorter than the run it drops, so the
write cursor never passes the bytes still to read): no second buffer, no regrowth - the old copy reserved a quarter of the
input and regrew four or five times on a mostly-text 500 MB transcript (2.8 s of `std::string::append` in a traced 14.6 s
render). Not done (the proposal's other parts): a load kept for a reopen (it would hold ~2 GB after the close), and a DOM
that skips what no view reads. Harness: `TestTranscriptTurnsLoaded` (tests_turns.cpp: one load per fixture rendered at the
five levels, each box tab with no / every / every other box and the Diff tab equals the file render - 165 renders over the
11 fixtures -; 8 threads rendering one load at once reproduce the texts made alone; a missing transcript loads as null; the
chain off renders the head alone) and `TestAnalyzeFootprint`'s in-place check (tests_transcript.cpp: 300 seeded documents of
text, short strings, blobs with and without padding, a blob cut by the end, runs broken by a space, bare digit runs and
quote-dense stretches - byte for byte the old copy-out algorithm's output). Checked without a build: `cl /Zs` of
`TranscriptTurns.cpp` and `ProcessInspect.Content.cpp` at TerminalAppLib's `/W3 /WX` and agentmaster-cli's `/W4 /WX`, of the
overlay and every unit that includes it, with planted-bug controls.

## What to change (proposals; P1, P3, P4 and P5 picked and implemented - NOT BUILT yet)

- **P1 — virtualize the views.** Realize only the blocks near the viewport (a few screens), as the Agent Manager's board and
  tree already do (`VirtualListWindow.h`), or through MUX's `ItemsRepeater` with a `StackLayout` and an element factory over
  the parsed blocks. The build, the per-frame cost, the memory, the close and any UI Automation walk become O(the viewport)
  whatever the session's size, and the 25,000-block / 8 M-character caps can go. The work is in what depends on built
  elements: the outline's and the chain's jumps, the turn headings (`_TopTurnNumber`, the box tabs' keep-the-turn jump),
  the pending card / session jumps, Expand all, the ↓ end-follow, line wrap — each needs an estimated position for an
  unrealized block and a realize-then-scroll. One design for every tab.
- **P2 — the Diff tab's cards build their lines only when needed** (an interim, Diff only): a card's body is built when
  the card comes near the viewport (or on its first open), like GitHub's "Load diff"; the page holds headers until then.
  The probe's collapsed variant bounds what is left: ~10× faster than today even when the bodies are built.
- **P3 — budget a slice by work, not by blocks:** count a diff card as its lines (e.g. at most ~400 lines a slice) and
  build a long card's lines across slices, so no slice and no frame after it holds the UI thread past ~50 ms.
- **P4 — close without the freeze:** hide the overlay at once and tear its views down in slices (a chunk panel per tick at
  Low priority), so a close never stops the windows (with P1 there is little to tear down anyway).
- **P5 — parse once per open:** one `LoadHistory` result shared by every tab of the open (and kept for a reopen while the
  file's size and time are unchanged), so a second tab costs only its render; `ScrubLargeBase64Payloads` reserves the
  input's size (or measures the elided bytes first) instead of a quarter of it; the DOM skips what no view reads (big
  `toolUseResult` payloads), or a line is parsed only when a view asks for it.
- **P6 — say the truth:** the status line's time is the reader's wait (the click to the last block built), and a
  `[transcript] <sid8> built <name>: N blocks in X` line logs the build's end (today's line logs the render only).
- **P7 — fewer elements per diff line:** e.g. one text block per hunk (a RichTextBlock with a paragraph per line and a
  hanging indent keeps the numbers level with each line's first visual line; the bands drawn per run), the probe's one-text
  variant: 5.7× faster build, 2.4× less memory, a 12× cheaper teardown.

## Measure again

```
# this PC: pick, pack, upload (tools/transcript-perf/README.md has every step)
python -I tools/transcript-perf/scan_sessions.py 50
python -I tools/transcript-perf/pack_sessions.py <scratch>\sessions.zip <project>/<sid> ...
# the guest (a worker2 desktop): C:\perf\run.ps1 -Key <sid8> -Level diff -Label <name> [-Etw], or batch.ps1 over a queue
# this PC: the trace
dotnet run tools/transcript-perf/etlprof.cs -- Q:\etl-traces\<name>.etl Q:\etl-traces\reports\<name> --focus "HWCompTreeNodeWinRT::UpdateTreeChildren"
# the XAML experiment
cmd /c tools\xaml-comptree-probe\build.cmd   # then matrix.ps1 in a desktop
```
