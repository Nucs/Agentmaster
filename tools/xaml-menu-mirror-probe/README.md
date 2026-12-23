# xaml-menu-mirror-probe

The proof behind the notification card's right-click menu ([`NOTIFICATIONS.md`](../../doc/agentmaster/NOTIFICATIONS.md)
§11.5, *The card's right click*) and CLAUDE.md's Gotcha *A menu belongs to the window of the element it is attached to*:
what system XAML (Windows.UI.Xaml, the XAML Agentmaster runs on) allows when a menu built for one window must show in
another.

The card's right click showed nothing in production 0.8.0.19 (built from d2658872f). At each right click `hooks.log`
said `[exc] _ShowTabMenuOnNotificationCard: swallowed winrt::hresult_error hr=0x8000FFFF msg="Cannot change XamlRoot when
it is already set"`: the code gave the TAB's own `MenuFlyout` the card's `XamlRoot`, and a flyout keeps the first root it
gets. This probe shows that a tab menu has its root before it ever opens, because attaching it as the tab's `ContextFlyout`
sets it. It also shows the way that works: a fresh copy shown on the card, whose picks invoke the tab's own items through
their automation peers.

## Files

| File | What it is |
|---|---|
| `probe.cpp` | a C++/WinRT console exe with two hidden, off-screen XAML islands on one thread, a window (a tab's menu as its target's `ContextFlyout`) and a card; it runs the stages below and prints each result |
| `probe.manifest` | the compatibility manifest an unpackaged exe needs to host a XAML island (`maxversiontested` 10.0.18362) |
| `build.cmd` | builds `probe.exe` OUTSIDE the source tree: `build.cmd [output folder]`, default `Q:\tmp\xaml-menu-mirror-probe` |

## Run

```bash
cmd //c "K:\source\Agentmaster\tools\xaml-menu-mirror-probe\build.cmd"
/q/tmp/xaml-menu-mirror-probe/probe.exe
```

From Git Bash, give `cmd` the script's absolute path (the Bash tool's environment sets
`NoDefaultCurrentDirectoryInExePath`). Both windows are hidden, never activated and off-screen, and every popup stays
constrained to its island: a run never touches the desktop.

## What it printed (2026-11-28, Windows 11 26200)

```
A0 the tab's menu, never shown                             XamlRoot set=1
A1 the tab's menu shown in the window                      IsOpen=1, open popups in its island: 1
A1 ...closed                                               XamlRoot is the window's=1
A2 its XamlRoot set to the card's                          FAILED hr=0x8000FFFF Cannot change XamlRoot when it is already set
B1 invoke a root item (menu closed)                        OK, Click ran 1 time(s)
B2 invoke a submenu's item (submenu never opened)          OK, Click ran 1 time(s)
B3 invoke a disabled item                                  FAILED hr=0x80040200 The text associated with this error code could not be found.
                                                           (Click ran 0 time(s) before the error)
B4 a check-mark line's peer                                IInvokeProvider=0 IToggleProvider=1
B4 ...Toggle()                                             IsChecked 0 -> 1, Click ran 1 time(s)
C1 a fresh copy given the card's XamlRoot                  OK
C2 the copy shown on the card                              IsOpen=1, open popups in its island: 1
C3 the copy's submenu expanded                             OK, open popups in its island: 2
D1 the tab's menu shown again in the window                IsOpen=1, open popups in its island: 1
D2 the tab's submenu expanded                              OK, open popups in its island: 2
E1 the tab's own submenu line, moved, on the card          IsOpen=1, open popups in its island: 1
E2 ...its submenu expanded on the card                     OK, open popups in its island: 0
E2 ...                                                     window popups: 0 (a submenu left behind there shows 1)
```

What it means:

- **A:** a flyout gets its `XamlRoot` when it is attached to an element of a live tree, so a tab's menu has its window's
  root before it ever opens (A0). Setting another root then throws, at any time (A2).
- **B:** a menu item whose menu is CLOSED still runs its own `Click` when its automation peer is invoked
  (`FrameworkElementAutomationPeer::CreatePeerForElement` → `IInvokeProvider::Invoke`). That holds for a root item and
  for an item inside a submenu that never opened (B1, B2). A disabled item is refused with `UIA_E_ELEMENTNOTENABLED`,
  `0x80040200`, and its `Click` does not run (B3). A check-mark line (`ToggleMenuFlyoutItem`) offers only
  `IToggleProvider`; its `Toggle` flips the check and raises `Click`, exactly like a click (B4).
- **C, D:** a fresh copy that was never shown takes the card's root, opens there and expands its submenu (C). The tab's
  own menu keeps working in its window (D).
- **E:** MOVING the tab's own submenu line into a menu on the card is no way out. The menu opens, but the line's submenu,
  once opened in the window, shows nothing on the card and nothing in the window, and no error is raised. So the card
  shows a COPY of the tab's menu, made of new elements (`AgentMenuMirror.h`), and never moves an element between windows.
