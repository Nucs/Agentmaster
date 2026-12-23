// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (PERSISTENCE.md §21, the owner's pick "Save the window's normal rect"): the rules for a window record's
// NORMAL RECTANGLE — pure, std-only (no <windows.h>), harness-tested (TestWindowNormalRect, tests/tests_window_normal_rect.cpp).
//
// Why: a window record used to save `_tabContent`'s size — the terminal area alone — and the restore turned it into the window's
// content and added a fixed 40-px title bar (TerminalWindow::GetLaunchDimensions). The terminal area leaves out the side
// panel's column (192-259 px) and its splitter, and with the auto-hiding tab row (which floats over the content) it includes
// the row's 40 px, so a window that was not maximized came back narrower by the side panel and 40 px taller at EVERY restart:
// production's window {c00b39cc went 1163 -> 904 -> 702 -> 519 -> 153 px wide, then (widened by hand) 400 -> 205 -> 10 px,
// where its terminal could not start. The record now keeps the window's own NORMAL rectangle — what Windows gives back from
// maximized or minimized — captured by the window host (AppHost) and re-applied by it at launch as the exact outer rect, so
// nothing inside the window (a column, a floating row) can skew it again; a maximized window also gets its real restore-down
// size back. The older size fields stay, written as before, for a record an older build reads and as the fallback.
//
// The pieces: which rectangle IS the normal one (PickNormalRectSource), the workspace -> screen conversion a placement's
// rectangle needs (WorkspaceToScreen), the DPI scaling of a size moving between monitors (ScaleRectSizeForDpi), the floor
// below which a saved size is not restored (RestoreSizeUsable*), the reachable-title-bar point (TitleBarProbePoint), the
// move back onto a work area (MoveRectIntoWorkArea) and the centering (CenterRectIn).

#pragma once

#include <cstdint>

namespace Agentmaster
{
    // A rectangle in SCREEN pixels — Win32's RECT (left, top, right exclusive, bottom exclusive) without <windows.h>, so the
    // record, the window host and the harness share one type for the rules below.
    struct ScreenRect
    {
        int32_t left{ 0 };
        int32_t top{ 0 };
        int32_t right{ 0 };
        int32_t bottom{ 0 };

        // The width in pixels (right - left; negative for an inverted rect). Never throws.
        constexpr int32_t Width() const noexcept
        {
            return right - left;
        }

        // The height in pixels (bottom - top). Never throws.
        constexpr int32_t Height() const noexcept
        {
            return bottom - top;
        }

        // True for a rect with no area (a zero or negative width or height) — "no rectangle". Never throws.
        constexpr bool Empty() const noexcept
        {
            return Width() <= 0 || Height() <= 0;
        }

        // Field-wise equality (the harness compares results). Never throws.
        constexpr bool operator==(const ScreenRect& o) const noexcept
        {
            return left == o.left && top == o.top && right == o.right && bottom == o.bottom;
        }
    };

    // The smallest window a saved size is restored at, in DIPs: a record below it (a window the old drift shrank to 10 px) gets
    // the default size instead. 400 x 300 leaves a usable terminal beside the side panel's 192-px minimum.
    inline constexpr double kRestoreMinWidthDip = 400.0;
    inline constexpr double kRestoreMinHeightDip = 300.0;

    // Windows' default DPI (USER_DEFAULT_SCREEN_DPI), the DPI at which a DIP is a pixel.
    inline constexpr uint32_t kDefaultScreenDpi = 96;

    // Which rectangle is the window's NORMAL one.
    enum class NormalRectSource : uint8_t
    {
        // The window's own rectangle (GetWindowRect): a normal or SNAPPED window — what the user sees, which is what comes back.
        WindowRect,
        // The placement's normal rectangle (GetWindowPlacement's rcNormalPosition, in WORKSPACE coordinates): a maximized or
        // minimized window — its own rectangle is the maximized one, or the minimized parking spot (-32000).
        Placement,
    };

    // Pick the source of the normal rectangle.
    //   maximized — the window is maximized (IsZoomed / showCmd SW_SHOWMAXIMIZED).
    //   minimized — the window is minimized (IsIconic / showCmd SW_SHOWMINIMIZED).
    // Returns the source. Never throws. (A FULL-SCREEN window is the caller's case: its rectangle is the monitor's, so the
    // record keeps the normal rectangle it had before — TerminalPage::_CaptureWindowRecord.)
    constexpr NormalRectSource PickNormalRectSource(bool maximized, bool minimized) noexcept
    {
        return (maximized || minimized) ? NormalRectSource::Placement : NormalRectSource::WindowRect;
    }

    // Convert a placement's rectangle from WORKSPACE coordinates to screen coordinates: workspace coordinates leave out the
    // appbars (the taskbar) at the top or left of the monitor, so the rect moves by the work area's offset inside its monitor
    // (Chromium's conversion, per monitor; 0 with Windows 11's bottom taskbar).
    //   r       — the rectangle in workspace coordinates.
    //   work    — the work area (rcWork) of the monitor the window is on, in screen coordinates.
    //   monitor — that monitor's rectangle (rcMonitor), in screen coordinates.
    // Returns the rectangle in screen coordinates. Never throws.
    constexpr ScreenRect WorkspaceToScreen(const ScreenRect& r, const ScreenRect& work, const ScreenRect& monitor) noexcept
    {
        const int32_t dx = work.left - monitor.left;
        const int32_t dy = work.top - monitor.top;
        return ScreenRect{ r.left + dx, r.top + dy, r.right + dx, r.bottom + dy };
    }

    // Scale a saved rectangle's SIZE from the DPI it was captured at to the DPI of the monitor it lands on, keeping its top-left
    // corner (a position is a screen pixel, the same on every DPI). Rounds to the nearest pixel.
    //   r       — the saved rectangle.
    //   fromDpi — the DPI of its monitor at capture (0 reads as 96).
    //   toDpi   — the DPI of the monitor it lands on now (0 reads as 96).
    // Returns the scaled rectangle (r itself when the two DPIs are equal). Never throws.
    constexpr ScreenRect ScaleRectSizeForDpi(const ScreenRect& r, uint32_t fromDpi, uint32_t toDpi) noexcept
    {
        const uint32_t from = fromDpi ? fromDpi : kDefaultScreenDpi;
        const uint32_t to = toDpi ? toDpi : kDefaultScreenDpi;
        if (from == to)
        {
            return r;
        }
        // 64-bit products: a 32-bit size times a DPI (at most a few thousand) cannot overflow them.
        const int64_t w = (static_cast<int64_t>(r.Width()) * to + from / 2) / from;
        const int64_t h = (static_cast<int64_t>(r.Height()) * to + from / 2) / from;
        return ScreenRect{ r.left, r.top, r.left + static_cast<int32_t>(w), r.top + static_cast<int32_t>(h) };
    }

    // Whether a size given in DIPs is big enough to restore (at least kRestoreMinWidthDip x kRestoreMinHeightDip).
    //   widthDip, heightDip — the size.
    // Returns true when both reach the floor. Never throws.
    constexpr bool RestoreSizeUsableDip(double widthDip, double heightDip) noexcept
    {
        return widthDip >= kRestoreMinWidthDip && heightDip >= kRestoreMinHeightDip;
    }

    // Whether a size in pixels at a DPI is big enough to restore (the floor converted to that DPI's pixels).
    //   widthPx, heightPx — the size in pixels.
    //   dpi               — the DPI those pixels are at (0 reads as 96).
    // Returns true when both reach the floor. Never throws.
    constexpr bool RestoreSizeUsable(double widthPx, double heightPx, uint32_t dpi) noexcept
    {
        const double scale = static_cast<double>(dpi ? dpi : kDefaultScreenDpi) / static_cast<double>(kDefaultScreenDpi);
        return RestoreSizeUsableDip(widthPx / scale, heightPx / scale);
    }

    // A point in SCREEN pixels — Win32's POINT without <windows.h>.
    struct ScreenPoint
    {
        int32_t x{ 0 };
        int32_t y{ 0 };
    };

    // The point that must lie on a monitor for the window's title bar to be reachable: the middle of the rectangle's top edge,
    // one pixel down. Not the top-left corner: a window snapped or placed at a monitor's left edge has its invisible resize
    // border (~8 px) left of the screen, so its corner is legitimately off every monitor.
    //   r — the window's outer rectangle.
    // Returns the point. Never throws.
    constexpr ScreenPoint TitleBarProbePoint(const ScreenRect& r) noexcept
    {
        return ScreenPoint{ r.left + r.Width() / 2, r.top + 1 };
    }

    // Move a rectangle onto a work area, keeping its size where it fits: the top-left corner goes to the work area's top-left,
    // and a size larger than the work area is cut to it. Used when the saved title bar lies on no monitor (one unplugged since).
    //   r    — the rectangle.
    //   work — the work area to move onto.
    // Returns the moved rectangle. Never throws.
    constexpr ScreenRect MoveRectIntoWorkArea(const ScreenRect& r, const ScreenRect& work) noexcept
    {
        const int32_t w = r.Width() < work.Width() ? r.Width() : work.Width();
        const int32_t h = r.Height() < work.Height() ? r.Height() : work.Height();
        return ScreenRect{ work.left, work.top, work.left + w, work.top + h };
    }

    // Center a rectangle's size in a work area (the "center on launch" setting).
    //   r    — the rectangle (its size is kept).
    //   work — the work area.
    // Returns the centered rectangle. Never throws.
    constexpr ScreenRect CenterRectIn(const ScreenRect& r, const ScreenRect& work) noexcept
    {
        const int32_t left = work.left + (work.Width() - r.Width()) / 2;
        const int32_t top = work.top + (work.Height() - r.Height()) / 2;
        return ScreenRect{ left, top, left + r.Width(), top + r.Height() };
    }
}
