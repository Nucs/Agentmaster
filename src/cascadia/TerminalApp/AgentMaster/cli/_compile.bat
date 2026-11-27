@echo off
REM Agentmaster CLI standalone compile (the tests/ harness pattern — no PCH/WinRT/TerminalAppLib).
REM Produces agentcli.exe in this dir. Validates all engine-API usage without relinking the app.
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
  echo [error] could not initialize MSVC environment
  exit /b 2
)
cd /d "K:\source\Agentmaster\src\cascadia\TerminalApp\AgentMaster\cli"
REM /D AGENTMASTER_DEV: this standalone build represents the DEV CLI — when run UNPACKAGED and
REM outside any app (no inherited AGENTMASTER_PROFILE), it defaults to ~/.agentmaster-dev.
REM /utf-8: matches the msbuild build (common.build.pre.props; agentmaster-cli.vcxproj inherits it)
REM — the engine sources are BOM-less UTF-8, so without it the SessionSearch snippet markers
REM (the scope emoji + ellipsis wide literals) compile to ANSI-codepage mojibake in THIS exe only.
REM The source list MUST stay in lockstep with agentmaster-cli.vcxproj's ClCompile set (this
REM script is the standalone twin of that project). CommandWatch.cpp is required even though the
REM CLI never drives a slash-command binding: SessionScanner.cpp CALLS into it unconditionally
REM (ParseCommandEcho + the five CommandWatch feeds), so omitting it fails at LINK, not compile —
REM which is exactly how it went unnoticed from 3ded15111 (the commit that introduced CommandWatch
REM and updated the vcxproj but not this script) until 2026-07-20.
REM ClaudeInvisibleChars.cpp (DELIVERY.md §15) is the same kind of LINK dependency: SessionRegistry.cpp's
REM echo/dedupe compares and the BuildPromptFill it links call NormalizePromptTextForCompare /
REM SanitizeForClaudeInput; icu.lib (the Windows SDK's ICU) is what that TU links against.
REM TranscriptWatcher.cpp (HOOKS.md "Transcript watcher") is the same kind of LINK dependency:
REM SessionScanner::Start constructs the watcher, even though the CLI never starts a scanner.
REM SessionStore.cpp (SIDE_PANEL.md 2l) is the same kind of LINK dependency: Persistence.cpp saves and loads a
REM window record's side panel filters through SidePanelFilters.h's inline helpers, which fold tag names with
REM FoldTagName / NormalizeTagName, defined in SessionStore.cpp (LNK2019 / LNK1120 without it, 0d3ed3b02).
REM FleetDb.cpp (SESSIONS_STORE.md) is the same kind of LINK dependency: Persistence.cpp's LoadSessions reads the fleet store
REM (sessions.db, read-only) through it. It needs SQLite from the vcpkg tree a full msbuild installs (obj\x64\vcpkg, the
REM manifest's "terminal" feature, static CRT like this /MT build): its include folder and sqlite3.lib.
REM TranscriptTurns.cpp (CLI.md section 5): show's --last [N] and --turn K print turns through the app's own transcript
REM renderer (TurnsSelection); it calls only into units already listed here (ClaudeSpawn, ProcessInspect).
set "AM_VCPKG=K:\source\Agentmaster\obj\x64\vcpkg\x64-windows-static"
if not exist "%AM_VCPKG%\lib\sqlite3.lib" (
  echo [error] SQLite is missing from %AM_VCPKG%: run one msbuild of the solution first ^(vcpkg installs it^)
  exit /b 2
)
cl /std:c++20 /EHsc /nologo /W3 /utf-8 /MP /DUNICODE /D_UNICODE /D AGENTMASTER_DEV /I"%AM_VCPKG%\include" /Fe:agentcli.exe agentcli.cpp ^
   ..\SessionRegistry.cpp ..\HooksBridge.cpp ..\ClaudeSpawn.cpp ..\Persistence.cpp ..\CommandWatch.cpp ^
   ..\SessionScanner.cpp ..\TranscriptWatcher.cpp ..\ProcessInspect.cpp ..\ProcessInspect.Transcript.cpp ..\ProcessInspect.Content.cpp ..\ProcessInspect.Window.cpp ..\ProcessInspect.Summary.cpp ..\TranscriptStore.cpp ..\SessionSearch.cpp ..\ClaudeInvisibleChars.cpp ..\SessionDbClient.cpp ..\SessionStore.cpp ..\FleetDb.cpp ..\TranscriptTurns.cpp ^
   "%AM_VCPKG%\lib\sqlite3.lib" ole32.lib user32.lib oleaut32.lib icu.lib
if errorlevel 1 (
  echo [error] compile failed
  exit /b 1
)
echo [ok] built agentcli.exe
exit /b 0
