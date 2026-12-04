# SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
# SPDX-License-Identifier: AGPL-3.0-or-later

#Requires -Version 7
<#
.SYNOPSIS
  Switch an installed Agentmaster package to a freshly built layout folder with only seconds of
  downtime: the swap half of the "hot build".

.DESCRIPTION
  An Agentmaster install on this machine is a LOOSE, development-mode registration of a package
  layout folder (Get-AppxPackage's InstallLocation). The running app locks that folder: its
  loaded images can't be overwritten and MakePri can't replace its memory-mapped resources.pri.
  Rebuilding INTO it therefore requires closing the app for the whole build, which is 15-30
  minutes when a header change forces a clean rebuild.

  The hot build avoids that. Build into a DIFFERENT layout folder while the app keeps running
  (tools\Build-Agentmaster.ps1 -LayoutDir <other folder>), then run this script to swap:

    1. validate  - the layout's AppxManifest.xml names the SAME package (a dev layout can never
                   be registered over the release family or vice versa), every icon file it names
                   is present (a layout without Images\ runs fine but has a BLANK taskbar and Start
                   icon), it isn't the folder the package already runs from, and the registered
                   package is a loose registration (an INSTALLED one is refused unless
                   -ReplaceInstalledPackage names its way back, see below);
    2. stamp     - write a version newer than the registered one into the layout's manifest
                   (development-mode re-registration refuses anything not newer; the build
                   itself always emits 0.0.1.0);
    3. stop      - take the PROFILE LOCK (see below), then end the running GUI process(es) from the
                   OLD folder, and ONLY the GUI, and wait (-StopTimeoutSec) until they have left the
                   process list: one that never does is stuck (see "A stop that does not take");
    4. drain     - wait for the old folder's OpenConsole.exe ConPTY hosts to exit on their own
                   (each is a process of the OLD package, so the register can't succeed before
                   they are gone); skipped behind a stuck GUI, whose hosts cannot drain;
    4a. CLI      - end the CLI calls still running from the old folder 5 s after the drain (see
                   "What else holds the package");
    4b. remove   - ONLY with -ReplaceInstalledPackage, when the package is an INSTALLED one (see
                   below): Remove-AppxPackage the installed package, for this user only;
    5. register  - Add-AppxPackage -Register the new layout, which moves InstallLocation to it,
                   retried while Windows still reports the old package in use (0x80073D02), each
                   retry line naming what still holds it, then once with -ForceApplicationShutdown
                   (from the first attempt behind a stuck GUI);
    6. launch    - let the profile lock go, start the app by AUMID and wait for its new GUI process.

  The downtime is steps 3-6, typically a few seconds plus the app's own window restore. It grows
  with the number of tabs whose claude was running, because every host must end its tab's claude
  before it exits (about 1.5 minutes for 72 live hosts on a loaded machine, 2026-10-01).

  An INSTALLED package is different: the signed MSIX of a GitHub release, which Get-AppxPackage
  reports with IsDevelopmentMode False (SignatureKind Developer; a loose registration reads True /
  None). Windows registers no loose layout over an installed package of the same family:
  Add-AppxPackage -Register fails with 0x80073CFB, "The current user has already installed a
  packaged version of this app. An unpackaged version cannot replace this." (measured 2026-10-24:
  that swap stopped production, was refused at its register and relaunched the old version, and
  every turn it had cut off was lost for nothing). So step 1 refuses an installed package, before
  anything is stopped, unless -ReplaceInstalledPackage is given. With it, step 4b removes the
  installed package between the drain and the register, and -RollbackBundle names the bundle that
  brings it back.

  Rollback: the old folder is left untouched. When anything fails after the stop - a register
  that still fails after its retries, the removal, even the drain's process census (a WMI "Call
  cancelled" there on 2026-10-21 ended the script with production stopped and nothing relaunched;
  the census is native now, see "What else holds the package") -
  the script brings the old version back up before it rethrows: it relaunches the still registered
  OLD version, or, when step 4b already removed the installed package, reinstalls -RollbackBundle
  and starts that. A failed swap costs a restart, never an outage (unless that reinstall fails too:
  the script then prints the commands to run by hand). To undo a successful swap later, run this
  script again with -LayoutDir pointing at the old folder; it gets the next version number, just
  like any other swap. An installed package's folder cannot be registered again (Windows removes
  it with the package), so after a -ReplaceInstalledPackage swap the undo is another loose layout,
  or a reinstall of the bundle once the loose registration is removed (Install-Agentmaster.ps1
  does that).

  The profile lock: from just before the stop until step 6 (or the rollback's relaunch), the script
  holds open the app's own one-instance-per-profile mutexes for the profile a launch of this package
  opens: Global\Agentmaster.profile.<hash> and Local\Agentmaster.profile.<hash> (ProfileBootstrap.h,
  ProfileMutexNamesFor; Resolve-LaunchProfileDir and Get-ProfileLockNames compute the same folder and
  names). Without it, a launch made during the swap starts the OLD version, which is still the
  registered one, and that process keeps the package in use until the register gives up. On
  2026-12-03 an `amb install` stopped production at 19:10:46, and a taskbar click at 19:11:08 started
  0.8.0.19 again from the old folder. The register was refused 13 times over two minutes
  (0x80073D02), the swap rolled back, the five turns its stop had cut off were cut for nothing, and
  the build was not installed. With the lock held, such a launch finds its profile taken and exits at
  the app's guard before it touches any state (builds from 2026-11-23 on; an older build asks
  "Continue anyway?" there instead). The guard asks only whether the NAME exists, never who owns it,
  so an open handle is the whole lock: nothing is waited on or owned. The handles are opened while the
  old version still runs and holds the same names, so the names never stop existing. Such a launch is
  closed at once (Close-LaunchDuringSwap): until it ends it is a process of the old package, and an
  interactive one first waits on its "Agentmaster is already running" box, which would keep the
  register refused for as long as nobody answered it. When no name of the lock could be held, a
  launch during the swap may own the profile. It is never stopped then, and the swap rolls back at
  once rather than retry a register that cannot succeed. Every way out lets the lock go before
  anything is launched, because a lock left held would turn the new version (or the rolled-back old
  one) away at its own guard. A rollback never relaunches the old version while one of its app
  processes already runs from the old folder: on 2026-12-03 that relaunch was handed to the instance
  the click had started, which opened an extra window. tools\tests\Test-SwapProfileLock.ps1 tests the
  lock's functions; the m5 harness pins the same names on the app's side.

  A stop that does not take: on 2026-11-07 (doc/agentmaster/UI_THREAD.md section 16e) the stopped GUI
  stayed mid-exit for 22 minutes, with one thread left and every handle open. Its 48 ConPTY hosts
  never saw their pipes break and never drained, the register was refused 12 times, and the
  rollback's relaunch started no process: production stayed down while the transcript said
  "rollback: relaunching". What recovered it by hand was a register with -ForceApplicationShutdown,
  which ended the stuck process and the package's whole process tree (the hosts with their
  clients, so no orphan was left). So after the stop the swap waits up to -StopTimeoutSec (90 s)
  for every stopped GUI to leave the process list (matched by process id AND start time, so a
  reused id never reads as the stopped one). One still listed is stuck: the drain is skipped (its
  hosts cannot drain) and the register runs with -ForceApplicationShutdown from the first attempt.
  A normal swap still drains and retries as before, and when its retries run out with the package
  still in use, one forced attempt replaces the rollback (the stop has already cut every turn, so
  a rollback would only cost a second stop later). A launch during the swap that may own the
  profile (no lock held) never gets that far: it ends the swap first. And a rollback's relaunch
  counts only when a process of it is still up 10 s after it started; otherwise the script prints
  "ROLLBACK FAILED", which install-build.ps1 reports as "LOOK AT THE INSTANCE NOW".
  tools\tests\Test-SwapStuckStop.ps1 tests these functions.

  What else holds the package (2026-12-04): Windows refuses the register while ANY process runs as
  the old package. Only the GUI, its ConPTY hosts and the processes started from the package folder
  run as it; claude.exe, the shells and MCP servers never do. Besides the GUI and its hosts:
    - CLI calls. `agentmaster ...` runs the alias's console launcher wtd.exe, which runs
      agentmaster-cli.exe, both from the package folder and both as the package. The swap does not
      stop them with the GUI, and a long one (`show --wait`; a `sessions --json --archived` ran over
      25 s) kept the register refused for its whole retry window. So step 4a ends wtd.exe,
      agentmaster-cli.exe and elevate-shim.exe still running from the old folder 5 s after the drain
      (a quick call in flight finishes normally), and every register attempt ends one started since;
      they only read, and the instance they read is going down. One that runs with administrator
      rights refuses: it is named, and the forced attempt ends it.
    - A COM surrogate. Explorer's folder right-click handler runs in a dllhost.exe from System32 as
      the package; it ended within 5 s of the last right-click, so the retries wait it out. Each retry
      line names what still holds the package: the old folder's processes, then the holders outside
      it, found by their package.
  Every process listing is native (Get-ProcessCensus: a Toolhelp snapshot, each process's path,
  start time and package): a WMI listing has no time limit, and one that hung after the stop would
  have hung the swap with production down. Native, a listing takes ~100 ms against WMI's ~800 ms.
  tools\tests\Test-SwapPackageHolders.ps1 tests these functions.

  The caller must hold the build-launch mutex (tools\am-lock.sh) around build + swap. This script
  doesn't take it, so a caller can hold one lock across both halves.

.PARAMETER LayoutDir
  The freshly built package layout folder to switch to (it must contain AppxManifest.xml).
  Normally the folder you passed to Build-Agentmaster.ps1 -LayoutDir. A relative path is resolved
  against the current PowerShell location.

.PARAMETER PackageName
  Which installed identity to swap: 'Agentmaster' (release, the default) or 'AgentmasterDev'.
  Must match the Identity Name inside the layout's manifest; a mismatch is refused.

.PARAMETER Version
  The version to stamp and register. Default: the registered version with its revision (4th
  component) incremented, so 0.6.8.11 becomes 0.6.8.12. Keeping Major.Minor.Build unchanged
  matters because the in-app updater compares those three components against GitHub releases.
  An explicit value must be greater than the registered version.

.PARAMETER DrainTimeoutSec
  How long to wait (default 120) for the old folder's OpenConsole.exe hosts to exit after the GUI
  stops. Each host ends its own clients and exits by itself. They are NEVER killed, because
  killing a host skips its CTRL_CLOSE broadcast and leaves that tab's pwsh + claude.exe running
  forever on a dead console (doc/agentmaster/OBSERVER.md section 13a).
  The drain has to finish before the register can: every host is a process of the OLD package,
  and Add-AppxPackage refuses to re-register a package while any of its processes runs
  (0x80073D02, "the following apps need to be closed"). A small workspace drains in seconds
  (11.7 s for 3 windows, 2026-09-26), but the time grows with the number of live tabs and the
  machine's load. On 2026-10-01, 72 hosts were still alive at 31.6 s and all were gone by about
  87 s; the old 30 s default sent the register into that refusal and the swap rolled back. When
  this timeout passes, the script still goes on to the register, whose retry window
  (-RegisterRetrySec) covers the stragglers.

.PARAMETER RegisterRetrySec
  How long (default 120) to keep retrying the register while Windows reports the OLD package
  still in use (0x80073D02: a ConPTY host, or another process of the old package, is still
  exiting). Counted from the first register attempt, retried every 3 seconds. When this window
  runs out with the package still in use, ONE more attempt is made with -ForceApplicationShutdown,
  which ends whatever still holds the old package (see "A stop that does not take"); any other
  register failure, or that forced attempt failing, rolls back. 0 disables the retry.

.PARAMETER StopTimeoutSec
  How long (default 90, 5-600) a stopped GUI may stay in the process list before it counts as
  STUCK mid-exit (see "A stop that does not take"). A stuck one makes the swap skip the drain and
  register with -ForceApplicationShutdown at once. A normal stop leaves the list within a second,
  so this costs a normal swap nothing.

.PARAMETER LaunchTimeoutSec
  How long to wait (default 60) for the new GUI process to appear after the AUMID launch. It
  only affects reporting: the app has been launched either way.

.PARAMETER NoLaunch
  Register the new layout but don't start the app. The downtime then lasts until someone starts
  it. A rollback then starts nothing either (a reinstall of -RollbackBundle still runs).

.PARAMETER ReplaceInstalledPackage
  Allow the swap when the registered package is an INSTALLED one (IsDevelopmentMode False: the
  signed MSIX of a GitHub release), by removing it in step 4b, after the drain and before the
  register. Without this switch such a package is refused in step 1, before anything is stopped,
  because Windows would refuse the register (0x80073CFB) only after the stop had cut off every
  running turn. Removing the package for this user needs no administrator rights and loses no
  state: Agentmaster keeps everything in its profile folder, and the package's own LocalState and
  RoamingState are empty (checked 2026-10-24). It does drop what Windows ties to the installed
  package: pins of the app to Start or the taskbar may have to be made again. Ignored, with a
  note, when the package is a development registration (the register updates that in place).

.PARAMETER RollbackBundle
  Required with -ReplaceInstalledPackage when the package is installed: the .msixbundle (or .msix)
  of the INSTALLED version, for example the release's Agentmaster_<version>.msixbundle that
  Install-Agentmaster.ps1 leaves in %TEMP%\Agentmaster-install. Once step 4b has removed the
  installed package, it is the only way back to that version, so step 1 checks it before anything
  is stopped: the file exists, its signature is valid and its signer trusted on this machine
  (Get-AuthenticodeSignature reads Valid; Add-AppxPackage refuses anything else), and its manifest
  names the same package at the installed version. Any failure after the removal reinstalls it
  (Add-AppxPackage -Path) and starts it.

.PARAMETER InjectFailureAfterStop
  FOR TESTS ONLY: fail on purpose right after the drain, with the old version stopped and the new one not yet
  registered, so the rollback runs exactly as it would for a real failure there (the old version is relaunched, then
  the script throws). The build server's `amb install --inject-failure after-stop` uses it to prove that a failed
  install brings the old version back (buildserver/DESIGN.md section 13, P4's done-when). It costs a full stop and
  restart of the instance, every claude it hosts included, and changes nothing else.

.OUTPUTS
  PSCustomObject with Package, OldVersion, OldLocation, NewVersion, NewLocation, StoppedPids,
  DrainSeconds, HostsLeft (old OpenConsole hosts still alive when the drain ended),
  RegisterSeconds (including any in-use retries), RegisterAttempts, NewPid (0 when not launched
  or not seen within LaunchTimeoutSec), DowntimeSeconds (from the GUI stop until the new GUI
  process started; null when unknown), RemovedPackage (the installed package step 4b removed, ''
  when none), RemoveSeconds, ProfileLock (the profile folder whose lock the swap held, '' when it
  held none), LaunchesClosed (each launch made during the swap that the lock turned away and the
  swap closed, as Name#pid@HH:mm:ss), StuckPids (stopped GUIs still listed -StopTimeoutSec after
  the stop; empty normally), ForcedRegister (whether the register that went through used
  -ForceApplicationShutdown) and CliCallsEnded (each CLI call still running from the old folder that
  step 4a or a register attempt ended, as Name#pid@HH:mm:ss). A failed swap throws instead of returning this object; its
  rollback is in the printed lines ("rollback: ...", or "ROLLBACK FAILED" with the commands).

.EXAMPLE
  # The whole hot deploy of the release package (hold the mutex around both lines):
  .\tools\Build-Agentmaster.ps1 -NoRestore -Configuration Release -ReleaseIdentity `
      -LayoutDir Q:\agentmaster-layouts\Release-B
  .\tools\Swap-AgentmasterLayout.ps1 -LayoutDir Q:\agentmaster-layouts\Release-B

.EXAMPLE
  # Dry run: resolve and validate everything, print what would happen, change nothing.
  .\tools\Swap-AgentmasterLayout.ps1 -LayoutDir Q:\agentmaster-layouts\Release-B -WhatIf

.EXAMPLE
  # The same hot deploy for the DEV identity (slots Q:\agentmaster-layouts\Debug and Debug-B): a Debug
  # build WITHOUT -ReleaseIdentity into the slot dev does not run from, then the swap with
  # -PackageName. Run it from a shell outside dev (the self-hosting guard refuses otherwise).
  # First run, 2026-10-05: 42 tabs, 16 live claudes, 8.2 s of downtime.
  .\tools\Build-Agentmaster.ps1 -NoRestore -LayoutDir Q:\agentmaster-layouts\Debug-B
  .\tools\Swap-AgentmasterLayout.ps1 -LayoutDir Q:\agentmaster-layouts\Debug-B -PackageName AgentmasterDev

.EXAMPLE
  # Production runs the INSTALLED MSIX of a GitHub release (IsDevelopmentMode False): move it to a
  # loose layout, with the bundle of the installed version as the way back.
  .\tools\Swap-AgentmasterLayout.ps1 -LayoutDir Q:\agentmaster-layouts\Release -ReplaceInstalledPackage `
      -RollbackBundle "$env:TEMP\Agentmaster-install\Agentmaster_0.8.0.0.msixbundle"

.NOTES
  Throws (exit code 1 when run as a script) when:
    - the layout folder or its AppxManifest.xml is missing, or the manifest can't be parsed;
    - the manifest's Identity Name differs from -PackageName;
    - an image the manifest names (Images\X.png) is missing from the layout, both as that file and
      as every resource variant (X.scale-200.png, ...): registering it would leave Agentmaster with
      a blank taskbar and Start icon;
    - -LayoutDir is the folder the package is already registered from (nothing to swap to);
    - the requested/derived version isn't newer than the registered one (or the revision would
      overflow 65535);
    - the calling process runs INSIDE the instance being stopped (see the self-hosting guard
      below). Run the swap from a shell outside it: the other identity's app, Windows Terminal,
      or a plain console;
    - the registered package is an INSTALLED one (IsDevelopmentMode False) and
      -ReplaceInstalledPackage is not given; or it is given and -RollbackBundle is missing, has no
      valid trusted signature, or names another package or version than the installed one;
    - Add-AppxPackage -Register fails with anything other than "package in use", or the forced
      attempt after -RegisterRetrySec still fails. The old version is brought back first (see
      Rollback), then the error is rethrown;
    - anything else fails between the stop and the end of the register (the drain, step 4b's
      removal): the same rollback runs first, then the error is rethrown;
    - an app process that the swap did not stop runs from the old folder during the drain, the
      removal or the register (a launch made during the swap) while no name of the profile lock is
      held: the same rollback runs first, without a relaunch (that launch already runs), then it
      throws;
    - -InjectFailureAfterStop is given (a test): after the stop and the drain, the same rollback runs,
      then the injected error is thrown.
#>
[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)][string]$LayoutDir,
    [ValidateSet('Agentmaster', 'AgentmasterDev')][string]$PackageName = 'Agentmaster',
    [version]$Version,
    [ValidateRange(0, 600)][int]$DrainTimeoutSec = 120,
    [ValidateRange(0, 600)][int]$RegisterRetrySec = 120,
    [ValidateRange(5, 600)][int]$StopTimeoutSec = 90,
    [ValidateRange(1, 600)][int]$LaunchTimeoutSec = 60,
    [switch]$NoLaunch,
    [switch]$ReplaceInstalledPackage,
    [string]$RollbackBundle,
    [switch]$InjectFailureAfterStop
)

$ErrorActionPreference = 'Stop'

<#
.SYNOPSIS
  Writes one timestamped progress line.
.PARAMETER Message
  The text to print after the [HH:mm:ss.fff] stamp.
#>
function Write-Step([string]$Message) {
    Write-Host ('[{0:HH:mm:ss.fff}] {1}' -f (Get-Date), $Message)
}

<#
.SYNOPSIS
  Compiles the native census's type (AgentmasterSwap.ProcessCensus), once per PowerShell session.
.DESCRIPTION
  install-build.ps1 runs this script in its own process, and a second Add-Type of a loaded type would fail, hence the
  guard. install-build.ps1 has a twin, AmbInstall.ProcessCensus, in a namespace of its own (so neither script ever
  runs the other's copy): keep the two in step.
.NOTES
  Throws when the type cannot be compiled.
#>
function Initialize-ProcessCensus {
    if (-not ('AgentmasterSwap.ProcessCensus' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;

namespace AgentmasterSwap
{
    /// <summary>One process of a census: what the swap reads, under the names Win32_Process gives it, plus the package
    /// the process runs as.</summary>
    public sealed class ProcessRow
    {
        /// <summary>The process id.</summary>
        public int ProcessId;
        /// <summary>The id of the process that created it. Windows reuses ids: the parent may have ended and its id gone
        /// to a newer process, so a "parent" that started after this process is not its parent.</summary>
        public int ParentProcessId;
        /// <summary>The image's file name (Agentmaster.exe), as Toolhelp and Win32_Process.Name give it.</summary>
        public string Name;
        /// <summary>The image's full Win32 path; null when the process could not be opened or ended meanwhile.</summary>
        public string ExecutablePath;
        /// <summary>When the process started, in local time (as Win32_Process.CreationDate); null when it could not be
        /// opened. Exact to the 100 ns the kernel keeps, so two reads of one process compare equal.</summary>
        public DateTime? CreationDate;
        /// <summary>The package the process runs as (Agentmaster_0.8.0.19_x64__56k4f06dsfp9r); null for a process with
        /// no package, or one that could not be opened.</summary>
        public string PackageFullName;
    }

    /// <summary>A process census without WMI: a Toolhelp snapshot, then each process opened with
    /// PROCESS_QUERY_LIMITED_INFORMATION (granted for most processes, elevated ones of the same user included).</summary>
    public static class ProcessCensus
    {
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct PROCESSENTRY32W
        {
            public uint dwSize;
            public uint cntUsage;
            public uint th32ProcessID;
            public IntPtr th32DefaultHeapID;
            public uint th32ModuleID;
            public uint cntThreads;
            public uint th32ParentProcessID;
            public int pcPriClassBase;
            public uint dwFlags;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
            public string szExeFile;
        }

        private const uint TH32CS_SNAPPROCESS = 0x2;
        private const uint PROCESS_QUERY_LIMITED_INFORMATION = 0x1000;
        private const int ERROR_INSUFFICIENT_BUFFER = 122;

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint processId);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Process32FirstW(IntPtr snapshot, ref PROCESSENTRY32W entry);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Process32NextW(IntPtr snapshot, ref PROCESSENTRY32W entry);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr OpenProcess(uint access, bool inherit, uint processId);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool QueryFullProcessImageNameW(IntPtr process, uint flags, StringBuilder name, ref uint size);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetProcessTimes(IntPtr process, out long creation, out long exit, out long kernel, out long user);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
        private static extern int GetPackageFullName(IntPtr process, ref uint length, StringBuilder name);
        [DllImport("kernel32.dll")]
        private static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr security, uint disposition, uint flags, IntPtr template);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern uint GetFinalPathNameByHandleW(IntPtr handle, StringBuilder path, uint size, uint flags);

        /// <summary>A folder's final path: junctions, symbolic links and substituted drives resolved, the way the kernel
        /// names the image of a process started from it. ExecutablePath is that kernel name (QueryFullProcessImageNameW),
        /// where WMI gave the path the process was started by: measured 2026-12-04, a process started through a junction
        /// read "...\Catalog\current\catalog.exe" in WMI and "...\Catalog\versions\...\catalog.exe" here. A folder test
        /// that compares with both spellings finds the process either way.</summary>
        /// <param name="folder">The folder, as spelled.</param>
        /// <returns>The final path without the \\?\ prefix (\\?\UNC\ back to \\), or null when the folder cannot be
        /// opened (missing, or no right to it).</returns>
        public static string FinalPath(string folder)
        {
            // No access right is needed to read a name; FILE_FLAG_BACKUP_SEMANTICS (0x02000000) opens a directory, and
            // every share flag (7) keeps the open from ever getting in anyone's way.
            IntPtr handle = CreateFileW(folder, 0, 7, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0x02000000, IntPtr.Zero);
            if (handle == new IntPtr(-1)) { return null; }
            try
            {
                var path = new StringBuilder(32768);
                // 0 = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS: a drive-letter path.
                uint length = GetFinalPathNameByHandleW(handle, path, (uint)path.Capacity, 0);
                if (length == 0 || length >= path.Capacity) { return null; }
                string final = path.ToString();
                if (final.StartsWith(@"\\?\UNC\", StringComparison.Ordinal)) { return @"\\" + final.Substring(8); }
                if (final.StartsWith(@"\\?\", StringComparison.Ordinal)) { return final.Substring(4); }
                return final;
            }
            finally { CloseHandle(handle); }
        }

        /// <summary>Takes the census.</summary>
        /// <returns>Every process the snapshot lists (the System Idle Process, id 0, included). A process that cannot be
        /// opened keeps its id, parent and name, with the other fields null.</returns>
        /// <exception cref="Win32Exception">The snapshot could not be taken.</exception>
        public static List<ProcessRow> Take()
        {
            var rows = new List<ProcessRow>();
            IntPtr snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snapshot == new IntPtr(-1)) { throw new Win32Exception(); }
            try
            {
                var entry = new PROCESSENTRY32W();
                entry.dwSize = (uint)Marshal.SizeOf(typeof(PROCESSENTRY32W));
                if (!Process32FirstW(snapshot, ref entry)) { return rows; }
                // One buffer for every path: a census allocates no 32K buffer per process.
                var path = new StringBuilder(1024);
                do
                {
                    var row = new ProcessRow
                    {
                        ProcessId = (int)entry.th32ProcessID,
                        ParentProcessId = (int)entry.th32ParentProcessID,
                        Name = entry.szExeFile,
                    };
                    IntPtr process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, entry.th32ProcessID);
                    if (process != IntPtr.Zero)
                    {
                        try { Describe(process, row, path); }
                        finally { CloseHandle(process); }
                    }
                    rows.Add(row);
                } while (Process32NextW(snapshot, ref entry));
            }
            finally { CloseHandle(snapshot); }
            return rows;
        }

        /// <summary>Fills a row's path, start time and package from an open process; a value that cannot be read stays
        /// null (the process may be ending).</summary>
        /// <param name="process">A handle with PROCESS_QUERY_LIMITED_INFORMATION.</param>
        /// <param name="row">The row to fill.</param>
        /// <param name="path">The census's reusable path buffer.</param>
        private static void Describe(IntPtr process, ProcessRow row, StringBuilder path)
        {
            path.Clear();
            uint size = (uint)path.Capacity;
            if (QueryFullProcessImageNameW(process, 0, path, ref size)) { row.ExecutablePath = path.ToString(); }
            else if (Marshal.GetLastWin32Error() == ERROR_INSUFFICIENT_BUFFER)
            {
                // A path past 1024 characters (an extended-length one): the longest Windows has.
                var longPath = new StringBuilder(32768);
                size = (uint)longPath.Capacity;
                if (QueryFullProcessImageNameW(process, 0, longPath, ref size)) { row.ExecutablePath = longPath.ToString(); }
            }
            long creation, exit, kernel, user;
            if (GetProcessTimes(process, out creation, out exit, out kernel, out user)) { row.CreationDate = DateTime.FromFileTime(creation); }
            // The length first: a process without a package answers APPMODEL_ERROR_NO_PACKAGE and stays null.
            uint length = 0;
            if (GetPackageFullName(process, ref length, null) == ERROR_INSUFFICIENT_BUFFER && length > 0)
            {
                var name = new StringBuilder((int)length);
                if (GetPackageFullName(process, ref length, name) == 0) { row.PackageFullName = name.ToString(); }
            }
        }
    }
}
'@
    }
}

<#
.SYNOPSIS
  Every process on the PC, read natively (a Toolhelp snapshot), never through WMI.
.DESCRIPTION
  The swap lists processes at the stop, every 250 ms of the drain, before every register attempt and in the rollback,
  most of it while the old version is STOPPED. A WMI listing (Get-CimInstance Win32_Process) has no time limit, so a
  WMI service that hangs instead of failing would hang the swap with production down; a WMI failure has happened
  mid-swap already (a "Call cancelled", 2026-10-21, Get-ProcessUnderOrNull). This census never calls WMI: one
  CreateToolhelp32Snapshot, then each process opened with limited query rights for its path, start time and package.
  Measured 2026-12-04 on 662 processes: ~100 ms against WMI's ~800 ms, and 497 paths read against WMI's 469.
  Each row carries the fields the swap reads from Win32_Process, under the same names (ProcessId, ParentProcessId,
  Name, ExecutablePath, CreationDate), so every caller reads it as before, plus PackageFullName: the package the
  process runs as, which names the old package's holders outside the old folder (Get-HoldersOutsideOrNull).
  ExecutablePath is the kernel's name for the image (links resolved), where WMI's was the path the process was started
  by: compare it with a folder only through Get-FolderPrefixes, which spells the folder both ways.
.OUTPUTS
  AgentmasterSwap.ProcessRow objects, one per process the snapshot lists. ExecutablePath, CreationDate and
  PackageFullName are $null for a process that cannot be opened (protected, another session's) or ended meanwhile.
.NOTES
  Throws when the type cannot be compiled or the snapshot cannot be taken. Get-ProcessUnderOrNull turns that into a
  failed census during the swap; before the stop it ends the swap with nothing stopped.
#>
function Get-ProcessCensus {
    Initialize-ProcessCensus
    [AgentmasterSwap.ProcessCensus]::Take()
}

<#
.SYNOPSIS
  The prefixes a process's ExecutablePath must start with to lie under a folder: the folder as spelled, and its final
  path when that differs.
.DESCRIPTION
  The census reads the kernel's name for an image, links resolved (ProcessCensus.FinalPath has the measurement), so a
  layout folder reached through a junction, a symbolic link or a substituted drive must be compared in its resolved
  spelling too, or the GUI started from it would not be found (and never stopped). Each prefix ends in '\', so
  ...\Release never matches ...\Release-B.
.PARAMETER Folder
  The folder.
.OUTPUTS
  [string] one or two prefixes, distinct ignoring case, written to the pipeline one by one (so @(...) around a call
  counts them, and Test-PathUnder's [string[]] parameter takes either).
.NOTES
  Throws when the census's type cannot be compiled. A folder that cannot be opened gets its spelled prefix alone.
#>
function Get-FolderPrefixes([string]$Folder) {
    Initialize-ProcessCensus
    $spelled = $Folder.TrimEnd('\') + '\'
    $spelled
    $final = [AgentmasterSwap.ProcessCensus]::FinalPath($Folder)
    if ($final) {
        $final = $final.TrimEnd('\') + '\'
        if (-not $final.Equals($spelled, [StringComparison]::OrdinalIgnoreCase)) { $final }
    }
}

<#
.SYNOPSIS
  Whether a path starts with one of a folder's prefixes (Get-FolderPrefixes), ignoring case.
.PARAMETER Path
  The path ($null or empty: never under).
.PARAMETER Prefixes
  The folder's prefixes.
.OUTPUTS
  [bool]
.NOTES
  Never throws.
#>
function Test-PathUnder([string]$Path, [string[]]$Prefixes) {
    if (-not $Path) { return $false }
    foreach ($p in $Prefixes) { if ($Path.StartsWith($p, [StringComparison]::OrdinalIgnoreCase)) { return $true } }
    return $false
}

<#
.SYNOPSIS
  Lists processes whose image lives under a folder, optionally filtered by image name.
.PARAMETER Folder
  Absolute folder path. Matched in its spelling and its final one (Get-FolderPrefixes), each a prefix plus a trailing
  backslash, so ...\Release never matches ...\Release-B.
.PARAMETER Names
  Image names to keep (e.g. 'OpenConsole.exe'). Empty means any image.
.OUTPUTS
  AgentmasterSwap.ProcessRow objects (Get-ProcessCensus), with Win32_Process's field names. Processes whose
  ExecutablePath can't be read (another user's, protected) are skipped. They can't be ours.
.NOTES
  Throws as Get-ProcessCensus does.
#>
function Get-ProcessUnder([string]$Folder, [string[]]$Names) {
    $prefixes = @(Get-FolderPrefixes $Folder)
    Get-ProcessCensus | Where-Object {
        (Test-PathUnder $_.ExecutablePath $prefixes) -and (-not $Names -or $Names -contains $_.Name)
    }
}

<#
.SYNOPSIS
  Tells whether a failed Add-AppxPackage means "the package is still in use". That is the one
  register failure worth waiting out, because it clears by itself as the old package's last
  processes (its draining ConPTY hosts) exit. Every other failure is final.
.PARAMETER ErrorRecord
  The ErrorRecord caught from Add-AppxPackage.
.OUTPUTS
  $true for HRESULT 0x80073D02 (ERROR_PACKAGES_IN_USE), $false for anything else. The message is
  checked as well as the HResult: the deployment error always prints the code in its text, while
  the HResult is only as reliable as the PowerShell hosting of the Appx module that raised it.
  (Under PowerShell 7, which this script requires, the literal 0x80073D02 is the Int32
  -2147009278, the same signed value Exception.HResult holds.)
#>
function Test-PackageInUseError([System.Management.Automation.ErrorRecord]$ErrorRecord) {
    return ($ErrorRecord.Exception.HResult -eq 0x80073D02) -or
        ($ErrorRecord.Exception.Message -match '0x80073D02')
}

<#
.SYNOPSIS
  Get-ProcessUnder for the process censuses that run while the old version is STOPPED: a failed
  query comes back as $null ("unknown") instead of a throw.
.DESCRIPTION
  On 2026-10-21 23:28 the drain's census (then WMI's Get-CimInstance Win32_Process) threw a "Call
  cancelled" 17 s after the GUI stop. Under $ErrorActionPreference = 'Stop' that ended the script
  before its register, so nothing relaunched production and it stayed down for 12 minutes. The
  census no longer calls WMI (Get-ProcessCensus), but a snapshot can still fail. A census only
  measures progress (the drain waits on it; the register retry and the launch wait report it), so a
  failed reading is simply taken again by the caller's loop. Each failure prints one line, which
  also tells the reader that the census, not the swap, had trouble.
.PARAMETER Folder
  Passed on to Get-ProcessUnder.
.PARAMETER Names
  Passed on to Get-ProcessUnder.
.PARAMETER What
  Which census this is, for the printed line ('drain', 'register retry', ...).
.OUTPUTS
  The matching Win32_Process instances as ONE array object (empty when none match; the leading
  comma keeps PowerShell from unrolling an empty array into $null), or $null when the query failed.
#>
function Get-ProcessUnderOrNull([string]$Folder, [string[]]$Names, [string]$What) {
    try {
        return , @(Get-ProcessUnder $Folder $Names)
    }
    catch {
        Write-Step "$($What): the process census failed ($($_.Exception.Message)) - taking it again"
        return $null
    }
}

<#
.SYNOPSIS
  Reads the package identity a .msixbundle or .msix file installs, without installing it.
.DESCRIPTION
  Both are zip files: a bundle carries AppxMetadata/AppxBundleManifest.xml (root <Bundle>), a single
  package AppxManifest.xml (root <Package>), and both name the package in <Identity>. PowerShell's
  XML adapter resolves elements by local name, so the manifests' default namespaces need no
  namespace manager.
.PARAMETER Path
  The absolute path of the .msixbundle / .msix.
.OUTPUTS
  [pscustomobject] with Name and Version (strings, as the manifest writes them).
.NOTES
  Throws when the file is not a readable zip, or holds neither manifest.
#>
function Read-PackageFileIdentity([string]$Path) {
    $zip = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        $entry = $zip.GetEntry('AppxMetadata/AppxBundleManifest.xml')
        if (-not $entry) { $entry = $zip.GetEntry('AppxManifest.xml') }
        if (-not $entry) { throw "'$Path' holds neither AppxMetadata/AppxBundleManifest.xml nor AppxManifest.xml - not an .msixbundle or .msix." }
        $reader = [IO.StreamReader]::new($entry.Open())
        try { [xml]$xml = $reader.ReadToEnd() } finally { $reader.Dispose() }
    }
    finally { $zip.Dispose() }
    $id = if ($xml.Bundle) { $xml.Bundle.Identity } else { $xml.Package.Identity }
    return [pscustomobject]@{ Name = "$($id.Name)"; Version = "$($id.Version)" }
}

<#
.SYNOPSIS
  Keep the files an installed package holds in its own storage before step 4b removes it: Remove-AppxPackage deletes
  %LOCALAPPDATA%\Packages\<family>\ with the package (doc/agentmaster/PROFILES.md 2d; the install core's
  Save-AmPackageData is the same rule for the user-facing installers).
.DESCRIPTION
  Agentmaster's state lives in the profile, outside the package, so this storage is normally empty (measured 2026-10-26
  on this PC's production package: no file in LocalState, RoamingState or LocalCache). Should it hold any file (Windows
  Terminal's settings of a v0.1.x package, a file a process inside the package created under AppData), it is copied into
  <profile>\package-data\<family>-<yyyyMMdd-HHmmss>\<part>\ of the package's profile: its "<family>=" line in
  ~\.agentmaster.profiles, else %USERPROFILE%\.agentmaster (-dev for the AgentmasterDev family).
.PARAMETER Package
  The Get-AppxPackage object about to be removed.
.OUTPUTS
  [string] the folder the files were kept in, or '' when there was nothing to keep.
.NOTES
  Throws when the profile map cannot be read or a file cannot be copied - before the removal, so the swap's catch rolls
  back to the still-installed package.
#>
function Save-PackageOwnFiles($Package) {
    $family = [string]$Package.PackageFamilyName
    $root = Join-Path (Join-Path $env:LOCALAPPDATA 'Packages') $family
    $parts = @(@('LocalState', 'RoamingState', 'LocalCache') | Where-Object {
            $dir = Join-Path $root $_
            (Test-Path -LiteralPath $dir) -and @(Get-ChildItem -LiteralPath $dir -Recurse -Force -File -ErrorAction SilentlyContinue).Count -gt 0
        })
    if ($parts.Count -eq 0) { return '' }
    $profileDir = ''
    $map = Join-Path $env:USERPROFILE '.agentmaster.profiles'
    if (Test-Path -LiteralPath $map) {
        # ReadAllLines throws on a map it cannot read: never guess the profile the files go to.
        foreach ($line in [IO.File]::ReadAllLines($map)) {
            if ($line.StartsWith("$family=", [StringComparison]::OrdinalIgnoreCase)) { $profileDir = $line.Substring($family.Length + 1).Trim(); break }
        }
    }
    if (-not $profileDir) { $profileDir = Join-Path $env:USERPROFILE $(if ($family -like 'AgentmasterDev_*') { '.agentmaster-dev' } else { '.agentmaster' }) }
    $dest = Join-Path (Join-Path $profileDir 'package-data') ("$family-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
    New-Item -ItemType Directory -Force -Path $dest -ErrorAction Stop | Out-Null
    foreach ($part in $parts) {
        Copy-Item -LiteralPath (Join-Path $root $part) -Destination (Join-Path $dest $part) -Recurse -Force -ErrorAction Stop
    }
    return $dest
}

<#
.SYNOPSIS
  AGENTMASTER_PROFILE as a launch made by Explorer or COM inherits it: the user's saved environment, else the
  machine's.
.DESCRIPTION
  A taskbar or Start-menu click, a notification click or an AUMID activation gets the environment Windows builds from
  the registry, never the environment of the shell this script runs in. That one must not be used: a shell inside an
  Agentmaster tab carries ITS instance's AGENTMASTER_PROFILE (production's swap is often run from a dev tab, which
  exports the dev profile), and the lock would then name the wrong profile.
.OUTPUTS
  [string] the folder the variable names, or '' when neither environment sets it.
.NOTES
  Never throws: an environment that cannot be read is reported and taken as unset.
#>
function Get-SavedProfileVariable {
    foreach ($scope in 'User', 'Machine') {
        try {
            $value = [Environment]::GetEnvironmentVariable('AGENTMASTER_PROFILE', $scope)
            if ($value) { return $value }
        }
        catch { Write-Step "lock: the $scope environment could not be read ($($_.Exception.Message)) - taken as unset" }
    }
    return ''
}

<#
.SYNOPSIS
  The profile folder that a launch of this package from the old folder opens: the folder whose instance lock a launch
  made during the swap meets (Enter-ProfileLock).
.DESCRIPTION
  The app's own resolution (src\cascadia\TerminalApp\AgentMaster\ProfileBootstrap.h, EnsureProfileResolvedAtStartup)
  for the launches the lock exists for: a taskbar or Start-menu click, a notification click, an AUMID activation.
  The sources, in the app's order:
    1. AGENTMASTER_PROFILE as such a launch inherits it (-SavedProfile; Get-SavedProfileVariable);
    2. <old folder>\profile.path, the exe-side pointer: its first line that is neither blank nor a '#' comment, with
       spaces and tabs trimmed. A relative line is resolved against the old folder;
    3. <old folder>\profile, when the old folder holds a .portable marker and the pointer named nothing;
    4. the package family's line in <home>\.agentmaster.profiles ("<family>=<folder>", the key compared exactly). The
       LAST such line wins, as each line overwrites the one before in the app's map; a UTF-8 BOM is skipped;
    5. the identity's default: <home>\.agentmaster, or <home>\.agentmaster-dev for the AgentmasterDev family.
  A home map that exists but cannot be read leads to the default, as it does in the app (doc/agentmaster/PROFILES.md
  section 2d). The app skips step 3 for a MACHINE COPY (an all-users install, or a folder its user cannot write). A
  registered package never carries a .portable marker, so this function does not test for that.
.PARAMETER ExeDir
  The old layout folder: the one the registered package launches from.
.PARAMETER FamilyName
  The package family name, which is the home map's key.
.PARAMETER HomeDir
  The user's home folder (%USERPROFILE%), which holds the home map and the default profiles.
.PARAMETER SavedProfile
  AGENTMASTER_PROFILE as a launch made by Explorer or COM inherits it, '' when unset. A parameter, not a read inside,
  so the tests can pass it.
.OUTPUTS
  [pscustomobject] with Dir (the folder, spelled as the app spells it before it normalizes it for the mutex names) and
  Source (where it came from, for the log).
.NOTES
  Never throws: a file that cannot be read is reported and falls through to the next source, as in the app.
#>
function Resolve-LaunchProfileDir([string]$ExeDir, [string]$FamilyName, [string]$HomeDir, [string]$SavedProfile) {
    if ($SavedProfile) {
        return [pscustomobject]@{ Dir = $SavedProfile; Source = 'AGENTMASTER_PROFILE in the saved environment' }
    }
    $pointer = Join-Path $ExeDir 'profile.path'
    try {
        if (Test-Path -LiteralPath $pointer -PathType Leaf) {
            foreach ($raw in ([IO.File]::ReadAllText($pointer) -split "`n")) {
                $line = $raw.Trim(" `t`r")
                if (-not $line -or $line.StartsWith('#')) { continue }
                # The app's DecodeLocalProfilePointer: a drive letter or a leading separator is absolute; anything else
                # hangs off the exe's folder. Both are then normalized lexically (GetFullPath touches no file).
                $absolute = ($line.Length -ge 2 -and $line[1] -eq ':') -or $line[0] -eq '\' -or $line[0] -eq '/'
                $dir = [IO.Path]::GetFullPath($(if ($absolute) { $line } else { Join-Path $ExeDir $line }))
                return [pscustomobject]@{ Dir = $dir; Source = "the exe-side pointer $pointer" }
            }
        }
    }
    catch { Write-Step "lock: $pointer could not be read ($($_.Exception.Message)) - taken as absent, as the app does" }
    $marker = Join-Path $ExeDir '.portable'
    if (Test-Path -LiteralPath $marker) {
        return [pscustomobject]@{ Dir = Join-Path $ExeDir 'profile'; Source = "the portable marker $marker" }
    }
    $map = "$HomeDir\.agentmaster.profiles"
    $fromMap = ''
    $mapUnreadable = $false
    try {
        if (Test-Path -LiteralPath $map -PathType Leaf) {
            # ReadAllText drops a UTF-8 BOM, as the app's ParseChoiceBytes does; the lines are split and trimmed its way.
            foreach ($raw in ([IO.File]::ReadAllText($map) -split "`n")) {
                $line = $raw.TrimEnd("`r", ' ')
                if (-not $line -or $line.StartsWith('#')) { continue }
                $eq = $line.IndexOf('=')
                if ($eq -le 0 -or $eq -ge $line.Length - 1) { continue }
                if ($line.Substring(0, $eq) -ceq $FamilyName) { $fromMap = $line.Substring($eq + 1) }
            }
        }
    }
    catch {
        $mapUnreadable = $true
        $fromMap = ''
        Write-Step "lock: $map could not be read ($($_.Exception.Message)) - the app opens the default profile then, and so does this"
    }
    if ($fromMap) {
        return [pscustomobject]@{ Dir = $fromMap; Source = "the home map $map" }
    }
    # Concatenated, not Join-Path: the app appends "\.agentmaster" to the home folder as it is, and the mutex name
    # hashes the exact spelling (a doubled separator is not folded by the normalization).
    $leaf = if ($FamilyName -like 'AgentmasterDev_*') { '.agentmaster-dev' } else { '.agentmaster' }
    return [pscustomobject]@{
        Dir    = "$HomeDir\$leaf"
        Source = $(if ($mapUnreadable) { 'the default (the home map could not be read)' } else { 'the default' })
    }
}

<#
.SYNOPSIS
  The two names of a profile's instance lock, computed as the app computes them.
.DESCRIPTION
  ProfileBootstrap.h's detail::ProfileMutexNamesFor. Global\Agentmaster.profile.<h> is the machine-wide name, which
  builds from 2026-11-23 on check first. Local\Agentmaster.profile.<h> is the only name older builds take. <h> is
  detail::Fnv1a64 of detail::NormPathKey(folder), as 16 lower-case hex digits. NormPathKey turns '/' into '\',
  lower-cases A-Z (and no other letter) and drops trailing '\'. Fnv1a64 is FNV-1a-64 over each UTF-16 unit's low byte,
  then its high byte. The hash needs unsigned 64-bit wrap-around, which PowerShell's own arithmetic does not do (it
  widens to a double), hence the small C# type, compiled once per process. The m5 harness (tests_spawn_sched.cpp) and
  tools\tests\Test-SwapProfileLock.ps1 pin the same literal for C:\Users\x\.agentmaster
  (Agentmaster.profile.1389fba184fa59a1): a change to either side must change both.
.PARAMETER ProfileDir
  The profile folder, in any spelling: the normalization gives two spellings of one folder the same names.
.OUTPUTS
  [string[]] the machine-wide name, then the session-local one.
.NOTES
  Throws when the C# type cannot be compiled (Add-Type); the caller then holds no lock and says so.
#>
function Get-ProfileLockNames([string]$ProfileDir) {
    if (-not ('AgentmasterSwap.ProfileLockName' -as [type])) {
        Add-Type -TypeDefinition @'
namespace AgentmasterSwap
{
    /// <summary>ProfileBootstrap.h's detail::NormPathKey and detail::Fnv1a64, line for line: the suffix of a profile's
    /// instance mutex names. Keep in step with that header (the m5 harness and Test-SwapProfileLock.ps1 pin a literal).</summary>
    public static class ProfileLockName
    {
        /// <summary>'/' to '\', A-Z lower-cased (ASCII only, as the app does), trailing '\' dropped.</summary>
        /// <param name="path">The profile folder as spelled.</param>
        /// <returns>The normalized key.</returns>
        public static string NormPathKey(string path)
        {
            char[] chars = path.ToCharArray();
            for (int i = 0; i < chars.Length; i++)
            {
                char c = chars[i];
                if (c == '/') { c = '\\'; }
                if (c >= 'A' && c <= 'Z') { c = (char)(c - 'A' + 'a'); }
                chars[i] = c;
            }
            int n = chars.Length;
            while (n > 0 && chars[n - 1] == '\\') { n--; }
            return new string(chars, 0, n);
        }

        /// <summary>FNV-1a-64 over each UTF-16 unit's low byte, then its high byte (C# multiplication wraps unchecked).</summary>
        /// <param name="s">The normalized key.</param>
        /// <returns>The hash.</returns>
        public static ulong Fnv1a64(string s)
        {
            ulong h = 0xcbf29ce484222325UL;
            foreach (char c in s)
            {
                h ^= (ulong)(c & 0xFF);
                h *= 0x100000001b3UL;
                h ^= (ulong)((c >> 8) & 0xFF);
                h *= 0x100000001b3UL;
            }
            return h;
        }

        /// <summary>The names' common suffix: the hash as 16 lower-case hex digits (the app's %016llx).</summary>
        /// <param name="profileDir">The profile folder as spelled.</param>
        /// <returns>The suffix.</returns>
        public static string Hash(string profileDir)
        {
            return Fnv1a64(NormPathKey(profileDir)).ToString("x16");
        }
    }
}
'@
    }
    $hash = [AgentmasterSwap.ProfileLockName]::Hash($ProfileDir)
    return @("Global\Agentmaster.profile.$hash", "Local\Agentmaster.profile.$hash")
}

<#
.SYNOPSIS
  Whether a profile lock name exists now (a running instance, or another holder, keeps it), without keeping it.
.PARAMETER Name
  The mutex name.
.OUTPUTS
  [string] 'held' (it exists and opens), 'held, no access' (it exists, but its maker's DACL refuses this process: an
  instance with administrator rights), 'free', or 'unknown (<why>)'.
.NOTES
  Never throws. The handle a successful probe opens is closed at once, so the probe changes nothing.
#>
function Get-ProfileLockNameState([string]$Name) {
    $probe = $null
    try {
        if ([System.Threading.Mutex]::TryOpenExisting($Name, [ref]$probe)) { return 'held' }
        return 'free'
    }
    catch [System.UnauthorizedAccessException] { return 'held, no access' }
    catch { return "unknown ($($_.Exception.Message))" }
    finally { if ($probe) { $probe.Dispose() } }
}

<#
.SYNOPSIS
  Takes the PROFILE LOCK: opens (or creates) the profile's instance mutexes and keeps the handles until
  Exit-ProfileLock.
.DESCRIPTION
  The app's guard (ProfileBootstrap.h, TakeProfileMutexName) asks only whether the name EXISTS: CreateMutexW answering
  ERROR_ALREADY_EXISTS sends a launch away, whoever owns the mutex. So an open handle is the whole lock. Each mutex is
  opened UNOWNED (initiallyOwned $false): nothing is waited on, nothing is tied to this thread, Exit-ProfileLock may
  close the handles from anywhere, and no mutex is ever left abandoned. Called while the old version still runs and
  holds the same names, so they never stop existing: from the stop on, every launch of this profile finds them and
  exits. A name that cannot be opened is reported and left out. That happens when its maker's DACL refuses this
  process (an instance with administrator rights; the swap could not stop that one anyway).
.PARAMETER Names
  The names (Get-ProfileLockNames).
.OUTPUTS
  None. Adds the held mutexes to $script:profileLocks and prints one line.
.NOTES
  Never throws.
#>
function Enter-ProfileLock([string[]]$Names) {
    $notes = @(foreach ($name in $Names) {
            try {
                $created = $false
                $mutex = [System.Threading.Mutex]::new($false, $name, [ref]$created)
                $script:profileLocks.Add($mutex)
                '{0} ({1})' -f $name, $(if ($created) { 'made by the swap: nothing held it' } else { "the running instance's" })
            }
            catch {
                '{0} NOT held ({1}: {2})' -f $name, $_.Exception.GetType().Name, $_.Exception.Message
            }
        })
    if ($script:profileLocks.Count) {
        Write-Step ('lock     holding {0} until the launch' -f ($notes -join ', '))
    }
    else {
        Write-Step ('lock     NOT HELD ({0}): a launch during the swap is not locked out, and the swap rolls back if one runs' -f ($notes -join ', '))
    }
}

<#
.SYNOPSIS
  Lets the profile lock go: closes every handle Enter-ProfileLock kept.
.DESCRIPTION
  Runs before anything is launched (step 6, the rollback's relaunch) and on every other way out: a lock left held would
  turn the new version, or the rolled-back old one, away at its own guard. install-build.ps1 runs this script in its
  own process and watches the new instance for a minute after it, so the handles must be closed here, never left to
  the process's end.
.OUTPUTS
  None. Prints one line the first time it closes anything.
.NOTES
  Never throws; safe to call any number of times.
#>
function Exit-ProfileLock {
    if (($null -eq $script:profileLocks) -or ($script:profileLocks.Count -eq 0)) { return }
    foreach ($mutex in $script:profileLocks) {
        try { $mutex.Dispose() }
        catch { Write-Step "lock: a handle could not be closed ($($_.Exception.Message)) - the process's end closes it" }
    }
    $script:profileLocks.Clear()
    Write-Step 'lock     released'
}

<#
.SYNOPSIS
  The app processes in a census of the old folder that the swap did not stop: launches made during the swap.
.PARAMETER Census
  Win32_Process instances under the old folder, of any image.
.OUTPUTS
  The instances whose image is one of the old manifest's app executables ($guiNames) and whose process the swap
  neither stopped in step 3 ($guiIds) nor closed already ($script:closedPids).
.NOTES
  Never throws.
#>
function Get-LaunchDuringSwap($Census) {
    return @($Census | Where-Object {
            $_ -and ($guiNames -contains $_.Name) -and ($guiIds -notcontains $_.ProcessId) -and
            -not $script:closedPids.Contains([int]$_.ProcessId)
        })
}

<#
.SYNOPSIS
  Closes launches made during the swap that the profile lock turned away, and ends the swap when no lock is held.
.DESCRIPTION
  With the lock held, such a launch has lost its profile at the app's guard and is on its way out, having touched no
  state and holding nothing. Until it ends, though, it is a process of the OLD package. An interactive launch first
  waits on its "Agentmaster is already running on the profile" box (InstanceGuard.h, HeldProfileNoticeText), and that
  box would keep the register refused (0x80073D02) for as long as nobody answered it. So the launch is stopped at
  once, and its box goes with it. An older build (before 2026-11-23) asks "Continue anyway?" at the guard instead; it
  is stopped all the same, before or after an answer, because it runs the version this swap replaces.
  With NO name of the lock held, such a launch may own the profile and be restoring the workspace. It is never stopped
  then, and waiting does not help (it does not exit by itself), so this throws, and the swap rolls back at once
  without relaunching (that launch already runs).
.PARAMETER Launches
  Get-LaunchDuringSwap's processes.
.PARAMETER WhenLockedOnly
  Do nothing when no lock is held, instead of throwing: for the sweep after a register that went through, where a
  launch from the old folder no longer blocks anything.
.OUTPUTS
  None. Each closed process goes into $script:closedPids and $result.LaunchesClosed, with one printed line.
.NOTES
  Throws when there are launches, no name of the lock is held, and -WhenLockedOnly is not given.
#>
function Close-LaunchDuringSwap($Launches, [switch]$WhenLockedOnly) {
    $found = @($Launches | Where-Object { $_ })
    if ($found.Count -eq 0) { return }
    $held = ($null -ne $script:profileLocks) -and ($script:profileLocks.Count -gt 0)
    if (-not $held) {
        if ($WhenLockedOnly) { return }
        $named = ($found | ForEach-Object { '{0}#{1} (started {2:HH:mm:ss})' -f $_.Name, $_.ProcessId, $_.CreationDate }) -join ', '
        $message = "$PackageName was started again during the swap ($named) and runs from the old folder, which keeps the old package in use. The swap holds no profile lock, so that launch may own the profile and be restoring the workspace: it is not stopped, and the swap rolls back now instead of retrying a register that cannot succeed."
        # Printed as well as thrown: the transcript must say why the swap ended, and the caller sees only the message.
        Write-Step "LAUNCH DURING THE SWAP: $message"
        throw $message
    }
    foreach ($launch in $found) {
        Stop-Process -Id $launch.ProcessId -Force -ErrorAction SilentlyContinue
        [void]$script:closedPids.Add([int]$launch.ProcessId)
        $result.LaunchesClosed = @($result.LaunchesClosed) + ('{0}#{1}@{2:HH:mm:ss}' -f $launch.Name, $launch.ProcessId, $launch.CreationDate)
        Write-Step ('closed   {0}#{1}, started {2:HH:mm:ss}: a launch during the swap that the profile lock turned away (it kept the old package in use; an interactive one waits on its "already running" box)' -f $launch.Name, $launch.ProcessId, $launch.CreationDate)
    }
}

<#
.SYNOPSIS
  Describes what a register retry found under the old folder, for its progress line.
.DESCRIPTION
  The count, as the line always gave it, then each process by name and id, with a process started after the stop
  marked as such. On 2026-12-03 the line said only "1 process(es) left" for two minutes, while that process was a
  relaunch of the old version rather than a host still exiting.
.PARAMETER Left
  Get-ProcessUnderOrNull's result: the processes, or $null when the census failed.
.OUTPUTS
  [string] for example "1 process(es) left under the old folder: Agentmaster.exe#91480 started 19:11:08, after the
  stop".
.NOTES
  Reads the script's $stopAt. Never throws. At most 6 processes are named, then "and N more".
#>
function Format-ProcessesLeft($Left) {
    if ($null -eq $Left) { return 'unknown process(es) left under the old folder: the census failed' }
    $all = @($Left | Where-Object { $_ })
    if ($all.Count -eq 0) { return '0 process(es) left under the old folder' }
    $named = @($all | Select-Object -First 6 | ForEach-Object {
            if ($stopAt -and $_.CreationDate -and $_.CreationDate -gt $stopAt) {
                '{0}#{1} started {2:HH:mm:ss}, after the stop' -f $_.Name, $_.ProcessId, $_.CreationDate
            }
            else { '{0}#{1}' -f $_.Name, $_.ProcessId }
        })
    $more = if ($all.Count -gt 6) { ", and $($all.Count - 6) more" } else { '' }
    return '{0} process(es) left under the old folder: {1}{2}' -f $all.Count, ($named -join ', '), $more
}

<#
.SYNOPSIS
  The processes that run as the OLD package from outside the old folder, for the retry lines.
.DESCRIPTION
  Windows refuses the register (and an installed package's removal) while ANY process of the old package lives,
  wherever its image is. The old folder's census sees the GUI, its hosts and the CLI calls, but not a COM surrogate:
  Explorer's folder right-click handler runs in a dllhost.exe from System32 under the package (measured 2026-12-04; it
  ended within 5 s of the last right-click), and the retry line then read "0 process(es) left under the old folder"
  while that surrogate held the package. The census reads each process's package (Get-ProcessCensus), so the holders
  are found by the package itself, not by a folder.
.OUTPUTS
  The census rows as ONE array object (possibly empty), or $null when there is no old package or the census failed.
.NOTES
  Never throws. Reads $pkg (its PackageFullName) and $oldDir.
#>
function Get-HoldersOutsideOrNull {
    if (-not $pkg -or -not $pkg.PackageFullName -or -not $oldDir) { return $null }
    try {
        # Both spellings of the old folder (Get-FolderPrefixes): a process under its final path is not "outside".
        $prefixes = @(Get-FolderPrefixes $oldDir)
        return , @(Get-ProcessCensus | Where-Object {
                $_.PackageFullName -eq $pkg.PackageFullName -and -not (Test-PathUnder $_.ExecutablePath $prefixes)
            })
    }
    catch { return $null }
}

<#
.SYNOPSIS
  Describes the old package's holders outside the old folder, for a retry line.
.PARAMETER Holders
  Get-HoldersOutsideOrNull's result.
.OUTPUTS
  [string] '' when there are none, or the census failed (the line's folder part says "unknown" then); else, for
  example, "held from outside it: dllhost.exe#1234 in C:\Windows\System32 (a COM surrogate, such as Explorer's folder
  menu handler)". At most 6 are named, then "and N more".
.NOTES
  Never throws.
#>
function Format-HoldersOutside($Holders) {
    $all = @($Holders | Where-Object { $_ })
    if ($all.Count -eq 0) { return '' }
    $named = @($all | Select-Object -First 6 | ForEach-Object {
            $where = if ($_.ExecutablePath) { Split-Path $_.ExecutablePath -Parent } else { 'a folder that cannot be read' }
            $what = if ($_.Name -ieq 'dllhost.exe') { ' (a COM surrogate, such as Explorer''s folder menu handler)' } else { '' }
            '{0}#{1} in {2}{3}' -f $_.Name, $_.ProcessId, $where, $what
        })
    $more = if ($all.Count -gt 6) { ", and $($all.Count - 6) more" } else { '' }
    return 'held from outside it: {0}{1}' -f ($named -join ', '), $more
}

<#
.SYNOPSIS
  What a retry line says about what still holds the old package: the old folder's processes, then the holders outside.
.PARAMETER Left
  Get-ProcessUnderOrNull's census of the old folder.
.OUTPUTS
  [string] Format-ProcessesLeft's text, then "; " and Format-HoldersOutside's when there are holders outside.
.NOTES
  Never throws. Takes a census of its own for the holders outside (Get-HoldersOutsideOrNull, ~100 ms).
#>
function Format-PackageInUse($Left) {
    $outside = Format-HoldersOutside (Get-HoldersOutsideOrNull)
    return (Format-ProcessesLeft $Left) + $(if ($outside) { "; $outside" } else { '' })
}

<#
.SYNOPSIS
  The CLI calls in a census of the old folder that the swap has not tried to end yet.
.PARAMETER Census
  Processes under the old folder (Get-ProcessUnderOrNull's array).
.OUTPUTS
  The rows whose image is one of $cliImageNames and whose process is not in $script:triedCliPids.
.NOTES
  Never throws.
#>
function Get-CliCalls($Census) {
    return @($Census | Where-Object {
            $_ -and ($cliImageNames -contains $_.Name) -and -not $script:triedCliPids.Contains([int]$_.ProcessId)
        })
}

<#
.SYNOPSIS
  Ends the CLI calls that still run from the old folder, which keep the old package in use.
.DESCRIPTION
  An `agentmaster ...` call runs the alias's console launcher (wtd.exe), which runs agentmaster-cli.exe, both from the
  package folder and both as the package (measured 2026-12-04), so the register is refused while one runs. The swap
  neither stops nor drains them, and a long one (`show --wait`, 600 s by default; a `sessions --json --archived` ran
  over 25 s on 2026-12-04) kept the register refused for the whole retry window, until the forced attempt ended it:
  about two minutes more downtime. These tools only read, and the instance they read is going down, so they are ended:
  after the drain, once its grace is over (-Grace: a quick call in flight, most take under a second, finishes
  normally), and before every register (or removal) attempt without a grace (a call started during the swap). The
  caller's command ends with an error. A call that runs with administrator rights cannot be ended from the swap's
  normal rights: it is named once, and the forced attempt after the retries ends it.
.PARAMETER Census
  Processes under the old folder (Get-ProcessUnderOrNull's array); $null (a failed census) does nothing.
.PARAMETER Grace
  First wait up to $cliGraceSec seconds for the calls to end by themselves, taking the census again every 250 ms.
.OUTPUTS
  None. Each call is tried once ($script:triedCliPids); an ended one goes into $result.CliCallsEnded; one line names
  what the pass ended, one what it could not.
.NOTES
  Never throws. Reads $oldDir, $cliImageNames, $cliGraceSec.
#>
function Stop-CliCalls($Census, [switch]$Grace) {
    if ($null -eq $Census) { return }
    $calls = @(Get-CliCalls $Census)
    if ($Grace -and $calls.Count) {
        $wait = [Diagnostics.Stopwatch]::StartNew()
        while ($calls.Count -and $wait.Elapsed.TotalSeconds -lt $cliGraceSec) {
            Start-Sleep -Milliseconds 250
            # A failed census keeps the last list: the wait ends on time either way.
            $again = Get-ProcessUnderOrNull $oldDir @() 'CLI calls'
            if ($null -ne $again) { $calls = @(Get-CliCalls $again) }
        }
    }
    if ($calls.Count -eq 0) { return }
    $ended = [System.Collections.Generic.List[string]]::new()
    $kept = [System.Collections.Generic.List[string]]::new()
    foreach ($call in $calls) {
        [void]$script:triedCliPids.Add([int]$call.ProcessId)
        $label = '{0}#{1} (started {2:HH:mm:ss})' -f $call.Name, $call.ProcessId, $call.CreationDate
        try { Stop-Process -Id $call.ProcessId -Force -ErrorAction Stop }
        catch {
            # Ended by itself since the census: as good as ended. Still running: it refused the stop (administrator
            # rights, most likely), and the forced register ends it.
            if (Get-Process -Id $call.ProcessId -ErrorAction SilentlyContinue) { $kept.Add($label); continue }
        }
        $result.CliCallsEnded = @($result.CliCallsEnded) + ('{0}#{1}@{2:HH:mm:ss}' -f $call.Name, $call.ProcessId, $call.CreationDate)
        $ended.Add($label)
    }
    if ($ended.Count) {
        Write-Step ('ended    CLI call(s) still running from the old folder: {0} (they kept the old package in use; they only read, and the instance they read is going down)' -f ($ended -join ', '))
    }
    if ($kept.Count) {
        Write-Step ('CLI call(s) that refused to end: {0} (administrator rights?); the forced attempt after the retries ends them' -f ($kept -join ', '))
    }
}

<#
.SYNOPSIS
  The GUIs that step 3 stopped and that a census still lists.
.DESCRIPTION
  A stopped GUI is matched by its process id AND its start time ($script:stoppedStarts, written at the stop), so a
  new process that happens to reuse the id never reads as the stopped one. A process mid-exit stays in the list while
  any of its threads lives (2026-11-07: one thread, 22 minutes); a finished one leaves it.
.PARAMETER Census
  Win32_Process instances (Get-ProcessUnderOrNull's array).
.OUTPUTS
  The instances that are a stopped GUI still listed; none when every one has gone.
.NOTES
  Never throws.
#>
function Get-StoppedGuiLeft($Census) {
    return @($Census | Where-Object {
            $_ -and $script:stoppedStarts.ContainsKey([int]$_.ProcessId) -and $script:stoppedStarts[[int]$_.ProcessId] -eq $_.CreationDate
        })
}

<#
.SYNOPSIS
  Waits until every GUI step 3 stopped has left the process list, and names the ones that never did: STUCK mid-exit.
.DESCRIPTION
  A normal stop takes well under a second, so a normal swap passes through on the first census. A GUI still listed
  -TimeoutSec after its stop is stuck (doc/agentmaster/UI_THREAD.md section 16e): its ConPTY hosts will not drain while
  it holds their pipes, and the register cannot succeed until something ends it. A census that fails ($null) is taken
  again on the next pass, and if every one failed, nothing reads as stuck (the swap then drains as before).
.PARAMETER TimeoutSec
  How long to wait (-StopTimeoutSec).
.OUTPUTS
  The stuck GUIs' Win32_Process instances; none when every stopped GUI left in time.
.NOTES
  Never throws. Reads $oldDir, $guiNames and $script:stoppedStarts.
#>
function Wait-StoppedGuiGone([int]$TimeoutSec) {
    if (-not $oldDir -or -not $script:stoppedStarts -or $script:stoppedStarts.Count -eq 0) { return @() }
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $left = @()
    do {
        $census = Get-ProcessUnderOrNull $oldDir $guiNames 'stop check'
        if ($null -ne $census) {
            $left = @(Get-StoppedGuiLeft $census)
            if ($left.Count -eq 0) { return @() }
        }
        Start-Sleep -Milliseconds 500
    } while ($clock.Elapsed.TotalSeconds -lt $TimeoutSec)
    return $left
}

<#
.SYNOPSIS
  Registers the new layout, as step 5 does, with or without ending what still holds the old package.
.DESCRIPTION
  Add-AppxPackage -Register <the new manifest> -ForceUpdateFromAnyVersion moves the registration to the new folder.
  -Force adds -ForceApplicationShutdown: the deployment then ends every process of the OLD package first - a GUI stuck
  mid-exit, its ConPTY hosts and their clients (the package's whole process tree, so no orphaned console is left for
  the reaper), a launch the profile lock turned away, a COM surrogate of the shell extension. It is what recovered
  production by hand on 2026-11-07. A wrapper, so the tests can stand in for Add-AppxPackage.
.PARAMETER Force
  End what still holds the old package (-ForceApplicationShutdown).
.OUTPUTS
  None.
.NOTES
  Throws Add-AppxPackage's error (0x80073D02 while the old package is still in use, anything else is final). Reads
  $newManifest.
#>
function Invoke-AppxRegister([switch]$Force) {
    if ($Force) {
        Add-AppxPackage -Register $newManifest -ForceUpdateFromAnyVersion -ForceApplicationShutdown
    }
    else {
        Add-AppxPackage -Register $newManifest -ForceUpdateFromAnyVersion
    }
}

<#
.SYNOPSIS
  Whether a rollback's relaunch really brought the old version back: a GUI of it, one the swap neither stopped nor
  closed, still up 10 s after it started.
.DESCRIPTION
  On 2026-11-07 the relaunch started nothing that stayed (a GUI stuck mid-exit still held what the new launch needed),
  and the transcript still read "rollback: relaunching". A launch that loses the profile to such a process exits
  within seconds, so only a process 10 s old counts. Polled every 2 s; a census that fails is taken again.
.PARAMETER TimeoutSec
  How long to wait for it (the rollback passes 60).
.OUTPUTS
  [bool] $true when such a process runs; $false when none did within the time.
.NOTES
  Never throws. Reads $oldDir, $guiNames, $guiIds and $script:closedPids.
#>
function Wait-RelaunchStarted([int]$TimeoutSec) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        Start-Sleep -Seconds 2
        $census = Get-ProcessUnderOrNull $oldDir $guiNames 'rollback check'
        $fresh = @($census | Where-Object {
                $_ -and ($guiIds -notcontains $_.ProcessId) -and -not $script:closedPids.Contains([int]$_.ProcessId) -and
                $_.CreationDate -and ((Get-Date) - $_.CreationDate).TotalSeconds -ge 10
            })
        if ($fresh.Count) { return $true }
    } while ($clock.Elapsed.TotalSeconds -lt $TimeoutSec)
    return $false
}

<#
.SYNOPSIS
  Brings the OLD version back up after a failure between the GUI stop and the end of the register,
  at most once per run.
.DESCRIPTION
  Two cases. While the old registration is still in place (every swap of a loose registration, and
  an installed package whose removal was never attempted or failed before taking effect), it relaunches
  that registration by AUMID: the behavior this script always had for a failed register. Once step 4b
  ATTEMPTED the removal of an installed package, the package may be gone, and then nothing can be
  relaunched, so it first reinstalls -RollbackBundle (Add-AppxPackage -Path) and starts that. A
  presence check that itself fails counts as "gone": reinstalling a version that is still installed
  changes nothing, while relaunching one that is gone would leave the app down.
  -NoLaunch suppresses the launch, never the reinstall. A failed reinstall or relaunch prints the
  command to run by hand instead of throwing, so the caller still sees the ORIGINAL error.
  The profile lock goes first (Exit-ProfileLock): the old version it relaunches must be able to take
  its profile, or it would exit at its own guard. And it relaunches nothing while an app process of the
  old version, one it neither stopped nor closed, already runs from the old folder: such a launch would
  be handed to that instance, which would open one more window (2026-12-03). The line it prints then
  still begins "rollback: relaunching", which install-build.ps1 reads as a rollback that brought the
  old version back. A relaunch it does make counts only when a process of it is still up 10 s after
  it started (Wait-RelaunchStarted, up to 60 s); otherwise it prints "ROLLBACK FAILED" (2026-11-07:
  the relaunch started nothing behind a GUI stuck mid-exit, and production stayed down unnoticed).
  Reads the script's state: $pkg, $oldDir, $oldVersion, $aumid, $bundlePath, $NoLaunch, $guiNames,
  $guiIds, $script:removeAttempted, $script:closedPids; sets $script:rolledBack.
#>
function Invoke-SwapRollback {
    if ($script:rolledBack) { return }
    $script:rolledBack = $true
    Exit-ProfileLock
    $restored = $false
    if ($script:removeAttempted) {
        $present = $false
        try { $present = [bool](Get-AppxPackage -Name $PackageName | Where-Object { $_.PackageFullName -eq $pkg.PackageFullName }) }
        catch { Write-Step "rollback: cannot tell whether $($pkg.PackageFullName) is still installed ($($_.Exception.Message)) - treating it as gone" }
        if (-not $present) {
            Write-Step "rollback: $($pkg.PackageFullName) is no longer installed - reinstalling it from $bundlePath"
            try {
                Add-AppxPackage -Path $bundlePath
                Write-Step "rollback: reinstalled $oldVersion"
                $restored = $true
            }
            catch {
                Write-Step "ROLLBACK FAILED: the reinstall failed ($($_.Exception.Message)). $PackageName is NOT INSTALLED now. By hand: Add-AppxPackage -Path '$bundlePath', then Start-Process '$aumid'"
                return
            }
        }
    }
    if (-not $oldDir -or $NoLaunch) {
        if ($NoLaunch) { Write-Step 'rollback: not relaunched (-NoLaunch)' }
        return
    }
    # A census that fails ($null) finds nothing here, and the relaunch goes ahead as it always did: a second window is
    # a far smaller harm than an instance left down. Through a variable: Get-ProcessUnderOrNull returns its array as ONE
    # object (its leading comma), which a pipe straight from the call would hand to Where-Object whole.
    $census = Get-ProcessUnderOrNull $oldDir $guiNames 'rollback'
    $already = @($census | Where-Object {
            $_ -and ($guiIds -notcontains $_.ProcessId) -and -not $script:closedPids.Contains([int]$_.ProcessId)
        })
    if ($already.Count) {
        Write-Step ('rollback: relaunching is not needed: {0} already runs from the old folder' -f (($already | ForEach-Object { '{0}#{1} (started {2:HH:mm:ss})' -f $_.Name, $_.ProcessId, $_.CreationDate }) -join ', '))
        return
    }
    Write-Step ("rollback: relaunching the {0} {1}" -f $(if ($restored) { 'reinstalled' } else { 'still-registered' }), $oldVersion)
    try { Start-Process $aumid }
    catch {
        Write-Step "ROLLBACK: the relaunch failed ($($_.Exception.Message)) - start it by hand: Start-Process '$aumid'"
        return
    }
    # A relaunch counts only when it stays up (Wait-RelaunchStarted): on 2026-11-07 it started nothing while the line above
    # said "relaunching", and production stayed down. "ROLLBACK FAILED" is the words install-build.ps1 turns into
    # "LOOK AT THE INSTANCE NOW".
    if (-not (Wait-RelaunchStarted -TimeoutSec 60)) {
        Write-Step "ROLLBACK FAILED: the relaunch left no process of $PackageName running 10 s after it started (within 60 s): $PackageName is DOWN. An old window stuck mid-exit may still hold it (doc/agentmaster/UI_THREAD.md section 16e): look at it now, then Start-Process '$aumid'"
    }
}

# --- 1. validate -------------------------------------------------------------------------------
# Resolved against the PowerShell location (not the process cwd, which can differ), and without
# requiring existence so the error below names the path the caller actually meant.
$newDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($LayoutDir).TrimEnd('\')
$newManifest = Join-Path $newDir 'AppxManifest.xml'
if (-not (Test-Path -LiteralPath $newManifest -PathType Leaf)) {
    throw "No AppxManifest.xml in '$newDir' - build the layout first (Build-Agentmaster.ps1 -LayoutDir '$newDir')."
}
[xml]$manifestXml = Get-Content -LiteralPath $newManifest -Raw
$identity = $manifestXml.Package.Identity
if ($identity.Name -ne $PackageName) {
    # The guard that stops a DEV-identity layout (built without -ReleaseIdentity) from being
    # registered in place of the release app, or the reverse.
    throw "Layout '$newDir' is package '$($identity.Name)', not '$PackageName' - wrong identity (build it with$(if ($PackageName -eq 'Agentmaster') { '' } else { 'out' }) -ReleaseIdentity)."
}

# The app's ICONS. Every image the manifest names (Images\X.png: the Start, taskbar and tile logos
# and the StoreLogo) must exist in the layout, either as that exact file or as a resource variant
# (X.scale-200.png, X.targetsize-24_altform-unplated.png, ...), which is what resources.pri resolves
# the reference to. A layout without them still registers and runs, but Windows has no file to
# serve, so the taskbar and Start icons are BLANK. Production ran that way from slot B until
# 2026-10-02: CascadiaPackage.wapproj's image copy ignored the slot redirect, and the taskbar
# button showed nothing but the unread-count overlay. Checked here, before anything is stopped,
# so a bad layout costs nothing; -WhatIf reports it too.
$imageRefs = @([regex]::Matches((Get-Content -LiteralPath $newManifest -Raw), '(?i)Images\\[^"<>\s]+') |
        ForEach-Object { $_.Value } | Sort-Object -Unique)
$missingImages = @(foreach ($ref in $imageRefs) {
        $refDir = Join-Path $newDir (Split-Path $ref -Parent)
        $base = [IO.Path]::GetFileNameWithoutExtension($ref)
        $ext = [IO.Path]::GetExtension($ref)
        $exact = Test-Path -LiteralPath (Join-Path $newDir $ref) -PathType Leaf
        # "X.*.png" = X, then one or more qualifier segments, then the extension: every MakePri
        # variant name, and never a different logo that merely shares a prefix (X2.png).
        $variant = (Test-Path -LiteralPath $refDir -PathType Container) -and
            [bool](Get-ChildItem -LiteralPath $refDir -File -Filter "$base.*$ext" | Select-Object -First 1)
        if (-not ($exact -or $variant)) { $ref }
    })
if ($missingImages.Count -gt 0) {
    # Each identity has its own icon set (CascadiaPackage.wapproj's WindowsTerminalAssetSuffix): the dev
    # identity's orange DEV pill, the release identity's project logo (the README's picture). Name the one this
    # package wears, or a hand-made fix would give the dev install the release icon (or the reverse).
    $imageSet = if ($PackageName -eq 'AgentmasterDev') { 'images-AgentmasterDev' } else { 'images-Agentmaster' }
    throw "Layout '$newDir' lacks the icon files its manifest names ($($missingImages -join ', ')), so Agentmaster would get a BLANK taskbar and Start icon. Rebuild it with the current CascadiaPackage.wapproj (its CopyAgentmasterImagesToLayout target fills Images\), or copy res\terminal\$imageSet\* into '$(Join-Path $newDir 'Images')'."
}

# The session database's import (SESSIONS_DB.md §4.2). A layout with agentmaster-sessiondb.exe but no duckdb.dll
# beside it registers and runs, but the session database can never start there (the GUI's copy-out refuses: "The
# package has no duckdb.dll"), so the AI search falls back to reading the transcripts and the cog's "On" does nothing.
# Every loose layout until 2026-10-17 was like that; CascadiaPackage.wapproj's CopyAgentmasterDuckDbToLayout target
# copies the DLL now. A WARNING, not a refusal: a ROLLBACK to an older slot (all of which lack the DLL) must stay
# possible, and a build from 2026-10-17 on falls back to reading the transcripts by itself
# (SearchDatabaseProfileIfUsable). Checked before anything is stopped, like the icons; -WhatIf reports it too.
$sessionDbExe = Join-Path $newDir 'agentmaster-sessiondb.exe'
$duckDbDll = Join-Path $newDir 'duckdb.dll'
if ((Test-Path -LiteralPath $sessionDbExe -PathType Leaf) -and -not (Test-Path -LiteralPath $duckDbDll -PathType Leaf)) {
    Write-Warning "Layout '$newDir' has agentmaster-sessiondb.exe but no duckdb.dll beside it, so the session database cannot start in this build (the AI search reads the transcripts instead). Rebuild it with the current CascadiaPackage.wapproj (its CopyAgentmasterDuckDbToLayout target copies the DLL), or copy dep\duckdb\<version>\<arch>\duckdb.dll into '$newDir'."
}

$apps = @($manifestXml.Package.Applications.Application)
$appId = $apps[0].Id

$pkg = Get-AppxPackage -Name $PackageName | Select-Object -First 1
$oldDir = if ($pkg) { $pkg.InstallLocation.TrimEnd('\') } else { $null }
if ($oldDir -and [string]::Equals($oldDir, $newDir, [StringComparison]::OrdinalIgnoreCase)) {
    throw "'$PackageName' already runs from '$newDir'. A hot swap needs the OTHER folder; build into it with Build-Agentmaster.ps1 -LayoutDir."
}

# Development-mode re-registration only accepts a strictly newer version (the classic "increment
# the version number" refusal), and a brand-new version also sidesteps the same-full-name
# collision with an AppRepository staging folder still pinned by an orphaned claude.exe.
$oldVersion = if ($pkg) { [version]$pkg.Version } else { [version]'0.0.0.0' }
if (-not $Version) {
    if ($oldVersion.Revision -ge 65535) {
        throw "Registered version $oldVersion has no revision room left; pass -Version explicitly."
    }
    $Version = [version]::new($oldVersion.Major, $oldVersion.Minor, $oldVersion.Build, [math]::Max(0, $oldVersion.Revision) + 1)
}
elseif ($Version -le $oldVersion) {
    throw "-Version $Version must be newer than the registered $oldVersion."
}

# An INSTALLED package (a GitHub release's signed MSIX, IsDevelopmentMode False) can't be replaced by
# a loose layout. Windows refuses the register with 0x80073CFB, and it does so only after the stop
# has cut off every running turn (2026-10-24 10:43). So it is refused HERE, before anything stops,
# unless the caller asked for step 4b's removal and named the bundle that can bring the installed
# version back. Under PowerShell 7 IsDevelopmentMode is a real Boolean (checked 2026-10-24); the
# explicit -eq $false keeps a missing property from ever reading as "installed".
$installedPackage = [bool]($pkg -and ($pkg.IsDevelopmentMode -eq $false))
$bundlePath = ''
$bundleSigner = ''
if ($installedPackage) {
    if (-not $ReplaceInstalledPackage) {
        throw "'$PackageName' is an INSTALLED package ($($pkg.PackageFullName), SignatureKind $($pkg.SignatureKind), IsDevelopmentMode False) - the signed MSIX of a release, not a loose registration. Windows registers no loose layout over it (0x80073CFB, 'An unpackaged version cannot replace this'), so this swap would stop the app and fail. Nothing was stopped. To move it to a loose layout, rerun with -ReplaceInstalledPackage -RollbackBundle <the .msixbundle of $($pkg.Version)>, which removes the installed package between the drain and the register."
    }
    if (-not $RollbackBundle) {
        throw "-ReplaceInstalledPackage needs -RollbackBundle: the .msixbundle of the installed $($pkg.Version) (Install-Agentmaster.ps1 leaves it in $env:TEMP\Agentmaster-install). Once the package is removed, only that bundle can bring this version back. Nothing was stopped."
    }
    $bundlePath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($RollbackBundle)
    if (-not (Test-Path -LiteralPath $bundlePath -PathType Leaf)) {
        throw "-RollbackBundle '$bundlePath' does not exist. Nothing was stopped."
    }
    # Valid = the signature checks out AND its signer is trusted on this machine, which is what
    # Add-AppxPackage requires of a signed package; a bundle that reads anything else could not be
    # reinstalled when it is needed.
    $signature = Get-AuthenticodeSignature -LiteralPath $bundlePath
    if ($signature.Status -ne 'Valid') {
        throw "-RollbackBundle '$bundlePath' has no valid trusted signature ($($signature.Status): $($signature.StatusMessage)), so Add-AppxPackage could not reinstall it. Nothing was stopped."
    }
    $bundleSigner = "$($signature.SignerCertificate.Subject)"
    $bundleIdentity = Read-PackageFileIdentity $bundlePath
    if ($bundleIdentity.Name -ne $PackageName -or [version]$bundleIdentity.Version -ne $oldVersion) {
        throw "-RollbackBundle '$bundlePath' holds $($bundleIdentity.Name) $($bundleIdentity.Version), not the installed $PackageName $oldVersion, so it could not put back what the removal takes away. Nothing was stopped."
    }
}
elseif ($ReplaceInstalledPackage) {
    Write-Step "note: -ReplaceInstalledPackage ignored - '$PackageName' is a development registration, which the register updates in place"
}

# The GUI images to stop come from the OLD layout's own manifest. That keeps the stop exact across
# the WindowsTerminal.exe -> Agentmaster.exe rename; the fallback covers an unreadable manifest.
$guiNames = @('Agentmaster.exe', 'WindowsTerminal.exe')
if ($oldDir -and (Test-Path -LiteralPath (Join-Path $oldDir 'AppxManifest.xml'))) {
    try {
        [xml]$oldXml = Get-Content -LiteralPath (Join-Path $oldDir 'AppxManifest.xml') -Raw
        $named = @($oldXml.Package.Applications.Application | ForEach-Object { Split-Path $_.Executable -Leaf }) | Where-Object { $_ }
        if ($named) { $guiNames = @($named) }
    }
    catch {
        Write-Step "old manifest unreadable ($($_.Exception.Message)) - stopping by the default GUI names"
    }
}
# The CLI's processes (Stop-CliCalls): the alias's console launcher, the CLI it runs, and an elevated window's launcher.
# Fixed names: the manifest names only wtd.exe (the alias), so a rename of any of them must update this list.
$cliImageNames = @('wtd.exe', 'agentmaster-cli.exe', 'elevate-shim.exe')
# How long a CLI call still running after the drain may take to end by itself before it is ended (Stop-CliCalls -Grace).
$cliGraceSec = 5
# @(...) around the whole if: an `if` that yields nothing assigns $null, and piping $null still
# runs a ForEach-Object once, so without it the pid list below would hold a phantom $null entry.
$guis = @(if ($oldDir) { Get-ProcessUnder $oldDir $guiNames })

# Self-hosting guard. If THIS script descends from a GUI we are about to stop, the stop kills the
# script right after step 3 and leaves the package stopped and un-registered, i.e. a full outage.
# Walk our own ancestry and refuse.
# A script block on purpose. The property-name shorthand (ForEach-Object ProcessId) is a
# ShouldProcess operation: under -WhatIf it SKIPS the read, which left the pid list empty and
# quietly disabled this guard in exactly the dry run meant to exercise it.
$guiIds = @($guis | ForEach-Object { $_.ProcessId })
if ($guiIds) {
    # One snapshot for the whole walk (Get-ProcessCensus, no WMI). Windows reuses process ids: a parent that ended may
    # have left its id to a newer process, so a "parent" that started after its child ends the walk (it is not the
    # parent), and a visited set ends any loop such reuse could make.
    $byId = @{}
    foreach ($row in Get-ProcessCensus) { $byId[$row.ProcessId] = $row }
    $walk = $byId[$PID]
    $visited = [System.Collections.Generic.HashSet[int]]::new()
    while ($walk -and $visited.Add($walk.ProcessId)) {
        if ($guiIds -contains $walk.ProcessId) {
            throw "This shell runs inside the $PackageName instance being swapped (pid $($walk.ProcessId)); stopping it would kill the swap midway. Run it from a shell outside that instance."
        }
        $parent = if ($walk.ParentProcessId) { $byId[$walk.ParentProcessId] } else { $null }
        if ($parent -and $parent.CreationDate -and $walk.CreationDate -and $parent.CreationDate -gt $walk.CreationDate) { $parent = $null }
        $walk = $parent
    }
}

$pfn = (Get-AppxPackage -Name $PackageName | Select-Object -First 1).PackageFamilyName
if (-not $pfn) { $pfn = "$($PackageName)_56k4f06dsfp9r" }   # never registered: the Publisher-derived family
$aumid = "shell:appsFolder\$pfn!$appId"

Write-Step "package  $PackageName  $oldVersion @ $(if ($oldDir) { $oldDir } else { '(not registered)' })"
Write-Step "target   $Version @ $newDir"
if ($installedPackage) {
    Write-Step "remove   $($pkg.PackageFullName) (an INSTALLED package) after the drain; the way back is $bundlePath ($oldVersion, signed by $bundleSigner)"
}
Write-Step "running  $($guis.Count) GUI process(es) from the old folder: $(($guis | ForEach-Object { "$($_.Name)#$($_.ProcessId)" }) -join ', ')"

# The profile lock (Enter-ProfileLock, held from just before the stop until the launch): the profile a launch of this
# package opens, its two names, and whether something holds them now. Worked out and printed in the dry run too, so
# -WhatIf shows whether a launch during the swap will be locked out. With no registered package there is nothing to
# launch from, and no lock. Any failure here costs only the lock, never the swap: it is reported, and the swap goes on
# without it.
$lockNames = @()
$lockProfile = $null
if ($oldDir) {
    try {
        $lockProfile = Resolve-LaunchProfileDir -ExeDir $oldDir -FamilyName $pfn -HomeDir $env:USERPROFILE -SavedProfile (Get-SavedProfileVariable)
        $lockNames = @(Get-ProfileLockNames $lockProfile.Dir)
        $lockStates = [ordered]@{}
        foreach ($name in $lockNames) { $lockStates[$name] = Get-ProfileLockNameState $name }
        Write-Step ('lock     the profile {0} ({1}): {2}' -f $lockProfile.Dir, $lockProfile.Source, (($lockStates.Keys | ForEach-Object { "$_ $($lockStates[$_])" }) -join ', '))
        if ($guis.Count -and -not @($lockStates.Values | Where-Object { $_ -like 'held*' }).Count) {
            # Not an error: the lock still turns away a launch that opens this profile, which is what a taskbar or a
            # notification click does. It means the running instance opened another one (a shell's AGENTMASTER_PROFILE),
            # or predates the instance lock altogether.
            Write-Step "lock     note: the running instance holds neither name: it runs on another profile, or predates the instance lock; a launch during the swap opens $($lockProfile.Dir) and is still turned away"
        }
    }
    catch {
        $lockNames = @()
        Write-Step "lock     NONE: the profile lock could not be worked out ($($_.Exception.Message)); a launch during the swap is not locked out"
    }
}

# --- 2. stamp ----------------------------------------------------------------------------------
if ($PSCmdlet.ShouldProcess($newManifest, "stamp Identity Version $Version")) {
    $identity.Version = $Version.ToString()
    $manifestXml.Save($newManifest)
}

# --- 3. stop (GUI only) ------------------------------------------------------------------------
$result = [pscustomobject]@{
    Package = $PackageName; OldVersion = $oldVersion; OldLocation = $oldDir
    NewVersion = $Version; NewLocation = $newDir; StoppedPids = @($guiIds)
    DrainSeconds = 0.0; HostsLeft = 0; RegisterSeconds = 0.0; RegisterAttempts = 0; NewPid = 0
    DowntimeSeconds = $null; RemovedPackage = ''; RemoveSeconds = 0.0
    ProfileLock = ''; LaunchesClosed = @(); StuckPids = @(); ForcedRegister = $false; CliCallsEnded = @()
}
# Invoke-SwapRollback's state: whether step 4b got as far as calling Remove-AppxPackage (from then on
# the installed package may be gone), and whether a rollback already ran (it runs at most once).
$script:removeAttempted = $false
$script:rolledBack = $false
# The profile lock's state: the mutexes it holds (Enter-ProfileLock, Exit-ProfileLock), and the launches made during
# the swap that it closed (Close-LaunchDuringSwap), which no later census may count as running. Set before the dry
# run's return, so every function that reads them finds them.
$script:profileLocks = [System.Collections.Generic.List[System.Threading.Mutex]]::new()
$script:closedPids = [System.Collections.Generic.HashSet[int]]::new()
# The stopped GUIs by process id -> start time (Get-StoppedGuiLeft), written at the stop; and whether the register
# must end what still holds the old package (a GUI stuck mid-exit, or the retries run out: Invoke-AppxRegister -Force).
$script:stoppedStarts = @{}
$forceRegister = $false
# The CLI calls the swap tried to end (Stop-CliCalls): each is tried once, so one that refuses is named once.
$script:triedCliPids = [System.Collections.Generic.HashSet[int]]::new()
if (-not $PSCmdlet.ShouldProcess("$PackageName GUI pid(s) $($guiIds -join ',')", 'stop, then re-register and relaunch')) {
    return $result
}

# The profile lock is taken while the old version still runs and holds the same names, so the names never stop
# existing: from the stop on, a launch of this profile exits at the app's guard instead of starting the old version
# again (2026-12-03; "The profile lock" in the help above).
if ($lockNames.Count) {
    Enter-ProfileLock $lockNames
    if ($script:profileLocks.Count) { $result.ProfileLock = $lockProfile.Dir }
}
# Every way out from here lets the lock go (the finally after step 5), and before step 6's launch: a lock left held
# would turn the new version away at its own guard.
try {

# The census again, now under the lock. A GUI started since the first census (a launch in the second the checks above
# took) may own the profile, so it is stopped with the others. From here on, an app process from the old folder that
# the swap did not stop can only be a launch the lock turned away. Through a variable: Get-ProcessUnderOrNull returns
# its array as ONE object.
if ($oldDir) {
    $late = Get-ProcessUnderOrNull $oldDir $guiNames 'stop'
    $lateGuis = @($late | Where-Object { $_ -and ($guiIds -notcontains $_.ProcessId) })
    if ($lateGuis.Count) {
        $guis = @($guis) + $lateGuis
        $guiIds = @($guis | ForEach-Object { $_.ProcessId })
        $result.StoppedPids = @($guiIds)
        Write-Step ('running  also {0}, started since the first census' -f (($lateGuis | ForEach-Object { "$($_.Name)#$($_.ProcessId)" }) -join ', '))
    }
}
$stopAt = Get-Date
foreach ($g in $guis) {
    # Each stopped GUI's start time, so the check below never mistakes a new process that reuses its id for it.
    $script:stoppedStarts[[int]$g.ProcessId] = $g.CreationDate
    Stop-Process -Id $g.ProcessId -Force -ErrorAction SilentlyContinue
}
Write-Step "stopped  GUI pid(s) $($guiIds -join ', ')"

# Everything from here to the end of the register runs with the old version STOPPED, so any failure
# in it must bring the old version back up before it surfaces (Invoke-SwapRollback, in the catch at
# the end of step 5). On 2026-10-21 a throw in the drain's census skipped the register's own
# rollback, and production stayed down for 12 minutes with nobody told.
try {

# --- 3b. the stop took -------------------------------------------------------------------------
# A stopped GUI leaves the process list within a second. One still listed -StopTimeoutSec later is STUCK mid-exit
# ("A stop that does not take" in the help above; UI_THREAD.md section 16e): its hosts cannot drain while it holds
# their pipes, so the drain is skipped and the register ends it with -ForceApplicationShutdown from the first attempt.
$stuck = @(Wait-StoppedGuiGone -TimeoutSec $StopTimeoutSec)
if ($stuck.Count) {
    $result.StuckPids = @($stuck | ForEach-Object { $_.ProcessId })
    $forceRegister = $true
    Write-Step ("stuck    {0} still listed {1}s after its stop (stuck mid-exit, UI_THREAD.md section 16e): no drain; the register ends it, its hosts and their clients (-ForceApplicationShutdown)" -f (($stuck | ForEach-Object { "$($_.Name)#$($_.ProcessId)" }) -join ', '), $StopTimeoutSec)
}

# --- 4. drain ----------------------------------------------------------------------------------
# The hosts exit by themselves once their GUI's pipes close (each ends its own clients with
# CTRL_CLOSE). We only WAIT here and never kill them; see -DrainTimeoutSec for the reason. A census
# that fails (Get-ProcessUnderOrNull returns $null) leaves the last good count in place and is
# taken again a second later: it can only make the wait longer, never end it early.
# The census takes every process under the old folder. The hosts are what the drain waits for, and an
# app process the swap did not stop is a launch made during the swap: Close-LaunchDuringSwap closes it
# (the profile lock turned it away), or ends the swap when no lock is held.
$drain = [Diagnostics.Stopwatch]::StartNew()
$hosts = @()
# Not behind a stuck GUI (3b): its hosts never see their pipes break, so waiting would only add -DrainTimeoutSec of
# downtime before the forced register ends them anyway.
if ($oldDir -and -not $forceRegister) {
    do {
        $census = Get-ProcessUnderOrNull $oldDir @() 'drain'
        if ($null -eq $census) { Start-Sleep -Seconds 1; continue }
        Close-LaunchDuringSwap @(Get-LaunchDuringSwap $census)
        $hosts = @($census | Where-Object { $_.Name -eq 'OpenConsole.exe' })
        if (-not $hosts) { break }
        Start-Sleep -Milliseconds 250
    } while ($drain.Elapsed.TotalSeconds -lt $DrainTimeoutSec)
}
$result.DrainSeconds = [math]::Round($drain.Elapsed.TotalSeconds, 1)
$result.HostsLeft = $hosts.Count
if ($forceRegister) {
    Write-Step 'drained  skipped: the stopped GUI is stuck, so its hosts cannot drain (the forced register ends them)'
}
else {
    Write-Step ("drained  old ConPTY hosts in {0:n1}s ({1} still alive)" -f $drain.Elapsed.TotalSeconds, $hosts.Count)
}

# --- 4a. CLI calls -----------------------------------------------------------------------------
# A CLI call still running from the old folder keeps the old package in use (Stop-CliCalls): the drain gave it its
# time, what is left gets $cliGraceSec more, then is ended, instead of keeping the register refused for its whole
# retry window. Not behind a stuck GUI: the forced register ends those calls with everything else.
if ($oldDir -and -not $forceRegister) {
    Stop-CliCalls (Get-ProcessUnderOrNull $oldDir @() 'CLI calls') -Grace
}

# The test of the rollback (-InjectFailureAfterStop): a failure at the worst place, with the old version stopped and
# the new one not registered. It goes through the same catch below as a real failure, so what it proves holds for
# those too.
if ($InjectFailureAfterStop) {
    Write-Step 'INJECTED FAILURE after the stop (-InjectFailureAfterStop, a test): the rollback must bring the old version back'
    throw 'injected failure after the stop (-InjectFailureAfterStop)'
}

# --- 4b. remove (an INSTALLED package, -ReplaceInstalledPackage) --------------------------------
# Step 1 let an installed package through only with -ReplaceInstalledPackage and a checked
# -RollbackBundle, so reaching this with $installedPackage means the caller asked for the removal.
if ($installedPackage) {
    # The removal ends whatever still runs of the old package, its ConPTY hosts included, and a host
    # ended that way skips its CTRL_CLOSE broadcast: its tab's pwsh + claude.exe would live on, on a
    # dead console (doc/agentmaster/OBSERVER.md section 13a). So hosts that outlived the drain get up
    # to -RegisterRetrySec more to exit by themselves first.
    if ($hosts.Count -gt 0) {
        $extra = [Diagnostics.Stopwatch]::StartNew()
        do {
            Start-Sleep -Milliseconds 500
            # Every process under the old folder, as in the drain: a launch made during the swap is closed here too,
            # or ends the swap when no lock is held.
            $census = Get-ProcessUnderOrNull $oldDir @() 'drain before the removal'
            if ($null -ne $census) {
                Close-LaunchDuringSwap @(Get-LaunchDuringSwap $census)
                $hosts = @($census | Where-Object { $_.Name -eq 'OpenConsole.exe' })
            }
        } while ($hosts.Count -gt 0 -and $extra.Elapsed.TotalSeconds -lt $RegisterRetrySec)
        $result.HostsLeft = $hosts.Count
        Write-Step ("drained  {0:n1}s more before the removal ({1} host(s) still alive)" -f $extra.Elapsed.TotalSeconds, $hosts.Count)
    }
    # The removal deletes the package's own storage with it: any file there is kept in the package's
    # profile first (Save-PackageOwnFiles). It throws BEFORE the removal, so a failure rolls back to the
    # still-installed package.
    $keptOwnFiles = Save-PackageOwnFiles $pkg
    if ($keptOwnFiles) { Write-Step "kept     the package's own files in $keptOwnFiles" }
    # From the first Remove-AppxPackage call on, the installed package may be gone, and the rollback
    # must then reinstall the bundle instead of relaunching (Invoke-SwapRollback reads this flag).
    $script:removeAttempted = $true
    $remove = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
        # A launch made during the swap keeps the package in use for the removal just as for the register: closed
        # before each attempt (or the end of the swap when no lock is held). A failed census skips this pass only.
        $census = Get-ProcessUnderOrNull $oldDir @() 'remove'
        if ($null -ne $census) {
            Close-LaunchDuringSwap @(Get-LaunchDuringSwap $census)
            Stop-CliCalls $census
        }
        try {
            Remove-AppxPackage -Package $pkg.PackageFullName
            break
        }
        catch {
            $removeError = $_
            # "In use" clears by itself as the old package's last processes exit, like the
            # register's refusal below; anything else is final.
            if ((Test-PackageInUseError $removeError) -and $remove.Elapsed.TotalSeconds -lt $RegisterRetrySec) {
                Write-Step ('remove: the old package is still in use ({0}) - retrying' -f (Format-PackageInUse (Get-ProcessUnderOrNull $oldDir @() 'remove retry')))
                Start-Sleep -Seconds 3
                continue
            }
            Write-Step "REMOVE FAILED: $($removeError.Exception.Message)"
            throw
        }
    }
    # A bundle install also registers the bundle itself beside its main package (here
    # Agentmaster_0.8.0.0_neutral_~_56k4f06dsfp9r beside ..._x64__...). Removing the main package
    # normally takes the bundle with it (the usual way to uninstall a bundle-installed app), but an
    # entry left behind would make the register fail with 0x80073CFB all the same, so whatever is
    # still registered under the name is removed too.
    $leftovers = @(Get-AppxPackage -Name $PackageName -PackageTypeFilter Main, Bundle)
    foreach ($leftover in $leftovers) {
        Write-Step "remove: $($leftover.PackageFullName) is still registered - removing it too"
        Remove-AppxPackage -Package $leftover.PackageFullName
    }
    $remove.Stop()
    $result.RemovedPackage = $pkg.PackageFullName
    $result.RemoveSeconds = [math]::Round($remove.Elapsed.TotalSeconds, 1)
    Write-Step ("removed  {0} in {1:n1}s" -f $pkg.PackageFullName, $remove.Elapsed.TotalSeconds)
}

# --- 5. register -------------------------------------------------------------------------------
# Retried while Windows reports the OLD package still in use (0x80073D02). The drain above can end
# on its timeout with hosts still exiting, and while any process of the old package lives the
# deployment refuses. Waiting it out is far cheaper than rolling back: the rollback relaunches the
# old version, which restores its windows, and the next swap attempt then has to stop it (and drain
# whatever it started) all over again. That is what happened on 2026-10-01 under the old 30 s
# drain. The retry window running out makes ONE forced attempt (Invoke-AppxRegister -Force; behind a
# GUI stuck mid-exit every attempt is forced, 3b). Every other failure, or the forced attempt
# failing, rolls back at once.
$reg = [Diagnostics.Stopwatch]::StartNew()
while ($true) {
    # A launch made during the swap is a process of the old package too, and one waiting on its box never exits by
    # itself. It is closed before each attempt when the profile lock turned it away, or it ends the swap when no lock
    # is held (Close-LaunchDuringSwap; on 2026-12-03 the register was retried against such a launch for two minutes).
    # A failed census skips this pass only.
    if ($oldDir) {
        $census = Get-ProcessUnderOrNull $oldDir @() 'register'
        if ($null -ne $census) {
            Close-LaunchDuringSwap @(Get-LaunchDuringSwap $census)
            # A CLI call started since the pass after the drain (Stop-CliCalls; no grace here).
            Stop-CliCalls $census
        }
    }
    $result.RegisterAttempts++
    try {
        # Forced (-ForceApplicationShutdown) behind a GUI stuck mid-exit (3b), and for the one attempt after the retries.
        Invoke-AppxRegister -Force:$forceRegister
        $result.ForcedRegister = $forceRegister
        break
    }
    catch {
        # Captured first: the process census below runs pipelines of its own, and the rollback
        # message must describe THIS failure.
        $registerError = $_
        if ((Test-PackageInUseError $registerError) -and $reg.Elapsed.TotalSeconds -lt $RegisterRetrySec) {
            # The census only reports progress. The deployment's own answer decides, because a
            # process of the old package can also live outside the old folder. A failed census
            # ($null) reads "unknown" here and does not stop the retry. Format-PackageInUse names
            # what is left, marking a process started after the stop, then the package's holders
            # outside the old folder (a COM surrogate of Explorer's folder menu handler).
            $left = if ($oldDir) { Get-ProcessUnderOrNull $oldDir @() 'register retry' } else { @() }
            Write-Step ("register attempt {0}: the old package is still in use ({1}) - retrying" -f $result.RegisterAttempts, (Format-PackageInUse $left))
            Start-Sleep -Seconds 3
            continue
        }
        # The retries ran out with the old package still in use: ONE forced attempt ends whatever still holds it, instead
        # of a rollback. The stop has already cut every turn, and a rolled-back version would only have to be stopped
        # again for the next attempt. What holds it by then is stuck: a GUI mid-exit (2026-11-07), a host that never
        # drained, a COM surrogate of the shell extension, a long CLI call. A launch that may own the profile never gets
        # here: with no lock held it ended the swap before (Close-LaunchDuringSwap). Already forced (3b) = no second try.
        if ((Test-PackageInUseError $registerError) -and -not $forceRegister) {
            $forceRegister = $true
            $left = if ($oldDir) { Get-ProcessUnderOrNull $oldDir @() 'register retry' } else { @() }
            Write-Step ("register: still in use after {0:n0}s ({1}) - one forced attempt: -ForceApplicationShutdown ends what still holds the old package" -f $reg.Elapsed.TotalSeconds, (Format-PackageInUse $left))
            continue
        }
        # A failed update leaves the OLD registration in place (and after step 4b the bundle can
        # bring the removed one back), so bring the old version back up before surfacing the error.
        # A failed swap then costs one restart, not an outage.
        Write-Step "REGISTER FAILED: $($registerError.Exception.Message)"
        Invoke-SwapRollback
        throw
    }
}
$reg.Stop()

}
catch {
    # Any failure from the drain to the end of the register: the old version comes back first (a
    # no-op when the register's own failure path above already ran the rollback), then the ORIGINAL
    # error surfaces.
    Invoke-SwapRollback
    throw
}
# Reported here, still under the lock, so the transcript reads registered, then closed (if anything), then released.
$result.RegisterSeconds = [math]::Round($reg.Elapsed.TotalSeconds, 1)
$now = Get-AppxPackage -Name $PackageName | Select-Object -First 1
Write-Step ("registered {0} @ {1} in {2:n1}s" -f $now.Version, $now.InstallLocation, $reg.Elapsed.TotalSeconds)
# The register went through. A launch still on its way out (one waiting on its box) is closed before the lock goes, so
# its box does not stay up over the new version. Nothing here may fail the swap any more: with no lock held, a launch
# from the old folder blocks nothing now, and -WhenLockedOnly leaves it alone.
if ($oldDir) {
    $census = Get-ProcessUnderOrNull $oldDir $guiNames 'after the register'
    if ($null -ne $census) { Close-LaunchDuringSwap @(Get-LaunchDuringSwap $census) -WhenLockedOnly }
}

}
finally {
    # The lock goes on every way out: here, before step 6's launch; after a failure (the rollback let it go already);
    # and when the script is stopped. install-build.ps1 runs this script in its own process and watches the new instance
    # for a minute after it, so a handle left open would turn that instance away at its guard.
    Exit-ProfileLock
}

# --- 6. launch ---------------------------------------------------------------------------------
if ($NoLaunch) {
    Write-Step 'not launched (-NoLaunch) - the app stays down until started'
    return $result
}
Start-Process $aumid
$wait = [Diagnostics.Stopwatch]::StartNew()
$newGui = $null
while (-not $newGui -and $wait.Elapsed.TotalSeconds -lt $LaunchTimeoutSec) {
    Start-Sleep -Milliseconds 200
    # The new version is registered and launched by now, so a failed census must not throw (the
    # caller would read a failed swap); it is taken again on the next pass.
    $found = Get-ProcessUnderOrNull $newDir @($apps | ForEach-Object { Split-Path $_.Executable -Leaf }) 'launch'
    if ($found) { $newGui = $found | Select-Object -First 1 }
}
if ($newGui) {
    $result.NewPid = $newGui.ProcessId
    # CreationDate is the kernel's own start stamp, so the downtime doesn't include this poll's lag.
    $result.DowntimeSeconds = [math]::Round(($newGui.CreationDate - $stopAt).TotalSeconds, 1)
    Write-Step ("launched pid {0} - downtime {1:n1}s (GUI stop -> new GUI start)" -f $newGui.ProcessId, $result.DowntimeSeconds)
}
else {
    Write-Step "launched via $aumid, but no new GUI appeared under the new folder within ${LaunchTimeoutSec}s - check it"
}
$result
