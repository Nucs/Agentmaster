<#
.SYNOPSIS
    Runs the composition-tree probe (probe.exe, README.md) once per variant, one process each, appending every result line
    to one report, then writes a done marker.

.DESCRIPTION
    Meant to be started hidden in a claude-fleet desktop (Start-Process powershell -File matrix.ps1 ...) and polled for the
    done marker. The variants are ONE string: `powershell -File` binds a comma list or an array to a [string[]] parameter as
    its first element only, which silently ran just the first variant.

.PARAMETER Cards
    Diff cards per run.
.PARAMETER Rows
    Lines per card.
.PARAMETER Report
    The report file every run appends to.
.PARAMETER Variants
    The variants, separated by ';', each "label|flags" (flags space-separated, may be empty), e.g.
    "base|;comp-card|--comp-card;collapsed|--collapsed".
.PARAMETER ProbeExe
    The probe to run.
.OUTPUTS
    Nothing; <Report>.done holds "done" at the end. A run that does not end within 30 minutes is killed and noted in the
    report.
#>
param(
    [int]$Cards = 200,
    [int]$Rows = 60,
    [string]$Report = 'C:\probe\matrix.txt',
    [string]$Variants = 'base|;comp-card|--comp-card;comp-chunk|--comp-chunk;no-selection|--no-selection;collapsed|--collapsed;one-text|--one-text;comp-card+no-sel|--comp-card --no-selection',
    [string]$ProbeExe = 'C:\probe\probe.exe'
)
Remove-Item -Force -ErrorAction SilentlyContinue "$Report.done"
foreach ($v in ($Variants -split ';' | Where-Object { $_.Trim() })) {
    $label, $flags = $v.Trim() -split '\|', 2
    $argList = @('--label', "$label-$Cards`x$Rows", '--cards', "$Cards", '--rows', "$Rows", '--report', $Report)
    if ($flags) { $argList += ($flags -split ' ' | Where-Object { $_ }) }
    $p = Start-Process $ProbeExe -ArgumentList $argList -PassThru
    if (-not $p.WaitForExit(1800000)) {
        Stop-Process -Id $p.Id -Force
        Add-Content $Report "$label-$Cards`x$Rows   KILLED after 30 minutes"
    }
    Start-Sleep -Seconds 2
}
Set-Content "$Report.done" 'done'
