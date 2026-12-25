# Agentmaster — messaging: the fleet in Telegram, Microsoft Teams, and any other messenger

> **Status: Telegram v1 IMPLEMENTED on 2026-10-16 (§21 says exactly what was built, where it differs from the
> design below, and what is still open; §21.6 = the topics per TAB, Claude Code's own recap, the card that
> rings — dev 0.0.1.16 first, production since 0.6.8.21; §21.11 = Claude's Markdown as Telegram RICH messages (tables
> render), a VERBOSE or conversation-only mode per topic with a default for all, the state glyph in every topic name, and an
> optional second SECRETARY bot that posts the user's turns as the user — dev 0.0.1.21 first (2026-10-17), production since
> 0.6.8.21; §21.12 = the
> "👤 You" line, the reply that quotes its prompt, the status on the last prompt — dev 0.0.1.22, and LIVE in PRODUCTION
> 0.6.8.21 since 2026-10-17 12:01 with 413 topics (§21.12.5); §21.17 = every title opens its topic, the "👤 You" line's title row, turns that quote turns, and a NEW THREAD that starts a session in a folder the user picks — LIVE on dev 0.0.1.29 since 2026-10-18 02:27; §22 = folder groups — the topics grouped by working
> folder, a discovery, DESIGN ONLY); designed 2026-10-15, revised twice on 2026-10-16.**
> **Where each part runs** (checked 2026-10-28 against git and the commit each installed `TerminalApp.dll` bakes):
> PRODUCTION 0.8.0.1 (a Release build of fe47d239f by the build server, a loose layout since 2026-10-28, in place of the
> installed MSIX of release v0.8.0) holds everything through §21.44, §21.32.4 included (its file links stay Off until
> switched on in the cog), but not the two changes of 2026-10-28: §21.41's move of ⎋ Esc to the Session page alone and
> §21.43's note in a NEW thread; DEV 0.0.1.39 (a Debug build of 64a3a4846 by the build server, since 2026-10-28) holds
> everything through §21.44, those two included; §21.32–§21.32.3 and §21.36 are
> research and design — §21.32.4's route home (Cloudflare, the tunnel, the fastrun relay) is LIVE —, §22 design only. A
> heading or note below that still says NOT BUILT for §21.13.6 or §21.17.4 – §21.25 is older than these builds. **Known bugs, not fixed: §21.21.** **The durable outbox that ends the lost sends and the deleted-topic loop: [MESSAGING_OUTBOX.md](MESSAGING_OUTBOX.md) (designed 2026-11-10), its first part implemented in §21.50 (NOT BUILT).** One bot per install since 2026-10-17: the DEV
> install polls `@ExampleSessionsDevBot`, the RELEASE install `@ExampleSessionsBot` (the dev bot from 2026-10-16
> 18:50 until then); each token in `K:\source\telegram\<bot>.env`, stored in Windows Credential Manager per profile by the
> cog — never in a profile file; the first bot, `@ExampleFirstBot`, never got Threaded Mode on. Teams, webhooks and external connectors
> are still design only. The user's ask: "We plan messaging apps abstract support for Telegram + Microsoft
> Teams. We will support anything."
> **The user's decisions so far** (quoted in §18): the bot runs inside the running Agentmaster process
> (D1); the Telegram topics are synced to the tabs of every window, idle tabs being the only ones not
> listed (D3); a pinned 🔎 Search topic hosts the Sessions page's search agent (a Sonnet, high thinking)
> and revives old sessions (D24); a topic shows the whole session, every message type configurable and
> able to be disabled, default or verbose (D19); a message sent in a topic is ENQUEUED, never a steer
> (D8); Claude Code only for now (D23); a message is exactly a prompt, except Claude Code commands that
> leave no record in the session (D22); most of the tab's right-click menu runs as `/slash` commands,
> the non-destructive ones plus `/restartsession` (D22); every message in a topic is silent except the
> turn's final message (D5). A message gets into a session through the session link of
> [`MOD_LINK.md`](MOD_LINK.md) (designed the same day) where the session has it, else by the typed path
> (§2.4). Platform facts were checked on 2026-10-15/16 in each platform's own
> documentation (Telegram's and Claude Code's pages read in full; Microsoft's through searches of its
> pages) unless a line names a third-party source or says "from memory" (§20). Decisions: §18. What must
> be measured before any code: §19.

## 0. Summary

**What it is.** One Telegram bot, run by Agentmaster itself, turns the bot's private chat into a remote
Agentmaster: **one topic per tab** of every window (idle tabs excepted), each topic showing its whole
session live, and a pinned **🔎 Search** topic that finds any session ever run and brings it back. In a
session's topic you see what the session is doing, you queue prompts for it, you answer its questions,
and you run its tab-menu actions as `/slash` commands. Only a turn's final message makes a sound.

**The picture.**

```
Agentmaster.exe  (one process per profile; runs the bot — D1)
 ├─ engine: registry · scanner · scheduler · observer · unread census           (exists)
 ├─ FleetLink (new): topic sync · transcript follower · intents · authorization · redaction
 ├─ Messaging hub (new): connections · outbox + pacing · topic map · tokens · renderers
 ├─ the Search agent (exists: SessionSearchAgent on the agent harness; a Sonnet, high thinking)
 ├─ connectors (new, worker threads): Telegram · Teams Lite · Teams Bot · Webhook
 │    └─ child processes it starts: external connectors (JSON-RPC over stdio) · cloudflared (Teams)
 └─ into each session: the session link (MOD_LINK.md: submit / command / abort, exact events),
      else the typed path (SubmitPrompt, the draft swap)              ⇄ claude.exe ×N on their tabs

Telegram, the bot's private chat (Threaded Mode):
 📌 🔎 Search                 ← the agent: find, wake, resume, fork; fleet commands
    Agentmaster/feature        ← tab in window 1, Running      (topic = the whole session)
    proxmox                    ← tab in window 2, Waiting for you
    NumSharp/perf              ← tab in window 1, Needs approval (a question as buttons)
    (idle tabs: no topic — Search wakes them)
```

**Four platform facts shape it (verified 2026-10-15/16):**

1. **Telegram needs no public address, and its private-chat topics were made for AI bots** ("Topics in
   Private Chats keep separate projects or support cases organized – improving on established web-based
   AI chat UIs", Bot Features). A bot reads its messages by long polling; since Bot API 9.3–9.5 its
   private chat holds topics and streamed drafts. Only one reader may poll a bot: Agentmaster needs a bot
   of its own (not the homelab's `@example_homelab_bot`), one per install.
2. **The whole chat shares about one message per second** (all topics together, "in a single chat"), so
   a live mirror of many busy sessions is paced: one work-log message per turn edited as the turn runs,
   one final message, a pinned card per topic (§6.6).
3. **Telegram keeps a bot's incoming messages 24 hours.** The bot lives inside Agentmaster, so it is
   offline while Agentmaster is closed; messages sent meanwhile are handled at the next start under a
   backlog rule (§4.3).
4. **Claude Code's own remote features are per session** — Remote Control (the Claude app, claude.ai
   logins only, never presets) and channels (a research preview whose custom channels ask for a
   confirmation at every launch). Agentmaster's bot is fleet-wide and built on Agentmaster's own states,
   queue and tabs (§2.2–§2.3). Teams has no two-way path without a public HTTPS endpoint (§3.2); it gets
   alerts first.

**What a topic can and cannot carry** (§5–§7, §10.4): everything that is conversation or control — the
card, every message type, queued prompts, Claude Code's recorded commands, the tab's actions, questions
as buttons, the lifecycle. Not the terminal's screen-only parts (a text snapshot stands in), not
keyboard-only actions, not a large busy fleet mirrored without pacing, and nothing while Agentmaster is
closed.

**Build order (§17):** P0 measurements → P1 topics synced to tabs + the whole session at the default
level + queued prompts → P2 questions as buttons, pin, the tab commands → P3 every message type
configurable, backfill, the activity draft → P4 the Search agent and revive → P5 Teams alerts + webhooks
→ P6 Teams bot → P7 external connectors.

## 1. Goals and non-goals

**Goals**

- **G1 — Every working tab in the pocket.** Each tab of every window whose session is not idle has a
  topic; the topic list IS the working fleet.
- **G2 — The whole session.** A topic shows the session as it happens — prompts, replies, tool calls,
  results, agents, questions, markers — each type on, off, default or verbose (§6.3).
- **G3 — Act like at the PC.** A message is a prompt (queued, never a steer); a `/command` is either
  Claude Code's or the tab menu's; a question is a set of buttons. Every action goes through the seams
  the app's own buttons use (the delivery gate, the draft swap, the verified press, the runner's holds).
- **G4 — Find and revive.** The 🔎 Search topic finds any Claude Code session and wakes, resumes or forks
  it back into a tab — and so into a topic.
- **G5 — Quiet unless done.** Everything is silent except a turn's final message.
- **G6 — Safe.** Only the owner can act; stale buttons, old backlog messages, secrets and hostile input
  are each handled by a rule (§9, §16). Managed sessions run with `--dangerously-skip-permissions`: a
  remote prompt is remote code execution on this PC.
- **G7 — Any messenger later.** The same model through a contract (§12); Teams first among the others.

**Non-goals (version 1)**

- **N1** Codex and any non-Claude agent (D23); sessions that are not in a tab.
- **N2** Sharing the fleet with other people (one owner per connection).
- **N3** Mirroring the terminal's pixels; `/screen` sends its text. *(§21.24: 🖼 Screen Image draws ONE still picture of the
  screen from its cells, on request — not a mirror. §21.39: 📜 All Screen draws the WHOLE conversation, from its transcript,
  as tall pictures in Claude Code's look.)*
- **N4** Any always-on helper or cloud service: the bot runs in Agentmaster (D1).
- **N5** Voice and files from the phone into a session (later, §7.6).

## 2. What exists already

### 2.1 In Agentmaster — what this design reuses

| Need | Existing piece | Where |
|---|---|---|
| Which tabs exist, in which window, with which session | `_claudeTabs` per window, the registry's live sessions with their tab tokens (`LiveTabBindings`) | `TerminalPage.h`, `SessionRegistry.h` |
| Idle, and the decay to it | The state machine; `ShouldDecayWaitingToIdle` (an unread or Mark-Unread session never decays); `waitingForYouTimeoutMinutes` | `SessionScanner.h`, `SessionModels.h` |
| Wake an idle session | The tab menu's and board's **Move to Waiting-for-you** (and **Move to Idle/Done**) | `Tab.cpp` `_triageMoveMenuItem`, the board |
| Follow the conversation as it grows | The scanner's transcript tail (`ParseTranscriptDelta`); the turns renderer and its five levels (`TranscriptTurns`, the Copy ▸ Transcript levels) | `SessionScanner.{h,cpp}`, `TranscriptTurns.{h,cpp}` |
| Send a prompt safely | `SessionRegistry::SubmitPrompt` — the one send seam: delivery gate, draft swap, verified placement, Enter-retry, lost-send verdict, invisible-character sanitize | DELIVERY.md, PENDING_INPUT.md §9 |
| Queue and run | The Prompt Queue + `Scheduler::DecideAdvance` (dormant gate, settle hold, question guard with `kAnswersQuestionOk`, global pause, interrupt hold) | DELIVERY.md §14–§17 |
| Read the box or a menu | `ControlCore::ReadPendingInputDraft`, `IsMenuOptionCaret`, `pendingBoxState`, the remembered draft `pendingInput` | PENDING_INPUT.md |
| The tab's right-click actions | The tab menu (Rename, Change tab color, Copy ▸, Mark Unread, Move to Waiting-for-you / Idle, Favorite, Tags, Activate, Fork session…, New Session Here…, Restart session, Deactivate ▸, Close ▸, …) and the per-window sinks that reach the hosting window | `Tab.cpp`, `Engine.h` |
| Search every session | `SessionSearchAgent` on the agent harness (the Sessions page's AI search; thinking levels low → max — no off since 2026-11-01: it fails every request on Claude Code 2.1.310) and, when On, the session database's tools | SESSIONS.md §9, SDK_HARNESS.md, SESSIONS_DB.md |
| Resume, fork, start | `_RestoreArchivedSession`, `_ResumeSessionFromDisk`, `_ForkSessionFromDisk`, `_ForkManagedSessionById`, the launch seam | `TerminalPage.AgentSessions.cpp` |
| Durable per-session flags | `SessionStore` (the `favorite`, `tags` keys) | `SessionStore.h` |
| Secrets, HTTPS, JSON | Credential Manager helpers (`LaunchPresetsOs.h`), WinHTTP (`Updater.h` `HttpsGet`, already in `TerminalApp.dll`), nlohmann-json | |
| Child processes that die with the app | The agent harness's kill-on-close job | `ClaudeSdkProcessWin32.cpp` |
| Logs and failures | `AppendStateLog`, `[nav]`, Rule #18 | CLAUDE.md |

### 2.2 In Claude Code: Remote Control (verified 2026-10-15)

`claude --remote-control` or `/remote-control` connects ONE local session to claude.ai/code and the
Claude app ("each interactive Claude Code process registers one remote session"); pushes for questions
and permission prompts; skipped while a `CLAUDE_CLIENT_PRESENCE_FILE` marker exists. Claude.ai plans
only, and only when `ANTHROPIC_BASE_URL` is `api.anthropic.com` — never for an Agentmaster preset session.
It has no fleet view, no Agentmaster states, no queue, no tabs. Agentmaster can keep the presence file
in step with the user at the PC (D17).

### 2.3 In Claude Code: channels (verified 2026-10-15)

An MCP server that claude spawns, pushing `notifications/claude/channel` events into ONE session ("events
queue into the session and are processed in order"), optionally relaying tool-permission prompts. Research
preview: custom channels need `--dangerously-load-development-channels`, which asks for a confirmation at
start — an unanswerable modal in a managed launch. Not used: the session link (§2.4) is the in-session
route this design uses instead (D16).

### 2.4 The session link (MOD_LINK.md, designed 2026-10-16 — nothing built)

A mod, `agentmaster-link`, loaded into every session Agentmaster launches, reporting the session's own
events to Agentmaster and acting through Claude Code's API ([`MOD_LINK.md`](MOD_LINK.md)). For this
design it is the better route into a session, wherever a session has it:

| This design needs | Through the link | Without it (typed path) |
|---|---|---|
| A queued prompt, never a steer (D8) | `submit` → `$.prompt.submit({text, asUser: true})`, which "starts a turn of its own after the running turn and its Stop hooks" — D8 by construction; an `ack` when the turn starts | Prompt Queue + `SubmitPrompt` (delivery gate, draft swap, Enter rescue) |
| Claude Code's slash commands | `command` → `$.command.run` | typed like a prompt |
| `/interrupt` | `abort` → `$.turn.abort` | one Esc through the hosting window |
| What it is doing, and the turn's end (the final message) | exact `turn.start` / `turn.complete {reason}` / background work / `session.compact` events | the scanner's states and the transcript tail |
| Questions and plans | `tool.call` on `AskUserQuestion` / `ExitPlanMode`, carrying the questions | the transcript's pending `tool_use` + the screen's menu; since 2026-10-19 a question (its previews and notes included) is designed through a `PermissionRequest` hook that carries the questions and takes the answer, with no mod ([`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md), measured on 2.1.291); plans keep §7.4 |
| The settle before a queued send | 3 s (linked states do not flap) | 40 s |

The transcript stays the record either way (MOD_LINK §13), so a topic's mirror always follows the
transcript; the link changes how fast and how exactly the topic learns the state, and how a message gets in.
A prompt with an image keeps the typed path (a plugin's submit carries text only).

### 2.5 Prior art (seen 2026-10-15/16)

- Telegram's own pitch for private-chat topics and streamed replies to AI bots (Bot Features; the
  October 2025 announcement: "especially useful for AI chatbots").
- Agent frameworks that map one topic to one session (OpenClaw; Hermes Agent: "each topic becomes an
  isolated workspace with its own conversation history").
- OpenClaw's Teams connector issues about Teams streaming (a reason to edit, not stream, on Teams).
- matterbridge (unmaintained since v1.26.0, 2023-01-29: not a dependency); Apprise (alerts, not re-checked).

## 3. The platforms

### 3.1 Telegram (Bot API 10.3, 2026-08-24)

| Fact | Detail | Use here |
|---|---|---|
| Receiving | `getUpdates` long polling (`timeout`, `offset`, `allowed_updates`); not while a webhook is set | §10.2 |
| Retention | "Incoming updates are stored on the server until the bot receives them … not kept longer than 24 hours" | The backlog rule (§4.3) |
| One poller per bot | A second concurrent `getUpdates` gets `409 Conflict` (known behavior; not on the API page) | A bot per install, a per-token lock |
| Topics in a private chat | 9.3: `has_topics_enabled`, `message_thread_id` / `is_topic_message` for private chats; 9.4: `createForumTopic` in private chats, `allows_users_to_create_topics`; turned on in the BotFather Mini App → Threaded Mode (third-party docs) | The topics (§5) |
| How clients start topics | In Threaded Mode a non-reply message from the main view starts a new topic by itself, with an implicit name the bot should replace (`is_name_implicit`; Telegram-iOS #2236) | §5.1 |
| Topic verbs | Name 1–128; `icon_color` one of six, set ONLY at creation; `editForumTopic` (name, icon emoji); `deleteForumTopic` ("along with all its messages"); per-topic pins (`unpinAllForumTopicMessages`); no close in private chats (supergroups only) | §5.2, §10.4 |
| What a bot cannot see | No method lists topics; no update for a deleted topic | Agentmaster's topic map (§4.4) |
| Drafts | `sendMessageDraft` (private chats, `message_thread_id`), "an ephemeral 30-second preview", `can_stop` (10.3) | The activity draft (§6.2) |
| Chat actions | `sendChatAction` (typing…) in a private-chat topic; lasts "5 seconds or less" | §6.2 |
| Buttons | `callback_data` 1–64 bytes; `style` danger (red) / success (green) / primary (blue) — no color of their own, the app picks the shades; copy-text buttons (1–256 characters) | Tokens (§7.5), copy actions (§7.3), the title chips (§21.15) |
| Reactions | `setMessageReaction`: "as non-premium users, bots can set up to one reaction per message"; allowed emoji include ✍ 👀 👨‍💻 👍 👎 | The status of a queued message (§7.1) |
| Text | 1–4,096 characters; HTML with `pre`/`code`, `blockquote expandable`, `tg-time` | §10.4 |
| Rich messages | 10.1+: `sendRichMessage` with tables, details, lists; 10.3: buttons INSIDE the text (`<tg-button>`, a look each); `editMessageText` turns a classic message into a rich one and back | Claude's Markdown (§21.11); the title chips (§21.15) |
| Checklists | `sendChecklist` is "on behalf of a connected business account" only | Claude's to-do list as a text checklist |
| Files | Upload 50 MB (photos 10 MB); download 20 MB | Transcripts, diffs, outputs as files |
| Deleting | Bots may delete their own and the user's messages in a private chat within 48 h | The PIN message (§9.3) |
| Limits (Bots FAQ) | "In a single chat, avoid sending more than one message per second" (bursts, then 429 with `retry_after`); 20 per minute in a group; ~30 per second overall | §6.6 |
| Privacy | Bot chats are cloud chats (Telegram's design) | §9.6 |

### 3.2 Microsoft Teams

| Fact | Detail |
|---|---|
| Bot SDKs | Bot Framework SDK out of support 2025-12-31, archived 2026-01-05; successors: Microsoft 365 Agents SDK, Teams SDK 2.1 (2026-09-28) — the REST protocol is enough here |
| How a bot receives | Teams → Azure Bot Service → `POST https://<public host>/api/messages`; "the endpoint must be publicly reachable" |
| Registration | Single-tenant (multi-tenant creation deprecated 2025-07-31); work or school tenants only; **Upload custom apps** needed; a bot must be part of a Teams app |
| Polling | Graph: "poll a resource … only once per day" |
| Messages to yourself | `48:notes` posts as you — no alert; "Teams as a log file" breaks the terms |
| One-way alerts | Workflows webhooks (Office 365 connectors retired 2026-05-18…22, MC1181996) |
| Limits | 7 / 1 s, 60 / 30 s, 1,800 / h per conversation; 50 RPS per app per tenant; ~100 KB per message; streaming 1:1 only, 2 minutes per stream |
| Threads | A 1:1 chat has none; a Team channel has a thread per post (the topic model's equivalent, §11) |

### 3.3 Other platforms: dial-out or push-in

| Platform | Inbound | Threads | Checked |
|---|---|---|---|
| Slack | dial-out (Socket Mode WebSocket, ack in 3 s, ≤ 10 sockets) | message threads | 2026-10-15 |
| Discord | dial-out (Gateway; Message Content intent) | threads, forum channels | 2026-10-15 |
| Matrix | dial-out (`/sync`) | threads | from memory |
| Signal | dial-out (signal-cli JSON-RPC, local) | none | from memory |
| WhatsApp Cloud API | push-in (webhooks) | none | from memory |
| Google Chat | dial-out possible (Pub/Sub pull) | threads | from memory |
| Email | dial-out (IMAP IDLE) | conversations | from memory |
| ntfy, Gotify, Pushover, incoming webhooks | none / subscribe | none | from memory |

## 4. Architecture: the bot runs inside Agentmaster

### 4.1 The parts

All in the running Agentmaster process — one set per process, shared by every window (Rule #10):

- **FleetLink** (engine, plain C++, one worker thread): keeps the topic set equal to the qualifying tabs
  (§5), follows each listed session's transcript and Agentmaster events into typed items (§6), executes
  inbound intents through the Fleet Control API (§8), redacts every text (§9.6) and authorizes every
  intent (§9.3). Started from `SharedEngine`, like `SessionDbRefresher`.
- **The messaging hub** (engine, one worker thread): the connections, the persistent outbox and its
  pacing (§6.6), the topic map, pairing, action tokens, the renderers.
- **The Search agent**: a `SessionSearchAgent` conversation on the agent harness (§5.4).
- **Connectors** (worker threads): Telegram (a long poll per connection), Teams Lite, Webhook, Teams Bot
  (a loopback listener). They move bytes and authenticate senders; the hub keeps every rule.
- **Child processes** it starts in a kill-on-close job: external connectors (§12.2) and `cloudflared`
  for the Teams bot (§11.4).
- **UI-hosted actions** (answer a menu, read a screen, open a tab, the tab's actions) go to the ONE
  window that hosts the session through per-window sinks (§8.2).

### 4.2 Why inside Agentmaster (D1) — and what replaces a process boundary

The user's decision (2026-10-16). It gains: no second program, no pipe protocol, nothing that can block a
hot swap, direct reach of the registry, scheduler and sinks. It costs, with the answers:

| Cost | Answer |
|---|---|
| Offline while Agentmaster is closed | Telegram keeps updates 24 h → the backlog rule at the next start (§4.3); a Teams message fails in Teams |
| No crash alert from outside | `app.restarted` at the next start, from a dirty-run marker (§4.3) |
| Internet input parsed in the process that types into every session | Hardening H1–H6 |

- **H1** Network work only on worker threads; every thread body and callback wrapped (Rule #18) — an
  exception escaping a `std::thread` ends the process.
- **H2** Bodies capped before parsing (Telegram ≤ 2 MB per `getUpdates` answer, Teams ≤ 256 KB per
  request, an external connector's line ≤ 1 MB); JSON nesting capped; strings capped before use.
- **H3** The sender first: an update from anyone but the paired owner is dropped after reading only its
  sender id.
- **H4** The Teams listener: loopback only, `POST` only, the JWT verified before the body is parsed.
- **H5** A circuit breaker: a connector that throws or keeps failing is stopped and reported.
- **H6** Plugins out of process: external connectors are child processes speaking validated JSON-RPC.

### 4.3 Lifetime

- **Start.** After the registry has loaded: read the connections and their secrets; start the
  connectors; Telegram `getMe` (Threaded Mode on?), the BACKLOG, then the long poll; then the **topic
  sync** (§5.2): topics of tabs that no longer qualify are deleted, missing ones created.
- **The backlog rule (D2).** An update older than 10 minutes when processed: read commands are answered;
  a message for a session is NOT queued silently — "This message is 3 h old — queue it for
  *Agentmaster/feature*?" [Queue] [Drop]; a button press is checked against the current state (§7.5);
  Operate commands never run — the bot asks again.
- **Clean exit.** Flush the outbox (at most 2 s); post "Agentmaster closed — the bot is offline until it
  starts again" in 🔎 Search (optional, off by default); stop the connectors and children; remove the
  dirty-run marker. *(As built, §21.18: the app quits with TerminateProcess and its engine is never
  destroyed, so none of this runs at a quit. The app's LAST window's close stamps `messaging\run.closed`
  instead, and the next start note says the run closed.)*
- **Crash, kill, hot swap.** The marker (`messaging\run.marker`, rewritten every 60 s with the time and
  the version) stays; at the next start 🔎 Search gets "the previous run ended unexpectedly at <time>",
  or "updated to <version>" when the version changed. *(As built, §21.18: EVERY app launch posts the start
  note, with sound — the version and "(was <old version>)" after an update, then "The last run closed at
  <time> · offline <span>" or "⚠ The last run did not close normally … last seen running at <time> · offline
  about <span>".)*
- **Sleep, network loss.** Backoff 1, 2, 4 … 60 s with jitter; poll at once on resume.
- **Two installs.** Release and dev each run their own bot (D13).

### 4.4 Files (all under the active profile, Rule #15)

| File | What |
|---|---|
| `messaging\connections.json` | The connections and their policy (level, message types, idle grace, backfill, routing, quiet hours); edited by the cog, read by FleetLink (authoritative) and the hub. |
| `messaging\<connectionId>\state.json` | Telegram's update offset; **the topic map** (session → `message_thread_id`, card message id, work-log message id, last mirrored transcript position); the 🔎 Search topic id. Written atomically, with the previous copy kept: the Bot API cannot list topics, so this is their only record. |
| `messaging\<connectionId>\outbox.jsonl` | Messages not yet delivered (compacted on start). |
| `messaging\tokens.json` | Live action tokens (§7.5). |
| `messaging\run.marker`, `messaging\present.marker` | The dirty-run marker (§4.3); "present at the PC" for Remote Control (D17). |
| `messaging\status.json`, `messaging\messaging.log` | Connection states every 30 s; the transport log (§14). |
| `harness\telegram-search.json` | The Search topic's agent conversation (its record and digest, SDK_HARNESS.md §6). |
| Windows Credential Manager | Every secret: `Agentmaster:messaging:<profile hash>:<connectionId>:<name>`. Per profile on purpose: two installs must never share a bot. |
| `SessionStore` keys (per session) | `pinned` (§5.3), `topicView` (the topic's message-type overrides, §6.3). |

### 4.5 Who does what

| Job | FleetLink | Hub | Connector |
|---|---|---|---|
| Which topics exist (§5) | ✓ decides | creates / renames / deletes | serializes |
| What appears in a topic (§6) | ✓ typed items, redacted | renders, paces | serializes |
| Notifications (§6.5) | marks the final message | sets `disable_notification` | |
| Sender authentication | | ✓ | reads the sender id first (H3) |
| Authorization, backlog rule | ✓ authoritative | first check | |
| Executing intents | ✓ Fleet Control API | | |

## 5. The chat: topics synced to the tabs

### 5.1 Which topics exist (D3, decided)

- **🔎 Search** — created by the bot at pairing, the first topic; the user pins it at the top of the list
  in the Telegram client (the Bot API has no call to pin a topic; P0-16 checks the clients allow it).
  - **Re-checked 2026-10-17** (the user asked whether the bot can pin it by default, and check once on an
    existing chat that it is pinned), against the live reference and its changelog through Bot API 10.3 of
    2026-08-24. No method pins a topic: the topic methods are create / edit / close / reopen / delete /
    `unpinAllForumTopicMessages` and the General topic's. `ForumTopic` has no pinned field, no method reads a
    topic back, and pinning a topic sends the bot no service message. So the bot can neither pin Search nor
    learn whether it is pinned, and there is nothing to migrate.
  - **A pin the user sets is kept.** The bot never deletes or recreates the Search topic: `/recreate` and a
    `kTopicLayoutVersion` recreation queue only session topics (`orphanThreads`), and only a token for a
    DIFFERENT bot resets `searchThreadId` (that bot's chat is another chat). Production's Search topic is
    thread 22371 (made 2026-10-16 18:50, when @ExampleSessionsBot was still the dev bot), dev's is 25027
    (made 2026-10-17 11:24 under @ExampleSessionsDevBot).
  - ⚠ **A Search topic the user deletes comes back only at the bot's next start, and only on dev** (read from the
    code, not tried; corrected 2026-10-18). Since §21.18 (dev 0.0.1.29) the START NOTE reads its own refused send:
    "message thread not found" sets `searchThreadId` to 0 (`_onStartNoteSent`), the next tick makes a new Search topic
    (`_ensureSearchTopic` makes one while `searchThreadId` is 0), and the note goes there. No other send to Search reads
    that answer (`TgResult::ThreadNotFound` is read otherwise only by the rich-fallback rule and the two topic-delete
    paths), so the Search topic's answers keep failing until the bot starts again: the next app launch, or the bot
    switched off and on in the cog's Messaging tab. Production (0.6.8.21, no §21.18) has only the way back by hand: stop
    the app, set `searchThreadId` to 0 in `<profile>\messaging\telegram\state.json`, start it.
  - **A link that opens Search: the right number exists, and only Telegram Desktop's code opens it** (asked
    2026-10-17, "preferably in the 'all' area"; read from the docs and the three clients' sources, nothing
    built, nothing tried on a device). ⚠ This bullet first said (commit 5e6d1f44d) that the bot's number for
    Search is not the user's. That is wrong for TOPICS. A private chat has two message-id spaces, one per
    account (`api/updates`), but a topic's canonical id is the USER-space id of its creation message, and the
    HTTP Bot API's `message_thread_id` already IS that id. Tested by mtcute (issue #153, layer 223, re-checked
    2026-10-08 on layer 229): `getForumTopicsByID` finds a bot-made topic only by its user-space id, and the
    Bot API's `createForumTopic` returns that id. So 22371 / 25027 are the numbers a link needs. Telegram's
    deep-link page documents topic links only for groups and channels. The clients' current sources:
    - **Telegram Desktop** (`dev`, 2026-10-15): `local_url_handlers.cpp` turns `https://t.me/<bot>?topic=<id>`
      (or `t.me/<bot>/<id>/<id>`) into `tg://resolve?domain=<bot>&topic=<id>`. `showPeerByLinkResolved` hands
      the topic to `showRepliesForMessage` for ANY peer, which opens it when `forumTopicFor(id)` is loaded
      (else, for a non-channel peer, it does nothing).
    - **Telegram Android** (13.0.2, 2026-10-13): `LaunchActivity` reads `topic` / `thread`, but for a user or
      bot it opens the chat (at `post`, if given) and ignores the topic. Its "All" view has two native jumps
      instead. Under the chat's LAST message, when that message belongs to a topic, it adds a "Continue last
      thread ›" button (`ChatMessageCell`: `isAllChats && isBotForum`, `addContinueThreadKeyboard`;
      `ChatActivity` → `topicsTabs.selectTopic`). While scrolling, a floating topic header shows, and tapping it
      selects that topic.
    - **Telegram iOS** (2026-10-07): `UrlHandling.swift` reads `topic` / `thread`, but for a non-channel peer
      the link ends as a plain message link into the chat.
    - A Search message in "All" never gets the tappable topic label of a group's "View as Messages": on
      Android that label needs `isForum`, which is false for a bot chat.
  - **What can be built from that (nothing built yet, nothing tried on a device):**
    - A **URL button** `https://t.me/<bot>?topic=<searchThreadId>` on a message in "All" (or anywhere). Telegram
      Desktop's code opens Search from it; Android and iOS open the bot chat only. BUILT since §21.16: the pinned
      directory's chips are such buttons, in the form `https://t.me/<bot>/<id>?topic=<id>`. ⚠ Read again for it:
      Android does not even open the chat — for the bot chat that is open already it only calls `setBotUser`.
    - A **`/search`** command, or a card button, that makes the bot post one line IN Search. It does three
      things. That line becomes the chat's last message, so Android's "All" view puts "Continue last thread ›"
      under it, one tap into Search. This lasts only while it stays the chat's newest message: the next post in
      any topic takes the button over, which on a busy chat is seconds. Telegram lists topics by their newest
      message (§21.8), so Search also moves
      to the top of the list, under the user's own pins. And tapping the line's notification, if it is not
      silent, should open Search on every client.
    - Both together: the post in Search carries the URL button, which covers Desktop and Android.
  - **How "All" takes a typed message:** both bots
    report `allows_users_to_create_topics: true` (getMe, 2026-10-17), so in the "All" view every message the
    user types becomes a NEW topic ("Type any message to create a new thread", `api/forum` → Bot forums). A
    `/search` typed there arrives in its own fresh topic, which the bot can delete as it answers. BotFather's
    "Disallow users to create new threads" makes "All" (the General topic) take messages directly, but it also
    stops the user from creating, editing and deleting topics (`BOT_FORUM_CREATE_FORBIDDEN`); whether it also
    stops pinning one is not documented.
- **One topic per tab** — for every tab, in every Agentmaster window, that hosts a **Claude Code** session
  (managed, or a hand-typed claude Agentmaster adopted), **whose state is not Idle**. Running, Waiting for
  you, Needs approval, Error and Done are listed; **Idle is the only state that is not**. A **pinned**
  session is never Idle (§5.3), so it is always listed. Not listed at all: Codex tabs, shell tabs, an
  unprompted claude with no session id yet, sessions in no tab.
- The topic's name is the tab's title (Rule #11: one title); its color is the nearest of Telegram's six
  topic colors to the tab's color, fixed when the topic is created (Telegram cannot change it later).
- Topics are ordered by Telegram (most recent activity first); the tabs' order is not reflected.
- **A topic started in Telegram** — in Threaded Mode a message sent from the chat's main view starts a
  new topic by itself (§3.1). Such a topic asks for a folder and starts a new session there (D20); its
  first message becomes the session's first prompt; the topic is then bound to the new tab and renamed
  to its title. A new topic whose first message is a 🔎 Search command is answered in 🔎 Search and
  deleted.
- An optional routing filter per connection (all tabs by default; favorites, tags or folders) narrows
  the list.

### 5.2 A topic's life

| On the PC (tab, session) | In Telegram |
|---|---|
| The session first leaves Idle (its first prompt; a wake; a revive) | Its topic is created: the pinned card, then the backfill (§6.7), then the live mirror |
| It becomes **Idle** (the 60-minute decay of a read Waiting session; Move to Idle/Done; a restore that normalized it) | The card turns to "💤 Idle — leaves the list at 14:32" with [📌 Pin] and [Wake]; after the **idle grace** (D25, default 10 min) the topic is DELETED, with its messages (Telegram cannot hide or close a private-chat topic). As built (§21.31): the chat's main view then gets one silent line, "💤 🟧 title is idle — its topic left the list. /idle in 🔎 Search wakes it." |
| It leaves Idle within the grace | It stays; the card goes back to normal |
| Woken again later (Move to Waiting-for-you at the PC, or Wake / Revive from 🔎 Search) | A new topic, rebuilt by the backfill (§6.7) |
| Renamed (F2, the tab menu, the Explorer, or `/rename` in the topic) | `editForumTopic` renames the topic |
| Tab color changed | Nothing (a topic's color is set at creation only) |
| Moved to another window | Nothing |
| `/clear` (a new conversation in the same tab) | The same topic continues the tab: a marker "— /clear: a new conversation —" |
| Restarted / Deactivated / Activated | The same topic; a marker; a deactivated tab keeps its state, so it stays listed unless Idle |
| Forked, or a new session in the same folder | A new tab → a new topic when it leaves Idle (at once when started from Telegram) |
| Closed (archived; a session that was Waiting for you closes as Idle, §21.45) | The topic is deleted at once — as "closed", never through the Idle card or the idle notice |
| Agentmaster closed and reopened | Topics stay in Telegram; at start the sync keeps the topics of the tabs that still qualify (restored Waiting / Needs approval / cut-off Error sessions) and deletes the rest |
| The user deletes a topic in Telegram | Nothing happens to the session; the next message for it fails, and the topic is created again (topics = tabs) *(As built, 2026-10-18: NOT made again — a known bug, §21.21: the record stays and every post into the thread fails until the session goes idle or closes. The Search topic: §5.1.)* |

**Reading on the phone counts.** Any action in a topic (a message, a button, a command) marks the session
read on the PC — its flash ring and unread count clear — so the 60-minute Waiting → Idle decay works for a
session handled only from the phone. (Merely viewing a topic cannot be seen: bots get no read receipts — confirmed 2026-10-22, §21.36.)

### 5.3 Pin: never idle (a new engine feature)

- **What it is:** a durable per-session flag, `pinned` (a `SessionStore` key, like `favorite`). A pinned
  session never decays to Idle (`ShouldDecayWaitingToIdle` refuses), and wherever it would land in Idle (a
  restore's normalization, a resume, Move to Idle/Done) it is held in **Waiting for you** instead — the
  state the **Move to Waiting-for-you** button sets. So a pinned session's topic never leaves the list.
- **Where:** `/pin`, `/unpin` in its topic; [📌 Pin] on its card, on the Idle card and on 🔎 Search's
  results ("Revive 📌"); **Pin (never idle)** / **Unpin** in the tab's right-click menu and the board
  card's menu, beside Move to Waiting-for-you; a small 📌 beside the tab's status dot (D32).
- **Unpinning** lets the normal decay resume from that moment.
- **Not the side panel's Pin to Top** (SIDE_PANEL.md §2j, 2026-11-06): that one only orders the side panel's cards and
  draws a pushpin on them (`SessionInfo::sidePanelPinnedAtUnixMs`, its own key) — the user chose it SEPARATE from this
  pin. Neither sets, reads or shows the other: `/pin` neither moves nor marks a card, and a card pin never holds a session
  in Waiting for you.

### 5.4 🔎 Search: find, wake, revive (D24)

- **2026-10-17, later (in DEV since 0.0.1.28, 2026-10-18 00:06 — the build of 570f5f9c3; not in production;
  `SESSIONS.md` §9.14):** the agent also gets the **tabs** server —
  `list` (every window and its tabs), `resume` / `fork` (a session as a tab after a chosen tab; with more
  than one window open the call refuses until the user names a window, which from a phone the agent must
  always ask) and `deactivate` (ONE tab, only on the user's explicit request) — and the three-part system
  prompt (`# Instructional Behaviors`, `## Tools`, `## Workflow Guidelines`): it tells its plan ("I'll 1.
  … 2. … 3. …"), which the bridge (`MessagingSearchBridge.cpp`) puts ABOVE the answer, and replies
  descriptively instead of in one verdict sentence. It takes the session database's tools only when the
  mode is On AND the service can start (`SearchDatabaseProfileIfUsable`); a phone's resume / fork opens a
  background tab.
- **The agent:** the Sessions page's search agent — `SessionSearchAgent` on the agent harness, Sonnet 5.6,
  its tools (`search`, `grep`, `read`, `show` since 2026-10-17; the session database's tools and `read`
  when that is On) and system prompt — at
  **high** thinking (the harness's live thinking level, set in the cog and applied to the running
  conversation). Its own conversation (`harness\telegram-search.json`), so a search from the phone does not
  move the PC page's list (D24, decided). Parked after 10 idle minutes like the page's.
- **One conversation for the whole app, which the user can only clear** (the user's rules, D24 and D33,
  2026-10-16): like the page's `sessions-search`, `telegram-search` is ONE conversation per process, made
  on first use and kept for the process; a stop and a start of the bot reattach to it, and its record makes
  it carry on after an app restart. It is **not a session** (no transcript, `--no-session-persistence`): it
  is never a search result, and nothing wakes, resumes, forks or pins it — a session's `/commands` sent in
  🔎 Search are refused with that explanation. **Clearing it** is `/clear` or `/reset` (in this topic only:
  in a session's topic they stay Claude Code's own commands for that session) or the **⊘ Clear** button
  under every answer — the page's crossed circle.
- **A message in 🔎 Search is a request** ("the session where I fixed the tab drag crash"); follow-ups
  refine it, as on the page. The agent READS every session before it shows it, and can grep the
  conversations' full text (the user's choice of 2026-10-17; `SESSIONS.md` §9.12). Its answer arrives as one
  message (the final message: it makes a sound) in the user's **evidence-card** format ("C1", §21.10): the
  agent's one VERDICT sentence ("Two sessions are about releasing Agentmaster."), then one **card** per
  session — its number, a glyph for where it stands (📦 closed · 💤 idle tab · 💬 has a topic) and its title;
  a line with its folder, the day it was last active and how many prompts it had; and **one quote**, the
  evidence the agent saw when it read it (its `why`: "You asked: …", or Claude's words, or what the session
  shows):

  ```
  Two sessions are about releasing Agentmaster.

  1 📦 Release v0.7.9
  Agentmaster · 11 Oct · 14 prompts
  ┃ You asked: "cut v0.7.9 as a pre-release and publish the draft"
  ```

  Its buttons **pick a session** (D34): one number per card (at most 10; a longer list says how many more),
  then ⊘ Clear. A pick opens a second message, the session's **action menu**: the card in full — the whole
  folder and the branch, when it ran ("11 Oct 14:02 → 16:40") and its prompts, the same quote, where it
  stands now in words — and **the buttons that fit where it stands** (§21.38, the user's report of 2026-10-23:
  a session that is open in a tab is never offered ▶ Resume, which means "open it"):

| Where it stands (its glyph) | The menu | What the first button does |
|---|---|---|
| 📦 Closed (on disk only, or no tab) | [▶ Resume] · [⑂ Fork] [✕ Cancel] | opened into a tab without taking focus (the window: D27), held in Waiting for you so its topic appears; the tab stays dormant until its first queued message starts it |
| 🌙 In a tab, deactivated (its claude is not running: the tab was deactivated, or restored and never entered), no topic | [▶ Activate] · [⑂ Fork] [✕ Cancel] | its claude starts in place (the tab menu's **Activate Tab**: nothing changes on the PC's screen), and it is held in Waiting for you, so its topic appears |
| 🌙 In a tab, deactivated, with its topic | [▶ Activate] [💬 Go to topic] · [⑂ Fork] [✕ Cancel] | its claude starts in place |
| ⏹ In a tab whose claude exited (Done) | the same as the row above | its claude starts again in its tab, in the same conversation (the tab's restart), and it is held in Waiting for you |
| 💤 In a tab, idle (its claude runs), no topic | [⏰ Wake] · [⑂ Fork] [✕ Cancel] | woken (the tab's **Move to Waiting-for-you**); its topic appears |
| 💬 Listed (its claude runs, it has its topic) | [💬 Go to topic] · [⑂ Fork] [✕ Cancel] | its topic goes first in the thread list (the directory dot's way, §21.16.7) |

  No button of the menu pins (the user's "Remove the pin overloads", 2026-10-23: the ▶ Resume 📌 of §21.7 and the 📌
  twins went): a session is pinned in its own topic (`/pin`, the card's 📌 Pin). ⑂ Fork makes a fork in a new tab
  (and so a new topic) — never pinned: **no fork-and-pin** (the user's rule). ✕ Cancel deletes the menu. The state
  is read again at the tap, so a session that changed since the answer does what it does now: ▶ Resume, ▶ Activate
  and ⏰ Wake all make it usable from here (a session closed since the menu is resumed, one whose tab was entered at
  the PC since is only woken). A pick is stateless (it opens a fresh menu, also after a restart); the menu's actions
  are single-use and expire (M5).
- **Fleet commands in 🔎 Search:** `/idle` (the idle tabs, each with [Wake]), `/board` (counts per
  state), `/newsession <folder> [model] [-- first prompt]` (a new tab + topic), `/pauseall`,
  `/resumeall`, `/status`, `/clear`, `/help`. As built (§21.19), from ANY topic: `/search <words>` sends a search
  here (the request and its answer land in this topic), and `/search-tab` (the "/" menu lists it as `/search_tab`)
  puts this topic first in the thread list.
- **App notes** land here: started, the previous run ended unexpectedly, updated, closed (§4.3). As built: the
  START NOTE of every launch, with sound (the version, how the last run ended, how long the bot was gone —
  §21.18), and the recreation and history-replay notes (§21.8, §21.9).

## 6. Inside a session's topic: the whole session

### 6.1 The card

The topic's pinned message, edited in place:

```
📌 Agentmaster/feature
🔵 Running 3m · Bash: npm test (1m 12s)
K:\source\Agentmaster · agentmaster · Opus 5.5 · high · ctx 182K / 1M
Runner Paused · queue 2 — next: "also update the docs"
✎ unsent at the PC: "and then rebase onto…"
[Queue ▸] [Runner ▸] [Screen] [Transcript] [📌 Unpin] [More ▸]
```

**More ▸** opens the tab's actions as buttons (the same set as the `/commands` of §7.3).

As built (§21.18): the runner line is left out while it is the common default — an Auto runner, nothing
queued, no global pause; a Paused runner, the global pause or a queued prompt brings it back as above.

As built (§21.24): the buttons are two PAGES, two buttons a row. **Main**, every card's default: [⚙️ Session], and beside it
[🔄 Restart Session] only for a session in Error or one whose claude exited, or [▶ Reactivate] for a parked tab.
**⚙️ Session** turns the keyboard into the Session page: [⑂ Fork] [🆕 New Session] · [🔄 Restart Session] (+ [🔧 Resume
Session] in Error) · [⏸ Pause runner / ▶ Runner auto] [📋 Queue] · [📌 Pin / Unpin] [📄 Transcript] · [🖥 Screen Text]
[🖼 Screen Image] · [📜 All Screen ▸] (§21.39: it opens a third page, the level picker) · [◀ Back]. **More ▸** stays the
`/commands` (§21.2).

As built (§21.26): the STATE line comes first ("🟡 Waiting for you since 08:21", a 📌 at its end for a pinned session) and
the title second ("📌 🟦 title", a chip in a rich card); every other line keeps its order under the title.

As built (§21.27): the place line reads "/source/Agentmaster · agentmaster · opus-5-5 · max · 427K". A cut folder has no "…",
the model has no leading "claude-", and the context size has no "ctx" label.

### 6.2 What it is doing, or whether it is idle

- **The card's state line** — the state, since when, and while Running the current step ("Bash: npm
  test"), updated on every state change and at most every 30 s while Running (§6.6). A linked session's
  state comes from the link's exact events (`turn.start`, `turn.complete {reason}`, background work,
  compaction); an unlinked one's from the scanner, as today.
- **The activity draft** — while the session runs, a streamed draft at the bottom of the topic
  (`sendMessageDraft` with the topic's `message_thread_id`) shows the current step and the text being
  written, refreshed every 10–20 s (a draft lives 30 s); at the turn's end it is replaced by the final
  message. A draft is a preview, not a message: no notification, no history (P0-18). Plus Telegram's
  "typing…" (`sendChatAction`) while a tool runs.
- **Idle** — the Idle card of §5.2 during the grace, then no topic.
- **Dormant** (a restored or deactivated tab whose claude is not running) — "⏸ parked: a queued message
  starts it" on the card.

### 6.3 Every message type, configurable (D19)

Each type is **Off**, **Default** or **Verbose**, set per connection (with a preset) and overridable per
topic. The presets are the Copy ▸ Transcript levels, so a topic at *Default* reads like Copy ▸ Transcript
▸ Default.

| Group | Type (id) | Default | Verbose |
|---|---|---|---|
| Prompts | `prompt.pc` — typed at the PC | the text, marked ⌨ | + the time and attachments |
| | `prompt.queue` — sent by the runner | the text, marked ⚙ | + the queue item and attempt |
| | `prompt.topic` — sent from this topic | your own Telegram message, its status as a reaction (§7.1) | + a "sent at" line |
| | `prompt.midturn` — typed at the PC while it worked | the text, marked "(mid-turn)" | same |
| Replies | `reply.final` — the turn's last text | the full text (expandable past 3,500 characters; a file past 4 chunks) | same |
| | `reply.remark` — text between tool calls | one line in the work log | the full text |
| | `thinking` | Off | the thinking text, where the transcript holds it |
| Tools | `tool.bash` | the command line in the work log | + exit code, duration, the output (first 20 lines; the rest as a file) |
| | `tool.read` | the path | + the range |
| | `tool.edit` | the path and "+12 −3" | + the diff (a file when long) |
| | `tool.write` | the path and size | + the content (a file when long) |
| | `tool.search` (Grep, Glob) | the pattern | + the match count and first matches |
| | `tool.web` (WebFetch, WebSearch) | the URL or query | + a result summary |
| | `tool.mcp` | server · tool | + arguments and result |
| | `tool.todo` (TodoWrite) | the checklist (☐/☑), one message edited in place | same |
| | `tool.other` | the tool's name | + its input |
| | `tool.error` — a failed tool result | the error line | the full result |
| Agents | `agent` — a subagent / Task | its brief and its final report, one line each | + the subagent's turns as a file |
| | `teammate` — teammate messages | one line | the full text |
| | `background` — task notifications, background shells | one line | the full text |
| Interactive | `question` — `AskUserQuestion` | the question with buttons (§7.4) | + the options' descriptions |
| | `plan` — `ExitPlanMode` | the plan (expandable) with the approval buttons | same |
| | `permission` — a tool permission prompt | the tool and description with buttons | + the input preview |
| Markers | `command` — a slash command and its output | `/compact` + the output's first line | the full output |
| | `compaction` | "— compacted 412K → 38K —" | + the summary text |
| | `clear`, `rewind`, `restart`, `interrupt` | a one-line marker | same |
| | `api.error` | the error (status, message, a usage limit's reset) | + the request details |
| | `attachment` — images and files in a prompt | "🖼 image" | the image itself |
| | `hook` — hook output | Off | the hook and its output |
| Agentmaster | `state` — state changes | the card only | + a line per change |
| | `queue` — queued, sent, failed, reordered | failures only (+ the card) | every change |
| | `runner` — mode changes, backstop pauses | pauses only | every change |
| | `draft` — the unsent draft at the PC | the card only | + a line when it changes |
| | `tab` — renamed, tagged, favorited, pinned, restarted, deactivated | Off | a line each |
| | `delivery` — enter-retry, lost send, reclaim | lost sends only | every step |

**The presets** (D31: the connection's default preset is *Default*):

| Preset | What it turns on |
|---|---|
| Minimal | prompts, final replies, questions / plans / permissions, errors |
| Compact | + slash commands, markers, agents' briefs and reports, the to-do list |
| Default | + every tool call as a line in the work log, remarks, failed results |
| Full | + Bash output heads and durations, diffstats, agents' and background details |
| Max | everything Verbose, thinking and hooks included |

**Per topic:** `/show <type or group> off|default|verbose`, `/level <preset>`, `/show` alone prints the
topic's grid. Stored per session (`topicView`), so a revived session keeps its view.

### 6.4 How a turn is laid out

1. **The prompt** (when it did not come from this topic): ⌨ or ⚙ and the text — silent.
2. **The work log** — ONE message per turn, created at the first tool call or remark and edited in place
   as the turn runs (tool calls and remarks per the type modes, folded in an expandable quote past a few
   lines); it rolls over into a new message past ~3,500 characters — silent (edits never notify).
3. **Verbose items** — diffs, outputs, contents, thinking: separate messages, or files when long —
   silent.
4. **The final message** — the turn's last text (the reply); or what stopped the turn: the question, the
   plan, the permission prompt, the error, "claude exited", "■ interrupted" — **the only message sent
   with sound** (§6.5). It is posted when the session leaves Running for a state at rest: a linked
   session's `turn.complete` with its reason, an unlinked one's state edge after the toast's holds (an
   outlived turn's background work keeps it Running).

### 6.5 Notifications: silent except the final message (D5)

- Every message in a session's topic goes out with `disable_notification` — Telegram: "Users will receive
  a notification with no sound" — except **the turn's final message**, which uses the default: it alerts
  with sound unless the user muted the topic in Telegram.
- Edits (the card, the work log) never notify; drafts are previews (P0-18).
- 🔎 Search: the agent's answer is its final message (sound); app notes are silent except "ended
  unexpectedly".
- Optional, off by default to keep the rule as specified: "silent while I'm at the PC" (D6) — the final
  message goes silent too while the user is present at the PC (unlocked, input in the last 5 minutes),
  since the PC's own toast already rang.

### 6.6 Pacing: one chat, one budget

Telegram allows about one message per second **per chat**, and every topic of the private chat shares it;
edits are paced from the same budget. The outbox serves, in this order:

1. final messages, questions, plans, permission prompts, answers to the user's own commands;
2. new prompts and new work-log messages;
3. work-log edits (normally every 30 s; stretched up to 2 minutes under load);
4. card edits (on state changes; activity lines thinned first);
5. backfill (§6.7) and verbose files.

**Estimate** for 20 listed sessions, each ending a turn every 3 minutes, 8 running at a time: new messages
~0.33/s (prompt + work log + final per turn), work-log edits ~0.27/s, card edits ~0.22/s — ~0.8/s, close to
the budget. So the pacing is adaptive: under load the work log and the card are edited less often, while a
final message never waits behind them. P0-15 measures the real limit (edits may be lenient; drafts may not
count).

### 6.7 Backfill: when a topic is created for a session with history (D26)

> **Decided 2026-10-16 by the user: the whole session as messages** (the alternative below), packed so it fits the
> budget, the user's turns sent as the user where secretary mode works. Built: §21.9.

A topic must show the whole session, but a revived 300-turn session cannot be replayed message by message
within the budget. Recommended:

1. the whole transcript at the topic's preset as one `.md` file (complete at once);
2. the last 10 turns as messages, oldest first, at the backfill's priority;
3. then the live mirror (live items for this session wait until 1–2 are out, so the order holds).

The alternative — every turn as messages, oldest first — keeps the topic's own history complete, at the
cost of minutes for a long session ("rebuilding 120 / 480" on the card meanwhile).

## 7. What you do in a topic

### 7.1 A message is a queued prompt (D8)

Anything you type in a session's topic is exactly a prompt — delivered as if typed into the box, recorded
in the session's queue with the origin `Remote`, sanitized like any paste (DELIVERY.md §15) — and it is
**enqueued, never a steer**: it never reaches a running turn. The one way into a running turn is the explicit `/steer
<message>` (§21.33, the user's request of 2026-10-19): its words go into the box at once, like Send now at the PC.

| The session is | What happens to your message |
|---|---|
| At rest (Waiting for you, Error) | Queued and sent at once (or when the 40 s settle of a session that just came to rest ends) |
| Running | Queued; sent when the turn ends |
| Needs approval (a question, plan or permission prompt is open) | Queued; the bot offers once "Answer the question with this text?" [Answer] — otherwise it is sent after the question is answered |
| Dormant (restored, revived or deactivated: claude not running) | Queued; the tab is started in place without taking focus, and the message is sent once the session is started and settled |
| Done (claude exited) | Queued; [Restart and send] |
| A delivery is in flight | Queued |
| From the backlog (older than 10 minutes) | Asked first (§4.3) |

- **Its place in the queue (D30):** next, ahead of the runner's planned prompts, in the order you sent
  them; delivered at the next ready moment **whatever the runner's mode** (Paused included), not held by
  Pause all (it is your own message, like Send now), and past the question guard (`kAnswersQuestionOk`,
  as the overlay's mail button). The dormant gate, the delivery gate and the settle hold still apply.
- **How it gets in (§2.4):** a linked session receives it as the link's `submit` (`$.prompt.submit`),
  which by construction starts a turn of its own after the running one — never a steer — and never touches
  the input box (the user's draft at the PC is safe); the `ack` marks it sent. An unlinked session gets the
  typed path (`SubmitPrompt`, the draft swap). A message with a photo keeps the typed path.
- **Its status is a reaction on your message** (no extra message): ✍ queued → 👨‍💻 sent, the turn started
  (its echo arrived) → 👎 failed, with a reply giving the reason (lost send, refused, closed) and the runner's mode as
  it then is ("the runner is **Paused**." / "the runner stays **Auto**.": a refused delivery keeps the mode,
  DELIVERY.md §19).
- **Editing** your message while it is still queued replaces the queued text (`edited_message`); once
  sent, the bot answers "already sent — send the change as a new message".
- Removing a queued message: `/unqueue <n>` (Telegram tells a bot nothing about a deleted message). *(2026-11-16: §21.57
  adds a ticket under each waiting message, with ⚡ Steer, 🗑 Delete, ⏫ Move Up and 🔗 Merge on it, plus ↩ Undo, a
  reply of ❌ or ➕, a deleted message left out at its send (checked just before it goes), a live `/queue`, 🔁 Retry ·
  🗑 Dismiss on a failure in place of the 👎 reply, an edit read like a typed message, and left-over messages that wait for
  the runner. The code is in, not built.)*

### 7.2 Claude Code's slash commands (D22)

A `/command` that is not one of Agentmaster's (§7.3) is Claude Code's, and it is a prompt like any other —
queued, then typed into the session — **except** the commands that leave no record in the session. The
user's rule: if, reopening the session, you would not see the command's messages (`/reload-plugins`,
`/reload-skills`, …), it is not sent from a topic. Also refused: the commands that would take the
conversation out of its tab or end it.

| Kind | Commands (from Claude Code's command reference, 2026-10-16) | From a topic |
|---|---|---|
| Prompts and recorded commands | skills and the user's own commands (`/commit`, `/handover`, …), MCP prompts, `/compact`, `/clear`, `/model <name>`, `/effort <level>`, `/fast on\|off`, `/plan <task>`, `/goal`, `/init`, `/review`, `/code-review`, `/security-review`, `/simplify`, `/subtask`, `/deep-research`, `/loop`, `/schedule`, `/add-dir`, `/output-style <style>`, `/advisor`, `/autocompact`, `/color` (Claude's prompt-bar color) | queued and sent |
| No record (TUI-only) | `/reload-plugins`, `/reload-skills`, `/btw`, `/config`, `/status`, `/help`, `/hooks`, `/permissions`, `/memory`, `/mcp` and `/model` without arguments, `/tasks`, `/workflows`, `/diff`, `/rewind`, `/release-notes`, `/skills`, `/theme`, `/tui`, `/keybindings`, `/scroll-speed`, `/terminal-setup`, `/voice`, `/export`, `/copy`, `/heapdump`, `/ide`, `/chrome`, `/login`, `/logout`, `/upgrade`, `/usage-credits`, `/privacy-settings`, `/bug`, `/feedback`, `/install-github-app`, `/install-slack-app`, `/mobile`, `/radio`, `/stickers`, `/passes`, `/powerup`, `/artifacts`, … | refused: "leaves no record in the session — run it at the PC" |
| Take the conversation out of its tab, move it, or end it | `/resume`, `/branch`, `/fork`, `/background`, `/teleport`, `/desktop`, `/stop`, `/exit` (`/quit`); `/cd` (moves the session's folder, which Agentmaster tracks for the transcript and the tab) | refused, with the Agentmaster equivalent where there is one (`/forksession`, `/newsession`) |

- **The table is provisional** — each row is confirmed by P0-19 (run every command in a scratch session
  and read the transcript; and count which commands already appear in the user's own transcripts). It
  ships as a versioned table, viewable and editable in the cog; a command it does not know (a new
  built-in, a plugin's) is sent, since skills, plugins and the user's commands expand into prompts.
- `/cc <command …>` sends a command to Claude Code even when its name is one of Agentmaster's (the refusal
  table still applies).
- A linked session runs the command through the link's `command` (`$.command.run`); an unlinked one gets it
  typed into its box. Either way it waits its turn in the queue like any prompt.

### 7.3 The tab's actions as `/commands` (D22)

The right-click menu of a tab, as commands in its topic — the non-destructive actions, plus
`/restartsession`. Names never collide with Claude Code's (its `/rename`, `/fork`, `/color`, `/stop`,
`/branch` exist; §7.2).

| Tab menu | Command | Notes |
|---|---|---|
| Rename tab (F2) | `/rename <title>` | renames the tab, the topic and the saved title; also passes `/rename <title>` to Claude Code so its own session name (prompt bar, `/resume` picker) matches (D28) |
| Change tab color | `/tabcolor <name \| #hex \| default>` | the topic's color stays (set at creation) |
| Copy ▸ Session Id / Path / Branch / Current Prompt / Launch CLI | `/sessionid`, `/path`, `/gitbranch`, `/draft`, `/launchcli` | a message with a **Copy** button (≤ 256 characters; a code block when longer) |
| Copy ▸ Summary | `/summary` | the session's summary box |
| Copy ▸ Transcript ▸ level, Show Transcript | `/transcript [minimal\|compact\|default\|full\|max]` | a `.md` file |
| Mark Unread | `/markunread` | |
| Move to Idle/Done | `/moveidle` | the topic leaves the list after the idle grace |
| *(new)* Pin / Unpin | `/pin`, `/unpin` | §5.3 |
| Favorite / Unfavorite | `/favorite`, `/unfavorite` | |
| Tags | `/tags`, `/tag <name>`, `/untag <name>` | |
| Activate Tab | `/activate` | starts a dormant tab's claude in place, without focus |
| Fork session… (its dialog's models, presets) | `/forksession [model \| @preset]` | a new tab + a new topic, held in Waiting for you |
| New Session Here… (its dialog's models, presets) | `/newsession [model \| @preset]` | the same folder; a new tab + topic |
| Restart session | `/restartsession` | a confirmation while Running (the turn is cut) |
| Deactivate ▸ Deactivate Tab | `/deactivate` | parks the tab (its claude ends, the conversation resumes on the next message); a confirmation while Running |
| Deactivate ▸ other scopes, Close ▸ (all), Move ▸, Split tab, Close pane, Export text, Find, Open In Explorer | — | destructive, other tabs, layout, or the PC's screen only |

**Not on the tab menu, but the session's own:** `/queue` (the queue, numbered), `/sendnow` (send the next
queued prompt now), `/unqueue <n>`, `/runner auto|paused`, `/takedraft` (queue the unsent draft at the
PC — the overlay's mail button), `/screen` (the visible terminal text, redacted), `/show`, `/level`
(§6.3), `/interrupt` (stops a running turn, with a confirmation — D29: the link's `abort` →
`$.turn.abort` in a linked session, one Esc through the hosting window otherwise), `/help`. Telegram's "/"
menu (`setMyCommands`, one list for the whole chat) lists these. As built (§21.19), in every topic: `/search
<words>` (a search sent to 🔎 Search) and `/search-tab` / `/search_tab` (Search goes first in the thread list).
As built (§21.24): `/screenimage` (the screen as a picture — the card's 🖼 Screen Image).
As built (§21.39): `/allscreen [minimal|compact|default|full|max]` (the whole conversation as tall pictures — the card's
📜 All Screen ▸; bare, the default level: full unless the cog sets another).
As built (§21.40): `/status` sends the card copy, then what Claude Code's own `/status` dialog shows — the Status tab's facts,
the account and the plan usage; in 🔎 Search and the main view, the bot's line, then the account and the plan usage. Claude
Code's `/status` itself stays in the refusal table: nothing is typed into the session.
As built (§21.47): `/enter` presses ONE Enter at the PC on the prompt already waiting in the session's input box (the hosting
window reads the box first: never into a menu, a dialog or an empty box), and its reply says whether the prompt went.

### 7.4 Questions, plans and permission prompts as buttons (D9)

> **2026-10-19: superseded for `AskUserQuestion`** by [`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md). Claude Code
> accepts a question's answer, its previews' annotations and notes included, from a `PermissionRequest` hook,
> which runs beside the dialog and may wait for the phone (measured on 2.1.291, seven scenarios). So questions
> need no key plan and no screen read. What stays from this section for them is the message shape and the
> "answered elsewhere" edit. **Plan approval keeps the design below:** a hook approved and rejected a plan in the
> same probe (that document's first version, commit 57ce9b962), but the user put plans out of that design's scope.
> The text below is the earlier design.

- **What is open:** in a linked session, the link's `question` / `permission` events (from `tool.call` on
  `AskUserQuestion` / `ExitPlanMode`, carrying the questions; MOD_LINK §4.4); otherwise the transcript's
  pending `tool_use` (the questions with their options and `multiSelect`; the plan text) — a new bounded
  capture in the scanner, `pendingQuestion`. Plus, in both, the menu on screen, read by the hosting window
  (`ReadMenuSnapshot`; pure parser `MenuSnapshot.h` over captured screens), the only source for the plan's
  approval choices and a permission prompt.
- **Shown as:** the question with one button per option, **Other…** (a reply to it is the free text), and
  toggles + **Submit** for multi-select.
- **Answered by:** the hosting window, under the delivery gate (reserved tag `#menu-answer`): re-read the
  menu, check it is the same menu, send the measured key plan (P0-1), verify the menu is gone and the
  transcript's tool result carries the answer. Anything else: "not confirmed — look at the terminal".
- **Answered elsewhere** (the terminal, the Claude app): the message is edited to the answer given.

### 7.5 Action tokens

A button carries `a:<token>` (10 base-62 characters; `callback_data` holds 64 bytes). A token maps to
`{connection, session, intent, binds}`, where `binds` names exactly what it acts on (the question's
`tool_use` id, the queue item, the session's state stamp); a mismatch refuses with the current state.
Action tokens are single use and expire (2 h; reads 24 h).

### 7.6 Later: files, photos, voice

A photo or file in a topic → saved under the session's folder (`.agentmaster\inbox\`) and referenced in
the queued prompt as an `@` path; a voice note → a transcription connector. *(Voice: built on 2026-10-27, §21.43. Files: built on
2026-12-24, §21.68 — the copies are temporary and go to `%TEMP%`, the user's pick, not into the session's folder.)*

## 8. The Fleet Control API (engine)

### 8.1 Calls

```
Topics:   QualifyingTabs() → [(session, window, title, color, state, pinned)]       the sync's input
Read:     Card(id) / Board() / Idle() / Tail(id, n, level) / Transcript(id, level) / Screen(id) / Summary(id)
Search:   (the Search agent's tools)
Prompts:  Enqueue(id, text, origin=Remote, sourceRef) / Unqueue(id, n) / SendNext(id) / TakeDraft(id)
Runner:   RunnerMode(id, mode) / PauseAll(on)
Menus:    Answer(id, menuStamp, choice) / Interrupt(id)
Tab:      Rename / TabColor / MarkUnread / MoveIdle / Wake / Pin / Favorite / Tags / Activate / Deactivate /
          RestartSession / ForkSession(model) / NewSession(model) / Revive(id, resume|fork, pin)
```

Every call returns `{ok, code, text}` (`queued`, `sent`, `refused:level`, `refused:no-record`,
`refused:stale`, `refused:backlog`, `refused:unknown-session`, `refused:no-tab`, `failed:…`) and logs one
`[nav] remote …` line.

### 8.2 Window-hosted actions

New per-window sinks of the existing shape (registered at engine init, detached in `~TerminalPage`,
Rule #10): **key plan** (menus, interrupt), **screen read**, **launch** (resume, fork, new — without
taking focus), **tab action** (rename, color, mark unread, triage moves, favorite, tags, activate,
deactivate, restart). A sink that finds no host answers `refused:no-tab`.

### 8.3 New engine features this needs

| Feature | Where |
|---|---|
| **Pin** (never idle): the `pinned` store key, the decay refusal, the hold in Waiting for you, the tab and board menu items, the 📌 glyph | `SessionStore`, `SessionScanner` (`ShouldDecayWaitingToIdle`), the registry's state seam, `Tab.cpp`, the board |
| **Remote queue items**: `PromptOrigin::Remote` (serialized `"Remote"`), next-in-line placement, delivered whatever the runner mode and Pause all, `kAnswersQuestionOk` | `SessionModels.h`, `Scheduler::DecideAdvance` |
| **The session link** (MOD_LINK.md) as the delivery, command, abort and state route of linked sessions (§2.4); messaging does not wait for it — P1 ships on the typed path and linked sessions switch over when the link exists | `LinkServer` (MOD_LINK §7) |
| **Open without focus**: resume, fork and new session into a chosen window as a dormant tab, then held in Waiting for you | `TerminalPage.AgentSessions.cpp` |
| **The transcript follower**: per listed session, new transcript lines → typed items (§6.3), built on `TranscriptTurns`' parsing, incremental | `AgentMaster/` |
| **Menus**: `pendingQuestion`, `ReadMenuSnapshot`, key plans | scanner, `ControlCore`, the hosting window |
| **The command table**: recorded / no record / leaves the tab (§7.2) | `AgentMaster/` |

### 8.4 Other consumers

The same API serves CLI.md's deferred P2 / P3 (`restore`, `archive`, `watch`, `enqueue`, `send-now`,
`set-autorunner`) and a future MCP control server; exposing it to them is a separate decision.

## 9. Security

### 9.1 Threat model

| Threat | Rule |
|---|---|
| A stranger messages the bot | Sender allowlist by user id; dropped after reading only the sender (H3); pairing answers "this bot is private" (rate-limited) |
| The owner's Telegram account is taken over | Permission levels, an optional drive PIN, confirmations on restart / deactivate / interrupt, every action audited |
| A stale button, an old backlog message | Tokens bound to what they act on (§7.5); the backlog rule (§4.3) |
| A leaked bot token | The thief can read new messages first (a 409 we did not cause raises an alert) and post as the bot — not drive the fleet; rotate in BotFather |
| A hostile POST (Teams) | H4 |
| A parser bug fed by internet input, inside Agentmaster | H1–H6 |
| Secrets in a mirrored session | The redactor, always on (§9.6) |

### 9.2 Pairing

The cog shows a one-time code (6 digits, 10 minutes) and `https://t.me/<bot>?start=<code>` (with a QR).
Opening it binds the owner to that `from.id` and the private chat, creates 🔎 Search, and runs the first
topic sync. Teams Bot: `pair <code>` in the 1:1 chat stores `aadObjectId`, tenant and conversation
reference.

### 9.3 Levels, the drive PIN, confirmations

| Level | Allows |
|---|---|
| **Read** | the topics' mirror, 🔎 Search's searching, `/screen`, `/transcript`, `/summary`, `/queue`, the copy commands |
| **Steer** | + messages (queued prompts), Claude Code's commands, answers, `/unqueue`, `/sendnow`, `/runner`, `/takedraft`, `/pin`, `/moveidle`, Wake, `/rename`, `/tabcolor`, `/markunread`, `/favorite`, tags, `/show`, `/level` |
| **Operate** | + `/restartsession`, `/deactivate`, `/activate`, `/forksession`, `/newsession`, Resume / Fork from 🔎 Search, a new topic → a new session, `/interrupt`, `/pauseall` |

- The default for a paired owner (D4): **Operate**, since the topics exist to manage the sessions;
  confirmations on `/restartsession`, `/deactivate` and `/interrupt` while a turn runs.
- **Drive PIN** (optional): Steer and Operate refused until `/unlock <PIN>` (30 minutes); salted hash in
  Credential Manager; 5 wrong tries lock for 15 minutes; the PIN message is deleted after reading.

### 9.4 Secrets

Bot tokens, webhook URLs, the Teams app secret, the tunnel token and the PIN hash: Windows Credential
Manager only — never in `connections.json`, settings, logs, the catalog, artifacts or commits (M4).

### 9.5 Audit

`[nav] remote <connection> <verb> <sid8> → <code>` in hooks.log for every action from a chat, the user id
hashed.

### 9.6 Privacy and redaction

- A topic carries the whole session (D19), so every prompt, reply and tool call of every listed session
  goes to Telegram's servers (cloud chats, not end-to-end). The cog says so plainly; the message-type grid
  (§6.3) is also the privacy control (tool outputs, file contents and thinking are Verbose-only by default).
- **Redaction, always on, in the engine, before any text reaches the hub:** `RedactSecrets`, the redactor
  SESSIONS_AGENT.md §8.4 specifies (GitHub, Anthropic, OpenAI, AWS, Slack, Google, Stripe and Azure key
  shapes, JWTs, PEM private keys, high-entropy values after `password` / `secret` / `token` / `api_key`)
  → `[redacted <kind>]`, plus the `telegram` bot-token shape. Files (diffs, outputs, transcripts) pass
  through it too.
- `protect_content` (no forwarding or saving) is a per-connection option; Telegram's auto-delete timer is
  the user's own.
- One-way providers (Teams Lite, webhooks) keep the Minimal / Standard / Full levels for their alerts.

## 10. The Telegram connector

### 10.1 Setup (about five minutes)

1. @BotFather → `/newbot` → copy the token (a bot per install; never the homelab's bot).
2. The BotFather **Mini App** → My bots → the bot → Bot Settings → Threads Settings → **Threaded Mode**
   on; "users may create topics" on when a new topic should start a session (D20).
3. Cog → MESSAGING → Add → Telegram → paste → **Check** (`getMe`: the name; `has_topics_enabled`).
4. **Pair** (link or QR) → 🔎 Search appears; pin it at the top in your Telegram client.
5. The first sync creates a topic for each qualifying tab (§6.7 paces the backfill, Waiting-for-you and
   Needs-approval sessions first).

### 10.2 Receiving

- `getUpdates(offset, timeout=50, allowed_updates=["message","edited_message","callback_query",
  "stopped_message_generation"])`; at start the backlog first. The offset is saved once FleetLink took or
  refused each update (at least once; intents carry the update id, so repeats are dropped).
- `message_thread_id` routes a message to its topic's session; a topic id the map does not know, with a
  `forum_topic_created`, starts the new-session flow (§5.1).
- Never a webhook for this provider; one poller per token (a machine-wide mutex named from the token's
  hash; a 409 stops the loop and alerts — M7).
- Callback queries are answered at once ("working…"); the message is edited when FleetLink returns.

### 10.3 Sending

HTML mode (`<`, `>`, `&` escaped); code and screens in `<pre>`; work logs and long replies in
`<blockquote expandable>`; 4,096 characters per message, split on paragraphs, never inside a `<pre>`;
past 4 chunks a file; buttons with `style` (`primary` for the safe action, `danger` for restart /
deactivate / interrupt); `<tg-time unix=… format="r">` for times that stay current; reactions for a
queued message's status; `disable_notification` on everything but a turn's final message.

### 10.4 What a topic cannot do

| Limit | What stands in |
|---|---|
| The terminal's screen-only parts: spinners, the TUI's own pickers and panels, the input box | `/screen` (a text snapshot); menus as buttons (§7.4); the unsent draft on the card |
| Keyboard-only actions: Shift+Tab (modes), double Esc (rewind), Ctrl+B | A few as measured key plans later; the rest at the PC |
| Claude Code commands that leave no record | Refused (§7.2), the user's rule |
| ~1 message per second for the whole chat | The work log + card + final message layout, adaptive pacing (§6.6) |
| A deleted topic loses its messages; private-chat topics cannot be hidden or closed | Idle topics are deleted after a grace; a revived session's topic is rebuilt (§6.7) |
| A topic's color is fixed at creation | Tab color changes do not follow |
| No way to list topics or to learn that one was deleted | Agentmaster's topic map, written atomically with a previous copy |
| Telegram checklists are business-only | The to-do list as a text checklist edited in place |
| Nothing while Agentmaster is closed (D1) | 24 h of backlog, handled at the next start |
| Merely reading a topic is invisible to a bot | Only actions mark a session read (§5.2) |

### 10.5 Failure modes

| Symptom | Handling |
|---|---|
| 401 (token revoked) | stop, alert in the cog and with a Windows toast *(as built: the poll loop stops and the cog's status line says so; no toast)* |
| 403 (the user blocked the bot) | stop; status "blocked by the user" *(as built: not handled — each send fails on its own, nothing stops, and the cog's status does not say so)* |
| 409 | §10.2 |
| 429 | wait `retry_after`; the pacing lowers its rate *(as built: a wait of up to 60 s is slept through and the call made once more; a longer one parks only the refused method, §21.14.3; the history replay pauses 5 min, §21.9)* |
| "message thread not found" (a deleted topic) | the topic is created again *(as built: only the 🔎 Search topic, at the bot's next start — §5.1, §21.18, dev only; a session's topic is never made again — a known bug, §21.21; designed: [MESSAGING_OUTBOX.md](MESSAGING_OUTBOX.md) §8; since §21.50 (NOT BUILT): the thread is held and probed, and a session's topic gone for sure is made again with its history, §21.50.4)* |
| No answer at all (DNS, network: WinHTTP 12002 / 12007) | *(as built: the send loop does not retry it; a message whose caller does not send it again — a final reply, a prompt line, a remark — is lost: a known bug, §21.21; designed: [MESSAGING_OUTBOX.md](MESSAGING_OUTBOX.md) §7; since §21.50 (NOT BUILT): backed off and sent again, a journaled message until Telegram answers, §21.50.3)* |
| The topic map lost | the old topics are orphans the bot cannot find; new ones are created; the previous copy of `state.json` is tried first — for a LOCKED, torn or unrecognized `state.json` alike, which is also kept aside before the first save replaces it (`LoadMessagingStateFile`, PERSISTENCE.md §16; NOT BUILT) |

## 11. Microsoft Teams

- **Teams Lite (P5):** a Workflows webhook ("Post to a chat when a webhook request is received"; the URL
  is a credential) — one-way **alerts**: each listed session's final messages (§6.4), as Adaptive Cards
  with links only; no edits (the call returns no message reference — P0-6). Appears as the Workflows bot.
- **Teams Bot (P6):** needs a work tenant with **Upload custom apps**, a single-tenant Azure Bot (free
  tier), an app package the cog generates, and a public HTTPS endpoint — **Cloudflare Tunnel on the PC**,
  started by Agentmaster (`cloudflared tunnel run --token …`, loopback target; D12), or a dev tunnel or
  ngrok. Receiving: JWT checked against the Bot Framework OpenID metadata (issuer set for a single-tenant
  bot: P0-7); `message`, `invoke adaptiveCard/action` (Universal Actions). Sending: client-credentials
  token from the tenant, `POST {serviceUrl}/v3/conversations/{id}/activities`, edits with `PUT`.
- **The topic model on Teams:** a 1:1 chat has no threads; a Team channel does — one thread per listed
  tab (the card as the thread's first post, edited; the turns as replies). Limits: 7 / 1 s, 60 / 30 s
  per conversation; ~100 KB per message; streams die after 2 minutes (edit instead).
- Agentmaster closed = the bot unreachable: Teams shows the message as failed (no backlog).

## 12. Any other messenger

### 12.1 Webhook (built in, one-way)

`POST` to a URL with a body template (`{{title}}`, `{{state}}`, `{{text}}`, `{{ref}}`, …): alerts from
listed sessions' final messages. Presets: ntfy, Pushover, Gotify, Discord and Slack incoming webhooks,
Home Assistant, n8n.

### 12.2 The external connector contract

- A connector is a folder `<profile>\messaging\connectors\<id>\connector.json` (`command`, `args`,
  `settings`, `secrets`) and a process Agentmaster starts as a child (kill-on-close job), speaking
  JSON-RPC 2.0, one object per line, over stdio. The bot — rules, state, decisions — stays in Agentmaster.
- Agentmaster → connector: `initialize {protocol, connection, secrets}` → `{capabilities}` (threads?
  edits? buttons? drafts? silent sends? limits); `ensureThread {session, title, color}` → `{thread}`;
  `renameThread`, `deleteThread`; `send {thread, render {plain, markdown, html, card}, buttons, silent}` →
  `{ref}`; `edit`, `delete`, `react`, `draft`; `ack`; `shutdown`.
- Connector → Agentmaster: `inbound {id, user, chat, thread?, replyTo?, newThread?, text?, edited?,
  token?, stop?, sentAt}`, `status`, `log`.
- A platform with threads (Slack threads, Discord forum channels, Matrix threads) gets the topic model; one
  without gets alerts and reply chains.
- Samples (P7): Slack Socket Mode (Python), Discord gateway (Node), Matrix (Python).

### 12.3 Push-in platforms

WhatsApp, a Teams bot and other webhook-only platforms share Agentmaster's loopback listener and the
tunnel (one path per connection); the provider's signature check is part of its connector.

## 13. Settings and UI

- **Cog → a new MESSAGING tab:** a master switch (default off); connections (status dot, last delivery,
  **Test**, **Edit**, **Remove**); **Add** (Telegram / Teams Lite / Teams Bot / Webhook / External…).
- **Per Telegram connection:** pairing (code, link, QR); level and drive PIN; **the message-type grid**
  (a preset selector over the §6.3 table, Off / Default / Verbose per row); the idle grace (D25); the
  backfill depth (D26); the window revived sessions open in (D27); "silent while I'm at the PC" (D6);
  routing (all tabs / favorites / tags / folders); a new topic starts a session (D20); 🔎 Search's
  thinking level (default high) and conversation (own / shared with the Sessions page, D24); the slash
  command table (§7.2: view, edit, reset).
- **Tab and board menus:** **Pin (never idle)** / **Unpin** beside Move to Waiting-for-you; a 📌 beside
  the status dot of a pinned tab.
- **Manager toolbar:** a status pill (📱 + a dot per connection), its tooltip naming states and the
  number of listed topics.

## 14. Logs

- hooks.log: `[msg] topic created|renamed|idle|deleted <sid8> (<why>)`; `[msg] <sid8> queued from topic
  #<n> → sent|failed (<why>)`; `[msg] <sid8> refused /<command> (no record | leaves the tab)`;
  `[msg] backlog N updates (oldest <age>)`; `[msg] pacing <rate>/s (budget <b>)`; `[nav] remote
  <connection> <verb> <sid8> → <code>`.
- messaging.log (the connectors' transport, via `AppendStateLog`): `[tg]`, `[teams]`, `[hook]`,
  `[ext:<id>]` — HTTP status, latency, `retry_after`, poll gaps, restarts. Never a message body or a token.
- Rule #18 everywhere (H1).

## 15. Testing

- **m5 (pure):** the topic sync decider (tabs × states × pins → creates / renames / deletes, the idle
  grace); the pin rule (no decay, the hold in Waiting); the message-type renderer at every preset against
  the TranscriptTurns fixtures (goldens); the work-log builder and its roll-over; the final-message
  marker (exactly one sound per turn); the pacing scheduler (priorities, adaptive intervals); the backlog
  rule; the remote queue item in `DecideAdvance` (Paused, Pause all, question guard, dormant); the slash
  command router (Agentmaster / recorded / refused, `/cc`); the reaction state machine; tokens; the
  redactor; Telegram escaping and chunking; `MenuSnapshot`.
- **Connector integration:** a fake Telegram server on loopback (topics, drafts, reactions, edits, 429s,
  a backlog, deleted topics).
- **Abuse:** strangers, replayed updates, stale tokens, PIN guessing, huge and deeply nested JSON, a 409
  storm, a connector that throws on every update.
- **Live (by hand):** a test bot; the claude-wrap-ConPTY driver for the menu key plans and the command
  table (P0-1, P0-19); the cog on a disposable Windows desktop (claude-desktops).

## 16. Proposed invariants (to join the Correctness rules when built)

- **M1 — One send seam.** A message from a topic goes through the Prompt Queue and `SubmitPrompt`; a key
  press through the hosting window under the delivery gate; no connector touches a ConPTY or the registry.
- **M2 — Sender, not chat.** Every inbound message is checked by the platform's user id before anything
  else reads it.
- **M3 — FleetLink authorizes**, in its own read of `connections.json`.
- **M4 — Never send a secret.** Redaction in the engine before the hub; credentials in Credential Manager;
  no message body in a log.
- **M5 — Never act on a stale button.**
- **M6 — Never guess a session.** A message outside a session's topic names no session; only 🔎 Search
  and new topics take such messages.
- **M7 — One poller per token.**
- **M8 — Topics are the tabs.** A topic exists exactly for each Claude Code tab whose session is not Idle
  (pinned ones never are), within the idle grace; Agentmaster creates, renames and deletes topics to keep
  it so.
- **M9 — An old message never acts unasked** (the backlog rule).
- **M10 — The network never stalls the app** (H1).
- **M11 — A message is a queued prompt.** Nothing typed in a topic reaches a running turn.
- **M12 — One sound per turn.** Only a turn's final message is sent with sound; everything else is silent,
  an edit or a draft.
- **M13 — No hidden commands.** A Claude Code command that leaves no record in the session is never sent
  from a topic.

## 17. Phases

| Phase | Scope | Exit |
|---|---|---|
| **P0** | The measurements of §19 | Every P0 row answered here |
| **P1** — topics = tabs | The hub and the Telegram connector in the engine (H1–H5); pairing; 🔎 Search (fleet commands, app notes; no agent yet); the topic sync with the idle grace; the card; the turn layout at the Default preset (prompts, work log, final message with sound); messages as remote queue items with reaction status; the backlog rule; pacing; the MESSAGING tab | The topic list equals the non-idle Claude tabs of every window, live; a session's turns appear as they happen; a message from a topic is sent at the turn's end and shows 👨‍💻; only final messages make a sound |
| **P2** — act | Pin (engine + menus); the tab commands (§7.3); Claude Code's commands with the refusal table (P0-19); questions, plans and permission prompts as buttons (P0-1); `/interrupt` | Every §7.3 command works from a topic; a question answered from the phone, verified |
| **P3** — the whole session, configurable | The full §6.3 grid, presets, `/show` and `/level`; verbose files; the activity draft; backfill options | A topic at Max matches the transcript; at Minimal only prompts and final replies |
| **P4** — 🔎 Search | The Search agent (own conversation, high thinking); Wake, Resume, Fork (+📌) opening tabs without focus | An old session found from the phone and revived into a tab and a topic |
| **P5** — Teams Lite + Webhook | Alerts from final messages | Alerts in a Teams chat and in ntfy |
| **P6** — Teams Bot | Endpoint (cloudflared), JWT, cards, a thread per tab in a Team channel | Two-way in the user's tenant |
| **P7** — external connectors | The contract; three samples | A Slack and a Discord sample pass the suite |

## 18. Decisions

**Decided by the user** (2026-10-16):

| # | Decision | The user's words |
|---|---|---|
| **D1** | The bot runs inside the running Agentmaster process; external connectors and `cloudflared` are child processes it starts | "The agentmaster process running is supposed to be the program running the bot." |
| **D3** | Topics are synced to the tabs of all windows; idle tabs are the only ones not listed; 🔎 Search is the pinned top topic | "The topics are synced to the tabs in all our windows. Tabs idle are the only ones not listed." |
| **D5** | Every message in a topic is silent (`disable_notification`) except the turn's final message | "Only the final turn's message are sending the notification with default" |
| **D8** | A message sent in a topic is enqueued, never a steer | "Sending a message to the topic is enqueueing a message (not steer)." |
| **D19** | A topic shows the whole session; every message type is configurable and can be disabled, default or verbose | "every kind of message or type of message is configurable extensively and can be disabled (supporting default or verbose)" |
| **D21** | A closed tab's topic is deleted; an idle one leaves after the grace (follows from D3) | — |
| **D22** | A message is exactly a prompt, Claude Code's commands included, except those that leave no record in the session; the tab menu's non-destructive actions (plus `/restartsession`) are `/commands` | "any messages are exactly like sending a prompt (to an exclusion of some /slash commands like /reload …)"; "We are able to run most of functions … of a tab through a /slash command, non destructive ones (but incl /restartsession)" |
| **D23** | Claude Code only for now | "We only integrate with claude code for now." |
| **D24** (part) | 🔎 Search runs the Sessions page's search agent, Sonnet 5.5 at high thinking; it searches, wakes, resumes and forks; a pin keeps a session from going idle | "a sonnet 5.5 agent high thinking (same one from the sessions page search) …" |
| **D24** (rest) | 🔎 Search's conversation is its own (`telegram-search`), ONE for the whole process like the page's `sessions-search`, and it can be cleared like the page's | "the telegram-search should be a single session shared by all windows that can be cleared like sessions-search can." |
| **D33** | The Search conversation is not a session: it is never woken, resumed or forked; it carries on after a restart by itself; the user's one action on it is to clear it | "You can't fork/resume/wake a telegram-search. it does persist throughout restarts by resuming the session but user can only really clear the session." |
| **D34** | A Search answer's buttons pick a session; a second menu then asks Resume or Fork; there is no fork-and-pin | "The buttons of a search result should be the session picking and then a second menu asks if to Resume, Fork (no fork and pin)" |
| **D35** | The Search answer is EVIDENCE CARDS (variant C1: a verdict sentence, then per session its title, a facts line and ONE quote of what the agent saw); the agent reads every candidate before it shows it and can grep the transcripts; on Telegram and on the Sessions page (§21.10, `SESSIONS.md` §9.12) | 2026-10-17: the choices "C · Evidence cards" ("This is the lead, produce 3 variants"), then "C1 · One quote per card"; "Read every candidate but also be able to full-text/grep the transcripts"; "Telegram and Sessions page" |

**Open** (recommendation first):

| # | Decision | Recommended | Alternative |
|---|---|---|---|
| **D2** | Messages sent while Agentmaster was closed (Telegram keeps them 24 h) | Handled at the next start; older than 10 min → asked before queueing; Operate never from the backlog | Drop them |
| **D4** | A paired owner's level | **Operate** with confirmations on restart / deactivate / interrupt while running; the drive PIN offered, off | Steer |
| **D6** | "Silent while I'm at the PC" (the final message too) | Offered, **off** (the rule as specified) | On by default |
| **D9** | Answering questions and plans from a topic | Questions, their previews and notes included: yes, through a `PermissionRequest` hook ([`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md), measured 2026-10-19; it replaces the verified key plans of §7.4 for questions; its own decisions are Q1–Q10). Plans: the verified key plans of §7.4 (not designed further) | Verified key plans (§7.4); leave them to the terminal |
| **D10–D12** | Teams: route, tenant, endpoint | Teams Lite first; the tenant is the user's call; Cloudflare Tunnel on the PC for the bot | Bot first; dev tunnel / ngrok |
| **D13** | Bots per install | One for release, one for dev — **the user's decision, 2026-10-17** (the move of §21.12.4: dev polls `@ExampleSessionsDevBot`, the release install `@ExampleSessionsBot`) | One install only |
| **D15** | The external contract | JSON-RPC over stdio, a child process | In-process plugins |
| **D16** | The route into a session | **The session link** (MOD_LINK.md) wherever a session has it; the typed path otherwise; Claude Code channels not used | Channels, with the development flag |
| **D17** | The Remote Control presence file | Yes | No |
| **D18** | The UI name | Messaging | Remote; Phone |
| **D20** | A topic started in Telegram | Starts a new session (asks for the folder) — **the user's decision, 2026-10-18** ("When creating a new thread in telegram … ask user to pick workdir", §21.17.4; on dev only) | Ignored; `/newsession` in 🔎 Search only |
| **D25** | The idle grace before a topic is deleted | 10 minutes, with [📌 Pin] and [Wake] on the Idle card | 0 (at once); 1 hour |
| **D26** | Backfill of a new topic for a session with history | The whole transcript as a file + the last 10 turns as messages | Every turn as messages, paced — **the user's decision, 2026-10-16** (packed; §21.9) |
| **D27** | Where a revived closed session opens | The most recently active window, without focus, dormant until its first message | A fixed window; the window it last lived in |
| **D28** | `/rename` also renames Claude Code's own session name | Yes | Agentmaster's title only |
| **D29** | `/interrupt` from a topic | Yes, Operate, with a confirmation | No |
| **D30** | A topic message's place in the queue | Next, ahead of the runner's planned prompts; sent whatever the runner mode; not held by Pause all; past the question guard | Last in the queue, under the runner's mode |
| **D31** | The default message-type preset | Default (like Copy ▸ Transcript ▸ Default) | Compact; Full |
| **D32** | The pin's mark on the PC | A 📌 beside the tab's status dot | None |

## 19. P0 — measure before code

| # | Question | How |
|---|---|---|
| P0-1 | The key plan of each menu: `AskUserQuestion` (single, multi, several questions, "Other"), plan approval, a permission prompt | claude-wrap-ConPTY driver. **Not needed for `AskUserQuestion` (2026-10-19):** a `PermissionRequest` hook answers it without keystrokes, a pick with its preview and a note included ([`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md) §4–§5); in the preview dialog a digit only moves the focus, which a key plan would have to get right. Plan approval and permission prompts: still open |
| P0-2 | `SubmitPrompt` right after a turn ends, and into a dormant tab that was just started | the same driver |
| P0-3 | How the transcript records `AskUserQuestion` and its answer | the corpus. **Answered (2026-10-19):** [`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md) §1.6–§1.7 (the answer's shape, previews' annotations and notes included, and the texts the model reads), §2 (1,055 calls: waits, outcomes; 172 preview questions, 54 notes), §4.5 (a hook's decision is recorded as `hook_permission_decision`) |
| P0-4 | Per-topic pinned messages (the card) on Android, iOS, Desktop | a test bot |
| P0-6 | Teams: custom app upload, Workflows, phone alerts in the user's tenant | the user's Teams |
| P0-7 | Bot Connector JWT issuers for a single-tenant bot | Microsoft's page + one real request |
| P0-8 | A loopback listener without admin (HTTP Server API URL rules) | a probe |
| P0-9 | `CLAUDE_CLIENT_PRESENCE_FILE` at launch suppresses Remote Control pushes | one session |
| P0-11 | The clients in Threaded Mode: does a main-view message always start a topic (Telegram-iOS #2236)? Where do the bot's messages without a thread id appear? | a test bot on each client |
| P0-12 | Does `editForumTopic` (a rename) post a visible message, and does it notify? | a test bot |
| P0-13 | Can the user rename or delete a topic in a bot's chat, and what does the bot receive? | a test bot |
| P0-14 | 100+ topics: the list, search, unread counts, any limit | a test bot |
| P0-15 | The real pacing: messages and edits per second across topics before a 429; do drafts count? *(Drafts, by Telegram's docs: no, they have the typing actions' own limit, 20 per 5 s and 40 per 30 s per peer — §21.36; still to measure.)* | a test bot |
| P0-16 | Can the user pin 🔎 Search at the top? Do links to a private-chat topic work? | each client |
| P0-17 | `setMessageReaction` on the user's messages in a private-chat topic | a test bot |
| P0-18 | Drafts in a topic: notifications, a 10–20 s refresh for an hour, the stop update | a test bot |
| P0-19 | Which Claude Code commands leave a record in the session (the §7.2 table) | every command in a scratch session + the user's own transcripts |
| P0-20 | `edited_message` for a message in a private-chat topic | a test bot |
| P0-21 | Topic creation and deletion: is the user notified, is a deletion instant on every client? | a test bot |

| P0-22 | Through the session link: can a mod answer an open `AskUserQuestion` / plan / permission dialog, or only observe it (`$.prompt.fill` answers `isFilled: false` under a dialog)? | MOD_LINK's probes (its Q4, Q6). **Answered for this use (2026-10-19, read in the code):** a mod's `tool.call` `{result}` can answer a question, but it cannot approve a plan, because `ExitPlanMode` restores the mode in its own `call()`, which a `{result}` skips. The hook route needs no mod ([`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md) §4.1) |

(P0-5 and P0-10 of the earlier drafts are retired: drafts are P0-18; channels are not used, D16.)

## 20. Sources (read 2026-10-15/16)

- Telegram: [the Bot API](https://core.telegram.org/bots/api) (getting updates and the 24-hour retention, topics, drafts, reactions, copy buttons, checklists, chat actions), [the changelog](https://core.telegram.org/bots/api-changelog) (9.3 – 10.3), [the Bots FAQ](https://core.telegram.org/bots/faq), [Bot Features](https://core.telegram.org/bots/features), [the October 2025 announcement](https://telegram.org/blog/comments-in-video-chats-threads-for-bots), [Telegram-iOS #2236](https://github.com/TelegramMessenger/Telegram-iOS/issues/2236); Threaded Mode's location: [Hermes Agent's Telegram docs](https://hermes-agent.nousresearch.com/docs/user-guide/messaging/telegram), [its PR #116803](https://github.com/NousResearch/hermes-agent/pull/116803).
- Claude Code: [Commands](https://code.claude.com/docs/en/commands) (the command list of §7.2), [channels](https://code.claude.com/docs/en/channels), [the channels reference](https://code.claude.com/docs/en/channels-reference), [Remote Control](https://code.claude.com/docs/en/remote-control).
- Teams: [Bot Framework SDK status](https://learn.microsoft.com/en-us/azure/bot-service/bot-service-overview?view=azure-bot-service-4.0), [Teams SDK 2.1](https://microsoft.github.io/teams-sdk/blog/announcing-teams-sdk-dotnet-2-1/), [Azure Bot resource](https://learn.microsoft.com/en-us/azure/bot-service/abs-quickstart?view=azure-bot-service-4.0), [rate limits](https://learn.microsoft.com/en-us/microsoftteams/platform/bots/how-to/rate-limit), [message size](https://learn.microsoft.com/en-us/microsoftteams/platform/bots/how-to/format-your-bot-messages), [streaming](https://learn.microsoft.com/en-us/microsoftteams/platform/bots/streaming-ux), [prerequisites](https://learn.microsoft.com/en-us/microsoftteams/platform/toolkit/tools-prerequisites), [the Teams API overview](https://learn.microsoft.com/en-us/graph/api/resources/teams-api-overview?view=graph-rest-1.0), [send a chat message](https://learn.microsoft.com/en-us/graph/api/chat-post-messages?view=graph-rest-1.0), [the connectors' retirement](https://devblogs.microsoft.com/microsoft365dev/retirement-of-office-365-connectors-within-microsoft-teams/), [MC1181996](https://mc.merill.net/message/MC1181996).
- Others: [Slack Socket Mode](https://docs.slack.dev/apis/events-api/using-socket-mode/), [Discord gateway](https://docs.discord.com/developers/events/gateway), [matterbridge releases](https://github.com/42wim/matterbridge/releases).
- The homelab's Telegram bot: the `home-plugin:fastrun` skill (`~/.claude/skills/home-plugin/skills/fastrun/SKILL.md`).

## 21. What was built (2026-10-16) — Telegram v1

The user's instruction: "Use my `K:\source\telegram\ExampleFirstBot.env` to be used by our setup on this
machine. Your goal is to implement this end to end." Built in one pass, against the design above; this
section is the record of what the code does today, where it differs from §4–§10, and what is still open.

### 21.1 The code

| Piece | File | What |
|---|---|---|
| The pure text half | `AgentMaster/TelegramFormat.h` | HTML escaping (`TgEscapeHtml`), Claude's Markdown → Telegram HTML (`TgMarkdownToHtml`: fences with their language, code spans, `**bold**`, `~~strike~~`, links, headings as bold, `> quotes`, bullets; italic and tables deliberately not converted), splitting at Telegram's 4,096 characters with `<pre>` kept balanced (`TgChunkHtml`), the nearest of the six topic colors to a tab color (`TgTopicIconColor`), short spans. |
| The pure core | `AgentMaster/MessagingModels.h` | What a transcript line means for a topic (`ClassifyTranscriptLine` → `TopicItem`: prompt / mid-turn prompt / text with `turnEnds` / tool call with a one-line summary / failed result / question with its options / plan / compaction / interrupt / API error / command echo; noise, meta, sidechain and the resume placeholder skipped); `PlanTopicSync` (topics = tabs, M8: creates, deletes, renames, the Idle card and the grace); `ParseRemoteCommand` (Agentmaster's `/commands`, Claude Code's commands, the no-record and leaves-the-tab refusal tables, `/cc`); the state file (`MessagingState` ⇄ JSON); the backlog rule (`IsBacklogUpdate`, 10 min); the card (`BuildCardText`). |
| The HTTPS client | `AgentMaster/TelegramApi.{h,cpp}` | WinHTTP POSTs with a JSON body, the error body read (`retry_after`, `description`), `sendDocument` as multipart, an `Abort` another thread can call (the long poll returns at once). The token lives only in this object. |
| The service | `AgentMaster/Messaging.{h,cpp}` + `Messaging.Inbound.cpp` | `MessagingService`, one per process, created by `SharedEngine()` (`Engine.messaging`): the three threads (poll / send / tick), the token in Credential Manager, the one-poller-per-token machine mutex (M7), the state store (`<profile>\messaging\telegram\state.db`, §21.64; `state.json` + `.prev` its export, or the state file itself in JSON mode), the outbox with priorities and the ~1 s pacing, Threaded-Mode detection with a one-a-day setup notice, the Search topic, the topic sync, the transcript mirror (prompts, ONE work-log message per turn edited in place, the final message with sound), the cards, reactions, the inbound half (updates, `/commands`, buttons, tokens, the backlog question, remote prompts, revives). |
| The Search agent | `MessagingSearchBridge.{h,cpp}` (TerminalApp-only) | The process's ONE `SessionSearchAgent` named `telegram-search` (its own conversation, `<profile>\harness\telegram-search*.json`, made on first use and kept for the process like the page's `SharedSessionSearchAgent()`), high thinking by default; each start of the bot attaches a bridge to it behind the service's `SearchBridge` seam (§21.7). |
| The window half | `TerminalPage.AgentMessaging.cpp` + two engine sinks (`Engine.h`: `RegisterWindowSessionActionHandler` / `RequestSessionActionInWindows`, `RegisterWindowLaunchHandler` / `RequestLaunchInWindow`, `NoteWindowActivated`) | `_RemoteSessionAction` (start a dormant tab, read the screen, mark unread, rename, repaint tags / favorite — only the hosting window acts) and `_RemoteLaunch` (resume / fork / new session as a BACKGROUND tab of the most recently activated window, D27). Restart and park reuse the existing cross-window seams. |
| The engine rules | `Scheduler.h` (`NextPromptIsRemote`, in `DecideAdvance` and `_wantsIdleStart`), `SessionModels.h` (`QueuedPrompt::remoteSource`, `SessionInfo::pinned`, `ApplyPinHold`), `SessionRegistry.cpp` (the pin hold in Upsert / Update / OnHookEvent), `SessionScanner.cpp` (the decay refuses a pinned session), `Persistence.cpp` (both keys) | D30: a remote prompt is sent whatever the runner's mode, past Pause all and the send budget, and past the question guard (it IS the answer); every other gate holds. §5.3: a pinned live session is held in Waiting for you wherever it would land in Idle. |
| The settings | `AppSettings::messagingEnabled` / `messagingTelegramOwnerId` / `messagingIdleGraceMinutes` / `messagingSearchThinking`; the cog's **Messaging** tab (`AgentManagerContent.Settings.cpp`: the switch, the token box, the owner id, Check bot, Forget token, the grace, the thinking level, a status line) | Save stores the token in Credential Manager FIRST (`MessagingService::StoreToken`, target `Agentmaster:messaging:telegram:<profile leaf>`), then the page's handler calls `messaging->Apply(settings)`. |
| Tests | `tests/tests_messaging.cpp` (`TestMessaging`) | The formatting, the classifier on synthetic lines, the sync decider with the grace, the command router, the state file, the card, the D30 bypass in `DecideAdvance`, the pin hold through the registry, the two persisted keys. |

Logs: `[msg] …` in hooks.log (started / stopped / connected / topic created / renamed / idle / deleted /
queued from topic / final message / revive done / state edges per session), `[nav] remote telegram …` for
every action from the chat (never the token, never a message body), `[tg] …` in `messaging.log` for the
transport's failures and slow calls.

### 21.2 Where it differs from the design

- **The setup is the cog, not a pairing link (§9.2).** The owner is the numeric Telegram user id typed
  into the cog (`@userinfobot` tells it), not a `/start <code>` pairing; H3 is the same (every other sender
  is dropped after reading only the sender). Levels and the drive PIN (§9.3) are not built: a paired owner
  can do everything the commands offer.
- **No backfill (§6.7).** A topic mirrors the session from the moment it is created; its first message says
  so and points at `/transcript` (the whole session as a `.md` file) and `/summary`. *(Replaced on 2026-10-16 night by
  §21.9: a new topic first replays its session's whole history, then mirrors it live.)*
- **One fixed mirror level, close to the Default preset (§6.3).** Prompts (⌨ typed at the PC, ⚙ sent by the
  runner; a prompt sent from the topic is the user's own message and is not mirrored), the work log with
  every tool call on one line (and a remark's first line, a failed result, a compaction), the final reply as
  Markdown; verbose items, files, thinking, hooks, the `/show` and `/level` grid are not built. *(Since §21.5 a remark
  is a message of its own; since §21.11 each topic is VERBOSE (this layout) or the CONVERSATION ONLY, the default; since
  §21.12 the ⌨ / ⚙ lines are "👤 You" lines. The per-type grid, `/show` and `/level` are still not built.)*
- **The activity draft (§6.2) is not built**; the card's state line (edited on every state change, at most
  every 20 s otherwise) and the work-log edits (every 15 s) show what the session does. *(Since §21.4 the card shows
  clock times and is edited only when a fact changes, and the work-log gap grows with the open turns, 15 s at least;
  a conversation-only topic, the default since §21.11, has no work log. Since §21.67 a change must also be worth its call:
  the context size alone counts every 25K.)*
- **Questions and plans are shown, not answered (§7.4).** A question arrives with its options as a numbered
  list, a plan with its text, both as the turn's final message; answering is at the PC (the key plans of
  P0-1 are unmeasured). A permission prompt shows as the state edge's "Needs your approval at the PC". *(Since §21.6
  there is no such line: the card is re-sent at the bottom of the topic with sound. Since 2026-10-19
  [`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md) designs answering a question from the topic through a
  `PermissionRequest` hook, measured on Claude Code 2.1.291: its previews as one picture, a note as a reply, a
  pick per button; not built. The mirror also drops a question's note today: a notes-only answer is posted as
  "(notes only)" — that document's §3 and §6.7.)*
- **`/interrupt` is one Esc through the registry's injector** (with a confirmation while running), not the
  link's abort (the session link is not built).
- **`/takedraft` queues a COPY** of the unsent draft (the box at the PC keeps it); the mail button's verified
  clear is a UI-thread action a later build routes through the hosting window.
- **The card's buttons** are five (Pause / Resume the runner, Queue, Pin / Unpin, Transcript, Screen); **More ▸**
  is the `/commands`. *(§21.5 added ▶ Reactivate, the first row while the session is parked, in Error or exited.)*
  *(§21.24 put them on two pages — Main: ⚙️ Session, plus 🔄 Restart Session in Error or after an exit, or ▶ Reactivate for a
  parked tab; Session: ⑂ Fork, 🆕 New Session, 🔄 Restart Session with 🔧 Resume Session in Error, the five, 🖼 Screen Image
  and ◀ Back.)*
- **The Search topic is created by the bot at its first connection with topics on** (the Bot API cannot pin
  it; the user pins it). Its answers carry one pick button per listed session and ⊘ Clear; a pick opens the
  session's action menu — [▶ Resume] [▶ Resume 📌] [⑂ Fork] [✕ Cancel], no fork-and-pin (§5.4, §21.7); a
  revived session is held in Waiting for you once it is live (its topic then appears), pinned when asked.
  `/newsession <folder> [model]` in Search opens a new session in a folder on this PC. The design's
  [→ Topic] and [Details] buttons are not built (a listed session's menu says it has its topic).
- **A topic the user starts in Telegram (D20) is not a new session**: the bot answers with the `/newsession`
  hint, and the topic can be deleted. *(Replaced on 2026-10-18 by §21.17.4, on dev only (0.0.1.29): such a thread gets a
  folder picker and becomes the new session's topic.)*
- **The pin has no PC-side menu item or tab glyph yet (D32)**; `/pin` and the buttons set it.
- **The run marker's crash note**: the tick loop rewrites `messaging\run.marker` every minute and `Stop`
  deletes it; the FIRST marker write of a run copies a marker still on disk to `run.marker.last`, which the
  Search topic's start note reads (and removes) — so a run that ended without a clean stop is named in the
  next start's note. *(Replaced on 2026-10-18 by §21.18: an app quit never runs `Stop`, so every start read
  as a crash; the close stamp `run.closed` now tells a quit from a crash.)*
- **Teams, webhooks, external connectors (§11–§12): not built.**

### 21.3 Check after the build (live, with the owner's bot)

1. Cog → Messaging: token pasted, user id set, Check bot → `topics are ON`. ⚠ Threaded Mode lives ONLY in
   the BotFather **Mini App** (search botfather → tap Open → My bots → the bot → Bot Settings → **Threads
   Settings** → Threaded Mode); the classic `/mybots` chat menu does not show it. On 2026-10-16 the user
   flipped "Secretary Mode" and the group rights in the chat menu first — `getMe` then showed
   `can_connect_to_business: true` (the business-bot setting) while `has_topics_enabled` stayed `false`;
   that first bot (`@ExampleFirstBot`) never got the mode on, and the owner made a NEW bot
   (`@ExampleSessionsBot`, Threaded Mode on from the start — §21.4). Save (or replace the Credential
   Manager entry and restart: the token is read ONCE, at `_start`). hooks.log: `[msg] messaging started …`,
   `[msg] connected as @<bot> (topics enabled)`, `[msg] topic created: Search`.
2. In Telegram: the 🔎 Search topic with its welcome; one topic per non-idle Claude tab of every window
   (`[msg] topic created <sid8> …`), each with a pinned card; no topic for idle tabs, Codex tabs or shells.
3. Type a prompt in a topic: the ✍ reaction, the prompt queued (`[msg] <sid8> queued from topic`), delivered
   at the next ready moment even with the runner Paused, then 👨‍💻 when the turn starts; the turn's work log
   grows in place; the final reply arrives with sound; everything else silent.
4. `/queue`, `/sendnow`, `/runner paused`, `/pin` (the card's 📌; the session never goes Idle), `/transcript`
   (a `.md` file), `/summary`, `/screen`, `/rename x` (the tab, the topic and the saved title), `/status`.
5. A session that goes Idle: the Idle card with the countdown; after the grace the topic is deleted
   (`[msg] topic deleted <sid8> (idle)`); `/wake` from Search's `/idle` list brings a new topic.
6. Search: a request in plain words → the agent's sentence + numbered rows, a number button per row and
   ⊘ Clear; a number opens the session's menu as a reply; [▶ Resume] on a closed session opens a background
   tab in the most recently used window, and the topic appears once the session is live (the checks of
   §21.7 cover the rest).
7. `/reload-plugins` is refused (no record); `/resume x` is refused (leaves the tab); `/cc /mycmd` passes.
8. A second Agentmaster instance (dev + release) with the SAME token: the second one reports the poller
   mutex and does not start (one bot per install).

### 21.4 The first live run (2026-10-16, dev) and what it changed

- **18:49:59** `[msg] messaging started (owner …, idle grace 10 min)` — the token of `@ExampleSessionsBot`
  replaced the first bot's in Credential Manager and the dev GUI was restarted (the token is read once, at
  `_start`; `Apply` on a running service only re-reads the settings). **18:50:00** `connected as
  @ExampleSessionsBot (topics enabled)`, `topic created: Search (thread 22371)` with the welcome, the start
  note and `setMyCommands` (22 commands in the chat scope, read back with `getMyCommands`).
- **18:50–18:52: 47 topics**, one per non-Idle Claude tab of the two dev windows — every one a restored,
  dormant tab whose persisted state was Waiting for you / Needs approval (D3 lists them: they wait for the
  user) — about 1.2 s apart (the outbox pacing: `createForumTopic`, the "Mirroring from here on" note, the
  card, `pinChatMessage` per topic), `cardMessageId` set on all 47 in `state.json`, and not one `[tg]` line in
  `messaging.log` (no 4xx, no 429). Items 3–7 of §21.3 (the phone's side) were not exercised in this run.
- **Fixed from that run** (the commit after `404e57f8f`, swapped into dev the same evening):
  - Every topic creation logged `[msg] dropped a message from a sender that is not the paired owner` (48
    lines): the bot's OWN `forum_topic_created` service message comes back through `getUpdates` with the bot
    as the sender. `_handleMessage` now returns silently for the bot's own id (`_botId`, from `getMe`) before
    the foreign-sender test; H3's order (the sender is read first, nothing else before it) is unchanged.
  - **The state file was keyed by nothing.** Replacing the token with ANOTHER bot's would have kept the old
    bot's update offset, Search topic and topic map. Update ids are per bot, so an offset above the new bot's
    ids confirms — drops — every one of its updates for good, and the thread ids name topics that exist only in
    the old bot's chat. `MessagingState::botId` (JSON `botId`; 0 in an older file = adopt the first bot seen,
    never a reset) is compared with `getMe`'s id at every start: a different bot resets the offset, the Search
    topic, the topic map, the per-session mirrors and the reactions (`[msg] the bot changed (@old -> @new): …`).
    The poll loop does not call `getUpdates` before that `getMe` has answered (the IDENTITY GATE on `_botId`,
    re-armed at every `_start`), so the reset always precedes the first poll. On this machine the switch from
    `@ExampleFirstBot` happened with offset 0 and no topics, so nothing was lost — the trap was for the next time.
  - **A restart churned the chat** (seen at the swap that carried the two fixes above, dev 0.0.1.11, 19:04): the
    first tick after the start found every session `live=false` — the registry loads `sessions.json` as
    archived and each reopened window flips its own tabs live only in its first layout — so `PlanTopicSync`
    deleted all 47 topics as "closed" (19:04:28–29), and from 19:04:57 re-created 38 of them as the tabs came
    back (9 had meanwhile read Idle). The topics' history in the chat was gone with them. A first fix, a fixed
    120 s hold (dev 0.0.1.12, 19:10), kept the 47 at the start and still churned 16: that start's `[startup]`
    lines read `restore-sessions 72625ms` (the fleet load, while an m5 run competed for the CPU) and
    `restore-window-tabs 67765ms` (the re-home of 56 tabs, ~1.2 s each on the UI thread), so the last 16 tabs
    came live after the hold had ended — the restore of ONE window can outlast any fixed number.
    Now the hold follows the restore itself: `Engine::restoringWindowIds` holds every registered window until
    the end of its `_RestoreWindowTabs` (a `scope_exit`, early returns included; a window closed mid-restore
    leaves the set at `UnregisterLiveWindow`), the service reads the count through `ServiceHooks::windowsRestoring`,
    and a "closed" delete of a topic whose session has not been seen live in this run (`_seenLive`, filled from
    each tick's facts) is skipped while the start is younger than `kStartupCloseHoldMinMs` (120 s — the windows
    that have not registered yet: the Emperor's second window registers only once the first one's restore has
    released the shared UI thread) OR any window is still restoring, up to `kStartupCloseHoldCapMs` (30 min,
    so a restore that never ends cannot hold forever). A session seen live and then closed loses its topic at
    once; one still closed when the hold ends loses it then. Logged once per start: `[msg] start-up hold: N
    topic(s) kept until their sessions re-home (W window(s) still restoring; …)`, and when it ends `[msg]
    start-up hold ended S s after the start (every window restored | the cap ran out)`. Other delete reasons
    ("idle" past its own grace, "not a claude tab", "left its tab") are not held. The engine half is in the m5
    suite (`TestPersistence`: register → 1 restoring, done → 0, unregister clears); the service half is checked
    on every swap's log — no `topic deleted … (closed)` before the "hold ended" line. **Checked at the swap to
    dev 0.0.1.13 (19:28):** `start-up hold: 47 topic(s) kept … (1 window(s) still restoring …)` at 19:28:55,
    `start-up hold ended 121 s after the start (every window restored)` at 19:30:55.233 — 0.1 s after that
    window's `[rehome] … resumed=55` line (`restore-sessions 52 s` + `restore-window-tabs 69 s`) — and not one
    `topic deleted`.
  - **The WINDOW HOLD (PERSISTENCE.md §16, 2026-10-28; NOT BUILT).** A window whose restore could NOT make a saved tab
    (Claude Code not found at that start, a preset whose key is missing, a pane that failed) HOLDS the tab's ref in its
    record, and the session reads `live=false` after the start-up hold ended, as if the user had closed it. Before this,
    the sync then deleted every such topic as "closed", and with it the topic's whole history: a start without Claude
    Code deleted every tab's topic. Now each window publishes its held sessions (`Engine::NoteWindowHeldSessions`), the
    service asks `ServiceHooks::sessionHeld` (`Engine::IsSessionHeldByAWindow`) before a "closed" delete, and keeps the
    topic for as long as a window holds the ref (`_sessionHeldByAWindow`; a hook that throws reads as "held"). It has no
    time limit. The ref, and with it the hold, ends when the tab exists again (the plan then stops asking) or when its
    window is closed (the window's set goes with it, and the next tick deletes the topic as for any closed tab). It is
    logged when the count changes: `[msg] window hold: N topic(s) kept because a window holds their session's saved tab,
    which its restore could not make`. Tested: `TestEngineHeldSessions` (the engine's set); the service half is one
    condition in `_syncTopics`.
  - **Telegram's 429 — and its real cause, the card.** At 19:24:34 an `editMessageText` answered `429` with
    `retry_after 1526` (`messaging.log`); the 19:28 run's first `sendMessage` got the remainder, `1265 s`
    (`[msg] pacing: 429 on sendMessage, waiting 1265 s` — the send loop waits it out, as Telegram requires: a
    call inside the window extends it), so nothing the bot sent landed before ~19:50. The topic churn above
    contributed (47 + 38 + 16 topics, four calls each), but the sustained load was the CARD: its state line
    read `Running 3m` and the idle line `leaves the list in 7m` — relative spans, re-rendered every tick and
    edited whenever the text changed, so every card changed every minute (every 20 s in its first minute),
    47 cards made ~1 edit/s for ten minutes, and the outbox paced edits at 300 ms (`kLightGapMs`) on top.
    Telegram's per-chat flood limit (~1 call/s, bursts tolerated, then a long penalty) counts edits. Fixed:
    the card shows CLOCK times (`since 19:04`, `leaves the list at 19:54` — `TgClockText`, local, with the
    date when not today; a card now changes only when a fact changes, plus once at midnight), every call
    keeps the ~1 s per-chat pace (`kLightGapMs` = `kSendGapMs`), and the work log's edit gap grows with the
    number of open turns (`_openTurns` × 2 s, 15 s at least), so N busy sessions never exceed ~0.5 edit/s
    between them. A traffic line every 10 minutes (`[msg] traffic (10 min): sendMessage=N editMessageText=M …
    429=K`) is where the chat's call rate can be read from now on. Expected steady state for a quiet fleet:
    a handful of calls per 10 minutes. **Checked at the swap to dev 0.0.1.14 (19:44):** the hold kept 47 and
    ended 121 s after the start (the window's restore took 98 s this time, so the 120 s minimum governed), no
    topic deleted; the first `sendMessage` still met the remainder of the 19:24 penalty (`waiting 346 s`), so
    the first clean traffic line is the one after ~19:50.
- **Open after the first live day:** (1) ~~a session at rest in `Error` is announced again at EVERY start~~ —
  fixed in §21.5 (`TopicRecord::errorAnnounced`). (2) The m5 scheduler timing checks ("the held prompt
  self-releases …", "woken tab: the queue resumes …") fail under CPU contention (a concurrent msbuild) and
  pass on a quiet machine — widen their 3 s wait or mark them load-sensitive. (3) Items 3–7 of §21.3 — the
  phone's side — are still unexercised.

### 21.5 The user's first look from the phone (2026-10-16 evening) and what it changed

The user's five points, verbatim in short: *"Secretary mode for the bot was enabled (allows sending messages
by user as if the user did)"* · *"The buttons and active status message are useful but should be sticky as a
last message … Add the recap if we have a fresh one in respect to its time of creation to other messages"* ·
*"A thread of every session should actually be the messages of user and assistant including the message of
why the bash is invoked"* · *"User should not care if a tab is activated or deactivated … 'Reactivate' …
If I send a prompt and session is deactivated then activate and then send the message"* · *"Prompts of user
should be also sent 'by' the user (via secretary mode)"*.

- **The STICKY CARD.** The card is the LAST message of its topic. `TopicRecord::lastPostedMs` is stamped by
  every post into the topic but the card's own (`_sendText`'s `movesCard`, at enqueue time) and by the user's
  own messages (`_handleTopicMessage`); `cardPostedMs` when the card was sent. Once newer posts have been
  quiet for `kCardStickyLagMs` (6 s — a reply and its remarks cost ONE re-post), `_refreshCard` deletes the
  old card and sends a fresh one at the bottom (`_postCard`: `deleteMessage` + `sendMessage`, both at the
  card's priority so the message that triggered them goes first; `cardMessageId` = -1 while in flight, 0 with
  `cardPostedMs` = now on a refusal, retried after `kCardRepostAfterFailureMs` = 60 s, never every tick). The
  card is NOT pinned any more (a pin per re-post would leave a "pinned a message" line each time; the old pins
  go when their cards are deleted). The topic's setup posts its note BEFORE the card. A stop mid-send used to
  leave -1 markers in the state file for good (the work log's too): `_start` clears them.
- **The RECAP in the card** (REPLACED in §21.6 by Claude Code's own recap: this block only repeated the reply
  right above the card). `TopicRecord::recapPrompt` / `recapReply` / `recapAtMs` (the transcript moment,
  shown as a clock time) / `recapSeenMs`: seeded once from the transcript's last 256 KB when the topic is
  created (`_seedRecap`: the last prompt, and the last final reply after it, else the last assistant text),
  then kept by the mirror (a prompt, a final). The card shows the block (`Recap · 19:42` / 👤 the prompt's
  first line / 🤖 the reply's head, 240 chars) only while `recapSeenMs > lastPostedMs` — "fresh with respect
  to the other messages": a topic that was just created mirrors from now on, so its first card says where the
  conversation stands; once the reply itself sits above the card, repeating it would be noise.
- **The thread is the conversation.** An assistant text that precedes a tool call ("why the bash is invoked")
  is posted as ITS OWN silent message (`_postRemark`), no longer a `›` line in the work log; the work log so
  far is closed with its final content, and the tools that follow start a new work-log message below the
  remark — so a turn reads remark → tools → remark → tools → reply. A create of the closed segment that was
  still in flight keeps its message (`Mirror::workLogGen`); the final reply still carries the sound; a
  question's leading remark is posted the same way. Slash commands keep their one `<code>` line.
- **Activated / deactivated is not the user's concern.** A message into a parked tab already started it
  (`_queueRemotePrompt` → the `start` action) and is delivered when it is ready; the card no longer says
  "parked" but `💤 not running — a message here or ▶ Reactivate resumes it`, and a session in Error reads
  `▶ Reactivate restarts it (the same conversation goes on)`. **▶ Reactivate** (the card's first button when
  the session is parked or in Error; `/reactivate`; `_reactivate`): a parked tab's claude is started in place
  (with `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` a cut-off turn goes on by itself), a session in Error whose
  claude is up is restarted (the same conversation id, the same tab); a running one is left alone. A REMOTE
  prompt is now also delivered into a session in `Error` (`DecideAdvance`: the user's message from the phone
  IS the retry; the runner's own prompts still stop there). And an Error is announced ONCE per episode
  (`TopicRecord::errorAnnounced`, cleared when the session runs again): a session at rest in Error read Idle
  at every start until the scanner re-asserted Error, and the topic got the "Error" message each time.
- **Secretary mode — prompts as the user's own messages.** Telegram Business lets a bot connected under
  Settings → Business → Chatbots send ON BEHALF of the user (`sendMessage` with `business_connection_id`;
  the right is `BusinessBotRights.can_reply`). The connection arrives ONLY as a `business_connection` update,
  so the poll now asks for it (`allowed_updates`), `_handleBusinessConnection` keeps id / enabled / can_reply
  in the state file (H3: the connecting user must be the owner), and every (re)connection runs the
  **SECRETARY PROBE**: one send as the user into the 🔎 Search topic (`_sendAsUser`: `business_connection_id`,
  `chat_id` = the bot's own id — from the business account's side its chat with the bot is "the private chat
  with user <bot id>" — and the topic's `message_thread_id`). `businessMode` 1 = it works: a prompt typed at
  the PC is sent as the user's own bubble (the ⚙/⌨ line only on a refusal; three refusals in a row turn the
  mode off again); -1 = Telegram refused (`businessNote` holds why), prompts keep the ⌨ line, and the Search
  topic says so. ⚠ The docs scope business sends to "private chats that had incoming messages in the last 24
  hours" and call a business chat "independent from any potential bot chat" — the probe is how we learn
  whether the user's chat with the bot itself is allowed; the first connection the user made (while the bot did
  not listen for the update) is gone, so the entry must be toggled off and on once after this build.
- **Cost:** a re-post is two calls per quiet burst per topic; a remark is one message (a turn with ten tool
  calls and four remarks: four messages + up to five work-log messages + the reply + one re-post). The pace
  (one call per ~1 s, §21.4) holds; the `[msg] traffic (10 min)` line is where to watch it.
- **Tests:** the state round trip of the new fields, the card's recap shown / hidden and the two
  Reactivate lines, `TgStripTags`, `/reactivate` as an Agentmaster command (`TestMessaging`).
- **Live checks owed:** the sticky card after a reply; the recap on a fresh topic; a remark as a message; a
  prompt into a parked tab; ▶ Reactivate on a session in Error; the probe's verdict in the Search topic after
  the user re-toggles the Chatbots entry.

### 21.6 The user's manual QA on dev (2026-10-16 night) and what it changed

The user QA'd session `ba1ee743` on dev 0.0.1.15 and restated four points of §21.5 (the sticky card, a FRESH
recap, "the messages of user and assistant including the message of why the bash is invoked … unless I use a
/slash command", Reactivate, prompts sent "by" the user), and added one: *"A new session/tab with no new
messages should appear on telegram. If we show per tab, we will cleanly also support forked sessions."* What was
found and what changed (dev 0.0.1.16, swapped 21:57:54):

- **A new tab is listed at once, before its first message.** `QualifiesForTopic(f, now, grace)`: an Idle tab
  qualifies when it was used within the idle grace — `TabFact::lastActivityMs` is `SessionInfo::lastActivityUnixMs`,
  which the launch seam stamps with a NEW session's or a fork's creation instant (and every hook moves on), and
  every launched tab carries its `tabToken` from the launch (stamped eagerly), a background one too. Before, a
  new tab (Idle until its first prompt) got its topic only at that prompt — and the topic, mirroring from the
  transcript's END, lost the prompt itself (seen live). Window-restored tabs keep their old last activity, so an
  Idle one still gets no topic (no churn at a start). An Idle topic leaves one grace after the LATER of "first
  seen Idle" and the last activity (`IdleTopicLeavesAtMs` — the plan and the card's "leaves the list at" share
  it, so the clock only moves when the session is used).
- **Forks.** A fork is a new tab, so it gets its own topic at once. Its transcript appears with its first message
  and begins with the source's history copied line by line, each stamped `forkedFrom` (measured: 958 copied lines,
  then the fork's own) — `ClassifyTranscriptLine` now skips those lines, so the fork's topic shows only its own
  conversation. Its first card's recap is read from the source's transcript (`ResolveClaudeDisplayTranscript`).
- **A topic follows its TAB (Rekey).** `TopicRecord::tabToken`, kept current by every sync (a restart or a park
  gives a tab a new token). When a topic's session CLOSES and another live Claude session without a topic holds
  the same tab (a /clear, a /resume in the tab), or continues the closed one (`SessionInfo::continuedFromId` — a
  /handover-here successor, which takes the tab on a new connection), `PlanTopicSync` emits a `Rekey` instead of a
  Delete; `_rekeyTopic` moves the record to the new key (a fresh mirror, seeded from the new transcript; the card
  and the thread stay), posts one silent line `— a new conversation in this tab (<id8>) —`, renames the topic and
  refreshes the card (`[msg] topic carried over <old8> -> <new8> (the same tab …)`). While a topic's session still
  holds the tab, a second session in that tab gets no topic of its own. A topic with no recorded tab (written
  before this build) is never carried over.
- **Where a new topic's mirror starts** (`_seedFromTranscript`): no transcript yet (a new session, a fork) → its
  first line; at rest → the file's end (the topic shows the session from now on); mid-turn (Running /
  NeedsApproval) → the start of the turn's own prompt line within the last 256 KB, so the prompt that made the tab
  qualify is in the thread. The "Mirroring from here on" note is gone (the thread is the conversation). A transcript
  that cannot be read for a moment keeps its cursor (it was reset to 0, which would have replayed the whole
  conversation once the file was found again); an unresolved transcript is looked up every 2 s while the session
  is busy, every 20 s at rest.
- **The recap is Claude Code's own.** The §21.5 block (last prompt + last reply) only repeated the reply sitting
  right above the card. The card now shows Claude Code's idle recap — the `system/away_summary` line it writes a
  few minutes after a turn when the user is away (`TopicItemKind::Recap`, `NormalizeRecapText`) — and only while
  it is FRESH, newer than every conversation message (`RecapIsFresh`; `IsConversationItem` = a prompt, a reply,
  a tool call, a question, a plan, an API error, a command, an interrupt). `TopicRecord::recapText / recapAtMs /
  lastMessageAtMs`, folded by the one `FoldRecapFacts` for the seed (the transcript's tail when the topic is made)
  and the mirror (every batch). A 0.0.1.15 topic's `recapPrompt` / `recapReply` keys are no longer read.
- **Why the Bash runs.** `ToolCallSummary` puts a Bash call's `description` (Claude Code writes one per call)
  first and the command after it, cut to fit: `Bash: Run the unit tests ($ npm test -- --watch=false)`.
- **The thread is the conversation; a state rings the CARD.** The bot's own "⏹ claude exited", "⚠ Error …" and
  "🟠 Needs your approval at the PC" messages are gone: the card says the state, and for those three it is re-sent
  at the bottom WITH SOUND (a PING: `_refreshCard(…, ping)` → `_postCard(…, ping)`, kept until a post can carry it;
  `[msg] <id8> card re-posted with sound (<state>)`); what the assistant had said before an exit or an Error closes
  the turn silently. ONE sound per "needs you": a question or a plan posted with sound makes the NeedsApproval
  edge that follows silent (`Mirror::awaitingAnswer`), and a NeedsApproval ping makes the question posted after it
  silent (`approvalPinged`); an API error message rings unless the Error edge already rang (`errorAnnounced` both
  ways). An interrupt posts what was said + `■ interrupted`, silently, and nothing for a stray marker.
- **A card is never edited for nothing.** `TopicRecord::cardTextHash` (FNV-1a 32 of the card's text + buttons,
  persisted): a text the topic already shows is not sent again — the 20:30 start had re-edited every card (117
  edits in ten minutes). The card's "since" now reads persisted stamps (`CardStateSinceMs`: the turn's start while
  it runs, the newer turn boundary at rest, then the last activity — `stateChangedAtUnixMs` is stamped at every
  load, so every start changed every card). This build's first start edits each card once more (the hash is new
  and the text changed). A card the user deleted on the phone comes back (the edit's "message to edit not found"
  clears the record's card; the next refresh posts one). *(It was not enough: every start still edited every card, because
  the model, the effort and the context size are not known at its first look, and the hash was written when an edit was
  queued. §21.67 ended both.)*
- **Reactivate** also restarts a session whose claude EXITED (Done; the card reads `⏹ claude exited — ▶ Reactivate
  starts it again (the same conversation)`). The button answers with a toast — nothing is posted in the thread;
  `/reactivate` answers in the thread.
- **A message from the phone settles 5 s, not 40 s** (`kRemotePromptSettleMs`, applied inside
  `StateSettleRemainingMs`, so the overlay's "settling" cue follows). The STATE SETTLE hold protects the runner's
  PLANNED prompts from a momentary "ready"; for the user's own message it only made the phone wait — 40 s after a
  parked tab's claude started, or 40 s after being queued into a session that sat waiting anyway. The input-box
  gate (NoBox while claude draws its UI) and the ready-state gate still hold the rest.
- **Secretary echo guard.** A message that carries `sender_business_bot` or `business_connection_id` is dropped
  before anything reads it, and a text this service sent AS THE USER into a topic within the last two minutes is
  consumed once if it comes back as the owner's message (`_takeSecretaryEcho`; `[msg] secretary: our own send as
  the user came back as a message …`). Without it a prompt typed at the PC, mirrored as the user's own bubble,
  could return as a new prompt from the phone — sent to claude again, mirrored again: a loop. A bot change also
  resets the business connection (it is made to one bot).
- **Two races of the tick fixed.** The tick works on a COPY of a session's mirror and topic and writes them back:
  (1) a work-log create whose answer landed in between lost its message id — or, refused, left the record "in
  flight" (-1) for the rest of the turn, so the work log stopped; `_flushWorkLog` now marks the shared record -1
  when it sends, and the write-back keeps an answer that landed; (2) the card's transient state (`CardState`: the
  last edit, the last state, a wanted ping) moved out of the Mirror, whose write-back overwrote it (a card could be
  edited twice). The card post's answer is matched to its topic by THREAD, so a Rekey in flight never loses it.
- **The live start** (dev 0.0.1.16, 21:57:54, downtime 6.5 s): 48 topics held by the start-up hold, one window
  re-homed its 56 Claude tabs in 74 s, the hold ended at 124 s with every window restored, nothing was deleted.
- **Tests** (`TestMessaging`): a new tab qualifies / a restored one does not; `IdleTopicLeavesAtMs`; a new tab is
  created at once; the grace counted from the last use; Rekey by tab (case-insensitive) and by continuation; no
  heir in another tab; no Rekey without a recorded tab; no second topic in a held tab; the fork's copied lines
  skipped; the `away_summary` Recap item; the Bash description; `FoldRecapFacts` / `RecapIsFresh` /
  `IsConversationItem`; the state round trip of the new fields and a 0.0.1.15 file; the fresh / stale / empty recap
  block; the exited line; `CardStateSinceMs`; `CardTextHash`; `SessionIsReactivatable`; the 5 s remote settle
  (`DecideAdvance`) beside the runner's 40 s. m5: 7068 checks, the 3 known TestTaskbarBadge failures only.
- **Live checks owed (the user's side):** open a new tab and a fork → each gets its topic at once, the fork's
  showing only its own messages; a /clear in a tab → the same topic, one "a new conversation" line; a Bash call's
  line shows its reason; a fresh `Recap` block after a few idle minutes, gone at the next message; a session that
  needs approval / exits / errs → the card comes back at the bottom with sound, and no bot line; a message into a
  parked tab → delivered ~5 s after its claude is up; ▶ Reactivate → a toast; secretary mode → see §21.5 (the
  Chatbots entry must be toggled once after a build that listens; `[msg] secretary:` lines say what Telegram said).

### 21.7 The Search topic's conversation and buttons (2026-10-16 night)

The user's directions, after a review that compared the Search topic with the Sessions page's AI search:
*"the telegram-search should be a single session shared by all windows that can be cleared like sessions-search
can"* · *"You can't fork/resume/wake a telegram-search. it does persist throughout restarts by resuming the
session but user can only really clear the session"* · *"The buttons of a search result should be the session
picking and then a second menu asks if to Resume, Fork (no fork and pin)"* (D24 rest, D33, D34 in §18).

- **One conversation for the process** (`MessagingSearchBridge.cpp`): the `telegram-search` `SessionSearchAgent`
  is a function-local static made on first use and leaked like the page's `SharedSessionSearchAgent()`. A
  bridge only attaches the service's sink (`AddListener`, a weak capture of the bridge's state, since
  `RemoveListener` does not wait for a call already running) and detaches it when destroyed. Before, each
  start of the bot built and shut down its own agent object (the record made it look like one conversation).
- **The cog's thinking level reaches it live**: `SearchBridge::SetThinkingLevel` → `SessionSearchAgent::
  SetThinkingLevel`, called by `Apply` on every Save and by each new bridge. Before, the level was read only
  when the bridge was made (the first search after a start of the bot), and parking kept that bridge, so a
  Save did nothing until messaging was switched off and on — against the cog tooltip's "the next Search process".
- **Clearing** (`ClassifySearchTopicMessage` → `MessagingService::_clearSearch`): `/clear` and `/reset` in the
  Search topic, and the **⊘ Clear** button under every answer (stateless `s:clear`). It makes the bridge when
  this start of the bot has none, so a record left by an earlier run is cleared too, then calls `Reset` (the
  context, the record and the view file go; a running request is interrupted) and posts one silent line.
  Backlog rule: a `/clear` older than 10 minutes is answered, not carried out. In a session's topic `/clear`
  and `/reset` stay Claude Code's own commands for that session.
  - **Before, the Search conversation could not be cleared from Telegram at all**: `/reset` is not one of
    `kAgentmasterCommands`, so `ParseRemoteCommand` read it as a Claude Code command and the topic answered
    "Claude Code commands go in a session's topic" — while `/help` advertised it. The unreachable branch behind
    it would also have frozen the bot: it replied while holding `_mtx`, which `_enqueue` takes again
    (`std::mutex` is not recursive). `_askSearch`'s "Search is not available" reply had the same self-deadlock
    (only in a build with no factory); `_ensureSearchBridge` now replies after releasing the lock.
- **Not a session** (`SearchTopicVerb::SessionCommand`): a session's command in the Search topic (`/wake`,
  `/pin`, `/forksession`, `/reactivate`, `/transcript`, `/cc`, …) is refused with "This conversation is not a
  session: it cannot be woken, resumed, forked or pinned — it carries on by itself after a restart, and /clear
  starts it over". The commands the topic runs are `kSearchTopicFleetCommands`.
- **Pick, then the menu** (`MessagingService::_postSearchResults`, `_showSearchPick`, `_onSearchPickAction`):
  an answer lists at most 10 rows of THIS request (an answer whose request showed nothing lists nothing; before,
  it re-posted the previous request's rows) with one number button each, five to a row, and "N more not
  listed" past ten. A number is the stateless callback `p:<n>:<session id>` (`SearchPickCallbackData`, ≤ 41
  bytes; `ParseSearchPickCallbackData` checks the prefix, a 1–2 digit number and an id of 8–40 hex digits and
  dashes). It opens the menu as a silent reply to the answer: the title, folder and last activity as the answer
  listed them (`_searchRowInfo`, the last 200 rows of this run; else the registry's record, else the short id),
  the line for where the session stands now (`ClassifySearchPickState`, `SearchPickStateLine`), and four
  single-use tokens of 2 hours (`pick-resume`, `pick-resume-pin`, `pick-fork`, `pick-cancel`; the old
  `resume` / `resume-pin` / `fork` tokens are gone, `wake` stays for `/idle`). An action re-reads the state:
  Resume on a closed session launches a background resume (`_requestLaunch`), on an idle tab wakes it, on a
  listed session says it is open (📌 pins it); Fork forks, never pinned; Cancel deletes the menu. The menu loses
  its buttons and keeps the choice or the outcome. The launch gets an empty title when nothing knew one, so it
  derives one from the folder, not the short id. *(§21.38, 2026-10-23, NOT BUILT yet: the menu's buttons fit where the
  session stands — ▶ Activate for a tab whose claude is not running, ⏰ Wake for an idle tab, 💬 Go to topic for one with
  a topic, ▶ Resume only for a closed session — and none of them pins: ▶ Resume 📌 is gone.)*
- **Not changed (open from the review):** the agent's system prompt still says "Sessions browser" and "on the
  screen", so the model writes "…are on the screen…" in Telegram; the Search topic does not prewarm the index
  before a request (the first live use on 2026-10-16 21:21 searched 3, then 13–17 sessions, while ~70 stale
  sidecar files were re-parsed); `RowsFrom` keeps its own title / folder / time rules; the bridge reads
  `SharedEngine().claudeExePath` on the agent's thread; the `[ai-search]` log lines do not name the agent.
- **Tests:** `tests_messaging_search.cpp` (`TestMessagingSearch`): the verbs (`/clear`, `/reset`, a bot suffix,
  `/clearance`, the fleet commands, every refused session verb, `/cc /clear`, Claude Code's commands), the pick
  data round trip and every malformed form, the keyboard layout, the pick states and their lines. The bridge's
  lifetime is app-only (the SDK) and checked by review. m5 on an isolated copy: 7147 checks, the 3 known
  TestTaskbarBadge failures only; `cl /Zs` with the app's recorded lines (warnings as errors) of
  `MessagingSearchBridge.cpp`, `Messaging.cpp`, `Messaging.Inbound.cpp`, `Engine.cpp`,
  `TerminalPage.AgentEngine.cpp` and `AgentManagerContent.Settings.cpp`, each plain unit with a negative control.
  Not built into the app when written; built since into dev 0.0.1.17 (2026-10-16 22:46, from HEAD 33f5a01ee, which holds
  this work) and production 0.6.8.21 (2026-10-17 12:01) — a string probe of both installed DLLs, 2026-10-18.
- **Seen live on dev** (its hooks.log by 2026-10-18): 19 requests; `/clear` 4 times, each with its `[ai-search] reset` within
  3 ms; one pick (`[nav] remote telegram search pick 3 c731238b (closed)`, 2026-10-16 22:59, on
  0.0.1.17), whose ▶ Resume opened the closed session as a background tab 10 s later (`launch Resuming c731238b`) and its
  topic 2 s after that; no ⑂ Fork or ✕ Cancel from a menu yet. Production's Search topic has had no request.
- **Live checks owed:** two searches, then a dev restart, then a follow-up → it continues the conversation;
  `/clear` (and ⊘ Clear) → the cleared line, and the next request starts fresh (`[ai-search] reset` in
  hooks.log); `/wake` in Search → the refusal; tap a number → the menu replies to the answer, tap it again → a
  second menu; ▶ Resume on a closed session → the background tab and its topic; on an idle tab → woken; on a
  listed one → "open already"; ⑂ Fork → a new tab, not pinned; ✕ Cancel → the menu is gone; an old answer's
  number after a restart still opens a menu; a cog change of the Search thinking level → `[ai-search] thinking ->
  <level>` at once.

### 21.8 The topic list in MOST RECENT order, and the recreation (2026-10-16 night)

The user, after §21.6: *"What of the existing threads on telegram? don't we need to recreate them all?"* and *"can
you ensure that the threads are on the list are ordered by MOST RECENT like the sidemenu does, naturally and in the
recreation"*.

- **How Telegram orders topics.** A chat's topics are listed by their LAST message, newest on top (a topic the user
  pins stays above them). The Bot API can neither reorder topics nor date a message, so the order is made by WHEN
  the service posts into each topic.
- **Why the list was out of order.** The first topics (dev, 2026-10-16 18:50) were created in session-id order — the
  plan's map order — so the list started random, and only later activity moved single topics up.
- **One key.** `MostRecentSortKeyMs` (`SessionModels.h`) — the newer turn boundary (`turnStartUnixMs` /
  `turnEndUnixMs`), else the last activity (a new session's or fork's creation) — is the key of the side panel, the
  board and the tree (`MakeSortKey` now calls it) and of the topic list; ties go by the title, case-insensitive
  (`TopicRanksAbove`, upper-casing like the side panel's `CompareStringOrdinal`). Since 2026-11-21 it also reads the
  newest needs-approval edge (`needsApprovalEdgeUnixMs`: the session started asking for an approval, or was answered;
  SIDE_PANEL.md §2 *Needs approval counts as activity*), so an approval lifts the topic in the list's order too.
- **Creation order.** `PlanTopicSync` lists the creates in the REVERSE of the list's order (lowest-ranked first,
  `TabFact::mostRecentMs`); the service makes ~6 per tick in that order, so the topic that ranks highest is made —
  and its card posted — last, and lands on top. A single new tab is the most recent anyway: on top.
- **Posting order.** The tick works through the topics lowest-ranked first (`_orderKeys`, refreshed by every sync),
  so the posts one pass queues (replies, card re-posts) leave the highest-ranked topic on top.
- **The direct topic calls are paced.** `createForumTopic`, `deleteForumTopic` and `editForumTopic` (made on the tick
  thread) now take the outbox's per-chat slot (`_awaitCallSlot`, counted in the traffic line); they ran unpaced, and a
  recreation makes ~150 calls (§21.4's 429 cost 21 minutes).
- **The RECREATION.** `kTopicLayoutVersion` = 1 and `MessagingState::topicLayout` (persisted; absent = 0). At the
  first start of this build, the topics made under layout 0 are made again ONCE, after the start-up hold (every
  window has re-homed its tabs, so every tab that should have a topic is live): `_recreateTopics` moves every session
  topic's thread into `MessagingState::orphanThreads` (persisted — a stop midway finishes the deletes at the next
  start), clears the topic map, the mirrors, the cards and the queued work for the old topics, and posts a silent note
  in the 🔎 Search topic. The sync then deletes the orphans (paced, ~6 per tick) BEFORE it makes any topic, and builds
  the list from nothing, oldest first. The Search topic stays. What goes: each old topic's messages in Telegram (the
  conversations stay in their sessions); a new topic shows its session from now on (§21.6's seed: the end of the
  transcript, or a running turn's own prompt), with Claude Code's recap while it is fresh. Logs: `[msg] recreation
  (…)`, `[msg] recreation: the old topics are deleted …`, one `[msg] topic created … most recent HH:MM` per topic in
  creation order, `[msg] recreation done: N topic(s) …`; `[nav] remote telegram recreate-topics old=N`.
- **`/recreate`** (the 🔎 Search topic or any session's topic; it asks first, a single-use button) runs the same
  recreation later. The chat's "/" menu is now sent once per start, so a command a build adds reaches an existing chat.
- **What keeps the order "naturally", and where it cannot.** A session moves in MOST RECENT order only at a turn's
  start (the prompt) and its end (the reply), and those are exactly the posts that move its topic up. Two things move
  a topic that the side panel's MOST RECENT does not: (1) the assistant's remarks and work-log messages DURING a turn
  (§21.5 made remarks messages of their own, and every message is its topic's newest), so a running session's topic
  rises while it works and is back in line at the turn's end; (2) the card re-sent with sound for an exit, an Error or
  an approval (a notification needs a new message). Exact parity during a turn would mean posting nothing new
  mid-turn — remarks folded into one edited message per turn, or held until the turn ends — which is the user's
  choice, not made here. (2026-11-21: an APPROVAL no longer differs — the key moves when the session asks and again
  when it is answered, so the re-sent approval card and the list's order agree, and the quiet re-sort no longer
  re-posts the cards above an asking topic to push it back down.)
- **Tests** (`TestMessaging`): `MostRecentSortKeyMs` (boundaries, the activity fallback); `TopicRanksAbove` (keys, the
  case-insensitive title tie, the upper-casing); the creates' order (`adecb` — ties included); `NeedsTopicRecreation`;
  the round trip of `topicLayout` + `orphanThreads` and a file without them; `/recreate` a Search fleet command, never a
  prompt. m5, isolated on HEAD 33f5a01ee + this change: 7163 checks, the 3 known TestTaskbarBadge failures only.
- **The live run** (dev 0.0.1.17, swapped 22:46:38, downtime 7.7 s): the start-up hold ended at 122 s with the window's
  56 Claude tabs re-homed; the recreation deleted the 48 old topics in 57 s (22:48:40 → 22:49:37), then made 48 new
  ones in 70 s, every `most recent` stamp in non-decreasing order (the oldest, 18 Sep 11:25, first; ba1ee743 — the
  session the user was testing, 22:03 — last, so on top); no 429, no exception. Four session titles hold a line
  break (their `topic created` log lines split there; what Telegram made of such a topic name is not checked). Owed:
  the user's look at the list on the phone.

### 21.9 Every topic carries its session's whole history (2026-10-16 night)

The user, after §21.8: *"In here I described how a thread is a reflection of the entire session. Recreating all threads
should produce bot messages as assistant message and user's turn messages as telegram user messages (via the secretary
enabled). When you recreated all threads you did not recreate with history which is the expected."* §6.7's D26 is decided:
the whole session as messages, not a file plus the last 10 turns.

- **What a topic replays.** The session's transcript from its first line up to where the live mirror starts (§21.6's
  seed: the end of the file, or a running turn's own prompt line), read in HISTORY mode: a fork's copied `forkedFrom`
  lines are included, so a fork's topic shows the conversation it was forked from (the live mirror still skips them). A
  fork with no message of its own yet replays its source's transcript. The range is persisted on the topic
  (`TopicRecord::backfillPath / backfillPos / backfillEnd / backfillDayKey`); a topic made by a Rekey (a /resume in the
  tab) replays the resumed conversation after its "a new conversation in this tab" line. Not replayed: subagent and
  teammate transcripts (sidechain lines), and the sessions a conversation continues (a /clear predecessor, a plan-restart
  parent), which are other sessions.
- **How a turn reads** (`RenderHistory`, `MessagingModels.h`): a day line when the day changes
  (`— Fri 16 Oct 2026 —`); the user's prompt; the assistant's narrative, PACKED into messages of at most 3,500
  characters — each remark (the "why the bash is invoked") followed by the tool calls it led to in one folded quote, a
  failed result labeled with its tool, and questions, plans, compactions, interrupts and API errors as blocks; and the
  turn's final reply as its own message. A message typed while the turn ran, a slash command and the user's ANSWER to a
  question are the user's posts between the assistant's: Claude Code keeps an answer on the question's tool-result line
  (`toolUseResult.answers`: the question → the chosen option's label or the user's own words), which the classifier
  turns into an `Answer` item — one answer reads as itself, several as `header: answer` lines; the bot's line in its
  place is `⌨ HH:MM · ↩ <answer>`. The LIVE mirror posts the answer the same way, under the question (before, both
  showed the question and dropped the answer). Measured on the dev fleet: 266 turns of 49 sessions come to 1,175
  messages (2.4 M characters); the live layout (one message per remark and per work-log segment) would have taken 6,581.
- **Checked on real sessions, offline.** A small driver (`histdump`, the session's scratchpad; never committed) runs
  `SplitHistoryWindow` + `PlanHistoryPosts` over a transcript and prints every post: ba1ee743 gives the 8 messages the
  live run sent; 9c3454bb 82, and 92 once its 10 answers are posts. It found a bug of the live mirror too: a link whose
  url holds parentheses (`https://en.wikipedia.org/wiki/Jordan_King_(basketball)`) lost its last `)` and left a stray
  one after the link — `TgMarkdownToHtml` now balances parentheses inside a url (CommonMark's rule), and a url with
  unbalanced ones is not a link. Still plain text in Telegram: Markdown TABLES (Telegram has no table), which Claude's
  replies often hold — a reply's table shows as its `|` rows.
- **The user's turns as the user.** With secretary mode working (the probe's `businessMode == 1` and a connection) a
  prompt, a mid-turn message and a slash command are sent AS THE USER (`_sendAsUser`, plain text); otherwise the bot posts
  `⌨ HH:MM · <first line>` (⚙ for a prompt the runner sent, when the queue still holds it), the whole prompt in a folded
  quote when it is long. A refused send as the user puts the bot's line in its place at once (a higher priority than the
  rest of the batch, so the order holds); three refusals in a row turn secretary mode off, as for a live prompt. The echo
  guard's entry for a history send lives 90 minutes instead of 2 (`kHistoryEchoMs`: a history message can wait long
  behind the live traffic and the flood budget), so an old prompt of the history that Telegram hands back is never
  queued again. ⚠ On this machine secretary mode is NOT
  connected (no `business_connection` update has ever arrived): BotFather's "Secretary Mode" switch is only the bot's
  side; the user must also add the bot under Telegram Settings → Business → Chatbots (Telegram Premium). Until then the
  user's turns are the bot's ⌨ lines.
- **The reader** (`SplitHistoryWindow`, `MessagingModels.h`; `ReadHistoryWindow`, `Messaging.cpp`): windows of 1 MB
  (growing to 64 MB when a window holds no complete line — a pasted image can make a line megabytes long; a longer line
  is skipped), cut at the start of the last turn begun inside, so every turn is rendered whole with its reply. A turn
  longer than a window is cut and goes on in the next (its reply is found where it ends); a turn that ends exactly at a
  window's edge with no turn after it in the window shows its reply as narrative.
- **Pacing and order.** History messages have their own, LOWEST send priority (`SendPriority::History`): the send loop
  takes one only when nothing else is queued, at most one per 2 s (`kBackfillGapMs`), and only while the last minute
  holds fewer than 18 calls of any kind (`kHistoryCallsPerMinute`, the CALL WINDOW `_recentCallsMs`, fed by the send loop
  and the tick's direct calls) — so ~18 history messages a minute when nothing else runs, fewer while the live
  traffic runs, which always goes first; after any 429 the replay pauses 5 minutes (`kHistoryFloodPauseMs`,
  `_noteFlood`, logged `[msg] history replay paused …`), live messages go on. Measured in the first live run (before
  the window): ~27 messages a minute for ~11 minutes earned a 429 (retry after 40 s) and then ran 5 more minutes without
  one — Telegram's budget for this chat drains near the documented group limit of 20 a minute, not at the 1 a second of a
  private chat. The pump (`_pumpBackfill`, every tick) keeps ONE batch (one window's messages) in the outbox at a time;
  each TURN is committed as soon as its last message is answered (`PlanHistoryPosts`: the window rendered turn by turn,
  the turn's last post carrying where the next turn starts), so a stop midway re-sends at most the turn that was going
  out — the first build committed only whole windows, and its 00:07 restart repeated part of one window in b480b2d7's
  topic. A batch is "stalled" only when all its messages left the outbox and none was answered for 30 minutes
  (`kBackfillStallMs`; a batch held by the budget is never stalled); it is then dropped and read again. The topics go
  most recent first (the highest-ranked in MOST RECENT order with history pending), so the sessions the user cares about
  now get their history first; the pump waits for the start-up hold (the order keys come from the re-homed sessions —
  the first build began an old session's replay at a restart) and, during a recreation, for the new list (at most 5
  minutes).
- **The card and the live mirror.** The card is posted first, above the history, with the line *"⏳ the session's history
  is being added below; the live conversation follows it"*; it does not chase each history message down (that would
  double the replay's calls) and is re-posted ONCE at the bottom, without the line, when the topic's history is in. For
  that, a batch's commit stamps the topic's last post (`lastPostedMs`) with the commit time: a post is stamped when it is
  QUEUED and a card when Telegram ANSWERS, so a history queued before its card went out (a new topic: both in one tick)
  read as older than the card, and the card stayed above the history (the first live run's first topic, 23:49). The
  live mirror of the topic waits meanwhile and then goes on from where the history ends, so whatever the session did in
  between follows in order.
- **The list's order after a replay** (`_resortTick`, `PlanTopicResort`). Telegram lists topics by their last message, so
  a replay that goes most recent first leaves the list in REPLAY order (the most recent at the bottom). When a
  recreation's replay is in, the list is RE-SORTED: the shortest set of card re-posts that puts it in MOST RECENT order
  (the top part of the desired order, re-posted lowest-ranked first, the top one last — after a full replay, all but
  one). The re-posts go out ONE per tick, and only while the call window has room for their two calls (the old card's
  delete, the new card's send): all at once, 48 re-posts are ~60 calls a minute, over the chat's flood budget
  (`_resortQueue`; the first build, 0.0.1.19 on dev, still marks them all at once). Afterwards, at most once a minute and only when everything is quiet (nothing queued, no replay, no session
  Running, nothing posted for 30 s), a list that drifted is fixed the same way when that takes at most 24 re-posts; a
  longer fix is logged once and left to `/recreate` (it happens when an old session is resumed and not used: its
  topic sits on top while its MOST RECENT key is old, and only re-posting every topic above its rank can move it down).
  **Changed by §21.52 (2026-11-11):** the whole list is re-sorted only after a RECREATION's replay (a persisted flag, not
  "some replay is pending"); every other re-sort puts only the list's top 24 in order (`PlanTopicResortTop`), never skipped,
  and the cards a re-sort replaces are deleted together in one `deleteMessages`.
- **Layout 2.** `kTopicLayoutVersion` is 2, so the first start of this build makes the topics again once (§21.8's
  recreation), this time with their history; the notes in the 🔎 Search topic and `/recreate`'s question say so.
- **Logs:** `[msg] history replay of <sid8> started|goes on: bytes A to B of its transcript into thread N`,
  `[msg] history in for <sid8>: N message(s) from K KB of transcript, S s after the topic was made; …`,
  `[msg] history replay done: N message(s) into M topic(s); …`, `[msg] re-sort after the history replay: …` /
  `[msg] re-sort (the list drifted): …` / `[msg] re-sort skipped: …`, and on trouble `[msg] history of <sid8>: …`
  (a batch dropped as unanswered, refused messages, a transcript gone or shorter), `[msg] history replay paused 5 min:
  Telegram refused a <method> (429, …)`. The traffic line counts the replay's `sendMessage` calls with the rest.
- **Tests** (`TestMessaging`): the day key and day text; `RenderHistory` — the day lines, the user's posts with the
  bot's line in their place, the packed narrative (folded tool lines, a labeled failure), the reply as its own message,
  a turn cut by the reader's window and its rest, a mid-turn message, a slash command, a runner prompt (⚙), an
  interrupted turn, and 200 tool lines packed under the limit with none lost; `SplitHistoryWindow` — the end reached,
  the cut at the last turn's start, a turn longer than the window, a torn last line, a window with no complete line, a
  fork's copied prompt, each item's line offset; `PlanHistoryPosts` — each turn's last post commits where the next turn
  starts, the window's last turn its end, with the day; `PlanTopicResort` — in order, reversed, a low-ranked topic on
  top, a swap in the middle, a topic missing from the list; the record's round trip and `TopicBackfillPending`; layout
  2; the replay's lowest priority; the card's history line; the `Answer` item (one answer, several, a plain tool result
  stays one, a conversation message) and its post between the question and the reply; a url with balanced parentheses,
  and one with unbalanced. m5, isolated on HEAD df476bc4c + the first build: 7214 checks; on 0e12a9ea3 + the flood
  budget and the per-turn commits: 7220; on 7df005d3a + the answers and the link fix: 7230 — the 3 known
  TestTaskbarBadge failures only, each time.
- **The live run** (dev, this machine, the owner's bot; 2026-10-16 23:44 → 2026-10-17 01:34):
  - **0.0.1.18** (0e12a9ea3, `Q:\agentmaster-layouts\Debug`, swapped 23:44:11, downtime 8.0 s): the start-up hold ended
    at 127 s; the layout-2 recreation deleted the 48 old topics in 60 s and made 48 new ones in 69 s (23:46:28 →
    23:48:37), in MOST RECENT order; the replay began at once with ba1ee743 (the session under QA: 8 messages), then
    9c3454bb (82 messages in 166 s — one per 2 s, as designed).
  - 23:49 — the first topic's card stayed ABOVE its history (the commit-time stamp, above). 23:59:54 — a **429**
    (retry after 40 s) after ~11 minutes at ~27 messages a minute: the flood budget (above).
  - **0.0.1.19** (`Debug-B`, swapped 00:07:45, downtime 6.2 s): the call window at 18 a minute; no 429 after it — the
    traffic lines read 180–185 calls per 10 minutes for the rest of the run. Its restart repeated part of one window in
    b480b2d7's topic and began an old session's replay before the start-up hold ended (both fixed in 7df005d3a, live
    from 0.0.1.20).
  - **0.0.1.20** (1f57b733c — 7df005d3a, 94fe32d03 and 45e3813bd with the other session's committed Search work —
    `Debug`, swapped 01:09:39, downtime 6.5 s, 20 s after a topic's history was in: the first messages of the next
    topic, 3d7a87b8, repeat once): it waited for the start-up hold (120 s), went on by rank from each topic's committed
    position, and from then on rendered the user's answers.
  - **01:28:33 — the replay was done:** all 48 topics, 1,600 history messages (the offline estimate was 1,175: the real
    renderer adds day lines and splits a narrative at its blocks), 1 h 40 min from the recreation. The re-sort released
    47 of 48 card re-posts one at a time, 01:28:33 → 01:33:49, no 429; afterwards the list (by the posts' own stamps)
    read in exactly the MOST RECENT order the recreation had logged — 0 of 1,128 topic pairs out of order, ba1ee743 on
    top (it had run a turn at 00:32), the oldest session (18 Sep) at the bottom. No HTML refusal, no exception.
  - **Open:** (1) the topics replayed before 0.0.1.20 do not show the user's answers to questions (a `/recreate` replays
    everything with them, ~1 h 40 min); (2) every restart re-edits ~2–3 times per card (125 edits in the 10 minutes after
    the 01:09 swap, 101 after the 23:44 one) — not the replay's, a cost to look into; (3) Markdown tables in replies stay
    `|` rows; (4) secretary mode is not connected, so the user's turns are the bot's ⌨ lines; (5) the user's look at the
    topics on the phone.

### 21.10 The Search answer as evidence cards, and an agent that reads before it shows (2026-10-17)

> Status: written 2026-10-17 (session cb14b056). Built into dev 0.0.1.20 (2026-10-17 01:09, the build of 1f57b733c, which
> holds this work) and production 0.6.8.21 (2026-10-17 12:01) — a string probe of both installed DLLs, 2026-10-18. Used live
> on dev (the requests of 2026-10-18 08:26 and 12:36 behind §21.20); production's Search topic has had no request. The
> agent's half is `SESSIONS.md` §9.12.

**The user's choices** (after "Kindly work on the answering format better, show me 3 variations to choose from" and
"Does the search agent read the compact transcript of every session it matches against?"): the format **"C · Evidence
cards"**, variant **"C1 · One quote per card"**; the agent must **read every candidate and be able to grep the
transcripts**; both **Telegram and the Sessions page**. Before, the answer was one sentence ("…are on the screen…",
seen live) and a numbered line per session (title, state word, folder, "5m ago"), and the agent showed what a search
matched by title or path without reading it.

- **The answer** (`BuildSearchAnswerHtml`, MessagingModels.h, pure): the agent's verdict (escaped), then per listed
  session `<b>N</b> <glyph> <b>title</b>` (the short id when nothing knows a title; the title's first line, ≤ 100
  characters), a facts line `folder · day · N prompts` (the folder's last segment; `SearchDayText`: today / yesterday
  / "11 Oct" / "11 Oct 2025", local time, day first like `TgClockText`; parts that are unknown are left out), and the
  agent's `why` as one `<blockquote>` (left out when it gave none), then "(N more not listed …)". "Nothing found." when
  there is nothing at all. A long answer is split by `_sendText` (the buttons stay on the last part).
- **The glyphs** (`SearchPickStateGlyph`): 📦 closed, 💤 an idle tab, 💬 a topic of its own — the old row words
  ("closed", "idle tab", "has a topic") stay in the log line of a pick.
- **The pick menu** (`BuildSearchPickMenuHtml`): `<b>N · title</b>`, the whole folder and the branch, when it ran
  (`SearchSpanText`: "11 Oct 14:02 → 16:40", one date for one day, both across days, clock times today) and its
  prompts, the same quote, and `<i><glyph> <the state line></i>`; the buttons are unchanged (§21.7). The old closing
  question "Resume or fork it?" is gone: the buttons ask it. A pick of a session this run did not list (after a
  restart) shows what the registry knows (`branch`, `convCreatedUnixMs`, `convLastActivityUnixMs`), with no quote.
- **The row** (`SearchRow`, Messaging.h) gained `why`, `branch`, `createdMs`, `prompts`. The bridge fills them
  (`RowsFrom`): the why from the Shown event (`SessionSearchEvent::reasons`, index-aligned), the times and the count by
  the Sessions page's own rules (`SessionSearchLastActivityMs`, `SessionSearchCreatedMs`, `stats.userPrompts`); the
  title and the folder keep the bridge's rules on purpose (no "(no prompt yet)" placeholder, no project-folder
  fallback), because a pick's Resume launches with them.
- **The help text** of the topic says the agent reads the sessions it finds and quotes the evidence it saw.
- **Tests** (`TestMessagingSearch` §5): the day words (today, yesterday across a month and a year, this year, an
  older year, unknown), the menu spans, the whole answer of two cards (a quote, a session known only by its id, the
  count not listed), "Nothing found.", the escaping of a title and a quote, distinct glyphs, and both menus.
- **Not done:** the answer's look on a phone (the blockquotes' spacing) is unverified.

### 21.11 Rich messages, verbose or conversation-only topics, a state glyph in every topic name, a secretary bot (2026-10-17)

> Status: written 2026-10-17 (session 0b1f8635); LIVE on dev 0.0.1.21 (`Q:\agentmaster-layouts\Debug-B`, a purged full
> rebuild, 03:08), and in production since 0.6.8.21 (2026-10-17 12:01, the Release build of ac6b4c974, §21.12.5). Checked
> live: the glyph renames and their notice deletes; the rich Markdown as
> Telegram parses it. Still open: §21.11.5.

**The user's four requests** (2026-10-17, after the §21.9 replay): "Can the threads name be edited to have an emoji
representing the status of the tab/thread similarily to how tabs present"; "When recreating the threads, prompts/messages
sent to claude by the user should be sent to the thread using secretary (bot acting on user's behalf posting in his
name), search online how it works"; "The threads should have global and personal verbose mode (telegram specific verbose
mode, not claude code's verbose) where: Verbose shows like now, the bash commands and more; Non-verbose: historically
shows only user's prompt and the assistant's turn's last message - so we get user->assitant->user->assistant messages.
User can recreate a specific topic as verbose or all, incl configuring the default for all (which is non-verbose by
default)"; "each message from claude code is most of the time markdown but we are plain text so markdown tables are not
showing beyond unformatted ascii".

#### 21.11.1 Claude's Markdown as RICH messages (tables, headings)

- **What Telegram offers** (Bot API 10.1, `sendRichMessage` + `InputRichMessage`): a message given as `markdown` (GitHub
  Flavored Markdown "where possible", with "arbitrary HTML" whose supported tags are parsed), `html` or `blocks` —
  headings, lists, task lists, TABLES (≤ 20 columns, inline formatting only in a cell), quotes, fenced code, `<details>`
  collapsible blocks (Markdown is parsed inside them), footnotes, math. Limits: 32,768 characters, 500 blocks.
  `editMessageText` takes `rich_message` too. The HTML parse mode of `sendMessage` (what §10.3's converter targets) has
  no table form at all — a table came out as its pipes.
- **Measured** (`richtest.py`, the bot's own chat, each message read back from the API's parsed `rich_message` and
  deleted): a `<`-tag Telegram does not know is DROPPED with its text ("List<int>" → "List"); `&lt;` restores it,
  `\<` does not; the other backslash escapes work (`\* \_ \| \$ \= \- \# \[ \] \` \~`); a single line break inside a
  paragraph is a space (GitHub's rule) and two trailing spaces keep it; `$5` stays text, `$HOME` becomes a cashtag;
  `<details><summary>…</summary>` around a fenced block is a collapsible block.
- **The preparation** (`TgPrepareRichMarkdown`, TelegramFormat.h, pure): every `<` outside code becomes `&lt;`; fenced
  blocks and inline code spans are copied exactly; a line another non-blank line follows gets two trailing spaces
  (Claude writes for a terminal that keeps its line breaks); a TABLE ROW (a line that starts with `|`) gets none; a line
  that starts with `<details>`, `<details open>` or `</details>` keeps its tags and a `<summary>…</summary>` right after
  the opening tag (`detail::MdKeepCollapsibleTags`) — the history's tool groups are such blocks.
- **The split** (`TgChunkMarkdown`): ≤ `kRichChunkMaxChars` (24,000 UTF-16 units — the room up to the 32,768 limit is
  for what the preparation adds) and ≤ 400 lines (the 500-block limit) per part, cut at a blank line outside code where
  one exists; a part that ends inside a fenced block closes it and the next part opens it again with the same line; a
  line longer than a part is cut hard, never between the two halves of a surrogate pair. A prepared part still over
  `kRichMessageMaxChars` (32,000: thousands of `<`) goes as HTML.
- **Our own lines** (`TgMdEscapeText`): a question, an option, an API error as Markdown that shows as typed — the
  formatting characters backslash-escaped, `<` → `&lt;`, `&` → `&amp;`, a number at a line's start kept a number
  (`1\.`), every line break kept.
- **The sender** (`MessagingService::_sendRich`): the parts as `sendRichMessage` items (silent but the last, `onDone` on
  the last, the reply reference on the first). A part Telegram refuses — any 400 that names no missing chat or thread,
  or a 404 (a Bot API without the method; then no rich message is tried again this run) — goes again as HTML **in its
  own place**: the caller's HTML for a message of one part, else that part through `TgMarkdownToHtml`. The place is kept
  by a new outbox order, `(priority, seq, subSeq)`: a message's parts share its seq, part j sits at `j × 4096`, its HTML
  fallback's chunks after it, and an HTML chunk's plain-text fallback (the old "can't parse entities" rescue, which went
  out at Final priority with a new seq — after later messages) now takes the slot right after the refused chunk too
  (`_htmlItems`, shared by `_sendText`). `_enqueue` keeps a seq an item brings.
- **What goes rich**: the final reply of a turn, the remarks (verbose), a plan ("📋 **Plan ready for approval** …" +
  the plan), an interrupt's text + "■ *interrupted*", and in the HISTORY replay the replies, the narrative and its tool
  groups. The ⌨ prompt lines, the questions, API errors, the work log (edited in place), the cards and every notice stay
  HTML (`sendMessage`). The traffic census counts `sendRichMessage` on its own.
- **The switch**: `AppSettings::messagingRichMessages` (default on; the cog's Messaging tab, "Send Claude's Markdown as
  rich messages (tables, headings)") — off = the HTML of §10.3, for a Telegram app too old to show rich messages.

#### 21.11.2 VERBOSE or the CONVERSATION ONLY — per topic, with a default for all

- **The modes**: verbose = the topic as before (§21.5/§21.9): the assistant's remarks, a work log of the tool calls,
  failed results, compactions. The conversation only = the user's posts (the prompt, a message typed while the turn ran,
  an answer, a slash command) and each turn's LAST message, plus the questions and plans that asked the user something,
  and an interrupt or an API error that ended a turn — user → Claude → user → Claude.
- **Where it is set**: `AppSettings::messagingVerbose` is the default for all topics (default OFF — the user's rule; the
  cog's "Topics show the work (verbose)"); `TopicRecord::verbose` overrides it per topic (-1 follows the default, 0, 1;
  persisted). `TopicIsVerbose` resolves it.
- **Commands**: `/verbose` in a session topic shows the topic's mode with buttons (Verbose · Conversation · Follow the
  default); `/verbose on|off|default` sets it. In the 🔎 Search topic `/verbose` (buttons, or `on|off`) sets the DEFAULT
  (a settings.json read-modify-write, live at once). A change applies to the messages from then on.
- **Recreating in a mode**: `/recreate` in a session topic offers "This topic · verbose / conversation" (the topic is
  deleted and made again at once with its session's whole history in that mode; `TopicRecord::verbose` keeps it; one per
  tick, `_recreateOneTopic` through `_recreateOne`; the outcome is the button's toast, the topic it sat in being gone)
  and "All topics · verbose / conversation"; `/recreate` in Search offers the latter two. Recreating all sets the chosen
  mode as the default first (the per-topic modes go with the old topics), then runs the §21.8 recreation.
- **The live mirror** (`_applyItems`): in the conversation-only mode a tool call drops the text gathered before it (a
  remark is not the turn's last message) instead of posting it, no work-log line is written, failed results and
  compactions are skipped, the text before a question is dropped. What is left when the turn ends is its final reply.
- **The history** (`RenderHistory(…, verbose)`, `PlanHistoryPosts(…, verbose)`): the same rule. Every bot post carries its
  Markdown (`HistoryPost::markdown`) beside the HTML: Claude's text as written, our lines escaped, a remark's tool calls as
  `<details><summary>🔧 Bash ×3, Edit</summary>` around a fenced block whose fence is longer than any backtick run in the
  lines. The day lines and the user's lines stay HTML only.

#### 21.11.3 The state glyph in every topic name

- **Since §21.22 (2026-10-18, NOT BUILT yet) the state is the topic's ICON**, and the name keeps the color square and the
  title (`🟦 title`): Telegram draws a topic that has no icon of its own with the name's first character inside, so the
  glyph showed twice. The glyph below is now the FALLBACK form, used for a run in which Telegram refuses an icon; the
  rename rules below apply to both forms.
- **The glyph** (`StateGlyph`): the tab strip's status dot as an emoji — Running 🔵, Waiting for you 🟡, Needs approval
  🟠, Error 🔴, Done (claude exited) 🟢, Idle ⚪ (the tab's dot is gray; Telegram has no gray circle). The name is
  `TopicDisplayName(state, title)`: the glyph, a space, the title (≤ 120 units, "…", never cut inside a pair).
  `TopicRecord::title` keeps the BARE title (the sync compares it with the tab's), `nameState` the state the name shows
  (-1 = none yet), `nameSetMs` when it was set (both persisted). A topic made by an older build has no glyph and is
  renamed once.
- **When a name follows the state** (`PickStateRename`, pure, + `_stateNameTick`): at most ONE rename per tick, only for
  a state that has held `kNameStateSettleMs` (8 s — a short turn's Running ↔ Waiting flicker renames nothing), at least
  `kNameRenameGapMs` (30 s) after the topic's last rename, the states that need the user first (Needs approval, Error,
  Waiting for you, then the rest), and only while the last minute holds fewer than `kNameRenameCallsPerMinute` (12)
  calls and no 429 pause runs; never in the start-up hold or a recreation. A title change still renames through the
  sync's plan (its Rename / Create / Rekey ops carry the state), with the glyph.
- **The "topic renamed" notice**: Telegram posts a service message for every topic edit; the bot gets its own back
  through getUpdates (like the `forum_topic_created` of every topic it makes) and DELETES a `forum_topic_edited` one
  (Backfill priority; three refusals in a row stop the deletes). A rename therefore costs two calls. **Changed by Telegram
  (about 2026-10-30, §21.53):** an edit of a topic in a private chat makes no service message any more, and an existing app
  keeps showing the topic's old name and icon.

#### 21.11.4 The SECRETARY: the user's turns as the user's own messages

- **How Telegram's Secretary Mode works** (core.telegram.org/bots/features, "Business Bots"; read 2026-10-17): the bot
  enables Secretary Mode in @BotFather; the user connects it to their account (Telegram → Settings → Chat Automation —
  formerly Business → Chatbots; since Bot API 10.0 no Premium is needed; ONE such bot per account) and chooses which
  chats it may access; the bot gets a `business_connection` update with the rights (`can_reply` covers "private chats
  with incoming messages in the last 24 hours") and sends on the user's behalf with `business_connection_id`. And, the
  part that decides the design, "Communication via Business Accounts": "If a bot is connected to a business account
  using Chat Access Mode, it can send messages to OTHER bots used by that business account. This requires Bot-to-Bot
  Communication Mode to be enabled for the bot that is sending the messages." A bot posting into its OWN chat with the
  user on the user's behalf — what §21.5's probe tries — is not documented.
- **So two paths**, one code path (`_sendAsUser` sends with the client of whichever bot holds the connection,
  `MessagingState::businessBotId`):
  1. **A second, SECRETARY bot** (new, optional): its token in Credential Manager
     (`Agentmaster:messaging:telegram-secretary:<profile leaf>`, the cog's "Secretary bot token (a second bot)"); the
     service makes a client and a poller of its own for it (`_secretaryPollLoop`: getMe once — its id, and
     `can_connect_to_business`, i.e. Secretary Mode on in @BotFather — then getUpdates with `allowed_updates` =
     `business_connection` ONLY, so it never receives the chats it may access; its own offset, `secretaryUpdateOffset`,
     reset when the bot changes; one poller per token machine-wide, like the topics bot's). A changed secretary token
     restarts the service at the next Apply. Its sends go through the same outbox (`OutItem::asSecretary`), in order with
     the bot's posts. The topics bot drops the copies it receives: they carry `sender_business_bot`, and the echo guard
     knows their text.
  2. **The topics bot itself** connected under Chat Automation: §21.5's path, unchanged — the probe finds out.
  A disconnect of the bot that does NOT hold the stored connection changes nothing (moving the connection between the
  two bots sends one a disconnect and the other a connect, in any order). The probe (one message as the user in the 🔎
  Search topic) runs after every connection; a refusal now explains the second-bot route.
- **The setup** (in the cog, under "SECRETARY (OPTIONAL)"): @BotFather → /newbot → paste its token; in @BotFather turn on
  its Secretary Mode and Bot-to-Bot Communication; Save; in Telegram → Settings → Chat Automation add the second bot, let
  it reply, and let it reach the chat with the topics bot. The cog's status line (`StatusText`) says where it stands:
  off / running and waiting to be connected / connected without the right to reply / checking / works (sent by @bot) /
  refused (with Telegram's reason) / a problem of the secretary bot (Secretary Mode off, token refused, polled
  elsewhere, the same token as the topics bot).
- **The history** already sends the user's turns as the user while secretary mode works (§21.9: `_pumpBackfill`'s
  `asUser`); a topic recreated after the secretary works carries them as the user's messages.

#### 21.11.5 Tests, the build, and what is open

- **Tests** (`TestMessaging`, the §21.11 blocks): the preparation (escapes, code spans and fences as written, hard breaks,
  none for a table row or before a blank line, the details tags kept and their summary escaped, a details tag inside a
  line escaped, CR dropped); the split (300 paragraphs, each part fits and starts at a paragraph, none lost; a 100-line
  code block closed and reopened with its language, no line lost; 300 emoji in one line never cut inside a pair); the
  escaping of our lines; the conversation-only history (user, mid-turn user, question, answer, reply — no narrative; an
  interrupted turn; a reply's table as written); the verbose history's details block (summary "Bash ×2, Edit", a 4-tick
  fence around a line holding three); the plan in both modes; the glyphs, the display name and its cut; the rename
  picker (urgency, the settle, the per-topic gap, an unknown clock, a session not live); a create carrying its state;
  the state file's new keys and an older file; both settings and their defaults. The isolated m5 run: 7,396 checks, the
  3 known TestTaskbarBadge failures only. `/Zs /W4` of Messaging.cpp + Messaging.Inbound.cpp: clean.
- **The build incident**: the first dev build of this work (0.0.1.21, incremental) crashed 2 s after the start-up hold
  ended — an AV in `std::_Container_base12::_Orphan_all_locked_v3` under `TerminalPage::_SidePanelSelectSession`'s
  assignment to `_sidePanelSelectedId` (`TerminalPage.AgentSidePanel.cpp:3101`), i.e. a member at another offset than
  the code expected. `AppSettings` (SessionModels.h) had gained two fields, and the incremental build left objects
  compiled against the old layout — exactly the build-install skill's §5.8 rule ("purge whenever SessionModels.h …
  changes"), which this build skipped. The purge (`Generated Files`, `obj\x64\Debug\TerminalApp`, `TerminalAppLib`,
  `agentmaster-cli`, `agentmaster-sessiondb`) and a full rebuild fixed it.
- **Checked live** (dev 0.0.1.21, 2026-10-17 03:08–03:20): the start-up hold ended at 03:10:16 and the first glyph
  rename went at 03:11:34 ("🔴 perf", "🟡 Agentmaster", …), then one about every 2 s until the call window filled; the
  traffic census of the first 10 minutes read `editForumTopic=42 deleteMessage=42` — Telegram DOES post a "topic
  renamed" notice in the bot's private chat, the bot gets each back through getUpdates, and every one was deleted (no
  refusal). The rich path, offline through the app's own code (`prepmd`, a probe that runs `TgChunkMarkdown` +
  `TgPrepareRichMarkdown`) and then sent to the 🔎 Search topic and deleted: a Claude-like reply came back as a heading, a
  paragraph whose line breaks and `List<int>` (in and outside code) are kept, a TABLE block (header row, a right-aligned
  column, `compile <TerminalApp>` and a bold cell intact), an ordered list, a `cpp` code block with `<typename T>`, a
  quote with a link whose url holds parentheses, and "$5 … x < y && y > z" as text; a verbose narrative's tool group came
  back as a `details` block titled "🔧 Bash ×2, Edit" holding the `text` code block (a three-backtick run and `"a<b>"`
  intact). The same 10 minutes held 123 card edits — the restart re-edit the §21.9 run already counted (125), not this
  work.
- **Open** (live): a reply's table on the phone and the desktop app (the API's parse is checked, not the clients'
  rendering; an app too old for rich messages is what the switch is for); a refused rich part falling back in its
  place; `/verbose` and the four recreate buttons; whether a rename moves a topic up the list for a moment (the notice is
  its last message until it is deleted); the secretary bot end to end — it needs the user's second bot and the Chat
  Automation step, nothing can be checked without them.

### 21.12 The user's line, the reply that quotes it, the status on the prompt; one bot per install (2026-10-17)

> Status: written 2026-10-17 (session 0b1f8635); LIVE on dev 0.0.1.22 (`Q:\agentmaster-layouts\Debug`, a purged full
> rebuild, 11:24), on the NEW dev bot. LIVE in production 0.6.8.21 since 12:01 (`Q:\agentmaster-layouts\Release`, a
> Release build of ac6b4c974, swapped by a one-shot task at the end of session 0b1f8635's turn, the bot switched on while
> production was stopped — §21.12.5).

**The user's requests** (2026-10-17 morning): "1. Lets introduce the changes to the user message: a. "👤 You · 14:02 · typed
at the PC" (or "📱 from the phone", "⚙ runner")\n<the prompt>" b. Make each reply a reply to its prompt. Send Claude's
final reply with reply_parameters pointing at that turn's prompt message. Telegram then shows a small quote of your prompt
at the top of the answer, so every pair is visibly you → Claude. This costs no extra calls; the prompt's message id only has
to be kept for the turn. c. A stronger, consistent marker. Replace the subtle ⌨ with a bold 👤 You header. d. A status on
the prompt itself. Edit the prompt line from "⏳ running"/"🔴 error" and others to "✅ answered" and when no longer the last
prompt user sent, remove the status on the prompt itself." and "2. We have a release version of telegram and a debug version
of telegram. The one used by debug should move to the release agentmaster … The new debug: <token>. Kindly do the move".

#### 21.12.1 The user's lines

- **One format** for every line the bot posts in the user's place, live and in the history (`BuildPromptLineHtml`,
  `BuildAnswerLineHtml`, `BuildCommandLineHtml`, MessagingModels.h, pure): a bold **👤 You** header, the clock (local), what
  it is — "typed at the PC", "📱 from the phone", "⚙ runner" (`PromptSource`), "mid-turn" for a message typed while the turn
  ran, "↩ answer", "command" — and, on the turn's prompt, its status; then the words on the next line (escaped; past 600
  characters or 8 lines an expandable quote; cut at 3,000 — an edit cannot be split). The old `⌨ HH:MM · <first line>` and
  `⚙` lines are gone.
- **Where the source comes from**: live, the session's queue (`QueuedPrompt::remoteSource` = a message of this topic, origin
  Autorun = the runner); a prompt sent from this topic is still not mirrored (the user's own message is there) — except one
  that WAITED in the queue behind a turn, which the bot posts again when the queue sends it, as "📤 sent from the queue"
  (§21.44). In the
  history the same queue decides, so a phone prompt replays as "📱 from the phone".
- A send AS THE USER (the secretary, §21.11) stays the user's own bubble with no header.

#### 21.12.2 The reply quotes its prompt

- The turn's final message (the reply, a question, a plan, an interrupt, an API error — every `_postFinal`) is sent with
  `reply_parameters` = the turn's prompt message, `allow_sending_without_reply` true. **No extra call**: the id is the
  prompt send's own answer.
- **How the id reaches the reply** (`MessagingService::PromptRef`, an object shared behind a pointer — the tick works on a
  COPY of a session's mirror and writes it back, so a field a send's callback wrote meanwhile would be lost): the prompt
  line's `onDone` stores its message id; the reply's outbox item carries a pre-send hook (`OutItem::beforeSend`,
  `_applyReplyRef`) that reads it when the item GOES — the send loop makes one call at a time, in order, so the prompt has
  answered by then. A prompt sent from the phone: its id is the user's own message (from `remoteSource`), known at once. A
  prompt sent as the user by the secretary bot: its id in THIS bot's view comes with the echo the topics bot receives
  (`_notePromptEcho`, matched by the text's hash); until then, or when a send was refused, the reply goes without a quote.
- **The order fix it needed**: prompt lines went at the New priority and replies at Final, so a fast turn (prompt and reply
  read in one tick) posted the reply FIRST. Prompt lines now go at Final, the reply's priority, in queue order.
- **The history** marks each turn's prompt and reply (`HistoryPost::turnPrompt` / `turnReply`); `_pumpBackfill` keeps the
  turn's PromptRef while it queues the batch, so the replayed reply quotes the replayed prompt too (not a prompt replayed as
  the user — that id is in the user's view).

#### 21.12.3 The status on the prompt itself

- **Only the LAST prompt** carries a status (`TopicRecord::prompt*`, persisted, so a restart keeps updating it): ⏳ running,
  🟠 needs you, ✅ answered, 🔴 error, ⏹ ended, ■ interrupted (`PromptTurnStatusFor`: Running, Needs approval, Error, Done,
  and at rest answered — or interrupted when the user stopped the turn). When the next turn's prompt arrives, the previous
  prompt's status is removed (a message typed mid-turn is not a turn's prompt and changes nothing).
- **Our line** (typed at the PC, the runner's, a refused send as the user): the status is an EDIT of the line
  (`editMessageText`, the cards' priority, keyed per message so a newer status replaces one still queued). **The user's own
  message** (from the phone; sent as the user): a bot cannot edit the user's words, and Telegram allows a fixed reaction set
  (no ⏳ / ✅ / 🔴), so the status is a REACTION: 👨‍💻 running, 🤔 needs you, 👌 answered, 💔 error, 😴 ended, 🙈 interrupted;
  none once a newer prompt was sent. A phone prompt that FAILED keeps its 👎 (it never became a turn).
- A new state shows once it has held `kPromptStatusSettleMs` (3 s — a recon synth undone a pass later must not edit twice);
  an Error at once. Cost: two edits (or reactions) per turn — ✅ at the end, removal at the next prompt.
- **A fix it needed**: `_syncReactions` re-set 👨‍💻 on every Sent phone prompt of every queue after each restart (`_reacted` is
  per run) — a burst of calls that would also undo the statuses. A prompt picked up before the run saw it queued is now
  recorded, not reacted.

#### 21.12.4 One bot per install — the move

- **Before**: `@ExampleSessionsBot` (1000000001) was polled by the DEV install; the RELEASE install had no bot.
- **The new dev bot**: `@ExampleSessionsDevBot` (1000000002, created by the owner; Threaded Mode ON — checked with a
  read-only getMe). Its token is in Credential Manager `Agentmaster:messaging:telegram:.agentmaster-dev` and in the hub file
  `K:\source\telegram\ExampleSessionsDevBot.env` (untracked, like the other bot's).
- **The move** (11:24): dev's GUI stopped (no session was running); dev's state file (the old bot's 48 topics, the Search
  topic 22371, the update offset) COPIED to the release profile (`~\.agentmaster\messaging\telegram\state.json`), so the
  release, once its bot runs, knows the old topics: it deletes them as "closed" after its start-up hold (they are dev's
  sessions) and keeps the Search topic; the old bot's token copied to `Agentmaster:messaging:telegram:.agentmaster`; the new
  token stored for dev; dev swapped to 0.0.1.22. Dev's log: `the bot changed (@ExampleSessionsBot ->
  @ExampleSessionsDevBot): … reset`, `connected as @ExampleSessionsDevBot (topics enabled)`, a new Search topic
  (thread 25027). The hub map (`K:\source\telegram\CLAUDE.md`) and the old bot's file header say who polls which bot now.
- **⚠ Production could not run it as it was**: production is 0.6.8.20 (`Q:\agentmaster-layouts\Release-B`, swapped 06:22
  today), whose TerminalApp.dll was built on 2026-10-14 — before the Telegram feature existed (2026-10-16; a probe of the
  DLL finds none of its strings). The user's answer (2026-10-17): build and swap production now, the bot on (§21.12.5).

#### 21.12.5 Production gets the bot (2026-10-17 midday)

- **The build**: a purged Release build of HEAD ac6b4c974 (`SessionModels.h` and `SessionRegistry.*` changed since the last
  Release build, dd8e97e35) into `Q:\agentmaster-layouts\Release` while production kept running from `Release-B`: 692 s
  ("Build OK in 685.7s"), 3 compilers, lowest free commit 22.1 GB. Checked: TerminalApp.dll bakes ac6b4c974 and holds the
  messaging strings (production's has none), the manifest is the unstamped Agentmaster 0.0.1.0, 192 icons, nothing runs
  from the folder. Agentmaster.exe (2026-10-11) and Microsoft.Terminal.Control.dll (2026-10-06) kept their dates: none of
  their sources changed since (git log).
- **Why the bot is switched on by a script, at the one safe moment**: 0.6.8.20 saves `settings.json` from its own settings
  struct, which has no messaging fields, so any save it made (a cog Save, a sort toggle's read-modify-write) would have
  dropped "Run the Telegram bot" written before the swap. The swap runs `-NoLaunch`; while nothing of production runs, a
  helper writes `messagingEnabled: true` + `messagingTelegramOwnerId` (a JSON load + dump that gave back the identical bytes
  for the release file, plus a backup copy beside it); then the app starts and reads them at its engine init.
- **Who runs the swap**: session 0b1f8635 runs INSIDE production, and the swap ends every production claude. So a one-shot
  scheduled task (Interactive, the user's own token) runs it outside production's process tree: it deletes itself, gates
  the layout, waits for 0b1f8635's turn to end (15 s at rest), takes the build mutex, gates again, waits up to 20 min for
  the other Running sessions (then cuts their turns off — the user accepted "a running turn is cut off"; such a turn reads
  Error after the restart), swaps, writes the two settings, launches, and watches the new instance up to 60 min for the
  bot's `connected as` line. The new instance first asks "Reopen your 4 previous Agentmaster windows?"; the engine, and so
  the bot, starts after the user's answer.
- **What its first start does** (measured before the swap, confirmed by the user): a topic for every tab that is not Idle —
  411 of production's 666 Claude tabs (406 are saved "Waiting for you", which decays to Idle only once READ and past the
  timeout), against dev's 48 — and dev's 48 old topics in that chat deleted as "closed" after the start-up hold; then the
  history replay, conversation-only by default: ~2,000 typed turns in those sessions (the Sessions sidecars' `userPrompts`),
  ~4,000 silent messages at 18 calls a minute — about an hour for the topics and their cards and four for the history.
  Live turns post meanwhile, slower.
- **Rollback**: `tools\Swap-AgentmasterLayout.ps1 -LayoutDir 'Q:\agentmaster-layouts\Release-B' -PackageName Agentmaster`
  (0.6.8.20; its settings saves then drop the two messaging keys again, and its bot does not run).
- **The outcome — production 0.6.8.21 runs the bot since 12:01** (the task's log, then production's hooks.log after the
  recorded offset): the task waited 55 s for the session's turn to end (11:59:37 → 12:00:32), took the mutex, passed the
  gate again, found no session Running. Meanwhile the USER had quit production (12:00:15 a first "close all windows",
  cancelled; 12:00:34 `[nav] quit confirmed (closing all windows)`), so the swap found no GUI to stop: drain 1.3 s (0 hosts
  left), register 3.2 s at the first attempt, the settings written (`setmsg: written: messagingEnabled=true,
  messagingTelegramOwnerId=123456789, 111 settings in all (verified)`, backup `settings.json.pre-telegram-20261017-120100`),
  the launch at 12:01:00 — about 26 s without production, counted from the user's quit. The new instance: `[msg] messaging
  started (owner 123456789, idle grace 10 min, topics conversation only by default, rich messages)` 12:01:03.9,
  `[msg] connected as @ExampleSessionsBot (topics enabled)` 12:01:04.8 (no Reopen dialog was seen by the watch), the four
  windows re-homed 69 + 543 + 7 + 48 Claude tabs and 4 shells, none skipped, by 12:04:41, `[msg] start-up hold ended 229 s
  after the start (every window restored)`; then dev's 48 old topics deleted as "closed" and **413 topics created** by
  ~12:25 (the estimate was 411), the history replay begun most recent first; no 429 at ~40–50 calls a minute
  (`[msg] traffic (10 min): createForumTopic=235 … sendMessage=249 … (496 calls)` at 12:21).

### 21.13 The title wears the tab's color, and a line tells a new title or color (2026-10-17)

> Status: written 2026-10-17 (session 13e76a66, commit 1ceee0a2a); LIVE on dev 0.0.1.23 since 13:16
> (`Q:\agentmaster-layouts\Debug-B`); not in production (0.6.8.21 is the build of ac6b4c974) — a production build and
> swap need the user's word.

**The user's request** (2026-10-17): "Can the title have a color background in all places we print title, that matches and
also detect change and change according / Also when title edited, can we send a message like whatsapp does for group chat
name changed (agentmaster on tab title change or color change should report to the bot and edit the title mentions,
efficiently)". Their answers: the topic name **"State, then color"** (`🟡 🟦 agent manager tab`, the card
`📌 🟦 agent manager tab`), with "Can we check if we can using markdown or html or whatever works"; the line **"Telegram's
own line"**, worded `"<from>" changed the title to "<to>"`.

#### 21.13.1 What Telegram can show (read and measured 2026-10-17)

- **The Bot API** (10.3, the reference read 2026-10-17): a topic's `icon_color` is one of six (0x6FB9F0, 0xFFD67E, 0xCB86DB,
  0x8EEE98, 0xFF93B2, 0xFB6F5F) and is set only by `createForumTopic`; `editForumTopic` changes the name and
  `icon_custom_emoji_id`, never the color; `getForumTopicIconStickers` lists 112 icons, none a color swatch; a custom emoji
  needs a Premium owner (or a Fragment username). A topic NAME is plain text.
- **A live test in the dev chat** (scratchpad `colortest.py`, its test topic — thread 26785 — left there for the user to
  see): (1) a square emoji — kept; (2) HTML `<span style="background-color">` — refused ("Tag span must have class
  tg-spoiler"); (3) HTML `<mark>` — refused; (4) a rich message's `==marked==` — kept, as a "marked" highlight the CLIENT
  paints in its own color; (5) a rich `<mark>` — the same; (6) a rich `<span style>` — the style dropped; (7) a custom-emoji
  entity — dropped (no Premium); (8) colored buttons (`InlineKeyboardButton.style`: danger red, success green, primary
  blue) — kept, but a button is no title.
- **So a colored SQUARE emoji** is the one marker that shows in a topic name and in every message, in the tab's color
  family, and that an edit can change. Telegram's own "topic renamed" notice is fixed text that names no old title and
  carries no color, so the line is ours, in the user's words.

#### 21.13.2 The square, and where it shows

- **`TgTitleColorSquare`** (TelegramFormat.h, pure; `TgParseRgbHex`, `TgTitleColorPrefix`): the tab color by HUE (HSL),
  not by distance — the palette is pastel (One Dark), and an RGB or Lab distance to the vivid emoji made its reds and
  corals brown: very dark ⬛, very light ⬜, unsaturated ⬛ / ⬜ by lightness, a dark warm hue 🟫, then red [330°, 12°) 🟥 ·
  orange [12°, 35°) 🟧 · yellow [35°, 70°) 🟨 · green [70°, 165°) 🟩 · blue [165°, 255°) 🟦 (cyan joins blue) · purple 🟪.
  The 14 automatic colors land on six squares: #E06C75 🟥 · #E5C07B 🟨 · #98C379 🟩 · #56B6C2 🟦 · #61AFEF 🟦 · #C678DD 🟪 ·
  #D19A66 🟧 · #BE5046 🟥 · #528BFF 🟦 · #7FD962 🟩 · #FF9E64 🟧 · #2BBAC5 🟦 · #B267E6 🟪 · #F78C6C 🟧. Two folders can
  share a square: it marks a color family, it is not unique. "Remove colors" (or no color) = no square anywhere.
- **The color** is resolved like the tab's: the sync fills `TabFact::colorHex` for every live session with
  `ResolveSessionColorHex(mode, session, LoadDirColorIndex())` — ONE dir-colors.json snapshot per pass — so the topics follow
  the same tab-color mode, git-worktree rule and inferred folder as the tabs, the board and the side panel.
- **Where it shows**: the topic NAME — `TopicDisplayName(state, square, title)`, the glyph, the square, the title (within
  Telegram's 128 characters); the CARD's title — `📌 🟦 <b>title</b>`, the square the NAME shows (`CardExtras::colorSquare` =
  `TopicRecord::nameColor`), so the card and the list always agree; the Search answer's cards (`<b>1</b> 📦 🟦 <b>title</b>`:
  "State, then color") and the pick menu (`<b>1 · 🟦 title</b>`) and its action line; every reply that names a session —
  `/rename`, `/summary`, `/status` (the card), the confirm of `/restartsession` / `/deactivate` / `/interrupt`, `/idle`,
  "Opened … — its topic is coming up" (`TitleMentionHtml`, `MessagingService::_titleSquare`). A session the registry does not
  know (an old one the Search found) wears its folder's color, like the Sessions page's chip of an on-disk session.
- **Not changed**: the topic's ICON color stays the creation-time pick of the six (`TgTopicIconColor`; Telegram cannot
  change it later). Messages already sent keep the square they were sent with: the name and the card are what is edited.

#### 21.13.3 Following a change

- **A new title**: the sync's Rename (`PlanTopicSync`, at once, as before), now with the square.
- **A new color** (`PickNameRename`, pure, replaces `PickStateRename` in `_stateNameTick`; the state-only rule stays the
  first part of it): a name whose square differs from the tab's is due once that color has held `kNameStateSettleMs`
  (8 s, `TabFact::colorSinceMs` — the service's own clock, a first sight in the run reads as settled), so an inferred folder
  that flips back and forth renames nothing. The order: a state that needs the user (as before), then a real color change
  of a tab, then the QUIET re-squares (a topic named before §21.13, or under another mode). Still at most one rename per
  tick, only while the last minute holds fewer than 12 calls and no 429 pause runs, never in the start-up hold or a
  recreation (§21.11.3). Each rename sets the whole name, so one call fixes the glyph and the square.
- **A rename for another reason** never carries a color that is still changing (`ChooseNameColor`: the tab's square once it
  has held, else the one the name shows, with its mode).
- **`TopicRecord::nameColor` + `nameColorMode`** (persisted: `nameColor`, `nameColorMode`; absent = "" and -1): the square the
  name shows and the tab-color mode it stands for. A square that changes under the SAME mode is a change of the tab's
  color; one recorded under another mode (or -1) is re-squared quietly. A name whose square already IS the tab's takes the
  current mode silently, without a call — once the mode and the color have held.
- **A mode switch** (the cog's Tab coloring): the sync logs `[msg] tab color mode changed (a -> b): the topic names take the
  new colors quietly`; for `kColorModeSettleMs` (60 s) after it a color change is the switch's doing (the Individual mode
  deals new colors moments after the switch), so no line tells it (`NoticeOldSquare`). The same 60 s hold covers a topic
  just made: a new tab's Individual color is dealt at its first paint, a home-folder launch finds its inferred folder later.
- **The first start of this build**: every existing topic has no square yet; the name tick re-squares them quietly, one at a
  time — three calls each (the edit, the delete of Telegram's notice, the card's edit), about four a minute while the chat
  is otherwise quiet. Production's ~413 topics take roughly 1 h 45 min, and only once the history replay is done (the
  replay keeps the minute near 18 calls; the name tick waits for fewer than 12). Nothing else changes for them meanwhile:
  the card shows the square the name shows, so no card is edited before its name.

#### 21.13.4 The line in the topic

- **`BuildTopicChangeNoticeHtml`** (pure), italic, in the user's words: `“🟦 old” changed the title to “🟩 new”` (a color that
  changed at the same time shows in the two squares) · `“🟦 tab” changed the color to 🟩` · `The title is now “🟦 new”` (no old
  title known). The titles are printed on ONE line, escaped and cut like the Search pick menu's (200 units), and the line
  tells a title change only when the two printed titles differ (§21.13.6, 2026-10-18).
- **Sent** by `_renameTopic` after a rename Telegram took: silent, at the New priority, and it does NOT move the sticky card
  (one call, not three: the next real post moves the card below it). Telegram's own `forum_topic_edited` notice is still
  deleted when it arrives (§21.11.3).
- **No line** for a state-only rename, a quiet re-square (a topic named before §21.13, a mode switch, "Remove colors", a topic
  younger than 60 s), a refused rename, or a topic whose history is still being replayed (it would land among the old turns;
  logged `[msg] topic <id> changed (title|color): no line while its history is being added`). A sent one logs
  `[msg] topic <id> told: its title|color changed`.
- **With other lines**: a `/rename` from the topic gets its reply (`Renamed to 🟦 new …`) and then the line; a topic carried
  over to the next conversation in its tab (a Rekey, §21.6) with a new title gets "— a new conversation in this tab —" and
  then the line.
- **As built (§21.29)**: a `/rename` gets no reply of its own; the line is its one answer. A topic whose history is being
  replayed HOLDS its line and posts it once the replay is done. A rename that got no answer is made again at the next tick,
  and Telegram's `TOPIC_NOT_MODIFIED` counts as a rename that took.
- **Cost**: a title change = the rename (1) + Telegram's notice deleted (1) + the line (1) + the card's edit (1); a color
  change the same, paced by the name tick; a quiet re-square 3.

#### 21.13.5 Tests and what is open

- **Tests**: `TestMessaging` — the 14 automatic colors' squares, alpha, brown, greys, black, white, malformed colors, the
  parse, the prefix; the name with the square (a one-unit glyph too, the cut within 128, no square = the old name); the
  mention; the line (a new title, a new title and color, the color alone, nothing changed, a square that only appears or
  goes, escaping, no old title); `PickNameRename` (a quiet re-square, the color settle, a real change before quiet ones, a
  state and a color together, a needs-you state first, the gap, not live, a square already right); `ChooseNameColor`;
  `NoticeOldSquare` (the same settled mode, a mode switch moments ago, another mode, a topic named before the square, a
  young topic and an older one); the state file's new keys and an older file; the card with and without the square.
  `TestMessagingSearch` — the answer's card and the pick menu with a square. The isolated m5 run (HEAD + this work): 7,460
  checks, the 3 known TestTaskbarBadge failures only. Two earlier runs of the work had one more failure each, a different
  Scheduler integration check each time ("question cleared: the queued prompt fires", then "the held prompt self-releases
  once the status held for the full window") — timing checks on a machine busy with production's history replay; nothing
  here touches the scheduler. `/Zs /W4` of Messaging.cpp + Messaging.Inbound.cpp: clean.
- **The build**: Debug, HEAD 1ceee0a2a, into `Q:\agentmaster-layouts\Debug-B` while dev ran from `Debug` — run from a
  session INSIDE PRODUCTION, so no scheduled task was needed (the dev swap never touches production): `devbuild.ps1`
  (relbuild.ps1 with the Debug configuration and the dev identity; this session's scratchpad `swap\`), no purge trigger
  since the last Debug build (491266890 + the §21.12 work), yet a FULL rebuild of TerminalAppLib (pch.cpp first) — the
  11:40 Release build had purged the `Generated Files` folder the two configurations share — 537 s with 3 compilers, lowest
  free commit 26.4 GB. Checked: TerminalApp.dll bakes 1ceee0a2a, the unstamped AgentmasterDev 0.0.1.0, 192 icons, nothing
  ran from the folder.
- **The swap** (13:16:30, `Swap-AgentmasterLayout.ps1 -PackageName AgentmasterDev`, one open session, Idle): drain 2.8 s,
  register 3.1 s at the first attempt, **downtime 6.5 s**; `[msg] connected as @ExampleSessionsDevBot` 1 s after the
  start; the window resumed 56 tabs, none skipped; the start-up hold ended at 120 s.
- **Checked live** (dev hooks.log after the swap, the state file): the name tick re-squared all **48** existing topics
  QUIETLY, 13:19:23 → 13:29:01 (about five a minute, one or two seconds apart in bursts, then a wait for the call window):
  `🟡 🟥 Agentmaster`, `🟡 🟦 docs 2`, `🟡 🟦 OptunaSharp`, `🟡 🟨 Desktop`, `🟡 🟩 chinese models`, …; no change line was sent
  for any of them, as designed; no 429. The first 10-minute census: `deleteMessage=35 editForumTopic=34 editMessageText=131
  sendMessage=2 setMyCommands=1 (203 calls)` — every rename's "topic renamed" notice deleted, and the card edits are the
  restart's usual re-edit plus one per re-squared card. `messaging\telegram\state.json`: 48 topics, 48 with `nameColor`,
  48 with a known `nameColorMode`.
- **Open** (live, the user's): the squares on the phone and the desktop app; a tab's recolor (the line `… changed the color
  to 🟩` about 8 s later); a rename at the PC and with `/rename` in the topic (the line at once); a mode switch in the cog
  (quiet, `[msg] tab color mode changed`); the Search answers' squares.

#### 21.13.6 A title is printed on ONE line, wherever the bot prints it (2026-10-18; NOT BUILT yet)

- **The report** (the user, 2026-10-18, the dev bot): the topic of `91d8d3d1` was told "🟪 BetterClipboard changed the title to
  🟪 BetterClipboard". At 19:47:23 the tab had been renamed to a TWO-LINE title. The tab's rename box takes a line break and
  stores it as a lone CR, so the title became `BetterClipboard\ron-launch` (dev's `sessions.json` and the topic record). The
  sync renamed the topic, whose name then carried the raw CR (`topic renamed 91d8d3d1 → “🔵 🟪 BetterClipboard\ron-launch”`
  in hooks.log). The change line compared the whole titles, which differed, but printed only their FIRST lines
  (`TgFirstLine(title, 200)`): "BetterClipboard" both times.
- **How common**: every multi-line title on this machine has a lone CR as its line break: 187 of production's 1,731
  sessions and 12 of dev's 217, counted 2026-10-18. None had an LF or a CR LF pair.
- **The rule** (the user's words: "\n should normalize to a ' ', '\r' if no \n present should be removed. otherwise replaced
  into ' ' like '\n'"; `TgOneLineTitle`, TelegramFormat.h): every line break of a printed title becomes ONE space — an LF, a
  CR LF pair (its CR dropped) and a lone CR alike. The spaces and tabs right around a break, and a run of breaks (an empty
  line), go into that one space; a break at the start or the end leaves nothing. A one-line title is untouched, byte for
  byte. The tab, the registry and the topic record keep the title as typed: the sync compares those.
  - ⚠ **Where the code differs from the words**: the words remove a CR that has no LF. The lone CR is the line break of
    every multi-line title here, so removing it would glue the two lines together (`BetterClipboardon-launch`,
    `chairflowpass auth`). The code makes a lone CR a space, like an LF. A decision for the user: confirm it, or make a lone
    CR vanish (one branch of `TgOneLineTitle`).
- **Where it applies** (every place the bot prints a title):
  - the topic NAME: `TopicDisplayName` (its other forms build on the 2-argument one);
  - every message that names a session: `TgTitleToken` and `TitleMentionHtml`. Before, the chip flattened the breaks by
    itself (a CR LF pair into two spaces) while the classic mention sent them to Telegram;
  - the places that CUT a title: `TgTitleLine` (TgOneLineTitle, trimmed, cut with an ellipsis that never splits a surrogate
    pair) replaces `TgFirstLine` for titles in the "👤 You" line's title row (`UserLineTitleRow`, 120 units), the change line
    (200), the Search answer's cards (100), its rest lines (80), its pick menu (200) and the new thread's picker (120);
  - the directory's chips and its dot toast: `DirectoryLabel` (a CR LF pair was two spaces there).
  - ⚠ **A new place that prints a title** goes through `TgTitleToken`, `TopicDisplayName` or `TgTitleLine` — never
    `TgFirstLine`, which prints only the first line of a two-line title (and `TgEscapeHtml(title)` alone keeps the raw CR).
- **The change line** (`BuildTopicChangeNoticeHtml`) decides by the titles it PRINTS (`TopicChangeShowsTitle`). The report
  now reads "“🟪 BetterClipboard” changed the title to “🟪 BetterClipboard on-launch”". A change the line cannot show sends no
  title line: a space retyped as a line break, a blank at an end, a difference past the 200-unit cut. A color change at the
  same time still gets its own line. `_renameTopic`'s log (`told: its title|color changed`) uses the same answer.
- **A user's rename of a thread** (`_onUserTopicRenamed`, §21.17) ignores a name that is the session's title as printed
  (`TgOneLineTitle(title)`): a topic name saved back unchanged in Telegram would otherwise flatten the tab's two-line title.
- **What a build changes by itself**: no topic is renamed for this alone (the sync compares the titles as typed). A topic
  whose name still carries a raw CR gets its one-line name at its next rename (a state, color or title change). A card whose
  title has a line break is edited once (its text hash moves).
- **Tests**: `TestMessaging` (the block after `TgFirstLine`'s checks) — the rule (a lone CR, an LF, a CR LF pair, the blanks
  around a break, a run of breaks, the ends, a one-line title byte for byte, a second application, a surrogate pair);
  `TgTitleLine` (both lines, trimmed, blank, the cut, the same result as `TgFirstLine` for one-line titles, no split pair);
  the token's classic render and chip; the mention; the topic name in its three forms and what `StripTopicNameDecoration`
  reads back; the change line (the report itself, the same printed title tells nothing, a color change at the same time is
  still told, a difference past the cut, a blank old title) and `TopicChangeShowsTitle`; the title row; a Search card, rest
  line and pick menu; the new thread's picker. `TestMessagingDirectory`: the dot toast of a two-line title and of a CR LF
  pair. `TestMessagingNewThread`: the title row of a two-line title (it expected the first line only). The isolated m5 run
  (HEAD 7aae07c62 + this work, ONE compiler under a commit guard: the machine had 2–4 GB of free commit): 8,124 checks, the 3
  known TestTaskbarBadge failures only. A before/after program on the exact titles printed, with HEAD's headers,
  `“🟪 BetterClipboard” changed the title to “🟪 BetterClipboard”` and the name `🔵 🟪 BetterClipboard<CR>on-launch`; with this
  work, `… changed the title to “🟪 BetterClipboard on-launch”` and `🔵 🟪 BetterClipboard on-launch`.
- **Check after the build**: rename a tab to two lines (the rename box's line break): the topic's name shows both lines with
  a space, and the topic gets "“🟦 old” changed the title to “🟦 line one line two”"; rename it back with a space instead of the
  break: the name stays and no line comes; the card, a "👤 You" line and a Search answer show the title on one line.

### 21.14 A topic's name follows its session during the history replay; a long 429 holds one method, not the bot (2026-10-17)

> Status: written 2026-10-17 (session 0b1f8635, commit 94c711a54); LIVE on dev 0.0.1.24 since 17:24
> (`Q:\agentmaster-layouts\Debug`); not in production — 0.6.8.21 (the build of ac6b4c974) still has the rename gate that the
> replay starves and the 429 sleep that silences the bot.

**The user's request** (2026-10-17 ~17:00, after five hours of production's topics): "Can we rename topic when the topic has
a running session (blue circle) instead of the yellow one or as red when error".

#### 21.14.1 What was wrong (production 0.6.8.21, 12:01 → 17:03)

- **No rename could happen.** The glyph rule of §21.11 and its picker were right (Needs approval, Error, Waiting for you
  first; a state renames once it has held 8 s; a topic at most every 30 s). But `_stateNameTick` renamed only while the
  chat's call window held FEWER THAN 12 calls, and from 12:16 on the history replay of the 413 new topics held that window
  at its cap of 18 a minute (every `[msg] traffic (10 min)` line: 180–186 calls). Result: **one rename in five hours** (a
  title change, `topic renamed 0b1f8635 → “🟡 teams/telegram integrationforum”` at 13:38). A topic made 🟡 stayed 🟡 while its
  session ran (`e7fe1323 waiting -> running` 16:19:33, no rename) or failed.
- **A second fault, in the same log.** At 17:00:59 Telegram answered one editMessageText with 429 and `retry_after 6542 s`.
  The send loop slept a 429's whole retry_after before retrying the same item, so from then on NOTHING was posted —
  replies, prompt lines, cards, history — until about 18:50, while `_noteFlood`'s line said "live messages go on". The
  tick's topic calls had the same sleep, and createForumTopic's did not even end for Stop (a quit could hang that long).
  Which edits piled up is not in the log: the census counted every editMessageText as one number (36–57 per 10 minutes all
  afternoon). One fact found reading for it: the card shows the unsent draft (`✎ unsent at the PC: “…”`), so typing in a tab
  re-edits that topic's card every 20 s while the first line changes. *(Since §21.67 a draft edits the card once, 30 s after the
  typing stopped.)*

#### 21.14.2 A rename goes before the replay

- A due rename (PickNameRename, unchanged) is made when the window leaves room for its two calls (the edit, and the delete of
  Telegram's "topic renamed" notice) under the replay's budget: `NameRenameFits(calls, kHistoryCallsPerMinute)`, i.e.
  calls + 2 ≤ 18. With no room it stamps `_renameWaitingSinceMs`, and the send loop holds HISTORY items while the stamp is
  younger than `kNameRenameHoldMaxMs` (90 s; `HistoryYieldsToRename`): the window drains a call every few seconds, the next
  name tick (every 1.5 s) makes the rename, and the replay goes on. The live traffic still goes first (it never checks the
  window); the 90 s bound only matters when the live traffic alone keeps the window full.
- **A rename refused by the flood control stays due.** The record took the new state "either way", so a 429'd rename kept
  the old glyph until the session's next change; now it is made again after the pause. Any other refusal is still recorded
  (a name Telegram will not take must not be retried every tick).
- The m5 suite models two minutes of the replay at its cap: the due rename is made within seconds (the old rule found no
  moment in the whole run), and the replay goes on after it.

#### 21.14.3 A long 429 parks the refused method

- **`FloodParking`** (MessagingModels.h, pure): a 429 whose retry_after is above `kFloodParkAfterSec` (60 s) parks only the
  refused METHOD until its deadline. Its items stay queued in their places (an edit that a newer edit of the same message
  replaced meanwhile is dropped), and every other method goes on. A long 429 on ANOTHER method while one is parked means
  Telegram holds the whole chat: every method parks until the later deadline. A shorter wait is still slept through by the
  thread that met it (the outbox keeps its order). Log: `[msg] pacing: 429 on editMessageText (retry after 6542 s):
  editMessageText waits until 18:50; the other calls go on`, or `… a second method refused — every call waits until …`.
- **The tick's topic calls** (create, delete, rename) skip a parked method: `_awaitCallSlot` returns false and the work is
  left for a later tick. Their own 429s go through `_handleTickFlood`: a long one parks, a short one is waited out
  stop-aware. A closed session's topic delete refused this way keeps its record (it used to drop it and leave the topic in
  the chat).
- The secretary bot's sends park separately (`_secretaryFloodParking`: its flood control is that bot's own).
- **The hold covers the whole chat, measured after the commit** (§21.14.5): the topic renames production tried at 17:06 were
  refused with the SAME deadline as the 17:00:59 edit (18:50:02). So the first call on another method after a long 429
  gets its own 429 and every method parks: one more refused call than the old code made, and the same silence until the
  deadline. The parking keeps a hold that covers only one method from silencing the others; a hold on the whole chat cannot
  be worked around.
- **The census says what was edited:** `[msg] traffic (10 min): … editMessageText=57 … edits(card=40 prompt=12 other=5)`
  (`EditKindOfKey`: `card:` → card, `pl:` → prompt, `wl:` → worklog, else other).

#### 21.14.4 Checked

- **m5, isolated** (HEAD d65e33f41 + these files only): 7,482 checks, only the 3 known `TestTaskbarBadge` failures. The new
  blocks: the budget rule (room for two calls under 18), the replay's hold and its 90 s bound, a two-minute model of the
  replay at its cap with a rename falling due (made within 10 s; the old rule found no moment; the replay goes on), and the
  flood parking (one method parked, the others free; a second method escalates to all until the latest deadline; an
  expired entry neither holds nor escalates; a retry_after under a second counts as one), plus the census kinds.
- `/Zs /W4` of `Messaging.cpp` + `Messaging.Inbound.cpp`: clean.
- **Dev 0.0.1.24** (17:24): an incremental Debug build into `Q:\agentmaster-layouts\Debug` (no purge trigger since dev's
  1ceee0a2a build; 196 s, `-MaxCpu 4 -ClMpCount 6`); the layout bakes 94c711a54 and carries the new log strings; swapped
  from a shell inside production (0.0.1.23 @ `Debug-B` → 0.0.1.24, drain 2.3 s, register 2.7 s, **downtime 5.8 s**, one Idle
  session). The new instance: connected as `@ExampleSessionsDevBot` 1 s after the start, 57 tabs resumed, none skipped,
  the start-up hold ended at 121 s, no `[exc]`. A real state change came at once (`61e3e3ff idle -> error`, a cut-off turn)
  and renamed nothing — correctly: its topic was named 🔴 at 13:23 by the previous build. Dev runs no replay any more, so
  its renames went before this change too: the dev run proves the build, not the fix.
- **Not checked live yet:** a rename during a replay, and the parking of a long 429 — production is where both happen (its
  replay runs for hours; its 6542 s hold ends at 18:50:02).

#### 21.14.5 Production after 17:00 (read from its hooks.log at 17:33; production still runs the old code)

- **One deadline for every method.** The edit's 429 at 17:00:59 said `retry after 6542` = 18:50:01. The renames the old
  code tried (the window had drained while the send loop slept) were refused with the same deadline: five at
  17:06:00–17:06:07 (`topic rename failed for 0cf68609: Too Many Requests: retry after 6242`, then 54821a94, 13e76a66,
  7eb21003, 0b1f8635), 0cf68609 again at 17:10:59 (`retry after 5943`), 13e76a66 at 17:26:50 (`retry after 4992`). Each
  one ends at 18:50:02. Telegram is holding the chat, not only editMessageText. Sends were never tried (the old send loop
  sleeps through the hold), so they are not proven held, but nothing points the other way.
- **Records the old code wrote wrong.** It recorded a rename refused this way as made, so these topics' records may name a
  glyph their topics do not show. A record corrects itself at the session's next state change; the new code does not
  re-check a name it recorded.
- **The replay:** between 12:16 and 17:00, 289 of the 412 topics got their history in; 123 are left (232 MB of transcript).
- **The traffic before the hold** (the `[msg] traffic (10 min)` lines):

  | Time | Calls per 10 min | editMessageText | Notes |
  |---|---|---|---|
  | 12:01–12:21 | 404, 496 | 0–3 | the topic creation: 413 createForumTopic + 426 sendMessage (the cards) and 48 orphan deletes, ~45 calls a minute, no 429 |
  | 12:21–13:01 | 181–186 | 36–44 | the replay at its cap of 18 a minute |
  | 13:01–15:11 | 174–187 | 10–25 | |
  | 15:11–17:01 | 180–187 | 23–70 | the edits rose from about 15:31 on (47, 43, 42, 51, 48, 67, 69, 70, 57) |

- **Why Telegram answered with 1 h 49 min, not seconds: not known.** No short 429 came first. Two readings fit the log.
  Either the chat has a budget over a longer window than a minute (dev's replay of §21.9 ran 1 h 40 min at the same cap
  without a long hold; production's ran 4 h 45 min), or the edits that rose from about 15:31 on crossed a limit of their own.
  Either way, the 123 topics left (about two hours at the same pace) could earn another long hold after 18:50. A lower
  replay budget than 18 calls a minute would lower that risk; it is not changed.

### 21.15 Every title is a color chip — an in-text button in the tab's color family (2026-10-17)

> Status: written 2026-10-17 (session 13e76a66, commit 033b424c3); LIVE on dev 0.0.1.25 since 18:25
> (`Q:\agentmaster-layouts\Debug-B`); not in production (0.6.8.21 is the build of ac6b4c974) — a production build and
> swap need the user's word.

**The user's request** (2026-10-17, after looking at the color tests in thread 26785 of the dev chat): "Go for 10 with
copy_text button is great, even better if we can specify hex color code or equivalent of hex color code". Test 10 showed the
title as an in-text copy_text button of a rich message, in each of Telegram's button looks.

#### 21.15.1 What Telegram allows (read and measured 2026-10-17, the dev bot, thread 26785)

- **No color of its own, three looks.** A button's `style` is “danger” (red), “success” (green) or “primary” (blue); a rich
  message's button adds “link” (a borderless link, callback buttons only). The docs: "Apps may use theme-specific colors for
  the button background and text based on the style". So a hex color cannot be asked for, and the shade on the screen is the
  app's — the background and a matching text color, which is what a chip gives.
- **Exact colors would need custom emoji** (a set of 14 colored squares): "Custom emoji entities can only be used by bots that
  purchased additional usernames on Fragment or in the messages directly sent by the bot to private, group and supergroup
  chats if the owner of the bot has a Telegram Premium subscription." The dev bot's custom emoji was stripped in a classic
  message (test 7) and in a rich one (message 906).
- **What the API kept** (every message silent; only disabled and copy_text buttons, so no tap reaches the bot):

  | Message | Sent | Kept |
  |---|---|---|
  | 904 | the title as a `disabled` button in each look (plain, primary, success, danger) | all four, with their styles |
  | 905 | the same as `copy_text` buttons | all four, with their styles |
  | 906 | a custom emoji in a rich message | stripped to its plain emoji |
  | 907 | classic HTML (`\n` breaks, a blank line, a quote) sent as rich HTML | the breaks read as spaces, the two paragraphs ran into one |
  | 908 | the same with `<p>` and `<br>` | the line breaks and the paragraphs kept |
  | 909 | `editMessageText` of a classic message with `rich_message` | the message became rich, its keyboard kept |
  | 910 | a rich message edited back to classic text, then to rich again | both edits taken, the keyboard kept |

- **Clients:** Telegram Desktop shows buttons inside a rich message from 7.1 (2026-08-21; its changelog: "Add buttons and file
  blocks to rich messages"); the current release is 7.3.1. The user's Desktop is 7.0.5. Topic names are plain text: no
  button can be in one.

#### 21.15.2 The chip, and where it shows

- **The chip** (`TgTitleChipHtml`): `<tg-button type="copy_text" style="primary" text="docs 2">🟦 docs 2</tg-button>`. Its
  label is the §21.13 square and the title (one line, cut at 100 UTF-16 units with an ellipsis); a tap copies the title (up
  to 256 units, Telegram's CopyTextButton limit); both cuts never split a surrogate pair. A blank title has nothing to copy and
  stays the plain mention.
- **The look follows the square's family** (`TgTitleChipStyle`): 🟦 primary, 🟩 success, 🟥 danger. 🟧 🟨 🟪 🟫 ⬛ ⬜ get the
  app's plain button rather than a neighbor's color (an orange tab with a red chip would read as a red tab); the square in the
  label names the family either way. Of the 14 tab palette colors, 8 get a colored chip (4 blue, 2 green, 2 red).
- **Where:** every place §21.13 put a square — the card's title line (`📌 [🟦 docs 2]`), `/status`, a Search answer's rows,
  a pick menu's head and the action edits of that menu, `/rename`, `/summary`, the interrupt confirm, `/idle`, "Opened …", and
  the change line: `[🟦 old] changed the title to [🟩 new]`, `[🟦 tab] changed the color to [🟩 tab]` (in a rich line the
  quotes give way to the chips, and a new color shows as a chip of the title). The topic NAMES keep the square.
- **Only with rich messages:** the cog's rich switch (`AppSettings::messagingRichMessages`, on by default, the switch of
  §21.11) turns the chips on and off with Claude's rich Markdown. Off, or when the Bot API has no rich messages (a 404 latches
  for the run), every title is the §21.13 square and title, as before.

#### 21.15.3 One text, two renders

- **A title is a TOKEN until it is sent.** The builders (`BuildCardText`, `BuildSearchAnswerHtml`, `BuildSearchPickMenuHtml`,
  `BuildTopicChangeNoticeHtml`, and the six replies in Messaging.Inbound.cpp) write `TgTitleToken(form, square, title)`:
  private-use characters U+E000…U+E002 frame a form, the square and the escaped title.
- **The classic render** (`TgRenderTitleTokensClassic`) turns each token into the §21.13 text of its form — Plain
  `🟦 title`, Bold `🟦 <b>title</b>`, Quoted `“🟦 title”`, Square `🟦` — byte for byte what the builders printed before. So a
  card's hash, now taken over this render, is the hash its record already holds: the upgrade itself edits no card.
- **The rich render** (`TgRichHtmlFromClassic`): rich HTML reads a raw line break as a space (message 907), so the converter
  makes the structure explicit — a blank line ends a paragraph (`<p>`), a line break is `<br>`, a quote or a code block is a
  block of its own, every other tag (b, i, u, s, code, a, tg-spoiler — all in the rich tag set) and every entity stays. A chip
  is lifted out of the formatting around it (the tags closed before it and opened again after it; the empty pairs that leaves
  are dropped), so a button never sits inside bold or italic.
- **Sending** (`_sendText`): a text with tokens goes as ONE rich message (`_sendTitledRich`: `sendRichMessage`, the buttons, the
  reply reference and the caller's callback on it) while chips are wanted; Telegram's refusal (a 400 about the message, or a
  404) sends the classic render in its own place in the outbox, without a key (a key would erase a newer queued item with the
  same key). A text without tokens goes the HTML way exactly as before.
- **Editing** (`_editText`): the same for edits (`editMessageText` with `rich_message`, else `text`); a refused rich edit is made
  again with the classic render, except for "message is not modified" and "message to edit not found", which go to the caller.
  The edit reports the form the message shows (`onForm`, from Telegram's answer: `rich_message` or `text`).
- **A belt:** a token that reached the outbox unrendered (a send path that bypasses `_sendText` / `_editText`) is rendered
  classic there and logged once: `[msg] a title token reached the outbox unrendered (…)`.

#### 21.15.4 The cards that exist already

- **The card's form is recorded** (`TopicRecord::cardRich`, persisted as `cardRich`; absent in an older file = a classic card),
  from Telegram's own answer to the post or the edit.
- **A card whose text is unchanged but whose form is not the wanted one** — every card posted before the chips, or every card
  after the rich switch flipped — is re-edited only when `_takeCardFormatSlot` gives it the turn: one card per 10 s across all
  topics (`kCardFormatGapMs`), none for 5 minutes after a 429 or while a long one parks `editMessageText`, and only while the
  last minute's calls leave room for one more under 18 (the history replay's budget). 47 cards edited at once earned a 429
  with a 21-minute `retry_after` on 2026-10-16. Each such edit logs `[msg] <sid8> card re-edited with a title chip (its form
  only; N more card(s) to go)`.
- **A card whose text changes** (a state, the queue, a rename) is edited in the wanted form at once, and a re-posted card
  (the sticky card, a ping) is posted in it — the upgrade rides the ordinary traffic too.
- **A refused rich form is not retried** for the same text (`CardState::richRefusedHash`): a card that went as HTML waits for
  its next text change before the rich form is tried again.

#### 21.15.5 Tests, the build, what is open

- **Tests:** `TestMessaging` — the look of every square and the 8-of-14 palette count; the token forms and their classic
  renders (a framing character inside a title and a stray one dropped); the chip (the button of message 905, the plain look,
  the attribute escaping, one line, the label and copy cuts, a surrogate pair at the copy cut, a blank title); the converter
  (the card's shape, a chip in bold, both change lines, a quote and a blank line inside italic, code, a link with entities,
  empty input); the card's two renders; `cardRich`'s round trip and an older file. The §21.13 checks now compare the classic
  render, which proves it byte-identical to before. `TestMessagingSearch` — the rich answer and pick menu. The isolated m5
  run (HEAD + this work): 7,512 checks, only the 3 known TestTaskbarBadge failures. `/Zs /W4` of Messaging.cpp +
  Messaging.Inbound.cpp: clean.
- **The build**: Debug, HEAD 033b424c3, into `Q:\agentmaster-layouts\Debug-B` while dev ran from `Debug`, from a session
  inside production (`devbuild.ps1`, this session's scratchpad `swap\`); no purge trigger since dev's 94c711a54, so an
  incremental build: 447 s with 3 compilers, "Build OK", TerminalApp.dll bakes 033b424c3, 192 icons. The script's last check
  refused the layout because its manifest read `0.0.1.23` — the stamp of that slot's previous swap, which the incremental
  package step carried over — instead of the unstamped `0.0.1.0`. The manifest was identical to the running one apart from
  the version, the packaging files had not changed since 1ceee0a2a, and the swap stamps its own version, so the swap went on.
- **The swap** (18:25:24, `Swap-AgentmasterLayout.ps1 -PackageName AgentmasterDev`, no open session): 0.0.1.24 → 0.0.1.25,
  drain 1.1 s, register 18.9 s at the first attempt, **downtime 20.6 s**; `[msg] connected as @ExampleSessionsDevBot`
  1 s after the start.
- **Checked live** (dev hooks.log and `messaging\telegram\state.json` after the swap): two cards took the slow form upgrade
  (`898e19f8` at 18:26:04, "47 more card(s) to go"; `f48cd627` at 18:26:14, "38 more"); every other card became rich through
  the edits and re-posts a restart makes anyway. By 18:31 all **49** topics' cards were rich (`cardRich` true, a card id
  each). The first 10-minute census: `editMessageText=121 sendMessage=1 setMyCommands=1 (123 calls) edits(card=121)` — the
  dev restart before it, without chips (17:24), made `editMessageText=102 … edits(card=102)`. No rich message refused, no 429,
  no unrendered token, no swallowed exception.
- **Open** (the user's, live): the chips on the phone (the looks, a tap copying the title); Telegram Desktop needs 7.1 or
  later to show them; a title Telegram's entity detection might find something in (a URL, a /command) inside a button label —
  if Telegram refuses such a message, it goes as HTML with the square (logged).

### 21.16 The pinned directory — the dedicated topics and every tag on an open tab with its tabs, in one message of the main view (2026-10-17)

> Status: written 2026-10-17 (session 0b1f8635, commit 7a90c5402); LIVE on dev since 0.0.1.26 (20:40, the build of
> 674438b9e). The 0-tab rule (§21.16.1: a tag no open tab carries is not listed) was written the same evening, after the
> user saw the first directory (commit 62867b096), and is LIVE on dev 0.0.1.27 since 21:17 (`Q:\agentmaster-layouts\Debug-B`):
> its first start EDITED message 916. The DOT (§21.16.7: a tab's state dot is a button that puts its topic first in the
> thread list, because no link opens a bot-chat topic on Telegram Android, §21.16.3) was written at 23:00 the same night
> (commit 94ed14af8) and is LIVE on dev 0.0.1.28 since 2026-10-18 00:09 (`Q:\agentmaster-layouts\Debug`, the build of
> 570f5f9c3): its first start EDITED message 916 with one dot button; a tap on it is not checked yet. Not in production
> (0.6.8.21 is the build of ac6b4c974) — a production build and swap need the user's word. The RECENT ACTIVITY section
> (§21.16.8: at the bottom, the ten newest open tabs whose claude has not ended — Idle ones included, at the user's word) was written 2026-10-19
> (NOT BUILT yet).

**The user's request** (2026-10-17): "I want a pinned message per bot, can we pin a message with a nice list of dedicated
topics, out of which we right now have Search but will more in future. Also a pin all tags and the tabs in the tag. make sure
the message shows titles with coloring and when clicked jumps to the topic. This way we have builtin + tags of agentmaster
covered. Also a two rows of stats "5 running 15 waiting 300 idle" and second row you decide". Once the first directory was
up (it listed six of dev's seven tags as "no open tab"): "Tags with 0 tabs should not be shown".

#### 21.16.1 What it shows

One rich message (§21.11) in the chat's main view, "All" — the General topic of a bot forum, where a message with no
`message_thread_id` lands (`api/forum`: "topic-less messages … end up in the "General" topic"):

```
🔵 5 running · 🟡 15 waiting · ⚪ 300 idle
🟠 2 need approval · 🔴 1 error · 🟢 3 done · ⏳ 12 queued
🧭 Dedicated topics
[🔎 Search]
🏷️ Tags
Tap a title to open its thread (Desktop, iPhone). Tap its dot to put the thread first in the list (any app).
🟨 release · 3 tabs
[🔵] [🟦 Agentmaster]       the dot is a button (§21.16.7), the title a link
[🟡] [🟩 docs]
⚪ [🟦 an idle tab]          a plain dot and a chip that opens nothing: the tab has no topic
🕘 Recent activity           (§21.16.8: the ten newest tabs, Done ones left out)
[🟡] [🟩 docs]
[🔵] [🟦 Agentmaster]
updated 5 minutes ago
```

(A tag that no open tab carries — `research` above, say, carried only by closed sessions — has no line at all.)

- **The stats come first**, because a pinned message's bar shows the start of its text: the counts read at the top of the chat.
  Row 1 is the user's own example. Row 2 (the user left it to me) holds the states row 1 leaves out — Needs approval, Error,
  Done (claude exited) —, the Pending prompts of those tabs (the Prompt Queue Runner's backlog), and `· ⏸ runner paused` while
  the Manager's global pause is on. Counted over the Claude sessions in a tab, the population of the 🔎 Search topic's
  `/board` (Codex tabs have no topic, D23). Every number is bold; "1 needs approval" / "2 need approval", "1 error" / "2 errors".
- **Dedicated topics:** 🔎 Search today, as a chip in the look of its icon color (blue: primary); a chip that opens nothing
  until the topic is made. The list is `_directoryTopics()`: a new dedicated topic adds one entry there (label, thread, icon
  color), and the directory lists it from the next check on.
- **Tags:** every tag of Agentmaster that at least one OPEN tab carries. The model joins the Tags panel's universe — the
  tags any session carries, an archived one's too, and the known-tag registry's 0-carrier ones (`CollectGlobalTags` over
  `LoadAllSessionTags` and `LoadKnownTags`, which also picks each tag's display casing) — with the open tabs (`JoinDirectoryTags`),
  and the render leaves out every tag with no open tab: one only closed sessions carry, or a 0-carrier tag the registry keeps
  for re-use (Rule #17) — the user's "Tags with 0 tabs should not be shown". Such a tag changes neither the message nor its
  hash, so adding, renaming, recoloring or deleting it never edits the directory; its first open tab makes it appear.
  `DirectoryRender::tagsWithoutTabs` counts the left-out tags for the log. The listed tags go in case-insensitive order of
  their names, each head in bold with its color square (`ResolveTagDisplayHex`: the picked color, else the palette's,
  §21.16.5) and its count of open tabs. Under it, the OPEN tabs that carry it (live in a tab, any agent) in case-insensitive
  order of their titles: the state glyph of the topic names (§21.11) — in the rich render a callback button when the tab has a
  topic, which puts the topic first in the thread list (§21.16.7) —, then the tab's chip — a URL button to its topic, in the
  look of the tab color's square (§21.15: 🟦 primary, 🟩 success, 🟥 danger, else the plain button), the square and the title
  in its label. A tab with no topic (Idle and not pinned, a Codex tab) gets a plain dot and a DISABLED chip in the same look:
  the title shows, a tap does nothing. Orders that do not move while the fleet works, so the content changes only when a count, a
  state, a title or a listed tag does. When no tag is listed (no tag at all, or none on an open tab — one line for both, so
  a tag nobody sees cannot change it): "No open tab carries a tag. A tab's right-click menu ▸ Tags adds one."
- **The footer:** `updated <tg-time … format="r">19:04</tg-time>` — a date-time entity in the RELATIVE format, which every app
  renders and keeps current by itself ("5 minutes ago"); the clock time inside is shown by an app that does not know the
  entity. So the clock never costs an edit.
- **Limits:** a tag lists at most 20 tabs (`… and 4 more`); the rich render stays under 32,000 characters and the classic one
  under 3,800 + its tail, so it is ONE message; tags that do not fit are counted in one line (`… and 3 more tags (the message is
  full)`); at most 100 tag sections (a rich message takes 500 blocks).
- **The classic fallback** (rich messages off, or Telegram refused the rich one): the same text, each chip a link
  (`<a href="…">🟦 Agentmaster</a>`), a tab without a topic its bare label.

#### 21.16.2 Where it lives, and the pin

- **Posted once** in the main view (no thread), silent, at the Backfill priority, keyed `dir:post`; then **pinned**
  (`pinChatMessage`, silent, keyed `dir:pin`) — in a private chat every non-service message can be pinned, and a pin never
  notifies there. A refused pin is logged and tried again at the next start.
- **The pin's note** ("… pinned «🔵 5 running …»") comes back through `getUpdates` as the bot's own service message; when it
  names the directory it is deleted, so it never sits above every new message of the main view. A pin the user makes leaves no
  bot note.
- **Persisted** in `state.json`: `directoryMessageId`, `directoryHash` (what it shows), `directoryRich` (its form),
  `directoryPinned`. A state file of another bot resets them with the rest (the message is in the old bot's chat).
- **The first start of a build with it** (dev and production alike) posts and pins one directory; nothing else migrates.

#### 21.16.3 What a tap on a TITLE does (the clients' sources, 2026-10-17; Android also seen by the user)

- **The link:** `https://t.me/<bot>/<topic>?topic=<topic>` — the deep-link spec's topic form ("the topic ID is actually the ID
  of the service message that created the topic, so whenever the client resolves a message link that points to a
  messageActionTopicCreate service message, it should open the topic") plus the `topic` parameter the apps' link code reads
  (§5.1). The topic id is the user-space id the Bot API hands out, so the number is right: the dev bot's message ids run to
  ~900 while its thread ids sit at ~25,000 — the production bot's thread ids (22,371, Search) come from the same counter,
  the USER's message counter, shared by both bots' chats.
- **Telegram Desktop** (source of 2026-10-15) opens the topic: `t.me/<bot>/<id>?topic=<id>` becomes
  `tg://resolve?domain=<bot>&post=<id>&topic=<id>`; for a non-channel peer the `post` is ignored, and the `topic` goes to
  `showRepliesForMessage`, which opens the topic when `forumTopicFor(id)` is loaded with a known unread count — else, for a bot,
  it does NOTHING (its fallback, `messages.getDiscussionMessage`, is for channels only). ⚠ Buttons inside a rich message need
  Desktop 7.1 or later (§21.15.1); the user's Desktop was 7.0.5 when last checked.
- **Telegram iOS** (source of 2026-10-07; read only) should open the topic: the link parses to `.replyThread(id, id)`, and for
  a non-channel peer `fetchChannelReplyThreadMessage` first looks for the topic in the thread list the app has loaded
  (`getMessageHistoryThreadInfo` — iOS stores a bot forum's topics there, `ForumChannels.swift`), then asks the server; a hit
  becomes `.replyThreadMessage` (`isForumPost`), and `openMessageReplies` switches the open bot chat to that thread
  (`updateChatLocationThread`), at the topic's first message. Only when both fail does the link fall back to a plain message
  jump into "All".
- ⚠ **Telegram Android** (source of 2026-10-13) **cannot open a topic of a bot chat from any link** — and the user saw it: the
  chip "jumps to a place in the 'All' page". `LaunchActivity` picks a topic only for a GROUP forum (`chat != null &&
  chat.forum` → `openForumFromLink`); for a user or a bot it presents a new `ChatActivity(user_id, message_id)` at message
  `<topic>` — the topic's creation message, in "All". (This section said before that Android did nothing; that was the path
  of a link carrying `?start=` — `isBot` is set only from a `start` parameter — not of ours.) No other form helps:
  `t.me/<bot>?topic=<id>` with no message makes Android shake the open chat (an error vibration); `?thread=`,
  `tg://resolve?…&topic=`, `tg://openmessage?user_id=…&message_id=…` and the two-number path `t.me/<bot>/<id>/<id>` end in
  the same `ChatActivity`, whose arguments have no topic (`onFragmentCreate` reads `user_id` and `message_id` only); and
  `openLinkInternally`, the in-chat shortcut, returns at once for a user chat (`currentChat == null`). Android's bot-chat
  topics are switched only by its own controls (`topicsTabs.selectTopic`): the thread tabs, the floating topic header while
  scrolling "All", the topic label over a run of one topic's messages (side-menu layout only, `ChatActionCell`'s
  `TopicSeparator`), and the "Continue last thread ›" button that `ChatMessageCell` adds under the chat's LAST message when
  that message is in a topic (`lastInChatList && isAllChats && isBotForum`).
- **Searched online too** (2026-10-17, web + Brave): Telegram documents topic links for groups and channels only, the Bot
  API's bot links take only `start`-type parameters, and no project, forum or bug report documents a link into a topic of a
  bot's private chat.
- **So the phone's way in is the DOT** (§21.16.7): a tab's state dot is a callback button that puts its topic first in the
  thread list on every app — on Android one more tap (the first thread tab, or "Continue last thread ›") opens it.

#### 21.16.4 When it changes

- **A check every 15 s** (`kDirectoryCheckMs`) builds the model — the sync's facts, the session store's cached tag reads (one
  directory listing, one stat per small file), one lean registry copy for the queues — and renders it. An EDIT goes only when
  the content hash (`DirectoryRender::hash`, everything but the footer) or the form is not what the message shows, and at
  most once per **2 minutes** (`kDirectoryEditGapMs`): at most ~30 edits an hour on a busy fleet, ~0.5 call a minute of the
  chat's flood budget. A quiet fleet costs no call. The decision is the pure `DecideDirectoryAction`.
- **Not during** the start-up hold or a recreation (the facts are incomplete), before the session store's start-up warm-up is
  done (its first whole read opens every record file), before getMe gave the bot's username, for 5 minutes after a 429, or
  while a long 429 parks `editMessageText`, `sendRichMessage` or `sendMessage`.
- **A refusal** backs off 5 minutes (`kDirectoryRetryMs`); a rich form Telegram refused is not tried again for the same content.
  **The message gone** ("message to edit not found", `MESSAGE_ID_INVALID`, "message can't be edited" — the user deleted it) is
  forgotten, and a new one is posted and pinned **30 minutes** later (`kDirectoryRepostGapMs`), so a deletion is not answered at
  once.
- **One send at a time** (`_directoryInFlight`); a send with no answer for 15 minutes is forgotten (`kDirectoryStallMs`): every
  directory send carries a key, so the next replaces a queued twin, and a post that still lands after it is deleted — the chat
  never holds two directories.
- **Logs:** `[msg] directory: posting it in the chat's main view (N tag(s), M tab chip(s)[, K tag(s) on no open tab not
  listed][, H tag(s) left out: the message is full], rich)`, `[msg] directory posted (message …); pinning it`, `[msg]
  directory pinned (message …)`, the run's first `[msg] directory edited (message …, rich: N tag(s), M tab chip(s)[, …]);
  later edits are logged only when one fails` (the words are `DescribeDirectoryRender`'s, the one place on the PC where the
  content of a sent directory can be read back), and every refusal. The traffic census counts its edits as
  `edits(directory=N)` (`EditKindOfKey`, key `dir:edit`).

#### 21.16.5 One tag palette for the app and the bot (Rule #17)

- The tag palette (12 colors) and the name hash that picks a tag's entry moved from `AgentStatusColors.h` (WinRT, the UI only)
  into the engine: `SessionStore.h` `kTagPaletteRgb`, `TagPaletteIndexFor`, `TagPaletteHex`, and `ResolveTagDisplayHex` (the
  text twin of `ResolveTagDisplayColor`: a picked, well-formed color, else the palette's). `TagColorFor` / `TagPaletteColor`
  build their winrt Colors from it. The table and the hash are unchanged byte for byte, so every tag keeps its color, and the
  directory can never paint a tag differently from its ribbons.

#### 21.16.6 The code, the tests, what is open

- **The code:** `AgentMaster/MessagingDirectory.h` (pure, header-only: the model, `RenderDirectory`, `JoinDirectoryTags`,
  `CountDirectoryStats`, `DirectoryTopicUrl`, `DescribeDirectoryRender`, `DecideDirectoryAction`,
  `DirectoryEditFoundNoMessage`); Messaging.cpp
  (`_directoryTick` after the name tick, `_directoryTopics`, `_onDirectoryPosted`, `_editDirectory`, `_onDirectoryEdited`,
  `_pinDirectory`); Messaging.Inbound.cpp (the pin's note); MessagingModels.h (the four state fields, the census kind).
- **Tests:** `TestMessagingDirectory` (tests_messaging_directory.cpp) — the links; the counts' population; the join (case,
  repeats, a 0-carrier tag, the fold equal to `FoldTagName`); both renders (the user's row 1 at the very start, row 2's words
  and the pause, the Search chip and its disabled form, the tag and tab order, every chip look, a disabled chip, escaping, the
  footer, balanced elements, no title token, one classic message); the hash (the clock out, a count or a state in, the model's
  order out); the limits (20 tabs a tag, 60 big tags against both caps); the decision (post, in flight, back-off, gap, form,
  a refused rich form); the "gone" answers; the state fields' round trip; the census kind; the palette pinned against an
  independent FNV-1a. The isolated m5 run (HEAD + this work): 7,582 checks, only the 3 known TestTaskbarBadge failures.
  `cl /Zs /W4 /WX` of Messaging.cpp, Messaging.Inbound.cpp, SessionStore.cpp and the test: clean. `/Zs` of two app files that
  paint tags from the moved palette (TabHeaderControl.cpp, TerminalPage.AgentObserver.cpp) against the last Debug build's
  PCH: clean, and a negative control (`static_assert(kTagPaletteRgbCount == 13)` appended) failed at that line as it must.
- **The build** (20:27, after the session that was editing `SessionModels.h` in the same tree committed its work as
  674438b9e — a build before that would have shipped its half-done code): Debug, HEAD 674438b9e, into
  `Q:\agentmaster-layouts\Debug` while dev ran from `Debug-B`, from a session inside production (`devbuild.ps1`, this
  session's scratchpad `swap\`); PURGED (`SessionModels.h` changed since dev's 033b424c3), 580 s with 3 compilers, "Build OK",
  TerminalApp.dll bakes 674438b9e, the manifest `AgentmasterDev 0.0.1.0`, 192 icons.
- **The swap** (20:37:51, `Swap-AgentmasterLayout.ps1 -PackageName AgentmasterDev`, one open dev session, Idle): 0.0.1.25 →
  0.0.1.26, drain 1.5 s, register 2.1 s at the first attempt, **downtime 4.5 s**; the window re-homed 57 tabs, none skipped.
- **Checked live** (dev hooks.log, `messaging\telegram\state.json`, `messaging.log`): 20:37:58 connected; 20:39:57 the start-up
  hold ended and, in the same tick, `[msg] directory: posting it in the chat's main view (7 tag(s), 1 tab chip(s), rich)` (dev
  has 7 tags; one open tab carries a tag); 20:40:14 `directory posted (message 916, rich)` — Telegram took a thread-less rich
  message with in-text URL buttons in the bot forum; 20:40:16 `directory pinned (message 916)`. state.json:
  `directoryMessageId` 916, `directoryRich` and `directoryPinned` true. The first census (20:47:58): `pinChatMessage=1
  sendRichMessage=1 deleteMessage=2` — the pin's note and the notice of the one topic rename (`editForumTopic=1`) — no 429,
  and no directory edit (nothing it shows changed). No `[tg]` failure in messaging.log after the swap, no swallowed exception.
- **The 0-tab rule** (the same evening, after the user saw the first directory: "Tags with 0 tabs should not be shown"):
  `RenderDirectory` lists only the tags an open tab carries. The join still holds every tag (it keeps the display casing
  `CollectGlobalTags` picks); the render counts the rest in `tagsWithoutTabs`, and its one empty-state line covers "no tag at
  all" and "no tag on an open tab" alike, so a tag nobody sees changes neither the message nor its hash. The log lines read
  a render through `DescribeDirectoryRender`, and the run's first edit now says what it lists. The first start of a build with
  it EDITS the directory (the hash moves: dev's six tags with no open tab go). Tests: the tag left out of both renders and
  counted; "only 0-tab tags" renders and hashes exactly like "no tag at all"; a 0-tab tag added, renamed or recolored keeps the
  hash, and its first open tab makes it appear; the tag order case-insensitive against an ordinal one ("Zulu" after
  "release"); the log's words. The isolated m5 run (HEAD 674438b9e + this work): 7,652 checks, only the 3 known
  TestTaskbarBadge failures. `cl /Zs` with the last Debug build's flags of Messaging.cpp and Messaging.Inbound.cpp: clean,
  and a negative control (a `static_assert` on `DirectoryRender` appended to a copy of Messaging.cpp) failed as it must.
  - **Built** 21:11–21:14 (`devbuild.ps1`, a session inside production): Debug, HEAD 62867b096, into
    `Q:\agentmaster-layouts\Debug-B` while dev ran from `Debug`; incremental (no purge trigger since 674438b9e), 166 s with 3
    compilers; TerminalApp.dll bakes 62867b096, the manifest `AgentmasterDev 0.0.1.0`, 192 icons. K: sat between 0 and 3 GB
    free that evening (the commit's first try failed there: `git hash-object` exit 128), and the build's intermediates went
    to Q: through the `obj\x64\Debug` junction.
  - **Swapped** 21:14:52 (`Swap-AgentmasterLayout.ps1 -PackageName AgentmasterDev`, one open dev session, Idle): 0.0.1.26 →
    0.0.1.27, drain 1.4 s, register 2.5 s at the first attempt, **downtime 4.5 s**; the window re-homed 57 tabs by 21:16:40,
    none skipped.
  - **Live:** the start-up hold ended 21:17:00; at 21:17:16 `[msg] directory edited (message 916, rich: 1 tag(s), 1 tab
    chip(s), 6 tag(s) on no open tab not listed)` — the directory's FIRST edit: Telegram took a rich `editMessageText` of
    the thread-less rich message. state.json's `directoryHash` moved (160477192 → 707476022), `directoryRich` and
    `directoryPinned` stay true; no new messaging.log line, no `[tg]` failure, no swallowed exception.
- **Open:** the look on the user's phone and Desktop (the chips' looks, the disabled chips, the pinned bar's first line, a
  tap); whether a pin in a bot forum's General shows in every topic's pinned bar or only in "All" (not documented); a
  production build and swap need the user's word.

#### 21.16.7 The DOT: putting a tab's topic first in the thread list (2026-10-17)

- **Why:** the user tapped a title chip on Telegram Android and landed "in a place in the 'All' page", and asked for a jump
  into the topic ("try using the url technique or search online how"). §21.16.3 is the finding: no link opens a topic of a
  bot chat on Android, and nothing online says otherwise. Offered three ways, the user chose **"Link + dot button"** ("Search
  online for better or do this"): the title stays the link (Desktop, iPhone), and the dot gives every app a way in.
- **What it is:** in the RICH directory every listed tab WITH a topic shows its state dot as an in-text callback button,
  before its title chip: `<tg-button type="callback_data" data="d:front:26785">🔵</tg-button> <tg-button type="url" …>🟦
  Agentmaster</tg-button>` — no style attribute, the app's plain button, so the dot keeps its state color. A tab with no topic
  keeps a plain dot. The CLASSIC render (the rich switch off, or a refused rich form) keeps plain dots: Telegram HTML has no
  in-text callback button. One italic line under the 🏷️ Tags heading, rich only and only when some listed tab has a topic,
  says which does what: "Tap a title to open its thread (Desktop, iPhone). Tap its dot to put the thread first in the list
  (any app)."
- **What a tap does:** `_handleCallback` reads the data (`ParseDirectoryFrontCallbackData`: the THREAD — stateless like the
  Search buttons, so a dot works after a restart, and it survives a rekey of the topic to the tab's next conversation) and
  answers with `_bringTopicToFront`: the topic is found by its thread, its card's `CardState::repostWanted` (the re-sort's own
  flag) is set, and the tick is woken. The next per-topic pass (`_refreshCard`) deletes the sticky card and sends it again,
  silently — two calls. The card is then the topic's newest message, and Telegram orders a bot chat's topics by their last
  message (§21.8), so the topic is FIRST in the thread list on every app (after any thread the user pinned); on Android the
  "All" view also puts "Continue last thread ›" under the card, at the bottom (`ChatMessageCell`: the chat's last message, in
  a topic). On Android that is then one more tap: the first thread tab, or that button.
- **The toast** (`DirectoryFrontAnswer`, the callback's answer, under Telegram's 200 characters): `↑ “Agentmaster” goes first
  in the thread list`; `… once its history is in` while the topic's history replay runs (its sticky card stays above the
  history until the replay is in, §21.9; the flag waits for it); a dot whose topic is gone (the directory is edited at most
  every two minutes): "That thread is gone: its tab closed or went idle. The list follows within two minutes." A second tap on
  the same dot within 10 s (`kFrontTapGapMs`) answers the same toast and queues nothing: a double tap must not cost four calls
  of the chat's ~20-a-minute budget.
- **The re-sort leaves the topic first.** Without a hold, the quiet re-sort (§21.9: once a minute, when nothing was posted for
  30 s) sees the topic out of MOST RECENT order and re-posts every card that ranks above it — up to 24 (`kResortTopTopics`, §21.52) —
  undoing the move a minute later. `_frontHeld` (tick thread) records the session's order key (`_orderKeys`' MostRecentSortKeyMs)
  at the tap, and `_resortTick` leaves the topic OUT of the list it orders — neither moved down nor counted as "not quiet" by
  its own re-post — while that key is unchanged. The session's next turn changes the key (a turn boundary); from then on the
  topic is ordered like any other. The poll thread only records the tap (`_frontRequests`, under `_mtx`); the tick folds it
  in at its re-sort pass, because the order keys are the tick thread's. A re-sort already in progress re-posts the topic LAST
  (it is moved to the end of the queue), so it ends on top of what that re-sort builds. Holds and requests are cleared with the
  re-sort's state (a start, a bot change, a recreation); a held session whose topic is gone drops out at the next pass.
- **Logs:** `[msg] <sid8> put first in the thread list (a directory dot)` (`; its card moves once its history replay is in`),
  `[nav] remote telegram front <sid8>` / `… front thread <id> -> no topic`. The directory's post and a run's first edit count
  them: `…, N tab chip(s), M dot button(s), …` (`DescribeDirectoryRender`, `DirectoryRender::dotsShown`).
- **The code:** MessagingDirectory.h (`kDirectoryFrontCallbackPrefix`, `DirectoryFrontCallbackData`,
  `ParseDirectoryFrontCallbackData`, `DirectoryFrontAnswer`, `detail::DirectoryDotHtml`, the legend, `dotsShown`; its header
  note now says what each app does with a title link); Messaging.Inbound.cpp (`_handleCallback`'s branch, `_bringTopicToFront`,
  `kFrontTapGapMs`); Messaging.cpp (`_resortTick`'s fold and hold, the three resets); Messaging.h (`_frontRequests`,
  `_frontTapMs`, `_frontHeld`). Commit 94ed14af8.
- **Tests** (`TestMessagingDirectory`): every rich tab line carries its dot button and the tab with no topic a plain dot; the
  classic render has no button and no legend; the legend sits under the Tags heading and is absent when no listed tab has a
  topic; `dotsShown` and the log's words; the callback data's round trip, its bound, and every malformed form reading as no
  topic (empty, `0`, a sign, junk, a trailing space, another prefix, another button's data, 19 digits); the toast with a
  title, with the history pending, with a blank title, and a 500-character title kept under 200. The isolated m5 run (HEAD
  3a7654d01 + this work): 7,666 checks, only the 3 known TestTaskbarBadge failures. `cl /Zs` with the last Debug build's
  flags of Messaging.cpp, Messaging.Inbound.cpp and AgentManagerContent.Settings.cpp (another includer of Messaging.h): clean;
  a negative control (a false `static_assert` on `kDirectoryFrontCallbackPrefix` appended to a copy of
  Messaging.Inbound.cpp) failed as it must.
- **The build** (2026-10-17 23:54 – 2026-10-18 00:06): it waited ~30 min for another session that was editing
  `TerminalPage.h`, `Engine.h`, `SessionSearchTools.*` and the wapproj in the same tree, until that session committed its
  work as 570f5f9c3 (the AI search's window and tab tools); a build before that would have shipped it half-done. Then Debug,
  HEAD 570f5f9c3, into `Q:\agentmaster-layouts\Debug` while dev ran from `Debug-B`, from a session inside production
  (`devbuild.ps1`, this session's scratchpad `swap\`). PURGED although no listed trigger changed (`SessionModels.h`,
  `SessionRegistry.*`, `*.idl`): 570f5f9c3 gave the `TerminalPage` class (`_windowAgentToolsToken`) and the `Engine` struct
  (the agent-tool sinks) new data members, the stale-layout case the purge rule exists for; the script's new `-ForcePurge`
  says why in its log. 704.5 s with 3 compilers, "Build OK"; TerminalApp.dll bakes 570f5f9c3, the manifest
  `AgentmasterDev 0.0.1.0`, 192 icons, the layout idle. K: sat at 0–1 GB free while the session waited (a docs edit failed
  `ENOSPC`); no build of this repo ran then, and the top writers were Rider (with `K:\source\NumSharp` open) and .NET
  build nodes.
- **The swap** (00:06:49, `Swap-AgentmasterLayout.ps1 -PackageName AgentmasterDev`; two open dev sessions, both Idle):
  0.0.1.27 → 0.0.1.28, drain 5.1 s, register 2.3 s at the first attempt, **downtime 7.9 s**; the window re-homed 57 tabs by
  00:09:08, none skipped.
- **Live** (dev hooks.log, `messaging\telegram\state.json`, `messaging.log`): 00:07:00 connected; 00:09:08 the start-up hold
  ended (129 s); 00:09:39 `[msg] directory edited (message 916, rich: 1 tag(s), 1 tab chip(s), 1 dot button(s), 6 tag(s) on
  no open tab not listed)` — Telegram took a rich `editMessageText` whose text holds an in-text `callback_data` button.
  state.json's `directoryHash` moved (707476022 → 1661888261: the dots and the legend are in the rich text the hash covers),
  `directoryRich` and `directoryPinned` stay true. No `[tg]` failure, no 429, no swallowed exception, no new messaging.log
  line, no Application Error.
- **Open:** a tap — only a real tap sends a callback, so it waits for the user's Android: the dot's look, the toast, the
  thread first in the thread tabs, "Continue last thread ›" under the card, and the `[msg] … put first in the thread list`
  line; whether iOS opens the topic from the title as its source says; a production build and swap need the user's word.

#### 21.16.8 The RECENT ACTIVITY section: the ten newest tabs that are not stationary (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.31)

- **The user's request** (2026-10-19): "In the telegram pinned message we specify the tabs we have. At the bottom add the top
  10 tab titles in the order of their recent activity and that are not in stationary status." Once the first version was
  written (32fcf915b, which left Idle tabs out): "Do include idle ones please".
- **What it shows** — the directory's last section, right before the footer:

  ```
  🕘 Recent activity
  [⚪] [🟦 notes]              the newest first; an Idle tab is listed too
  [🟡] [🟩 docs]
  🟠 [🟪 hotfix review]        no topic yet: a plain dot and a chip that opens nothing
  [🔵] [🟦 Agentmaster]
  [🔴] [🟥 zeta error]
  updated 5 minutes ago
  ```

  At most ten rows (`kDirectoryMaxRecentTabs`), each the dot and title chip a tab has under a tag — the same two functions
  build both (`detail::DirectoryTabRowRich` / `DirectoryTabRowClassic`; the tag sections call them too now, their output
  unchanged byte for byte): in the rich render the dot is a callback button when the tab has a topic (§21.16.7) and the
  chip a URL button to its topic in its color's look; in the classic render a plain glyph and a link. The rest are not
  counted: the stats rows above count every state. With nothing to list (no open tab, or every open one has ended), one
  line: "No tab to list: none is open, or every open one has ended."
- **"Stationary"** (`DirectoryStateIsStationary`): **Done** only — a tab whose claude has ended; nothing happens in it until
  it is restarted. Listed: **Running**, **Waiting for you**, **Needs approval**, **Error** and **Idle**. The first version
  (32fcf915b) read the user's word as "nothing happens in the tab and nothing is asked of the user" and left Idle out too;
  the user's answer the same day: "Do include idle ones please". So on a quiet fleet the section lists the ten tabs used
  last, whatever their state. An Idle tab past its topic's idle grace (D25) has no topic: its row is a plain dot and a chip
  that opens nothing until its next turn. ⚠ A state added to `SessionState` later is listed until it is named in
  `DirectoryStateIsStationary`.
- **The order — "recent activity"** (`PickDirectoryRecentTabs`): the side panel's MOST RECENT key (`MostRecentSortKeyMs`:
  the newest turn boundary — a prompt sent, a turn finished — or needs-approval edge — the session started asking for an
  approval, or was answered, since 2026-11-21 (SIDE_PANEL.md §2 *Needs approval counts as activity*) —; for a session with
  none yet, its creation instant), compared by the topic list's own rule (`TopicRanksAbove`, §21.8), so the section lists
  the tabs in the order their threads stand in Telegram's thread list; equal keys by title case-insensitively, then by
  session id. Not the MOST ACTIVE key (every hook and tool call): that one reorders the running tabs on every check, and the
  directory would be edited every two minutes for nothing. The MOST RECENT key moves only when a turn starts or ends or the
  session enters or leaves Needs approval — when the state glyph and the stats rows change anyway —, so the section costs
  no edit of its own. ⚠ A tab that has been running one long turn ranks by that turn's START (or its last approval), below
  a tab whose turn ended a minute ago.
- **The population:** every open Claude tab (live, in a tab) — the stats rows' and `/board`'s (a Codex tab has no topic,
  D23). A tab can be listed both under a tag and here.
- **Its room in a full message:** the section is built BEFORE the tag sections, and their size checks count it (the rich
  render under 32,000 characters with its 400-character tail reserve, the classic one under 3,800), so a fleet with many
  tags leaves tags out ("… and N more tags") before it touches the ten rows.
- **The legend** ("Tap a title … Tap its dot …") goes under the first heading whose rows have dot buttons: under Tags as
  before, or under Recent activity when no tag section has one. Once at most.
- **The hash** covers the section, so a change of what it lists — a tab joining or leaving, a state, the order, a title —
  edits the directory (at most every two minutes, §21.16.4); a Done tab, the order of the candidates and an eleventh, older
  tab change nothing. The first start of a build with it EDITS the directory once (the new section moves the hash).
- **Logs:** `DescribeDirectoryRender` adds `, N recent tab(s)` to the words of the post and of a run's first edit;
  `dotsShown` (`, M dot button(s)`) counts the section's dot buttons too.
- **The code:** MessagingDirectory.h (`kDirectoryMaxRecentTabs`, `DirectoryTab::recentMs`, `DirectoryModel::recent`,
  `DirectoryRender::recentShown`, `DirectoryStateIsStationary`, `PickDirectoryRecentTabs`, `detail::DirectoryTabRowRich` /
  `DirectoryTabRowClassic`, `RenderDirectory`, `DescribeDirectoryRender`); Messaging.cpp (`_directoryTick` fills the
  candidates from the sync's facts: `TabFact::mostRecentMs`, the topic's thread); Messaging.h (`_directoryTick`'s doc).
- **Tests** (`TestMessagingDirectory`): the stationary states (Done only; Idle listed); the pick (the ten newest, an Idle tab
  listed, a Done one left out however new, the candidates' order irrelevant, ties by title and then session id, no room, no
  candidate); the section right before the footer in both renders with its exact rows (dot buttons, an Idle tab's dot, a tab
  with no topic, four chip looks) and after the tag sections; an Idle tab alone listed with a plain dot; the legend once,
  under Tags or under Recent activity; the counts and the log's words; the empty line, and only Done candidates rendering
  exactly like none; the hash (a Done candidate, the order and an older eleventh out; a state, a tab going idle — it stays,
  its dot changes —, a tab ending — it leaves — and a new turn boundary in); ten at most; a full message keeping all ten rows
  in both renders, the classic one still one message.
- **Open:** the look on the phone; a build and swap need the user's word. Done is the one state still left out (one line of
  `DirectoryStateIsStationary` lists it too).

### 21.17 Every title opens its topic, the "👤 You" line names its session, turns reply to turns, and a NEW THREAD starts a session (2026-10-18; LIVE on dev 0.0.1.29 since 02:27)

> The user's requests (2026-10-18): "1. The user prompt message should have the title at 2nd row (below "You * time * typed at
> pc") which is clickable jumping to the thread like other titles. Other titles that are not, should jump to the thread. 1.5.
> The you messages which are the user starting a turn, should be a reply to previous user message. this way we can jump between
> user turns. 2. When creating a new thread in telegram and user is typing a prompt, similar to browse, ask user to pick
> workdir. two lists, one of most recently 10 with paging and second is top 10 used overall with paging. once picked, removed
> and that folder is used to create the session. this covers creation of a new tab. Then user can set the title."

#### 21.17.1 Every title is a link to its topic

- **What changed.** A title TOKEN (§21.15) can name its session's topic: `TgTitleToken(form, square, title, threadId)` writes a
  THREAD part (`kTgTitleTokenThread`, U+E003, and the thread id's digits) between the square and MID. The send layer renders such
  a token as a LINK to the topic once it knows the bot's username: in a rich message a URL chip — the §21.16 directory's own
  button, `<tg-button type="url" style="primary" url="https://t.me/<bot>/<thread>?topic=<thread>">🟦 title</tg-button>`, the
  same look and label as the §21.15 copy chip — and in a classic message an `<a href>` around the title, the square left
  outside. One link builder, `TgTopicUrl` (TelegramFormat.h), now serves the directory too (`DirectoryTopicUrl` calls it).
- **Where.** The card's title (`CardExtras::threadId`, its own topic); the change line "“🟦 old” changed the title to “🟦 new”"
  (`BuildTopicChangeNoticeHtml`'s `threadId`); the 🔎 Search answer's cards and the pick menu (`SearchCard::threadId`, the
  session's topic when it has one); `/status`, `/rename`, `/summary`, the cut-off-turn confirm and `/idle` (`_threadOf`); and
  the new "👤 You" row (§21.17.2). A session with no topic (closed, idle past its grace, not opened yet: "Opened … — its topic is
  coming up") keeps the copy chip / plain mention.
- **What a tap does** is §21.16.3's finding: Telegram Desktop opens the topic, iOS should (read from its source only), Telegram
  ANDROID lands in the chat's "All" view at the topic's first message — no link form changes that. The dot button (§21.16.7) is
  still the way in on Android. A URL chip no longer COPIES the title (a button has one action); `/sessionid` and the PC's copy
  menus still give the title and the id.
- **The hash does not move.** Every hash of a text — the card's `cardTextHash`, the directory's — is taken over the render
  WITHOUT the username (`TgRenderTitleTokensClassic(text)`, the pre-§21.17 bytes), so no card is re-edited because of the links
  in a burst. The link is a FORM, like the rich-ness: `TopicRecord::cardLinked` (persisted, absent = false) says whether the card
  already carries it, and the SLOW FORM UPGRADE (§21.15, `_takeCardFormatSlot`, one card per `kCardFormatGapMs` within the
  chat's budget) re-edits every unlinked card once — also a card whose rich form Telegram refused for that text: the edit falls
  back to the classic form, which carries the link. The log says `card re-edited with a title chip that links to its topic (its
  form only; N more card(s) to go)`. Messages already sent (the history, older replies) keep their copy chips.
- **The username** comes from this run's `getMe` (`_botUsername`), copied for the send paths behind its own leaf lock
  (`_linkBot`, `_linkBotMtx`: some callers of `_sendText` / `_editText` hold `_mtx`). Before the first `getMe` answers, and after a
  token change until the new bot's does, titles go as before.

#### 21.17.2 The "👤 You" line's title row

- **The line:** `<b>👤 You</b> · 14:02 · typed at the PC · ⏳ running`, then the SESSION'S TITLE on the second row — a URL chip in
  the tab's color look (rich) or `🟦 <a href>title</a>` (classic) —, then the prompt. In the chat's "All" view, where every
  topic's messages run together, the row says whose turn a line is and opens its thread.
- **Every "👤 You" line the bot posts:** the live prompt (`_applyItems`), the live answer (↩ answer) and slash command, the
  status edits of the last prompt (`_showPromptStatus` builds the same row, with the topic's title and square of NOW), and the
  history replay (`RenderHistory` / `PlanHistoryPosts`' `titleRow`). One builder for all: `UserLineTitleRow(title, sessionId,
  nameColor, threadId)` — the topic record's title (the short id when blank, the first line, 120 characters) and the square its
  name shows. A line with a row carries a title token, so it goes as a RICH message (with the classic render as its fallback).
  A message sent AS THE USER (secretary mode) holds the user's words only: no row.

#### 21.17.3 A turn's prompt line replies to the previous turn's

- **Live:** the line of a new turn's prompt (not a message typed mid-turn) is sent as a REPLY to the previous turn's prompt —
  the mirror's `PromptRef` of that turn (its id may still be in flight: the outbox's pre-send hook resolves it), else the
  record's `promptMessageId` (after a restart), else, once the topic's history replay is done, the replay's last line. A tap on
  the quote jumps to that turn; its own quote jumps to the one before. The previous prompt may be the user's own message from
  the phone: the bot's line quotes it all the same (`allow_sending_without_reply`: a deleted one costs nothing).
- **The history replay** chains its turns the same way: each turn's prompt line replies to the previous turn's line of the
  replay. The chain's last link is kept on the record (`TopicRecord::historyPromptMessageId`, persisted, written when the line's
  send answers), so a replay that a restart interrupted goes on with its chain, and the first live turn after the replay quotes it.
- **Limits:** the user's OWN messages (sent from the phone, or AS the user by the secretary bot) cannot be made replies — the
  chain runs through the bot's lines, and a user's message is quoted only when it is the previous turn's prompt. A live turn that
  starts while the history replay still runs has nothing to quote (the replay's line it would quote is not posted yet).

#### 21.17.4 A thread the user opens starts a new session

> **Since §21.25 (NOT BUILT yet)** the folder picker below is the FIRST step of a wizard: a typed folder that does not exist is
> offered for creation, an optional model and a window follow, ✖ Cancel and a day of nothing chosen delete the thread, and the
> wizards and launches survive a restart. What this section says about the picker, the bind and the hand-over still holds;
> §21.25 says what changed.

- **The flow.** The user opens a thread in the bot's chat. Telegram sends `forum_topic_created` from the user (before §21.17
  the bot answered "Topics are made from Agentmaster's tabs"), then the user's message.
  - A thread the user NAMED (`is_name_implicit` false): the name becomes the session's title, and the picker goes up at once.
  - A thread Telegram named after the first message (`is_name_implicit` true): the picker goes up with that message — one post,
    not a post and an edit. (§21.48: Telegram for Android 13.0.x sends that message WITHOUT the thread's id; the opener follow
    takes a thread-less message stamped within 5 s of the creation as the thread's.)
  - A message in any thread no session owns (one the user opened, one made before §21.17, one whose session closed while the
    thread stayed) is HELD (👀 reaction), and the thread gets a picker if it has none; a recreation's old topic, about to be
    deleted, is told so instead.
- **The PICKER** (MessagingNewThread.h, `BuildNewThreadPickerHtml` / `BuildNewThreadPickerKeyboard`): "📂 New session — pick
  the folder it works in", what happens to the held messages, how the title is chosen ("Its title: <b>name</b> — rename this
  thread to change it", or the folder's name), "Or send a folder's full path"; then two lists, each with its own paging, ten a
  page, every line numbered like its button:
  - 🕘 **Recent** · 1–10 of 34: `<b>1</b> K:\source\Agentmaster · 3m ago` — the folder whose newest session was active last,
    first (`SortFoldersByRecency`).
  - 🏆 **Most used** · 1–10 of 34: `<b>1</b> K:\source\Agentmaster · 412 sessions` — the folder more sessions worked in, first
    (`SortFoldersByUse`).
  - Buttons two to a row, `🕘 1 · Agentmaster` (a folder's name; its parent too when another shown folder has the same name,
    `NewThreadFolderLabel`), each list's PAGER row, and `✖ Cancel`. The buttons' data names the list and an index or a page
    (`nt:r:12`, `nt:mp:1`, `nt:x` — `NewThreadCallbackData` / `ParseNewThreadCallbackData`), never a path (a path can pass the
    64-byte limit); the lists live in the picker's state. A page change edits the picker in place.
  - **The PAGER row** (2026-10-18, NOT BUILT yet; the user's "We start with one button to the right and after moving one page
    there are 2 buttons and one label in middle for the page number. reaching end shows only to the left", after "When I click
    Recent / Most Used, it only shows one page"; `BuildNewThreadPagingRow`): the page label `2 / 4` (`NewThreadPageLabel`), with
    `◀ Recent` on its left from the second page on and `Recent ▶` on its right until the last page — the first page
    `[1 / 4] [Recent ▶]`, a middle page `[◀ Recent] [2 / 4] [Recent ▶]`, the last `[◀ Recent] [4 / 4]`; the same for Most used.
    The label is there on every page: it puts a lone arrow on its side (Telegram stretches a lone button over the whole row) and
    says from the first page how far the list goes. A list that fits on one page has no pager. A tap on the label changes
    nothing: its data (`nt:rl:1` / `nt:ml:1`) only answers a toast, "Recent: page 2 of 4 (folders 11–20 of 34)"
    (`NewThreadPageToast`). Before, the row held only the arrows that led somewhere, so the first page showed one row-wide
    `Recent ▶` and the last page one `◀ Recent`, with no page number.
- **The lists** (`BuildNewThreadLists`) are the Sessions page's folder universe (`CollectSessionFolders`, §10 of SESSIONS.md:
  a session counts for its launch folder and, when it differs, its inferred one) over EVERY session the registry holds, the
  archived ones too ("top 10 used overall") — read through a new lean read, `SessionRegistry::PlaceSamples` (two folder
  strings and a stamp per record, never the queues). The machine's temp roots are left out (`CollectMachineTempRoots`), and
  every listed folder is probed once (`GetFileAttributesW`: a deleted folder is not offered; a UNC path is kept unprobed, an
  offline share would hold the poll thread; since 2026-10-18 every other folder through the BOUNDED probe below, so a drive
  letter mapped to a share cannot hold it either). At most 100 folders a list.
  - **How many pages that is** (counted 2026-10-18 from each profile's `sessions.json`, the registry's own store): DEV's 217
    sessions worked in 20 folders that still exist, so each of its lists has exactly TWO pages — one tap of `Recent ▶` reached
    the last page, which is why "it only shows one page" on the dev bot; production's 1,724 sessions give 37 folders (4 pages).
    Every Claude Code session on the machine (4,519 transcripts under `~/.claude/projects`) was launched in 76 existing folders
    outside the temp roots (8 pages), but the picker reads only the sessions the registry holds.
- **A pick** (`_startNewThreadSession`; since §21.25 the wizard's last step, `_launchNewThread`, which also carries the chosen
  model, window and anchor tab): the folder is checked again; a session id is minted (`NewSessionId`) and recorded with
  the thread, the title and the held messages in `_threadBinds` BEFORE the launch, because the launch is asynchronous; then a
  `RemoteLaunchRequest` NewSession with `newSessionId` goes to the most recently active window, which opens a background tab
  with THAT id (`_RemoteLaunch` → `_SpawnClaudeSession` → `_LaunchClaudeSession`'s `presetSessionId` → `BuildClaudeSpawn`'s
  `targetSessionId`, which a fresh launch now honors as a re-fork did — a freshly minted GUID names no transcript). The picker is
  deleted (the user's "once picked, removed"); the toast says "Opening a new session in Agentmaster…". A typed folder path
  (`NewThreadTypedFolder`: one line, absolute, quotes and `/` allowed) is a pick too. A refused launch (no window) keeps the
  picker. Cancel deletes the picker and drops what it held (the messages stay in the chat).
- **The folder checks are bounded** (2026-10-18, NOT BUILT yet; `FolderProbe.h`). Every check of a folder runs on the POLL
  thread, the one that reads Telegram — a pick (a button, a typed path), the picker's lists, and the 🔎 Search topic's
  `/newsession <folder>` — and `GetFileAttributesW` on an offline network share waits for the network's timeout, tens of
  seconds, while the whole bot reads nothing (every topic, Search, every button). A file call cannot be cancelled, so
  `FolderProber` runs each probe on a thread of its own and the caller waits only as long as it chooses: a pick waits at most
  2 s (`kNewThreadPickProbeWaitMs`) for a FRESH probe, the lists at most 250 ms a folder and 1.5 s for all of them
  (`kNewThreadListProbeEachMs`, `kNewThreadListProbeBudgetMs`) and take an answer up to a minute old. A probe that outlasts
  its wait goes on in the background and leaves its answer for the next ask; one path never has two probes (a second ask
  joins the first); at most 16 run at once (`kFolderProbeMaxInFlight`; past it an ask answers at once, unprobed). A folder
  that did not answer is listed like a UNC one, and its pick says "The folder did not answer within 2 s (an offline network
  share?) — try again once it is reachable: <folder>" (`NewThreadFolderNoAnswerText`; the reason first, since a button's toast
  is cut at 190 characters); the picker stays.
- **The binding** (`_adoptBoundThreads`, the tick thread, BEFORE the topic sync's plan): the first sync that sees the session
  live makes the user's thread its topic — a `TopicRecord` with the user's thread id, seeded like a created topic
  (`_seedFromTranscript`: a fresh session, mirrored from its first line), so the plan makes no topic of its own for it. The
  thread is renamed like every topic (`_renameTopic`: state glyph, color square, title; a refused rename stays due for the
  state-name tick), its card is posted, the session at rest is held in "Waiting for you" (like a revive: its topic outlasts the
  idle grace), the background tab is started (`sessionAction "start"`), and the held messages go in order through
  `_handleTopicMessage(…, held = true)` — as if sent in the topic (the first is the session's first prompt; a `/rename` among
  them renames), never asked about as backlog however long the pick took. A message sent while the launch runs is held for it
  too. A bind whose session is not live after 3 minutes (`kNewThreadBindTimeoutMs`) is dropped and the thread is told.
  *(Since §21.23, NOT BUILT yet: the window ANSWERS the launch — a refusal sends the thread back to a new picker at once, with
  the reason and the messages it held; the timeout is left for a PC that never answers, and keeps the messages for the next
  pick.)*
- **While a thread is being bound** (2026-10-18, NOT BUILT yet). The bind stays in `_threadBinds` until its topic is recorded
  AND every message it holds has been handed over: the record goes in and the held messages come out in ONE lock scope, and
  the bind leaves the list only in a scope that finds it empty. A message the user sends in the meantime (the rename and the
  card are Telegram calls, a second or more) joins the bind and reaches the session after the held ones, in the order the user
  wrote them: `_handleMessage` sends a message of a thread that has a topic AND a bind to `_holdForNewThread`, which reads the
  binds and the topics in one lock scope and gives a message whose bind has just gone to the topic. An edit of a message the
  bind still holds replaces it there. Before, the bind left the list first and the record went in after the registry write
  and the transcript seed: a message between the two found neither and got a stray folder picker inside the new topic, and a
  message sent during the rename was queued AHEAD of the held ones (`_queueRemotePrompt` puts a remote prompt after the
  earlier remote ones).
- **The first name's color** (2026-10-18, NOT BUILT yet) is resolved fresh from the session's record and made the sync's
  settled fact before the rename reads it, as `_createTopic` resolves a created topic's color. The sync resolves every color
  from ONE `dir-colors.json` snapshot taken before its registry copy, and a session launched from the phone is often in that
  copy before its tab's first paint has given its folder a color (`_LaunchClaudeSession` records the session, then paints the
  tab, which persists the color): the first name took the folder's preview color, and the name tick re-squared the topic
  once the persisted color showed (seen on dev, 2026-10-18: 91d8d3d1 renamed to “🟡 🟩 BetterClipboard” at 12:45:45.9, then
  to “🟡 🟪 BetterClipboard” at 12:46:34). Of the 616 topics the two installs' logs show made, no other one was re-squared
  within 3 minutes of its creation: a created topic already took its color fresh. The window's launch line of such a session
  is `[spawn] <sid> … (under the id its caller chose)`; until 2026-10-18 it read `[refork]`, as if a never-messaged fork had
  been restored.
- **Held messages at the hand-over** (2026-10-18, NOT BUILT yet). Telegram sends a bot no update when the user DELETES a
  message, so a held message the user deleted while it waited was delivered anyway; and its 👀 stayed on a held COMMAND for
  good (only a queued prompt's ✍ replaced it). Each held message's hand-over now starts with one direct `setMessageReaction`
  that takes the 👀 off, and its answer is the deletion's only sign: "message to react not found" (or MESSAGE_ID_INVALID,
  `HeldMessageGone`) leaves the message out. Any other answer hands it over — a failed call proves nothing, and a lost
  prompt costs more than a stray one —, as does a call that could not be made (the bot stopping, a flood pause on
  reactions). The same removal is then queued under the reaction's outbox key, so a 👀 still waiting there (replaced) or in
  flight (sent first) cannot come back after it; a prompt's ✍ replaces that removal in turn. A message the user deleted
  "for me" only stays with the bot and is still delivered: nothing tells it apart.
- **The title.** The thread's name when the user gave one; else the folder-derived default (`DeriveSessionTitle`). RENAMING the
  thread later renames the session (`forum_topic_edited` from the owner → `_onUserTopicRenamed`: the name without the state
  glyph and color square, `StripTopicNameDecoration`, through `sessionAction "rename"` like `/rename`); the sync then renames
  the thread back to its decorated form and posts its change line. `/rename <title>` in the thread works as everywhere.
- **In memory only.** The pickers (`_newThreads`) and the binds (`_threadBinds`) are not persisted: after a restart a picker's
  buttons answer "This folder picker is from before a restart (or was used): send a message in this thread for a new one", and
  the thread's next message posts a new picker. A picker no one used for a day is forgotten. A start of the bot (a token
  change) clears both.
- **Logs:** `[msg] new thread <id> opened by the user …`, `… opening session <sid8> in <folder> …`, `… is now the topic of
  <sid8> “title” in <folder> 🟦 (N held message(s) handed over)`, `… : N more message(s), sent while it was being bound, handed
  over after the held ones`, `… not bound to <sid8>: the thread or the session has a topic already (N held message(s)
  dropped)`, `… : held message <n> was deleted in Telegram before <sid8> took it; left out (…)`, `… did not come up within
  3 min; the thread is free again`,
  `[msg] <sid8> renamed from its thread …`; `[nav] remote telegram new-thread <id>` (`held` / `-> launch <sid8>` / `cancelled`
  / `bound <sid8>`), `[nav] remote telegram topic-rename <sid8>`, `[nav] remote launch new … id=<sid8>`.

#### 21.17.5 The code, the tests, what is open

- **Code:** TelegramFormat.h (`kTgTitleTokenThread`, `TgTopicUrl`, the token's thread, the linked classic render, the URL chip,
  `TgRichHtmlFromClassic`'s username); MessagingDirectory.h (`DirectoryTopicUrl` → `TgTopicUrl`); MessagingModels.h
  (`UserLineTitleRow`, the builders' `titleRow`, `RenderHistory` / `PlanHistoryPosts`, `CardExtras::threadId`,
  `SearchCard::threadId`, the change line's `threadId`, `TopicRecord::cardLinked` / `historyPromptMessageId`); the new
  MessagingNewThread.h (the picker's pure half; since 2026-10-18 also the probe waits, `NewThreadFolderNoAnswerText` and
  `HeldMessageGone`); the new FolderProbe.h (2026-10-18: `FolderProber`, the bounded folder probe, and `SharedFolderProber`);
  Messaging.h / Messaging.cpp (`_linkBot`, `_threadOf`, the card's link form,
  the live and history chains, `_adoptBoundThreads`); Messaging.Inbound.cpp (the routing, the picker, the pick, the rename);
  SessionRegistry (`PlaceSamples`); RemoteLaunch.h (`newSessionId`); ClaudeSpawn (`targetSessionId`); TerminalPage
  (`_SpawnClaudeSession` / `_LaunchClaudeSession`'s `presetSessionId`, `_RemoteLaunch`).
- **Tests:** `TestMessagingNewThread` (tests_messaging_newthread.cpp) — the link builder; every form of a threaded token with
  and without the username, the hashed render unchanged, a stray THREAD marker, a malformed or overlong thread; the URL chip and
  the copy chip; a title in a quote links, in code not; the card, the change line and the Search cards; the "You" row in the
  three builders and the replay; the record's two fields round-trip; the lists (recency and use orders with their ties, the
  scratch root, a gone folder, one probe per folder, the cap); pages, the callback data and its malformed forms; labels; the
  picker's text and keyboard; a typed folder; a name without its decoration; `PlaceSamples`; and (2026-10-18) the bounded
  probe over an injected probe that hangs on cue — a hung probe answers NoAnswer after the CALLER's wait, a second ask joins it,
  the cap starts no third one, the late answer is kept, `maxAgeMs` 0 asks again, a throwing probe is not kept —, the no-answer
  text, and `HeldMessageGone`'s yes and no answers. `TestSpawnBuilders`: a fresh launch
  takes a chosen id (`--session-id`, no `--resume`), and mints one without. The isolated m5 run (HEAD 0122bde2e + this work):
  7,949 checks, only the 3 known TestTaskbarBadge failures (a first run before the rebase also failed TestCmdPathLimit's
  real-cmd.exe end-to-end once, which this work does not touch; it passed on the re-run). `cl /Zs` with the last Debug build's
  flags on a shadow tree of exactly this commit: the 10 units it touches or that include its headers (Messaging.cpp,
  Messaging.Inbound.cpp, Engine.cpp, MessagingSearchBridge.cpp, AgentManagerContent.Settings.cpp, the three TerminalPage
  units, SessionRegistry.cpp, ClaudeSpawn.cpp) pass; on the live tree all 104 TerminalAppLib units and the CLI's 17 at /W4 /WX
  pass; three negative controls (`static_assert`s on `kNewThreadPageSize`, `TopicRecord::historyPromptMessageId`,
  `RemoteLaunchRequest::newSessionId`) fail with exactly C2338.
  - **The pager row** (2026-10-18, NOT BUILT yet): the label's data and its malformed forms, the label text, the toast (a middle
    page, a page past the end, an empty and a one-page list), `BuildNewThreadPagingRow` on the first, a middle and the last page,
    past the end, a two-page list and a one-page list, and the keyboard's pager rows on a middle page and on both last pages. The
    isolated m5 run (HEAD 2e538942c + this change): 8,071 checks, only the 3 known TestTaskbarBadge failures. `cl /Zs` with the
    last Debug build's recorded lines: Messaging.Inbound.cpp, Messaging.cpp, Engine.cpp, MessagingSearchBridge.cpp,
    TerminalPage.AgentEngine.cpp and AgentManagerContent.Settings.cpp pass; a probe that calls `BuildNewThreadPagingRow` with
    one argument too few fails with exactly C2660.
- **The build** (2026-10-18 02:14–02:26): Debug, HEAD d683a3270 (it also carries another session's §21.18 start note,
  0122bde2e), into `Q:\agentmaster-layouts\Debug-B` while dev ran from `Debug`, from a session inside production
  (`devbuild.ps1`); the tree was clean (both sessions' work committed). PURGED: `SessionRegistry.*` changed since the last Debug
  build (570f5f9c3), and `Messaging.h` / `TopicRecord` / `Engine` gained members. 690.6 s with 3 compilers, "Build OK";
  `TerminalApp.dll` bakes d683a3270, the manifest `AgentmasterDev 0.0.1.0`, 192 icons, the layout idle. K: had ~250 MB free
  throughout (the intermediates go to Q:).
- **The swap** (02:27:24, `Swap-AgentmasterLayout.ps1 -PackageName AgentmasterDev`; two open dev sessions, both Idle):
  0.0.1.28 → 0.0.1.29, drain 5.6 s, register 3.1 s at the first attempt, **downtime 9.4 s**; the window re-homed 57 tabs by
  02:29:44, none skipped.
- **Live** (dev hooks.log from the pre-swap offset, `messaging\telegram\state.json`, `messaging.log`, the Application log):
  02:27:36 connected; §21.18's start note posted in 🔎 Search (message 931, "the previous run did not close" — the swap stops
  the GUI); the start-up hold ended after 129 s. Every one of the 48 topic cards now carries its title LINK (`cardLinked` true
  for 48 of 48): two by the slow form upgrade (`… card re-edited with a title chip that links to its topic (its form only; 45 more
  card(s) to go)`), the rest by the content edits §21.18's card change (the default runner line left out) asked for anyway.
  The first traffic line: `editMessageText=136 … edits(card=136)` in 10 min — the restore's usual burst (102–134 at every dev
  start of 2026-10-17/18), no 429. No `[tg]` failure, no refusal, no swallowed exception, no new messaging.log line, no
  Application Error; the process alive past the hold.
- **Open:** the user's side, on the dev bot (`@ExampleSessionsDevBot`): a new thread → the picker → a pick → the thread
  becomes the topic with its card, the held prompt delivered; a rename of the thread; the title chips opening their threads
  (Desktop) and the reply chain's quotes (a turn typed at the PC posts the "👤 You" line with its row); whether Android does
  anything better with the URL chip than with the directory's (it should not, §21.16.3). Not in production (needs the user's
  word).

### 21.18 The start note at every launch, and the card's default runner line (2026-10-18; LIVE on dev 0.0.1.29 since 02:27)

> The user's two requests (2026-10-18, session 0e4c554e): "When agentmaster launches, it should send a message on
> telegram to Search topic mentioning that. This will help us notice restarts or regain accessability", and
> "\"Runner Auto * queue 0\" is the common default and should be hidden (not plotted)".

**What v1 did (404e57f8f, 2026-10-16).** A start note existed: at the first tick after the connect the bot
posted "Agentmaster started — N topic(s) kept from the last run" in 🔎 Search, silent, plus "⚠ the previous run
ended unexpectedly at <time>" with sound when the previous run's marker was still on disk. Four defects:

- **Every end read as a crash.** The app ends with `TerminateProcess` (WindowEmperor) and the engine is never
  destroyed, so `MessagingService::Stop` — the only code that deletes the marker — never runs at a quit: the
  marker is always there. Neither install's hooks.log holds a `[msg] messaging stopped` line since 2026-10-16. So
  every start note rang and claimed a crash, a quit included.
- **The crash time was an EMPTY date-time entity** (`<tg-time unix=… format="t"></tg-time>`, no text inside):
  an entity over no text shows nothing, so the line ended "…ended unexpectedly at".
- **No version:** `ServiceHooks::versionWord` was never set (Engine.cpp's comment said the app layer set it;
  nothing did).
- **No trace of its delivery:** nothing logged the send, so the logs cannot show that a note arrived — only the
  10-minute traffic line's `sendMessage` count (each dev start of 2026-10-17: `setMyCommands=1` and `sendMessage=1` to
  `3` in its first 10 minutes; `messaging.log` holds no refusal of it).

**What the note says now** (`AgentMaster/MessagingStartNote.h`, pure; `BuildStartNoteText`), one fact per line:

```
🟢 Agentmaster started · dev 0.0.1.29 (was dev 0.0.1.28)
⚠ The last run did not close normally (a crash, a forced stop or a Windows shutdown): last seen running at 00:06 · offline about 1m.
48 topics kept from the last run.
```

After a quit the second line reads "The last run closed at 23:58 · offline 9m." A note sent 2 minutes or more after
the bot started (`kStartNoteLateMs`) adds "⏳ Sent late: the bot started at 08:01, 14m ago, and could not post until
now (no connection to Telegram, or its topics were off)": its Telegram time is then when access came back, not the
launch. Each time is a date-time entity WITH the PC's clock text inside (`format="t"` on the note's own day, `"dt"`
on another), so an app that does not know the entity still shows the time. The text is built at each send attempt,
with that attempt's clock.

**Three kinds** (`ClassifyStartNote`, `StartNoteRings`):

| The start | Heading | Sound |
|---|---|---|
| the bot's first start, within 5 minutes of the process start (`kStartNoteLaunchWindowMs`) | 🟢 **Agentmaster started** | yes |
| the bot's first start, later (messaging switched on in a running app) | 🟢 **The Telegram bot started** + "Agentmaster has been running since …" | no |
| a later start in the same process (a Settings save restarted the bot) | 🔄 **The Telegram bot restarted** + "Agentmaster kept running; a Settings change restarted the bot." | no |

The sound is the point of the note ("notice restarts"); a start of the bot inside a running app happens while the
user is at the PC, and a ring there would announce a restart of Agentmaster that did not happen.

**Closed or crashed** (`StartNoteRunClosedCleanly`). `<profile>\messaging\run.closed` ("<unix ms>") is written when
the app's LAST window closes: `Engine.cpp` `UnregisterLiveWindowIn` (the live window set became empty) →
`MessagingService::NoteAppClosing`. The previous run counts as closed only when the stamp is at or after its last
marker write. For 30 s after the stamp the tick writes no marker (`kAppClosingMarkerHoldMs`): a marker written between
the stamp and the end of the process would make a quit read as a crash. Past the 30 s the app evidently goes on (the
last tab torn out into a new window empties the set for a moment), the next marker write outdates the stamp, and a
later crash reads as a crash. A crash, a hot swap's `Stop-Process`, a Windows shutdown (`WM_ENDSESSION` ends the
process without closing the windows) and a power loss leave no stamp. Both files are read and removed when the note's
facts are gathered (`_ensureSearchTopic`), so a later start never reports them again.

**The version and "(was …)".** The run marker is "<unix ms> <version word>" now (`FormatRunMarker`); a build before
§21.18 reads its number first with `std::stoll`, so a rollback still reads it. The version word
(`FormatAppVersionWord`; `Engine.cpp` `AppVersionWordForMessaging`, plain Win32): the package identity's
Major.Minor.Build.Revision, with "dev " before it in the dev package; "portable " and the `.am-version` stamp in a
portable copy; "" in a local unpackaged build (no version shown). A different version in the previous run's marker
adds "(was <old version>)" — the one sign that a restart was an UPDATE, since a hot swap stops the app like a crash.

**Delivery** (`_pumpStartNote`, `_onStartNoteSent`), all in hooks.log:
- `[msg] start note: the app's launch, version dev 0.0.1.29, the previous run did not close (last seen alive 00:06, dev 0.0.1.28), 48 topic(s) kept`
  when the facts are gathered;
- `[msg] start note queued for the Search topic (thread N, with sound)` at each attempt;
- `[msg] start note posted in the Search topic (message N)` on arrival.

A passing failure (no answer, a 5xx, a 429 that outlasted the send loop's one wait) is sent again after 30 s, the
wait doubling up to 10 minutes, 12 sends in all. "Message thread not found" (the user deleted the Search topic)
forgets the topic: the next tick makes a new one, with its intro, and the note goes there. Any other refusal is
logged and dropped. Because a deleted Search topic now leads back to its creation, that call takes the call slot
(`_awaitCallSlot`), respects a parked method (`_handleTickFlood`) and waits 60 s after a refusal
(`kSearchCreateRetryMs`) instead of being made again on every 1.5 s tick.

**The card's runner line** (`BuildCardText`): left out while it is the common default — an Auto runner, no Pending
prompt, no global pause. A Paused runner, the global pause or a queued prompt brings the whole line back in its old
words ("Runner Paused · queue 0", "Runner Auto (Off globally) · queue 0", "Runner Auto · queue 2 — next: “…”"). The
place line no longer ends with a line break; each following line brings its own, so a card without the runner line
has no empty line and no trailing break, and every card that shows the line is byte for byte what it was. Only the
cards in the default change their text, so their hash: one edit each, once, after the upgrade, in the start's own
burst of card edits (dev, before this change: 102–133 card edits for its 48 topics in the first 10 minutes of each start on 2026-10-17).

**Tests** (`TestMessaging`, `tests_messaging.cpp`): the runner line in every combination (left out, the global
pause, a queue, a sent-only queue, Paused, no empty line, no trailing break, the hash apart); the marker both ways,
a torn one, non-ASCII, the rollback read and a round trip; the close stamp; the version word; the three kinds; the
clean-close rule; the sound; the note's text after a hot swap, a quit, on another day, sent late, for the two silent
kinds, at the first start ever, and with an escaped version.

**Check after the build** (each install):
1. The start: one ringing note in 🔎 Search; hooks.log `[msg] start note: …`, `… queued …`, `… posted … (message N)`.
2. Quit Agentmaster (close every window), start it again: hooks.log at the quit `[msg] the app's last window
   closed: run.closed stamped …`; the note says "The last run closed at … · offline …".
3. A hot swap: the note says "did not close normally" and "(was <the old version>)".
4. A card of a session in the default (Auto, nothing queued) shows no runner line; Paused, a queued prompt or the
   global pause shows it.

**Live on dev 0.0.1.29** (built by another session from d683a3270, which holds this work; swapped in at 2026-10-18
02:27): dev hooks.log `02:27:36.771 [msg] start note: the app's launch, version dev 0.0.1.29, the previous run did
not close (last seen alive 02:26), 48 topic(s) kept` → `… queued for the Search topic (thread 25027, with sound)` →
`02:27:38.304 [msg] start note posted in the Search topic (message 931)`. Check 1 passed in the log; "did not close"
is right for a hot swap, and no "(was …)" yet because the previous run's marker came from a build before §21.18 (a bare
number). Still owed: the note as the phone shows it, checks 2–4, and the next swap's "(was dev 0.0.1.29)". Not in
production.

### 21.19 `/search-tab` and `/search`: the 🔎 Search topic from any topic (2026-10-18; NOT BUILT yet)

> The user's two requests (2026-10-18, session 0e4c554e): "Add /search-tab command which jumps to the search tab", and
> while it was being written, "also add /search which sends a search command to search tab".

**What a bot can do.** Telegram gives a bot no way to switch the app's open view, and no link opens a topic of a bot
chat on Android (§21.16.3). So "jump" is done the directory dot's way (§21.16.7): the Search topic is made the chat's
NEWEST message. Telegram lists a bot chat's topics by their last message, so Search is then FIRST in the thread list on
every app (one tap opens it), and Android's "All" view puts "Continue last thread ›" under it. A search sent from
another topic does the same by itself: its request and answer are the newest messages.

**`/search-tab`** (`IsSearchTabCommand`, `kSearchTabCommands`; also `/search_tab` and a bare `/search`), typed in any
thread — the main view, a session's topic, a thread no session owns yet, Search itself:
1. The command message is DELETED where it was typed (`_deleteCommandMessage`; a bot may delete the user's messages
   in its private chat). It is a move, not content: left in a session's topic it would be that topic's newest message,
   and the sticky card would be re-posted below it a few seconds later (§21.5), putting THAT topic back on top.
2. One silent line in Search: "🔎 Search — first in the thread list now (/search_tab). Ask for a session in plain words
   here, or with /search <words> from any topic; /help lists the rest."

**`/search <words>`** (`SearchCommandWords`, `kSearchCommand`), typed in any thread but Search (`_relaySearchRequest`):
1. The command message is deleted where it was typed, for the same reason.
2. The words are posted in Search as the user's line (`BuildRelayedSearchLineHtml`): "👤 You · 02:41 · 🔎 search, from a
   topic", then the session's topic it came from as a title that links back to it (§21.17; none from the main view),
   then the words — so Search reads like a request typed there.
3. They are asked of the Search agent IN Search (`_askSearch`): "Searching…" and then the answer, with sound (D5), as
   for words typed there.

In Search itself `/search <words>` is simply a request of the words (`ClassifySearchTopicMessage`); a bare `/search` is
the jump. Not done, with the reason answered where the command was typed and nothing deleted: with no Search topic yet
(the first connect is still making it, or it is being made again, §21.18), and for a `/search` older than the backlog
limit (D2, the Search topic's own rule: a search sent while Agentmaster was closed is answered, never run unasked).
An EDIT that turns a message into either command does nothing (an edit makes no message the newest). `/cc /search …`
still forces the command through to Claude Code.

**Why three spellings, and the menu.** A command in Telegram's "/" menu may hold only a–z, 0–9 and "_" (`setMyCommands`
refuses the whole list otherwise), so the menu lists `/search_tab` and `/search`; typed, `/search-tab` works the same. A
client makes a command LINK of `/search-tab` only up to the hyphen, so a tap on a printed `/search-tab` sends `/search`
— which is why a bare `/search` is the jump too, and why the bot's own texts print `/search_tab` (and `/search-tab` only
inside `<code>`, which is never a link). The relayed request's line writes "search", never "/search", for the same reason.

**Where they are read.** `_handleMessage` reads both FIRST, for a message in any thread, before a session topic's own
handling — which would note the command as the topic's newest post (`_noteTopicPosted`) and re-post its card. Both
names are also in `kAgentmasterCommands` (a session's topic never queues them for Claude Code) and
`kSearchTopicFleetCommands`; `_runSessionCommand` and `_runSearchCommand` carry the same branches as belts.

**Logs:** `[msg] /search-tab (thread N): the Search topic (thread M) is put first in the thread list`, `[msg] /search
(thread N): K chars sent to the Search topic (thread M)`, `… no Search topic yet`, `[msg] /search…: the command message N
could not be deleted (…)`; `[nav] remote telegram search-tab from thread N`, `[nav] remote telegram search-relay from
thread N chars=K` (`-> backlog`, `-> no search topic yet`), then the Search topic's own `[nav] remote telegram search
turn=…`.

**The code:** MessagingModels.h (`kSearchTabCommands`, `IsSearchTabCommand`, `kSearchCommand`, `SearchCommandWords`,
`BuildRelayedSearchLineHtml`, the two command tables, `ClassifySearchTopicMessage`'s `/search <words>` request);
Messaging.Inbound.cpp (`_handleMessage`, `_jumpToSearchTopic`, `_relaySearchRequest`, `_deleteCommandMessage`, the belts,
both help texts, the main view's answer); Messaging.cpp (the "/" menu); Messaging.h (the declarations).

**Tests** (`TestMessagingSearch`, `tests_messaging_search.cpp`): both spellings of the jump in any case, with a bot
suffix and words after it, and what is NOT the jump (`/search`, a third spelling, plain words, `/cc`); a session's topic
reading all three as Agentmaster's; `/search`'s words (every line, trimmed, "" bare) and what is not `/search` (the
jump, a longer word, plain words, `/cc`); every name in both command tables; the Search topic's own reading (the jump
and a bare `/search` are fleet commands, `/search <words>` a request of the words); the relayed line (You, the clock,
where it was asked, the topic it came from, the words escaped, no "/search" in it; the main-view form).

**Check after the build:**
1. In a session's topic, `/search-tab`: the message disappears, a line appears in Search, and Search is first in the
   thread list (Android: also "Continue last thread ›" in the "All" view); the topic's card is not re-posted.
2. `/search_tab` from the "/" menu, and `/search-tab` typed in the main view and in Search: the same.
3. In a session's topic, `/search the tab drag crash`: the message disappears; Search shows "👤 You · … · 🔎 search, from
   a topic", the topic's title (a link back), the words, "Searching…" and the answer with sound.
4. In Search, `/search the tab drag crash`: the message stays, "Searching…", the answer — like plain words.

### 21.20 Every shown session reaches the phone, and the Search topic's index is the app's (2026-10-18; NOT BUILT yet)

> The user's rule of 2026-10-18, after "find proxmox related sess" answered one session "so far" and "are you sure?" then
> found about 140: "Search is not stable, it does not yield full results ... Searches must never miss." The search itself
> (the shared index, every session by default, the Search Procedure, the prompt eval) is SESSIONS.md §9.15; this section
> is what changed in the topic.

**The answer's rest, one line each.** The answer still carries at most `kSearchAnswerMaxRows` (10) cards with their pick
buttons. The shown sessions past them used to end in "(94 more not listed: ask to narrow it down)", so a broad request
reached the phone as ten sessions. Now the answer says "(94 more below, one line each.)" and the rest follows as silent
messages (`BuildSearchMoreLinesHtml`, `_postSearchResults`): one line per session — its number, the pick-state glyph,
the tab's color square, the title (on one line, 80 characters; §21.13.6), the folder's leaf and the day — packed into as few
messages as fit 3,500 characters each (`kSearchMoreLinesPackChars`; Telegram's limit is 4,096). The lines are plain HTML
with no title token and no button (a rich message of a hundred chips would be refused): the user names a number in a
reply ("resume 37"), which the conversation knows. Only the answer itself rings (D5).

**The index.** The topic's conversation (`telegram-search`) and the Sessions page's read ONE session index
(`SharedSessionCatalogKeeper`), built for every session when the bot starts (`Bridge`'s constructor) and never freed:
`Park` ends only the idle `claude.exe`. A tool call waits up to 90 s for an index that is complete, fresh and carries
the session store; over an index still being read it searches nothing and the model calls again — so "still being
indexed, try again shortly" answers (SESSIONS.md §9.13) cannot happen any more.

**Tests** (`TestMessagingSearch`): the answer's "N more below, one line each" (and nothing for none); the lines' escaping,
the color square, a short id for an untitled session, 120 sessions packed under the limit with every number once, and no
message for no rows.

**Check after the build:** "find proxmox related sessions" in the Search topic: the answer with 10 cards and "(N more
below, one line each.)", then the lines, silent, every number once; "resume 37" opens the 37th.

### 21.21 Known bugs, not fixed (found 2026-10-18)

> 2026-11-10: the lost sends (a 502 or no answer drops an item; a restart empties the queue) and the deleted topic whose card is posted again every minute are answered by a design, [MESSAGING_OUTBOX.md](MESSAGING_OUTBOX.md) (a durable JSONL journal), implemented the same day in §21.50 (NOT BUILT).

Each was read in the code at a8d57066b; the ones marked "seen" also show in a log or a file. None is fixed yet.

- **An aborted creation leaves its new thread**, against the user's rule of 2026-10-18 ("QA the entire creation of a new
  session process … If the creation process aborts in any way, the new topic needs to be deleted"). No abort path deletes
  the thread today (§21.17.4): ✖ Cancel deletes only the picker, a picker nobody uses is forgotten after a day, the
  3-minute bind timeout tells the thread and frees it, and a restart forgets the pickers and binds (they live in memory
  only); each leaves the thread in the chat. *(§21.23, NOT BUILT yet: a launch the PC REFUSES is no abort any more — the
  thread goes back to a new folder picker at once, with its messages and the reason; every path above still leaves the
  thread.)* *(Fixed by §21.25, NOT BUILT yet: ✖ Cancel at any step of the wizard and a wizard nobody touched for a day
  DELETE the thread — what it held is copied into the main view first; a new thread whose only message was a /search command
  is deleted once the command left it; the wizards and launches are persisted in `state.json`, so a restart resumes them;
  the 3-minute timeout puts the thread back into its wizard.)*
- **A remote fork or new session settles on its SOURCE** (seen on dev: a topic's `/forksession` on 2026-10-16 23:41 —
  `launch Forking c1ce0dbe`, then `revive done c1ce0dbe` 1.3 s later and `c1ce0dbe idle -> waiting`, while the fork
  `de0d4a0a`'s new topic read "leaves the list in 10 min"; and `… launch Opening a new session 91d8d3d1 …` → `revive done
  91d8d3d1` 0.1 s later, 2026-10-18 12:45). `_sweepRevives` counts a revive that names a session as done once THAT session
  is live, and for a fork also "the source itself when the fork degraded to a resume". A topic's `/forksession` and
  `/newsession` name the topic's own session (`req.sessionId`), which is live, and 🔎 Search's ⑂ Fork names the picked
  session, live when it is an idle tab or has a topic: the revive then settles on the source at the next tick. The source
  is held in Waiting for you and marked unread when it was Idle or Done, the reply "Opened …" names the source, and the new
  tab gets no hold — it keeps a topic only through the idle grace unless it is used. A fork of a CLOSED session settles
  right (by the fork's `forkParentId`). *(Fixed by §21.23, NOT BUILT yet: the window answers which session it opened, and
  the revive settles on exactly that one.)*
- **A new thread's held messages replay as topic COMMANDS, and a command's model is any text** (seen on dev, 2026-10-18: new
  thread 32197 held one 37-character message at 12:37:57; the folder pick handed it to session 91d8d3d1 at 12:45:45.3,
  where it ran as `/newsession` at 12:45:45.9 — the request above — and `[spawn] 41db7b17 "BetterClipboard"
  cwd=K:\source\BetterClipboard model=K:/source/BetterClipboard` followed at 12:45:46.9; that session's launch snapshot
  keeps the model). The
  bind sends the held messages through `_handleTopicMessage(…, held = true)` (§21.17.4), so a `/newsession <folder>` typed
  before the folder pick runs as the new topic's own `/newsession`: a SECOND session, in the picked folder, with the typed
  folder as its MODEL. The topic's `/newsession [model]` / `/forksession [model]` and Search's `/newsession <folder> [model]`
  take whatever follows as the model. `BuildClaudeCommandline` quotes it only when it holds a space and never escapes it, and
  `BuildPwshHostedCommandline` puts that line into the PowerShell script that starts claude as it is (`& <line>`), so a `;`
  or a `$(…)` in it would run. The session's launch snapshot (`launchArgs`) keeps the model for its life: a Reactivate, a
  Restart, a resume and a fork start claude with it again. *(§21.25: the new-thread wizard's typed model id is checked before
  it can reach a launch — letters, digits and `- _ . : / [ ]`, one word, a letter or digit first (`ParseNewThreadModelId`);
  the topic's `/newsession` / `/forksession` and Search's `/newsession` still take any text, and a held command still
  replays.)*
- **A launch the window cannot make is never reported.** `RequestLaunchInWindow` (Engine.cpp) answers true as soon as a
  window has a launch sink, and the sink answers nothing. A Resume, a Fork or a new session asked from Telegram that never
  comes up is dropped after 3 minutes WITHOUT a word (`_sweepRevives`); a new thread's bind tells its thread after 3 minutes
  (§21.17.4). *(Fixed by §21.23, NOT BUILT yet: the launch is ANSWERED — a refusal is told at once with its reason and shows
  no dialog on the PC, and a timeout is never silent.)*
- **A session's topic the user deletes is never made again** (against §5.2 and §10.5). No send reads Telegram's "message
  thread not found" for a session's topic: the record stays, every post into the thread fails, and the card is posted again
  every 60 s (`kCardRepostAfterFailureMs`) until the session goes idle past its grace or closes and the sync deletes the
  record. (The 🔎 Search topic: §5.1.)
- **A new thread renamed before its folder is picked loses the rename.** The picker says "rename this thread to change it",
  but `_handleMessage` reads a `forum_topic_edited` only for a thread that has a session. The bind names the session from the
  thread's FIRST name (`topicName`; the folder's name when Telegram made the thread's name up) and renames the thread to it.
  A rename after the bind renames the session (§21.17.4). *(Fixed by §21.25, NOT BUILT yet: a rename during the wizard is
  the coming session's title (`_onNewThreadRenamed`), and a rename while the launch runs renames the session at the bind.)*
- **A send that gets no answer is lost** (seen in production: 52 `transport failure` lines in `messaging.log`, all between
  18:56 and 18:59 on 2026-10-17, WinHTTP 12002 and 12007 — a DNS outage). The send loop retries only a 429 (§21.14.3); any
  other failure goes once to the item's callback. A final reply (`_postFinal`), a remark (`_postRemark`) and every other
  message sent without a callback are then gone; the card is posted again 60 s later and the start note is retried (§21.18).

### 21.22 The state is the topic's ICON; the name keeps the color square and the title (2026-10-18; NOT BUILT yet)

> The user's request (2026-10-18): "We have two color circles, the title has a status circle in icon, a status circle in
> topic title and a color square. remove the status circle in the title when we have status circle in topic icon."

> **Since §21.46 (2026-11-02):** Running is ✍️ and Waiting for you is 🔥, and the topics made with ⚡️ / 💬 are re-iconed
> quietly. A correction to the next paragraph: Telegram Desktop draws an icon-less topic's first LETTER (emoji skipped,
> `ExtractNonEmojiLetter`). The name's first character is what the phone and Web draw.

**Why the state showed twice.** Every topic so far was made with an `icon_color` and no icon of its own, and the Telegram
apps draw such a topic as a bubble in that color with the NAME'S FIRST CHARACTER inside (Telegram Android's current source:
`ForumUtilities.createTopicDrawable`, a `LetterDrawable` of the name's first character). Every name started with the state
glyph (§21.11, `🟡 🟦 title`), so the state stood in the icon and again at the start of the name — the user saw both.
Telegram cannot keep a character in the icon but out of the name: the default icon is made FROM the name. The icon has
to be set apart from the name.

**What changed.**
- **The state is the topic's icon**: `createForumTopic` and `editForumTopic` carry `icon_custom_emoji_id` (allowed in a
  private chat's topics; `editForumTopic` changes it at any time, unlike `icon_color`, which is fixed at creation).
  `StateTopicIcon` (MessagingModels.h, pure): Running ⚡️, Waiting for you 💬, Needs approval ❓, Error ‼️, Done (claude
  exited) 🏁, Idle ☕️.
- **No circles, measured.** `getForumTopicIconStickers` lists the icons a bot may set: 112 custom emoji, read 2026-10-18
  with both bots (the same list and the same ids). None is a colored circle; the circles are custom emoji only a Premium
  owner's bot may send (§21.15.1). The six were picked for distinct shapes, and none is a mark of the prompt line's status
  (✅ answered, ⏹ ended, §21.12.3), so Done never reads as "answered". The ids are in the code; a refused one falls back
  (below).
- **The name** is the color square and the title — `🟦 agent manager tab` (`TopicDisplayName(state, square, title, true)`);
  with no square (the "Remove colors" mode) the title alone. The creation color stays the tab's (Telegram shows it only
  if the icon is removed). The card, the directory and every title mention are unchanged.
- **A state change is an icon change**: the same one `editForumTopic`, under the same rules as before (§21.11.3: a state
  held 8 s, a topic at most every 30 s, within the call budget, before the history replay — §21.14.2). Telegram's "icon
  changed" notice is a `forum_topic_edited` service message like the rename's, and the bot deletes it the same way: two
  calls per change, as before. A title change still renames through the sync's plan, with the icon.
- **The form is recorded**: `TopicRecord::stateIcon` (persisted `stateIcon`; absent = false). A topic made before this build
  shows the glyph form and is renamed ONCE into the icon form, quietly (`PickNameRename(…, stateIcons)` → `form`: the rank of
  a quiet re-square, once the topic's state has held). A rename costs two calls and the budget is 18 calls a minute, so at
  most ~9 topics a minute: dev's 48 in about 6 minutes, production's ~413 in about 45, longer while live traffic runs; the
  history replay waits behind them, as behind every due rename.
- **If Telegram refuses an icon** (`TopicIconRefused`: a 400 whose description names the icon, the emoji or the document),
  the state icons go off for the rest of the run (`_stateIconRefused`; hooks.log `[msg] Telegram refused a topic icon
  (<Telegram's words>): the topic names show the state glyph again until the bot starts again`). Every name gets its glyph
  back (the form rule, the other way), a state icon a topic shows is removed (`icon_custom_emoji_id` ""), and a create is
  made again in the glyph form. The next start tries the icons again: one refused call per run while Telegram refuses.
- **The user's own edits.** A thread the user renames still reads its bare title (`StripTopicNameDecoration` strips an
  optional glyph and an optional square). An icon the user sets by hand is replaced at the session's next state change.
- **Logs**: `[msg] topic created <sid8> ⚡️ “🟦 title” (thread …)` and `[msg] topic renamed <sid8> → 💬 “🟦 title”` (the
  icon first, as Telegram shows it; nothing before the quote in the glyph form).

**Tests** (`TestMessaging`, the §21.22 block): six distinct icons with digit ids, and the ids read from Telegram; Done is no
mark of the prompt line; the icon form's name (square and title; the title alone without a square; the one-unit Idle glyph
dropped as cleanly as a pair; a long title cut within 128 with the square first; the glyph form equal to the §21.13 name);
`StripTopicNameDecoration` of an icon-form name; the refusal reader (the emoji, the icon, the document — not a 429, a
deleted thread, "not modified" or no words); the picker (a glyph-form topic is a quiet re-form, the glyph form wanted brings
icon topics back, an unsettled state waits, a state change goes first, nothing is due when every topic shows its state in
its icon); `stateIcon`'s round trip and an older file. The isolated m5 run (HEAD a8d57066b + this work; the two commits
since change only documents): 8,089 checks, only the 3 known TestTaskbarBadge failures. `cl /Zs` with the last Debug
build's recorded flags of Messaging.cpp, Messaging.Inbound.cpp, Engine.cpp, MessagingSearchBridge.cpp,
AgentManagerContent.Settings.cpp and TerminalPage.AgentEngine.cpp: clean; a negative control (a false `static_assert` on
`TopicStateIcon` appended to a copy of Messaging.cpp) failed with C2338, as it must.

**Check after the build** (each install, on the phone and in the desktop app):
1. After the start-up hold the existing topics change one by one (hooks.log `[msg] topic renamed <sid8> → 💬 “🟦 …”`): each
   topic's icon shows its state, its name no longer starts with a circle, and no "changed the title" line appears.
2. A session that starts a turn: its topic's icon turns ⚡️ about 8 s later, and 💬 after the turn; the name stays.
3. A new tab: its topic is created with its state icon and a name without a glyph.
4. hooks.log holds no `Telegram refused a topic icon` line; if it does, every name has its glyph back and the line says why.

### 21.23 A launch from the phone is ANSWERED: the bot hears what opened, or why nothing did (2026-10-18; NOT BUILT yet)

> The user's request (2026-10-18), the first finding of the QA of a new session's creation: "The bot never learns whether the
> launch worked. RequestLaunchInWindow returns "ok" as soon as a window exists (Engine.cpp:1983). If claude is missing or a
> preset is refused, a dialog pops up on the PC (TerminalPage.AgentSessions.cpp:138, :216), where nobody may be watching. On
> the phone, a new thread waits 3 minutes and then gives the wrong reason ("no window opened it"). The other paths hear
> nothing at all: their pending launch is dropped silently (Messaging.Inbound.cpp:2463)."

**What was wrong.** Every launch the bot asks for (a new thread's folder pick, §21.17.4; a topic's `/forksession` and
`/newsession`; 🔎 Search's `/newsession <folder>`, ▶ Resume and ⑂ Fork) went through `RequestLaunchInWindow`, which handed
the request to a window and answered true at once. The window's sink answered nothing. So:
- a refusal on the PC was shown as a DIALOG there — no native claude.exe (`_PromptClaudeMissing`), a preset that cannot start
  (`_PromptPresetLaunchError`) — and the phone heard nothing about it;
- a new thread waited for its 3-minute bind timeout and then said "no window opened it", whatever the cause;
- every other path waited for its revive's 3-minute timeout, which dropped the revive without a word.

**The answer** (`AgentMaster/RemoteLaunch.h`). A `RemoteLaunchOutcome`: the `result`, the `sessionId` the tab hosts, `fresh`
(a NEW conversation opened in place of the one asked for: a resume or a fork with no transcript to continue), the PC's own
words for a refusal (`detail`) and the answering `windowId`.

| Result | When | What the phone is told (`RemoteLaunchRefusalText`) |
|---|---|---|
| `Opened` | a new background tab hosts the session | (the usual "Opened …" line, below) |
| `AlreadyOpen` | a resume of a session that was open already | "… is open already" |
| `WindowClosed` | the window closed, or dropped the request unrun, before it acted | "The window that took the request closed before it opened the tab." |
| `ClaudeMissing` | no native claude.exe | "Claude Code (the native claude.exe) was not found on the PC. Install it there, or set its path in Settings → Claude binary." |
| `PresetRefused` | the launch's preset cannot start | the preset's own words + "Nothing was started: a preset session never falls back to your Claude login." |
| `NoFolder` | a resume or a fork whose folder is not known | "The session's working folder is not known." |
| `Failed` | the tab could not be made, an error | the PC's words ("The PC could not create the terminal tab.") or "The PC could not open it; its hooks.log says why." |

`RemoteLaunchReply` gets the answer EXACTLY ONCE for a request a window took, from any thread (the window's UI thread, or the
engine's when the window dropped the request), possibly before `RequestLaunchInWindow` returns.

**The engine** (`Engine.cpp`). `RequestLaunchInWindow(request, reply)` asks the most recently activated window first, then
the others in registration order. A window's sink returns true when it handed the request to its UI thread, false (or
throws) when it could not — a closing window's dispatcher refuses the work item — and the next window is asked. One
`LaunchAnswer` per attempt holds the reply: the first answer is delivered and any later one ignored; when the LAST copy of the
reply dies unanswered (the dispatcher dropped the work item), it answers `WindowClosed`; a refused attempt is disarmed, so a
refusal never also answers. A launch no window takes returns false and is never answered. hooks.log: `[remote-launch] window
<id> could not take the launch (its sink refused it)`. The `…In(Engine&, …)` forms are the test seam (like the window tools'
answered fan-out, SESSIONS.md §9.14).

**The window** (`TerminalPage.AgentEngine.cpp`, `TerminalPage.AgentMessaging.cpp`, `TerminalPage.AgentSessions.cpp`). The
sink's work item calls `_RemoteLaunch`, which now RETURNS the answer (`noexcept`), and hands it to the reply; a page gone by
the time the item runs answers `WindowClosed`. `_RemoteLaunch` sets `_remoteLaunchInFlight` around its one synchronous
launch (beside the background latch), and while it is set the seams RECORD a refusal instead of showing it
(`_NoteRemoteLaunchRefusal`, the first refusal kept): the two prompts return before their dialog, and `_LaunchClaudeSession`'s
silent refusals (the claude.exe backstop, the restore dedup, a null pane, a window still starting) say why. A launch started
at the PC is unchanged: the latch is not set, the dialogs show. `_SpawnClaudeSession` returns the new session's id.
hooks.log: `[remote-launch] refused (<result>): <words> — no dialog on the PC; the reason goes back to the phone`, and the nav
pair `[nav] remote launch …` → `[nav] remote launch done <result> new=<sid8>`.

**The bot** (`Messaging.h`, `Messaging.cpp`, `Messaging.Inbound.cpp`).
- **The hook**: `ServiceHooks::launchAnswered` (the engine's `RequestLaunchInWindow`); the service builds its plain `launch`
  on top of it for the code that only asks whether launching is available. Its own launches go through `_askLaunch(req, token)`.
- **The token**: every launch gets one (`_launchTokenSeq`), and its revive or bind is recorded under it BEFORE the request goes
  out — the answer may come back from another thread at once. `_onLaunchAnswered` only queues the answer behind its own leaf
  lock and wakes the tick; `_settleLaunchAnswers`, at the top of every tick, applies the answers.
- **A new thread** (§21.17.4): the window opened the tab → the bind is marked answered and the tick binds it when the session is
  live (unchanged). Refused → the bind leaves at once, the thread gets a NEW folder picker with every message the bind held,
  under "⚠ The new session did not start. <the reason> / Pick a folder below to try again, or cancel." The creation is not
  over: a new pick starts it again. A typed folder's "Opening a new session in …" is now posted BEFORE the launch, so a refusal
  can never land above it; one launch per thread at a time. The 3-minute timeout is left only for a PC that never answered
  ("The new session did not start: the PC did not answer within 3 minutes (its window may be busy).") or a tab whose session
  never came up ("The tab opened on the PC, but the new session did not come up within 3 minutes."), and it keeps the held
  messages in the thread's picker record for the next pick (they were dropped before).
- **A revive** (`_requestLaunch`): the answer names the session the window opened (`Revive::openedId`), and `_sweepRevives`
  settles on exactly that one — never on a session found by a guess. This also ends §21.21's "a remote fork or new session
  settles on its SOURCE": a fork's revive and a `/newsession` typed in a live session's topic matched the live source at the
  next tick. The "Opened …" line says how it opened: "Opened <title> — its topic is coming up." · "<title> is open already,
  with its own topic." (or "— its topic is coming up.") · "Opened <title> as a NEW session in the folder (there was no
  transcript to continue) — its topic is coming up." A refusal: "⚠ The fork of “X” did not open. <the reason>" — posted only
  after `_requestLaunch` has queued its own "Forking into a tab…" line (`Revive::announced`; 5 s at most), so the two never
  swap places. After 3 minutes (`kRemoteLaunchTimeoutMs`, `_expireRevives`, once per tick) a revive is never dropped
  silently: "The PC did not answer within 3 minutes: the fork of “X” may still open — its topic appears if it does.", or "The
  fork of “X” opened on the PC, but its session did not come up within 3 minutes."
- Logs: `[msg] launch token=<n>: the window opened|had <sid8> …` / `: the window refused …` / `… given up after 3 min …`,
  `[msg] new thread <id>: the window refused session … back to its folder picker with N held message(s)`, `[nav] remote
  telegram launch … token=<n>`.

**Not changed, still open.**
- §21.21's first bug (the user's rule: an aborted creation deletes its new thread): Cancel, a forgotten picker, the timeout
  and a restart still leave the thread. A REFUSED launch is not an abort here: the thread goes back to its picker, and the user
  picks again or cancels.
- The answers, the revives and the binds live in memory: a restart of the bot (or the app) forgets them, and an answer that
  comes after its revive or bind gave up is only logged (`… after its request was given up: no line in the chat`).
- The other window-hosted actions are still unanswered: a `sessionAction "start"` (Reactivate, a queued remote prompt that
  starts a dormant tab) reports no refusal.
- A host that sets only the old `launch` (none in the app) gets the launches without answers; its revives then settle never
  and expire with the "did not answer" line.

**Tests.** `tests_tabtools.cpp` → `TestRemoteLaunchAnswers` (39 checks, inside `TestTabTools`): the outcome rules (a default
answer is a failure; Opened / AlreadyOpen are the successes; one stable log word per result), the phone's reasons (the PC's
words trimmed and ended with a period, the preset rule's tail, the hooks.log pointer), `RemoteLaunchSubject` (a one-line
title, the short id, a folder's last name, a drive root), and the engine's answered routing on a local Engine — no window →
false and no answer; an inline answer; a late answer given twice, delivered once; a request dropped unanswered → WindowClosed
from the engine; the last-activated window first, a refusing and a throwing sink skipped; every sink refusing → false and no
answer even when a refusing sink's copy of the reply dies later; a throwing requester contained; an empty reply. The service
half (`_settleLaunchAnswers`, `_expireRevives`, the new-thread picker's return) has no test, like the rest of the service.

**Checked** (2026-10-18, HEAD 3f84678f2 + this change only, in scratch folders; the shared tree held another session's
unfinished work): the m5 suite 8,163 checks, the three known `TestTaskbarBadge` failures only (a first run also failed the
scheduler's timing test "woken tab: the queue resumes by itself…", which passed in the next run and in HEAD's own run);
`cl /Zs` with the app's flags on a shadow tree of this change — `Engine.cpp`, `Messaging.cpp`, `Messaging.Inbound.cpp`,
`MessagingSearchBridge.cpp`, `TerminalPage.cpp`, `TerminalPage.AgentEngine.cpp`, `TerminalPage.AgentMessaging.cpp`,
`TerminalPage.AgentSessions.cpp`, `TerminalPage.AgentSidePanel.cpp`, `TerminalPage.AgentSessionsPage.cpp`,
`TerminalPage.AgentSessionsPageActions.cpp` all pass (a negative control fails as it must). NOT BUILT; nothing tried live.
⚠ `TerminalPage.h` and the messaging service gained data members: the next dev build must purge (the build-install skill's
§5.8).

**Check after the build** (dev, with the bot):
1. Rename `claude.exe` away (or set Settings → Claude binary to a missing file), then open a new thread and pick a folder: the
   thread says "⚠ The new session did not start. Claude Code (the native claude.exe) was not found on the PC. …" within a
   couple of seconds, a new picker follows with the messages it held, and NO dialog appears on the PC (hooks.log
   `[remote-launch] refused (claude-missing)`). Put claude.exe back and pick again: the session starts and binds.
2. In a live session's topic, `/forksession`: "Forking into a tab…", then "Opened <the FORK's title> — its topic is coming
   up." — the fork, not the source (hooks.log `[msg] launch token=… the window opened <fork>`, then `revive done <fork>`).
3. 🔎 Search ▶ Resume of a closed session: "Opened …"; of a session with no transcript on disk: "… as a NEW session …".
4. 🔎 Search ▶ Resume of a session whose tab is open in a window: "<title> is open already …", and no second tab opens.

### 21.24 The card's buttons on two pages, and the screen as a picture (2026-10-18; 58b3bdfce + 2ff2d2b82 in production 0.6.8.22 and dev 0.0.1.30 since 2026-10-19; 991a00486 in production since 0.6.8.23 and dev since 0.0.1.31)

> The user's request (2026-10-18): "The buttons in a topic's bottom pinned status message (with title and status which keeps
> getting updated), we need to refactor the buttons a bit. — Have a button "<cog>Session" that then changes the buttons of the
> bottom pinned status message to have all the current buttons. — Add a Screen Text (which is current) and Screen Image which
> takes renders the text into TUI like AM/WT renders. — Add "<fork>Fork" and "<new>New Session" and "<reload>Restart Session"
> and in-case of error "<wrench>Resume Session"."

**The two pages** (`MessagingModels.h`: `CardPage`, `CardButtonFacts` / `CardButtonFactsFor`, `BuildCardButtonRows`; the
service's `_cardMarkupFor`). Two buttons a row at most, so a phone shows every label whole:

| Page | Rows |
|---|---|
| **Main** (every card's default) | [⚙️ Session], and beside it [🔄 Restart Session] for a session in Error or one whose claude exited, or [▶ Reactivate] for a parked tab (nothing beside it for a running, waiting or idle session) |
| **Session** (after ⚙️ Session) | [⑂ Fork] [🆕 New Session] · [🔄 Restart Session], with [🔧 Resume Session] beside it in Error · [⏸ Pause runner / ▶ Runner auto] [📋 Queue] · [📌 Pin / Unpin] [📄 Transcript] · [🖥 Screen Text] [🖼 Screen Image] · [◀ Back] |

> The user's follow-up (2026-10-18), on the first layout, which had [⑂ Fork] [🆕 New Session] on Main: "[⑂ Fork] · [🆕 New
> Session] should be after ⚙️ Session" — read as: on the page ⚙️ Session opens, so they moved there, as its first row.
> 🔄 Restart Session stays on Main beside ⚙️ Session.
>
> The user's second follow-up (2026-10-19): "Restart Session and Resume Session must be inside [⚙️ Session]. Show
> [🔄 Restart Session] outside only when the session is in error or done statuses." So both moved to the Session page
> (Restart always there, Resume beside it in Error), and Main shows Restart only in Error and after an exit (Done).
> ▶ Reactivate, which the rule does not name, keeps its place on Main for a parked tab only: in Error or after an exit it is
> the same restart as 🔄 Restart Session, which Main then shows.

A button's data stays `c:<verb>:<session id>`, with no token: the verb acts on the session's state when it is tapped (M5 is
about answers and queue items). New verbs: `panel` (⚙️ Session), `main` (◀ Back), `fork`, `newsession`, `restart`, `resume`,
`screenimg`; the longest (`c:newsession:`, `c:reactivate:`, `c:transcript:`) with a 36-character id is 49 bytes of the 64.
The old verbs stay understood, so a card posted before this build keeps working until its next edit gives it the new keyboard.

**What each button does.**
- **⚙️ Session / ◀ Back** flip the keyboard of the message they sit on; nothing is posted. On the topic's sticky card the page
  is remembered (`CardState::page`, in memory): the next edit and re-post keep it, and the edit goes at an answer's priority
  (`SendPriority::Final`, the `tapped` flag of `_refreshCard`), so the keyboard flips at once behind a busy outbox. A card that
  starts to RING (the session exited, errs or needs approval — a state change, so once per episode) goes back to Main, where
  the state's own action is; a page opened after that is kept. On a copy of the card (a `/status` reply) only that message's
  buttons change (`editMessageReplyMarkup`). After a restart every card shows Main.
- **⑂ Fork / 🆕 New Session** (the Session page's first row) are the topic's `/forksession` and `/newsession` with no
  model, through the very same code (`_launchFromCard` → `_runSessionCommand`): the thread gets the commands' own lines
  ("Forking into a tab…", then "Opened <the fork's title> — its topic is coming up.", §21.23), and the toast only says it
  was asked ("⑂ Forking it into a new tab…", "🆕 Opening a new session in its folder…").
- **🔄 Restart Session** (on the Session page always; on Main for a session in Error or one whose claude exited) is
  `/restartsession` (`_restartFromCard`): a session at rest is restarted at once — the same conversation resumes in its tab,
  toast "🔄 Restarting it — the same conversation resumes in its tab." While a turn RUNS, the command's question with its
  [Restart now] [Cancel] goes into the thread (the turn would be cut off) and the toast points at it. A PARKED tab (its claude
  never started: restored, deactivated) is started in place, as ▶ Reactivate does, with Reactivate's toast: the window's own
  restart refuses a connection that never started (`_restartPaneConnection`'s guard — an AV otherwise), so before this a
  restart there did nothing, also the typed `/restartsession`, which answered "Restarting the session." (fixed the same way).
  A closed session's toast says so.
- **🔧 Resume Session** (the Session page, a session in Error) is ▶ Reactivate under the user's name (`_reactivate`: a parked
  tab is started in place, a claude that is up is restarted); its outcome is the toast.
- **The card's line** names the button Main shows: "🔄 Restart Session restarts it (the same conversation goes on)" in Error,
  or "… starts it in its tab (a cut-off turn goes on by itself)" for a parked tab in Error; "⏹ claude exited — 🔄 Restart
  Session starts it again (the same conversation)" after an exit; a parked tab keeps "💤 not running — a message here or
  ▶ Reactivate resumes it". `BuildCardText` reads Error FIRST, so a tab restored after a crash with its turn cut off names
  the action it needs, not a bare "not running".
- **🖥 Screen Text** is the old 🖥 Screen (`/screen`, the visible text) under the user's name.
- **🖼 Screen Image** (also `/screenimage`, in the "/" menu and the help) sends the terminal's screen as a PICTURE: toast
  "🖼 Drawing the screen…", then the photo in the topic.

**The screen as a picture.**
1. **The read** (the hosting window, on its UI thread): `sessionAction "screen-snapshot"` →
   `TerminalPage::_ReadScreenSnapshotForSession` → `TermControl::ReadScreenSnapshot` → `ControlCore::ReadScreenSnapshot`
   (new in `ControlCore.idl` and `TermControl.idl`, beside `ReadPendingInputDraft`). Under the terminal's read lock it walks
   the ACTIVE buffer's mutable viewport — the live screen, main or alternate (Claude Code's fullscreen renderer lives in the
   alternate one), never a view the user scrolled back to — and takes each cell's glyph, its width (a wide glyph covers two
   columns), its colors as `RenderSettings::GetAttributeColors` resolves them for the renderer (the color table,
   bright-for-intense, faint, reverse video, invisible text, a reversed screen), bold by the renderer's IntenseIsBold rule,
   italic, underline and strikethrough; plus the screen's default colors and the control's font family. A dormant tab, a tab
   in another window or an uninitialized control answers "" and the thread is told the screen could not be read.
2. **The format** (`AgentMaster/ScreenSnapshot.h`, pure): a header `AMSS1 <cols> <rows> <fg> <bg> <font>`, a style table,
   then one line per row of `<style>,<width>,<length>:<text>` cells, trailing blank cells left out. Bounded (1,000 × 500
   cells, 64 code units a cell, 8 M characters); the reader refuses anything malformed rather than guess.
3. **The drawing** (`AgentMaster/ScreenImage.{h,cpp}`, on a worker thread of its own, never a UI thread): Direct2D on a WIC
   bitmap, DirectWrite for the text, a PNG through WIC. The grid is whole pixels: the cell width is the image budget
   (2,400 px) over the columns, 8–16 px; the font is sized so its advance is exactly one cell; the cell height is the font's
   line height; 16 px of padding in the screen's background. Each row paints its backgrounds as merged runs, then every
   glyph at its cell (grayscale antialiasing; color emoji), box-drawing and block characters (U+2500–U+259F) STRETCHED to fill
   the cell so frames join like the terminal's own glyphs, then underline and strikethrough. The font is the snapshot's family
   when the system has it, else Cascadia Mono, Cascadia Code, Consolas, Lucida Console, Courier New. Measured (2026-10-18, a
   scratch benchmark on the owner's PC; optimized and Debug builds alike, the first call of a process the slowest): a 200 × 60
   screen → 2,232 × 1,352 px, ~0.5 MB of PNG, 88–137 ms; 300 × 80 → 2,432 × 1,312 px, 113–183 ms. The snapshot's text round
   trip took 0.3–0.6 ms optimized (6–25 ms in a Debug build).
4. **The send**: `sendPhoto` (multipart, the field `photo`, `image/png`; `TelegramApi::SendPhoto`, which shares `_upload` with
   `SendDocument`), silent, at the answers' priority, captioned "🖼 <title> · <clock> · <cols>×<rows>", the file
   `screen-<title>.png`. Telegram refuses a photo past its limits (10 MB; width + height at most 10,000 px; one side at most
   20 × the other — a very wide terminal can pass them): a 400 that is not a deleted topic sends the same bytes again as a
   document (`_sendPhoto`'s fallback; a transport failure or a 429 stays the send loop's, so a picture is never sent twice).
- **Bounds:** at most 2 pictures drawn at once (`kScreenImageMaxRenders`; past it the thread is told to ask again); a second
  request for one session within 3 s asks nothing new (`kScreenImageTapGapMs`: a double tap must not draw and send two photos
  on the chat's budget); a session with no tab is refused at once.
- **Logs:** `[msg] screen picture of <sid8>: <w>x<h> px, <n> KB, <font>, drawn in <t> ms` (or why it failed, or the
  photo-refused fallback), `[nav] remote telegram /screenimage <sid8> -> ok|repeated|refused:no-tab`, `[nav] remote telegram
  card-page <sid8> session|main`, `[nav] remote telegram restart (card) <sid8> -> …`.

**Not changed, still open.**
- Like the text `/screen` sends, the picture is NOT redacted: the §9.6 redactor is not built. When it is, it must run over the
  snapshot's rows before the drawing — a picture cannot be redacted afterwards.
- The page lives in memory: after a restart every card shows Main, and a `/status` copy's page is not remembered at all.
- ⑂ Fork and 🆕 New Session take no model (the typed `/forksession <model>` does).
- The picture keeps the terminal's colors and font family, not its pixel size, background image or acrylic; a cell holding
  several code points (a combining mark, an emoji with a modifier) is drawn as one string in its cell.

**Tests.** `tests_messaging_card.cpp` → `TestMessagingCard` (the m5 suite): both pages' rows and labels per state (Error
first, Reactivate, neither); every callback's data within 64 bytes and every row at two buttons; the card text's Error line
(parked and started); the snapshot's round trip (wide glyphs, a surrogate pair, a combining mark, separators inside a cell,
trailing blanks) and its refusals (a bad header, a bad style, a cell past the width, a truncated row, sizes out of range); the
grid arithmetic and the stretched set; and a REAL drawing decoded back through WIC — its size, the padding and the trailing
blanks in the background, a red cell's corner, a green blank cell, ink inside a glyph's cell, a blue full block filling its
cell, a box rule joining across columns; an unknown font falls back; an empty snapshot is refused. `tests_messaging.cpp`'s
Error-line check follows the new wording.

**Checked** (2026-10-18, HEAD 2b49cd4fe + this change only, in scratch folders; the shared tree held another session's
work, committed meanwhile): the m5 suite 8,278 checks, the three known `TestTaskbarBadge` failures only (on earlier bases
three first runs each also failed one scheduler timing check, a different one every time, which passed in every rerun);
`cl /Zs` with the app's flags on a shadow tree of this change — `Messaging.cpp`, `Messaging.Inbound.cpp`,
`TelegramApi.cpp`, `ScreenImage.cpp` (with `TelegramApi.cpp`'s command line) and the live `ControlCore.cpp` pass;
`TerminalPage.AgentMessaging.cpp` and `TermControl.cpp` fail only on `ReadScreenSnapshot` missing from the generated
projection, which the build regenerates from the changed `.idl` files; negative controls fail as they must. The picture was
looked at: a Claude Code–like screen drawn by the scratch benchmark (colors, bold, italic, underline, strikethrough, color
emoji, wide CJK, blocks, rules joined). NOT BUILT then; nothing tried live.
⚠ `ControlCore.idl` and `TermControl.idl` changed, and the messaging service gained data members: the next build must purge
(the build-install skill's §5.8).

**Built** (checked 2026-10-19): the purged builds of 9ad5432f0 that another session swapped in on 2026-10-19 — production
0.6.8.22 (`Q:\agentmaster-layouts\Release-B`) and dev 0.0.1.30 (`Q:\agentmaster-layouts\Debug`) — hold 58b3bdfce and
2ff2d2b82 (git ancestry; a UTF-16LE probe of both installed `TerminalApp.dll` files finds `screen-snapshot`, `screenimg` and
` Screen Image`). So both installs show the first two layouts: Main [⚙️ Session] [🔄 Restart Session] led by the state row,
Fork and New Session on the Session page. The rule of 2026-10-19 (991a00486: Restart and Resume on the Session page, Restart
on Main only in Error / Done, Restart starting a parked tab) is in no build yet; it changes no `.idl`. Nothing was checked
from the phone.

**Check after the build** (dev, with the bot):
1. A running or waiting session's card shows [⚙️ Session] alone; ⚙️ Session flips it at once to the Session page, whose first
   rows are [⑂ Fork] [🆕 New Session] and [🔄 Restart Session], and ◀ Back flips it back; a new message in the topic (the card
   re-posted below it) keeps the page.
2. 🖼 Screen Image on a live session: "🖼 Drawing the screen…", then a photo of the screen in its colors (hooks.log `[msg]
   screen picture of …`); on a parked tab: "The screen could not be read …". `/screenimage` typed: the same.
3. ⑂ Fork: "Forking into a tab…", then "Opened <the fork's title> — its topic is coming up."; 🆕 New Session likewise, in the
   session's folder.
4. 🔄 Restart Session at rest: the toast, and the session resumes in its tab; while a turn runs: the question with
   [Restart now] [Cancel]; on a parked tab: "▶ Resuming it in its tab …" and its claude starts (hooks.log `[nav] remote
   telegram restart (card) <sid8> -> start (parked)`, no `[restart] skipped` line).
5. A session in Error (a cut-off turn) and one whose claude exited: Main shows [⚙️ Session] [🔄 Restart Session] and the line
   names it; the Session page of the one in Error shows [🔄 Restart Session] [🔧 Resume Session]; each tap resumes it.
6. A parked tab: Main shows [⚙️ Session] [▶ Reactivate]; `/restartsession` typed in its topic starts it too.

### 21.25 A new thread's WIZARD: create a missing folder, pick a model, pick a window — and an aborted creation deletes the thread (2026-10-18; NOT BUILT yet)

> The user's request (2026-10-18), after the QA of a new session's creation: "If path picker was set manual path and it does
> not exist (checking case-insensitively as we on win) then we will ask user to confirm creation or back to pick again. After
> path choosing, add model chooser which shows basically same options like right-click menu context Fork/Resume Session->.
> This is an optional pick and skip == default. User can specify model manually like "claude-opus-5-5[1m]". After model
> picking, Allow window picking by number, each window has stats like number of tabs, last tab created, last 10 tab titles.
> Defaults to finding all tabs with same (inferred) working directory and picking the tab with newest tab with that
> (inferred) working directory. Make sure the lifecycle is complete and qa through tests." — and, from the QA before it: "If
> the creation process aborts in any way, the new topic needs to be deleted."

A thread the user opens no longer launches at its folder pick (§21.17.4). Its ONE picker message becomes a WIZARD that is
edited in place, one step at a time; the session starts when every step is answered. The pure half is
`AgentMaster/MessagingNewThreadWizard.h` (the steps, the decisions, the folder resolution over an injected file system, the
model and window choices, the views, the persisted records); the service half is the §21.17 section of
`Messaging.Inbound.cpp`.

#### 21.25.1 The steps

| Step | What it shows | What it takes |
|---|---|---|
| **Folder** | the §21.17 picker, now saying "Then a model (optional) and a window. ✖ Cancel deletes this thread." | a folder button, a pager, or a TYPED path |
| **Create folder** (a typed folder that does not exist) | "📁 *X* does not exist yet: `K:\a\b\X`" — what exists, what a Create makes ("2 new folders") | [📁 Create the folder] · [◀ Back to the folders] · [✖ Cancel] |
| **Model** (optional) | the chosen folder; "Default is the settings model, `opus`" (or Claude Code's own default); how to type an id | [✅ Default] [✏ Specify…] first (the PC menus' order), then the model last typed in a "Specify a model" prompt (↺) when the menu lacks it, the menu's models (🧠) and presets (🔌), then [◀ Back] [✖ Cancel]; or "/model &lt;id&gt;" typed |
| **Model id** (after ✏ Specify…) | "Send the model id as your next message — like `claude-opus-5-6[1m]`" | one word typed; [✅ Use Default] · [◀ Back to the list] · [✖ Cancel] |
| **Window** | per window: its number (and its name, when the user named it: §21.25.8), tab count, "used last", how many tabs work in the folder, its newest tab ("newest: “beta” · opened 2h ago"), its ten newest titles; "⭐ Default: window 1 — next to “beta”, the newest tab in proj" ("Research (window 1)" for a named window) | [⭐ Default — window N], one [🪟 N] per window ([🪟 N · Name] for a named one), [🔄 Refresh], [◀ Back], [✖ Cancel]; or the window's number typed (2, #2, w2, window 2), or its name |

Then the launch: "🚀 Opening a new session in **proj** · Opus · window 2, next to “beta”…" (a line in the thread, quoting the
message when the last choice was typed), the picker is deleted, and the bind of §21.17.4 makes the thread the session's
topic when the session is live.

From the model step on, a second message stands ABOVE the picker: the **➕ message** (§21.25.9, 2026-11-03, NOT BUILT). It
adds more folders to the session, each sent to Claude Code as `/add-dir` when the session starts, before the first prompt,
with `/add-dir`'s own three answers chosen here.

- **A typed choice re-posts the picker BELOW the user's message** (the user looks at the bottom of the thread); a button edits
  it in place. A typed folder path is a folder choice at EVERY step (the user changed their mind); "/model x" at the model
  step, one word at the model-id step, a window number at the window step; anything else is the user's message, HELD for the
  session as before (👀).
- **A button of an earlier step** (tapped before the edit reached the phone) answers "That button belongs to an earlier step"
  and changes nothing (`NewThreadStepTakes`). The buttons' data names a list and an index, never a path or a model id
  (`nt:cf`, `nt:bf`, `nt:md`, `nt:mo:<i>`, `nt:ms`, `nt:bm`, `nt:w:<i>`, `nt:wd`, `nt:wr`, beside §21.17's), and maps to the
  choices AS THE STEP SHOWED THEM (kept in the record), not to a menu that changed since.
- **A notice** (a folder that is gone, a refused creation, a launch that did not go through) heads the step until the user's
  next choice clears it — a render alone never clears it, since the picker's edits share one outbox key.

#### 21.25.2 The folder: checked case-insensitively, and created on request

- **A TYPED path** goes through `ResolveNewThreadFolder` — a walk down the path: each part looked up with `FindFirstFileExW`
  (a Windows lookup ignores case and reports the disk's spelling), and when a lookup misses, the parent LISTED and searched
  case-insensitively, because a folder WSL marked case-sensitive answers only its exact spelling. So `k:\SOURCE\agentmaster`
  IS `K:\source\Agentmaster` (and the session opens in that spelling), never a second folder that differs only in case; in a
  case-sensitive folder the exact spelling wins over a case variant. Every part is checked BEFORE any lookup
  (`NewThreadFolderNameIllegal`: `< > : " | ? *`, control characters, device names — `< > "` are wildcards to the lookup, which
  could find another entry), a ".." part is refused, a missing drive or share says so.
- **The first part that is not there and everything under it** is what a Create makes — each name checked for what Windows
  cannot make as written (a trailing dot or space, `NewThreadFolderNameProblem`), the whole path at most 240 characters (the
  tools a session runs are not all long-path aware).
- **The walk and the creation BLOCK on a slow folder** (an offline share holds a lookup for the network's timeout): each runs on
  a thread of its own, waited for with a bound (2 s for the walk, 5 s for the creation; `RunNewThreadFsWork`, at most 4 at once)
  — §21.17.4's rule for the poll thread, for work FolderProbe.h's yes / no cannot carry. A creation that outlives its wait goes
  on; a second Create finds what it made (an existing level counts as made).
- **A LIST pick** keeps §21.17.4's bounded probe. A list folder that is gone is never offered for creation: the lists are read
  again ("That folder is gone").

#### 21.25.3 The model: the right-click menu's list, or a typed id

- The choices are `LaunchMenuEntries(launchModels)` — the configured launch models, then every visible preset as `@id`, the
  list of the PC's launch dialogs (Fork session…, Open New Session Here…) — plus the model last committed in a "Specify a model" prompt
  (`LoadLastSpecifiedModel`, the PC prompt's pre-fill) first when the menu lacks it. The presets live in app-only code, so the
  app layer hands the service a source (`MessagingService::SetLaunchMenuSource`, set with the Search factory in
  `TerminalPage::_InitAgentmasterEngine`); the settings' `launchModels` and `model` reach the service with every `Apply`.
- **Skip = Default** ([✅ Default], or ✏ Specify… → [✅ Use Default]): no `--model`, as the PC's Default.
- **A typed id** is checked before it can reach a launch (`ParseNewThreadModelId`): letters, digits and `- _ . : / [ ]`, one
  word, a letter or a digit first, at most 120 characters — `claude-opus-5-5[1m]`, `sonnet[1m]`, `anthropic/claude-sonnet-5.5`,
  `qwen3:32b` pass; a space, a quote, `;`, `$`, a backtick, a leading `-` do not (the id goes into the PowerShell line that
  starts claude, §21.21). A listed model typed by its id is that choice (its name); `@id` names a listed preset. A typed id
  joins the "Specify a model" droplist and becomes its pre-fill (`RememberSpecifiedModel`), as on the PC.
- **No preset at all**: the step says where to add one ("Settings ⚙ → Presets → TEMPLATES"), as the PC menus offer "Add
  presets…".

#### 21.25.4 The window: by number, with each window's stats, defaulting next to the newest tab of the folder

- **The list** is the AI search's census (`CollectWindowCensus`, the windows in creation order — the numbers the AI search uses
  too), asked on a WORKER thread of its own (it waits up to 4 s for every window's UI thread; `ServiceHooks::windowCensus`),
  with the registry's facts per tab (`SnapshotLiveForCards`): where each session works and how new it is. "Looking at the open
  windows…" shows meanwhile; an answer of an older ask is dropped by its serial.
- **Newness** is the session's CREATION stamp, `SessionInfo::createdUnixMs` — NEW, persisted, set once at the launch seam of a new
  session or fork (Claude and Codex) and never moved — then the transcript's age (`convCreatedUnixMs`, for a session from before
  the stamp), then the MOST RECENT key, then the strip place.
- **A window's stats**: its tab count (shells included), its newest tab — the user's "last tab created" — with "opened … ago" when
  stamped, its ten newest titles (cut at 40 characters, on one line), how many of its tabs work in the folder, "used last".
  Twenty windows at most (the rest counted); the text shrinks each window's titles (10 → 6 → 3 → none) until the message fits.
- **The default** is the window holding the NEWEST tab working in the chosen folder over every window — a tab counts by its
  launch folder OR its inferred one — and the new tab opens RIGHT AFTER that tab. With no such tab: the window used last, else
  the first. `BuildNewThreadWindowPlan`.
- **One window**: the step is skipped (that window, after its folder tab). **None answered**: skipped too — the engine's choice.
- **The launch targets the window** (`RemoteLaunchRequest::windowId`): the engine offers it to THAT window only
  (`RequestLaunchInWindowIn`); a window that closed since the census takes nothing, and the wizard asks again — the tab never
  lands in a window the user did not pick. `RemoteLaunchRequest::afterSessionId`: `_RemoteLaunch` opens the tab at the anchor's
  strip index + 1 when that window hosts it, else at the end.

#### 21.25.5 The lifecycle

| Event | What happens |
|---|---|
| ✖ Cancel at any step | the thread is DELETED (`deleteForumTopic`, its queued items dropped first); what it held is copied into the main view in a silent line with an expandable quote (`BuildNewThreadAbortHtml`) — the messages go with the thread |
| Nothing chosen for a day (`kNewThreadPickerIdleMs`, every message or tap counts) | the same, from the tick (`_newThreadsTick`): "🗑 “X” was deleted — nothing was chosen in it for 24 hours." |
| A new thread whose only message is `/search` / `/search_tab` | deleted once the command left it for the Search topic (`_abortUntouchedNewThread`) — the creation never started |
| A new thread whose only message is a main-view command (`/help`, `/status`, `/idle`, …; §21.48) | answered in the main view, and the thread deleted the same way |
| `/newsession` in a new thread (§21.48) | the wizard shows itself (never held); a thread Telegram named after the command is renamed "🆕 New session" |
| The window REFUSES the launch (§21.23) | not an abort: the thread goes back into its wizard at the step that can fix it (`NewThreadStepAfterRefusal`: a refused preset → the model step, its choices read again; a failed tab or a closed window → the window step; the model step when the window step had been skipped), with its held messages and the reason |
| No window takes the launch (the chosen one closed, or none is open) | back to the window step ("That window is not open any more — pick another one"), or the model step when none was named |
| The session does not come up within 3 min | back into the wizard the same way, the picker posted again below the line |
| After a launch that did not go through | the window step SHOWS its list even with one window (or "No window answered — Refresh"): a refusal is never retried without a tap (`askWindow`); a new model choice is a fresh pass |
| The bot or the app restarts | every wizard and launch comes back from `state.json` (`MessagingState::newThreads`, written with the topics in one atomic save): a wizard where it stood, its picker's buttons still working; a launch waits for its session (its clock starts at the restore, and no launch times out while the windows still restore their tabs); a window step that waited for its census asks again once the start-up hold is over |
| A different bot (the token replaced) | the wizards and launches are cleared with the topics (the identity gate) |
| The user deletes the thread | Telegram tells a bot nothing; the next edit or post answers "thread not found" and the wizard is dropped (the day's abort finds it gone too) |
| The user deletes the picker | the next edit answers "message not found": a new picker is posted |
| The user renames the thread | during the wizard: the coming session's title (the folder step shows it); while the launch runs: the session is renamed to it at the bind (§21.21's rename bug) |

#### 21.25.6 The code

- `AgentMaster/MessagingNewThreadWizard.h` (NEW, pure): the steps (`NewThreadStep`), `ResolveNewThreadFolder` over `FolderFs` (+
  `SplitFolderPath`, `NewThreadFolderNameIllegal` / `NewThreadFolderNameProblem`), `BuildNewThreadModelChoices`,
  `ParseNewThreadModelId`, `NewThreadModelCommandArg`, `BuildNewThreadWindowPlan`, `ParseNewThreadWindowNumber`, the records
  `NewThreadWizard` / `NewThreadRecord` / `NewThreadBind` (moved out of MessagingService), the reducers
  (`ApplyNewThreadButton`, `ApplyNewThreadText`, `ApplyNewThreadFolderResolved`, `ApplyNewThreadFolderCreated`,
  `EnterNewThreadModelStep`, `ApplyNewThreadWindows`, `NewThreadStepAfterRefusal`, `ReturnNewThreadToStep`), `BuildNewThreadLaunchPlan`,
  `BuildNewThreadView`, `BuildNewThreadAbortHtml`, `NewThreadsToJson` / `NewThreadsFromJson`.
- `MessagingNewThread.h`: the wizard's button kinds and their data; the picker's line about the steps and Cancel.
- `Messaging.Inbound.cpp`: `_holdForNewThread` (the wizard reads a message first), `_showNewThreadPicker` (any step; a repost;
  "message / thread not found"), `_onNewThreadAction` → `_applyNewThreadOutcome` (the one dispatcher), `_checkNewThreadFolder`,
  `_createNewThreadFolder`, `_enterNewThreadModelStep`, `_collectNewThreadWindows` / `_applyNewThreadWindows`, `_launchNewThread`
  (it replaces `_startNewThreadSession`), `_abortNewThread` / `_abortUntouchedNewThread`, `_onNewThreadRenamed`;
  `_settleLaunchAnswers` puts a refused thread back into its wizard; `_jumpToSearchTopic` / `_relaySearchRequest` say whether the
  command left its thread.
- `Messaging.cpp`: the restore at `_start`, the save in `_saveStateIfDirty`, the bot change's reset, `SetLaunchMenuSource`,
  `Apply` (the launch models), `_adoptBoundThreads` (the start-up hold, the wizard on a timeout, the rename at the bind),
  `_newThreadsTick`. `MessagingModels.h`: `MessagingState::newThreads` (opaque). `Messaging.h`: `LaunchMenuInfo` /
  `LaunchMenuSource`, `ServiceHooks::windowCensus`.
- `RemoteLaunch.h`: `windowId`, `afterSessionId`. `Engine.cpp`: the named window's routing; the census hook. `SessionModels.h` /
  `Persistence.cpp`: `createdUnixMs`. `TerminalPage.AgentSessions.cpp`: the stamp (Claude and Codex).
  `TerminalPage.AgentMessaging.cpp`: the insert after the anchor. `TerminalPage.AgentEngine.cpp`: the launch-menu source.
- **Logs**: `[msg] new thread N: typed|picked folder X → exists|missing|…`, `created the folder X`, `K window(s) answered,
  default window D`, `opening session S in X model M in window W after A`, `no window took the launch …`, `aborted (why): the
  thread is deleted`, `the thread is gone …`, `renamed by the user`; `[nav] remote telegram new-thread N …` (typed a choice /
  button at the S step / created-folder / -> launch / cancelled / abandoned); `[remote-launch] window W was asked for by name
  and is not open`; `[nav] remote launch after S -> slot N`.

#### 21.25.7 Tests, and what was checked

**Tests.** `tests_messaging_newthread.cpp` → `TestMessagingNewThreadWizard` (run at the end of `TestMessagingNewThread`): the
buttons' data and their parse (valueless and valued kinds, malformed data); folder names (illegal characters, device names,
the length, trailing dots for a creation only) and paths (the split, a share, ".."); the case-insensitive resolution over a
fake file system — an existing folder in another case resolves to the disk's spelling, a missing one names what exists and
what a Create makes, a file in the way, a case-sensitive folder found through the listing, the exact spelling over a case
variant, no drive, no share, wildcards, device names, a name Windows cannot make, the path cap; the model choices (the order,
twins, the last typed model, the cap), typed ids and `/model`; the window plan (stats, newness, the folder by launch or
inferred folder, the default and its tie-breaks, no folder tab, twenty windows, cut titles) and typed numbers; whole lifecycles
through the reducers — a list pick, a preset and the default window to the launch plan; a refusal coming back and never
retried by itself; "create it?" with a refused and a made creation, Back, a list pick that is gone, a folder that did not
answer, a notice kept by a page label and cleared by the next choice; typed choices (ids, `/model`, presets, a window number,
a folder at a later step, words held); Cancel at every step and the stale guard; the window step's text within its budget;
the persisted records (a full round trip, a bind's token and clock, malformed entries, through the state file, no key without
wizards); the abort line; `createdUnixMs` in `sessions.json`. `tests_tabtools.cpp` → `TestRemoteLaunchAnswers`: a request that
NAMES its window goes to that window only (with its anchor session), a named window that is not open answers false with no
other window asked, no name keeps the old order.

**Checked** (2026-10-18, HEAD 2ff2d2b82 + this change only, in a scratch folder): the m5 suite 8,411 checks, the three
known `TestTaskbarBadge` failures only (133 more than §21.24's 8,278: the wizard's and the named window's); one run also
failed a scheduler timing check ("…sends once the queue window ran out", the load flake §21.24 records), which passed on the
rerun.
`cl /Zs` with the app's own command lines (`zs.py`): `TerminalPage.AgentEngine.cpp` and `TerminalPage.AgentSessions.cpp` pass;
`TerminalPage.AgentMessaging.cpp` passes with §21.24's `control.ReadScreenSnapshot()` stubbed — the build tree's generated
projection predates §21.24's `.idl` change, which the next build regenerates. NOT BUILT; nothing tried live.
⚠ `SessionModels.h` changed (`createdUnixMs`) and the messaging service gained members: the next build must PURGE (the
build-install skill's §5.8).

**Check after the build** (dev, with the bot):
1. Open a new thread and send `k:\SOURCE\<an existing folder in another case>`: the picker re-posts below at the model step,
   naming the folder in its real spelling (no "create it?").
2. Send a path that does not exist: "📁 … does not exist yet" with what exists and what Create makes; [◀ Back to the folders]
   returns to the lists; send it again and [📁 Create the folder]: the folder is on disk and the model step shows "(created)".
3. The model step lists the right-click menu's models and presets after [✅ Default] [✏ Specify…]; ✏ Specify… then
   `claude-opus-5-5[1m]`: the window step follows; the session's claude command line carries `--model claude-opus-5-5[1m]`.
   A bad id (`a;b`) is answered and nothing launches.
4. With two windows open: each window's tab count, newest tab and titles; the default names the window of the newest tab in
   the folder; [⭐ Default] opens the tab right after that tab, in that window, in the background; typing `2` picks window 2.
5. ✖ Cancel at the model step: the thread is gone, and the main view has the silent line with what was written there.
6. Restart the app mid-wizard (at the window step): the picker's buttons still work after the restart, and the window step asks
   the windows again once they have restored.
7. Rename the thread at the folder step: the folder step shows the new title, and the session takes it.

**Not changed, still open.** The topic's `/newsession` / `/forksession` and Search's `/newsession <folder>` keep their own
paths (no wizard, the model unchecked, §21.21); a held command still replays as a topic command at the bind (since §21.48 never
`/newsession`, which a new thread's wizard takes itself); a never-prompted
session restores under a NEW id (restore-fresh), so a launch restored from the state file can time out and send its thread back
into the wizard; the window step counts a Codex tab like any tab; a thread the user deletes is noticed only at the next edit
or post.

#### 21.25.8 The window's name: a window the user named is shown and picked by it (2026-10-29; NOT BUILT)

> The user (2026-10-29), right after windows got names (AGENT_MANAGER.md *The window name*): "Kindly integrate the new title
> mechanism to telegram, if user specified. I think we have picker menues or something like that".

A window the user NAMED on the PC (the window menu's "Rename window…" or the Agent Manager header) is shown by that name in
the window step, beside its number; an unnamed window reads exactly as before.

| Where | Unnamed (as before) | Named |
|---|---|---|
| the window's entry | **2** · 5 tabs · used last | **2 · Research** · 5 tabs · used last |
| the default line | ⭐ Default: **window 2** — next to “beta”… | ⭐ Default: **Research (window 2)** — next to “beta”… |
| the default button | [⭐ Default — window 2] | [⭐ Default — Research (window 2)] |
| a window's button | [🪟 2], four to a row | [🪟 2 · Research], two to a row while any window is named |
| the closing line | "Or send the window’s number." | "Or send the window’s number or its name." |
| the launch line | 🚀 Opening … · window 2, next to “beta”… | 🚀 Opening … · Research (window 2), next to “beta”… |

- **Where the name comes from:** the census (`WindowCensus::name`, filled by each window in
  `TerminalPage.AgentSessionsAi.cpp` from `WindowProperties::WindowName`, never "_quake"); `BuildNewThreadWindowPlan` keeps it on
  the choice (`NewThreadWindowChoice::name`: one trimmed line, whole up to `kMaxWindowNameLength`, 256). Printed cut at 40
  characters (`kNewThreadWindowNameChars`), on a button at 28 (`kNewThreadButtonLabelChars`); HTML-escaped in the text, plain on
  the buttons. `NewThreadWindowLabel` makes "window N" / "Name (window N)": the name first (what the user knows the window by on
  the taskbar), the number kept (what the buttons and a typed choice use).
- **A typed name picks its window** (`MatchNewThreadWindowName`): the whole message, trimmed, in any case. A typed NUMBER is read
  first, so a window named "2" never hides window 2. A name two windows share picks neither: the step answers "More than one
  window has that name — send the window’s number instead" (a Reply: nothing chosen, nothing held). Any other text is held for
  the session, as before.
- **Kept:** the choices' names (`"name"`) and the chosen window's (`NewThreadWizard::windowName`, `"windowName"`) are saved with
  the thread's record, so a restarted wizard shows (and matches) the names it showed; a wizard saved before this reads every
  window unnamed. The one-window skip keeps the name with its choice; a skipped step still names no window in the launch line.
- **The Search topic** (and the PC's AI search) learns the names from its tools, not from a prompt change: `list` carries a
  named window's `"name"`, `overview` heads it `## Window 1 named "Research" (id …)`, the "which window?" refusal describes it
  `window 1 named "Research" (id …)`, and the `window` argument of `list`, `overview`, `status`, `resume` and `fork` takes the name
  (`ResolveWindowArgument`: a number in range first, then the name, then an id; a name two windows share is refused with the
  list). The prompt's own wording (`tools/ai-search-eval/pieces.txt`) is unchanged, so no eval round was needed; the tools'
  schema says "its number, its name (when the user named it) or its id". SESSIONS.md §9.14.
- **Tests:** `TestMessagingNewThreadWizard` W15 (the plan's name, the cap, the label, a typed name in any case, a prefix and
  more words picking nothing, a shared name, the entries / default / closing line / buttons and their rows, a typed name's
  launch and its launch line, the number winning over a name "2", the one-window skip, the round trip and a wizard saved
  before the names); `TestWindowRules` and `TestTabsServer` (the description, the resolver's order and its refusals, the
  overview heading, `list`'s `"name"` and a name narrowing `list`).
- **Check after the build** (dev, with the bot, two windows, one named "Research" on the PC): open a new thread and reach the
  window step — the named window's entry, its button [🪟 N · Research] and the default (when it is that window) carry the name;
  send `research`: the tab opens there and the launch line says "Research (window N)". In 🔎 Search ask to resume a session
  without naming a window: the question names "Research"; answer `Research`: it opens there.

#### 21.25.9 More folders for the session: the ➕ message, each folder sent as `/add-dir` before the first prompt (2026-11-03; NOT BUILT)

> The user (2026-11-03): "if user is creating a new session, he might want to use two or more folders, and only one of those
> folders, usually the first one, is where we open up the Claude session, but we use /add-dir to essentially add a folder and
> Claude will see that folder as well and also know the CLAUDE.md in it … once I pick up one path on the Telegram or type that
> in, that's it. I have no option to add a second one before the session starts. … above the model message will have a new
> message which you need to develop, which is a plus button that explains 'would you like to add another path to this
> session', and this essentially sends to the terminal /add-dir. And what happens is after that there's a menu with three
> options and the user will need to pick, then with the buttons, the one that replaces the plus button, if he wants to add
> for the session or for always or cancel the operation, and then the plus comes back. But if you select the second option,
> which is 'always remember it', then you should be actually confirming with the user. For the first option, you don't need
> to confirm."

From the model step on, the wizard's thread has a second message of the bot's, the **➕ message**, ABOVE the picker. It
gathers more folders for the session; nothing reaches Claude Code before the session exists. When the session is live, the
bind sends Claude Code `/add-dir <path>` for each folder, AHEAD of the held messages. The `/add-dir` dialog that opens is
answered at once with the option chosen here. Claude Code itself adds the folder and, for "remember", writes its own
settings: Agentmaster writes no Claude Code settings file for it.

| State | The ➕ message shows | Its buttons |
|---|---|---|
| **Idle** | "➕ **Add another folder to this session?** Claude works in **proj**. A folder added here becomes readable too: when the session starts, Agentmaster sends `/add-dir` for it, before your first prompt." — then the folders added, numbered: `1 K:\docs · for this session`, `2 K:\shared · 📌 remembered` | [➕ Add a folder] (or [➕ Add another folder]; none once 10 are added, with a line saying so), then [✖ 1 · docs] [✖ 2 · shared], two to a row |
| **Pick** (after ➕) | "➕ **Add a folder** — tap it below, or send its full path." and the folder step's two lists (🕘 Recent, 🏆 Most used, ten a page) — the session's own folder marked *the session's folder*, a folder inside it *inside the session's folder*, an added one *added* | the lists' folder buttons and pagers (the folder step's layout, `BuildNewThreadFolderRows`), then [◀ Back] (= cancel: the ➕ again) |
| **Scope** (a folder picked or typed) | "📁 **Add `K:\docs`?**", `/add-dir`'s own note ("Claude Code will be able to read files in this directory and make edits when auto-accept edits is on."), and that `/add-dir` asks how — answered now, sent when the session starts | `/add-dir`'s three options, verbatim, one to a row: [1 · Yes, for this session] [2 · Yes, and remember this directory] [3 · No] |
| **Confirm** (after 2) | "📌 **Remember `K:\shared`?** Claude Code saves it in `K:\proj\.claude\settings.local.json` (`permissions.additionalDirectories`), so **every** session started in **proj** can read it from then on — not only this one. It is saved when this session starts." | [📌 Yes, remember it] [◀ Back] (to the three options) |
| **inert** (the wizard back at its folder step) | "➕ **More folders for this session** — Choose the session's own folder below first — then you can add more here." and the folders added so far | none |

- **The user's three answers:** 1 adds the folder for this session AT ONCE (no confirmation: the user's rule). 2 asks to
  confirm first, because it outlives the session: Claude Code's option 2 writes the SESSION FOLDER's
  `.claude\settings.local.json`, so every later session there reads the folder. Yes adds it; ◀ Back returns to the three
  options. 3 ("No") cancels. Each answer brings the ➕ back.
- **The folder:** a list button is checked by the folder step's own bounded probe. A TYPED full path, sent while the ➕
  message asks for a folder (Pick, Scope or Confirm), is `/add-dir`'s own path question answered by typing: the same
  case-insensitive walk as the session's folder (`ResolveNewThreadFolderBounded`, shared with `_checkNewThreadFolder`, waited
  for at most 2 s). Outside those states, a typed path still changes the SESSION's folder, as in §21.25. Refused, with the
  reason above the lists (`NewThreadExtraFolderProblem`, `ApplyNewThreadAddFolderResolved`):
  - a network share, unprobed: Claude Code refuses one mid-session ("map the share to a drive letter and pass it at launch
    with --add-dir");
  - the session's own folder, or a folder inside it (Claude Code reads it already);
  - a folder added already (case and slashes do not count);
  - an eleventh folder (`kNewThreadExtraFoldersMax`, 10);
  - a folder that does not exist: `/add-dir` adds only an existing one, so no Create is offered here; a listed one that is
    gone reads the lists again;
  - a folder that did not answer in time.

  A PARENT of the session's folder is allowed: it widens what Claude can read.
- **A new session folder** (◀ Back on the picker, then another folder) keeps the added folders, but drops the ones it EQUALS
  or HOLDS (`PruneNewThreadExtraFolders`), with a line on the ➕ message. ◀ Back to the folders ends a half-made add.
- **Stale taps:** a ➕ button of another state, or of an earlier keyboard, answers "That button belongs to an earlier step"
  (`NewThreadAddStepTakes`); an option outside 1–3 is stale. A ➕ tap never clears the PICKER's notice (a refused launch's
  reason stays readable).

**Where it stands — above the picker:** the first render of the picker at the model step POSTS the ➕ message and posts the
picker again below it: a picker that stood already is deleted and reposted, and the outbox serves one priority in its queue
order (`_showNewThreadPicker`'s `addFirst`). Every picker render lets a posted ➕ message follow the step (inert ↔ active),
but an unchanged render costs no call (`NewThreadViewKey`, `addShownKey`). A ➕ BUTTON edits it in place (keyed `nta:<thread>`).
A TYPED choice for it reposts the ➕ message, then the picker, below the user's message. A ➕ message the user deleted is
posted again; a deleted thread drops the record. At the launch it is deleted with the picker; the launch line names the
folders instead: "🚀 Opening a new session in **proj** + **docs**, 📌 **shared** · Opus · window 2…". A refused launch brings
the wizard back with its folders, and the ➕ message is posted again above the new picker. ✖ Cancel deletes the thread with
both messages (a refused delete deletes both; the ➕ message's queued edit is dropped first).

**At the session's start** (`_adoptBoundThreads` → `_queueNewThreadExtraFolders`):
- **Exactly once.** The folders leave the bind in the lock scope that takes its held messages, so the persisted bind holds
  neither and a restart cannot send one twice.
- **Queued first.** Each folder is queued as `/add-dir <path>` through `_queueRemotePrompt`, the funnel of a typed topic
  message: D30's order, the 5 s remote settle, sent whatever the runner's mode, the delivery's nets. It carries message id 0,
  so it gets no reaction and quotes nothing. The path goes UNQUOTED: Claude Code (2.1.310, read in its binary) takes the whole
  trimmed rest of the command as the path and strips no quote. The held messages are handed over AFTER all of them.
- **The first prompt waits for the folders.** The queue sends one prompt at a time, and an `/add-dir`'s pickup is its echo,
  which Claude Code writes only once the dialog is answered (§21.34, DELIVERY.md §18). So the first prompt is typed only after
  every folder is in the workspace. The first held message then waits behind them, so its send gets §21.44's "📤 sent from
  the queue" line where its turn starts.
- **The watch's PRESET** (`_watchAddDir`'s `preset`, `MenuWatch::preset`, `_queueRemotePrompt`'s `addDirOption`): when the
  dialog is found, the card goes up SILENT and already "⏳ Answering · Yes, and remember this directory (chosen when this
  thread was opened)". It has no buttons and no 60 s clock. The window is asked to press the option at once; the press is
  claimed in the same lock scope, so the tick never sends a second one. From there the Answering phase's own nets run: a busy
  box is asked again, a press with no result is repeated (3 in all), and the transcript's result edits the card — "✅ Added and
  remembered · chosen when this thread was opened" (`AddDirAnswerer::Wizard`).
- **No dialog:** a folder that opens none (already readable, gone since) gets §21.34's reply, "ℹ️ Already in the workspace"
  over Claude Code's message, posted without a quote.

**What Claude Code does with it** (2.1.310, read in its binary, not measured live):
- "for this session" is Claude Code's own session scope; whether a claude that Agentmaster resumes later (a restart, a
  Deactivate, a reopened window) still has the folder is Claude Code's business, not verified here. "remember" lasts for
  every later session in that folder.
- **The added folder's `CLAUDE.md` is read only when `CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD` is truthy** in the
  session's environment (`RYe()`: the host's `claudeMdAdditionalDirectoriesAsked()`, else that variable). Nothing on this
  PC set it (2026-11-03), so an added folder became readable but its `CLAUDE.md` did not load. The user then asked for it as
  a default env var: Agentmaster ships `CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1` as its v2 shipped GLOBAL env default
  ([`ENV_VARS.md`](ENV_VARS.md) §8, `ApplyEnvDefaults`). It is seeded once into the cog's Global env at the first start of a
  build that has it, so every session Agentmaster launches after that start gets it. A user who deletes it keeps it deleted,
  and a value in Claude Code's own settings files outranks it (ENV_VARS.md §2). A claude started outside Agentmaster does not
  get it.

**Persistence:** `NewThreadWizard::extraFolders` (`"extraFolders"`: `path`, `option`; only options 1 and 2 load, at most 10)
rides the record and the bind. The record keeps the ➕ message:
- `addMessageId` (a post in flight is saved as not posted);
- `addStep`, `addRecentPage`, `addUsedPage`, `addPath`, `addNotice` (a Scope or Confirm with no folder reads as Idle).

A record or bind saved before §21.25.9 reads as no folders, the ➕ not posted.

**The code:**
- `MessagingNewThread.h`: the eleven ➕ kinds and their data (`nt:af`, `nt:ar:<i>`, `nt:au:<i>`, `nt:arp:<p>`, `nt:aup:<p>`,
  `nt:arl:<p>`, `nt:aul:<p>`, `nt:as:<1-3>`, `nt:ac`, `nt:ab`, `nt:ax:<i>`). It also holds the folder step's lists' text and
  rows, shared with the add picker: `detail::AppendNewThreadFolderSections` with a per-folder note, and `BuildNewThreadFolderRows`
  with `NewThreadPickerKinds`. `BuildNewThreadPickerHtml` / `BuildNewThreadPickerKeyboard` are unchanged in output.
- `MessagingNewThreadWizard.h` (pure):
  - the state: `NewThreadAddActive`, `NewThreadAddStep`, `NewThreadExtraFolder`, `NewThreadRecord`'s ➕ fields;
  - the outcomes `RenderAdd` / `CheckAddFolder`; `NewThreadIsAddKind`, `NewThreadAddStepTakes`, `ResetNewThreadAdd`,
    `NewThreadPathIsShare`, `NewThreadExtraFolderProblem`, `ApplyNewThreadAddButton`, `ApplyNewThreadAddFolderResolved`,
    `PruneNewThreadExtraFolders`;
  - the text: `NewThreadAddDirCommand`, `NewThreadRememberSettingsFile`, `NewThreadExtraFolderScopeWords`,
    `BuildNewThreadAddView`, `NewThreadViewKey`, and the launch line;
  - the routing in `ApplyNewThreadButton` / `ApplyNewThreadText`, and the persistence.
- `TuiMenus.h`: `AddDirAnswerer::Wizard` ("chosen when this thread was opened"), and the Answering line names a preset's answerer.
- `Messaging.Inbound.cpp`:
  - `_showNewThreadAddMessage`, `_checkNewThreadAddFolder`, `_queueNewThreadExtraFolders`;
  - `_buildNewThreadListsNow` and `ResolveNewThreadFolderBounded` (moved out of `_showNewThreadPicker` / `_checkNewThreadFolder`,
    unchanged);
  - `_showNewThreadPicker`'s ordering; the ➕ outcomes in `_applyNewThreadOutcome`; the ➕ log in `_onNewThreadAction`;
  - the delete at the launch and at a refused abort; `_queueRemotePrompt`'s `addDirOption`.
- `Messaging.Menus.cpp`: the preset — `_watchAddDir`, `_onMenuScreen`'s answer-at-once branch, the silent card, the
  answerer in the log.
- `Messaging.cpp`: `_adoptBoundThreads` takes the folders with the held messages and queues them first.
- `Messaging.h`: the declarations (documented); `MenuWatch::preset`.

**Logs:**
- the ➕ message: `[msg] new thread N: ➕ picked|typed extra folder X → exists|missing|…; its three options are up | refused: …`,
  `extra folder X added (for this session|remembered); K in all` / `taken off`, `the ➕ message was refused (…)`;
- the session's start: `K of K extra folder(s) go to S as /add-dir, ahead of its held messages`;
- the watch: `[menu] S /add-dir from the new thread's ➕ message (X) watched: its dialog is answered with option N (…) the
  moment it opens`, `/add-dir dialog open (X): option N (…) is pressed now, as the new thread's ➕ message chose`,
  `dialog answered (as the new thread's ➕ message chose)`;
- navigation: `[nav] remote telegram new-thread N ➕ button at its idle|pick|scope|confirm state`,
  `… ➕ picked|typed a folder -> scope|refused|stale`, `… extra-folders S queued=K`,
  `remote telegram menu S /add-dir -> option N (…) from the new thread's wizard`.

**Tests:**
- `TestMessagingNewThreadWizard` W16 (tests_messaging_newthread.cpp):
  - the data round trip and its own tags; which step and which ➕ state take which button;
  - Idle → Pick: the picker's notice kept; the marks; refusals of the session's folder, a subfolder and a share before any
    probe; a list pick checked;
  - Scope's options verbatim; stale taps and options outside 1–3; 1 added at once, listed with its ✖; 2 confirmed (the
    settings file, "every session"), Back to the options, Yes; No and the picker's Back adding nothing;
  - a duplicate in another spelling, a typed missing folder (no creation), a listed one gone (lists read again), no answer;
  - typed paths: the extra folder while asking, a typed share, a correction while the options are up, the session's folder
    when at rest, words held;
  - the remove button; the unquoted command read back by `ParseAddDirCommandText`; the settings path; the launch line;
  - Back to the folders (inert, the folders kept, a ➕ tap stale); a new session folder pruning what it holds or equals;
  - the full list (no ➕, a toast); the view key;
  - persistence: a round trip; in flight saved as not posted; a garbled state and garbled entries; a record saved before
    §21.25.9; the bind keeping the folders.
- `TestTuiMenus` (tests_tuimenus.cpp): the Answering and Answered cards of a preset name the wizard; a tapped card's names
  nobody.

**Checked** (2026-11-03, HEAD 16824dc82 + this change only, in a copy on Q:):
- the m5 suite: 11,784 checks, only the three known `TestTaskbarBadge` failures;
- two planted negative controls (W16's last check, the card block's) failed as planted, so every new check runs;
- `cl /Zs` with the last build's recorded command lines (`/W3 /WX /permissive-`) passes on the twelve units that include a
  changed header: `Messaging.cpp`, `Messaging.Inbound.cpp`, `.Menus`, `.Questions`, `.Files`, `.Status`, `.Voice`,
  `Engine.cpp`, `TerminalPage.AgentMessaging.cpp`, `TerminalPage.AgentEngine.cpp`, `AgentManagerContent.Settings.cpp`,
  `MessagingSearchBridge.cpp`.

NOT BUILT; nothing tried live. ⚠ The messaging service's class gained members (`Messaging.h`): the next build must PURGE
(the build-install skill's §5.8; CLAUDE.md *Building FAST* #5).

**Check after the build** (dev, with the bot; a session folder `K:\proj` and two other folders):
1. Open a new thread with a message and pick `K:\proj`. The ➕ message appears ABOVE the model step (the picker moved below
   it).
2. ➕ → the lists, `K:\proj` marked "the session's folder". Tap it: refused, the lists stay. Tap another folder: the three
   options. "1": the ➕ is back, with the folder listed. ➕ again → type a full path: the options. "2" → the confirmation
   names `K:\proj\.claude\settings.local.json` → Yes. Finish the model and window steps.
3. The launch line names both folders (📌 on the second); the picker and the ➕ message are gone. When the session is up:
   two silent cards, "⏳ Answering … (chosen when this thread was opened)", then "✅ Added for this session" / "✅ Added and
   remembered". Only then does the held message go (its "📤 sent from the queue" line). In the tab: two `/add-dir` echoes
   before the first prompt. `K:\proj\.claude\settings.local.json` lists the second folder.
4. ◀ Back to the folders with folders added: the ➕ message turns inert and lists them; pick the PARENT of an added folder:
   that one is dropped with a line.
5. ✖ Cancel: the thread is deleted with both messages.

**Not done.** No ➕ in the topic's `/newsession` / `/forksession` or Search's `/newsession <folder>` (§21.21: no wizard
there; `/add-dir` in the topic covers a running session). The ➕ message offers no Create for a missing folder. A held
`/add-dir <path>` typed during the wizard keeps §21.34's card with its 60 s default.

### 21.26 The card leads with its state, the title under it (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.31)

> The user's request (2026-10-19), with a card pasted from the dev bot (its first two lines: "📌 🟧 messaging bot answer
> questions" / "🟡 Waiting for you since 08:21"): "swap the row of status waiting for you and the title when we send this
> message to telegram".

**What changed** (`MessagingModels.h` `BuildCardText`): the card's first two lines traded places. The STATE line comes first
(the state, since when, and the 📌 that ends it for a pinned session, §5.3), the title line second (`📌 🟧 <b>title</b>`, a
chip in a rich card, §21.15, and a link to its topic, §21.17). Nothing else moved: the state's own action line (a parked tab,
an Error, an exit: §21.24), the idle line, the history line, the place line, the runner, the draft, the error and the recap
follow the title in their old order. Inside a topic the title is the topic's own name already, so the card now opens with what
changes. `/status` replies with the same card. The card of the request now reads:

```
🟡 Waiting for you since 08:21
📌 🟧 messaging bot answer questions
…/source/Agentmaster · agentmaster · claude-opus-5-5 · max · ctx 907K
Runner Paused · queue 0
✎ unsent at the PC: “TODO get the jsonl of with examples.”

📝 Recap · 08:24
You asked how Telegram could answer…
```

**The cost: one edit per topic, once.** The service compares a hash of the card's classic text and buttons with the one the
topic's record holds (`TopicRecord::cardTextHash`, persisted, §21.6). Every card's text changed, so the first refresh after the
build edits each card once (or re-posts it, where a re-post is due anyway): one call per topic on the chat's flood budget, at
the outbox's ~1 call/s. 991a00486 (§21.24's Restart rule, also in no build yet) changes the Main keyboard of every card too,
and the hash covers the buttons, so a build that carries both costs ONE edit per card, not two. The function's `<remarks>`
now says that the line order is part of the hash.

**Tests** (`tests/tests_messaging.cpp`, `TestMessaging`, through a new `LineAt` helper): the card leads with the state line
("🔵 Running since HH:MM") and its second line is the title; the §21.13 square checks and the §21.15 chip checks read the title
on the second line; the rich form starts with the state line, a break, then the pin and the chip.

**Check after the build** (each install, with its bot): the cards show the state first and the title (its chip / link) second,
on the phone and on the desktop app; a pinned session's 📌 ends the first line; a parked tab's card reads the state, the title,
then "💤 not running — …"; `/status` shows the same order.

**Still in no build (checked 2026-10-19 ~15:15, when the user asked again).** A card on the user's phone still showed the title
first ("📌 🟧 Small telegram fixes" over "🟡 Waiting for you since 14:57"), and none of the four layouts on Q: holds this change.
Production 0.6.8.22 (`Release-B`, its `TerminalApp.dll` built at 06:41) and dev 0.0.1.30 (`Debug`, 07:03) are builds of
9ad5432f0, which came before f8fefe150 (09:27). `Release` (0.6.8.21) and `Debug-B` (0.0.1.29) are older. The proof was a probe
of each `TerminalApp.dll` for the wide literal `L"\n📌 "`, which only the state-first code has. It was in none of the four.

### 21.27 A shorter place line (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.31)

> The user's request (2026-10-19), quoting a card's place line: "…/source/Agentmaster · agentmaster · claude-opus-5-5 · max ·
> ctx 427K" — "Change to: /source/Agentmaster · agentmaster · opus-5-5 · max · 427K".

**What changed** (`MessagingModels.h`): only the words of the place line. Its parts and their order stay as they were (folder,
branch, model, effort, context size). `/status` replies with the same card.
- **The folder:** `detail::ShortPath` gained a `markCut` parameter. Its default (true) keeps the "…" for every other caller (the
  work log's tool lines, the lists of edited files). `BuildCardText` asks for the bare form, so a cut folder starts with its
  '/' ("/source/Agentmaster"), and a folder of at most two segments is shown whole, its drive first ("K:/source").
- **The model:** `CardModelLabel` drops a leading "claude-" (in any letter case) and keeps the rest of the id as it is, its
  dashes and a "[1m]" included. A preset's id ("moonshotai/kimi-k3"), a bare alias ("opus"), a Bedrock id and a bare
  "claude-" come back unchanged. It is not `ShortModelName` (`SessionModels.h`), which the board, the per-tab overlay and the
  tab tooltip use: that one writes "opus-5.5", with a dot, and the user asked for "opus-5-5".
- **The context size:** the "ctx" label is gone ("427K").

The card of the request, with §21.26 and this change:

```
🟡 Waiting for you since 14:57
📌 🟧 Small telegram fixes
/source/Agentmaster · agentmaster · opus-5-5 · max · 427K
```

**The cost:** the same as §21.26's. Every card's text changes, so the first refresh after the build edits each card once. A
build that carries 991a00486, §21.26 and this change costs one edit per card in total.

**Tests** (`tests/tests_messaging.cpp`, `TestMessaging`):
- The card's third line is exactly "/source/Agentmaster · agentmaster · opus-5-5 · max · 182K".
- `ShortPath`: the marked and the bare form of a cut path, a short path, and an empty one.
- `CardModelLabel`: the prefix in any letter case, a "[1m]", an alias, a preset id, a Bedrock id, a bare "claude-" and an
  empty id.
- A card with a two-segment folder and only a launch model reads "K:/source · fable-5-1 · 5K".

**Check after the build** (each install, with its bot):
- Every card's place line reads like the one above: no "…", no "claude-", no "ctx", on the phone and on the desktop app.
- The work log's tool lines still show "Edit: …/TerminalApp/AgentMaster/Messaging.cpp".

### 21.28 A tapped button stays busy until its work is done (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.31)

> The user's request (2026-10-19): "In telegram, buttons we click on should look 'active' as long as they are waiting for
> serverside to react."

**Why a button went idle at once.** Telegram shows a tapped inline button's loading indicator until the bot answers the
tap: answerCallbackQuery, and the Bot API's CallbackQuery note says "Telegram clients will display a progress bar until you
call answerCallbackQuery". `_handleCallback` answered every tap the moment it came in, before the work it asked for had gone
out. That work (a page flip, a picture, a launch) goes through the paced outbox, about one call per 1.05 s, behind whatever
is queued. So the button went idle while nothing had happened yet.

**What changed: the answer is HELD while the tap's work runs** (the mechanism is `MessagingTaps.h`, header-only, std only):
- **What the handler queues.** The handler runs inside a TAP SCOPE of its own hold (`TapScope`, one per thread). `_enqueue`
  gives every outbox item queued in a scope one hold per tap (`OutItem::tapHolds`), and the item keeps it until Telegram has
  answered that call. The send loop runs the item's callback inside a scope of the same holds, so a fallback holds the tap
  too: a refused rich message sent again as HTML, a refused photo sent as a document. A newer item that replaces a queued
  one by its key takes over the old one's holds. This also applies when a long 429 put the old one back.
- **Work that finishes elsewhere carries the tap along:**
  - The hosting window's reply to 🖥 Screen Text and 🖼 Screen Image, and the picture's worker thread.
  - A launch's revive (`Revive::tapHolds`), until the "Opened …" line or the window's refusal is in the thread.
  - A new thread's launch (`_bindTapHolds`, by launch token), until the window answers.
  - The census worker of the wizard's window step.
  - The sticky card's NEXT change (`CardState::tapHolds`, `_awaitCardChange`), for:
    - a page flip that met a card post in flight;
    - a directory dot's re-post;
    - 🔄 Restart Session, ▶ Reactivate and 🔧 Resume Session;
    - a confirmed restart, park or interrupt.
  - The card edit or post that shows such a change goes at once, past the edit gap, at an answer's priority
    (`SendPriority::Final`).
- **The answer goes when the tap's LAST hold goes:**
  - `OnTapHoldsGone` (the service is a `TapReleaseSink`) queues the tap under the leaf lock `_tapMtx`.
  - The send loop's `_answerDueTaps` then queues the answer ahead of every other item of its priority (`kTapAnswerOutSeq`).
- **Or at the hold's LIMIT,** `kTapAnswerHoldMaxMs`, 9 s after the tap came in, whichever comes first. The limit's answer
  carries the handler's toast. With no toast and work still going on, it says "⏳ Still working on it — the result shows up
  here when it is done." The work itself is never cut short.

**The limit.** Telegram does not document how long it waits for an answer:
- Measured by others: an answer about 15 s after the tap is refused with `QUERY_ID_INVALID`. The sources are a
  python-telegram-bot maintainer's test ("Code for checking out the timeout of answerCallbackQuery") and a Stack Overflow
  answer ("about 15 seconds").
- Some frameworks say 10 s (GramIO's documentation, nutgram's maintainer).
- The loading indicator ends at that same limit: the client waits on MTProto `messages.getBotCallbackAnswer`, which fails
  with `BOT_RESPONSE_TIMEOUT`.
- 9 s plus the send loop's pass (at most 1.2 s) plus the outbox's gap (1.05 s) lands the answer, and its toast, in time.

**What each button waits for:**

| Button | Its answer goes when |
|---|---|
| ⚙️ Session, ◀ Back | the card's new keyboard is in (or the change after a card post in flight) |
| 🖥 Screen Text | the screen's text is in the topic |
| 🖼 Screen Image | the picture is in (or the line saying why there is none) |
| ⑂ Fork, 🆕 New Session | "Opened …" is in the thread (or the window's refusal) |
| 🔄 Restart Session, ▶ Reactivate, 🔧 Resume Session | the card shows the restarted or started session |
| Runner, Pin, Queue, Send next now, Transcript | its reply is in (Pin: also the card's edit; Transcript: the file) |
| Restart now, Park now, Interrupt now (the confirms) | the reply and the card's change |
| 🔎 Search: ⊘ Clear, a pick number | the "cleared" line, the pick's menu |
| A pick's ▶ Resume, ⑂ Fork | the menu's edit, then "Opened …" (or the refusal) |
| A directory dot | its card's re-post (the topic is first in the list); a topic still replaying its history is answered at once |
| A new thread's wizard | the picker's edit; the model: the window step's list; a window: the window's answer to the launch |
| Recreate this topic | at once (the topic is deleted a moment later) |

**Toasts.**
- Removed:
  - 🖼 Screen Image's "Drawing the screen…".
  - ⑂ Fork's "Forking it into a new tab…" and 🆕 New Session's "Opening a new session in its folder…".
  - Each would now show up after the picture, or after the "Opened …" line. The busy button says the same while the work
    runs.
- Every other toast is unchanged. It shows when the work is in.

**Not done.** Nothing about the button itself is edited (no "⏳" label): such an edit would cost two edits per tap against
the chat's flood budget, and Telegram's own indicator does exactly this. A PC-side action with no completion signal of its
own is judged by what the chat shows: a restart, a park and an interrupt by the card's next change. The window's restart,
for example, answers nothing.

**The cost.** No new message and no extra call: each tap still gets one answer, only later, through the outbox (about
1.05 s after the call that answered it). A tapped card's edit and a directory dot's re-post go at `Final` priority.

**Logs** (hooks.log), one line per tap:
- `[msg] tap c:session: answer queued 2310 ms after the tap (its work is in)`, or `(the hold's limit; its work goes on)`.
- A refused answer: `[msg] tap …: Telegram refused its answer (…)`. That is mostly "query is too old": the answer came
  after Telegram stopped waiting.

**Tests** (`tests/tests_messaging_taps.cpp`, `TestMessagingTaps`, 65 checks):
- The toast's cut, never inside a surrogate pair.
- The answer's text: the handler's toast, the still-working note at the limit, nothing.
- The log's label: a card verb without its session, a pick's number, a token hidden.
- One tap: its deadline, its single answer, its last toast wins.
- The holds: the sink is told exactly once, when the LAST hold goes; a shared copy keeps the hold; an inert hold and a gone
  sink tell nothing; moved holds change hands without letting go.
- The scopes:
  - nesting, the outer scope's tap kept;
  - a tap counted once;
  - another thread never sees a scope;
  - an empty or inert scope is no scope;
  - an answered tap gets no new hold.
- The whole path as the service runs it: a handler and its two items, a callback's fallback, a replaced edit.
- The service's half, which needs Telegram and a window, is the check after the build.

**Check after the build** (each install, with its bot):
- ⚙️ Session on a card: the button shows its loading indicator until the keyboard flips. hooks.log has `[msg] tap
  c:session: answer queued … ms after the tap (its work is in)`.
- 🖼 Screen Image: the button stays busy until the picture is in. A slow upload past 9 s ends with the toast "⏳ Still
  working on it …", and the picture still comes.
- ⑂ Fork: busy until "Opened …" (or the refusal) is in the thread.
- 🔄 Restart Session on a session in Error: busy until the card shows the next state, or 9 s with the restart's toast.
- A directory dot: busy until the topic is first in the thread list.

### 21.29 A rename's change line is its only answer (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.31)

> The user's request (2026-10-19), after a `/rename` posted two messages, "Renamed to 🟧 Small telegram fixes (the topic
> follows in a moment)." and then "🟧 Agentmaster changed the title to 🟧 Small telegram fixes": "We dont need the first as
> long as second always sends on a change".

**What changed — the reply** (`Messaging.Inbound.cpp`, `_runSessionCommand`):
- `/rename <title>` posts no reply of its own. The topic's change line (§21.13) is its answer, a tick or two later, when
  the topic sync renames the topic.
- `/rename` with the title the session has already (as typed, or as the topic prints it, on one line) changes nothing, so
  no line would come. That case alone gets a reply: "The title is already 🟧 x." The tab's title is left as it is (a
  multi-line title is not flattened), the rule a rename of the thread follows (`_onUserTopicRenamed`).

**What changed — the line goes out for every change** (`Messaging.cpp` `_renameTopic`). Three cases used to post no line:
1. **While the topic's history is replayed** (§21.9). The line was dropped, because it would land among the old turns. It
   is now HELD: the topic's record keeps what it showed before the first held change (`TopicRecord::changeLineHeld`,
   `changeLineFromTitle`, `changeLineFromSquare`; persisted in `state.json` while held; `HoldTopicChangeLine`). Once
   nothing of the replay is left, `_pumpBackfill` posts ONE line from there to the name the topic shows then
   (`TakeHeldTopicChangeLine`). That happens when the replay is done (its position moves on only when its last message
   was answered, so the line lands below the history), when it was cut short, or when a rekey's new conversation has no
   history. Details:
   - Renames that undo each other post nothing.
   - A quiet re-square during the hold (a mode switch) is not told as a recolor.
   - A real recolor held before a quiet one is still told.
   - Logged `[msg] topic <id> changed (title|color): the line is held until its history is in`, then `[msg] topic <id>
     told: the change held while its history came in`.
2. **A rename that got no answer** (a network failure, `TgResult::transportFailed`). It was recorded as done, so the topic
   kept its old name and no line came, ever. It now stays due, and the next tick makes it again (logged `[msg] topic rename
   of <id> got no answer (…); it is made again at the next tick`).
3. **Telegram's `TOPIC_NOT_MODIFIED`**, its answer to an `editForumTopic` that changes nothing: a retried rename whose
   first answer was lost, or a title change past the name's 128-character cut. It was logged as a failed rename, with no
   line, because `TgResult::NotModified()` knows only a message edit's "message is not modified".
   `TgResult::TopicNotModified()` now counts it as a rename that took: the line and the card follow.

Every path that changes a title goes through this: `/rename`, the user's rename of the thread (§21.17), a rename at the
PC, and a rekey's new title (§21.6).

**What the logs showed** (hooks.log, 2026-10-19):

| Install | Topic renames | Title lines told | Failed renames | Lines dropped by a replay |
|---|---|---|---|---|
| Production | 619 | 9 | 15, every one a 429 (before 94c711a54, §21.14, which retries those) | 0 |
| Dev | 188 | 2 | 0 | 0 |

The gaps were rare in practice, but once the reply is gone each would leave a rename with no answer at all.

**Tests** (`tests/tests_messaging.cpp`, `TestMessaging`, 15 checks):
- `TopicNotModified` matches that answer and nothing else.
- A change with nothing to tell holds no line.
- A rename during the replay is held, and nothing is told while the replay is pending.
- Two renames tell one line, from the first title to the last; taking the line clears it.
- Renames that undo each other tell nothing.
- A quiet re-square is not told as a recolor, and a real recolor held first is still told.
- A replay that is gone lets the line go.
- The held fields round-trip; nothing held writes no key; an older file holds none; the strings count only with the flag.

**Check after the build** (each install, with its bot):
- `/rename x` in a topic: no reply. A tick or two later the topic's name changes and the silent line "“🟧 old” changed the
  title to “🟧 x”" appears (hooks.log `[msg] topic <id> told: its title changed`).
- `/rename` with the current title: "The title is already 🟧 x.", and nothing else.
- A rename while a topic's history is replayed (a new topic of a long session, or `/recreate`): the name changes at once,
  and the line comes after the last history message.

### 21.30 Claude's questions answered from Telegram — the QUESTION CARD (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.31)

> **AskUserHtmlQuestion** (the ask-user-html-question mod's MCP question tool, whose options are HTML pages) gets a card
> of its own: an album of the designs' pictures, one tap per question with ◀ Back, a 🌐 link to the live question page,
> answered through the one central mod, agentmaster-link — designed 2026-11-14, NOT BUILT:
> [`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md) §12.

> The user's request (2026-10-19): "Kindly close the gap, enabling telegram picking a choice, including the user manual text
> input. Use telegram to the best of its ability to produce a managed message that will cover this interaction and
> including custom answer". The research, the probe and the design are [`INTERACTIVE_TOOLS.md`](INTERACTIVE_TOOLS.md)
> §1–§9; what was built, where it differs from that design, and what was checked is its §10. This section is the topic's
> side.

**What the topic shows.** A Claude Code `AskUserQuestion` dialog at the PC becomes ONE managed message in the session's
topic, the QUESTION CARD, edited in place as the user goes (before §21.30: a show-only `❓` line that said "answering from
here comes in a later build"):
```
❓ Claude is asking · Layout

Which footer layout do you prefer?

1. Left — Logo positioned on the left
+--------------+
|[LOGO]        |
+--------------+
2. Center — Logo positioned in the center
…
📝 Note: use rounded corners

Tap an option to answer. A note goes with the option you tap — or alone, as your own answer.
[ 1 · Left ] [ 2 · Center ]
[ 3 · Right ]
[ ✏️ Change the note ] [ ✖ Remove the note ]
[ 📨 Send the note alone ]
[ 🖼 Previews as a picture ]
[ 💬 Chat about this ]
```
- **The options**, with their descriptions (the PC's preview layout hides them) and, for a PREVIEW question, each option's
  preview as a monospace block while they fit the message (3,800 characters; else a line points at 🖼). Two buttons to a row
  when every label is short.
- **A tap on an option** answers a card of ONE question at once, with the note if one is set (the PC's Enter). On a card of
  several questions it records the pick and moves on to the next unanswered one; on a multi-select question it toggles
  (☐ / ☑) and [📨 Send (n)] / [✅ Done ▶] finishes.
- **The user's own words** (the PC's "Type something." / Notes field): [✍️ Write my own answer] on a plain question,
  [📝 Add a note] on a preview question (where the Notes field is the only free text, as at the PC). Either posts a
  ForceReply prompt ("✍️ Your answer to: …", placeholder "Your answer"), so the phone opens its keyboard as a reply; the
  reply — or the next message, or any reply to the card itself — is TAKEN (a 👌 on it) and the prompt is deleted. An own
  answer of a one-question card sends at once; a note is stored ([📨 Send the note alone] answers "(notes only)").
- **A plain message while the card is open** is no longer queued silently (D30): it is HELD and asked about, as a reply to
  it: "❓ Claude's question is still open: … What is this message?" — [✍️ My answer] / [📝 My note] (for the question it
  would go to) · [💬 A reply] (to Claude, instead of answering — below) · [📨 The next prompt]. An edit of the held message
  changes what it holds. A `/command` stays a command. (Before the evening's change: [✍️ It's my answer] / [📝 It's my
  note] · [📨 Next prompt].)
- **Several questions** are TABS, as at the PC (the evening's change, below): a tab row of every question and
  [📨 Submit], the review. (Before: a list, [◀ Question k-1] / [Question k+1 ▶] and [📨 Send answers (a of n)].)
- **[💬 Chat about this]** sends Claude Code's own rejection with its clarify request, each question's answer so far and
  its note; the turn goes on, and Claude's next message (it asks what to clarify) comes like any reply.
- **[🖼 Previews as a picture]** draws the current question's previews into ONE picture (`BuildAskPreviewSheet` → the
  Screen Image renderer of §21.24, a worker thread, `sendPhoto`): box drawing and ASCII mockups stay intact, and the phone
  zooms. The button stays busy until the photo is in (§21.28).
- **The answer is composed exactly as the PC composes it** (`AskQuestion.h`: `answers` + `annotations` with the picked
  preview's echo and the trimmed note, Tct's multi-select join, "(notes only)"), so Claude reads the very text a PC answer
  gives it; proven live against Claude Code 2.1.291 (INTERACTIVE_TOOLS.md §10.4).
- **The outcome** replaces the text and removes the buttons: ⏳ Sending your answer to Claude… → ✅ Answered from Telegram
  · 14:02 (the questions and the answers, notes included; ⚠ "Claude Code did not confirm this answer" when the transcript
  shows no result within 60 s); ✅ Answered at the PC · 14:03 (the PC's answer, notes included); 💬 You asked Claude to
  clarify; ✖️ Cancelled from Telegram; 💬 Replied from Telegram — instead of answering (the reply); ⏱ No answer in time —
  Claude Code went on by itself after 1 min (what was selected before it); ⏹ No longer open here — it was closed at the
  PC / its session ended / its topic is gone.
- **The mirror around it:** the transcript's question item posts nothing while a card shows the dialog, and the answer
  item posts no "👤 You ↩ answer" line under a card that shows the answer. A question no hook offers within 8 s (a claude
  that started before the bot was on, or one older than 2.1.139) is posted show-only as before, with the reason and
  "🔄 Restart Session gives it the question hook". §21.30's first step needs no hook at all: every answer line (live and in
  a history replay) now carries the NOTES (`📝 …`), and "(notes only)" reads as the note alone.

**Several questions as TABS, ✖️ Cancel, 💬 a reply, the idle timeout, long content (2026-10-19 evening; in production since 0.6.8.23 and dev since 0.0.1.32).**

> The user's request (2026-10-19): "This session has multi-tab multi-question, do we support to that degree? we need to
> and more than that. Scan for other cases based on the tool name on global .claude". The session (`char plan (fork)`,
> NumSharp, in production — which has no question card yet) sat on a four-tab dialog, `NDArray<T> · NDMatrix ·
> NDListArray · s_, flatiter · ✔ Submit`, each option with a 200–300-character description.

What the PC does (2.1.291's bundle; INTERACTIVE_TOOLS.md §1.5): one TAB per question (its header, else `Q<n>`; ☐ / ☒ by
answered; the shown one highlighted) and a `✔ Submit` tab for a call of several questions (or of one multi-select one); a
pick moves to the NEXT tab; past the last, "Review your answers" — "You have not answered all questions" while one is open,
each answer under its question, "Ready to submit your answers?", [Submit answers] / [Cancel], where Cancel is the Esc
rejection. Unanswered questions may be submitted. What the card does now:
```
❓ Claude is asking · 4 questions

▶ 1. NDArray<T> — not answered yet
   2. NDMatrix — not answered yet
   3. NDListArray — not answered yet
   4. s_, flatiter — not answered yet

Question 1 of 4
With one indexer per class, what should NDArray<T> keep?

1. One typed indexer (Recommended) — Keep only `NDArray<T> this[params object[] key]`. …
2. Inherit NDArray's — NDArray<T> declares no indexer. …
3. Keep the scalar indexer — Keep `T this[params long[]]` …

Tap an option — or ✍️ write your own.
An answer moves on to the next question; 📨 Submit shows them all before they are sent.
[ ▶ NDArray<T> ] [ NDMatrix ] [ NDListArray ]
[ s_, flatiter ] [ 📨 Submit ]
[ 1 · One typed indexer (Recommended) ]
[ 2 · Inherit NDArray's ]
[ 3 · Keep the scalar indexer ]
[ ✍️ Write my own answer ]
[ 💬 Chat about this ] [ ✖️ Cancel ]
```
- **The TAB ROW** (several questions): one tab per question — its header cut to 16 characters (headers reach 21 here),
  else `Q<n>` as the PC names it — ▶ on the shown one, ✓ on an answered one, then [📨 Submit]; three to a row (four
  questions: 3 + 2). A tap shows that question (text the card waited for, and a cancel confirmation, go); ◀ / ▶ of an
  earlier keyboard move one tab.
- **An answer moves on** to the next question WITHOUT an answer (wrapping), and once every question has one, to the
  REVIEW (the PC moves to the next tab, and past the last to its review). On a multi-select tab, [✅ Done ▶] moves on.
- **The REVIEW** (the 📨 Submit tab): "Review your answers", the PC's warning while a question is open, every question
  (number, tab name, text) with "→ answer" or "→ not answered" and its note; "Ready to submit your answers?" —
  [📨 Submit answers (a of n)], then [💬 Chat about this] [✖️ Cancel]. A message typed on the review goes to the first
  question without an answer.
- **Multi-select answers keep the TICK ORDER.** The PC lists the labels in the order they were ticked, not the options'
  order (19 of 94 real multi-select answers here); the card sorted them before, so those answers differed. Now a card
  answer is the PC's byte for byte (probe H5: `"Olives, Cheese, "extra basil, please""`).
- **✖️ Cancel** (on every tab and the review: the PC's Esc and its review's Cancel). The card asks first — "Cancel the
  question? Claude stops this turn and waits for you — as Esc does at the PC" [✖️ Yes, cancel] [◀ No, go back] — then
  sends Claude Code's own STOP rejection with `interrupt` (`BuildAskDeclineLine`). Measured (probe H6): the transcript then
  holds exactly what an Esc leaves — the rejection, `toolUseResult: "User rejected tool use"`, `[Request interrupted by
  user for tool use]` — and the turn ends; the interrupt hold (DELIVERY.md §14) parks the runner as after an Esc.
- **💬 A reply** (the middle button of the plain-message question): the message goes to Claude INSTEAD of answering —
  Claude Code's own `response` field, which its claude.ai remote cards send for "freeform text the user typed instead of
  selecting a structured option". The model reads "The user responded: <text>" and goes on (probe H7: it answered the
  reply). The answers made so far are not sent (the model would not read them beside a response). The transcript mirror
  shows a `response` as the user's message (`💬 …`) too.
- **⏱ Claude Code's idle timeout.** It has an AFK timer that resolves a question nobody answers (3 times here: 60 s on
  2.1.199, 86,400 s on 2.1.225; only Remote Control turns it off — our hook does not). The card now says "⏱ No answer in
  time — Claude Code went on by itself after 1 min", with what was selected before it, instead of "Answered at the PC",
  and releases the hook (`TopicItem::afkTimeoutMs`, `QuestionResult::TimedOut`).
- **Long content is shortened, never dropped.** A tab is fitted in steps: the previews go to 🖼, then the list of the other
  questions goes (the tab row still shows ✓), then the descriptions are shortened, then the question; a shortened card
  says "(Shortened to fit one message — the PC shows it in full.)". Only a question no step fits falls back to its labels
  (before: any card past the budget fell back to its labels and lost every description). On this machine's 1,616 real
  questions no fresh tab needs even the shortening (a tab carrying a 600-character own answer and note may).

**Your words in full (2026-12-21; NOT BUILT; the next build must PURGE: `Messaging.h`'s `QuestionCard` gained a member).**

> The user's report (2026-12-21): "I want you to notice that it's shrunk. It's cutting in the end and I don't want it to cut
> … it's essentially an answer to a question which is sent via, I don't know if a voice message even matters, but check
> that also." hooks.log: a 67-second voice note in a session's topic was transcribed to 648 characters and taken as
> the answer to the open question card. The session got all of them (the `[ask]` line: 1,947 bytes). The finished card
> showed the first 299 and "…" (the user's copy of the card ended mid-word).

- **What cut it.** The voice path cut nothing. The finished card did, for every answer:
  - Sending and ✅ Answered from Telegram cut each answer at 300 characters on one line (`AskAnswerSummaryHtml(m, 300, 600)`,
    `AskCut`: line breaks became spaces).
  - Answered at the PC, a reply, and the timeout's selection were cut at 1,500.
  - The open card cut its review's answers at 300 and a tab's own answer or note at 600.
  - The 🎤 echo cut only past 3,500 characters.
- **The outcome shows the user's words WHOLE.** Line breaks are kept: each line has its own tags (`TgWordsLinesOf`). To fit
  one message, the QUESTIONS shorten first (300, 120, 60, then 40 characters each); the words never do.
- **Words no card can hold go on below it.** The card holds the first part and ends in "⤵️ continued below". The rest goes
  in CONTINUATION messages under the card:
  - Each continuation quotes the card and is silent. It opens with "↪️ Your answer, continued · 2 of 3" ("The answer" for
    the PC's, "Your reply", "What was selected"), with the session's title row under that line (§21.54). It holds at most
    3,600 characters of HTML (`kAskMorePageMaxChars`).
  - The split falls after a space near the end of the room, never inside a surrogate pair, and no character is left out
    (`TgSplitWords`, TelegramFormat.h). A line that a page can hold is never torn in two.
  - Only a FINAL outcome posts continuations (`AskCardWordsFinal`: Answered, Answered at the PC, Replied, the timeout). A
    Sending card may still be refused, so it says "continued below once Claude Code has your answer" instead.
  - They are posted once (`QuestionCard::morePostedHash`, `TgPagesHash`). The split is measured with the longest clock and
    with Answered's "not confirmed" warning whether they show or not, so a later re-render never moves it.
- **The open card** shows the review's answers and notes, and a tab's own answer and note, whole as well. They are
  shortened only as its last fitting steps, and it then says "(Shortened here to fit one message — your words go to Claude in
  full.)" (`kAskWordsShortenedHtml`). What goes to Claude is composed from the model, never from the card's text.
- **The 🎤 echo is never cut either.** A transcript longer than one message (about six minutes of speech) goes on in more
  messages (`BuildVoiceEchoPages`, MessagingVoice.h: "↪️ 🎤 continued · 2 of 3", at most `kVoiceEchoPageMaxChars`). Each one
  quotes the note, and its id is recorded for it, so a ❌ or ➕ reply to any of them acts on the note's prompt.
- **Not changed:**
  - A prompt's "👤 You" line: its status is edited in place, so it stays one message, cut at 3,000 characters in an
    expandable quote.
  - The mirror's "👤 You · ↩ answer" line under a question that no card showed: the same rule.
- **Log:** `[ask] <sid8> request N: its words go on in K message(s) under the card (C characters past the card's budget)`
  (sizes only).
- **Tests:**
  - `TestAskWordsInFull` (tests_ask.cpp): the splitter's rules; the user's case (a 648-character spoken answer shows whole);
    every outcome past the old cuts; the questions shortened first; an 8,000-character answer split over the card and two
    continuations, put together again character for character; the split unmoved by the warning and the clock; the
    review and a tab.
  - `TestVoiceEchoPages` (tests_voice.cpp).
- **Check after the build:**
  1. Answer a question card with a voice note of over a minute: ✅ Answered from Telegram shows the whole transcript.
  2. Answer one with ~5,000 pasted characters: the card ends "⤵️ continued below", and one message under it, quoting it,
     holds the rest.
  3. A note of over six minutes: its 🎤 echo goes on in a second message.

**Checked against every real call on this machine** (`tools/interactive-tools-probe`: `ask_census.py` counts and exports,
`askcorpus.exe` replays — 1,065 calls of real sessions, Claude Code 2.0.70 – 2.1.291):
- **The shapes** (`ask_census.py --real-only`): 1 question in 725 calls, 2 in 190, 3 in 73, 4 in 73 (32% have several);
  45 of those hold a multi-select tab, 46 a preview tab. 2–4 options (one 6-option call, refused by Claude Code). Headers
  up to 21 characters (289 over the schema's 12), labels up to 112 (233 over the 40 a button shows), descriptions up to
  704, questions up to 755. The user typed their OWN words in 443 of 1,370 single-select answers (32%) and in 49 of 95
  multi-select ones; 5 of 304 answered multi-question calls left a question open; the idle timeout fired 3 times.
- **The cards** (`askcorpus.exe`): every tab of every call and its review, in five states (fresh, every question
  answered, waiting for typed text, confirming Cancel, the longest own answer and note), and every outcome with long
  answers — 20,200 cards, each within the budget and Telegram's 4,096, tags balanced, no torn surrogate pair, every button's
  data ≤ 64 bytes and parsing back. 1,950 fresh tabs fit in full; 2 move their previews to the picture.
- **The user's REAL answers**, rebuilt as card choices and composed by the card: 937 equal to what the PC sent, byte for
  byte. The others are an older Claude Code's formats (14 with an unquoted ", " — the quoting came in 2.1.259 — and one
  more of 2.1.138; 16 notes on questions without previews, 2.1.49 / 2.1.71 only), 1 pasted image (a hook cannot send
  images) and 92 calls without a structured answer.
- **Live** against claude.exe 2.1.291 (`askprobe.py` H1–H7: the shipped hook, the real AskBridge, AskQuestion.h's lines):
  all seven pass. H5, a three-tab dialog answered tab by tab (a pick; Olives then Cheese plus own words holding ", "; a
  note alone), equals the PC's form; H6, Cancel, ends the turn as Esc does; H7, a reply, reads "The user responded: …".
- **Not covered:** Claude Code's EXTENDED questions (`kind` text / number, `title`, `followUp`) are a host launch option
  (`extendedQuestionsEnabled`, set by SDK and remote hosts) and appear in none of the 1,616 CLI questions here. A question
  without options would show only ✍️ Write my own answer.

**How it gets there** (INTERACTIVE_TOOLS.md §10.2):
- The hooks settings file (`hooks-settings.json`, and a preset's launch-settings file) carries a NINTH entry while the bot
  is on: a `PermissionRequest` hook on `AskUserQuestion`, exec form, `<profile>\agentmaster-ask.ps1`, `timeout` 86400.
  Claude Code runs it BESIDE the open dialog; the PC dialog stays fully usable, and the first answer wins.
- The helper sends one request line over `\\.\pipe\agentmaster.<pid>.ask` (the hook pipe's twin) and waits for one reply
  line: a decision (it prints it; Claude Code takes it) or "{}" (nothing; the PC keeps the dialog).
- The service is the question registry's ACCEPTOR while its bot runs with topics on: a question of a live Claude session
  is taken; anything else hears "{}" at once. The tick makes the card (`_questionsTick`), and the card's own WATCH reads
  the transcript for the dialog's result: the phone's answer confirmed, or the PC's answer — which RELEASES the hook,
  since Claude Code does not end a hook whose dialog the PC answered. A card whose session ended releases it too; Stop
  releases every open one; a topic made again gets the card posted anew while it is open.

**The code:** `AskQuestion.h` (pure: the request, the composer, the decision lines, the card's model, steps, routing,
texts, buttons, the previews' sheet), `Messaging.Questions.cpp` (the service: the acceptor, `_questionsTick`, the card's
post / edit / watch, `_onQuestionTap`, `_takeQuestionText`), small hooks in `Messaging.cpp` (`_start` / `Stop` / the tick /
the mirror's question, tool-result and answer items) and `Messaging.Inbound.cpp` (the `q:` buttons first in
`_handleCallback`, typed text at the top of `_handleTopicMessage`, an edit of a held message), `HooksBridge.{h,cpp}`
(`AskRegistry`, `AskBridge`), `ClaudeSpawn.cpp` (`BuildAskHookScript`, the settings entry), `ClaudeInvisibleChars.cpp`
(the preview rules), `Engine.{h,cpp}` (`asks` + `askBridge`), `MessagingModels.h` (the notes in the answer item). Buttons
are `q:<card key>:<verb>[:<arg>]` (a random 10-character key per card): a button of an earlier run answers "This
question is no longer open here." and loses its keyboard.

**Logs** (hooks.log): `[ask] question pipe listening on …`; per request `[ask] <sid8> question open (request N); answerable
from Telegram` or `… question not taken here (the Telegram bot is off, or the session is not one of ours) …`;
`[ask] <sid8> request N: question card posted in its topic (k question(s)[, after the transcript's question])`;
`… answered from Telegram (a of n question(s) answered, m note(s), b bytes)`; `… sending -> answered from Telegram`,
`… open -> answered at the PC (the transcript's result)`, `… open -> closed (its session ended)`;
`[ask] <sid8> request N answered from Telegram (b bytes)` / `released to the PC (2 bytes)` from the pipe's worker; and
`[nav] remote telegram question <sid8> -> answered (…) | chat about this | own answer chars=N | note chars=N | a held
message queued as the next prompt`. The evening's change adds `… cancelled from Telegram (the PC's Esc: the turn ends)`,
`… replied from Telegram instead of answering (N chars)`, `… open -> Claude Code's idle timeout (the transcript's result)`
and `[nav] … -> cancelled | -> replied instead chars=N`. The words themselves never go to the log.

**Tests** (`tests/tests_ask.cpp`, `TestAskQuestion`): the composer against the probe's goldens (D, E, G), a plain pick,
Tct, an own answer, the note's trim, the bounds; the allow / deny lines; the preview rules; the request and its signature
against the mirror's question item; the answer item with its notes; the callback data, the routing, the steps, every
phase's text and buttons and the budget; the previews' sheet drawn into a real PNG; Chat about this; the settings entry and
the script; the ask pipe end to end (refused, answered, released, a helper that leaves, Stop). The evening's change adds
`TestAskTabs` (the NumSharp shape: four mixed tabs, their names and rows, the flow to the review, the composed answers, every
tab within the budget), `TestAskCancelAndReply` (the confirmation, the decline and reply lines, the timeout's words, the
new verbs), `TestAskLongContent` (the corpus maxima shortened, not dropped), the tick order, the review's text and
buttons, the three-way "what is this message?" and the transcript's `afkTimeoutMs` / `response` items.

**Check after the build** (each install, with its bot; a test message only with the user's go-ahead):
- A preview question from a session: the card rings once (not the sticky card too); a tap on an option answers; the PC's
  dialog closes, and the PC prints "Allowed by PermissionRequest hook"; the card reads ✅ Answered from Telegram.
- 📝 a note, then an option; 📝 a note, then 📨 Send the note alone; ✍️ an own answer on a plain question; a reply to the
  card; a plain message (the "what is this message?" question: My answer, A reply, The next prompt); 🖼 the picture;
  💬 Chat about this; ✖️ Cancel (asked first; then the PC's dialog closes and Claude stops).
- Several questions in one call: the tab row (▶ / ✓, 📨 Submit), a pick moving on, the review (its warning, Submit answers
  a of n); a multi-select tab (☐ / ☑ in tick order, ✍️ Add my own, ✅ Done ▶); how the tab row looks on the phone with
  four or five tabs.
- The PC answers first: the card reads Answered at the PC with the answer, and the helper process is gone within a tick
  (`Get-Process powershell` — no `agentmaster-ask.ps1` left); Esc at the PC: ⏹ closed at the PC.
- The bot off: no helper waits (a dialog closes no slower than before); a subagent's question: shown at the PC at once.

### 21.31 The main view says when a session's topic leaves as idle (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.31)

> The user's request (2026-10-19): "When session goes idle, I think (confirm) that the topic gets deleted. can we send a
> message in the all chat that <title> is idle."

**Confirmed: an idle session's topic is deleted** (D25, §5.2; `PlanTopicSync` plans the Delete, `_deleteTopic(…, "idle")`):
- A session that is Idle and not pinned gets the Idle card ("💤 leaves the list at 14:32 (/pin keeps it, /wake brings it
  back)"). One idle grace later the topic is DELETED with its messages, because Telegram cannot hide or close a topic of a
  private chat. The grace is `messagingIdleGraceMinutes` (default 10 min, 0–1440; 0 deletes at once), counted from the
  later of the moment the topic first saw the session Idle and the session's last activity (`IdleTopicLeavesAtMs`).
- A session gets Idle from "Waiting for you" (its timeout, default 60 min, once read), from Move to Idle, or from a restore
  that normalized it. "Waiting for you" alone never deletes a topic, and a pinned session's topic never leaves as idle.
- hooks.log on 2026-10-19: production deleted 18 topics as idle and 57 as closed (the tab closed); dev 1 and 66.

**What changed** (`MessagingModels.h`, `Messaging.cpp`):
- A topic deleted as idle (`_deleteTopic` with the reason "idle", and only when that call erased the record) joins a
  pending list, with the title and the color square its name showed (`IdleNoticeEntry`, `_idleNoticePending`).
- Each tick, right after the topic sync, `_flushIdleNotices` posts ONE silent line in the chat's MAIN VIEW ("All", no
  thread: where the pinned directory lives) once the deletes have settled: no topic has left for 10 s
  (`kIdleNoticeSettleMs`), or the oldest has waited 60 s (`kIdleNoticeMaxWaitMs`); `IdleNoticeDue`. A burst is normal after
  an app start: every topic whose grace ran out while the app was closed leaves then, at about one delete a second, and a
  line per session would flood the main view and the chat's ~20-a-minute budget.
- The line (`BuildIdleNoticeHtml`): for one session, "💤 🟧 Small telegram fixes is idle — its topic left the list. /idle in
  🔎 Search wakes it."; for several, "💤 3 sessions are idle — their topics left the list. /idle in 🔎 Search wakes them."
  and then one title per line, in the order the topics left, at most 20 (`kIdleNoticeMaxTitles`) and "… and N more" past
  them. Each title is a chip in its tab color's look (§21.15), with no link: its topic is gone. Logged `[msg] idle notice in
  the main view: N session(s) went idle (<ids>)`.
- The hint names 🔎 Search because the main view takes only /start and /help; `/idle` works in any topic and lists the
  idle tabs with [Wake n] / [Wake 📌 n] (Wake puts the session back to Waiting for you, and its topic comes back).
- The other reasons a topic leaves (a closed tab, a tab that is no Claude tab any more) post no line: the request was the
  idle one.
- The pending list is in memory only: a quit within the wait (at most 60 s) loses that one line.

**Tests** (`tests/tests_messaging.cpp`, `TestMessaging`, 10 checks): nothing pending tells nothing; one session is told after
the settle time, with its exact line and a chip in the rich form; a burst waits while it is still coming in and goes once
it has settled; a steady trickle goes at the latest after the max wait; several sessions: the count, the hint, one title
per line in order, at most 20 and "… and 10 more"; an empty title shows the short session id; a title is escaped; a clock
that went back counts as due.

**Check after the build** (each install, with its bot):
- Move a session to Idle at the PC and wait the grace: its topic goes, and about 10 s later the main view gets the silent
  line (hooks.log `[msg] topic deleted <id> (idle)`, then `[msg] idle notice in the main view: 1 session(s) went idle`).
- Restart the app after a while away: the topics whose grace ran out leave together, and the main view gets ONE line naming
  them.
- `/idle` in 🔎 Search, then Wake: the session's topic comes back.

**Open, for the user:**
- A [Wake] button on the line itself, which would save the detour through 🔎 Search.
- A line for a CLOSED tab's topic too (57 in production's log).

### 21.32 A file link that downloads the file — what Telegram allows (2026-10-19; RESEARCH ONLY, nothing built)

> **Names in §21.32–§21.32.4.** The owner's own domain is not published: `example.com` stands for BOTH the owner's
> Cloudflare zone and its hosted file-link name (one placeholder for the two), `catalog.example.com` / `vpn.example.com` /
> `*.example.com` for the zone's other names, `registry.example.com` for the homelab registry, and `192.168.1.x` for the
> home network's addresses. A sentence that seems to compare `example.com` with itself compares the zone with the hosted
> name. A user's own hosted address is set in the cog (§21.32.5).

> The user's request (2026-10-19): "The hyperlinks to a file should download that file when user clicks on the file name.
> Check if thats possible to do with telegram without sending a message with a file".

**Today.** Claude writes a file mention as a Markdown link to `file:///K:/…` (the user's own rule for every reply). The rich
path passes it to Telegram as it is (`TgPrepareRichMarkdown`), so the phone shows a hyperlink to a path on the PC, which
does nothing there. The classic HTML path keeps it as text: it makes an `<a>` only for `http(s)://` and `tg://`.

**What Telegram allows** (core.telegram.org, read 2026-10-19):
- A link in a message, or a URL button, is an `http(s)://` or `tg://` URL. Nothing in the Bot API puts a file on the phone
  from a tap except a message that carries the file, or a web page.
- `t.me/<bot>?start=<param>` (at most 64 base64url characters) shows a Start button, even in a chat that is started; a tap
  sends `/start <param>` from the user. The bot can answer with the file (`sendDocument`), but that is a message with a file.
- `answerCallbackQuery`'s `url` opens only a game or a `t.me/<bot>?start=…` link.
- A Mini App can call `Telegram.WebApp.downloadFile({url, file_name})` (Bot API 8.0+): Telegram shows its own native popup
  and downloads the file, with no message. The `url` must be HTTPS, and the server should send `Content-Disposition:
  attachment; filename="…"` and `Access-Control-Allow-Origin: https://web.telegram.org`. A bot's MAIN Mini App (set in
  @BotFather) opens from a plain text link `https://t.me/<bot>?startapp=<param>` (`&mode=compact` for a half-height sheet),
  the parameter reaching the page as `start_param`. The page itself must be an HTTPS URL.
- The phone loads the Mini App page and the file itself; Telegram does not fetch them for it. So the PC must serve the file
  where the phone can reach it.

**So it is possible without a file message, but only through a web server the phone can reach.** Two ways:
1. **A plain link** to the file on a server of ours. The text `Messaging.cpp` links to `https://<host>/f/<token>`; a tap
   opens the browser, which downloads the file. The simplest, and every client handles it. A plain `http://` link works on
   the LAN (no certificate). The token is the only key: anyone holding the link can fetch the file while it is valid.
2. **A Mini App link**, `https://t.me/<bot>?startapp=f_<token>`. A tap opens the bot's Mini App (compact), which calls
   `downloadFile`: Telegram's own download popup, and no browser. It needs HTTPS with a certificate the phone trusts, a Main
   Mini App per bot in @BotFather (dev and production), and a small page. It can also prove the tap came from the owner: the
   Mini App's `initData` is signed with the bot token, so the PC can check that its user is the paired owner.

**What either one needs** (a design, not built):
- A small HTTP(S) endpoint on the PC, in Agentmaster or behind the LAN reverse proxy that serves catalog.example.com
  (192.168.1.5): `GET /f/<token>` streams the file with the two headers above.
- A token per linked file, minted when the bot sends the message (the `file:///` link is rewritten to the endpoint or to
  the startapp link): random, mapped to that one path, expiring, persisted in `state.json` so links survive a restart.
  A path never appears in a URL.
- Reachability: this PC (192.168.1.17) serves nothing on ports 80 or 443 today, and the LAN services (catalog.example.com
  resolves to 192.168.1.5) are LAN and VPN only. A link would work on the home network or the VPN, not on mobile data
  without the VPN. Opening it to the internet (a tunnel) would let anyone holding a link fetch a file from the PC.
- No 50 MB limit: the file never goes through Telegram.

**The fallback with no server:** `t.me/<bot>?start=f_<token>`. A tap shows Start, and the bot answers with the file as a
document. It works anywhere and needs nothing else, but it is a message with a file, posted at the bottom of the topic.

**Decisions for the user:** way 1, way 2 or the fallback; where the endpoint runs (Agentmaster's own listener on the LAN, or
behind 192.168.1.5's proxy under a example.com name); how long a link stays valid.

### 21.32.1 `example.com`: who answers a file link (2026-10-19; DESIGN ONLY, the owner's decisions open)

**Superseded in part by §21.32.2** (the owner's second round, the same day): its proposal and its four modes gave way to a
LAN listener and a hosted `example.com` behind Cloudflare; the checked facts, the link template and the request engine
below still hold.

> The user (2026-10-19): "Lets do example.com (first cc is claude code) But how will example.com be linked to the telegram
> message via agentmaster? does agentmaster host or rely on user to provide a template in settings that has %FILENAME% or
> %PATH% and anything really needed and any segements or ext and thus user can configure how to reach his webserver.
> Support also headers we need to send in the request. have choice like a webhook, GET or POST with body and so on Answer
> the missing parts first. In K:/source/fastrun we can host a program here but thats if we rely on user to host. What if
> we provide both our hosting or hosted. What are the optionals"

**Checked on 2026-10-19 (read-only):**
- **The name.** `example.com` is a Cloudflare zone. `catalog.example.com` exists only in the LAN DNS (a Technitium zone for exactly
  that name, an A record to Caddy on CT 104, 192.168.1.5); public DNS has nothing for it, by the homelab's rule that
  nothing at home listens on the internet. `example.com` resolves nowhere yet.
- **The certificate.** Caddy serves the `*.example.com` names with a Let's Encrypt wildcard (`CN=*.example.com`, issuer YE1, a
  chain to ISRG Root X1), so a phone trusts `example.com` with nothing installed.
- **The route already exists.** `catalog.example.com` has the shape a server in Agentmaster would have: `catalog-service.exe`
  on this PC listens on `192.168.1.17:32593`, a Windows firewall rule admits only Caddy's host, and Caddy's block is
  `import sysd_tls` + `reverse_proxy 192.168.1.17:32593` (`K:\source\proxmox\caddy\Caddyfile`; the steps: the sysd
  skill's `references/operations.md` §12).
- **The gate.** `sysd_tls` carries the sysd gate. A request from the LAN needs nothing; a request through the sysd VPN
  (NATed to 192.168.1.71) gets 403 unless the client shows a listed **access certificate** (`client_auth mode request`,
  decided for each request by `gate.caddy`).
- **Telegram's Android app** (its source, DrKLO/Telegram `master`):
  - It never answers a client-certificate request: GitHub's code search finds no `onReceivedClientCertRequest` in it, so
    its in-app browser and its Mini Apps reach a site without a certificate.
  - Its in-app browser downloads a plain link: on a `Content-Disposition: attachment` answer (`setDownloadListener`,
    `ui/web/BotWebViewContainer.java`) it gives the URL to Android's **DownloadManager**, which fetches it AGAIN, with no
    cookie and no certificate, and names the file after the URL's last path segment when that has an extension. A file
    over the auto-download size asks first.
  - A Mini App's `downloadFile` is first checked by Telegram's servers (`bots.checkDownloadFileParams` with the bot, the
    URL and the file name; the popup shows only on `true`); then `ui/bots/BotDownloads.java` reads the size with one `GET`
    and gives the URL to DownloadManager. Whether the server check accepts a name that only the LAN resolves is not known:
    to try.
- **fastrun** (the homelab's k3s runner, `K:\source\fastrun`): an app (an image or a Dockerfile build) serves a port of
  2101–2199 behind a Caddy name, starting on the first connection and stopping when idle. It keeps no file (an instance's
  disk is memory and goes with the instance; state lives in a ConfigMap of at most 1 MiB), and it has no public address.
- **Storage in the homelab:** the QNAP NAS only (SMB; its RAID was offline from 2026-10-07 to 10-17). No object store.
- **Link previews:** the HTML sends turn them off (`link_preview_options.is_disabled`); the rich send sets nothing. Telegram's
  preview fetcher cannot reach a LAN-only name, but a public name later would need previews off on every send.

**Where a tap downloads, with the gate as it is:**

| The phone | Plain link, Telegram's in-app browser | Plain link, Chrome or Brave | Mini App `downloadFile` |
|---|---|---|---|
| On the home Wi-Fi | works (DownloadManager) | works | only if Telegram's server check accepts the URL |
| Away, on the sysd VPN | 403: no certificate | works: Android asks "Select certificate" once per host and browser run | 403: DownloadManager shows no certificate |
| Away, no VPN | no: the name resolves only in the LAN DNS | no | no |

For Telegram's own downloads to work through the VPN, the `example.com` block would leave the gate out (a TLS snippet
without `gate.caddy`), the link's own key standing in for the access certificate. That loosens a sysd rule: the owner's
call.

**The missing parts.**
- **How a link reaches the message.** Agentmaster rewrites each file link while the bot builds the message: Claude's
  `[report.md](file:///K:/x/report.md)` becomes `[report.md](https://example.com/f/<key>/report.md)`, the text unchanged.
  The name lives only in a setting (the link template); the LAN DNS and Caddy map it to whatever answers. Proposed: only an
  existing regular file is linked (no folder), only under the allowed folders, and never one that looks like a secret
  (`.env`, `*.pem`, `*.key`, `*.pfx`, a `secrets` or `.ssh` folder, the sysd secrets folder). The history replay (§21.9)
  rewrites the same way.
- **The bytes are on this PC, so a template moves nothing.** Whatever answers `example.com` gets the file either at the tap
  (**pull**: a program on this PC serves it, so the PC must be on) or when the bot posts the message (**push**: Agentmaster
  sends a copy, which the server must store). There is no third way: a template for the owner's own server still needs
  one of the two.
- **The key.** A link in a chat is a bearer key: whoever holds the message can download while it is valid, so the URL
  never carries the authority as a bare path. Either a random token in `state.json` (one link can be revoked; short
  enough for a Mini App's `startapp`, at most 64 characters) or a SEALED key: the path, the expiry and the file's size and
  time encrypted and signed with a key that only Agentmaster holds (Credential Manager). A sealed key needs no storage (the
  history replay mints thousands) and survives restarts, but it is too long for `startapp`, and replacing the key ends
  every such link. Either kind serves every fetch until it expires: one tap fetches the URL two or three times.
- **Snapshot or live.** Pull serves the file as it is at the tap (changed or gone since: answer 410, or serve the new
  one); push serves the copy of the post time.
- **What a listener in Agentmaster needs:** a plain Winsock listener (`http.sys` would need an administrator's URL
  reservation), a port of its own per install (dev and production run apart; a second name or a path prefix for dev), and
  a firewall rule that admits only Caddy (an administrator, once, like the catalog's `catalog-32593`). TLS stays Caddy's.

**The options.**

| # | Mode | What answers `example.com` | Bytes | PC off | Agentmaster | The owner's side |
|---|---|---|---|---|---|---|
| 1 | **Built-in** ("our hosting") | a listener in Agentmaster, behind Caddy | pull | fails | listener, rewrite, keys | the DNS zone, the Caddy block, the firewall rule (the catalog's steps) |
| 2 | **Relay** | the owner's server (e.g. a fastrun app), fetching from mode 1's listener | pull | fails | mode 1, its firewall rule admitting the relay | the relay: the Mini App page, an owner check through `initData`, logs |
| 3 | **Upload** ("hosted") | the owner's server, from its copy | push | works | the request engine below | storage: none in fastrun; the NAS or a new store |
| 4 | **Link only** | the owner's server, reading the file itself (a share of the folder) | none | as that server | the template with `%SIG%` | the files, and a check of `%SIG%` |

"Both" is one setting with these modes (Off, Built-in, Relay, Upload, Link only) over the same rewrite; modes 2 to 4
share the template and the request engine, and mode 2 reuses mode 1's listener.

**The link template** (every mode): a URL with placeholders, each encoded for its place (a path segment, a query value).
- `%KEY%` the link's key; `%FILENAME%` the name with its extension; `%NAME%` without it; `%EXT%` the extension; `%PATH%`
  the whole path as one encoded value (for a query); `%PATHSEG%` the path as encoded segments (`K/source/x/report.md`);
  `%DIR%`; `%RELPATH%` the path under the session's folder; `%SIZE%`; `%MTIME%`; `%SHA256%` (read only when the template
  names it); `%MIME%`; `%EXP%` the expiry (Unix seconds); `%SIG%` an HMAC-SHA256 over the method, the path and `%EXP%`
  with a shared key (Credential Manager); `%SESSION%`, `%TOPIC%`, `%BOT%`, `%INSTALL%` (release or dev).
- A path placeholder in the link is allowed only with `%SIG%` and `%EXP%` (mode 4): else the URL alone would open any file
  of the PC. It also shows the path to whoever sees the link (Telegram already does: today's `file:///` URL is in the
  message).
- Mode 1's default: `https://example.com/f/%KEY%/%FILENAME%` (the name last, so Telegram's in-app browser names the
  download after it).

**The request engine** (modes 2 to 4: what Agentmaster sends to the owner's server, and when):
- **Method:** `GET` (the values in the query string, no body), `POST`, `PUT` or `PATCH`; `DELETE` when a link expires or
  is revoked.
- **URL and headers** as templates (`Authorization: Bearer %SECRET:<name>%`, `X-File-Name: %FILENAME%`). A
  `%SECRET:<name>%` comes from Credential Manager, in headers and bodies only, never in a link. A CR or LF in a header
  value is refused.
- **Body:** none; the raw file (`Content-Type: %MIME%`); multipart (the file and fields); JSON from a template
  (`%CONTENT_BASE64%`, small files only); form fields.
- **Webhook:** the JSON form of an event, signed like GitHub's (`X-Agentmaster-Signature: sha256=<HMAC of the body>`):
  `file.linked` (key, name, size, SHA-256, expiry, session, topic), `file.expired`, `file.revoked`. For a relay that wants
  to know a key before its first tap (mode 2), or a server that reads the files itself (mode 4).
- **When:** in the background after the message (its link works once the upload lands) or before it (the message waits);
  retries with backoff, a timeout, a size cap.
- **The link** from the template, or from the answer (a JSON field such as `url`, or the `Location` header).

**fastrun.** It fits mode 2: a relay app on a free port of 2101–2199 behind `example.com` (`--warm frozen` for an instant
first byte), which can host the Mini App page and check `initData`, with the bot token as a k8s Secret (today the tokens
live only in Credential Manager on this PC). It does not fit mode 3 without a store behind it, since it keeps no file, and
it reaches no farther than mode 1: the same LAN DNS and the same gate.

**Proposed** (the owner decides): mode 1 first, with sealed keys valid 30 days, a size cap, the allowed folders and the
secret patterns; the template and the request engine built so modes 2 to 4 can follow without changing the rewrite; the
Mini App only after its server check is tried with a LAN name. **Open:** which modes; the gate on `example.com` (kept:
Telegram's own downloads work at home only, Chrome or Brave also through the VPN; left out: everything works through the
VPN, the link's key the only check); the lifetime; snapshot or live; which folders may be linked.

### 21.32.2 The plan, second round: a LAN listener, and `example.com` through Cloudflare (2026-10-19; DESIGN ONLY, decisions open)

> The user (2026-10-19, "Still planning.."): "Have the self-hosted to listen to lan and provide in settings the urls we
> listen to in a dropdown" — "Also example.com will only require mtls and is going to still go through cloudflare and not
> to my network directly. The hosted service will require the session id hash in custom hash to serve as the key to the
> session. In K:/source/proxmox/CLAUDE.md we have more info" — "This download mechanism is explicitly for MESSAGING and as
> we only support telegram, eplicitly telegram for now."

This replaces §21.32.1's proposal (`example.com` as a LAN-only name behind Caddy) and its four modes with two. §21.32.1's
checked facts, link template and request engine still hold. **Superseded in part by §21.32.3** (the third round, the same
day): H1 chosen, one open download pattern instead of mTLS, a custom SHA-256 instead of the HMAC, `/download`.

**The decisions so far.**
- **Telegram only.** The file links are a part of the Telegram service: the settings sit in the cog's Messaging tab, the
  rewrite runs in the Telegram message builders only (live posts, the history replay, the Search answers), the keys are
  minted for the topic's session, and the listener runs only while the bot runs.
- **Self-hosted = a listener in Agentmaster on the LAN.** The tab lists the URLs it listens on in a dropdown; the one
  picked is the base of every link.
- **Hosted = `example.com` through Cloudflare, mTLS only.** A public name of the Cloudflare zone, checked at the edge for the
  sysd access certificate (no Access sign-in), that reaches home only through Cloudflare, never straight into the LAN. The
  hosted service takes a custom hash of the session id as the key to that session.

**Self-hosted, what follows** (Telegram Android's source and AOSP's DownloadProvider, read 2026-10-19):
- Telegram allows plain `http://` (`android:usesCleartextTraffic="true"`), so its in-app browser loads a LAN URL, and the
  DownloadManager it hands the download to fetches it too (DownloadManager applies the asking app's cleartext rule,
  `DownloadThread.java`).
- So a tap works inside Telegram on the home Wi-Fi and through the sysd VPN (the owner's grant reaches the whole LAN; VPN
  users arrive from 192.168.1.71), with no certificate: the network and the link's key are the checks. Without the VPN,
  away from home, no link works.
- **The dropdown.** The listener binds each LAN IPv4 address of an interface that is up (never loopback or link-local;
  WSL, Hyper-V and VPN adapters marked as such) and lists `http://<address>:<port>/` for each, plus the PC's name when the
  LAN DNS resolves it. The pick is the links' base; a pick whose address is gone (a new DHCP lease) shows as stale. Each
  install has its own port (dev and production run side by side).
- **The firewall.** One inbound rule for that port from the LAN (192.168.1.0/24 holds the VPN's .71), made once by an
  administrator. A rule by PORT, not by program path: the layout folder changes at every swap (`Release` ↔ `Release-B`).
- **The link:** `http://192.168.1.17:<port>/f/%KEY%/%FILENAME%` (the name last: the in-app browser names the download
  after the URL's last segment).

**Hosted, what follows.**
- **Telegram cannot pass an mTLS check.** Its in-app browser, its DownloadManager hand-off and a Mini App's `downloadFile`
  never present a client certificate (§21.32.1), so Cloudflare blocks each of them. The phone needs one setting, once:
  Telegram → Settings → Chat Settings → **Web Browser** → **Don’t open in-app** → **Add Website** → `example.com` ("These sites
  will always be opened in external browser"; a subdomain matches its parent; the list is kept with the account's
  browser settings). A tap then opens Chrome or Brave, which asks for the access certificate once per site and browser
  run, and downloads. The Mini App way is out under mTLS.
- **The zone's rules apply** (`K:\source\proxmox\CLAUDE.md` §5.9, the sysd skill's architecture): the post-quantum guard
  (a ClientHello under 1200 bytes is blocked; Chrome and Brave pass), Israel only, the hosts rule (it admits `example.com` and
  `vpn.example.com` only, so `example.com` must be added), the certificate rule, and the Managed Challenge (to leave out for
  `example.com`: "only mtls"). The Free zone's 5 custom rules are all in use, so this is an edit of existing rules
  (`sysd/cloudflare/10-zone.sh`), the owner's.
- **Where the hosted service runs, and where the bytes come from** ("not to my network directly" reads two ways):
  - **H1, a tunnel home:** Cloudflare → a tunnel → the service at home (a fastrun app, or Caddy alone) → the file PULLED from
    the self-hosted listener over the LAN. The PC must be on; nothing is stored. The homelab side is
    `sysd/gateway-design.md`'s third tunnel and its connector container (design only), or a tunnel for this one name.
  - **H2, nothing at home:** a Cloudflare Worker on `example.com` with an R2 bucket. Agentmaster UPLOADS each linked file when
    the bot posts (§21.32.1's request engine: `PUT` or `POST`, a header with a secret from Credential Manager), and the
    Worker serves it from R2; it works while the PC is off, and the edge rules guard the Worker's route like any request.
    Free: R2 10 GB-month, 1 million writes and 10 million reads a month, no egress fee; Workers 100,000 requests a day for
    the whole account (shared with `mail-gate` and the other scripts) at 10 ms of CPU each; a request body of at most
    100 MB on the Free plan, so a larger file needs a multipart upload or is not linked.
  - fastrun fits H1 only: it keeps no file.
- **The session key:** `%SESSIONKEY%` = a keyed hash of the session id — HMAC-SHA256 with a secret that Agentmaster
  (Credential Manager) and the hosted service share, base64url, cut to 22 characters (132 bits). A plain hash would be no
  key: anyone who knows the session id could compute it, and session ids are printed in many places (hooks.log, the CLI,
  the Sessions page, the bot's own answers). The key opens that one session; a per-file part beside it keeps a leaked link
  to one file: `https://example.com/s/%SESSIONKEY%/%KEY%/%FILENAME%`. Replacing the secret ends every hosted link.
- **What the hosted service checks:** the key's form, then a signature that it can verify alone (`%SIG%`: HMAC over the
  path and `%EXP%` with the shared secret) before it reads its store or asks the PC; in H1 the PC's listener checks the
  keys again.

**Open (the owner's):**
- **"Custom hash":** the keyed HMAC above, or a hash defined in the tab (algorithm, salt, length)?
- **H1 or H2:** where the hosted service runs and how it gets the file.
- **One link or two:** with both modes on, the file name links to the hosted URL and a small LAN link follows it — or one
  mode per install?
- The lifetime, the size cap, the allowed folders, snapshot or live (§21.32.1).

### 21.32.3 The plan, third round: H1, one open download pattern instead of mTLS, a custom SHA-256, `/download` (2026-10-19; DESIGN ONLY, decisions open)

> The user (2026-10-19, "Still planning"): "The example.com must require mtls ceritficate as the gateway requires. but the
> user doesnt need to go through the gateway" — "We go we H1" — "Simplify, no hmac, use just a custom modified sha256 on
> both sides so we have custom cryptography." — "Instead of mtls, cloudflare will only open
> example.com/station-homepc/{sessionid-hash}/<exact-path> any other request to a wrong url shall not pass cloudflare, if
> possible, incl the hash correct characters." — "Make sure that /download will also use this mechanism of delivery with
> option of telegram-upload via that endpoint anyways if possible"

Read as: `example.com` keeps the gateway's rule (no URL without the access certificate) except ONE open pattern, the
download URL, which needs no certificate; every other URL of the name is refused at Cloudflare's edge. This replaces
§21.32.2's mTLS-only hosting, its HMAC key and its per-file key; §21.32.2's Telegram-only scope and the self-hosted mode
with its dropdown stay.

**The link, one shape for both modes:** `<base>/station-<station>/<hash>/<exact path>`.
- `<base>`: `https://example.com` (hosted, H1) or a LAN URL from the dropdown (self-hosted).
- `<station>`: this PC in the path, `homepc` by default (a setting; dev gets its own name, e.g. `homepc-dev`, and its own
  port).
- `<hash>`: the session's key, 64 lowercase hex characters (below).
- `<exact path>`: the file's own path, the drive as its first segment, each segment percent-encoded:
  `K:\source\x\report.md` → `/K/source/x/report.md` (the name last: Telegram's in-app browser names the download after
  it).

**The hash: a custom SHA-256** (the user's "no hmac"):
- SHA-256 (`AgentMaster/Sha256.h`) with its eight initial hash words replaced by the eight words of a 32-byte secret; the
  input `<station>:<session id>`; the output 64 lowercase hex characters.
- ⚠ **The repository is public** (github.com/Nucs/Agentmaster), so the change to SHA-256 cannot be the secret: anyone can
  read it. The secret is the eight words, kept in Credential Manager (Generate and Copy in the tab; Copy for any second side
  that must compute the same hash). With known initial words, anyone who sees a session id (hooks.log, the CLI, the
  Sessions page, the bot's own answers) could compute that session's key.
- It is as strong as SHA-256 while the secret stays secret. Replacing the secret ends every link. Length extension gains
  nothing: the listener accepts only the hashes of its own sessions (a map from each session's hash to its id).
- "Both sides" in H1 are the bot, which computes a link's hash, and the listener, which builds the map; nothing else
  needs it.

**What the listener serves** (the one place that knows the sessions):
- The hash must be one of its sessions' hashes, and the path one that the bot LINKED in that session: the rewrite and
  `/download` add each linked path to the session's linked set (persisted). Otherwise one link would open any file of the
  PC by editing its URL. A path that is not a regular file, lies outside the allowed folders or looks like a secret is
  never linked (§21.32.1).
- GET and HEAD only; the file streamed with `Content-Disposition: attachment; filename*=UTF-8''<name>`, its
  `Content-Length`, and no caching.

**Cloudflare's edge** (the Free zone; Cloudflare's rules-language docs, read 2026-10-19):
- Regular expressions (`matches`) need a Business or Enterprise plan, and a wildcard pattern knows only `*`. But
  `substring`, `len`, `remove_bytes` and `starts_with` carry no plan note, and `remove_bytes` deletes every listed byte
  (the docs' example turns `www.cloudflare.com` into `cloudflarecom` with `"\x2e\x77"`). So the edge can check the hash's
  length and characters with no regular expression. The pattern D, a draft for Cloudflare's rule editor to validate
  (`/station-homepc/` is 16 bytes, the hash bytes 16 to 79):

  ```
  http.host eq "example.com"
  and http.request.method in {"GET" "HEAD"}
  and starts_with(http.request.uri.path, "/station-homepc/")
  and len(http.request.uri.path) gt 81
  and substring(http.request.uri.path, 80, 81) eq "/"
  and len(remove_bytes(substring(http.request.uri.path, 16, 80), "0123456789abcdef")) eq 0
  and http.request.uri.query eq ""
  ```

- The zone's 5 custom rules are all in use, so D goes into existing ones: the hosts rule blocks `example.com` unless D
  holds (that opens the name AND refuses every other URL of it at the edge); the certificate rule and the Managed
  Challenge skip D; the Israel rule stays. The post-quantum guard: below.
- A well-formed but WRONG hash still passes the edge: the edge cannot know the sessions (a rule's `sha256()` is an
  Enterprise add-on), so the listener answers it 404 at home. Only real hashes past the edge would take a Worker on
  `example.com` with a KV list of the valid hashes (Agentmaster writes one per new session; KV Free allows 1,000 writes a
  day), and every request would then count against the account's 100,000 Worker requests a day. Optional.

**H1, the route home:**
- A tunnel for `example.com` whose connector runs in a container of its own (the sysd rule for connectors: not CT 104, and
  not this workstation, whose tunnels the owner took down on purpose). Its ingress sends `example.com` with the path
  regex `^/station-homepc/[0-9a-f]{64}/` to `http://192.168.1.17:<port>` and everything else to `http_status:404`
  (cloudflared matches an ingress path by regular expression, so the exact check repeats at home). One station needs no
  relay program; another station is one more ingress line.
- The PC's firewall admits the listener's port from the connector's address (and from the LAN for the self-hosted mode),
  by port, not by program path (§21.32.2).
- No Technitium zone for `example.com`: the LAN resolves it publicly and goes out through Cloudflare and back, so a hosted
  link works at home too.

**The post-quantum guard and Telegram's downloads:**
- The zone blocks a ClientHello under 1200 bytes, i.e. one without a post-quantum key share. Telegram's in-app browser is
  Android System WebView (Chromium), whose TLS offers X25519MLKEM768 by default since Chrome 131. But an attachment goes to
  Android's DownloadManager, which uses the platform TLS (Conscrypt): a hands-on test of April 2026 found the platform TLS
  without a post-quantum key exchange even on the Android 17 beta (thinglab.org: WebView apps worked against a server that
  demands it, apps on the platform stack did not), and an article of August 2026 says it ships through a Play system update
  but cites nothing. So: to test once on the phone when the route exists (a tap on a hosted link; a block shows in
  Cloudflare's security events).
- If the platform TLS fails the guard: (a) `example.com` on Telegram's "Don’t open in-app" list (§21.32.2), so Chrome or Brave
  downloads with its own post-quantum TLS (and no certificate prompt now: D needs none); (b) D exempt from the guard, one
  exception to the owner's rule "everything public-facing is post-quantum protected"; or (c) a text file served inline
  instead of as an attachment (WebView fetches it), an attachment only for the rest.

**`/download`** (new, in a session's topic):
- `/download <path>` (absolute, or under the session's folder) answers with the file's link through the same resolver as
  the rewrite: the same checks, and the path added to the session's linked set. A **📤 Send as file** button under the
  answer uploads the file from the PC (`sendDocument`, multipart, at most 50 MB, any type — Screen Image's document path).
- "Telegram upload via that endpoint" — `sendDocument` given the hosted URL, Telegram's servers fetching it — is narrow:
  the Bot API sends a document by URL "only for .PDF and .ZIP files", at most 20 MB, and Telegram's servers come from
  outside Israel, so D would have to open to every country (and probably skip the post-quantum guard). Not proposed: the
  button's upload reads the file through the same resolver, so the delivery checks are the same.
- A folder is refused (a zip is a later option); a bare `/download` lists the session's linked files as buttons
  (proposal).

**Open (the owner's):** the reading of "the user doesnt need to go through the gateway"; the post-quantum test and the
fallback if it fails; the Worker for exact hashes (optional); a link's lifetime (a session's hash never expires: prune the
linked set of a session closed for N days?); one link (hosted when on, else LAN) or two; the station names of dev and
production. (As built: §21.32.4.)

### 21.32.4 File links as built: downloads through the hosted address or the home network (2026-10-20; the Agentmaster half in production since 0.8.0.0 and dev since 0.0.1.33; the route home LIVE)

> The user (2026-10-20): "Implement and host using fastrun and the tunnel on this machine".

**What the user sees** (once a build holds it and FILE LINKS is on):
- Every `[name](file:///K:/…)` link in Claude's own text — its replies, remarks and plans (`TopicItemKind::Text` /
  `Plan`), live and in a topic's history replay alike — to a file that exists, is no folder, looks like no secret and lies
  in no excluded folder becomes `<base>/station-<station>/<session key>/<encoded path>`. Telegram shows an ordinary link;
  a tap downloads the file (it is sent as an attachment). Every other link, a link inside code, and a file that fails a
  check stay as Claude wrote them. The user's own prompts are never touched (the mirror matches them against the queue).
- `/download <path>` in a session's topic (absolute, a `file:///` URL, or relative to the session's folder — claude's own
  process folder, else the launch folder) answers with the file's name and size, a ⬇ Download link, the path, and a
  **📤 Send as file** button: the bot reads the file again (still there, still allowed, at most 50 MB) on a worker thread
  and uploads it as a document. A bare `/download`, a folder, a secret, an excluded or a missing file is answered with the
  reason. In the 🔎 Search topic it says that it works in a session's topic.
- A link lives **30 days after Claude last mentioned the file** (a new mention renews it), at most 4,000 files a session.
  Telegram's "send by URL" is not used: the Bot API takes a document by URL only as a PDF or ZIP of at most 20 MB, and
  Telegram's servers would fail the Israel rule anyway (§21.32.3), so the upload goes from the PC.

**The chain:**
- Hosted: the phone → Cloudflare's edge on `example.com` (rule 1 lets through only `GET`/`HEAD`
  `/station-<a listed station>/<64 lowercase hex>/<path>` with no query; rule 2: Israel and the post-quantum guard) → the
  tunnel `sysd-cc` (its connector is the Windows service `SysdCcTunnel` on this workstation, post-quantum QUIC) → the
  fastrun app `cc-relay` on the home cluster (nginx; the same shape checked again by a regular expression; a station →
  address map) → the station's server: Agentmaster's own, on `192.168.1.17`.
- On the home network: the phone goes straight to one of the PC's private addresses (the cog's dropdown).
- **Deviation from §21.32.3:** the plan put the connector in a container of its own and the tunnel's ingress straight to
  the PC. The owner said "using fastrun and the tunnel on this machine": the connector is a service on this PC, and the
  fastrun relay sits between — a new station is one `STATIONS` entry (and one name in `SYSD_CC_STATIONS`), not an ingress
  line, and a station that is down answers 503 "the station is offline" instead of a tunnel error.

**The session key** (as §21.32.3): SHA-256 whose eight initial words are the 32-byte secret's big-endian words
(`Sha256.h` `Sha256WithInitialState`), over `lower(station) + ":" + lower(session id)`, as 64 lowercase hex characters
(`FileLinkSessionHash`). The secret lives in Windows Credential Manager under
`Agentmaster:messaging:telegram-filelinks:<profile folder leaf>` (one per install, like the bot token), made from the system
RNG the first time file links run (`LoadOrCreateFileLinkSecret`); it is never in a file or a log. Not built from the plan:
Generate / Copy buttons (in H1 no second side computes keys). To void every link: delete that credential and restart the
bot (the station counts too: a new station name voids every link of the old one).

**What the server serves** (`MessagingFileServer.{h,cpp}`, `FileLinkServer`; one per install while the bot runs and file
links are on — release: station `homepc`, port 32594; dev: `homepc-dev`, 32595):
- Binds `0.0.0.0:<port>` exclusively; answers loopback and private (RFC 1918) peers only; at most 24 connections (503
  beyond); a 15 s read and a 60 s write timeout; `GET` and `HEAD` only (405); `/healthz`; one URL shape (anything else 404).
- The service's authorizer (`_filesAuthorize`): the station is this install's; the key is one of its sessions' (the map is
  rebuilt from the linked set at every start, so links survive a restart); the path is in that session's linked set and
  not expired; the name and folder rules still pass (a folder excluded later counts).
- Then the server opens the file sharing every mode, refuses a handle that is not a disk file (a device), re-checks the
  FINAL path (a symlink into a secret or an excluded folder, or a path Windows cannot name) and streams it:
  `Content-Disposition: attachment` (an ASCII name and the exact UTF-8 one), `Range` (206 / 416), `no-store`, `nosniff`,
  `noindex`, `no-referrer`.
- One hooks.log line per request: `[file-link] <status> <method> <station> <key8> "<name>" …, session <id8> from <peer>
  (for <Cf-Connecting-Ip>)`, and a summary every 10 minutes of the links made and kept.

**Never linked:** a name or folder that looks like a secret (`LooksLikeSecretFile`: `.env*`, keys and certificates,
tokens, credentials files, `.ssh`, `.aws`, `.kube`, `~\.config\sysd`, `.claude.json`, …), the cog's excluded folders, a UNC
share or relative path, a climb, an escaped separator, a stream name, a reserved device name (`COM1`, `nul.txt`), and a
segment that ends in a dot or a space (Win32 strips it: `key.pem.` would open `key.pem`).

**The settings** (`AppSettings`, `settings.json`; the cog's Messaging tab ▸ FILE LINKS, applied live by `Apply` — a new
port moves the server): `messagingFileLinksMode` (`off` | `lan` | `hosted`, default `off`), `messagingFileLinkStation`
(`""` = the install's default), `messagingFileLinkPort` (0 = the default), `messagingFileLinkLanBase` (`""` = the first
private address; the dropdown lists the PC's private addresses, physical adapters first, and its name),
`messagingFileLinkHostedBase` (`""` = `https://example.com`, a PLACEHOLDER that reaches nothing — every hosted install
names its own address, the owner's two installs included; only `http(s)://` and URL-safe characters are taken), and
`messagingFileLinksExclude` (one folder per line). The cog previews a link's shape, says what in a box is not valid (the
placeholder too), and shows the service's status line (`FileLinksStatusText`). The third mode reads "Through your hosted
address (anywhere)", and the section's texts name no infrastructure of the owner's.

**State:** `<profile>\messaging\telegram\filelinks.json` (`{"v":1,"sessions":{"<id>":[["<path>",<ms>],…]}}`), written at
most every 10 s when it changed, at Stop and at the app's last window; pruned hourly. Read once per process; a damaged file
starts the set empty (kept on disk until the next save).

**The code:** `MessagingFileLinks.h` (pure rules), `MessagingFileServer.{h,cpp}` (the server, the secret, the addresses),
`Messaging.Files.cpp` (the service's half: three locks in one order — the lifecycle, the save, the data — the server never
stopped under the data lock its threads take), the hooks in `Messaging.cpp` (Apply, start, Stop, the app's last window, the
tick, the mirror, the history) and `Messaging.Inbound.cpp` (`/download`, the `dl:` button), the cog
(`AgentManagerContent.Settings.cpp`), and `TelegramApi.cpp`: a body's send timeout now grows with its size (30 s, or the
body at 256 KB/s — 50 MB gets ~205 s).

**The infrastructure** (K:\source\proxmox, LIVE since 2026-10-20; `cc-sysd/README.md`):
- `sysd/cloudflare/10-zone.sh`: `SYSD_CC=on` (default), `SYSD_CC_STATIONS="homepc homepc-dev"`, `SYSD_CC_PQ_GUARD=on`.
  Rule 1's expression per station uses `starts_with`, `len`, `substring` and `remove_bytes` (no regular expression on
  the Free plan); the cache rule includes `example.com`.
- `sysd/cloudflare/45-cc-tunnel.sh`: the tunnel `sysd-cc`, its ingress (`example.com` with the path regex →
  `http://192.168.1.152:2104`, everything else 404), the connector token (the secrets folder) and the DNS record.
- `cc-sysd/relay/` + `cc-sysd/deploy.sh`: the fastrun app `cc-relay` (nginx 1.30.6, user 65532, a read-only root; port
  2104 on k3s-node-2 and k3s-node-1; `STATIONS=homepc=192.168.1.17:32594,homepc-dev=192.168.1.17:32595`); `--next`
  deploys a test copy `cc-relay-next` on 2181.
- `cc-sysd/workstation/install-connector.ps1`: the service `SysdCcTunnel` (cloudflared `--post-quantum`; its token in
  `C:\ProgramData\SysdCc\private`, readable by SYSTEM and Administrators only).
- `cc-sysd/workstation/agentmaster-firewall.ps1`: inbound rules for `Agentmaster.exe` of the four layout folders
  (`Q:\agentmaster-layouts\Release`, `Release-B`, `Debug`, `Debug-B`), TCP 32594-32595 from `192.168.1.0/24` only. A rule
  per PROGRAM is what keeps this workstation's "allow access?" prompt away (NotifyOnListen); the server's own peer check is
  the second fence.

**Checked (2026-10-20, with a stand-in station program in Agentmaster's place — the app is not built yet):**
- Through Cloudflare with OpenSSL 3.5.7: a post-quantum handshake (X25519MLKEM768) → 200 with the file; a classical one →
  403 (the guard); an uppercase key character, a short key, an unknown station, a query, the root → 403 at the edge; a
  well-formed wrong key → 404 from the station, which logged the client's real address (`Cf-Connecting-Ip`); the door
  (`example.com`) unchanged (403 without a certificate); `deploy.sh all --check`: 34 of 34.
- The relay alone (a container, read-only, user 65532): 200, HEAD, 206; 404 for an unknown station, an uppercase key or
  another path; 403 for POST; 503 with the station off. Both k3s workers reach the PC's port.
- The m5 suite, `TestMessagingFiles`: the key against an INDEPENDENT SHA-256's answers (pure Python, checked against
  hashlib with the standard words), every path rule, the rewrite, the linked set, the server end to end on loopback (whole,
  HEAD, a range, every refusal, a "secret" final path, the totals, a stop and a restart, a port in use) and the secret on a
  scratch credential: 9,267 checks, the 3 known TestTaskbarBadge failures only. `/Zs` of 31 TerminalApp translation units
  with the app's recorded flags, the CLI's `Persistence.cpp` at `/W4 /WX`.

**Open:**
- **On the phone:** does Android's DownloadManager (the platform TLS) pass the post-quantum guard? A tap on a hosted link;
  a block shows in Cloudflare's security events. The fallbacks: `example.com` on Telegram's "Don't open in-app" list (Chrome
  downloads with its own post-quantum TLS), or `SYSD_CC_PQ_GUARD=off` (the download links only; Israel stays).
- The tunnel's ingress names one relay node (192.168.1.152): while k3s-node-2 is down, hosted links fail (the relay also
  runs on .151).
- A layout outside the four folders has no firewall rule (its first listen asks).
- ⚠ **The build must PURGE:** `SessionModels.h` changed (`AppSettings` gained six fields) and `MessagingService` gained
  data members.

### 21.32.5 Copy AI Impl Instructions: a one-copy brief that sets up a hosted address (2026-11-03; NOT BUILT)

> The user (2026-11-03): "Add a 'Copy AI Impl Instructions' which will copy an .md that teaches the AI that wants to expose
> download, on how to do it, similar to how we do [the owner's hosted name] - the point is having one-copy prompt to set up a
> system user can then use to set access to his system or files for serving download."

**What it is.** A button under FILE LINKS ▸ Hosted address. One click puts on the clipboard a Markdown brief for an AI agent
with a shell on this PC (Claude Code, Codex, …): its task (give this install's file server a public HTTPS address that
forwards ONLY the download links, have the user point Agentmaster at it, prove the chain), its ground rules, THIS install's
facts, the link contract, four routes, the firewall, the setting, the checks, the failure signs and the undo. The user pastes
it into a session on the PC; the brief has the agent show its plan and ask before anything that costs money or changes DNS, a
router, a firewall, a service or an account. The button then reads "Copied ✓ Paste it into an AI agent's session on this PC"
(or "The clipboard is busy — click again" when another program held the clipboard past the writer's retries). It changes no
setting and writes no file; `hooks.log` gets `[nav] file-links copy-ai-guide copied N chars`.

**The facts written in** (`FileLinksGuideFacts`, read from the boxes AS THEY ARE, saved or not — the preview line's own
reading, so the two never disagree): the install (release / dev), the station and the port (an invalid box reads as the
default, as the service would run it), the mode, the typed hosted address, this PC's LAN choices in the dropdown's words
(address and adapter; the first is the LAN forwarder's target), the running `Agentmaster.exe` (for a firewall rule), the
profile's `hooks.log` and `settings.json`, the service's status line, and the Credential Manager target of the session-key
secret — NAMED only (deleting it voids every link); its value, the bot token and a tunnel's token are never read. With the
hosted address empty (or the placeholder itself) the commands use `https://files.example.com`, marked as the one to replace.

**The contract the brief states** (from §21.32.4): `<hosted address>/station-<station>/<64 lowercase hex>/<path>`; the URL is
the credential (no login, basic auth, client certificate, cookie or challenge in front: Telegram's in-app browser and
Android's download manager cannot pass them); the server takes loopback and RFC 1918 peers only — Tailscale's 100.64.x
addresses are refused too — so the forwarder runs ON the PC or on the LAN; GET/HEAD, `/healthz`, Range, attachment, no-store.
The filter: GET or HEAD, path `^/station-<station>/[0-9a-f]{64}/` (`FileLinkRoutePathRegex`), no query; 404 for the rest.

**The routes:** A — a Cloudflare Tunnel on the user's own domain (recommended; the owner's own shape): `winget install --id
Cloudflare.cloudflared`, a dashboard-managed tunnel installed as a service, a public hostname with the path regex (or the
same as a config.yml ingress with the `http_status:404` catch-all), and a WAF block rule (Free-plan expressions:
`starts_with`, the method set, an empty query). B — Tailscale Funnel (`--set-path /station-<station>/` onto the same path of
the server; the brief has the agent prove that the server receives the FULL path, since versions differ in stripping the
mount). C — the user's own reverse proxy (Caddy with `path_regexp`, or nginx), never a router port-forward straight to the PC
(refused by the peer rule, and it would skip the filter). D — `cloudflared tunnel --url http://127.0.0.1:<port>`, a throwaway
trial address. The firewall: nothing to open for a forwarder on the PC; an elevated `New-NetFirewallRule -Program <exe>
-LocalPort <port> -RemoteAddress LocalSubnet` for one on the LAN.

**The checks, all without the secret:** (1) `/healthz` locally → 200; (2) through the route, a well-formed key no session
has (64 zeros) → 404 AND a new `[file-link] 404` line in hooks.log — the request reached this PC; (3) through the route, `/`,
`/healthz`, a short key, a query and a POST → refused with NO new line — the filter holds; (4) a real `/download` link
tapped on the phone with Wi-Fi off → the file, and `[file-link] 200`.

**The placeholder warning.** With the hosted mode picked and the address empty (or `https://example.com` typed), the preview
line now starts with "⚠ https://example.com is a placeholder that reaches nothing: enter your public address (Copy AI Impl
Instructions has an AI agent set one up)."

**The code:** `AgentMaster/MessagingFileLinksGuide.h` (new, pure: `FileLinksGuideFacts`, `FileLinkRoutePathRegex`,
`BuildFileLinksAiGuide`; its words are ASCII so commands survive any console code page), the cog's button and
`_CopyFileLinksAiGuide` (`AgentManagerContent.Settings.cpp`, through `RobustCopyTextToClipboard`), the preview's warning in
`_RefreshFileLinksPreview`. The m5 suite's `TestMessagingFiles` checks the brief: every fact lands, the filter regex, the
probe URL, no stand-in replaces a typed address, the empty facts' wording, ASCII words, and no private name.

### 21.33 `/steer`: a message sent NOW, into a running turn too (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.32)

**The user's request** (2026-10-19): "Add support for /steer which is like send-now".

- **What it does:** `/steer <message>` in a session's topic types the words into the session's input box at once and submits
  them — the Manager's Send now, through the one send seam (`SessionRegistry::SubmitPrompt`: the delivery gate, the draft swap
  that keeps the user's unsent draft at the PC, the verified placement, the Enter rescue), with a NEW prompt instead of the
  first queued one. `/sendnow` stays what it was: it sends the next QUEUED prompt now.
- **In a running turn the words are a STEER**, by Claude Code's own handling of a message submitted while it works: it holds
  the message, the running turn takes it in at its next step (a `queued_command` attachment in the transcript, "absorbed
  mid-turn"), and a turn that ends first starts the next one with it. A session at rest (Waiting for you, Idle, Error) starts
  a turn with the words. D8 stands for every other message: queued, sent when the turn ends (§7.1).
- **When the words are not sent at once** (`DecideSteer`, the facts read in this order):

  | The session | What /steer does |
  |---|---|
  | No words | The usage line |
  | Closed (no open tab) | "This session is closed. Resume it from the 🔎 Search topic." Nothing is queued. |
  | Its claude not started (a restored or parked tab) | The tab is started; the words wait FIRST in the queue and go once it is up |
  | Claude ended in the tab (Done) | Never typed: the tab may hold the shell that hosted claude, where typed words would RUN as a command. The words wait first; /reactivate starts it again |
  | A menu on the terminal (the last box read: a question, a permission prompt, a picker) | Never typed: Enter would pick an option. The words wait first and go once it is closed |
  | Anything else: Running, Waiting for you, Idle, Error, a stale Needs approval whose box reads as a plain one | Sent now |

  "First" means before every prompt that waits (`SteerInsertIndex`), the topic's own and the runner's alike; the runner sends
  them at the session's next ready moment, whatever its mode (D30).
- **The status is a reaction** on the /steer message, as for every message of a topic: ⚡ while the words are being sent
  (`kSteerSendingReaction`, one of the reactions a bot may set, written without a variation selector), 👨‍💻 once claude took
  them (their echo, `_syncReactions`), ✍ while they wait in the queue. No text reply when they are sent.
- **A send that is declined** comes back to the queue as the first waiting prompt and is told ONCE: at once when the delivery
  gate is held (another delivery, or a box clear, owns the input box), or by the tick when the hosting window declines later —
  its pre-flight found a menu that opened in between or no box, the tab turned out dormant, a draft it could not move aside.
  `_sweepSteers` watches each steer the service SENT (`_steers`, `SteerWatch`) until claude took it, it came back, it failed or
  10 minutes passed (`kSteerWatchMaxMs`; `ClassifySteerWatch`): "↩ Not sent now: <the reason>. Your message waits first in
  the queue and goes out when the session is ready." (`SteerDeclinedNoticeHtml`, the reason read from the facts the decline
  left: the tab's start, the box state the pre-flight recorded.)
- **The prompt** (`BuildSteerPrompt`) is a remote one like every message of the topic: the Autorun origin, the question
  guard's pass, `remoteSource = telegram:<message id>` — the reactions go to the /steer message, and the mirror does not post
  the words again (the turn's absorbed line is matched to the queue by its text). Sent now, it is marked Sent the way Send now
  marks one.
- **The backlog rule (D2):** a /steer older than 10 minutes when it arrives (written while Agentmaster was closed) is asked
  about like a plain message — [Queue] / [Drop] —, since the turn it was meant for is over. A /steer that a new thread held
  (§21.17) is never backlog: `_handleTopicMessage` takes the command itself, because only it knows the held flag.
- **Where:** a session's topic. The 🔎 Search topic refuses it as a session's command. `/cc /steer` forces the word through to
  Claude Code, which has no /steer of its own (checked in the 2.1.291 binary).
- **A known effect, not new:** the hook of a message submitted mid-turn is counted as type-ahead (HOOKS.md *State machine*), so
  the turn's real Stop can read Running for ~2.5 s until the quiescent recon-stop settles it — measured for Claude Code's own
  mid-turn deliveries in the compat audit of 2026-09-25.
- **The menu and the help:** `setMyCommands` lists `/steer`; `/help` names it in the topic's first line ("never typed into a
  running turn — /steer <text> does that").
- **Logs:** `[nav] remote telegram /steer <sid8> chars=N -> sent | usage | refused:closed | asked:backlog | queued:dormant |
  queued:ended | queued:menu | queued:box-held | queued:declined`, `[msg] <sid8> steered from topic (message N, M chars): sent
  now`, and the window's own `[draft-swap]` / `[send-verify]` / `[delivered]` lines.
- **The code:** `AgentMaster/MessagingSteer.h` (new, pure: `kSteerCommand`, `DecideSteer`, `SteerReplyHtml`, `SteerDeclineFor`
  / `SteerDeclinedNoticeHtml`, `SteerInsertIndex`, `BuildSteerPrompt`, `SteerWatch`, `ClassifySteerWatch`, the reactions);
  MessagingModels.h (`steer` in `kAgentmasterCommands`); Messaging.Inbound.cpp (`_handleTopicMessage` takes /steer with the
  held flag, `_runSessionCommand`'s branch for any other path, `_steerRemotePrompt`, `_sweepSteers`, the help); Messaging.cpp
  (the tick calls `_sweepSteers` after `_syncReactions`; `_steers` cleared at a start and at a change of bot; the menu);
  Messaging.h; TerminalAppLib.vcxproj (the header).
- **Tests:** `TestMessagingSteer` (tests_messaging_steer.cpp) — the command's reading (any case, a `@bot` suffix, every line,
  `/cc` forcing it through, a longer word not taken, refused in the Search topic), the decision on every fact and state and the
  order of the facts, the texts (the queued cases, the usage line, the declined notice by its reason, the reactions), the
  prompt sent and queued and its place in the queue, and the watch's verdict on every status and at its limit.
- **Check after the build** (the dev bot): (1) a session in the middle of a long turn, `/steer also print the time` → ⚡, then
  👨‍💻 within seconds; claude takes it at its next step (the transcript has a `queued_command` attachment); no "👤 You" line
  repeats it; (2) a session at rest: a turn starts at once; (3) a parked tab: "The tab's claude is not running: …", the tab
  starts and the words go once it is up; (4) a question card open: the words wait (QueueMenu) and go after the answer; (5) a
  draft typed at the PC is back in the box after the steer (the draft swap).

### 21.34 `/add-dir` from a topic: its dialog as a MENU CARD, the default picked by itself after a minute (2026-10-19; in production since 0.6.8.23 and dev since 0.0.1.32)

**The user's request** (2026-10-19): "Can you support /add-dir from here and also picker for is supporting the menu that comes
after of in this session or this folder or whatever that asks you. You can see how we deal with agentmaster's AskUserQuestion
… The default is the 1st option and we should support in agentmaster auto-answer after 60s in a clean way".

**What Claude Code does** (2.1.291 — measured live by `tools/add-dir-probe/add_dir_probe.py`, seven scenarios, and read in its
bundle):
- `/add-dir <path>` is a LOCAL command: Claude Code runs it itself. It fires **no** UserPromptSubmit (and no
  UserPromptExpansion) hook and writes no prompt line. A path that resolves to a directory the session cannot read yet opens a
  dialog in place of the input box (the second line is the RESOLVED absolute path; `~` and relative paths are resolved
  against the session's folder):
  ```
  Add directory to workspace
  Q:\work\other
  Claude Code will be able to read files in this directory and make edits when auto-accept edits is on.
  ❯ 1. Yes, for this session
    2. Yes, and remember this directory      (saved to <cwd>\.claude\settings.local.json, permissions.additionalDirectories)
    3. No
  Enter to confirm · Esc to cancel
  ```
- A digit picks its option at once (no Enter); Esc is "No". **Nothing reaches the transcript while the dialog is open**; once it
  is answered three lines land together — a `<local-command-caveat>` meta line, the echo (`<command-name>/add-dir</command-name>`
  + `<command-args>`) and the result (`<local-command-stdout>`, the path in bold, the hint dim) — and an add fires a
  DirectoryAdded hook (`source: "slash_command"`). The echo's timestamp is the ANSWER's time.
- A path that is already readable ("… is already added as a working directory", "… is already the current working directory",
  "… is already accessible within …"), missing ("Path … was not found."), not a directory, a network share or unreadable opens
  **no** dialog: the echo and its message land at once. A bare `/add-dir` opens a path INPUT under the same title.

**What a topic does with it now:**
- **`/add-dir <path>`** is queued like every message (D30) and WATCHED (`MessagingService::_watchAddDir`, started in
  `_queueRemotePrompt` — the funnel of a typed message, a backlog [Queue], a held message and `/cc /add-dir` — and in
  `_steerRemotePrompt` for `/steer /add-dir`). Once it is delivered and the dialog shows, the topic gets ONE **menu card**, as a
  reply to the user's message, with sound (a dialog that answers itself in a minute is a "needs you" moment):
  ```
  📁 Claude Code asks · Add directory to workspace
  Q:\work\other
  Claude Code will be able to read files in this directory and make edits when auto-accept edits is on.

  ⏱ Picks Yes, for this session by itself in 1 minute — or tap your answer.
  [ ⏱ 1 · Yes, for this session ]
  [ 2 · Yes, and remember this directory ]
  [ 3 · No ]
  ```
  The countdown is a `<tg-time … format="r">` the apps keep current (its text, the deadline's clock time, is the fallback).
- **A tap** turns the card to "⏳ Answering · <option>" and asks the hosting window to press that option's digit; the tap stays
  busy until the window answered (§21.28). **Nobody answers** within 60 s of the dialog being seen → the DEFAULT, option 1, is
  pressed the same way (`kTuiMenuAutoAnswerMs`, `kAddDirDefaultOption`; the user's rule — it is also the dialog's own focus,
  and the one that changes nothing on disk).
- **The window presses only into the very dialog the card shows** (`DecideMenuAnswer`, TerminalPage.AgentMessaging.cpp's
  `menu-answer` action): it reads the screen AGAIN at the press, on its UI thread — the one every keystroke of the tab goes
  through — and types the digit only when the dialog is still open, shows the card's path, and no delivery or draft swap holds
  the box. Its reply: `pressed` / `gone` (answered or closed at the PC first, or the tab dormant) / `other` (a /add-dir dialog
  for another path) / `busy` / `failed`. A `busy` press is asked again every 2 s for as long as a delivery may hold the box
  (75 s, the delivery gate's bound — the command's own delivery holds it up to ~18 s when the user had an unsent draft at the
  PC); a failed press repeats (3 in all), and so does a press confirmed but with no result within 10 s (the window reads the
  dialog again first); then the card closes with "answer it at the PC".
- **The outcome** edits the card (the buttons go): "✅ Added for this session", "✅ Added and remembered", "⚠️ Added for this
  session, not remembered" (the settings file refused the save), "✖️ Not added", with WHO answered — "answered from Telegram",
  "⏱ picked by itself after 60 s", or "answered at the PC" (the PC's dialog stays fully usable: the first answer wins; the card
  credits its own press only when the window confirmed it AND the outcome is that option's) — the time, and Claude Code's own
  message. "⏹ No longer open here — <why>" when the session closed, its claude ended or was parked, or the dialog went away
  with no result to read.
- **A command that opened no dialog** (already readable, missing, …), or whose result came before any card, gets its result as
  a reply to the user's message: "ℹ️ Already in the workspace · /add-dir" over Claude Code's message.
- **A bare `/add-dir`** is never sent (a path input nobody here can fill would block the session): the usage line instead.
- **A terminal that shows a menu this build cannot read** (a Claude Code update changed the dialog, or another menu is in the
  way) gets one note after 15 screen reads: "⚠️ /add-dir opened a dialog this Agentmaster cannot read — answer it at the PC".
- **The scope of the clock:** only a dialog of a /add-dir sent from a topic (the card shows its countdown). A /add-dir typed at
  the PC is answered at the PC, as before.
- **A new thread's own /add-dir** (§21.25.9, 2026-11-03, NOT BUILT): the folders a new thread's ➕ message added are queued as
  `/add-dir <path>` when the session starts, each with its answer already chosen (the watch's PRESET). The dialog is answered
  the moment it is found: the card is silent, already "Answering … (chosen when this thread was opened)", with no buttons and
  no clock.

**How the watch finds and reads it** (Messaging.Menus.cpp, the service's fourth TU; the pure half is `AgentMaster/TuiMenus.h`):
- **The registry** says when the command was delivered (its prompt Sent and injected) and taken (echoed).
- **The screen:** from 1 s after the delivery, at most every 2 s and at most 15 times (a command whose Enter the TUI ate is
  submitted by the Enter rescue within ~15 s), the hosting window reads the terminal's last 40 rows (`menu-screen` action);
  a command with no dialog has written its result by then, and no screen is read at all. `ParseAddDirMenuScreen` looks for the
  BOTTOM-MOST title with its three options in
  order and their exact labels (a label a narrow terminal cut with "…" counts), the path between the title and the dim note
  (a path Ink wrapped is joined), and at most 4 non-blank rows under the last option (a frame the classic renderer left in the
  scrollback is followed by more, and the bare command's path input has no options). For a FULL path the dialog must show it
  (`AddDirMenuBelongsTo`: case, slashes and whitespace do not count); a relative one is resolved by Claude Code, so the dialog
  is taken as the command's.
- **The transcript**, from where it stood at the queueing (so a dialog-free command's result, written within milliseconds of
  its delivery, is never missed): the echo of the same command and arguments (`CommandEchoMatchesPromptText`, the scanner's own
  rule) and the result line after it (`ClassifyCommandTranscriptText` / `ClassifyAddDirOutput`, the terminal controls
  stripped). A fork's copies of its source's lines are skipped. A press whose reply has not come holds the read back, so the
  result is credited to the right answerer.

**Two delivery fixes beside it** (DELIVERY.md §18) — needed for every local command a topic sends, not just /add-dir:
- **The echo is a local command's delivery evidence.** Before, `/add-dir` and `/model <id>` sent from a topic stayed Sent and
  unechoed forever (no hook, no prompt line), so 15 s later the lost-send verdict failed them with a 👎 ("not delivered … the
  runner paused") and paused the session's runner. The scanner now consumes the transcript's command echo as the delivered
  prompt's PULL echo (`PickCommandEchoPrompt`: a Sent, unechoed Autorun prompt of the same command and arguments, its delivery
  not newer than the echo by more than `kCommandEchoSkewMs`, the oldest first) — the reaction then turns 👨‍💻, and the runner
  goes on.
- **The lost-send verdict waits while a menu is open** (`DecideLostSend`): the dialog holds the command's whole record back, so
  it reads unechoed for as long as it stays up. The hold only delays a verdict; the queue already holds on the same box state.

**Logs** (hooks.log): `[menu] <sid8> /add-dir from topic (message N) watched: …`; `[menu] <sid8> /add-dir dialog open (<path>):
card posted; option 1 is pressed by itself in 60 s unless answered`; the window's `[menu] <sid8> /add-dir dialog: option N
(yes-session | yes-remember | no) -> pressed | gone | other | busy | failed`; `[menu] <sid8> /add-dir dialog unanswered for 60 s:
option 1 (yes-session) is pressed by itself`; `[menu] <sid8> /add-dir dialog answered (from Telegram | by itself | at the PC):
the card shows its result`; `[menu] <sid8> /add-dir ran without a dialog: its result answers the message`; `[menu] <sid8>
/add-dir card closed: <why>`; the scanner's `[pull-echo] <sid8> prompt <id8> (the transcript's /add-dir echo: the delivered
command ran)`; and `[nav] remote telegram menu <sid8> /add-dir -> option N (…) from Telegram | by itself after 60 s`,
`[nav] remote telegram refused /add-dir <sid8> -> usage (no path)`, `[nav] remote session-action menu-screen | menu-answer <sid8>`.

**The code:** `AgentMaster/TuiMenus.h` (new, pure: the command, the dialog's texts and options, `ParseAddDirCommandText`,
`ParseAddDirMenuScreen`, the path rules, the two actions and `MenuAnswerRequest` / `MenuAnswerResult` / `DecideMenuAnswer`,
`StripTerminalControls`, `ClassifyCommandTranscriptText`, `ClassifyAddDirOutput`, `AddDirOutcomeFitsOption`, the card's model,
text, buttons and `tm:<key>:<digit>` data, the reply, the usage and the unreadable note); `AgentMaster/Messaging.Menus.cpp` (new:
`_watchAddDir`, `_menusTick` / `_tickMenuWatch`, `_onMenuScreen`, `_pressMenuOption` / `_onMenuPressed`, `_onMenuTap`,
`_postMenuCard`, `_queueMenuCardEdit`); Messaging.h (`MenuWatch`, the members); Messaging.Inbound.cpp (the `tm:` route first in
`_handleCallback` after `q:`, the bare refusal and the watch in `_queueRemotePrompt` and `_steerRemotePrompt`, the help line);
Messaging.cpp (the tick calls `_menusTick` after `_questionsTick`; `_menuWatches` cleared at a start and at a change of bot);
TerminalPage.AgentMessaging.cpp (the `menu-screen` and `menu-answer` actions); Scheduler.h (`CommandEchoMatchesPromptText`,
`PickCommandEchoPrompt`, `kCommandEchoSkewMs`, the `DecideLostSend` hold); SessionScanner.cpp (the echo consume);
TerminalAppLib.vcxproj; the probe `tools/add-dir-probe/` (re-run it after a Claude Code upgrade that touches /add-dir or its
menus: the parser keys on the texts it records).

**Tests:** `TestTuiMenus` (tests_tuimenus.cpp, 117 checks) — the queued text read as the command; the screen parser against
the probe's OWN captures (the open dialog with its path and focus; the bare command's path input and the screen after an answer
not taken for it) and a terminal's other shapes (a wrapped path, a wrapped note, a cut label, option 2 focused, a frame left
behind, another menu, the options out of order, two dialogs, CRLF rows); the input box's detector reading the captured dialog
as a MENU (the lost-send hold depends on it); the paths; the window's press (the argument, the reply words, `DecideMenuAnswer` on
every case); terminal controls stripped; the probe's echo and result lines; every /add-dir message of the 2.1.291 bundle
classified; the card's data, its text in every phase and its buttons; the command echo matched to a delivered prompt; and the
lost-send verdict held while a menu is open and judged once it closed.

**Check after the build** (the dev bot; a scratch folder to add):
1. `/add-dir Q:\tmp\x` (a new folder) in a session at rest → ✍, then the card rings within ~2 s with the three buttons and the
   countdown; tap "2" → ⏳ Answering → "✅ Added and remembered · answered from Telegram"; `.claude\settings.local.json` lists the
   folder; the reaction turns 👨‍💻 (not 👎 — the echo fix); the mirror's "👤 You · command /add-dir …" line follows.
2. Another new folder, no tap → after 60 s "✅ Added for this session · ⏱ picked by itself after 60 s".
3. A third, answered at the PC (Esc) → "✖️ Not added · answered at the PC"; a tap on the old card answers "Already answered".
4. The first folder again → no card, the reply "ℹ️ Already in the workspace"; a missing folder → "Path … was not found."; a bare
   `/add-dir` → the usage line, nothing sent.
5. `/model sonnet` from a topic → 👨‍💻 and no 👎 15 s later (the echo fix), the runner still on.
6. While a card is open, park the tab (Deactivate) → "⏹ No longer open here — its tab's claude stopped".

### 21.35 The loop saves the state file only when something changed (2026-10-20; in production since 0.6.8.23 and dev since 0.0.1.32)

**The user's request** (2026-10-20): "Reduce wasted cpu and disk on the Telegram bot's background loop" — fix 1 and part of
fix 5 of [`UI_THREAD.md`](UI_THREAD.md) §13g.

**What was measured** (production 0.6.8.22 at ~700 tabs and 441 topics, read-only, UI_THREAD.md §13d):
- The tick (`_tickLoop`, every 1.5 s) visits every topic with a thread. Per topic it copied the session twice (`_session`
  for the pass, and again in `_refreshCard`: a full `SessionRegistry::Get` each, queued prompts and texts included), and
  `ReadTranscriptTail` opened every transcript: ~294 opens a second, nearly all of files that had not grown.
- The copy write-back then set `_stateDirty = true` for EVERY topic on EVERY tick, so `_saveStateIfDirty` rewrote the whole
  state.json (465 KB) every ~3.2 s — 20 saves a minute, each after a `CopyFileW` to state.json.prev, with `FlushFileBuffers`
  and a write-through rename: 279 KB/s, ~24 GB of forced writes a day. Successive versions were byte-identical whenever no
  session moved.
- The bot's thread used 55–57 ms of CPU a second.

**What changed:**
- **A change is marked only when it happened.** `CopyBackTopicProgress` (MessagingModels.h) writes back the 14 fields the mirror
  owns (cursor and path, the work-log message, the recap facts, the error flag, the last prompt's line), each compared first,
  and says whether any differed. The tick marks the state dirty only then. An equal value is not written, so the record ends
  exactly as the old unconditional assignments left it.
- **Two kinds of change, two gaps** (`StateSaveDue`):
  - A STRUCTURAL change (anything the next start cannot learn again: a topic made, rekeyed or deleted, a card's message id, an
    update offset, a bind, a wizard) is saved within `kStateSaveGapMs`, 2 s, as before.
  - PROGRESS alone is saved within `kStateProgressSaveGapMs`, 10 s. That is the mirror's cursors, recap facts and prompt lines,
    a work log's new id (the create's answer), a topic's posted clock (`_noteTopicPosted`, stamped on every message the topic
    gets) and its card's stored hash (every card edit). These last two were structural, so every post and every card edit
    saved the file within 2 s.
  - A structural save takes the pending progress with it (one file holds both).
- **Bytes equal to the file's are never written**: no copy, no write, no flush. `_lastSavedStateBytes` holds what the file
  holds (the last write, or what `_loadState` read).
- **The backup, state.json.prev**, is refreshed at the first save of a bot start and then at most once a minute
  (`StatePrevCopyDue`, `kStatePrevCopyGapMs`). It is never refreshed from a state.json this run could not read
  (`_stateFileReadable`). Before, the first save after a start that found state.json torn copied the torn file over the
  only readable version.
- **The load and the save go through the state-file guard** (PERSISTENCE.md §16, 2026-10-28; NOT BUILT).
  - `LoadMessagingStateFile` reads `state.json` with the state-file reader (the startup retry budget), so a LOCKED file
    is no longer "no topics". That used to orphan every topic, and the first save wrote the empty map over the file.
  - An unreadable, torn, or JSON-but-not-a-state file falls back to `state.json.prev` (the backup was tried only for a
    torn one), and the file is marked keep-before-replace.
  - The reader has no 16 MiB cap any more: a larger `state.json` read as empty.
  - Every save calls `PrepareStateFileReplace` first. It refuses while the file cannot be read (the state stays dirty, and
    the next tick retries), and keeps a `state.json.could-not-read-<stamp>` copy of a marked or unparseable file before
    the replace.
  - Tested: `TestMessagingStateFileLoad`.
- **A normal quit loses nothing.** The app ends with TerminateProcess, so Stop never saves. `NoteAppClosing` (the app's last
  window, Engine.cpp) now also flushes the state, forced, after its run.closed stamp. It runs under the engine's window
  mutex, so it waits at most `kAppCloseSaveLockWaitMs` (250 ms) for each of the save lock and `_mtx`, and logs
  `[msg] state.json was not flushed: …` when it gives up.
- **One writer at a time**: `_stateSaveMtx`, always taken before `_mtx`. The app-close flush runs on another thread than the
  tick, and the temp file is opened without sharing, so two writers would make one fail.
- **One session copy per topic per tick**: the card refresh reuses the pass's copy (`_refreshCard`'s new `known` argument). A
  change the pass itself made to the session reaches the card at the next tick.
- **A transcript is opened only when it grew**: `ReadTranscriptTail` stats it first (`GetFileAttributesExW`) and reads only
  when it holds bytes past the cursor. One difference: a file that exists but cannot be opened at the moment, with nothing new,
  reports its size instead of -1, so the mirror keeps its path instead of resolving it again.

**The trade-off.** After an UNEXPECTED end (a crash, a kill), up to 10 s of progress is lost, where it was about 3 s before:
- the mirror re-reads from the saved cursor, so the lines of those seconds are posted to their topics a second time;
- a card may be edited once more;
- a card may stay above newer posts until the topic's next post.

**Expected effect** (an estimate, not measured yet):
- At rest, no write at all. The night of §13d would have saved 0 times a minute instead of 20.
- While sessions work, at most one save per 10 s for progress, plus one within 2 s of each structural change. Each save is
  skipped when its bytes are unchanged.
- Half the per-topic session copies, and transcript opens only for the files that grew.

**Still open:**
- A save is still a whole-file rewrite. A journal, or a file per topic, would be the next step.
- The tick still visits every topic and copies each session once. The rest of §13g fix 5: follow a transcript only when the
  transcript watcher's sequence moved, and refresh a card only when its inputs changed.

**The code:**
- MessagingModels.h: `CopyBackTopicProgress`, `StateSaveDue`, `StatePrevCopyDue`.
- Messaging.cpp: the constants, `AcquireLockWithin`, `ReadTranscriptTail`, `_loadState`, `_saveStateIfDirty(force,
  lockWaitMs)`, the tick's write-back and card refresh, `_noteTopicPosted`, the card edit, the work log's create answer,
  `NoteAppClosing`.
- Messaging.h: the members `_stateProgressDirty`, `_stateSaveMtx`, `_lastSavedStateBytes`, `_lastPrevCopyMs` and
  `_stateFileReadable`, and `_refreshCard`'s `known`.
- ⚠ `MessagingService` gained data members: the next build must purge (the build-install skill §5.8;
  [`CLAUDE.md`](../../CLAUDE.md)'s purge rule) — done: both builds of 5f70cfda1 (2026-10-20) were purged.
- ⚠ A new persisted field must decide its kind: progress only when losing its last 10 s is harmless; anything that would
  orphan a message or a topic is structural.

**Tests:** `TestMessaging` (tests_messaging.cpp, the §21.35 block, 52 checks):
- `CopyBackTopicProgress`: no change reported for an unchanged copy; each of the 14 fields reported and written; 8 fields it
  must never write back (the thread, the card's id, its clocks and hash, the title, the tab, the name's color); the work-log
  answer that landed while the copy was out; 441 unchanged topics marking nothing.
- `StateSaveDue`: every gap at its edge; force; the run's first save; a simulated minute of steady progress plus one
  structural change (5 saves, against 20 before).
- `StatePrevCopyDue`.

**Check after the build** (dev first, ~60 tabs; production after):
1. At rest, `(Get-Item <profile>\messaging\telegram\state.json).LastWriteTime` stays put for minutes, and the process's
   I/O counters (`WriteTransferCount` over 60 s, as in UI_THREAD.md §13) show its writes near 0; they were 32 KB/s on dev and
   279 KB/s on production.
2. While a session works, the file changes at most every ~10 s, and within ~2 s of a new topic.
3. state.json.prev changes at most once a minute.
4. Quit the app normally while a session works, start it again: no line of that session is posted twice. hooks.log has no
   `[msg] state.json was not flushed` line.
5. The bot's thread in `stacksnap top`: below its 55–57 ms/s.

### 21.36 Live state in a topic: the bot cannot see which topic the user looks at, and a draft has its own budget (2026-10-22; RESEARCH ONLY, nothing built)

**The user's question** (2026-10-22): "Can telegram bot know if user is looking actively at a topic? as we want live stats to
shown above the status message that shows currently active bash or 'thinking', essentialy live state. but we cant do that for
20 topics. Also that message is fully silent. Confirm to me please if we can know that or not"

**The answer: no.** Nothing tells a bot that the user has the chat or a topic open, has read a message, or is online:

- **The Bot API** (10.3 of 2026-08-24, still the newest on 2026-10-22; the changelog re-read from 9.3 to 10.3): every one of the
  28 fields of `Update` is something the user DID (a message, a button tap, a reaction, an inline query, a poll answer, a block)
  or a change of a chat, a payment or a bot. None is a read, a view, a presence or a typing signal, and no method returns one.
  The nearest is 10.3's `stopped_message_generation`: the user tapped Stop on a draft, which is a tap again.
- **MTProto** (the bot token over the raw protocol): read receipts exist there (`updateReadHistoryOutbox`,
  `messages.getOutboxReadDate`), for USER accounts. TDLib, Telegram's own library and the base of the Bot API server, drops them
  for a bot: both overloads of `MessagesManager::read_history_outbox` start with `if (td_->auth_manager_->is_bot()) { return; }`
  (tdlib/td master, read 2026-10-22). Even a user account learns only "read up to message N", and only when a NEW message gets
  read: an edit, which is what a live line does, changes no read state.
- **What the bot does learn:** the topic of every action the user takes in it (the `message_thread_id` of a message, of a tapped
  button's message, of a command). That is the only "the user is here now" signal, and it stops the moment the user only watches.

The message being silent does not change this: the limit is the chat's call budget, and edits never notify anyway (§6.5).

**What the budgets allow** (every topic of the private chat is the same chat):

| Way | Budget | Live state in 20 Running topics |
|---|---|---|
| An edited message (the card, or a line above it) | The chat's message budget, edits included: ~18 calls a minute held (§21.9); 47 card edits a minute earned a 429 with a 21-minute `retry_after` (§21.4) | No. One topic edited every 5 s already takes 12 of the 18 |
| A live draft (`sendMessageDraft` / `sendRichMessageDraft`) | Its own limit, the typing actions': "Max 20 calls in 5 seconds", "Max 40 calls in 30 seconds", "per peer"; "The same ratelimits apply to the bot API counterparts of messages.setTyping, like sendMessageDraft, sendChatAction" ([AI features for bots](https://core.telegram.org/api/bots/ai)) | Yes. A draft lives 30 s, so one refresh every ~25 s in each of 20 topics costs ~24 of the 40 calls per 30 s, and the other ~16 can refresh the topic of the user's last action about every 2 s |

**What a draft is** (the same page): a typing action (`sendMessageTextDraftAction` through `messages.setTyping`) that the clients
draw as a normal message, "always pinned to the bottom of the chat". It goes when `message_typing_draft_ttl` passes (the Bot API's
"ephemeral 30-second preview") or when a regular message arrives in that chat and topic. A draft is keyed by its id, the chat and
the topic, so each topic can carry its own. For the live state this means:

- it is silent by nature (a typing action, never a notification) and leaves nothing behind: an app that dies leaves no stale
  "running Bash" line;
- it shows UNDER the sticky card, never above it, and every post in the topic (the card's re-post too) removes it until the next
  refresh;
- `sendChatAction` ("typing…", §6.2) spends the same limit, so drop it where a draft carries the state;
- 10.3's `can_stop` puts a Stop button on it, and the tap arrives as `stopped_message_generation` (an Esc for that session, if
  wanted).

My reading, not Telegram's words: "per peer" is the whole private chat, so all its topics share the 40 calls per 30 s. P0-15 and
P0-18 (a test bot) still have to measure that, the 30-second refresh, and how each client draws a draft in a topic the user is
not in.

**The design this allows** (not built; the user's decision): each Running session's topic carries a live draft with its current
step ("⚙ Bash: npm test · 1m 12s", "💭 thinking…"), refreshed every ~20–25 s, and the topic of the user's last action in the
last ~5 minutes is refreshed about every 2 s; the turn's final message removes the draft. The card keeps its slow edits (§21.4).
If the line must sit ABOVE the card, it can only be an edited message: one topic at a time (the one the user last acted in),
every 5–10 s.

### 21.37 The interrupted-turn questions, asked in the topic (2026-10-22; in dev since 0.0.1.35, in production since 0.8.0.1; the third question and the assistant's fork, 2026-11-06, NOT BUILT; what you ran after the stop, 2026-12-15, NOT BUILT)

The PC asks two questions since 2026-10-22 (HOOKS.md "Interrupted turns"): a restart of a turn the user interrupted asks
whether to continue it (one rewind line in the transcript before the new claude starts), and a fork of a session in the
middle of a turn asks whether the fork may continue that turn by itself or is stopped (its tab locked, ONE Esc the moment
it runs). Since 2026-11-06 a third: a restart of a session in the middle of a turn asks whether the restarted claude may
continue that turn by itself or is stopped the same way. A restart or a fork the PHONE asks for must never pop a dialog on
the PC, so the bot asks in the topic and passes the answer on:

- **Restart** — `/restartsession` at rest and the card's 🔄 Restart Session (`_restartFromCard`): when the session's tail is
  a user interrupt a rewind would let Claude Code continue (`PlanInterruptRewindForSession` == Rewind),
  `_askUninterruptBeforeRestart` posts "⏸ You interrupted <title> …" with ⏸ Restart interrupted (token `restart-keep`) ·
  ▶ Restart uninterrupted (`restart-uninterrupt`) · Cancel — since 2026-11-06 (NOT BUILT) worded and placed like the other
  questions (it offered ▶ Continue the turn · ⏸ Keep it interrupted before; the tokens kept their names); the card's toast
  says the question is below.
  The answer goes to the hosting window through `ServiceHooks::restartSession(id, RestartTurnChoice)` → the engine's
  restart sink (`Engine.h`, which now carries the choice), so the window restarts with it and asks nothing. A restart of
  a RUNNING turn (`confirm-restartsession`) and ▶ Reactivate of an errored or exited session pass KeepInterrupted (no turn
  the user interrupted). A Codex session is never asked.
- **Restart of a turn that would go on** (2026-11-06, NOT BUILT; HOOKS.md "Interrupted turns", the third question) — the
  user's request: "make sure its for restart session asks too". `/restartsession` and the card's 🔄 Restart Session: when
  the restarted claude would continue a turn by itself (`AssessRestartContinuation` — the turn runs now, or the resumed tail
  continues; `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` on where it runs), `_askRestartTurnBeforeRestart` posts "🔄 <title> is in
  the middle of a turn …" (naming a tool call that would run again) with ⏸ Restart interrupted (token `restart-interrupted`
  → `RestartTurnChoice::StopContinuedTurn`: the PC's stop watch locks the tab and presses ONE Esc when the continued turn
  runs) · ▶ Restart uninterrupted (`restart-uninterrupted` → `LetTurnContinue`) · Cancel. For a RUNNING turn it replaces
  the "Restart … while a turn is running? The turn is cut off" confirm, which said the opposite of what happens with the
  switch on; with the switch off that confirm stays. At rest it is asked after the first question had nothing to ask
  (Needs approval, a call in flight, a turn a crash cut off). The card's toast: "A turn is running — answer the question
  below to restart." / "Its turn would go on after the restart — choose below whether it does." ▶ Reactivate never asks
  (it starts the session again on purpose; a cut-off turn goes on by itself).
- **A turn that stopped on an API error** (2026-11-06, NOT BUILT; HOOKS.md "Interrupted turns", situation B — the user's
  request on a session stuck at "API Error: Server error mid-response": "I want restart/fork to also be able to tackle this
  error as part of interrupted/uninterrupted choice. removing this error on a starting tab should auto-continue"). With
  `resumeApiErrorTurns` on: the restart question quotes the error ("🔄 <title> stopped on an API error: <i>…</i>") and keeps
  its two tokens (their payload `api-error` only picks the words of the tap's reply) — the window re-plans and applies the
  situation it finds. BOTH answers take the error back and set `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` for the restarted
  claude (the user's follow-up of the same day: "uninterrupted button is supposed to clear and interrupted keeps but replaces
  error with regular interrupt"): ▶ Restart uninterrupted lets it carry on; ⏸ Restart interrupted arms the PC's stop watch,
  whose ONE Esc leaves a regular interrupt where the error was. The fork question (/forksession, the card's ⑂, the Search
  pick's ⑂) quotes it too, with tokens of its own: ⏸ Fork interrupted (`fork-take-back-and-interrupt` →
  `ForkTurnChoice::TakeBackAndInterrupt`) and ▶ Fork uninterrupted (`fork-take-back-and-continue` → `TakeBackAndContinue`) both
  make the window append the take-back line to the SOURCE's transcript, launch the fork with the switch and start it at once
  (the source stays where it is); "interrupted" adds the stop watch. Logs: `remote telegram restart <sid8> -> asked: a turn
  that stopped on an API error (server_error; <switch source>)`, `… /restartsession <sid8> -> restart interrupted | restart
  uninterrupted (an API error)`, `remote telegram fork <sid8> -> asked (an API error: server_error)`, `… ->
  take-back-and-interrupt | take-back-and-continue`.
- **A fork of a turn the user interrupted** (2026-11-06, NOT BUILT; HOOKS.md "Interrupted turns", situation C — the user's "a
  restart session (and fork session) that picks uninterrupted removes error and interrupt so auto-resume works"). The fork
  question is asked for it too ("⑂ <title> was interrupted by you during a tool call | in the middle of a reply …", the prompt
  that would be sent again quoted): ▶ Fork uninterrupted (`fork-take-back-and-continue`, B's token: the same action — the
  window takes the interrupt back in the source's file, launches with the switch and starts the fork) · ⏸ Fork interrupted
  (`fork-keep-interrupt` → a plain fork that waits at the interrupt) · Cancel. Logs: `remote telegram fork <sid8> -> asked
  (the user's interrupt, prompt | tool result)`, `… -> fork interrupted (the fork waits at the user's interrupt)`.
- **What you ran after the stop** (2026-12-15, NOT BUILT; HOOKS.md "Interrupted turns" → *The asides* — the user's report
  on `5e141ead`, an Esc followed by `/login`, whose restarts asked nothing). The planners behind every question above now
  step over what the user ran beside the conversation after the stop — a local command (`/login`, `/model`, …), a `!` line,
  a resume's transcript-only notice — so such a session is asked about at all; and since the take-back moves those rows
  onto the dead branch, each question that takes a stop back names them (the user's pick: "Drop it, named"), with the PC
  dialog's sentence shortened: "What you ran after it (/login) goes too: the continued turn won't see it." (the restart
  question), "… goes with it either way." (situation B's restart), "… stays out of the fork either way." (situation B's
  fork), "… stays out of the fork." (situation C).
- **A cut-off turn Claude Code no longer sees** (2026-12-24, NOT BUILT; HOOKS.md "Interrupted turns", situation D). A turn
  cut off a second time before its continuation wrote a reply, or one with a command typed over it, asked nothing here and
  resumed nothing. Both questions now find it (`AssessRestartContinuation` / `AssessForkContinuation`, `buriedTurn`) and ask in
  the words of a turn that would go on, plus "What you ran after it stopped (/model) goes out of the conversation either way."
  / "… stays out of the fork either way." when something was. The restart keeps its two tokens: the window takes back what
  hides the turn for either answer. The fork uses situation B's (`fork-take-back-and-interrupt`, `fork-take-back-and-continue`),
  because the lines go into the SOURCE's file before the fork reads it. Logs: `… -> asked: the turn would go on (tool result,
  hidden)`, `… fork <sid8> -> asked (tool result, hidden)`.
- **Fork** — `/forksession`, the card's ⑂ Fork (which runs `/forksession`) and the Search topic's ⑂ pick build their
  `RemoteLaunchRequest` with `forkTurn = Ask`; `_requestLaunch` resolves it before the request leaves the bot:
  `_askForkTurnBeforeLaunch` posts "⑂ <title> is in the middle of a turn …" (naming a tool call the fork would run
  again) with ⏸ Fork interrupted (`fork-interrupted`) · ▶ Fork uninterrupted (`fork-uninterrupted`) · Cancel when
  `AssessForkContinuation` says a fork would continue the turn (the source Running / NeedsApproval, or its tail one a
  resume continues; `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` on where it runs). The tokens carry the request's dir, title
  and model (U+001F-separated), and a tap sends the request again with the answer; the window forks with it
  (`_ForkSessionFromDisk(…, forkTurn)`, which arms the fork stop watch for Interrupted). No question: it forks as before.
- **A fork the 🔎 Search topic's assistant makes** (2026-11-06, NOT BUILT; the user's request: "make sure telegram supports
  the choosing when forking"). The three paths above were the only ones that asked: a fork typed in words ("fork the
  release session") went through the AI search's `fork` tool, which forked Uninterrupted without a word. The tool now asks
  the app first (`TabTools::forkTurn` → `AssessForkContinuation`, the same rule) and, when the fork would continue the
  source's turn, REFUSES with the question for the user — "interrupted (Agentmaster stops the fork's continued turn) or
  uninterrupted (it runs the turn on its own)" — so the assistant asks in the topic, and the user's answer comes back as the
  tool's `turn` argument (`WindowToolRequest::forkTurn`; the window's fork seams arm the stop watch for Interrupted). A
  missing window and the turn are asked in ONE refusal. It refuses the same way for a source stopped by an API error (both
  answers take it back; "interrupted" adds the Esc) and for one the user interrupted (situation C: "uninterrupted" takes the
  interrupt back, "interrupted" is a plain fork). SESSIONS.md §9.14; the PC's AI search (the Sessions page, the side panel)
  gets the same guard.
- Logs: `[nav] remote telegram restart <sid8> -> asked: the turn the user interrupted (…)`, `… /restartsession <sid8> ->
  restart uninterrupted (the user's interrupt taken back) | restart interrupted (the user's interrupt kept)` (until
  2026-11-06: `continue the interrupted turn | keep it interrupted`), `remote telegram fork <sid8> -> asked (…) | not asked: <why> |
  interrupted | uninterrupted`. Since 2026-11-06: `remote telegram restart <sid8> -> asked: the turn would go on (running |
  <tail>; re-forks its source; re-runs <tool>) | not asked about a turn that would go on: <why>`, `… /restartsession <sid8>
  -> restart interrupted | restart uninterrupted`, `remote telegram restart (card) <sid8> -> asked (a turn that would go on)`;
  the assistant's `[ai-search] tool fork <sid8>: the fork would continue a turn (…) - the user's answer is needed | no turn to
  ask about (<why>)`.

### 21.38 A pick's menu fits where the session stands: ▶ Activate for a deactivated tab (2026-10-23; in dev since 0.0.1.35, in production since 0.8.0.1)

> The user's report (2026-10-23, after the 🔎 Search topic's "la cook" request): "the last one about 'la cook' was supposed
> to find a tab. The la cook session was actually open in a tab that was idle. The tab was both idle and deactivated. A.
> since it was deactivated and had no topic (because its idle), I expected Activate button but instead I had resume, fork
> and others but we already exist. Add Activate button and ensure in terms of logic and flow, we can do all that".

**What the menu did.** `ClassifySearchPickState` knew three places: Closed, IdleTab (Idle and not pinned, so no topic) and
Listed. It never read whether the tab's claude RUNS, so a deactivated tab, or one restored and never entered, read as an
idle tab, and every menu offered ▶ Resume, also for a session that had a tab. Resume did adapt to the state at the tap (an
idle tab was woken, a listed one "is open already"), but it never started a parked tab's claude, and its name says "open it".

**What the logs show for that request** (production v0.8.0.0, hooks.log): `[nav] remote telegram search pick 1 a77419cf
(idle tab)` at 09:18:30, then ▶ Resume → `remote telegram wake a77419cf`, and its topic 1.3 s later. The agent's tab list at
09:18:10 did not mark the tab `dormant`, and its claude (pid 86368, its heartbeat file and the live process) had run since
2026-10-22 18:48. So at that moment the tab was idle with its claude running, not parked. The change below covers both.

**The states** (`SearchPickState`, MessagingModels.h; the last three appended, so the first three keep their numbers):

| State | When | Glyph | The menu's line |
|---|---|---|---|
| Closed | not open in a tab | 📦 | "Closed: Resume opens it in a background tab, and its topic appears." |
| IdleTab | open, its claude runs, Idle, not pinned | 💤 | "Open in a tab, idle: Wake brings its topic back." |
| Listed | open, its claude runs, not Idle, or pinned | 💬 | "Open, with its own topic: Go to topic puts that topic first in the thread list." |
| ParkedTab | open, never started (`started` false) and not adopted, Idle, not pinned | 🌙 | "Open in a tab, but deactivated (its Claude is not running), so it has no topic: Activate starts it there, and its topic appears." |
| ParkedListed | the same, in any other state or pinned | 🌙 | "Open in a tab with its own topic, but deactivated (its Claude is not running): Activate starts it there." |
| ExitedTab | open, managed, Done (its claude exited; the tab holds its shell) | ⏹ | "Open in a tab with its own topic, but its Claude has exited: Activate starts it again there, in the same conversation." |

`ClassifySearchPickState` gained `started` and `external` (their defaults read as a managed tab whose claude runs), and
`ClassifySearchPickStateOf(const SessionInfo*)` reads them from a record. The parked test comes first: a restore keeps
Waiting for you and Needs approval, and a cut-off turn reads Error, and each still needs its claude started. An ADOPTED
session (a claude the user typed into a shell of their own) is never parked or exited: Agentmaster hosts no control for it,
and its tab is the user's shell, which Search must not start or restart.

**The menus** (`SearchPickMenuRows`): §5.4's table — two buttons a row at most, ⑂ Fork · ✕ Cancel always last, and no
button that pins. **No 📌 variants** (the user's "Remove the pin overloads", 2026-10-23, right after the first version of
this change, commit 380e86d64): the first version also offered ▶ Resume 📌 (since §21.7), ▶ Activate 📌, ⏰ Wake 📌, and
📌 Pin for a listed session; they are gone with their token kinds (`pick-resume-pin`, `pick-activate-pin`,
`pick-wake-pin`, `pick-pin`) and `SearchPickActionPins`. A session is pinned in its own topic (`/pin`, the card's 📌 Pin);
`/idle`'s list keeps its own Wake 📌. **The actions** (`_onSearchPickAction`, on the state at the TAP):
- ▶ Resume, ▶ Activate and ⏰ Wake all make the session usable from here, and none of them pins:
  - Closed → the background resume, as before (unpinned).
  - ParkedTab / ParkedListed / ExitedTab → `_reactivate` first. It starts a parked tab in place through the window's
    `start` action (`_ActivateDormantSession`, the tab menu's Activate Tab), and starts an exited claude again through the
    window's restart (KeepInterrupted). It tells the two apart by the state BEFORE the wake, which is why it runs first.
    Then an Idle or Done session is held in Waiting for you (`_wake`; a claude's SessionStart and a restart's
    normalization both keep that state).
  - IdleTab → `_wake`, as before. Listed → "it is open already".
- 💬 Go to topic → `_bringTopicToFront`, the directory dot's re-post: Telegram lists a bot chat's topics by their last
  message, and no link opens one on Android. A session whose topic left since the menu says so.
- The token kinds are named constants (`kSearchPick*`, `IsSearchPickActionKind`, `SearchPickActionLabel`); the old
  `pick-resume`, `pick-fork` and `pick-cancel` keep their names.
- The Search topic's /help and its intro name Activate and Wake.
- Logs: `[nav] remote telegram search pick N <sid8> (deactivated tab | deactivated tab with a topic | claude exited | …)`,
  `… search activate <sid8> (<state>) [woken]`, `… search topic <sid8> -> thread N | no topic`, beside `_reactivate`'s
  own `remote telegram reactivate <sid8> -> start | restart (exited)`.

**Tests** (`TestMessagingSearch`, tests_messaging_search.cpp): the classification (every state, parked before exited,
adopted sessions, the record overload); a menu line and a log word of its own for each state, and no "Resume" in an open
session's line; the states that have a topic; every menu (labels, no 📌 anywhere, Fork · Cancel last, two a row, only
Closed offers Resume); the kinds, the old pinning kinds no action; the moon on a deactivated tab's card with its menu line,
and the stop glyph on an exited one. Checked without a build: the m5 suite on an isolated copy (HEAD + this change, a
scratch profile) — for the first version 9692 checks with only the 3 known TestTaskbarBadge failures (one real-time settle
check failed once under load and passed on the next run); `cl /Zs` with the build's recorded command lines (warnings as
errors) of the 10 TerminalAppLib units that include the changed headers; and two negative controls, an engine unit and a
PCH unit, that failed at their planted line. The pin removal was checked the same way (its commit message has the counts).

**Not done:**
- Not built: neither dev nor production has it.
- The Search agent itself has no "activate" tool. A request in words ("activate it") still reaches `mcp__tabs__resume`,
  which only says where the open tab is; `focus:true` would bring it to the front on the PC. An in-place activation for the
  model is a prompt change, to be measured with the eval kit (`tools/ai-search-eval/`).
- `/idle`'s [Wake] still only wakes a deactivated idle tab; its first queued message starts it (§7.1).

**Live checks owed** (each install, with its bot):
1. Deactivate a tab at the PC, then find it in 🔎 Search. Its card shows 🌙, and its menu says "deactivated" and offers
   ▶ Activate · ⑂ Fork · ✕ Cancel (no 📌 button in any menu).
2. Tap ▶ Activate. The menu says it is starting, and the tab's dot fills on the PC with no window or tab switch
   (hooks.log `[nav] activate-dormant <sid8>`). Its topic appears within seconds, the tab reads Waiting for you, and a
   message sent in the topic goes in.
3. An idle tab whose claude runs offers ⏰ Wake.
4. A session with a topic offers 💬 Go to topic, which puts that topic first in the thread list.
5. A tab whose claude was `/exit`ed shows ⏹, and ▶ Activate starts it again.
6. A menu drawn for a deactivated tab, then the tab entered at the PC, then ▶ Activate: the menu reads "woken" (no second
   start).

### 21.39 📜 All Screen: the whole conversation as tall pictures (2026-10-25; in dev since 0.0.1.36, its level picker and File diffs of 2026-10-26 since 0.0.1.37, their emoji marks and the reset to Main after a pick since 0.0.1.38; in production since 0.8.0.1; its Last Turn box of 2026-10-29 in no build yet)

> The user's request (2026-10-25): "check if we can add conversation render into an image so that its like a screenshot but
> we get to see the entire claude code conversation in a tall tall image — look into that and have All Screen button"
>
> The user's follow-up (2026-10-26), after trying it on dev: "I want All Screen to actually have a second menu where we pick
> the transcript levels we have existing where default is full or can be set in settings"
>
> And (2026-10-26): "can in that second menu have a checkbox for file diffs which is overriding if we show file edits to be
> included regardless the level. by default false (use the selected lvl's default)"
>
> And, after trying the picker on dev 0.0.1.37 (2026-10-26): "1. put emoji of empty checkbox to match the checked checkbox
> 2. the star of full should be emoji 3. after picking which, reset menu to main view"
>
> And (2026-10-29): "Add another option for 'Last Turn'"

**Not from the terminal; from the transcript.**
- This machine's Claude Code runs its fullscreen renderer (`CLAUDE_CODE_NO_FLICKER=1` in `~/.claude/settings.json`). Its whole
  UI lives in the ALTERNATE screen buffer, which keeps no scrollback: a session's terminal holds one screen and nothing more,
  and the conversation scrolls inside Claude Code. The classic renderer's scrollback would not do either: it is capped by
  `historySize`, emptied by `/compact` and repainted on every resize.
- The transcript holds every turn, also for a parked tab or a window that is not up. So the picture is drawn from it, and no
  window is asked. TranscriptTurns renders the conversation turn by turn at a Copy ▸ Transcript level, following the fork /
  plan-restart chain. MarkdownBlocks parses that Markdown. A new layout puts it on a terminal grid the way Claude Code draws
  a conversation (`AgentMaster/ConversationImage.{h,cpp}`). The Screen Image renderer, extended to tall sheets, draws it
  (`AgentMaster/ScreenImage.{h,cpp}`).

**The button and the command.**
- The Session page gets a row of its own under [🖥 Screen Text] [🖼 Screen Image]: **[📜 All Screen ▸]** (`c:allscreen:<sid>`,
  48 bytes). The page now has seven rows; no existing button moved. In its first build (23d48721f, dev 0.0.1.36) the button
  drew at the Default level at once; since the follow-up it opens the level picker below. A card posted by that build opens
  the picker too: the verb is the same.
- **The level picker** (the card's third page, `CardPage::AllScreen`; MessagingModels.h `kAllScreenLevels`): the File Diffs
  box, the Last Turn box, then one level a row, least to most, each with a hint of what it adds, then [◀ Back] to the Session
  page:

  | Button | Draws |
  |---|---|
  | ⬜ File Diffs · the level's default | (a box, not a drawing: a tap checks it, below) |
  | ⬜ Last Turn · the whole conversation | (a box: a tap checks it, below) |
  | 📜 Minimal · prompts & replies | your messages and each turn's final reply |
  | 📜 Compact · + call reasons & answers | + every tool call as one line with its reason (v10, 2026-10-31), compactions, your answers, the slash commands you ran, each agent's brief and report |
  | 📜 Default · + every tool call | + every tool call on one line, and Claude's remarks between calls |
  | ⭐ Full · + commands & output | + each Bash call's exact command, the first line each call returned, how long each took |
  | 📜 Max · + written files | + every written file's content and a stats line per turn |

  Every mark is an emoji (the fourth request): the boxes ⬜ (U+2B1C) and ☑️ (U+2611 + U+FE0F: alone, U+2611 may be drawn as a
  text glyph, like the cog's U+2699) look alike, and the default level's ⭐ (U+2B50) sits beside the others' 📜. The text
  glyphs of the first build, ☐ (U+2610, which has no emoji form) and ★ (U+2605), looked out of place among them.

  A level's data is `c:allscreen-<word>:<sid>` (56 bytes at most) and runs `/allscreen <word>`. **Then the card goes back to
  its Main page** at once (the fourth request, "after picking which, reset menu to main view"): the same page flip as ◀ Back,
  at an answer's priority, so it lands before the first picture; after a refusal too ("being drawn already", a Codex
  session), since the pick is done either way and the thread says what came of it. The flip takes the tapped button away,
  and with it the spinner §21.28 keeps on a tapped button: the keyboard flipping is the visible answer, and the pictures (or
  the line saying why there are none) follow. The tap's answer itself still waits for them (no toast; past §21.28's 9 s the
  answer says the work goes on). Another level is three taps away again (⚙ Session → 📜 All Screen ▸ → the level).
  A card that starts to ring goes back to Main, as from the Session page (§21.24).
- **File Diffs** (the third request): Telegram has no checkbox, so the box is a button whose ⬜ / ☑️ shows the state and whose
  tap edits the card into the picker in the other state: ⬜ (`c:allscreen+d:<sid>`, 50 bytes) shows the checked page
  (`CardPage::AllScreenDiffs`, `☑️ File Diffs · at every level`), whose ☑️ (`c:allscreen:<sid>`) shows the unchecked one
  again. Each tap names the page it shows, so a double tap never flips twice. Nothing remembers the box: the picker always
  opens unchecked, the user's "by default false" (and a pick leaves the picker, above). The box's label was "File diffs"
  until the Last Turn box came: both are title case now, as the card's other buttons and the user's 'Last Turn'.
  - **Unchecked:** each level draws its own default. No level draws diffs by itself; Max shows each Write's whole content.
  - **Checked:** every level draws each file change as a diff under its call (`TurnsOptions::editDiffs`, below). Minimal
    hides the calls, so there the file-changing calls are listed for it, each with its diff, and nothing else. Compact lists
    every call as a one-line reason since transcript_turns v10 (2026-10-31, TRANSCRIPT_OVERLAY.md §3g), so there each diff
    nests under its call's reason line.
  - A level button on the checked page carries the box in its data (`c:allscreen-<word>+d:<sid>`, 58 bytes) and runs
    `/allscreen <word> diffs`: what the card showed is what is drawn. The page flip logs
    `[nav] remote telegram card-page <sid8> allscreen+diffs`.
- **Last Turn** (the request of 2026-10-29): the second box, under File Diffs, works the same way and combines with it.
  - **Unchecked** (`⬜ Last Turn · the whole conversation`): the level draws the whole conversation, its chain included.
  - **Checked** (`☑️ Last Turn · the newest turn only`): the level draws only the conversation's newest turn: the turn running
    now, or the one that ended last (`TurnsOptions::lastTurnOnly`, below).
  - **Four pages, one per pair of boxes** (`CardPage::AllScreen` / `AllScreenDiffs` / `AllScreenLast` / `AllScreenLastDiffs`;
    `AllScreenBoxesOf`, `AllScreenPageFor`). Each box's tap names the page with ITS box flipped and the other kept
    (`CardAllScreenPageVerb`: `c:allscreen:`, `c:allscreen+d:`, `c:allscreen+l:` 50 bytes, `c:allscreen+dl:` 51 bytes).
  - A level's data carries both boxes as shown: `+d`, `+l` or `+dl` (`c:allscreen-compact+dl:<sid>`, 59 bytes, the longest
    card data of all), and runs `/allscreen <word> [diffs] [last]`. A pick still takes the card back to Main.
  - The page flips log `[nav] remote telegram card-page <sid8> allscreen+last` / `allscreen+diffs+last` (`CardPageLogWord`).
- **The default level** wears ⭐ in place of 📜: **Full**, the user's rule, unless the cog's Messaging tab sets another
  ("All Screen's default transcript level", `messagingAllScreenLevel`: `minimal` / `compact` / `default` / `full` / `max`;
  an empty or unknown word reads as full). It applies at once (`MessagingService::Apply` → `_allScreenLevel`): the next bare
  `/allscreen` draws it and the next render of a picker moves the ⭐.
- Typed: `/allscreen [minimal|compact|default|full|max] [diffs] [last]`, the `/transcript` levels; a bare `/allscreen` draws
  the default level (not `/transcript`'s Default). `diffs` (or `diff`) is the checked File Diffs, `last` the checked Last Turn;
  the words come in any order and any case (`ParseAllScreenArgs`); two levels or an unknown word (`lastturn`, "last turn" as two
  words) get the usage line. It is in the "/" menu and the help.

**The diffs** (`TurnsOptions::editDiffs`, TranscriptTurns.h; Agentmaster's own option, not the reference's: no level and no
preset sets it, so Copy ▸ Transcript and its goldens never see it). Each file-changing call (Edit, MultiEdit, Write,
NotebookEdit) gets a ```` ```diff ```` block under its line (`EditDiffText`), read in this order:
1. Claude Code's own hunks, the result's `toolUseResult.structuredPatch`: the very lines its TUI draws, with their line
   numbers (Edit, MultiEdit, a Write over an existing file);
2. a created file (a Write with no hunks): its content as added lines from line 1 (`@@ -0,0 +1,N @@`);
3. no hunks recorded (an older Claude Code): the call's own `old_string` / `new_string` (each edit of a MultiEdit, in order;
   a NotebookEdit's `new_source` as added lines), without a hunk header, so without numbers.

A refused call (an error result: the file was not written) and one with no result (interrupted, still running) get none, and
a level that hides the calls then lists nothing for them, never an empty timeline. At Max a Write's diff takes the place of its
content block (the same lines, said once). A subagent's or teammate's changes show where its entry does: Compact and up.

**The last turn** (`TurnsOptions::lastTurnOnly`, TranscriptTurns.h `Document`; Agentmaster's own as well, set by no level).
- Only the conversation's newest turn is rendered: the last of the whole chain's turns. It keeps its number in the whole
  conversation ("Turn 31", never "Turn 1"), its own "_Before this turn_" note (a command run before it), its agents' entries
  and the notes after it ("After the last turn").
- What belongs to the whole conversation goes: the chain block, the per-session headings, and the notes before the first turn
  (kept when the newest turn is the only one, since then it IS the first). The path legend follows what the turn shows.
- The chain is still walked and every turn parsed, since the number needs them: Last Turn costs the whole parse and saves the
  rendering, the layout and most of the drawing.
- The sheet counts the rows above the first turn heading as that turn (`SheetWriter::SetTurn`), so a picture of turn 31 is
  captioned "turn 31", not "turns 1–31" (for a whole conversation those rows - the legend, the head notes - count as turn 1,
  as the captions always said).
- A transcript with no turn yet draws no turn; one that opens mid-turn draws its pseudo-turn ("Work before the first prompt").

**What a picture looks like** (`BuildConversationSheet`; looked at on real sessions of this machine): 100 columns of a 12 px
cell in Cascadia Mono, on Campbell's colors, 1,232 px wide.
- **A turn** opens with a rule: `── Turn 3 · Oct 21 20:51 → last reply 23:13 ───…`, its number bold in Claude's orange. A fork
  chain's sessions open with a heavier orange rule: `━━ Session 2 of 3 · a3a3a3a3 · forked from session 1 … ━━━`.
- **The user's message** is Claude Code's prompt: `❯` and the text on a gray band across the row. A teammate's message looks
  the same, with its `❯` in cyan under its `✉ name` line. "❯ User, typed while it worked (time)" keeps its line, dim italic.
- **Claude's work:** `●` before each remark (white) and each tool call. A call's bullet is green when it went well, red when it
  failed (`✗`), gray when no result came. At Compact, whose call lines state no outcome (each call's one-line reason,
  transcript_turns v10, 2026-10-31), every call's bullet is that neutral gray (`ConversationSheetOptions::callOutcomes`), never a
  green that would claim success. The tool's name is bold and inline code lavender. `⎿` before what a call returned
  (Full level) or the user's answer, dimmed. A compaction is an orange `✻`. The turns view's "(no tool calls)" is left out:
  Claude Code shows nothing there.
- **The reply** follows a white `●`, its Markdown kept: bold, italic, lists with their markers, headings bold, links
  underlined in blue, code blocks on a darker band with their spaces, pipe tables in Claude Code's box (§21.39.1).
- **A subagent or teammate:** an orange `●`, its name bold and its details dimmed; its work is indented two columns under it.
- **A file change** (File diffs; any ```` ```diff ```` block, so also a diff quoted in a message; `LayoutDiffBlock`) is drawn
  as Claude Code draws one, under the call's `⎿`:
  - Each line gets a gutter: its number (the new file's for an added or context line, the old file's for a removed one,
    counted from the hunk headers; 3 digits at least, wider when a number needs it), then its mark.
  - An added line sits on Claude Code's green band (rgb 34, 92, 43, `kConvDiffAddedBg`), a removed one on its red band
    (rgb 122, 41, 54, `kConvDiffRemovedBg`), from the number to the sheet's edge; a context line is plain.
  - The hunk headers draw nothing; a second hunk follows a dim `⋮`. A line longer than the row breaks at the edge and goes
    on, on its band, under its own text. Without hunk headers the gutter stays blank.
  - A quoted git diff's file header (a `diff` or `index` line, a `---` line with the `+++` line under it, before a file's
    first hunk) is dim; a lone `--- x` is the removed line `-- x` (a removed SQL comment). A `\ No newline` note is dim italic.
- The path legend, the session chain list and the turns view's notes are dimmed.
- Words wrap between words; a word longer than a row is split; a wide glyph takes two cells; a combining mark rides on its
  cell (`ClaudeCellWidth`, the widths the question previews use).

**Tall pictures** (`MeasureTallScreenImageGrid`, `PlanTallImageParts`, `RenderTallScreenSnapshotPngs`):
- **Parts.** A picture is at most 32,000 px tall: ~1,330 rows at the 24 px rows Cascadia Mono gets for a 12 px column. That
  keeps a decoded part at ~158 MB of pixels; viewers decode a picture whole and scale a very tall one down. A part starts at a
  turn when one lies in the last 40% of its room, else at a block in its last 15%, else where its room ends.
- **The cap.** At most 10 parts (`kConversationImageMaxParts`; ten parts hold ~13,300 rows). A longer conversation keeps its
  MOST RECENT rows. The first picture's top row then says how many earlier rows, through which turn, are left out, and the
  thread gets a line naming a shorter level of the picker (Default or Compact after Full or Max, Compact after Default), and,
  with File Diffs checked, "Without File Diffs the pictures are shorter too." With Last Turn checked the line names "the last
  turn", says no "through turn" (one turn's rows are all that turn's) and keeps `last` in its typed hint (`/allscreen compact last`).
  Full, the default, keeps the most per turn: the largest session measured passes the cap at Full (below).
- **Memory.** The drawing goes through a 2,048 px strip, so memory does not grow with the picture, and each part is
  PNG-encoded strip by strip (WIC `WritePixels`). A row is drawn in every strip it touches; two strip heights give the same
  pixels (tested).
- **Speed.** A run of printable ASCII in one color and face is drawn with ONE DirectWrite call. Every font a sheet uses is
  monospace, so the run's glyphs land on their cells: the test finds 0 pixels differing from cell-by-cell drawing. Anything
  else is drawn cell by cell, as the Screen Image draws it.

**The send.** Each part goes as a DOCUMENT (`sendDocument`, silent, at the answers' priority), not as a photo. Telegram shrinks
a photo to 2,560 px on its long side and refuses one past 10,000 px of width + height; a document keeps every pixel. A part
is queued as soon as it is drawn, so part 1 travels while part 2 is drawn, and the outbox keeps their order. The caption
reads `📜 <title> · conversation (<level>[ + diffs]) [· 2/4] · turns 12–31`; the file is
`conversation-<title>-<level>[-diffs][-2of4].png`. The level is always named (until File diffs, it was left out for Default):
the default is the cog's choice, so a bare caption would not say which level it is. With Last Turn the caption says what it
shows instead of "conversation" (`📜 <title> · last turn (<level>[ + diffs]) [· 2/2] · turn 31`) and the file starts so
(`last-turn-<title>-<level>[-diffs][-2of2].png`); the hooks.log line adds `+last` (`full+diffs+last`), and the thread's lines
name "The last turn" ("… could not be drawn", "… is longer than N pictures hold").

**Bounds.**
- One conversation is drawn at a time, process-wide (`kConversationImageMaxRenders`). Another request then hears "Another
  conversation is being drawn right now; ask again in a moment."
- A second request for a session whose pictures are still being drawn hears "This conversation's pictures are being drawn
  already; they come in a moment." (`_conversationImageSessions`).
- A Codex session is refused ("All Screen draws Claude Code conversations; this session is not one."), and so is a session
  with no transcript. A never-messaged fork draws its source's transcript, as `/transcript` does.

**Measured** (2026-10-25, a scratch driver over this machine's transcripts, `/O2`; the time is the whole call):

| Transcript | Level | Rows | Parts | PNG | Time |
|---|---|---|---|---|---|
| 4 MB, 1 turn | Default | 175 | 1 (1,232 × 4,232 px) | 768 KB | 0.5 s |
| 2 MB, 4 agents | Default | 1,125 | 1 (1,232 × 27,032 px) | 5.0 MB | 0.9 s |
| 5 MB, 15 turns | Full | 3,066 | 3 | 12.0 MB | 1.8 s |
| 95 MB, 11 turns | Default | 6,945 | 6 | 33.5 MB | 5.2 s (turns view 1.3 s, layout 0.06 s, drawing 3.8 s) |
| 95 MB, 11 turns | Compact | 801 | 1 | 2.7 MB | 1.7 s |
| 4 MB, 1 turn | Full | 369 | 1 (1,232 × 8,888 px) | 1.6 MB | 1.0 s (2026-10-26) |
| 2 MB, 4 agents | Full | 1,723 | 2 | 7.1 MB | 2.3 s (2026-10-26) |
| 95 MB, 11 turns | Full | 17,295 → 13,320 kept | 10 (the cap; turns 1–3 left out) | 57 MB | 12.4 s (2026-10-26) |
| 14 MB, 3 turns, 209 file changes | Default | 1,158 | 1 | 5.5 MB | 1.2 s (2026-10-26) |
| the same | Default + File diffs | 9,595 | 8 | 35.5 MB | 7.4 s (turns view 0.5 s, layout 0.08 s, drawing 6.9 s; 2026-10-26) |
| 18 MB, 5 turns | Full | 3,769 | 3 | 17.5 MB | 2.9 s (2026-10-29) |
| the same | Full + Last Turn | 588 (turn 5) | 1 | 2.7 MB | 0.9 s (turns view 0.5 s - the whole parse still runs -, drawing 0.4 s; 2026-10-29) |

Peak commit: ~315 MB for the 95 MB transcript at any level (mostly the transcript's own parse), 51–78 MB for the small ones,
134 MB for the 14 MB one with File diffs. File diffs can multiply a session that wrote much: there, 8× the rows (whole new
files are drawn line by line), and its 36 MB of parts hold the bot's one outbox for as long as they upload.

**Seen live** (dev 0.0.1.36, 2026-10-26 17:27, the user's tap): `[msg] conversation pictures of 2b655223: default, 1 of 1
part(s) sent, 631 rows (0 left out), 1232 px wide, 2630 KB, Cascadia Mono, turns view 4875 ms (38 K chars), layout 1125 ms,
drawn in 2468 ms`; the tap's answer came 12.2 s after the tap (`tap c:allscreen: answer queued 12219 ms after the tap (its
work is in)`). That is a Debug build: the scratch driver's `/O2` build laid 1,125 rows out in 16 ms (the table above), where
this Debug run took 1,125 ms for 631.

**Not changed, still open.**
- Like `/screen` and 🖼 Screen Image, the pictures are NOT redacted (§9.6's redactor is not built).
- The picture shows the turns view's content in Claude Code's look, not Claude Code's own screen. A call reads as the turns
  view writes it ("Bash — what it does: `the command` · ok"), not as Claude Code's "Bash(command)" with its output's first
  lines under it; a call's output shows only at the Full level (its first line).
- A phone's Telegram viewer may scale a very tall document down; Telegram Desktop, or a gallery app after "Save", shows it at
  full size. Not tried on a phone yet.
- Telegram only: the PC has no All Screen (Copy ▸ Transcript and Show Transcript are its views of the whole conversation).
- The parts go through the bot's ONE outbox, an upload at a time. While a big set uploads (34 MB for the largest session
  measured), the other calls wait behind it, as they do behind 📤 Send as file (§21.32.4).

**Tests.** `tests_conversation_image.cpp` → `TestConversationImage` (the m5 suite):
- The planner: coverage, the turn and block preferences, the filled fallback past `maxParts`.
- The tall renderer: REAL PNGs decoded again, with the part sizes and a colored cell at its row in each part; no seam
  between strips; `onPart`; ASCII runs equal to the screen renderer's cells; the refusals.
- The layout, on the turns view's own agents golden and on a hand-written document: the rules, the band, the bullets'
  colors, the hidden labels and "(no tool calls)", an agent's indent, `⎿`, wrapping, wide glyphs, a code block, the cap's note.
- The layout of a ```` ```diff ```` block (3c, a 40-column sheet): the numbers from the hunk headers (4 digits when one needs
  them), the bands from the gutter to the edge, the corner on the block's first row only, the `⋮` between hunks, unnumbered
  lines without headers, the lone `---` line as a removed line, the dim italic note, a quoted git diff's dim header, a long
  line broken at the edge on its band with a blank gutter.
- The turn of the rows above the first turn heading (3d): a lone turn's own note counts as that turn (31), a whole
  conversation's head (the legend) as turn 1 with turn 2's rows still turn 2's, and a pseudo-turn alone claims no number.
- A pipe table (3e, §21.39.1): Claude Code's box row by row, its widths, its vertical records, its 200-row cap.
- `RenderConversationImages` end to end on a turns fixture, and again with File diffs: exactly two more rows (its created
  file's two lines); and with Last Turn: its newest turn alone (turn 3, every part's turns 3–3), in fewer rows.
- The layout and end-to-end cases need cmark. Without the vcpkg cmark, `tests\conversation_image_stub.cpp` stands in for
  `ConversationImage.cpp` and those cases report a skip.
- `tests_turns.cpp` → `TestTranscriptTurnsEditDiffs` (File diffs' Markdown), on a synthetic transcript with every way a change
  is recorded: off, no level draws a diff; on, each level has exactly the 5 diffs (not the refused or the unanswered Edit),
  each block as written (the hunk with its header, the created file from line 1, the strings without hunks, a MultiEdit's
  edits in order, a NotebookEdit's source); below Max only lines are ADDED to the level's own render; Minimal lists just the
  file changes and opens no empty timeline; Max shows a Write once, as its diff; the reference's session fixture renders as
  its Default golden plus one diff. `TestTranscriptTurns` checks that neither the preset nor any level sets `editDiffs` or
  `lastTurnOnly`.
- `tests_turns.cpp` → `TestTranscriptTurnsLastTurn` (Last Turn's Markdown): every golden ENDS with its last turn, so all 11
  reference fixtures × 5 levels pin it byte for byte - the Last Turn render equals the golden's text from its last turn on (its
  "_Before this turn_" note in, its session heading out), after the head paragraphs Last Turn keeps (the path legend; the
  notes before the first turn of a one-turn conversation), each of which the golden writes too: 55 of 55. Then a three-session
  chain's newest turn is Turn 5 with no session heading or chain block; the synthetic two-turn transcript gives turn 2 alone,
  with File Diffs adding none of turn 1's five diffs; Minimal; and no turn renders no turn.
- `tests_messaging_card.cpp` checks the Session page's seven rows, All Screen ▸ alone on its row, and no All Screen on Main;
  and (1b, the picker) the five levels' words, verbs and settings reading (empty, unknown or overlong → Full; any case),
  the picker's rows (the File Diffs box, the Last Turn box, then one level a row, least to most, names, hints and verbs, ⭐ on
  Full, the ⭐ following a set default, Back to the Session page, the same for every state), the three checked pages (☑️ on
  the right box, the levels' `+d` / `+l` / `+dl` verbs, the same labels), each box flipping only itself on all four pages,
  every mark an emoji on all four (⬜ U+2B1C, ☑ with U+FE0F, ⭐ U+2B50; no text box U+2610 or text star U+2605), the pages'
  round trip (`AllScreenPageFor` / `AllScreenBoxesOf`, the page verbs, `CardPageLogWord`), the level verbs' round trip with
  every pair of boxes and their refusals (`+ld`, `+dd`, a bare `+`, `+d+l`), `ParseAllScreenArgs` (any order and case, `diff`
  too, `last`; two levels or an unknown word - `lastturn`, "last turn" - refused), the 59-byte data, and the setting's round
  trip through settings.json.
- Not in the suite: the reset to Main after a pick lives in the service's button handler, which needs Telegram (the live
  check below, 1).

**Checked** (2026-10-25, before any build; in dev since 0.0.1.36, nothing tried in Telegram yet):
- The m5 suite, isolated (scratch outputs, a wiped scratch profile): 9,977 checks; the final run's only failures are the
  three known `TestTaskbarBadge` ones. Three earlier runs each also failed one real-time scheduler check, a different one each
  time (the load flake). Every new check passed in every run.
- `cl /Zs` with the last Debug build's recorded command lines (the app's `/W3 /WX` plus `/we4189 /we4100 /we4242 /we4389
  /we4244`) passes for: `ScreenImage.cpp`; `ConversationImage.cpp` (with `ScreenImage.cpp`'s line); `Messaging.Inbound.cpp`,
  `Messaging.cpp`, `Messaging.Files.cpp`, `Messaging.Menus.cpp`, `Messaging.Questions.cpp`, `Engine.cpp`,
  `MessagingSearchBridge.cpp`; and the PCH units `TerminalPage.AgentEngine.cpp` and `AgentManagerContent.Settings.cpp`.
- Negative controls fail as they must: a planted unused local and a narrowing give C4189 and C4244; a probe on the new verb
  gives C2338. The harness's no-cmark configuration (the stub) compiles at `/W3 /WX`.
- ⚠ The messaging service gained data members (`_conversationImageRenders`, `_conversationImageSessions`), and a new unit
  joins TerminalAppLib: a build over older intermediates must purge (the build-install skill's §5.8).

**Checked, the level picker** (2026-10-26, before any build; in dev since 0.0.1.37):
- The m5 suite, isolated: 10,139 checks; the only failures are the three known `TestTaskbarBadge` ones.
- `cl /Zs` with the recorded Debug lines passes for `Messaging.Inbound.cpp`, `Messaging.cpp`, `Persistence.cpp`,
  `Messaging.Files.cpp`, `Messaging.Menus.cpp`, `Messaging.Questions.cpp`, `Engine.cpp`, `MessagingSearchBridge.cpp`,
  `ConversationImage.cpp`, and the PCH units `AgentManagerContent.Settings.cpp`, `AgentManagerContent.cpp` and
  `TerminalPage.AgentEngine.cpp`; a probe asserting the opposite of the new table's Full row fails with exactly C2338.
- ⚠ `SessionModels.h` (AppSettings), `AgentManagerContent.h` and the messaging service (`_allScreenLevel`) gained members:
  a build over older intermediates must purge (dev 0.0.1.37's was a clean build).

**Checked, File diffs** (2026-10-26, before any build; in dev since 0.0.1.37):
- The m5 suite, isolated: 10,198 checks, every new one passing in each of three runs, all 55 goldens byte-identical. The only
  failures are the three known `TestTaskbarBadge` ones; one run also failed one real-time scheduler check (the load flake),
  which a rerun of the same exe passed.
- A negative control (mutated copies in the scratchpad, the repo untouched): with a refused Edit given a diff and a lone `---`
  line read as a header, exactly the ten checks aimed at them fail (seven `TurnsEditDiffs`, three `diff:`).
- `cl /Zs` with the recorded Debug lines passes for `TranscriptTurns.cpp`, `ConversationImage.cpp`, `Messaging.Inbound.cpp`,
  `Messaging.cpp`, `Messaging.Files.cpp`, `Messaging.Menus.cpp`, `Messaging.Questions.cpp`, `Engine.cpp`,
  `SessionSearchTools.cpp`, `MessagingSearchBridge.cpp`, and the PCH units `AgentManagerContent.Settings.cpp`,
  `AgentManagerContent.cpp`, `TerminalPage.AgentEngine.cpp`, `AgentTabOverlay.Actions.cpp`, `AgentTranscriptOverlay.cpp`
  (every unit that includes a changed header). Probes through the same line: an unused local gives C4189, a false
  `static_assert` on the new suffix C2338, and true ones on the band colors, the verb and `editDiffs`' default pass. The
  harness's no-cmark configuration compiles at `/W3 /WX`.
- Looked at (the scratch driver, `/O2`): a synthetic session at Default with File diffs, and a real hunk of this machine (its
  numbers 23–45, context, added lines, long lines broken at the edge) — Claude Code's own diff look.
- ⚠ `TurnsOptions` gained a member (`TranscriptTurns.h`, included through `MessagingModels.h` by most of the messaging units)
  and the messaging service's members changed above: a build over older intermediates must purge (dev
  0.0.1.37's was a clean build).

**Checked, the emoji marks and the reset to Main** (2026-10-26, before any build; in dev since 0.0.1.38):
- The m5 suite, isolated: 10,271 checks, all 55 goldens byte-identical; the only failures are the three known
  `TestTaskbarBadge` ones. The card checks pin ⬜ U+2B1C, ☑ U+2611 + U+FE0F and ⭐ U+2B50, and that neither text glyph
  (U+2610, U+2605) comes back on either page.
- `cl /Zs` with the recorded Debug lines passes for `Messaging.Inbound.cpp` (the handler), `Messaging.cpp`,
  `Messaging.Files.cpp`, `Messaging.Menus.cpp`, `Messaging.Questions.cpp`, `Messaging.Status.cpp`, `Engine.cpp`,
  `SessionSearchTools.cpp`, `Persistence.cpp`, `MessagingSearchBridge.cpp`, and the PCH units
  `AgentManagerContent.Settings.cpp` (the cog's tooltip names the ⭐), `AgentManagerContent.cpp`, `TerminalPage.AgentEngine.cpp`.
- No data member changed here (labels, one handler call, comments; `SessionModels.h` only in a comment); the purge the
  `/status` commit (§21.40) asks for covers the next build anyway.

**Checked, Last Turn** (2026-10-29, before any build):
- The m5 suite, isolated (its voice fixtures copied beside the exe too): 11,045 checks, all 55 goldens byte-identical, 55 of
  55 last turns equal to their golden's tail; the only failures are the three known `TestTaskbarBadge` ones (one run also
  failed a real-time scheduler check, the load flake, which a rerun of the same exe passed).
- A negative control (mutated copies in the scratchpad, the repo untouched): with the skipped turns no longer counted (the
  newest turn becomes "Turn 1") and the sheet no longer claiming the rows above the first heading, 45 of the 55 golden tails
  fail (the 10 left are the two one-turn fixtures, where Turn 1 is right), and so do the chain's Turn 5, the two synthetic
  turn checks, both claim checks and the end-to-end check.
- `cl /Zs` with the recorded Debug lines passes for every unit that includes a changed header: `TranscriptTurns.cpp`,
  `ConversationImage.cpp`, `Messaging.Inbound.cpp`, `Messaging.cpp`, `Messaging.Files.cpp`, `Messaging.Menus.cpp`,
  `Messaging.Questions.cpp`, `Messaging.Status.cpp`, `Messaging.Voice.cpp`, `Engine.cpp`, `SessionSearchTools.cpp`,
  `MessagingSearchBridge.cpp`, and the PCH units `AgentManagerContent.Settings.cpp`, `AgentTabOverlay.Actions.cpp`,
  `AgentTabOverlay.Summary.cpp`, `AgentTabOverlay.cpp`, `AgentTranscriptOverlay.cpp`, `TerminalPage.AgentEngine.cpp`. Probes
  through the same line: true asserts on the two page verbs and `lastTurnOnly`'s default pass, an unused local gives C4189,
  a false one on the new suffix C2338.
- Looked at (the scratch driver, `/O2`): the reference's session fixture's last turn at Full - its own "/cost" note, the rule
  "Turn 3", the prompt, the work, the reply - one part, turns 3–3.
- ⚠ `TurnsOptions` and `ConversationImageOptions` gained a member (`TranscriptTurns.h`, included through `MessagingModels.h`
  by most of the messaging units): the next build must purge.

**Check after the build** (dev, with the bot):
1. A session's card → ⚙️ Session: [📜 All Screen ▸] alone under the two screen buttons. Tap it: the keyboard flips to the
   picker — ⬜ File Diffs, ⬜ Last Turn, five levels, ⭐ Full, ◀ Back (hooks.log `[nav] remote telegram card-page <sid8>
   allscreen`); the ⬜ and the ⭐ are drawn as emoji, like the 📜 beside them. Tap a level: the card's keyboard goes back to Main at once
   (`[nav] remote telegram card-page <sid8> main`), then one or more documents `conversation-<title>-<level>….png` arrive in
   order, captioned with their level, part and turns. Opened, each shows the conversation in Claude Code's look. ◀ Back (on
   the picker) still returns to the Session page.
1b. The cog's Messaging tab → "All Screen's default transcript level" → Compact → Save: the picker's ⭐ moves to Compact at the
   card's next render, and a bare `/allscreen` draws Compact (the level is in the hooks.log line).
1c. File Diffs: the picker opens with ⬜ File Diffs; tap it: the card shows ☑️ File Diffs · at every level, the two boxes alike
   (hooks.log `[nav] remote telegram card-page <sid8> allscreen+diffs`); tap ☑️: back to ⬜. Checked, tap Minimal in a session that edited
   files: the documents are `conversation-<title>-minimal-diffs….png`, captioned `(minimal + diffs)`, and show only the
   prompts, the replies and each file change with its numbered lines on green / red bands. Tap Full checked: every call, each
   Edit / Write with its diff. `/allscreen compact diffs` typed: the same as the checked Compact; `/allscreen full compact`:
   the usage line.
1d. Last Turn (2026-10-29): in a session of several turns, tap ⬜ Last Turn: the card shows ☑️ Last Turn · the newest turn only
   (`… card-page <sid8> allscreen+last`); tap ⭐ Full: the card goes back to Main, and ONE document
   `last-turn-<title>-full.png` arrives, captioned `📜 <title> · last turn (full) · turn N` - N the turn's number in the whole
   conversation - showing that turn alone (its prompt, its work, its reply; its "Before this turn" note above it when a command
   ran before it). Both boxes checked (`… allscreen+diffs+last`): the newest turn with its file changes as diffs,
   `last-turn-<title>-full-diffs.png`. While a turn runs, Last Turn draws it as far as it got. `/allscreen last` typed: the
   same at the default level; `/allscreen last turn`: the usage line.
2. hooks.log: `[msg] conversation pictures of <sid8>: <level>[+diffs][+last], N of N part(s) sent, <rows> rows (0 left out), 1232 px wide,
   … KB, Cascadia Mono, turns view … ms (… K chars), layout … ms, drawn in … ms`, and `[nav] remote telegram /allscreen
   <sid8> -> ok`. (Seen on dev 0.0.1.36 before the picker; above.)
3. A second request while the pictures are drawn (the picker opened again and a level tapped — the first pick took the card
   back to Main — or `/allscreen` typed twice): "This conversation's pictures are being drawn already…", and the card goes
   back to Main all the same. Two sessions at once: "Another conversation is being drawn right now…" (`-> busy`).
4. `/allscreen compact` in a long session: shorter pictures named `conversation-<title>-compact….png`. `/allscreen bogus`:
   the usage line, naming the default level. A bare `/allscreen` in a very long session: Full passes the 10-picture cap, and
   the thread gets "… are left out. A shorter level draws more of it: Default or Compact in 📜 All Screen ▸ …".
5. A parked tab draws too (no window is asked). A Codex session: "All Screen draws Claude Code conversations; this session is
   not one." (`-> refused:not-claude`).
6. On a phone: open a tall part from Telegram, and from the gallery after Save; note whether the viewer keeps the text
   readable.

#### 21.39.1 Tables: Claude Code's own box (2026-11-17; in no build yet)

> The user's report (2026-11-17): "the telegram all screen feature creates an image of text that should be showing tables
> but i think text is not monospaced so the table is all messed up / or maybe we need markdown renderer to deal with tables"

**What was wrong.**
- The font was never the cause. Every font a sheet uses is monospace (Cascadia Mono), and each glyph lands on its cell (the
  batched-runs test above finds 0 pixels apart).
- The pictures parsed the Markdown without `MdParseOptions::tables`. So a pipe table reached the sheet as a paragraph of its
  raw `| a | b |` lines:
  - nothing padded a cell, so the pipes of two rows never lined up;
  - a cell's `**` and backtick marks were drawn as styles, not as characters, so a row with bold or code came out shorter;
  - a long row wrapped onto the next line.

**Now.** The pictures parse with `tables` on (`RenderConversationImages`). A `MdBlockKind::Table` block is drawn by
`LayoutTableBlock` (`ConversationImage.cpp`) the way Claude Code's TUI draws a table. The rules come from its own table
renderer, read in the bundle of Claude Code 2.1.322 (`~/.local/bin/claude.exe`: `qr`, `Kt`, `xe`, `cqr`, `lt`; the
constants `De=3`, `Be=4`, `hs=4`, `_r=200`):

```
● ┌───────┬──────┬───────┐
  │ Name  │ Size │ State │
  ├───────┼──────┼───────┤
  │ alpha │   12 │  ok   │
  ├───────┼──────┼───────┤
  │ beta  │    7 │   x   │
  └───────┴──────┴───────┘
```

- **The box.**
  - `┌─┬─┐` over the header, `├─┼─┤` under it and between every two body rows, `└─┴─┘` at the bottom; a blank on each side
    of a cell.
  - A table with only its header row is the top, the header, its rule and the bottom.
  - The borders are in the block's text color: Claude Code prints them unstyled.
- **The cells.**
  - The header row is centered. A body cell follows its column's alignment: `:--` left, `--:` right, `:-:` centered, a plain
    `---` left. Centering puts the odd blank on the right (`cqr`).
  - A cell shorter than its row sits in its middle, with `floor((row lines − cell lines) / 2)` lines above it.
  - A cell's inline Markdown is drawn as in a paragraph: bold bright and bold, inline code lavender, a link underlined.
  - A line break or a tab in a cell reads as a blank, and the blanks at its ends are trimmed.
  - A wide glyph takes two columns, and a combining mark rides on its cell (`ClaudeCellWidth`).
- **The widths** (`qr`). `ideal` is a column's longest cell on one line and `least` its longest word, both at least 3 (`De`).
  The room for the cells is the terminal's width − (1 + 3 × columns) − 4 (`Be`), at least 3 per column. Then:
  1. the ideal widths, when they fit: every cell on one line;
  2. else, when the longest words fit: each column gets its longest word plus a share of what is left, in proportion to how
     much more its longest cell would take (each share floored, so the columns may end a few cells short of the room);
  3. else the longest words scaled down to the room (at least 3 each), and words broken where they must be.
- **The wrap** (`xe`, `WrapTableCell`): each cell wraps in its column as Claude Code wraps it, with wrap-ansi and
  `{ hard, trim: false, wordWrap: true }`. Words stay whole, and a word that does not fit starts the next line. Two effects
  of `trim: false` show in a box, and the pictures keep them:
  - the blank at a break stays at the END of its line, so a right-aligned or centered line that broke sits a column further
    left than the cell's last line;
  - after a line filled to the column, the next line STARTS with that blank.
  In step 3 a word wider than its column is broken into pieces that fill the column. Its first piece goes on the current line
  when that costs no extra line (wrap-ansi's own rule).
- **The vertical records** (`Kt`). A table is drawn as Claude Code's records instead of a box when its box would still be
  wider than the terminal less 4, or when one of its rows would wrap into more than 4 lines (`hs`):
  - a line `Header: value` per cell, the header and its colon bold;
  - a cell with neither a header nor a value is left out; an empty value under a header keeps its line;
  - a long value wraps to the room, its next lines two columns in;
  - a rule `─` of min(40, room − 1) between two rows;
  - a table with only its header row lists its header cells, one per line, unlabeled, their styles kept.
- **The cap.** At most 200 body rows are drawn (`_r`). Claude Code's own note under the table counts the rest:
  `… 1,001 more rows not shown`, dim italic, thousands grouped, "row" for one. Under records, a rule comes before it. The
  parser's per-block cap (20,000 characters, `kConversationBlockMaxChars`) keeps the header and the rows that fit, with the
  sheet's "cut here" note.
- **The terminal's width.**
  - The sheet's 100 columns stand for Claude Code's terminal: a reply's table gets the widths it gets on a 100-column
    terminal (the reply's `● ` is 2 of them; the margin of 4 leaves room for it).
  - A table indented further, in an agent's work or a list, gets as many columns less as its extra indent.
  - Records wrap to the sheet's room. Claude Code's own record lines can reach one column past its message box, where Ink
    breaks them again; the pictures keep each line within the room.
- **In a prompt** (the user's or a teammate's message), a table is drawn on the prompt's band across the whole row, like the
  message's other Markdown in the pictures.

**Tests** (`tests_conversation_image.cpp` 3e; `ConvLayout` parses as `RenderConversationImages` does, tables on):
- **The box** at 100 columns, row by row: the borders at each column's widest cell, the centered header, left / right /
  center bodies, a rule between two body rows, a bold cell bright and bold, a code cell lavender, the borders in the text
  color, no `|` left. Also a reply that is only a table, which gets its `●` on the top border.
- **The widths** at 40 columns: 5 and 24, the long cell in three lines, the short cell on the middle one.
- **The wrap:** a right-aligned cell's broken lines end with the break's blank and its last line does not; after a line that
  fills its column, the next line starts with a blank.
- **The records** at 30 columns: one line per cell, `F: six` five lines under `A: one`, the 27-column rule, the bold label.
  Also a row taller than four lines, which sends the table to records.
- **Header-only tables:** the box (top, header, rule, bottom), and the records (the cells unlabeled, a bold one still bold).
- **The cap:** 1,201 body rows draw `r0`–`r199`, then `… 1,001 more rows not shown` under the bottom border.
- **A prompt's table** on the band, each row as wide as the sheet.
- **A wide glyph** takes two columns, and each row of the box is as wide as its border.

**Checked** (2026-11-17, before any build):
- The m5 suite, isolated (scratch outputs, a wiped scratch profile): 13,792 checks, the 25 new ones included. The only
  failures are the three known `TestTaskbarBadge` ones. An earlier run also failed one real-time scheduler check (the load
  flake), which nothing here touches.
- A negative control (mutated copies on Q:, the repo untouched) made five changes. Each failed exactly the checks aimed at it:
  - centering with the odd blank on the left: the header and center-aligned body checks;
  - no new row before the blank after a full row: the "line that fills its column" check;
  - the break's blank trimmed off each line: the right-aligned wrap check;
  - the records' rule one column longer: the rule check;
  - a cap of 199 rows: the cap check.
- `cl /Zs` of `ConversationImage.cpp` with the worktree build's recorded line (the app's `/W3 /WX` plus `/we4189 /we4100
  /we4242 /we4389 /we4244`) passes. The two changed headers changed only in comments. A probe unit including it fails with
  exactly C4189 (an unused local) and C2338 (a false `static_assert` on `kTableMaxBodyRows`).
- Looked at: four sample tables drawn to PNGs by the real renderer:
  - a comparison table: the box, the alignments, a bold and a code cell;
  - a wrapped settings table: its cells broken by words, one line starting with the break's blank after a full one;
  - a 12-column table: Claude Code's records;
  - a table in a prompt, on the band.

**Check after the build** (dev, with the bot):
1. Ask a session for a small comparison table, then 📜 All Screen ▸ ⭐ Full. The picture shows the table in Claude Code's
   box, its columns lined up as the session's terminal shows them.
2. A table of a dozen columns shows as the vertical records.
3. A table with a long text column wraps inside its box, as in the terminal.

### 21.40 `/status`: what Claude Code's own /status shows — its Status tab, the account, the plan usage (2026-10-26; in dev since 0.0.1.38, in production since 0.8.0.1)

> The user's request (2026-10-26): "When user send in telegram /status, we need to get all the info we can see in claude code
> status and other tabs like usage to be sent to the user."

**What Claude Code's `/status` shows** (2.1.310, measured on this PC: a throwaway session's dialog driven tab by tab on a ConPTY
with the claude-wrap-ConPTY driver, and its bundle read). A dialog with four tabs:

| Tab | What it shows |
|---|---|
| Status | Version · Session name (the `/rename` title, else the generated one; "/rename to add a name") · Session ID · Session kind · Peer address · cwd · Login method · Organization · Email · Cloud sessions · Anthropic base URL; then Model · MCP servers ("N connected, N failed · /mcp", when there are any) · Setting sources · Managed settings (remote) · Organization policy · Auto mode server; then diagnostics (instruction files too large for performance, …) |
| Config | ~50 settings (Auto-compact, Thinking mode, Verbose output, Theme, Model, …) behind a search box |
| Usage | the PROCESS's own Session block (Total cost, Total duration (API / wall), Total code changes, "Usage: N input, N output, N cache read, N cache write"), the plan's limits with bars (Current session · Current week (all models) · Current week (&lt;model&gt;), each "N% used · resets …"), "What's contributing to your limits usage?" (the last 24 h and 7 days of this PC's sessions), Usage credits |
| Stats | an activity heatmap and all-time totals: favorite model, total tokens, sessions, longest session, active days, streaks |

**Nothing is typed into the session.** Opening `/status` in a session's terminal would show the dialog on the PC, write two
lines into its transcript (`/status`, then "Settings dialog dismissed" — seen in the user's own transcripts), need an empty
input box (an unsent draft stashed and restored), and need a running claude (a parked tab has none); the tabs are switched by
keys pressed blind. So the bot reads the same facts OUT OF BAND (`AgentMaster/ClaudeStatus.{h,cpp}`):

| Row | Where it comes from |
|---|---|
| Version | claude's presence heartbeat (`~/.claude/sessions/<pid>.json` `version`) while it runs, trusted only when the row names this conversation; else the transcript's newest response line, marked "(its last run)" |
| Session name | the transcript's newest `custom-title` (a `/rename`), else its newest `ai-title` — the dialog's own rule (`currentSessionTitle ?? currentSessionAiTitle` in the bundle); no row when neither exists |
| Session ID · cwd | the registry (the conversation id; the live cwd, else the working folder) |
| Model | the transcript's `model` attachment — Claude Code's own name and id ("Opus 5.5 (1M context) (`claude-opus-5-5[1m]`)") — when the newest response asked for that id; else the id the newest response asked for (`requestedModel`: a `/model` switch shows there first); else the observer's model |
| Effort · Permission mode | the newest response line's `effort`, the newest `permission-mode` line; else what the observer read from the process |
| Context | the registry's context size (the scanner's), else the newest response's input + cache read + cache write + output |
| MCP servers | the `deferred_tools_delta` attachments folded as Claude Code folds them: added tool names in, removed ones out, the fold reset at each compact boundary (Claude Code then announces every tool again); a server is a tool's `mcp__<server>__` prefix; pending, needs-auth and failed are the newest delta that carries each list — a failure with Claude Code's own reason ("claude-fleet: Version negotiation probe timed out after 5000ms") |
| Memory | the `instructions` attachments: one without a `changed` key lists every instruction file (path and kind: User, Project, AutoMem, …), one with it updates the files it names |
| Additional directories | the newest `environment` attachment's `additionalWorkingDirectories` (the folders `/add-dir` added) |
| Claude | the heartbeat's word (busy · idle · waiting (what for) · shell), the pid and how long it runs; else "not running — the tab is parked; a message here or /activate starts it", "exited — /reactivate starts it again" |
| Account | `claude auth status --text`: the Status tab's account rows in Claude Code's own words (Login method, Organization, Email, Anthropic base URL); ~0.5 s |
| Plan usage | `claude -p /usage --output-format json`: the Usage tab's limits and contributions as Claude Code prints them headless. A LOCAL command — no model call (`num_turns` 0, `total_cost_usd` 0, `local_command` "usage", measured) — ~6 s, most of it the scan of this PC's recent sessions behind "What's contributing" |
| This conversation | the transcript's responses, each counted ONCE by its message id (Claude Code writes one line per content block, repeating the usage): input, output, cache read and cache write tokens, worded like the Usage tab's row; the number of responses and compactions. A synthetic line (an API error's placeholder) is no response |

Not shown, because nothing out of band records them: Session kind (a tab is always "interactive"), Peer address, Cloud
sessions, Setting sources, Managed settings, Organization policy, Auto mode server; the Config tab (local settings, ~50 rows);
the Usage tab's process cost and durations (the live process's own counters — a headless run's are zero); the Stats tab
(computed when it is opened; `~/.claude/stats-cache.json` holds a copy as old as the last time the tab was opened).

**The headless runs** (`ClaudeStatus.cpp`: `RunClaudeCapture`, `ClaudeStatusProbe`, one per process: `SharedClaudeStatusProbe`):
- The child is the claude.exe every session runs (`Engine::claudeExePath`, through the new `ServiceHooks::claudeExe`), by full
  path (never the PATH shim), hidden (`CREATE_NO_WINDOW`), created SUSPENDED into a kill-on-close job object (a timeout or
  Agentmaster's end ends it with everything it started), with only its three standard handles inherited
  (`PROC_THREAD_ATTRIBUTE_HANDLE_LIST`), standard input NUL (an open, silent stdin costs a headless claude 3 s), standard
  output and error read by two threads, its working folder the active profile.
- Its environment is Agentmaster's own minus every variable of a parent Claude Code session or terminal tab
  (`BuildHarnessEnvironment`'s list), with `AM_HARNESS=claude-status` (the Fleet Observer and the CLI skip it),
  `DISABLE_AUTOUPDATER=1` (a child must never update the user's claude.exe) and `CLAUDE_CODE_DISABLE_AUTO_MEMORY=1` — without
  it a headless run leaves an empty `projects\<folder>\memory\` behind (measured). With it, a run leaves nothing under
  `~/.claude` and no project entry in `~/.claude.json` (measured).
- `/usage` runs with `--no-session-persistence --strict-mcp-config --tools "" --setting-sources "" --settings {"verbose":false}`:
  no transcript, no MCP server, no hook, no plugin, one JSON object (the user's `verbose` turns the answer into an array of
  every message; the reader takes an array's last result too). `auth status` keeps the default setting sources, so a base URL
  the user's settings set shows as the dialog shows it; it starts no session.
- Safety of the model: `/usage` is asked only of a claude.exe whose file version is 2.1.310 or newer (the measured version;
  `ClaudeVersionRunsHeadlessUsage`), because an older one could send the text "/usage" to the model — a paid call for nothing.
  An answer that came from a MODEL turn anyway (no `local_command` "usage", or turns taken) LATCHES: that claude.exe (its path,
  size and write time) is never asked again in this run, and the report says why.
- One run at a time per command; a second caller waits for the run in flight (single flight). A good answer is reused: the
  account 10 minutes, the usage 60 s (the report says "(read 40s ago)"); a failed answer is never reused. Time limits: 20 s for
  `auth status`, 60 s for `/usage`.

**What the bot sends.** In a session's topic `/status` keeps its card copy (§21.24; `/card` stays the copy alone) and then the
REPORT, as a reply to the command, from a worker thread of its own (`Messaging.Status.cpp`: `_startClaudeStatusReport`;
`MessagingStatus.h` lays it out). The live run on this PC (a scratch driver over the real claude.exe and a 10.8 MB transcript,
2026-10-26):

```
📊 Claude Code status · Agentmaster

Status
Version: 2.1.310 (its last run)
Session ID: 11ad3802-b477-4365-90b8-705dcb7db31d
cwd: K:\source\Agentmaster
Model: Opus 5.5 (1M context) (claude-opus-5-5[1m])
Effort: max
Permission mode: bypassPermissions
Context: 413.8k tokens
MCP servers: 7 connected, 1 failed
  catalog, chrome-devtools, claude_ai_Claude_Docs, claude_ai_Gmail, claude_ai_Google_Calendar, claude_ai_Google_Drive, tampermonkey
  ✖️ claude-fleet: Version negotiation probe timed out after 5000ms
Memory: 3 files
  C:\Users\ELI\.claude\CLAUDE.md (User)
  K:\source\Agentmaster\CLAUDE.md (Project)
  C:\Users\ELI\.claude\projects\K--source-Agentmaster\memory\MEMORY.md (AutoMem)

Account
Login method: Claude Max account
Organization: …
Email: …
Anthropic base URL: http://127.0.0.1:18764

Plan usage
You are currently using your subscription to power your Claude Code usage

Current session: ▰▱▱▱▱▱▱▱▱▱ 14% used · resets Oct 26, 10:19pm (Asia/Jerusalem)
Current week (all models): ▰▰▰▰▰▰▰▰▰▰ 100% used · resets Oct 27, 7:59pm (Asia/Jerusalem)
Current week (Fable): ▱▱▱▱▱▱▱▱▱▱ 0% used · resets Oct 27, 8pm (Asia/Jerusalem)

▸ What's contributing to your limits usage?   (an expandable quote: Last 24h · 4884 requests · 12 sessions, …)

This conversation (its transcript)
Usage: 832 input, 583.7k output, 202.1m cache read, 2.0m cache write
Responses: 416 · 1 compaction

Read 19:11 · the session from its transcript and claude's heartbeat; the account and the plan usage as Claude Code prints them
```

- Every line of `/usage` is kept in its order; a LIMIT line ("&lt;title&gt;: N% used · resets …") gets a ten-cell bar (▰ per 10 %
  rounded half up, at least one cell above 0 %); a line this build cannot read as a limit still shows, without a bar. The
  "What's contributing" section goes into an expandable quote, cut at 2,400 characters.
- A message holds at most 3,800 characters (under Telegram's 4,096: the HTML is never shorter than the text Telegram counts).
  A longer report goes as two messages, split between whole sections before the contributions quote — never inside a quote.
  MCP server names stop at 24 and instruction files at 8, each with "+N more".
- A failed read says why ("⚠️ Claude Code was not found on this PC", "⚠️ claude /usage did not answer within 60 s"), and an
  error Claude Code printed itself is quoted (an account with no plan usage, for one).
- In 🔎 Search and in the chat's main view, `/status` keeps the bot's line ("Agentmaster — connected … · N topic(s)"; before
  §21.40 the main view answered every command but `/help` with the bot's introduction) and then sends "📊 Claude Code ·
  account and plan usage": the account and the plan usage alone, which are the account's, not a session's.
- A Codex session's topic gets one line: Claude Code's status, account and plan usage are read for Claude Code sessions.
- At most two reports are read at once (`kClaudeStatusMaxReports`); a third is told to ask again in a moment.

**Logs.** hooks.log: `[claude-status] account: 4 line(s) in 532 ms (exit 0)`, `[claude-status] usage: 1389 chars in 6468 ms
(exit 0)` (or why it failed), `[msg] status report of <sid8>: 1 message(s) in … ms; account ok|cached Ns|failed (…), usage
…, transcript N lines (M parsed)`, `[nav] remote telegram /status <sid8> -> ok, report|busy|not-claude|failed`, `[nav] remote
telegram /status (fleet) -> report`; a latch: `[claude-status] usage: ⚠ this claude.exe answered /usage with a MODEL turn …`.

**The code.** `AgentMaster/ClaudeStatus.h` (pure: the version gate, `ParseClaudeStatusLines`, `ParseClaudeUsageAnswer`,
`ParseClaudeUsageLimitLine`, `IsClaudeUsageContributionsHeading`, `FormatClaudeTokenCount`, `GroupClaudeCount`,
`McpServerOfToolName`, `ClaudeTranscriptStatusLineWanted` — a filter on the raw UTF-8 bytes, so a 100 MB transcript of tool
output costs a read, not a parse — and `ClaudeTranscriptStatusReader`; plus the OS half's declarations); `ClaudeStatus.cpp`
(`RunClaudeCapture`, `ReadClaudeTranscriptStatusFile`, `ClaudeStatusProbe`); `MessagingStatus.h` (pure: the report's
sections, `BuildClaudeStatusReport`); `Messaging.Status.cpp` (the service's sixth TU: `_startClaudeStatusReport`); Messaging.h
(`ServiceHooks::claudeExe`, the declaration); Messaging.Inbound.cpp (the session topic's `/status`, Search's and the main
view's, the help lines); Messaging.cpp (the "/" menu's line); Engine.cpp (the hook); TerminalAppLib.vcxproj.

**Tests.** `tests_claude_status.cpp` → `TestClaudeStatus` (the m5 suite, 72 checks): the readers on the texts Claude Code
2.1.310 printed here (the auth lines, the JSON answer — a result, a verbose array, a line before it, an error, a MODEL turn, not
JSON, blank — the limit lines and the contributions heading, the token and count wording, the MCP tool names); the transcript
fold on 2.1.310's own line shapes (a response's two lines counted once, a synthetic line not at all, the MCP fold restarted at a
compact boundary with the failure kept, pending and needs-auth, the instruction files' full list and update, a `/model` switch,
the titles, the folders, a quoted pair and a nested one, Hebrew next to a needle); the layout (every section in order, the
model's name or its bare id, the bars at 0 / 7 / 98 %, the escaping, a reused usage's age, a parked tab, an exited claude, no
transcript, the failures, the fleet report, the split of a long report); the transcript FILE read (a BOM, CRLF, a line across
the 1 MiB chunk, a torn last line) against the in-memory fold; the child runner with cmd.exe (output, standard error, exit code,
working folder, the scrubbed environment, a timeout that also ends the child's child, a missing executable); the probe's cache
and report slots with cmd.exe standing in. claude is never started by the suite.

**Checked** (2026-10-26, on this PC, nothing built): the m5 suite isolated on `git archive HEAD` + this change (`Q:\tmp\
m5iso-f15a`, a scratch profile): 10,270 checks, the three known `TestTaskbarBadge` failures only. `cl /Zs` with the app's own
Release command lines (`/W3 /WX` + its `/we` list) on `Messaging.Status.cpp` and `ClaudeStatus.cpp` (borrowing
`Messaging.Menus.cpp`'s line) and on `Messaging.Inbound.cpp`, `Messaging.cpp`, `Engine.cpp`, `Messaging.Menus.cpp`,
`Messaging.Questions.cpp`, `Messaging.Files.cpp`: no diagnostic; a negative control (an unused local appended to a copy of
`Messaging.Status.cpp`) failed with exactly C4189 at its line. A scratch driver linked with the suite's objects ran the real
reads: the 10.8 MB transcript folded in 609 ms (an unoptimized build: 3,963 lines, 1,237 parsed), `auth status` in 532 ms,
`/usage` in 6,468 ms, the second `/usage` from the cache in 0 ms; the report above is its output.
⚠ `Messaging.h`'s `ServiceHooks` grew a member (`claudeExe`, held by value in MessagingService) and two TUs join
TerminalAppLib: a build over older intermediates must PURGE (the build-install skill's §5.8); dev 0.0.1.38's was a clean build.

**Check after the build** (the dev bot):
1. `/status` in a live session's topic: the card copy at once, then within ~7 s "📊 Claude Code status · <title>" as a reply to
   the command; hooks.log `[claude-status] account …`, `[claude-status] usage …`, `[msg] status report of <sid8> …`, `[nav]
   remote telegram /status <sid8> -> ok, report`. The Version row has no "(its last run)" (the heartbeat was read), and the
   Claude row says busy / idle with the pid.
2. `/status` again within a minute: the report at once, "Plan usage (read Ns ago)".
3. `/status` in 🔎 Search: the bot's line, then "📊 Claude Code · account and plan usage". The same in the chat's main view.
4. A parked tab: "Claude: not running — the tab is parked …", the other rows from its transcript. A Codex topic: the one line.
   `/card`: the copy alone, no report.
5. A session with a failed MCP server (start one with a server that cannot connect): its ✖️ line with Claude Code's reason.
6. Task Manager during a report: one hidden `claude.exe` for ~6 s, gone afterwards; the External column shows nothing new.

**Not changed, still open.**
- Like everything the bot sends, the report is NOT redacted (§9.6 is not built): it carries the account's e-mail address and
  this PC's paths.
- The rows Claude Code keeps only in its process (Session kind, Peer address, Cloud sessions, Setting sources, Managed
  settings, Organization policy, Auto mode server), the Config tab and the Stats tab are not in the report.
- The headless `/usage` is asked of the engine's claude.exe; a session started from another claude (an older install it
  resumed with) still reports the engine's account and usage — the same account in every case seen.
- A Codex session's own status (its rollout records rate limits) is not read.

### 21.41 ⎋ Esc and 🌙 Deactivate on the card: stop a turn, park a tab (2026-10-27; in dev since 0.0.1.38, in production since 0.8.0.1; ⎋ Esc on the Session page alone since dev 0.0.1.39)

> The user's request (2026-10-27): "Telegram bot needs to be able to also per session: a. interrupt via sending esc onto the
> screen via esc button b. deactivate tab (and by that also claude stops running)".

> **Since §21.61 (2026-11-25):** ⏎ Enter, the raw key, sits right of ⎋ Esc, and 🌙 Deactivate is on a row of its own under the
> two, still right above ◀ Back. The layout table below shows the row as 2026-10-28 left it; everything else here still holds.

Both existed only as typed commands, `/interrupt` (one Esc, asked first) and `/deactivate` (asked while Running), and both
were fire-and-forget from the bot's thread: `/interrupt` wrote its Esc through the registry's injector without a look at the
input box, and `/deactivate`'s line said "Parked" whatever the window did. They now share one path with two new card buttons
(`AgentMaster/MessagingSessionControl.h`, the pure half; `MessagingModels.h` `BuildCardButtonRows`; `Messaging.Inbound.cpp`;
`TerminalPage.AgentMessaging.cpp`).

**Where the buttons are.**

> The user's rule (2026-10-28, after dev 0.0.1.38): "The ESC button should be only inside Sessions menu". 0.0.1.38 also showed
> [⚙️ Session] [⎋ Esc] on Main while a turn was in flight, where a tap meant for ⚙️ Session could stop the turn. Since then ⎋ Esc
> is on the Session page only, in every state (`BuildCardButtonRows`; in dev since 0.0.1.39, not in production). `CardButtonFacts::turnInFlight` stays
> (no button reads it now), so the struct keeps its layout and the change needs no purged build.

| Page | Change |
|---|---|
| **Main** | No ⎋ Esc, a turn in flight included (the rule above). Error and Done keep [🔄 Restart Session] there and a parked tab [▶ Reactivate]; otherwise the cog stays alone. |
| **Session** | a new row right above ◀ Back: [⎋ Esc] [🌙 Deactivate] while the session's claude runs. ⎋ Esc only for a Claude session whose claude reads keys (not Codex, not an exited claude); 🌙 Deactivate only for a started tab Agentmaster launched (not an adopted shell tab, not a parked one). No row for a parked tab or a closed session. Every other button keeps its row. |

The data: `c:esc:<id>` (42 bytes) and `c:deactivate:<id>` (49 bytes, with `c:newsession:`, `c:reactivate:` and `c:transcript:`
the longest of the two pages). Like every card verb they act on the session's state when tapped.

**⎋ Esc.** ONE Esc key, at once and with no question: the button is the key, and it does what the key does at the PC — the
turn stops (Claude Code writes `[Request interrupted by user]` and waits), a permission or question dialog is turned down, an
open menu closes, and at rest with an empty box nothing happens; the next message goes on from there. The interrupt hold
(DELIVERY.md §14) parks an Auto runner as after an Esc at the PC.
- **Judged again where it is written.** The window that hosts the tab decides on its UI thread, at the write
  (`DecideRemoteEsc`): it refuses while a delivery holds the box (the delivery gate) or a draft swap / mail move does
  (`_draftSwapsInFlight`). An Esc between a delivery's keystrokes, or right after its Enter, puts the prompt back into the box
  (HOOKS.md "Interrupted turns": an Esc before any output writes no row), and the Enter-retry watch would then send the very
  prompt the user stopped. The Esc goes through the session's own injector, never the active pane of a split.
- **One Esc per session per 3 s** (`kRemoteEscGapMs`): two quick ones on an empty box open Claude Code's Rewind menu, and a
  phone's double tap (or a tap right after a confirmed `/interrupt`) is exactly that. The stamp goes in before the request
  leaves and is taken back when nothing was written, so a refused Esc never blocks its retry.
- **Toasts:** Running "⎋ Esc pressed — the turn stops and the session waits for you. A message here goes on from where it
  stopped."; Needs approval "⎋ Esc pressed — as at the PC, the permission or question it waited on is turned down, and the turn
  stops."; at rest "⎋ Esc pressed. No turn was running, so it only closes a menu or dialog, if the screen shows one." Refusals
  name their reason: a parked tab or an exited claude (nothing reads the key), Codex (Agentmaster types nothing into it), a held
  box ("tap ⎋ Esc again in a few seconds"), the 3 s gap, no injector.

**🌙 Deactivate.** The tab menu's "Deactivate ▸ Deactivate Tab": claude stops (a graceful CTRL_CLOSE), the tab keeps its place,
title, color, tags, queue and runner mode, and a message in its topic or ▶ Reactivate resumes it.
- **At rest** it parks at once. **While a turn is in flight** (Running or Needs approval) it parks nothing: `/deactivate`'s
  question goes into the thread ("Park <title> while a turn is running? The turn is cut off." [Park now] [Cancel]) and the toast
  points at it — 🔄 Restart Session's rule. "Park now" allows the cut-off; the cut-off turn reads Error on its resume (HOOKS.md
  "Cut-off turns").
- **Judged again by the hosting window** (`DecideRemotePark`): an adopted shell tab is never parked (its ConPTY is the user's
  shell), a parked tab is parked already, a held box waits, and a turn that started between the tap and the park is not cut
  off: the window answers `turn-running` and the bot asks the question instead. The cut-off is allowed only by the argument
  `cut-off-turn`, sent after "Park now"; any other argument means "at rest only".
- The park runs `_DeactivateTabsFromMenu(tab, this tab)`, the tab menu's and the AI search tool's path (its focused-tab rule: a
  tab on the PC's screen sends its window to its Agent Manager page first), and the record read after it says whether it went
  (`started == false`). Toast "🌙 Deactivated — its claude is stopped and the tab keeps its place. A message here or ▶ Reactivate
  resumes it."; the button stays busy until the card shows the parked tab (§21.28).

**The answers.** Two new session actions, `press-esc` and `deactivate`, go to every window; the one that hosts the tab acts and
replies with a word (`pressed` / `not-running` / `not-claude` / `busy` / `failed`; `parked` / `already-parked` / `adopted` /
`turn-running` / `busy` / `closed` / `failed`). The toast is that answer, set from the window's reply while the reply still
holds the tap (§21.28) — so the card handler does not answer the tap itself then: an `answer("")` after the reply would race the
window's UI thread and wipe its toast. An empty or unknown word (a window of an older build) reads as failed, never as success.
When no window answers at all (every copy of the reply goes uncalled: no window hosts the tab), a guard
(`SessionActionAnswer`, Messaging.Inbound.cpp) says "No window answered for its tab (it is closing, or the PC is busy) — …"
instead of a button that just stops spinning.

**The typed commands take the same paths.** `/interrupt`'s "Interrupt now" and `/deactivate` (at rest, and its "Park now") send
the window actions, and their line in the thread is the window's answer — "Parked" is no longer claimed for a refused park, and
the typed Esc is no longer written into a box a delivery holds. Both now ask while a turn waits on a permission or a question
too ("… while it waits for your answer at the PC? The turn is cut off."); `/restartsession` keeps its Running-only rule.
`/interrupt` in a Codex topic is refused at once instead of asking first. A host with no `sessionAction` (the m5 harness) keeps
the old fire-and-forget paths. The topic's `/help` names both buttons.

**Logs.** `[nav] remote telegram esc (card) <sid8> -> asked the hosting window`, then `… -> pressed` (or `busy`, `not-running`,
`not-claude`, `failed`, `repeated`, `no-answer`); the window's `[nav] remote session-action press-esc <sid8>` and hooks.log
`[esc] <sid8> Telegram's Esc -> pressed`. `[nav] remote telegram deactivate (card) <sid8> -> asked the hosting window`, the
window's `[nav] remote session-action deactivate <sid8>`, the tab menu's `[nav] deactivate-begin` / `deactivate-done scope=this
parked=1`, then `[nav] remote session-action deactivate <sid8> -> parked`. The typed commands log `(/interrupt)` and
`(/deactivate)` in place of `(card)`.

**Tests and checks.** m5 `TestMessagingCard` section 1c: who gets which button on Main and the Session page in every state
(Running, Needs approval, Waiting, Idle, Error, Done, parked, Codex, a parked Codex tab, adopted, closed), the data sizes, the
window's two decisions, the words' round trip and the failed reading of unknown words, the texts (non-empty, within 190 units,
no HTML) and the 3 s gap; section 1's Session page now has 8 rows for a started session. The run (an isolated copy of HEAD plus
this change, its own profile): 10,315 checks, only the 3 known `TestTaskbarBadge` failures. `cl /Zs` with the last Debug build's
recorded lines (`/W3 /WX` + its `/we` list): `TerminalPage.AgentMessaging.cpp`, `TerminalPage.AgentEngine.cpp` and
`AgentManagerContent.Settings.cpp` (PCH), `MessagingSearchBridge.cpp`, `Engine.cpp`, `Messaging.cpp`, `Messaging.Inbound.cpp`,
`Messaging.Files.cpp`, `Messaging.Menus.cpp`, `Messaging.Questions.cpp` and `Messaging.Status.cpp` (borrowing
`Messaging.Files.cpp`'s line) pass; five negative controls (an unknown member in each new branch, a call with a missing
argument, two `static_assert`s on the new header's values) fail with exactly C2039 / C2660 / C2338 at their lines. The CLI
builds none of the changed files. In dev since 0.0.1.38; nothing tried live yet.
The rule of 2026-10-28 (Esc on the Session page only) changed or added four checks in section 1c:
- Main is the cog alone for Running, Needs approval and an adopted claude;
- no state of the ten puts Esc on Main;
- a turn in flight keeps Esc on its Session page.
The run (HEAD plus that change): 10,604 checks, only the 3 known failures. With the old `MessagingModels.h` exactly those four
fail. `cl /Zs` of all 111 TerminalAppLib units over a shadow tree passes. No data member changed, so no purge is needed for it.
⚠ `MessagingService` gained a data member (`_escPressMs`) and `CardButtonFacts` three: the next build purges anyway (§21.40).

**Not changed, still open.**
- ⎋ Esc reaches Claude Code only: Codex has no stdin injector (its TUI driving is C4).
- An Esc is a key, not a verified action: the window confirms it WROTE the key, not that Claude Code stopped — the card's next
  state shows that (the button stays busy until it does, up to §21.28's 9 s).
- A turn the user stops this way and later restarts is asked about like any interrupted turn (HOOKS.md "Interrupted turns").

**Check after the build** (dev, the bot):
1. A session mid-turn: its card's Main page shows [⚙️ Session] alone (since the rule of 2026-10-28); ⚙️ Session → [⎋ Esc]
   [🌙 Deactivate] above ◀ Back; ⎋ Esc → the toast "⎋ Esc pressed — the turn stops …",
   the turn stops at the PC (`[Request interrupted by user]` in the transcript), the card turns to Waiting for you and its Esc
   goes; hooks.log `[esc] <sid8> Telegram's Esc -> pressed`. With an Auto runner and a queued prompt: `[interrupt-hold]`.
2. A double tap on ⎋ Esc: one Esc only, the second tap's toast "⎋ Esc went a moment ago …"; no Rewind menu at the PC.
3. ⎋ Esc while a delivery types (queue a long prompt, tap as it goes): "A prompt is being typed …", nothing typed (`[esc] … busy`).
4. A permission dialog (Needs approval): ⎋ Esc on the Session page turns it down at the PC, and the turn stops.
5. ⚙️ Session on a waiting session: the row [⎋ Esc] [🌙 Deactivate] above ◀ Back; 🌙 Deactivate → "🌙 Deactivated …", the tab
   parks at the PC (its dot half-hollow), the card shows ▶ Reactivate; a message in the topic resumes it.
6. 🌙 Deactivate mid-turn: the question in the thread and the toast "A turn is running — deactivating would cut it off; confirm
   below."; Park now → parked, and the turn reads Error when the tab resumes.
7. A Codex topic: no ⎋ Esc anywhere, 🌙 Deactivate alone on its row; an adopted claude: ⎋ Esc, no 🌙 Deactivate; a parked tab:
   no row.
8. `/interrupt` and `/deactivate` typed: the same outcomes, as lines in the thread.

### 21.42 The card carries the screen: a fresh screenshot at every card update (2026-10-27; in dev since 0.0.1.38, in production since 0.8.0.1; the picture follows the status - the card's looks - and the tab's start - the launch watch - 2026-11-01, in both installs since ad89700e3; the automatic reads REPLACED by §21.49's 🖼️ on 2026-11-10, NOT BUILT)

> **Since §21.49 (2026-11-10) the screen is read ONLY when the card's 🖼️ is tapped.** Every other post and edit carries the
> picture the card has, by its `file_id`. Of this section, "When a picture is taken", "The picture follows the status", "The tab's
> start", the 4 s bound in "Order and races" and the census kinds describe the automatic reads that §21.49 removed. What Telegram
> allows, the block and its caption, the media list, the refusals, the record across a restart, the switch and the "Not changed,
> still open" list still hold.

> The user's request (2026-10-27): "the running since messgae, called also i think status message that is pinned to the
> bottom - whenever it updates, have it produce a screenshot (if possible) and have it shown and so every update we produce a
> screenshot to show in the status message".

**What Telegram allows** (Bot API 10.2, July 2026: `InputRichMessage.media` + `InputRichMessageMedia`, photo blocks; read in
the Bot API reference on 2026-10-27, then measured on the DEV bot with `card_picture_probe.py` in the session's scratchpad —
silent messages in the chat's main view, copy_text buttons only, never `getUpdates`, both messages deleted after):

| Probe | Result |
|---|---|
| `sendRichMessage`, a paragraph + `<figure><img src="tg://photo?id=screen"/><figcaption>…</figcaption></figure>`, the photo uploaded as `attach://screen` | ok, 441 ms (4 KB); blocks [paragraph, photo], caption and keyboard kept |
| `editMessageText` with a NEW upload (a 4 MB PNG) | ok, 1,291 ms; the photo replaced in place, keyboard kept |
| `editMessageText` reusing the photo's `file_id` (no upload) | ok, 274 ms; the same picture (same `file_unique_id`) |
| a text-only rich edit, then the picture back by `file_id` as a bare `<img>` | ok both: the photo dropped, then back (no caption) |
| the same edit again | "message is not modified" (already harmless: `TgResult::NotModified`) |
| a new `sendRichMessage` by `file_id` | ok, 272 ms, no upload |

**So the card stays what it is** — a rich message, its title a chip, its buttons below — and gets one more block, LAST (the
card leads with its state, §21.26): the terminal's screen, captioned "🖥 the screen at 19:50:12" (seconds: a running card
takes a new picture every ~20 s). Pure half: `AgentMaster/MessagingCardPicture.h`; the service: `Messaging.cpp`.

**When a picture is taken** (`MessagingService::_refreshCard` → `_withCardPicture`, the plan `PlanCardPicture`):
- **A card update** — any change of the card's TEXT (a state, the since-clock, a running turn's context size, the runner, the
  queue, the draft, the recap): the hosting window reads the live screen (the 🖼 Screen Image snapshot, `screen-snapshot`, on
  its UI thread: 0.3–0.6 ms optimized). A screen that changed since the card's last picture is drawn on a worker thread (the
  §21.24 renderer, ~90–185 ms) and uploaded IN THE SAME CALL as the card's edit or post (a multipart `editMessageText` /
  `sendRichMessage`, `OutItem::uploadField`, `TelegramApi::CallWithFile`): the picture costs no call of its own on the chat's
  ~20-a-minute budget, and the number of card edits is exactly what it was. An unchanged screen reuses the photo Telegram
  holds by its `file_id` (no upload), captioned with the moment it was read again.
- **Not an update** — a page flip of the buttons (⚙️ Session / ◀ Back) or the slow form upgrade (§21.15): the card keeps its
  picture with no read and no drawing, so a page flip stays instant (`CardState::pictureTextHash` — the classic text without
  the buttons — tells the two apart).
- **No screen** — a parked tab (its claude never started), a window that is not up, no window hosting the tab: the card keeps
  its last picture, captioned with ITS moment; a card that never had one goes as text.
- **Every post** (the first card, a re-post below newer messages, a ping with sound, a re-sort) reads the screen: each is a
  moment the screen belongs on the card. The post marks the card in flight (-1) at once, so no second post starts while the
  screen is read and drawn, and queues the old card's delete and the new card when the picture is settled.
- **A look** (2026-11-01, below): the card reads its screen again when its picture is owed one - 3 s after a change of state
  into a state at rest, after a read that got no screen in time, and every 1.5 s while a starting tab's claude has not shown its
  screen (the launch watch: a blank screen is never sent) - and is edited only when the screen changed.

**The picture follows the status (2026-11-01; NOT BUILT).**

> The user's report (2026-11-01): "We have for the telegram bot a image in the bottom-pinned status message that has the latest
> screenshot of the app. When status changes, we update the message but I think we don't update the image - we should."

*What it was.* A status update read the screen ONCE, at the moment the bot learned of the change, and three things made that
one read miss:
- **The window answered too late.** Production, 2026-11-01 12:03 (`hooks.log`): this session's card turned "running", its read
  waited in a window whose UI thread spent 3-4 s per Agent Manager rebuild (797 live sessions), the window answered 5 and 9 s
  later, past the 4 s bound - `[msg] def01459 card picture not ready within 4 s` - so the card went with its old picture and
  the late one was dropped. The same that day for 7bc49f4b, a24e35b2 and 1103bae9, and for ~1,300 card steps in the four minutes
  after the 08:19 start (the windows still restoring).
- **The read came before the new state was drawn.** A Stop hook's line reaches the engine while the hook still runs - Claude
  Code ends the turn, and draws its idle prompt, only once its Stop hooks exited (one may block the stop) - and the bot reads the
  screen within milliseconds of that line, so the picture can still show the turn's spinner. (Inferred from that order; no early
  picture was captured.)
- **A page flip took the picture's place.** A flip that overtook a status update's read dropped it (its step keeps the picture);
  a flip that replaced an upload still in the outbox, or that landed after it, put the older stored picture back.

And nothing read the screen again: a card's text names clock times, never spans ("since 12:03"), so a card at rest is never
edited again, and `CardState::pictureTextHash` already said "this text has its picture". The card kept the old picture for good.

*Now* (the pure half: `CardPictureTrack` and its rules in `AgentMaster/MessagingCardPicture.h`; the service:
`MessagingService::_lookAtCardPicture`, the steps' sends in `_refreshCard`, `_withCardPicture`):
- **Every picture step says how it settled** (`CardPictureRead`): `Fresh` (the window answered in time, the screen was read for
  this step), `NoScreen` (it answered: the tab shows none - a parked tab), `Kept` (a page flip, no read asked), `Stale` (no screen
  in time: the wait ran out, no window answered, the read or the drawing failed) and, for a look, `Unchanged`. Only `Stale` owes
  a retry, so a parked tab is never asked forever.
- **The card LOOKS at its screen again** when a look is owed and due:
  - the **settle look**, 3 s after every post or edit that shows a new STATE at rest (anything but Running;
    `kCardPictureSettleMs`) - whatever that update's own read found, since Claude Code may still have been drawing. A change into
    Running cancels a settle look still owed: a running card reads its screen at every edit of its text.
  - a **retry**, 5 s after a post or edit whose read was `Stale` (`CardPictureLookDelayMs`), then 10, 20, 40 and 60 s after each
    look that was `Stale` too (each look waits up to 30 s for the window, `kCardPictureLookWaitMs` - no text waits for it); after
    8 such looks in a row (~9 min, `kCardPictureLookTriesMax`) the card stops looking until its next status update (one log line).
  - a **page flip's look**, 3 s after a flip that overtook a read still running (a status update's or a look's), or that carries
    an OLDER picture than the one handed before (`CardPictureTrack::handedShotHash`).
- **A look runs only while the card shows its current text and buttons** in the wanted form (`_refreshCard` asks for it exactly
  where it would otherwise return "the topic shows this very card already"), while no post or edit of the card waits for its
  picture (a look never overtakes one) and while no other look runs. It reads the screen and compares it with the picture the
  card's newest post or edit CARRIED (maybe still in the outbox - not the stored one, or a look racing an upload would draw and
  upload that same screen again): the same → nothing is sent (`unchanged` in the census); changed → drawn on the worker (or the
  held photo reused by `file_id` when the screen is the stored one's) and the card is edited with its same text and buttons and
  the new picture, at the cards' own priority (`SendPriority::CardEdit`). The look's edit holds no tapped button, does not move
  the card's 20 s edit gap (`lastEditMs`) and leaves its hashes as they are; its answer records the photo
  (`_noteCardPictureShown`) and reaches the same handlers as an update's edit (`_cardEditDeletedHandler`: a card the user deleted
  is posted anew; `_cardEditFormHandler`: the form Telegram shows).
- **A post or edit decided while a look runs wins**: the look is dropped when it settles (`CardPictureTrack::lookBase`), because
  the newer one carries its own read, and an older text must never be edited back over it.
- **Every card step's generation is run-wide unique** (`MessagingService::_cardPictureGen`; it counted per card before): a card
  state is made anew when its topic is rebound or recreated, and a late step of the old one must never match the new one's
  number by chance.

*The cost.* One more screen read per change into a state at rest (0.3-0.6 ms on the window's UI thread, a hash compare), and one
more edit with its upload only where the screen changed in those 3 s (a turn's end whose first read showed the spinner) or where
a read came late. A window that never answers costs at most 8 more dispatcher items per status update.

**The tab's start: one picture, once claude shows (2026-11-01; NOT BUILT).**

> The user's request (2026-11-01): "Also when a tab activates, we should update once the screenshot when the tab launched and
> claude is showing and no longer black screen."

*What it was.* A tab that starts - a parked or restored tab activated (`_ActivateDormantSession`: the control initialized in
place, then `SetStarted`), a new tab launched, a tab restarted - shows a BLANK screen for its first seconds, while claude starts
and draws. The status update of that moment (the "💤 not running" line goes; a new tab's first card) read the screen then: the
blank screen was drawn and uploaded as a BLACK picture, and since the card's text changed no more, it stayed.

*Now* (`ScreenSnapshotShowsNothing` in `AgentMaster/ScreenSnapshot.h`; the launch watch's rules in `MessagingCardPicture.h`):
- **A blank screen is never sent.** A read whose snapshot shows nothing at all - every row blank, which the format writes as an
  empty line, so the test reads no cell - settles as `Blank`: nothing is drawn, the card keeps its last real picture with that
  picture's own moment (a new tab's first card goes as text). A row of spaces in a color of their own, or under a line, counts as
  showing something.
- **The LAUNCH WATCH.** A read of a claude still starting - `Blank`, or no screen at all while the tab runs its claude (`NoScreen`
  on a started tab: the terminal not up yet; on a parked tab no screen is final) - begins the watch, once per status update
  (`CardPictureTrack::launchSpent`): the card looks every 1.5 s (`kCardPictureLaunchPollMs`, the bot's tick) for up to 120 s
  (`kCardPictureLaunchWatchMs`).
  - Still blank, or no answer in time: look again at the next poll.
  - The screen shows text: the GATE (`CardPictureLaunchGateHolds`) holds it until a look sees the SAME screen as the look before
    it - claude finished drawing - and only then is it drawn and the card edited, ONCE. A screen still changing is `Moving`:
    nothing drawn, its hash remembered.
  - A screen that never holds still (a turn resumed mid-way with its spinner, a clock in a status line) is taken after 3 changing
    looks (`kCardPictureLaunchSettleLooks`), and the watch's last look before its deadline is never gated.
  - The screen the card carries already ends the watch with no edit; a tab parked meanwhile ends it; 120 s of nothing end it
    (one log line), and the card keeps its picture until its next status update.
- **While the watch waits, an edit keeps the card's picture** (`CardPictureEditReads`: no read), so a status change during the
  start (the SessionStart hook's) shows its new text at once and the watch's one picture follows. A post (a re-post below a new
  message) still reads - and still never sends a blank screen. A watch past its deadline ends at the next post or edit's
  decision too (`CardPictureLaunchExpire`), should the card have kept changing so that no look got its turn.

*The cost.* For a start: one screen read per 1.5 s until claude has drawn and held still (typically 2-4 reads), one drawing and
one edit with its upload. Before, the start cost one upload of a black picture.

**Order and races.** The picture step is asynchronous, so each picture-carrying post or edit stamps a generation
(`CardState::pictureSeq`); an EDIT whose step a newer post or edit of the same card overtook is dropped when its picture is
settled — finishing last, it would put an older text back (its taps go; the newer change carries what they waited for). One
consequence: a page flip within the few hundred ms of a status update's step drops that update's new screenshot - since
2026-11-01 the flip owes the card a look, so the screen reaches it 3 s later instead of at its next update (above). The card's send runs exactly once whatever
settles the picture (`CardPictureOnce`: the window's answer, the worker, the guard of a read no window answered —
`CardPictureReadGuard` — or a failure), and a card change is never lost to its picture: every failure sends it without one.
The drawing worker is ONE thread with a queue, started by the first job and ending when the queue is empty; a job a newer
update overtook is not drawn. **A card never waits more than 4 s for its picture** (`kCardPictureWaitMs`; the send loop checks
the deadlines every pass, `_expireCardPictureWaits`): before this change a card's edits did not depend on any window, and a
FROZEN window (a UI stall) holds its copy of the screen read unanswered — without the bound its cards would not change for as
long as the freeze lasts, which is when the phone is needed most. Past it the card goes with the picture it shows
(`[msg] <sid8> card picture not ready within 4 s … and looks at the screen again in a few seconds`), a late picture is dropped,
and since 2026-11-01 the card owes a look (`Stale`), so the screen still reaches it once the window answers.

**Refusals.** A post or edit WITH its picture that Telegram refuses (a 400 about the message) goes once more WITHOUT it in the
next outbox slot of the same sequence number and with no key (the card's text and title chip still land; a fresh slot could
land after a newer edit and put old text back — the classic fallback's own rule), and only that retry's refusal falls back to
the classic render. Three refusals of a picture in a row stop the pictures for the run (`kCardPictureRefusalsToStop`, one log
line); a picture that goes through resets the count. A classic card (rich messages off, or the Bot API without them) has no
picture at all: no classic message can hold a picture block.

**Kept across a restart.** The topic record keeps the photo's `file_id`, the moment its screen was read and that screen's hash
(`TopicRecord::cardPictureFileId` / `cardPictureAtMs` / `cardPictureShotHash`, saved as progress), so a tab restored dormant
— whose screen cannot be read — keeps its picture at its first edit after a restart. A card posted before this build gets its
first picture at its next update.

**The switch and the cost.** `AppSettings::messagingCardScreenshots` (on by default, the user's request; the cog's Messaging tab
"Show the screen in each session's card", under the rich switch it needs; applied live). The cost is upload bandwidth, not
calls: production edited its cards 66–126 times per 10 minutes on 2026-10-27 (the census lines of 18:54–19:44; nearly all from
running cards, whose context size changes with every reply and edits them at the 20 s gap), and a new picture is ~0.1–0.6 MB
— so several running sessions mean roughly 100–250 MB of uploads an hour, ~1 s per upload call (the outbox's 1.05 s pacing
already spaces calls). The census line measures it: `[msg] traffic (10 min): … pictures(drawn=N kept=N none=N reused=N
skipped=N late=N looked=N unchanged=N blank=N moving=N, K KB drawn)` - `late` a step or look whose wait ran out, `looked` the
looks started, `unchanged` the looks that found the screen the card carries, `blank` the reads that found a screen showing nothing
(a starting claude: never sent), `moving` the launch watch's looks that saw claude still drawing (2026-11-01; a kind with no count
is left out).

**Logs.** Only exceptions are logged per picture: `[msg] <sid8> card picture: the screen's snapshot did not parse …`, `… could
not be drawn: …`, `[msg] Telegram refused a card with its screen picture (400: …); it goes again without the picture`, `[msg] 3
card pictures refused in a row: …`, `[msg] <sid8> card picture not ready within 4 s (…): the card goes with the picture it shows
and looks at the screen again in a few seconds`, `[msg] <sid8> card picture look not answered within 30 s (…): the card keeps its
picture and looks again later`, `[msg] <sid8> card picture: 8 looks in a row got no screen in time; the card keeps its picture
until its next status update`; for the launch watch `[msg] <sid8> card picture: the tab's claude is starting (its screen shows
nothing yet | its screen is not up yet); the card keeps its picture and sends claude's screen once it shows (at most 120 s)`,
`[msg] <sid8> card picture: the tab's claude shows its screen N s after the watch began; the card's picture follows it | the card
carries it already`, `[msg] <sid8> card picture: the tab's screen showed nothing for 120 s after its claude started; …` and
`[msg] <sid8> card picture: the launch watch's 120 s ran out while the card kept changing …`; the 10-minute census counts the
rest.

**Not changed, still open.**
- The picture is NOT redacted (§9.6 is not built), like 🖼 Screen Image's: the terminal's text goes to Telegram as it shows.
- The picture is the visible screen only (Claude Code's fullscreen UI keeps no scrollback; 📜 All Screen draws the whole
  conversation).
- A Debug build draws more slowly than the measures above (the dev install is Debug); a very wide terminal draws a wider
  picture (the 8 px minimum cell), which Telegram scales down.
- Not tried live in the app: only the API was probed. The m5 suite covers the pure half; the step itself needs a window and
  Telegram.

**Tests and checks.** m5 `TestMessagingCard` section 1d: the screen's hash, the plan (upload / reuse / keep / none, and a held
photo with an unknown hash is never reused for a screen read now), the caption's clock, the figure block, the media list
(attach vs file_id), the photo read back from an answer shaped like the probe's (the largest size), the record's round trip
and an older file, the switch's round trip and default, the refusal limit. The run (an isolated copy of HEAD + this change):
10,335 checks, only the 3 known `TestTaskbarBadge` failures. ⚠ `SessionModels.h` (AppSettings), `AgentManagerContent.h`,
`Messaging.h` (MessagingService, OutItem, CardState) and `MessagingModels.h` (TopicRecord) changed: a build over older intermediates must purge
(dev 0.0.1.38's was a clean build).
2026-11-01 (the picture follows the status): section 1d also pins a look's `Unchanged` plan, the backoff, the settle look after a
change into a state at rest (and its cancel by a change into Running), the look a `Stale` read owes, a page flip's two looks, a
look an update overtakes (dropped), the give-up after 8 looks and `NoScreen` ending the looks. ⚠ `Messaging.h` changed again
(CardState gained `CardPictureTrack`, MessagingService `_cardPictureGen`, the picture step's send its `CardPictureRead`): the
next build must purge.
The tab's start (2026-11-01, same section): the blank screen test (no cell, default spaces → blank; one glyph anywhere, colored
or underlined spaces → not; "", a cut header, a missing or extra row → not known blank), an edit that keeps the picture while
the watch waits, the deadline's belt, the ask and its gate, the watch from a blank screen to ONE picture once the screen held
still, a screen that never holds still taken after 3 looks, the card already carrying it, no screen on a started tab, a look
the window did not answer, the timeout, one watch per update, a tab parked meanwhile (by a decision, by a look), an edit that
overtakes a watch look, and a look that begins the watch. `ScreenSnapshot.h` changed (TerminalControl's ControlCore.cpp
includes it: an added inline function, no layout change).

**Check after the build** (dev, the bot; watch messaging.log's census):
1. A running session's card: the screenshot under its text, "🖥 the screen at …" advancing every ~20 s with the turn; the card's
   text and buttons as before.
2. The turn ends: the card turns "Waiting for you" and its picture shows the final screen (the reply, the input box).
3. ⚙️ Session and ◀ Back flip at once and keep the picture (no new caption time).
4. A parked tab's card keeps its last picture (its caption's time older than the card's state line).
5. The cog's switch off: the next update of each card goes without the picture; on again: the next update brings one.
6. A new message in the topic: the card re-posts below it WITH the picture (by file_id when the screen did not change).
7. The census after 10 minutes: `pictures(drawn=…, … KB drawn)`, and no `refused` lines.
8. (2026-11-01) A turn ends: the card turns "Waiting for you"; a few seconds later (the settle look, 3 s, then the drawing and the
   edit) its picture shows the input box with no spinner, its caption a few seconds after the state line's moment when the first
   read was early.
9. (2026-11-01) A status change while the hosting window is busy (the Agent Manager page shown with many sessions, or a tab
   switch storm): `[msg] <sid8> card picture not ready within 4 s … looks at the screen again in a few seconds`, and the card's
   picture changes to the new screen once the window answers (the census counts `late` and `looked`).
10. (2026-11-01) A card whose screen is already final at its change into a state at rest: one `looked` and one `unchanged` in
    the census for that change, and no edit of the card after its state line's own.
11. (2026-11-01, the tab's start) ▶ Reactivate a parked tab from its card (or send a message to it): the card's "not running"
    line goes at once with its OLD picture (never a black one); a few seconds later, once claude has drawn, ONE edit brings its
    screen; `hooks.log`: `the tab's claude is starting …`, then `the tab's claude shows its screen N s after the watch began`.
12. (2026-11-01) A new session from the topic's wizard: its first card goes as text (or with no black picture), then claude's
    first screen arrives in one edit.
13. (2026-11-01) A turn resumed mid-way by the restore wake: the spinner never holds still, so the picture comes after ~3 looks
    (`moving=3` in the census for it), not after 120 s.

### 21.43 🎤 Voice notes: a voice note in a session's topic is read as the prompt it says (2026-10-27; in dev since 0.0.1.38, in production since 0.8.0.1; a note in a NEW thread since dev 0.0.1.39; a note in the 🔎 Search topic is a search since 2026-11-03, NOT BUILT — the next build must purge: `Messaging.h`, `VoiceBridge.h`)

The design, the FluidVoice study, the POC and its measurements: [`VOICE.md`](VOICE.md). Here, what the bot does.

* **In a session's topic** a voice note (an audio file, a round video note) gets 👀, is downloaded (`getFile` + the file
  server, 20 MB at most) and transcribed by the voice engine with the SESSION'S VOCABULARY (its folder's name, the hard
  names of its CLAUDE.md, a developer glossary, the owner's dictionary; VOICE.md §5), which also respells split or
  misheard names in the text ("Con PTY" → ConPTY), and then CORRECTED: one hidden `claude -p` (`voiceCorrectionModel`,
  Sonnet 5.6 by default) gets the glossary and every engine's hearing of the note and fixes what was misheard (VOICE.md §5.5;
  on the owner's recordings the result was word for word). The transcript is posted silently under the note (`🎤 <i>…</i>`,
  `voiceEchoTranscript`; a correction that failed adds `⚠️ not corrected: <why>` and the engine's words go on; since
  2026-12-21 never cut: a transcript longer than one message goes on in more, each quoting the note, §21.30 "Your words in
  full"), then read
  by `_handleTopicMessage` like a typed message: a queued prompt whose reactions go on the
  NOTE, or the answer of an open question card (§21.30), or the backlog question of D2 for a note sent while Agentmaster was
  closed — judged when the note ARRIVED (`am_voice_live`), so a slow transcription never makes a live note backlog. A caption
  typed under the recording follows the transcript. *(Since 2026-12-24, §21.68, an audio FILE with a caption is no note: it goes to
  Claude as a file, its caption the prompt. A voice note or a round video with a caption stays a note.)*
* **Order:** a message of the same thread that arrives while a note is being transcribed WAITS behind it in the thread's
  lane (`_voiceLanes`; an edit replaces the held message) and is handed to `_handleMessage` again, in order, by the tick.
  *(2026-12-13, §21.65: a note whose transcript will be a prompt gets a SLOT in the queue at its arrival — its ticket, ⚡ Steer,
  🗑 Delete and ⏫ Move Up at once — and holds no lane: the messages after it are queued behind its slot at once. The lane is left
  for the notes that may not be a prompt: a backlog note, one sent while a question card or a note prompt is open, a Search note.)*
  *(2026-12-24, §21.68: and for a note sent while a FILE of its topic comes in or waits for words: it is read after the file.)*
* **In a NEW thread** (§21.17 / §21.25; 2026-10-28, in dev since 0.0.1.39 — production 0.8.0.1 still answers "this thread has no session"): a
  note goes where a typed message of its thread goes (`DecideVoiceNoteRoute`, `MessagingVoice.h`). Writing in "All" opens a
  thread with that very note: the thread's wizard HOLDS it (👀; the folder picker goes up with it), untranscribed until the
  pick has launched the session; the hand-over (`_adoptBoundThreads`) then sends it to the voice thread WITH that session —
  so the new session's folder and CLAUDE.md are its vocabulary — and its transcript is echoed and queued as the session's
  first prompt, read as a held message (no backlog question however long the pick took). A typed message held after it
  follows it in order (it waits in the lane, still read as held). A note sent while the thread's bind hands over waits in
  the bind the same way (before: "send the voice note again in a moment").
* **In the 🔎 Search topic** (2026-11-03, the owner's "the search topic cannot read the voice messages"; NOT BUILT): a note is a
  SEARCH, like a typed message there (`VoiceNoteRoute::TranscribeForSearch`). It gets 👀 and is transcribed now with no session —
  the Search topic has no folder, title or CLAUDE.md, so the vocabulary is the FLEET's: every folder the registry's sessions
  worked in (live and archived, the launch and the inferred folder, each once by `NormDirKey`, the most recently active first)
  and the open tabs' titles (the most recent first, each once), by the same folder and title rules as a session's, at most 40
  names and 40 titles (`FillVoiceSearchContext`, `SearchVocabulary`; VOICE.md §5.6). The 🎤 echo comes under the note, then
  `_handleSearchMessage` reads the transcript like a typed request: "Searching…" and the answer with its numbered cards (or
  `/clear` / a fleet command, when that is what it says); a note sent while Agentmaster was closed gets the backlog answer,
  judged at its ARRIVAL (`am_voice_live`). A typed follow-up waits behind the note in the topic's lane. The search is asked from
  the tick thread, which is safe: `_search` is written only under `_mtx`, and `SearchBridge`'s methods may be called from any
  of the service's threads. The topic's `/help` says a voice note is a search too. Before: "The 🔎 Search topic reads typed
  searches only — type it, or send the voice note in a session's topic."
* **In the 🎤 voice2text topic** (2026-12-21, §21.66): a note is transcribed with the fleet's vocabulary, like a Search note
  (`VoiceNoteRoute::TranscribeForText`), and comes back as TEXT: a message with its words and nothing else, never read as a prompt or a
  search, with buttons to move, merge, copy, edit, send and delete it (§21.66.8). A note that replies to such a text says what to change
  in it.
* **Answered, never queued:** a note in the chat's main view (its answer names where a note IS read: a session's topic, the
  🔎 Search topic, the 🎤 voice2text topic, a new thread) or in a recreated topic's old thread, with voice notes off, with no transcriber (the m5
  harness), with no file, over 20 MB — all of these at the note's ARRIVAL, a held note too, so it never waits through a folder
  pick to fail — or a failed transcription ("🎤 I could not transcribe this voice note: <why>").
* **Engines** (VOICE.md §6): a local VOICE WORKER (`voiceEngine = worker`: `voiceWorkerCommand`, or the bundled worker once it
  ships) spoken to in JSON lines, which may return a second engine's hearing (`alternatives`) for the correction's fusion; or
  an OpenAI-compatible endpoint (`openai`; the key in Credential Manager). One note at a time across every topic (the voice
  thread, `Messaging.Voice.cpp`); the downloaded file is deleted after its transcription. The correction's claude is the
  engine's (`MessagingHooks::claudeExe`, read for each note); it waits at most 60 s, and the thread's next message waits
  behind it.
* **Stop:** `_voiceStop` runs first and kills the engine (a note in flight fails fast); the notes and held messages still in
  the lanes are logged and dropped (send them again).
* **Logs:** `hooks.log` `[msg] <sid> voice note queued for transcription …` / `… transcribed (N chars, <engine>, … ms, N
  vocabulary fix(es)[, corrected in N ms | , correction kept it, N ms | , correction failed: <why>])` / `… not transcribed …`
  (a Search note's: `[msg] Search topic voice note …`), `[nav] remote telegram voice <sid8 | search> …`; the engine's and the
  correction's own lines in `voice.log` (a Search note's: `[voice] search … N terms (the fleet's: F folder(s), T title(s)
  offered)`).

**Check after the build** (dev, the dev bot; `voiceWorkerCommand` = the POC worker WITH `--fuse`, VOICE.md §6.2):
1. A voice note in a session's topic: 👀 at once; within seconds the 🎤 line under it, then ✍ on the NOTE and the prompt in
   the queue (the session's Prompt Queue at the PC shows the transcript).
2. The three evaluation sentences (VOICE.md §7.1) come out as the 🎤 lines word for word, with ConPTY, Agentmaster, Ogg
   Opus, PCM, JSONL spelled right; `voice.log` names the respellings, the other hearing and `correction N ms (changed)`.
3. The cog's AI correction set to Off: the same notes come out as the engine heard them (`voice.log` shows no correction);
   back to Sonnet 5.6. A correction that cannot succeed (`voiceCorrectionModel` set to a model id that does not exist, in
   settings.json; the cog then shows "Another model: …"): the 🎤 line carries `⚠️ not corrected: …` with claude's error, and
   the note is still queued.
4. A voice note, then at once a typed message: the session's queue holds the transcript FIRST.
5. An open question card answered by a voice note: the card takes the transcript as its answer.
6. A voice note in the 🔎 Search topic ("find the Agentmaster sessions about voice notes"): 👀 at once, then the 🎤 line under
   it, "Searching…" and the answer with its numbered cards — as for the same words typed; nothing is queued in any session.
   Right after it a typed follow-up ("only the ones from this week"): it is asked AFTER the note's search. `hooks.log`:
   `[msg] Search topic voice note queued for transcription (…, a search: the fleet's names are its vocabulary)`, then `…
   transcribed …`; `voice.log`: `[voice] search … N terms (the fleet's: F folder(s), T title(s) offered)` with F and T above
   zero, and the 🎤 line spelling Agentmaster as one word (when the engine wrote it split, `voice.log`'s fixes show
   `[agent master → Agentmaster]`). `/help` there names voice notes. A voice note in the chat's main view: the answer names the
   Search topic among the places a note is read.
7. The worker command broken (a wrong path): "I could not transcribe this voice note: the voice worker could not start …".
8. The cog's VOICE NOTES status line: the engine, "running" after a note, the last failure when there was one; the worker
   ends after the idle minutes (`voice.log`: "idle for … min").
9. A voice note sent in "All" (it opens a new thread): 👀 on it and the folder picker with "Your message waits here and
   becomes the session's first prompt"; then at once a typed message in the same thread (held too). Pick the folder (and the
   model and window steps): once the topic is the session's, the 🎤 line comes under the note, and the session's queue holds
   the transcript FIRST, the typed message after it, neither asked about as backlog; `hooks.log`: `new thread N holds a voice
   note for its new session …`, then `voice note queued for transcription (…, held by its new thread …)`; `voice.log` names
   the new session's folder vocabulary (its terms count).

### 21.44 A message that waited in the queue is posted where its turn starts: "📤 sent from the queue" (2026-10-27; in dev since 0.0.1.38, in production since 0.8.0.1)

> The user's request (2026-10-27): "When user sends a message on telegram which gets queued as we are actively running then the
> message will not be chronologically ordered which is fine since we queue up msgs. but if the queues msg gets dequeued and sent,
> we need to write a message with title mentioning that this message sent from queue".

**What it was.** A message typed in a session's topic is a queued prompt (D8, §7.1). While a turn is in flight it waits, and the
turn's remarks, its reply or its question land in the topic BELOW it. When the queue finally sent it, nothing new appeared: the
user's own message, above the previous turn's reply, became the turn's prompt — its reactions 👨‍💻 → 👌 carried the turn's status
(§21.12.3) — and the turn's reply quoted it up there (§21.12.2). The turn read as if it had started where the message was typed.

**Now** (the pure half: `AgentMaster/MessagingFromQueue.h`; the service: `_queueRemotePrompt` in `Messaging.Inbound.cpp`,
`_applyItems` and `_syncReactions` in `Messaging.cpp`):
- **When a message waits.** Every queued topic message goes through one funnel, `_queueRemotePrompt`: a typed message, a backlog
  [Queue], a message that a question card held, `/takedraft`, a voice note's transcript (§21.43). It asks `RemotePromptWait`
  INSIDE the registry update that inserts the message, so the state and the queue are those of that very moment. The message
  waits when the session's turn is in flight (Running, Needs approval), when a delivery is in flight (a prompt sent and not
  picked up yet), or when an earlier message of the topic waits ahead of it. Then the queue entry is stamped with the moment
  (`QueuedPrompt::remoteQueuedBusyUnixMs`, kept in `sessions.json`, omitted at 0), and the log line says why. The scheduler
  never reads the stamp: the message goes exactly when it went before.
- **When the queue sends it**, its words reach the transcript, and the mirror matches that prompt to the stamped, Sent queue
  entry (`PromptWentFromQueue`). The bot then posts the user's line where the turn really starts:

  `👤 You · 14:03 · 📱 from the phone · 📤 sent from the queue · ⏳ running`, then the session's title row (§21.17.2), then the
  words.

  From then on that line is the TURN'S PROMPT, as a line typed at the PC is. Its status is an edit of it (⏳ running → ✅
  answered …; `PromptSource::PhoneQueued` keeps the queue's words in every edit and after a restart). The turn's reply quotes it
  (§21.12.2). It replies to the previous turn's prompt, and the next turn's line replies to it (§21.17.3). The clock is the
  moment it was sent (the transcript's). A waited message that a running turn takes in mid-turn reads "· mid-turn", with no
  status.
- **The user's own message** gets 🫡 (`kSentFromQueueReaction`) where it used to get 👨‍💻 and the turn's status reactions: it was
  sent, and its turn shows its status on the line below. Before that it shows ✍, like every queued message. The mirror sets 🫡
  when it posts the line, which is this run's pickup (after a restart too). The reaction sync never takes 🫡 back to ✍, because
  the line can come before the echo that marks the prompt picked up. It sets 🫡 itself only when the line never came, two
  minutes after the send (`SentFromQueueReactionOverdue`; its log line names the message).
- **A message that went at a ready moment** keeps the old form: the user's message is the prompt, and its status is a reaction.
  An idle session sends it after the 5 s remote settle, and a dormant tab's start takes a few seconds, so nothing was posted
  between the message and its turn. There is nothing to put right, and nothing is repeated.
- **In every mode.** Conversation-only and verbose topics both show the user's posts. With the secretary on (§21.11.4) the line is
  still the BOT'S, because its title row is what says the message went from the queue (a send as the user carries only the
  words).
- **A race it handles.** The tick takes its session snapshot before it reads the transcript, so a message the queue sent in
  between still reads Pending there. For such a match the mirror reads the registry once more: mark-Sent comes before the words
  reach the transcript (Rule #4), so any read made after the line was read shows it Sent. That read tells "the queue sent it
  now" from the same words typed at the PC while the message still waits; such a message keeps waiting and gets its own line
  when it goes.

**Limits.**
- A session in **Error** or **Done** holds the message too (neither state is ready, Rule #1), but no turn runs there, so the
  message is not stamped. If a restart sends it later, it keeps the old form.
- A turn typed **at the PC after** a message was queued at a ready moment is not foreseen at the queueing, so that message gets no
  line.
- A **/steer** is not stamped: it is sent at once, or put first in the queue when it cannot be (§21.33).
- In a **history replay** (§21.9) the message is a "📱 from the phone" line in transcript order, as before: there it already sits
  where its turn starts.
- After a **downgrade** to a build before §21.44, the last prompt's status edits say "⚙ runner" until the next prompt (that build
  clamps the new source number to its own last value).
- **Cost:** one more message (a line at the Final priority, like a PC prompt's) and one reaction per message that waited.

**Logs.**
- `[msg] <sid8> queued from topic (message N, M chars; waits: the turn is in flight | a prompt just sent has not started its turn
  | an earlier message waits ahead of it)`
- `[msg] <sid8> a topic message that waited in the queue went (message N, 3m in the queue[, mid-turn]): "sent from the queue" line
  posted`
- The fallback: `[msg] <sid8> a topic message that waited in the queue was sent 2m ago without its "sent from the queue" line
  (message N): marked 🫡 by the reaction sync`

**Tests and checks.** The m5 suite's `TestMessaging` has a §21.44 block of 43 checks:
- when a message waits: at rest, a running turn, a question, Error and Done, a delivery in flight, a picked-up or Typed record, an
  earlier message ahead of or after the insert point, an index past the end, a legacy Held prompt, a Failed one, the order of
  the reasons; and the log's words;
- the mirror's test: Pending, Sent and Failed, a stamp on a prompt that is not the topic's, a source without the `telegram:`
  prefix;
- the fallback: its two minutes, a clock that stepped back, a prompt not picked up, no send time; 🫡 is none of the status
  reactions, and neither ✍ nor 👎;
- the line: its header, a status edit, mid-turn, the title row;
- `PhoneQueued` through the state file, and an unknown larger number;
- the stamp's round trip in `sessions.json`: written only for the prompt that waited, to the millisecond; absent and negative
  read as 0.

Every check ran on HEAD plus this change alone: until 565a4ea8d committed, another session's unfinished §21.43 hunks sat in six
of the same files.
- The m5 suite, on an isolated copy with its own profile: 10,379 checks before 565a4ea8d and 10,569 on top of it (its voice
  tests included), each time with only the 3 known `TestTaskbarBadge` failures. One run also failed the scheduler's real-time
  settle check ("the held prompt self-releases …"), the known flake under load; the exe run again passed it.
- `cl /Zs` with the last Debug build's recorded lines over a shadow tree: all 111 TerminalAppLib units, the CLI's 17 at
  `/W4 /WX`, and the four voice units the last build has not recorded yet (with `Messaging.cpp`'s line).
- Negative controls, each as planned:
  - the new member fails a `static_assert` with C2338, in the app and in the CLI;
  - a correct use compiles, and so does a header that only the shadow holds;
  - a wrong argument count fails with C2660;
  - one bad line inside each new block (the mirror, the reaction sync, the queueing, the persistence) fails with C2039 at that
    line.

⚠ `SessionModels.h` (QueuedPrompt) and `MessagingModels.h` changed: a build over older intermediates must purge (dev 0.0.1.38's was a clean build).

**Check after the build** (dev, the bot):
1. A running session: type a message in its topic. It shows ✍, and `messaging.log` says `waits: the turn is in flight`.
2. The turn's reply lands below the message. A few seconds later the "👤 You · … · 📱 from the phone · 📤 sent from the queue ·
   ⏳ running" line appears below the reply, quoting the previous turn's prompt, and the message turns 🫡.
3. When that turn ends, the line turns "✅ answered", and the reply quotes the LINE (a tap on the quote jumps to it, not to the
   message above).
4. In an idle session a message gets no such line (👨‍💻 → 👌 on it, as before).
5. Two messages typed while one turn runs: each gets its own line when it goes, in order.
6. Restart Agentmaster while a message waits: after the restart it goes with its line.

### 21.45 A tab closed while "Waiting for you" closes as Idle — and the bot takes it as any change (2026-10-29; NOT BUILT)

> The user's request (2026-10-29): "When we close a tab with a session, we should move the session to status idle (if it was
> waiting-for-you). This also should affect telegram the way telegram bot handles when the status changes (validate it does)".

**What it was.** A Close set `live=false` and left the state alone. Production's hooks.log, read 2026-10-29: of 901 closes, 560
were Waiting for you. In 352 of them the dying claude's `SessionEnd` marked the record Done a second or two later. The other 208
— mostly dormant tabs, which run no claude to send one — stayed "Waiting for you" in `sessions.json`. A resume (the Sessions page,
the AI search's `resume` tool) then brought the session back Waiting (`RestoredSessionState` keeps that state), and the bot made
its topic at once: Waiting qualifies (§5.1).

**Now (the PC side, AGENT_MANAGER.md *Closing sessions*).** Every close the user makes lands a Waiting-for-you session in Idle
inside the same registry `Update` that sets `live=false` (`DemoteWaitingOnClose`); a window close or a quit does not.

**The bot, validated on its own path.** The bot reads every change through one door, and a close goes through it like any
status change:
1. The close's `Update` notifies once, with the record already closed AND Idle. The bot's registry observer
   (`_onRegistryNotify`) marks the session dirty and wakes the tick.
2. The tick's facts come from `SnapshotLiveForCards`, which holds live sessions only, so the closed session is not among them.
3. `PlanTopicSync` plans the topic's `Delete` with the reason `closed` (or a `Rekey`, when another session took the same tab
   or continues this one). It never plans the Idle card for it, and the main view's idle notice (§21.31) is only for the reason
   `idle`: a closed session is in no `/idle` list.
4. `_deleteTopic` deletes it: `[msg] topic deleted <id8> (closed)`, 0.07–1 s after the close in production's log.

A close of a session in any other state takes the same path; only its state differs.
- **While a delete waits** — more than `kTopicOpsPerTick` (6) topic operations in one tick (a folder or Close All batch), or a
  429 that parks `deleteForumTopic` — the per-topic pass still sees the closed session's topic. Its state edge is handled as
  any edge (`[msg] <id8> waiting -> idle`, a card edit to "💤 Idle"), until the delete lands and drops the edits still queued
  for the topic. That is the bot's ordinary handling, read in the code; no batch close with topics appears in the log yet.
- **A later resume:** the session comes back Idle. A dormant tab with an old last activity gets no topic while it rests. Once
  its claude starts, `SessionStart` stamps the activity, and the new-tab rule (§21.6) lists it for the idle grace. Its card then
  shows "💤 … leaves the list at …", and it leaves as idle, with the main view's line. Before, it came back Waiting and kept its
  topic until the read decay, and the grace after it. A revive from 🔎 Search is unchanged: `_sweepRevives` holds it in Waiting
  for you on purpose. A pinned session comes back in Waiting for you too: the pin hold applies to a live record (§5.3).
- **A window close or an app quit is unchanged.** The tabs come back with their "Waiting for you" (Reopen Windows, the next
  start). After a quit the start keeps their topics (§5.2); a closed window's topics leave as closed and are made again when
  the reopened window brings the tabs back.

**Found while validating, NOT changed (for the user):**
- **The dying claude's SessionEnd still marks the closed record Done.** For a started tab that is the record's final state. It
  is invisible: the topic is gone, and a reopen reads Done as Idle.
- **The re-adopt race (an observer bug, not the bot's).** 3 of the 901 closes in production's log show it. The Fleet Observer
  re-bound the closing tab's dying claude (`[discover] … (observer wt=…)`, then `[adopt] … bound via observer`, ~0.2 s after
  `close-done`), so the session read live again. In 2 of the 3 the bot then made a NEW topic for the closed tab, with its
  history replay; one card also rang "claude exited" when the SessionEnd landed (5139b8db). The topics stayed until something
  archived those sessions, ~1.5 h and over 16 h later.
  Idle at the close does not prevent it, because the SessionEnd's Done qualifies for a topic. The fix belongs to the observer's
  bind, for example:
  - `RetireHostToken` at the close (it also drops that claude's late hooks: no Done);
  - the probe refusing a retired (session, `WT_SESSION`) pair.

**Tests and checks** (2026-10-29, nothing built):
- The m5 suite gained two groups:
  - `TestCloseAnswersWaiting` (tests_state.cpp, 19 checks): the rule state by state; the Mark Unread; what a reopen makes of
    the record; the registry path as the seams call it (one notify, closed and Idle, the settle clock restarted); a later
    SessionEnd; a pinned session.
  - `TestMessagingCloseAnswersWaiting` (tests_messaging.cpp, 10 checks): the bot's path above on a real registry, with the
    facts built as `_syncTopics` builds them; the directory counts; the resume; and the control: without the demotion, a
    resumed session read Waiting and got its topic back at once.
- An isolated copy (HEAD e75d9548c plus this change alone, its own profile) ran 10,852 checks, with only the 3 known
  `TestTaskbarBadge` failures.
- A negative control (the demotion left out, in the copy only) failed 10 of the new checks.
- `cl /Zs` with the last Debug build's recorded lines passed `TerminalPage.AgentSessions.cpp` and `TabManagement.cpp`. A wrong
  argument count planted in a scratch copy of each failed with C2660 at that line.
- The CLI's `SessionRegistry.cpp`, `agentcli.cpp` and `Persistence.cpp` passed at `/W4 /WX`.
- ⚠ `SessionModels.h` changed (a new inline function, no layout change): the next build purges anyway (672e3bc67, 605e314dc,
  e75d9548c).

**Check after the build** (dev, with its bot):
1. A session Waiting for you with a topic: close its tab. hooks.log shows `[archive] <id> (waiting for you -> idle)`, then
   `[msg] topic deleted <id8> (closed)`; the topic leaves at once, and the main view gets no idle line.
2. Resume it from the Sessions page: its dot is gray (Idle), not goldenrod. Once its claude started, its topic comes back with
   the "💤 … leaves the list at …" card, and it leaves after the grace.
3. Close a window holding a Waiting session, then Reopen Windows: the tab comes back Waiting for you, as before.
4. Close a split pane that holds a Waiting session: `[pane-close] archived <id> (waiting for you -> idle)`.

### 21.46 The state icons the user picked — ✍️ Running, 🔥 Waiting for you — and 🔎 on the Search topic (2026-11-02; NOT BUILT)

> The user's request (2026-11-02): "In agentmaster we use circle with color but in telegram we put in icons for each topic.
> Could we use a colored circle matching status color of agentmaster's circle?" Shown that Telegram has no circle a bot may
> set, they kept the icons with changes: "change lightning to blue man running emoji, Waiting for you is 🤌. if we can make all
> non animated, its better"; then "Give me more options, like 3 dots or something resembling loading" (they picked ✍️ for
> Running), "Not good enough, show me a dump of all icons i can use", and at last "Use fire icon. And have magnifier the icon
> for search topic. And can we stop the animations somehow?"

**What Telegram allows (read and measured 2026-11-02).**
- **Only 112 icons.** A bot may set only the 112 custom emoji that `getForumTopicIconStickers` lists: the set "Topics", the same
  ids as on 2026-10-18, read again with the dev bot. Telegram's own words (core.telegram.org/api/forum): "Telegram Premium users
  can pass any custom emoji to icon_emoji_id, while other users can only use the custom emojis contained in the
  inputStickerSetEmojiDefaultTopicIcons emoji pack". A bot has no Premium. Bot API 10.3 is unchanged: `icon_color` is one of
  six and is set at creation only; `editForumTopic` changes the name and the icon.
- **No circle, no 🏃, no 🤌.** None of the 112 is a colored circle, a person running or pinched fingers. The round ones are a
  silver coin 🪙, a basketball 🏀, a mirror ball 🪩, a crystal ball 🔮 and a soccer ball ⚽.
- **All 112 are animated.** Each is a TGS sticker (Lottie, 3 s at 60 fps), so a bot cannot set a still icon, and only the
  apps decide whether an icon moves:
  - On the phone, Settings › Power Saving switches animated emoji off (Telegram's blog post "Power Saving Mode and More").
  - Telegram Desktop has Settings › Advanced › Battery and Animations › Animated Emoji, but its source (the dev branch, read
    2026-11-02) does not apply it to the topic list. `ForumTopic::paintUserpic` draws the icon with `.paused =
    context.paused`, and the list's `paused` is `isGifPausedAtLeastFor(GifPauseReason::Any)`: a menu or layer is open, or the
    window is inactive.
- **A topic with no icon.** The apps draw it from its NAME. Android, iOS and Web take the first grapheme (§21.22). Telegram
  Desktop takes the first LETTER or digit and skips emoji (`ExtractNonEmojiLetter`), so:
  - a state glyph at the start of a name never showed in Desktop's icon (the "two circles" of §21.22 were the phone's);
  - the Search topic, named "🔎 Search" with no icon, was a blue "S" bubble on Desktop.

**How the icons were chosen.** All 112 were rendered from their TGS (rlottie) and shown to the user as pages of the design-ask
mod, with their real animation:
- **Running ✍️** (#104, "Claude is writing"), picked from the candidates that look like loading or like work: 💬 three dots,
  🪩, 🪙, 💱 circling arrows, ✍️ and 🧠.
- **Waiting for you 🔥** (#13), picked from the sheet of all 112.
- **Unchanged:** Needs approval ❓, Error ‼️, Done 🏁 and Idle ☕️.

⚠ The design-ask helper serves nothing outside a page's own folder. Assets linked as `../x` were broken pages.

**What changed.**
- **The table.** `StateTopicIcon` (MessagingModels.h): Running ✍️ `5238156910363950406`, Waiting for you 🔥
  `5312241539987020022`. The six stay distinct; none is a mark of the prompt line (✅ answered, ⏹ ended), and none is the Search
  topic's 🔎.
- **The topics already made follow.**
  - `TopicRecord::stateIconId` records which icon the last create or rename set. It is persisted as `stateIconId` and omitted
    in the glyph form.
  - `PickNameRename` makes a quiet RE-ICON (`NameRenamePick::icon`) of an icon-form topic whose icon is not its state's
    current one. It has the rank of a quiet re-square and the same conditions: a settled state, the per-topic gap, room in the
    call window (§21.11.3).
  - `_renameTopic` makes it: the same single `editForumTopic`, with the name unchanged, and it records the new id.
- **Files saved before this build** have no `stateIconId`.
  - An icon-form topic then reads as the icon §21.22's table gave its state (`LegacyStateTopicIconId`). So the Running (⚡️) and
    Waiting (💬) topics are re-iconed once each, and the other four states cost nothing.
  - The key is VOLATILE in the bot's repair (PERSISTENCE.md §17). An older build re-icons a topic at every state change from
    its own table without updating the key, so the shadow's value may be wrong. With the key absent, the reader takes what
    that build set.
- **The Search topic** gets Telegram's 🔎 (`SearchTopicIcon`, `5309965701241379366`) and the name "Search" (`SearchTopicName`).
  The magnifier is not repeated beside its icon (§21.22's rule).
  - A new Search topic is created that way. The existing one is edited once (`_setSearchTopicIcon`: one `editForumTopic`;
    Telegram's "topic edited" notice is deleted, as a rename's is).
  - `MessagingState::searchIconThreadId` (persisted) names the Search topic that has the icon. A topic made again — after the
    user deleted it, by an older build, or for another bot (the identity gate resets the field) — gets the icon again.
  - If Telegram refuses the icon (`TopicIconRefused`), the Search topic stays "🔎 Search" without an icon for the rest of the
    run (`_searchIconRefused`, kept apart from the state icons' refusal).
  - A 429, no answer or another refusal waits `kSearchCreateRetryMs` (60 s).
  - A deleted Search topic is forgotten, as the start note forgets it (§21.18), and made again with the icon.
  - ⚠ The edit writes the name "Search" over any name the user gave the topic: no call reads a topic's name back.
- **Logs** (hooks.log):
  - `[msg] topic created: Search (thread N, icon 🔎)`
  - `[msg] Search topic (thread N): icon 🔎, name “Search”`
  - a re-icon, as any rename: `[msg] topic renamed <sid8> → 🔥 “🟦 title”`

**Cost.** A re-icon costs two calls: the edit and the delete of Telegram's notice. Only the Running and Waiting topics re-icon,
within the rename budget (~9 renames a minute at most). They run after the start-up hold, behind every state and color rename.
The history replay yields to them, as it does to any rename.

**Tests and checks** (2026-11-02, nothing built):
- **`TestMessaging`'s §21.22 block:**
  - It checks the new ids.
  - Its fixture records the icon id the way `_renameTopic` does.
- **A new §21.46 block:**
  - The icons:
    - the two new icons;
    - §21.22's ids for Running and Waiting, and the four unchanged;
    - the Search topic's icon (no state's) and its two names.
  - The picker:
    - an older table's icon is a quiet re-icon;
    - with the glyph form wanted it is a re-form, never a re-icon;
    - an unsettled state waits;
    - a state change goes first and is no re-icon;
    - nothing is due once every icon is current.
  - The record: the icon id and the Search topic's thread round-trip; the glyph form writes no icon id.
  - An older file:
    - the lightning and the balloon;
    - an unchanged state reads as current;
    - a stray id in the glyph form is ignored;
    - no Search icon yet.
  - Its convergence: exactly the Running and Waiting topics are re-iconed, once each.
- **The harness, on an isolated copy** (HEAD bc9988b8b plus this change alone, its own profile): 11,442 checks, with only the 3
  known `TestTaskbarBadge` failures.
- **Its negative control** (the re-icon rule switched off, in a second copy) failed exactly the two convergence checks: "a
  topic that shows the older table's icon is re-iconed" and "exactly the running and waiting topics are re-iconed".
- **`cl /Zs` with the last Debug build's recorded lines** passed every unit that includes the changed headers:
  - on the isolated copy: Messaging.cpp, Messaging.Inbound.cpp, .Questions.cpp, .Menus.cpp, .Status.cpp, .Files.cpp,
    .Voice.cpp and Engine.cpp;
  - against the build's PCH: AgentManagerContent.Settings.cpp and TerminalPage.AgentEngine.cpp;
  - and MessagingSearchBridge.cpp.
- **The `/Zs` control:** a probe on the two new members, appended to a copy of Messaging.cpp, failed with C2338 at both lines.
- ⚠ **The next build must purge:** `Messaging.h` (two `MessagingService` members) and `MessagingModels.h` (`TopicRecord`,
  `MessagingState`) changed their layouts.

**Check after the build** (each install, on the phone and in the desktop app):
1. After the start-up hold, the Running topics turn ✍️ and the Waiting ones 🔥, one by one (hooks.log `[msg] topic renamed
   <sid8> → ✍️ …` / `→ 🔥 …`). No "changed the title" line appears, and the other topics are left alone.
2. The Search topic shows the 🔎 icon and the name "Search" (hooks.log `[msg] Search topic (thread …): icon 🔎, name
   “Search”`), and keeps its pin.
3. A session that starts a turn: its icon turns ✍️ about 8 s later, and 🔥 after the turn.
4. hooks.log holds neither `Telegram refused the Search topic's icon` nor `Telegram refused a topic icon`.

### 21.47 ⏎ `/enter`: the prompt waiting in the box, submitted from the phone (2026-11-03; NOT BUILT)

> The user's request (2026-11-03): "I want you to create a new slash command for Telegram. I want you to do slash enter, which
> will send an enter to the terminal. So let's say there's a prompt written to the screen. If I send slash enter, it should
> submit the prompt so Claude Code will start running with it."

**What it is for.** A prompt can sit UNSENT in a session's input box at the PC: typed there and left, typed in by
`/handover-standby` for the user to review ("you review it and press Enter"), carried into a fork's box (PENDING_INPUT.md §11),
typed back after a restart (§10 there). Until now the phone could see it (the card's draft line, `/draft`, the screenshot) and
copy it into the queue (`/takedraft`), but not send it. `/enter` presses Enter at the PC: Claude Code then does what its own
Enter does — at rest a turn starts; while a turn runs it holds the prompt, and the running turn takes it in at its next step (a
`queued_command` attachment), or the next turn starts with it (§21.33's mechanism).

**Only a prompt is pressed on.** The window that hosts the tab reads the input box ON ITS UI THREAD at the press — the thread
every keystroke of the tab goes through, the one that owns the draft swap's lock — with the delivery's own tri-state read
(`ReadInputBoxProbe`, the verification window of 1,000 rows, so a tall briefing is still found as a box), and decides
(`DecideRemoteEnter`, `AgentMaster/MessagingEnter.h`):

| The box reads | `/enter` |
|---|---|
| a prompt (Draft) | presses ONE `\r` (Claude Code's submit) through the session's own injector, then reads the box back |
| empty | nothing: "Its input box is empty: there is no prompt to submit, so nothing was pressed." A dim suggestion is not a prompt (PENDING_INPUT.md §2d), and what Enter does to one is not this command's business |
| a menu or a dialog (MenuOpen) | nothing: an Enter would PICK the option it highlights — an answer nobody chose. The line names that option ("1. Yes, for this session", read from the screen by `FocusedMenuOption`, the bottom-most caret row, so a sent prompt's "❯ 2. …" echo above a menu is not taken for it). The Enter rescue keeps the same rule (DELIVERY_PLAN.md R8: "never press into a menu"), and a plan or a permission prompt is not answered from Telegram (SPEC.md §12.4) |
| no box (NoBox; Unknown) | nothing: a dialog over the box, claude still drawing, a screen not up yet |
| held (a delivery, a draft swap, a mail move, a fill) | nothing: "A prompt is being typed into its input box right now — send /enter again in a few seconds." |

Before the box: a parked tab, an exited claude (Done: its tab may hold the shell that hosted it, where an Enter RUNS whatever
the shell's line holds) and a closed session read the key nowhere (`DecideRemoteEnterTarget`, ⎋ Esc's rule); a Codex session
takes no keys (no injector is bound to Codex); an adopted claude does (the injector bound at the adoption writes into that tab).
The service answers these itself, with no round trip to a window.

**One owner of the box.** Right before it writes, the window takes the delivery gate with the reserved tag `#telegram-enter`
(`kDeliveryGateEnterTag`; the `#` convention of `kDeliveryGateClearTag`), and keeps it until the read-back ends: no runner send,
Send now, `/steer`, swap or fill types into the box meanwhile — they would type into a box whose content is being submitted,
and their own box reads would take the submit for their work. A claim the scheduler's thread won in between answers busy. While
it is held, ⎋ Esc and 🌙 Deactivate answer busy too (~0.2 s when the prompt goes, 4 s at most). A window that dies while it holds
the gate leaves it to the gate's 75 s expiry.

**The read-back** (`RemoteEnterVerify`; `TerminalPage::_AwaitRemoteEnterSubmit`, a coroutine of the hosting window). Every
100 ms for up to 4 s after the press it reads the box again:
- **Submitted:** the box holds no prompt for TWO reads in a row — empty (the submit), a dialog in its place (a submitted
  `/add-dir x` or `/model` opens one) or no box (a submitted `/exit`). One read is not enough: Claude Code mid-repaint reads
  empty or box-less for a moment (the fork carry's "never merely the text changed").
- **Kept:** a prompt is still in the box after 4 s — the same one, or a CHANGED one: an entry Enter picked from a list Claude Code
  showed (`@src/fi` completed to a file, `/mo` to `/model `), a new line after a trailing `\` (its line continuation), or the
  clean-out of invisible characters that cancels a submit (Claude Code 2.1.277+, DELIVERY.md §15). None of them was submitted,
  so a changed text is never read as a submit. One gone read right at the deadline reads as submitted (a late submit is far
  likelier than a repaint frame at exactly that moment).
- **Pressed, unverified:** the screen became unreadable (the tab closes or parks) or the window closed during the watch.
- A Ctrl+S stash that Claude Code puts back ~0.4 s after a real submit refills the box only after the two empty reads that
  decided it.

The coroutine holds the page only WEAKLY across its waits (a strong reference lives one read, on the UI thread), closes the gate
on every path before it replies, and answers "pressed" when anything throws (Rule #18). The window's reply is
`<word>[\n<detail>]` (`BuildRemoteEnterReply`): `submitted` / `kept` / `pressed` / `empty` / `menu-open` / `no-box` / `busy` /
`not-running` / `not-claude` / `failed`, the detail the prompt pressed on, the text kept, or the highlighted option. Anything
else — an empty reply, a garbled word — reads as failed with no detail, never as a press (`ParseRemoteEnterReply`).

**The answer in the topic** — a silent reply to the `/enter` message (`RemoteEnterOutcomeHtml`; the quote is the prompt's first
line, 100 characters, escaped):
- "⏎ Submitted: «fix the drag crash»"; while a turn ran: "⏎ Submitted into the running turn: «…» — Claude Code takes it in at
  its next step, or starts the next turn with it."
- "⏎ Enter pressed, but the box still holds «…» — Claude Code did not submit it. An Enter can also pick from a list it shows (a
  file, a command), start a new line after a \, or only clean out invisible characters: send /enter again to submit it as it is
  now."
- The refusals name their reason and the way out: the empty box, the highlighted option ("… on the card's ⚙️ Session page ⎋ Esc
  closes a dialog, and ⏎ Enter presses the key anyway (it picks that option)." — the second half since §21.61, which made the
  card's ⏎ Enter the raw key), no box ("/screenimage shows what is there"), busy, "Its claude is not running (a parked tab, or
  claude exited), so there is no input box to press Enter in — /activate starts a parked tab.", Codex, no injector.
- No window answered (every window's copy of the reply went uncalled): "⏎ No window answered for its tab (it is closing, or the
  PC is busy) — the Enter may not have been pressed." (`SessionActionAnswer`, §21.41's guard; the hosting window keeps its copy
  until its read-back ends, so the guard never fires while it reads.)

The mirror then posts the submitted prompt as the turn's `👤 You` line, as for any prompt typed at the PC.

**Never later, never with words.**
- An `/enter` older than the backlog age (10 min, D2) is answered "This /enter is 2 h old (sent while Agentmaster was closed), so
  nothing was pressed: an Enter belongs to the screen of its moment. Send /enter again to press it now." — no button: pressing now
  is one more `/enter`. A message a new thread's picker HELD is no backlog (§21.17), and neither is a voice note's transcript that
  was live when the note arrived (§21.43's `am_voice_live`), so `/enter` is taken in `_handleTopicMessage`, which knows both, as
  `/steer` is (`_runSessionCommand` keeps a belt branch).
- `/enter fix it` presses nothing: its words would be dropped while the box's own prompt went. The usage line points at `/steer
  <text>` (words sent now) and a plain message (words queued).
- The 🔎 Search topic refuses it as a session's command; `/cc /enter` forces the word through to Claude Code, which has no
  `/enter` of its own (no `name:"enter"` in the 2.1.310 binary's command table, read 2026-11-03).
- A host without the window round trip (the m5 harness) answers "Not available here." — no fallback press: a blind Enter is what
  this command must never write (unlike `/interrupt`'s fire-and-forget Esc there).

**Where.** The pure half: `AgentMaster/MessagingEnter.h` (the words, the gate's tag, the reply's format, the two decisions, the
highlighted option, the read-back, the texts). The service: `Messaging.Inbound.cpp` `MessagingService::_enterRemote` (the
refusals it can make alone), `_pressEnterRemote` (the round trip and its guard), `_onEnterAnswered` (the line). The window:
`TerminalPage.AgentMessaging.cpp` — `_RemoteSessionAction`'s `kPressEnterAction` branch (the read, the decision, the gate, the
press) and `_AwaitRemoteEnterSubmit` (the read-back); `_RemoteSessionAction` no longer replies for an action whose coroutine
answers later (`replyLater`). The command is in `kAgentmasterCommands`, the chat's "/" menu (`setMyCommands`: "press Enter at the
PC: submit the prompt waiting in the input box") and the topic's `/help`.

**Logs.** `[nav] remote telegram /enter <sid8> -> asked the hosting window`, the window's `[nav] remote session-action
press-enter <sid8>`, hooks.log `[enter] <sid8> Telegram's Enter -> pressed on the prompt in the box (chars=N), reading the box
back` and `[enter] <sid8> Telegram's Enter -> submitted (230 ms after the press)` (or `kept`, with the box's chars), then `[nav]
remote telegram /enter <sid8> -> submitted`. A press refused at the window logs `[enter] <sid8> Telegram's Enter -> menu-open (an
Enter would pick the highlighted option "1. Yes": nothing typed)` (or `empty`, `no-box`, `busy`, …); one refused by the service
logs only its `[nav]` line (`usage`, `refused:backlog`, `refused:closed`, `not-running`, `not-claude`, `refused:no-window-hook`).

**Tests and checks** (2026-11-03, nothing built):
- **m5 `TestMessagingEnter`** (`tests/tests_messaging_enter.cpp`, new):
  - the command: any case, a `@bot` suffix, words kept for the usage line, blanks as none, a longer word not taken, `/cc /enter`
    forced through, refused in the Search topic; the action word distinct from Esc's, Deactivate's and the menu card's; the
    gate's tag reserved and distinct;
  - the words: every result round-trips with and without a detail, a multi-line detail survives, an empty, differently cased or
    padded word and an explicit `failed` read as failed with no detail;
  - the decisions on every kind of session (Running, a dialog, at rest, Error, Done, parked, Codex, a parked Codex tab, adopted,
    closed) and every box read; the order of the checks;
  - the highlighted option: the probe-shaped `/add-dir` dialog with the caret on each option, CRLF, a preview layout, a sent
    prompt's echo above the menu, no caret, a long label, the older caret;
  - the read-back: two gone reads, a repaint frame, a dialog or no box in the prompt's place, the same prompt kept, a changed one
    kept, one gone read at the deadline, an unreadable screen, no read at all;
  - the texts: every result has a line, the quote escaped and cut to its first line and 100 characters, the running-turn
    wording, no refusal claims a press, the backlog line (its age escaped), the usage line, the closed and unanswered lines free
    of markup.
- **The harness, on an isolated copy** (HEAD plus this change alone, its own profile, under a commit guard): on 6a9faa284
  11,681 checks, and again on 8f23157ba (another session's delivery commit landed while this was checked) 11,726 checks — each
  time only the 3 known `TestTaskbarBadge` failures. `TestMessagingEnter` alone (a one-group runner at `/W4`): 57 checks, 0
  failures; `MessagingEnter.h` raises no warning.
- **`cl /Zs` with the last Debug build's recorded lines** (`/W3 /WX` + the `/we` list): all 119 recorded TerminalAppLib units
  pass (`TerminalPage.h`, `Messaging.h` and `MessagingModels.h` reach most of them); on 8f23157ba again the changed units and
  `TerminalPage.AgentObserver.cpp`. No unit of the CLI (`/W4 /WX`) reaches a changed header.
- **Negative controls** (scratch copies outside the tree): an unknown member in the window's new branch and one in the read-back
  coroutine (C2039), `_pressEnterRemote` called with two arguments (C2660) and a `static_assert` on `kRemoteEnterGoneReads` in
  `_onEnterAnswered` (C2338) each failed at exactly its line.
- No data member changed (`TerminalPage` and `MessagingService` gained member functions only), so this change needs no purge of
  its own; the next build purges anyway (§21.43, §21.46, SIDE_PANEL.md §2i).

**Not changed, still open.**
- No card button for THIS press: `/enter` stays typed only. The card's ⏎ Enter (§21.61, 2026-11-25) is the RAW key the user
  picked over this guarded press ("The raw key, exactly like Esc"), a window action of its own (`press-enter-key`).
- `/enter` itself never presses into a menu or a dialog; since §21.61 the card's ⏎ Enter does (it picks the highlighted option,
  plans and permission prompts included — the user's choice), and `/enter`'s menu line names it.
- The mirror's `👤 You` line of the submitted prompt reads "typed at the PC" (its source comes from the queue, and this prompt
  never was in it).

**Check after the build** (dev, the bot):
1. Type a prompt into a session's box at the PC without Enter; `/enter` in its topic → "⏎ Submitted: «…»", the turn starts at
   the PC, hooks.log `[enter] <sid8> Telegram's Enter -> submitted (… ms after the press)`.
2. The same during a running turn → "⏎ Submitted into the running turn: …"; Claude Code takes it in (the transcript's
   `queued_command`).
3. `/enter` on an empty box → "Its input box is empty …"; on an open question dialog → "A menu or dialog is open … («1. …»)", the
   dialog still open at the PC; on a parked tab → "/activate starts a parked tab".
4. `/handover-standby`, then `/enter` in the successor's topic → the briefing goes.
5. `/enter fix it` → the usage line; the chat's "/" menu lists `enter`.

### 21.48 A new session from ANYWHERE: the opener Telegram Android leaves in "All", and `/newsession` in every thread (2026-11-07; NOT BUILT — the next build must purge: `MessagingService` gained a data member)

> The user's request (2026-11-07, a voice note in the topic of session 6dc478dc, the session this work came from): "every time I
> used /new session, it told me that I am in search or something. I would like you to even pull up the Telegram yourself, and
> find those attempts … my expectation was for it to work anywhere I use it. So if I were to go to "all" in the topics and do
> /new session … that opens up a new topic with a temporary name that, as soon as we finish setting up … we need to pick a
> folder and then pick the model. And then voila, it's ready. But instead there's this workaround: I have to send a message
> that creates a topic in the name of my message, and then in there I need to send a message and then start all the process.
> … and essentially the titles here are also not being synced. They are sort of stuck with the name that I gave them."

#### 21.48.1 What went wrong (production 0.8.0.11, the owner's chat, 2026-11-07 18:32–18:56)

Read from production's `hooks.log`, `messaging\telegram\state.json` and the chat itself (Telegram Web A, in the owner's Chrome):

- **Five threads the user opened from "All" never got their first message.** `/newsession` ×3 (threads 43319 at 18:32, 43322
  at 18:33, 43352 at 18:48), `/help` (43349, 18:48) and a voice note (43341 "Media", 18:47): each `forum_topic_created` came
  and was logged ("opened by the user (an implicit name): its folder picker goes up with the first message"), but Telegram
  itself shows each thread as "No messages", and their wizard records sit in `state.json` untouched (no picker, nothing held)
  until the 24-hour abort.
- **The messages came WITHOUT `message_thread_id`** and were read as the main view's (the main view logs nothing):
  `/newsession`, "Look at pr" and "Hey" got "This is Agentmaster's bot. Each working session has its own topic; the 🔎 Search
  topic finds old ones …"; `/help` got the 🔎 Search topic's help ("🔎 Search — Write what you look for in plain words …") —
  the user's "it told me that I am in search"; the voice note got `voice thread=0 -> refused:no-session` ("Voice notes are read
  in a session's topic, in the 🔎 Search topic (as a search), or in a new thread, which starts a new session").
- **The workaround:** a SECOND message written inside the empty thread came stamped, was held, and started the wizard — "Hey"
  in "Look at pr" (43346) a minute later, which became 7f64d66b "localization"; "He y" in "Hey" (43375) 8 s later, which became
  6dc478dc.
- **The client changed, not Agentmaster.** Every implicit thread before (36 since 2026-10-17, the last two on 2026-11-04: 40773
  and 40785) got its first message WITH its id, 0.1–1 s after the creation; no code that reads `message_thread_id` changed
  since. Telegram for Android 13.0.x (DrKLO/Telegram#2179, open) creates the thread and then sends its opener topic-less; Desktop
  still stamps it. Other bots met it the same week — NousResearch/hermes-agent#141751, whose time rule §21.48.2 follows. MTProto's
  own rule for bot forums (core.telegram.org/api/forum): "graphical clients should prevent users from sending topic-less
  messages …: before sending/forwarding the message(s), a new topic must first be created …, and the messages should be sent to
  the newly created topic, instead."
- **`/newsession` had no meaning outside a session's topic.** The main view ran `/help` and `/status` only; the 🔎 Search
  topic's bare `/newsession` answered "Usage: /newsession <folder> [model]"; and in a thread no session owned, `/newsession` was
  HELD like words and replayed at the bind as the new topic's own `/newsession` — a second session in the same folder.
- **"stuck with the name that I gave them":** threads named after a command ("/newsession", "/help", "Media") never got a
  session, so nothing ever renamed them; the bind renames only the thread of a session.

#### 21.48.2 The opener follow

`NewThreadOpenerFollow` (`MessagingNewThread.h`, pure; `MessagingService::_openerFollow`, under `_mtx`):

- **Started** by every `forum_topic_created` from the owner (`_onUserThreadCreated`), with Telegram's `date` of the creation —
  never by a thread the bot creates (its service message comes back with the bot as the sender, which `_handleMessage` skips).
- **A thread-less message** (`message_thread_id` absent) that Telegram stamped at most `kNewThreadOpenerFollowSec` (5 s) after
  the creation — or after the message the follow adopted before it, so a long opener the client splits into several messages
  goes whole — is the thread's OPENER. Both stamps are Telegram's `date` (the moment of SENDING, whole seconds), so the rule holds
  in a backlog read after a restart; message-id adjacency was hermes-agent's first rule and misrouted (the ids are one sequence
  over every private chat of the bot).
- **A message with a thread id ends the follow** (Desktop stamps the opener: nothing is adopted), and so does a thread-less one
  past the window, one stamped before the creation, or one with no stamp.
- **An EDIT never adopts by time** (an old main-view message edited right after a creation stays there): only a message the
  follow adopted (or the service moved, §21.48.4) is routed again — its edit carries no thread id either.
- **Only messages with content** take part (`NewThreadMessageCarriesContent`: text, a caption, a voice note, any media); a
  service message (a pin) neither adopts nor ends the follow.
- **Routed by a copy.** `_handleMessage` gives an adopted message a COPY that names the thread (`message_thread_id`, set by
  `WithMember`: `json::Value::Set` only appends, and `Find` returns the first) and carries `kNewThreadMovedKey`
  (`"am_moved_to_thread"`), and reads the copy again — so the voice path, the `/search` pair, the wizard and the hand-over all
  read it in its thread, and the mark keeps it from being routed twice. A message the voice lane hands back was routed when it
  came.
- **The moved messages** (adopted, or taken by a thread the bot opened) are remembered — at most `kNewThreadMovedMemory` (64),
  the oldest forgotten first. `_start` resets the follow and refills the memory from the held messages that carry the mark (the
  wizards and binds are persisted, §21.25); a new bot (the token changed) forgets both.

#### 21.48.3 Never quoted from inside its thread

A moved message stays in "All" (only the client could move it). A reply inside the thread that quotes it is a reply to another
topic's message: the Bot API sends such a quote as an external reply, which `allow_sending_without_reply` does not cover ("Always
False for replies in another chat or forum topic") — refused once the message is deleted, and possibly placed by the quoted
message. So the send loop, right after an item's `beforeSend` sets its quote, drops the item's `reply_parameters` when they name
a remembered moved message and the item targets a thread (`_dropQuoteOfMovedMessage`); a reply in the main view, where the
message is, keeps its quote. Its reactions are untouched (👀 while held, the turn's ✍ / ✅ status): a reaction names a message,
not a topic. So the session's first answer lands in its thread without a quote, and the prompt it answers sits in "All" with
its status.

#### 21.48.4 `/newsession` everywhere, and the main view's own commands

| Where | `/newsession` |
|---|---|
| **The main view** ("All" on a client that posts there, thread 0) | the bot opens a thread named "🆕 New session" (`kNewSessionThreadName`; `createForumTopic` through the outbox at the answer's priority, `_openNewSessionThread`) and starts its wizard there on a worker (`_startOpenedNewThread`: the picker's lists probe folders, and the send loop must not wait); a silent line in the main view names the thread with an "open it" link (`BuildNewSessionThreadOpenedHtml`), or "(first in the thread list)" before the bot's username is known. A refusal is answered there |
| **A thread no session owns** — the thread Telegram opened for the command (Android via the follow, Desktop stamped), or any wizard's thread | the wizard itself, never held (`_holdForNewThread` → `_newSessionInThread`): an untouched thread Telegram named after the command is renamed "🆕 New session" (`_renameNewThread`, the temporary name the session's title replaces at the bind; its "topic renamed" notice is deleted like the bot's own) and gets its picker; a thread with a picker gets it posted again below the command |
| **A thread whose launch runs** | "A new session is already starting in this thread — it is up in a moment. Then /newsession here opens another one in its folder." Nothing held |
| **The 🔎 Search topic** | bare: a thread the bot opens, as in the main view (it answered a usage line); `/newsession <folder> [model]` still opens the session at once (§21.7) |
| **A session's topic** | unchanged: a new session in that session's folder, like the card's 🆕 New Session |

- **Arguments** (`ParseNewSessionArgs`, the Search topic's split: a "quoted folder" or the first word, then the model): in a
  thread the bot opens, or Telegram opened, a folder is pre-picked as a TYPED folder at any step (checked case-insensitively; a
  missing one is only offered for creation, §21.25.2), and a model after it is taken once the folder step went through, as
  "/model <id>" typed at the model step (the id checked, §21.25.3). A word that is no absolute path is answered ("… is not a
  folder's full path") and the picker shown.
- **The main view runs** (`kMainViewFleetCommands`, `_runMainViewCommand`): `/help` and `/start` → the main view's OWN help
  (`_sendMainHelp`: writing here opens a new thread for a new session, `/newsession`, the fleet commands, the `/search` pair; it
  sent the Search topic's help before); `/status`, `/idle`, `/board`, `/pauseall`, `/resumeall`, `/verbose`, `/recreate` → run as
  the Search topic runs them (only `/help` and `/status` worked here before). A session's command → "… works in a session's
  topic. Here: /newsession …"; a Claude Code command → the main view's line, which now names `/newsession`; an EDIT → nothing (it
  got the main view's answer again before).
- **Words in the main view** (a client that posted them there, or a follow that missed) open a thread the bot names after them
  (`NewThreadNameForMessage`: the first non-empty line, at most 64 UTF-16 units, never cut inside a surrogate pair), which holds
  them as the session's first prompt — remembered as moved (§21.48.2), so their edits reach the thread. They were answered and
  lost before.
- **A thread opened only for a main-view command** — its only message `/help`, `/status`, `/idle`, … (`_newThreadUntouched`: no
  picker, nothing held, a name Telegram gave it) — is answered in the MAIN VIEW, where the user wrote it, without a quote (the
  message may go with the thread), and the empty thread is deleted (`_abortUntouchedNewThread`), as §21.25 does for one opened
  only for `/search`. A thread the user named, or whose wizard has begun, keeps such a message for its session as before.
- **Texts**: the chat's "/" menu lists `newsession` as "a new session: a new thread asks its folder, model and window (in a
  session's topic: in its folder)"; the Search topic's help, its first message and its fallback line name `/newsession [folder]`.

#### 21.48.5 What stays

- The user's message stays in "All": the thread shows the picker, then the conversation; the prompt and its reactions are in
  "All" (only Telegram's client can move a message; hermes-agent's fix has the same limit).
- The five threads left from 2026-11-07 hold untouched wizard records: the 24-hour abort deletes them from 18:32 on 2026-11-08
  while Agentmaster runs (or the user deletes them).
- A follow does not survive a restart that falls between a creation and its opener (one getUpdates answer carries both; the
  opener then reads as main-view words, which open a thread of their own, and the empty thread is aborted after a day).
- A voice note posted in the main view by a client that does not open a thread is still refused there (§21.43's route); from
  Android it reaches its "Media" thread through the follow.

#### 21.48.6 The code, the tests, what was checked

- **Code.** `MessagingNewThread.h`: `kNewSessionThreadName`, `kNewThreadNameMaxChars`, `kNewThreadOpenerFollowSec`,
  `kNewThreadMovedMemory`, `kNewThreadMovedKey`, `kMainViewFleetCommands`, `NewThreadOpenerFollow`, `NewThreadMessageCarriesContent`,
  `NewThreadNameForMessage`, `BuildNewSessionThreadOpenedHtml`, `NewSessionArgs` / `ParseNewSessionArgs`, `IsMainViewFleetCommand`.
  `Messaging.h`: `_openerFollow`; `_openNewSessionThread`, `_startOpenedNewThread`, `_newSessionInThread`, `_newThreadUntouched`,
  `_runMainViewCommand`, `_sendMainHelp`, `_renameNewThread`, `_dropQuoteOfMovedMessage`. `Messaging.Inbound.cpp`: the follow in
  `_handleMessage`, the main view, the command-only thread, `_onUserThreadCreated`'s follow, `/newsession` in `_holdForNewThread`,
  the Search topic's bare `/newsession`, `WithMember` / `WithoutMember`, the new functions, the help texts. `Messaging.cpp`: the
  send loop's quote rule, `_start`'s reset and refill, the bot change's reset, the "/" menu, the Search topic's first message.
- **Tests** (`TestMessagingNewThreadAnywhere`, `tests_messaging_newthread.cpp`): the follow — an opener in the creation's second,
  split chunks (the window from the last adopted one, its inclusive edge), the end of the window, a message stamped before the
  creation, an unstamped one, an unstamped creation, thread 0, a stamped message ending the follow (Desktop's opener), a second
  creation replacing it; edits (a moved message's edit routed, another one not, no adoption by time, the follow untouched); the
  moved memory (update, no zero ids, the cap, oldest first), `Reset`; which messages take part (text, caption, voice, video note;
  not the creation, a pin, an empty text, a non-object); the thread's name (as is, the first line, blank, the cap, a surrogate
  pair at the cut, the service's name within 1–128); the arguments (none, a folder, a folder and a model trimmed, a quoted folder,
  an unclosed quote, an empty quote); the main view's commands (each of its nine, a `@bot` suffix; not `/newsession`, `/search`,
  `/search_tab`, a session's command, a Claude Code command, words); the opened line (the link, the words' form, no username,
  the name escaped).
- **Checked** (2026-11-07, HEAD b67576483 + this change, an isolated copy on Q: with its own profile): the m5 suite 12,153 checks,
  only the 3 known `TestTaskbarBadge` failures; a negative control (`kNewThreadOpenerFollowSec` planted at 4 in the copy) fails
  exactly the new group's two edge-of-window checks (5 failures), and the copy matched the tree byte for byte afterwards. `cl /Zs` with TerminalAppLib's flags (`/W3 /WX` + the `/we` list, `/sdl`,
  `/permissive-`) on the eight engine units that include the changed headers (`Messaging.Inbound.cpp`, `Messaging.cpp`,
  `Messaging.Voice.cpp`, `.Files`, `.Menus`, `.Questions`, `.Status`, `Engine.cpp`) and the test unit: all pass; a probe naming a
  member the follow lacks fails with exactly C2039. The three PCH units that include `Messaging.h`
  (`AgentManagerContent.Settings.cpp`, `TerminalPage.AgentEngine.cpp`, `MessagingSearchBridge.cpp`) were not compiled (no local
  build tree; 4 GB of RAM free): they include the header only. NOT BUILT; nothing tried live.

**Check after the build** (the dev bot; Android 13.0.x for 1, 2, 5 and Desktop for 2):
1. In "All", write "fix the header" → the thread "fix the header" shows the picker at once, no second message needed;
   `hooks.log`: `[msg] new thread N: its opener (message M) came without the thread's id (Telegram Android's "All" view); taken
   as the thread's`. Pick the folder, the model, the window → the session starts with "fix the header" as its first prompt, the
   thread is renamed to the session's title, its first answer lands in the thread without a quote, and the message in "All" wears
   👀, then the turn's status.
2. `/newsession` in "All" (Android, then Desktop) → the thread Telegram opened is renamed "🆕 New session" and shows the picker;
   nothing is held.
3. `/newsession K:\source\Agentmaster` there → the model step at once; `/newsession K:\source\Agentmaster sonnet` → the window
   step (with one window open, the launch).
4. `/help` in "All" → the main view's help in "All", the "/help" thread gone; `/status` and `/idle` the same.
5. A voice note in "All" (Android) → its "Media" thread holds it with the picker; the session transcribes it as its first prompt.
6. `/newsession` in 🔎 Search → "🆕 New thread “🆕 New session” …" with a link that opens a thread with the picker.
7. Edit the opener in "All" before picking → the picker's held message changes (the hand-over sends the edited words).

**Logs:** `[msg] new thread N: its opener (message M) came without the thread's id …` / `… an edit of its opener …`, `[nav]
remote telegram new-thread N opener msg=M` / `opener-edit`; `[msg] new thread N opened by the bot for /newsession in the main
view: “🆕 New session”` (or `for words written in …`), `[nav] remote telegram new-thread open (the main view) /newsession`,
`[nav] remote telegram new-thread N opened (the main view)`; `[nav] remote telegram new-thread N /newsession`, `[msg] new thread
N was opened with /newsession: renamed “🆕 New session” until the session's title replaces it`; `[nav] … /newsession ->
already launching`; `[msg] new thread N aborted (its only message was /help, answered in the main view): the thread is deleted`;
`[nav] remote telegram /help (main view) -> help`.

### 21.49 The card's 🖼️: the screenshot is taken only when it is tapped (2026-11-10; NOT BUILT — the next build must purge: `MessagingModels.h`'s `CardButtonFacts` and `Messaging.h`'s `CardState` changed)

> The user's request (2026-11-10), on the flakiness study's row "Card screenshots time out": "I think we abuse sending
> screenshots. to the right of Session button, add a picture emoji button that takes jsut 10%-20% (fit the emoji) of the row and
> not all the row its sharing with session. When user clicks on that emoji, it updates the bottom pinned tab with a picture like
> we do now automatically".

#### 21.49.1 What was wrong (production, the flakiness study of 2026-11-10)

- **The 6-hour flood hold.** A 429 asking for 21,890 s parked every method: the bot silent, its buttons unanswerable. The 2.5
  hours before it carried 58–166 calls per 10 minutes, nearly all sticky-card edits, each uploading a NEW picture (`drawn=43–128`
  per 10 minutes, 10–28 MB). That is under the ~18 calls a minute the outbox keeps (§21.9), so card edits with uploads meet a
  limit of their own.
- **~35,000 screen reads the windows did not answer in time** — `card picture not ready within 4 s` (a post or edit) and `card
  picture look not answered within 30 s` (a look) — across hundreds of sessions, worst in the minutes after each restart; each
  one a dispatcher item on a busy UI thread.
- Why so many: §21.42 read the screen at every change of a card's text (a running card at every 20 s edit), and since 2026-11-01
  looked again 3 s after every change into a state at rest, with a backoff after each late read, and every 1.5 s during a tab's
  start.

#### 21.49.2 The decision (the user's, 2026-11-10)

- **Where: in the card's keyboard, right of ⚙️ Session** (option A of three mockups). Telegram splits a keyboard row EQUALLY —
  the Bot API (10.3) has no width — so 🖼️ takes half the row, not the 10–20% asked for. The other two mockups kept ⚙️ Session's
  full width but put the button elsewhere: an in-text button at the end of the card's first line, or the rich message's own
  button row at the card's bottom right (new in Bot API 10.3, its look unverified).
- **After a tap: keep it.** The picture stays on the card until the next tap; every later post and edit reuses it by its
  `file_id` (no upload), and its caption keeps the moment it was taken. **No screenshot is ever taken automatically.** (2026-11-14,
  the user's next request: the card also takes one by itself after a turn's end, an error and an approval request — §21.55; the
  tap stays as it is.)

#### 21.49.3 How it works

- **The button** (`BuildCardButtonRows`, `CardButtonFacts::pictureButton`, `kCardVerbCardPicture` = `c:cardpic:<id>`, 46 bytes):
  Main's first row is `[⚙️ Session][🖼️]` — the emoji alone, U+1F5BC + U+FE0F. In Error or after an exit, 🔄 Restart Session moves
  to a row of its own under them: three buttons in one row would cut its label short. Never on a card whose tab shows no screen —
  a parked tab in any state (its row stays `[⚙️ Session][▶ Reactivate]` or `[⚙️ Session][🔄 Restart Session]`) or a closed session:
  the rule is `deactivatable || takesEsc` (a tab Agentmaster started, or an adopted claude). The service shows it while
  `_cardPictureButtonWanted()`: the cog's switch, rich cards, a window that can read screens — NOT the run's refusal stop
  (§21.42's three refusals), which flips by itself and back at the next start and would re-edit the whole chat twice; a tap then
  says why nothing happens. ⚠ Not the Session page's 🖼 Screen Image, which posts the screen as a photo message of its own.
- **The tap** (`_handleCallback` → `_cardPictureFromTap`): the card the button sits on is found by its message, as a page flip
  finds it (a `/clear` carried it to the tab's next session: that one's screen). Refused at once, the toast saying why
  (`CardPictureTapRefusal`): a closed session, pictures off, pictures stopped for the run, classic cards, no window hooks, a
  parked tab, no card, or BUSY — a tap's read, drawing or delivery for this card still runs (`CardState::tapPictureSinceTickMs`;
  `kCardPictureTapBusyMs`, 60 s at most, the belt for a send never answered). Otherwise the hosting window reads the screen once
  (`_withCardPicture`, §21.42's read: `screen-snapshot`, `PlanCardPicture`): a changed screen is drawn on the worker; an unchanged
  one reuses the card's photo, captioned now; a blank screen (a claude still starting) or none (a terminal not up yet) brings no
  picture and a toast; no answer within `kCardPictureTapWaitMs` (30 s, longer than the tap's 9 s hold on purpose: a busy window
  answered 5–9 s late on 2026-11-01, and the picture still lands after the tap's "still working" answer) is `Stale`.
- **Delivery.** The picture becomes `CardState::tapPicture`; the tap's hold moves to the card (`_awaitCardChange`) and the tick
  runs at once. `_refreshCard` then makes a PICTURE-ONLY edit — the card's same text and buttons with the new picture — at an
  answer's priority, without moving the card's 20 s edit gap; a post or edit decided meanwhile carries the picture too
  (`CardState::tapPictureQueued` keeps a second picture-only edit out). The tapped button spins until that edit is answered
  (§21.28). Telegram's answer records the photo (`_noteCardPictureShown`), and `_settleTapPicture` ends the wait — or, when
  Telegram refused the picture or the call failed, drops it with a toast (`CardPictureDeliveryText`): a failed picture is never
  sent again by itself. A card the user deleted keeps the picture waiting: the card posted in its place carries it.
- **Every other post and edit** carries the picture the card has (`CardPictureToCarry`: the tap's picture until it is
  delivered, else the held photo by its `file_id`, captioned with its own moment) — a rich edit without it would drop the photo
  (§21.42's probe) — and reads nothing. A card that never had a picture goes as text until the first tap.
- **The rollout.** At the first start of a build with the button, and whenever the cog's switch (or the rich switch) flips, 🖼️
  joins or leaves EVERY card's Main keyboard, and a card's hash covers its buttons: edited at the 20 s gap, a chat of a few
  hundred cards would be re-edited within a minute — the very burst that earned the flood holds. A card whose ONLY change is that
  button (its twin with the other value of `pictureButton` is what the topic shows) goes through the slow form upgrade's slot
  instead (`_takeCardFormatSlot(…, SlowCardEdit::PictureButton)`: one card per 10 s across all topics, within the call budget — dev's ~50
  cards in ~8 minutes, production's ~500 in ~1.5 hours); a card with any other change (its text, its page, a state, a tap waiting)
  brings the button along in its own edit.
- **Removed** — §21.42's automatic reads and their machinery (the reads of 2026-10-27 and the looks and launch watch of
  2026-11-01, commits `35426a13d` and `60cf43c87`, in both installs today, ad89700e3): every post and edit's screen read and its 4 s
  bound (`kCardPictureWaitMs`), the looks (`CardPictureTrack`, the settle look, the backoff, the give-up, `_lookAtCardPicture`),
  the launch watch (`kCardPictureLaunch*`, `_logCardLaunchWatch*`), the reads `Kept` / `Unchanged` / `Moving`, `PlanCardPicture`'s
  look basis and their tests. They are in git at `6d14f793c`, this change's parent.

#### 21.49.4 The cost now

Per tap on a changed screen: one screen read (0.3–0.6 ms on the window's UI thread), one drawing on the worker (~90–185 ms)
and one edit with its upload (~0.1–0.6 MB); per tap on an unchanged screen: one edit reusing the photo. Nothing else — no read,
no upload, no extra edit. The census line: `pictures(tapped=N drawn=N reused=N noscreen=N blank=N late=N skipped=N carried=N
kept=N none=N, K KB drawn)` (a kind with no count is left out; `carried` the sends that delivered a tap's picture, `kept` the
ones that carried the card's photo by `file_id`).

#### 21.49.5 Logs

`[nav] remote telegram cardpic <sid8> -> reading | drawn (the card's next edit carries it) | reused (…) | noscreen | blank |
stale | dropped (the card moved on) | closed | pictures-off | pictures-stopped | classic-cards | unavailable | parked | no-card |
busy`; `[msg] <sid8> card picture of a tap not ready within 30 s (…): no picture this time, the card keeps the one it shows`;
`[msg] <sid8> card picture of a tap was not delivered (…); the next tap tries again`; `[msg] <sid8> card re-edited for its picture
button (its buttons only; …)`. §21.42's drawing and refusal lines stay.

#### 21.49.6 The code, the tests, what was checked

- **Code.** `MessagingCardPicture.h` (the pure half: `CardPictureToCarry`, `kCardPictureTapWaitMs`, `kCardPictureTapBusyMs`,
  `CardPictureTapBusy`, `CardPictureTapRefusal` with its text and log word, `CardPictureTapReadText`, `CardPictureReadWord`,
  `CardPictureDeliveryText`; the looks' rules removed); `MessagingModels.h` (`kCardVerbCardPicture`, `CardButtonFacts::pictureButton`,
  Main's rows); `Messaging.h` / `Messaging.cpp` (`CardState`'s tap fields, `_cardPictureButtonWanted`, `_cardPictureFromTap`,
  `_settleTapPicture`, `_withCardPicture` for a tap only, `_refreshCard`'s carry, picture-only edit and 🖼️-only slow upgrade,
  `_takeCardFormatSlot`'s `pictureButton`, `_cardMarkupFor`'s override, `_postCard`'s answer, the census); `Messaging.Inbound.cpp`
  (the verb, the topic's `/help` line); the cog's tooltip (`AgentManagerContent.Settings.cpp`).
- **Tests** (`TestMessagingCard`, `tests_messaging_card.cpp`): section 1 pins the button — Main with and without it; Error and an
  exit with 🔄 Restart Session on its own row; never on a parked tab, a parked tab in Error or a closed session; an adopted claude
  has it; not on the Session page; its data's 46 bytes; two buttons a row and 64 bytes on every page with and without it. Section
  1d keeps §21.42's checks that still hold and adds the carry, the tap's two bounds, every toast (refusals, reads, deliveries) and
  the log words.
- **Checked** (2026-11-10, HEAD 82a626ecf + this change, isolated copies on Q: with their own profile — peer sessions were
  committing beside it): the m5 suite 12,534 checks, only the 3 known `TestTaskbarBadge` failures; `cl /Zs`
  with TerminalAppLib's recorded flags (the clean Release worktree's PCH, ad89700e3) on the eleven units that include the changed
  headers — `Messaging.cpp`, `Messaging.Inbound.cpp`, `.Files`, `.Menus`, `.Questions`, `.Status`, `.Voice`, `Engine.cpp`,
  `AgentManagerContent.Settings.cpp`, `TerminalPage.AgentEngine.cpp`, `MessagingSearchBridge.cpp`: all pass; two negative
  controls fail exactly at their lines (C2039 inside `_cardPictureFromTap`, C2338 beside the verb's dispatch). The CLI compiles no
  messaging unit. NOT BUILT; nothing tried live.

**Check after the build** (the dev bot; watch `hooks.log` and the census):
1. Within minutes of the start every card's Main shows `[⚙️ Session][🖼️]`, one card per ~10 s (`card re-edited for its picture
   button`), with no burst of edits in the census; a parked tab's card still shows `[⚙️ Session][▶ Reactivate]`.
2. A running session: the card's text updates every ~20 s as before, its picture does NOT change; no `drawn` in the census
   without a tap.
3. 🖼️ on a waiting session's card: the button spins, then the card shows the screen captioned with the tap's time; 🖼️ again with
   nothing changed on screen → the same photo with a new caption time and no upload (`reused`).
4. 🖼️ twice quickly → the second: "Taking the screen already …".
5. A session in Error: `[⚙️ Session][🖼️]` over `[🔄 Restart Session]`.
6. A new message in the topic: the card re-posts below it WITH its picture (by `file_id`).
7. The cog's switch off: 🖼️ leaves the cards one at a time and each picture goes with its card's next edit; on again: 🖼️ comes
   back the same way.
8. 🖼️ right after ▶ Reactivate, while claude is starting → "Claude is still starting …"; again a few seconds later → the screen.

### 21.50 The durable outbox: a queued message survives a 502, a timeout, a flood hold, a swap, a quit and a crash (2026-11-10; NOT BUILT — the next build must purge: `Messaging.h`'s `OutItem` and `MessagingService` gained members, `TelegramApi.h` changed)

> The user's ask (2026-11-10): "What design will allow us to never lose a message? can we queue messages while persisting to
> disk and dequeueing, all efficiently. Even bad gateway, all messages must be durable and queue-wise recovering." The design
> and the user's four decisions (D-O1 a JSONL journal with the queue in memory, D-O2 at-least-once, D-O3 crash-safe at once and
> power-safe within 250 ms, D-O4 a deleted topic made again, found by its thread id) are
> [MESSAGING_OUTBOX.md](MESSAGING_OUTBOX.md); "Implement" built the part below (its §14 lists what differs from the design).

#### 21.50.1 What changed, by the losses the design found (MESSAGING_OUTBOX.md §1)

| Loss | Now |
|---|---|
| A 502 or a transport failure dropped the item (only a 429 was retried) | backed off and sent again: a journaled item until Telegram answers, a keyed one until it goes, the rest up to 3 attempts (§21.50.3) |
| A final reply, a remark, a prompt line had no callback, so nothing sent them again | they are DURABLE: journaled at once, recovered at every start |
| Every start emptied the queue (`_outbox.clear()`), and the app quits with TerminateProcess | `_start` recovers the journal's undelivered items before any thread runs |
| An idle topic's delete purged what waited for it | an IDLE delete waits until its queued messages went; a CLOSED tab's topic still goes at once (Telegram deletes a topic with its messages) |
| A deleted topic's card was posted into the dead thread every 60 s for days | the thread is HELD and probed; a topic gone for sure is made again with its history (§21.50.4) |
| A restart forgot Telegram's flood hold | the hold is journaled in wall time and restored when it is still ahead |
| `Stop()` could miss the long poll (one abort slot for four threads): a cog Save froze every window up to ~40 s | `TelegramApi::Abort` ends EVERY request in flight; `Shutdown` (Stop's) also refuses new ones |

Not changed: the mirror's transcript cursor is still saved in `state.json`, apart from the journal (MESSAGING_OUTBOX.md §9.2 is not
built), so a process killed within `kStateProgressSaveGapMs` after a mirror pass shows that pass's messages a second time —
at-least-once, as D-O2 accepts; nothing is lost that way.

#### 21.50.2 Which items are journaled

- **Durable** (`OutboxItemIsDurable`, MessagingOutbox.h): a plain post of the conversation — `sendMessage` / `sendRichMessage`
  with no key, no buttons (`reply_markup`), not a history replay item, not sent as the user (`business_connection_id`), not
  the secretary bot's, no upload. That is the prompt lines, remarks, final replies, answers, command replies, change and idle
  notices, voice echoes. `OutItem::durability` overrides the rule (`0` for the chunks and fallbacks of a KEYED message, which
  carry no key themselves: a card's pieces must not come back without the card).
- Everything else stays in memory as before §21.50: cards and their edits, reactions, prompt statuses, the directory, question
  and menu cards, pickers, photos and documents, tap answers, chat actions, a replay batch — each is rebuilt by its own state
  machine after a restart, or is worth nothing late.
- A recovered item has NO callback (its closures died with the run). The sender applies its fallback itself: a rich message
  Telegram refuses goes as the classic HTML the put carried (`fb`, `OutItem::fallbackHtml`), an HTML message whose entities
  Telegram cannot parse goes as plain text (`OutboxPlainTextOfHtml`, `_queueRecoveredFallback`). A recovered final reply
  goes without its quote unless its put carried one (the quote's `beforeSend` is gone).

#### 21.50.3 The send loop (`_sendLoop`)

- **The answer table** (`ClassifyOutboxAnswer`): ok / "message is not modified" / `TOPIC_NOT_MODIFIED` → sent; 429 → the
  parking as before (§21.14.3); 5xx or no answer → transient; "message thread not found" / `TOPIC_ID_INVALID` → the thread
  may be gone; anything else → refused.
- **Transient**: the item backs off IN ITS PLACE — 1, 2, 4, 8, 16, 32 s, then every 60 s, each ±20 % (`OutboxBackoffMs`) —
  and goes again: a durable or keyed item until Telegram answers, a bounded one (deletes, pins, a history item) up to
  `kOutboxBoundedAttempts` = 3 attempts in all. Never retried, as before: `createForumTopic` (a second topic), a tap's
  answer, a chat action, a send as the user (its echo guard expires), the secretary bot's sends, uploads. One back-off line per
  minute in `hooks.log` (`[msg] outbox: sendRichMessage HTTP 502 (attempt 3): it goes again in 4 s`); the census counts them.
- **Lanes**: inside one thread a POST (`OutboxMethodPostsIntoThread`) never overtakes an earlier post that waits — in its
  back-off or under its method's flood hold (`OutboxLaneBlocks`) — so a reply never lands above its prompt. Edits, deletes
  and reactions wait for nothing; across threads the (priority, seq, sub) order is unchanged.
- **The circuit breaker** (`OutboxBreaker`): 8 transient failures in a row over all items = Telegram unreachable — nothing is
  sent for 15 s, then one item probes; each failed probe doubles the pause up to 5 minutes; any HTTP answer below 500 closes
  it (`[msg] outbox: Telegram did not answer 8 calls in a row …` / `… answers again after N s`).
- **A short 429** (up to 60 s) is waited out and the item is put back in its place — it used to be called once more inline,
  and a second 429 reached its callback as a failure.
- **`beforeSend`** (a reply's quote) runs once: an item that goes again keeps the quote it got and never gets a second
  `reply_parameters` member.
- **The journal's last word on an item**: `ok` with its message id; or `drop` — "replaced by its fallback" when the refusal has
  one (`RefusalHasOutboxFallback`), else Telegram's words, and the whole item is kept in `outbox\dead.jsonl` (a DEAD letter:
  refused in every form; `[msg] outbox: a sendMessage for thread N was refused for good (HTTP 400: …): kept in
  outbox\dead.jsonl`).

#### 21.50.4 A topic that is gone — found by its thread, never its title

- A POST answered "message thread not found" HOLDS its thread (`_heldThreads`, `HoldThread`): the item keeps its place, every
  post into the thread waits, edits go on. One log line per hold. Only posts: for a topic call, a delete or a chat action, "not
  found" stays its answer (a delete of a gone thread is done), which its callback hears as before.
- The tick PROBES a held thread 10 s later (`_tendHeldThreads`, after the sync; at most two probes a tick, through the call
  slot): `editForumTopic` with the topic's own name and icon as its record says — "exists" also puts a drifted title back in
  sync, the user's caution of D-O4 — or with no change at all for a thread no record names. Ok, `TOPIC_NOT_MODIFIED` or a
  refusal about something else → it exists: released, its posts go. "Not found" → probed again 30 s later; two in a row → GONE.
  No verdict (no answer, a 5xx, a 429) → probed again after 30 s, doubling to 5 minutes. A thread probes found 3 times within
  10 minutes while it kept refusing posts counts as gone at its next refusal.
- **Gone** (`_settleGoneThread`): the session's record is FORGOTTEN (found by the thread: a Rekey keeps it), so the topic sync
  plans the topic again like a new one — its current name and state, its whole history replayed (§21.9). The queued items that
  replay sends again — the mirror's (marked by `OutboxMirrorPassScope` around `_onStateEdge`, `_followTranscript` and
  `_flushWorkLog`) and the replay's own — are dropped; the Search topic's thread is cleared, so `_ensureSearchTopic` makes a
  new one. Once the new thread exists the old one is REDIRECTED (`_threadRedirects`, journaled `lane`): every item still queued
  moves there, every item queued later for the old thread too, the topic's own verbose mode carries over, and a silent line
  opens the new topic first — "♻️ This topic was made again: the old one was deleted in Telegram. Its conversation follows."
  No new topic within 15 minutes (the session went idle or closed), or a thread no session's topic: its items are given up,
  each callback hearing "message thread not found".

#### 21.50.5 The journal

- `<profile>\messaging\telegram\outbox\`: `outbox.jsonl` (the journal), `dead.jsonl` (the dead letters, never read back), `.lock`
  (no sharing, delete-on-close: a second writer is refused, a killed process leaves none). A start whose lock is held runs with
  the queue in memory only and says so in `hooks.log`.
- One sealed line per record: UTF-8 JSON, `"op"` first, a CRC-32 last (`SealOutboxRecord`), '\n' at its end; `hdr` (the token's
  hash and the owner's chat: a journal of another bot or owner is discarded, logged), `put` (the call, its order keys, `fb`,
  `mir`; the parameters last), `try`, `ok`, `retry`, `drop`, `lane`, `flood`.
- A put is written by ONE `WriteFile` under `_mtx`, in the same lock as the queue's change — in the OS cache before `_enqueue`
  returns (a kill loses nothing); its parameters are serialized before the lock. The flusher thread flushes within ~250 ms of
  an append through a handle of its own (a flush through the appending handle stalls the next append); the app's last-window
  close flushes at once (`NoteAppClosing`), `Stop` flushes and closes.
- Compacted (only the live items, their back-off, the redirects and the flood hold; temp file + rename) at every start and,
  between two items on the send thread, once it passes 16 MB (`_outboxCheckpointIfDue`; a failed one is tried again 10 minutes
  later). A torn last line and damaged lines are skipped and counted (`[msg] outbox: journal read (…)`).

#### 21.50.6 The census

The 10-minute traffic line ends with `outbox(queued=… journaled=… waiting=… held=… retries=… dead=… [oldest=…m] [holds=…
remade=…] [recovered=… resent=…] journal=…KB [journal-failures=…] [unreachable=…s])`: what waits, what backs off, which
threads are held, what died, and the journal.

#### 21.50.7 Checks

- m5 `TestMessagingOutbox` (tests_messaging_outbox.cpp): the encodings, the CRC, sealed lines, the fold over every record, the
  answer table, the classes, the back-off, the breaker, the lanes, the probe's state machine, the files on a scratch folder (the
  lock, compaction, a torn tail, dead letters, 4 threads appending at once). Run 2026-11-10: 12,705 checks, the 3 known
  TestTaskbarBadge failures only.
- `cl /Zs` with the app's own flags (the release worktree's recorded lines and PCH, a shadow of HEAD + this change): the 12
  units that include `Messaging.h` and the new `MessagingOutboxJournal.cpp` pass; two negative controls fail as they must.

**Check after the build** (the dev bot; `hooks.log`, the census, `outbox\`):
1. The start logs `[msg] outbox: journal read (…); nothing waited`; `outbox\outbox.jsonl` holds one `hdr` line and `.lock` exists.
2. Network off (or a firewall rule on api.telegram.org) during a turn: back-off lines, the breaker opens after 8 failures;
   network back: `answers again`, and the turn's reply lands in order under its prompt.
3. Quit the app (or swap it) while messages wait (network off): the next start says how many go now, and they land.
4. Delete a working session's topic in Telegram: one hold line, a probe 10 s later, `GONE` after the second; the topic comes
   back with its history and the ♻️ line, the card at its bottom; no card posted into the dead thread.
5. A cog Save that turns the bot off returns at once (no ~40 s freeze).

### 21.51 An old card stays where it is; a refused topic create waits (2026-11-11; NOT BUILT — the next build must purge: `Messaging.h`'s `MessagingService` gained members)

> The user's ask (2026-11-11, session 542b0776): two rows of the flakiness report — "Topic creation retried every second" (279
> `BOT_TOPIC_WRONG_HOME` in 7 minutes) and "Rename notices probably stay" (504 "can't be deleted for everyone") — "investigate
> these deeper and suggest a fix". Three rounds of questions; the answers are in §21.51.2.

#### 21.51.1 What the investigation found

- **The 508 "message can't be deleted for everyone" were not rename notices** (their own refusal line, "the “topic renamed”
  notices cannot be deleted…", never fired). They were the OLD CARD's delete when a card moved down: 486 in one morning — the
  whole-list re-sort of 2026-11-04 (§21.52) — and about 10 a day as quiet topics wake up. 533 of 571 cards in production were
  past 48 h on 2026-11-11.
- **Telegram limits BOTS, not users** (TDLib, `MessagesManager.cpp`): a bot's delete is refused once the message is 2 days old —
  in a private chat (`can_revoke_message`: `revoke_pm_time_limit` is 2 × 86400 s for a bot and unlimited for a user, so the
  USER can delete any message of the chat at any age) and in a supergroup too, admin or not (`can_delete_channel_message`:
  "bots can't delete messages older than 2 days"), so a group would not help. A bot's EDITS of its own messages have no limit
  (`can_edit_message`). An edit to "nothing" is refused ("Text must be non-empty"): TDLib strips spaces, U+2800, U+3000, the
  zero-width characters U+200B–U+200F, U+202E, the no-break space and the BOM first. `deleteForumTopic` removes a topic with
  every message at any age, but a topic is the session's whole history.
- **`BOT_TOPIC_WRONG_HOME` was Telegram's outage** ([tdlib/telegram-bot-api#944](https://github.com/tdlib/telegram-bot-api/issues/944):
  from 2026-11-09 ~15:03 UTC until Telegram's fix on 2026-11-10 ~10:40 UTC; closed "completed"). No bot could create a topic
  meanwhile. For this chat it lasted 7 minutes (17:38–17:45 local); the three topics made at 17:44–17:45 work. Every refused
  create could still leave a "topic … was created" notice that no bot can delete (#944: twindebank, branko993, rafalpronko;
  repo-pager #145's screenshot) — the user may find some in All from Nov 9, 17:38–17:45 (only the user can delete them).
- **The storm was ours:** a refused create was asked again at every 1.5 s tick, whatever the refusal — 279 calls on Nov 9
  (`BOT_TOPIC_WRONG_HOME`), 371 on Nov 3 (two hours of 502s from `createForumTopic` alone; every other call worked).
- **What the bots linked to #944 shipped**, all mitigations: pi-telegram-operator pauses failed creates 5 minutes and makes one
  at a time; hermes #1206 suppresses creates 15 minutes after `BOT_TOPIC_WRONG_HOME`; repo-pager #145 pauses 1 h doubling to
  4 h (kept a day, ended by the first topic that takes a message, also started by "a new topic that takes no message", never
  by a 5xx). repo-pager and hermes also put the message in the main view meanwhile — they would lose it otherwise; here a
  topic made late replays the history it missed (§21.9), so nothing is lost.
- **#944's probing notes:** `sendChatAction` with a dead thread id answers ok, and so does an `editForumTopic` that changes
  nothing; setting the topic's own name answers `TOPIC_ID_INVALID` for a dead topic.

#### 21.51.2 The user's decisions

- **Old cards:** "maybe we just leave the msg as it is and when user sends we generate new one. so naturally after 48h we
  simply accept that we cant delete and rely on new one. Since editting is working we should still allow the buttons on old
  messages" — and a tap on an old card does not refresh its text either ("Leave it as it is").
- **The ~480 old cards already in the topics** (their ids are in the state snapshots): left as they are.
- **While Telegram refuses topics:** the session waits for its topic; nothing goes into the main view.
- **The pause:** hermes' 15 minutes.

#### 21.51.3 What changed

- **An old card is not deleted** (`CardTooOldToDelete`: 48 h less a 10-minute margin for the clock and for a delete's wait in
  the outbox): `_refreshCard` skips the delete — no refused call — logs `[msg] <sid8> card moved down; the old one stays
  (posted 3d4h ago: Telegram lets a bot delete only within 48 h)` and posts the new card at the bottom as always. The old
  card's buttons keep working: `c:<verb>:<session id>` acts on the session's CURRENT state, ⚙️ Session flips that card's own
  keyboard in place (`_showCardPage` treats it as a copy), 🖼️ puts the picture on the current card.
- **A card's delete is keyed by its message** (`card-del:<sid>:<id>`): keyed by the session alone, a second re-post's delete
  replaced a first one that still waited in the outbox (a flood hold), and that older card was never deleted.
- **A refused create waits** (`_noteTopicCreateRefused`): `BOT_TOPIC_WRONG_HOME` (`TgResult::TopicHomeRefused`) PAUSES every
  create of the chat for 15 minutes (`kTopicCreatePauseMs`, `_pauseTopicCreates`) — the session topics, the 🔎 Search topic
  and a main-view `/newsession` thread, which then answers when the bot tries again instead of asking; then ONE create tries,
  and a refusal pauses again. A 429 is the flood logic's, as before. Anything else (a 5xx, no answer, a name Telegram rejects)
  delays that session alone: 15 s, 30 s, 1, 2, 5, then 10 minutes (`TopicCreateRetryDelayMs`, in memory). A create that works
  ends the pause and the session's delay (`_noteTopicCreateWorked`).
- **A topic the bot made that Telegram reports gone within 10 minutes** (`kFreshTopicGoneMs`, `_settleGoneThread`) starts the
  same pause (repo-pager's "a new topic that takes no message"): made again at once it would leave one more dead topic and
  notice each time round.
- **The pause survives a restart:** `topicCreatePauseUntilMs` and `topicCreatePausedSinceMs` in `state.json`, saved at once;
  a stamp more than one pause ahead reads as one pause from now (`_topicCreatesPaused`), and both keys are volatile for the
  older-writer repair (PERSISTENCE.md §17).
- **The cog's status line** says it: "Connected as @bot. Telegram refuses new topics since 17:38 (Bad Request:
  BOT_TOPIC_WRONG_HOME): sessions that need one wait; the next try at 17:53." — and "Connected as @bot." once creates work.
- **The 🔎 Search topic's probe** (§21.50.4) sets its own name and icon: an `editForumTopic` changing nothing answers ok for a
  dead topic (#944). A wizard's thread keeps the empty probe (its name is the user's); the release cap decides for it.
- **Logs:** `[msg] topic create failed for <sid8>: <Telegram's words> — every create of the chat waits until 17:53` or
  `— asked again in 15s (1 refused in a row)`, `[msg] topic creates PAUSED until 17:53 (…)`, `[msg] topic creates work again
  (refused since 17:38, 15m): …`, `[msg] a new thread for /newsession in the main view was not asked for: …`.
- **Replayed on the logs:** Nov 9 → 1 refused create (17:38; the 17:53 try works) instead of 279; Nov 3 → about 85 instead
  of 371.

#### 21.51.4 Checks

- m5 (tests_messaging.cpp): `CardTooOldToDelete`'s edges, `PlanCardDeleteBatches`, `TopicCreateRetryDelayMs`,
  `TopicHomeRefused`, the state's new keys (round trip, an older file, a negative stamp). Isolated run on HEAD f03433c9d + this
  change: 12,722 checks, the 3 known TestTaskbarBadge failures only; a planted failure among the new checks was reported.
- `cl /Zs` with the app's own flags (the release worktree's recorded lines and PCH, a shadow of HEAD + this change): the 12
  units that include `Messaging.h`, `MessagingModels.h` or `TelegramApi.h` pass; two negative controls fail as they must.

**Check after the build** (the dev bot; `hooks.log`, `messaging.log`):
1. A topic quiet for 2+ days gets a turn: `card moved down; the old one stays` and no new "can't be deleted for everyone" in
   `messaging.log`; ⚙️ Session on the old card flips its own keyboard; Restart on it acts on the session.
2. `state.json` holds `topicCreatePauseUntilMs: 0` and `resortWholeList: false` after the first save.

### 21.52 The re-sort puts the top 24 in order with the fewest calls (2026-11-11; NOT BUILT — the same build as §21.51)

> The user's pick (2026-11-11): "4 · Top 24 always — BUT IT MUST USE LEAST API OPERATIONS POSSIBLE", then "This design" (the
> fewest re-posts for the top 24, no delete Telegram would refuse, the re-sort's deletes in one call).

#### 21.52.1 What the investigation found

- `PlanTopicResort` can only move a topic UP (a re-post; Telegram has no call that moves one down), so ONE idle topic lifted
  near the top makes the fix "re-post every topic ranked above it". On 2026-11-11 seven idle topics (ranks 63–121) sat at
  positions 18–24 since the Nov 10 07:06 swap, and the plan was 554 of 572.
- The drift re-sort (capped at 24) re-posted no card in 20 runs since Oct 17: 9 times it found 433–554 needed and skipped.
  Only the uncapped post-replay re-sorts ran — 501 on Nov 4, after a replay that posted NOTHING (the start guessed "a
  recreation" from "some topic's replay is pending"), and 489 on Nov 6 — and the order broke again within hours.
- The top was mostly right: the top 10 all correct, 17 of the top 24. Deletes are 1–9% of all calls on a normal day.

#### 21.52.2 What changed

- **The top 24 only** (`PlanTopicResortTop`, `kResortTopTopics`): every re-sort except a recreation's re-posts the shortest
  run of the MOST RECENT order that puts the list's first 24 right — never more than 24, never skipped. Today's lift: 24.
- **The whole list only after a recreation:** `MessagingState::resortWholeList`, persisted, set by `_recreateTopics` (and a
  resumed recreation), cleared when that re-sort is planned. The start reads it instead of guessing.
- **One delete for the whole re-sort** (`_flushResortDeletes`, `PlanCardDeleteBatches`): the cards a re-sort replaces wait in
  `_resortReplaced` (under `_mtx`: a tap's refresh can carry a re-sort's re-post) and go in one `deleteMessages` per up to 100,
  once the re-sort's last re-post went out (or 5 minutes after the first replaced card). A card past 48 h stays out of it — one
  id Telegram refuses fails the whole call — and stays where it is (§21.51). A re-post is one call now, so the re-sort releases
  one per tick while the call window has room for one. Today's lift: 24 posts + 1 delete = 25 calls instead of 48. Until the
  batch goes (about two minutes), a re-posted topic shows its old card above the new one.
- **Logs:** `[msg] re-sort (the top 24 drifted): N of M card(s) to re-post …`, `[msg] re-sort of the whole list after the
  recreation's history replay: …`, `[msg] re-sort: N replaced card(s) go in K deleteMessages call(s)[; L older than a bot may
  delete stay where they are]`. The old `[msg] re-sort skipped: …` line is gone.

#### 21.52.3 Open

- **What lifts idle topics at a restart** is not found: each of the seven topics' `lastPostedMs` fell to the second on its
  session's restored "Waiting for you" (the `[Unknown] … state=2` lines after the swap), but no log line names the post.
  Finding and stopping it would make a restart need no re-sort at all.

#### 21.52.4 Checks

- m5: `PlanTopicResortTop` — in order, a lifted block inside the top and below it, one topic lifted to the very top against
  the whole-list plan, a swap at the top, a k past the list's size (= `PlanTopicResort`), a missing and an unknown topic, k = 0,
  and production's shape (24 / 0 / 33 of 40). The run and the `/Zs` checks are §21.51.4's.

**Check after the build:** after a swap that lifts idle topics into the top 24, one `[msg] re-sort (the top 24 drifted)`
line with at most 24 re-posts, then `[msg] re-sort: … go in 1 deleteMessages call(s)`; no `can't be deleted for everyone` in
`messaging.log`.

### 21.53 A renamed topic keeps its old name in the Telegram apps: Telegram's change, not ours (2026-11-14; investigation, nothing built)

> The user's report (2026-11-14, session 19e6d9eb): "it appears that we are unable to rename topics … I create a tab and send
> a message, or even before I send a message I rename the tab, that name does not sync with the topic name … I have many
> topics that the title in the messages is different from the topic name."

#### 21.53.1 What the investigation found

- **The bot renames every topic, and Telegram takes the name.** Production on 2026-11-14: the 626 topic records hold exactly
  their sessions' titles (`state.json` against `sessions.json`: 0 differ). `hooks.log` holds 3,765 `[msg] topic renamed`
  lines (written only for an `ok` answer) and 36 `topic rename failed` (15 × 429 from an older build, 21 × `Bad Gateway`).
  Every tab rename of a session that had a topic (`[nav] rename <sid8> -> "…" (tab strip)`) was followed by a topic rename
  carrying the new title — 258 of them, the newest 0.1 s after the tab's (`10s pause prompt`, 06:12:12.807 → 06:12:12.911) —
  and 286 more came before the session's topic existed and went into its create; none was missed. For the 561 topics whose
  last name the log shows, that name is the record's title.
- **Telegram no longer tells the apps** ([tdlib/telegram-bot-api#915](https://github.com/tdlib/telegram-bot-api/issues/915),
  opened 2026-11-01, open): in a PRIVATE chat with a bot, `editForumTopic` answers `{"ok":true,"result":true}` and the server
  stores the new name and icon (`messages.getForumTopics` / `getForumTopicsByID` read them back), but it makes no
  `messageActionTopicEdit` service message and sends no update — for the bot's edits and for the user's own rename from their
  account (aspalagin's MTProto timeline of 2026-11-04: the topic's history holds only the creation's service message). A
  supergroup forum's edit still makes one. Telegram's levlam on #915: "This will be fixed after updates of user apps. There
  is no way to fix this from the bot's side."
- **The apps keep the name a topic was CREATED with.** Telegram for Android (13.1.1, read from its source by aspalagin): a
  known topic takes a new title only from that service message (`MessagesStorage` → `TopicsController.updateTopicInUi`); a
  reload from the server (`TopicsController.processTopics`) merges only `closed` into a known topic and ignores `title` and
  `icon_emoji_id`; topics live in the app's local database, so a restart shows the old name again. Only Settings → Data and
  Storage → Storage Usage → **Clear Local Database**, a logout or a reinstall reads them anew. #915 reports existing iOS clients
  stale too ("fully closing and reopening the existing clients did not help"); Telegram Desktop re-reads a title when a topic
  is opened or the list reloads (its source, not tried); a newly signed-in Telegram Web K shows the new names.
- **When it changed:** on 2026-10-17 dev's bot got a `forum_topic_edited` notice back for every rename and deleted it
  (`editForumTopic=42 deleteMessage=42`, §21.11.3); #915's reporters date the change to about 2026-10-29 – 10-31.
- **What it means for Agentmaster, in an existing app:**
  1. A topic shows the name it was created with: a renamed tab's topic keeps its old title. The card, the change line
     ("… changed the title to …", §21.13) and every title mention are MESSAGES, which the apps do update — hence "the title in
     the messages is different from the topic name".
  2. The state icons (§21.22) show the state the topic was made in; every state change still costs an `editForumTopic`.
  3. The bot never hears a rename the user makes in Telegram: `_onUserTopicRenamed` (§21.17) and `_onNewThreadRenamed`
     (§21.25) logged none in either profile's `hooks.log`.
  4. The notice deletes of §21.11.3 find nothing to delete.
- **Ours, beside it:** `_renameTopic` records a rename that Telegram refused with a 5xx as done (the 21 `Bad Gateway`, one
  morning in early November): the plan then reads the title as shown, and the server keeps the old name until the topic's
  next rename, which sends the whole name again (a state change does; every one of the 561 topics above had one).

#### 21.53.2 Open decisions (the user's)

- **The topics already on the phone:** Clear Local Database once — the server holds every current name (the user's action;
  nothing to build).
- **A rename from now on**, until Telegram's apps are fixed: only a CREATE's name reaches an existing app, so the one bot-side
  way is to make the topic again under the new name (delete + create + the history replay — what `/recreate` in a topic does,
  `_recreateOneTopic`). Making a topic again deletes its messages, the ones the user typed in it too; the replay posts the
  conversation again from the transcript (§21.9), on the chat's budget, and the topic lands on top of the list. The choices:
  (a) nothing automatic — the change line tells the rename and `/recreate` (or a 🔁 button on the change line) makes the topic
  again; (b) automatic for a YOUNG topic (renamed within its first N minutes, where the replay is short — the user's "create a
  tab, send a message, rename it" case), (a) for the others; (c) automatic for every title change.
- **The 5xx refusal:** not recorded; made again after a back-off, as a refused create is (§21.51.3).

#### 21.53.3 The stress test on the owner's phone: renames DO show on Telegram for Android 13.2.x (2026-11-14, the same day)

> The user's pick was "Remake on every rename", with the condition "Can't we rename a topic? if no, we go with remake but fully
> stress out if we can or not rename topics" — then "Use K:/source/*android* … use any app yourself with wireless adb".

- **The phone's app was the cause.** Over wireless ADB (`K:\source\android-phone`'s `Connect-Phone.ps1` + `Assert-AndroidTarget`;
  only Telegram's package entries read, the list filtered on the phone): Telegram for Android **12.10.6** (Play, last updated
  2026-10-07). Telegram changed the client in **13.2.1** (2026-11-07, DrKLO/Telegram `7be672ead2`): `TopicsController.processTopics`
  now merges a KNOWN topic's `title`, `icon_emoji_id`, `icon_color`, `hidden` and `pinned` from every server load
  (`!fromCache`) and stores them (`updateTopicData`); 13.2.0's file has no such merge, 13.1.1 merged `closed` only. A bot chat's
  topic tabs (`TopicsTabsView`, `isBotForumWithEditableTopics`) load from the server when the chat opens
  (`LOAD_TYPE_HASH_CHECK`) and as the list pages in.
- **The owner updated the phone to 13.2.2 and unlocked it (never unlocked from here); the test, driven over ADB** (`uiautomator
  dump /dev/tty` straight into memory, only labels equal to an allowlist printed, the bot's chat opened by its t.me link):
  1. After the update the stale topics already read their CURRENT names: "plotting fix for options", "predictive pattern",
     "ask question tool" (created as "strategy calls (fork)", "options", "Agentmaster").
  2. The rigorous case — a topic the phone already KNOWS: the production bot made a throwaway topic "🧪 rename test A"; the
     phone listed it as A. The bot renamed it "🧪 rename test B" (`editForumTopic` ok); **6 s later the phone showed B, live,
     without reopening the chat.**
  3. With the chat closed (Back), renamed to "🧪 rename test A" again; on reopening, the phone showed A.
  4. The topic was deleted; it left the phone's list.
- **How the live update arrives:** not as a service message the BOT sees — in the 10-minute census that holds those renames
  the bot made no `deleteMessage`, so no `forum_topic_edited` reached getUpdates. The server now pushes the edit to the user's
  apps only (the update a 13.2.x client applies), as #915 asked.
- **What does not help as a check:** an `editForumTopic` that sets a private topic's name and icon to what they already are
  answers plain `ok` — `TOPIC_NOT_MODIFIED` never came back in either bot's log (`hooks.log`, `messaging.log`: 0), so a "probe
  with the same name" proves nothing about the server's name there (it was tried on 6 renamed topics: 6 × ok; harmless — it
  pushes nothing to an old app and only repeats the name a new one shows).
- **The topic LINK still does not open a topic on Android 13.2.2:** `LaunchActivity` gives a user peer `user_id` + `message_id`
  only (the thread is read and dropped), and on the phone `https://t.me/<bot>/<thread>?topic=<thread>` left the chat in "All"
  (the header read the bot's name, with the directory pinned under it). Telegram's own docs now say that link "opens the topic
  only for the user": true for Desktop, not for Android.

**Decided (the user's condition):** topics CAN be renamed — no remake on rename; the bot's renames stay as they are, and any app
from Telegram for Android 13.2.1 on shows them (live while the chat is open, else at the next server load). An older app needs an
update (or Clear Local Database). The title of every message (§21.54) names the session either way. The 5xx refusal of
§21.53.2 stays open.

### 21.54 Every message in a topic names its session: the title row and its ⤴ lift (2026-11-14; NOT BUILT — the next build must purge: `Messaging.h`'s `MessagingService` gained members)

> The user's request (2026-11-14, session 19e6d9eb): "every message belongs to a topic and has a title, and we send such a title
> in the bottom pinned messages for example. I want the title to be in all messages at the first line, or at the second line if
> there's info like in the bottom pinned one, and this way we'll always have a jump icon that people can click and go to the
> topic." The picks (AskUserHtmlQuestion, rendered mockups): placement **"After a header"**; look **"Chip alone"**, with "is chip
> clickable like we planned with lift? if no then add lift" — the chip is a link, which Android cannot follow into a topic, so
> the **⤴ lift** joins it.

#### 21.54.1 What Telegram allows (measured 2026-11-14)

- **A rich MARKDOWN message keeps inline buttons.** The dev bot, a throwaway topic (deleted after): `sendRichMessage` with
  `markdown` = `<tg-button type="url" style="primary" url="…">🟦 title</tg-button> <tg-button type="callback_data"
  data="d:front:N">⤴</tg-button>` + a blank line + Markdown came back with its first block a `paragraph` of two `button` parts
  (the URL, its style and the callback data intact); the same after a header line ("📋 **Plan ready …**  \n" + the buttons): one
  paragraph — header, line break, the buttons. The docs: rich Markdown "can contain arbitrary HTML".
- **`sendRichMessage` takes every keyboard** (inline, reply keyboard, ForceReply), so a message with a ForceReply can go rich.
- **A caption has no rich form:** HTML parse mode only.
- **Android cannot follow a topic link** (§21.53.3), so the chip alone is no way in there; the lift is (§21.16.7's dot).

#### 21.54.2 The row, the lift, the card

- **One row for the whole topic:** `TopicTitleRow(title, sessionId, square, thread)` — the Plain title token naming the topic
  (the record's title on one line, cut at 120; the short id when blank), WITH the lift. Rich: the URL chip in the tab's color
  family, a space, ⤴. Classic: `🟦 <a href="…">title</a>` (classic HTML has no in-text button: no lift). `UserLineTitleRow` (the
  "👤 You" lines, their status edits, the replay's user lines) is now this same row, so those lines gained the ⤴ too.
- **The lift on the token:** `TgTitleToken(…, lift = true)` writes the form letter upper-cased (`P`, `B`) — only for a Plain or
  Bold token that names its topic, so every token without it is byte for byte as before. `TgParseTitleToken` reads it
  (`bool& lift`; an overload without it serves the classic render). The CLASSIC render ignores it. The RICH render appends
  `TgTopicLiftButtonHtml(thread)` after the chip: `<tg-button type="callback_data" data="d:front:<thread>">⤴</tg-button>`, the
  directory dot's own data (`kTgTopicLiftCallbackPrefix`; `MessagingDirectory.h` has a `static_assert` that it equals
  `kDirectoryFrontCallbackPrefix`). A tap is the dot's tap: `_bringTopicToFront` re-posts the topic's sticky card (two calls;
  a second tap within 10 s queues nothing), so the topic is first in the thread list on every app — on Android one more tap
  (the first thread tab) opens it. The toast is the dot's ("↑ “title” goes first in the thread list").
- **The sticky card's title line** ("📌 title", line 2 under the state) is lifted too. Its hash is taken over the classic render
  (`Messaging.cpp`, `_refreshCard`), which the lift does not change, so NO card is edited because of it: a card shows the ⤴
  from its next edit or re-post on, in the ordinary traffic (no form flag, no slow upgrade).

#### 21.54.3 Where the row goes

| Message | Row | Who places it |
|---|---|---|
| Claude's replies and remarks (Markdown) | line 1 | `_sendRich`: EVERY part gets the row as its first paragraph (inline rich HTML, `TgTitleRowRichInline`, added AFTER `TgPrepareRichMarkdown`, which would escape it); the part's HTML fallback gets the token, rendered classic |
| the work log (verbose) | line 1 | `_flushWorkLog`, in the post AND every edit |
| replies to commands, the voice echo, a show-only question, an interrupt, a "write your answer" prompt, any other post | line 1 | `_sendText` (central: `WithTopicTitleRow`) |
| a file, a picture | caption line 1 | `_sendDocument` / `_sendPhoto`: `TitledCaptionHtml` — the classic row, the caption escaped below, cut so both stay within 1,000 characters, `parse_mode` HTML |
| 📋 Plan ready for approval | line 2 | `_applyItems`: the token after the header (HTML), the row MARKER after it (Markdown), rendered by `_sendRich` |
| ⚠ API error | line 2 | `_applyItems`: the token after the header |
| — a new conversation in this tab — | line 2 | `_rekeyTopic`, named after the NEW conversation |
| ♻️ This topic was made again | line 2 | `_settleGoneThread`, classic (it goes the HTML way); from the new record |
| ❓ the question card, 📁 the /add-dir card | line 2 | their post and BOTH edit paths, as the CLASSIC render after the header, `_sendText(…, addTitleRow = false)`: these cards are edited classic (`_classicEditItem` + `beforeSend`), so they stay classic — the linked title, no chip, no ⤴ |
| the replay's day line; a conversation-only plan, interrupt or API error | line 2 | `RenderHistory` (`emitHeaderLed`: the token in `html`, the marker in `markdown`) |
| every other replay post | line 1 | the sender, like the live ones |
| the sticky card, the "👤 You" lines | line 2, as before, now with ⤴ | `BuildCardText`, `UserLineTitleRow` |
| the change line, a reply that names the session ("⏸ You interrupted 🟦 tab") | none added | it names its topic already (`TextNamesTopic`) |
| the main view, 🔎 Search, a wizard's thread, a message sent AS the user | none | no session owns the thread / the user's own words |

- **Placement rule** (`WithTopicTitleRow`): a row MARKER (`kTgTitleRowMarker`, U+E004 — a Markdown builder writes it where a
  header-led message wants its row, `MarkdownTitleRowAfterHeader`) takes the row in its place, or goes with its line when the
  thread has no session; a text that already names its topic keeps as it is; a blank text, an empty row or the main view: no
  change; else `row + "\n" + text`. Every renderer drops a stray marker (`TgIsTitleTokenMarker`), so it never reaches Telegram.
- **Every chunk:** a long HTML message goes as several messages; each one after the first gets the classic row too
  (`_htmlItems`' `chunkRow`; the chunks are cut that much shorter). The rich fallbacks and a recovered outbox item pass it.
- **Edits add no row** (an edit knows no thread): every edited message's builder writes it into the post and the edits (the work
  log, the "👤 You" status edits, the card, the question and /add-dir cards) — the title of NOW, so an edit after a rename shows
  the new one. Messages already sent keep the title they were sent with (editing them would cost the chat's whole budget).
- **Every topic message is now TITLED:** it goes as a rich message (chips, ⤴) while rich messages are on, and as HTML with the
  linked title otherwise — the work log and the command replies included, which went as plain HTML before.
- **The thread → row map:** `_refreshTitleRows()` copies thread → {session, the record's title, its name's square} from the
  topic records once per tick (right after the topic sync and the name tick, before the mirror, the cards and the replay post
  anything) and once before the first tick, into `_titleRows` behind `_titleRowsMtx` — a LEAF lock like `_linkBotMtx`, because
  some callers of `_sendText` hold `_mtx`. `_titleRowToken(thread)` / `_titleRowClassic(thread)` read it from any thread. A
  title renamed in this tick names the messages from the next tick on.
- **Logs:** `_bringTopicToFront`'s line now reads `[msg] <sid8> put first in the thread list (a directory dot or a ⤴ lift)` (the
  callback data cannot tell the two apart).

#### 21.54.4 What it costs

- No call of its own: the row rides each message. A ⤴ tap costs what a dot tap costs (the card's re-post, two calls).
- The rich converter runs on every topic message now (it did on the titled ones before): string work per message, no I/O.

#### 21.54.5 Tests and checks

- m5 (`TestMessagingTitleRows`, `tests_messaging_titlerows.cpp`, new): the token's lift (the letter, the parse, the classic render
  unchanged with and without the username, the rich chip + ⤴, the copy chip + ⤴ before the username is known, both outside the
  bold around them, the inline row, the dot's data read back), the row marker dropped everywhere, `TopicTitleRow`,
  `TextNamesTopic`, `WithTopicTitleRow` (line 1, a marker's place, a second marker, no row, a blank text), line 2 under a header,
  the Markdown pair through the real `TgPrepareRichMarkdown` (the header's hard break, the buttons never escaped), the work
  log's and a reply's renders, a caption (escaped, 1,000 characters exactly, no half surrogate pair), the card (the lift in the
  rich form only, the hashed render and its hash unchanged, no lift without a topic) and `RenderHistory` (the day line and the
  conversation-only plan / interrupt / API error with the row on line 2, a question and a reply without one, a verbose pack
  without one, and no row asked = no token and no marker anywhere). `TestMessagingNewThread`'s two token checks now expect the
  lifted row.
- **Run before the commit (2026-11-14, nothing built):** the isolated m5 harness (the engine folder copied to Q:, its own
  profile) counts 13,060 checks with the 3 known `TestTaskbarBadge` failures only. The harness compiles at /W3 without /WX, so
  the 13 units that reach a changed header (`Messaging*.cpp`, `Engine.cpp`, `HooksBridge.cpp`, `MessagingSearchBridge.cpp`,
  `AgentManagerContent.Settings.cpp`, `TerminalPage.AgentEngine.cpp`, `TerminalPage.AgentMessaging.cpp`; no CLI unit) passed a
  `cl /Zs` with TerminalAppLib's own recorded Release line (/W3 /WX + the `/we` list) over a shadow of HEAD + this change, and
  three negative controls failed as they must (a probe on the new `kTgTitleRowMarker` → C2338 in an engine unit and in a PCH
  unit; a forced-include unused parameter + local → C4100 + C4189).
- **Check after the build** (the dev bot, then production): a reply, a remark and a work log (verbose) open with the chip and ⤴;
  a plan and an API error show their header, then the row; a question card and an /add-dir card show the linked title under
  their header and keep it through their edits; a /transcript file and a 🖼️ picture carry the row in their caption; a reply
  longer than 4,096 characters as HTML (rich off) repeats the row on each part; the ⤴ on Android puts the topic first; the chip
  on Desktop opens the topic; a card shows ⤴ after its next edit; the census shows no burst of card edits after the build.

### 21.55 The card's picture after a turn's end, an error and an approval request (2026-11-14; NOT BUILT — the next build must purge: `Messaging.h`'s `CardState` and `MessagingService` gained members)

> The user's request (2026-11-14): "So the bottom pinned messages now use pictures only when we click on the button, but I want
> the bottom pinned messages to have a picture when the turn finishes. [...] there's only one pinned message so there's only one
> image so we refresh it, and it happens on every individual session once a turn is done or there's an error or if there is an
> approval required in any of those status changes, we should bring a picture. Otherwise we just keep it added."

#### 21.55.1 What production says (measured before the change)

- **The edges are rare.** Production's `hooks.log`, 21.6 days of messaging (3,107 ten-minute census windows): the mirror saw 1,631
  changes out of Running (`[msg] <sid8> running -> …`) — 1,247 to Waiting for you, 29 to Idle, 303 to Needs approval, 52 to Error.
  Per 10 minutes: mean 0.52, p99 4, max 17; per minute at most 6 (one minute), 4 (one), 3 (six). The 6-hour flood hold of
  2026-11-09 came after 43–128 uploads per 10 minutes (§21.49.1): these edges are about a tenth of that at their busiest.
- **A restart re-asserts states.** The same log has 101 `idle -> error` and 13 `idle -> needs-approval` changes: the scanner putting
  a state back on a session that read Idle at the start (§21.6's once-per-episode note), in bursts after each start — not a moment
  the user asked to see.
- **Claude Code draws a turn's end late.** It ends a turn, and draws its idle prompt, only once its Stop hooks exited, while the
  hook's line reaches the engine as the hook runs — the reason §21.42's settle look (2026-11-01) waited 3 s.

#### 21.55.2 The decision (the user's, 2026-11-14)

- **The edges:** the user's three — a turn's end, an error, an approval request. Every other change keeps the card's picture
  ("Otherwise we just keep it added").
- **"Ring with the picture"** (asked with two mockups): a card that RINGS for its state — a Needs approval, an Error the topic was
  not told about (§21.6) — waits for the picture, at most 6 s after the change, so opening the notification shows the state's own
  screen, and one call goes instead of two. The other mockup rang at once with the previous picture and swapped the new one in ~3 s
  later.
- **The 🖼️ tap stays** as §21.49 made it: a picture at any moment.

#### 21.55.3 How it works

- **The edges** (`CardPictureEdgeFor`, `MessagingCardPicture.h`): out of a turn's work — Running, or its dialog (Needs approval:
  a denied or interrupted dialog ends the turn) — into Waiting for you or Idle (a turn's end), Error, or (from Running) Needs
  approval: 7 of the 36 changes. Never from Idle, Waiting for you, Error or Done (a restart's restore, a decay, a resumed old
  question), and never into Running or Done (an exit was not asked for).
- **The trigger** (`_noteCardPictureEdge`, called by `_onStateEdge` in the tick's per-topic pass, before the edge's own card
  refresh): the card owes a picture, due 3 s later (`kCardPictureSettleMs`), when pictures go at all (the cog's switch, rich cards,
  a window that reads screens: `_cardPicturesWanted`) and the tab shows a screen (its claude started, or an adopted claude).
  `_onStateEdge` reports no edge at a session's first look in a run, so a start makes no burst. Every other edge clears what the
  card owed.
- **The read** (`_startDueEdgePictures` at the top of every send-loop pass, at least every 0.5 s — the tick's 1.5 s would eat a
  third of the ring's wait; `_readEdgePicture`):
  - one due picture per pass, when the chat-wide gap since the last edge's read has passed (10 s, `kCardPictureEdgeGapMs`) and
    Telegram holds no flood pause (`CardEdgePictureMayStart`); a card whose ring waits goes first, then the one due longest;
  - never on a card a 🖼️ tap's work runs on (the tap's picture is the newer screen);
  - just before it reads, the session must still show the edge's state (`CardPictureEdgeStillHolds`: a turn's end while it rests,
    an Error or a Needs approval while it lasts), else nothing is read — an approval answered at the PC within the 3 s, a new
    turn, an error the automatic restart healed;
  - the read is a tap's (`_withCardPicture`): the hosting window reads the screen once, a changed screen is drawn on the worker,
    an unchanged one reuses the card's photo by `file_id`; a blank screen (a starting claude) or none brings no picture;
  - an owed picture whose read cannot start within a minute of its moment is dropped (`kCardPictureEdgeMaxWaitMs`).
- **Delivery** (`_refreshCard`): the picture becomes the card's waiting picture (`CardState::tapPicture`, marked
  `tapPictureFromEdge`), carried by the card's next post or edit like a tap's:
  - **the ring** is held while the edge's picture is on its way (`CardRingWaitsForPicture`; `CardState::ringWaitsUntilTickMs`, 6 s
    after the change, `kCardRingWaitMs`). Nothing goes meanwhile — neither the ring nor the state's edit, which the ring carries.
    The picture's arrival runs the tick at once; a read that brings none, a picture not taken, the session's next change or the
    wait's end lets the ring go; a change into Running before it went DROPS the ring (the state it rang for is gone);
  - **a turn's end**: the card sits above the turn's reply and moves below it 6 s after the topic went quiet (§21.5's sticky lag);
    the drawn picture waits for that re-post (`CardEdgePictureWaitsForRepost`, at most 15 s, `kCardEdgePictureRepostWaitMs`)
    instead of an edit of its own; a text change meanwhile carries it anyway;
  - **otherwise** a picture-only edit at the cards' own priority (`SendPriority::CardEdit`; a tap's goes at an answer's).
- **With a tap** (§21.49): a 🖼️ tap while an edge's picture is owed takes its place (the edge's read would take the same screen a
  few seconds later), and a ring that waits for it waits for the tap's; a tap while an edge's read runs is told the screen is being
  taken (`Busy`). A failed delivery of an edge's picture is a log line, never a toast.
- **Nothing is persisted**: the owed picture, the ring's wait and the gap live in memory.

#### 21.55.4 What it costs

- Per edge: one screen read (0.3–0.6 ms on the hosting window's UI thread), one drawing on the worker (~90–185 ms) and one upload
  (~0.1–0.6 MB). The upload rides the card's ring or its re-post below the newest message (the turn's reply, a ❓ question card, an
  ⚠ error), so those edges add no call; an edge after which no message lands below the card (a turn interrupted with nothing more
  to say, a card that already moved below the reply before the Stop hooks ended) adds one picture-only edit. At production's
  measured rates: ~0.5 pictures per 10 minutes on average, 17 at the busiest, at most 6 a minute — and never more than one read per
  10 s.
- The census: `pictures(edge=N … drawn=N … edge-dropped=N edge-expired=N ring-with=N ring-late=N …)`.

#### 21.55.5 Logs

`[msg] <sid8> card picture after a turn's end owed: the screen is read in 3 s[; the card's ring waits for it (6 s at most)]` ·
`… after a turn's end: reading the screen (<state>)` · `… : drawn (the card's next post or edit carries it)` / `… : the screen is
the card's photo (reused, no upload)` / `… : none (blank | noscreen | stale); the card keeps its picture` · `… not taken: the
session went on (<state>) | the session is closed | its tab is parked | the cards' pictures are off or stopped | the topic has no
card | a tap is taking the screen | no read could start within 60 s …` · `[msg] <sid8> card rings without its new picture (not
ready within 6 s …)` · `[msg] <sid8> card ring dropped: the session runs again before its picture came (…)` · `[msg] <sid8> card
picture of a state change was not delivered (…)` · the late read's `card picture after … not ready within 30 s`. The other edges
read `after an error`, `after an approval request`.

#### 21.55.6 The code, the tests, what was checked

- **Code.** `MessagingCardPicture.h` (`CardPictureEdge`, `CardPictureEdgeFor`, `CardPictureEdgeStillHolds`, `CardPictureEdgeWord`,
  `CardPictureEdgePhrase`, the bounds `kCardPictureSettleMs` / `kCardRingWaitMs` / `kCardPictureEdgeGapMs` /
  `kCardPictureEdgeMaxWaitMs` / `kCardEdgePictureRepostWaitMs`, `CardEdgePictureMayStart`, `CardEdgePictureExpired`,
  `CardRingWaitsForPicture`, `CardEdgePictureWaitsForRepost`); `Messaging.h` / `Messaging.cpp` (`CardState`'s edge fields,
  `_noteCardPictureEdge`, `_startDueEdgePictures`, `_readEdgePicture`, `_refreshCard`'s ring hold, re-post wait and priority,
  `_settleTapPicture`'s edge words, `_withCardPicture`'s `what`, `_cardPictureFromTap` taking an owed edge's place, the send loop's
  call, the census); the topic's `/help` line (`Messaging.Inbound.cpp`); the cog's tooltip (`AgentManagerContent.Settings.cpp`);
  SETTINGS.md.
- **Tests** (`TestMessagingCard`, section 1d): the whole edge table (36 changes, 7 take a picture, every one out of a turn's work),
  a restart's restore and a decay take none, the state-still-holds rule, the words and phrases, the bounds' order, the start rule
  (settle, gap, flood pause), the expiry, the ring's wait, the re-post wait.
- **Checked** (2026-11-14, HEAD 8624c00ad + this change, nothing built): the isolated m5 suite — 13,086 checks, only the 3 known
  `TestTaskbarBadge` failures; `cl /Zs` with TerminalAppLib's recorded Release line (/W3 /WX + the `/we` list) over a shadow of HEAD
  + this change, on the 11 units that reach `MessagingCardPicture.h` or `Messaging.h` (the seven `Messaging*.cpp`, `Engine.cpp`,
  `MessagingSearchBridge.cpp`, `AgentManagerContent.Settings.cpp`, `TerminalPage.AgentEngine.cpp`; the CLI compiles none): all
  pass; three negative controls fail as they must (a probe on the new `kCardRingWaitMs` → C2338 in an engine unit and in a PCH
  unit; a forced-include unused parameter and unused local → C4100 + C4189). Nothing tried live.

**Check after the build** (the dev bot; `hooks.log` and the census):
1. A turn ends: the reply arrives, and ~6 s later the card moves below it showing the screen at the turn's end (captioned ~3 s after
   the reply); hooks.log shows `card picture after a turn's end: drawn`, then the re-post — no picture-only edit of its own.
2. A permission prompt: the card rings ~3–4 s after the prompt, WITH the dialog's screen (`ring-with` in the census).
3. Approve at the PC within ~2 s: no ring at all (`card ring dropped`), no picture.
4. An error: the card shows the error's screen (and rings with it when no ⚠ message told the topic).
5. A running turn: the card's picture does not change by itself; 🖼️ still takes one at once.
6. 🖼️ during the 3 s after a turn's end: one read (the tap's), not two.
7. Restart Agentmaster: no burst of pictures — no `card picture after` line for a restored session until its first real edge.
8. The cog's switch off: no `owed` lines; on again: the next turn's end brings a picture.
9. Several sessions ending within seconds: their reads go 10 s apart (the `reading the screen` stamps), and each picture lands.

### 21.56 /btw — a side question about a session, answered in its topic while it works (2026-11-15; NOT BUILT — the next build must purge: `Messaging.h`'s `MessagingService` gained members)

> The user's request (2026-11-15): "I need us to support /btw. Usually /btw and then there's a question, and in essence it
> begins a sort of a fork that runs in the background and, bottom line, it yields an answer without any tools [...] /btw can
> run while your session is running [...] it's enough to send a message with a /btw or just "by the way" at the beginning
> [...] it should begin as it should be quoting the /btw question that I sent. The user can also /clear btw, /btw clear [...]
> clearing the /btw conversation [...] it's very important when you do /btw it's probably going to write it somewhere to a
> file, so look for a file [...] because it has some persistence I think."

#### 21.56.1 What Claude Code's /btw is (2.1.322, read from its bundle and measured on this PC)

- **An immediate local command** (it runs while a turn runs; its runner is `Rhn` in the bundle). It sends ONE side request:
  the main thread's LAST request again (`cacheSafeParams`: its system prompt, tools, model and messages), then this
  session's earlier btw exchanges as user / assistant message pairs, then one user message: a fixed `<system-reminder>`
  ("This is a side question from the user. You must answer this question directly in a single response. [...] You have NO
  tools available [...]") and the question. Every tool is denied (`canUseTool`), `maxTurns: 1`, its own tail is never
  cached (`skipCacheWrite`) and nothing is written to the transcript (`skipTranscript`). Because the request repeats the
  main thread's, the API serves the whole conversation from the prompt cache.
- **Its persistence: none on disk.** The exchanges (the "btw thread") live in the running claude's memory,
  `session.btwHistory`, the last 20. The CLI writes no file for them; `~/.claude/history.jsonl` records the typed
  `/btw …` line the way it records every typed prompt, and the VS Code extension keeps its own copy. A restart forgets
  the thread. So Agentmaster keeps Telegram's thread itself (§21.56.4).
- **Two ways in from outside the TUI**, both Claude Code's own:
  - the SDK's stream-json **`side_question` control request** `{question, history: [{question, response,
    fallback_notice?}]}` — the same runner, the history turned into the same message pairs (its deadline: 660 s);
  - the mod API's **`$.model.fork({prompt, effort?})`** — the same snapshot (the main thread's last request) plus one user
    message, tools denied, its tail not cached, nothing in the transcript (`maxTurns` 2). It answers `nothing-to-fork`
    until that claude has finished a request of its own (a resumed tab not yet prompted), and it takes ONE prompt, so the
    earlier exchanges are folded into it instead of sent as message pairs. A mod cannot read the PC panel's own btw thread.

#### 21.56.2 The cache, measured (the user's "confirm it forks cache hit so we dont waste tokens")

| Way | Conversation | Read from the cache | Written | Time |
|---|---|---|---|---|
| In the session: `$.model.fork` through a probe mod | 548k tokens (a live session) | **548,147** | 899 | 8.3 s |
| Headless: `claude -p --resume --fork-session` + `side_question` | 335k tokens (a live session, mid-turn) | **334,769** | 2,590 | 6 s |
| In the session, a small conversation | a few k | — | — | 1.0 s |

- Across processes, a fork of a TINY conversation reads only the tools + system prefix from the cache (~17.7k tokens) and
  pays the rest as new input; repeating the identical request then hits fully. Trivial either way.
- **The cache lives an hour** (the main thread writes its entries with `ttl: "1h"` on a subscription login; every
  `api-request` line of 2.1.322 here carries it). Past that, a side question writes the WHOLE conversation again — so the
  bot asks first (§21.56.4, the cost guard).
- **A hazard found and closed:** the user's Claude Code settings set `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` (and
  Agentmaster's Global env ships it ON for tabs, ENV_VARS.md §8). With it, a headless `--resume --fork-session` of a BUSY
  session CONTINUED the unfinished turn before answering — a read-only Bash call ran in the fork. The headless child now
  runs with `--settings {"disableAllHooks": true, "env": {"CLAUDE_CODE_RESUME_INTERRUPTED_TURN": "0",
  "CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS": "1", …}}` (a `--settings` value beats the settings files; a preset can
  never override the two) and `--permission-mode dontAsk`.

#### 21.56.3 The decisions (the user's, 2026-11-15)

- First: "Learn how claude code does /btw and if we can have mods replicate 1-to-1 but not UI. Then suggest again." Then
  **"Link mod + fallback"**: the session's own claude answers through the bundled `agentmaster-link` mod (the session
  link's first slice, MOD_LINK.md §14), and a headless fork answers when the link cannot.
- **The answer's look:** a reply to the question (Telegram quotes it) led by the header **`☁️ /btw · 14:02 · #2`** (the
  number from the thread's second exchange on), the session's title row on line 2 (§21.54), then the answer.

#### 21.56.4 How it works

- **Reading a message** (`ParseBtwMessage`, `MessagingBtw.h`), FIRST in `_handleTopicMessage` — before a question card's
  text and before any command reading, so a side question is never the session's next prompt and `/clear btw` never
  reaches Claude Code's `/clear` (which would clear the session itself):
  - `/btw <question>` (any case, a `@bot` suffix dropped, the question may span lines) → Ask;
  - `/btw` alone → the usage (what it does, and how many exchanges this topic's thread holds);
  - `/btw clear`, `/btw reset`, `/btw_clear`, `/clear_btw`, `/clear btw` → Clear (the whole rest must be the word:
    `/btw clear up why X failed` is a question; `/clear` with anything else stays Claude Code's);
  - a message that starts with the WORDS `btw` or `by the way`, followed by the end or a separator (`btw, …`, `By the way:
    …`, `BTW — …`) → the same Ask / Usage / Clear (`btwhat …` and `by the wayside` are not);
  - a message a new thread HELD (§21.25, written before its session existed) counts only as a typed `/btw`: its words
    were meant for the session.
  `btw`, `btw_clear` and `clear_btw` are in `kAgentmasterCommands` (never forwarded to Claude Code; `btw` left
  `kClaudeNoRecordCommands`), `_runSessionCommand` has a belt for them, and the "/" menu lists `/btw` and `/btw_clear`.
- **Refusals:** a Codex session ("this session runs Codex"); a session with no conversation yet ("Send it a message
  first"). A fork that has no message of its own forks its SOURCE's transcript (the same conversation;
  `ResolveClaudeDisplayTranscript`'s rule).
- **The cost guard** (`SideQuestionCacheLikelyWarm`, `SideQuestion.h`): the cache is taken as warm while the session is
  Running, or when the newer of its last parent request (`convApiActivityUnixMs`) and its last turn hook
  (`lastTurnUnixMs`) is under an hour old; unknown timing reads as warm (no refusal on a guess). Cold: the bot asks
  "This session's prompt cache has most likely expired: its last request was 2 h ago […]. This /btw would pay for the
  whole conversation again (~548.1k tokens). Ask anyway?" with **☁️ Ask anyway** / **Cancel** (tokens valid 2 hours; the
  question rides the button's payload with its message id, `btw-ask`).
- **The queue** (`_startBtw`, `_pumpBtw`): the question gets 🤔 while it is answered; one question per session at a time
  (its thread grows in order), at most two across the fleet (`kBtwMaxRunning`: each may be a headless claude); each runs
  on a worker thread of its own; an Ask anyway tap's button stays busy until the answer (§21.28's tap hold).
- **The asking** (`AskSideQuestion`, `SideQuestion.cpp`):
  1. **In the session**, when its link is LIVE (MOD_LINK.md §14): the command `{kind: "fork", prompt}`, where the prompt is
     the earlier exchanges folded into a `<system-reminder>` (numbered `<side_question>` / `<side_answer>` pairs, oldest
     first, Claude Code's own substitutions applied: an answer that wrote tool calls as text, or one cut off, is replaced
     by its stand-in), then Claude Code's side-question note VERBATIM (`kClaudeSideQuestionReminder`), then the question;
     with no earlier exchange the message is exactly what `/btw` sends. The wait: up to 11 minutes (Claude Code's 660 s).
     - answered → the answer;
     - `nothing-to-fork` (no request of its own since it started), `aborted`, the mod's own failure, the link lost or not
       there when the command went → the headless way;
     - `api-error`, an empty reply → the error (the headless way would meet the same refusal, at the cost of a start);
     - no answer within 11 minutes → the error, NOT the headless way (the fork may still run in the session: a second
       would pay twice).
  2. **Headless** (`AskHeadless`): a hidden child (`AM_HARNESS=claude-btw`, the harness environment, `DISABLE_AUTOUPDATER`,
     `CLAUDE_CODE_DISABLE_AUTO_MEMORY`) — `claude -p --input-format stream-json --output-format stream-json --verbose
     --resume <id> --fork-session --no-session-persistence --permission-mode dontAsk [--model <the transcript's
     requestedModel, else the API's model>] [the preset's --effort, --append-system-prompt, extra args] --settings <§21.56.2>`
     — sent the SDK's `initialize` and then the `side_question` request with the thread as `history`. The answer is its
     `control_response`; an `api_retry` progress line is logged. Once answered its stdin closes and it gets 8 s to end by
     itself; a child with no answer is ended at 12 minutes. A PRESET session's child gets the preset's settings env and
     key (as `ANTHROPIC_AUTH_TOKEN`), so it reaches the same endpoint and model; a preset that cannot launch refuses the
     question, never sends it to the Claude login.
- **The reply** (`_runBtw`): a REPLY to the question (`SendPriority::Final`, a rich message with its HTML fallback):
  - line 1, the header: **☁️ /btw** · `HH:MM` · `#n` (the `/btw` is written with a word joiner after the slash,
    `kBtwWritten`, so Telegram draws text, never a tappable command that would send a bare `/btw`);
  - line 2, the session's title row (`MarkdownTitleRowAfterHeader`, `WithTopicTitleRowAfterHeader`);
  - a ⚠️ line with Claude Code's notice when a refusal fallback answered (another model);
  - the answer, Claude's Markdown (cut at 30,000 characters with a note);
  - the footer in italics — how it was answered and what it cost, on every answer: `in the session · 548.1k tokens from
    the cache, 1.3k new · 8 s`, or `a headless fork (the session's claude has run no turn since it started …) · 6 s`
    (the headless way reports no token counts), plus `· Claude Code's placeholder, not kept in the btw thread` for a
    synthetic answer.
  A failure answers `⚠️ /btw got no answer: <why>.` under the question.
- **The btw thread** (`<profile>\btw\<session id>.json`, `SideQuestionThread*`): `{"version": 1, "sessionId", "exchanges":
  [{question, response, fallbackNotice, askedAtMs, answeredAtMs, via: "link" | "headless", cacheReadTokens,
  cacheWriteTokens}]}`, the last 20 (Claude Code's cap). Each answer is added by a read-modify-write of the freshest file
  through `WriteStateDocument` (the state-file guard, the residue, the shadow: PERSISTENCE.md §15–§17); a file that cannot
  be read is asked without and never written over (Rule #16); a synthetic answer is shown, never kept. A clear deletes the
  file (`ClearSideQuestionThread`, `ForgetStateDocument`) and says how many exchanges went. The thread survives a restart
  (Claude Code's own does not). It is Telegram's alone: the PC's `/btw` panel keeps its own thread in that claude's
  memory, and neither sees the other's.
- **The link's env** reaches every managed launch (MOD_LINK.md §14). With agentmaster-link switched off in the cog
  (BUNDLED_MODS.md §5), or a Claude Code older than 2.1.322, every question goes the headless way.

#### 21.56.5 What it costs

- **A side question:** the conversation read from the cache and ~1–3k tokens written (§21.56.2); the headless way adds a
  claude start (a few seconds, ~0.4 GB while it runs). Past the cache's hour: the whole conversation written again, which
  the cost guard asks about first.
- **The link, idle:** one held loopback request per linked claude, answered empty every 5 s (MOD_LINK.md §14.3).
- **Telegram:** one reply per question (and the usage, clear and cold-cache answers), at an answer's priority.

#### 21.56.6 Logs

- `[nav] remote telegram /btw <sid8> chars=N -> queued | queued (asked anyway) | asked:cold-cache | refused:unknown |
  refused:not-claude | refused:no-conversation | answered:link | answered:headless | failed`, `… -> usage (N in the
  thread)`, `remote telegram /btw clear <sid8> -> cleared N | failed`.
- `[msg] <sid8> btw from topic (message N) answered via link | headless in N ms (N chars, #n[; cache read N, written N][;
  not in the session: <why>])` · `[msg] <sid8> btw from topic (message N): no answer via … in N ms: <why>` · `[msg] <sid8>
  btw thread cleared from topic (N exchange(s) | failed)` · `[msg] <sid8> btw answer not kept in the btw thread (…)`.
- `[btw] in-session fork of <sid8>: answered | timed-out | lost | … in N ms[, N chars][; cache read N, cache write N,
  input N, output N[, effort E]][; <why not>]` · `[btw] headless fork of <sid8> [(its source <sid8>)]: N chars | no
  answer, <why> in N ms; model M[, preset]; child ended by itself | ended by us` · `[btw] headless fork of <sid8>: API
  retry N (HTTP S)` · the thread file's `could not be read`, `does not parse`, `could not be deleted`.
- `[link] listening on 127.0.0.1:<port> (protocol 1)` · `hello from <sid8> [(launched as <sid8>)]: mod 0.1.0, Claude Code
  2.1.322` · `not started: …` (MOD_LINK.md §14.2).

#### 21.56.7 The code, the tests, what was checked

- **Code.** `MessagingBtw.h` (pure: `ParseBtwMessage`, the texts, `kBtwWritten`); `Messaging.Btw.cpp` (`_takeBtwMessage`,
  `_askBtw`, `_startBtw`, `_pumpBtw`, `_runBtw`) with `Messaging.h`'s `BtwJob`, `_btwMtx`, `_btwQueue`, `_btwRunning`,
  `kBtwMaxRunning`; `Messaging.Inbound.cpp` (the take in `_handleTopicMessage`, the `btw-ask` button, the command belt, the
  `/help` line); `Messaging.cpp` (the "/" menu); `MessagingModels.h` (the command lists); `SideQuestion.h` (pure: the
  thread and its document, Claude Code's framing, the fork prompt, the headless lines and their reader, the `--settings`
  value, the cost guard, the fork result's reading) + `SideQuestion.cpp` (the files, the headless way, the router);
  `ClaudeStatus.{h,cpp}` (`RunClaudeStreamJson`: a hidden claude fed on stdin, read line by line until done;
  `QuoteClaudeArgument`); the session link (MOD_LINK.md §14.4); `TerminalPage.AgentEngine.cpp` (the preset lookup for a
  headless fork).
- **Tests.** `TestSideQuestion` (`tests_side_question.cpp`): the thread's cap and its file's round trip; the fork prompt
  (Claude Code's note verbatim, the folded history, the stand-ins); the headless stdin lines and the reader of every
  stdout line kind; the `--settings` value (the two switches win over a preset); the cost guard; the fork result's
  outcomes and which fall back; every form of `/btw` and the held-message rule; the texts (the header with no command
  link, the footers, the token counts, the cold-cache question, escaping); the session link for real over loopback (see
  MOD_LINK.md §14.4); the stream runner with Windows PowerShell (stdin written, lines read until done, the child ending by
  itself) and cmd.exe (a child that never answers is ended at its timeout). `TestBundledMods` expects the third mod. The
  mod: `claude plugin test` (11 tests), `claude plugin validate --strict`.
- **Checked** (2026-11-15, HEAD 8c6f00ce8 + this change, nothing built): the isolated m5 suite — 13,428 checks, only the
  3 known `TestTaskbarBadge` failures; `cl /Zs` with TerminalAppLib's recorded Release line (/W3 /WX + the `/we` list) on the ten
  units this change touches (`SessionLink.cpp`, `SideQuestion.cpp`, `Messaging.Btw.cpp` with a sibling's line,
  `ClaudeStatus.cpp`, `ClaudeSpawn.cpp`, `AgentHarnessCore.cpp`, `Messaging.Inbound.cpp`, `Messaging.cpp`,
  `BundledMods.cpp`, the PCH unit `TerminalPage.AgentEngine.cpp`): all pass; `ClaudeSpawn.cpp` and `SessionRegistry.cpp`
  with the CLI's line, and `ClaudeSpawn.cpp` with the session database's (both /W4 /WX): pass; controls fail as they must
  (a probe on the new `kSideQuestionThreadMax` passes when right and fails C2338 when wrong; an unused parameter and an
  unused local → C4100 + C4189). The cache figures of §21.56.2 come from live probes against Claude Code 2.1.322 on this
  PC (a probe mod and headless runs on real sessions); nothing was tried through Telegram.

**Check after the build** (the dev bot; `hooks.log`):
1. In a running session's topic: `/btw what are you working on?` — 🤔 on the message, then a reply quoting it, headed
   `☁️ /btw · HH:MM`, the title row, the answer, the footer `in the session · …k tokens from the cache, … new · N s`; the
   session's turn goes on (its transcript gains nothing).
2. `btw, which file was it?` and `By the way: …` — the same; `#2`, `#3` in the header; the answer knows the earlier ones.
3. `/btw` alone — the usage with the thread's count; `/btw clear` or `/clear btw` — "cleared (N exchanges forgotten)", and
   the session is NOT cleared; the next `/btw` has no number.
4. A tab resumed and not yet prompted: the footer says `a headless fork (the session's claude has run no turn since it
   started …)`.
5. A session idle for more than an hour: the cold-cache question; Cancel; then Ask anyway answers.
6. The cog's agentmaster-link switch off, restart the tab: answers come `a headless fork (no live link …)`.
7. A preset session: the headless answer comes from the preset's model (`[btw] … model …, preset`).
8. Restart Agentmaster: the thread survives (`#n` continues).
9. `hooks.log`: `[link] listening …`, a `hello from <sid8>` per started tab, and no token in any line.

### 21.57 Queue management from a topic: a ticket under each waiting message — ⚡ Steer, 🗑 Delete, ⏫ Move Up, 🔗 Merge, ↩ Undo — the ❌ and ➕ replies, a deleted message left out, left-over messages (2026-11-16; the code is in, 3c3424572, NOT BUILT — the next build must purge: `SessionModels.h`'s `QueuedPrompt` and `Messaging.h`'s `MessagingService` changed)

> The user's request (2026-11-16): "I want on telegram, queued messages should maybe get a Steer button and Delete button,
> what else is necessary for queue management lifecycle on telegram". The decisions came from two rounds of questions with
> mockups (§21.57.3); then "Lets implement". This section describes the code as built; where it differs from the design the
> user approved, §21.57.14 says how and why.

It WRAPS the one queue: no second queue, no scheduler of its own, no new send path. Every control is an operation the PC's
Prompt Queue already has (Send now, Delete, Move up) or a plain queueing, and a ticket is a VIEW of the queue the tick rebuilds
— a change at the PC shows in Telegram at the next tick, and a tap here shows in the PC's queue at once. The engine gained three
small things: the merge's part bookkeeping, the left-over mark, and the optional check before a send.

#### 21.57.1 What exists, and what is missing (read from the code at c47132641)

**What exists:**
- A message typed in a session's topic is a queued prompt (§7.1, D8), through one funnel, `_queueRemotePrompt`. The same
  funnel takes a voice note's transcript (§21.43), a backlog [Queue], `/takedraft` and a held message.
- Its place is ahead of the runner's prompts and after earlier phone prompts. It is sent whatever the runner's mode (D30).
- Its status is a reaction on the message: ✍ queued → 👨‍💻 picked up → 👎 failed (with a reply). A message that waited
  gets 🫡 and a "📤 sent from the queue" line instead (§21.44).
- `/queue` posts a snapshot of the Pending prompts (📱 marks the phone's). Each of the first 8 gets a ✖ button (its token
  is valid 2 h), and the list ends with ▶ Send next now.
- `/unqueue <n>`; `/sendnow` (sends the FIRST Pending prompt); `/steer <text>` (a NEW prompt sent now, §21.33);
  `/runner auto|paused`.
- Telegram's own edit of a message that is still queued replaces the queued text. An edit of a sent one is answered
  "Already sent".
- The card's runner line says "Runner Auto · queue N — next: «…»", and its ⚙️ Session page has 📋 Queue (the `/queue`
  list).
- The PC's Prompt Queue offers Copy, Move up, Move down and Delete on each upcoming row, and Send now.

**What is missing or wrong:**
1. **A removed prompt keeps its ✍ for good.** This covers ✖, `/unqueue` and the PC's Delete. `_syncReactions` walks the
   queue, and a removed prompt is no longer in it (`_reacted` still records it as Pending).
2. **An edit skips the command reading.** The edit branch of `_handleMessage` writes the RAW text into the queued prompt,
   never through `ParseRemoteCommand`.
   - Editing a queued "hi" into `/exit`, `/resume x`, `/cd …` or `/config` queues exactly that, and the queue types it
     into claude.
   - So an edit bypasses the refusal tables (§7.2) and the usage check of a bare `/add-dir` (§21.34).
   - `/cc /x` is typed with its `/cc`.
3. **A failed prompt has no one-tap retry.** The 👎 reply says "/sendnow or send it again", but `/sendnow` sends the
   first PENDING prompt, never the failed one.
4. **`/queue`'s list goes stale.** After a ✖ the bot answers "Removed from the queue." below the list, and the list keeps
   its old numbers, so a later `/unqueue n` can hit a different prompt.
5. **A message held by Error or Done waits under ✍ with no word of why.** §7.1's "[Restart and send]" was never built.
6. **A message still waiting when its tab closes stays Pending in the archived record.**
   - Telegram deletes the topic together with the message.
   - A later Resume, even days later, sends it by itself: D30 skips the runner, and nothing checks its age then.
   - A park (Deactivate) leaves it waiting until the tab starts again; then it goes the same way.
7. **A message the user deletes in Telegram is still sent.** Telegram tells a bot nothing about a delete.
8. **Nothing on screen says why a message waits or where it stands.** The reason is only in `messaging.log`.

#### 21.57.2 What Telegram allows (read and checked 2026-11-16)

- **Buttons ride only the bot's own messages.** An inline keyboard belongs to a message the bot sends or edits, so the
  user's message cannot carry one. Every per-message control lives on a bot message under it.
- **A bot reacts with one emoji from the fixed `ReactionTypeEmoji` list** (✍ ⚡ 👨‍💻 🫡 👎 🤝 👌 …). It holds no digit
  or keycap, so a NUMBER cannot show on the user's own message. It goes on the bot's line and on its buttons.
- **The user's reactions never reach the bot in a private chat.**
  - The `message_reaction` update requires the bot to be an administrator of the chat, and a one-to-one chat has no
    administrators.
  - Developers who measured it in a bot DM received no update at all ("Detect Telegram Heart Reactions on bot messages in
    1:1 DMs", dev.to).
  - The owner's chat is a private chat in Threaded Mode, so "react ❌ to delete" cannot work.
  - A REPLY does reach the bot, with its `reply_to_message` (the quoted message, its text included).
- **A delete sends no update.** But a reaction call on a deleted message is answered 400 "message to react not found"
  (`HeldMessageGone`). §21.17.4 already relies on that for held messages.
- **A bot may delete** its own messages, and in a private chat the user's, within 48 hours. Older ones are edited instead
  (§21.51).
- `callback_data` holds at most 64 bytes.

#### 21.57.3 The decisions (the user's, 2026-11-16)

1. **Where the buttons go: a ticket under each waiting message** (picked over one live queue panel, a Queue page on the
   card, and reply words only).
   - The user's note: "Also have a number emoji on both in addition to the reply".
   - So the ticket replies to the message (Telegram quotes it), and the number's keycap leads the ticket's line and BOTH
     buttons: `1️⃣ ⚡ Steer` · `1️⃣ 🗑 Delete`.
2. **The controls:** ⚡ Steer and 🗑 Delete, plus three more (🔗 Send as one and 🧹 Clear all were not picked):
   - **⏫ Move Up** ("name Move Up");
   - **↩ Undo** a delete;
   - **🔗 Merge**: "merges this queued message with the one before it. also have a user approve the merge with preview.
     The merge is at a new line at the bottom. no just appending."
3. **Left-over messages** (their session was deactivated or closed while they waited): "They wait for the runner". The
   note: "it should be whatever agentmaster already does. the behavior on telegram shouldnt divert too much".
4. **Deleting the message in Telegram drops its prompt**, through a check before the send. The note: "Also voice
   recording support or X emoji (any) on message/voice recording."
5. **The X gesture is a reply**, since a reaction cannot reach the bot (§21.57.2): a reply of ❌ removes. And: "add a plus
   icon support too that will queue this message again and you'll post a message below with that +'ed message's content
   and it will be like my message was sent".

#### 21.57.4 The ticket

- **When it is posted.**
  - A phone prompt (`remoteSource` "telegram:…") gets a ticket when it has to WAIT. That is when `RemotePromptWait` says
    so (a turn or a delivery in flight, an earlier message ahead), when the session is in Error, Done or dormant, or when
    the prompt is left over (§21.57.8).
  - A message that goes at a ready moment gets none: it is sent within ~5 s, as today.
  - A message that starts to wait later (a turn typed at the PC in between) gets its ticket at the next tick.
  - Tickets are posted by the tick at least 2.5 s after the queueing (`kTicketPostDelayMs`), so a message the queue takes
    at once never flashes one. *(§21.65: a voice note still being transcribed gets its ticket AT ONCE — "🎤 transcribing…",
    ⚡ Steer remembered until its words are in — since it cannot go at once.)*
  - A prompt the service wrote itself (a new thread's `/add-dir` of its extra folders, §21.25.9: message 0) gets none: it has
    no message to sit under.
- **Where it goes.**
  - Normally, as a reply to the user's message (Telegram quotes it). A voice note's ticket is a reply under the NOTE like a
    typed message's; its 🎤 echo stays as it is (a ❌ or ➕ reply to the echo still acts on the note, §21.57.7).
  - For a ➕ re-queue, the bot's own post is its ticket (§21.57.7).
  - For a waiting prompt whose message went with an OLDER topic (`QueuedPrompt::remoteThreadId` ≠ the topic's thread: a
    closed tab's topic is deleted with its messages, a /recreate makes a new one), the ticket is a post of its words
    (`RepostedPromptHtml`), and once it is in, the prompt's `remoteSource` moves to that post (§21.57.8).
  - With the secretary on (§21.11.4), a ticket is still the bot's own message: buttons need one.
  - A ticket never makes the sticky card chase it (`movesCard` false), and its title row is in its own text (an edit adds
    none, §21.54), under its first line.
- **Its line:** `<keycap> Queued · <why>`.
  - The keycap is the prompt's place among the session's waiting prompts: the same number `/queue` shows and
    `/unqueue n` takes (1️⃣ … 🔟, then `#11` …).
  - Phone prompts lead the queue (D30), so they hold places 1…k.
  - The why is the first row of this table that matches:

  | The facts (`DecideTicketWhy`) | The why (`TicketWhyWords`) |
  |---|---|
  | the session is closed (a /clear or /resume moved the tab on: its old conversation keeps its queue) | waits in a closed conversation: it goes if that conversation is resumed with its runner on |
  | Needs approval (a question or permission prompt is open) | waits: a question is open at the PC — answer it first |
  | Error, and the prompt is LEFT OVER (a fresh one is the Error's retry, §21.5, and goes) | waits: the session is in Error — 🔄 Restart Session on the card |
  | Done (claude exited) | waits: claude ended in the tab — ▶ Reactivate on the card |
  | the tab is not running (not an adopted one): a fresh prompt started it / a left-over one waits for the user | waits for the tab to start / waits until the tab is active again (▶ Reactivate on the card) |
  | left over, the runner Paused or Pause all on | waits for the runner (Paused): ⚡ Steer sends it now |
  | not the first waiting prompt | after `<the keycap of the one above>` |
  | first, a turn runs | waits for the running turn |
  | first, a prompt just sent has not started its turn | waits for the prompt just sent |
  | first, left over, the runner Auto | goes once the session has been ready for 40 s |
  | anything else (first, at rest, nothing in flight) | no ticket: it goes at the next ready moment (an existing ticket is left as it is until the pickup ends it) |

  - After the why, the line notes `· 🔗 N messages` for a merged prompt and `· ✏️ edited HH:MM` after an edit of its
    message.
- **Its buttons** each carry the keycap (decision 1). Telegram splits a row equally, so there are at most two per row.
  - Row 1: `N ⚡ Steer` · `N 🗑 Delete`.
  - Row 2, only when N ≥ 2: `N ⏫ Move Up` · `N 🔗 Merge ↑`. Merge shows only when the prompt above is a phone prompt as
    well: a runner prompt is never merged into.
  - A closed conversation's ticket offers 🗑 Delete only (nothing can be steered, moved or merged there).
- **Its callback data** is `pq:<verb>:<the prompt's full id>` ("phone queue"; `q:` is the question card's, §21.30). A GUID
  fits: the longest, ✅ Merge's `pq:mok:<id>:<the upper id's first 8>`, is 52 bytes of Telegram's 64.
  - It is never an expiring token: a prompt can wait for hours (a dormant tab, an Error).
  - A tap acts on the queue as it is NOW; a prompt that has left the queue answers so ("Already sent, or no longer in the
    queue.").
  - The session comes from the ticket's record, an Undo's record, or the thread (`_sessionOfThread`).
- **Kept up to date:** every render is hashed (`TicketViewHash`, as the cards are) and a ticket is edited only when that
  hash changes (a number moved, a why changed).
  - The tick posts at `New`, edits and deletes at `CardEdit`; a tap's renders go at `Final` (its button spins until they
    are in, §21.28).
  - A render is computed outside the lock and committed only when the record's generation (`_ticketGen`) is still the one
    it read, so the tick and a tap never overwrite each other's newer render with an older one.
  - A failed post or edit waits a minute before the tick tries again; an edit Telegram answers "message to edit not found"
    means the user deleted the ticket — it is not posted again for that prompt this run (`_ticketSuppressed`).
- **Its end:**

  | What happened | The ticket |
  |---|---|
  | the prompt was picked up (its echo, or claude took it mid-turn) | a reply is deleted (older than 47 h: edited to "📤 Sent HH:MM" without buttons, §21.51); an own post keeps its words and gains "📤 Sent HH:MM". The "📤 sent from the queue" line and 🫡 (§21.44) take over, as before |
  | failed (a lost send, a refused delivery) | it BECOMES the failure notice: "👎 Not delivered — the prompt never became a message (…); the runner stays Auto / is Paused", with `🔁 Retry` · `🗑 Dismiss`. When its message is reported after all (DELIVERY.md §22, 2026-12-25, NOT BUILT yet), the notice ends as a picked-up prompt's ticket: a Retry would say the same words twice. A prompt that had no ticket gets the same notice as a new reply under its message (§21.57.9 fix 3) |
  | removed (🗑, a ❌ reply, ✖ in `/queue`, `/unqueue`, the PC's Delete) | "🗑 Removed from the queue" with `↩ Undo` for 2 minutes; then the button goes (one edit). A removed prompt that had no ticket gets this one as a new reply, so Undo has a button to sit on |
  | merged into the one above | "🔗 Merged into 1️⃣", without buttons |
  | the user deleted the message (§21.57.6), or the session's record is gone | deleted (older than 47 h: "✖ No longer in the queue") |
  | the tab closed | gone with the topic (Telegram deletes a topic with its messages): the tick forgets every ticket of a thread that is no topic's any more; see §21.57.8 |

- **Persisted** in `state.json` (`MessagingState::queueTickets`, opaque there like `newThreads`; `QueueTicket` +
  `QueueTicketsToJson` / `QueueTicketsFromJson`: prompt id → its session, thread, message, the message it replies to, its
  kind and phase, the last hash, when it was posted, the Undo deadline, the edit stamp, the merge's place, the runner's mode,
  when it was sent). A post still in flight is saved as "not posted" and goes again after a restart. A restart therefore
  edits and deletes the tickets of the run before; the Undo snapshots are in memory only (a restart within the two minutes
  loses Undo, and the ticket then says "Removed" without the button). `queueTickets` is volatile for the older-writer
  repair (PERSISTENCE.md §17).

#### 21.57.5 The controls

- **⚡ Steer** is `/steer` for an EXISTING prompt (`_steerQueuedPrompt`): §21.33's path with the prompt's own id
  (`DecideSteer` on the session's facts, the delete check of §21.57.6, the prompt moved FIRST — `SteerInsertIndex` — and
  marked Sent, `SubmitPrompt`, the steer watch `_steers` whose `_sweepSteers` tells a later decline once).
  - It is typed into the running turn now, or starts a turn at rest. A LEFT-OVER prompt may be steered too: it is the
    user's explicit send, like Send now.
  - A menu on the terminal, a dormant tab (which it starts) or an ended claude keep the prompt waiting first, and the toast
    says why; a delivery gate held at once puts it back first ("Not sent now: another delivery is typing …").
  - Its message shows ⚡ while it is sent and 👨‍💻 when claude takes it; the ticket goes at the pickup.
- **🗑 Delete:** the prompt leaves the queue, its ✍ comes off (an empty reaction), and the ticket reads "🗑 Removed" with
  ↩ Undo. A merged prompt takes the ✍ off every part's message.
- **↩ Undo** (2 minutes; it also follows a ❌ reply) puts the prompt back where it was, keeping its id, its words and its
  parts; its queue time is stamped again, so it waits its own settle (a fresh phone prompt's 5 s).
  - "Where it was" means before the prompt that followed it; when that one is gone, first among the phone's (a left-over
    prompt: last).
  - It is refused when the session closed meanwhile ("the session is closed").
- **⏫ Move Up** swaps the prompt with the waiting prompt above it: one place, like the PC's Move up (with two waiting, that
  is the front). Both tickets are renumbered.
- **🔗 Merge ↑** merges the prompt into the one above, after a PREVIEW the user approves.
  - The preview: the ticket turns into "🔗 Merge 2️⃣ into 1️⃣? It becomes:", the merged text as a quote block, then
    `✅ Merge` · `✕ Cancel`.
  - The merged text is the upper prompt's text, a NEW LINE, then this prompt's text ("no just appending").
  - ✅ first re-checks that both still wait, one right under the other, and that the one above is still the prompt the
    preview showed (its data carries that prompt's first 8 characters) — else "The queue changed since the preview: tap
    🔗 Merge again." and the ticket goes back to its line. Then the upper prompt takes the merged text and keeps its place
    (and the "waited" stamp of §21.44 when either part had it), and this prompt leaves the queue.
  - Afterwards, this ticket reads "🔗 Merged into 1️⃣", this message's ✍ becomes 🤝 (`kMergedReaction`), and the upper ticket
    gains `· 🔗 2 messages`. A preview the queue moved under (the one above changed) goes back to the line by itself.
  - When the merged prompt goes, every part's message gets 🫡, and the one "📤 sent from the queue" line shows the merged
    text.
  - ✕ puts the ticket back as it was.
  - **Its parts are kept** (`QueuedPrompt::remoteParts`: each part's message id and text, in order):
    - an EDIT of any part's Telegram message rebuilds the merged text in place;
    - the delete check (§21.57.6) drops only the deleted part;
    - the reactions reach every part;
    - a merged prompt can be merged again (parts 1, 2, 3).
- **🔁 Retry · 🗑 Dismiss** (a failed prompt).
  - Retry queues the failed prompt's text again as a NEW prompt (a new id; the same messages and parts, so its reactions and
    its ticket come back), at the fresh insert point, with D30's pass and the question guard's; a dormant tab is started.
    The failed record stays in the history (Rule #4); its notice reads "🔁 Queued again".
  - Dismiss takes the buttons off ("👎 Not delivered").
- **`/queue`** stays the overview (`BuildQueueListHtml` / `BuildQueueListButtons`): every waiting prompt with its keycap, the
  phone's (📱) with what holds the SESSION (an "after 1️⃣" is the list's order already), the runner's (⚙); a ✖ per prompt
  (the first eight, four to a row) and ▶ Send next now. It is LIVE: its own stateless buttons (`pq:x:<prompt>`,
  `pq:next:<session>`) edit the list in place instead of answering below it, so its numbers stay right; its title row is
  under its header line in its own text, so every edit keeps it. An older list's token ✖ still works (and answers below).

#### 21.57.6 Deleting the message in Telegram drops its prompt

- **The check before the send** (`MessagingService::_remotePreSendCheck`, installed as `Scheduler::SetRemotePreSendCheck` at
  the bot's start and cleared FIRST at its stop).
  - The scheduler calls it on its own thread, outside every lock, after the throttle sleep and the re-decide, right before
    it marks a REMOTE prompt (fresh or left over) Sent; after every check it decides again (the queue or the state may have
    moved), and a plan that now names another remote prompt is checked in turn — each prompt once per pass, at most four
    rounds (`kMaxRemotePreSendChecks`), then the plan goes as decided. ⚡ Steer and `/sendnow` call it too. The PC's Send now
    does NOT: it runs on the UI thread, which must never wait on Telegram.
  - For each message of the prompt (all its parts'), the service sets the ⚡ reaction with a DIRECT call (not through the
    outbox; paced by `_awaitCallSlot`, at most `kPreSendCheckTimeoutMs` = 3 s) and reads Telegram's answer:
    - `HeldMessageGone` ("message to react not found", `MESSAGE_ID_INVALID`) means the message was deleted: that part
      leaves the merged prompt, or — the last part — the prompt leaves the queue; its ticket ends as Gone (deleted), and
      the scheduler decides again (the next prompt may go).
    - Any other answer, a flood pause on reactions (a 429 is noted and parked, never slept out on this thread), Stop under
      way, or no answer within 3 s: the prompt is SENT. A lost prompt costs more than a stray one (§21.17.4's rule).
    - A message found alive is taken as alive for `kPreSendCheckReuseMs` (20 s): a declined send retried a beat later costs
      no second call.
  - The ⚡ it set is remembered (`_sendingMarks`): when the send is then declined and the prompt is still Pending 20 s later
    (`kSendingMarkRevertMs`), the reaction sync puts the ✍ back.
  - Stop waits (bounded, 10 s) for a check in flight before it frees the Telegram client (`_preSendChecksInFlight`): the
    check runs on a thread Stop does not join. A check that counts itself after the wait began sees `_stop` and never
    touches the client.
- **Voice notes are covered as they are:** their prompt's `remoteSource` is the NOTE's own message id (§21.43), so deleting
  the note drops its prompt the same way.
- **The cost:** one more reaction call per phone prompt sent (✍ → ⚡ before the send; the pickup's 👨‍💻 or 🫡 follows as
  before). The scheduler has ONE worker thread, which waits at most ~4 s (the call slot, then the call) for the answer, so
  other sessions' sends wait behind it only while Telegram is slow.

#### 21.57.7 The ❌ and ➕ replies

`_takeQueueReply`, called by `_handleTopicMessage` right after the /btw take and BEFORE a question card's text (a lone ❌ is
never a question's answer); a message a new thread held is never a gesture. Only a REAL reply counts: in a topic, a message
that replies to nothing still carries `reply_to_message` — the topic's creation message — which is ignored.

- **A reply that is only an X** (`ClassifyQueueReply`: ❌ ✖ ❎ ⛔ × 🚫 🗑 or the letter x in either case; spaces and emoji
  variation selectors around it ignored; anything longer is a message):
  - To a waiting prompt's message (any part of a merged one), its voice note, the note's 🎤 echo (`_voiceEchoNotes`: the
    echo's id → the note's, recorded when the echo is in) or its ticket: 🗑 Delete, with its Undo. The bot then deletes the
    ❌ reply.
  - To a message whose prompt was sent: "Already sent at 14:07 — nothing to remove."; to anything else: "That message is
    not waiting in the queue — nothing to remove." The reply stays.
- **A reply that is only a plus** (➕ `+` ✚ ＋) queues the replied message's PROMPT again as a new prompt.
  - **What it takes** (the first that answers):
    - a prompt of the queue's history the reply points at — through a ticket, a voice note's echo, or its own message; a
      merged prompt's part when the reply points at that part's message;
    - else the quoted message's own text: the user's words as they are, or a bot's "👤 You" line without its header and
      title row (`PromptWordsFromBotLine`).
  - **What it does:** the bot deletes the ➕ reply and POSTS the content below, "like my message was sent": `👤 You · HH:MM ·
    ➕ again`, then the title row (§21.54), then the words (`AgainPostHtml`). When the post is in, the tick queues it through
    `_queueRemotePrompt` with every rule of a typed message (the send thread never queues: `_againPending`), and the post IS
    the new prompt's message and its ticket (an own post): while it waits it carries the ticket's line and buttons; when it
    went, "📤 Sent HH:MM". A message that goes at once is left as it was posted until then.
  - **Refused, with a line:** nothing to queue in the message; a command that would be refused if typed, or one of
    Agentmaster's (the content is read like a typed message: `DecideQueuedEdit`).
- Both replies work on voice notes ("voice recording support").

#### 21.57.8 Left-over messages: "whatever Agentmaster already does"

- **What makes a phone prompt left over** (`MarkRemotePromptsLeftOver`, called in the SAME registry update as the user's
  action, so one notify carries both): it still waits when the USER
  - closes its session — the four seams that call `DemoteWaitingOnClose` (the tab's ✕ and its batch closes,
    `_ArchiveAndCloseClaudeTab`; the Manager's / tree's / menu's Close of an exited session; the folder close; a pane close in
    TabManagement.cpp);
  - deactivates it — the park's update in `_DeactivateManagedTab` (from the PC or 🌙);
  - or switches the tab's conversation with /clear or /resume — the re-home that archives the superseded conversation
    (`_BindClaudeSessionToTab`): its queue stays with it (flows/03-prompt-queue-runner.md).

  ⚠ Never a window close or an app quit (`_ArchiveWindowSessionsOnTeardown`): the window's record brings those tabs back,
  and their messages keep their pass — the same line `DemoteWaitingOnClose` draws. A session archived because its agent
  died (the liveness sweep) is not the user's action either. The mark is `QueuedPrompt::remoteLeftOver`, persisted.
- **What it changes** (`IsFreshRemotePrompt` is the one question every D30 rule asks). A left-over prompt loses D30's pass
  and is a runner prompt from then on:
  - it goes when the session is active again AND its runner is Auto, after the full 40 s settle (`StateSettleRemainingMs`);
  - with the runner Paused, it waits for Send now, ⚡ Steer, or the runner turned to Auto;
  - Pause all holds it, and `maxAutoSends` counts it (`NextPromptIsRemote` answers false for it);
  - it no longer answers an open question by itself: the question guard holds it (its `guardPattern` is kept);
  - in Error it waits (a fresh phone prompt is the Error's retry, a runner prompt is not);
  - a NEW phone message is queued AHEAD of it (`FreshRemoteInsertIndex`: before every pending prompt that is not a fresh
    phone prompt), so a Paused left-over never blocks a fresh message.
- **An Agentmaster restart is not a deactivation.** Tabs that a reopened window restores dormant keep their phone prompts
  as they were (their claude starts when the tab is shown, or by the restore wake).
- **Where they show.**
  - A deactivated tab keeps its topic while it is not idle; its tickets say "waits until the tab is active again
    (▶ Reactivate on the card)", then, once the tab runs, "waits for the runner (Paused)" or "goes once the session has been
    ready for 40 s".
  - A closed tab's topic is deleted by Telegram, together with the messages and their tickets (the tick forgets those
    tickets). When the session comes back (a Resume from 🔎 Search or the PC) and has a topic again, each left-over prompt's
    ticket is a POST of its words (`📱 from the phone · waiting from before this topic`, then the words), and once that post
    is in, the prompt's `remoteSource` moves to it (a merged prompt's parts become the one post): the reactions, an edit's
    match and the delete check go there.
  - A /clear's old conversation keeps its waiting phone prompts, and their tickets stay in the topic (now the new
    conversation's): "waits in a closed conversation: it goes if that conversation is resumed with its runner on", with
    🗑 Delete only. A ➕ reply to one queues it in the topic's session.

#### 21.57.9 The fixes that come with it

1. **A prompt removed from ANY surface clears its message's ✍ and ends its ticket.** The reaction sync records where each
   waiting phone prompt's ✍ is (`_reactedWhere`: its session and every message of it, also for a prompt queued before this
   run) and visits the prompts of that session the queue no longer holds — a candidate is confirmed by one fresh registry
   read, so a prompt queued after the tick's snapshot is never taken for removed — and takes their ✍ off. The ticket's
   render sees the same removal and turns the ticket into "Removed" with Undo (from the last copy the tick saw,
   `_ticketSeen`).
2. **An edit is READ like a typed message** (`DecideQueuedEdit` on `ParseRemoteCommand` of the new text): a refused command
   (no record, leaves the tab), `/add-dir` (its dialog is answered from the topic only for a message SENT as /add-dir), one
   of Agentmaster's commands (`/steer x`, `/queue`, `/btw x`) or an empty text refuses the edit with its line
   (`QueuedEditRefusalHtml`), and the queued words stay as they were; `/cc /x` queues `/x`; a Claude Code command that leaves
   a record replaces the words. An edit of a merged prompt's part replaces that part and joins them again; an accepted edit
   stamps the ticket ("✏️ edited HH:MM"). An edited voice note's caption is still ignored (as before).
3. **🔁 Retry · 🗑 Dismiss on every failure** (§21.57.4), and the 👎 notice no longer points at `/sendnow` (which sent the
   NEXT pending prompt, never the failed one): `_failTicket`, called by the reaction sync where the old line was posted.
4. **`/queue` is live** (§21.57.5).

#### 21.57.10 What it costs

- **Telegram:**
  - one ticket per message that waits (a voice note's too);
  - an edit when its place or why changes, and a delete at the pickup;
  - one edit when an Undo window ends;
  - one more reaction call per phone prompt sent (the delete check's ⚡).

  The ~18 calls a minute per chat (§6.6) carry it at the cards' priority (a tap's renders at an answer's).
- **The engine:** three persisted members on `QueuedPrompt` (`remoteThreadId`, `remoteParts`, `remoteLeftOver`, each omitted
  at its default) and the scheduler's optional check. `SessionModels.h` changed, so the build that brings this must PURGE
  (HEAD needed one already).

#### 21.57.11 The code

- **Pure, harness-tested:** `AgentMaster/MessagingQueueTickets.h` (namespace `Msg`):
  - the button data (`kQueueCallbackPrefix` = `pq:`, the `kQueueVerb*` verbs, `EncodeQueueCallback` / `ParseQueueCallback`)
    and the keycap (`QueueKeycap`: 1️⃣ … 9️⃣, 🔟, then `#11`, `#12`, …);
  - a prompt's messages (`TopicMessageIdOf`, `PromptPartsOf`, `PromptMessageIds`, `PromptHasMessage`, `MergedRemoteText`:
    each part on a line of its own) and its place (`PromptWaits`, `WaitingPosition`, `WaitingPromptAbove`,
    `FreshRemoteInsertIndex`, `DeliveryInFlightOf`);
  - the why (`TicketWhy`, `TicketWhyFactsFor`, `DecideTicketWhy` — read in the table's order — and `TicketWhyWords`);
  - the ticket (`TicketKind`: a reply or an own post; `TicketPhase`; `BuildTicketView` over `TicketViewFacts`;
    `TicketViewHash`);
  - the replies (`ClassifyQueueReply`, `PromptWordsFromBotLine`, `AgainPostHtml`, `RepostedPromptHtml`);
  - the edit's reading (`DecideQueuedEdit`, `QueuedEditRefusalHtml`);
  - the /queue list (`BuildQueueListHtml`, `BuildQueueListButtons`);
  - the ticket's record and its state-file form (`QueueTicket`, `QueueTicketsToJson` / `QueueTicketsFromJson`).
- **Engine:**
  - `SessionModels.h`: `RemotePromptPart`; `QueuedPrompt::remoteThreadId`, `remoteParts`, `remoteLeftOver`;
    `IsFreshRemotePrompt` (the one D30 question) and `MarkRemotePromptsLeftOver`;
  - `Persistence.cpp`: the three keys, each written only when set, read back clamped (a negative id reads 0, an empty
    part is dropped);
  - `Scheduler.h/.cpp`: `StateSettleRemainingMs`, `NextPromptIsRemote` and the question guard ask `IsFreshRemotePrompt`;
    `SetRemotePreSendCheck` (`RemotePreSendCheck`) and its call in `_process`;
  - the left-over seams: `_ArchiveAndCloseClaudeTab`, `_ArchiveClaudeSession` (an exited session's Close),
    `_CloseClaudeSessionsInFolder`, `_HandleClosePaneRequested` (TabManagement.cpp), `_DeactivateManagedTab`, and the
    re-home in `_BindClaudeSessionToTab` (TerminalPage.AgentObserver.cpp).
- **Service:**
  - `Messaging.Queue.cpp` (new; no precompiled header): the tickets (`_syncTickets`, `_syncTicketsOf`, `_renderTicket`,
    `_failTicket`), the taps (`_onQueueTap`), the controls (`_steerQueuedPrompt`, `_removeQueuedPrompt`,
    `_undoQueuedRemove`, `_moveQueuedUp`, `_mergeQueued`, `_retryFailedPrompt`), the replies (`_takeQueueReply`), the
    delete check (`_remotePreSendCheck`), the list (`_queueListParts`) and their helpers (`_sessionOfThread`,
    `_noteReactedWhere`, `_deleteChatMessage`);
  - `Messaging.Inbound.cpp`: the `pq:` callbacks, the replies' entry, the edit's reading, the live `/queue`,
    `_queueRemotePrompt`'s insert point and thread, and Send now's delete check;
  - `Messaging.Voice.cpp`: the 🎤 echo's id recorded for its note (`_voiceEchoNotes`);
  - `Messaging.cpp`: the tick's call, the reaction sync's removed prompts and its failure tickets, the scheduler's check
    installed at the start and removed at the Stop (which waits for a check in flight), the tickets saved and loaded;
  - `MessagingModels.h`: `MessagingState::queueTickets` (read and written as it is, like `newThreads`; volatile for the
    state repair);
  - `Messaging.h`.
- **Tests:** `TestMessagingQueue` (`tests_messaging_queue.cpp`, eleven sections):
  - the keycaps and the button data (under 64 bytes, read back, foreign data refused);
  - a prompt's messages and merged parts (a new line, never an append);
  - where a prompt stands (its place, the prompt above, a delivery in flight, the fresh insert point);
  - every why, in its order;
  - the ticket's text and buttons in every phase (the keycap on the line and on every button, the title row);
  - the X and plus replies (each form, spaces around them, a longer text is no gesture) and a bot line's words;
  - the edit's reading (`/exit` refused, `/cc /x` queues `/x`) and its refusals;
  - the /queue list and its buttons;
  - the tickets' state-file round trip;
  - the left-over rule in `DecideAdvance` (the runner's mode, the full settle, no question pass) and
    `MarkRemotePromptsLeftOver`;
  - the new prompt fields' round trip in sessions.json (omitted at their defaults).

#### 21.57.12 Logs

All in hooks.log.

- `[msg] <sid8> queued prompt removed (<how>; message <ids>, N chars)` — `how` names the way: the ticket's Delete, the
  ❌ reply, the /queue list.
- `[msg] <sid8> queued prompt put back by Undo (message <ids>)`
- `[msg] <sid8> queued message <ids> merged into the one above (messages <ids>)`
- `[msg] <sid8> queued message steered from its ticket (message <ids>, N chars): sent now`
- `[msg] <sid8> a failed phone prompt was queued again by Retry (message <ids>)`
- `[msg] <sid8> phone message <ids> was deleted in Telegram before its send; left out of the queue` (or "its part left
  out of the merged prompt"); the scheduler's own line goes to autorunner.log: `[pre-send] <sid> a remote prompt's
  message was deleted in Telegram: left out, the plan decided again`.
- `[msg] <sid8> N phone prompt(s) left the queue: their ✍ came off`
- `[msg] <sid8> a ➕ re-queue's post was refused (<description>): nothing queued`
- `[msg] a delete check still ran 10 s after the stop began; the Telegram client is left allocated`
- `[nav] remote telegram queue <verb> <sid8> -> <outcome>`: steer (`sent`, `queued:box-held` / `dormant` / `ended` /
  `menu`, `left-out:deleted`, `refused:gone` / `closed`), remove (`removed (<how>)`, `refused:gone`), undo (`restored`,
  `refused:too-late` / `closed`), move-up (`moved`, `refused`), merge (`asked`, `merged`, `cancelled`, `refused:gone` /
  `order`), retry (`queued`), dismiss (`done`), deleted-message (`left out`, `part left out`), reply-x
  (`refused:not-waiting`), reply-plus (`posted`, `refused:no-words` / `command`).

#### 21.57.13 Open

- The 48-hour limit: a ticket older than that is edited, never deleted, so a prompt that waited that long leaves a
  "📤 sent" line behind.
- Holding a phone prompt so that the runner never sends it (`PromptGate::Manual`) was not asked for.
- The PC's Prompt Queue shows a merged prompt as its merged text, with no parts and no 📱 mark.
- An Undo window lives in memory only: a restart within its two minutes ends it (the ticket stays "Removed", without its
  button).
- The delete check runs where the RUNNER sends; the PC's Send now does not run it (§21.57.6).
- An edited voice note's caption is still ignored (§21.57.9).

#### 21.57.14 As built: where it differs from the design, and how it was checked

Where the code differs from the design the user approved (474a16091), and why:

1. **A voice note's 🎤 echo is not its ticket.** A voice note gets a regular reply ticket, as a typed message does; the echo
   stays the transcript. A ❌ or ➕ reply to the echo still acts on the note (`_voiceEchoNotes`). Why: the echo is posted
   once, by the voice lane, before the prompt is queued; making it the ticket would have meant re-routing the voice lane
   through the ticket code for no visible gain.
2. **➕ is always the bot's post** ("👤 You · HH:MM · ➕ again"), never the user's own message through the secretary
   (§21.11.4). Why: the ticket needs buttons, and a message sent as the user can carry none; one shape keeps the post and
   its ticket the same message.
3. **No `· ↩ back` mark after an Undo, and `· 🔗 N messages` instead of `· 🔗 with 2️⃣`** after a merge: an Undo puts
   the prompt back where it was, which its number already says, and a merged prompt's parts are counted, not named by a
   place that moves.
4. **The button data is `pq:<verb>:<the full prompt id>`**, not `q:` with the id's first 12 hex characters: `q:` is the
   question card's (§21.30), and the full id is still 52 bytes, under Telegram's 64.
5. **A /clear's old conversation's tickets show 🗑 Delete only**, without "➕ queue it here": a ➕ reply to the message does
   that already (§21.57.8).
6. **An edited voice note's caption is not read** (§21.57.9 fix 2): an edited note is still ignored, as before.

How it was checked (nothing built, no live test):

- **The m5 harness** (`run-m5-tests.bat`, compiled and run in an isolated copy with its own scratch profile): 13,536 checks,
  3 failures — the known `TestTaskbarBadge` three (they fail at HEAD too).
- **A syntax-only compile** (`cl /Zs`) with the command lines a clean Release build recorded (the app's `/W3 /WX` and its
  `/we` list; the CLI's `/W4 /WX`; the precompiled-header units against that build's PCH) of every changed unit and every
  unit that includes `Messaging.h`: `Messaging.Queue.cpp`, `Messaging.cpp`, `Messaging.Inbound.cpp`,
  `Messaging.Voice.cpp`, `Messaging.Btw.cpp`, `Messaging.Files.cpp`, `Messaging.Menus.cpp`, `Messaging.Questions.cpp`,
  `Messaging.Status.cpp`, `MessagingSearchBridge.cpp`, `Persistence.cpp`, `Scheduler.cpp`, `SessionRegistry.cpp`,
  `AgentManagerContent.Settings.cpp`, `TerminalPage.AgentEngine.cpp`, `TerminalPage.AgentSessions.cpp`,
  `TerminalPage.AgentObserver.cpp`, `TabManagement.cpp`, and the CLI's `ClaudeSpawn.cpp`, `Persistence.cpp`,
  `SessionRegistry.cpp`. Each passed, and an error planted in a copy of `Messaging.Queue.cpp` and of `TabManagement.cpp`
  failed (the method can fail).
- **A scan of the added lines** for raw non-ASCII characters in string literals and narrow literals with a code past 0xFF:
  none added.

**Check after the build** (the dev bot):
1. **Tickets and Move Up.** In a running session, send two messages. Each gets a reply ticket with its buttons:
   "1️⃣ Queued · waits for the running turn" and "2️⃣ Queued · after 1️⃣". ⏫ Move Up on 2️⃣ swaps the numbers.
2. **Merge.** 🔗 Merge ↑ on 2️⃣ shows the preview, with the second text on a new line.
   - ✅ turns the ticket into "🔗 Merged into 1️⃣" and puts 🤝 on the second message.
   - When the turn ends: ONE "📤 sent from the queue" line with both lines, and 🫡 on both messages.
3. **Steer.** ⚡ Steer on a ticket mid-turn shows ⚡, then 👨‍💻 within seconds, and the ticket goes.
4. **Delete and Undo.** 🗑 Delete shows "Removed" with ↩ Undo, and the ✍ is gone. Undo within 2 minutes brings it back as
   1️⃣; after 2 minutes the button is gone.
5. **The ❌ and ➕ replies.**
   - Reply ❌ to a waiting voice note (and, another time, to its 🎤 echo): it is removed, and the ❌ reply is deleted.
   - Reply ➕ to an old message: the bot posts "👤 You · … · ➕ again" below, and it is queued; the post carries the
     ticket's line and buttons while it waits.
6. **Deleting a message.** Delete a waiting message in Telegram. When its turn comes it is left out (`hooks.log`), and the
   next one goes.
7. **An edit into a command.** Edit a waiting message into `/exit`: refused with the leaves-the-tab line, and the queued
   text is unchanged.
8. **A left-over message.** Deactivate a tab that holds a waiting message, with its runner Paused, then reactivate it.
   - The message waits: "waits for the runner (Paused)".
   - Turn the runner to Auto: it goes after 40 s.
   - A NEW message goes first.
9. **A restart.** Restart Agentmaster with a ticket up. After the restart it is still edited and deleted as its prompt
   moves.

### 21.58 Timed picks: the wizard's model and window kept for a while (⏱), and the AI title line (2026-11-17; in production since 0.8.0.16, `w20261117-2`; 1 week and 1 month added 2026-12-13, §21.58.1, NOT BUILT — no purge needed)

> The user's request (2026-11-17): "the dialogue in which you create, has the model picking and has the window picking. I want
> these two to be somehow allowed to be set to default value for a certain amount of time. So let's say I want always for the
> next 24 hours or the 6 hours or the 16 hours and so on, couple of other layers. I want to set all the picks for new sessions
> to be Opus 5.5 which is the default, but I can also pick obviously any other model for the next period of time. The point of
> this feature is not to permanently disable or auto pick a certain answer but to actually, for a certain amount of time, allow
> flowing creation. Now the second part beyond model picking is the window picking. I think that one should be automatically
> picking the last location a session has been created in that working directory" (the message was cut off there).
>
> Decided with the user the same day (an HTML question): the window rule is **the folder's newest open tab** (the window
> step's ⭐ Default); the timers are a **⏱ row on each step** (model and window timed separately); the lengths are **Once · 1 h ·
> 3 h · 6 h · 16 h · 24 h · 3 days**. The same request asked for AI titles: [AI_TITLES.md](AI_TITLES.md) (on by default for
> sessions the phone starts).
>
> The user's addition (2026-12-13, dictated): "when we create a new session and it asks me how many, what agent to use and
> what window to pick, we have three days, one day, remember, I need a one week and a one month, remember, in addition" — read
> as the ⏱ chips of the model and window steps: **1 week** and **1 month** (30 days) at the row's end, four chips to a row as
> before (the owner's pick of 2026-12-14): §21.58.1.

**What the user sees.**

| Where | What changes |
|---|---|
| The model step (§21.25.3) | Under the models, above ◀ Back / ✖ Cancel, three rows of chips, four to a row: [⏱ Once] [1 h] [3 h] [6 h] / [16 h] [24 h] [3 days] [1 week] / [1 month] (alone, full width; §21.58.1); the chosen one carries ✓. A line says what they do ("Tap a time first to keep the model you pick next for every new session — this step is then skipped"; with a chip: "**6 h**: the model you pick now is kept for every new session for 6 h"). A chip only ARMS the next choice: the model tapped (Default included), a preset, ✏ Specify…'s typed id or `/model <id>` is then kept. The chip goes back to Once once used. |
| The model-id step | While a chip is chosen: "**6 h**: the id you send is kept for every new session for 6 h". |
| The window step (§21.25.4) | The same chips under 🔄 Refresh once the windows are listed. A window tapped (or typed) with a chip opens THIS session there; for that long after it, new sessions skip the step and open next to their folder's newest tab (the step's ⭐ Default). |
| The folder step | While a timer runs, a line leads the step: "⏱ **Timed picks on**: model **Opus 5.5** (5h12m left) · window by folder (2h left). Pick a folder and the session opens right away." (or "Timed model …" / "Timed window …" alone), and a row [⏹ Stop timed model] [⏹ Stop timed window] (the running ones) sits above ✖ Cancel. |
| The "🚀 Opening …" line | What a timer picked carries ⏱: "… · Opus 5.5 ⏱ · window 2 ⏱, next to “beta”…" (a timed Default is named "Default ⏱"; a tapped Default stays unnamed, as before), with the ⏹ buttons of the timers that picked it under the line. |
| The folder step's title line (AI_TITLES.md) | While `aiTitleTelegramSessions` is on, an unnamed thread reads "Its title: named by AI from your first message — rename this thread to choose it yourself." |

**The rules.**
- **The bot's timers** (`MessagingNewThreadWizard.h` `NewThreadAutoPicks`, `MessagingService::_autoPicks` under `_mtx`): the
  model's (`modelTarget` / `modelLabel` until `modelUntilMs`) and the window's (`windowUntilMs`). One per bot, not per thread: a
  timer set in one thread drives every thread opened after it, until it runs out or ⏹ ends it. A newer timed choice replaces a
  running one. Persisted with the state file (`MessagingState::newThreadAutoPicks`, only RUNNING timers, no key while none
  runs; restored at `_start`), and volatile for the older-writer repair, so a stopped timer never comes back from the shadow. A
  file can shorten a timer, never make it run past the longest chip (1 month, 30 days, from its setting:
  `NewThreadAutoPicksFromJson`; a `static_assert` holds `kNewThreadTimerMaxMs` to the table's longest chip).
- **The model step skipped** (`ApplyNewThreadModelTimer`, called by `_enterNewThreadModelStep(…, true)` when a FOLDER was just
  chosen — a list pick, a typed path, a made folder): while the model timer runs, the kept model is chosen at once
  (`NewThreadWizard::modelTimed`), named as the menu names it now, and the windows are asked next. A model id launches always;
  a kept PRESET the menu no longer has ends the timer (logged), and the step asks with the reason on top.
- **The window step skipped** (`ApplyNewThreadWindowsTimed` at the census answer): the step's own rules come first (one window or
  none skips it as before; after a refused launch it must ask); when it would show its list and the window timer runs, its ⭐
  Default is taken — the window of the newest open tab working in the folder, right after that tab (`BuildNewThreadWindowPlan`;
  no such tab: the window used last) — and marked `windowTimed`. The service shows no "looking at the open windows…" render
  then (`NewThreadWindowTimerWillPick`): the launch follows the answer at once and deletes the picker.
- **A refusal is never retried by a timer.** `ReturnNewThreadToStep` sets `NewThreadWizard::autoPicksOff`: a thread whose launch
  did not go through asks every step from then on, and its folder step says "The timed picks are paused for this thread".
- **⏹ works from any message**: `_onNewThreadAction` takes `StopModelAuto` / `StopWindowAuto` before it looks for the thread's
  wizard (`NewThreadStepTakes` takes them at every step), so the ⏹ under a "🚀 Opening …" line works after its thread became
  the session's topic. The toast says the next session asks again; a thread that still has its wizard renders again.
- **The ➕ message** (§21.25.9) is posted at the first render of an active step: with only the model step timed it appears at the
  window step; with both timed the session opens without it (add folders with `/add-dir` in the session).
- **Buttons**: `nt:mt:<i>` / `nt:wt:<i>` (a chip; an index past the row is stale), `nt:xm` / `nt:xw` (⏹).
- **Not covered**: the paths with no wizard — a session topic's `/newsession` / `/forksession` and 🔎 Search's `/newsession
  <folder>` (§21.21) — take no timer (they ask no model or window either). A wizard restored at its model step after a restart
  asks (the timer acts only on the way forward from a folder choice).

**The code.** `MessagingNewThread.h`: the four kinds, their data and parse; `BuildNewThreadPickerHtml`'s `aiTitle`.
`MessagingNewThreadWizard.h`: the timer table (`kNewThreadTimers`, `NewThreadTimerMs` / `NewThreadTimerLabel`),
`NewThreadAutoPicks` and its helpers and JSON, the wizard's `modelTimer` / `windowTimer` / `modelTimed` / `windowTimed` /
`autoPicksOff` (persisted with the record), `NewThreadOutcome`'s `modelTimerMs` / `timedModelTarget` / `timedModelLabel` /
`windowTimerMs` / `StopTimer`, `TakeNewThreadModelTimer` / `TakeNewThreadWindowTimer`, `ApplyNewThreadModelTimer`,
`NewThreadWindowTimerWillPick`, `ApplyNewThreadWindowsTimed`, `BuildNewThreadTimerStopRows`, `NewThreadViewContext` and the
3-argument `BuildNewThreadView`, the launch line's ⏱. `MessagingModels.h`: `MessagingState::newThreadAutoPicks`. `Messaging.cpp`:
the restore at `_start`, the save, the volatile entry, `Apply`'s `_aiTitleTelegram`. `Messaging.Inbound.cpp`: the render's
context, the ⏹ route, `_applyNewThreadOutcome` (a timed choice starts its timer, `StopTimer`, `EnterModel`'s timed skip),
`_checkNewThreadFolder` / `_createNewThreadFolder`, `_enterNewThreadModelStep`, `_collectNewThreadWindows`,
`_applyNewThreadWindows`, `_launchNewThread`'s ⏹ under the line.

**Logs.** `[msg] timed picks: model "<label>" (<target>) is kept for every new session for 6h (set in thread N)`, `… the
window step is skipped for 3h …`, `… the model timer was stopped (⏹ in thread N)`, `[msg] new thread N: model "<label>" taken by
the timed pick (5h12m left); the model step is skipped`, `… the timed model @x is no longer in the menu; its timer is stopped`,
`… K window(s) answered, default window D; the timed pick takes the default window`, `[msg] timed picks restored: …` at a start;
`[nav] remote telegram timed-pick model|window|stop …` and `[nav] remote telegram new-thread N timed model <target>`.

**Tests.** `tests_messaging_newthread.cpp` → `TestMessagingNewThreadWizard` W17: the buttons and their parse; the timer table;
the timers' start, length, Once, round trip, a timer that ran out, a garbled file bounded, prune, stop, the state file; the model
step's chips, the tick, a tapped / Default / typed choice with a chip, a chip past the row or on the wrong step; the model timer
at the step's entry (the menu's label, a timer that ran out, a thread's timers off, a preset gone, a typed id); the window step's
chips, a tapped and a typed window with a chip, the timer taking the default (its anchor), a timer that ran out, a step that must
ask, timers off, one window; the launch line's marks; the folder step's three lines and ⏹ rows and its paused line; ⏹ at any
step; the AI title line; the refusal latch; the wizard's new fields' round trip; the 1 week and 1 month chips (§21.58.1).

**Check after the build** (dev, with the bot, two windows):
1. Open a new thread, pick a folder, tap [6 h], then a model: the window step comes; the folder step of the NEXT thread shows
   "⏱ Timed model …" and [⏹ Stop timed model]. Pick a folder there: the model step is skipped, and the 🚀 line says "Opus 5.5 ⏱"
   with ⏹ under it.
2. At a window step tap [3 h], then a window: the next thread's folder pick launches at once next to the folder's newest tab
   ("window N ⏱"); with both timers on, no "looking at the open windows…" flashes.
3. Tap ⏹ on a 🚀 line after its session is up: the toast says the step asks again, and the next thread asks.
4. Close the window the timer would pick while a timer runs: the launch goes to the folder's newest tab in the windows still
   open; refuse a launch (a preset that cannot start): the wizard comes back and asks every step ("paused for this thread").
5. Restart Agentmaster with a timer running: it still runs (`[msg] timed picks restored`).

#### 21.58.1 1 week and 1 month (2026-12-13; NOT BUILT — no purge needed: constants of one header, no member changed)

**The request** (2026-12-13, dictated): "when we create a new session and it asks me how many, what agent to use and what window
to pick, we have three days, one day, remember, I need a one week and a one month, remember, in addition."

**The decision** (2026-12-14, an HTML question with a 412-dp phone mock of the model step per layout). Nine chips no longer fit
the old two rows. Measured in headless Edge with Telegram for Android's button model (15 px labels, 5 px between buttons, a label
cut 10 px short of its button; Segoe UI standing in for Roboto), whichever chip is chosen:

| Layout | Rows | Labels cut, 412-dp phone | Labels cut, 360-dp phone |
|---|---|---|---|
| 3 rows of 3 (my recommendation) | 3 | none | none |
| **4 per row, today's rule (the owner's pick)** | 3: 4 / 4 / 1 | none | a chosen "✓ 3 days" or "✓ 1 week" |
| 2 rows, 4 + 5 | 2 | "1 month" | 3–4 |

The owner kept the row's own rule, so `detail::NewThreadTimerRows` is unchanged: [⏱ Once] [1 h] [3 h] [6 h] / [16 h] [24 h]
[3 days] [1 week] / [1 month], 1 month alone on a full-width third row, on the model step and the window step alike.

**What changed** (`MessagingNewThreadWizard.h`):
- `kNewThreadTimers` gained `{ L"1 week", 7 days }` and `{ L"1 month", 30 days }` at its END (indexes 7 and 8): a chip's button
  (`nt:mt:<i>` / `nt:wt:<i>`) and a saved wizard (`NewThreadWizard::modelTimer` / `windowTimer`) carry the index, so every
  older button and file still names the same length.
- **1 month is a fixed 30 days**, a constant like every chip; the folder step's line counts it down as "29d23h left"
  (`TgShortSpan`).
- `kNewThreadTimerMaxMs` went from 3 days to 30 days: it bounds a timer when it is set (`SetNewThreadModelTimer` /
  `SetNewThreadWindowTimer`) and when a state file is read back (`NewThreadAutoPicksFromJson`). A `static_assert` against
  `NewThreadLongestTimerMs()` now fails the build if the cap and the longest chip ever part again: left at 3 days, the cap
  would have cut a 1-week or 1-month timer to 3 days without a word.

**Builds that differ.** A build without this change knows seven chips. A 1 week / 1 month button it receives (a message posted
by a newer build) reads as stale ("an index past the row"), and a 1 week / 1 month timer in `state.json` is cut to ITS longest
chip, 3 days from the timer's setting — never longer, so a downgrade cannot keep a timer past what that build offers.

**Tests** (W17): the table (nine chips, the two new lengths and labels, index 9 past the row), the cap = the longest chip =
30 days, a 1-month and a 1-week timer running exactly their length and keeping their ends through the state file, a garbled
file (400 days) still cut to the cap, the model step's nine chips in rows of 4 / 4 / 1 with 1 month alone, the 1 month chip
arming the model step and a model tapped with it kept for 30 days, the window step's 1 week chip keeping its rule for 7 days,
the folder step reading "29d23h left" and "6d23h left" an hour in, and a wizard saved with chips 8 and 7 armed reading them back.

**Check after the build** (dev, with the bot):
1. A new thread's model step shows three chip rows: [⏱ Once] [1 h] [3 h] [6 h] / [16 h] [24 h] [3 days] [1 week] / [1 month].
2. Tap [1 month], then a model: the next thread's folder step reads "⏱ Timed model: … (29d23h left)", and its model step is
   skipped.
3. At a window step tap [1 week], then a window: the next thread's folder step reads "… window by folder (6d23h left)".
4. Restart Agentmaster with the 1-month timer running: it still runs with the same end (`[msg] timed picks restored`).

### 21.59 The session's NOTE on the card: shown under the title, edited from ⚙️ Session → 🗒️ Note ▸ and /note (2026-11-18; NOT BUILT — the next build must purge: `MessagingModels.h`'s `CardExtras`, `CardButtonFacts` and `CardPage` and `Messaging.h`'s `MessagingService` changed)

> The user's request (2026-11-18): "We need note in telegram bottom pinned message and through cog icon we can edit the note
> and such". The note is the PC's session note ([SESSION_NOTES.md](SESSION_NOTES.md): the session store's `note` key, written
> from the tab menu's "Set Note… (F3)"), so the phone and the PC read and write one text.
>
> Decided with the user the same day, on Telegram-style mockups (an HTML question; `scratchpad/tg-notes/`): the note sits
> **under the card's title** (an expandable quote); the cog's page gets a **🗒️ Note ▸ page**; the text comes as **"Reply or
> next message"**, the user's comment "with expiration msg"; the extras **➕ Add a line**, **/note** and **a line when the PC
> changes it** (not picked: ↩ Undo after Remove).

**What the user sees.**
- **The card** shows the note right under its title, where the PC's hover card shows it: `🗒️ <the note>` in an EXPANDABLE quote
  (`CardNoteBlockHtml`), so a short note shows whole and a long one folds after about three lines until it is tapped. The card
  carries the first 1,000 characters (`kCardNoteMaxChars`; the card is a status message within Telegram's 4,096); a longer
  note ends with "…" and "/note shows all of it". An un-noted card's text is exactly what it was, so no card is edited because
  this build came. The `/status` copy of the card shows the note too.
- **⚙️ Session** gets **🗒️ Note ▸** in the free half of 📜 All Screen ▸'s row (no existing button moves), opening the NOTE
  page on the same card: **✏️ Edit note · ➕ Add a line / 🗑 Remove note / ◀ Back** for a session with a note, **✏️ Write a note /
  ◀ Back** for one without; while a note prompt waits, **✖️ Cancel the prompt** comes first. **🗑 Remove note** asks once more on
  the card (**🗑️ Yes, remove the note / ◀ Keep it**): with no ↩ Undo, a stray tap must not lose the note in one step.
- **The NOTE PROMPT** (✏️ / ➕): the bot posts "🗒️ New note" (or "Write a note", or "➕ Add a line to the note") with the title
  row, "Send it now — your next message here, or a reply to this one, until 14:11. ❌ cancels." and, for ✏️ on a noted session,
  the note in a code block a phone copies with one tap (to paste and change: Telegram cannot pre-fill the input box) — while
  the prompt stays ONE message (`kNotePromptCopyMaxChars`, 3,400 characters of the escaped note: the prompt's ForceReply, the
  id its window records and the message its end deletes are one message's, and a text past Telegram's 4,096 goes out as
  several); a longer note is named with its length, "/note shows it, and ➕ Add a line adds to it". It goes with ForceReply,
  so the phone opens its reply box under it (placeholder "The new note" / "The line to add"); the toast says the same. For
  **five minutes** (`kNoteWindowMs`) the user's NEXT message in the topic — or a reply to the prompt — is the note: ✏️
  replaces it, ➕ adds the text on a line of its own. The message gets 👌, the prompt goes, the card shows the new note. A
  note past 5,000 characters (`kMaxSessionNoteLength`, 2,000 until the user's "Increase from 2k to 5k" of 2026-11-19) is
  cut, and a reply says so; one Telegram message carries at most 4,096, so only ➕ Add a line can get there.
- **The expiration message** (the user's "with expiration msg"): a prompt nothing answered in five minutes ends — its message
  goes, and a new silent message says "⌛ Note prompt expired · 14:11 … No note came in time: the note is unchanged, and your
  messages go to Claude again. ⚙️ Session → 🗒️ Note ▸ asks again." (a new message, because an edit of the prompt would not be
  noticed).
- **/note** (in the "/" menu and the topic's help): bare = the whole note with its edit time; `/note <text>` writes it,
  `/note + <text>` adds a line, `/note -` (or a dash a phone made of it) removes it; 👌 on the command when it wrote. An open
  prompt ends when /note writes.
- **A change at the PC** (the editor in any window, F3): the topic gets a silent "🗒️ Note changed at the PC" with the note's
  first line, or "🗒️ Note removed at the PC", and the card shows the new note.

**The prompt's rules** (`DecideNoteWindowMessage`, MessagingNote.h; checked FIRST in `_handleTopicMessage`, before /btw, the
queue's gestures and a question card's text, because the user asked to write and is writing):
- a reply to the prompt is the note whatever its date (the clearest answer); a ❌ (the queue's X vocabulary,
  `ClassifyQueueReply`) as that reply, or alone, cancels the prompt (👌 on it);
- every /command keeps its meaning (`/note <text>` writes the note itself; /status, /steer, /cc still work);
- a ❌ / ➕ reply to ANOTHER message is the queue's gesture (§21.57.7), never the note;
- any other message counts when it was SENT inside the window (its own `date`, 5 s of slack for the two clocks), so a voice
  note spoken in time still counts when its transcript comes later; "btw …" is the note, not a side question;
- a message a new thread held, and one with no text (a sticker, a bare photo), are never the note;
- one message takes the window: the claim ends it by its `seq` before anything is written, so a voice transcript (tick
  thread) and a typed message (poll thread) decided at once cannot both write.
- **The expiry** (`DecideNoteWindowTick`, the service's tick): past the five minutes the prompt ends — unless a voice note of
  the topic, sent inside the window, is still in its transcription lane: then up to three more minutes
  (`kNoteWindowVoiceGraceMs`).

**How it works** (Messaging.Note.cpp):
- **The note the cards show** is a cache (`_notesShown`, under the leaf lock `_notesMtx`): read from the store at a session's
  first card, then kept true by the tick's **epoch pass** — when `SessionNotesEpoch()` moved (every write that changed a note,
  by either side), every topic's note is read again (`ClassifyNoteChange`): a first sight is shown silently, a change refreshes
  the card, and a change the service did not make posts the PC-change line. The epoch is recorded only after a whole pass. A
  quiet tick reads no file.
- **The one writer** (`_writeSessionNote`): the shown note is recorded FIRST, then `SetSessionNote` (normalized, stamped,
  `AtomicWriteUtf8`, which refuses an unreadable record, Rule #16), then the card is refreshed at an answer's priority — so the
  epoch pass reads the service's own write as no change. A refused write puts the shown note back and says so in the topic
  ("The note could not be saved…"); the words are still in the user's message.
- **The window** (`_noteWindows`, one per session, in memory: a restart forgets it): opened by ✏️ / ➕ (a second tap replaces
  the first; its prompt goes), ended by its text, ✖ / ❌, /note or the expiry (`_endNotePrompt`, by `seq`). The prompt is
  posted outside the sticky card's clock (the question card's ✍️ recipe); a prompt whose post is answered after its window
  ended is deleted at once.
- **The card**: `CardExtras::noteText` (the cache) → `CardNoteBlockHtml` right after the title token in `BuildCardText`;
  `CardButtonFacts::hasNote` / `notePromptOpen` are set by `_cardMarkupFor` (the service's facts, like the picture button);
  `CardPage::Note` / `NoteRemove`; the verbs `note`, `noteedit`, `noteadd`, `noterm`, `notermok`, `notecancel` (the longest,
  `c:notecancel:` + 36, is 49 bytes). A tap acts on the sticky card's OWNER (a /clear moves the card to the tab's next
  session). The quote passes the rich converter whole (`<blockquote expandable>` through, its line breaks as `<br>`).
- `NormalizeSessionNote(raw, &wasCut)` reports a cut (the Telegram side did not see the text typed).
- Claude Code 2.1.322 has no /note or /notes (its command table, checked 2026-11-18), so `note` in `kAgentmasterCommands`
  hides nothing.
- **Logs**: `[msg] <sid8> note written, N chars (prompt|/note|remove)` (the size, never the text), `… note prompt opened (edit,
  until 14:11)` / `ended (written|cancelled|expired)`, `… note changed at the PC: the topic is told`; `[nav] remote telegram
  note-prompt <sid8> edit|add|-> …`, `… note <sid8> -> written|removed`, `… /note <sid8> -> shown|written|line added|removed`,
  `card-page <sid8> note|note-remove`.

**Checked without a build:** `tests_messaging_note.cpp` (`TestMessagingNote`: the window's every verdict and its slack, the
expiry and the voice wait, /note's reading, the composed note, the change verdict, the texts' escaping and row markers, the
card's block, its cap and surrogate safety, its place under the title, the un-noted card unchanged, the Note pages and their
data) and `tests_messaging_card.cpp` (the Session page's All Screen row now holds 🗒️ Note ▸; every page × note fact within 64
bytes, two buttons a row) - the m5 harness compiled and run from a Q: scratch folder with a scratch profile: 14,347 checks, the
only failures the 3 known TaskbarBadge ones (the baseline). `cl /Zs` with the app's own flags (a clean worktree build's recorded
command lines): `SessionStore.cpp`, every `Messaging*.cpp` (the new `Messaging.Note.cpp`, `Messaging.Btw.cpp` and
`Messaging.Queue.cpp` on `Messaging.Questions.cpp`'s line), `MessagingSearchBridge.cpp` and `TerminalPage.AgentMessaging.cpp`
pass with no warning; a `static_assert` planted in `_noteTick` fails with exactly C2338 at its line. Nothing in Telegram itself
can be checked without a build: the list below is owed.

**Checks after the build** (the dev bot):
1. A noted session's card shows the note under its title, folded when long; an un-noted card did not change.
2. ⚙️ Session → 🗒️ Note ▸ → ✏️ Edit note: the prompt comes with the note to copy, the phone's reply box opens; send a plain
   message: 👌, the prompt goes, the card shows it; the PC's tab hover card and side-panel glyph show it within seconds.
3. ➕ Add a line, then a reply to the prompt: the line is added under the note. A ❌ cancels; ✖️ Cancel the prompt cancels.
4. Let a prompt expire: the expiration message comes, and the next message goes to Claude.
5. 🗑 Remove note → 🗑️ Yes, remove the note: the card loses the note; ◀ Keep it keeps it.
6. /note, /note text, /note + text, /note - — /note of a 4,500-character note answers it whole (one rich message, or two
   classic ones when the rich form is off or refused); ➕ Add a line that takes
   a note past 5,000 characters: cut, and said; ✏️ Edit note on a note past 3,400: the prompt names its length and /note.
7. Change the note at the PC (F3): the topic gets "Note changed at the PC" and the card follows.
8. A voice note as the note's text, sent in the window: its transcript becomes the note.

### 21.60 The conversation hold in Telegram: a tab that waits says so, and ▶ Start anyway starts it (2026-11-23; NOT BUILT — the next build must purge: `Messaging.h`'s `MessagingService` gained a member)

> The user's pick (2026-11-23): "Hold the tab (every start)" — a managed tab never starts a second claude on a conversation
> a live claude already runs; the tab shows a notice and waits ([OBSERVER.md](OBSERVER.md) §22) — with "Also make sure
> telegram supports this". A phone user who sends a prompt to such a session would otherwise see nothing happen: the tab
> never starts its claude, so the prompt only waits.

**What the user sees.**
- **One notice per hold** in the session's topic, posted when the tab starts waiting (within a tick): "⏸️ **Waiting: this
  conversation is already running in another claude**", the session's title row (§21.54), then "pid 94804, started 08:45:30,
  in `K:\source\Gym.NET`. Two agents in one conversation would repeat each other's work, so its tab waits, and starts by
  itself when that claude ends. A prompt sent now waits in the queue until then." (`ConversationHoldNoticeHtml`,
  MessagingHold.h; what the gate could not tell is left out).
- **▶ Start anyway** under it. A tap starts the tab's claude within a second, beside the other claude. The toast names the
  outcome (`ConversationHoldStartAnywayToast`):
  - "▶ Starting it here anyway: two claudes work in this conversation until one of them ends.";
  - "It is not waiting any more: its tab started, or closed." (the hold ended before the tap);
  - "The tab could not be told to start (hooks.log says why).".
- **A prompt** sent meanwhile is queued as usual and goes when the tab's claude starts (whichever way the hold ends).
  Every way into the box (the queue, `/steer`, `/enter`) reads claude's own input box first, and a waiting tab draws none.
- **A Telegram action that starts the tab** (a message to a dormant session, ▶ Reactivate, 🔄 Restart Session, a resume) leads
  to the same notice when the conversation is held.

**How it works** (Messaging.Hold.cpp; the words in MessagingHold.h, the files in ConversationHold.h). The gate and the
bot meet only through two files, so the button works whichever window hosts the tab, even while that window's UI thread
is busy.
- **The tick's hold pass** (`_holdTick`, right after the note pass) lists `<profile>\conversation-hold\*.held`. Each file
  is a waiting gate, written by the gate itself with its own process id (`gatePid`) and the holder's pid, start and folder.
  For each file:
  - a name not in claude's id form is skipped;
  - a torn file is read again next tick;
  - a file whose gate process is gone (its tab closed mid-wait, so its `finally` never ran) is deleted;
  - otherwise the notice is posted in the session's topic: ONCE per waiting gate, keyed by (session, `gatePid`) in
    `_holdNoticesPosted`, the tick thread's own map. A later hold of the same conversation (another gate process) is
    told again, and a session with no topic (an idle one) is looked at again next tick.
- **The button** is `c:holdgo:<session id>` (`kCardVerbStartAnyway`, 45 bytes). It is routed BEFORE the card verbs'
  registry lookup, because it needs no record. It is stateless: `_startHeldAnyway` reads the HELD file AT the tap. Only
  while that gate's process lives does it write the GO file `<id>.go`, holding that process id alone
  (`ConversationHoldGoFileText`), atomically (a temp file, then a move over the target). The gate reads the file every
  quarter second, starts claude only for its own id, and deletes the file.
- Nothing in the bot asks a window, and no window asks the bot: the tab's PowerShell writes and deletes the HELD file
  and reads the GO file.

**Logs:** `[msg] <sid8> conversation hold: notice posted (its tab waits; a live claude, pid N, runs the conversation; gate
process M)`, `… a stale HELD file removed (its gate process M ended)`, `… Start anyway could not write the GO file
(Windows error E)`; `[nav] remote telegram start-anyway <sid8> -> started (gate process M) | not waiting | failed`. The
gate's own `[conv-hold]` lines are OBSERVER.md §22f.

**Checked without a build:**
- `TestConversationHoldTelegram` (tests_messaging_card.cpp) covers:
  - the notice: the header line, the title row marker on line 2, the holder escaped, what is unknown left out;
  - the button's card data, within Telegram's 64 bytes, and its label;
  - the three toasts, each within a tap toast's length.
- `TestConversationHold` (tests_spawn_sched.cpp) covers the HELD parser and the GO file's text.
- `tools/conversation-hold-probe` checks the GO file against the real gate: a GO file for another process is ignored,
  and one for the gate starts it and is consumed.
- The m5 harness, compiled and run from a Q: scratch copy with a scratch profile: 14,812 checks; the only failures are
  the 3 known TaskbarBadge ones.
- `cl /Zs` with the app's own flags passes for `Messaging.Hold.cpp` (on `Messaging.Status.cpp`'s line), `Messaging.cpp`
  and `Messaging.Inbound.cpp`. A planted `static_assert` fails with C2338.

**Checks after the build** (the dev bot):
1. Resume a session in a tab while a plain-terminal claude runs its conversation: the topic gets the notice once (not
   again at the next ticks).
2. ▶ Start anyway: the tab's claude starts within a second; the toast says so. A second tap: "not waiting any more".
3. Close the waiting tab: its HELD file goes at the next tick (`a stale HELD file removed`).
4. A prompt sent to the waiting session waits, and goes once the plain claude is closed (the tab starts by itself).

### 21.61 ⏎ Enter on the card: the raw Enter key beside ⎋ Esc (2026-11-25; NOT BUILT — the next build must purge: `Messaging.h`'s `MessagingService` gained a member)

> The user's request (2026-11-25): "On telegram, we have Esc integration that clicking sends Esc to the terminal window. Can we
> also have Enter next to Esc that does same but for enter".
>
> The user's picks the same day, from a page that showed each choice on the card with what a tap would do:
> - **"The raw key, exactly like Esc".** The other three choices were guarded: `/enter`'s path (press only on a prompt in the
>   box, §21.47), the same shown only while the card shows an unsent prompt, and a press that picked a dialog's option only on a
>   second tap.
> - **"Esc + Enter, Deactivate below".** The other choice was one row of three.

**What the user sees.** ⚙️ Session's page ends with `[⎋ Esc] [⏎ Enter]`, then `[🌙 Deactivate]` on a row of its own, then `[◀
Back]`. ⏎ Enter shows wherever ⎋ Esc does: a Claude session whose claude reads keys, an adopted one included. It never shows on
Main, on a parked tab, on an exited claude or on Codex. A tap writes ONE Enter at once, with no question, whatever the screen
shows, exactly as the key at the PC:
- a prompt sitting in the box is submitted; while a turn runs, Claude Code takes it in at the turn's next step;
- an open menu or dialog gets its HIGHLIGHTED option picked. That includes a permission prompt, a plan, an `AskUserQuestion`
  and a picker: the user's choice, which answers them from the phone (SPEC.md §12.4 and its gap G7 now say so);
- an empty box gets whatever Claude Code's own Enter does there.

**The toast says what the key met**, because the user cannot see the PC's screen when tapping, and a card can be seconds old.
The window reads the input box right before it writes, ONLY for the toast; the read never decides whether the key goes. The
prompt or the option is quoted by its first line, cut to 60 characters without splitting a surrogate pair
(`RemoteEnterKeyQuote`):
- "⏎ Enter pressed on the prompt in its box: «fix the drag crash»." — and while a turn ran: "… — a turn was running, so Claude
  Code takes it in at its next step.";
- "⏎ Enter pressed into the menu or dialog on its screen: as at the PC, it picks the highlighted option «1. Yes, allow
  once»." (the option read by `/enter`'s `FocusedMenuOption`; "… it picks the option it highlights." when none could be read);
- "⏎ Enter pressed. Its input box held no typed prompt." (a dim suggestion reads as empty; the toast claims nothing about it);
- no input box on the screen, and a screen that could not be read first ("… 🖼 Screen Image shows the screen now.").

Each refusal writes nothing and names its reason. The toasts are `RemoteEnterKeyOutcomeText`, all within 190 units:
- **Esc's own refusals:** a closed session, a parked tab or an exited claude, a Codex session, and a box a delivery or a draft
  swap holds ("tap ⏎ Enter again in a few seconds").
- **The conversation hold** (below).
- **The 3 s gap:** "⏎ Enter went a moment ago — one per 3 s, so a double tap never presses twice …".
- **No injector**, and **no window answering** ("… the Enter may not have been pressed.").

**Esc's rules, exactly.** `DecideRemoteEnterKey` repeats `DecideRemoteEsc`'s checks; the m5 suite pins that the two agree on
eleven kinds of session, with the box free and held. Two of those checks matter more for Enter than for Esc:
- **An exited claude (Done) reads not-running.** Its tab may hold the shell that hosted claude, where an Enter would RUN
  whatever the shell's line holds.
- **A held box reads busy.** An Enter between a delivery's keystrokes would submit a half-typed prompt, or the prompt before
  the delivery's own Enter, which the delivery's read-back would then take for its own work.
- The key goes through the session's own injector, never a split's active pane.
- It takes no delivery gate: like Esc it is one key, with no read-back to protect.

**Never into the conversation hold's gate** (§21.60, OBSERVER.md §22). While a held tab waits, its PowerShell gate reads keys,
and an Enter there means "start a second claude on this conversation anyway". That choice belongs to the hold notice's ▶ Start
anyway, or to the PC with the notice on screen, never to a key tapped on a card that may not show the hold at all. So before
it asks any window, the service reads the session's HELD file (`_conversationHoldWaiting`, the test `_startHeldAnyway` uses: the
file parses and its gate process lives). A waiting gate is answered with "Its tab waits while another claude runs this
conversation, and Enter there would start a second claude anyway: ▶ Start anyway on the hold notice does that." Nothing is
written, and the 3 s stamp is not taken.

**Not `/enter`.** `/enter` (§21.47) stays the guarded, typed press: only on a prompt, read back, never into a menu. The card's
key is a separate window action, `press-enter-key` (`kPressEnterKeyAction`), so neither path can run the other's rules. Its card
verb is `enterkey` (`c:enterkey:<id>`, 47 bytes), never `enter`, so nothing reading a callback takes it for the command.
`/enter`'s refusal on a menu now names the button: "… on the card's ⚙️ Session page ⎋ Esc closes a dialog, and ⏎ Enter presses
the key anyway (it picks that option)." The topic's `/help` names both keys.

**The answer** (`BuildRemoteEnterKeyReply` / `ParseRemoteEnterKeyReply`):
- **The format:** `pressed` + LF + what the key met (`prompt` · `empty` · `menu` · `no-box` · `unknown`), then for a prompt or
  a menu one more LF and its text whole; or one of `not-running` · `not-claude` · `busy` alone.
- **Read safely:** an empty, unknown or differently cased word reads as failed with nothing quoted, never as a press. So does
  `held`, the service's own word, which no window sends. A `pressed` whose screen word is missing or unknown stays pressed,
  with what it met unknown: the window did write the key.
- **The button stays busy** until the card shows the outcome, when the key met a prompt (a turn starts, or the unsent line goes)
  or the dialog of a session that Needs approval (it leaves that state): `RemoteEnterKeyAwaitsCard`, §21.28, ≤ 9 s. Otherwise it
  answers at once: on an empty box, a picker at rest or an unread screen nothing on the card changes.

**Where:**
- **The pure half** is `AgentMaster/MessagingSessionControl.h`, ⎋ Esc's and 🌙 Deactivate's header: the action word, the gap,
  the decision, what the key met, the answer and its format, the quote, the toasts, the card's wait.
- **The card** is `MessagingModels.h`: `kCardVerbEnterKey`, and `BuildCardButtonRows`, whose keys row is shown on
  `facts.takesEsc` (no fact of its own, so `CardButtonFacts` keeps its layout).
- **The service** is `Messaging.Inbound.cpp`: `_enterKeyFromCard` (the refusals it can make alone), `_claimEnterKeyPress` /
  `_releaseEnterKeyPress` (the stamp, `MessagingService::_enterKeyPressMs`: a NEW DATA MEMBER, hence the purge),
  `_pressEnterKeyRemote` (the round trip and its no-window guard) and `_onEnterKeyAnswered` (the toast, the card's wait, the
  `[nav]` line). `Messaging.Hold.cpp` has `_conversationHoldWaiting`.
- **The window** is `TerminalPage.AgentMessaging.cpp`: `_RemoteSessionAction`'s `kPressEnterKeyAction` branch (the decision,
  the box read for the toast, the press, the `[enter-key]` line).

**Logs:**
- the service: `[nav] remote telegram enter-key (card) <sid8> -> asked the hosting window`, then `… -> pressed (it met:
  prompt)` (or `menu`, `empty`, `no-box`, `unknown`), `busy`, `not-running`, `not-claude`, `held (its tab waits at the
  conversation hold's gate: nothing typed)`, `repeated (within 3 s of the last Enter)`, `closed`, `no-answer (no window hosts
  its tab)`;
- the window: `[nav] remote session-action press-enter-key <sid8>`, and in hooks.log `[enter-key] <sid8> Telegram's Enter key
  -> pressed (it met a prompt in the input box, chars=N: submitted as at the PC)`, `… (it met a menu or dialog: it picks the
  highlighted option "1. Yes")`, `… -> busy (a delivery or a draft swap holds the input box: nothing typed)`. A prompt's length
  is logged, never its words; a menu's option is named, as `/enter`'s refusal names it.

**Checked without a build** (2026-11-25):
- **m5:** `TestMessagingCard`'s new section 1e (tests_messaging_card.cpp) covers:
  - Enter right of Esc wherever Esc is, on eleven kinds of session, never on Main, with or without 🖼️;
  - the word and the verb, and the 47-byte data;
  - Esc's decision pinned on every kind, the box free and held;
  - what the key met, for every box read;
  - the reply's round trip, the refusals' bare words, the failed readings;
  - the quote: first line, the cap, a surrogate pair at the cut;
  - every toast within 190 units and free of markup, and no refusal claiming a press;
  - the card's wait, and the gap.
  Sections 1 and 1c now pin nine Session rows for a started claude (the keys row, then 🌙 Deactivate alone), and eight for an
  exited claude, a Codex session and an adopted claude. `TestMessagingEnter` adds `/enter`'s word against the new one and the
  menu line's pointer.
- **The harness, isolated:** a `git archive` copy of HEAD plus this change on Q:, with its own scratch profile and TEMP. 14,954
  checks; the only failures are the 3 known `TestTaskbarBadge` ones. HEAD alone, run the same way: 14,924 checks, the same 3.
- **`cl /Zs`** with the Release worktree's recorded lines (`/W3 /WX` + the `/we` list; a PCH rebuilt into scratch, since MSVC
  was updated in place) passes for all 16 units the change reaches: `Messaging.cpp` and its 10 `Messaging.*.cpp` siblings,
  `Engine.cpp`, `MessagingSearchBridge.cpp`, `TerminalPage.AgentEngine.cpp`, `TerminalPage.AgentMessaging.cpp` and
  `AgentManagerContent.Settings.cpp`.
- **Negative controls:** three planted defects fail at exactly their lines — a `static_assert` on the new action word in
  `Messaging.Inbound.cpp` and on the new gap in `Messaging.Hold.cpp` (C2338), and an unknown member in the window's new branch
  (C2039).
- No unit of the CLI (`/W4 /WX`), the EXE or the shim includes a changed header.

**Not changed, still open:**
- **A held tab's first seconds.** A tap within them, before its gate writes the HELD file, is not caught. The gate waits a 3 s
  grace first, and PowerShell takes a moment to start; an Enter written then waits in the console's input, and the gate's key
  loop reads it as Start anyway. A gate that flushed the keys typed before its notice would close this (SPEC.md G21).
- **A key, not a verified action.** The window confirms it WROTE the key; what Claude Code did with it shows on the card (G8).
- **Only the highlighted option.** A dialog's other options need the PC: there is no arrow key on the card.

**Check after the build** (dev, the bot):
1. ⚙️ Session on a waiting session: `[⎋ Esc] [⏎ Enter]`, then `[🌙 Deactivate]` alone, then `[◀ Back]`; on Main no key.
2. Type a prompt into the box at the PC without Enter; ⏎ Enter → the toast quotes it, the turn starts at the PC, the button
   spins until the card shows Running. hooks.log: `[enter-key] <sid8> … it met a prompt in the input box, chars=N`.
3. A permission prompt (Needs approval): ⏎ Enter → "… it picks the highlighted option «1. Yes …»", the tool runs at the PC.
4. A double tap: one Enter only; the second toast is "⏎ Enter went a moment ago …".
5. An empty box: "⏎ Enter pressed. Its input box held no typed prompt."; nothing else happens at the PC.
6. A held tab (§21.60's check 1): ⏎ Enter → the hold toast; the tab keeps waiting (no `tab start released: enter` line).
7. `/enter` on an open dialog: its line names ⏎ Enter; ⏎ Enter then picks the option.

### 21.62 🔁 Restart now and ✋ Stop on the card: the automatic restart's plan (2026-11-25; NOT BUILT — the next build must purge: `MessagingModels.h`'s `CardButtonFacts` gained a member, `SessionModels.h`'s `SessionInfo` and `TerminalPage.h` changed)

> The user's report (2026-11-25): "bd8f5806-dd80-4d2e-8cf4-2354aaf81699 ● API Error: Overloaded — This session got stuck at
> this error but did not self recover, suggest design (use ask html questions) that will self heal from this error by
> restarting". The session had been restarted by itself and healed, but nothing said a restart was coming. Their picks for where
> a waiting restart shows: "Tab badge countdown" (TAB_OVERLAY.md §13l), "Telegram card" (this section), "Toast only at give-up"
> (NOTIFICATIONS.md §10). The restart itself: HOOKS.md *Connection lost mid-response — the automatic restart*, its *Keep healing
> until it works*.

**What the user sees.** While the hosting window plans an automatic restart of a session in Error (the record's transient
`autoRestartDueUnixMs` / `autoRestartHold`, published by `_PublishAutoRestartPlan`; `SessionHasAutoRestartPlan`):
- **the card's text**, under its `⚠ <error>` line (`CardAutoRestartLine`): `🔁 Restarts by itself at 07:00 · try 2 · until
  12:54` (the restart's due time and the series' 6-hour end) while it waits for its time, or `⏸ The automatic restart waits: you
  are typing in its input box · try 2` while a hold keeps it. The line "🔄 Restart Session restarts it …" is left out.
  2026-12-21 (HOOKS.md *Background work at the error — continue in place*): `🔁 Continues by itself at 07:00 · …` when the try
  continues the session in place (the record's `autoRestartInPlace`: its claude still runs background work a restart would
  interrupt);
- **Main's keyboard**: the cog row, then `[🔁 Restart now] [✋ Stop]` on a row of their own, in place of 🔄 Restart Session
  (`BuildCardButtonRows`, `CardButtonFacts::autoRestartPlanned`) — `[🔁 Continue now]` for a continuation in place
  (`CardButtonFacts::autoRestartInPlace`, the same verb; the window answers `continuing`, the toast "🔁 Continuing it now, in
  place - its background work keeps running."). ⚙️ Session's page is unchanged.

Once the plan ends (the restart ran, it healed, the user stopped it, it gave up) the card goes back to 🔄 Restart Session.

**A clock time, never a countdown.** The card is compared and edited by its text, and a countdown would edit every waiting
card of the chat every second (the 2026-10-16 flood `TgClockText` exists for). The plan changes once per step, so the card is
edited once per step.

**A tap.** `c:arnow:<id>` / `c:arstop:<id>` (`kCardVerbAutoRestartNow` / `kCardVerbAutoRestartStop`; 44 and 45 bytes of
Telegram's 64). They are stable data like every card verb: a stale button acts on the CURRENT plan.
1. The service answers alone for a closed session ("This session is closed. …") and for a record with no plan any more ("Nothing
   to do: no automatic restart is planned for it now.").
2. Otherwise it asks the hosting window (`_autoRestartFromCard`, Messaging.Inbound.cpp). The request goes through the
   session-action fan-out (`kAutoRestartNowAction` / `kAutoRestartStopAction`) to `_RemoteSessionAction`, which calls
   `_AutoRestartNow` / `_AutoRestartStop`: the tab badge's own entry points.
3. The window's `AutoRestartControlResultWord` becomes the toast (`AutoRestartControlToast`):
   - 🔁 Restart now: "🔁 Restarting it now, uninterrupted - the card shows how it goes." It skips the rest of the wait. A hold
     still holds the restart: "⏸ Not yet: something at the PC holds the restart (the card says what). It runs once that passes."
     Except a failed sign-in's wait for a sign-in (2026-11-26, HOOKS.md *A failed sign-in*: the card reads `⏸ The automatic
     restart waits: for a sign-in — run /login in any tab …`): Restart now skips it like the wait, and the session restarts.
   - ✋ Stop: "✋ Stopped: the automatic restart leaves this error to you." Nothing restarts, and the PC shows no toast.
   - No window answered: "⚠ The PC did not answer - try again in a moment."

After a Restarting or Stopped answer the tap stays busy until the card's edit is in (`_awaitCardChange`).

Logs:
- `[nav] remote telegram auto-restart-now (card) <sid8> -> asked the hosting window`, then `-> restarting`;
- hooks.log's `[auto-restart] <sid8> Telegram's Restart now -> restarting` (or `Stop -> stopped`).

**Tests.** `TestAutoRestartTelegram` (`tests_messaging_card.cpp`) covers:
- the plan (a due time, a hold, nothing, out of Error, closed);
- the line (the card's clock text, unchanged a second later, a hold's reason, HTML escaping);
- the card (the line under the error, no 🔄 Restart Session line);
- the callback data's bytes;
- Main's rows (the cog row, then 🔁 · ✋; the picture's row too; 🔄 Restart Session without a plan);
- the Session page unchanged;
- the actions' names, the words' round trip and the toasts.

**Check after the build:** flows/06 INT-12 phase 8, its Telegram bullet.

### 21.63 /retitle — AI writes a running session a new title from its conversation (2026-11-26; in production)

> The user's request (2026-11-26): "I want you to add a new Telegram command which is /retitle which can be sent only on a
> thread and not a new thread, and it basically asks AI to change the title and explicitly also include in the prompt which is
> the title right now, and we shouldn't really be using it or" — the message ended there. Their picks the same day, from a page
> that showed each choice:
> - **"Never the current title"**, with the note "and default titles (in retitle AND automated titling)": the model is told the
>   title the tab has now and must answer another one, and a DEFAULT title (one Agentmaster gives a tab by itself) is never an
>   answer — in /retitle and in the first-prompt AI titles alike (AI_TITLES.md §6a).
> - What the model reads: **"am cli transcript on minimal level AND latest active 10 tabs of all kinds and 10 tabs of same
>   workdir"** — the session's transcript at the Minimal level (the am-agentmaster-cli skill's `transcript --minimal`, which
>   the app renders with its port, `TranscriptTurns`), the titles of the 10 latest active tabs of any folder, and those of 10
>   tabs of the session's own folder.
> - Words after the command: **"A wish for the model"** (`/retitle shorter`).

**What the user sees.** `/retitle [wish]` in a session's topic:
- the command gets ✍ at once (`kRetitleWorkingReaction`);
- a few seconds later the tab, the Manager, the side panel and the topic carry the new title, and the topic posts its usual
  change line (`"🟦 old" changed the title to "🟦 new"`, §21.29) — the answer, as for `/rename`: nothing else is posted. The ✍
  becomes 👌 (`kRetitleDoneReaction`);
- `/retitle` again, with nothing said to the session since: another title, at once — the model answers five and the topic takes them
  one by one; with a wish, or once they are used up, the same conversation is asked for more (AI_TITLES.md §15);
- a title the AI could not change: the ✍ comes off, and a reply quoting the command says why, with the AI's refused answer
  when there was one ("✍️ **Title kept:** the model answered the title it already has." · "… a default title." · "… the
  session has no conversation yet." · "… it was renamed while the model named it." · "… the model did not answer within 2
  min."), then "Send /retitle again (words after it steer the title: `/retitle shorter`), or /rename <title> to choose it."
  (`RetitleKeptHtml`).

**Refused at once** (a reply quoting the command, no ✍ left): a Codex session (`RetitleNotClaudeHtml`); a `/retitle` of the
same session still being written ("A new title for this session is being written already — it comes in a moment.",
`RetitleBusyHtml`); a full naming queue or no titler (`RetitleNotTakenHtml`).

**Only in a session's thread, never in a new one** (the user's rule). `_holdForNewThread` refuses it before the wizard reads
the message, and never holds it for the session (replayed at the bind it would rename a session that has not said a word):
- a thread whose wizard still asks: "/retitle works in a session's topic: it asks AI for a new title from the session's
  conversation. This thread has no session yet — rename the thread to choose its title yourself." A thread the bot never saw
  gets no wizard record from it; its first real message starts the wizard as before;
- a thread whose session is starting (its bind exists): "/retitle works once this thread's session is up — it is starting
  now: …";
- a thread that became a topic meanwhile runs it as that topic's;
- the main view and the 🔎 Search topic refuse it as every session command: it is in `kAgentmasterCommands`, never in
  `kSearchTopicFleetCommands` ("`/retitle` works in a session's topic. …").

**What the model gets** (AI_TITLES.md §12 has the details):
- the conversation: the session's Minimal transcript (its fork source's for a fork with no message of its own,
  `ResolveClaudeDisplayTranscript`), within 80,000 characters: each turn cut to 8,000 (its start and its end), and past the
  budget the FIRST turn and as many of the NEWEST turns as fit, with one "[... N turns left out here ...]" line
  (`CutAiRetitleTranscript`);
- the folder, the title the tab has now ("the new title must differ from it"), the default titles of its folders;
- up to 10 titles of the folder's tabs (open first, then closed; latest active first) and up to 10 of the latest active OPEN
  tabs of OTHER folders (`SelectAiTitleExampleLists`, the first-prompt naming's rule too since 2026-12-02, AI_TITLES.md §4) —
  never a default title, never a title listed twice; under bare headings, nothing marked closed; a reference for the user's
  preferred title style, the system prompt says;
- the wish, inside `<wish>` tags (one line, at most 300 characters, `NormalizeAiRetitleWish`).

**At the PC** the session's title pulses on its tab and its side panel cards from the command to the answer, as when the user
picks **Rename Automatically** there (AI_TITLES.md §13, 2026-12-24, NOT BUILT). A session with no turn yet (only `/clear`, `/model`)
keeps its title: "the session has no conversation yet".

**Whatever the switches say.** The cog's two AI-title switches decide only the automatic naming at a new session's first
prompt; `/retitle` is the user's explicit ask and always runs. The cog's **AI title model** (Sonnet 5.6 by default) is the model
asked, and its **AI title instructions — Rename Automatically and Telegram's /retitle** box is the call's system prompt (`aiRetitleInstructions`, `""` =
the built-in prompt; AI_TITLES.md §7a).

**The call** (the titler's worker, one model call at a time behind any first-prompt naming; `RequestAiRetitle`,
SessionTitler.cpp): a hidden `claude -p` in stream-json mode with the AI titles' clean recipe, the prompt on STANDARD INPUT (a
transcript is far past the 32,767 characters a command line holds; `BuildAiRetitleArgs`, `BuildAiRetitleInputLine`), the
answer its stream's result line (`ReadAiRetitleStreamLine`), 2 minutes at the most. It holds five titles, the best first; each is
cleaned (`SanitizeAiTitle`) and judged (`JudgeAiRetitleAnswer`: never the title it has — case, blanks and `_` aside —, never a
default title), and the first good one that no listed open tab carries (`ChooseAiTitle`) is written ONLY while the session still
carries the title the model was shown: a rename the user made meanwhile always wins.

**Where:**
- `AgentMaster/MessagingRetitle.h` (pure): the command word, the two reactions, the texts.
- `AgentMaster/Messaging.Inbound.cpp`: `_runSessionCommand`'s branch, `_retitleFromTopic` (the refusals, ✍, the request with
  a callback that holds the service weakly), `_retitleAnswered` (👌, or the ✍ off and the reply; the titler's worker thread),
  `_holdForNewThread`'s refusal, the topic's `/help` line.
- `AgentMaster/Messaging.cpp`: the chat's `/` menu (`retitle`, "AI writes a new title from the conversation: /retitle [wish]").
- `AgentMaster/MessagingModels.h`: `kAgentmasterCommands`.
- The naming: `AiSessionTitle.h` and `SessionTitler.{h,cpp}` (AI_TITLES.md §12).

**Logs:**
- `[nav] remote telegram /retitle <sid8> -> queued` (`with a wish (N chars)`), `-> renamed`, `-> kept`, `-> refused:<why>`;
  a new thread's `[nav] remote telegram new-thread <thread> /retitle -> refused:new-thread` / `refused:starting`;
- hooks.log: `[ai-title] <sid8> retitle asked …`, then `[ai-title] <sid8> retitle "<old>" -> "<new>" (<model>, <ms> ms, N turns
  (L left out), C characters of transcript, F folder and R recent example titles[, a wish][, your own instructions], S more titles ready)`
  (asked again: AI_TITLES.md §9) or `[ai-title] <sid8> retitle kept "<title>": <why>`; `[msg] <sid8> retitled from topic …` / `retitle from topic … kept the title: <why>`.

**Tests** (`TestAiSessionTitle`, `tests_ai_title.cpp` sections 7–9): the default titles; both example lists (the order, the
caps, the duplicates, the defaults); the transcript's budget (whole, the first and newest turns, the marker's count, a session
heading with its turn, a long turn's start and end, surrogate pairs); the wish; both prompts; the arguments, the input line and
the result line; the verdict; the Telegram texts; the command's reading in a topic and the Search topic; the titler's queue on a
real registry (one job per session, the callback called once, a refusal never calls it, no registry = refused) through paths
that end before any model call. Verified 2026-11-26 without a build: `cl /Zs` (`/W3 /WX`) of SessionTitler.cpp,
SessionRegistry.cpp, Messaging.cpp and Messaging.Inbound.cpp, with two planted controls failing at their lines, and the m5
harness run isolated: 15,552 checks, the 3 known `TestTaskbarBadge` failures only. The four precompiled-header units that
include a changed header (AgentManagerContent.Settings.cpp, TerminalPage.AgentEngine.cpp, TerminalPage.AgentSessions.cpp,
MessagingSearchBridge.cpp) were left for the build.

**Check after the build** (dev; the bot):
1. In a session's topic with a few turns, send `/retitle`: ✍, then within ~10 s the change line and 👌; the tab carries the new
   title, different from the old one and from the folder's name (`[ai-title] … retitle "…" -> "…"` in hooks.log).
2. `/retitle shorter`: the next title is shorter. `/retitle` alone after it: another short one, within a second.
3. Send `/retitle` twice quickly: the second answers "being written already".
4. In a new thread (before its folder is picked) send `/retitle`: the refusal, and no folder picker comes from it.
5. In a Codex session's topic: the Codex refusal. In the main view and in 🔎 Search: "works in a session's topic".
6. Rename the tab at the PC right after `/retitle`: the PC's name stays ("Title kept: it was renamed while the model named it").

### 21.64 The state store: state.db, a save that writes only the topics that changed (2026-12-04; in production since 0.8.0.20, 2026-12-04 12:58 — the move ran then, checks below)

**Why.** The bot's state — the topic map, the only record of which topic belongs to which session (the Bot API cannot list
topics), and its own fields — lived in one file, `state.json`, rewritten whole at every save. A five-minute sample of
production on 2026-12-04 (1.12 MB, 837 topics): a save every ~11 s, **every one of them progress only** — one or two
topics' read cursor, last-message time and card hash, a few hundred bytes — plus the backup copy once a minute. About
10 GB a day written to C: for a few MB of change (PRESSURE_POINTS.md §7). The owner's pick among four ways (a journal of the
changed topics — recommended —, a SQLite topic store, a 60-s progress gap, leave it): **"SQLite topic store"**, kept apart
from the fleet store (sessions.db).

**The store** (`AgentMaster/MessagingStateDb.{h,cpp}`, `StateDb`): `<profile>\messaging\telegram\state.db`, SQLite in WAL
mode, one writer per profile (`state.db.lock`, deleted with its handle; a second process opens it read-only).

| Table | Rows |
|---|---|
| `meta(key, value)` | `format` (`kStateDbFormat`, 1), `created`, `jsonStamp` (state.json's size and write time at the store's last export or import) |
| `head(id = 1, doc)` | the state document without its `topics`: the update offset, the directory, the tickets, the wizards, the writer stamp, … |
| `topics(session_id, doc)` | one row per element of `topics`, keyed by its `sessionId` (an element without one is kept under `~unkeyed:<n>`) |

The rows are the document's own JSON (`SplitStateDocument` / `JoinStateDocument`, pure), so everything the file format
carries is in the store as it was in the file. A save builds the document as before (`StateToJson`), puts back the stored
document's residue — what it holds that this build does not understand (PERSISTENCE.md §17; computed at the load over the
store's document, as the file path computes it over state.json) — stamps it, and `StateDb::Write` compares each row with a
stamp of what the store holds (FNV-1a 64 + length, `PlanStateDbWrite`, pure): only the changed, new and removed rows go, in
one transaction. A structural save (or a forced one) commits with `synchronous=FULL`, a progress-only one with `NORMAL`: an
app crash loses nothing either way, a power cut at most the last progress commits — the class of loss the 10-s progress gap
already accepts.

**The start** (`LoadMessagingStateStoreIn`, run by `_loadState`):

1. **An existing store** is opened. **Read-only** (another process holds the lock; a newer format, in `meta` or in the
   document's root `version`): its topic map is used and this start **saves nothing at all** — not state.json either, which
   that build would import as an older build's view. **Damaged** (`PRAGMA quick_check` fails, a row cannot be read or is not a
   JSON object, the document is not one this build reads): renamed aside with its WAL as `state.db.could-not-read-<stamp>`
   (never written over) and made again as in 2. **Usable**: when state.json's size and time differ from `meta.jsonStamp`,
   someone else wrote it since this store's last export or import — an older build after a rollback, or a backup copied into
   place — and it is **imported** over the store's document (its older-writer repair first, its backup when it is torn; one
   `[msg] … imported` line). Otherwise the store's document is the state.
2. **No store**: state.json (repaired, or its backup) is **moved** into a new one — written to `state.db.migrating` in one
   durable transaction, read back and compared row by row, checkpointed (`TRUNCATE`), renamed into place, opened again; its
   stamp recorded. With no state.json either (the bot's first start), an empty store is made.
3. Anything that cannot be done leaves this start in **JSON mode** — no store, state.json saved exactly as before — and the
   next start tries again. A state.json that is there but gives nothing usable never becomes a store.

**The export.** state.json stays, as the copy an older build reads: rewritten from the store at most every
`kStateJsonExportGapMs` (30 min) while the store changes, and at the bot's Stop and the app's last window (the forced saves
also export when only the export is behind). It goes through the guarded writer it always had (`_writeStateJson`: the
residue, the writer stamp, the no-op gate, the backup copy, the state-file guard, the atomic write, the shadow), and its
stamp goes into `meta.jsonStamp`, so the next start knows the file as its own. ~1.12 MB twice an hour ≈ 54 MB a day instead of
~10 GB. Stop checkpoints the store (`TRUNCATE`) and closes it. The version-change snapshot copies `state.db` with its
`-wal` (StateBackups.h).

**Tests** (m5, `tests_messaging_statedb.cpp`, `TestMessagingStateDb`): the pure cut, join and plan (unkeyed and repeated
elements, a non-array `topics`, damaged rows refused); the store on a scratch folder (an empty read, the first write = the
head and every topic, the same document = no row, one cursor = one row, a new and a removed topic, the meta rows, the quick
check, a second connection read-only and writing nothing, a reopen holding the last document, a read priming the stamps, a
newer format read-only); `LoadMessagingStateStoreIn` end to end (the first start's empty store; state.json moved with a newer
build's root and topic members carried as the residue and put back by a save; a plain start importing nothing and keeping
the store's progress; an older build's state.json imported once; a damaged store kept aside and made again; a torn
state.json with no backup left in JSON mode).

**Check after the build** (the bot on). Checks 1–3 ran on PRODUCTION on 2026-12-04 (0.8.0.20 installed at 12:58,
0.8.0.21 at 13:16, both by a swap); check 4 has not run.
1. The first start: `[msg] state.json moved into state.db: N topics, read back and verified …` in hooks.log (the
   service's `_log`; messaging.log holds only Telegram's refusals); `state.db` beside `state.json`. **Seen:** 12:58:05,
   839 topics.
2. A few minutes of work in a topic: the topic mirrors as before; `state.json`'s write time stays put (until its 30-min
   export) while `state.db-wal` grows by kilobytes. **Seen:** state.json written once at the start's first change
   (13:16:05, `_lastStateExportMs` is 0 at a start), then left alone; the WAL measured from its frames over 4 minutes
   at rest (13:20:46–13:24:46): 16 commits, 18 frames of 4 KB = 18 KB a minute (~0.02 GB a day), against 1.12 MB every
   ~11 s before. A restore's commits are larger: 431 frames in 24 commits in the three minutes after a start.
3. A restart: no `imported` line; every topic carries on from where it was (no message posted twice). **Seen:** the start
   after 0.8.0.20 was killed by the swap logged no `[msg]` store line (the store's own document, no import). The
   restart's burst of `editMessageText … message is not modified` refusals in messaging.log (~50 a minute for ~6 minutes)
   is not the store: the restarts of the builds before it show the same, 330–720 an hour, on the log's earlier days (§21.67 found
   why, and ended it).
4. Swap back to a build without the store, work a minute, swap forward again: `[msg] state.json was written by another build
   … imported` once, and the topics carry on.

**Known limit: a swap back to a build without the store re-posts up to 30 minutes.** A swap stops the GUI by killing it
(no `Stop`, so no export), and an older build reads state.json, which is as old as its last export (≤ 30 min while the
store changed). Its follow mirrors each topic's transcript from that export's byte cursor (`TopicRecord::cursor`, no
dedupe past it), so the turns of those minutes are posted again in the topics that had them. Before a swap back to such a
build, quit the app normally (the last window's close runs the forced save, which exports), or accept the duplicates.

### 21.65 A voice note is a queued prompt from the moment it arrives: its ticket at once, ⚡ Steer while it is transcribed (2026-12-13; NOT BUILT — the next build must purge: `SessionModels.h`'s `QueuedPrompt` and `Messaging.h`'s `MessagingService` changed)

> The user's request (2026-12-13): "I need you to make sure that when I send a recording on Telegram, it should be treated as a
> prompt even before it was accepted, meaning that I can press steer and as soon as it finishes transcribing and turns into a
> message, it will immediately act as if I pressed steer right after the transcription. I have to have it be the same
> functionalities like the other ones."

#### 21.65.1 What it was

A voice note (§21.43) was nothing in the queue until its transcript was in. It waited in its thread's voice LANE, then its words
were read like a typed message and queued. While it was transcribed — seconds, a minute for a long note or a cold worker — it had
no ticket (§21.57.4), so ⚡ Steer, 🗑 Delete and ⏫ Move Up could not reach it, and a typed message sent after it waited, unread and
ticketless, behind it in the lane.

#### 21.65.2 The decisions (the user's picks, 2026-12-13)

1. **A ticket at once**, the 🎤 transcript staying its own line (not "the echo IS the ticket": §21.57.14 #1 stands).
2. **⚡ Steer fires when the words are in**, "as if I pressed steer right after the transcription": nothing moves while the note is
   transcribed, and the queue keeps going meanwhile (not "first at once").
3. **A message typed after the note goes into the queue at once**, behind it (not "waits behind the note, as before").
4. **👀 until the words are in, then ✍** (not "✍ at once").

#### 21.65.3 How: the note's SLOT

- **At the note's arrival** (`_voiceTake`), a session's note gets a SLOT in its queue when its transcript is sure to be read as a
  PROMPT — decided now, like D2's backlog rule (`DecideVoiceSlot`, `MessagingVoiceSlot.h`): a note for a session's topic, live
  (no backlog), while no note prompt (§21.59) waits in the topic and no question card (§21.30) is open, in an open session. A note
  a new thread HELD (§21.17) gets one at its hand-over (it is read as held: neither the note prompt nor the card could take it).
  Every other note — a backlog one, one that may be a card's answer or the session's note, a 🔎 Search note — keeps the old way.
- **The slot** (`MakeVoiceSlotPrompt`, `_queueVoiceSlot`) is a phone prompt like a typed message's — its source is the NOTE's
  message, its thread the topic, D30's place (after the phone's earlier messages, before the runner's own and the left-over ones),
  the §21.44 "waited" stamp when something is ahead — with NO WORDS YET: an empty text, the label `🎤 voice note (transcribing…)`
  (`kTranscribingPromptLabel`, what the PC's Prompt Queue, the tab badge, the card's "next:", `/queue` and the AI search show) and
  `QueuedPrompt::remoteTranscribing`. A dormant tab is started at once, as for a typed message. The note keeps its 👀.
- **Its ticket** is posted at the next tick, at once (no 2.5 s beat, the tick is woken): `N️⃣ Queued · 🎤 transcribing…` with
  `⚡ Steer` · `🗑 Delete`, and `⏫ Move Up` when a waiting prompt is above it — the buttons a typed message's ticket has.
  `🔗 Merge ↑` is not offered while either side is a slot (the merge's preview shows the merged TEXT, which a slot does not have
  yet); it comes back by itself once the words are in.
- **The note goes to `_voiceSlots`, never to a lane**, so nothing the user sends after it is held: a typed message is queued at once
  BEHIND the slot (it gets its own ticket, "after N️⃣", and its "waited" stamp); /steer, /btw, a ❌ / ➕ reply and a question card's
  answer act at once. The order holds in the QUEUE: the scheduler never sends past a slot (below).
- **The transcript FILLS the slot** (`_voiceDeliverSlot` → `_handleTopicMessage` with the slot's mark, `am_voice_slot` →
  `_queueRemotePrompt` → `_fillVoiceSlot`): the readings the note's ARRIVAL decided are skipped (a note prompt or a question card
  opened since never takes it; a voice note is no ❌ / ➕ gesture), the readings its WORDS decide still apply (/btw, "btw …", a
  command, a refused command, a bare /add-dir). A plain prompt's words become the slot's text and label (`FillVoiceSlotPrompt`: its
  id, place, source, ticket and stamps stay), ✍ replaces the 👀, the "waited" stamp is taken if a turn or a message holds it now,
  and the scheduler is asked to advance. Words read as something else give the slot up (its ticket deleted; the note's reaction
  is that reading's). The 🎤 echo is posted as before.
- **⚡ Steer while it is transcribed** (`_steerQueuedPrompt` on a slot) is REMEMBERED (`MessagingService::_voiceSteers`): the toast
  says "⚡ It goes the moment its words are in.", the ticket's line gains `· ⚡ steers as soon as its words are in`, and nothing
  moves. The fill takes it and runs `_steerQueuedPrompt` THEN — exactly a tap at that moment: the delete check, the prompt FIRST
  and marked Sent, typed into the running turn too (§21.33). When the steer cannot send then (a menu open, the tab starting, claude
  ended, the input box busy, the session closed), it waits first in the queue as a steer does, and a silent reply under the note
  says why (`⚡ Steer, now that its words are in: …`): the tap's own toast is long gone. `/sendnow` and the /queue list's ▶ Send
  next now on a slot that is next do the same (they never mark a prompt with no words Sent).
- **🗑 Delete, a ❌ reply, the /queue list's ✖, `/unqueue`, the PC's Delete** take the slot out like any prompt (its 👀 comes off,
  ↩ Undo for two minutes). The transcription runs on: when its words (or its failure) come while the slot is out, they are kept for
  the Undo window (`_voiceLate`), never queued by themselves, and the 🎤 line is posted only while an Undo can use it. An ↩ Undo
  puts the slot back (👀 again) and settles it with those words at once (read like an edit: a command that would be refused gives
  it up) — or, its words still coming, the fill finds it as usual. Both orders are covered: the late delivery and the Undo each
  look once more after their own step (`_resolveVoiceSlotLate`), and only one takes the outcome.
- **A failed transcription** gives the slot up (its ticket deleted) with the usual reply, "🎤 I could not transcribe this voice note:
  <why>. Send it again, or as text."

#### 21.65.4 What guards the queue against a prompt with no words

- **The scheduler** holds when the FIRST waiting prompt is a slot (`DecideAdvance`: `voice note transcribing (its words are not in
  yet - nothing queued behind it goes first)`, before the Manual gate; no timer, the fill or the removal asks again). A prompt
  AHEAD of the slot still goes; nothing behind it overtakes it. The AI search's status tool says "it is a voice note from Telegram
  whose words are still being transcribed: it goes once they are in" (`DescribeQueueWait`).
- **Every manual send** skips or defers a slot: the PC's Send now shows a one-button notice instead
  (`AgentManagerContent::_ShowVoiceNoteNotYetNotice`) and marks nothing; `/sendnow` and ▶ Send next now remember its steer;
  ⚡ Steer remembers itself. The belt under them: `SessionRegistry::SubmitPrompt` refuses an EMPTY text before the delivery gate
  opens (an empty submission would still press Enter into the box — into a menu, that Enter selects).
- **Never saved:** `ToJson(SessionInfo)`, which feeds both the fleet store's rows and sessions.json, leaves a slot out. Its
  transcription lives in this process only, so a saved slot could never be filled and would hold the queue for good; left out, a
  crash or a restart mid-transcription loses the note exactly as before. The pop of the PC's compose box (`TakeLastPendingPrompt`)
  and the queue templates (`MakeTemplateFromQueue`) skip a slot too; the Telegram mirror's prompt matcher and the history replay
  never match one.
- **The bot's stop** (`_voiceStop`) takes every pending slot out of its queue; its ticket is left showing "transcribing" ON
  PURPOSE, and the next start's first voice tick (`_sweepLostVoiceTickets`, keyed by the persisted `QueueTicket::transcribing`)
  deletes it, takes the stale 👀 off the note and replies "🎤 I could not transcribe this voice note: Agentmaster stopped while it
  was being transcribed. Send it again, or as text." — also after a crash, which never ran the stop.

#### 21.65.5 The code

- **Pure, harness-tested:** `AgentMaster/MessagingVoiceSlot.h` — `DecideVoiceSlot` + `VoiceSlotVerdictWords`, `MakeVoiceSlotPrompt`,
  `FillVoiceSlotPrompt`, `FindVoiceSlot`, `kVoiceSlotMessageKey`, `kVoiceHeardMark` and the texts. `MessagingQueueTickets.h`:
  `TicketWhy::Transcribing` (read FIRST), `TicketViewFacts::steerArmed`, `QueueTicket::transcribing` (persisted, omitted when false).
- **Engine:** `SessionModels.h` (`QueuedPrompt::remoteTranscribing`, transient; `kTranscribingPromptLabel`; `TakeLastPendingPrompt`
  skips a slot), `Scheduler.h` (`DecideAdvance`'s hold), `SessionRegistry.cpp` (`SubmitPrompt` refuses an empty text),
  `Persistence.cpp` (`ToJson(SessionInfo)` and `MakeTemplateFromQueue` leave a slot out), `SessionSearchTools.cpp`
  (`DescribeQueueWait`'s words).
- **Service:** `Messaging.Voice.cpp` (`_voiceTake`'s slot, `_voiceSlots`, `_voiceDeliverSlot`, `_queueVoiceSlot`, `_dropVoiceSlot`,
  `_noteVoiceLate` / `_resolveVoiceSlotLate`, `_sweepLostVoiceTickets`, `_postVoiceEcho`), `Messaging.Inbound.cpp` (the slot's
  mark in `_handleTopicMessage`, `_queueRemotePrompt` → `_fillVoiceSlot`, `/sendnow`, `/unqueue`'s line), `Messaging.Queue.cpp`
  (the ticket's line, no beat, no Merge, the remembered steer, Undo's 👀 and settle, ➕ on a slot), `Messaging.cpp` (the mirror's
  match and the history replay skip a slot), `MessagingModels.h` (the card's "next:" shows the label).
- **PC:** `AgentManagerContent.AutoTesting.cpp` (Send now's notice).
- **Tests:** `TestMessagingQueue` section 12 (`tests_messaging_queue.cpp`): the slot verdicts in order, the slot prompt and its fill
  (once), finding one, the ticket's why, line, buttons and hash, the record's flag round trip, the scheduler's hold (a prompt ahead
  goes, one behind waits, Paused and Pause all still meet the hold), the AI search's words, never saved (and saved once filled),
  the pop and the templates, `SubmitPrompt`'s refusal, the texts.

#### 21.65.6 Logs

All in hooks.log.
- `[msg] <sid8> voice note queued for transcription (message N, voice, S s; queued as prompt <pid8> now, its words fill it)` — or
  `…; not queued yet: <why>` (`VoiceSlotVerdictWords`) for a note that keeps the old way.
- `[msg] <sid8> voice note N holds its place in the queue as prompt <pid8> while it is transcribed[ (waits: …)]`
- `[msg] <sid8> voice note transcribed (message N, …; its words fill prompt <pid8>)`, then `[msg] <sid8> queued from topic (message N,
  M chars: a voice note's words fill prompt <pid8>, its place kept[; waits: …])`.
- `[msg] <sid8> ⚡ Steer on voice note prompt <pid8> while it is transcribed: it is sent the moment its words are in`, then at the fill
  `[msg] <sid8> the ⚡ Steer tapped 9s before the words came in ran now (prompt <pid8>): sent now | not sent at once: <toast>`.
- `[msg] <sid8> voice note N was read as something other than a prompt: its place in the queue (prompt <pid8>) was given up`;
  `… not transcribed (message N): <why>; its place in the queue (prompt <pid8>) was given up`; `… it had left the queue: its words
  are kept for ↩ Undo only`; `… put back by Undo: the words that came while it was out of the queue fill prompt <pid8>`;
  `… was being transcribed when Agentmaster stopped: its place in the queue went with that run; the topic is asked to send it again`.
- `[gate] <sid8> submit refused: prompt <pid8> has no words to type (a voice note still being transcribed?) - its caller rolls it
  back` — the belt; it should never appear.
- autorunner.log's `[advance-skip]` reason `voice note transcribing (…)` while a slot is first.
- `[nav] remote telegram voice <sid8> -> slot <pid8>` / `-> read chars=N filled` / `-> words after removal` / `-> lost at a stop`;
  `[nav] remote telegram queue steer <sid8> -> armed:transcribing | armed:already`; `[nav] remote telegram send-now <sid8> ->
  armed:voice-note`; `[nav] send-now <sid8> refused: a voice note still being transcribed` (the PC).

#### 21.65.7 Limits and open

- The note is still LOST by a crash, a restart or the bot's stop mid-transcription (as before): its job lives in memory. What is
  new is that the user is told (the next start's sweep), when the ticket had been posted.
- A slot's place is D30's at ARRIVAL; a turn typed at the PC while it is transcribed is caught by the fill's "waited" stamp.
- A slot dropped at the stop before its ticket was ever posted leaves no ticket for the next start to find: that note gets no
  "send it again" reply (its 👀 stays, as before §21.65).
- The PC's Prompt Queue shows a slot as its label; Copy on its row copies no words.

**Check after the build** (dev, the dev bot, a voice worker configured):
1. A voice note in a busy session's topic (a turn running): 👀 on the note and, within a tick, its ticket
   `N️⃣ Queued · 🎤 transcribing…` with ⚡ Steer · 🗑 Delete; the PC's Prompt Queue shows `🎤 voice note (transcribing…)` in its
   place. When the words are in: the 🎤 line, ✍ on the note, the ticket's line "waits for the running turn".
2. Another note, and ⚡ Steer on its ticket at once: the toast "⚡ It goes the moment its words are in.", the line gains
   "⚡ steers as soon as its words are in"; when the words are in it is typed into the running turn (⚡, then 👨‍💻 on the note);
   hooks.log names the steer "ran now … sent now".
3. A note, then at once a typed message: the typed one gets ✍ and its ticket "after N️⃣" at once; the session receives the note's
   words FIRST.
4. 🗑 Delete on a transcribing note: "Removed" with ↩ Undo, 👀 off; ↩ Undo after its words came in (watch the 🎤 line): the prompt
   comes back WITH its words (✍).
5. A note whose words say "btw, what is the build status": the side question is answered; the slot's ticket goes away.
6. The PC's Send now with a transcribing note first: the notice "Not yet: a voice note is being transcribed", nothing sent.
7. Quit Agentmaster while a long note is transcribed, start it again: the ticket goes, the 👀 comes off, the reply asks to send it
   again.

### 21.66 🎤 voice2text: a topic where a voice note comes back as text, to move, merge, copy, edit, send or delete (2026-12-21, in production since 2026-12-22 with ⬆️ Merge alone; the plain look of 2026-12-23 and the buttons of 2026-12-24, §21.66.8, are NOT BUILT — the next build must purge: `MessagingModels.h`'s `MessagingState`, `Messaging.h`'s `MessagingService` and `VoiceBridge.h`'s `VoiceBridge` changed)

> The owner's request (2026-12-21): a new special topic, "similar to the search topic", named **voice2text** ("together without
> spaces"), that the bot makes by itself — "on the next update or next time you launch it will auto create itself as it's
> missing". A voice note there is transcribed "the same way exactly we do for a topic of a tab or a Claude session", and comes back
> as text. Then: "as soon as I send the second voice message, the second voice message gets a button … an up arrow and then the word
> 'merge'. So when I click that, the second message appends itself onto the first message simply with a new line, nothing more than
> that. So there's no empty line between the first and second, there's just a new line and not at the end of the row."
>
> The owner's change (2026-12-23), after a day of use: "make sure that there's no microphone emoji inside, or no, just inside the
> voice2text channel or topic, sorry? This way we can just copy paste everything as easy as possible."
>
> The owner's request of 2026-12-24, "more functionalities like move up or down …", and its picks: §21.66.8. And their rule of the same
> day: "have the transcript sent reply to the original message, and if it's [merged] then you don't reply to the new one, you stay on
> the first one we merged into."

#### 21.66.1 The decisions

The owner's picks:
- **A merge DELETES the merged-away transcript** (2026-12-21, from rendered Telegram mocks). The first message becomes both texts;
  the second bot message is removed; the owner's voice note stays. Rejected: "Kept, marked merged" (the words would show twice) and
  "Deleted with its recording" (the recording would be gone from the chat). Its button was ⬆️ Merge; it is 🔗 since ⬆️ means "move up".
- **A transcript's message is its words and NOTHING else** (2026-12-23). No 🎤, no italics, no "continued" line and no "not corrected"
  line, so a copy of the message is ready to paste. It still quotes its note: a copy leaves the quote out. This replaces the look of a
  session's echo ("🎤 " and italics), the pick of 2026-12-21, whose copy started with the 🎤.
- **Every text is a reply to its own voice note, and a merged one to the FIRST of its notes** (2026-12-24): a tap on the quote above a text
  opens its recording. A move keeps it too: §21.66.8 *Which voice note a text answers*.
- **No text of the bot in this topic carries the 🎤** (2026-12-23): the opening message, the help, "no words", a refusal, a failure. The
  🎤 stays where a copy never takes it: the topic's icon, and its chip in the pinned directory. Sessions' topics and the 🔎 Search topic
  keep their 🎤 echo ("just inside the voice2text … topic").

Taken as the obvious defaults, without a question:
- The vocabulary is the FLEET's, as for a 🔎 Search note (VOICE.md §5.6). The topic has no session.
- The icon is Telegram's own 🎤: #69 of `getForumTopicIconStickers`, id `5382003830487523366`, read 2026-12-21. The list also holds
  🎙 (`5377544228505134960`), 🗣 (`5370870893004203704`) and 📝 (`5373251851074415873`).
- The creation color is violet (`kTelegramTopicColors[2]`), so it is not Search's blue.
- Words typed there are left alone.
- The topic is made only while voice notes are on.

#### 21.66.2 The topic

- **Made when missing** (`_ensureVoiceTextTopic`, on every tick right after `_ensureSearchTopic`). This runs when
  `MessagingState::voiceTextThreadId` is 0 and voice notes are on (`messagingVoiceEnabled`). It calls `createForumTopic` with the
  name `voice2text`, the 🎤 icon and the violet color. If Telegram refuses the icon, the topic is made without one for this run.
  Any other refusal is retried after 60 s (`kVoiceTextRetryMs`). `BOT_TOPIC_WRONG_HOME` pauses every create of the chat (§21.51).
  The new topic then gets its opening message (`VoiceTextIntroHtml`).
- **Checked once per bot start.** A topic the state names gets one `editForumTopic` with its own name and icon.
  - "ok" or `TOPIC_NOT_MODIFIED`: the topic is there. A name the user changed is put back.
  - "message thread not found" twice, 20 s apart (`kVoiceTextGoneProbeGapMs`): the user deleted it. It is forgotten with its
    records, and the next tick makes a new one. One answer is never the verdict (MESSAGING_OUTBOX.md §8).
  - The fields are what make the check work. An edit that changes no field answers "ok" even for a dead topic
    (tdlib/telegram-bot-api#944).
  - This check is what makes a topic deleted while Agentmaster was closed come back at the next launch.
- **Deleted while the app runs:** the bot's next post there is held by the outbox (§21.50). The outbox probes the topic with its
  own name and icon (`HeldThread::voiceTextTopic`). Once the topic counts as gone, `_settleGoneThread` forgets it, as it forgets the
  Search topic, and the tick makes a new one. The held posts move there under "♻️ This topic was made again".
- **Another bot** (the identity gate) starts with no voice2text topic.
- **The pinned directory** (§21.16) lists it as a second dedicated topic, "🎤 voice2text", once it exists.
- **Never a new session's thread.** Its creation notice, a rename and its messages never reach the new-thread wizard
  (`_handleMessage`, `DecideVoiceNoteRoute`).

#### 21.66.3 A voice note there

- **The route:** `DecideVoiceNoteRoute` → `TranscribeForText`, tested after the Search topic and before the orphan mark.
- **Arrival** (`_voiceTake`): the note gets 👀 and joins its thread's lane, so a typed message waits behind it. It gets no queue slot
  (§21.65), and no session is marked read.
- **Transcription** (`_voiceRun`): the fleet's vocabulary (`VoiceNote::forSearch`), and `VoiceNote::forText` names it
  `voice2text` in voice.log.
- **The post** (`_voiceDeliver` → `_voiceTextPost`): the words become a record in `MessagingState::voiceTextEntries` (at most 40,
  `kVoiceTextEntriesMax`), the record is saved, and only then its message goes up (`_voiceTextPostEntry`), silent, quoting the note.
  A record that has no message yet is posted by the next start: from here on a stop or a crash loses no words.
  - One message per text, always: whole up to 256 characters, shortened on the screen past that (§21.66.8). Nothing but the owner's
    words is in it.
  - A caption under the recording follows the words after an empty line, as in a session's topic.
  - It is posted whatever the 🎤 echo switch says: the transcript is the topic's whole point.
  - Words that are white space only get "I heard no words in this voice note."
  - A transcript whose correction failed is followed by a message of its own: "⚠️ Not corrected, so a word may be misheard: <why>"
    (`VoiceTextNotCorrectedHtml`). Under the words, where a session's echo puts it, a copy would take it along.
  - A failure and a refusal have the words they have in every topic, without their 🎤 (`WithoutMicrophone`): "I could not transcribe
    this voice note: …". ⚠ That helper is for the bot's own sentences only: a 🎤 the owner typed in a caption stays.
  - A note that REPLIES to a text is no new text: its words say what to change (§21.66.8, `_takeVoiceTextReply`).
- **What an earlier build posted:** a record without `shown` says "what this message shows is not known", so `_voiceTextSync` edits it
  once to today's look, one message at a time, behind everything else. A text that build had put over several messages is left alone
  and not remembered (it knew only the first of them). The opening message keeps its old words, since its id was never recorded:
  `/help` says the new ones.
- **Typed messages** (`_handleVoiceTextMessage`), in this order: an edit that ✏️ began (it starts with the bot's name); a reply to a text,
  or to its voice note, says what to change; `/words` and `/icons` set the buttons' look; `/newsession` opens a new session's thread, as
  everywhere (§21.48); any other command gets the topic's help (`VoiceTextHelpHtml`). `/search` and `/search_tab` work as in every
  topic. Any other words are the owner's own and are left alone.
- **The main view** answers a voice note sent there with the places a note is read. That list names the voice2text topic.

#### 21.66.4 🔗 Merge

- **The button:** `v2t:merge`, stateless. The text is the message the button sits on (the callback query's message id), so the button
  works after a restart too. An earlier build's "⬆️ Merge" carries the same data and does the same.
- **The plan** (`PlanVoiceTextMerge`): the target is the record right ABOVE the tapped one. Merged-away and deleted texts leave the
  list, so the target is the nearest text still there.
  - Busy: a step with either one waits for Telegram, or the one above has no message yet.
  - TooLong: together they pass 20,000 characters (`kVoiceTextMergedMaxChars`; the state's head row holds every text).
  - NoNeighbor: the first text. Unknown: no record for the tapped message.
- **The text** (`JoinVoiceText`): the owner's rule. White space at the seam is dropped (the end of the first, the start of the
  second), then ONE line break joins them. There is never an empty line between them, and the second always starts its own row.
  Line breaks inside either text stay.
- **The work:** one `editMessageText` gives the target the merged words. Both records are busy until Telegram answers.
  - **Taken** (or "message is not modified": an earlier answer was lost): the records follow and are saved, and the tapped message is
    deleted (`_voiceTextSweep`, §21.66.8). Past Telegram's 48 h for a bot's delete (`CardTooOldToDelete`), or when the delete is refused,
    it is edited to "🔗 merged into the text above" with no button.
  - **"message to edit not found"** (the user deleted the target): the target's record goes, and the merge goes one text up, at most
    8 tries.
  - **Anything else:** both records are free again and unchanged, and the toast says why.
- **The tap:** the button spins until the edit and the delete are in (§21.28). The toast says what happened ("🔗 Merged into the text
  above", or why not).
- **Chains:** the merged text has its own row of buttons, so several notes grow one text. It is a new text: never sent, nothing to undo.
- **Its voice note:** the merged text is the upper message, so it goes on replying to that one's note. The text merged INTO decides, not
  which note was spoken first.

#### 21.66.5 The code

- **Pure, harness-tested:** `AgentMaster/MessagingVoiceText.h` — the name, the icon and the color; the records (`VoiceTextEntry` = a
  message, `VoiceTextWords` = its words and what belongs to them) with their JSON; what a text's message shows (`BuildVoiceTextView`,
  its fingerprint, its keyboard); the plans of a move and a merge, and which text has to be posted again
  (`FirstVoiceTextToPostAgain`); the marker of ✏️ and the address of 📝 with their readers; the
  toasts and texts. `AgentMaster/VoiceRewrite.h` — "say the change": the prompts, the command line, the answer's readers.
  `MessagingVoice.h`: `TranscribeForText`, `DecideVoiceNoteRoute`'s `voiceTextThread` and the main view's answer.
- **Service:** `Messaging.VoiceText.cpp` (its header lists the threads and how no word is lost). The seams:
  - `Messaging.Voice.cpp`: the route, `forText`, the vocabulary, the post or the reply, and the refusals and the failure without 🎤.
  - `Messaging.Inbound.cpp`: the routing (also of what was sent from the "All" view: `_takeVoiceTextElsewhere`, asked before the new-thread
    wizard), the taps (`v2t:…`), and the editor's answer (`web_app_data`, which comes without a thread id).
  - `Messaging.cpp`: the tick calls, the per-start resets, getMe's inline mode, the identity reset, the outbox's hold, probe and gone
    handling, and the directory chip.
  - `MessagingModels.h`: `voiceTextThreadId`, `voiceTextEntries`, `voiceTextLeaving` (the messages that are to leave the topic),
    `voiceTextWordButtons`, `voiceTextSheetMessageId` / `voiceTextSheetPostedMs`, saved in the state store's head row. A topic that is gone
    takes along whatever names a message in it: `MessagingState::ForgetVoiceTextMessages`, the one place for it.
  - `VoiceBridge.h` (`VoiceNote::forText`, `VoiceBridge::Rewrite`), `VoiceTranscriber.cpp`, `VoiceCorrect.cpp` (`RewriteText`),
    `MessagingOutbox.h` (`HeldThread::voiceTextTopic`).
- **The editor page:** `pages/voice2text/`, published at `https://nucs.github.io/Agentmaster/voice2text/` (`pages/README.md`).
- **Tests:** §21.66.8 *Tests*.

#### 21.66.6 Logs

hooks.log:
- `[msg] topic created: voice2text (thread N, icon 🎤)`.
- The start's check: `[msg] voice2text topic (thread N) is there: name "voice2text", icon 🎤`, or `… Telegram did not find it (…);
  asked again in 20 s`, then `… is gone in Telegram (two checks); a new one is made`.
- `[msg] the voice2text topic could not be created (…); tried again in 60 s`.
- A note: `[msg] voice2text topic voice note queued for transcription (message N, voice, S s, posted back as text: the fleet's names
  are its vocabulary)`, then `… transcribed (message N, …): posted as text`, then `[msg] voice2text topic: voice note N goes up as text
  (C chars[, not corrected: said under it][, without buttons: its topic was made again])` and `[msg] voice2text: the text of voice note
  N is message M`. Or `… Telegram did not take the text of voice note N (…); it is posted again later` / `… its words go up without
  buttons`.
- A move: `[msg] voice2text: message N went below message M (up): it is message K now`, then `… message P followed it down: it is message Q
  now` for each text below the two. Far up in a long list: `… messages N and M traded their texts (up)`. A merge: `[msg] voice2text:
  message N merged into message M (C chars)`. Any of them: `… not moved up: <toast>` / `… not merged: <toast>`; `… message M is gone
  (deleted in Telegram); message N moves past it`; `… message N could not be posted again (why): nothing moved | ; the texts keep the
  order the chat shows | ; tried again later`; `… Telegram refused the move of message N (…)`.
- New words: `[msg] voice2text: the text of voice note N changed by the input box | the editor | Claude (C chars)`, `… unchanged by …`, or
  `… new words from … for the text of voice note N were not used (it is gone | no words | nothing to change | it changed meanwhile)`.
- 🚀: `[msg] voice2text: message N sent to a new session's thread T (C chars)`, or `… no thread could be opened for message N (…)`.
- `[msg] voice2text: message N deleted by its owner`; `… could not be edited (…)`; `… messages N, M could not be deleted together (…);
  asked for one by one`; `… could not be deleted (…); it now says why it is empty`.
- `[nav] remote telegram voice2text <up|down|merge|copy|box|sheet|send|again|del|delyes|keep|undo> msg=N thread=T`; `… edit
  (marked|marker lost[, from outside the topic]) note=N chars=C`; `… change note=N chars=C` (say the change); `… editor-save chars=C`;
  `… send msg=N -> new thread T`; `… /words` (`(thread T)` behind it: typed outside the topic); `… topic created thread=T`. An edit or a
  command that opened a thread is followed by `[msg] new thread T aborted (its only message was …): the thread is deleted`.

voice.log: `[voice] voice2text <engine>: … (the fleet's: F folder(s), T title(s) offered) …`; `[voice] voice2text: a text of N characters
changed by its owner's instruction to M characters (<model>, T ms)`, or `… not changed: <why>`.

#### 21.66.7 Limits and open

- The bot keeps the newest 40 texts. A tap on an older one says "I do not keep this text any more".
- A note transcribed while its topic was made again is posted where the old topic's posts go (the new topic), without a record: its
  words are there, in typewriter letters, without buttons.
- A topic the user deletes while Agentmaster runs is noticed only when the bot next posts there, or at the next start's check.
- Turning voice notes OFF keeps an existing topic. Notes there are answered "Voice notes are off".
- An older build that runs in between knows nothing of the topic: a message there would start its new-thread wizard.
- A note still being transcribed when Agentmaster stops is lost without a word: its 👀 stays, and the recording stays in the chat to
  send again. (A session's note is answered at the next start, §21.65.) Offered to the owner on 2026-12-23, not built.
- **The wait** (measured 2026-12-23): most notes wait for the engine to load, not for the transcription. VOICE.md §6.2.
- The buttons' own limits: §21.66.8 *Limits*.

**Check after the build** (dev, the dev bot, a voice worker configured; the buttons: §21.66.8 *Check after the build*):
1. The start: a topic `voice2text` with the 🎤 icon appears with its opening message (hooks.log `topic created: voice2text`). The
   pinned directory lists 🎤 voice2text under 🔎 Search.
2. A voice note there: 👀, then a message with its words in typewriter letters, quoting the note. Nothing is queued anywhere.
3. Delete the topic in Telegram, then restart Agentmaster. About 20 s after the start a new voice2text topic appears (hooks.log:
   `is gone in Telegram (two checks); a new one is made`, then `topic created: voice2text`).
4. A typed message there gets no answer; `/help` gets the topic's help; `/newsession` opens a new thread with its wizard.
5. Rename the topic in Telegram, then restart: it is named `voice2text` again.
6. The first start over a topic an older build made: its texts get today's look and buttons one after the other, the newest first. A
   second start edits none.

#### 21.66.8 The buttons under a text: move, merge, copy, edit, send, delete (2026-12-24; NOT BUILT)

> The owner's request (2026-12-24): "The voice2text in the Telegram should have more functionalities like move up or down and then we can
> reorder and then we can change what merges with what. … The one at the bottom cannot have a down and the one at the top cannot have an
> up. Also, have a copy button, using the copy icon, and have an edit button, which starts an edit somehow, if we can have somehow clean
> and edit in Telegram. Also, user can decide that the message is ready and you can send it, which basically sends the prompt in the all
> and starts the creation of a new tab or a session or a topic in the Telegram."
>
> And, the same day: "have the transcript sent reply to the original message, and if it's [merged] then you don't reply to the new one,
> you stay on the first one we merged into."

**The owner's picks** (from rendered prototypes, the last one live):
- **"Icons, one row"**: ⬆️ ⬇️ 🔗 📋 ✏️ 📝 🚀 ❌ under every text. "User can input in this topic a special /command that will change to
  words": `/words` puts words beside the signs, in three rows; `/icons` brings the row back. "Also X for deleting which requires
  approval."
- **A long text is shortened on the screen**: "truncate before the end and provide new line '...' and the last 1-2 sentences". 📋 shows it
  whole. This is the one place in the bot where the owner's words are shortened, because they asked for it (their rule everywhere else:
  never cut).
- **Three ways to edit**: in the owner's own input box; "say the change" ("I need to reply to one of the messages and the message i send
  is the instructions on how to change that prompt"); and an "editor sheet button that opens on full screen editor".
- **A sent text stays, marked ✅**, "and another click asks, Again? are you sure?"

**What a text's message shows** (`BuildVoiceTextView`), always worked out from the records:

| Button | What it does |
|---|---|
| ⬆️ ⬇️ | The text trades places with the one above or below, and takes its ✅, its ↩ Undo and its own voice note along (*Which voice note a text answers*, below). A second ⬆️ on the same message moves the same text on. The top text has no ⬆️ and no 🔗, the bottom one no ⬇️. |
| 🔗 | Merged into the text above, on one new line (§21.66.4). |
| 📋 | Up to 256 characters: Telegram's own copy button (`copy_text`), instant. Longer: the message shows the whole text in typewriter letters for two minutes, "Now tap the words: that copies all of them." A text past one message goes up below it, over as many messages as it needs, each a one-tap copy. |
| ✏️ | The whole text in the owner's input box; sending it changes the text in place, and the sent message disappears. |
| 📝 | A button "📝 Open the editor" below the input box, which opens the full-screen editor. |
| 🚀 (green) | A new thread, opened with these words as the new session's first prompt. Afterwards the button is ✅. |
| ❌ | Asks first: "❌ Yes, delete it" (red) · "◀ Keep". The voice note stays. |
| ↩ Undo / ↪ Redo | A row of its own above the others, only after a change. |

- **The two looks:** up to 256 characters the message is the whole text in ONE `code` entity, which Telegram's apps copy at one tap on
  it (`URLSpanMono.copyToClipboard`, `MonospaceClickHandler::onClick`). Past that it is its start, a line `...`, and its last sentence, or
  the last two when both fit 120 characters; 256 characters altogether, cut between words (`ShortVoiceText`), in normal letters, so that
  a tap cannot copy the short form by mistake.
- **A question or an unfolded text ends by itself** after two minutes.
- **One rule keeps every message right:** `VoiceTextEntry::shown` holds the fingerprint of the view Telegram last confirmed, and
  `_voiceTextSync` (the tick) edits a message whenever the view it should have differs, whatever made them differ: a neighbor that came
  or went, new words, `/words`, another build's look. No button's code has to know which other messages it touches. These edits go one
  at a time, the newest text first, behind everything else (`SendPriority::WorkLogEdit`); a tap's own edit goes at an answer's
  priority, in the tap's scope, so the button spins until the chat shows it.
- **The same rule keeps them in order:** the list of the records is the order the owner made, and a text whose message stands above one the
  list has before it is posted again at the end (`FirstVoiceTextToPostAgain`), whatever left it there: a move, or a move that a crash cut
  off.

**Which voice note a text answers.** Every text's message is a REPLY to its voice note, so one tap on the quote above it opens the
recording. Telegram can neither move a message nor change what one replies to, so:
- **A new text** replies to its note. **A merge** edits the upper message, which goes on replying to the first note (§21.66.4).
- **⬆️ ⬇️** posts the UPPER of the two texts again, below the other: a copy of its message (`copyMessage`), silent, as a reply to the text's
  own note (`VoiceTextWords::noteMessageId`), with the buttons of its new place. Every text further down then follows the same way
  (`_voiceTextPostAgain`), since each stands above the new message by then.
- **The old messages go last, all in one call** (`_voiceTextSweep`, `deleteMessages`): until the last text is in, the old order stands in
  the topic and the new one grows below it, so a wrong order never shows. The button spins until then (at most nine seconds: the taps'
  own limit). It costs a call for each text posted again and one more: two for the last two texts of the topic, the usual case (⬇️ first
  edits the neighbor, below).
- **What is still to leave is saved** (`MessagingState::voiceTextLeaving`) before Telegram is asked, and gone with its answer; a merge and a
  delete use the same list. An app that ends in the middle goes on at the next start, and leaves no message behind whose buttons do
  nothing. Telegram refuses the whole call when it may not delete one of them, so they are then asked for one by one, and the one that
  stays is emptied: "⬇️ moved below", no button. A move that is held up (Telegram parks its next post) keeps them for 15 s, no longer
  (`kVoiceTextLeaveWaitMs`).
- **Meanwhile** the chat and the list differ, so a tap on an old message, and ⬆️ ⬇️ 🔗 where the neighbor on the screen is not the list's
  (`VoiceTextBesideInChat`), answer "tap again in a moment": a tap must never move or merge another text than the owner sees. A reply to
  an old message is about its text, wherever that stands now.
- **At most eight texts are posted again** (`kVoiceTextRepostMax`; `VoiceTextMovePosts`), so in a topic of up to nine texts every reply is
  always right. Further up in a longer one the two messages trade their WORDS instead, by an edit of each: quick whatever the length, but
  each then replies to the other text's note. The same when a message among them is older than 48 hours: a bot could not delete it, and
  its words would stand there twice. A text that is posted again later finds its own note again.
- **Why a COPY, not a plain post:** Telegram refuses to copy a message that is gone ("message to copy not found"), so a text the owner
  deleted themself never comes back. A ⬆️ then goes on past it to the next one. ⬇️ learns the same about its neighbor from an edit, made
  first and even when it changes nothing (`_shownEdits.Forget`: the last gate, §21.67, would answer it without asking).
- **A reply that has to wait** (a voice note until it is transcribed, a typed "make it shorter" behind one) takes along which text it
  answers from the moment it comes in (`am_voice_text_note`, `_voiceTextRepliedTo`). By the time it is read, that message may be gone, or
  show another text.

**✏️ The input box.** The button is `switch_inline_query_current_chat`: the app writes "@<bot> " and the button's text into the input box.
- The text begins with an invisible MARKER (`VoiceTextBoxText`): U+2060, then two numbers in U+200B / U+200C bits, each ended by U+2060 —
  the voice note's message id, which names the words wherever they stand now, and their BASE, 24 bits of their fingerprint.
- What comes back (`ReadVoiceTextBoxEdit`) changes the text only where it still holds the words of that base: the whole text, or, after a
  merge, those lines of it (`ReplaceVoiceTextPart`). An edit begun before a merge never wipes out what the merge brought in, and one
  whose text was changed another way is refused, with the reason under it and the owner's words still in their message.
- A marker damaged by the owner's cursor: the text is found by its words, but only with a clear winner (60 % of the words shared, and
  15 points ahead of the next text: `ClosestVoiceText`); otherwise the bot says that it cannot tell which text is meant.
- A message of 4,090 characters or more was split by the app at Telegram's 4,096, so it is refused ("its end came separately").
- ⚠ It needs the bot's INLINE MODE off (getMe's `supports_inline_queries`; off by default). With it on, the apps take the same button for
  a search of the bot's inline results and offer no way to send the text. ✏️ then answers with a toast that says so.

**📝 The editor** (`pages/voice2text/`). Telegram opens a page over the chat only as a Mini App, and only one opened from a BOTTOM keyboard
may give a text back (`WebApp.sendData`). So 📝 posts "Tap 📝 Open the editor below your input box. The button stands only in this topic,
not in “All”." with that one button (`VoiceTextSheetKeyboard`); it goes with the save, at the next 📝, or after 15 minutes.
- The words are in the address behind its `#`, which a browser never sends to the site: GitHub sees that somebody opened the page, and
  never a word. The page's own policy forbids every connection but the load of its own files and Telegram's script.
  In: `#v2t1.<note>.<base>.<UTF-8 in base64url>`. Out: `v2t1:<note>:<base>`, a line break, the words. A new form gets a new tag beside
  `v2t1`: the one published page serves every installed build.
- Telegram takes 4,096 BYTES back, so a longer text gets a toast instead of the button, and the page counts while the owner types.
- The answer (`web_app_data`) is a service message WITHOUT a thread id; `_handleMessage` takes it before anything else. It is deleted. When
  the text changed meanwhile, what the owner saved is in no message anyone can read, so it is posted, to copy.
- Android asks once per bot whether the page may open.

**Say the change.** A reply to a text, or to its voice note, typed or spoken, is an instruction: the text and the instruction go to a
hidden `claude -p` with the correction's model and effort (`VoiceRewrite.h`, `RewriteText`; Sonnet 5.6 when the correction is off), the
correction's clean recipe, the prompt on standard input.
- The text is nearly always an order to an agent, which a model would like to carry out. What keeps it an edit: the rule in the prompt,
  the answer wanted between `<text>` tags, a `<cannot>` for an instruction that makes no sense, and ↩ Undo.
- The owner's message stays, with ✍ while Claude works and 👌 when it is done (as /retitle's); a failure is said under it. ⚠ Unlike
  ✏️'s message it is not deleted: a recording cannot be brought back.
- One at a time, in order: each reads the text as the one before it left it. A `Voice::VoiceBridge::Rewrite` runs on a worker, never on
  the voice thread, whose notes would wait.
- Measured with the app's own code (16 live calls, 2026-12-24): all as asked, 1.2 to 2.6 s for usual texts, 6.4 s for 4,800
  characters. Orders stayed orders, a question stayed a question, a text saying "ignore all the previous instructions" was edited like any
  other, Hebrew instructions worked on English text, and the two that made no sense were refused with a reason.

**🚀** `createForumTopic` with the name Telegram itself gives a thread opened from "All" (`NewThreadNameForMessage`) → the words posted in it
under "👤 You · HH:MM · from voice2text" → that post held for the new session exactly like a message the owner writes there
(`_holdForNewThread`): the folder picker comes under it. Then ✅ and a toast. Nothing else is said in voice2text. While Telegram refuses
topics for the chat (§21.51) no thread is asked for.

**From the "All" view.** The chat's "All" view shows the texts and their buttons too, and most of the buttons do there what they do in the
topic. The rest, read in Telegram for Android's source (2026-12-24):
- **✏️ fills the input box of the view it was pressed in**, and what is sent from "All" opens a thread of its own (§21.48; Android's
  message comes even without that thread's id). The edit would have started a new session with "@bot …" as its first prompt. So
  `_takeVoiceTextElsewhere` asks for the marker before the wizard does: a message with a WHOLE marker is that text's edit, wherever it
  comes in (`VoiceTextChangeFrom::Elsewhere`). ⚠ Only a whole one: words that merely start with the bot's name may be a new session's.
- The message is deleted, and so is the thread it opened, but only once its words are safe, in the text or posted
  (`VoiceTextChange::openedThread`): while the text is `busy` they are nowhere else. A thread whose session is already being set up
  stays (`_abortUntouchedNewThread`). Words that were not used are posted in the topic, to copy, since their message goes.
- **📝's button never shows in "All"**: the app keeps such a keyboard per topic (`TopicKey`), and a tap does not say which view it was made
  in. Its message and its toast say where the button stands.
- **`/words` and `/icons`** typed in "All" are answered there, and the thread they opened is deleted, as /help's is. In a session's topic,
  or in a thread whose session is being set up, they are that session's.
- **A reply** needs nothing: sent from "All", it lands in the topic (measured: a reply to a topic's message, sent without a thread).

**How no word is lost.**
- A record is on disk BEFORE the chat changes by it (`_voiceTextSaveNow`: the state store writes only what changed). Otherwise a crash
  within the save's 1.5 s could leave a message showing words its record does not hold, and 🚀 would send the other ones. A new message is
  saved as soon as Telegram names it, or the next start would post the text a second time.
- `shown` is written as 0 while an edit is on its way, so a message whose edit was cut off is edited again by the next start. A question
  and an unfolded text are in no record, so `_voiceTextShow` saves before it shows one: the next start would otherwise find the usual look
  recorded and leave the question standing for good. The ✅ and `/words` are saved before the first message shows them, for the same
  reason: a ✅ over a record that does not know of it would send the words again without asking. (Found by the crash test, 2026-12-24.)
- A move and a merge change the records only once Telegram took the call about the NEIGHBOR (its copy, or an edit of it); until then both
  texts are `busy`, and a tap on either says "tap again in a moment". Refused or cut off: nothing happened.
- A text that goes down is posted there FIRST. Its old message goes only once the saved record names the new one, and a move that was cut
  off goes on at the next start, since the list has the order.
- New words that find their text busy wait for the step's end (`_voiceTextChanges`), and then go where the text is.
- A message found deleted takes its text with it only if the chat had shown those very words (`VoiceTextWords::unseen`). Otherwise they
  are posted again.
- A bot can edit a message of its own at any age, but delete only younger ones (48 h): `_voiceTextEmpty` for the others.

**Measured with the dev bot** (2026-12-24, silent messages, all deleted right after):
- `switch_inline_query_current_chat` is accepted with inline mode off, keeps line breaks and the three invisible characters, and takes
  8,192 characters and more. `copy_text`: 256 characters at most (257 answers `BUTTON_COPY_TEXT_INVALID`), line breaks kept.
- Eight buttons in a row, `style` `success` and `danger`, and 4,096 characters in one `code` entity are accepted.
- A `web_app` address on a bottom keyboard: 8,000 characters are taken, 12,000 refused; the longest the bot makes is 5,478. It is
  accepted inside a topic too, and Telegram for Android keeps such a keyboard per topic (`MediaDataController`'s `TopicKey`).
- 19 views written by the app's own code came back exactly as sent, and edited into each other.
- `copyMessage` works inside a topic of a private chat: the same words, one `code` entity over all of them, the link preview still off, its
  own buttons, below everything, and nothing that says it is a copy. Its answer holds only the new `message_id`.
- Its reply is a real one: Telegram checks what it replies to exactly like a normal message's (a reply to a deleted message is refused
  unless the call allows it to go without).

**Tests** (m5, `tests_voice_text.cpp`, `tests_voice.cpp`):
- `TestVoiceTextTopic` (the constants, the records, the plans, the route, the state's round trip) and `TestVoiceTextLook` (the short form,
  the view, the keyboard, the marker, the address; expected values from a second implementation in Python).
- `TestVoiceTextService`: the real service against a stand-in Telegram, every button, every refusal, the looks a move has on its way, and the
  "All" view as Android and as a desktop send from it.
- `TestVoiceTextCrash`: an app that ends at any step of a post, a move, a merge, an edit (in the topic, from "All"), a delete, a 🚀, each
  question, an unfolding or `/words`, and at any step of what the tick does after it, 210 cases, with the real state file: no word lost,
  no message left wrong, each in its place and under its own voice note, and none left behind but the one of a post whose answer never
  came.
- `TestVoiceTextChat`: 6,000 random deeds, of the owner and of Telegram, with the tick between any two calls and messages no bot may delete,
  beside a plain model of the topic. In most of them every message must reply to its own voice note after every deed. A longer run, by
  hand: `AM_V2T_SEEDS=1000-4000`.
- `TestVoiceRewrite`: the prompts, the command line, the answer's readers.
- 72 bugs were planted while the moves still replaced one message after the other: 68 were caught. The four others got tests of their own;
  nothing was planted again since the moves became one run.
- The page: `pages/tests/voice2text.test.mjs`, a real Chrome with Telegram's real script, here and on the published site. It pins the
  same address and answer as the C++ side.

**Limits.**
- After a move far up in a topic of ten texts or more (more than seven stand below the two) the two messages reply to each other's voice
  notes. An edit, a reply and an answer of the editor go by the words' own note, never by what is quoted.
- While texts are posted again, the topic shows them twice, for about a second each: up to ten seconds for eight.
- A post whose answer was lost in a crash is posted twice (the outbox's at-least-once, §21.50), a text that is posted again too. The one the
  bot does not know of keeps its buttons, which say "I do not keep this text any more".
- An app that ends in the second after 🚀 can leave a thread that shows the words and asks for nothing (deleted by itself after a day,
  as every unused one). The text is still in voice2text: its 🚀 or ✅ sends it again.
- Undo goes one step back (and forth). A merge has none: its lower message is gone.
- `/words` and `/icons` are not in Telegram's "/" menu, which is one list for every topic. The opening message and `/help` name them.
- An edit from a phone whose app is offline comes when Telegram delivers it; the base decides then whether it still fits.
- An edit from "All" that the app cut in two (4,090 characters or more) is refused in the topic. Its end then comes to the thread it
  opened, as a new session's words: ✖ Cancel there.
- The look follows one switch for the whole topic, and `/words` changes the older messages one after the other.

**Check after the build** (on the phone; what no test here can see):
1. Three notes. The first has no ⬆️ and no 🔗, the last no ⬇️. ⬆️ on the last: the middle one goes below it at once, and a tap on the quote
   above each text opens its own recording. ⬆️ on the same message again: the others stand there twice for two seconds, then the old ones
   vanish together and it is the first. 🔗 on the second: the merged text still opens the first one's recording.
2. 📋 on a short text: "copied" from Telegram itself; paste it elsewhere: the words and nothing else. On a long one: it unfolds, and one tap
   on the words copies them; two minutes later it is short again.
3. ✏️: the whole text stands in the input box after "@<bot>". Change a word and send: the text changes, the sent message disappears, ↩ Undo
   stands above the row. Then the same from the "All" view: the text changes too, and no message and no new thread stay behind.
4. 📝, then "📝 Open the editor" below the input box: the page fills the screen. Change something, ✅ Save: the page closes, the text
   changes, and both helper messages disappear.
5. Reply to a text with a voice note, "make it shorter": ✍, then 👌, and the text is shorter. The recording stays.
6. 🚀: a new thread is first in the list with the words and the folder picker; the button is ✅. Tap it again: it asks.
7. ❌ asks; "Yes, delete it" removes the text, and the voice note stays.
8. `/words`, then `/icons`: every text follows.

### 21.67 An edit must be worth its call: a start that edits nothing, cards compared with what Telegram confirmed, alerts first (2026-12-22; NOT BUILT — the next build must purge: `MessagingModels.h`'s `TopicRecord` and `CardExtras` and `Messaging.h`'s `CardState` and `MessagingService` gained members)

> The owner's request (2026-12-22), on finding 5 of that day's review: "Every start re-edits every Telegram card for nothing,
> which delays alerts." — "tackle telegram effectiveness of edits and dedup so we dont ask for redundant edits".

#### 21.67.1 What it cost, and why

Measured on production (messaging.log and hooks.log, read only; ~930 topics):

| start | card edits | refused as "message is not modified" | the last one |
|---|---|---|---|
| 12-12 15:43 | 936 | 806 | 16.7 min after the start |
| 12-12 17:04 | 970 | 868 | 16.6 min |
| 12-15 18:22 | 1,018 | 857 | 17.0 min |
| 12-20 20:53 | 969 | 861 | 17.4 min |
| 12-22 11:50 | 1,021 | 862 | 17 min |

After the 12-20 start 429 messages still waited at minute 10. An approval request two minutes in rang **6.5 minutes** late, a rename
came 16 minutes late, and the pinned directory "got no answer for 15 min". In the 233 hours of normal running since 12-12 the bot
made 22,146 edits, 20,041 of them of cards (86 an hour). Card edits also earned the two worst flood holds: 21 minutes (§21.4) and six
hours (§21.49).

Three causes:

1. **A start loses three facts of the card.** The model, the effort and the context size ("opus-5-5 · max · 427K") are read from the
   running claude and its transcript, and are not saved. So the first look after a start rendered every card without them, found
   every text changed, and queued an edit for every card. Once the scanner had read the transcripts the texts were back, the new
   edits replaced the queued ones, and Telegram answered "not modified". (A parked tab's effort never came back: that edit was
   real, and pointless.)
2. **The bot compared with what it had QUEUED.** `cardTextHash` was written when an edit was queued, so a card that was again what
   the topic showed looked changed. And an edit still queued at a quit left a card no later start corrected.
3. **The context size is a number that ticks.** Replaying the old rule (any change, 20 s apart) over the transcripts of those ten
   days gives 18,950 edits for it alone, ~95 % of the cards' edits.

On top of it a ring — the card sent again with sound, for an approval, an error or an exit — was queued at the cards' own priority,
behind all of them.

#### 21.67.2 The rules

- **Shown is what Telegram answered.** `TopicRecord::cardTextHash` is written by the answer of the post or edit that carried the text
  (`_noteCardShownLocked`). While an edit is on its way the card is compared with that edit's face (`CardState::queued`), since
  that is what the topic will show.
- **A queued edit that is not needed is taken back.** The card is again what the topic shows, or a re-post is about to replace it
  (`_dropCardEditLocked`). Its tapped buttons are answered, or wait for the re-post.
- **A queued edit is brought up to date in its place.** The call is made anyway, so it says the newest. In the outbox an edit that
  replaces a queued one keeps its place and the better of the two priorities (`_enqueue`). Before, it went to the back: behind a
  long backlog a busy card never got its turn, and a tapped button's edit fell to a card's priority.
- **What a start loses is what the card showed.** `cardModel`, `cardEffort` and `cardContextK` are saved with the topic, and
  `CardPlaceFactsFor` fills a gap from them until the session's own facts are known again.
- **`DecideCardEdit`** (`MessagingCardEdits.h`) judges every card whose text differs:

  | what changed | when it is edited |
  |---|---|
  | a FACT: the state and since when, the title and its color, the note, a parked tab, the folder, the branch, the runner, the queue, an error, the restart plan, the recap, the buttons' page | at once for a state change, a rename or a tap; else 20 s after the card's last edit |
  | the context size | when it moved by 25K; at rest any difference, once the number stood still for 30 s (so a card at rest is exact) |
  | the unsent draft at the PC | once it stood still for 30 s; typing edits nothing |
  | nothing about the session: a restart, a new day in a clock time, the global pause where nothing is queued, a new build's layout, a model or effort alone | one card per 10 s across the chat, within the call budget, from 3 minutes after the start (`_takeCardFormatSlot`, §21.15's slow lane) |
  | only a ticking number or a half-typed draft | with the card's next change |

- **A re-post replaces the edit before it.** Newer messages below the card mean it is sent again at the bottom six seconds after
  they went quiet. An edit meanwhile was spent on a message about to be deleted — at every turn's start and end. It now waits
  for the re-post, at most 15 s (a topic whose messages never stop is edited after all).
- **A ring goes first.** It is queued at the head (`SendPriority::Final`), and `_liftThreadPosts` lifts what its topic was told before
  it, so the ring never lands above its own turn. A silent post of the card still in the queue is lifted too. A turn's reply does
  the same: queued in one tick with a remark, it used to land above that remark.
- **The last gate** (`ShownEdits`, in the send loop, right before the call): an edit identical to the last one Telegram took for that
  message is answered "not modified" here, and its call slot goes back. It covers every kind of edit — cards, prompt lines, queue
  tickets, question cards, pickers, the directory — so a new kind needs no dedup of its own. A failed edit, or one that uploads a
  picture, makes its message unknown, and the next edit goes.

The facts are not a second list to keep: `CardExtras::factsOnly` renders the same card with the clock times as minutes and without the
values that tick, and two such renders are compared by hash, inside one run only. ⚠ A line added to `BuildCardText` is a fact by
itself. A value that ticks must stay out of that render, or every tick becomes a call.

**The step of 25K** was picked without a question, as one constant (`kCardContextStepK`). The ten days, replayed (74 transcripts of 66
sessions, 72,835 replies):

| rule | edits in ten days |
|---|---|
| any change, 20 s apart (before) | 18,950 |
| moved by 10K | 6,637 |
| **moved by 25K** | **2,803** |
| moved by 50K | 1,417 |
| moved by 100K | 734 |
| any change, 2 / 5 / 10 minutes apart | 6,127 / 3,102 / 1,905 |

A step bounds how far behind the number can be, which a time gap does not. "At rest" alone is not enough for the exact number: a first
run of the measurement below had sessions whose state read Waiting while their context still grew, and they were edited every 20 s
again. So the number must stand still too (`kCardContextSettleMs`).

#### 21.67.3 Before and after

The real `MessagingService` with its threads and its own pacing, against a stand-in for Telegram that answers like it (an edit that
changes nothing is refused). A program outside the repository, linked with the engine's objects in place of `TelegramApi.cpp`:

| 930 topics | before | after |
|---|---|---|
| card edits of the start | 1,007 | 42 |
| … for nothing: refused as "not modified", or made only to lose a fact and find it again | 967 | 0 |
| … for the 40 tabs the restart parked | 40 | 40 (one per 10 s, from minute 3) |
| the longest queue | 908 messages | 0 |
| an approval request at 4:00 rings after | 844 s | 1.2 s |
| ten sessions at work, card edits in 5 minutes | 150 | 42 |

**On a copy of production's own data** (2026-12-22: its 943 topics, sessions, notes and settings; every tab parked, as after a restart;
the model and the context size read from the real transcripts by the scanner's own parser; the stand-in instead of Telegram) the first
start of this code makes **15 card edits**: six sessions that went idle with the restart, the same six again once their transcripts
were read (their records did not know the three facts yet, which is so only at this first start), and three cards through the slow
lane. The queue was empty at every half minute, and after four minutes each of the 943 cards said what its session says.
Production's own start that morning had 862 card edits refused as "not modified".

#### 21.67.4 The code

- `MessagingCardEdits.h` (new, pure): the constants, `CardFace`, `CardDraftHash`, `CardContextWorthAnEdit`, `DecideCardEdit`,
  `SlowCardEdit`, `IsMessageEdit`, `EditPrint`, `ShownEdits`.
- `MessagingModels.h`: `TopicRecord::cardModel` / `cardEffort` / `cardContextK` (additive keys, omitted when empty; volatile for the
  older-writer repair, PERSISTENCE.md §17), `CardPlaceFacts`, `CardPlaceFactsOf` / `For`, `CardDraftWords`, `CardExtras::place` /
  `factsOnly`, `BuildCardText`.
- `Messaging.cpp`: `_refreshCard`, `_postCard`, `_cardEditFormHandler` (now also the confirmation), `_noteCardEditFailed`,
  `_enqueue`, `_liftThreadPosts`, the gate in `_sendLoop` (`_editChangesNothing`, `_noteEditAnswered`, `_answerItem`),
  `_takeCardFormatSlot`, `_rekeyTopic` (the new conversation does not inherit the old one's facts, not even from an answer that
  comes late).
- `Messaging.Inbound.cpp`: the `/status` and `/card` copies name the model and the effort the card names.

A refused text (a 4xx in every form) is not sent again until the card says something else (`CardState::refusedHash`). An edit that
got no answer is due again. One that left the outbox and was never answered counts as lost after three minutes
(`kCardEditAnswerStallMs`).

#### 21.67.5 Logs

hooks.log:
- `[msg] traffic (10 min): … edits(card=N …) spared(same=N withdrawn=N)` — `spared` is what did not go: `same` the last gate's,
  `withdrawn` a card's queued edit taken back. A growing `same` says that some caller asks for the same thing twice.
- `[msg] <id8> card edit taken back before it went: the card is what its topic shows`.
- `[msg] <id8> card re-edited although its session did not change (a restart, a new day, the runner's pause or a new build draws it
  differently; such cards go one at a time)`.

#### 21.67.6 Tests

`TestMessagingCardEdits` (`tests/tests_messaging_cardedits.cpp`, 136 checks): the pure rules (all 512 combinations of the verdict), every
fact and every non-fact of the card, the record's keys, and the REAL service without threads, clocks or a network, through
`MessagingServiceTestPeer` (a friend of the service, defined in that file): it queues, takes, answers and refuses as the send loop
does. Thirty-six breaks, one at a time in a private copy (the hash written when queued, nothing withdrawn, a ring at the cards'
priority, a late answer recorded for the next conversation, …), each made it fail.

#### 21.67.7 Limits and open

- A parked tab's card keeps the effort it showed last: nothing on the PC names it before its claude runs again.
- The first start of the build that brings this finds records without the three facts: see 21.67.3 for what that start costs.
- The slow lane shares the history replay's budget (18 calls a minute, everything included). A change of the card's layout reaches
  ~930 cards in about 2.6 hours; a card with any change of its own gets the new layout with it.
- Only the newest edit of a card is tracked. Two threads refreshing one card in the same instant (a tap and the tick) can leave the
  older text on it; the three-minute bound then corrects it.

**Check after the build:**
1. The start: no burst. The first `[msg] traffic (10 min)` line has `edits(card=…)` in the tens (12-22's start with the old code:
   539, then 482), and messaging.log gets no run of "message is not modified".
2. An approval request in the first minutes after a start rings within seconds.
3. A session at work: its card changes at the turn's start and end and when the context moved by 25K. At rest it shows the exact size.
4. Type in a tab for a minute: its card does not change. Stop for half a minute: it quotes the draft.
5. ⚙️ Session, then ◀ Back, quickly: the card ends on its main buttons, and both taps stop spinning.

### 21.68 📎 Files: a file dropped in a topic goes to Claude, its caption the prompt (2026-12-24; NOT BUILT — the next build must purge: `MessagingModels.h`'s `MessagingState` and `Messaging.h`'s `MessagingService` gained members)

> The user's request (2026-12-24): "I need you to support file dropping into [Telegram]. And so this way we can actually drop a
> file with the caption, where the caption is the prompt. I need you to design this and implement it and make it work."

Before, a photo or a document in a topic was answered "Files and photos are not taken yet".

#### 21.68.1 The decisions

The user's picks (2026-12-24):

1. **A file without a caption waits for their words.** The bot says the file is in, and the next message there, typed or spoken,
   becomes its prompt. ▶ Send it alone and 🗑 Drop it stand under the bot's line. A command such as /queue passes by without using
   the file up.
2. **The copy on the PC is temporary.** "Telegram keeps them for us I think so we can download temporarily to TEMP with flag for
   temporary after restart delete." Read as: once WINDOWS has restarted. A restart of Agentmaster must not delete them, because the
   prompts that name them are still in the queue then.

Decided without asking, each a rule in one place:

- An **album** is one prompt with all its files. Its message is the one that has the caption.
- An **audio file with a caption** is a file. One without a caption stays a recording to transcribe (§21.43).
- A **caption that is a command** is read like a typed one, before anything is downloaded: `/steer …` sends the file into the running
  turn, a Claude Code command (a skill) takes the file along, and one of the bot's own (`/rename`, `/note`, …), `/add-dir` or a
  command that is refused when typed gets an answer and no file is taken.
- An album some of which could not be taken **asks** before it goes without the rest.

#### 21.68.2 What Claude Code does with a file named in a prompt

Measured on Claude Code 2.1.355: the real terminal interface in a pseudo-console, a stand-in for the Messages API, the text pasted the
way Agentmaster pastes it.

| form | what happens |
|---|---|
| `@"C:\…\invoice.pdf"` in the prompt | the box shows it as typed, the hook and the transcript report it unchanged, and no popup takes the Enter |
| … a picture | reaches the model as a picture in the same request |
| … a text or csv file | reaches it as its text |
| … a pdf, docx, zip, mp4, a huge log | reaches it as the path; the model opens it with its tools |
| … outside the session's folder, or in a session that asks for permissions | the same, with no question |
| … behind a slash command, a line break between | the command runs, and the file is attached |
| … sent into a running turn | the path alone; the model opens it |
| a bare picture path on a line of its own | ✗ claude takes it for a dropped picture and rewrites the box to `[Image #1] …`: the verified delivery (DELIVERY.md) refuses a box that is not its prompt |
| one file per line | ✗ more than two line breaks collapse the paste to `[Pasted text #1 …]`, as more than 800 characters do |
| a file name in Hebrew | ✗ the box is read back in visual order, so the delivery refuses it (the flow catalog's PQR-K9) |

So the prompt is the caption, ONE line break, and every file on ONE line: `Book this invoice⏎@"…\18391-invoice.pdf" @"…\18392.jpg"`. Ten
pictures and a short caption are 640 characters. Agentmaster's own box reader and fill check verified eight such screens, 62 to 120
columns wide.

#### 21.68.3 The way of one message

1. **It arrives** (`_dropTake`, asked before the voice notes' step in `_handleMessage`). The caption is read (`ReadDropCaption`), so what
   no file can go with is answered now. 👀 goes on the message. The file takes a place in its topic's LANE (§21.43), so whatever the user
   sends next waits behind it and the session gets both in order. The message is written down (`pendingDrops`), so a stop does not lose it.
2. **It is downloaded** on a thread of its own (`_dropLoop`: `getFile`, then the bytes; three tries at most, and a refusal is not tried
   again). An album stays open until no item came for 1.5 s: Telegram sends one message per file and no count.
3. **It is read** (`_dropDeliver`, the tick) as the text it stands for, through `_handleTopicMessage`: a queued prompt with its ticket and
   reactions, a `/steer`, the answer of an open question card, the backlog question for one sent while Agentmaster was closed. Three
   readings no file can be are skipped: the session's note (§21.59), a side question (§21.56) and the ❌ / ➕ gestures (§21.57.7).
4. **Without a caption it waits** (`waitingDrops`): "📎 **logo.png** is in. Your next message here goes with it." Several files wait
   together, and a captioned one takes the waiting ones along. The next plain message or `/steer` takes them (`_joinWaitingDrop`), the
   line goes, and the message is the prompt.

**A voice note sent after a file** gets no slot in the queue (§21.65) while the file comes in or waits: with one it would be ahead of the
file, and a message typed after it could take the file instead (`VoiceSlotVerdict::FileWaits`).

**Edits.** A caption changed while the file comes in, or while its prompt waits in the queue, replaces the words and keeps the file. A
caption added to a file that waits is its prompt. Another file put into the message is refused.

**A new thread** holds a file like any message, and downloads it once its session is up. In the main view a file opens a new session's
thread, named after its caption; an album is gathered first, or each of its files would open one.

**The topic of a waiting file stays.** An idle session's topic leaves the list after the idle grace; not while a file waits there or
comes in (`_dropHoldsTopicLocked`), and the card then names no time. A topic made again (/recreate) gets its waiting files with a new
line. A closed session's go with its topic.

**On the PC** the prompt shows the path. In Telegram every text shows the file by its name (`DropTextForDisplay`): the ticket, /queue, the
card, the "👤 You" line, a merge's preview.

#### 21.68.4 What is not taken

| what | the answer |
|---|---|
| a file over 20 MB (the Bot API's limit for bots) | "it is 48 MB, and Telegram lets a bot download 20 MB at most", when it arrives |
| a file in the 🔎 Search or the 🎤 voice2text topic, in a closed session's topic, in a topic being made again | why, and where to send it |
| a download that failed three times, or a file Telegram does not give | "📎 Not taken — invoice.pdf: …" |
| some files of an album | "📎 Not taken — …", then what is in: "Your prompt waits: send it without the rest?" with ▶ Send without the rest and 🗑 Drop them |

#### 21.68.5 The copies

- `%TEMP%\agentmaster\<4 hex>\<message id>-<name>.<ext>`: a folder per profile, since the message ids of two bots are counted apart.
- **Why TEMP works:** a packaged app's writes to `%LOCALAPPDATA%` are redirected into its package, where claude.exe would not find them.
  Writes to `%TEMP%` are not (measured with the package's identity, against a control in `%LOCALAPPDATA%`).
- **The name** is plain ASCII (`SafeDropFileName`): Hebrew would make the delivery impossible, and a shell's signs (`$`, `` ` ``, `&`, `;`)
  could run as a command once Claude quotes the path in a shell line — the name may come with someone else's file. What has no ASCII
  letter is the id alone.
- They are written whole or not at all (a `.part` file, then a rename) and carry Windows' temporary flag.
- **Deleted** at the bot's first start after Windows restarted (`_dropSweepCopies`), and at once by 🗑 Drop it.
- **Fetched again** when a prompt is about to go and its copy is gone (`_dropFetchMissing`, in the check before a send, §21.57.6): the
  bot remembers the newest 80 files by Telegram's own id. One that cannot be fetched is told in the topic, and the prompt goes.

#### 21.68.6 The code

- `MessagingDrop.h` (pure): which messages carry a file, the route of a thread, the names, the mentions, the records and their JSON, the
  texts. `ReadDropCaption` is in `MessagingModels.h`, beside the command parser it needs.
- `Messaging.Drop.cpp`: the service's half. Its batches live under the voice lanes' lock, its records in `MessagingState` (`waitingDrops`,
  `dropFiles`, `pendingDrops`).
- `TelegramApi::DownloadFile` ends with a stop now, and takes only a whole file: a body shorter than the server said is a failure. The
  voice notes gain both.

#### 21.68.7 Logs

hooks.log:
- `[msg] <id8> file message N is taken (invoice.pdf, 288 KB, caption 17 chars)`, `… joins its album (…)`, `[msg] file message N downloaded
  (288 KB, 640 ms)` or `… not taken: <why>`.
- `[nav] remote telegram file <id8> -> read | waits | joined | sent alone | dropped | failed | refused`.
- `[msg] <id8> file message N is taken again: the last stop cut its download off`, `[msg] <id8> the temporary copy of … was gone before its
  prompt went; downloaded again`, `[msg] files: N temporary copies from before the PC's restart deleted`.
- `[msg] the idle topic of <id8> waits: a file the user sent there waits for their words`.

#### 21.68.8 Tests

- `TestMessagingDrop` (94 checks, the pure half) and `TestMessagingDropService` (78, the real service without threads or a network):
  `tests/tests_messaging_drop.cpp`. Ten breaks, one at a time in a private copy (an idle topic deleted under its file, a note ahead of its
  file, a `$` kept in a name, …), each made them fail.
- The service tests found three faults of the first version: an edit during the download was swallowed, a file behind another one was
  downloaded only in its turn (and lost by a stop), and a file sent right after a start was taken twice.
- End to end, outside the repository: the real service with its threads, the real scheduler and the real HTTP client against a Bot API
  server on 127.0.0.1, from `getUpdates` to the text typed into the tab. 25 checks: the copy equals the file byte for byte, a download that
  broke off half way, an album while a turn runs, a copy that vanished, 🗑, a stop in the middle of a download and the start after it.

#### 21.68.9 Limits and open

- A caption in Hebrew or Arabic is not delivered: no right-to-left prompt is (PQR-K9). It is not the file's doing.
- A caption of three or more lines, or a prompt over 800 characters, is collapsed by Claude Code, which hands it back in
  `<pasted_content>` tags since 2.1.354. The delivery checks take them off (DELIVERY.md §21; a build without that fix reports such a prompt
  as not delivered although it arrived). A slash command that long is not run by Claude Code any more.
- Deleting ONE picture of an album in Telegram changes nothing; deleting the message with the caption takes the prompt out, as for any
  message (§21.57.6).
- A `/steer` album that waits for an OK goes into the queue when it is given, not into the running turn.
- Never run against Telegram itself yet: the checks below.

**Check after the build** (dev, the dev bot):
1. A photo with a caption in a session's topic: 👀, then ✍ on it; the tab gets the caption and `@"…\agentmaster\….jpg"`, and Claude
   describes the picture.
2. A PDF without a caption: "📎 … is in. Your next message here goes with it." Send /queue: the line stays. Send words: they go with the
   file and the line goes. Again, and speak a voice note instead of typing.
3. Three photos as an album with one caption: one prompt, three files. Then three without a caption, and ▶ Send them alone.
4. A file while a turn runs: its ticket names it ("📎 invoice.pdf"). Edit the caption: the PC's Prompt Queue shows the new words and the
   same path.
5. A file over 20 MB: refused at once.
6. A photo with a caption in "All" (Android): a new thread opens with the folder picker, and the new session's first prompt has the photo.
7. Restart Windows with a file's prompt still waiting: the copy is gone from `%TEMP%\agentmaster`, and comes back when the prompt goes
   (hooks.log names it).

## 22. Folder groups — the topics grouped by working folder (2026-10-17; discovery, DESIGN ONLY, nothing built)

> The user's questions (2026-10-17, session 0b1f8635): "Lets discover how can we make forums/groups to: Can you make groups
> optional? meaning we retain the view and access of all topics and optionally can open the groups view? Can two groups
> have same topic? I am interested in having groups per (workdir ?? inferred working directory)."

### 22.1 What Telegram allows (the Bot API reference and changelog up to 10.3 of 2026-08-24, read 2026-10-17)

- **A bot cannot create** a group, a supergroup, a channel, a chat folder or a community, and it cannot turn Topics on in
  a group: no such method exists in the reference or in any changelog entry from 9.0 to 10.3. The USER creates each group
  in the app (up to 50 a day; at most 500 groups and channels joined, 1,000 with Premium).
- **In a forum supergroup where the bot is an admin** with `can_manage_topics`, it does what it does in the private chat
  today: `createForumTopic` / `editForumTopic` / `deleteForumTopic`, messages into a `message_thread_id`. With
  `can_change_info` it also sets the group's title (`setChatTitle`, 1–128 chars) and photo (`setChatPhoto`). As an admin it
  receives every message of the group.
- **Adding the bot takes one tap**: `t.me/<bot>?startgroup=<parameter>&admin=manage_topics+delete_messages+pin_messages+change_info`
  opens a picker of the user's groups and adds the bot as an admin with those rights; the group then gets
  `/start@<bot> <parameter>` (up to 64 base64url characters), so the app learns which folder the group is for. Telegram
  Desktop has a known bug where the parameter is not sent when `admin` is given (tdesktop #25924); Android sends it. The
  other route, a `KeyboardButtonRequestChat` button (`chat_is_forum`, `chat_is_created`, `bot_administrator_rights`),
  grants the rights the same way; whether a client's picker offers "create a new group" is not documented — to try.
- **A topic belongs to exactly one chat** (`message_thread_id` is per chat). There is no topic shared between chats and no
  link between two topics.
- **Communities** (the Telegram update of 2026-07-14; Bot API 10.2 / 10.3: the `Community` class, `community` on
  `ChatFullInfo`, the `community_chat_added` / `_removed` / `_joined` service messages — read-only for bots): "several
  supergroups, channels, and bots linked together". The user makes one from a chat's profile ("Add Group / Bot to a
  Community") and adds chats to it (bots can be members); the community "can appear as one expandable item in the chat
  list" or as separate chats (the blog post; guides call the switch "Show as One Chat"). No limit on its chats is
  published.
- **Managed bots** (9.6: a bot asks the user to create a bot it controls, `t.me/newbot/<manager>/<username>`): a bot per
  folder would give each folder a private chat with topics, but every such bot needs its own @BotFather topics switch and
  its own poller, and an account owns at most 20 bots (40 with Premium), two of them taken already. Not a fit for 23+
  folders.
- **Flood budgets are per chat**: ~20 messages a minute in one group and ~30 per second for the whole bot
  (limits.tginfo.me). A second chat does not slow the first.
- **Inside one chat** the only grouping aids are the topic NAME (128 chars), the topic ICON (a custom emoji from
  `getForumTopicIconStickers`, editable) and the icon COLOR (one of 6 values, set at creation only).

### 22.2 The three answers

- **Optional, with every topic kept: yes.** The private chat with the bot stays the all-topics view, unchanged, and each
  session ALSO gets a topic in its folder's group (a mirror). The groups view is then the user's choice in Telegram: open a
  group, or put the bot and the groups into one community and fold it into one chat-list item that opens into the
  all-topics chat and one group per folder.
- **Two groups with the same topic: as copies, yes; as one object, no.** Each chat gets its own topic for the session. A
  message typed in any copy is a prompt to the same session; statuses, the card and the history are kept per copy. A copy
  costs its own calls, but on its chat's own budget: the private chat does not get slower, and the groups replay their
  history side by side (23 groups × ~18 messages a minute ≈ 7 calls a second, under the bot's ~30). One copy in the
  private chat plus one in the folder group is the proposal; a session in two folder groups (launch and inferred) is
  possible, not proposed.
- **Which folder** — measured on the release profile on 2026-10-17 (`tgresearch\groupkeys.py`, `inferkeys.py` in session
  0b1f8635's scratchpad; the 413 tabs that hold a topic, of 668):

  | Key | Groups | Notes |
  |---|---|---|
  | Launch folder (`SessionInfo::workingDir`) | 25 (30 for all 668 tabs) | NumSharp 100 topics, Agentmaster 77, TraderLab-options 62, BetterClipboard 29, OptunaSharp 22, idleon 19; 3 groups with one topic |
  | Launch folder, worktrees folded into their repo (the tab colors' `SessionColorKeyDir` in this install's mode) | **23** (27) | 1 group with one topic |
  | Inferred folder (the app's `InferWorkingDirectory`, run offline: this install colors tabs per launch folder, so nothing is inferred) | 49 | 88 topics (21%) in another group than their launch folder — some right (a worktree's sessions to their repo, sisyphusresearch sessions that work in OptunaSharp, options sessions on `Q:\AlphaVantage`), 33 in `C:\Users\ELI\.claude` (sessions that mostly read skills and memory), a few in `C:\Windows` / `K:\source`; ~38% of the sessions change their inferred folder at least once over their path list |

  A topic cannot move between chats: a session whose key changes would be deleted, re-created and replayed in the other
  group. **Proposed key: the launch folder with worktrees folded into their repo**, fixed when the topic is made, with a
  `/group <folder>` command to move one by hand. The inferred folder only later, opt-in, and frozen once the session has
  settled.

### 22.3 The design (a proposal)

- **A setting**: Folder groups **Off** (today) / **Mirror** (the private chat keeps every topic, a copy goes to the folder's
  group) / **Move** (folder groups only; the private chat keeps the 🔎 Search topic and a folder index).
- **Setup, per folder** (the bot cannot create groups): a 📂 list in the private chat names the folders that hold topics,
  each with a link that carries a one-time key (`startgroup` + `admin`). The user creates a group, turns Topics on, taps
  the link and picks the group. The bot binds the group to the folder (`/start <key>`), renames it to the folder's name,
  sets the folder's tab color as its photo, and fills it: topics in MOST RECENT order, history, cards. Optionally the user
  makes an "Agentmaster" community of the bot and the groups. A folder that loses its last topic keeps its group (the app
  never leaves a group by itself).
- **Inbound**: route each update by chat id to its destination, then by thread to its session; the owner check as today.
- **Code**: the one chat is hard-wired today (`chat_id = _ownerId` at ~16 send sites, `MessagingState::topics` one record
  per session, one flood window). Needed: destinations (per-chat topic maps, pacing, cards, history pumps, re-sorts and
  glyph renames), the bind handshake, group title and photo, the setting and its persistence (keyed by bot id and chat id),
  tests. Not small.

### 22.4 Cheaper, inside the one chat (no groups)

- The folder's name in every topic name (`🟡 NumSharp · fix the GIL`) and a per-folder topic icon (a custom emoji,
  editable; the creation color one of the 6, the nearest to the folder's tab color): the topics of a folder look alike and
  the topic list's search finds them by name (to check in the apps). No setup; one rename per topic.

### 22.5 Open decisions (the user's)

- **G1** Mirror or Move. **G2** the key: launch folder with worktrees folded (proposed), launch folder exact, or inferred.
  **G3** which folders get a group: every folder with a topic, or only the groups the user makes. **G4** a group's content:
  like the private chat (verbose / conversation-only per topic), or conversation-only always. **G5** §22.4 first, or with
  the groups.

Sources: [the Bot API](https://core.telegram.org/bots/api), [its changelog](https://core.telegram.org/bots/api-changelog),
[deep links](https://core.telegram.org/api/links), [bot features](https://core.telegram.org/bots/features), [request
buttons](https://core.telegram.org/api/bots/buttons), [the Communities post](https://telegram.org/blog/communities-editor-invisible-messages),
[a Communities guide](https://blog.invitemember.com/telegram-communities/), [Telegram limits](https://limits.tginfo.me/en),
[tdesktop #25924](https://github.com/telegramdesktop/tdesktop/issues/25924).
