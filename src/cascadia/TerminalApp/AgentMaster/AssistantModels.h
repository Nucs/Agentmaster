// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — THE MODEL OF AGENTMASTER'S OWN AI ASSISTANTS. The hidden Claude Code calls and conversations Agentmaster starts for
// itself run on one model, unless the setting of one of them names another: the session titles (AI_TITLES.md), the voice notes'
// correction and the rewrite of a transcript (VOICE.md §5.5, MESSAGING.md §21.66), the AI search and Telegram's Search topic
// (SESSIONS.md §9), and the judge of a session's background work (HOOKS.md "Background work at the error"). Its id and its name
// stand HERE alone, so moving to a new model is one edit: the calls, the settings' defaults and the words in Settings follow, and
// a setting an older build saved with the older id reads as the new one (CurrentAssistantModel).
//
// Two models are chosen elsewhere on purpose: the ones a SESSION is launched on (SessionModels.h kDefaultLaunchModels: Claude
// Code's own aliases, which follow a new release by themselves), and a notification's summary, whose default is the fastest model
// because the notification waits for it (NotificationSummary.h kNotifySummaryDefaultModel).
//
// Pure: std only, so every unit may include it, the test harness and the CLI too.

#pragma once

#include <string>
#include <string_view>

namespace Agentmaster
{
    // The id every assistant passes to `--model`. Pinned to its version rather than the "sonnet" alias: the prompts of these calls
    // were tuned and tried on a known model, and an alias would swap it on the day Claude Code updates itself.
    inline constexpr std::wstring_view kAssistantModel = L"claude-sonnet-5-6";
    // The same model as the user reads it in Settings. ⚠ Change it together with the id.
    inline constexpr std::wstring_view kAssistantModelName = L"Sonnet 5.6";

    // The ids earlier builds had as kAssistantModel. Every Save of the Settings page writes the model settings out in full, so an
    // install carries the default of the build that saved last as if the user had typed it. Append-only: an entry taken out
    // leaves the installs that still carry it on that model for good.
    inline constexpr std::wstring_view kSupersededAssistantModels[] = {
        L"claude-sonnet-5-5",
    };

    /// <summary>
    /// A model setting of an assistant as it is meant today: an id that was the shipped default of an earlier build reads as
    /// today's (kAssistantModel); anything else ("", "off", another model) is the user's word and stays. Applied where
    /// settings.json is loaded, so every reader sees the current id and the next Save writes it. The price: the older model itself
    /// can no longer be named in settings.json, because nothing tells a choice of it from the default an old build left there.
    /// </summary>
    /// <param name="stored">The setting's text as it stands in settings.json.</param>
    /// <returns>The model setting to use.</returns>
    /// <exception cref="std::bad_alloc">If the id cannot be allocated.</exception>
    inline std::wstring CurrentAssistantModel(std::wstring stored)
    {
        for (const std::wstring_view superseded : kSupersededAssistantModels)
        {
            if (stored == superseded)
            {
                return std::wstring{ kAssistantModel };
            }
        }
        return stored;
    }
}
