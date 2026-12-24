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
//
// What milestone M13 pins here (Claude's questions, the raw Enter, the approval notice with the screen — §15.12, §15.9).
// The test plays the ask worker on a real AskRegistry (Open, TakeReply, NoteWritten):
//  33. a question of an open Claude session is taken at the registry's door, and one of an unknown session is not; ONE
//      question of ONE pick is one reply (Claude's sign, the alert, the legend above the question, its options numbered)
//      with no answers step; the owner's number emoji answers it at once with the option's label and is consumed; so
//      do the owner's typed words, and a typed number that is an option; a command stays a command while a question is
//      open; nothing of it becomes a prompt; a stop lets go of an open question ("{}" to its helper), and an emoji on
//      a question of a run that ended is answered once and its watch goes;
//  34. two questions, one of several picks: three replies (the step last), ONE alert; picks alone send nothing; three
//      picks read by one poll cost ONE edit of the step; "2: words" joins question 2's picks; words that name no
//      question are answered and are no prompt; the check mark on the step sends every answer as the PC composes them;
//      the cross sends the PC's Esc; a check mark with nothing answered sends nothing; with no source that can edit the
//      changed step is a new reply, and the check mark on the OLDER step sends the answers as they are now; with
//      `teamsInbound` "actions" the owner's words are refused and the number emoji still picks; a mirror takes none;
//  35. two connectors on one registry: the other one's answer wins and the owner's late tap is told where it was
//      answered; this connector's answer wins and the other one reads "in Teams"; this connector's stop leaves a shared
//      question open for the other; an install that no longer works in its channel lets go of what it holds; a
//      session with no thread is waited for, then let go of;
//  36. the transcript's question line is the dialog's (the mirror posts nothing for it), and its answer's line says
//      "answered from Teams"; a second call with the same questions is the second dialog's; an answer at the PC
//      releases the hook that still waited and reads "answered at the PC"; a question whose request never comes is
//      held for its wait and then posted with its alert, to be answered at the PC;
//  37. the approval notice is planned and the hosting window is asked for its screen: it goes with the picture as ONE
//      alert, alone after its wait, and not at all when the session no longer waits; a question dialog that opens
//      meanwhile takes its place, and one that follows a notice within moments comes without a second alert; the
//      card's Enter asks the window for the RAW key by its own word, the answer says what the key met, a second press
//      within 3 s goes nowhere, a window that wrote nothing gives the press back, and a parked tab takes none.
//
// What milestone M14 pins here (a new session's three steps and their defaults, the legend's commands, Search picks by
// emoji — §15.12, the owner's D-C16). The test plays the PC's windows (the census, the answered launch, the PC's refusal
// to start a session); a folder is a scratch folder that exists, typed by its path:
//  38. a new post gets its FOLDER step; a typed folder that exists is taken and the MODEL step lists the settings' model,
//      the menu's models and its preset; the model's number is consumed and the WINDOW step lists the default first
//      (the window of the folder's newest tab) and then every window; the window's pick asks that window for a new
//      session in that folder, with that model, right after that tab; the post becomes the session's thread and its
//      words the first prompt; the typed folder is no prompt; a pick with no period sets no default; a tap on a step
//      that ended launches nothing;
//  39. a period ("7d", "1d", "3m") written before a pick keeps the pick as that step's default for that long and gets
//      the done emoji; a period and the number emoji that follows it, read by ONE poll, still make the default; the
//      window step's first line is kept as the RULE; the opening reply names each default the post made; the NEXT post
//      is asked nothing — one poll takes the three defaults and asks a window — and its opening reply names each
//      default it took; the defaults are part of the saved state;
//  40. a default that names something gone ENDS and its step is asked: a folder that is not there, a preset the launch
//      menu lost, a window that closed; a window the owner named takes the step while it is open; a PC that can start
//      no session says why under the post, once, with no step — and again when that begins between the steps and the
//      launch; a request no window takes, and a launch the window refused, are said under the post (which then is no
//      thread); `teamsInbound` switched to "actions" before the launch holds the post's words at the last gate;
//  41. `/model` with no id is told what to send, a bare word is not taken for a model, and the step's watch keeps how
//      far the owner's replies were read — so after a RESTART the step still waits and reads none of them again;
//      `/model <id>` takes a model the step did not list; a window's own name picks it; with one window, and with no
//      window that answered, the window step is not asked; a deleted post's step ends;
//  42. the owner's commands under the LEGEND, read from the page the lease read gives: one that is 11 minutes old is
//      not run; `/defaults` lists the running defaults, once; `/defaults stop folder` ends one, a second stop says
//      that none was set, `/defaults stop all` ends the rest; the usage, `/status`, `/help`, another command; words
//      that are no command are left alone; with `teamsInbound` "actions" a command does nothing and is told so;
//  43. a search answer that lists sessions is watched: the owner's number emoji names an open session, asks a window
//      to resume a closed one, is told for a number the answer did not list, and is consumed each time while the
//      answer stays watched; with "actions" the emoji still picks and a typed number does not; a newer answer is the
//      watched one; after `/clear`, and after a restart, an emoji on the watched answer is told "not the newest one"
//      and its watch ends.
//
// What milestone M15 pins here, part 1 (a reply that waits in the queue — §15.9):
//  44. the owner's reply waits and is watched; an EDIT gives its prompt the new words, once, and makes no second
//      prompt; an edit into a command is refused once and the prompt keeps its words; the double arrow moves a later
//      reply first and leaves it watched; a DELETED reply takes its prompt out; `/queue` lists what waits; the check
//      before the send reads the reply ONCE (a second check right after it reads nothing), lets a prompt go when the
//      read failed, takes an edit and a delete that no poll has read yet (the plan is decided again), and is not asked
//      about a prompt of another connector; the bolt takes the words out of their waiting prompt and sends them by
//      /steer's path; with `teamsInbound` "actions" the bolt is refused and loses nothing, and an edit gives no new
//      words; the cross still takes a waiting prompt out.
//
// What milestone M15 pins here, part 2 (the conversation hold, the automatic restart, /note, /retitle, /btw — §15.12).
// The profile is a scratch folder; the AI titler and the side question are the test's stand-ins (the real ones start a
// claude); the hosting window is the test's stand-in too:
//  45. the conversation hold: no waiting gate, nothing posted; a HELD file whose gate process is gone is removed; a
//      gate of a session with no thread is told nothing; a waiting gate gets ONE notice — Agentmaster's own, silent,
//      watched with its gate — and none at the next looks, nor after a restart; a play emoji of an old moment starts
//      nothing; a fresh one writes the gate's process into the GO file, is consumed and answered, and the gate is not
//      told a second time while its file is still there; a hold that ended is forgotten and a later one told again; a
//      play emoji on a notice whose tab no longer waits says so; a refused notice is posted again only after its retry
//      time; a notice whose hold ended is watched no longer;
//  46. the automatic restart: the card shows the plan and names its two emoji; the same plan costs no second edit and
//      the next try is one edit; the repeat emoji asks the hosting window to run the plan now, the hand to stop it,
//      each consumed and answered with the window's word; a word that is not understood claims nothing; with no
//      window that answers the owner is told; a plan that is gone leaves the card, and its emoji is answered at once
//      with no window asked;
//  47. the note: /note shows it, writes it, adds a line, removes it, says when there is none to remove, and its usage —
//      never a prompt; the card shows the note under its title by one edit, follows each change, and loses the line;
//      a note written at the PC is on the card after the tick's look and not before; with `teamsInbound` "actions"
//      /note writes nothing; and on the tick's own path a card that was found settled is built again when a shown note
//      changed — from the PC, and by /note — although the session's record is the same;
//  48. /retitle: the titler is asked with the owner's wish and nothing is answered until its outcome; a rename is told
//      with both titles; a kept title says why, and shows the AI's answer only when it is another title; a job that is
//      not taken says why (one runs, too many wait, no titler); a Codex session is refused before the titler is asked;
//  49. /btw: the question is asked about the session with its btw thread, answered under Claude's sign with an alert,
//      kept in the thread, and is no prompt; the owner's reply carries no status emoji once the answer is there; the
//      next question carries the first exchange and its answer is numbered; a bare /btw says how long the thread is;
//      '/clear btw' starts the thread over and queues no /clear for the session; the words 'btw ...' stay a prompt; a
//      session whose prompt cache most likely expired asks first — the cross asks nothing, the check mark asks anyway
//      with the question the watch kept, and with words from Teams switched off meanwhile it hands nothing on; no
//      answer says why and keeps nothing; a session with no conversation, and a Codex session, are not asked.
//  50. the cog's channel list (M16, section 15.4): an owner in no team gets an empty list from one request; two teams
//      are read with one request each, the private channels first, then the ones with no kind, the standard and the
//      shared ones, inside a kind by the team's and the channel's name; a channel carries its team and its kind; the
//      list posts nothing; a team whose channels are refused is left out and counted; more teams than the list asks
//      for are counted as left out; a refused list of the teams says why; a sign-in with no permission is not asked.
//  51. the PC's notification of a lost reader (M16, section 15.10): nothing while it reads; nothing when the loss just
//      began; one notification after the grace, and not a second one; the end shows nothing and clears the mark, so a
//      new loss is told again; with the app's notifications switched off nothing is shown or marked, and it is told
//      once they are on again; with nothing that posts the PC is still told while the channel cannot be.

#include "m5_tests.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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
        /// <param name="profileDir">The profile the service is given: a folder that does not exist by default (nothing
        /// is read or written under it then); a test of what lives in the profile — the conversation hold's files, a
        /// session's note — gives a scratch folder of its own.</param>
        /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
        explicit Rig(int64_t clockSkewMs = 0, Msg::ServiceHooks hooks = {}, const std::wstring& profileDir = L"C:\\am-teams-harness-profile")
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
            service = std::make_shared<T::TeamsService>(registry, nullptr, profileDir, std::move(hooks));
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

    // ===== M13: Claude's questions, the raw Enter, the approval notice with the screen (TEAMS_CHANNEL.md §15.12, §15.9) =====

    /// <summary>A call's questions as the model writes them: ONE question of one pick (three options, the first with a description).</summary>
    const wchar_t* const kColorQuestions =
        LR"([{"question":"Which color?","header":"Color","multiSelect":false,"options":[{"label":"Red","description":"warm"},{"label":"Blue"},{"label":"Green"}]}])";
    /// <summary>TWO questions: one of one pick, then one of several picks.</summary>
    const wchar_t* const kTwoQuestions =
        LR"([{"question":"Which layout?","header":"Layout","multiSelect":false,"options":[{"label":"Left"},{"label":"Center"},{"label":"Right"}]},)"
        LR"({"question":"Which extras?","header":"Extras","multiSelect":true,"options":[{"label":"A"},{"label":"B"},{"label":"C"}]}])";

    /// <summary>A question hook's request line as the registry gets it (decoded): the session, and the call's questions.</summary>
    /// <param name="sessionId">The hook payload's session id.</param>
    /// <param name="questionsJson">The call's `questions` array (JSON).</param>
    /// <returns>The line.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    std::wstring AskLine(const std::wstring& sessionId, const std::wstring& questionsJson)
    {
        return L"{\"v\":1,\"hookPid\":11,\"claudePid\":22,\"payload\":{\"session_id\":\"" + sessionId +
               L"\",\"transcript_path\":\"\",\"tool_name\":\"AskUserQuestion\",\"tool_input\":{\"questions\":" + questionsJson + L"}}}";
    }

    /// <summary>The ask worker's part for a queued reply: it takes the line, and says that it was written to the helper.</summary>
    /// <param name="asks">The registry.</param>
    /// <param name="id">The request.</param>
    /// <returns>The line the helper would print (a decision line, or "{}"); "" when nothing was queued.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be copied.</exception>
    std::string WorkerWrites(AskRegistry& asks, uint64_t id)
    {
        const std::optional<std::string> line = asks.TakeReply(id);
        if (line)
        {
            asks.NoteWritten(id, true);
        }
        return line.value_or(std::string{});
    }

    /// <summary>The hook's decision as JSON (the line is ASCII JSON).</summary>
    /// <param name="line">The decision line.</param>
    /// <returns>The `decision` object, or nothing when the line holds none.</returns>
    /// <exception cref="std::bad_alloc">If the object cannot be allocated.</exception>
    std::optional<json::Value> DecisionOf(const std::string& line)
    {
        const auto root = json::Parse(std::wstring{ line.begin(), line.end() }); // ASCII only: each byte is its character
        const json::Value* hook = root ? root->Find(L"hookSpecificOutput") : nullptr;
        const json::Value* decision = hook ? hook->Find(L"decision") : nullptr;
        return decision ? std::optional<json::Value>{ *decision } : std::nullopt;
    }

    /// <summary>The answer an ALLOW line carries for one question.</summary>
    /// <param name="line">The decision line.</param>
    /// <param name="question">The question's text.</param>
    /// <returns>The answer; "" when the line is no allow line, or holds no answer for the question.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring AnswerIn(const std::string& line, const std::wstring& question)
    {
        const auto decision = DecisionOf(line);
        const json::Value* updated = decision && decision->StrAt(L"behavior") == L"allow" ? decision->Find(L"updatedInput") : nullptr;
        const json::Value* answers = updated ? updated->Find(L"answers") : nullptr;
        return answers ? answers->StrAt(question) : std::wstring{};
    }

    /// <summary>Is a decision line the CANCEL: the PC's Esc (a deny that ends the turn)?</summary>
    /// <param name="line">The decision line.</param>
    /// <returns>True for a deny with `interrupt`.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be parsed into memory.</exception>
    bool IsCancel(const std::string& line)
    {
        const auto decision = DecisionOf(line);
        return decision && decision->StrAt(L"behavior") == L"deny" && decision->BoolAt(L"interrupt", false);
    }

    /// <summary>
    /// A Rig whose service takes part in a question registry (§15.12), the test playing the ask worker. The thread's
    /// transcript is a file of the test's own in a scratch folder (none until a test writes it), so the mirror never looks
    /// into this machine's Claude folders.
    /// </summary>
    struct QuestionRig : Rig
    {
        /// <summary>The registry (the engine's, in the app).</summary>
        std::shared_ptr<AskRegistry> asks{ std::make_shared<AskRegistry>() };
        /// <summary>The scratch folder (removed with the rig).</summary>
        std::wstring folder;

        /// <summary>Builds the rig and makes the service the registry's acceptor, as a start does.</summary>
        /// <param name="name">The scratch folder's last word (one per rig).</param>
        /// <param name="hooks">The window-hosted seams (none by default).</param>
        /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
        explicit QuestionRig(const wchar_t* name, Msg::ServiceHooks hooks = {}) :
            Rig(0, std::move(hooks))
        {
            folder = ScratchFolder(name);
            const std::wstring path = Transcript();
            Peer::EditState(*service, [&path](T::ChannelState& st) { st.threads[kSession].transcriptPath = path; });
            Peer::ArmQuestions(*service, asks);
        }

        /// <summary>Removes the scratch folder.</summary>
        ~QuestionRig()
        {
            RemoveScratchFolder(folder);
        }

        QuestionRig(const QuestionRig&) = delete;
        QuestionRig& operator=(const QuestionRig&) = delete;

        /// <summary>The thread's transcript file (it exists only once a test wrote it).</summary>
        /// <returns>The path.</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        std::wstring Transcript() const
        {
            return folder + L"\\transcript.jsonl";
        }

        /// <summary>A question hook's request for the rig's session arrives at the registry's door.</summary>
        /// <param name="questionsJson">The call's questions.</param>
        /// <returns>The request's id; 0 when no connector took it.</returns>
        /// <exception cref="std::bad_alloc">If the request cannot be stored.</exception>
        uint64_t Ask(const wchar_t* questionsJson)
        {
            return asks->Open(kSession, AskLine(kSession, questionsJson), nullptr);
        }

        /// <summary>One pass of the tick's questions step, then every write it queued.</summary>
        /// <exception cref="std::bad_alloc">If a reply cannot be built.</exception>
        void Tick()
        {
            Peer::QuestionsStep(*service, T::TeamsNowMs());
            Peer::Drain(*service);
        }

        /// <summary>The NEWEST reply under the thread's root whose plain text holds some words.</summary>
        /// <param name="words">The words.</param>
        /// <returns>The reply's id ("" when none holds them).</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        std::wstring NewestHolding(std::wstring_view words) const
        {
            std::wstring newest;
            for (const T::FakeChannel::Post& p : channel->Replies(root))
            {
                if (T::PlainTextFromTeamsHtml(p.html).find(words) != std::wstring::npos)
                {
                    newest = p.id;
                }
            }
            return newest;
        }

        /// <summary>The HTML of a message of the channel as it stands now.</summary>
        /// <param name="messageId">The message.</param>
        /// <returns>Its HTML ("" when there is no such message).</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be copied.</exception>
        std::wstring HtmlOf(const std::wstring& messageId) const
        {
            const auto post = channel->Get(messageId);
            return post ? post->html : std::wstring{};
        }
    };

    /// <summary>33. One question of one pick is answered by the owner's tap, or by their words (TEAMS_CHANNEL.md §15.12).</summary>
    void TestQuestionByATap()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        QuestionRig rig{ L"ask_tap" };
        const uint64_t id = rig.Ask(kColorQuestions);
        CHECK(id != 0, "teams question: the connector takes a question of an open Claude session at the registry's door");
        CHECK(rig.asks->Open(L"no-such-session", AskLine(L"no-such-session", kColorQuestions), nullptr) == 0, "teams question: and none of a session it does not know");
        rig.Tick();
        const std::wstring reply = rig.NewestHolding(L"Claude asks");
        const std::wstring html = rig.HtmlOf(reply);
        CHECK(!reply.empty() && html.find(L"Color: Which color?") != npos && html.find(L"<br>1. <b>Red</b>") != npos && html.find(L"<br>2. <b>Blue</b>") != npos,
              "teams question: the question is a reply in the session's thread, its options numbered");
        CHECK(html.find(L"<at id=\"0\">") != npos && T::SignOf(T::PlainTextFromTeamsHtml(html)) == T::kSignClaude, "teams question: it alerts the owner and carries Claude's sign");
        CHECK(html.find(L"<br><i>") != npos && html.find(L"<br><i>") < html.find(L"Color: Which color?"), "teams question: the legend stands above the question");
        CHECK(rig.channel->Replies(rig.root).size() == 1, "teams question: one question of one pick has no answers step");
        const T::ChannelState watching = Peer::State(*rig.service);
        CHECK(watching.watched.size() == 1 && watching.watched[0].messageId == reply && watching.watched[0].kind == T::MessageKind::Question && Peer::DialogsShown(*rig.service) == 1,
              "teams question: the reply is watched for the owner's emoji");
        rig.Tick();
        CHECK(rig.channel->Replies(rig.root).size() == 1, "teams question: a request is shown once");

        // The owner taps 2: the answer goes to the hook as the PC's dialog would send it.
        rig.channel->UserReacts(reply, kOwner, T::KeycapEmoji(2));
        rig.PollAndSend();
        CHECK(AnswerIn(WorkerWrites(*rig.asks, id), L"Which color?") == L"Blue", "teams question: the tap on 2 answers with the second option's label");
        CHECK(!rig.OwnerEmojiOn(reply, T::KeycapEmoji(2)) && rig.PromptsFromTeams().empty(), "teams question: the owner's emoji is consumed, and nothing became a prompt");
        rig.Tick();
        CHECK(Peer::DialogsShown(*rig.service) == 0 && Peer::State(*rig.service).watched.empty() && rig.asks->Snapshot(kAskConnectorTeams).empty(),
              "teams question: the dialog ended: no watch is left, and the request is done with");

        // The owner's own words answer a question of one pick at once too.
        const uint64_t second = rig.Ask(kColorQuestions);
        rig.Tick();
        const std::wstring words = rig.OwnerReplies(L"teal, please");
        rig.PollAndSend();
        CHECK(AnswerIn(WorkerWrites(*rig.asks, second), L"Which color?") == L"teal, please", "teams question: the owner's typed words are their own answer");
        CHECK(rig.PromptsFromTeams().empty() && rig.OwnerEmojiOn(words, T::kEmojiDone), "teams question: the reply is no prompt, and gets the done emoji");
        rig.Tick();

        // A command is still a command while a question is open, and a number that is an option is a pick.
        const uint64_t third = rig.Ask(kColorQuestions);
        rig.Tick();
        rig.OwnerReplies(L"/help");
        rig.PollAndSend();
        CHECK(!rig.asks->TakeReply(third).has_value(), "teams question: a command is not taken for an answer");
        rig.OwnerReplies(L"3");
        rig.PollAndSend();
        CHECK(AnswerIn(WorkerWrites(*rig.asks, third), L"Which color?") == L"Green", "teams question: a typed number that is an option is a pick");
        rig.Tick();

        // The connector stops with a question open: the request is let go of, and its old reply answers "not open here".
        const uint64_t fourth = rig.Ask(kColorQuestions);
        rig.Tick();
        const std::wstring old = rig.NewestHolding(L"Claude asks");
        Peer::QuestionsStop(*rig.service);
        CHECK(WorkerWrites(*rig.asks, fourth) == "{}", "teams question: a stop lets go of the open question: its helper hears {} and the PC keeps the dialog");
        CHECK(rig.asks->Open(kSession, AskLine(kSession, kColorQuestions), nullptr) == 0, "teams question: and a stopped connector takes no question at the door");
        rig.channel->UserReacts(old, kOwner, T::KeycapEmoji(1));
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, L"not open here any more") == 1 && !rig.OwnerEmojiOn(old, T::KeycapEmoji(1)) && Peer::State(*rig.service).watched.empty(),
              "teams question: an emoji on a question of a run that ended is answered once, and its watch goes");
    }

    /// <summary>34. Several questions and several picks end with the answers step (TEAMS_CHANNEL.md §15.12).</summary>
    void TestQuestionStepAndWords()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        QuestionRig rig{ L"ask_step" };
        const uint64_t id = rig.Ask(kTwoQuestions);
        rig.Tick();
        const std::wstring first = rig.NewestHolding(L"(1 of 2)");
        const std::wstring second = rig.NewestHolding(L"(2 of 2)");
        const std::wstring step = rig.NewestHolding(L"Your answers");
        CHECK(rig.channel->Replies(rig.root).size() == 3 && !first.empty() && !second.empty() && !step.empty(), "teams question step: two questions and the answers step are three replies");
        CHECK(rig.HtmlOf(first).find(L"<at id=\"0\">") != npos && rig.HtmlOf(second).find(L"<at id=") == npos && rig.HtmlOf(step).find(L"<at id=") == npos,
              "teams question step: the dialog alerts once, with its first question");
        CHECK(rig.HtmlOf(step).find(L"(0 of 2)") != npos && Peer::State(*rig.service).watched.size() == 3, "teams question step: the step starts empty, and all three replies are watched");

        // Picks on both questions, read by ONE poll: nothing is sent, and the step is edited in place — once.
        rig.channel->UserReacts(first, kOwner, T::KeycapEmoji(3));
        rig.channel->UserReacts(second, kOwner, T::KeycapEmoji(1));
        rig.channel->UserReacts(second, kOwner, T::KeycapEmoji(3));
        const std::wstring stepPath = L"/replies/" + step; // the end of the path an edit of the step asks for
        const size_t editsBefore = rig.channel->Calls(L"PATCH", stepPath);
        rig.PollAndSend();
        CHECK(!rig.asks->TakeReply(id).has_value(), "teams question step: picks alone send nothing in a dialog with a step");
        CHECK(rig.HtmlOf(step).find(L"(2 of 2)") != npos && rig.HtmlOf(step).find(L"<b>Right</b>") != npos && rig.HtmlOf(step).find(L"<b>A, C</b>") != npos,
              "teams question step: the step shows each answer");
        CHECK(rig.channel->Replies(rig.root).size() == 3 && rig.channel->Calls(L"PATCH", stepPath) == editsBefore + 1,
              "teams question step: it is edited in place, and three picks of one poll cost one edit");

        // Words for question 2 join its picks; words that name no question are not taken once every question has an answer.
        const std::wstring own = rig.OwnerReplies(L"2: plus one of my own");
        rig.PollAndSend();
        CHECK(rig.OwnerEmojiOn(own, T::kEmojiDone) && rig.HtmlOf(step).find(L"A, C, plus one of my own") != npos, "teams question step: \"2: words\" joins question 2's picks");
        const std::wstring stray = rig.OwnerReplies(L"what about this");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, L"Every question has an answer") == 1 && !rig.OwnerEmojiOn(stray, T::kEmojiDone) && rig.PromptsFromTeams().empty(),
              "teams question step: words that name no question are answered with how to write them, and are no prompt");
        CHECK(!rig.asks->TakeReply(id).has_value(), "teams question step: nothing was sent before the owner's check mark");

        // The check mark on the step sends every answer.
        rig.channel->UserReacts(step, kOwner, T::kEmojiYes);
        rig.PollAndSend();
        const std::string line = WorkerWrites(*rig.asks, id);
        CHECK(AnswerIn(line, L"Which layout?") == L"Right" && AnswerIn(line, L"Which extras?") == L"A, C, plus one of my own", "teams question step: the check mark sends every answer, as the PC composes them");
        rig.Tick();
        CHECK(Peer::DialogsShown(*rig.service) == 0 && Peer::State(*rig.service).watched.empty(), "teams question step: the dialog ended, and none of its replies is watched");

        // The cross on the step cancels the question: the PC's Esc.
        const uint64_t again = rig.Ask(kTwoQuestions);
        rig.Tick();
        rig.channel->UserReacts(rig.NewestHolding(L"Your answers"), kOwner, T::kEmojiNo);
        rig.PollAndSend();
        CHECK(IsCancel(WorkerWrites(*rig.asks, again)) && rig.channel->RepliesHolding(rig.root, L"Cancelled") == 1, "teams question step: the cross sends the PC's Esc, and says so");
        rig.Tick();

        // A check mark with nothing answered sends nothing.
        const uint64_t empty = rig.Ask(kTwoQuestions);
        rig.Tick();
        rig.channel->UserReacts(rig.NewestHolding(L"Your answers"), kOwner, T::kEmojiYes);
        rig.PollAndSend();
        CHECK(!rig.asks->TakeReply(empty).has_value() && rig.channel->RepliesHolding(rig.root, L"Nothing is answered yet") == 1 && Peer::DialogsShown(*rig.service) == 1,
              "teams question step: a check mark with no answer sends nothing, and the dialog stays open");
        CHECK(rig.asks->Release(empty, L"the test ends this dialog") && WorkerWrites(*rig.asks, empty) == "{}", "teams question step: (the test closes the dialog)");
        rig.Tick();

        // With no source that can edit, a changed step is posted anew, and the check mark on the OLDER one sends too.
        Peer::SetRouting(*rig.service, L"the app", L"", L"the app", L"the app");
        const uint64_t third = rig.Ask(kTwoQuestions);
        rig.Tick();
        const std::wstring firstStep = rig.NewestHolding(L"Your answers");
        const size_t repliesBefore = rig.channel->Replies(rig.root).size();
        rig.channel->UserReacts(rig.NewestHolding(L"(1 of 2)"), kOwner, T::KeycapEmoji(2));
        rig.PollAndSend();
        const std::wstring newStep = rig.NewestHolding(L"Your answers");
        CHECK(rig.channel->Replies(rig.root).size() == repliesBefore + 1 && newStep != firstStep && rig.HtmlOf(newStep).find(L"<b>Center</b>") != npos,
              "teams question step: with no editor the changed step is a new reply");
        rig.channel->UserReacts(firstStep, kOwner, T::kEmojiYes);
        rig.PollAndSend();
        CHECK(AnswerIn(WorkerWrites(*rig.asks, third), L"Which layout?") == L"Center", "teams question step: the check mark on the older step sends the answers as they are now");
        rig.Tick();
        Peer::SetRouting(*rig.service, L"the app", L"the app", L"the app", L"the app");

        // `teamsInbound` "actions" (§15.6): the number emoji still pick, and words are not taken.
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
        const uint64_t fourth = rig.Ask(kColorQuestions);
        CHECK(fourth != 0, "teams question step: with \"actions\" a question is still taken: its emoji are actions");
        rig.Tick();
        const std::wstring colorReply = rig.NewestHolding(L"Claude asks");
        rig.OwnerReplies(L"teal");
        rig.PollAndSend();
        CHECK(!rig.asks->TakeReply(fourth).has_value() && rig.channel->RepliesHolding(rig.root, L"switched off") == 1, "teams question step: with \"actions\" the owner's words are not taken");
        rig.channel->UserReacts(colorReply, kOwner, T::KeycapEmoji(1));
        rig.PollAndSend();
        CHECK(AnswerIn(WorkerWrites(*rig.asks, fourth), L"Which color?") == L"Red", "teams question step: and the number emoji still picks");
        // "none": a mirror takes no question at all.
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::None);
        CHECK(rig.Ask(kColorQuestions) == 0, "teams question step: a mirror takes no question at the door");
    }

    /// <summary>35. The first answer wins, whoever gives it, and the other connector reads who (TEAMS_CHANNEL.md §15.12).</summary>
    void TestQuestionFirstAnswerWins()
    {
        QuestionRig rig{ L"ask_two" };
        // The Telegram bot, as far as the registry is concerned: a connector that takes every question.
        rig.asks->SetAcceptor(kAskConnectorTelegram, [](const std::wstring&) { return true; });
        const uint64_t id = rig.Ask(kColorQuestions);
        rig.Tick();
        CHECK(rig.asks->Snapshot(kAskConnectorTelegram).size() == 1 && rig.asks->Snapshot(kAskConnectorTeams).size() == 1, "teams question two: both connectors hold the request");
        const std::wstring reply = rig.NewestHolding(L"Claude asks");

        // The other connector answers first. The owner's tap in Teams, read before the tick saw it, comes too late — and says who was first.
        CHECK(rig.asks->Answer(id, kAskConnectorTelegram, "{\"from\":\"telegram\"}") && WorkerWrites(*rig.asks, id) == "{\"from\":\"telegram\"}",
              "teams question two: the first decision goes to the hook");
        rig.channel->UserReacts(reply, kOwner, T::KeycapEmoji(1));
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, L"answered in Telegram first") == 1 && !rig.asks->TakeReply(id).has_value(),
              "teams question two: the late tap sends nothing, and the owner is told where the question was answered");
        rig.Tick();
        CHECK(Peer::DialogsShown(*rig.service) == 0 && rig.asks->Snapshot(kAskConnectorTeams).empty() && rig.asks->Snapshot(kAskConnectorTelegram).size() == 1,
              "teams question two: this connector is done with the request, and the other one still holds its own");

        // This connector answers first: the other one's decision is refused, and it reads who was first.
        const uint64_t second = rig.Ask(kColorQuestions);
        rig.Tick();
        rig.channel->UserReacts(rig.NewestHolding(L"Claude asks"), kOwner, T::KeycapEmoji(3));
        rig.PollAndSend();
        CHECK(AnswerIn(WorkerWrites(*rig.asks, second), L"Which color?") == L"Green", "teams question two: this connector's answer goes to the hook");
        CHECK(!rig.asks->Answer(second, kAskConnectorTelegram, "late") && AskAnsweredWhere(rig.asks->AnsweredBy(second), kAskConnectorTelegram) == L"in Teams",
              "teams question two: the other connector's decision is refused, and it reads that Teams answered");
        rig.Tick();

        // This connector stops: a question the other connector also shows stays open there.
        const uint64_t third = rig.Ask(kColorQuestions);
        rig.Tick();
        Peer::QuestionsStop(*rig.service);
        CHECK(rig.asks->Snapshot(kAskConnectorTeams).empty() && !rig.asks->TakeReply(third).has_value(), "teams question two: a stop lets go, and the helper hears nothing while the other connector holds the question");
        bool stillOpen = false;
        for (const AskEntryInfo& e : rig.asks->Snapshot(kAskConnectorTelegram))
        {
            stillOpen = stillOpen || (e.id == third && e.state == AskEntryState::Open);
        }
        CHECK(stillOpen, "teams question two: the question is still open for the other connector");

        // An install that does not work in its channel (it went silent) lets go of what it holds.
        QuestionRig silent{ L"ask_silent" };
        const uint64_t held = silent.Ask(kColorQuestions);
        silent.Tick();
        CHECK(Peer::DialogsShown(*silent.service) == 1 && Peer::State(*silent.service).watched.size() == 1, "teams question two: (the dialog is shown)");
        Peer::QuestionsStep(*silent.service, T::TeamsNowMs(), false);
        CHECK(WorkerWrites(*silent.asks, held) == "{}" && Peer::DialogsShown(*silent.service) == 0 && Peer::State(*silent.service).watched.empty(),
              "teams question two: an install that no longer works in its channel lets go of its questions");

        // A session with no thread: the request waits for one, and is let go of when none comes.
        QuestionRig threadless{ L"ask_nothread" };
        Peer::EditState(*threadless.service, [](T::ChannelState& st) { st.threads.clear(); });
        const uint64_t waiting = threadless.Ask(kColorQuestions);
        const int64_t now = T::TeamsNowMs();
        Peer::QuestionsStep(*threadless.service, now);
        CHECK(!threadless.asks->TakeReply(waiting).has_value() && Peer::Queued(*threadless.service) == 0, "teams question two: a session without a thread is waited for");
        Peer::QuestionsStep(*threadless.service, now + T::kQuestionNoThreadMs + 1000);
        CHECK(WorkerWrites(*threadless.asks, waiting) == "{}" && Peer::DialogsShown(*threadless.service) == 0, "teams question two: with no thread after its wait the request is let go of");
    }

    /// <summary>A transcript line of an AskUserQuestion call (the assistant's tool_use), as Claude Code writes it.</summary>
    /// <param name="toolUseId">The call's id.</param>
    /// <param name="questionsJson">The call's questions.</param>
    /// <param name="atMs">The line's time (Unix ms).</param>
    /// <returns>The line's bytes, with its line break.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    std::string QuestionLine(const std::wstring& toolUseId, const wchar_t* questionsJson, int64_t atMs)
    {
        return T::Utf8FromUtf16(L"{\"type\":\"assistant\",\"timestamp\":\"" + T::FakeGraphTime(atMs) + L"\",\"message\":{\"id\":\"msg_" + toolUseId +
                                L"\",\"role\":\"assistant\",\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"id\":\"" + toolUseId +
                                L"\",\"name\":\"AskUserQuestion\",\"input\":{\"questions\":" + questionsJson + L"}}]}}\n");
    }

    /// <summary>A transcript line of a question's result with its answer, as Claude Code writes it.</summary>
    /// <param name="toolUseId">The call's id.</param>
    /// <param name="question">The question's text.</param>
    /// <param name="answer">The answer.</param>
    /// <param name="atMs">The line's time (Unix ms).</param>
    /// <returns>The line's bytes, with its line break.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    std::string AnswerLine(const std::wstring& toolUseId, const std::wstring& question, const std::wstring& answer, int64_t atMs)
    {
        return T::Utf8FromUtf16(L"{\"type\":\"user\",\"timestamp\":\"" + T::FakeGraphTime(atMs) +
                                L"\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"" + toolUseId +
                                L"\",\"content\":\"answered\"}]},\"toolUseResult\":{\"questions\":[{\"question\":\"" + question + L"\",\"header\":\"Color\"}],\"answers\":{\"" +
                                question + L"\":\"" + answer + L"\"}}}\n");
    }

    /// <summary>36. The transcript's question and its result meet the dialog: one question in the thread, and an answer that says where it was given.</summary>
    void TestQuestionAndTheTranscript()
    {
        QuestionRig rig{ L"ask_transcript" };
        const std::wstring transcript = rig.Transcript();
        const auto record = rig.registry->Get(kSession);
        CHECK(record.has_value(), "teams question transcript: the session is in the fleet");
        if (!record)
        {
            return;
        }
        // While a dialog is open Claude Code waits in it: the session works (a session at rest holds no question back).
        SessionInfo asking = *record;
        asking.state = SessionState::NeedsApproval;

        // 1. The question's line is in the transcript and its request comes: ONE question in the thread, the dialog's.
        std::string file = QuestionLine(L"toolu_q1", kColorQuestions, T::TeamsNowMs() - 500);
        CHECK(WriteBytes(transcript, file), "teams question transcript: the transcript is written");
        const uint64_t id = rig.Ask(kColorQuestions);
        rig.Tick();
        CHECK(rig.channel->RepliesHolding(rig.root, L"Claude asks") == 1 && rig.channel->RepliesHolding(rig.root, L"Answer it at the PC") == 0,
              "teams question transcript: the mirror posts nothing for a question that a dialog shows");
        rig.channel->UserReacts(rig.NewestHolding(L"Claude asks"), kOwner, T::KeycapEmoji(2));
        rig.PollAndSend();
        CHECK(AnswerIn(WorkerWrites(*rig.asks, id), L"Which color?") == L"Blue", "teams question transcript: the tap answers");
        // Claude Code writes the result a moment after the hook's answer: the mirror's answer line says where it was given.
        file += AnswerLine(L"toolu_q1", L"Which color?", L"Blue", T::TeamsNowMs() + 1000);
        WriteBytes(transcript, file);
        Peer::MirrorStep(*rig.service, asking, T::TeamsNowMs());
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"answered from Teams") == 1 && Peer::DialogsShown(*rig.service) == 0,
              "teams question transcript: the answer's line says that it was given from Teams");

        // 2. The owner answers the next question at the PC: the hook that still waits is released, and the line says so.
        file += QuestionLine(L"toolu_q2", kColorQuestions, T::TeamsNowMs() - 300);
        WriteBytes(transcript, file);
        const uint64_t second = rig.Ask(kColorQuestions);
        rig.Tick();
        CHECK(rig.channel->RepliesHolding(rig.root, L"Claude asks") == 2 && rig.channel->RepliesHolding(rig.root, L"Answer it at the PC") == 0,
              "teams question transcript: the second call's question is the second dialog's (the first dialog knows its own call)");
        file += AnswerLine(L"toolu_q2", L"Which color?", L"Red", T::TeamsNowMs() + 500);
        WriteBytes(transcript, file);
        Peer::MirrorStep(*rig.service, asking, T::TeamsNowMs());
        Peer::Drain(*rig.service);
        CHECK(WorkerWrites(*rig.asks, second) == "{}", "teams question transcript: an answer at the PC releases the hook that still waited");
        CHECK(rig.channel->RepliesHolding(rig.root, L"answered at the PC") == 1 && Peer::DialogsShown(*rig.service) == 0 && Peer::State(*rig.service).watched.empty(),
              "teams question transcript: the answer's line says that it was given at the PC, and the dialog's replies are no longer watched");
        rig.Tick();

        // 3. A question whose request never comes (a claude without the hook): the mirror posts it after its wait.
        const int64_t asked = T::TeamsNowMs();
        file += QuestionLine(L"toolu_q3", kColorQuestions, asked);
        WriteBytes(transcript, file);
        Peer::MirrorStep(*rig.service, asking, asked + 100);
        CHECK(Peer::Drain(*rig.service) == 0, "teams question transcript: a fresh question waits for its request");
        Peer::MirrorStep(*rig.service, asking, asked + Msg::kAskPairWaitMs + 100);
        Peer::Drain(*rig.service);
        const std::wstring shown = rig.HtmlOf(rig.NewestHolding(L"Answer it at the PC"));
        CHECK(rig.channel->RepliesHolding(rig.root, L"Answer it at the PC") == 1 && shown.find(L"<at id=\"0\">") != std::wstring::npos,
              "teams question transcript: with no request the mirror posts the question, with its alert, to be answered at the PC");
    }

    /// <summary>37. The approval notice waits for the screen's picture, and the card's Enter is the raw key (TEAMS_CHANNEL.md §15.12, §15.9).</summary>
    void TestApprovalNoticeAndRawEnter()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        // The window-hosted seam: the test keeps what the service asks of "the hosting window", and answers it itself.
        struct WindowAsk
        {
            /// <summary>The action's word.</summary>
            std::wstring action;
            /// <summary>The window's reply.</summary>
            std::function<void(std::wstring)> reply;
        };
        const auto window = std::make_shared<std::vector<WindowAsk>>();
        Msg::ServiceHooks hooks;
        hooks.sessionAction = [window](const std::wstring&, const std::wstring& action, const std::wstring&, std::function<void(std::wstring)> reply) {
            window->push_back(WindowAsk{ action, std::move(reply) });
        };
        QuestionRig rig{ L"ask_approval", std::move(hooks) };
        const int64_t t0 = T::TeamsNowMs();
        SessionInfo waiting = MakeSession(kSession, SessionState::NeedsApproval);
        waiting.live = true;
        waiting.started = true;
        SessionInfo running = waiting;
        running.state = SessionState::Running;
        // The session enters Needs approval at `atMs` (after a pass that saw it run).
        const auto enters = [&](int64_t atMs) {
            Peer::ApprovalStep(*rig.service, running, atMs - 1000);
            waiting.stateChangedAtUnixMs = atMs;
            rig.registry->Upsert(waiting);
            Peer::ApprovalStep(*rig.service, waiting, atMs);
        };

        // 1. The notice is planned, the window is asked for its screen, and the notice goes with the picture as ONE alert.
        enters(t0);
        CHECK(Peer::ApprovalsPlanned(*rig.service) == 1 && window->size() == 1 && window->back().action == L"screen-snapshot" && Peer::Queued(*rig.service) == 0,
              "teams approval: the notice is planned and the window is asked for its screen; nothing is posted yet");
        Peer::ApprovalAlertsStep(*rig.service, t0 + 1000);
        CHECK(Peer::Queued(*rig.service) == 0 && Peer::ApprovalsPlanned(*rig.service) == 1, "teams approval: it waits for the picture");
        CHECK(Peer::GiveApprovalScreen(*rig.service, kSession, std::string("\x89PNG-not-a-real-picture", 23)), "teams approval: (the picture is drawn)");
        Peer::ApprovalAlertsStep(*rig.service, t0 + 1500);
        Peer::Drain(*rig.service);
        const std::wstring withPicture = rig.HtmlOf(rig.NewestHolding(L"needs your approval"));
        CHECK(withPicture.find(L"<img ") != npos && withPicture.find(L"<at id=\"0\">") != npos && withPicture.find(T::kEmojiEnter) != npos && withPicture.find(T::kEmojiScreen) == npos,
              "teams approval: the notice carries the picture, alerts the owner, and names the card's Enter");
        CHECK(Peer::ApprovalsPlanned(*rig.service) == 0 && Peer::LastAlertMs(*rig.service) > 0, "teams approval: it is posted once, and is a trigger of the poll's pace");

        // 2. No picture within its wait: the notice goes alone.
        enters(t0 + 41'000);
        CHECK(Peer::ApprovalsPlanned(*rig.service) == 1 && window->size() == 2, "teams approval: a later approval is planned again");
        Peer::ApprovalAlertsStep(*rig.service, t0 + 41'000 + T::kApprovalScreenWaitMs - 1);
        CHECK(Peer::Queued(*rig.service) == 0, "teams approval: within its wait the notice still waits for the picture");
        Peer::ApprovalAlertsStep(*rig.service, t0 + 41'000 + T::kApprovalScreenWaitMs);
        Peer::Drain(*rig.service);
        const std::wstring alone = rig.HtmlOf(rig.NewestHolding(L"shows the screen"));
        CHECK(rig.channel->RepliesHolding(rig.root, L"shows the screen") == 1 && alone.find(L"<img ") == npos && alone.find(L"<at id=\"0\">") != npos,
              "teams approval: with no picture in time the notice goes alone, with its alert, and points to the screen emoji");

        // 3. Answered at the PC while the picture is drawn: no notice at all.
        enters(t0 + 91'000);
        running.stateChangedAtUnixMs = t0 + 92'000;
        rig.registry->Upsert(running);
        Peer::GiveApprovalScreen(*rig.service, kSession, std::string("x", 1));
        const size_t repliesBefore = rig.channel->Replies(rig.root).size();
        Peer::ApprovalAlertsStep(*rig.service, t0 + 92'500);
        CHECK(Peer::Drain(*rig.service) == 0 && rig.channel->Replies(rig.root).size() == repliesBefore && Peer::ApprovalsPlanned(*rig.service) == 0,
              "teams approval: a session that no longer waits gets no notice");

        // 4. A question dialog that opens while the notice waits takes its place: the dialog is this moment's ONE alert.
        enters(t0 + 141'000);
        CHECK(Peer::ApprovalsPlanned(*rig.service) == 1, "teams approval: (a notice is planned)");
        const uint64_t id = rig.Ask(kColorQuestions);
        Peer::QuestionsStep(*rig.service, t0 + 141'500);
        Peer::Drain(*rig.service);
        CHECK(Peer::ApprovalsPlanned(*rig.service) == 0 && rig.channel->RepliesHolding(rig.root, L"needs your approval") == 2,
              "teams approval: the dialog takes the planned notice's place");
        CHECK(rig.HtmlOf(rig.NewestHolding(L"Claude asks")).find(L"<at id=\"0\">") != npos, "teams approval: and the dialog's question alerts");
        CHECK(rig.asks->Release(id, L"the test ends this dialog") && WorkerWrites(*rig.asks, id) == "{}", "teams approval: (the test closes the dialog)");
        Peer::QuestionsStep(*rig.service, t0 + 142'000);

        // 5. The other way round: a notice that alerted moments ago was about the dialog that follows — no second alert.
        enters(t0 + 201'000);
        Peer::GiveApprovalScreen(*rig.service, kSession, std::string{});
        Peer::ApprovalAlertsStep(*rig.service, t0 + 201'100);
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"needs your approval") == 3, "teams approval: (the notice went)");
        const uint64_t after = rig.Ask(kColorQuestions);
        Peer::QuestionsStep(*rig.service, t0 + 202'000);
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"Claude asks") == 2 && rig.HtmlOf(rig.NewestHolding(L"Claude asks")).find(L"<at id=") == npos,
              "teams approval: a question that follows the notice within moments comes without a second alert");
        CHECK(rig.asks->Release(after, L"the test ends this dialog") && WorkerWrites(*rig.asks, after) == "{}", "teams approval: (the test closes the dialog)");
        Peer::QuestionsStep(*rig.service, t0 + 203'000);

        // 6. The card's Enter is the RAW key: the window is asked for it by its own word, and the answer says what it met.
        const size_t asksBefore = window->size();
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiEnter);
        rig.PollAndSend();
        CHECK(window->size() == asksBefore + 1 && window->back().action == Msg::kPressEnterKeyAction && !rig.OwnerEmojiOn(rig.root, T::kEmojiEnter),
              "teams enter: the card's Enter asks the hosting window for the raw key (not for /enter's checked Enter), and the emoji is consumed");
        Msg::RemoteEnterKeyAnswer pressed;
        pressed.result = Msg::RemoteEnterKeyResult::Pressed;
        pressed.screen = Msg::RemoteEnterKeyScreen::Menu;
        pressed.detail = L"1. Yes";
        window->back().reply(Msg::BuildRemoteEnterKeyReply(pressed));
        Peer::Drain(*rig.service);
        // (The approval notices of this thread name "the highlighted choice" too: the answer is looked for by its own first words.)
        const std::wstring met = rig.HtmlOf(rig.NewestHolding(L"Enter pressed into the menu or dialog"));
        CHECK(rig.channel->RepliesHolding(rig.root, L"Enter pressed into the menu or dialog") == 1 && met.find(L"the highlighted choice") != npos && met.find(L"1. Yes") != npos,
              "teams enter: the answer says that the key took the dialog's highlighted choice, and quotes it");
        // A second press within 3 s is refused before any window is asked.
        Peer::EnterKey(*rig.service, kSession);
        Peer::Drain(*rig.service);
        CHECK(window->size() == asksBefore + 1 && rig.channel->RepliesHolding(rig.root, L"An Enter went a moment ago") == 1, "teams enter: a second press within 3 s goes nowhere");
        // A window that wrote nothing gives the press back: the next one goes at once.
        Peer::ForgetRun(*rig.service);
        Peer::EnterKey(*rig.service, kSession);
        CHECK(window->size() == asksBefore + 2, "teams enter: (a later press asks the window)");
        Msg::RemoteEnterKeyAnswer busy;
        busy.result = Msg::RemoteEnterKeyResult::Busy;
        window->back().reply(Msg::BuildRemoteEnterKeyReply(busy));
        Peer::EnterKey(*rig.service, kSession);
        Peer::Drain(*rig.service);
        CHECK(window->size() == asksBefore + 3 && rig.channel->RepliesHolding(rig.root, L"again in a few seconds") == 1,
              "teams enter: a window that wrote nothing gives the press back, and the next one goes at once");
        // A parked tab reads no key: answered at once, with no window asked.
        SessionInfo parked = waiting;
        parked.started = false;
        rig.registry->Upsert(parked);
        Peer::ForgetRun(*rig.service);
        Peer::EnterKey(*rig.service, kSession);
        Peer::Drain(*rig.service);
        CHECK(window->size() == asksBefore + 3 && rig.channel->RepliesHolding(rig.root, L"is not running") == 1, "teams enter: a parked tab takes no key, and no window is asked");
    }

    // ===== M14: a new session's three steps and their defaults, the legend's commands, Search picks by emoji (TEAMS_CHANNEL.md §15.12) =====

    /// <summary>The second session of the steps' tests: it works in the folder the owner picks, in the named window.</summary>
    const std::wstring kOther = L"22222222-aaaa-bbbb-cccc-000000000002";
    /// <summary>A session that no tab hosts: the Search tests resume it.</summary>
    const std::wstring kClosed = L"33333333-aaaa-bbbb-cccc-000000000003";

    /// <summary>
    /// The windows of the PC for the steps' tests (the harness has none): what the census answers, every launch request
    /// that reached a window, and how a window answers one. The service's hooks hold it by a shared pointer, so it
    /// outlives the rig.
    /// </summary>
    struct WindowsStandIn
    {
        /// <summary>The fleet a window's new tab is made in (the rig's registry; set once the rig exists).</summary>
        std::shared_ptr<SessionRegistry> registry;
        /// <summary>The windows' strips, as the census answers them.</summary>
        std::vector<WindowCensus> census;
        /// <summary>How often the census was asked.</summary>
        int censusAsked{ 0 };
        /// <summary>Every launch request that reached the windows, in order (also the ones no window took).</summary>
        std::vector<RemoteLaunchRequest> asked;
        /// <summary>A window takes a request (false = the engine found no window for it: no answer follows).</summary>
        bool takes{ true };
        /// <summary>How the window that took a request answers it.</summary>
        RemoteLaunchResult result{ RemoteLaunchResult::Opened };
        /// <summary>The PC's words for a refusal (RemoteLaunchOutcome::detail).</summary>
        std::wstring detail;
        /// <summary>Why the PC can start no session now ("" = it can): what ServiceHooks::startBlocked answers.</summary>
        std::wstring blockedWhy;
    };

    /// <summary>The window-hosted seams a steps' test gives its service: the census, the answered launch, the PC's refusal.</summary>
    /// <param name="windows">The stand-in (held by the hooks).</param>
    /// <returns>The hooks.</returns>
    /// <exception cref="std::bad_alloc">If a hook cannot be stored.</exception>
    Msg::ServiceHooks WindowHooks(const std::shared_ptr<WindowsStandIn>& windows)
    {
        Msg::ServiceHooks hooks;
        hooks.launchAnswered = [windows](const RemoteLaunchRequest& req, RemoteLaunchReply reply) {
            windows->asked.push_back(req);
            if (!windows->takes)
            {
                return false; // no window took the request: no answer follows
            }
            RemoteLaunchOutcome outcome;
            outcome.result = windows->result;
            outcome.windowId = req.windowId;
            if (windows->result == RemoteLaunchResult::Opened)
            {
                // The window's new tab: a live session under the id the request names (a new session's own id, or the
                // session that is resumed), in the request's folder — in the registry before the answer, as in the app.
                SessionInfo s = MakeSession(req.newSessionId.empty() ? req.sessionId : req.newSessionId, SessionState::Idle);
                s.live = true;
                s.started = true;
                s.workingDir = req.dir;
                if (!req.title.empty())
                {
                    s.title = req.title;
                }
                windows->registry->Upsert(s);
                outcome.sessionId = s.id;
            }
            else
            {
                outcome.detail = windows->detail;
            }
            reply(outcome); // exactly once, here before the ask returns (RemoteLaunch.h allows it)
            return true;
        };
        hooks.windowCensus = [windows](uint32_t) {
            ++windows->censusAsked;
            return windows->census;
        };
        hooks.startBlocked = [windows]() { return windows->blockedWhy; };
        return hooks;
    }

    /// <summary>
    /// A rig whose PC has windows (the stand-in): a new post's steps run to a launch. The window step asks the census on
    /// the caller's thread (a test has no thread to wait for).
    /// </summary>
    /// <param name="windows">The stand-in.</param>
    /// <returns>The rig.</returns>
    /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
    Rig StepsRig(const std::shared_ptr<WindowsStandIn>& windows)
    {
        Rig rig{ 0, WindowHooks(windows) };
        windows->registry = rig.registry;
        Peer::SetCensusOnCaller(*rig.service, true);
        return rig;
    }

    /// <summary>One window of the stand-in's census.</summary>
    /// <param name="windowId">The window's record id.</param>
    /// <param name="name">The name the owner gave it ("" = unnamed).</param>
    /// <param name="lastActive">The window the owner used last.</param>
    /// <param name="tabs">Its tabs in strip order: {the session a tab hosts, the tab's title}.</param>
    /// <returns>The window.</returns>
    /// <exception cref="std::bad_alloc">If the window cannot be allocated.</exception>
    WindowCensus CensusWindow(const std::wstring& windowId, const std::wstring& name, bool lastActive, const std::vector<std::pair<std::wstring, std::wstring>>& tabs)
    {
        WindowCensus w;
        w.windowId = windowId;
        w.name = name;
        w.lastActive = lastActive;
        uint32_t index = 0;
        for (const auto& tab : tabs)
        {
            WindowTabInfo t;
            t.index = index++;
            t.sessionId = tab.first;
            t.title = tab.second;
            w.tabs.push_back(std::move(t));
        }
        return w;
    }

    /// <summary>The launch menu the model step reads in these tests: two models, and a preset when asked.</summary>
    /// <param name="withPreset">The menu lists the preset "@local".</param>
    /// <returns>The menu.</returns>
    /// <exception cref="std::bad_alloc">If the menu cannot be allocated.</exception>
    Msg::LaunchMenuInfo StepsMenu(bool withPreset)
    {
        Msg::LaunchMenuInfo info;
        info.entries = { { L"Opus 5.5", L"claude-opus-5-5" }, { L"Sonnet 5.5", L"claude-sonnet-5-5" } };
        if (withPreset)
        {
            info.entries.emplace_back(L"Local", L"@local");
        }
        return info;
    }

    /// <summary>
    /// The PC of the steps' tests: a second session that works in a folder, two windows — "window 1" with the rig's
    /// session, and "Research" with that second session, so the folder's newest tab is in Research — the launch menu
    /// with its preset, and "claude-opus-5-5" as the settings' model.
    /// </summary>
    /// <param name="rig">The rig (made by StepsRig).</param>
    /// <param name="windows">The stand-in.</param>
    /// <param name="folder">The folder the second session works in (the one the owner picks).</param>
    /// <exception cref="std::bad_alloc">If a part cannot be allocated.</exception>
    void SetUpTwoWindows(Rig& rig, WindowsStandIn& windows, const std::wstring& folder)
    {
        SessionInfo other = MakeSession(kOther, SessionState::Idle);
        other.live = true;
        other.started = true;
        other.workingDir = folder;
        other.title = L"importer";
        rig.registry->Upsert(other);
        windows.census = { CensusWindow(L"{w1}", L"", true, { { kSession, L"the first tab" } }), CensusWindow(L"{w2}", L"Research", false, { { kOther, L"importer" } }) };
        rig.service->SetLaunchMenuSource([](const std::wstring&) { return StepsMenu(true); });
        Peer::SetLaunchSettings(*rig.service, L"", L"claude-opus-5-5");
    }

    /// <summary>A message's HTML as it was sent ("" when the channel has no such message).</summary>
    /// <param name="rig">The rig.</param>
    /// <param name="messageId">The message.</param>
    /// <returns>The HTML.</returns>
    /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
    std::wstring HtmlOf(const Rig& rig, const std::wstring& messageId)
    {
        const auto post = rig.channel->Get(messageId);
        return post ? post->html : std::wstring{};
    }

    /// <summary>The owner types a reply under a post, in the Teams client; then one poll, and every write it queued.</summary>
    /// <param name="rig">The rig.</param>
    /// <param name="post">The post.</param>
    /// <param name="words">The reply's words (plain: they are put in a paragraph).</param>
    /// <returns>The reply's id.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be stored.</exception>
    std::wstring TypeUnder(Rig& rig, const std::wstring& post, const std::wstring& words)
    {
        const std::wstring reply = rig.channel->UserReplies(post, kOwner, L"<p>" + words + L"</p>");
        rig.PollAndSend();
        return reply;
    }

    /// <summary>
    /// The owner sets a number emoji on the reply under a post that holds some words (a step); then one poll, and every
    /// write it queued.
    /// </summary>
    /// <param name="rig">The rig.</param>
    /// <param name="post">The post.</param>
    /// <param name="words">Words of the reply (a step's question).</param>
    /// <param name="number">The number, 1 to 10.</param>
    /// <returns>The reply's id ("" when no reply holds the words: no emoji was set).</returns>
    /// <exception cref="std::bad_alloc">If the reaction cannot be stored.</exception>
    std::wstring TapOn(Rig& rig, const std::wstring& post, std::wstring_view words, int number)
    {
        const std::wstring step = rig.ReplyHolding(post, words);
        if (!step.empty())
        {
            rig.channel->UserReacts(step, kOwner, T::KeycapEmoji(number));
        }
        rig.PollAndSend();
        return step;
    }

    /// <summary>The steps of a new session that wait under one post (their watches), as the state has them.</summary>
    /// <param name="service">The service.</param>
    /// <param name="post">The post.</param>
    /// <returns>The watches' data, in the state's order.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    std::vector<T::WizardData> StepsWaiting(T::TeamsService& service, const std::wstring& post)
    {
        std::vector<T::WizardData> steps;
        const T::ChannelState state = Peer::State(service);
        for (const T::Watched& w : state.watched)
        {
            if (w.kind == T::MessageKind::Step && w.rootId == post && !T::IsSearchAnswerPayload(w.payload))
            {
                steps.push_back(T::ParseWizardPayload(w.payload));
            }
        }
        return steps;
    }

    /// <summary>The search answers the service watches for the owner's number emoji.</summary>
    /// <param name="service">The service.</param>
    /// <returns>The answers' ids, in the state's order.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    std::vector<std::wstring> WatchedSearchAnswers(T::TeamsService& service)
    {
        std::vector<std::wstring> answers;
        const T::ChannelState state = Peer::State(service);
        for (const T::Watched& w : state.watched)
        {
            if (w.kind == T::MessageKind::Step && T::IsSearchAnswerPayload(w.payload))
            {
                answers.push_back(w.messageId);
            }
        }
        return answers;
    }

    /// <summary>The texts of the prompts from Teams in one session's queue, in the queue's order.</summary>
    /// <param name="registry">The fleet.</param>
    /// <param name="sessionId">The session.</param>
    /// <returns>The texts (empty for a session the fleet does not know).</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    std::vector<std::wstring> TeamsPromptsOf(const std::shared_ptr<SessionRegistry>& registry, const std::wstring& sessionId)
    {
        std::vector<std::wstring> texts;
        if (const auto s = registry->Get(sessionId))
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

    /// <summary>38. A new post is opened in THREE steps: the folder, the model, the window (TEAMS_CHANNEL.md §15.12, D-C16).</summary>
    void TestNewSessionThreeSteps()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const std::wstring folder = ScratchFolder(L"m14_steps");
        {
            const auto windows = std::make_shared<WindowsStandIn>();
            Rig rig = StepsRig(windows);
            SetUpTwoWindows(rig, *windows, folder);

            // The post: its folder step, and nothing asked of a window yet.
            const std::wstring post = rig.channel->UserPosts(kOwner, L"<p>build the importer</p>");
            rig.PollAndSend();
            const std::wstring folderStep = rig.ReplyHolding(post, L"Which folder?");
            CHECK(!folderStep.empty() && HtmlOf(rig, folderStep).find(L"reply 1d, 7d, 14d, 1m or 3m first") != npos && StepsWaiting(*rig.service, post).size() == 1 &&
                      windows->asked.empty() && windows->censusAsked == 0,
                  "teams steps: a new post gets its folder step, which says how a pick is kept as the default");

            // The folder, typed (the harness has no folder that is sure to be listed): the model step follows.
            TypeUnder(rig, post, folder);
            const std::wstring modelStep = rig.ReplyHolding(post, L"Which model?");
            const std::wstring modelHtml = HtmlOf(rig, modelStep);
            CHECK(!modelStep.empty() && modelHtml.find(T::KeycapEmoji(1) + L" Default (claude-opus-5-5)") != npos && modelHtml.find(T::KeycapEmoji(3) + L" Sonnet 5.5") != npos &&
                      modelHtml.find(T::KeycapEmoji(4) + L" preset Local") != npos,
                  "teams steps: a typed folder that exists is taken, and the model step lists the settings' model, the menu's models and its preset");
            const std::vector<T::WizardData> atModel = StepsWaiting(*rig.service, post);
            CHECK(atModel.size() == 1 && atModel[0].step == T::WizardStep::Model && atModel[0].folder == folder && atModel[0].models.size() == 4 && atModel[0].prompt == L"build the importer",
                  "teams steps: one step waits at a time, and its watch carries what the post took so far");

            // The model, by its number: the emoji is consumed, the windows are asked, the window step follows.
            TapOn(rig, post, L"Which model?", 3);
            const std::wstring windowStep = rig.ReplyHolding(post, L"Which window?");
            const std::wstring windowHtml = HtmlOf(rig, windowStep);
            CHECK(!rig.OwnerEmojiOn(modelStep, T::KeycapEmoji(3)) && windows->censusAsked == 1 && !windowStep.empty(), "teams steps: the model's number is consumed, and the windows are asked once");
            CHECK(windowHtml.find(T::KeycapEmoji(1) + L" The default: Research (window 2)") != npos && windowHtml.find(L"the newest tab in") != npos &&
                      windowHtml.find(T::KeycapEmoji(2) + L" window 1") != npos && windowHtml.find(T::KeycapEmoji(3) + L" Research (window 2)") != npos &&
                      windowHtml.find(L"Sonnet 5.5") != npos,
                  "teams steps: the window step names the model taken and lists the default first (the window of the folder's newest tab), then every window");
            CHECK(windows->asked.empty(), "teams steps: nothing is launched before the last step");

            // The window: the launch is asked of that window, right after the folder's newest tab, with the model.
            TapOn(rig, post, L"Which window?", 1);
            CHECK(windows->asked.size() == 1, "teams steps: the window's pick asks a window for the session, once");
            if (windows->asked.size() == 1)
            {
                const RemoteLaunchRequest req = windows->asked[0]; // a copy: a later request would move the list
                CHECK(req.kind == RemoteLaunchRequest::Kind::NewSession && req.dir == folder && req.model == L"claude-sonnet-5-5" && req.windowId == L"{w2}" &&
                          req.afterSessionId == kOther && !req.newSessionId.empty(),
                      "teams steps: the request names the folder, the model, the window and the tab the new one opens after");
                const std::wstring opening = HtmlOf(rig, rig.ReplyHolding(post, L"Opening a session in"));
                // "your default": the words of a default's line (the folder's own path may hold any word).
                CHECK(opening.find(L"Sonnet 5.5 \u00B7 Research (window 2)") != npos && opening.find(L"your default") == npos && opening.find(L"/defaults") == npos,
                      "teams steps: the opening reply names the model and the window, and no default (none is in use)");
                Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
                Peer::Drain(*rig.service);
                const T::ChannelState bound = Peer::State(*rig.service);
                const auto thread = bound.threads.find(req.newSessionId);
                CHECK(thread != bound.threads.end() && thread->second.rootId == post && thread->second.firstPrompt == L"build the importer",
                      "teams steps: the post becomes the new session's thread, with its words kept as the first prompt");
                const std::vector<std::wstring> prompts = TeamsPromptsOf(rig.registry, req.newSessionId);
                CHECK(prompts.size() == 1 && prompts[0] == L"build the importer", "teams steps: and its words are the session's first prompt");
                CHECK(bound.newSessionDefaults.folder.untilMs == 0 && bound.newSessionDefaults.model.untilMs == 0 && bound.newSessionDefaults.window.untilMs == 0,
                      "teams steps: a pick with no period before it sets no default");
                // The thread's own read takes none of the step's replies for a prompt, and a late tap does nothing.
                rig.PollAndSend();
                TapOn(rig, post, L"Which window?", 2);
                CHECK(TeamsPromptsOf(rig.registry, req.newSessionId).size() == 1 && windows->asked.size() == 1 && StepsWaiting(*rig.service, post).empty(),
                      "teams steps: the typed folder is no prompt of the new session, and a second tap on a step that ended launches nothing");
            }
        }
        RemoveScratchFolder(folder);
    }

    /// <summary>39. A period before a pick keeps the pick as its step's default, and a default takes its step (TEAMS_CHANNEL.md §15.12, D-C16).</summary>
    void TestNewSessionDefaults()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const int64_t day = 24LL * 3'600'000;
        const std::wstring folder = ScratchFolder(L"m14_defaults");
        {
            const auto windows = std::make_shared<WindowsStandIn>();
            Rig rig = StepsRig(windows);
            SetUpTwoWindows(rig, *windows, folder);

            // The folder step: "7d", then the folder (two replies that one poll reads, oldest first).
            const std::wstring post = rig.channel->UserPosts(kOwner, L"<p>build the importer</p>");
            rig.PollAndSend();
            const int64_t before = T::TeamsNowMs();
            const std::wstring week = rig.channel->UserReplies(post, kOwner, L"<p>7d</p>");
            TypeUnder(rig, post, folder);
            const int64_t after = T::TeamsNowMs();
            const T::NewSessionDefault folderDefault = Peer::State(*rig.service).newSessionDefaults.folder;
            CHECK(folderDefault.value == folder && folderDefault.untilMs >= before + 7 * day && folderDefault.untilMs <= after + 7 * day,
                  "teams defaults: a period written before the pick keeps the pick as that step's default for that long");
            CHECK(rig.OwnerEmojiOn(week, T::kEmojiDone) && rig.channel->RepliesHolding(post, L"Which model?") == 1,
                  "teams defaults: the period is acknowledged by the done emoji on the owner's reply, with no post of its own");

            // The model step: "1d" and the number emoji, both before the next poll. The emoji is found first and applied
            // after the replies were read, so the period still counts.
            rig.channel->UserReplies(post, kOwner, L"<p>1d</p>");
            TapOn(rig, post, L"Which model?", 2);
            const T::NewSessionDefault modelDefault = Peer::State(*rig.service).newSessionDefaults.model;
            CHECK(modelDefault.value == L"claude-opus-5-5" && modelDefault.label == L"Opus 5.5" && modelDefault.untilMs >= before + day && modelDefault.untilMs <= T::TeamsNowMs() + day,
                  "teams defaults: a period and the emoji that follows it, read by one poll, still make the default");

            // The window step: "3m", then the first line — the RULE is kept, not the window it names today.
            rig.channel->UserReplies(post, kOwner, L"<p>3m</p>");
            TapOn(rig, post, L"Which window?", 1);
            const T::NewSessionDefault windowDefault = Peer::State(*rig.service).newSessionDefaults.window;
            CHECK(windowDefault.value.empty() && windowDefault.untilMs >= before + 90 * day && windowDefault.label == L"the window of the folder's newest open tab",
                  "teams defaults: the window step's first line is kept as the rule (the window of the folder's newest tab), for the longest period");
            const std::wstring opening = HtmlOf(rig, rig.ReplyHolding(post, L"Opening a session in"));
            CHECK(opening.find(L"Folder: kept as your default until ") != npos && opening.find(L"Model: kept as your default until ") != npos &&
                      opening.find(L"Window: kept as your default until ") != npos && opening.find(L"/defaults") != npos,
                  "teams defaults: the opening reply names each default this post made, and where they are shown and ended");
            CHECK(windows->asked.size() == 1, "teams defaults: (the first post's session is asked for)");
            Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
            Peer::Drain(*rig.service);

            // The next post: no step is asked. One poll takes the three defaults and asks a window.
            const std::wstring next = rig.channel->UserPosts(kOwner, L"<p>ship the exporter</p>");
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(next, L"Which") == 0 && rig.channel->Replies(next).size() == 1 && StepsWaiting(*rig.service, next).empty(),
                  "teams defaults: while the three defaults run, a new post is asked nothing");
            const std::wstring nextOpening = HtmlOf(rig, rig.ReplyHolding(next, L"Opening a session in"));
            CHECK(nextOpening.find(L"Folder: your default, until ") != npos && nextOpening.find(L"Model: your default, until ") != npos &&
                      nextOpening.find(L"Window: your default, until ") != npos && nextOpening.find(L"Opus 5.5 \u00B7 Research (window 2)") != npos,
                  "teams defaults: its opening reply names each default it took, with its end");
            CHECK(windows->asked.size() == 2, "teams defaults: and a window is asked for its session");
            if (windows->asked.size() == 2)
            {
                const RemoteLaunchRequest req = windows->asked[1]; // a copy: a later request would move the list
                CHECK(req.dir == folder && req.model == L"claude-opus-5-5" && req.windowId == L"{w2}" && req.afterSessionId == kOther,
                      "teams defaults: the request carries the default folder, the default model, and the window the rule names for this post");
                Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
                Peer::Drain(*rig.service);
                const std::vector<std::wstring> prompts = TeamsPromptsOf(rig.registry, req.newSessionId);
                CHECK(prompts.size() == 1 && prompts[0] == L"ship the exporter" && Peer::State(*rig.service).threads.count(req.newSessionId) == 1,
                      "teams defaults: the post is the session's thread, and its words the first prompt");
            }
            // The defaults are in the state as it is saved: a restart keeps them.
            const auto saved = T::ChannelStateFromJson(T::ChannelStateToJson(Peer::State(*rig.service)));
            CHECK(saved && saved->newSessionDefaults.folder.value == folder && saved->newSessionDefaults.model.value == L"claude-opus-5-5" && saved->newSessionDefaults.window.untilMs != 0,
                  "teams defaults: the defaults are part of the saved state");
        }
        RemoveScratchFolder(folder);
    }

    /// <summary>40. A default that names something gone ENDS, and the PC's refusals are said under the post (TEAMS_CHANNEL.md §15.12).</summary>
    void TestNewSessionDefaultsEndAndRefusals()
    {
        const int64_t day = 24LL * 3'600'000;
        const std::wstring folder = ScratchFolder(L"m14_gone");
        {
            const auto windows = std::make_shared<WindowsStandIn>();
            Rig rig = StepsRig(windows);
            SetUpTwoWindows(rig, *windows, folder);
            const int64_t now = T::TeamsNowMs();
            const std::wstring gone = folder + L"\\no-such-folder";

            // Three defaults, each naming something that is not there: a folder that is gone, a preset the menu lost,
            // a window that closed.
            Peer::EditState(*rig.service, [&](T::ChannelState& st) {
                T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Folder, gone, gone, now, 7 * day);
                T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Model, L"@local", L"preset Local", now, 7 * day);
                T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Window, L"{closed}", L"Old window", now, 7 * day);
            });
            rig.service->SetLaunchMenuSource([](const std::wstring&) { return StepsMenu(false); });
            const std::wstring post = rig.channel->UserPosts(kOwner, L"<p>build the importer</p>");
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(post, L"is not there any more: its default ended") == 1 && rig.channel->RepliesHolding(post, L"Which folder?") == 1 &&
                      Peer::State(*rig.service).newSessionDefaults.folder.untilMs == 0,
                  "teams defaults: a default folder that is gone ends, is said, and the folder step is asked");
            TypeUnder(rig, post, folder);
            CHECK(rig.channel->RepliesHolding(post, L"is no longer in the launch menu: its default ended") == 1 && rig.channel->RepliesHolding(post, L"Which model?") == 1 &&
                      Peer::State(*rig.service).newSessionDefaults.model.untilMs == 0,
                  "teams defaults: a default preset that the launch menu lost ends, is said, and the model step is asked");
            TapOn(rig, post, L"Which model?", 1);
            CHECK(rig.channel->RepliesHolding(post, L"is not open any more: its default ended") == 1 && rig.channel->RepliesHolding(post, L"Which window?") == 1 &&
                      Peer::State(*rig.service).newSessionDefaults.window.untilMs == 0 && windows->asked.empty(),
                  "teams defaults: a default window that closed ends, is said, and the window step is asked");

            // A window the owner NAMED is that window while it is open (the new tab goes to the strip's end there: that
            // window has no tab of the folder), and the settings' model is kept as a RULE. Both take their steps.
            Peer::EditState(*rig.service, [&](T::ChannelState& st) {
                T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Window, L"{w1}", L"window 1", now, 7 * day);
                T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Model, L"", std::wstring{ T::kWizardSettingsModelDefaultLabel }, now, 7 * day);
            });
            const std::wstring named = rig.channel->UserPosts(kOwner, L"<p>ship the exporter</p>");
            rig.PollAndSend();
            TypeUnder(rig, named, folder);
            CHECK(windows->asked.size() == 1 && rig.channel->RepliesHolding(named, L"Which model?") == 0 && rig.channel->RepliesHolding(named, L"Which window?") == 0,
                  "teams defaults: a default window that is open, and the settings' model as a default, take their steps");
            if (windows->asked.size() == 1)
            {
                CHECK(windows->asked[0].windowId == L"{w1}" && windows->asked[0].afterSessionId.empty() && windows->asked[0].model.empty(),
                      "teams defaults: the request names that window; the settings' model is no model id");
                CHECK(HtmlOf(rig, rig.ReplyHolding(named, L"Opening a session in")).find(L"Default (claude-opus-5-5) \u00B7 window 1") != std::wstring::npos,
                      "teams defaults: the opening reply names the model that the settings name today");
            }
            Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
            Peer::Drain(*rig.service);

            // The PC can start no session: said under the post with the PC's own reason, once, and no step is asked.
            windows->blockedWhy = L"PowerShell 7 is not installed on this PC.";
            const std::wstring blocked = rig.channel->UserPosts(kOwner, L"<p>rename the module</p>");
            rig.PollAndSend();
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(blocked, L"PowerShell 7 is not installed on this PC.") == 1 && rig.channel->Replies(blocked).size() == 1 &&
                      rig.channel->RepliesHolding(blocked, L"Write a new post when that is fixed") == 1 && Peer::State(*rig.service).doneRoots.count(blocked) == 1,
                  "teams steps: a PC that can start no session says why under the post, once, and asks no step");

            // The same refusal when it comes between the steps and the launch (the model and the window are taken by
            // their defaults, so the typed folder is the last pick before the launch).
            windows->blockedWhy.clear();
            const std::wstring late = rig.channel->UserPosts(kOwner, L"<p>tidy the tests</p>");
            rig.PollAndSend();
            windows->blockedWhy = L"PowerShell 7 is not installed on this PC.";
            TypeUnder(rig, late, folder);
            CHECK(rig.channel->RepliesHolding(late, L"PowerShell 7 is not installed on this PC.") == 1 && windows->asked.size() == 1,
                  "teams steps: a PC that stopped starting sessions while the steps were asked refuses at the launch");
            windows->blockedWhy.clear();

            // No window takes the request (the picked window closed since the census).
            windows->takes = false;
            const std::wstring untaken = rig.channel->UserPosts(kOwner, L"<p>update the docs</p>");
            rig.PollAndSend();
            TypeUnder(rig, untaken, folder);
            CHECK(windows->asked.size() == 2 && rig.channel->RepliesHolding(untaken, L"That window could not open the session") == 1,
                  "teams steps: a request that no window takes is said under the post");
            windows->takes = true;

            // The window answers that the launch failed: its words go under the post, and the post is no thread.
            windows->result = RemoteLaunchResult::Failed;
            windows->detail = L"the tab could not be made";
            const std::wstring failed = rig.channel->UserPosts(kOwner, L"<p>profile the start</p>");
            rig.PollAndSend();
            TypeUnder(rig, failed, folder);
            Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
            Peer::Drain(*rig.service);
            CHECK(windows->asked.size() == 3 && rig.channel->RepliesHolding(failed, L"The new session did not start.") == 1, "teams steps: a launch that the window refused is said under the post");
            if (windows->asked.size() == 3)
            {
                CHECK(Peer::State(*rig.service).threads.count(windows->asked[2].newSessionId) == 0, "teams steps: and the post is no session's thread");
            }
            windows->result = RemoteLaunchResult::Opened;

            // Words from Teams switched off between the steps and the launch: the last gate holds the post's words.
            // (The model's default is ended first, so the model step is asked and its emoji is the last pick.)
            Peer::EditState(*rig.service, [](T::ChannelState& st) { T::StopNewSessionDefault(st.newSessionDefaults, T::WizardStep::Model); });
            const std::wstring gated = rig.channel->UserPosts(kOwner, L"<p>write the changelog</p>");
            rig.PollAndSend();
            TypeUnder(rig, gated, folder);
            Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
            TapOn(rig, gated, L"Which model?", 1);
            CHECK(windows->asked.size() == 3 && rig.channel->RepliesHolding(gated, L"Sessions are not opened from Teams") == 1,
                  "teams steps: with words from Teams switched off before the launch, no window is asked, and the post hears why");
        }
        RemoveScratchFolder(folder);
    }

    /// <summary>41. A typed model, a window's name, a restart in the middle, one window, no window (TEAMS_CHANNEL.md §15.12).</summary>
    void TestNewSessionTypedPicks()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const std::wstring folder = ScratchFolder(L"m14_typed");
        {
            const auto windows = std::make_shared<WindowsStandIn>();
            Rig rig = StepsRig(windows);
            SetUpTwoWindows(rig, *windows, folder);
            const std::wstring post = rig.channel->UserPosts(kOwner, L"<p>build the importer</p>");
            rig.PollAndSend();
            TypeUnder(rig, post, folder);

            // The model step: "/model" with no id is told why; a bare word is not taken for a model.
            const std::wstring bare = TypeUnder(rig, post, L"/model");
            CHECK(rig.channel->RepliesHolding(post, L"Send a model id") == 1 && rig.channel->RepliesHolding(post, L"Which window?") == 0,
                  "teams steps: /model with no id says what to send, and the step waits");
            const size_t repliesBefore = rig.channel->Replies(post).size();
            TypeUnder(rig, post, L"sonnet");
            CHECK(rig.channel->Replies(post).size() == repliesBefore + 1 && rig.channel->RepliesHolding(post, L"Which window?") == 0,
                  "teams steps: a bare word under the model step is not taken for a model (only /model <id> is)");
            const std::vector<T::WizardData> waiting = StepsWaiting(*rig.service, post);
            const auto bareReply = rig.channel->Get(bare);
            CHECK(waiting.size() == 1 && bareReply && waiting[0].readToMs > bareReply->createdMs, "teams steps: the step's watch keeps how far the owner's replies were read");

            // A restart in the middle: the step is known from its watch, and no reply is read a second time.
            rig.Restart();
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(post, L"Send a model id") == 1 && StepsWaiting(*rig.service, post).size() == 1,
                  "teams steps: after a restart the step still waits, and the replies it read are not read again");
            TypeUnder(rig, post, L"/model claude-haiku-5-5");
            const std::wstring windowStep = rig.ReplyHolding(post, L"Which window?");
            CHECK(!windowStep.empty() && HtmlOf(rig, windowStep).find(L"claude-haiku-5-5") != npos, "teams steps: /model <id> takes a model that the step did not list");

            // The window, by its own name (in any case).
            TypeUnder(rig, post, L"research");
            CHECK(windows->asked.size() == 1, "teams steps: a window's name typed under the window step picks it");
            if (windows->asked.size() == 1)
            {
                CHECK(windows->asked[0].model == L"claude-haiku-5-5" && windows->asked[0].windowId == L"{w2}" && windows->asked[0].afterSessionId == kOther && windows->asked[0].dir == folder,
                      "teams steps: the request carries the typed model and the named window");
            }
            Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
            Peer::Drain(*rig.service);

            // A preset is typed by its "@name": one the launch menu does not list is told, one it lists is taken — as
            // the MENU spells it. And with one window nothing is asked: the tab is asked for there.
            windows->census = { CensusWindow(L"{w1}", L"", true, { { kSession, L"the first tab" } }) };
            const std::wstring single = rig.channel->UserPosts(kOwner, L"<p>ship the exporter</p>");
            rig.PollAndSend();
            TypeUnder(rig, single, folder);
            TypeUnder(rig, single, L"/model @nope");
            CHECK(rig.channel->RepliesHolding(single, L"No preset @nope is in the launch menu") == 1 && windows->asked.size() == 1 && StepsWaiting(*rig.service, single).size() == 1,
                  "teams steps: a typed preset that the launch menu does not list is told, and the step waits");
            TypeUnder(rig, single, L"/model @LOCAL");
            CHECK(windows->asked.size() == 2 && rig.channel->RepliesHolding(single, L"Which window?") == 0, "teams steps: with one window the window step is not asked");
            if (windows->asked.size() == 2)
            {
                CHECK(windows->asked[1].windowId == L"{w1}" && windows->asked[1].model == L"@local",
                      "teams steps: the session is asked for in that window, with the preset as the launch menu spells it");
                CHECK(HtmlOf(rig, rig.ReplyHolding(single, L"Opening a session in")).find(L"preset Local") != npos, "teams steps: and the opening reply names the preset by the menu's name");
            }
            Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
            Peer::Drain(*rig.service);

            // No window answered the census: the PC's own choice of window, as before the window step.
            windows->census.clear();
            const std::wstring none = rig.channel->UserPosts(kOwner, L"<p>rename the module</p>");
            rig.PollAndSend();
            TypeUnder(rig, none, folder);
            TapOn(rig, none, L"Which model?", 2);
            CHECK(windows->asked.size() == 3 && rig.channel->RepliesHolding(none, L"Which window?") == 0, "teams steps: with no window that answered the window step is not asked either");
            if (windows->asked.size() == 3)
            {
                CHECK(windows->asked[2].windowId.empty() && windows->asked[2].afterSessionId.empty() && windows->asked[2].model == L"claude-opus-5-5",
                      "teams steps: the request names no window (the PC's own choice), and the model picked");
            }
            Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
            Peer::Drain(*rig.service);

            // A post the owner deletes while its step waits: the step ends with it.
            const std::wstring deleted = rig.channel->UserPosts(kOwner, L"<p>an idea I dropped</p>");
            rig.PollAndSend();
            CHECK(StepsWaiting(*rig.service, deleted).size() == 1, "teams steps: (the post's folder step waits)");
            rig.channel->UserDeletes(deleted);
            rig.PollAndSend();
            CHECK(StepsWaiting(*rig.service, deleted).empty() && windows->asked.size() == 3, "teams steps: a deleted post's step ends, and nothing is opened for it");
        }
        RemoveScratchFolder(folder);
    }

    /// <summary>42. The owner's commands under the LEGEND: /defaults, /defaults stop, /status, /help (TEAMS_CHANNEL.md §15.12).</summary>
    void TestLegendCommands()
    {
        const int64_t day = 24LL * 3'600'000;
        Rig rig;
        const std::wstring legend = rig.channel->UserPosts(kOwner, L"\u2699\uFE0F <b>the legend</b>");
        const int64_t now = T::TeamsNowMs();
        Peer::EditState(*rig.service, [&](T::ChannelState& st) {
            st.legendId = legend;
            T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Folder, L"C:\\src\\app", L"C:\\src\\app", now, 7 * day);
            T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Model, L"claude-opus-5-5", L"Opus 5.5", now, day);
        });

        // A command that was written 11 minutes ago, by Graph's clock, is not run now. It is read once.
        rig.channel->UserReplies(legend, kOwner, L"<p>/defaults stop all</p>", rig.channel->Clock() - 11 * 60'000);
        rig.PollAndSend();
        const T::ChannelState afterOld = Peer::State(*rig.service);
        CHECK(afterOld.newSessionDefaults.folder.untilMs != 0 && afterOld.newSessionDefaults.model.untilMs != 0 && afterOld.legendReadToMs > 0 &&
                  rig.channel->RepliesHolding(legend, L"Ended.") == 0,
              "teams legend: a command that is 11 minutes old ends no default; it is read once");

        // /defaults: the running defaults, answered once.
        rig.channel->UserReplies(legend, kOwner, L"<p>/defaults</p>");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(legend, L"Folder: C:\\src\\app until ") == 1 && rig.channel->RepliesHolding(legend, L"Model: Opus 5.5 until ") == 1,
              "teams legend: /defaults under the legend lists the running defaults and their ends");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(legend, L"Folder: C:\\src\\app until ") == 1, "teams legend: a command is answered once");

        // /defaults stop: one step, the same step again, then all.
        rig.channel->UserReplies(legend, kOwner, L"<p>/defaults stop folder</p>");
        rig.PollAndSend();
        const T::ChannelState afterStop = Peer::State(*rig.service);
        CHECK(afterStop.newSessionDefaults.folder.untilMs == 0 && afterStop.newSessionDefaults.model.untilMs != 0 && rig.channel->RepliesHolding(legend, L"Ended.") == 1,
              "teams legend: /defaults stop folder ends that default and leaves the others");
        rig.channel->UserReplies(legend, kOwner, L"<p>/defaults stop folder</p>");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(legend, L"No such default was set.") == 1, "teams legend: a second stop says that none was set");
        rig.channel->UserReplies(legend, kOwner, L"<p>/Defaults Stop All</p>");
        rig.PollAndSend();
        CHECK(Peer::State(*rig.service).newSessionDefaults.model.untilMs == 0 && rig.channel->RepliesHolding(legend, L"Ended.") == 2 &&
                  rig.channel->RepliesHolding(legend, L"None runs") == 1,
              "teams legend: /defaults stop all ends the rest, and the report then says that every step is asked");

        // The usage, the status, the help, another command.
        rig.channel->UserReplies(legend, kOwner, L"<p>/defaults please</p>");
        rig.PollAndSend();
        rig.channel->UserReplies(legend, kOwner, L"<p>/status</p>");
        rig.PollAndSend();
        rig.channel->UserReplies(legend, kOwner, L"<p>/help</p>");
        rig.PollAndSend();
        rig.channel->UserReplies(legend, kOwner, L"<p>/retitle the importer</p>");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(legend, L"Usage: /defaults") == 1 && rig.channel->RepliesHolding(legend, L"\U0001F4CA") == 1 &&
                  rig.channel->RepliesHolding(legend, L"/retitle does nothing under the legend") == 1,
              "teams legend: /defaults with other words gets the usage, /status the connector's status, another command its own answer");
        CHECK(rig.channel->RepliesHolding(legend, L"Under the legend") == 2, "teams legend: /help lists the commands, and so does the answer to another command");

        // Words that are no command are the owner's own note.
        const size_t repliesBefore = rig.channel->Replies(legend).size();
        rig.channel->UserReplies(legend, kOwner, L"<p>a note to myself</p>");
        rig.PollAndSend();
        CHECK(rig.channel->Replies(legend).size() == repliesBefore + 1, "teams legend: words under the legend that are no command are left alone");

        // With words from Teams switched off, a command is answered with one line and does nothing.
        Peer::EditState(*rig.service, [&](T::ChannelState& st) { T::SetNewSessionDefault(st.newSessionDefaults, T::WizardStep::Window, L"", L"the rule", now, day); });
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
        rig.channel->UserReplies(legend, kOwner, L"<p>/defaults stop all</p>");
        rig.PollAndSend();
        CHECK(Peer::State(*rig.service).newSessionDefaults.window.untilMs != 0 && rig.channel->RepliesHolding(legend, L"Commands from Teams are switched off") == 1,
              "teams legend: with words from Teams switched off a command does nothing, and is told so");
        CHECK(rig.PromptsFromTeams().empty(), "teams legend: nothing written under the legend reached a session");
    }

    /// <summary>43. A number emoji on the newest search answer picks that session (TEAMS_CHANNEL.md §15.12).</summary>
    void TestSearchPicksByEmoji()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const auto windows = std::make_shared<WindowsStandIn>();
        Rig rig = StepsRig(windows);
        // Words typed in the Search thread are read only when they were written in this run, by Graph's clock. The
        // stand-in's clock moves a second at every write, far faster than the PC's, so the run is said to be an hour old.
        Peer::SetStartedMs(*rig.service, T::TeamsNowMs() - 3'600'000);
        const std::wstring search = rig.channel->UserPosts(kOwner, L"\u2699\uFE0F <b>Search</b>");
        Peer::EditState(*rig.service, [&search](T::ChannelState& st) { st.searchId = search; });
        rig.PollAndSend();

        // An answer that lists an open session and a closed one: it is watched for the owner's number emoji.
        Msg::SearchRow openRow;
        openRow.sessionId = kSession;
        openRow.title = L"the session";
        openRow.dir = L"K:\\x";
        openRow.prompts = 3;
        Msg::SearchRow closedRow;
        closedRow.sessionId = kClosed;
        closedRow.title = L"closed one";
        closedRow.dir = L"C:\\src\\closed";
        Msg::SearchBridgeEvent first;
        first.kind = Msg::SearchBridgeEvent::Kind::Answer;
        first.text = L"Two fit.";
        first.rows = { openRow, closedRow };
        Peer::SearchEvent(*rig.service, first);
        Peer::Drain(*rig.service);
        const std::wstring answer1 = rig.ReplyHolding(search, L"Two fit.");
        CHECK(!answer1.empty() && WatchedSearchAnswers(*rig.service) == std::vector<std::wstring>{ answer1 } && Peer::SearchRows(*rig.service) == 2 &&
                  HtmlOf(rig, answer1).find(L"react with its number") != npos,
              "teams search: an answer that lists sessions is watched for the owner's number emoji, and says so");

        // 1: the open session is named. The emoji is consumed and the answer stays watched.
        rig.channel->UserReacts(answer1, kOwner, T::KeycapEmoji(1));
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(search, L"is open in a tab") == 1 && !rig.OwnerEmojiOn(answer1, T::KeycapEmoji(1)) &&
                  WatchedSearchAnswers(*rig.service) == std::vector<std::wstring>{ answer1 },
              "teams search: a number emoji picks that session; the emoji is consumed and the answer takes further picks");

        // 2: the closed session is resumed into a tab.
        rig.channel->UserReacts(answer1, kOwner, T::KeycapEmoji(2));
        rig.PollAndSend();
        CHECK(windows->asked.size() == 1 && rig.channel->RepliesHolding(search, L"Resuming") == 1, "teams search: a closed session's number asks a window to resume it");
        if (windows->asked.size() == 1)
        {
            CHECK(windows->asked[0].kind == RemoteLaunchRequest::Kind::Resume && windows->asked[0].sessionId == kClosed && windows->asked[0].dir == L"C:\\src\\closed",
                  "teams search: the request is a resume of that session in its folder");
        }
        Peer::SettleLaunchAnswers(*rig.service, T::TeamsNowMs());
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(search, L"Resumed") == 1, "teams search: and the Search thread hears that it opened");

        // A number the answer did not list is told; a feeling is left alone.
        rig.channel->UserReacts(answer1, kOwner, T::KeycapEmoji(3));
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(search, L"No session 3 in the last answer") == 1, "teams search: a number the answer did not list is told");
        const size_t repliesBefore = rig.channel->Replies(search).size();
        rig.channel->UserReacts(answer1, kOwner, L"\U0001F44D");
        rig.PollAndSend();
        CHECK(rig.channel->Replies(search).size() == repliesBefore && rig.OwnerEmojiOn(answer1, L"\U0001F44D"), "teams search: an emoji that is no number is left on the answer");

        // With emoji actions only, an emoji still picks; a typed number is words, and is refused.
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
        rig.channel->UserReacts(answer1, kOwner, T::KeycapEmoji(1));
        rig.channel->UserReplies(search, kOwner, L"<p>2</p>");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(search, L"is open in a tab") == 2 && rig.channel->RepliesHolding(search, L"Requests from Teams are switched off") == 1 &&
                  windows->asked.size() == 1,
              "teams search: with emoji actions only, the emoji still picks and the typed number does not");
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::All);

        // A newer answer: it is the watched one, and an emoji on the answer before it picks nothing.
        Msg::SearchBridgeEvent second;
        second.kind = Msg::SearchBridgeEvent::Kind::Answer;
        second.text = L"One fits.";
        second.rows = { openRow };
        Peer::SearchEvent(*rig.service, second);
        Peer::Drain(*rig.service);
        const std::wstring answer2 = rig.ReplyHolding(search, L"One fits.");
        CHECK(!answer2.empty() && WatchedSearchAnswers(*rig.service) == std::vector<std::wstring>{ answer2 } && Peer::SearchRows(*rig.service) == 1,
              "teams search: a newer answer is the watched one (the older answer's rows are gone)");
        const size_t beforeOld = rig.channel->Replies(search).size();
        rig.channel->UserReacts(answer1, kOwner, T::KeycapEmoji(2));
        rig.PollAndSend();
        CHECK(rig.channel->Replies(search).size() == beforeOld && rig.OwnerEmojiOn(answer1, T::KeycapEmoji(2)) && windows->asked.size() == 1,
              "teams search: an emoji on an answer that a newer one replaced picks nothing");

        // /clear: no answer's rows are known. An emoji on the watched answer is told so, once, and its watch ends.
        rig.channel->UserReplies(search, kOwner, L"<p>/clear</p>");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(search, L"The search conversation starts over") == 1 && Peer::SearchRows(*rig.service) == 0, "teams search: /clear forgets the last answer's rows");
        rig.channel->UserReacts(answer2, kOwner, T::KeycapEmoji(1));
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(search, L"not the newest one") == 1 && !rig.OwnerEmojiOn(answer2, T::KeycapEmoji(1)) && WatchedSearchAnswers(*rig.service).empty() &&
                  rig.channel->RepliesHolding(search, L"is open in a tab") == 2,
              "teams search: an emoji on an answer whose rows are gone is told so, and picks nothing");

        // After a restart the rows of an earlier run's answer are gone too.
        Msg::SearchBridgeEvent third = second;
        third.text = L"Still one.";
        Peer::SearchEvent(*rig.service, third);
        Peer::Drain(*rig.service);
        const std::wstring answer3 = rig.ReplyHolding(search, L"Still one.");
        CHECK(!answer3.empty() && WatchedSearchAnswers(*rig.service) == std::vector<std::wstring>{ answer3 }, "teams search: (the third answer is watched)");
        rig.Restart();
        rig.channel->UserReacts(answer3, kOwner, T::KeycapEmoji(1));
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(search, L"not the newest one") == 2 && WatchedSearchAnswers(*rig.service).empty() && rig.channel->RepliesHolding(search, L"is open in a tab") == 2,
              "teams search: after a restart an emoji on an earlier run's answer is told so, and its watch ends");
    }

    // ===== M15: a reply that waits in the queue (TEAMS_CHANNEL.md §15.9) =====

    /// <summary>The rig session's queued prompt with some words, as the registry has it.</summary>
    /// <param name="rig">The rig.</param>
    /// <param name="words">The prompt's whole text.</param>
    /// <returns>A copy of the prompt; nothing when the queue holds none with these words.</returns>
    /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
    std::optional<QueuedPrompt> PromptWith(const Rig& rig, const std::wstring& words)
    {
        if (const auto s = rig.registry->Get(kSession))
        {
            for (const QueuedPrompt& q : s->queue)
            {
                if (q.text == words)
                {
                    return q;
                }
            }
        }
        return std::nullopt;
    }

    /// <summary>Is the owner's reply watched as a prompt that waits (its emoji, an edit and a delete act on it)?</summary>
    /// <param name="service">The service.</param>
    /// <param name="replyId">The reply.</param>
    /// <returns>True while it is watched.</returns>
    /// <exception cref="std::bad_alloc">If the state's copy cannot be allocated.</exception>
    bool WaitingReplyWatched(T::TeamsService& service, const std::wstring& replyId)
    {
        const T::ChannelState state = Peer::State(service);
        return std::any_of(state.watched.begin(), state.watched.end(), [&replyId](const T::Watched& w) { return w.kind == T::MessageKind::QueuedPrompt && w.messageId == replyId; });
    }

    /// <summary>44. A reply that waits in the queue: an edit, a delete, the emoji, /queue, and the check before the send (TEAMS_CHANNEL.md §15.9).</summary>
    void TestWaitingReply()
    {
        Rig rig;
        // The owner's reply waits (the harness has no scheduler: nothing sends it), and is watched.
        const std::wstring first = rig.OwnerReplies(L"fix the build");
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams() == std::vector<std::wstring>{ L"fix the build" } && WaitingReplyWatched(*rig.service, first), "teams queue: (the owner's reply waits, and is watched)");

        // An EDIT gives the prompt its new words, and is told once.
        rig.channel->UserEdits(first, L"<p>fix the build and the tests</p>");
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams() == std::vector<std::wstring>{ L"fix the build and the tests" } && rig.channel->RepliesHolding(rig.root, L"Edited: the queued prompt has your new words") == 1,
              "teams queue: an edited reply gives its waiting prompt the new words, and the thread says so");
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams().size() == 1 && rig.channel->RepliesHolding(rig.root, L"Edited: the queued prompt has your new words") == 1, "teams queue: an edit is taken once, and makes no second prompt");

        // An edit into a command is refused once; the prompt keeps its words.
        rig.channel->UserEdits(first, L"<p>/steer now</p>");
        rig.PollAndSend();
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams() == std::vector<std::wstring>{ L"fix the build and the tests" } && rig.channel->RepliesHolding(rig.root, L"An edit cannot turn a queued message into") == 1,
              "teams queue: an edit into a command is refused once, and the prompt keeps its words");

        // The double arrow moves a later reply first, and keeps it watched.
        const std::wstring second = rig.OwnerReplies(L"then deploy");
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams() == (std::vector<std::wstring>{ L"fix the build and the tests", L"then deploy" }), "teams queue: (a second reply waits behind the first)");
        rig.channel->UserReacts(second, kOwner, T::kEmojiMoveFirst);
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams() == (std::vector<std::wstring>{ L"then deploy", L"fix the build and the tests" }) && !rig.OwnerEmojiOn(second, T::kEmojiMoveFirst) &&
                  WaitingReplyWatched(*rig.service, second) && rig.channel->RepliesHolding(rig.root, L"Moved first") == 1,
              "teams queue: the double arrow moves that prompt first, is consumed, and leaves the reply watched");

        // A DELETED reply takes its prompt out.
        rig.channel->UserDeletes(first);
        rig.PollAndSend();
        CHECK(rig.PromptsFromTeams() == std::vector<std::wstring>{ L"then deploy" } && !WaitingReplyWatched(*rig.service, first) &&
                  rig.channel->RepliesHolding(rig.root, L"A waiting reply was deleted") == 1,
              "teams queue: a deleted reply takes its prompt out of the queue, and the thread says so");

        // /queue lists what waits.
        rig.OwnerReplies(L"/queue");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, L"Queue: 1 prompt waits") == 1 && rig.channel->RepliesHolding(rig.root, L"1. then deploy") == 1 && rig.PromptsFromTeams().size() == 1,
              "teams queue: /queue lists the waiting prompts, and is no prompt itself");

        // The check before the send: ONE read of the reply; a reply found as it was queued is not read again at once.
        const std::wstring secondPath = L"/replies/" + second;
        const auto deploy = PromptWith(rig, L"then deploy");
        const size_t readsBefore = rig.channel->Calls(L"GET", secondPath);
        CHECK(deploy && Peer::PreSendCheck(*rig.service, kSession, *deploy) && rig.channel->Calls(L"GET", secondPath) == readsBefore + 1,
              "teams queue: the check before a send reads the reply once, and a reply as it was queued goes");
        CHECK(deploy && Peer::PreSendCheck(*rig.service, kSession, *deploy) && rig.channel->Calls(L"GET", secondPath) == readsBefore + 1,
              "teams queue: a second check right after it costs no second read");
        // A read that fails tells nothing: the prompt goes as planned.
        const std::wstring third = rig.OwnerReplies(L"run the tests");
        rig.PollAndSend();
        const auto tests = PromptWith(rig, L"run the tests");
        rig.channel->FailNext(1, 500);
        CHECK(tests && Peer::PreSendCheck(*rig.service, kSession, *tests) && PromptWith(rig, L"run the tests").has_value(), "teams queue: a check that could not read keeps the prompt and lets it go");
        // An edit that no poll has read yet is taken by the check: the plan is decided again, with the new words.
        rig.channel->UserEdits(third, L"<p>run all the tests</p>");
        CHECK(tests && !Peer::PreSendCheck(*rig.service, kSession, *tests) && PromptWith(rig, L"run all the tests").has_value() && !PromptWith(rig, L"run the tests").has_value(),
              "teams queue: the check takes an edit that no poll has read yet, and asks for the plan again");
        // A delete that no poll has read yet: the prompt is out before it could be sent.
        rig.channel->UserDeletes(third);
        const auto allTests = PromptWith(rig, L"run all the tests");
        CHECK(allTests && !Peer::PreSendCheck(*rig.service, kSession, *allTests) && !PromptWith(rig, L"run all the tests").has_value() && !WaitingReplyWatched(*rig.service, third),
              "teams queue: the check takes out the prompt of a reply that was deleted since its last read");
        // A prompt of another connector, and the runner's own, are not this connector's to check.
        QueuedPrompt foreign;
        foreign.id = L"p-telegram";
        foreign.text = L"from the phone";
        foreign.remoteSource = L"telegram:5";
        const size_t readsNow = rig.channel->Calls(L"GET", L"");
        CHECK(Peer::PreSendCheck(*rig.service, kSession, foreign) && Peer::PreSendCheck(*rig.service, kSession, QueuedPrompt{}) && rig.channel->Calls(L"GET", L"") == readsNow,
              "teams queue: a prompt that did not come from Teams is not checked here, and costs no read");
        Peer::Drain(*rig.service);

        // The bolt sends the waiting words NOW by /steer's path: the old prompt is gone, the words are first, the watch ended.
        const std::wstring fourth = rig.OwnerReplies(L"ship it");
        rig.PollAndSend();
        const auto shipBefore = PromptWith(rig, L"ship it");
        rig.channel->UserReacts(fourth, kOwner, T::kEmojiSendNow);
        rig.PollAndSend();
        const auto shipAfter = PromptWith(rig, L"ship it");
        const std::vector<std::wstring> afterBolt = rig.PromptsFromTeams();
        CHECK(shipBefore && shipAfter && shipAfter->id != shipBefore->id && !afterBolt.empty() && afterBolt.front() == L"ship it" && afterBolt.size() == 2 &&
                  !rig.OwnerEmojiOn(fourth, T::kEmojiSendNow) && !WaitingReplyWatched(*rig.service, fourth),
              "teams queue: the bolt takes the words out of their waiting prompt and sends them by /steer's path (first, in a host that types nothing)");

        // With words from Teams switched off, the bolt sends nothing and loses nothing; an edit gives no new words.
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
        rig.channel->UserReacts(second, kOwner, T::kEmojiSendNow);
        rig.channel->UserEdits(second, L"<p>then deploy everywhere</p>");
        rig.PollAndSend();
        CHECK(PromptWith(rig, L"then deploy").has_value() && !PromptWith(rig, L"then deploy everywhere").has_value() && WaitingReplyWatched(*rig.service, second) &&
                  rig.channel->RepliesHolding(rig.root, L"Prompts from Teams are switched off") == 1,
              "teams queue: with words from Teams switched off the bolt is refused and the prompt stays; an edit gives it no new words");
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::All);

        // The cross still takes a waiting prompt out.
        rig.channel->UserReacts(second, kOwner, T::kEmojiNo);
        rig.PollAndSend();
        CHECK(!PromptWith(rig, L"then deploy").has_value() && !PromptWith(rig, L"then deploy everywhere").has_value() && !WaitingReplyWatched(*rig.service, second),
              "teams queue: the cross takes the waiting prompt out, as before");
    }

    // ===== M15, part 2: the conversation hold, the automatic restart, /note, /retitle, /btw (TEAMS_CHANNEL.md §15.12) =====

    /// <summary>The newest reply under the rig's root whose plain text holds some words.</summary>
    /// <param name="rig">The rig.</param>
    /// <param name="words">The words.</param>
    /// <returns>The reply's id ("" when none holds them).</returns>
    /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
    std::wstring LastReplyHolding(const Rig& rig, std::wstring_view words)
    {
        std::wstring id;
        for (const T::FakeChannel::Post& p : rig.channel->Replies(rig.root))
        {
            if (T::PlainTextFromTeamsHtml(p.html).find(words) != std::wstring::npos)
            {
                id = p.id; // oldest first: the last one that holds them stays
            }
        }
        return id;
    }

    /// <summary>A file's bytes (a GO file: a few digits).</summary>
    /// <param name="path">The file.</param>
    /// <returns>Its bytes; "" when it is not there.</returns>
    /// <exception cref="std::bad_alloc">If the bytes cannot be allocated.</exception>
    std::string ReadBytes(const std::wstring& path)
    {
        std::ifstream file(std::filesystem::path{ path }, std::ios::binary);
        return std::string{ std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{} };
    }

    /// <summary>
    /// Writes a gate's HELD file as the gate writes it (ConversationHold.h): the gate's process, the claude that runs the
    /// conversation, when it started, its folder, since when the gate waits.
    /// </summary>
    /// <param name="profile">The profile folder (it exists).</param>
    /// <param name="sessionId">The conversation the tab would resume.</param>
    /// <param name="gatePid">The waiting gate's process.</param>
    /// <returns>True when the file was written.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    bool WriteHeldFile(const std::wstring& profile, const std::wstring& sessionId, uint32_t gatePid)
    {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ profile } / std::wstring{ kConversationHoldFolder }, ec);
        const std::string text = "gatePid=" + std::to_string(gatePid) + "\r\nholderPid=30120\r\nholderStart=06:37:58\r\nholderCwd=K:\\repo\r\nsinceUnixMs=1795002149199\r\n";
        return WriteBytes(ConversationHoldHeldPathIn(profile, sessionId), text);
    }

    /// <summary>The gate a hold notice's watch names.</summary>
    /// <param name="service">The service.</param>
    /// <param name="messageId">The notice.</param>
    /// <returns>The gate's process; 0 when the message is not watched as a hold's notice.</returns>
    /// <exception cref="std::bad_alloc">If the state's copy cannot be allocated.</exception>
    uint32_t HoldWatchGate(T::TeamsService& service, const std::wstring& messageId)
    {
        const T::ChannelState state = Peer::State(service);
        for (const T::Watched& w : state.watched)
        {
            if (w.kind == T::MessageKind::Hold && w.messageId == messageId)
            {
                return T::HoldGatePidFromPayload(w.payload);
            }
        }
        return 0;
    }

    /// <summary>45. The conversation hold: one notice per waiting gate, and the play emoji that starts the tab (TEAMS_CHANNEL.md §15.12).</summary>
    void TestHoldNoticeAndStart()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const std::wstring profile = ScratchFolder(L"hold");
        // A gate that lives is this test's own process; no process has the other id (ids are multiples of four, far below it).
        const uint32_t alive = ::GetCurrentProcessId();
        const uint32_t dead = 4294967292u;
        {
            Rig rig(0, Msg::ServiceHooks{}, profile);
            const std::filesystem::path held{ ConversationHoldHeldPathIn(profile, kSession) };
            const std::filesystem::path go{ ConversationHoldGoPathIn(profile, kSession) };
            std::error_code ec;
            int64_t clock = T::TeamsNowMs();
            // One look at the hold's files (its 2-s gap has passed), then every write it queued.
            const auto look = [&rig, &clock] {
                clock += 3000;
                Peer::ConvHoldStep(*rig.service, clock);
                return Peer::Drain(*rig.service);
            };
            const auto notices = [&rig] { return rig.channel->RepliesHolding(rig.root, L"Waiting: this conversation already runs"); };

            CHECK(look() == 0 && notices() == 0, "teams hold: with no waiting gate nothing is posted");
            CHECK(WriteHeldFile(profile, kSession, dead) && look() == 0 && notices() == 0 && !std::filesystem::exists(held, ec),
                  "teams hold: a HELD file whose gate process is gone is removed, and nothing is told");
            CHECK(WriteHeldFile(profile, kOther, alive) && look() == 0 && notices() == 0 && Peer::HoldNotices(*rig.service) == 0,
                  "teams hold: a waiting gate of a session with no thread is told nothing");

            // The rig's session waits: ONE notice, silent, under Agentmaster's sign, watched with its gate.
            CHECK(WriteHeldFile(profile, kSession, alive) && look() == 1 && notices() == 1, "teams hold: a waiting gate gets one notice in its session's thread");
            const std::wstring notice = LastReplyHolding(rig, L"Waiting: this conversation already runs");
            const std::wstring noticeHtml = HtmlOf(rig, notice);
            CHECK(T::SignOf(T::PlainTextFromTeamsHtml(noticeHtml)) == T::kSignAgentmaster && noticeHtml.find(L"<at id=") == npos && noticeHtml.find(L"pid 30120") != npos,
                  "teams hold: the notice is Agentmaster's own, alerts nobody, and names the claude that runs the conversation");
            CHECK(HoldWatchGate(*rig.service, notice) == alive, "teams hold: the notice is watched, with the gate it was made for");
            CHECK(look() == 0 && look() == 0 && notices() == 1, "teams hold: the next looks tell nothing a second time");
            CHECK(rig.PromptsFromTeams().empty(), "teams hold: the notice is no prompt");

            // A restart forgets the run's memory: the watch alone keeps the notice from a second post.
            rig.Restart();
            CHECK(look() == 0 && notices() == 1 && HoldWatchGate(*rig.service, notice) == alive, "teams hold: after a restart no second notice is posted");

            // An emoji of an old moment starts nothing.
            rig.channel->UserReacts(notice, kOwner, T::kEmojiStart, rig.channel->Clock() - 11 * 60'000);
            rig.PollAndSend();
            CHECK(!rig.OwnerEmojiOn(notice, T::kEmojiStart) && !std::filesystem::exists(go, ec) && rig.channel->RepliesHolding(rig.root, L"was not acted on") == 1 &&
                      HoldWatchGate(*rig.service, notice) == alive,
                  "teams hold: a play emoji that is 11 minutes old starts nothing, is removed, and leaves the notice watched");

            // The play emoji writes the GO file that names the waiting gate.
            rig.channel->UserReacts(notice, kOwner, T::kEmojiStart);
            rig.PollAndSend();
            CHECK(ReadBytes(go.wstring()) == std::to_string(alive) && !rig.OwnerEmojiOn(notice, T::kEmojiStart) && rig.channel->RepliesHolding(rig.root, L"Starting its tab anyway") == 1 &&
                      HoldWatchGate(*rig.service, notice) == 0,
                  "teams hold: the play emoji writes the gate's process into the GO file, is consumed and answered, and the notice is watched no longer");
            CHECK(look() == 0 && notices() == 1, "teams hold: the gate that was told to start gets no second notice while its file is still there");

            // The hold ends (the gate started its claude and removed its files): forgotten; a later hold is told again.
            std::filesystem::remove(held, ec);
            std::filesystem::remove(go, ec);
            CHECK(look() == 0 && Peer::HoldNotices(*rig.service) == 0, "teams hold: a hold that ended is forgotten");
            CHECK(WriteHeldFile(profile, kSession, alive) && look() == 1 && notices() == 2, "teams hold: a later hold of the same conversation is told again");
            const std::wstring second = LastReplyHolding(rig, L"Waiting: this conversation already runs");
            CHECK(second != notice && HoldWatchGate(*rig.service, second) == alive, "teams hold: (the second notice is watched)");

            // The tab started by itself while its notice was not looked at again: the play emoji finds nothing to start.
            std::filesystem::remove(held, ec);
            rig.channel->UserReacts(second, kOwner, T::kEmojiStart);
            rig.PollAndSend();
            CHECK(!std::filesystem::exists(go, ec) && rig.channel->RepliesHolding(rig.root, L"not waiting any more") == 1 && HoldWatchGate(*rig.service, second) == 0 &&
                      !rig.OwnerEmojiOn(second, T::kEmojiStart),
                  "teams hold: a play emoji on a notice whose tab no longer waits writes nothing and says so");
            CHECK(look() == 0, "teams hold: (the ended hold is forgotten)");

            // A notice whose post is refused is not asked again at every look: after its retry time it is.
            rig.channel->FailNext(1, 400);
            CHECK(WriteHeldFile(profile, kSession, alive) && look() == 1 && notices() == 2 && Peer::HoldNotices(*rig.service) == 1, "teams hold: (a notice's post is refused)");
            CHECK(look() == 0 && notices() == 2, "teams hold: a refused notice is not posted again at the next look");
            Peer::MakeHoldRetriesDue(*rig.service);
            CHECK(look() == 1 && notices() == 3, "teams hold: it is posted once its retry time has come");

            // A watched notice whose hold ended is watched no longer.
            const std::wstring third = LastReplyHolding(rig, L"Waiting: this conversation already runs");
            std::filesystem::remove(held, ec);
            CHECK(HoldWatchGate(*rig.service, third) == alive && look() == 0 && HoldWatchGate(*rig.service, third) == 0, "teams hold: the look ends the watch of a notice whose hold ended");
        }
        RemoveScratchFolder(profile);
    }

    /// <summary>46. The automatic restart's plan on the card, and its two emoji (TEAMS_CHANNEL.md §15.12).</summary>
    void TestAutoRestartOnTheCard()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        // The window-hosted seam: the test keeps what the service asks of "the hosting window", and answers it itself. A
        // window that does not answer drops the reply (no window hosts the tab).
        struct WindowAsk
        {
            /// <summary>The action's word.</summary>
            std::wstring action;
            /// <summary>The window's reply.</summary>
            std::function<void(std::wstring)> reply;
        };
        const auto window = std::make_shared<std::vector<WindowAsk>>();
        const auto answers = std::make_shared<bool>(true);
        Msg::ServiceHooks hooks;
        hooks.sessionAction = [window, answers](const std::wstring&, const std::wstring& action, const std::wstring&, std::function<void(std::wstring)> reply) {
            if (*answers)
            {
                window->push_back(WindowAsk{ action, std::move(reply) });
            }
        };
        Rig rig(0, std::move(hooks));
        const auto later = [](int64_t laterMs) { return T::TeamsNowMs() + laterMs; };
        const int64_t now = T::TeamsNowMs();
        const auto cardHtml = [&rig] {
            const auto card = rig.channel->Get(rig.root);
            return card ? card->html : std::wstring{};
        };

        // A turn died on an API error, and the hosting window plans an automatic restart: the card says so.
        SessionInfo s = MakeSession(kSession, SessionState::Error);
        s.live = true;
        s.started = true;
        s.autoRestartDueUnixMs = now + 4 * 60'000;
        s.autoRestartTry = 2;
        s.autoRestartSeriesEndUnixMs = now + 6 * 3'600'000LL;
        rig.registry->Upsert(s);
        Peer::CardStep(*rig.service, s, later(0));
        CHECK(Peer::Drain(*rig.service) == 1 && cardHtml().find(L"Restarts by itself at ") != npos && cardHtml().find(L"try 2") != npos &&
                  cardHtml().find(std::wstring{ T::kEmojiRestartNow } + L" restart now") != npos && cardHtml().find(std::wstring{ T::kEmojiStopRestart } + L" stop the plan") != npos,
              "teams restart: the card shows the planned automatic restart, and names its two emoji");
        CHECK(Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Queued(*rig.service) == 0, "teams restart: the same plan costs no second edit");

        // The next try is a changed fact: one edit.
        s.autoRestartTry = 3;
        s.autoRestartDueUnixMs = now + 8 * 60'000;
        rig.registry->Upsert(s);
        CHECK(!Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Drain(*rig.service) == 1 && cardHtml().find(L"try 3") != npos, "teams restart: the next try is one edit of the card");

        // The repeat emoji asks the hosting window to run the plan now.
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiRestartNow);
        rig.PollAndSend();
        CHECK(window->size() == 1 && window->back().action == Msg::kAutoRestartNowAction && !rig.OwnerEmojiOn(rig.root, T::kEmojiRestartNow),
              "teams restart: the repeat emoji asks the hosting window to restart now, and is consumed");
        window->back().reply(std::wstring{ Msg::AutoRestartControlResultWord(Msg::AutoRestartControlResult::Restarting) });
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"Restarting it now") == 1, "teams restart: the window's word is the answer");

        // The hand asks it to stop the plan.
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiStopRestart);
        rig.PollAndSend();
        CHECK(window->size() == 2 && window->back().action == Msg::kAutoRestartStopAction && !rig.OwnerEmojiOn(rig.root, T::kEmojiStopRestart),
              "teams restart: the hand asks the hosting window to stop the plan, and is consumed");
        window->back().reply(std::wstring{ Msg::AutoRestartControlResultWord(Msg::AutoRestartControlResult::Stopped) });
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"Stopped: the automatic restart leaves this error to you") == 1, "teams restart: a stopped plan is said");

        // A word the service does not know claims nothing; a window that never answers is said too.
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiRestartNow);
        rig.PollAndSend();
        window->back().reply(L"a word of a later build");
        Peer::Drain(*rig.service);
        CHECK(window->size() == 3 && rig.channel->RepliesHolding(rig.root, L"The PC did not answer") == 1, "teams restart: an answer that is not understood claims nothing");
        *answers = false;
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiStopRestart);
        rig.PollAndSend();
        CHECK(window->size() == 3 && rig.channel->RepliesHolding(rig.root, L"The PC did not answer") == 2, "teams restart: with no window that hosts the tab the owner is told so");
        *answers = true;

        // The window cleared the plan (the restart ran): the card loses its line, and the emoji has nothing to do.
        s.autoRestartDueUnixMs = 0;
        s.autoRestartTry = 0;
        s.autoRestartSeriesEndUnixMs = 0;
        rig.registry->Upsert(s);
        CHECK(!Peer::CardStep(*rig.service, s, later(40'000)) && Peer::Drain(*rig.service) == 1 && cardHtml().find(L"Restarts by itself") == npos &&
                  cardHtml().find(T::kEmojiRestartNow) == npos,
              "teams restart: a plan that is gone leaves the card, with its two emoji");
        rig.channel->UserReacts(rig.root, kOwner, T::kEmojiRestartNow);
        rig.PollAndSend();
        CHECK(window->size() == 3 && rig.channel->RepliesHolding(rig.root, L"Nothing to do: no automatic restart is planned") == 1 && !rig.OwnerEmojiOn(rig.root, T::kEmojiRestartNow),
              "teams restart: with no plan the emoji is answered at once, and no window is asked");
        CHECK(rig.PromptsFromTeams().empty(), "teams restart: no emoji and no answer became a prompt");
    }

    /// <summary>47. The session's note: /note, and the note on the card (TEAMS_CHANNEL.md §15.12).</summary>
    void TestSessionNote()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const std::wstring profile = ScratchFolder(L"note");
        const std::wstring store = profile + L"\\session-store";
        {
            Rig rig(0, Msg::ServiceHooks{}, profile);
            const auto later = [](int64_t laterMs) { return T::TeamsNowMs() + laterMs; };
            const auto cardHtml = [&rig] {
                const auto card = rig.channel->Get(rig.root);
                return card ? card->html : std::wstring{};
            };
            const auto noteNow = [&store] { return GetSessionNoteIn(store, kSession).text; };
            SessionInfo s = CardSession(kSession);
            Peer::CardStep(*rig.service, s, later(0));
            CHECK(Peer::Drain(*rig.service) == 1 && cardHtml().find(T::kCardNoteLead) == npos, "teams note: (a session with no note has a card with no note line)");

            // /note alone shows the note; with words it writes it. Neither is a prompt.
            rig.OwnerReplies(L"/note");
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(rig.root, L"No note.") == 1 && noteNow().empty(), "teams note: /note with no note says how to write one");
            rig.OwnerReplies(L"/note wait for the review");
            rig.PollAndSend();
            CHECK(noteNow() == L"wait for the review" && rig.channel->RepliesHolding(rig.root, L"Note written") == 1 && rig.PromptsFromTeams().empty(),
                  "teams note: /note with words writes the session's note in the session store, and is no prompt");
            CHECK(!Peer::CardStep(*rig.service, s, later(20'000)) && Peer::Drain(*rig.service) == 1 &&
                      cardHtml().find(std::wstring{ T::kCardNoteLead } + L"<i>wait for the review</i>") != npos,
                  "teams note: the card shows the note under its title, by one edit");
            CHECK(Peer::CardStep(*rig.service, s, later(40'000)) && Peer::Queued(*rig.service) == 0, "teams note: the same note costs no second edit");

            // A line added; the whole note shown.
            rig.OwnerReplies(L"/note + then merge");
            rig.PollAndSend();
            CHECK(noteNow() == L"wait for the review\nthen merge" && rig.channel->RepliesHolding(rig.root, L"Line added") == 1, "teams note: /note + adds a line of its own");
            rig.OwnerReplies(L"/note");
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(rig.root, L"wait for the review\nthen merge") == 1, "teams note: /note shows the whole note with its lines");
            Peer::CardStep(*rig.service, s, later(40'000));
            CHECK(Peer::Drain(*rig.service) == 1 && cardHtml().find(L"<i>wait for the review<br>then merge</i>") != npos, "teams note: the card follows");

            // A note written at the PC (the editor, in this process): the tick's look takes it, and the card follows.
            Peer::NotesStep(*rig.service);
            CHECK(Peer::CardStep(*rig.service, s, later(60'000)) && Peer::Queued(*rig.service) == 0, "teams note: a look that finds the notes as they are shown changes no card");
            CHECK(SetSessionNoteIn(store, kSession, L"changed at the PC", T::TeamsNowMs()), "teams note: (the note is edited at the PC)");
            CHECK(Peer::CardStep(*rig.service, s, later(60'000)) && Peer::Queued(*rig.service) == 0, "teams note: before the tick's look the card still shows the note it knows");
            Peer::NotesStep(*rig.service);
            CHECK(!Peer::CardStep(*rig.service, s, later(60'000)) && Peer::Drain(*rig.service) == 1 && cardHtml().find(L"<i>changed at the PC</i>") != npos,
                  "teams note: a note changed at the PC is on the card after the tick's look");

            // Removed; removed again; the usage.
            rig.OwnerReplies(L"/note -");
            rig.PollAndSend();
            CHECK(noteNow().empty() && rig.channel->RepliesHolding(rig.root, L"Note removed") == 1, "teams note: /note - removes the note");
            rig.OwnerReplies(L"/note -");
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(rig.root, L"This session has no note") == 1, "teams note: with no note there is nothing to remove");
            rig.OwnerReplies(L"/note +");
            rig.PollAndSend();
            CHECK(rig.channel->RepliesHolding(rig.root, L"/note shows the note") == 1 && noteNow().empty(), "teams note: /note + with no words is the usage");
            Peer::CardStep(*rig.service, s, later(80'000));
            CHECK(Peer::Drain(*rig.service) == 1 && cardHtml().find(T::kCardNoteLead) == npos, "teams note: the card loses its note line");

            // With words from Teams switched off, /note writes nothing.
            Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
            rig.OwnerReplies(L"/note not written");
            rig.PollAndSend();
            CHECK(noteNow().empty() && rig.channel->RepliesHolding(rig.root, L"Prompts from Teams are switched off") == 1, "teams note: with words from Teams switched off /note writes nothing");
            CHECK(rig.PromptsFromTeams().empty(), "teams note: no /note became a prompt");
        }
        RemoveScratchFolder(profile);

        // The TICK's own path (§15.11): a card that was found settled is not built again while its inputs are the same —
        // and the note is an input that is no part of the session's record. A note written at the PC, and one written by
        // /note, must each reach a settled card although nobody wrote the session.
        const std::wstring tickProfile = ScratchFolder(L"note_tick");
        const std::wstring tickStore = tickProfile + L"\\session-store";
        {
            Rig rig(0, Msg::ServiceHooks{}, tickProfile);
            const auto cardHtml = [&rig] {
                const auto card = rig.channel->Get(rig.root);
                return card ? card->html : std::wstring{};
            };
            // As in the settled card's test: fixed turn stamps, and a transcript path that does not exist.
            const int64_t base = T::TeamsNowMs();
            rig.registry->Update(kSession, [base](SessionInfo& s) {
                s.turnStartUnixMs = base - 120'000;
                s.turnEndUnixMs = base - 60'000;
            });
            Peer::EditState(*rig.service, [](T::ChannelState& st) { st.threads[kSession].transcriptPath = L"C:\\am-teams-harness-profile\\no-such-transcript.jsonl"; });
            int64_t tick = base;
            // One tick: the look at the notes, then the threads' pass, then every write they queued.
            const auto step = [&rig, &tick] {
                tick += 11'000;
                Peer::NotesStep(*rig.service);
                Peer::ThreadsStep(*rig.service, tick);
                return Peer::Drain(*rig.service);
            };
            CHECK(step() == 1 && step() == 0 && step() == 0, "teams note tick: (the card is written once, and then rests)");
            CHECK(SetSessionNoteIn(tickStore, kSession, L"from the PC", T::TeamsNowMs()) && step() == 1 && cardHtml().find(L"<i>from the PC</i>") != npos,
                  "teams note tick: a note written at the PC reaches a settled card at the next tick, although the session did not change");
            CHECK(step() == 0 && step() == 0, "teams note tick: and then the card rests again");
            rig.OwnerReplies(L"/note -");
            Peer::Poll(*rig.service);
            CHECK(step() == 2 && cardHtml().find(T::kCardNoteLead) == npos && rig.channel->RepliesHolding(rig.root, L"Note removed") == 1,
                  "teams note tick: a note removed by /note leaves the settled card too (the answer, and one edit)");
            CHECK(step() == 0, "teams note tick: and the card rests");
        }
        RemoveScratchFolder(tickProfile);
    }

    /// <summary>48. /retitle: the titler is asked, and its outcome is told (TEAMS_CHANNEL.md §15.12).</summary>
    void TestRetitle()
    {
        // The titler's stand-in (the real one starts a hidden claude): what it was asked, and whether it takes the job.
        struct Asked
        {
            /// <summary>The session to rename.</summary>
            std::wstring sessionId;
            /// <summary>The owner's wish.</summary>
            std::wstring wish;
            /// <summary>The outcome's callback.</summary>
            AiRetitleDone done;
        };
        const auto asked = std::make_shared<std::vector<Asked>>();
        const auto takes = std::make_shared<AiRetitleStart>(AiRetitleStart::Queued);
        Rig rig;
        Peer::SetRetitler(*rig.service, [asked, takes](const std::wstring& sessionId, const std::wstring& wish, AiRetitleDone done) {
            if (*takes == AiRetitleStart::Queued)
            {
                asked->push_back(Asked{ sessionId, wish, std::move(done) });
            }
            return *takes;
        });

        // The job is queued with the owner's wish; nothing is answered until the titler's outcome.
        rig.OwnerReplies(L"/retitle shorter");
        rig.PollAndSend();
        CHECK(asked->size() == 1 && asked->back().sessionId == kSession && asked->back().wish == L"shorter" && rig.channel->Replies(rig.root).size() == 1 && rig.PromptsFromTeams().empty(),
              "teams retitle: /retitle asks the titler with the owner's wish, answers nothing yet, and is no prompt");
        AiRetitleOutcome renamed;
        renamed.renamed = true;
        renamed.from = L"t";
        renamed.to = L"build fix";
        asked->back().done(renamed);
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"New title: build fix (it was t)") == 1, "teams retitle: a rename is told with both titles");

        // A title that was kept: why; the AI's answer only when it is another title.
        rig.OwnerReplies(L"/retitle");
        rig.PollAndSend();
        AiRetitleOutcome kept;
        kept.from = L"t";
        kept.to = L"t";
        kept.why = L"the model answered the title it already has";
        CHECK(asked->size() == 2 && asked->back().wish.empty(), "teams retitle: (a bare /retitle has no wish)");
        asked->back().done(kept);
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"Title kept: the model answered the title it already has.") == 1 && rig.channel->RepliesHolding(rig.root, L"The AI's answer") == 0,
              "teams retitle: a kept title says why, and does not repeat the title as the AI's answer");
        rig.OwnerReplies(L"/retitle");
        rig.PollAndSend();
        AiRetitleOutcome refusedAnswer;
        refusedAnswer.from = L"t";
        refusedAnswer.to = L"claude";
        refusedAnswer.why = L"the model answered a default title";
        asked->back().done(refusedAnswer);
        Peer::Drain(*rig.service);
        CHECK(rig.channel->RepliesHolding(rig.root, L"The AI's answer: \u00ABclaude\u00BB") == 1, "teams retitle: a refused answer that is another title is shown");

        // A job the titler does not take says why.
        *takes = AiRetitleStart::AlreadyRunning;
        rig.OwnerReplies(L"/retitle");
        rig.PollAndSend();
        *takes = AiRetitleStart::QueueFull;
        rig.OwnerReplies(L"/retitle");
        rig.PollAndSend();
        *takes = AiRetitleStart::Unavailable;
        rig.OwnerReplies(L"/retitle");
        rig.PollAndSend();
        CHECK(asked->size() == 3 && rig.channel->RepliesHolding(rig.root, L"is being written already") == 1 && rig.channel->RepliesHolding(rig.root, L"Too many titles are waiting") == 1 &&
                  rig.channel->RepliesHolding(rig.root, L"cannot run right now") == 1,
              "teams retitle: a job that is not taken says why - one runs already, too many wait, no titler");

        // A Codex session is refused before the titler is asked.
        *takes = AiRetitleStart::Queued;
        SessionInfo codex = MakeSession(kSession, SessionState::WaitingForInput);
        codex.live = true;
        codex.started = true;
        codex.kind = AgentKind::Codex;
        rig.registry->Upsert(codex);
        rig.OwnerReplies(L"/retitle");
        rig.PollAndSend();
        CHECK(asked->size() == 3 && rig.channel->RepliesHolding(rig.root, L"this session runs Codex") == 1, "teams retitle: a Codex session is refused, and the titler is not asked");
    }

    /// <summary>49. /btw: a side question, asked through the engine's seam and answered in the thread (TEAMS_CHANNEL.md §15.12).</summary>
    void TestSideQuestionFromTeams()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        // The side question's stand-ins (the real ones ask a claude and keep the thread in the active profile): what was
        // asked, what the next ask answers, and each session's btw thread in memory.
        struct World
        {
            /// <summary>Every request that reached the ask.</summary>
            std::vector<SideQuestionRequest> asked;
            /// <summary>What the next ask answers.</summary>
            SideQuestionAnswer answer;
            /// <summary>The btw threads, by session.</summary>
            std::map<std::wstring, SideQuestionThread> threads;
            /// <summary>The session has a conversation to fork.</summary>
            bool hasConversation{ true };
        };
        const auto world = std::make_shared<World>();
        Peer::SideQuestionSeams seams;
        seams.ask = [world](const SideQuestionRequest& request) {
            world->asked.push_back(request);
            return world->answer;
        };
        seams.loadThread = [world](const std::wstring& sessionId, bool& readable) {
            readable = true;
            SideQuestionThread thread = world->threads[sessionId];
            thread.sessionId = sessionId;
            return thread;
        };
        seams.saveExchange = [world](const std::wstring& sessionId, const SideQuestionExchange& exchange) {
            world->threads[sessionId].exchanges.push_back(exchange);
            return true;
        };
        seams.clearThread = [world](const std::wstring& sessionId) {
            const int forgotten = static_cast<int>(world->threads[sessionId].exchanges.size());
            world->threads.erase(sessionId);
            return forgotten;
        };
        seams.conversationOf = [world](const SessionInfo& s) { return world->hasConversation ? s.id : std::wstring{}; };
        Rig rig;
        Peer::SetSideQuestion(*rig.service, std::move(seams));
        world->answer.ok = true;
        world->answer.text = L"Because **the linker** failed.";
        world->answer.via = SideQuestionVia::Link;
        world->answer.usageKnown = true;
        world->answer.cacheReadTokens = 548'100;
        world->answer.inputTokens = 899;
        world->answer.tookMs = 8'000;

        // A question is asked with the session's (empty) btw thread, answered under Claude's sign with an alert, kept in
        // the thread, and is no prompt. The owner's reply carries no status emoji once the answer is there.
        const std::wstring first = rig.OwnerReplies(L"/btw why did the build fail?");
        rig.PollAndSend();
        CHECK(world->asked.size() == 1 && world->asked[0].sessionId == kSession && world->asked[0].question == L"why did the build fail?" && world->asked[0].resumeSessionId.empty() &&
                  world->asked[0].thread.exchanges.empty(),
              "teams btw: /btw asks the side question about the session, with its btw thread");
        const std::wstring answered = HtmlOf(rig, LastReplyHolding(rig, L"Because the linker failed."));
        CHECK(T::SignOf(T::PlainTextFromTeamsHtml(answered)) == T::kSignClaude && answered.find(L"<at id=\"0\">") != npos && answered.find(L"why did the build fail?") != npos &&
                  answered.find(L"<b>the linker</b>") != npos && answered.find(L"548.1k tokens from the cache") != npos && answered.find(L"#2") == npos,
              "teams btw: the answer is Claude's words under Claude's sign, alerts the owner, quotes the question and says what it cost");
        CHECK(world->threads[kSession].exchanges.size() == 1 && world->threads[kSession].exchanges[0].question == L"why did the build fail?" && rig.PromptsFromTeams().empty() &&
                  !rig.OwnerEmojiOn(first, T::kEmojiSeen) && Peer::SideQuestionsOpen(*rig.service) == 0,
              "teams btw: the exchange is kept in the btw thread, nothing became a prompt, and the reply's status emoji is gone");

        // The next question carries the first exchange, and its answer is numbered.
        rig.OwnerReplies(L"/btw and the tests?");
        rig.PollAndSend();
        CHECK(world->asked.size() == 2 && world->asked[1].thread.exchanges.size() == 1 && HtmlOf(rig, LastReplyHolding(rig, L"and the tests?")).find(L"#2") != npos,
              "teams btw: the second question sees the first exchange, and its answer says that it is the second");

        // The usage; the thread started over — and "/clear btw" is never Claude Code's /clear.
        rig.OwnerReplies(L"/btw");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, L"btw thread holds 2 exchanges") == 1, "teams btw: a bare /btw says what it does and how long the thread is");
        rig.OwnerReplies(L"/clear btw");
        rig.PollAndSend();
        CHECK(rig.channel->RepliesHolding(rig.root, L"The btw thread is cleared (2 exchanges forgotten)") == 1 && world->threads.count(kSession) == 0 && rig.PromptsFromTeams().empty(),
              "teams btw: '/clear btw' starts the btw thread over, and no /clear is queued for the session");

        // A reply that only starts with the words "btw" is a prompt, as every plain reply.
        rig.OwnerReplies(L"btw the build is red");
        rig.PollAndSend();
        CHECK(world->asked.size() == 2 && rig.PromptsFromTeams() == std::vector<std::wstring>{ L"btw the build is red" }, "teams btw: the words 'btw ...' stay a prompt for Claude");

        // A session whose prompt cache most likely expired: the owner is asked first; the cross asks nothing.
        const int64_t now = T::TeamsNowMs();
        rig.registry->Update(kSession, [now](SessionInfo& ss) {
            ss.lastTurnUnixMs = now - 2 * 3'600'000LL;
            ss.contextTokens = 548'100;
        });
        rig.OwnerReplies(L"/btw is it safe to merge?");
        rig.PollAndSend();
        const std::wstring costQuestion = LastReplyHolding(rig, L"prompt cache has most likely expired");
        CHECK(!costQuestion.empty() && world->asked.size() == 2 && HtmlOf(rig, costQuestion).find(L"(~548.1k tokens)") != npos,
              "teams btw: a question that would pay for the whole conversation again asks first, with the size");
        rig.channel->UserReacts(costQuestion, kOwner, T::kEmojiNo);
        rig.PollAndSend();
        CHECK(world->asked.size() == 2 && rig.channel->RepliesHolding(rig.root, L"Not asked.") == 1, "teams btw: the cross on the cost question asks nothing");

        // The check mark asks anyway.
        rig.OwnerReplies(L"/btw is it safe to merge now?");
        rig.PollAndSend();
        const std::wstring secondCost = LastReplyHolding(rig, L"prompt cache has most likely expired");
        rig.channel->UserReacts(secondCost, kOwner, T::kEmojiYes);
        rig.PollAndSend();
        CHECK(secondCost != costQuestion && world->asked.size() == 3 && world->asked[2].question == L"is it safe to merge now?" &&
                  HtmlOf(rig, LastReplyHolding(rig, L"is it safe to merge now?")).find(L"<b>the linker</b>") != npos,
              "teams btw: the check mark on the cost question asks anyway, with the question its watch kept");

        // The mode switched to "actions" while a cost question waits: its check mark hands no words on.
        rig.OwnerReplies(L"/btw one more?");
        rig.PollAndSend();
        const std::wstring thirdCost = LastReplyHolding(rig, L"prompt cache has most likely expired");
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::Actions);
        rig.channel->UserReacts(thirdCost, kOwner, T::kEmojiYes);
        rig.PollAndSend();
        CHECK(thirdCost != secondCost && world->asked.size() == 3 && rig.channel->RepliesHolding(rig.root, L"Prompts from Teams are switched off") == 1,
              "teams btw: with words from Teams switched off meanwhile, the check mark asks nothing");
        Peer::SetChannelRules(*rig.service, false, T::InboundMode::All);

        // No answer; no conversation; a Codex session.
        rig.registry->Update(kSession, [now](SessionInfo& ss) { ss.lastTurnUnixMs = now; });
        world->answer = SideQuestionAnswer{};
        world->answer.error = L"the API refused the side question";
        const size_t keptBefore = world->threads[kSession].exchanges.size();
        rig.OwnerReplies(L"/btw does it answer?");
        rig.PollAndSend();
        CHECK(world->asked.size() == 4 && rig.channel->RepliesHolding(rig.root, L"got no answer: the API refused the side question.") == 1 &&
                  world->threads[kSession].exchanges.size() == keptBefore,
              "teams btw: a question with no answer says why, and nothing is kept");
        world->hasConversation = false;
        rig.OwnerReplies(L"/btw anything?");
        rig.PollAndSend();
        CHECK(world->asked.size() == 4 && rig.channel->RepliesHolding(rig.root, L"There is nothing to ask about yet") == 1, "teams btw: a session with no conversation is not asked");
        world->hasConversation = true;
        rig.registry->Update(kSession, [](SessionInfo& ss) { ss.kind = AgentKind::Codex; });
        rig.OwnerReplies(L"/btw codex?");
        rig.PollAndSend();
        CHECK(world->asked.size() == 4 && rig.channel->RepliesHolding(rig.root, L"this session runs Codex") == 1 && Peer::SideQuestionsOpen(*rig.service) == 0,
              "teams btw: a Codex session is refused, and no question is left waiting");
    }

    // ===== M16: the cog's channel list and the PC's notification of a lost reader (TEAMS_CHANNEL.md §15.4, §15.10) =====

    /// <summary>50. The cog's channel list: the owner's teams and their channels, with each channel's kind (TEAMS_CHANNEL.md §15.4).</summary>
    void TestChannelList()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        Rig rig;
        const auto teamReads = [&rig] { return rig.channel->Calls(L"GET", L"/me/joinedTeams"); };
        const auto channelReads = [&rig] { return rig.channel->Calls(L"GET", L"/channels?$select=id,displayName"); };

        // An owner in no team: one request, an empty list, and what to do instead.
        const T::ChannelListResult none = rig.service->ListChannels();
        CHECK(none.problem.empty() && none.choices.empty() && none.teamsRead == 0 && teamReads() == 1 && channelReads() == 0,
              "teams channels: an owner in no team gets an empty list from one request");
        CHECK(T::ChannelListSummary(none).find(L"Type the two ids above instead") != npos, "teams channels: (the empty list says what to do)");

        // Two teams. The private channels come first, then the one whose kind Graph did not name, the standard one and
        // the shared one; inside a kind the team's name decides, without case ("agents" before "Build").
        rig.channel->AddTeam(L"team-b", L"Build");
        rig.channel->AddTeam(L"team-a", L"agents");
        rig.channel->AddTeamChannel(L"team-b", L"19:general-b@thread.tacv2", L"General", L"standard");
        rig.channel->AddTeamChannel(L"team-b", L"19:mine@thread.tacv2", L"my fleet", L"private");
        rig.channel->AddTeamChannel(L"team-a", L"19:shared@thread.tacv2", L"Partners", L"shared");
        rig.channel->AddTeamChannel(L"team-a", L"19:notes@thread.tacv2", L"Notes", L"private");
        rig.channel->AddTeamChannel(L"team-a", L"19:odd@thread.tacv2", L"Odd", L"");
        const size_t writes = rig.channel->Calls(L"POST", L"") + rig.channel->Calls(L"PATCH", L"");
        const T::ChannelListResult listed = rig.service->ListChannels();
        CHECK(listed.problem.empty() && listed.teamsRead == 2 && listed.teamsLeftOut == 0 && listed.choices.size() == 5 && teamReads() == 2 && channelReads() == 2,
              "teams channels: two teams are read with one request each");
        const auto idAt = [&listed](size_t k) { return k < listed.choices.size() ? listed.choices[k].channelId : std::wstring{}; };
        CHECK(idAt(0) == L"19:notes@thread.tacv2" && idAt(1) == L"19:mine@thread.tacv2" && idAt(2) == L"19:odd@thread.tacv2" && idAt(3) == L"19:general-b@thread.tacv2" &&
                  idAt(4) == L"19:shared@thread.tacv2",
              "teams channels: the private ones first, then no kind, standard, shared; inside a kind by the team's and the channel's name");
        if (listed.choices.size() == 5)
        {
            const T::ChannelChoice& mine = listed.choices[1];
            CHECK(mine.teamId == L"team-b" && mine.teamName == L"Build" && mine.channelName == L"my fleet" && mine.kind == T::ChannelKind::Private,
                  "teams channels: a channel carries its team's id and name, its own name and its kind");
            CHECK(T::ChannelChoiceLabel(mine) == L"Build › my fleet · private" && T::ChannelChoiceLabel(listed.choices[4]).find(L"shared (people of other teams read it)") != npos,
                  "teams channels: a channel's line names its team, itself and its kind, and who reads a shared one");
        }
        CHECK(T::ChannelListSummary(listed).find(L"5 channels in 2 teams, 2 private") != npos, "teams channels: the line under the list counts them");
        CHECK(rig.channel->Calls(L"POST", L"") + rig.channel->Calls(L"PATCH", L"") == writes && rig.PromptsFromTeams().empty(), "teams channels: the list writes nothing and queues nothing");

        // One team's channels are refused: that team is left out and counted, and the other one is listed.
        rig.channel->SetTeamChannelsStatus(L"team-a", 403);
        const T::ChannelListResult partial = rig.service->ListChannels();
        CHECK(partial.problem.empty() && partial.teamsRead == 1 && partial.teamsLeftOut == 1 && partial.choices.size() == 2 &&
                  T::ChannelListSummary(partial).find(L"1 team was left out") != npos,
              "teams channels: a team whose channels are refused is left out and counted");
        rig.channel->SetTeamChannelsStatus(L"team-a", 200);

        // More teams than the list asks for: the first ones are asked, the rest is counted as left out.
        for (size_t k = 0; k < T::kChannelListMaxTeams; ++k)
        {
            rig.channel->AddTeam(L"extra-" + std::to_wstring(k), L"Extra " + std::to_wstring(k));
        }
        const size_t channelReadsBefore = channelReads();
        const T::ChannelListResult capped = rig.service->ListChannels();
        CHECK(capped.problem.empty() && capped.teamsRead == T::kChannelListMaxTeams && capped.teamsLeftOut == 2 && channelReads() - channelReadsBefore == T::kChannelListMaxTeams,
              "teams channels: at most kChannelListMaxTeams teams are asked for their channels, and the rest is counted");

        // The list of the teams itself is refused: no list, and why.
        rig.channel->SetTeamsStatus(403);
        const T::ChannelListResult refused = rig.service->ListChannels();
        CHECK(refused.choices.empty() && refused.problem.find(L"your teams could not be listed") != npos && refused.problem.find(L"HTTP 403") != npos &&
                  T::ChannelListSummary(refused).rfind(L"No list: ", 0) == 0,
              "teams channels: a refused list of the teams says why");
        rig.channel->SetTeamsStatus(200);

        // A sign-in that holds no permission for such a read is not asked at all.
        Peer::SetTokenScopes(*rig.service, { L"ChannelMessage.Send" });
        const size_t teamReadsBefore = teamReads();
        const T::ChannelListResult noScope = rig.service->ListChannels();
        CHECK(noScope.choices.empty() && !noScope.problem.empty() && teamReads() == teamReadsBefore, "teams channels: a sign-in with no permission for it is not asked");
    }

    /// <summary>51. A lost reader is told at the PC too: one notification per loss, with or without a way to post (TEAMS_CHANNEL.md §15.10).</summary>
    void TestLostReaderToldAtThePc()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const auto channel = std::make_shared<T::FakeChannel>(kTeam, kChannel, kOwner);
        Install a{ channel, L"PC-A" };
        Peer::SetClientId(*a.service, L"11111111-2222-3333-4444-555555555555"); // an app is configured: this install is expected to read
        // The PC's notifier: the test keeps what was shown.
        struct Shown
        {
            /// <summary>The notification's title.</summary>
            std::wstring title;
            /// <summary>Its text.</summary>
            std::wstring text;
        };
        const auto shown = std::make_shared<std::vector<Shown>>();
        a.service->SetPcNotifier([shown](const std::wstring& title, const std::wstring& text) { shown->push_back(Shown{ title, text }); });
        a.Round();
        a.Round();
        a.Round();
        const std::wstring legend = Peer::State(*a.service).legendId;
        CHECK(a.Where() == T::Hold::Working && !legend.empty() && Peer::State(*a.service).couldRead && shown->empty(), "teams pc notice: an install that reads shows nothing at the PC");

        // The reader is lost (the app's sign-in was refused): nothing at once, one notification after the grace.
        const auto readerLost = [&a] { Peer::SetRouting(*a.service, L"the app", L"the app", L"", L"the app"); };
        const auto readerBack = [&a] { Peer::SetRouting(*a.service, L"the app", L"the app", L"the app", L"the app"); };
        readerLost();
        a.Tick();
        CHECK(shown->empty() && !Peer::State(*a.service).toldReadLostAtPc, "teams pc notice: a loss that just began is not told (a token's renewal looks the same)");
        a.Tick(T::kCapabilityLossGraceMs);
        CHECK(shown->size() == 1 && Peer::State(*a.service).toldReadLostAtPc, "teams pc notice: after its grace the lost reader is told at the PC");
        if (!shown->empty())
        {
            CHECK(shown->back().title == T::ReadLostPcTitle() && shown->back().text.find(L"press Sign in") != npos, "teams pc notice: (the notification says what to do)");
        }
        a.Tick();
        a.Tick(T::kCapabilityLossGraceMs);
        CHECK(shown->size() == 1, "teams pc notice: the same loss is not told a second time");
        a.Send();

        // The reader is back: nothing is shown for the end, and the mark goes, so a new loss is told again.
        readerBack();
        a.Tick();
        CHECK(shown->size() == 1 && !Peer::State(*a.service).toldReadLostAtPc, "teams pc notice: the end of the loss shows nothing and clears the mark");
        readerLost();
        a.Tick();
        a.Tick(T::kCapabilityLossGraceMs);
        CHECK(shown->size() == 2, "teams pc notice: a new loss is told again");
        a.Send();

        // With the app's notifications switched off nothing is shown and nothing is marked; it is told once they are on.
        readerBack();
        a.Tick();
        Peer::SetPcNotifications(*a.service, false);
        readerLost();
        a.Tick();
        a.Tick(T::kCapabilityLossGraceMs);
        CHECK(shown->size() == 2 && !Peer::State(*a.service).toldReadLostAtPc, "teams pc notice: with the app's notifications switched off nothing is shown or marked");
        Peer::SetPcNotifications(*a.service, true);
        a.Tick();
        CHECK(shown->size() == 3 && Peer::State(*a.service).toldReadLostAtPc, "teams pc notice: it is told once they are on again");
        a.Send();

        // Nothing can post either, so the channel's own notice has no way out: the PC is still told.
        readerBack();
        a.Tick();
        a.Send();
        const size_t underLegend = channel->Replies(legend).size();
        Peer::SetRouting(*a.service, L"", L"", L"", L"");
        a.Tick();
        a.Tick(T::kCapabilityLossGraceMs);
        a.Send();
        CHECK(shown->size() == 4 && channel->Replies(legend).size() == underLegend, "teams pc notice: with nothing that posts the PC is told although the channel cannot be");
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
    TestQuestionByATap();
    TestQuestionStepAndWords();
    TestQuestionFirstAnswerWins();
    TestQuestionAndTheTranscript();
    TestApprovalNoticeAndRawEnter();
    TestNewSessionThreeSteps();
    TestNewSessionDefaults();
    TestNewSessionDefaultsEndAndRefusals();
    TestNewSessionTypedPicks();
    TestLegendCommands();
    TestSearchPicksByEmoji();
    TestWaitingReply();
    TestHoldNoticeAndStart();
    TestAutoRestartOnTheCard();
    TestSessionNote();
    TestRetitle();
    TestSideQuestionFromTeams();
    TestChannelList();
    TestLostReaderToldAtThePc();
}
