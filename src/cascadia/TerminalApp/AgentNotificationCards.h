// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — AGENTMASTER'S OWN NOTIFICATION CARDS (doc/agentmaster/NOTIFICATIONS.md §11.2; the user's picks of 2026-11-27):
// when a session's turn ends and the notification style is "card", a small window of Agentmaster's own pops up in the main
// screen's bottom-right corner, where Windows shows its notifications, holding the session's side panel card — the title band
// in the session's color, the LIVE animated status icon (the side panel's AgentStatusGlyph: the ring blinks, the glow breathes,
// the sparks rise, the draft dots pulse), the state in its color, and everything a glance needs: the AI summary, the prompt,
// Claude's reply or what the session waits on, how long the turn ran, the model, the folder, the queue.
//
// WHAT IT DOES: up to kNotificationCardsOnScreenMax cards at once, the newest at the bottom, stacked like Windows' banners; a
// fourth waits until one leaves. Each card stays kNotificationCardOnScreenMs (Windows' "long" 25 s) while the pointer is away
// and stands still while it rests on the card. A left click jumps to the session's tab (the hosting window's handler); a right
// click opens the TAB's own context menu on the card (the hosting window's handler — "exactly like on a tab"); ✕ closes it.
// A second notification of a session whose card shows replaces that card and makes it the newest.
//
// HOW: each card is a top-level popup window (WS_POPUP, a tool window: no taskbar button, no Alt+Tab; topmost; shown without
// activation, so the user's typing never moves) hosting a DesktopWindowXamlSource — a XAML island of its own on the UI thread
// every Agentmaster window shares, so the card is built from the same XAML pieces as the side panel and its icon animates on
// the same compositor. At most kNotificationCardsOnScreenMax windows are ever created; they are kept hidden between cards and
// reused (a XAML island is not cheap to make, and WinUI has known bugs closing them on Windows 10).
//
// UI THREAD ONLY: every member touches XAML or HWNDs of that thread. One host per UI thread (ForThisThread), deliberately
// leaked (a destructor at process exit would release XAML after its core is gone — the CLAUDE.md teardown gotcha).

#pragma once

#include "AgentStatusGlyph.h"
#include "AgentMaster/NotificationCard.h"

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace winrt::TerminalApp::implementation
{
    /// <summary>One bookmark tag on a card's band: its name (for the card's accessible text) and its resolved color.</summary>
    struct AgentNotificationCardTag
    {
        std::wstring name;
        winrt::Windows::UI::Color color{};
    };

    /// <summary>
    /// Everything one card shows, as plain values the hosting window computes at the moment the notification fires (the same
    /// facts its side panel card reads). An empty text leaves its line out.
    /// </summary>
    struct AgentNotificationCardData
    {
        std::wstring sessionId; // the session (the card's identity: a second card of it replaces the first)
        std::wstring title; // the session's title (Rule #11)
        bool hasBand{ false }; // the session has a color (false under "Remove colors": the band is the neutral gray)
        winrt::Windows::UI::Color bandColor{}; // the band's color (ResolveSessionColorHex)
        bool darkInk{ false }; // the band is light: the title is drawn dark (PreferDarkTextOn)
        std::vector<AgentNotificationCardTag> tags; // the session's tags in add order (ribbons on the band)
        bool hasNote{ false }; // the session has a note (the band's note mark)
        bool pinned{ false }; // the session is pinned to the side panel's top (the band's pushpin)
        std::wstring stateLabel; // "waiting for you", "needs approval", "error", "idle", "done"
        winrt::Windows::UI::Color stateColor{}; // the state's color (AgentStatusColorFor): the dot and the label
        bool ring{ false }; // the unread ring shows (and blinks)
        bool warm{ false }; // the cache-warm crown shows
        winrt::Windows::UI::Color warmColor{}; // its fire color (CacheWarmSparkColorFor over the card body)
        bool draft{ false }; // the unsent draft's dots show
        winrt::Windows::UI::Color draftColor{}; // their color (PendingDotsColorFor over the card body)
        bool draftPulses{ false }; // the dots pulse (a started tab)
        winrt::Windows::UI::Xaml::Media::Brush ringBrush{ nullptr }; // the hosting window's shared flash-ring brush
        bool codex{ false }; // a managed Codex session (the teal pill after the state)
        std::wstring span; // "after 3m12s" ("" when the turn's start was not seen)
        std::wstring modelEffort; // "Opus 5.5 · high" ("" when unknown)
        std::wstring folderLine; // "Agentmaster / agentmaster" (the folder's leaf and the branch)
        std::wstring summary; // the AI summary (NotificationSummarizer; "" when off, failed or late)
        std::wstring prompt; // the prompt whose turn ended, one line
        std::wstring replyLabel; // "CLAUDE", "WAITS ON" or "FAILED" — the label of `reply`
        std::wstring reply; // Claude's last reply, what the session waits on, or the error — one or two lines
        std::wstring queueLine; // "2 queued · next: …" ("" when nothing waits)
        std::wstring accessibleText; // what a screen reader announces when the card appears
    };

    /// <summary>
    /// What a card's gestures do — the hosting window's own handlers, held for the card's life. Each is called on the UI thread
    /// and must not throw (a throw is caught and logged, Rule #18).
    /// </summary>
    struct AgentNotificationCardHandlers
    {
        // A left click on the card (not on ✕): jump to the session's tab, its window brought to the front. The card closes first.
        std::function<void(const std::wstring& sessionId)> activate;
        // A right click: the tab's own context menu, shown on the card at `at` (relative to `anchor`, the card's root). Returns
        // the menu it opened (null when none): the card's clock stands still until that menu closes, so the card never leaves
        // from under an open menu.
        std::function<winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutBase(const std::wstring& sessionId,
                                                                                 const winrt::Windows::UI::Xaml::UIElement& anchor,
                                                                                 const winrt::Windows::Foundation::Point& at)>
            contextMenu;
    };

    /// <summary>The notification cards of one UI thread (see the header). Get it through ForThisThread.</summary>
    class AgentNotificationCards final
    {
    public:
        /// <summary>The host of the calling UI thread, created on first use and never destroyed (see the header).</summary>
        /// <returns>The host.</returns>
        /// <exception cref="std::bad_alloc">If the host cannot be allocated (first use only).</exception>
        static AgentNotificationCards& ForThisThread();

        AgentNotificationCards(const AgentNotificationCards&) = delete;
        AgentNotificationCards& operator=(const AgentNotificationCards&) = delete;

        /// <summary>
        /// Shows a session's card: replaces the card of the same session when one shows (it becomes the newest, its clock
        /// restarts), else takes a free window (up to kNotificationCardsOnScreenMax), else waits in line — a later card of the
        /// same session replaces the waiting one. A screen reader hears the card's accessibleText when it appears. Never throws:
        /// a card that cannot be built is logged and dropped (the Windows notification in the notification center still holds it).
        /// </summary>
        /// <param name="data">What the card shows (moved).</param>
        /// <param name="handlers">What its gestures do (moved).</param>
        void Show(AgentNotificationCardData data, AgentNotificationCardHandlers handlers) noexcept;

        /// <summary>
        /// Closes a session's card if it shows, and drops it from the line if it waits (the session was read, or it runs again).
        /// The next waiting card, if any, takes the free window. No-op for a session without a card. Never throws.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        void Close(const std::wstring& sessionId) noexcept;

        /// <summary>Whether a session's card is on screen or waiting.</summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>True when it shows or waits.</returns>
        bool Has(const std::wstring& sessionId) const noexcept;

        /// <summary>
        /// Places the shown cards again — the work area, the scale or the screen setup changed (a card window got
        /// WM_DPICHANGED / WM_DISPLAYCHANGE / a work-area change). Never throws.
        /// </summary>
        void Relayout() noexcept;

        /// <summary>The card window's procedure (registered once per process): forwards size, DPI and screen changes.</summary>
        /// <param name="hwnd">The window.</param>
        /// <param name="msg">The message.</param>
        /// <param name="wParam">Its wParam.</param>
        /// <param name="lParam">Its lParam.</param>
        /// <returns>The message's result.</returns>
        static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept;

        /// <summary>Never run (the host is leaked, see ForThisThread); defined in the .cpp, where Card is complete.</summary>
        ~AgentNotificationCards();

    private:
        /// <summary>
        /// One card window and what it shows now. Defined in the .cpp: it holds the XAML island
        /// (DesktopWindowXamlSource), whose projection only that file includes — so the many files that include
        /// TerminalPage.h (which includes this header for AgentNotificationCardData) never compile the hosting header.
        /// </summary>
        struct Card;

        AgentNotificationCards() = default;

        /// <summary>Creates one card window with its island, hidden. Throws what Win32 / XAML throw (the caller contains it).</summary>
        /// <returns>The new card (never null).</returns>
        std::unique_ptr<Card> _CreateCardWindow();

        /// <summary>
        /// Builds the card's content for `data` into `card` (a fresh root, its handlers wired to this host through the card's
        /// window handle, never by capturing the card or the root), and measures its height at the card's width.
        /// </summary>
        /// <param name="card">The card window to fill (its previous content's icon is shut down first).</param>
        /// <param name="data">What it shows.</param>
        void _BuildContent(Card& card, const AgentNotificationCardData& data);

        /// <summary>Puts `data` on screen in `card` (content, clock, order), then places every card. Throws what XAML throws.</summary>
        /// <param name="card">A free card window, or the one already showing the same session.</param>
        /// <param name="data">What it shows.</param>
        /// <param name="handlers">Its gestures.</param>
        void _Present(Card& card, const AgentNotificationCardData& data, AgentNotificationCardHandlers handlers);

        /// <summary>Hides a card, stops its icon and frees the window; then lets the next waiting card in. Never throws.</summary>
        /// <param name="card">The card.</param>
        void _Retire(Card& card) noexcept;

        /// <summary>The card a popup window belongs to, or null.</summary>
        /// <param name="hwnd">The popup window.</param>
        /// <returns>The card.</returns>
        Card* _CardOf(HWND hwnd) noexcept;

        /// <summary>The card showing a session, or null.</summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>The card.</returns>
        Card* _CardFor(const std::wstring& sessionId) noexcept;

        /// <summary>
        /// Pauses a card's clock while the pointer rests on it or its context menu is open, and lets it run again when neither
        /// holds. Never throws.
        /// </summary>
        /// <param name="card">The card.</param>
        void _SyncClock(Card& card) noexcept;

        /// <summary>Starts the clock timer if a card shows, stops it when none does. Never throws.</summary>
        void _UpdateTimer() noexcept;

        /// <summary>The clock timer's tick: retires every card whose time is up. Never throws.</summary>
        void _OnTick() noexcept;

        /// <summary>The steady clock in milliseconds (the cards' clocks only compare it with itself).</summary>
        /// <returns>The time.</returns>
        static int64_t _NowMs() noexcept;

        std::vector<std::unique_ptr<Card>> _cards; // every card window made so far (≤ kNotificationCardsOnScreenMax)
        std::deque<std::pair<AgentNotificationCardData, AgentNotificationCardHandlers>> _waiting; // in line, oldest first
        winrt::Windows::UI::Xaml::DispatcherTimer _timer{ nullptr }; // ticks while a card shows
        int64_t _seq{ 0 }; // the last shownSeq handed out
    };
}
