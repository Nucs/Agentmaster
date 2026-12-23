using Amb.Core.Model;

namespace Amb.Cli;

/// <summary>
/// The build server's sites as the CLI knows them: <see cref="Home"/>, the WSL distro on this PC (build ids "b…");
/// <see cref="Worker"/>, the container on the worker machine in Stuttgart (since 2026-11-12, build ids "w…"); and
/// <see cref="Worker2"/>, the container on the second worker machine in Mumbai (since 2026-11-27, build ids "x…"), each
/// remote one reached through its own link home. Builds and e2e runs go to the worker by default; installs always run
/// through home, which pulls a remote build first (Program.cs, <c>amb install</c>).
/// </summary>
/// <remarks>
/// A request id names no site (every site mints "r…" ids), so `amb logs`/`show`/`cancel` ask the chosen site first and
/// the others, in <see cref="All"/>'s order, when it answers "no such request" (<see cref="Others"/>). A build id names
/// its site by its letter (<see cref="OfBuild"/>). The two remote sites are each machine's own copy of one design (the
/// owner's "manual replica", 2026-11-27): the same coordinator and scripts, each with its own address, container and
/// settings — never kept in step by anything but a deploy to each.
/// </remarks>
internal static class Sites
{
    /// <summary>The site on this PC: the WSL distro "buildserver", lazy (it stops after 10 idle minutes and amb wakes it).</summary>
    public const string Home = "home";

    /// <summary>The site on the worker machine: CT 803 at 192.168.50.21, always up, its drive 2 holding the store.</summary>
    public const string Worker = "worker";

    /// <summary>The site on the second worker machine (worker2, HostDZire's Mumbai server): CT 903 at 192.168.50.29 on its
    /// home-LAN bridge, always up, its drive 2 holding the store; build ids "x…". Its build VM is the big one (80 vCPUs,
    /// 96 GB, 8 projects × 10 compilers: the owner's sizing of 2026-11-27), so ask for it by name: <c>--site worker2</c>.</summary>
    public const string Worker2 = "worker2";

    /// <summary>Every site, in the order a request lookup asks the ones that were not chosen (<see cref="Others"/>).</summary>
    public static readonly IReadOnlyList<string> All = [Home, Worker, Worker2];

    /// <summary>The site a command goes to when it names none: AMB_SITE, else <see cref="Worker"/> (the owner's choice of
    /// 2026-11-12: builds and e2e runs on the worker machine, homepc's site as the fallback).</summary>
    /// <returns>A site name of <see cref="All"/>.</returns>
    /// <remarks>An AMB_SITE that names no site falls back to the worker; `--site` with an unknown name is refused by
    /// <see cref="TryParse"/> instead, before anything is sent.</remarks>
    public static string Default() =>
        TryParse(Environment.GetEnvironmentVariable("AMB_SITE"), out string? site) ? site! : Worker;

    /// <summary>Reads a site name ("home", "worker" or "worker2"; "homepc" is home's name in the coordinator's own
    /// records), case-free.</summary>
    /// <param name="text">The name as given.</param>
    /// <param name="site">The site, when the name is known.</param>
    /// <returns>False for null, empty or an unknown name.</returns>
    public static bool TryParse(string? text, out string? site)
    {
        site = text?.Trim().ToLowerInvariant() switch
        {
            "home" or "homepc" => Home,
            "worker" => Worker,
            "worker2" => Worker2,
            _ => null,
        };
        return site is not null;
    }

    /// <summary>The sites other than one, in <see cref="All"/>'s order: where a request id is looked for after the chosen
    /// site answered "no such request".</summary>
    /// <param name="site">A site.</param>
    /// <returns>The other sites (two of them).</returns>
    public static IReadOnlyList<string> Others(string site) => [.. All.Where(s => s != site)];

    /// <summary>The site that made a build, by its id's letter.</summary>
    /// <param name="buildId">A build id.</param>
    /// <returns><see cref="Home"/> for "b…", <see cref="Worker"/> for "w…", <see cref="Worker2"/> for "x…", null for anything
    /// else (the caller uses its chosen site).</returns>
    /// <remarks>⚠ The letters must match each site's AMB_BUILD_LETTER (worker/files/amb-coordinator.env "w",
    /// worker2/amb-coordinator.env "x"): a build id whose letter names no site is looked for at the chosen site only.</remarks>
    public static string? OfBuild(string? buildId) => Ids.BuildLetterOf(buildId) switch
    {
        "b" => Home,
        "w" => Worker,
        "x" => Worker2,
        _ => null,
    };

    /// <summary>A site's coordinator URL: AMB_URL / AMB_WORKER_URL / AMB_WORKER2_URL, else the address it listens on.</summary>
    /// <param name="site">The site.</param>
    /// <returns>Home: http://127.0.0.1:2207 (WSL's localhost forwarding). Worker: http://192.168.50.21:2207 (CT 803 on the
    /// home LAN through worker1's link; DNS buildserver.local names it too). Worker2: http://192.168.50.29:2207 (CT 903 on
    /// the home LAN through worker2's own link, the first of the guest addresses .29-.31 it routes).</returns>
    public static string UrlOf(string site) => site switch
    {
        Home => Environment.GetEnvironmentVariable("AMB_URL") is { Length: > 0 } u ? u : "http://127.0.0.1:2207",
        Worker2 => Environment.GetEnvironmentVariable("AMB_WORKER2_URL") is { Length: > 0 } w2 ? w2 : "http://192.168.50.29:2207",
        _ => Environment.GetEnvironmentVariable("AMB_WORKER_URL") is { Length: > 0 } w ? w : "http://192.168.50.21:2207",
    };

    /// <summary>The SSH alias of a remote site's Proxmox host, which reads the coordinator's admin token and wakes it
    /// (`pct exec`): AMB_WORKER_SSH / AMB_WORKER2_SSH, else the workstation's own aliases in ~/.ssh/config.</summary>
    /// <param name="site"><see cref="Worker"/> or <see cref="Worker2"/> (home is reached through wsl.exe, never ssh).</param>
    /// <returns>"worker" (key ~/.ssh/worker_ed25519) or "worker2".</returns>
    public static string SshOf(string site) => site == Worker2
        ? Environment.GetEnvironmentVariable("AMB_WORKER2_SSH") is { Length: > 0 } s2 ? s2 : "worker2"
        : Environment.GetEnvironmentVariable("AMB_WORKER_SSH") is { Length: > 0 } s ? s : "worker";

    /// <summary>A remote site's container on its host: AMB_WORKER_CT / AMB_WORKER2_CT, else the one its create script
    /// makes.</summary>
    /// <param name="site"><see cref="Worker"/> or <see cref="Worker2"/>.</param>
    /// <returns>"803" (worker/create-ct803.sh) or "903" (worker2/create-ct903.sh).</returns>
    public static string CtOf(string site) => site == Worker2
        ? Environment.GetEnvironmentVariable("AMB_WORKER2_CT") is { Length: > 0 } c2 ? c2 : "903"
        : Environment.GetEnvironmentVariable("AMB_WORKER_CT") is { Length: > 0 } c ? c : "803";
}
