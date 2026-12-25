# 22 · The `agentmaster` CLI and the session database (CLI, SDB)

> Conventions and fixtures: [README.md](README.md). Spec: CLI.md (§5 the verbs, §7 targeting, §11 the known gaps);
> SESSIONS_DB.md §16 (what is built), §16.6 (running it by hand), §17 (the user's requirements it does not meet yet).
> Needs F-CORP; the CLI runs in the guest against the test profile (`--profile <dir>` or `AGENTMASTER_PROFILE`), with
> the app running and with it closed.

**What shipped.** The CLI's read-only verbs predate 0.7.7 (`show`, `list`, `sessions`, `tabs`, `windows`, `external`,
`--self`, `--json`); it works with the app up or down. 0.8.0: the **session database** preview — Off by default;
**Shadow** builds it and compares; **On** runs the Sessions page's content search on it and gives the AI search ten
database tools from the next start; the CLI verbs `search`, `sql`, `sessdb`; a stdio MCP server registered by hand.

## Lifecycle model

```text
 CLI: agentmaster <verb> ─► the alias shim (console) ─► agentmaster-cli.exe ─► reads sessions.db · windows/*.json · PEB facts ·
      transcripts · presence heartbeats ─► text or {schemaVersion: 2, profile, …}; exit 0 ok · 1 not found / ambiguous · 2 usage
      (show --wait: 3 timed out · 4 needs the user · 5 no claude · 6 the turn failed)
 DB:  Off ─► Shadow (built in the background; [sessdb-diff] beside today's search) ─► On (the page's content phase; the AI search's tools at the next start)
      agentmaster-sessiondb.exe per profile (pipe; idle exit 10 min) ◄─ the app's refresh tick (5 s: changed sessions upserted)
                                                                      ◄─ agentmaster search / sql / sessdb ◄─ an MCP client (`… mcp`)
```

---

### CLI-01 · The fleet from a shell, app up or down

> **Since** ≤ 0.7.7 · **P1** · **Needs** mock, F-S2, F-W2 · **Spec** CLI.md §5, §6

**Phases**
1. **App up.** *Do:* `agentmaster sessions --json`, `tabs --json`, `windows`, `list`, `show <title> --tail 4`. *Expect:* exit 0;
   the envelope `{schemaVersion: 2, profile, …}`; every open session with its `state` (the one its card on the board shows),
   folder, pid, model; `tabs` in strip order per window, each window `open` or not; `show` with identity, state, the last 4
   messages, the queue and the runner mode.
2. **`--self`.** *Do:* from a shell tab inside Agentmaster (`agentmaster show --self`) and from a Claude session's Bash tool
   (`[[mock bash "agentmaster show --self --json"; reply "x"]]`). *Expect:* the calling tab's own session.
3. **App down.** *Do:* quit; repeat phase 1. *Expect:* the same sessions (from disk), states derived from transcripts and
   heartbeats; exit 0.
4. **Errors.** *Expect:* an unknown ref → exit 1; an ambiguous ref → exit 1 listing the candidates; a bad flag, a bad value
   (`sessions --state foo`, `show x --tail abc`), a flag the verb does not read (`tabs --state idle`) and a profile folder that is
   not there → exit 2 with one line on stderr, and nothing created.

**Edge cases**
- **E1 `agentmaster --help` as the first token** (CLI.md §2c): `--help`, `-h`, `-?`, `/?`, `--version`, `-v`, `help` and `version`
  first are answered by the CLI for every caller that reads text (Git Bash, Python's subprocess, a redirect, a console without
  handles): assert the usage (or `agentmaster-cli schema 2`, then the app's version line), exit 0, and no window and no
  dialog. Only a caller with no console and no handles (the Run box) still gets the app's box — not run on the
  workstation, it shows on the user's screen. `-H` and `nt --help` stay the app's; `--archived sessions` is a CLI call.
- **E2 A session whose claude works on in a background shell** → Running, as on its card; `show --wait` on it ends (its turn has).
- **E3 "Waiting for you"** → `state` WaitingForInput until the tab is looked at, then Idle; `derivedState` says Idle to both.
- **E4 Hebrew titles** → printed correctly in a UTF-8 console, and in PowerShell through `--json | ConvertFrom-Json`.
- **E5 A turn that died on an API error** (`[[mock error 529]]`) → `state` Error with `errorMessage`; `show --wait` exits 6.
- **E6 A verb in quotes, in capitals, after `--profile`; a typo** (CLI.md §2d; from Python: `CreateProcess` with the raw line
  `agentmaster.exe "show" "--self" "--json"`) → the CLI's answer, or `unknown verb` with exit 2, and never a window. Count the
  app's windows before and after: until 2026-12-25 each such call opened one, with exit code 0.
- **E7 Two sessions with one title, one of them open** → `show <title>` shows the open one, and stderr says so.

---

### CLI-02 · The CLI targets the right install

> **Since** ≤ 0.7.7 · **P2** · **Needs** the release and dev identities both installed (or two profiles) · **Spec** CLI.md §7, §11

**Phases**
1. **By alias.** `agentmaster sessions` → the release profile; `agentmasterdev sessions` → the dev profile.
2. **Cross-target.** `agentmaster sessions --instance dev` → the dev profile.
3. **An unpackaged install on PATH.** *Do:* a per-user or all-users install whose folder is on PATH beside (or instead of)
   the package; from Git Bash and from Python's subprocess run `agentmaster sessions --json`. *Expect:* the CLI's answer
   and exit code; the app NEVER starts (no window, no "profile in use" dialog): the name finds `Agentmaster.exe`, whose first
   step hands a CLI call to the `agentmaster-cli.exe` beside it (CLI.md §2a, 4950ece21; before it a second app started).
4. **The same from PowerShell.** *Do:* `$o = agentmaster sessions --json; $LASTEXITCODE`. *Expect:* the JSON in `$o` and 0: the name
   finds the zip's `agentmaster.com`, a console program (since 2026-12-25). In a copy without that file both are empty, since
   PowerShell does not wait for a GUI program; there `agentmaster-cli <verb>` works.

**Known defects (expected failures until fixed)**
- **CLI-K1 The dev alias fails on every real verb** (`0xC0000409` in `exit()`, the Debug build's Control Flow Guard table;
  CLI.md §11, 2026-10-09). Expected: exit 0 with the output.
- **CLI-K2 An unpackaged release CLI with no inherited `AGENTMASTER_PROFILE` reads the DEV profile** (the project defined
  `AGENTMASTER_DEV` for every configuration; CLI.md §11) — so a per-user install's `agentmaster-cli.exe` run from a plain
  shell answers from `~/.agentmaster-dev`, and creates it. Expected: the install's own profile. Fixed by 4950ece21 (the
  define only for a non-Release identity). Proved by `e2e/suites/test_cli.py::test_a_plain_shell_reads_the_installs_own_profile`
  (`needs_fix("CLI-K2")`: the guest's install folder, `sessions --json` with no `AGENTMASTER_PROFILE`, the envelope's
  `profile` is `%USERPROFILE%\.agentmaster`, never `.agentmaster-dev`). ⚠ The test needs a RELEASE-identity build:
  a dev-identity build's CLI carries `AGENTMASTER_DEV` by design (the fix keeps it for non-Release identities) and
  reads `.agentmaster-dev`, so the test fails there (the build server's `w20261113-4`, Release configuration with
  the dev identity, 2026-11-13). The test does not skip itself on a dev build yet.
- **CLI-K3–K6** (the owner's report of 2026-12-25, then a QA on a clean desktop; CLI.md §2d, §11): a verb in quotes, in capitals or
  after `--profile`, and a typo, opened a window (K3) · the CLI's state was not the app's: Waiting for you, an API error and
  background work read Idle, and `--wait` answered 0 for a failed turn (K4) · wrong values were read as "no filter", and
  `--profile <typo>` made the folder (K5) · in an unpackaged install PowerShell captured nothing (K6). Fixed in code
  2026-12-25; each has a `needs_fix` test in `test_cli.py`, written and never run.

---

### SDB-01 · Shadow builds the database and compares

> **Since** 0.8.0 · **P2** · **Needs** F-CORP (≈ 300 sessions, so a cold build takes minutes, not the 37 min of 11 GB) · **Spec** SESSIONS_DB.md §16

**Phases**
1. **Off by default.** *Expect:* no `agentmaster-sessiondb.exe` process; no `<profile>\sessiondb\sessions.duckdb`.
2. **Shadow.** *Do:* ⚙ → Sessions → SESSION DATABASE → Shadow; Save. *Expect:* the service copied to
   `<profile>\sessiondb\bin` (with `duckdb.dll`) and started; the cold build runs in the background (the UI stays
   responsive); [LOG] `<profile>\sessiondb\sessiondb.log` `[sessdb]` progress.
3. **Compare.** *Do:* search the Sessions page for 10 words. *Expect:* the page's results exactly as with Off; hooks.log
   `[sessdb-diff]` lines with no missing or extra session (or each difference explained).

---

### SDB-02 · On: the page and the AI search use the database

> **Since** 0.8.0 · **P2** · **Needs** SDB-01's database, mock (for the AI search) · **Spec** SESSIONS_DB.md §16.3

**Phases**
1. **On.** *Do:* switch to On; Save; restart (the AI search takes the mode at start). *Expect:* the page's content phase
   answered by the database (faster on a large corpus); the fast phase unchanged.
2. **The AI search's tools.** *Expect:* [MOCK] the harness's tool list holds the ten `mcp__agentmaster__*` tools (not the page
   search's); a scripted `mcp__agentmaster__search` call returns rows; `show` resolves the database's short ids.

**Edge cases**
- **E1 The service missing beside the app** (a layout without `duckdb.dll`) → the AI search falls back to the page search
  (logged); the page keeps its own search.

---

### SDB-03 · The database from a shell, and staying current

> **Since** 0.8.0 · **P2** · **Needs** SDB-01's database, mock · **Spec** SESSIONS_DB.md §16.6; CLI.md §5

**Phases**
1. **Search.** `agentmaster search tab drag crash` → ranked sessions with snippets.
2. **SQL.** `agentmaster sql "SELECT count(*) FROM v_sessions"` → the count; a statement over the 2.5 s deadline → cancelled
   with a message.
3. **Status.** `agentmaster sessdb status` → the version, the file, the refresh state; `resync` → a sweep; `stop` → the
   service exits; the next `search` starts it again.
4. **Fresh text.** *Do:* a new turn whose reply holds a unique word (`[[mock reply "zebracornet"]]`). *Expect:* `agentmaster
   search zebracornet` finds the session within the refresh period + a merge (≤ ~10 s).
5. **Idle exit.** *Expect:* with no client for 10 minutes the service exits.

**Edge cases**
- **E1 A transcript deleted from disk** → still searchable, marked deleted (`transcript_present` false).
- **E2 The one-shot modes against a profile whose service runs** → never (they open the file themselves); the CLI goes through
  the service.

---

### SDB-04 · The MCP server

> **Since** 0.8.0 · **P2** · **Needs** SDB-01's database, mock · **Spec** SESSIONS_DB.md §16.2 (D6)

**Phases**
1. **Register by hand.** `claude mcp add --scope user agentmaster -- "<profile>\sessiondb\bin\agentmaster-sessiondb.exe" mcp`.
2. **Use it.** *Do:* in a session `[[mock tool mcp__agentmaster__search {"query": "tab drag crash"}; reply "found"]]`. *Expect:*
   the tool result lists sessions ([MOCK] `expect`).
