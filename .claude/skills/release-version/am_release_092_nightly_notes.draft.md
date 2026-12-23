<!-- Agentmaster 0.9.2-prerelease-nightly release notes — NIGHTLY (the tier BELOW pre-release).
     The owner: "Lets do another nightly release, go" (2026-12-06), after v0.9.1-prerelease-nightly: the same scheme as
     that cut (the owner's picks of 2026-11-28) - the next patch number, HEAD, GitHub CI as the gate - taken without a
     new question, as "go" asked.
     RELEASED 2026-12-06 07:49:28Z as a NIGHTLY pre-release, from 8002fd79e (tag object e6667c901):
     https://github.com/Nucs/Agentmaster/releases/tag/v0.9.2-prerelease-nightly (release id 470997476; the stable
     0.9.0 stays Latest - `releases/latest` answered v0.9.0 after the publish). release.yml run 47622527446: prep,
     build arm64 (07:22:19-07:46:57Z), build x64 (07:22:19-07:47:14Z), bundle, release all green, ~26 min - QuickJS-ng's
     new vcpkg port built for both. Published once the release run's own from-scratch builds were green, without
     waiting for ci.yml's duplicate x64 build, which then passed too (run 47622524316, 07:22:11-07:52:30Z). Assets checked on the draft: exactly the six names - msixbundle
     64,498,017 B, x64.zip 46,887,649 B, arm64.zip 48,354,871 B, x64_symbols.zip 198,127,485 B, arm64_symbols.zip
     202,896,653 B, Agentmaster.cer 768 B; the x64 zip's files all under agentmaster-0.9.2.0/, .am-version 0.9.2.0,
     TerminalApp.dll baking 8002fd79e, 16 public PDBs; the x64 symbols zip 16 full PDBs. The body below was applied to
     the draft, read back byte-identical, then published with --draft=false --prerelease --latest=false.
     Range: v0.9.1-prerelease-nightly..8002fd79e = 63 commits: 39 user-facing (feat / fix / perf) as the rows below,
     and 24 internal left out - 16 docs, 1 test, the swap and amb-install fixes for this PC's deploys (75441456f,
     40d6fbd30, fb3a958b2, c03c26135), 44323d3ac (a release package registered from a layout folder is off the
     updater's channel: only swap / amb installs), and two tools-only measurements (2b8e9a223, d4960f873). Folded
     into their rows: efe2e64ee / 3a2186047 / 1d747e943 (the virtualized transcript), 491762a83 (highlighting in
     place), 3abca8659 (Keep Awake's engine), 865f46923 (the funnel's remembered sections, into NOT), 9f04969ff (a
     fix of 5f2fac25a, which no release carried), 86a05416e / c06babcba / 3d348e009 / f35cfa538 / 5a5f6f153 / c01eee655
     / 4d300c094 / c588416a2 / c82f9875d / 5f2fac25a (the UI thread and per-tab rows). Baseline = the previous release
     of ANY kind = the 0.9.1 nightly (release-notes §2).
     RELEASED from 8002fd79e = origin/agentmaster after pushing the 63 unpushed commits (e9bebffbf..8002fd79e, a
     fast-forward; 19bc0eca1, the 0.9.1 notes archive, among them). Private-data scan of those 63 before the push: no
     private value; the only LAN addresses were worker ones already public (in 19bc0eca1); the only e-mail addresses
     the author's SPDX header and highlight.js's author in its vendored license.
     Gate: none built on this PC or the build server; release.yml run 47622527446 (x64 + arm64 from scratch) and
     ci.yml run 47622524316 (x64 from scratch) on the same commit. New since the last cut and never built anywhere
     before these runs: QuickJS-ng + highlight.js (378036c7d, a new vcpkg port), Keep Awake, the folder gate, the
     virtualized transcript and Agent Manager page, the background-work wake. The engine harness was not run.
     NIGHTLY mechanics: the tag CONTAINS "nightly" -> release.yml strips the suffix to digits for the MSIX Identity
     Version (ver4 0.9.2.0, so the ASSET NAMES carry no suffix) and marks the release prerelease; offered only to
     users with Settings -> About -> "Allow updating to nightly builds (unstable)" on.
     Publish: gh release edit v0.9.2-prerelease-nightly -R Nucs/Agentmaster --draft=false --prerelease --latest=false
       (NEVER --latest; the stable 0.9.0 stays Latest).
     Assets: Agentmaster_0.9.2.0.msixbundle, _x64.zip, _arm64.zip, _x64_symbols.zip, _arm64_symbols.zip,
     Agentmaster.cer. -->
## Agentmaster 0.9.2-prerelease-nightly (nightly)

> ⚠️ **NIGHTLY build** — an unstable development version. It may have memory leaks, CPU issues, and crashes. Install it only to help test, and be willing to have your work interrupted.

Nightlies are **not** offered to pre-release users: enable **Settings → About → "Allow updating to nightly builds (unstable)"** (a warning confirm gates it), or install from the assets below. The stable **0.9.0** remains Latest for everyone else.

## What's new

- **Code is highlighted in the transcript.** Every code block and every Diff card is colored in highlight.js's 192 languages on a thread of its own, JetBrains Rider Dark by default with seven more themes in the header's palette menu.
- **The Diff tab's outline follows the page.** The turn that fills the screen is lit in the outline and glides into view, its sync button turns that off, and the line between the outline and the page drags to resize it.
- **Temporary files read `temp/` in the Diff tab.** A file in a session's scratchpad or under `%TEMP%` is named `temp/…`, and the outline's temp button hides their cards.
- **A bigger transcript card.** It opens at 94 % × 84 % of the window, 10 % more area, centered as before.
- **Keep Awake for the whole app.** The side panel's ⋯ menu and the ▾ menu have a Keep awake row (Off, Always, While running): one mode for every window, shown on each Agent Manager page too.
- **NOT filters in the side panel.** Every filter has a ⊘ twin that leaves out what its pick keeps (beside each funnel row, in a card's or tab's Filter menu, on a stats circle's right-click), and the funnel's sections remember whether they are open.
- **A soft-white ring marks the selected card.** The selected side panel card wears a 1 px soft-white ring whatever its state, instead of its state's color.
- **Your own AI title instructions.** The naming model's instructions for a new session and for Telegram's `/retitle` are yours to edit in Settings → Tabs & Overlay → TAB TITLES, and both take their style from the folder's titles and other open tabs.
- **Park long-quiet sessions when RAM runs low.** Off by default: Settings → Behavior → MEMORY parks the tab quiet the longest (at least 24 hours) one a minute while the PC's free RAM is under the line you set.
- **A start in a folder that is gone asks first.** Choose the folder… moves the session to its folder's new place, Start anyway starts as before, and Cancel leaves it; nothing starts there by itself.
- **Background work a restart stopped is resumed.** A session whose last turn waited on an agent or a shell that a restart ended is sent "Resume", with what stopped explained to the model.

## What's fixed

- **Huge transcripts open in seconds.** Every transcript view builds only what is near the screen, one parse serves every tab, and the wrap toggle re-lays a few screens; a big session's Diff tab took minutes, and its close froze every window.
- **The Agent Manager page opens at once.** It keeps only the cards and rows near the screen and edits them in place, where a Home click on a big fleet froze every window for seconds.
- **Reopening windows no longer freezes them.** A reopened window makes its focused tab first and the rest in small slices that keep the app responsive.
- **Less memory and UI work per tab.** A dormant tab holds no copy of the environment and makes its menu and badge only when first used, and tab switches, mouse moves, log lines and idle ticks cost the UI thread far less.
- **Summaries cost only what is new.** A growing transcript's summary reads only its new lines (32 ms instead of 11–20 s at 464 MB), and hidden summary panels sleep.
- **Telegram saves only what changed.** The bot's state lives in `state.db`, so a save writes only the changed topics instead of the whole 1.1 MB file every few seconds; `state.json` stays as the copy older builds read.
- **Busy sessions continue after any restart.** A session mid-turn when Agentmaster went down is still started by a later start when the one in between never started it, and a turn that waited days on a question now continues.
- **Windows come back at their size.** A window reopens at its last normal size and place; it used to lose the side panel's width at each restart.
- **Hovering a just-closed session's card no longer crashes.** The side panel card of a session closed a moment earlier is safe to hover.
- **‹, › and Home stay level with +.** They sit on the tab row's middle line when a two- or three-line title makes the row taller.

## Worth knowing when you upgrade from 0.9.1-prerelease-nightly

- ⚠️ **A session may be sent "Resume" after a restart.** It happens only when its last turn waited on background work the restart ended; Settings → Sessions → "Wake a session whose background work a restart stopped" turns it off.
- **Upgrading from 0.9.0?** The 0.9.1 nightly's warnings apply too: the first start moves your sessions into `sessions.db`, notifications are cards by default, and each notification asks for an AI summary.

## Install (nightly)

> ⚠️ **This is a nightly.** It is offered as an automatic update **only** if you enable **Settings → About → "Allow updating to nightly builds (unstable)"**; "Allow updating to pre-release versions" is *not* enough. The stable **0.9.0** stays the default Latest.

**One command (PowerShell)** — installs this nightly (administrator rights not needed; it asks where Agentmaster should live: just for you, for all users of this PC, or as the app package):
```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/Nucs/Agentmaster/agentmaster/tools/Install-Agentmaster.ps1))) -Version 0.9.2-prerelease-nightly
```
Add `-Scope User` (or `Machine` / `Package`) to skip the question, and/or `-Launch` to start it right after.

**Portable (no cert):** download `Agentmaster_0.9.2.0_x64.zip` (or `_arm64`), unzip anywhere, run `Agentmaster.exe`. Its first launch offers a per-user install, or stays portable.

**MSIX bundle (self-signed):** download `Agentmaster.cer` + `Agentmaster_0.9.2.0.msixbundle`, trust the cert once (`Import-Certificate -FilePath Agentmaster.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople`, admin), then `Add-AppxPackage .\Agentmaster_0.9.2.0.msixbundle`.

**Debugging symbols:** the portable zips carry a *public* PDB beside each binary (every function named in a stack trace); `Agentmaster_0.9.2.0_x64_symbols.zip` (or `_arm64`) holds the *full* PDBs, Source-Linked to this release's commit. Extract it into the folder that holds `Agentmaster.exe`, or onto your debugger's symbol path (an MSIX install's folder is read-only).

Runs as **`agentmaster`** / Start menu **Agentmaster**. Upgrading keeps your data (your existing `%USERPROFILE%\.agentmaster` carries over). Requires Windows 10 2004+ (19041), x64 or arm64, with [Claude Code](https://www.anthropic.com/claude-code) (`claude`) — and optionally Codex — on `PATH`. Built on Windows Terminal 1.26 (MIT). Agentmaster is dual-licensed **AGPL-3.0-or-later** + commercial.
