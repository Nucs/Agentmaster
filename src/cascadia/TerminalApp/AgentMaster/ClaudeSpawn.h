// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the recipe for launching a Claude Code session wired for hooks.
//
// A session is a real `claude.exe` on a ConPTY (DESIGN §5). To make it observable without
// screen-scraping, every spawn:
//   * gets a fresh UUID used as BOTH Claude's --session-id AND our CCMGR_SESSION_ID env,
//     so hook payloads correlate back to the SessionRegistry record (HOOKS.md);
//   * points `claude --settings <file>` at a shared hooks config that forwards the events
//     we consume to a PowerShell forwarder, which posts a flat wire line (HookWire.h) to
//     our named pipe (CCMGR_HOOK_PIPE).
//
// The hooks config + forwarder are identical for every session (session id and pipe come
// from the environment at runtime), so they are materialized once into the app state dir.
//
// The string-building helpers are pure and unit-tested; only Materialize*/BuildClaudeSpawn
// touch the filesystem / OS.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "DraftCarry.h" // DraftCarryPlan / PasteJournalEntry (the §11 journal-aware draft resolver's verdict + input)
#include "PendingPaste.h" // DraftPasteExpansion (the §10 restore re-fill's whole-draft expansion verdict)
#include "SessionModels.h" // AppSettings (spawn reads the Claude-session settings)

namespace Agentmaster
{
    // Agentmaster (PRESETS, LaunchPresets.h): what one launch adds to the plain spawn — the settings file's
    // env block, --model / --effort / --append-system-prompt / extra arguments, and the process env (the
    // AM_PRESET stamp + the one-hop key variable). Forward-declared so this widely included header does
    // not pull Json.h; ClaudeSpawn.cpp includes the definition.
    struct CompiledClaudeLaunch;

    struct ClaudeSpawnSpec
    {
        std::wstring sessionId; // lowercase hyphenated UUID (== --session-id == CCMGR_SESSION_ID)
        std::wstring commandline; // e.g. claude --dangerously-skip-permissions --settings "<file>" --session-id <uuid>
        std::wstring workingDir; // the M axis
        std::wstring title; // display title
        std::wstring pipeName; // \\.\pipe\agentmaster.<pid>
        std::wstring settingsPath; // materialized hooks settings file (backslash form) — a preset's launch settings file when it needs one
        std::wstring forwarderPath; // materialized forwarder script (backslash form)
        std::vector<std::pair<std::wstring, std::wstring>> env; // child env overrides (a preset's token variable rides here: never log it)
        // Agentmaster (PRESETS): the process variable holding a provider key for ONE hop ("" = none).
        // Pass it to BuildPwshHostedCommandline, which moves it into ANTHROPIC_AUTH_TOKEN for the claude
        // call only — forgetting it leaves the key out of claude's env, and the launch fails with 401.
        std::wstring authTokenEnv;
        std::wstring presetId; // Agentmaster (PRESETS): the preset this launch compiled ("" = none) — for the [spawn] log line
        // Agentmaster (OBSERVER.md §21): non-empty when this spec ATTACHES to the live Claude Code background job of that id
        // instead of resuming the conversation (BuildClaudeSpawn / BuildClaudeRestartSpec ask SetBackgroundJobLookup's lookup
        // whenever they would resume): `commandline` is then `<claude> attach <job>` (BuildClaudeAttachCommandline), which
        // runs NO conversation of its own — the job keeps running the turns and firing the hooks. The launch seams read it to
        // leave the conversation's live state alone (no restore normalization, no API-error rewind, no draft re-typing: the
        // job's own input box is shown as it is). "" for every other spec.
        std::wstring attachJobId;
    };

    // --- pure helpers (no filesystem / OS state) ---

    // Escape a string for embedding inside a JSON string literal.
    std::wstring JsonEscape(std::wstring_view s);

    // The PowerShell forwarder script content. Static across sessions of ONE profile: it reads
    // CCMGR_SESSION_ID + CCMGR_HOOK_PIPE from the environment and the hook JSON from stdin,
    // then writes one wire line to the pipe. `-Event <Name>` selects the event. `stateDir` (the
    // ACTIVE profile dir) is baked into the bridge-discovery fallback (<stateDir>\bridge.json) —
    // each profile runs its own engine + pipe, so a fixed ~/.agentmaster path would route a
    // dev-profile session's hooks to the release instance's bridge. The line carries all TEN
    // HookWire.h fields, the tenth being the payload discriminator (SessionStart `source`,
    // Pre/PostCompact `trigger`, SessionEnd `reason`), validated to SanitizeWireSource's exact rule
    // (else empty) — the compaction window depends on it (HookEvents.h / HOOKS.md "Compaction").
    // The Stop question flag comes from the payload's `last_assistant_message` (Claude Code >= 2.1.47)
    // and falls back to scanning the transcript's last 60 lines only when the field is absent, so a
    // modern Stop hook never re-reads the transcript (HOOKS.md "Hook invocation").
    std::wstring BuildForwarderScript(const std::wstring& stateDir);

    /// <summary>
    /// The QUESTION HOOK helper (INTERACTIVE_TOOLS.md §6, MESSAGING.md §21.30), written to &lt;profile&gt;\agentmaster-ask.ps1
    /// beside the forwarder: the PermissionRequest hook of an AskUserQuestion dialog. It reads the hook payload (UTF-8, from the
    /// raw stdin stream), leaves at once with NO output for a subagent's dialog (Claude Code shows a subagent's dialog only
    /// after its hooks answer), for any other tool, or when Agentmaster's pipe cannot be found; else it sends ONE request line,
    /// {"v":1,"hookPid":…,"claudePid":0,"payload":&lt;the payload as claude wrote it&gt;}, over the ASK pipe (the hook pipe's name
    /// + ".ask", discovered like the forwarder's: CCMGR_HOOK_PIPE, else &lt;profile&gt;\bridge.json) and blocks on one reply
    /// line. A decision line is printed to stdout as UTF-8 bytes (Claude Code then takes it as the dialog's answer); "{}", a
    /// broken pipe, its parent claude's exit (checked every 2 s — Claude Code does not end a hook whose dialog the PC answered)
    /// or 24 h print nothing. Every path exits 0: the PC dialog is never blocked, and any failure leaves it to the PC.
    /// Pure-ASCII script; MaterializeSharedHookFiles writes it with a UTF-8 BOM (the forwarder's reason: a non-ASCII profile path).
    /// </summary>
    /// <remarks>
    /// Measured (2026-10-19, Windows PowerShell 5.1, three helpers each time): the request reached the engine ~2.0 s after the
    /// host started while the parent lookup (Win32_Process, ~1.7 s of it) came first; with the request FIRST and the lookup after
    /// it (claudePid is 0), 0.41–0.47 s. A waiting helper holds ~93 MB of working set, ~72 MB private (one per open question
    /// while the bot runs); a release ends it in ~0.04 s with no output, and its parent's end in ~0.5 s.
    /// </remarks>
    /// <param name="stateDir">The ACTIVE profile directory (the bridge.json fallback and the drop log live there).</param>
    /// <returns>The script.</returns>
    /// <exception cref="std::bad_alloc">If the script cannot be allocated.</exception>
    std::wstring BuildAskHookScript(const std::wstring& stateDir);

    /// <summary>
    /// The question hook's `timeout` (seconds): one day. Claude Code's schema puts no upper limit on a command hook's timeout
    /// (`positive().optional()`, 2.1.291), and the helper waits as long as the dialog is open (the phone may answer hours
    /// later); after a day the dialog stays with the PC. Well under JavaScript's 24.8-day timer cap.
    /// </summary>
    inline constexpr int kAskHookTimeoutSeconds = 86400;

    // Agentmaster (HOOKS.md "Hook invocation"): the per-hook `timeout` (seconds) every forwarder hook
    // carries, except SessionEnd (below). Without it Claude applies its own default (10 minutes on
    // 2.1.2xx), so a forwarder wedged on a dead pipe could stall a turn that long; the forwarder's
    // own worst case is a PowerShell start plus its bounded 1 s pipe connect, so 10 s is generous.
    inline constexpr int kHookForwarderTimeoutSeconds = 10;

    // Agentmaster (HOOKS.md "Hook invocation"): the SessionEnd forwarder's `timeout` (seconds). Claude
    // (>= 2.1.74) gives the whole SessionEnd phase only 1.5 s unless a SessionEnd hook declares a
    // longer `timeout` (it then takes the largest, capped at 60 s). 1.5 s is less than a Git-Bash-
    // hosted PowerShell start under load, which is exactly how SessionEnd deliveries were cancelled
    // mid-flight ("hooks at end go till timeout"). 5 s covers a loaded machine.
    // ⚠ The budget is SHARED: it also becomes the ceiling for the user's OWN SessionEnd hooks, so a
    // slow hook of theirs can now delay claude's exit by up to this long (it used to be cut at 1.5 s).
    inline constexpr int kSessionEndHookTimeoutSeconds = 5;

    // Agentmaster (HOOKS.md "Hook invocation"): the four-part version stamped into a native claude.exe's
    // PE VERSIONINFO (FileVersion), e.g. 2.1.282.0. Read by ReadClaudeFileVersion.
    struct ClaudeFileVersion
    {
        uint32_t major{}; // the "2" of 2.1.282
        uint32_t minor{}; // the "1" of 2.1.282
        uint32_t build{}; // the "282" of 2.1.282 (Claude Code's patch number)
        uint32_t revision{}; // the 4th PE component (0 in every release so far)
    };

    // PURE: can this Claude Code version run EXEC-FORM hooks — a command hook with an `args` array,
    // spawned directly with no shell? Added in Claude Code 2.1.139 (CHANGELOG: "Added hook `args:
    // string[]` field (exec form) that spawns the command directly without a shell"). An older claude
    // does not know `args`, would run `command` through its shell with NO arguments, and the forwarder
    // would never see its -File. So the settings builder emits exec form only when this is true.
    //   v — the claude.exe FileVersion (ReadClaudeFileVersion).
    // Returns true iff v >= 2.1.139 (major/minor/build compared in that order; revision ignored).
    // Never throws.
    bool ClaudeVersionSupportsExecFormHooks(const ClaudeFileVersion& v) noexcept;

    // Read the FileVersion out of an executable's PE VERSIONINFO resource (GetFileVersionInfoW). Used on
    // the resolved native claude.exe, which stamps its release version there (2.1.282 -> 2.1.282.0). It
    // maps the file as a data image, never runs it, and costs ~1 ms even on the 240 MB binary.
    //   exePath — full path of the executable (a claude.exe from ResolveClaudeExe).
    // Returns nullopt when the path is empty, the file is missing, or it carries no VERSIONINFO (a
    // shimmed or custom build). The caller then treats the version as unknown and keeps the classic
    // shell-form hooks. Never throws (Win32 only; the buffer allocation is guarded).
    std::optional<ClaudeFileVersion> ReadClaudeFileVersion(std::wstring_view exePath);

    // The PowerShell host EXEC-FORM hooks spawn directly: Windows PowerShell 5.1 (<System32>\
    // WindowsPowerShell\v1.0\powershell.exe, always present on Windows 10/11 and measured the quickest
    // and steadiest start for the forwarder: ~0.21-0.40 s vs pwsh 7's ~0.29-0.69 s), falling back to
    // FindPowerShell7's pick when System32's copy is missing.
    // Returns a full path, or "" when no PowerShell exists at all (the caller then keeps shell form).
    // Never throws.
    std::wstring ResolveHookHostExe();

    // Decide how the shared hooks file invokes the forwarder for sessions launched with `claudeExePath`:
    // returns the PowerShell host to spawn directly (EXEC FORM — no shell, so no Git Bash and none of
    // the user's BASH_ENV start-up; see HOOKS.md "Hook invocation"), or "" for the classic shell form.
    // Exec form needs a readable claude version >= 2.1.139 AND a PowerShell host; anything unknown
    // stays on shell form, which every Claude Code version runs. The version read is cached per
    // (path, size, last-write time), so the per-spawn call is a single attribute read after the first.
    //   claudeExePath — the native claude.exe the session will run (Engine::claudeExePath); "" => shell form.
    // Returns the host path or "". Thread-safe (the cache is mutex-guarded). Never throws.
    std::wstring SelectHookExecHost(std::wstring_view claudeExePath);

    // The Claude settings JSON: always wires each consumed hook event to the forwarder (SessionStart,
    // UserPromptSubmit, Notification, Stop, SubagentStop, PreCompact, PostCompact, SessionEnd), and
    // additionally carries the optional Claude-session settings the user sets via the cog:
    //   * model              -> emits "model": "<v>"            (only when non-empty)
    //   * includeCoAuthoredBy -> emits "includeCoAuthoredBy": false (only when false)
    //   * skipPermissions    -> when FALSE, emits "permissions": { "defaultMode": "default" }
    //                           (the "other variation"; when TRUE the CLI flag handles bypass)
    // HOW each hook runs (HOOKS.md "Hook invocation"):
    //   * execHost non-empty -> EXEC FORM: `"command": "<execHost>", "args": [-NoProfile,
    //     -NonInteractive, -ExecutionPolicy, Bypass, -File, <forwarder>, -Event, <Event>]`. Claude spawns
    //     PowerShell directly. With no shell there is no Git Bash, and none of the user's BASH_ENV
    //     start-up that measured 0.2-0.7 s warm and 6-15 s on its cache rebuild (the 11.6 s SessionStart /
    //     15.3 s Stop records). Only for claude >= 2.1.139 (SelectHookExecHost decides).
    //   * execHost empty     -> SHELL FORM: `"command": "powershell -NoProfile -ExecutionPolicy Bypass
    //     -File \"<forwarder>\" -Event <Event>"`, byte-identical to the pre-exec-form file apart from the
    //     timeout below. Every Claude Code version understands it.
    //   * both forms carry `"timeout"`: kHookForwarderTimeoutSeconds, and kSessionEndHookTimeoutSeconds
    //     for SessionEnd (which lifts claude's 1.5 s SessionEnd budget).
    //   * askScriptPath non-empty AND exec form -> a NINTH entry, `"PermissionRequest": [{ "matcher": "AskUserQuestion",
    //     "hooks": [{ "type": "command", "command": "<execHost>", "args": [-NoProfile, -NonInteractive, -ExecutionPolicy,
    //     Bypass, -File, <askScriptPath>], "timeout": kAskHookTimeoutSeconds }] }]` — the question hook (BuildAskHookScript;
    //     INTERACTIVE_TOOLS.md §6). Exec form only: the hook is new, so no claude that predates exec form needs it, and its
    //     answer path is only measured on 2.1.291. Empty (the default) = the eight-event file, byte for byte as before.
    // `forwarderPath` should already be in a JSON-friendly (forward-slash) form; `execHost` may use
    // backslashes (it is JSON-escaped). Pure. Never throws (beyond std::bad_alloc).
    std::wstring BuildHooksSettingsJson(std::wstring_view forwarderPath, std::wstring_view model, bool includeCoAuthoredBy, bool skipPermissions, std::wstring_view execHost = {}, std::wstring_view askScriptPath = {});

    // Assemble the claude command line. `settingsPath` should be forward-slash form.
    // `skipPermissions` ON => prepend --dangerously-skip-permissions (the app gates risk via
    // its own Approval Policy, and `bypassPermissions` mode also skips the startup "trust this
    // folder" dialog that would otherwise wedge an unattended ConPTY session). OFF => no flag
    // (BuildHooksSettingsJson then carries permissions.defaultMode:"default" instead).
    // resume=false: claude [--dangerously-skip-permissions] --settings "<f>" --session-id <id>
    // resume=true : claude [--dangerously-skip-permissions] --resume <id> --settings "<f>"
    // forkFromSessionId set (Agentmaster): claude [..] --resume <forkFrom> --fork-session --session-id
    //   <id> --settings "<f>" — branch an existing conversation into a NEW id (`id`), leaving the
    //   SOURCE transcript untouched (no two-writers-on-one-.jsonl). Overrides the resume/fresh forms.
    // claudeLauncher (Agentmaster): the REAL claude launcher as a FULL PATH (from ResolveRealClaude at
    //   engine init, BEFORE the shim dir is on PATH so it is never our shim). The programmatic spawn
    //   runs through ConPTY's CreateProcessW, which appends only ".exe" and IGNORES PATHEXT — so a bare
    //   `claude` token misses the npm `claude.cmd` and fails with 0x80070002 (ERROR_FILE_NOT_FOUND).
    //   Given a launcher we emit its full path: a .exe as the (quoted) leading token; a .cmd/.bat
    //   wrapped in `cmd /c` (CreateProcessW cannot execute a batch file directly). Empty => the bare
    //   `claude` token (back-compat, and the not-found path that surfaces the error to the user).
    // modelOverride (Agentmaster, launch-model picker): non-empty => append ` --model <id>` — the
    //   per-LAUNCH model picked from an "Open New Session Here" submenu. A CLI flag outranks the
    //   shared settings file, so this overrides the cog's global `model` for THIS session only;
    //   the Fleet Observer reads it back off the live commandline (ReadClaudeFacts), so the card /
    //   overlay `model·effort` adornment shows the pick with no extra plumbing. Quoted iff it
    //   contains whitespace. Empty => no flag (exactly the pre-picker commandline).
    // initialPrompt (Agentmaster, COMMANDS.md — the /handover successor): non-empty => append it as
    //   the trailing POSITIONAL prompt argument (`claude [flags] "<prompt>"`), which claude submits
    //   as the session's FIRST turn on startup — the zero-race way to hand a new session its opening
    //   message (no stdin injection, no TUI-init Enter-eaten window; the prompt fires a real
    //   UserPromptSubmit hook, so state/record ride the normal push path). PS-quoted via
    //   PsProgramArgument — the managed commandline is invoked by the pwsh host's `&` operator
    //   (BuildPwshHostedCommandline), so PowerShell parsing rules govern the arg. Empty => no arg
    //   (byte-identical to the pre-parameter commandline).
    // extraArgs (Agentmaster, PRESETS): pre-rendered claude arguments (RenderLaunchExtraArgs: --effort,
    //   --append-system-prompt, the preset's own extra arguments), inserted AFTER --model and BEFORE the
    //   positional initial prompt — claude's parser takes the positional after every flag, so a flag after
    //   it would become part of the prompt. Empty => byte-identical to the pre-parameter commandline.
    // pluginArgs (Agentmaster, BUNDLED_MODS.md): the bundled mods' pre-rendered ` --plugin-dir "<folder>"` arguments
    //   (RenderPluginDirArgs, WITH their leading space), appended right after the fresh / resume / fork form and
    //   before --model, with the other built-in flags. Empty (the default, and every launch whose provider loads no
    //   mod) => byte-identical to the pre-parameter commandline.
    std::wstring BuildClaudeCommandline(std::wstring_view settingsPath, std::wstring_view sessionId, bool resume, bool skipPermissions, std::wstring_view forkFromSessionId = {}, std::wstring_view claudeLauncher = {}, std::wstring_view modelOverride = {}, std::wstring_view initialPrompt = {}, std::wstring_view extraArgs = {}, std::wstring_view pluginArgs = {});

    // Agentmaster (BUNDLED_MODS.md): what renders the bundled mods' --plugin-dir arguments for one managed launch.
    // BuildClaudeSpawn and BuildClaudeRestartSpec call it with the launch's profile folder, cog settings, claude.exe,
    // working folder and session id, and hand its answer to BuildClaudeCommandline as pluginArgs. The app sets it to
    // BundledModPluginArgs (BundledMods.h) once per process from TerminalPage.AgentEngine.cpp; the other programs that
    // compile this file (the CLI, the session database, the m5 harness, the probes) leave it unset, so they never link
    // BundledMods.cpp and never load a mod. It must not throw: a launch that cannot get its mods goes on without them.
    using BundledModArgsProvider = std::wstring (*)(const std::wstring& stateDir, const AppSettings& settings, std::wstring_view claudeLauncher, std::wstring_view workingDir, std::wstring_view sessionId) noexcept;

    // Set (or clear, with nullptr) the bundled mods' provider; later launches use it, earlier specs keep their command
    // lines. Thread-safe (an atomic pointer: every window's UI thread launches).
    //   provider - BundledModPluginArgs, or nullptr for no bundled mods.
    // Never throws.
    void SetBundledModArgsProvider(BundledModArgsProvider provider) noexcept;

    /// <summary>
    /// Agentmaster (MOD_LINK.md, MESSAGING.md §21.56): what gives one managed Claude launch its SESSION LINK — the
    /// environment variables AM_LINK (the link server's endpoint) and AM_LINK_TOKEN (a token minted and registered for this
    /// launch), which the bundled agentmaster-link mod reads to dial in. BuildClaudeSpawn and BuildClaudeRestartSpec append
    /// its answer to the spec's env after the managed variables. The app sets it to Link::SessionLinkLaunchEnv once per
    /// process (TerminalPage.AgentEngine.cpp, after the server started); every other program that compiles this file leaves
    /// it unset, so its launches carry no link. It must not throw: a launch that cannot get a link goes on without one.
    /// </summary>
    /// <param name="sessionId">The launch's session id (the token is registered for it).</param>
    /// <returns>The variables to add (none when the server is not running).</returns>
    using SessionLinkEnvProvider = std::vector<std::pair<std::wstring, std::wstring>> (*)(const std::wstring& sessionId) noexcept;

    /// <summary>
    /// Sets (or clears, with nullptr) the session link's env provider; later launches use it. Thread-safe (an atomic pointer).
    /// </summary>
    /// <param name="provider">Link::SessionLinkLaunchEnv, or nullptr for no link.</param>
    void SetSessionLinkEnvProvider(SessionLinkEnvProvider provider) noexcept;

    /// <summary>
    /// Agentmaster (OBSERVER.md §21): what tells the spawn builders that a LIVE Claude Code background session runs a conversation
    /// they are about to resume — and under which job id. BuildClaudeSpawn (a resume) and BuildClaudeRestartSpec (a resume) ask
    /// it; a non-empty answer makes the spec ATTACH (`claude attach &lt;job&gt;`, ClaudeSpawnSpec::attachJobId) instead of
    /// `claude --resume &lt;id&gt;`, which Claude Code 2.1.322 answers by starting a COPY under a new id while the job keeps the
    /// original. The app sets it to FindLiveBackgroundJobId (ProcessInspect.h) once per process from TerminalPage.AgentEngine.cpp;
    /// every other program that compiles this file (the CLI, the session database, the m5 harness by default, the probes) leaves
    /// it unset, so its resumes stay `--resume`, byte for byte. It must not throw: a lookup that fails answers "".
    /// </summary>
    /// <param name="sessionId">The conversation the spec would resume.</param>
    /// <returns>The live job's id, or "" when none runs the conversation.</returns>
    using BackgroundJobLookup = std::wstring (*)(std::wstring_view sessionId) noexcept;

    /// <summary>
    /// Sets (or clears, with nullptr) the background-job lookup; later specs use it, earlier ones keep their command lines.
    /// Thread-safe (an atomic pointer: every window's UI thread builds specs).
    /// </summary>
    /// <param name="lookup">FindLiveBackgroundJobId, or nullptr for "never attach".</param>
    void SetBackgroundJobLookup(BackgroundJobLookup lookup) noexcept;

    /// <summary>
    /// Agentmaster (OBSERVER.md §21): the command line that opens a Claude Code background session in a terminal —
    /// `"&lt;claude.exe&gt;" attach &lt;job&gt;` (Claude Code: "Open the background session in this terminal. ← returns to agent
    /// view, Ctrl+Z drops back to your shell. The session keeps running either way."). No --settings, no --plugin-dir, no
    /// session id: the attach client runs no conversation; the job keeps its own flags (the daemon re-applies the launch's
    /// `respawnFlags`, our hooks file included) and fires the hooks. A stopped job is woken by the attach itself. The launcher
    /// is rendered like BuildClaudeCommandline's (a .cmd / .bat through `cmd /c`; an empty launcher the bare `claude` token).
    /// </summary>
    /// <param name="claudeLauncher">The resolved claude launcher, full path ("" = the bare `claude` token).</param>
    /// <param name="jobId">The background job's id (ClaudeSpawnSpec::attachJobId). It is put on the line as one argument: a job
    /// id is 8 hex digits, and any other text is reduced to its [A-Za-z0-9_-] characters so the line can carry nothing else.</param>
    /// <returns>The command line (for BuildPwshHostedCommandline, like every managed claude line).</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    std::wstring BuildClaudeAttachCommandline(std::wstring_view claudeLauncher, std::wstring_view jobId);

    // Agentmaster (PRESETS): render a compiled launch's command-line additions — `--effort <level>`, then
    // `--append-system-prompt "<note>"` (PsProgramArgument: the managed command line runs under the pwsh host's
    // `&` operator, so PowerShell parses it), then the preset's extra arguments verbatim. --model is NOT
    // here: BuildClaudeCommandline's modelOverride carries it, so a preset model and a picked model quote
    // the same way.
    //   launch - the compiled launch.
    // Returns the arguments with no leading space ("" when the launch adds none). Pure.
    std::wstring RenderLaunchExtraArgs(const CompiledClaudeLaunch& launch);

    // Agentmaster (PRESETS): splice an `"env": {...}` block into a settings document built by
    // BuildHooksSettingsJson, so a preset's launch settings file carries the hooks AND its env (claude takes
    // ONE --settings value). Keys and values are JSON-escaped; an empty `env` returns `hooksJson` unchanged.
    //   hooksJson - BuildHooksSettingsJson's output (a JSON object ending in "}\n").
    //   env       - the NAME/VALUE pairs, in order.
    // Returns the combined document. Pure.
    std::wstring BuildLaunchSettingsJson(std::wstring_view hooksJson, const std::vector<std::pair<std::wstring, std::wstring>>& env);

    // Assemble the codex (OpenAI Codex CLI) command line (Agentmaster — Codex managed-session
    // support). Codex CANNOT pin a session id and takes NO --settings (unlike claude), so a FRESH
    // launch is just the launcher — model / sandbox / approval come from ~/.codex/config.toml, the
    // cwd is set by the ConPTY, and ownership is stamped via AM_SESSION in the child env by the
    // caller. A RESUME continues an existing rollout by its uuid: `<codex> resume <uuid>` (model /
    // sandbox / approval are INHERITED from the original run — not overridable on resume).
    // codexLauncher (Agentmaster): the resolved codex launcher as a FULL PATH (from
    // ResolveCodexLauncher at engine init). The programmatic spawn runs through ConPTY's
    // CreateProcessW, which appends only ".exe" and IGNORES PATHEXT — so a bare `codex` token misses
    // the npm `codex.cmd` and fails with 0x80070002 (ERROR_FILE_NOT_FOUND). Given a launcher we emit
    // its full path: a .exe as the (quoted) leading token; a .cmd/.bat wrapped in `cmd /c`
    // (CreateProcessW cannot execute a batch file directly). Empty => the bare `codex` token
    // (back-compat, and the not-found path that surfaces the error to the user). Pure + unit-tested.
    // forkCodexUuid (Agentmaster): FORK an existing rollout into a NEW, independent session/rollout —
    // `<codex> fork <uuid>` (Codex's first-class `fork` subcommand, the analog of claude's
    // --fork-session). The source rollout is NOT written to, so a fork is safe even while the source
    // codex is still running (the two-writers hazard of adopting a LIVE external). Fork WINS over
    // resume (mutually exclusive); codex mints the new rollout's uuid and the Fleet Observer resolves
    // it onto SessionInfo.codexSessionId (the two-id model). Neither set => a fresh launch.
    std::wstring BuildCodexCommandline(std::wstring_view resumeCodexUuid, std::wstring_view forkCodexUuid = {}, std::wstring_view codexLauncher = {});

    // Agentmaster (a managed session is "the agent run from a pwsh terminal"). Wrap an inner Windows
    // command line (BuildClaudeCommandline / BuildCodexCommandline output) so it runs INSIDE an
    // interactive PowerShell host that STAYS OPEN after the inner process exits:
    //   "<pwsh>" -NoLogo -NoExit -EncodedCommand <base64(UTF-16LE of "& <inner>")>
    // So when the agent (claude/codex) exits — Ctrl+C, /exit, a crash — the ConPTY ROOT (pwsh) lives
    // on and the user drops to a live `PS <cwd>>` prompt at the session's working dir (the ConPTY cwd),
    // instead of the connection dying into a "[process exited] press Enter to restart" dead pane that
    // then mis-replays the launch commandline at the wrong cwd. The `& ` call operator INVOKES the
    // (quoted) inner exe rather than echoing it; -EncodedCommand carries the script as a base64
    // UTF-16LE blob, side-stepping ALL nested-quote escaping (the inner keeps its own double quotes
    // verbatim — and a base64 token has no spaces, so it is one CreateProcessW arg). The observer still
    // binds the agent: FindDescendantByImage is descendant-OR-self, so claude.exe as a CHILD of pwsh
    // correlates exactly like a hand-typed one; our env (CCMGR_* / AM_SESSION) rides pwsh and is
    // inherited by the child; --settings is in the inner command line. `pwshLauncher` is the resolved
    // pwsh/powershell full path (empty => the bare `pwsh.exe` token). Pure + unit-tested.
    // authTokenEnv (Agentmaster, PRESETS): the name of a process variable holding a provider key for ONE
    // hop (ClaudeSpawnSpec::authTokenEnv). Non-empty => the script copies it into ANTHROPIC_AUTH_TOKEN,
    // removes the carrier, runs the inner command, and removes ANTHROPIC_AUTH_TOKEN in a `finally`:
    //   $env:ANTHROPIC_AUTH_TOKEN = $env:<name>; Remove-Item Env:<name> ...; try { & <inner> } finally { ... }
    // so the pwsh prompt the tab keeps after claude exits (-NoExit) holds no key — a plain `claude` typed
    // there would otherwise send the provider's key to Anthropic and fail with 401. A name that is not
    // [A-Za-z0-9_] is ignored (it is always our own constant; the guard keeps the script injection-free).
    // Empty => no key carrier in the script.
    // The whole script then goes through WrapPwshScriptInConsoleGuard (below), so the prompt -NoExit
    // leaves is usable even when the agent dies without undoing its fullscreen terminal modes.
    // Params: pwshLauncher = the pwsh/powershell full path (empty => `pwsh.exe`); innerCommandline = the
    // agent's own command line, invoked verbatim; authTokenEnv = the key carrier's variable NAME (or empty).
    // Returns the command line for the ConPTY (its length is what kHandoverPromptEscapedBudget protects).
    // Throws only std::bad_alloc.
    // hold (Agentmaster, the CONVERSATION HOLD, OBSERVER.md §22 — 2026-11-23): non-null for a launch that RESUMES a conversation
    // (ConversationHoldGateForSpec): the script then runs BuildConversationHoldGateScript's gate FIRST, inside the console guard and
    // before the key carrier, so a tab whose conversation another live claude runs waits with a notice instead of starting a
    // second claude on it. Null (every fresh launch, fork, attach, codex) = the script is byte-identical to before.
    struct ConversationHoldGate;
    std::wstring BuildPwshHostedCommandline(std::wstring_view pwshLauncher, std::wstring_view innerCommandline, std::wstring_view authTokenEnv = {}, const ConversationHoldGate* hold = nullptr);

    /// <summary>
    /// The inputs of a resume's CONVERSATION HOLD gate (OBSERVER.md §22): which conversation, and the profile's files the gate
    /// writes and reads. Built by ConversationHoldGateIn / ConversationHoldGateForSpec; every path is spliced into the gate's
    /// script as a PowerShell single-quoted literal (PsSingleQuote), the id only when IsConversationHoldId accepts it.
    /// </summary>
    struct ConversationHoldGate
    {
        /// <summary>The conversation the launch resumes (claude's hyphenated GUID).</summary>
        std::wstring conversationId;
        /// <summary>&lt;profile&gt;\conversation-hold\&lt;id&gt;.held — written while the gate waits (ConversationHold.h).</summary>
        std::wstring heldFilePath;
        /// <summary>&lt;profile&gt;\conversation-hold\&lt;id&gt;.go — "Start anyway" names the waiting gate's process in it.</summary>
        std::wstring goFilePath;
        /// <summary>&lt;profile&gt;\hooks.log — the gate appends its [conv-hold] lines (held, released and why).</summary>
        std::wstring logFilePath;
    };

    /// <summary>
    /// PURE: the PowerShell GATE a resume runs before claude (OBSERVER.md §22). It reads claude's presence rows
    /// (&lt;CLAUDE_CONFIG_DIR | ~\.claude&gt;\sessions\*.json) the way FindLiveClaudeOnConversation does — an interactive row of the
    /// conversation whose process is a live `claude` started at the row's procStart — and when one runs it:
    ///   * waits up to 3 s without a word (a Restart's old claude, or one that is ending, leaves by itself);
    ///   * prints a three-line notice naming that claude (pid, start, folder) and saying how to go on;
    ///   * writes the HELD file and a "[conv-hold] ... held" line into hooks.log;
    ///   * waits until Enter is pressed in the tab, a GO file names this PowerShell's own process (Telegram's ▶ Start anyway, or
    ///     ▶️ on the hold's notice in Teams: the gate's word for either is "remote"), or the claude has ended (the rows are read
    ///     again every second); then deletes the HELD file, says why in the tab and in hooks.log, and returns — the launch
    ///     script's next statement starts claude.
    /// With no live claude on the conversation it returns at once, silent (one presence read). Every step is inside try/catch: a gate
    /// that fails in any way lets the launch go on, as before it existed. It runs in a script block of its own (&amp;{}), so none of
    /// its names reaches the console guard's or the -NoExit prompt's scope.
    /// </summary>
    /// <param name="gate">The conversation and the files (ConversationHoldGateIn).</param>
    /// <returns>The script (newline-separated statements, ~2,200 characters: ~6,000 command-line characters once base64'd — a resume
    /// carries no prompt, so kHandoverPromptEscapedBudget is not touched); "" when the id is not claude's GUID form or a path is
    /// empty (no gate rather than a script with holes).</returns>
    /// <exception cref="std::bad_alloc">The script could not be built.</exception>
    std::wstring BuildConversationHoldGateScript(const ConversationHoldGate& gate);

    /// <summary>PURE: the gate of <paramref name="conversationId"/> with its files in <paramref name="stateDir"/> (ConversationHold.h paths,
    /// &lt;stateDir&gt;\hooks.log).</summary>
    /// <param name="stateDir">The active profile folder.</param>
    /// <param name="conversationId">The conversation the launch resumes.</param>
    /// <returns>The gate's inputs.</returns>
    /// <exception cref="std::bad_alloc">A path could not be built.</exception>
    ConversationHoldGate ConversationHoldGateIn(std::wstring_view stateDir, std::wstring_view conversationId);

    /// <summary>
    /// PURE: the conversation a spawn spec RESUMES, or "" — a `--resume &lt;id&gt;` of the spec's own id, not a fork (`--fork-session`
    /// starts a NEW conversation beside its source, which may legitimately run on) and not an attach (attachJobId: the background job
    /// keeps running the turns itself). A fresh launch (`--session-id`) has no transcript yet, so nothing can be running it.
    /// </summary>
    /// <param name="spec">The spec a launch seam is about to host.</param>
    /// <returns>spec.sessionId for a plain resume; "" otherwise.</returns>
    /// <exception cref="std::bad_alloc">The id could not be copied.</exception>
    std::wstring ResumedConversationOf(const ClaudeSpawnSpec& spec);

    /// <summary>
    /// The gate a launch seam passes to BuildPwshHostedCommandline for <paramref name="spec"/>: ConversationHoldGateIn(the active
    /// profile, ResumedConversationOf(spec)) for a plain resume of a GUID-form conversation; nullopt for anything else (the hosted
    /// script is then exactly as before). Every Claude launch seam that can resume calls it: a restore, a dormant tab's start, a
    /// Restart, a Deactivate's parked tab, a Sessions-page or Telegram resume.
    /// </summary>
    /// <param name="spec">The spec.</param>
    /// <returns>The gate, or nullopt.</returns>
    /// <exception cref="std::bad_alloc">A path could not be built.</exception>
    std::optional<ConversationHoldGate> ConversationHoldGateForSpec(const ClaudeSpawnSpec& spec);

    // Agentmaster (the console guard, 2026-10-21). Wrap the pwsh script that runs a TUI agent so the
    // console comes back the way it was when the agent exits — however it exits. The incident it fixes:
    // dev tab 2b655223's claude (fullscreen renderer, CLAUDE_CODE_NO_FLICKER=1) was killed at 18:56:55
    // (no SessionEnd, no exit-time transcript write; C: ran out of space that second). The alternate
    // screen, any-event mouse tracking + SGR encoding, focus reports, kitty keyboard flags and the raw VT
    // input mode all stayed on, so the -NoExit prompt typed `[555;54;31M` on every mouse move and Ctrl+C
    // arrived as the text `[99;5u`. A clean exit had always hidden the gap: claude undoes its own modes.
    // The guard (a single line of PowerShell, reproduced and verified in a private ConPTY with a stand-in
    // that dies the same way, on PowerShell 7.5.8 and Windows PowerShell 5.1):
    //   &{ save CONIN$/CONOUT$ modes (reflection on Microsoft.PowerShell.ConsoleControl);
    //      try { <runScript> } finally { VT reset; restore the saved modes; a note on a non-zero exit } }
    // Everything after the agent is a no-op after a clean exit, so it runs unconditionally; the reset
    // reaches Agentmaster's terminal through ConPTY's passthrough. The saved modes are restored only when
    // the reflection worked (a later PowerShell that renames the internal degrades to the reset alone).
    // Cost: ~840 script chars, ~2,250 more command-line chars once base64'd — budgeted in
    // kHandoverPromptEscapedBudget. Params: runScript = the statements that run the agent (`& <inner>`,
    // or the key-carrier form), inserted verbatim; any `$` in it resolves inside the guard's &{} scope,
    // where $c $e $f $g $h $m $s are the guard's own (the launch never puts an unescaped `$` there: the
    // prompt is PsDoubleQuote'd and a `$` in a path would already misexpand without the guard).
    // Returns the guarded script. Pure + unit-tested (tests_spawn_sched.cpp). Throws only std::bad_alloc.
    std::wstring WrapPwshScriptInConsoleGuard(std::wstring_view runScript);

    // Convert backslashes to forward slashes (safe inside double-quoted args + JSON).
    std::wstring ToForwardSlashes(std::wstring_view path);

    // Quote a string as a PowerShell single-quoted literal: 'text', with every embedded
    // single quote doubled (the ONLY escape that exists inside PS single quotes — backslashes
    // and $ are inert there). The typographic ones (’ and its kin, IsPowerShellSingleQuote) count
    // too. Used to embed the per-profile bridge.json path into the
    // generated forwarder script. Pure + unit-tested.
    std::wstring PsSingleQuote(std::wstring_view s);

    // Agentmaster (COMMANDS.md): quote a string as a PowerShell DOUBLE-quoted argument — "text"
    // with everything PS interprets inside double quotes backtick-escaped (` -> ``, " -> `",
    // $ -> `$, and “ ” „ like " : IsPowerShellDoubleQuote). Used for the launch commandline's
    // initial-prompt positional arg: the
    // managed commandline runs under the pwsh host's `&` operator (BuildPwshHostedCommandline),
    // so PS parsing — not CreateProcessW — governs its args, and a path carrying $ or ` must not
    // expand. (PsSingleQuote is unsuitable here only by convention — the commandline's existing
    // args are all double-quoted, and mixing styles in one line reads worse in Copy-Launch-CLI.)
    // Pure + unit-tested. ⚠ A text that goes on to a PROGRAM takes PsProgramArgument instead.
    std::wstring PsDoubleQuote(std::wstring_view s);

    /// <summary>
    /// PsDoubleQuote for a text PowerShell hands on to a program (claude's first message, a preset's note), written so that the
    /// program gets it unchanged from the PowerShell sessions run in.
    /// </summary>
    /// <remarks>
    /// PowerShell before 7.3 puts an argument on the program's command line without escaping the double quotes in it: a briefing
    /// ended at its first quoted phrase, and the rest arrived as further arguments. There the quotes are escaped here (a backslash,
    /// the rule C programs read their command line by); from 7.3 on PowerShell does it itself, and doing it twice would show the
    /// backslashes.
    /// </remarks>
    /// <param name="text">The text.</param>
    /// <returns>The argument for the script, quotes included.</returns>
    /// <exception cref="std::bad_alloc">If it cannot be allocated.</exception>
    std::wstring PsProgramArgument(std::wstring_view text);

    // Agentmaster (COMMANDS.md — /handover content injection). The COMMANDLINE-TIER threshold, in
    // POST-PsDoubleQuote-escape characters — NOT a truncation bound (the message is NEVER
    // truncated): content whose escaped cost fits rides the launch commandline's positional
    // prompt (the zero-race channel); anything larger is delivered IN FULL through the ConPTY
    // stdin as a bracketed PASTE (BuildPromptSubmission via the queue/injector machinery — a
    // streamed pipe with no size ceiling). Why the commandline caps: the prompt crosses TWO
    // CreateProcessW hops, each hard-capped at 32,767 chars — and the BINDING one is the outer
    // pwsh `-EncodedCommand <base64(UTF-16LE(script))>` wrap: base64 costs 4·ceil(2·S/3) ≈ 2.67·S
    // chars for a script of S wchars, so with ~150 chars of pwsh path + flags S ≤ ~12,200. The script
    // is the console guard (~840, WrapPwshScriptInConsoleGuard) + the PRESETS key carrier when a preset
    // launches (~180) + `& ` + the inner commandline: claude full path + --settings full path + flags
    // + the session guid + --model + a preset's extra args (~300-700 depending on profile paths) + the
    // quoted prompt. That leaves ~10,500 escaped chars for the prompt; the constant keeps ~500 of
    // margin. (It was 11,500 until 2026-10-21, sized before the key carrier and the guard existed: with
    // both, a budget-sized prompt no longer fits.) Escaped chars ≈ raw chars
    // + one per ` $ and double quote (PsDoubleQuote doubles exactly those), which is why the tier check is
    // escape-aware, not raw-length. A document over the budget is NOT lost: it takes the paste tier.
    // tests_spawn_sched.cpp builds the worst case (long paths, a preset, a budget-sized prompt) and
    // checks it against CreateProcessW's 32,767.
    inline constexpr size_t kHandoverPromptEscapedBudget = 10'000;

    // `text`'s character cost inside PsProgramArgument's quotes (the tier check's input — the
    // PsDoubleQuote cost model: ` $ and a double quote cost 2, everything else 1; a plain double quote costs 3 on a
    // PowerShell before 7.3). Unit-tested against the REAL output size so the model can't drift.
    size_t PsEscapedCost(std::wstring_view text);

    // Agentmaster (COMMANDS.md — /handover content injection). Read the handover markdown and
    // shape it into the successor's FIRST USER MESSAGE — the file's content VERBATIM and IN FULL
    // ("as if the user typed it"; NEVER truncated — the caller picks the delivery channel by
    // PsEscapedCost: commandline under the tier threshold, bracketed-paste stdin injection
    // above it), normalized only (UTF-8 BOM stripped, CRLF -> LF, other C0 control chars except
    // \n/\t dropped — never legitimate markdown, and they would gunk the PS arg / paste framing +
    // the transcript; outer whitespace trimmed). Bounded read (4 MiB cap — a sanity ceiling, not
    // a message bound; a document beyond it is not a handover briefing). Returns "" on a
    // missing/unreadable/empty/beyond-cap file — the caller falls back to the pointer-style
    // prompt so the handover still functions and NOTHING is ever silently cut.
    std::wstring ReadHandoverDocumentPrompt(const std::wstring& mdPath);

    // Parse a list of NAME=VALUE assignments into pairs, for AppSettings.env (extra environment
    // applied to every spawned session) and the per-directory env (dir-env.json). Entries are
    // separated by EITHER a newline (the multi-line editor format) OR a ';' (the legacy single-line
    // format), so an old ';'-delimited settings.json still parses. Entries without '=' / with an
    // empty NAME / starting with '#' (a comment) are skipped; whitespace around an entry and around
    // NAME is trimmed; VALUE is taken verbatim (may itself contain '='). Pure + unit-tested.
    std::vector<std::pair<std::wstring, std::wstring>> ParseEnvAssignments(std::wstring_view spec);

    // Agentmaster (launch-model picker): parse AppSettings.launchModels — the "Display name |
    // model-id" list behind every "Open New Session Here" model submenu — into ordered
    // {displayName, modelId} pairs. Entries are separated by newline OR ';' (the same lenient
    // splitting as ParseEnvAssignments, so the multi-line cog editor and a hand-edited single
    // line both parse); the FIRST '|' splits name from id, both sides trimmed. A bare entry with
    // no '|' uses the token as BOTH name and id (a raw model id still lists); blank entries and
    // '#' comments are skipped, as is an entry whose name or id trims to empty. Order is
    // preserved (the submenu lists top-to-bottom as typed; duplicates are kept verbatim — the
    // user's list, not ours to dedupe). Capped at kMaxLaunchModels so a runaway settings edit
    // can't balloon every context menu. Pure + unit-tested.
    inline constexpr size_t kMaxLaunchModels = 32;
    std::vector<std::pair<std::wstring, std::wstring>> ParseLaunchModels(std::wstring_view spec);

    // Agentmaster (launch-model picker): is `spec` still one of the launch-model lists we USED to
    // ship as the default (kSupersededLaunchModels, SessionModels.h) — i.e. a list the user never
    // edited? The settings load upgrades such a spec to kDefaultLaunchModels, so an existing
    // install follows a default change instead of being pinned to it forever by the key's mere
    // presence; an edited list (any rename/reorder/added/removed entry) and a deliberately EMPTY
    // one ("no models — just Default") are never touched. Compares the PARSED {name, id} pairs,
    // not the bytes, so the cog TextBox's '\r' line endings, a trailing blank line, and spacing
    // around the '|' don't hide a pristine list. PURE + unit-tested.
    bool LaunchModelsAreSupersededDefault(std::wstring_view spec);

    // Merge a GLOBAL env block (AppSettings.env) with a working-directory's PER-DIR overrides
    // (dir-env.json) into the final ordered NAME=VALUE pairs. Per-dir entries OVERRIDE global ones
    // with the same name (Windows env names are case-INsensitive, so the match is too); within one
    // block the last assignment of a name wins. Reserved CCMGR_* names are dropped (the spawn injects
    // them and a user entry must never clobber the hook correlation). First-seen order is preserved.
    // PURE (no disk) + unit-tested — the testable core of ResolveSessionEnv.
    std::vector<std::pair<std::wstring, std::wstring>> MergeSessionEnv(std::wstring_view globalEnv, std::wstring_view perDirEnv);

    // ResolveSessionEnv = MergeSessionEnv(settings.env, GetDirEnv(workingDir)) — the env applied to a
    // session spawned in `workingDir`. Disk-touching (reads dir-env.json via Persistence::GetDirEnv);
    // the merge itself is the pure MergeSessionEnv above. It ALSO layers the COMPUTED `EDITOR=edit`
    // default (below) on top when the machine warrants it, so every spawn path — both Claude
    // (AppendManagedClaudeEnv) and both Codex sites — inherits it from this one chokepoint.
    std::vector<std::pair<std::wstring, std::wstring>> ResolveSessionEnv(const AppSettings& settings, std::wstring_view workingDir);

    // Agentmaster: decide whether ResolveSessionEnv should append the COMPUTED default `EDITOR=edit`
    // (Microsoft Edit). This is NOT one of the version-gated settings seeds (ApplyEnvDefaults) — it is
    // recomputed from LIVE machine facts on every spawn, because neither condition survives a one-time
    // seed. PURE (the two facts are passed in) + unit-tested:
    //   * userEnv                     — the merged cog env (global + per-dir) for this session.
    //   * editorDefinedOutsideProcess — EDITOR is present in Agentmaster's OWN process env, i.e.
    //                                   inherited from the shell that launched us ("defined outside the
    //                                   process"). Our per-spawn env entry WINS over the inherited block,
    //                                   so an inherited EDITOR must never be clobbered by our default.
    //   * editExeOnPath               — `edit.exe` actually resolves on PATH (so `edit` is a real
    //                                   command the agent can invoke).
    // Returns true ONLY when EDITOR is claimed NOWHERE the user controls (cog env AND process env) AND
    // `edit.exe` exists — so the user's own EDITOR (from either place) always wins, and nothing is
    // added when there's no `edit` to point at.
    bool ShouldDefaultEditorToEdit(const std::vector<std::pair<std::wstring, std::wstring>>& userEnv, bool editorDefinedOutsideProcess, bool editExeOnPath);

    // --- env-text lexer (drives the Settings cog's live border color + bottom status line) ---
    // A per-line verdict over an env editor's text. Ignored = blank / '#' comment (no var); Ok = a
    // valid NAME=VALUE; Warn = parsed but won't apply as typed (reserved CCMGR_*, an Agentmaster-owned
    // name like AM_SESSION/WT_SESSION, or a duplicate that a later line overrides); Error = unparseable
    // (no '=', empty name, or an invalid name — env names must be [A-Za-z_][A-Za-z0-9_]*).
    enum class EnvLineKind
    {
        Ignored,
        Ok,
        Warn,
        Error
    };
    struct EnvLineDiag
    {
        uint32_t line{}; // 1-based line number
        EnvLineKind kind{ EnvLineKind::Ignored };
        std::wstring name; // the parsed NAME ("" when none)
        std::wstring message; // human note ("" for Ignored/Ok)
    };
    struct EnvLexResult
    {
        std::vector<EnvLineDiag> lines;
        uint32_t ok{}; // count of valid variables
        uint32_t warn{};
        uint32_t error{};
        EnvLineKind worst{ EnvLineKind::Ok }; // worst level present (drives the border color)
        uint32_t firstIssueLine{}; // 1-based line of the first Warn/Error (0 if none)
        std::wstring firstIssue; // its message ("" if none)
    };
    // Lex an env editor's text into per-line diagnostics + counts + the worst level + the first issue.
    // PURE + unit-tested; the UI composes the glyph/color from `worst` and the bottom status from the
    // counts + firstIssue. Uses the SAME accept/skip rules as ParseEnvAssignments, so a line the lexer
    // calls Ok/Warn is exactly one the spawn applies (Warn => applied-but-noteworthy / dropped-if-reserved).
    EnvLexResult LexEnvText(std::wstring_view text);

    // Agentmaster (launch-model picker): the launch-models twin of LexEnvText — a per-entry verdict
    // over the Settings cog's "Launch models" editor, driving the SAME live border color + bottom
    // status line the env editors have. REUSES the EnvLex* result shapes (they are shape-generic:
    // line/kind/name/message + counts/worst/firstIssue); `EnvLineDiag::name` carries the entry's
    // DISPLAY NAME. Verdicts mirror ParseLaunchModels EXACTLY:
    //   Ignored — blank / '#' comment;
    //   Ok      — a listed "Display name | model-id" (a bare token — its own label — is Ok too);
    //   Warn    — LISTED but noteworthy: a duplicate display name (both DO list — a confusing menu;
    //             ASCII-case-insensitive like the fold users perceive), or a model id carrying
    //             whitespace (it launches quoted as --model "…" — almost certainly a typo) — plus
    //             the NOT-listed case: any entry past the kMaxLaunchModels cap (parsed but DROPPED);
    //   Error   — a '|' entry whose display-name or model-id side trims to empty (SKIPPED).
    // Unlike LexEnvText, `ok` counts every entry that WILL be offered (Ok + the listed Warns, NOT
    // the past-cap drops), so the status line's "N models" is the true submenu size. Entries are
    // split like the parser (';'/'\r' inside a '\n' line too — each lexes as its own entry carrying
    // that line's number), so lexer and parser can never disagree on what applies. PURE + unit-tested.
    EnvLexResult LexLaunchModelsText(std::wstring_view text);

    // --- shipped global env defaults (ENV_VARS.md §8) ----------------------------------------------
    // Agentmaster ships a tiny set of GLOBAL env defaults, seeded ONCE into AppSettings.env so a NEW
    // install AND an UPDATER both get them — and a user who then EDITS or DELETES one keeps it gone (the
    // seed is gated on a stored version, never re-applied). Each default carries the version it was
    // introduced in; ApplyEnvDefaults appends only those with introVersion > seededVersion whose NAME is
    // not already present (case-insensitive, Windows env semantics), so adding a future default seeds just
    // the new one. Returns {new env text, new seeded version}. PURE + unit-tested (the disk wrapper is
    // Persistence::SeedSessionEnvDefaults).
    //   v1: CLAUDE_CODE_MAX_RETRIES=50000 — the API-retry ceiling. (Claude clamps the EFFECTIVE value to 15
    //       since CLI v2.1.186; the literal 50000 is intentional + harmless, and the user may change it.)
    //   v2: CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1 — Claude Code loads the CLAUDE.md of a folder added to
    //       the session (/add-dir, --add-dir, remembered additionalDirectories; MESSAGING.md §21.25.9's ➕ folders)
    //       only when this is truthy. An install already at v1 gets ONLY this one on its next start (a user who
    //       deleted the v1 default keeps it deleted); deleting it in the cog makes it stay deleted too.
    //   v3: CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 — Claude Code's resume continues an unfinished turn by itself (a turn
    //       a shutdown, a crash or a tool call in flight cut; never one the user stopped with Esc) only when this is
    //       truthy. Agentmaster's restore wake, Restart / Fork "uninterrupted" and the take-backs count on it (HOOKS.md
    //       "Interrupted turns"). ⚠ Consequence: every managed resume of a cut-off turn continues it — a settings file
    //       that sets it off still wins, and a deleted line stays deleted.
    inline constexpr uint32_t kEnvDefaultsVersion = 3;
    std::pair<std::wstring, uint32_t> ApplyEnvDefaults(std::wstring_view envText, uint32_t seededVersion);

    // --- OS-touching ---

    // The ACTIVE PROFILE dir — where this install persists everything (sessions.json,
    // windows/<id>.json, hooks files, the shim, settings.json, ...). Resolved ONCE per process
    // via ProfileBootstrap.h: env AGENTMASTER_PROFILE (exported by the WindowEmperor's
    // first-launch bootstrap/picker) > the portable marker > the per-install saved choice >
    // the per-identity default (~/.agentmaster for the release package and unpackaged runs —
    // the historical location — or ~/.agentmaster-dev for AgentmasterDev). Created if absent.
    std::wstring AgentmasterStateDir();

    /// <summary>
    /// Append a line to &lt;AgentmasterStateDir&gt;\&lt;fileLeaf&gt; as UTF-8, stamped "[HH:MM:SS.mmm] " at a line start.
    /// Thread-safe, best-effort (swallows all I/O errors). Used as M5's live verification surface for hook -> state, and
    /// by every log line of the engine and the UI.
    /// </summary>
    /// <param name="fileLeaf">The log file's name in the profile ("hooks.log", "autorunner.log", "scanner.log", …).</param>
    /// <param name="line">The record, normally one whole line ending in '\n'.</param>
    /// <remarks>
    /// Cheap enough for the UI thread (UI_THREAD.md §20i, LOGGING.md "How a line is written"): the module's shared appender
    /// (LogAppender.h) keeps one append handle per file while lines come — one WriteFile into the file cache, ~2.6 µs — and
    /// closes it after 250 ms of quiet. The line is in the file when this returns, so a crash loses nothing. ⚠ While a file
    /// is held, a reader that refuses to share writing (.NET's File.ReadAllText) cannot open it: read the logs shared for
    /// writing. ⚠ The logging path: never log from anything this calls (the LOGGING-PATH RECURSION RULE in ClaudeSpawn.cpp).
    /// </remarks>
    void AppendStateLog(std::wstring_view fileLeaf, std::wstring_view line);

    // Agentmaster: the USER-NAVIGATION audit trail. Writes "[nav] <msg>\n" to hooks.log so the
    // whole "what did the user click / select / fork / resume / close" journey is reconstructable
    // with `grep '\[nav\]' hooks.log` — the user-INTENT layer that sits above the engine-mechanism
    // tags ([fork] / [resume] / [rehome] / …), which carry the resulting ids it references. Every
    // UI action/navigation funnel emits one. Thread-safe + best-effort like AppendStateLog.
    void LogNav(std::wstring_view msg);

    // First 8 chars of an id (the established log convention for a short session/conversation id;
    // substr clamps, so a shorter id is returned whole). "" -> "(none)".
    std::wstring ShortId(const std::wstring& id);

    // ── Exception forensics (the "never lose a swallowed exception" policy) ────────────────────
    // A swallowed catch(...) must not discard WHAT was thrown nor WHERE FROM. The catch site runs
    // AFTER the unwind (the throw-site stack is gone by then), so a process-wide Vectored Exception
    // Handler captures the raw stack AT RAISE TIME (VEH runs before unwinding) for every MSVC C++
    // throw (0xE06D7363) into a per-thread ring — rethrows (e.g. a coroutine's stored exception
    // re-raised at co_await) capture again, so the ring's older entries keep the ORIGINAL throw.
    // Frames are logged as `Module.dll+0xRVA` — offline-symbolizable against the build's PDBs with
    // the debug-dumps diasym tool (ASLR-stable), so a hooks.log line alone pins file:line later.

    // Install the VEH throw-stack capture. Process-once (internal call_once), cheap (a capture only
    // runs when something actually throws), never handles/alters exception dispatch. Safe to call
    // from any thread; called at engine init (AgentCatchLog.h's InstallAgentExceptionTrace).
    void InstallThrowStackCapture() noexcept;

    // "Module.dll+0xRVA" for a code address (module resolved from the address; a non-module
    // address renders as raw hex). Best-effort, never throws.
    std::wstring FormatAddressModuleRva(const void* address) noexcept;

    // Snapshot + format THIS thread's most recent captured throw stacks, newest first, as
    // ready-to-append "[exc]   throw#K (age Nms, F frames): mod+rva ...\n" lines ("" when none).
    // Call BEFORE any classification rethrow (`try { throw; } catch ...`) — the rethrow itself is
    // captured by the VEH and would otherwise displace the entry you came to read.
    std::wstring CaptureRecentThrowStacksText(size_t maxEntries = 2) noexcept;

    // Per-key rate gate for exception logging (a hot-path catch may fire in bursts): true => log
    // now (suppressed = how many were dropped since the last allowed log for this key), false =>
    // drop. ~2s window, thread-safe, best-effort (fails open).
    bool ExcLogThrottleAllow(const std::wstring& key, unsigned& suppressed) noexcept;

    // The one log chokepoint behind every swallowed-exception report: writes
    //   "[exc] <context>: swallowed <detail> tid=0x… (no crash)\n" + the captured throw-stack lines
    // to hooks.log, throttled per context. `detail` = the classified type/hr/message (composed by
    // the caller — the winrt-aware classifier lives in AgentCatchLog.h, above the engine).
    void LogSwallowedExceptionCore(const wchar_t* context, const std::wstring& detail, const std::wstring& stacksText) noexcept;

    // Engine-level "log the current exception" for a plain-C++ catch(...) site (classifies
    // std::system_error / std::exception / unknown — no WinRT here; TerminalApp-side sites use
    // AgentCatchLog.h's AgentLogCaughtException, which adds hresult_error/wil detail).
    // MUST be called from INSIDE a catch block (it rethrows to classify).
    void LogSwallowedException(const wchar_t* context) noexcept;

    // A fresh lowercase hyphenated UUID (CoCreateGuid).
    std::wstring NewSessionId();

    // True iff Claude has a resumable conversation transcript for `sessionId` — i.e. a file
    // <claude-config>/projects/<encoded-cwd>/<sessionId>.jsonl exists. Session ids are unique
    // UUIDs, so we search across all project dirs instead of reproducing Claude's cwd
    // encoding. Restore uses this to choose `--resume` vs. a fresh start: a session that was
    // opened but never received a prompt has NO transcript, and `claude --resume <id>` on it
    // fails with "No conversation found" (the tab would die with exit code 1).
    bool ClaudeConversationExists(std::wstring_view sessionId);

    // Resolve the on-disk transcript for `sessionId`: <claude-config>/projects/*/<id>.jsonl, or
    // empty if none exists yet. The interval reconciler (SessionScanner) tails this file to
    // recover what a dropped hook missed. Ids are unique UUIDs, so we glob across all project
    // dirs rather than reproduce Claude's cwd encoding. ClaudeConversationExists is now exactly
    // `!ResolveClaudeTranscriptPath(id).empty()`.
    // Agentmaster (PERSISTENCE.md §16): a transcript path at or past MAX_PATH (a deep working folder's
    // project name) is probed in the extended-length form, so it is FOUND — a missed transcript makes a
    // restore start a fresh conversation under the same id, which Claude refuses while the transcript
    // exists, so the tab could never resume. The returned path is the plain form, as always.
    // Agentmaster (PRESSURE_POINTS.md §6, HOOKS.md "Transcript watcher"): a transcript the process's transcript
    // index holds (SetTranscriptIndexLookup) is answered from memory, with no file-system call; every other answer
    // — no index, an index not healthy right now, or one that does not hold the id — comes from the folder walk
    // as before. So a "" here is always the walk's own verdict: launch decisions (resume or fresh, re-fork,
    // retire a record) may rely on it. A periodic reader that retries anyway and wants the index's "" too calls
    // LookupClaudeTranscriptPath instead.
    std::wstring ResolveClaudeTranscriptPath(std::wstring_view sessionId);

    // ResolveClaudeTranscriptPath over a given projects folder — the test seam (tests_spawn_sched.cpp points it at a
    // temporary folder; the app passes ClaudeProjectsDir()). Always the folder walk: it never asks the index.
    //   projectsDir — the <claude-config>\projects folder to search; "" finds nothing.
    //   sessionId   — the session id; "" finds nothing.
    //   returns     — <projectsDir>\<folder>\<sessionId>.jsonl for the first project folder that has it (plain form,
    //                 however long), or "" when none does or the folder cannot be listed.
    //   throws      — std::bad_alloc only.
    std::wstring ResolveClaudeTranscriptPathIn(const std::wstring& projectsDir, std::wstring_view sessionId);

    // Agentmaster (PRESSURE_POINTS.md §6): what the process's transcript index says about one session id.
    enum class TranscriptIndexAnswer : uint8_t
    {
        Unknown, // no index answers for this folder right now (none published, not healthy yet, another folder): walk
        Found, // the index holds a transcript for the id: `path` is it
        Absent, // the healthy index holds none: no transcript exists, as far as the watch has seen (milliseconds behind)
    };

    // Agentmaster (PRESSURE_POINTS.md §6): the process-wide transcript index lookup — the SessionScanner's
    // TranscriptWatcher (LookupProcessTranscriptIndex, TranscriptWatcher.h), installed by SessionScanner::Start.
    // ClaudeSpawn.cpp only holds the pointer: every program that compiles it without the watcher (the session
    // database's service) leaves it unset and keeps the folder walk. It must not throw, and must answer Unknown
    // for any `projectsDir` other than the one its index watches.
    //   projectsDir — the projects folder the caller would walk (ClaudeProjectsDir()).
    //   sessionId   — the session id (any case).
    //   path        — out: the indexed transcript path for Found; left empty otherwise.
    //   returns     — the index's answer (TranscriptIndexAnswer).
    using TranscriptIndexLookup = TranscriptIndexAnswer (*)(std::wstring_view projectsDir, std::wstring_view sessionId, std::wstring& path) noexcept;

    // Sets (or clears, with nullptr) the transcript index lookup; later resolutions use it. Thread-safe (an atomic
    // pointer: every lane resolves paths on its own thread).
    //   lookup — LookupProcessTranscriptIndex, or nullptr for "always walk".
    // Never throws.
    void SetTranscriptIndexLookup(TranscriptIndexLookup lookup) noexcept;

    // Agentmaster (PRESSURE_POINTS.md §6): the FAST transcript lookup for readers that ask again and again — a
    // Telegram topic waiting for its session's first transcript, the inferred-folder color scan. The healthy index's
    // answer is final both ways, so a session with no transcript costs no file-system call at all (the folder walk
    // probes every project folder: 311 on the 2026-12-04 fleet, for each such session on every retry). With no
    // index answering it walks, exactly like ResolveClaudeTranscriptPath.
    // ⚠ Its "" may be a few milliseconds behind a transcript Claude has just created (the watch delivers the
    // creation ~0.4 ms after the write): never decide anything lasting from it — resume or fresh, re-fork, retiring a
    // record. Those ask ResolveClaudeTranscriptPath or ClaudeConversationExists, which confirm a "" with the walk.
    //   sessionId — the session id; "" finds nothing.
    //   returns   — the transcript path, or "" when the index (or, without one, the walk) has none.
    //   throws    — std::bad_alloc only.
    std::wstring LookupClaudeTranscriptPath(std::wstring_view sessionId);

    // The transcript a session's DISPLAY surfaces read — see ResolveClaudeDisplayTranscript.
    struct ClaudeDisplayTranscript
    {
        // The transcript to read: the session's own, else its fork source's. Empty when neither exists
        // (a session that was never prompted and is no fork, or a fork whose source is gone too).
        std::wstring path;
        // Set ONLY when `path` is the fork SOURCE's transcript: that source's conversation id. A surface
        // that renders text may say so (ForkSourceTranscriptNote); empty when `path` is the session's own.
        std::wstring forkSourceId;
    };

    // Which transcript to SHOW for a Claude session: its own, or — for a never-messaged FORK — the one it
    // was forked from. A `claude --resume <src> --fork-session` fork writes no transcript of its own
    // until its first message, and then starts it with the source's lines copied verbatim, so until then
    // its conversation IS the source's; without this fallback every summary and transcript view of a
    // fresh fork read "nothing" (the 2026-10-05 report: Show Transcript and the summary showed nothing).
    // The session's own transcript always wins, so a view re-resolving later switches to it the moment
    // the fork's first message creates it — never CACHE a fallback path across reloads for that reason.
    // Display only: the mechanics (resume vs re-fork vs fresh, the scanner's tail) keep reading the
    // session's OWN transcript through ResolveClaudeTranscriptPath.
    // ⚠ The WHOLE source transcript is returned. A RUNNING fork holds the source's lines written before
    // its claude started, so turns the source added after that are not in it; a dormant fork re-forks from
    // the source's current transcript when it wakes, so for it the whole transcript is exact.
    // Parameters:
    //   sessionId    — the session's conversation id (SessionInfo::id). Empty yields an empty result.
    //   forkParentId — its fork source (SessionInfo::forkParentId; the registry keeps it until the fork's
    //                  first content-producing hook). Empty, or equal to sessionId, disables the fallback.
    // Returns the path and, for the fallback, the source id (see ClaudeDisplayTranscript).
    // Never throws: a failure (std::bad_alloc) is logged (Rule #18) and yields an empty result, which the
    // callers already show as "nothing to show yet".
    ClaudeDisplayTranscript ResolveClaudeDisplayTranscript(std::wstring_view sessionId, std::wstring_view forkParentId) noexcept;

    // The note a transcript TEXT view puts above a fork source's transcript shown for a fork that has no
    // messages of its own (ResolveClaudeDisplayTranscript's fallback): one italic Markdown paragraph
    // naming the source's short id, then a blank line. Show Transcript and Copy ▸ Transcript both prepend
    // it, so the overlay keeps showing exactly the text the Copy menu copies; a reader of either is told
    // whose transcript follows (the source's, not the fork's own). Pure.
    // Parameters: forkSourceId — the source's conversation id (ClaudeDisplayTranscript::forkSourceId).
    // Returns the note; empty for an empty id.
    // Throws std::bad_alloc only.
    std::wstring ForkSourceTranscriptNote(std::wstring_view forkSourceId);

    // The Claude transcript root: <claude-config>/projects (config dir == CLAUDE_CONFIG_DIR, else
    // ~/.claude). Empty if neither resolves. The SessionScanner enumerates this to DISCOVER claude
    // sessions launched outside the Manager (a hand-typed `claude` in any tab) — claude always
    // writes a per-session <id>.jsonl here regardless of how it was started, so this is the one
    // detection signal that no shell function / alias / PATH quirk can shadow. [Agentmaster]
    std::wstring ClaudeProjectsDir();

    // The Claude PASTE-CACHE root: <claude-config>/paste-cache (same resolution as ClaudeProjectsDir).
    // Claude Code spills a large paste there AT PASTE TIME (content-addressed <16-hex>.txt leaves), so
    // a pending draft's "[Pasted text #N +M lines]" / "[...Truncated text #N +M lines...]" placeholder
    // has a durable on-disk source the PendingPaste.h resolver can anchor to (PENDING_INPUT.md §2b).
    // Empty if the config dir is unresolvable. [Agentmaster]
    std::wstring ClaudePasteCacheDir();

    // The Claude LOGIN file: <claude-config>\.credentials.json (same resolution as ClaudeProjectsDir). Claude Code keeps the
    // user's sign-in there on Windows (the OAuth tokens, in plain text), shared by every claude.exe of the user, and tracks it by
    // the file's MODIFICATION TIME: before each request it compares the time with the one it last loaded and reloads the login
    // when it moved (2.1.322: `if (mtime !== lastCredentialsMtimeMs) reload`). So a /login in any tab, or one claude refreshing
    // the token, changes it for all of them. Empty if the config dir is unresolvable.
    // ⚠ Agentmaster never opens this file: it holds the user's tokens. Only its time is read (ClaudeLoginFileWrittenUnixMs).
    // ⚠ Resolved from Agentmaster's own environment: a session whose per-folder env or preset points CLAUDE_CONFIG_DIR
    //   elsewhere keeps its login there (the transcript lookup, ClaudeProjectsDir, shares the limit). [Agentmaster]
    std::wstring ClaudeCredentialsFilePath();

    // When the Claude login file (ClaudeCredentialsFilePath) was last written, wall-clock Unix milliseconds: the very stamp
    // Claude Code reloads its sign-in by. Metadata only (GetFileAttributesExW): the file is never opened, so no token is ever
    // read. The automatic restart of a failed sign-in watches it (ConnectionLostRestart.h, JudgeSignInLoginChange: a restart is
    // worth trying only once the login changed after the failing claude loaded it — the user's "monitor for state change, no
    // reading anything important", 2026-11-26).
    // Returns 0 when the file is missing (signed out, or the login is kept elsewhere: an API key, a cloud provider), when the
    // path is unresolvable or names a folder, and when its attributes cannot be read. Never throws (a failure is logged, Rule
    // #18, and reads as 0). [Agentmaster]
    int64_t ClaudeLoginFileWrittenUnixMs() noexcept;

    // The IMPURE half of the paste resolver (PendingPaste.h is the pure brain): detect the markers in
    // `draft`, read the cache files under `cacheDir` (per-file + total size caps; missing dir => no
    // resolution), run the content-anchored validation, and render ONE compact human/loggable
    // annotation — one line per marker:
    //   "paste #1 (+273 lines) -> bf8eefafa3e80676.txt"
    //   "truncated #2 (+258 lines) -> bf8eefafa3e80676.txt"
    //   "paste #3 (+99 lines) -> unresolved"
    //   "paste #4 (no line break) -> unresolved"   (the bare "[Pasted text #N]": the cache can never answer it)
    // "" when the draft carries no markers at all. The cache is read only when at least one marker could
    // resolve from it (PasteCacheCanAnswer), so a draft holding only bare markers costs no IO on each edit.
    // Never throws (I/O failures read as unresolved).
    // The no-suffix overload resolves against ClaudePasteCacheDir(). [Agentmaster]
    std::wstring ResolvePendingPasteRefsIn(const std::wstring& draft, const std::wstring& cacheDir);
    std::wstring ResolvePendingPasteRefs(const std::wstring& draft);

    // The impure half of the WHOLE-DRAFT expansion (PENDING_INPUT.md §10 — the restore re-fill's
    // fill text): read the cache under `cacheDir` (same enumeration + caps as the annotation
    // resolver above) and run the pure all-or-refuse ExpandDraftPasteMarkers. A marker-free draft
    // is trivially complete with NO cache IO; a draft holding a marker the cache can never answer (the
    // bare "[Pasted text #N]") is refused with NO cache IO too; any unresolved/ambiguous/refused marker
    // refuses the WHOLE draft (complete=false, empty text) — the caller must then keep the placeholder form
    // rather than re-type a literal "[Pasted text #N]" label that would silently drop the content
    // behind it on submit (the §9 draft-swap rule). Never throws (a throw reads as refused). The
    // no-suffix overload expands against ClaudePasteCacheDir(). [Agentmaster]
    DraftPasteExpansion ExpandPendingDraftPastesIn(const std::wstring& draft, const std::wstring& cacheDir);
    DraftPasteExpansion ExpandPendingDraftPastes(const std::wstring& draft);

    // Agentmaster (PENDING_INPUT.md §11 / §2c): the IMPURE half of the JOURNAL-AWARE draft resolver
    // (DraftCarry.h's ResolveDraftCarry is the pure brain). Resolves against the session's paste
    // journal FIRST — the only source for a paste that was never submitted, since current Claude Code
    // writes paste-cache/<hash>.txt at SUBMIT time — and reads the paste-cache (the same enumeration +
    // caps as the §2b resolver) ONLY when that first pass is refused for an unresolved placeholder the
    // cache could still answer (plan.cacheMightHelp): a fully journal-backed draft costs no disk IO.
    //   draft                      — the rendered draft (placeholders as the box shows them).
    //   journal                    — the owning session's paste journal (SessionRegistry::PasteJournal).
    //   unresolvedMidLineIsLiteral — ResolveDraftCarry's tier-3 policy: true for a LIVE carry (a fork),
    //                                false for a restore across a restart (strict — never lose a paste).
    //   cacheDir                   — the paste-cache root (the no-suffix overload uses ClaudePasteCacheDir()).
    //   returns — the plan; a refusal carries its reason. Never throws: a throw is logged (Rule #18) and
    //             reads as a refusal ("resolver threw"), so a caller never re-types a literal label.
    //   Blocking file IO when the cache is consulted — call OFF the UI thread whenever the draft holds a
    //   placeholder (a placeholder-free draft never reaches the cache).
    DraftCarryPlan ResolvePendingDraftCarryIn(const std::wstring& draft, const std::vector<PasteJournalEntry>& journal, bool unresolvedMidLineIsLiteral, const std::wstring& cacheDir);
    DraftCarryPlan ResolvePendingDraftCarry(const std::wstring& draft, const std::vector<PasteJournalEntry>& journal, bool unresolvedMidLineIsLiteral);

    // ---- Workspace trust (Agentmaster: never let the startup trust dialog wedge a managed tab) ----
    //
    // Claude Code blocks EVERY interactive session on a modal "Accessing workspace: … Is this a
    // project you created or one you trust?" until the workspace is trusted. An unattended ConPTY
    // session can't answer it: no `UserPromptSubmit` ever fires, no transcript id is minted (so the
    // tab shows only the §11d unlinked observe badge), the Tests Autorunner can't drive it, and a
    // /handover content injection is eaten by the menu. Verified against claude 2.1.220 (its own JS
    // gate), the workspace is trusted iff ANY of:
    //   * env CLAUDE_CODE_SANDBOXED is truthy,
    //   * this run already accepted (in-memory only), or the session is a background agent,
    //   * ~/.claude.json projects[<key>].hasTrustDialogAccepted === true, for the cwd's key OR ANY
    //     ANCESTOR directory of the cwd.
    // ⚠ `--dangerously-skip-permissions` / `--permission-mode bypassPermissions` do NOT skip it (the
    // trust gate never consults the permission mode) — an older comment here claimed they did; live
    // PTY-probed false on 2.1.220. Non-interactive `-p` skips it, which is why hooks/print calls
    // never hit this. There is NO settings.json / managed-policy knob (the whole string table was
    // enumerated) — seeding the key below is the remedy Claude Code itself prints.
    //
    // The ~/.claude.json project key for `dir`: its nearest enclosing git root (FindGitRootForDir —
    // a worktree is its own root) else `dir` itself, absolute, with '\' -> '/' and no trailing
    // separator — matching Claude's own key normalization. Keying the REPO (not the exact cwd) is
    // what Claude does natively and means one entry per repo covers every subdirectory. Empty when
    // `dir` is empty/relative. [Agentmaster]
    std::wstring ClaudeWorkspaceTrustKey(std::wstring_view dir);

    // The Claude GLOBAL config file: <CLAUDE_CONFIG_DIR | %USERPROFILE%>\.claude.json. NOTE the base
    // differs from ClaudeProjectsDir's (which falls back to ~/.claude, a DIRECTORY): this file sits
    // beside it at ~/.claude.json. Empty if unresolvable. [Agentmaster]
    std::wstring ClaudeGlobalConfigPath();

    // PURE (unit-tested): given the RAW text of a .claude.json and a trust key, return the text with
    // projects[<key>].hasTrustDialogAccepted set to true — or nullopt when NO write is needed/safe:
    //   * the key is already trusted (the steady state after the first launch — so a spawn costs one
    //     read and zero writes),
    //   * the text is empty / not parseable / not a JSON object (never rebuild a config we can't
    //     read — the Updater.h "refuse to clobber" rule; this file holds the user's oauth account),
    //   * the splice would produce text that no longer parses, or that doesn't read back as trusted.
    // It is a SURGICAL SPLICE, never a re-serialize: every byte outside the inserted run is
    // preserved verbatim. That is deliberate — Json.h prints numbers through "%g" (6 significant
    // digits), so round-tripping the user's real 130 KB config would silently truncate float fields
    // (lastCost, lastFpsAverage, …). The insertion copies the surrounding indentation so the
    // pretty-printed file stays pretty. [Agentmaster]
    std::optional<std::wstring> SpliceWorkspaceTrust(const std::wstring& configText, const std::wstring& key);

    // Pre-trust the workspace containing `dir` by seeding its ~/.claude.json key, so the next claude
    // launched there never shows the trust dialog. Best-effort + no-throw: returns true only when the
    // workspace is trusted on return (already-trusted counts). Writes ONLY when the flag is missing
    // or false — i.e. once per workspace, ever.
    //
    // Interlocks with Claude's OWN config writer: it guards ~/.claude.json with a proper-lockfile
    // lock at "<path>.lock", whose primitive is an atomic mkdir — so we take the same lock the same
    // way (CreateDirectoryW), briefly, and skip the seed entirely if Claude holds it (fail-open: the
    // dialog shows once more and the next launch retries). A lock left behind by a killed process is
    // broken only once it is far past proper-lockfile's own 10 s staleness horizon. Contention waits
    // are bounded at 12 x 25 ms, and only the first launch in a workspace can wait at all — the
    // already-trusted path never takes the lock — so the launch seam adds one ~1 ms read in steady
    // state and at most ~300 ms once per workspace.
    //
    // This is a deliberate, additive mutation of ~/.claude.json — the second write outside the
    // profile (after the /handover command definitions), gated on AppSettings::trustWorkspaceOnLaunch
    // (default ON). It only ever sets a flag to true; nothing is removed or rewritten. [Agentmaster]
    bool EnsureClaudeWorkspaceTrusted(std::wstring_view dir);

    // Shared spawn PRELUDE — everything that must be true of the world before a managed claude is
    // started in `workingDir` (today: the workspace-trust seed above, gated on the cog's
    // trustWorkspaceOnLaunch). Best-effort: a failure costs one manual click, never the launch.
    //
    // ⚠ Call this from the LAUNCH SEAM, immediately before spawning — NEVER from a spec builder.
    // It WRITES to ~/.claude.json, so folding it into BuildClaudeSpawn/BuildClaudeRestartSpec made
    // merely *describing* a launch mutate the user's global config; the standalone test harness
    // builds specs for fake dirs with trustWorkspaceOnLaunch defaulting ON, so every run seeded a
    // phantom trusted project into the real config. The builders are pure; this is the seam. [Agentmaster]
    void PrepareManagedClaudeWorkspace(std::wstring_view workingDir, const AppSettings& settings);

    // Given a tab's shell process id, find a `claude.exe` running under it (direct child, or deeper:
    // shell -> cmd-shim -> claude) and return that claude's REAL current directory, read from its PEB.
    // Empty if there is no claude descendant or the read fails. This is how the manager correlates a
    // hand-typed `claude` to its transcript WITHOUT shell integration: PowerShell does NOT sync its
    // own process cwd with Set-Location, but it DOES spawn claude with the right cwd — so we read the
    // cwd from the claude process, not the shell. Doubles as scoping: a tab with no claude descendant
    // returns empty and is skipped (so non-claude tabs never bind to a transcript). [Agentmaster]
    std::wstring ClaudeCwdForShell(uint32_t shellPid);

    // Write the shared forwarder + hooks settings into `stateDir`. Idempotent (overwrites
    // so they always match the running build).
    //   stateDir      — the ACTIVE profile dir (AgentmasterStateDir()); both files land directly in it.
    //   settings      — the cog's Claude-session settings the hooks file carries (model / co-authored-by /
    //                   permission mode).
    //   claudeExePath — the native claude.exe the sessions will run (Engine::claudeExePath). It picks the
    //                   hook invocation (SelectHookExecHost): EXEC FORM for a claude >= 2.1.139, else the
    //                   classic shell form. "" (claude not detected, or a caller with no launcher at hand)
    //                   => shell form. ⚠ The file is SHARED by every session of the profile, including a
    //                   hand-typed claude reached through the PATH shim, so pass the real path wherever it
    //                   is known; the last writer decides what the next claude snapshots at its start.
    // Returns {settingsPath, forwarderPath} in backslash form, or empty paths on I/O failure. Throws
    // nothing meaningful for the caller.
    // ⚠ While a connector can answer a question (QuestionHookWanted) and in exec form it also writes the QUESTION hook
    // (BuildAskHookScript, at AskHookScriptPath) and wires it as the file's PermissionRequest entry (INTERACTIVE_TOOLS.md §6):
    // turning the Telegram bot or the Teams connector on or off reaches the claudes that START after the next write (engine
    // init, a spawn, the cog's Save).
    std::pair<std::wstring, std::wstring> MaterializeSharedHookFiles(const std::wstring& stateDir, const AppSettings& settings, std::wstring_view claudeExePath = {});

    /// <summary>
    /// Do the settings name a connector that can answer Claude Code's question dialogs, so that the question hook is worth
    /// its helper process (one PowerShell per OPEN question, ~93 MB while it waits: INTERACTIVE_TOOLS.md §10.4)? The
    /// Telegram bot (`messagingEnabled`), or the Teams connector (`teamsEnabled`) unless `teamsInbound` is "none" — a mirror
    /// takes nothing the owner does in Teams, so it can answer nothing (TEAMS_CHANNEL.md §15.6, §15.12).
    /// </summary>
    /// <remarks>
    /// The hook only makes an answer POSSIBLE: whether a running connector takes a given question is its acceptor's
    /// decision at the door (AskRegistry::Open), and with no taker the helper hears "{}" at once and the PC answers.
    /// </remarks>
    /// <param name="settings">The cog's settings.</param>
    /// <returns>True when the hook is to be written and wired.</returns>
    bool QuestionHookWanted(const AppSettings& settings) noexcept;

    /// <summary>Where the question hook's script lives in a profile: &lt;stateDir&gt;\agentmaster-ask.ps1.</summary>
    /// <param name="stateDir">The ACTIVE profile directory.</param>
    /// <returns>The path (backslash form).</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    std::wstring AskHookScriptPath(const std::wstring& stateDir);

    // Agentmaster (PRESETS, doc/agentmaster/HARNESSES.md §6.1): write the settings file a preset launch
    // passes as --settings — the SAME hooks object as the shared hooks file (BuildHooksSettingsJson, so
    // the two can never drift), the preset's main model as `model`, and the compiled env block.
    // CONTENT-ADDRESSED: <stateDir>\launch-settings\<preset>-<hash>.json, written once and never
    // rewritten. Claude Code WATCHES its settings files, so rewriting a file a running session uses would
    // change that session; an immutable file per distinct content cannot, and every session of one preset
    // with one configuration shares one file. A preset edit, a new hook form after a claude upgrade, or a
    // cog change produces a new name. The file holds no key (the key rides the process env only).
    // An existing file is reused only when its bytes equal the content (else it is broken and rewritten),
    // and every write is ATOMIC (temp + rename): a partial file under a content-addressed name would be
    // reused by every later identical launch.
    //   stateDir      — the ACTIVE profile dir.
    //   settings      — the cog settings (co-authored-by, permission mode, the fallback model).
    //   claudeExePath — the native claude.exe (picks exec-form vs shell-form hooks, like the shared file).
    //   forwarderPath — the shared forwarder (MaterializeSharedHookFiles' second path).
    //   launch        — the compiled launch (its model + settingsEnv).
    // Returns the file's path in backslash form, or "" on I/O failure (the caller then falls back to the
    // shared hooks file and logs it — the session starts without the preset's env rather than not at all).
    std::wstring MaterializeLaunchSettingsFile(const std::wstring& stateDir, const AppSettings& settings, std::wstring_view claudeExePath, const std::wstring& forwarderPath, const CompiledClaudeLaunch& launch);

    // Resolve the real `claude` launcher on PATH (searched as claude.exe/.cmd/.bat, in that
    // order). An Agentmaster shim on PATH, ours or another install's, is never returned: a shim that
    // took one for the real claude would call itself without end. Returns the full path, or empty if
    // claude is not found on PATH. Used to author the hand-typed-adoption shim (where a .cmd launcher
    // is fine — the shim re-invokes it).
    std::wstring ResolveRealClaude();

    // Agentmaster (native-exe-only policy). Resolve the NATIVE claude.exe to LAUNCH — the only
    // supported runtime (the whole Fleet Observer + PEB enrichment are claude.exe-keyed; a pure-Node
    // `claude` is unsupported). Resolution order:
    //   1. `overridePath` — if non-empty it MUST exist AND end ".exe" (else => empty: an invalid
    //      override is "not detected", and the Settings UI flags it).
    //   2. `claude.exe` on PATH (EXACT leaf — never a .cmd/.bat).
    //   3. `<home>\.local\bin\claude.exe` (the native installer's default location).
    //   4. FOLLOW a `claude.cmd`/`.bat` on PATH to its npm native binary — `<launcherDir>\node_modules\
    //      @anthropic-ai\...\claude.exe` (this is "a .cmd is OK *iff* it points to the exe"; the .cmd is
    //      never launched, only used as a breadcrumb to the real exe).
    // Empty => no native claude.exe anywhere ⇒ the app GATES all claude interactions. NEVER returns a
    // .cmd/.bat. `ResolveClaudeExeIn` is the OS-light, unit-testable core: it takes the PATH dirs +
    // home explicitly (so the harness points it at temp dirs) and only does file-existence checks;
    // `ResolveClaudeExe` gathers PATH + USERPROFILE from the environment and delegates to it.
    std::wstring ResolveClaudeExeIn(std::wstring_view overridePath, const std::vector<std::wstring>& pathDirs, std::wstring_view homeDir);
    std::wstring ResolveClaudeExe(std::wstring_view overridePath = {});

    // Agentmaster (native-exe-only policy — the "Claude not detected" install prompt). Detect a LEGACY
    // npm/Node claude LAUNCHER on PATH: the first `claude.cmd`/`claude.bat` found, returned as a FULL
    // path (empty if none). This is the case that STILL shows the not-found modal even though "npm claude
    // is installed" — a .cmd/.bat whose FollowNpmCmdToExe found no native binary behind it (the pure-Node
    // CLI); the modal offers `<that launcher> install` (the npm->native migration) for it. Deliberately
    // the INVERSE of ResolveClaudeExe (which only ever returns a native .exe): here we WANT the .cmd/.bat,
    // by full path, so `claude install` runs the REAL npm launcher and bypasses our --settings shim.
    // `excludeDir` (normalized, trailing-slash) is skipped case-insensitively — the caller passes OUR
    // <profile>\shim dir so a legacy claude isn't falsely detected as our own prepended shim claude.cmd.
    // `...In` is the OS-light, unit-testable core (PATH dirs in); the wrapper gathers PATH + the shim dir
    // from the environment.
    std::wstring NpmClaudeLauncherInPath(const std::vector<std::wstring>& pathDirs, std::wstring_view excludeDir = {});
    std::wstring NpmClaudeLauncherOnPath();

    // Agentmaster (Codex managed-session support). Resolve the `codex` launcher to spawn a managed
    // Codex session, as a FULL PATH. Same ConPTY/CreateProcessW hazard as claude — a bare `codex`
    // token appends only ".exe", ignores PATHEXT, and so misses an npm `codex.cmd`, dying with
    // 0x80070002 (ERROR_FILE_NOT_FOUND) — so we resolve the full path and BuildCodexCommandline runs
    // it by path (a .exe directly; a .cmd/.bat via `cmd /c`). Unlike ResolveClaudeExe this is NOT
    // native-exe-only: the Fleet Observer finds codex.exe as a DESCENDANT of the tab shell, so a
    // .cmd/.bat that re-execs the native binary is fine. Resolution: codex.exe / codex.cmd /
    // codex.bat on PATH (per-dir, .exe preferred), then <home>\.local\bin\codex.exe. Empty if codex
    // is not found anywhere (the spawn then falls back to the bare `codex` token + the error).
    std::wstring ResolveCodexLauncher();

    /// <summary>The PowerShell 7 that sessions run in, as found on this PC (POWERSHELL7.md §1).</summary>
    struct PowerShell7Found
    {
        /// <summary>Its pwsh.exe as a full path; "" = this PC has none.</summary>
        std::wstring exe;
        /// <summary>Its version; nullopt when the file says none (the Microsoft Store's alias is an empty file).</summary>
        std::optional<ClaudeFileVersion> version;
        /// <summary>Where it was found, for Settings and the log: "set in Settings", "on PATH", "in Program Files", ….</summary>
        std::wstring where;
    };

    /// <summary>The places PowerShell 7 is looked for in, so the harness can point the search at folders of its own.</summary>
    struct PowerShell7Places
    {
        /// <summary>PATH's folders, in order.</summary>
        std::vector<std::wstring> pathFolders;
        /// <summary>Folders that hold one folder per version, as Microsoft's MSI lays them out: C:\Program Files\PowerShell.</summary>
        std::vector<std::wstring> versionFolders;
        /// <summary>Single files, each with its words for PowerShell7Found::where, in order.</summary>
        std::vector<std::pair<std::wstring, std::wstring>> files;
        /// <summary>Whether an installer is still at work on this pwsh.exe. Such a one is passed over: it cannot run yet. Empty =
        /// never.</summary>
        std::function<bool(const std::wstring& exe)> unfinished;
    };

    /// <summary>
    /// Finds PowerShell 7 among the places given: the user's own choice, then PATH, then the version folders (a stable one before a
    /// preview, then the newest), then the single files.
    /// </summary>
    /// <remarks>
    /// Its exe is pwsh.exe, never powershell.exe: that one is Windows PowerShell 5.1, whose file version is Windows' own (10.0),
    /// so a version check alone would take it for a newer PowerShell. PowerShell Core 6 is a pwsh.exe too, and only its version tells.
    /// </remarks>
    /// <param name="overridePath">The path from Settings ("" = none). One that is no PowerShell 7 is passed over, not an error.</param>
    /// <param name="places">Where to look.</param>
    /// <param name="versionOf">Reads a file's version; the harness gives its own. Empty = ReadClaudeFileVersion.</param>
    /// <returns>The one to use; `exe` is "" when there is none.</returns>
    /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
    PowerShell7Found FindPowerShell7In(std::wstring_view overridePath, const PowerShell7Places& places, const std::function<std::optional<ClaudeFileVersion>(const std::wstring&)>& versionOf = {});

    /// <summary>
    /// Finds PowerShell 7 on this PC, however it was installed: Microsoft's MSI, the Microsoft Store, winget, scoop, a .NET tool, or
    /// a ZIP the user named in Settings. The same places Windows Terminal looks in for its PowerShell profile, and PATH.
    /// </summary>
    /// <remarks>
    /// Always a full path: ConPTY's CreateProcessW appends only ".exe" and ignores PATHEXT, and a PowerShell that was installed a
    /// moment ago is on no running program's PATH yet. A few file checks (a millisecond); Engine::pwshExePath caches the answer.
    /// </remarks>
    /// <param name="overridePath">AppSettings::powerShell7Path.</param>
    /// <returns>It; `exe` is "" when this PC has none, and then no session can start (EnsurePowerShell7Available).</returns>
    /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
    PowerShell7Found FindPowerShell7(std::wstring_view overridePath);

    /// <summary>Whether a pwsh.exe found earlier can be started now: it is still there, and no installer is at work on it.</summary>
    /// <remarks>
    /// Microsoft's installer copies several hundred files, pwsh.exe among the first: for 5 to 7 s it is there and cannot run
    /// (measured), so a session started then died at once. The same goes for an update of PowerShell while Agentmaster runs.
    /// </remarks>
    /// <param name="exe">The full path.</param>
    /// <returns>True when a session can be started in it. A file check and one system call.</returns>
    /// <exception cref="std::bad_alloc">If a path cannot be allocated (only while an installer runs).</exception>
    bool PowerShell7Usable(const std::wstring& exe);

    /// <summary>
    /// Tells the quoting which PowerShell sessions run in (PsProgramArgument, PsEscapedCost). The engine calls it with every one it
    /// takes; until then the rule of 7.3 and later applies.
    /// </summary>
    /// <param name="found">The one sessions run in. A file that says no version counts as a current one: it is the Microsoft Store's
    /// alias, and the Store keeps its PowerShell up to date.</param>
    void UsePowerShell7(const PowerShell7Found& found) noexcept;

    /// <summary>
    /// The three files the generated `claude` shims name, as full paths with backslashes.
    /// </summary>
    struct ClaudeShimPaths
    {
        /// <summary>The claude the shim runs: whatever PATH finds without the shim (claude.exe, or npm's claude.cmd).</summary>
        std::wstring realClaude;
        /// <summary>The hooks file it adds with --settings.</summary>
        std::wstring settings;
        /// <summary>The permission switch: while this file exists the shim also passes --dangerously-skip-permissions.</summary>
        std::wstring skipPermissionsFile;
    };

    /// <summary>
    /// The `claude.cmd` shim's text (HOOKS.md "The claude shim"). Pure, so the harness runs the result in the real cmd and
    /// PowerShell with awkward prompts and folders.
    /// </summary>
    /// <remarks>
    /// Its predecessor put the arguments between quotes of its own and ran the prompt's | and &amp; as commands: check a change
    /// here by running it, never by reading it. Two limits belong to every .cmd and cannot be fixed inside one: %NAME% in a
    /// prompt is expanded by cmd, and PowerShell hands a prompt that holds both a double quote and an &amp; to cmd unquoted.
    /// </remarks>
    /// <param name="paths">The files to name.</param>
    /// <param name="folders">Environment variables with their values. One of them stands for the first part of a path that is not
    /// plain ASCII (a Windows user called José), because cmd cannot read such a path in a script.</param>
    /// <returns>The script, with CRLF line ends.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring BuildClaudeShimCmd(const ClaudeShimPaths& paths, const std::vector<std::pair<std::wstring, std::wstring>>& folders);

    /// <summary>The extensionless `claude` shim for Git Bash and other POSIX shells: the same rules as the .cmd, without its
    /// quoting trouble.</summary>
    /// <param name="paths">The files to name (written with forward slashes, in UTF-8).</param>
    /// <returns>The script, with LF line ends.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring BuildClaudeShimSh(const ClaudeShimPaths& paths);

    /// <summary>
    /// Turns the shims' --dangerously-skip-permissions on or off (AppSettings::shimSkipPermissions), for the next claude typed.
    /// </summary>
    /// <remarks>
    /// It adds or removes one small file the scripts look for and never rewrites the scripts: cmd reads a running script again
    /// after every command, so a rewrite under a claude that runs for hours would make cmd go on somewhere in the new text.
    /// </remarks>
    /// <param name="stateDir">The profile folder.</param>
    /// <param name="skip">True = pass the flag.</param>
    /// <returns>False when the file could not be written or removed (logged as [shim]); true otherwise, also when there is no shim.</returns>
    bool SetClaudeShimSkipsPermissions(const std::wstring& stateDir, bool skip);

    /// <summary>
    /// Writes the transparent `claude` PATH shim into &lt;stateDir&gt;\shim: claude.cmd for cmd and PowerShell, and an extensionless
    /// POSIX `claude` for git-bash. Each passes every argument on to the real claude and adds `--settings &lt;settingsPath&gt;`
    /// unless the caller passed --settings. With the returned folder first on PATH, a HAND-TYPED `claude` in any shell fires
    /// Agentmaster's hooks, so a `+`-tab session is adopted into observe + control.
    /// </summary>
    /// <remarks>Engine start only: a later rewrite could disturb a shim that is running (SetClaudeShimSkipsPermissions).</remarks>
    /// <param name="stateDir">The profile folder.</param>
    /// <param name="settingsPath">The hooks file, in backslash form.</param>
    /// <param name="skipPermissions">Whether the shims also pass --dangerously-skip-permissions (AppSettings::shimSkipPermissions).</param>
    /// <returns>The shim folder, or "" when no real claude is on PATH or the folder cannot be made (the caller then leaves PATH
    /// alone). A script that could not be written is logged, and the earlier one stays.</returns>
    /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
    std::wstring MaterializeClaudeShim(const std::wstring& stateDir, const std::wstring& settingsPath, bool skipPermissions);

    // Publish the live bridge pipe to <stateDir>\bridge.json ({pid,pipe}) so a forwarder
    // whose process did not inherit CCMGR_HOOK_PIPE can still discover the bridge.
    void WriteBridgeDiscovery(std::wstring_view pipeName);

    // Agentmaster (COMMANDS.md — the /handover integration). Ensure the `/handover` slash-command
    // DEFINITION exists at <configDir>\commands\handover.md — the file that makes a typed
    // `/handover <context-or-filepath>` a real Claude Code command (an unknown command is rejected
    // client-side and never reaches the transcript). Its body instructs Claude to write ONE
    // handover markdown via the Write tool — exactly the signal the CommandWatch's markdown await
    // keys on — and (since the content-injection change) to write it AS the successor's first user
    // message, because the file's content is injected verbatim. Write policy: create-if-absent,
    // PLUS a VERSION-AWARE UPGRADE — a file whose SHA-256 matches a PRIOR shipped version
    // (ShippedHandoverCommandHashes) is ours, untouched by the user, and is silently upgraded to
    // the current text; anything else — the user's own /handover, or an edited copy of ours — is
    // NEVER overwritten (the ApplyEnvDefaults discipline: a user edit sticks forever). Still the
    // deliberate, additive write into the user's GLOBAL ~/.claude config, inert until the command
    // is typed; the one place Agentmaster writes outside its profile (COMMANDS.md §6). Returns the
    // file's full path ("" on I/O failure), whether created, upgraded, or already present.
    // `...In` takes the Claude CONFIG dir explicitly (the unit-testable core; the harness points it
    // at a temp dir so tests never touch the real ~/.claude); the wrapper resolves
    // CLAUDE_CONFIG_DIR > ~/.claude, exactly like ClaudeProjectsDir.
    std::wstring EnsureHandoverCommandFileIn(const std::wstring& configDir);
    std::wstring EnsureHandoverCommandFile();

    // The ordered shipped-version history of the /handover command definition, as the SHA-256
    // (lowercase hex) of each version's UTF-8 bytes exactly as they are written to disk — oldest
    // first, the LAST entry being the digest of the CURRENT text (ShippedHandoverCommandText, what
    // EnsureHandoverCommandFile writes). Exposed for the upgrade rule + its tests: an on-disk file
    // whose digest matches any PRIOR entry is a pristine older OURS and upgrades to the current
    // text; anything else is user-owned and untouched. DIGESTS, not the texts: recognizing "a
    // version we shipped, unmodified" is a content-IDENTITY question, so a superseded version costs
    // one 64-char line instead of a frozen multi-KB literal (the texts stay in git history). The
    // list is APPEND-ONLY — editing or dropping an entry orphans every install still on that
    // version (it would read as user-owned and never upgrade again).
    const std::vector<std::string_view>& ShippedHandoverCommandHashes();

    // The CURRENT /handover definition text (the last version of the history above; its digest is
    // ShippedHandoverCommandHashes().back(), an identity the engine harness asserts so a text edit
    // without an appended digest fails the suite).
    std::wstring_view ShippedHandoverCommandText();

    // Agentmaster (COMMANDS.md — the /handover-here integration): the IN-PLACE twin of /handover.
    // Its OWN definition file at <configDir>\commands\handover-here.md under the SAME write policy
    // (create-if-absent + the version-aware upgrade; a user edit sticks forever) and the SAME
    // await-signal contract ("use the Write tool", the `HANDOVER-<topic>.md` leaf) — but the
    // briefed outcome differs: instead of opening a successor TAB beside the origin, Agentmaster
    // RESTARTS the origin tab in place into a fresh "New Session Here -> Default" conversation
    // (the origin is archived, resumable from the Sessions browser) and injects the document as
    // its first user message. Same wrappers/returns as the /handover pair above.
    std::wstring EnsureHandoverHereCommandFileIn(const std::wstring& configDir);
    std::wstring EnsureHandoverHereCommandFile();

    // The /handover-here definition's shipped-version history + current text — the
    // ShippedHandoverCommandHashes contract verbatim: SHA-256 per version, oldest first, the LAST
    // entry being the current text's digest, entries frozen forever, only ever APPEND.
    const std::vector<std::string_view>& ShippedHandoverHereCommandHashes();
    std::wstring_view ShippedHandoverHereCommandText();

    // Agentmaster (COMMANDS.md §5b — the /handover-standby integration): the FILL-NOT-SEND member
    // of the family. Its OWN definition file at <configDir>\commands\handover-standby.md under the
    // SAME write policy and the SAME await-signal contract ("use the Write tool", the
    // `HANDOVER-<topic>.md` leaf) — but the briefed outcome is a handover IN STANDBY: each file's
    // successor opens as a new tab like /handover, and the document is TYPED into that session's
    // input box WITHOUT being submitted (BuildPromptFill — the bracketed paste minus the submit
    // CR), so the briefing sits exactly one Enter away and NOTHING runs until the user sends it.
    // Same wrappers/returns as the /handover pair above.
    std::wstring EnsureHandoverStandbyCommandFileIn(const std::wstring& configDir);
    std::wstring EnsureHandoverStandbyCommandFile();

    // The /handover-standby definition's shipped-version history + current text — the same frozen
    // append-only digest contract as its two siblings.
    const std::vector<std::string_view>& ShippedHandoverStandbyCommandHashes();
    std::wstring_view ShippedHandoverStandbyCommandText();

    // The shared core BOTH shipped-definition writers route through, so the write policy can never
    // drift between the two files (COMMANDS.md §6): create-if-absent PLUS the version-aware upgrade
    // — an existing file whose SHA-256 matches a PRIOR entry of `shippedHashes` (the command's full
    // history, oldest first, CURRENT text's digest last) is rewritten with `currentText`; anything
    // else is left exactly as it is. Returns the definition's full path ("" only on a failed
    // create). Exposed for the harness: the real histories carry digests only, so a prior version's
    // bytes no longer exist to lay on disk — the upgrade/leave-alone policy is unit-tested over a
    // SYNTHETIC command whose own "prior version" text the test still holds.
    std::wstring EnsureShippedCommandFileIn(const std::wstring& configDir,
                                            std::wstring_view fileLeaf,
                                            const std::vector<std::string_view>& shippedHashes,
                                            std::wstring_view currentText,
                                            std::wstring_view logLabel);

    // ---- CUSTOMIZABLE COMMAND NAMES (COMMANDS.md §6a — the cog's "Commands" tab) ----
    // A /handover-family command can be RENAMED: its definition then lives at <configDir>\commands\
    // <name>.md and its text mentions "/<name>" instead of "/<defaultName>" (the self-invocation
    // guard tells the user what to TYPE, so the token must match the file's actual name). The
    // shipped-version histories stay DIGESTS OF THE DEFAULT-NAME TEXTS — so identity questions
    // about a custom-named file first normalize its bytes BACK to the default-name form and then
    // hash. That one trick makes every shipped version recognizable under ANY name without ever
    // freezing per-name digests: render(text, name) and the byte normalization are exact inverses
    // (both substitute the "/<word>" token at a word boundary only; names are ASCII slugs —
    // NormalizeCommandName — so the UTF-8 byte substitution can never split a multi-byte char).

    // Render a shipped command text for a custom name: every "/<defaultName>" token (word-boundary
    // bounded, so a "/handover" can never corrupt a "/handover-here" mention) becomes
    // "/<commandName>". commandName == defaultName returns the text verbatim.
    std::wstring RenderShippedCommandText(std::wstring_view text, std::wstring_view defaultName, std::wstring_view commandName);

    // The identity inverse over a file's raw UTF-8 bytes: every "/<commandName>" token becomes
    // "/<defaultName>", so the result can be SHA-256'd against the shipped history. commandName ==
    // defaultName returns the bytes verbatim.
    std::string NormalizeCommandBytesForIdentity(std::string_view bytes, std::wstring_view defaultName, std::wstring_view commandName);

    // The name-aware EnsureShippedCommandFileIn: materialize <commandName>.md carrying
    // RenderShippedCommandText(currentText, defaultName, commandName), under the SAME write policy
    // (create-if-absent + the version-aware upgrade, digest identity through the byte
    // normalization above; a user-edited file is NEVER overwritten). Returns the file's full path
    // ("" on failure / degenerate input).
    std::wstring EnsureShippedCommandFileNamedIn(const std::wstring& configDir,
                                                 std::wstring_view defaultName,
                                                 const std::vector<std::string_view>& shippedHashes,
                                                 std::wstring_view currentText,
                                                 std::wstring_view logLabel,
                                                 std::wstring_view commandName,
                                                 std::wstring_view writePath = {});

    // ---- CUSTOMIZABLE WRITE LOCATION (COMMANDS.md §6c — the cog's "Handover file location") ----
    // WHERE the family tells Claude to write its HANDOVER-<topic>.md briefings. FOLDER-ONLY: the
    // file NAME contract is untouched (the file-match regex, the one-successor-per-file fan-out and
    // delete-after all key on it) — only the directory moves. The shipped texts carry ONE
    // "WRITE IT IN: <phrase>" line whose phrase is the shipped default (the session scratchpad);
    // materializing renders the configured location into it, and identity questions fold whatever
    // is there BACK to the shipped phrase before hashing. Unlike the name pair, the inverse is
    // DELIMITED (marker .. end of line), so it needs no per-install marker and still recognizes a
    // location someone changed by hand. KEEP THE MARKER + A ONE-LINE PHRASE in every future text.

    // The one-line phrase a configured write path renders to: the shipped scratchpad sentence for
    // "" / "scratchpad", "the current working directory" for "./", else the value backtick-quoted
    // with a create-if-missing note (absolute vs relative-to-the-working-directory).
    std::wstring CommandWritePathPhrase(std::wstring_view writePath);

    // Render a shipped command text for a configured write path (a no-op for the shipped default).
    std::wstring RenderShippedCommandWritePath(std::wstring_view text, std::wstring_view writePath);

    // The identity inverse over a file's raw UTF-8 bytes: every "WRITE IT IN: …" line's phrase
    // becomes the shipped one, so the result can be SHA-256'd against the shipped history. A text
    // without the marker (every pre-§6c version) is returned verbatim — which is exactly what keeps
    // those versions matching their own historical digests.
    std::string NormalizeCommandWritePathBytesForIdentity(std::string_view bytes);

    // What a definition file on disk IS, relative to what Agentmaster would write now — the cog's
    // honesty line + the gate for its Reinstall button. (The enum lives in SessionModels.h so the
    // UI headers can hold one without pulling in this header's spawn machinery.)
    ShippedCommandFileState InspectShippedCommandFileNamedIn(const std::wstring& configDir,
                                                            std::wstring_view defaultName,
                                                            const std::vector<std::string_view>& shippedHashes,
                                                            std::wstring_view currentText,
                                                            std::wstring_view commandName,
                                                            std::wstring_view writePath = {});

    // The user-initiated, confirmed OVERWRITE of a definition file, digest regardless — the escape
    // hatch for a hand-edited definition, which the normal policy freezes forever (and which would
    // therefore keep pointing at the old write location). Returns the path ("" on failure).
    std::wstring ForceReinstallShippedCommandFileNamedIn(const std::wstring& configDir,
                                                         std::wstring_view defaultName,
                                                         std::wstring_view currentText,
                                                         std::wstring_view logLabel,
                                                         std::wstring_view commandName,
                                                         std::wstring_view writePath = {});

    // Remove <configDir>\commands\<commandName>.md IFF its (name-normalized) digest matches ANY
    // shipped version of this command — i.e. it is OURS and untouched, under whatever name. The
    // rename/disable migration: the old file goes away so Claude stops offering a dead command.
    // A user-edited (or foreign same-named) file never matches and is LEFT IN PLACE; returns
    // whether the file was actually deleted (logged "[engine] <label> command removed …").
    bool RemoveShippedCommandFileNamedIn(const std::wstring& configDir,
                                         std::wstring_view defaultName,
                                         const std::vector<std::string_view>& shippedHashes,
                                         std::wstring_view logLabel,
                                         std::wstring_view commandName);

    // The per-command engine-init reconcile (COMMANDS.md §6a): when the previously-materialized
    // name (the durable AppSettings marker; "" == nothing materialized) differs from what is now
    // wanted (configuredName, or nothing when !enabled), migrate the old file away (the ours-only
    // Remove above), then materialize the configured name (the named Ensure). Returns the NEW
    // marker value — configuredName on success, "" when disabled or the write failed (a failed
    // write self-heals: next init sees marker "" and just materializes again).
    std::wstring ReconcileShippedCommandFileIn(const std::wstring& configDir,
                                               std::wstring_view defaultName,
                                               const std::vector<std::string_view>& shippedHashes,
                                               std::wstring_view currentText,
                                               std::wstring_view logLabel,
                                               std::wstring_view previouslyMaterializedName,
                                               std::wstring_view configuredName,
                                               bool enabled,
                                               std::wstring_view writePath = {});

    // The per-command values every family-level entry below reports, in ONE named shape (the
    // family grew to three commands, so the old std::pair returns became these — structured
    // bindings still read them positionally: `const auto [ho, hh, hs] = …`).
    struct HandoverFamilyNames
    {
        std::wstring handover;
        std::wstring here;
        std::wstring standby;
    };
    struct HandoverFamilyFileStates
    {
        ShippedCommandFileState handover{ ShippedCommandFileState::Missing };
        ShippedCommandFileState here{ ShippedCommandFileState::Missing };
        ShippedCommandFileState standby{ ShippedCommandFileState::Missing };
    };

    // The engine-init entry: reconcile ALL /handover-family definition files against the
    // settings' configured names/enables (each command through ReconcileShippedCommandFileIn).
    // Returns the materialized names { handover, here, standby } — the values the engine RMWs
    // back into the AppSettings markers. The `In` form takes the Claude config dir explicitly
    // (the unit-testable core); the wrapper resolves CLAUDE_CONFIG_DIR > ~/.claude like
    // EnsureHandoverCommandFile.
    HandoverFamilyNames ReconcileHandoverCommandFilesIn(const std::wstring& configDir, const AppSettings& settings);
    HandoverFamilyNames ReconcileHandoverCommandFiles(const AppSettings& settings);

    // COMMANDS.md §6c — the three family-level entries the Settings cog drives, all keyed on the
    // LIVE (materialized) command names so they act on the definition files actually in use, and
    // none of them rename/migrate anything (a rename stays restart-applied — §6a):
    //  * Refresh   — re-render the live definitions with the CURRENT write location (the cog's Save
    //                calls it, which is what makes the location apply with no restart). Honors the
    //                normal write policy: a user-edited definition is left frozen.
    //  * Reinstall — the confirmed OVERWRITE of the files, digest regardless (the escape hatch).
    //  * Inspect   — what each file currently IS (the cog's status line + the Reinstall nudge).
    // Each returns per-command values in { handover, here, standby } order; a command with no
    // definition to act on (disabled, nothing materialized) yields "" / Missing.
    HandoverFamilyNames RefreshHandoverCommandWritePathIn(const std::wstring& configDir, const AppSettings& settings);
    HandoverFamilyNames RefreshHandoverCommandWritePath(const AppSettings& settings);
    HandoverFamilyNames ReinstallHandoverCommandFilesIn(const std::wstring& configDir, const AppSettings& settings);
    HandoverFamilyNames ReinstallHandoverCommandFiles(const AppSettings& settings);
    HandoverFamilyFileStates InspectHandoverCommandFilesIn(const std::wstring& configDir, const AppSettings& settings);
    HandoverFamilyFileStates InspectHandoverCommandFiles(const AppSettings& settings);

    // COMMANDS.md §6b (successor shaping — the TITLE rewrite): the successor-title CANDIDATE under
    // the user's regex find/replace pair, or "" when the rewrite does not apply — findRegex unset,
    // invalid (RegexUtil.h), matching nowhere in the origin title, or producing a
    // whitespace-only result (a title must never go empty/blank — Rule #11). On "" the caller
    // falls back to the classic DeriveSuffixedTitle "(handover)" naming, so the rewrite can only
    // ever IMPROVE a title, never lose one. $1-style backrefs honored, every occurrence replaced
    // (RegexReplace); the result is trimmed and, degenerate-guarded like DeriveSessionTitle,
    // capped at 255 chars (252 + "..."). PURE + unit-tested; the caller still uniqueness-bumps
    // the candidate past registry titles exactly like the default naming.
    std::wstring DeriveHandoverSuccessorTitle(std::wstring_view originTitle, std::wstring_view findRegex, std::wstring_view replacement);

    // COMMANDS.md §6b (successor shaping — the per-MESSAGE hints): a /handover(-here/-standby)
    // message may LEAD with a model pick and/or an explicit bracketed successor TITLE, each
    // overriding its configured counterpart (the "Successor model" combo / the title rewrite +
    // classic "(handover)" naming) for THAT handover alone:
    //   `/handover [fable] do a b c`               (model)
    //   `/handover fable 5: fix the tests`         (model, bare form)
    //   `/handover [fable] [my title] do a b c`    (model + title)
    //   `/handover-standby [my title] fix x`       (title alone — the first bracket matched no
    //                                               model, so it FELL BACK to the title slot)
    // Given the command's ARGS (the transcript echo's <command-args>, delivered on the fire) and
    // the launchModels spec, returns both hints ("" == that hint absent — the configured behavior
    // applies).
    //
    // MODEL matching is PARTIAL + CASELESS + CHARACTERS-ONLY: both the typed hint and each entry's
    // TWO sides (the display name AND the model id, ParseLaunchModels) fold to lowercase [a-z0-9]
    // (spaces/dots/hyphens/brackets dropped), and the hint matches an entry when it is a SUBSTRING
    // of either folded side — "fable" hits the shipped "Fable"/"fable" and equally a user's pinned
    // "Fable 5"/"claude-fable-5"; "sonnet" hits "claude-sonnet-5". First matching entry in list
    // order wins. PRESET entries (the "Name | @<id>" lines LaunchMenuSpecFrom appends, HARNESSES.md
    // §8.2) are stricter, because a preset moves the successor to another provider and bill: only
    // the BRACKETED form picks one, and only when the hint is a PREFIX of the preset's folded name
    // ("[mimo flash]", "[glm 5.3]") — a bare "open the PR" can never land on "... · OpenRouter".
    // Only the args' FIRST LINE's
    // LEADING portion is consulted:
    //   * `[hint]` — the explicit bracketed form: the bracket body is the hint (any non-empty fold;
    //     an absurdly long bracket or a no-match is not a model — it FALLS BACK to the TITLE slot
    //     below; an UNTERMINATED first bracket reads as no hints at all — plain context);
    //   * bare leading word(s) — the FIRST word must hit on its own (and fold to >= 3 chars — a
    //     stray "a"/"do" can never accidentally pick a model), then the hint greedily EXTENDS one
    //     word at a time (up to 4) while the longer fold still matches, longest match winning —
    //     so "fable 5 do x" resolves "fable5" (not just "fable") and stops before "do".
    // TITLE is BRACKETED ONLY, in one of two positions: the FIRST bracket when its body matches no
    // model (or none are configured — the fallback semantics), or the NEXT token right after a
    // recognized model hint (bracketed or bare — "fable 5 [my title] fix x" works too). The body
    // is taken VERBATIM (any characters — "[my asd \n !!_ title]" keeps its punctuation and its
    // LITERAL backslash-n exactly as typed), edge-trimmed, "" when blank, degenerate-capped at 255
    // (252 + "...") like every title path. Deeper brackets are never consulted (a "[x]"
    // mid-sentence stays context). The caller gives the explicit title precedence over the §6b
    // find/replace rewrite AND the classic "(handover)" naming; its registry uniqueness bump still
    // applies (a fan-out's later files walk "<title> (handover)" / "(handover 2)" …).
    // The hints are NOT stripped from anything: the origin already received the full text as
    // $ARGUMENTS (harmless context), and the successor's first message is the FILE content. PURE
    // (ParseLaunchModels over the spec, no I/O) + unit-tested.
    struct HandoverArgsHints
    {
        std::wstring modelId; // "" == no model hint (the per-command combo / Default applies)
        std::wstring title; // "" == no explicit title (the rewrite / "(handover)" naming applies)
    };
    HandoverArgsHints ParseHandoverArgsHints(std::wstring_view args, std::wstring_view launchModelsSpec);
    // The model-only view of the same parse (the §6b original signature) — delegates to
    // ParseHandoverArgsHints, ONE parser, so the two can never disagree.
    std::wstring PickModelFromArgsHint(std::wstring_view args, std::wstring_view launchModelsSpec);

    // Build a complete spawn spec and ensure the shared hook files exist. `pipeName` is the
    // live HooksBridge pipe (HookPipeName(pid)). If `resumeSessionId` is non-empty, the spec
    // RESUMES that conversation (claude --resume <id>) and reuses the id; otherwise a fresh
    // id is generated. The id is always exported as CCMGR_SESSION_ID for hook correlation.
    // If `forkFromSessionId` is non-empty (Agentmaster), the spec FORKS that conversation: a fresh
    // id is minted as the spec id (the fork TARGET) and the commandline resumes <forkFromSessionId>
    // with --fork-session, so the source transcript is never written to. Mutually exclusive with
    // resumeSessionId; if both are set, fork wins.
    // `claudeLauncher` (the real claude full path, resolved by the engine before the shim is on PATH)
    // is threaded to BuildClaudeCommandline so the spawn launches claude BY FULL PATH — the npm
    // `claude.cmd` via `cmd /c`, a native claude.exe directly — instead of a bare `claude` token that
    // ConPTY's CreateProcessW can only resolve as claude.exe (no PATHEXT). Empty => bare-token fallback.
    // `targetSessionId` (Agentmaster): the id the spawn should take INSTEAD of a freshly minted one.
    //   - A fork: a GENUINE fork leaves this empty (mint a new id). A RESTORE re-fork — re-materializing a
    //     NEVER-MESSAGED fork whose own `<id>.jsonl` was never written (its first turn never ran) — passes
    //     the fork's EXISTING id here so it forks back into the same id, preserving its identity (and the
    //     WindowRecord tab ref) across the restart rather than churning a new id every reopen. Collision-free
    //     because a transcript-less fork's id is unused on disk.
    //   - A FRESH launch (MESSAGING.md §21.17): a caller that must know the id BEFORE the tab exists passes
    //     one it minted with NewSessionId — the Telegram bot's new-thread picker binds the user's thread to
    //     it, so the thread becomes the session's topic the moment the session is live. Collision-free for
    //     the same reason: a freshly minted GUID names no transcript.
    //   Ignored for a resume (the resumed id is the spec id).
    // `modelOverride` (Agentmaster, launch-model picker): non-empty => the commandline carries
    // ` --model <id>` (see BuildClaudeCommandline). Ignored when `launch` is given: the compiled launch's
    // own model applies. The launch seams no longer pass a raw pick here — they compile it into `launch`
    // (LaunchPresetsOs.h), which is also what makes the pick stick to the session (the launchArgs snapshot).
    // `initialPrompt` (Agentmaster, COMMANDS.md — the /handover successor): non-empty => the
    // commandline carries it as the trailing positional prompt claude submits as the session's
    // FIRST turn (see BuildClaudeCommandline). Per-launch only, never persisted: a restart/resume
    // must not re-submit it (the turn already ran and lives in the transcript).
    // `launch` (Agentmaster, PRESETS): the compiled preset or model pick (nullptr = the plain spawn,
    // byte-identical to before). It supplies --model, the command-line additions, the AM_PRESET stamp
    // and the key variable (spec.env + spec.authTokenEnv), and — when it carries env values — a launch
    // settings file instead of the shared hooks file (MaterializeLaunchSettingsFile). The caller owns
    // refusing a launch whose compile failed (CompiledClaudeLaunch::error); this builder does not check.
    ClaudeSpawnSpec BuildClaudeSpawn(std::wstring_view workingDir, std::wstring_view title, std::wstring_view pipeName, std::wstring_view resumeSessionId, const AppSettings& settings, std::wstring_view forkFromSessionId = {}, std::wstring_view claudeLauncher = {}, std::wstring_view targetSessionId = {}, std::wstring_view modelOverride = {}, std::wstring_view initialPrompt = {}, const CompiledClaudeLaunch* launch = nullptr);

    // Build a spec to RELAUNCH an existing managed conversation IN PLACE — the tab's connection died and
    // the user hit "Restart session" (WT's restartConnection). Unlike BuildClaudeSpawn it NEVER mints a
    // new id: it KEEPS <sessionId> and picks the relaunch form from the CURRENT on-disk state —
    //   * a transcript exists                      -> RESUME it (claude --resume <id>);
    //   * none, but `forkParentId` still has one   -> RE-FORK from the parent INTO the same id
    //     (claude --resume <parent> --fork-session --session-id <id> — the _LaunchClaudeSession
    //     [restore->refork] recipe: a NEVER-MESSAGED fork writes no transcript until its first turn, so
    //     a plain fresh relaunch would silently replace the forked branch with an EMPTY conversation);
    //   * neither                                  -> FRESH reusing <sessionId> (claude --session-id <id>
    //     — collision-free since the id is unused on disk, keeps the registry/tab/injector binding stable).
    // It must be used INSTEAD of replaying the original launch commandline, which is `--session-id
    // <id>` for a fresh launch (collides with the now-existing transcript) or a `--fork-session` form for a
    // fork (would re-fork a since-grown id). `claudeLauncher` is the resolved full path (BuildClaudeSpawn
    // semantics); `forkParentId` is the session's persisted fork SOURCE (SessionInfo::forkParentId; empty
    // for a non-fork or once the fork produced content).
    // `launch` (Agentmaster, PRESETS): the session's compiled launchArgs snapshot (nullptr = none, the
    // plain relaunch). A restart is "the same session again", so it MUST carry the session's preset or
    // model — RESTART.md defect 5 ("launch flags are dropped") for a preset session would mean the
    // conversation silently moves to another provider and model. Same semantics as BuildClaudeSpawn's.
    ClaudeSpawnSpec BuildClaudeRestartSpec(std::wstring_view workingDir, std::wstring_view title, std::wstring_view pipeName, std::wstring_view sessionId, const AppSettings& settings, std::wstring_view claudeLauncher = {}, std::wstring_view forkParentId = {}, const CompiledClaudeLaunch* launch = nullptr);
}
