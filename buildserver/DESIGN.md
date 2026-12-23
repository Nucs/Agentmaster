# Agentmaster build server — design and plan (fourth revision)

> **Status (2026-10-29): Phase 1 (e2e on demand), Phase 3's MVP (builds, snapshots of uncommitted work, binary logs)
> and Phase 4's `install` run on this PC; the rest is design.** What runs, and how it differs from this design, is in
> §13 ("Phase 1 as built", "Phase 3's MVP as built", "Phase 4's install as built") and [`README.md`](README.md). The measurements of 2026-10-25 ran in throwaway test machines and folders, which were
> removed afterwards (§16.8); the proofs and builds since (§16.9–§16.12) ran on the real site. The scripts are in
> [`measure/`](measure/README.md).
>
> **The request, 2026-10-24:** "Building and installing and using VM to run e2e is very complicated, and very very
> resource heavy. We need a centralized server under buildserver/ that will use fastrun (K:/source/fastrun) to host two
> build servers machines (one here, another the machine K:/source/proxmox and the kubernetes if k8s has access to a
> lot of storage) … allocating resource using fastrun … building and/or running tests and/or releasing and/or
> end-to-end tests. This machine has RAM and storage issues and so allocating per resources is essential … stable and
> friendly to run on fastrun in a serverless manner (on demand)."
>
> **The owner's first correction, the same day:** "fastrun can run locally on this machine with no k8s/k3s … I intend
> you to use VM100 or Tiny11 Core 25H2 docker container which will also power e2e on this machine or k3s. Remember we
> can also utilize commited memory."
>
> **The owner's answers to the second design's decisions, the same evening:** "We already have caddy, fastrun and
> fastrund on this network … D1. filestore has to be on disk but overall the entire infra is lazy, always 'offline' as
> fastrun allows and when needed, quickly spins up or just accesses the ready machine. As we are talking about small
> jsons probably then use the docker's permanent disk storage. make sure read-write atomically to the file. D2. Yes.
> D3. separate, we use fastrun for this machine slots and proxmox+k3s has fastrun slots. D4. We won't work with VM100,
> we will spin up tiny11 when needed. D5. Why WSL? we don't use WSL anywhere in the plan. D6. check, u have kubectl to
> both local and k3s. D7. no grants, fully managed allocation of slot per required resources est, awaiting for pending
> (with timeout). This system gets instructed and does so we can ask for build which produces an artifact and a buildid
> and then ask to run e2e on the buildid's artifacts or run tests on the build. A build != publish so we have debug or
> release. D8. don't touch bot. D9. Defer D10. Defer D11. Defer D12. .NET 10 except for the e2e engine, python for
> comfort like in cicd or scripts for setup and such."
>
> **The owner's answers to the third design's decisions, 2026-10-25:** "E1. be fluid allowing to allocate slot based
> on availability x priority where the proxmox machine is higher priority. E2. dedicated folder E4. design the image to
> best fit for a slot based on tiny11 E5. measure varieties / update the design/plan and measure ahead all numbers and
> make decisions accordingly". E3 (the homelab changes for dock) was not answered and stays open (§14).
>
> **This revision replaces the third (f8da3cc6c)**, which replaced the second (23a77209e) and the first (59d1c5451); all
> three are in git history. Every number was measured on 2026-10-24 or 2026-10-25; §16 has the tables, §17 how.

## 0. In one page

**What it is.** A service that does what it is told, on demand:
- **build** a commit as Debug or Release (dev or release identity) and get a **build id** with its artifacts;
- **test** a build (the engine harness and the other test kinds);
- **e2e** a build's artifacts with the e2e suites;
- later, **install** a build on this PC's dev or production instance, and **publish** a Release build as a GitHub
  release. A build is never a publish.

Every request says the least and the most it needs. The service starts a slot where the request fits best and sizes
it to what is free between the two; otherwise the request waits, up to its timeout. There are no approvals.

**How it runs.**
- **Two sites, both fastrun:** dock (the k3s cluster's fastrun, priority 2) and homepc (this PC, priority 1). A request
  goes to the site with the highest *priority × availability* (§3, E1).
- **homepc's site is a WSL distro of its own, `buildserver`, whose disk is a file in the dedicated folder
  `Q:\buildserver`** (§5.2, E2). fastrund runs inside it, and so do the VMs. Docker Desktop plays no part: the site
  works while Docker Desktop is off.
- **Windows work runs in VMs from three images, each made for its slot kind, all from Tiny11** (§4, E4): `am-e2e`
  and `am-build` from Tiny11 Core, `am-install` from regular Tiny11.
- **A slot's memory follows its need:** a VM boots at its ceiling and its balloon keeps it near what the guest uses.
  Measured: 6 GB taken back in under 30 s and returned to Windows at once; 5 GB given back in 18 s.
- **Lazy:** nothing runs while nothing is asked. The distro starts in under a second; a VM from its image is ready
  in 30–44 s; a build VM stays up 10 minutes after its last request ("the ready machine").

**What the measurements decided (E5):**
- **A VM's disk does ~2,000 random I/Os per second, whatever the attachment** (nested virtualization: KVM inside
  WSL 2 inside Hyper-V, no APICv), **and compiling costs ~1.55× the host's time** at the same parallelism (the engine
  harness: 107.5 s in the VM, 69.2–69.9 s on the host). Builds stay in VMs, as the owner chose (W4), and P0.4
  confirmed it on a full build: a Release build of Agentmaster took 1.17× the native time cold (38.0 against
  32.6 min) and 1.31× incremental (6.0 against 4.6 min) at the same parallelism (§16.12).
- **A VM holds all of its RAM** (the guest zeroes its free memory within 1–2 minutes of boot) until the balloon takes
  it back, so every VM slot has a balloon and the allocator counts balloon targets, not ceilings.
- **homepc's real limits are Windows' free memory and WSL's 31.2 GB VM, not commit.** During the tests Windows had
  2.5–8.9 GB available while commit had 33–44 GB free, and the WSL VM was full with other sessions' VMs in it.
- **No data through Docker binds or pipes:** a bind of a Windows folder is 13–43× slower than the distro's own disk, a
  guest never sees a file the host writes there, and a 12 GB image piped through `docker | wsl.exe` moved at 25 MB/s.
  Disks live in the distro; images are made where they are used; the guest agent talks HTTP.
- **dock had 6.0–7.1 GB available all week at 2–3 % CPU:** once E3's changes exist it takes e2e slots first; builds
  never fit it.
- **Tiny11 Core carries both jobs:** Agentmaster's portable zip runs on it, and VS 2022 Build Tools installs (exit 0,
  28 minutes, 18.5 GB). ⚠ Its servicing worker then ran for over 30 minutes and slowed the compiles by up to 47 %, so
  an image is sealed only with servicing idle.
- **Disk was the PC's tightest resource:** the images and the e2e slots fit in `Q:\buildserver`; a build VM did not
  until the owner freed 170 GB+ of Q: (W3, 2026-10-26). The build VM now lives there: the `am-build` layer (22.3 GB
  of files) and its own data disk, ~29 GB used after a cold Release build (§16.12).

## 1. The owner's answers, and what each changes

| # | The question | The owner's answer | In this design |
|---|---|---|---|
| D1 | the record store | a file store on disk, small JSONs, read and written atomically; the whole infra lazy | §6: JSON files on the site's own disk (the distro's ext4 in `Q:\buildserver`), temp file + fsync + rename |
| D2 | Tiny11 Core 25H2 as the base, build tools in a layer | yes | §4: Core is the base of `am-e2e` and `am-build`; the build tools are the build image's own |
| D3 | the VM manager | fastrun on both sites | fastrun runs the VMs as slots (§5, §9); claude-desktops stays separate |
| D4 | the dock side | no VM 100; Tiny11 when needed | Tiny11 slots on dock's fastrun once E3 is done |
| D5 | memory settings | "Why WSL?" | WSL is the PC's only way to run Linux: the site is a distro of its own (§5.2), and WSL's VM is a measured limit (§7) |
| D6 | disk | check | measured (§8, §16) |
| D7 | approvals | none; allocation by estimate; pending with a timeout; build → build id → test / e2e | §2, §3 |
| D8 | a Telegram bot | don't touch | none |
| D9 | Docker Desktop on demand | defer | no longer needed: the site does not use Docker Desktop (§5.2) |
| D10 | the host native lane | defer | still deferred: P0.4 kept builds in VMs (W4, §14) |
| D11 | the GitHub lane | defer | deferred, with `publish` |
| D12 | the stack | .NET 10; Python for setup and the e2e engine | unchanged (§10) |
| E1 | the allocation | fluid, availability × priority, dock first | §3 |
| E2 | where VM disks live | a dedicated folder | `Q:\buildserver` holds the site's distro disk and the artifact store (§5.2, §8) |
| E3 | the homelab changes for dock's Windows slots | not answered | open (§14) |
| E4 | the images | each designed for its slot, from Tiny11 | §4 |
| E5 | reserves and budgets | measure varieties | §16; the reserves of §3.2 come from it |

## 2. Operations

The service is instructed through one API (HTTP + JSON). The CLI `amb` and scripts use it. Every request returns its
id at once; `--wait` streams its events until it ends.

| Operation | Takes | Gives | Runs in |
|---|---|---|---|
| `build` | a commit (uncommitted work only as an explicit snapshot commit), `Debug` or `Release`, identity `dev` or `release`, purge `auto` / `force` / `none`, optional sizes | a **build id** and its artifacts: the package layout, the portable zip, the build log and binlog, a manifest (commit, configuration, identity, versions, each artifact's SHA-256) | a build VM (§5.1) |
| `test` | a build id and a kind: `m5` (served since 2026-11-13), `syntax` (the `/Zs` sweep), `installer`, more later | a result with its logs | a fresh VM that runs the build's own test artifact (`m5-tests.zip`, compiled by the build's tests step: the owner's rule that tests and e2e use what the build produced); the build VM is never used. The first plan ran tests in the build VM that holds the tree |
| `e2e` | a build id and the suite's arguments | JUnit XML, the run's evidence, logs | fresh `am-e2e` VMs; the install lane in `am-install` |
| `install` (later) | a build id and an instance | the swap's record | the host agent, through `Swap-AgentmasterLayout.ps1` |
| `publish` (deferred, D11) | a Release build id and a version | a GitHub release | — |

- **A build id** names an immutable result, `b<yyyymmdd>-<n>`. A request for a build that exists (the same commit,
  configuration, identity and purge) returns its id, or joins it while it runs.
- **Pending and timeouts:** a request waits for a slot up to its wait timeout (build 60 min, test 30 min, e2e
  120 min), then ends `no-capacity`, naming what was short. A running request has a run timeout (build 3 h, test 1 h,
  e2e 2 h).
- **Cancel** ends a request in any state and releases its slot.
- **Who may instruct it:** anyone with a token. Claude sessions keep CLAUDE.md's rule: they ask the user before they
  ask the service for a build or an install.

## 3. Allocation: fluid, by availability × priority (E1)

### 3.1 What a request asks for

A request names a **minimum** and a **preferred** amount of each resource: guest memory, vCPUs, disk growth; plus its
run timeout and locks (a build VM's data disk, an install's instance). The first values per kind:

| Kind | Memory min / preferred | vCPUs min / preferred | Disk | Why these |
|---|---|---|---|---|
| e2e VM (`am-e2e`) | 2 / 2 GB, a cap on a 3 GB guest (a *capped* slot: the rest of its RAM in the site's swap file on Q:) | 4 / 4 | an overlay, 1–3 GB, deleted | tuned 2026-10-29 (§16.15): 1.15× the time of an uncapped 8 GB / 6 vCPU VM; a 1.5 GB cap timed Claude Code's start out, 2 vCPUs made a UI test 2.7× slower. `amb e2e --ram 8` asks for the uncapped 8 GB VM of before |
| install-lane VM (`am-install`) | 3 / 6 GB | 2 / 4 | an overlay, deleted | the same guest plus Defender (~180 MB, measured by claude-desktops) |
| build VM, Debug (`am-build`) | 8 / 16 GB | 4 / 8 | a kept data disk, ~35 GB the first time | native: a Debug build at 3 compilers took 8.7 GB of commit; the TerminalApp PCH is 1.8–2.3 GB per compiler |
| build VM, Release | 8 / 16 GB | 4 / 8 | ~40 GB the first time | native: 7.8 GB of commit at 3 compilers |
| `m5` test (`am-base`) | 2 / 4 GB | 2 / 4 | an overlay, ~0.1 GB, deleted | one program, the build's compiled harness (92 s on this PC, mostly one core); `syntax` is not served |
| Linux job | 0.25 / 1 GB | 1 / 2 | — | |

After ten runs of a kind, its values come from them: minimum = the median of the guest's committed memory at rest +
1 GB; preferred = the median peak + 1 GB. A request may name its own.

### 3.2 What a site has free

Each value is *free minus a reserve*; the reserves were set from §16's measurements.

**homepc** (the host agent reports Windows; fastrund reports the distro):
- **memory** = min(Windows available − 6 GB, the WSL VM's MemAvailable − 2 GB, Windows' free commit − 16 GB)
  + what our own running VMs can give back now (each one's balloon target minus its minimum, when its guest is not
  using it).
  - The 6 GB keeps the owner's own work fast: Windows had 2.5 GB available while three VMs ran during the tests.
  - The WSL VM (31.2 GB) also holds Docker Desktop and everything other sessions run there: 13.5 GB of other
    sessions' VMs at one point of the tests.
  - Commit is the owner's "utilize committed memory": it had 33–44 GB free during the tests, so it binds last. A
    slot marked *tolerant* (an idle build VM kept warm, a VM ballooned down to its minimum) may be admitted on commit
    alone, beyond Windows' available memory; its cold pages then live in the page file. A running build or e2e is
    never tolerant.
  - **A capped slot** (§16.14, §16.15: its guest's RAM above its grant lives in the site's swap file on Q:, its
    container never keeps more than the grant in memory) keeps 6 GB of free commit instead of 16: 4 GB for everything
    else and 2 GB for the first seconds of its boot, when the guest touches pages faster than they are swapped out and
    handed back. On 2026-10-29 the PC had 7–13 GB of free commit for hours, and the 16 GB margin let nothing run.
- **vCPUs** = 24 − the running slots' vCPUs (24 of the 32 threads; a VM computes at 70–97 % of the host, §16.5).
- **disk** = Q: free − 15 GB (other sessions' builds and e2e runs write 4–20 GB at a time on Q:).
- **holds:** a full-screen game holds new slots (`QUNS_RUNNING_D3D_FULL_SCREEN`).

**dock** (fastrund's capacity report, §9 F7):
- **memory** = MemAvailable − 2 GB (6.0–7.1 GB available all week, median 6.3 GB);
- **vCPUs** = 12 of 16 − the running slots' vCPUs (2–3 % busy all week);
- **disk** = the node's free space − 5 GB;
- Windows slots only after E3.

### 3.3 The choice

For each resource *r* of a request at a site with *A_r* free:

```text
fit_r        = 0                        if A_r < min_r
             = min(1, A_r / preferred_r) otherwise
availability = the smallest fit_r
score        = priority(site) × availability        dock 2.0, homepc 1.0 (settings)
```

- The request goes to the highest score; a tie goes to the higher priority. When every score is 0 it waits, and is
  scored again whenever a slot ends, a balloon shrinks, Windows frees memory, and every 15 s.
- **The slot gets** memory = min(preferred, *A_mem*) and vCPUs = min(preferred, *A_cpu*): at least the minimum, at
  most the preferred.
- **What the product means:** dock wins while it can give at least half of what homepc can give in full
  (0.5 × 2 = 1 × 1). So e2e VMs go to dock first, and builds, whose minimum is above dock's free memory, always land
  on homepc.

### 3.4 While a VM runs: the balloon

- Every VM boots with RAM_SIZE = its preferred memory and a virtio balloon (`-device virtio-balloon-pci`, dockur's
  `ARGUMENTS`; dockur's own balloon controller stays off).
- Every 10 s the site sets the balloon's target to the guest's committed memory plus a headroom, between the slot's
  minimum and its current grant. The headroom covers what the guest can add before the next step: 1 GB for an e2e
  VM, 3 GB for a build VM (one more compiler loading the TerminalApp PCH adds 1.8–2.3 GB); a guest that outgrows its
  target meanwhile pages to its own page file until the balloon gives memory back. The grant grows toward the
  preferred size when the site has room, and shrinks toward the minimum under pressure.
- **Measured on Tiny11 Core:** 8 → 3 GB in ~45 s and 8 → 2 GB in under 30 s; Windows' available memory rose by
  nearly as much at once (3.27 → 8.90 GB; vmmemWSL's working set −4.95 GB, and its private bytes fell from 31.19 to
  23.48 GB in the minutes after). Back up 3 → 8 GB in 18 s. `free-page-reporting` does nothing for a Windows guest.
- Who sets it: fastrund, through the VM's QEMU monitor (§9 F8).

### 3.5 Order, pressure

- **Order:** first come, first served; a smaller request may pass a larger one that waits, until that one has waited
  10 minutes. From then on a younger request that needs capacity waits behind it (`waiting: behind <id>, which has
  waited longer for capacity`) and still ends no-capacity at its own wait timeout; a request that needs no slot (an
  import, an install, a build whose build exists) starts anyway, since it takes nothing the older one waits for. (Until
  2026-10-29 the admission pass stopped at the older request, so an import waited behind a build that waited hours for
  memory, past its own 5-minute wait timeout.) And the older request holds nothing back when it would not fit even with
  every slot of the site stopped: the owner's own programs then hold what it lacks, and holding younger requests would
  only leave the site idle (the same day: a build that needed 24 GB of free commit held every e2e run behind it).
- **Pressure while slots run** (the host agent watches Windows): first shrink balloons toward their minimums, oldest
  idle VM first; then hold new slots; then shut down an idle build VM; only at the floor (Windows available under
  2 GB twice in a row) stop the newest slot.

### 3.6 Worked example, with numbers measured during the tests on 2026-10-25

homepc, after our test VM's balloon was set to 4 GB: Windows available 8.6 GB, the WSL VM's MemAvailable 11.1 GB,
free commit 32.8 GB; that VM's minimum taken as 3 GB → memory = min(2.6, 9.1, 16.8) + 1 = **3.6 GB**. dock (the
week's median): 6.3 − 2 = **4.3 GB**. vCPUs had room on both.

| Request | homepc | dock (after E3) | Goes to |
|---|---|---|---|
| e2e VM (3 / 8 GB) | fit 0.45 → score 0.45 | fit 0.54 → score 1.08 | dock, at 4.3 GB |
| e2e VM, before E3 | 0.45 | — | homepc, at 3.6 GB |
| Debug build (8 / 16 GB) | 3.6 < min → 0 | 4.3 < min → 0 | waits; at its 60-minute timeout `no-capacity: memory` |

## 4. Images: one per slot kind, all from Tiny11 (E4)

### 4.1 The two Tiny11 builds

- **Tiny11 Core** (dockur `VERSION=core11`, a 3.0 GB download): removes the bundled apps, OneDrive, WinRE and most of
  the component store, and disables Windows Update and Defender. It cannot be serviced: no update, feature or
  language can be added. dockur's ISO is the November 2025 build (Windows 11 Pro 26200.7171).
- **Tiny11** (dockur `VERSION=tiny11`, 5.3 GB): removes the bundled apps, Edge and OneDrive; keeps Update, Defender,
  WinRE and the Store, and stays serviceable.
- **Measured on Tiny11 Core (§16.2):** installed in 12½ minutes (16½ with the download); 9.2 GB on disk; at rest
  131 processes, 93 services, 1.4–1.9 GB of memory used; ready 30–44 s after the VM starts. Present: MSI and AppX
  installs, BITS, Task Scheduler, winget, WebView2 122. Absent or off: Windows Update, Defender, the VC++ runtime,
  Edge. **Agentmaster v0.8.0's portable zip runs on it** (window, side panel and a PowerShell tab drawn; 103 MB).
  **VS 2022 Build Tools installs on it** (C++ and UWP with their recommended components, both SDKs, vcpkg, the .NET
  SDK): exit 0, no reboot, 28 minutes with its 4.8 GB download, 18.5 GB. ⚠ Afterwards TiWorker (Windows' servicing
  worker) kept one vCPU busy for over 30 minutes, until the TrustedInstaller service was stopped.
- **A fresher base is possible:** Tiny11 Builder's own engine (ntdevlabs/tiny11builder) builds a Tiny11 ISO from
  Microsoft's current Windows 11 ISO, with services disabled offline. claude-desktops was building exactly that on
  2026-10-25 (`images/windows/build_tiny11.py`, its uncommitted work): the regular flavor with Update, Defender and
  telemetry disabled offline. The build server's image script can use the same engine (pinned by commit) when
  dockur's Core ISO is too old; it is not needed to start.

### 4.2 The images

| Image | Base | What it adds | Slot | Size (measured / expected) |
|---|---|---|---|---|
| `am-e2e` | a layer over the Tiny11 Core base (which holds the guest agent) | Python 3.13 with the e2e runner's venv and its wheel cache, PowerShell 7, PortableGit (what `e2e/guest/provision.ps1` installs after every reset today); crash dumps on (WER LocalDumps); the trims of §4.4 | e2e VMs | the base 9.2 GB (measured) + ~2 GB of layer |
| `am-build` | a layer over the same base | VS 2022 Build Tools (C++, UWP, the 22621 and 26100 SDKs, vcpkg, the .NET SDK), Git, .NET 10; the trims of §4.4 | build VMs | the base + 18.5 GB of layer (measured with the workloads' recommended components; the build's own subset is smaller) |
| `am-install` | Tiny11 (serviceable) | the guest agent and nothing else: Defender, SmartScreen and Windows Update stay as a user's Windows has them | the install lane | not measured yet (P0.3); ~13 GB expected |

- **Why three and not one:** a test VM with a compiler, the Windows SDK or a VC++ runtime installed can pass a test
  that a user's PC fails (a portable zip missing a runtime DLL), so e2e VMs never boot the build image; and the
  install lane tests what Windows does around an installer (SmartScreen's "Run anyway", the mark of the web, UAC,
  Apps & Features), which Tiny11 Core has switched off.
- **Not in any image:** Git's credentials, any token. `claude.exe` is in `am-e2e` as built (provision.ps1's pinned
  2.1.291 in the layer's cache, `%USERPROFILE%\.local\bin`): it is a cache, not a pin, since a run that asks for
  another version (`-ClaudeVersion`) gets it installed by the same provision step.
- **e2e on Tiny11 Core matched a full Windows 11** (P0.5, §16.11: the same outcome on 45 of 48 tests, the 3 others
  timing and one UI Automation error), so the suites run on `am-e2e`; a weekly run of every suite stays on
  `am-install` (the closest to a user's Windows).

### 4.3 How an image is made

- **In place, on the site that uses it**, never copied through a pipe (a 12 GB copy through `docker … | wsl.exe …`
  ran at 25 MB/s). The image script (`buildserver/image/`, Python, D12) runs dockur's unattended install in the
  site's distro with an OEM folder: `install.bat` → `setup.ps1` installs what the image adds and registers the guest
  agent; the VM then shuts down.
- **The result is a read-only folder:** `data.qcow2`, the UEFI files (`windows.rom`, `windows.vars`), dockur's state
  files and the empty marker `windows.boot`. ⚠ Without `windows.boot` (and without the install ISO) dockur takes the
  folder for an unfinished install, deletes its disks and installs again (measured; `cleanupStorage` in dockur's
  `install.sh`).
- **Layers (D2):** Tiny11 Core is installed once as the base (with the guest agent); `am-e2e` and `am-build` are each a
  qcow2 layer over it (`qemu-img create -b base/data.qcow2`), made by booting the base through the new layer and
  installing what that image adds. Both images share the base's 9.2 GB.
- **A slot boots a copy-on-write overlay over its image:** `qemu-img create -b <image>/data.qcow2` takes under a
  second; the slot gets its own `windows.vars`. An e2e overlay is deleted with its slot; a build VM keeps its overlay
  and its data disk until its image changes.
- **The guest agent's start must survive a bad logon** (2026-11-12, the worker machine): the base is kept right after
  the install's first logon, so a boot of the bare base redoes Windows' unfinished first-logon work, and on a slow host
  with 4 or more vCPUs that killed the `AmbBootstrap` task's logon run (STATUS_CONTROL_C_EXIT) every time; nothing ran
  it again, and the slot never said hello. The task therefore starts the bootstrap at logon and again every minute while
  it does not run (`register-bootstrap.ps1`; IgnoreNew skips a repetition while it runs). A layer's boot finishes that
  work, so layers boot clean; `images.py retask` gives an older image the repetition as a layer over it.
- **dock makes its own copies** with the same script (12½ minutes for the base, measured on homepc), rather than
  receiving 10+ GB over the LAN.

### 4.4 Trims (for `am-e2e` and `am-build`)

Tiny11 Core still runs services a test VM does not need. To disable in the image (P0.3 measures the saving): Windows
Search (`WSearch` and the SearchHost UI), SysMain, DiagTrack, the print spooler, Delivery Optimization (`DoSvc`),
geolocation (`lfsvc`), the connected-devices platform (`CDPSvc`, `CDPUserSvc`), Remote Desktop (`TermService`; dockur's
console is VNC), Windows' widgets. **Kept:** text input (`TextInputManagementService`, the keyboard), push notifications
(`WpnService`, `WpnUserService`: Agentmaster's toasts), themes, UI Automation, the balloon service (`BalloonService`).
Also in the image: the time zone set to UTC (dockur's guest came up in Pacific time on a Jerusalem clock), a fixed
page file, and power plan High performance.

## 5. Sites and slots

### 5.1 Slot kinds

| Kind | Boots | Disks | Life |
|---|---|---|---|
| `win-build` | `am-build` | the image (read-only) + its own overlay and raw data disk, both kept | started by a request; stays up 10 min after its last step; then Windows shuts down (8–14 s) and the run ends |
| `win-e2e` | `am-e2e` (or `am-install` for the install lane) | the image (read-only) + a throwaway overlay | one run; deleted in every outcome; an install-lane "reset" is a fresh slot |
| `linux` | a container | none, or a volume | the coordinator; small jobs |

- **A VM slot is a run of one fastrun release, `am-win` (`dockurr/windows:6.05`)**, with `/dev/kvm`, dockur's
  user-mode network (no `NET_ADMIN`, no `/dev/net/tun`), its disks and exchange folder as volumes (§9 F2, F3), its size
  in `RAM_SIZE` / `CPU_CORES`, and its balloon (§3.4).
- **A build VM's data disk is a sparse raw file** (D: in the guest) holding one worktree per configuration, the NuGet
  and vcpkg caches and the guest's page file. With `discard=unmap`, what the guest deletes goes back to the distro
  (measured: a 64 GB data disk held 92 MB after its test files were deleted).

### 5.2 homepc: a WSL distro of its own (E2)

**Measured options for where homepc's VM disks live (§16.6):**

| Option | Disk speed (fio, O_DIRECT: random 4K write / read IOPS, sequential write / read) | Needs | Verdict |
|---|---|---|---|
| **A. A distro of its own, its disk `Q:\buildserver\wsl\ext4.vhdx`; fastrund and the VMs run inside it** | 64,092 / 87,624 IOPS; 4.75 / 7.20 GB/s | WSL (present); fastrund for it (§9 F9) | **chosen** |
| B. fastrund in Docker Desktop, its data on that distro's disk through Docker Desktop's WSL integration | 52,439 / 99,667 IOPS; 1.55 / 4.32 GB/s (measured through Ubuntu, the integrated distro) | Docker Desktop running, integration turned on for the distro | works; ties the site to Docker Desktop, which does not start with Windows |
| C. A Docker volume (inside `docker_data.vhdx` on C:) | 46,705 / 71,695 IOPS; 2.09 / 4.28 GB/s | — | no: not the dedicated folder; C: holds the page file; that VHDX is not sparse and never shrinks |
| D. A bind of a Windows folder (`Q:\…` or `C:\…`) | 2,898–4,858 / 4,336–5,126 IOPS; 150–176 MB/s | — | no: 13–43× slower than A, and a guest never sees a file the host writes there |
| E. Docker Desktop's whole disk moved to Q: | — | 158 GB | no: Q: had 31–70 GB free during the tests |

- **The distro:** Alpine 3.22 from its minirootfs, imported with `wsl --import buildserver Q:\buildserver\wsl <tar>`.
  Measured with the test distro: a cold start 0.52–0.79 s, a call into the running distro 0.33 s; `podman` and `crun`
  installed in 7 s; the dockur image (578 MB) pulled in 12 s; a VM booted from an overlay ready in 44 s.
- **Its disk becomes sparse only at a WSL restart.** WSL 2.3.24 offers `wsl --manage <distro> --set-sparse true`, but
  refuses it while WSL's VM runs ("the vhdx is currently in use"), even for a distro just imported and never started,
  and `fsutil sparse setflag` fails the same way (measured). WSL keeps every distro's disk attached while its VM runs,
  and Docker Desktop keeps it running. So the switch, or `.wslconfig`'s `[experimental] sparseVhd=true` for disks
  created afterwards, waits for one WSL restart, W1's. Until then the distro reuses the space it frees but does not
  give it back to Q:.
- **Networking:** every WSL distro shares one network namespace. Each slot gets its own (the proofs used rootful
  podman's `slirp4netns`; rootful podman has no `pasta`), so the site adds no bridge and no firewall rule to the
  namespace Docker Desktop also uses.
- **cgroups:** WSL 2.3.24 mounts every controller on cgroup v1; its cgroup v2 hierarchy has none. fastrund then runs
  with slot cgroups off ("spawner: no cgroup v2 here; slots stay in fastrund's cgroup", `Spawner.cs`): no per-run
  limits and no freeze until W1. VM slots stay bounded by QEMU's `-m` and `-smp` and by the balloon.
- **Who wakes it:** the host agent (§10), a logon task that is always up, starts the distro and fastrund when a
  request arrives. After 10 minutes with no slot and no request it stops fastrund, and WSL then stops the distro by
  itself (a distro with no process left is shut down).
- **Its ports:** fastrund's API (2200; gRPC 2201, raw lane 2202: fastrun's free range 2200-2499) and activators listen
  in the distro. **Windows reaches them at the distro's own address**, which changes at every start of WSL's VM, so the
  host agent asks the distro for it (`ip -4 addr show eth0`) and asks again after a refused connection. WSL's localhost
  forwarding is no way in: it passes only IPv4 listeners, and fastrund listens on the IPv6 wildcard (`:::2200`;
  measured, §16.9). The LAN (Caddy, for `https://build.local`) reaches the site through the host agent, which forwards
  one port opened to Caddy (`192.168.1.5`) only.
- **Its registry:** fastrund pulls runtime images over plain HTTP through Traefik (`FASTRUN_REGISTRY_ENDPOINTS=
  registry.example.com=http://docker-registry.local`), the way production pulls in-cluster: the static
  fastrund image cannot complete a TLS handshake with `https://registry.example.com` from here (measured,
  §16.9), while curl in the same distro verifies that certificate.
- **The coordinator lives here** (an app on this node, as in the third revision): the source (K:) and the artifact
  store (Q:) are on this PC, so nothing can be built while it is off anyway.

### 5.3 dock (k3s)

- **The cluster's fastrun 1.2.1, priority 2.** It runs Linux slots today.
- **Windows slots there need E3's four changes:** `/dev/kvm` in CT 113/114 (one `lxc.mount.entry` each and a restart
  of that node); fastrund's pod memory limit (1 GiB for everything it starts) raised to a VM's size; ~20 GB of disk
  for `am-e2e` (the base and its layer, ~11 GB) and its overlays (the nodes have 2.3–12 GB free; the thin pool is at
  71.45 %, its alert at 80 %); and RAM: 6.0–7.1 GB available all week, so one e2e VM at 3–4 GB.
- **dock never takes a build:** a build's minimum is above its free memory. §16.16 measured it again on 2026-11-06
  and lists what would change that.

### 5.4 Everything else in the WSL VM

claude-desktops' Windows desktops and other sessions' dockur VMs run in Docker Desktop's part of the same WSL VM
(8.2 + 5.3 GB of them during the tests). The allocator sees them only as less free memory (the WSL VM's MemAvailable
and Windows' available memory) and never starts or stops them.

### 5.5 The worker machine: a second site (2026-11-12)

The owner's request: "We have new worker machine, i want buildserver running there, there are two devices (one has the
proxmox is the one getting backed up and other is the one you will work on building and holding artifacts)". The
worker machine is our Proxmox VE node in Stuttgart (an HPE DL360p Gen8: 20 threads, 128 GB, two 1 TB SSDs as separate
drives; `K:\source\proxmox\workermachine`), on the home LAN through the link home. The owner's three answers decided
the shape:

| Question | The owner's answer | What it means |
|---|---|---|
| How does the site reach the LAN? | "We run a worker lxc on the proxmox on worker machine and that worker gets assigned an ip" | CT 803 at 192.168.50.21 on the host's LAN bridge, carried by the link like the host's own .18; reached directly, no tunnel of its own |
| What runs there? | "Builds + e2e there" | the worker builds and runs e2e, and keeps the store on drive 2; installs stay on homepc's site, which must reach this PC's instances |
| Where are its images made? | "Make them there" | dockur's install and the layers run on the worker (images.py `--site worker`); nothing is copied from homepc |

- **One coordinator per site, not one coordinator for both:** each site keeps its own records, store and slots, and
  the CLI picks the site (`Sites.cs`). A build id says where it lives (`b…` homepc, `w…` the worker:
  `Ids.NextBuildId`'s letter), so build ids never collide and a build pulled into the other site keeps its id. Joining
  both under one scheduler (§3.3's choice across sites) would need the remote slots to reach one coordinator over the
  link; two independent sites need nothing new from either, and losing the link costs only the worker.
- **A privileged LXC, its VMs plain KVM guests:** podman runs rootful inside CT 803 with `/dev/kvm` passed in, so a
  slot's QEMU is a guest of the host's own kernel. homepc's VMs run nested in WSL's VM (~2,000 IOPS on their disks,
  §16.6); the worker's write to drive 2's SSD through one layer. The container's cgroup v2 needs its root's processes
  moved into a leaf before podman can delegate controllers (`amb-cgroups.start`), and crun needs `mknod`, which
  Alpine's LXC configuration drops (`create-ct803.sh` keeps it).
- **Capacity:** `SiteCapacity.LinuxFree`, the smaller of the host's MemAvailable minus 8 GB (the host's other guests:
  TraderLab's worker today, a Windows Server and k3s VMs planned) and the container's own (lxcfs) minus 2 GB, 20 vCPUs,
  drive 2's free space minus 50 GB. No commit term (Linux overcommits; nothing is a page file the guests could fill),
  no swap (a VM's pages never go to drive 1), so capped slots are refused (`RequestSizing.CappedSlots`).
- **Its own slot sizes** (`RequestSizing`): builds 16-32 GB and 8-16 vCPUs (`BuildJob.Parallelism` gained 4 × 3 and
  5 × 3 above 24 and 36 GB), e2e VMs 6 GB uncapped with 4-6 vCPUs, a 256 GB sparse data disk for the build VM.
- **The source by push:** the site cannot read K:, and §11's rule stays (builds come from commits, never a working
  tree). `amb` pushes the commit as a bundle of what the site's mirror lacks (`GET /api/v1/source/tips` names the
  mirror's tips and whether it holds the commit; `POST /api/v1/source/bundle` verifies the bundle against the mirror and
  fetches only `refs/push/<commit>` refs into `refs/amb/pushed/`). The e2e suite is a commit's `e2e/` folder, exported
  from the mirror (`RequestInputs.SuiteCommit`), so a run on the worker names exactly the suite it ran.
- **Installs through homepc:** a deploy needs Windows' PowerShell beside the coordinator (§13 Phase 4), which only
  homepc's site has. `amb install w…` fetches the layout zip and build.json from the worker and has homepc's site import
  the folder under the same id (`ImportJob.PullAsync`: every file's SHA-256 against the worker's record; recorded as
  `Imported`, so homepc's "the build exists" never answers a build request with a pull that lacks the portable zip).
- **Always up:** an OpenRC service under supervise-daemon, restarted 5 s after any exit; no idle exit (§5.2's lazy
  site is for the owner's own PC).
- **A slower start, a longer firmware wait:** the 2013 Xeon, shared with TraderLab's workers and desktop VMs, starts a
  VM more slowly than homepc (measured 2026-11-12: the base install 88.1 min against 16.5; a smoke ready in 128-262 s
  against 30-75). dockur gives the firmware 30 s to start Windows' boot manager and then kills QEMU; the worker's took
  20 s, and over 30 s twice, so two slots "stopped by themselves" a minute in. dockur has no setting for that wait, so a
  site may set one (`AMB_DOCKUR_BOOT_WAIT`, the worker 180 s): each slot container then runs a shell that rewrites
  that one line of dockur's entry script and starts dockur's own entrypoint (`PodmanSlotDriver.BootWaitScript`), and
  refuses to start when the line is not there, so a new dockur image never falls back to 30 s unseen. A slot that stops
  by itself is given up with its last output lines in the reason (`ISlotDriver.ReadLastOutputAsync`): the first two
  such failures needed a reproduction to see dockur's message, because the container went with the slot.
- **A disk that stalls reads, so slots read through the host's page cache:** drive 2 is a DRAM-less consumer SSD (a
  Crucial BX500) behind the Smart Array P420i, which passes it no TRIM, and it writes ~7 times what it is given. After
  heavy writes (a cold build) it answered reads in 1-2 s each, and boots over the layer images then waited 6-18
  minutes in the firmware and the boot loader, which read one request at a time (§16.17). dockur opens a slot's disk
  with O_DIRECT, so every slot read its image from the drive again. A site may set the cache mode
  (`AMB_DOCKUR_DISK_CACHE`, the worker writeback; `CoordinatorOptions.DockurDiskCache`): dockur's `DISK_CACHE` for the
  system disk and the same mode for the build VM's data disk (`aio=threads`, since native AIO needs direct I/O). An
  image read once then boots from memory (46 s, against 572-1065 s), and the guest's flushes still reach the drive
  (QEMU gives the guest a disk with a write cache, which NTFS flushes like any other). "unsafe", which drops the
  flushes, is refused. A site may also give a guest longer to say hello (`AMB_GUEST_HELLO_MINUTES`, the worker 20,
  else 10), and every guest-ready line says how long Windows had been up, which tells a slow firmware or disk from a
  slow logon.
- **Risks:** the link home is the only way in (when it is down, `--site home` builds here as before); drive 2 is not
  backed up and may be lost (every image can be made again, every build id built again); the machine is rented, and its
  provider's own console is the way back when it does not boot (`workermachine/provider.md`).

## 6. Records: small JSON files, written atomically (D1)

- **Where:** `/srv/buildserver/records` on the distro's ext4 (in `Q:\buildserver\wsl\ext4.vhdx`), mounted into the
  coordinator's slot (§9 F2). fastrund's own records (§9 F1) live on the same disk.
- **What:** `requests/<id>.json` (kind, inputs, sizes, state, times, slot, a result summary; at most 64 KB),
  `requests/<id>.events.jsonl` (one line per event, appended and flushed per line), `builds/<build id>.json` (the
  manifest), `slots/<slot id>.json`, `vms/<name>.json` (each kept build VM: disks, image, last use),
  `estimates.json`, `config.json` (reserves, priorities, timeouts). Logs, binlogs and evidence go to the store, never
  into JSON.
- **The write:** serialize → write `<name>.json.tmp-<pid>-<n>` in the same folder → fsync the file → rename it over
  `<name>.json` → fsync the folder. A reader reads whole files and never a `.tmp-` file, so it sees the old version or
  the new one. Start-up deletes `.tmp-` files a crash left.
- **One writer:** the coordinator runs one instance (`--max-instances 1`), with a lock per record; each record carries
  a `version`, and a write replaces only the version it read (compare-and-swap).
- **Lazy:** the coordinator keeps nothing the files don't hold; it can stop between any two writes.

## 7. Memory: what a slot really costs

**The chain, measured on 2026-10-25:**

```text
Windows       63.7 GB of RAM; 2.5–8.9 GB available during the tests; commit 133–147 GB used of 177–190 GB
 └ vmmemWSL     the WSL 2 VM: working set 18.1–25.5 GB, private bytes 23.5–31.2 GB; it follows what Linux uses
    └ Linux      31.2 GB + 8 GB of swap (WSL's defaults), ONE VM for every distro: docker-desktop (with other
                 sessions' VMs), Ubuntu, and the site's distro
       └ fastrund slot
          └ QEMU   resident = RAM_SIZE within 1–2 min of boot (the guest zeroes its free memory), until the balloon
                   takes some back; + ~0.4 GB of QEMU
             └ Windows guest  Tiny11 Core at rest: 1.4–1.9 GB used; its own page file takes MSVC's peaks
```

- **A VM costs its whole RAM_SIZE unless ballooned:** 4.08 GB resident for a 4 GB guest, 8.07–8.46 GB for 8 GB.
  Hence §3.4.
- **Memory the balloon takes reaches Windows at once:** −6 GB of balloon gave Windows +5.6 GB of available memory
  within 30 s; vmmemWSL's private bytes (its commit) fell with it.
- **The page cache:** Linux keeps file cache until it needs the memory, and WSL counts it as used. QEMU opens its disks
  with `cache=none`, so VM I/O adds none; big copies do (the 12 GB image copy pushed the WSL VM to its cap). The site
  drops clean cache after large transfers.
- **Not measured: KSM** (W2). It is one switch for the whole WSL VM (off today), and another session was measuring
  memory in the same VM. Windows guests keep their free memory zeroed, so KSM may merge much of it.
- **Raising WSL's 31.2 GB** (`.wslconfig` `memory=`) needs a restart of the WSL VM; it is not needed while the
  balloons keep VMs near their use.

## 8. Disk: the dedicated folder (E2)

### 8.1 Layout

```text
Q:\buildserver\
  wsl\ext4.vhdx            the site's distro disk (sparse from W1's restart on); inside it, /srv/buildserver:
                             images/<name>/     each image: data.qcow2 + windows.* + windows.boot (read-only)
                             slots/<id>/        an e2e slot's overlay (deleted with the slot)
                             vms/<name>/        a kept build VM: overlay + raw data disk
                             exchange/<slot>/   the guest's share: source bundles in, artifacts out
                             records/           §6
                             fastrun/           fastrund's store, scratch and data folders
  store\                   artifacts as plain files (layouts, zips, logs, binlogs); 40 GB, oldest out first
  git\agentmaster.git      the bare mirror the host agent keeps (the repository's packed history is 198 MB)
```

### 8.2 Budget

| Item | Size | Measured / expected |
|---|---|---|
| the Tiny11 Core base, shared by `am-e2e` and `am-build` | 9.2 GB | measured |
| the `am-e2e` layer | ~2 GB | expected (Python, PowerShell 7, PortableGit, the wheel cache) |
| the `am-build` layer | 20.3 GB | measured as built (§16.12; 22.3 GB of files): Build Tools, PowerShell 7, Git, the seal. The test install of Build Tools alone (§16.2) was 18.5 GB |
| `am-install` | ~13 GB | expected (Tiny11's ISO is 5.3 GB) |
| a build VM: overlay + data disk (two worktrees, the caches) | 58 GB | measured as built (§16.12): the data disk 55.3 GB with the `release-dev` (~29 GB) and `debug-dev` (~26 GB) worktrees and vcpkg's binary cache, the overlay 2.6 GB |
| e2e overlays | 1–3 GB each | deleted with the slot |
| the store | 40 GB | a budget, oldest out first; as built: no budget yet, ~0.6 GB per Release build id (2.2 GB for five) |

- **It fits since W3:** Q: had 31–70 GB free during the tests (another session's Tiny11 build was writing ~40 GB there
  too), with 15 GB kept for other work, so a build VM did not fit; the owner freed 170 GB+ (2026-10-26), and with the
  images, both worktrees and five build ids the site's disk is 102.6 GB on Q:, with 161 GB still free.
- **Space goes back in two steps:** what a guest deletes is unmapped in its disk file (`discard=unmap`; measured: a
  64 GB data disk held 92 MB after its test files were deleted), and the distro's ext4 (mounted with `discard`) frees
  it. Q: gets it back only once the VHDX is sparse (§5.2); before that, the distro keeps it for its next files.

## 9. What fastrun must gain (the owner's project)

Read in `K:\source\fastrun`:
- an app takes no limits (`AppReleases.cs`); a run outlives its caller, but a call sets no per-run limits and
  `Runs.Stop` ends every run of a release on a node (`proto/fastrun/v1/fastrun.proto`);
- a slot gets no devices, and a writable root gets eleven capabilities (`Runtime.cs`);
- with no ServiceAccount, releases, apps and schedules answer `UNAVAILABLE` (`Kube.cs`);
- with no cgroup v2 controllers, slots run in fastrund's own cgroup (`Spawner.cs`, `SetUpCgroups`).

| # | Feature | Why | Done when |
|---|---|---|---|
| F1 | a file record store (`FASTRUN_RECORDS_DIR`) used when no ServiceAccount is mounted: the same calls as `Kube.cs`, each record a JSON file written as in §6, watches in-process | releases, apps and schedules on homepc (D1) | fastrun's conformance test passes on homepc, and a `kill -9` mid-write leaves every record readable |
| F2 | volumes that outlive runs, and mounts of node paths on an allow-list | records, VM disks, images, exchange folders | a volume outlives runs, revisions and fastrund restarts |
| F3 | VM slots: devices from an allow-list (`/dev/kvm`), root and a writable root, more capabilities from an allow-list if dockur needs them, and a network namespace of the slot's own with a user-mode uplink (slirp4netns or pasta) | Tiny11 VMs; each VM's passt binds its forwarded ports (3389) inside its slot, never in the namespace every WSL distro shares | two dockur VMs boot side by side in slots with user-mode networking |
| F4 | per-run limits that may lower the release's: memory, CPU, processes | a slot sized per request | a run with a lower limit is held to it (needs cgroup v2 on homepc: W1) |
| F5 | one run by its id: start returns the id; a watch streams its state; a stop of that run alone (SIGTERM, a grace period, then kill) | VM runs of hours; several VMs of one release; clean Windows shutdowns | the coordinator restarts mid-build, finds its run by id, and stops it alone |
| F6 (later) | freeze and thaw a run | pause under pressure | needs cgroup v2 on homepc |
| F7 | capacity in the node status: memory total and available, CPUs, the running slots' grants | admission (§3.2) | — |
| F8 | a VM slot's memory control: set and read its balloon through QEMU's monitor socket in the slot | fluid slots (§3.4) | a slot's balloon follows a target the node sets |
| F9 | a node in a WSL distro: fastrund without Kubernetes (F1) on WSL's kernel, its ports reachable from Windows | homepc (§5.2) | fastrund 1.2.x runs ad-hoc and release runs in the `buildserver` distro |

On dock, also fastrund's pod memory limit and the LXC changes of §5.3 (E3).

## 10. The agents, the CLI and the e2e engine

- **The guest agent** (`amb-guest`, .NET 10, in every image) **talks HTTP**: it dials the coordinator through the
  VM's user-mode network and long-polls for its steps. ⚠ Never poll a share for instructions: the guest's SMB client
  serves a folder listing from its lease cache, and dockur's Samba is never told of a file written behind its back
  (measured: a host-written job file was never listed). The share stays for bulk files only (source bundles in,
  artifacts out), opened by exact name. The agent's steps: fetch the source bundle into the data disk's clone; build
  with that commit's `tools\Build-Agentmaster.ps1`; run a test or the e2e engine's guest half; write artifacts; stream
  logs; report the guest's memory every 10 s (the balloon's input, §3.4).
- **The host agent** (`amb-host`, .NET 10, a logon task outside every Agentmaster instance): the front door
  (`localhost:2107`, and a LAN port for Caddy only); starts the distro and fastrund on demand; keeps the bare mirror;
  copies artifacts from the exchange folders into `Q:\buildserver\store` and checks their SHA-256; reports Windows'
  available memory, free commit, C: and Q: free space and a full-screen game every 5 s; later runs installs.
- **The CLI `amb`** (.NET 10): `amb build release --at <commit>`, `amb test <build id> m5`,
  `amb e2e <build id> -- -m "not slow"`, `amb status`, `amb logs -f <id>`, `amb cancel <id>`,
  `amb artifacts <build id>`; `--wait-max 270` exits 97 while the request still runs; `--json` everywhere.
- **The e2e engine stays Python** (D12): its guest half runs unchanged in an e2e slot; its host half gets the build
  server as a second transport beside claude-fleet (a slot instead of a desktop, a fresh slot instead of a reset).

## 11. Source in, artifacts out

- **Builds come from commits, never from the live tree.** The host agent keeps the bare mirror
  (`Q:\buildserver\git\agentmaster.git`), fetched from `K:\source\Agentmaster` by path. Uncommitted work builds only as
  a snapshot commit under `refs/buildserver/snapshots/<id>`; no branch or HEAD moves.
- **Into a VM:** a git bundle of what its clone lacks, written into its exchange folder.
- **Out of a VM:** the guest writes the layout, zip and logs to its exchange share; the host agent moves them into the
  store and records their SHA-256 in the build's manifest. Since 2026-11-13 a build also leaves its test artifact
  there (`m5-tests.zip`, the commit's engine harness compiled in the same tree), which `amb test` runs in another VM:
  tests and e2e use what the build produced, never a compile of their own (§2).
- **The build steps come from the commit; the install steps from the host agent's versioned copy**
  (`buildserver/steps/`).
- **Purge decisions:** the build-install skill's triggers (`SessionModels.h`, `SessionRegistry.*`, any `.idl`, widened
  for a TerminalControl `.idl`), new data members in a TerminalApp header, or `--purge force`; one purge and retry
  after a link error on a symbol the source defines.

## 12. Life cycle and stability

| Step | Measured |
|---|---|
| start the distro (cold / running) | 0.52–0.79 s / 0.33 s |
| make a slot (overlay + a sparse data disk) | under 1 s |
| VM start → guest agent ready | 30–44 s (75 s once, while Windows had 2.9 GB available); a changed VM configuration costs two extra reboots the first time (99 s) |
| inside that: QEMU + UEFI, then from Windows' kernel: desktop, agent started, share answering | ~7 s; then 12.6–22.7 s, ~22 s, 24–32 s |
| graceful stop (ACPI shutdown) | 7.6–9.9 s idle; 13.6 s with Agentmaster open |
| image install (Tiny11 Core, ISO cached / with download) | 12½ / 16½ min |
| VS Build Tools install in the image | 27.9 min, its 4.8 GB download included (exit 0, no reboot); then ⚠ 30+ min of servicing (TiWorker) unless stopped |

- **A request's states:** `pending → starting → running → collecting → succeeded | failed | cancelled | no-capacity |
  lost`, each change an event line.
- **Heartbeats:** the guest agent every 10 s (2 s after a failed one); a slot silent for 3 minutes is stopped and its
  request marked `lost` (a site may set another limit: `AMB_GUEST_SILENCE_MINUTES`, the worker machine 10, §5.5); a
  build is retried once. A slot whose VM stops by itself is given up sooner: the slot manager asks its driver every
  15 s whether it runs, and two "not running" answers in a row end the request `lost` (29 s after a killed QEMU,
  measured), with the slot's last output lines in the reason.
- **The hello:** a guest has 10 minutes from its VM's start to its agent's hello (a site may set 5-60:
  `AMB_GUEST_HELLO_MINUTES`, the worker machine 20, §5.5; an install always 120), else the request is `lost`. The
  guest-ready event gives both halves: "ready after N s (Windows up M s)", N − M being the firmware and boot loader.
- **A build cut off mid-step** (its slot lost or cancelled) leaves truncated outputs on the kept VM's data disk (a
  precompiled header, 2026-11-12: C1852 at the next build). The VM's record lists the worktree while its build step
  runs and takes it off when the step ends (`VmRecord.Interrupted`); a worktree still listed is purged by its next
  build, whatever that build asked.
- **Restarts:** the coordinator reads its records and fastrund's runs (F5) and carries on.
- **The homelab is not needed** for homepc work once the dockur image is in the distro.
- **Coexistence:** hand builds of the stock tree keep working; the allocator sees their memory as load it does not own.

## 13. Plan

Each phase needs the owner's go to build and deploy, and ends with checks a run proves. **The order** (proposed
2026-10-25 and started the same day at the owner's "kindly begin implementing"): the proofs that could still change
the design come first; the e2e lane comes before builds, because e2e fits this PC's memory and disk today and builds do
not; and the Agentmaster side does not wait for fastrun's features. **The starting point** is what agents did by hand
until now (`Q:\agentmaster-e2e`): private builds from a source cache checked against a commit, under the build lock and
in a Job object (`sessionstart-build\build_controller.py`), packaged and checked with their PDBs, and e2e runs on
claude-fleet desktops whose creation alone took 549 s (`vm-setup-validation-20261024`).

**Phase 0, the proofs that can change the design:**

| # | Proof | State |
|---|---|---|
| P0.1 | the `buildserver` distro on Q: (sparse after W1's restart); fastrund 1.2.x in it: ad-hoc runs, its ports from Windows, its idle cost | **passed 2026-10-25** (§16.9): the distro made by `site/sitectl.py create` in 11.5 s; production's fastrund image in it answers `/healthz` from Windows 0.36 s after `podman run`, runs ad-hoc scripts (the first 2.6 s after its start, then ~15 ms from Windows), 30 MB resident; found: Windows reaches it only at the distro's address, its HTTPS registry pulls fail (plain HTTP through Traefik works), slots run without cgroups |
| P0.2 | the slot chain through the coordinator: a base image installed by a request, then booted through an overlay, one command through its guest agent, a graceful stop | **passed 2026-10-25** (§16.10): `am-base` made from Tiny11 Core in 13.1 min (the agent's hello after 751 s), booted and ready 43 s after the request, `ver` run, gone 9 s after the shutdown step; found: a boot must pass the image's own dockur `VERSION`, or dockur reinstalls Windows over the slot |
| P0.5 | e2e on Tiny11 Core: a few suites on Core and on a full Windows 11 desktop, side by side (decides whether `am-e2e` is Core or regular Tiny11) | **passed 2026-10-25** (§16.11): the same build and 48 tests of six suites on `am-e2e` and on a claude-fleet desktop: the same outcome on 45; the 3 that differ are the TAB-K1 race's timing (two parametrized probes, a `needs_fix` defect of that build, on opposite sides in the two runs) and one UI Automation COM error on the full desktop. Test times equal (24.9 / 25.3 min). **`am-e2e` stays on Tiny11 Core** |
| P0.4 | a full build in a VM, cold and incremental, against native (W4: over 2× native → the host lane) | **passed 2026-10-26** (§16.12): the same Release build of 6482adbde at the same parallelism (`/m:2`, `CL_MPCount` 2): cold 2,278.6 s in the build VM against 1,955.3 s natively (**1.17×**); incremental to d6ba4fee6 360.0 s against 275.6 s (**1.31×**). Release, not Debug: the first build served the MVP too, and Release compiles the most. **Builds stay in VMs** (W4) |

**Then two tracks in parallel:**
- **Track A, fastrun** (its repository, in a worktree of its own; tested on this PC's node and fastrun-next, never on
  dock's production until Phase 5): F9 + F1 → F2 + F3 → F5 → F8 → F7. F4 and F6 wait for W1's cgroup v2.
- **Track B, this repository:** the phases below. Until Track A's VM slots exist, Track B starts VMs through a
  stand-in (rootful podman + dockur, what the proofs used) behind ONE slot interface; the fastrun driver replaces it in
  Phase 2, so the finished system runs every slot on fastrun (D3).

| Phase | Delivers | Done when |
|---|---|---|
| **P1, e2e on demand on this PC** | the image script, the Tiny11 Core base with the guest agent, the `am-e2e` layer; the guest agent (HTTP), the host agent (front door, wakes the distro, the store), a minimal coordinator (records, one site, §3.2's reserves; a VM boots at its grant), the CLI, the e2e engine's second transport; `amb import <zip>`: a hand-built zip or a GitHub release as a build id, so e2e works before builds exist | `amb e2e <build id>` runs a suite in a fresh VM and leaves nothing behind, in every outcome |
| **P2, fluid memory, on fastrun** | balloons, pressure handling (§3.5), pending with timeouts, several VMs at once; KSM measured (W2); the slot driver switched to fastrun; the coordinator a fastrun app | two e2e VMs side by side while Windows keeps its 6 GB; a request under pressure waits and starts by itself, or ends `no-capacity` |
| **P3, builds** (after P0.4, W3) | the `am-build` layer sealed with servicing idle; build VMs kept 10 minutes; the mirror and bundles; artifacts into the store; `amb build`, `amb test m5\|syntax` | a Debug build of HEAD gets a build id and its artifacts; two identical requests → one build; nothing written to K:; `amb e2e <that id>` closes the loop |
| **P4, the install lane, then `install`** | `am-install` from regular Tiny11; the install suites and a weekly full run on it; `install` of a build id through the swap script | a dev install of a build id; an injected failure after the swap's stop rolls back |
| **P5, dock** (E3) | dock's e2e slots | an e2e run lands on dock by its score while homepc builds |
| deferred | `publish` (D11), freeze (F6), the host lane (D10: P0.4 did not call for it) | — |

**Phase 1 as built (2026-10-25; [`README.md`](README.md)):** its done-when holds on this PC: `amb e2e <build id>` ran
the smoke suite on an imported 0.8.1.0 build in a fresh `am-e2e` VM and passed in 2 min 11 s, and each outcome (passed,
failed, cancelled, a lost VM) left no container, slot folder or share behind (§16.10). It differs from the table in
three ways: there is no host agent yet (the coordinator reads Windows' numbers through WSL's interop, and `amb` wakes it
through `coordinator-up.sh`); the e2e engine's second transport is the guest agent's run step (run_suite.py and
provision.ps1 run unchanged, with the slot's share mapped to Z:); and each slot has a liveness watch (a VM that stops by
itself is given up within ~30 s), which the table did not list. P0.5 passed (§16.11), so the e2e image stays on Tiny11
Core. Still owed for Phase 1's own scope: a full-suite run on `am-e2e` (`--run-timeout`: it takes hours).

**Phase 3's MVP as built (2026-10-26; [`README.md`](README.md) "Builds"):** `amb build [<rev>]` builds a commit in the
kept build VM `build-1`, into a build id whose portable zip, layout zip, symbols zip, `build.log` and `build.json` sit in
the store with their SHA-256; `amb artifacts` lists them and `amb fetch` copies them to `Q:\buildserver\out\<build id>`.
Its done-when holds on this PC, checked on the real site by [`tests/site_build.py`](tests/site_build.py): a Release
build of HEAD (4115b1067) got build id `b20261026-3` 11.7 min after its request; an identical request answered with that
id in 0 s; `amb e2e` passed the smoke suite on it; `amb fetch` copied its zip and checked the hash; no slot was left;
and K: was only read (§16.12). It differs from the table and from §2, §5.1, §8 and §11 in these ways:
- **Release is the default and what the check built**, not Debug: Release is what e2e runs and what P0.4 measured. A
  Debug build's binaries link the debug UCRT (`ucrtbased.dll`, which only the Windows SDK installs), so its portable zip
  runs on no PC without the SDK, `am-e2e` included. A Debug build of HEAD works the same way in its own worktree:
  `b20261026-4` (4115b1067), cold, 23.9 min from its request (§16.12).
- **Not built yet:** `amb test syntax` (`amb test m5` is built since 2026-11-13: each build compiles the harness into
  its `m5-tests` artifact, and the test runs that artifact in a fresh VM, §16.18); purge `auto` (`none` is the default, `force` deletes the worktree's build
  outputs first); the store's budget (each Release build keeps ~0.6 GB, and nothing deletes builds yet). Built since
  (2026-10-29, 25c320417): snapshot commits of uncommitted work (`amb build --snapshot [-- <paths>]`: a reproducible
  commit made in a private index under `refs/buildserver/snapshots/`, as §11 asks; the CLI makes it, the mirror fetches
  it, the build checks its parent) and the binlog (a `Directory.Build.rsp` with `-bl` beside the solution for the
  build's duration, which msbuild reads by itself, so a commit of any age gets one; kept as `build.binlog`).
- **The VM shuts down after each build** instead of staying up 10 minutes: the next build boots it again in 27–38 s.
  One build VM, one build at a time: a second identical request waits for the VM, then answers with the first's id.
- **The mirror and the store are the coordinator's, inside the distro** (`/srv/buildserver/git`,
  `/srv/buildserver/store`), not a host agent's on Q: (there is no host agent yet); `amb fetch` streams files out
  through the API, checking each SHA-256.
- **The build VM's data disk** is a sparse 128 GiB raw file (`vms/build-1/data-disk.raw`, D:) on its own virtio-scsi
  controller with `discard=unmap`, holding one worktree per configuration × identity (`D:\src\release-dev`, …), each
  with its own submodule clone, and vcpkg's binary cache; the guest's page file stays on C:. A VM made over an older
  `am-build` (another image stamp) is discarded and made anew.
- **No balloon controller yet** (P2): the build VM keeps its whole grant (8.8–16 GB) while it runs, and `/m` and
  `CL_MPCount` follow that grant (2 × 2 below 10 GB, 2 × 3 below 14 GB, else 3 × 3).
- **W1 was not needed:** the site's disk is not sparse, so it keeps what a build frees for the next one; Q: had room
  once the owner freed it (W3).

**Phase 4's install as built (2026-10-29, 25c320417; [`README.md`](README.md) "Installs"):** `amb install <build id>
--instance dev|production` is a request of its own kind (Deploy: the kind Install already makes base images) that the
coordinator runs with no slot. The table's "install of a build id through the swap script" holds: on dev, a dry run, an
install of `b20261028-3` (0.0.1.39 @ Debug-B → 0.0.1.40 @ Debug) and an install with an injected failure after the
swap's stop (the old version relaunched, the staged folder put back, the request `ROLLED BACK`) all ran as designed
(§16.13). It differs from the design in these ways:
- **No host agent:** the coordinator runs the Windows side (`steps/install/install-build.ps1`) with Windows'
  PowerShell 7 through WSL's interop. Measured first: a process started that way from the coordinator's daemon descends
  from wslhost.exe ← wslservice.exe ← services.exe and runs in the user's session, so no Agentmaster instance is among
  its ancestors: the swap's self-hosting guard passes and the stop cannot kill it, which made the one-shot scheduled task
  of the hand installs (CLAUDE.md *The swap script*) unnecessary.
- **The steps come from two places:** the install script is the build server's own (deployed with the coordinator, as
  §11 says); the swap and lock scripts are the newest COMMITTED copies on the repository's branch
  (`refs/heads/agentmaster`, from the mirror), not a copy under `buildserver/steps/`: one swap script, with every rollback
  fix, and never a working tree's half-done edit.
- **Whom it waits for:** the session that asked, when it is one of the instance's (found by the CLI's nearest
  claude.exe ancestor, else by the claude.exe its `CLAUDE_PID` names: a script run with `bash script.sh` breaks the
  Windows process chain), must be at rest for 15 s (its last message is written before the swap ends its claude); the
  other sessions are not waited for unless asked (`--wait-others`), the owner's choice of 2026-10-20.
- **Its checks** are the hand installs': the instance a loose registration on one folder of its pair, the other folder
  idle, the zip's SHA-256, the manifest's package and version, the key binaries, the commit baked in TerminalApp.dll, no
  binary of the running layout missing; then the build-launch mutex and the registration checked again under it, and a
  60 s watch of the new instance. A failure before the swap puts the folder back; a folder the instance runs from is
  never removed.
- **Checked in the zip, unpacked under the lock** (2026-12-04, item 4 of the hazard audit, the owner's pick "Stage
  after the waits"): the checks read the layout inside the zip before any wait, and the zip, held open read-only from
  its hash on, is unpacked into the free folder only under the build-launch mutex, right before the swap (about 4 s for
  a release layout), the files on disk compared with the zip's list. Unpacked first, the layout sat in the free folder
  through the waits (31 minutes on 2026-12-03), where a local hot deploy, which targets exactly that folder, would have
  been swapped in unchecked, and a refused swap's put-back would have deleted it. A free folder that changed while the
  install waited moves aside and is kept after the install (the result's `keptAside`).
- **The same build is left alone** (2026-11-04): an instance whose running TerminalApp.dll is the build's, byte for
  byte, is not swapped (nothing staged or stopped; the request succeeds) unless `--reinstall`. The day it was added, a
  session inside production ran its install from a script: the CLI missed the requester, the swap cut that session's
  turn off, Claude Code continued the turn after the restart and it ran the script again, six repeats of one build in
  9 hours ([`README.md`](README.md) "Installs").
- **Not built:** an installed MSIX as the starting point (refused: `-ReplaceInstalledPackage` and its rollback bundle
  stay a person's step), the install lane and `am-install` (P4's other half), a weekly full run.

## 14. Decisions

**Made by the owner and the measurements:** E1 → §3; E2 → §5.2, §8; E4 → §4; E5 → §3.2 and §16. W3 → the owner freed
170 GB+ of Q: for builds (2026-10-26; Q: had 160 GB free after the first builds). W4 → builds stay in VMs: P0.4
measured a full Release build at 1.17× native cold and 1.31× incremental, under the 2× limit (§16.12); the host lane
(D10) stays deferred.

**Open:**

| # | Decision | Recommendation |
|---|---|---|
| E3 | the homelab changes for dock's Windows slots (§5.3) | after P3; with its priority, dock then takes e2e first |
| W1 | one restart of WSL's VM, which ends every container and other sessions' desktops: it brings cgroup v2 (for per-run limits and freeze on homepc: WSL 2.3.24 → 3.0.3, WSL dropped cgroup v1 in 2.5.1, together with a Docker Desktop that supports it; 4.35.1 here, from October 2024) and makes the site's disk sparse (§5.2) | not needed to start (VMs are bounded by QEMU and the balloon; the distro reuses its own free space). When wanted: at a quiet time, after reading both release notes |
| W2 | KSM in the WSL VM | measure it when no other session measures memory there; then decide |

## 15. Risks

| Risk | How it is contained |
|---|---|
| builds are slow in a VM: the guest's disk does ~2,000 random I/Os per second | measured 1.55× on the engine harness and, by P0.4, 1.17× on a full cold Release build and 1.31× on an incremental one, at equal parallelism (§16.12); above 2× builds would take the host lane (D10) |
| Tiny11 Core lacks something a build or the app needs, and cannot be serviced | measured: the app runs, and Build Tools installs (exit 0); ⚠ its servicing worker then ran for 30+ minutes, so the build image is sealed only with servicing idle (TrustedInstaller stopped, checked at the next boot) |
| a test passes on Tiny11 Core where a user's Windows 11 fails, or the reverse | P0.5's side-by-side run; the install lane and a weekly run on `am-install`; no build tools in e2e images |
| dockur's Core ISO is old (November 2025) and gets no updates | VMs are LAN-only, take no inbound connection, live for one request or a few minutes after it, and run only this repository's code; a fresh base from Tiny11 Builder's engine when needed (§4.1) |
| the WSL VM fills (other sessions' VMs, page cache) | the allocator reads its free memory; balloons shrink first; the site drops clean cache after big copies |
| dockur wipes an image folder without `windows.boot` | the image script writes the marker and checks it before every boot; images are read-only to slots |
| dockur reinstalls Windows over a slot whose `VERSION` differs from the one the image was installed from (it compares `VERSION` with `windows.base`; measured: a boot without it downloaded the 7.7 GB Windows 11 ISO) | the slot driver reads the version from the image's `windows.base` and refuses an image without one (`PodmanSlotDriver.ImageVersion`); a slot that never says hello is stopped and deleted at its hello timeout |
| the fastrun features take longer than planned | the proofs ran dockur under podman; the coordinator's design does not depend on how a slot starts |
| dock's thin pool fills | dock takes e2e slots only, after E3, with ~20 GB counted against the 80 % alert |

## 16. Measurements

### 16.1 This PC (2026-10-25)

- Windows 11 Pro 26200, i9-13900K (32 threads), 63.7 GB of RAM. During the tests: 2.5–8.9 GB available; commit
  133.3–146.7 GB used of a 177.1–190.1 GB limit (the page file on C: grows and shrinks); C: 70.9–84.3 GB free; Q:
  70.4 → 27 GB free (the test distro's disk grew to 30.8 GB; another session's Tiny11 build wrote ~13 GB); K: 10.3 GB.
- WSL 2.3.24.0, kernel 5.15.153.1-2, no `.wslconfig`: one VM of 31.2 GB + 8 GB of swap for `docker-desktop`, `Ubuntu`
  and the test distro; cgroups hybrid (all controllers on v1); `/dev/kvm` in every distro; KSM present and off;
  `kvm_intel`: `nested=Y`, `enlightened_vmcs=Y`, `enable_apicv=N`.
- Docker Desktop 4.35.1 (engine 27.3.1). Other sessions ran two dockur VMs of 8.2 and 5.3 GB during the tests.
- vmmemWSL: working set 25.46 GB and private bytes 31.19 GB at the fullest; 18.06 / 23.48 GB after our VM gave 6 GB back.

### 16.2 Tiny11 Core 25H2 in dockur 6.05 (QEMU 11.1.0), 4 vCPUs

| What | Measured |
|---|---|
| ISO download (3.3 GB, archive.org) / check | 3 min 59 s / 9 s |
| install, container start → guest agent ready | 16 min 34 s (12 min 26 s without the download); Windows' own record of that first boot: 203.6 s |
| system disk (qcow2) after install / after four boots and an app | 9.2 GB / 12.1 GB |
| Windows / WinSxS / page file | 7.79 GB / 0.39 GB / 1.4 GB (with 4 GB of RAM) |
| at rest (4 GB guest, 389 s up) | 2,380 MB available, 1,427 MB committed, 131 processes, 93 services |
| running and trimmable | WSearch, SysMain, DiagTrack, Spooler, DoSvc, lfsvc, CDPSvc, TermService, SearchHost, StartMenuExperienceHost, msedgewebview2 |
| present | msiserver, AppXSvc, BITS, Task Scheduler, winget, WebView2 122.0.2365.106, BalloonService, .NET Framework 4.8.1 (release 533509), PowerShell 5.1 |
| absent / off | Windows Update (disabled; UsoSvc gone), Defender (disabled), the VC++ runtime, Edge, hibernation; optional features cannot be listed |
| Agentmaster v0.8.0 portable | unzip 10.4 s; runs and draws (window, side panel, PowerShell tab, badge); 103 MB working set, 34 MB private; the guest's available memory −148 MB |
| VS 2022 Build Tools (the VCTools and UniversalBuildTools workloads with recommended components, SDKs 22621 + 26100, vcpkg, the .NET SDK) | exit 0, no reboot; bootstrapper 15.2 s, install 1,675.6 s (the 4.8 GB download at ~16 MB/s included); C: +14.59 GB (Program Files (x86) 15.6 GB, Windows Kits 3.35 GB of it; .NET SDK 9.0.319 1.01 GB; MSI package cache 0.93 GB; Windows Installer cache 0.67 GB), D: +3.93 GB (`D:\BuildTools`); MSVC 14.44.35207 (cl 19.44.35229), MSBuild; TiWorker then used 1,791 CPU-seconds until TrustedInstaller was stopped |

### 16.3 Boot, stop, slot

| What | Measured |
|---|---|
| VM start → agent ready, steady state | 30–44 s; 75 s once (boot main path 48.9 s by Windows' own record, while Windows had 2.9 GB available) |
| phases from Windows' kernel (the Docker-volume VM, fourth boot) | desktop 12.6 s; the agent's first report at 24 s |
| from an overlay in the test distro | 44 s (from the kernel: agent started 22.1 s, desktop 22.7 s, share answering 32.3 s) |
| graceful stop | 7.6 s, 9.9 s idle; 13.6 s with Agentmaster open |
| overlay + 64 GB sparse data disk | under 1 s |
| copy of the 12.1 GB image, `docker … tar | wsl.exe … tar` | 480.6 s (25 MB/s) |

### 16.4 Memory and the balloon

| What | Measured |
|---|---|
| QEMU resident, 4 GB guest / 8 GB guest | 4.08 GB / 8.07–8.46 GB, within 1–2 min of boot |
| balloon 8 → 3 GB / 8 → 2 GB | ~45 s / under 30 s; resident followed (3.07 GB) |
| balloon 3 → 8 GB | 17.9 s; resident back to 8.07 GB at once |
| what Windows got back from −6 GB | available 3.27 → 8.90 GB; vmmemWSL working set 25.46 → 20.51 GB |
| `free-page-reporting=on` | no effect for a Windows guest |

### 16.5 CPU, processes, files and compiling (guest: 4 vCPUs; host: 4 threads of 32)

| Test | Host | Guest |
|---|---|---|
| managed SHA-256, 1 thread | 1,318 MB/s | 1,200–1,279 MB/s (91–97 %) |
| managed SHA-256, 4 threads | 5,271 MB/s | 3,714–4,927 MB/s (70–93 %) |
| `cmd.exe /c exit`, per process | 109 ms (Defender on the host) | 23–31 ms (no Defender) |
| 5,000 files of 4 KB: create / read / delete per second | 2,012 / 17,033 / 10,174 (Q:) | 1,143–5,560 / 33,802–42,547 / 7,211–11,310 |
| the engine harness: 63 C++20 files (62 objects + the link) at /MP4 | 69.9 s, 69.2 s (MSVC 19.44.35228) | 107.5 s with servicing stopped (1.55×; CPU 79 %, peak commit 3.9 GB); 115.6–158.2 s while TiWorker ran (CPU 96 %) |

### 16.6 Disk

**Host level** (fio in an Alpine container, 2 GB file, 15 s per test, O_DIRECT unless noted):

| Where | random 4K write / read, QD32 | sequential 1M write / read, QD4 |
|---|---|---|
| a Docker volume (C:) | 46,705 / 71,695 IOPS | 2.09 / 4.28 GB/s |
| the test distro's disk (Q:) | 64,092 / 87,624 IOPS | 4.75 / 7.20 GB/s |
| an integrated distro's disk bound into a Docker Desktop container (Ubuntu, C:) | 52,439 / 99,667 IOPS (256 MB file, 10 s) | 1.55 / 4.32 GB/s |
| a bind of `Q:\…` | 4,858 / 5,126 IOPS | 0.16 / 0.17 GB/s |
| a bind of `C:\…` | 2,898 / 4,336 IOPS | 0.15 / 0.17 GB/s |
| the host's own Q: (DiskSpd, OS cache off) | 75,724 / 135,619 IOPS | 975 / 6,072 MiB/s (one thread) |

**In the guest** (DiskSpd, OS cache off, a 1 GB file written first so no read hits a hole):

| Attachment | random 4K overwrite QD32 / QD1 | random 4K read QD32 / 4×8 | sequential fill |
|---|---|---|---|
| virtio-scsi, raw, cache=none, aio=native (dockur's defaults) | 2,249 / 1,877 IOPS | 1,537 / 1,658 IOPS | 329 MB/s |
| virtio-scsi, qcow2 overlay, the same options | 2,035 / 1,700 IOPS | 2,024 IOPS | 353 MB/s |
| virtio-scsi, raw, cache=writeback, aio=threads | 3,324 / 2,925 IOPS | 3,667 / 2,902 IOPS | 177 MB/s |
| virtio-scsi with 4 queues, raw | 1,712 / 1,154 IOPS | 1,425 / 1,095 IOPS | 264 MB/s |
| virtio-blk with 4 queues, raw | 2,107 / 1,763 IOPS | 1,937 / 1,873 IOPS | 222 MB/s |
| the Docker-volume VM (qcow2 on C:), DiskSpd's own 2 GB file, writes into new space | 1,122–1,814 IOPS | (14,109–16,415: mostly holes) | 493 MiB/s at QD4 |

Every attachment lands at ~1,100–3,700 IOPS, at any queue depth: each I/O pays its way through nested virtualization
(`enable_apicv=N`), about 0.3–0.6 ms. Sequential work is fine; random work is the cost.

### 16.7 dock (a week of Proxmox RRD, and SSH on 2026-10-24)

32.8 GB of RAM, 26.6 GB used (median; 25.7–26.8) → 6.0–7.1 GB available; CPU 1.9–2.7 % of 16 threads; load
0.30–0.76; swap 0.01–1.07 GB of 8 GB; iowait 0.16 %. 7-Zip: 55,384 MIPS on its 16 threads, as much as this PC's 32
threads under their usual load (55,913).

### 16.8 What the tests made, and removed afterwards

- Made and removed: the Docker container and volume `bs-core11-install` and the fio volume `bsbench`; the test
  distros `bs-measure` and `bs-sparse` (unregistered, their disks deleted); the folders `Q:\buildserver` (the image
  copy, the VM disks, the tools, the results) and `C:\buildserver-bench`; a test folder in the Ubuntu distro. Q: was
  back to 70.9 GB free afterwards.
- Kept: the scripts in [`measure/`](measure/README.md) and the results in
  [`measure/results-2026-10-25/`](measure/results-2026-10-25) (JSON, and a screenshot of Agentmaster on Tiny11 Core).
- Not changed: either Agentmaster instance, fastrund, the homelab, any WSL or Docker Desktop setting; KSM stayed off.
- A graceful stop of the build VM took 15.4 s (after the Build Tools install).

### 16.9 P0.1: fastrund in the site distro (2026-10-25)

The real site distro, made by [`site/sitectl.py`](site/sitectl.py) `create`, and production's fastrund image in it,
by [`measure/p01_fastrund.py`](measure/p01_fastrund.py) (result: `measure/results-2026-10-25/p01-fastrund.json`).

| What | Measured |
|---|---|
| `sitectl.py create`: Alpine 3.22.7's minirootfs fetched and checked / imported / packages + configuration | 1.1 s / 0.8 s / 9.7 s; the disk 0.25 GB; podman 5.6.2 (cgroups v1, cgroupfs, overlay) |
| fastrund 1.2.1 (`fastrund:20261012-2`), privileged, host network, read-only root, releases off | API listening 15.7–50 ms after its start; the spawner "ready: cgroups off" ("no cgroup v2 here; slots stay in fastrund's cgroup") |
| `/healthz` from Windows at the distro's address, after `podman run` | 0.36 s |
| the same through Windows' localhost | refused: fastrund listens on `:::2200` (the IPv6 wildcard) and WSL 2.3.24's localhost forwarding passes only IPv4 listeners (a Python server on `0.0.0.0` was forwarded: 200 in 97 ms) |
| runtime images pulled from `https://registry.example.com` | refused at once: "The SSL connection could not be established", with or without `SSL_CERT_FILE`, while curl in the distro verifies the certificate (Let's Encrypt, TLS 1.3) |
| the same over plain HTTP through Traefik (`http://docker-registry.local`) | sh and bash ready 1.0–1.2 s after the start, .NET 3.7 s |
| the first ad-hoc script / the next nine (from Windows, NAT) | 2.6 s after the start / 3.5–26.7 ms, median 15 ms; every exit 0; the slot's cgroup is fastrund's container (`/libpod_parent/libpod-…`) |
| fastrund idle, the 30 s right after the runs / resident memory | 14.7 ms of CPU per second (production's nodes: ~0.6 ms, its rule 36; not measured settled) / 30.3 MB |
| `podman stop` (SIGTERM; fastrund ends its slots) | 0.22 s |
| a process started by a `wsl.exe -e sh -c '… &'` call | ends with that call; a podman container (conmon) keeps running |

### 16.10 Phase 1 on this PC: images, imports and e2e through the coordinator (2026-10-25)

Every row is a request to `amb-coordinator` 0.1.0 in the site distro, with the podman + dockur slot driver; times are
the request's own events (`amb logs <id>`).

| What | Measured |
|---|---|
| the base image: `images.py base` (Install, VERSION=core11, 4 GB / 4 vCPU) | 13.1 min in all: the Tiny11 Core ISO (3.3 GB) downloaded in ~6 min, the unattended install, the OEM bootstrap's agent hello after 751 s, a graceful shutdown and the commit 38 s later; `am-base` = 9.8 GB of files (data.qcow2 9.2 GiB) |
| a boot without `VERSION` (the first smoke run) | dockur printed "Detected that the VERSION variable was changed", moved the overlay to `backups/`, downloaded the 7.7 GB Windows 11 ISO and started its setup; cancelled after 5 min, slot gone within 1 s. Fixed: a boot passes the image's own version (`windows.base`) |
| P0.2: `amb smoke --image am-base` (2 vCPU) | ready 43 s after the request (overlay < 1 s, boot, logon, bootstrap, hello); `ver` → 10.0.26200.7171; the slot gone 9 s after the shutdown step |
| the e2e layer: `images.py e2e` (6 GB / 4 vCPU, score 0.50: 11.1 of its preferred 22 GB of disk) | 2.6 min: Python 3.13.9 downloaded in 6.8 s and installed in 26.1 s, provision.ps1 60.5 s, trims 5.4 s; `am-e2e` = 2.1 GB of files over `am-base` |
| `images.py check --image am-e2e` | ready in 59 s; Python 3.13.9 + pytest 9.1.1, Claude Code 2.1.291, Git Bash 5.3.15, PowerShell 7.6.8, the hosts guard, the layer's default build 0.8.0.0 |
| `amb import` of a 233 MB portable zip | 3 s: build `b20261025-1`, version 0.8.1.0 read from its `.am-version`, SHA-256 checked again when an e2e run stages it |
| `amb e2e b20261025-1 -- suites/test_smoke.py -v` (8 GB / 6 vCPU) | **passed** in 2 min 11 s: ready 63 s, staging < 1 s, provision 34.8 s (only the build under test extracted, 16.0 s; every other step skipped from the layer's cache), the suite 25 s (the test 21.8 s), shutdown 7 s; results kept in the store (`requests/<id>/`: status, progress, the zip with pytest.log, junit.xml and the mock's requests); no container, slot folder or share left |
| the same with a suite path that does not exist | `Failed` in 1 min 51 s (pytest exit 4), `amb` exit 1; nothing left |
| `amb cancel` during `suites/test_prompt_queue_runner.py` (26 tests; the first passed in 79.1 s) | `Cancelled` 3–4 s after the cancel; nothing left (a cancelled run keeps its events, the progress lines included, not its files) |
| a lost VM: QEMU killed inside the slot during a 600 s step | `Lost` 29 s after the kill ("its VM stopped by itself"): the slot manager's liveness watch asks podman every 15 s and gives a slot up at the second "not running"; without it the silence limit (3 min) would have ended it, and during a boot only the hello timeout (10 min). Nothing left |
| the site's disk | `ext4.vhdx` 23.4 GB on Q: holding 12.4 GB: it is not sparse (W1), so the 3.3 GB and 7.7 GB ISOs' blocks stay allocated; ext4 reuses them. Q: 26.1 GB free afterwards |
| the guest's route to the coordinator | dockur's passt (guest 10.0.2.100, gateway 10.0.2.1) → the container's slirp4netns, which maps 10.0.2.2 to the distro's loopback → `0.0.0.0:2207` |
| a request under pressure (an `images.py check` of `am-e2e` while a claude-fleet desktop held 8 GB) | `waiting: homepc: memory` for 20 min (Windows had 6.2–6.3 GB available: homepc's share 0.2 GB), then placed by itself 16 s after the desktop was deleted, with a partial grant (3.2 of its preferred 4 GB, score 0.80); ready in 60 s; the screen 1600×900; the VM stopped by itself 7 s after its shutdown step |

### 16.11 P0.5: e2e on Tiny11 Core against a full Windows 11 (2026-10-25)

The same build (`b20261025-1`: `Agentmaster_0.8.1.0_x64.zip`, SHA-256 `cc9e69c99828…`, from 4a889f147) and the same six
suites at e2e commit 8310c1917 (`test_smoke`, `test_tab_menu`, `test_side_panel`, `test_accessibility`,
`test_workspace`, `test_cli`: 48 tests), once in an `am-e2e` slot through `amb e2e` (request r20261025-101340-29b0e6),
once on a claude-fleet desktop (`am-e2e-1`, the fleet's Tiny11 25H2 golden image) through `e2e/host/e2e_run.py`
(run `p05-full-20261025`), one after the other, each at 8 GB / 6 vCPU. Compared by
[`measure/p05_compare.py`](measure/p05_compare.py) (result: `measure/results-2026-10-25/p05-core-vs-full.json`).

| What | `am-e2e` (Tiny11 Core) | claude-fleet desktop (Tiny11 25H2) |
|---|---|---|
| until the suite starts | 58 s (boot to the agent's hello 57 s, staging) + provision 35 s (only the build under test) | create 67 s + provision 185 s (every tool from the persist cache) |
| the suite | 24.9 min of tests: 39 passed, 9 failed | 25.3 min of tests: 38 passed, 10 failed |
| per test | the same within noise (e.g. 25.3 / 26.6 s, 47.3 / 45.5 s, 31.9 / 31.9 s) | |
| after the suite | the VM did not stop by itself for 97 s (dockur's ACPI window; capped at 20 s since) | the desktop deleted |

- **Same outcome on 45 of 48.** Both fail the same 7 `needs_fix` tests (TCM-K2, SP-K3, TAB-K3 ×2, A11Y-K1 ×3: fixes
  that came after 4a889f147) and `test_panel_state_survives_a_restart` (SP-06; the '«' button had no rectangle after
  the restart on both, at either screen size), and pass the other 37.
- **The 3 that differ:** `test_closing_one_of_two_windows_keeps_its_claude_tab[400]` and `[475]` probe the TAB-K1 race
  at fixed delays after a tab switch; on this unfixed build the race was hit at 475 ms on Core and at 400 ms on the
  full desktop: timing, not the image. `test_a_shell_focused_reopen_starts_the_last_claude_tab` failed on the full
  desktop only, on a UI Automation COM error (`-2147220991`) while waiting for a dialog to close; it passed on Core.
- **The screen size was not the cause, but it is fixed anyway:** the slots came up at ~1024×768 (dockur's default
  EDID), the fleet's desktops at 1600×900; slots now get 1600×900 too (`PodmanSlotDriver.QemuArguments`), checked by
  `images.py check`.
- **Decision:** `am-e2e` stays a layer over Tiny11 Core (E4): nothing the suite does needed what Core leaves out, and
  a Core slot is ready for its suite in 1.5 min against 4.2 for a fleet desktop.

### 16.12 Phase 3's MVP and P0.4: builds in the build VM, against native (2026-10-26)

The VM rows are requests to `amb-coordinator` (the build job, the kept VM `build-1` with 8 vCPUs; its memory per row);
their times are the requests' own events and the wrapper's "Build OK in N s". The native rows are the same commits with
the same wrapper and parallelism on this PC, from a private clone on Q: under the build lock
([`measure/p04_native.sh`](measure/p04_native.sh); result: `measure/results-2026-10-26/p04-full-build.json`).

| What | Measured |
|---|---|
| the build image: `images.py build-image` (8 GB / 8 vCPU) | 24.6 min: Build Tools 17.14.37824.6 in 22.4 min (MSVC 14.44.35207, SDKs 22621 + 26100, MakeAppx, vcpkg, the .NET SDK), PowerShell 7.6.8 and PortableGit 2.56.0.3 from the staged downloads, VSSetup 2.2.16, the trims, the seal (TiWorker idle); `am-build` = 22.3 GB of files over `am-base`; `images.py check --image am-build` found every tool |
| the site's mirror: the first fetch / later ones | 92 s for 145 MB / 0–14 s |
| **the first build** (6482adbde, Release, dev; r20261026-061859-3d231a; 8.8 GB, `/m:2`, `CL_MPCount` 2) | placed once the site's page cache was dropped (Windows' available memory 12.6 → 15.1 GB); the VM's first boot ~2 min, D: made; the whole history as a bundle (140.3 MB) checked out in 46.5 s; "Build OK in 2,278.6 s" (38.0 min, cold: NuGet, DuckDB, vcpkg from source, every project); packaging 2.7 min; `b20261026-1`: the portable zip 201.9 MB, the layout zip 198.0 MB, the symbols zip 171.0 MB (16 PDBs matched; `TerminalThemeHelpers.pdb` missing, not required), `build.log` 0.9 MB; D: then held ~29 GB. 54 min from the request to the build id, ~10 of them the step waiting for msbuild's lingering processes (fixed since, below) |
| the same build natively (`p04_native.sh cold`) | "Build OK in 1,955.3 s" (32.6 min): **the VM took 1.17×** |
| **incremental:** 6482adbde → d6ba4fee6 in the same worktree (r20261026-074830-985d31; 9.6 GB; c586330f1's installer headers undone) | no bundle (d6ba4fee6 is reachable from the worktree's commit); the VM's boot 38 s; checkout 6.6 s; "Build OK in 360.0 s" (6.0 min); packaging 2.7 min; `b20261026-2` 10.2 min after the request |
| the same natively (`p04_native.sh incr`) | "Build OK in 275.6 s" (4.6 min): **1.31×** |
| **the acceptance check** (`tests/site_build.py`): d6ba4fee6 → 4115b1067 (r20261026-080522-444ac4; 10.9 GB, `/m:2`, `CL_MPCount` 3; c586330f1 redone and 36367404f's persistence files) | an incremental bundle of 0.1 MB, the VM's boot 27 s, checkout 4.1 s; "Build OK in 447.3 s" (7.5 min); packaging 164.1 s; `b20261026-3` 11.7 min after the request. The identical request: the same id in 0 s, no slot. `amb e2e` on it: placed 18 s after its request (once Windows had the build VM's memory back), the smoke suite passed, 2 min 40 s in all. `amb fetch`: 206.9 MB, hash checked. No slot left; K: only read. 7 of 7 checks |
| `amb fetch` of `b20261026-1`'s portable zip | 201.9 MB in 1 s, SHA-256 checked; a target on K: refused (exit 2) |
| **a Debug build** of 4115b1067 in a new worktree (r20261026-082909-883b8d; 16 GB, `/m:3`, `CL_MPCount` 3) | the first attempt (r20261026-082419-968ab6) failed at its checkout: the submodule's commit was recorded once for the VM, so the new worktree got no submodule bundle (fixed, below). Then: the VM's boot 37 s; the whole history with the submodule (140.4 MB), checkout 6.8 s (the failed attempt had fetched the repository); "Build OK in 1,237.0 s" (20.6 min, cold); packaging 93.4 s; `b20261026-4` 23.9 min after the request: the portable zip 123.9 MB, the layout zip 120.1 MB, the symbols zip 72.3 MB (16 PDBs matched), `build.log` 0.9 MB. The package step's output had no NUL left |
| an identical Debug request sent while it built (r20261026-083038-76d2f6) | `waiting: the build VM is busy with r20261026-082909-883b8d` for 22.4 min, then answered "build b20261026-4 exists" the instant the first ended, without a slot |
| the site afterwards | its disk `ext4.vhdx` 102.6 GB on Q:, holding 92.7 GB: the build VM's data disk 55.3 GB (two worktrees, Release ~29 GB and Debug ~26 GB, with vcpkg's binary cache) and its overlay 2.6 GB; the images `am-base` 9.1, `am-build` 20.3 and `am-e2e` 1.9 GB; the store 2.2 GB (five build ids); the mirror 0.2 GB. Q: 161 GB free |

- **Found and fixed on the way:** `Start-Process -Wait` in the build step waited for msbuild's reused nodes, the
  compiler server and `mspdbsrv.exe` (~10 min after "Build OK"); an older commit built after a newer one would have
  made git refuse an empty bundle (the plan is now "none" when the commit is reachable from the worktree's); a
  repeated request stuck in Starting (a request ends only from Running) and waited for memory and the busy VM (an
  existing build is now answered without a slot); a reused log name streamed the previous build's last lines (one log
  per request); UTF-16 output read as UTF-8 put a NUL beside every character of the package step's MakePri warnings
  (NULs are dropped from every event); the submodule's commit was recorded once for the VM, so a second worktree got no
  submodule bundle and its checkout failed in an empty clone (recorded per worktree, and a clone that lacks the commit
  asks for the whole history).
- **Made and removed:** the native reference clone and its build tree `Q:\tmp\p04-native` (29 GB), and a fetched test
  copy. Kept: the build VM's disks (they are the next build's), the four builds in the store (`b20261026-1` to `-4`),
  and the acceptance check's fetched zip in `Q:\buildserver\out\b20261026-3`.

### 16.13 Phase 4's install, snapshots and binary logs (2026-10-29)

The install rows are requests to `amb-coordinator` (the deploy job, no slot) against the dev instance, with build
`b20261028-3` (a purged Debug dev build of 64a3a4846: what dev ran, so its behaviour did not change); the session that
asked ran inside production. While they ran the PC had 3.3-7.2 GB available and 4.9-7.9 GB of free commit (the owner's
browser, a game and an IDE).

| What | Measured |
|---|---|
| a Windows process started through the distro's interop socket (`/run/WSL/1_interop`) by a detached daemon (setsid, its wsl.exe gone) | ancestry pwsh.exe ← wslhost.exe ← wslservice.exe ← services.exe ← wininit.exe; session 1 (the user's desktop); USERPROFILE C:\Users\ELI; working folder Q:\buildserver (the daemon's /mnt/q/buildserver) |
| `amb install … --dry-run` (r20261029-052053-6d078c) | 28 s from request to end: the scripts of refs/heads/agentmaster (25c320417) exported, the 121.0 MB layout zip staged in 3 s and its SHA-256 checked, Debug's older build (0.0.1.38) moved aside, 316 files extracted in 2.6 s, every check passed (AgentmasterDev 0.0.1.0, TerminalApp.dll bakes 64a3a4846, the same 316 files as Debug-B), the swap's -WhatIf plan (0.0.1.40 @ Debug, stop pid 34424), Debug put back as it was |
| `amb install …` (r20261029-052143-6045b9) | 2.5 min from request to end: staged and checked in 7 s; the requesting claude not one of dev's sessions (no wait); no dev session Running (2 open); the mutex; the swap's stop 11 s after its start (its own validation); drained 38.1 s; registered 0.0.1.40 @ Debug in 12.8 s; launched pid 22412: 55.2 s down (5.5-6.9 s on the quiet PC of 10-26 and 10-28: the drain is what the memory pressure slowed); the older build deleted; alive after the 60 s watch, no dialog, no trouble line |
| `amb install … --inject-failure after-stop` (r20261029-052756-7ea5e1) | Debug-B's older build (0.0.1.39) moved aside, the build extracted and checked; the swap stopped pid 22412, drained 4.4 s, failed on purpose, "rollback: relaunching the still-registered 0.0.1.40"; that version's GUI (pid 79168) seen ~5 s later; Debug-B put back (0.0.1.39); the mutex released; `Failed: ROLLED BACK: …`, amb exit 1; ~9 s down |
| `amb build --snapshot … -- buildserver/steps/install/install-build.ps1` | the snapshot c5f3cd907 of HEAD 25c320417 (the one named file over HEAD), its ref under refs/buildserver/snapshots/, the working tree, the index and HEAD unchanged. Its purged Debug build (r20261029-052923-e3a171, an 8-hour wait timeout) was queued at 05:29Z and waited `homepc: memory`: a build is admitted with 24 GB of free commit, and the PC had 3.3-7.9 GB |
| msbuild 17.14 (this PC's VS 2022) with a `Directory.Build.rsp` holding `-bl:<file>` beside a `.slnx` | the binary log was written (the build-step route of the binlog, checked on a scratch solution; the VM's Build Tools are 17.14 too) |

### 16.14 A slot's RAM on the site's disk: a memory cap and a swap file on Q: (2026-10-29)

The owner, after an e2e run of v0.8.1 waited for 19 GB of free commit: "Can the e2e system utilize the disk instead of
changing the os? so we will run but slower", then "Lets try to run a VM, disk only except ram. no commit ram usage". The
`am-e2e` image was booted the way `PodmanSlotDriver` starts a slot (4 GB of guest RAM, 4 vCPUs), with two additions: a
memory cap on its container (`--memory 1536m --memory-swap 9728m`) and an 8 GB swap file on the site's disk (fallocate,
mkswap, `swapon -p 10`, ahead of WSL's own swap, a vhdx on C:). The scripts are in [`measure/diskram/`](measure/diskram),
the samples in `measure/results-2026-10-29/diskram-samples.csv`; the container, the swap file and the folder were removed
afterwards. During the run the PC had 8.5–12.5 GB available and 8.8–13.9 GB of free commit, moved by the owner's
own programs (the WSL VM's charge stayed flat meanwhile).

| What | Measured |
|---|---|
| WSL's kernel 5.15.153.1, podman 5.6.2 (cgroupfs) | cgroup v1 with the memory controller and swap accounting (`memory.memsw.*`): `--memory` and `--memory-swap` work as they are, no WSL restart (W1 is not needed for this) |
| the container's resident memory | at the cap (1.50 GB) from 5 s after the start to the end, 4.5 min; 2.64–2.66 GB of the guest swapped to the file on Q: (2.85–2.93 GB of it in use); the cap hit 0.9 million times; never killed (`OOMKilled` false) |
| Windows' charge for the WSL VM (vmmemWSL's private bytes) | 4.43 GB before; a peak of 7.28 GB 5 s after the start (the guest zeroing its RAM faster than the freed pages went back to Windows); 6.13–6.20 GB from 50 s on: +1.7 GB for a 4 GB VM, where an uncapped one charges all of RAM_SIZE (§16.10); 5.45 GB after the cleanup and a drop of the page cache (WSL hands memory back gradually) |
| the guest | at its desktop (1600×900, the bootstrap's terminal in the taskbar) when its screen was read through QEMU's monitor, ~4.5 min after the start (an uncapped e2e slot's agent says hello after 57 s, §16.10); no agent was staged, so no step ran |
| swap traffic, the guest idle at its desktop | 3.9 MB/s in, 3.2 MB/s out (30 s of /proc/vmstat): 1.5 GB is under an idle Windows desktop's working set, so the guest keeps paging |

**What it means** (built the same day, §16.15): a slot can charge Windows only its cap, with the guest's RAM above the
cap on Q:, so its admission counts the cap, not RAM_SIZE. An e2e run (Agentmaster and several `claude.exe`) needs a
larger cap than an idle desktop. The first seconds' peak (+2.85 GB here) comes before the cap takes hold, so admission
leaves room for it (§3.2's capped margin).

### 16.15 Capped slots built, and the e2e VM tuned (2026-10-29)

The owner: "Finetune/optimize so we will use least performance while having e2e and agentmaster+os still runnable and
interfaceable." Built: `amb e2e` / `amb smoke` take `--ram GB` (the grant: a cap when the guest's RAM is larger),
`--guest-ram GB` (RAM_SIZE) and `--vcpus N`; a capped slot's container gets `--memory` and `--memory-swap`
(`PodmanSlotDriver.MemoryArguments`) and RAM_CHECK=N; coordinator-up.sh makes a 16 GB swap file on the site's disk
(`/srv/buildserver/swap/slots.swap`, priority 10) at every start; a capped request is admitted with §3.2's 6 GB commit
margin; every e2e and smoke run ends with a `slot memory:` event (the cgroup's peaks, its swap, its cap hits).

The tuning set: four tests the lost v0.8.1 run (an uncapped 8 GB / 6 vCPU VM on the same build, `b20261029-1`, and
the same pinned suite) had already timed: `test_the_selection_is_readable_on_every_surface` (UI Automation over every
surface, 80 s), `test_linked_lenses` (54 s), `test_two_sessions_keep_their_own_runner_modes` (two sessions and the
runner's settle, 125 s) and `test_a_turn_cut_off_by_a_quit_pauses_the_runner_and_holds_the_queue` (a restart of the
app, 117 s): 376 s in all.

| VM | Guest's hello after placement | Provision | The four tests | Its peak (cgroup) | Requests |
|---|---|---|---|---|---|
| 8 GB uncapped, 6 vCPU (the lost run) | 77 s | 38.7 s | 376 s, all passed | all 8 GB | r20261029-062014-6da298 |
| **2 GB cap, 3 GB guest, 4 vCPU** | 131 s | 37.1 s | **432 s (×1.15)**, 4/4 (×0.81–1.33 each) | 2.00 GB resident, 3.14 GB with swap, 1.13 GB swapped | r20261029-121609-551bea |
| 1.5 GB cap, 3 GB guest, 4 vCPU | 142 s | 52.0 s | the first test errored at ×2.75: Claude Code's input box did not show within the driver's 60 s; cancelled | 1.50 GB resident, 3.14 GB with swap, 1.64 GB swapped | r20261029-122659-3093fa |
| 2 GB cap, 3 GB guest, 2 vCPU | 128 s | 49.4 s | 539 s (×1.43), 4/4, `test_linked_lenses` ×2.73 | 2.00 GB resident, 3.13 GB with swap | r20261029-123608-9bc8ab |

**The choice:** an e2e VM is by default the 2 GB cap on a 3 GB guest with 4 vCPUs (`RequestDefaults`,
`E2eGuestMemoryMiB`): a quarter of the memory the PC gave an e2e VM before, for 15 % more time. 1.5 GB breaks the
suite's own waits; 2 vCPUs saves CPU (the PC's least scarce resource: 24 usable threads) at a risk of timeouts in the
UI tests. The guest uses all of its 3 GB (3.13–3.14 GB with QEMU's own), so a smaller guest would page inside Windows
instead. `amb e2e --ram 8` asks for the old uncapped VM.

### 16.16 dock as a build site (2026-11-06, read-only over SSH)

The owner asked how feasible a build on dock is. Measured on dock and on this PC's site the same morning:

| | dock | A build VM (this site's `build-1`) |
|---|---|---|
| CPU | Ryzen 9 6900HX, 8 cores / 16 threads, up to 4.9 GHz; load 0.85–1.35 (55,384 MIPS, §16.7) | 8 vCPUs, `/m:2`, `CL_MPCount` 3 |
| RAM | 30 GiB, both slots full (2 × 16 GB DDR5-4800; the board takes 64 GB); 24 GiB used, 6 GiB available, swap unused, memory PSI 0. VM 100 holds 16 GiB (its GPU passthrough pins all of it), PBS 4 GiB | at least 8 GB, 16 preferred (10.7 GB granted on 2026-11-04) |
| Disk | thin pool `pve/data` at 72.74 % of 794 GiB: 216 GiB free, ~58 GiB before `dock-pool-watch`'s 80 % alert | `am-base` 9.1 GB + `am-build` 20.3 GB + the VM's overlay 14.4 GB + its data disk 83.5 GB for three worktrees (~28 GB each): ~72 GB with one worktree |
| Virtualization | `/dev/kvm` on the host, `kvm_amd` nested = 1, PVE 8.4.21 | KVM |

- **No build fits today.** The free memory is 2 GB short of a build VM's minimum, and one worktree would take the pool
  past its 80 % alert (to ~82 %).
- **What would make it fit** (each one the owner's call):
  - **Memory:** VM 100 stopped for the length of a build (22 GiB available then), or 2 × 32 GB in the two slots.
  - **Disk:** VM 100's ten snapshots (on 2026-09-23 its seven 2024 ones alone held 114.5 GiB of the pool; the
    homelab's CLAUDE.md §9 #2), or a second disk.
  - **A slot driver for dock:** §5.3 plans e2e slots only, through fastrun in CT 113/114 (E3; D3 has fastrun manage
    dock's slots). A build VM would be simplest as a Proxmox VM made from a copy of `am-base` + `am-build`. Its guest
    agent would need a LAN path to the coordinator, which today serves this PC (127.0.0.1:2207) and the slots inside
    the site, and its bootstrap takes the agent from the slot's share (Z:), which dock does not have.
- **Expected speed, not measured:** dock's CPU gives as much as this PC's 32 threads under their usual load (§16.7),
  and a Proxmox VM's disk is the NVMe behind one layer of virtualization, not the ~1,100–3,700 IOPS of this site's
  nested VM (§16.6). So a build there should run at least as fast as in `build-1` (29.5 min for a purged Release build
  on 2026-11-04). Measure that before relying on it.
- **Later the same day:** PBS (VM 105) became an on-demand VM. It now runs only in a weekly window (Wednesdays
  20:20) and is off the rest of the week (homelab commit 9f95683, `pve/host-backup/install.txt` 3.10). dock's
  available memory rose from 6 to 9 GiB. By §3.2's rule (MemAvailable − 2 GB) that is 7 GB, still 1 GB short of a
  build VM's 8 GB minimum, so the memory fix above is still needed.

### 16.17 The worker machine's site (2026-11-12 to 11-13)

CT 803 on the worker machine (§5.5): an Intel Xeon E5-2690 v2 (10 cores / 20 threads, 2013), 128 GB, the site's data
on drive 2 (a Crucial BX500 1 TB behind a Smart Array P420i with its 1 GB flash-backed cache on), shared with
TraderLab's worker and the desktops of claude-fleet.

| What | Measured |
|---|---|
| base install (`am-base-0`, Tiny11 Core) | 88.1 min: archive.org's ISO 20-25 min, then Windows setup on 4 vCPUs (homepc 16.5 min in all) |
| the bootstrap's re-registration (`retask`, the worker's `am-base`) | 3.4 min; guests of 4 and 8 vCPUs over it ready in 29-30 s |
| the e2e layer (`am-e2e`) | 2.5 min |
| the build layer (`am-build`) | 89.5 min, the Build Tools install 87.4 of it (single-threaded Windows Installer; homepc 22.4) |
| the first cold Release build (`w20261113-1`, purged, 32 GB / 16 vCPUs, `/m:4`, `CL_MPCount` 3) | 104.7 min of build, 115 min from request to build id (homepc: ~43 min) |
| the first push of the source | 174 MB in 50 s; a day's commits later 0.2 MB in 0.7 s |
| `amb fetch` of a build's portable zip to this PC | 8 s, SHA-256 checked |
| a guest's hello over a layer image, the disk O_DIRECT, drive 2 quiet | 70-81 s (Windows up 33-36 s), five smoke runs, three of them at once |
| the same, drive 2 digesting a build's writes | 348, 556, 572 and 1065 s (that last guest's Windows up 26 s), and one past 600 s (Lost) |
| drive 2's reads and writes, lifetime average (host up 12.5 h, its builds included) | 43.4 ms per read, 20.3 ms per write (drive 1: 0.6 ms per read) |
| drive 2 during a slow boot | 213 reads in 15 s at 1.9 s each, 90 % busy; then 119 at 1.0 s, its writes at 0 ms in the controller's cache |
| drive 2's SMART (cciss,1) | 34 °C, no reallocated, pending, uncorrectable or corrected blocks, 8 % of its life used; 7.78 G pages programmed by its FTL against 1.27 G by the host (write amplification ~7) |
| a slow boot's guest, seen from the host | its vCPU threads halted (`kvm_vcpu_block`), 0.15 of a CPU; its slot's cgroup I/O pressure "full" 25 % (avg10) |
| a guest's hello with the slot disks through the host's page cache (`writeback`) | 54 s for the first boot after the change, 46 s (Windows up 19 s) for the next |
| an e2e smoke run (one test), request to result, with the cache warm | 2 min: hello 46 s, provisioning 29 s, the suite 30 s |
| the first e2e provisioning after the change | 229 s: `claude.exe` (the "claude" check) read from the drive for the first time took 159 s; the next run's 9.5 s |
| the page cache the slots fill | charged to CT 803's memory cgroup (3.0 GB after three runs); lxcfs counts it as available, so the site's capacity stays 98 GB |

- **The wait was in the firmware and the boot loader:** the 1065-s boot's guest had been up 26 s at its hello, so its
  kernel started 17 minutes after the VM. Both read the disk one request at a time, so a drive answering in 1-2 s
  stretches them most. Screenshots of a slow boot showed only Windows' boot spinner.
- **Not the cause, checked:** the request's kind (e2e and smoke slots get the same container), a new network card per
  slot (dockur keeps the same MAC), the bootstrap or the share (a fast boot's guest maps the share 6 s after the
  bootstrap starts), the seal or the trims of the layers (homepc's images, made by the same recipe, boot in 137-188 s),
  three boots at once (70-72 s each), and another guest's writes (the off-site PBS writes to drive 1).
- **What is still slow without the drive:** PowerShell 5.1 needs 13-28 s to reach the bootstrap's first line in a
  fresh guest, and the firmware ~30-40 s to start Windows; both run on every boot.

### 16.18 Build, test and e2e twice on the worker: the service's own time (2026-11-13)

The owner: "try measuring times and compare: a. build b. tests (just a few) c. e2e (just a few). After a,b,c do them
again to see if build finishes instantly as no code changed, tests and e2e should closely to same. We are focusing on
our infra time and performance cost". Every request went to the worker site (§5.5), coordinator 907bde046. The build
is `w20261113-4` (907bde046, Release dev, purge none); the test `amb test w20261113-4 m5` (its own m5-tests.zip, §2);
the e2e run `test_smoke.py`, `test_cli.py` and `test_manager_page.py::test_open_the_page_and_leave_it`, the suite of
907bde046. Round 0 is the build of the docs-only commit before it (6390e3106, `w20261113-2`), on a quiet drive.

| | Round 0 (05:27) | Round 1 (07:05-09:38) | Round 2 (07:57-10:34) |
|---|---|---|---|
| **a. build, command to outcome** | 6.5 min | 34.7 min | **11 s: "build w20261113-4 exists", no VM** |
| the CLI (resolve, push) | ~5 s | 2.0 s (0.1 MB pushed in 0.4 s) | ~3 s |
| VM ready (Windows up) | 31 s (27 s) | 534 s (452 s) | — |
| disk + checkout | 8 + 5 s | 9 + 5 s | — |
| build step | 3.0 min | 18.6 min: TerminalAppLib in 4 min, the link's code generation 56 s, then **10.8 min writing TerminalApp.dll and its PDB** (12 s in round 0) | — |
| tests step (the m5 compile, new) | — | 76 s (cl 74 s) | — |
| package | 2.6 min | 2.5 min | — |
| collect + shutdown | 3 + 8 s | **136 + 34 s** | — |
| **b. test, command to outcome** | — | 15.5 min | 11.5 min |
| VM ready (Windows up) | — | 841 s (576 s) | 597 s (522 s) |
| stage, expand, prepare | — | 1 s | 0.4 s |
| the harness | — | **78.5 s: 12907 checks, 3 failures** | **78.5 s: the same** |
| **c. e2e, command to outcome** | — | 4.2 min | 43.7 min |
| VM ready (Windows up) | — | 124 s (25 s) | **1182 s (400 s)**: 18 s under the hello limit |
| provisioning | — | 33 s | 236 s (the zip's extraction 143 s, a Defender call 72 s) |
| the suite | — | 1.4 min: collection 3 s, the tests 29 + 1 + 49 s | 19.6 min: collection **7.8 min**, the tests 585 (error) + 1.5 + 108 s |
| outcome | — | 2 passed, 1 failed | 1 passed, 1 failed, 1 error |

- **What ran beside each:** round 1's build started right after another session's cold Release build (83.7 min of
  writes on drive 2); round 1's test ran beside another session's cold Debug build starting; round 1's e2e ran on a
  quiet drive (5 minutes after that build, direct 4 KB reads at 1.5 ms); round 2's test and e2e ran while another
  session's PURGED Release build deleted and rebuilt its tree, with two claude-fleet desktops on the same drive.
  Drive 2's reads, sampled on the host: 0.6-1.2 s each after a build, 2.5-4.6 s during round 1's link.
- **The work itself is stable:** the m5 harness took 78.5 s both times, with the same 12907 checks; the e2e tests take
  29-49 s each on a quiet drive. Everything around them varies 10-40× with drive 2's state: a VM's start 31-124 s
  quiet against 534-1182 s busy, provisioning 33 against 236 s, pytest's collection 3 s against 7.8 min, a PDB write
  12 s against 10.8 min, the collect 3 against 136 s.
- **A busy drive also fails tests:** round 2's smoke test errored ("timed out after 60.0 s waiting for" Claude Code's
  box) after passing in round 1; its 60-s waits assume a normal disk. `test_cli.py`'s failure is no infra fault: it
  checks that a RELEASE-identity CLI never reads the dev profile, and `w20261113-4` is a dev build.
- **"No code changed" is instant only for the same request:** round 2's identical build answered in 11 s without a VM
  (a scheduler pass, then the build's lookup). A NEW commit without app changes (round 0) still costs ~6.5 min: the
  commit hash goes into `Generated Files\AgentmasterBuildInfo.g.h`, which the five AgentManagerContent*.cpp include
  (their recompile ~55 s), TerminalApp.dll's LTCG relink (~66 s), and the packaging (2.6 min: three zips one after
  another, 213 + 209 + 181 MB).
- **The m5 artifact:** the tests step costs a build 1.3 min; the run outside a checkout and on a VM counts 12907 checks
  against 12946 in the checkout here: `TestDialogEchoCoverage`'s source scan skips without a checkout (4), and the
  live checks that read this PC's own state (its ~/.claude transcripts and heartbeats, the live `.claude.json`,
  `claude.exe` under `.local\bin`, `rg` on PATH) skip on a clean VM (35). The three TaskbarBadge failures are this
  PC's too.
- **Where the time can come back** (not done; the owner's calls): (1) drive 2: the images (~32 GB) on drive 1 or held
  in the host's page cache (it holds 85 GB of cache now), or a datacenter SSD with DRAM and power-loss protection for
  drive 2; (2) the package step's three zips at once (~2.5 → ~1 min a build); (3) the commit hash in one small unit
  instead of five large ones (~50 s a build); (4) e2e waits that tolerate a slow disk, or no e2e while a build writes.

### 16.19 The worker site rebuilt on a new drive 2 (2026-11-15)

On 2026-11-13 at 15:30 the provider pulled the worker machine's drive 2, the Crucial BX500 holding the whole site
(`/mnt/drive2/data/buildserver`: images, slots, the store, the git mirrors, the records, podman's storage, the
coordinator and its admin token). A Silicon Power SSD replaced it on 2026-11-15; the worker machine's side is in
`K:\source\proxmox\workermachine` (README.md, State; install/README.md, "Replacing drive 2"). The owner then asked
for everything as it was ("revert them and return everything to normal"; for this site "Rebuild both"), so the new
drive got the Crucial's controller settings (Smart Path off, the 1 GB flash-backed cache on) and the site was made
again from nothing with its own tools, from the proxmox repository's session:

1. The site's folder on the new drive, and the coordinator's admin token put back as `coordinator/admin.token` (mode
   0600, through ssh's stdin, never printed) from the workstation's cache `%LOCALAPPDATA%\amb\token-worker`, before the
   coordinator's first start: it keeps an existing token (`AdminAccess.LoadOrCreate`), so no cached copy went stale.
2. `worker.py provision` (the packages were still on CT 803's root disk, on drive 1), `worker.py deploy` (68 s), then
   `images.py --site worker base`, `e2e` and `build-image` (the last two at once), and `check` of both layers.

| | On the Crucial (2026-11-12, §16.17) | On the new drive (2026-11-15) |
|---|---|---|
| base install (`am-base`, Tiny11 Core, ISO download included) | 88.1 min (`am-base-0`), then a 3.4-min `retask` layer as `am-base` | **12.1 min**, one full image (9.1 GiB); the bootstrap's repetition is in the recipe since 2026-11-12, so no `retask` layer |
| the e2e layer (`am-e2e`) | 2.5 min | 4.3 min, beside the build layer |
| the build layer (`am-build`) | 89.5 min (the Build Tools 87.4) | **22.4 min** (homepc: 22.4), 20.6 GiB |
| `check --image am-e2e` | guests ready in 29-30 s over the retask layer | ready in 70 s; Python, Claude Code, Git, PowerShell 7.7.0, the hosts guard, 1600x900 |
| `check --image am-build` | - | ready in 83 s; MSBuild, cl 14.44.35207, the Windows SDKs and vcpkg, PowerShell 7.6.8, Git 2.56.0.windows.3, VSSetup, servicing idle |

- **What is gone for good:** the store's history (build ids `w20261112-*` and `w20261113-*` and their records and
  artifacts) and the git mirrors. The next build pushes the whole source again (174 MB in 50 s on 2026-11-12).
- **The drives while it ran** (`ssd-watch`, the proxmox repository's `workermachine/ssd-watch/results/2026-11-15-restore/`,
  80 minutes, 84.3 GB written to drive 2, the same cache settings as the Crucial had): drive 2 never stalled a read
  (worst read second 77 ms; the Crucial's were 1-5 s, and its guests then took 534-1182 s to say hello, §16.18), and
  drive 1 was OK in 79 minutes and BUSY in one (its writes averaging 61 ms, the worst second 0.7 s, while drive 2
  took ~40 MB/s at 93-98 % busy). The Crucial had slowed drive 1's writes to 120-420 ms in 15 of 35 minutes.

### 16.20 worker2's site and its first two builds: 80 vCPUs, ~6 of them busy (2026-11-27)

The owner's request: a build-server build on the new worker2 (HostDZire's R640 in Mumbai: 2× Xeon Platinum 8269CY, 104
threads, 125 GB; `K:\source\proxmox\worker2`) with "80 threads in worker2 parallelism"; then, asked, "Set up worker2
now", "80 vCPUs, 96 GB, 80 cl", "Both" builds, "Measure performance and time". The site (README.md, "The worker2 site";
commit 5e53f8581): CT 903 at 192.168.50.29, `AMB_BUILD_MEMORY_MIB=98304`, `AMB_BUILD_VCPUS=80`,
`AMB_BUILD_PARALLELISM=8x10` (msbuild `/m:8`, `CL_MPCount` 10). Both builds are of 5e53f8581, purged, in a cold
worktree each. The host was sampled every 10 s (`/proc/stat`, load, MemAvailable, drive 2's sectors; the script was
the session's scratchpad `w2-sampler.sh`), and each container's CPU read from Proxmox's own RRD (`pvesh get
/nodes/worker2/lxc/<ct>/rrddata --timeframe hour`), which tells the build's share from the host's other guests.

| Setting the site up (UTC) | worker2 | worker1 (§16.19, new drive) | homepc |
|---|---|---|---|
| `create-ct903.sh` (template download, create, start) | under 1 min | - | - |
| `worker.py provision` / `deploy` | 5.5 s / 59 s | - / 68 s | - |
| `am-base` (Tiny11 Core, the ISO download included) | **8.9 min** (the guest ready 485 s after the slot) | 12.1 min | 16.5 min |
| `am-build` (VS Build Tools 2022) | **12.7 min** | 22.4 min | 22.4 min |
| a guest's boot to its hello (`am-base` 8 vCPU / the build VM 80 vCPU) | 21 s / 57 s (32 s the second time) | 46-54 s (128-262 s on the old drive) | 27-37 s (the build VM) |

| The builds (5e53f8581, purged, `/m:8`, `CL_MPCount` 10) | `x20261127-1` Release × release | `x20261127-2` Debug × dev |
|---|---|---|
| push to the empty mirror (the whole history + the submodule) | 177.4 MB in 23.4 s + 0.4 MB in 0.9 s | (already there) |
| request → build id | **27.0 min** (15:42:57 → 16:09:59) | **22.3 min** (16:10:28 → 16:32:45) |
| guest ready / disk / checkout | 57 s / 10.6 s / 16.3 s | 32 s / 7.3 s / 14.9 s |
| **build step** | **20.8 min** | **19.5 min** |
| m5 compile (tests step) / package / collect | 63.4 s / 122.8 s / 1.7 min | 23.9 s / 76.4 s / 0.2 min |
| the build container's CPU during the build step (RRD) | **mean 5.8 % of 104 threads (~6), max 19 %** | **mean 4.7 % (~5), max 13 %** |
| the host's other guests then | idle | TraderLab's CT 901 ran a job 16:17-16:23: mean 37.9 %, max 95 % |
| host MemAvailable, least (from ~120 GB) | 23.7 GB | 16.1 GB |
| drive 2 read / written during the build step | 25.7 / 39.5 GB | 5.2 / 29.6 GB |
| artifact | portable zip 224 MB | portable zip 137 MB |
| `amb test <id> m5` in a fresh `am-base` VM | 162 s, 16,436 checks, 3 failures (the TaskbarBadge baseline), slot peak 4.58 GB | 122 s, 16,436 checks, the same 3 failures, slot peak 4.87 GB |

**The comparison.** worker1's last purged Release build (`w20261126-1`, 32 GB / 16 vCPUs, `/m:4` × 3, on its new drive
2) took 40.4 min of build and 45 min to its build id: worker2 is **1.94× faster at the build step, 1.67× end to end**.
homepc's cold Release build (§16.12, `/m:2` × 2, 2026-10-26) took 38.0 min of build. But homepc's cold DEBUG build
(16 GB, `/m:3` × 3, b20261026-4) took 20.6 min of build and 23.9 min to its id: worker2's Debug, with ~9× the compilers,
is only 1.06× faster.

**Why the 80 vCPUs idle: the build is one long chain.** The time each project first reported its output (the
request's `progress` lines; the session's scratchpad `project_timeline.py`), Release: the console libraries by 3.9 min,
TerminalControl 6.4, Settings.Model 8.9, **Settings.Editor 12.7 (+3.4)**, **TerminalAppLib 16.1 (+3.4)**, TerminalApp.dll
17.9 (+1.8, the LTCG link), Agentmaster.exe 19.3, the rest by 20.3; Debug the same shape (Settings.Editor +3.6,
TerminalAppLib +3.5, its link only +0.3, which is why Debug is not much faster than Release). Each link waits for the one
before, builds mostly alone, and inside it at most `CL_MPCount` (10) compilers run, after a serial PCH (`pch.cpp`), the
XAML compiler and the projection. Even the console host's libraries, which wait for none of these, finished only at 18.0
min. So the build's total CPU work is small (~6 threads × 20 min ≈ 2 core-hours), and its time is the chain's: more
vCPUs or more parallel projects (the 8 of `/m:8`) do not shorten it; more compilers PER project and faster cores would.

**Memory.** The VM's 96 GB were touched as the build went (host MemAvailable from ~120 GB down to 16-24 GB), though
~6 busy threads need ~15-25 GB (2-2.3 GB per compiler with TerminalApp's PCH, §3.1). With TraderLab's tl-worker-2
allowed 80 GiB, a large backtest during a build can run worker2 short; the coordinator's 8 GB reserve admits by the
host's available memory at the start only.

**The first incremental build (2026-11-28): `x20261128-1`, 5.8 min of build, 8.9 min to its id.** The owner: "lets build
release again (no debug). Lets see how fast it is with a prebuilt older version". HEAD d2658872f went onto the Release ×
release worktree that `x20261127-1` (5e53f8581) left, with `--purge none`. Three code commits lay between them (36
files, +6,114 lines; `SessionModels.h` +31, `TerminalPage.h` +112, `AgentManagerContent.h` +4; no `.idl`): a delta the
purge rule (CLAUDE.md *Building FAST* #5) would purge.

| `x20261128-1` (d2658872f, incremental, `/m:8`, `CL_MPCount` 10) | time |
|---|---|
| request → build id | **8.9 min** (03:11:41 → 03:20:37 UTC) |
| guest ready / disk / checkout | 22 s (Windows up 18 s) / 6.1 s / 4.6 s |
| **build step** | **5.8 min** |
| in it: TerminalControl, Settings.Model, Settings.Editor up to date | by +0.4 min |
| in it: TerminalAppLib's first unit (after its XAML compiler and projection) / its `.lib` | +1.1 / +3.2 min |
| in it: TerminalApp.dll (the LTCG link) | +4.8 min (1.6 min) |
| in it: Agentmaster.exe / the CLI / the session database's exe | +4.9 / +5.2 / +5.5 min |
| m5 compile (tests step) / package | 24.0 s / 123.7 s |
| `amb test x20261128-1 m5` in a fresh `am-base` VM | 123 s, 16,674 checks, the 3 TaskbarBadge failures |

**What it recompiled.** MSBuild recompiled 97 of TerminalAppLib's 135 units, plus the engine units that read
`SessionModels.h` in the two other projects that compile them (the CLI and the session database). The 38 units it
skipped are upstream Windows Terminal units, `pch.cpp` among them. An independent walk of the quoted-include graph
(`stale_units.py` in the session's scratchpad) finds that none of them reaches any of the three changed headers. A
negative control run of the same walk flagged `TerminalPage.cpp` and `TabManagement.cpp`.

**The comparison.** Against the purged 20.8 / 27.0 min, this incremental Release build is 3.6× faster at the build step
and 3.0× end to end. The package step's 2 min are now a quarter of the request. worker1's last incremental build
(`w20261126-2`, 4 units and some method declarations) took 6.1 min of build and ~11 min to its id.

**Open, the owner's call (not run):** a split with more compilers per project for the chain's big links (`/m:2` × 40 or
`/m:4` × 20; TerminalAppLib has ~150 units), a smaller build VM (32-48 GB) that leaves TraderLab its room, `/cgthreads`
for the Release LTCG link, and the incremental build that follows on the Debug worktree (the Release one: above).

## 17. Evidence

- **The scripts:** [`measure/README.md`](measure/README.md), one per measurement.
- **dockur:** its `/run/install.sh` (`hasBootMarker`, `cleanupStorage`), `/run/utils.sh` (`hasDisk`),
  `environment.md` and `ballooning.md` (6.05); QEMU's command line read from the running container.
- **Tiny11:** dockur's README (`core11` 3.0 GB, `tiny11` 5.3 GB); tiny11builder's `docs/usage.md`; claude-desktops'
  `images/windows/build_tiny11.py` (read 2026-10-25, uncommitted work of another session).
- **WSL:** `wsl --version`, `wsl --help` (`--manage --set-sparse`, `--move`); the release notes on GitHub: 2.5.1
  "Remove cgroupv1 support", 2.6.2 a `wsl.conf` opt-in to cgroup v1 mounts, 3.0.3 the current release (2026-10-09).
- **fastrun:** `Spawner.cs` (`SetUpCgroups`), `Kube.cs`, `Settings.cs`, `AppReleases.cs`, `Runtime.cs`,
  `proto/fastrun/v1/fastrun.proto`, `deploy/k8s/fastrun.yaml`.
- **The third revision's evidence** (2026-10-24) still holds for kubectl, Docker Desktop's settings, dock over SSH and
  k3s; see f8da3cc6c.
