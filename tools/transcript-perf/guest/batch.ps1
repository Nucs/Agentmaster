<#
.SYNOPSIS
    Runs a queue of transcript-overlay timing runs (run.ps1) one after another, so a long matrix needs no babysitting.

.DESCRIPTION
    Each line of the queue file is "<key> <level> <label> [etw] [timeoutSec]". A run whose result already exists
    (<OutDir>\<label>.done) is skipped, so the batch can be restarted after an interruption. Progress goes to
    <OutDir>\batch.log (one line per run: its start, then its outcome and the result's headline numbers); the batch ends with
    a "batch done" line. A run that throws (no window, no card) is logged and the batch goes on with the next.

.PARAMETER Queue
    The queue file (one run per line; blank lines and lines starting with # are ignored).
.PARAMETER OutDir
    Where run.ps1 writes its results; also where batch.log goes.
#>
param(
    [string]$Queue = 'C:\perf\queue.txt',
    [string]$OutDir = 'C:\perf\out'
)
$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$log = Join-Path $OutDir 'batch.log'

function Log {
    <#
    .SYNOPSIS
        Appends one time-stamped line to batch.log, the file the poller reads (the batch runs hidden: nothing else shows).
    .PARAMETER text
        The line.
    .OUTPUTS
        Nothing. A failed append is PowerShell's own non-terminating error (ErrorActionPreference Continue).
    #>
    param([string]$text)
    Add-Content -Path $log -Value ('{0:HH:mm:ss} {1}' -f (Get-Date), $text)
}

Log "batch start ($Queue)"
foreach ($raw in Get-Content $Queue) {
    $line = $raw.Trim()
    if (-not $line -or $line.StartsWith('#')) { continue }
    $parts = $line -split '\s+'
    $key, $level, $label = $parts[0], $parts[1], $parts[2]
    $etw = $parts -contains 'etw'
    $timeout = 1800
    # Only the words after the label can be options (a range 3..2 would wrap around and read the label itself).
    if ($parts.Count -gt 3) {
        foreach ($p in $parts[3..($parts.Count - 1)]) { if ($p -match '^\d+$') { $timeout = [int]$p } }
    }
    if (Test-Path (Join-Path $OutDir "$label.done")) { Log "skip $label (already done)"; continue }
    Log "run  $label ($key $level$(if ($etw) { ' etw' }) timeout=$timeout)"
    # Not $args: that name is PowerShell's automatic variable.
    $runArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', 'C:\perf\run.ps1', '-Key', $key, '-Level', $level, '-Label', $label, '-TimeoutSec', $timeout)
    if ($etw) { $runArgs += '-Etw' }
    & powershell.exe @runArgs 2>&1 | ForEach-Object { Log "     $_" }
    $result = Join-Path $OutDir "$label.txt"
    if (Test-Path $result) {
        $head = Get-Content $result | Where-Object { $_ -match '^(session|render|done|build|ui-cpu|memory|close|before)\s' }
        foreach ($h in $head) { Log "     $h" }
    }
    else {
        Log "     (no result file)"
    }
}
Log 'batch done'
