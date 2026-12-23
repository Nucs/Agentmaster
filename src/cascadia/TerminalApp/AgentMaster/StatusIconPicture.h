// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the side panel card's status icon drawn as a looping GIF for a Windows notification's picture (NOTIFICATIONS.md
// §11.3; the timeline and the geometry are StatusIconAnimation.h). Direct2D draws every frame into a WIC bitmap, and WIC's GIF
// encoder writes them with their delays, a loop-forever extension, a transparent background and the partly transparent edges
// blended over the notification's own background (a GIF has one bit of transparency: anti-aliased edges must be mixed with
// the color they will sit on, the "matte"). One picture per LOOK (the state color, which indicators show, their colors, the
// matte, the size) is kept in a folder and reused: the same look never draws twice.
//
// Plain C++ + Win32 / COM (no WinRT). Any thread: COM is initialized for the call when the thread has none. The harness draws
// pictures and decodes them back (tests_notify_card.cpp).

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Agentmaster
{
    /// <summary>
    /// What the icon shows — the card's state at the moment the notification fires, copied from the same facts the side panel
    /// card reads (its state color, its unread ring, its spark crown, its draft dots). Colors are 0xAARRGGBB.
    /// </summary>
    struct StatusIconLook
    {
        uint32_t stateArgb{ 0xFF808080 }; // the dot's fill (AgentStatusColorFor of the state)
        bool ring{ false }; // the unread flash ring shows (and blinks)
        uint32_t ringArgb{ 0xCCFF0000 }; // its color, the alpha its opacity (AppSettings::flashRingColor)
        bool warm{ false }; // the cache-warm spark crown shows (the glow breathes, the sparks rise)
        uint32_t warmArgb{ 0xFFFFC107 }; // its fire color, picked for the background (CacheWarmSparkColorFor)
        bool draft{ false }; // the unsent draft's three dots show
        uint32_t draftArgb{ 0xFFE0A92B }; // their color, picked for the background (PendingDotsColorFor)
        bool draftPulses{ true }; // the dots pulse (a started tab); false = still dots (a dormant tab's remembered draft)
        // The color the picture will sit on (the notification's background): partly transparent pixels are blended over it,
        // fully transparent ones stay transparent. Windows 11's dark banner is #1C1C1C, its light one #EEEEEE.
        uint32_t matteArgb{ 0xFF1C1C1C };
        bool animate{ true }; // false = one still frame (Windows' "Animation effects" is off)
    };

    /// <summary>
    /// The cache name of a look at a size: "si-" + 16 hex digits of a hash of every field + "-" + the size. Two looks that
    /// differ in any field get different names; the same look always gets the same one.
    /// </summary>
    /// <param name="look">The look.</param>
    /// <param name="sidePx">The picture's side in pixels.</param>
    /// <returns>The name, without the ".gif" extension.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring StatusIconPictureKey(const StatusIconLook& look, int sidePx);

    /// <summary>How a picture request ended.</summary>
    struct StatusIconPictureResult
    {
        bool ok{ false }; // the picture exists: `path` (EnsureStatusIconPicture) or the bytes (RenderStatusIconGif)
        bool reused{ false }; // EnsureStatusIconPicture found it in the folder already (nothing was drawn)
        std::wstring path; // the picture's full path (EnsureStatusIconPicture)
        size_t frames{ 0 }; // how many frames were drawn (0 when reused)
        std::wstring error; // why it failed ("CreateEncoder failed (0x…)"); "" when ok
    };

    /// <summary>
    /// Draws a look as a GIF in memory: kStatusIconLoopMs / kStatusIconFrameMs frames looping forever when look.animate, else
    /// one still frame (the ring lit, the glow at its still opacity, no sparks, the dots at full opacity). The picture is a
    /// square of sidePx pixels — Windows' picture square, kStatusIconLogoSquareDip DIPs — with the icon at its right edge.
    /// </summary>
    /// <param name="look">What the icon shows.</param>
    /// <param name="sidePx">The square's side in pixels (16..512; clamped).</param>
    /// <param name="bytes">Receives the GIF file's bytes (cleared first).</param>
    /// <returns>ok with `frames`, or the error.</returns>
    StatusIconPictureResult RenderStatusIconGif(const StatusIconLook& look, int sidePx, std::vector<uint8_t>& bytes) noexcept;

    /// <summary>
    /// The picture of a look in a folder: reused when the folder holds it already, else drawn (RenderStatusIconGif) and written
    /// through a temporary file renamed into place, so a notification never reads a half-written picture. The folder is
    /// created when missing.
    /// </summary>
    /// <param name="look">What the icon shows.</param>
    /// <param name="sidePx">The square's side in pixels.</param>
    /// <param name="folder">The cache folder (the package's LocalState\notify-icons when packaged, else the profile's).</param>
    /// <returns>ok with the path, or the error.</returns>
    StatusIconPictureResult EnsureStatusIconPicture(const StatusIconLook& look, int sidePx, const std::wstring& folder) noexcept;

    /// <summary>
    /// Deletes the cached pictures in a folder that were last written more than maxAgeMs ago (only files named "si-*.gif"), so
    /// the cache holds the looks of the recent days and nothing older. Best effort: a file in use or a missing folder is
    /// passed by.
    /// </summary>
    /// <param name="folder">The cache folder.</param>
    /// <param name="maxAgeMs">The age past which a picture goes.</param>
    void PruneStatusIconPictures(const std::wstring& folder, int64_t maxAgeMs) noexcept;
}
