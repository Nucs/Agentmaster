// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster's proof (README.md) that system XAML's VisualTreeHelper::GetParent — and FrameworkElement::Parent — answer
// NULL for an element whose ancestors are OUT OF THE LIVE TREE, although the element still sits in its panel's Children,
// so a move that asks the tree for the panel to take an element out of, then appends it elsewhere, throws 0x800F1000
// "Element is already the child of another element".
//
// It is the chain behind SIDE_PANEL.md §2i "Settings over the tab", rebuilt in a hidden XAML island:
//     area (TerminalPage's ContentArea, live) > tabContent (TabContent) > root (the Agent Manager page's _root) > layer
// where `layer` stands for the settings cog's overlay. The page's root is in the live tree only while the page is on
// screen; a tab swaps it out (_tabContent.Children().Clear()). Each stage prints what the two parent reads answer, whether
// the layer is still in root's Children, IsLoaded and whether it has a XamlRoot, and then runs the move as
// AgentManagerContent::_MoveSettingsLayer did before 2026-11-26 (GetParent's panel, then Append), and as it does since
// (root's Children first, then GetParent).
//
// The window is hidden, never activated and off-screen, so a run never touches the user's desktop. Build: build.cmd.

#include <windows.h>
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <cstdio>

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace winrt::Windows::UI::Xaml::Hosting;

namespace
{
    // Run the thread's message loop for `ms` milliseconds, so XAML gets its layout and Loaded ticks between the stages.
    //   ms      - how long; the loop sleeps 5 ms between empty polls.
    //   returns - nothing. Throws nothing.
    void Pump(int ms) noexcept
    {
        const auto end = GetTickCount64() + static_cast<ULONGLONG>(ms);
        MSG msg{};
        while (GetTickCount64() < end)
        {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(5);
        }
    }

    // The probe's element chain. `area` is set as the island's content once; each scenario makes a fresh root + layer.
    struct Chain
    {
        Grid area{ nullptr };
        Grid tabContent{ nullptr };
        Grid root{ nullptr };
        Grid layer{ nullptr };

        // Name `o` by its place in the chain: the probe's whole output vocabulary.
        //   o       - an element a parent read answered; null allowed.
        //   returns - "null", "root", "tabContent", "area", or "other". Throws nothing in practice (identity compares).
        const char* Who(const DependencyObject& o) const
        {
            if (!o)
            {
                return "null";
            }
            if (o == root)
            {
                return "root";
            }
            if (o == tabContent)
            {
                return "tabContent";
            }
            if (o == area)
            {
                return "area";
            }
            return "other";
        }

        // Print one stage's facts about the layer (see the file header).
        //   stage   - the stage's label.
        //   returns - nothing. Throws what the XAML reads throw (never in practice).
        void Report(const char* stage) const
        {
            uint32_t at = 0;
            const bool inRoot = root.Children().IndexOf(layer, at);
            const bool inArea = area.Children().IndexOf(layer, at);
            printf("%-30s GetParent=%-6s Parent()=%-6s inRoot=%d inArea=%d loaded=%d xamlRoot=%d\n",
                   stage,
                   Who(VisualTreeHelper::GetParent(layer)),
                   Who(layer.Parent()),
                   inRoot ? 1 : 0,
                   inArea ? 1 : 0,
                   layer.IsLoaded() ? 1 : 0,
                   layer.XamlRoot() ? 1 : 0);
        }

        // The move into `area`, as _MoveSettingsLayer made it: out of the panel the visual tree names, then Append.
        //   asksChildrenFirst - true: ask root's Children first (the 2026-11-26 fix); false: the visual tree alone (before).
        //   stage             - the stage's label.
        //   returns           - nothing; prints "move OK" or the hresult and message of the failure, and takes the layer
        //                       back out of `area` on success so the next scenario starts clean. Throws nothing.
        void Move(bool asksChildrenFirst, const char* stage) const
        {
            try
            {
                bool removed = false;
                if (asksChildrenFirst)
                {
                    uint32_t from = 0;
                    if (root.Children().IndexOf(layer, from))
                    {
                        root.Children().RemoveAt(from);
                        removed = true;
                    }
                }
                if (!removed)
                {
                    if (const auto parent = VisualTreeHelper::GetParent(layer))
                    {
                        if (const auto panel = parent.try_as<Panel>())
                        {
                            uint32_t from = 0;
                            if (panel.Children().IndexOf(layer, from))
                            {
                                panel.Children().RemoveAt(from);
                            }
                        }
                    }
                }
                area.Children().Append(layer);
                printf("%-30s %-14s move OK\n", stage, asksChildrenFirst ? "(children)" : "(tree alone)");
                uint32_t at = 0;
                if (area.Children().IndexOf(layer, at))
                {
                    area.Children().RemoveAt(at);
                }
            }
            catch (const hresult_error& e)
            {
                printf("%-30s %-14s move FAILED hr=0x%08X %ls\n", stage, asksChildrenFirst ? "(children)" : "(tree alone)", static_cast<unsigned>(e.code()), e.message().c_str());
            }
        }

        // A fresh page root holding a fresh layer, collapsed like a closed cog (_BuildSettingsOverlay). Throws what XAML
        // element creation throws (never in practice).
        void NewPage()
        {
            root = Grid{};
            layer = Grid{};
            layer.Visibility(Visibility::Collapsed);
            root.Children().Append(layer);
        }

        // Put the page on screen in tabContent's place (_ShowManagerPage's content swap), then let XAML lay it out.
        void ShowPage()
        {
            tabContent.Children().Clear();
            tabContent.Children().Append(root);
            Pump(400);
        }

        // Put a tab's content in the page's place (_UpdatedSelectedTab's content swap): the page leaves the live tree.
        void ShowTab()
        {
            tabContent.Children().Clear();
            tabContent.Children().Append(Grid{});
            Pump(400);
        }
    };
}

int main()
{
    init_apartment(apartment_type::single_threaded);
    const auto manager = WindowsXamlManager::InitializeForCurrentThread();

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AgentmasterXamlOffTreeParentProbe";
    RegisterClassW(&wc);
    // Hidden, never activated and off-screen: the probe must not touch the user's desktop. The xamlRoot column still shows
    // whether the chain is in the island's live tree.
    const HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"probe", WS_POPUP, -32000, -32000, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);

    DesktopWindowXamlSource source;
    const auto native = source.as<IDesktopWindowXamlSourceNative>();
    check_hresult(native->AttachToWindow(hwnd));
    HWND island = nullptr;
    check_hresult(native->get_WindowHandle(&island));
    SetWindowPos(island, nullptr, 0, 0, 640, 480, SWP_SHOWWINDOW | SWP_NOACTIVATE);

    Chain c;
    c.area = Grid{};
    c.tabContent = Grid{};
    c.area.Children().Append(c.tabContent);
    source.Content(c.area);
    Pump(400);

    for (const bool asksChildrenFirst : { false, true })
    {
        // 1: the page never on screen (a window whose Agent Manager page was never shown).
        c.NewPage();
        c.Report("1 page never shown");
        c.Move(asksChildrenFirst, "1 page never shown");

        // 2: the page shown, then a tab swapped in (production 0.8.0.18, 2026-11-26: ▾ ▸ Agentmaster settings showed the
        //    page and its cog at 06:58:00, the Home jump-back returned to the tab at 06:58:23, and ⋯ ▸ Settings at 06:59:26
        //    failed with "Element is already the child of another element").
        c.NewPage();
        c.ShowPage();
        c.Report("2a page shown");
        c.ShowTab();
        c.Report("2b page hidden");
        c.Move(asksChildrenFirst, "2b page hidden");

        // 3: the move while the page is on screen (the control: the tree names a LIVE parent).
        c.NewPage();
        c.ShowPage();
        c.Report("3 page on screen");
        c.Move(asksChildrenFirst, "3 page on screen");
    }

    DestroyWindow(hwnd);
    return 0;
}
