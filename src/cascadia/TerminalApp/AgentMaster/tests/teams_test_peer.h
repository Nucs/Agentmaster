// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — the harness's way INTO the real TeamsService (TEAMS_CHANNEL.md §15.13, M9), in two parts:
//
//   * FakeChannel: a stand-in for ONE Teams channel behind GraphClient. It answers the Graph calls the connector makes —
//     the channel's delta, a root, a thread's replies by pages (newest first, 50 at most, `@odata.nextLink`), one message,
//     a post, a reply, an edit, setReaction / unsetReaction — from a list of messages in memory, with a clock of its own
//     (Graph's: the Date header and every createdDateTime). The "Teams client" side (UserPosts, UserReplies, UserReacts)
//     writes into the same list, as the owner or as anyone else. It encodes what was MEASURED in the owner's channel
//     (TEAMS.md §15.1 #14b): a new reply, a reaction on a reply and a reaction on a root each bring the thread's root into
//     the next delta read; replies are listed newest first.
//   * TeamsServiceTestPeer: the friend TeamsService.h names. It arms a service that was never started (the stand-in as its
//     client, a token no sign-in made, no wait between reads), then runs ONE poll or sends the queued writes the way the
//     service's own threads do — with no thread, no clock to wait for and no network.
//
// M10 (§15.3, §15.4) added: the channel's own facts (its kind, `membershipType`, with a status the test picks), a message
// removed for good (a 404, as a deleted legend answers), SEVERAL services on one stand-in (each an install of its own:
// ArmAtStart, SetInstall), and the tick's start checks run by hand (Tick).
//
// M14 (§15.12) added: the window step's census asked on the caller's thread (SetCensusOnCaller: the app asks it on a
// worker), the two settings the model step reads (SetLaunchSettings), the tick's step for the windows' answers to a
// launch (SettleLaunchAnswers), and an event of the Search agent handed in by hand (SearchEvent, SearchRows).
//
// M15 (§15.9) added: a message EDITED in the Teams client (UserEdits: Graph's lastEditedDateTime; an edit through the
// connector sets it too), and the scheduler's check before a send run by hand (PreSendCheck).
//
// M15, part 2 (§15.12) added: the tick's look at the conversation hold's files and at the notes run by hand
// (ConvHoldStep, NotesStep), and the two seams to the engine a test must replace — the AI titler (SetRetitler) and the
// side question (SetSideQuestion, which also makes a question run on the caller's thread): the real ones start a claude.
//
// M16 (§15.4, §15.10) added: the owner's teams and their channels in the stand-in (AddTeam, AddTeamChannel, and how
// each list answers: SetTeamsStatus, SetTeamChannelsStatus), the app's switch for notifications (SetPcNotifications),
// and the PC's notice step in Tick, right after the capability step, as the tick runs it.
//
// A header of its own (as messaging_test_peer.h): one program may define a class only once, and the service's tests may
// be split over files later.
//
// ⚠ Only for a service that was never started (no Apply with teamsEnabled): nothing here waits for a thread, and the
// service's threads would run beside the test.

#pragma once

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <cwchar>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../GraphClient.h"
#include "../TeamsAuth.h"
#include "../TeamsModels.h"
#include "../TeamsService.h"

namespace Agentmaster::Teams
{
    /// <summary>A Unix time in ms as Graph writes times ("2026-11-18T11:42:29.199Z"): what the stand-in puts on messages.</summary>
    /// <param name="unixMs">The time (Unix ms, not negative).</param>
    /// <returns>The ISO text ("" when the time cannot be converted).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring FakeGraphTime(int64_t unixMs)
    {
        const std::time_t secs = static_cast<std::time_t>(unixMs / 1000);
        std::tm utc{};
        if (gmtime_s(&utc, &secs) != 0)
        {
            return {};
        }
        wchar_t buf[40] = {};
        swprintf_s(buf, L"%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec,
                   static_cast<int>(unixMs % 1000));
        return buf;
    }

    /// <summary>
    /// A stand-in for one Teams channel behind GraphClient (see the file header). Thread-safe by one lock, though the
    /// harness drives it from one thread.
    /// </summary>
    class FakeChannel final : public GraphClient
    {
    public:
        /// <summary>One message of the stand-in channel: a root, or a reply under one.</summary>
        struct Post
        {
            /// <summary>Its id (a number as text, as Teams' ids are).</summary>
            std::wstring id;
            /// <summary>The root it replies to ("" = it is a root).</summary>
            std::wstring rootId;
            /// <summary>Who wrote it (a user's object id).</summary>
            std::wstring userId;
            /// <summary>Its body's HTML, exactly as it was sent.</summary>
            std::wstring html;
            /// <summary>A root's subject.</summary>
            std::wstring subject;
            /// <summary>When it was written (the channel's clock, Unix ms).</summary>
            int64_t createdMs{ 0 };
            /// <summary>When it last changed (the channel's clock, Unix ms).</summary>
            int64_t modifiedMs{ 0 };
            /// <summary>When its words were last EDITED (the channel's clock, Unix ms; 0 = never): Graph's lastEditedDateTime, which a reaction does not move.</summary>
            int64_t editedMs{ 0 };
            /// <summary>It was deleted.</summary>
            bool deleted{ false };
            /// <summary>Its reactions, in the order they were set.</summary>
            std::vector<Reaction> reactions;
            /// <summary>The channel's change counter when this message — or, for a root, anything under it — last changed.</summary>
            uint64_t changed{ 0 };
        };

        /// <summary>One call the connector made, for the tests that count requests.</summary>
        struct CallRecord
        {
            /// <summary>The HTTP method.</summary>
            std::wstring method;
            /// <summary>The path and query asked for (a link Graph handed back is kept as its path).</summary>
            std::wstring path;
        };

        /// <summary>Makes an empty channel whose clock is the PC's now.</summary>
        /// <param name="teamId">The team's id (no character a URL escapes: the stand-in compares paths as text).</param>
        /// <param name="channelId">The channel's id (the same rule).</param>
        /// <param name="ownerId">The owner: every write THROUGH the connector is this user's, as in the real channel.</param>
        /// <exception cref="std::bad_alloc">If the strings cannot be allocated.</exception>
        FakeChannel(const std::wstring& teamId, const std::wstring& channelId, std::wstring ownerId) :
            _base(ChannelMessagesPath(teamId, channelId)),
            _factsPath(_withoutQuery(ChannelFactsPath(teamId, channelId))),
            _ownerId(std::move(ownerId)),
            _clockMs(TeamsNowMs())
        {
        }

        // ----- the channel's own facts (TEAMS_CHANNEL.md §15.4) -----

        /// <summary>Sets the channel's kind: what `membershipType` says ("private" until a test says otherwise).</summary>
        /// <param name="membershipType">"private", "standard", "shared", or any other word.</param>
        /// <exception cref="std::bad_alloc">If the word cannot be stored.</exception>
        void SetKind(const std::wstring& membershipType)
        {
            std::lock_guard lk{ _lock };
            _kind = membershipType;
        }

        /// <summary>Sets how the read of the channel's facts answers: 200 with the kind, or a refusal (403: the token's scope did not do).</summary>
        /// <param name="httpStatus">The status (200 = the kind is told).</param>
        void SetKindStatus(int httpStatus)
        {
            std::lock_guard lk{ _lock };
            _kindStatus = httpStatus;
        }

        // ----- the owner's teams and their channels (TEAMS_CHANNEL.md §15.4: the cog's channel list) -----

        /// <summary>Adds a team the owner is in: GET /me/joinedTeams lists it, in the order the teams were added.</summary>
        /// <param name="teamId">The team's id.</param>
        /// <param name="name">Its name.</param>
        /// <exception cref="std::bad_alloc">If the team cannot be stored.</exception>
        void AddTeam(const std::wstring& teamId, const std::wstring& name)
        {
            std::lock_guard lk{ _lock };
            TeamRow team;
            team.id = teamId;
            team.name = name;
            _teams.push_back(std::move(team));
        }

        /// <summary>Adds a channel to a team that AddTeam added: GET /teams/{team}/channels lists it, in the order added.</summary>
        /// <param name="teamId">The team.</param>
        /// <param name="channelId">The channel's id.</param>
        /// <param name="name">Its name.</param>
        /// <param name="membershipType">Its kind as Graph words it ("private", "standard", "shared"; "" = Graph names none).</param>
        /// <returns>True when the team is known (the channel was added).</returns>
        /// <exception cref="std::bad_alloc">If the channel cannot be stored.</exception>
        bool AddTeamChannel(const std::wstring& teamId, const std::wstring& channelId, const std::wstring& name, const std::wstring& membershipType)
        {
            std::lock_guard lk{ _lock };
            for (TeamRow& team : _teams)
            {
                if (team.id == teamId)
                {
                    team.channels.push_back(TeamChannelRow{ channelId, name, membershipType });
                    return true;
                }
            }
            return false;
        }

        /// <summary>Sets how the list of the owner's teams answers: 200 with the teams, or a refusal (403: the token's scope did not do).</summary>
        /// <param name="httpStatus">The status (200 = the teams are listed).</param>
        void SetTeamsStatus(int httpStatus)
        {
            std::lock_guard lk{ _lock };
            _teamsStatus = httpStatus;
        }

        /// <summary>Sets how the list of ONE team's channels answers: 200 with them, or a refusal.</summary>
        /// <param name="teamId">The team (one that AddTeam added; any other id changes nothing).</param>
        /// <param name="httpStatus">The status (200 = the channels are listed).</param>
        void SetTeamChannelsStatus(const std::wstring& teamId, int httpStatus)
        {
            std::lock_guard lk{ _lock };
            for (TeamRow& team : _teams)
            {
                if (team.id == teamId)
                {
                    team.channelsStatus = httpStatus;
                }
            }
        }

        // ----- the channel's clock (Graph's) -----

        /// <summary>Sets the channel's clock: what the Date header and every later createdDateTime say.</summary>
        /// <param name="unixMs">The time (Unix ms).</param>
        void SetClock(int64_t unixMs)
        {
            std::lock_guard lk{ _lock };
            _clockMs = unixMs;
        }

        /// <summary>The channel's clock now.</summary>
        /// <returns>Unix ms.</returns>
        int64_t Clock() const
        {
            std::lock_guard lk{ _lock };
            return _clockMs;
        }

        // ----- the Teams client's side: a person writes in the channel -----

        /// <summary>A user writes a new post (a root).</summary>
        /// <param name="userId">Who writes.</param>
        /// <param name="html">The body's HTML.</param>
        /// <param name="createdMs">When (0 = the channel's clock now).</param>
        /// <returns>The post's id.</returns>
        /// <exception cref="std::bad_alloc">If the message cannot be stored.</exception>
        std::wstring UserPosts(const std::wstring& userId, const std::wstring& html, int64_t createdMs = 0)
        {
            std::lock_guard lk{ _lock };
            return _add(L"", userId, html, L"", createdMs);
        }

        /// <summary>A user writes a reply under a root.</summary>
        /// <param name="rootId">The root.</param>
        /// <param name="userId">Who writes.</param>
        /// <param name="html">The body's HTML.</param>
        /// <param name="createdMs">When (0 = the channel's clock now).</param>
        /// <returns>The reply's id ("" when the root does not exist).</returns>
        /// <exception cref="std::bad_alloc">If the message cannot be stored.</exception>
        std::wstring UserReplies(const std::wstring& rootId, const std::wstring& userId, const std::wstring& html, int64_t createdMs = 0)
        {
            std::lock_guard lk{ _lock };
            if (!_find(rootId))
            {
                return {};
            }
            return _add(rootId, userId, html, L"", createdMs);
        }

        /// <summary>A user puts an emoji on a message (a root or a reply).</summary>
        /// <param name="messageId">The message.</param>
        /// <param name="userId">Who reacts.</param>
        /// <param name="emoji">The emoji.</param>
        /// <param name="atMs">When (0 = the channel's clock now).</param>
        /// <returns>True when the message exists.</returns>
        /// <exception cref="std::bad_alloc">If the reaction cannot be stored.</exception>
        bool UserReacts(const std::wstring& messageId, const std::wstring& userId, std::wstring_view emoji, int64_t atMs = 0)
        {
            std::lock_guard lk{ _lock };
            return _react(messageId, userId, emoji, true, atMs);
        }

        /// <summary>A user edits a message's words, in the Teams client: the body changes and the message is marked as edited.</summary>
        /// <param name="messageId">The message.</param>
        /// <param name="html">The new body's HTML.</param>
        /// <returns>True when the message exists.</returns>
        /// <exception cref="std::bad_alloc">If the body cannot be stored.</exception>
        bool UserEdits(const std::wstring& messageId, const std::wstring& html)
        {
            std::lock_guard lk{ _lock };
            Post* p = _find(messageId);
            if (!p)
            {
                return false;
            }
            p->html = html;
            p->modifiedMs = _clockMs;
            p->editedMs = _clockMs;
            _touch(*p);
            _clockMs += kTickMs;
            return true;
        }

        /// <summary>A user deletes a message: it stays listed, marked deleted (as Graph lists a deleted message).</summary>
        /// <param name="messageId">The message.</param>
        /// <returns>True when the message exists.</returns>
        bool UserDeletes(const std::wstring& messageId)
        {
            std::lock_guard lk{ _lock };
            Post* p = _find(messageId);
            if (!p)
            {
                return false;
            }
            p->deleted = true;
            p->modifiedMs = _clockMs;
            _touch(*p);
            return true;
        }

        /// <summary>
        /// Removes a message for good, and for a root everything under it: every later call that names it answers 404, as
        /// Graph answers for a post that is gone. (UserDeletes keeps the message listed, marked deleted.)
        /// </summary>
        /// <param name="messageId">The message.</param>
        /// <returns>True when a message was removed.</returns>
        bool Purge(const std::wstring& messageId)
        {
            std::lock_guard lk{ _lock };
            const size_t before = _posts.size();
            _posts.erase(std::remove_if(_posts.begin(), _posts.end(), [&messageId](const Post& p) { return p.id == messageId || p.rootId == messageId; }), _posts.end());
            return _posts.size() != before;
        }

        /// <summary>
        /// Leaves a reply out of the replies LISTING until Reveal (the message itself can still be read by its id): Graph can
        /// list a reply after it lists a newer one (TEAMS.md §15.2, O10). Neither call changes the delta.
        /// </summary>
        /// <param name="replyId">The reply.</param>
        /// <exception cref="std::bad_alloc">If the id cannot be stored.</exception>
        void HideFromListing(const std::wstring& replyId)
        {
            std::lock_guard lk{ _lock };
            _hidden.insert(replyId);
        }

        /// <summary>Lists a reply again that HideFromListing left out.</summary>
        /// <param name="replyId">The reply.</param>
        void Reveal(const std::wstring& replyId)
        {
            std::lock_guard lk{ _lock };
            _hidden.erase(replyId);
        }

        // ----- failures -----

        /// <summary>Makes the next calls fail, whatever they ask.</summary>
        /// <param name="count">How many calls.</param>
        /// <param name="httpStatus">The status they answer (0 = no answer at all: a transport failure).</param>
        void FailNext(int count, int httpStatus)
        {
            FailAfter(0, count, httpStatus);
        }

        /// <summary>Answers some calls as usual, then makes the calls after them fail (the second page of a read, say).</summary>
        /// <param name="answered">How many calls are answered first.</param>
        /// <param name="count">How many calls fail after them.</param>
        /// <param name="httpStatus">The status they answer (0 = no answer at all: a transport failure).</param>
        void FailAfter(int answered, int count, int httpStatus)
        {
            std::lock_guard lk{ _lock };
            _failSkip = answered;
            _failNext = count;
            _failStatus = httpStatus;
        }

        /// <summary>
        /// Makes the next calls of one kind be CARRIED OUT and then answered with nothing: the request reached Graph, and
        /// its answer never reached the PC (a timeout, a sleep). What the read before a retry is for (TEAMS_CHANNEL.md
        /// §15.10). FailNext is the other half: a call that never reached Graph.
        /// </summary>
        /// <param name="count">How many such calls.</param>
        /// <param name="method">Their method ("POST", "PATCH").</param>
        /// <param name="pathEnd">What their path ends with, the query aside: "/replies" is a reply's post, "/messages" a
        /// root's post; "" = any path.</param>
        /// <exception cref="std::bad_alloc">If the words cannot be stored.</exception>
        void LoseAnswers(int count, const std::wstring& method, const std::wstring& pathEnd)
        {
            std::lock_guard lk{ _lock };
            _loseCount = count;
            _loseMethod = method;
            _losePathEnd = pathEnd;
        }

        // ----- what the tests look at -----

        /// <summary>One message by its id.</summary>
        /// <param name="id">The id.</param>
        /// <returns>A copy; nothing when no message has the id.</returns>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        std::optional<Post> Get(const std::wstring& id) const
        {
            std::lock_guard lk{ _lock };
            for (const Post& p : _posts)
            {
                if (p.id == id)
                {
                    return p;
                }
            }
            return std::nullopt;
        }

        /// <summary>The replies under a root, oldest first (hidden ones too).</summary>
        /// <param name="rootId">The root.</param>
        /// <returns>Copies.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        std::vector<Post> Replies(const std::wstring& rootId) const
        {
            std::lock_guard lk{ _lock };
            std::vector<Post> out;
            for (const Post& p : _posts)
            {
                if (p.rootId == rootId)
                {
                    out.push_back(p);
                }
            }
            std::stable_sort(out.begin(), out.end(), [](const Post& a, const Post& b) { return a.createdMs < b.createdMs; });
            return out;
        }

        /// <summary>The channel's roots that carry a subject, oldest first (the legend posts of a test with two installs).</summary>
        /// <param name="subject">The subject.</param>
        /// <returns>Copies.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        std::vector<Post> RootsWithSubject(std::wstring_view subject) const
        {
            std::lock_guard lk{ _lock };
            std::vector<Post> out;
            for (const Post& p : _posts)
            {
                if (p.rootId.empty() && p.subject == subject)
                {
                    out.push_back(p);
                }
            }
            std::stable_sort(out.begin(), out.end(), [](const Post& a, const Post& b) { return a.createdMs < b.createdMs; });
            return out;
        }

        /// <summary>How many replies under a root hold a text in their plain text (PlainTextFromTeamsHtml).</summary>
        /// <param name="rootId">The root.</param>
        /// <param name="needle">The text looked for.</param>
        /// <returns>The count.</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        size_t RepliesHolding(const std::wstring& rootId, std::wstring_view needle) const
        {
            size_t n = 0;
            for (const Post& p : Replies(rootId))
            {
                if (PlainTextFromTeamsHtml(p.html).find(needle) != std::wstring::npos)
                {
                    ++n;
                }
            }
            return n;
        }

        /// <summary>How many calls of a method asked for a path that holds a text ("GET", "/replies").</summary>
        /// <param name="method">The method.</param>
        /// <param name="pathPart">A part of the path (and query).</param>
        /// <returns>The count since the channel was made.</returns>
        size_t Calls(std::wstring_view method, std::wstring_view pathPart) const
        {
            std::lock_guard lk{ _lock };
            size_t n = 0;
            for (const CallRecord& c : _calls)
            {
                if (c.method == method && c.path.find(pathPart) != std::wstring::npos)
                {
                    ++n;
                }
            }
            return n;
        }

        // ----- GraphClient -----

        /// <summary>Answers one Graph call from the messages in memory (see the file header for the calls it knows).</summary>
        /// <param name="method">"GET", "POST" or "PATCH".</param>
        /// <param name="pathOrUrl">A Graph path, or a link this stand-in handed back; anything else is refused, as the real
        /// client refuses it (GraphRequestPath).</param>
        /// <param name="accessToken">The bearer token (an empty one is refused, as the real client refuses it).</param>
        /// <param name="body">The JSON body (a post, an edit, a reaction), or null.</param>
        /// <param name="what">The call's purpose (not used).</param>
        /// <param name="timeoutMs">The receive timeout (not used).</param>
        /// <returns>The answer, with the channel's clock as the server's Date; never throws (a failure inside the stand-in is
        /// a transport failure).</returns>
        GraphResult Call(std::wstring_view method, std::wstring_view pathOrUrl, std::wstring_view accessToken, const json::Value* body, std::wstring_view what,
                         uint32_t timeoutMs = 30000) noexcept override
        {
            (void)what;
            (void)timeoutMs;
            GraphResult r;
            try
            {
                std::lock_guard lk{ _lock };
                const std::optional<std::wstring> requestPath = GraphRequestPath(pathOrUrl);
                if (!requestPath || accessToken.empty())
                {
                    r.transportFailed = true;
                    r.refused = true;
                    r.description = L"refused by the stand-in (no Graph address, or no token)";
                    return r;
                }
                _calls.push_back(CallRecord{ std::wstring{ method }, *requestPath });
                if (_failSkip > 0)
                {
                    --_failSkip; // one of the calls answered before the failures start (FailAfter)
                }
                else if (_failNext > 0)
                {
                    --_failNext;
                    if (_failStatus == 0)
                    {
                        r.transportFailed = true;
                        r.description = L"no answer (the stand-in)";
                    }
                    else
                    {
                        r.httpStatus = _failStatus;
                        r.errorCode = L"StandIn";
                        r.description = L"a failure the test asked for";
                        r.serverDateMs = _clockMs;
                    }
                    return r;
                }
                r.serverDateMs = _clockMs;
                _route(std::wstring{ method }, *requestPath, body, r);
                if (_loseCount > 0 && method == _loseMethod && _pathEndsWith(*requestPath, _losePathEnd))
                {
                    // The call was carried out; its answer is lost on the way (LoseAnswers): no status, no body, no Date.
                    --_loseCount;
                    r = GraphResult{};
                    r.transportFailed = true;
                    r.description = L"the answer was lost (the stand-in)";
                }
            }
            catch (...)
            {
                r = GraphResult{};
                r.transportFailed = true;
                r.description = L"the stand-in threw";
            }
            return r;
        }

        /// <summary>No test uploads a file: answered as a refusal, so nothing ever reaches the real network.</summary>
        /// <param name="method">Not used.</param>
        /// <param name="pathOrUrl">Not used.</param>
        /// <param name="accessToken">Not used.</param>
        /// <param name="contentType">Not used.</param>
        /// <param name="bytes">Not used.</param>
        /// <param name="what">Not used.</param>
        /// <param name="timeoutMs">Not used.</param>
        /// <returns>A refusal.</returns>
        GraphResult Upload(std::wstring_view method, std::wstring_view pathOrUrl, std::wstring_view accessToken, std::wstring_view contentType, const std::string& bytes,
                           std::wstring_view what, uint32_t timeoutMs = 120000) noexcept override
        {
            (void)method;
            (void)pathOrUrl;
            (void)accessToken;
            (void)contentType;
            (void)bytes;
            (void)what;
            (void)timeoutMs;
            return _refusal();
        }

        /// <summary>No test signs in: answered as a refusal, so nothing ever reaches the real network.</summary>
        /// <param name="tenant">Not used.</param>
        /// <param name="endpoint">Not used.</param>
        /// <param name="form">Not used.</param>
        /// <param name="what">Not used.</param>
        /// <param name="timeoutMs">Not used.</param>
        /// <returns>A refusal.</returns>
        GraphResult PostForm(std::wstring_view tenant, std::wstring_view endpoint, const std::string& form, std::wstring_view what, uint32_t timeoutMs = 30000) noexcept override
        {
            (void)tenant;
            (void)endpoint;
            (void)form;
            (void)what;
            (void)timeoutMs;
            return _refusal();
        }

        /// <summary>Nothing is ever in flight here.</summary>
        void Abort() noexcept override
        {
        }

        /// <summary>Nothing is ever in flight here; later calls are still answered (a test stops no service).</summary>
        void Shutdown() noexcept override
        {
        }

    private:
        /// <summary>The answer of the calls this stand-in does not make.</summary>
        /// <returns>A refusal (a transport failure that no retry helps).</returns>
        static GraphResult _refusal() noexcept
        {
            GraphResult r;
            r.transportFailed = true;
            r.refused = true;
            return r;
        }

        /// <summary>A path without its query ("/v1.0/teams/t/channels/c?$select=x" → "/v1.0/teams/t/channels/c").</summary>
        /// <param name="pathAndQuery">The path, with or without a query.</param>
        /// <returns>The path alone.</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        static std::wstring _withoutQuery(const std::wstring& pathAndQuery)
        {
            return pathAndQuery.substr(0, pathAndQuery.find(L'?'));
        }

        /// <summary>Does a path, its query aside, end with some text ("" = every path does)?</summary>
        /// <param name="pathAndQuery">The path, with or without a query.</param>
        /// <param name="end">The ending looked for.</param>
        /// <returns>True when the path ends with it.</returns>
        static bool _pathEndsWith(std::wstring_view pathAndQuery, std::wstring_view end) noexcept
        {
            const std::wstring_view path = pathAndQuery.substr(0, pathAndQuery.find(L'?'));
            return path.size() >= end.size() && path.substr(path.size() - end.size()) == end;
        }

        /// <summary>A message by its id (`_lock` held).</summary>
        /// <param name="id">The id.</param>
        /// <returns>The message; null when there is none.</returns>
        Post* _find(const std::wstring& id) noexcept
        {
            for (Post& p : _posts)
            {
                if (p.id == id)
                {
                    return &p;
                }
            }
            return nullptr;
        }

        /// <summary>
        /// Marks a message changed (`_lock` held): the change counter moves, and a reply's change is its ROOT's change too —
        /// the delta lists the root of a thread in which anything changed (TEAMS.md §15.1 #14b).
        /// </summary>
        /// <param name="p">The message.</param>
        void _touch(Post& p) noexcept
        {
            ++_change;
            p.changed = _change;
            if (!p.rootId.empty())
            {
                if (Post* root = _find(p.rootId))
                {
                    root->changed = _change;
                }
            }
        }

        /// <summary>Stores a new message (`_lock` held) and moves the clock on, so the next message is later.</summary>
        /// <param name="rootId">The root it replies to ("" = a root).</param>
        /// <param name="userId">Who writes.</param>
        /// <param name="html">The body's HTML.</param>
        /// <param name="subject">A root's subject.</param>
        /// <param name="createdMs">When (0 = the channel's clock now).</param>
        /// <returns>The new message's id.</returns>
        /// <exception cref="std::bad_alloc">If the message cannot be stored.</exception>
        std::wstring _add(const std::wstring& rootId, const std::wstring& userId, const std::wstring& html, const std::wstring& subject, int64_t createdMs)
        {
            Post p;
            p.id = std::to_wstring(++_nextId);
            p.rootId = rootId;
            p.userId = userId;
            p.html = html;
            p.subject = subject;
            p.createdMs = createdMs > 0 ? createdMs : _clockMs;
            p.modifiedMs = p.createdMs;
            _posts.push_back(std::move(p));
            _touch(_posts.back());
            _clockMs += kTickMs;
            return _posts.back().id;
        }

        /// <summary>Sets or removes a user's emoji on a message (`_lock` held). One user holds one emoji once.</summary>
        /// <param name="messageId">The message.</param>
        /// <param name="userId">Who reacts.</param>
        /// <param name="emoji">The emoji (compared without its variation selectors).</param>
        /// <param name="set">True to set, false to remove.</param>
        /// <param name="atMs">When (0 = the channel's clock now).</param>
        /// <returns>True when the message exists.</returns>
        /// <exception cref="std::bad_alloc">If the reaction cannot be stored.</exception>
        bool _react(const std::wstring& messageId, const std::wstring& userId, std::wstring_view emoji, bool set, int64_t atMs)
        {
            Post* p = _find(messageId);
            if (!p)
            {
                return false;
            }
            const std::wstring wanted = NormalizeEmoji(emoji);
            const auto same = [&](const Reaction& x) { return x.userId == userId && NormalizeEmoji(x.emoji) == wanted; };
            const bool has = std::any_of(p->reactions.begin(), p->reactions.end(), same);
            if (set && !has)
            {
                Reaction x;
                x.emoji = std::wstring{ emoji };
                x.userId = userId;
                x.atMs = atMs > 0 ? atMs : _clockMs;
                p->reactions.push_back(std::move(x));
            }
            else if (!set && has)
            {
                p->reactions.erase(std::remove_if(p->reactions.begin(), p->reactions.end(), same), p->reactions.end());
            }
            else
            {
                return true; // nothing changes: no new change for the delta
            }
            p->modifiedMs = _clockMs;
            _touch(*p);
            _clockMs += kTickMs;
            return true;
        }

        /// <summary>A message as Graph's chatMessage JSON (the members ParseInboundMessage and ParseReactions read).</summary>
        /// <param name="p">The message.</param>
        /// <returns>The JSON.</returns>
        /// <exception cref="std::bad_alloc">If the object cannot be allocated.</exception>
        json::Value _json(const Post& p) const
        {
            json::Value m = json::Value::MkObj();
            m.Set(L"id", json::Value::MkStr(p.id));
            if (!p.rootId.empty())
            {
                m.Set(L"replyToId", json::Value::MkStr(p.rootId));
            }
            m.Set(L"messageType", json::Value::MkStr(L"message"));
            if (!p.subject.empty())
            {
                m.Set(L"subject", json::Value::MkStr(p.subject));
            }
            m.Set(L"createdDateTime", json::Value::MkStr(FakeGraphTime(p.createdMs)));
            m.Set(L"lastModifiedDateTime", json::Value::MkStr(FakeGraphTime(p.modifiedMs)));
            if (p.editedMs > 0)
            {
                m.Set(L"lastEditedDateTime", json::Value::MkStr(FakeGraphTime(p.editedMs))); // absent (null in Graph) for a message never edited
            }
            if (p.deleted)
            {
                m.Set(L"deletedDateTime", json::Value::MkStr(FakeGraphTime(p.modifiedMs)));
            }
            json::Value user = json::Value::MkObj();
            user.Set(L"id", json::Value::MkStr(p.userId));
            json::Value from = json::Value::MkObj();
            from.Set(L"user", std::move(user));
            m.Set(L"from", std::move(from));
            json::Value body = json::Value::MkObj();
            body.Set(L"contentType", json::Value::MkStr(L"html"));
            body.Set(L"content", json::Value::MkStr(p.deleted ? std::wstring{} : p.html));
            m.Set(L"body", std::move(body));
            m.Set(L"webUrl", json::Value::MkStr(L"https://teams.example/l/" + p.id));
            json::Value reactions = json::Value::MkArr();
            for (const Reaction& x : p.reactions)
            {
                json::Value who = json::Value::MkObj();
                who.Set(L"id", json::Value::MkStr(x.userId));
                json::Value by = json::Value::MkObj();
                by.Set(L"user", std::move(who));
                json::Value one = json::Value::MkObj();
                one.Set(L"reactionType", json::Value::MkStr(x.emoji));
                one.Set(L"createdDateTime", json::Value::MkStr(FakeGraphTime(x.atMs)));
                one.Set(L"user", std::move(by));
                reactions.Push(std::move(one));
            }
            m.Set(L"reactions", std::move(reactions));
            return m;
        }

        /// <summary>A number in a query string ("$top=50&amp;$skiptoken=100").</summary>
        /// <param name="query">The query, without its '?'.</param>
        /// <param name="name">The parameter's name with its '=' ("$top=").</param>
        /// <param name="fallback">The value when the parameter is missing or no number.</param>
        /// <returns>The number.</returns>
        static uint64_t _queryNumber(std::wstring_view query, std::wstring_view name, uint64_t fallback) noexcept
        {
            size_t at = 0;
            while (at <= query.size())
            {
                const size_t amp = query.find(L'&', at);
                const std::wstring_view part = query.substr(at, amp == std::wstring_view::npos ? std::wstring_view::npos : amp - at);
                if (part.substr(0, name.size()) == name && part.size() > name.size())
                {
                    uint64_t v = 0;
                    for (const wchar_t c : part.substr(name.size()))
                    {
                        if (c < L'0' || c > L'9')
                        {
                            return fallback;
                        }
                        v = v * 10 + static_cast<uint64_t>(c - L'0');
                    }
                    return v;
                }
                if (amp == std::wstring_view::npos)
                {
                    break;
                }
                at = amp + 1;
            }
            return fallback;
        }

        /// <summary>A 404, as Graph answers a message that does not exist.</summary>
        /// <param name="r">The answer to fill.</param>
        static void _notFound(GraphResult& r)
        {
            r.httpStatus = 404;
            r.errorCode = L"NotFound";
            r.description = L"no such message in the stand-in";
        }

        /// <summary>Answers one call (`_lock` held): finds what the path names and does what the method asks.</summary>
        /// <param name="method">The method.</param>
        /// <param name="requestPath">The path and query (GraphRequestPath's form).</param>
        /// <param name="body">The JSON body, or null.</param>
        /// <param name="r">The answer to fill (its Date is set by the caller).</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _route(const std::wstring& method, const std::wstring& requestPath, const json::Value* body, GraphResult& r)
        {
            std::wstring path = requestPath;
            std::wstring query;
            if (const size_t q = path.find(L'?'); q != std::wstring::npos)
            {
                query = path.substr(q + 1);
                path.resize(q);
            }
            if (path == _factsPath && method == L"GET")
            {
                // The channel's own facts (TEAMS_CHANNEL.md §15.4): its kind, or the refusal the test asked for.
                if (_kindStatus != 200)
                {
                    r.httpStatus = _kindStatus;
                    r.errorCode = L"Forbidden";
                    r.description = L"the stand-in refuses the read of the channel's facts";
                    return;
                }
                json::Value facts = json::Value::MkObj();
                facts.Set(L"membershipType", json::Value::MkStr(_kind));
                r.httpStatus = 200;
                r.body = std::move(facts);
                return;
            }
            if (path == L"/v1.0/me/joinedTeams" && method == L"GET")
            {
                // The owner's teams (TEAMS_CHANNEL.md §15.4, the cog's channel list), or the refusal the test asked for.
                if (_teamsStatus != 200)
                {
                    r.httpStatus = _teamsStatus;
                    r.errorCode = L"Forbidden";
                    r.description = L"the stand-in refuses the list of the teams";
                    return;
                }
                json::Value value = json::Value::MkArr();
                for (const TeamRow& team : _teams)
                {
                    json::Value o = json::Value::MkObj();
                    o.Set(L"id", json::Value::MkStr(team.id));
                    o.Set(L"displayName", json::Value::MkStr(team.name));
                    value.Push(std::move(o));
                }
                json::Value listed = json::Value::MkObj();
                listed.Set(L"value", std::move(value));
                r.httpStatus = 200;
                r.body = std::move(listed);
                return;
            }
            {
                // One team's channels: "/v1.0/teams/{team}/channels" — the path of the channel's facts and the paths of
                // its messages are longer (a channel id follows), so the ending tells them apart.
                static const std::wstring kTeamsPrefix = L"/v1.0/teams/";
                static const std::wstring kChannelsSuffix = L"/channels";
                if (method == L"GET" && path.size() > kTeamsPrefix.size() + kChannelsSuffix.size() && path.rfind(kTeamsPrefix, 0) == 0 &&
                    path.compare(path.size() - kChannelsSuffix.size(), kChannelsSuffix.size(), kChannelsSuffix) == 0)
                {
                    const std::wstring teamSegment = path.substr(kTeamsPrefix.size(), path.size() - kTeamsPrefix.size() - kChannelsSuffix.size());
                    for (const TeamRow& team : _teams)
                    {
                        if (PathSegment(team.id) != teamSegment)
                        {
                            continue;
                        }
                        if (team.channelsStatus != 200)
                        {
                            r.httpStatus = team.channelsStatus;
                            r.errorCode = L"Forbidden";
                            r.description = L"the stand-in refuses the list of this team's channels";
                            return;
                        }
                        json::Value value = json::Value::MkArr();
                        for (const TeamChannelRow& channel : team.channels)
                        {
                            json::Value o = json::Value::MkObj();
                            o.Set(L"id", json::Value::MkStr(channel.id));
                            o.Set(L"displayName", json::Value::MkStr(channel.name));
                            if (!channel.membershipType.empty())
                            {
                                o.Set(L"membershipType", json::Value::MkStr(channel.membershipType));
                            }
                            value.Push(std::move(o));
                        }
                        json::Value listed = json::Value::MkObj();
                        listed.Set(L"value", std::move(value));
                        r.httpStatus = 200;
                        r.body = std::move(listed);
                        return;
                    }
                    _notFound(r); // a team the owner is not in
                    return;
                }
            }
            if (path.rfind(_base, 0) != 0)
            {
                _notFound(r);
                return;
            }
            // The segments after "…/messages": none (the channel's messages), "delta", "{root}", "{root}/replies",
            // "{root}/replies/{reply}", and "setReaction" / "unsetReaction" after a message.
            std::vector<std::wstring> segs;
            {
                const std::wstring rest = path.substr(_base.size());
                size_t at = 0;
                while (at < rest.size())
                {
                    if (rest[at] == L'/')
                    {
                        ++at;
                        continue;
                    }
                    const size_t slash = rest.find(L'/', at);
                    segs.push_back(rest.substr(at, slash == std::wstring::npos ? std::wstring::npos : slash - at));
                    if (slash == std::wstring::npos)
                    {
                        break;
                    }
                    at = slash + 1;
                }
            }
            const std::wstring content = body && body->Find(L"body") ? body->Find(L"body")->StrAt(L"content") : std::wstring{};
            const bool reaction = !segs.empty() && (segs.back() == L"setReaction" || segs.back() == L"unsetReaction");
            if (reaction && method == L"POST" && (segs.size() == 2 || (segs.size() == 4 && segs[1] == L"replies")))
            {
                // A reaction through the connector is the OWNER's, like every write it makes.
                const std::wstring target = segs.size() == 2 ? segs[0] : segs[2];
                if (!_react(target, _ownerId, body ? body->StrAt(L"reactionType") : std::wstring{}, segs.back() == L"setReaction", 0))
                {
                    _notFound(r);
                    return;
                }
                r.httpStatus = 204;
                return;
            }
            if (segs.empty() && method == L"POST")
            {
                const std::wstring id = _add(L"", _ownerId, content, body ? body->StrAt(L"subject") : std::wstring{}, 0);
                r.httpStatus = 201;
                r.body = _json(*_find(id));
                return;
            }
            if (segs.empty() && method == L"GET")
            {
                // The channel's messages: its ROOTS, the thread that changed last first — Graph sorts them "by the last
                // modified date of the entire reply chain" —, `$top` of them at most (20 when not said, 50 at most), from
                // `$skiptoken` on.
                std::vector<const Post*> roots;
                for (const Post& p : _posts)
                {
                    if (p.rootId.empty())
                    {
                        roots.push_back(&p);
                    }
                }
                std::stable_sort(roots.begin(), roots.end(), [](const Post* a, const Post* b) { return a->changed > b->changed; });
                const size_t top = static_cast<size_t>((std::min)(uint64_t{ 50 }, (std::max)(uint64_t{ 1 }, _queryNumber(query, L"$top=", 20))));
                const size_t skip = static_cast<size_t>(_queryNumber(query, L"$skiptoken=", 0));
                json::Value value = json::Value::MkArr();
                for (size_t k = skip; k < roots.size() && k < skip + top; ++k)
                {
                    value.Push(_json(*roots[k]));
                }
                json::Value page = json::Value::MkObj();
                page.Set(L"value", std::move(value));
                if (skip + top < roots.size())
                {
                    page.Set(L"@odata.nextLink",
                             json::Value::MkStr(L"https://graph.microsoft.com" + _base + L"?$top=" + std::to_wstring(top) + L"&$skiptoken=" + std::to_wstring(skip + top)));
                }
                r.httpStatus = 200;
                r.body = std::move(page);
                return;
            }
            if (segs.size() == 1 && segs[0] == L"delta" && method == L"GET")
            {
                // Every root that changed since the token's counter (a first sync: every root), oldest change first.
                const uint64_t since = _queryNumber(query, L"$deltatoken=", 0);
                std::vector<const Post*> roots;
                for (const Post& p : _posts)
                {
                    if (p.rootId.empty() && p.changed > since)
                    {
                        roots.push_back(&p);
                    }
                }
                std::stable_sort(roots.begin(), roots.end(), [](const Post* a, const Post* b) { return a->changed < b->changed; });
                json::Value value = json::Value::MkArr();
                for (const Post* p : roots)
                {
                    value.Push(_json(*p));
                }
                json::Value page = json::Value::MkObj();
                page.Set(L"value", std::move(value));
                page.Set(L"@odata.deltaLink", json::Value::MkStr(L"https://graph.microsoft.com" + _base + L"/delta?$deltatoken=" + std::to_wstring(_change)));
                r.httpStatus = 200;
                r.body = std::move(page);
                return;
            }
            if (segs.size() == 1)
            {
                Post* root = _find(segs[0]);
                if (!root || !root->rootId.empty())
                {
                    _notFound(r);
                    return;
                }
                if (method == L"PATCH")
                {
                    // An edit of a root: the body, and the subject as it was sent (a PATCH without one clears it, TEAMS.md §15.4).
                    root->html = content;
                    root->subject = body ? body->StrAt(L"subject") : std::wstring{};
                    root->modifiedMs = _clockMs;
                    root->editedMs = _clockMs; // an edit through the connector marks the message as edited too, as in Graph
                    _touch(*root);
                    _clockMs += kTickMs;
                    r.httpStatus = 204;
                    return;
                }
                if (method == L"GET")
                {
                    r.httpStatus = 200;
                    r.body = _json(*root);
                    return;
                }
            }
            if (segs.size() == 2 && segs[1] == L"replies")
            {
                if (!_find(segs[0]))
                {
                    _notFound(r);
                    return;
                }
                if (method == L"POST")
                {
                    const std::wstring id = _add(segs[0], _ownerId, content, L"", 0);
                    r.httpStatus = 201;
                    r.body = _json(*_find(id));
                    return;
                }
                if (method == L"GET")
                {
                    // Newest first, `$top` of them at most (Graph gives 50 at most), from `$skiptoken` on; a link to the older
                    // page while replies are left.
                    std::vector<const Post*> listed;
                    for (const Post& p : _posts)
                    {
                        if (p.rootId == segs[0] && _hidden.count(p.id) == 0)
                        {
                            listed.push_back(&p);
                        }
                    }
                    std::stable_sort(listed.begin(), listed.end(), [](const Post* a, const Post* b) { return a->createdMs > b->createdMs; });
                    const size_t top = static_cast<size_t>((std::min)(uint64_t{ 50 }, (std::max)(uint64_t{ 1 }, _queryNumber(query, L"$top=", 20))));
                    const size_t skip = static_cast<size_t>(_queryNumber(query, L"$skiptoken=", 0));
                    json::Value value = json::Value::MkArr();
                    for (size_t k = skip; k < listed.size() && k < skip + top; ++k)
                    {
                        value.Push(_json(*listed[k]));
                    }
                    json::Value page = json::Value::MkObj();
                    page.Set(L"value", std::move(value));
                    if (skip + top < listed.size())
                    {
                        page.Set(L"@odata.nextLink", json::Value::MkStr(L"https://graph.microsoft.com" + _base + L"/" + segs[0] + L"/replies?$top=" + std::to_wstring(top) +
                                                                        L"&$skiptoken=" + std::to_wstring(skip + top)));
                    }
                    r.httpStatus = 200;
                    r.body = std::move(page);
                    return;
                }
            }
            if (segs.size() == 3 && segs[1] == L"replies")
            {
                Post* reply = _find(segs[2]);
                if (!reply || reply->rootId != segs[0])
                {
                    _notFound(r);
                    return;
                }
                if (method == L"PATCH")
                {
                    reply->html = content;
                    reply->modifiedMs = _clockMs;
                    reply->editedMs = _clockMs;
                    _touch(*reply);
                    _clockMs += kTickMs;
                    r.httpStatus = 204;
                    return;
                }
                if (method == L"GET")
                {
                    r.httpStatus = 200;
                    r.body = _json(*reply);
                    return;
                }
            }
            r.httpStatus = 400;
            r.errorCode = L"BadRequest";
            r.description = L"a call the stand-in does not know";
        }

        /// <summary>How far the channel's clock moves at every write (ms), so messages get times of their own, in order.</summary>
        static constexpr int64_t kTickMs = 1000;

        /// <summary>"/v1.0/teams/{team}/channels/{channel}/messages": the start of every message path this channel answers.</summary>
        const std::wstring _base;
        /// <summary>"/v1.0/teams/{team}/channels/{channel}": the channel's own facts (its kind).</summary>
        const std::wstring _factsPath;
        /// <summary>The owner: the user of every write that comes through the connector.</summary>
        const std::wstring _ownerId;
        /// <summary>Guards every member below.</summary>
        mutable std::mutex _lock;
        /// <summary>The channel's clock (Unix ms).</summary>
        int64_t _clockMs;
        /// <summary>The channel's kind: what `membershipType` says.</summary>
        std::wstring _kind{ L"private" };
        /// <summary>How the read of the channel's facts answers (200 = with the kind).</summary>
        int _kindStatus{ 200 };
        /// <summary>One channel of a team the owner is in (AddTeamChannel).</summary>
        struct TeamChannelRow
        {
            /// <summary>The channel's id.</summary>
            std::wstring id;
            /// <summary>Its name.</summary>
            std::wstring name;
            /// <summary>Its kind as Graph words it ("" = Graph names none).</summary>
            std::wstring membershipType;
        };
        /// <summary>One team the owner is in (AddTeam).</summary>
        struct TeamRow
        {
            /// <summary>The team's id.</summary>
            std::wstring id;
            /// <summary>Its name.</summary>
            std::wstring name;
            /// <summary>How the list of its channels answers (200 = with them).</summary>
            int channelsStatus{ 200 };
            /// <summary>Its channels, in the order they were added.</summary>
            std::vector<TeamChannelRow> channels;
        };
        /// <summary>The owner's teams, in the order they were added (the cog's channel list, §15.4).</summary>
        std::vector<TeamRow> _teams;
        /// <summary>How the list of the owner's teams answers (200 = with them).</summary>
        int _teamsStatus{ 200 };
        /// <summary>The messages, in the order they were made.</summary>
        std::vector<Post> _posts;
        /// <summary>The replies left out of the listing (HideFromListing).</summary>
        std::set<std::wstring> _hidden;
        /// <summary>The calls made, in order.</summary>
        std::vector<CallRecord> _calls;
        /// <summary>The change counter: it moves at every change, and the delta's token is its value.</summary>
        uint64_t _change{ 0 };
        /// <summary>The last id given out (ids count up from 1001).</summary>
        int _nextId{ 1000 };
        /// <summary>How many calls are still answered before the failures start (FailAfter).</summary>
        int _failSkip{ 0 };
        /// <summary>How many of the calls after them fail (FailNext, FailAfter).</summary>
        int _failNext{ 0 };
        /// <summary>The status they answer (0 = no answer).</summary>
        int _failStatus{ 0 };
        /// <summary>How many calls are still carried out and then left unanswered (LoseAnswers).</summary>
        int _loseCount{ 0 };
        /// <summary>The method of the calls whose answers are lost.</summary>
        std::wstring _loseMethod;
        /// <summary>What the path of such a call ends with ("" = any).</summary>
        std::wstring _losePathEnd;
    };

    /// <summary>
    /// The suite's way into the service (TeamsService.h names it a friend): it sets what the service's start and its tick would
    /// set, and runs one poll or the queued writes the way the poll and the send threads do. ⚠ Only for a service that was
    /// never started: nothing here waits for a thread.
    /// </summary>
    struct TeamsServiceTestPeer
    {
        /// <summary>
        /// Arms a never-started service on a stand-in channel: the client, a token that can make every kind of call (no
        /// sign-in, no Azure CLI), the owner, an empty state for the channel marked as loaded, and no wait between reads.
        /// The start's checks count as DONE: the channel is private, and this install holds it (§15.3, §15.4) — so a test
        /// of what a working install does needs no legend and no lease. ArmAtStart leaves the checks to run.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="channel">The stand-in (FakeChannel).</param>
        /// <param name="teamId">The team's id (the same one the stand-in was made with).</param>
        /// <param name="channelId">The channel's id.</param>
        /// <param name="owner">The owner (its id is the token's user).</param>
        /// <exception cref="std::bad_alloc">If the state cannot be allocated.</exception>
        static void Arm(TeamsService& s, std::shared_ptr<GraphClient> channel, const std::wstring& teamId, const std::wstring& channelId, const Owner& owner)
        {
            AccessToken token;
            token.token = L"harness-token";
            token.claims.scopes = { L"ChannelMessage.Send", L"ChannelMessage.Read.All", L"ChannelMessage.ReadWrite", L"Channel.ReadBasic.All" };
            token.claims.oid = owner.id;
            token.claims.name = owner.name;
            token.expiresMs = TeamsNowMs() + 3'600'000;
            std::lock_guard lk{ s._mtx };
            s._testAppToken = std::move(token);
            s._readGapMs = 0;
            s._http = std::move(channel);
            s._config = TeamsConfig{};
            s._config.enabled = true;
            s._config.teamId = teamId;
            s._config.channelId = channelId;
            s._config.useAzureCli = false; // never run `az` from a test
            s._config.soleMemberConfirmed = true;
            s._owner = owner;
            s._state = ChannelState{};
            s._state.teamId = teamId;
            s._state.channelId = channelId;
            s._stateLoaded = true;
            s._startedMs = TeamsNowMs();
            s._postsBy = L"the app";
            s._editsBy = L"the app";
            s._readsBy = L"the app";
            s._reactsBy = L"the app";
            // The start's checks, as a run that passed them leaves them.
            s._hold = Hold::Working;
            s._channelKind = ChannelKind::Private;
            s._kindDecided = true;
            s._kindAskedWith = kSourceBitApp;
            s._leaseDecided = true;
            s._channelSearched = true;
        }

        /// <summary>
        /// Arms a never-started service as Arm does, and leaves the start's checks OPEN, as a real start does (§15.3, §15.4):
        /// the channel's kind is not asked yet, no legend is looked for, no lease is read. The test then runs Tick and Poll
        /// as the tick and the poll threads would. Several services armed on ONE stand-in are several installs in one
        /// channel: each gets an identity of its own.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="channel">The stand-in (FakeChannel).</param>
        /// <param name="teamId">The team's id (the same one the stand-in was made with).</param>
        /// <param name="channelId">The channel's id.</param>
        /// <param name="owner">The owner (its id is the token's user).</param>
        /// <param name="install">This install's identity in the channel (InstallIdentityOf of a made-up PC and profile).</param>
        /// <exception cref="std::bad_alloc">If the state cannot be allocated.</exception>
        static void ArmAtStart(TeamsService& s, std::shared_ptr<GraphClient> channel, const std::wstring& teamId, const std::wstring& channelId, const Owner& owner,
                               const InstallIdentity& install)
        {
            Arm(s, std::move(channel), teamId, channelId, owner);
            std::lock_guard lk{ s._mtx };
            s._install = install;
            s._hold = Hold::Checking;
            s._channelKind = ChannelKind::Unknown;
            s._kindDecided = false;
            s._kindAskedWith = 0;
            s._leaseDecided = false;
            s._channelSearched = false;
        }

        /// <summary>
        /// One pass of the tick's part that M10 added, as TeamsService::_tickOnce runs it: the start's checks, and — for an
        /// install that works — the notices of a lost reader or editor and the legend's step. The threads' step (it follows
        /// the fleet's sessions and their transcripts) and the Search root are left out: they are other tests' subject.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms; the legend is built at most every 5 s of it).</param>
        /// <returns>True when the install works in the channel after this pass's checks.</returns>
        /// <exception cref="std::bad_alloc">If a request or a post cannot be built.</exception>
        static bool Tick(TeamsService& s, int64_t nowMs)
        {
            const bool works = s._startChecksStep(nowMs);
            if (works)
            {
                s._capabilityStep(nowMs);
                s._pcNoticeStep(nowMs); // §15.10 (M16): the PC's own notification, right after it, as the tick runs it
                s._legendStep(nowMs);
            }
            return works;
        }

        /// <summary>Where the start's checks stand.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The hold.</returns>
        static Hold HoldOf(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._hold;
        }

        /// <summary>The install that holds the channel, as a silent install read it.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The newest lease (empty members while this install is not silent).</returns>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        static LeaseInfo HolderOf(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._holder;
        }

        /// <summary>The channel's kind as the service decided it.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The kind (Unknown while it is not decided, too: KindDecided tells them apart).</returns>
        static ChannelKind KindOf(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._channelKind;
        }

        /// <summary>Was the channel's kind decided in this run?</summary>
        /// <param name="s">The service.</param>
        /// <returns>True when it was.</returns>
        static bool KindDecided(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._kindDecided;
        }

        /// <summary>Sets the three M10 settings, as an Apply would (teamsAllowSharedChannel, teamsInbound).</summary>
        /// <param name="s">The service.</param>
        /// <param name="allowShared">teamsAllowSharedChannel.</param>
        /// <param name="inbound">teamsInbound.</param>
        static void SetChannelRules(TeamsService& s, bool allowShared, InboundMode inbound)
        {
            std::lock_guard lk{ s._mtx };
            s._config.allowSharedChannel = allowShared;
            s._config.inbound = inbound;
        }

        /// <summary>
        /// Sets what the router found, as its step would: which source posts, edits, reads and reacts ("" = none can). The
        /// token itself is not changed (SetTokenScopes does that): this is what the tick's decisions read.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="posts">The source that posts.</param>
        /// <param name="edits">The source that edits.</param>
        /// <param name="reads">The source that reads.</param>
        /// <param name="reacts">The source that reacts.</param>
        /// <exception cref="std::bad_alloc">If the words cannot be stored.</exception>
        static void SetRouting(TeamsService& s, const std::wstring& posts, const std::wstring& edits, const std::wstring& reads, const std::wstring& reacts)
        {
            std::lock_guard lk{ s._mtx };
            s._postsBy = posts;
            s._editsBy = edits;
            s._readsBy = reads;
            s._reactsBy = reacts;
        }

        /// <summary>
        /// Sets the app's master switch for notifications as an Apply would (AppSettings::notificationsEnabled, §15.10):
        /// off, a lost reader is not told at the PC and not marked as told.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="on">The switch.</param>
        static void SetPcNotifications(TeamsService& s, bool on)
        {
            std::lock_guard lk{ s._mtx };
            s._pcNotifications = on;
        }

        /// <summary>Changes the scopes of the stand-in token: what the connector's calls are routed by.</summary>
        /// <param name="s">The service (armed).</param>
        /// <param name="scopes">The scopes.</param>
        /// <exception cref="std::bad_alloc">If the scopes cannot be stored.</exception>
        static void SetTokenScopes(TeamsService& s, const std::vector<std::wstring>& scopes)
        {
            std::lock_guard lk{ s._mtx };
            if (s._testAppToken)
            {
                s._testAppToken->claims.scopes = scopes;
            }
        }

        /// <summary>Makes a silent install's next poll read the newest lease again, as when kSilentRecheckMs have passed.</summary>
        /// <param name="s">The service.</param>
        static void MakeSilentRecheckDue(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            s._silentCheckedMs = 0;
        }

        /// <summary>
        /// Says that an app is configured (teamsClientId), as an Apply would: only such an install is expected to read, so
        /// only it tells a lost reader (§15.10). No sign-in starts: the stand-in token stays the app's token.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="clientId">The app's id (any text).</param>
        /// <exception cref="std::bad_alloc">If the id cannot be stored.</exception>
        static void SetClientId(TeamsService& s, const std::wstring& clientId)
        {
            std::lock_guard lk{ s._mtx };
            s._config.clientId = clientId;
        }

        /// <summary>
        /// Runs the step that tells a lost reader or editor (§15.10) with the Azure CLI switch as the test names it — for
        /// this ONE step only. The lost editor's notice is for an install with the switch on; the switch itself must stay
        /// off in a test, or the next send would ask the real `az` for a token.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        /// <param name="azureCliOn">teamsUseAzureCli, for this step.</param>
        /// <exception cref="std::bad_alloc">If a notice cannot be built.</exception>
        static void CapabilityStep(TeamsService& s, int64_t nowMs, bool azureCliOn)
        {
            bool was = false;
            {
                std::lock_guard lk{ s._mtx };
                was = s._config.useAzureCli;
                s._config.useAzureCli = azureCliOn;
            }
            try
            {
                s._capabilityStep(nowMs);
            }
            catch (...)
            {
                // The switch goes back before anything else runs: a send with it on would start `az`.
                std::lock_guard lk{ s._mtx };
                s._config.useAzureCli = was;
                throw;
            }
            std::lock_guard lk{ s._mtx };
            s._config.useAzureCli = was;
        }

        /// <summary>Sets the markers of other tools (teamsForeignMarkers), as an Apply would.</summary>
        /// <param name="s">The service.</param>
        /// <param name="markers">The markers, separated by spaces.</param>
        static void SetForeignMarkers(TeamsService& s, const std::wstring& markers)
        {
            std::lock_guard lk{ s._mtx };
            s._config.foreignMarkers = markers;
        }

        /// <summary>Gives a session a thread whose root is a message of the channel, its history marked as replayed.</summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">The thread's root.</param>
        /// <exception cref="std::bad_alloc">If the thread cannot be stored.</exception>
        static void AddThread(TeamsService& s, const std::wstring& sessionId, const std::wstring& rootId)
        {
            Thread t;
            t.sessionId = sessionId;
            t.rootId = rootId;
            t.historyDone = true;
            std::lock_guard lk{ s._mtx };
            s._state.threads[sessionId] = std::move(t);
        }

        /// <summary>The service's state as it would be saved.</summary>
        /// <param name="s">The service.</param>
        /// <returns>A copy.</returns>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        static ChannelState State(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._state;
        }

        /// <summary>Changes the state as another part of the service would, or as a state file read at a start would set it.</summary>
        /// <param name="s">The service.</param>
        /// <param name="change">The change.</param>
        static void EditState(TeamsService& s, const std::function<void(ChannelState&)>& change)
        {
            std::lock_guard lk{ s._mtx };
            change(s._state);
        }

        /// <summary>
        /// Forgets what only this run knows — what a restart loses: the fingerprints of the posts it queued, the new posts it
        /// started a step for, the prompts it follows, each thread's runtime.
        /// </summary>
        /// <param name="s">The service.</param>
        static void ForgetRun(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            s._ownFingerprints.clear();
            s._wizardRoots.clear();
            s._wizardRepliesMs.clear();
            s._tracks.clear();
            s._teamsPrompts.clear();
            s._runtime.clear();
            s._startedMs = TeamsNowMs();
            // M11: the reads that waited, which threads were active, which writes ended, the pace's triggers.
            s._pendingReads.clear();
            s._fullSync = false;
            s._threadActiveMs.clear();
            s._threadWriteEndedMs.clear();
            s._lastAlertMs = 0;
            s._lastOwnerActionMs = 0;
            s._pollStartMs = 0;
            s._prevPollStartMs = 0;
            // M11, part 2: when the last drawing-only card edit went, and which posts' answers came.
            s._lastSlowCardEditMs = 0;
            s._answeredPostMs.clear();
            s._lastThreadsStepMs = 0;
            // M12: the posts this run knew as its own outside the session threads, and the cards a read of the channel found.
            s._runOwnPosts.clear();
            s._adoptCandidates.clear();
            s._searchCandidateId.clear();
            s._searchCandidateMs = 0;
            s._adoptDue = false;
            s._adoptSeenCount = 0;
            // M13: the question dialogs (their requests end with the process), the approval notices that waited for a
            // picture, and when the raw Enter was last pressed.
            s._dialogs.clear();
            s._asksSeen.clear();
            s._approvalAlerts.clear();
            s._lastEnterKeyMs.clear();
            // M14: the last search answer's rows and its key (a watch that an earlier run left on its answer names a key
            // this run never has), how far the Search thread was read, and the sessions whose launch was asked.
            s._searchRows.clear();
            s._searchReadToMs = 0;
            s._searchAnswerSerial = 0;
            s._searchAnswerKey.clear();
            s._launching.clear();
            // M15: which refused edits were told, and which waiting replies the check before a send found as they were queued.
            s._waitingRefusedMs.clear();
            s._preSendAliveMs.clear();
            // M15, part 2: the hold notices this run queued, the notes its cards showed, and the side questions that waited
            // (a test's side question runs on the caller, so none is in flight here).
            s._lastConvHoldStepMs = 0;
            s._holdNoticed.clear();
            s._notesShown.clear();
            s._notesEpochSeen = 0;
            s._notesEpochKnown = false;
            s._btwQueue.clear();
            s._btwRunning.clear();
        }

        /// <summary>
        /// Opens a state store for the service and loads the state from it, as the tick thread does at a start
        /// (TeamsService::_loadState, TEAMS_CHANNEL.md §15.11): the file is made when it is not there. The service must be
        /// armed first (the store is the armed channel's). ⚠ The folder must be the test's own: a store has one writer.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="dbPath">The store's file (a scratch folder's "state-….db").</param>
        /// <returns>True when the state is loaded and can be saved; false when the store cannot be used now.</returns>
        /// <exception cref="std::bad_alloc">If the state cannot be allocated.</exception>
        static bool OpenStore(TeamsService& s, const std::wstring& dbPath)
        {
            {
                std::lock_guard lk{ s._mtx };
                s._stateFile = dbPath;
            }
            return s._loadState();
        }

        /// <summary>Saves the state now, as a forced save does (a stop, the save before the owner's replies run).</summary>
        /// <param name="s">The service.</param>
        /// <exception cref="std::bad_alloc">If the document cannot be built.</exception>
        static void Save(TeamsService& s)
        {
            {
                std::lock_guard lk{ s._mtx };
                s._stateDirty = true; // a test changes the state through EditState, which marks nothing
            }
            s._saveState(true);
        }

        /// <summary>Closes the service's state store, as a stop does (its lock is released: another service may open the file).</summary>
        /// <param name="s">The service.</param>
        static void CloseStore(TeamsService& s)
        {
            std::lock_guard saveLk{ s._saveMtx };
            if (s._stateDb)
            {
                s._stateDb->Checkpoint(true);
                s._stateDb.reset();
            }
            s._stateDbResidue.reset();
        }

        /// <summary>How many thread rows the open store holds, as far as its connection knows.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count (0 with no store open).</returns>
        static size_t StoreRows(TeamsService& s)
        {
            std::lock_guard saveLk{ s._saveMtx };
            return s._stateDb ? s._stateDb->TopicRowCount() : 0;
        }

        /// <summary>The problem the status line shows ("" = none).</summary>
        /// <param name="s">The service.</param>
        /// <returns>The text.</returns>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        static std::wstring Problem(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._problem;
        }

        /// <summary>The tick's housekeeping with its hourly part due: the head's lists pruned, the closed sessions' old rows dropped, the state saved.</summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        static void Housekeeping(TeamsService& s, int64_t nowMs)
        {
            {
                std::lock_guard lk{ s._mtx };
                s._lastPruneMs = 0;
            }
            s._housekeeping(nowMs);
        }

        /// <summary>How many cards of this install's wait to be taken back as threads (§15.11).</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t CardsWaiting(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._adoptCandidates.size();
        }

        /// <summary>
        /// The tick's half of the adoption alone (§15.11), which the threads' step runs first: the cards a read of the
        /// channel found become their sessions' threads. A test calls it by itself to look at the rows before any other
        /// step has touched them.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <exception cref="std::bad_alloc">If a row cannot be made.</exception>
        static void AdoptStep(TeamsService& s)
        {
            s._adoptStep();
        }

        /// <summary>Sets who this install is in the channel (a service built for a test has the PC's own name and the test's profile path).</summary>
        /// <param name="s">The service.</param>
        /// <param name="install">The identity.</param>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        static void SetInstall(TeamsService& s, const InstallIdentity& install)
        {
            std::lock_guard lk{ s._mtx };
            s._install = install;
        }

        /// <summary>Who this install is in the channel.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The identity.</returns>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        static InstallIdentity InstallOf(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._install;
        }

        /// <summary>The transcript's step for one thread, as the threads' step runs it for each session.</summary>
        /// <param name="s">The service.</param>
        /// <param name="session">The session.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        /// <returns>True when the mirror is at rest for the thread.</returns>
        /// <exception cref="std::bad_alloc">If a post cannot be built.</exception>
        static bool MirrorStep(TeamsService& s, const SessionInfo& session, int64_t nowMs)
        {
            return s._mirrorStep(session, nowMs);
        }

        /// <summary>
        /// Gives a never-started service the question registry and makes it the registry's acceptor, as a start does
        /// (TEAMS_CHANNEL.md §15.12): from now on a question of an open Claude session is taken at the registry's door while
        /// the service works in its channel (Arm leaves it working).
        /// </summary>
        /// <param name="s">The service (owned by a shared_ptr: the acceptor holds a weak reference to it).</param>
        /// <param name="registry">The registry (the test plays the ask worker on it: Open, TakeReply, NoteWritten).</param>
        /// <exception cref="std::bad_alloc">If the acceptor cannot be stored.</exception>
        static void ArmQuestions(TeamsService& s, std::shared_ptr<AskRegistry> registry)
        {
            s.SetAskRegistry(std::move(registry));
            s._questionsStart();
        }

        /// <summary>One pass of the tick's questions step (§15.12).</summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        /// <param name="works">The install works in its channel (false = it lets go of every question it holds).</param>
        static void QuestionsStep(TeamsService& s, int64_t nowMs, bool works = true)
        {
            s._questionsStep(nowMs, works);
        }

        /// <summary>The stop's half for the questions: no question is taken any more, and every held request is let go of.</summary>
        /// <param name="s">The service.</param>
        static void QuestionsStop(TeamsService& s)
        {
            s._questionsStop();
        }

        /// <summary>How many question dialogs the service shows that have not ended (open, or its decision on its way).</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t DialogsShown(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            size_t shown = 0;
            for (const TeamsService::QuestionDialog& d : s._dialogs)
            {
                shown += d.phase != TeamsService::QuestionDialog::Phase::Ended ? 1 : 0;
            }
            return shown;
        }

        /// <summary>The approval notice's first half for one session, as the threads' step runs it (§15.12).</summary>
        /// <param name="s">The service.</param>
        /// <param name="session">The session as the registry has it now.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the plan cannot be stored.</exception>
        static void ApprovalStep(TeamsService& s, const SessionInfo& session, int64_t nowMs)
        {
            s._approvalStep(session, nowMs);
        }

        /// <summary>The approval notice's second half: the planned notices that are due are posted (§15.12).</summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If a post cannot be built.</exception>
        static void ApprovalAlertsStep(TeamsService& s, int64_t nowMs)
        {
            s._approvalAlertsStep(nowMs);
        }

        /// <summary>How many approval notices wait for the screen's picture.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t ApprovalsPlanned(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._approvalAlerts.size();
        }

        /// <summary>
        /// Puts a picture into a session's planned approval notice, as the worker that drew the window's screen does
        /// (TeamsService::_onApprovalScreen's last step; the harness has no window and draws nothing).
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session.</param>
        /// <param name="png">The picture's bytes ("" = no picture came).</param>
        /// <returns>True when a notice was planned for the session.</returns>
        /// <exception cref="std::bad_alloc">If the bytes cannot be stored.</exception>
        static bool GiveApprovalScreen(TeamsService& s, const std::wstring& sessionId, std::string png)
        {
            std::lock_guard lk{ s._mtx };
            const auto it = s._approvalAlerts.find(sessionId);
            if (it == s._approvalAlerts.end())
            {
                return false;
            }
            it->second.png = std::move(png);
            it->second.ready = true;
            return true;
        }

        /// <summary>The card's ↩️ for one session: the raw Enter key (§15.9), as the emoji on the card runs it.</summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        static void EnterKey(TeamsService& s, const std::wstring& sessionId)
        {
            s._enterKeyTeams(sessionId);
        }

        /// <summary>Runs one poll, as the poll thread does: the channel's delta, and every changed root handled.</summary>
        /// <param name="s">The service.</param>
        /// <returns>True when the channel was read (changed or not); false when it could not be.</returns>
        /// <exception cref="std::bad_alloc">If a page cannot be read into memory.</exception>
        static bool Poll(TeamsService& s)
        {
            int retryAfterSec = 0;
            const TeamsService::PollOutcome outcome = s._pollOnce(retryAfterSec);
            return outcome == TeamsService::PollOutcome::Changed || outcome == TeamsService::PollOutcome::Unchanged;
        }

        /// <summary>Reads one session thread's replies, as a poll does for a thread the delta listed.</summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session (its thread must exist).</param>
        /// <exception cref="std::bad_alloc">If the replies cannot be read into memory.</exception>
        static void ReadThread(TeamsService& s, const std::wstring& sessionId)
        {
            std::wstring rootId;
            {
                std::lock_guard lk{ s._mtx };
                const auto it = s._state.threads.find(sessionId);
                if (it == s._state.threads.end())
                {
                    return;
                }
                rootId = it->second.rootId;
            }
            s._readThreadReplies(sessionId, rootId);
        }

        /// <summary>
        /// Sends every queued write, as the send thread does: the write the send loop would take next (the lowest priority
        /// value, then the oldest; a lane's posts in their order), one after the other, each with its answer's callback —
        /// without the gap between two writes and without a back-off's wait. Writes that the answers queue are sent too.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="most">The most writes sent (a write that keeps failing is put back, and must not loop for ever).</param>
        /// <returns>How many calls were made.</returns>
        static size_t Drain(TeamsService& s, size_t most = 1000)
        {
            size_t sent = 0;
            while (sent < most)
            {
                OutboxItem item;
                {
                    std::lock_guard lk{ s._mtx };
                    int64_t nextDue = 0;
                    const auto best = s._pickNextWrite(INT64_MAX, nextDue); // every write is due: a back-off is not waited for
                    if (best == s._outbox.end())
                    {
                        break;
                    }
                    item = std::move(*best);
                    s._outbox.erase(best);
                }
                s._sendOne(std::move(item));
                ++sent;
            }
            return sent;
        }

        /// <summary>How many writes wait in the outbox.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t Queued(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._outbox.size();
        }

        /// <summary>Queues a reply in a session's thread, as the live mirror and the answers do.</summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session (its thread must exist).</param>
        /// <param name="html">The reply's Teams HTML.</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        static void PostReply(TeamsService& s, const std::wstring& sessionId, const std::wstring& html)
        {
            s._postReply(sessionId, html, AlertKind::None, OutboxPriority::Mirror, 0);
        }

        /// <summary>Graph's time as the service counts it (the PC's clock corrected by the last answer's Date).</summary>
        /// <param name="s">The service.</param>
        /// <returns>Unix ms.</returns>
        static int64_t GraphNow(TeamsService& s)
        {
            return s._graphNowMs();
        }

        // ----- M11: the poll's pace, its budget of reads, a thread's second read (TEAMS_CHANNEL.md §15.7, §15.8) -----

        /// <summary>Queues a reply that ALERTS the owner in a session's thread, as a turn's final reply does.</summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session (its thread must exist).</param>
        /// <param name="html">The reply's Teams HTML.</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        static void PostAlert(TeamsService& s, const std::wstring& sessionId, const std::wstring& html)
        {
            s._postReply(sessionId, html, AlertKind::TurnEnd, OutboxPriority::Alert, 0);
        }

        /// <summary>When Agentmaster last queued an alert in this run (a trigger of the poll's pace).</summary>
        /// <param name="s">The service.</param>
        /// <returns>Unix ms; 0 = none.</returns>
        static int64_t LastAlertMs(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._lastAlertMs;
        }

        /// <summary>When the owner last acted in Teams in this run (the pace's other trigger).</summary>
        /// <param name="s">The service.</param>
        /// <returns>Unix ms; 0 = not in this run.</returns>
        static int64_t LastOwnerActionMs(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._lastOwnerActionMs;
        }

        /// <summary>How many reads wait for their turn in a poll (the ones that did not fit, the second reads, the retries).</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t WaitingReads(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._pendingReads.size();
        }

        /// <summary>How many of the waiting reads are a thread's SECOND read (its first one showed nothing new).</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t WaitingSecondReads(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return static_cast<size_t>(std::count_if(s._pendingReads.begin(), s._pendingReads.end(), [](const TeamsService::PendingRead& r) { return r.secondRead; }));
        }

        /// <summary>Makes every waiting read due now, as when a second read's kThreadSecondReadMs have passed.</summary>
        /// <param name="s">The service.</param>
        static void MakeReadsDue(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            for (TeamsService::PendingRead& r : s._pendingReads)
            {
                r.notBeforeMs = 0;
            }
        }

        /// <summary>
        /// Makes every write of Agentmaster's own into a thread look this much OLDER: a write that ended before the poll
        /// before explains nothing about a thread's listing now (§15.8). A test's steps run inside one millisecond, so
        /// the clock alone cannot put a write before a poll.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="byMs">How much older (ms).</param>
        static void AgeThreadWrites(TeamsService& s, int64_t byMs)
        {
            std::lock_guard lk{ s._mtx };
            for (auto& entry : s._threadWriteEndedMs)
            {
                entry.second -= byMs;
            }
        }

        // ----- M11, part 2: the card's rules, the status emoji, the read before a retry (TEAMS_CHANNEL.md §15.10) -----

        /// <summary>
        /// One pass of the threads' step, as the tick runs it for an install that works: every open session's card, mirror
        /// and approval notice, the closed sessions' threads, the prompts' status emoji. It keeps a 2-s gap by `nowMs`.
        /// ⚠ A thread without a transcript path makes the step look for the session's transcript in the machine's Claude
        /// Code folders: a test gives its threads a path (one that does not exist reads as "nothing to mirror").
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If a snapshot or a post cannot be built.</exception>
        static void ThreadsStep(TeamsService& s, int64_t nowMs)
        {
            s._threadsStep(nowMs);
        }

        /// <summary>The card's step for one session, with a record the test made (no registry is read, no color square).</summary>
        /// <param name="s">The service.</param>
        /// <param name="session">The session as the registry would give it (its thread must exist for anything to happen).</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        /// <param name="canEdit">A source can edit.</param>
        /// <returns>True when nothing more is to be done for the card in this pass: it is settled, or what differs is not
        /// worth a call now (CardStepResult::Settled or Left). False while an edit is due or on its way (Pending).</returns>
        /// <exception cref="std::bad_alloc">If the card cannot be built.</exception>
        static bool CardStep(TeamsService& s, const SessionInfo& session, int64_t nowMs, bool canEdit = true)
        {
            return s._cardStep(session, L"", nowMs, canEdit) != TeamsService::CardStepResult::Pending;
        }

        /// <summary>One pass of the prompts' status follows, as the threads' step ends with.</summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms): a prompt's wait is counted to it.</param>
        static void TrackStep(TeamsService& s, int64_t nowMs)
        {
            s._trackStep(nowMs);
        }

        /// <summary>How many prompts from Teams are followed now.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t Follows(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._tracks.size();
        }

        /// <summary>
        /// Says when this run started, as a start that long ago would have: the start-up hold on "closed" and the first
        /// minutes without drawing-only card edits both count from it (§15.10).
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="startedMs">The start (Unix ms, the PC's clock).</param>
        static void SetStartedMs(TeamsService& s, int64_t startedMs)
        {
            std::lock_guard lk{ s._mtx };
            s._startedMs = startedMs;
        }

        /// <summary>Queues a reply of the mirror's whose answer moves the thread's transcript cursor, as a live post does.</summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session (its thread must exist).</param>
        /// <param name="html">The reply's Teams HTML.</param>
        /// <param name="commitTo">Where the cursor moves once the post is answered.</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        static void PostReplyCommitting(TeamsService& s, const std::wstring& sessionId, const std::wstring& html, int64_t commitTo)
        {
            s._postReply(sessionId, html, AlertKind::None, OutboxPriority::Mirror, commitTo);
        }

        // ----- M14: a new session's three steps and their defaults, the Search picks by emoji (TEAMS_CHANNEL.md §15.12) -----

        /// <summary>
        /// Makes the window step ask the windows on the CALLER's thread (TeamsService::_censusOnCaller). In the app the
        /// census blocks until every window answered from its UI thread, so it runs on a worker of its own; a test has no
        /// thread to wait for, and its census hook answers at once.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="onCaller">True = on the caller's thread.</param>
        static void SetCensusOnCaller(TeamsService& s, bool onCaller)
        {
            std::lock_guard lk{ s._mtx };
            s._censusOnCaller = onCaller;
        }

        /// <summary>Sets what an Apply takes from the settings for the model step: the launch models' list and the settings' model.</summary>
        /// <param name="s">The service.</param>
        /// <param name="launchModelsSpec">The `launchModels` setting (handed to the launch menu's source as it is).</param>
        /// <param name="settingsModel">The `model` setting ("" = Claude Code's own default): what the step's first line names.</param>
        /// <exception cref="std::bad_alloc">If the words cannot be stored.</exception>
        static void SetLaunchSettings(TeamsService& s, const std::wstring& launchModelsSpec, const std::wstring& settingsModel)
        {
            std::lock_guard lk{ s._mtx };
            s._launchModelsSpec = launchModelsSpec;
            s._settingsModel = settingsModel;
        }

        /// <summary>The tick's step for the windows' answers to the launches asked from Teams (a new session, a resume from Search).</summary>
        /// <param name="s">The service.</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        static void SettleLaunchAnswers(TeamsService& s, int64_t nowMs)
        {
            s._settleLaunchAnswers(nowMs);
        }

        /// <summary>Hands the service one event of the Search agent, as the agent's sink does (its own thread in the app).</summary>
        /// <param name="s">The service.</param>
        /// <param name="ev">The event (an Answer carries the rows the agent showed).</param>
        static void SearchEvent(TeamsService& s, const Msg::SearchBridgeEvent& ev)
        {
            s._onSearchEvent(ev);
        }

        // ----- M15: a reply that waits in the queue (TEAMS_CHANNEL.md §15.9) -----

        /// <summary>
        /// The check before a send, as the scheduler's worker runs it for a prompt it is about to send
        /// (Scheduler::SetRemotePreSendCheck under "teams:"): one read of the owner's reply.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="sessionId">The session whose queue holds the prompt.</param>
        /// <param name="prompt">The prompt, as the scheduler copied it.</param>
        /// <returns>True = send as planned; false = the queue changed (the plan is decided again).</returns>
        static bool PreSendCheck(TeamsService& s, const std::wstring& sessionId, const QueuedPrompt& prompt)
        {
            return s._preSendCheck(sessionId, prompt);
        }

        /// <summary>How many rows of the last search answer the service knows (a pick reads them).</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t SearchRows(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._searchRows.size();
        }

        // ----- M15, part 2: the conversation hold, the automatic restart, /retitle, /note, /btw (TEAMS_CHANNEL.md §15.12) -----

        /// <summary>The side question's seams, by a name a test can write (the service's own type is private).</summary>
        using SideQuestionSeams = TeamsService::SideQuestionSeams;

        /// <summary>
        /// One look at the conversation hold's files, as the tick makes it for an install that works: the notices that are
        /// due are queued, the watches of holds that ended go. It keeps a 2-s gap by `nowMs`.
        /// </summary>
        /// <param name="s">The service (its profile folder is where the HELD files are looked for).</param>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        static void ConvHoldStep(TeamsService& s, int64_t nowMs)
        {
            s._convHoldStep(nowMs);
        }

        /// <summary>How many hold notices this run remembers (queued, posted, or refused and waiting for their retry).</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t HoldNotices(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._holdNoticed.size();
        }

        /// <summary>Makes a refused hold notice due again now, as when its kHoldNoticeRetryMs have passed.</summary>
        /// <param name="s">The service.</param>
        static void MakeHoldRetriesDue(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            for (auto& entry : s._holdNoticed)
            {
                if (entry.second.retryAtMs != 0)
                {
                    entry.second.retryAtMs = 1; // long ago
                }
            }
        }

        /// <summary>One look at the notes, as the tick makes it before the threads' pass (only when a note was written since the last look).</summary>
        /// <param name="s">The service.</param>
        static void NotesStep(TeamsService& s)
        {
            s._notesStep();
        }

        /// <summary>
        /// Replaces `/retitle`'s way to the titler with a test's stand-in (the real one would start a hidden claude). ⚠ Before
        /// any use: the member is read without a lock.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="ask">The stand-in: it says whether the job was taken, and may call the outcome at once or keep it for later.</param>
        static void SetRetitler(TeamsService& s, std::function<AiRetitleStart(const std::wstring&, const std::wstring&, AiRetitleDone)> ask)
        {
            s._retitleAsk = std::move(ask);
        }

        /// <summary>
        /// Replaces `/btw`'s way to the engine's side question with a test's stand-ins, and makes a question run on the
        /// CALLING thread (the app answers it on a worker, where the ask blocks for up to minutes). ⚠ Before any use: the
        /// seams are read without a lock.
        /// </summary>
        /// <param name="s">The service.</param>
        /// <param name="seams">The stand-ins (every member set: a test's thread store must not be the active profile's).</param>
        static void SetSideQuestion(TeamsService& s, SideQuestionSeams seams)
        {
            s._btw = std::move(seams);
            std::lock_guard lk{ s._mtx };
            s._btwOnCaller = true;
        }

        /// <summary>How many side questions wait for their turn or are being answered.</summary>
        /// <param name="s">The service.</param>
        /// <returns>The count.</returns>
        static size_t SideQuestionsOpen(TeamsService& s)
        {
            std::lock_guard lk{ s._mtx };
            return s._btwQueue.size() + s._btwRunning.size();
        }
    };
}
