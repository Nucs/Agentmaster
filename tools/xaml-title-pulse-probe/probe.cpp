// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster's proof (README.md) of what a pulsing title DRAWS: the app's own AgentTitlePulse (AgentAmbientAnimation.cpp,
// compiled here unchanged) on a real TextBlock in a XAML island, its brightness read back from the window's own picture
// (PrintWindow, full content) while it runs. XAML's Opacity property says nothing about it: it keeps the still value while a
// composition animation runs.
//
// It holds the fact the pulse is built around: an element's FIRST LOADED HANDLER, added while it is on screen already, turns
// XAML's FrameworkElement::IsLoaded to FALSE until the element leaves the tree and comes back, or the handler is removed. (An
// element whose earlier Loaded handler was already raised is not affected.) The first form of the pulse asked IsLoaded after
// adding its handlers, and never moved on a tab or a card the user could see.
//
// The window is off every monitor and never activated, so a run never touches the user's desktop. Build: build.cmd.

#include "pch.h"

#include "AgentAmbientAnimation.h"
#include "AgentCatchLog.h"
#include "AgentStatusColors.h"

#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace winrt::Windows::UI::Xaml::Hosting;
using namespace winrt::TerminalApp::implementation;

namespace
{
    constexpr int kWidth = 640;
    constexpr int kHeight = 200;

    // The probe's window, whose picture is measured.
    HWND g_hwnd = nullptr;
    // The window's brightness with the title at rest: every reading is a share of it.
    double g_full = 1.0;
    // The stages that did not draw what they must: the exit code.
    int g_failed = 0;

    // Run the thread's message loop for `ms` milliseconds, so XAML gets its layout, Loaded and frame ticks.
    //   ms - how long; the loop sleeps 2 ms between empty polls. Throws nothing.
    void Pump(int ms) noexcept
    {
        const auto end = GetTickCount64() + static_cast<ULONGLONG>(ms);
        MSG msg{};
        do
        {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(2);
        } while (GetTickCount64() < end);
    }

    // The window's mean brightness now, 0..255. White text on black, so it is proportional to the text's drawn opacity.
    //   returns - the mean of the green channel. Throws nothing; a refused capture reads as 0.
    double Brightness() noexcept
    {
        const HDC screen = GetDC(nullptr);
        const HDC dc = CreateCompatibleDC(screen);
        BITMAPINFO info{};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), kWidth, -kHeight, 1, 32, BI_RGB };
        void* bits = nullptr;
        const HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        double sum = 0;
        if (bitmap && bits)
        {
            const HGDIOBJ old = SelectObject(dc, bitmap);
            PrintWindow(g_hwnd, dc, 2 /* PW_RENDERFULLCONTENT: the composition's own output, animations included */);
            GdiFlush();
            const auto* pixels = static_cast<const uint8_t*>(bits);
            for (int i = 0; i < kWidth * kHeight; ++i)
            {
                sum += pixels[i * 4 + 1];
            }
            SelectObject(dc, old);
        }
        DeleteObject(bitmap);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        return sum / (kWidth * kHeight);
    }

    // What a stage must draw.
    enum class Look
    {
        Full, // the title at rest: steady at full
        Pulsing, // between ~25 % and full, crossing the middle at least three times in the 2.7 s watched (a cycle is 1.3 s)
        Dimmed, // steady at half: written while Windows' animation effects are off
    };

    // Watch the title for a while and judge what was drawn, one line per stage.
    //   stage - its name.
    //   look  - what it must draw.
    // Returns nothing; a stage that draws anything else is counted in g_failed. Throws nothing.
    void Expect(const char* stage, Look look) noexcept
    {
        double low = 9;
        double high = 0;
        int crossings = 0;
        bool above = true;
        bool first = true;
        const auto end = GetTickCount64() + (look == Look::Pulsing ? 2700u : 400u);
        while (GetTickCount64() < end)
        {
            Pump(25);
            const double share = Brightness() / g_full;
            low = std::min(low, share);
            high = std::max(high, share);
            const bool now = share > 0.625; // the middle of the pulse's 0.25 .. 1
            crossings += (!first && now != above) ? 1 : 0;
            above = now;
            first = false;
        }
        const bool ok = look == Look::Pulsing ? (low > 0.20 && low < 0.32 && high > 0.93 && crossings >= 3) :
                        look == Look::Dimmed  ? (low > 0.46 && high < 0.54) :
                                                (low > 0.97 && high < 1.03);
        g_failed += ok ? 0 : 1;
        printf("%s  %-52s drawn at %3.0f%% .. %3.0f%%, %d half-swings\n", ok ? "ok  " : "FAIL", stage, low * 100, high * 100, crossings);
    }

    // Judge one plain fact.
    //   what - the fact, as it must be. ok - whether it holds. Throws nothing.
    void ExpectTrue(const char* what, bool ok) noexcept
    {
        g_failed += ok ? 0 : 1;
        printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    }

    // A title as a tab or a card shows it: white, large enough to measure. Throws what XAML element creation throws.
    TextBlock MakeTitle()
    {
        TextBlock title;
        title.Text(L"am context menu");
        title.FontSize(64);
        title.Foreground(SolidColorBrush{ Windows::UI::Colors::White() });
        return title;
    }
}

int main()
{
    init_apartment(apartment_type::single_threaded);
    const auto manager = WindowsXamlManager::InitializeForCurrentThread();

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AgentmasterTitlePulseProbe";
    RegisterClassW(&wc);
    // Shown, or the composition would have nothing to draw — but outside every monitor, never activated, not in the taskbar.
    g_hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"probe", WS_POPUP, -32000, -32000, kWidth, kHeight, nullptr, nullptr, wc.hInstance, nullptr);
    DesktopWindowXamlSource source;
    const auto native = source.as<IDesktopWindowXamlSourceNative>();
    check_hresult(native->AttachToWindow(g_hwnd));
    HWND island = nullptr;
    check_hresult(native->get_WindowHandle(&island));
    SetWindowPos(island, nullptr, 0, 0, kWidth, kHeight, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);

    // A side panel card's band: the area that holds the title, or — once the card has a tag or a pin — a grid that holds it.
    Grid root;
    root.Background(SolidColorBrush{ Windows::UI::Colors::Black() });
    Grid bandArea;
    root.Children().Append(bandArea);
    auto title = MakeTitle();
    bandArea.Children().Append(title);
    source.Content(root);
    // Until the first picture is there and stands still: a cold start took more than 0.7 s once.
    double last = -1.0;
    for (int i = 0; i < 100 && (g_full <= 1.0 || g_full != last); ++i)
    {
        last = g_full;
        Pump(100);
        g_full = Brightness();
    }
    if (g_full <= 1.0)
    {
        printf("FAIL  nothing is drawn within 10 s (a session without a desktop?)\n");
        return 2;
    }
    Expect("at rest", Look::Full);

    // THE FACT, on an element of its own.
    {
        Border other;
        root.Children().Append(other);
        Pump(200);
        const bool before = other.IsLoaded();
        const auto token = other.Loaded([](const auto&, const auto&) {});
        const bool after = other.IsLoaded();
        other.Loaded(token);
        ExpectTrue("IsLoaded turns false when a Loaded handler is added to an element on screen", before && !after);
        root.Children().RemoveAt(1);
    }

    std::shared_ptr<AgentTitlePulse> pulse;
    AgentSetTitlePulse(pulse, bandArea, title, true);
    Expect("written, a title on screen already", Look::Pulsing);
    const auto* const same = pulse.get();
    AgentSetTitlePulse(pulse, bandArea, title, true);
    ExpectTrue("a re-assert keeps the running pulse", same == pulse.get());
    AgentSetTitlePulse(pulse, bandArea, title, false);
    ExpectTrue("ended: the pulse is dropped", !pulse);
    Pump(120);
    Expect("ended", Look::Full);

    AgentSetTitlePulse(pulse, bandArea, title, true);
    Expect("written again, the title never left the screen", Look::Pulsing);

    // The card gets its first tag: the title changes its parent within one tick (TerminalPage::_SidePanelEnsureBandGrid).
    Grid bandGrid;
    bandArea.Children().RemoveAt(0);
    bandArea.Children().Append(bandGrid);
    bandGrid.Children().Append(title);
    Pump(60);
    Expect("moved to another parent meanwhile", Look::Pulsing);

    // The card is scrolled out of the realized rows and back.
    bandGrid.Children().RemoveAt(0);
    Pump(300);
    bandGrid.Children().Append(title);
    Pump(100);
    Expect("out of the tree and back meanwhile", Look::Pulsing);
    AgentSetTitlePulse(pulse, bandArea, title, false);
    Pump(120);
    Expect("ended", Look::Full);

    // A card made while its title is being written: the pulse exists before its title is in the tree.
    bandGrid.Children().RemoveAt(0);
    title = MakeTitle();
    AgentSetTitlePulse(pulse, bandArea, title, true);
    bandGrid.Children().Append(title);
    Pump(100);
    Expect("written, a title made for a new card", Look::Pulsing);
    AgentSetTitlePulse(pulse, bandArea, title, false);
    Pump(120);
    Expect("ended", Look::Full);

    g_probeAnimationsEnabled = false;
    AgentSetTitlePulse(pulse, bandArea, title, true);
    Pump(120);
    Expect("written, Windows' animation effects off", Look::Dimmed);
    AgentSetTitlePulse(pulse, bandArea, title, false);
    Pump(120);
    Expect("ended", Look::Full);
    g_probeAnimationsEnabled = true;

    // A page torn down mid-pulse drops it without Stop: nothing may keep it alive, and the title's handlers find nothing.
    AgentSetTitlePulse(pulse, bandArea, title, true);
    Pump(200);
    const std::weak_ptr<AgentTitlePulse> dropped = pulse;
    pulse.reset();
    ExpectTrue("dropped without Stop: freed (no cycle through its handlers)", dropped.expired());
    bandGrid.Children().RemoveAt(0);
    Pump(150);
    bandGrid.Children().Append(title);
    Pump(150);
    ExpectTrue("no exception was swallowed", ::Agentmaster::g_probeCaught == 0);

    printf(g_failed ? "%d FAILED\n" : "ALL OK\n", g_failed);
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(g_failed ? 1 : 0)); // the island's teardown proves nothing here
}
