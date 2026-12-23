// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — PERSISTENCE.md §21 (the owner's pick "Save the window's normal rect"), the pure half (WindowNormalRect.h):
//   1. the source of the normal rectangle: the window's own while normal or snapped, the placement's while maximized or
//      minimized;
//   2. workspace -> screen: no offset with a bottom taskbar, the work area's offset with a top or left one, a monitor left of
//      the primary;
//   3. the DPI scaling of the size between monitors (the position kept, rounding, 0 read as 96, equal DPIs untouched);
//   4. the floor: 400 x 300 DIPs at 96 and at 144 DPI, the production record that shrank to 10 px;
//   5. the reachable title bar: the probe point is the top edge's middle (a window at a monitor's left edge, whose invisible
//      border is off screen, still counts as reachable);
//   6. moving onto a work area (the size kept, cut to the work area when larger) and centering;
//   7. the old drift reproduced and the round trip: what the old recipe did to production's window {c00b39cc, and that the
//      normal rectangle restores the same rect it saved.
// The window host's Win32 half (GetWindowPlacement, MonitorFromPoint, SetWindowPos) and the record's capture are checked live
// after the build.

#include "m5_tests.h"

#include <string>

#include "../WindowNormalRect.h"

namespace
{
    using Agentmaster::CenterRectIn;
    using Agentmaster::MoveRectIntoWorkArea;
    using Agentmaster::NormalRectSource;
    using Agentmaster::PickNormalRectSource;
    using Agentmaster::RestoreSizeUsable;
    using Agentmaster::RestoreSizeUsableDip;
    using Agentmaster::ScaleRectSizeForDpi;
    using Agentmaster::ScreenRect;
    using Agentmaster::TitleBarProbePoint;
    using Agentmaster::WorkspaceToScreen;

    /// <summary>
    /// The old recipe's restart, as the code did it before PERSISTENCE.md §21: the record saved the terminal area's size — the
    /// window's content minus the side panel's column and splitter, and (with the auto-hidden row floating over the content) the
    /// full content height — and the restore made that the content and added the fixed 40-px title bar.
    /// </summary>
    /// <param name="contentWidth">The window's content width before the restart, in DIPs.</param>
    /// <param name="contentHeight">The window's content height (below a docked row, or the whole client with a floating row).</param>
    /// <param name="sidePanelPx">The side panel's column plus its 3-px splitter, in DIPs.</param>
    /// <param name="rowFloats">Whether the auto-hiding tab row floats over the content.</param>
    /// <param name="newWidth">Receives the content width after the restart.</param>
    /// <param name="newHeight">Receives the content height after the restart.</param>
    void OldRecipeRestart(double contentWidth, double contentHeight, double sidePanelPx, bool rowFloats, double& newWidth, double& newHeight)
    {
        const double savedWidth = contentWidth - sidePanelPx; // _tabContent excludes the side panel's column and splitter
        const double savedHeight = contentHeight; // _tabContent spans the floating row's 40 px, or sits below a docked row
        // The restore: the saved size becomes the content area (+40 title bar on top); the content then measures the window
        // again — the whole width, and the client height minus a docked row's 40 (a floating row takes none).
        newWidth = savedWidth;
        newHeight = rowFloats ? savedHeight + 40.0 : savedHeight;
    }
}

void TestWindowNormalRect()
{
    // 1. which rectangle.
    {
        CHECK(PickNormalRectSource(false, false) == NormalRectSource::WindowRect, "source: a normal (or snapped) window uses its own rectangle");
        CHECK(PickNormalRectSource(true, false) == NormalRectSource::Placement, "source: a maximized window uses the placement's normal rectangle");
        CHECK(PickNormalRectSource(false, true) == NormalRectSource::Placement, "source: a minimized window uses the placement's (its own is the -32000 parking spot)");
        CHECK(PickNormalRectSource(true, true) == NormalRectSource::Placement, "source: minimized from maximized uses the placement's");
    }

    // 2. workspace -> screen.
    {
        const ScreenRect monitor{ 0, 0, 1920, 1080 };
        const ScreenRect bottomTaskbar{ 0, 0, 1920, 1032 };
        const ScreenRect topTaskbar{ 0, 48, 1920, 1080 };
        const ScreenRect leftTaskbar{ 60, 0, 1920, 1080 };
        const ScreenRect r{ 100, 200, 900, 800 };
        CHECK(WorkspaceToScreen(r, bottomTaskbar, monitor) == r, "workspace: a bottom taskbar moves nothing (Windows 11's only taskbar)");
        CHECK((WorkspaceToScreen(r, topTaskbar, monitor) == ScreenRect{ 100, 248, 900, 848 }), "workspace: a top taskbar moves the rect down by its height");
        CHECK((WorkspaceToScreen(r, leftTaskbar, monitor) == ScreenRect{ 160, 200, 960, 800 }), "workspace: a left taskbar moves the rect right by its width");
        // A monitor LEFT of the primary (production's second screen at x = -1920), taskbar at its bottom: no offset.
        const ScreenRect left{ -1920, -34, 0, 1046 };
        const ScreenRect leftWork{ -1920, -34, 0, 998 };
        const ScreenRect onLeft{ -1800, 10, -600, 900 };
        CHECK(WorkspaceToScreen(onLeft, leftWork, left) == onLeft, "workspace: a monitor left of the primary with a bottom taskbar moves nothing");
    }

    // 3. DPI scaling of the size.
    {
        const ScreenRect r{ -1800, 100, -600, 900 }; // 1200 x 800
        CHECK(ScaleRectSizeForDpi(r, 96, 96) == r, "dpi: equal DPIs leave the rect untouched");
        CHECK((ScaleRectSizeForDpi(r, 96, 144) == ScreenRect{ -1800, 100, 0, 1300 }), "dpi: 96 -> 144 grows the size 1.5x and keeps the top-left");
        CHECK((ScaleRectSizeForDpi(r, 144, 96) == ScreenRect{ -1800, 100, -1000, 633 }), "dpi: 144 -> 96 shrinks it (800 * 2/3 = 533.3 rounds to 533)");
        CHECK(ScaleRectSizeForDpi(r, 0, 96) == r, "dpi: a saved DPI of 0 reads as 96");
        CHECK((ScaleRectSizeForDpi(ScreenRect{ 0, 0, 1001, 1001 }, 96, 120) == ScreenRect{ 0, 0, 1251, 1251 }), "dpi: 1001 * 1.25 = 1251.25 rounds to the nearest pixel");
    }

    // 4. the floor.
    {
        CHECK(RestoreSizeUsableDip(400, 300), "floor: exactly 400 x 300 DIPs restores");
        CHECK(!RestoreSizeUsableDip(399, 900), "floor: 399 DIPs wide does not");
        CHECK(!RestoreSizeUsableDip(1200, 299), "floor: 299 DIPs tall does not");
        CHECK(!RestoreSizeUsableDip(10, 899), "floor: production's record that shrank to 10 x 899 does not restore (its terminal could not start)");
        CHECK(RestoreSizeUsable(600, 450, 144), "floor: 600 x 450 px at 144 DPI = 400 x 300 DIPs restores");
        CHECK(!RestoreSizeUsable(500, 450, 144), "floor: 500 px at 144 DPI = 333 DIPs does not");
        CHECK(RestoreSizeUsable(400, 300, 0), "floor: a DPI of 0 reads as 96");
    }

    // 5. the reachable title bar.
    {
        const ScreenRect atLeftEdge{ -7, 0, 993, 700 }; // snapped / placed at the monitor's left edge: the invisible border is off screen
        const auto probe = TitleBarProbePoint(atLeftEdge);
        CHECK(probe.x == 493 && probe.y == 1, "title bar: the probe is the top edge's middle, one pixel down");
        CHECK(probe.x >= 0, "title bar: a window at the left edge probes ON the monitor, though its corner is off it");
    }

    // 6. moving and centering.
    {
        const ScreenRect work{ 0, 0, 1920, 1032 };
        CHECK((MoveRectIntoWorkArea(ScreenRect{ 3000, 200, 4200, 1000 }, work) == ScreenRect{ 0, 0, 1200, 800 }), "move: an unreachable rect moves to the work area's top-left, keeping its size");
        CHECK((MoveRectIntoWorkArea(ScreenRect{ 3000, 200, 6000, 2400 }, work) == ScreenRect{ 0, 0, 1920, 1032 }), "move: a rect larger than the work area is cut to it");
        CHECK((CenterRectIn(ScreenRect{ 0, 0, 1000, 600 }, work) == ScreenRect{ 460, 216, 1460, 816 }), "center: the size is centered in the work area");
    }

    // 7. the old drift, and the round trip.
    {
        // Production's window {c00b39cc after the auto-hiding row was turned on (side panel at its 192-px minimum + the 3-px
        // splitter): 400 x 819 -> 205 x 859 -> 10 x 899, as its backups recorded.
        double w = 400 + 195, h = 819; // the content as the window had it when the 400 x 819 record was saved
        double nw = 0, nh = 0;
        OldRecipeRestart(w, h, 195, true, nw, nh);
        CHECK(nw == 400 && nh == 859, "drift (old recipe): one restart takes the window 595 -> 400 wide (-195) and 819 -> 859 tall (+40) with the floating row");
        OldRecipeRestart(nw, nh, 195, true, nw, nh);
        CHECK(nw == 205 && nh == 899, "drift (old recipe): the next restart repeats it - the window 205 x 899, whose record then reads 10 x 899 (production's last backup)");
        OldRecipeRestart(nw, nh, 195, false, nw, nh);
        CHECK(nw == 10 && nh == 899, "drift (old recipe): with the row docked the height holds, the width still loses the side panel");
        // The normal rectangle: saved at 96 DPI and restored on the same monitor, the window gets the SAME outer rect back, at
        // every restart (nothing inside the window takes part).
        const ScreenRect saved{ 100, 80, 1263, 1070 };
        ScreenRect restored = saved;
        for (int restart = 0; restart < 5; ++restart)
        {
            restored = ScaleRectSizeForDpi(restored, 96, 96);
        }
        CHECK(restored == saved, "normal rect: five restarts on the same monitor give back the exact rect");
    }
}
