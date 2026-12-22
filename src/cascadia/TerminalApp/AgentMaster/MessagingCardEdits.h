// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — which EDITS are worth a call to Telegram (MESSAGING.md §21.67). The user's request (2026-12-22): "Every start
// re-edits every Telegram card for nothing, which delays alerts [...] tackle telegram effectiveness of edits and dedup so we
// dont ask for redundant edits".
//
// Every call shares ONE budget per chat: about one a second, and Telegram answers a chat that keeps asking faster than it likes
// with a hold of minutes to hours (21 minutes and 6 hours were both earned by card edits). So an edit that tells the user nothing
// is not free: a reply, a question or an approval waits behind it. Measured on the owner's chat (930 topics) before this:
//   - every START made ~970 card edits; Telegram refused ~860 of them ("message is not modified"). They kept the send loop busy
//     for 17 minutes, and an approval request that came two minutes in rang 6.5 minutes late;
//   - in ten days of normal running, 20,041 card edits - and replaying the bot's rule over those days' transcripts, about 95 % of
//     them were made because the context size in the card ("427K") had moved while the session worked.
//
// What decides now (the service's half is MessagingService::_refreshCard and the send loop):
//   1. "Shown" is what TELEGRAM ANSWERED, never what was queued (TopicRecord::cardTextHash). A card that is back at what the topic
//      shows takes its queued edit back out of the outbox: no call.
//   2. What a restart loses is remembered with the card (CardPlaceFactsFor), so the first render after a start says what the card
//      in the chat says.
//   3. A change is worth a call when a FACT of the card changed (CardExtras::factsOnly). The context size and a draft being typed
//      have rules of their own (CardContextWorthAnEdit, kCardDraftSettleMs); anything else that only draws the same facts
//      differently - a new day, the global pause, a new build's layout, a restart - goes one card at a time.
//   4. An edit of a card that is about to be sent again at the bottom of its topic waits for that instead.
//   5. The last gate, for every kind of edit: one that would show exactly what its message shows is not sent (ShownEdits).
//
// Pure (no lock, no clock, no network): the m5 suite pins every rule (tests_messaging_cardedits.cpp).

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Json.h"
#include "MessagingModels.h"

namespace Agentmaster::Msg
{
    /// <summary>
    /// How far a WORKING session's context size may move before its card is edited for it alone, in thousands of tokens. The
    /// number ticks with every answer, so it can never be both exact and cheap: at any change an edit every 20 s per working session
    /// (18,950 of ten days' card edits), at 25K 2,803, at 50K 1,417. Until the step the number rides along with whatever else
    /// changes the card, and a session at rest shows the exact one (kCardContextSettleMs) - so a card is at most this far behind,
    /// and only while its session works.
    /// </summary>
    inline constexpr int64_t kCardContextStepK = 25;

    /// <summary>
    /// How long the context size of a session at rest must have stood still before the card is edited to the exact number. "At rest"
    /// alone is not enough: a session whose state reads Waiting while its claude still answers (a turn's end told too early) was
    /// edited at every answer again, 20 s apart. A number that keeps moving is not at rest, whatever the state says.
    /// </summary>
    inline constexpr int64_t kCardContextSettleMs = 30 * 1000;

    /// <summary>
    /// How long the unsent draft at the PC must have stood still before the card is edited for it. Shorter, and the card quotes
    /// half a sentence, then the next half; the draft that matters on the phone is the one the user walked away from.
    /// </summary>
    inline constexpr int64_t kCardDraftSettleMs = 30 * 1000;

    /// <summary>
    /// How long after the bot's start the one-at-a-time edits begin. The sessions' states and texts settle in the first minutes
    /// (the windows re-home their tabs, the scanner reads every transcript, an Error is asserted again), and a card edited before
    /// that is edited twice.
    /// </summary>
    inline constexpr int64_t kCardSlowEditsOpenMs = 3 * 60 * 1000;

    /// <summary>
    /// The longest an edit waits for the card's re-post when newer messages sit below it. The re-post is due once they have been
    /// quiet for a few seconds and replaces the card, so the edit before it is a call spent on a message about to be deleted. A
    /// topic whose messages keep coming past this bound gets its edit after all: its card stays above them, and must not go stale.
    /// </summary>
    inline constexpr int64_t kCardEditRepostWaitMs = 15 * 1000;

    /// <summary>
    /// How long an edit that is no longer in the outbox may go unanswered before it counts as lost (an exception in the send loop
    /// between the queue and the answer). Longer than any call's own timeout, so a slow answer is never mistaken for a lost one;
    /// without the bound such a card would wait for its answer until the next start.
    /// </summary>
    inline constexpr int64_t kCardEditAnswerStallMs = 3 * 60 * 1000;

    /// <summary>
    /// What one post or edit puts on a card: what is compared, and what is recorded once Telegram took it. A zero `textHash` means
    /// "nothing" (CardTextHash never returns 0).
    /// </summary>
    struct CardFace
    {
        /// <summary>CardTextHash of the card's classic render and its buttons: the identity TopicRecord::cardTextHash keeps.</summary>
        uint32_t textHash{ 0 };
        /// <summary>CardTextHash of the card's facts render (CardExtras::factsOnly) and its buttons.</summary>
        uint32_t factsHash{ 0 };
        /// <summary>CardDraftHash of the draft the card quotes.</summary>
        uint32_t draftHash{ 0 };
        /// <summary>The place line's model, effort and context size.</summary>
        CardPlaceFacts place;
    };

    /// <summary>The unsent draft's identity for the card's draft rule: 0 = nothing unsent.</summary>
    /// <param name="s">The session.</param>
    /// <returns>The hash of the words the card quotes (CardDraftWords), so typing past them is no change.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be copied.</exception>
    inline uint32_t CardDraftHash(const SessionInfo& s)
    {
        const std::wstring words = CardDraftWords(s);
        return words.empty() ? 0u : CardTextHash(words);
    }

    /// <summary>Whether the context size alone is worth an edit of the card (kCardContextStepK).</summary>
    /// <param name="shownK">What the card shows, in thousands (0 = no number: the first one waits for the card's next change).</param>
    /// <param name="nowK">The size now (0 = unknown: never an edit that only takes a number away).</param>
    /// <param name="settled">The session is at rest and its number has stood still for kCardContextSettleMs. Any difference is worth
    /// it then: it does not come back every few seconds, and the user reads the card then.</param>
    /// <returns>True when the card should be edited for it.</returns>
    inline bool CardContextWorthAnEdit(int64_t shownK, int64_t nowK, bool settled) noexcept
    {
        if (shownK <= 0 || nowK <= 0 || shownK == nowK)
        {
            return false;
        }
        const int64_t moved = nowK > shownK ? nowK - shownK : shownK - nowK; // a compaction takes it down
        return settled || moved >= kCardContextStepK;
    }

    /// <summary>
    /// What an edit in the SLOW LANE is for (MessagingService::_takeCardFormatSlot: one card at a time across the whole chat, only
    /// while the last minute's calls leave room). These are the changes that come to every card at once and that nobody waits for.
    /// </summary>
    enum class SlowCardEdit
    {
        /// <summary>The card's form: rich with a title chip or HTML, its title linked to its topic (§21.15, §21.17).</summary>
        Form,
        /// <summary>Only the card's 🖼️ button appears or goes (§21.49).</summary>
        PictureButton,
        /// <summary>The same facts are drawn differently (§21.67: a restart, a new day, the global pause, a new build's layout).</summary>
        Drawing,
    };

    /// <summary>What to do about a card whose wanted text is not what the topic shows.</summary>
    enum class CardEditVerdict
    {
        /// <summary>Edit it in this refresh.</summary>
        Now,
        /// <summary>The change is worth a call, but not yet (the edit gap, or a re-post that will bring it): a later refresh decides again.</summary>
        Later,
        /// <summary>No fact changed since the card was last sent: only how it is drawn. One card at a time, behind everything else.</summary>
        Slow,
        /// <summary>Not worth a call of its own (a ticking context size, a draft being typed): the card's next change brings it along.</summary>
        Ride,
    };

    /// <summary>What decides an edit (DecideCardEdit): the card as it is wanted, against the card as it will be once everything
    /// queued for it has gone.</summary>
    struct CardEditInput
    {
        /// <summary>The caller asked for it now: the session's state changed, the topic was renamed, the card belongs to another
        /// conversation. It skips the edit gap and the slow lane, not the wait for a re-post, and makes nothing worth a call that is
        /// not.</summary>
        bool urgent{ false };
        /// <summary>A tapped button waits for this very change, so nothing delays it.</summary>
        bool tapWaits{ false };
        /// <summary>The card's facts differ from the ones it was last sent with (or first seen with in this run).</summary>
        bool factsChanged{ false };
        /// <summary>The draft's words differ from the ones the card quotes.</summary>
        bool draftChanged{ false };
        /// <summary>How long the draft has stood still.</summary>
        int64_t draftHeldMs{ 0 };
        /// <summary>The session is in no turn (neither Running nor waiting for an approval inside one), and its context size has
        /// stood still for kCardContextSettleMs.</summary>
        bool contextSettled{ false };
        /// <summary>The context size to show, in thousands (0 = unknown).</summary>
        int64_t contextK{ 0 };
        /// <summary>The context size the card shows (0 = none).</summary>
        int64_t shownContextK{ 0 };
        /// <summary>Newer messages sit below the card, so it is sent again at the bottom once they are quiet.</summary>
        bool repostComing{ false };
        /// <summary>For how long they have (kCardEditRepostWaitMs bounds the wait).</summary>
        int64_t behindForMs{ 0 };
        /// <summary>The card's edit gap has passed since its last edit.</summary>
        bool gapPassed{ false };
    };

    /// <summary>
    /// Whether, and when, a card whose text differs from what the topic shows is worth an edit (the rules at the top of this
    /// header). Call it only for a card that differs: equal texts need no decision.
    /// </summary>
    /// <remarks>
    /// The order matters. The re-post comes first because it brings every change, the urgent ones included, for the two calls it
    /// costs anyway. An urgent refresh skips the gap, not the question what it is for: every state change renames its topic a little
    /// later, and that refresh must not pay for a context size that ticked meanwhile. The slow verdict comes last because it is what
    /// is left: a difference with no reason the rules above know, which is a restart's or a new build's - the two that hit every card
    /// of the chat at once. One of those that somebody asked for goes at once all the same: after a restart a topic whose session
    /// changed state is renamed first, and its card follows then.
    /// </remarks>
    /// <param name="in">The card.</param>
    /// <returns>The verdict.</returns>
    inline CardEditVerdict DecideCardEdit(const CardEditInput& in) noexcept
    {
        if (in.tapWaits)
        {
            return CardEditVerdict::Now;
        }
        if (in.repostComing && in.behindForMs < kCardEditRepostWaitMs)
        {
            return CardEditVerdict::Later;
        }
        if (in.factsChanged || (in.draftChanged && in.draftHeldMs >= kCardDraftSettleMs) ||
            CardContextWorthAnEdit(in.shownContextK, in.contextK, in.contextSettled))
        {
            return in.urgent || in.gapPassed ? CardEditVerdict::Now : CardEditVerdict::Later;
        }
        if (in.draftChanged || (in.shownContextK > 0 && in.contextK != in.shownContextK))
        {
            return CardEditVerdict::Ride;
        }
        return in.urgent ? CardEditVerdict::Now : CardEditVerdict::Slow;
    }

    /// <summary>Whether a Bot API method changes a message that exists already (the calls the last gate watches).</summary>
    /// <param name="method">The method.</param>
    /// <returns>True for editMessageText, editMessageReplyMarkup, editMessageCaption and editMessageMedia.</returns>
    inline bool IsMessageEdit(std::wstring_view method) noexcept
    {
        return method.substr(0, 11) == L"editMessage";
    }

    /// <summary>
    /// An edit's identity: FNV-1a 64 over the method and its parameters as they go on the wire. Two edits with one print ask
    /// Telegram for the same thing, buttons and form included.
    /// </summary>
    /// <param name="method">The method.</param>
    /// <param name="params">The parameters.</param>
    /// <returns>The print.</returns>
    /// <exception cref="std::bad_alloc">If the parameters cannot be serialized.</exception>
    inline uint64_t EditPrint(std::wstring_view method, const json::Value& params)
    {
        uint64_t h = 14695981039346656037ull;
        const auto mix = [&h](std::wstring_view s) noexcept {
            for (const wchar_t c : s)
            {
                h ^= static_cast<uint64_t>(c);
                h *= 1099511628211ull;
            }
        };
        mix(method);
        mix(json::Dump(params));
        return h;
    }

    /// <summary>
    /// The LAST GATE (§21.67): what each message shows, as the print of the last edit Telegram took for it, so an edit that would
    /// change nothing is answered here instead of there. It serves every kind of edit (cards, prompt lines, queue tickets, question
    /// cards, pickers, the directory) whatever its caller compares, and is the reason a new kind needs no dedup of its own.
    /// </summary>
    /// <remarks>
    /// It knows only this run's edits: across a restart each kind keeps its own record (a card its hash, a prompt line its status).
    /// One print per message, whatever the method: a changed keyboard makes the same text a real edit again. ⚠ A message whose
    /// state is not certain - an edit that failed, one that uploaded a picture - must be FORGOTTEN: a stale print would swallow an
    /// edit the message needs. Not thread-safe (the service's lock guards it).
    /// </remarks>
    class ShownEdits
    {
    public:
        /// <summary>How many messages are remembered. Far more than are ever edited in turn; at the bound all are forgotten, which
        /// costs at most one needless call each.</summary>
        static constexpr size_t kMax = 4096;

        /// <summary>Whether the message shows this already.</summary>
        /// <param name="messageId">The message.</param>
        /// <param name="print">The edit's print.</param>
        /// <returns>True when the last edit Telegram took for the message was this very one.</returns>
        bool ShowsAlready(int64_t messageId, uint64_t print) const noexcept
        {
            const auto it = _prints.find(messageId);
            return it != _prints.end() && it->second == print;
        }

        /// <summary>Telegram took the edit (or said the message shows it already).</summary>
        /// <param name="messageId">The message; 0 and below are ignored.</param>
        /// <param name="print">The edit's print.</param>
        /// <exception cref="std::bad_alloc">If the table cannot grow; the message then counts as unknown.</exception>
        void NoteShown(int64_t messageId, uint64_t print)
        {
            if (messageId <= 0)
            {
                return;
            }
            if (_prints.size() >= kMax && _prints.find(messageId) == _prints.end())
            {
                _prints.clear();
            }
            _prints[messageId] = print;
        }

        /// <summary>What the message shows is not known any more: its next edit goes, whatever it says.</summary>
        /// <param name="messageId">The message.</param>
        void Forget(int64_t messageId) noexcept
        {
            _prints.erase(messageId);
        }

        /// <summary>Forgets every message (the bot starts, or it became another bot with another chat).</summary>
        void Clear() noexcept
        {
            _prints.clear();
        }

        /// <summary>How many messages are remembered.</summary>
        /// <returns>The count.</returns>
        size_t Size() const noexcept
        {
            return _prints.size();
        }

    private:
        /// <summary>Message id -&gt; the print of the last edit Telegram took for it.</summary>
        std::unordered_map<int64_t, uint64_t> _prints;
    };
}
