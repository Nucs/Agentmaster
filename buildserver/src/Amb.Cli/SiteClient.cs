using System.Diagnostics;
using System.Net;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Text.Json.Serialization.Metadata;

namespace Amb.Cli;

/// <summary>The coordinator could not be reached or woken: the CLI exits 98.</summary>
/// <param name="message">What failed.</param>
internal sealed class SiteUnavailableException(string message) : Exception(message);

/// <summary>
/// The CLI's way to one site's coordinator: HTTP to its URL, the admin token read from the site (and cached in the
/// user's own folder), and the site woken when the coordinator does not answer. Home's site is lazy (it stops after 10
/// idle minutes, DESIGN.md §5.2) and is woken through wsl.exe; each worker machine's runs as a service in its container
/// (CT 803 on worker, CT 903 on worker2: <see cref="Sites.CtOf"/>) and is (re)started through that machine's own SSH
/// alias (`ssh worker`, `ssh worker2`: <see cref="Sites.SshOf"/>).
/// </summary>
internal sealed class SiteClient : IDisposable
{
    /// <summary>The site distro's name.</summary>
    private const string Distro = "buildserver";

    /// <summary>The coordinator's admin token inside either site (the same path in the distro and in CT 803).</summary>
    private const string TokenPath = "/srv/buildserver/coordinator/admin.token";

    private readonly HttpClient _http;
    private readonly HttpClient _upload;
    private readonly string _tokenCache;
    private string? _token;

    /// <summary>Creates a client.</summary>
    /// <param name="site">A site of <see cref="Sites.All"/>: decides how the token is read and how the coordinator is woken
    /// (home through wsl.exe; a worker machine through its SSH alias and container).</param>
    /// <param name="baseUrl">The coordinator's URL (<see cref="Sites.UrlOf"/>).</param>
    internal SiteClient(string site, string baseUrl)
    {
        Site = site;
        _http = new HttpClient { BaseAddress = new Uri(baseUrl.TrimEnd('/') + "/"), Timeout = TimeSpan.FromSeconds(60) };
        // A bundle upload (the whole history is ~150 MB, 12 s over the link) outlives the 60-s limit of every other call;
        // its own deadline is a cancellation (UploadAsync).
        _upload = new HttpClient { BaseAddress = _http.BaseAddress, Timeout = Timeout.InfiniteTimeSpan };
        // Each site has its own token, cached apart: home's under its old name, so a cached token stays valid.
        _tokenCache = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "amb",
            site == Sites.Home ? "token" : "token-" + site);
    }

    /// <summary>The site this client talks to.</summary>
    internal string Site { get; }

    /// <summary>Releases the HTTP clients.</summary>
    public void Dispose()
    {
        _http.Dispose();
        _upload.Dispose();
    }

    /// <summary>POSTs a file as the body (a git bundle to <c>source/bundle</c>) and parses the answer.</summary>
    /// <typeparam name="T">The answer's type.</typeparam>
    /// <param name="path">The path under /api/v1/.</param>
    /// <param name="file">The file to send.</param>
    /// <param name="type">The answer's metadata.</param>
    /// <param name="timeout">The longest the upload and the site's taking of it may last.</param>
    /// <param name="cancel">Cancels the call.</param>
    /// <returns>The status code, the parsed answer (default when not 2xx) and the answer's text.</returns>
    /// <exception cref="SiteUnavailableException">The coordinator could not be reached, or the upload took longer than
    /// <paramref name="timeout"/>.</exception>
    /// <exception cref="OperationCanceledException"><paramref name="cancel"/> was cancelled.</exception>
    /// <remarks>Called after a GET of the same site (which woke it and checked the token), so it neither wakes nor
    /// retries: a 401 refreshes the token once.</remarks>
    internal async Task<(HttpStatusCode Status, T? Value, string Text)> UploadAsync<T>(string path, string file,
        JsonTypeInfo<T> type, TimeSpan timeout, CancellationToken cancel)
    {
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        deadline.CancelAfter(timeout);
        for (bool refreshed = false; ; refreshed = true)
        {
            await using var body = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20, true);
            using var request = new HttpRequestMessage(HttpMethod.Post, "api/v1/" + path)
            {
                Content = new StreamContent(body, 1 << 20),
            };
            request.Content.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
            request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token(refresh: refreshed));
            HttpResponseMessage response;
            try
            {
                response = await _upload.SendAsync(request, deadline.Token).ConfigureAwait(false);
            }
            catch (HttpRequestException ex)
            {
                throw new SiteUnavailableException($"the {Site} site's coordinator does not answer: {ex.Message}");
            }
            catch (OperationCanceledException) when (!cancel.IsCancellationRequested)
            {
                throw new SiteUnavailableException($"the upload to the {Site} site took longer than {timeout.TotalMinutes:0} min");
            }
            using (response)
            {
                if (response.StatusCode == HttpStatusCode.Unauthorized && !refreshed)
                {
                    continue;
                }
                string text = await response.Content.ReadAsStringAsync(cancel).ConfigureAwait(false);
                T? value = response.IsSuccessStatusCode && text.Length > 0
                    ? System.Text.Json.JsonSerializer.Deserialize(text, type)
                    : default;
                return (response.StatusCode, value, text);
            }
        }
    }

    /// <summary>Sends a GET and parses the answer.</summary>
    /// <typeparam name="T">The answer's type.</typeparam>
    /// <param name="path">The path under /api/v1/.</param>
    /// <param name="type">Its source-generated metadata.</param>
    /// <param name="cancel">Cancels the call.</param>
    /// <returns>The status code and the parsed answer (default when the answer is not 2xx).</returns>
    /// <exception cref="SiteUnavailableException">The coordinator could not be reached or woken.</exception>
    internal async Task<(HttpStatusCode Status, T? Value, string Text)> GetAsync<T>(string path, JsonTypeInfo<T> type,
        CancellationToken cancel) =>
        await SendAsync(() => new HttpRequestMessage(HttpMethod.Get, "api/v1/" + path), type, cancel).ConfigureAwait(false);

    /// <summary>Sends a POST with a JSON body and parses the answer.</summary>
    /// <typeparam name="TBody">The body's type.</typeparam>
    /// <typeparam name="T">The answer's type.</typeparam>
    /// <param name="path">The path under /api/v1/.</param>
    /// <param name="body">The body, or default for none.</param>
    /// <param name="bodyType">The body's metadata.</param>
    /// <param name="type">The answer's metadata.</param>
    /// <param name="cancel">Cancels the call.</param>
    /// <returns>The status code and the parsed answer (default when the answer is not 2xx).</returns>
    /// <exception cref="SiteUnavailableException">The coordinator could not be reached or woken.</exception>
    internal async Task<(HttpStatusCode Status, T? Value, string Text)> PostAsync<TBody, T>(string path, TBody? body,
        JsonTypeInfo<TBody> bodyType, JsonTypeInfo<T> type, CancellationToken cancel) =>
        await SendAsync(() => new HttpRequestMessage(HttpMethod.Post, "api/v1/" + path)
        {
            Content = body is null ? null : JsonContent.Create(body, bodyType),
        }, type, cancel).ConfigureAwait(false);

    /// <summary>Downloads a file the API serves into a local file, hashing it on the way.</summary>
    /// <param name="path">The path under /api/v1/.</param>
    /// <param name="target">The local file (written through "&lt;target&gt;.part", renamed only once its hash matched).</param>
    /// <param name="expectedSha256">The SHA-256 the build's manifest records, lowercase hex.</param>
    /// <param name="cancel">Cancels the copy.</param>
    /// <returns>Null when the file arrived whole; else what went wrong (the partial file is deleted).</returns>
    /// <exception cref="SiteUnavailableException">The coordinator could not be reached.</exception>
    /// <exception cref="OperationCanceledException"><paramref name="cancel"/> was cancelled.</exception>
    /// <remarks>Called after a GET of the build's record, which woke the site and checked the token, so there is no
    /// retry here. No timeout either: HttpClient's 60 s covers only the answer's headers; a 250 MB body takes what it
    /// takes.</remarks>
    internal async Task<string?> DownloadAsync(string path, string target, string expectedSha256, CancellationToken cancel)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, "api/v1/" + path);
        request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token(refresh: false));
        HttpResponseMessage response;
        try
        {
            response = await _http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancel).ConfigureAwait(false);
        }
        catch (HttpRequestException ex)
        {
            throw new SiteUnavailableException($"the {Site} site's coordinator does not answer: {ex.Message}");
        }
        using (response)
        {
            if (!response.IsSuccessStatusCode)
            {
                return $"{(int)response.StatusCode} {await response.Content.ReadAsStringAsync(cancel).ConfigureAwait(false)}";
            }
            string part = target + ".part";
            using var sha = System.Security.Cryptography.IncrementalHash.CreateHash(System.Security.Cryptography.HashAlgorithmName.SHA256);
            try
            {
                await using (Stream body = await response.Content.ReadAsStreamAsync(cancel).ConfigureAwait(false))
                await using (var file = new FileStream(part, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20, true))
                {
                    byte[] buffer = new byte[1 << 20];
                    int read;
                    while ((read = await body.ReadAsync(buffer, cancel).ConfigureAwait(false)) > 0)
                    {
                        sha.AppendData(buffer, 0, read);
                        await file.WriteAsync(buffer.AsMemory(0, read), cancel).ConfigureAwait(false);
                    }
                }
                string actual = Convert.ToHexStringLower(sha.GetHashAndReset());
                if (actual != expectedSha256)
                {
                    File.Delete(part);
                    return $"SHA-256 {actual} is not the manifest's {expectedSha256}";
                }
                File.Move(part, target, overwrite: true);
                return null;
            }
            catch
            {
                // Cleanup-on-failure: a partial file must never be mistaken for the artifact.
                File.Delete(part);
                throw;
            }
        }
    }

    /// <summary>Sends a call, waking the site or refreshing the token once when needed.</summary>
    /// <typeparam name="T">The answer's type.</typeparam>
    /// <param name="make">Makes the request (a request can be sent once, so a retry needs a new one).</param>
    /// <param name="type">The answer's metadata.</param>
    /// <param name="cancel">Cancels the call.</param>
    /// <returns>The status, the parsed answer, and the answer's text (for errors).</returns>
    /// <exception cref="SiteUnavailableException">The coordinator could not be reached or woken.</exception>
    private async Task<(HttpStatusCode, T?, string)> SendAsync<T>(Func<HttpRequestMessage> make, JsonTypeInfo<T> type,
        CancellationToken cancel)
    {
        bool woke = false, refreshed = false;
        while (true)
        {
            using HttpRequestMessage request = make();
            request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token(refresh: false));
            HttpResponseMessage response;
            try
            {
                response = await _http.SendAsync(request, cancel).ConfigureAwait(false);
            }
            catch (HttpRequestException) when (!woke)
            {
                // Expected when the site idled out: start the coordinator and try once more.
                Wake();
                woke = true;
                continue;
            }
            catch (HttpRequestException ex)
            {
                throw new SiteUnavailableException($"the {Site} site's coordinator does not answer: {ex.Message}");
            }
            using (response)
            {
                if (response.StatusCode == HttpStatusCode.Unauthorized && !refreshed)
                {
                    // A new site (or a new token after a reinstall): read it from the site again.
                    Token(refresh: true);
                    refreshed = true;
                    continue;
                }
                string text = await response.Content.ReadAsStringAsync(cancel).ConfigureAwait(false);
                T? value = response.IsSuccessStatusCode && text.Length > 0
                    ? System.Text.Json.JsonSerializer.Deserialize(text, type)
                    : default;
                return (response.StatusCode, value, text);
            }
        }
    }

    /// <summary>The admin token: from the cache, or read from the site (then cached in the user's local folder, whose
    /// default ACL is the user's own).</summary>
    /// <param name="refresh">Read it from the site even when cached.</param>
    /// <returns>The token.</returns>
    /// <exception cref="SiteUnavailableException">The site has no token (the coordinator never started), or it could not
    /// be reached to read one.</exception>
    /// <remarks>The token never reaches the console: the read's output goes only into this process and the cache.</remarks>
    private string Token(bool refresh)
    {
        if (!refresh && _token is not null)
        {
            return _token;
        }
        if (!refresh && File.Exists(_tokenCache))
        {
            _token = File.ReadAllText(_tokenCache).Trim();
            if (_token.Length >= 32)
            {
                return _token;
            }
        }
        (int code, string output) = Site == Sites.Home
            ? Wsl("cat", TokenPath)
            : Ssh($"pct exec {RemoteCt} -- cat {TokenPath}");
        string token = output.Trim();
        if (code != 0 || token.Length < 32)
        {
            throw new SiteUnavailableException(Site == Sites.Home
                ? "the site has no admin token yet (start it: python buildserver/site/sitectl.py up)"
                : $"the {Site} site's admin token could not be read through `ssh {RemoteSsh}` (exit {code}; deploy it: python buildserver/site/worker.py --site {Site} deploy)");
        }
        Directory.CreateDirectory(Path.GetDirectoryName(_tokenCache)!);
        File.WriteAllText(_tokenCache, token);
        _token = token;
        return token;
    }

    /// <summary>Starts the coordinator in the site (coordinator-up.sh waits until it answers).</summary>
    /// <exception cref="SiteUnavailableException">It did not start.</exception>
    /// <remarks>A worker machine's coordinator is a supervised service that never idles out, so it is woken only after a
    /// crash loop, a stopped container or a host reboot: the CT is started when it is not running, then the service.</remarks>
    private void Wake()
    {
        Console.Error.WriteLine($"amb: the {Site} site's coordinator does not answer; starting it...");
        (int code, string output) = Site == Sites.Home
            ? Wsl("/srv/buildserver/bin/coordinator-up.sh")
            : Ssh($"pct status {RemoteCt} | grep -q running || pct start {RemoteCt}; pct exec {RemoteCt} -- /srv/buildserver/bin/coordinator-up.sh");
        if (code != 0)
        {
            throw new SiteUnavailableException(Site == Sites.Home
                ? $"the coordinator did not start: {output.Trim()}"
                : $"the {Site} site's coordinator did not start (is its link home up? `amb ... --site home` uses this PC's site): {output.Trim()}");
        }
    }

    /// <summary>The SSH alias of this site's Proxmox host (<see cref="Sites.SshOf"/>: "worker" or "worker2" from the
    /// workstation's ~/.ssh/config, or AMB_WORKER_SSH / AMB_WORKER2_SSH). Meaningless for home, which never uses ssh.</summary>
    private string RemoteSsh => Sites.SshOf(Site);

    /// <summary>This site's container on its host (<see cref="Sites.CtOf"/>: 803 or 903, or AMB_WORKER_CT /
    /// AMB_WORKER2_CT). Meaningless for home.</summary>
    private string RemoteCt => Sites.CtOf(Site);

    /// <summary>Runs one command on this site's Proxmox host through ssh.</summary>
    /// <param name="command">The remote command (its shell parses it).</param>
    /// <returns>The exit code and the output (stdout and stderr).</returns>
    /// <exception cref="SiteUnavailableException">ssh could not be started or did not finish within 3 minutes.</exception>
    /// <remarks>BatchMode: a missing key or an unknown host key fails at once instead of waiting for a prompt nobody
    /// sees; the host key is the one ~/.ssh/config pins. An instance method since worker2 (2026-11-27): the alias is the
    /// site's own.</remarks>
    private (int Code, string Output) Ssh(string command)
    {
        var info = new ProcessStartInfo("ssh")
        {
            UseShellExecute = false,
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true,
        };
        foreach (string arg in (string[])["-o", "BatchMode=yes", "-o", "ConnectTimeout=15", RemoteSsh, command])
        {
            info.ArgumentList.Add(arg);
        }
        try
        {
            using Process process = Process.Start(info) ?? throw new SiteUnavailableException("ssh did not start");
            process.StandardInput.Close();
            Task<string> error = process.StandardError.ReadToEndAsync();
            string output = process.StandardOutput.ReadToEnd();
            if (!process.WaitForExit(180_000))
            {
                process.Kill(entireProcessTree: true);
                throw new SiteUnavailableException("ssh did not finish within 3 minutes");
            }
            return (process.ExitCode, output + error.GetAwaiter().GetResult());
        }
        catch (System.ComponentModel.Win32Exception ex)
        {
            throw new SiteUnavailableException($"ssh: {ex.Message}");
        }
    }

    /// <summary>Runs one command in the site distro as root.</summary>
    /// <param name="args">The command and its arguments (passed as they are: wsl.exe -e does no shell parsing).</param>
    /// <returns>The exit code and the output (stdout and stderr).</returns>
    /// <exception cref="SiteUnavailableException">wsl.exe could not be started or did not finish within 2 minutes.</exception>
    private static (int Code, string Output) Wsl(params string[] args)
    {
        var info = new ProcessStartInfo("wsl.exe")
        {
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true,
        };
        foreach (string arg in (string[])["-d", Distro, "-u", "root", "-e", .. args])
        {
            info.ArgumentList.Add(arg);
        }
        info.Environment["WSL_UTF8"] = "1";
        try
        {
            using Process process = Process.Start(info) ?? throw new SiteUnavailableException("wsl.exe did not start");
            string output = process.StandardOutput.ReadToEnd() + process.StandardError.ReadToEnd();
            if (!process.WaitForExit(120_000))
            {
                process.Kill(entireProcessTree: true);
                throw new SiteUnavailableException("wsl.exe did not finish within 2 minutes");
            }
            return (process.ExitCode, output);
        }
        catch (System.ComponentModel.Win32Exception ex)
        {
            throw new SiteUnavailableException($"wsl.exe: {ex.Message}");
        }
    }
}
