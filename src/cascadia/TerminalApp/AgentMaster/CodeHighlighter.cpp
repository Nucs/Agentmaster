// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - the code highlighter's thread: QuickJS-ng running highlight.js (CodeHighlighter.h has the contract;
// doc/agentmaster/TRANSCRIPT_OVERLAY.md §3o the design). The app's only includer of CodeHighlightBundle.h (1.2 MB of
// script; the m5 harness includes it too, to check its size and hash).
// Plain C++ + Win32 + QuickJS-ng (vcpkg "quickjs-ng", a static library like cmark and SQLite); no PCH, no WinRT.

#include "CodeHighlighter.h"

#include "ClaudeSpawn.h" // AppendStateLog / LogSwallowedException (Rule #18)
#include "CodeHighlightBundle.h"

#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>

// QuickJS-ng's header narrows an int64_t in one of its C++ inline helpers (__JS_NewShortBigInt, C4244): third-party code,
// kept out of this project's warnings-as-errors.
#pragma warning(push)
#pragma warning(disable : 4244)
#include <quickjs.h>
#pragma warning(pop)

namespace Agentmaster
{
    namespace
    {
        // The thread's stack, and QuickJS's limit inside it (QuickJS-ng's CMake gives its executables 8 MB on Windows: MSVC's
        // default 1 MB equals QuickJS's own default JS stack limit, and a deep regular expression would overflow it).
        constexpr SIZE_T kThreadStack = 8u * 1024 * 1024;
        constexpr size_t kJsStack = 4u * 1024 * 1024;
        // The engine's heap cap: highlight.js and its 192 languages take ~11 MB; a highlight of the biggest text allowed
        // (kCodeHighlightMaxChars) a few more. A job that would pass it fails alone (plain), never the process.
        constexpr size_t kJsMemory = 256u * 1024 * 1024;
        // How long the thread waits for work before it frees the engine and ends (the next batch starts it again).
        constexpr auto kIdleExit = std::chrono::minutes(5);
        // One job's limit (a pathological regular expression on a big text), and the script's load limit.
        constexpr auto kJobDeadline = std::chrono::seconds(4);
        constexpr auto kLoadDeadline = std::chrono::seconds(30);
        // A chunk of results goes to the owner when this many are ready, or this long after the last chunk - so the screen
        // colors within a frame or two of its code being done, without a dispatcher item per job.
        constexpr size_t kDeliverJobs = 24;
        constexpr auto kDeliverEvery = std::chrono::milliseconds(60);

        // What the submitting threads and the highlighter thread share. Leaked on purpose (new, never deleted): the thread
        // may still be running while the process exits, and a destroyed mutex under it would crash the exit.
        struct Shared
        {
            std::mutex lock;
            std::condition_variable wake;
            std::deque<std::shared_ptr<CodeBatch>> batches; // the newest at the back: taken first
            bool threadRunning = false;
        };

        Shared& State()
        {
            static Shared* const state = new Shared();
            return *state;
        }

        // The text as UTF-8 for QuickJS. Windows' converter turns a lone surrogate into U+FFFD - one UTF-16 unit either way,
        // so every offset in the answer still matches the original text.
        // Parameters: text - UTF-16. Returns the UTF-8 bytes. Throws std::bad_alloc only.
        std::string ToUtf8(std::wstring_view text)
        {
            if (text.empty())
            {
                return {};
            }
            const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
            std::string out(static_cast<size_t>(bytes > 0 ? bytes : 0), '\0');
            if (bytes > 0)
            {
                ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), bytes, nullptr, nullptr);
            }
            return out;
        }

        // The engine of one highlighter thread's life: a runtime, a context with highlight.js loaded, and __amHighlight.
        // Loaded at the first job (Load), freed when the thread ends. A load that fails leaves `failed` set: every job of this
        // thread's life answers plain (the next thread tries again).
        class Engine
        {
        public:
            Engine() = default;
            Engine(const Engine&) = delete;
            Engine& operator=(const Engine&) = delete;

            ~Engine()
            {
                // The context's values first, then the context, then the runtime (QuickJS asserts on leaked values otherwise).
                if (_ctx)
                {
                    JS_FreeValue(_ctx, _fn);
                    JS_FreeContext(_ctx);
                }
                if (_rt)
                {
                    JS_FreeRuntime(_rt);
                }
            }

            // Highlight one job (loading the engine first, once).
            // Parameters: job - the job; cancelled - its batch's cancel flag (may be null).
            // Returns the result (not highlighted on any failure). Throws std::bad_alloc only.
            CodeJobResult Highlight(const CodeJob& job, const std::atomic<bool>* cancelled)
            {
                CodeJobResult result;
                result.key = job.key;
                if (job.code.empty() || job.code.size() > kCodeHighlightMaxChars || job.language == "plaintext" || (job.language.empty() && !job.guess))
                {
                    return result; // nothing to color, too big to color, or plain by name
                }
                if (!_loaded && !_failed)
                {
                    Load();
                }
                if (_failed)
                {
                    return result;
                }
                const std::string code = ToUtf8(job.code);
                JSValue args[3] = {
                    JS_NewStringLen(_ctx, code.data(), code.size()),
                    JS_NewStringLen(_ctx, job.language.data(), job.language.size()),
                    JS_NewBool(_ctx, job.guess),
                };
                _cancel = cancelled;
                _deadline = std::chrono::steady_clock::now() + kJobDeadline;
                const JSValue answer = JS_Call(_ctx, _fn, JS_UNDEFINED, 3, args);
                _cancel = nullptr;
                for (auto& arg : args)
                {
                    JS_FreeValue(_ctx, arg);
                }
                if (JS_IsException(answer))
                {
                    // Interrupted (the deadline, the batch's cancel) or out of memory: this job is plain; the engine stays
                    // usable (QuickJS unwinds the call). The exception value must still be taken and freed.
                    JS_FreeValue(_ctx, JS_GetException(_ctx));
                    ++_failedJobs;
                    return result;
                }
                if (JS_IsString(answer))
                {
                    size_t length = 0;
                    const char* utf8 = JS_ToCStringLen(_ctx, &length, answer);
                    if (utf8)
                    {
                        // "<language>\n<html>": the language used, then highlight.js's HTML.
                        const std::string_view whole{ utf8, length };
                        const size_t newline = whole.find('\n');
                        if (newline != std::string_view::npos)
                        {
                            std::wstring text;
                            std::vector<CodeRun> runs;
                            // The decoded text must line up with the job's text unit for unit, or no offset can be trusted.
                            if (ParseHighlightHtml(whole.substr(newline + 1), text, runs) && text.size() == job.code.size())
                            {
                                result.language.assign(whole.substr(0, newline));
                                if (job.splitLines)
                                {
                                    // Cut per line HERE, off the owner's UI thread (CodeJob::splitLines).
                                    result.lines = SplitCodeRunsByLine(job.code, runs);
                                }
                                else
                                {
                                    result.runs = std::move(runs);
                                }
                                result.highlighted = true;
                            }
                        }
                        JS_FreeCString(_ctx, utf8);
                    }
                }
                JS_FreeValue(_ctx, answer);
                return result;
            }

            // After a batch: let QuickJS collect the batch's garbage now, between batches, instead of during the next one.
            // Never throws.
            void Collect() noexcept
            {
                if (_rt)
                {
                    JS_RunGC(_rt);
                }
            }

            // How many jobs ended in an exception (interrupted or out of memory) since the last read; resets it.
            // Returns the count. Never throws.
            size_t TakeFailedJobs() noexcept
            {
                const size_t n = _failedJobs;
                _failedJobs = 0;
                return n;
            }

        private:
            // QuickJS's interrupt handler: stop the running call when its batch was cancelled or its deadline passed.
            // Returns non-zero to interrupt. Never throws.
            static int Interrupt(JSRuntime*, void* opaque) noexcept
            {
                const auto* self = static_cast<const Engine*>(opaque);
                if (self->_cancel && self->_cancel->load(std::memory_order_relaxed))
                {
                    return 1;
                }
                return std::chrono::steady_clock::now() > self->_deadline ? 1 : 0;
            }

            // Make the runtime, evaluate the bundle (the console stub, highlight.js, every language, the glue) and take
            // __amHighlight. Logs one line either way. Throws std::bad_alloc only (everything else marks `_failed`).
            void Load()
            {
                const auto started = std::chrono::steady_clock::now();
                const auto fail = [this](const std::wstring& why) {
                    _failed = true;
                    AppendStateLog(L"hooks.log", L"[code-highlight] highlight.js could not be loaded: " + why + L" - code stays plain until the highlighter restarts\n");
                };
                _rt = JS_NewRuntime();
                if (!_rt)
                {
                    fail(L"no QuickJS runtime");
                    return;
                }
                JS_SetMemoryLimit(_rt, kJsMemory);
                JS_SetMaxStackSize(_rt, kJsStack);
                JS_SetInterruptHandler(_rt, &Engine::Interrupt, this);
                _ctx = JS_NewContext(_rt);
                if (!_ctx)
                {
                    fail(L"no QuickJS context");
                    return;
                }
                std::string script;
                script.reserve(CodeHighlightBundle::kSize + 1);
                for (const auto piece : CodeHighlightBundle::kPieces)
                {
                    script.append(piece);
                }
                if (script.size() != CodeHighlightBundle::kSize)
                {
                    fail(L"the embedded script is " + std::to_wstring(script.size()) + L" bytes, not " + std::to_wstring(CodeHighlightBundle::kSize));
                    return;
                }
                _cancel = nullptr;
                _deadline = std::chrono::steady_clock::now() + kLoadDeadline;
                // JS_Eval needs the text zero-terminated past its length: std::string's c_str() is.
                const JSValue loaded = JS_Eval(_ctx, script.c_str(), script.size(), "highlight.js", JS_EVAL_TYPE_GLOBAL);
                if (JS_IsException(loaded))
                {
                    const JSValue error = JS_GetException(_ctx);
                    const char* message = JS_ToCString(_ctx, error);
                    std::wstring why = L"the script threw";
                    if (message)
                    {
                        why += L": ";
                        for (const char* p = message; *p && why.size() < 300; ++p)
                        {
                            why += static_cast<wchar_t>(static_cast<unsigned char>(*p)); // an ASCII message, as QuickJS writes them
                        }
                        JS_FreeCString(_ctx, message);
                    }
                    JS_FreeValue(_ctx, error);
                    fail(why);
                    return;
                }
                JS_FreeValue(_ctx, loaded);
                const JSValue global = JS_GetGlobalObject(_ctx);
                _fn = JS_GetPropertyStr(_ctx, global, "__amHighlight");
                int32_t languages = 0;
                const JSValue count = JS_GetPropertyStr(_ctx, global, "__amLanguageCount");
                JS_ToInt32(_ctx, &languages, count);
                JS_FreeValue(_ctx, count);
                JS_FreeValue(_ctx, global);
                if (JS_IsUndefined(_fn))
                {
                    fail(L"no __amHighlight after the script ran");
                    return;
                }
                _loaded = true;
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
                AppendStateLog(L"hooks.log", L"[code-highlight] highlight.js " + std::wstring{ CodeHighlightBundle::kHighlightJsVersion.begin(), CodeHighlightBundle::kHighlightJsVersion.end() } +
                                                 L" loaded: " + std::to_wstring(languages) + L" languages in " + std::to_wstring(ms) + L"ms\n");
            }

            JSRuntime* _rt = nullptr;
            JSContext* _ctx = nullptr;
            JSValue _fn = JS_UNDEFINED;
            bool _loaded = false;
            bool _failed = false;
            size_t _failedJobs = 0;
            // The running call's stop conditions, read by Interrupt (same thread: QuickJS calls it from inside JS_Call).
            const std::atomic<bool>* _cancel = nullptr;
            std::chrono::steady_clock::time_point _deadline{};
        };

        // Hand results to a batch's owner, containing whatever its callback throws (Rule #18): a broken owner loses its
        // colors, never the highlighter.
        // Parameters: batch - the batch; results - the ready results (moved from); last - the final call.
        // Never throws.
        void Deliver(CodeBatch& batch, std::vector<CodeJobResult>& results, bool last) noexcept
        {
            try
            {
                if (batch.deliver)
                {
                    batch.deliver(std::move(results), last);
                }
            }
            catch (...)
            {
                LogSwallowedException(L"code highlight deliver");
            }
            results.clear();
        }

        // Run one batch: every job in order, results handed over in chunks, stopping at once when the owner cancels.
        // Parameters: engine - this thread's engine; batch - the batch.
        // Throws std::bad_alloc only (the thread's loop contains it).
        void RunBatch(Engine& engine, CodeBatch& batch)
        {
            const auto started = std::chrono::steady_clock::now();
            auto lastChunk = started;
            std::vector<CodeJobResult> ready;
            size_t highlighted = 0;
            for (const auto& job : batch.jobs)
            {
                if (batch.cancelled && batch.cancelled->load(std::memory_order_relaxed))
                {
                    return; // the owner's view went: nothing more is wanted, not even the final call
                }
                ready.push_back(engine.Highlight(job, batch.cancelled.get()));
                highlighted += ready.back().highlighted ? 1 : 0;
                const auto now = std::chrono::steady_clock::now();
                if (ready.size() >= kDeliverJobs || now - lastChunk >= kDeliverEvery)
                {
                    Deliver(batch, ready, false);
                    lastChunk = now;
                }
            }
            if (batch.cancelled && batch.cancelled->load(std::memory_order_relaxed))
            {
                return;
            }
            Deliver(batch, ready, true);
            engine.Collect();
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            const size_t failed = engine.TakeFailedJobs();
            // A line for the batches worth knowing about (big or slow ones, or any with stopped jobs): the rest stay quiet,
            // hooks.log is busy enough.
            if (batch.jobs.size() >= 50 || ms >= 2000 || failed > 0)
            {
                AppendStateLog(L"hooks.log", L"[code-highlight] " + (batch.label.empty() ? std::wstring{ L"batch" } : batch.label) + L": " +
                                                 std::to_wstring(batch.jobs.size()) + L" texts, " + std::to_wstring(highlighted) + L" highlighted" +
                                                 (failed > 0 ? L", " + std::to_wstring(failed) + L" stopped (deadline / memory)" : std::wstring{}) + L" in " +
                                                 std::to_wstring(ms) + L"ms\n");
            }
        }

        // The highlighter thread: wait for a batch (the newest first), run it; after kIdleExit with none, end - the engine
        // is freed with the thread's Engine. The thread never touches XAML or the registry: its only outputs are the
        // batches' deliver callbacks.
        // Returns 0. Never throws (everything is contained and logged).
        DWORD WINAPI HighlighterThread(void*) noexcept
        {
            try
            {
                Engine engine;
                auto& state = State();
                for (;;)
                {
                    std::shared_ptr<CodeBatch> batch;
                    {
                        std::unique_lock lock{ state.lock };
                        if (!state.wake.wait_for(lock, kIdleExit, [&state] { return !state.batches.empty(); }))
                        {
                            // Idle: this thread ends (under the lock, so a batch queued from now on starts a new thread).
                            state.threadRunning = false;
                            break;
                        }
                        batch = std::move(state.batches.back());
                        state.batches.pop_back();
                    }
                    if (!batch)
                    {
                        continue;
                    }
                    try
                    {
                        RunBatch(engine, *batch);
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: this batch's remaining jobs stay plain; the thread goes on with the next.
                        LogSwallowedException(L"code highlight batch");
                    }
                }
            }
            catch (...)
            {
                // Rule #18. Recovery: the thread ends; the next batch starts a new one.
                LogSwallowedException(L"code highlight thread");
                try
                {
                    std::lock_guard lock{ State().lock };
                    State().threadRunning = false;
                }
                catch (...)
                {
                    LogSwallowedException(L"code highlight thread end");
                }
            }
            return 0;
        }
    }

    void SubmitCodeBatch(std::shared_ptr<CodeBatch> batch) noexcept
    {
        try
        {
            if (!batch)
            {
                return;
            }
            if (batch->jobs.empty())
            {
                std::vector<CodeJobResult> none;
                Deliver(*batch, none, true); // the owner counts on one final call
                return;
            }
            auto& state = State();
            bool start = false;
            {
                std::lock_guard lock{ state.lock };
                state.batches.push_back(std::move(batch));
                if (!state.threadRunning)
                {
                    state.threadRunning = true;
                    start = true;
                }
            }
            if (!start)
            {
                state.wake.notify_one();
                return;
            }
            // Its own stack size (a std::thread cannot set one), below normal priority: it is background work the reader
            // waits on only for colors.
            const HANDLE thread = ::CreateThread(nullptr, kThreadStack, &HighlighterThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
            if (!thread)
            {
                const DWORD error = ::GetLastError();
                {
                    std::lock_guard lock{ state.lock };
                    state.threadRunning = false;
                }
                AppendStateLog(L"hooks.log", L"[code-highlight] the highlighter thread could not start (error " + std::to_wstring(error) + L"): code stays plain\n");
                return;
            }
            ::SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
            ::SetThreadDescription(thread, L"Agentmaster code highlighter");
            ::CloseHandle(thread);
        }
        catch (...)
        {
            // Rule #18. Recovery: this batch is not highlighted; its code stays plain.
            LogSwallowedException(L"SubmitCodeBatch");
        }
    }
}
