# xaml-comptree-probe

The experiment behind [`TRANSCRIPT_PERF.md`](../../doc/agentmaster/TRANSCRIPT_PERF.md) *What does not help*: is the
transcript overlay's Diff-tab cost XAML's, and which change removes it? A WPR trace of production 0.8.0.21 opening a
73-turn session's Diff tab (worker2, 2026-12-04) put 82 % of the UI thread's 129 s in XAML's frame — 45 % in
`HWCompTreeNodeWinRT::UpdateTreeChildren`, a cost that rose with every line built — and ~5 % in Agentmaster's own code.
This probe rebuilds that page alone in a real XAML island (system XAML, `Windows.UI.Xaml`), with the overlay's own pump (a
Low-priority slice of at least 16 blocks or 12 ms) and its card shape (`_BuildDiffCard` / `_BuildDiffCardBody` /
`_MakeDiffLines`: a header with a Button and a CheckBox, a grid row and two text blocks per line, bands per +/- run), and
measures per variant:

- **the build:** wall time, the UI thread's CPU, the probe's own slice time, and the GAP between slices (the frames'
  layout, render and composition) — its mean per tenth of the build shows a per-frame O(N) as a steady rise;
- **one small change once built:** a word in the first card every 50 ms for 3 s, the UI thread's CPU per change;
- **the teardown:** `Children().Clear()` of the whole page, then the time until Low-priority work runs again;
- the private bytes built and after.

Variants: `--comp-card` (`ElementCompositionPreview::GetElementVisual` on each card: a composition node per card),
`--comp-chunk` (the same per chunk panel), `--no-selection` (code cells without `IsTextSelectionEnabled`), `--collapsed`
(card bodies built but Collapsed), `--one-text` (one code text block per card, no per-line grid).

## Files

| File | What it is |
|---|---|
| `probe.cpp` | a C++/WinRT console exe hosting a visible XAML island (1600 × 1000); one line of results per run (appended to `--report`) |
| `probe.manifest` | the compatibility manifest an unpackaged exe needs to host a XAML island (`maxversiontested` 10.0.18362) |
| `build.cmd` | builds `probe.exe` OUTSIDE the source tree: `build.cmd [output folder]`, default `Q:\tmp\xaml-comptree-probe` |
| `matrix.ps1` | runs the probe once per variant (one process each) in a desktop, then writes `<report>.done` |

## Run

It opens a window and needs no input, but it holds the UI thread for minutes at the big sizes: run it on a disposable
desktop (the claude-desktops fleet, `os="windows"`), never on a screen someone uses.

```bash
cmd //c "K:\source\Agentmaster\tools\xaml-comptree-probe\build.cmd"
# copy Q:\tmp\xaml-comptree-probe\probe.exe and matrix.ps1 into the desktop (its persist folder, Z: in the guest), then:
#   Start-Process powershell -WindowStyle Hidden -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',
#     'C:\probe\matrix.ps1','-Cards','600','-Rows','60','-Report','C:\probe\matrix-600x60.txt',
#     '-Variants','base|;comp-card|--comp-card;collapsed|--collapsed'
# and poll for C:\probe\matrix-600x60.txt.done
probe.exe --label NAME --cards 600 --rows 60 [--paras 4] [--chunk 200] [variant flags] [--report FILE]
```

⚠ Pass `matrix.ps1`'s variants as ONE `;`-separated string: `powershell -File` binds an array argument as its first element
only.

## What it printed (2026-12-04, a Tiny11 25H2 desktop on worker2, 8 vCPU, no GPU)

```
base-200x60          elements=1000 textblocks=25600 | build 7.6 s wall,  gap first10% 68.9 ms, last10% 135.5 ms | at rest 13.0 ms/change | teardown Clear 1054 ms, idle 1706 ms | 605 MB
comp-card-200x60     elements=1000 textblocks=25600 | build 6.6 s wall,  gap 74.8 -> 111.3 ms                     | 18.0 ms | 1154 / 1311 ms | 605 MB
comp-chunk-200x60    elements=1000 textblocks=25600 | build 5.9 s wall,  gap 79.2 -> 104.7 ms                     | 15.6 ms | 1015 / 1171 ms | 626 MB
no-selection-200x60  elements=1000 textblocks=25600 | build 5.4 s wall,  gap 61.7 -> 126.7 ms                     | 20.3 ms |  981 / 1634 ms | 599 MB
collapsed-200x60     elements=1000 textblocks=25600 | build 1.6 s wall,  gap 12.5 -> 14.3 ms                      |  0.3 ms |  583 /  638 ms | 128 MB
one-text-200x60      elements=1000 textblocks=1800  | build 2.1 s wall                                          |  5.2 ms |  196 /  262 ms | 338 MB

base-600x60          elements=3000 textblocks=76800 | build 45.3 s wall, gap 79.8 -> 414.8 ms (by tenth: 80 93 120 143 175 231 291 383 403 419)
                                                       at rest 65.9 ms/change | teardown Clear 6834 ms, idle 11776 ms | 1652 MB built, 447 MB after
comp-card-600x60     build 46.4 s, gap 74.5 -> 462.3 ms | 67.4 ms | 6630 / 7334 ms | 1648 MB
no-selection-600x60  build 35.7 s, gap 84.3 -> 455.2 ms | 67.7 ms | 5985 / 10807 ms | 1600 MB
collapsed-600x60     build 4.9 s,  gap 13.6 -> 23.6 ms  |  0.5 ms | 4280 / 4449 ms | 345 MB
one-text-600x60      build 8.0 s,  gap 127.7 -> 122.8 ms | 29.2 ms | 748 / 953 ms | 689 MB
```

A WPR trace of `base` at 400 × 60 (19.9 s) shows the app's signature: `HWCompTreeNodeWinRT::UpdateTreeChildren` rising from
~20 to ~650 ms of each second while the render walk (~400 ms/s) and layout (~200 ms/s) stay flat, and the teardown spent in
`DirectComposition::CVisualMarshaler::RemoveChild`.

**What it shows:** the cost follows the number of LIVE elements; splitting the composition tree (a node per card or per
chunk) and dropping selection do not change the curve; collapsed content is nearly free to keep (its build and teardown
still cost), content never built costs nothing, and fewer elements per line (one text block per card) cut the build 5.7×.
