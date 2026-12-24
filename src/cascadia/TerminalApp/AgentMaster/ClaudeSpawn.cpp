// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Plain C++ engine TU — no WinRT, no precompiled header (the vcxproj marks it NotUsing and
// the standalone test harness compiles it directly).
#include "ClaudeSpawn.h"

#include <windows.h>
#include <objbase.h> // CoCreateGuid
#include <winver.h> // GetFileVersionInfoW / VerQueryValueW — the claude.exe FileVersion behind the exec-form hook gate

// Agentmaster (HOOKS.md "Hook invocation"): ReadClaudeFileVersion's GetFileVersionInfo* live in
// version.lib. Linked from HERE (the Updater.h #pragma idiom) because every binary that compiles this
// TU — TerminalApp.dll, the m5 test harness, agentmaster-cli — would otherwise need its own link edit.
#pragma comment(lib, "version.lib")
#pragma comment(lib, "advapi32.lib") // RegGetValueW: FindPowerShell7's App Paths

#include <algorithm> // std::all_of — BuildPwshHostedCommandline's token-variable name guard; std::replace — ExtendedLengthPathIfLong
#include <atomic> // Agentmaster (perf): AgentmasterStateDir's rate-limited directory re-assert
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <tuple> // FindPowerShell7In ranks versions
#include <unordered_map>
#include <vector>

#include "ConversationHold.h" // OBSERVER.md §22: the conversation hold's file names and id form (BuildConversationHoldGateScript)
#include "Json.h" // the workspace-trust splice validates ~/.claude.json through this (never reprints it)
#include "LaunchPresets.h" // PRESETS — CompiledClaudeLaunch (the launch settings file + command-line additions)
#include "LogAppender.h" // UI_THREAD.md §20i: AppendStateLog's held append handles (one per log file, closed after 250 ms of quiet)
#include "PendingPaste.h" // PENDING_INPUT.md §2b — the pure paste-cache marker resolver (adapter below)
#include "Persistence.h" // GetDirEnv (the per-directory env overrides; ResolveSessionEnv reads it)
#include "PowerShellQuote.h" // which characters PowerShell reads as quotes (PsSingleQuote, PsDoubleQuote, PsEscapedCost)
#include "ProcessInspect.h" // SnapshotProcesses / FindDescendantByImage / ReadProcessCwd (moved here)
#include "ProfileBootstrap.h" // the per-install state PROFILE (AgentmasterStateDir now resolves through it)
#include "RegexUtil.h" // COMMANDS.md §6b — the successor-title regex rewrite (DeriveHandoverSuccessorTitle)
#include "Sha256.h" // the shipped-command-definition version history is a list of SHA-256 digests
#include "TranscriptStore.h" // FindGitRootForDir (the workspace-trust key is the enclosing repo)

namespace
{
    // Read an environment variable into a std::wstring (no CRT deprecation, robust to size).
    std::wstring GetEnvW(const wchar_t* name)
    {
        const DWORD need = ::GetEnvironmentVariableW(name, nullptr, 0);
        if (need == 0)
        {
            return {};
        }
        std::wstring buf(need, L'\0');
        const DWORD got = ::GetEnvironmentVariableW(name, buf.data(), need);
        if (got == 0 || got >= need)
        {
            return {};
        }
        buf.resize(got);
        return buf;
    }

    std::string Utf16ToUtf8(std::wstring_view s)
    {
        if (s.empty())
        {
            return {};
        }
        const int needed = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
        if (needed <= 0)
        {
            return {};
        }
        std::string out(static_cast<size_t>(needed), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed, nullptr, nullptr);
        return out;
    }

    // Read a whole UTF-8 file as UTF-16. "" for a missing/unreadable/empty file — every caller here
    // treats "no text" as "nothing to do", never as "rebuild it" (Rule #16 / the no-clobber rule).
    std::wstring ReadFileUtf8(const std::wstring& path)
    {
        try
        {
            std::ifstream f(std::filesystem::path{ path }, std::ios::binary);
            if (!f)
            {
                return {};
            }
            const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (bytes.empty())
            {
                return {};
            }
            const int needed = ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
            if (needed <= 0)
            {
                return {};
            }
            std::wstring out(static_cast<size_t>(needed), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), out.data(), needed);
            return out;
        }
        catch (...)
        {
            // Same non-recursion argument as WriteFileUtf8 below (this helper is off the logging path).
            Agentmaster::LogSwallowedException(L"ReadFileUtf8"); // qualified: file-scope anonymous namespace
            return {};
        }
    }

    bool WriteFileUtf8(const std::wstring& path, std::wstring_view content)
    {
        try
        {
            std::ofstream f(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
            if (!f)
            {
                return false;
            }
            const auto bytes = Utf16ToUtf8(content);
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            return f.good();
        }
        catch (...)
        {
            // Forensics: a failed hook-config / shim / handover-definition write is state silently NOT
            // written (the caller's [persist-fail] line says WHICH file; this says WHAT was thrown and
            // from where). Safe to log here — this helper is NOT on the logging path (AppendStateLog
            // writes via its own ofstream, never through WriteFileUtf8), so there is no recursion.
            Agentmaster::LogSwallowedException(L"WriteFileUtf8"); // qualified: this helper sits in the file-scope anonymous namespace
            return false;
        }
    }

    // ATOMIC variant, for a file whose PARTIALLY-written content would be worse than no write at
    // all: write a temp sibling, flush it, then MoveFileExW(REPLACE_EXISTING) over the target — the
    // rename is atomic, so any reader (another install's engine init, or Claude Code enumerating
    // commands) sees either the OLD or the NEW complete file, never a truncated one.
    //
    // WHY the shipped slash-command DEFINITIONS need it (COMMANDS.md §6): their identity IS their
    // bytes. A trunc-write that dies after truncating (disk full, I/O error, a crash mid-write) —
    // or a concurrent reader catching the window — leaves bytes that match NO shipped digest, so
    // the file reads as USER-OWNED from then on and is NEVER repaired: a permanently broken
    // /handover, silently. The temp+rename removes that state entirely, and a FAILED rename (target
    // locked by an editor, read-only) leaves the ORIGINAL definition intact instead of a stub.
    // (Updater.h's WriteUpdateState learned the same lesson — "was a torn-file-prone trunc ofstream".)
    // The temp leaf deliberately does NOT end in .md, so a leftover from a killed process can never
    // be picked up as a command.
    bool WriteFileUtf8Atomic(const std::wstring& path, std::wstring_view content)
    {
        try
        {
            const std::wstring tmp = path + L".am-tmp";
            {
                std::ofstream f(std::filesystem::path{ tmp }, std::ios::binary | std::ios::trunc);
                if (!f)
                {
                    return false;
                }
                const auto bytes = Utf16ToUtf8(content);
                f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                f.flush();
                if (!f.good())
                {
                    f.close();
                    ::DeleteFileW(tmp.c_str()); // never leave a half-written temp behind
                    return false;
                }
            } // closed before the rename — MoveFileExW cannot replace through an open handle
            if (!::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            {
                ::DeleteFileW(tmp.c_str()); // target locked / read-only — the ORIGINAL stays valid
                return false;
            }
            return true;
        }
        catch (...)
        {
            // Same forensics + same non-recursion argument as WriteFileUtf8 above.
            Agentmaster::LogSwallowedException(L"WriteFileUtf8Atomic"); // qualified: file-scope anonymous namespace
            return false;
        }
    }

    // Standard base64 (RFC 4648) of a raw byte buffer. Used to build a pwsh -EncodedCommand payload
    // (which expects base64 of the command's UTF-16LE bytes). Hand-rolled so the pure helper has no
    // crypt32 dependency and the standalone test harness links it unchanged.
    std::string Base64Encode(const unsigned char* data, size_t len)
    {
        static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve(((len + 2) / 3) * 4);
        size_t i = 0;
        for (; i + 3 <= len; i += 3)
        {
            const unsigned n = (static_cast<unsigned>(data[i]) << 16) | (static_cast<unsigned>(data[i + 1]) << 8) | static_cast<unsigned>(data[i + 2]);
            out.push_back(tbl[(n >> 18) & 0x3F]);
            out.push_back(tbl[(n >> 12) & 0x3F]);
            out.push_back(tbl[(n >> 6) & 0x3F]);
            out.push_back(tbl[n & 0x3F]);
        }
        if (const size_t rem = len - i; rem == 1)
        {
            const unsigned n = static_cast<unsigned>(data[i]) << 16;
            out.push_back(tbl[(n >> 18) & 0x3F]);
            out.push_back(tbl[(n >> 12) & 0x3F]);
            out.push_back('=');
            out.push_back('=');
        }
        else if (rem == 2)
        {
            const unsigned n = (static_cast<unsigned>(data[i]) << 16) | (static_cast<unsigned>(data[i + 1]) << 8);
            out.push_back(tbl[(n >> 18) & 0x3F]);
            out.push_back(tbl[(n >> 12) & 0x3F]);
            out.push_back(tbl[(n >> 6) & 0x3F]);
            out.push_back('=');
        }
        return out;
    }
}

namespace Agentmaster
{
    std::wstring JsonEscape(std::wstring_view s)
    {
        std::wstring out;
        out.reserve(s.size() + 8);
        for (const wchar_t c : s)
        {
            switch (c)
            {
            case L'\"':
                out += L"\\\"";
                break;
            case L'\\':
                out += L"\\\\";
                break;
            case L'\b':
                out += L"\\b";
                break;
            case L'\f':
                out += L"\\f";
                break;
            case L'\n':
                out += L"\\n";
                break;
            case L'\r':
                out += L"\\r";
                break;
            case L'\t':
                out += L"\\t";
                break;
            default:
                if (c < 0x20)
                {
                    wchar_t buf[8];
                    ::swprintf(buf, 8, L"\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                }
                else
                {
                    out += c;
                }
                break;
            }
        }
        return out;
    }

    std::wstring ToForwardSlashes(std::wstring_view path)
    {
        std::wstring out{ path };
        for (auto& c : out)
        {
            if (c == L'\\')
            {
                c = L'/';
            }
        }
        return out;
    }

    std::wstring PsSingleQuote(std::wstring_view s)
    {
        // PowerShell single-quoted literal: the only escape inside '…' is doubling the quote
        // itself; backslashes and $ are inert. So any absolute Windows path round-trips.
        // ⚠ "The quote" is any of the five PowerShell reads as one (IsPowerShellSingleQuote): a ’ in a user or
        // folder name ended the literal. Each is doubled with ITSELF, since the second of a pair is the one kept.
        std::wstring out;
        out.reserve(s.size() + 2);
        out.push_back(L'\'');
        for (const wchar_t c : s)
        {
            out.push_back(c);
            if (IsPowerShellSingleQuote(c))
            {
                out.push_back(c);
            }
        }
        out.push_back(L'\'');
        return out;
    }

    std::wstring PsDoubleQuote(std::wstring_view s)
    {
        // PowerShell DOUBLE-quoted argument: inside "…" PS interprets exactly three things —
        // the backtick (its escape char), a double quote (ends the string), and $ (variable /
        // subexpression expansion). Backtick-escape each; everything else (backslashes included)
        // is inert. Used for the initial-prompt positional arg, whose text embeds a filesystem
        // path we do not control (COMMANDS.md).
        // ⚠ "A double quote" is any of the four PowerShell reads as one (IsPowerShellDoubleQuote): one “ in a
        // /handover briefing left the script unparsable, so claude never started, and a pair of them ran the text
        // between as code. A backtick before a typographic quote gives that quote, in 5.1 and in 7.
        std::wstring out;
        out.reserve(s.size() + 2);
        out.push_back(L'"');
        for (const wchar_t c : s)
        {
            if (c == L'`' || c == L'$' || IsPowerShellDoubleQuote(c))
            {
                out.push_back(L'`');
            }
            out.push_back(c);
        }
        out.push_back(L'"');
        return out;
    }

    namespace
    {
        /// <summary>Whether the PowerShell sessions run in escapes a double quote for a program by itself (UsePowerShell7). True
        /// until the engine has found one: every PowerShell since 7.3 does.</summary>
        std::atomic<bool> g_powerShellPassesQuotes{ true };

        /// <summary>
        /// Escapes a text's plain double quotes for the command line a C program splits into its arguments: a quote gets a
        /// backslash, and the backslashes right in front of it are doubled. The typographic quotes mean nothing there.
        /// </summary>
        /// <param name="text">The text.</param>
        /// <returns>It, longer by one character per quote and per backslash in front of one.</returns>
        /// <exception cref="std::bad_alloc">If it cannot be allocated.</exception>
        std::wstring EscapeQuotesForPrograms(std::wstring_view text)
        {
            std::wstring out;
            out.reserve(text.size() + 16);
            size_t backslashes = 0; // the run that ends just before this character
            for (const wchar_t c : text)
            {
                if (c == L'"')
                {
                    out.append(backslashes + 1, L'\\'); // the run stands in `out` once already
                }
                backslashes = c == L'\\' ? backslashes + 1 : 0;
                out.push_back(c);
            }
            return out;
        }
    }

    void UsePowerShell7(const PowerShell7Found& found) noexcept
    {
        g_powerShellPassesQuotes.store(!found.version || found.version->major > 7 || (found.version->major == 7 && found.version->minor >= 3));
    }

    std::wstring PsProgramArgument(std::wstring_view text)
    {
        return g_powerShellPassesQuotes.load() ? PsDoubleQuote(text) : PsDoubleQuote(EscapeQuotesForPrograms(text));
    }

    size_t PsEscapedCost(std::wstring_view text)
    {
        std::wstring escaped;
        if (!g_powerShellPassesQuotes.load())
        {
            escaped = EscapeQuotesForPrograms(text); // what PsProgramArgument writes on an old PowerShell
            text = escaped;
        }
        // The cost model MUST mirror PsDoubleQuote above: exactly ` $ and the four double quotes
        // cost two (the backtick escape), everything else is one char. Tested against PsDoubleQuote
        // so they can't drift.
        size_t total = 0;
        for (const wchar_t c : text)
        {
            total += (c == L'`' || c == L'$' || IsPowerShellDoubleQuote(c)) ? 2u : 1u;
        }
        return total;
    }

    std::wstring BuildForwarderScript(const std::wstring& stateDir)
    {
        // Pure-ASCII PowerShell. Reads the hook JSON from stdin, correlates via env, and
        // posts one HookWire.h line to the named pipe. Best-effort throughout: any failure
        // is swallowed so a hook never breaks the Claude turn — but no longer SILENTLY (#5):
        // each dropped delivery appends one line to the per-profile forwarder-errors.log. The
        // engine's hooks.log is written by the BRIDGE, which a failed delivery never reaches,
        // so a dead pipe / stale bridge.json used to leave state stale (e.g. stuck Running off
        // a dropped Stop) with zero trace anywhere. The note itself is try/catch-wrapped —
        // diagnostics must never break the turn either.
        //
        // The bridge DISCOVERY fallback must point into THIS profile's stateDir (each profile
        // runs its own engine + pipe + bridge.json) — a fixed ~/.agentmaster path would route
        // a dev-profile session's hooks to the release instance's bridge. The placeholders are
        // substituted below with the PowerShell-quoted per-profile paths.
        //
        // ENCODING (HOOKS.md "Encoding" — the Hebrew-prompt fix): every text the script READS is
        // decoded as UTF-8 explicitly — the hook payload from the raw stdin stream (never
        // [Console]::In, which uses the console's OEM code page and garbled every non-ASCII prompt on
        // the wire), bridge.json and the transcript tail via Get-Content -Encoding UTF8 — and every
        // text it WRITES to the pipe is UTF-8 bytes (the bridge's decoder). The file itself is written
        // with a BOM by MaterializeSharedHookFiles so Windows PowerShell parses a non-ASCII profile
        // path correctly.
        std::wstring script = LR"PSHOOK(param([string]$Event = "")
$ErrorActionPreference = "SilentlyContinue"
$AmErrLog = {{AM_FWD_ERRLOG}}
function NoteFwdDrop([string]$why) {
  # Local fallback trace for a hook delivery the engine never received (otherwise INVISIBLE -
  # the bridge-side hooks.log only sees lines that arrived). One short ASCII line, append-only;
  # own try/catch so the diagnostic can never break the Claude turn.
  try {
    $stamp = [DateTimeOffset]::UtcNow.ToString("yyyy-MM-dd HH:mm:ss.fff") + "Z"
    Add-Content -LiteralPath $AmErrLog -Value ($stamp + " " + $Event + " sid=" + $sid + " " + $why)
  } catch { }
}
try {
  # Hook FIRE time (unix ms, UTC) - stamped FIRST, before stdin/transcript work, so the wire
  # `ts` field orders events even when this forwarder runs slow (an older claude's Stop path
  # still reads the transcript below). Matches C++ NowMs(); see HookWire.h + NextSessionStateOrdered.
  $ts = [string][DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
  # The payload is UTF-8 JSON (claude writes it that way) - so it is DECODED as UTF-8, explicitly,
  # from the raw stdin stream. [Console]::In decodes with the CONSOLE input code page (OEM 437/862/...,
  # the ConPTY's), which turned every non-ASCII prompt - Hebrew, emoji, an em dash - into mojibake on
  # the wire: the echo of such a prompt never matched what was sent, and each one was recorded twice
  # (the garbled push row + its correct transcript twin). Setting [Console]::InputEncoding instead
  # would re-code-page the whole SHARED console under claude, so the stream is wrapped, never the
  # console. The legacy read is the fallback only when the stream read failed outright.
  $raw = ""
  $stdinOk = $false
  try {
    $stdinReader = New-Object System.IO.StreamReader([Console]::OpenStandardInput(), (New-Object System.Text.UTF8Encoding($false)))
    $raw = $stdinReader.ReadToEnd()
    $stdinOk = $true
  } catch { }
  if (-not $stdinOk) {
    try { $raw = [Console]::In.ReadToEnd() } catch { }
  }

  $j = $null
  if (-not [string]::IsNullOrEmpty($raw)) {
    try { $j = $raw | ConvertFrom-Json } catch { $j = $null }
  }

  # Session id: prefer Claude's OWN current conversation id from the hook PAYLOAD. It is
  # authoritative and FOLLOWS /resume and /clear (a /compact keeps the id - it is in-place); the
  # launch-time env does NOT (it is pinned at spawn). The env (set only for sessions WE launched) is the FALLBACK for the rare
  # payload that lacks a session_id. Env-FIRST stranded a managed session whose conversation
  # diverged from its launch id: every post-divergence hook fed the dead launch-id record (which
  # has no transcript of its own, so the scanner could never reconcile it), leaving a phantom
  # stuck in the last mis-attributed state (e.g. a Notification -> NeedsApproval that never cleared,
  # or Idle while the real conversation runs). For a normal spawn the FIRST conversation's payload
  # id == our --session-id == the env, so this is a no-op until a divergence actually happens.
  $sid = ""
  if ($j -ne $null -and $j.session_id) { $sid = [string]$j.session_id }
  if ([string]::IsNullOrEmpty($sid)) { $sid = $env:CCMGR_SESSION_ID }
  if ([string]::IsNullOrEmpty($sid)) { NoteFwdDrop "drop: no session id (payload had no session_id and env CCMGR_SESSION_ID unset)"; return }

  # Pipe: prefer the inherited env; otherwise the bridge discovery file (covers a shell that
  # did not inherit CCMGR_HOOK_PIPE).
  $pipe = $env:CCMGR_HOOK_PIPE
  if ([string]::IsNullOrEmpty($pipe)) {
    try {
      $disc = {{AM_BRIDGE_JSON}}
      if (Test-Path -LiteralPath $disc) {
        $b = (Get-Content -LiteralPath $disc -Raw -Encoding UTF8) | ConvertFrom-Json
        if ($b.pipe) { $pipe = [string]$b.pipe }
      }
    } catch { }
  }
  if ([string]::IsNullOrEmpty($pipe)) { NoteFwdDrop "drop: no pipe (env CCMGR_HOOK_PIPE unset; bridge.json missing or empty)"; return }

)PSHOOK"
        // Agentmaster: the forwarder is TWO adjacent raw literals, which the compiler concatenates
        // into the one, byte-identical script. MSVC caps a single string literal at 16,380 bytes
        // (error C2026 "string too big, trailing characters truncated"), and a WIDE literal spends
        // two bytes per character, so one piece holds at most ~8,190 characters. The Stop fast path
        // (df1eadea9) took the whole script to 8,731. Keep each piece well under ~8,000 characters,
        // and split again the same way if one grows: a closing delimiter at the START of a line ends
        // the piece right after the previous line's newline, and the next opening delimiter resumes
        // with the following line's exact text (its leading spaces included), so nothing is added or
        // lost. (This comment deliberately never spells the delimiters: a tool that extracts the
        // script by scanning for them must see only the real pieces - concatenate ALL of them.)
        LR"PSHOOK(  $cwd = ""
  $isQ = "0"
  $perm = "0"
  $tool = ""
  $prompt = ""
  $src = ""
  if ($j -ne $null) {
    if ($j.cwd) { $cwd = [string]$j.cwd }
    if ($j.tool_name) { $tool = [string]$j.tool_name }
    # The event's discriminator (HookWire.h field 10): SessionStart's `source` (startup|resume|
    # clear|compact|fork), PreCompact/PostCompact's `trigger` (manual|auto) and SessionEnd's
    # `reason` (clear|resume|logout|prompt_input_exit|other). The engine keys the COMPACTION
    # window on it (HookEvents.h): a SessionStart(compact) must not reset a running turn to Idle,
    # and a manual compaction's PostCompact hands the session back to the user.
    if ($Event -eq "SessionStart" -and $j.source) { $src = [string]$j.source }
    if ($Event -eq "SessionEnd" -and $j.reason) { $src = [string]$j.reason }
    if (($Event -eq "PreCompact" -or $Event -eq "PostCompact") -and $j.trigger) { $src = [string]$j.trigger }
    # The submitted prompt text, so the Manager's Auto Testing reflects EVERY message the
    # session got (including ones typed straight into this terminal). Escaped to keep the
    # wire record single-line + TAB-free (mirrors HookWire.h WireEscape): \ -> \\ then tab/CR/LF.
    if ($Event -eq "UserPromptSubmit" -and $j.prompt) {
      $prompt = [string]$j.prompt
      $prompt = $prompt -replace '\\','\\' -replace "`t",'\t' -replace "`r",'\r' -replace "`n",'\n'
    }
    if ($Event -eq "Notification") {
      $m = ""
      if ($j.message) { $m = [string]$j.message }
      if ($m -match "(?i)permission|approve|allow|grant") { $perm = "1" }
    }
    # Stop's question flag. Claude Code >= 2.1.47 hands the final assistant text IN the payload
    # (last_assistant_message - "avoids the need to read and parse the transcript file"), so a modern
    # Stop never touches the transcript: that tail scan parsed up to 60 JSON lines per turn end while
    # claude WAITED on this hook. The scan survives only for an older claude whose payload lacks the
    # field (absent reads as $null here; an empty string is a real "no text" answer and stays "0").
    $lam = $null
    if ($Event -eq "Stop") { $lam = $j.last_assistant_message }
    if ($Event -eq "Stop" -and $null -ne $lam) {
      $lamTxt = ([string]$lam).TrimEnd()
      if ($lamTxt.EndsWith("?")) { $isQ = "1" }
    } elseif ($Event -eq "Stop") {
      $tp = ""
      if ($j.transcript_path) { $tp = [string]$j.transcript_path }
      if ((-not [string]::IsNullOrEmpty($tp)) -and (Test-Path -LiteralPath $tp)) {
        # -Encoding UTF8: the transcript is BOM-less UTF-8, which Windows PowerShell would otherwise
        # read in the ANSI code page (the last assistant text of a Hebrew reply came back garbled).
        $tail = @(Get-Content -LiteralPath $tp -Tail 60 -Encoding UTF8 -ErrorAction SilentlyContinue)
        for ($i = $tail.Length - 1; $i -ge 0; $i--) {
          $obj = $null
          try { $obj = $tail[$i] | ConvertFrom-Json } catch { continue }
          if ($obj.type -eq "assistant" -and $obj.message -and $obj.message.content) {
            $txt = ""
            foreach ($c in $obj.message.content) {
              if ($c.type -eq "text" -and $c.text) { $txt = [string]$c.text }
            }
            $txt = $txt.TrimEnd()
            if ($txt.EndsWith("?")) { $isQ = "1" }
            break
          }
        }
      }
    }
  }

  # The hosting terminal's WT_SESSION GUID (inherited from the ConPTY). Lets the app correlate
  # an adopted session back to its connection to bind a stdin injector.
  $tab = $env:WT_SESSION
  if ($null -eq $tab) { $tab = "" }

  $name = $pipe
  $bs = $pipe.LastIndexOf("\")
  if ($bs -ge 0) { $name = $pipe.Substring($bs + 1) }

  # Mirror HookWire.h SanitizeWireSource exactly: a plain [A-Za-z0-9_-] token of <= 32 chars, else
  # EMPTY (never a trimmed guess - the engine compares it literally). -cnotmatch keeps the ranges
  # case-SENSITIVE (a case-folded match could admit a Unicode look-alike) and \z anchors the true
  # end (PowerShell's $ would also accept a trailing newline, which must never reach the record).
  if ($src -cnotmatch '^[A-Za-z0-9_-]{0,32}\z') { $src = "" }

  $line = ($Event, $sid, $cwd, $isQ, $perm, $tool, $tab, $prompt, $ts, $src) -join "`t"

  $client = New-Object System.IO.Pipes.NamedPipeClientStream(".", $name, [System.IO.Pipes.PipeDirection]::Out)
  try {
    # A bounded connect: with the app running the local pipe answers in <50ms; a stale
    # discovery file fails in ~1s rather than stalling the Claude turn.
    $client.Connect(1000)
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($line + "`n")
    $client.Write($bytes, 0, $bytes.Length)
    $client.Flush()
  } finally {
    $client.Dispose()
  }
} catch {
  # The pipe connect/write path lands here (engine gone, stale bridge.json -> ~1s timeout, ...).
  NoteFwdDrop ("drop: " + $_.Exception.Message)
}
)PSHOOK";

        const std::wstring token = L"{{AM_BRIDGE_JSON}}";
        const auto at = script.find(token);
        if (at != std::wstring::npos)
        {
            script.replace(at, token.size(), PsSingleQuote(stateDir + L"\\bridge.json"));
        }
        // The silent-drop fallback log — per-profile like the bridge discovery (#5).
        const std::wstring errToken = L"{{AM_FWD_ERRLOG}}";
        const auto errAt = script.find(errToken);
        if (errAt != std::wstring::npos)
        {
            script.replace(errAt, errToken.size(), PsSingleQuote(stateDir + L"\\forwarder-errors.log"));
        }
        return script;
    }

    std::wstring BuildAskHookScript(const std::wstring& stateDir)
    {
        // Pure-ASCII Windows PowerShell 5.1 (the exec-form host). One piece: it stays far under MSVC's ~8,190-character limit
        // for one wide literal (BuildForwarderScript's comment). The wait is an ASYNC read polled every 2 s, because a pipe read
        // cannot time out and the helper must notice its claude's exit: Claude Code does not end a hook whose dialog the PC
        // answered (measured), and the engine releases it only once it sees that answer in the transcript.
        std::wstring script = LR"PSASK($ErrorActionPreference = "SilentlyContinue"
$AmErrLog = {{AM_ASK_ERRLOG}}
function NoteAskDrop([string]$why) {
  # The question hook's local trace (the forwarder's NoteFwdDrop idiom): only for a request that could not reach a running
  # Agentmaster. Its own try/catch: a diagnostic must never break the dialog.
  try {
    $stamp = [DateTimeOffset]::UtcNow.ToString("yyyy-MM-dd HH:mm:ss.fff") + "Z"
    Add-Content -LiteralPath $AmErrLog -Value ($stamp + " AskUserQuestion " + $why)
  } catch { }
}
try {
  # The payload is UTF-8 JSON: decoded from the RAW stdin stream (the console's input code page would garble it).
  $raw = ""
  try {
    $stdinReader = New-Object System.IO.StreamReader([Console]::OpenStandardInput(), (New-Object System.Text.UTF8Encoding($false)))
    $raw = $stdinReader.ReadToEnd()
  } catch { }
  if ([string]::IsNullOrEmpty($raw)) { exit 0 }
  $j = $null
  try { $j = $raw | ConvertFrom-Json } catch { $j = $null }
  if ($j -eq $null) { exit 0 }
  # A subagent's (or a teammate's) dialog waits for its hooks BEFORE it shows: never hold it, answer at once with nothing.
  if ($j.agent_id) { exit 0 }
  if ([string]$j.tool_name -ne "AskUserQuestion") { exit 0 }
  # The engine's pipe, found like the forwarder finds it; the question pipe is its ".ask" twin.
  $pipe = $env:CCMGR_HOOK_PIPE
  if ([string]::IsNullOrEmpty($pipe)) {
    try {
      $disc = {{AM_BRIDGE_JSON}}
      if (Test-Path -LiteralPath $disc) {
        $b = (Get-Content -LiteralPath $disc -Raw -Encoding UTF8) | ConvertFrom-Json
        if ($b.pipe) { $pipe = [string]$b.pipe }
      }
    } catch { }
  }
  if ([string]::IsNullOrEmpty($pipe)) { exit 0 }
  $name = $pipe
  $bs = $pipe.LastIndexOf("\")
  if ($bs -ge 0) { $name = $pipe.Substring($bs + 1) }
  $name = $name + ".ask"
  $client = New-Object System.IO.Pipes.NamedPipeClientStream(".", $name, [System.IO.Pipes.PipeDirection]::InOut, [System.IO.Pipes.PipeOptions]::Asynchronous)
  try {
    $client.Connect(1500)
  } catch {
    NoteAskDrop ("no question pipe " + $name + ": " + $_.Exception.Message)
    exit 0
  }
  try {
    # ONE request line, sent FIRST: it reaches the engine ~0.45 s after this host starts (measured). The payload goes as claude
    # wrote it; a raw line break in JSON can only be whitespace between tokens. claudePid is 0: the parent is looked up below,
    # after the request (Win32_Process costs ~1.7 s, measured), only for the wait's own end.
    $payload = $raw -replace "`r", " " -replace "`n", " "
    $line = '{"v":1,"hookPid":' + $PID + ',"claudePid":0,"payload":' + $payload + '}'
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    $bytes = $utf8.GetBytes($line + "`n")
    $client.Write($bytes, 0, $bytes.Length)
    $client.Flush()
    $reader = New-Object System.IO.StreamReader($client, $utf8)
    $task = $reader.ReadLineAsync()
    # The parent claude.exe (exec form: claude spawned this host directly). The wait ends when it does: Claude Code does not
    # end a hook whose dialog the PC answered, and the engine's own release needs the transcript or the session's end.
    $parentPid = 0
    try { $parentPid = [int](Get-CimInstance Win32_Process -Filter ("ProcessId=" + $PID)).ParentProcessId } catch { $parentPid = 0 }
    $deadline = [DateTime]::UtcNow.AddHours(24)
    while (-not $task.Wait(2000)) {
      if ($parentPid -gt 0) {
        $p = Get-Process -Id $parentPid -ErrorAction SilentlyContinue
        if ($p -eq $null) { exit 0 }
      }
      if ([DateTime]::UtcNow -gt $deadline) { exit 0 }
    }
    $reply = $task.Result
    if ([string]::IsNullOrEmpty($reply) -or $reply -eq "{}") { exit 0 }
    # The decision, as UTF-8 BYTES on the raw stdout stream (the engine sends ASCII JSON anyway; a code page never applies).
    $out = [Console]::OpenStandardOutput()
    $ob = $utf8.GetBytes($reply)
    $out.Write($ob, 0, $ob.Length)
    $out.Flush()
    exit 0
  } finally {
    $client.Dispose()
  }
} catch {
  NoteAskDrop ("error: " + $_.Exception.Message)
}
exit 0
)PSASK";
        const auto replaceToken = [&script](std::wstring_view token, const std::wstring& value) {
            const auto at = script.find(token);
            if (at != std::wstring::npos)
            {
                script.replace(at, token.size(), value);
            }
        };
        // Per profile, like the forwarder's: each profile runs its own engine, pipe and bridge.json.
        replaceToken(L"{{AM_BRIDGE_JSON}}", PsSingleQuote(stateDir + L"\\bridge.json"));
        replaceToken(L"{{AM_ASK_ERRLOG}}", PsSingleQuote(stateDir + L"\\forwarder-errors.log"));
        return script;
    }

    std::wstring BuildHooksSettingsJson(std::wstring_view forwarderPath, std::wstring_view model, bool includeCoAuthoredBy, bool skipPermissions, std::wstring_view execHost, std::wstring_view askScriptPath)
    {
        const auto base = std::wstring{ L"powershell -NoProfile -ExecutionPolicy Bypass -File \"" } + std::wstring{ forwarderPath } + L"\"";

        // One hook entry per event (HOOKS.md "Hook invocation"). Both forms carry an explicit `timeout`:
        // SessionEnd's is what lifts claude's 1.5 s SessionEnd budget (the "hooks at end go till timeout"
        // report), everyone else's bounds a wedged forwarder to seconds instead of claude's 10-minute default.
        const auto block = [&](std::wstring_view evt) -> std::wstring {
            const int timeoutSeconds = (evt == L"SessionEnd") ? kSessionEndHookTimeoutSeconds : kHookForwarderTimeoutSeconds;
            const std::wstring timeout = L", \"timeout\": " + std::to_wstring(timeoutSeconds);
            if (!execHost.empty())
            {
                // EXEC FORM: claude spawns the PowerShell host DIRECTLY with these arguments — no shell. On
                // Windows the shell is Git Bash, and a non-interactive bash sources the user's BASH_ENV before
                // it runs anything: 0.2-0.7 s warm, 6-15 s when that environment rebuilds its cache (measured on
                // this fleet: an 11.6 s SessionStart and a 15.3 s Stop, both with the BASH_ENV cache-miss
                // error in stderr). Each argument is its own JSON string, so a path with spaces or quotes
                // needs no shell quoting at all. -NonInteractive: a forwarder must never wait on a prompt.
                const std::wstring args = L"[ \"-NoProfile\", \"-NonInteractive\", \"-ExecutionPolicy\", \"Bypass\", \"-File\", \"" +
                                          JsonEscape(forwarderPath) + L"\", \"-Event\", \"" + JsonEscape(evt) + L"\" ]";
                return L"    \"" + std::wstring{ evt } + L"\": [ { \"hooks\": [ { \"type\": \"command\", \"command\": \"" + JsonEscape(execHost) +
                       L"\", \"args\": " + args + timeout + L" } ] } ]";
            }
            // SHELL FORM (claude < 2.1.139, or no readable version / no PowerShell host): the classic
            // command string, which every Claude Code version runs through its shell.
            const auto cmd = base + L" -Event " + std::wstring{ evt };
            return L"    \"" + std::wstring{ evt } + L"\": [ { \"hooks\": [ { \"type\": \"command\", \"command\": \"" + JsonEscape(cmd) + L"\"" + timeout + L" } ] } ]";
        };

        std::wstring json = L"{\n  \"hooks\": {\n";
        json += block(L"SessionStart") + L",\n";
        json += block(L"UserPromptSubmit") + L",\n";
        json += block(L"Notification") + L",\n";
        json += block(L"Stop") + L",\n";
        json += block(L"SubagentStop") + L",\n";
        // Agentmaster (HOOKS.md "Compaction"): bracket every compaction, manual AND auto. A compaction
        // runs 1-3+ minutes with the transcript completely SILENT, so without these the pull
        // reconcilers read the quiet tail as "turn over" (an auto-compaction mid-turn blipped
        // Running -> Waiting, and a manual /compact at rest never showed as working at all). One
        // forwarder run each — claude waits for it before compacting, but a PowerShell start is
        // ~0.5 s against a minutes-long compaction. An engine that predates these events parses them
        // as HookEvent::Unknown (a state no-op), and a settings file without them simply leaves the
        // pull floor in charge, so the two stay compatible in both directions.
        json += block(L"PreCompact") + L",\n";
        json += block(L"PostCompact") + L",\n";
        json += block(L"SessionEnd");
        if (!askScriptPath.empty() && !execHost.empty())
        {
            // The QUESTION hook (INTERACTIVE_TOOLS.md §6): a PermissionRequest hook on AskUserQuestion only, which Claude Code runs
            // BESIDE the open dialog and whose `allow` + `updatedInput` it takes as the answer. Its timeout is a day: the helper
            // waits as long as the question is open (the phone may answer hours later) and never blocks the PC's own answer.
            const std::wstring args = L"[ \"-NoProfile\", \"-NonInteractive\", \"-ExecutionPolicy\", \"Bypass\", \"-File\", \"" + JsonEscape(askScriptPath) + L"\" ]";
            json += L",\n    \"PermissionRequest\": [ { \"matcher\": \"AskUserQuestion\", \"hooks\": [ { \"type\": \"command\", \"command\": \"" + JsonEscape(execHost) +
                    L"\", \"args\": " + args + L", \"timeout\": " + std::to_wstring(kAskHookTimeoutSeconds) + L" } ] } ]";
        }
        json += L"\n";
        json += L"  }"; // close "hooks"

        // Optional Claude-session settings from the cog. Each is emitted ONLY when it differs
        // from Claude's own default, so an all-defaults config stays byte-for-byte the prior
        // hooks-only file (Json schema validates these keys; see the settings discussion).
        if (!model.empty())
        {
            json += L",\n  \"model\": \"" + JsonEscape(model) + L"\"";
        }
        if (!includeCoAuthoredBy)
        {
            json += L",\n  \"includeCoAuthoredBy\": false";
        }
        if (!skipPermissions)
        {
            // The "other variation": when we do NOT pass --dangerously-skip-permissions, pin
            // the standard permission mode in the settings file (normal prompts + trust apply).
            json += L",\n  \"permissions\": { \"defaultMode\": \"default\" }";
        }

        json += L"\n}\n";
        return json;
    }

    std::wstring BuildClaudeCommandline(std::wstring_view settingsPath, std::wstring_view sessionId, bool resume, bool skipPermissions, std::wstring_view forkFromSessionId, std::wstring_view claudeLauncher, std::wstring_view modelOverride, std::wstring_view initialPrompt, std::wstring_view extraArgs, std::wstring_view pluginArgs)
    {
        // When skipPermissions is ON (the cog default), spawn with --dangerously-skip-permissions:
        // the app drives claude programmatically (Autorunner + injected prompts) and gates risky
        // actions through its own Approval Policy, so the per-tool permission prompts are
        // redundant. It does NOT suppress the one-time GLOBAL "Bypass Permissions mode" acceptance
        // (~/.claude.json `bypassPermissionsModeAccepted`).
        // ⚠ Nor does it suppress the startup WORKSPACE-TRUST dialog. This comment used to claim the
        // opposite ("the dialog block is gated on mode !== bypassPermissions") — that is WRONG on
        // 2.1.x and was proven false by launching claude with the flag in an untrusted directory on
        // a real PTY: the dialog appeared. Claude's trust gate reads only CLAUDE_CODE_SANDBOXED, the
        // in-memory session flag, background-agent mode, and the persisted per-project
        // hasTrustDialogAccepted — never the permission mode. EnsureClaudeWorkspaceTrusted (called
        // from the spawn prelude) is what keeps that dialog off an unattended ConPTY session.
        // When OFF, the flag is omitted and BuildHooksSettingsJson pins permissions.defaultMode
        // instead (normal prompts apply).
        const std::wstring flag = skipPermissions ? L"--dangerously-skip-permissions " : L"";

        // How to invoke claude. The programmatic spawn runs through ConPTY's CreateProcessW, which —
        // unlike a shell — appends only ".exe" and NEVER consults PATHEXT. So a bare `claude` token
        // resolves ONLY a native claude.exe and silently misses the npm `claude.cmd` (the common
        // install), dying with ERROR_FILE_NOT_FOUND (0x80070002). We therefore launch the REAL
        // resolved launcher BY FULL PATH: a .exe runs directly (quoted, so spaces in the path are
        // safe); a .cmd/.bat is a batch script CreateProcessW cannot execute directly, so it is run
        // via `cmd /c`. `claudeLauncher` is resolved in Engine init BEFORE our shim dir is prepended
        // to PATH, so it is always the real claude, never our own shim. Empty (claude not found on
        // PATH at init) falls back to the bare token — the spawn then surfaces the not-found error,
        // and a genuinely PATH-resolvable claude.exe still works.
        bool batch = false;
        if (!claudeLauncher.empty())
        {
            const auto dot = claudeLauncher.find_last_of(L'.');
            if (dot != std::wstring_view::npos)
            {
                std::wstring ext{ claudeLauncher.substr(dot) };
                for (auto& c : ext)
                {
                    if (c >= L'A' && c <= L'Z')
                    {
                        c = static_cast<wchar_t>(c - L'A' + L'a');
                    }
                }
                batch = (ext == L".cmd" || ext == L".bat");
            }
        }
        const std::wstring exe = claudeLauncher.empty() ? std::wstring{ L"claude" } : (L"\"" + std::wstring{ claudeLauncher } + L"\"");

        std::wstring cmd;
        if (!forkFromSessionId.empty())
        {
            // Fork (Agentmaster): resume the SOURCE conversation's history, but --fork-session writes to
            // a NEW transcript whose id we pin with --session-id (`sessionId`, freshly minted by the
            // caller). The source <forkFrom>.jsonl is never written to -> no two-writers corruption from
            // duplicating a tab; and because the new id is known up front, the forked session registers
            // and binds exactly like a fresh launch.
            cmd = exe + L" " + flag + L"--resume " + std::wstring{ forkFromSessionId } + L" --fork-session --session-id " + std::wstring{ sessionId } + L" --settings \"" + std::wstring{ settingsPath } + L"\"";
        }
        else if (resume)
        {
            // Resume the existing conversation by id; --resume implies the session id.
            cmd = exe + L" " + flag + L"--resume " + std::wstring{ sessionId } + L" --settings \"" + std::wstring{ settingsPath } + L"\"";
        }
        else
        {
            cmd = exe + L" " + flag + L"--settings \"" + std::wstring{ settingsPath } + L"\" --session-id " + std::wstring{ sessionId };
        }

        // Bundled mods (Agentmaster, BUNDLED_MODS.md): one ` --plugin-dir "<folder>"` per mod, already rendered with its
        // leading space. Every form (fresh / resume / fork) carries them the same way, and a flag's place among the
        // others does not matter to claude; only the positional prompt below must stay last.
        if (!pluginArgs.empty())
        {
            cmd += pluginArgs;
        }

        // Launch-model picker (Agentmaster): the per-LAUNCH model from an "Open New Session Here"
        // submenu. Appended LAST so every form (fresh / resume / fork) carries it uniformly; a CLI
        // flag outranks the shared settings file's `model`, so only THIS session is affected.
        // Model ids are plain tokens (claude-opus-4-8), but a user-typed value could carry spaces —
        // quote only then (an always-quote would churn the cmd /c outer-quote wrap for nothing).
        if (!modelOverride.empty())
        {
            const bool needsQuotes = modelOverride.find_first_of(L" \t") != std::wstring_view::npos;
            cmd += needsQuotes ? (L" --model \"" + std::wstring{ modelOverride } + L"\"") :
                                 (L" --model " + std::wstring{ modelOverride });
        }

        // Preset additions (Agentmaster, PRESETS): --effort / --append-system-prompt / the preset's extra
        // arguments, already rendered and quoted by RenderLaunchExtraArgs. Here — after every built-in flag
        // and BEFORE the positional prompt below — because claude's parser reads the positional only after
        // the flags; a flag placed after it would be swallowed into the first message.
        if (!extraArgs.empty())
        {
            cmd += L" " + std::wstring{ extraArgs };
        }

        // Initial prompt (Agentmaster, COMMANDS.md — the /handover successor): the trailing
        // POSITIONAL prompt claude submits as the session's first turn on startup. Appended LAST
        // (claude's arg parser takes the positional after any flags), quoted for PowerShell — the
        // managed commandline is invoked by the pwsh host's `&` operator, so PowerShell parsing
        // governs it (a claude launch is never the `cmd /c` batch form below: the native-exe-only
        // policy resolves a real claude.exe, and the empty-launcher fallback is a bare token).
        if (!initialPrompt.empty())
        {
            cmd += L" " + PsProgramArgument(initialPrompt);
        }

        if (batch)
        {
            // cmd /c with MORE than two quote chars (we quote both the launcher AND the --settings
            // path): cmd strips the FIRST and LAST quote of the remainder, then runs what's between.
            // So wrap the whole command in ONE outer pair — the inner quotes (launcher + settings)
            // survive intact. (See `cmd /?`: the >2-quotes case falls to "strip leading+trailing quote".)
            return L"cmd /c \"" + cmd + L"\"";
        }
        return cmd;
    }

    std::wstring BuildClaudeAttachCommandline(std::wstring_view claudeLauncher, std::wstring_view jobId)
    {
        // The launcher, rendered as BuildClaudeCommandline renders it (CreateProcessW appends only ".exe" and ignores PATHEXT,
        // so a full path is mandatory; a batch launcher runs through cmd /c). Repeated here rather than shared, so the managed
        // launch line's code stays exactly as it was.
        bool batch = false;
        if (!claudeLauncher.empty())
        {
            const auto dot = claudeLauncher.find_last_of(L'.');
            if (dot != std::wstring_view::npos)
            {
                std::wstring ext{ claudeLauncher.substr(dot) };
                for (auto& c : ext)
                {
                    if (c >= L'A' && c <= L'Z')
                    {
                        c = static_cast<wchar_t>(c - L'A' + L'a');
                    }
                }
                batch = (ext == L".cmd" || ext == L".bat");
            }
        }
        const std::wstring exe = claudeLauncher.empty() ? std::wstring{ L"claude" } : (L"\"" + std::wstring{ claudeLauncher } + L"\"");
        // The job id goes on the line as ONE bare argument: Claude Code's job ids are 8 hex digits, and the line runs through
        // the pwsh host's `&` operator (BuildPwshHostedCommandline), so anything but [A-Za-z0-9_-] is dropped — a value read
        // from a presence file can never smuggle a second argument or a PowerShell expression onto the line.
        std::wstring job;
        job.reserve(jobId.size());
        for (const wchar_t c : jobId)
        {
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'-' || c == L'_')
            {
                job.push_back(c);
            }
        }
        const std::wstring cmd = exe + L" attach " + job;
        if (batch)
        {
            // cmd /c strips the first and last quote of a line with more than two of them: one outer pair keeps the
            // launcher's own quotes (BuildClaudeCommandline's rule).
            return L"cmd /c \"" + cmd + L"\"";
        }
        return cmd;
    }

    std::wstring BuildCodexCommandline(std::wstring_view resumeCodexUuid, std::wstring_view forkCodexUuid, std::wstring_view codexLauncher)
    {
        // How to invoke codex. Like claude, the programmatic spawn runs through ConPTY's CreateProcessW,
        // which — unlike a shell — appends only ".exe" and NEVER consults PATHEXT. So a bare `codex`
        // token resolves ONLY a native codex.exe and silently misses the npm `codex.cmd` (a common
        // install), dying with ERROR_FILE_NOT_FOUND (0x80070002). We therefore launch the resolved
        // launcher BY FULL PATH: a .exe runs directly (quoted, so spaces in the path are safe); a
        // .cmd/.bat is a batch script CreateProcessW cannot execute directly, so it is run via `cmd /c`.
        // `codexLauncher` is resolved at engine init (ResolveCodexLauncher). Empty (codex not found)
        // falls back to the bare token — the spawn then surfaces the not-found error, and a genuinely
        // PATH-resolvable codex.exe still works.
        bool batch = false;
        if (!codexLauncher.empty())
        {
            const auto dot = codexLauncher.find_last_of(L'.');
            if (dot != std::wstring_view::npos)
            {
                std::wstring ext{ codexLauncher.substr(dot) };
                for (auto& c : ext)
                {
                    if (c >= L'A' && c <= L'Z')
                    {
                        c = static_cast<wchar_t>(c - L'A' + L'a');
                    }
                }
                batch = (ext == L".cmd" || ext == L".bat");
            }
        }
        const std::wstring exe = codexLauncher.empty() ? std::wstring{ L"codex" } : (L"\"" + std::wstring{ codexLauncher } + L"\"");

        // Fork WINS over resume (mutually exclusive). `codex fork <uuid>` branches the source rollout
        // into a NEW session/rollout (the source is untouched — safe even while it is live: the
        // two-writers fix for adopting a LIVE external). Resume continues the existing rollout by its
        // uuid (model/sandbox/approval inherited). Neither => a fresh launch (just the launcher;
        // config.toml governs, cwd via the ConPTY, AM_SESSION via the child env).
        std::wstring cmd = exe;
        if (!forkCodexUuid.empty())
        {
            cmd += L" fork " + std::wstring{ forkCodexUuid };
        }
        else if (!resumeCodexUuid.empty())
        {
            cmd += L" resume " + std::wstring{ resumeCodexUuid };
        }

        if (batch)
        {
            // cmd /c with MORE than two quote chars (the quoted launcher, plus our outer pair): cmd
            // strips the FIRST and LAST quote of the remainder, then runs what's between. So wrap the
            // whole command in ONE outer pair — the inner launcher quote survives intact. (Mirrors
            // BuildClaudeCommandline; see `cmd /?`: the >2-quotes case falls to "strip leading+trailing quote".)
            return L"cmd /c \"" + cmd + L"\"";
        }
        return cmd;
    }

    std::wstring NewSessionId()
    {
        GUID g{};
        if (FAILED(::CoCreateGuid(&g)))
        {
            return L"00000000-0000-0000-0000-000000000000";
        }
        wchar_t buf[40];
        ::swprintf(
            buf,
            40,
            L"%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
            g.Data1,
            g.Data2,
            g.Data3,
            g.Data4[0],
            g.Data4[1],
            g.Data4[2],
            g.Data4[3],
            g.Data4[4],
            g.Data4[5],
            g.Data4[6],
            g.Data4[7]);
        return std::wstring{ buf };
    }

    std::wstring ClaudeProjectsDir()
    {
        // Claude stores transcripts under <config>/projects/<encoded-cwd>/<session-id>.jsonl.
        // The config dir is CLAUDE_CONFIG_DIR if set, else ~/.claude.
        std::wstring base = GetEnvW(L"CLAUDE_CONFIG_DIR");
        if (base.empty())
        {
            const std::wstring home = GetEnvW(L"USERPROFILE");
            if (home.empty())
            {
                return {};
            }
            base = home + L"\\.claude";
        }
        return base + L"\\projects";
    }

    std::wstring ClaudePasteCacheDir()
    {
        // <CLAUDE_CONFIG_DIR | ~/.claude>\paste-cache — the same base resolution as
        // ClaudeProjectsDir (its sibling). Claude spills a large paste here AT PASTE TIME
        // (content-addressed <16-hex>.txt), which is what makes a draft's paste placeholder
        // resolvable to real content out-of-band (PENDING_INPUT.md §2b).
        std::wstring base = GetEnvW(L"CLAUDE_CONFIG_DIR");
        if (base.empty())
        {
            const std::wstring home = GetEnvW(L"USERPROFILE");
            if (home.empty())
            {
                return {};
            }
            base = home + L"\\.claude";
        }
        return base + L"\\paste-cache";
    }

    std::wstring ClaudeCredentialsFilePath()
    {
        // <CLAUDE_CONFIG_DIR | ~/.claude>\.credentials.json — the base resolution of ClaudeProjectsDir / ClaudePasteCacheDir, and
        // Claude Code's own (its config dir, then ".credentials.json" in it: 2.1.322's storage path for the plain-text store).
        std::wstring base = GetEnvW(L"CLAUDE_CONFIG_DIR");
        if (base.empty())
        {
            const std::wstring home = GetEnvW(L"USERPROFILE");
            if (home.empty())
            {
                return {};
            }
            base = home + L"\\.claude";
        }
        return base + L"\\.credentials.json";
    }

    int64_t ClaudeLoginFileWrittenUnixMs() noexcept
    {
        try
        {
            const std::wstring path = ClaudeCredentialsFilePath();
            if (path.empty())
            {
                return 0;
            }
            // ATTRIBUTES ONLY: the file holds the user's OAuth tokens, and its write time is all the login watch needs (the very
            // stamp Claude Code itself compares before each request). A missing file is the signed-out state, not an error.
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) || (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                return 0;
            }
            // FILETIME (100 ns since 1601, UTC) -> Unix ms: the wall clock the registry stamps its Error episodes with.
            ULARGE_INTEGER t{};
            t.LowPart = fad.ftLastWriteTime.dwLowDateTime;
            t.HighPart = fad.ftLastWriteTime.dwHighDateTime;
            constexpr uint64_t kEpochDiff = 116444736000000000ull; // 1601-01-01 -> 1970-01-01 in 100 ns
            if (t.QuadPart <= kEpochDiff)
            {
                return 0; // an unset or pre-1970 time reads as "no file": never a change after an error
            }
            return static_cast<int64_t>((t.QuadPart - kEpochDiff) / 10000ull);
        }
        catch (...)
        {
            // Rule #18. Recovery: 0 — the login is not watched this time, and the sign-in pace alone decides.
            LogSwallowedException(L"ClaudeLoginFileWrittenUnixMs");
            return 0;
        }
    }

    // ---- Workspace trust (ClaudeSpawn.h) ----------------------------------------------------
    //
    // A small JSON-aware TEXT scanner, not a re-serializer: we must set one boolean inside the
    // user's real ~/.claude.json (their oauth account, 60+ project entries, float cost/fps stats)
    // without disturbing a single other byte. Json.h is used only to VALIDATE (before and after)
    // and to escape the key — never to reprint the file.

    // `i` sits on the opening quote of a JSON string; returns the index just past its closing
    // quote (honoring \\ escapes), or npos if unterminated.
    static size_t JsonSkipString(const std::wstring& t, size_t i)
    {
        if (i >= t.size() || t[i] != L'"')
        {
            return std::wstring::npos;
        }
        for (++i; i < t.size(); ++i)
        {
            if (t[i] == L'\\')
            {
                ++i; // the escaped char is consumed with it (a trailing '\' falls out of the loop)
                continue;
            }
            if (t[i] == L'"')
            {
                return i + 1;
            }
        }
        return std::wstring::npos;
    }

    static size_t JsonSkipWs(const std::wstring& t, size_t i)
    {
        while (i < t.size() && (t[i] == L' ' || t[i] == L'\t' || t[i] == L'\r' || t[i] == L'\n'))
        {
            ++i;
        }
        return i;
    }

    // `i` sits on the first char of a JSON value; returns the index just past it. Strings are
    // skipped as a unit (so braces/brackets INSIDE a string can never unbalance the walk).
    static size_t JsonSkipValue(const std::wstring& t, size_t i)
    {
        i = JsonSkipWs(t, i);
        if (i >= t.size())
        {
            return std::wstring::npos;
        }
        if (t[i] == L'"')
        {
            return JsonSkipString(t, i);
        }
        if (t[i] == L'{' || t[i] == L'[')
        {
            int depth = 0;
            for (; i < t.size(); ++i)
            {
                if (t[i] == L'"')
                {
                    const size_t after = JsonSkipString(t, i);
                    if (after == std::wstring::npos)
                    {
                        return std::wstring::npos;
                    }
                    i = after - 1;
                    continue;
                }
                if (t[i] == L'{' || t[i] == L'[')
                {
                    ++depth;
                }
                else if (t[i] == L'}' || t[i] == L']')
                {
                    if (--depth == 0)
                    {
                        return i + 1;
                    }
                }
            }
            return std::wstring::npos;
        }
        // A literal (true/false/null) or a number: run to the next structural character.
        const size_t end = t.find_first_of(L",}] \t\r\n", i);
        return end == std::wstring::npos ? t.size() : end;
    }

    struct JsonMemberSpan
    {
        bool found{ false };
        size_t valueBegin{ 0 }; // first char of the member's VALUE
        size_t valueEnd{ 0 }; // one past the value
    };

    // Find member `key` in the object whose '{' is at `braceIdx`. Only that object's OWN members
    // are considered (nested objects are skipped as values).
    static JsonMemberSpan JsonFindMember(const std::wstring& t, size_t braceIdx, const std::wstring& key)
    {
        JsonMemberSpan r;
        if (braceIdx >= t.size() || t[braceIdx] != L'{')
        {
            return r;
        }
        size_t i = JsonSkipWs(t, braceIdx + 1);
        if (i < t.size() && t[i] == L'}')
        {
            return r; // empty object
        }
        while (i < t.size())
        {
            if (t[i] != L'"')
            {
                return {}; // malformed — refuse rather than guess
            }
            const size_t keyEnd = JsonSkipString(t, i);
            if (keyEnd == std::wstring::npos)
            {
                return {};
            }
            // The member name as PARSED (so an escaped key still compares correctly).
            const auto parsedKey = json::Parse(t.substr(i, keyEnd - i));
            i = JsonSkipWs(t, keyEnd);
            if (i >= t.size() || t[i] != L':')
            {
                return {};
            }
            const size_t valueBegin = JsonSkipWs(t, i + 1);
            const size_t valueEnd = JsonSkipValue(t, valueBegin);
            if (valueEnd == std::wstring::npos)
            {
                return {};
            }
            if (parsedKey && parsedKey->type == json::Value::Type::Str && parsedKey->str == key)
            {
                r.found = true;
                r.valueBegin = valueBegin;
                r.valueEnd = valueEnd;
                return r;
            }
            i = JsonSkipWs(t, valueEnd);
            if (i < t.size() && t[i] == L',')
            {
                i = JsonSkipWs(t, i + 1);
                continue;
            }
            return r; // '}' or malformed — the key is simply absent
        }
        return r;
    }

    // The whitespace run that separates an object's '{' from its first member — reused verbatim as
    // the prefix of an inserted member so a pretty-printed file stays pretty. Empty for a compact
    // or empty object (the insert is then compact too).
    static std::wstring JsonMemberIndent(const std::wstring& t, size_t braceIdx)
    {
        const size_t first = JsonSkipWs(t, braceIdx + 1);
        if (first >= t.size() || t[first] == L'}')
        {
            return {};
        }
        return t.substr(braceIdx + 1, first - (braceIdx + 1));
    }

    static bool JsonObjectIsEmpty(const std::wstring& t, size_t braceIdx)
    {
        const size_t first = JsonSkipWs(t, braceIdx + 1);
        return first < t.size() && t[first] == L'}';
    }

    constexpr const wchar_t* kTrustFlagKey = L"hasTrustDialogAccepted";

    std::wstring ClaudeGlobalConfigPath()
    {
        // <CLAUDE_CONFIG_DIR | %USERPROFILE%>\.claude.json. Deliberately NOT ClaudeProjectsDir's
        // base: with CLAUDE_CONFIG_DIR unset the global config is ~/.claude.json (a FILE beside the
        // ~/.claude directory), not ~/.claude/.claude.json.
        std::wstring base = GetEnvW(L"CLAUDE_CONFIG_DIR");
        if (base.empty())
        {
            base = GetEnvW(L"USERPROFILE");
        }
        if (base.empty())
        {
            return {};
        }
        while (!base.empty() && (base.back() == L'\\' || base.back() == L'/'))
        {
            base.pop_back();
        }
        return base + L"\\.claude.json";
    }

    std::wstring ClaudeWorkspaceTrustKey(std::wstring_view dir)
    {
        if (dir.empty())
        {
            return {};
        }
        std::wstring d{ dir };
        // The nearest enclosing repo IS the workspace for Claude's purposes (it keys trust on the
        // git toplevel), so one entry per repo covers every subdirectory. A worktree answers itself
        // here while Claude's own canonical key answers the MAIN repo root — harmless: the worktree
        // dir is still an ancestor of the cwd, which is the second thing Claude's gate checks, so
        // the seed is found either way (and a mismatch merely shows the dialog once, never worse).
        if (std::wstring root = FindGitRootForDir(d); !root.empty())
        {
            d = std::move(root);
        }
        for (auto& ch : d)
        {
            if (ch == L'\\')
            {
                ch = L'/';
            }
        }
        // Strip a trailing separator ("K:/foo/" -> "K:/foo"), but never turn a root into "K:".
        while (d.size() > 1 && d.back() == L'/' && !(d.size() == 3 && d[1] == L':'))
        {
            d.pop_back();
        }
        return d;
    }

    std::optional<std::wstring> SpliceWorkspaceTrust(const std::wstring& configText, const std::wstring& key)
    {
        if (key.empty())
        {
            return std::nullopt;
        }
        // Refuse to touch a config we cannot read (Updater.h's no-clobber rule). An EMPTY file is
        // included: rebuilding one from scratch would race Claude's own first write.
        const auto parsed = json::Parse(configText);
        if (!parsed || parsed->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        // Already trusted? Then the steady state costs one read and zero writes.
        if (const auto* projects = parsed->Find(L"projects"); projects && projects->type == json::Value::Type::Obj)
        {
            if (const auto* entry = projects->Find(key); entry && entry->type == json::Value::Type::Obj && entry->BoolAt(kTrustFlagKey, false))
            {
                return std::nullopt;
            }
        }

        const size_t rootBrace = configText.find(L'{');
        if (rootBrace == std::wstring::npos)
        {
            return std::nullopt;
        }
        const std::wstring quotedKey = json::Dump(json::Value::MkStr(key));
        const std::wstring quotedFlag = json::Dump(json::Value::MkStr(kTrustFlagKey));

        std::wstring out;
        const auto projectsSpan = JsonFindMember(configText, rootBrace, L"projects");
        if (!projectsSpan.found || configText[projectsSpan.valueBegin] != L'{')
        {
            // No "projects" object at all (a brand-new config): add one as the root's first member.
            const std::wstring indent = JsonMemberIndent(configText, rootBrace);
            const std::wstring inner = indent.empty() ? L"" : indent + L"  ";
            std::wstring ins = indent + L"\"projects\": {" + inner + quotedKey + L": {" + inner + L"  " + quotedFlag + L": true" + inner + L"}" + indent + L"}";
            if (!JsonObjectIsEmpty(configText, rootBrace))
            {
                ins += L",";
            }
            out = configText.substr(0, rootBrace + 1) + ins + configText.substr(rootBrace + 1);
        }
        else
        {
            const size_t projectsBrace = projectsSpan.valueBegin;
            const auto entrySpan = JsonFindMember(configText, projectsBrace, key);
            if (!entrySpan.found || configText[entrySpan.valueBegin] != L'{')
            {
                // No entry for this workspace: add a minimal one. Claude merges its own defaults
                // over a partial entry on the next write, so only the flag needs to be present.
                const std::wstring indent = JsonMemberIndent(configText, projectsBrace);
                const std::wstring inner = indent.empty() ? L"" : indent + L"  ";
                std::wstring ins = indent + quotedKey + L": {" + inner + quotedFlag + L": true" + indent + L"}";
                if (!JsonObjectIsEmpty(configText, projectsBrace))
                {
                    ins += L",";
                }
                out = configText.substr(0, projectsBrace + 1) + ins + configText.substr(projectsBrace + 1);
            }
            else
            {
                const size_t entryBrace = entrySpan.valueBegin;
                const auto flagSpan = JsonFindMember(configText, entryBrace, kTrustFlagKey);
                if (flagSpan.found)
                {
                    // Flip the existing value token in place (it is false / null / anything else —
                    // the true case returned above).
                    out = configText.substr(0, flagSpan.valueBegin) + L"true" + configText.substr(flagSpan.valueEnd);
                }
                else
                {
                    const std::wstring indent = JsonMemberIndent(configText, entryBrace);
                    std::wstring ins = indent + quotedFlag + L": true";
                    if (!JsonObjectIsEmpty(configText, entryBrace))
                    {
                        ins += L",";
                    }
                    out = configText.substr(0, entryBrace + 1) + ins + configText.substr(entryBrace + 1);
                }
            }
        }

        // Belt: the splice must still parse AND read back as trusted, or we write nothing.
        const auto check = json::Parse(out);
        if (!check || check->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        const auto* checkProjects = check->Find(L"projects");
        if (!checkProjects || checkProjects->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        const auto* checkEntry = checkProjects->Find(key);
        if (!checkEntry || checkEntry->type != json::Value::Type::Obj || !checkEntry->BoolAt(kTrustFlagKey, false))
        {
            return std::nullopt;
        }
        return out;
    }

    bool EnsureClaudeWorkspaceTrusted(std::wstring_view dir)
    try
    {
        const std::wstring key = ClaudeWorkspaceTrustKey(dir);
        const std::wstring path = ClaudeGlobalConfigPath();
        if (key.empty() || path.empty())
        {
            return false;
        }

        // Fast path: read once, and if the key (or any ancestor of the launch dir) is already
        // trusted there is nothing to do — no lock, no write. This is every launch after the first.
        {
            const std::wstring text = ReadFileUtf8(path);
            if (!SpliceWorkspaceTrust(text, key).has_value())
            {
                // Either already trusted, or the config is unreadable/unspliceable. Distinguish, so
                // an unreadable config is reported (and logged) rather than read as success.
                const auto parsed = json::Parse(text);
                const auto* projects = parsed && parsed->type == json::Value::Type::Obj ? parsed->Find(L"projects") : nullptr;
                const auto* entry = projects && projects->type == json::Value::Type::Obj ? projects->Find(key) : nullptr;
                const bool trusted = entry && entry->type == json::Value::Type::Obj && entry->BoolAt(kTrustFlagKey, false);
                if (!trusted)
                {
                    AppendStateLog(L"hooks.log", L"[trust] skipped " + key + L" (config unreadable or unspliceable: " + path + L")\n");
                }
                return trusted;
            }
        }

        // A write is needed. Take Claude's OWN config lock so we can't interleave with its writer:
        // proper-lockfile's primitive is an atomic mkdir of "<path>.lock".
        const std::wstring lockPath = path + L".lock";
        bool held = false;
        for (int attempt = 0; attempt < 12 && !held; ++attempt)
        {
            if (::CreateDirectoryW(lockPath.c_str(), nullptr))
            {
                held = true;
                break;
            }
            if (::GetLastError() != ERROR_ALREADY_EXISTS)
            {
                break; // no permission / bad path — fail open, the dialog just shows once more
            }
            // Break a lock far past proper-lockfile's own 10 s staleness horizon (a killed claude).
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (::GetFileAttributesExW(lockPath.c_str(), GetFileExInfoStandard, &fad))
            {
                ULARGE_INTEGER then{}, now{};
                FILETIME nowFt{};
                ::GetSystemTimeAsFileTime(&nowFt);
                then.LowPart = fad.ftLastWriteTime.dwLowDateTime;
                then.HighPart = fad.ftLastWriteTime.dwHighDateTime;
                now.LowPart = nowFt.dwLowDateTime;
                now.HighPart = nowFt.dwHighDateTime;
                if (now.QuadPart > then.QuadPart && (now.QuadPart - then.QuadPart) > 60ULL * 10'000'000ULL)
                {
                    ::RemoveDirectoryW(lockPath.c_str());
                    continue;
                }
            }
            ::Sleep(25);
        }
        if (!held)
        {
            AppendStateLog(L"hooks.log", L"[trust] skipped " + key + L" (claude holds the config lock)\n");
            return false;
        }

        bool ok = false;
        {
            // Re-read INSIDE the lock — the freshest-disk RMW (another claude may have just written).
            const std::wstring text = ReadFileUtf8(path);
            if (const auto spliced = SpliceWorkspaceTrust(text, key))
            {
                ok = WriteFileUtf8Atomic(path, *spliced);
                AppendStateLog(L"hooks.log", ok ? (L"[trust] pre-trusted " + key + L"\n") : (L"[trust] FAILED to write " + path + L" (" + key + L")\n"));
            }
            else
            {
                ok = true; // someone trusted it while we waited for the lock
            }
        }
        ::RemoveDirectoryW(lockPath.c_str());
        return ok;
    }
    catch (...)
    {
        // Rule #18: never lose a swallowed exception. Recovery = "not trusted", so the launch still
        // proceeds and the user answers the dialog once.
        Agentmaster::LogSwallowedException(L"EnsureClaudeWorkspaceTrusted");
        return false;
    }

    namespace
    {
        // Read the paste cache for a marker resolve/expand (PENDING_INPUT.md §2b/§10). The files
        // are small pasted texts; the caps are sanity ceilings so a pathological cache can never
        // wedge the (background) caller: 2 MiB per file (larger is skipped — Claude's own
        // placeholder threshold is far below), 64 MiB total, 4096 files. Shared by
        // ResolvePendingPasteRefsIn (the annotation) and ExpandPendingDraftPastesIn (the restore
        // re-fill) so the two can never read the cache differently. [Agentmaster]
        std::vector<PasteFileText> ReadPasteCacheFileTexts(const std::wstring& cacheDir)
        {
            constexpr size_t kPerFileCap = 2 * 1024 * 1024;
            constexpr size_t kTotalCap = 64 * 1024 * 1024;
            constexpr size_t kMaxFiles = 4096;
            std::vector<PasteFileText> files;
            size_t total = 0;
            if (!cacheDir.empty())
            {
                WIN32_FIND_DATAW fd{};
                HANDLE h = ::FindFirstFileW((cacheDir + L"\\*.txt").c_str(), &fd);
                if (h != INVALID_HANDLE_VALUE)
                {
                    do
                    {
                        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                        {
                            continue;
                        }
                        const ULONGLONG sz = (static_cast<ULONGLONG>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                        if (sz == 0 || sz > kPerFileCap || total + sz > kTotalCap || files.size() >= kMaxFiles)
                        {
                            continue;
                        }
                        std::string bytes;
                        {
                            std::ifstream f(std::filesystem::path{ cacheDir + L"\\" + fd.cFileName }, std::ios::binary);
                            if (!f)
                            {
                                continue;
                            }
                            bytes.resize(static_cast<size_t>(sz));
                            f.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                            bytes.resize(static_cast<size_t>(f.gcount()));
                        }
                        if (bytes.empty())
                        {
                            continue;
                        }
                        total += bytes.size();
                        const int need = ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
                        if (need <= 0)
                        {
                            continue;
                        }
                        std::wstring wide(static_cast<size_t>(need), L'\0');
                        ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), need);
                        files.push_back(PasteFileText{ fd.cFileName, std::move(wide) });
                    } while (::FindNextFileW(h, &fd));
                    ::FindClose(h);
                }
            }
            return files;
        }
    }

    std::wstring ResolvePendingPasteRefsIn(const std::wstring& draft, const std::wstring& cacheDir)
    try
    {
        const auto markers = FindPasteMarkers(draft);
        if (markers.empty())
        {
            return {};
        }
        // The pending scan calls this on every edit of a draft that holds a marker, and the read below
        // walks the whole cache (up to 64 MiB). A bare "[Pasted text #N]" can never resolve from it
        // (PasteCacheCanAnswer), so read only when at least one marker could; otherwise every marker
        // simply reads "unresolved" against an empty file set.
        bool cacheCouldAnswer = false;
        for (const auto& m : markers)
        {
            cacheCouldAnswer = cacheCouldAnswer || PasteCacheCanAnswer(m);
        }
        const auto files = cacheCouldAnswer ? ReadPasteCacheFileTexts(cacheDir) : std::vector<PasteFileText>{};
        const auto res = ResolvePasteMarkers(markers, files);
        std::wstring out;
        for (size_t i = 0; i < markers.size() && i < res.size(); ++i)
        {
            if (!out.empty())
            {
                out.push_back(L'\n');
            }
            out += markers[i].truncated ? L"truncated #" : L"paste #";
            out += std::to_wstring(markers[i].index);
            if (!markers[i].truncated && markers[i].lines == 0)
            {
                out += L" (no line break) -> "; // the bare form: "+0 lines" would name a label claude never draws
            }
            else
            {
                out += L" (+" + std::to_wstring(markers[i].lines) + L" lines) -> ";
            }
            out += res[i].resolved ? res[i].fileName : L"unresolved";
            // Honesty tier: a TRUNCATED marker is CONTENT-anchored (head prefix + tail suffix + the
            // exact segment offset — practically collision-proof), while a COLLAPSED one can only be
            // matched by its unique LINE COUNT (nothing of the paste is visible) — a real, weaker
            // tier the annotation names, since a count-coincident stale cache file is conceivable.
            if (res[i].resolved && !markers[i].truncated)
            {
                out += L" (by line count)";
            }
        }
        return out;
    }
    catch (...)
    {
        LogSwallowedException(L"ResolvePendingPasteRefsIn");
        return {}; // unresolved reads as "no annotation", never a wrong claim
    }

    std::wstring ResolvePendingPasteRefs(const std::wstring& draft)
    {
        return ResolvePendingPasteRefsIn(draft, ClaudePasteCacheDir());
    }

    DraftPasteExpansion ExpandPendingDraftPastesIn(const std::wstring& draft, const std::wstring& cacheDir)
    try
    {
        const auto markers = FindPasteMarkers(draft);
        if (markers.empty())
        {
            // Marker-free is the common case: no cache IO at all, the draft IS the fill.
            DraftPasteExpansion out;
            out.complete = true;
            out.text = draft;
            return out;
        }
        for (const auto& m : markers)
        {
            if (!PasteCacheCanAnswer(m))
            {
                // All-or-refuse: one marker the cache can never answer (the bare "[Pasted text #N]")
                // refuses the whole draft, whatever the cache holds, so skip the read. The caller keeps
                // the placeholder form, never re-typing the literal label.
                return DraftPasteExpansion{};
            }
        }
        return ExpandDraftPasteMarkers(draft, ReadPasteCacheFileTexts(cacheDir));
    }
    catch (...)
    {
        LogSwallowedException(L"ExpandPendingDraftPastesIn");
        return {}; // refused — the caller keeps the placeholder form (never a wrong/lossy expansion)
    }

    DraftPasteExpansion ExpandPendingDraftPastes(const std::wstring& draft)
    {
        return ExpandPendingDraftPastesIn(draft, ClaudePasteCacheDir());
    }

    // Agentmaster (PENDING_INPUT.md §11 / §2c): see the header. Two passes at most — journal-only, then
    // (only when that refusal is one the cache could fix) journal + cache — so the common journal-backed
    // draft never touches the disk, and a cache that turns out empty/missing simply repeats the refusal.
    DraftCarryPlan ResolvePendingDraftCarryIn(const std::wstring& draft, const std::vector<PasteJournalEntry>& journal, bool unresolvedMidLineIsLiteral, const std::wstring& cacheDir)
    try
    {
        DraftCarryPlan plan = ResolveDraftCarry(draft, journal, {}, unresolvedMidLineIsLiteral);
        if (plan.complete || !plan.cacheMightHelp)
        {
            return plan;
        }
        return ResolveDraftCarry(draft, journal, ReadPasteCacheFileTexts(cacheDir), unresolvedMidLineIsLiteral);
    }
    catch (...)
    {
        LogSwallowedException(L"ResolvePendingDraftCarryIn");
        DraftCarryPlan refused; // complete == false: the caller keeps the draft as rendered, never re-types a label
        refused.refusal = L"resolver threw (see the [exc] line)";
        return refused;
    }

    DraftCarryPlan ResolvePendingDraftCarry(const std::wstring& draft, const std::vector<PasteJournalEntry>& journal, bool unresolvedMidLineIsLiteral)
    {
        return ResolvePendingDraftCarryIn(draft, journal, unresolvedMidLineIsLiteral, ClaudePasteCacheDir());
    }

    std::wstring ClaudeCwdForShell(uint32_t shellPid)
    {
        // Find the claude.exe serving this tab (descendant-or-self: the pid itself when a
        // Manager-launched claude IS the ConPTY root, else shell -> claude or shell -> cmd-shim
        // -> claude) and read ITS process cwd from the PEB. The helpers now live in ProcessInspect
        // (the Observer's reusable primitives); this stays a thin convenience over a fresh snapshot.
        const auto snap = SnapshotProcesses();
        const uint32_t claudePid = FindDescendantByImage(snap, shellPid, L"claude.exe");
        if (claudePid == 0)
        {
            return {}; // this shell isn't running a claude (also our scoping: skip non-claude tabs)
        }
        return ReadProcessCwd(claudePid);
    }

    // Agentmaster (PERSISTENCE.md §16): the Win32 EXTENDED-LENGTH form of an absolute path that reaches MAX_PATH — "\\?\C:\..."
    // or "\\?\UNC\server\share\..." — else the path unchanged. Claude names a project folder after the whole working folder
    // (every separator a dash, up to ~200 characters), so <home>\.claude\projects\<folder>\<id>.jsonl passes 260 characters
    // for a deep working folder, and a plain GetFileAttributesW then reports the transcript MISSING (ERROR_PATH_NOT_FOUND)
    // unless the machine enabled long paths and the exe opted in. A missing transcript makes a restore start a fresh
    // conversation, which Claude refuses for an id whose transcript exists — so the tab could never resume.
    //   path    — the path to probe. Forward slashes become backslashes (the extended form does no normalization).
    //   returns — the extended form when the path is absolute and at least MAX_PATH - 1 characters long; otherwise `path`
    //             as given (a short path, a relative one — which has no extended form — or one already in that form).
    //   throws  — std::bad_alloc only.
    static std::wstring ExtendedLengthPathIfLong(const std::wstring& path)
    {
        if (path.size() < MAX_PATH - 1 || path.rfind(L"\\\\?\\", 0) == 0)
        {
            return path;
        }
        std::wstring p = path;
        std::replace(p.begin(), p.end(), L'/', L'\\');
        if (p.size() >= 3 && p[1] == L':' && p[2] == L'\\')
        {
            return L"\\\\?\\" + p; // a drive path
        }
        if (p.rfind(L"\\\\", 0) == 0)
        {
            return L"\\\\?\\UNC\\" + p.substr(2); // a UNC path: \\server\share\... -> \\?\UNC\server\share\...
        }
        return path; // relative: Windows has no extended form for it, so probe it as it is
    }

    // Agentmaster (PRESSURE_POINTS.md §6): the process's transcript index lookup (SetTranscriptIndexLookup), installed by
    // SessionScanner::Start once its TranscriptWatcher runs; nullptr in every program that never starts a scanner (they walk).
    // Atomic: the scanner, the Telegram tick, the observer lanes and every UI thread resolve paths concurrently.
    static std::atomic<TranscriptIndexLookup> g_transcriptIndexLookup{ nullptr };

    void SetTranscriptIndexLookup(TranscriptIndexLookup lookup) noexcept
    {
        g_transcriptIndexLookup.store(lookup);
    }

    // Ask the installed transcript index about one id (PRESSURE_POINTS.md §6). The single place both resolvers consult it.
    //   projectsDir — the projects folder the caller would walk; the lookup answers Unknown for any other folder.
    //   sessionId   — the session id.
    //   path        — out: the indexed path when the answer is Found.
    //   returns     — the lookup's answer, or Unknown when none is installed or the id is empty.
    // Never throws: the lookup is noexcept by contract.
    static TranscriptIndexAnswer AskTranscriptIndex(std::wstring_view projectsDir, std::wstring_view sessionId, std::wstring& path) noexcept
    {
        const auto lookup = g_transcriptIndexLookup.load();
        if (!lookup || sessionId.empty() || projectsDir.empty())
        {
            return TranscriptIndexAnswer::Unknown;
        }
        return lookup(projectsDir, sessionId, path);
    }

    std::wstring ResolveClaudeTranscriptPath(std::wstring_view sessionId)
    {
        const std::wstring projects = ClaudeProjectsDir();
        std::wstring indexed;
        // Only a Found is taken from the index: it names a file the watch saw created and has not seen go. An Absent (or no
        // answer) still walks, so every "" this function returns stays the walk's verdict, which launch decisions rely on
        // (a transcript created a moment ago, whose notification the watcher thread has not applied yet, is still found).
        if (AskTranscriptIndex(projects, sessionId, indexed) == TranscriptIndexAnswer::Found)
        {
            return indexed;
        }
        return ResolveClaudeTranscriptPathIn(projects, sessionId);
    }

    std::wstring LookupClaudeTranscriptPath(std::wstring_view sessionId)
    {
        const std::wstring projects = ClaudeProjectsDir();
        std::wstring indexed;
        switch (AskTranscriptIndex(projects, sessionId, indexed))
        {
        case TranscriptIndexAnswer::Found:
            return indexed;
        case TranscriptIndexAnswer::Absent:
            // The healthy index has no transcript for the id: final for this fast reader, which asks again later anyway. This is
            // the saving: the walk would probe every project folder for a session that has no transcript, on every retry.
            return {};
        case TranscriptIndexAnswer::Unknown:
        default:
            return ResolveClaudeTranscriptPathIn(projects, sessionId); // no index answering: the walk, as the slow resolver does
        }
    }

    std::wstring ResolveClaudeTranscriptPathIn(const std::wstring& projectsDir, std::wstring_view sessionId)
    {
        if (sessionId.empty())
        {
            return {};
        }
        const std::wstring& projects = projectsDir;
        if (projects.empty())
        {
            return {};
        }
        const std::wstring leaf = std::wstring{ sessionId } + L".jsonl";

        // Session ids are unique UUIDs, so rather than reproduce Claude's cwd->dir encoding we
        // just look for <session-id>.jsonl inside any project directory.
        const std::wstring pattern = projects + L"\\*";
        WIN32_FIND_DATAW fd{};
        HANDLE h = ::FindFirstFileW(pattern.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE)
        {
            return {};
        }
        std::wstring found;
        do
        {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            {
                continue;
            }
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..")
            {
                continue;
            }
            const std::wstring candidate = projects + L"\\" + name + L"\\" + leaf;
            // Probed in the extended-length form when the path is that long (ExtendedLengthPathIfLong); `found` keeps the plain
            // form every reader and log line has always received.
            const DWORD attr = ::GetFileAttributesW(ExtendedLengthPathIfLong(candidate).c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0)
            {
                found = candidate;
                break;
            }
        } while (::FindNextFileW(h, &fd));
        ::FindClose(h);
        return found;
    }

    bool ClaudeConversationExists(std::wstring_view sessionId)
    {
        return !ResolveClaudeTranscriptPath(sessionId).empty();
    }

    ClaudeDisplayTranscript ResolveClaudeDisplayTranscript(std::wstring_view sessionId, std::wstring_view forkParentId) noexcept
    {
        ClaudeDisplayTranscript out;
        try
        {
            out.path = ResolveClaudeTranscriptPath(sessionId);
            // The session's OWN transcript wins; only a fork without one falls back to its source. The
            // equality test is a belt: a record whose fork link names itself must not read as a fork.
            if (out.path.empty() && !sessionId.empty() && !forkParentId.empty() && forkParentId != sessionId)
            {
                out.path = ResolveClaudeTranscriptPath(forkParentId);
                if (!out.path.empty())
                {
                    out.forkSourceId = std::wstring{ forkParentId };
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: an empty result, which every caller shows as "nothing to show yet".
            // clear() never throws, so the recovery itself cannot fail.
            LogSwallowedException(L"ResolveClaudeDisplayTranscript");
            out.path.clear();
            out.forkSourceId.clear();
        }
        return out;
    }

    std::wstring ForkSourceTranscriptNote(std::wstring_view forkSourceId)
    {
        if (forkSourceId.empty())
        {
            return {};
        }
        // ONE all-italic paragraph, so the transcript overlay dims it like its other notes; no code span,
        // which would split the italics into a second run style. The blank line ends the paragraph before
        // the transcript's own first line (a heading or the Session chain intro). The wording names whose
        // transcript follows and claims no more: a source that kept working after a RUNNING fork started
        // has turns that fork does not hold (a dormant fork re-forks from the source's current transcript
        // when it wakes, so for it the view is exact).
        return L"*No messages in this fork yet. Below is the transcript of session " + ShortId(std::wstring{ forkSourceId }) +
               L", the session it was forked from.*\n\n";
    }

    std::wstring AgentmasterStateDir()
    {
        // CRITICAL: this path must resolve to the SAME real location for both this app
        // (which may be MSIX-packaged) AND the EXTERNAL claude.exe we spawn — the spawn
        // passes this path to `claude --settings` and the hook forwarder script lives here.
        // A packaged app's %LOCALAPPDATA% is redirected to the package's LocalCache, so a
        // path string under %LOCALAPPDATA% would point an external process at an empty real
        // folder. The profile defaults anchor under %USERPROFILE% (mirrors ~/.claude).
        //
        // The location is the ACTIVE PROFILE (ProfileBootstrap.h): env AGENTMASTER_PROFILE
        // (exported by the WindowEmperor's startup bootstrap/picker, BEFORE any engine code
        // runs) > the portable marker > the saved per-install choice > the per-identity
        // default — ~/.agentmaster for the release package AND for unpackaged runs (tests,
        // tools: the historical location, unchanged), ~/.agentmaster-dev for AgentmasterDev.
        // Cached process-wide by ResolveProfileDir(): a profile cannot change mid-run.
        const std::wstring dir = Profiles::ResolveProfileDir();
        // Agentmaster (perf — the UI-thread syscall tax): this function is called on EVERY log line,
        // every state read (dir-colors / session-store / window records / ...), and — through
        // GetDirColor — once per Triage-Board card per rebuild. Re-asserting the directory on EVERY
        // call cost a directory-create syscall (NtCreateFile + ZwQueryFullAttributesFile — the
        // `create_directories` probe showed up at ~3.4% of the release UI thread's busy samples in the
        // 2026-09-04 profile). The heal-a-mid-run-delete semantics are kept, just RATE-LIMITED: the
        // create is re-asserted at most once per kStateDirReassertMs process-wide (a deleted profile
        // dir comes back within that window on the next call), and every other call is a pure
        // return of the cached path. Lock-free: a racing pair of callers at the boundary both
        // re-assert, which is harmless (create_directories is idempotent).
        constexpr uint64_t kStateDirReassertMs = 2000;
        static std::atomic<uint64_t> lastReassertTick{ 0 };
        const uint64_t nowTick = ::GetTickCount64();
        const uint64_t lastTick = lastReassertTick.load(std::memory_order_relaxed);
        const bool reassert = (lastTick == 0) || (nowTick - lastTick >= kStateDirReassertMs);
        if (!reassert)
        {
            return dir;
        }
        lastReassertTick.store(nowTick, std::memory_order_relaxed);
        try
        {
            // Re-assert (rate-limited, above): the resolver created it once; this heals a mid-run
            // delete, matching the pre-profile behavior.
            std::filesystem::create_directories(std::filesystem::path{ dir });
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE — do NOT add LogSwallowedException here (see the "logging-path
            // recursion" note above LogSwallowedExceptionCore). AppendStateLog's appender calls THIS
            // function to build a log file's path whenever it (re)opens one, so logging from here is:
            // throw -> log -> AppendStateLog -> AgentmasterStateDir -> throw -> ... unbounded recursion
            // (the appender calls it outside its lock, so it no longer self-deadlocks first, but the
            // recursion stays). The state dir failing is already visible as "no log file at all" —
            // the loudest signal there is.
        }
        return dir;
    }

    void AppendStateLog(std::wstring_view fileLeaf, std::wstring_view line)
    {
        // Agentmaster (UI_THREAD.md §20i, item 5 of §20j): every record goes through this module's shared appender
        // (LogAppender.h), which keeps ONE append handle per log file while its lines come and closes it after
        // LogFiles::kIdleCloseMs of quiet. A line is then one WriteFile into the file cache (2.6 µs measured) instead of an
        // open, a write and a close (132 µs, most of it the open and the close) under one process-wide lock — and it is
        // still in the file when this returns, so a crash loses nothing. The same module's startup timer
        // (StartupTiming.h) shares the appender, so the DLL holds one handle per file.
        //
        // The stamp: a local-time [HH:MM:SS.mmm] prefixed to the START of every record (StampRule::AtLineStart: only at a
        // line boundary, so a partial-line caller is never split mid-line; every current caller writes whole
        // '\n'-terminated records, so each gets exactly one stamp), taken under the appender's lock so a file's stamps
        // never run backwards. It makes the hook event stream, the engine's mechanism tags, the [nav] trail and the
        // observer census time-ordered: turn time, Enter-retry gaps, observer lag and the span between a [nav] begin and
        // its end read straight off the log, in the user's wall-clock time.
        //
        // The folder is resolved only when a file is (re)opened, outside the appender's lock (AgentmasterStateDir re-asserts
        // the profile folder at most every 2 s, so a deleted profile folder comes back as before).
        //
        // ⚠ The logging path (the LOGGING-PATH RECURSION RULE below): neither this nor the appender logs its own failure —
        // a record that cannot be written is lost, as a failed per-line open lost it.
        if (LogFiles::Appender* const appender = LogFiles::SharedAppender())
        {
            appender->Append(fileLeaf, line, LogFiles::StampRule::AtLineStart, []() { return AgentmasterStateDir(); });
        }
    }

    void LogNav(std::wstring_view msg)
    {
        AppendStateLog(L"hooks.log", L"[nav] " + std::wstring{ msg } + L"\n");
    }

    std::wstring ShortId(const std::wstring& id)
    {
        return id.empty() ? std::wstring{ L"(none)" } : id.substr(0, 8);
    }

    // ── Exception forensics (the "never lose a swallowed exception" policy — see ClaudeSpawn.h) ──
    namespace
    {
        // ⚠ LOGGING-PATH RECURSION RULE (read before "completing" the catch(...) sweep in this file).
        // The never-lose-a-swallowed-exception policy says every catch(...) should call
        // LogSwallowedException. There is exactly ONE class of exemption, and it lives in this file:
        // a catch that is itself ON the logging path must stay BARE. The call chain is
        //     LogSwallowedException -> LogSwallowedExceptionCore
        //         -> ExcLogThrottleAllow / CaptureRecentThrowStacksText -> FormatAddressModuleRva
        //         -> AppendStateLog -> LogFiles::Appender (LogAppender.h; its idle-close timer on a
        //            thread-pool thread too) -> AgentmasterStateDir
        // so logging from any link re-enters the chain: unbounded recursion, and inside the appender
        // a hard self-deadlock on its non-recursive mutex. The bare links are marked individually:
        // AgentmasterStateDir, the appender's catches (LogAppender.h), InstallThrowStackCapture,
        // FormatAddressModuleRva, CaptureRecentThrowStacksText, ExcLogThrottleAllow,
        // LogSwallowedExceptionCore, and LogSwallowedException's own two guards. Every OTHER catch(...)
        // in the engine logs.
        constexpr ULONG kMsvcCppExceptionCode = 0xE06D7363UL; // the MSVC C++ `throw` SEH code
        constexpr size_t kThrowFrameCap = 64;
        constexpr size_t kThrowRingSize = 4;

        struct ThrowStackEntry
        {
            void* frames[kThrowFrameCap];
            USHORT count = 0;
            ULONGLONG tick = 0; // GetTickCount64 at raise time (for the "age Nms" label)
        };
        struct ThrowStackRing
        {
            ThrowStackEntry entries[kThrowRingSize];
            size_t next = 0;
            size_t seen = 0;
        };
        // Per-thread: a C++ throw is raised + unwound on one thread, so the catch site reads its own
        // thread's ring. A coroutine's stored exception RE-raises at the resuming co_await (captured
        // again, on the resuming thread) — the resume thread's ring then holds the rethrow, and when
        // throw + resume share a thread the older entries still hold the ORIGINAL raise.
        thread_local ThrowStackRing t_throwRing;

        // The VEH: capture-only, first-position, never handles — dispatch is untouched. Runs BEFORE
        // unwinding, i.e. while the throw-site stack is still intact (the whole point). Lock-free +
        // allocation-free (a raw RtlCaptureStackBackTrace into thread_local storage).
        LONG CALLBACK _ThrowStackCaptureVeh(PEXCEPTION_POINTERS info) noexcept
        {
            if (info && info->ExceptionRecord && info->ExceptionRecord->ExceptionCode == kMsvcCppExceptionCode)
            {
                auto& ring = t_throwRing;
                auto& e = ring.entries[ring.next];
                e.count = ::RtlCaptureStackBackTrace(1, static_cast<ULONG>(kThrowFrameCap), e.frames, nullptr);
                e.tick = ::GetTickCount64();
                ring.next = (ring.next + 1) % kThrowRingSize;
                ++ring.seen;
            }
            return EXCEPTION_CONTINUE_SEARCH;
        }

        // Narrow (what()) -> wide, printable-ASCII-safe (exception messages are effectively ASCII;
        // anything else renders '?' rather than guessing a codepage).
        std::wstring WidenNarrowMsg(const char* s)
        {
            std::wstring w;
            if (!s)
            {
                return w;
            }
            for (; *s; ++s)
            {
                const unsigned char c = static_cast<unsigned char>(*s);
                w.push_back((c >= 0x20 && c < 0x7f) ? static_cast<wchar_t>(c) : L'?');
            }
            return w;
        }
    }

    void InstallThrowStackCapture() noexcept
    {
        try
        {
            static std::once_flag s_once;
            std::call_once(s_once, []() noexcept {
                ::AddVectoredExceptionHandler(1 /* first */, &_ThrowStackCaptureVeh);
            });
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (logging-path recursion rule): the capture isn't installed yet, so
            // a log here would report a throw with no stack — and this runs from the same init that
            // brings logging up. Failure degrades to "no throw-site stacks", never to a crash.
        }
    }

    std::wstring FormatAddressModuleRva(const void* address) noexcept
    {
        try
        {
            HMODULE mod{};
            if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     reinterpret_cast<LPCWSTR>(address),
                                     &mod) &&
                mod)
            {
                wchar_t path[MAX_PATH]{};
                const DWORD len = ::GetModuleFileNameW(mod, path, MAX_PATH);
                std::wstring leaf = (len > 0) ? std::wstring{ path, len } : std::wstring{};
                if (const auto slash = leaf.find_last_of(L"\\/"); slash != std::wstring::npos)
                {
                    leaf.erase(0, slash + 1);
                }
                if (leaf.empty())
                {
                    leaf = L"?";
                }
                wchar_t rva[24]{};
                swprintf_s(rva, L"+0x%llX", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(mod)));
                return leaf + rva;
            }
            wchar_t raw[24]{};
            swprintf_s(raw, L"0x%p", address);
            return raw;
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (logging-path recursion rule): called BY the formatter for every
            // captured frame. "?" degrades one frame of one stack; logging would recurse per frame.
            return L"?";
        }
    }

    std::wstring CaptureRecentThrowStacksText(size_t maxEntries) noexcept
    {
        try
        {
            const ThrowStackRing ring = t_throwRing; // snapshot FIRST (a classification rethrow would displace entries)
            const ULONGLONG now = ::GetTickCount64();
            const size_t have = (ring.seen < kThrowRingSize) ? ring.seen : kThrowRingSize;
            const size_t emit = (maxEntries < have) ? maxEntries : have;
            constexpr size_t kFramesPerLine = 40; // keep the line greppable; deep tails elide
            std::wstring out;
            for (size_t k = 0; k < emit; ++k)
            {
                // newest-first: next-1 is the most recent write
                const auto& e = ring.entries[(ring.next + kThrowRingSize - 1 - k) % kThrowRingSize];
                if (e.count == 0)
                {
                    continue;
                }
                out += L"[exc]   throw#" + std::to_wstring(k) +
                       L" (age " + std::to_wstring(now >= e.tick ? now - e.tick : 0) + L"ms, " +
                       std::to_wstring(e.count) + L" frames):";
                const size_t n = (e.count < kFramesPerLine) ? e.count : kFramesPerLine;
                for (size_t i = 0; i < n; ++i)
                {
                    out += L" " + FormatAddressModuleRva(e.frames[i]);
                }
                if (e.count > kFramesPerLine)
                {
                    out += L" ...";
                }
                out += L"\n";
            }
            return out;
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (logging-path recursion rule): called BY LogSwallowedExceptionCore.
            // Degrades to "no stack lines" — the [exc] header (type/hr/message) is still emitted.
            return {};
        }
    }

    bool ExcLogThrottleAllow(const std::wstring& key, unsigned& suppressed) noexcept
    {
        suppressed = 0;
        try
        {
            static std::mutex s_mtx;
            static std::unordered_map<std::wstring, std::pair<ULONGLONG, unsigned>> s_last; // key -> {last-allowed tick, suppressed since}
            constexpr ULONGLONG kWindowMs = 2000;
            const ULONGLONG now = ::GetTickCount64();
            std::lock_guard<std::mutex> lk{ s_mtx };
            auto& slot = s_last[key];
            if (slot.first != 0 && now - slot.first < kWindowMs)
            {
                ++slot.second;
                return false;
            }
            slot.first = now;
            suppressed = slot.second;
            slot.second = 0;
            return true;
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (logging-path recursion rule): called BY LogSwallowedExceptionCore.
            return true; // fail OPEN — losing the throttle must never lose the log
        }
    }

    void LogSwallowedExceptionCore(const wchar_t* context, const std::wstring& detail, const std::wstring& stacksText) noexcept
    {
        try
        {
            const std::wstring ctx = context ? context : L"?";
            unsigned suppressed = 0;
            if (!ExcLogThrottleAllow(L"exc:" + ctx, suppressed))
            {
                return;
            }
            wchar_t tid[16]{};
            swprintf_s(tid, L"0x%X", static_cast<unsigned>(::GetCurrentThreadId()));
            std::wstring block = L"[exc] " + ctx + L": swallowed " + detail + L" tid=" + tid;
            if (suppressed != 0)
            {
                block += L" [suppressed " + std::to_wstring(suppressed) + L" earlier repeat(s)]";
            }
            block += L" (no crash)\n";
            block += stacksText;
            AppendStateLog(L"hooks.log", block);
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (logging-path recursion rule): this IS the log chokepoint. A throw
            // here (OOM composing the block) means the report is lost — reporting THAT would recurse.
        }
    }

    void LogSwallowedException(const wchar_t* context) noexcept
    {
        try
        {
            const std::wstring stacks = CaptureRecentThrowStacksText(); // BEFORE the classification rethrow
            std::wstring detail;
            try
            {
                throw; // classify the in-flight exception (caller guarantees we're inside a catch)
            }
            catch (const std::system_error& e)
            {
                detail = L"std::system_error code=" + std::to_wstring(e.code().value()) + L" msg=\"" + WidenNarrowMsg(e.what()) + L"\"";
            }
            catch (const std::exception& e)
            {
                detail = L"std::exception msg=\"" + WidenNarrowMsg(e.what()) + L"\"";
            }
            catch (...)
            {
                // Not a recursion exemption — this is the classifier's terminal arm (the rethrown
                // exception matched no known type). It RECORDS the unknown, it doesn't swallow.
                detail = L"unknown exception";
            }
            LogSwallowedExceptionCore(context, detail, stacks);
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (logging-path recursion rule): the outer noexcept guard of the
            // reporter itself. Keeps the policy's own machinery from ever becoming the crash.
        }
    }

    std::pair<std::wstring, std::wstring> MaterializeSharedHookFiles(const std::wstring& stateDir, const AppSettings& settings, std::wstring_view claudeExePath)
    {
        const std::wstring forwarderPath = stateDir + L"\\agentmaster-hook.ps1";
        const std::wstring settingsPath = stateDir + L"\\hooks-settings.json";

        const auto forwarderFwd = ToForwardSlashes(forwarderPath);

        // HOOKS.md "Encoding": the forwarder is written WITH a UTF-8 BOM (U+FEFF, which Utf16ToUtf8
        // lays down as EF BB BF). Windows PowerShell 5.1 — what `powershell -File` runs — decodes a
        // BOM-less .ps1 in the ANSI code page, and the script embeds this profile's paths (the
        // bridge.json discovery + the drop log): under a non-ASCII Windows user name (a Hebrew one,
        // say) those literals would parse garbled and the discovery fallback would look in a folder
        // that does not exist. The BOM is the one encoding marker both 5.1 and pwsh honor; the body
        // itself stays pure ASCII, so nothing else about the file changes.
        if (!WriteFileUtf8(forwarderPath, std::wstring(1, static_cast<wchar_t>(0xFEFF)) + BuildForwarderScript(stateDir)))
        {
            return { std::wstring{}, std::wstring{} };
        }
        // HOOKS.md "Hook invocation": exec form (PowerShell spawned directly, no Git Bash / BASH_ENV) for a
        // claude that supports it, else the classic shell form. Decided per write because this file is
        // shared: whichever claude starts next snapshots it (hooks are captured at claude's start).
        const std::wstring execHost = SelectHookExecHost(claudeExePath);
        // The QUESTION hook (INTERACTIVE_TOOLS.md §6): written beside the forwarder (BOM: a non-ASCII profile path, as above) and
        // wired only while a connector that can answer a question is on (QuestionHookWanted: the Telegram bot, or the Teams
        // connector unless it is a mirror) — nothing else can answer a question from elsewhere, and a dialog then needs no
        // helper process at all. Its write failing leaves the file without the hook (the dialogs stay with the PC), never without
        // the forwarder's events.
        std::wstring askFwd;
        if (QuestionHookWanted(settings) && !execHost.empty())
        {
            const std::wstring askPath = AskHookScriptPath(stateDir);
            if (WriteFileUtf8(askPath, std::wstring(1, static_cast<wchar_t>(0xFEFF)) + BuildAskHookScript(stateDir)))
            {
                askFwd = ToForwardSlashes(askPath);
            }
        }
        if (!WriteFileUtf8(settingsPath, BuildHooksSettingsJson(forwarderFwd, settings.model, settings.includeCoAuthoredBy, settings.skipPermissions, execHost, askFwd)))
        {
            return { std::wstring{}, std::wstring{} };
        }
        return { settingsPath, forwarderPath };
    }

    std::wstring AskHookScriptPath(const std::wstring& stateDir)
    {
        return stateDir + L"\\agentmaster-ask.ps1";
    }

    bool QuestionHookWanted(const AppSettings& settings) noexcept
    {
        if (settings.messagingEnabled)
        {
            return true; // the Telegram bot shows every question as a card
        }
        if (!settings.teamsEnabled)
        {
            return false;
        }
        // The Teams connector answers questions unless `teamsInbound` is "none" (a mirror: TEAMS_CHANNEL.md §15.6). The word is
        // read by TeamsModels.h InboundModeFromWord's own rule — white space at both ends dropped, ASCII letters compared
        // without case, anything unknown is "all" — repeated here in its smallest form, because this TU is also compiled into
        // programs that do not carry the connector's headers (the CLI). The m5 suite holds the two rules together.
        const std::wstring& word = settings.teamsInbound;
        const auto isSpace = [](wchar_t c) noexcept { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\xA0'; };
        size_t first = 0;
        size_t last = word.size();
        while (first < last && isSpace(word[first]))
        {
            ++first;
        }
        while (last > first && isSpace(word[last - 1]))
        {
            --last;
        }
        static constexpr std::wstring_view kNone{ L"none" };
        if (last - first != kNone.size())
        {
            return true;
        }
        for (size_t k = 0; k < kNone.size(); ++k)
        {
            const wchar_t c = word[first + k];
            const wchar_t lower = (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
            if (lower != kNone[k])
            {
                return true;
            }
        }
        return false; // "none": nothing the owner does in Teams acts, so nothing there can answer a question
    }

    std::wstring RenderLaunchExtraArgs(const CompiledClaudeLaunch& launch)
    {
        std::wstring out;
        const auto add = [&](const std::wstring& piece) {
            if (piece.empty())
            {
                return;
            }
            if (!out.empty())
            {
                out += L' ';
            }
            out += piece;
        };
        if (!launch.effort.empty())
        {
            // The compile step only lets low/medium/high/xhigh/max through, so the value needs no quoting.
            add(L"--effort " + launch.effort);
        }
        if (!launch.appendSystemPrompt.empty())
        {
            // PsProgramArgument: the managed command line is parsed by PowerShell (the pwsh host's `&`), so a
            // note carrying $, ` or " must be escaped or it would expand / end the argument early.
            add(L"--append-system-prompt " + PsProgramArgument(launch.appendSystemPrompt));
        }
        add(launch.extraArgs); // the user's own arguments, verbatim (the compile step refused Agentmaster's flags)
        return out;
    }

    std::wstring BuildLaunchSettingsJson(std::wstring_view hooksJson, const std::vector<std::pair<std::wstring, std::wstring>>& env)
    {
        std::wstring out{ hooksJson };
        if (env.empty())
        {
            return out;
        }
        // BuildHooksSettingsJson always ends with "\n}\n"; splice the env block in before the final brace
        // (found from the end, so the hooks object's own braces are never touched).
        const size_t close = out.find_last_of(L'}');
        if (close == std::wstring::npos)
        {
            return out; // not a document we built — leave it rather than produce invalid JSON
        }
        std::wstring block = L",\n  \"env\": {";
        for (size_t i = 0; i < env.size(); ++i)
        {
            block += (i ? L",\n    \"" : L"\n    \"") + JsonEscape(env[i].first) + L"\": \"" + JsonEscape(env[i].second) + L"\"";
        }
        block += L"\n  }\n";
        // Trim the newline(s) that precede the closing brace so the block joins the last member cleanly.
        size_t cut = close;
        while (cut > 0 && (out[cut - 1] == L'\n' || out[cut - 1] == L'\r'))
        {
            --cut;
        }
        out = out.substr(0, cut) + block + out.substr(close);
        return out;
    }

    std::wstring MaterializeLaunchSettingsFile(const std::wstring& stateDir, const AppSettings& settings, std::wstring_view claudeExePath, const std::wstring& forwarderPath, const CompiledClaudeLaunch& launch)
    {
        if (forwarderPath.empty())
        {
            return {};
        }
        const std::wstring execHost = SelectHookExecHost(claudeExePath);
        // The preset's model is the file's `model` (it must beat ~/.claude/settings.json's pinned model);
        // without one, the cog's model keeps applying exactly as in the shared hooks file.
        const std::wstring model = launch.model.empty() ? settings.model : launch.model;
        // The question hook rides a preset launch too, under the shared file's rule (MaterializeSharedHookFiles wrote the script;
        // it is referenced only when the file is there, so a failed script write never points claude at nothing).
        std::wstring askFwd;
        if (QuestionHookWanted(settings) && !execHost.empty())
        {
            const std::wstring askPath = AskHookScriptPath(stateDir);
            if (::GetFileAttributesW(askPath.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                askFwd = ToForwardSlashes(askPath);
            }
        }
        const std::wstring content = BuildLaunchSettingsJson(
            BuildHooksSettingsJson(ToForwardSlashes(forwarderPath), model, settings.includeCoAuthoredBy, settings.skipPermissions, execHost, askFwd),
            launch.settingsEnv);
        // Content-addressed name: <preset>-<16 hex>. The preset part only makes the folder readable; the hash
        // is what guarantees a running session's (watched) file is never rewritten under it.
        std::wstring stem;
        for (const wchar_t c : (launch.presetId.empty() ? std::wstring{ L"model" } : launch.presetId))
        {
            const bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'-' || c == L'_' || c == L'.';
            stem.push_back(ok ? c : L'_');
        }
        if (stem.size() > 48)
        {
            stem.resize(48);
        }
        const std::wstring dir = stateDir + L"\\launch-settings";
        const std::wstring path = dir + L"\\" + stem + L"-" + detail::PresetHex(detail::PresetFnv1a(content), 16) + L".json";
        if (::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            // Same name = same content, so the file is normally reused as is: immutable, shared by every
            // identical launch. Its bytes are still compared (a ~3 KB read per launch), because a file that
            // does NOT match its name is broken — something truncated or edited it — and reusing it would
            // start claude on an invalid settings file: no hooks, no provider env, while the provider key
            // still rides ANTHROPIC_AUTH_TOKEN. Such a file is rewritten below.
            if (ReadFileUtf8(path) == content)
            {
                return path;
            }
            AppendStateLog(L"hooks.log", L"[preset] the launch settings file " + path + L" did not match its content hash; rewriting it\n");
        }
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ dir }, ec);
        // ATOMIC (temp + rename): a write that dies half-way (disk full, a crash) must never leave a partial
        // file under the content-addressed name — every later identical launch would reuse it.
        if (!WriteFileUtf8Atomic(path, content))
        {
            AppendStateLog(L"hooks.log", L"[preset] could not write the launch settings file " + path + L"\n");
            return {};
        }
        return path;
    }

    // ---- the /handover command DEFINITION (COMMANDS.md §6) ----
    //
    // Its SHIPPED VERSION HISTORY, as the SHA-256 (lowercase hex) of each version's UTF-8 bytes
    // EXACTLY as WriteFileUtf8 lays them on disk — oldest first, the LAST entry being the digest of
    // the CURRENT text (kHandoverCommandV6 below). The engine harness asserts that last identity,
    // so editing the text without appending its digest FAILS the suite instead of silently
    // orphaning the upgrade rule.
    //
    // WHY DIGESTS AND NOT THE TEXTS: the upgrade rule only ever asks "are these bytes something WE
    // shipped, unmodified?" — a content-IDENTITY question a 64-char digest answers completely — so
    // a superseded version costs ONE line here instead of a permanently frozen 2–3 KB literal. The
    // texts themselves stay in git history (`git log -S<digest>` lands on the commit that retired
    // one; its parent still carries the full literal).
    //
    // ONLY EVER APPEND. An entry is frozen forever: deleting or editing one makes every install
    // still carrying that version look USER-OWNED, and it would never auto-upgrade again.
    //
    // TO SHIP A NEW VERSION: edit the text below (keeping the load-bearing "Write tool" +
    // "HANDOVER-" phrases the markdown await keys on), rename it kHandoverCommandV<N+1>, run the
    // harness — the failing check PRINTS the new digest — and append that digest here.
    const std::vector<std::string_view>& ShippedHandoverCommandHashes()
    {
        static const std::vector<std::string_view> kHashes{
            "adf05f2b979b6be9e83cea513949d2fdd70490c82763bc05440707d087bd3e84", // v1 — the original: write ONE HANDOVER-<topic>.md; the successor's first prompt POINTS at the file
            "1a240220b2c7b4fd28c23f3572ebff979b1f2a28a60d5489ecb6b3bae7f036d1", // v2 — content injection: the file's CONTENT is the successor's first user message (write it AS the briefing)
            "197dab657f66a44211c3bb33b49787e3f4de18cce9712c23a5295eca24c04482", // v3 — never truncate: dropped v2's "long documents truncate to a pointer" caution (the paste tier delivers in full)
            "581aad0004fae77a28bb215415e949e3d84f164eea2496ec0eb2520c6121136e", // v4 — multi-file: several HANDOVER-*.md in one turn, delivered JOINED into one successor
            "f4f1b98250822e018db0dbae0eb75d503078d1b45be99167715e11eb94f604b7", // v5 — self-invocation guard: a MODEL-invoked skill writes no echo, so it must write nothing and redirect the user to TYPE the command
            "f3c88984e10a9d8689c4f0ac70eab3f19d4aac1001c08bb9a04480d6850fbce5", // v6 — FAN-OUT: each file starts its OWN successor tab, so every file must be self-contained
            "e03874c5997929a37f923059e7e2e1ef3b61baa34869b28fe38b2cafc5c54e40", // v7 — CONFIGURABLE WRITE LOCATION: the folder moved to a rendered "WRITE IT IN:" line, defaulting to the session scratchpad
            "cf3ca81256a36a5f2a90cbdc113011682acf41beee77b49f64d3c0f4549ee91c", // v8 — ARGUMENT-HINT (current): the autocomplete frontmatter spelling the §6b "[model] [title] <context-or-filepath>" syntax
        };
        return kHashes;
    }

    // V8 (argument-hint) — the CURRENT text. Adds the `argument-hint:` frontmatter line — the
    // official Claude Code autocomplete field (shown beside the command in the / menu) — spelling
    // the family syntax the §6b per-message hints parse: `[model] [title] <context-or-filepath>`
    // (both brackets OPTIONAL + typed LITERALLY; a [x] naming no model falls back to the title).
    // The value is single-QUOTED YAML deliberately: a plain scalar starting `[` parses as a flow
    // sequence and would break the whole frontmatter block. The "/handover" token inside the hint
    // rides the §6a rename render like every other mention, so a renamed command's hint shows the
    // renamed example.
    // V7 (superseded) moved the file's DIRECTORY out of the prose onto its own rendered
    // "WRITE IT IN: <phrase>" line (AppSettings::commandHandoverWritePath, COMMANDS.md §6c) —
    // shipped default: the session SCRATCHPAD (a briefing is a transient hand-off courier whose
    // CONTENT is injected into the successor anyway — the HANDOVER-*.md litter fix). The line's
    // marker + one-line span are what make the location reversible for the digest identity
    // (RenderShippedCommandWritePath / its inverse below), so KEEP THE MARKER AND KEEP THE PHRASE
    // ON ONE LINE in every future version — V8 keeps it verbatim.
    static constexpr std::wstring_view kHandoverCommandV8 =
        LR"md(---
description: Hand this session's work over to a fresh successor session (Agentmaster opens it automatically)
argument-hint: '[model] [title] <context-or-filepath> - brackets optional + typed literally, e.g. /handover [fable] [my title] finish the tests; a [x] naming no model becomes the title'
---
The user wants to HAND OVER this session's work to a fresh successor Claude session.
Handover context from the user (inline context, or a path to a file you should read and fold in):

$ARGUMENTS

IMPORTANT - this pipeline is triggered ONLY by the user actually TYPING /handover as their
message (Agentmaster detects the typed command's transcript echo; a model-initiated Skill
invocation leaves no such echo, so nothing would be watching). If you are reading this because
YOU invoked the skill yourself rather than the user typing /handover: do NOT write any
handover file - tell the user to type `/handover <context>` themselves, then continue what
you were doing.

Do this NOW, in this exact order:
1. If the context above names a readable file, read it first and incorporate it.
2. Using the Write tool (NOT a shell redirect - the Write tool call itself is the signal
   Agentmaster detects), create ONE new markdown file named `HANDOVER-<short-topic>.md`
   (pick a short kebab-case topic slug; if that name already exists, append `-2`, `-3`, ...).
   WRITE IT IN: your session scratchpad directory (the temp scratchpad folder your own instructions name; if you have none, use the system temp folder)
   EACH `HANDOVER-*.md` file you write in this turn starts its OWN successor tab, in write
   order - so write ONE file for one successor, or write MORE THAN ONE file to fan out
   several parallel successors at once.
3. Each file's CONTENT is injected VERBATIM as ITS successor session's FIRST USER MESSAGE - so
   write every file as a direct briefing TO that successor (imperative, second person), fully
   self-contained: the goal, the current state, decisions made and why, work completed, work
   still in flight, concrete ordered next steps, key file paths (absolute), and any gotchas
   or constraints discovered along the way. A successor has NO other context, cannot see this
   conversation, and cannot see the OTHER files (each goes to a different session - never
   write "continue in file B"). Each file is delivered as ONE message whatever its size - be
   as thorough as the work demands.
4. End your turn right after writing the file(s) (a one-line confirmation is fine). Do not
   start new work.

Agentmaster is watching for those markdown writes: when your turn ends it automatically opens
a successor session tab PER FILE (named like this one, ending in "(handover)", "(handover 2)",
...) in this working directory and injects each document as its own tab's opening user message.
)md";

    std::wstring_view ShippedHandoverCommandText()
    {
        return kHandoverCommandV8;
    }

    // ---- the /handover-here command DEFINITION (COMMANDS.md — the IN-PLACE twin) ----
    //
    // Same shipped-history contract as /handover above, verbatim: SHA-256 per version, oldest
    // first, the last entry being the current text's digest, append-only, frozen forever. Its
    // command text keeps the SAME await-signal contract ("use the Write tool", the
    // `HANDOVER-<topic>.md` leaf) and the same content-injection + never-truncate briefing, but the
    // outcome it describes is the in-place REPLACE: Agentmaster restarts THIS tab into the fresh
    // successor instead of opening a new tab beside it.
    const std::vector<std::string_view>& ShippedHandoverHereCommandHashes()
    {
        static const std::vector<std::string_view> kHashes{
            "87c06df50f4c6fc85cae1786f7b30331152372775432d73932e834ce2b4163b9", // v1 — the original in-place twin (content injection + never-truncate from birth)
            "af205daa5ee0a81cf04355b87840a8aab28a0054023d8806da9085b729a63ae8", // v2 — multi-file: the /handover v4 split-permission line, delivered JOINED
            "7b8ecdc8599a8ad4621121e1cf6ff467bc477a355d019241878a9d0440188f32", // v3 — self-invocation guard (the /handover v5 guard, doubly important for the REPLACE-this-tab variant)
            "27fa954882260765c2348255aa026e1beb88332f8b590aef431f484c51d81c30", // v4 — FAN-OUT: the FIRST file's successor REPLACES this tab, each additional file opens its own beside it
            "fe96f6676fd80a61230bf38265461f331e4c94ec78b184644354d44d88009812", // v5 — CONFIGURABLE WRITE LOCATION: the /handover v7 "WRITE IT IN:" line, same family-wide setting
            "a4ea6a53bb04b954931b6f810ac9b3e1ac96ad73299f9f9aef5037be621f4b82", // v6 — ARGUMENT-HINT (current): the /handover v8 autocomplete syntax hint, in-place example
        };
        return kHashes;
    }

    // V6 (argument-hint) — the CURRENT text: the /handover V8 autocomplete syntax hint for the
    // in-place twin (same single-quoted-YAML rationale; the example names ITS OWN command).
    // V5 (superseded) was the configurable write location: the /handover V7 semantics — the same
    // "WRITE IT IN: <phrase>" line, rendered from the SAME family-wide setting (the location is
    // one rule for the whole family, like the file-match pattern).
    static constexpr std::wstring_view kHandoverHereCommandV6 =
        LR"md(---
description: Hand this session's work over to a fresh session that REPLACES this one in this same tab (Agentmaster restarts the tab automatically)
argument-hint: '[model] [title] <context-or-filepath> - brackets optional + typed literally, e.g. /handover-here [fable] [my title] take over in this tab; a [x] naming no model becomes the title'
---
The user wants to HAND OVER this session's work to a fresh successor Claude session that
REPLACES this conversation IN THIS SAME TAB - Agentmaster restarts the tab into the
successor automatically; this conversation is archived and stays resumable from the
Sessions browser.
Handover context from the user (inline context, or a path to a file you should read and fold in):

$ARGUMENTS

IMPORTANT - this pipeline is triggered ONLY by the user actually TYPING /handover-here as
their message (Agentmaster detects the typed command's transcript echo; a model-initiated
Skill invocation leaves no such echo, so nothing would be watching and no tab would ever be
replaced). If you are reading this because YOU invoked the skill yourself rather than the
user typing /handover-here: do NOT write any handover file - tell the user to type
`/handover-here <context>` themselves, then continue what you were doing.

Do this NOW, in this exact order:
1. If the context above names a readable file, read it first and incorporate it.
2. Using the Write tool (NOT a shell redirect - the Write tool call itself is the signal
   Agentmaster detects), create ONE new markdown file named `HANDOVER-<short-topic>.md`
   (pick a short kebab-case topic slug; if that name already exists, append `-2`, `-3`, ...).
   WRITE IT IN: your session scratchpad directory (the temp scratchpad folder your own instructions name; if you have none, use the system temp folder)
   EACH `HANDOVER-*.md` file you write in this turn starts its OWN successor, in write order:
   the FIRST file's successor REPLACES this tab, and each additional file (you may write
   MORE THAN ONE) opens its own new tab beside it.
3. Each file's CONTENT is injected VERBATIM as ITS successor session's FIRST USER MESSAGE - so
   write every file as a direct briefing TO that successor (imperative, second person), fully
   self-contained: the goal, the current state, decisions made and why, work completed, work
   still in flight, concrete ordered next steps, key file paths (absolute), and any gotchas
   or constraints discovered along the way. A successor has NO other context, cannot see this
   conversation, and cannot see the OTHER files (each goes to a different session - never
   write "continue in file B"). Each file is delivered as ONE message whatever its size - be
   as thorough as the work demands.
4. End your turn right after writing the file(s) (a one-line confirmation is fine). Do not
   start new work - this session is about to be replaced.

Agentmaster is watching for those markdown writes: when your turn ends it automatically
RESTARTS THIS TAB into the first file's successor session (and opens a new tab per additional
file) in this working directory, injecting each document as its session's opening user message.
)md";

    std::wstring_view ShippedHandoverHereCommandText()
    {
        return kHandoverHereCommandV6;
    }

    // ---- the /handover-standby command DEFINITION (COMMANDS.md §5b — the FILL-NOT-SEND member) ----
    //
    // Same shipped-history contract as its two siblings, verbatim: SHA-256 per version, oldest
    // first, the last entry being the current text's digest, append-only, frozen forever. Its text
    // keeps the SAME await-signal contract ("use the Write tool", the `HANDOVER-<topic>.md` leaf,
    // the "WRITE IT IN:" location line) and the same self-contained-briefing discipline, but the
    // outcome it describes is the STANDBY delivery: each file's successor opens as a new tab and
    // the document is TYPED into that session's input box WITHOUT being submitted — the user
    // reviews the pre-filled message and presses Enter themselves. Deliberately NO bare mention of
    // the sibling commands' names in the text: each definition renders only ITS OWN "/<name>"
    // token (RenderShippedCommandText), so a sibling reference would go stale under a rename.
    const std::vector<std::string_view>& ShippedHandoverStandbyCommandHashes()
    {
        static const std::vector<std::string_view> kHashes{
            "2d48a7b6d1024a472ea39bb4bf90cb01db8da75b275b78f29774b6571d4e9c16", // v1 — the original standby: fan-out successors whose briefings are PRE-TYPED into the input box, never submitted
            "66d13b169a66d09b4ee5ab74a2e25ff94dc96dc04ad0521b0e7425d54d3f2376", // v2 — ARGUMENT-HINT (current): the /handover v8 autocomplete syntax hint; its example shows the TITLE-ONLY fallback form
        };
        return kHashes;
    }

    // V2 (argument-hint) — the CURRENT text: the /handover V8 autocomplete syntax hint (same
    // single-quoted-YAML rationale); its example deliberately shows the TITLE-ONLY form — the
    // first bracket naming no model falling back to the title slot — the shape standby is most
    // typed with.
    // V1 (superseded) was the original standby text: the /handover V7 mechanics (fan-out,
    // self-contained files, the rendered "WRITE IT IN:" line, the self-invocation guard) with the
    // delivery description swapped for the fill-not-send contract. KEEP THE MARKER AND KEEP THE
    // PHRASE ON ONE LINE in every future version (the §6c identity fold), and keep the
    // "Write tool" + "HANDOVER-" phrases the markdown await keys on — V2 keeps all of it verbatim.
    static constexpr std::wstring_view kHandoverStandbyCommandV2 =
        LR"md(---
description: Hand this session's work over to fresh successor session(s) whose first message is PRE-TYPED but NOT sent - you review it and press Enter (a handover in standby)
argument-hint: '[model] [title] <context-or-filepath> - brackets optional + typed literally, e.g. /handover-standby [my title] review then press Enter; a [x] naming no model becomes the title'
---
The user wants to HAND OVER this session's work to a fresh successor Claude session IN
STANDBY: Agentmaster opens the successor tab(s) automatically and TYPES each briefing into
its session's input box WITHOUT sending it - the user reviews the pre-filled message there
and presses Enter themselves when ready. Nothing runs until they do.
Handover context from the user (inline context, or a path to a file you should read and fold in):

$ARGUMENTS

IMPORTANT - this pipeline is triggered ONLY by the user actually TYPING /handover-standby as
their message (Agentmaster detects the typed command's transcript echo; a model-initiated
Skill invocation leaves no such echo, so nothing would be watching). If you are reading this
because YOU invoked the skill yourself rather than the user typing /handover-standby: do NOT
write any handover file - tell the user to type `/handover-standby <context>` themselves,
then continue what you were doing.

Do this NOW, in this exact order:
1. If the context above names a readable file, read it first and incorporate it.
2. Using the Write tool (NOT a shell redirect - the Write tool call itself is the signal
   Agentmaster detects), create ONE new markdown file named `HANDOVER-<short-topic>.md`
   (pick a short kebab-case topic slug; if that name already exists, append `-2`, `-3`, ...).
   WRITE IT IN: your session scratchpad directory (the temp scratchpad folder your own instructions name; if you have none, use the system temp folder)
   EACH `HANDOVER-*.md` file you write in this turn starts its OWN successor tab, in write
   order - so write ONE file for one successor, or write MORE THAN ONE file to fan out
   several parallel successors at once.
3. Each file's CONTENT is PRE-TYPED VERBATIM into ITS successor session's input box as a
   ready-to-send first user message (typed, NOT submitted - the user presses Enter there) - so
   write every file as a direct briefing TO that successor (imperative, second person), fully
   self-contained: the goal, the current state, decisions made and why, work completed, work
   still in flight, concrete ordered next steps, key file paths (absolute), and any gotchas
   or constraints discovered along the way. A successor has NO other context, cannot see this
   conversation, and cannot see the OTHER files (each goes to a different session - never
   write "continue in file B"). Each file is delivered as ONE message whatever its size - be
   as thorough as the work demands.
4. End your turn right after writing the file(s) (a one-line confirmation is fine). Do not
   start new work.

Agentmaster is watching for those markdown writes: when your turn ends it automatically opens
a successor session tab PER FILE (named like this one, ending in "(handover)", "(handover 2)",
...) in this working directory and TYPES each document into its own tab's input box, ready to
send - nothing is submitted until the user presses Enter in that tab.
)md";

    std::wstring_view ShippedHandoverStandbyCommandText()
    {
        return kHandoverStandbyCommandV2;
    }

    // ---- customizable command names (COMMANDS.md §6a) — the render / identity pair ----
    //
    // A renamed command's definition text must SAY the new name (the self-invocation guard tells
    // the user what to TYPE), so materializing under a custom name substitutes the "/<default>"
    // token; and recognizing "a version WE shipped, unmodified" under a custom name substitutes it
    // BACK before hashing (the histories stay digests of the DEFAULT-name texts — no per-name
    // digest freezing). The two substitutions are exact inverses because both replace the token
    // only at a WORD BOUNDARY (the following char must not extend the slug — which also keeps a
    // "/handover" replacement from ever corrupting a "/handover-here" mention) and command names
    // are strict ASCII slugs (NormalizeCommandName), so the byte-level form can never split a
    // UTF-8 multi-byte sequence (every continuation byte has the high bit set == a boundary).

    // Does `next` END a "/<name>" token? (Anything that could extend the slug does not.)
    static bool CmdTokenBoundaryW(wchar_t next)
    {
        return !((next >= L'a' && next <= L'z') || (next >= L'A' && next <= L'Z') ||
                 (next >= L'0' && next <= L'9') || next == L'-' || next == L'_');
    }
    static bool CmdTokenBoundaryA(char next)
    {
        return !((next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') ||
                 (next >= '0' && next <= '9') || next == '-' || next == '_');
    }

    std::wstring RenderShippedCommandText(std::wstring_view text, std::wstring_view defaultName, std::wstring_view commandName)
    {
        if (defaultName.empty() || commandName.empty() || defaultName == commandName)
        {
            return std::wstring{ text }; // the default name (or degenerate input) renders verbatim
        }
        const std::wstring token = L"/" + std::wstring{ defaultName };
        const std::wstring repl = L"/" + std::wstring{ commandName };
        std::wstring out;
        out.reserve(text.size() + 32);
        size_t i = 0;
        while (i < text.size())
        {
            if (text.compare(i, token.size(), token) == 0 &&
                (i + token.size() >= text.size() || CmdTokenBoundaryW(text[i + token.size()])))
            {
                out += repl;
                i += token.size();
            }
            else
            {
                out.push_back(text[i]);
                ++i;
            }
        }
        return out;
    }

    std::string NormalizeCommandBytesForIdentity(std::string_view bytes, std::wstring_view defaultName, std::wstring_view commandName)
    {
        if (defaultName.empty() || commandName.empty() || defaultName == commandName)
        {
            return std::string{ bytes }; // identity — nothing was renamed
        }
        // Narrow the two ASCII slugs. A non-ASCII char can't come out of NormalizeCommandName; if
        // one ever arrives (a hand-built caller), refuse the substitution rather than mangle bytes
        // — the file then just reads as user-owned (never a wrong delete/overwrite).
        const auto narrowSlug = [](std::wstring_view w, std::string& out) {
            out.clear();
            out.push_back('/');
            for (const wchar_t c : w)
            {
                if (c > 0x7F)
                {
                    return false;
                }
                out.push_back(static_cast<char>(c));
            }
            return true;
        };
        std::string token; // the CUSTOM token as it sits in the file
        std::string repl; // the default token the history hashes carry
        if (!narrowSlug(commandName, token) || !narrowSlug(defaultName, repl))
        {
            return std::string{ bytes };
        }
        std::string out;
        out.reserve(bytes.size() + 32);
        size_t i = 0;
        while (i < bytes.size())
        {
            if (bytes.compare(i, token.size(), token) == 0 &&
                (i + token.size() >= bytes.size() || CmdTokenBoundaryA(bytes[i + token.size()])))
            {
                out += repl;
                i += token.size();
            }
            else
            {
                out.push_back(bytes[i]);
                ++i;
            }
        }
        return out;
    }

    // ---- customizable WRITE LOCATION (COMMANDS.md §6c) — the render / identity pair ----
    //
    // The same trick the custom NAME uses, over a different span: the shipped texts carry ONE
    // "WRITE IT IN: <phrase>" line whose phrase is the SHIPPED DEFAULT (the session scratchpad);
    // materializing under a configured location swaps that phrase, and asking "are these bytes
    // something WE shipped?" swaps whatever is there BACK to the shipped phrase before hashing.
    //
    // The inverse here is DELIMITED, not value-driven: the span is "everything after the marker up
    // to the end of that line", so the normalization does NOT need to know which location the file
    // was written with — no per-install marker, and a location changed by hand still reads as ours.
    // That is also why the phrase must stay ONE LINE and the marker must stay in every version.
    // (Older versions — v1..v6 / v1..v4 — carry no marker at all, so the normalization is a no-op
    // on them and they still match their own historical digests, which is what keeps a pristine
    // pre-§6c file upgrading.)
    static constexpr std::wstring_view kWriteLocationMarker = L"WRITE IT IN: ";
    static constexpr std::string_view kWriteLocationMarkerA = "WRITE IT IN: ";
    // The phrase the SHIPPED texts literally contain (asserted by the harness against both texts).
    static constexpr std::wstring_view kWriteLocationShippedPhrase = L"your session scratchpad directory (the temp scratchpad folder your own instructions name; if you have none, use the system temp folder)";

    std::wstring CommandWritePathPhrase(std::wstring_view writePath)
    {
        const std::wstring v = NormalizeCommandWritePath(writePath);
        if (CommandWritePathIsScratchpad(v))
        {
            return std::wstring{ kWriteLocationShippedPhrase };
        }
        if (v == L"./" || v == L".\\" || v == L".")
        {
            return L"the current working directory"; // the pre-§6c behavior, as a preset
        }
        const bool absolute = (v.size() >= 2 && v[1] == L':') || (!v.empty() && (v[0] == L'\\' || v[0] == L'/'));
        std::wstring s = L"`" + v + L"`";
        s += absolute ? L" (create the folder if it does not exist)" :
                        L", relative to the current working directory (create the folder if it does not exist)";
        return s;
    }

    // Replace the phrase on EVERY "WRITE IT IN: …" line with `phrase`. `end` of a span is the line
    // terminator (a CR before an LF is kept, so a CRLF text round-trips). Shared by the wide render
    // and the narrow identity inverse, which differ only in their character type.
    template<typename StrT, typename ViewT>
    static StrT ReplaceWriteLocationSpans(ViewT text, ViewT marker, ViewT phrase, typename StrT::value_type lf, typename StrT::value_type cr)
    {
        StrT out{ text };
        size_t from = 0;
        for (;;)
        {
            const size_t m = out.find(marker, from);
            if (m == StrT::npos)
            {
                break;
            }
            const size_t b = m + marker.size();
            size_t e = out.find(lf, b);
            if (e == StrT::npos)
            {
                e = out.size();
            }
            if (e > b && out[e - 1] == cr)
            {
                --e;
            }
            out.replace(b, e - b, phrase);
            from = b + phrase.size();
        }
        return out;
    }

    std::wstring RenderShippedCommandWritePath(std::wstring_view text, std::wstring_view writePath)
    {
        const std::wstring phrase = CommandWritePathPhrase(writePath);
        if (phrase == kWriteLocationShippedPhrase)
        {
            return std::wstring{ text }; // the shipped default renders verbatim
        }
        return ReplaceWriteLocationSpans<std::wstring, std::wstring_view>(text, kWriteLocationMarker, phrase, L'\n', L'\r');
    }

    std::string NormalizeCommandWritePathBytesForIdentity(std::string_view bytes)
    {
        // ASCII marker + (normally) ASCII phrase; a non-ASCII folder name in the file is spanned by
        // BYTE positions bounded by '\n', and every UTF-8 continuation byte has the high bit set, so
        // the span can never split a multi-byte character.
        const std::string phrase = Utf16ToUtf8(kWriteLocationShippedPhrase);
        if (bytes.find(kWriteLocationMarkerA) == std::string_view::npos)
        {
            return std::string{ bytes }; // no marker (a pre-§6c version, or a rewritten text)
        }
        return ReplaceWriteLocationSpans<std::string, std::string_view>(bytes, kWriteLocationMarkerA, phrase, '\n', '\r');
    }

    // Read a definition file's bytes, bounded (our texts are ~3 KB; a file past 64 KiB is certainly
    // not a pristine ours, and a truncated read's digest matches nothing anyway). "" == unreadable
    // or empty, which every caller treats as USER-OWNED (never overwrite/delete blind).
    static std::string ReadCommandDefinitionBytes(const std::wstring& path)
    {
        std::string bytes;
        try
        {
            std::ifstream f(std::filesystem::path{ path }, std::ios::binary);
            if (f)
            {
                bytes.resize(64 * 1024);
                f.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                bytes.resize(static_cast<size_t>(f.gcount()));
            }
        }
        catch (...)
        {
            // Rule #18 — this recovery is CONSEQUENTIAL, so it must never be silent: an unreadable
            // definition reads as USER-OWNED, and a user-owned file is never overwritten, so the
            // command silently stops upgrading. Safe to log (not on the logging path).
            LogSwallowedException(L"ReadCommandDefinitionBytes");
            bytes.clear();
        }
        return bytes;
    }

    // "Are these bytes a version WE shipped, unmodified?" — the ONE identity question behind the
    // upgrade, the rename/disable removal, and the cog's status line. Both customization spans are
    // undone before hashing: the NAME token (needs the configured pair) and the §6c WRITE-LOCATION
    // line (delimited, so it needs nothing). Two candidates are tried because the location
    // normalization must not disturb the historical texts: the name-normalized bytes match any
    // version verbatim, the additionally location-normalized bytes match a CURRENT version rendered
    // under a custom location. Returns the matched history index, or -1 for user-owned.
    static int MatchShippedCommandVersion(std::string_view bytes, const std::vector<std::string_view>& shippedHashes, std::wstring_view defaultName, std::wstring_view commandName)
    {
        if (bytes.empty() || shippedHashes.empty())
        {
            return -1;
        }
        const bool custom = !commandName.empty() && !defaultName.empty() && commandName != defaultName;
        const std::string nameNorm = custom ? NormalizeCommandBytesForIdentity(bytes, defaultName, commandName) : std::string{ bytes };
        const std::string locNorm = NormalizeCommandWritePathBytesForIdentity(nameNorm);
        const std::string digests[2] = { Sha256Hex(nameNorm), locNorm == nameNorm ? std::string{} : Sha256Hex(locNorm) };
        for (const auto& d : digests)
        {
            if (d.empty())
            {
                continue;
            }
            for (size_t i = 0; i < shippedHashes.size(); ++i)
            {
                if (d == shippedHashes[i])
                {
                    return static_cast<int>(i);
                }
            }
        }
        return -1;
    }

    // Shared core of the shipped slash-command DEFINITION writers (the /handover family —
    // COMMANDS.md §6). Write policy: create-if-absent PLUS a version-aware UPGRADE — a file whose
    // SHA-256 matches a PRIOR shipped version of THIS command is ours and untouched by the user, so
    // it silently upgrades to the current text; anything else (the user's own command, an edited
    // copy of ours, or the already-current text) is NEVER overwritten (the ApplyEnvDefaults
    // discipline: a user edit sticks forever). `shippedHashes` is that command's FULL history,
    // oldest first with the CURRENT text's digest last — so the walk below covers exactly the PRIOR
    // versions and an already-current file matches nothing (no rewrite, no log line). The
    // load-bearing instructions every version of every command in the family keeps: "use the Write
    // tool" (the transcript tool_use is the signal the markdown await keys on — a shell-redirect
    // write is invisible) and the "HANDOVER-" name (the await's leaf preference). `logLabel` names
    // the command in the log lines so the trails stay per-command ("handover" / "handover-here").
    // `defaultName`/`commandName` are the §6a custom-name seam and `writePath` the §6c
    // write-location seam: both are RENDERED into the text we write and UNDONE before hashing, so
    // "ours, unmodified" stays a content-identity question under any name and any location. Empty
    // values are a pass-through on both (the pre-customization behavior, byte-identical).
    //
    // The rewrite rule is "ours AND not already exactly what we would write": that covers a version
    // UPGRADE (an older digest) and a re-render of the CURRENT version under a changed name or
    // write location — while a file byte-identical to `textToWrite` is a no-op (no write, no log).
    static std::wstring EnsureShippedCommandFileCore(const std::wstring& configDir, std::wstring_view fileLeaf, const std::vector<std::string_view>& shippedHashes, std::wstring_view currentText, std::wstring_view logLabel, std::wstring_view defaultName, std::wstring_view commandName, std::wstring_view writePath)
    try
    {
        if (configDir.empty() || fileLeaf.empty() || shippedHashes.empty() || currentText.empty())
        {
            return {};
        }
        const bool custom = !commandName.empty() && !defaultName.empty() && commandName != defaultName;
        std::wstring textToWrite = custom ? RenderShippedCommandText(currentText, defaultName, commandName) : std::wstring{ currentText };
        textToWrite = RenderShippedCommandWritePath(textToWrite, writePath); // §6c (no-op on the shipped default)
        const std::wstring commandsDir = configDir + L"\\commands";
        const std::wstring path = commandsDir + L"\\" + std::wstring{ fileLeaf };
        if (::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            // Present. Ours (SHA-256 == some shipped version, both customization spans undone) and
            // not already the exact bytes we'd write => rewrite; anything else — user-owned, or
            // already current — is left exactly as it is.
            const std::string bytes = ReadCommandDefinitionBytes(path);
            const int matched = MatchShippedCommandVersion(bytes, shippedHashes, defaultName, commandName);
            if (matched >= 0)
            {
                if (bytes == Utf16ToUtf8(textToWrite))
                {
                    return path; // already exactly current, under this name + location — no-op
                }
                const size_t current = shippedHashes.size();
                const std::wstring vArrow = (static_cast<size_t>(matched) + 1 < current) ?
                                                (L" (shipped v" + std::to_wstring(matched + 1) + L" -> v" + std::to_wstring(current) + L"): ") :
                                                (L" (shipped v" + std::to_wstring(current) + L" re-rendered): ");
                if (WriteFileUtf8Atomic(path, textToWrite))
                {
                    AppendStateLog(L"hooks.log", L"[engine] " + std::wstring{ logLabel } + L" command upgraded" + vArrow + path + L"\n");
                }
                else
                {
                    // Silent-failure surfacing (the [persist-fail] convention the create path below
                    // already follows): the rewrite could not be written — a locked or read-only
                    // file, a full disk. Atomicity means the PRIOR definition is still intact and
                    // still works, and the next reconcile retries; but a definition stuck on an old
                    // version (or an old location) must not be invisible.
                    AppendStateLog(L"hooks.log", L"[persist-fail] " + std::wstring{ logLabel } + L" command upgrade" + vArrow + path + L"\n");
                }
                return path; // rewritten (or failed best-effort — the old text still works)
            }
            return path; // user-owned — never overwrite (the cog's Reinstall is the explicit escape)
        }
        ::CreateDirectoryW(configDir.c_str(), nullptr);
        ::CreateDirectoryW(commandsDir.c_str(), nullptr);
        if (!WriteFileUtf8Atomic(path, textToWrite))
        {
            AppendStateLog(L"hooks.log", L"[persist-fail] " + std::wstring{ logLabel } + L" command definition: " + path + L"\n");
            return {};
        }
        return path;
    }
    catch (...)
    {
        // Safeguard: engine init must never be derailed by this best-effort global-config write
        // (the feature simply stays dormant until a later launch succeeds).
        LogSwallowedException(L"EnsureShippedCommandFileIn");
        return {};
    }

    std::wstring EnsureShippedCommandFileIn(const std::wstring& configDir, std::wstring_view fileLeaf, const std::vector<std::string_view>& shippedHashes, std::wstring_view currentText, std::wstring_view logLabel)
    {
        // The nameless (default-name, default-location) form — the pre-customization signature.
        return EnsureShippedCommandFileCore(configDir, fileLeaf, shippedHashes, currentText, logLabel, {}, {}, {});
    }

    std::wstring EnsureShippedCommandFileNamedIn(const std::wstring& configDir, std::wstring_view defaultName, const std::vector<std::string_view>& shippedHashes, std::wstring_view currentText, std::wstring_view logLabel, std::wstring_view commandName, std::wstring_view writePath)
    {
        // Belt: the leaf is built from the name, so it MUST be a clean slug even if a caller skips
        // the settings-layer normalization (a path separator here would escape the commands dir).
        const std::wstring name = NormalizeCommandName(commandName);
        if (name.empty())
        {
            return {};
        }
        return EnsureShippedCommandFileCore(configDir, name + L".md", shippedHashes, currentText, logLabel, defaultName, name, writePath);
    }

    // COMMANDS.md §6c — the cog's "Reinstall definition files" escape hatch. The write policy above
    // NEVER overwrites a file it does not recognize, which is exactly right (a user edit sticks
    // forever) but leaves a hand-edited definition frozen on old instructions — and therefore
    // pointing at the old write location, silently ignoring the setting. This is the ONE
    // user-initiated, confirmed path that overwrites regardless of digest: same rendered text, same
    // atomic write, no identity question asked.
    std::wstring ForceReinstallShippedCommandFileNamedIn(const std::wstring& configDir, std::wstring_view defaultName, std::wstring_view currentText, std::wstring_view logLabel, std::wstring_view commandName, std::wstring_view writePath)
    try
    {
        const std::wstring name = NormalizeCommandName(commandName);
        if (configDir.empty() || name.empty() || currentText.empty())
        {
            return {};
        }
        std::wstring textToWrite = RenderShippedCommandText(currentText, defaultName, name);
        textToWrite = RenderShippedCommandWritePath(textToWrite, writePath);
        const std::wstring commandsDir = configDir + L"\\commands";
        const std::wstring path = commandsDir + L"\\" + name + L".md";
        ::CreateDirectoryW(configDir.c_str(), nullptr);
        ::CreateDirectoryW(commandsDir.c_str(), nullptr);
        if (!WriteFileUtf8Atomic(path, textToWrite))
        {
            AppendStateLog(L"hooks.log", L"[persist-fail] " + std::wstring{ logLabel } + L" command REINSTALL: " + path + L"\n");
            return {};
        }
        AppendStateLog(L"hooks.log", L"[engine] " + std::wstring{ logLabel } + L" command REINSTALLED (user-requested overwrite): " + path + L"\n");
        return path;
    }
    catch (...)
    {
        LogSwallowedException(L"ForceReinstallShippedCommandFileNamedIn");
        return {};
    }

    ShippedCommandFileState InspectShippedCommandFileNamedIn(const std::wstring& configDir, std::wstring_view defaultName, const std::vector<std::string_view>& shippedHashes, std::wstring_view currentText, std::wstring_view commandName, std::wstring_view writePath)
    try
    {
        const std::wstring name = NormalizeCommandName(commandName);
        if (configDir.empty() || name.empty() || currentText.empty() || shippedHashes.empty())
        {
            return ShippedCommandFileState::Missing;
        }
        const std::wstring path = configDir + L"\\commands\\" + name + L".md";
        if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            return ShippedCommandFileState::Missing;
        }
        const std::string bytes = ReadCommandDefinitionBytes(path);
        if (MatchShippedCommandVersion(bytes, shippedHashes, defaultName, name) < 0)
        {
            return ShippedCommandFileState::UserOwned;
        }
        std::wstring textToWrite = RenderShippedCommandText(currentText, defaultName, name);
        textToWrite = RenderShippedCommandWritePath(textToWrite, writePath);
        return bytes == Utf16ToUtf8(textToWrite) ? ShippedCommandFileState::UpToDate : ShippedCommandFileState::OursStale;
    }
    catch (...)
    {
        // A read/hash hiccup must not be reported as "yours" (which would nudge the user to
        // Reinstall over a file we may well own) nor as "up to date" (which would hide a real
        // divergence): OursStale is the honest middle — the next reconcile re-decides from disk.
        LogSwallowedException(L"InspectShippedCommandFileNamedIn");
        return ShippedCommandFileState::OursStale;
    }

    bool RemoveShippedCommandFileNamedIn(const std::wstring& configDir, std::wstring_view defaultName, const std::vector<std::string_view>& shippedHashes, std::wstring_view logLabel, std::wstring_view commandName)
    try
    {
        const std::wstring name = NormalizeCommandName(commandName); // slug belt, like the named Ensure
        if (configDir.empty() || name.empty() || shippedHashes.empty())
        {
            return false;
        }
        const std::wstring path = configDir + L"\\commands\\" + name + L".md";
        if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            return false; // already gone — nothing to migrate
        }
        const std::string bytes = ReadCommandDefinitionBytes(path);
        if (bytes.empty())
        {
            return false; // unreadable/empty — never delete blind (user-owned until proven ours)
        }
        // ANY shipped version counts here — INCLUDING the current one: a rename/disable must
        // migrate a fully-current pristine file away just the same as a stale one. A digest match
        // after the name + §6c write-location normalizations is proof the bytes are OURS,
        // unmodified, under whatever name and whatever configured location.
        if (MatchShippedCommandVersion(bytes, shippedHashes, defaultName, name) < 0)
        {
            return false; // user-owned (edited, or a same-named foreign command) — never delete
        }
        if (!::DeleteFileW(path.c_str()))
        {
            AppendStateLog(L"hooks.log", L"[persist-fail] " + std::wstring{ logLabel } + L" command removal (renamed/disabled): " + path + L"\n");
            return false;
        }
        AppendStateLog(L"hooks.log", L"[engine] " + std::wstring{ logLabel } + L" command removed (renamed/disabled; pristine ours): " + path + L"\n");
        return true;
    }
    catch (...)
    {
        LogSwallowedException(L"RemoveShippedCommandFileNamedIn");
        return false;
    }

    std::wstring ReconcileShippedCommandFileIn(const std::wstring& configDir, std::wstring_view defaultName, const std::vector<std::string_view>& shippedHashes, std::wstring_view currentText, std::wstring_view logLabel, std::wstring_view previouslyMaterializedName, std::wstring_view configuredName, bool enabled, std::wstring_view writePath)
    {
        const std::wstring prev = NormalizeCommandName(previouslyMaterializedName);
        std::wstring want = enabled ? NormalizeCommandName(configuredName) : std::wstring{};
        if (enabled && want.empty())
        {
            want = defaultName; // "enabled but nameless" is not a state — fall back to the default
        }
        // 1) The previously-materialized file is no longer wanted under that name (rename /
        //    disable) — migrate it away. Ours-pristine only: a file the user edited sticks
        //    forever and is simply left in place (their content, their command).
        if (!prev.empty() && prev != want)
        {
            RemoveShippedCommandFileNamedIn(configDir, defaultName, shippedHashes, logLabel, prev);
        }
        // 2) Disabled — nothing materialized (the marker goes empty; the binding side skips too).
        if (want.empty())
        {
            AppendStateLog(L"hooks.log", L"[engine] " + std::wstring{ logLabel } + L" command disabled (no definition materialized)\n");
            return {};
        }
        // 3) Materialize the configured name + write location (create-if-absent + the
        //    version-aware upgrade, which also re-renders on a changed location — §6c).
        const std::wstring path = EnsureShippedCommandFileNamedIn(configDir, defaultName, shippedHashes, currentText, logLabel, want, writePath);
        if (path.empty())
        {
            return {}; // failed write — marker stays empty, the next init just tries again
        }
        AppendStateLog(L"hooks.log", L"[engine] " + std::wstring{ logLabel } + L" command: " + path + L"\n");
        return want;
    }

    std::wstring EnsureHandoverCommandFileIn(const std::wstring& configDir)
    {
        return EnsureShippedCommandFileIn(configDir, L"handover.md", ShippedHandoverCommandHashes(), ShippedHandoverCommandText(), L"handover");
    }

    std::wstring EnsureHandoverHereCommandFileIn(const std::wstring& configDir)
    {
        return EnsureShippedCommandFileIn(configDir, L"handover-here.md", ShippedHandoverHereCommandHashes(), ShippedHandoverHereCommandText(), L"handover-here");
    }

    std::wstring EnsureHandoverStandbyCommandFileIn(const std::wstring& configDir)
    {
        return EnsureShippedCommandFileIn(configDir, L"handover-standby.md", ShippedHandoverStandbyCommandHashes(), ShippedHandoverStandbyCommandText(), L"handover-standby");
    }

    // CLAUDE_CONFIG_DIR > ~/.claude — the same resolution ClaudeProjectsDir applies (the
    // commands dir is a sibling of projects/ under the one Claude config root).
    static std::wstring ResolveClaudeCommandsBase()
    {
        std::wstring base = GetEnvW(L"CLAUDE_CONFIG_DIR");
        if (base.empty())
        {
            const std::wstring home = GetEnvW(L"USERPROFILE");
            if (home.empty())
            {
                return {};
            }
            base = home + L"\\.claude";
        }
        return base;
    }

    std::wstring EnsureHandoverCommandFile()
    {
        const std::wstring base = ResolveClaudeCommandsBase();
        return base.empty() ? std::wstring{} : EnsureHandoverCommandFileIn(base);
    }

    std::wstring EnsureHandoverHereCommandFile()
    {
        const std::wstring base = ResolveClaudeCommandsBase();
        return base.empty() ? std::wstring{} : EnsureHandoverHereCommandFileIn(base);
    }

    std::wstring EnsureHandoverStandbyCommandFile()
    {
        const std::wstring base = ResolveClaudeCommandsBase();
        return base.empty() ? std::wstring{} : EnsureHandoverStandbyCommandFileIn(base);
    }

    HandoverFamilyNames ReconcileHandoverCommandFilesIn(const std::wstring& configDir, const AppSettings& settings)
    try
    {
        // Belt: heal the configured names again here (the Persistence load already does) so a
        // hand-built AppSettings can never reconcile two commands onto ONE name. The three
        // histories are digest-disjoint (test-asserted), so even a pathological marker overlap
        // can't make one command's migration delete ANOTHER's pristine file — the ours-check
        // hashes against each command's OWN history.
        std::wstring hoName = settings.commandHandoverName;
        std::wstring hhName = settings.commandHandoverHereName;
        std::wstring hsName = settings.commandHandoverStandbyName;
        ResolveCommandNameTriple(hoName, hhName, hsName);
        const std::wstring ho = ReconcileShippedCommandFileIn(configDir,
                                                              kDefaultHandoverCommandName,
                                                              ShippedHandoverCommandHashes(),
                                                              ShippedHandoverCommandText(),
                                                              L"handover",
                                                              settings.commandHandoverMaterializedName,
                                                              hoName,
                                                              settings.commandHandoverEnabled,
                                                              settings.commandHandoverWritePath);
        const std::wstring hh = ReconcileShippedCommandFileIn(configDir,
                                                              kDefaultHandoverHereCommandName,
                                                              ShippedHandoverHereCommandHashes(),
                                                              ShippedHandoverHereCommandText(),
                                                              L"handover-here",
                                                              settings.commandHandoverHereMaterializedName,
                                                              hhName,
                                                              settings.commandHandoverHereEnabled,
                                                              settings.commandHandoverWritePath);
        const std::wstring hs = ReconcileShippedCommandFileIn(configDir,
                                                              kDefaultHandoverStandbyCommandName,
                                                              ShippedHandoverStandbyCommandHashes(),
                                                              ShippedHandoverStandbyCommandText(),
                                                              L"handover-standby",
                                                              settings.commandHandoverStandbyMaterializedName,
                                                              hsName,
                                                              settings.commandHandoverStandbyEnabled,
                                                              settings.commandHandoverWritePath);
        return { ho, hh, hs };
    }
    catch (...)
    {
        // Safeguard + Rule #18. This runs at engine init from a point OUTSIDE Engine.cpp's own
        // init net, and only the leaf writers (EnsureShippedCommandFileCore /
        // RemoveShippedCommandFileNamedIn) carry function-try blocks — the name healing, the
        // marker plumbing and the log-line building above do not. An escape here would derail
        // engine init for the whole run. Report the PREVIOUS markers unchanged (the same recovery
        // the no-config-root path takes): never flip a marker over a failure we did not complete,
        // so the next init reconciles from the truth on disk.
        LogSwallowedException(L"ReconcileHandoverCommandFilesIn");
        return { settings.commandHandoverMaterializedName, settings.commandHandoverHereMaterializedName, settings.commandHandoverStandbyMaterializedName };
    }

    HandoverFamilyNames ReconcileHandoverCommandFiles(const AppSettings& settings)
    try
    {
        const std::wstring base = ResolveClaudeCommandsBase();
        if (base.empty())
        {
            // No config root resolvable — report the previous reality unchanged (never flip the
            // markers to "" over a transient env problem; nothing was migrated or written).
            return { settings.commandHandoverMaterializedName, settings.commandHandoverHereMaterializedName, settings.commandHandoverStandbyMaterializedName };
        }
        return ReconcileHandoverCommandFilesIn(base, settings);
    }
    catch (...)
    {
        // The env-resolution half of the same net (ResolveClaudeCommandsBase reads the environment
        // and builds a path); same recovery — markers unchanged, nothing claimed.
        LogSwallowedException(L"ReconcileHandoverCommandFiles");
        return { settings.commandHandoverMaterializedName, settings.commandHandoverHereMaterializedName, settings.commandHandoverStandbyMaterializedName };
    }

    // The name a /handover-family command's definition file lives under RIGHT NOW: the engine's
    // MATERIALIZED marker — DISK REALITY, never the configured name. "" == this command has no
    // definition file to act on (it is disabled this run; the marker is what the reconcile set).
    //
    // Deliberately marker-only: the configured name may be one the user just TYPED and Save has
    // not restarted into, so acting on it would materialize a file whose CommandWatch binding does
    // not exist yet — a typed /newname that does nothing while /oldname disappears. A RENAME stays
    // restart-applied (§6a), where the file and the binding move together. (A pre-§6a settings.json
    // reads the DEFAULT names as its markers, so "the file exists but the marker is empty" is not a
    // reachable state; a definition someone DELETED still has its marker and is recreated here.)
    static HandoverFamilyNames LiveHandoverCommandNames(const AppSettings& settings)
    {
        return { NormalizeCommandName(settings.commandHandoverMaterializedName),
                 NormalizeCommandName(settings.commandHandoverHereMaterializedName),
                 NormalizeCommandName(settings.commandHandoverStandbyMaterializedName) };
    }

    // COMMANDS.md §6c — re-render the LIVE definition files with the CURRENT write location (and
    // the current shipped text). This is what the cog's Save calls, and it is why the write path
    // applies to the NEXT handover with no restart: it only ever rewrites a file we RECOGNIZE
    // (EnsureShippedCommandFileNamedIn's policy is unchanged — a user-edited definition is left
    // frozen, which the cog surfaces + offers Reinstall for), and it never renames, migrates or
    // deletes anything.
    HandoverFamilyNames RefreshHandoverCommandWritePathIn(const std::wstring& configDir, const AppSettings& settings)
    try
    {
        const auto [hoName, hhName, hsName] = LiveHandoverCommandNames(settings);
        HandoverFamilyNames out;
        if (!hoName.empty())
        {
            out.handover = EnsureShippedCommandFileNamedIn(configDir, kDefaultHandoverCommandName, ShippedHandoverCommandHashes(), ShippedHandoverCommandText(), L"handover", hoName, settings.commandHandoverWritePath);
        }
        if (!hhName.empty())
        {
            out.here = EnsureShippedCommandFileNamedIn(configDir, kDefaultHandoverHereCommandName, ShippedHandoverHereCommandHashes(), ShippedHandoverHereCommandText(), L"handover-here", hhName, settings.commandHandoverWritePath);
        }
        if (!hsName.empty())
        {
            out.standby = EnsureShippedCommandFileNamedIn(configDir, kDefaultHandoverStandbyCommandName, ShippedHandoverStandbyCommandHashes(), ShippedHandoverStandbyCommandText(), L"handover-standby", hsName, settings.commandHandoverWritePath);
        }
        return out;
    }
    catch (...)
    {
        LogSwallowedException(L"RefreshHandoverCommandWritePathIn");
        return {};
    }

    HandoverFamilyNames RefreshHandoverCommandWritePath(const AppSettings& settings)
    try
    {
        const std::wstring base = ResolveClaudeCommandsBase();
        return base.empty() ? HandoverFamilyNames{} : RefreshHandoverCommandWritePathIn(base, settings);
    }
    catch (...)
    {
        LogSwallowedException(L"RefreshHandoverCommandWritePath");
        return {};
    }

    HandoverFamilyNames ReinstallHandoverCommandFilesIn(const std::wstring& configDir, const AppSettings& settings)
    try
    {
        const auto [hoName, hhName, hsName] = LiveHandoverCommandNames(settings);
        HandoverFamilyNames out;
        if (!hoName.empty())
        {
            out.handover = ForceReinstallShippedCommandFileNamedIn(configDir, kDefaultHandoverCommandName, ShippedHandoverCommandText(), L"handover", hoName, settings.commandHandoverWritePath);
        }
        if (!hhName.empty())
        {
            out.here = ForceReinstallShippedCommandFileNamedIn(configDir, kDefaultHandoverHereCommandName, ShippedHandoverHereCommandText(), L"handover-here", hhName, settings.commandHandoverWritePath);
        }
        if (!hsName.empty())
        {
            out.standby = ForceReinstallShippedCommandFileNamedIn(configDir, kDefaultHandoverStandbyCommandName, ShippedHandoverStandbyCommandText(), L"handover-standby", hsName, settings.commandHandoverWritePath);
        }
        return out;
    }
    catch (...)
    {
        LogSwallowedException(L"ReinstallHandoverCommandFilesIn");
        return {};
    }

    HandoverFamilyNames ReinstallHandoverCommandFiles(const AppSettings& settings)
    try
    {
        const std::wstring base = ResolveClaudeCommandsBase();
        return base.empty() ? HandoverFamilyNames{} : ReinstallHandoverCommandFilesIn(base, settings);
    }
    catch (...)
    {
        LogSwallowedException(L"ReinstallHandoverCommandFiles");
        return {};
    }

    HandoverFamilyFileStates InspectHandoverCommandFilesIn(const std::wstring& configDir, const AppSettings& settings)
    try
    {
        const auto [hoName, hhName, hsName] = LiveHandoverCommandNames(settings);
        HandoverFamilyFileStates out;
        out.handover = hoName.empty() ? ShippedCommandFileState::Missing :
                                        InspectShippedCommandFileNamedIn(configDir, kDefaultHandoverCommandName, ShippedHandoverCommandHashes(), ShippedHandoverCommandText(), hoName, settings.commandHandoverWritePath);
        out.here = hhName.empty() ? ShippedCommandFileState::Missing :
                                    InspectShippedCommandFileNamedIn(configDir, kDefaultHandoverHereCommandName, ShippedHandoverHereCommandHashes(), ShippedHandoverHereCommandText(), hhName, settings.commandHandoverWritePath);
        out.standby = hsName.empty() ? ShippedCommandFileState::Missing :
                                       InspectShippedCommandFileNamedIn(configDir, kDefaultHandoverStandbyCommandName, ShippedHandoverStandbyCommandHashes(), ShippedHandoverStandbyCommandText(), hsName, settings.commandHandoverWritePath);
        return out;
    }
    catch (...)
    {
        LogSwallowedException(L"InspectHandoverCommandFilesIn");
        return { ShippedCommandFileState::OursStale, ShippedCommandFileState::OursStale, ShippedCommandFileState::OursStale };
    }

    HandoverFamilyFileStates InspectHandoverCommandFiles(const AppSettings& settings)
    try
    {
        const std::wstring base = ResolveClaudeCommandsBase();
        return base.empty() ? HandoverFamilyFileStates{} :
                              InspectHandoverCommandFilesIn(base, settings);
    }
    catch (...)
    {
        LogSwallowedException(L"InspectHandoverCommandFiles");
        return { ShippedCommandFileState::OursStale, ShippedCommandFileState::OursStale, ShippedCommandFileState::OursStale };
    }

    std::wstring DeriveHandoverSuccessorTitle(std::wstring_view originTitle, std::wstring_view findRegex, std::wstring_view replacement)
    {
        if (findRegex.empty())
        {
            return {}; // rewrite not configured — the caller's default "(handover)" naming applies
        }
        bool applied = false;
        std::wstring out = RegexReplace(originTitle, findRegex, replacement, /*caseInsensitive*/ false, &applied);
        if (!applied)
        {
            return {}; // invalid pattern, or it matched nowhere in THIS title — default naming
        }
        // A title is never blank (Rule #11): trim, refuse whitespace-only, and apply the same
        // degenerate cap DeriveSessionTitle uses (252 + "..." == 255 — a safety net, not a look).
        size_t b = 0;
        size_t e = out.size();
        while (b < e && (out[b] == L' ' || out[b] == L'\t' || out[b] == L'\r' || out[b] == L'\n'))
        {
            ++b;
        }
        while (e > b && (out[e - 1] == L' ' || out[e - 1] == L'\t' || out[e - 1] == L'\r' || out[e - 1] == L'\n'))
        {
            --e;
        }
        out = out.substr(b, e - b);
        if (out.empty())
        {
            return {}; // the rewrite deleted everything — default naming beats a blank title
        }
        if (out.size() > 255)
        {
            out = out.substr(0, 252) + L"...";
        }
        return out;
    }

    HandoverArgsHints ParseHandoverArgsHints(std::wstring_view args, std::wstring_view launchModelsSpec)
    {
        HandoverArgsHints hints;
        const auto models = ParseLaunchModels(launchModelsSpec);
        // The characters-only fold both sides of the comparison go through: lowercase [a-z0-9],
        // everything else dropped — "Fable 5" == "fable5", "claude-fable-5" == "claudefable5",
        // "[fable]" == "fable". Caseless + separator-blind by construction.
        const auto fold = [](std::wstring_view s) {
            std::wstring out;
            out.reserve(s.size());
            for (wchar_t c : s)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    out.push_back(static_cast<wchar_t>(c - L'A' + L'a'));
                }
                else if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9'))
                {
                    out.push_back(c);
                }
            }
            return out;
        };
        // First matching entry in LIST ORDER wins (the user's own ordering is the tie-break —
        // same rule the launch-model submenus render by). Returns the model ID to launch with.
        // An EMPTY launchModels list simply never matches — the TITLE slot must still parse
        // (with no models configured, every leading bracket is a title).
        // A PRESET entry ("Name | @<id>", appended by LaunchMenuSpecFrom — HARNESSES.md §8.2) is
        // stricter, because picking one moves the successor to ANOTHER provider, account and bill:
        // only the BRACKETED form (`bracketed`) can pick it, and only when the hint is a PREFIX of
        // the preset's folded NAME ("[mimo]", "[mimo flash]", "[kimi]", "[glm 5.3]"). Under the
        // substring rule every "... · OpenRouter" name matched a bare "open the PR", "out of memory"
        // or "pro tips", and a "[router]" title bracket was taken as a pick. A preset's id side is
        // not consulted: a user preset's id ("p-1a2b3c4d") is internal and would match stray short
        // brackets like "[p1]".
        //   hint      - the folded hint (a bracket body, or the bare leading words).
        //   bracketed - true for the "[hint]" form; false for the bare form, which never picks a preset.
        const auto matchHint = [&](const std::wstring& hint, bool bracketed) -> const std::wstring* {
            if (hint.empty())
            {
                return nullptr;
            }
            for (const auto& [display, id] : models)
            {
                if (IsPresetToken(id))
                {
                    if (bracketed && fold(display).rfind(hint, 0) == 0)
                    {
                        return &id;
                    }
                    continue;
                }
                if (fold(display).find(hint) != std::wstring::npos || fold(id).find(hint) != std::wstring::npos)
                {
                    return &id;
                }
            }
            return nullptr;
        };
        // A bracket body -> the explicit successor TITLE: VERBATIM (any characters — the title is
        // the user's to spell, "[my asd \n !!_ title]" keeps its literal backslash-n), edge-trimmed,
        // "" when blank (no usable title — Rule #11's never-empty invariant), degenerate-capped at
        // 255 (252 + "...") like every other title path (DeriveHandoverSuccessorTitle).
        const auto titleFromBody = [](std::wstring_view body) -> std::wstring {
            size_t b = 0;
            size_t e = body.size();
            while (b < e && (body[b] == L' ' || body[b] == L'\t' || body[b] == L'\r' || body[b] == L'\n'))
            {
                ++b;
            }
            while (e > b && (body[e - 1] == L' ' || body[e - 1] == L'\t' || body[e - 1] == L'\r' || body[e - 1] == L'\n'))
            {
                --e;
            }
            std::wstring t{ body.substr(b, e - b) };
            if (t.size() > 255)
            {
                t = t.substr(0, 252) + L"...";
            }
            return t;
        };
        // Only the FIRST LINE's leading portion is a hint position — a model word (or a bracket)
        // deep inside a multi-line briefing context must never hijack the successor. (substr
        // clamps an npos count natively — no-newline args read whole; std::min is a windows.h
        // macro hazard in this TU.)
        std::wstring_view line = args.substr(0, args.find(L'\n'));
        size_t pos = 0;
        while (pos < line.size() && (line[pos] == L' ' || line[pos] == L'\t' || line[pos] == L'\r'))
        {
            ++pos;
        }
        line.remove_prefix(pos);
        if (line.empty())
        {
            return hints;
        }
        // The optional SECOND slot: a bracketed title right after a recognized model hint —
        // "[fable] [my title] do x", "fable 5 [my title] fix x". Only the VERY NEXT token is
        // consulted (skip whitespace, require '['); absent/unterminated -> no title, the text is
        // just context ("[x]" deeper in the sentence never becomes a title).
        const auto titleBracketAfter = [&](size_t from) -> std::wstring {
            size_t p = from;
            while (p < line.size() && (line[p] == L' ' || line[p] == L'\t' || line[p] == L'\r'))
            {
                ++p;
            }
            if (p >= line.size() || line[p] != L'[')
            {
                return {};
            }
            const size_t close = line.find(L']', p + 1);
            if (close == std::wstring_view::npos)
            {
                return {};
            }
            return titleFromBody(line.substr(p + 1, close - p - 1));
        };
        if (line.front() == L'[')
        {
            const size_t close = line.find(L']', 1);
            if (close == std::wstring_view::npos)
            {
                return hints; // unterminated — plain context, no hints, never an error
            }
            // The explicit bracketed MODEL form: the bracket body is the hint, whole. An absurdly
            // long body (nobody types a 64+-char model hint — no folded entry could contain it) is
            // never even tried as a model; like a no-match it falls THROUGH to the title slot.
            if (close <= 65)
            {
                if (const auto* id = matchHint(fold(line.substr(1, close - 1)), /*bracketed*/ true))
                {
                    hints.modelId = *id;
                    hints.title = titleBracketAfter(close + 1);
                    return hints;
                }
            }
            // The first bracket matched NO model -> it IS the explicit successor title (the
            // fallback semantics: "/handover-standby [my title] …" titles without picking).
            hints.title = titleFromBody(line.substr(1, close - 1));
            return hints;
        }
        // The bare MODEL form: the FIRST word must hit on its own (folded >= 3 chars, so a stray
        // short word can never accidentally pick a model), then greedily extend a word at a time
        // (up to 4) while the longer fold still matches — longest match wins, so "fable 5 fix x"
        // resolves "fable5" and stops at "fable5fix". bestEnd tracks where the MATCHED words end
        // (NOT the probe word that broke the extension) — the title slot starts there, so
        // "fable 5 [my title] fix x" finds its bracket right after the "5".
        std::wstring concat;
        std::wstring best;
        size_t bestEnd = 0;
        size_t at = 0;
        for (int words = 1; words <= 4; ++words)
        {
            while (at < line.size() && (line[at] == L' ' || line[at] == L'\t' || line[at] == L'\r'))
            {
                ++at;
            }
            if (at >= line.size())
            {
                break;
            }
            const size_t wordEnd = line.find_first_of(L" \t\r", at); // npos == the last word (substr clamps)
            concat += fold(line.substr(at, wordEnd - at));
            at = wordEnd == std::wstring_view::npos ? line.size() : wordEnd;
            if (words == 1 && concat.size() < 3)
            {
                return hints; // too short to be a deliberate bare hint ("a", "do", "5")
            }
            if (const auto* id = matchHint(concat, /*bracketed*/ false))
            {
                best = *id;
                bestEnd = at;
            }
            else if (words == 1)
            {
                return hints; // the FIRST word must match — no scanning deeper into the sentence
            }
            else
            {
                break; // the extension stopped matching — keep the longest hit
            }
        }
        if (!best.empty())
        {
            hints.modelId = best;
            hints.title = titleBracketAfter(bestEnd);
        }
        return hints;
    }

    std::wstring PickModelFromArgsHint(std::wstring_view args, std::wstring_view launchModelsSpec)
    {
        // The model-only view — ONE parser (ParseHandoverArgsHints), so the two can never drift.
        return ParseHandoverArgsHints(args, launchModelsSpec).modelId;
    }

    std::wstring ReadHandoverDocumentPrompt(const std::wstring& mdPath)
    try
    {
        // The successor's first user message IS the handover document (COMMANDS.md §5 — "inject
        // the content AS IF it is the user message"), IN FULL — never truncated: the caller picks
        // commandline vs paste-injection by PsEscapedCost. The 4 MiB cap is a sanity ceiling only
        // (nothing that size is a handover briefing); a beyond-cap file returns "" -> the pointer
        // fallback, never a silent partial. Read cap+1 so "hit the cap" is detectable.
        constexpr size_t kReadCapBytes = 4 * 1024 * 1024;
        std::string bytes;
        {
            std::ifstream f(std::filesystem::path{ mdPath }, std::ios::binary);
            if (!f)
            {
                return {}; // unreadable — the caller falls back to the pointer-style prompt
            }
            bytes.resize(kReadCapBytes + 1);
            f.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            bytes.resize(static_cast<size_t>(f.gcount()));
        }
        if (bytes.empty())
        {
            return {};
        }
        if (bytes.size() > kReadCapBytes)
        {
            AppendStateLog(L"hooks.log", L"[handover] document exceeds the 4 MiB sanity cap - pointer fallback (never a silent partial): " + mdPath + L"\n");
            return {};
        }
        // UTF-8 BOM strip (the Write tool never emits one, but a user-edited md may carry it).
        if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
            static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF)
        {
            bytes.erase(0, 3);
        }
        const int need = ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        if (need <= 0)
        {
            return {};
        }
        std::wstring wide(static_cast<size_t>(need), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), need);
        // Normalize for a single PS argv + a clean transcript: CRLF -> LF (drop \r), and drop the
        // remaining C0 control chars except \n and \t — never legitimate markdown, and stray
        // controls in an argv gunk the PS string and the recorded user message.
        std::wstring norm;
        norm.reserve(wide.size());
        for (const wchar_t c : wide)
        {
            if (c == L'\r' || (c < 0x20 && c != L'\n' && c != L'\t'))
            {
                continue;
            }
            norm.push_back(c);
        }
        size_t b = 0;
        size_t e = norm.size();
        while (b < e && (norm[b] == L' ' || norm[b] == L'\t' || norm[b] == L'\n'))
        {
            ++b;
        }
        while (e > b && (norm[e - 1] == L' ' || norm[e - 1] == L'\t' || norm[e - 1] == L'\n'))
        {
            --e;
        }
        norm = norm.substr(b, e - b);
        if (norm.empty())
        {
            return {}; // whitespace-only document — pointer fallback beats an empty first message
        }
        return norm; // FULL content — the caller tiers the delivery channel (never truncates)
    }
    catch (...)
    {
        LogSwallowedException(L"ReadHandoverDocumentPrompt");
        return {}; // the caller falls back to the pointer-style prompt
    }

    namespace
    {
        /// <summary>The words every generated `claude` shim carries in its first lines: how ResolveRealClaude tells a shim from a
        /// real claude. Shims already on disk carry them too, so they never change.</summary>
        constexpr std::wstring_view kClaudeShimMark = L"Agentmaster managed-claude shim";

        /// <summary>The shims' permission switch, inside the shim folder: while the file exists they pass
        /// --dangerously-skip-permissions. Absent means "ask", so a file that could not be written fails to the safe side.</summary>
        constexpr std::wstring_view kClaudeShimSkipFile = L"\\skip-permissions.on";

        /// <summary>Whether a text holds only printable ASCII, the characters every code page reads the same way.</summary>
        /// <param name="text">The text.</param>
        /// <returns>True for an empty text too.</returns>
        bool IsPlainAscii(std::wstring_view text) noexcept
        {
            return std::all_of(text.begin(), text.end(), [](wchar_t c) { return c >= L' ' && c <= L'~'; });
        }

        /// <summary>
        /// Whether a `claude` found on PATH is one of the shims Agentmaster writes: this install's, or another one's.
        /// </summary>
        /// <remarks>
        /// A shim taken for the real claude calls itself without end. This process inherits a PATH with a shim on it whenever it
        /// is started from inside a tab, its own restart included.
        /// </remarks>
        /// <param name="path">The file found.</param>
        /// <returns>True for a shim; false for anything else, and for a file that cannot be read.</returns>
        bool IsAgentmasterClaudeShim(const std::wstring& path)
        {
            constexpr size_t kExtension = 4;
            if (path.size() <= kExtension || ::CompareStringOrdinal(path.c_str() + path.size() - kExtension, static_cast<int>(kExtension), L".cmd", static_cast<int>(kExtension), TRUE) != CSTR_EQUAL)
            {
                return false; // claude.exe is 200 MB and never ours
            }
            try
            {
                std::ifstream in{ std::filesystem::path{ path }, std::ios::binary };
                char head[512]{};
                in.read(head, static_cast<std::streamsize>(sizeof(head)));
                return std::string_view{ head, static_cast<size_t>(in.gcount()) }.find(Utf16ToUtf8(kClaudeShimMark)) != std::string_view::npos;
            }
            catch (...)
            {
                LogSwallowedException(L"IsAgentmasterClaudeShim"); // recovery: taken for a real claude, as before this check
                return false;
            }
        }
    }

    std::wstring ResolveRealClaude()
    {
        const std::wstring path = GetEnvW(L"PATH");
        if (path.empty())
        {
            return {};
        }
        // Try the common Windows launcher extensions, in the order the shim can invoke them
        // most cleanly (.exe runs directly; .cmd/.bat need `call`).
        static const wchar_t* const exts[] = { L".exe", L".cmd", L".bat" };
        size_t start = 0;
        while (start <= path.size())
        {
            size_t sc = path.find(L';', start);
            if (sc == std::wstring::npos)
            {
                sc = path.size();
            }
            std::wstring dir = path.substr(start, sc - start);
            start = sc + 1;
            // Trim surrounding quotes / whitespace, skip empties.
            while (!dir.empty() && (dir.front() == L'"' || dir.front() == L' '))
            {
                dir.erase(dir.begin());
            }
            while (!dir.empty() && (dir.back() == L'"' || dir.back() == L' '))
            {
                dir.pop_back();
            }
            if (dir.empty())
            {
                continue;
            }
            if (dir.back() != L'\\' && dir.back() != L'/')
            {
                dir.push_back(L'\\');
            }
            for (const auto* e : exts)
            {
                const std::wstring cand = dir + L"claude" + e;
                const DWORD attr = ::GetFileAttributesW(cand.c_str());
                if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0 && !IsAgentmasterClaudeShim(cand))
                {
                    return cand;
                }
            }
        }
        return {};
    }

    std::wstring ResolveCodexLauncher()
    {
        // Codex analog of ResolveRealClaude — but NOT native-exe-only: the Fleet Observer finds
        // codex.exe as a DESCENDANT of the tab shell (FindDescendantByImage), so a .cmd/.bat that
        // re-execs the native binary is fine. Walk PATH for codex.exe / codex.cmd / codex.bat
        // (per-dir, .exe preferred), then fall back to the native installer's ~/.local/bin\codex.exe.
        // Full path so BuildCodexCommandline can launch it by path (ConPTY's CreateProcessW appends
        // only ".exe" and ignores PATHEXT, so a bare `codex` would miss an npm codex.cmd -> 0x80070002).
        const std::wstring path = GetEnvW(L"PATH");
        static const wchar_t* const exts[] = { L".exe", L".cmd", L".bat" };
        size_t start = 0;
        while (start <= path.size())
        {
            size_t sc = path.find(L';', start);
            if (sc == std::wstring::npos)
            {
                sc = path.size();
            }
            std::wstring dir = path.substr(start, sc - start);
            start = sc + 1;
            // Trim surrounding quotes / whitespace, skip empties.
            while (!dir.empty() && (dir.front() == L'"' || dir.front() == L' '))
            {
                dir.erase(dir.begin());
            }
            while (!dir.empty() && (dir.back() == L'"' || dir.back() == L' '))
            {
                dir.pop_back();
            }
            if (dir.empty())
            {
                continue;
            }
            if (dir.back() != L'\\' && dir.back() != L'/')
            {
                dir.push_back(L'\\');
            }
            for (const auto* e : exts)
            {
                const std::wstring cand = dir + L"codex" + e;
                const DWORD attr = ::GetFileAttributesW(cand.c_str());
                if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0)
                {
                    return cand;
                }
            }
        }
        // The native installer's default location (~/.local/bin\codex.exe).
        std::wstring home = GetEnvW(L"USERPROFILE");
        if (!home.empty())
        {
            if (home.back() != L'\\' && home.back() != L'/')
            {
                home.push_back(L'\\');
            }
            const std::wstring cand = home + L".local\\bin\\codex.exe";
            const DWORD attr = ::GetFileAttributesW(cand.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0)
            {
                return cand;
            }
        }
        return {};
    }

    bool ClaudeVersionSupportsExecFormHooks(const ClaudeFileVersion& v) noexcept
    {
        // Exec-form hooks (`args`) shipped in Claude Code 2.1.139. Compare major, then minor, then build;
        // the fourth PE component carries no Claude Code meaning.
        constexpr uint32_t kMajor = 2;
        constexpr uint32_t kMinor = 1;
        constexpr uint32_t kBuild = 139;
        if (v.major != kMajor)
        {
            return v.major > kMajor;
        }
        if (v.minor != kMinor)
        {
            return v.minor > kMinor;
        }
        return v.build >= kBuild;
    }

    std::optional<ClaudeFileVersion> ReadClaudeFileVersion(std::wstring_view exePath)
    {
        if (exePath.empty())
        {
            return std::nullopt;
        }
        try
        {
            const std::wstring path{ exePath };
            DWORD handle = 0;
            const DWORD size = ::GetFileVersionInfoSizeW(path.c_str(), &handle);
            if (size == 0)
            {
                return std::nullopt; // missing file, or no VERSIONINFO resource (a shim / custom build)
            }
            std::vector<unsigned char> data(size);
            if (!::GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
            {
                return std::nullopt;
            }
            VS_FIXEDFILEINFO* fixed = nullptr;
            UINT fixedLen = 0;
            if (!::VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&fixed), &fixedLen) || fixed == nullptr ||
                fixedLen < sizeof(VS_FIXEDFILEINFO) || fixed->dwSignature != 0xFEEF04BD)
            {
                return std::nullopt; // no root block, or a malformed one (the signature guards a garbage read)
            }
            ClaudeFileVersion v;
            v.major = HIWORD(fixed->dwFileVersionMS);
            v.minor = LOWORD(fixed->dwFileVersionMS);
            v.build = HIWORD(fixed->dwFileVersionLS);
            v.revision = LOWORD(fixed->dwFileVersionLS);
            return v;
        }
        catch (...)
        {
            // Only the version buffer allocation can throw (a corrupt size near 4 GB). An unreadable
            // version keeps the classic shell-form hooks, which every Claude Code version runs.
            LogSwallowedException(L"ReadClaudeFileVersion");
            return std::nullopt;
        }
    }

    std::wstring ResolveHookHostExe()
    {
        // Windows PowerShell 5.1 first: always present on Windows 10/11, and the forwarder's quickest,
        // steadiest start (measured on this fleet: ~0.21-0.40 s vs pwsh 7's ~0.29-0.69 s). The forwarder
        // is written for 5.1 anyway (its BOM + ASCII body exist for 5.1's parser).
        wchar_t sys[MAX_PATH];
        const UINT n = ::GetSystemDirectoryW(sys, MAX_PATH);
        if (n > 0 && n < MAX_PATH)
        {
            std::wstring cand{ sys, n };
            if (cand.back() != L'\\' && cand.back() != L'/')
            {
                cand.push_back(L'\\');
            }
            cand += L"WindowsPowerShell\\v1.0\\powershell.exe";
            const DWORD attr = ::GetFileAttributesW(cand.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0)
            {
                return cand;
            }
        }
        // A trimmed Windows without 5.1 (rare): take whatever PowerShell the session host uses — pwsh.exe
        // in any of its places.
        return FindPowerShell7({}).exe;
    }

    std::wstring SelectHookExecHost(std::wstring_view claudeExePath)
    {
        if (claudeExePath.empty())
        {
            return {}; // no launcher known here (claude not detected / an init-time write): classic shell form
        }
        // The version read maps a ~240 MB image, and this runs on EVERY spawn, so cache the verdict per
        // (path, size, last-write time). The native installer REPLACES claude.exe in place when it updates
        // (2.1.280 -> 2.1.282 happened mid-session on this fleet), and the new write time re-reads it.
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        const std::wstring path{ claudeExePath };
        if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
        {
            return {}; // the launcher vanished — the spawn will surface that; hooks stay on shell form
        }
        const uint64_t size = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        const uint64_t write = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime;

        struct Cache
        {
            std::wstring path;
            uint64_t size{};
            uint64_t write{};
            std::wstring host; // the decided exec host ("" == shell form)
            bool valid{ false };
        };
        static std::mutex s_mtx;
        static Cache s_cache;
        std::lock_guard lk{ s_mtx };
        if (s_cache.valid && s_cache.size == size && s_cache.write == write &&
            ::CompareStringOrdinal(s_cache.path.c_str(), -1, path.c_str(), -1, TRUE) == CSTR_EQUAL) // filesystem-aware (Rule #8): case-variant spellings are one file
        {
            return s_cache.host;
        }
        const auto version = ReadClaudeFileVersion(path);
        std::wstring host;
        if (version && ClaudeVersionSupportsExecFormHooks(*version))
        {
            host = ResolveHookHostExe();
        }
        s_cache = Cache{ path, size, write, host, true };
        // One line per decision change (engine init + each claude update), so hooks.log says which form the
        // next sessions snapshot — the first thing to check when hooks look slow again.
        const std::wstring ver = version ? (std::to_wstring(version->major) + L"." + std::to_wstring(version->minor) + L"." + std::to_wstring(version->build)) : std::wstring{ L"unknown" };
        AppendStateLog(L"hooks.log", L"[hooks] claude " + ver + L" -> " + (host.empty() ? std::wstring{ L"SHELL-form hooks (runs through claude's shell: Git Bash + BASH_ENV on Windows)" } : (L"EXEC-form hooks via " + host)) + L"\n");
        return host;
    }

    std::wstring WrapPwshScriptInConsoleGuard(std::wstring_view runScript)
    {
        // BEFORE the agent: save the console's input and output modes through PowerShell's own console
        // helper. Microsoft.PowerShell.ConsoleControl is internal, but PowerShell 7.x and Windows
        // PowerShell 5.1 both carry GetConioDeviceHandle (CONIN$), GetActiveScreenBufferHandle (CONOUT$),
        // GetMode and SetMode with the same signatures (checked 2026-10-21 on 7.5.8 and 5.1.26100), so
        // reflection reaches them with no Add-Type compile and no measurable startup cost. The methods are
        // called directly, never through a helper scriptblock: a value that passes through $args arrives
        // wrapped in a PSObject, and MethodBase.Invoke refuses it ("cannot be converted to type
        // SafeFileHandle" — measured). Any failure (a renamed internal, Constrained Language Mode) leaves
        // $m empty: the restore is skipped and the VT reset below still runs. Everything lives in the &{}
        // scope, so none of these names stays behind in the -NoExit session.
        static constexpr std::wstring_view kPrefix =
            L"&{$m=$null;try{"
            L"$c=[Microsoft.PowerShell.ConsoleShell].Assembly.GetType('Microsoft.PowerShell.ConsoleControl');"
            L"$f=[Reflection.BindingFlags]'NonPublic,Static';"
            L"$g=$c.GetMethod('GetMode',$f);$s=$c.GetMethod('SetMode',$f);"
            L"$h=$c.GetMethod('GetConioDeviceHandle',$f).Invoke($null,$null),$c.GetMethod('GetActiveScreenBufferHandle',$f).Invoke($null,$null);"
            L"$m=$g.Invoke($null,@($h[0])),$g.Invoke($null,@($h[1]))"
            L"}catch{$m=$null};try{";
        // AFTER the agent, however it ended (finally: a clean exit, a crash, a kill, a Ctrl+C):
        //  1. The VT reset, written FIRST, while the agent's VT-processing output mode is still in place
        //     (Windows PowerShell's own mode may lack it, which would print the sequences as text).
        //     ConPTY interprets each sequence for its own state AND passes it through to Agentmaster's
        //     terminal, so both ends drop the agent's modes:
        //       CSI < 99 u  pop every kitty keyboard flag (the stacks hold at most 8) on the alternate
        //                   screen, then ?1049l leaves it, then pop again on the main screen (a push made
        //                   before the agent entered the alternate screen lives on the main stack);
        //       DECRST      mouse tracking 1000/1002/1003, encodings 1005/1006/1015/1016, focus reports
        //                   1004, alternate scroll 1007, bracketed paste 2004, synchronized output 2026,
        //                   theme-change reports 2031 (claude 2.1.291 turns 1000/1002/1003/1004/1006/2004/
        //                   2031 on — read off its output in a private ConPTY; this terminal ignores 2031
        //                   today, so that one only guards a future upstream merge). ConPTY answers a
        //                   reset of 1004 by re-requesting focus reports for itself, as it must; it no
        //                   longer forwards them to the shell;
        //       DECSTR      cursor shown, SGR, margins (without homing the cursor), autowrap, keypad and
        //                   cursor-key modes, character sets;
        //       OSC 8 / 9;4 close a dangling hyperlink, clear the tab's taskbar-progress state.
        //     Every one of them is a no-op after a clean exit (the agent already undid its modes), so the
        //     reset runs unconditionally: nothing tells a crash from a clean exit reliably.
        //  2. The saved console modes, restored. A killed agent leaves the input mode raw (VT input on;
        //     processed, line and echo input off — 0x208 measured): PSReadLine then decodes every mouse
        //     report and focus event as typed text (`[555;54;31M`: Alt+3 read as a repeat count, the
        //     2026-10-21 report), and every program started from that prompt inherits the raw mode.
        //  3. A one-line note when the agent exited non-zero, naming the way back (the tab menu's
        //     Restart session resumes the same conversation). A clean exit (0) prints nothing.
        static constexpr std::wstring_view kSuffix =
            L"}finally{$e=[char]27;"
            L"try{[Console]::Write(\"$e[<99u$e[?1049l$e[<99u$e[?1000;1002;1003;1004;1005;1006;1007;1015;1016;2004;2026;2031l$e[!p$e]8;;$e\\$e]9;4;0$e\\\")}catch{};"
            L"if($m){try{$s.Invoke($null,@($h[0],$m[0]));$s.Invoke($null,@($h[1],$m[1]))}catch{}};"
            L"if($LASTEXITCODE){[Console]::WriteLine(\"[Agentmaster] The agent exited with code $LASTEXITCODE. To start it again, right-click this tab and choose Restart session.\")}"
            L"}}";
        std::wstring out;
        out.reserve(kPrefix.size() + runScript.size() + kSuffix.size());
        out.append(kPrefix).append(runScript).append(kSuffix);
        return out;
    }

    std::wstring BuildPwshHostedCommandline(std::wstring_view pwshLauncher, std::wstring_view innerCommandline, std::wstring_view authTokenEnv, const ConversationHoldGate* hold)
    {
        // The pwsh script: invoke the inner command line via the call operator (&) so a QUOTED exe
        // path is EXECUTED (a bare quoted string would just be echoed). The inner keeps its own double
        // quotes — they are literal inside the -EncodedCommand payload (no nested-shell parsing).
        std::wstring script = L"& " + std::wstring{ innerCommandline };
        // PRESETS: a provider key arrives in a carrier variable and lives in ANTHROPIC_AUTH_TOKEN only for
        // the claude call. The carrier is removed before claude starts, the token after it exits (finally:
        // also on Ctrl+C), so the `PS <cwd>>` prompt -NoExit leaves in the tab holds no key — a plain
        // `claude` typed there must reach the user's own login, not Anthropic with an OpenRouter key.
        // The variable NAME is spliced into the script, so only [A-Za-z0-9_] is accepted (it is always our
        // own constant; anything else is a bug, and refusing it keeps the script injection-free).
        const bool safeName = !authTokenEnv.empty() &&
                              std::all_of(authTokenEnv.begin(), authTokenEnv.end(), [](wchar_t c) {
                                  return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'_';
                              });
        if (safeName)
        {
            const std::wstring name{ authTokenEnv };
            script = L"$env:ANTHROPIC_AUTH_TOKEN = $env:" + name + L"; Remove-Item Env:" + name +
                     L" -ErrorAction Ignore; try { " + script + L" } finally { Remove-Item Env:ANTHROPIC_AUTH_TOKEN -ErrorAction Ignore }";
        }
        // Agentmaster (the CONVERSATION HOLD, OBSERVER.md §22): a resume's gate goes FIRST — before the key carrier, so no key is
        // moved into the environment while the tab waits, and inside the console guard (below), so a tab closed mid-wait still gets
        // the guard's reset. A gate that cannot be built (an id not in claude's form, an empty path) is left out: the launch runs
        // exactly as it did before the hold existed.
        if (hold)
        {
            const std::wstring gate = BuildConversationHoldGateScript(*hold);
            if (!gate.empty())
            {
                script = gate + L"\n" + script;
            }
        }
        // The console guard goes around everything (the key carrier included): an agent that dies without
        // undoing its fullscreen modes must not leave the -NoExit prompt reading mouse reports as text
        // (the 2026-10-21 report: a killed claude's tab spammed `[555;54;31M` on every mouse move).
        script = WrapPwshScriptInConsoleGuard(script);
        // -EncodedCommand wants base64 of the command's UTF-16LE bytes. On Windows wchar_t IS UTF-16LE,
        // so the wstring's raw bytes are exactly that (no BOM).
        const std::string b64 = Base64Encode(reinterpret_cast<const unsigned char*>(script.data()), script.size() * sizeof(wchar_t));
        const std::wstring b64w(b64.begin(), b64.end()); // base64 is pure ASCII -> widen verbatim
        const std::wstring pwsh = pwshLauncher.empty() ? std::wstring{ L"pwsh.exe" } : std::wstring{ pwshLauncher };
        // -NoExit keeps the host alive (drops to an interactive prompt at the ConPTY cwd) AFTER the
        // inner agent exits; -NoLogo suppresses the startup banner so claude/codex paints immediately.
        return L"\"" + pwsh + L"\" -NoLogo -NoExit -EncodedCommand " + b64w;
    }

    namespace
    {
        // Agentmaster (the CONVERSATION HOLD, OBSERVER.md §22): the gate's PowerShell, with four placeholders
        // (@@ID@@ @@GO@@ @@HELD@@ @@LOG@@) that BuildConversationHoldGateScript replaces by PsSingleQuote'd values. One raw literal,
        // so the script reads as PowerShell here and the tests (and tools\conversation-hold-probe) run exactly this text. Each line
        // is one statement group; no indentation (every character costs ~2.7 on the command line once base64'd).
        //   line 1  — the inputs.
        //   line 2  — claude's presence directory: <CLAUDE_CONFIG_DIR | ~\.claude>\sessions, the folder claude itself writes.
        //   amLog   — one "[HH:mm:ss.fff] [conv-hold] <id8> ..." line appended to hooks.log, opened with ReadWrite sharing so the
        //             app's own writer is never refused; any failure only loses the line.
        //   amHolder — FindLiveClaudeOnConversation's reading in PowerShell: an interactive row of this conversation (kind empty or
        //             "interactive", no parkedJobId, no spare) whose pid is a live process named claude started at the row's
        //             procStart (to the millisecond; a creation time this process may not read — an elevated claude from a normal
        //             tab, Windows PowerShell's stricter handle — counts as a match, the cautious side). Returns {pid, at, cwd}.
        //   then    — the 3-second grace (a Restart's old claude is leaving), the notice, the HELD file, the wait (Enter or a GO file
        //             naming this PowerShell's $PID, read every quarter second; the holder's end, looked for every second; any other
        //             key is read and dropped), the HELD file deleted in a finally, one line saying why it goes on. The outer
        //             try/catch lets the launch go on whatever fails in here. tools\conversation-hold-probe runs this text for real
        //             (both PowerShells, a stand-in claude, scratch folders only).
        constexpr std::wstring_view kConversationHoldGateTemplate = LR"AMHOLD(&{try{
$q=@@ID@@;$go=@@GO@@;$hf=@@HELD@@;$lg=@@LOG@@
$sd=Join-Path $(if($env:CLAUDE_CONFIG_DIR){$env:CLAUDE_CONFIG_DIR}else{Join-Path $HOME '.claude'}) 'sessions'
function amLog($m){try{$b=[Text.Encoding]::UTF8.GetBytes('['+(Get-Date).ToString('HH:mm:ss.fff')+'] [conv-hold] '+$q.Substring(0,8)+' '+$m+"`n");$o=[IO.File]::Open($lg,'Append','Write','ReadWrite');try{$o.Write($b,0,$b.Length)}finally{$o.Dispose()}}catch{}}
function amHolder{if(-not [IO.Directory]::Exists($sd)){return $null};foreach($f in [IO.Directory]::GetFiles($sd,'*.json')){$r=$null;try{$r=[IO.File]::ReadAllText($f)|ConvertFrom-Json}catch{};if(-not $r -or "$($r.sessionId)" -ne $q -or ($r.kind -and $r.kind -ne 'interactive') -or $r.parkedJobId -or $r.spare){continue};$p=Get-Process -Id ([int]$r.pid) -ErrorAction Ignore;if(-not $p -or $p.ProcessName -ne 'claude'){continue};$t=$null;try{$t=$p.StartTime}catch{};if($t -and $r.procStart){try{if([math]::Abs([math]::Floor($t.ToFileTimeUtc()/10000)-[math]::Floor(([int64]"$($r.procStart)")/10000)) -gt 1){continue}}catch{}};$w=if($t){$t.ToString('HH:mm:ss')}elseif($r.startedAt){[DateTimeOffset]::FromUnixTimeMilliseconds([int64]$r.startedAt).LocalDateTime.ToString('HH:mm:ss')}else{''};return [pscustomobject]@{pid=[int]$r.pid;at=$w;cwd="$($r.cwd)"}};$null}
$h=amHolder
if($h){$t0=[DateTime]::UtcNow;while($h -and ([DateTime]::UtcNow-$t0).TotalMilliseconds -lt 3000){Start-Sleep -Milliseconds 250;$h=amHolder}}
if($h){
$who='pid '+$h.pid+$(if($h.at){', started '+$h.at})+$(if($h.cwd){', in '+$h.cwd})
Write-Host "[Agentmaster] This conversation is already running in another claude ($who)." -ForegroundColor Yellow
Write-Host '[Agentmaster] Starting it here too would make two agents work in one conversation, so this tab waits.' -ForegroundColor Yellow
Write-Host '[Agentmaster] Press Enter to start it here anyway, or close this tab. It starts by itself when that claude ends.' -ForegroundColor Yellow
try{[void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($hf));[IO.File]::WriteAllText($hf,"gatePid=$PID`nholderPid=$($h.pid)`nholderStart=$($h.at)`nholderCwd=$($h.cwd)`nsinceUnixMs=$([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds())`n")}catch{}
amLog "tab start held: a live claude ($who) runs this conversation; the tab waits for Enter, a Start anyway from Telegram or Teams, or that claude's end"
$why=''
try{while(-not $why){for($i=0;$i -lt 4 -and -not $why;$i++){try{while([Console]::KeyAvailable){if([Console]::ReadKey($true).Key -eq 'Enter'){$why='enter'}}}catch{};try{if(-not $why -and [IO.File]::Exists($go) -and ([IO.File]::ReadAllText($go)).Trim() -eq "$PID"){[IO.File]::Delete($go);$why='remote'}}catch{};if(-not $why){Start-Sleep -Milliseconds 250}};if(-not $why -and -not (amHolder)){$why='ended'}}}finally{try{[IO.File]::Delete($hf)}catch{}}
$say=switch($why){'enter'{'Starting it here anyway.'}'remote'{'Starting it here anyway (asked from Telegram or Teams).'}default{'That claude has ended: starting the conversation here.'}}
Write-Host "[Agentmaster] $say" -ForegroundColor Yellow
amLog "tab start released: $why"
}
}catch{}})AMHOLD";

        // Replace every occurrence of `token` in `text` with `value` (the gate's placeholders appear once each; a loop keeps it
        // right should a later edit use one twice).
        void ReplaceAllInPlace(std::wstring& text, std::wstring_view token, std::wstring_view value)
        {
            for (size_t at = text.find(token); at != std::wstring::npos; at = text.find(token, at + value.size()))
            {
                text.replace(at, token.size(), value);
            }
        }
    }

    std::wstring BuildConversationHoldGateScript(const ConversationHoldGate& gate)
    {
        // Only claude's own id form reaches the script (it is also cut to its first 8 characters there) — and every value is a
        // single-quoted literal, in which PowerShell expands nothing; an empty path would make the gate read or write nowhere.
        if (!IsConversationHoldId(gate.conversationId) || gate.goFilePath.empty() || gate.heldFilePath.empty() || gate.logFilePath.empty())
        {
            return {};
        }
        std::wstring script{ kConversationHoldGateTemplate };
        ReplaceAllInPlace(script, L"@@ID@@", PsSingleQuote(gate.conversationId));
        ReplaceAllInPlace(script, L"@@GO@@", PsSingleQuote(gate.goFilePath));
        ReplaceAllInPlace(script, L"@@HELD@@", PsSingleQuote(gate.heldFilePath));
        ReplaceAllInPlace(script, L"@@LOG@@", PsSingleQuote(gate.logFilePath));
        return script;
    }

    ConversationHoldGate ConversationHoldGateIn(std::wstring_view stateDir, std::wstring_view conversationId)
    {
        ConversationHoldGate gate;
        gate.conversationId = std::wstring{ conversationId };
        gate.heldFilePath = ConversationHoldHeldPathIn(stateDir, conversationId);
        gate.goFilePath = ConversationHoldGoPathIn(stateDir, conversationId);
        std::wstring log{ stateDir };
        if (!log.empty() && log.back() != L'\\' && log.back() != L'/')
        {
            log += L'\\';
        }
        log += L"hooks.log";
        gate.logFilePath = std::move(log);
        return gate;
    }

    std::wstring ResumedConversationOf(const ClaudeSpawnSpec& spec)
    {
        // An attach runs no conversation of its own; a fork starts a NEW one beside its source (which may run on legitimately).
        if (spec.sessionId.empty() || !spec.attachJobId.empty() || spec.commandline.find(L"--fork-session") != std::wstring::npos)
        {
            return {};
        }
        // BuildClaudeCommandline writes the resume as "--resume <id> " (the id unquoted, then the next flag): match the id as a
        // whole word, so a longer token that merely starts with it never counts.
        const std::wstring marker = L"--resume " + spec.sessionId;
        for (size_t at = spec.commandline.find(marker); at != std::wstring::npos; at = spec.commandline.find(marker, at + 1))
        {
            const size_t after = at + marker.size();
            if (after == spec.commandline.size() || spec.commandline[after] == L' ' || spec.commandline[after] == L'"')
            {
                return spec.sessionId;
            }
        }
        return {};
    }

    std::optional<ConversationHoldGate> ConversationHoldGateForSpec(const ClaudeSpawnSpec& spec)
    {
        const std::wstring resumed = ResumedConversationOf(spec);
        if (!IsConversationHoldId(resumed))
        {
            return std::nullopt;
        }
        // The ACTIVE profile (Rule #15): the HELD / GO files and hooks.log of the instance that launches the tab.
        return ConversationHoldGateIn(AgentmasterStateDir(), resumed);
    }

    namespace
    {
        // True iff `path` exists and is a regular file (not a directory).
        bool FileExistsNotDir(const std::wstring& path)
        {
            const DWORD attr = ::GetFileAttributesW(path.c_str());
            return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
        }

        // Case-insensitive ".exe" suffix test (ASCII fold). Pure.
        bool EndsWithExeCI(std::wstring_view s)
        {
            if (s.size() < 4)
            {
                return false;
            }
            std::wstring tail{ s.substr(s.size() - 4) };
            for (auto& c : tail)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            return tail == L".exe";
        }

        // Normalize a PATH dir entry: strip surrounding quotes/spaces, ensure a trailing backslash.
        // Returns "" for an empty/blank entry.
        std::wstring NormalizeDir(std::wstring dir)
        {
            while (!dir.empty() && (dir.front() == L'"' || dir.front() == L' '))
            {
                dir.erase(dir.begin());
            }
            while (!dir.empty() && (dir.back() == L'"' || dir.back() == L' '))
            {
                dir.pop_back();
            }
            if (dir.empty())
            {
                return {};
            }
            if (dir.back() != L'\\' && dir.back() != L'/')
            {
                dir.push_back(L'\\');
            }
            return dir;
        }

        // Follow a npm `claude.cmd`/`.bat` in `launcherDir` (already trailing-slash normalized) to the
        // NATIVE binary it ultimately runs: the per-platform optional dependency (or a vendored copy)
        // under <launcherDir>\node_modules\@anthropic-ai\. Bounded + deterministic (known subpaths, then
        // one glob level under @anthropic-ai) — NOT a deep tree walk. Empty if no claude.exe is there
        // (a pure-Node install). [Agentmaster — "a .cmd is OK iff it points to the exe"]
        std::wstring FollowNpmCmdToExe(const std::wstring& launcherDir)
        {
            const std::wstring base = launcherDir + L"node_modules\\@anthropic-ai\\";
            static const wchar_t* const candidates[] = {
                L"claude-code-win32-x64\\claude.exe",
                L"claude-code-win32-arm64\\claude.exe",
                L"claude-code\\vendor\\claude.exe",
                L"claude-code\\claude.exe",
            };
            for (const auto* c : candidates)
            {
                const std::wstring p = base + c;
                if (FileExistsNotDir(p))
                {
                    return p;
                }
            }
            // One glob level: node_modules\@anthropic-ai\*\claude.exe (covers a renamed platform pkg).
            WIN32_FIND_DATAW fd{};
            HANDLE h = ::FindFirstFileW((base + L"*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE)
            {
                do
                {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    {
                        continue;
                    }
                    const std::wstring name = fd.cFileName;
                    if (name == L"." || name == L"..")
                    {
                        continue;
                    }
                    const std::wstring p = base + name + L"\\claude.exe";
                    if (FileExistsNotDir(p))
                    {
                        ::FindClose(h);
                        return p;
                    }
                } while (::FindNextFileW(h, &fd));
                ::FindClose(h);
            }
            return {};
        }
    }

    std::wstring ResolveClaudeExeIn(std::wstring_view overridePath, const std::vector<std::wstring>& pathDirs, std::wstring_view homeDir)
    {
        // 1. Explicit override — must be an existing .exe (an invalid override is "not detected",
        //    so the Settings UI flags it rather than silently auto-detecting around it).
        if (!overridePath.empty())
        {
            std::wstring p{ overridePath };
            return (EndsWithExeCI(p) && FileExistsNotDir(p)) ? p : std::wstring{};
        }

        // 2. claude.exe directly on PATH (EXACT leaf — never a .cmd/.bat).
        for (const auto& raw : pathDirs)
        {
            const std::wstring dir = NormalizeDir(raw);
            if (!dir.empty() && FileExistsNotDir(dir + L"claude.exe"))
            {
                return dir + L"claude.exe";
            }
        }

        // 3. The native installer's default location (~/.local/bin\claude.exe).
        if (!homeDir.empty())
        {
            std::wstring home{ homeDir };
            if (home.back() != L'\\' && home.back() != L'/')
            {
                home.push_back(L'\\');
            }
            const std::wstring cand = home + L".local\\bin\\claude.exe";
            if (FileExistsNotDir(cand))
            {
                return cand;
            }
        }

        // 4. Follow a claude.cmd / claude.bat on PATH to its npm native binary.
        for (const auto& raw : pathDirs)
        {
            const std::wstring dir = NormalizeDir(raw);
            if (dir.empty())
            {
                continue;
            }
            if (FileExistsNotDir(dir + L"claude.cmd") || FileExistsNotDir(dir + L"claude.bat"))
            {
                if (auto p = FollowNpmCmdToExe(dir); !p.empty())
                {
                    return p;
                }
            }
        }

        return {};
    }

    std::wstring ResolveClaudeExe(std::wstring_view overridePath)
    {
        // Gather PATH dirs + USERPROFILE from the environment, then delegate to the testable core.
        std::vector<std::wstring> dirs;
        const std::wstring path = GetEnvW(L"PATH");
        size_t start = 0;
        while (start <= path.size())
        {
            size_t sc = path.find(L';', start);
            if (sc == std::wstring::npos)
            {
                sc = path.size();
            }
            dirs.push_back(path.substr(start, sc - start));
            start = sc + 1;
        }
        return ResolveClaudeExeIn(overridePath, dirs, GetEnvW(L"USERPROFILE"));
    }

    namespace
    {
        /// <summary>The value Windows starts pwsh.exe by, whichever folder it was installed into (the registry's App Paths).</summary>
        /// <param name="root">HKEY_LOCAL_MACHINE, where Microsoft's installer writes it, or HKEY_CURRENT_USER.</param>
        /// <returns>The full path; "" when there is none.</returns>
        /// <exception cref="std::bad_alloc">If it cannot be allocated.</exception>
        std::wstring RegisteredPwsh(HKEY root)
        {
            wchar_t file[MAX_PATH * 2]{};
            DWORD bytes = sizeof(file);
            return ::RegGetValueW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\pwsh.exe", nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, file, &bytes) == ERROR_SUCCESS ? std::wstring{ file } : std::wstring{};
        }

        /// <summary>The folders Microsoft's installer makes one folder per version in: Program Files\PowerShell, this PC's own first,
        /// then the one for ARM and the one for 32-bit programs.</summary>
        /// <returns>The folders, there or not. The first two are the same one in a 64-bit process.</returns>
        /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
        std::vector<std::wstring> PowerShellVersionFolders()
        {
            std::vector<std::wstring> folders;
            for (const auto* variable : { L"ProgramW6432", L"ProgramFiles", L"ProgramFiles(Arm)", L"ProgramFiles(x86)" })
            {
                if (auto base = GetEnvW(variable); !base.empty())
                {
                    folders.push_back(std::move(base) + L"\\PowerShell");
                }
            }
            return folders;
        }

        /// <summary>Whether Windows Installer is copying this pwsh.exe's files right now, or already taking them away.</summary>
        /// <param name="exe">The full path.</param>
        /// <returns>True when it must not be started yet.</returns>
        /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
        bool InstallerAtWorkOn(const std::wstring& exe)
        {
            // Windows Installer's own mark for a running installation. A program without administrator rights can see it, and it is
            // gone the moment the installation ends (measured). Only looked at, never taken: another installer waits for it.
            const HANDLE running = ::OpenMutexW(SYNCHRONIZE, FALSE, L"Global\\_MSIExecute");
            if (!running && ::GetLastError() != ERROR_ACCESS_DENIED)
            {
                return false; // nearly always
            }
            if (running)
            {
                ::CloseHandle(running);
            }
            // It may install some other program. PowerShell's installer registers pwsh.exe when every file is there, and takes that
            // back before it removes the first one.
            const auto same = [](std::wstring_view a, std::wstring_view b) {
                return a.size() == b.size() && ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
            };
            const auto folders = PowerShellVersionFolders();
            const bool installed = std::any_of(folders.begin(), folders.end(), [&](const std::wstring& folder) {
                return exe.size() > folder.size() && exe[folder.size()] == L'\\' && same(std::wstring_view{ exe }.substr(0, folder.size()), folder);
            });
            return installed && !same(exe, RegisteredPwsh(HKEY_LOCAL_MACHINE));
        }
    }

    PowerShell7Found FindPowerShell7In(std::wstring_view overridePath, const PowerShell7Places& places, const std::function<std::optional<ClaudeFileVersion>(const std::wstring&)>& versionOf)
    {
        // One file: taken when it is there, is a pwsh.exe, is not known to be older than 7, and is installed completely. A file that
        // says no version is taken as well: the Store's alias is one, and the Store keeps it current.
        const auto take = [&versionOf, &places](const std::wstring& exe, std::wstring_view where) {
            PowerShell7Found found;
            const size_t slash = exe.find_last_of(L"\\/");
            const std::wstring_view leaf = std::wstring_view{ exe }.substr(slash == std::wstring::npos ? 0 : slash + 1);
            constexpr std::wstring_view kName = L"pwsh"; // pwsh.exe, and pwsh-preview.exe
            if (leaf.size() <= kName.size() || ::CompareStringOrdinal(leaf.data(), static_cast<int>(kName.size()), kName.data(), static_cast<int>(kName.size()), TRUE) != CSTR_EQUAL ||
                !EndsWithExeCI(exe) || !FileExistsNotDir(exe))
            {
                return found;
            }
            const auto version = versionOf ? versionOf(exe) : ReadClaudeFileVersion(exe);
            if (version && version->major < 7)
            {
                return found; // PowerShell Core 6
            }
            if (places.unfinished && places.unfinished(exe))
            {
                return found;
            }
            found.exe = exe;
            found.version = version;
            found.where = where;
            return found;
        };

        if (!overridePath.empty())
        {
            if (auto found = take(std::wstring{ overridePath }, L"set in Settings"); !found.exe.empty())
            {
                return found;
            }
        }
        for (const auto& raw : places.pathFolders)
        {
            const std::wstring folder = NormalizeDir(raw);
            if (folder.empty())
            {
                continue;
            }
            if (auto found = take(folder + L"pwsh.exe", L"on PATH"); !found.exe.empty())
            {
                return found;
            }
        }
        for (const auto& folder : places.versionFolders)
        {
            PowerShell7Found best;
            bool bestIsPreview = false;
            std::error_code ec;
            for (std::filesystem::directory_iterator it{ std::filesystem::path{ folder }, ec }, end; !ec && it != end; it.increment(ec))
            {
                auto found = take((it->path() / L"pwsh.exe").wstring(), L"in Program Files");
                if (found.exe.empty())
                {
                    continue;
                }
                const bool preview = it->path().filename().wstring().find(L"preview") != std::wstring::npos; // "7-preview"
                const auto rank = [](const PowerShell7Found& f) {
                    const ClaudeFileVersion v = f.version.value_or(ClaudeFileVersion{});
                    return std::make_tuple(v.major, v.minor, v.build);
                };
                if (best.exe.empty() || (bestIsPreview && !preview) || (bestIsPreview == preview && rank(best) < rank(found)))
                {
                    best = std::move(found);
                    bestIsPreview = preview;
                }
            }
            if (!best.exe.empty())
            {
                return best; // this PC's own Program Files comes before the 32-bit one, whatever that holds
            }
        }
        for (const auto& [where, file] : places.files)
        {
            if (auto found = take(file, where); !found.exe.empty())
            {
                return found;
            }
        }
        return {};
    }

    PowerShell7Found FindPowerShell7(std::wstring_view overridePath)
    {
        PowerShell7Places places;
        const std::wstring path = GetEnvW(L"PATH");
        for (size_t start = 0; start <= path.size();)
        {
            const size_t end = (std::min)(path.find(L';', start), path.size());
            places.pathFolders.push_back(path.substr(start, end - start));
            start = end + 1;
        }
        // A folder or file under one of Windows' variables; "" when the variable is not set.
        const auto under = [](const wchar_t* variable, std::wstring_view tail) {
            const std::wstring base = GetEnvW(variable);
            return base.empty() ? std::wstring{} : base + L"\\" + std::wstring{ tail };
        };
        places.versionFolders = PowerShellVersionFolders();
        places.unfinished = InstallerAtWorkOn;
        // An installer that was given a folder of its own still registers the program.
        for (const HKEY root : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER })
        {
            places.files.emplace_back(L"registered with Windows", RegisteredPwsh(root));
        }
        const std::wstring_view store = L"from the Microsoft Store";
        places.files.emplace_back(store, under(L"LOCALAPPDATA", L"Microsoft\\WindowsApps\\Microsoft.PowerShell_8wekyb3d8bbwe\\pwsh.exe"));
        places.files.emplace_back(store, under(L"LOCALAPPDATA", L"Microsoft\\WindowsApps\\pwsh.exe"));
        places.files.emplace_back(L"a .NET tool", under(L"USERPROFILE", L".dotnet\\tools\\pwsh.exe"));
        // scoop: the program itself before its shim, which would stand between the tab and PowerShell.
        places.files.emplace_back(L"from scoop", under(L"USERPROFILE", L"scoop\\apps\\pwsh\\current\\pwsh.exe"));
        places.files.emplace_back(L"from scoop", under(L"USERPROFILE", L"scoop\\shims\\pwsh.exe"));
        places.files.emplace_back(L"from scoop", under(L"ProgramData", L"scoop\\apps\\pwsh\\current\\pwsh.exe"));
        places.files.emplace_back(L"a preview from the Microsoft Store", under(L"LOCALAPPDATA", L"Microsoft\\WindowsApps\\Microsoft.PowerShellPreview_8wekyb3d8bbwe\\pwsh.exe"));
        return FindPowerShell7In(overridePath, places);
    }

    bool PowerShell7Usable(const std::wstring& exe)
    {
        return FileExistsNotDir(exe) && !InstallerAtWorkOn(exe);
    }

    std::wstring NpmClaudeLauncherInPath(const std::vector<std::wstring>& pathDirs, std::wstring_view excludeDir)
    {
        // The legacy npm/Node launcher: claude.cmd (cmd/PowerShell) or claude.bat, in PATH order,
        // returned by FULL PATH so `<launcher> install` runs the REAL npm claude (never our shim, never
        // a PATHEXT surprise). Skip `excludeDir` (OUR prepended shim dir) so the shim's own claude.cmd,
        // which sits first on PATH, is never mistaken for a real npm install. [Agentmaster]
        for (const auto& raw : pathDirs)
        {
            const std::wstring dir = NormalizeDir(raw);
            if (dir.empty())
            {
                continue;
            }
            if (!excludeDir.empty() &&
                ::CompareStringOrdinal(dir.c_str(), static_cast<int>(dir.size()), excludeDir.data(), static_cast<int>(excludeDir.size()), TRUE) == CSTR_EQUAL)
            {
                continue; // our shim dir — not a real npm claude (both are NormalizeDir-shaped)
            }
            if (FileExistsNotDir(dir + L"claude.cmd"))
            {
                return dir + L"claude.cmd";
            }
            if (FileExistsNotDir(dir + L"claude.bat"))
            {
                return dir + L"claude.bat";
            }
        }
        return {};
    }

    std::wstring NpmClaudeLauncherOnPath()
    {
        // Gather PATH dirs from the environment (same split as ResolveClaudeExe) and exclude our own
        // shim dir (<stateDir>\shim, NormalizeDir-shaped so the case-insensitive compare in the core
        // matches), then delegate to the testable core.
        std::vector<std::wstring> dirs;
        const std::wstring path = GetEnvW(L"PATH");
        size_t start = 0;
        while (start <= path.size())
        {
            size_t sc = path.find(L';', start);
            if (sc == std::wstring::npos)
            {
                sc = path.size();
            }
            dirs.push_back(path.substr(start, sc - start));
            start = sc + 1;
        }
        const std::wstring shimDir = NormalizeDir(AgentmasterStateDir() + L"\\shim");
        return NpmClaudeLauncherInPath(dirs, shimDir);
    }

    namespace
    {
        /// <summary>
        /// A path as text of a batch file: a percent sign doubled (cmd reads a single one as a variable's start), and a folder
        /// that is not plain ASCII written through the variable that names it.
        /// </summary>
        /// <remarks>
        /// cmd.exe reads a script in the console's code page, never as UTF-8, so C:\Users\José spelled out in one names a folder
        /// that does not exist. A variable's value never passes through a code page.
        /// </remarks>
        /// <param name="path">The full path.</param>
        /// <param name="folders">The variables that may stand for its first part, with their values, most general first.</param>
        /// <returns>The text to put between double quotes. It is not plain ASCII when no variable covers the foreign part.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring BatchPathText(std::wstring_view path, const std::vector<std::pair<std::wstring, std::wstring>>& folders)
        {
            const auto escaped = [](std::wstring_view text) {
                std::wstring out;
                out.reserve(text.size());
                for (const wchar_t c : text)
                {
                    out.append(c == L'%' ? 2 : 1, c);
                }
                return out;
            };
            if (!IsPlainAscii(path))
            {
                for (const auto& [name, value] : folders)
                {
                    std::wstring_view folder{ value };
                    while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/'))
                    {
                        folder.remove_suffix(1);
                    }
                    // A whole folder only (C:\Users\José must not stand for C:\Users\José2), and what follows must be readable.
                    if (folder.empty() || path.size() <= folder.size() || (path[folder.size()] != L'\\' && path[folder.size()] != L'/') || !IsPlainAscii(path.substr(folder.size())))
                    {
                        continue;
                    }
                    if (::CompareStringOrdinal(path.data(), static_cast<int>(folder.size()), folder.data(), static_cast<int>(folder.size()), TRUE) == CSTR_EQUAL)
                    {
                        return L"%" + name + L"%" + escaped(path.substr(folder.size()));
                    }
                }
            }
            return escaped(path);
        }

        /// <summary>A path as one single-quoted word of a POSIX shell script, with forward slashes: nothing in it is expanded,
        /// so a $ or a backtick in a folder's name stays itself.</summary>
        /// <param name="path">The full path.</param>
        /// <returns>The word, quotes included.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring PosixPathWord(const std::wstring& path)
        {
            std::wstring out{ L"'" };
            for (const wchar_t c : ToForwardSlashes(path))
            {
                if (c == L'\'')
                {
                    out += L"'\\''"; // close, a quoted quote, open again
                }
                else
                {
                    out.push_back(c);
                }
            }
            out.push_back(L'\'');
            return out;
        }
    }

    std::wstring BuildClaudeShimCmd(const ClaudeShimPaths& paths, const std::vector<std::pair<std::wstring, std::wstring>>& folders)
    {
        std::wstring real = BatchPathText(paths.realClaude, folders);
        std::wstring settings = BatchPathText(paths.settings, folders);
        std::wstring skipFile = BatchPathText(paths.skipPermissionsFile, folders);

        std::wstring cmd;
        const auto line = [&cmd](std::wstring_view text) {
            cmd.append(text);
            cmd += L"\r\n"; // cmd finds a goto label reliably only in a CRLF file
        };
        line(L"@echo off");
        line(L"rem " + std::wstring{ kClaudeShimMark } + L": inject hooks --settings, then run real claude.");
        // Off for the whole script: with it on, cmd eats the exclamation marks out of every %* it expands, prompt text included.
        line(L"setlocal DisableDelayedExpansion");
        if (!IsPlainAscii(real) || !IsPlainAscii(settings) || !IsPlainAscii(skipFile))
        {
            // The last resort, for a claude or a profile in a foreign-named folder no variable reaches (D:\Программы): cmd reads
            // these three lines as UTF-8, and the console gets its own code page back before anything runs in it. Two of these
            // running at the same moment in ONE console can take the code page from each other; the variables above avoid that.
            const std::wstring chcp = L"\"%SystemRoot%\\System32\\chcp.com\"";
            line(L"for /f \"tokens=2 delims=:.\" %%c in ('" + chcp + L"') do set \"AMCP=%%c\"");
            line(chcp + L" 65001 >nul");
            line(L"set \"AMREAL=" + real + L"\"");
            line(L"set \"AMSET=" + settings + L"\"");
            line(L"set \"AMSKIP=" + skipFile + L"\"");
            line(L"if defined AMCP " + chcp + L" %AMCP% >nul");
            real = L"%AMREAL%";
            settings = L"%AMSET%";
            skipFile = L"%AMSKIP%";
        }
        // The caller's own --settings wins: wiring a second one would only confuse. The copy of the arguments is made WITHOUT
        // quotes around the whole, and that is the point: set "X=%*" turns every quoted argument's inside out, and a prompt
        // holding a | or an & then ran as a command. The quotes the arguments bring keep their text together.
        line(L"set AMARGS=%*");
        line(L"set \"AMHAS=\"");
        line(L"setlocal EnableDelayedExpansion");
        line(L"if defined AMARGS if not \"!AMARGS:--settings=!\"==\"!AMARGS!\" set \"AMHAS=1\"");
        line(L"endlocal & set \"AMHAS=%AMHAS%\"");
        line(L"if defined AMHAS goto amown");
        line(L"if exist \"" + skipFile + L"\" goto amskip");
        // Each run line: everything is expanded when cmd reads it, so the endlocal in front drops this script's variables and
        // claude starts in the caller's own environment. %* stays last, because an argument with one stray quote would swallow
        // whatever followed it. No `call` for a claude that is a .cmd: control moves there for good, its exit code is the
        // result, and call's second reading would double carets and expand percent signs in the prompt.
        const std::wstring run = L"endlocal & \"" + real + L"\"";
        const std::wstring withHooks = L" --settings \"" + settings + L"\"";
        line(run + withHooks + L" %*");
        line(L"exit /b %ERRORLEVEL%");
        line(L":amskip");
        line(run + L" --dangerously-skip-permissions" + withHooks + L" %*");
        line(L"exit /b %ERRORLEVEL%");
        line(L":amown");
        line(run + L" %*");
        line(L"exit /b %ERRORLEVEL%");
        return cmd;
    }

    std::wstring BuildClaudeShimSh(const ClaudeShimPaths& paths)
    {
        const std::wstring exec = L"exec " + PosixPathWord(paths.realClaude);
        const std::wstring withHooks = L" --settings " + PosixPathWord(paths.settings);
        std::wstring sh;
        sh += L"#!/bin/sh\n";
        sh += L"# " + std::wstring{ kClaudeShimMark } + L": inject hooks --settings, then run real claude.\n";
        sh += L"case \"$*\" in\n";
        sh += L"  *--settings*) " + exec + L" \"$@\" ;;\n";
        sh += L"esac\n";
        sh += L"if [ -e " + PosixPathWord(paths.skipPermissionsFile) + L" ]; then\n";
        sh += L"  " + exec + L" --dangerously-skip-permissions" + withHooks + L" \"$@\"\n";
        sh += L"fi\n";
        sh += exec + withHooks + L" \"$@\"\n";
        return sh;
    }

    bool SetClaudeShimSkipsPermissions(const std::wstring& stateDir, bool skip)
    {
        const std::wstring shimDir = stateDir + L"\\shim";
        const std::wstring file = shimDir + std::wstring{ kClaudeShimSkipFile };
        const auto exists = [](const std::wstring& path) {
            return ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
        };
        if (!exists(shimDir) || exists(file) == skip)
        {
            return true; // no shim here (no claude on PATH at the start; the next start writes the switch with it), or already so
        }
        const bool done = skip ? WriteFileUtf8(file, L"While this file exists, claude typed in an Agentmaster tab starts with --dangerously-skip-permissions.\r\nThe switch is in Agentmaster's Settings, tab Sessions.\r\n") :
                                 ::DeleteFileW(file.c_str()) != FALSE;
        if (!done)
        {
            const DWORD error = ::GetLastError(); // first: building the line may set it again
            AppendStateLog(L"hooks.log", L"[shim] the permission switch could not be turned " + std::wstring{ skip ? L"on" : L"off" } + L" (error " + std::to_wstring(error) + L"): " + file + L"\n");
        }
        return done;
    }

    std::wstring MaterializeClaudeShim(const std::wstring& stateDir, const std::wstring& settingsPath, bool skipPermissions)
    {
        // If claude isn't installed, there is nothing to shim. An older shim on PATH is no claude (ResolveRealClaude skips it).
        const std::wstring real = ResolveRealClaude();
        if (real.empty())
        {
            return {};
        }

        const std::wstring shimDir = stateDir + L"\\shim";
        try
        {
            std::filesystem::create_directories(std::filesystem::path{ shimDir });
        }
        catch (...)
        {
            // Forensics: returning {} silently disables the transparent `claude` PATH shim for the
            // whole run — a hand-typed claude then fires ZERO hooks and only the Fleet Observer finds
            // it. That "why is my + tab not wiring up" mystery should never be un-diagnosable.
            LogSwallowedException(L"MaterializeClaudeShim (create shim dir)");
            return {};
        }

        const ClaudeShimPaths paths{ real, settingsPath, shimDir + std::wstring{ kClaudeShimSkipFile } };
        std::vector<std::pair<std::wstring, std::wstring>> folders;
        for (const auto* name : { L"USERPROFILE", L"LOCALAPPDATA", L"APPDATA" })
        {
            folders.emplace_back(name, GetEnvW(name));
        }
        // claude.cmd — covers cmd.exe, PowerShell and pwsh (all honor PATHEXT for .CMD). The extensionless POSIX `claude` is
        // for git-bash / MSYS: cmd and PowerShell ignore it (not on PATHEXT), only a *nix-style shell picks it up.
        for (const auto& [leaf, script] : { std::pair{ L"\\claude.cmd", BuildClaudeShimCmd(paths, folders) }, std::pair{ L"\\claude", BuildClaudeShimSh(paths) } })
        {
            if (!WriteFileUtf8(shimDir + leaf, script))
            {
                // Not fatal: the file of an earlier start stays, and it still runs claude — but perhaps an old build's, which
                // knows neither the switch nor the quoting.
                AppendStateLog(L"hooks.log", L"[shim] not written, an earlier start's file stays: " + shimDir + leaf + L"\n");
            }
        }
        SetClaudeShimSkipsPermissions(stateDir, skipPermissions);
        return shimDir;
    }

    void WriteBridgeDiscovery(std::wstring_view pipeName)
    {
        const auto dir = AgentmasterStateDir();
        std::wstring json = L"{ \"pid\": ";
        json += std::to_wstring(static_cast<unsigned long>(::GetCurrentProcessId()));
        json += L", \"pipe\": \"";
        json += JsonEscape(pipeName);
        json += L"\" }\n";
        WriteFileUtf8(dir + L"\\bridge.json", json);
    }

    namespace
    {
        // Trim ASCII whitespace (incl. CR/LF) from both ends. Shared by the env parser + lexer.
        std::wstring_view EnvTrim(std::wstring_view v)
        {
            size_t a = 0, b = v.size();
            while (a < b && (v[a] == L' ' || v[a] == L'\t' || v[a] == L'\r' || v[a] == L'\n'))
            {
                ++a;
            }
            while (b > a && (v[b - 1] == L' ' || v[b - 1] == L'\t' || v[b - 1] == L'\r' || v[b - 1] == L'\n'))
            {
                --b;
            }
            return v.substr(a, b - a);
        }

        // ASCII upper-fold for case-INsensitive env-name comparison (Windows env names are
        // case-insensitive; env names are conventionally ASCII).
        std::wstring EnvNameFold(std::wstring_view n)
        {
            std::wstring f{ n };
            for (auto& c : f)
            {
                if (c >= L'a' && c <= L'z')
                {
                    c = static_cast<wchar_t>(c - L'a' + L'A');
                }
            }
            return f;
        }

        // A reserved name the spawn owns: CCMGR_* (hook correlation). A user entry that names one is
        // dropped at merge time so it can never clobber the bridge wiring.
        bool IsReservedEnvName(std::wstring_view name)
        {
            return EnvNameFold(name).rfind(L"CCMGR_", 0) == 0;
        }

        // A name Agentmaster sets itself on every connection (ConPTY / Engine), so a user value is
        // ignored — the lexer warns about these (distinct from the dropped-entirely CCMGR_*).
        bool IsAgentmasterOwnedEnvName(std::wstring_view name)
        {
            const std::wstring f = EnvNameFold(name);
            return f == L"AM_SESSION" || f == L"WT_SESSION" || f == L"WT_PROFILE_ID";
        }

        // Env var name rule: [A-Za-z_][A-Za-z0-9_]*  (POSIX-portable, what every shell accepts).
        bool IsValidEnvName(std::wstring_view n)
        {
            if (n.empty())
            {
                return false;
            }
            const wchar_t c0 = n[0];
            if (!((c0 >= L'A' && c0 <= L'Z') || (c0 >= L'a' && c0 <= L'z') || c0 == L'_'))
            {
                return false;
            }
            for (size_t i = 1; i < n.size(); ++i)
            {
                const wchar_t c = n[i];
                if (!((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'_'))
                {
                    return false;
                }
            }
            return true;
        }
    }

    std::vector<std::pair<std::wstring, std::wstring>> ParseEnvAssignments(std::wstring_view spec)
    {
        const auto isSep = [](wchar_t c) { return c == L';' || c == L'\n' || c == L'\r'; };

        std::vector<std::pair<std::wstring, std::wstring>> out;
        size_t i = 0;
        while (i <= spec.size())
        {
            size_t sep = i;
            while (sep < spec.size() && !isSep(spec[sep]))
            {
                ++sep;
            }
            const std::wstring_view entry = EnvTrim(spec.substr(i, sep - i));
            // Skip blanks + '#' comments (a "#FOO=bar" line must NOT spawn a var named "#FOO").
            if (!entry.empty() && entry.front() != L'#')
            {
                const size_t eq = entry.find(L'=');
                if (eq != std::wstring_view::npos)
                {
                    const std::wstring_view name = EnvTrim(entry.substr(0, eq));
                    const std::wstring_view value = EnvTrim(entry.substr(eq + 1));
                    if (!name.empty())
                    {
                        out.emplace_back(std::wstring{ name }, std::wstring{ value });
                    }
                }
            }
            if (sep >= spec.size())
            {
                break;
            }
            i = sep + 1;
        }
        return out;
    }

    std::vector<std::pair<std::wstring, std::wstring>> ParseLaunchModels(std::wstring_view spec)
    {
        // The same lenient splitting as ParseEnvAssignments (newline / ';' separated, '\r' a
        // separator too so a TextBox's \r-normalized text parses, blanks + '#' comments skipped) —
        // but the entry shape is "Display name | model-id" instead of NAME=VALUE, and a bare
        // token with no '|' is BOTH (a raw model id still lists, labeled as itself).
        const auto isSep = [](wchar_t c) { return c == L';' || c == L'\n' || c == L'\r'; };

        std::vector<std::pair<std::wstring, std::wstring>> out;
        size_t i = 0;
        while (i <= spec.size() && out.size() < kMaxLaunchModels)
        {
            size_t sep = i;
            while (sep < spec.size() && !isSep(spec[sep]))
            {
                ++sep;
            }
            const std::wstring_view entry = EnvTrim(spec.substr(i, sep - i));
            if (!entry.empty() && entry.front() != L'#')
            {
                const size_t bar = entry.find(L'|');
                const std::wstring_view name = EnvTrim(bar == std::wstring_view::npos ? entry : entry.substr(0, bar));
                const std::wstring_view id = EnvTrim(bar == std::wstring_view::npos ? entry : entry.substr(bar + 1));
                if (!name.empty() && !id.empty())
                {
                    out.emplace_back(std::wstring{ name }, std::wstring{ id });
                }
            }
            if (sep >= spec.size())
            {
                break;
            }
            i = sep + 1;
        }
        return out;
    }

    bool LaunchModelsAreSupersededDefault(std::wstring_view spec)
    {
        const auto entries = ParseLaunchModels(spec);
        if (entries.empty())
        {
            // "" (or an all-comment/blank spec) is the deliberate "no models — the submenus offer
            // just Default". Never ours to replace, and it must not match a superseded list that
            // happened to parse to nothing either.
            return false;
        }
        for (const auto& superseded : kSupersededLaunchModels)
        {
            if (entries == ParseLaunchModels(superseded))
            {
                return true;
            }
        }
        return false;
    }

    std::vector<std::pair<std::wstring, std::wstring>> MergeSessionEnv(std::wstring_view globalEnv, std::wstring_view perDirEnv)
    {
        std::vector<std::pair<std::wstring, std::wstring>> out;
        std::unordered_map<std::wstring, size_t> indexByFold; // fold(NAME) -> position in `out`
        const auto apply = [&](const std::vector<std::pair<std::wstring, std::wstring>>& src) {
            for (const auto& [name, value] : src)
            {
                if (IsReservedEnvName(name))
                {
                    continue; // CCMGR_* is the spawn's — never user-overridable
                }
                const std::wstring fold = EnvNameFold(name);
                const auto it = indexByFold.find(fold);
                if (it == indexByFold.end())
                {
                    indexByFold.emplace(fold, out.size());
                    out.emplace_back(name, value);
                }
                else
                {
                    out[it->second].second = value; // last writer wins; keep the first-seen NAME spelling + position
                }
            }
        };
        apply(ParseEnvAssignments(globalEnv)); // base
        apply(ParseEnvAssignments(perDirEnv)); // per-dir overrides the global same-named entry
        return out;
    }

    bool ShouldDefaultEditorToEdit(const std::vector<std::pair<std::wstring, std::wstring>>& userEnv, bool editorDefinedOutsideProcess, bool editExeOnPath)
    {
        // (condition 2) There must actually be an `edit` command on disk to point $EDITOR at.
        if (!editExeOnPath)
        {
            return false;
        }
        // (condition 1a) EDITOR inherited into OUR process from the shell that launched us == "defined
        // outside the process" — the user's own choice. Our per-spawn env entry would WIN over the
        // inherited block, so we stand down and let their EDITOR flow through untouched.
        if (editorDefinedOutsideProcess)
        {
            return false;
        }
        // (condition 1b) EDITOR set by the user in the cog (global or per-dir env) — theirs wins too
        // (case-insensitive, the same fold Windows env + MergeSessionEnv use).
        for (const auto& kv : userEnv)
        {
            if (EnvNameFold(kv.first) == L"EDITOR")
            {
                return false;
            }
        }
        return true;
    }

    std::vector<std::pair<std::wstring, std::wstring>> ResolveSessionEnv(const AppSettings& settings, std::wstring_view workingDir)
    {
        auto env = MergeSessionEnv(settings.env, GetDirEnv(std::wstring{ workingDir }));

        // [Agentmaster] COMPUTED default (never a persisted seed): point $EDITOR at Microsoft Edit
        // (`edit.exe`) when the user has claimed EDITOR nowhere and `edit` is actually installed. Both
        // conditions are LIVE machine facts, re-checked on EVERY spawn — which is exactly why this can't
        // be one of the version-gated seeds in ApplyEnvDefaults: a one-time seed can't honor "EDITOR not
        // defined outside the process" (our per-spawn entry wins over the inherited block, so the live
        // process env must be consulted each spawn, not once at install), and would miss an `edit.exe`
        // installed after that first launch. When EDITOR already exists anywhere, we add nothing and the
        // inherited / cog value flows through unchanged. See ENV_VARS.md §9.
        const bool editorDefinedOutsideProcess = ::GetEnvironmentVariableW(L"EDITOR", nullptr, 0) != 0;
        wchar_t editPath[MAX_PATH];
        const bool editExeOnPath = ::SearchPathW(nullptr, L"edit", L".exe", ARRAYSIZE(editPath), editPath, nullptr) != 0;
        if (ShouldDefaultEditorToEdit(env, editorDefinedOutsideProcess, editExeOnPath))
        {
            env.emplace_back(L"EDITOR", L"edit");
        }
        return env;
    }

    std::pair<std::wstring, uint32_t> ApplyEnvDefaults(std::wstring_view envText, uint32_t seededVersion)
    {
        struct Default
        {
            uint32_t introVersion;
            const wchar_t* name;
            const wchar_t* value;
        };
        // The shipped global env defaults, in introduction order. Bump kEnvDefaultsVersion (ClaudeSpawn.h)
        // and give a new entry introVersion = the new version when adding one.
        static const Default kDefaults[] = {
            { 1, L"CLAUDE_CODE_MAX_RETRIES", L"50000" },
            // v2 (2026-11-03, the user's "add it to default env vars"): Claude Code reads the CLAUDE.md of a folder
            // added to a session (/add-dir, --add-dir, a project's remembered permissions.additionalDirectories) ONLY
            // when this is truthy (2.1.310: the host's claudeMdAdditionalDirectoriesAsked(), else this variable) — so
            // without it a folder that MESSAGING.md §21.25.9's ➕ message (or any /add-dir) adds is readable, but its
            // CLAUDE.md never loads. Consequence: every managed session whose project REMEMBERS added folders now
            // loads their CLAUDE.md too (more context, by design); a user who does not want that deletes the line in
            // the cog, and it stays deleted (the version gate).
            { 2, L"CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD", L"1" },
            // v3 (2026-11-06, the user's "Check if env var for auto resume is coming with agentmaster" — it was not: it worked
            // on the user's PC only through their own ~/.claude/settings.json): Claude Code's resume CONTINUES an unfinished turn
            // by itself (a turn a shutdown, a crash or a tool call in flight cut — never one the user stopped with Esc) only when
            // this is truthy; without it the resumed claude only prepares the continuation and waits. Agentmaster's restore wake,
            // its Restart / Fork "uninterrupted" answers and the take-backs of an API error or a user interrupt all count on it
            // (HOOKS.md "Interrupted turns"; the questions set it for their one start anyway). Consequence: every managed resume
            // of a cut-off turn — a window restore's woken tab, a Reactivate, a Restart — continues that turn; a settings file
            // that sets it off still wins (Claude Code's own precedence), and a user who deletes the line keeps it deleted.
            { 3, L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN", L"1" },
        };

        // Names already present in the editor (case-insensitive — Windows env semantics, the same fold
        // MergeSessionEnv uses) are never duplicated, so a user value / a prior seed always wins.
        const auto existing = ParseEnvAssignments(envText);
        const auto hasName = [&](const wchar_t* name) {
            const std::wstring fold = EnvNameFold(name);
            for (const auto& [k, v] : existing)
            {
                if (EnvNameFold(k) == fold)
                {
                    return true;
                }
            }
            return false;
        };

        std::wstring out{ envText };
        for (const auto& d : kDefaults)
        {
            if (d.introVersion <= seededVersion)
            {
                continue; // considered in a prior seed (a deletion since then must stick)
            }
            if (hasName(d.name))
            {
                continue; // user already has this NAME (or a prior seed added it)
            }
            if (!out.empty() && out.back() != L'\n')
            {
                out += L'\n'; // each default on its own line (the multi-line editor format)
            }
            out += d.name;
            out += L'=';
            out += d.value;
        }
        // We've now considered every default up through kEnvDefaultsVersion.
        const uint32_t newVersion = seededVersion < kEnvDefaultsVersion ? kEnvDefaultsVersion : seededVersion;
        return { out, newVersion };
    }

    EnvLexResult LexEnvText(std::wstring_view text)
    {
        EnvLexResult r;
        std::unordered_map<std::wstring, uint32_t> seen; // fold(NAME) of prior Ok lines -> their line no
        uint32_t lineNo = 0;
        size_t i = 0;
        const auto note = [&](EnvLineKind k, const std::wstring& msg, uint32_t at) {
            if ((k == EnvLineKind::Warn || k == EnvLineKind::Error) && r.firstIssueLine == 0)
            {
                r.firstIssueLine = at;
                r.firstIssue = msg;
            }
            if (k == EnvLineKind::Error)
            {
                ++r.error;
                if (r.worst != EnvLineKind::Error)
                {
                    r.worst = EnvLineKind::Error;
                }
            }
            else if (k == EnvLineKind::Warn)
            {
                ++r.warn;
                if (r.worst == EnvLineKind::Ok)
                {
                    r.worst = EnvLineKind::Warn;
                }
            }
            else if (k == EnvLineKind::Ok)
            {
                ++r.ok;
            }
        };

        // Walk lines (split on '\n'; a trailing '\r' is trimmed by EnvTrim). A lone ';'-delimited
        // legacy string is one "line" here — fine, it still lexes each entry below only if it has '\n';
        // for the multi-line editor (the only LexEnvText caller) every entry is its own line.
        while (i <= text.size())
        {
            size_t nl = text.find(L'\n', i);
            const size_t end = (nl == std::wstring_view::npos) ? text.size() : nl;
            ++lineNo;
            const std::wstring_view raw = text.substr(i, end - i);
            const std::wstring_view entry = EnvTrim(raw);
            EnvLineDiag d;
            d.line = lineNo;
            if (entry.empty() || entry.front() == L'#')
            {
                d.kind = EnvLineKind::Ignored;
            }
            else
            {
                const size_t eq = entry.find(L'=');
                if (eq == std::wstring_view::npos)
                {
                    d.kind = EnvLineKind::Error;
                    d.message = L"missing '=' (expected NAME=VALUE)";
                }
                else
                {
                    const std::wstring name{ EnvTrim(entry.substr(0, eq)) };
                    d.name = name;
                    if (name.empty())
                    {
                        d.kind = EnvLineKind::Error;
                        d.message = L"empty variable name";
                    }
                    else if (!IsValidEnvName(name))
                    {
                        d.kind = EnvLineKind::Error;
                        d.message = L"invalid name \"" + name + L"\" (use letters, digits, _ ; not starting with a digit)";
                    }
                    else if (IsReservedEnvName(name))
                    {
                        d.kind = EnvLineKind::Warn;
                        d.message = L"\"" + name + L"\" is reserved (ignored)";
                    }
                    else if (IsAgentmasterOwnedEnvName(name))
                    {
                        d.kind = EnvLineKind::Warn;
                        d.message = L"\"" + name + L"\" is set by Agentmaster (ignored)";
                    }
                    else if (const auto it = seen.find(EnvNameFold(name)); it != seen.end())
                    {
                        d.kind = EnvLineKind::Warn;
                        d.message = L"duplicate of line " + std::to_wstring(it->second) + L" (last value wins)";
                    }
                    else
                    {
                        d.kind = EnvLineKind::Ok;
                        seen.emplace(EnvNameFold(name), lineNo);
                    }
                }
            }
            note(d.kind, d.message, d.line);
            r.lines.push_back(std::move(d));
            if (nl == std::wstring_view::npos)
            {
                break;
            }
            i = nl + 1;
        }
        return r;
    }

    EnvLexResult LexLaunchModelsText(std::wstring_view text)
    {
        // The launch-models twin of LexEnvText (see the header). Verdicts MUST mirror
        // ParseLaunchModels: what it accepts is Ok/Warn-listed here, what it skips is Error, what
        // its kMaxLaunchModels cap drops is Warn-dropped — the border/status the UI paints from
        // this must never disagree with what the submenus actually offer.
        EnvLexResult r;
        std::unordered_map<std::wstring, uint32_t> seenNames; // fold(display name) of prior listed entries -> line no
        size_t listed = 0; // entries the parser ACCEPTS (Ok + listed Warns) — its cap counter
        uint32_t lineNo = 0;
        size_t i = 0;

        const auto fold = [&](std::wstring_view v) {
            const auto up = [](wchar_t c) { return (c >= L'a' && c <= L'z') ? static_cast<wchar_t>(c - L'a' + L'A') : c; };
            std::wstring f{ v };
            for (auto& c : f)
            {
                c = up(c);
            }
            return f;
        };
        const auto note = [&](EnvLineKind k, const std::wstring& msg, uint32_t at, bool offered) {
            if ((k == EnvLineKind::Warn || k == EnvLineKind::Error) && r.firstIssueLine == 0)
            {
                r.firstIssueLine = at;
                r.firstIssue = msg;
            }
            if (k == EnvLineKind::Error)
            {
                ++r.error;
                if (r.worst != EnvLineKind::Error)
                {
                    r.worst = EnvLineKind::Error;
                }
            }
            else if (k == EnvLineKind::Warn)
            {
                ++r.warn;
                if (r.worst == EnvLineKind::Ok)
                {
                    r.worst = EnvLineKind::Warn;
                }
            }
            // Unlike the env lexer, `ok` = the OFFERED model count (Ok + listed Warns), so the
            // status line's "N models" is the true size of every picker submenu.
            if (offered)
            {
                ++r.ok;
            }
        };

        // Walk '\n' lines for the line NUMBERS, then split each line on the parser's remaining
        // intra-line separators (';' / a stray '\r' from a paste) so every entry the parser sees
        // is lexed as its own diagnostic — carrying its line's number.
        while (i <= text.size())
        {
            const size_t nl = text.find(L'\n', i);
            const size_t end = (nl == std::wstring_view::npos) ? text.size() : nl;
            ++lineNo;
            const std::wstring_view line = text.substr(i, end - i);

            size_t j = 0;
            while (j <= line.size())
            {
                size_t sep = j;
                while (sep < line.size() && line[sep] != L';' && line[sep] != L'\r')
                {
                    ++sep;
                }
                const std::wstring_view entry = EnvTrim(line.substr(j, sep - j));
                EnvLineDiag d;
                d.line = lineNo;
                bool offered = false;
                if (entry.empty() || entry.front() == L'#')
                {
                    d.kind = EnvLineKind::Ignored;
                }
                else
                {
                    const size_t bar = entry.find(L'|');
                    const std::wstring name{ EnvTrim(bar == std::wstring_view::npos ? entry : entry.substr(0, bar)) };
                    const std::wstring id{ EnvTrim(bar == std::wstring_view::npos ? entry : entry.substr(bar + 1)) };
                    d.name = name;
                    if (name.empty() && id.empty())
                    {
                        d.kind = EnvLineKind::Error;
                        d.message = L"empty entry (expected Display name | model-id)";
                    }
                    else if (name.empty())
                    {
                        d.kind = EnvLineKind::Error;
                        d.message = L"missing display name (text before '|')";
                    }
                    else if (id.empty())
                    {
                        d.kind = EnvLineKind::Error;
                        d.message = L"missing model id (text after '|')";
                    }
                    else if (listed >= kMaxLaunchModels)
                    {
                        // The parser's cap: entry #33+ is never consumed — valid or not, it is DROPPED.
                        d.kind = EnvLineKind::Warn;
                        d.message = L"past the " + std::to_wstring(kMaxLaunchModels) + L"-model cap (not offered)";
                    }
                    else
                    {
                        ++listed;
                        offered = true;
                        if (const auto it = seenNames.find(fold(name)); it != seenNames.end())
                        {
                            d.kind = EnvLineKind::Warn;
                            d.message = L"duplicate name \"" + name + L"\" (also line " + std::to_wstring(it->second) + L" \x2014 both will be listed)";
                        }
                        else if (id.find_first_of(L" \t") != std::wstring::npos)
                        {
                            d.kind = EnvLineKind::Warn;
                            d.message = L"model id \"" + id + L"\" contains spaces \x2014 check it (it launches quoted)";
                            seenNames.emplace(fold(name), lineNo);
                        }
                        else
                        {
                            d.kind = EnvLineKind::Ok;
                            seenNames.emplace(fold(name), lineNo);
                        }
                    }
                }
                note(d.kind, d.message, d.line, offered);
                r.lines.push_back(std::move(d));
                if (sep >= line.size())
                {
                    break;
                }
                j = sep + 1;
            }

            if (nl == std::wstring_view::npos)
            {
                break;
            }
            i = nl + 1;
        }
        return r;
    }

    // The child-env block shared by every managed-Claude spawn — fresh launch, resume, fork, AND the
    // in-place RESTART rebuild (BuildClaudeRestartSpec). CCMGR_SESSION_ID + CCMGR_HOOK_PIPE drive hook
    // correlation; the cog's global env is layered on top but can NEVER clobber the CCMGR_* vars (a stray
    // user entry that begins CCMGR_ is skipped). Factored out so the launch and restart specs produce a
    // byte-identical env.
    // Shared spawn PRELUDE: everything that must be true of the world before a managed claude is
    // started in `workingDir`. Today that is only the workspace-trust seed — the one thing that,
    // left undone, parks the new tab on a modal nobody is there to answer (ClaudeSpawn.h).
    // Best-effort by construction: a failure here costs one manual click, never the launch.
    //
    // ⚠ This is a WRITE to ~/.claude.json — one of only two mutations we make outside the profile —
    // so it belongs to the LAUNCH SEAM, never to a spec BUILDER. It used to be called from inside
    // BuildClaudeSpawn/BuildClaudeRestartSpec, which silently made "describe a launch" mean "mutate
    // the user's global config": the standalone test harness builds specs for FAKE dirs with a
    // default-constructed AppSettings (trustWorkspaceOnLaunch defaults ON), so every run seeded a
    // phantom trusted project into the developer's REAL ~/.claude.json and took Claude's config lock
    // while a live claude might be writing. Keep the builders PURE — the three real launch seams in
    // TerminalPage.AgentSessions.cpp call this explicitly. [Agentmaster]
    void PrepareManagedClaudeWorkspace(std::wstring_view workingDir, const AppSettings& settings)
    {
        if (settings.trustWorkspaceOnLaunch)
        {
            EnsureClaudeWorkspaceTrusted(workingDir);
        }
    }

    static void AppendManagedClaudeEnv(ClaudeSpawnSpec& spec, const AppSettings& settings)
    {
        spec.env.emplace_back(L"CCMGR_SESSION_ID", spec.sessionId);
        spec.env.emplace_back(L"CCMGR_HOOK_PIPE", spec.pipeName);
        // The global env (settings.env) merged with this dir's per-dir overrides (dir-env.json) — per-dir
        // wins, CCMGR_* dropped (ResolveSessionEnv handles both), applied AFTER the CCMGR_* vars so the
        // hook correlation can never be clobbered.
        for (auto& kv : ResolveSessionEnv(settings, spec.workingDir))
        {
            spec.env.emplace_back(std::move(kv.first), std::move(kv.second));
        }
    }

    // Agentmaster (BUNDLED_MODS.md): the bundled mods' provider, set once per process by the app (nullptr in every other
    // program that compiles this file, which then loads no mod). Atomic: windows launch from their own UI threads.
    static std::atomic<BundledModArgsProvider> g_bundledModArgsProvider{ nullptr };

    void SetBundledModArgsProvider(BundledModArgsProvider provider) noexcept
    {
        g_bundledModArgsProvider.store(provider);
    }

    // Agentmaster (MOD_LINK.md, MESSAGING.md §21.56): the session link's env provider, set once per process by the app
    // (nullptr in every other program that compiles this file: their launches carry no link). Atomic like the mods' provider.
    static std::atomic<SessionLinkEnvProvider> g_sessionLinkEnvProvider{ nullptr };

    void SetSessionLinkEnvProvider(SessionLinkEnvProvider provider) noexcept
    {
        g_sessionLinkEnvProvider.store(provider);
    }

    // Agentmaster (OBSERVER.md §21): the background-job lookup, set once per process by the app (nullptr in every other
    // program that compiles this file: their resumes never attach). Atomic like the providers above.
    static std::atomic<BackgroundJobLookup> g_backgroundJobLookup{ nullptr };

    void SetBackgroundJobLookup(BackgroundJobLookup lookup) noexcept
    {
        g_backgroundJobLookup.store(lookup);
    }

    // Turn a RESUME spec into an ATTACH when a live Claude Code background session runs its conversation (the lookup says so):
    // `claude --resume <id>` would start a copy under a new id beside the running job, `claude attach <job>` shows the job
    // itself. Called by both builders right after their command line is built, and only for a resume (never a fork, a re-fork
    // or a fresh launch: none of those continues a conversation a job may hold). Logs one [bg-attach] line per attach.
    //   spec           - the built spec (its sessionId is the resumed conversation); its commandline and attachJobId change.
    //   claudeLauncher - the resolved claude launcher (BuildClaudeAttachCommandline renders it).
    //   seam           - "launch" or "restart", for the log line.
    // Never throws past std::bad_alloc (the lookup itself must not throw; a failed one answers "").
    static void AttachIfBackgroundJobHolds(ClaudeSpawnSpec& spec, std::wstring_view claudeLauncher, const wchar_t* seam)
    {
        const auto lookup = g_backgroundJobLookup.load();
        if (!lookup)
        {
            return;
        }
        std::wstring job = lookup(spec.sessionId);
        if (job.empty())
        {
            return;
        }
        spec.commandline = BuildClaudeAttachCommandline(claudeLauncher, job);
        AppendStateLog(L"hooks.log", L"[bg-attach] " + ShortId(spec.sessionId) + L" " + seam + L": Claude Code background job " + job +
                                         L" runs this conversation - the tab ATTACHES to it (claude attach " + job +
                                         L") instead of resuming a copy under a new id\n");
        spec.attachJobId = std::move(job);
    }

    // The session link's variables for one launch (AM_LINK + AM_LINK_TOKEN), appended to the spec's env AFTER the managed
    // variables and the cog's env, so a user entry can never replace the launch's own token. Nothing when no provider is set
    // or the server is not running. Never throws (the provider must not either).
    //   spec - the spec (its sessionId names the launch; its env is extended).
    static void AppendSessionLinkEnv(ClaudeSpawnSpec& spec) noexcept
    {
        const auto provider = g_sessionLinkEnvProvider.load();
        if (!provider)
        {
            return;
        }
        try
        {
            for (auto& kv : provider(spec.sessionId))
            {
                spec.env.push_back(std::move(kv));
            }
        }
        catch (...)
        {
            // std::bad_alloc growing the env: the launch goes on without its link (the headless way serves its side questions).
            LogSwallowedException(L"AppendSessionLinkEnv");
        }
    }

    // The bundled mods' --plugin-dir arguments for one launch: the provider's answer, or "" when none is set.
    //   stateDir       - the ACTIVE profile folder (where the mods' folders live).
    //   settings       - the launch's cog settings (a mod turned off there does not load).
    //   claudeLauncher - the claude.exe the launch runs (each mod needs a minimum version).
    //   workingDir     - the launch's working folder (its .claude\ settings may already load the user's own copy).
    //   sessionId      - the launch's session id (for the provider's [mods] log line).
    // Returns the rendered arguments with a leading space, or "". Never throws (the provider must not either).
    static std::wstring BundledModArgsFor(const std::wstring& stateDir, const AppSettings& settings, std::wstring_view claudeLauncher, std::wstring_view workingDir, std::wstring_view sessionId) noexcept
    {
        const auto provider = g_bundledModArgsProvider.load();
        return provider ? provider(stateDir, settings, claudeLauncher, workingDir, sessionId) : std::wstring{};
    }

    // Agentmaster (PRESETS): apply a compiled launch to a spec whose plain parts are already built — the
    // launch settings file (when the launch carries env values), the process env additions and the
    // key-carrier name. Shared by BuildClaudeSpawn and BuildClaudeRestartSpec so a restart applies a preset
    // exactly like the first launch did.
    //   spec     - the spec (settingsPath / forwarderPath set; env not yet extended).
    //   stateDir - the ACTIVE profile dir.
    //   settings - the cog settings.
    //   launcher - the resolved claude.exe (hook form).
    //   launch   - the compiled launch.
    static void ApplyCompiledLaunch(ClaudeSpawnSpec& spec, const std::wstring& stateDir, const AppSettings& settings, std::wstring_view launcher, const CompiledClaudeLaunch& launch)
    {
        spec.presetId = launch.presetId;
        if (launch.sessionSettings)
        {
            const auto path = MaterializeLaunchSettingsFile(stateDir, settings, launcher, spec.forwarderPath, launch);
            if (!path.empty())
            {
                spec.settingsPath = path;
            }
            else
            {
                // The session still starts (on the shared hooks file) — losing the preset's env is better than
                // losing the launch, and the line says exactly what happened.
                AppendStateLog(L"hooks.log", L"[preset] " + ShortId(spec.sessionId) + L" launch settings file missing; started with the shared hooks file (the preset's env is NOT applied)\n");
            }
        }
        for (const auto& kv : launch.processEnv)
        {
            spec.env.push_back(kv); // after CCMGR_* and the user's env: AM_PRESET + the key carrier
        }
        spec.authTokenEnv = launch.authTokenEnv;
    }

    ClaudeSpawnSpec BuildClaudeSpawn(std::wstring_view workingDir, std::wstring_view title, std::wstring_view pipeName, std::wstring_view resumeSessionId, const AppSettings& settings, std::wstring_view forkFromSessionId, std::wstring_view claudeLauncher, std::wstring_view targetSessionId, std::wstring_view modelOverride, std::wstring_view initialPrompt, const CompiledClaudeLaunch* launch)
    {
        ClaudeSpawnSpec spec;
        spec.workingDir = std::wstring{ workingDir };
        spec.title = std::wstring{ title };
        spec.pipeName = std::wstring{ pipeName };

        // Fork wins over resume (mutually exclusive). A fork normally mints a FRESH id (the fork target —
        // the commandline resumes the source but --fork-session writes to this new id); a resume reuses
        // the given id; a fresh launch mints a new one. A RESTORE re-fork passes targetSessionId — the
        // fork's EXISTING id — so it forks back into the same id (re-materializing a never-messaged fork
        // whose own transcript was never written, preserving its identity across the restart instead of
        // churning a new id); collision-free since that id is unused on disk. A FRESH launch honors
        // targetSessionId too (MESSAGING.md §21.17: the Telegram bot's new-thread picker chooses the id so
        // it can bind the user's thread before the tab exists — a freshly minted GUID, unused on disk). A
        // resume ignores it.
        const bool fork = !forkFromSessionId.empty();
        const bool resume = !fork && !resumeSessionId.empty();
        spec.sessionId = resume ? std::wstring{ resumeSessionId } :
            !targetSessionId.empty() ? std::wstring{ targetSessionId } :
                                       NewSessionId();

        const auto stateDir = AgentmasterStateDir();
        // The launcher picks the hook invocation (exec form for claude >= 2.1.139 — HOOKS.md "Hook invocation").
        auto [settingsPath, forwarderPath] = MaterializeSharedHookFiles(stateDir, settings, claudeLauncher);
        spec.settingsPath = settingsPath;
        spec.forwarderPath = forwarderPath;

        // NOTE: no workspace-trust seed here — building a spec must stay PURE (no writes to
        // ~/.claude.json). The launch seam calls PrepareManagedClaudeWorkspace before spawning.
        // The cog's global env + the hook-correlation vars, applied to every session (CCMGR_* always win).
        AppendManagedClaudeEnv(spec, settings);
        if (launch)
        {
            ApplyCompiledLaunch(spec, stateDir, settings, claudeLauncher, *launch); // may swap settingsPath for the launch file
        }
        // MOD_LINK.md: the session link's endpoint and this launch's token (the agentmaster-link mod dials in with them). Its
        // only side effect is the token's registration in the link server's memory: a spec built and never launched leaves a
        // token nobody presents, forgotten a day later.
        AppendSessionLinkEnv(spec);

        const auto settingsFwd = ToForwardSlashes(spec.settingsPath);
        // BUNDLED_MODS.md: decided per launch (the cog's switches, the claude version, the user's own copies in this
        // folder's settings), never stored with the session: a resume always gets the current build's mods.
        const std::wstring modArgs = BundledModArgsFor(stateDir, settings, claudeLauncher, spec.workingDir, spec.sessionId);
        spec.commandline = BuildClaudeCommandline(settingsFwd, spec.sessionId, resume, settings.skipPermissions, forkFromSessionId, claudeLauncher,
                                                  launch ? std::wstring_view{ launch->model } : modelOverride, initialPrompt,
                                                  launch ? RenderLaunchExtraArgs(*launch) : std::wstring{}, modArgs);
        // OBSERVER.md §21: a resumed conversation that a live Claude Code background session runs is ATTACHED to (a window
        // restore, a Sessions-page resume, opening a card no tab shows). Only a resume: a fork copies, a fresh launch is new.
        if (resume)
        {
            AttachIfBackgroundJobHolds(spec, claudeLauncher, L"launch");
        }
        return spec;
    }

    ClaudeSpawnSpec BuildClaudeRestartSpec(std::wstring_view workingDir, std::wstring_view title, std::wstring_view pipeName, std::wstring_view sessionId, const AppSettings& settings, std::wstring_view claudeLauncher, std::wstring_view forkParentId, const CompiledClaudeLaunch* launch)
    {
        // Relaunch an EXISTING managed conversation IN PLACE (the tab's connection died and the user hit
        // "Restart session"). Unlike BuildClaudeSpawn this NEVER mints a new id. The relaunch form is
        // derived from the CURRENT on-disk state:
        //   * a transcript exists -> RESUME it (claude --resume <id>), continuing the conversation;
        //   * no transcript, but the session is a fork whose SOURCE transcript still exists -> RE-FORK
        //     from the source INTO the same id (claude --resume <parent> --fork-session --session-id
        //     <id> — the [restore->refork] recipe). A never-messaged fork writes NO transcript until its
        //     first turn, so a plain fresh relaunch would silently swap the forked branch for an EMPTY
        //     conversation (the reported "restart a fork -> a new claude session, not the current one").
        //   * neither             -> a FRESH launch that REUSES <id> (claude --session-id <id>). A
        //     never-prompted / early-crashed non-fork wrote no transcript, so reusing the id is a legit
        //     fresh start with no "session id already in use" collision — and keeping the id holds the
        //     registry / tab / injector binding stable across the restart (no re-key).
        //
        // This is the whole point of the rewrite: the ORIGINAL launch commandline must NOT be replayed.
        // A fresh launch's stored commandline is `--session-id <id>` (NOT --resume), which after the first
        // turn collides with the now-existing transcript (claude refuses an in-use id -> the restart dies
        // immediately); a fork's is `--resume <parent> --fork-session`, which would re-fork from the
        // parent into a since-grown id. Deriving the command from the CURRENT transcript state fixes both.
        ClaudeSpawnSpec spec;
        spec.workingDir = std::wstring{ workingDir };
        spec.title = std::wstring{ title };
        spec.pipeName = std::wstring{ pipeName };
        spec.sessionId = std::wstring{ sessionId }; // ALWAYS keep the conversation id (no re-key)

        const auto stateDir = AgentmasterStateDir();
        // Same hook-invocation choice as BuildClaudeSpawn (the relaunched claude snapshots this file at start).
        auto [settingsPath, forwarderPath] = MaterializeSharedHookFiles(stateDir, settings, claudeLauncher);
        spec.settingsPath = settingsPath;
        spec.forwarderPath = forwarderPath;

        const bool resume = ClaudeConversationExists(spec.sessionId);
        // Own transcript wins over the fork link (a fork that produced content is resumed, never
        // re-forked off its now-divergent source); a vanished source falls through to fresh.
        std::wstring forkFrom;
        if (!resume && !forkParentId.empty() && ClaudeConversationExists(forkParentId))
        {
            forkFrom = std::wstring{ forkParentId };
        }
        // NOTE: no workspace-trust seed here — see BuildClaudeSpawn. The restart seam calls
        // PrepareManagedClaudeWorkspace before rebuilding the connection.
        AppendManagedClaudeEnv(spec, settings);
        if (launch)
        {
            ApplyCompiledLaunch(spec, stateDir, settings, claudeLauncher, *launch); // the session's own preset/model, again
        }
        // MOD_LINK.md: a restarted claude is a new launch, with a token of its own (the old claude's link goes stale with it).
        AppendSessionLinkEnv(spec);
        const auto settingsFwd = ToForwardSlashes(spec.settingsPath);
        // BUNDLED_MODS.md: the restart decides its mods afresh, exactly like the first launch (BuildClaudeSpawn).
        const std::wstring modArgs = BundledModArgsFor(stateDir, settings, claudeLauncher, spec.workingDir, spec.sessionId);
        spec.commandline = BuildClaudeCommandline(settingsFwd, spec.sessionId, resume, settings.skipPermissions, forkFrom, claudeLauncher,
                                                  launch ? std::wstring_view{ launch->model } : std::wstring_view{}, {},
                                                  launch ? RenderLaunchExtraArgs(*launch) : std::wstring{}, modArgs);
        // OBSERVER.md §21: a Restart or a Deactivate's re-activation of a conversation that a live Claude Code background
        // session runs RE-ATTACHES to that session (the job keeps running; only the tab's viewer is replaced). A re-fork or a
        // fresh relaunch never attaches: neither continues a conversation a job may hold.
        if (resume && forkFrom.empty())
        {
            AttachIfBackgroundJobHolds(spec, claudeLauncher, L"restart");
        }
        return spec;
    }
}
