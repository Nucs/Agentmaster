// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — HooksBridge: hosts the local named pipe that the per-session PowerShell
// forwarder posts hook records to (HOOKS.md transport). Each record is parsed (HookWire.h)
// and handed to a sink (wired to SessionRegistry::OnHookEvent). No network surface.
//
// A small pool of pipe-server instances (same name, PIPE_UNLIMITED_INSTANCES) handles
// concurrent hook invocations across many sessions; each instance runs a
// connect -> read -> dispatch -> disconnect loop on its own thread and is woken to exit
// by a shared stop event.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view> // the ask registry's connector names
#include <thread>
#include <vector>

#include "HookEvents.h"

namespace Agentmaster
{
    using HookSink = std::function<void(const HookMessage&)>;

    class HooksBridge
    {
    public:
        HooksBridge(std::wstring pipeName, HookSink sink, unsigned instances = 4);
        ~HooksBridge();

        HooksBridge(const HooksBridge&) = delete;
        HooksBridge& operator=(const HooksBridge&) = delete;

        // Start the listener threads. Idempotent. Returns false if the pipe could not be
        // created at all (the bridge then runs degraded — no hook state will arrive).
        bool Start();
        // Stop listening and join all threads. Safe to call multiple times / from dtor.
        void Stop() noexcept;

        const std::wstring& PipeName() const noexcept { return _pipeName; }
        bool Running() const noexcept { return _running.load(); }

    private:
        void _Worker() noexcept;

        std::wstring _pipeName;
        HookSink _sink;
        unsigned _instances;
        std::atomic<bool> _running{ false };
        void* _stopEvent{ nullptr }; // HANDLE (auto-reset is fine; manual-reset used to wake all)
        std::vector<std::thread> _threads;
    };

    // ===== the ASK pipe: Claude Code's AskUserQuestion, answered from Telegram (INTERACTIVE_TOOLS.md §6, MESSAGING.md §21.30) =====
    //
    // Claude Code runs a PermissionRequest hook BESIDE an open AskUserQuestion dialog (measured on 2.1.291). Agentmaster's hook,
    // <profile>\agentmaster-ask.ps1 (ClaudeSpawn.cpp BuildAskHookScript), connects to `\\.\pipe\agentmaster.<pid>.ask`, writes ONE
    // request line and BLOCKS on one reply line: a decision line (the answer from the phone) that it prints for Claude Code, or "{}"
    // (no decision: the dialog stays with the PC). The PC dialog stays usable the whole time; the first answer wins. Claude Code
    // does NOT end the hook when the PC answers first, so the engine releases it ("{}") as soon as it sees the answer in the
    // transcript — and the helper also ends by itself when its claude exits.
    //
    // SEVERAL CONNECTORS (TEAMS_CHANNEL.md §15.12): the Telegram bot and the Teams connector each take part under a name of
    // their own (kAskConnectorTelegram, kAskConnectorTeams). Each sets its own acceptor and its own listener; a request is
    // taken when ANY acceptor takes it, and every connector that took it HOLDS it until it lets go (Withdraw) or is done with
    // it (Forget). The first DECISION wins (Answer), and the request names who gave it (AskEntryInfo::answeredBy), so the
    // other connector can say where the answer came from.

    /// <summary>The Telegram bot's name in the ask registry (MessagingService).</summary>
    inline constexpr std::wstring_view kAskConnectorTelegram{ L"telegram" };
    /// <summary>The Teams connector's name in the ask registry (Teams::TeamsService).</summary>
    inline constexpr std::wstring_view kAskConnectorTeams{ L"teams" };

    /// <summary>
    /// Where a question was answered, in words for the OTHER connector's message ("in Teams", "in Telegram"): the registry's
    /// AskEntryInfo::answeredBy as a connector reads it that did not give the answer itself (TEAMS_CHANNEL.md §15.12: "the
    /// other connector shows who answered"). The words follow "answered" in a sentence.
    /// </summary>
    /// <param name="answeredBy">The connector whose decision the request took ("" = none: the PC answered, or nobody yet).</param>
    /// <param name="self">The connector that asks: its own answer is not "somewhere else".</param>
    /// <returns>"in Teams", "in Telegram", or "in another app" for a name this build does not know; "" when no connector
    /// answered, or the asking connector did.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline std::wstring AskAnsweredWhere(std::wstring_view answeredBy, std::wstring_view self)
    {
        if (answeredBy.empty() || answeredBy == self)
        {
            return {};
        }
        if (answeredBy == kAskConnectorTeams)
        {
            return L"in Teams";
        }
        if (answeredBy == kAskConnectorTelegram)
        {
            return L"in Telegram";
        }
        return L"in another app";
    }

    /// <summary>Where one ask request stands.</summary>
    enum class AskEntryState
    {
        /// <summary>The helper waits for a reply; nothing was answered from here yet.</summary>
        Open,
        /// <summary>A decision is queued; the bridge writes it to the helper next.</summary>
        Answered,
        /// <summary>The decision went to the helper (it prints it; Claude Code takes it unless the PC answered first).</summary>
        Delivered,
        /// <summary>"{}" went to the helper: no decision, the dialog stays with the PC (answered there, or nothing could show it).</summary>
        Released,
        /// <summary>The helper went away before a decision: cancelled or answered at the PC and the hook ended, claude exited, the hook's timeout, or the app stopping.</summary>
        Gone,
    };

    /// <summary>One request as AskRegistry::Snapshot shows it.</summary>
    struct AskEntryInfo
    {
        uint64_t id{ 0 }; // the registry's id (never 0)
        std::wstring sessionId; // the hook payload's session_id
        std::wstring requestLine; // the helper's request line, decoded (AskQuestion.h ParseAskRequestLine reads it)
        int64_t openedMs{ 0 }; // when the request arrived (Unix ms)
        AskEntryState state{ AskEntryState::Open };
        int64_t changedMs{ 0 }; // when `state` last changed
        std::wstring why; // Released / Gone: why
        /// <summary>The connectors whose acceptor took the request at the door, in the order they were asked (never empty).</summary>
        std::vector<std::wstring> takenBy;
        /// <summary>
        /// The connector whose DECISION was queued (AskRegistry::Answer; "" = none: the request is open, was released, or its
        /// helper went away). The first decision wins; the other connector reads this to say where the answer came from.
        /// </summary>
        std::wstring answeredBy;
    };

    /// <summary>
    /// The open AskUserQuestion requests of this process: the ask pipe's workers (AskBridge) open them, and the messaging
    /// services show them, answer them or release them. Thread-safe: every method takes the registry's own lock, which is never
    /// held across a call out except the wake-up's event signal. Each CONNECTOR (the Telegram bot, the Teams connector) sets an
    /// ACCEPTOR that decides at the door whether it can show and answer a request; a request no acceptor takes is refused, and
    /// its helper hears "{}" at once.
    /// </summary>
    /// <remarks>
    /// A connector HOLDS every request its acceptor took. Three ways out of a hold, and they are not the same:
    /// - Release: a FACT about the dialog (it was answered at the PC, its session ended, its questions cannot be read). The
    ///   helper hears "{}" whoever else holds the request.
    /// - Withdraw: THIS connector cannot show or answer the request any more (it stops, its thread is gone). The helper hears
    ///   "{}" only when no other connector holds the request.
    /// - Forget: this connector is done with a FINISHED request. The entry goes when every holder is done.
    /// ⚠ A new caller that means "I cannot show it" must Withdraw: a Release there would take the question away from the
    /// other connector, which may be showing it.
    /// </remarks>
    class AskRegistry
    {
    public:
        /// <summary>Decides whether a request of this session can be shown and answered (called on an ask worker thread).</summary>
        using Acceptor = std::function<bool(const std::wstring& sessionId)>;

        /// <summary>
        /// Sets (or, with an empty function, removes) a connector's acceptor. A service sets it while it can show questions,
        /// and removes it when it stops.
        /// </summary>
        /// <param name="connector">The connector's name (kAskConnectorTelegram, kAskConnectorTeams).</param>
        /// <param name="accept">The acceptor (empty = this connector takes no request from now on).</param>
        /// <exception cref="std::bad_alloc">If the acceptor cannot be stored.</exception>
        void SetAcceptor(std::wstring_view connector, Acceptor accept);
        /// <summary>
        /// Sets a connector's function called after every change (a request opened, answered, written, released, let go of
        /// or gone) — the service's tick wake-up. Called with no registry lock held; it must not block. Every connector's
        /// listener is called for every change, whichever connector holds the request.
        /// </summary>
        /// <param name="connector">The connector's name.</param>
        /// <param name="listener">The listener (empty = none).</param>
        /// <exception cref="std::bad_alloc">If the listener cannot be stored.</exception>
        void SetListener(std::wstring_view connector, std::function<void()> listener);

        /// <summary>
        /// The ask worker's door: asks every connector's acceptor and records the request when at least one takes it; those
        /// connectors hold it (AskEntryInfo::takenBy). `wakeEvent` (a Win32 manual-reset event the worker owns) is signaled
        /// when a reply is queued for it; the registry forgets the handle at NoteWritten / NoteGone, before the worker closes
        /// it.
        /// </summary>
        /// <param name="sessionId">The payload's session_id.</param>
        /// <param name="requestLine">The decoded request line.</param>
        /// <param name="wakeEvent">The worker's event (a HANDLE).</param>
        /// <returns>The request's id, or 0 when refused (no acceptor, or every one said no): the worker replies "{}".</returns>
        /// <exception cref="std::bad_alloc">If the entry cannot be stored (the worker contains it and replies "{}").</exception>
        uint64_t Open(const std::wstring& sessionId, std::wstring requestLine, void* wakeEvent);
        /// <summary>The reply queued for a request (a decision line, or "{}" for a release), taken once.</summary>
        /// <param name="id">The request.</param>
        /// <returns>The line, or nullopt when nothing is queued.</returns>
        /// <exception cref="std::bad_alloc">If the line cannot be copied.</exception>
        std::optional<std::string> TakeReply(uint64_t id);
        /// <summary>The worker wrote the queued reply: a decision becomes Delivered, a "{}" Released (and a failed write Gone).</summary>
        /// <param name="id">The request.</param>
        /// <param name="ok">The write completed.</param>
        void NoteWritten(uint64_t id, bool ok);
        /// <summary>The helper went away (or the bridge stops) before a reply was written: the request becomes Gone.</summary>
        /// <param name="id">The request.</param>
        /// <param name="why">Why, for the card and the log.</param>
        void NoteGone(uint64_t id, std::wstring why);

        /// <summary>
        /// Every request a connector HOLDS (it took the request, and has neither let go of it nor forgotten it): open ones
        /// and finished ones, oldest first. A request only another connector took is not listed: it is not this
        /// connector's to show, to release or to forget.
        /// </summary>
        /// <param name="connector">The connector's name.</param>
        /// <returns>The copies.</returns>
        /// <exception cref="std::bad_alloc">If the copies cannot be allocated.</exception>
        std::vector<AskEntryInfo> Snapshot(std::wstring_view connector) const;
        /// <summary>
        /// Queues the DECISION line for an open request and wakes its worker. The first decision wins: the request then
        /// names the connector that gave it (AskEntryInfo::answeredBy).
        /// </summary>
        /// <param name="id">The request.</param>
        /// <param name="connector">The connector that answers.</param>
        /// <param name="decisionLine">The line (AskQuestion.h BuildAskAllowLine / BuildAskDenyLine), without its '\n'.</param>
        /// <returns>True when the request was open; false when it was answered, released or gone already (the PC, or the
        /// other connector, was first: AnsweredBy says which).</returns>
        /// <exception cref="std::bad_alloc">If the connector's name cannot be stored.</exception>
        bool Answer(uint64_t id, std::wstring_view connector, std::string decisionLine);
        /// <summary>
        /// Queues "{}" for an open request (no decision: the dialog stays with the PC) and wakes its worker — a FACT about
        /// the dialog (answered at the PC, its session ended, its questions cannot be read), so it holds for every connector
        /// that holds the request. A connector that only cannot show the request itself calls Withdraw.
        /// </summary>
        /// <param name="id">The request.</param>
        /// <param name="why">Why, for the card and the log.</param>
        /// <returns>True when the request was open.</returns>
        bool Release(uint64_t id, std::wstring why);
        /// <summary>
        /// A connector lets go of a request it holds, whatever the request's state: it cannot show or answer it any more
        /// (the connector stops, the session's thread or topic is gone). The request leaves the connector's Snapshot. When no
        /// other connector holds it: an open request is released ("{}", with `why`), and a finished one is dropped.
        /// </summary>
        /// <param name="id">The request.</param>
        /// <param name="connector">The connector that lets go.</param>
        /// <param name="why">Why, for the log and — when this releases the request — for its record.</param>
        /// <returns>True when the connector held the request.</returns>
        bool Withdraw(uint64_t id, std::wstring_view connector, std::wstring why);
        /// <summary>
        /// A connector is done with a FINISHED request (Delivered, Released or Gone): the request leaves its Snapshot, and
        /// the entry is dropped once no connector holds it. An open one is left alone, and so is one this connector does not
        /// hold.
        /// </summary>
        /// <param name="id">The request.</param>
        /// <param name="connector">The connector that is done.</param>
        void Forget(uint64_t id, std::wstring_view connector);
        /// <summary>
        /// The connector whose decision a request took (AskEntryInfo::answeredBy), for a connector whose own Answer came too
        /// late: it then says who was first.
        /// </summary>
        /// <param name="id">The request.</param>
        /// <returns>The connector's name; "" when no connector answered (the PC did, or the request is unknown here).</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be copied.</exception>
        std::wstring AnsweredBy(uint64_t id) const;

    private:
        struct Entry
        {
            AskEntryInfo info;
            void* wake{ nullptr }; // the worker's event while it waits; null once it has written or gone
            std::optional<std::string> reply; // the queued reply line
            bool replyIsDecision{ false }; // the queued reply is a decision (not "{}")
            /// <summary>
            /// The connectors that HOLD the request now: those that took it (info.takenBy), minus each one that let go of it
            /// (Withdraw) or is done with it (Forget). An entry nobody holds is dropped as soon as it is finished.
            /// </summary>
            std::vector<std::wstring> holders;
        };
        void _changed() const;
        /// <summary>Does a connector hold an entry (`_mtx` held)?</summary>
        /// <param name="e">The entry.</param>
        /// <param name="connector">The connector's name.</param>
        /// <returns>True when it does.</returns>
        static bool _holds(const Entry& e, std::wstring_view connector) noexcept;
        /// <summary>Takes a connector out of an entry's holders (`_mtx` held).</summary>
        /// <param name="e">The entry.</param>
        /// <param name="connector">The connector's name.</param>
        /// <returns>True when it was a holder.</returns>
        static bool _unhold(Entry& e, std::wstring_view connector) noexcept;

        mutable std::mutex _mtx;
        std::map<uint64_t, Entry> _entries;
        uint64_t _next{ 1 };
        /// <summary>Each connector's acceptor, by its name (a name leaves the map when its acceptor is removed).</summary>
        std::map<std::wstring, Acceptor> _acceptors;
        /// <summary>Each connector's listener, by its name (a name leaves the map when its listener is removed).</summary>
        std::map<std::wstring, std::function<void()>> _listeners;
    };

    /// <summary>
    /// The ask pipe's server: a listener thread accepts each hook helper's connection and hands it to a worker thread of its own,
    /// which reads the request line (bounded: AskQuestion.h kAskRequestMaxBytes and 10 s), opens it in the registry, then waits
    /// for the reply the registry queues, for the helper to go away, or for Stop — and writes the reply. A refused request is
    /// answered "{}" at once. Raw Win32, no network surface; the pipe has the default security of the hook pipe (HooksBridge).
    /// </summary>
    class AskBridge
    {
    public:
        /// <summary>Creates the bridge stopped.</summary>
        /// <param name="pipeName">The pipe ("\\.\pipe\agentmaster.&lt;pid&gt;.ask").</param>
        /// <param name="registry">The registry the requests go into.</param>
        AskBridge(std::wstring pipeName, std::shared_ptr<AskRegistry> registry);
        /// <summary>Stop(). Never throws.</summary>
        ~AskBridge();
        AskBridge(const AskBridge&) = delete;
        AskBridge& operator=(const AskBridge&) = delete;

        /// <summary>Starts the listener. Idempotent.</summary>
        /// <returns>False when the stop event or the thread could not be made (the bridge then answers nothing; helpers find no pipe and leave the dialog to the PC).</returns>
        bool Start();
        /// <summary>
        /// Stops: every waiting helper hears "{}" (its dialog stays with the PC), every thread is joined. Idempotent; never throws.
        /// </summary>
        void Stop() noexcept;
        /// <summary>The pipe's name.</summary>
        const std::wstring& PipeName() const noexcept { return _pipeName; }

    private:
        void _Listen() noexcept;
        void _Serve(void* pipe) noexcept;
        void _ReapWorkers();

        struct Worker
        {
            std::thread thread;
            std::shared_ptr<std::atomic<bool>> done;
        };

        std::wstring _pipeName;
        std::shared_ptr<AskRegistry> _registry;
        std::atomic<bool> _running{ false };
        void* _stopEvent{ nullptr }; // manual-reset: wakes the listener and every worker
        std::thread _listener;
        std::mutex _workersMtx;
        std::vector<Worker> _workers;
    };
}
