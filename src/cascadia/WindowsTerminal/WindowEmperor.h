/*++
Copyright (c) Microsoft Corporation Licensed under the MIT license.

Class Name:
- WindowEmperor.h

Abstract:
- The WindowEmperor is our class for managing the single Terminal process
  with all our windows. It will be responsible for handling the commandline
  arguments. It will initially try to find another terminal process to
  communicate with. If it does, it'll hand off to the existing process.
- If it determines that it should create a window, it will set up a new thread
  for that window, and a message loop on the main thread for handling global
  state, such as hotkeys and the notification icon.

--*/

#pragma once

class AppHost;

class WindowEmperor
{
public:
    enum UserMessages : UINT
    {
        WM_CLOSE_TERMINAL_WINDOW = WM_USER,
        WM_MESSAGE_BOX_CLOSED,
        WM_IDENTIFY_ALL_WINDOWS,
        WM_NOTIFY_FROM_NOTIFICATION_AREA,
    };

    HWND GetMainWindow() const noexcept;
    AppHost* GetWindowById(uint64_t id) const noexcept;
    AppHost* GetWindowByName(std::wstring_view name) const noexcept;
    void CreateNewWindow(winrt::TerminalApp::WindowRequestedArgs args);
    void HandleCommandlineArgs(int nCmdShow);
    void FocusTabInAnyWindow(const winrt::TerminalApp::Tab& tab) const;

private:
    struct SummonWindowSelectionArgs
    {
        uint64_t WindowID = 0;
        std::wstring_view WindowName;
        bool OnCurrentDesktop = false;
        winrt::TerminalApp::SummonWindowBehavior SummonBehavior;
    };

    [[nodiscard]] static LRESULT __stdcall _wndProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;

    AppHost* _mostRecentWindow() const noexcept;
    bool _summonWindow(const SummonWindowSelectionArgs& args) const;
    void _summonAllWindows() const;
    void _dispatchSpecialKey(const MSG& msg) const;
    // Agentmaster (UI_THREAD.md §20f, item 3: the pointer watches fed by the message loop). Hand one WM_POINTERUPDATE, as
    // GetMessage returned it and BEFORE it is dispatched, to the AppHost whose top-level window it belongs to
    // (GetAncestor(msg.hwnd, GA_ROOT): the move is addressed to the island's input window, a child of that window). A move
    // over any other window — a windowed popup, the update prompt, a notification card — is nobody's here. The watches it
    // feeds (the auto-hiding tab row's, the collapsed side panel card's) no longer need a XAML PointerMoved handler on the
    // pointer's path. Runs for every pointer move: one GetAncestor and a compare per window.
    //   msg     - the message.
    //   returns - nothing. UI thread. Never throws (AppHost::OnLoopPointerMove is noexcept).
    void _routeLoopPointerMove(const MSG& msg) const noexcept;
    // Agentmaster (CallerSink.h HandoffReply): `handoffReply` names the reply section of a command line handed over by
    // another process (WM_COPYDATA); a dialog that line opens here is written into it, so that process can echo it to
    // its caller's console. Empty for every other dispatch.
    void _dispatchCommandline(winrt::TerminalApp::CommandlineArgs args, std::wstring_view handoffReply = {});
    void _dispatchCommandlineCommon(winrt::array_view<const winrt::hstring> args, wil::zwstring_view currentDirectory, wil::zwstring_view envString, uint32_t showWindowCommand, std::wstring_view handoffReply = {});
    safe_void_coroutine _dispatchCommandlineCurrentDesktop(winrt::TerminalApp::CommandlineArgs args);
    LRESULT _messageHandler(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept;
    void _createMessageWindow(const wchar_t* className);
    void _postQuitMessageIfNeeded() const;
    safe_void_coroutine _showMessageBox(winrt::hstring message, bool error);
    void _notificationAreaMenuRequested(WPARAM wParam);
    void _notificationAreaMenuClicked(WPARAM wParam, LPARAM lParam) const;
    void _hotkeyPressed(long hotkeyIndex);
    void _registerHotKey(int index, const winrt::Microsoft::Terminal::Control::KeyChord& hotkey) noexcept;
    void _unregisterHotKey(int index) noexcept;
    void _setupGlobalHotkeys();
    void _setupSessionPersistence(bool enabled);
    void _setupUpdateAutocheck(); // Agentmaster: the hourly in-app update autocheck + the running stamp's minute heartbeat (Updater.h)
    void _persistState(const winrt::Microsoft::Terminal::Settings::Model::ApplicationState& state) const;
    void _finalizeSessionPersistence() const;
    void _checkWindowsForNotificationIcon();
    void _setupAumid(const std::wstring& aumid);

    wil::unique_hwnd _window;
    winrt::TerminalApp::App _app{ nullptr };
    std::vector<std::shared_ptr<::AppHost>> _windows;
    std::vector<winrt::Microsoft::Terminal::Settings::Model::GlobalSummonArgs> _hotkeys;
    NOTIFYICONDATA _notificationIcon{};
    UINT WM_TASKBARCREATED = 0;
    HMENU _currentWindowMenu = nullptr;
    bool _notificationIconShown = false;
    bool _skipPersistence = false;
    bool _needsPersistenceCleanup = false;
    SafeDispatcherTimer _persistStateTimer;
    // Agentmaster: the hourly update autocheck. A plain Win32 WM_TIMER on the message window (_window)
    // fires on the emperor thread's message loop (rock-solid — the loop always pumps WM_TIMER, unlike
    // the DispatcherTimer above, which our DefaultProfile mode never starts). Each tick runs the
    // (bounded network + modal prompt) check on a DETACHED background thread so the UI never blocks.
    // The in-flight flag prevents stacking a second check/prompt while one is showing; it lives in a
    // shared_ptr so a late-finishing worker can clear it even after teardown (it never captures `this`).
    std::shared_ptr<std::atomic<bool>> _updateCheckInFlight = std::make_shared<std::atomic<bool>>(false);
    std::optional<bool> _currentSystemThemeIsDark;
    int32_t _windowCount = 0;
    int32_t _messageBoxCount = 0;
    std::wstring _pendingAumidLnkPath;
    std::wstring _pendingAumid;

#if 0 // #ifdef NDEBUG
    static constexpr void _assertIsMainThread() noexcept
    {
    }
#else
    void _assertIsMainThread() const noexcept
    {
        WI_ASSERT_MSG(_mainThreadId == GetCurrentThreadId(), "This part of WindowEmperor must be accessed from the UI thread");
    }
    DWORD _mainThreadId = GetCurrentThreadId();
#endif
};
