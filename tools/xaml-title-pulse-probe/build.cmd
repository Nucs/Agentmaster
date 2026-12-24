@echo off
REM Builds the title pulse probe (README.md) OUTSIDE the source tree: build.cmd [output folder]
REM (default Q:\tmp\xaml-title-pulse-probe). The app's own AgentAmbientAnimation.{h,cpp} are COPIED into the output folder beside
REM the stand-ins for its pch and logging: a quoted include is looked up beside its file first, so compiled in place they would
REM take the app's real ones. PATH is cut short first: vcvars runs through cmd.exe, which resolves no command past 8191
REM characters (CLAUDE.md, Gotcha "A PATH longer than 8191 characters").
setlocal
set "OUT=%~1"
if "%OUT%"=="" set "OUT=Q:\tmp\xaml-title-pulse-probe"
set "HERE=%~dp0"
set "APP=%HERE%..\..\src\cascadia\TerminalApp"
set "PATH=%SystemRoot%\System32;%SystemRoot%;%SystemRoot%\System32\WindowsPowerShell\v1.0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
  echo [error] could not initialize MSVC
  exit /b 2
)
if not exist "%OUT%\AgentMaster" mkdir "%OUT%\AgentMaster"
copy /y "%APP%\AgentAmbientAnimation.h" "%OUT%\" >nul || exit /b 1
copy /y "%APP%\AgentAmbientAnimation.cpp" "%OUT%\" >nul || exit /b 1
copy /y "%APP%\AgentMaster\AiToggleSignal.h" "%OUT%\AgentMaster\" >nul || exit /b 1
copy /y "%HERE%standins\*.h" "%OUT%\" >nul || exit /b 1
copy /y "%HERE%probe.cpp" "%OUT%\" >nul || exit /b 1
REM /wd4002: <windows.h>'s GetCurrentTime macro meets C++/WinRT's Animation headers (harmless; pch.h #undefs it).
cl /nologo /EHsc /std:c++20 /permissive- /W3 /WX /wd4002 /utf-8 /DUNICODE /D_UNICODE /MP /I"%OUT%" /Fo"%OUT%\\" /Fd"%OUT%\\" "%OUT%\probe.cpp" "%OUT%\AgentAmbientAnimation.cpp" /Fe:"%OUT%\probe.exe" /link WindowsApp.lib user32.lib gdi32.lib /SUBSYSTEM:CONSOLE /MANIFEST:EMBED /MANIFESTINPUT:"%HERE%probe.manifest"
if errorlevel 1 exit /b 1
echo built %OUT%\probe.exe
