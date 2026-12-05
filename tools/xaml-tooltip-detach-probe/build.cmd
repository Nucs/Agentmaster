@echo off
REM Builds the tooltip-detach probe (README.md) OUTSIDE the source tree: build.cmd [output folder]
REM (default Q:\tmp\xaml-tooltip-detach-probe). A plain C++/WinRT console exe hosting a XAML island; nothing of the app is
REM built. PATH is cut short first: vcvars runs through cmd.exe, which resolves no command past 8191 characters (CLAUDE.md,
REM Gotcha "A PATH longer than 8191 characters").
setlocal
set "OUT=%~1"
if "%OUT%"=="" set "OUT=Q:\tmp\xaml-tooltip-detach-probe"
set "HERE=%~dp0"
set "PATH=%SystemRoot%\System32;%SystemRoot%;%SystemRoot%\System32\WindowsPowerShell\v1.0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
  echo [error] could not initialize MSVC
  exit /b 2
)
if not exist "%OUT%" mkdir "%OUT%"
REM /wd4002: <windows.h>'s GetCurrentTime macro meets C++/WinRT's Animation headers (harmless; pch.h #undefs it in the app).
cl /nologo /EHsc /std:c++17 /permissive- /W4 /WX /wd4002 /utf-8 /DUNICODE /D_UNICODE /Fo"%OUT%\\" /Fd"%OUT%\\" "%HERE%probe.cpp" /Fe:"%OUT%\probe.exe" /link WindowsApp.lib user32.lib /SUBSYSTEM:CONSOLE /MANIFEST:EMBED /MANIFESTINPUT:"%HERE%probe.manifest"
if errorlevel 1 exit /b 1
copy /y "%HERE%run.ps1" "%OUT%\run.ps1" >nul
echo built %OUT%\probe.exe
