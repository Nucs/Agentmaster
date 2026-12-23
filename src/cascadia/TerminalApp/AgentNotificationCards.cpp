// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — AgentNotificationCards (see AgentNotificationCards.h): the card windows, their XAML islands, the card's
// content, the stack's placement on the main screen and the on-screen clocks. The rules it applies (where the cards go, how
// long they stay, the hover pause) are NotificationCard.h's, pure and harness-tested; this file only carries them out.

#include "pch.h"
#include "AgentNotificationCards.h"

#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <dwmapi.h>
#include <ShellScalingApi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

#include "AgentAutomation.h" // AgentSetAutomationId / AgentAutomationIdFor / AgentSetAccessibleName: the e2e driver finds the card
#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog, ShortId

#pragma comment(lib, "dwmapi.lib") // DwmSetWindowAttribute: the card window's rounded corners and dark frame
#pragma comment(lib, "Shcore.lib") // GetDpiForMonitor: the main screen's scale

using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;
using winrt::Windows::UI::Color;

namespace
{
    /// <summary>The card windows' class (registered once per process, on first use).</summary>
    constexpr wchar_t kCardWindowClass[] = L"AgentmasterNotificationCard";

    /// <summary>The card's body color: the side panel card's (#333333, kSidePanelCardBodyColor) — the card IS that card.</summary>
    constexpr Color kCardBody{ 0xFF, 0x33, 0x33, 0x33 };
    /// <summary>The band's color under "Remove colors" (a session without a color): the side panel's neutral band.</summary>
    constexpr Color kNeutralBand{ 0xFF, 0x3A, 0x3A, 0x3A };
    /// <summary>The window frame's 1 px border (Windows 11 draws one round every top-level window; this one reads as the card's edge).</summary>
    constexpr COLORREF kFrameBorder = RGB(0x4A, 0x4A, 0x4A);
    /// <summary>The clock timer's period: fine enough that a card leaves within a quarter second of its time.</summary>
    constexpr std::chrono::milliseconds kTickPeriod{ 250 };
    /// <summary>The icon's scale on the card: the card's text runs 1.2-1.25 × the side panel's, and the icon follows it.</summary>
    constexpr double kIconScale = 1.25;

    /// <summary>A brush of a color with an opacity, for the dim lines (white over the body, like the side panel's Text(…, opacity)).</summary>
    /// <param name="c">The color.</param>
    /// <param name="opacity">Its opacity (0..1).</param>
    /// <returns>The brush.</returns>
    SolidColorBrush Ink(const Color& c, double opacity)
    {
        SolidColorBrush b{ c };
        b.Opacity(opacity);
        return b;
    }

    /// <summary>A text line of the card: the size, the weight, the ink, wrapping and trimming as the caller asks.</summary>
    /// <param name="text">The text.</param>
    /// <param name="size">The font size (DIPs).</param>
    /// <param name="ink">Its brush.</param>
    /// <param name="maxLines">The most lines it may take (1 = no wrap).</param>
    /// <returns>The TextBlock.</returns>
    TextBlock Line(const std::wstring& text, double size, const Brush& ink, int maxLines)
    {
        TextBlock t;
        t.Text(winrt::hstring{ text });
        t.FontSize(size);
        t.Foreground(ink);
        t.TextTrimming(TextTrimming::CharacterEllipsis);
        if (maxLines > 1)
        {
            t.TextWrapping(TextWrapping::Wrap);
            t.MaxLines(maxLines);
        }
        else
        {
            t.TextWrapping(TextWrapping::NoWrap);
        }
        return t;
    }

    /// <summary>
    /// One labeled part of the card ("YOU", "CLAUDE", "WAITS ON", "FAILED"): the small dim label in a fixed column, the text
    /// beside it up to two lines.
    /// </summary>
    /// <param name="label">The label.</param>
    /// <param name="text">The text.</param>
    /// <param name="opacity">The text's opacity (the prompt reads brighter than the reply).</param>
    /// <returns>The row.</returns>
    Grid LabeledRow(const std::wstring& label, const std::wstring& text, double opacity)
    {
        Grid row;
        ColumnDefinition labelCol;
        labelCol.Width(GridLengthHelper::FromPixels(62));
        ColumnDefinition textCol;
        textCol.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        row.ColumnDefinitions().Append(labelCol);
        row.ColumnDefinitions().Append(textCol);
        row.Margin(ThicknessHelper::FromLengths(12, 6, 12, 0));
        auto l = Line(label, 9.5, Ink(winrt::Windows::UI::Colors::White(), 0.42), 1);
        l.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        l.CharacterSpacing(40);
        l.Margin(ThicknessHelper::FromLengths(0, 2.5, 0, 0)); // the label's caps sit on the text's first line
        Grid::SetColumn(l, 0);
        row.Children().Append(l);
        auto t = Line(text, 12.5, Ink(winrt::Windows::UI::Colors::White(), opacity), 2);
        Grid::SetColumn(t, 1);
        row.Children().Append(t);
        return row;
    }

    /// <summary>A bookmark ribbon of a tag, the side panel band's shape: a 6 x 14 DIP flag with a notch at its foot.</summary>
    /// <param name="color">The tag's color.</param>
    /// <returns>The ribbon.</returns>
    Shapes::Polygon Ribbon(const Color& color)
    {
        Shapes::Polygon p;
        auto pts = p.Points();
        pts.Append({ 0, 0 });
        pts.Append({ 6, 0 });
        pts.Append({ 6, 14 });
        pts.Append({ 3, 11 });
        pts.Append({ 0, 14 });
        p.Fill(SolidColorBrush{ color });
        p.VerticalAlignment(VerticalAlignment::Top);
        p.Margin(ThicknessHelper::FromLengths(0, -7, 0, 0)); // hung from the band's top edge, as on the card
        return p;
    }

    /// <summary>A Segoe Fluent Icons glyph in the band's ink (the note mark, the pushpin, ✕).</summary>
    /// <param name="glyph">The glyph.</param>
    /// <param name="size">The size.</param>
    /// <param name="ink">The ink.</param>
    /// <returns>The icon.</returns>
    FontIcon Glyph(const wchar_t* glyph, double size, const Brush& ink)
    {
        FontIcon f;
        f.FontFamily(winrt::Windows::UI::Xaml::Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        f.Glyph(glyph);
        f.FontSize(size);
        f.Foreground(ink);
        return f;
    }

    /// <summary>The main screen's work area (the screen minus the taskbar) and its scale (1.0 at 96 DPI).</summary>
    /// <param name="work">Receives the work area, in physical pixels.</param>
    /// <param name="scale">Receives the scale.</param>
    void MainScreen(::Agentmaster::NotifyPixelRect& work, double& scale) noexcept
    {
        const HMONITOR monitor = ::MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY); // the primary monitor holds (0, 0)
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (::GetMonitorInfoW(monitor, &info))
        {
            work = ::Agentmaster::NotifyPixelRect{ info.rcWork.left, info.rcWork.top, info.rcWork.right, info.rcWork.bottom };
        }
        else
        {
            work = ::Agentmaster::NotifyPixelRect{ 0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN) };
        }
        UINT dpiX = 96;
        UINT dpiY = 96;
        if (FAILED(::GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) || dpiX == 0)
        {
            dpiX = 96;
        }
        scale = dpiX / 96.0;
    }
}

namespace winrt::TerminalApp::implementation
{
    // The alias every XAML-generated header declares here: this file includes none, and without it IInspectable in the handlers
    // below would be the ABI ::IInspectable (C2039 'try_as'; the memory "internal-h-new-tu-traps", trap 2).
    using IInspectable = ::winrt::Windows::Foundation::IInspectable;

    /// <summary>One card window and what it shows now (declared in the header; see there for why it is defined here).</summary>
    struct AgentNotificationCards::Card
    {
        HWND hwnd{ nullptr }; // the popup window (kept for the process's life, hidden between cards)
        HWND island{ nullptr }; // the XAML island's own child window inside it (sized to the popup's client area)
        winrt::Windows::UI::Xaml::Hosting::DesktopWindowXamlSource source{ nullptr }; // the island
        Grid root{ nullptr }; // the card's content (rebuilt for every card it shows)
        std::shared_ptr<AgentStatusGlyph> glyph; // the live status icon in it (Shutdown() before it is dropped)
        std::wstring sessionId; // the session it shows ("" = free)
        AgentNotificationCardHandlers handlers; // its gestures' handlers
        ::Agentmaster::NotificationCardClock clock; // its on-screen clock (paused while hovered)
        bool hovered{ false }; // the pointer rests on it (the clock is paused for the hover)
        bool menuOpen{ false }; // the tab's context menu is open on it (the clock is paused until the menu closes)
        double heightDip{ 0 }; // the content's measured height, in DIPs
        int64_t shownSeq{ 0 }; // the order it came on screen (the newest has the largest)
    };

    AgentNotificationCards::~AgentNotificationCards() = default;

    AgentNotificationCards& AgentNotificationCards::ForThisThread()
    {
        // One host per UI thread, deliberately leaked: its windows and islands live as long as the process, and a destructor
        // run at exit would release XAML objects after the thread's XAML core is gone (the CLAUDE.md teardown gotcha).
        thread_local AgentNotificationCards* host = nullptr;
        if (!host)
        {
            host = new AgentNotificationCards();
        }
        return *host;
    }

    int64_t AgentNotificationCards::_NowMs() noexcept
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    LRESULT CALLBACK AgentNotificationCards::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept
    {
        try
        {
            switch (msg)
            {
            case WM_SIZE:
                // The island fills the popup's client area: XAML lays the card out in the island's size.
                if (auto* card = ForThisThread()._CardOf(hwnd); card && card->island)
                {
                    ::SetWindowPos(card->island, nullptr, 0, 0, LOWORD(lParam), HIWORD(lParam), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }
                return 0;
            case WM_DPICHANGED:
            case WM_DISPLAYCHANGE:
                ForThisThread().Relayout();
                return msg == WM_DPICHANGED ? 0 : ::DefWindowProcW(hwnd, msg, wParam, lParam);
            case WM_SETTINGCHANGE:
                if (wParam == SPI_SETWORKAREA)
                {
                    ForThisThread().Relayout(); // the taskbar moved or changed size: the stack follows the work area
                }
                break;
            case WM_CLOSE:
                // Alt+F4 on an activated card (or a shell close): the card leaves like ✕ — the window itself is kept for reuse.
                if (auto* card = ForThisThread()._CardOf(hwnd); card && !card->sessionId.empty())
                {
                    ForThisThread().Close(card->sessionId);
                }
                return 0;
            default:
                break;
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the message gets Windows' default handling.
            ::Agentmaster::AgentLogCaughtException(L"AgentNotificationCards::WndProc");
        }
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    std::unique_ptr<AgentNotificationCards::Card> AgentNotificationCards::_CreateCardWindow()
    {
        static bool classRegistered = false;
        const HINSTANCE module = ::GetModuleHandleW(nullptr);
        if (!classRegistered)
        {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_DROPSHADOW; // a shadow under the card, like Windows' own banners
            wc.lpfnWndProc = &AgentNotificationCards::WndProc;
            wc.hInstance = module;
            wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kCardWindowClass;
            if (!::RegisterClassExW(&wc) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            {
                winrt::throw_last_error();
            }
            classRegistered = true;
        }
        auto card = std::make_unique<Card>();
        // A tool window (no taskbar button, not in Alt+Tab), always on top, born hidden on the main screen. It is NOT a
        // no-activate window: a click may activate it, so the tab menu a right click opens on it gets the keyboard; showing it
        // never activates it (SWP_NOACTIVATE), so a card popping up never takes the user's typing.
        card->hwnd = ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kCardWindowClass, L"Agentmaster notification", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, module, nullptr);
        if (!card->hwnd)
        {
            winrt::throw_last_error();
        }
        // Windows 11's rounded corners and a dark frame (both no-ops before Windows 11: the attributes are refused, harmlessly).
        const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        ::DwmSetWindowAttribute(card->hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        const BOOL dark = TRUE;
        ::DwmSetWindowAttribute(card->hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        const COLORREF border = kFrameBorder;
        ::DwmSetWindowAttribute(card->hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));

        // The XAML island: attached once, kept for the window's life (re-filled for every card).
        card->source = winrt::Windows::UI::Xaml::Hosting::DesktopWindowXamlSource{};
        const auto native = card->source.as<IDesktopWindowXamlSourceNative>();
        winrt::check_hresult(native->AttachToWindow(card->hwnd));
        winrt::check_hresult(native->get_WindowHandle(&card->island));
        return card;
    }

    void AgentNotificationCards::_BuildContent(Card& card, const AgentNotificationCardData& data)
    {
        if (card.glyph)
        {
            card.glyph->Shutdown(); // the previous card's icon stops for good before its tree is dropped
            card.glyph.reset();
        }
        const auto white = winrt::Windows::UI::Colors::White();
        Grid root;
        root.Width(::Agentmaster::kNotificationCardWidthDip);
        root.Background(SolidColorBrush{ kCardBody });
        root.RequestedTheme(ElementTheme::Dark); // the Agentmaster UI is always dark (CLAUDE.md Conventions)
        StackPanel body;
        body.Orientation(Orientation::Vertical);
        body.Padding(ThicknessHelper::FromLengths(0, 0, 0, 12));

        // 1. The BAND: the session's color, the title in its ink, the marks (note, tags, pin) and ✕.
        {
            Grid band;
            band.Background(SolidColorBrush{ data.hasBand ? data.bandColor : kNeutralBand });
            band.Padding(ThicknessHelper::FromLengths(12, 7, 6, 7));
            ColumnDefinition titleCol;
            titleCol.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            ColumnDefinition marksCol;
            marksCol.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            ColumnDefinition closeCol;
            closeCol.Width(GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
            band.ColumnDefinitions().Append(titleCol);
            band.ColumnDefinitions().Append(marksCol);
            band.ColumnDefinitions().Append(closeCol);
            const Color inkColor = data.darkInk ? Color{ 0xFF, 0x10, 0x10, 0x10 } : Color{ 0xFF, 0xF0, 0xF0, 0xF0 };
            auto title = Line(data.title, 14, SolidColorBrush{ inkColor }, 1);
            title.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
            title.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(title, 0);
            band.Children().Append(title);
            StackPanel marks;
            marks.Orientation(Orientation::Horizontal);
            marks.Spacing(4);
            marks.Margin(ThicknessHelper::FromLengths(8, 0, 4, 0));
            marks.VerticalAlignment(VerticalAlignment::Center);
            if (data.hasNote)
            {
                marks.Children().Append(Glyph(L"\xE70B", 12, SolidColorBrush{ inkColor })); // QuickNote: the session has a note
            }
            size_t ribbons = 0;
            for (const auto& tag : data.tags)
            {
                if (++ribbons > 5)
                {
                    break; // five ribbons at most: the title keeps its room (the accessible text names every tag)
                }
                marks.Children().Append(Ribbon(tag.color));
            }
            if (data.pinned)
            {
                marks.Children().Append(Glyph(L"\xE718", 12, SolidColorBrush{ inkColor })); // Pin: pinned to the side panel's top
            }
            Grid::SetColumn(marks, 1);
            band.Children().Append(marks);
            // ✕: closes the card only (the session's notification stays in Windows' notification center until it is read).
            Button close;
            close.Content(Glyph(L"\xE711", 10, SolidColorBrush{ inkColor }));
            close.Width(24);
            close.Height(22);
            close.Padding(ThicknessHelper::FromUniformLength(0));
            close.BorderThickness(ThicknessHelper::FromUniformLength(0));
            close.Background(SolidColorBrush{ winrt::Windows::UI::Colors::Transparent() });
            close.VerticalAlignment(VerticalAlignment::Center);
            AgentSetAccessibleName(close, L"Close this notification");
            AgentSetAutomationId(close, AgentAutomationIdFor(L"am.notify.close.", data.sessionId));
            const HWND hwnd = card.hwnd; // the handlers find the card through its window: never through the card or the tree
            close.Click([hwnd](const IInspectable&, const RoutedEventArgs&) {
                try
                {
                    auto& host = ForThisThread();
                    if (auto* c = host._CardOf(hwnd); c && !c->sessionId.empty())
                    {
                        host.Close(c->sessionId);
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"notification card close"); // Rule #18. Recovery: the card leaves at its time
                }
            });
            close.Tapped([](const IInspectable&, const Input::TappedRoutedEventArgs& e) {
                e.Handled(true); // ✕ is not "open the session": the card's own Tapped must not see this tap
            });
            Grid::SetColumn(close, 2);
            band.Children().Append(close);
            body.Children().Append(band);
        }

        // 2. The STATE ROW: the live icon, the state in its color, the codex pill, how long the turn ran, the model.
        {
            Grid row;
            row.Margin(ThicknessHelper::FromLengths(12, 6, 12, 0));
            for (const auto width : { 0.0, 0.0, 0.0, 1.0, 0.0 })
            {
                ColumnDefinition col;
                col.Width(width > 0 ? GridLengthHelper::FromValueAndType(1, GridUnitType::Star) : GridLengthHelper::FromValueAndType(0, GridUnitType::Auto));
                row.ColumnDefinitions().Append(col);
            }
            card.glyph = AgentStatusGlyph::Create();
            card.glyph->SetStateColor(data.stateColor);
            card.glyph->SetPending(data.draft, data.draftColor, data.draftPulses);
            card.glyph->SetFlashRing(data.ring, data.ringBrush);
            card.glyph->SetCacheWarm(data.warm, data.warmColor);
            // The side panel's icon, 1.25 × (the card's text is 1.2-1.25 × the side panel's): a Viewbox scales its layout and its
            // composition motions alike.
            Viewbox iconBox;
            iconBox.Width(18 * kIconScale);
            iconBox.Height(22 * kIconScale);
            iconBox.Child(card.glyph->Root());
            iconBox.Margin(ThicknessHelper::FromLengths(-5, 0, 2, 0)); // the dot lines up with the band's title, as on the card
            Grid::SetColumn(iconBox, 0);
            row.Children().Append(iconBox);
            // The texts center on the DOT (the icon's 18 DIP cell), not on the whole icon with its 4 DIP band of draft dots.
            const double textTop = (18 * kIconScale - 17.0) / 2.0;
            auto state = Line(data.stateLabel, 13, Ink(data.stateColor, 0.95), 1);
            state.Margin(ThicknessHelper::FromLengths(4, textTop, 0, 0));
            Grid::SetColumn(state, 1);
            row.Children().Append(state);
            if (data.codex)
            {
                auto pill = Line(L"codex", 11, SolidColorBrush{ Color{ 0xFF, 0x2E, 0xB8, 0xA8 } }, 1); // the board's teal Codex pill color
                pill.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
                pill.Margin(ThicknessHelper::FromLengths(6, textTop + 1, 0, 0));
                Grid::SetColumn(pill, 2);
                row.Children().Append(pill);
            }
            if (!data.span.empty())
            {
                auto span = Line(L" \x00B7 " + data.span, 12, Ink(white, 0.5), 1);
                span.Margin(ThicknessHelper::FromLengths(2, textTop + 0.5, 0, 0));
                Grid::SetColumn(span, 3);
                row.Children().Append(span);
            }
            if (!data.modelEffort.empty())
            {
                auto model = Line(data.modelEffort, 11.5, Ink(white, 0.45), 1);
                model.Margin(ThicknessHelper::FromLengths(8, textTop + 1, 0, 0));
                Grid::SetColumn(model, 4);
                row.Children().Append(model);
            }
            body.Children().Append(row);
        }

        // 3. The FOLDER line: "<leaf> / <branch>", dim (the side panel card's own line).
        if (!data.folderLine.empty())
        {
            auto folder = Line(data.folderLine, 11.5, Ink(white, 0.55), 1);
            folder.Margin(ThicknessHelper::FromLengths(12, 0, 12, 0));
            body.Children().Append(folder);
        }

        // 4. The AI SUMMARY: the fast context, brightest after the title.
        if (!data.summary.empty())
        {
            auto summary = Line(data.summary, 13.5, Ink(white, 0.95), 3);
            summary.Margin(ThicknessHelper::FromLengths(12, 8, 12, 0));
            body.Children().Append(summary);
        }

        // 5. The PROMPT that ended, and Claude's reply (or what it waits on / what failed).
        if (!data.prompt.empty())
        {
            body.Children().Append(LabeledRow(L"YOU", data.prompt, 0.85));
        }
        if (!data.reply.empty())
        {
            body.Children().Append(LabeledRow(data.replyLabel.empty() ? std::wstring{ L"CLAUDE" } : data.replyLabel, data.reply, 0.62));
        }

        // 6. The QUEUE: how many prompts wait, and the next one.
        if (!data.queueLine.empty())
        {
            auto queue = Line(data.queueLine, 11.5, Ink(white, 0.5), 1);
            queue.Margin(ThicknessHelper::FromLengths(12, 7, 12, 0));
            body.Children().Append(queue);
        }

        root.Children().Append(body);
        AgentSetAutomationId(root, AgentAutomationIdFor(L"am.notify.card.", data.sessionId));
        AgentSetAccessibleName(root, data.accessibleText);

        // The gestures: each finds the card through its window handle, so no handler holds the card, the root or the host.
        const HWND hwnd = card.hwnd;
        root.Tapped([hwnd](const IInspectable&, const Input::TappedRoutedEventArgs&) {
            try
            {
                auto& host = ForThisThread();
                auto* c = host._CardOf(hwnd);
                if (!c || c->sessionId.empty())
                {
                    return;
                }
                const std::wstring sessionId = c->sessionId;
                const auto activate = c->handlers.activate; // copied: the close below drops the card's handlers
                ::Agentmaster::LogNav(L"notify-card click " + ::Agentmaster::ShortId(sessionId) + L" (card -> foreground window + jump to tab)");
                host.Close(sessionId);
                if (activate)
                {
                    activate(sessionId);
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"notification card click"); // Rule #18. Recovery: nothing jumps; the card is gone or stays
            }
        });
        root.RightTapped([hwnd](const IInspectable& sender, const Input::RightTappedRoutedEventArgs& e) {
            e.Handled(true);
            try
            {
                auto& host = ForThisThread();
                auto* c = host._CardOf(hwnd);
                const auto anchor = sender.try_as<UIElement>();
                if (!c || c->sessionId.empty() || !c->handlers.contextMenu || !anchor)
                {
                    return;
                }
                const auto menu = c->handlers.contextMenu(c->sessionId, anchor, e.GetPosition(anchor));
                if (!menu)
                {
                    return;
                }
                // The card holds still while the menu is open: its clock pauses until the menu closes (one-shot handler).
                c->menuOpen = true;
                host._SyncClock(*c);
                auto token = std::make_shared<winrt::event_token>();
                *token = menu.Closed([hwnd, token, weakMenu = winrt::make_weak(menu)](const IInspectable&, const IInspectable&) {
                    try
                    {
                        auto& h = ForThisThread();
                        if (auto* cc = h._CardOf(hwnd))
                        {
                            cc->menuOpen = false;
                            h._SyncClock(*cc);
                        }
                        if (const auto m = weakMenu.get())
                        {
                            m.Closed(*token);
                        }
                    }
                    catch (...)
                    {
                        ::Agentmaster::AgentLogCaughtException(L"notification card menu closed"); // Rule #18. Recovery: the clock runs on hover's end
                    }
                });
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"notification card right click"); // Rule #18. Recovery: no menu
            }
        });
        root.PointerEntered([hwnd](const IInspectable&, const Input::PointerRoutedEventArgs&) {
            auto& host = ForThisThread();
            if (auto* c = host._CardOf(hwnd))
            {
                c->hovered = true;
                host._SyncClock(*c);
            }
        });
        root.PointerExited([hwnd](const IInspectable&, const Input::PointerRoutedEventArgs&) {
            auto& host = ForThisThread();
            if (auto* c = host._CardOf(hwnd))
            {
                c->hovered = false;
                host._SyncClock(*c);
            }
        });

        // Into the island, then measured at the card's width: the window is sized to the content's own height.
        card.source.Content(root);
        root.Measure(winrt::Windows::Foundation::Size{ static_cast<float>(::Agentmaster::kNotificationCardWidthDip), std::numeric_limits<float>::infinity() });
        card.heightDip = std::max(48.0, static_cast<double>(root.DesiredSize().Height));
        card.root = std::move(root);
    }

    void AgentNotificationCards::_Present(Card& card, const AgentNotificationCardData& data, AgentNotificationCardHandlers handlers)
    {
        _BuildContent(card, data);
        card.sessionId = data.sessionId;
        card.handlers = std::move(handlers);
        card.hovered = false;
        card.menuOpen = false;
        ::Agentmaster::StartNotificationCardClock(card.clock, _NowMs());
        card.shownSeq = ++_seq;
        Relayout();
        // A screen reader hears the card when it appears (best effort: a peer may be missing on an off-screen island).
        try
        {
            if (const auto peer = Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(card.root))
            {
                peer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::ItemAdded,
                                            Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                                            winrt::hstring{ data.accessibleText },
                                            L"AgentmasterNotificationCard");
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"notification card announce"); // Rule #18. Recovery: the card shows unannounced
        }
        _UpdateTimer();
    }

    void AgentNotificationCards::Show(AgentNotificationCardData data, AgentNotificationCardHandlers handlers) noexcept
    {
        try
        {
            if (data.sessionId.empty())
            {
                return;
            }
            // The same session's card on screen: replaced in place, and it becomes the newest.
            if (auto* same = _CardFor(data.sessionId))
            {
                _Present(*same, data, std::move(handlers));
                return;
            }
            // The same session waiting in line: its newer card takes the old one's place in line.
            for (auto& waiting : _waiting)
            {
                if (waiting.first.sessionId == data.sessionId)
                {
                    waiting = { std::move(data), std::move(handlers) };
                    return;
                }
            }
            size_t shown = 0;
            Card* free = nullptr;
            for (auto& c : _cards)
            {
                if (c->sessionId.empty())
                {
                    free = free ? free : c.get();
                }
                else
                {
                    ++shown;
                }
            }
            if (shown >= ::Agentmaster::kNotificationCardsOnScreenMax)
            {
                _waiting.emplace_back(std::move(data), std::move(handlers)); // in line until a card leaves
                return;
            }
            if (!free)
            {
                _cards.push_back(_CreateCardWindow());
                free = _cards.back().get();
            }
            _Present(*free, data, std::move(handlers));
        }
        catch (...)
        {
            // Rule #18. Recovery: this card is dropped; the Windows notification in the notification center still holds it.
            ::Agentmaster::AgentLogCaughtException(L"AgentNotificationCards::Show");
        }
    }

    void AgentNotificationCards::Close(const std::wstring& sessionId) noexcept
    {
        try
        {
            _waiting.erase(std::remove_if(_waiting.begin(), _waiting.end(), [&](const auto& w) { return w.first.sessionId == sessionId; }), _waiting.end());
            if (auto* card = _CardFor(sessionId))
            {
                _Retire(*card);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentNotificationCards::Close"); // Rule #18. Recovery: the card leaves at its time
        }
    }

    bool AgentNotificationCards::Has(const std::wstring& sessionId) const noexcept
    {
        for (const auto& c : _cards)
        {
            if (c->sessionId == sessionId && !sessionId.empty())
            {
                return true;
            }
        }
        for (const auto& w : _waiting)
        {
            if (w.first.sessionId == sessionId)
            {
                return true;
            }
        }
        return false;
    }

    void AgentNotificationCards::_Retire(Card& card) noexcept
    {
        try
        {
            ::ShowWindow(card.hwnd, SW_HIDE);
            if (card.glyph)
            {
                card.glyph->Shutdown(); // every motion stops before the tree goes (the icon's ownership rule)
                card.glyph.reset();
            }
            card.source.Content(nullptr); // the card's tree is dropped with its handlers; the island stays for the next card
            card.root = nullptr;
            card.sessionId.clear();
            card.handlers = {};
            card.hovered = false;
            card.menuOpen = false;
            if (!_waiting.empty())
            {
                // The next card in line takes the window that just freed.
                auto next = std::move(_waiting.front());
                _waiting.pop_front();
                _Present(card, next.first, std::move(next.second));
                return;
            }
            Relayout();
            _UpdateTimer();
        }
        catch (...)
        {
            // Rule #18. Recovery: the window is hidden (the first step); a waiting card shows at the next retire.
            ::Agentmaster::AgentLogCaughtException(L"AgentNotificationCards::_Retire");
        }
    }

    AgentNotificationCards::Card* AgentNotificationCards::_CardOf(HWND hwnd) noexcept
    {
        for (auto& c : _cards)
        {
            if (c->hwnd == hwnd)
            {
                return c.get();
            }
        }
        return nullptr;
    }

    AgentNotificationCards::Card* AgentNotificationCards::_CardFor(const std::wstring& sessionId) noexcept
    {
        if (sessionId.empty())
        {
            return nullptr;
        }
        for (auto& c : _cards)
        {
            if (c->sessionId == sessionId)
            {
                return c.get();
            }
        }
        return nullptr;
    }

    void AgentNotificationCards::Relayout() noexcept
    {
        try
        {
            std::vector<Card*> shown;
            for (auto& c : _cards)
            {
                if (!c->sessionId.empty())
                {
                    shown.push_back(c.get());
                }
            }
            std::sort(shown.begin(), shown.end(), [](const Card* a, const Card* b) { return a->shownSeq < b->shownSeq; }); // oldest first
            ::Agentmaster::NotifyPixelRect work;
            double scale = 1.0;
            MainScreen(work, scale);
            const int widthPx = static_cast<int>(std::lround(::Agentmaster::kNotificationCardWidthDip * scale));
            std::vector<int> heights;
            heights.reserve(shown.size());
            for (const auto* c : shown)
            {
                heights.push_back(static_cast<int>(std::ceil(c->heightDip * scale)));
            }
            const auto rects = ::Agentmaster::LayoutNotificationCards(work,
                                                                      widthPx,
                                                                      heights,
                                                                      static_cast<int>(std::lround(::Agentmaster::kNotificationCardEdgeGapDip * scale)),
                                                                      static_cast<int>(std::lround(::Agentmaster::kNotificationCardStackGapDip * scale)));
            for (size_t i = 0; i < shown.size() && i < rects.size(); ++i)
            {
                const auto& r = rects[i];
                // Topmost, shown, never activated: a card popping up or moving never takes the keyboard from the user.
                ::SetWindowPos(shown[i]->hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentNotificationCards::Relayout"); // Rule #18. Recovery: the cards keep their places
        }
    }

    void AgentNotificationCards::_SyncClock(Card& card) noexcept
    {
        if (card.hovered || card.menuOpen)
        {
            ::Agentmaster::PauseNotificationCardClock(card.clock, _NowMs());
        }
        else
        {
            ::Agentmaster::ResumeNotificationCardClock(card.clock, _NowMs());
        }
    }

    void AgentNotificationCards::_UpdateTimer() noexcept
    {
        try
        {
            bool any = false;
            for (const auto& c : _cards)
            {
                any = any || !c->sessionId.empty();
            }
            if (!any)
            {
                if (_timer)
                {
                    _timer.Stop();
                }
                return;
            }
            if (!_timer)
            {
                _timer = DispatcherTimer{};
                _timer.Interval(kTickPeriod);
                // The host is per thread and never destroyed: the handler may reach it through ForThisThread at any time.
                _timer.Tick([](const IInspectable&, const IInspectable&) { ForThisThread()._OnTick(); });
            }
            if (!_timer.IsEnabled())
            {
                _timer.Start();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentNotificationCards::_UpdateTimer"); // Rule #18. Recovery: cards leave by ✕, a click or a read
        }
    }

    void AgentNotificationCards::_OnTick() noexcept
    {
        try
        {
            const int64_t now = _NowMs();
            // Collect first: a retire changes which card shows what (the next waiting card moves in).
            std::vector<std::wstring> due;
            for (const auto& c : _cards)
            {
                if (!c->sessionId.empty() && ::Agentmaster::NotificationCardRemainingMs(c->clock, now, ::Agentmaster::kNotificationCardOnScreenMs) == 0)
                {
                    due.push_back(c->sessionId);
                }
            }
            for (const auto& sessionId : due)
            {
                if (auto* card = _CardFor(sessionId))
                {
                    _Retire(*card);
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentNotificationCards::_OnTick"); // Rule #18. Recovery: the next tick tries again
        }
    }
}
