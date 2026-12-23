# xaml-tooltip-detach-probe

The proof behind crash #8 of [`HANDOVER_tab-tooltip.md`](../../doc/agentmaster/HANDOVER_tab-tooltip.md) §9 (2026-12-05):
production died with XAML's fail-fast `0xC000027B` 44 ms after the user closed a session from its side-panel card,
when the pointer entered that card (still listed). The dump's fatal stowed error was system XAML's
`DirectUI::ToolTipService::OnOwnerPointerEntered` returning `E_UNEXPECTED` at `tooltipservice_partial.cpp:1477`: the
card, a tooltip OWNER, had no tooltip any more. The card's own `PointerEntered` handler (the rich tooltip host's hover
hook, added before the tooltip was attached) had just taken it off (`_UpdateSidePanelCardToolTip` → `Clear()` →
`SetToolTip(card, nullptr)`), and XAML still called ToolTipService's handler from the list it captured when the raise
began.

This probe checks that mechanism, and the fix (`AgentSessionToolTipHost::Detach` takes the tooltip off one dispatcher
tick later), in a real XAML island under a real mouse. Each case runs in its own process: a case that reproduces the
crash ends its process with `0xC000027B`, so the exit code is the verdict.

| Case | What the case's handler does | Expected |
|---|---|---|
| `control` | nothing (it only counts the raise) | survives, the tooltip OPENS: the setup reaches ToolTipService |
| `entered-null` | the owner's `PointerEntered` handler, added BEFORE the tooltip, sets it to null | `0xC000027B`: production's crash |
| `entered-null-late` | the same handler added AFTER the tooltip (ToolTipService's runs first) | survives |
| `entered-replace` | null, then a new ToolTip at once (the tab's `ClearAgentToolTip` + `_UpdateToolTip`) | survives |
| `entered-deferred` | the null handed to the dispatcher, applied only while the owner still carries that ToolTip (the fix) | survives, detached, never opened |
| `onto-child-null` | as `entered-null`, the pointer landing straight on the owner's child (a card's title) | `0xC000027B` |
| `onto-child-deferred` | the same, deferred | survives, detached, never opened |
| `child-null` | a CHILD's `PointerEntered` handler nulls the OWNER's tooltip (the tag ribbon's suspend) | survives |
| `exited-null` | the owner's `PointerExited` handler nulls (the floating tip host's close) | survives |
| `gotfocus-null` | a Button owner's `GotFocus` handler nulls, the Button focused by the keyboard state | `0xC000027B` |
| `gotfocus-deferred` | the same, deferred | survives, detached |

## Files

| File | What it is |
|---|---|
| `probe.cpp` | a C++/WinRT console exe hosting a visible XAML island: `probe.exe <case> [report]`; it attaches a ToolTip to the owner (a Grid with a Border child, or a Button), registers the case's handler, moves the mouse with `SendInput` (or focuses the Button), and reports what ran, whether the owner still carries a tooltip, whether one opened, and `SURVIVED` |
| `probe.manifest` | the compatibility manifest an unpackaged exe needs to host a XAML island (`maxversiontested` 10.0.18362) |
| `build.cmd` | builds `probe.exe` OUTSIDE the source tree: `build.cmd [output folder]`, default `Q:\tmp\xaml-tooltip-detach-probe`; copies `run.ps1` beside it |
| `run.ps1` | the guest-side runner: every case in turn, its exit code and report in `summary.txt`; it turns off WER's crash dialog and keeps a dump of each crash (heap included) in `dumps\` |

## Run

⚠ It **moves the real mouse**: run it only on a disposable desktop (the claude-desktops fleet, `os="windows"`), never on a
screen someone uses.

```bash
cmd //c "K:\source\Agentmaster\tools\xaml-tooltip-detach-probe\build.cmd"
# copy Q:\tmp\xaml-tooltip-detach-probe\probe.exe + run.ps1 into the desktop's persist folder (Z: in the guest), then
# in the guest: copy both to C:\probe, and start the runner in the interactive session:
#   launch("powershell -NoProfile -ExecutionPolicy Bypass -File C:\probe\run.ps1")
#   wait_for(file="C:/probe/report-gotfocus-deferred.txt")       # the last case; ~80 s
#   read C:\probe\summary.txt; decode a dump with the debug-dumps skill's dumpstowed (the guest's XAML PDB: its URL)
```

## What it printed (2026-12-05, a Tiny11 25H2 desktop on the worker, Windows 10.0.26200, Windows.UI.Xaml.dll 10.0.26100.7171)

```
== control : exit 0x00000000
   after: the owner carries its original tooltip; opened 1; deferred ran 0, detached 0
== entered-null : exit 0xC000027B
== entered-null-late : exit 0x00000000
   after: the owner carries no tooltip; opened 0; deferred ran 0, detached 0
== entered-replace : exit 0x00000000
   after: the owner carries another tooltip; opened 1; deferred ran 0, detached 0
== entered-deferred : exit 0x00000000
   after: the owner carries no tooltip; opened 0; deferred ran 1, detached 1
== onto-child-null : exit 0xC000027B
== onto-child-deferred : exit 0x00000000
   raises: owner entered 0 (source the owner) + 1 (source its child), ...
   after: the owner carries no tooltip; opened 0; deferred ran 1, detached 1
== child-null : exit 0x00000000
   raises: owner entered 0 (source the owner) + 0 (source its child), child entered 1, ...
   after: the owner carries no tooltip; opened 0; deferred ran 0, detached 0
== exited-null : exit 0x00000000
   after: the owner carries no tooltip; opened 0; deferred ran 0, detached 0
== gotfocus-null : exit 0xC000027B
== gotfocus-deferred : exit 0x00000000
   after: the owner carries no tooltip; opened 0; deferred ran 1, detached 1
```

The three crash dumps, decoded with `dumpstowed` and the guest's own `windows.ui.xaml.pdb`: each holds one stowed
`E_UNEXPECTED` (0x8000FFFF), at `DirectUI::ToolTipService::OnOwnerPointerEntered` `tooltipservice_partial.cpp:1477`
(`entered-null`, `onto-child-null` — the very function and line of production's dump, on XAML 10.0.26100.9818) and at
`DirectUI::ToolTipService::OnOwnerGotFocus` line 1773 (`gotfocus-null`).

- **The crash is reproduced, and it is order-dependent:** nulling an owner's tooltip inside its own `PointerEntered`
  is fatal when the handler was added before the tooltip (`entered-null`, `onto-child-null`), harmless after
  (`entered-null-late`). The rich tooltip host always adds its hover hook before it attaches the tooltip.
- **`GotFocus` is the same trap** (`gotfocus-null`): its handler (`OnOwnerGotFocus`) has the same check.
- **What is safe:** replacing the tooltip (`entered-replace`: the handler still running finds the new one, which then
  opens), nulling it from a child's handler (`child-null`: entering a child raises no `PointerEntered` on the owner —
  the owner counted no raise), nulling it on a pointer exit (`exited-null`: that handler reads no tooltip).
- **The fix works:** the deferred detach (`entered-deferred`, `onto-child-deferred`, `gotfocus-deferred`) survives,
  takes the tooltip off a tick later, and the tooltip never opens (the framework's automatic open waits the hover
  delay; the detach cancels it).
- One more fact the first run showed: moving from the owner's body onto its child raised no second `PointerEntered` on
  the owner (no bubbling into an element the pointer is already in).
