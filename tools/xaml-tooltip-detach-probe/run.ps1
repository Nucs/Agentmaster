<#
.SYNOPSIS
    Runs every case of the tooltip-detach probe (README.md) in a disposable Windows desktop and collects the verdicts.

.DESCRIPTION
    Each case runs as its own probe.exe process, because the cases that reproduce the crash end their process with XAML's
    fail-fast (0xC000027B). For every case it records the exit code and the case's own report in summary.txt, one case
    after another (they share the one mouse), and writes "done" last.

    Before the first case it makes Windows Error Reporting quiet and useful: no crash dialog for this user (a dialog would
    hold the desktop the next case needs), and a dump of every probe.exe crash in <Folder>\dumps (heap included, without
    the images, so the stowed exception records can be read with the debug-dumps skill's dumpstowed).

    Note: the probe moves the real mouse: run this only inside a claude-desktops desktop, never on someone's screen.

.PARAMETER Folder
    The folder that holds probe.exe; the reports, summary.txt and dumps\ are written there. Default C:\probe.

.PARAMETER Cases
    The cases to run, in order. Default: every case the probe knows, in the probe's own order.

.PARAMETER TimeoutSec
    How long one case may run before it is ended and recorded as "timeout". Default 30.

.OUTPUTS
    None; <Folder>\summary.txt holds the results.
#>
param(
    [string]$Folder = 'C:\probe',
    [string[]]$Cases = @('control', 'entered-null', 'entered-null-late', 'entered-replace', 'entered-deferred',
        'onto-child-null', 'onto-child-deferred', 'child-null', 'exited-null', 'gotfocus-null', 'gotfocus-deferred'),
    [int]$TimeoutSec = 30
)
$ErrorActionPreference = 'Continue'
$summary = Join-Path $Folder 'summary.txt'
Set-Content -Path $summary -Value "tooltip-detach probe, $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')" -Encoding UTF8

# No crash dialog for this user, and a dump of each probe.exe crash (DumpType 0 = custom: data segments 0x1 + private
# read/write memory 0x200, which holds the heap where the stowed exception records live).
New-Item -Path 'HKCU:\Software\Microsoft\Windows\Windows Error Reporting' -Force | Out-Null
Set-ItemProperty -Path 'HKCU:\Software\Microsoft\Windows\Windows Error Reporting' -Name DontShowUI -Value 1 -Type DWord
$dumps = Join-Path $Folder 'dumps'
New-Item -ItemType Directory -Path $dumps -Force | Out-Null
$localDumps = 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\probe.exe'
New-Item -Path $localDumps -Force | Out-Null
Set-ItemProperty -Path $localDumps -Name DumpFolder -Value $dumps -Type ExpandString
Set-ItemProperty -Path $localDumps -Name DumpType -Value 0 -Type DWord
Set-ItemProperty -Path $localDumps -Name CustomDumpFlags -Value 0x201 -Type DWord
Set-ItemProperty -Path $localDumps -Name DumpCount -Value 20 -Type DWord

foreach ($case in $Cases) {
    $report = Join-Path $Folder "report-$case.txt"
    Remove-Item -Path $report -ErrorAction SilentlyContinue
    $process = Start-Process -FilePath (Join-Path $Folder 'probe.exe') -ArgumentList $case, $report -PassThru
    if ($process.WaitForExit($TimeoutSec * 1000)) {
        # An exit code reads as a signed Int32: 0xC000027B is -1073741189, so format the bits, not the number.
        $verdict = 'exit 0x{0:X8}' -f $process.ExitCode
    } else {
        $process.Kill()
        $verdict = 'timeout (ended)'
    }
    Add-Content -Path $summary -Value "== $case : $verdict" -Encoding UTF8
    if (Test-Path $report) {
        Get-Content -Path $report | ForEach-Object { Add-Content -Path $summary -Value "   $_" -Encoding UTF8 }
    }
    # Let WER finish writing a crash's dump before the next case starts.
    Start-Sleep -Seconds 3
}
Add-Content -Path $summary -Value 'done' -Encoding UTF8
