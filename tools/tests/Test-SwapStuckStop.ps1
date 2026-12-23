# SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
# SPDX-License-Identifier: AGPL-3.0-or-later

#Requires -Version 7
<#
.SYNOPSIS
    Tests of "A stop that does not take" in tools\Swap-AgentmasterLayout.ps1: what a swap does when a stopped GUI stays
    stuck mid-exit (2026-11-07, doc/agentmaster/UI_THREAD.md section 16e: production stayed down while the transcript
    said "rollback: relaunching").

.DESCRIPTION
    Plain PowerShell 7, the swap's own runtime (no Pester). Nothing real is stopped, registered or launched: the swap
    script is PARSED, its functions under test are defined here from their source text, and the commands they call are
    replaced by stand-ins - the process census (Get-ProcessUnderOrNull) by a scripted sequence of censuses, Start-Sleep
    by a 10 ms nap (so the waits run in a second), Add-AppxPackage by a recorder. What it pins:
      * the swap script parses and defines every function this test exercises;
      * a stopped GUI is matched by its process id AND its start time: a new process reusing the id is not it;
      * the wait after the stop ends as soon as every stopped GUI left the list, names the ones still listed when the
        time runs out (stuck), and fails open (nothing stuck) when every census failed or nothing was stopped;
      * the register passes -ForceApplicationShutdown only when forced, and always -Register <the new manifest>
        -ForceUpdateFromAnyVersion;
      * a rollback's relaunch counts only for a GUI the swap neither stopped nor closed that has been up 10 s.

.OUTPUTS
    One line per failed check, then a summary; the exit code is the number of failed checks.

.EXAMPLE
    pwsh -NoProfile -File tools\tests\Test-SwapStuckStop.ps1
#>

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$swap = Join-Path $repo 'tools\Swap-AgentmasterLayout.ps1'

$script:checks = 0
$script:failures = 0

<#
.SYNOPSIS
    Record one check: count it, and print it when it fails.
.PARAMETER Condition
    The checked condition.
.PARAMETER Message
    What it proves.
#>
function Assert {
    param([bool]$Condition, [string]$Message)
    $script:checks++
    if (-not $Condition) {
        $script:failures++
        Write-Host "  [FAIL] $Message" -ForegroundColor Red
    }
}

Write-Host 'Swap-AgentmasterLayout.ps1, a stop that does not take:'

# ---- the script, and the functions under test ---------------------------------------------------------
$tokens = $null
$errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($swap, [ref]$tokens, [ref]$errors)
Assert ($errors.Count -eq 0) "parse: Swap-AgentmasterLayout.ps1 parses ($($errors.Count) error(s))"
$definitions = @{}
foreach ($fn in $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false)) {
    $definitions[$fn.Name] = $fn.Extent.Text
}
foreach ($name in 'Get-StoppedGuiLeft', 'Wait-StoppedGuiGone', 'Invoke-AppxRegister', 'Wait-RelaunchStarted', 'Get-ProcessUnderOrNull') {
    Assert ($definitions.ContainsKey($name)) "functions: the swap script defines $name"
}
# Dot-sourced, so each function lands in THIS script's scope, beside the state below, as in the swap script.
foreach ($name in 'Get-StoppedGuiLeft', 'Wait-StoppedGuiGone', 'Invoke-AppxRegister', 'Wait-RelaunchStarted') {
    if ($definitions.ContainsKey($name)) { . ([scriptblock]::Create($definitions[$name])) }
}

# ---- stand-ins --------------------------------------------------------------------------------------------
$script:censuses = [System.Collections.Generic.Queue[object]]::new()
$script:lastCensus = $null
<#
.SYNOPSIS
    Stands in for the swap's census: hands out the queued censuses in order, then repeats the last one.
.PARAMETER Folder
    Ignored.
.PARAMETER Names
    Ignored.
.PARAMETER What
    Ignored.
.OUTPUTS
    The next census as ONE array object (the real one's leading comma), or $null for a failed census.
#>
function Get-ProcessUnderOrNull([string]$Folder, [string[]]$Names, [string]$What) {
    if ($script:censuses.Count) { $script:lastCensus = $script:censuses.Dequeue() }
    if ($script:lastCensus -is [string] -and $script:lastCensus -eq 'FAILED') { return $null }
    return , @($script:lastCensus)
}
<#
.SYNOPSIS
    Stands in for Start-Sleep: a 10 ms nap, so the waits under test run in about a second without spinning.
.PARAMETER Seconds
    Ignored.
.PARAMETER Milliseconds
    Ignored.
#>
function Start-Sleep {
    [CmdletBinding()]
    param([int]$Seconds, [int]$Milliseconds)
    [System.Threading.Thread]::Sleep(10)
}
$script:registers = [System.Collections.Generic.List[hashtable]]::new()
<#
.SYNOPSIS
    Stands in for Add-AppxPackage: records how it was called.
.PARAMETER Register
    The manifest.
.PARAMETER ForceUpdateFromAnyVersion
    Recorded.
.PARAMETER ForceApplicationShutdown
    Recorded.
#>
function Add-AppxPackage {
    [CmdletBinding()]
    param([string]$Register, [switch]$ForceUpdateFromAnyVersion, [switch]$ForceApplicationShutdown)
    $script:registers.Add(@{ Register = $Register; Update = [bool]$ForceUpdateFromAnyVersion; Shutdown = [bool]$ForceApplicationShutdown })
}

<#
.SYNOPSIS
    A stand-in census row.
.PARAMETER ProcessId
    The process id.
.PARAMETER Started
    Its start time.
.PARAMETER Name
    The image name.
.OUTPUTS
    [pscustomobject] with Name, ProcessId and CreationDate, as a Win32_Process instance carries them.
#>
function New-Row([int]$ProcessId, [datetime]$Started, [string]$Name = 'Agentmaster.exe') {
    [pscustomobject]@{ Name = $Name; ProcessId = $ProcessId; CreationDate = $Started }
}

# The swap script's state the functions read.
$oldDir = 'Q:\agentmaster-layouts\Release'
$guiNames = @('Agentmaster.exe')
$newManifest = 'Q:\agentmaster-layouts\Release-B\AppxManifest.xml'
$started = (Get-Date).AddDays(-5)

# ---- the stopped GUIs, by id and start time ----------------------------------------------------------------
$script:stoppedStarts = @{ 100 = $started }
$left = @(Get-StoppedGuiLeft @((New-Row 100 $started), (New-Row 100 $started.AddMinutes(3)), (New-Row 200 $started)))
Assert ($left.Count -eq 1 -and $left[0].ProcessId -eq 100 -and $left[0].CreationDate -eq $started) 'stopped: only the stopped GUI itself counts, not a new process that reuses its id, nor another'

# ---- the wait after the stop ---------------------------------------------------------------------------------
$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@((New-Row 100 $started))); $script:censuses.Enqueue(@((New-Row 100 $started))); $script:censuses.Enqueue(@())
$clock = [Diagnostics.Stopwatch]::StartNew()
$stuck = @(Wait-StoppedGuiGone -TimeoutSec 30)
Assert ($stuck.Count -eq 0 -and $clock.Elapsed.TotalSeconds -lt 5) 'wait: a GUI that leaves the list ends the wait at once, nothing stuck'

$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@((New-Row 100 $started), (New-Row 300 (Get-Date) 'OpenConsole.exe')))
$stuck = @(Wait-StoppedGuiGone -TimeoutSec 1)
Assert ($stuck.Count -eq 1 -and $stuck[0].ProcessId -eq 100) 'wait: a GUI still listed when the time runs out is named stuck (and only the GUI, not a host)'

$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue('FAILED')
$stuck = @(Wait-StoppedGuiGone -TimeoutSec 1)
Assert ($stuck.Count -eq 0) 'wait: when every census failed, nothing reads as stuck (the swap drains as before)'

$script:stoppedStarts = @{}
$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@((New-Row 100 $started)))
$clock.Restart()
$stuck = @(Wait-StoppedGuiGone -TimeoutSec 30)
Assert ($stuck.Count -eq 0 -and $clock.Elapsed.TotalSeconds -lt 1) 'wait: nothing stopped, nothing to wait for'

# ---- the register --------------------------------------------------------------------------------------------
Invoke-AppxRegister
Invoke-AppxRegister -Force
Assert ($script:registers.Count -eq 2) 'register: each call registers once'
Assert ($script:registers[0].Register -eq $newManifest -and $script:registers[0].Update -and -not $script:registers[0].Shutdown) 'register: unforced = -Register <the new manifest> -ForceUpdateFromAnyVersion, nothing ended'
Assert ($script:registers[1].Register -eq $newManifest -and $script:registers[1].Update -and $script:registers[1].Shutdown) 'register: forced adds -ForceApplicationShutdown'

# ---- the rollback's relaunch ----------------------------------------------------------------------------------
$guiIds = @(100)
$script:closedPids = [System.Collections.Generic.HashSet[int]]::new()
[void]$script:closedPids.Add(400)
$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@((New-Row 500 (Get-Date).AddSeconds(-15))))
Assert (Wait-RelaunchStarted -TimeoutSec 5) 'relaunch: a new GUI up 15 s counts'

$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@((New-Row 100 $started)))
Assert (-not (Wait-RelaunchStarted -TimeoutSec 1)) 'relaunch: the stopped GUI itself (stuck mid-exit) never counts'

$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@((New-Row 400 (Get-Date).AddSeconds(-30))))
Assert (-not (Wait-RelaunchStarted -TimeoutSec 1)) 'relaunch: a launch the swap closed never counts'

$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@((New-Row 600 (Get-Date))))
Assert (-not (Wait-RelaunchStarted -TimeoutSec 1)) 'relaunch: a GUI younger than 10 s (one that may still exit at the guard) does not count yet'

$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue('FAILED')
Assert (-not (Wait-RelaunchStarted -TimeoutSec 1)) 'relaunch: no good census in time means not relaunched (reported, never assumed)'

$color = if ($script:failures) { 'Red' } else { 'Green' }
Write-Host ("{0} check(s), {1} failure(s)" -f $script:checks, $script:failures) -ForegroundColor $color
exit $script:failures
