<!-- Agentmaster 0.10.0 release notes — STABLE (replaces 0.9.0 as Latest).
     The owner: "Lets prepare to release" (2026-12-03); picked in the question card: "Stable v0.10.0", the gate
     "Build server -> production" (note: "woker2": the build on the worker2 site), and the commit "HEAD 49db039f0".
     STATUS: DRAFT - not tagged, not published. The gate (2026-12-03, all on build x20261203-1):
       - BUILD x20261203-1: the purged Release x release build of 49db039f0 on worker2 (request r20261203-160302-e45488,
         20.3 min of build; Agentmaster_0.0.1.0_x64.zip 225 MB; m5 tests compiled in 0.8 min).
       - m5 (r20261203-162915-99d00c, a fresh am-base VM, 124 s): 16,804 checks, 3 failures = the known TestTaskbarBadge
         baseline (disc rim pixel, rim alpha, glyph centring; test bugs, memory taskbar-badge-test-failures).
       - e2e (r20261203-163627-9a2bed, the suite of 49db039f0): suites/test_smoke.py + suites/test_cli.py, 2 passed
         (17.7 s + 1.0 s). Its first try (r20261203-162921-4a93a9) never booted: worker2 had NO am-e2e image (the README's
         "e2e makes it when an e2e run needs it" is not what the coordinator does: it fails "image am-e2e has no
         windows.base"); `images.py --site worker2 e2e` made it over am-base in 2.2 min.
       - The production install's dry run (r20261203-163143-3a47a0): every check passed - Release-B, 0.8.0.20, 289
         files = production's 289, TerminalApp.dll bakes 49db039f0. Its first try (r20261203-163033-4fb68b) failed at
         "pwsh.exe ... Exec format error": the WSL VM had lost its WSLInterop binfmt entry (the running Ubuntu distro's
         systemd-binfmt clears the shared table at its boot; microsoft/WSL#8843); re-registered with
         ':WSLInterop:M::MZ::/init:PF' (lasts until Ubuntu's next boot; a permanent fix is Ubuntu's
         /etc/binfmt.d/WSLInterop.conf, not made - the owner's distro).
       - Then `amb install x20261203-1 --instance production --wait-others 30`, for the owner to use the code commits no
         build ever ran before the tag (7c90a1998, 3aefd680e, 3693e5ac2, e9bebffbf, 5baaf6876, 09797fee0, 425b1000e).
     Range: v0.9.0..49db039f0 = 90 commits. Baseline = the last stable 0.9.0. No pre-release since 0.9.0, so nothing
     to merge (release-notes §6); the one release since, v0.9.1-prerelease-nightly (from e9bebffbf, 2026-11-28), is a
     NIGHTLY and invisible to baselines (§2), so everything it shipped is listed here again. The rows are that nightly's
     reviewed rows (its draft am_release_091_nightly_notes.draft.md: 35 What's new + 6 What's fixed over
     v0.9.0..e9bebffbf, its header says which commits each row folds and what it left out), plus the six commits after
     e9bebffbf:
       - 425b1000e (the AI titles' instructions editable in the cog; 10 + 10 example titles for both calls) folded into
         the "AI titles for new sessions" row (the feature is new since 0.9.0);
       - 5baaf6876 (the selected side panel card's 1 px #DCDCDC ring in every state) as a What's fixed row: in 0.9.0 the
         selected card's ring was the state color (SidePanelStyleCardBorder at v0.9.0), which an idle card's gray and a
         running card's blue folder band all but hid;
       - 09797fee0 (Home, ‹ and › centred on a taller tab row) as a What's fixed row about Home ONLY: Home existed in
         0.9.0 with VerticalAlignment="Bottom" (TabRowControl.xaml at v0.9.0), while ‹ › are new since 0.9.0 and their
         row describes them as they end;
       - 19bc0eca1, 7e64d790a, 49db039f0: docs (the nightly's notes archive, CLAUDE.md, MESSAGING.md), left out.
     Reframed as STABLE: the nightly warning, its Install blockquote and every other Agentmaster version are gone (the
     "Worth knowing" heading names no version); Install is the stable variant.
     Publish: gh release edit v0.10.0 -R Nucs/Agentmaster --draft=false --latest --prerelease=false
     Assets: Agentmaster_0.10.0.0.msixbundle, _x64.zip, _arm64.zip, _x64_symbols.zip, _arm64_symbols.zip,
     Agentmaster.cer. -->
## Agentmaster 0.10.0

**0.10.0 is a stable release** and the new default **Latest**. Agentmaster offers it as an update by itself, or install it from the assets below.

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
- **AI titles for new sessions.** A session started from Telegram is named by AI at its first prompt, like your other tabs, and `/retitle` renames a running one; Settings → Tabs & Overlay → TAB TITLES turns it on at the PC and holds the model's instructions.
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
- **The selected side panel card is easy to see.** It wears a thin soft-white ring whatever its state; the line in the state's color it used to wear all but vanished on an idle card or beside a blue folder band.
- **Home sits on the tab row's middle line.** When a two- or three-line tab title makes the row taller, Home stays level with + and ▾ instead of sinking to the row's bottom.
- **📜 All Screen draws tables.** A Markdown table in Telegram's conversation pictures is drawn as Claude Code's own box instead of raw `| a | b |` lines.

## Worth knowing when you upgrade

- ⚠️ **Your sessions move into `sessions.db` at the first start.** The move is one verified transaction with a byte-for-byte backup in your profile's `backups\` folder, and `sessions.json` is deleted last; an older Agentmaster started afterwards opens your windows without their Claude tabs, which come back when you return to this build.
- ⚠️ **Notifications are cards now.** Settings → Notifications → Notification style brings back "Windows notification (original)", or Windows' notification with the card's animated icon.
- **Each notification asks for an AI summary.** It waits up to 20 s for a short summary written by Haiku through a hidden `claude -p` on your Claude login; Settings → Notifications → "Write an AI summary on each notification" turns it off.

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
