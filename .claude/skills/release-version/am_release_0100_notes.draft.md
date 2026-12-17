<!-- Agentmaster 0.10.0 release notes — STABLE (replaces 0.9.0 as Latest).
     2026-12-17, REBUILT FOR PRODUCTION'S COMMIT. The owner (verbatim): "Find a session (am cli) that was the last release and
     create last release notes / Then you are to prepare to release next version with the version our production currently
     runs." The last release: v0.9.2-prerelease-nightly from 8002fd79e (2026-12-06), cut in session f836bd7b ("release
     nightly prerelease", which also cut v0.9.1-prerelease-nightly on 2026-11-28); its notes are
     am_release_092_nightly_notes.draft.md (published, read back byte-identical). Before it, session 034be209 ("prepare
     release checklist", 2026-12-03) wrote this file for 49db039f0 (commits c3c3458e5 + 671a46e02 hold that version): the
     owner's picks then were "Stable v0.10.0", the gate "Build server -> production" and HEAD 49db039f0. That production
     install ROLLED BACK (r20261203-163954-a82212, 0x80073D02 with 0.8.0.19 in use), production moved on through
     x20261204-1 (4806cfc9d), x20261204-2, x20261205-1, x20261205-2 (the hotfix c32e8dfa7) and x20261215-1, and no tag was
     made. The version and the stable framing are that 12-03 pick, carried over: CONFIRM WITH THE OWNER BEFORE THE TAG (B0).
     WHAT PRODUCTION RUNS (checked 2026-12-17): Agentmaster 0.8.0.24 @ Q:\agentmaster-layouts\Release-B
       (Get-AppxPackage; IsDevelopmentMode True = a loose layout), its TerminalApp.dll baking 4029ad628 next to "HEAD"
       (a build-server build) = x20261215-1, installed 2026-12-15 by `amb install` (r20261215-162143-9a9ae0, 17.8 s down;
       manifest stamped 18:22 local). 4029ad628 = agentmaster HEAD at this draft. CLAUDE.md's Builds table still said
       0.8.0.23 / c32e8dfa7 (fixed with this draft).
     THE GATE (all on build x20261215-1):
       - BUILD x20261215-1: a PURGED Release x release build of 4029ad628 on worker2 (request r20261215-155248-b6c80b,
         "purge": "force", 1,337.6 s = 22.3 min of build; Agentmaster_0.0.1.0_x64.zip 229 MB; symbols 16 matched of 18,
         as every build; m5 tests compiled in 1.0 min) = a from-scratch build in a VM, as the runner's.
       - PRODUCTION since 2026-12-15 18:22 local (the owner's daily fleet), 4029ad628's own code included.
       - m5 and e2e: see "Gate results" below (filled in when they ended).
     TAG: v0.10.0 -> 4029ad628 exactly (production's commit), so the release's TerminalApp.dll bakes the commit production
       runs; the docs commits after it (this archive, the README, CLAUDE.md) go out with the branch push, not in the tag.
     Range: v0.9.0 (158d52016)..4029ad628 = 153 commits (65 feat, 23 perf, 23 fix, 40 docs, 2 test). Baseline = the last
     stable 0.9.0. No pre-release since 0.9.0, so no pre-release body to merge (release-notes §6); both releases since are
     NIGHTLIES (0.9.1 from e9bebffbf, 0.9.2 from 8002fd79e), invisible to baselines (§2), so everything they shipped is
     listed here again. The inputs, merged into ONE changelog (§6), every row in its final state against v0.9.0:
       - this file's 12-03 rows (v0.9.0..49db039f0: the 0.9.1 nightly's 35 + 6 reviewed rows, plus 425b1000e, 5baaf6876,
         09797fee0; its header said which commit each row folds and what it left out);
       - the 0.9.2 nightly's reviewed rows (e9bebffbf..8002fd79e: 11 new, 10 fixed, 2 upgrade notes; its header says which
         commits each row folds and which 24 internal commits it left out);
       - the four user-facing commits after 8002fd79e (8002fd79e..4029ad628 = 6 commits).
     The merge's decisions:
       - 0.9.2's "A soft-white ring marks the selected card" = 5baaf6876, in both ranges: ONE row, this file's What's
         fixed "The selected side panel card is easy to see" (in 0.9.0 the ring was the state color).
       - 0.9.2's "Your own AI title instructions" = 425b1000e, in both ranges: already folded into "AI titles for new
         sessions" (the feature is new since 0.9.0).
       - 0.9.2's "‹, › and Home stay level with +" = 09797fee0: this file's "Home sits on the tab row's middle line"
         (Home existed in 0.9.0; ‹ › are new since and their row describes them as they end).
       - 0.9.2's "Huge transcripts open in seconds": its "a big session's Diff tab took minutes" is gone (the Diff tab is
         new since 0.9.0); the row says what 0.9.0's views cost (TRANSCRIPT_PERF.md §5: 10-13 s before a giant session's
         tab showed its first line, one whole-file parse per tab; §2: the close's teardown on the one UI thread).
       - 0.9.2's "Less memory and UI work per tab": "mouse moves" is gone. The two pointer watches it took off XAML's
         routing (UI_THREAD.md §20f: the collapsed side panel card's and the auto-hiding tab row's) came with features new
         since 0.9.0 (143207d14 is not in v0.9.0). Tab switches stay: the brushes made before the §17 gate (0f014a873, in
         v0.9.0) were 0.9.0's cost too.
       - 0.9.2's "Busy sessions continue after any restart" and "Windows come back at their size" stay fixed rows: the
         restore wake (6751b74b7) is in v0.9.0, its follow-ups 0cdd9653f / 9b328424c and the normal-rect fix a3c575ad6
         are not.
       - 0.9.2's "Hovering a just-closed session's card no longer crashes" stays: v0.9.0's _UpdateSidePanelCardToolTip
         already called host->Clear() for a session that is not live (TerminalPage.AgentSidePanel.cpp:5949 there).
       - 0.9.2's "Worth knowing when you upgrade from 0.9.1-prerelease-nightly" heading and its "Upgrading from 0.9.0?"
         row are gone (no other Agentmaster version named; those warnings are the first three below); its "Resume" warning
         joins them.
       - 522832f83 (the transcript's ⛓ chain button) -> a new row "This session alone, or the whole chain." (the
         transcript card was in 0.9.0).
       - 4509fb649 (a voice note queued from its arrival) -> a new row (voice notes were in 0.9.0: Messaging.Voice.cpp is
         in v0.9.0).
       - 7ff0d2715 (1 week and 1 month) -> folded into "Timed picks in Telegram's new-session wizard" ("1 hour to a
         month"): kNewThreadTimers is not in v0.9.0, so the whole feature is new.
       - 4029ad628 (the take-backs step over /login, /model, `!` lines and a restart's notice) -> a What's fixed row: the
         restart and fork questions are in v0.9.0 (RestartTurnChoice, Uninterrupt). Its API-error half (an error followed
         by /login, the sign-in family's usual course) is part of "A failed sign-in heals once you sign in" as it ends.
       - Left out: fadb59ff2 (test) and 4e1b6dd12 (docs: the 0.9.2 notes archive), with every internal commit the two
         nightly headers and the 12-03 header list.
     Telegram's state.db (in "Telegram saves only what changed") needs no upgrade warning: state.json stays as the export an
     older build reads (MESSAGING.md §21.64, "The export").
     Publish: gh release edit v0.10.0 -R Nucs/Agentmaster --draft=false --latest --prerelease=false
     Assets: Agentmaster_0.10.0.0.msixbundle, _x64.zip, _arm64.zip, _x64_symbols.zip, _arm64_symbols.zip,
     Agentmaster.cer.
     Gate results (2026-12-17, on x20261215-1, worker2):
       - m5 (r20261217-151057-eb718c, a fresh am-base VM, 168 s): 18,029 checks, 3 failures = the known TestTaskbarBadge
         baseline (disc rim pixel, rim alpha, glyph centring; test bugs, memory taskbar-badge-test-failures), as on
         x20261203-1.
       - e2e (r20261217-151102-44ae65, the suite of 4029ad628): suites/test_smoke.py + suites/test_cli.py, 2 passed
         (18.8 s + 4.1 s).
     Format checks on the body: no comment left, one each of What's new (46 rows) / What's fixed (18) / Worth knowing (4) /
     Install, no other Agentmaster version named, no sub-bullet. Rows over 240 characters: the 12-03 and 0.9.2 reviews'
     own, kept as they were (the sessions.db warning, the healing series, the launcher, NOT filters, the leather card, AI
     titles, prompt-cut, one Agentmaster per profile); the four rows new here are under 240.
     RELEASED 2026-12-17 16:04:53Z as STABLE, the new Latest (the owner: "Great, lets release 0.10.0", after "What are we
     missing by not releasing HEAD?" - answered: nothing in the product, HEAD = 4029ad628 + this docs commit, none of whose
     files ship; the tag stays on production's commit so the release reports it):
       https://github.com/Nucs/Agentmaster/releases/tag/v0.10.0 (release id 486637320; `releases/latest` = v0.10.0).
       - Pushed agentmaster 8002fd79e..63df471fc (the 7 commits, scanned again right before: 0 private-value hits), then
         the annotated tag v0.10.0 (tag object a7c579f48) on 4029ad628.
       - release.yml run 50087637515: prep, build x64 (15:23:37-15:56:02Z), build arm64 (15:23:36-15:58:56Z), bundle,
         release - all green, ~36.5 min. ci.yml run 50087627750 (x64 from scratch on 63df471fc): green.
       - Assets checked on the draft (verify_release.py --stable --symbols): exactly the six names - msixbundle 64,581,988 B,
         x64.zip 46,950,584 B, arm64.zip 48,426,958 B, x64_symbols.zip 198,356,511 B, arm64_symbols.zip 203,060,084 B,
         Agentmaster.cer 768 B; the x64 zip's files all under agentmaster-0.10.0.0/, .am-version 0.10.0.0, TerminalApp.dll
         baking 4029ad628, 16 public PDBs; the x64 symbols zip 16 full PDBs.
       - GITHUB'S RELEASE API ANSWERED 500 TO EVERY WRITE for the whole publish (githubstatus.com: "All Systems
         Operational"). The release job's create got 500 twice, each still making a draft, so THREE drafts carried
         v0.10.0 (486637320 with the assets; 486637323 and 486637324 empty, softprops' own cleanup of them "HttpError").
         PATCHes applied despite the 500 (the notes landed: read back byte-identical); DELETEs did not apply. A PATCH that
         carried only a name reset the real draft's tag_name to "untagged-dab451652b700859b376" - the pre-publish guard
         (draft, 6 assets, tag v0.10.0, body length) refused to publish it, which would have made GitHub create a new tag
         of that name on the branch head. Repair: the two empty drafts retagged "v0.10.0-duplicate-<id>" and renamed
         "duplicate draft - to delete" (drafts: no git tag made), the real draft's tag set back to v0.10.0, then published
         BY ID with tag_name in the same PATCH ({"tag_name":"v0.10.0","draft":false,"prerelease":false,"make_latest":
         "true"}; answered 500, applied). Read back: draft=false, prerelease=false, the page /releases/tag/v0.10.0, Latest,
         the body byte-identical, Agentmaster.cer downloadable without auth (200, 768 B), origin's tags unchanged (only
         v0.10.0 -> 4029ad628, no "untagged-*" tag).
       - The two empty drafts 486637323 / 486637324: their DELETE answered 500 (not applied) until a few minutes after the
         publish, then 204; both read 404 since. No leftover.
       - Not installed anywhere: production already runs this commit (0.8.0.24 = x20261215-1). -->

## Agentmaster 0.10.0

**0.10.0 is a stable release** and the new default **Latest**. Agentmaster offers it as an update by itself, or install it from the assets below.

## What's new

- **The fleet lives in a database.** Your sessions move from `sessions.json` into SQLite (`sessions.db`): a change writes about 1 KB instead of the whole file, and a prompt's Sent mark is on disk before it is typed.
- **Never two Claudes on one conversation.** A tab that would resume a conversation another live Claude runs waits in place; Enter (or Telegram's ▶ Start anyway) starts it anyway, and it starts by itself once the other one ends.
- **Sessions keep healing until the API answers.** A turn cut off by API trouble restarts in one series, at longer and longer gaps for up to 6 hours, with your unsent draft carried over; the tab's badge and Telegram's card count down with Restart now and Stop.
- **A failed sign-in heals once you sign in.** "Not logged in · Please run /login" and its kin restart by themselves after the shared Claude login changes; Agentmaster watches only the login file's time, never its contents.
- **Background work a restart stopped is resumed.** A session whose last turn waited on an agent or a shell that a restart ended is sent "Resume", with what stopped explained to the model.
- **A start in a folder that is gone asks first.** Choose the folder… moves the session to its folder's new place, Start anyway starts as before, and Cancel leaves it; nothing starts there by itself.
- **Park long-quiet sessions when RAM runs low.** Off by default: Settings → Behavior → MEMORY parks the tab quiet the longest (at least 24 hours) one a minute while the PC's free RAM is under the line you set.
- **Question tools read Needs approval.** A tool that waits for your answer, such as AskUserHtmlQuestion, marks its session Needs approval as AskUserQuestion does; the list is Settings → Claude → QUESTION TOOLS.
- **MOST RECENT is the default sort, and asking counts.** The Explorer Tree, the board and the side panel start on MOST RECENT, and a session asking for an approval moves up, and again once answered; a profile that saved its sort keeps it.
- **Keep Awake for the whole app.** The side panel's ⋯ menu and the ▾ menu have a Keep awake row (Off, Always, While running): one mode for every window, shown on each Agent Manager page too.
- **The card notification.** A notification is now the session's own card in the screen's corner, with its animated status icon, an AI summary, the prompt and Claude's reply; a click jumps to the tab, a right-click opens its menu.
- **The tab strip's + opens a launcher.** One panel (also Ctrl+Shift+T) launches Claude, Codex or any Windows Terminal profile in the focused tab's folder, with model and preset pills; Alt, Shift and Ctrl+click keep Windows Terminal's own launches.
- **Back and Forward through your tabs.** ‹ › left of Home (or Alt+[ and Alt+]) step through the tabs you visited across every window, like a browser, and ▾ → Tab history… lists them all.
- **The tab row can hide like the taskbar.** Turned on from ▾ → Auto-hide the tab row, the row floats over the terminal and slides out when the pointer rests at the window's top edge (never above the open side panel).
- **Session notes.** "Set Note… (F3)" under Rename keeps up to 5,000 characters about a session, shown under the title of its hover card and as a glyph on its tab and side panel card, and a fork starts with its source's note.
- **The session menu matches the tab menu.** The menus of a side panel card, a board card and a tree row read in the tab menu's order and gain Mark Unread, Open In Explorer and Favorite; a click on Deactivate itself parks that one tab.
- **Closed sessions in the side panel.** The header's Closed toggle lists every session without an open tab below the open cards, dimmed, filtered like them and loaded as you scroll.
- **A stats row under the side panel's filter box.** A circle per state shows how many sessions are in it, and a click on one filters by that state.
- **Filter ▸ on a tab's menu, and picks add up.** A tab's right-click menu has the card's Filter ▸ under Tags; a pick there or on a card adds to the filter instead of replacing it, and a click on Folder picks the session's whole folder.
- **NOT filters in the side panel.** Every filter has a ⊘ twin that leaves out what its pick keeps (beside each funnel row, in a card's or tab's Filter menu, on a stats circle's right-click), and the funnel's sections remember whether they are open.
- **Settings open over the tab you are on.** The side panel's ⋯ menu ends with Sessions… and Settings, and Agentmaster's settings open over the current tab from every menu instead of switching to the Agent Manager page.
- **A collapsed side panel is a small leather card.** A stitched card on the docked edge (its colors in Settings → Tabs & Overlay → SIDE PANEL) appears when the pointer comes near; after five days without opening the panel, only the card itself brings it in.
- **The AI toggle tells you when an answer waits.** With the AI view off, every AI toggle shows a light while a request runs and blinks green or red when one ended unseen.
- **F4 opens the transcript.** F4 shows the focused tab's transcript and closes it again, and ⛶ (or F11 while it is open) lets it fill the whole monitor.
- **A bigger transcript card.** It opens at 94 % × 84 % of the window, 10 % more area, centered as before.
- **Custom, User Only and Assistant Only transcript views.** New tabs show one or both sides of every turn, twelve boxes add details from the higher levels, and ↑ / ↓ buttons jump to the top and the end.
- **This session alone, or the whole chain.** Unchecking the transcript's ⛓ button (left of ↵) hides the sessions this one was forked or continued from, each remaining turn keeping its number, and every window remembers the choice.
- **Code is highlighted in the transcript.** Every code block and every Diff card is colored in highlight.js's 192 languages on a thread of its own, JetBrains Rider Dark by default with seven more themes in the header's palette menu.
- **A Diff tab in the transcript.** It shows each turn's messages with a GitHub-style card per file the turn changed (its net change, with an outline of the files beside the page), and Expand reads more lines from the file as it is now.
- **The Diff tab's outline follows the page.** The turn that fills the screen is lit in the outline and glides into view, its sync button turns that off, and the line between the outline and the page drags to resize it.
- **Temporary files read `temp/` in the Diff tab.** A file in a session's scratchpad or under `%TEMP%` is named `temp/…`, and the outline's temp button hides their cards.
- **Summaries list the newest message first.** The summary panel, the side panel's Sum area, the hover card, Copy ▸ Summary and the Sessions page's details read from the latest message down, each keeping its number.
- **Compactions show in the summary.** A dim "compacted · auto · 923k→27k" line marks where a /compact cut the conversation, in the summary panel and the hover card.
- **Every Telegram message names its session.** Each message in a session's topic carries its title row: a link to the topic and a ⤴ that lifts the topic to the top of the list.
- **Telegram's card takes its screenshot by itself.** A topic's card shows the terminal's screen 3 s after a turn ends, an error or an approval request, and an approval or an error rings with the picture.
- **`/btw` in Telegram.** `/btw <question>` (or a message starting with "btw") asks a side question about a session and answers it in the topic while the session keeps working, from the session's prompt cache.
- **Manage the queue from a Telegram topic.** Every waiting message gets a ticket with its place and buttons to Steer, Delete (with Undo), Move Up and Merge, a reply of ❌ removes it, and `/queue` lists the queue live.
- **A voice note joins the queue the moment it arrives.** It gets its ticket while it is still being transcribed, a ⚡ Steer tapped meanwhile runs as soon as its words are in, and messages sent after it queue behind it at once.
- **AI titles for new sessions.** A session started from Telegram is named by AI at its first prompt, like your other tabs, and `/retitle` renames a running one; Settings → Tabs & Overlay → TAB TITLES turns it on at the PC and holds the model's instructions.
- **Timed picks in Telegram's new-session wizard.** A ⏱ row keeps the model and the window you pick next for 1 hour to a month, so the following sessions skip those steps.
- **⏎ Enter on Telegram's card.** The card's ⚙️ Session page has an Enter key beside Esc, pressed straight into the terminal.
- **The session's note on Telegram.** The card shows the note under its title, and ⚙️ Session → 🗒️ Note or `/note` edits it.
- **`agentmaster show` prints whole turns.** `--last [N]` and `--turn K` print turns as Copy ▸ Transcript writes them, and `--wait` first waits until the turn ends or needs you, each outcome with its own exit code.
- **prompt-cut joins the bundled mods.** Bound to a key of your own (`ctrl+x ctrl+x` → `command:prompt-cut` in Claude Code's `keybindings.json`), it cuts the whole prompt box to the clipboard; file-links and better-verbose-bash are updated too.
- **Agentmaster's own logo.** The app's icon on the taskbar, the Start menu and its windows is Agentmaster's logo instead of Windows Terminal's.
- **No update prompt right after a restart.** A launch within 20 minutes of the last run asks GitHub nothing; the hourly check still offers the update.

## What's fixed

- **Typing no longer lags in big workspaces.** Each tab's session is found in one pass instead of a scan per tab (18 % of the UI thread at 980 tabs), and a key that still waits 100 ms or more is logged in `hooks.log`.
- **Huge transcripts open in seconds.** Every transcript view builds only what is near the screen and one parse serves every tab, where each tab of a giant session took 10–13 s to show its first line and closing it froze every window.
- **The Agent Manager page opens at once.** It keeps only the cards and rows near the screen and edits them in place, where a Home click on a big fleet froze every window for seconds.
- **Reopening windows no longer freezes them.** A reopened window makes its focused tab first and the rest in small slices that keep the app responsive.
- **Less memory and UI work per tab.** A dormant tab holds no copy of the environment and makes its menu and badge only when first used, and tab switches, log lines and idle ticks cost the UI thread far less.
- **Summaries cost only what is new.** A growing transcript's summary reads only its new lines (32 ms instead of 11–20 s at 464 MB), and hidden summary panels sleep.
- **Telegram saves only what changed.** The bot's state lives in `state.db`, so a save writes only the changed topics instead of the whole 1.1 MB file every few seconds; `state.json` stays as the copy older builds read.
- **Busy sessions continue after any restart.** A session mid-turn when Agentmaster went down is still started by a later start when the one in between never started it, and a turn that waited days on a question now continues.
- **A stopped turn can be continued even after `/login`.** Restart and Fork still ask about a turn you stopped after you ran `/login`, `/model` or a `!` line, or restarted it once, and "uninterrupted" takes those back with the stop.
- **Tabs follow Claude Code's `/fork` and `/bg`.** A tab whose conversation moved into Claude Code's background daemon keeps its status, and a background session no tab shows gets a card of its own that opens it with `claude attach`.
- **One Agentmaster per profile, even as administrator.** A second launch on the same profile exits and brings the running one forward, so a notification click under an Agentmaster run as administrator no longer opens a second copy of every window.
- **Windows come back at their size.** A window reopens at its last normal size and place; it used to lose the side panel's width at each restart.
- **Hovering a just-closed session's card no longer crashes.** The side panel card of a session closed a moment earlier is safe to hover.
- **The hover card scrolls under the wheel.** The rich session card reads the wheel when the pointer rests on it, shows its scrollbar, is 20 % wider, and lists the whole conversation's messages even after an auto-compact.
- **Renaming from a side panel card works.** Rename opens a small rename card under the card; it used to open an editor on the hidden Agent Manager page.
- **The selected side panel card is easy to see.** It wears a thin soft-white ring whatever its state; the line in the state's color it used to wear all but vanished on an idle card or beside a blue folder band.
- **Home sits on the tab row's middle line.** When a two- or three-line tab title makes the row taller, Home stays level with + and ▾ instead of sinking to the row's bottom.
- **📜 All Screen draws tables.** A Markdown table in Telegram's conversation pictures is drawn as Claude Code's own box instead of raw `| a | b |` lines.

## Worth knowing when you upgrade

- ⚠️ **Your sessions move into `sessions.db` at the first start.** The move is one verified transaction with a byte-for-byte backup in your profile's `backups\` folder, and `sessions.json` is deleted last; an older Agentmaster started afterwards opens your windows without their Claude tabs, which come back when you return to this build.
- ⚠️ **Notifications are cards now.** Settings → Notifications → Notification style brings back "Windows notification (original)", or Windows' notification with the card's animated icon.
- **Each notification asks for an AI summary.** It waits up to 20 s for a short summary written by Haiku through a hidden `claude -p` on your Claude login; Settings → Notifications → "Write an AI summary on each notification" turns it off.
- ⚠️ **A session may be sent "Resume" after a restart.** It happens only when its last turn waited on background work the restart ended; Settings → Sessions → "Wake a session whose background work a restart stopped" turns it off.

## Install

**One command (PowerShell)** — installs 0.10.0 (administrator rights not needed; it asks where Agentmaster should live: just for you, for all users of this PC, or as the app package):
```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/Nucs/Agentmaster/agentmaster/tools/Install-Agentmaster.ps1))) -Version 0.10.0
```
Add `-Scope User` (or `Machine` / `Package`) to skip the question, and/or `-Launch` to start it right after. 0.10.0 is now the default **Latest**, so a plain run (no `-Version`) also picks it up.

**Portable (no cert):** download `Agentmaster_0.10.0.0_x64.zip` (or `_arm64`), unzip anywhere, run `Agentmaster.exe`. Its first launch offers a per-user install, or stays portable.

**MSIX bundle (self-signed):** download `Agentmaster.cer` + `Agentmaster_0.10.0.0.msixbundle`, trust the cert once (`Import-Certificate -FilePath Agentmaster.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople`, admin), then `Add-AppxPackage .\Agentmaster_0.10.0.0.msixbundle`.

**Debugging symbols:** the portable zips carry a *public* PDB beside each binary (every function named in a stack trace); `Agentmaster_0.10.0.0_x64_symbols.zip` (or `_arm64`) holds the *full* PDBs, Source-Linked to this release's commit. Extract it into the folder that holds `Agentmaster.exe`, or onto your debugger's symbol path (an MSIX install's folder is read-only).

Runs as **`agentmaster`** / Start menu **Agentmaster**. Upgrading keeps your data (your existing `%USERPROFILE%\.agentmaster` carries over). Requires Windows 10 2004+ (19041), x64 or arm64, with [Claude Code](https://www.anthropic.com/claude-code) (`claude`) — and optionally Codex — on `PATH`. Built on Windows Terminal 1.26 (MIT). Agentmaster is dual-licensed **AGPL-3.0-or-later** + commercial.
