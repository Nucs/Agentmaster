// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TeamsService: the fleet in ONE Teams channel, posted as the owner through Microsoft Graph, with no bot and no
// administrator (TEAMS_CHANNEL.md). It runs inside the app beside the Telegram bot (MessagingService); each keeps its own state.
//
// What runs (TEAMS_CHANNEL.md §12):
//   * the TICK thread: the two token sources (TeamsAuth.h) and which one makes which call (the router, TeamsModels.h
//     PickTokenFor), the device-code sign-in, the session threads (a root post that is the card, edited as the session
//     changes; the history replay; the live mirror with its alerts; the approval notice), the legend post and its fleet
//     board, the state store (its load at a start, its saves, the rows that leave it);
//   * the SEND thread: the outbox — every Graph write in priority order, one call per 1.2 s for the channel (§6.5), a 429's
//     Retry-After, retries with back-off, a 401 that renews the token once, a 403 that moves the call to the other token, and
//     LANES: one session's posts go out strictly in order;
//   * the POLL thread (§7): the channel's delta at the owner's pace (§15.7: 5 s / 20 s / 60 s after the last trigger), then
//     at most eight changed threads' newest replies, the owner's new replies as prompts and commands (§7.5), the backlog
//     offer (§7.4), a new post's folder step and its pick (§9.1);
//   * a window's thread, briefly: a new session's launch answer is only queued under a leaf lock (_launchMtx) for the tick,
//     which binds the post to the session (§9.1).
// Milestones M2–M6 (§13) are this file's scope (M5: the emoji on a card, a confirm, a backlog offer, a queued prompt; M6 so
// far: the screen's picture, the status report, a new session from a new post). A thread's transcript cursor is COMMITTED only when the posts that cover it
// are answered (and never past a text still held), so a restart reads again what was not posted: at least once, never lost.
// Both Agentmaster and the owner write AS THE OWNER. Since M9 (TEAMS_CHANNEL.md §15.2) every post of Agentmaster's starts
// with a SIGN (TeamsModels.h SignedPostHtml), and a message that starts with a sign is never read as the owner's
// (ClassifyInbound): that needs no memory, so a lost answer, a sleep or a restart cannot turn Claude's reply into a prompt.
// Two belts stay under it: the ids of Agentmaster's own posts — each thread's in that thread's row (Thread::ownPosts, since
// M12; every other place's in a list of this run, _runOwnPosts) — and the 10-minute fingerprint of a queued post. The emoji
// actions (M5) and new sessions (M6) are built on it.
//
// Also since M9: a time Graph wrote is judged by GRAPH's clock (_graphNowMs: the PC's clock corrected by the Date header
// of Graph's answers, §15.5), never by the PC's alone; a session thread is read by PAGES against the thread's memory of
// seen replies (_readThreadReplies, §15.8); and what an old message or an emoji does is decided by its age and by the
// legend (§15.9), not by "written before this run".
//
// The STATE (M12, TEAMS_CHANNEL.md §15.11) is a row store, <profile>\messaging\teams\state-<8 hex>.db: the Telegram bot's
// Msg::StateDb, one row per thread and one head row for the rest, so a save writes the rows that changed and nothing
// else. A store that cannot be used is never written over and never worked around: a damaged one is set aside with its
// bytes (Rule #16) and made again; one that is only unavailable, read-only, of a newer format or another channel's keeps
// the connector from working until it opens (a connector that cannot remember what it posted would post it twice). A
// store that was lost costs no second thread: every card names its install and its session on its last line, and a run
// with no thread row takes its own cards back (_noteCard, _adoptStep).
//
// QUESTIONS (M13, TEAMS_CHANNEL.md §15.12): a question dialog of Claude Code reaches the connector through the engine's
// ask registry (SetAskRegistry), in which it takes part under its own name beside the Telegram bot. Each question is a
// reply in the session's thread, answered by number emoji or by words; the first decision wins, at the PC or in either
// connector, and the mirror's answer line says where it was given. Also since M13: the card's ↩️ is the RAW Enter key
// (§15.9), and the approval notice carries the screen as a picture when the hosting window gives it in time.
//
// M15 (TEAMS_CHANNEL.md §15.9, §15.12): a reply that WAITS in the queue follows its owner — an edit, a delete, ⚡, ⏫ —
// and the scheduler asks this connector about its own prompts right before a send. The tick posts ONE notice per
// conversation hold (a tab that waits while another claude runs its conversation; ▶️ on the notice starts it anyway,
// through the gate's own files), the card shows the automatic restart its window plans (🔁 runs it now, ✋ stops it) and
// the session's note under its title, and three more commands call the engine's own entry points: /retitle (the AI
// titler), /note (the session store's note) and /btw (a side question, answered on a worker thread while the session
// works). The titler and the side question are reached through seams, so the harness never starts a claude.
//
// M16 (TEAMS_CHANNEL.md §15.3, §15.4, §15.10): three calls for the cog and the app layer. ListChannels reads the owner's
// teams and their channels with each channel's kind (it BLOCKS: a worker thread's call), so the two ids need no typing;
// TakeOverOffered says when the cog's Take over has something to take; SetPcNotifier takes the app layer's way to show a
// notification on this PC, which the tick uses once per loss of the sign-in that reads the channel (_pcNoticeStep).
//
// Every entry point is no-throw (a failure is logged and the status line says it); every catch logs (Rule #18). Nothing runs
// on a UI thread: Apply and Stop join the threads, which never wait long (an HTTP call in flight is aborted, and the Azure
// CLI's run is detached).

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <map>

#include "GraphClient.h"
#include "Messaging.h" // Msg::ServiceHooks: the window-hosted seams, the same ones the Telegram connector uses
#include "MessagingStateDb.h" // Msg::StateDb: the state's row store (TEAMS_CHANNEL.md §15.11; the Telegram bot's store, used as it is)
#include "Persistence.h" // DirColorIndex: the folder colors the cards and the board read
#include "SideQuestion.h" // SideQuestionRequest, SideQuestionAnswer, SideQuestionThread: /btw's seam to the engine's side question (TEAMS_CHANNEL.md §15.12)
#include "StateCompat.h" // StateCompat::ResidueNode: what the stored document holds that this build does not understand (PERSISTENCE.md §17)
#include "TeamsAuth.h"
#include "TeamsModels.h"

namespace Agentmaster
{
    class SessionRegistry;
    class Scheduler;
    class AskRegistry; // §15.12: the open question dialogs whose hook waits for an answer (HooksBridge.h)
    struct AskEntryInfo; // one of them, as AskRegistry::Snapshot shows it (HooksBridge.h)
}

namespace Agentmaster::Teams
{
    /// <summary>The order the outbox sends in (§6.5): a lower value goes first; a tie goes by arrival.</summary>
    enum class OutboxPriority : int
    {
        /// <summary>An answer to an action the owner started (a toast-like reply).</summary>
        Answer = 0,
        /// <summary>A post that alerts the owner (the end of a turn, Claude needs them, an error).</summary>
        Alert = 1,
        /// <summary>The live mirror.</summary>
        Mirror = 2,
        /// <summary>A card: a thread's root, or its edit.</summary>
        Card = 3,
        /// <summary>The history replay of a new thread.</summary>
        History = 4,
        /// <summary>The legend's fleet board.</summary>
        Legend = 5,
        /// <summary>
        /// A card edit that only DRAWS the same facts differently (TEAMS_CHANNEL.md §15.10: a new day's date, a place fact
        /// that came back, the legend line of a parked tab): behind every other write, one at a time (SlowCardEditDue).
        /// </summary>
        Drawing = 6
    };

    /// <summary>One Graph write waiting in the outbox (§6.5). Kept in memory only (§6.5: the durable journal is a later step).</summary>
    struct OutboxItem
    {
        /// <summary>Its arrival number (a tie inside one priority goes to the lower).</summary>
        uint64_t seq{ 0 };
        /// <summary>Its priority.</summary>
        OutboxPriority priority{ OutboxPriority::Mirror };
        /// <summary>The kind of call: what the router routes.</summary>
        GraphOp op{ GraphOp::Post };
        /// <summary>The HTTP method ("POST", "PATCH", "DELETE").</summary>
        std::wstring method;
        /// <summary>The Graph path (GraphClient checks it again).</summary>
        std::wstring path;
        /// <summary>The JSON body (Null = none).</summary>
        json::Value body;
        /// <summary>The call's purpose for the log ("legend post").</summary>
        std::wstring what;
        /// <summary>
        /// The session whose thread the write goes into: the writes of one lane go out strictly in their order (a retry holds
        /// the lane), so a thread's history, prompts and replies never overtake each other whatever their priorities. "" = no
        /// lane (a card edit, the legend: a newer one supersedes an older one anyway).
        /// </summary>
        std::wstring lane;
        /// <summary>
        /// The root of the thread the write goes into: a reply under it, an edit of it, an emoji on one of its messages
        /// ("" = a new root post, whose id only its answer knows). When the write ends, the thread's next listing in the delta
        /// is explained by it (TEAMS_CHANNEL.md §15.8): such a thread is not read a second time for "nothing new".
        /// </summary>
        std::wstring rootId;
        /// <summary>How many attempts failed so far with a retryable answer.</summary>
        int attempts{ 0 };
        /// <summary>
        /// A message POST only: Graph's time when its FIRST try began (Unix ms; 0 = not tried yet). A message written
        /// before it cannot be this post (TEAMS_CHANNEL.md §15.10, FindSentPost).
        /// </summary>
        int64_t sendBeganMs{ 0 };
        /// <summary>
        /// A message POST only: its last try got NO ANSWER that says whether Graph stored it (a timeout, a sleep of the PC,
        /// a 5xx). Before the next try the place it goes to is read, and a post that is there already is not sent a second
        /// time (§15.10, TeamsService::_lookForSentPost). Never set for an edit or an emoji: those may be sent twice.
        /// </summary>
        bool lookBeforeRetry{ false };
        /// <summary>Not before this time (Unix ms): a retry's back-off or a 429's wait.</summary>
        int64_t notBeforeMs{ 0 };
        /// <summary>A 403 already moved it to the other token once.</summary>
        bool triedOtherSource{ false };
        /// <summary>A 401 already renewed its token once.</summary>
        bool renewedToken{ false };
        /// <summary>
        /// It goes out also while this install is silent (TEAMS_CHANNEL.md §15.3): only the write that ends or settles the
        /// hold is one — this install's own lease (a Take over), and the edit that folds a second legend. Every other write
        /// of a silent install is dropped when it is queued.
        /// </summary>
        bool evenSilent{ false };
        /// <summary>
        /// The final answer, on the send thread, with no service lock held (empty = none wanted). Not called for a call the stop
        /// aborted: the service is going away.
        /// </summary>
        std::function<void(const GraphResult&)> done;
    };

    /// <summary>
    /// A launch asked of a window from Teams, from the ask to the window's answer: a NEW SESSION for the owner's new post (§9.1:
    /// what binding the post to the session needs once it is open), one asked IN a session's thread — a FORK (🔀,
    /// /forksession) or a new session in its folder (/newsession) — whose thread hears how it went (§8), or a closed session
    /// RESUMED from a 🔎 Search answer (§9.3). Kept in memory only (the answer comes within the run, or never).
    /// </summary>
    struct LaunchAsk
    {
        /// <summary>Which launch this is (what its answer does).</summary>
        enum class Kind
        {
            /// <summary>A new session for the owner's new post (§9.1): the post becomes its thread.</summary>
            NewPost,
            /// <summary>A fork of askedIn (§8 🔀): askedIn's thread hears how it went.</summary>
            Fork,
            /// <summary>A new session in askedIn's folder (/newsession): askedIn's thread hears how it went.</summary>
            NewInFolder,
            /// <summary>A closed session resumed from a Search answer (§9.3): the Search thread (rootId) hears how it went.</summary>
            SearchPick
        };
        /// <summary>Which launch this is.</summary>
        Kind kind{ Kind::NewPost };
        /// <summary>Fork / NewInFolder: the session whose thread asked (a fork's SOURCE, or /newsession's session).</summary>
        std::wstring askedIn;
        /// <summary>NewPost: the owner's post (the session's thread once it is open). SearchPick: the Search thread's root.</summary>
        std::wstring rootId;
        /// <summary>
        /// The id the new session takes, minted by the service (RemoteLaunchRequest::newSessionId), so the post is known as that
        /// session's thread before its tab exists. "" for a fork (the window mints the fork's id; the answer names it).
        /// </summary>
        std::wstring sessionId;
        /// <summary>The post's words: the session's first prompt.</summary>
        std::wstring prompt;
        /// <summary>The post's deep link (the thread's webUrl).</summary>
        std::wstring webUrl;
        /// <summary>The folder the session opens in (for the log).</summary>
        std::wstring folder;
        /// <summary>
        /// The newest of the owner's replies under the post that the step read (Unix ms, the server's clock): the thread reads only
        /// newer replies as prompts, so the typed folder (and any words written while the step waited) never become one.
        /// </summary>
        int64_t readToMs{ 0 };
        /// <summary>
        /// The run that asked (TeamsService::_startedMs): an answer that reaches a later run (the settings changed meanwhile) binds
        /// nothing, since that run's state may be another channel's.
        /// </summary>
        int64_t runMs{ 0 };
    };

    /// <summary>
    /// The bot-less Teams connector (see the file header). One per process: Engine::teams, made by std::make_shared — a window's
    /// answer to an action (an Esc, an Enter, a park) holds only a weak reference to it.
    /// </summary>
    class TeamsService : public std::enable_shared_from_this<TeamsService>
    {
    public:
        /// <summary>Creates the service stopped. Apply starts it when the settings ask for it.</summary>
        /// <param name="registry">The fleet (the legend's board; the threads' input from M3 on).</param>
        /// <param name="scheduler">The runner (the prompts from Teams, M4).</param>
        /// <param name="profileDir">The active profile: the state lives in &lt;profile&gt;\messaging\teams\, and the app's sign-in in
        /// Credential Manager under the profile's leaf.</param>
        /// <param name="hooks">The window-hosted seams (the same as the Telegram connector's; members may be empty).</param>
        /// <exception cref="std::bad_alloc">If the service cannot be allocated.</exception>
        TeamsService(std::shared_ptr<SessionRegistry> registry, std::shared_ptr<Scheduler> scheduler, std::wstring profileDir, Msg::ServiceHooks hooks);
        /// <summary>Stop(). Never throws.</summary>
        ~TeamsService();
        TeamsService(const TeamsService&) = delete;
        TeamsService& operator=(const TeamsService&) = delete;

        /// <summary>
        /// Applies the settings (§10): teamsEnabled with a team and a channel starts the threads (idempotent); off, or no
        /// channel, stops them; another channel, app, tenant or Azure CLI switch restarts them; verbose and the markers apply
        /// at once. Each Apply also offers a new sign-in code when the app needs one and none waits (so a cog Save is a way to
        /// get a fresh code). Called at engine init and on every Settings save.
        /// </summary>
        /// <param name="settings">The settings.</param>
        /// <remarks>Joins the threads on a stop (quick: calls in flight are aborted). Never throws: a failure is logged and the
        /// status line says it.</remarks>
        void Apply(const AppSettings& settings) noexcept;

        /// <summary>Stops the threads, aborts the calls in flight, saves the state and drops the outbox. Idempotent. Never throws.</summary>
        void Stop() noexcept;

        /// <summary>Do the threads run? Any thread.</summary>
        /// <returns>True while running.</returns>
        bool Running() const noexcept;

        /// <summary>
        /// The cog's status line (TeamsModels.h BuildStatusLine): off, what to set, the sign-in code to enter, or "on" with who
        /// makes which call, and the newest problem. Any thread.
        /// </summary>
        /// <returns>The line.</returns>
        /// <exception cref="std::bad_alloc">If the line cannot be built.</exception>
        std::wstring StatusText() const;

        /// <summary>
        /// The app is closing (its last window closed; TerminateProcess follows, so no Stop runs): the state store gets its
        /// last save now, and its log is folded into the database file. Runs under the engine's window mutex and takes only
        /// the service's short locks and the save's (a save in progress is waited for: milliseconds). Never throws.
        /// </summary>
        void NoteAppClosing() noexcept;

        /// <summary>
        /// Sets the 🔎 Search thread's agent factory (TEAMS_CHANNEL.md §9.3): the app's MakeTeamsSearchBridge, a conversation of
        /// the connector's own. Set once per process by the app layer (TerminalPage.AgentEngine.cpp), before or while the
        /// connector runs; without one (the test harness) no Search thread is posted. Never throws.
        /// </summary>
        /// <param name="factory">The factory (empty = none).</param>
        void SetSearchFactory(Msg::SearchBridgeFactory factory) noexcept;

        /// <summary>
        /// Sets the source of the launch-model menu that a new session's MODEL step lists (TEAMS_CHANNEL.md §15.12): the
        /// right-click menu's own models and presets, read by app-only code (LaunchPresetsOs.h: the presets file,
        /// Credential Manager) — the same seam as the Telegram wizard's (Msg::LaunchMenuSource). Set once per process by the
        /// app layer (TerminalPage.AgentEngine.cpp), before or while the connector runs. Without one (the test harness,
        /// unless a test sets one) the model step offers the settings' model and a typed id only. Never throws.
        /// </summary>
        /// <param name="source">The source (empty = none). Called on the poll thread; it must be thread-safe.</param>
        void SetLaunchMenuSource(Msg::LaunchMenuSource source) noexcept;

        /// <summary>
        /// Sets the question registry (TEAMS_CHANNEL.md §15.12): the engine's AskRegistry, in which this connector takes
        /// part under its own name (kAskConnectorTeams) beside the Telegram bot. A question dialog of Claude Code that the
        /// registry hands over is then shown in the session's thread and answered there by emoji and by words. Set once per
        /// process by the engine, BEFORE the first Apply. Without one (the test harness, unless a test sets one) nothing
        /// is answered from Teams, and the mirror posts each question as before, to be answered at the PC. Never throws.
        /// </summary>
        /// <param name="registry">The registry (null = none).</param>
        void SetAskRegistry(std::shared_ptr<AskRegistry> registry) noexcept;

        /// <summary>The cog's Sign in: a new device code is asked on the tick thread (it replaces one that waits). Never throws.</summary>
        void RequestSignIn() noexcept;

        /// <summary>The cog's Sign out: the app's stored sign-in is deleted (Credential Manager). Never throws.</summary>
        void SignOut() noexcept;

        /// <summary>
        /// The cog's Take over (TEAMS_CHANNEL.md §15.3, D-C13): this install posts a new lease under the legend and works in
        /// the channel from then on; the install that held it reads the newer lease at its next poll and goes silent. Asked
        /// on the tick thread; does nothing while no legend is known (there is no channel to take) and in a channel whose
        /// kind refused the connector; an install that holds the channel already posts its lease once more. Never throws.
        /// </summary>
        /// <remarks>The owner's click, never the connector's own choice: two installs that each took the channel back by
        /// themselves would post leases for ever.</remarks>
        void RequestTakeOver() noexcept;

        /// <summary>
        /// Whether the cog offers Take over now (TEAMS_CHANNEL.md §15.3): the connector runs, and another install's lease
        /// keeps it silent. In every other state the button has nothing to take, so the cog greys it. Never throws.
        /// </summary>
        /// <returns>True while this install is silent because another one holds the channel.</returns>
        /// <remarks>Any thread; the service's short lock only, never a network call.</remarks>
        bool TakeOverOffered() const noexcept;

        /// <summary>
        /// The cog's channel list (TEAMS_CHANNEL.md §15.4): the owner's teams and each team's channels with their kinds,
        /// so the team id and the channel id need no typing. Read with the sources the SAVED settings name (the Azure
        /// CLI's token is the one that was measured to list them), the router's first choice first; a source that is
        /// refused is left out and the next one is asked. Works while the connector does not run (no channel is set yet:
        /// the case the list is for) — it then uses a client of its own for this call. Never throws.
        /// </summary>
        /// <returns>The channels in the list's order, or why there is no list (ChannelListResult::problem).</returns>
        /// <remarks>
        /// ⚠ BLOCKS: one request for the teams and one per team (at most kChannelListMaxTeams), and before them up to
        /// kChannelListCliWaitMs for the Azure CLI's token, whose first read is a background run of `az`. Call it from a
        /// worker thread, never from a UI thread. It reads nothing of the channel's messages and writes nothing anywhere.
        /// </remarks>
        ChannelListResult ListChannels() noexcept;

        /// <summary>
        /// Sets the PC's notifier (TEAMS_CHANNEL.md §15.10): how the connector shows a notification on this PC — a title
        /// and one text — when it lost the sign-in that reads the channel. Set once per process by the app layer (a
        /// Windows notification); without one (the test harness, unless a test sets one) nothing is shown at the PC and
        /// nothing is marked as told. Never throws.
        /// </summary>
        /// <param name="notifier">Shows one notification (title, text). Called on the service's tick thread, outside its
        /// lock; it must not throw (a throw is logged and dropped) and must not call back into the service.</param>
        void SetPcNotifier(std::function<void(const std::wstring&, const std::wstring&)> notifier) noexcept;

    private:
        /// <summary>
        /// The m5 harness's way into the service (tests\teams_test_peer.h, as Messaging.h's MessagingServiceTestPeer): it puts
        /// a stand-in for the channel behind the client, and runs one poll or one send with no thread, no clock to wait for
        /// and no network. Nothing in the app defines it.
        /// </summary>
        friend struct TeamsServiceTestPeer;

        /// <summary>The router's index of the app's token (PickTokenFor's tie goes to the lower index).</summary>
        static constexpr size_t kAppSource = 0;
        /// <summary>The router's index of the Azure CLI's token.</summary>
        static constexpr size_t kCliSource = 1;

        /// <summary>
        /// What the service knows of one thread between passes, in memory only (the persisted half is ChannelState::threads):
        /// the live mirror's carry-over, where the next read starts, and what is in the outbox for it. Cleared at every start,
        /// so nothing a stopped run left in flight blocks the next one.
        /// </summary>
        struct ThreadRuntime
        {
            /// <summary>The live mirror's held text and verbose narrative (§6.1).</summary>
            MirrorState mirror;
            /// <summary>Where the next live read starts (-1 = at the committed cursor, Thread::transcriptOffset).</summary>
            int64_t readOffset{ -1 };
            /// <summary>The root (card) post of a new thread is in the outbox.</summary>
            bool rootPosting{ false };
            /// <summary>A failed root post is tried again after this time (Unix ms).</summary>
            int64_t rootRetryAtMs{ 0 };
            /// <summary>A card edit is in the outbox.</summary>
            bool cardEditQueued{ false };
            /// <summary>A history window's posts are in the outbox: the next window waits for their answers.</summary>
            bool historyInFlight{ false };
            /// <summary>The history's day key (Msg::TgDayKey of the last turn replayed): a day line marks a new day.</summary>
            int64_t historyDayKey{ 0 };
            /// <summary>When the transcript was last looked for (Unix ms): a session without one is looked for every 10 s.</summary>
            int64_t lastResolveMs{ 0 };
            /// <summary>When a "needs you" post (a question, a plan, an approval) was last queued (Unix ms).</summary>
            int64_t lastNeedsYouMs{ 0 };
            /// <summary>
            /// When the APPROVAL notice was last queued (Unix ms; 0 = not in this run). A question dialog that opens within
            /// kNeedsYouQuietMs of it posts its questions without a second alert (§15.12): the notice of that moment was
            /// about this very dialog, and its picture shows it.
            /// </summary>
            int64_t lastApprovalAlertMs{ 0 };
            /// <summary>The state the last pass saw (an approval alerts on ENTERING NeedsApproval).</summary>
            SessionState lastState{ SessionState::Idle };
            /// <summary>`lastState` holds a pass's value.</summary>
            bool stateSeen{ false };
            /// <summary>
            /// The state the last pass saw, for the poll (D-C14: a session's state change makes one poll soon). Apart from
            /// lastState: that one is the approval step's, and is written only for a session whose thread is shown.
            /// </summary>
            SessionState pollState{ SessionState::Idle };
            /// <summary>`pollState` holds a pass's value (a session's first pass is no change).</summary>
            bool pollStateSeen{ false };
            /// <summary>
            /// The session was seen OPEN in this run (TEAMS_CHANNEL.md §15.10): when it then leaves the open set, the owner
            /// closed it. A session that was not seen open yet may only wait for its window to re-home its tab at a start,
            /// and is not taken for closed inside the start-up hold (ThreadSessionIsClosed).
            /// </summary>
            bool seenOpen{ false };
            /// <summary>The context size the last pass saw, in thousands of tokens (0 = none yet).</summary>
            int64_t contextK{ 0 };
            /// <summary>Since when `contextK` has stood still in this run (Unix ms; 0 = not seen yet): a session at rest whose
            /// number stood still for Msg::kCardContextSettleMs gets its card's exact number (§15.10).</summary>
            int64_t contextSinceMs{ 0 };
            /// <summary>
            /// The furthest transcript offset a post of the live mirror asked to commit in this run (0 = none): the mirror
            /// is at REST only once the thread's committed cursor has reached it — every post it queued was answered. A
            /// closed session's thread is finished only then (Thread::closedShownMs), so no post of its last turn can be
            /// lost with the outbox.
            /// </summary>
            int64_t commitWanted{ 0 };
            /// <summary>No source can edit (§4.2): the state line queued as a reply in this run (the row's Thread::stateLine
            /// has it once Graph took the reply).</summary>
            std::wstring lastStateLine;
            /// <summary>
            /// The session's record for which the card was last found SETTLED (TEAMS_CHANNEL.md §15.11): the card in the
            /// channel said exactly what that record says. The registry hands out one shared lean record per session and
            /// makes a new one only after a write (SharedLiveForScan), so the SAME pointer at a later pass means nobody wrote
            /// the session since — and the card is not built again. Null = not settled (the card's step runs). Reset by
            /// every answer of a card edit, so a card is always looked at again after a write to it.
            /// </summary>
            std::shared_ptr<const SessionInfo> cardSettledRecord;
            /// <summary>The tab color the settled card was built with (the color index is read again every 30 s).</summary>
            std::wstring cardSettledColor;
            /// <summary>The local day the settled card was built on (Msg::TgDayKey): at midnight "since 14:09" gains its date.</summary>
            int64_t cardSettledDayKey{ 0 };
            /// <summary>Whether a source could edit when the card settled: an editor that comes or goes changes what the step does.</summary>
            bool cardSettledCanEdit{ false };
            /// <summary>
            /// The shown notes' generation the settled card was built from (TeamsService::_notesGen, §15.12): the session's
            /// note is on its card and is no part of its record, so a note written anywhere makes every card be looked at
            /// once more.
            /// </summary>
            uint64_t cardSettledNotesGen{ 0 };
            /// <summary>
            /// The live mirror's last read reached the transcript's end (§15.11): while the transcript watch says that
            /// nothing was written since (the same epoch and sequence), the pass asks the file system nothing
            /// (MirrorReadCanBeSkipped).
            /// </summary>
            bool followCaughtUp{ false };
            /// <summary>The transcript that read was of (a new path is read at once).</summary>
            std::wstring followPath;
            /// <summary>The watch's index epoch at that read (a new epoch = everything was indexed again: read).</summary>
            uint64_t followSeenEpoch{ 0 };
            /// <summary>The watch's change counter of this session's transcript at that read.</summary>
            uint64_t followSeenTranscriptSeq{ 0 };
            /// <summary>When the transcript was last asked for (Unix ms): at most kMirrorResyncMs go by without a look.</summary>
            int64_t followLastStatMs{ 0 };
        };

        /// <summary>A prompt the owner sent from Teams whose status is shown on their reply (§2: 👀 → 👨‍💻 → 👌).</summary>
        struct PromptTrack
        {
            /// <summary>The session.</summary>
            std::wstring sessionId;
            /// <summary>The thread's root.</summary>
            std::wstring rootId;
            /// <summary>The owner's reply the reactions go on.</summary>
            std::wstring replyId;
            /// <summary>The queued prompt.</summary>
            std::wstring promptId;
            /// <summary>The status emoji shown now ("" = none yet).</summary>
            std::wstring shown;
            /// <summary>When the follow began (Unix ms; it ends after kPromptTrackMaxMs at most).</summary>
            int64_t sinceMs{ 0 };
        };

        /// <summary>
        /// The side question's outside world (TEAMS_CHANNEL.md §15.12, `/btw`): the engine's own entry points by default
        /// (SideQuestion.h — the session's own claude through its link, else a headless fork; the btw thread's file under
        /// the ACTIVE profile), and a harness's stand-ins in a test, which must never start a claude or write a real
        /// profile. Set once (the constructor, or the test peer before any use), read without a lock.
        /// </summary>
        struct SideQuestionSeams
        {
            /// <summary>Asks one side question and WAITS for its answer, minutes at most (AskSideQuestion): called on a worker thread.</summary>
            std::function<SideQuestionAnswer(const SideQuestionRequest&)> ask;
            /// <summary>A session's btw thread (LoadSideQuestionThread; the bool receives false for a file that could not be read).</summary>
            std::function<SideQuestionThread(const std::wstring&, bool&)> loadThread;
            /// <summary>Adds one exchange to a session's btw thread (SaveSideQuestionExchange); true when the file holds it.</summary>
            std::function<bool(const std::wstring&, const SideQuestionExchange&)> saveExchange;
            /// <summary>Starts a session's btw thread over (ClearSideQuestionThread): the exchanges forgotten, or -1.</summary>
            std::function<int(const std::wstring&)> clearThread;
            /// <summary>
            /// The conversation a side question about a session forks: the session's own id when it has a transcript, its
            /// fork parent's when only that one has (a fork with no message of its own yet), "" when there is nothing to
            /// ask about.
            /// </summary>
            std::function<std::wstring(const SessionInfo&)> conversationOf;
        };

        /// <summary>A side question that waits for its turn, or is being answered (§15.12).</summary>
        struct BtwJob
        {
            /// <summary>The session asked about.</summary>
            std::wstring sessionId;
            /// <summary>Its thread's root (the owner's reply is under it).</summary>
            std::wstring rootId;
            /// <summary>The owner's reply that asked ("" = not known): it carries 👀 from the moment the question is taken until its answer is posted.</summary>
            std::wstring replyId;
            /// <summary>The question.</summary>
            std::wstring question;
            /// <summary>When it was taken (Unix ms): the exchange's own time in the btw thread.</summary>
            int64_t askedAtMs{ 0 };
        };

        /// <summary>
        /// A root whose READ waits for its turn in a poll (TEAMS_CHANNEL.md §15.7): a session's thread, a post whose new
        /// session is under way or whose offer waits, the Search thread. One poll reads kThreadReadsPerPoll of them, in
        /// OrderThreadReads' order; the rest wait for the next poll. In memory only: a root that waited when the run ended
        /// is listed by the delta again when it changes, and a thread's memory makes its read complete then.
        /// </summary>
        struct PendingRead
        {
            /// <summary>The root as the delta last gave it (its reactions with it).</summary>
            InboundMessage root;
            /// <summary>Its place in the order the changes came (a root that changes again while it waits keeps its number).</summary>
            uint64_t arrival{ 0 };
            /// <summary>How many polls it did not fit into.</summary>
            int waitedPolls{ 0 };
            /// <summary>Not before this time (Unix ms; 0 = at the next poll): a second read waits kThreadSecondReadMs.</summary>
            int64_t notBeforeMs{ 0 };
            /// <summary>It is a thread's SECOND read (§15.8: the first one showed nothing new): it plans no third.</summary>
            bool secondRead{ false };
            /// <summary>
            /// The delta listed it in a read of the WHOLE channel (a first sync, or the one after a lost link): that listing
            /// reports no change, so a read that shows nothing new plans no second read.
            /// </summary>
            bool fullSync{ false };
            /// <summary>How many times its read failed (a page that could not be read): after kThreadReadMaxFailures it is given up.</summary>
            int failedReads{ 0 };
        };

        /// <summary>
        /// One AskUserQuestion dialog of a session that this connector shows in the session's thread (TEAMS_CHANNEL.md
        /// §15.12): a reply per question, each watched for the owner's number emoji, and — for several questions or a
        /// question of several picks — the answers step. In memory only: its request lives in this process's ask registry,
        /// and the question hook's pipe ends with the process; a restart leaves the dialog to the PC. Under `_mtx`.
        /// </summary>
        struct QuestionDialog
        {
            /// <summary>Where the dialog is in its life.</summary>
            enum class Phase
            {
                /// <summary>The dialog waits for the owner: picks and words are taken.</summary>
                Open,
                /// <summary>This connector's decision was handed to the registry: nothing more is taken.</summary>
                Sent,
                /// <summary>It ended (answered here or elsewhere, dismissed, its session or its thread gone): kept
                /// kQuestionKeepMs for the answer line's "where" and for a late emoji's answer.</summary>
                Ended
            };
            /// <summary>The request's id in the ask registry.</summary>
            uint64_t askId{ 0 };
            /// <summary>The dialog's key in its replies' watches (MakeQuestionKey: this run and the request).</summary>
            std::wstring key;
            /// <summary>The session that asks.</summary>
            std::wstring sessionId;
            /// <summary>The root of the thread its replies went into.</summary>
            std::wstring rootId;
            /// <summary>The call's input as the request carried it: the decision is this plus the answers.</summary>
            json::Value toolInput;
            /// <summary>The questions and what the owner chose so far.</summary>
            QuestionAnswers answers;
            /// <summary>The questions' content key (Msg::AskQuestionsSignature): the transcript's question item has the same text.</summary>
            std::wstring signature;
            /// <summary>The transcript's tool_use id of the dialog, once the mirror met its question ("" = not yet): its result names it.</summary>
            std::wstring toolUseId;
            /// <summary>When the request arrived (the registry's time, Unix ms).</summary>
            int64_t openedMs{ 0 };
            /// <summary>Where it is in its life.</summary>
            Phase phase{ Phase::Open };
            /// <summary>The answers step's reply ("" = not posted yet, or the dialog has no step).</summary>
            std::wstring stepId;
            /// <summary>What the step shows, or will show once its queued post or edit is answered ("" = no step was built).</summary>
            std::wstring stepHtml;
            /// <summary>The step's first post is in the outbox: a change meanwhile is shown by an edit, or a new post, once its id is known.</summary>
            bool stepPosting{ false };
            /// <summary>The answers changed while the step's post was in the outbox: the step is shown anew when that post is answered.</summary>
            bool stepStale{ false };
            /// <summary>When this connector's decision was handed to the hook (the PC's clock, Unix ms; 0 = it gave none).</summary>
            int64_t sentMs{ 0 };
            /// <summary>This connector's decision was the cancel (the PC's Esc), not an answer.</summary>
            bool cancelled{ false };
            /// <summary>This connector's decision won the request (AskEntryInfo::answeredBy names it).</summary>
            bool byTeams{ false };
            /// <summary>Another connector's decision won it, in words ("in Telegram"; "" = none did).</summary>
            std::wstring elsewhere;
            /// <summary>When the winning decision was handed to the hook (0 = no connector decided: the PC did, or nobody).</summary>
            int64_t decisionMs{ 0 };
            /// <summary>When the dialog ended (Unix ms; 0 = it has not): it is forgotten kQuestionKeepMs later.</summary>
            int64_t endedMs{ 0 };
            /// <summary>The request was let go of, released or forgotten in the registry (done once).</summary>
            bool registryDone{ false };
        };

        /// <summary>
        /// An approval notice that waits for the picture of the screen (TEAMS_CHANNEL.md §15.12): the session started to
        /// wait for an approval, the hosting window was asked for its screen, and the notice is posted with the picture
        /// when it is drawn — or without it after kApprovalScreenWaitMs. In memory only. Under `_mtx`.
        /// </summary>
        struct ApprovalAlert
        {
            /// <summary>When the tick saw the session enter Needs approval (Unix ms).</summary>
            int64_t sinceMs{ 0 };
            /// <summary>The picture's answer is in: `png` holds it, or it is empty (no window, a screen that cannot be drawn).</summary>
            bool ready{ false };
            /// <summary>The screen as a PNG ("" = none).</summary>
            std::string png;
        };

        /// <summary>How a session's card stands after its step (_cardStep).</summary>
        enum class CardStepResult
        {
            /// <summary>
            /// The card in the channel says exactly what the session says (or there is no thread; or no source can edit and
            /// the state line is told). Nothing changes until one of the card's inputs does — the session's record, its
            /// color, the day, whether a source can edit —, so the threads' step does not build the card again until then
            /// (§15.11).
            /// </summary>
            Settled,
            /// <summary>
            /// A difference stays that is not worth a call NOW: a context size that ticks or has not stood still yet, the
            /// same facts drawn differently whose turn in the slow lane has not come, an edit the send thread holds for a
            /// card that is no longer wanted. Nothing to do in this pass; a later pass looks again.
            /// </summary>
            Left,
            /// <summary>An edit is due (the card's gap) or on its way.</summary>
            Pending
        };

        /// <summary>What one read of a session's thread found (§15.8), between its pages and the handling of the owner's replies.</summary>
        struct ThreadRead
        {
            /// <summary>The pages were read (false: no reader, a page failed, the thread is gone: nothing was taken).</summary>
            bool ok{ false };
            /// <summary>A page could not be READ (no reader now, or a call that failed): the poll tries the thread again, a few
            /// times (kThreadReadMaxFailures). False for a thread that is gone: there is nothing to read again.</summary>
            bool failed{ false };
            /// <summary>How many replies were new to the thread (the owner's, Agentmaster's own, a tool's).</summary>
            size_t unseen{ 0 };
            /// <summary>Every message of the first page (the thread's newest 50), for the watched replies' emoji.</summary>
            std::vector<InboundMessage> firstPage;
            /// <summary>The owner's new replies, oldest first: remembered and saved already, still to be handled.</summary>
            std::vector<InboundMessage> owners;
        };

        /// <summary>How one poll went.</summary>
        enum class PollOutcome
        {
            /// <summary>
            /// Nothing here reads the channel: no source can, the install is silent (§15.3) or was refused by the channel's
            /// kind (§15.4), `teamsInbound` is "none" (§15.6), or the service stops. The next poll looks again in 30 s.
            /// </summary>
            NoReader,
            /// <summary>
            /// The start's checks have not said yet whether this install may read (the channel's kind is not decided,
            /// §15.4): the next poll looks again in 2 s. Nothing was read.
            /// </summary>
            NotReady,
            /// <summary>The channel was read; nothing changed.</summary>
            Unchanged,
            /// <summary>The channel was read; something changed.</summary>
            Changed,
            /// <summary>The read failed (logged; a 429's wait is in retryAfterSec).</summary>
            Failed
        };

        /// <summary>Both sources' tokens at one moment, and the router's view of them.</summary>
        struct SourceTokens
        {
            /// <summary>The app's token (none: no app, not signed in, or refused).</summary>
            std::optional<AccessToken> app;
            /// <summary>The Azure CLI's token (none: off, not ready, or another account).</summary>
            std::optional<AccessToken> cli;
            /// <summary>The router's view: [kAppSource] the app, [kCliSource] the Azure CLI.</summary>
            std::vector<TokenSourceView> views;
            /// <summary>Why the Azure CLI's token was left out although it had one ("" = it was not).</summary>
            std::wstring cliProblem;
        };

        /// <summary>Starts the threads for the current config (`_applyMtx` held, `_mtx` not). Never throws.</summary>
        void _start() noexcept;
        /// <summary>Stops the threads (`_applyMtx` held, `_mtx` not): aborts, joins, saves, drops the outbox. Never throws.</summary>
        void _stop() noexcept;
        /// <summary>The tick thread's body. Never throws.</summary>
        void _tickLoop() noexcept;
        /// <summary>The send thread's body. Never throws.</summary>
        void _sendLoop() noexcept;
        /// <summary>
        /// One tick: the new sessions' launch answers (first: never throwing, it clears the flag that ends the tick's wait; and
        /// before the threads, so a post bound to its session is that session's thread in the same pass), the router, the
        /// sign-in, the threads, the legend, the housekeeping.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::exception">Anything a step throws; the loop logs it and goes on.</exception>
        void _tickOnce(int64_t nowMs);
        /// <summary>Both sources' tokens (a refresh of the app's when due; the CLI's never blocks), the same-account check.</summary>
        /// <param name="http">The client for the app's refresh.</param>
        /// <param name="useCli">teamsUseAzureCli.</param>
        /// <returns>The tokens and the router's view.</returns>
        /// <exception cref="std::bad_alloc">If the tokens cannot be copied.</exception>
        SourceTokens _sourceTokens(GraphClient& http, bool useCli);
        /// <summary>The router's step: the owner, and which source makes each kind of call, for the status line.</summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
        void _routeStep(int64_t nowMs);
        /// <summary>The device-code sign-in's step: asks the token endpoint when due; starts a sign-in when asked, or once per
        /// Apply when the app needs one.</summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        void _signInStep(int64_t nowMs);
        /// <summary>The legend's step (§5): posts it when it is missing; edits its fleet board at most once a minute when it changed.</summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <param name="onlyPost">Only post a missing legend, never edit one: while the start's checks run, the legend that is
        /// there may be another install's (§15.3), and a channel with no legend needs one for the lease to hang under.</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _legendStep(int64_t nowMs, bool onlyPost = false);
        /// <summary>
        /// The tick's part of the start's checks (§15.4, §15.3), and their verdict: the channel's kind (_kindStep), the hold
        /// (_holdStep), and — while the checks run in a channel that was read whole and holds no legend — the legend the
        /// lease hangs under (_legendStep, post only).
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <returns>True when this install WORKS in the channel: only then does the tick do the channel's work (the threads,
        /// the legend's board, the Search root, the notices). False while the checks run, for a silent install and for one
        /// the channel's kind refused.</returns>
        /// <exception cref="std::bad_alloc">If a request or a post cannot be built.</exception>
        bool _startChecksStep(int64_t nowMs);
        /// <summary>
        /// The channel's kind (§15.4), on the tick thread: GET the channel's facts with each source that holds a scope for
        /// it (the router's choice first; a refusal moves on to the next). A channel that is not private is refused
        /// (Hold::NotPrivate) unless `teamsAllowSharedChannel`; a kind no source could read is "unknown", and the connector
        /// runs. With no token at all, or no answer, it asks again later.
        /// </summary>
        /// <remarks>
        /// A kind that Graph NAMED stands for the whole run. A kind nobody could read is decided only after a source that
        /// the settings name, and that is not here yet, had kKindWaitForSourceMs to arrive (the Azure CLI's token comes from
        /// a background run: without the wait the first token would decide, and the check would be skipped); and it is
        /// asked again whenever a source comes that was not asked. ⚠ So a run that began with an unknown kind can be stopped
        /// later (Hold::NotPrivate) when a later source reads that the channel is not private: its queue is dropped then.
        /// </remarks>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _kindStep(int64_t nowMs);
        /// <summary>
        /// The tick's part of the start's checks (§15.3): a connector that cannot read (no reading source, or `teamsInbound`
        /// "none") cannot see a lease, so it starts to work as a mirror once the channel's kind allows it; and the owner's
        /// Take over is posted (RequestTakeOver) — not while no legend is known, and not in a channel whose kind refused
        /// the connector.
        /// </summary>
        /// <exception cref="std::bad_alloc">If the lease cannot be built.</exception>
        void _holdStep();
        /// <summary>
        /// Who holds the channel (§15.3), on the poll thread: the legend's replies are read, newest first, until a lease is
        /// found (LeasesInPage). No lease = the channel is free: this install works and posts one. The newest is this
        /// install's = it works (a silent install works again: the lease that silenced it is gone). The newest is another
        /// install's = it goes silent (_goSilent). A legend that is gone (404) leaves the state: this install's own is posted
        /// again by the tick; after the HOLDER's, a silent install makes the start's search again.
        /// </summary>
        /// <param name="firstPage">When not null: receives the legend's NEWEST replies as Graph listed them (the read's first
        /// page; left as it was when that page could not be read). The legend's own commands are read from it (§15.12:
        /// _legendCommands), so they cost no request of their own.</param>
        /// <returns>True when this install may work in the channel; false when it is silent, or when the legend's thread
        /// could not be read (the next poll asks again).</returns>
        /// <exception cref="std::bad_alloc">If the replies cannot be read into memory.</exception>
        bool _leaseStep(json::Value* firstPage = nullptr);
        /// <summary>
        /// Queues this install's lease as a reply under the legend (LeaseHtml). Its answer makes the install the holder —
        /// only when the post it hangs under is still the legend then (a lease under a legend that was folded meanwhile
        /// names nobody).
        /// </summary>
        /// <param name="ownersWord">The owner asked for it (Take over): it goes out also while this install is silent
        /// (OutboxItem::evenSilent) and survives a _goSilent. False = the connector's own lease (a free channel, a legend it
        /// just made): never posted by a silent install, and dropped with the queue when the install goes silent — an
        /// install that READ that another one holds the channel does not take it by itself.</param>
        /// <exception cref="std::bad_alloc">If the lease cannot be built.</exception>
        void _postLease(bool ownersWord = false);
        /// <summary>
        /// Another install holds the channel (§15.3): this one posts nothing and reads nothing from now on, but the newest
        /// lease every kSilentRecheckMs. Every queued write is dropped except the ones that settle the hold
        /// (OutboxItem::evenSilent), and what the run had in flight is forgotten (as a start forgets it), so a later Take
        /// over begins clean. Never throws.
        /// </summary>
        /// <param name="holder">The newest lease: who holds the channel.</param>
        void _goSilent(const LeaseInfo& holder) noexcept;
        /// <summary>
        /// A root the poll read while this install does not work yet (§15.3): at a first start in a channel (no legend in the
        /// state) a legend that is there already is looked for — the OLDEST root that is one is adopted, so no second legend
        /// is posted —, and every other root is kept (_heldRoots) until the lease says whether this install may act on it.
        /// </summary>
        /// <param name="root">The root as the delta gave it.</param>
        /// <exception cref="std::bad_alloc">If the root cannot be kept.</exception>
        void _notWorkingRoot(const InboundMessage& root);
        /// <summary>
        /// A second legend in the channel (§15.3): two installs started in an empty channel at the same moment and each posted
        /// one (or a mirror posted one before it could read). The OLDER post is the legend; two posts of one millisecond are
        /// told apart by their ids. When the other one is older, this install's own legend is edited down to a dot (a board
        /// edit of it that still waits leaves the queue first), the older one is adopted, and its leases decide who works.
        /// An install that works with no legend of its own yet adopts the one it meets.
        /// </summary>
        /// <param name="root">The other legend, as the delta gave it.</param>
        /// <exception cref="std::bad_alloc">If the edit cannot be built.</exception>
        void _legendRival(const InboundMessage& root);
        /// <summary>
        /// Tells the owner, where they are, that the connector lost the ability to read the channel or to edit its posts, and
        /// that it is back (§15.10): one reply under the legend per loss (an @mention for the lost reader), one per end.
        /// Tick thread, while the install works.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If a notice cannot be built.</exception>
        void _capabilityStep(int64_t nowMs);
        /// <summary>
        /// Tells the owner AT THE PC that the connector lost the sign-in that reads the channel (§15.10): one notification
        /// per loss, through the notifier the app layer set (SetPcNotifier). It needs no legend and no token that posts,
        /// so it also tells a loss that the channel's own notice (_capabilityStep) cannot. The loss's end shows nothing —
        /// it is the owner's own act at this PC — and only clears the mark, so the next loss is told again. Nothing is
        /// marked while there is no notifier or the app's notifications are off: the loss is then told when a way comes.
        /// Tick thread, while the install works, AFTER _capabilityStep (which keeps the loss's clock). Never throws.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        void _pcNoticeStep(int64_t nowMs) noexcept;
        /// <summary>The legend post's answer (on the send thread): keeps its id and journals it, or schedules a new try.</summary>
        /// <param name="r">The answer.</param>
        /// <param name="boardHash">The board the post carried.</param>
        void _onLegendPosted(const GraphResult& r, uint64_t boardHash) noexcept;
        /// <summary>The legend edit's answer (on the send thread): a 404 means the owner deleted the post, so a new one is made.</summary>
        /// <param name="r">The answer.</param>
        /// <param name="boardHash">The board the edit carried.</param>
        /// <param name="legendId">The post that was edited.</param>
        void _onLegendEdited(const GraphResult& r, uint64_t boardHash, const std::wstring& legendId) noexcept;
        /// <summary>
        /// The threads' step (§5, §6; at most every 2 s): a thread for each session that qualifies, then for each thread its
        /// card, its approval notice, its history replay or its live mirror; a thread whose session is CLOSED gets its
        /// card brought up to date once and its transcript finished, and is not visited again (§15.10,
        /// Thread::closedShownMs).
        /// </summary>
        /// <remarks>
        /// "Closed" is not "not in the open set": at an app start every session reads not open until its window has
        /// re-homed its tabs, and a session whose tab could not be made is held by its window. ThreadSessionIsClosed
        /// decides (the start-up hold and the window hold, the Telegram bot's two); a thread that is neither open nor
        /// closed is left alone in this pass.
        /// </remarks>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If a snapshot or a post cannot be built.</exception>
        void _threadsStep(int64_t nowMs);
        /// <summary>Queues a new thread's root post (the card) for a session (one at a time; a failure waits a minute).</summary>
        /// <param name="s">The session.</param>
        /// <param name="colorHex">Its tab color.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _postRoot(const SessionInfo& s, const std::wstring& colorHex, int64_t nowMs);
        /// <summary>The root post's answer (on the send thread): the thread's record is made and journaled, or a retry is scheduled.</summary>
        /// <param name="r">The answer.</param>
        /// <param name="sessionId">The session.</param>
        /// <param name="face">The card the root carries (the row records it: Graph took it).</param>
        void _onRootPosted(const GraphResult& r, const std::wstring& sessionId, const CardFace& face) noexcept;
        /// <summary>
        /// The card's step (§5, §15.10): the card as the session wants it now (what a restart lost taken from the card
        /// itself, CardPlaceFactsForThread) against the card Graph last took. Equal texts cost nothing. A difference is
        /// judged by DecideCardStep: a changed FACT is edited (subject and body), at most once per card per 10 s; a context
        /// size that only ticks, or the same facts drawn differently, is left, or goes one card at a time
        /// (OutboxPriority::Drawing). With no source that can edit (§4.2), a state line the thread does not show yet is
        /// posted as a short reply instead.
        /// </summary>
        /// <param name="s">The session (a record whose queue holds its open prompts).</param>
        /// <param name="colorHex">Its tab color.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <param name="canEdit">A source can edit.</param>
        /// <returns>How the card stands (CardStepResult). A closed session's thread is finished on anything but Pending.</returns>
        /// <exception cref="std::bad_alloc">If the card cannot be built.</exception>
        /// <remarks>
        /// A queued edit whose card is no longer wanted — the session went somewhere and came back to what the channel
        /// shows — is taken out of the outbox again: no call (the Telegram bot's rule, MESSAGING.md §21.67). An edit the
        /// send thread took already is waited for.
        /// </remarks>
        CardStepResult _cardStep(const SessionInfo& s, const std::wstring& colorHex, int64_t nowMs, bool canEdit);
        /// <summary>A card edit's answer (on the send thread): on a success the row records what the card shows now; a 404
        /// means the owner deleted the thread, so its record goes and the next pass makes a new one.</summary>
        /// <param name="r">The answer.</param>
        /// <param name="sessionId">The session.</param>
        /// <param name="face">The card the edit carried.</param>
        /// <param name="rootId">The root that was edited.</param>
        void _onCardEdited(const GraphResult& r, const std::wstring& sessionId, const CardFace& face, const std::wstring& rootId) noexcept;
        /// <summary>
        /// The approval notice's first half (§6.4, §15.12): on ENTERING NeedsApproval (a recent change, not a state restored
        /// at a start) — unless a question or a plan alerted moments before, or a question dialog of the session is shown —
        /// the notice is PLANNED (_approvalAlerts) and the hosting window is asked for its screen. _approvalAlertsStep posts
        /// it, with the picture when it came in time.
        /// </summary>
        /// <param name="s">The session.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the plan cannot be stored.</exception>
        void _approvalStep(const SessionInfo& s, int64_t nowMs);
        /// <summary>
        /// The approval notice's second half (§15.12): each planned notice whose picture is in, or whose wait
        /// (kApprovalScreenWaitMs) is over, is posted as ONE NeedsYou alert — a picture post with the notice as its caption,
        /// or the notice alone. Not posted at all when the session no longer waits for an approval (the owner answered at
        /// the PC meanwhile), or when a question or a plan alerted since the plan (one alert per "needs you").
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If a post cannot be built.</exception>
        void _approvalAlertsStep(int64_t nowMs);
        /// <summary>
        /// The hosting window's answer for a planned approval notice (§15.12), on that window's UI thread: the styled screen
        /// snapshot is drawn on a worker (never on the UI thread: tens of milliseconds), the picture is put into the plan,
        /// and the tick is woken to post it. A snapshot that does not parse, or a screen that cannot be drawn, puts an empty
        /// picture there: the notice then goes alone. Never throws.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="sinceMs">The plan the answer is for (ApprovalAlert::sinceMs): an answer for an older plan is dropped.</param>
        /// <param name="snapshot">The window's "screen-snapshot" answer ("" = nothing came).</param>
        void _onApprovalScreen(const std::wstring& sessionId, int64_t sinceMs, std::wstring snapshot) noexcept;
        /// <summary>The transcript's step for one thread: its path looked up when unknown, then the history replay until it is
        /// done, the live mirror after it.</summary>
        /// <param name="s">The session.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <returns>True when the mirror is at REST for this thread: there is no thread or no transcript to mirror, or the
        /// history is replayed, every complete line is read, nothing is held, and every post the mirror queued in this run
        /// was answered (_liveStep). False while anything is still to be read, posted or answered — and for a session
        /// whose transcript was not looked for in this pass (it is looked for every 10 s).</returns>
        /// <exception cref="std::bad_alloc">If the posts cannot be built.</exception>
        bool _mirrorStep(const SessionInfo& s, int64_t nowMs);
        /// <summary>
        /// The history replay's step (§6.3): the next window of the transcript (complete lines only, growing for a giant line),
        /// split by turns, rendered as Telegram's history (non-verbose unless teamsVerbose), packed into posts; the replay's
        /// last window leaves the newest turn to the live mirror. One window in flight per thread.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="path">Its transcript.</param>
        /// <exception cref="std::bad_alloc">If the posts cannot be built.</exception>
        void _historyStep(const std::wstring& sessionId, const std::wstring& path);
        /// <summary>
        /// The live mirror's step (§6.1): the complete lines past the read offset (at most 1 MiB a pass), MirrorLines' decisions,
        /// the posts queued in the thread's lane with their commits.
        /// </summary>
        /// <param name="s">The session (its state says whether a held text is the final reply).</param>
        /// <param name="path">Its transcript.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <returns>True when the mirror is at REST after this pass: the read reached the file's end, this pass queued no
        /// post, no text and no narrative is held, and the thread's committed cursor has reached every commit the mirror
        /// asked for in this run (ThreadRuntime::commitWanted) — so nothing of the transcript waits in the outbox.</returns>
        /// <exception cref="std::bad_alloc">If the posts cannot be built.</exception>
        bool _liveStep(const SessionInfo& s, const std::wstring& path, int64_t nowMs);
        /// <summary>
        /// Queues a reply in a session's thread, in its lane: split under the size limit (the alert and the commit on the last
        /// part); its answer journals the post (§7.2: Agentmaster's own posts are never read as the owner's), moves the thread's
        /// cursor to `commitTo` (unless the stop aborted it, or no token could send it), then calls `onDone`.
        /// </summary>
        /// <param name="sessionId">The session (its thread must exist).</param>
        /// <param name="html">The reply's Teams HTML.</param>
        /// <param name="alert">Whether it alerts the owner.</param>
        /// <param name="priority">Its priority.</param>
        /// <param name="commitTo">The cursor's move once it is answered (0 = none).</param>
        /// <param name="onDone">Called with the last part's answer (may be empty).</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _postReply(const std::wstring& sessionId, const std::wstring& html, AlertKind alert, OutboxPriority priority, int64_t commitTo,
                        std::function<void(const GraphResult&)> onDone = {});
        /// <summary>Moves a thread's committed transcript cursor forward (never back). Never throws.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="commitTo">The new cursor.</param>
        void _commit(const std::wstring& sessionId, int64_t commitTo) noexcept;
        /// <summary>
        /// Journals a post Agentmaster made (§7.2, §15.2's fourth test), from its answer: its id is known as Agentmaster's
        /// own from now on, whatever a read makes of its text. A reply in a SESSION's thread goes into that thread's row
        /// (Thread::ownPosts, §15.11: a read takes it out again once it met the reply); any other post — a root, a reply
        /// under the legend, in the Search thread or under the owner's new post — into this run's list (_runOwnPosts).
        /// Never throws.
        /// </summary>
        /// <param name="r">The answer (a failure journals nothing).</param>
        /// <param name="rootId">The root of the thread the post went into ("" = the post is a root itself).</param>
        void _journalPost(const GraphResult& r, const std::wstring& rootId) noexcept;
        /// <summary>
        /// Notes a message as Agentmaster's own by its id (the two lists of _journalPost). The caller holds `_mtx`.
        /// </summary>
        /// <param name="messageId">The message ("" = nothing is noted).</param>
        /// <param name="rootId">The root of its thread ("" = it is a root).</param>
        /// <param name="writtenMs">When Graph says it was written (Unix ms; 0 = not said).</param>
        /// <exception cref="std::bad_alloc">If a list cannot grow.</exception>
        void _noteOwnPostLocked(const std::wstring& messageId, const std::wstring& rootId, int64_t writtenMs);
        /// <summary>
        /// Remembers a post's fingerprint (PostFingerprint) for its thread, so the poll knows it as Agentmaster's even before the
        /// send's answer journals its id. The fingerprint is made of the body AS IT IS SENT (signed: SignedPostHtml), since that
        /// is what a read gives back. A belt under the sign rule (§15.2), which decides first. Never throws.
        /// </summary>
        /// <param name="rootId">The thread's root ("" = a root post: the channel's own list).</param>
        /// <param name="html">The post's Teams HTML, signed or not.</param>
        /// <param name="sign">The sign the sender gives a body without one (as BuildPostJson's).</param>
        void _rememberOwnPost(const std::wstring& rootId, const std::wstring& html, std::wstring_view sign = kSignAgentmaster) noexcept;
        /// <summary>Is a message read from the channel one of Agentmaster's recent posts (its fingerprint)? Journals it when it is.</summary>
        /// <param name="rootId">The thread's root ("" = a root).</param>
        /// <param name="m">The message read.</param>
        /// <returns>True when it is Agentmaster's own.</returns>
        bool _isRecentOwnPost(const std::wstring& rootId, const InboundMessage& m) noexcept;
        /// <summary>
        /// Takes Graph's clock from an answer (§15.5): the difference between the answer's Date header and the PC's clock is
        /// kept (_graphClockOffsetMs). An answer without a readable Date (no answer at all, a stand-in) changes nothing. Any
        /// thread; never throws.
        /// </summary>
        /// <param name="r">The answer of a Graph call.</param>
        void _noteServerClock(const GraphResult& r) noexcept;
        /// <summary>
        /// Graph's time now (Unix ms): the PC's clock plus the difference the last answer showed (§15.5). Every time Graph
        /// wrote (a message's createdDateTime, a reaction's) is compared with THIS, never with the PC's clock alone, so a PC
        /// clock that is wrong by minutes cannot make an old message act or a new one wait. Before the first answer it is the
        /// PC's clock. Any thread; never throws.
        /// </summary>
        /// <returns>The time.</returns>
        int64_t _graphNowMs() const noexcept;

        /// <summary>
        /// The poll thread's body (§7.1, §15.7): a read of the channel's delta at the owner's pace (NextPollDelayMs: 5 s for 10
        /// minutes after a trigger, 20 s for the next hour, 60 s after), pulled forward by a session's state change and by a
        /// thread's second read that is due (NextPollAtMs). Never throws.
        /// </summary>
        void _pollLoop() noexcept;
        /// <summary>
        /// One poll (§15.7): the start's gate and the lease (§15.3); then the delta link's pages (_readDeltaPages), whose
        /// changed roots are sorted into "now" and "a read that waits" (_noteChangedRoot); then at most kThreadReadsPerPoll
        /// of the waiting reads (_runThreadReads).
        /// </summary>
        /// <param name="retryAfterSec">Receives a 429's wait (0 = none).</param>
        /// <returns>How it went.</returns>
        /// <exception cref="std::bad_alloc">If a page cannot be read into memory.</exception>
        PollOutcome _pollOnce(int& retryAfterSec);
        /// <summary>
        /// The delta's pages of one poll: the first sync from the channel's start, or the link a page left; each page's
        /// roots noted (an install that works) or kept (one whose start checks run), and the link saved after every page —
        /// a long first sync resumes where it stopped.
        /// </summary>
        /// <param name="http">The client.</param>
        /// <param name="link">The link to read from ("" is never passed: the caller gives the delta's own path then).</param>
        /// <param name="changed">Something changed already in this poll (roots kept from the start's checks).</param>
        /// <param name="retryAfterSec">Receives a 429's wait (0 = none).</param>
        /// <returns>How it went.</returns>
        /// <exception cref="std::bad_alloc">If a page cannot be read into memory.</exception>
        PollOutcome _readDeltaPages(GraphClient& http, std::wstring link, bool changed, int& retryAfterSec);
        /// <summary>
        /// A root the delta listed, for an install that works (§15.7): one whose handling needs a READ of a thread — a
        /// session's thread, a post with a step or an offer under it, the Search thread — is put into the waiting reads (one
        /// entry per root: a root that changes again while it waits keeps its place and takes the newer content); every
        /// other one is handled at once (_onChangedRoot: the legend, whose lease decides first; a second legend; a new post).
        /// </summary>
        /// <param name="root">The root as the delta gave it.</param>
        /// <param name="fullSync">The delta listed it in a read of the whole channel (PendingRead::fullSync).</param>
        /// <exception cref="std::bad_alloc">If the root cannot be kept or handled.</exception>
        void _noteChangedRoot(const InboundMessage& root, bool fullSync);
        /// <summary>
        /// The poll's budget of reads (§15.7): of the reads that wait and are due, the first kThreadReadsPerPoll in
        /// OrderThreadReads' order are made (_onChangedRoot); the others wait one more poll. Nothing is read by an install
        /// that does not work: its waiting reads are dropped.
        /// </summary>
        /// <exception cref="std::bad_alloc">If the order cannot be made.</exception>
        void _runThreadReads();
        /// <summary>
        /// The changes of a session's thread (§7.2, §15.8), in the order the owner's acts are taken: the card's emoji (they
        /// came with the delta), the thread's pages (read and remembered), the watched replies' emoji (from the first page
        /// where the reply is on it), then the owner's new replies. A read that showed nothing new, with no write of
        /// Agentmaster's own to explain the change, plans ONE more read kThreadSecondReadMs later (ShouldReadThreadAgain).
        /// A read that FAILED (a page that could not be read) is made again at the next poll, kThreadReadMaxFailures times
        /// in all: the owner's reply in a quiet thread must not wait for that thread's next change.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="root">Its root as the delta gave it.</param>
        /// <param name="read">The waiting read whose turn this is (it says whether this is a second read, a full sync's
        /// listing, and how often the read failed); null for a read made outside the poll's budget.</param>
        /// <exception cref="std::bad_alloc">If the replies cannot be read into memory.</exception>
        void _readSessionThread(const std::wstring& sessionId, const InboundMessage& root, const PendingRead* read);
        /// <summary>
        /// A GET with the token that can read (the router), never sooner than kMinReadGapMs after the last read (Graph allows
        /// one read a second per channel). Any thread: the poll thread reads the channel, and the send thread looks for a
        /// post whose send got no answer (_lookForSentPost); each call takes its own slot under the lock, so two threads
        /// never read inside one gap.
        /// </summary>
        /// <param name="http">The client.</param>
        /// <param name="pathOrUrl">The path or a link Graph handed back.</param>
        /// <param name="what">The read's purpose for the log.</param>
        /// <param name="result">Receives the answer.</param>
        /// <param name="timeoutMs">How long the answer is waited for (30 s by default; the scheduler's check before a send
        /// waits kPreSendCheckTimeoutMs, because the scheduler's one worker serves every session).</param>
        /// <returns>False when no source can read (nothing was sent).</returns>
        /// <exception cref="std::bad_alloc">If the tokens cannot be copied.</exception>
        bool _readGet(GraphClient& http, const std::wstring& pathOrUrl, std::wstring_view what, GraphResult& result, uint32_t timeoutMs = 30000);
        /// <summary>
        /// A root the delta says changed (§7.2): a session's thread reads its new replies; a post whose new session is under way
        /// goes to its step, one whose offer waits to the offer's emoji; another root is classified (ClassifyNewRoot: the sign
        /// rule), and the owner's new post is handled ONCE by its age (§15.9, Graph's clock): younger than 10 minutes, its
        /// folder step starts; up to a day old, a session is offered for it (_offerNewPost); older, it is history.
        /// </summary>
        /// <param name="root">The root as the delta gave it.</param>
        /// <exception cref="std::bad_alloc">If the root cannot be handled.</exception>
        /// <remarks>
        /// The delta returns a post again whenever a reply or a reaction is added to it, and a first sync (or the re-sync after
        /// a lost link) returns them all. So "new" cannot mean "the delta listed it": a post that got its step or its offer is
        /// kept in the state (ChannelState::doneRoots) and never gets a second one, in this run or after a restart; a post
        /// older than a day gets nothing, whatever the state knows.
        /// </remarks>
        /// <param name="read">The waiting read whose turn this is (§15.7: a root that needs a read comes here from
        /// _runThreadReads); null for a root handled at once (_noteChangedRoot).</param>
        void _onChangedRoot(const InboundMessage& root, const PendingRead* read = nullptr);
        /// <summary>
        /// Reads a session thread's replies by pages against the thread's memory (§15.8, ReadThreadPage): `replies?$top=50`,
        /// newest first, each page followed to the next until one holds a reply the thread has seen (or one under its floor),
        /// kMaxReplyPagesPerRead pages at most. Every reply read is classified (ClassifyInbound), ALL of them are remembered
        /// (RememberSeen), and the owner's own ones are handled, oldest first (§7.5).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <exception cref="std::bad_alloc">If the replies cannot be read into memory.</exception>
        /// <remarks>
        /// A read is all or nothing: when a page cannot be read, nothing of the read is remembered or handled, because a
        /// remembered newer page would end the next read before it reaches the older replies that were not read.
        /// The owner's replies are remembered, and the state is SAVED, before the first one is handled: a reply runs at most
        /// once, also when the app ends between the two (it then never runs; the owner sees no status emoji on it).
        /// A read that ends at the page limit moves the thread's floor above what it did not read, and says so in the thread.
        /// </remarks>
        void _readThreadReplies(const std::wstring& sessionId, const std::wstring& rootId);
        /// <summary>
        /// The first half of _readThreadReplies: the pages, the classification, the thread's memory and the save — everything
        /// but the handling of the owner's replies, so a caller can take the watched replies' emoji between the two.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <returns>What the read found (ok = false: nothing was taken).</returns>
        /// <exception cref="std::bad_alloc">If the replies cannot be read into memory.</exception>
        ThreadRead _readThreadPages(const std::wstring& sessionId, const std::wstring& rootId);
        /// <summary>The second half of _readThreadReplies: each of the owner's new replies handled, oldest first (_handleOwnerReply).</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <param name="owners">The owner's replies a read found (remembered and saved already).</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _handleOwnerReplies(const std::wstring& sessionId, const std::wstring& rootId, const std::vector<InboundMessage>& owners);
        /// <summary>
        /// One reply of the owner in a session's thread (§7.5), first by its age when it is read (§15.9, Graph's clock): 10
        /// minutes old or more = offered, never run (§7.4); older than a day = history, nothing is posted. A young one: a plain
        /// text or a Claude Code command = a queued prompt; /steer, /enter, /interrupt, /deactivate = their actions; a refused
        /// command = why not.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <param name="m">The reply.</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _handleOwnerReply(const std::wstring& sessionId, const std::wstring& rootId, const InboundMessage& m);
        /// <summary>
        /// Queues the owner's words as a remote prompt (§7.5; Telegram's own fields): next in line before the runner's planned
        /// prompts, source "teams:&lt;reply id&gt;", the question guard's pass; a dormant tab is started; its status is followed
        /// on the reply (§15.10: 👀 only once it has waited, _trackPrompt). A bare /add-dir is answered with its usage instead
        /// (its path input could not be filled from here).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <param name="replyId">The owner's reply; "" = the words are the root itself (§9.1: a new post that became the card),
        /// which gets no status emoji and no ❌ watch — on the card they would stay for good (§8) — and the source
        /// "teams:&lt;root id&gt;".</param>
        /// <param name="text">The words.</param>
        /// <exception cref="std::bad_alloc">If the prompt cannot be built.</exception>
        void _queueTeamsPrompt(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const std::wstring& text);
        /// <summary>/steer (§7.5, MessagingSteer.h): the words sent NOW when the session can take them, else first in the queue.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <param name="replyId">The owner's reply.</param>
        /// <param name="words">The words after /steer.</param>
        /// <exception cref="std::bad_alloc">If the prompt cannot be built.</exception>
        void _steerTeams(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const std::wstring& words);
        /// <summary>/interrupt (and M5's 🛑): ONE Esc, pressed by the hosting window, which answers what it did.</summary>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _escTeams(const std::wstring& sessionId);
        /// <summary>
        /// The typed /enter: ONE Enter on the prompt waiting in the box, read back by the hosting window — never into a menu,
        /// a dialog or an empty box (Msg::kPressEnterAction). The card's ↩️ is NOT this since M13: it is the raw key
        /// (_enterKeyTeams).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="args">Words after /enter (any = the usage line: an Enter must not go with words that go nowhere).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _enterTeams(const std::wstring& sessionId, const std::wstring& args);
        /// <summary>
        /// The card's ↩️ (§15.9, the Telegram card's ⏎ of MESSAGING.md §21.61): the RAW Enter key — one Enter whatever the
        /// screen shows (Msg::kPressEnterKeyAction). It submits the prompt in the box, or takes the highlighted choice of a
        /// dialog, a permission prompt included; the answer in the thread says what the key met (the window's read right
        /// before it), because the owner cannot see the PC's screen.
        /// </summary>
        /// <remarks>
        /// Refused before anything is written: a closed session; a tab that reads no key (parked, an exited claude, Codex:
        /// Msg::DecideRemoteEnterKey); a tab whose resume waits at the conversation hold's gate (OBSERVER.md §22: an Enter
        /// there means "start a second claude on this conversation anyway", which is never a key's to decide); and a second
        /// Enter within Msg::kRemoteEnterKeyGapMs of the last one (a double press must stay ONE key: the second would go
        /// into whatever the first opened). ⚠ The hosting window judges the press again on its UI thread (a delivery or a
        /// draft swap that owns the box refuses it): never write the key from here.
        /// </remarks>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _enterKeyTeams(const std::wstring& sessionId);
        /// <summary>/deactivate (and M5's 🌙): parks the tab at rest; during a turn it asks first (M5's confirm).</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="cutOffTurn">The owner confirmed: a turn in flight may be cut off.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _parkTeams(const std::wstring& sessionId, bool cutOffTurn);
        /// <summary>
        /// Offers a reply that was old when it was first read (§7.4, §15.9): quoted with its age by Graph's clock, with ✅ / ❌,
        /// and watched (M5 acts on it).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <param name="m">The reply.</param>
        /// <param name="text">Its words.</param>
        /// <exception cref="std::bad_alloc">If the offer cannot be built.</exception>
        void _offerBacklog(const std::wstring& sessionId, const std::wstring& rootId, const InboundMessage& m, const std::wstring& text);
        /// <summary>
        /// Offers a session for a NEW POST of the owner's that was old when it was first read (§15.9: 10 minutes to a day):
        /// NewPostOfferHtml under the post, watched for kBacklogOfferMs (MessageKind::Backlog with no session; the post's words
        /// and link ride the watch as a WizardData, so the ✅ needs no second read of the post). The post is marked handled
        /// first (ChannelState::doneRoots): it is offered once. Poll thread.
        /// </summary>
        /// <param name="root">The owner's post.</param>
        /// <exception cref="std::bad_alloc">If the offer cannot be built.</exception>
        /// <remarks>An offer whose post could not be sent takes the mark back: the post's next change offers again.</remarks>
        void _offerNewPost(const InboundMessage& root);
        /// <summary>A short answer in a session's thread (an Answer post in its lane).</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="html">The answer's Teams HTML.</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _answer(const std::wstring& sessionId, const std::wstring& html);
        /// <summary>
        /// Sets or removes a reaction of Agentmaster's (as the owner) on a message; journaled when it is queued, so the poll never
        /// reads it as the owner's action (§7.2).
        /// </summary>
        /// <param name="rootId">The thread's root.</param>
        /// <param name="replyId">The reply ("" = the root itself).</param>
        /// <param name="emoji">The emoji.</param>
        /// <param name="set">True to set, false to remove.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _react(const std::wstring& rootId, const std::wstring& replyId, std::wstring_view emoji, bool set);
        /// <summary>
        /// Starts a prompt's status follow with NO emoji on the owner's reply yet (§15.10): the follows' step shows 👀 once
        /// the prompt has waited longer than kPromptSeenAfterMs, or 👨‍💻 as soon as its turn runs — so a prompt that goes at
        /// once costs 3 calls, not 5.
        /// </summary>
        /// <param name="track">The prompt (its `shown` stays empty).</param>
        /// <exception cref="std::bad_alloc">If the follow cannot be stored.</exception>
        void _trackPrompt(PromptTrack track);
        /// <summary>
        /// The status follows' step (every threads' step): each prompt's emoji brought up to its queue status
        /// (PromptReactionFor), by PromptStatusToShow's rule for the first one.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        void _trackStep(int64_t nowMs) noexcept;
        /// <summary>
        /// A session card's reactions (§8): compared with the last set read; each emoji the owner ADDED since (not Agentmaster's,
        /// not a status emoji) that the LEGEND gives a meaning on a card (§15.9, ActionForReaction) is consumed and acted on.
        /// Any other emoji of the owner's stays where they put it. A legend emoji that is 10 minutes old or more by Graph's
        /// clock when it is first read (the PC slept, Agentmaster was closed) is removed and not acted on: an action of an old
        /// moment is not run.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="root">Its root as the delta gave it (with its reactions).</param>
        /// <returns>True when the card's emoji differ from the last set read (anyone's emoji, added or removed): the thread's
        /// change is explained by it (§15.8).</returns>
        /// <exception cref="std::bad_alloc">If the reactions cannot be compared.</exception>
        bool _rootReactions(const std::wstring& sessionId, const InboundMessage& root);
        /// <summary>The legend's reactions: kept for the next comparison; ➕ (a new session) comes with M6 and is removed.</summary>
        /// <param name="root">The legend as the delta gave it.</param>
        /// <exception cref="std::bad_alloc">If the reactions cannot be compared.</exception>
        void _legendReactions(const InboundMessage& root);
        /// <summary>
        /// The watched replies under a changed root (§7.2: a confirm, a backlog offer, a queued prompt in a session's thread; the
        /// offer under an old new post, §15.9): each one read, its owner's new emoji acted on by its kind — once: the first
        /// meaningful emoji ends the watch. An emoji the watch's kind gives no meaning stays on the reply.
        /// A QUESTION's reply (§15.12) is the exception to "once": it takes every pick the owner sets (several for a
        /// question of several picks), and its watch stays until its dialog ends (_questionReaction).
        /// </summary>
        /// <param name="rootId">The root the watched replies are under (a watch names its root, so no session is needed).</param>
        /// <param name="page">The thread's newest replies when the caller just read them (§15.8: a reply's emoji come with its
        /// page, so a watched reply that is on it costs no request); null, or a reply that is not on it = that reply is read
        /// by itself.</param>
        /// <returns>True when a watched reply's emoji differ from the last set read.</returns>
        /// <exception cref="std::bad_alloc">If a reply cannot be read into memory.</exception>
        bool _watchedStep(const std::wstring& rootId, const std::vector<InboundMessage>* page = nullptr);
        /// <summary>What a watched reply's emoji does (the watch ends first, the owner's emoji is consumed).</summary>
        /// <param name="w">The watch (one with no session is the offer under an old new post: its ✅ starts the post's folder
        /// step from the words the watch carries, its ❌ leaves the post).</param>
        /// <param name="a">The action its emoji means on its kind (ActionForReaction).</param>
        /// <param name="emoji">The owner's emoji.</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _watchedAction(const Watched& w, Action a, const std::wstring& emoji);

        // ===== Claude's questions, answered from Teams (TEAMS_CHANNEL.md §15.12) ==========================================
        //
        // A question dialog of Claude Code reaches the connector through the ask registry (SetAskRegistry), beside the
        // dialog at the PC. The TICK turns each request this connector took into a DIALOG (_questionsStep): one reply per
        // question in the session's thread, each watched, and the answers step for several questions or several picks.
        // The POLL thread takes the owner's emoji (_questionReaction) and words (_questionText); the answer is composed as
        // the PC composes it and handed to the registry, whose first decision wins. The transcript's question and its
        // result reach the dialogs through the live mirror's two callbacks (_questionForMirror, _questionResultForMirror).
        //
        // ⚠ LOCKS: no registry call is made under `_mtx`. The registry calls every connector's listener after a change
        // (Answer, Release, Withdraw), and this connector's listener takes `_mtx` (_wake): a call under it would deadlock.

        /// <summary>
        /// Becomes the registry's acceptor for this run (called at the start, and by SetAskRegistry while running): from now
        /// on a question that this connector can show is taken at the door (_acceptsAsk). The dialogs of a stopped run are
        /// forgotten here (their requests were let go of at the stop).
        /// </summary>
        /// <exception cref="std::bad_alloc">If the acceptor cannot be stored.</exception>
        void _questionsStart();
        /// <summary>
        /// The stop's half: this connector takes no question at the door any more, and lets go of every request it holds
        /// (AskRegistry::Withdraw: a question the Telegram bot also shows stays open there; one only this connector held
        /// goes back to the PC). Never throws.
        /// </summary>
        void _questionsStop() noexcept;
        /// <summary>
        /// The acceptor (an ask worker thread): can this connector show and answer a question of this session now? It runs
        /// and works in its channel (§15.3), something reads and posts (a mirror takes nothing the owner does: §15.6), and
        /// the session is an open Claude Code session. Never throws: a failure refuses, and the PC answers as before.
        /// </summary>
        /// <param name="sessionId">The hook payload's session id.</param>
        /// <returns>True when the request is taken.</returns>
        bool _acceptsAsk(const std::wstring& sessionId) const noexcept;
        /// <summary>
        /// The tick's questions pass (§15.12): a request this connector took and has not looked at becomes a dialog in its
        /// session's thread (a session without a thread is waited for kQuestionNoThreadMs, then let go of); each dialog
        /// follows its request (answered elsewhere, gone, its session ended, its thread gone); ended dialogs are forgotten
        /// after kQuestionKeepMs, and the registry's finished requests with them. Never throws.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <param name="works">This install works in its channel now (_startChecksStep). False — it went silent, or its
        /// channel's kind refused it — lets go of every request it holds and ends its dialogs: it can show nothing.</param>
        void _questionsStep(int64_t nowMs, bool works) noexcept;
        /// <summary>
        /// Makes a request a dialog and queues its replies (§15.12): the session's transcript is read first (so what stands
        /// before the question in the transcript is in the thread before it, and the mirror's question item finds the dialog
        /// and posts nothing), then one reply per question — the first with the alert, unless the approval notice alerted
        /// moments ago — and the answers step for a dialog that has one. Each reply is watched from its answer on.
        /// </summary>
        /// <param name="entry">The request, as the registry lists it.</param>
        /// <param name="request">The request, parsed (its questions are not empty).</param>
        /// <param name="rootId">The session's thread.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the dialog or a reply cannot be built.</exception>
        void _openQuestionDialog(const AskEntryInfo& entry, Msg::AskRequest request, const std::wstring& rootId, int64_t nowMs);
        /// <summary>
        /// Shows a dialog's answers step as it is now (§15.12): the first time a reply (watched from its answer on); later
        /// an edit of that reply when a source can edit, else a new reply — every step reply of a dialog stays watched, so
        /// a ✅ on an older one sends the answers as they are now. Nothing is sent when the step already shows the answers.
        /// </summary>
        /// <param name="key">The dialog's key.</param>
        /// <exception cref="std::bad_alloc">If the step cannot be built.</exception>
        void _showQuestionStep(const std::wstring& key);
        /// <summary>
        /// One emoji the owner set on a reply of a dialog (§15.12), on the poll thread. The emoji is consumed. A number on a
        /// question picks (or, on a question of several picks, toggles) that option; ✅ sends the answers as they are; ❌
        /// cancels the question (the PC's Esc). An emoji on a reply whose dialog this run does not know, or that ended, is
        /// answered once, and the watch goes.
        /// </summary>
        /// <param name="w">The watch (its payload names the dialog and which of its replies it is).</param>
        /// <param name="ra">What the emoji means on a question (ActionForReaction).</param>
        /// <param name="emoji">The owner's emoji.</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _questionReaction(const Watched& w, const ReactionAction& ra, const std::wstring& emoji);
        /// <summary>
        /// The owner's typed reply while a dialog of the session is open (§15.12), on the poll thread: "2: words" is their
        /// own answer to question 2, words alone answer the first open question, numbers name options
        /// (ParseQuestionReply, ApplyQuestionReply). A command (a text that starts with "/") is never taken.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread.</param>
        /// <param name="m">The owner's reply (a status emoji is put on it when its words were taken).</param>
        /// <param name="text">Its text, trimmed.</param>
        /// <returns>True when the reply was the dialog's (taken, or answered with why not): the caller does nothing more
        /// with it. False when no dialog of the session is open: the reply is a prompt or a command, as always.</returns>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        bool _questionText(const std::wstring& sessionId, const std::wstring& rootId, const InboundMessage& m, const std::wstring& text);
        /// <summary>
        /// What follows a pick or a reply that was applied to a dialog (§15.12): the owner is told what the act says, a
        /// dialog that is complete is sent, and a dialog with a step shows the step anew.
        /// </summary>
        /// <param name="key">The dialog's key.</param>
        /// <param name="sessionId">Its session (the answer goes into its thread).</param>
        /// <param name="act">What the pick or the reply did.</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _afterQuestionAct(const std::wstring& key, const std::wstring& sessionId, const QuestionAct& act);
        /// <summary>
        /// Sends a dialog's answers to Claude Code, or its cancel (§15.12): the decision line is built
        /// (BuildQuestionDecision, or the PC's Esc: Msg::BuildAskDeclineLine) and handed to the registry, whose first
        /// decision wins. Taken: the dialog is sent, its watches go, and the mirror's answer line confirms what Claude got.
        /// Too late (the PC or the other connector was first): the owner is told who was first. Nothing to send (no answer
        /// yet, an answer past Claude Code's bounds): the owner is told why, and the dialog stays open.
        /// </summary>
        /// <param name="key">The dialog's key.</param>
        /// <param name="cancel">Send the cancel instead of the answers.</param>
        /// <exception cref="std::bad_alloc">If the decision or an answer cannot be built.</exception>
        void _sendQuestionAnswers(const std::wstring& key, bool cancel);
        /// <summary>
        /// Takes a dialog out of the owner's hands (`_mtx` held): its replies' watches go — no emoji is read from them any
        /// more — and its phase becomes `to`: Sent (this connector's decision was handed to the registry; the request's
        /// next state says what came of it) or Ended (its end is stamped, and it is forgotten kQuestionKeepMs later). A
        /// dialog that ended already is left as it is.
        /// </summary>
        /// <param name="d">The dialog.</param>
        /// <param name="to">Sent or Ended.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        void _closeQuestionDialogLocked(QuestionDialog& d, QuestionDialog::Phase to, int64_t nowMs);
        /// <summary>A dialog of this run by its key (`_mtx` held).</summary>
        /// <param name="key">The key (MakeQuestionKey).</param>
        /// <returns>The dialog, or null when this run has none with that key (an earlier run's watch, or one forgotten after
        /// its end). The pointer is good only while `_mtx` stays held.</returns>
        QuestionDialog* _findDialogLocked(std::wstring_view key) noexcept;
        /// <summary>
        /// The live mirror's question callback (MirrorLines' `questionShown`, on the tick thread): what this connector does
        /// with a question the mirror met in a session's transcript. A dialog of the session with the question's content
        /// takes it (and learns the transcript's id of its call, by which its result is known later); with no dialog yet,
        /// the mirror waits for the request while this connector can take one, and posts the question itself otherwise.
        /// Never throws: a failure answers Post (the question is shown to be answered at the PC).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="it">The question item (its text is the questions' content key, its id the call's).</param>
        /// <returns>What the mirror does with the question.</returns>
        QuestionShow _questionForMirror(const std::wstring& sessionId, const Msg::TopicItem& it) noexcept;
        /// <summary>
        /// The live mirror's result callback (MirrorLines' `questionResult`, on the tick thread): a tool result that names
        /// its call. When the call is a dialog's, the dialog ends (its hook is released when it still waits: Claude Code does
        /// not end the hook when the PC answers first), and for an ANSWER the words say where it was given
        /// (QuestionAnsweredNote). Never throws.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="it">The result item (an Answer, or a ToolResult that is an error).</param>
        /// <returns>For an answer of a dialog: "answered from Teams" / "answered in Telegram" / "answered at the PC"; ""
        /// otherwise.</returns>
        std::wstring _questionResultForMirror(const std::wstring& sessionId, const Msg::TopicItem& it) noexcept;
        /// <summary>
        /// One emoji the owner put on a session's card (§8): when the legend gives it a meaning on a card, it is consumed and
        /// its action runs (a confirm first where one is due); any other emoji is left where it is (§15.9).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its card (the thread's root).</param>
        /// <param name="emoji">The owner's emoji.</param>
        /// <exception cref="std::bad_alloc">If the action cannot be built.</exception>
        void _cardAction(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& emoji);
        /// <summary>Posts a confirm (ConfirmPostHtml) and watches it for 60 s from its answer (MessageKind::Confirm).</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="a">Action::Restart or Action::Park.</param>
        /// <exception cref="std::bad_alloc">If the confirm cannot be built.</exception>
        void _confirm(const std::wstring& sessionId, Action a);
        /// <summary>A confirmed restart: the existing cross-window seam, the turn kept as it is (KeepInterrupted: no question at the PC).</summary>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _restartTeams(const std::wstring& sessionId);
        /// <summary>☀️: a parked tab is started in place; any other session says what it needs instead.</summary>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _wakeTeams(const std::wstring& sessionId);
        /// <summary>
        /// 🖼️ and /screen: the terminal's styled snapshot from the hosting window, drawn as a PNG on a worker (ScreenImage, as
        /// Telegram's 🖼 Screen Image) and posted inline; a snapshot that cannot be read or drawn falls back to the screen's text.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _screenTeams(const std::wstring& sessionId);
        /// <summary>
        /// 📊 and /status: Claude Code's own /status facts read out of band on a worker (Telegram's report: the heartbeat, the
        /// transcript, the account, the plan usage — ClaudeStatus.h, MessagingStatus.h), posted as one or two replies.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _statusTeams(const std::wstring& sessionId);
        /// <summary>
        /// 📜 and /allscreen (§8; Telegram's §21.39): the WHOLE conversation drawn from the transcript as tall pictures
        /// (RenderConversationImages, on a worker), each part posted inline in the session's thread as soon as it is drawn,
        /// with a caption naming the level, the part and its turns; a conversation too long for the parts is told how much was
        /// left out and what draws more. No window is asked: a parked tab or a closed session draws too.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="args">The words after /allscreen: a level, "diffs", "last" ("" = the default level, the cog's Messaging
        /// tab's — one setting for both connectors).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        /// <remarks>
        /// At most kAllScreenMaxRenders drawings run at once in this connector (a long transcript holds hundreds of MB while it is
        /// read and drawn), and one per session (a second press while its parts are drawn would post the conversation twice):
        /// both are answered in the thread. Parts are cut at kAllScreenPartHeightPx, so each stays a post of its own.
        /// </remarks>
        void _allScreenTeams(const std::wstring& sessionId, const std::wstring& args);
        /// <summary>
        /// Queues a reply that shows a PNG inline (BuildImagePostJson) in the session's lane; a picture past kImagePostMaxBytes is
        /// answered with words instead. Its answer journals the post. Any thread (a worker's).
        /// </summary>
        /// <param name="sessionId">The session (its thread must exist).</param>
        /// <param name="captionHtml">The caption (Teams HTML).</param>
        /// <param name="png">The picture.</param>
        /// <param name="alert">Why the post alerts the owner (None = silent, the default; §15.12: the approval notice with
        /// the screen is a NeedsYou alert). An alert is a trigger of the poll's pace, as for a reply of words (D-C14).</param>
        /// <param name="priority">The post's place in the outbox (an answer by default; an alert's for the approval notice).</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _postImage(const std::wstring& sessionId, const std::wstring& captionHtml, const std::string& png, AlertKind alert = AlertKind::None,
                        OutboxPriority priority = OutboxPriority::Answer);
        /// <summary>
        /// A new post of the owner (§9.1, D-C9; §15.12, D-C16): its THREE steps start — the folder, the model, the window,
        /// each a numbered reply that is watched (MessageKind::Step, the WizardData in its payload, for an hour), and each
        /// skipped while its default runs. Once per post: in this run by _wizardRoots, and across runs by the state's list
        /// of handled posts (ChannelState::doneRoots, §15.9), which a step that could not be posted takes back. A PC that
        /// can start no session now (ServiceHooks::startBlocked: no PowerShell 7) is said under the post, and no step is
        /// asked. Poll thread.
        /// </summary>
        /// <param name="root">The owner's new post (only its id, its text and its link are read: an offer's ✅ passes the
        /// words its watch kept, §15.9).</param>
        /// <exception cref="std::bad_alloc">If the step cannot be built.</exception>
        void _startWizard(const InboundMessage& root);
        /// <summary>
        /// Why NO session can start on the PC now (ServiceHooks::startBlocked: it has no PowerShell 7), as whole sentences;
        /// "" = one can. A hook that throws reads as "one can": the launch itself then says what stopped it.
        /// </summary>
        /// <returns>The reason, or "".</returns>
        std::wstring _startBlockedWhy() noexcept;
        /// <summary>
        /// The launch menu as it is NOW (SetLaunchMenuSource's source, asked with the `launchModels` setting): the model
        /// step's list, the check of a default preset, and the lookup of a preset the owner typed (`/model @name`). The
        /// source is called outside _mtx (it reads the presets file under its own lock).
        /// </summary>
        /// <returns>The menu; empty when no source is set or the source failed (logged, Rule #18): the model step then
        /// offers the settings' model and a typed id only.</returns>
        Msg::LaunchMenuInfo _launchMenu() noexcept;
        /// <summary>
        /// Posts one step of a new session under the owner's post and watches it from its answer on (the watch needs the
        /// reply's id; the step's data rides the watch, so a restart in between still knows it). A step that could not be
        /// posted takes the post's "handled" marks back: the post's next change starts its steps again.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="data">The step's data (its `step` names the step).</param>
        /// <param name="html">The step's text (Teams HTML).</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _postWizardStep(const std::wstring& rootId, const WizardData& data, const std::wstring& html);
        /// <summary>
        /// The FOLDER step (§15.12): while the folder's default runs and its folder is there, the step is skipped; a default
        /// whose folder is gone ENDS (said under the post) and the step is asked; else the folders sessions worked in are
        /// listed (_wizardFolders). Poll thread.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="data">What the post carries so far.</param>
        /// <exception cref="std::bad_alloc">If the step cannot be built.</exception>
        /// <remarks>Blocks for up to kNewThreadPickProbeWaitMs (2 s) on an unreachable default folder, as a pick does.</remarks>
        void _wizardEnterFolder(const std::wstring& rootId, WizardData data);
        /// <summary>
        /// The MODEL step (§15.12): the launch menu is read (the app's source, outside the lock); while the model's default
        /// runs the step is skipped — a default PRESET the menu lost ends, and the step is asked —; else the settings' model
        /// and the menu's models and presets are listed (BuildWizardModelChoices). Poll thread.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="data">What the post carries so far (its folder is taken).</param>
        /// <exception cref="std::bad_alloc">If the step cannot be built.</exception>
        void _wizardEnterModel(const std::wstring& rootId, WizardData data);
        /// <summary>
        /// The WINDOW step (§15.12): every window is asked for its tab strip (ServiceHooks::windowCensus, which BLOCKS up to
        /// Msg::kNewThreadCensusTimeoutMs — so on a worker thread of its own, holding the service weakly), the plan is built
        /// (Msg::BuildNewThreadWindowPlan) and handed to _wizardWindows. A host without the census goes there at once with
        /// no window. Poll thread.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="data">What the post carries so far (its folder and its model are taken).</param>
        /// <exception cref="std::bad_alloc">If the worker's data cannot be allocated.</exception>
        void _wizardEnterWindow(const std::wstring& rootId, WizardData data);
        /// <summary>
        /// The windows answered (the census worker's thread, or the poll thread in a host without a census): while the
        /// window's default runs the step is skipped — a default window that closed ends, and the step is asked —; with no
        /// window or one, nothing is asked (the PC's own choice, or that window); else the windows are listed
        /// (BuildWizardWindowChoices). A run that stopped or changed since the census was asked does nothing.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="data">What the post carries so far.</param>
        /// <param name="plan">The windows' plan (empty = no window answered).</param>
        /// <param name="runMs">The run that asked the census (TeamsService::_startedMs then).</param>
        void _wizardWindows(const std::wstring& rootId, WizardData data, Msg::NewThreadWindowPlan plan, int64_t runMs) noexcept;
        /// <summary>
        /// A step's pick was taken: the step's watch ends (a second pick finds nothing), the owner's replies read so far
        /// are remembered, and — when the owner asked for a period before the pick — the pick becomes that step's default
        /// (ChannelState::newSessionDefaults), noted in `data.used` for the "Opening…" reply.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="stepId">The step's reply (its watch ends here).</param>
        /// <param name="data">The step's data (changed: the period is spent, the read mark moves, a default is noted).</param>
        /// <param name="value">What the step took, as a default keeps it (NewSessionDefault::value).</param>
        /// <param name="label">What the owner reads for it.</param>
        /// <param name="readToMs">The newest reply of the owner's the step read (Graph's clock, Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the default or the note cannot be stored.</exception>
        void _wizardTook(const std::wstring& rootId, const std::wstring& stepId, WizardData& data, const std::wstring& value, const std::wstring& label, int64_t readToMs);
        /// <summary>
        /// A step that goes on waiting keeps its changed data in its watch (a period the owner asked for, the read mark
        /// that moved): the state is saved with it, so a restart reads none of those replies again. A watch that ended
        /// meanwhile is left alone.
        /// </summary>
        /// <param name="stepId">The step's reply.</param>
        /// <param name="data">The step's data as it is now.</param>
        /// <exception cref="std::bad_alloc">If the payload cannot be built.</exception>
        void _keepWizardData(const std::wstring& stepId, const WizardData& data);
        /// <summary>
        /// The model step's pick (a listed model, one typed as `/model &lt;id&gt;`, or a preset of the launch menu typed as
        /// `/model @name`): taken, then the window step. Kept as a default, the settings' model is stored as the rule
        /// (kWizardSettingsModelDefaultLabel), not under the name of the model the settings name today.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="stepId">The model step's reply.</param>
        /// <param name="data">The step's data.</param>
        /// <param name="target">The launch target ("" = the settings' model).</param>
        /// <param name="label">What the owner reads for it in this post's steps and its "Opening…" reply.</param>
        /// <param name="readToMs">The newest reply of the owner's the step read.</param>
        /// <exception cref="std::bad_alloc">If the next step cannot be built.</exception>
        void _pickWizardModel(const std::wstring& rootId, const std::wstring& stepId, WizardData data, const std::wstring& target, const std::wstring& label, int64_t readToMs);
        /// <summary>The window step's pick: taken, then the launch (a default keeps the RULE for the first line, the window itself for any other).</summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="stepId">The window step's reply.</param>
        /// <param name="data">The step's data.</param>
        /// <param name="choice">The picked line of the step.</param>
        /// <param name="readToMs">The newest reply of the owner's the step read.</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _pickWizardWindow(const std::wstring& rootId, const std::wstring& stepId, WizardData data, const WizardWindowChoice& choice, int64_t readToMs);
        /// <summary>
        /// The folders a new session's step offers (§9.1): Telegram's picker list, the recent half
        /// (MessagingService::_buildNewThreadListsNow) — where the registry's sessions worked, the most recent first, the
        /// machine's temp folders left out, a folder gone since not offered. Poll thread.
        /// </summary>
        /// <returns>At most kWizardMaxFolders folders, the most recent first.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        /// <remarks>
        /// Each folder is checked by a BOUNDED probe (FolderProbe.h: 250 ms each, 1.5 s for the whole list, an answer up to a
        /// minute old taken as it is), because a drive mapped to a share or a sleeping disk can hold a check for the network's
        /// timeout; a UNC path is listed unchecked, and a folder that did not answer is listed too. The pick checks the folder
        /// again (_pickWizardFolder).
        /// </remarks>
        std::vector<std::wstring> _wizardFolders();
        /// <summary>
        /// A post whose step waits (§9.1, §15.12): the owner's number emoji on the step picks a listed folder, model or
        /// window (consumed: removed again). The owner's replies under the post are read once each (the step's own read
        /// mark, WizardData::readToMs, which the watch keeps across a restart): a PERIOD word ("7d") makes the pick that
        /// follows the step's default and gets the done emoji; a folder's full path (the folder step), `/model &lt;id&gt;`
        /// or `/model @name` for a preset that the launch menu lists (the model step), or a window's name (the window
        /// step) picks. A deleted post ends its step. Poll thread.
        /// </summary>
        /// <param name="root">The owner's post as the delta gave it.</param>
        /// <exception cref="std::bad_alloc">If the step cannot be read into memory.</exception>
        /// <remarks>
        /// An emoji's pick is FOUND first and APPLIED after the replies were read: a period typed just before the emoji
        /// arrives with the same poll, and the pick must be kept for it. With an emoji's pick, only the replies written up
        /// to the emoji's time are read here — a later one is for the next step (a period there is for the next pick) —
        /// and words among them that are no period are for no step. A replies read that fails does not lose the pick: the
        /// step's reactions were noted as read already, so the pick is applied without them.
        /// </remarks>
        void _wizardStep(const InboundMessage& root);
        /// <summary>
        /// The folder pick's check (§9.1, Telegram's §21.17.4): a FRESH bounded probe of the folder
        /// (kNewThreadPickProbeWaitMs). A folder that is not there, or that did not answer, is said under the post and the
        /// step stays for another pick; an existing folder is taken, and the model step follows.
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="stepId">The folder step.</param>
        /// <param name="data">The step's data.</param>
        /// <param name="folder">The folder picked or typed.</param>
        /// <param name="readToMs">The newest owner reply the step read (Unix ms; LaunchAsk::readToMs).</param>
        /// <exception cref="std::bad_alloc">If an answer or the next step cannot be built.</exception>
        /// <remarks>Blocks the poll thread for up to kNewThreadPickProbeWaitMs (2 s) on an unreachable folder, as Telegram's pick does.</remarks>
        void _pickWizardFolder(const std::wstring& rootId, const std::wstring& stepId, WizardData data, const std::wstring& folder, int64_t readToMs);
        /// <summary>
        /// Asks a window for the new session (ServiceHooks::launchAnswered: NewSession in the taken folder, with the taken
        /// model, in the taken window right after its anchor tab; a session id minted here), with the post's words to come
        /// as its first prompt. The id is recorded as launching (_launching) BEFORE the ask, so the threads' step posts no
        /// root of its own for a session whose tab exists before its answer reaches the tick. "Opening a session in …" is
        /// posted under the post, with each default in use and its end. Any thread (the poll thread, or the census worker).
        /// </summary>
        /// <param name="rootId">The owner's post.</param>
        /// <param name="data">What the steps took (the folder; the model; the defaults in use).</param>
        /// <param name="window">The window taken; null = the PC's own choice (no window answered the census, or the host has none).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        /// <remarks>
        /// The last gates stand here: `teamsInbound` (the first prompt is words written in Teams, §15.6) and the PC's own
        /// refusal to start any session (ServiceHooks::startBlocked), each said under the post. A host without the
        /// answered launch, or one that takes no request (no window, or the picked window closed since), is answered under
        /// the post at once; the post is then done: the owner writes a new one.
        /// </remarks>
        void _launchFromWizard(const std::wstring& rootId, const WizardData& data, const WizardWindowChoice* window);
        /// <summary>
        /// The owner's replies under the LEGEND (§15.12: the place for what belongs to no session), from the page the lease
        /// step read: each is handled once (ChannelState::legendReadToMs), and only while it is fresh by Graph's clock
        /// (§15.9). `/defaults` shows a new session's defaults, `/defaults stop …` ends them, `/status` says what the
        /// connector is doing, `/help` lists these; words that are no command are left alone. With `teamsInbound` other than
        /// "all" a command is answered with one line and does nothing. Poll thread.
        /// </summary>
        /// <param name="legendId">The legend post.</param>
        /// <param name="page">The legend's newest replies, as Graph listed them.</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _legendCommands(const std::wstring& legendId, const json::Value& page);
        /// <summary>
        /// A number emoji on a search answer (§15.12): the emoji is consumed; on the NEWEST answer it picks that row
        /// (_searchPick), on an older one — whose rows are no longer known — it is answered once and that answer's watch ends.
        /// </summary>
        /// <param name="w">The answer's watch.</param>
        /// <param name="pick">The number, 1-based.</param>
        /// <param name="emoji">The owner's emoji (removed again).</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _searchEmojiPick(const Watched& w, int pick, const std::wstring& emoji);
        /// <summary>
        /// The window's answer to a launch asked from Teams, a new session's or a fork's (RemoteLaunchReply: exactly once, ANY
        /// thread — the window's UI thread when it acted, maybe before the ask returned). It only queues the answer under a leaf
        /// lock (_launchMtx) and wakes the tick, so the window's thread never waits on _mtx (as MessagingService::_onLaunchAnswered).
        /// </summary>
        /// <param name="launch">What the ask knew.</param>
        /// <param name="outcome">The window's answer.</param>
        void _onLaunchAnswered(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome) noexcept;
        /// <summary>The tick's step for the queued launch answers (_onLaunchAnswered): each one settled by _settleLaunchAnswer.</summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        void _settleLaunchAnswers(int64_t nowMs) noexcept;
        /// <summary>
        /// One launch answer, on the tick thread. One asked in a session's thread (LaunchAsk::askedIn: a fork, /newsession) goes
        /// to _settleThreadAsk. A new session's for a post (§9.1):
        /// an open session gets the post as its thread — the card replaces the post's words at the next pass (they stay on it as
        /// the first prompt), no history to replay, replies older than the step's last read not read as prompts — and the words
        /// are queued as its first prompt (_queueTeamsPrompt, no status emoji); a refusal says why under the post
        /// (RemoteLaunchRefusalText), and the post is done.
        /// </summary>
        /// <param name="launch">What the ask knew.</param>
        /// <param name="outcome">The window's answer.</param>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the thread or an answer cannot be built.</exception>
        /// <remarks>
        /// A session that has a thread already (an answer that came after the threads' step made one — not possible while the id is
        /// in _launching, kept as a belt) keeps it: the post stays as it is, and the prompt goes into that thread's session.
        /// </remarks>
        void _settleLaunchAnswer(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome, int64_t nowMs);
        /// <summary>
        /// 🔀 and /forksession (§8): a fork of the session in its folder. A Claude Code source is assessed first
        /// (AssessForkContinuation, HOOKS.md "Interrupted turns": the source runs or stopped mid-turn, its turn died on an API
        /// error, or the owner interrupted it); when the fork would continue or wait at that turn, the question is asked
        /// (_askForkTeams), else the fork goes Uninterrupted at once (_launchForkTeams). A Codex source forks at once.
        /// </summary>
        /// <param name="sessionId">The source session.</param>
        /// <param name="model">A per-launch model (/forksession's argument; "" = the settings' model).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        /// <remarks>Reads settings.json (LoadAppSettings) and the source's transcript tail: the poll thread only, never a UI thread.</remarks>
        void _forkTeams(const std::wstring& sessionId, const std::wstring& model);
        /// <summary>
        /// Posts the fork question in the source's thread (ForkQuestionHtml) and watches it for an hour from its answer
        /// (MessageKind::ForkChoice, the ForkQuestionData in its payload): the owner's 1️⃣ or 2️⃣ forks (ForkChoiceFor), ❌ does not.
        /// </summary>
        /// <param name="sessionId">The source session.</param>
        /// <param name="title">The source's title.</param>
        /// <param name="data">What the answer forks (the situation, the folder, the title, the model).</param>
        /// <param name="facts">What the question says.</param>
        /// <exception cref="std::bad_alloc">If the question cannot be built.</exception>
        void _askForkTeams(const std::wstring& sessionId, const std::wstring& title, const ForkQuestionData& data, const ForkQuestionFacts& facts);
        /// <summary>
        /// Asks a window for the fork (ServiceHooks::launchAnswered, Fork of the source with the turn choice) after "🔀 Forking …"
        /// in the source's thread; the answer is settled on the tick (_settleThreadAsk). No window takes it: said at once.
        /// </summary>
        /// <param name="sourceId">The source session.</param>
        /// <param name="data">The folder, the title and the model.</param>
        /// <param name="choice">What the fork does about the source's unfinished turn (never Ask).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _launchForkTeams(const std::wstring& sourceId, const ForkQuestionData& data, ForkTurnChoice choice);
        /// <summary>
        /// /newsession [model] in a session's thread (Telegram's /newsession in a topic): a NEW session in that session's folder,
        /// with no first prompt (its own thread comes up: the owner writes there). The answer is said in the asking thread.
        /// </summary>
        /// <param name="sessionId">The session whose thread asked (its folder is the new session's).</param>
        /// <param name="model">A per-launch model ("" = the settings' model).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be built.</exception>
        void _newSessionTeams(const std::wstring& sessionId, const std::wstring& model);
        /// <summary>
        /// Hands a launch to a window (ServiceHooks::launchAnswered) with the answer routed to _onLaunchAnswered (a weak
        /// reference: the answer may outlive the service). The answer comes exactly once for a request the engine took, from any
        /// thread, maybe before this returns; none comes for a request it refused.
        /// </summary>
        /// <param name="req">The request.</param>
        /// <param name="launch">What the answer's settling needs.</param>
        /// <returns>True when a window took the request; false when none did, the host has no answered launch, or it threw (logged).</returns>
        bool _askWindow(const RemoteLaunchRequest& req, const LaunchAsk& launch) noexcept;
        /// <summary>
        /// The answer to a launch asked in a session's thread (a fork, or /newsession's new session), on the tick thread: opened →
        /// the asking thread names the new tab, and it gets a thread of its own at the threads' next pass even outside Telegram's
        /// rule (_wantThread: the owner asked for it here); refused → why.
        /// </summary>
        /// <param name="launch">What the ask knew (askedIn: the asking session; kind: Fork or NewInFolder).</param>
        /// <param name="outcome">The window's answer.</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _settleThreadAsk(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome);
        /// <summary>
        /// The 🔎 Search thread's root (§9.3), posted once when it is missing (with a search factory and a source that can post;
        /// a failed post is tried again a minute later); its id is kept in the state (ChannelState::searchId). Tick thread.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _searchRootStep(int64_t nowMs);
        /// <summary>
        /// A changed Search thread (poll thread): the owner's new replies under it, each read once (_searchReadToMs, from the
        /// run's start in Graph's clock: a request written before this run is not run — the mark is in memory only, so a run
        /// cannot know which older requests an earlier run answered), oldest first — a request goes to the agent, a number
        /// picks from the last answer, /clear starts the conversation over, /help shows the root's text again.
        /// </summary>
        /// <param name="root">The Search root as the delta gave it.</param>
        /// <exception cref="std::bad_alloc">If the replies cannot be read into memory.</exception>
        void _searchStep(const InboundMessage& root);
        /// <summary>
        /// The Search conversation's bridge, made on first use from the factory (outside _mtx: the factory may start the
        /// conversation's worker), its events routed to _onSearchEvent through a weak reference; kept until the stop.
        /// </summary>
        /// <returns>The bridge; null when no factory is set (search is not available in this host).</returns>
        /// <exception cref="std::bad_alloc">If the bridge cannot be made.</exception>
        /// <exception cref="std::system_error">If the conversation's worker cannot start (its first use in the process).</exception>
        std::shared_ptr<Msg::SearchBridge> _ensureSearch();
        /// <summary>
        /// The Search conversation's events (its threads, never a window's): an Answer is posted under the Search root as
        /// SearchAnswerHtml and its rows kept for the picks (_searchRows); a Failure says why; the rest are quiet.
        /// </summary>
        /// <param name="ev">The event.</param>
        void _onSearchEvent(const Msg::SearchBridgeEvent& ev) noexcept;
        /// <summary>
        /// A number replied in the Search thread: that row of the last answer. An open session is named with a link to its
        /// thread (or gets one, _wantThread); a closed one is resumed into a tab through the answered launch (LaunchAsk kind
        /// SearchPick), whose answer is said in the Search thread.
        /// </summary>
        /// <param name="rootId">The Search root.</param>
        /// <param name="pick">The number, 1-based.</param>
        /// <exception cref="std::bad_alloc">If an answer or the request cannot be built.</exception>
        void _searchPick(const std::wstring& rootId, int pick);
        /// <summary>A resume's answer from a Search pick, on the tick thread: opened → named, its thread wanted; refused → why.</summary>
        /// <param name="launch">What the ask knew (rootId: the Search root).</param>
        /// <param name="outcome">The window's answer.</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _settleSearchPick(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome);
        /// <summary>
        /// A reply under a post that is no session's thread (a new post's steps, the legend): its own lane ("post:&lt;root&gt;", so
        /// its replies keep their order), fingerprinted when queued and journaled by its answer (the poll never reads it as the
        /// owner's).
        /// </summary>
        /// <param name="rootId">The post.</param>
        /// <param name="html">The reply's Teams HTML.</param>
        /// <param name="onDone">Called with the answer, on the send thread with no service lock held (may be empty).</param>
        /// <param name="alert">Why the reply alerts the owner (None = silent, as every reply under a post was before §15.10's
        /// notices: a lost reader is told with an @mention).</param>
        /// <param name="evenSilent">It goes out also while this install is silent (OutboxItem::evenSilent): its own lease only.</param>
        /// <exception cref="std::bad_alloc">If the post cannot be built.</exception>
        void _postToRoot(const std::wstring& rootId, const std::wstring& html, std::function<void(const GraphResult&)> onDone, AlertKind alert = AlertKind::None,
                         bool evenSilent = false);
        /// <summary>❌ on a queued prompt: taken out of the queue while it is still Pending; the answer says which happened.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="promptId">The prompt.</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _unqueueTeams(const std::wstring& sessionId, const std::wstring& promptId);
        /// <summary>
        /// The owner DELETED a reply whose prompt may still wait (§15.9): the prompt leaves the queue, and the thread is
        /// told. The caller has ended the reply's watch. Poll thread, or the scheduler's (the check before a send).
        /// </summary>
        /// <param name="w">The reply's watch (its payload is the prompt's id).</param>
        /// <returns>True when the prompt waited and is out of the queue now.</returns>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        bool _waitingReplyGone(const Watched& w);
        /// <summary>
        /// Looks at the owner's reply while its prompt waits (§15.9, DecideWaitingReply): a reply that Graph marks as edited
        /// gives the prompt its new words (told in the thread); an edit into a command is refused once per edit and the
        /// prompt keeps its words. With `teamsInbound` other than "all" no new words are taken (§15.6). Poll thread, or the
        /// scheduler's.
        /// </summary>
        /// <param name="w">The reply's watch.</param>
        /// <param name="reply">The reply as Graph has it now (not deleted).</param>
        /// <returns>True when the prompt's words changed.</returns>
        /// <exception cref="std::bad_alloc">If the words or an answer cannot be stored.</exception>
        bool _waitingReplyLook(const Watched& w, const InboundMessage& reply);
        /// <summary>⏫ on the owner's waiting reply (§15.9): its prompt moves first in the queue. The emoji is consumed and the reply stays watched.</summary>
        /// <param name="w">The reply's watch.</param>
        /// <param name="emoji">The owner's emoji (removed again).</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _moveFirstTeams(const Watched& w, const std::wstring& emoji);
        /// <summary>
        /// ⚡ on the owner's waiting reply (§15.9): its words are sent NOW by /steer's path (_steerTeams: into a running
        /// turn too, or first in the queue when the session cannot take words now). What /steer would refuse — the mode,
        /// a closed session — is refused BEFORE the words leave their prompt, so a refusal loses nothing; the watch ends
        /// only when the words left the prompt.
        /// </summary>
        /// <param name="w">The reply's watch.</param>
        /// <param name="emoji">The owner's emoji (removed again).</param>
        /// <exception cref="std::bad_alloc">If an answer or the steer's prompt cannot be built.</exception>
        void _sendNowTeams(const Watched& w, const std::wstring& emoji);
        /// <summary>
        /// The scheduler's check right before it sends a prompt that came from Teams (Scheduler::SetRemotePreSendCheck under
        /// "teams:", §15.9): ONE read of the owner's reply, kPreSendCheckTimeoutMs at most. A deleted reply takes the prompt
        /// out; an edited one gives it its new words. A reply found as it was queued counts as checked for
        /// kPreSendCheckReuseMs. Runs on the SCHEDULER's worker thread, under no lock; a stopped service answers "send".
        /// </summary>
        /// <param name="sessionId">The session whose queue holds the prompt.</param>
        /// <param name="prompt">A copy of the prompt the scheduler is about to send.</param>
        /// <returns>True = send as planned (also when the reply's state could not be read: a lost prompt costs more than a
        /// stray one); false = the queue changed, so the plan must be decided again.</returns>
        bool _preSendCheck(const std::wstring& sessionId, const QueuedPrompt& prompt) noexcept;
        /// <summary>`/queue` (§15.9): the prompts that wait in the session's queue, and what the owner can do with a waiting reply.</summary>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _queueTeams(const std::wstring& sessionId);

        // ===== M15, part 2 (TEAMS_CHANNEL.md §15.12): the conversation hold, the automatic restart, /retitle, /note, /btw =====

        /// <summary>
        /// The tick's look at the CONVERSATION HOLD (OBSERVER.md §22): the HELD files of the gates that wait in a tab while
        /// another live claude runs their conversation (&lt;profile&gt;\conversation-hold\*.held). ONE notice per waiting gate
        /// goes into its session's thread, silent, and is watched as MessageKind::Hold (the gate's process in its payload);
        /// a watched notice whose hold ended is watched no longer; a HELD file whose gate process is gone (its tab closed
        /// while it waited) is removed, as the Telegram bot's own pass removes it (PlanHoldNotices decides the rest). It runs
        /// at most every 2 s, only for an install that works, and asks no window: the gate and the connector meet through
        /// the files alone. Tick thread.
        /// </summary>
        /// <param name="nowMs">The tick's clock (Unix ms).</param>
        void _convHoldStep(int64_t nowMs) noexcept;
        /// <summary>
        /// The answer of a hold notice's post (the send thread): posted, the notice is watched from here on (the watch needs
        /// its id); refused, it is tried again after kHoldNoticeRetryMs.
        /// </summary>
        /// <param name="r">Graph's answer.</param>
        /// <param name="sessionId">The session whose tab waits.</param>
        /// <param name="gatePid">The waiting gate the notice was made for.</param>
        void _onHoldNoticePosted(const GraphResult& r, const std::wstring& sessionId, uint32_t gatePid) noexcept;
        /// <summary>
        /// ▶️ on a hold's notice (§15.12): the HELD file is read AT the press, and only while the gate the notice was made
        /// for still waits is the GO file written that starts its tab (atomically: the gate reads it every quarter second).
        /// The emoji is consumed. The watch ends when the tab was started or no longer waits; a GO file that could not be
        /// written keeps it, so the owner can set the emoji again. Poll thread.
        /// </summary>
        /// <param name="w">The notice's watch (its payload is the gate's process).</param>
        /// <param name="emoji">The owner's emoji (removed again).</param>
        /// <exception cref="std::bad_alloc">If the answer cannot be built.</exception>
        void _startHeldTeams(const Watched& w, const std::wstring& emoji);
        /// <summary>
        /// 🔁 and ✋ on a card (§15.12; HOOKS.md "the automatic restart"): the hosting window is asked to run the session's
        /// planned automatic restart now (Msg::kAutoRestartNowAction — "uninterrupted", with no question: the plan's own
        /// answer) or to stop it (Msg::kAutoRestartStopAction: this error is the owner's). A record with no plan is answered
        /// at once, with no window asked; the window's word is the answer (AutoRestartAnswerHtml), and the card loses its
        /// plan line by itself when the window clears the plan.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="now">True = run it now; false = stop it.</param>
        /// <exception cref="std::bad_alloc">If the request or an answer cannot be built.</exception>
        void _autoRestartTeams(const std::wstring& sessionId, bool now);
        /// <summary>
        /// `/retitle [wish]` (§15.12; AI_TITLES.md §12): asks the titler for a new title of the session from its
        /// conversation, the words after the command steering it. A Codex session is refused at once; a job that was not
        /// taken (one runs already, the queue is full, no titler) says why. The outcome comes on the titler's worker thread
        /// (_retitleAnswered).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="args">The words after the command (the wish; "" = none).</param>
        /// <exception cref="std::bad_alloc">If the request or an answer cannot be built.</exception>
        void _retitleTeams(const std::wstring& sessionId, const std::wstring& args);
        /// <summary>
        /// A `/retitle` ended (the titler's worker thread, once): the new title is told in the thread — the card and the
        /// thread's name follow by the card's own step, the title being a fact of the card —, or why the title was kept.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="outcome">How it ended.</param>
        void _retitleAnswered(const std::wstring& sessionId, const AiRetitleOutcome& outcome) noexcept;
        /// <summary>
        /// The session's note as its card shows it (§15.12): from the notes this run shows, or — at a session's first card —
        /// read from the session store once, OUTSIDE the lock (one stat once the record was read). The tick's note step
        /// keeps the shown notes true (_notesStep). A store that cannot be read gives "" and is asked again at the next card.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>The note ("" = none).</returns>
        std::wstring _noteForCard(const std::wstring& sessionId) noexcept;
        /// <summary>
        /// The tick's look at the notes (§15.12): only when a note was written somewhere in this process since the last look
        /// (SessionNotesEpoch — the PC's editor, the Telegram bot, this connector), each session whose note a card shows is
        /// read again; a note that changed is shown from then on, and the shown notes' generation moves (_notesGen), so the
        /// cards are looked at once more although no session's record changed (the note is an input of the card that is
        /// not in the record). A quiet tick reads nothing. Tick thread.
        /// </summary>
        void _notesStep() noexcept;
        /// <summary>
        /// `/note` (§15.12; SESSION_NOTES.md): bare, it shows the whole note; with words it writes them, `+ words` adds a
        /// line, `-` removes the note (Msg::ParseNoteCommandArgs — the Telegram bot's own reading). The note is read and
        /// written in the session store, the one value the PC's editor and the Telegram card share; the card shows the new
        /// note from its next edit. A record that cannot be written is said so, and nothing is claimed written.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="args">The words after the command (line breaks kept).</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _noteTeams(const std::wstring& sessionId, const std::wstring& args);
        /// <summary>
        /// `/btw` in its three forms (§15.12; Msg::ParseBtwMessage, read BEFORE the command rules so that "/clear btw" never
        /// reaches the rule for Claude Code's own /clear): bare, what it does and how long the session's btw thread is;
        /// `clear`, the thread starts over; a question, it is asked (_askBtwTeams).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <param name="replyId">The owner's reply.</param>
        /// <param name="m">The reply's reading (its verb is not None).</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be built.</exception>
        void _btwTeams(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const Msg::BtwMessage& m);
        /// <summary>
        /// Takes one side question (§15.12): the LAST GATE for these words of the owner's (`teamsInbound`, §15.6), then the
        /// session's kind (Claude Code only), then the cost — a session whose prompt cache most likely expired would pay for
        /// its whole conversation again, so the owner is asked first (a MessageKind::Confirm watch that carries the
        /// question; ✅ within 60 s comes back here with `confirmed`). A taken question waits its turn (one per session, a
        /// few at once), and the owner's reply shows 👀 until its answer is posted.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="rootId">Its thread's root.</param>
        /// <param name="replyId">The owner's reply that asked ("" = not known: no status emoji).</param>
        /// <param name="question">The question.</param>
        /// <param name="confirmed">The owner said "ask anyway": the cost is not asked about again.</param>
        /// <exception cref="std::bad_alloc">If the question cannot be queued or an answer built.</exception>
        void _askBtwTeams(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const std::wstring& question, bool confirmed);
        /// <summary>
        /// Starts a worker for every waiting side question that may run now: its session runs none (one per session keeps
        /// its btw thread in order), and fewer than kBtwMaxRunning run. Any thread; never throws. In the harness
        /// (_btwOnCaller) the question runs on the calling thread.
        /// </summary>
        void _pumpBtw() noexcept;
        /// <summary>
        /// Answers one side question (a worker thread; it BLOCKS for as long as the answer takes, minutes at most): the
        /// conversation to fork, the session's btw thread, the ask (SideQuestionSeams::ask), the exchange kept in the
        /// thread (a real answer only: a placeholder of Claude Code's is shown, never kept), and the answer as a reply
        /// signed 🤖 that alerts the owner. Every way out takes the 👀 off the owner's reply and says something.
        /// </summary>
        /// <param name="job">The question.</param>
        /// <param name="claudeExe">The engine's claude.exe for the headless way ("" = Claude Code not found: no headless way).</param>
        void _runBtw(const BtwJob& job, const std::wstring& claudeExe) noexcept;
        /// <summary>
        /// The mirror's question for one prompt it is about to post: did the owner write it in the thread? A match is consumed (a
        /// prompt typed again at the PC with the same words is posted).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="text">The prompt's text as the transcript holds it.</param>
        /// <returns>True when it came from Teams.</returns>
        bool _consumeTeamsPrompt(const std::wstring& sessionId, const std::wstring& text) noexcept;
        /// <summary>The fleet board's lines (every live Claude tab, the most recent first, at most kLegendFleetMax).</summary>
        /// <param name="more">Receives how many sessions were left out.</param>
        /// <returns>The lines.</returns>
        /// <exception cref="std::bad_alloc">If the lines cannot be allocated.</exception>
        std::vector<FleetLine> _fleetLines(size_t& more);
        /// <summary>
        /// Hourly: prunes the head's lists (PruneChannelState) and takes the rows of sessions closed more than 30 days ago
        /// out of the state (DropExpiredClosedThreads, §15.11; their threads stay in Teams). Every pass: saves the state
        /// when it changed. Never throws.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        void _housekeeping(int64_t nowMs) noexcept;
        /// <summary>Queues a Graph write (its `seq` is set here) and wakes the send thread.</summary>
        /// <param name="item">The write.</param>
        /// <exception cref="std::bad_alloc">If the queue cannot grow.</exception>
        void _enqueue(OutboxItem item);
        /// <summary>Puts a write back into the outbox after a failed attempt, keeping its place in its priority.</summary>
        /// <param name="item">The write.</param>
        /// <param name="notBeforeMs">Not before this time (Unix ms; 0 = at once).</param>
        /// <exception cref="std::bad_alloc">If the queue cannot grow.</exception>
        void _requeue(OutboxItem item, int64_t notBeforeMs);
        /// <summary>
        /// The write the send loop sends next (§6.5), with `_mtx` HELD by the caller: among the writes whose wait is over, the
        /// lowest priority value, then the earliest arrival — but only a lane's FIRST write may go, so a thread's posts never
        /// overtake each other (a retry in back-off holds its lane).
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms): a write whose notBeforeMs is later is not due.</param>
        /// <param name="nextDueMs">Receives the earliest notBeforeMs among the lane-first writes that are not due yet
        /// (INT64_MAX = none): when to look again.</param>
        /// <returns>The write's place in the outbox; `_outbox.end()` when none is due.</returns>
        std::vector<OutboxItem>::iterator _pickNextWrite(int64_t nowMs, int64_t& nextDueMs) noexcept;
        /// <summary>
        /// Sends one write: routes it to a token, makes the call, and handles 401, 403, 429 and retryable failures. A
        /// message POST whose last try got no answer is first LOOKED FOR in the channel (§15.10, _lookForSentPost): one that
        /// is there already is answered with the message found, and is not sent a second time.
        /// </summary>
        /// <param name="item">The write.</param>
        void _sendOne(OutboxItem item) noexcept;
        /// <summary>How a look for a post whose send got no answer went (_lookForSentPost).</summary>
        enum class SentPostLook
        {
            /// <summary>The post is in the channel: `found` holds the answer the send would have got.</summary>
            Found,
            /// <summary>The place was read and the post is not there (or nothing can tell: no fingerprint, no reader, a
            /// thread that is gone): the post is sent again.</summary>
            NotThere,
            /// <summary>A source can read, but the read failed (no answer, a 429, a 5xx): nothing is known, so nothing is
            /// sent now — the look is made again after a wait.</summary>
            CouldNotLook
        };
        /// <summary>
        /// Looks in the channel for a message POST whose send got no answer (§15.10), on the send thread: one read of the
        /// thread's newest replies (a reply), or of the channel's newest roots (a root: the threads that changed last
        /// first, and a second page when the first does not hold the post), and FindSentPost over each page.
        /// </summary>
        /// <remarks>Paced like every read (_readGet): the send thread may wait one read gap here, once per look.</remarks>
        /// <param name="http">The client.</param>
        /// <param name="item">The write (a message POST with its sendBeganMs set).</param>
        /// <param name="found">Receives, for Found, a success whose body is the message as Graph lists it: its id, its
        /// link and its time are what the POST's own answer would have carried.</param>
        /// <returns>How the look went.</returns>
        /// <exception cref="std::bad_alloc">If the page cannot be read into memory.</exception>
        SentPostLook _lookForSentPost(GraphClient& http, const OutboxItem& item, GraphResult& found);
        /// <summary>
        /// Records a message as a post whose OWN answer came in this run (§15.10): a later look for another post with the
        /// same words never takes it for that one (FindSentPost). Called for every answered message POST, and for a post
        /// that a look found. Never throws.
        /// </summary>
        /// <param name="messageId">The message ("" = nothing is recorded).</param>
        void _noteAnsweredPost(const std::wstring& messageId) noexcept;
        /// <summary>The (source, kind of call) pairs a 403 keeps out of the router now; expired ones are dropped.</summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        /// <returns>The pairs.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        std::vector<RefusedPair> _refusedNow(int64_t nowMs);
        /// <summary>
        /// Opens the channel's state store and loads the state from it (§15.11), on the tick thread at a start:
        /// &lt;profile&gt;\messaging\teams\state-&lt;8 hex&gt;.db, made when it is not there.
        /// </summary>
        /// <remarks>
        /// What it does with a store it cannot simply use:
        /// - DAMAGED (not a database, a failed check, a row that is no JSON, a document this build cannot read, or one of
        ///   another channel): the file is renamed aside with its bytes (".could-not-read-&lt;stamp&gt;", Rule #16) and a new,
        ///   empty store is made. The run then starts with no thread row, and takes its cards back from the channel.
        /// - NOT USABLE NOW (it cannot be opened, another process holds its lock, its format or its document's is a newer
        ///   build's, or it could not be moved aside): nothing is written and nothing is loaded. The connector does no
        ///   work until a later try opens it (kStoreRetryMs): a run that cannot save what it posts would post it twice.
        /// A run that ended while the channel was being read for this install's cards starts that read over
        /// (ResetForAdoption).
        /// </remarks>
        /// <returns>True when the state is loaded and can be saved; false when the store cannot be used now (the reason is
        /// the status line's problem, and the log's).</returns>
        /// <exception cref="std::bad_alloc">If the state cannot be allocated.</exception>
        bool _loadState();
        /// <summary>
        /// Saves the state when it changed, at most once per 2 s unless forced (one writer at a time): the rows of the
        /// store that differ from what it holds, in one transaction that is durable when it returns (a power cut after it
        /// loses nothing: a lost commit would make the next run post or run something a second time). What the stored
        /// document holds that this build does not understand is carried over (PERSISTENCE.md §17). With no store open
        /// nothing is saved, and the state stays as changed.
        /// </summary>
        /// <param name="force">Save now even within the gap (a stop, the app closing, before the owner's replies run).</param>
        /// <exception cref="std::bad_alloc">If the document cannot be built.</exception>
        void _saveState(bool force);
        /// <summary>
        /// A root that belongs to no thread, while the channel is read for this install's cards (§15.11,
        /// ChannelState::adopting): one of this install's session cards is kept as a candidate (NoteAdoptCandidate: the
        /// youngest card of a session wins), and a 🔎 Search root as the Search thread's candidate while the state knows
        /// none. Outside such a read nothing is kept: a card with no row then belongs to a session whose row left after
        /// its 30 days, and that session gets a new thread.
        /// </summary>
        /// <param name="root">The root as the delta gave it.</param>
        /// <returns>True when the root is one of this install's cards or a Search root (nothing else is done with it).</returns>
        /// <exception cref="std::bad_alloc">If the candidate cannot be kept.</exception>
        bool _noteCard(const InboundMessage& root);
        /// <summary>
        /// The tick's half of the adoption (§15.11), at the top of the threads' step: once the read of the channel is
        /// done, each candidate card whose session the registry knows becomes that session's thread (DecideAdoption,
        /// AdoptedThread), and the Search thread's candidate becomes the Search thread. A card whose session is not known
        /// yet waits (the fleet loads after the connector starts): it is looked at again whenever the registry's number
        /// of sessions changed, or a session with no thread asked for its card.
        /// </summary>
        /// <exception cref="std::bad_alloc">If a row cannot be made.</exception>
        void _adoptStep();
        /// <summary>
        /// Sets the cursor of a thread whose mirror takes its transcript up at the END (§15.11, Thread::mirrorFromEnd):
        /// the byte after the file's last complete line, and the mark is cleared. A file that is not there, or that
        /// changed under the read, leaves the mark set.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="path">Its transcript.</param>
        /// <returns>True when the thread's cursor is set (the mirror may read from it); false when it is not, this time.</returns>
        /// <exception cref="std::bad_alloc">If the file's tail cannot be read into memory.</exception>
        bool _mirrorFromEnd(const std::wstring& sessionId, const std::wstring& path);
        /// <summary>Records the newest problem for the status line, and logs it when it changed ("" clears it).</summary>
        /// <param name="problem">The problem, one line.</param>
        void _noteProblem(std::wstring problem) noexcept;
        /// <summary>Wakes the tick thread.</summary>
        void _wake() noexcept;
        /// <summary>Appends a `[teams]` line to hooks.log.</summary>
        /// <param name="line">The line.</param>
        void _log(const std::wstring& line) const noexcept;

        /// <summary>The fleet.</summary>
        std::shared_ptr<SessionRegistry> _registry;
        /// <summary>The runner (M4).</summary>
        std::shared_ptr<Scheduler> _scheduler;
        /// <summary>The active profile.</summary>
        std::wstring _profileDir;
        /// <summary>The window-hosted seams (M5, M6).</summary>
        Msg::ServiceHooks _hooks;
        /// <summary>The app's token source (lives as long as the service; Configure follows the settings).</summary>
        AppSource _app;
        /// <summary>The Azure CLI's token source (a shared_ptr: its detached run holds it).</summary>
        std::shared_ptr<AzureCliSource> _cli;

        /// <summary>Serializes Apply and Stop (taken before `_mtx`, never while holding it).</summary>
        std::mutex _applyMtx;
        /// <summary>
        /// One writer of the state store at a time (taken before `_mtx`). It also guards the store itself and what goes
        /// with it: `_stateDb` and `_stateDbResidue` are touched only by the thread that holds it.
        /// </summary>
        std::mutex _saveMtx;
        /// <summary>
        /// The channel's state store (TEAMS_CHANNEL.md §15.11): state-&lt;8 hex&gt;.db, opened by _loadState and closed by the
        /// stop. Null = no store is open (before the load, after the stop, or the store cannot be used now): nothing is
        /// saved then. Under `_saveMtx`.
        /// </summary>
        std::unique_ptr<Msg::StateDb> _stateDb;
        /// <summary>
        /// What the stored document holds that this build does not understand (a newer build's members; PERSISTENCE.md
        /// §17): put back into every document that is saved. Null = nothing. Under `_saveMtx`.
        /// </summary>
        std::shared_ptr<const StateCompat::ResidueNode> _stateDbResidue;
        /// <summary>
        /// The last save's write failed: the status line says so (once: the problem's text), and the first write that
        /// succeeds takes the problem away again. Under `_saveMtx`.
        /// </summary>
        bool _stateWriteFailing{ false };
        /// <summary>Guards every member below.</summary>
        mutable std::mutex _mtx;
        /// <summary>Wakes the tick and send loops (on `_mtx`).</summary>
        std::condition_variable _cv;

        /// <summary>The config the service runs with (or would run with).</summary>
        TeamsConfig _config;
        /// <summary>The tab-color mode (the board's color squares), from the last Apply.</summary>
        TabColorMode _colorMode{ TabColorMode::WorkingDirectory };
        /// <summary>The threads run.</summary>
        bool _running{ false };
        /// <summary>The stop is under way: the loops end.</summary>
        bool _stopping{ false };
        /// <summary>The tick thread was woken (a sign-in wanted, a setting changed).</summary>
        bool _tickWake{ false };
        /// <summary>The tick thread.</summary>
        std::thread _tick;
        /// <summary>The send thread.</summary>
        std::thread _send;
        /// <summary>This start's client (Shutdown at the stop is final, so each start makes a new one).</summary>
        std::shared_ptr<GraphClient> _http;

        /// <summary>The channel's state.</summary>
        ChannelState _state;
        /// <summary>Its store's file (&lt;profile&gt;\messaging\teams\state-&lt;8 hex&gt;.db; "" = the service was never started).</summary>
        std::wstring _stateFile;
        /// <summary>The state changed since the last save.</summary>
        bool _stateDirty{ false };
        /// <summary>When the state was last saved (Unix ms).</summary>
        int64_t _lastSaveMs{ 0 };
        /// <summary>When the head's lists and the closed rows were last pruned (Unix ms).</summary>
        int64_t _lastPruneMs{ 0 };
        /// <summary>
        /// Posts known as Agentmaster's own by their id that belong to NO session's thread: a root (a card, the legend, the
        /// Search root), a reply under the legend, in the Search thread or under the owner's new post. Message id → when
        /// (Unix ms). §15.2's fourth test for those places; a reply in a session's thread is in that thread's row
        /// (Thread::ownPosts). This run's only: those places are read against a time mark of this run, and a root's id is in
        /// the state by itself. kRunOwnPostsMax at most.
        /// </summary>
        std::map<std::wstring, int64_t> _runOwnPosts;
        /// <summary>
        /// The cards of this install's that the read of the whole channel found and that are no session's thread yet, by
        /// the session's first 8 characters (§15.11, _noteCard). In memory only: a run that ends starts the read over.
        /// </summary>
        std::map<std::wstring, AdoptCandidate> _adoptCandidates;
        /// <summary>The youngest 🔎 Search root that read found while the state knows none ("" = none).</summary>
        std::wstring _searchCandidateId;
        /// <summary>When Graph says that root was written (Unix ms).</summary>
        int64_t _searchCandidateMs{ 0 };
        /// <summary>The candidates are to be looked at by the tick's next pass (_adoptStep): the read is done, or a session asked for its card.</summary>
        bool _adoptDue{ false };
        /// <summary>How many sessions the registry knew at the last look (a change is a reason to look again: the fleet loaded).</summary>
        size_t _adoptSeenCount{ 0 };

        /// <summary>The outbox (small: a linear scan picks the next).</summary>
        std::vector<OutboxItem> _outbox;
        /// <summary>The last arrival number.</summary>
        uint64_t _seq{ 0 };
        /// <summary>No write goes out before this time (Unix ms): the send gap, or a 429's wait.</summary>
        int64_t _nextSendMs{ 0 };
        /// <summary>The pairs a 403 refused, each with the time it may be tried again (Unix ms).</summary>
        std::vector<std::pair<RefusedPair, int64_t>> _refused;
        /// <summary>
        /// The message POSTs whose own answers came in this run, by message id, with when (Unix ms): what a look for a post
        /// whose answer was lost rules out (§15.10, FindSentPost) — two posts with the same words are two messages. In
        /// memory only, as the outbox is; kAnsweredPostsMax at most. Under _mtx.
        /// </summary>
        std::map<std::wstring, int64_t> _answeredPostMs;

        /// <summary>The owner (the app's token's user, else the CLI's).</summary>
        Owner _owner;
        /// <summary>Which source makes each kind of call ("the app", "the Azure CLI", "" = none), for the status line.</summary>
        std::wstring _postsBy;
        /// <summary>See _postsBy.</summary>
        std::wstring _editsBy;
        /// <summary>See _postsBy.</summary>
        std::wstring _readsBy;
        /// <summary>See _postsBy.</summary>
        std::wstring _reactsBy;
        /// <summary>Why the Azure CLI's token is left out ("" = it is not).</summary>
        std::wstring _cliProblem;
        /// <summary>The newest problem ("" = none).</summary>
        std::wstring _problem;
        /// <summary>The owner asked for a new sign-in code (the cog's Sign in).</summary>
        bool _signInWanted{ false };
        /// <summary>This Apply's automatic sign-in was decided (one code per Apply at most).</summary>
        bool _autoSignInTried{ false };

        /// <summary>The legend post is in the outbox.</summary>
        bool _legendPosting{ false };
        /// <summary>A failed legend post is tried again after this time (Unix ms).</summary>
        int64_t _legendRetryAtMs{ 0 };
        /// <summary>A legend edit is in the outbox.</summary>
        bool _legendEditQueued{ false };
        /// <summary>The board the legend shows (CardHash of its body without the clock; 0 = unknown: the first pass edits once).</summary>
        uint64_t _legendBoardHash{ 0 };
        /// <summary>When the legend was last posted or edited (Unix ms).</summary>
        int64_t _lastLegendEditMs{ 0 };
        /// <summary>When the board was last built (Unix ms; it is built at most every 5 s).</summary>
        int64_t _lastLegendBuildMs{ 0 };

        /// <summary>Each thread's runtime, by session id (cleared at every start).</summary>
        std::map<std::wstring, ThreadRuntime> _runtime;
        /// <summary>When the threads' step last ran (Unix ms).</summary>
        int64_t _lastThreadsStepMs{ 0 };
        /// <summary>
        /// When a drawing-only card edit was last queued (Unix ms; 0 = none in this run): such edits keep
        /// kCardSlowEditGapMs apart across the channel (§15.10, SlowCardEditDue). Under _mtx.
        /// </summary>
        int64_t _lastSlowCardEditMs{ 0 };
        /// <summary>The idle grace a session gets a thread within (AppSettings::messagingIdleGraceMinutes, shared with Telegram).</summary>
        int64_t _idleGraceMs{ 10LL * 60 * 1000 };
        /// <summary>The level a bare /allscreen or 📜 draws (AppSettings::messagingAllScreenLevel, shared with Telegram). Under _mtx.</summary>
        TurnsLevel _allScreenLevel{ Msg::kAllScreenDefaultLevel };
        /// <summary>The sessions whose conversation pictures are being drawn (one drawing per session at a time). Under _mtx.</summary>
        std::set<std::wstring> _allScreenSessions;
        /// <summary>How many conversations are being drawn now (at most kAllScreenMaxRenders); a worker counts itself out.</summary>
        std::atomic<int> _allScreenRenders{ 0 };
        /// <summary>The folder colors (dir-colors.json), read again at most every 30 s. The tick thread's only.</summary>
        DirColorIndex _dirColors;
        /// <summary>When `_dirColors` was read (Unix ms). The tick thread's only.</summary>
        int64_t _dirColorsAtMs{ 0 };

        /// <summary>The poll thread.</summary>
        std::thread _poll;
        /// <summary>
        /// When this run started (the PC's clock, Unix ms): a launch answer is known as this run's by it (LaunchAsk::runMs),
        /// and the Search thread reads only requests written after it (in Graph's clock: plus _graphClockOffsetMs). Since M9
        /// it no longer judges a reply or a post as old: their age does (§15.9).
        /// </summary>
        int64_t _startedMs{ 0 };
        /// <summary>
        /// Graph's clock minus the PC's (ms), from the Date header of the last Graph answer that had one (§15.5,
        /// _noteServerClock); 0 until the first answer. Atomic: the send and the poll threads both set it, and _graphNowMs
        /// reads it with or without `_mtx` held.
        /// </summary>
        std::atomic<int64_t> _graphClockOffsetMs{ 0 };
        /// <summary>
        /// The least time between two reads (ms): kMinReadGapMs. A member only so that the harness can read a stand-in for
        /// the channel without waiting (teams_test_peer.h sets 0); nothing in the app changes it.
        /// </summary>
        int64_t _readGapMs{ kMinReadGapMs };
        /// <summary>
        /// The harness's token (TEAMS_CHANNEL.md §15.13, M9): when set, it is "the app's token" for every call, and no sign-in
        /// or Azure CLI is asked. ⚠ Never set in the app: only teams_test_peer.h sets it, on a service that was never started.
        /// </summary>
        std::optional<AccessToken> _testAppToken;

        /// <summary>
        /// This install as the channel names it (§15.3): its id and its label, from the computer's name and the profile's
        /// folder. Set once in the constructor (the harness sets another one, to put two installs on one channel).
        /// </summary>
        InstallIdentity _install;
        /// <summary>Where the start's checks stand (§15.3, §15.4): nothing is posted or acted on unless it is Working. Under _mtx.</summary>
        Hold _hold{ Hold::Checking };
        /// <summary>The channel's kind, once _kindDecided. Under _mtx.</summary>
        ChannelKind _channelKind{ ChannelKind::Unknown };
        /// <summary>The channel's kind was asked and the answer applied (allowed, or Hold::NotPrivate). Under _mtx.</summary>
        bool _kindDecided{ false };
        /// <summary>
        /// The kind is asked again from this time on (Unix ms): after a call that got no answer, or while the start waits
        /// for a source that is not here yet (_kindStep). Under _mtx.
        /// </summary>
        int64_t _kindRetryAtMs{ 0 };
        /// <summary>
        /// The sources that were there when the kind was decided, as bits (kSourceBitApp, kSourceBitCli): a kind that nobody
        /// could read is asked again only when a source comes that is not in here (ShouldAskChannelKind). Under _mtx.
        /// </summary>
        unsigned _kindAskedWith{ 0 };
        /// <summary>
        /// Hold::Silent: when the legend's newest lease was last read (Unix ms, the PC's clock): it is read again
        /// kSilentRecheckMs later (_pollOnce). Under _mtx.
        /// </summary>
        int64_t _silentCheckedMs{ 0 };
        /// <summary>
        /// This run read the whole channel once without a legend in its state (§15.3): a legend that was there is adopted by
        /// now, and none found means the tick may post one. Under _mtx.
        /// </summary>
        bool _channelSearched{ false };
        /// <summary>The oldest legend the search has met so far (its id and Graph's time of it; "" = none yet). Under _mtx.</summary>
        std::wstring _legendCandidateId;
        /// <summary>See _legendCandidateId.</summary>
        int64_t _legendCandidateMs{ 0 };
        /// <summary>The lease under the legend was read and decided in this run. Under _mtx.</summary>
        bool _leaseDecided{ false };
        /// <summary>This install's lease is in the outbox. Under _mtx.</summary>
        bool _leasePosting{ false };
        /// <summary>Hold::Silent: the install that holds the channel (the newest lease). Under _mtx.</summary>
        LeaseInfo _holder;
        /// <summary>The owner pressed Take over (RequestTakeOver): the tick posts this install's lease. Under _mtx.</summary>
        bool _takeOverWanted{ false };
        /// <summary>
        /// The roots the poll read while this install did not work yet: handled once it works (the lease is this install's),
        /// dropped when it goes silent. Under _mtx.
        /// </summary>
        std::vector<InboundMessage> _heldRoots;
        /// <summary>
        /// Where the channel's read goes on while the start's checks run ("" = from the state's link). In memory only: the
        /// roots it is past wait in _heldRoots, and a link that is SAVED past roots nobody handled would lose them when the
        /// run ends first. The state's link moves again once the install works. Under _mtx.
        /// </summary>
        std::wstring _checkingLink;
        /// <summary>
        /// The poll thread should poll now, whatever its pace says: the start's checks are done, the channel was taken over.
        /// Set under _mtx with a notify; the poll loop's wait ends on it and clears it.
        /// </summary>
        bool _pollNow{ false };
        /// <summary>Since when no source can read, in this run (Unix ms; 0 = one can): §15.10's grace. The tick thread's only.</summary>
        int64_t _readLostSinceMs{ 0 };
        /// <summary>Since when no source can edit, in this run (Unix ms; 0 = one can). The tick thread's only.</summary>
        int64_t _editLostSinceMs{ 0 };
        /// <summary>
        /// §15.10: how a notification is shown on this PC (SetPcNotifier; empty = no way: nothing is shown and nothing is
        /// marked as told). Under _mtx; the tick takes a copy and calls it outside the lock.
        /// </summary>
        std::function<void(const std::wstring&, const std::wstring&)> _pcNotifier;
        /// <summary>
        /// §15.10: the app's master switch for notifications (AppSettings::notificationsEnabled, read at Apply). Off: the
        /// loss of the reader is not told at the PC and not marked as told, so it is told when the switch comes back on
        /// while the reader is still lost. Under _mtx.
        /// </summary>
        bool _pcNotifications{ true };
        /// <summary>
        /// When the owner last acted in Teams (a reply, a new post, an emoji that acts; Unix ms; 0 = not in this run): one
        /// of the pace's triggers (D-C14, NextPollDelayMs). Under _mtx.
        /// </summary>
        int64_t _lastOwnerActionMs{ 0 };
        /// <summary>
        /// When Agentmaster last queued a post that ALERTS the owner (a turn's end, Claude needs them, an error; Unix ms; 0
        /// = not in this run): the pace's other trigger — the owner is likely to answer soon. Under _mtx.
        /// </summary>
        int64_t _lastAlertMs{ 0 };
        /// <summary>
        /// A poll is wanted SOON (D-C14: a session's state changed): the poll's wait ends kPollHotMs after the poll before
        /// it at the latest. Set under _mtx with a notify; the poll loop clears it.
        /// </summary>
        bool _pollSoon{ false };
        /// <summary>When the last poll ended (Unix ms; 0 = none in this run). Under _mtx.</summary>
        int64_t _lastPollEndMs{ 0 };
        /// <summary>When this poll's read of the delta began, and the poll's before it (Unix ms): a write of Agentmaster's own
        /// that ended after the EARLIER one explains a thread's listing in this one (§15.8). Under _mtx.</summary>
        int64_t _pollStartMs{ 0 };
        /// <summary>See _pollStartMs.</summary>
        int64_t _prevPollStartMs{ 0 };
        /// <summary>The reads that wait for their turn in a poll (§15.7), in no order (OrderThreadReads makes it). Under _mtx.</summary>
        std::vector<PendingRead> _pendingReads;
        /// <summary>
        /// The delta is read from the channel's START in this run's current sync (a first sync, or the one after a lost
        /// link), until its last page: such a listing reports no change (PendingRead::fullSync). Under _mtx.
        /// </summary>
        bool _fullSync{ false };
        /// <summary>The last arrival number given to a waiting read. Under _mtx.</summary>
        uint64_t _readArrival{ 0 };
        /// <summary>By thread root: when an alert last went into the thread (_postReply) or the owner last acted in it (every
        /// place that sets _lastOwnerActionMs for a root): §15.7's class of the active threads, read before the quiet ones.
        /// Entries older than kThreadActiveWindowMs leave at each poll. Under _mtx.</summary>
        std::map<std::wstring, int64_t> _threadActiveMs;
        /// <summary>By thread root: when a write of Agentmaster's own into the thread last ended (§15.8: it explains the
        /// thread's next listing in the delta). Entries older than an hour leave at each poll. Under _mtx.</summary>
        std::map<std::wstring, int64_t> _threadWriteEndedMs;
        /// <summary>When the last GET went out (Unix ms; reads keep kMinReadGapMs apart).</summary>
        int64_t _lastReadMs{ 0 };
        /// <summary>The prompts from Teams whose status is shown on the owner's replies.</summary>
        std::vector<PromptTrack> _tracks;
        /// <summary>Prompts the owner wrote in a thread, by session: their compare form and when (the mirror posts them no line).</summary>
        std::map<std::wstring, std::vector<std::pair<std::wstring, int64_t>>> _teamsPrompts;
        /// <summary>Agentmaster's recent posts' fingerprints by thread root ("" = roots), with when they were queued.</summary>
        std::map<std::wstring, std::vector<std::pair<uint64_t, int64_t>>> _ownFingerprints;
        /// <summary>The tick loaded this run's state: the poll waits for it (it reads the delta link and the threads).</summary>
        bool _stateLoaded{ false };
        /// <summary>When an Esc was last asked for each session (Unix ms): a second within 3 s is refused (two Esc open Rewind).</summary>
        std::map<std::wstring, int64_t> _lastEscMs;
        /// <summary>
        /// When the card's ↩️ (the raw Enter key) was last asked for each session, on the MONOTONIC clock (GetTickCount64, ms):
        /// a second one within Msg::kRemoteEnterKeyGapMs is refused, so a double press stays one key (§15.9). An entry is
        /// taken back when the window wrote nothing. Under _mtx.
        /// </summary>
        std::map<std::wstring, int64_t> _lastEnterKeyMs;
        /// <summary>
        /// §15.9: the edit of a waiting reply whose refusal was told, by reply id (the reply's lastEditedDateTime, Unix ms):
        /// an edit into a command is answered once, though the reply is read again at every change of its thread. Run
        /// memory (a restart tells a refused edit once more). Under _mtx.
        /// </summary>
        std::map<std::wstring, int64_t> _waitingRefusedMs;
        /// <summary>
        /// §15.9: when the check before a send last found a reply as it was queued, by reply id (the PC's clock, Unix ms):
        /// within kPreSendCheckReuseMs the reply is not read again. Under _mtx.
        /// </summary>
        std::map<std::wstring, int64_t> _preSendAliveMs;
        /// <summary>§15.12: when the tick last looked at the conversation hold's files (Unix ms; the look keeps a 2-s gap). Under _mtx.</summary>
        int64_t _lastConvHoldStepMs{ 0 };
        /// <summary>
        /// §15.12: the hold notices of this run, by session — the gate each was made for, and when a refused one may be
        /// tried again (HoldNoticed). Run memory: a posted notice is known across a restart by its watch. Under _mtx.
        /// </summary>
        std::map<std::wstring, HoldNoticed> _holdNoticed;
        /// <summary>
        /// §15.12: the session store's folder (&lt;profile&gt;\session-store), where a session's note is read and written.
        /// Set once by the constructor from the profile the service was given — the active one in the app, a scratch
        /// folder in a test —, so no note is ever read from another profile.
        /// </summary>
        std::wstring _sessionStoreDir;
        /// <summary>
        /// §15.12: the notes the cards show, by session ("" = that session has none). A session comes in at its first card
        /// (_noteForCard) and is read again when a note was written somewhere (_notesStep). Under _mtx.
        /// </summary>
        std::map<std::wstring, std::wstring> _notesShown;
        /// <summary>
        /// §15.12: the generation of `_notesShown` — it moves whenever a shown note CHANGES (the tick's look found another
        /// note in the store, or /note wrote one). A card's settled mark holds the generation its card was built from
        /// (ThreadRuntime::cardSettledNotesGen), so no card stays settled on a note that is no longer the shown one. A
        /// session's first note read does not move it: that read is made by the card's own build. Under _mtx.
        /// </summary>
        uint64_t _notesGen{ 0 };
        /// <summary>§15.12: the notes' epoch at the tick's last look (SessionNotesEpoch); meaningless until _notesEpochKnown. Under _mtx.</summary>
        uint64_t _notesEpochSeen{ 0 };
        /// <summary>§15.12: the tick looked at the notes at least once in this run. Under _mtx.</summary>
        bool _notesEpochKnown{ false };
        /// <summary>
        /// §15.12: `/retitle`'s way to the titler — RequestAiRetitle by default; a harness's stand-in in a test (the real
        /// titler would start a hidden claude). Set once (the constructor, or the test peer before any use).
        /// </summary>
        std::function<AiRetitleStart(const std::wstring&, const std::wstring&, AiRetitleDone)> _retitleAsk;
        /// <summary>§15.12: `/btw`'s way to the engine's side question (SideQuestionSeams).</summary>
        SideQuestionSeams _btw;
        /// <summary>
        /// §15.12: a side question is answered on the CALLING thread (false = on a worker of its own, as in the app, where
        /// the ask blocks for up to minutes). Only the test harness sets it. Under _mtx.
        /// </summary>
        bool _btwOnCaller{ false };
        /// <summary>§15.12: the side questions that wait for their turn, oldest first (at most kBtwMaxWaiting). Under _mtx.</summary>
        std::vector<BtwJob> _btwQueue;
        /// <summary>
        /// §15.12: the sessions whose side question is being answered now (at most kBtwMaxRunning). A worker takes its own
        /// entry out when it ends, so the set is NOT cleared by a new run: a worker of a stopped run may still wait for its
        /// answer. Under _mtx.
        /// </summary>
        std::set<std::wstring> _btwRunning;
        /// <summary>
        /// The question registry (SetAskRegistry; null = none: nothing is answered from Teams). Shared with the engine and the
        /// Telegram bot. Under _mtx — copied under it, and CALLED outside it (see the questions' block above).
        /// </summary>
        std::shared_ptr<AskRegistry> _asks;
        /// <summary>The question dialogs this run shows or showed (§15.12), oldest first. Under _mtx.</summary>
        std::vector<QuestionDialog> _dialogs;
        /// <summary>
        /// The registry's requests this run has looked at (a dialog was made, or the request was let go of): a request is
        /// turned into a dialog once. Ids the registry no longer lists leave the set. Under _mtx.
        /// </summary>
        std::set<uint64_t> _asksSeen;
        /// <summary>The approval notices that wait for the screen's picture, by session (§15.12). Under _mtx.</summary>
        std::map<std::wstring, ApprovalAlert> _approvalAlerts;
        /// <summary>
        /// The owner's posts this run started a new session for (§9.1): the post changes again with every reply under it (the
        /// step, "Opening…", a refusal) and must never start a second one. Kept for the run — a refused launch or an expired step
        /// ends that post's chance (the owner writes a new post) — except a step whose post failed, which the post's next change
        /// asks again. A restart knows a waiting step by its watch, and a post that was handled by the state's own list
        /// (ChannelState::doneRoots, §15.9): this set only routes a changed post to its step within the run.
        /// </summary>
        std::set<std::wstring> _wizardRoots;
        /// <summary>The newest owner reply each waiting step read (by post; Unix ms, the server's clock): a reply is read once.</summary>
        std::map<std::wstring, int64_t> _wizardRepliesMs;
        /// <summary>§15.12, under _mtx: the launch-model menu's source (SetLaunchMenuSource); empty = the settings' model and a typed id only.</summary>
        Msg::LaunchMenuSource _launchMenuSource;
        /// <summary>§15.12, under _mtx: AppSettings::launchModels as the last Apply had it — the spec the model step's menu reads.</summary>
        std::wstring _launchModelsSpec;
        /// <summary>§15.12, under _mtx: AppSettings::model as the last Apply had it — what the model step's "Default" names.</summary>
        std::wstring _settingsModel;
        /// <summary>
        /// The windows' census of the window step is asked on the CALLING thread (false = on a worker of its own, as in the
        /// app, where it blocks for seconds). Only the test harness sets it, so a test's stand-in census answers before
        /// the step returns. Under _mtx.
        /// </summary>
        bool _censusOnCaller{ false };
        /// <summary>
        /// The new sessions asked of a window whose answer has not been settled (by session id): the threads' step posts no root
        /// for them — their post becomes their thread (§9.1).
        /// </summary>
        std::set<std::wstring> _launching;
        /// <summary>Guards _launchAnswers only: a leaf lock a window's thread takes (never _mtx; no other lock is taken under it).</summary>
        std::mutex _launchMtx;
        /// <summary>The windows' answers to the launches asked from Teams (new sessions, forks), waiting for the tick (_settleLaunchAnswers).</summary>
        std::vector<std::pair<LaunchAsk, RemoteLaunchOutcome>> _launchAnswers;
        /// <summary>An answer waits in _launchAnswers: set by a window's thread without _mtx; the tick's wait reads it and ends.</summary>
        std::atomic<bool> _launchAnswersPending{ false };
        /// <summary>
        /// Sessions the owner opened from Teams (a fork, §8 🔀) that get a thread at the threads' next pass even outside Telegram's
        /// rule (QualifiesForThread); an id leaves once its thread exists. Under _mtx; cleared by a new run.
        /// </summary>
        std::set<std::wstring> _wantThread;
        /// <summary>The Search agent's factory (SetSearchFactory; empty = no search here). Under _mtx.</summary>
        Msg::SearchBridgeFactory _searchFactory;
        /// <summary>
        /// The bridge to the connector's Search conversation, made on first use (_ensureSearch) and dropped at the stop (the
        /// conversation itself is the process's and goes on). Shared, so a caller copies it under _mtx and asks outside it.
        /// </summary>
        std::shared_ptr<Msg::SearchBridge> _search;
        /// <summary>The thinking level word of the Search conversation (AppSettings::messagingSearchThinking, shared with Telegram). Under _mtx.</summary>
        std::wstring _searchThinking{ L"high" };
        /// <summary>The last Search answer's rows, for the picks by number (a restart forgets them: ask again). Under _mtx.</summary>
        std::vector<SearchListing> _searchRows;
        /// <summary>How many Search answers this run posted: the newest answer's key is made of the run and this count. Under _mtx.</summary>
        uint64_t _searchAnswerSerial{ 0 };
        /// <summary>
        /// The key of the answer whose rows `_searchRows` holds ("" = none in this run): only that answer's watch picks by a
        /// number emoji (§15.12); an emoji on any older answer is answered once. Under _mtx.
        /// </summary>
        std::wstring _searchAnswerKey;
        /// <summary>The newest owner reply in the Search thread already read (Unix ms; the run's start at first). Under _mtx.</summary>
        int64_t _searchReadToMs{ 0 };
        /// <summary>The Search root's post is in flight (it is posted once). Under _mtx.</summary>
        bool _searchPosting{ false };
        /// <summary>A failed Search root post is tried again from this time on (Unix ms). Under _mtx.</summary>
        int64_t _searchRetryAtMs{ 0 };
    };
}
