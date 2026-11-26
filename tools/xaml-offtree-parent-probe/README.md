# xaml-offtree-parent-probe

The proof behind CLAUDE.md's Gotcha *`VisualTreeHelper::GetParent` is null off the live tree* and the 2026-11-26 fix of
[`SIDE_PANEL.md` §2i *Settings over the tab*](../../doc/agentmaster/SIDE_PANEL.md): in system XAML (Windows.UI.Xaml,
the XAML Agentmaster runs on), `VisualTreeHelper::GetParent` and `FrameworkElement::Parent` answer **null** for an element
whose ancestors are out of the live tree, although the element is still in its panel's `Children`. Code that asks the tree
which panel holds an element, takes it out of that panel and appends it elsewhere, therefore removes nothing and the
append throws `0x800F1000` "Element is already the child of another element".

That is how the side panel's `⋯ ▸ Settings` failed every time in production 0.8.0.18 (built from 911912c7f):
`AgentManagerContent::_MoveSettingsLayer` asked `GetParent` for the settings layer's panel, the Agent Manager page's
`_root`, which is out of the live tree whenever a tab is on screen. `hooks.log` showed
`[exc] ShowSettingsOverlayIn: the cog could not be shown over the window: swallowed winrt::hresult_error hr=0x800F1000
msg="Element is already the child of another element."` at each click, and the throw site symbolized to the
`Append` in `_MoveSettingsLayer`. The fix asks `_root.Children()` first.

## Files

| File | What it is |
|---|---|
| `probe.cpp` | a C++/WinRT console exe hosting a hidden, off-screen XAML island with the chain `area > tabContent > root > layer` (TerminalPage's `ContentArea`, `TabContent`, the page's `_root`, the cog's overlay); it reports each stage and runs the move both ways |
| `probe.manifest` | the compatibility manifest an unpackaged exe needs to host a XAML island (`maxversiontested` 10.0.18362) |
| `build.cmd` | builds `probe.exe` OUTSIDE the source tree: `build.cmd [output folder]`, default `Q:\tmp\xaml-offtree-parent-probe` |

## Run

```bash
cmd //c "K:\source\Agentmaster\tools\xaml-offtree-parent-probe\build.cmd"
/q/tmp/xaml-offtree-parent-probe/probe.exe
```

From Git Bash, give `cmd` the script's absolute path (the Bash tool's environment sets
`NoDefaultCurrentDirectoryInExePath`). The window is hidden, never activated and off-screen: a run never touches the desktop.

## What it printed (2026-11-26, Windows 11 26200)

```
1 page never shown             GetParent=null   Parent()=null   inRoot=1 inArea=0 loaded=0 xamlRoot=0
1 page never shown             (tree alone)   move FAILED hr=0x800F1000 Element is already the child of another element.
2a page shown                  GetParent=root   Parent()=root   inRoot=1 inArea=0 loaded=1 xamlRoot=1
2b page hidden                 GetParent=null   Parent()=null   inRoot=1 inArea=0 loaded=0 xamlRoot=1
2b page hidden                 (tree alone)   move FAILED hr=0x800F1000 Element is already the child of another element.
3 page on screen               GetParent=root   Parent()=root   inRoot=1 inArea=0 loaded=1 xamlRoot=1
3 page on screen               (tree alone)   move OK
1 page never shown             GetParent=null   Parent()=null   inRoot=1 inArea=0 loaded=0 xamlRoot=0
1 page never shown             (children)     move OK
2a page shown                  GetParent=root   Parent()=root   inRoot=1 inArea=0 loaded=1 xamlRoot=1
2b page hidden                 GetParent=null   Parent()=null   inRoot=1 inArea=0 loaded=0 xamlRoot=1
2b page hidden                 (children)     move OK
3 page on screen               GetParent=root   Parent()=root   inRoot=1 inArea=0 loaded=1 xamlRoot=1
3 page on screen               (children)     move OK
```

- The tree names the parent only while the chain is live (stages 2a and 3).
- Once the page is swapped out (2b), both reads answer null while `inRoot` stays 1.
- The layer even keeps a `XamlRoot` after the swap (2b `xamlRoot=1`), so a `XamlRoot` is no sign that the tree can be walked.
- "(tree alone)" is the move before the fix and "(children)" the move since. Only the latter works in every stage.
