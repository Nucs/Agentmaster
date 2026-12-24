# xaml-title-pulse-probe

What a pulsing title DRAWS (AI_TITLES.md §13, *The pulse*): the app's own `AgentTitlePulse`
([`AgentAmbientAnimation.cpp`](../../src/cascadia/TerminalApp/AgentAmbientAnimation.cpp), compiled here unchanged) on a real
`TextBlock` in a XAML island, its brightness read back from the window's picture while it runs. XAML's `Opacity` property says
nothing about it: it keeps the still value while a composition animation runs. Run it after any change to that class.

It is also the proof behind CLAUDE.md's Gotcha *Adding a `Loaded` handler to an element on screen turns its `IsLoaded()`
false*: in system XAML, an element with no earlier `Loaded` handler answers `IsLoaded() == false` from the moment it gets one
until it leaves the live tree and comes back (or the handler is removed). An element whose earlier handler was already raised
— a `TabViewItem`, a control that wires its own in its constructor — is not affected.

The first form of the pulse added its handlers and then asked `IsLoaded()`. It passed every compile check and never moved on a
tab or a card the user could see: exactly the two places it was made for.

## Files

| File | What it is |
|---|---|
| `probe.cpp` | the stages: a title on screen already, written again, moved to another parent within one tick (a card's first tag), out of the tree and back (a scroll), a title made for a new card, Windows' animation effects off, dropped without `Stop` — each judged by what was drawn; exit code 0 = all as they must be |
| `standins\` | the headers `AgentAmbientAnimation.cpp` includes, without the app: `pch.h`, `AgentCatchLog.h` (prints and counts swallowed exceptions), `AgentStatusColors.h` (the animation switch, set by the probe and never by Windows) |
| `probe.manifest` | the compatibility manifest an unpackaged exe needs to host a XAML island (`maxversiontested` 10.0.18362) |
| `build.cmd` | builds `probe.exe` OUTSIDE the source tree: `build.cmd [output folder]`, default `Q:\tmp\xaml-title-pulse-probe` |

## Run

```bash
cmd //c "K:\source\Agentmaster\tools\xaml-title-pulse-probe\build.cmd"
/q/tmp/xaml-title-pulse-probe/probe.exe
```

About 20 s. The window is outside every monitor, never activated and not in the taskbar; it is shown, because a hidden window
has no picture to measure, so it needs a session with a desktop.

## What it printed (2026-12-24, Windows 11 26200)

```
ok    at rest                                              drawn at 100% .. 100%, 0 half-swings
ok    IsLoaded turns false when a Loaded handler is added to an element on screen
ok    written, a title on screen already                   drawn at  25% ..  98%, 4 half-swings
ok    a re-assert keeps the running pulse
ok    ended: the pulse is dropped
ok    ended                                                drawn at 100% .. 100%, 0 half-swings
ok    written again, the title never left the screen       drawn at  25% ..  99%, 4 half-swings
ok    moved to another parent meanwhile                    drawn at  25% ..  98%, 4 half-swings
ok    out of the tree and back meanwhile                   drawn at  25% .. 100%, 4 half-swings
ok    ended                                                drawn at 100% .. 100%, 0 half-swings
ok    written, a title made for a new card                 drawn at  25% ..  98%, 4 half-swings
ok    ended                                                drawn at 100% .. 100%, 0 half-swings
ok    written, Windows' animation effects off              drawn at  50% ..  50%, 0 half-swings
ok    ended                                                drawn at 100% .. 100%, 0 half-swings
ok    dropped without Stop: freed (no cycle through its handlers)
ok    no exception was swallowed
ALL OK
```

With the first form's one line (`_title.IsLoaded()` in place of `_inTree`), three stages fail: *a title on screen already*,
*written again* and *animation effects off* are drawn at 100 %, still.
