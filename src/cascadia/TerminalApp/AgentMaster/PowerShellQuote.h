// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - which characters PowerShell reads as quotes. Pure and std-free, so the engine (ClaudeSpawn.cpp) and the headers
// the app's exe compiles (PortableInstall.h) share the one rule.
//
// PowerShell treats typographic quotes exactly like the plain ones: a “ ends a "…" string, a ’ ends a '…' string (its tokenizer's
// SpecialChars, the same set in Windows PowerShell 5.1 and in PowerShell 7). Code that escapes only the plain characters is
// therefore broken by ordinary text: a /handover briefing holding one “ did not parse, so claude never started, and text after it
// could run as a command (checked in both PowerShells).

#pragma once

namespace Agentmaster
{
    /// <summary>
    /// Whether PowerShell reads this character as a DOUBLE quote: <c>"</c>, U+201C, U+201D or U+201E. Inside a "…" string each of
    /// them ends the string unless a backtick stands before it (PsDoubleQuote).
    /// </summary>
    /// <param name="c">The UTF-16 unit (none of the four needs a surrogate pair).</param>
    /// <returns>True for one of the four.</returns>
    constexpr bool IsPowerShellDoubleQuote(wchar_t c) noexcept
    {
        return c == L'"' || c == L'\x201C' || c == L'\x201D' || c == L'\x201E';
    }

    /// <summary>
    /// Whether PowerShell reads this character as a SINGLE quote: <c>'</c> or U+2018 to U+201B. Inside a '…' string each of them
    /// ends the string unless it is doubled; of a doubled pair the SECOND one is kept, so a character is escaped by writing itself
    /// twice (PsSingleQuote). ⚠ A folder or user name can hold one: a name typed on a phone usually has ’, not '.
    /// </summary>
    /// <param name="c">The UTF-16 unit.</param>
    /// <returns>True for one of the five.</returns>
    constexpr bool IsPowerShellSingleQuote(wchar_t c) noexcept
    {
        return c == L'\'' || (c >= L'\x2018' && c <= L'\x201B');
    }
}
