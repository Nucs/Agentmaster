// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster's proof (README.md) behind the notification card's right-click menu (NOTIFICATIONS.md §11.5): what system
// XAML (Windows.UI.Xaml, the XAML Agentmaster runs on) allows when a menu built for one window must show in another.
//
// Two hidden, off-screen XAML islands on ONE thread stand for a TerminalPage window (island 1, a tab's MenuFlyout as its
// ContextFlyout) and a notification card (island 2). The stages:
//   A  the production failure of 2026-11-28: the tab's menu shown and closed in island 1, then its XamlRoot set to island
//      2's, as _ShowTabMenuOnNotificationCard did ("Cannot change XamlRoot when it is already set").
//   B  the fix's action path: the tab's own items invoked through their automation peers while their menu is CLOSED (one
//      in the root, one in a submenu never opened, a disabled one) - does each raise its Click?
//   C  the fix's menu: a fresh copy (new elements, never shown) given island 2's XamlRoot and shown there, its submenu
//      expanded through its peer.
//   D  the tab's own menu afterwards: still opens in island 1, its submenu too.
//   E  the road not taken: the tab's submenu line (opened in island 1 in D) MOVED into a fresh menu shown in island 2.
//
// Every popup stays constrained to its island (ShouldConstrainToRootBounds true), so nothing is drawn outside the two
// off-screen windows: a run never touches the user's desktop. Build: build.cmd.

#include <windows.h>
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Automation.Peers.h>
#include <winrt/Windows.UI.Xaml.Automation.Provider.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <cstdio>

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Automation::Peers;
using namespace winrt::Windows::UI::Xaml::Automation::Provider;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Controls::Primitives;
using namespace winrt::Windows::UI::Xaml::Hosting;
using namespace winrt::Windows::UI::Xaml::Media;

namespace
{
    // Run the thread's message loop for `ms` milliseconds, so XAML gets its layout, Loaded and popup ticks between stages.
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

    // One hidden island: a never-activated, off-screen tool window, its XAML source, a root Grid and a Button the menus
    // are shown at (the tab item in island 1, the card in island 2).
    struct Island
    {
        HWND hwnd{ nullptr };
        DesktopWindowXamlSource source{ nullptr };
        Grid root{ nullptr };
        Button target{ nullptr };
    };

    // Make island `name` at the off-screen x offset `dx`.
    //   name    - the window's caption (only for a debugger's window list).
    //   dx      - added to -32000 so the two windows do not overlap.
    //   returns - the island, its content loaded after a 400 ms pump. Throws winrt::hresult_error when the island cannot
    //             attach (the caller lets it end the probe).
    Island MakeIsland(const wchar_t* name, int dx)
    {
        Island i;
        i.hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"AgentmasterXamlMenuMirrorProbe", name, WS_POPUP, -32000 + dx, -32000, 640, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        i.source = DesktopWindowXamlSource{};
        const auto native = i.source.as<IDesktopWindowXamlSourceNative>();
        check_hresult(native->AttachToWindow(i.hwnd));
        HWND inner = nullptr;
        check_hresult(native->get_WindowHandle(&inner));
        SetWindowPos(inner, nullptr, 0, 0, 640, 480, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        i.root = Grid{};
        i.target = Button{};
        i.target.Content(box_value(L"target"));
        i.root.Children().Append(i.target);
        i.source.Content(i.root);
        Pump(400);
        return i;
    }

    // How many popups are open in `root` (a menu is one, an open submenu one more).
    //   root    - the island's XamlRoot.
    //   returns - the count, or -1 when the read fails. Throws nothing.
    int OpenPopups(const XamlRoot& root) noexcept
    {
        try
        {
            return static_cast<int>(VisualTreeHelper::GetOpenPopupsForXamlRoot(root).Size());
        }
        catch (...)
        {
            return -1;
        }
    }

    // Print a failed stage's error.
    //   what - the stage's words.
    //   e    - the error.
    void Failed(const char* what, const hresult_error& e)
    {
        std::printf("%-58s FAILED hr=0x%08X %ls\n", what, static_cast<unsigned>(e.code()), e.message().c_str());
    }

    // Invoke a menu item through its automation peer (IInvokeProvider), as the card's copy hands a pick back to the tab's
    // own item, and print whether its Click ran.
    //   what   - the stage's words.
    //   item   - the item to invoke (its menu may be closed).
    //   clicks - the item's Click counter.
    void InvokeAndReport(const char* what, const MenuFlyoutItem& item, const int& clicks)
    {
        const int before = clicks;
        try
        {
            const auto peer = FrameworkElementAutomationPeer::CreatePeerForElement(item);
            const auto invoke = peer ? peer.try_as<IInvokeProvider>() : nullptr;
            if (!invoke)
            {
                std::printf("%-58s no IInvokeProvider (peer=%d)\n", what, peer ? 1 : 0);
                return;
            }
            invoke.Invoke();
            std::printf("%-58s OK, Click ran %d time(s)\n", what, clicks - before);
        }
        catch (const hresult_error& e)
        {
            Failed(what, e);
            std::printf("%-58s (Click ran %d time(s) before the error)\n", "", clicks - before);
        }
    }

    // Expand a submenu line through its automation peer (IExpandCollapseProvider), the probe's stand-in for a pointer resting
    // on it, then print the island's open popups.
    //   what - the stage's words.
    //   line - the submenu line (its menu open).
    //   root - its island's XamlRoot.
    void ExpandAndReport(const char* what, const MenuFlyoutSubItem& line, const XamlRoot& root)
    {
        try
        {
            const auto peer = FrameworkElementAutomationPeer::CreatePeerForElement(line);
            const auto expand = peer ? peer.try_as<IExpandCollapseProvider>() : nullptr;
            if (!expand)
            {
                std::printf("%-58s no IExpandCollapseProvider\n", what);
                return;
            }
            expand.Expand();
            Pump(300);
            std::printf("%-58s OK, open popups in its island: %d\n", what, OpenPopups(root));
        }
        catch (const hresult_error& e)
        {
            Failed(what, e);
        }
    }

    // Show `menu` at `target` and print whether it opened and how many popups its island has open.
    //   what   - the stage's words.
    //   menu   - the menu.
    //   target - the element it shows at.
    //   root   - the target's island's XamlRoot.
    //   returns - whether the menu reports IsOpen. Throws nothing (a failure is printed).
    bool ShowAndReport(const char* what, const MenuFlyout& menu, const FrameworkElement& target, const XamlRoot& root)
    {
        try
        {
            FlyoutShowOptions options;
            options.Position(winrt::Windows::Foundation::Point{ 10, 10 });
            menu.ShowAt(target, options);
            Pump(300);
            std::printf("%-58s IsOpen=%d, open popups in its island: %d\n", what, menu.IsOpen() ? 1 : 0, OpenPopups(root));
            return menu.IsOpen();
        }
        catch (const hresult_error& e)
        {
            Failed(what, e);
            return false;
        }
    }

    // Hide `menu` and let its close animation end.
    //   menu - the menu. Throws nothing.
    void HideMenu(const MenuFlyout& menu) noexcept
    {
        try
        {
            menu.Hide();
        }
        catch (...)
        {
        }
        Pump(400);
    }
}

int main()
{
    init_apartment(apartment_type::single_threaded);
    const auto manager = WindowsXamlManager::InitializeForCurrentThread();

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AgentmasterXamlMenuMirrorProbe";
    RegisterClassW(&wc);

    // Island 1 = a TerminalPage window, island 2 = a notification card. One thread, like the WindowEmperor's.
    const auto window = MakeIsland(L"probe window", 0);
    const auto card = MakeIsland(L"probe card", 800);

    // The tab's menu: a root item, a submenu line with one item, a disabled item - the shapes the real tab menu has.
    int renameClicks = 0;
    int deactivateClicks = 0;
    int disabledClicks = 0;
    MenuFlyout tabMenu;
    MenuFlyoutItem rename;
    rename.Text(L"Rename tab (F2)");
    rename.Click([&](auto&&, auto&&) { ++renameClicks; });
    tabMenu.Items().Append(rename);
    MenuFlyoutSubItem deactivateLine;
    deactivateLine.Text(L"Deactivate");
    MenuFlyoutItem deactivateTab;
    deactivateTab.Text(L"Deactivate Tab");
    deactivateTab.Click([&](auto&&, auto&&) { ++deactivateClicks; });
    deactivateLine.Items().Append(deactivateTab);
    tabMenu.Items().Append(deactivateLine);
    MenuFlyoutItem grayed;
    grayed.Text(L"Activate Tab");
    grayed.IsEnabled(false);
    grayed.Click([&](auto&&, auto&&) { ++disabledClicks; });
    tabMenu.Items().Append(grayed);
    // A check-mark line (the side panel's menus have them; the tab menu has none today): what invoking it through its
    // peer does to IsChecked and to its Click.
    int toggleClicks = 0;
    ToggleMenuFlyoutItem toggle;
    toggle.Text(L"Scroll to the selected tab");
    toggle.Click([&](auto&&, auto&&) { ++toggleClicks; });
    tabMenu.Items().Append(toggle);
    window.target.ContextFlyout(tabMenu); // like Tab::_CreateContextMenu's TabViewItem().ContextFlyout(menu)

    // A: the production failure.
    std::printf("%-58s XamlRoot set=%d\n", "A0 the tab's menu, never shown", tabMenu.XamlRoot() ? 1 : 0);
    ShowAndReport("A1 the tab's menu shown in the window", tabMenu, window.target, window.root.XamlRoot());
    HideMenu(tabMenu);
    std::printf("%-58s XamlRoot is the window's=%d\n", "A1 ...closed", tabMenu.XamlRoot() == window.root.XamlRoot() ? 1 : 0);
    try
    {
        tabMenu.XamlRoot(card.root.XamlRoot()); // what _ShowTabMenuOnNotificationCard did
        std::printf("%-58s OK\n", "A2 its XamlRoot set to the card's");
    }
    catch (const hresult_error& e)
    {
        Failed("A2 its XamlRoot set to the card's", e);
    }

    // B: the tab's own items invoked while their menu is closed.
    InvokeAndReport("B1 invoke a root item (menu closed)", rename, renameClicks);
    InvokeAndReport("B2 invoke a submenu's item (submenu never opened)", deactivateTab, deactivateClicks);
    InvokeAndReport("B3 invoke a disabled item", grayed, disabledClicks);
    // B4: the check-mark line through each pattern its peer offers.
    try
    {
        const auto peer = FrameworkElementAutomationPeer::CreatePeerForElement(toggle);
        const bool hasInvoke = peer && peer.try_as<IInvokeProvider>();
        const auto togglePattern = peer ? peer.try_as<IToggleProvider>() : nullptr;
        std::printf("%-58s IInvokeProvider=%d IToggleProvider=%d\n", "B4 a check-mark line's peer", hasInvoke ? 1 : 0, togglePattern ? 1 : 0);
        if (togglePattern)
        {
            const bool before = toggle.IsChecked();
            const int clicks = toggleClicks;
            togglePattern.Toggle();
            std::printf("%-58s IsChecked %d -> %d, Click ran %d time(s)\n", "B4 ...Toggle()", before ? 1 : 0, toggle.IsChecked() ? 1 : 0, toggleClicks - clicks);
        }
        if (const auto invoke = peer ? peer.try_as<IInvokeProvider>() : nullptr)
        {
            const bool before = toggle.IsChecked();
            const int clicks = toggleClicks;
            invoke.Invoke();
            std::printf("%-58s IsChecked %d -> %d, Click ran %d time(s)\n", "B4 ...Invoke()", before ? 1 : 0, toggle.IsChecked() ? 1 : 0, toggleClicks - clicks);
        }
    }
    catch (const hresult_error& e)
    {
        Failed("B4 a check-mark line", e);
    }

    // C: a fresh copy shown on the card.
    MenuFlyout copy;
    MenuFlyoutItem copyRename;
    copyRename.Text(rename.Text());
    copy.Items().Append(copyRename);
    MenuFlyoutSubItem copyLine;
    copyLine.Text(deactivateLine.Text());
    MenuFlyoutItem copyDeactivateTab;
    copyDeactivateTab.Text(deactivateTab.Text());
    copyLine.Items().Append(copyDeactivateTab);
    copy.Items().Append(copyLine);
    try
    {
        copy.XamlRoot(card.root.XamlRoot());
        std::printf("%-58s OK\n", "C1 a fresh copy given the card's XamlRoot");
    }
    catch (const hresult_error& e)
    {
        Failed("C1 a fresh copy given the card's XamlRoot", e);
    }
    if (ShowAndReport("C2 the copy shown on the card", copy, card.target, card.root.XamlRoot()))
    {
        ExpandAndReport("C3 the copy's submenu expanded", copyLine, card.root.XamlRoot());
    }
    HideMenu(copy);

    // D: the tab's own menu afterwards, in its window.
    if (ShowAndReport("D1 the tab's menu shown again in the window", tabMenu, window.target, window.root.XamlRoot()))
    {
        ExpandAndReport("D2 the tab's submenu expanded", deactivateLine, window.root.XamlRoot());
    }
    HideMenu(tabMenu);

    // E: the road not taken - the tab's submenu line, opened in the window in D, moved into a fresh menu on the card.
    try
    {
        uint32_t index = 0;
        if (tabMenu.Items().IndexOf(deactivateLine, index))
        {
            tabMenu.Items().RemoveAt(index);
        }
        MenuFlyout moved;
        moved.Items().Append(deactivateLine);
        moved.XamlRoot(card.root.XamlRoot());
        if (ShowAndReport("E1 the tab's own submenu line, moved, on the card", moved, card.target, card.root.XamlRoot()))
        {
            ExpandAndReport("E2 ...its submenu expanded on the card", deactivateLine, card.root.XamlRoot());
            std::printf("%-58s window popups: %d (a submenu left behind there shows 1)\n", "E2 ...", OpenPopups(window.root.XamlRoot()));
        }
        HideMenu(moved);
    }
    catch (const hresult_error& e)
    {
        Failed("E the move", e);
    }

    DestroyWindow(card.hwnd);
    DestroyWindow(window.hwnd);
    return 0;
}
