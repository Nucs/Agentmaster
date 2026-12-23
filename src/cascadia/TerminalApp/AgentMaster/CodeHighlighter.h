// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - the CODE HIGHLIGHTER: highlight.js (192 languages, CodeHighlightBundle.h) run by QuickJS-ng on ONE dedicated
// thread of its own (doc/agentmaster/TRANSCRIPT_OVERLAY.md §3o; the user's "run in a separate thread, dont get the ui thread
// stuck"). The transcript overlay hands it a BATCH per rendered view - every code block and every Diff hunk side - and it
// answers in CHUNKS as it goes, on its own thread; the overlay posts each chunk to its UI thread and recolors what is on
// screen. Nothing ever waits for it: the page shows its code plain at once and colors arrive behind it.
//
// The thread starts at the first batch (8 MB of stack: QuickJS-ng's own executables get that much on Windows, and its JS
// stack limit is set to half of it), loads the script once (~0.2 s, measured), takes the NEWEST batch first (the view the
// reader just opened), and ends after 5 idle minutes, freeing the engine (~11 MB); the next batch starts it again. One job
// is stopped after 4 s (a pathological regular expression), and a batch whose owner set its cancel flag stops at once -
// between jobs, and inside a job through QuickJS's interrupt handler.

#pragma once

#include "CodeHighlight.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Agentmaster
{
    // One text to highlight. `key` is the owner's, echoed in the result (the overlay packs the item, hunk and side in it).
    struct CodeJob
    {
        uint64_t key = 0;
        std::wstring code; // the text, as the overlay draws it (UTF-16)
        std::string language; // a highlight.js language or alias (CodeLanguageForPath / CodeFenceLanguage); "" = none named
        bool guess = false; // with no (known) language, let highlight.js guess among the common ones (CodeGuessable)
        // Answer per LINE (CodeJobResult::lines) instead of over the whole text: the cut (SplitCodeRunsByLine) is made on
        // the highlighter thread, so the owner's UI thread only moves vectors - for a text drawn a line per element (a Diff
        // hunk's side, a file's revealed lines).
        bool splitLines = false;
    };

    // What one job came back as. Not highlighted (no runs): no language known and no guess, a weak guess, a text past
    // kCodeHighlightMaxChars, a job stopped by its deadline or its batch's cancel, or an engine that could not load.
    struct CodeJobResult
    {
        uint64_t key = 0;
        std::string language; // the language used (a guess names what it guessed); "" when not highlighted
        std::vector<CodeRun> runs; // over the job's code (UTF-16 offsets), in order; empty for a splitLines job
        // A splitLines job's runs, one vector per line of its code (the '\n' count + 1), each relative to its line's start.
        std::vector<std::vector<CodeRun>> lines;
        bool highlighted = false;
    };

    // A batch: its jobs in the order they should be done (the overlay puts the ones near the reader first), its owner's
    // cancel flag (set when the view it colors goes - a reset, a refresh, a close; the rest is then skipped), and where the
    // results go. `deliver` is called ON THE HIGHLIGHTER THREAD, with the results ready so far (in job order, every job
    // answered once) and `last` true for the final call (which may carry none); it must not block - the overlay only queues
    // a dispatcher item. Not called again once the cancel flag is seen set.
    struct CodeBatch
    {
        std::vector<CodeJob> jobs;
        std::shared_ptr<std::atomic<bool>> cancelled;
        std::function<void(std::vector<CodeJobResult>&& results, bool last)> deliver;
        std::wstring label; // for the log line of a big batch ("transcript 12345678 diff")
    };

    // Queue a batch for the highlighter thread, starting the thread when none runs. Returns at once.
    // Parameters: batch - the batch (null or empty: nothing happens - an empty batch's deliver is called once, last, with
    //             no results, so its owner can count on that call).
    // Never throws: a failure to queue or to start the thread is logged (Rule #18) and the batch is answered plain (or not at
    // all when even that fails - the code then simply stays plain).
    void SubmitCodeBatch(std::shared_ptr<CodeBatch> batch) noexcept;
}
