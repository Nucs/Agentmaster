// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the completion notification's PURE rules (doc/agentmaster/NOTIFICATIONS.md §11, the user's picks of
// 2026-11-27): which of the three STYLES a notification takes, how it is ROUTED around Windows' Do not disturb and a
// full-screen app, what its click PAYLOAD means, and how Agentmaster's own CARDS stack and time out on the main screen.
//
// THE THREE STYLES (AppSettings::notificationStyle):
//   - Card (the default): Agentmaster's own small window — the session's side panel card, live and animated — pops up in the
//     main screen's bottom-right corner, and the Windows notification is posted beside it SILENTLY (SuppressPopup: straight
//     into the notification center, no banner), so Windows still keeps the history. Clicking that silent notification brings
//     the card back on screen like a new notification.
//   - Windows: Windows' own notification, its banner included, with the side panel's animated status icon beside the title
//     (the first design of the same day).
//   - WindowsOriginal ("original", the user's pick of 2026-11-28): Windows' own notification as it was before the card — no
//     picture. Its line 3 is still the AI summary while that switch is on, and it still leaves the notification center once
//     the session is read.
//
// WHY A ROUTE: Windows' banner obeys Do not disturb, Focus and the user's priority list by itself; Agentmaster's card window
// must ask. Windows 11 answers through ToastNotificationManager::GetDefault().NotificationMode (Unrestricted / PriorityOnly /
// AlarmsOnly — verified on a Windows 11 25H2 test desktop: Do not disturb OFF read Unrestricted, ON read PriorityOnly; the
// member is missing on Windows 10, E_NOINTERFACE), and the shell answers "a full-screen app or a presentation runs" through
// SHQueryUserNotificationState. Whenever either says "not now", the card stays away and the Windows notification is posted
// WITH its banner instead: Windows then shows it or holds it exactly as it would any app's (a priority app breaks through Do
// not disturb), so Agentmaster never needs the priority list (which only an undocumented interface reveals).
//
// Plain C++ (no WinRT, no Win32): the engine harness tests every rule here (tests_notify_card.cpp).

#pragma once

#include <cstddef>
#include <cstdint>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>

namespace Agentmaster
{
    // ===== the style ====================================================================================================

    /// <summary>The three ways a completion notification looks (AppSettings::notificationStyle; see the header).</summary>
    enum class NotificationStyle
    {
        Card, // Agentmaster's own card window + the Windows notification posted silently beside it (the default)
        Windows, // Windows' own notification with its banner, the animated status icon beside the title
        // Windows' own notification as it was before the card (the user's "return back to the original notification using
        // windows builtin", 2026-11-28): its banner and its three lines, no picture. What the user kept from the card days
        // stays: line 3 is the AI summary while its switch is on (their note: on by default), and the notification leaves
        // the notification center once the session is read (their pick "Remove it once read").
        WindowsOriginal,
    };

    /// <summary>The settings token of NotificationStyle::Card ("card"), what settings.json holds.</summary>
    inline constexpr std::wstring_view kNotificationStyleCardToken = L"card";
    /// <summary>The settings token of NotificationStyle::Windows ("windows").</summary>
    inline constexpr std::wstring_view kNotificationStyleWindowsToken = L"windows";
    /// <summary>The settings token of NotificationStyle::WindowsOriginal ("original").</summary>
    inline constexpr std::wstring_view kNotificationStyleOriginalToken = L"original";

    /// <summary>
    /// Whether `word` is `token`, letter case ignored (ASCII tokens only: every style token is ASCII lower case).
    /// </summary>
    /// <param name="word">The trimmed settings word.</param>
    /// <param name="token">A style token, lower case.</param>
    /// <returns>True when they match.</returns>
    inline bool NotificationStyleWordIs(std::wstring_view word, std::wstring_view token) noexcept
    {
        if (word.size() != token.size())
        {
            return false;
        }
        for (size_t i = 0; i < word.size(); ++i)
        {
            if (std::towlower(word[i]) != token[i])
            {
                return false;
            }
        }
        return true;
    }

    /// <summary>
    /// Reads the style a settings token names. Case and surrounding blanks are ignored; ONLY "windows" picks the Windows style
    /// and ONLY "original" the original Windows notification. Everything else — "card", an empty or missing key, a token a
    /// newer build wrote — reads as the default Card, so a garbled file can never switch a user's notifications to another
    /// style by accident.
    /// </summary>
    /// <param name="token">AppSettings::notificationStyle.</param>
    /// <returns>The style.</returns>
    inline NotificationStyle ParseNotificationStyle(std::wstring_view token) noexcept
    {
        // Trim by hand (no allocation, so the function can be noexcept): blanks a hand edit may leave around the word.
        size_t a = 0;
        size_t b = token.size();
        while (a < b && std::iswspace(token[a]))
        {
            ++a;
        }
        while (b > a && std::iswspace(token[b - 1]))
        {
            --b;
        }
        const std::wstring_view word = token.substr(a, b - a);
        if (NotificationStyleWordIs(word, kNotificationStyleWindowsToken))
        {
            return NotificationStyle::Windows;
        }
        if (NotificationStyleWordIs(word, kNotificationStyleOriginalToken))
        {
            return NotificationStyle::WindowsOriginal;
        }
        return NotificationStyle::Card;
    }

    /// <summary>The settings token of a style — the inverse of ParseNotificationStyle for the three known styles.</summary>
    /// <param name="style">The style.</param>
    /// <returns>"card", "windows" or "original".</returns>
    inline std::wstring_view NotificationStyleToken(NotificationStyle style) noexcept
    {
        switch (style)
        {
        case NotificationStyle::Windows:
            return kNotificationStyleWindowsToken;
        case NotificationStyle::WindowsOriginal:
            return kNotificationStyleOriginalToken;
        default:
            return kNotificationStyleCardToken;
        }
    }

    /// <summary>
    /// Whether a style's notifications carry the animated status icon picture (drawn, then named as the Windows notification's
    /// appLogoOverride): every style but the original, which looks as Windows' notification did before the card. The card
    /// style needs it too, for its silent post in the notification center and for Windows' own notification it falls back to
    /// under Do not disturb or a full-screen app. A false answer also spares the drawing (TerminalPage skips the picture).
    /// </summary>
    /// <param name="style">The style.</param>
    /// <returns>True when the picture is drawn and attached.</returns>
    inline bool NotificationStyleShowsPicture(NotificationStyle style) noexcept
    {
        return style != NotificationStyle::WindowsOriginal;
    }

    // ===== the route ====================================================================================================

    /// <summary>
    /// Windows' notification mode, as ToastNotificationManagerForUser::NotificationMode reports it (Do not disturb and Focus
    /// turn it from Unrestricted). Unknown = the member could not be read (Windows 10 has none: E_NOINTERFACE), which the
    /// route treats as Unrestricted — the behavior before this rule existed.
    /// </summary>
    enum class SystemNotifyMode
    {
        Unrestricted,
        PriorityOnly,
        AlarmsOnly,
        Unknown,
    };

    /// <summary>
    /// Maps ToastNotificationMode's numeric value (Unrestricted = 0, PriorityOnly = 1, AlarmsOnly = 2) to SystemNotifyMode; any
    /// other value (a mode a later Windows adds) reads as PriorityOnly — the cautious answer: a restricted mode the rule does not
    /// know is still a restriction, and Windows' own banner then decides.
    /// </summary>
    /// <param name="value">The enum's integer value.</param>
    /// <returns>The mode.</returns>
    inline SystemNotifyMode SystemNotifyModeFromValue(int value) noexcept
    {
        switch (value)
        {
        case 0:
            return SystemNotifyMode::Unrestricted;
        case 1:
            return SystemNotifyMode::PriorityOnly;
        case 2:
            return SystemNotifyMode::AlarmsOnly;
        default:
            return SystemNotifyMode::PriorityOnly;
        }
    }

    /// <summary>What the shell says about notifying right now (SHQueryUserNotificationState, folded).</summary>
    enum class ShellNotifyState
    {
        Accepts, // QUNS_ACCEPTS_NOTIFICATIONS, or QUNS_APP (a Windows Store app is running: windowed on every current Windows)
        Busy, // a full-screen app, a Direct3D full-screen app, a presentation, quiet time, or no user present
        Unknown, // the query failed (the route then treats it as Accepts)
    };

    /// <summary>
    /// Folds a QUERY_USER_NOTIFICATION_STATE value (shellapi.h: 1 not present, 2 busy, 3 running D3D full screen, 4 presentation
    /// mode, 5 accepts notifications, 6 quiet time, 7 app) into ShellNotifyState. Values outside 1..7 read Unknown.
    /// </summary>
    /// <param name="quns">The value SHQueryUserNotificationState wrote.</param>
    /// <returns>The folded state.</returns>
    inline ShellNotifyState ShellNotifyStateFromQuns(int quns) noexcept
    {
        switch (quns)
        {
        case 5: // QUNS_ACCEPTS_NOTIFICATIONS
        case 7: // QUNS_APP ("a Windows Store app is running"): full screen only on Windows 8; today such apps run in windows
            return ShellNotifyState::Accepts;
        case 1: // QUNS_NOT_PRESENT: the screen saver runs, the machine is locked, or fast user switching is in progress
        case 2: // QUNS_BUSY: a full-screen application runs
        case 3: // QUNS_RUNNING_D3D_FULL_SCREEN
        case 4: // QUNS_PRESENTATION_MODE
        case 6: // QUNS_QUIET_TIME: the first hour after a new user's first sign-in
            return ShellNotifyState::Busy;
        default:
            return ShellNotifyState::Unknown;
        }
    }

    /// <summary>How one completion notification is delivered (DecideNotificationRoute).</summary>
    enum class NotificationRoute
    {
        CardAndSilentToast, // Agentmaster's card pops up; the Windows notification goes silently into the notification center
        WindowsToast, // the Windows notification is posted WITH its banner: Windows decides whether and when it shows
    };

    /// <summary>
    /// Decides how a notification is delivered. Both Windows styles (with the icon, and the original) always post Windows' own
    /// notification. The Card style pops
    /// the card up only while Windows notifies freely (Unrestricted, or a mode that cannot be read) AND the shell accepts
    /// notifications (or cannot say); anything else — Do not disturb, Focus, alarms only, a full-screen app, a presentation,
    /// quiet time — falls back to Windows' own notification with its banner, which Windows holds, shows to a priority app, or
    /// queues for after the full-screen app exactly as it does for every app. So a card can never break through Do not disturb.
    /// </summary>
    /// <param name="style">The user's style.</param>
    /// <param name="mode">Windows' notification mode (SystemNotifyModeFromValue; Unknown on Windows 10).</param>
    /// <param name="shell">The shell's state (ShellNotifyStateFromQuns).</param>
    /// <returns>The route.</returns>
    inline NotificationRoute DecideNotificationRoute(NotificationStyle style, SystemNotifyMode mode, ShellNotifyState shell) noexcept
    {
        if (style == NotificationStyle::Windows || style == NotificationStyle::WindowsOriginal)
        {
            return NotificationRoute::WindowsToast;
        }
        const bool windowsNotifiesFreely = mode == SystemNotifyMode::Unrestricted || mode == SystemNotifyMode::Unknown;
        const bool shellAccepts = shell != ShellNotifyState::Busy;
        return (windowsNotifiesFreely && shellAccepts) ? NotificationRoute::CardAndSilentToast : NotificationRoute::WindowsToast;
    }

    // ===== the click payload ============================================================================================

    /// <summary>
    /// The prefix of a silent notification's launch payload: "card:&lt;session id&gt;" asks for the session's CARD to come back on
    /// screen (the user's "clicking on a notification brings it back to the screen like new notification"); a bare session id
    /// — every notification posted with a banner, and every one an older build posted — keeps its meaning: jump to the tab.
    /// </summary>
    inline constexpr std::wstring_view kToastLaunchCardPrefix = L"card:";

    /// <summary>The launch payload of a silent (card-style) notification: "card:" + the session id.</summary>
    /// <param name="sessionId">The session.</param>
    /// <returns>The payload.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring ToastLaunchToShowCard(std::wstring_view sessionId)
    {
        std::wstring out{ kToastLaunchCardPrefix };
        out.append(sessionId);
        return out;
    }

    /// <summary>What a notification's launch payload asks for (ParseToastLaunch).</summary>
    struct ToastLaunch
    {
        bool showCard{ false }; // true: bring the session's card back on screen; false: jump to the session's tab
        std::wstring sessionId; // the session ("" when the payload named none — the activation then does nothing)
    };

    /// <summary>
    /// Reads a notification's launch payload (the activator's invokedArgs). "card:&lt;id&gt;" = show the card again; anything
    /// else is a bare session id (trimmed of blanks), exactly as every notification before this rule carried.
    /// </summary>
    /// <param name="invokedArgs">The payload the shell handed back.</param>
    /// <returns>The parsed request.</returns>
    /// <exception cref="std::bad_alloc">If the id cannot be copied.</exception>
    inline ToastLaunch ParseToastLaunch(std::wstring_view invokedArgs)
    {
        ToastLaunch out;
        size_t a = 0;
        size_t b = invokedArgs.size();
        while (a < b && std::iswspace(invokedArgs[a]))
        {
            ++a;
        }
        while (b > a && std::iswspace(invokedArgs[b - 1]))
        {
            --b;
        }
        std::wstring_view rest = invokedArgs.substr(a, b - a);
        if (rest.size() >= kToastLaunchCardPrefix.size() && rest.substr(0, kToastLaunchCardPrefix.size()) == kToastLaunchCardPrefix)
        {
            out.showCard = true;
            rest.remove_prefix(kToastLaunchCardPrefix.size());
        }
        out.sessionId.assign(rest);
        return out;
    }

    // ===== the cards on screen ==========================================================================================

    /// <summary>How many cards may be on screen at once (the user's pick: "up to three, like Windows"); more wait their turn.</summary>
    inline constexpr size_t kNotificationCardsOnScreenMax = 3;

    /// <summary>
    /// How long a card stays on screen while nobody hovers it: Windows' "long" notification duration (~25 s), the one the
    /// Windows notification has carried since NOTIFICATIONS.md §4 (the user's "same delays/time" as Windows').
    /// </summary>
    inline constexpr int64_t kNotificationCardOnScreenMs = 25000;

    /// <summary>
    /// The card's width in DIPs: Windows 11's notification banner width (measured 362-364 px at 100% on 25H2) plus 20 %, by
    /// the owner's "add 20% width" of 2026-11-28 once the card ran (364 x 1.2 = 436.8, rounded). Everything inside the card
    /// sizes from it (its columns are star / auto, the YOU / CLAUDE label column a fixed 62), so a wider card is only fewer
    /// wrapped lines; the stack keeps its right edge, so the extra width grows to the LEFT.
    /// </summary>
    inline constexpr double kNotificationCardWidthDip = 437.0;

    /// <summary>The gap between the cards and the work area's right and bottom edges, in DIPs (Windows 11's banners sit ~12 DIP in).</summary>
    inline constexpr double kNotificationCardEdgeGapDip = 12.0;

    /// <summary>The gap between two stacked cards, in DIPs.</summary>
    inline constexpr double kNotificationCardStackGapDip = 8.0;

    /// <summary>A rectangle in physical pixels (screen coordinates): left / top inclusive, right / bottom exclusive.</summary>
    struct NotifyPixelRect
    {
        int left{ 0 };
        int top{ 0 };
        int right{ 0 };
        int bottom{ 0 };
    };

    /// <summary>
    /// Places the cards on screen like Windows stacks its banners: right-aligned in the work area (the screen minus the
    /// taskbar), the NEWEST at the bottom, each older one above it. A card that would start above the work area's top is still
    /// placed (its rectangle reaches above the top): the caller shows at most kNotificationCardsOnScreenMax cards, which fit
    /// any real screen, and a clamp here would overlap two cards instead.
    /// </summary>
    /// <param name="workArea">The main screen's work area (GetMonitorInfo's rcWork of the primary monitor).</param>
    /// <param name="widthPx">The cards' width in pixels (kNotificationCardWidthDip at the screen's scale).</param>
    /// <param name="heightsOldestFirst">Each card's height in pixels, the OLDEST first and the newest last.</param>
    /// <param name="edgeGapPx">The gap to the work area's right and bottom edges, in pixels.</param>
    /// <param name="stackGapPx">The gap between two cards, in pixels.</param>
    /// <returns>One rectangle per card, in the same order as the heights.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::vector<NotifyPixelRect> LayoutNotificationCards(const NotifyPixelRect& workArea,
                                                                int widthPx,
                                                                const std::vector<int>& heightsOldestFirst,
                                                                int edgeGapPx,
                                                                int stackGapPx)
    {
        std::vector<NotifyPixelRect> out(heightsOldestFirst.size());
        const int right = workArea.right - edgeGapPx;
        const int left = right - widthPx;
        int bottom = workArea.bottom - edgeGapPx;
        // Walk from the newest (the last height) upward: the newest sits on the bottom edge, every older one above it.
        for (size_t i = heightsOldestFirst.size(); i-- > 0;)
        {
            const int height = heightsOldestFirst[i] > 0 ? heightsOldestFirst[i] : 0;
            out[i] = NotifyPixelRect{ left, bottom - height, right, bottom };
            bottom -= height + stackGapPx;
        }
        return out;
    }

    /// <summary>
    /// A card's on-screen clock: it runs while nobody hovers the card and stands still while the pointer rests on it (Windows
    /// pauses its banners the same way), so a card the user is reading never leaves under the pointer.
    /// </summary>
    struct NotificationCardClock
    {
        int64_t shownAtMs{ 0 }; // when the card came on screen (a re-show restarts the clock)
        int64_t pausedSinceMs{ 0 }; // when the current hover began; 0 = not hovered now
        int64_t pausedTotalMs{ 0 }; // the hovered time of every earlier hover since shownAtMs
    };

    /// <summary>Starts (or restarts) a card's clock: a card brought back on screen gets its whole time again.</summary>
    /// <param name="clock">The card's clock.</param>
    /// <param name="nowMs">The time now (milliseconds on any steady clock).</param>
    inline void StartNotificationCardClock(NotificationCardClock& clock, int64_t nowMs) noexcept
    {
        clock = NotificationCardClock{ nowMs, 0, 0 };
    }

    /// <summary>Stops a card's clock while the pointer rests on it. A second call during the same hover changes nothing.</summary>
    /// <param name="clock">The card's clock.</param>
    /// <param name="nowMs">The time now.</param>
    inline void PauseNotificationCardClock(NotificationCardClock& clock, int64_t nowMs) noexcept
    {
        if (clock.pausedSinceMs == 0)
        {
            clock.pausedSinceMs = nowMs > 0 ? nowMs : 1; // 0 means "not paused": a clock that starts at 0 still pauses
        }
    }

    /// <summary>Lets a card's clock run again when the pointer leaves it. A call while not paused changes nothing.</summary>
    /// <param name="clock">The card's clock.</param>
    /// <param name="nowMs">The time now.</param>
    inline void ResumeNotificationCardClock(NotificationCardClock& clock, int64_t nowMs) noexcept
    {
        if (clock.pausedSinceMs != 0)
        {
            if (nowMs > clock.pausedSinceMs)
            {
                clock.pausedTotalMs += nowMs - clock.pausedSinceMs;
            }
            clock.pausedSinceMs = 0;
        }
    }

    /// <summary>
    /// How long a card still stays on screen. A hovered card always answers its whole remaining time as of the hover's start
    /// (the clock stands still), and the answer is never negative.
    /// </summary>
    /// <param name="clock">The card's clock.</param>
    /// <param name="nowMs">The time now.</param>
    /// <param name="onScreenMs">The card's whole on-screen time (kNotificationCardOnScreenMs).</param>
    /// <returns>The milliseconds left; 0 = the card is due to leave.</returns>
    inline int64_t NotificationCardRemainingMs(const NotificationCardClock& clock, int64_t nowMs, int64_t onScreenMs) noexcept
    {
        const int64_t end = (clock.pausedSinceMs != 0) ? clock.pausedSinceMs : nowMs;
        int64_t ran = end - clock.shownAtMs - clock.pausedTotalMs;
        if (ran < 0)
        {
            ran = 0;
        }
        return ran >= onScreenMs ? 0 : onScreenMs - ran;
    }

    // ===== the card's words =============================================================================================

    /// <summary>
    /// Joins the non-empty parts of a dim card line with " · " (the board's and the overlay's separator), so a missing part
    /// leaves no stray dot: {"Opus 5.5", "high"} -> "Opus 5.5 · high", {"", "high"} -> "high".
    /// </summary>
    /// <param name="parts">The parts, in order.</param>
    /// <returns>The joined line ("" when every part is empty).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring JoinNotificationParts(const std::vector<std::wstring>& parts)
    {
        std::wstring out;
        for (const auto& part : parts)
        {
            if (part.empty())
            {
                continue;
            }
            if (!out.empty())
            {
                out += L" \x00B7 ";
            }
            out += part;
        }
        return out;
    }

    /// <summary>
    /// Shortens one line of free text (a prompt, a reply, a queued prompt) for the card: its first non-blank line, runs of
    /// blanks folded to one space, cut at a character boundary to at most maxChars with "…" when anything was left out —
    /// including the further lines. A surrogate pair is never split.
    /// </summary>
    /// <param name="text">The text.</param>
    /// <param name="maxChars">The most UTF-16 units kept before the ellipsis (at least 1).</param>
    /// <returns>The line ("" for blank text).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring NotificationOneLine(std::wstring_view text, size_t maxChars)
    {
        std::wstring out;
        bool more = false;
        bool pendingSpace = false;
        size_t i = 0;
        // Skip leading blank lines and blanks.
        while (i < text.size() && std::iswspace(text[i]))
        {
            ++i;
        }
        for (; i < text.size(); ++i)
        {
            const wchar_t c = text[i];
            if (c == L'\n' || c == L'\r')
            {
                // The rest is a further line: say so with the ellipsis when anything but blanks follows.
                for (size_t j = i; j < text.size(); ++j)
                {
                    if (!std::iswspace(text[j]))
                    {
                        more = true;
                        break;
                    }
                }
                break;
            }
            if (std::iswspace(c))
            {
                pendingSpace = !out.empty();
                continue;
            }
            if (pendingSpace)
            {
                out += L' ';
                pendingSpace = false;
            }
            out += c;
        }
        const size_t limit = maxChars == 0 ? 1 : maxChars;
        if (out.size() > limit)
        {
            size_t cut = limit;
            // Never end on a high surrogate: its pair would be torn.
            if (cut > 0 && out[cut - 1] >= 0xD800 && out[cut - 1] <= 0xDBFF)
            {
                --cut;
            }
            out.resize(cut);
            while (!out.empty() && out.back() == L' ')
            {
                out.pop_back();
            }
            more = true;
        }
        if (more && !out.empty())
        {
            out += L"\x2026";
        }
        return out;
    }

    /// <summary>
    /// The card's queue line: "2 queued · next: run the e2e smoke suite" (the next prompt shortened by NotificationOneLine);
    /// "" when nothing waits, so the card leaves the line out.
    /// </summary>
    /// <param name="pending">How many prompts wait in the session's queue.</param>
    /// <param name="nextPrompt">The first waiting prompt's text ("" = none known).</param>
    /// <param name="maxChars">The most characters of the next prompt kept.</param>
    /// <returns>The line.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring NotificationQueueLine(size_t pending, std::wstring_view nextPrompt, size_t maxChars)
    {
        if (pending == 0)
        {
            return {};
        }
        std::wstring out = std::to_wstring(pending) + L" queued";
        const std::wstring next = NotificationOneLine(nextPrompt, maxChars);
        if (!next.empty())
        {
            out += L" \x00B7 next: " + next;
        }
        return out;
    }
}
