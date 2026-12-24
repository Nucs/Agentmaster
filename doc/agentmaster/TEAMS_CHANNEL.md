# Agentmaster — the fleet in a Teams channel, posted as the owner (no bot)

> **Status: BUILT, and NOT COMPILED (D-C11).** The design of 2026-11-18 (D-C1 to D-C12) and its second version of
> 2026-12-23 (§15; D-C13 to D-C17, approved by the owner in a design review) are in the code: milestones M1 to M8 (§13)
> and M9 to M16 (§15.13). No line of it was compiled or run on the PC that it was written on. The owner compiles it and
> runs its tests at home, and the checks that only the owner's own channel can answer are open ([`TEAMS.md`](TEAMS.md)
> §15.2). The research, the measurements and the bot shapes are in TEAMS.md (§15 measures this shape). This connector
> needs **no administrator, no app registration and no bot**: it works in a locked-down tenant (TEAMS.md §3) through two
> delegated tokens that a normal user already has.
>
> **How to read this document.** §0 to §12 describe the connector as it is built. Where a rule has its exact wording in
> §15 — the sign rule, one install per channel, the channel's kind, Graph's clock, the poll's pace, a thread's read,
> the age rule, sending, the state store, the features of §15.12 — the earlier section says the rule in a line and
> names its place. §15.1 is the audit that led to the second version, §15.14 what was measured for it, and §13 and
> §15.15 say what each milestone built and what was found on the way.

## 0. Summary

- Agentmaster mirrors the fleet into ONE private channel that the owner picks in the cog. It writes AS THE OWNER through
  Microsoft Graph. It routes each Graph call to a token that can make it (§4).
- **Per session, one thread.** The thread's root post is the session's card: its subject is the state icon, the color
  square and the title; its body is the card and a line of the emoji actions that fit the state. The replies are the
  conversation: prompts, final replies, questions, pictures.
- **A legend post** explains every emoji action and carries the fleet board. The owner pins it once by hand (Graph
  cannot pin in a channel); Agentmaster edits it in place.
- **Buttons are emoji reactions** (TEAMS.md §15.4). Agentmaster reads the owner's reaction, acts, and removes it.
- **Alerts are @mentions of the owner** (TEAMS.md §15.1 #11): at the end of a turn, when Claude needs the owner, and on
  an error. Every other post is silent.
- **Inbound is polling** (the owner's choice): one small delta read per poll, every 5 s, 20 s or 60 s (§7.3, §15.7).
- **A new post by the owner opens a new session**, its text the first prompt (§9). Posts of other tools in the same
  channel (a marker prefix) and Agentmaster's own posts never do.
- It runs beside the Telegram bot: each connector keeps its own state; either one or both can be on.
- **Every post starts with a sign** (🤖 Claude, 👤 the owner's words written elsewhere, ⚙️ Agentmaster), and a message
  that starts with one is never read as the owner's (§15.2). **One install works in a channel at a time** (§15.3). The
  channel must be **private**, and the owner confirms that they are its only member (§15.4). `teamsInbound` says how
  much the owner's Teams account may do on the PC (§15.6).

## 1. Decisions (the owner, 2026-11-18)

| # | Decision | Choice |
|---|---|---|
| D-C1 | The shape | Bot-less, in a channel, as the owner. **No administrator, ever.** |
| D-C2 | v1 scope | The mirror and the cards; emoji actions; prompts from Teams; pictures and extras (the screen, the whole conversation, `/status`, the history replay, the 🔎 Search thread). |
| D-C3 | The channel | A setting (team and channel), first the owner's existing private channel, which other tools may also use. |
| D-C4 | Which sessions | All Claude tabs (no folder filter). Every mirrored message becomes the company's data (retention, eDiscovery). |
| D-C5 | Identity | Two tokens, routed by capability: the Azure CLI's (post, edit) and an app the tenant already allows (read, react, post, upload). §4. |
| D-C6 | Inbound | Polling, with Microsoft's "poll once a day" rule knowingly not followed (TEAMS.md §2.11). No push, no public endpoint. |
| D-C7 | Poll cadence | v1: 5 s while hot, 30 s normally, 90 s after an hour with no change. Replaced by D-C14 (§15.7): 5 s for 10 minutes after a trigger, 20 s for the next 60 minutes, 60 s after; a session's state change polls too. §7.3. |
| D-C8 | Alerts | An @mention of the owner: a turn ends; Claude needs the owner (a question, an approval, a menu: with high importance); an error. Not when an action that the owner started finishes. |
| D-C9 | A new post by the owner | Always a new session, its text the first prompt (the new-session steps ask what is missing). |
| D-C10 | Documentation | Generic: nothing specific to one company or tenant. |
| D-C11 | Verification | No compile on the work PC. The owner compiles and runs the tests at home. |
| D-C12 | Where the code lives | The main checkout, branch `feature/teams`. Before the first push, the Teams work is squashed onto a fresh branch, so no tenant-specific text stays in the history. |
| D-C13 | Several installs on one channel (2026-12-23) | **One install per channel.** The first install takes the channel and says so in the legend's thread; any other install stays silent until the owner presses Take over. §15.3. |
| D-C14 | Poll cadence (2026-12-23; replaces D-C7) | The owner's words: "5s for 10m, 20s for 60m, 60s for the rest and the session's state change also triggers a poll." A trigger is an alert or the owner's own action in Teams. §15.7. |
| D-C15 | Claude's questions from Teams (2026-12-23) | Emoji picks; typed words for the owner's own answer; "with legend above the question". §15.12. |
| D-C16 | A new session's steps (2026-12-23) | Three steps (folder, model, window), "with ability to set default for a period of days, 1d, 7d, 14d, 1m, 3m". §15.12. |
| D-C17 | The v2 design (2026-12-23) | §15, shown to the owner as a design review of six pages and approved with "write the documents and build it". |

## 2. What the owner sees

```
The private channel (posts layout; the chat layout works the same)
 ├─ 📌 Agentmaster · legend and fleet     ← pinned by the owner; Agentmaster edits it
 ├─ 🟡 🟦 drag crash fix                  ← a session's thread; the root is the card
 │     card: 🟡 Waiting for you since 14:09 · 🟦 drag crash fix
 │           /source/app · main · opus · max · 182K · Runner Auto · 0 queued
 │           🖼️ screen · 📊 status · ↩️ Enter · 📜 all · 🔀 fork · 🌙 park · 🔄 restart
 │     ├─ 👤 You · 14:02 · typed at the PC: fix the drag crash       👀 → 👨‍💻 → 👌
 │     ├─ 🤖 the final reply (formatting, tables, code) · @Owner      ← the turn's one sound
 │     ├─ ❓ Claude asks: … 1️⃣ … 2️⃣ …  · @Owner, IMPORTANT             ← answered by a reaction
 │     └─ 👤 the owner's reply → a queued prompt                      👀 → 🫡 → 👨‍💻 → 👌
 ├─ 🔎 Search                             ← replies are search requests
 └─ (the owner writes a new post)         → a new session; that post's thread is its thread
```

## 3. Feature map

✅ the same or better · 🔧 compensated (how) · ✖ given up.

| Telegram | In the channel |
|---|---|
| A topic per session; its name | ✅ A thread per session; the root's subject (edited with the body, always both: a body-only edit clears the subject, TEAMS.md §15.4) |
| The sticky card | ✅ The root post, edited in place; never re-posted |
| The mirror, formatting | ✅ Replies; HTML with tables and code blocks; up to 80 KB a post (split at 60 KB) |
| Status reactions | ✅ The same emoji |
| One sound per turn | ✅ An @mention of the owner (§6.4) |
| Topics in recent order | ✅ Teams orders threads by their latest activity |
| No lost message while closed | ✅ The delta read at start; a reply under 10 minutes old runs, an older one is offered, one older than a day is history (§7.4) |
| Card buttons, question cards, menus | 🔧 Emoji reactions and the legend (§8) |
| The new-thread wizard | 🔧 Numbered replies answered by reactions (§9) |
| The pinned directory | 🔧 The legend post, pinned by hand |
| Deleting idle topics | 🔧 Threads stay; the card says idle or closed, and the thread sinks |
| Deleting a message | 🔧 Edited down to "·" (a delete needs an administrator) |
| Instant answers | 🔧 Polling, 5 s while hot |
| You and Claude look different | 🔧 Every post is the owner's; Claude's start with 🤖 |
| Unread marks per topic | ✖ The owner's own posts are never unread |
| Voice notes | ✖ Channels have no voice messages |
| The "/" command menu, the typing indicator | ✖ Typed commands still work (§7.5) |

## 4. Identity and tokens

### 4.1 The two sources

- **The Azure CLI** (`TeamsAuth::AzureCliSource`): runs `az account get-access-token --resource
  https://graph.microsoft.com --output json` (with `--tenant <the app token's tid>` once that is known) in a hidden child
  process (`RunClaudeCapture`: a kill-on-close job), and keeps the token until 5 minutes before it expires (the earlier
  of `expires_on` and the token's `exp`). Its scopes are fixed by Microsoft for every tenant; the one that matters is
  `Group.ReadWrite.All`. The run is detached: no caller and no Stop ever waits for it; a failed run is not repeated for a
  minute. `az` is searched on the PATH only (never the current folder), then in the installer's folder. No `az`, or no
  sign-in: the status line says "the Azure CLI: run az login". A CLI signed in as another account than the app's is not
  used (Agentmaster never posts as someone else).
- **An app the tenant already allows** (`TeamsAuth::AppSource`): a public client id and a tenant in the settings (§10).
  The device-code flow (`POST /{tenant}/oauth2/v2.0/devicecode`, scope `https://graph.microsoft.com/.default
  offline_access`) shows a code and an address in the status line and in `hooks.log` (`[teams] sign in: open … and enter
  …`), and Agentmaster asks the token endpoint at the interval Microsoft names. A code is offered once per Apply (each
  start and each Save of the settings) while the app has no stored sign-in or Microsoft refused it; the cog's **Sign in**
  (M7) asks for one at any time. The refresh token goes to Windows Credential Manager (`Agentmaster:messaging:teams:<profile
  leaf>`) as UTF-8, over several credentials (`…#2`, `…#3`) when it is longer than the 2,560 bytes one credential holds;
  the first one's user name `teams:<parts>:<client id>` names the count and the app, so a changed client id asks for a new
  sign-in. Every new access token comes from it, and a rotated refresh token replaces it. A refused refresh (a 4xx:
  `invalid_grant`, a revoked consent, a password change) stops the refreshes until a new sign-in.
- Agentmaster never prints, logs or stores an access token, a refresh token or a device code; the log names a token's
  owner, its scopes and its expiry. A bearer token travels to `graph.microsoft.com` only (`GraphRequestPath` refuses any
  other host, a link from an answer included), and WinHTTP follows no redirect with it.

### 4.2 Capabilities (measured, TEAMS.md §15)

| Operation | Scopes that work | The Azure CLI | A typical allowed app |
|---|---|---|---|
| Post a root or a reply (also with `hostedContents`) | `ChannelMessage.Send`, `Group.ReadWrite.All` | ✅ | ✅ |
| Edit (PATCH) | `ChannelMessage.ReadWrite`, `Group.ReadWrite.All` | ✅ | ✖ |
| Read messages, replies, delta | `ChannelMessage.Read.All` (`Group.*` is refused for reads, although documented) | ✖ | ✅ |
| Set or unset a reaction | `ChannelMessage.Send` | ✖ | ✅ |
| Upload a file to OneDrive | `Files.ReadWrite`, `Files.ReadWrite.All` | ✖ | ✅ |
| Delete (`softDelete`) | `ChannelMessage.ReadWrite` only | ✖ | ✖ |

- **The router** (`PickTokenFor`, pure) reads each token's `scp` claim and picks, per operation, the first source whose
  scopes can make it, the app first for post, read, react and upload, the CLI first for edits. A 403 marks that
  source unusable for that operation for 30 minutes and the call is tried once with the next source. A 401 renews that
  source's token and sends the call once more. The log has one `[teams] routing: posts …, edits …, reads …, reactions
  …` line whenever the routing changes.
- **No source for an operation** degrades the feature, and the status line says which: no edit → a state change is a
  short reply in the thread instead of a card edit; no read → no inbound (a mirror only); no react → status words
  instead of reactions; no upload → pictures only inline, never files.
- **The owner** is the `oid` claim (and `name`) of the app's token: the @mention target, and the test "did the owner
  write this?" (§7.2).

## 5. The channel and its threads

- **State:** one store per channel, `<profile>\messaging\teams\state-<8 hex of the team and the channel>.db`
  (`ChannelStateDbLeaf`), so a channel switched away from and back to finds its threads again. It is the Telegram bot's
  row store (`Msg::StateDb`, SQLite): one row per thread — the root id, what the card shows (its hash, its facts' hash,
  its state line, the model, the effort and the context size), the transcript cursor, the thread's read memory and the
  posts Agentmaster made in it that no read met yet — and one head row with the legend's and the Search thread's root
  ids, the watched messages (§7.2), the delta link, the new sessions' defaults and what the owner was told. Every save
  is durable and writes only the rows that changed. A store that cannot be used is never worked around (§15.11).
- **A thread is created** when a session qualifies by Telegram's rule (`QualifiesForThread` = `QualifiesForTopic`: a
  Claude tab that is not Idle, pinned, or used within the idle grace — `messagingIdleGraceMinutes`, one setting for both
  connectors), and never deleted. The root is posted with the subject and the card (signed ⚙️: never read as the owner's
  new session, §15.2); the history replay follows (§6.3), then the live mirror. A failed root post is tried again a minute later.
- **The card** (`CardFactsFromSession` → `BuildCardHtml`, `CardSubject`) is edited on a change of state, title, facts or
  legend line, at most once per 10 s per card (changes in between are merged), always subject and body together. A card
  edit answered 404 means the owner deleted the thread: its record goes, and the next pass makes a new thread with the
  whole history. With no source that can edit (§4.2), a changed state line is posted as a short reply instead.
  Under its title the card shows the automatic restart that its window plans and the session's note (§15.12); its last
  line names the install and the session (§15.11). Which edits are worth a call is §15.10's rule.
- **An idle or closed session** keeps its thread. A session that leaves the live set gets its transcript finished (it
  rests: a held text is its final reply) and its card brought up to date ("· closed") once. A session that opens again
  continues in it.
- **The legend post** is created at the first start ("📌 Agentmaster · legend and fleet"), and its fleet board is
  edited at most once a minute when the fleet changes (the board without its clock word decides: an unchanged fleet is
  never edited). The board lists every live Claude tab, the most recent first, at most 50 (`kLegendFleetMax`; the rest
  are counted), each linked to its thread. A failed post is tried again a minute later; an edit answered 404 (the owner
  deleted the post) makes a new legend. The status line asks the owner to pin it until the owner reacts 👍 on it once
  (the only signal Agentmaster can see).
- **The 🔎 Search thread** is created at the first start; its replies are search requests (§9.3).

## 6. Outbound: the mirror

### 6.1 What is posted

- Read from the session's transcript with a per-session cursor (complete lines only, at most 1 MiB a pass, every 2 s),
  classified by Telegram's own `ClassifyTranscriptLine`; the decisions are `MirrorLines` (pure, tested).
- Posted at once, silently: a turn's prompt, a message typed while it ran, an answer, a slash command (Telegram's "👤 You"
  lines), an interrupt. At once with an alert: a plan (NeedsYou), an API error (Error).
- **A question** (an `AskUserQuestion` call) is shown by its DIALOG when this connector took its request (§15.12): the
  dialog's replies are the question, and the mirror posts nothing for it. The request comes over the ask pipe about a
  second after the transcript's line, so the mirror holds a fresh question for `Msg::kAskPairWaitMs` (8 s from the
  line's own time). A question that no dialog takes — a claude without the question hook, a mirror install, a line read
  after a restart — is posted with its options numbered and the line "Answer it at the PC: this one cannot be answered
  from Teams" (`ShowOnlyQuestionHtml`), with its alert when it is fresh. No commit passes a held question.
- **An answer's line** ("👤 You answered …") ends with where the answer was given when a dialog showed the question:
  "answered from Teams", "answered in Telegram" or "answered at the PC" (`QuestionAnsweredNote`).
- **A text is held** until what follows tells: a tool call, a question, an error or another text makes it a remark
  (posted only with `teamsVerbose`, in one narrative post with the tool lines and failed tools); the turn's end makes it
  the **final reply** ("🤖 Claude · 14:05" + the reply), posted with the turn's alert. The turn ends when the text's own
  stop reason ends it, when the next turn's prompt arrives, or when the session rests (not Running, not Needs approval,
  or closed) and every complete line was read.
- **The cursor is committed** only when the posts that cover it are answered, and never past a held text: a restart reads
  again what was not posted (at least once; a post whose answer was lost may show twice), and a held text is never lost.
  A post given up after its retries commits too (it would only fail again).
- Every post starts with a sign — Claude's 🤖, the owner's 👤 line, Agentmaster's own ⚙️ — so the channel tells them
  apart, and no read takes one for the owner's words (§15.2).

### 6.2 Formatting

- Telegram's HTML builders are reused (`BuildPromptLineHtml` and the others), then `TeamsHtmlFromTelegramHtml` (pure)
  adapts them: `\n` → `<br>` outside `<pre>`; `<tg-spoiler>` → a plain `<span>`; `<blockquote expandable>` →
  `<blockquote>`; code blocks keep their language.
- A post longer than 60 KB is split at a block boundary (`SplitTeamsHtml`, pure).

### 6.3 The history replay

- When a thread is created for a session that already has a conversation, its history is posted oldest first,
  packed into posts of up to 60 KB, paced behind the live traffic (§6.5). Nothing in it rings.
- It reuses Telegram's pipeline: windows of 1 MiB of complete lines (growing ×4 to 64 MiB for one giant line; a longer line
  is skipped), `SplitHistoryWindow` (whole turns, a fork's copied lines included), `PlanHistoryPosts` (Telegram's history
  form: the conversation, plus the narrative with `teamsVerbose`), then `PackHistoryPosts` joins consecutive entries into
  one post with a blank line between them (Telegram's 4,096-character limit does not apply). One window is in flight per
  thread; each post commits the newest turn end it holds.
- The replay's last window stops before the **newest turn** (`CutNewestTurn`): the live mirror takes that turn, so a turn
  that is still running continues live, and one that ended within the last 10 minutes alerts like any other.

### 6.4 Alerts (D-C8)

- **A turn ends:** the turn's final reply @mentions the owner (`<at id="0">name</at>` and its `mentions` entry).
- **Claude needs the owner:** a question or a plan post @mentions the owner, with `importance: high`. A permission prompt
  is in no transcript: ENTERING Needs approval (a recent change, not a state restored at a start) posts "🟠 Claude needs
  your approval · on the card, ↩️ presses Enter (it takes the highlighted choice) and 🛑 presses Esc" with the same
  alert, unless a question or a plan alerted within the last 30 s. The notice carries the terminal's screen as a picture
  when the hosting window gives it within 6 s (§15.12); a question dialog that opens meanwhile takes the notice's place.
- **An error:** the API error post @mentions the owner.
- Each of these is one alert: a turn that ends in a question has no final reply, so it alerts once; a turn that asks a
  question and then goes on alerts for the question and again for its final reply (both need the owner).
- **Only fresh items alert:** an item older than 10 minutes (`kAlertFreshMs`) — a backlog the mirror reads after a
  restart, the newest turn handed over by a history replay — is posted silently. A history replay never alerts. The alert
  rides the last part of a post that is split.

### 6.5 Pacing (`TeamsOutbox`)

- One queue of calls for the channel, in priority order: answers to the owner's actions, alerts, the live mirror, card
  edits, the history replay, the legend board.
- **Lanes:** every post into a session's thread (its root, its history, its mirror, its notices) is in that session's lane,
  and a lane's posts go out strictly in their order — a retry in back-off holds its lane — so a thread never shows a reply
  before its prompt whatever their priorities. Card edits and the legend have no lane (a newer edit supersedes an older
  one). A thread's post that no token can make waits in its lane (30 s, then again) instead of being dropped.
- At most one call every 1.2 s for the whole channel (Graph allows 1 per second per channel and per user, about 83 % of
  that sustained; reactions count too). A 429 holds the whole channel for its `Retry-After` (5 s without one, 10 minutes
  at most) and keeps the call's place; a 5xx or no answer retries 1 s, 2 s, 4 s … 60 s and gives up after 8 attempts
  (about 2 minutes, logged). A call no token can make is answered at once ("no token can edit"), and the feature
  degrades (§4.2).
- The queue is kept in memory (a stop drops it, logged with the count); the durable journal of the Telegram outbox
  (MESSAGING_OUTBOX.md) is a later step. A message POST whose try got no answer is LOOKED FOR in the channel before it
  is sent again (§15.10).

## 7. Inbound: polling

### 7.1 The poll

- **At start:** the install first passes its checks — the channel's kind, the legend, the lease (§15.3, §15.4) — and
  nothing of the channel is acted on before that. The delta read is then drained (all pages) to a delta link. What the
  first read lists is judged by its AGE, by Graph's clock (§7.4): no memory of "this run" decides.
- **Each poll:** one `GET` of the delta link. An unchanged channel answers in ~600 bytes. Each root in the answer is a
  thread that changed: a new or edited root, a new reply, or a reaction on any of its messages (measured, TEAMS.md §15.1
  #14b). Then at most 8 thread reads, the threads with an open watch first; a thread that did not fit is read at the
  next poll (§15.7).
- A poll reads at most 20 pages; each page's roots are noted at once and the link is saved after every page, so a long
  first sync goes on at the next poll from where it stopped. A link that is no longer good (400, 404, 410) is dropped and
  the next poll syncs from the channel's start. The delta returns an old post again when a reply or a reaction is added
  to it, and that does not make it new: a new post is handled once (`ChannelState::doneRoots`), and a re-sync's roots
  are known by their threads and steps. The poll waits for the tick's state load at a start; with no source that can
  read, it looks again every 30 s; with `teamsInbound: none` it does not run (§15.6).

### 7.2 A changed thread

- **A session's thread:** (a) the root's reactions, compared with the last set read → card actions (§8); (b) the
  thread's replies, read by pages against the thread's memory (`GET replies?$top=50`, newest first, until a reply the
  thread has seen: §15.8) → the owner's replies → prompts and commands (§7.5); (c) the reactions of each WATCHED reply
  in the thread (an open question, a confirm, a queued prompt, a hold's notice), taken from the page just read, or by
  a `GET` of its own for an older one.
- **The legend:** its reactions (➕ says how a new session is opened, §9.2), and the owner's replies under it:
  `/defaults`, `/status`, `/help` (§9.2).
- **The 🔎 Search thread:** the owner's number emoji on the newest answer, then the owner's new replies: search
  requests, picks, `/clear` (§9.3).
- **A post whose new session is under way** (its step waits, or this run started one for it): the step's reactions and
  the owner's replies under it (§9.1).
- **A new root:** the owner's (§15.2's tests: not another user's, no system message, no sign, no marker prefix of
  another tool — `teamsForeignMarkers`), handled once (`ChannelState::doneRoots`) and by its age (§7.4) → a new session
  (§9).
- **Anything else** (other tools' threads and replies) is ignored.
- **"The owner wrote it"** is the sign rule (§15.2, `ClassifyInbound`): `from.user.id` is the owner, the message is no
  system message and is not deleted, its text starts with none of the three signs and with no marker of another tool,
  and its id is not in the thread's list of Agentmaster's own posts. Nothing in it depends on a memory that a restart
  or a lost answer could lose. Agentmaster's own reactions are journaled when they are queued, and never read as
  actions.
- **The fingerprint** (`PostFingerprint`: an FNV-1a hash of a post's plain ASCII letters and digits, lowercased — what
  Teams rewrites in a stored post, emoji, spacing and tags, does not count) is no test of the reader any more. It finds
  a post whose send got no answer, before that post is sent again (§15.10).

### 7.3 Cadence (D-C14, `NextPollDelayMs`, pure)

The owner's pace of v2 (§15.7), counted from the last trigger — an alert that Agentmaster posted, the owner's own
action in Teams, or the connector's start:

| Time since the last trigger | Next poll |
|---|---|
| Under 10 minutes | 5 s |
| The 60 minutes after that | 20 s |
| After that | 60 s |

- A session's state change makes one poll soon, never sooner than 5 s after the poll before it (`NextPollAtMs`).
- A `GET` never follows another within 1.25 s (Graph allows 1 read per second per channel, and counts about 83 percent
  of that over a longer window). A 429 waits its `Retry-After` and doubles the next delay once.
- v1 polled every 5 s while the owner acted in the last 2 minutes or ANY session waited for the owner, every 90 s after
  an hour with no change, and every 30 s otherwise (D-C7).

### 7.4 The backlog

- **Age decides, by Graph's clock** (§15.5, §15.9; `ClassifyAge`, the Telegram bot's `Msg::IsBacklogUpdate`): a reply
  or a new post younger than 10 minutes when it is first read acts. An older one, up to 24 hours, is not run:
  Agentmaster answers it, "📥 written 2 h ago: “…” — react ✅ to send it now, ❌ to drop it" (`BacklogOfferHtml`; for a
  new post ✅ opens its session), and watches that answer for 2 hours (a `Watched` entry of kind Backlog, in the store).
  One older than 24 hours is history: it is remembered as read, and nothing is posted. So a restart of seconds changes
  nothing for the owner, and the first read of an old channel posts no offer.

### 7.5 What a reply in a session's thread does

- The changed thread is read by pages against its memory (§15.8), all or nothing. The owner's new replies
  (`ClassifyInbound`, §15.2) are remembered, and the state is saved, BEFORE the first one runs; they are handled oldest
  first.
- A plain text, or a Claude Code command that leaves a record (`/compact …`): a queued prompt, built field by field as
  Telegram's (next in line before the runner's own prompts; the Autorun origin; the question guard's pass; `remoteSource`
  `teams:<reply id>`; `RemotePromptWait` stamps a waiting one); a dormant tab is started. A bare `/add-dir` gets its usage
  line (its path input cannot be filled from here).
- **Its status** shows on the owner's reply as one emoji at a time (`PromptStatusToShow`): 👀 only when the prompt has
  waited longer than 5 s, 👨‍💻 while its turn runs, 👌 when the turn is over, ⚠️ when it failed; the follow ends at 👌 or
  ⚠️, when the queue no longer holds the prompt, or after 6 hours. With no source that can react (§4.2) no status is
  shown.
- The mirror posts no "👤 You" line for a prompt the owner wrote in the thread (their own reply is there): the prompt's
  compare form (`NormalizePromptTextForCompare`) is matched once in its transcript echo.
- A command: Telegram's parser (`ParseRemoteCommand`) and its meanings. In the code now: `/steer` (MessagingSteer.h: sent
  NOW when the session can take it, else first in the queue, with Telegram's answers), `/enter` (MessagingEnter.h: ONE
  Enter, read back by the hosting window), `/interrupt` (one Esc, at most one per 3 s per session: two open Claude Code's
  Rewind menu), `/deactivate` (parks a tab at rest; during a turn it points to the card's 🌙 and its confirm), `/status`
  (📊's report), `/screen` (🖼️'s picture), `/allscreen [level] [diffs] [last]` (📜's pictures; Telegram's parser and
  its words, `ParseAllScreenArgs`; other words get the usage line, `AllScreenUsageHtml`), `/forksession [model]` (🔀's
  fork, with a per-launch model), `/newsession [model]` (a new session in this session's folder, Telegram's in a topic:
  no first prompt; its own thread comes up, `_newSessionTeams`), `/help`; and since M15 `/queue` (what waits, §15.9), `/note` (the session's note),
  `/retitle [wish]` (a new title written by AI) and `/btw <question>` (a side question, answered here while the session
  works) — §15.12. A refused Claude Code
  command says why (`RefusedCommandHtml`); the rest come later and say so. Every window action's answer
  is the hosting window's own words; with no window hosting the tab, the owner is told so (`AnswerOnce`).
- While a question dialog of the session is open in the thread, a reply that is no command is the owner's ANSWER
  (§15.12): "2: words" for question 2, words alone for the first open question, "1" or "1,3" for options. A command
  stays a command. Agentmaster sets 👌 on a reply it took.

## 8. Emoji actions

- **The legend** is TEAMS.md §15.4's table: on a card 🖼️ 📊 🛑 ↩️ 📜 🔀 🌙 ☀️ 🔄, and 🔁 ✋ while the card shows a
  planned automatic restart (§15.12); on a question 1️⃣–🔟, ✅, ❌; ✅ on a confirm; ❌ ⚡ ⏫ on a queued prompt (§15.9);
  ▶️ on a notice that a tab waits (§15.12); a number on a step under a new post and on a search answer; ➕ on the
  legend.
- **Matching:** emoji compared without U+FE0F (`NormalizeEmoji`); only an emoji of the owner, newer than the last read,
  on a message whose kind allows it (`ActionForReaction`, pure).
- **Acting** goes through the same `ServiceHooks` as Telegram: 🖼️ → `sessionAction "screen"`, drawn by `ScreenImage`,
  posted inline; 📊 → the `/status` report (`ClaudeStatus`); 🛑 → `"press-esc"`; ↩️ → `"press-enter-key"` (the RAW
  key, §15.9; the typed `/enter` keeps `"press-enter"` and its check); 📜 → `ConversationImage`, posted as pictures;
  🔀 → a fork launch (asking interrupted / uninterrupted when the session needs it, by a numbered question); 🌙 →
  `deactivateSession`; ☀️ → `"start"`; 🔄 → `restartSession`.
- **Consume:** before it acts, Agentmaster removes the owner's emoji (the card stays free for the next press); the
  action's own answer (a reply in the thread) says what happened or why not. No 👌 is added to the card: it would stay
  there for good.
- **Read:** a changed thread's root reactions are compared with the last set read (`DiffReactions`); only what the owner
  ADDED since, minus Agentmaster's own (the journal) and the status emoji (`OwnerReactionsToAct`), acts. An emoji that
  is 10 minutes old or older by Graph's clock when it is read is removed and not acted on (a note says to add it
  again). Only an emoji that the legend gives a meaning on that kind of message is taken at all: any other emoji of
  the owner's stays where it is (§15.9). The watched replies of the
  thread (a confirm, a backlog offer, a queued prompt) are read one by one, and a watch acts once: its first meaningful
  emoji ends it. A question's reply is the exception: it takes EVERY pick the owner set since the last read, each emoji
  is removed as it is taken, and its watch stays until its dialog ends (§15.12).
- **In the code now:** 🖼️ posts the screen as a PICTURE (the window's styled `screen-snapshot`, drawn by
  `RenderScreenSnapshotPng` on a worker, posted inline as the post's own hosted content, `BuildImagePostJson`; a snapshot
  that does not parse falls back to its text, `ScreenTextPostHtml`), 📊 posts Telegram's status report (the heartbeat, the
  transcript's facts, the account, the plan usage: `BuildClaudeStatusReport`, one report at a time process-wide), 🛑 one
  Esc, ↩️ the raw Enter key (§15.9), 🌙 a park (a confirm during a turn), ☀️ starts a parked tab, 🔄 a restart after its confirm
  (KeepInterrupted: the PC asks nothing); 📜 draws the whole conversation as pictures (below); 🔀 forks the session
  (below). ✅ / ❌ on a backlog offer sends or drops it; ❌ on the owner's queued prompt takes it out of the
  queue while it waits (the watch ends when it is sent). A number emoji on a step under a new post picks that folder, model
  or window (§9.1), and one on the newest search answer opens that session (§9.3);
  ➕ on the legend answers under it that a new post opens a session (§9.2).
- **📜 and `/allscreen`** (Telegram's §21.39, `_allScreenTeams`): the WHOLE conversation drawn from the TRANSCRIPT, never
  the terminal (a fullscreen Claude Code keeps no scrollback), so no window is asked and a parked tab or a closed session
  draws too; a fork with no turn of its own draws its source's. `RenderConversationImages` runs on a worker; each part is
  posted inline in the session's thread as soon as it is drawn (the lane keeps the order), captioned "📜 <title> ·
  conversation (full + diffs) · 2/4 · turns 12–31" (`AllScreenCaptionHtml`). The level: the one typed, else the cog's
  Messaging tab's (`messagingAllScreenLevel`, one setting for both connectors; Full unless set otherwise). Parts are cut
  at 8,000 px (`kAllScreenPartHeightPx`, Telegram's are 32,000 px documents): each must be a post of its own under 2.8 MB
  of PNG — an ESTIMATE, not measured in Teams (TEAMS.md §15.4, O8); a part past it is told in words. Ten parts at most; a longer
  conversation keeps its most recent rows, and a line says how much was left out and which typed level draws more
  (`AllScreenCutNoticeHtml`). One drawing at a time in this connector and one per session (a long transcript holds
  hundreds of MB while it is drawn); a Codex session is refused.
- **🔀 and `/forksession [model]`** (`_forkTeams`): a fork of the session in its folder. A Claude Code source is assessed
  first with the PC's and Telegram's one rule (`AssessForkContinuation`, HOOKS.md "Interrupted turns"; situation B while
  `resumeApiErrorTurns` is on, C always). When the fork would continue the source's turn by itself (A: the source runs, or
  stopped mid-turn), wait at its API error (B) or wait at the owner's interrupt (C), a question is posted in the thread
  (`ForkQuestionHtml`, Telegram's words): "1️⃣ Fork interrupted" and "2️⃣ Fork uninterrupted", each saying what it does in
  that situation; react within an hour, ❌ for no fork. It is watched as `MessageKind::ForkChoice` (persisted as "fork";
  the situation, the folder, the title and the model in its payload, `ForkQuestionPayload`), and an answer launches
  Telegram's choice (`ForkChoiceFor`: A Interrupted / Uninterrupted; B TakeBackAndInterrupt / TakeBackAndContinue; C
  Uninterrupted / TakeBackAndContinue). Nothing to ask, or a Codex source: the fork goes Uninterrupted at once. The
  launch (`_launchForkTeams`): "🔀 Forking it into a new tab…", then `ServiceHooks::launchAnswered` (Fork; the source's
  title, from which the window derives the fork's own). Its answer takes the new session's path (queued, settled on the
  tick, `LaunchAsk::askedIn`): opened, the thread names the fork, and the fork gets a thread of its own at the next pass
  even when Telegram's rule would not list a new idle tab (`_wantThread`); refused, the reason (`RemoteLaunchRefusalText`).
- **Confirm:** 🔄 always, and 🌙 during a turn: Agentmaster replies "Restart <title>? … React ✅ within 60 s"
  (`ConfirmPostHtml`), watches that reply for 60 s from its answer, and acts on the ✅; ❌ answers "Not done".
- **Questions** (`AskUserQuestion` through the ask registry, beside the Telegram bot: the registry takes several
  connectors, INTERACTIVE_TOOLS.md §10.7): one reply per question with its legend and its options numbered; a number
  picks (one question of one pick: answered at once; several questions or several picks: the answers step, then ✅);
  a text reply is the owner's own answer. §15.12 has the design, §15.15 (M13) what the code does. `/add-dir`'s menu is
  not shown in Teams: its dialog is no `AskUserQuestion` call. The owner answers it at the PC or in Telegram, or takes
  its highlighted choice with the card's ↩️ (🖼️ shows which one that is).

## 9. New sessions and Search

### 9.1 From a new post (D-C9)

- **Which posts:** the owner's new post (§7.2's rule). Its age decides (§7.4): younger than 10 minutes, its steps are
  asked; up to a day old, a session is offered first (✅ opens it); older, it is history. A post is handled once — in a
  run by `_wizardRoots`, across runs by `ChannelState::doneRoots` in the store —, because every reply under it changes
  it again in the delta.
- **Three steps** (D-C16; §15.12 has the owner's view): the folder, the model, the window. Each is a reply under the
  post that is watched for an hour (`kWizardStepMs`; a `Watched` of kind Step), and one step waits at a time. A step's
  data rides its watch (`WizardPayload`, a JSON object: the words, the post's link, the step, what the earlier steps
  took, the choices in their order, a period the owner asked for, the defaults this post used, and how far the owner's
  replies were read), so a restart in the middle still knows all of it. A PC that can start no session now
  (`ServiceHooks::startBlocked`: it has no PowerShell 7) says so under the post with its own reason, and no step is
  asked.
- **The folder step** (`_wizardEnterFolder`; `WizardFolderStepHtml`): "🆕 New session for “<first line>” 📁 Which
  folder? React with its number, or reply with a folder's full path:", then up to ten folders, 1️⃣–🔟. The list is
  Telegram's picker list, the recent half (`_wizardFolders`, as `MessagingService::_buildNewThreadListsNow`): where the
  registry's sessions worked, the most recent first, the machine's temp folders left out, a folder known to be gone
  left out (bounded checks: 250 ms each, 1.5 s in all; a UNC path, or a folder that did not answer, is listed). With no
  folder to list, only a typed path is asked for.
- **The model step** (`_wizardEnterModel`; `BuildWizardModelChoices`, `WizardModelStepHtml`): the folder taken, then
  "🧠 Which model?" and up to ten choices: `Default (<the settings' model>)` first, then the launch menu's own list —
  the configured launch models, then every visible preset ("preset <name>") — as the PC's right-click menu has it
  (`Msg::BuildNewThreadModelChoices` over the app's `LaunchMenuSource`, set from `TerminalPage.AgentEngine.cpp`).
  Another model is typed as `/model <id>` (the Telegram wizard's check, `Msg::ParseNewThreadModelId`: the id goes onto
  claude's command line). A preset of the menu that the list has no line for is typed as `/model @name`: the MENU's own
  target is launched, never the typed text (`WizardPresetInMenu`). A bare word is not taken for a model: under a post
  it is too easily a remark.
- **The window step** (`_wizardEnterWindow` → `_wizardWindows`; `BuildWizardWindowChoices`, `WizardWindowStepHtml`):
  every window is asked for its tab strip (`ServiceHooks::windowCensus`, which blocks until each window answered from
  its UI thread, 4 s at most — so on a worker thread of its own, which holds the service weakly), and the plan is
  Telegram's (`Msg::BuildNewThreadWindowPlan`). Line 1 is THE DEFAULT, "The default: <window> — next to “<tab>”, the
  newest tab in <folder>": the window of the folder's newest open tab, the new tab right after it. Then each window in
  its order, by its name ("Research (window 2)", "window 1"), with its tab count and its newest tab. A reply that is a
  listed window's name picks it (`MatchWizardWindowReply`; a name two windows carry picks neither, and says so). With
  one window nothing is asked (the tab opens there); with no window that answered, the launch goes to the PC's own
  choice of window. "A new window" is not offered: the launch request has no such target.
- **A pick** (`_wizardStep`): the owner's number emoji on the step (consumed: removed again), or the typed reply the
  step takes. Each reply of the owner's under the post is read once (the step's own mark, `WizardData::readToMs`, which
  the watch keeps across a restart): words that are for no step are not read again. An emoji's pick is FOUND first and
  APPLIED after the replies were read, because a period typed just before the emoji arrives with the same poll; a reply
  written after the emoji is for the next step. The folder is checked again (`_pickWizardFolder`: a fresh probe, at
  most 2 s): a folder that is not there, or that did not answer, is said under the post, and the step stays for
  another pick. A deleted post, or a deleted step, ends the step.
- **A default for a period** (`ChannelState::newSessionDefaults`, in the state's head row): a reply under a step that
  is one of `1d`, `7d`, `14d`, `1m` (30 days) or `3m` (90 days) and nothing else (`ParseDefaultPeriod`) gets 👌, and
  the pick that follows is kept as THAT step's default for that long (`_wizardTook` → `SetNewSessionDefault`). While a
  default runs its step is not asked. What is kept: the folder's path; the model's launch target — for the settings'
  model the RULE "whatever the settings name" (`kWizardSettingsModelDefaultLabel`), not the model of that day —; for
  the window step's first line the RULE "the window of the folder's newest open tab" (worked out anew for each post),
  for any other line that window. A default that names something that is gone ENDS, is said under the post, and its
  step is asked: a folder that is not there (a folder that only did not answer keeps its default, and the post picks
  one), a preset that the launch menu lost (`ModelDefaultVerdict`), a named window that closed
  (`WindowDefaultVerdict`). Defaults that ended are pruned with the head (`PruneNewSessionDefaults`), and an end that
  lies more than 90 days ahead is cut back (a PC clock that was set back).
- **The launch** (`_launchFromWizard`): "Opening a session in <folder> · <model> · <window>…" is posted, with one line
  per default in use — "your default, until <date>" or "kept as your default until <date>" — and where they are shown
  and ended (`WizardOpeningHtml`). A window is asked through `ServiceHooks::launchAnswered` (NewSession in the folder;
  the tab titled by the post's first line, `Msg::NewThreadNameForMessage`; the model taken, "" = the settings' model;
  the window taken and the tab its new tab opens after, or the window the engine picks). The last gates stand here:
  `teamsInbound` (§15.6) and the PC's own refusal to start a session, each said under the post. The session id is
  minted by the service and marked as launching (`_launching`) BEFORE the ask: the tab can exist, live in the registry,
  before the answer reaches the tick, and the threads' step must not post a root of its own for it meanwhile.
- **The answer** (`RemoteLaunchReply`, exactly once, from any thread, maybe before the ask returned) is only queued under
  a leaf lock and wakes the tick (`_onLaunchAnswered`, as `MessagingService::_onLaunchAnswered`), so a window's thread
  never waits on the service's lock; a fork's answer (§8 🔀) takes the same path. The tick settles it first in its pass
  (`_settleLaunchAnswer`):
  - **Opened:** the post becomes the session's thread (`Thread::firstPrompt` keeps the words): the card replaces the
    post's words at the next pass (an edit, which only the Azure CLI's token can make; without it the post stays and the
    state is told as replies, §4.2) and shows them as "📝 first prompt: …" (cut at 4,000 characters,
    `kCardFirstPromptMaxChars`: every card edit carries them); no history is replayed (a new session has none); the
    replies the step read (the typed folder among them) are not prompts, those written after the pick are. The words are
    queued as the first prompt (`_queueTeamsPrompt` with no reply: no status emoji and no ❌ watch, which on the card
    would stay for good, §8); the dormant tab is started.
  - **Refused:** the reason (`RemoteLaunchRefusalText`) under the post; the post is done (the owner writes a new one).
  - An answer that reaches a later run (the settings changed meanwhile) binds nothing (`LaunchAsk::runMs`).
- **Limits:** a step that nobody answers ends after its hour, silently (the owner writes a new post). A restart
  BETWEEN two steps — after a pick, before the next step's post was answered — leaves the post without a step; the
  post is marked as handled, so the owner writes a new one. To pick differently while a default runs, end the default
  first (`/defaults stop …`, §9.2). The window step lists ten lines (the default and nine windows).
- **Not in the code:** extra folders (`/add-dir`, Telegram's ➕ message), a new window as a target.

### 9.2 From the legend

- ➕ on the legend (consumed) is answered under the legend: "🆕 To open a session, write a NEW post in this channel: its
  words are the session's first prompt." A session needs its first prompt, and a new post carries it (D-C9), so the
  designed root "🆕 New session" with the steps in its thread (the owner's first reply the first prompt) is not built.
- **The legend's thread is the place for what belongs to no session** (§15.12; `_legendCommands`, `ParseLegendCommand`).
  A reply of the owner's under the legend is read from the page that the lease read already brings (§15.3: no request
  of its own), once (`ChannelState::legendReadToMs`), and only while it is fresh by Graph's clock (§15.9: a
  `/defaults stop all` of yesterday must not end a default made today). Only the install that works in the channel
  acts on them.
  - `/defaults`: each step whose default runs, what it takes, until when and how long that is; and how a default is
    made and ended (`DefaultsReportHtml`).
  - `/defaults stop folder | model | window | all`: ends them ("Ended.", or "No such default was set."), then the same
    report. `/defaults` with any other words: the usage line.
  - `/status`: the cog's status line (who posts, edits, reads and reacts; the newest problem), then the defaults.
  - `/help` (and `/start`): these commands. Another command is answered "does nothing under the legend", with the
    help. Words that are no command are the owner's own note: nothing is posted.
  - With `teamsInbound` other than `all` a command is answered with one line and does nothing (`InboundOffLegendHtml`).

### 9.3 Search

- **The thread:** a root of Agentmaster's, "🔎 Agentmaster · search your sessions" (`SearchRootHtml`), posted once when
  it is missing (`_searchRootStep`: with a search factory, a source that can post and the run's state loaded; a failed
  post is tried again a minute later); its id is the state's `searchId`.
- **The agent:** the app sets the factory (`TeamsService::SetSearchFactory`, from `TerminalPage.AgentEngine.cpp`, once
  per process): `MakeTeamsSearchBridge` (MessagingSearchBridge.cpp), the Sessions page's agent in a conversation of its
  OWN, "teams-search" (its record under `<profile>\harness\`, its debug log), never Telegram's: the agent hands every
  event to every listener, so a shared conversation would answer a Teams request in Telegram's Search topic too. Its
  thinking level is the cog's `messagingSearchThinking` (one setting for both connectors), applied live. The bridge is
  made at the first request (`_ensureSearch`) and dropped at the stop; the conversation goes on.
- **A reply** (`_searchStep`, `ClassifySearchReply`; each read once, from the run's start: a request written while
  Agentmaster was closed is not run): words → "🔎 Searching…" and a request to the agent (one at a time: "A search is
  running" while one runs); `/clear` or `/reset` → the conversation starts over; `/help` → the root's text; a number
  (1–999, `#12`, or a keycap typed) → that row of the last answer.
- **The answer** (`_onSearchEvent`, on the agent's thread): the model's sentence, then each session numbered — ▶ when a
  tab hosts it, its title, folder, age and prompts, the model's why under it; past 30, a count (`SearchAnswerHtml`). A
  failure says why. The rows are kept for the picks until the next answer (a restart forgets them: search again).
- **A pick** (`_searchPick`): an open session is named with a link to its thread (or gets one, `_wantThread`); a closed
  one is resumed into a tab (`RemoteLaunchRequest` Resume, `LaunchAsk::Kind::SearchPick`), and the Search thread hears
  how it went (`_settleSearchPick`: resumed, open already, a NEW session when its transcript is gone, or why not); the
  resumed session gets a thread of its own.
- **A pick by emoji** (§15.12; `_searchEmojiPick`): an answer that lists sessions is watched from its post's answer on
  (`MessageKind::Step`, payload `search:<key>`, six hours: `kSearchAnswerWatchMs`), and the owner's number emoji on it,
  1️⃣ to 🔟, is the typed number's pick. The emoji is consumed and the answer stays watched: it takes every pick. Only
  the NEWEST answer's rows are known, so the key names the answer (the run and the answer's count in it): a newer
  answer ends the watch of the one before it; after `/clear`, and after a restart, an emoji on the watched answer is
  answered "That answer is not the newest one" and its watch ends. An emoji is an action (§15.6): it picks with
  `teamsInbound: actions` too, where a typed number does not.
- Not in the code: Telegram's per-pick menu (fork, new session here).

## 10. Settings and the cog

| Setting | Default | Meaning |
|---|---|---|
| `teamsEnabled` | false | The master switch. |
| `teamsTeamId`, `teamsChannelId` | "" | The channel: picked from the cog's list of the owner's teams and channels (**Find my channels**), or typed or pasted. |
| `teamsClientId`, `teamsTenantId` | "", "organizations" | The allowed app for the device-code sign-in. |
| `teamsUseAzureCli` | true | Use the Azure CLI's token for edits. |
| `teamsVerbose` | false | Post tool lines too. |
| `teamsForeignMarkers` | "🤖" | Prefixes of other tools' posts: such a new post never opens a session. Agentmaster's own posts are known by id. |
| `teamsSoleMemberConfirmed` | false | The owner's word that they are the channel's only member (§15.4). Without it the connector does not start. |
| `teamsAllowSharedChannel` | false | A channel that is not private is accepted (§15.4). |
| `teamsInbound` | "all" | `all`, `actions` or `none`: how much the owner's Teams account may do (§15.6). |

- The ids are trimmed (a pasted id often carries a space or a line break), and a channel id copied from a channel's link
  is decoded (`19%3a…%40thread.tacv2` → `19:…@thread.tacv2`, `detail::PercentDecodeAscii` in `TeamsConfigFrom`: the Graph
  paths encode it again). Another channel, app, tenant or Azure CLI switch, the shared-channel switch, and `teamsInbound`
  to or from `none` restart the service; verbose, the markers and a change between `all` and `actions` apply while it
  runs (`RestartNeeded`, pure).
- **The cog's Messaging tab, TEAMS CHANNEL (NO BOT)** (`AgentManagerContent.Settings.cpp`), under the Telegram bot's
  sections. In its order:
  - The setup steps (where the two ids are in a channel's link; `az login`; an allowed app's id), and the switch.
  - The team id and the channel id, and under them **Find my channels** with its list. A click reads the owner's teams
    and each team's channels with their kinds (`TeamsService::ListChannels`: `GET /me/joinedTeams`, then `GET
    /teams/{id}/channels` per team, at most 60 teams) on a worker thread, with the sign-ins the SAVED settings name
    (the Azure CLI's is the one that was measured to list them). The list shows the private channels first, each as
    "Team › Channel · private"; a channel that is not private says who reads it. A pick writes its two ids into the
    boxes; Save applies them. A line under the list says what was read, or why there is no list (`ChannelListSummary`).
    The read posts nothing and reads no message.
  - **"I am the only member of this channel"** (`teamsSoleMemberConfirmed`): the connector does not start without it
    (§15.4). **Allow a channel that is not private** (`teamsAllowSharedChannel`).
  - The app id and the tenant (empty = `organizations`, its placeholder), the Azure CLI switch, verbose, the markers.
  - **What Teams may do on this PC** (`teamsInbound`): prompts, commands and emoji · emoji only · nothing (§15.6).
  - **Sign in**, **Sign out** and **Take over**, which act on the RUNNING service at once (`RequestSignIn`, `SignOut`,
    `RequestTakeOver`: Save first). Take over is enabled only while the service offers it (`TakeOverOffered`: it runs,
    and another install's lease keeps it silent, §15.3). After Sign in and after Take over the status line is read
    again 2.5 s and 8 s later, when the service's own threads have acted.
  - The status line (`BuildStatusLine`, pure): "Teams: on as Owner · 12 threads · posts by the app, edits by the Azure
    CLI, reads by the app, reactions by the app", the degraded features named, the code to enter while a sign-in
    waits, why a running connector does no work (the channel's kind refused it, another install holds the channel,
    the start's checks still run), what `teamsInbound` switched off, and the newest problem.
  - The fields are saved and applied by the cog's Save like the bot's (the settings sink calls `TeamsService::Apply`).
    The code is also in `hooks.log` (`[teams] sign in: open … and enter …`), and each Save offers a new code while one
    is needed. No secret is put into a control.

## 11. Architecture

| File | What it holds |
|---|---|
| `AgentMaster/TeamsModels.h` | Pure, tested by `tests/tests_teams.cpp`: the legend and the actions, `NormalizeEmoji`, `ActionForReaction`, the card / legend / alert HTML, `TeamsHtmlFromTelegramHtml`, `SplitTeamsHtml`, `NextPollDelayMs`, `DiffReactions`, `PickTokenFor` and the scope table, the owner-post rule, the state's JSON. |
| `AgentMaster/GraphClient.{h,cpp}` | WinHTTP: a JSON request with a bearer token; timeouts; `Retry-After`; never throws. |
| `AgentMaster/TeamsAuth.{h,cpp}` | The two token sources, the device-code flow, Credential Manager, the JWT claims. |
| `AgentMaster/TeamsService.{h,cpp}` | The service: its threads, the state, the mirror, the poll, the actions; created by the engine with the same `ServiceHooks` as Telegram. |
| `Engine.{h,cpp}` | `Engine::teams`, created and applied beside `Engine::messaging`. |
| `SessionModels.h`, `Persistence.cpp` | The settings of §10. |
| `AgentManagerContent.Settings.cpp` | The cog's TEAMS section. |
| Build lists | `TerminalAppLib.vcxproj`, `tests/run-m5-tests.bat`, `tests/run-harness-live.bat` (the new `.cpp` files are link dependencies of `Engine.cpp`). |
| `AgentMaster/MessagingStateDb.{h,cpp}` | The Telegram bot's row store, used as it is for the channel's state (§15.11). |
| `TerminalPage.AgentEngine.cpp` | What only the app layer has: the Search agent's factory, the launch menu's list, and the PC's notifier (a Windows notification, §15.10). |
| `tests/tests_teams_service.cpp`, `tests/teams_test_peer.h` | The real service against a stand-in for its channel (`FakeChannel`, a `GraphClient`), with no thread, no wait and no network. |
| Logs | `hooks.log` lines `[teams] …` and `[nav] remote teams …`; the cog's own clicks as `[nav] teams-… (cog)`. |

- **Reused as they are:** `MessagingModels.h` (the line classifier, `TabFact` and `QualifiesForTopic`, the state icons
  and names, `ParseRemoteCommand`, `CardButtonFacts`, the history packing, `IsBacklogUpdate`), `AskQuestion.h`,
  `TuiMenus.h`, `MessagingSteer.h`, `MessagingSessionControl.h`, `MessagingEnter.h`, `MessagingFromQueue.h`,
  `MessagingNewThreadWizard.h`, `ScreenImage`, `ConversationImage`, `ClaudeStatus`.
- **Not changed:** the Telegram service. The Teams service has its own copy of the few steps that are private there
  (queueing a remote prompt), built from the same public pieces, so the working Telegram code is not touched while
  nothing can be compiled here (D-C11).

## 12. Threads and safety

- Three threads as in `MessagingService`: **poll** (the delta reads and the thread reads), **send** (the outbox),
  **tick** (the fleet facts, the mirror's transcript reads, the card and legend edits, the start's checks, the
  notices). Nothing runs on a UI thread.
- **Workers, each for one piece of work that blocks:** a picture's drawing (the screen, the whole conversation), the
  status report (📊), the windows' census for a new session's window step, a side question (`/btw`, two at once), and
  the cog's channel list (a thread of the cog's own). Each is detached and holds the service weakly or by a shared
  pointer; a stop joins only the three threads above.
- Every entry point is no-throw; every `catch` logs (Rule #18). `Stop` aborts the requests in flight.
- The state is the row store of §15.11: a save is durable, and a store that cannot be used is set aside with its
  bytes or waited for, never written over (Rule #16).
- A bearer token goes to `graph.microsoft.com` only (§4.1). The app's refresh token is in Windows Credential Manager.
  The log never holds a token or a device code. The lines about a note, a side question and the channel list carry
  sizes and counts: never the note's text, the question, its answer, or a team's or a channel's name.

## 13. Milestones

| # | Milestone | Verified by |
|---|---|---|
| M1 | `TeamsModels.h` and its tests | the m5 harness (at home) |
| M2 | `GraphClient`, `TeamsAuth`, the settings, the engine wiring, the service's start / stop / status, the legend post, the token router; their pure parts in `TeamsModels.h` §12–§16 with tests | a live start against the owner's channel |
| M3 | Threads, the card, the mirror, the alerts, the history replay; their pure parts in `TeamsModels.h` §17 with tests | the same |
| M4 | The poll, prompts and commands from Teams, the backlog; their pure parts in `TeamsModels.h` §18 with tests | the same |
| M5 | Emoji actions, confirms (questions: v2's M13, §15.15); their pure parts in `TeamsModels.h` §19 with tests | the same |
| M6 | New sessions, Search, the screen, the whole conversation, `/status` — built so far: the screen picture and `/status` (📊), with `TeamsModels.h` §20; a new session from a new post (§9.1: the folder step, the pick, the launch, the post as the card) and ➕'s answer (§9.2), with §21; 📜 and `/allscreen`, the whole conversation as pictures (§8), with §22; 🔀 and `/forksession`, a fork with the interrupted / uninterrupted question (§8), with §23; `/newsession` in a thread (§7.5); the 🔎 Search thread (§9.3, a conversation of its own), with §24 — M6 is complete | the same |
| M7 | The cog's TEAMS section — built: the Messaging tab's TEAMS CHANNEL (NO BOT) section (§10), with the channel id's decode in `TeamsConfigFrom` (§16, tested) | the owner's eyes |
| M8 | CLAUDE.md, SETTINGS.md, LOGGING.md entries (written after M5; each later milestone updates them) | review |

The second version's milestones, M9 to M16, are in §15.13. §15.15 says what each of them built.

## 14. Risks

- **Polling** breaks Microsoft's polling rule; the owner accepted the risk (D-C6). The load is kept minimal (one small
  read per poll), and the app's token may be shared with other tools.
- **Edits depend on the Azure CLI's `Group.ReadWrite.All`**, which Microsoft accepts "for backward compatibility only".
  If that ends, §4.2's degradation applies (a state change becomes a reply).
- **Every post is the owner's**: other people with access to the channel's team see them as the owner's words (the
  channel should stay private, with the owner its only member).
- **Company data:** every mirrored message stays in the tenant under its retention, eDiscovery and DLP rules (D-C4).

## 15. v2 (2026-12-23): the audit, and the design that closes it

> **Status: BUILT (§15.13: M9 to M16), not compiled (D-C11).** The design was approved by the owner on 2026-12-23
> (D-C17). The shape of §0 stays; this section holds the exact rules that the second version added, and §0 to §12 name
> them where they apply.

### 15.1 What the audit found

The design, [`TEAMS.md`](TEAMS.md)'s measurements and the connector's code were read again on the mainline of 2026-12-23
(113 commits after the Teams work's base, v0.10.0 included).

| # | In the code (v1) | What can go wrong | v2 | Milestone |
|---|---|---|---|---|
| 1 | A post is known as Agentmaster's by a list of ids in the state file, and for 10 minutes by a hash of its text (`PostFingerprint`). | After a lost answer, a sleep of the PC longer than 10 minutes, or a restart (which clears the hashes; a post whose call the stop aborted is in no list), Claude's own reply is read as the owner's reply: it is queued as a prompt, or offered as one. | The sign rule (§15.2). | M9 |
| 2 | Nothing stops a second install on the same channel (the dev and the production install are two). | Each reads the other's cards and replies as the owner's: folder steps under cards, tool text sent to Claude. | One install per channel (D-C13, §15.3). | M10 |
| 3 | A thread's read takes its newest 20 replies, once (`kRepliesPerRead`). | When more than 20 replies land between two reads (a busy turn, a history replay), an owner's reply among them is never seen. | The paged read (§15.8). | M9 |
| 4 | "Written before this run" is judged with the PC's clock (`_startedMs`) against Graph's times. | A PC clock that is wrong by minutes runs old posts or takes new ones for old. | Graph's clock (§15.5). | M9 |
| 5 | A reply written while Agentmaster was closed is always offered, even 20 seconds old; a new post written then opens nothing and says nothing. | A restart of seconds turns a reply into a question; a post seems ignored. | The Telegram bot's rule (§15.9). | M9 |
| 6 | The poll runs every 5 s while ANY session waits for the owner. | With a fleet, some session always waits: 17,280 polls a day. | The owner's pace (D-C14, §15.7). | M11 |
| 7 | A send with no answer is sent again, up to 8 times, without a look. | A post that did arrive shows twice or more. | The read before a retry (§15.10). | M11 |
| 8 | Every emoji the owner puts on a card is removed (`_cardAction`), a 👍 too. | Agentmaster deletes the owner's own reactions. | Only the legend's emoji are taken (§15.9). | M9 |
| 9 | `PlainTextFromTeamsHtml` drops every tag, Teams' `<emoji>` elements too. | An emoji the owner types in the Teams client is missing from the prompt; a marker emoji typed there is not seen. | The reader keeps an emoji's `alt` text (§15.2). | M9 |
| 10 | Every 2 s the tick copies every live session (`SnapshotLiveForScan`) and builds every card's text. | A steady cost that grows with the tabs: the pattern the mainline removed from the Telegram bot's tick (`c01eee655`). | Shared records, change-driven cards, watcher-driven reads (§15.11). | M11 |
| 11 | The state is one JSON file that holds every post id of 14 days, written whole at most every 2 s. | The Telegram bot's file cost about 10 GB of writes a day this way (MESSAGING.md §21.64). | The row store (§15.11). | M12 |
| 12 | At every start each closed session's card is compared and may be edited (`closedShown` is in memory only). | A build that changes the card's text edits every old card of the channel. | A start edits no card; a closed card is final (§15.10). | M11 |
| 13 | A lost sign-in shows only in the cog's status line. | The channel goes deaf and the owner does not know. | A failure is told in the channel (§15.10). | M10 |
| 14 | A standard channel (open to its whole team) is accepted. | Every member of the team reads the owner's sessions as the owner's words. | The channel must be private (§15.4). | M10 |
| 15 | Not in Teams: answers to Claude's questions, the raw Enter key, the conversation hold, the automatic restart's plan, `/retitle`, `/note`, `/btw`, the PowerShell 7 refusal, a model and a window for a new session. | The owner walks to the PC for what the Telegram bot does from the phone. | §15.12. | M13 to M15 |
| 16 | `_queueTeamsPrompt` holds a private copy of the Telegram bot's rules for a prompt from the phone. | The copy already differs from the mainline (a fresh prompt is put after left-over ones, not before). | The public rules are called (§15.11). | M11 |

### 15.2 Whose message is it: the sign rule

Agentmaster and the owner write under one name, and a reply in a session's thread runs on the PC with the owner's
rights. So every read first asks whose message it is, and the answer must not depend on anything that can be lost.

- **The three signs.** Every post Agentmaster makes (a root or a reply) starts with one of: 🤖 Claude's words, 👤 the
  owner's words that were written somewhere else (at the PC, in Telegram), ⚙️ Agentmaster itself (an answer, a step, a
  notice, a card's body, the legend's body). One function signs every post body (`SignedPostHtml`); a body with no sign
  gets ⚙️. A root's subject is as before (the state icon, the color square, the title).
- **The reader's tests, in this order** (`ClassifyInbound`, pure):
  1. Another user wrote it, or reacted → ignored. Only the owner commands.
  2. A system message, or a deleted one → ignored.
  3. Its text starts with one of the three signs, or with a marker of another tool (`teamsForeignMarkers`, which now
     applies to replies too) → a tool's post, never the owner's words.
  4. Its id is in the thread's own list of the posts Agentmaster made there (`Thread::ownPosts`) → Agentmaster's (the
     belt for a post whose sign Teams changed in a way nobody measured).
  5. Anything else → the owner's: a prompt, a command, an answer.
- **No memory is needed.** A lost answer, a sleep, a restart or a lost state file cannot turn Claude's reply into the
  owner's. `PostFingerprint` is no longer a test of the reader (it stays for the read before a retry, §15.10), and the
  14-day journal `ownPosts` of the whole channel left the state with M12 (§15.11).
- **The list of test 4 is not the thread's read memory.** A post's id goes into its thread's row when its answer comes,
  and a read that meets the reply takes it out again (the read memory, `Thread::seen`, has it from then on). The id is
  never put into `seen` directly: an id that is there before a read met its reply ends a paged read at that reply, and a
  burst of them raises the thread's floor above a reply of the owner's that no read has seen yet (§15.8).
- **The price:** a message of the owner's must not start with 🤖, 👤 or ⚙️. The legend says so. Such a message gets no
  status emoji, which is how the owner sees that it was not taken.
- **The text reader keeps emoji.** `PlainTextFromTeamsHtml` writes the `alt` text of an `<emoji>` element and of an
  `<img>` whose `itemtype` names an emoji, so an emoji typed in the Teams client is in the prompt, and a sign or a marker
  is seen in both stored forms (the raw character, the element). Which form Graph stores for a post made through Graph is
  open check O9.

### 15.3 One install per channel (D-C13)

- **An install's identity** (`InstallIdentityOf`, pure): its label is the computer's name and the profile folder's last
  segment (`WORK-PC · .agentmaster`); its id is the first 8 hex characters of the SHA-256 of the lowercased computer name,
  `|` and the profile folder's normalized path. A lost state file does not change it. The engine allows one live
  Agentmaster per profile on a machine, so two running installs never share an id.
- **The lease** is a reply of Agentmaster's under the legend post: `⚙️ 🔑 <label> holds this channel since <time> · <id>`
  (`LeaseHtml`, `ParseLease`). The NEWEST lease reply names the holder. There is no heartbeat: a lease costs one post, and
  Take over is the owner's click.
- **At a start**, with a token that can read, the install reads the legend's thread (`_leaseStep`):
  - no lease, or the newest lease is its own → it is the holder (it posts a lease when there is none) and runs;
  - the newest lease names another install → it is **silent**: it posts nothing, reads no reply, and its tick does no
    thread work. The status line names the holder and the time its lease says, and **Take over** is offered.
- **Take over** (`RequestTakeOver`, the cog's button) posts a new lease. The install then runs. The button acts only
  while the service offers it (`TakeOverOffered` → `TakeOverIsOffered`, pure: the connector runs, and another install's
  lease keeps it silent); in every other state the cog greys it, because a click would post a lease that the owner did
  not mean. The old holder sees the
  legend's thread change at its next poll (60 s at most), reads the newer lease and goes silent.
- **A silent install looks at the newest lease again every 5 minutes** (one read). So it works again by itself when the
  lease that silenced it is gone: a lease reply that the owner deletes in Teams does not count, and the lease before it
  holds again. An install that READ that another one holds the channel never posts a lease by itself.
- **The first start in a channel:** before it posts a legend, the first sync looks for a root with the legend's subject
  and Agentmaster's sign that the state does not know (`IsLegendRoot`); the oldest one found is adopted as the legend.
  Two installs that start at the same moment can post two legends: the older one is the legend, and the install whose
  legend is the younger one edits it down to "·" and takes the older one (`_legendRival`).
- **While the start's checks run nothing of the channel is acted on:** the roots the first sync lists wait in memory,
  and are handled when the install works (dropped when it is silent). The delta link is saved only by an install that
  works, so a run that ends in between reads them again.
- **A legend that is gone** (the owner deleted the post): the holder posts a new one, and its lease under it. A silent
  install that finds the holder's legend gone makes the start's search again, and posts a legend only when the channel
  holds none.
- **An install that cannot read** (no app token, or `teamsInbound` is `none`: a mirror only) cannot see a lease. It runs
  as today. It takes nothing of the owner's as input, so it cannot do what finding 2 describes. When a reader comes, its
  next poll asks for the lease first.
- The sign rule of §15.2 holds here too: whatever a second install posts, no install reads it as the owner's words.

### 15.4 The channel must be private

- At a start the connector reads the channel's kind: `GET /teams/{team}/channels/{channel}?$select=membershipType`
  (`GraphOp::ReadMeta`, the Azure CLI's token first: measured 200 on 2026-12-23).
- `private` → it runs. `standard` or `shared` → it does not start; the status line says why; the setting
  `teamsAllowSharedChannel` (default off) lifts the refusal. A kind nobody could read (no token for it) → it runs, and
  the status line says that the kind is not known.
- **The check cannot be skipped by which token comes first.** The Azure CLI's token comes from a background run, some
  seconds after the app's. When the tokens that are there cannot read the kind, the start waits up to 30 s for a source
  that the settings name and that is not there yet (`ShouldWaitForKindSource`); only then is the kind "not known". A
  kind that is not known is asked again when a source comes later (`ShouldAskChannelKind`); a channel that then proves
  not private stops the run. Nothing is read or posted before the kind is decided.
- The member list cannot be read with these tokens (`/members` and `/allMembers` answered 403 for the Azure CLI's token
  on 2026-12-23). So the cog asks once, as a check box the connector needs before it starts
  (`teamsSoleMemberConfirmed`): "I am the only member of this channel."
- **The cog lists the owner's teams and channels** with each channel's kind, so the two ids need no typing; a typed id
  still works. As built (M16, `TeamsService::ListChannels`, section 29 of `TeamsModels.h`):
  - **The requests:** `GET /v1.0/me/joinedTeams?$select=id,displayName` (`JoinedTeamsPath`), then per team `GET
    /v1.0/teams/{id}/channels?$select=id,displayName,membershipType` (`TeamChannelsPath`); a list's
    `@odata.nextLink` is followed for 5 pages at most. The first two were measured to answer 200 for the Azure CLI's
    token (§15.14); the `$select` on the channels' list is open check O19.
  - **Who asks:** the sources that the SAVED settings name, the router's first choice for `GraphOp::ReadMeta` first; a
    source that is refused is left out and the next one is asked, as for the channel's kind. The Azure CLI's token
    comes from a background run of `az`, so the list waits up to 35 s for it (6 s when the CLI's last run failed).
  - **Bounds:** at most 60 teams are asked for their channels (`kChannelListMaxTeams`); the teams beyond that, and a
    team whose channels are refused, are counted as left out and said under the list.
  - **The order** (`SortChannelChoices`): the private channels first, then the ones whose kind Graph did not name,
    the standard ones, the shared ones; inside a kind by the team's name, then the channel's, without case.
  - **It works while the connector does not run** (no channel is set yet — the case the list is for): the call then
    uses a client of its own. It blocks, so the cog runs it on a worker thread. It posts nothing, reads no message,
    and logs counts only: a team's or a channel's name is the owner's own data.

### 15.5 Graph's clock

- `GraphClient` reads every answer's `Date` header into `GraphResult::serverDateMs`. The service keeps the difference
  to the PC's clock (`_graphClockOffsetMs`, set by each answer) and asks `_graphNowMs()` wherever a time of the PC meets
  a time Graph wrote: a message's age (§15.9), an emoji "added while Agentmaster was closed" (§8), the run's start.
- Before the first answer the difference is 0 (the PC's clock), and the first read of the channel is an answer.

### 15.6 How much Teams may do: `teamsInbound`

| Value | Meaning |
|---|---|
| `all` (default) | Prompts, commands and emoji actions, as before. |
| `actions` | Emoji actions only (the screen, the status, Esc, Enter, park, wake, a fork). No WORDS written in Teams reach the PC: a reply — a command too — is answered with one line that says prompts from Teams are switched off; a new post is answered and opens no session (its words would be the first prompt); a request in the Search thread is not run. Nothing is offered either: an offer's yes would send the words. |
| `none` | A mirror with alerts. Nothing the owner does in Teams acts; the poll does not run. |

Whoever holds the owner's Teams sign-in can type a reply, and a reply runs on the PC. The switch is for a tenant or a
moment where that is too much. The last gates are the functions that hand words to a session or to a window
(`_queueTeamsPrompt`, `_steerTeams`, `_launchFromWizard`), so a path that reaches them another way is held too.

### 15.7 The poll's pace (D-C14)

- **A trigger** is an alert that Agentmaster posted (a turn's end, Claude needs the owner, an error: §6.4), the owner's
  own action in Teams (a reply, a new post, an emoji that acts), or the connector's start.
- `NextPollDelayMs` (pure), from the time since the last trigger: under 10 minutes → **5 s**; for the next 60 minutes
  → **20 s**; after that → **60 s**. `ownerAwaited` leaves the rule: a session that waits for hours no longer keeps the
  poll at 5 s.
- **A session's state change makes one poll at once** (the tick's thread pass sees the change and wakes the poll thread),
  never sooner than 5 s after the poll before it.
- On the example day of the decision page (41 alerts, 25 actions, sessions waiting all day): 7,705 polls, 480 of them
  from 00:00 to 08:00; v1 makes 17,280 and 5,760. The polls at state changes come on top.
- **A poll's budget:** the delta (one request), then at most 8 thread reads. First the threads with an open watch (a
  question, a confirm, a step, a backlog offer, a waiting prompt), then the threads alerted or acted in during the last
  10 minutes, then the others in the delta's order (`OrderThreadReads`, pure). A thread that did not fit is read at
  the next poll, before that poll's own changes of its class (`_pendingReads`; it keeps its place in the order), and
  first of all once it waited 3 polls. While reads wait, the next poll comes 5 s after the poll before it, whatever
  the pace says. The legend is read at once, outside the budget: its newest lease says whether this install may act.
- Reads keep **1.25 s** apart (`kMinReadGapMs`; v1's 1.1 s is over the sustained limit, §15.14).

### 15.8 Reading a thread

- `GET replies?$top=50` (the most Graph gives), newest first. Each page is walked until a reply whose id the thread has
  seen; a page of 50 unseen replies makes the read follow `@odata.nextLink`, 10 pages at most. Past 500 unseen replies
  the read stops, the thread's floor moves to the oldest reply read, and a notice in the thread says that older replies
  were not read.
- **The thread's memory** (`Thread::seen`, in its state row): the ids of its newest 100 replies, each marked as
  Agentmaster's, a tool's, or the owner's handled one; and `floorMs`, the creation time under which nothing is read. A
  reply that Graph lists late (after a newer one was read) is still unseen, so it is taken; `lastReplyMs` (one time mark)
  leaves the design.
- **A read is all or nothing.** When a page cannot be read, nothing of the read is remembered or handled: a remembered
  newer page would end the next read before it reaches the older replies. The owner's replies are remembered, and the
  state is saved, before the first one is handled, so a reply runs at most once.
- A reply's emoji come with the replies page, so a watched reply inside the newest 50 needs no request of its own; an
  older watched message is read by itself, as before (`_watchedStep` takes the page; `MessagesOfPage`).
- **A thread that changed but shows nothing new** (and no write of Agentmaster's into it ended since the poll before)
  is read once more 5 s later: Graph can list a reply after it reports the change (open check O10). Not after a read of
  the whole channel (a first sync lists every thread and reports no change), and never a third time
  (`ShouldReadThreadAgain`, `_threadWriteEndedMs`).
- **A read that failed is made again** at the next poll, 5 times in all (`kThreadReadMaxFailures`). v1 and M9 waited
  for the thread's next change, so the owner's reply in a quiet thread could wait without end.

### 15.9 What the owner's messages and emoji do

- **Age, by Graph's clock** (`Msg::IsBacklogUpdate`, the Telegram bot's own rule): a reply or a new post younger than 10
  minutes when it is first read acts. An older one, up to 24 hours, is offered ("📥 written 2 h ago: “…” · ✅ send · ❌
  drop"; for a new post: ✅ opens its session). One older than 24 hours is history: marked seen, nothing posted. So a
  restart of seconds changes nothing for the owner, and a first sync of an old channel posts no offer.
- **Emoji:** only an emoji that the legend gives a meaning on that kind of message is read as an action and removed
  (`ActionForReaction` first, then the removal). Any other emoji of the owner's stays where it is.
- **A reply that waits in the queue** (M15; `MessageKind::QueuedPrompt`, watched while its prompt waits):
  - **An edit:** a reply that Graph marks as edited (`lastEditedDateTime`, `InboundMessage::editedMs`) is read like a
    typed reply (`DecideWaitingReply`, over the Telegram bot's `Msg::DecideQueuedEdit`): new words replace the prompt's
    (`ReplaceWaitingPromptText`; told once, "Edited: the queued prompt has your new words"); an edit into a command
    that is refused when typed, or into one of Agentmaster's own commands, is refused once per edit and the prompt
    keeps its words. A reply that was never edited is kept whatever its body reads as: only the edit mark makes a
    change of words an edit. With `teamsInbound` other than `all` an edit gives no new words (§15.6).
  - **A delete:** the prompt leaves the queue (`_waitingReplyGone`), and the thread is told.
  - **Where it is looked at:** when its thread is read (`_watchedStep`: the reply is on the thread's first page, so the
    look costs no request), and ONCE more right before the send. The scheduler asks each connector about its own
    prompts: `Scheduler::SetRemotePreSendCheck(prefix, check)` keeps a check per source prefix (`telegram:`, `teams:`),
    and a prompt is shown only to the check whose prefix its `remoteSource` starts with. The Teams check
    (`_preSendCheck`, on the scheduler's worker thread) makes one read of the reply, `kPreSendCheckTimeoutMs` (5 s) at
    most; a reply found as it was queued counts as checked for 15 s; a read that tells nothing lets the prompt go (a
    lost prompt costs more than a stray one).
  - **Its emoji:** ❌ takes it out; ⚡ sends its words NOW by `/steer`'s path (`_sendNowTeams`: into a running turn too,
    or first in the queue when the session cannot take words now — what `/steer` would refuse is refused before the
    words leave their prompt, so a refusal loses nothing); ⏫ moves it to the first waiting place
    (`MoveWaitingPromptFirst`) and leaves the reply watched.
  - **`/queue`** lists what waits, in the order it goes, each line with where it came from (Teams, Telegram, the
    runner's own plan), and says what a waiting reply's emoji do (`QueueListHtml`, 20 lines at most).
  - **Limit:** the watch lasts as long as the prompt's status follow (`kPromptTrackMaxMs`). A reply whose prompt waits
    longer than that is no longer looked at: its edit, its delete and its emoji then do nothing.
- **A picture or a file in a reply:** the words go to Claude, and one line says that the picture or the file was not
  passed on. Saving it on the PC and naming it in the prompt is later work.
- **`↩️` is the raw Enter key** (M13): one Enter whatever the screen shows, as the Telegram card's ⏎ (MESSAGING.md
  §21.61, the owner's pick of 2026-11-25); it takes the highlighted choice of a dialog, a permission prompt included. The
  typed `/enter` keeps its check (only on a prompt in the box).

### 15.10 Sending

- **A send with no answer** (a timeout, a sleep): before the next try the thread's newest replies are read; a reply that
  starts with a sign, was created after the send began (Graph's clock) and has the post's fingerprint (`PostFingerprint`
  of its plain text) is the post: the send is done, its id goes into the thread's memory, and its cursor commit happens
  as for an answered send. Only when it is not there is the post sent again. A root post is looked for among the
  channel's newest roots the same way. The exact rule (`FindSentPost`, `TeamsService::_lookForSentPost`):
  - **Which failures:** no answer at all, and a 5xx (a gateway's error can follow a stored post). A 401, a 403 and a
    429 are answers that say the post was not made: no look. Only a message POST is looked for; an edit and an emoji
    are sent again, because a second one changes nothing.
  - **Which message is the post:** the owner's plain message of the same kind (a reply, or a root) whose text starts
    with a sign, that was written at the earliest 5 s before the send's FIRST try began, has the fingerprint of the body
    as it was sent (the @mention of an alert included), and is no post whose own answer came in this run. The last test
    keeps two posts with the same words apart. Of several that fit, the oldest is the post.
  - **Where:** a reply on one page of its thread's newest 50 replies; a root on the channel's newest 50 roots (Graph
    sorts them by the last change of each thread), and on a second page when the first does not hold it.
  - **A look that fails** (no answer, a 429, a 5xx) sends nothing: it counts as an attempt and is made again after the
    back-off. A write that is given up looks one last time first.
  - **No reader** (an install that only posts): nothing can look, so the post is sent again. This is the one case that
    can still post twice. A post with no letter and no digit has no fingerprint and is sent again too.
- **A card edit must be worth its call** (the Telegram bot's rules, MESSAGING.md §21.67): a card is edited only when its
  text differs from what Graph confirmed; a start edits no card; a closed session's card is written once (`closedShownMs`
  is in the thread's row) and never again; one edit per card per 10 s; after alerts and replies in the queue. The exact
  rule (`DecideCardStep`, which calls the Telegram bot's `Msg::DecideCardEdit`):
  - **"Shown" is what Graph took.** The thread's row records a card only from a write's successful answer
    (`RecordCardFace`): its text's hash, the hash of its FACTS, its state line, and its model, effort and context size.
  - **A fact** (`CardFactsHash`): the state, open or closed, the moment "since" names, the title, the color square, the
    folder, the branch, the runner and its waiting prompts, the kept first prompt. A changed fact is edited, at most
    once per card per 10 s; changes inside the 10 s merge into the next edit.
  - **What a restart loses** (the model of the newest reply, the effort, the context size: read from the running claude
    and its transcript, not saved with the session) is taken from the row where the run does not know it yet
    (`CardPlaceFactsForThread`, the Telegram bot's `CardPlaceFactsFor`). So the first render after a start says what the
    card in the channel says.
  - **The context size** alone is worth a call when it moved 25K while its session works, or by anything once the
    session rests and the number stood still for 30 s. Until then it rides along with the card's next edit.
  - **The same facts drawn differently** — a new day's date in "since", a place fact that came back, the card's own
    legend line after its tab was parked — go one card at a time: one such edit per 10 s across the channel, behind
    every other write (`OutboxPriority::Drawing`), and none in a run's first 3 minutes (`SlowCardEditDue`). So a start
    after which every tab is parked, and midnight, cost one call per 10 s and delay nothing.
  - **Closed is not "not open".** At an app start every session reads not open until its window has re-homed its tabs.
    A thread whose session was not seen open in this run is not taken for closed in the run's first 2 minutes, nor
    while a window still restores its tabs (30 minutes at most); a session whose tab could not be made is held by its
    window and is never closed (`ThreadSessionIsClosed`: the Telegram bot's start-up hold and window hold). A session
    that was open in this run and left is closed at once.
  - **A closed session's thread is finished once**: its card says "closed" (and names the day in "since", so it reads
    right on every later day), its transcript is mirrored to its end, and every post of the mirror was answered. Then
    the row gets `closedShownMs` and the thread is not visited again, whatever its session's record says later. A
    session that is open again is followed again.
  - **With no source that can edit**, a state line that the thread does not show yet is told in one reply, and the row
    keeps it (`Thread::stateLine`): a start tells no line a second time.
- **The status emoji on the owner's reply:** 👀 only when the prompt has waited longer than 5 s; then 👨‍💻 while its turn
  runs; then 👌 or ⚠️. A prompt that goes at once costs 3 calls (v1: 5). (`PromptStatusToShow`, `kPromptSeenAfterMs`;
  `/steer` follows the same rule.)
- **The history replay** stays whole. Measured on 2026-12-23 on a PC's 118 sessions of 7 days: 130 posts in all (the
  newest 20 turns alone: 126). With `teamsVerbose` the replay still carries no tool lines; they show for live turns only.
- **A failure is told where the owner is.** The app's sign-in is lost (a refused refresh): one post under the legend
  with an @mention, through the token that still posts — "⚙️ ⚠️ Agentmaster cannot read your replies. Sign in again at
  the PC." —, a notification on the PC, and the status line. The Azure CLI's token is lost: one notice that cards are
  not edited any more. Each is told once per loss, and its end is told once. A loss is one only for a capability that
  WORKED in this channel before (a first start that waits for its sign-in lost nothing), and only after 2 minutes (a
  token's renewal looks the same for a moment): `DecideCapabilityNotice`.
  - **The notification on the PC** (M16; `_pcNoticeStep`, `SetPcNotifier`): one Windows notification per loss of the
    READER — "Agentmaster cannot read your Teams replies", and what to do (`ReadLostPcTitle`, `ReadLostPcText`) —
    shown by the app layer (`TerminalPage.AgentEngine.cpp`: a plain notification of no session; a click only brings
    the app forward). It follows the same rule as the channel's notice (a capability that worked here, after the
    2 minutes, once), with a mark of its own in the store (`ChannelState::toldReadLostAtPc`): it needs no legend and
    no token that still posts, so it also tells a loss that the channel's notice cannot. The loss's end shows nothing
    at the PC (it is the owner's own act there) and clears the mark. With the app's notifications switched off
    (`notificationsEnabled`), or with no notifier, nothing is shown and nothing is marked: the loss is told when a
    way comes. A lost editor is told in the channel only.
- The log line of a sign-in shows the USER code (the short code the owner types). The device code and the tokens are
  never logged (§4.1 says "a device code" for both; this is the exact rule).
- One pacer for every write stays (1.2 s). Whether replies, edits and reactions have separate budgets is open check O12.

### 15.11 State and cost

- **The state is a row store**: `<profile>\messaging\teams\state-<8 hex>.db`, the Telegram bot's `Msg::StateDb`
  (MESSAGING.md §21.64) used as it is. The document's thread list is named `topics` with a `sessionId` in each element,
  which is how that store cuts a document into rows: one row per thread, one head row for the rest. A save writes the
  rows that changed. The Teams state never ran anywhere, so nothing is migrated; a `state-<8 hex>.json` found beside it
  is ignored. As built (M12):
  - **Every save is durable** (`synchronous=FULL`), at most one every 2 s: a commit lost in a power cut would make the
    next run post a thread's lines, or run the owner's reply, a second time.
  - **The head row must stay small**, because a poll writes it again (the delta link changes). So the journal of post
    ids left it (below), the journal of Agentmaster's own emoji keeps one day in place of 14 (every one of them is a
    status emoji, which no rule reads as an action), and a link that is the same text marks nothing as changed.
  - **A store that cannot be used is never written over and never worked around** (`TeamsService::_loadState`):

    | The store | What the start does |
    |---|---|
    | is not there | makes it; the state is empty |
    | is damaged (not a database, a failed check, a row that is no JSON, a document this build cannot read, another channel's state) | renames it aside with its bytes (`….could-not-read-<stamp>`, its log files with it), makes a new one, and looks for its threads in the channel (below) |
    | cannot be opened now, is held by another writer, or holds a newer build's format | loads nothing and writes nothing; the status line says why; **the connector does no work** until a later try (every minute) opens it |

    A connector that cannot remember what it posted would post every thread a second time, so it waits.
  - What the stored document holds that this build does not understand is carried over by every save (PERSISTENCE.md
    §17: the residue and the writer stamp), in the head and in each row.
- **What a thread's row holds:** the root's id and link, the card's confirmed hash, the hash of its facts, its state
  line and its model, effort and context size (§15.10), the transcript's path and cursor, `historyDone`, the seen ids
  and the floor (§15.8), the root's reactions at the last read, the first prompt, `closedAtMs` / `closedShownMs`, the
  ids of Agentmaster's own posts in the thread that no read has met yet (`ownPosts`, 200 at most: §15.2's fourth
  test), and for a row that was taken back from the channel `adopted`, `adoptedClosed` and `mirrorFromEnd`.
- **A closed session's row leaves the store 30 days after it closed.** Its thread stays in Teams. A session resumed
  later gets a new thread. As built: `closedAtMs` is set when the threads' step first finds the session closed
  (`ThreadSessionIsClosed`: never inside the start-up hold), cleared when the session is open again, and the hourly
  housekeeping drops the row, with the watches that name its session (`DropExpiredClosedThreads`).
- **A card's footer** names the install's label and the session's first 8 characters. At a first sync with no thread
  rows (a lost store), a root whose footer names this install and a session the registry knows is adopted as that
  session's thread (its history marked done, its floor set to now), so a lost store makes no second threads. As built:
  - **The footer** is the card's last line: `<label> · <install id> · session <8 characters>`
    (`WORK-PC · .agentmaster · 1a2b3c4d · session 9f8e7d6c`). The install's id decides (§15.3: it outlives a lost
    store); the label is for the owner's eyes. The reader takes the LAST such line (`ParseCardFooter`), so a title or a
    first prompt with the same words cannot be read as it.
  - **The read:** a poll that reads the channel from its start while the store holds no thread row sets
    `ChannelState::adopting`. Until that read reaches the channel's present while the install works, every root that
    is one of this install's cards is kept as a CANDIDATE (`_noteCard`; of several cards of one session the youngest),
    and the youngest 🔎 Search root as the Search thread. A run that ends in between starts the read over
    (`ResetForAdoption`: the candidates were in memory).
  - **No new thread is posted while that read runs**, for 10 minutes of a run at most (`kAdoptHoldMaxMs`: a read that
    cannot finish must not keep new sessions without a thread). This also holds at a first start in a channel, where
    the read finds no card.
  - **The session takes its card when the registry knows it** (`_adoptStep`, the tick). The connector starts before
    the first window loads the fleet, so a card can be found before its session is known: it waits, and is looked at
    again when the registry's number of sessions changed or a session with no thread asks for its card. An open
    session takes its card whatever the card's age; a closed one while the card is younger than 30 days; a card whose
    8 characters two sessions share belongs to nobody.
  - **The adopted row:** the history counts as replayed; the mirror takes the transcript up at the end of its last
    complete line (`_mirrorFromEnd`); nothing written under the root before now is read (the floor), and an emoji
    that is on the card already is no action; the first prompt the card shows stays on it (`CardFirstPromptOf`, taken
    only from a card whose lines are where they are expected).
  - **The adopted card costs no call by itself.** Its hashes are not known; its state line (the root's subject) and
    whether it said "closed" are. Wrong in either: one edit now. Right in both: an open session's card is redrawn in
    the drawing lane (one card per 10 s, not in a run's first minutes: after a lost store every card is such a card),
    and a closed session's card is final (`AdoptedCardVerdict`).
  - **What is not found again:** an install that cannot read the channel (a mirror, §15.3) cannot look for its cards,
    and the cards of v1 have no footer.
- **The tick** (`c01eee655`'s changes, made for the Telegram bot): it reads the registry's shared lean records
  (`SharedLiveForScan`, no copy); a card's text is built only for a session whose record changed since the last pass (a
  registry observer marks it); a thread's transcript is asked for only when the transcript watcher saw the file move
  (`ProcessTranscriptStamp`); a session with no transcript yet is looked up in the watcher's index
  (`LookupClaudeTranscriptPath`). As built (M11):
  - **No observer is needed for "the record changed".** The registry keeps ONE shared lean record per open session
    and makes a new one only after a write. The same object at a later pass therefore means that nobody wrote the
    session. A card that was found settled (it says exactly what the session says) is remembered with its inputs —
    that record, the tab color, the local day, whether a source can edit — and is not built again while all four are
    the same. A quiet write (the scanner's context size) makes a new record too, which an observer would not be told.
  - **A card that is not settled is looked at in every pass**: an edit that is due or on its way, a context size that
    waits to stand still, a drawing whose turn in the slow lane has not come. Every answer of a card edit makes the
    next pass look again.
  - **A queued edit whose card is no longer wanted** (the session went somewhere and came back to what the channel
    shows) is taken out of the outbox again: no call.
  - **The live mirror** leaves a transcript alone — no stat, no read — while the watch is healthy and counted no change
    since a read that reached the file's end, nothing is held, and the file was asked for less than 30 s ago
    (`MirrorReadCanBeSkipped`). A held text keeps the pass running: the session's state can make it the final reply
    with no new line in the file.
  - **The lookup of a transcript that is not known yet** asks the watch's index, except for a closed session: its
    "no transcript" finishes the thread for good, so the folder walk confirms it (`ResolveClaudeTranscriptPath`).
  - **The legend's fleet board** reads `SharedLiveForCards`.
- **One set of rules with the Telegram bot:** the queue's insert point (`FreshRemoteInsertIndex`), the fresh and
  left-over rule (`IsFreshRemotePrompt`), what a waiting prompt shows (`RemotePromptWait`) are called, not copied.

### 15.12 Features

- **Claude's questions** (D-C15; M13). `AskRegistry` takes several connectors: each sets its own acceptor and listener
  under a name; a request is taken when any acceptor takes it, and every connector that took it HOLDS it; the first
  answer wins, and the other connector shows who answered. The question hook is written when `messagingEnabled` is on,
  or `teamsEnabled` with a `teamsInbound` that is not `none` (`QuestionHookWanted`). In the thread, each question is one
  reply:
  - line 1: `🤖 ❓ Claude asks (1 of 2)` — the dialog alerts once, with its first question;
  - line 2, the legend (D-C15): `1️⃣–3️⃣ pick · reply “2: words” for your own answer · the PC's dialog works too`;
  - then the question (its header in front) and its numbered options, each with its description and its preview.
  One question with one pick is answered at once by the owner's tap, or by their words. Several questions, or a question
  that takes several picks, end with a step that shows every answer: ✅ sends them, ❌ cancels the question (the PC's
  Esc: Claude stops the turn and waits).
  - **A tap:** on a question of one pick it replaces the answer; on a question of several picks it toggles the option
    (a number set again takes the pick out). The owner's emoji is removed as it is taken.
  - **A typed reply:** `2: words` is the owner's own answer to question 2; a reply with no number is for the first open
    question; `1` or `1,3` names options — a question of one pick takes the last one, and a question of several picks
    gets each one ADDED (a typed number never takes a pick out: the same reply sent twice gives the same answer). A
    number with a digit right after its colon is words ("2:30 works for me" is a time). For a question whose options
    have previews, the words are its NOTE (the PC's Notes field), and for one such question ✅ on the question itself
    sends a note alone.
  - **`teamsInbound: actions`** (§15.6): the number emoji, ✅ and ❌ act; typed answers are refused, as every other
    word from Teams is.
  - **Who answered:** the mirror's answer line ends with "answered from Teams", "answered in Telegram" or "answered at
    the PC" (§6.1); a pick that comes after the answer is told "Too late: this question was answered in Telegram
    first". The Telegram bot's card of a question that Teams answered reads "✅ Answered in Teams".
- **An approval alert carries the screen** (M13): the notice of §6.4 is posted with the terminal's screen as a picture
  when the hosting window gives it within 6 s (`kApprovalScreenWaitMs`), and says that ↩️ and 🛑 on the card answer it.
  After 6 s the notice goes alone and names 🖼️. It is ONE alert with the dialog of the same moment: a question dialog
  that opens while the notice waits takes its place, and a dialog that opens within 30 s after a notice posts its
  questions without a second alert.
- **A new session** (D-C16; M14; the mechanics are §9.1): three steps under the owner's post, each a numbered reply.
  - **The folder:** the folders sessions worked in, 1️⃣–🔟, or a folder's full path typed.
  - **The model:** `Default (<the settings' model>)` first, then the launch menu's models and presets
    (`MessagingNewThreadWizard.h`'s list). Another model is typed as `/model <id>`, a preset that has no line as
    `/model @name`.
  - **The window:** line 1 is the default — the window of the folder's newest open tab, the new tab right after it —,
    then each window by its name (`ServiceHooks::windowCensus`); a window's name can be typed. With one window, or with
    no window that answered, the step is not asked.
  - **A default for a period:** the owner replies `1d`, `7d`, `14d`, `1m` or `3m` under a step BEFORE the pick (the
    reply gets 👌); that pick is the default of that step until the period ends (24 hours, 7, 14, 30 and 90 days), and
    the step is not asked meanwhile. Every step can have one: with all three a new post opens its session with no tap.
    The "Opening…" reply names each default in use and its end. A default that names something gone (a folder, a
    preset, a window) ends, and its step is asked.
  - **`/defaults`** under the legend shows the running defaults; `/defaults stop folder | model | window | all` ends
    them. The legend's thread is the place for what belongs to no session (`/defaults`, `/status`, `/help`; §9.2).
  - A start the PC refuses (no PowerShell 7: `ServiceHooks::startBlocked`) is answered under the post with the PC's
    reason, before any step is asked and again at the launch; a launch that no window took, or that the window
    refused, is answered there too.
- **The 🔎 Search thread:** a pick by a number emoji on the newest answer, beside the typed number (§9.3).
- **The conversation hold** (OBSERVER.md §22; MESSAGING.md §21.60; M15). A managed tab's resume waits in its tab while
  another live claude runs its conversation, and its gate keeps a HELD file while it waits
  (`<profile>\conversation-hold\<session>.held`). An owner who sent a prompt to such a session from Teams would see
  nothing happen, so the thread says why:
  - **The notice:** the tick looks at the HELD files every 2 s (`_convHoldStep`; `PlanHoldNotices`, pure) and posts ONE
    notice per waiting gate into the session's thread: "⚙️ ⏸️ Waiting: this conversation already runs in another claude",
    with that claude's process, its start and its folder. It is silent (no alert) and goes in the session's lane.
  - **One per gate:** a gate whose notice is watched has it; a notice on its way, or one refused less than a minute ago,
    is not posted again; a gate of a session with no thread is told when its thread exists; another gate of the same
    conversation is a new hold and is told again. A HELD file whose gate process is gone (its tab was closed while it
    waited) is removed, as the Telegram bot's own pass removes it.
  - **The watch:** `MessageKind::Hold`, the gate's process in its payload, with no end of its own. The look ends it when
    the hold ended, so a restart of the connector posts no second notice for a hold that still stands.
  - **▶️ on the notice** starts the tab anyway (`_startHeldTeams`): the HELD file is read at that moment, and only while
    the gate the notice was made for still waits is the GO file written that names it (a sibling file moved over the
    target: the gate reads it every quarter second). The emoji is consumed and answered. A GO file that could not be
    written keeps the watch, so the owner can set the emoji again. An emoji older than 10 minutes starts nothing
    (§15.9: this watch never ends on its own, so its emoji can be read long after it was set).
  - **In the tab** the gate says "Starting it here anyway (asked from Telegram or Teams)." and logs `tab start released:
    remote`; a gate cannot tell which connector wrote its GO file.
  - No window is asked: the connector and the gate meet through the two files alone, so the notice and the start work
    whichever window hosts the tab.
- **The automatic restart's plan** (HOOKS.md *the automatic restart*; MESSAGING.md §21.62; M15). While the hosting window
  plans an automatic restart of a session in Error, the card shows the plan right under its title — the Telegram card's
  own line (`Msg::CardAutoRestartLine`: "🔁 Restarts by itself at 07:00 · try 2 · until 12:54", "🔁 Continues by itself
  at …" when the try continues the session in place, "⏸ The automatic restart waits: …" while something holds it; a
  clock time, never a countdown) — and its legend line names 🔁 and ✋.
  - **A fact of the card** by its key (`CardRestartPlanKey`: what is planned, its minute, its try, the minute the series
    ends): each try is one edit, and the same plan drawn on another day is none.
  - **🔁** asks the hosting window to run the plan now (`auto-restart-now`: "uninterrupted", with no question — the
    plan's own answer), **✋** to stop it (`auto-restart-stop`: the error is the owner's). The window's word is the answer
    (`AutoRestartAnswerHtml`); a record with no plan is answered at once, with no window asked; with no window that
    hosts the tab the owner is told so.
- **The session's note** (SESSION_NOTES.md; MESSAGING.md §21.59; M15). The card shows the note under its title, with its
  own line breaks: its first 8 lines and 600 UTF-16 units (`CardNoteShown`), then "… (/note shows all of it)".
  - **`/note`** shows the whole note with when it was written; `/note <text>` writes it, `/note + <text>` adds a line,
    `/note -` removes it (`Msg::ParseNoteCommandArgs`, the Telegram bot's own reading). It is the session store's note:
    the PC's editor, the Telegram card and this card show one value.
  - **Where the card gets it:** read from the store at a session's first card (`_noteForCard`), then again only when a
    note was written somewhere in this process (`_notesStep` on `SessionNotesEpoch`). The shown part of the note is a
    fact of the card (one edit when it changes); what the card does not show is none.
  - **The settled card:** the note is an input of the card that is not in the session's record. Whatever changes a
    shown note moves `_notesGen`, which is part of the card's settled key (§15.11).
  - **A first prompt under a note:** the note is the owner's own words and stands above the runner line. A card found
    in the channel gives its first prompt only from the line right after the runner line when a note is shown
    (`CardFirstPromptOf`), so a note that holds the prompt's lead is never read as a first prompt.
- **`/retitle [wish]`** (AI_TITLES.md §12; MESSAGING.md §21.63; M15) asks the AI titler for a new title from the
  conversation (`RequestAiRetitle`, through the service's `_retitleAsk`); the words after the command steer it. Nothing
  is answered until the outcome: a rename is told with both titles ("✍️ New title: … (it was …)"), and the card and the
  thread's name follow by the card's own step; a kept title says why, with the AI's answer when that is another title. A
  job that is not taken (one runs already, too many wait, no titler) says why; a Codex session is refused.
- **`/btw <question>`** (MESSAGING.md §21.56; M15): a side question about the session, answered in its thread while it
  works. It is asked in the session's own claude through its link, else by a hidden fork (`AskSideQuestion`, through the
  service's `SideQuestionSeams`); nothing is typed into the session and nothing is written to its transcript.
  - **A command only:** `/btw <question>`, a bare `/btw` (what it does, and how long the session's btw thread is),
    `/btw clear`, `/btw_clear`, `/clear_btw` and `/clear btw` (the thread starts over). A reply that merely starts with
    the words "btw" stays a prompt. `/btw` is read BEFORE the command rules (`Msg::ParseBtwMessage`): `/clear btw` must
    never be queued as Claude Code's own `/clear`.
  - **The cost:** a session whose prompt cache most likely expired (its last request is older than the cache's hour)
    would pay for its whole conversation again. The owner is asked first, with the size; ✅ within 60 s asks anyway
    (a `MessageKind::Confirm` watch that carries the question, `BtwConfirmPayload`), ❌ asks nothing.
  - **The answer:** Claude's words under 🤖, with an alert: "🤖 ☁️ /btw · 14:02 · #2", the question's first line, the
    answer (Claude's Markdown), and a last line that says how it was answered and what it cost the cache. The exchange
    is kept in the session's btw thread (`<profile>\btw\<session>.json`, shared with the Telegram bot), so the next
    question sees it; a placeholder of Claude Code's is shown and never kept.
  - **The work:** one question per session at a time, two at once (`kBtwMaxRunning`), sixteen waiting at most; each
    runs on a worker thread, where the ask blocks for up to minutes. The owner's reply carries 👀 from the moment the
    question is taken until its answer, or the reason there is none, comes.
  - **The last gate** for a side question's words is `_askBtwTeams` (`teamsInbound`, §15.6): a confirm's ✅ comes
    through it too, so a mode switched to "actions" meanwhile hands nothing on.
- **Not in v2:** voice (a channel has no voice message), a merge of two queued prompts, files to the owner (📤) and
  files or pictures from the owner.

### 15.13 Milestones

| # | Milestone | Built | Verified by |
|---|---|---|---|
| M9 | A fake channel for the harness (a seam under `GraphClient`); the sign rule and the text reader's emoji (§15.2); Graph's clock (§15.5); the paged thread read and the thread's memory (§15.8, without its last two rules: M11); the age rule and the emoji rule (§15.9) | yes (§15.15; not compiled: D-C11) | the m5 harness (at home); O9, O15 |
| M10 | One install per channel (§15.3); the private-channel check and the confirmation (§15.4); `teamsInbound` (§15.6); failures told in the channel (§15.10, without the PC's notification: M16) | yes (§15.15; not compiled: D-C11) | the harness; two installs, live |
| M11 | The pace and the poll at a state change, the budget (§15.7); a watched reply's emoji from the replies page and the second read of a thread that shows nothing new (§15.8); the read before a retry, the card rules, the status emoji (§15.10); the tick's shared records and the public rules (§15.11) | yes, in three parts (§15.15; not compiled: D-C11): the poll; the read before a retry, the card rules, the status emoji; the tick | the harness; O10, O12; a count of requests in the log |
| M12 | The row store, a closed session's 30 days, threads adopted by their footers (§15.11) | yes (§15.15; not compiled: D-C11) | the harness; a lost profile, live |
| M13 | Questions; the raw ↩️; the approval alert with the screen (§15.12, §15.9) | yes (§15.15; not compiled: D-C11) | the harness; a live question |
| M14 | A new session's three steps, the defaults, `/defaults`, the refusals; Search picks by emoji (§15.12) | yes (§15.15; not compiled: D-C11) | the harness; a live post |
| M15 | The hold, the restart plan, `/retitle`, `/note`, `/btw`, `/queue`, ⚡ and ⏫, an edited or deleted waiting reply (§15.12, §15.9) | yes, in two parts (§15.15; not compiled: D-C11): the waiting reply, the queue's emoji and the check before a send; the hold, the restart plan, the note, `/retitle`, `/btw` | the harness; O11, O17, O18 |
| M16 | The cog: the channel list, the holder and Take over, the new settings (the check box of `teamsSoleMemberConfirmed` among them); the PC's notification of a lost reader (§15.10); this document rewritten as built; SETTINGS.md, LOGGING.md, CLAUDE.md | yes (§15.15; not compiled: D-C11) | the owner's eyes; the harness for the list and the notice; O19 |

### 15.14 Measured on 2026-12-23

- **Graph's limits** ([Microsoft Graph service-specific throttling limits](https://learn.microsoft.com/graph/throttling-limits#microsoft-teams-service-limits),
  read that day): `POST …/messages` and `POST …/replies`: 1 request a second per channel and 1 per user;
  `GET …/messages`: 1 a second per channel; every Teams request not listed (an edit, a reaction, the delta, the
  replies): 1 a second per chat or channel and 1 per user. "A sustained limit of approximately 83 percent of the listed
  value is also evaluated over a longer window." `replies?$top` takes 50 at most; the delta's `$top` 50.
- **With the Azure CLI's token, read-only, in the owner's channel:** `GET /me/joinedTeams` 200; `GET
  /teams/{id}/channels?$select=id,displayName,membershipType` 200; `GET /teams/{id}/channels/{id}` 200 with
  `membershipType: private`; `GET …/members` and `GET …/allMembers` 403; `GET …/messages` 403 (as in November). The
  token's scopes that day: `Application.ReadWrite.All AppRoleAssignment.ReadWrite.All AuditLog.Read.All
  DelegatedPermissionGrant.ReadWrite.All Directory.AccessAsUser.All email Group.ReadWrite.All openid profile
  SubjectNameRegistration.ReadWrite User.Read.All User.ReadWrite.All`.
- **The history replay's size** on one PC's transcripts (sessions changed in 7 days, the conversation without tool
  lines): 118 sessions, 1 turn in the median, 61 at most; 430 MB of transcripts make 1.79 MB of mirrored text: 130 posts
  of 60 KB for the whole history, 126 for the newest 20 turns.
- The open checks O9 to O15 that only a live run can answer are in [`TEAMS.md`](TEAMS.md) §15.2.

### 15.15 What each v2 milestone built

**M9 (2026-12-23; not compiled, D-C11).**

- **The sign rule (§15.2).** `kSignClaude` 🤖, `kSignOwner` 👤, `kSignAgentmaster` ⚙️, `SignOf` and `SignedPostHtml`
  (`TeamsModels.h`). `BuildPostJson` and `BuildImagePostJson` sign every body, so no post leaves without a sign. The
  builders of Claude's words write 🤖 themselves (the final reply, a question, a plan, an API error, the verbose
  narrative); the "You" lines carry 👤 (the Telegram builders write it); every other body gets ⚙️ from the sender. A
  reply that is split keeps one sign on all its parts (`_postReply`). `ClassifyInbound` is the reader's list of tests;
  `IsOwnerMessage`, `ClassifyNewRoot` and `NewOwnerReplies` are built on it, and `teamsForeignMarkers` applies to
  replies too. A message that is not of type `message` (a system message, an object with no type) is nobody's words.
  The legend post names the three signs and says that a message of the owner's must not start with one.
- **Two belts stay under it:** the journal of post ids (`ChannelState::ownPosts`: test 4 of §15.2, until M12 moves that
  list into the thread's row) and the 10-minute fingerprint of a queued post (`_isRecentOwnPost`; M11's read before a
  retry takes its own fingerprint from the queued body, and this belt stays).
- **The text reader's emoji.** `PlainTextFromTeamsHtml` writes the `alt` text of an `<emoji>` element and of an `<img>`
  whose `itemtype` names an emoji (`detail::TagAttribute`).
- **Graph's clock (§15.5).** `GraphResult::serverDateMs` (the `Date` header), `_noteServerClock` after every call,
  `_graphNowMs()`. It judges: the age of a reply, of a new post and of an emoji on a card; the age word in an offer; the
  journal of Agentmaster's own reactions; and the Search thread's "written in this run".
- **The paged read and the memory (§15.8).** `ReadThreadPage`, `RememberSeen`, `Thread::seen` (id, time, whose) and
  `Thread::floorMs`; 50 replies a page, 10 pages, 100 ids. `_readThreadReplies` is all or nothing (a page that cannot
  be read takes nothing of the read), remembers every reply before it handles the owner's, and saves the state before
  the first one runs. A v1 row's `lastReplyMs` becomes the floor. The Search thread and a new post's steps still read
  one page against a time mark (`NewOwnerReplies`): few replies land there. **Not in M9:** a watched reply's emoji from
  the page, and the second read 5 s later; both need M11's list of pending reads.
- **The age rule (§15.9).** `ClassifyAge` (the Telegram bot's `IsBacklogUpdate`, then a day). A reply acts, is offered
  (`BacklogOfferHtml`) or is history. A new post gets its step, an offer (`_offerNewPost`, `NewPostOfferHtml`: ✅ starts
  the step from the words the watch carries) or nothing, and each post gets it once (`ChannelState::doneRoots`, kept
  two days). A legend emoji on a card that is 10 minutes old when it is read is removed and not run.
- **The emoji rule (§15.9).** `_rootReactions` and `_cardAction` ask `ActionForReaction` first; an emoji with no meaning
  on a card stays where the owner put it.
- **The harness.** `tests/teams_test_peer.h`: `FakeChannel` (it derives from `GraphClient`, whose calls are virtual for
  it) and `TeamsServiceTestPeer` (the service's friend). `tests/tests_teams_service.cpp`: nine scenarios on the real
  service. `tests/tests_teams.cpp`: `TestTeamsSigns`, `TestTeamsAge`, `TestTeamsThreadRead`. In the service for it:
  `_testAppToken`, `_readGapMs`, and `_pickNextWrite` (the send loop's choice of the next write, taken out of the loop
  so the harness sends in the same order).
- **Found on the way.** `_watchedStep` had a parameter that it never used; the app's build stops on that (C4100 is an
  error there). It takes the root alone now.
- **What the owner sees differently from v1:** every post starts with a sign; a reply written while Agentmaster was
  closed runs when it is younger than 10 minutes; an offer says the age, not "while Agentmaster was closed"; a new post
  that is hours old gets an offer where v1 said nothing; a thumb on a card is left alone.

**M10 (2026-12-23; not compiled, D-C11).**

- **The start's checks.** A run begins in `Hold::Checking` and does the channel's work only in `Hold::Working`
  (`_startChecksStep`, the gate of `_tickOnce`; `_pollOnce` has the same gate). The order: the channel's kind
  (`_kindStep`, the tick), then the search for a legend and the lease (`_pollOnce`, `_leaseStep`). `_enqueue` and
  `_requeue` drop every write of an install that is silent or was refused, except the two that settle the hold
  (`OutboxItem::evenSilent`: the owner's Take over, and the fold of a second legend).
- **One install per channel (§15.3).** `InstallIdentityOf` (the computer's DNS host name and the profile folder; the
  service makes it once), `LeaseHtml` / `ParseLease` / `LeasesInPage` / `DecideLease`, `IsLegendRoot`, all pure.
  `_leaseStep` reads the legend's replies by pages until a lease is found. `_postLease` posts one: by itself for a
  free channel or a legend this install made, and by the owner's word (`RequestTakeOver`, `_holdStep`). Its answer
  makes the install the holder only when the post it hangs under is still the legend. `_goSilent` drops the queue and
  what the run had in flight. `_notWorkingRoot` keeps the first sync's roots (`_heldRoots`) and finds the oldest legend
  (`_legendCandidateId`); `_checkingLink` keeps the delta link in memory until the install works. `_legendRival` folds
  the younger of two legends. `ChannelState::legendCreatedMs` is the legend's own time (a state from before it takes
  it from the delta).
- **The channel's kind (§15.4).** `GraphOp::ReadMeta` with the scopes of "Get channel" (`ScopesFor`),
  `ChannelFactsPath`, `ChannelKind`, `ChannelKindAllowed`, `ShouldAskChannelKind`, `ShouldWaitForKindSource`. A source
  that is refused is left out and the next one is asked; a call with no answer decides nothing and is made again 15 s
  later. `teamsSoleMemberConfirmed` is part of `WantsToRun`: without it the service does not start.
- **`teamsInbound` (§15.6).** `InboundMode`, read at each use (a change between `all` and `actions` needs no restart).
  The gates: `_handleOwnerReply`, `_startWizard`, `_offerNewPost`, `_searchStep`, and the last ones before words leave
  the connector (`_queueTeamsPrompt`, `_steerTeams`, `_launchFromWizard`). With `none` the poll reads nothing and the
  install is a mirror.
- **A lost reader or editor (§15.10).** `_capabilityStep` (the tick, for an install that works), `DecideCapabilityNotice`,
  `ChannelState::couldRead` / `couldEdit` / `toldReadLost` / `toldEditLost`. The reader's notice carries an @mention
  (`_postToRoot` takes an alert now); the editor's does not. The reader's notices are for an install with an app, the
  editor's for one with the Azure CLI switched on. **Not in M10:** the PC's own notification (no seam for it yet: M16).
- **The status line.** `StatusFacts::soleMemberConfirmed`, `held` (`HeldLine`: checking, not private, silent with the
  holder's name) and `notes` (`StatusNotes`: a kind that is not known, a channel that was allowed, what `teamsInbound`
  switched off).
- **The harness.** The stand-in answers the channel's facts (its kind, or a refusal) and removes a message for good;
  `ArmAtStart` leaves the checks open; several services on one stand-in are several installs. Nine scenarios
  (`tests_teams_service.cpp`, 9 to 16 in its header) and `TestTeamsInstalls` (`tests_teams.cpp`).
- **Found on the way, in the first draft of this milestone, by reading it against the scenarios:** a silent install
  dropped the edit that folds its second legend (the whole queue was cleared); a lease posted under a legend that was
  folded meanwhile made the install work again; a lease that the queue refused left its "on its way" mark set for
  ever, so a later Take over never posted; the kind was decided by whichever token came first; the status line hid
  the sign-in hint while the checks waited for a first token; a delta link saved while roots waited in memory lost
  them when the run ended first.
- **What the owner must do after this milestone:** set `"teamsSoleMemberConfirmed": true` in the profile's
  `settings.json` (the cog's check box is M16). Until then the status line says "not started. Confirm …".
- **What the owner sees differently:** the legend's thread holds one lease reply per install that took the channel;
  a second PC in the same channel stays silent and says so in its status line; in a channel that is not private
  nothing is posted.

**M11, part 1: the poll (2026-12-23; not compiled, D-C11).**

- **The pace (§15.7, D-C14).** `NextPollDelayMs` counts from the last TRIGGER (`PollFacts::lastTriggerMs`): the run's
  start, the owner's last action (`_lastOwnerActionMs`) or the last alert queued (`_lastAlertMs`, set by `_postReply`
  and `_postToRoot` for a post that alerts). 5 s for 10 minutes, 20 s for the next 60, 60 s after. `ownerAwaited` and
  `lastChangeMs` left the rule and the service.
- **A session's state change polls.** `_threadsStep` compares each thread's session state with the last pass
  (`ThreadRuntime::pollState`; a session's first pass is no change) and sets `_pollSoon`; the poll loop then waits no
  longer than 5 s after the poll before it (`NextPollAtMs`).
- **The budget.** `_pollOnce` is: the gate and the lease (§15.3), the delta's pages (`_readDeltaPages`), then
  `_runThreadReads`. A root that needs a read — a session's thread, a post with a step or an offer, the Search thread —
  goes into `_pendingReads` (`_noteChangedRoot`; one entry per root); every other root is handled at once. One poll
  makes 8 of the waiting reads in `OrderThreadReads`' order. The classes read `_state.watched` and `_tracks` (an open
  watch) and `_threadActiveMs` (an alert or the owner's action in the last 10 minutes).
- **The watched replies' emoji from the page (§15.8).** `_readThreadReplies` is two halves: `_readThreadPages` (the
  pages, the memory, the save; it keeps the first page's messages) and `_handleOwnerReplies`. `_readSessionThread`
  runs the card's emoji, the pages, `_watchedStep` with the first page, then the owner's replies: an emoji still acts
  before a reply written in the same moment. A watched reply that the page lists as deleted loses its watch.
- **The second read (§15.8).** `ShouldReadThreadAgain`; `OutboxItem::rootId` names the thread a write goes into, and
  `_sendOne` notes when it ends (`_threadWriteEndedMs`); a write that ended since the poll before (`_prevPollStartMs`)
  explains the thread's listing. A read of the whole channel (`_fullSync`, `PendingRead::fullSync`) plans none.
- **A failed read is made again** (`ThreadRead::failed`, `PendingRead::failedReads`, 5 times in all).
- **The queue's insert point** is the Telegram bot's own function (`Msg::FreshRemoteInsertIndex`), so a left-over
  prompt of either connector never blocks a new message (§15.11).
- **Reads keep 1.25 s apart** (`kMinReadGapMs`).
- **The harness.** `tests_teams.cpp`: `TestTeamsPoll` (the pace, `NextPollAtMs`, the order, the second read's rule),
  `MessagesOfPage`. `tests_teams_service.cpp`: `FleetRig` (several sessions with threads) and scenarios 17 to 22.
- **Not in this part:** the read before a retry, the card rules and the status emoji (§15.10), the tick's shared
  records (§15.11).
- **What the owner sees differently:** an answer in Teams is read within 5 s for 10 minutes after an alert or after
  their own last action, within 20 s for the hour after that, within 60 s later; the channel's read costs about 7,700
  polls a day on the example day of the decision page, where v1 made 17,280.

**M11, part 2: the card, the status emoji, the read before a retry (2026-12-23; not compiled, D-C11).**

- **The card's rules (§15.10).** Pure, in `TeamsModels.h`: `CardFactsHash` (and `CardFacts::sinceMinute`, the fact
  behind the "since" word), `CardFace`, `ApplyCardPlace`, `CardPlaceFactsForThread`, `RecordCardFace`,
  `DecideCardStep` (`CardStepFacts`, `CardStepVerdict`), `SlowCardEditDue`, `ThreadSessionIsClosed`
  (`ClosedThreadFacts`). `TeamsModels.h` includes the Telegram bot's `MessagingCardEdits.h` and calls its rules
  (`Msg::DecideCardEdit`, `Msg::CardPlaceFactsFor`, the 25K step, the 30-s settle, the 3 minutes before the slow lane
  opens). In the service: `_cardStep` (the place facts from the row, the verdict, the slow lane), `_onCardEdited` and
  `_onRootPosted` (they record the card's face), `OutboxPriority::Drawing`, `_lastSlowCardEditMs`.
- **The thread's row** gained `cardFactsHash`, `stateLine`, `cardModel`, `cardEffort`, `cardContextK` and
  `closedShownMs`. A row from before reads them as "not known" and "not finished": its card's next difference is
  edited once.
- **Closed sessions.** `_threadsStep` asks `ThreadSessionIsClosed` for every thread whose session is not open
  (`ThreadRuntime::seenOpen`, `ServiceHooks::windowsRestoring`, `ServiceHooks::sessionHeld`). A closed one runs
  `_mirrorStep` and `_cardStep` until both say "nothing more": `_mirrorStep` and `_liveStep` return whether the mirror
  is at rest (every line read, nothing held, and the committed cursor at every commit the mirror asked for:
  `ThreadRuntime::commitWanted`). Then `Thread::closedShownMs` is set and the thread is skipped. A closed session's
  card names the day in "since" (`CardFactsFromSession`).
- **The status emoji (§15.10).** `kPromptSeenAfterMs`, `PromptStatusToShow`; `_trackPrompt` starts a follow with no
  emoji, and `_trackStep` puts the first one.
- **The read before a retry (§15.10).** `FindSentPost`, `PostFingerprintOfBody`, `kSentPostSlackMs` (pure);
  `OutboxItem::sendBeganMs` and `lookBeforeRetry`; `_sendOne` looks first when the try before it got no answer or a 5xx,
  and once more before it gives a post up; `_lookForSentPost` reads the place (`SentPostLook`: found, not there, could
  not look); `_noteAnsweredPost` / `_answeredPostMs` are the posts whose own answers came in this run. `_readGet` now
  takes its read slot under the lock, because the send thread reads too.
- **The harness.** The stand-in loses an answer after it carried the call out (`LoseAnswers`) and lists the channel's
  roots by their last change. The peer runs the threads' step, the card's step and the follows' step.
  `tests_teams.cpp`: `TestTeamsCardRules`, `TestTeamsSentPost`, the status emoji's rule, the row's round trip.
  `tests_teams_service.cpp`: scenarios 23 to 26 (the status emoji; the card's rules; a closed session's thread and the
  start-up hold; the read before a retry).
- **Found on the way, in the code this part read:**
  - No start-up hold existed. At an app start every session is loaded as not open, so the first pass of the threads'
    step would have edited EVERY card to "closed", and the next minute back.
  - "The closed card was shown" was kept in memory only: every start visited every closed session's thread again.
  - A closed session's history replay could stop for good: the replay ran only until the card said "closed".
  - With no source that can edit, every start told every thread's state line again (the line told was in memory only).
  - A read of the channel can put a post into the journal by its fingerprint before that post's retry looks for it. The
    look therefore rules out only the posts whose own answers came, never the journal.
  - The header of `TeamsService.h` still named the v1 poll times.
- **What the owner sees differently:** the eyes on a reply only when the prompt waits; no card changes at a start; a
  card's context size in steps of 25K while Claude works, exact when it rests; a closed session's card with its day;
  after a start with parked tabs, each card's own legend line catches up one card per 10 s.

**M11, part 3: the tick (2026-12-23; not compiled, D-C11).**

- **Shared records (§15.11).** `_threadsStep` reads `SessionRegistry::SharedLiveForScan`, and the legend's board
  (`_fleetLines`) `SharedLiveForCards`: no record is copied for a pass.
- **A settled card is not built again.** `_cardStep` returns `CardStepResult` (Settled, Left, Pending).
  `ThreadRuntime::cardSettledRecord` / `cardSettledColor` / `cardSettledDayKey` / `cardSettledCanEdit` remember the
  inputs of a card that was found settled; `_threadsStep` skips the card's step while all four are the same.
  `_onCardEdited` (any answer), a failed state-line reply and a new thread clear the mark.
- **A queued edit is taken back** when the card is back at what the channel shows (`_cardStep`, by the edit's path).
- **The transcript.** `_liveStep` takes `ProcessTranscriptStamp` before its read and asks `MirrorReadCanBeSkipped`
  (pure; `MirrorFollowFacts`, `kMirrorResyncMs`); `ThreadRuntime::followCaughtUp` and its four companions keep what the
  last read saw. `_mirrorStep` looks a missing transcript up with `LookupClaudeTranscriptPath` (an open session) or
  `ResolveClaudeTranscriptPath` (a closed one).
- **The shared rules** (`FreshRemoteInsertIndex`, `RemotePromptWait`, `SteerInsertIndex`, the place facts, the card's
  verdict) are the Telegram bot's own functions, called. `IsFreshRemotePrompt` is the scheduler's question about a
  prompt with a remote source; the connector asks it nowhere (the pre-send check that would is M15's).
- **The harness.** `tests_teams.cpp`: `TestTeamsTick`. `tests_teams_service.cpp`: scenario 27 (a card rests while its
  inputs are the same; a write that changes nothing on it costs no call; an editor that comes is noticed; a change of
  the session is one edit) and, in 24, the edit that is taken back.
- **What it saves:** with a fleet at rest and a healthy transcript watch, a pass of the threads' step builds no card
  and asks the file system nothing about a thread (the folder colors are read every 30 s); before, each pass copied
  every open session's record, built every card and made one stat per thread.

**M12: the row store, a closed session's 30 days, a lost store's threads (2026-12-23; not compiled, D-C11).**

- **The store (§15.11).** `TeamsService::_stateDb` is a `Msg::StateDb` on `state-<8 hex>.db` (`ChannelStateDbLeaf`).
  `_loadState` opens it on the tick thread and returns whether the state can be saved; `_tickLoop` does nothing of the
  channel until it can, and tries again every minute (`kStoreRetryMs`). `_saveState` writes the changed rows, durable,
  with the residue of the stored document (`TeamsStateResidue`, `StateCompat::ApplyResidue`) and the writer stamp; the
  stop closes the store (its lock would make the next start's open read-only), and the app's close folds its log into
  the file. `SetStoreAside` keeps a damaged store's bytes. The document: `ChannelStateToJson` names the thread list
  `topics`; `ChannelStateFromJson` reads `topics`, or `threads` (the name before M12).
- **The journal of post ids left the head.** `ChannelState::ownPosts` is gone. `_journalPost(r, rootId)` notes a reply
  in a session's thread in that thread's row (`Thread::ownPosts`, `NoteOwnPost`, 200 at most), and any other post in a
  list of the run (`_runOwnPosts`). `_readThreadPages` classifies against the thread's list and then takes out what
  the read met (`ForgetReadOwnPosts`). The design named "the thread's own list of seen ids" for this; put into that
  read memory, the ids would end a paged read early and raise the floor (§15.2), so the row has a list of its own.
- **The head row.** `kJournalKeepMs` is one day (own emoji); `_readDeltaPages` marks the state as changed only when the
  link's text changed.
- **A closed session's 30 days.** `Thread::closedAtMs`, set and cleared by `_threadsStep`; `DropExpiredClosedThreads`
  in `_housekeeping`; `kClosedThreadKeepMs`.
- **The footer and the adoption.** `CardFacts::footer`, `CardFooterText`, `ParseCardFooter`, `CardSaysClosed`,
  `CardFirstPromptOf`, `OwnCardFooter`, `IsSearchRoot`, `AdoptCandidate`, `NoteAdoptCandidate`, `SessionPrefixIndex`,
  `DecideAdoption`, `AdoptedThread`, `AdoptedCardVerdict`, `ResetForAdoption`, `OffsetAfterLastLineBreak` (all pure).
  In the service: `ChannelState::adopting` set by `_pollOnce` and cleared by `_readDeltaPages`; `_noteCard` (from
  `_onChangedRoot`); `_adoptStep` (first in `_threadsStep`); the hold on new threads and on the Search root; the
  adopted card's verdict in `_cardStep`; `_mirrorFromEnd` in `_mirrorStep`.
- **Found on the way, in the code this milestone read:**
  - The connector starts before the first window loads the fleet. An adoption that asked the registry once, when the
    read ended, would have found no session and posted second threads; so a card waits for its session.
  - The start's checks keep the first sync's roots in memory and handle them in the poll that makes the install work.
    The tick could post a session's new thread in the moment between "works" and that poll's look at the kept roots;
    the hold on new threads while `adopting` is set closes it.
  - A closed session with no transcript path in its row was looked up by a walk of every project folder. After a lost
    store every closed session's row is such a row, so the index is asked first and the walk only confirms a "none".
  - `_holdStep`'s mirror (an install that cannot read) would have waited 10 minutes at every start for a read that an
    earlier run began; it gives that read up.
- **The harness.** The peer opens, saves and closes a real store in a scratch folder (`OpenStore`, `Save`,
  `CloseStore`, `StoreRows`), runs the housekeeping, the adoption and one thread's transcript step.
  `tests_teams.cpp`: `TestTeamsRowStore`. `tests_teams_service.cpp`: scenarios 28 to 32 (the store in each state a
  start can find it in; a thread's own posts and the reader's fourth test; the 30 days; a lost store; the mirror's
  start at the transcript's end).
- **What the owner sees differently:** every card ends with a line that names the PC, the profile and the session;
  after a lost profile or a damaged store the old threads go on, with no second thread and no second Search thread; a
  closed session's thread is forgotten 30 days later (a session resumed after that gets a new one); and a store that
  cannot be used shows in the status line, with a connector that waits for it.

**M13: Claude's questions, the raw ↩️, the approval notice with the screen (2026-12-24; not compiled, D-C11).**

- **The ask registry takes several connectors** (`HooksBridge.{h,cpp}`; INTERACTIVE_TOOLS.md §10.1). Each connector
  has a name (`kAskConnectorTelegram`, `kAskConnectorTeams`) and sets its own acceptor and listener under it. `Open`
  asks every acceptor; the connectors that took the request are `AskEntryInfo::takenBy`, and each HOLDS it.
  `Snapshot(connector)` lists what that connector holds. `Answer(id, connector, line)`: the first decision wins, and the
  request names its connector (`answeredBy`; `AnsweredBy(id)`, and `AskAnsweredWhere` for the words "in Teams" / "in
  Telegram"). Three ways out of a hold, and they are not the same:
  - `Release(id, why)`: a FACT about the dialog (answered at the PC, its session ended, its questions cannot be read).
    The helper hears "{}" whoever else holds the request.
  - `Withdraw(id, connector, why)`: THIS connector cannot show or answer it any more (it stops, its thread or topic is
    gone, it went silent). The helper hears "{}" only when no other connector holds the request.
  - `Forget(id, connector)`: the connector is done with a finished request. The entry goes when nobody holds it — at
    the last Forget or Withdraw, or at the worker's own note when every holder let go before the reply was written.
  Every listener is called for every change, so one connector's answer wakes the other one's tick.
- **The Telegram bot** (`Messaging.Questions.cpp`, `AskQuestion.h`) takes part under its name. Its stop, a session
  with no topic and a topic that is gone now Withdraw (they released before, which would take a question away from
  the Teams thread that shows it; `QuestionEffects::releaseOnlyHere`). A card whose question another connector answered
  reads "✅ Answered in Teams" (`AskCardModel::answeredWhere`), also when the transcript's result did not come within
  `kAskConfirmTimeoutMs` of the delivery; a tap on it and a decision that came too late name the place too.
- **The question hook** is written when `QuestionHookWanted(settings)` says so (`ClaudeSpawn.{h,cpp}`):
  `messagingEnabled`, or `teamsEnabled` unless `teamsInbound` is `none` — the rule of `InboundModeFromWord` in its
  smallest form, because that file is also compiled into the CLI; the harness holds the two rules together. Both
  writers of the hooks settings ask it. `Engine.cpp` hands the registry to the connector (`SetAskRegistry`).
- **The dialog** (`TeamsService`, in memory only: a request ends with its process).
  - `_questionsStart` sets the acceptor (`_acceptsAsk`: the install works in its channel, something posts and
    something reads, `teamsInbound` is not `none`, and the session is an open Claude session). `_questionsStop` removes
    it and lets go of every held request.
  - `_questionsStep` runs at every tick (the registry's listener wakes the tick). A request it has not seen becomes a
    `QuestionDialog` with the key `MakeQuestionKey` ("<the run>-<the request's id>"). `_openQuestionDialog` runs the
    session's transcript step first, then posts one reply per question (`AskQuestionPostHtml`, `QuestionLegendLine`),
    the first with the alert, and the answers step (`QuestionStepHtml`) when `QuestionDialogHasStep`. Each reply is
    watched from its answer on (`MessageKind::Question`; payload "<key>:<n>" or "<key>:step"; 24 hours). The step
    follows each dialog's request: delivered, released, gone, its session ended, its thread gone. An ended dialog is
    kept 30 minutes (`kQuestionKeepMs`) for the answer line and for a late emoji.
  - A request whose session has no thread waits 30 s for one (`kQuestionNoThreadMs`), then this connector lets go of
    it. An install that does not work in its channel (`_questionsStep(now, false)`) lets go of everything it holds: a
    question hook never waits for a connector that cannot show its question.
  - **Picks.** `_watchedStep` hands every acting emoji of a question's watch to `_questionReaction`: the emoji is
    removed first, then `ApplyQuestionPick`. ✅ and ❌ on any reply of the dialog send and cancel
    (`_sendQuestionAnswers`; the cancel is `Msg::BuildAskDeclineLine`, the PC's Esc). An emoji on a question of an
    earlier run is answered "This question is not open here any more", and its watch goes.
  - **Words.** `_handleOwnerReply` hands a fresh reply that is no command to `_questionText` (`ParseQuestionReply`,
    `ApplyQuestionReply`), which is also the last gate of §15.6 for words that reach Claude through a dialog. A reply
    that was taken gets 👌.
  - **The step** (`_showQuestionStep`) is edited in place; edits of the same step that still wait in the outbox are
    taken out first, so three picks read by one poll cost one edit. With no source that can edit, the changed step is
    a new reply, and every step reply stays watched: ✅ on an older one sends the answers as they are now.
  - **The decision** (`BuildQuestionDecision`) is composed as the PC composes it (`Msg::ComposeAskAnswers`,
    `Msg::BuildAskAllowLine`) and held to Claude Code's bounds for an answer from elsewhere (8,192 characters each,
    32,768 in all). A dialog with no answer is not sent ("Nothing is answered yet"). Only counts and sizes are logged.
- **The mirror and the dialog** (`MirrorLines`, `MirrorState::questionHeld`, `QuestionShow`). The transcript's question
  item asks the service (`_questionForMirror`): a dialog with the same questions (`Msg::AskQuestionsSignature`) whose
  request came between 5 s before and 120 s after the line takes it, and remembers the call's id; with none, the mirror
  holds the question while a request may still come, and posts it itself after `Msg::kAskPairWaitMs`, when its result
  or the next turn follows, or when the session rests. A tool result that names a dialog's call ends the dialog
  (`_questionResultForMirror`) and gives the answer line its place ("answered from Teams"; a result that the transcript
  dates more than 250 ms before the decision is the PC's). When no connector decided, the hook that still waits is
  released there: Claude Code does not end the hook when the PC answers.
- **The approval notice** (§6.4). `_approvalStep` plans it (`_approvalAlerts`) and asks the hosting window for its
  `screen-snapshot`; `_onApprovalScreen` draws the picture on a worker; `_approvalAlertsStep` (every tick, after the
  threads' step) posts it as ONE post — the caption, the owner's @mention with high importance, the picture
  (`BuildImagePostJson` with an alert) — or alone after `kApprovalScreenWaitMs`. A plan is dropped when the session no
  longer waits, when a question or a plan alerted since, and when a question dialog is shown.
- **The raw Enter** (§15.9). The card's ↩️ runs `_enterKeyTeams`: the record's own verdict first
  (`Msg::DecideRemoteEnterKey`: a parked tab, an exited claude and a Codex session are answered at once), then the
  conversation hold's gate (a HELD file whose gate process lives: nothing is typed), then one press per 3 s per session
  on the monotonic clock (`Msg::RemoteEnterKeyTooSoon`), then `Msg::kPressEnterKeyAction` to the hosting window. The
  answer says what the key MET (`EnterKeyOutcomeHtml`: a prompt it submitted, a dialog's highlighted choice, an empty
  box); a press the window did not write is given back. The typed `/enter` keeps `Msg::kPressEnterAction` and its
  check.
- **Where the code differs from this section's first text** (§15.12 now says what the code does):
  - a typed number on a question of several picks ADDS the pick; only a tap takes one out;
  - a number with a digit right after its colon is words;
  - a preview question's typed words are its note, and one such question sends a note alone by ✅ on the question;
  - the hook is not written for a mirror (`teamsInbound: none`), which could answer nothing;
  - `/add-dir`'s menu is not shown in Teams (§8).
- **Found on the way, in the code this milestone read:**
  - The registry had one acceptor and one listener, and `Snapshot` listed every request: the Telegram bot would have
    released, for "no topic", a request that only the Teams connector could show.
  - The Telegram bot's stop released its open requests. With two connectors that is a wrong fact: the question is
    still open in the other one.
  - The approval notice was posted when the state changed. A question dialog raises the same state, so the notice
    would have been a second alert for one dialog; it is planned now, and the dialog takes its place.
  - The Telegram bot's words for a refused Enter name its own buttons; the Teams answers are this channel's own
    (`EnterKeyHeldHtml`, `EnterKeyRepeatedHtml`, `EnterKeyUnansweredHtml`).
- **The harness.** The peer arms a never-started service on a real `AskRegistry` and runs the new steps
  (`ArmQuestions`, `QuestionsStep`, `QuestionsStop`, `DialogsShown`, `ApprovalStep`, `ApprovalAlertsStep`,
  `ApprovalsPlanned`, `GiveApprovalScreen`, `EnterKey`); the test plays the ask worker (`Open`, `TakeReply`,
  `NoteWritten`). `tests_ask.cpp`: `TestAskConnectors`. `tests_teams.cpp`: `TestTeamsQuestions`.
  `tests_teams_service.cpp`: scenarios 33 to 37 (a tap, words and a stop; the answers step; two connectors; the
  transcript against the dialog; the approval notice and the raw Enter).
- **Not measured** (TEAMS.md §15.2): O14, the picture on the phone; O16, one post that carries a hosted picture AND
  the owner's @mention with high importance.
- **What the owner sees differently:** Claude's questions can be answered in the session's thread, by a number emoji
  or by words, while the PC's dialog and the Telegram card stay usable; the answer's line says where the answer was
  given; an approval notice shows the terminal's screen and says which emoji on the card answer it; and ↩️ on the card
  presses Enter whatever the screen shows.

**M14: a new session's three steps and their defaults, the legend's commands, Search picks by emoji (2026-12-24; not compiled, D-C11).**

- **The steps' rules are pure** (`TeamsModels.h` section 21, over `MessagingNewThreadWizard.h`, called, not copied):
  `WizardStep`; `WizardData` and its payload (`WizardPayload` writes a JSON object, "v": 2; `ParseWizardPayload` still
  reads the form before the steps — the words, the link and the folders joined by U+001F — as a folder step, and words
  that only look like a step's data are a prompt); the model step's choices and text (`WizardSettingsModelLabel`,
  `BuildWizardModelChoices`, `WizardModelStepHtml`); the window step's (`BuildWizardWindowChoices`,
  `WizardWindowChoiceOf`, `WizardWindowLine`, `WizardWindowStepHtml`); the typed replies (`ParseWizardModelReply`,
  `WizardPresetInMenu`, `MatchWizardWindowReply`); what a default does for a post (`ModelDefaultVerdict`,
  `WindowDefaultVerdict`); the opening reply (`WizardOpeningHtml`).
- **The defaults** (before the state in `TeamsModels.h`): `DefaultPeriod` and `kDefaultPeriods` (the owner's five),
  `ParseDefaultPeriod`, `NewSessionDefault`, `NewSessionDefaults`, `SetNewSessionDefault`, `StopNewSessionDefault`,
  `PruneNewSessionDefaults`, their JSON. `ChannelState` gained `newSessionDefaults` and `legendReadToMs`; both are in
  the head row, which changes for them only when the owner sets or ends a default, one ends, or a reply under the
  legend was handled.
- **The service** (`TeamsService.cpp`): `_startWizard` → `_wizardEnterFolder` → `_wizardEnterModel` →
  `_wizardEnterWindow` → `_wizardWindows` → `_launchFromWizard`; a pick goes `_wizardStep` → `_pickWizardFolder` /
  `_pickWizardModel` / `_pickWizardWindow` → `_wizardTook` (the watch ends, the read mark moves, a period makes the
  default). `_postWizardStep` posts a step and watches it from its answer on; `_keepWizardData` writes a waiting step's
  changed data into its watch; `_launchMenu` reads the launch menu; `_startBlockedWhy` asks the PC.
- **The launch menu's source** (`TeamsService::SetLaunchMenuSource`; `Msg::LaunchMenuSource`, the Telegram bot's own
  seam): `TerminalPage.AgentEngine.cpp` sets it once per process (`LaunchMenuEntries`, `ShouldOfferAddPresets`). `Apply`
  takes `launchModels` and `model` from the settings.
- **The windows' census runs on a worker thread** (`_wizardEnterWindow`): the hook blocks until every window answered
  from its UI thread. The worker holds the service weakly and names the run that asked (`_startedMs`): a run that
  stopped or changed meanwhile gets nothing (`_wizardWindows`). The harness sets `_censusOnCaller`.
- **The legend's commands**: `_leaseStep` hands back the first page it read (`firstPage`), and `_onChangedRoot` gives
  it to `_legendCommands` when this install works in the channel. No request is added.
- **Search picks by emoji**: `_onSearchEvent` makes the answer's key, ends the watch of the answer before it and
  watches the new answer from its post's answer on; `_watchedStep` hands every number emoji of such a watch to
  `_searchEmojiPick`; `_searchStep` reads the watched answer before the replies; `/clear` and a start forget the key.
- **The legend post** has two more rows (a step under your new post; a search answer) and one more line (the commands
  under it). Its text changes once, so an install that is updated edits its legend one time.
- **Where the code differs from this section's first text** (§15.12 and §9 now say what the code does):
  - "a new window" is not offered at the window step: `RemoteLaunchRequest` has no such target;
  - a model that is not listed is typed as `/model <id>` (a preset as `/model @name`); a bare word is not taken;
  - a period is acknowledged by 👌 on the owner's reply, with no post of its own;
  - kept as a default, the settings' model and the window step's first line are RULES, not that day's model or window;
  - "a folder that is gone" is not a refusal of the launch: a default folder that is gone ends its default, and a
    picked folder that is gone is said and the step stays;
  - `/status` under the legend is the connector's status line and the defaults (a session's `/status` is its thread's).
- **Found on the way:**
  - A period and the number emoji that follows it usually arrive with ONE poll. The step read its emoji first and
    applied the pick at once, so the default was never made. The pick is found, the replies are read, then the pick is
    applied; a reply written after the emoji is left for the next step.
  - A folder that failed its check left the typed path unmarked in the watch: after a restart it was read, and
    answered, a second time. The step's read mark is in the watch now (`WizardData::readToMs`, `_keepWizardData`).
  - The step's payload was three fields joined by a separator, and replaced a separator inside the prompt by a blank.
    It is a JSON object now, and the prompt is kept whole.
  - A default for the settings' model stored the label "Default (<the model of that day>)". The settings can change
    while the default runs, so the default's label is the rule, and a post names the model the settings name then.
  - The model step lists ten lines. A preset past them could not be picked at all (a preset's token is no model id):
    `/model @name` takes it from the launch menu.
- **The harness.** The peer gained `SetCensusOnCaller`, `SetLaunchSettings`, `SettleLaunchAnswers`, `SearchEvent` and
  `SearchRows`, and `ForgetRun` forgets the search answer's rows and key and the launches asked. `tests_teams.cpp`:
  `TestTeamsNewSessionSteps` (and `TestTeamsWizard`'s payload check, which pinned the replaced separator).
  `tests_teams_service.cpp`: scenarios 38 to 43, with a stand-in for the PC's windows (the census, the answered
  launch, the PC's refusal) and a scratch folder that exists: the three steps to a launch; the periods, the defaults
  and the post that is asked nothing; the defaults that end and the refusals; the typed model, the typed preset, a
  window's name and a restart in the middle; the legend's commands; the Search picks. ⚠ A typed reply in the Search
  thread is read only when it was written in this run by Graph's clock, and the stand-in's clock moves a second at
  every write: a test that types there sets the run's start an hour back (`SetStartedMs`).
- **Not built here** (§9.1 *Limits*): a way to pick differently for ONE post while a default runs (the owner ends the
  default first); a notice when a step's hour is over; the steps of a post whose pick was taken and whose next step
  was lost to a restart.
- **What the owner sees differently:** a new post asks its folder, then its model, then its window, each by a number
  emoji or by a typed reply; a reply of `1d`, `7d`, `14d`, `1m` or `3m` before a pick keeps that pick as the step's
  default, and with three defaults a new post opens its session with no tap; the "Opening…" reply names the model, the
  window and each default in use with its end; `/defaults`, `/status` and `/help` work as replies under the legend
  post; a PC that can start no session says why under the post; and a number emoji on the newest search answer opens
  that session.

**M15, part 1: a reply that waits in the queue (2026-12-24; not compiled, D-C11).**

- **The scheduler asks each connector about its own prompts** (`Scheduler.{h,cpp}`). `SetRemotePreSendCheck(sourcePrefix,
  check)` keeps one check per source prefix; the worker copies the table under its lock and shows a prompt to the check
  whose prefix its `remoteSource` starts with. The one-argument form is the Telegram bot's and installs under
  `Scheduler::kTelegramSourcePrefix`, so the bot's code is as it was. A connector that stops clears its own prefix only.
  The log line of a changed queue names the connector.
- **The rules are pure** (`TeamsModels.h`): `InboundMessage::editedMs` (Graph's `lastEditedDateTime`),
  `DecideWaitingReply` (kept, new words, refused, out of the queue), `ReplaceWaitingPromptText`, `TakeWaitingPrompt`,
  `MoveWaitingPromptFirst`, `QueueListHtml`, the answers, `kTeamsSourcePrefix`, `kPreSendCheckTimeoutMs`,
  `kPreSendCheckReuseMs`. New actions at the end of `Action` (`SendNow`, `MoveFirst`, and for part 2 `Start`,
  `RestartNow`, `StopRestart`), their emoji (`kEmojiSendNow` ⚡, `kEmojiMoveFirst` ⏫, `kEmojiStart` ▶️,
  `kEmojiRestartNow` 🔁, `kEmojiStopRestart` ✋), a message kind for a hold's notice (`MessageKind::Hold`, "hold"), and
  the legend's rows for all of them.
- **The service** (`TeamsService.cpp`): `_watchedStep` looks at a waiting reply before it reads its emoji — a deleted
  one goes to `_waitingReplyGone`, any other to `_waitingReplyLook` — and hands ⚡ and ⏫ to `_sendNowTeams` and
  `_moveFirstTeams` itself, because they end the watch only when the prompt left the queue (`_watchedAction` ends a
  watch first). `_preSendCheck` is installed under `teams:` at the start and cleared at the stop. `_queueTeams` answers
  `/queue`. `_readGet` takes a timeout.
- **Found on the way:**
  - The scheduler had ONE check, and the Telegram bot set and cleared it. A second connector that set its own would
    have taken the bot's check away, and its stop would have cleared the bot's.
  - `_watchedAction` ends a watch before it acts. For ⚡ under `teamsInbound: actions` that would have ended the watch
    of a prompt that stays in the queue, so ❌ could no longer reach it.
  - `/steer`'s path answers "closed" and "words are switched off" AFTER it was given the words. ⚡ asks both first,
    while the words are still in their prompt.
- **The harness.** The stand-in channel marks an edited message (`UserEdits`; an edit through the connector too), and
  the peer runs the check before a send (`PreSendCheck`). `tests_teams.cpp`: `TestTeamsWaitingReply`.
  `tests_teams_service.cpp`: scenario 44. The scheduler's table has no test of its own: its worker runs a real send.
- **Not measured** (TEAMS.md §15.2): O11 (an edit and a delete of a reply bring its root into the delta), O17 (the edit
  mark on a reply; the five new emoji as reactions).
- **What the owner sees differently:** a reply that still waits can be changed in Teams: an edit changes the prompt's
  words, deleting it takes the prompt out, ⚡ sends it now, ⏫ moves it first, and `/queue` shows what waits.

**M15, part 2: the conversation hold, the automatic restart, the note, `/retitle`, `/btw` (2026-12-24; not compiled, D-C11).**

- **The rules are pure** (`TeamsModels.h`, section 28): `HoldNoticeHtml`, `HoldWatchPayload` /
  `HoldGatePidFromPayload`, `HoldNoticed`, `PlanHoldNotices` (what to post, which watches to end, what to forget),
  `HoldStartAnswerHtml`; `CardRestartPlanKey`, `AutoRestartAnswerHtml`; `CardNoteShown`, `TextLinesHtml`, the note's
  texts; `/retitle`'s and `/btw`'s texts, `BtwAnswerHtml`, `BtwConfirmPayload` / `ParseBtwConfirmPayload`. `CardFacts`
  gained `note`, `restartPlanHtml` and `restartPlanKey`; `BuildCardHtml` writes the plan and the note under the title;
  `CardFactsHash` adds each only when the card has one, so a card with neither keeps its hash; `CardLegendLine` names
  🔁 and ✋ while a plan stands. The reading of `/btw` and of `/note`, the restart's line and words, and the titler's
  refusals are the Telegram bot's own functions, called, not copied.
- **The service** (`TeamsService.cpp`):
  - `_convHoldStep` (the tick, after the threads' pass), `_onHoldNoticePosted`, `_startHeldTeams`; the hold's emoji is
    handled in `_watchedStep` itself, because `_watchedAction` ends a watch before it acts and a start that could not
    be written must keep it.
  - `_autoRestartTeams` for the card's 🔁 and ✋ (`_cardAction`).
  - `_noteForCard`, `_notesStep` (the tick, before the threads' pass), `_noteTeams`; `_notesGen` in the settled key.
  - `_retitleTeams`, `_retitleAnswered` (the titler's worker thread).
  - `_btwTeams`, `_askBtwTeams`, `_pumpBtw`, `_runBtw` (a worker thread per question); the confirm's ✅ in
    `_watchedAction`.
  - `/btw` is read before `ParseRemoteCommand` in `_handleOwnerReply`; `/note` and `/retitle` are two more names in its
    command list.
  - Two seams, set by the constructor and replaced by the harness: `_retitleAsk` (`RequestAiRetitle`) and
    `SideQuestionSeams` (`AskSideQuestion`, the btw thread's load, save and clear, and which conversation a question
    forks). The session store's folder is the service's own profile's (`_sessionStoreDir`).
- **The gate's words** (`ClaudeSpawn.cpp`, the hold's PowerShell): a start by its GO file is `remote` in hooks.log and
  "asked from Telegram or Teams" in the tab. The script was parsed with PowerShell 7.6 and Windows PowerShell 5.1 (no
  error), and the line that makes the tab's words was evaluated for each reason. `tools/conversation-hold-probe` follows
  (its `go` scenario expects the new words); it was not run on this PC (it needs `pywinpty`).
- **Found on the way:**
  - `/clear btw`, typed in a thread, was a Claude Code command to the rules: it would have been queued, and Claude Code
    would have cleared the session. `/btw` is read first.
  - The gate said "asked from Telegram" for every start by a GO file. A start from Teams would have said so in the tab.
  - The hold's watch has no end of its own, so an emoji set hours ago (the PC slept, the reading sign-in was lost)
    would have started a tab at the moment it was read. The age rule of §15.9 now covers it.
  - After ▶️ the gate's HELD file stays for a moment (the gate reads the GO file every quarter second). The tick's look
    in between would have posted a second notice right after "Starting its tab anyway". The gate that was started is
    remembered as told.
  - The card's settled key (§15.11) did not know the note. A note written by `/note` on the poll thread, between the
    tick's build of a card and its settled mark, would have stayed off the card until the session changed. The shown
    notes' generation is part of the key.
  - A note is the owner's own words on the card. One that held the first prompt's lead would have been read as the
    card's first prompt by a run whose store was lost. Under a note the first prompt is taken only from its own line.
  - The raw Enter's refusal at a waiting gate said "Start the tab at the PC". It points to the notice's ▶️ now.
- **The harness.** The peer runs the two looks by hand (`ConvHoldStep`, `NotesStep`) and replaces the two seams
  (`SetRetitler`, `SetSideQuestion`, which also makes a question run on the caller's thread). The rig takes a profile
  folder, so the hold's files and the session store are a scratch folder's. `tests_teams.cpp`:
  `TestTeamsHoldRestartNoteBtw`. `tests_teams_service.cpp`: scenarios 45 to 49 (the hold with a live gate that is the
  test's own process and a dead one; the plan and its two emoji with a stand-in window; the note, also on the tick's
  settled-card path; the titler's stand-in; the side question's stand-ins).
- **Not measured** (TEAMS.md §15.2): O18 (a real hold, a real planned restart, a real side question, a real retitle).
- **What the owner sees differently:** a tab that waits because another claude runs its conversation says so in its
  thread, and ▶️ on that notice starts it. A session whose turn died on an API error shows on its card when it restarts
  by itself; 🔁 restarts it now, ✋ stops that. The card shows the session's note, and `/note` reads and writes it.
  `/retitle` asks AI for a new title. `/btw <question>` asks a side question while the session works.

**M16: the cog's last controls, the channel list, Take over's offer, the PC's notification, this document as built (2026-12-24; not compiled, D-C11).**

- **The rules are pure** (`TeamsModels.h`, section 29): the two list requests (`JoinedTeamsPath`, `TeamChannelsPath`),
  their readers (`ParseJoinedTeams`, `ParseTeamChannels`), the list's order (`SortChannelChoices`), a channel's line
  (`ChannelChoiceLabel`), the line under the list (`ChannelListSummary`), when Take over is offered
  (`TakeOverIsOffered`), and the notification's two texts. `ChannelState` gained `toldReadLostAtPc`.
- **The service** (`TeamsService`): three public calls — `ListChannels` (it blocks: a worker thread's call),
  `TakeOverOffered`, `SetPcNotifier` — and one step of the tick, `_pcNoticeStep`, right after `_capabilityStep`, which
  keeps the loss's clock. `Apply` reads the app's switch for notifications.
- **The app layer:** the cog's TEAMS section (`AgentManagerContent.Settings.cpp`) gained Find my channels with its
  list and its line, the check box of `teamsSoleMemberConfirmed`, the switch of `teamsAllowSharedChannel`, the list of
  `teamsInbound`, and Take over (§10). The cog's header holds no type of the connector: the list comes back to the UI
  thread as plain strings. `TerminalPage.AgentEngine.cpp` sets the PC's notifier once per process
  (`_ShowAgentmasterPlainToast`: it runs on the connector's tick thread, so it enters the multithreaded apartment for
  the call and leaves it again).
- **Found on the way:**
  - The channel's notice of a lost reader needs a legend and a token that still posts. With neither — a channel whose
    legend was not posted yet, or an install whose only token was the lost one — the loss was told nowhere but in the
    cog's status line. The PC's notification has a mark of its own and needs neither.
  - A Take over button that is always enabled would post a lease at an install that holds the channel already, or
    start nothing at a stopped one and leave the wish for the next start. `_start` drops such a wish; the button is
    enabled only while there is something to take.
  - The list must work before a channel is set, when the connector does not run and has no client: `ListChannels`
    makes one for the call.
  - The Azure CLI's state words are those of its LAST run. A list that stopped at "run az login" right after the owner
    ran it would say so for a minute. The list waits a few seconds for the new run's answer before it reports a failure.
- **The harness.** The stand-in channel got the owner's teams and their channels (`AddTeam`, `AddTeamChannel`,
  `SetTeamsStatus`, `SetTeamChannelsStatus`); the peer's tick runs the new step, and `SetPcNotifications` sets the
  app's switch. `tests_teams.cpp`: `TestTeamsChannelListAndPcNotice`, and the state's new mark in the round trip.
  `tests_teams_service.cpp`: scenarios 50 (the channel list: no team, two teams in the list's order, a refused team,
  more teams than the list asks for, a refused list, a sign-in with no permission) and 51 (the PC's notification:
  after the grace, once per loss, again for a new loss, not with the app's notifications off, also with nothing that
  posts).
- **Not checked by the harness:** the cog's controls and the Windows notification are app-layer code (WinRT), which no
  harness reaches: they are the owner's eyes' to check (TEAMS.md §15.2, O19).
- **This document:** §0 to §12 now describe the connector as built — the state store (§5), the poll and what a changed
  thread does (§7.1, §7.2), the age rule (§7.4), a reply (§7.5), the emoji's age (§8), which posts open a session
  (§9.1), the settings and the cog (§10), the files (§11), the threads (§12) — and name §15's rules where they apply.
- **What the owner sees differently:** the two ids are picked from a list. The connector is started by a check box,
  not by a line in `settings.json`. What Teams may do, and a channel that is not private, are set in the cog. Take
  over is a button that is live only when another install holds the channel. When the sign-in that reads the channel
  is lost, Windows shows one notification at the PC.
