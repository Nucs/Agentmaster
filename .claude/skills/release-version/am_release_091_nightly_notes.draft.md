<!-- Agentmaster 0.9.1-prerelease-nightly release notes — NIGHTLY (the tier BELOW pre-release).
     The owner: "I want you to release a nightly prerelease" (2026-11-28); picked in the question card:
     v0.9.1-prerelease-nightly, "Push all 31 as they are", "GitHub CI is the gate".
     RELEASED 2026-11-28 20:39:07Z as a NIGHTLY pre-release, from e9bebffbf (tag object 969da64ae):
     https://github.com/Nucs/Agentmaster/releases/tag/v0.9.1-prerelease-nightly (release id 461843151; the stable
     0.9.0 stays Latest - `releases/latest` answered v0.9.0 after the publish). release.yml run 46184092474: prep,
     build x64, build arm64, bundle, release all green (22:00:33 -> 22:37:59 local, UTC+2 = ~37.5 min; arm64 the long pole);
     ci.yml run 46184088347 on the same push (x64 Release from scratch + the symbols check): success in ~29 min.
     Assets checked on the draft (scratchpad verify_release.py): exactly the six names - msixbundle 62,125,046 B,
     x64.zip 45,392,398 B, arm64.zip 46,876,926 B, x64_symbols.zip 194,776,075 B, arm64_symbols.zip 199,082,666 B,
     Agentmaster.cer 768 B; the x64 zip's files all under agentmaster-0.9.1.0/, its .am-version reads 0.9.1.0, its
     TerminalApp.dll bakes e9bebffbf, 16 public PDBs; the x64 symbols zip 16 full PDBs. The body below was applied to
     the draft, read back byte-identical, then published with --draft=false --prerelease --latest=false.
     Range: v0.9.0..e9bebffbf = 84 commits: 59 user-facing (46 feat, 11 fix, 2 perf) as the rows below, and 25
     internal left out - 23 docs (the 0.9.0 notes archive and the one-row rewrite of every older release's notes,
     the Builds table, designs, the build server's measurements), the build server's worker2 site 5e53f8581, and
     6e79060d8 (a Release compile fix for b0a46fc3c that no release ever carried broken). Fixes of features that
     never shipped before this nightly are folded into their feature's row (7c90a1998 into the card notification,
     79d1eb48f / 3693e5ac2 into the tab row's auto-hide, 6fcf9bf2e into the Diff tab, 33013b741 into Settings over
     the tab, 0f21211bb into the leather card); 8c6f00ce8 (the [ui-latency] lines) rides the typing row, and
     af4fb5138 (the Agent Manager page's 30 s tick reading a lean snapshot) is left out as too small for a row of its
     own. Baseline = the previous release of ANY kind = the stable 0.9.0
     (release-notes §2; no release since).
     RELEASED from e9bebffbf = origin/agentmaster after pushing the 31 unpushed commits (78538830c..e9bebffbf, a
     fast-forward). Private-data scan of those 31 before the push: no private value (domain, Telegram ids, bot
     names, registry host, fleet hub host); worker2's two home-LAN addresses (192.168.50.29, its CT 903, and .28,
     its gateway) were published by the owner's choice, beside the worker site's addresses published on 11-13.
     Gate: none built on this PC or the build server; release.yml run 46184092474 (x64 + arm64 from scratch) and
     ci.yml run 46184088347 (x64 from scratch) on the same commit. The engine harness was not run for this cut.
     NIGHTLY mechanics: the tag CONTAINS "nightly" -> release.yml strips the suffix to digits for the MSIX Identity
     Version (ver4 0.9.1.0, so the ASSET NAMES carry no suffix) and marks the release prerelease. The in-app
     updater offers it ONLY to users with Settings -> About -> "Allow updating to nightly builds (unstable)" on.
     The one-command installer takes the FULL suffixed version (-Version maps to the TAG; no -Nightly needed).
     Publish: gh release edit v0.9.1-prerelease-nightly -R Nucs/Agentmaster --draft=false --prerelease --latest=false
       (NEVER --latest; the stable 0.9.0 stays Latest).
     Assets: Agentmaster_0.9.1.0.msixbundle, _x64.zip, _arm64.zip, _x64_symbols.zip, _arm64_symbols.zip,
     Agentmaster.cer. -->
## Agentmaster 0.9.1-prerelease-nightly (nightly)

> ⚠️ **NIGHTLY build** — an unstable development version. It may have memory leaks, CPU issues, and crashes. Install it only to help test, and be willing to have your work interrupted.

Nightlies are **not** offered to pre-release users: enable **Settings → About → "Allow updating to nightly builds (unstable)"** (a warning confirm gates it), or install from the assets below. The stable **0.9.0** remains Latest for everyone else.

## What's new

- **The fleet lives in a database.** Your sessions move from `sessions.json` into SQLite (`sessions.db`): a change writes about 1 KB instead of the whole file, and a prompt's Sent mark is on disk before it is typed.
- **Never two Claudes on one conversation.** A tab that would resume a conversation another live Claude runs waits in place; Enter (or Telegram's ▶ Start anyway) starts it anyway, and it starts by itself once the other one ends.
- **Sessions keep healing until the API answers.** A turn cut off by API trouble restarts in one series, at longer and longer gaps for up to 6 hours, with your unsent draft carried over; the tab's badge and Telegram's card count down with Restart now and Stop.
- **A failed sign-in heals once you sign in.** "Not logged in · Please run /login" and its kin restart by themselves after the shared Claude login changes; Agentmaster watches only the login file's time, never its contents.
- **Question tools read Needs approval.** A tool that waits for your answer, such as AskUserHtmlQuestion, marks its session Needs approval as AskUserQuestion does; the list is Settings → Claude → QUESTION TOOLS.
- **MOST RECENT is the default sort, and asking counts.** The Explorer Tree, the board and the side panel start on MOST RECENT, and a session asking for an approval moves up, and again once answered; a profile that saved its sort keeps it.
- **The card notification.** A notification is now the session's own card in the screen's corner, with its animated status icon, an AI summary, the prompt and Claude's reply; a click jumps to the tab, a right-click opens its menu.
- **The tab strip's + opens a launcher.** One panel (also Ctrl+Shift+T) launches Claude, Codex or any Windows Terminal profile in the focused tab's folder, with model and preset pills; Alt, Shift and Ctrl+click keep Windows Terminal's own launches.
- **Back and Forward through your tabs.** ‹ › left of Home (or Alt+[ and Alt+]) step through the tabs you visited across every window, like a browser, and ▾ → Tab history… lists them all.
- **The tab row can hide like the taskbar.** Turned on from ▾ → Auto-hide the tab row, the row floats over the terminal and slides out when the pointer rests at the window's top edge (never above the open side panel).
- **Session notes.** "Set Note… (F3)" under Rename keeps up to 5,000 characters about a session, shown under the title of its hover card and as a glyph on its tab and side panel card, and a fork starts with its source's note.
- **The session menu matches the tab menu.** The menus of a side panel card, a board card and a tree row read in the tab menu's order and gain Mark Unread, Open In Explorer and Favorite; a click on Deactivate itself parks that one tab.
- **Closed sessions in the side panel.** The header's Closed toggle lists every session without an open tab below the open cards, dimmed, filtered like them and loaded as you scroll.
- **A stats row under the side panel's filter box.** A circle per state shows how many sessions are in it, and a click on one filters by that state.
- **Filter ▸ on a tab's menu, and picks add up.** A tab's right-click menu has the card's Filter ▸ under Tags; a pick there or on a card adds to the filter instead of replacing it, and a click on Folder picks the session's whole folder.
- **Settings open over the tab you are on.** The side panel's ⋯ menu ends with Sessions… and Settings, and Agentmaster's settings open over the current tab from every menu instead of switching to the Agent Manager page.
- **A collapsed side panel is a small leather card.** A stitched card on the docked edge (its colors in Settings → Tabs & Overlay → SIDE PANEL) appears when the pointer comes near; after five days without opening the panel, only the card itself brings it in.
- **The AI toggle tells you when an answer waits.** With the AI view off, every AI toggle shows a light while a request runs and blinks green or red when one ended unseen.
- **F4 opens the transcript.** F4 shows the focused tab's transcript and closes it again, and ⛶ (or F11 while it is open) lets it fill the whole monitor.
- **Custom, User Only and Assistant Only transcript views.** New tabs show one or both sides of every turn, twelve boxes add details from the higher levels, and ↑ / ↓ buttons jump to the top and the end.
- **A Diff tab in the transcript.** It shows each turn's messages with a GitHub-style card per file the turn changed (its net change, with an outline of the files beside the page), and Expand reads more lines from the file as it is now.
- **Summaries list the newest message first.** The summary panel, the side panel's Sum area, the hover card, Copy ▸ Summary and the Sessions page's details read from the latest message down, each keeping its number.
- **Compactions show in the summary.** A dim "compacted · auto · 923k→27k" line marks where a /compact cut the conversation, in the summary panel and the hover card.
- **Every Telegram message names its session.** Each message in a session's topic carries its title row: a link to the topic and a ⤴ that lifts the topic to the top of the list.
- **Telegram's card takes its screenshot by itself.** A topic's card shows the terminal's screen 3 s after a turn ends, an error or an approval request, and an approval or an error rings with the picture.
- **`/btw` in Telegram.** `/btw <question>` (or a message starting with "btw") asks a side question about a session and answers it in the topic while the session keeps working, from the session's prompt cache.
- **Manage the queue from a Telegram topic.** Every waiting message gets a ticket with its place and buttons to Steer, Delete (with Undo), Move Up and Merge, a reply of ❌ removes it, and `/queue` lists the queue live.
- **AI titles for new sessions.** A session started from Telegram is named by AI at its first prompt, like its folder's other tabs, and `/retitle` renames a running one; Settings → Tabs & Overlay → TAB TITLES turns it on for sessions started at the PC.
- **Timed picks in Telegram's new-session wizard.** A ⏱ row keeps the model and the window you pick next for 1 hour to 3 days, so the following sessions skip those steps.
- **⏎ Enter on Telegram's card.** The card's ⚙️ Session page has an Enter key beside Esc, pressed straight into the terminal.
- **The session's note on Telegram.** The card shows the note under its title, and ⚙️ Session → 🗒️ Note or `/note` edits it.
- **`agentmaster show` prints whole turns.** `--last [N]` and `--turn K` print turns as Copy ▸ Transcript writes them, and `--wait` first waits until the turn ends or needs you, each outcome with its own exit code.
- **prompt-cut joins the bundled mods.** Bound to a key of your own (`ctrl+x ctrl+x` → `command:prompt-cut` in Claude Code's `keybindings.json`), it cuts the whole prompt box to the clipboard; file-links and better-verbose-bash are updated too.
- **Agentmaster's own logo.** The app's icon on the taskbar, the Start menu and its windows is Agentmaster's logo instead of Windows Terminal's.
- **No update prompt right after a restart.** A launch within 20 minutes of the last run asks GitHub nothing; the hourly check still offers the update.

## What's fixed

- **Typing no longer lags in big workspaces.** Each tab's session is found in one pass instead of a scan per tab (18 % of the UI thread at 980 tabs), and a key that still waits 100 ms or more is logged in `hooks.log`.
- **One Agentmaster per profile, even as administrator.** A second launch on the same profile exits and brings the running one forward, so a notification click under an Agentmaster run as administrator no longer opens a second copy of every window.
- **Tabs follow Claude Code's `/fork` and `/bg`.** A tab whose conversation moved into Claude Code's background daemon keeps its status, and a background session no tab shows gets a card of its own that opens it with `claude attach`.
- **The hover card scrolls under the wheel.** The rich session card reads the wheel when the pointer rests on it, shows its scrollbar, is 20 % wider, and lists the whole conversation's messages even after an auto-compact.
- **Renaming from a side panel card works.** Rename opens a small rename card under the card; it used to open an editor on the hidden Agent Manager page.
- **📜 All Screen draws tables.** A Markdown table in Telegram's conversation pictures is drawn as Claude Code's own box instead of raw `| a | b |` lines.

## Worth knowing when you upgrade from 0.9.0

- ⚠️ **Your sessions move into `sessions.db` at the first start.** The move is one verified transaction with a byte-for-byte backup in your profile's `backups\` folder, and `sessions.json` is deleted last; an older Agentmaster started afterwards opens your windows without their Claude tabs, which come back when you return to this build.
- ⚠️ **Notifications are cards now.** Settings → Notifications → Notification style brings back "Windows notification (original)", or Windows' notification with the card's animated icon.
- **Each notification asks for an AI summary.** It waits up to 20 s for a short summary written by Haiku through a hidden `claude -p` on your Claude login; Settings → Notifications → "Write an AI summary on each notification" turns it off.

## Install (nightly)

> ⚠️ **This is a nightly.** It is offered as an automatic update **only** if you enable **Settings → About → "Allow updating to nightly builds (unstable)"**; "Allow updating to pre-release versions" is *not* enough. The stable **0.9.0** stays the default Latest.

**One command (PowerShell)** — installs this nightly (administrator rights not needed; it asks where Agentmaster should live: just for you, for all users of this PC, or as the app package):
```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/Nucs/Agentmaster/agentmaster/tools/Install-Agentmaster.ps1))) -Version 0.9.1-prerelease-nightly
```
Add `-Scope User` (or `Machine` / `Package`) to skip the question, and/or `-Launch` to start it right after.

**Portable (no cert):** download `Agentmaster_0.9.1.0_x64.zip` (or `_arm64`), unzip anywhere, run `Agentmaster.exe`. Its first launch offers a per-user install, or stays portable.

**MSIX bundle (self-signed):** download `Agentmaster.cer` + `Agentmaster_0.9.1.0.msixbundle`, trust the cert once (`Import-Certificate -FilePath Agentmaster.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople`, admin), then `Add-AppxPackage .\Agentmaster_0.9.1.0.msixbundle`.

**Debugging symbols:** the portable zips carry a *public* PDB beside each binary (every function named in a stack trace); `Agentmaster_0.9.1.0_x64_symbols.zip` (or `_arm64`) holds the *full* PDBs, Source-Linked to this release's commit. Extract it into the folder that holds `Agentmaster.exe`, or onto your debugger's symbol path (an MSIX install's folder is read-only).

Runs as **`agentmaster`** / Start menu **Agentmaster**. Upgrading keeps your data (your existing `%USERPROFILE%\.agentmaster` carries over). Requires Windows 10 2004+ (19041), x64 or arm64, with [Claude Code](https://www.anthropic.com/claude-code) (`claude`) — and optionally Codex — on `PATH`. Built on Windows Terminal 1.26 (MIT). Agentmaster is dual-licensed **AGPL-3.0-or-later** + commercial.
