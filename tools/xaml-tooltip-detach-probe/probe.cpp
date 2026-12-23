// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster's proof (README.md) behind the 2026-12-05 production crash: closing a session from its side-panel card,
// then moving the pointer over that card, killed the app with XAML's fail-fast 0xC000027B. The dump showed system
// XAML's DirectUI::ToolTipService::OnOwnerPointerEntered returning E_UNEXPECTED because the card - a tooltip OWNER -
// carried no tooltip any more: Agentmaster's own PointerEntered handler on the card (the rich tooltip host's hover hook)
// had just set the card's ToolTip to null, and XAML still called ToolTipService's handler from the list it captured
// before. This probe reproduces that in a real XAML island under a real mouse, one CASE per process (a fail-fast ends
// the process; its exit code is the verdict), and checks the variants the fix rests on:
//
//   control            no detach: the tooltip opens - the setup really reaches ToolTipService.
//   entered-null       the owner's PointerEntered handler, registered BEFORE the tooltip was attached, sets it to null:
//                      the production crash (expected exit 0xC000027B).
//   entered-null-late  the same handler registered AFTER the attach, so ToolTipService's runs first.
//   entered-replace    the handler replaces the tooltip (null, then a new ToolTip): the tab's ClearAgentToolTip path.
//   entered-deferred   the handler hands the null to the dispatcher (after the raise), detaching only the tooltip it
//                      meant to: the fix. Also checked: the tooltip is gone afterwards and never opened.
//   onto-child-null    the pointer lands straight on the owner's CHILD, and the owner's own PointerEntered handler nulls
//                      (a pointer reaching the card on its title rather than its margin).
//   onto-child-deferred the same, deferred.
//   child-null         a CHILD's PointerEntered handler nulls the OWNER's tooltip (the tag ribbon's suspend).
//   exited-null        the owner's PointerExited handler nulls (the floating tip host's close).
//   gotfocus-null      a Button owner's GotFocus handler nulls, the Button focused by the keyboard state.
//   gotfocus-deferred  the same, deferred.
//
// It MOVES THE REAL MOUSE (SendInput): run it only on a disposable desktop (the claude-desktops fleet), never on a
// screen someone uses. Build: build.cmd. Run: probe.exe <case> [report file] - the report also goes to stdout; run.ps1
// runs every case and collects the exit codes.

#include <windows.h>
#include <unknwn.h>
#include <werapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#pragma comment(lib, "wer.lib")
#pragma comment(lib, "version.lib")

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Input;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace winrt::Windows::UI::Xaml::Hosting;
// The projected IInspectable, named apart from the ABI's ::IInspectable that <unknwn.h> / <inspectable.h> declare.
using WinrtInspectable = winrt::Windows::Foundation::IInspectable;

namespace
{
    /// <summary>Which raise the case's handler acts in.</summary>
    enum class Where
    {
        OwnerEnteredDirect, // the owner's own PointerEntered, the pointer entering the owner itself
        OwnerEnteredViaChild, // the owner's own PointerEntered, the pointer landing straight on the owner's CHILD
        ChildEntered, // the CHILD's PointerEntered handler (it detaches the OWNER's tooltip)
        OwnerExited, // the owner's PointerExited
        OwnerGotFocus, // the owner's GotFocus (the owner is a Button for this one)
    };

    /// <summary>What the case's handler does to the owner's tooltip.</summary>
    enum class Act
    {
        Nothing, // the control
        Null, // ToolTipService::SetToolTip(owner, nullptr) at once (production's Detach)
        Replace, // null, then a NEW ToolTip at once (the tab's ClearAgentToolTip + _UpdateToolTip)
        Deferred, // the null handed to the dispatcher, applied only while the owner still carries that tooltip (the fix)
    };

    /// <summary>Whether the case's handler is registered before or after the tooltip is attached.</summary>
    enum class Order
    {
        HandlerFirst, // registered BEFORE SetToolTip: ToolTipService's own handler comes after it (the production order)
        TooltipFirst, // registered AFTER SetToolTip: ToolTipService's handler runs first
    };

    /// <summary>One case: its name on the command line, what it does, and the outcome expected.</summary>
    struct Case
    {
        const char* name;
        Where where;
        Act act;
        Order order;
        const char* expect;
    };

    const Case kCases[] = {
        { "control", Where::OwnerEnteredDirect, Act::Nothing, Order::HandlerFirst, "survives, the tooltip opens" },
        { "entered-null", Where::OwnerEnteredDirect, Act::Null, Order::HandlerFirst, "0xC000027B (the production crash)" },
        { "entered-null-late", Where::OwnerEnteredDirect, Act::Null, Order::TooltipFirst, "survives" },
        { "entered-replace", Where::OwnerEnteredDirect, Act::Replace, Order::HandlerFirst, "survives" },
        { "entered-deferred", Where::OwnerEnteredDirect, Act::Deferred, Order::HandlerFirst, "survives, detached, never opened" },
        { "onto-child-null", Where::OwnerEnteredViaChild, Act::Null, Order::HandlerFirst, "0xC000027B" },
        { "onto-child-deferred", Where::OwnerEnteredViaChild, Act::Deferred, Order::HandlerFirst, "survives, detached, never opened" },
        { "child-null", Where::ChildEntered, Act::Null, Order::HandlerFirst, "survives" },
        { "exited-null", Where::OwnerExited, Act::Null, Order::HandlerFirst, "survives" },
        { "gotfocus-null", Where::OwnerGotFocus, Act::Null, Order::HandlerFirst, "0xC000027B" },
        { "gotfocus-deferred", Where::OwnerGotFocus, Act::Deferred, Order::HandlerFirst, "survives, detached" },
    };

    /// <summary>The report file (beside stdout); null until wmain opens it.</summary>
    FILE* g_report = nullptr;

    /// <summary>Print one line to stdout and the report, flushed at once: a case that fail-fasts keeps what it printed.</summary>
    /// <param name="format">A printf format.</param>
    void Say(const char* format, ...) noexcept
    {
        va_list args;
        va_start(args, format);
        vfprintf(stdout, format, args);
        va_end(args);
        fflush(stdout);
        if (g_report)
        {
            va_start(args, format);
            vfprintf(g_report, format, args);
            va_end(args);
            fflush(g_report);
        }
    }

    /// <summary>The probe's top-level window and the island's own HWND (the DesktopWindowXamlSource's).</summary>
    HWND g_top = nullptr;
    HWND g_island = nullptr;

    /// <summary>What happened during the case, printed when it survives.</summary>
    struct Tally
    {
        int actedIn = 0; // raises in which the case's handler acted (once at most: it acts on its first match)
        int ownerDirect = 0; // owner PointerEntered raises whose OriginalSource was the owner itself
        int ownerFromChild = 0; // owner PointerEntered raises whose OriginalSource was the child
        int childEntered = 0; // child PointerEntered raises
        int ownerExited = 0; // owner PointerExited raises
        int gotFocus = 0; // owner GotFocus raises
        int opened = 0; // Opened raised by any of the case's tooltips
        int deferredRan = 0; // the deferred detach ran (Act::Deferred)
        int deferredDetached = 0; // ... and found its tooltip still attached, so it detached it
    };
    Tally g_tally;

    /// <summary>The probe's window procedure: a plain top-level window that ends the loop when it is destroyed.</summary>
    LRESULT CALLBACK ProbeWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept
    {
        if (message == WM_DESTROY)
        {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    /// <summary>Run the thread's message queue for `ms` milliseconds (XAML's input, layout, timers and dispatcher work).</summary>
    /// <param name="ms">How long; the wait between empty polls is MsgWaitForMultipleObjects of at most 5 ms.</param>
    void Pump(int ms) noexcept
    {
        const auto end = GetTickCount64() + static_cast<ULONGLONG>(ms);
        MSG msg{};
        for (;;)
        {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (GetTickCount64() >= end)
            {
                return;
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        }
    }

    /// <summary>Move the real mouse to a screen point (physical pixels: the process is per-monitor aware).</summary>
    /// <param name="at">The screen point.</param>
    /// <returns>Whether SendInput took the move.</returns>
    bool MoveMouseTo(POINT at) noexcept
    {
        const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dx = MulDiv(at.x - vx, 65535, vw - 1);
        in.mi.dy = MulDiv(at.y - vy, 65535, vh - 1);
        in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        return SendInput(1, &in, sizeof(in)) == 1;
    }

    /// <summary>
    /// The screen point at a fraction of an element's laid-out size: (0.5, 0.5) is its center, a negative x lies left of it.
    /// </summary>
    /// <param name="element">A laid-out element of the island.</param>
    /// <param name="fx">The fraction of its width.</param>
    /// <param name="fy">The fraction of its height.</param>
    /// <returns>The point in screen pixels (DIPs times the island's DPI scale, from the island's client origin).</returns>
    POINT ScreenPointOf(const FrameworkElement& element, float fx, float fy)
    {
        const auto origin = element.TransformToVisual(nullptr).TransformPoint(winrt::Windows::Foundation::Point{ 0.0f, 0.0f });
        const float scale = static_cast<float>(GetDpiForWindow(g_island)) / 96.0f;
        POINT at{ static_cast<LONG>((origin.X + fx * static_cast<float>(element.ActualWidth())) * scale),
                  static_cast<LONG>((origin.Y + fy * static_cast<float>(element.ActualHeight())) * scale) };
        ClientToScreen(g_island, &at);
        return at;
    }

    /// <summary>Move the mouse to a point, then a few one-pixel jiggles there, dispatching after each move.</summary>
    /// <param name="at">Where to go.</param>
    void GoAndJiggle(POINT at) noexcept
    {
        MoveMouseTo(at);
        Pump(60);
        for (int i = 0; i < 4; ++i)
        {
            MoveMouseTo(POINT{ at.x + ((i % 2 == 0) ? 1 : -1), at.y });
            Pump(30);
        }
    }

    /// <summary>A new ToolTip with a text, counting its Opened raises into the tally.</summary>
    /// <param name="text">Its content.</param>
    /// <returns>The ToolTip.</returns>
    ToolTip MakeToolTip(const wchar_t* text)
    {
        ToolTip tip;
        TextBlock block;
        block.Text(text);
        tip.Content(block);
        tip.Opened([](const WinrtInspectable&, const RoutedEventArgs&) { ++g_tally.opened; });
        return tip;
    }

    /// <summary>Whether the owner still carries any tooltip, and whether it is the one given.</summary>
    /// <param name="owner">The owner.</param>
    /// <param name="original">The tooltip attached at the case's start.</param>
    /// <returns>"no tooltip", "its original tooltip" or "another tooltip".</returns>
    const char* TooltipState(const UIElement& owner, const ToolTip& original)
    {
        const auto now = ToolTipService::GetToolTip(owner);
        if (!now)
        {
            return "no tooltip";
        }
        return now == original ? "its original tooltip" : "another tooltip";
    }

    /// <summary>
    /// Do the case's act to the owner's tooltip, from inside a raise. Null / Replace act at once; Deferred hands the null
    /// to the dispatcher (Normal priority: it runs once the current input dispatch has returned to the message loop) and
    /// applies it only while the owner still carries the tooltip it captured - the fix's identity guard, which keeps a
    /// deferred detach from removing a tooltip attached since (the replace path).
    /// </summary>
    /// <param name="owner">The tooltip's owner.</param>
    /// <param name="act">What to do.</param>
    void ActOnTooltip(const UIElement& owner, Act act)
    {
        ++g_tally.actedIn;
        switch (act)
        {
        case Act::Nothing:
            break;
        case Act::Null:
            ToolTipService::SetToolTip(owner, nullptr);
            break;
        case Act::Replace:
            ToolTipService::SetToolTip(owner, nullptr);
            ToolTipService::SetToolTip(owner, MakeToolTip(L"the replacement tooltip"));
            break;
        case Act::Deferred:
        {
            const auto captured = ToolTipService::GetToolTip(owner);
            const auto weakOwner = make_weak(owner);
            owner.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal, [weakOwner, captured]() {
                ++g_tally.deferredRan;
                const auto o = weakOwner.get();
                if (o && captured && ToolTipService::GetToolTip(o) == captured)
                {
                    ToolTipService::SetToolTip(o, nullptr);
                    ++g_tally.deferredDetached;
                }
            });
            break;
        }
        }
    }

    /// <summary>The version of the system's Windows.UI.Xaml.dll (the XAML under test), as "a.b.c.d".</summary>
    std::string XamlVersion()
    {
        wchar_t path[MAX_PATH]{};
        GetSystemDirectoryW(path, MAX_PATH);
        wcscat_s(path, L"\\Windows.UI.Xaml.dll");
        DWORD ignored = 0;
        const DWORD size = GetFileVersionInfoSizeW(path, &ignored);
        if (size == 0)
        {
            return "?";
        }
        std::string data(size, '\0');
        VS_FIXEDFILEINFO* info = nullptr;
        UINT infoSize = 0;
        if (!GetFileVersionInfoW(path, 0, size, data.data()) || !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &infoSize) || !info)
        {
            return "?";
        }
        char text[64];
        sprintf_s(text, "%u.%u.%u.%u", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS), HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
        return text;
    }
}

/// <summary>Run one case (argv[1]) in a fresh XAML island; write the report (argv[2]) as it goes.</summary>
/// <returns>0 when the case survived; 2 on a usage or setup failure; a fail-fast ends the process with its own code.</returns>
int wmain(int argc, wchar_t** argv)
{
    if (argc < 2)
    {
        printf("usage: probe.exe <case> [report file]\ncases:");
        for (const auto& c : kCases)
        {
            printf(" %s", c.name);
        }
        printf("\n");
        return 2;
    }
    const Case* chosen = nullptr;
    char wanted[64]{};
    WideCharToMultiByte(CP_UTF8, 0, argv[1], -1, wanted, static_cast<int>(sizeof(wanted)), nullptr, nullptr);
    for (const auto& c : kCases)
    {
        if (strcmp(c.name, wanted) == 0)
        {
            chosen = &c;
        }
    }
    if (!chosen)
    {
        printf("unknown case %s\n", wanted);
        return 2;
    }
    _wfopen_s(&g_report, argc > 2 ? argv[2] : L"tooltip-probe.txt", L"w");
    // A fail-fast must end the process quietly: the next case needs the desktop, not a WER dialog.
    WerSetFlags(WER_FAULT_REPORTING_NO_UI);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // As WindowsTerminal/main.cpp: the mouse arrives as WM_POINTER* messages.
    EnableMouseInPointer(TRUE);
    init_apartment(apartment_type::single_threaded);
    Say("case %s: expected %s; Windows.UI.Xaml.dll %s\n", chosen->name, chosen->expect, XamlVersion().c_str());
    try
    {
        const auto xamlManager = WindowsXamlManager::InitializeForCurrentThread();

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = ProbeWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"AgentmasterTooltipProbe";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&wc);
        g_top = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"Agentmaster tooltip probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 80, 80, 900, 640, nullptr, nullptr, wc.hInstance, nullptr);
        if (!g_top)
        {
            Say("CreateWindowExW failed: %lu\n", GetLastError());
            return 2;
        }
        DesktopWindowXamlSource source;
        const auto native = source.as<IDesktopWindowXamlSourceNative>();
        check_hresult(native->AttachToWindow(g_top));
        check_hresult(native->get_WindowHandle(&g_island));
        RECT client{};
        GetClientRect(g_top, &client);
        SetWindowPos(g_island, nullptr, 0, 0, client.right, client.bottom, SWP_SHOWWINDOW);

        // root > owner (a Grid like the side panel's card, or a Button for the focus case) > child (a Border in the owner's
        // right part, like the card's tag ribbon). Every element has a background, so each is a pointer target.
        Grid root;
        root.Background(SolidColorBrush{ winrt::Windows::UI::Colors::DimGray() });
        Grid ownerGrid;
        ownerGrid.Width(420);
        ownerGrid.Height(240);
        ownerGrid.HorizontalAlignment(HorizontalAlignment::Center);
        ownerGrid.VerticalAlignment(VerticalAlignment::Center);
        ownerGrid.Background(SolidColorBrush{ winrt::Windows::UI::Colors::SteelBlue() });
        Border child;
        child.Width(120);
        child.Height(120);
        child.HorizontalAlignment(HorizontalAlignment::Right);
        child.Margin(Thickness{ 0, 0, 30, 0 });
        child.Background(SolidColorBrush{ winrt::Windows::UI::Colors::DarkOrange() });
        ownerGrid.Children().Append(child);
        Button ownerButton;
        ownerButton.Content(box_value(L"focus owner"));
        ownerButton.HorizontalAlignment(HorizontalAlignment::Center);
        ownerButton.VerticalAlignment(VerticalAlignment::Top);
        ownerButton.Margin(Thickness{ 0, 30, 0, 0 });
        root.Children().Append(ownerGrid);
        root.Children().Append(ownerButton);
        source.Content(root);

        SetForegroundWindow(g_top);
        Pump(1500); // first layout and render, before anything is attached
        const bool focusCase = chosen->where == Where::OwnerGotFocus;
        const UIElement owner = focusCase ? UIElement{ ownerButton } : UIElement{ ownerGrid };

        // The case's handler: it acts on its FIRST raise only (and says so first: a case that fail-fasts keeps that line),
        // and counts every raise it sees. The handlers capture the owner they are attached to: a reference cycle the
        // app's code must never make (CLAUDE.md, Gotcha "A handler that captures its own element is never freed"), and
        // harmless here, where the process ends after the one case.
        bool acted = false;
        const Act act = chosen->act;
        const Where where = chosen->where;
        const auto registerHandler = [&]() {
            if (where == Where::OwnerEnteredDirect || where == Where::OwnerEnteredViaChild)
            {
                owner.PointerEntered([&acted, act, owner, child](const WinrtInspectable&, const PointerRoutedEventArgs& e) {
                    const bool fromChild = e.OriginalSource() == child;
                    ++(fromChild ? g_tally.ownerFromChild : g_tally.ownerDirect);
                    if (!acted)
                    {
                        acted = true;
                        Say("acting in the owner's PointerEntered (source: %s)\n", fromChild ? "its child" : "the owner");
                        ActOnTooltip(owner, act);
                    }
                });
            }
            else if (where == Where::ChildEntered)
            {
                child.PointerEntered([&acted, act, owner](const WinrtInspectable&, const PointerRoutedEventArgs&) {
                    ++g_tally.childEntered;
                    if (!acted)
                    {
                        acted = true;
                        Say("acting in the child's PointerEntered\n");
                        ActOnTooltip(owner, act);
                    }
                });
            }
            else if (where == Where::OwnerExited)
            {
                owner.PointerExited([&acted, act, owner](const WinrtInspectable&, const PointerRoutedEventArgs&) {
                    ++g_tally.ownerExited;
                    if (!acted)
                    {
                        acted = true;
                        Say("acting in the owner's PointerExited\n");
                        ActOnTooltip(owner, act);
                    }
                });
            }
            else
            {
                owner.GotFocus([&acted, act, owner](const WinrtInspectable&, const RoutedEventArgs&) {
                    ++g_tally.gotFocus;
                    if (!acted)
                    {
                        acted = true;
                        Say("acting in the owner's GotFocus\n");
                        ActOnTooltip(owner, act);
                    }
                });
            }
        };
        const auto original = MakeToolTip(L"the owner's tooltip");
        if (chosen->order == Order::HandlerFirst)
        {
            registerHandler();
            ToolTipService::SetToolTip(owner, original);
        }
        else
        {
            ToolTipService::SetToolTip(owner, original);
            registerHandler();
        }
        Pump(300);
        Say("armed: the owner carries %s; triggering\n", TooltipState(owner, original));

        // The trigger: the pointer starts left of the owner (on the root), then goes where the case's raise happens.
        const POINT outside = ScreenPointOf(ownerGrid, -0.25f, 0.5f);
        const POINT ownerBody = ScreenPointOf(ownerGrid, 0.2f, 0.5f);
        const POINT childCenter = ScreenPointOf(child, 0.5f, 0.5f);
        GoAndJiggle(outside);
        Pump(300);
        switch (where)
        {
        case Where::OwnerEnteredDirect:
            GoAndJiggle(ownerBody);
            break;
        case Where::OwnerEnteredViaChild:
            // Straight from the root onto the child: the owner is entered by a pointer that lands on its child.
            GoAndJiggle(childCenter);
            break;
        case Where::ChildEntered:
            // Into the owner first (its tooltip's hover starts), then onto the child, whose handler detaches the owner's.
            GoAndJiggle(ownerBody);
            Pump(150);
            GoAndJiggle(childCenter);
            break;
        case Where::OwnerExited:
            GoAndJiggle(ownerBody);
            Pump(150);
            GoAndJiggle(outside);
            break;
        case Where::OwnerGotFocus:
            ownerButton.Focus(FocusState::Keyboard);
            break;
        }
        // Past the system hover time (400 ms by default), so a tooltip that is still attached opens in the control.
        Pump(1500);
        Say("raises: owner entered %d (source the owner) + %d (source its child), child entered %d, owner exited %d, got focus %d; acted %d\n",
            g_tally.ownerDirect,
            g_tally.ownerFromChild,
            g_tally.childEntered,
            g_tally.ownerExited,
            g_tally.gotFocus,
            g_tally.actedIn);
        Say("after: the owner carries %s; opened %d; deferred ran %d, detached %d\n",
            TooltipState(owner, original),
            g_tally.opened,
            g_tally.deferredRan,
            g_tally.deferredDetached);
        Say("SURVIVED\n");
        DestroyWindow(g_top);
        Pump(200);
        source.Close();
        xamlManager.Close();
    }
    catch (const hresult_error& e)
    {
        Say("FAILED hr=0x%08X %ls\n", static_cast<unsigned>(e.code()), e.message().c_str());
        return 2;
    }
    if (g_report)
    {
        fclose(g_report);
    }
    return 0;
}
