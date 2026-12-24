// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — the CONVERSATION HOLD's shared pieces (OBSERVER.md §22; header-only and PURE: no Win32, no files).
//
// WHY (2026-11-23): two claude processes on one conversation write one transcript and do the same work twice. That morning a
// second Agentmaster resumed conversations the first one was running (CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 made the second
// claude CONTINUE their turns), and Claude Code itself does nothing against an interactive `--resume` of a conversation another
// interactive claude runs. So every RESUME a managed tab launches goes through a gate (ClaudeSpawn.h
// BuildConversationHoldGateScript, PowerShell inside the tab's launch script): while a live claude runs the conversation, the tab
// shows a notice and WAITS — Enter starts it anyway, and it starts by itself when that claude ends.
//
// While the gate waits it keeps a small HELD file, <profile>\conversation-hold\<conversation>.held, so the rest of Agentmaster can
// see the hold without asking the tab: the Telegram bot posts one notice per hold with a ▶ Start anyway button
// (Messaging.Hold.cpp), which answers by writing the GO file, <conversation>.go, naming the waiting gate's process — the gate
// then starts claude. The Teams connector does the same in the session's thread (TeamsService.cpp _convHoldStep: one notice
// per hold, and the owner's ▶️ on it writes the GO file; TEAMS_CHANNEL.md §15.12). This header owns both files' names and
// formats, so the PowerShell writer, the C++ readers and the tests agree byte for byte.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Agentmaster
{
    /// <summary>The profile subfolder of the gates' files (one HELD file per waiting gate, one GO file per Start anyway).</summary>
    inline constexpr std::wstring_view kConversationHoldFolder = L"conversation-hold";

    /// <summary>
    /// PURE: is <paramref name="id"/> a conversation id in claude's own form (a hyphenated GUID, 8-4-4-4-12 hex digits)? Only such an
    /// id gets a gate: the id is spliced into a PowerShell script and into file names, and nothing else may reach either.
    /// </summary>
    /// <param name="id">The candidate id.</param>
    /// <returns>True for 36 characters: hex digits (either case) with hyphens at 8, 13, 18 and 23.</returns>
    inline bool IsConversationHoldId(std::wstring_view id) noexcept
    {
        if (id.size() != 36)
        {
            return false;
        }
        for (size_t i = 0; i < id.size(); ++i)
        {
            const wchar_t c = id[i];
            if (i == 8 || i == 13 || i == 18 || i == 23)
            {
                if (c != L'-')
                {
                    return false;
                }
                continue;
            }
            const bool hex = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
            if (!hex)
            {
                return false;
            }
        }
        return true;
    }

    /// <summary>
    /// PURE: the HELD file of a conversation's gate — &lt;stateDir&gt;\conversation-hold\&lt;id&gt;.held. It exists only while a gate
    /// waits (the gate writes it after its notice and deletes it when it starts claude; a gate killed with its tab leaves it, which
    /// the reader tells by the gate's dead process).
    /// </summary>
    /// <param name="stateDir">The active profile folder (AgentmasterStateDir; no trailing separator needed).</param>
    /// <param name="conversationId">The conversation (IsConversationHoldId).</param>
    /// <returns>The path.</returns>
    /// <exception cref="std::bad_alloc">The path could not be built.</exception>
    inline std::wstring ConversationHoldHeldPathIn(std::wstring_view stateDir, std::wstring_view conversationId)
    {
        std::wstring path{ stateDir };
        if (!path.empty() && path.back() != L'\\' && path.back() != L'/')
        {
            path += L'\\';
        }
        path += kConversationHoldFolder;
        path += L'\\';
        path += conversationId;
        path += L".held";
        return path;
    }

    /// <summary>
    /// PURE: the GO file of a conversation's gate — &lt;stateDir&gt;\conversation-hold\&lt;id&gt;.go. Writing it with a waiting gate's
    /// process id (ConversationHoldGoFileText) starts that gate's claude at once ("Start anyway"); the gate deletes it when it acts.
    /// A GO file naming another process is ignored, so a stale one can never start a later gate unasked.
    /// </summary>
    /// <param name="stateDir">The active profile folder.</param>
    /// <param name="conversationId">The conversation.</param>
    /// <returns>The path.</returns>
    /// <exception cref="std::bad_alloc">The path could not be built.</exception>
    inline std::wstring ConversationHoldGoPathIn(std::wstring_view stateDir, std::wstring_view conversationId)
    {
        std::wstring path = ConversationHoldHeldPathIn(stateDir, conversationId);
        path.resize(path.size() - std::wstring_view{ L".held" }.size());
        path += L".go";
        return path;
    }

    /// <summary>What a waiting gate's HELD file says (ParseConversationHoldFile).</summary>
    struct ConversationHoldFile
    {
        /// <summary>The waiting gate's own process (the tab's PowerShell). A GO file must name it; 0 = unreadable file.</summary>
        uint32_t gatePid{};
        /// <summary>The live claude that runs the conversation, as the gate found it.</summary>
        uint32_t holderPid{};
        /// <summary>When that claude started, local "HH:mm:ss" ("" when the gate could not tell).</summary>
        std::wstring holderStart;
        /// <summary>The folder that claude runs in ("" when its row named none).</summary>
        std::wstring holderCwd;
        /// <summary>When the gate began to wait (Unix ms; 0 when absent).</summary>
        int64_t sinceUnixMs{};
    };

    namespace detail
    {
        /// <summary>PURE: a decimal number at the start of <paramref name="text"/> (digits only), or 0 for none or an overflow.</summary>
        inline uint64_t ConversationHoldNumber(std::wstring_view text) noexcept
        {
            uint64_t value = 0;
            size_t digits = 0;
            for (const wchar_t c : text)
            {
                if (c < L'0' || c > L'9')
                {
                    break;
                }
                if (value > (UINT64_MAX - 9) / 10)
                {
                    return 0; // an overflow is no number the gate wrote
                }
                value = value * 10 + static_cast<uint64_t>(c - L'0');
                ++digits;
            }
            return digits == 0 ? 0 : value;
        }
    }

    /// <summary>
    /// PURE: reads a HELD file as the gate writes it — UTF-8 text decoded by the caller, one "key=value" per line ("\n" or "\r\n"):
    /// gatePid, holderPid, holderStart, holderCwd, sinceUnixMs. Unknown keys are skipped (a later gate may write more); a value
    /// keeps everything after its first '=' (a folder may hold '=').
    /// </summary>
    /// <param name="text">The file's text.</param>
    /// <returns>The file's facts; nullopt when it names no gate process or no holder (a torn or foreign file is never acted on).</returns>
    /// <exception cref="std::bad_alloc">A value could not be copied.</exception>
    inline std::optional<ConversationHoldFile> ParseConversationHoldFile(std::wstring_view text)
    {
        ConversationHoldFile file;
        size_t pos = 0;
        while (pos <= text.size())
        {
            size_t end = text.find(L'\n', pos);
            if (end == std::wstring_view::npos)
            {
                end = text.size();
            }
            std::wstring_view line = text.substr(pos, end - pos);
            if (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            const size_t eq = line.find(L'=');
            if (eq != std::wstring_view::npos)
            {
                const std::wstring_view key = line.substr(0, eq);
                const std::wstring_view value = line.substr(eq + 1);
                if (key == L"gatePid")
                {
                    const uint64_t v = detail::ConversationHoldNumber(value);
                    file.gatePid = v <= UINT32_MAX ? static_cast<uint32_t>(v) : 0;
                }
                else if (key == L"holderPid")
                {
                    const uint64_t v = detail::ConversationHoldNumber(value);
                    file.holderPid = v <= UINT32_MAX ? static_cast<uint32_t>(v) : 0;
                }
                else if (key == L"holderStart")
                {
                    file.holderStart = std::wstring{ value };
                }
                else if (key == L"holderCwd")
                {
                    file.holderCwd = std::wstring{ value };
                }
                else if (key == L"sinceUnixMs")
                {
                    const uint64_t v = detail::ConversationHoldNumber(value);
                    file.sinceUnixMs = v <= static_cast<uint64_t>(INT64_MAX) ? static_cast<int64_t>(v) : 0;
                }
            }
            if (end == text.size())
            {
                break;
            }
            pos = end + 1;
        }
        if (file.gatePid == 0 || file.holderPid == 0)
        {
            return std::nullopt;
        }
        return file;
    }

    /// <summary>
    /// PURE: what "Start anyway" writes into a GO file — the waiting gate's process id in decimal, and nothing else. The gate starts
    /// claude only when the file holds exactly ITS id (trimmed), so a GO file written for one gate never starts another.
    /// </summary>
    /// <param name="gatePid">The waiting gate's process (ConversationHoldFile::gatePid).</param>
    /// <returns>The file's text.</returns>
    /// <exception cref="std::bad_alloc">The text could not be built.</exception>
    inline std::wstring ConversationHoldGoFileText(uint32_t gatePid)
    {
        return std::to_wstring(gatePid);
    }
}
