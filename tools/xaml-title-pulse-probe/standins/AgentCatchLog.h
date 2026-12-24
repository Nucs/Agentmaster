// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Stands in for TerminalApp's AgentCatchLog.h: what the app writes into hooks.log is counted and printed here instead.
#pragma once

namespace Agentmaster
{
    // The exceptions AgentAmbientAnimation.cpp swallowed in this run: the probe expects none.
    inline int g_probeCaught = 0;

    // The app's AgentLogCaughtException, called from inside a catch block: prints the exception and counts it.
    //   context - the catching site's name. Never throws.
    inline void AgentLogCaughtException(const wchar_t* context) noexcept
    {
        ++g_probeCaught;
        try
        {
            throw;
        }
        catch (const winrt::hresult_error& e)
        {
            printf("  [exc] %ls 0x%08X %ls\n", context, static_cast<unsigned>(e.code()), e.message().c_str());
        }
        catch (...)
        {
            printf("  [exc] %ls\n", context);
        }
    }

    // The app's log writer: the probe keeps no log.
    //   (file, line) - ignored. Never throws.
    inline void AppendStateLog(const std::wstring& /*file*/, const std::wstring& /*line*/) noexcept
    {
    }
}
