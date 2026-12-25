[CmdletBinding(DefaultParameterSetName = 'AppX')]
Param(
    [Parameter(Mandatory, HelpMessage="Path to Terminal AppX", ParameterSetName = 'AppX')]
    [ValidateScript({Test-Path $_ -Type Leaf})]
    [string]
    $TerminalAppX,

    [Parameter(Mandatory, HelpMessage="Path to Terminal Layout Deployment", ParameterSetName='Layout')]
    [ValidateScript({Test-Path $_ -Type Container})]
    [string]
    $TerminalLayout,

    [Parameter(Mandatory, HelpMessage="Path to Xaml AppX", ParameterSetName='AppX')]
    [Parameter(Mandatory, HelpMessage="Path to Xaml AppX", ParameterSetName='Layout')]
    [ValidateScript({Test-Path $_ -Type Leaf})]
    [string]
    $XamlAppX,

    [Parameter(HelpMessage="Output Directory", ParameterSetName='AppX')]
    [Parameter(HelpMessage="Output Directory", ParameterSetName='Layout')]
    [string]
    $Destination = ".",

    [Parameter(HelpMessage="Path to makeappx.exe", ParameterSetName='AppX')]
    [Parameter(HelpMessage="Path to makeappx.exe", ParameterSetName='Layout')]
    [ValidateScript({Test-Path $_ -Type Leaf})]
    [string]
    $MakeAppxPath = "C:\Program Files (x86)\Windows Kits\10\bin\10.0.22621.0\x64\MakeAppx.exe",

    [Parameter(HelpMessage="Include the portable mode marker file by default", ParameterSetName='AppX')]
    [Parameter(HelpMessage="Include the portable mode marker file by default", ParameterSetName='Layout')]
    [switch]
    $PortableMode = $PSCmdlet.ParameterSetName -eq 'Layout',

    # Agentmaster: a folder of PDBs to put beside the binaries (release.yml passes the PUBLIC PDBs its link wrote with
    # /PDBSTRIPPED - doc/agentmaster/SYMBOLS.md). Each binary gets the PDB whose GUID and age its debug record names,
    # found anywhere under this folder; it replaces a PDB of the same name already in the folder. Empty: no PDBs added.
    [Parameter(HelpMessage="Folder of PDBs to place beside the binaries (matched by GUID + age)", ParameterSetName='AppX')]
    [Parameter(HelpMessage="Folder of PDBs to place beside the binaries (matched by GUID + age)", ParameterSetName='Layout')]
    [string]
    $SymbolsPath = '',

    # Agentmaster: the build root. A binary whose recorded PDB path lies under it is one we built, and it MUST get its
    # PDB from -SymbolsPath or no zip is made (tools\Export-AgentmasterSymbols.ps1 throws). Empty: nothing required.
    [Parameter(HelpMessage="Build root whose binaries must each get a PDB", ParameterSetName='AppX')]
    [Parameter(HelpMessage="Build root whose binaries must each get a PDB", ParameterSetName='Layout')]
    [string]
    $RequireSymbolsUnder = ''
)

$filesToRemove = @("*.xml", "*.winmd", "Appx*", "Images/*Tile*", "Images/*Logo*") # Remove from Terminal
$filesToKeep = @() # ... except for these
$filesToCopyFromXaml = @("Microsoft.UI.Xaml.dll", "Microsoft.UI.Xaml") # We don't need the .winmd

$ErrorActionPreference = 'Stop'

# Agentmaster: Windows' own tar (bsdtar, which reads and writes zip containers), never whichever tar.exe comes
# first on PATH. From a Git Bash shell that is Git's GNU tar, which cannot open an .msix (a zip): the manifest
# extraction below then fails with "AppxManifest.xml does not exist" and no zip is made (seen 2026-10-21).
# Windows before 1803 has no tar of its own; there the PATH one is the only choice.
$tarExe = Join-Path $env:SystemRoot 'System32\tar.exe'
If (-not (Test-Path -LiteralPath $tarExe)) { $tarExe = 'tar.exe' }

If ($null -Eq (Get-Item $MakeAppxPath -EA:SilentlyContinue)) {
    Write-Error "Could not find MakeAppx.exe at `"$MakeAppxPath`".`nMake sure that -MakeAppxPath points to a valid SDK."
    Exit 1
}

$tempDir = Join-Path ([System.IO.Path]::GetTempPath()) "tmp$([Convert]::ToString((Get-Random 65535),16).PadLeft(4,'0')).tmp"
New-Item -ItemType Directory -Path $tempDir | Out-Null

$XamlAppX = Get-Item $XamlAppX | Select-Object -Expand FullName

########
# Reading the AppX Manifest for preliminary info
########

If ($TerminalAppX) {
	$appxManifestPath = Join-Path $tempDir AppxManifest.xml
	& $tarExe -x -f "$TerminalAppX" -C $tempDir AppxManifest.xml
} ElseIf($TerminalLayout) {
	$appxManifestPath = Join-Path $TerminalLayout AppxManifest.xml
}
$manifest = [xml](Get-Content $appxManifestPath)
$pfn = $manifest.Package.Identity.Name
$version = $manifest.Package.Identity.Version
$architecture = $manifest.Package.Identity.ProcessorArchitecture

$distributionName = "{0}_{1}_{2}" -f ($pfn, $version, $architecture)
# Agentmaster: the zip's single wrapper folder is agentmaster-<ver> (was upstream's terminal-<ver>;
# consumers that unwrap it -- Install-Agentmaster.ps1, am-update.ps1's -Portable mode -- match BOTH
# spellings so pre-rename releases keep installing).
$terminalDir = "agentmaster-{0}" -f ($version)

########
# Unpacking Terminal and XAML
########

$terminalAppPath = Join-Path $tempdir $terminalDir

If ($TerminalAppX) {
	$TerminalAppX = Get-Item $TerminalAppX | Select-Object -Expand FullName
	New-Item -ItemType Directory -Path $terminalAppPath | Out-Null
	& $MakeAppxPath unpack /p $TerminalAppX /d $terminalAppPath /o | Out-Null
	If ($LASTEXITCODE -Ne 0) {
	    Throw "Unpacking $TerminalAppX failed"
	}
} ElseIf ($TerminalLayout) {
	Copy-Item -Recurse -Path $TerminalLayout -Destination $terminalAppPath
}

$xamlAppPath = Join-Path $tempdir "xaml"
New-Item -ItemType Directory -Path $xamlAppPath | Out-Null
& $MakeAppxPath unpack /p $XamlAppX /d $xamlAppPath /o | Out-Null
If ($LASTEXITCODE -Ne 0) {
    Throw "Unpacking $XamlAppX failed"
}

########
# Some sanity checking
########

$xamlManifest = [xml](Get-Content (Join-Path $xamlAppPath "AppxManifest.xml"))
If ($xamlManifest.Package.Identity.Name -NotLike "Microsoft.UI.Xaml*") {
    Throw "$XamlAppX is not a XAML package (instead, it looks like $($xamlManifest.Package.Identity.Name))"
}
If ($xamlManifest.Package.Identity.ProcessorArchitecture -Ne $architecture) {
    Throw "$XamlAppX is not built for $architecture (instead, it is built for $($xamlManifest.Package.Identity.ProcessorArchitecture))"
}

########
# Preparation of source files
########

$itemsToRemove = $filesToRemove | ForEach-Object {
    Get-Item (Join-Path $terminalAppPath $_) -EA:SilentlyContinue | Where-Object {
        $filesToKeep -NotContains $_.Name
    }
} | Sort-Object FullName -Unique
$itemsToRemove | Remove-Item -Recurse

$filesToCopyFromXaml | ForEach-Object {
    Get-Item (Join-Path $xamlAppPath $_)
} | Copy-Item -Recurse -Destination $terminalAppPath

########
# Resource Management
########

$finalTerminalPriFile = Join-Path $terminalAppPath "resources.pri"
& (Join-Path $PSScriptRoot "Merge-TerminalAndXamlResources.ps1") `
    -TerminalRoot $terminalAppPath `
    -XamlRoot $xamlAppPath `
    -OutputPath $finalTerminalPriFile `
    -Verbose:$Verbose | Out-Host

########
# Agentmaster: symbols
########

# Every binary we built gets its PDB beside it (doc/agentmaster/SYMBOLS.md): in a release, the PUBLIC PDB, so a stack
# trace from any install names every function; the full PDBs ship apart, in Agentmaster_<ver>_<arch>_symbols.zip.
# This runs BEFORE the manifest below is written, so .am-manifest lists the PDBs: the in-app updater and the
# installers replace them with the next version's and remove them on uninstall, like every file a release ships -
# which also lets a user extract the full PDBs over these (same names) without leaving strays behind.
# tools\Export-AgentmasterSymbols.ps1 matches each binary to its PDB by GUID + age and throws (stopping this script
# before any zip exists) when a binary built under -RequireSymbolsUnder has none.
If ($SymbolsPath) {
	& (Join-Path $PSScriptRoot "..\..\tools\Export-AgentmasterSymbols.ps1") `
		-BinaryFolder $terminalAppPath `
		-PdbSearchPath $SymbolsPath `
		-RequireUnder $RequireSymbolsUnder `
		-CopyTo $terminalAppPath
}

########
# Packaging
########

$portableModeMarkerFile = Join-Path $terminalAppPath ".portable"
If ($PortableMode) {
	"" | Out-File $portableModeMarkerFile
	# Agentmaster: stamp the build's version beside the marker. The in-app updater reads it as the
	# portable copy's CURRENT version (Updater.h CurrentInstallVersion -> <exedir>\.am-version) and
	# the in-place zip update rewrites it. ASCII so the C++ UTF-8 reader takes it verbatim.
	$version | Out-File (Join-Path $terminalAppPath ".am-version") -Encoding ascii
	# Agentmaster: ship the console launcher a second time, as agentmaster.com. In a zip there is no execution alias, so the
	# name `agentmaster` finds Agentmaster.exe, a GUI program: PowerShell and cmd.exe do not wait for one, and
	# `agentmaster sessions` printed after the prompt or, captured, nothing at all. Both look for a .com before the .exe
	# (PATHEXT's order), and the launcher runs the CLI or passes the line on to Agentmaster.exe unchanged (wt/shim.cpp,
	# CLI.md section 2a). bash and CreateProcess callers still find the .exe, which waits for the CLI itself (CliDispatch.h).
	# Before the manifest, so that updates and uninstalls know the name.
	$launcher = @("wtd.exe", "wt.exe") | ForEach-Object { Join-Path $terminalAppPath $_ } | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
	If ($launcher) {
		Copy-Item -LiteralPath $launcher -Destination (Join-Path $terminalAppPath "agentmaster.com") -Force
	} Else {
		Write-Warning "No console launcher (wtd.exe or wt.exe) in $terminalAppPath, so this zip has no agentmaster.com: 'agentmaster <verb>' prints nothing in PowerShell."
	}
	# Agentmaster: ship the MANIFEST - the top-level names this distribution ships. The updaters and
	# uninstallers (am-update.ps1, Install-Agentmaster.ps1, PortableInstall.h) replace and remove ONLY
	# these names, so the files a user keeps in the same folder survive an update or an uninstall; its
	# presence also tells the installers that this build knows the all-users install (install.path =
	# machine). Written last, so it lists the marker and the stamp too; ASCII, one name per line.
	$manifestLines = @("# Agentmaster portable distribution manifest - the top-level names this build ships.", ".am-manifest")
	$manifestLines += Get-ChildItem -LiteralPath $terminalAppPath -Force | ForEach-Object { $_.Name } | Where-Object { $_ -ne ".am-manifest" } | Sort-Object
	$manifestLines | Out-File (Join-Path $terminalAppPath ".am-manifest") -Encoding ascii
}

If ($PSCmdlet.ParameterSetName -Eq "AppX") {
	# We only produce a ZIP when we're combining two AppX directories.
	New-Item -ItemType Directory -Path $Destination -ErrorAction:SilentlyContinue | Out-Null
	$outputZip = (Join-Path $Destination ("{0}.zip" -f ($distributionName)))
	& $tarExe -c --format=zip -f $outputZip -C $tempDir $terminalDir
	Remove-Item -Recurse -Force $tempDir -EA:SilentlyContinue
	Get-Item $outputZip
} ElseIf ($PSCmdlet.ParameterSetName -Eq "Layout") {
	Get-Item $terminalAppPath
}
