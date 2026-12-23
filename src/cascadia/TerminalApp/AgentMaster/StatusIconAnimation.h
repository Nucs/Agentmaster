// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the side panel card's STATUS ICON as a looping PICTURE: its geometry and every motion as a function of time
// (doc/agentmaster/NOTIFICATIONS.md §11.3). The Windows-style notification shows the icon beside its title, and the card-style
// notification's silent Windows notification shows it in the notification center; Windows plays an animated GIF in a
// notification (verified on a Windows 11 25H2 test desktop, 2026-11-27: a two-color GIF and the full icon both animated in the
// banner), so the picture moves like the card's own icon: the unread ring blinks, the warm glow breathes, the sparks rise, the
// draft's three dots pulse.
//
// THE TWIN: AgentStatusGlyph.cpp (the card's XAML icon) and AgentAmbientAnimation.{h,cpp} (its composition motions) — every
// constant below names its twin there; change both together. Two deliberate differences, both forced by a GIF loop: the
// motions' cycles are rounded so that every one of them fits a whole number of times into ONE loop (kStatusIconLoopMs = 8400:
// the ring's 1200 ms and the glow's 2800 ms exactly, the embers' 1150 ms as 1200, the dots' 1000 ms as 1050), and the embers
// run their steady phases from the loop's first frame (the XAML's one-time 0 / 380 / 760 ms stagger becomes a third of a cycle
// each, its steady state).
//
// Plain C++ (no Win32): the harness tests the timeline (tests_notify_card.cpp); StatusIconPicture.cpp draws the frames.

#pragma once

#include <array>
#include <cstdint>

namespace Agentmaster
{
    // ===== geometry (DIPs; the twin's constants in brackets) ============================================================

    /// <summary>The icon's width: the 18 DIP cell [AgentStatusGlyph.cpp kWrapWidth].</summary>
    inline constexpr double kStatusIconCellDip = 18.0;
    /// <summary>The band under the cell that holds the draft's dots [kPendingBandHeight].</summary>
    inline constexpr double kStatusIconBandDip = 4.0;
    /// <summary>The state dot's diameter, its black stroke INSIDE that diameter [kDotDiameter, kDotStroke].</summary>
    inline constexpr double kStatusIconDotDip = 10.0;
    inline constexpr double kStatusIconDotStrokeDip = 1.0;
    /// <summary>
    /// The unread ring's diameter: 14 DIP — the card's 13.95 [kRingDiameter] is there only so XAML's layout rounding lands it on
    /// 14 px at every standard scale; a picture is drawn at its own pixel size, so the true 14 is the same look.
    /// </summary>
    inline constexpr double kStatusIconRingDip = 14.0;
    /// <summary>The glow's two discs and their opacities [kGlowOuterDiameter / kGlowOuterOpacity, kGlowInnerDiameter / kGlowInnerOpacity].</summary>
    inline constexpr double kStatusIconGlowOuterDip = 16.0;
    inline constexpr double kStatusIconGlowOuterOpacity = 0.5;
    inline constexpr double kStatusIconGlowInnerDip = 12.5;
    inline constexpr double kStatusIconGlowInnerOpacity = 0.55;
    /// <summary>The draft dots: 2.5 DIP each, 1.5 DIP apart, centered in the band [kPendingDotDiameter, kPendingDotSpacing].</summary>
    inline constexpr double kStatusIconDraftDotDip = 2.5;
    inline constexpr double kStatusIconDraftDotGapDip = 1.5;

    /// <summary>One spark: its resting spot's top-left and its diameter, in the 18 DIP cell [AgentAmbientAnimation.cpp kEmbers].</summary>
    struct StatusIconEmberSpec
    {
        double left;
        double top;
        double diameter;
    };
    inline constexpr std::array<StatusIconEmberSpec, 3> kStatusIconEmbers{ { { 3.8, 2.8, 2.4 }, { 7.6, 1.6, 2.8 }, { 11.8, 2.8, 2.4 } } };
    /// <summary>A spark's climb relative to its resting top: from +1.4 DIP to -1.6 DIP over one cycle [kEmberRiseFrom, kEmberRiseTo].</summary>
    inline constexpr double kStatusIconEmberRiseFromDip = 1.4;
    inline constexpr double kStatusIconEmberRiseToDip = -1.6;

    // ===== the loop =====================================================================================================

    /// <summary>One loop of the picture: 8400 ms, the shortest span every rounded cycle below fills a whole number of times.</summary>
    inline constexpr int kStatusIconLoopMs = 8400;
    /// <summary>One frame: 50 ms (a GIF delay of 5 hundredths), 168 frames per loop.</summary>
    inline constexpr int kStatusIconFrameMs = 50;
    /// <summary>The ring's blink: 600 ms on, 600 ms off, a hard step [AgentLockstepBlink: 1200 ms, edges of 0.05%].</summary>
    inline constexpr int kStatusIconRingCycleMs = 1200;
    /// <summary>The glow's breath: 2800 ms [kAgentCacheWarmGlowCycle], three per loop.</summary>
    inline constexpr int kStatusIconGlowCycleMs = 2800;
    /// <summary>The glow's still opacity and its key frames [kAgentCacheWarmGlowStill, kAgentCacheWarmGlowKeyFrames].</summary>
    inline constexpr double kStatusIconGlowStill = 0.45;
    /// <summary>A spark's cycle: 1200 ms in the picture (the card's 1150 ms, rounded to fill the loop 7 times).</summary>
    inline constexpr int kStatusIconEmberCycleMs = 1200;
    /// <summary>A draft dot's pulse: 1050 ms in the picture (the card's 1000 ms [kAgentDotsPulseCycle], 8 per loop), 160 ms apart.</summary>
    inline constexpr int kStatusIconDraftCycleMs = 1050;
    inline constexpr int kStatusIconDraftStaggerMs = 160;

    static_assert(kStatusIconLoopMs % kStatusIconFrameMs == 0, "the loop must hold whole frames");
    static_assert(kStatusIconLoopMs % kStatusIconRingCycleMs == 0, "the ring's blink must fill the loop");
    static_assert(kStatusIconLoopMs % kStatusIconGlowCycleMs == 0, "the glow's breath must fill the loop");
    static_assert(kStatusIconLoopMs % kStatusIconEmberCycleMs == 0, "the sparks must fill the loop");
    static_assert(kStatusIconLoopMs % kStatusIconDraftCycleMs == 0, "the draft dots must fill the loop");

    /// <summary>The time within a cycle: t mod cycle, never negative (t may be negative after a stagger).</summary>
    /// <param name="t">The time, in milliseconds.</param>
    /// <param name="cycle">The cycle, in milliseconds (positive).</param>
    /// <returns>A value in [0, cycle).</returns>
    inline constexpr int StatusIconPhaseMs(int t, int cycle) noexcept
    {
        const int r = t % cycle;
        return r < 0 ? r + cycle : r;
    }

    /// <summary>Whether the unread ring is lit at time t: the first half of each blink cycle (the twin's loop starts lit).</summary>
    /// <param name="t">The time within the loop, in milliseconds.</param>
    /// <returns>True while lit.</returns>
    inline constexpr bool StatusIconRingLitAt(int t) noexcept
    {
        return StatusIconPhaseMs(t, kStatusIconRingCycleMs) < kStatusIconRingCycleMs / 2;
    }

    /// <summary>
    /// The glow's group opacity at time t: 0.45 -> 0.62 (a quarter in) -> 0.28 (three quarters in) -> 0.45, linear between the
    /// key frames [kAgentCacheWarmGlowKeyFrames; AgentMakeScalarLoop's linear easing].
    /// </summary>
    /// <param name="t">The time within the loop, in milliseconds.</param>
    /// <returns>The opacity, in [0.28, 0.62].</returns>
    inline constexpr double StatusIconGlowOpacityAt(int t) noexcept
    {
        const double p = static_cast<double>(StatusIconPhaseMs(t, kStatusIconGlowCycleMs)) / kStatusIconGlowCycleMs;
        if (p < 0.25)
        {
            return kStatusIconGlowStill + (0.62 - kStatusIconGlowStill) * (p / 0.25);
        }
        if (p < 0.75)
        {
            return 0.62 + (0.28 - 0.62) * ((p - 0.25) / 0.5);
        }
        return 0.28 + (kStatusIconGlowStill - 0.28) * ((p - 0.75) / 0.25);
    }

    /// <summary>A spark at one moment: how visible it is and how far it has climbed from its resting top.</summary>
    struct StatusIconEmberState
    {
        double opacity; // 0..1
        double dyDip; // the offset from its resting top (positive = lower)
    };

    /// <summary>
    /// Spark `i` at time t: it fades in over the first quarter of its cycle (an ember appears already glowing) and out over the
    /// rest, while it climbs linearly from +1.4 to -1.6 DIP [the twin's fade and rise loops]. Spark i runs i thirds of a cycle
    /// behind spark 0 — the twin's steady state after its one-time 0 / 380 / 760 ms stagger.
    /// </summary>
    /// <param name="i">The spark (0..2).</param>
    /// <param name="t">The time within the loop, in milliseconds.</param>
    /// <returns>Its state.</returns>
    inline constexpr StatusIconEmberState StatusIconEmberAt(int i, int t) noexcept
    {
        const int phaseMs = StatusIconPhaseMs(t - i * (kStatusIconEmberCycleMs / 3), kStatusIconEmberCycleMs);
        const double p = static_cast<double>(phaseMs) / kStatusIconEmberCycleMs;
        const double opacity = p < 0.25 ? p / 0.25 : 1.0 - (p - 0.25) / 0.75;
        return StatusIconEmberState{ opacity, kStatusIconEmberRiseFromDip + (kStatusIconEmberRiseToDip - kStatusIconEmberRiseFromDip) * p };
    }

    /// <summary>
    /// Draft dot `j`'s opacity at time t: 1.0 -> 0.3 (half way) -> 1.0, dot j 160 ms behind dot j-1 — the left-to-right
    /// "typing" wave [AgentDotsPulse].
    /// </summary>
    /// <param name="j">The dot (0..2).</param>
    /// <param name="t">The time within the loop, in milliseconds.</param>
    /// <returns>The opacity, in [0.3, 1.0].</returns>
    inline constexpr double StatusIconDraftDotOpacityAt(int j, int t) noexcept
    {
        const double p = static_cast<double>(StatusIconPhaseMs(t - j * kStatusIconDraftStaggerMs, kStatusIconDraftCycleMs)) / kStatusIconDraftCycleMs;
        return p < 0.5 ? 1.0 - 0.7 * (p / 0.5) : 0.3 + 0.7 * ((p - 0.5) / 0.5);
    }

    // ===== where the icon sits in Windows' picture square ===============================================================

    /// <summary>
    /// The square Windows reserves for a notification's picture on the left of its text, in DIPs of the picture's own space
    /// (Windows draws it at 60 px in the banner and at 48 px in the notification center at 100%; the picture is scaled to fit).
    /// </summary>
    inline constexpr double kStatusIconLogoSquareDip = 48.0;
    /// <summary>
    /// The icon cell's top-left inside that square: at its right edge, so the dot sits next to the title, and its dot's center
    /// at 9.4 / 48 of the square's height — level with the title's capital letters in Windows 11's banner (measured on the test
    /// desktop: the title's caps run from 11% to 24% of the picture's height). The user's pick: "as on the card".
    /// </summary>
    inline constexpr double kStatusIconLogoCellLeftDip = 30.5;
    inline constexpr double kStatusIconLogoCellTopDip = 0.4;
}
