// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster's proof (README.md) behind UI_THREAD.md §20f, item 3 of the UI-thread list (the owner's pick "The loop feeds
// both watches"): the two pointer watches leave XAML's routed PointerMoved and are fed from the thread's message loop.
// That design rests on three facts of system XAML (Windows.UI.Xaml, the XAML Agentmaster runs on), checked here in a real
// XAML island under a real mouse:
//
//   1. UIElement::RemoveHandler with the SAME boxed handler object takes a handledEventsToo PointerMoved handler off the
//      pointer's path — and with a NEW box of the same delegate it does not. Nothing in Agentmaster removed a boxed
//      handler before; NonClientIslandWindow.h even said "XAML offers no reliable removal of a boxed handler".
//   2. The thread's own message loop retrieves every WM_POINTERUPDATE of a mouse moving over the island (the process calls
//      EnableMouseInPointer, as WindowsTerminal's main.cpp does), GetAncestor(msg.hwnd, GA_ROOT) names the island's
//      top-level window, and the message's point, turned into the island's DIPs (ScreenToClient on the island's own HWND,
//      divided by its DPI scale), is the point XAML hands its handlers (GetCurrentPoint(nullptr)) — and, less an element's
//      cached offset, the point relative to that element (GetCurrentPoint(element)).
//   3. What each handler on the path costs per move: DispatchMessage's time for one WM_POINTERUPDATE with 3, 2, 1 and 0
//      routed handlers on the pointer's path.
//
// The element chain stands for Agentmaster's: `root` (NonClientIslandWindow's _rootGrid, the tab row's watch) > `area`
// (TerminalPage's ContentArea, the side panel's watch; a 40-DIP top margin stands for the tab row's own row) > `term` (a
// TermControl: it marks its moves Handled, which is why both watches register with handledEventsToo).
//
// It MOVES THE REAL MOUSE (SendInput): run it only on a disposable desktop (the claude-desktops fleet), never on a screen
// someone uses. Build: build.cmd. Run: probe.exe [report file] — the report also goes to stdout.

#include <windows.h>
#include <windowsx.h>
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>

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
    /// <summary>The report file (beside stdout); null until main opens it.</summary>
    FILE* g_report = nullptr;

    /// <summary>Print one line to stdout and the report, flushed at once (a run that dies keeps what it printed).</summary>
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

    /// <summary>How often each routed handler ran (one count per raise).</summary>
    struct HandlerCounts
    {
        long root{ 0 };
        long area{ 0 };
        long term{ 0 };
    };
    HandlerCounts g_handlers;

    /// <summary>What the thread's own message loop saw of the pointer moves (fact 2) and what dispatching them cost (fact 3).</summary>
    struct LoopCounts
    {
        long seen{ 0 }; // WM_POINTERUPDATE retrieved by this thread's PeekMessage
        long rootIsOurs{ 0 }; // ... whose GetAncestor(msg.hwnd, GA_ROOT) is the probe's top-level window
        long mouse{ 0 }; // ... whose pointer is a mouse (GetPointerType)
        long inContact{ 0 }; // ... flagged in contact (a button held: none expected, the probe only hovers)
        long pointIsCursor{ 0 }; // ... whose lParam point equals GetCursorPos (screen pixels)
        double dispatchUs{ 0.0 }; // DispatchMessage's time summed over them, microseconds
    };
    LoopCounts g_loop;

    /// <summary>The class names of the windows the moves were addressed to (the first two different ones).</summary>
    wchar_t g_firstClass[128]{};
    wchar_t g_secondClass[128]{};

    /// <summary>The probe's top-level window and the island's own HWND (the DesktopWindowXamlSource's).</summary>
    HWND g_top = nullptr;
    HWND g_island = nullptr;
    LARGE_INTEGER g_qpcFrequency{};

    /// <summary>
    /// The point of the move being dispatched, as the message loop computes it for the island (fact 2): the message's
    /// screen point, ScreenToClient on the island's HWND, divided by the island's DPI scale. Set before DispatchMessage;
    /// the handlers that run inside it compare XAML's own points with it.
    /// </summary>
    bool g_loopPointValid = false;
    float g_loopDipX = 0.0f;
    float g_loopDipY = 0.0f;

    /// <summary>The area's offset in the island's DIPs, read once after layout (TransformToVisual(nullptr)): the "cached offset".</summary>
    float g_areaOffsetX = 0.0f;
    float g_areaOffsetY = 0.0f;

    /// <summary>How many handler points matched the loop's point (within half a DIP), per comparison kind.</summary>
    struct PointChecks
    {
        long rootCompared{ 0 };
        long rootMatched{ 0 }; // GetCurrentPoint(nullptr) == the loop's island DIPs
        long areaCompared{ 0 };
        long areaMatched{ 0 }; // GetCurrentPoint(area) == the loop's island DIPs less the cached offset
        double worstRootDelta{ 0.0 };
        double worstAreaDelta{ 0.0 };
    };
    PointChecks g_points;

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

    /// <summary>
    /// Run the thread's queue for `ms` milliseconds. Every WM_POINTERUPDATE is examined the way Agentmaster's loop would
    /// (fact 2) and its DispatchMessage timed (fact 3); every other message is dispatched as usual.
    /// </summary>
    /// <param name="ms">How long; the wait between empty polls is MsgWaitForMultipleObjects of at most 2 ms.</param>
    void Pump(int ms) noexcept
    {
        const auto end = GetTickCount64() + static_cast<ULONGLONG>(ms);
        MSG msg{};
        for (;;)
        {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message != WM_POINTERUPDATE)
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                    continue;
                }
                ++g_loop.seen;
                if (GetAncestor(msg.hwnd, GA_ROOT) == g_top)
                {
                    ++g_loop.rootIsOurs;
                }
                wchar_t cls[128]{};
                GetClassNameW(msg.hwnd, cls, 128);
                if (!g_firstClass[0])
                {
                    wcscpy_s(g_firstClass, cls);
                }
                else if (!g_secondClass[0] && wcscmp(cls, g_firstClass) != 0)
                {
                    wcscpy_s(g_secondClass, cls);
                }
                POINTER_INPUT_TYPE type{};
                if (GetPointerType(GET_POINTERID_WPARAM(msg.wParam), &type) && type == PT_MOUSE)
                {
                    ++g_loop.mouse;
                }
                if (IS_POINTER_INCONTACT_WPARAM(msg.wParam))
                {
                    ++g_loop.inContact;
                }
                POINT cursor{};
                GetCursorPos(&cursor);
                POINT at{ GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam) };
                if (cursor.x == at.x && cursor.y == at.y)
                {
                    ++g_loop.pointIsCursor;
                }
                // The loop's own point for the island, in DIPs: what Agentmaster's loop will hand its watches.
                g_loopPointValid = ScreenToClient(g_island, &at) != FALSE;
                const float scale = static_cast<float>(GetDpiForWindow(g_island)) / 96.0f;
                g_loopDipX = static_cast<float>(at.x) / scale;
                g_loopDipY = static_cast<float>(at.y) / scale;
                LARGE_INTEGER a{};
                LARGE_INTEGER b{};
                QueryPerformanceCounter(&a);
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                QueryPerformanceCounter(&b);
                g_loopPointValid = false;
                g_loop.dispatchUs += static_cast<double>(b.QuadPart - a.QuadPart) * 1e6 / static_cast<double>(g_qpcFrequency.QuadPart);
            }
            if (GetTickCount64() >= end)
            {
                return;
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 2, QS_ALLINPUT);
        }
    }

    /// <summary>Move the real mouse to a screen point (physical pixels: the process is per-monitor aware).</summary>
    /// <param name="x">Screen x.</param>
    /// <param name="y">Screen y.</param>
    /// <returns>Whether SendInput took the move.</returns>
    bool MoveMouseTo(int x, int y) noexcept
    {
        const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dx = MulDiv(x - vx, 65535, vw - 1);
        in.mi.dy = MulDiv(y - vy, 65535, vh - 1);
        in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        return SendInput(1, &in, sizeof(in)) == 1;
    }

    /// <summary>
    /// One phase: `moves` mouse moves around `center` (each one dispatched before the next is sent, so none is coalesced),
    /// then one line: the moves sent, what the loop saw, how often each handler ran, and DispatchMessage's mean time.
    /// </summary>
    /// <param name="name">The phase's name in the report.</param>
    /// <param name="center">A screen point over the `term` element.</param>
    /// <param name="moves">How many moves.</param>
    void RunPhase(const char* name, POINT center, int moves) noexcept
    {
        const HandlerCounts h0 = g_handlers;
        const LoopCounts l0 = g_loop;
        int refused = 0;
        for (int i = 0; i < moves; ++i)
        {
            const int dx = (i % 2 == 0) ? -9 : 9;
            const int dy = (i % 3) * 4;
            if (!MoveMouseTo(center.x + dx, center.y + dy))
            {
                ++refused;
            }
            Pump(12);
        }
        Pump(60);
        const long seen = g_loop.seen - l0.seen;
        Say("%-44s moves=%d refused=%d | loop: seen=%ld rootIsOurs=%ld mouse=%ld inContact=%ld pointIsCursor=%ld | raised: root=%ld area=%ld term=%ld | dispatch %.1f us/move\n",
            name,
            moves,
            refused,
            seen,
            g_loop.rootIsOurs - l0.rootIsOurs,
            g_loop.mouse - l0.mouse,
            g_loop.inContact - l0.inContact,
            g_loop.pointIsCursor - l0.pointIsCursor,
            g_handlers.root - h0.root,
            g_handlers.area - h0.area,
            g_handlers.term - h0.term,
            seen > 0 ? (g_loop.dispatchUs - l0.dispatchUs) / static_cast<double>(seen) : 0.0);
    }
}

int wmain(int argc, wchar_t** argv)
{
    _wfopen_s(&g_report, argc > 1 ? argv[1] : L"pointer-probe.txt", L"w");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // As WindowsTerminal/main.cpp: the mouse arrives as WM_POINTER* messages.
    EnableMouseInPointer(TRUE);
    QueryPerformanceFrequency(&g_qpcFrequency);
    init_apartment(apartment_type::single_threaded);
    try
    {
        const auto xamlManager = WindowsXamlManager::InitializeForCurrentThread();

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = ProbeWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"AgentmasterPointerProbe";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&wc);
        g_top = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"Agentmaster pointer probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 80, 80, 900, 640, nullptr, nullptr, wc.hInstance, nullptr);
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

        // root (the tab row's watch) > area (the side panel's watch; its top margin stands for the tab row's own row) >
        // term (a terminal: it marks every move Handled).
        Grid root;
        Grid area;
        area.Margin(Thickness{ 0, 40, 0, 0 });
        Border term;
        term.Background(SolidColorBrush{ winrt::Windows::UI::Colors::DarkSlateGray() });
        area.Children().Append(term);
        root.Children().Append(area);
        source.Content(root);

        const auto termToken = term.PointerMoved([](const WinrtInspectable&, const PointerRoutedEventArgs& e) {
            ++g_handlers.term;
            e.Handled(true);
        });
        const PointerEventHandler rootDelegate{ [](const WinrtInspectable&, const PointerRoutedEventArgs& e) {
            ++g_handlers.root;
            if (g_loopPointValid)
            {
                // Fact 2: XAML's point for the island's root equals the loop's island DIPs.
                const auto p = e.GetCurrentPoint(nullptr).Position();
                const double d = std::hypot(static_cast<double>(p.X - g_loopDipX), static_cast<double>(p.Y - g_loopDipY));
                ++g_points.rootCompared;
                g_points.rootMatched += d <= 0.5 ? 1 : 0;
                g_points.worstRootDelta = d > g_points.worstRootDelta ? d : g_points.worstRootDelta;
            }
        } };
        const PointerEventHandler areaDelegate{ [](const WinrtInspectable& sender, const PointerRoutedEventArgs& e) {
            ++g_handlers.area;
            if (g_loopPointValid)
            {
                // Fact 2: XAML's point relative to the area equals the loop's island DIPs less the area's cached offset.
                const auto p = e.GetCurrentPoint(sender.as<UIElement>()).Position();
                const double d = std::hypot(static_cast<double>(p.X - (g_loopDipX - g_areaOffsetX)), static_cast<double>(p.Y - (g_loopDipY - g_areaOffsetY)));
                ++g_points.areaCompared;
                g_points.areaMatched += d <= 0.5 ? 1 : 0;
                g_points.worstAreaDelta = d > g_points.worstAreaDelta ? d : g_points.worstAreaDelta;
            }
        } };
        const WinrtInspectable rootBox = box_value(rootDelegate);
        const WinrtInspectable areaBox = box_value(areaDelegate);
        root.AddHandler(UIElement::PointerMovedEvent(), rootBox, true);
        area.AddHandler(UIElement::PointerMovedEvent(), areaBox, true);

        SetForegroundWindow(g_top);
        Pump(1500); // first layout and render
        const auto offset = area.TransformToVisual(nullptr).TransformPoint(winrt::Windows::Foundation::Point{ 0.0f, 0.0f });
        g_areaOffsetX = offset.X;
        g_areaOffsetY = offset.Y;
        Say("island dpi=%u class(top)=AgentmasterPointerProbe area offset=(%.1f, %.1f) DIPs\n", GetDpiForWindow(g_island), offset.X, offset.Y);

        POINT center{ client.right / 2, client.bottom / 2 + 20 };
        ClientToScreen(g_top, &center);

        RunPhase("0 warm-up (3 handlers)", center, 30);
        RunPhase("1 three handlers: term, area, root", center, 300);
        root.RemoveHandler(UIElement::PointerMovedEvent(), rootBox);
        RunPhase("2 root removed with ITS box", center, 300);
        area.RemoveHandler(UIElement::PointerMovedEvent(), box_value(areaDelegate));
        RunPhase("3 area 'removed' with a NEW box", center, 300);
        area.RemoveHandler(UIElement::PointerMovedEvent(), areaBox);
        RunPhase("4 area removed with ITS box (term only)", center, 300);
        root.AddHandler(UIElement::PointerMovedEvent(), rootBox, true);
        RunPhase("5 root added again (same box)", center, 300);
        root.RemoveHandler(UIElement::PointerMovedEvent(), rootBox);
        term.PointerMoved(termToken);
        RunPhase("6 no handler at all", center, 300);
        root.AddHandler(UIElement::PointerMovedEvent(), rootBox, true);
        area.AddHandler(UIElement::PointerMovedEvent(), areaBox, true);
        RunPhase("7 root + area again (no term handler)", center, 300);

        Say("move classes: first=%ls second=%ls\n", g_firstClass, g_secondClass[0] ? g_secondClass : L"(none)");
        Say("points: root %ld/%ld matched (worst %.2f DIP), area %ld/%ld matched (worst %.2f DIP)\n",
            g_points.rootMatched,
            g_points.rootCompared,
            g_points.worstRootDelta,
            g_points.areaMatched,
            g_points.areaCompared,
            g_points.worstAreaDelta);
        Say("done\n");
        DestroyWindow(g_top);
        Pump(200);
        source.Close();
        xamlManager.Close();
    }
    catch (const hresult_error& e)
    {
        Say("FAILED hr=0x%08X %ls\n", static_cast<unsigned>(e.code()), e.message().c_str());
        return 1;
    }
    if (g_report)
    {
        fclose(g_report);
    }
    return 0;
}
