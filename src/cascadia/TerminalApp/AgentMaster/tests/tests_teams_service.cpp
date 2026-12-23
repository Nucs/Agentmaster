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

#include "m5_tests.h"

#include <cstdlib>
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
        /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
        explicit Rig(int64_t clockSkewMs = 0)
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
            // No scheduler and no window-hosted seams: a prompt from Teams is queued and nothing sends it; an action that
            // needs a window is answered "Not available here".
            service = std::make_shared<T::TeamsService>(registry, nullptr, L"C:\\am-teams-harness-profile", Msg::ServiceHooks{});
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
        CHECK(rig.OwnerEmojiOn(reply, T::kEmojiSeen), "teams service: the reply gets its status emoji");
        const T::ChannelState state = Peer::State(*rig.service);
        CHECK(state.threads.count(kSession) == 1 && state.threads.at(kSession).seen.size() == 1 && state.threads.at(kSession).seen[0].id == reply &&
                  state.threads.at(kSession).seen[0].kind == T::InboundKind::Owner,
              "teams service: the reply is in the thread's memory, as the owner's");

        // The next poll lists the thread again (the status emoji changed it): the reply is not taken a second time.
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

        // The worst case: the service remembers NOTHING about them. No id in its list (the answers were lost), no
        // fingerprint (a restart), no memory of the thread (a lost state).
        Peer::EditState(*rig.service, [](T::ChannelState& st) {
            st.ownPosts.clear();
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
        Peer::EditState(*rig.service, [](T::ChannelState& st) { st.ownPosts.clear(); });
        rig.Restart();
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().empty(), "teams service: no part of a split reply comes back as a prompt");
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
}
