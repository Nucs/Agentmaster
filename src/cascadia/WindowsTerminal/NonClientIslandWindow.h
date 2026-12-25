/*++
Copyright (c) Microsoft Corporation

Module Name:
- NonClientIslandWindow.h

Abstract:
- This class represents a window hosting two XAML Islands. One is in the client
  area of the window, as it is in the base IslandWindow class. The second is in
  the titlebar of the window, in the "non-client" area of the window. This
  enables an app to place xaml content in the titlebar.
- Placing content in the frame is enabled with DwmExtendFrameIntoClientArea. See
  https://docs.microsoft.com/en-us/windows/desktop/dwm/customframe
  for information on how this is done.

Author(s):
    Mike Griese (migrie) April-2019
--*/

#pragma once
#include "IslandWindow.h"

#include "../TerminalApp/AgentMaster/TabRowAutoHide.h" // Agentmaster: the auto-hiding tab row's pure rule (TAB_STRIP.md "Auto-hiding the tab row")

class NonClientIslandWindow : public IslandWindow
{
public:
    // this is the same for all DPIs
    static constexpr const int topBorderVisibleHeight = 1;

    NonClientIslandWindow(const winrt::Windows::UI::Xaml::ElementTheme& requestedTheme) noexcept;
    ~NonClientIslandWindow();

    virtual void Close() override;
    void MakeWindow() noexcept override;
    virtual void OnSize(const UINT width, const UINT height) override;

    [[nodiscard]] virtual LRESULT MessageHandler(UINT const message, WPARAM const wparam, LPARAM const lparam) noexcept;

    virtual til::rect GetNonClientFrame(UINT dpi) const noexcept override;
    virtual til::size GetTotalNonClientExclusiveSize(UINT dpi) const noexcept override;

    void Initialize() override;

    void OnAppInitialized() override;
    void SetContent(winrt::Windows::UI::Xaml::UIElement content) override;
    void SetTitlebarContent(winrt::Windows::UI::Xaml::UIElement content);
    void OnApplicationThemeChanged(const winrt::Windows::UI::Xaml::ElementTheme& requestedTheme) override;

    void SetTitlebarBackground(winrt::Windows::UI::Xaml::Media::Brush brush);
    void SetShowTabsFullscreen(const bool newShowTabsFullscreen) override;

    virtual void UseMica(const bool newValue, const double titlebarOpacity) override;

    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): turn the auto-hiding title bar on or off, and say whether the
    // page holds it out. ON floats the title bar (the tab row, the drag bar, the caption buttons) over the top of the content
    // instead of above it — the content gains the row's height ONCE, here, and never resizes for the row again — and starts
    // it OUT, so the row leaves 0.6 s after the pointer is elsewhere (the user sees where it went). OFF puts it back above
    // the content (the content shrinks once). `hold` (the Agent Manager page is on screen) keeps the row out while it is set,
    // DOCKED in its own row above the page (the page's toolbar must not lie under it); released, it floats again.
    // `noRevealLeftDip` / `noRevealRightDip` (the user's request of 2026-11-28: "dont let top bar open if its above side menu")
    // are the ends of the top edge that must NOT reveal the row — how many DIPs from the window's left / right edge the page's
    // open side panel takes (its column and splitter; 0 = none, a negative or NaN value counts as 0). They only narrow the
    // edge band (TabRowRevealSpan): a row that is out stays while the pointer is anywhere in it, above the panel included.
    // Stored whatever `enabled` says (they matter only while it is on); a change of which ends are quiet is logged, a change
    // of their width (every window resize moves it) is not.
    // Idempotent: a call that changes none of the values only re-evaluates the rule. Called by the AppHost on every
    // TabRowAutoHideChanged. UI thread. Never throws: a XAML refusal is logged ("[tabrow] ... threw") and leaves the row
    // where it was.
    void SetTitlebarAutoHide(const bool enabled, const bool hold, const double noRevealLeftDip, const double noRevealRightDip);

    // Agentmaster (UI_THREAD.md §20f, item 3: the pointer watches fed by the message loop). One pointer move over this
    // window, handed over by the AppHost from the thread's message loop BEFORE XAML dispatches it — the auto-hiding row's
    // move watch without a XAML PointerMoved handler on the pointer's path (each such handler, registered on _rootGrid with
    // handledEventsToo, cost every move over the terminal a raise: 60-90 µs in a VM, tools/xaml-pointer-watch-probe). Its
    // first call also proves the loop feeds this window: the XAML move handler — the fallback, attached by
    // _AutoHideAttachInput until then — is removed for good (before this very move is dispatched, so none is judged
    // twice). Then the same rule as the XAML path (_AutoHideOnMove); a no-op while auto-hide is off.
    //   msg     - the WM_POINTERUPDATE as GetMessage returned it (its pointer id, flags and screen point).
    //   returns - nothing. UI thread. Never throws: a failure is logged ("[tabrow] ... threw") and leaves the row as it was.
    void AutoHideOnLoopPointerMove(const MSG& msg) noexcept;

    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): PEEK — bring an auto-hidden row out now and keep it out for
    // `durationMs` (a keyboard tab switch: 1.5 s; the launcher opened by its keys: a moment, then the card's own keyboard
    // focus keeps it; a tab dragged over this window from another one: 0.6 s, asked again while the tab is here — the other
    // window holds the pointer, so nothing this one looks at would tell it). `instant` places the row without the slide, so a
    // caller that measures the row's buttons right after (the launcher anchors under +) reads where they finally are. No-op
    // while auto-hide is off or the window cannot show its title bar (focus mode, full screen without tabs, minimized). UI
    // thread. Never throws (logged like SetTitlebarAutoHide).
    void PeekTitlebar(const uint32_t durationMs, const bool instant);

    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): raised with `true` the moment the auto-hiding row leaves (its
    // slide away starts, or it is placed away at once) and with `false` once it is fully back (a slide in has finished, it
    // was placed out at once or docked, or auto-hide was turned off while it was away) — the moments the drag bar window
    // goes and comes back (_ResizeDragBarWindow raises it, through _AutoHideNotifyAway). The AppHost hands it to the page,
    // which keeps the tabs' tag ribbons closed meanwhile: they are popups, and cannot follow the row's slide. Raised on the
    // UI thread, only on a change; never raised by Close.
    til::event<winrt::delegate<void(bool)>> TitlebarAwayChanged;

private:
    std::optional<til::point> _oldIslandPos;

    winrt::TerminalApp::TitlebarControl _titlebar{ nullptr };

    wil::unique_hbrush _backgroundBrush;
    til::color _backgroundBrushColor;

    winrt::Windows::UI::Xaml::Controls::Border _dragBar{ nullptr };
    wil::unique_hwnd _dragBarWindow;

    winrt::Windows::UI::Xaml::ElementTheme _theme;

    bool _useMica{ false };
    double _titlebarOpacity{ 1.0 };

    bool _isMaximized;
    bool _trackingMouse{ false };

    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the AUTO-HIDING TITLE BAR. While _autoHideEnabled the title bar
    // sits in the content row (Grid row 1, above the content by ZIndex) instead of its own row — except while the page holds
    // it out (its Agent Manager page on screen), when it docks back in row 0 (_AutoHidePlace) — and hides by its Translation
    // (moved up by its own height, out of the island's bounds, taking no input) — never by Visibility, which would re-measure
    // the whole tab strip at every reveal. The rule (TabRowAutoHide.h) decides when; these members are what it acts on.
    // UI thread only, every one.
    bool _autoHideEnabled{ false }; // the setting is on for this window (SetTitlebarAutoHide)
    bool _autoHideHold{ false }; // the page holds the row out (its Agent Manager page is on screen): the bar is DOCKED in its own row meanwhile (_AutoHidePlace); only with _autoHideEnabled
    ::Agentmaster::TabRowAutoHideState _autoHide{}; // the rule's memory (shown, the rest, the hide clock, a peek, a dismissal)
    bool _autoHideSliding{ false }; // a slide is running: the drag bar window waits for its end (kTabRowSlideEndTimerId)
    bool _autoHideAwayRaised{ false }; // the value TitlebarAwayChanged last carried (false = back, the state without auto-hide)
    bool _autoHideWatchArmed{ false }; // the watch timer (kTabRowWatchTimerId) is set
    // The ends of the top edge that never reveal the row, DIPs from the window's left / right edge (SetTitlebarAutoHide's
    // noReveal*Dip: the page's open side panel, docked left or right; 0 = none). Always >= 0, never NaN (sanitized on the way
    // in). Read by every look (_AutoHideSample, through TabRowRevealSpan), by the move filter and by a finger's tap
    // (TabRowInNoRevealEnd); the stay band ignores them.
    double _autoHideNoRevealLeftDip{ 0.0 };
    double _autoHideNoRevealRightDip{ 0.0 };
    // Where the mouse button now held went down: the row (a tab drag keeps the row out), the content (a selection pulled to
    // the top never brings it), or not seen (a press on the drag bar window or in a popup, or an OLE drag from another app).
    enum class AutoHidePress : uint8_t
    {
        None,
        Row,
        Content,
    };
    AutoHidePress _autoHidePress{ AutoHidePress::None };
    // The XAML handlers' way back to this window: the press, release and focus handlers are registered on _rootGrid (and the
    // title bar) for the grid's whole life, so they reach the window through this link, which Close() / Initialize() cut.
    // A handler that finds `window` null does nothing. Created by the first _AutoHideAttachInput of each _rootGrid.
    struct AutoHideLink
    {
        NonClientIslandWindow* window{ nullptr };
    };
    std::shared_ptr<AutoHideLink> _autoHideLink;
    // Agentmaster (UI_THREAD.md §20f): the XAML MOVE handler, boxed once per _rootGrid so RemoveHandler finds it (the probe,
    // tools/xaml-pointer-watch-probe, proved RemoveHandler takes a handledEventsToo handler off the pointer's path — the
    // comment that once said XAML offered no reliable removal was wrong). Attached only while the message loop has not fed
    // this window yet (_autoHideLoopFeedsMoves); null when not attached.
    winrt::Windows::Foundation::IInspectable _autoHideMoveHandler{ nullptr };
    // The message loop has delivered a move of this window (AutoHideOnLoopPointerMove ran once): from then on it feeds the
    // move watch, and no XAML move handler is attached again — not even on the root grid of a re-Initialize. A window whose
    // moves never reach the loop keeps the XAML handler (the fallback, today's behavior).
    bool _autoHideLoopFeedsMoves{ false };
    // The brush the app asked the title bar to wear (SetTitlebarBackground). While auto-hide floats the bar over the content
    // it wears an OPAQUE version of it (_ApplyTitlebarBackground): a transparent or Mica bar would show the terminal's text
    // through the tabs.
    winrt::Windows::UI::Xaml::Media::Brush _titlebarBrush{ nullptr };
    // The compositor that renders this window's XAML, asked once (a hand-out visual of _rootGrid, which is already a
    // composition node), for the slide's key-frame animations.
    winrt::Windows::UI::Composition::Compositor _autoHideCompositor{ nullptr };

    [[nodiscard]] bool _AutoHideRowAway() const noexcept; // the row is not fully out: hidden, or still sliding (no drag bar window, no caption band in the hit test)
    void _AutoHidePlace(); // the bar's grid row for its mode: floating over the content (row 1) or docked in its own row (row 0: auto-hide off, or held out by the Agent Manager page)
    [[nodiscard]] float _AutoHideAwayY() const; // the away row's Translation Y: -(its height + kTabRowAwayExtraDip) DIPs, nothing of it left on screen
    [[nodiscard]] ::Agentmaster::TabRowAutoHideInputs _AutoHideSample() const; // one look at the cursor, the buttons, the keyboard focus and the popups
    void _AutoHideEvaluate(const std::wstring_view reason) noexcept; // sample + the rule + act + re-arm the watch
    void _AutoHideApply(const ::Agentmaster::TabRowAutoHideStep& step, const ::Agentmaster::TabRowAutoHideInputs& in, const std::wstring_view reason, const bool animate); // adopt the rule's step: slide, log, re-arm
    void _AutoHideSlide(const bool show, const bool animate); // move the row in or out (a 0.15 s composition slide, or at once)
    void _AutoHideSlideFinished() noexcept; // the slide's end: pin the final place, show the drag bar window when out
    void _AutoHideArmWatch(const uint64_t wakeAtMs, const uint64_t nowMs) noexcept; // set or kill the watch timer
    void _AutoHideStopTimers() noexcept; // kill the watch and the slide-end timers (turning auto-hide off, a failed look)
    void _AutoHideNotifyAway() noexcept; // raise TitlebarAwayChanged when _AutoHideRowAway() differs from what it last carried
    void _AutoHideAttachInput(); // register the pointer / focus handlers on _rootGrid and the title bar (once per _rootGrid)
    void _AutoHideShutdown() noexcept; // kill the timers and cut the handlers' link (Close, a re-Initialize)
    void _AutoHideOnPointerMoved(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // a move over the island (the XAML fallback, until the message loop feeds this window): start or cancel a rest at the top
    // The move rule both paths share (the XAML fallback and the message loop): start or cancel a rest at the top. The device
    // and the position are asked only when the rule needs them — a row that is out and no finger's costs neither.
    //   isFinger - () -> bool: the move's device is a finger.
    //   pointAt  - () -> std::optional<winrt::Windows::Foundation::Point>: the move in island DIPs (_rootGrid's
    //              coordinates); nullopt when it cannot be read (the move is then ignored).
    //   throws   - what the reads and _rootGrid.ActualWidth() throw; the callers log it.
    template <typename IsFinger, typename PointAt>
    void _AutoHideOnMove(const IsFinger& isFinger, const PointAt& pointAt);
    void _AutoHideOnPointerPressed(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // a press: remember its origin; a finger's tap
    void _AutoHideOnPointerReleased(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e); // a release: forget the press
    void _AutoHideOnWindowPointer() noexcept; // WM_(NC)MOUSEMOVE on the window itself: the frame border row above the island
    void _ApplyTitlebarBackground(); // the title bar's brush: the app's, made opaque while auto-hide floats it

    [[nodiscard]] static LRESULT __stdcall _StaticInputSinkWndProc(HWND const window, UINT const message, WPARAM const wparam, LPARAM const lparam) noexcept;
    [[nodiscard]] LRESULT _InputSinkMessageHandler(UINT const message, WPARAM const wparam, LPARAM const lparam) noexcept;

    void _ResizeDragBarWindow() noexcept;

    int _GetResizeHandleHeight() const noexcept;
    til::rect _GetDragAreaRect() const noexcept;
    int _GetTopBorderHeight() const noexcept;
    LRESULT _dragBarNcHitTest(const til::point pointer);

    [[nodiscard]] LRESULT _OnNcCalcSize(const WPARAM wParam, const LPARAM lParam) noexcept;
    [[nodiscard]] LRESULT _OnNcHitTest(POINT ptMouse) const noexcept;
    [[nodiscard]] LRESULT _OnPaint() noexcept;
    [[nodiscard]] LRESULT _OnSetCursor(WPARAM wParam, LPARAM lParam) const noexcept;
    void _OnMaximizeChange() noexcept;
    void _OnDragBarSizeChanged(winrt::Windows::Foundation::IInspectable sender, winrt::Windows::UI::Xaml::SizeChangedEventArgs eventArgs);

    void _SetIsBorderless(const bool borderlessEnabled) override;
    void _SetIsFullscreen(const bool fullscreenEnabled) override;
    bool _IsTitlebarVisible() const;

    void _UpdateFrameMargins() const noexcept;
    void _UpdateMaximizedState();
    void _UpdateIslandPosition(const UINT windowWidth, const UINT windowHeight);
    void _UpdateTitlebarVisibility();

    struct Revokers
    {
        winrt::Windows::UI::Xaml::Controls::Border::SizeChanged_revoker dragBarSizeChanged;
        winrt::Windows::UI::Xaml::Controls::Grid::SizeChanged_revoker rootGridSizeChanged;
        winrt::TerminalApp::TitlebarControl::Loaded_revoker titlebarLoaded;
    } _callbacks{};
};
