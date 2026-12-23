// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#pragma once

#include "pch.h"
#include "NonClientIslandWindow.h"
#include <ThrottledFunc.h>

class WindowEmperor;

class AppHost : public std::enable_shared_from_this<AppHost>
{
public:
    AppHost(WindowEmperor* manager, const winrt::TerminalApp::AppLogic& logic, winrt::TerminalApp::WindowRequestedArgs args) noexcept;

    void Initialize();
    void Close();

    int64_t GetLastActivatedTime() const noexcept;
    winrt::Windows::Foundation::IAsyncOperation<winrt::guid> GetVirtualDesktopId();
    IslandWindow* GetWindow() const noexcept;
    winrt::TerminalApp::TerminalWindow Logic();

    bool OnDirectKeyEvent(uint32_t vkey, uint8_t scanCode, bool down);
    // Agentmaster (UI_THREAD.md §20f, item 3: the pointer watches fed by the message loop). One WM_POINTERUPDATE whose
    // top-level window is this host's, handed over by WindowEmperor's message loop BEFORE it is dispatched: to the
    // auto-hiding tab row's watch (a window with tabs in the title bar) and, while the page wants moves (its side panel is
    // collapsed: ContentPointerMovesWanted), to the page's card watch in the island's DIPs. This replaces two XAML
    // PointerMoved handlers registered with handledEventsToo, each of which cost every move over the terminal a raise.
    //   msg     - the message as GetMessage returned it.
    //   returns - nothing. UI thread. Never throws: a failure is logged (Rule #18) and the move is simply not watched.
    void OnLoopPointerMove(const MSG& msg) noexcept;
    void SetTaskbarProgress(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
    safe_void_coroutine HandleSummon(winrt::TerminalApp::SummonWindowBehavior args) const;
    void DispatchCommandline(winrt::TerminalApp::CommandlineArgs args);

private:
    enum class WindowInitializedState : uint32_t
    {
        NotInitialized = 0,
        Initializing = 1,
        Initialized = 2,
    };

    WindowEmperor* _windowManager = nullptr;
    std::unique_ptr<IslandWindow> _window;
    winrt::TerminalApp::AppLogic _appLogic{ nullptr };
    winrt::TerminalApp::TerminalWindow _windowLogic{ nullptr };
    std::shared_ptr<ThrottledFunc<bool>> _showHideWindowThrottler;
    SafeDispatcherTimer _frameTimer;
    LARGE_INTEGER _lastActivatedTime{};
    winrt::guid _virtualDesktopId{};
    WindowInitializedState _isWindowInitialized{ WindowInitializedState::NotInitialized };
    winrt::Microsoft::Terminal::Settings::Model::LaunchMode _launchMode{};
    uint32_t _launchShowWindowCommand{ SW_NORMAL };
    bool _useNonClientArea{ false };

    void _revokeWindowCallbacks();

    void _HandleCommandlineArgs(const winrt::TerminalApp::WindowRequestedArgs& args);

    winrt::Microsoft::Terminal::Settings::Model::LaunchPosition _GetWindowLaunchPosition();
    // Agentmaster (PERSISTENCE.md §21, the owner's pick "Save the window's normal rect"): this window's NORMAL rectangle in
    // screen pixels — its own rectangle while normal or snapped, the placement's (GetWindowPlacement's rcNormalPosition,
    // converted from workspace to screen coordinates) while maximized or minimized (WindowNormalRect.h's PickNormalRectSource)
    // — and the effective DPI of the monitor it lies on. Read by the window record's capture through the launch-position
    // request. Never throws (a failure is logged).
    //   rect — receives the rectangle.
    //   dpi  — receives the monitor's DPI.
    // Returns true when both were read; false (nothing written) without a window or when a Win32 call failed.
    bool _GetWindowNormalRect(RECT& rect, UINT& dpi) noexcept;
    // Agentmaster (PERSISTENCE.md §21): place the window being created at its record's normal rectangle
    // (TerminalWindow::GetLaunchNormalRect), as its exact outer rect: the size rescaled from the DPI it was saved at to the
    // monitor it lands on; a title bar that lies on no monitor (one unplugged since) moves the window onto the nearest work
    // area; "center on launch" centers it. Never for the quake window (its own placement). Never throws (a failure is logged).
    //   hwnd — the window being created.
    // Returns true when it placed the window (the caller then skips the old path: x/y + GetLaunchDimensions); false when the
    // record has no usable normal rectangle or a call failed.
    bool _ApplySavedNormalRect(HWND hwnd) noexcept;

    void _HandleCreateWindow(HWND hwnd, const til::rect& proposedRect);

    void _UpdateTitleBarContent(const winrt::Windows::Foundation::IInspectable& sender,
                                const winrt::Windows::UI::Xaml::UIElement& arg);
    void _UpdateTheme(const winrt::Windows::Foundation::IInspectable&,
                      const winrt::Microsoft::Terminal::Settings::Model::Theme& arg);
    void _FocusModeChanged(const winrt::Windows::Foundation::IInspectable& sender,
                           const winrt::Windows::Foundation::IInspectable& arg);
    void _FullscreenChanged(const winrt::Windows::Foundation::IInspectable& sender,
                            const winrt::Windows::Foundation::IInspectable& arg);
    void _ChangeMaximizeRequested(const winrt::Windows::Foundation::IInspectable& sender,
                                  const winrt::Windows::Foundation::IInspectable& arg);
    void _AlwaysOnTopChanged(const winrt::Windows::Foundation::IInspectable& sender,
                             const winrt::Windows::Foundation::IInspectable& arg);
    safe_void_coroutine _WindowInitializedHandler(const winrt::Windows::Foundation::IInspectable& sender,
                                                  const winrt::Windows::Foundation::IInspectable& arg);

    void _RaiseVisualBell(const winrt::Windows::Foundation::IInspectable& sender,
                          const winrt::Windows::Foundation::IInspectable& arg);
    void _WindowMouseWheeled(const winrt::Windows::Foundation::Point coord, const winrt::Microsoft::Terminal::Core::Point delta);
    void _WindowActivated(bool activated);
    void _WindowMoved();
    // Agentmaster (taskbar unread badge; NOTIFICATIONS.md section 8): the page's unread count changed — re-read it
    // and hand it to the IslandWindow, which paints (or clears) the taskbar overlay. Both args are unused.
    void _TaskbarUnreadCountChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
    // Agentmaster (taskbar preview frame; NOTIFICATIONS.md section 9): THIS window gained its first unread tab, lost its
    // last one, or the frame setting / color changed — re-read the frame color and hand it to the IslandWindow, which
    // frames (or unframes) the window's taskbar / Alt+Tab preview. Both args are unused.
    void _TaskbarUnreadFrameChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the page's auto-hide setting, its hold (the Agent Manager page
    // on screen) or the top edge's no-reveal ends (the open side panel's column) changed — re-read all four and hand them to
    // the NonClientIslandWindow, which floats and hides its title bar. A no-op for a window with the system title bar
    // (showTabsInTitlebar off). Both args are unused.
    void _TabRowAutoHideChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the page asked for a PEEK (a keyboard tab switch, the launcher
    // opened by its keys) — re-read its length and placement and hand them to the NonClientIslandWindow. Both args unused.
    void _TabRowPeekRequested(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
    // Agentmaster (UI_THREAD.md §20f): the page started or stopped wanting this window's pointer moves (its side panel
    // collapsed or expanded) — re-read ContentPointerMovesWanted into _contentPointerMovesWanted, the flag OnLoopPointerMove
    // tests at every move (so a move costs no call across the TerminalWindow interface while the page wants none). Both
    // args are unused. Never throws (a failed read is logged and keeps the last answer).
    void _ContentPointerMovesWantedChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
    bool _contentPointerMovesWanted{ false }; // the page's last answer; read at every loop move, written only by the handler above

    void _IdentifyWindowsRequested(winrt::Windows::Foundation::IInspectable sender,
                                   winrt::Windows::Foundation::IInspectable args);
    void _DisplayWindowId(const winrt::Windows::Foundation::IInspectable& sender,
                          const winrt::Windows::Foundation::IInspectable& args);

    void _HandleSettingsChanged(const winrt::Windows::Foundation::IInspectable& sender,
                                const winrt::TerminalApp::SettingsLoadEventArgs& args);

    void _IsQuakeWindowChanged(const winrt::Windows::Foundation::IInspectable& sender,
                               const winrt::Windows::Foundation::IInspectable& args);

    void _SummonWindowRequested(const winrt::Windows::Foundation::IInspectable& sender,
                                const winrt::Windows::Foundation::IInspectable& args);

    void _FocusTabRequested(const winrt::Windows::Foundation::IInspectable& sender,
                            const winrt::TerminalApp::Tab& tab);

    void _OpenSystemMenu(const winrt::Windows::Foundation::IInspectable& sender,
                         const winrt::Windows::Foundation::IInspectable& args);

    void _SystemMenuChangeRequested(const winrt::Windows::Foundation::IInspectable& sender,
                                    const winrt::TerminalApp::SystemMenuChangeArgs& args);

    void _RequestQuitAll(const winrt::Windows::Foundation::IInspectable& sender,
                         const winrt::Windows::Foundation::IInspectable& args);
    void _CloseRequested(const winrt::Windows::Foundation::IInspectable& sender,
                         const winrt::Windows::Foundation::IInspectable& args);

    void _ShowWindowChanged(const winrt::Windows::Foundation::IInspectable& sender,
                            const winrt::Microsoft::Terminal::Control::ShowWindowArgs& args);

    void _WindowSizeChanged(const winrt::Windows::Foundation::IInspectable& sender,
                            const winrt::Microsoft::Terminal::Control::WindowSizeChangedEventArgs& args);

    void _updateTheme();

    void _PropertyChangedHandler(const winrt::Windows::Foundation::IInspectable& sender,
                                 const winrt::Windows::UI::Xaml::Data::PropertyChangedEventArgs& args);

    void _initialResizeAndRepositionWindow(HWND hwnd, til::rect proposedRect, winrt::Microsoft::Terminal::Settings::Model::LaunchMode& launchMode);

    void _resizeWindow(HWND hwnd, til::size newSize);

    void _handleMoveContent(const winrt::Windows::Foundation::IInspectable& sender,
                            winrt::TerminalApp::RequestMoveContentArgs args);

    void _handleReceiveContent(const winrt::Windows::Foundation::IInspectable& sender,
                               winrt::TerminalApp::RequestReceiveContentArgs args);

    void _startFrameTimer();
    void _stopFrameTimer();
    void _updateFrameColor(const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&);

    void _AppTitleChanged(const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&);
    void _HandleRequestLaunchPosition(const winrt::Windows::Foundation::IInspectable& sender,
                                      winrt::TerminalApp::LaunchPositionRequest args);

    // Helper struct. By putting these all into one struct, we can revoke them
    // all at once, by assigning _revokers to a fresh Revokers instance. That'll
    // cause us to dtor the old one, which will immediately call revoke on all
    // the members as a part of their own dtors.
    struct Revokers
    {
        winrt::TerminalApp::TerminalWindow::Initialized_revoker Initialized;
        winrt::TerminalApp::TerminalWindow::RequestedThemeChanged_revoker RequestedThemeChanged;
        winrt::TerminalApp::TerminalWindow::FullscreenChanged_revoker FullscreenChanged;
        winrt::TerminalApp::TerminalWindow::FocusModeChanged_revoker FocusModeChanged;
        winrt::TerminalApp::TerminalWindow::AlwaysOnTopChanged_revoker AlwaysOnTopChanged;
        winrt::TerminalApp::TerminalWindow::RaiseVisualBell_revoker RaiseVisualBell;
        winrt::TerminalApp::TerminalWindow::SystemMenuChangeRequested_revoker SystemMenuChangeRequested;
        winrt::TerminalApp::TerminalWindow::ChangeMaximizeRequested_revoker ChangeMaximizeRequested;
        winrt::TerminalApp::TerminalWindow::TitleChanged_revoker TitleChanged;
        winrt::TerminalApp::TerminalWindow::CloseWindowRequested_revoker CloseWindowRequested;
        winrt::TerminalApp::TerminalWindow::SetTaskbarProgress_revoker SetTaskbarProgress;
        winrt::TerminalApp::TerminalWindow::TaskbarUnreadCountChanged_revoker TaskbarUnreadCountChanged; // Agentmaster (taskbar unread badge)
        winrt::TerminalApp::TerminalWindow::TaskbarUnreadFrameChanged_revoker TaskbarUnreadFrameChanged; // Agentmaster (taskbar preview frame)
        winrt::TerminalApp::TerminalWindow::TabRowAutoHideChanged_revoker TabRowAutoHideChanged; // Agentmaster (the auto-hiding tab row)
        winrt::TerminalApp::TerminalWindow::TabRowPeekRequested_revoker TabRowPeekRequested; // Agentmaster (the auto-hiding tab row's peek)
        winrt::TerminalApp::TerminalWindow::ContentPointerMovesWantedChanged_revoker ContentPointerMovesWantedChanged; // Agentmaster (UI_THREAD.md §20f: the loop-fed pointer watch)
        winrt::TerminalApp::TerminalWindow::IdentifyWindowsRequested_revoker IdentifyWindowsRequested;
        winrt::TerminalApp::TerminalWindow::IsQuakeWindowChanged_revoker IsQuakeWindowChanged;
        winrt::TerminalApp::TerminalWindow::SummonWindowRequested_revoker SummonWindowRequested;
        winrt::TerminalApp::TerminalWindow::FocusTabRequested_revoker FocusTabRequested;
        winrt::TerminalApp::TerminalWindow::OpenSystemMenu_revoker OpenSystemMenu;
        winrt::TerminalApp::TerminalWindow::QuitRequested_revoker QuitRequested;
        winrt::TerminalApp::TerminalWindow::ShowWindowChanged_revoker ShowWindowChanged;
        winrt::TerminalApp::TerminalWindow::RequestMoveContent_revoker RequestMoveContent;
        winrt::TerminalApp::TerminalWindow::RequestReceiveContent_revoker RequestReceiveContent;
        winrt::TerminalApp::TerminalWindow::RequestLaunchPosition_revoker RequestLaunchPosition;
        winrt::TerminalApp::TerminalWindow::PropertyChanged_revoker PropertyChanged;
        winrt::TerminalApp::TerminalWindow::SettingsChanged_revoker SettingsChanged;
        winrt::TerminalApp::TerminalWindow::WindowSizeChanged_revoker WindowSizeChanged;
    } _revokers{};

    // our IslandWindow is not a WinRT type. It can't make auto_revokers like
    // the above. We also need to make sure to unregister ourself from the
    // window when we refrigerate the window thread so that the window can later
    // be re-used.
    struct WindowRevokers
    {
        winrt::event_token MouseScrolled;
        winrt::event_token WindowActivated;
        winrt::event_token WindowMoved;
        winrt::event_token ShouldExitFullscreen;
        winrt::event_token WindowCloseButtonClicked;
        winrt::event_token DragRegionClicked;
        winrt::event_token WindowVisibilityChanged;
        winrt::event_token MaximizeChanged;
        winrt::event_token TitlebarAwayChanged; // Agentmaster (the auto-hiding tab row): NonClientIslandWindow only, registered when _useNonClientArea
        // LOAD BEARING!!
        //If you add events here, make sure they're revoked in AppHost::_revokeWindowCallbacks
    } _windowCallbacks{};
};
