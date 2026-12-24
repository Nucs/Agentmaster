# Settings

Every setting is a field of `AppSettings` (`AgentMaster/SessionModels.h`), stored inside the engine's
`{version, settings:{…}}` envelope in `<profile>\settings.json`. Every default reproduces the behavior
the app has without the setting, so a missing file or field changes nothing. The settings are loaded at
engine init (`SetSettings`) and saved by `SetSettingsHandler`.

The ⚙ on the Agent Manager toolbar opens the editor: an in-content modal overlay over the page (a
dimmed `Grid` over `_root`; a `ContentDialog`'s text boxes get no keys under XAML Islands). While it is
open, the hovered control's tooltip renders in a fixed panel left of the card (`AgentLocalTooltip`).
The side panel's `⋯` ▸ **Settings**, the tab row's `▾` and the `+` launcher's footer ("Agentmaster settings") open the same
editor IN PLACE instead (`_OpenAgentmasterSettingsInPlace`; the `▾` and the footer since 2026-11-26): over the tab on
screen, the one overlay moving into the window's content area for that stay and back to the page afterwards
(`ShowSettingsOverlayIn`; SIDE_PANEL.md §2i *Settings over the tab*), or the page's own on the Agent Manager page. Tab and
Shift+Tab cycle inside the card.

## The cog's tabs

| Tab | What it holds (the tab's own description) |
|---|---|
| Sessions | How new Claude sessions launch: permissions, model, environment variables, the Launch box's directory history. |
| Presets | Named ways to start a Claude session on another provider, its models, limits and arguments ([HARNESSES.md](HARNESSES.md)). |
| Prompt Queue Runner | The runner defaults stamped onto every new session, and how a sent prompt treats a draft already in the input box. |
| Behavior | Close confirms, cleaning up orphaned sessions, reopening several windows at start, the Waiting-for-you "unread" timeout, GPU or CPU rendering. |
| Commands | The /handover family ([COMMANDS.md](COMMANDS.md) §6). A **Reset** restores this tab's shipped defaults (form only: Save commits, Cancel discards). |
| Notifications | Which state changes notify, the focused-tab skip, the sound. |
| Messaging | The Telegram bot ([MESSAGING.md](MESSAGING.md) §21). |
| Tabs & Overlay | Close affordances, tab size, the rename key and title naming, the favorite marker, tab colors, the status-flash color, overlay opacity, the collapsed side panel's card. |
| Claude | Which native `claude.exe`, how long Claude keeps session history, the mods Agentmaster loads into its Claude tabs, which tools count as questions. |
| About | Version and build, updates, the active profile folder, Debug Mode, uninstall. |

- GLOBAL settings apply live in every window on Save through the settings broadcast; per-window state
  lives in the window's lens (`windows/<id>.json`), not here.
- Settings written outside the cog (below) use a freshest-disk read-modify-write of their own key, and
  both cog-Save paths preserve them from disk.

## Launching Claude sessions

- `skipPermissions` (true): the spawn's `--dangerously-skip-permissions`. Off drops the flag and pins
  `permissions.defaultMode:"default"` in the hooks-settings file.
- `shimSkipPermissions` (true): a `claude` typed in a tab starts with `--dangerously-skip-permissions` too.
  Off: it starts in Claude Code's own permission mode. Apart from `skipPermissions`, which is about the
  sessions Agentmaster starts. Applied on Save, to the next claude typed (HOOKS.md *The claude shim*).
- `powerShell7Path` (empty): the `pwsh.exe` sessions run in, for a PC where nothing may be installed
  (Claude tab, POWERSHELL 7: the status line, the path with Browse…, and Install PowerShell 7… while there is
  none). Empty = found by itself; a path that names no PowerShell 7 is passed over. Applied on Save, to
  sessions started from then on ([POWERSHELL7.md](POWERSHELL7.md)).
- `powerShell7AskAtStart` (true): a start of Agentmaster without PowerShell 7 asks to install it. The
  question's own "Not now" turns it off; both cog-Save paths keep the value from disk.
- `trustWorkspaceOnLaunch` (true): before a launch, seed `~/.claude.json`
  `projects.<git-root-or-dir>.hasTrustDialogAccepted = true` so claude's workspace-trust modal never
  parks a tab (`EnsureClaudeWorkspaceTrusted`, called from the three launch seams through
  `PrepareManagedClaudeWorkspace`, ⚠ never from a spec builder: `BuildClaudeSpawn` /
  `BuildClaudeRestartSpec` stay pure). The write is a surgical splice (`SpliceWorkspaceTrust`): only when
  the flag is missing or false, never on a config it cannot parse, re-validated, atomic, and under
  claude's own lock (`~/.claude.json.lock`, skipped while claude holds it). Logged `[trust]`. Off never
  touches `~/.claude.json`. HOOKS.md *Workspace trust*.
- `model` (empty): the default model (`/model <v>`).
- `launchModels` (`Fable | fable` · `Opus | opus` · `Sonnet | sonnet`): `Display name | model-id` lines;
  the ids are Claude Code's latest-model aliases. Every Open New Session Here and Fork session menu is a
  submenu: **Default** (the `model` setting), **`Specify…`**, one item per model (`--model <id>` for that
  one launch; a fork's pick rides its command line), then the presets. Resume follows `model`. A stored
  list equal to a retired shipped default is upgraded on load (`LaunchModelsAreSupersededDefault`); an
  edited or empty list stays. The editor is live-lexed (`LexLaunchModelsText`: border color + a status
  line; at most 32 models, `kMaxLaunchModels`). A Codex row keeps the plain items.
- **The "Specify a model" prompt** (`AgentBuildSpecifyModelCard`, `AgentModelPrompt.h`; hosted by
  `AgentManagerContent::_PromptForModel` and `TerminalPage::_PromptForModel`, which also serves the tab
  menu): an editable ComboBox listing the configured models, then the model list `model-list.json`
  (every id specified here, newest first, cap 100; `RememberSpecifiedModel`; merged by
  `MergeModelIdGroups`), pre-filled with the last committed id (the file's `last` key,
  `LoadLastSpecifiedModel`, the same in every window). Links to Anthropic's model overview and the Codex
  `models.json`. **Fetch list** replaces the list with Anthropic's `/v1/models` (it needs
  `ANTHROPIC_API_KEY` or `ANTHROPIC_AUTH_TOKEN`; a subscription login gets 401) and the Codex catalog,
  Anthropic's ids first (`ModelCatalog.h`, `HttpsGet`); `last` survives a Fetch. Enter and Esc act on the
  key-up; Cancel, Esc and a backdrop click launch nothing; a blank commit is refused. ⚠ The ComboBox
  autocompletes its text on focus to the first id that starts with it, so the pre-filled id is listed
  ahead of longer ids (`PlaceSeedAheadOfLongerIds`).
- `modelFamilies`: the model families the `model` adornment shortens names by (`ShortModelName`); it
  replaces the built-in list; blank or garbage falls back to the built-ins.
- `includeCoAuthoredBy` (true).
- **Environment variables** ([ENV_VARS.md](ENV_VARS.md)): a Global / Per-directory editor (one
  `NAME=VALUE` per line, live-lexed by `LexEnvText`). The global set is `env`; per-folder overrides live
  in `<profile>\dir-env.json` (keyed by `NormDirKey`). They merge at spawn, the folder winning
  (`ResolveSessionEnv`), for Claude and Codex alike; `CCMGR_*` names are dropped. `envDefaultsVersion`
  records which shipped defaults were seeded into `env` once (v1: `CLAUDE_CODE_MAX_RETRIES=50000`; v2:
  `CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1`, so an added folder's `CLAUDE.md` is read); a user's edit or
  deletion sticks.
- `defaultLaunchDir` (empty = `%USERPROFILE%`): seeds the Launch box.
- `recentDirsLimit` (10): the folder picker's RECENT rows.
- `carryDraftOnFork` (true): a fork carries the source's unsent draft into its own box (PENDING_INPUT.md
  §11).
- `resumeApiErrorTurns` (true): append the one-line rewind so a resumed session continues a turn that an
  API error ended (HOOKS.md *API-error turns*).
- `autoRestartOnConnectionLost` (true; the cog's "Restart a session by itself after a cut-off response, a temporary API
  failure or a failed sign-in"): a session whose turn dies on a response Claude Code cut off — "API Error: Connection lost
  mid-response", "The response stopped arriving", every other "… The response above may be incomplete." and the "… before a
  response was produced. Try again." ones (the key keeps the first error's name) — is restarted by the window that hosts its
  tab as "Restart uninterrupted", with no question and no tab switch. The same switch covers every TEMPORARY API failure that
  outlived Claude Code's own retries — "… This is a server-side issue, usually temporary …" (any 5xx), "Repeated 529
  Overloaded errors", "Server is temporarily limiting requests (not your usage limit)", "Connection error.", "Request timed
  out", … — matched by phrases and HTTP status. One series per stretch of trouble (2026-11-25): a cut-off response's first
  restart at once, then 30 s, 1, 2, 4, 8, then every 10 minutes (up to 10 % shorter per session), for 6 hours; the first
  session the API answers again wakes the others, 10 s apart. And (2026-11-26) every FAILED SIGN-IN — "Not logged in · Please
  run /login", "Please run /login · API Error: 401 …", "Login expired", "OAuth token revoked", "… another Claude Code process
  is refreshing it …" — restarted only once the Claude login every claude.exe shares changed (the write time of
  `<claude config>\.credentials.json`, never its contents): written around the error or after it, or after the last
  restart; else it waits for a sign-in; a sign-in after the error wakes it at once (10 s apart); its tries are paced 30 s, 1,
  2, 4, 8, 16, then 30 minutes, for 6 hours. Never twice for one error row; an unsent draft is carried across and typed back
  (only the user typing right now holds it, at most 30 s); it waits while a delivery owns the box; background work claude still
  runs (a background shell, an agent) goes to a Sonnet 5.5 judge first: only work that can just be restarted (a dev server, a
  watcher) is restarted, anything else is continued IN PLACE ("Continue" through the session link; nothing ends) or, with no
  link, waited for (HOOKS.md *Background work at the error*); the tab badge and the Telegram card show the plan with Restart now / Stop; one toast only if it gives up;
  a healed series' Prompt Queue Runner gets back the mode stop-on-error took. An error that needs the user (a limit, credits,
  billing, an API key, any other sign-in or credentials text, /model, a refusal, a prompt too long, a certificate) or an
  unknown wording is never restarted. Needs `resumeApiErrorTurns`. Read live from each window's settings copy (HOOKS.md
  *Connection lost mid-response — the automatic restart*, *A failed sign-in*).
- `wakeAfterStoppedBackgroundWork` (true; the cog's "Wake a session whose background work a restart stopped"): after a
  start Agentmaster makes on a session's OWN conversation — a reopened window's tab, a resume, Restart session, a deactivated
  tab entered again; never a fork — when Claude Code reports background work the restart stopped ("Background shell command
  didn't finish before the previous session ended", which wakes nothing) that the session's LAST turn started, and the
  resumed Claude goes on with nothing, the window sends it "Resume" through the agentmaster-link mod once the session rests,
  with what stopped handed to the model as a system-reminder. A restart answered "Restart interrupted" keeps the work stopped.
  Needs the agentmaster-link mod (Claude Code 2.1.322+, bundled mods on). Read live from each window's settings copy at the
  arm and again at the send; `[bg-wake]` in hooks.log (HOOKS.md *Background work a restart stopped — the wake*).
- **Hidden sessions:** Reset hidden sessions clears `hiddenSessionIds` (the Sessions page's Hide from
  list).

## The session database

- `sessionDbMode` (Off / Shadow / On), `sessionDbRefreshSeconds` (5, 1–60), `sessionDbThreads` (4),
  `sessionDbMemoryMb` (1024): the SESSION DATABASE section ([SESSIONS_DB.md](SESSIONS_DB.md)). Shadow
  builds the database and runs the Sessions page's content search on it beside the regular search,
  logging `[sessdb-diff]`; On makes the page use it and gives the AI search its tools from the next app
  start.

## The AI search

- `sessionsAiParkMinutes` (120; 1–1440, a blank or 0 reads 120 — `ClampSessionsAiParkMinutes`): the AI SEARCH section of
  the Sessions tab. How long the AI search's idle claude.exe (~400 MB of commit) lives after its last use, on both surfaces:
  the Sessions page's AI toggle (the last page that shows the search left it, [SESSIONS.md](SESSIONS.md) §9.6) and the side
  panel's (its request ended, its box lost focus, its AI view closed, [SIDE_PANEL.md](SIDE_PANEL.md) §2h). A park ends only
  the process; the next request continues from a digest of the conversation. Read by the next park armed (one already armed
  keeps its time).

## Prompt Queue Runner and delivery

- Stamped onto every new session: `defaultAutorunnerMode` (`Full` = Auto), `maxAutoSends` (100),
  `stopOnError` (true), `pauseOnHumanInput` (true; ⚠ it has no feeder, so it never pauses anything).
- The four switches every send path reads (DELIVERY.md, PENDING_INPUT.md):
  - `preserveDraftOnSend` (true): the draft swap — an unsent draft is taken out of the box around a
    send and put back (§9).
  - `draftSwapUseCtrlS` (true): the swap stashes with Claude's Ctrl+S (a whole-box toggle) instead of
    the Ctrl+U kill ring.
  - `verifySendBeforeSubmit` (true): verified placement — the box is read back before the submitting CR,
    and a foreign read-back refuses the CR even with the swap off; off restores the one-write paste + CR.
  - `restoreDraftOnResume` (true): a reopened session's remembered draft is typed back into its new box
    (fill, never send; verified, §10).

## Behavior and session state

- `confirmBeforeKill` (true): the Close confirm ("Confirm before closing").
- `reapOrphanedSessions` (true): the Fleet Observer ends a session of ours whose ConPTY host died without
  its graceful shutdown (OBSERVER.md §13a); off = recognized as an orphan, left running.
- `lowRamParkBelowMb` (0 = never; 256–262144): while the PC's free RAM is under this many MB, park (Deactivate) the
  session tab quiet the longest, one per minute across all windows (AGENT_MANAGER.md *The low-RAM park*). Behavior ▸
  MEMORY.
- `lowRamParkIdleHours` (24; 1–720): only a session idle and untouched this long (since it became idle, or since its
  last visit or prompt, whichever is later) may be parked for low RAM. Behavior ▸ MEMORY.
- `idleParkAlways` (false): park such a session whatever the free RAM — the same rules, quiet time and pacing, without
  the RAM line (AGENT_MANAGER.md *The low-RAM park*, "Always"). Behavior ▸ MEMORY, the section's first switch.
- `uiStallAutoRestart` (true): when every window's UI lane is dead for 3+ minutes while the Win32 pump is
  provably alive and repeated rescues failed, the app restarts itself (the workspace persists); off = the
  watchdog only detects, logs and attempts rescues.
- `reopenWindowsAtStart` (`ask`; STARTUP ▸ "When several windows were open at the last exit"): Ask every time (the
  question "Reopen your N previous Agentmaster windows?") · Reopen them all (`reopen`, no question) · Start with a single
  window (`oneWindow`: the question's No, no question; the others wait behind Reopen Windows (N)). A lone window always
  reopens. The question's "Remember my choice" writes the same key, from the app exe before the engine starts
  (`ReopenWindowsPrompt.h`), so the cog shows a remembered answer and undoes it. Read at start only; an unknown word reads
  `ask`. [PERSISTENCE.md](PERSISTENCE.md) §18.
- `waitingForYouTimeoutMinutes` (4320 = 3 days; a 1 min – 7 d slider, a free-text box such as `12h5m`
  that may exceed 7 d, and "Never"): a WaitingForInput session demotes to Idle only once the timeout
  elapsed **and** its tab was visited since the last turn (`ShouldDecayWaitingToIdle`); an unread or
  Mark-Unread session keeps waiting.
- `serverCacheMinutes` (5): Claude's server-side prompt-cache lifetime, for the board's ⚡ glyph and the
  tab's spark crown. Both read `ServerCacheStillWarm`: the session is at rest (never Running) and real
  API-turn evidence of this conversation is younger than the lifetime — the transcript's parent-line API
  activity (`convApiActivityUnixMs`) and the hook stamp `lastTurnUnixMs` (`IsApiTurnEvidence`: never
  `SessionStart` / `SessionEnd`, a synthesized quiescent Stop, `SubagentStop` or the external-work
  synth). Claude only.
- **Rendering** ([RENDERING.md](RENDERING.md)):
  - `softwareRendering` (false): every terminal of every window draws on WARP (the CPU), so no per-tab
    GPU device exists. Applied live by `_ApplySoftwareRenderingSetting` →
    `TermControl::SetSoftwareRenderingOverride` + `ReapplySoftwareRendering()` on every pane (the other
    windows through the broadcast; new terminals read it in `ControlCore::Initialize`); OR'ed with
    Terminal's `rendering.software`. A frame costs ~1–6 ms of CPU; each shown terminal ~19 MB. Logged
    `[render]`.
  - `pauseHiddenTerminals` (true): a terminal out of its window's visual tree, or in a minimized window,
    draws no frames and repaints once when shown.
  - `releaseHiddenTerminalDevices` (true) after `releaseHiddenTerminalDevicesAfterSeconds` (60; 0 = at
    once; blank = 60): a hidden terminal releases its device, swap chain and glyph cache, rebuilt on
    return (~0.1 s blank). Applied live by `_ApplyHiddenRenderingSetting` →
    `TermControl::ConfigureHiddenRenderingPolicy` + `ReapplyHiddenRenderingPolicy`. Logged
    `[render] hidden tabs …`.

## Commands ([COMMANDS.md](COMMANDS.md) §6)

- Per command (`commandHandover*`, `commandHandoverHere*`, `commandHandoverStandby*`): `…Name`
  (`handover` / `handover-here` / `handover-standby`; normalized, never colliding,
  `ResolveCommandNameTriple`) and `…Enabled` (true) — applied at the next start; `…SuccessorModel`
  (empty = Default; a list of Default + the launch models, an unlisted id shown `(custom) <id>`; a
  leading `[model]` or `[title]` in the typed command overrides it for one handover).
- Family-wide, applied at the next handover: `commandHandoverTitleFindRegex` /
  `commandHandoverTitleReplace` (rewrite the successor title from the origin's; seeded with the rule that
  reproduces `<origin> (handover)` and its numbering), `commandHandoverWritePath` (where briefings are
  written: the session scratchpad by default, or `./`, `./docs`, `./handovers`, any folder; re-rendered
  into the live definition files on Save), `commandHandoverDeleteFileAfterLaunch` (false; forced off while
  the location is the scratchpad, `CommandHandoverDeleteEffective`) with
  `commandHandoverDeleteDeadlineMinutes` (1440; 0..30 days; 0 = only if the successor already started;
  blank = 1440).
- `commandHandoverFileMatchRegex` (`HANDOVER\-`; blank or invalid = the built-in "name contains handover"
  hint) — applied at the next start.
- Engine-owned markers (never a preference): `command*MaterializedName`.
- The tab states each definition file (up to date / managed / edited by you — left alone / not
  installed) and offers **Reinstall definition files…** (confirmed). Every pattern goes through
  `RegexUtil.h`; a live status line flags an invalid one.

## Notifications ([NOTIFICATIONS.md](NOTIFICATIONS.md))

- `notificationsEnabled` (true) and `notifyOnWaiting` / `notifyOnNeedsApproval` / `notifyOnIdle` /
  `notifyOnDone` / `notifyOnError` (true each): a Windows toast when a managed session leaves Running for
  that state. `notifySuppressFocused` (true): no toast for the focused tab of the active window.
  `notifySound` (true; off adds `<audio silent>`). The per-state boxes grey out while the master is off.
- `taskbarUnreadBadge` (true): the taskbar button's unread count (§8).
- `taskbarUnreadThumbnailFrame` (true): the flash-colored frame on a window's taskbar / Alt+Tab preview
  while it holds an unread tab (§9).
- `notificationStyle` ("card"): STYLE ▸ Notification style (§11). `card` = Agentmaster's own card pops up on the main
  screen, the Windows notification goes silently into the notification center; `windows` = Windows' own notification
  with the animated status icon beside the title; `original` (2026-11-28) = Windows' own notification as before the
  card, no picture (the AI summary switch still applies; removed once read like the others). Anything but `windows` or
  `original` reads as `card`. Greyed with the master.
- `notifySummary` (true) and `notifySummaryModel` ("claude-haiku-5-5"): STYLE ▸ the AI summary on each notification
  (one hidden `claude -p` per notification; the notification waits for it at most 20 s) and its model (Haiku 5.5,
  Sonnet 5.5, or a hand-written id kept as is; "" / "off" = Haiku) (§11.4).

## Messaging ([MESSAGING.md](MESSAGING.md) §21)

- `messagingEnabled` (false) runs the Telegram bot; the token lives in Windows Credential Manager
  (`Agentmaster:messaging:telegram:<profile leaf>`), never in a file; `messagingTelegramOwnerId` is the
  user's id.
- `messagingIdleGraceMinutes` (10): an idle, unpinned session's topic is deleted after this.
- `messagingSearchThinking` (`high`): the Search topic agent's thinking level, `low` to `max`. No `off`: every request at
  off fails on Claude Code 2.1.310, so the cog does not list it, and a stored `off` runs as `low` (SESSIONS.md 9.1).
- `messagingVerbose` (false): new topics show the whole session (true) or the conversation only; a topic
  overrides it (`/verbose`).
- `messagingRichMessages` (true): Claude's Markdown goes as Telegram rich messages.
- `messagingAllScreenLevel` (`full`): 📜 All Screen's default transcript level (`minimal` / `compact` / `default` / `full` /
  `max`): what a bare `/allscreen` draws and the level the card's level picker marks with ⭐; an empty or unknown word reads
  as `full`. Applied live (MESSAGING.md §21.39).
- `messagingCardScreenshots` (true): every session's sticky card can carry a screenshot of its terminal, taken when its 🖼️
  (Main, beside ⚙️ Session) is tapped and, by itself, 3 s after a turn ends, errs or asks for approval (one such read per 10 s
  across the chat; a ring for an approval or an error waits up to 6 s for its picture) — a changed screen uploaded with the card's
  next edit or re-post, an unchanged one reused by `file_id` — and kept, carried by every later post and edit by `file_id`, until
  the next one; off = text-only cards and no 🖼️. Needs rich messages. Costs one upload (~0.1–0.6 MB) per new picture of a changed
  screen. Applied live; a flip adds or drops 🖼️ on every card one card at a time (the slow upgrade's slot). MESSAGING.md §21.42,
  §21.49, §21.55.
- File links: `messagingFileLinksMode` (`off` / home network / through the hosted address),
  `messagingFileLinkStation`, `messagingFileLinkPort`, `messagingFileLinkLanBase`,
  `messagingFileLinkHostedBase` (the user's own public address; empty = `https://example.com`, a placeholder that reaches
  nothing, and the cog's preview says so), `messagingFileLinksExclude` (folders never linked; secret-looking files never
  are). The section's **Copy AI Impl Instructions** button copies the brief that has an AI agent set the hosted address up
  (MESSAGING.md §21.32.5); it changes no setting.
- Voice notes (MESSAGING.md §21.43, [VOICE.md](VOICE.md) §9): `messagingVoiceEnabled` (true: a voice note in a session's
  topic is transcribed and read like the text it says), `voiceEngine` (`worker` — a local voice worker process — or `openai`
  — an OpenAI-compatible endpoint, which receives the audio — or `off`), `voiceWorkerCommand` (empty = the bundled worker
  when the install carries one), `voiceEndpoint` / `voiceModel` (empty = OpenAI's URL / `whisper-1`; the key in Credential
  Manager, `Agentmaster:voice:api-key:<profile leaf>`), `voiceLanguage` (`en`; empty = the engine detects it),
  `voiceUseSessionContext` (true: the folder's name and CLAUDE.md join the vocabulary), `voiceDictionary` (the owner's
  dictionary: `Word` or `spoken, forms => Word` per line), `voiceWorkerIdleMinutes` (10, 0–1440), `voiceEchoTranscript`
  (true: the transcript is posted under the note first), `voiceCorrectionModel` (`claude-sonnet-5-5`: one hidden `claude -p`
  per note corrects what the engines misheard, with the glossary and every engine's hearing, VOICE.md §5.5; the cog's AI
  correction offers `claude-haiku-5-5` and `off`; another model id is passed to `--model` as is; each note is one model call
  on the PC's Claude Code login, and its text reaches Anthropic). Applied at the next note.

## Teams ([TEAMS_CHANNEL.md](TEAMS_CHANNEL.md) §10)

The bot-less Teams connector's settings, in the cog's **Messaging** tab, section **TEAMS CHANNEL (NO BOT)** (under the
Telegram bot's sections), saved and applied by the cog's Save like the bot's. The section also has **Find my channels**
(it lists the owner's teams and channels with their kinds, read on a worker thread; a pick writes the two ids into
their boxes), **Sign in**, **Sign out** and **Take over** (they act on the RUNNING connector at once: Save first; Take
over is enabled only while another install holds the channel), and the connector's status line (the sign-in code to
enter shows there; it is read again 2.5 s and 8 s after Sign in and after Take over).

- `teamsEnabled` (false): the master switch; nothing connects, posts or reads while it is off.
- `teamsTeamId`, `teamsChannelId` (""): the channel Agentmaster writes into — a private channel whose only member is the
  owner, since every post reads as the owner's own words. The ids are trimmed, and a channel id copied from a channel's
  link (`19%3a…%40thread.tacv2`) is decoded; with either empty the service does not start. **Find my channels** fills
  both from a list: it reads `GET /me/joinedTeams` and each team's channels with the sign-ins the SAVED settings name
  (the Azure CLI's does it), at most 60 teams, the private channels first; it posts nothing and reads no message.
- `teamsClientId` ("") and `teamsTenantId` (`organizations`): an app the tenant already allows, for the device-code
  sign-in (its token reads, reacts, posts and uploads). Empty = no app: the Azure CLI alone posts and edits, with no
  inbound. The sign-in code shows in the status line and in hooks.log (`[teams] sign in: open … and enter …`); each Apply
  (a start, a Save) offers a new one while the app needs it. The refresh token is in Windows Credential Manager
  (`Agentmaster:messaging:teams:<profile leaf>`, `#2`… for the parts past 2,560 bytes), never in a file.
- `teamsUseAzureCli` (true): the Azure CLI's token is used too — the only one that can EDIT a post (cards, the legend).
- `teamsVerbose` (false): remarks and tool lines are mirrored too, in one narrative post per stop.
- `teamsForeignMarkers` (the robot emoji): space-separated prefixes of OTHER tools' posts in the same channel; a new post
  that starts with one never opens a session.
- `teamsSoleMemberConfirmed` (false): the owner's word that they are the channel's only member. Without it the connector
  does not start, and the status line says so. The cog's check box "I am the only member of this channel".
- `teamsAllowSharedChannel` (false): lets the connector work in a channel that is not private (a standard or a shared
  one). Without it such a channel is refused before anything is read or posted. The cog's switch "Allow a channel
  that is not private".
- `teamsInbound` (`all`): how much the owner's Teams account may do on the PC. `actions` = emoji actions only: no words
  written in Teams reach the PC (a reply and a request in the Search thread are answered with one line, a new post opens
  no session; a question of Claude's is still answered by its number emoji, and a typed answer is not taken). `none` =
  a mirror with alerts: the channel is not read. An unknown word reads as `all`. The cog's list "What Teams may do on
  this PC" (prompts, commands and emoji · emoji only · nothing).
- **Claude's questions** (TEAMS_CHANNEL.md §15.12): with `teamsEnabled` on and `teamsInbound` other than `none`, the
  question hook is written into the hooks settings, as `messagingEnabled` writes it for the Telegram bot
  (INTERACTIVE_TOOLS.md §10.7). It reaches the claudes that START afterwards: a session that runs already shows its
  questions in the thread to be answered at the PC, until it is restarted.
- **A new session from a new post** (TEAMS_CHANNEL.md §9.1, §15.12) reads two settings of the Sessions tab: `model`
  (the model step's first line, "Default (<model>)") and `launchModels` (the launch menu's models; the presets come
  from the Presets tab). The steps' DEFAULTS are no setting: the owner makes one in the channel (a reply of `1d`,
  `7d`, `14d`, `1m` or `3m` before a pick) and ends it there (`/defaults stop …` under the legend post); they are
  kept in the connector's state store with their ends.
- A session gets a thread by Telegram's rule, with Telegram's `messagingIdleGraceMinutes` (one setting for both).
- Another channel, app, tenant or Azure CLI switch, the shared-channel switch, and `teamsInbound` to or from `none`
  restart the service; `teamsVerbose`, `teamsForeignMarkers` and a change between `all` and `actions` apply while it runs.
- **A lost reader at the PC** (TEAMS_CHANNEL.md §15.10): when the sign-in that reads the channel is lost, one Windows
  notification says so, once per loss. It follows `notificationsEnabled` (the Notifications tab's master switch):
  off, nothing is shown, and the loss is told when the switch is on again while the reader is still lost.

## Tabs & Overlay

- **The strip:** `showTabCloseButton` (true), `closeTabOnMiddleClick` (true), `showTabIcon` (false: tab
  icons hidden, `IconStyle::Hidden`), the tab size (`tabWidthMode`, `tabMinWidth`, `tabMaxWidth`,
  `tabTitleFontSize`, `tabTitleFontWeight`, `tabMinHeight`: [TAB_STRIP.md](TAB_STRIP.md) *Size*).
- `autoHideTabRow` (false): **Auto-hide the tab row** — the window's top row (the tabs, Home, `+` and `▾`, the minimize /
  maximize / close buttons) hides like the Windows taskbar and slides out over the terminal when the pointer rests at the
  window's top edge ([TAB_STRIP.md](TAB_STRIP.md) *Auto-hiding the tab row*) — never above the open side panel (*Never from
  above the open side panel*). GLOBAL. **Instant-apply**: the switch here
  and the strip's `▾` menu item are the two writers of the one field (`TerminalPage::_SetTabRowAutoHide`: a
  freshest-disk RMW, then a broadcast), so both stay in step and the cog's Save never writes it (both Save preserve blocks
  restore it from disk). Needs Windows Terminal's tabs in the title bar (`showTabsInTitlebar`, its default).
- `tabRenameCommitMode` (`ClickAwayOrShiftEnter`, or `Enter`): the rename box's commit key.
- **Title naming** (how an untitled session's default title derives from its folder; applied by
  `DeriveSessionTitle` at the next launch, adopt or fork-from-disk of an untitled session; an existing or
  renamed title never re-derives, Rule #11):
  - `tabTitleNaming`: Last word in folder name (default; `Potato.Tomato.SlangGang` → `SlangGang`) ·
    Folder name as is · Two folder names (`repos/Foo`) · Capital letters (`PotaTo.Tomato.Slang` → `PTTS`)
    · Branch name · Branch name / folder name · Branch name / two folder names (the folder's live git
    branch, `ReadGitBranchForDir`; no branch drops the component).
  - `tabTitleCase` (Default / Lowercase / Uppercase), `tabTitleSpacesToUnderscores` (false).
  - Every mode walks past generic `bin/obj/Debug/…` segments, turns `\` into `/`, and trims only a title
    over 255 chars (to 252 + `...`); a live preview derives four sample paths (`_UpdateTitleNamingPreview`).
- **AI titles** ([AI_TITLES.md](AI_TITLES.md)): a NEW session whose title was derived above is renamed by a small model at its
  first real prompt, in the style of up to twenty titles of the user's other tabs (ten of its folder, the open ones first; ten
  open tabs of other folders; most recently active first). A title someone gave, a fork, a resume and a rename made before the
  model answers are never replaced. GLOBAL; each launch reads the switch for its origin, and each call the model and the
  instructions (no live re-apply needed).
  - `aiTitleTelegramSessions` (true): sessions the phone starts (the Telegram wizard, `/newsession`).
  - `aiTitleOtherSessions` (false): every other new session (the launch row, the `+` launcher, Open New Session Here, the
    Sessions page).
  - `aiTitleModel` (`claude-sonnet-5-5`; the cog offers Haiku 5.5 too, and keeps another id written in the file; `""` and `off`
    read as the default). Each title is one hidden `claude -p` on the PC's Claude Code login.
  - `aiTitleInstructions` / `aiRetitleInstructions` (`""` = Agentmaster's built-in prompt): the WHOLE system prompt of the
    first-prompt naming and of Telegram's `/retitle`, as the user wrote it in the cog's two "AI title instructions" boxes (each
    starts on the built-in text; a box saved unchanged or empty stores `""`, so the default keeps following later builds;
    at most 12,000 characters, LF line breaks). AI_TITLES.md §7a.
- `favoriteIcon` (Crown / Star) and `maxTags` (20, at most 40): [TAGS.md](TAGS.md).
- `tooltipTagsOpacity` (0.9, 10–100%): the tab tooltip's tag row.
- `flashRingColor` (`#CCFF0000`): the unread ring's color and opacity.
- `pendingDotsLightColor` (`#FFE0A92B`) / `pendingDotsDarkColor` (`#FF5A3E00`): the draft dots on a dark
  / light background, picked by WCAG luminance (`PendingDotsColorFor`; the board's dark cards use the
  light color).
- **The overlay:** `showTabOverlay` (true), `tabOverlayRestOpacity` (0.50), `tabOverlayHoverOpacity` (1.0).
- **The side panel's collapsed card** (SIDE PANEL; [SIDE_PANEL.md](SIDE_PANEL.md) §2q): `sidePanelCardLeather` (`cognac`;
  or `charcoal`) — the leather of the card a collapsed panel leaves on the terminal's edge, Cognac & Cream or Charcoal &
  Silver, the card shown beside the box at twice its size and repainted at every pick. Written as its word; a missing or
  unknown word reads `cognac`. GLOBAL: the Save and the cross-window broadcast re-skin every window's card live.
- `alwaysShowHomeButton`: unused (Home always shows).

## Tab coloring

`tabColorMode` (GLOBAL; applied live by `_ReapplyManagedTabColors`) picks a tab's color key (Rule #12).
Every color surface — tabs, board bands, Sessions chips, the pending dots — resolves through
`ResolveSessionColorHex(mode, s)`.

- **Shared per working directory** (`WorkingDirectory`, the default): one permanent color per folder
  (`dir-colors.json`), shared by every tab of the folder.
- **Individual per tab:** each session keeps its own color (`SessionInfo::tabColorHex`); a pick recolors
  only that session.
- **Inferred working directory** (`InferredWorkingDirectory`): per-folder colors keyed by the folder the
  session actually works in (`SessionInfo::inferredWorkingDir`, stored empty when it equals the cwd).
  - **The inference** (`InferWorkingDirectory`): every tool-touched path (`TranscriptStats::pathsAccessed`:
    the Read / Edit / Write / Grep / Glob path fields plus absolute paths mined from shell commands,
    `ExtractPathsFromText`) votes for its ancestor chain and belongs to one cluster: its nearest git root
    (with `inferGitRoot`, default true; a worktree keys that worktree) or its top-level folder. The
    cluster with the most votes wins; a tie keeps the launch folder. A git cluster answers its repo root;
    a non-git cluster descends while a child holds more than half of its parent's paths. Drive / UNC
    roots and relative paths never vote; machine-temp paths never vote (`CollectMachineTempRoots`).
  - **The loop:** re-detected off the scanner tick (mtime-gated, ~15 s throttle, `_ScanInferredTabColors`,
    from the Sessions sidecar), cached on the record (so a reopened session wears its color at once),
    logged `[infer-dir]`; a mode or `inferGitRoot` change re-infers every hosted session.
  - **Lineage:** a fork inherits its source's inference and infers from the source's transcript until it
    has its own; a restore-fresh keeps the old conversation's inference until the new one says otherwise;
    `/clear` starts uninferred; Codex never infers.
  - **A session launched in `%USERPROFILE%` infers in every mode** (`SessionInfersWorkingDir`), since a
    claude started in the home folder almost never works there.
- **Remove colors** (`NoColor`): no tab is colored, strip-wide. Managed tabs reset; every other tab's
  color is parked on the tab (`Tab::SetTabColorSuspended`) and restored on leaving the mode; Change tab
  color and `openTabColorPicker` are disabled on every tab; colors landing meanwhile are parked by
  `_OnClaudeTabColorChanged`; nothing persisted is read or written.
- **The effective working directory** (`EffectiveWorkingDir(mode, s)`): the inferred folder while the
  session infers, else the cwd. It drives grouping and scope in the tree, the card's folder line, the
  Prompt Queue header and apply-to-folder, the Launch box pre-aim, Open New Session Here, the overlay's
  subline, Open Path and Copy Path, and the tab tooltip. The cwd keeps the mechanics: spawn / resume /
  fork / restart cwd, hook and transcript correlation, per-folder env, recent folders, persistence, the
  summary's `Dir:`. For color only, `SessionColorKeyDir` maps a git worktree to its main repo root, so a
  repo and its worktrees share one color.

## Claude

- `claudeExePath` (empty): an `.exe`-only override of the detected `claude.exe` (shown read-only beside
  it; Browse…); re-resolved live on Save (`RefreshClaudeExe`).
- `claudeCleanupDaysSeeded`: whether `cleanupPeriodDays=36500` was written once into the global
  `~/.claude/settings.json` (only when the user had not set it), so Claude never purges session history.
- `bundledModsOff` (empty): the bundled Claude Code mods ([BUNDLED_MODS.md](BUNDLED_MODS.md)) turned off under
  **MODS IN CLAUDE TABS**, one switch per mod (file-links, better-verbose-bash), all on by default; empty, as in every
  older `settings.json`, loads them all. A name this build does not ship is kept on Save. The status line under the
  switches says what the next launch does with each (loads · stands aside for your own copy · needs a newer Claude Code
  · off), from the switches' positions before Save. Applies to the next launch, resume or restart.
- `questionTools` (`mcp__ask-user-html-question__AskUserHtmlQuestion`; HOOKS.md *Question tools*): the **QUESTION
  TOOLS** box, the tools that, like Claude Code's own `AskUserQuestion` (built in, never listed), ask you something and
  wait for the answer. While a session's newest tool call is one of them and has no answer yet, the session reads
  **Needs approval** (from its transcript, ~2 s after the question opens): the card and the tab say so, the toast and
  the flash ring fire, the Prompt Queue Runner holds. One pattern per line: a full tool name (`mcp__<server>__<tool>`)
  or one with `*` for any characters, matched case-sensitively against the whole name; letters, digits, `_`, `-`, `*`
  only; `#` a note. Checked as you type (`LexQuestionToolsText`, `_RefreshQuestionToolsLex`): the border is green when
  every line applies, amber for a remark (AskUserQuestion listed, a repeat, past 64, a pattern that also matches a
  working tool such as Bash), red for a refused line (another character, only `*`, too long); the status line counts
  what applies or names the worst line. Stored verbatim. Presence-gated: a `settings.json` without the key gets the
  default; a cleared box stays cleared (AskUserQuestion only). Applied at once on Save (`ApplyQuestionToolsSetting`, a
  `[question-tools]` line in hooks.log), to questions already open too: no tab restarts.

## About

- Version and build. **Updates** ([UPDATER.md](UPDATER.md)): Check for updates, `allowUpdatePrerelease`
  (false) and `allowUpdateNightly` (false; turning it on asks first), each applied at once. Off the updater's channel
  Check for updates is disabled and the row says why (`CurrentUpdaterChannelOffNote`): a dev build is updated by
  rebuilding; the release package in a layout folder (a swap, `amb install`) by a layout swap.
- **Profile:** the active profile folder (read-only) and Change profile folder… (applied at the next
  start; PROFILES.md). The profile is not an `AppSettings` field: it is the pointer to `settings.json`.
- `debugMode` (false): Enable Debug Mode, applied at the next start; it makes `Profiles::IsDevOrDebugPackage()`
  true (as the `AgentmasterDev` package, the `--debug` flag or `AGENTMASTER_DEBUG` do). What it turns on: the AI
  search's conversation log (SESSIONS.md §9.17 — every request, tool call and whole result in
  `<profile>\harness\logs`). ⚠ Its startup apply (`ApplyPersistedDebugMode`) exports `AGENTMASTER_DEBUG=1` into the process
  env, because the `DebugForced` latch is module-local.
- Uninstall (`--uninstall-portable`; PROFILES.md §2b).

## Written outside the cog

- `treeSort` (MostRecent) and `boardSort` (MostRecent): the tree's and the board's / side panel's sort (every sort that
  offers MOST RECENT starts on it; an unknown stored word reads as MostRecent too). Every save writes both keys, so a
  saved profile keeps the order it stored.
- `autoTestingShowsSummary` (true): the Prompt Queue pane opens on its Summary tab.
- The summary panel: `showSummaryPanel` (true), `summaryPanelWrapNewlines` (false),
  `summaryPanelTruncate` (true), `summaryPanelShowHistory` (true), `summaryPanelWidthFraction` /
  `summaryPanelHeightFraction` (0 = the default size).
- The transcript view: `transcriptOverlayLevel` (`default`; a level's name or a box tab's: `custom`, `user-only`,
  `assistant-only`; or `diff`, the Diff tab, TRANSCRIPT_OVERLAY.md §3l), `transcriptOverlayWrapLines` (true),
  `transcriptOverlayShowChain` (true: the header's ⛓ chain toggle is checked — a fork or plan restart shows every session
  of its chain; false: every tab shows the current session alone, under its own heading, its turns keeping their numbers;
  TRANSCRIPT_OVERLAY.md §3p — a click on a dimmed button, a conversation with no chain, writes nothing),
  `transcriptOverlayFullScreen` (false: the ⛶ full-screen toggle, TRANSCRIPT_OVERLAY.md §3n — written only by the toggle
  and F11, read at every fresh open), `transcriptOverlayDiffShowTemp` (true: the Diff tab's temp button shows every
  temporary file — a session's scratchpad and %TEMP% files, named `temp/…`; TRANSCRIPT_OVERLAY.md §3l *Temp files* — read
  at every open), `transcriptOverlayDiffSyncOutline` (true: the Diff tab's sync button — the outline lights the turn that
  dominates the page and glides it to its top third; §3l *Scroll sync*), `transcriptOverlayDiffOutlineWidth` (0 = 240 DIPs:
  the Diff outline's width as its splitter was last dragged, clamped to 150 DIPs … 60 % of the body where used),
  `transcriptOverlayCodeTheme` (`rider-dark`: the theme code is highlighted in, picked in the header's palette menu —
  `rider-dark`, `github-dark`, `vscode-dark-plus`, `one-dark`, `monokai`, `dracula`, `nord`, `tokyo-night`; an id this
  build does not know draws in the default and is kept; TRANSCRIPT_OVERLAY.md §3o), and the
  box tabs' ticked boxes `transcriptOverlayCustomBoxes`,
  `transcriptOverlayUserOnlyBoxes`, `transcriptOverlayAssistantOnlyBoxes` (each an empty list: every box clear), each a list
  of box names (`ops`, `narration`, …) kept verbatim. All written by the overlay itself (freshest-disk RMWs; both cog-Save
  preserve blocks keep them) and read at every open (TRANSCRIPT_OVERLAY.md §3j).
- `launcherKind` (`claude`): the kind the launcher card (the tab strip's and the side panel's `+`) opens on — the last
  kind picked on its kind chip, in any window: `claude`, `codex` or `profile:{guid}` (a Windows Terminal profile). Written
  by the card itself (a freshest-disk RMW; both cog-Save preserve blocks keep it); a profile gone since, or an unknown
  word, opens on Claude (TAB_STRIP.md *The + button: the launcher*).
- `sessionsAiThinkingLevel` (`low`): the AI search's thinking level, `low` to `max` (the strip's and the side panel's
  toggle write it). No `off`: every request at off fails on Claude Code 2.1.310; a stored `off` (the default until
  2026-11-01) runs as `low` until the next click writes a level (SESSIONS.md 9.1).
- The side panel: `sidePanelOnLeft` (true), `sidePanelScrollToSelectedTab` (true), `sidePanelFilterSections`
  (`"active"` when the key is absent: which sections of the funnel's filter panel are open — By State, By Tag, Active
  within —, stored as tokens `state tag active`, `""` = all folded; ONE memory for every window, written by a section
  header's click and broadcast, SIDE_PANEL.md §2l *The sections remember*), and the seeds for new
  windows `sidePanelWidthFraction` (0.22), `sidePanelSplitFraction` (0.5), `sidePanelCollapsed` (false),
  `sidePanelSummaryHidden` (false), `sidePanelAiMode` (false: the filter box's AI toggle, SIDE_PANEL.md §2h),
  `sidePanelHistory` (false: the header's "Sess" toggle — the closed sessions below the open cards, SIDE_PANEL.md §2r) and
  `sidePanelHistoryScopes` ("": its hover panel's scopes, stored as tokens — `paths prompts replies fuzzy`; empty = the
  names, folders, branches and ids alone). Each window keeps its own Sess choice and scopes in its record; the last change
  anywhere becomes these defaults.
- The tab color flyout: `tabColorPickerCustomOpen`, `tabColorPickerAdvancedOpen` (true).
- The updater: `updateSkippedVersion`, `updatePostponedUntilUnixMs`.
- The reopen question's "Remember my choice": `reopenWindowsAtStart` (also the cog's, Behavior above; the question writes it
  before the engine exists, so the cog's Save needs no preserve-from-disk for it).
- `hiddenSessionIds`: the Sessions page's hidden rows.
- `archiveSplitFraction`: unused; kept so an older file round-trips unchanged.
