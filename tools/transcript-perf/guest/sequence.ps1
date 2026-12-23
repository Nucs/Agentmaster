<#
.SYNOPSIS
    The 2026-12-04 measurement's last steps in one go: a traced open of a giant session's Default tab (where its off-thread
    render goes), then the 73-turn session's Diff tab built once more and, on that built view, the scroll test, the line-wrap
    toggle off and on, and a traced close. Logs to <OutDir>\batch.log like batch.ps1.

.PARAMETER OutDir
    Where every step writes its result (and batch.log).
.OUTPUTS
    Nothing; writes <OutDir>\sequence.done at the end. A step that throws is logged and the next one runs.
#>
param(
    [string]$OutDir = 'C:\perf\out'
)
$ErrorActionPreference = 'Continue'
$log = Join-Path $OutDir 'batch.log'

function Log {
    <#
    .SYNOPSIS
        Appends one time-stamped line to batch.log (the poller reads it; nothing else is printed).
    .PARAMETER text
        The line.
    .OUTPUTS
        Nothing. A failed append is PowerShell's own non-terminating error (ErrorActionPreference Continue).
    #>
    param([string]$text)
    Add-Content -Path $log -Value ('{0:HH:mm:ss} {1}' -f (Get-Date), $text)
}

function Step {
    <#
    .SYNOPSIS
        Runs one step's script in its own PowerShell (a step that dies cannot take the sequence with it) and logs every line
        it prints.
    .PARAMETER name
        The step's name in the log.
    .PARAMETER scriptArgs
        The script's path followed by its arguments (handed to powershell.exe -File).
    .OUTPUTS
        Nothing; the step's own result file holds its numbers. Never throws (the child's failure is in its output).
    #>
    param([string]$name, [string[]]$scriptArgs)
    Log "step $name"
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File @scriptArgs 2>&1 | ForEach-Object { Log "     $_" }
}
Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $OutDir 'sequence.done')
Step 'XXL152-default-etw' @('C:\perf\run.ps1', '-Key', '7bc49f4b', '-Level', 'default', '-Label', 'XXL152-default-etw', '-Etw', '-TimeoutSec', '900')
Step 'L73-diff-3' @('C:\perf\run.ps1', '-Key', 'b8bba36f', '-Level', 'diff', '-Label', 'L73-diff-3', '-TimeoutSec', '1800')
Step 'L73-diff-scroll' @('C:\perf\scroll-test.ps1', '-Label', 'L73-diff-scroll')
Step 'L73-diff-wrap-off' @('C:\perf\click-freeze.ps1', '-Label', 'L73-diff-wrap-off')
Step 'L73-diff-wrap-on' @('C:\perf\click-freeze.ps1', '-Label', 'L73-diff-wrap-on')
Step 'L73-diff-close-etw' @('C:\perf\close-trace.ps1', '-Label', 'L73-diff-close-etw')
foreach ($f in 'XXL152-default-etw', 'L73-diff-3', 'L73-diff-scroll', 'L73-diff-wrap-off', 'L73-diff-wrap-on', 'L73-diff-close-etw') {
    $p = Join-Path $OutDir "$f.txt"
    if (Test-Path $p) {
        Get-Content $p | Where-Object { $_ -match '^(session|render|done|build|ui-cpu|memory|close|scroll|click|before)\s' } | ForEach-Object { Log "     $f  $_" }
    }
}
Set-Content (Join-Path $OutDir 'sequence.done') 'done'
Log 'sequence done'
