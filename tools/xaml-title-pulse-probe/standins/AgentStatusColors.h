// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Stands in for TerminalApp's AgentStatusColors.h, of which AgentAmbientAnimation.cpp uses one function.
#pragma once

namespace winrt::TerminalApp::implementation
{
    // What AgentAnimationsEnabled answers: the probe switches it, never the user's own Windows setting.
    inline bool g_probeAnimationsEnabled = true;

    // The app's reading of Windows' "Animation effects" setting.
    //   returns - g_probeAnimationsEnabled. Never throws.
    inline bool AgentAnimationsEnabled() noexcept
    {
        return g_probeAnimationsEnabled;
    }
}
