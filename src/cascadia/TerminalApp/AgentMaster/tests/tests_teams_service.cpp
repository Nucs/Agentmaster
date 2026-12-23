// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — TEAMS_CHANNEL.md §15 (v2): the REAL TeamsService against a stand-in for its channel (teams_test_peer.h:
// FakeChannel behind GraphClient, TeamsServiceTestPeer as the service's friend). No thread, no wait, no network: a test
// writes into the channel as the owner would in the Teams client, runs one poll, sends what the service queued, and looks
// at the channel and at the session's prompt queue.
//
// What milestone M9 (§15.13) pins here:
//   1. the owner's reply becomes ONE queued prompt, and never a second one — at the next poll, or after a restart that
//      reads the whole channel again (the thread's memory, §15.8);
//   2. Claude's own reply and Agentmaster's own answer are NEVER a prompt, also when the service remembers nothing about
//      them — no id, no fingerprint, no memory (the sign rule, §15.2); nor is another tool's post or another user's reply;
//   3. what a reply does is decided by its AGE by Graph's clock (§15.9, §15.5): a young one runs, one that is 10 minutes
//      old is offered and runs on the owner's ✅, one older than a day is history — with the PC's clock 3 hours ahead of
//      Graph's and 3 hours behind it;
//   4. a thread's read follows the PAGES: an owner's reply under 70 newer replies is found (v1 read the newest 20), and a
//      thread that is up to date costs one request (§15.8);
//   5. a reply that Graph lists LATE, after a newer one was already handled, is still taken (§15.8);
//   6. only the legend's emoji on a card are taken: a thumb stays, 🛑 is consumed and acted on, and a 🛑 that is 11 minutes
//      old is removed without its action (§15.9);
//   7. the owner's NEW POST is handled once: its step when it is young, an offer when it is hours old (✅ starts the step),
//      nothing when it is days old — and nothing for a signed root, another user's post, or a post handled before a restart;
//   8. a long reply that is split keeps its sign on every part (§15.2).
//
// What milestone M10 pins here:
//   9. ONE install works in a channel (§15.3): the first one posts the legend and its lease; a second one finds the
//      legend, reads the lease and is silent (it posts nothing and reads nothing); the owner's Take over moves the channel,
//      and the old holder goes silent at its next poll; a deleted lease gives the channel back to the lease before it;
//  10. two installs that start at one moment post two legends: the older one is the legend, the other is folded to a dot,
//      and one install holds the channel;
//  11. a restart with its state, and a start with its state LOST, find the legend and the install's own lease: no second
//      legend, no second lease;
//  12. a silent install whose holder's legend is gone makes the start's search again, and takes a channel nobody holds;
//  13. the channel's KIND (§15.4): a channel that is not private is refused before anything is read or posted, unless the
//      owner allowed it; a kind nobody could read is unknown and the connector runs; a call with no answer decides nothing;
//  14. an install that cannot read works as a mirror with no lease, and asks for the lease when a reader comes;
//  15. `teamsInbound` (§15.6): with "actions" no words from Teams act — a reply, a command, an old reply, a new post — and
//      each is answered once; an emoji still acts; with "none" the channel is not read at all;
//  16. a lost reader is told under the legend once, after its grace, with an @mention, and its end once; so is a lost
//      editor, without the mention (§15.10).
//
// What milestone M11 pins here (its first part: the poll):
//  17. a poll reads at most EIGHT threads after the delta; the others wait for the next poll, and none is lost (§15.7);
//  18. a thread with an open watch, then a thread that was alerted in, are read before the quiet ones, although they
//      changed last;
//  19. a thread that changed and shows nothing new is read ONCE more, 5 s later (Graph can list a reply a moment after it
//      reports the change) — not when a write of Agentmaster's own explains the listing, not after a read of the whole
//      channel, and never a third time (§15.8);
//  20. a thread whose read FAILED is read again at the next poll, five times in all (v1 and M9 waited for its next change);
//  21. a watched reply among a thread's newest replies costs no request of its own: its emoji come with the page;
//  22. the pace's triggers are an alert that Agentmaster posts and the owner's own action — not a silent post, not
//      another user's reply, not an emoji that means nothing.
//
// What milestone M11 pins here (its second part: the card, the status emoji, the read before a retry — §15.10):
//  23. the status emoji on the owner's reply: nothing at once; 👨‍💻 as the first emoji of a prompt that goes at once (3
//      calls for its whole follow), 👀 only for one that has waited longer than 5 s (5 calls);
//  24. a card is edited for a changed FACT, once per 10 s; a start edits no card (the model, the effort and the context
//      size a restart loses are taken from the card's row); a context size that ticks costs no call until it moved 25K
//      or its session rests; the same facts drawn differently go one card at a time, and not in a run's first minutes;
//      with no editor a state line is told once, and not again after a restart;
//  25. a closed session: inside the start-up hold a session that is not open is not closed (no card is edited at a
//      start); one that was open and left is closed with one edit, its thread is finished, and it is never visited
//      again until its session is open again; a window that still restores, and a window that holds the tab, keep it
//      from closing;
//  26. a post whose answer was lost is looked for before it is sent again: a reply among its thread's replies, a root
//      among the channel's roots — found, it is not sent a second time and its commit happens; not found, it is sent
//      again; another post with the same words is never taken for it; a failed look is made again; an edit is simply
//      sent again; an install that cannot read sends again, as before.
//
// What milestone M11 pins here (its third part: the tick — §15.11):
//  27. a card that was found settled is not built again while its inputs are the same (the session's shared record, its
//      color, the day, whether a source can edit): a write that changes nothing on the card costs no call, an editor
//      that comes is noticed although the session did not change, and a change of the session is still one edit; a
//      queued edit whose card is no longer wanted is taken out of the outbox again (in 24).
//
// What milestone M12 pins here (the row store, a closed session's 30 days, a lost store's threads — §15.11):
//  28. the state is a row store in a scratch folder: a first start makes it; a save writes a thread as a row; a store
//      that another writer holds is not used and the status line says why, and a later try opens it; the state comes
//      back as it was saved; a newer build's members, in the head and in a row, outlive this build's saves; a store
//      that holds another channel's state, and a file that is no store, are kept aside and a new one is made; a state
//      of a newer format is left as it is and the connector does not work on it;
//  29. a post's id is noted in its thread's row when its answer comes, and the read that meets the reply takes it out
//      again; a reply of Agentmaster's whose sign is gone is still not the owner's, by that id (the reader's fourth
//      test) — and with nothing remembered it reads as the owner's, which is what the list is for;
//  30. the row of a closed session carries when it was found closed, keeps that time while the session stays closed,
//      loses it when the session is open again, and leaves the store 30 days after it — the thread stays in Teams as
//      it is, and a session resumed later gets a new thread;
//  31. a store that was lost costs no second thread: a first start reads the channel for its cards before it posts a
//      thread; after the loss every session takes its OLD thread back (the closed one too), the Search root in the
//      channel is the Search thread, another PC's card is nobody's; no card is edited at once — one whose state line
//      is no longer right is edited now, one that is right is redrawn later in the drawing lane, and a closed
//      session's card that says closed is final;
//  32. an adopted thread's mirror takes the transcript up at the end of its last complete line, and posts nothing of
//      what the transcript held.

#include "m5_tests.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "teams_test_peer.h"

using namespace Agentmaster;

namespace
{
    namespace T = Agentmaster::Teams;
    using Peer = T::TeamsServiceTestPeer;

    /// <summary>The stand-in channel's team (no character a URL escapes).</summary>
    const std::wstring kTeam = L"team1";
    /// <summary>The stand-in channel.</summary>
    const std::wstring kChannel = L"chan1";
    /// <summary>The owner's object id: the user of everything the connector writes, and of the owner's own messages.</summary>
    const std::wstring kOwner = L"owner-1";
    /// <summary>The session every rig holds.</summary>
    const std::wstring kSession = L"11111111-aaaa-bbbb-cccc-000000000001";
    /// <summary>The answer of a host that cannot open a tab (the harness has no window): what a new post's step says here.</summary>
    const std::wstring kNoWindowAnswer = L"cannot be opened from Teams here";

    /// <summary>
    /// One real service on one stand-in channel, with a registry that holds one live Claude session whose thread is known:
    /// the thread's root (a signed card) is in the channel, and the first sync has run.
    /// </summary>
    struct Rig
    {
        /// <summary>The fleet: one live, started session (kSession).</summary>
        std::shared_ptr<SessionRegistry> registry{ std::make_shared<SessionRegistry>() };
        /// <summary>The stand-in channel.</summary>
        std::shared_ptr<T::FakeChannel> channel;
        /// <summary>The service (never started: the peer runs its steps).</summary>
        std::shared_ptr<T::TeamsService> service;
        /// <summary>The session's thread root in the channel.</summary>
        std::wstring root;

        /// <summary>Builds the rig.</summary>
        /// <param name="clockSkewMs">The channel's clock minus the PC's (0 = the same; Graph's clock may differ from the PC's).</param>
        /// <param name="hooks">The window-hosted seams the service gets (none by default: no window; a test of the start-up
        /// hold gives `windowsRestoring` and `sessionHeld`). What a hook captures must outlive the rig.</param>
        /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
        explicit Rig(int64_t clockSkewMs = 0, Msg::ServiceHooks hooks = {})
        {
            SessionInfo s = MakeSession(kSession, SessionState::WaitingForInput);
            s.live = true;
            s.started = true;
            registry->Upsert(s);
            channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            if (clockSkewMs != 0)
            {
                channel->SetClock(T::TeamsNowMs() + clockSkewMs);
            }
            // No scheduler and (unless the test gives some) no window-hosted seams: a prompt from Teams is queued and nothing
            // sends it; an action that needs a window is answered "Not available here".
            service = std::make_shared<T::TeamsService>(registry, nullptr, L"C:\\am-teams-harness-profile", std::move(hooks));
            T::Owner owner;
            owner.id = kOwner;
            owner.name = L"Test Owner";
            Peer::Arm(*service, channel, kTeam, kChannel, owner);
            root = channel->UserPosts(kOwner, L"\u2699\uFE0F <b>the session's card</b>"); // as the service's own root post: signed
            Peer::AddThread(*service, kSession, root);
            Peer::Poll(*service); // the first sync: nothing under the root yet
        }

        /// <summary>The owner writes a reply in the session's thread, in the Teams client.</summary>
        /// <param name="words">The reply's words (plain: they are put in a paragraph).</param>
        /// <param name="ageMs">How long ago, by the channel's clock (0 = now).</param>
        /// <returns>The reply's id.</returns>
        /// <exception cref="std::bad_alloc">If the reply cannot be stored.</exception>
        std::wstring OwnerReplies(const std::wstring& words, int64_t ageMs = 0)
        {
            return channel->UserReplies(root, kOwner, L"<p>" + words + L"</p>", ageMs > 0 ? channel->Clock() - ageMs : 0);
        }

        /// <summary>One poll, then every write the service queued (and the writes their answers queue).</summary>
        /// <returns>How many writes were sent.</returns>
        /// <exception cref="std::bad_alloc">If a page cannot be read into memory.</exception>
        size_t PollAndSend()
        {
            Peer::Poll(*service);
            return Peer::Drain(*service);
        }

        /// <summary>The texts of the prompts in the session's queue that came from Teams, in the queue's order.</summary>
        /// <returns>The texts.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        std::vector<std::wstring> PromptsFromTeams() const
        {
            std::vector<std::wstring> texts;
            if (const auto s = registry->Get(kSession))
            {
                for (const QueuedPrompt& q : s->queue)
                {
                    if (q.remoteSource.rfind(L"teams:", 0) == 0)
                    {
                        texts.push_back(q.text);
                    }
                }
            }
            return texts;
        }

        /// <summary>The first reply under a root whose plain text holds some words.</summary>
        /// <param name="rootId">The root.</param>
        /// <param name="words">The words.</param>
        /// <returns>The reply's id ("" when none holds them).</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        std::wstring ReplyHolding(const std::wstring& rootId, std::wstring_view words) const
        {
            for (const T::FakeChannel::Post& p : channel->Replies(rootId))
            {
                if (T::PlainTextFromTeamsHtml(p.html).find(words) != std::wstring::npos)
                {
                    return p.id;
                }
            }
            return {};
        }

        /// <summary>Does a message carry a user's emoji now?</summary>
        /// <param name="messageId">The message.</param>
        /// <param name="emoji">The emoji (compared without its variation selectors).</param>
        /// <returns>True when the owner's emoji is on it.</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        bool OwnerEmojiOn(const std::wstring& messageId, std::wstring_view emoji) const
        {
            const auto post = channel->Get(messageId);
            if (!post)
            {
                return false;
            }
            for (const T::Reaction& r : post->reactions)
            {
                if (r.userId == kOwner && T::SameEmoji(r.emoji, emoji))
                {
                    return true;
                }
            }
            return false;
        }

        /// <summary>
        /// What a restart does to the service: everything only the run knew is forgotten, and the channel is read again
        /// from its start (a lost delta link is the hardest case: every root comes back).
        /// </summary>
        void Restart()
        {
            Peer::ForgetRun(*service);
            Peer::EditState(*service, [](T::ChannelState& st) { st.deltaLink.clear(); });
        }
    };

    /// <summary>1. The owner's reply is one prompt, once (TEAMS_CHANNEL.md §15.8).</summary>
    void TestOwnerReplyOnce()
    {
        Rig rig;
        const std::wstring reply = rig.OwnerReplies(L"fix the build");
        rig.PollAndSend();
        const auto first = rig.PromptsFromTeams();
        CHECK(first.size() == 1 && first[0] == L"fix the build", "teams service: the owner's reply is queued as a prompt, its words as they wrote them");
        if (const auto s = rig.registry->Get(kSession); s && !s->queue.empty())
        {
            CHECK(s->queue[0].remoteSource == L"teams:" + reply, "teams service: the prompt names the reply it came from");
        }
        CHECK(Peer::Follows(*rig.service) == 1 && !rig.OwnerEmojiOn(reply, T::kEmojiSeen),
              "teams service: the prompt's status is followed, with no emoji on the reply while it has not waited (§15.10)");
        const T::ChannelState state = Peer::State(*rig.service);
        CHECK(state.threads.count(kSession) == 1 && state.threads.at(kSession).seen.size() == 1 && state.threads.at(kSession).seen[0].id == reply &&
                  state.threads.at(kSession).seen[0].kind == T::InboundKind::Owner,
              "teams service: the reply is in the thread's memory, as the owner's");

        // The next poll: the reply is not taken a second time.
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().size() == 1, "teams service: a second poll queues nothing more");

        // A restart that reads the whole channel again: still one prompt.
        rig.Restart();
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().size() == 1, "teams service: after a restart the reply is not queued again");
        CHECK(rig.channel->RepliesHolding(rig.root, L"ago") == 0, "teams service: and nothing is offered for it (it was handled, not skipped)");
    }

    /// <summary>2. Nothing but the owner's own words is a prompt (TEAMS_CHANNEL.md §15.2).</summary>
    void TestSignRuleNeedsNoMemory()
    {
        Rig rig;
        // The service posts what the mirror posts: Claude's final reply (its builder signs it), and an answer of its own
        // (no builder signs it: the sender does).
        Peer::PostReply(*rig.service, kSession, L"<b>\U0001F916 Claude</b><br>All 48 tests pass. Shall I open the pull request?");
        Peer::PostReply(*rig.service, kSession, L"<i>Dropped.</i>");
        CHECK(Peer::Drain(*rig.service) == 2, "teams service: both replies went out");
        const auto posted = rig.channel->Replies(rig.root);
        CHECK(posted.size() == 2 && T::SignOf(T::PlainTextFromTeamsHtml(posted[0].html)) == T::kSignClaude &&
                  T::SignOf(T::PlainTextFromTeamsHtml(posted[1].html)) == T::kSignAgentmaster,
              "teams service: each post left with its sign (Claude's own, and Agentmaster's from the sender)");
        CHECK(posted.size() == 2 && posted[0].userId == kOwner && posted[1].userId == kOwner, "teams service: both are the OWNER's messages to Graph");

        // The worst case: the service remembers NOTHING about them. No id in the thread's list of its own posts (the answers
        // were lost), no fingerprint (a restart), no memory of the thread (a lost state).
        Peer::EditState(*rig.service, [](T::ChannelState& st) {
            st.threads[kSession].ownPosts.clear();
            st.threads[kSession].seen.clear();
            st.threads[kSession].floorMs = 0;
        });
        rig.Restart();
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().empty(), "teams service: Claude's reply and Agentmaster's answer are never prompts, with nothing remembered");
        CHECK(rig.channel->Replies(rig.root).size() == 2, "teams service: and nothing is posted about them (no offer, no answer)");
        const T::ChannelState state = Peer::State(*rig.service);
        CHECK(state.threads.at(kSession).seen.size() == 2 && state.threads.at(kSession).seen[0].kind == T::InboundKind::Tool &&
                  state.threads.at(kSession).seen[1].kind == T::InboundKind::Tool,
              "teams service: both are remembered as a tool's posts");

        // Another tool that posts as the owner (its marker is in the settings), and another user: no prompt either.
        Peer::SetForeignMarkers(*rig.service, L"[ci]");
        rig.channel->UserReplies(rig.root, kOwner, L"<p>[ci] build 12 is red</p>");
        rig.channel->UserReplies(rig.root, L"someone-else", L"<p>please deploy it now</p>");
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().empty(), "teams service: a marked tool's reply and another user's reply are no prompts");

        // And the owner's own words still are.
        rig.OwnerReplies(L"yes, open it");
        rig.PollAndSend();
        const auto prompts = rig.PromptsFromTeams();
        CHECK(prompts.size() == 1 && prompts[0] == L"yes, open it", "teams service: the owner's own reply is the one prompt");
    }

    /// <summary>3. A reply's age by Graph's clock decides (TEAMS_CHANNEL.md §15.9, §15.5).</summary>
    void TestAgeByGraphClock()
    {
        const int64_t kMinute = 60'000;
        const int64_t kHour = 60 * kMinute;
        // An old reply is offered, and runs on the owner's yes.
        {
            Rig rig;
            rig.OwnerReplies(L"deploy it", 11 * kMinute);
            rig.PollAndSend();
            CHECK(rig.PromptsFromTeams().empty(), "teams service: a reply that is 11 minutes old is not run");
            const std::wstring offer = rig.ReplyHolding(rig.root, L"Written 11 min ago");
            CHECK(!offer.empty(), "teams service: it is offered, with its age");
            rig.PollAndSend();
            CHECK(rig.PromptsFromTeams().empty() && rig.channel->RepliesHolding(rig.root, L"Written") == 1, "teams service: it is offered once");
            rig.channel->UserReacts(offer, kOwner, T::kEmojiYes);
            rig.PollAndSend();
            const auto prompts = rig.PromptsFromTeams();
            CHECK(prompts.size() == 1 && prompts[0] == L"deploy it", "teams service: the owner's yes on the offer sends it");
            CHECK(!rig.OwnerEmojiOn(offer, T::kEmojiYes), "teams service: the yes is consumed");
        }
        // A reply older than a day is history: nothing is posted, and it is not read again.
        {
            Rig rig;
            const std::wstring old = rig.OwnerReplies(L"words of last week", 7 * 24 * kHour);
            CHECK(rig.PollAndSend() == 0, "teams service: a reply older than a day posts nothing");
            CHECK(rig.PromptsFromTeams().empty() && rig.channel->Replies(rig.root).size() == 1, "teams service: it is not run and not offered");
            const T::ChannelState state = Peer::State(*rig.service);
            CHECK(state.threads.at(kSession).seen.size() == 1 && state.threads.at(kSession).seen[0].id == old, "teams service: it is remembered as read");
        }
        // The PC's clock is 3 hours AHEAD of Graph's: by the PC's clock a fresh reply would look 3 hours old.
        {
            Rig rig{ -3 * kHour };
            rig.OwnerReplies(L"run the tests");
            rig.PollAndSend();
            const auto prompts = rig.PromptsFromTeams();
            CHECK(prompts.size() == 1 && prompts[0] == L"run the tests", "teams service: a fresh reply runs although the PC's clock is 3 hours ahead");
            const int64_t apart = Peer::GraphNow(*rig.service) - rig.channel->Clock();
            CHECK(apart > -5'000 && apart < 5'000, "teams service: Graph's time is counted from Graph's answers");
        }
        // The PC's clock is 3 hours BEHIND Graph's: by the PC's clock an old reply would look written in the future.
        {
            Rig rig{ 3 * kHour };
            rig.OwnerReplies(L"ship it", 11 * kMinute);
            rig.PollAndSend();
            CHECK(rig.PromptsFromTeams().empty() && !rig.ReplyHolding(rig.root, L"Written 11 min ago").empty(),
                  "teams service: an old reply is offered although the PC's clock is 3 hours behind");
        }
    }

    /// <summary>4. A thread's read follows the pages (TEAMS_CHANNEL.md §15.8).</summary>
    void TestThreadReadPages()
    {
        Rig rig;
        // A busy thread between two polls: 30 posts of the mirror, the owner's reply, 70 more posts of the mirror.
        for (int k = 0; k < 30; ++k)
        {
            rig.channel->UserReplies(rig.root, kOwner, L"\U0001F916 <b>Claude</b><br>step " + std::to_wstring(k));
        }
        rig.OwnerReplies(L"please also add tests");
        for (int k = 30; k < 100; ++k)
        {
            rig.channel->UserReplies(rig.root, kOwner, L"\U0001F916 <b>Claude</b><br>step " + std::to_wstring(k));
        }
        const size_t readsBefore = rig.channel->Calls(L"GET", L"/replies?");
        rig.PollAndSend();
        const auto prompts = rig.PromptsFromTeams();
        CHECK(prompts.size() == 1 && prompts[0] == L"please also add tests", "teams service: the owner's reply under 70 newer replies is found");
        CHECK(rig.channel->Calls(L"GET", L"/replies?") - readsBefore == 3, "teams service: 101 new replies are read in three pages of 50");
        const T::ChannelState state = Peer::State(*rig.service);
        CHECK(state.threads.at(kSession).seen.size() == T::kThreadSeenMax && state.threads.at(kSession).floorMs > 0,
              "teams service: the memory keeps the newest 100, and the floor is above the rest");

        // A thread that is up to date costs one request, however long it is.
        rig.channel->UserReplies(rig.root, kOwner, L"\U0001F916 <b>Claude</b><br>one more step");
        const size_t readsMid = rig.channel->Calls(L"GET", L"/replies?");
        rig.PollAndSend();
        CHECK(rig.channel->Calls(L"GET", L"/replies?") - readsMid == 1, "teams service: one new reply in a long thread is one page");
        CHECK(rig.PromptsFromTeams().size() == 1, "teams service: and the owner's reply is not taken again");
    }

    /// <summary>4b. A read whose second page fails takes nothing, and the next read takes everything (TEAMS_CHANNEL.md §15.8).</summary>
    void TestThreadReadAllOrNothing()
    {
        Rig rig;
        rig.OwnerReplies(L"first words"); // the oldest of the new replies: it is on the read's second page
        for (int k = 0; k < 60; ++k)
        {
            rig.channel->UserReplies(rig.root, kOwner, L"\U0001F916 <b>Claude</b><br>step " + std::to_wstring(k));
        }
        // The thread's memory is empty, so the first page (the 50 newest replies, with an older page left) is followed by a
        // second request. The stand-in answers one more call — the first page — and fails the call after it.
        rig.channel->FailAfter(1, 1, 503);
        Peer::ReadThread(*rig.service, kSession);
        CHECK(rig.PromptsFromTeams().empty(), "teams service: a read whose second page failed takes no reply");
        CHECK(Peer::State(*rig.service).threads.at(kSession).seen.empty(), "teams service: and remembers nothing of the page it did read");

        // Had the first page been remembered, this read would stop at it and never reach the owner's reply.
        const size_t readsBefore = rig.channel->Calls(L"GET", L"/replies?");
        Peer::ReadThread(*rig.service, kSession);
        Peer::Drain(*rig.service);
        const auto prompts = rig.PromptsFromTeams();
        CHECK(rig.channel->Calls(L"GET", L"/replies?") - readsBefore == 2, "teams service: the next read asks for both pages again");
        CHECK(prompts.size() == 1 && prompts[0] == L"first words", "teams service: and takes the reply on the second page");
    }

    /// <summary>5. A reply that Graph lists late is still taken (TEAMS_CHANNEL.md §15.8).</summary>
    void TestLateListedReply()
    {
        Rig rig;
        const std::wstring early = rig.OwnerReplies(L"written first, listed late");
        rig.channel->HideFromListing(early);
        rig.OwnerReplies(L"written second, listed at once");
        rig.PollAndSend();
        const auto first = rig.PromptsFromTeams();
        CHECK(first.size() == 1 && first[0] == L"written second, listed at once", "teams service: the reply that is listed is taken");

        // Graph lists the earlier reply now. One time mark (v1) had moved past it: it would never have been read.
        rig.channel->Reveal(early);
        Peer::ReadThread(*rig.service, kSession);
        Peer::Drain(*rig.service);
        const auto both = rig.PromptsFromTeams();
        CHECK(both.size() == 2 && both[1] == L"written first, listed late", "teams service: a reply listed after a newer one was handled is still taken");
        Peer::ReadThread(*rig.service, kSession);
        CHECK(rig.PromptsFromTeams().size() == 2, "teams service: and only once");
    }

    /// <summary>6. Only the legend's emoji on a card are taken (TEAMS_CHANNEL.md §15.9).</summary>
    void TestCardEmojiRule()
    {
        const std::wstring thumb = L"\U0001F44D";
        Rig rig;
        // A thumb is the owner's own: it is not removed, and nothing is said.
        rig.channel->UserReacts(rig.root, kOwner, thumb);
        CHECK(rig.PollAndSend() == 0, "teams service: an emoji the legend does not name costs no write");
        CHECK(rig.OwnerEmojiOn(rig.root, thumb) && rig.channel->Replies(rig.root).empty(), "teams service: a thumb stays on the card, and nothing is posted");

        // The legend's Esc: consumed and acted on (the harness has no window, so the action answers that).
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiEsc);
        rig.PollAndSend();
        CHECK(!rig.OwnerEmojiOn(rig.root, T::kEmojiEsc), "teams service: the legend's emoji is consumed");
        CHECK(rig.OwnerEmojiOn(rig.root, thumb), "teams service: the thumb is still there");
        CHECK(rig.channel->RepliesHolding(rig.root, L"Not available here") == 1, "teams service: and its action ran (answered by a host without a window)");

        // The same emoji added 11 minutes ago and read only now: removed, not acted on.
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiEsc, rig.channel->Clock() - 11 * 60'000);
        rig.PollAndSend();
        CHECK(!rig.OwnerEmojiOn(rig.root, T::kEmojiEsc), "teams service: an old emoji is removed too");
        CHECK(rig.channel->RepliesHolding(rig.root, L"Not available here") == 1, "teams service: but its action does not run");
        CHECK(rig.channel->RepliesHolding(rig.root, L"An emoji added 11 min ago was not acted on") == 1, "teams service: and the owner is told, with its age");
        CHECK(rig.PromptsFromTeams().empty(), "teams service: no emoji and no answer became a prompt");
    }

    /// <summary>7. The owner's new post is handled once, by its age (TEAMS_CHANNEL.md §15.9).</summary>
    void TestNewPostByAge()
    {
        const int64_t kHour = 3'600'000;
        Rig rig;
        // A young post: its step starts (this host cannot open a tab, so the step is the "cannot open" answer).
        const std::wstring young = rig.channel->UserPosts(kOwner, L"<p>build the importer</p>");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(young, kNoWindowAnswer) == 1, "teams service: a new post of the owner starts its step");
        rig.PollAndSend(); // the answer under the post changed it: the delta lists it again
        CHECK(rig.channel->Replies(young).size() == 1, "teams service: the post is not started a second time in the same run");
        CHECK(Peer::State(*rig.service).doneRoots.count(young) == 1, "teams service: it is in the state as handled");

        // A restart that reads the whole channel again: the post is not started again.
        rig.Restart();
        rig.PollAndSend();
        CHECK(rig.channel->Replies(young).size() == 1, "teams service: nor after a restart, although it is still young");

        // A post that is 2 hours old: a session is offered, not opened; the owner's yes starts the step.
        const std::wstring older = rig.channel->UserPosts(kOwner, L"<p>refactor the parser</p>", rig.channel->Clock() - 2 * kHour);
        rig.PollAndSend();
        const std::wstring offer = rig.ReplyHolding(older, L"This post was written 2 h ago");
        CHECK(!offer.empty() && rig.channel->RepliesHolding(older, kNoWindowAnswer) == 0, "teams service: an old post is offered, and no step starts by itself");
        rig.PollAndSend();
        CHECK(rig.channel->Replies(older).size() == 1, "teams service: it is offered once");
        rig.channel->UserReacts(offer, kOwner, T::kEmojiYes);
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(older, kNoWindowAnswer) == 1, "teams service: the owner's yes on the offer starts the step");
        CHECK(!rig.OwnerEmojiOn(offer, T::kEmojiYes), "teams service: the yes is consumed");
        rig.PollAndSend();
        CHECK(rig.channel->Replies(older).size() == 2, "teams service: and the step starts once");

        // An offer the owner declines leaves the post.
        const std::wstring declined = rig.channel->UserPosts(kOwner, L"<p>rename the module</p>", rig.channel->Clock() - 3 * kHour);
        rig.PollAndSend();
        const std::wstring declinedOffer = rig.ReplyHolding(declined, L"This post was written 3 h ago");
        rig.channel->UserReacts(declinedOffer, kOwner, T::kEmojiNo);
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(declined, kNoWindowAnswer) == 0 && rig.channel->RepliesHolding(declined, L"Left as it is") == 1,
              "teams service: a declined offer opens nothing and says so");

        // What is no new post of the owner's: a post of last week, a signed root (another install's card), another user's.
        const std::wstring ancient = rig.channel->UserPosts(kOwner, L"<p>an idea of last week</p>", rig.channel->Clock() - 7 * 24 * kHour);
        const std::wstring foreignCard = rig.channel->UserPosts(kOwner, L"\u2699\uFE0F <b>another install's card</b>");
        const std::wstring stranger = rig.channel->UserPosts(L"someone-else", L"<p>hello team</p>");
        rig.PollAndSend();
        CHECK(rig.channel->Replies(ancient).empty(), "teams service: a post older than a day gets nothing");
        CHECK(rig.channel->Replies(foreignCard).empty(), "teams service: a signed root is a tool's: no step, no offer");
        CHECK(rig.channel->Replies(stranger).empty(), "teams service: another user's post opens nothing");
        CHECK(rig.PromptsFromTeams().empty(), "teams service: none of this reached the session");
    }

    /// <summary>8. A split reply keeps its sign on every part (TEAMS_CHANNEL.md §15.2).</summary>
    void TestSplitReplyKeepsSign()
    {
        Rig rig;
        std::wstring longReply = L"<b>\U0001F916 Claude</b><br>";
        for (int k = 0; k < 7000; ++k)
        {
            longReply += L"lorem ipsum ";
            if (k % 100 == 99)
            {
                longReply += L"<br>";
            }
        }
        CHECK(T::Utf8Length(longReply) > T::kTeamsPostMaxBytes, "teams service: the reply is longer than one post");
        Peer::PostReply(*rig.service, kSession, longReply);
        const size_t parts = Peer::Drain(*rig.service);
        CHECK(parts >= 2, "teams service: it went out in several parts");
        bool allSigned = true;
        for (const T::FakeChannel::Post& p : rig.channel->Replies(rig.root))
        {
            allSigned = allSigned && T::SignOf(T::PlainTextFromTeamsHtml(std::wstring_view{ p.html }.substr(0, 512))) == T::kSignClaude;
        }
        CHECK(allSigned && rig.channel->Replies(rig.root).size() == parts, "teams service: every part carries Claude's sign");
        // Read back with nothing remembered: no part is the owner's words.
        Peer::EditState(*rig.service, [](T::ChannelState& st) { st.threads[kSession].ownPosts.clear(); });
        rig.Restart();
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().empty(), "teams service: no part of a split reply comes back as a prompt");
    }

    /// <summary>
    /// One INSTALL of Agentmaster on a stand-in channel whose start's checks are still to run (TEAMS_CHANNEL.md §15.3,
    /// §15.4): a service of its own with an identity of its own and an empty fleet, and the three threads' work done by
    /// hand — Tick (the tick thread), Send (the send thread), Poll (the poll thread). Several of them on ONE channel are
    /// several PCs in one channel: every write of each is the same owner's, as in Teams.
    /// </summary>
    struct Install
    {
        /// <summary>The install's fleet: empty (the legend's board lists nothing).</summary>
        std::shared_ptr<SessionRegistry> registry{ std::make_shared<SessionRegistry>() };
        /// <summary>The service (never started: the peer runs its steps).</summary>
        std::shared_ptr<T::TeamsService> service;
        /// <summary>Who this install is in the channel.</summary>
        T::InstallIdentity identity;
        /// <summary>The tick's clock (Unix ms): every Tick moves it on, so the steps that keep a gap find their gap over.</summary>
        int64_t tickMs{ 0 };

        /// <summary>Makes an install on a channel. Two installs made for one computer name are the SAME install (one id).</summary>
        /// <param name="channel">The stand-in channel (shared by every install of a test).</param>
        /// <param name="computer">The computer's name: with the fixed profile path it makes the install's id.</param>
        /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
        Install(const std::shared_ptr<T::FakeChannel>& channel, const std::wstring& computer)
        {
            identity = T::InstallIdentityOf(computer, L"C:\\Users\\me\\.agentmaster");
            // No scheduler and no window-hosted seams, as the Rig.
            service = std::make_shared<T::TeamsService>(registry, nullptr, L"C:\\am-teams-harness-" + computer, Msg::ServiceHooks{});
            T::Owner owner;
            owner.id = kOwner;
            owner.name = L"Test Owner";
            Peer::ArmAtStart(*service, channel, kTeam, kChannel, owner, identity);
            tickMs = T::TeamsNowMs();
        }

        /// <summary>One pass of the tick's start checks and, for an install that works, of its notices and its legend.</summary>
        /// <param name="laterMs">How far the tick's clock moves first (10 s: past the legend's 5-s build gap).</param>
        /// <returns>True when the install works in the channel after the checks.</returns>
        /// <exception cref="std::bad_alloc">If a request or a post cannot be built.</exception>
        bool Tick(int64_t laterMs = 10'000)
        {
            tickMs += laterMs;
            return Peer::Tick(*service, tickMs);
        }

        /// <summary>Sends every queued write, and the writes their answers queue.</summary>
        /// <returns>How many calls were made.</returns>
        size_t Send()
        {
            return Peer::Drain(*service);
        }

        /// <summary>One poll.</summary>
        /// <returns>True when the channel was read.</returns>
        /// <exception cref="std::bad_alloc">If a page cannot be read into memory.</exception>
        bool Poll()
        {
            return Peer::Poll(*service);
        }

        /// <summary>One round of all three threads: a tick, the sends, a poll, the sends.</summary>
        /// <exception cref="std::bad_alloc">If a step cannot allocate.</exception>
        void Round()
        {
            Tick();
            Send();
            Poll();
            Send();
        }

        /// <summary>Where the install's start checks stand.</summary>
        /// <returns>The hold.</returns>
        T::Hold Where() const
        {
            return Peer::HoldOf(*service);
        }
    };

    /// <summary>How many posts and replies were made in a channel, by anyone's connector (never an edit or a reaction).</summary>
    /// <param name="channel">The stand-in channel.</param>
    /// <returns>The count of POST calls whose path ends in "/messages" or "/replies".</returns>
    size_t PostsMade(const T::FakeChannel& channel)
    {
        return channel.Calls(L"POST", L"") - channel.Calls(L"POST", L"Reaction");
    }

    /// <summary>9. One install works in a channel; Take over moves it; a deleted lease gives it back (TEAMS_CHANNEL.md §15.3).</summary>
    void TestOneInstallPerChannel()
    {
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        const std::wstring legendSubject{ T::kLegendSubject };

        // The first install in an empty channel: it asks the channel's kind, reads the channel whole, finds no legend,
        // posts one, and takes the channel with a lease under it.
        Install a{ channel, L"PC-A" };
        CHECK(a.Where() == T::Hold::Checking && !a.Tick(), "teams install: a start works nowhere before its checks");
        CHECK(Peer::KindDecided(*a.service) && Peer::KindOf(*a.service) == T::ChannelKind::Private, "teams install: the first tick reads the channel's kind");
        CHECK(a.Send() == 0, "teams install: and posts nothing yet (the channel was not looked through)");
        CHECK(a.Poll(), "teams install: the first poll reads the channel");
        CHECK(channel->RootsWithSubject(legendSubject).empty() && a.Where() == T::Hold::Checking, "teams install: an empty channel: still checking");
        a.Tick();
        CHECK(a.Send() == 2, "teams install: the next tick posts the legend, and its answer posts the lease");
        const auto legends = channel->RootsWithSubject(legendSubject);
        CHECK(legends.size() == 1 && a.Where() == T::Hold::Working, "teams install: one legend, and the install works");
        const std::wstring legend = legends.empty() ? std::wstring{} : legends[0].id;
        const auto leasesOfA = channel->Replies(legend);
        const auto leaseOfA = leasesOfA.empty() ? std::nullopt : T::ParseLease(T::PlainTextFromTeamsHtml(leasesOfA[0].html));
        CHECK(leasesOfA.size() == 1 && leaseOfA.has_value() && leaseOfA->id == a.identity.id && leaseOfA->label == a.identity.label,
              "teams install: its lease hangs under the legend and names it");
        CHECK(a.Poll(), "teams install: its next poll reads its own lease");
        CHECK(a.Where() == T::Hold::Working && a.Send() == 0, "teams install: and it goes on working, with nothing more to post");
        const size_t postsOfA = PostsMade(*channel);
        CHECK(postsOfA == 2, "teams install: two posts in all: the legend and the lease");

        // A second install starts in the same channel: it finds the legend, reads the lease, and is SILENT.
        Install b{ channel, L"PC-B" };
        b.Round();
        b.Round();
        CHECK(b.Where() == T::Hold::Silent, "teams install: a second install is silent: another one holds the channel");
        CHECK(Peer::HolderOf(*b.service).id == a.identity.id && Peer::HolderOf(*b.service).label == a.identity.label, "teams install: it knows who holds it");
        CHECK(channel->RootsWithSubject(legendSubject).size() == 1, "teams install: it posted no second legend");
        CHECK(PostsMade(*channel) == postsOfA && channel->Calls(L"PATCH", L"") == 0, "teams install: it wrote nothing at all");
        CHECK(Peer::State(*b.service).legendId == legend, "teams install: the legend it found is the legend in its state");
        const size_t readsSoFar = channel->Calls(L"GET", L"");
        b.Round();
        CHECK(channel->Calls(L"GET", L"") == readsSoFar && b.Where() == T::Hold::Silent, "teams install: a silent install reads nothing of the channel between its looks at the lease");

        // The owner presses Take over at the second install: it posts its lease, and works from the lease's answer on.
        b.service->RequestTakeOver();
        b.Tick();
        CHECK(b.Send() == 1, "teams install: Take over posts one lease");
        CHECK(b.Where() == T::Hold::Working, "teams install: and the install works");
        const auto afterTakeOver = channel->Replies(legend);
        const auto newest = afterTakeOver.empty() ? std::nullopt : T::ParseLease(T::PlainTextFromTeamsHtml(afterTakeOver.back().html));
        CHECK(afterTakeOver.size() == 2 && newest.has_value() && newest->id == b.identity.id, "teams install: the newest lease is the second install's");

        // The first install reads the newer lease at its next poll, and goes silent.
        a.Round();
        CHECK(a.Where() == T::Hold::Silent && Peer::HolderOf(*a.service).id == b.identity.id, "teams install: the old holder reads the newer lease and goes silent");
        b.Round();
        CHECK(b.Where() == T::Hold::Working, "teams install: the new holder reads its own lease and goes on");
        const size_t postsAfterMove = PostsMade(*channel);
        a.Round();
        b.Round();
        CHECK(PostsMade(*channel) == postsAfterMove && postsAfterMove == postsOfA + 1, "teams install: neither posts a lease by itself after that");

        // The owner deletes the newer lease in Teams: the lease before it holds again. The silent install sees that at
        // its next look at the lease (every few minutes), and the other one at its next poll.
        channel->UserDeletes(afterTakeOver.empty() ? std::wstring{} : afterTakeOver.back().id);
        Peer::MakeSilentRecheckDue(*a.service);
        a.Round();
        CHECK(a.Where() == T::Hold::Working, "teams install: with the newer lease deleted, the lease before it holds again");
        b.Round();
        CHECK(b.Where() == T::Hold::Silent && Peer::HolderOf(*b.service).id == a.identity.id, "teams install: and the other install goes silent");
        CHECK(PostsMade(*channel) == postsAfterMove, "teams install: no lease was posted for that");
    }

    /// <summary>10. Two legends posted at one moment: the older one is the legend (TEAMS_CHANNEL.md §15.3).</summary>
    void TestTwoLegendsAtOnce()
    {
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        const std::wstring legendSubject{ T::kLegendSubject };
        Install a{ channel, L"PC-A" };
        Install b{ channel, L"PC-B" };
        // Both start in the empty channel at the same moment: each reads it whole and finds no legend...
        a.Round();
        b.Round();
        // ...and each posts one, before either sees the other's.
        a.Tick();
        b.Tick();
        a.Send();
        b.Send();
        const auto two = channel->RootsWithSubject(legendSubject);
        CHECK(two.size() == 2 && a.Where() == T::Hold::Working && b.Where() == T::Hold::Working, "teams install: two installs that start at one moment post two legends");
        const std::wstring older = two.size() == 2 ? two[0].id : std::wstring{};
        const std::wstring younger = two.size() == 2 ? two[1].id : std::wstring{};

        // The install whose legend is the OLDER one keeps it, and does nothing about the other.
        a.Poll();
        CHECK(a.Send() == 0 && a.Where() == T::Hold::Working && Peer::State(*a.service).legendId == older, "teams install: the install of the older legend keeps it");

        // The other one folds its own legend down to a dot, takes the older one, and reads its lease: silent.
        b.Poll();
        CHECK(Peer::State(*b.service).legendId == older && b.Where() == T::Hold::Silent, "teams install: the install of the younger legend takes the older one, whose lease silences it");
        CHECK(b.Send() == 1, "teams install: the one write a silent install still makes is the fold of its own legend");
        const auto folded = channel->Get(younger);
        CHECK(folded.has_value() && folded->subject == L"\u00B7" && T::SignOf(T::PlainTextFromTeamsHtml(folded->html)) == T::kSignAgentmaster,
              "teams install: the younger legend is a signed dot now");
        CHECK(channel->RootsWithSubject(legendSubject).size() == 1, "teams install: one legend is left");

        // Nothing more happens: the folded post is nobody's new post.
        const size_t posts = PostsMade(*channel);
        a.Round();
        b.Round();
        CHECK(PostsMade(*channel) == posts && a.Where() == T::Hold::Working && b.Where() == T::Hold::Silent, "teams install: and the channel has one holder");
        CHECK(channel->Replies(younger).size() == 1, "teams install: nothing was posted under the folded legend (its install's first lease stays there, and decides nothing)");
    }

    /// <summary>11. A restart, and a start with a lost state, find the legend and the install's own lease (TEAMS_CHANNEL.md §15.3).</summary>
    void TestInstallKeepsItsChannel()
    {
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        const std::wstring legendSubject{ T::kLegendSubject };
        Install first{ channel, L"PC-A" };
        first.Round();
        first.Round();
        first.Round();
        const T::ChannelState saved = Peer::State(*first.service);
        const size_t posts = PostsMade(*channel);
        CHECK(first.Where() == T::Hold::Working && !saved.legendId.empty() && saved.legendCreatedMs > 0 && posts == 2, "teams install: the first run made the legend and the lease");

        // The same install starts again with its state (the same PC and profile: the same id).
        Install again{ channel, L"PC-A" };
        Peer::EditState(*again.service, [&saved](T::ChannelState& st) { st = saved; });
        CHECK(!again.Tick() && again.Send() == 0, "teams install: a restart posts nothing before it read the lease");
        CHECK(again.Poll() && again.Where() == T::Hold::Working, "teams install: its first poll reads its own lease, and it works");
        CHECK(again.Send() == 0 && PostsMade(*channel) == posts, "teams install: with no new legend and no new lease");

        // The same install starts with its state LOST: the legend in the channel is found, and the lease under it is its own.
        Install lost{ channel, L"PC-A" };
        lost.Round();
        lost.Round();
        CHECK(lost.Where() == T::Hold::Working && Peer::State(*lost.service).legendId == saved.legendId, "teams install: a lost state finds the legend again, and the install's own lease");
        CHECK(channel->RootsWithSubject(legendSubject).size() == 1 && PostsMade(*channel) == posts, "teams install: and posts no second legend and no second lease");
    }

    /// <summary>12. A silent install whose holder's legend is gone searches again, and takes a channel nobody holds (TEAMS_CHANNEL.md §15.3).</summary>
    void TestSilentInstallAndGoneLegend()
    {
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        const std::wstring legendSubject{ T::kLegendSubject };
        Install a{ channel, L"PC-A" };
        a.Round();
        a.Round();
        Install b{ channel, L"PC-B" };
        b.Round();
        b.Round();
        CHECK(a.Where() == T::Hold::Working && b.Where() == T::Hold::Silent, "teams install: one holder, one silent install");

        // The holder's legend is removed for good (the owner deleted it), and the holder does not run any more.
        channel->Purge(Peer::State(*a.service).legendId);
        Peer::MakeSilentRecheckDue(*b.service);
        CHECK(!b.Poll(), "teams install: the silent install's look at the lease finds the legend gone");
        CHECK(b.Where() == T::Hold::Checking && Peer::State(*b.service).legendId.empty(), "teams install: it makes the start's search again");
        b.Round();
        CHECK(channel->RootsWithSubject(legendSubject).empty() && b.Where() == T::Hold::Checking, "teams install: the search finds no new legend of the holder's");
        b.Tick();
        CHECK(b.Send() == 2 && b.Where() == T::Hold::Working, "teams install: so it posts one, with its lease, and takes the channel that nobody holds");
        CHECK(channel->RootsWithSubject(legendSubject).size() == 1, "teams install: one legend again");
    }

    /// <summary>13. The channel's kind decides before anything is read or posted (TEAMS_CHANNEL.md §15.4).</summary>
    void TestChannelKind()
    {
        // A standard channel is refused: nothing is read, nothing is posted.
        {
            const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            channel->SetKind(L"standard");
            Install a{ channel, L"PC-A" };
            a.Round();
            a.Round();
            a.Round();
            CHECK(a.Where() == T::Hold::NotPrivate && Peer::KindOf(*a.service) == T::ChannelKind::Standard, "teams kind: a channel that is not private is refused");
            CHECK(channel->Calls(L"POST", L"") == 0 && channel->Calls(L"GET", L"/delta") == 0, "teams kind: nothing is posted there, and nothing of it is read");
            CHECK(channel->Calls(L"GET", L"membershipType") == 1, "teams kind: the kind is asked once");
            a.service->RequestTakeOver();
            a.Round();
            CHECK(channel->Calls(L"POST", L"") == 0 && a.Where() == T::Hold::NotPrivate, "teams kind: a Take over cannot lift the refusal");
        }
        // The owner allowed it: it runs, as in a private channel.
        {
            const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            channel->SetKind(L"shared");
            Install a{ channel, L"PC-A" };
            Peer::SetChannelRules(*a.service, true, T::InboundMode::All);
            a.Round();
            a.Round();
            CHECK(a.Where() == T::Hold::Working && Peer::KindOf(*a.service) == T::ChannelKind::Shared, "teams kind: with teamsAllowSharedChannel it works in a shared channel");
        }
        // No token may read the kind (a refusal): the kind is unknown, and it runs.
        {
            const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            channel->SetKind(L"standard");
            channel->SetKindStatus(403);
            Install a{ channel, L"PC-A" };
            a.Round();
            a.Round();
            a.Round();
            CHECK(Peer::KindDecided(*a.service) && Peer::KindOf(*a.service) == T::ChannelKind::Unknown && a.Where() == T::Hold::Working,
                  "teams kind: a kind nobody could read is unknown, and the connector runs");
            CHECK(channel->Calls(L"GET", L"membershipType") == 1, "teams kind: the source that was refused is not asked again");
        }
        // A token without any scope for it: no call is made.
        {
            const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            Install a{ channel, L"PC-A" };
            Peer::SetTokenScopes(*a.service, { L"ChannelMessage.Send", L"ChannelMessage.Read.All", L"ChannelMessage.ReadWrite" });
            a.Round();
            CHECK(Peer::KindDecided(*a.service) && Peer::KindOf(*a.service) == T::ChannelKind::Unknown && channel->Calls(L"GET", L"membershipType") == 0,
                  "teams kind: a token with no scope for the kind makes no call: unknown");
        }
        // A call with no answer says nothing about the channel: the checks stay open, and the kind is asked again later.
        {
            const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            Install a{ channel, L"PC-A" };
            channel->FailNext(1, 503);
            CHECK(!a.Tick() && !Peer::KindDecided(*a.service), "teams kind: a failed call decides nothing");
            CHECK(!a.Poll() && channel->Calls(L"GET", L"/delta") == 0, "teams kind: and nothing of the channel is read meanwhile");
            a.Tick();
            CHECK(!Peer::KindDecided(*a.service) && channel->Calls(L"GET", L"membershipType") == 1, "teams kind: it is not asked again at once");
            a.Tick();
            CHECK(Peer::KindDecided(*a.service) && Peer::KindOf(*a.service) == T::ChannelKind::Private && channel->Calls(L"GET", L"membershipType") == 2,
                  "teams kind: it is asked again later, and answered");
        }
    }

    /// <summary>14. An install that cannot read is a mirror with no lease; a reader that comes later asks for the lease (TEAMS_CHANNEL.md §15.3).</summary>
    void TestMirrorTakesNoLease()
    {
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        const std::wstring legendSubject{ T::kLegendSubject };
        Install m{ channel, L"PC-M" };
        // Nothing here can read: a token that posts and edits only, as the Azure CLI's alone.
        Peer::SetTokenScopes(*m.service, { L"ChannelMessage.Send", L"ChannelMessage.ReadWrite", L"Channel.ReadBasic.All" });
        Peer::SetRouting(*m.service, L"the app", L"the app", L"", L"");
        CHECK(m.Tick(), "teams mirror: an install that cannot read works as a mirror once the channel's kind is known");
        CHECK(m.Send() == 1, "teams mirror: it posts the legend");
        const auto legends = channel->RootsWithSubject(legendSubject);
        const std::wstring legend = legends.empty() ? std::wstring{} : legends[0].id;
        CHECK(legends.size() == 1 && channel->Replies(legend).empty(), "teams mirror: and no lease (it cannot see one)");
        CHECK(!m.Poll() && channel->Calls(L"GET", L"/delta") == 0 && channel->Calls(L"GET", L"/replies") == 0, "teams mirror: it reads nothing of the channel");

        // A reader comes (the owner signed in to the app): the poll asks who holds the channel. Nobody does: it is taken.
        Peer::SetTokenScopes(*m.service, { L"ChannelMessage.Send", L"ChannelMessage.Read.All", L"ChannelMessage.ReadWrite", L"Channel.ReadBasic.All" });
        Peer::SetRouting(*m.service, L"the app", L"the app", L"the app", L"the app");
        CHECK(m.Poll(), "teams mirror: with a reader the channel is read");
        CHECK(m.Send() == 1 && m.Where() == T::Hold::Working, "teams mirror: and the free channel is taken with one lease");
        const auto leases = channel->Replies(legend);
        CHECK(leases.size() == 1 && T::ParseLease(T::PlainTextFromTeamsHtml(leases.empty() ? std::wstring{} : leases[0].html)).has_value(),
              "teams mirror: the lease hangs under its legend");
    }

    /// <summary>15a. `teamsInbound: actions`: no words from Teams act, emoji do (TEAMS_CHANNEL.md §15.6).</summary>
    void TestInboundActionsOnly()
    {
        const std::wstring offLine = L"Prompts from Teams are switched off";
        const std::wstring noSession = L"Sessions are not opened from Teams";
        Rig rig;
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
        // A reply in the thread: answered with one line, never queued.
        rig.OwnerReplies(L"fix the build");
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().empty(), "teams inbound: with emoji actions only, a reply is not a prompt");
        CHECK(rig.channel->RepliesHolding(rig.root, offLine) == 1, "teams inbound: it is answered with one line that says so");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, offLine) == 1 && rig.PromptsFromTeams().empty(), "teams inbound: once");
        // A command is words too.
        rig.OwnerReplies(L"/status");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, offLine) == 2, "teams inbound: a command is words too");
        // An old reply is not offered either: an offer's yes would send its words.
        rig.OwnerReplies(L"deploy it", 11 * 60'000);
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, L"Written") == 0 && rig.channel->RepliesHolding(rig.root, offLine) == 3,
              "teams inbound: an old reply is answered the same way, and not offered");
        // An emoji on the card still acts (the harness has no window, so the action answers that).
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiEsc);
        rig.PollAndSend();
        CHECK(!rig.OwnerEmojiOn(rig.root, T::kEmojiEsc) && rig.channel->RepliesHolding(rig.root, L"Not available here") == 1, "teams inbound: an emoji on the card still acts");
        // A new post opens no session: its words would be the first prompt.
        const std::wstring post = rig.channel->UserPosts(kOwner, L"<p>build the importer</p>");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(post, noSession) == 1 && rig.channel->RepliesHolding(post, kNoWindowAnswer) == 0, "teams inbound: a new post is answered, and no step starts");
        rig.PollAndSend();
        CHECK(rig.channel->Replies(post).size() == 1, "teams inbound: once");
        const std::wstring older = rig.channel->UserPosts(kOwner, L"<p>refactor the parser</p>", rig.channel->Clock() - 2 * 3'600'000);
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(older, noSession) == 1 && rig.channel->RepliesHolding(older, L"This post was written") == 0,
              "teams inbound: an old post is answered the same way, and not offered");
        CHECK(rig.PromptsFromTeams().empty(), "teams inbound: none of it reached the session");
        // Switched back to everything: the owner's next reply is a prompt again.
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::All);
        rig.OwnerReplies(L"now run the tests");
        rig.PollAndSend();
        const auto prompts = rig.PromptsFromTeams();
        CHECK(prompts.size() == 1 && prompts[0] == L"now run the tests", "teams inbound: with all, the owner's reply is a prompt again");
    }

    /// <summary>15b. `teamsInbound: none`: the channel is not read at all, and the mirror still posts (TEAMS_CHANNEL.md §15.6).</summary>
    void TestInboundNone()
    {
        Rig rig;
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::None);
        const size_t reads = rig.channel->Calls(L"GET", L"");
        rig.OwnerReplies(L"fix the build");
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiEsc);
        CHECK(!Peer::Poll(*rig.service) && rig.channel->Calls(L"GET", L"") == reads, "teams inbound: with none, the channel is not read");
        CHECK(Peer::Drain(*rig.service) == 0 && rig.PromptsFromTeams().empty() && rig.OwnerEmojiOn(rig.root, T::kEmojiEsc), "teams inbound: nothing the owner does in Teams acts");
        Peer::PostReply(*rig.service, kSession, L"<b>\U0001F916 Claude</b><br>done");
        CHECK(Peer::Drain(*rig.service) == 1, "teams inbound: the mirror still posts");
    }

    /// <summary>16. A lost reader, and a lost editor, are told under the legend: once, after a grace, and their end once (TEAMS_CHANNEL.md §15.10).</summary>
    void TestLostCapabilityIsTold()
    {
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        Install a{ channel, L"PC-A" };
        Peer::SetClientId(*a.service, L"11111111-2222-3333-4444-555555555555"); // an app is configured: this install is expected to read
        a.Round();
        a.Round();
        a.Round();
        const std::wstring legend = Peer::State(*a.service).legendId;
        CHECK(a.Where() == T::Hold::Working && !legend.empty() && Peer::State(*a.service).couldRead && Peer::State(*a.service).couldEdit,
              "teams notices: a working install remembers that it could read and edit here");

        // The reader is lost (the app's sign-in was refused): after the grace, one notice under the legend, with an @mention.
        Peer::SetRouting(*a.service, L"the app", L"the app", L"", L"the app");
        a.Tick();
        CHECK(a.Send() == 0, "teams notices: a loss that just began is not told (a token's renewal looks the same)");
        a.Tick(T::kCapabilityLossGraceMs);
        CHECK(a.Send() == 1 && channel->RepliesHolding(legend, L"cannot read your replies") == 1, "teams notices: after its grace the lost reader is told under the legend");
        const auto notices = channel->Replies(legend);
        CHECK(!notices.empty() && notices.back().html.find(L"<at id=\"0\">") != std::wstring::npos, "teams notices: it @mentions the owner, so Teams notifies them");
        a.Tick();
        a.Tick(T::kCapabilityLossGraceMs);
        CHECK(a.Send() == 0 && Peer::State(*a.service).toldReadLost, "teams notices: the loss is told once");

        // The reader is back: told once.
        Peer::SetRouting(*a.service, L"the app", L"the app", L"the app", L"the app");
        a.Tick();
        CHECK(a.Send() == 1 && channel->RepliesHolding(legend, L"reads your replies again") == 1 && !Peer::State(*a.service).toldReadLost, "teams notices: its end is told once");
        a.Tick();
        CHECK(a.Send() == 0, "teams notices: and not again");

        // The editor: its notices are for an install with the Azure CLI switched on, and carry no @mention.
        Peer::SetRouting(*a.service, L"the app", L"", L"the app", L"the app");
        const int64_t t0 = a.tickMs + 1'000;
        Peer::CapabilityStep(*a.service, t0, true);
        CHECK(a.Send() == 0, "teams notices: a lost editor waits out its grace too");
        Peer::CapabilityStep(*a.service, t0 + T::kCapabilityLossGraceMs, true);
        CHECK(a.Send() == 1 && channel->RepliesHolding(legend, L"cannot edit its posts") == 1, "teams notices: then it is told once");
        const auto afterEdit = channel->Replies(legend);
        CHECK(!afterEdit.empty() && afterEdit.back().html.find(L"<at id=") == std::wstring::npos, "teams notices: without an @mention (the cards only stay as they are)");
        Peer::CapabilityStep(*a.service, t0 + 2 * T::kCapabilityLossGraceMs, true);
        CHECK(a.Send() == 0, "teams notices: and not again");
        Peer::SetRouting(*a.service, L"the app", L"the app", L"the app", L"the app");
        Peer::CapabilityStep(*a.service, t0 + 2 * T::kCapabilityLossGraceMs + 1'000, true);
        CHECK(a.Send() == 1 && channel->RepliesHolding(legend, L"edits its cards again") == 1, "teams notices: and its end once");
    }

    /// <summary>
    /// One working service on one stand-in channel with SEVERAL sessions, each with its thread (a signed card as its root):
    /// what a fleet looks like to the poll. The first sync's reads are done when it is built.
    /// </summary>
    struct FleetRig
    {
        /// <summary>The fleet: `count` live, started sessions.</summary>
        std::shared_ptr<SessionRegistry> registry{ std::make_shared<SessionRegistry>() };
        /// <summary>The stand-in channel.</summary>
        std::shared_ptr<T::FakeChannel> channel;
        /// <summary>The service (never started: the peer runs its steps).</summary>
        std::shared_ptr<T::TeamsService> service;
        /// <summary>The sessions' ids, in the order their threads were made.</summary>
        std::vector<std::wstring> sessions;
        /// <summary>Each session's thread root, in the same order.</summary>
        std::vector<std::wstring> roots;

        /// <summary>Builds the rig.</summary>
        /// <param name="count">How many sessions (at most 99: the ids take two digits).</param>
        /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
        explicit FleetRig(size_t count)
        {
            channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            service = std::make_shared<T::TeamsService>(registry, nullptr, L"C:\\am-teams-harness-fleet", Msg::ServiceHooks{});
            T::Owner owner;
            owner.id = kOwner;
            owner.name = L"Test Owner";
            Peer::Arm(*service, channel, kTeam, kChannel, owner);
            for (size_t k = 0; k < count; ++k)
            {
                const std::wstring id = L"22222222-aaaa-bbbb-cccc-0000000000" + std::wstring{ k < 10 ? L"0" : L"" } + std::to_wstring(k);
                SessionInfo s = MakeSession(id, SessionState::WaitingForInput);
                s.live = true;
                s.started = true;
                registry->Upsert(s);
                const std::wstring root = channel->UserPosts(kOwner, L"\u2699\uFE0F <b>card " + std::to_wstring(k) + L"</b>");
                Peer::AddThread(*service, id, root);
                sessions.push_back(id);
                roots.push_back(root);
            }
            // The first sync lists every root. A poll reads eight threads, so a fleet's first reads take several polls.
            for (int poll = 0; poll < 20 && (poll == 0 || Peer::WaitingReads(*service) > 0); ++poll)
            {
                Peer::Poll(*service);
            }
        }

        /// <summary>How many replies a session's thread has in its memory (0 = its thread was not read since they came).</summary>
        /// <param name="k">The session's index.</param>
        /// <returns>The count.</returns>
        /// <exception cref="std::bad_alloc">If the state cannot be copied.</exception>
        size_t Seen(size_t k) const
        {
            const T::ChannelState state = Peer::State(*service);
            const auto it = state.threads.find(sessions[k]);
            return it == state.threads.end() ? 0 : it->second.seen.size();
        }
    };

    /// <summary>17. A poll reads at most eight threads; the others wait for the next poll (TEAMS_CHANNEL.md §15.7).</summary>
    void TestPollBudget()
    {
        FleetRig fleet{ 10 };
        CHECK(Peer::WaitingReads(*fleet.service) == 0, "teams poll: a fleet's first reads are done after a few polls");
        // Every thread changes between two polls: a post of the mirror's in each.
        for (const std::wstring& root : fleet.roots)
        {
            fleet.channel->UserReplies(root, kOwner, L"\U0001F916 <b>Claude</b><br>done");
        }
        const size_t before = fleet.channel->Calls(L"GET", L"/replies?");
        Peer::Poll(*fleet.service);
        CHECK(fleet.channel->Calls(L"GET", L"/replies?") - before == T::kThreadReadsPerPoll && Peer::WaitingReads(*fleet.service) == 2,
              "teams poll: one poll reads eight of ten changed threads, and two wait");
        CHECK(fleet.Seen(0) == 1 && fleet.Seen(7) == 1 && fleet.Seen(8) == 0 && fleet.Seen(9) == 0, "teams poll: in the order the changes came");
        Peer::Poll(*fleet.service);
        CHECK(fleet.channel->Calls(L"GET", L"/replies?") - before == 10 && Peer::WaitingReads(*fleet.service) == 0, "teams poll: the next poll reads the two that waited");
        CHECK(fleet.Seen(8) == 1 && fleet.Seen(9) == 1, "teams poll: nothing of them was lost");
    }

    /// <summary>18. A thread with an open watch, then a thread that is active, are read before the quiet ones (TEAMS_CHANNEL.md §15.7).</summary>
    void TestPollOrder()
    {
        FleetRig fleet{ 10 };
        // Eight quiet threads change first.
        for (size_t k = 0; k < 8; ++k)
        {
            fleet.channel->UserReplies(fleet.roots[k], kOwner, L"\U0001F916 <b>Claude</b><br>step");
        }
        // Then a thread that something is watched in (the owner's answer is expected there)...
        const std::wstring watchedRoot = fleet.roots[8];
        const std::wstring watchedSession = fleet.sessions[8];
        const std::wstring confirm = fleet.channel->UserReplies(watchedRoot, kOwner, L"\u2699\uFE0F Park it? React to confirm.");
        Peer::EditState(*fleet.service, [&](T::ChannelState& st) {
            T::Watched w;
            w.messageId = confirm;
            w.rootId = watchedRoot;
            w.kind = T::MessageKind::Confirm;
            w.sessionId = watchedSession;
            st.watched.push_back(w);
        });
        // ...and last a thread that just got an alert (the end of a turn): the owner is likely to answer there.
        Peer::PostAlert(*fleet.service, fleet.sessions[9], L"<b>\U0001F916 Claude</b><br>All done. Shall I open the pull request?");
        CHECK(Peer::Drain(*fleet.service) == 1 && Peer::LastAlertMs(*fleet.service) > 0, "teams poll: an alert is posted, and it is a trigger of the pace");

        Peer::Poll(*fleet.service);
        CHECK(fleet.Seen(8) == 1 && fleet.Seen(9) == 1, "teams poll: the watched thread and the alerted thread are read in the first poll, although they changed last");
        CHECK(fleet.Seen(5) == 1 && fleet.Seen(6) == 0 && fleet.Seen(7) == 0 && Peer::WaitingReads(*fleet.service) == 2, "teams poll: two quiet threads wait for the next poll");
        Peer::Poll(*fleet.service);
        CHECK(fleet.Seen(6) == 1 && fleet.Seen(7) == 1 && Peer::WaitingReads(*fleet.service) == 0, "teams poll: and are read then");
    }

    /// <summary>19. A thread that changed and shows nothing new is read once more, 5 s later (TEAMS_CHANNEL.md §15.8).</summary>
    void TestSecondRead()
    {
        // Graph reports a thread as changed a moment before it lists the reply.
        {
            Rig rig;
            const std::wstring early = rig.OwnerReplies(L"listed a moment later");
            rig.channel->HideFromListing(early);
            rig.PollAndSend();
            CHECK(rig.PromptsFromTeams().empty() && Peer::WaitingSecondReads(*rig.service) == 1, "teams second read: a thread that changed and shows nothing new is read once more");
            rig.channel->Reveal(early);
            const size_t reads = rig.channel->Calls(L"GET", L"/replies?");
            rig.PollAndSend();
            CHECK(rig.channel->Calls(L"GET", L"/replies?") == reads && rig.PromptsFromTeams().empty(), "teams second read: not before its time");
            Peer::MakeReadsDue(*rig.service);
            rig.PollAndSend();
            const auto prompts = rig.PromptsFromTeams();
            CHECK(prompts.size() == 1 && prompts[0] == L"listed a moment later", "teams second read: it takes the reply that was listed late");
            CHECK(Peer::WaitingSecondReads(*rig.service) == 0, "teams second read: and plans no third");
        }
        // A second read that finds nothing plans no third.
        {
            Rig rig;
            const std::wstring never = rig.OwnerReplies(L"never listed");
            rig.channel->HideFromListing(never);
            rig.PollAndSend();
            Peer::MakeReadsDue(*rig.service);
            rig.PollAndSend();
            CHECK(Peer::WaitingReads(*rig.service) == 0 && rig.PromptsFromTeams().empty(), "teams second read: one more read per change, never a chain");
        }
        // A write of Agentmaster's own explains the change: no second read.
        {
            Rig rig;
            Peer::PostReply(*rig.service, kSession, L"<b>\U0001F916 Claude</b><br>done");
            CHECK(Peer::Drain(*rig.service) == 1, "teams second read: the mirror posts a reply");
            const auto posted = rig.channel->Replies(rig.root);
            rig.channel->HideFromListing(posted.empty() ? std::wstring{} : posted[0].id); // the read then shows nothing new
            rig.PollAndSend();
            CHECK(Peer::WaitingReads(*rig.service) == 0, "teams second read: a thread listed for Agentmaster's own write is not read a second time");
            // The same listing with no write to explain it (that write ended before the poll before): a second read.
            Peer::AgeThreadWrites(*rig.service, 60'000);
            const std::wstring late = rig.OwnerReplies(L"hidden too");
            rig.channel->HideFromListing(late);
            rig.PollAndSend();
            CHECK(Peer::WaitingSecondReads(*rig.service) == 1, "teams second read: an older write explains nothing");
        }
        // The first sync lists every thread, and reports no change: no second read.
        {
            Rig rig;
            CHECK(Peer::WaitingReads(*rig.service) == 0, "teams second read: a read of the whole channel plans none");
            rig.Restart();
            rig.PollAndSend();
            CHECK(Peer::WaitingReads(*rig.service) == 0, "teams second read: nor the read after a lost link");
        }
    }

    /// <summary>20. A thread whose read failed is read again at the next poll (TEAMS_CHANNEL.md §15.8).</summary>
    void TestFailedReadIsRetried()
    {
        Rig rig;
        rig.OwnerReplies(L"read me after the failure");
        rig.channel->FailAfter(1, 1, 503); // the delta is answered; the thread's read is not
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().empty() && Peer::WaitingReads(*rig.service) == 1, "teams retry: a thread whose read failed waits for the next poll");
        rig.PollAndSend();
        const auto prompts = rig.PromptsFromTeams();
        CHECK(prompts.size() == 1 && prompts[0] == L"read me after the failure", "teams retry: it is read then, with no new change of the thread");
        // A thread that can never be read is given up after a few polls.
        Rig stuck;
        stuck.OwnerReplies(L"unreadable");
        for (int poll = 0; poll < T::kThreadReadMaxFailures + 2; ++poll)
        {
            stuck.channel->FailAfter(1, 1, 503);
            Peer::Poll(*stuck.service);
        }
        CHECK(Peer::WaitingReads(*stuck.service) == 0 && stuck.PromptsFromTeams().empty(), "teams retry: after five failed reads the thread waits for its next change");
    }

    /// <summary>21. A watched reply among a thread's newest replies costs no request of its own (TEAMS_CHANNEL.md §15.8).</summary>
    void TestWatchedReplyFromThePage()
    {
        Rig rig;
        rig.OwnerReplies(L"deploy it", 11 * 60'000); // old when it is read: offered, and the offer is watched
        rig.PollAndSend();
        const std::wstring offer = rig.ReplyHolding(rig.root, L"Written 11 min ago");
        rig.PollAndSend();
        rig.channel->UserReacts(offer, kOwner, T::kEmojiYes);
        const size_t single = rig.channel->Calls(L"GET", L"/replies/"); // the reads of ONE reply by its id
        rig.PollAndSend();
        const auto prompts = rig.PromptsFromTeams();
        CHECK(!offer.empty() && prompts.size() == 1 && prompts[0] == L"deploy it", "teams watched: the owner's yes on the offer sends it");
        CHECK(rig.channel->Calls(L"GET", L"/replies/") == single && single == 0, "teams watched: the offer's emoji came with the thread's page: no request of its own");
    }

    /// <summary>22. The pace's triggers: an alert Agentmaster posts, and the owner's own action (TEAMS_CHANNEL.md §15.7).</summary>
    void TestPaceTriggers()
    {
        Rig rig;
        CHECK(Peer::LastAlertMs(*rig.service) == 0 && Peer::LastOwnerActionMs(*rig.service) == 0, "teams pace: a start has no alert and no action of the owner's yet");
        // What is NOT a trigger: a post of the mirror's that alerts nobody, another user's reply, an emoji with no meaning.
        Peer::PostReply(*rig.service, kSession, L"<b>\U0001F916 Claude</b><br>a remark");
        Peer::Drain(*rig.service);
        rig.channel->UserReplies(rig.root, L"someone-else", L"<p>hello</p>");
        rig.channel->UserReacts(rig.root, kOwner, L"\U0001F44D");
        rig.PollAndSend();
        CHECK(Peer::LastAlertMs(*rig.service) == 0 && Peer::LastOwnerActionMs(*rig.service) == 0, "teams pace: a silent post, another user's reply and a thumb are no triggers");
        // An alert is one.
        Peer::PostAlert(*rig.service, kSession, L"<b>\U0001F916 Claude</b><br>Done. Shall I go on?");
        CHECK(Peer::LastAlertMs(*rig.service) > 0, "teams pace: an alert is a trigger");
        Peer::Drain(*rig.service);
        // The owner's reply is one.
        rig.OwnerReplies(L"yes, go on");
        rig.PollAndSend();
        CHECK(Peer::LastOwnerActionMs(*rig.service) > 0, "teams pace: the owner's reply is a trigger");
    }

    /// <summary>23. The status emoji on the owner's reply: the eyes only for a prompt that has waited (TEAMS_CHANNEL.md §15.10).</summary>
    void TestStatusEmoji()
    {
        // The prompt's turn starts, then ends: what the scheduler and the hooks do to the queue entry and the session.
        const auto turnRuns = [](Rig& rig) {
            rig.registry->Update(kSession, [](SessionInfo& s) {
                for (QueuedPrompt& q : s.queue)
                {
                    q.status = PromptStatus::Sent;
                    q.echoed = true;
                }
                s.state = SessionState::Running;
            });
        };
        const auto turnEnds = [](Rig& rig) { rig.registry->Update(kSession, [](SessionInfo& s) { s.state = SessionState::WaitingForInput; }); };
        // A prompt that goes at once: its first emoji is the working one, and its whole follow costs three calls.
        {
            Rig rig;
            const std::wstring reply = rig.OwnerReplies(L"fix the build");
            CHECK(rig.PollAndSend() == 0 && Peer::Follows(*rig.service) == 1, "teams status: a queued prompt is followed, and nothing is put on the reply yet");
            const int64_t t0 = T::TeamsNowMs();
            Peer::TrackStep(*rig.service, t0 + 2'000);
            CHECK(Peer::Drain(*rig.service) == 0 && !rig.OwnerEmojiOn(reply, T::kEmojiSeen), "teams status: no eyes in a prompt's first 5 s");
            turnRuns(rig);
            Peer::TrackStep(*rig.service, t0 + 3'000);
            CHECK(Peer::Drain(*rig.service) == 1 && rig.OwnerEmojiOn(reply, T::kEmojiWorking), "teams status: its turn runs: the first emoji is the working one");
            turnEnds(rig);
            Peer::TrackStep(*rig.service, t0 + 60'000);
            CHECK(Peer::Drain(*rig.service) == 2 && rig.OwnerEmojiOn(reply, T::kEmojiDone) && !rig.OwnerEmojiOn(reply, T::kEmojiWorking),
                  "teams status: its turn ended: done takes the working emoji's place");
            CHECK(rig.channel->Calls(L"POST", L"Reaction") == 3 && Peer::Follows(*rig.service) == 0, "teams status: a prompt that goes at once costs three calls, and its follow ends");
        }
        // A prompt that waits: the eyes after 5 s, then the same follow — five calls.
        {
            Rig rig;
            const std::wstring reply = rig.OwnerReplies(L"and then deploy it");
            rig.PollAndSend();
            const int64_t t0 = T::TeamsNowMs();
            Peer::TrackStep(*rig.service, t0 + T::kPromptSeenAfterMs + 1'000);
            CHECK(Peer::Drain(*rig.service) == 1 && rig.OwnerEmojiOn(reply, T::kEmojiSeen), "teams status: a prompt that has waited longer than 5 s gets the eyes");
            Peer::TrackStep(*rig.service, t0 + 20'000);
            CHECK(Peer::Drain(*rig.service) == 0, "teams status: once");
            turnRuns(rig);
            Peer::TrackStep(*rig.service, t0 + 30'000);
            CHECK(Peer::Drain(*rig.service) == 2 && rig.OwnerEmojiOn(reply, T::kEmojiWorking) && !rig.OwnerEmojiOn(reply, T::kEmojiSeen),
                  "teams status: when its turn runs, working takes the eyes' place");
            turnEnds(rig);
            Peer::TrackStep(*rig.service, t0 + 90'000);
            Peer::Drain(*rig.service);
            CHECK(rig.OwnerEmojiOn(reply, T::kEmojiDone) && rig.channel->Calls(L"POST", L"Reaction") == 5, "teams status: a prompt that waited costs five calls");
        }
    }

    /// <summary>
    /// A session record for the card's tests, made by hand (no registry): open, started, at rest, with NO time stamp —
    /// so its card has no "since" word, and nothing in the test depends on the day or on a clock.
    /// </summary>
    /// <param name="id">The session's id (its thread must exist in the service).</param>
    /// <returns>The record.</returns>
    /// <exception cref="std::bad_alloc">If the record cannot be allocated.</exception>
    SessionInfo CardSession(const std::wstring& id)
    {
        SessionInfo s = MakeSession(id, SessionState::WaitingForInput);
        s.live = true;
        s.started = true;
        return s;
    }

    /// <summary>24. A card edit must be worth its call (TEAMS_CHANNEL.md §15.10).</summary>
    void TestCardRules()
    {
        const int64_t kMinute = 60'000;
        // The clock a card's step is given: the PC's, moved on. A card's last edit is stamped with the PC's clock when
        // its answer comes, so "ten seconds after the last edit" is the PC's clock plus ten seconds at least.
        const auto later = [](int64_t laterMs) { return T::TeamsNowMs() + laterMs; };
        {
            Rig rig;
            const auto edits = [&rig] { return rig.channel->Calls(L"PATCH", L""); };
            const auto row = [&rig] { return Peer::State(*rig.service).threads.at(kSession); };
            Peer::SetStartedMs(*rig.service, T::TeamsNowMs() - 10 * kMinute); // a run that is ten minutes old: the slow lane is open
            SessionInfo s = CardSession(kSession);

            // The first card of a thread whose row knows no card yet: one edit, and the row records what Graph took.
            CHECK(!Peer::CardStep(*rig.service, s, later(0)) && Peer::Drain(*rig.service) == 1 && edits() == 1, "teams card: a card the row does not know is written");
            const T::Thread first = row();
            const auto shown = rig.channel->Get(rig.root);
            CHECK(first.cardHash != 0 && first.cardFactsHash != 0 && !first.stateLine.empty() && shown && shown->subject == first.stateLine,
                  "teams card: the row records the card Graph took: its text, its facts, its state line");
            CHECK(Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Queued(*rig.service) == 0, "teams card: a card that says what the session says costs nothing");

            // The scanner reads the transcript: the model, the effort and the context size arrive. No fact changed, so the
            // card goes by the slow lane — and the row remembers the three.
            s.currentModel = L"claude-opus-5-5";
            s.effort = L"max";
            s.contextTokens = 182'000;
            Peer::CardStep(*rig.service, s, later(20'000));
            CHECK(Peer::Drain(*rig.service) == 1 && edits() == 2, "teams card: the place facts that arrive are drawn by one slow edit");
            CHECK(row().cardModel == L"opus-5-5" && row().cardEffort == L"max" && row().cardContextK == 182 && row().cardFactsHash == first.cardFactsHash,
                  "teams card: the row remembers the model, the effort and the size; the facts are the same");

            // A START: the run forgets everything, and the session's record comes back without its three transient facts.
            Peer::ForgetRun(*rig.service);
            const SessionInfo restarted = CardSession(kSession);
            CHECK(Peer::CardStep(*rig.service, restarted, later(20'000)) && Peer::Queued(*rig.service) == 0 && edits() == 2,
                  "teams card: a start edits no card: what the restart lost is taken from the card's own row");
            const auto afterStart = rig.channel->Get(rig.root);
            CHECK(afterStart && afterStart->html.find(L"opus-5-5") != std::wstring::npos && afterStart->html.find(L"182K") != std::wstring::npos,
                  "teams card: the card in the channel still shows them");

            // A changed fact is one edit; a second change inside the card's 10 s waits and merges.
            s.state = SessionState::Running;
            CHECK(!Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Drain(*rig.service) == 1 && edits() == 3, "teams card: a state change is edited");
            s.state = SessionState::WaitingForInput;
            CHECK(!Peer::CardStep(*rig.service, s, later(5'000)) && Peer::Queued(*rig.service) == 0, "teams card: a change 5 s after the last edit waits");
            CHECK(!Peer::CardStep(*rig.service, s, later(11'000)) && Peer::Drain(*rig.service) == 1 && edits() == 4, "teams card: and is one edit when the card's 10 s have passed");

            // The context size of a working session ticks: no call until it moved 25K.
            s.state = SessionState::Running;
            Peer::CardStep(*rig.service, s, later(20'000));
            CHECK(Peer::Drain(*rig.service) == 1 && edits() == 5, "teams card: the session runs again (a fact)");
            s.contextTokens = 190'000;
            CHECK(Peer::CardStep(*rig.service, s, later(40'000)) && Peer::Queued(*rig.service) == 0, "teams card: a context size that ticks while the session works costs no call");
            s.contextTokens = 207'000;
            CHECK(!Peer::CardStep(*rig.service, s, later(60'000)) && Peer::Drain(*rig.service) == 1 && edits() == 6 && row().cardContextK == 207,
                  "teams card: 25K further the card shows the new size");
            // At rest the exact size is shown, once the number has stood still for 30 s.
            s.state = SessionState::WaitingForInput;
            s.contextTokens = 215'000;
            Peer::CardStep(*rig.service, s, later(20'000));
            CHECK(Peer::Drain(*rig.service) == 1 && edits() == 7 && row().cardContextK == 215, "teams card: a state change brings the size of that moment along");
            s.contextTokens = 219'000;
            const int64_t moved = later(40'000);
            CHECK(Peer::CardStep(*rig.service, s, moved) && Peer::Queued(*rig.service) == 0, "teams card: a size that just moved waits, at rest too");
            CHECK(!Peer::CardStep(*rig.service, s, moved + Msg::kCardContextSettleMs) && Peer::Drain(*rig.service) == 1 && edits() == 8 && row().cardContextK == 219,
                  "teams card: after 30 s of standing still a session at rest gets its exact size");
        }
        // A queued edit whose card is no longer wanted is taken out of the outbox again: no call (§15.11).
        {
            Rig rig;
            SessionInfo s = CardSession(kSession);
            Peer::CardStep(*rig.service, s, later(0));
            CHECK(Peer::Drain(*rig.service) == 1, "teams card: the card shows the session at rest");
            s.state = SessionState::Running;
            CHECK(!Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Queued(*rig.service) == 1, "teams card: a state change queues an edit");
            s.state = SessionState::WaitingForInput; // back before the edit went out
            CHECK(Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Queued(*rig.service) == 0 && rig.channel->Calls(L"PATCH", L"") == 1,
                  "teams card: the session is back at what the card shows: the queued edit is taken back, and no call is made");
            s.state = SessionState::Running;
            CHECK(!Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Drain(*rig.service) == 1 && rig.channel->Calls(L"PATCH", L"") == 2,
                  "teams card: a later change is edited as usual");
        }
        // The same facts drawn differently go one card at a time across the channel, and not in a run's first minutes.
        {
            FleetRig fleet{ 2 };
            const auto edits = [&fleet] { return fleet.channel->Calls(L"PATCH", L""); };
            const auto wakeOn = [&fleet](size_t k) {
                const auto root = fleet.channel->Get(fleet.roots[k]);
                return root && root->html.find(T::kEmojiWake) != std::wstring::npos;
            };
            SessionInfo a = CardSession(fleet.sessions[0]);
            SessionInfo b = CardSession(fleet.sessions[1]);
            Peer::CardStep(*fleet.service, a, later(0));
            Peer::CardStep(*fleet.service, b, later(0));
            CHECK(Peer::Drain(*fleet.service) == 2 && edits() == 2 && !wakeOn(0) && !wakeOn(1), "teams card: two open tabs' cards are written");
            // Both tabs are parked: the state is the same, only the card's own legend line differs (a parked tab is woken).
            a.started = false;
            b.started = false;
            CHECK(Peer::CardStep(*fleet.service, a, later(20'000)) && Peer::Queued(*fleet.service) == 0, "teams card: no drawing-only edit in a run's first minutes");
            Peer::SetStartedMs(*fleet.service, T::TeamsNowMs() - 10 * kMinute);
            const int64_t t = later(20'000);
            Peer::CardStep(*fleet.service, a, t);
            Peer::CardStep(*fleet.service, b, t);
            CHECK(Peer::Drain(*fleet.service) == 1 && edits() == 3 && wakeOn(0) && !wakeOn(1), "teams card: of two cards that are only drawn differently, one goes");
            CHECK(Peer::CardStep(*fleet.service, b, t + T::kCardSlowEditGapMs - 1'000) && Peer::Queued(*fleet.service) == 0, "teams card: the next one not inside 10 s");
            Peer::CardStep(*fleet.service, b, t + T::kCardSlowEditGapMs);
            CHECK(Peer::Drain(*fleet.service) == 1 && edits() == 4 && wakeOn(1), "teams card: and then it goes");
        }
        // No source can edit: the state line is told in a reply, once — and not again after a restart.
        {
            Rig rig;
            SessionInfo s = CardSession(kSession);
            CHECK(Peer::CardStep(*rig.service, s, later(0), false) && Peer::Drain(*rig.service) == 1 && rig.channel->Replies(rig.root).size() == 1,
                  "teams card: with no editor the state line is told in a reply");
            CHECK(!Peer::State(*rig.service).threads.at(kSession).stateLine.empty() && rig.channel->Calls(L"PATCH", L"") == 0, "teams card: the row keeps the line told; nothing is edited");
            CHECK(Peer::CardStep(*rig.service, s, later(20'000), false) && Peer::Queued(*rig.service) == 0, "teams card: the same line is not told again");
            Peer::ForgetRun(*rig.service);
            CHECK(Peer::CardStep(*rig.service, s, later(20'000), false) && Peer::Queued(*rig.service) == 0, "teams card: nor after a restart");
            s.state = SessionState::Running;
            Peer::CardStep(*rig.service, s, later(20'000), false);
            CHECK(Peer::Drain(*rig.service) == 1 && rig.channel->Replies(rig.root).size() == 2, "teams card: a new state line is one more reply");
        }
    }

    /// <summary>25. A closed session's thread, and the start-up hold (TEAMS_CHANNEL.md §15.10).</summary>
    void TestClosedThreads()
    {
        // What the hosting windows say (ServiceHooks): declared before the rig, whose service calls them.
        size_t restoring = 0;
        bool held = false;
        Msg::ServiceHooks hooks;
        hooks.windowsRestoring = [&restoring] { return restoring; };
        hooks.sessionHeld = [&held](const std::wstring&) { return held; };
        Rig rig{ 0, hooks };
        // The session's turn stamps are fixed, so the card's "since" does not move when the test flips the record; and
        // the thread's transcript is a file that does not exist ("nothing to mirror"), so no step looks into the
        // machine's Claude Code folders.
        const int64_t base = T::TeamsNowMs();
        rig.registry->Update(kSession, [base](SessionInfo& s) {
            s.turnStartUnixMs = base - 120'000;
            s.turnEndUnixMs = base - 60'000;
        });
        Peer::EditState(*rig.service, [](T::ChannelState& st) { st.threads[kSession].transcriptPath = L"C:\\am-teams-harness-profile\\no-such-transcript.jsonl"; });
        int64_t tick = base;
        // One pass of the threads' step, 11 s after the one before, and the writes it queued.
        const auto step = [&rig, &tick] {
            tick += 11'000;
            Peer::ThreadsStep(*rig.service, tick);
            return Peer::Drain(*rig.service);
        };
        const auto edits = [&rig] { return rig.channel->Calls(L"PATCH", L""); };
        const auto closedMark = [&rig] { return Peer::State(*rig.service).threads.at(kSession).closedShownMs; };
        const auto saysClosed = [&rig] {
            const auto root = rig.channel->Get(rig.root);
            return root && root->html.find(L"closed") != std::wstring::npos;
        };
        const auto setOpen = [&rig](bool isOpen) { rig.registry->Update(kSession, [isOpen](SessionInfo& s) { s.live = isOpen; }); };

        CHECK(step() == 1 && edits() == 1 && !saysClosed(), "teams closed: an open session's card is written");
        CHECK(step() == 0, "teams closed: and not again while nothing changes");

        // A START: every session reads "not open" until its window has re-homed its tabs.
        Peer::ForgetRun(*rig.service);
        setOpen(false);
        CHECK(step() == 0 && edits() == 1 && closedMark() == 0, "teams closed: inside the start-up hold a session that is not open is not closed: no card is edited");
        setOpen(true);
        CHECK(step() == 0 && edits() == 1, "teams closed: when its tab is back, the card says what it said: a start edits no card");

        // The owner closes the tab: one edit, the thread is finished, and it costs nothing from then on.
        setOpen(false);
        CHECK(step() == 1 && edits() == 2 && saysClosed(), "teams closed: a session that was open in this run and left is closed: one edit");
        CHECK(step() == 0 && closedMark() > 0, "teams closed: the next pass finishes the thread, and its row says so");
        rig.registry->Update(kSession, [](SessionInfo& s) { s.title = L"renamed meanwhile"; }); // (a title without the word the card's state line is looked for by)
        CHECK(step() == 0 && step() == 0 && edits() == 2, "teams closed: a finished thread is not visited again, whatever its session's record says");

        // Open again: followed again.
        setOpen(true);
        CHECK(step() == 1 && edits() == 3 && closedMark() == 0 && !saysClosed(), "teams closed: a session opened again is followed again, and its card says open");

        // A session that does not come back after a start is closed when the hold ends — not while a window still restores
        // its tabs, and not while a window holds the tab it could not make.
        Peer::ForgetRun(*rig.service);
        setOpen(false);
        Peer::SetStartedMs(*rig.service, tick - T::kStartupCloseHoldMinMs);
        restoring = 1;
        CHECK(step() == 0 && edits() == 3, "teams closed: while a window still restores its tabs nothing is closed");
        restoring = 0;
        held = true;
        CHECK(step() == 0 && edits() == 3, "teams closed: a session whose window holds its tab is not closed");
        held = false;
        CHECK(step() == 1 && edits() == 4 && saysClosed(), "teams closed: after the hold a session that did not come back is closed");
    }

    /// <summary>27. The tick builds a card again only when one of the card's inputs changed (TEAMS_CHANNEL.md §15.11).</summary>
    void TestSettledCard()
    {
        Rig rig;
        // As in the closed thread's test: fixed turn stamps, and a transcript path that does not exist.
        const int64_t base = T::TeamsNowMs();
        rig.registry->Update(kSession, [base](SessionInfo& s) {
            s.turnStartUnixMs = base - 120'000;
            s.turnEndUnixMs = base - 60'000;
        });
        Peer::EditState(*rig.service, [](T::ChannelState& st) { st.threads[kSession].transcriptPath = L"C:\\am-teams-harness-profile\\no-such-transcript.jsonl"; });
        int64_t tick = base;
        const auto step = [&rig, &tick] {
            tick += 11'000;
            Peer::ThreadsStep(*rig.service, tick);
            return Peer::Drain(*rig.service);
        };
        // No source can edit: the state line is told once, and then the card rests pass after pass.
        Peer::SetRouting(*rig.service, L"the app", L"", L"the app", L"the app");
        CHECK(step() == 1 && rig.channel->Replies(rig.root).size() == 1, "teams tick: with no editor the state line is told");
        CHECK(step() == 0 && step() == 0, "teams tick: and the card rests while nothing changes");
        // A write that changes nothing the card shows: the record is a new object, the card is built again, and says the same.
        rig.registry->Update(kSession, [](SessionInfo& s) { s.lastActivityUnixMs += 1; });
        CHECK(step() == 0 && rig.channel->Replies(rig.root).size() == 1, "teams tick: a write that changes nothing on the card costs no call");
        // An editor comes: the session did not change, and the card is written all the same.
        Peer::SetRouting(*rig.service, L"the app", L"the app", L"the app", L"the app");
        CHECK(step() == 1 && rig.channel->Calls(L"PATCH", L"") == 1, "teams tick: an editor that comes is noticed although the session did not change");
        CHECK(step() == 0 && rig.channel->Calls(L"PATCH", L"") == 1, "teams tick: and then the card rests again");
        // A change of the session is still seen at once.
        rig.registry->Update(kSession, [](SessionInfo& s) { s.title = L"another title"; });
        CHECK(step() == 1 && rig.channel->Calls(L"PATCH", L"") == 2, "teams tick: a change of the session is one edit");
    }

    /// <summary>26. A post whose answer was lost is looked for before it is sent again (TEAMS_CHANNEL.md §15.10).</summary>
    void TestReadBeforeRetry()
    {
        const std::wstring claudeSays = L"<b>\U0001F916 Claude</b><br>All 48 tests pass.";
        // A reply that reached the channel, whose answer never reached the PC: found, not sent again, and committed.
        {
            Rig rig;
            rig.channel->LoseAnswers(1, L"POST", L"/replies");
            Peer::PostReplyCommitting(*rig.service, kSession, claudeSays, 4242);
            CHECK(Peer::Drain(*rig.service) == 2, "teams retry: the post, then the look that found it");
            const auto replies = rig.channel->Replies(rig.root);
            CHECK(replies.size() == 1 && rig.channel->Calls(L"POST", L"/replies") == 1, "teams retry: a post whose answer was lost is not sent a second time");
            const T::ChannelState state = Peer::State(*rig.service);
            CHECK(replies.size() == 1 && state.threads.at(kSession).ownPosts.count(replies[0].id) == 1 && state.threads.at(kSession).transcriptOffset == 4242,
                  "teams retry: it is journaled in its thread's row, and its commit happens as for an answered send");
        }
        // A send that never reached Graph: the look finds nothing, and the post is sent again.
        {
            Rig rig;
            rig.channel->FailNext(1, 0);
            Peer::PostReply(*rig.service, kSession, claudeSays);
            Peer::Drain(*rig.service);
            CHECK(rig.channel->Replies(rig.root).size() == 1 && rig.channel->Calls(L"POST", L"/replies") == 2, "teams retry: a post that is not in the channel is sent again");
        }
        // The same words twice: the first post, whose own answer came, is never taken for the second.
        {
            Rig rig;
            Peer::PostReply(*rig.service, kSession, L"<i>Dropped.</i>");
            CHECK(Peer::Drain(*rig.service) == 1, "teams retry: the first of two equal posts goes out");
            rig.channel->LoseAnswers(1, L"POST", L"/replies");
            Peer::PostReply(*rig.service, kSession, L"<i>Dropped.</i>");
            Peer::Drain(*rig.service);
            CHECK(rig.channel->Replies(rig.root).size() == 2 && rig.channel->Calls(L"POST", L"/replies") == 2,
                  "teams retry: the second one's lost answer is settled by the second message, not by the first");
            // And when the second never reached Graph, the first is not taken for it: it is sent.
            rig.channel->FailNext(1, 0);
            Peer::PostReply(*rig.service, kSession, L"<i>Dropped.</i>");
            Peer::Drain(*rig.service);
            CHECK(rig.channel->Replies(rig.root).size() == 3, "teams retry: a post that is not there is sent, however many alike are");
        }
        // The look itself fails: nothing is sent blind; the look is made again.
        {
            Rig rig;
            rig.channel->LoseAnswers(1, L"POST", L"/replies");
            rig.channel->FailAfter(1, 1, 503); // the post is answered (and lost); the look after it fails once
            Peer::PostReply(*rig.service, kSession, claudeSays);
            CHECK(Peer::Drain(*rig.service) == 3, "teams retry: the post, a look that failed, the look that found it");
            CHECK(rig.channel->Replies(rig.root).size() == 1 && rig.channel->Calls(L"POST", L"/replies") == 1, "teams retry: a failed look sends nothing");
        }
        // An edit is simply sent again: a second one changes nothing, so nothing is read for it.
        {
            Rig rig;
            const SessionInfo s = CardSession(kSession);
            const size_t reads = rig.channel->Calls(L"GET", L"");
            rig.channel->LoseAnswers(1, L"PATCH", L"");
            Peer::CardStep(*rig.service, s, T::TeamsNowMs());
            CHECK(Peer::Drain(*rig.service) == 2 && rig.channel->Calls(L"PATCH", L"") == 2 && rig.channel->Calls(L"GET", L"") == reads,
                  "teams retry: an edit whose answer was lost is sent again, with no look");
        }
        // An install that cannot read cannot look: the post is sent again, as before this rule.
        {
            Rig rig;
            Peer::SetTokenScopes(*rig.service, { L"ChannelMessage.Send" });
            rig.channel->LoseAnswers(1, L"POST", L"/replies");
            Peer::PostReply(*rig.service, kSession, claudeSays);
            Peer::Drain(*rig.service);
            CHECK(rig.channel->Replies(rig.root).size() == 2, "teams retry: with no reader the post is sent again (the one case that can still post twice)");
        }
        // A ROOT post: the legend's answer is lost; it is found among the channel's roots, and no second legend is made.
        {
            const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
            Install a{ channel, L"PC-A" };
            a.Tick();
            a.Send();
            a.Poll(); // the kind is read, the channel is looked through: no legend
            channel->LoseAnswers(1, L"POST", L"/messages");
            a.Tick();
            a.Send();
            const auto legends = channel->RootsWithSubject(std::wstring{ T::kLegendSubject });
            CHECK(legends.size() == 1 && a.Where() == T::Hold::Working && Peer::State(*a.service).legendId == (legends.empty() ? std::wstring{} : legends[0].id),
                  "teams retry: a root post whose answer was lost is found among the channel's roots: one legend, and the install works");
            CHECK(!legends.empty() && channel->Replies(legends[0].id).size() == 1, "teams retry: and its lease hangs under it");
        }
    }

    // ===== M12: the row store, a closed session's 30 days, a lost store's threads found again (TEAMS_CHANNEL.md §15.11) =====

    /// <summary>A scratch folder of this test run, empty (a state store has one writer: each test takes its own).</summary>
    /// <param name="name">The folder's last word.</param>
    /// <returns>The folder's path (it exists).</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    std::wstring ScratchFolder(const wchar_t* name)
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring folder = std::wstring{ tmp } + L"am_teams_" + std::to_wstring(::GetCurrentProcessId()) + L"_" + name;
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ folder }, ec);
        std::filesystem::create_directories(std::filesystem::path{ folder }, ec);
        return folder;
    }

    /// <summary>Removes a scratch folder with what is in it (a failure is left to the temp folder's own cleaning).</summary>
    /// <param name="folder">The folder.</param>
    void RemoveScratchFolder(const std::wstring& folder)
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ folder }, ec);
    }

    /// <summary>Writes bytes to a file, replacing it.</summary>
    /// <param name="path">The file (its folder must exist).</param>
    /// <param name="bytes">The bytes.</param>
    /// <returns>True when every byte was written.</returns>
    bool WriteBytes(const std::wstring& path, const std::string& bytes)
    {
        std::ofstream file(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(file);
    }

    /// <summary>Is there a file in a folder whose name starts with some words (a store that was set aside)?</summary>
    /// <param name="folder">The folder.</param>
    /// <param name="prefix">The start of the name.</param>
    /// <returns>True when there is one.</returns>
    /// <exception cref="std::bad_alloc">If a name cannot be allocated.</exception>
    bool AnyFileStartsWith(const std::wstring& folder, const std::wstring& prefix)
    {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator{ std::filesystem::path{ folder }, ec })
        {
            if (entry.path().filename().wstring().rfind(prefix, 0) == 0)
            {
                return true;
            }
        }
        return false;
    }

    /// <summary>
    /// One service on a stand-in channel with a REAL state store in a scratch folder (TEAMS_CHANNEL.md §15.11): armed as
    /// a working install, then its store opened as the tick thread opens it at a start. No session, no thread: a test
    /// puts into the state what it wants saved.
    /// </summary>
    struct StoreRig
    {
        /// <summary>The fleet (empty).</summary>
        std::shared_ptr<SessionRegistry> registry{ std::make_shared<SessionRegistry>() };
        /// <summary>The service (never started: the peer runs its steps).</summary>
        std::shared_ptr<T::TeamsService> service;
        /// <summary>The store opened, and the state was loaded from it.</summary>
        bool opened{ false };

        /// <summary>Arms a service and opens its store.</summary>
        /// <param name="channel">The stand-in channel.</param>
        /// <param name="dbPath">The store's file.</param>
        /// <param name="channelId">The channel the service is set to (another id than the stored state's is another channel's store).</param>
        /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
        StoreRig(const std::shared_ptr<T::FakeChannel>& channel, const std::wstring& dbPath, const std::wstring& channelId = kChannel)
        {
            service = std::make_shared<T::TeamsService>(registry, nullptr, L"C:\\am-teams-harness-profile", Msg::ServiceHooks{});
            T::Owner owner;
            owner.id = kOwner;
            owner.name = L"Test Owner";
            Peer::Arm(*service, channel, kTeam, channelId, owner);
            opened = Peer::OpenStore(*service, dbPath);
        }
    };

    /// <summary>28. The state is a row store: what a start does with a store it can and cannot use (TEAMS_CHANNEL.md §15.11).</summary>
    void TestStateStore()
    {
        const std::wstring folder = ScratchFolder(L"store");
        const std::wstring leaf = T::ChannelStateDbLeaf(kTeam, kChannel);
        const std::wstring dbPath = folder + L"\\" + leaf;
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        {
            // A first start: the store is made, and the state is this channel's, empty.
            StoreRig a{ channel, dbPath };
            CHECK(a.opened && std::filesystem::exists(std::filesystem::path{ dbPath }) && Peer::Problem(*a.service).empty(), "teams store: a first start makes the store");
            const T::ChannelState fresh = Peer::State(*a.service);
            CHECK(fresh.threads.empty() && fresh.teamId == kTeam && fresh.channelId == kChannel, "teams store: and starts with this channel's empty state");
            Peer::EditState(*a.service, [](T::ChannelState& st) {
                T::Thread t;
                t.sessionId = L"sid-a";
                t.rootId = L"500";
                t.transcriptOffset = 7;
                st.threads[t.sessionId] = t;
                st.legendId = L"400";
                st.deltaLink = L"a link";
            });
            Peer::Save(*a.service);
            CHECK(Peer::StoreRows(*a.service) == 1, "teams store: a save writes the thread as a row of its own");

            // While this service holds the store, another one cannot use it — and does not work without it.
            StoreRig b{ channel, dbPath };
            CHECK(!b.opened && Peer::Problem(*b.service).find(L"read-only") != std::wstring::npos && Peer::State(*b.service).threads.empty(),
                  "teams store: a store that another writer holds is not used, and the status line says why");
            Peer::EditState(*b.service, [](T::ChannelState& st) { st.legendId = L"never saved"; });
            Peer::Save(*b.service); // no store: nothing is written
            Peer::CloseStore(*a.service);
            CHECK(Peer::OpenStore(*b.service, dbPath), "teams store: when the holder closed it, a later try opens it");
            const T::ChannelState loaded = Peer::State(*b.service);
            CHECK(loaded.threads.size() == 1 && loaded.threads.count(L"sid-a") == 1 && loaded.threads.at(L"sid-a").rootId == L"500" &&
                      loaded.threads.at(L"sid-a").transcriptOffset == 7 && loaded.legendId == L"400" && loaded.deltaLink == L"a link",
                  "teams store: the state comes back as it was saved (a service with no store saved nothing over it)");
            Peer::CloseStore(*b.service);
        }
        {
            // A newer build's members — in the head and in a thread's row — outlive this build's saves (PERSISTENCE.md §17).
            std::wstring problem;
            auto direct = Msg::StateDb::Open(dbPath, false, problem);
            std::wstring readProblem;
            auto doc = direct ? direct->Read(readProblem) : std::nullopt;
            CHECK(direct && doc, "teams store: the store can be opened and read directly");
            if (direct && doc)
            {
                doc->Set(L"aNewerBuildsMember", json::Value::MkStr(L"kept"));
                if (json::Value* topics = StateCompat::FindMutable(*doc, L"topics"); topics && !topics->arr.empty())
                {
                    topics->arr[0].Set(L"aNewerBuildsRowMember", json::Value::MkNum(5));
                }
                CHECK(direct->Write(*doc, true).ok, "teams store: a document with members this build does not know is stored");
            }
            direct.reset();
            {
                StoreRig c{ channel, dbPath };
                CHECK(c.opened, "teams store: a store with members of a newer build opens");
                Peer::EditState(*c.service, [](T::ChannelState& st) { st.threads[L"sid-a"].transcriptOffset = 99; });
                Peer::Save(*c.service);
                Peer::CloseStore(*c.service);
            }
            auto after = Msg::StateDb::Open(dbPath, false, problem);
            const auto back = after ? after->Read(readProblem) : std::nullopt;
            const json::Value* topics = back ? back->Find(L"topics") : nullptr;
            CHECK(back && back->StrAt(L"aNewerBuildsMember") == L"kept" && topics && topics->arr.size() == 1 && topics->arr[0].NumAt(L"aNewerBuildsRowMember") == 5 &&
                      topics->arr[0].I64At(L"transcriptOffset") == 99,
                  "teams store: this build's save keeps a newer build's members, in the head and in a row, beside its own change");
        }
        {
            // Another channel's state under this file's name: set aside with its bytes, and a new store is made.
            StoreRig other{ channel, dbPath, L"another-channel" };
            CHECK(other.opened && Peer::State(*other.service).threads.empty() && AnyFileStartsWith(folder, leaf + L".could-not-read-"),
                  "teams store: a store that holds another channel's state is kept aside, and a new one is made");
            Peer::EditState(*other.service, [](T::ChannelState& st) { st.legendId = L"401"; });
            Peer::Save(*other.service);
            Peer::CloseStore(*other.service);
        }
        {
            // A state of a NEWER format: never written over, and a build that cannot save does not work.
            std::wstring problem;
            std::wstring readProblem;
            auto direct = Msg::StateDb::Open(dbPath, false, problem);
            auto doc = direct ? direct->Read(readProblem) : std::nullopt;
            if (direct && doc)
            {
                for (auto& member : doc->members)
                {
                    if (member.first == L"version")
                    {
                        member.second = json::Value::MkNum(T::kChannelStateVersion + 1);
                    }
                }
                direct->Write(*doc, true);
            }
            direct.reset();
            StoreRig newer{ channel, dbPath, L"another-channel" };
            CHECK(!newer.opened && Peer::Problem(*newer.service).find(L"newer format") != std::wstring::npos && std::filesystem::exists(std::filesystem::path{ dbPath }),
                  "teams store: a state of a newer format is left as it is, and the connector does not work on it");
        }
        {
            // A file that is no store at all: set aside, and a new store is made.
            const std::wstring damagedLeaf = L"damaged.db";
            const std::wstring damaged = folder + L"\\" + damagedLeaf;
            CHECK(WriteBytes(damaged, "this is not a database, and it is long enough to be read as a header that is none"), "teams store: a file of other bytes is written");
            StoreRig broken{ channel, damaged };
            CHECK(broken.opened && Peer::State(*broken.service).threads.empty() && AnyFileStartsWith(folder, damagedLeaf + L".could-not-read-"),
                  "teams store: a file that is no store is kept aside with its bytes, and a new store is made");
            Peer::CloseStore(*broken.service);
        }
        RemoveScratchFolder(folder);
    }

    /// <summary>29. A thread's own posts are in the thread's row, and are the reader's fourth test (TEAMS_CHANNEL.md §15.2, §15.11).</summary>
    void TestOwnPostsInTheirRow()
    {
        // The edit of a reply's body as Teams itself might store it: the same message, its sign gone.
        const auto loseTheSign = [](Rig& rig, const std::wstring& replyId) {
            json::Value content = json::Value::MkObj();
            content.Set(L"contentType", json::Value::MkStr(L"html"));
            content.Set(L"content", json::Value::MkStr(L"<p>the words of the post, and no sign before them</p>"));
            json::Value edit = json::Value::MkObj();
            edit.Set(L"body", std::move(content));
            return rig.channel->Call(L"PATCH", T::MessagePath(kTeam, kChannel, rig.root, replyId), L"harness-token", &edit, L"a test's edit").Ok();
        };
        {
            Rig rig;
            Peer::PostReply(*rig.service, kSession, L"<i>Dropped.</i>");
            CHECK(Peer::Drain(*rig.service) == 1, "teams own posts: the reply went out");
            const auto posted = rig.channel->Replies(rig.root);
            CHECK(posted.size() == 1 && Peer::State(*rig.service).threads.at(kSession).ownPosts.count(posted[0].id) == 1,
                  "teams own posts: a post's id is noted in its thread's row when its answer comes");
            // The next read of the thread meets the reply: it is in the thread's memory then, and leaves the list.
            rig.PollAndSend();
            const T::Thread row = Peer::State(*rig.service).threads.at(kSession);
            CHECK(row.ownPosts.empty() && row.seen.size() == 1 && row.seen[0].kind == T::InboundKind::Tool,
                  "teams own posts: the read that met the reply takes it out of the list (the thread's memory has it)");
        }
        {
            // The belt: a reply of Agentmaster's whose sign is gone is still not the owner's, by its id.
            Rig rig;
            Peer::PostReply(*rig.service, kSession, L"<i>Dropped.</i>");
            Peer::Drain(*rig.service);
            const auto posted = rig.channel->Replies(rig.root);
            CHECK(posted.size() == 1 && loseTheSign(rig, posted[0].id), "teams own posts: the reply's sign is gone in the channel");
            rig.Restart(); // the fingerprint of the queued text is this run's: a restart forgets it
            rig.PollAndSend();
            const T::Thread row = Peer::State(*rig.service).threads.at(kSession);
            CHECK(rig.PromptsFromTeams().empty() && row.seen.size() == 1 && row.seen[0].kind == T::InboundKind::Own,
                  "teams own posts: a reply whose id is in its thread's row is Agentmaster's, whatever its text starts with");
        }
        {
            // The same reply with nothing remembered is read as the owner's words: this is what the list is for.
            Rig rig;
            Peer::PostReply(*rig.service, kSession, L"<i>Dropped.</i>");
            Peer::Drain(*rig.service);
            const auto posted = rig.channel->Replies(rig.root);
            CHECK(posted.size() == 1 && loseTheSign(rig, posted[0].id), "teams own posts: the second reply's sign is gone too");
            Peer::EditState(*rig.service, [](T::ChannelState& st) { st.threads[kSession].ownPosts.clear(); });
            rig.Restart();
            rig.PollAndSend();
            CHECK(rig.PromptsFromTeams().size() == 1, "teams own posts: with no sign and no id, a reply reads as the owner's (the sign is the rule, the id its belt)");
        }
    }

    /// <summary>30. A closed session's row leaves the store 30 days after the session was found closed (TEAMS_CHANNEL.md §15.11).</summary>
    void TestClosedRowsLeave()
    {
        Rig rig;
        // Fixed turn stamps (the card's "since" does not move), a tab (a session with one gets a thread), and a transcript
        // that does not exist: no step looks into the machine's Claude Code folders.
        const int64_t base = T::TeamsNowMs();
        rig.registry->Update(kSession, [base](SessionInfo& s) {
            s.turnStartUnixMs = base - 120'000;
            s.turnEndUnixMs = base - 60'000;
            s.tabToken = L"tab-1";
        });
        Peer::EditState(*rig.service, [](T::ChannelState& st) { st.threads[kSession].transcriptPath = L"C:\\am-teams-harness-profile\\no-such-transcript.jsonl"; });
        int64_t tick = base;
        const auto step = [&rig, &tick] {
            tick += 11'000;
            Peer::ThreadsStep(*rig.service, tick);
            return Peer::Drain(*rig.service);
        };
        // The row's close time; -1 when the session has no row.
        const auto closedAt = [&rig] {
            const T::ChannelState state = Peer::State(*rig.service);
            const auto it = state.threads.find(kSession);
            return it == state.threads.end() ? int64_t{ -1 } : it->second.closedAtMs;
        };
        const auto setOpen = [&rig](bool isOpen) { rig.registry->Update(kSession, [isOpen](SessionInfo& s) { s.live = isOpen; }); };

        step();
        CHECK(closedAt() == 0, "teams rows: an open session's row has no close time");
        setOpen(false);
        step();
        const int64_t closed = closedAt();
        CHECK(closed > 0, "teams rows: the row of a session that was found closed carries when");
        step();
        step();
        CHECK(closedAt() == closed, "teams rows: the close time stays while the session stays closed");
        Peer::Housekeeping(*rig.service, closed + T::kClosedThreadKeepMs);
        CHECK(closedAt() == closed, "teams rows: for 30 days the row stays");

        // Open again: the row has no close time, and no time later takes it.
        setOpen(true);
        step();
        CHECK(closedAt() == 0, "teams rows: a session that is open again has no close time");
        Peer::Housekeeping(*rig.service, closed + T::kClosedThreadKeepMs + 1);
        CHECK(closedAt() == 0, "teams rows: an open session's row never leaves");

        // Closed again, and more than 30 days pass.
        setOpen(false);
        step();
        step();
        const int64_t closedAgain = closedAt();
        const size_t posts = PostsMade(*rig.channel);
        const size_t edits = rig.channel->Calls(L"PATCH", L"");
        Peer::Housekeeping(*rig.service, closedAgain + T::kClosedThreadKeepMs + 1);
        CHECK(closedAgain > closed && closedAt() == -1, "teams rows: the row of a session closed more than 30 days ago leaves the store");
        CHECK(rig.channel->Get(rig.root).has_value() && PostsMade(*rig.channel) == posts && rig.channel->Calls(L"PATCH", L"") == edits,
              "teams rows: its thread stays in Teams as it is: nothing is posted, nothing is edited");

        // A session resumed later gets a new thread.
        rig.registry->Update(kSession, [](SessionInfo& s) {
            s.live = true;
            s.state = SessionState::WaitingForInput;
        });
        CHECK(step() == 1, "teams rows: a session resumed after its row left gets a root post");
        const T::ChannelState state = Peer::State(*rig.service);
        CHECK(state.threads.count(kSession) == 1 && state.threads.at(kSession).rootId != rig.root && !state.threads.at(kSession).rootId.empty(),
              "teams rows: a session resumed later gets a new thread");
    }

    /// <summary>31. A store that was lost costs no second thread: every card is taken back (TEAMS_CHANNEL.md §15.11).</summary>
    void TestLostStoreFindsItsThreads()
    {
        const std::wstring kOne = L"aaaaaaa1-1111-2222-3333-000000000001";
        const std::wstring kTwo = L"bbbbbbb2-1111-2222-3333-000000000002";
        const std::wstring kThree = L"ccccccc3-1111-2222-3333-000000000003";
        const std::wstring noTranscript = L"C:\\am-teams-harness-profile\\no-such-transcript.jsonl";
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        // The fleet of both lives: three Claude sessions with a tab, none of them idle.
        const auto fill = [&](SessionRegistry& registry, bool threeIsOpen) {
            for (const std::wstring& id : { kOne, kTwo, kThree })
            {
                SessionInfo s = MakeSession(id, SessionState::WaitingForInput);
                s.title = L"session " + id.substr(0, 3);
                s.live = id != kThree || threeIsOpen;
                s.started = true;
                s.tabToken = L"tab-" + id.substr(0, 8);
                registry.Upsert(s);
            }
        };
        // Every row gets a transcript that does not exist, and counts as replayed: no step looks into the machine's folders.
        const auto quietMirror = [&noTranscript](T::TeamsService& service) {
            Peer::EditState(service, [&noTranscript](T::ChannelState& st) {
                for (auto& entry : st.threads)
                {
                    entry.second.transcriptPath = noTranscript;
                    entry.second.historyDone = true;
                }
            });
        };

        // ----- the life before the loss -----
        std::map<std::wstring, std::wstring> roots; // session -> its thread's root
        std::wstring searchRoot;
        {
            Install a{ channel, L"PC-A" };
            fill(*a.registry, true);
            a.Tick();
            a.Send();
            a.Poll(); // the channel is read whole: empty
            a.Tick();
            a.Send(); // the legend and the lease
            CHECK(a.Where() == T::Hold::Working && Peer::State(*a.service).adopting, "teams adopt: a first start reads the channel for its cards before it posts a thread");
            a.tickMs += 11'000;
            Peer::ThreadsStep(*a.service, a.tickMs);
            CHECK(a.Send() == 0 && Peer::State(*a.service).threads.empty(), "teams adopt: while that read is not done, no thread is posted");
            a.Poll(); // the read reaches the channel's present while the install works
            CHECK(!Peer::State(*a.service).adopting && Peer::CardsWaiting(*a.service) == 0, "teams adopt: the read is done, and found no card");
            a.tickMs += 11'000;
            Peer::ThreadsStep(*a.service, a.tickMs);
            CHECK(a.Send() == 3, "teams adopt: then every session gets its thread");
            const T::ChannelState state = Peer::State(*a.service);
            CHECK(state.threads.size() == 3, "teams adopt: three threads");
            for (const auto& entry : state.threads)
            {
                roots[entry.first] = entry.second.rootId;
                const auto root = channel->Get(entry.second.rootId);
                const auto footer = root ? T::ParseCardFooter(T::PlainTextFromTeamsHtml(root->html)) : std::nullopt;
                CHECK(footer && footer->installId == a.identity.id && footer->sessionPrefix == entry.first.substr(0, 8), "teams adopt: every card names its install and its session on its last line");
            }
            quietMirror(*a.service);
            a.tickMs += 11'000;
            Peer::ThreadsStep(*a.service, a.tickMs); // every session is seen open with its thread
            CHECK(a.Send() == 0, "teams adopt: a card that was just posted is not edited");
            // The third session is closed: its card says so.
            a.registry->Update(kThree, [](SessionInfo& s) { s.live = false; });
            a.tickMs += 11'000;
            Peer::ThreadsStep(*a.service, a.tickMs);
            CHECK(a.Send() == 1, "teams adopt: the closed session's card is edited once");
            // A Search thread, as the service posts it (a signed root with the Search subject).
            T::Owner owner;
            owner.id = kOwner;
            owner.name = L"Test Owner";
            const json::Value search = T::BuildPostJson(T::SearchRootHtml(), std::wstring{ T::kSearchSubject }, T::AlertKind::None, owner);
            const T::GraphResult posted = channel->Call(L"POST", T::ChannelMessagesPath(kTeam, kChannel), L"harness-token", &search, L"a test's Search root");
            searchRoot = posted.body.StrAt(L"id");
            CHECK(posted.Ok() && !searchRoot.empty(), "teams adopt: a Search root is in the channel");
        }
        // Another PC's card for a session this fleet knows (the same first characters): never taken.
        T::CardFacts foreign;
        foreign.title = L"another PC's card";
        foreign.footer = T::CardFooterText(T::InstallIdentityOf(L"PC-B", L"C:\\Users\\me\\.agentmaster"), kOne);
        const std::wstring foreignRoot = channel->UserPosts(kOwner, T::SignedPostHtml(T::BuildCardHtml(foreign)));
        const size_t postsBefore = PostsMade(*channel);
        const size_t editsBefore = channel->Calls(L"PATCH", L"");

        // ----- the store is lost: the same install starts with an empty state -----
        Install b{ channel, L"PC-A" };
        fill(*b.registry, false);
        b.Tick();
        b.Send();
        b.Poll(); // the channel is read whole while the start's checks run: the legend is found
        b.Tick();
        b.Send();
        b.Poll(); // the lease is this install's own: it works, and the roots it kept are looked at
        b.Send();
        CHECK(b.Where() == T::Hold::Working && !Peer::State(*b.service).adopting, "teams adopt: the install works, and the read for its cards is done");
        CHECK(Peer::CardsWaiting(*b.service) == 3 && Peer::State(*b.service).threads.empty(), "teams adopt: its three cards wait to be taken back; another PC's card is none of them");
        CHECK(Peer::State(*b.service).searchId == searchRoot, "teams adopt: the Search root that is in the channel is the Search thread");
        // The tick's half, which the threads' step runs first: each card becomes its session's thread.
        Peer::AdoptStep(*b.service);
        {
            const T::ChannelState state = Peer::State(*b.service);
            bool sameRoots = state.threads.size() == 3;
            for (const auto& entry : roots)
            {
                const auto row = state.threads.find(entry.first);
                sameRoots = sameRoots && row != state.threads.end() && row->second.rootId == entry.second && row->second.adopted && row->second.historyDone &&
                            row->second.mirrorFromEnd && row->second.floorMs > 0;
            }
            CHECK(sameRoots && Peer::CardsWaiting(*b.service) == 0, "teams adopt: every session has its OLD thread again, its history counted as there and its mirror set to go on at the end");
            CHECK(state.threads.count(kThree) == 1 && state.threads.at(kThree).adoptedClosed && state.threads.count(kOne) == 1 && !state.threads.at(kOne).adoptedClosed,
                  "teams adopt: and the row knows which card said closed");
            CHECK(std::none_of(state.threads.begin(), state.threads.end(), [&foreignRoot](const auto& row) { return row.second.rootId == foreignRoot; }),
                  "teams adopt: another PC's card is nobody's thread here");
        }
        quietMirror(*b.service);
        b.tickMs += 11'000;
        Peer::ThreadsStep(*b.service, b.tickMs);
        b.Send();
        CHECK(PostsMade(*channel) == postsBefore && channel->Calls(L"PATCH", L"") == editsBefore && Peer::State(*b.service).threads.size() == 3,
              "teams adopt: no second thread, no second Search thread, and no card is edited at once");

        // A card whose state line is wrong is edited now; one that is right waits for its turn in the drawing lane.
        b.registry->Update(kTwo, [](SessionInfo& s) { s.state = SessionState::Running; });
        b.tickMs += 11'000;
        Peer::ThreadsStep(*b.service, b.tickMs);
        CHECK(b.Send() == 1 && channel->Calls(L"PATCH", L"") == editsBefore + 1 && !Peer::State(*b.service).threads.at(kTwo).adopted,
              "teams adopt: a card whose state line is no longer right is edited at once, and its row is a row like any other then");
        CHECK(Peer::State(*b.service).threads.at(kOne).adopted, "teams adopt: a card that is right is not edited in the run's first minutes");
        b.tickMs += Msg::kCardSlowEditsOpenMs;
        Peer::SetStartedMs(*b.service, b.tickMs - Msg::kCardSlowEditsOpenMs - T::kStartupCloseHoldMinMs);
        Peer::ThreadsStep(*b.service, b.tickMs);
        CHECK(b.Send() == 1 && channel->Calls(L"PATCH", L"") == editsBefore + 2 && !Peer::State(*b.service).threads.at(kOne).adopted,
              "teams adopt: later it is redrawn in the drawing lane, one card at a time");
        // The closed session's card says closed already: it is final, and its thread is finished with no call.
        const T::Thread three = Peer::State(*b.service).threads.at(kThree);
        CHECK(three.closedAtMs > 0 && three.closedShownMs > 0 && three.adopted, "teams adopt: a closed session's card that says closed is final: finished, never edited");
        CHECK(PostsMade(*channel) == postsBefore, "teams adopt: and to the end no second thread was posted");
    }

    /// <summary>32. An adopted thread's mirror takes the transcript up at its end (TEAMS_CHANNEL.md §15.11).</summary>
    void TestAdoptedMirrorStartsAtTheEnd()
    {
        const std::wstring folder = ScratchFolder(L"mirror");
        const std::wstring transcript = folder + L"\\transcript.jsonl";
        // Two complete lines, and a third that claude is still writing.
        const std::string complete = "{\"type\":\"user\",\"n\":1}\n{\"type\":\"assistant\",\"n\":2}\n";
        CHECK(WriteBytes(transcript, complete + "{\"type\":\"assist"), "teams adopt mirror: the transcript is written");
        Rig rig;
        const auto adoptedRow = [&rig](const std::wstring& path) {
            Peer::EditState(*rig.service, [&path](T::ChannelState& st) {
                T::Thread& t = st.threads[kSession];
                t.transcriptPath = path;
                t.transcriptOffset = 0;
                t.historyDone = true;
                t.mirrorFromEnd = true;
            });
        };
        adoptedRow(transcript);
        const auto session = rig.registry->Get(kSession);
        CHECK(session.has_value(), "teams adopt mirror: the session is in the fleet");
        if (session)
        {
            Peer::MirrorStep(*rig.service, *session, T::TeamsNowMs());
            T::Thread row = Peer::State(*rig.service).threads.at(kSession);
            CHECK(!row.mirrorFromEnd && row.transcriptOffset == static_cast<int64_t>(complete.size()),
                  "teams adopt mirror: the cursor is set to the end of the transcript's last COMPLETE line");
            CHECK(Peer::Queued(*rig.service) == 0, "teams adopt mirror: and nothing the transcript held is posted again");
            // A transcript that is not there: nothing can be mirrored, and the mark stays for the day it is.
            adoptedRow(folder + L"\\no-such-transcript.jsonl");
            CHECK(Peer::MirrorStep(*rig.service, *session, T::TeamsNowMs()), "teams adopt mirror: with no transcript file the mirror is at rest");
            row = Peer::State(*rig.service).threads.at(kSession);
            CHECK(row.mirrorFromEnd && row.transcriptOffset == 0, "teams adopt mirror: and the thread still takes the transcript up at its end when it comes");
        }
        RemoveScratchFolder(folder);
    }
}

void TestTeamsService()
{
    TestOwnerReplyOnce();
    TestSignRuleNeedsNoMemory();
    TestAgeByGraphClock();
    TestThreadReadPages();
    TestThreadReadAllOrNothing();
    TestLateListedReply();
    TestCardEmojiRule();
    TestNewPostByAge();
    TestSplitReplyKeepsSign();
    TestOneInstallPerChannel();
    TestTwoLegendsAtOnce();
    TestInstallKeepsItsChannel();
    TestSilentInstallAndGoneLegend();
    TestChannelKind();
    TestMirrorTakesNoLease();
    TestInboundActionsOnly();
    TestInboundNone();
    TestLostCapabilityIsTold();
    TestPollBudget();
    TestPollOrder();
    TestSecondRead();
    TestFailedReadIsRetried();
    TestWatchedReplyFromThePage();
    TestPaceTriggers();
    TestStatusEmoji();
    TestCardRules();
    TestClosedThreads();
    TestReadBeforeRetry();
    TestSettledCard();
    TestStateStore();
    TestOwnPostsInTheirRow();
    TestClosedRowsLeave();
    TestLostStoreFindsItsThreads();
    TestAdoptedMirrorStartsAtTheEnd();
}
