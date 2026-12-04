# xaml-pointer-watch-probe

The proof behind [`UI_THREAD.md` §20f](../../doc/agentmaster/UI_THREAD.md) — item 3 of the UI-thread list, the owner's
pick "The loop feeds both watches": the side panel's collapsed-card watch and the auto-hiding tab row's watch leave XAML's
routed `PointerMoved` and are fed from the thread's message loop instead. That design rests on three facts of system XAML
(Windows.UI.Xaml), each checked here in a real XAML island under a real mouse:

1. `UIElement::RemoveHandler` takes a `handledEventsToo` `PointerMoved` handler off the pointer's path. Nothing in
   Agentmaster had removed a boxed handler before, and `NonClientIslandWindow.h` said XAML offered no reliable removal.
2. The thread's own message loop retrieves every `WM_POINTERUPDATE` of a mouse moving over the island (the process calls
   `EnableMouseInPointer`, as `WindowsTerminal/main.cpp` does); `GetAncestor(msg.hwnd, GA_ROOT)` names the island's
   top-level window; and the message's point turned into the island's DIPs (`ScreenToClient` on the island's own HWND,
   divided by its DPI scale) is the point XAML gives its handlers — and, less an element's cached offset, the point
   relative to that element.
3. What each handler on the path costs per move.

The chain stands for Agentmaster's: `root` (`NonClientIslandWindow`'s `_rootGrid`, the tab row's watch) > `area`
(`TerminalPage`'s `ContentArea`, the side panel's watch; a 40-DIP top margin stands for the tab row's own row) > `term`
(a terminal, which marks every move Handled).

## Files

| File | What it is |
|---|---|
| `probe.cpp` | a C++/WinRT console exe hosting a visible XAML island; it moves the mouse with `SendInput` in eight phases, adding and removing handlers between them, and reports what the loop saw, how often each handler ran and `DispatchMessage`'s time per move |
| `probe.manifest` | the compatibility manifest an unpackaged exe needs to host a XAML island (`maxversiontested` 10.0.18362) |
| `build.cmd` | builds `probe.exe` OUTSIDE the source tree: `build.cmd [output folder]`, default `Q:\tmp\xaml-pointer-watch-probe` |

## Run

⚠ It **moves the real mouse**: run it only on a disposable desktop (the claude-desktops fleet, `os="windows"`), never on a
screen someone uses.

```bash
cmd //c "K:\source\Agentmaster\tools\xaml-pointer-watch-probe\build.cmd"
# copy Q:\tmp\xaml-pointer-watch-probe\probe.exe into the desktop (its persist folder, Z: in the guest), then in the guest:
#   launch("C:/probe/probe.exe C:/probe/report.txt", wait_for_window="Agentmaster pointer probe")
# the report is readable once the probe exited (~35 s)
```

## What it printed (2026-12-04, a Tiny11 25H2 desktop on worker2, Windows 10.0.26200, 96 DPI)

```
island dpi=96 class(top)=AgentmasterPointerProbe area offset=(0.0, 40.0) DIPs
0 warm-up (3 handlers)                    moves=30  | loop: seen=30  rootIsOurs=30  mouse=30  inContact=0 pointIsCursor=30  | raised: root=30  area=30  term=30  | dispatch 1549.8 us/move
1 three handlers: term, area, root        moves=300 | loop: seen=300 rootIsOurs=300 mouse=300 inContact=0 pointIsCursor=300 | raised: root=300 area=300 term=300 | dispatch 312.3 us/move
2 root removed with ITS box               moves=300 | loop: seen=300 rootIsOurs=300 ...                                     | raised: root=0   area=300 term=300 | dispatch 274.0 us/move
3 area 'removed' with a NEW box           moves=300 | loop: seen=300 rootIsOurs=300 ...                                     | raised: root=0   area=0   term=300 | dispatch 196.4 us/move
4 area removed with ITS box (term only)   moves=300 | loop: seen=300 rootIsOurs=300 ...                                     | raised: root=0   area=0   term=300 | dispatch 185.7 us/move
5 root added again (same box)             moves=300 | loop: seen=300 rootIsOurs=300 ...                                     | raised: root=300 area=0   term=300 | dispatch 248.3 us/move
6 no handler at all                       moves=300 | loop: seen=300 rootIsOurs=300 ...                                     | raised: root=0   area=0   term=0   | dispatch 179.4 us/move
7 root + area again (no term handler)     moves=300 | loop: seen=300 rootIsOurs=300 ...                                     | raised: root=300 area=300 term=0   | dispatch 280.9 us/move
move classes: first=Windows.UI.Input.InputSite.WindowClass second=(none)
points: root 930/930 matched (worst 0.02 DIP), area 930/930 matched (worst 0.02 DIP)
```

(Every phase sent its moves without a refusal; the columns the excerpt leaves out read the same as phase 1's.)

- **Fact 1 holds, more broadly than needed:** `RemoveHandler` with the handler's own box stops it (phase 2), and so does
  a NEW box of the same delegate (phase 3: XAML compares the delegate, not the box). A removed handler added again with
  the same box runs again (phase 5).
- **Fact 2 holds:** the loop retrieved all 2,130 moves, each addressed to the island's input window
  (`Windows.UI.Input.InputSite.WindowClass`) whose root is the probe's top-level window; each carried the cursor's
  screen point; and the loop's point matched XAML's own in all 930 comparisons (worst 0.02 DIP), for the root and for
  the 40-DIP-down `area` through a cached offset.
- **Fact 3, the cost:** with only the terminal's handler a move dispatches in 186 µs, with none in 179 µs; each of the
  two `AddHandler` watches adds 60-90 µs (phases 2, 5 and 7 against 4 and 6). The terminal's own handler — a plain event
  on the element the move hit — costs ~7 µs. These are a VM's numbers (software rendering); production's machine is
  faster, but the shape is the audit's: the watches registered on ancestors with `handledEventsToo` are what a move
  pays for.
