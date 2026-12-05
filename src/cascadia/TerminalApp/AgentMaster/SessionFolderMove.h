// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — THE MISSING-FOLDER GATE's engine half (FOLDER_GATE.md): what Claude Code names a folder's project, whether a
// session's working folder can still be started in, and the move that points a session at its folder's new place.
//
// Why it exists: a session whose working folder was moved, renamed or deleted fails every start (Windows Terminal's
// "Could not access starting directory", error 0x8007010B), and its tab shows only that error. The window asks before such
// a start (TerminalPage.AgentFolderGate.cpp); its "Choose the folder…" answer runs MoveSessionFolder here, which moves the
// session's transcript into the new folder's project (backup + swap) and copies the folder's project memory.
//
// Plain C++ (Win32 + CNG), no WinRT, no other engine TU: the harness compiles it alone (tests_folder_move.cpp). Nothing here
// logs: every function returns what it did, and the caller writes hooks.log.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Agentmaster
{
    // ===== Claude Code's project folder name ===================================================================================

    /// <summary>
    /// The name Claude Code gives the project folder of a working folder: &lt;config&gt;\projects\&lt;name&gt; holds the
    /// transcripts started there and, under the canonical git root's name, the project memory. The port of Claude Code
    /// 2.1.322's own rule (its V0): every UTF-16 code unit that is not an ASCII letter or digit becomes '-'; a result longer
    /// than 200 units is cut to 200 and gets "-" plus the base-36 absolute value of a 32-bit hash of the WHOLE path (h = h*31
    /// + unit, wrapping like JavaScript's |0).
    /// </summary>
    /// <param name="folder">The working folder exactly as Claude Code saw it (its spelling matters: case and separators are
    /// kept, as Claude Code keeps them).</param>
    /// <returns>The project folder's name; "" for an empty folder.</returns>
    /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
    /// <remarks>⚠ Re-check against the binary when Claude Code changes how it files projects: a wrong name moves a
    /// transcript where Claude Code's own /resume list does not look (the resume itself still finds it by id).</remarks>
    [[nodiscard]] std::wstring ClaudeProjectFolderName(std::wstring_view folder);

    // ===== the folder probe ====================================================================================================

    /// <summary>What a start in a working folder would meet.</summary>
    enum class WorkingFolderState : uint8_t
    {
        Present, // a folder that exists: a start goes on
        Missing, // nothing there (moved, renamed, deleted): the start fails with "Could not access starting directory"
        NotAFolder, // a FILE has the folder's name: the start fails the same way
        Unreachable, // the drive or network share is not there (a removed disk, a share offline): the start fails until it is back
    };

    /// <summary>One probe of a working folder: its state and the Win32 error that told it.</summary>
    struct WorkingFolderProbe
    {
        /// <summary>The verdict.</summary>
        WorkingFolderState state{ WorkingFolderState::Present };
        /// <summary>GetLastError() of the failed attribute read (0 when the folder is present or is a file).</summary>
        uint32_t error{ 0 };
    };

    /// <summary>
    /// Reads one working folder's attributes: the single filesystem call the gate makes per start. An empty folder, access
    /// denied and any error not listed below count as Present, so the gate never blocks a start it cannot judge (the start
    /// then behaves as it always did).
    /// </summary>
    /// <param name="folder">The session's working folder (an absolute path; a long one is read through \\?\).</param>
    /// <returns>The probe. Never throws.</returns>
    /// <remarks>⚠ A folder on a network share that went away can hold this call for the share's timeout (seconds): the start
    /// it guards would have waited the same.</remarks>
    [[nodiscard]] WorkingFolderProbe ProbeWorkingFolder(const std::wstring& folder) noexcept;

    /// <summary>
    /// The probe's problem in words for the dialog and the logs, e.g. "doesn't exist any more: it was moved, renamed or
    /// deleted". Ends without a period, so a caller can go on with its own sentence.
    /// </summary>
    /// <param name="probe">A probe whose state is not Present.</param>
    /// <returns>The words; "" for a Present probe.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    [[nodiscard]] std::wstring WorkingFolderProblemText(const WorkingFolderProbe& probe);

    /// <summary>
    /// The deepest existing folder on <paramref name="folder"/>'s path (the folder itself when it exists, else its parent,
    /// and so on up to the drive) — where the "Choose the folder…" picker opens, next to where the folder used to be.
    /// </summary>
    /// <param name="folder">The missing folder.</param>
    /// <returns>The nearest existing ancestor; "" when not even the drive exists.</returns>
    /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
    [[nodiscard]] std::wstring NearestExistingFolder(const std::wstring& folder);

    /// <summary>
    /// Whether two folder spellings name the same folder on this filesystem: separators normalized ('/' = '\'), one trailing
    /// separator ignored (a drive root keeps its own), compared case-insensitively by ordinal (CompareStringOrdinal) — the
    /// engine's NormDirKey rule (Rule #8), kept here so this TU needs no other engine TU.
    /// </summary>
    /// <param name="a">One folder.</param>
    /// <param name="b">The other folder.</param>
    /// <returns>True when both name the same folder; false for any empty spelling.</returns>
    [[nodiscard]] bool SameWorkingFolder(const std::wstring& a, const std::wstring& b) noexcept;

    /// <summary>
    /// Re-roots a path that lies under <paramref name="oldFolder"/> onto <paramref name="newFolder"/> (the folder itself
    /// becomes the new folder; K:\a\b under K:\a becomes D:\x\b under D:\x). Used for the session's inferred working folder
    /// when its working folder moves.
    /// </summary>
    /// <param name="path">The path to re-root.</param>
    /// <param name="oldFolder">The folder that moved.</param>
    /// <param name="newFolder">Its new place.</param>
    /// <returns>The re-rooted path; <paramref name="path"/> unchanged when it is not under the old folder (or any argument is
    /// empty).</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    [[nodiscard]] std::wstring RerootPathUnderFolder(const std::wstring& path, const std::wstring& oldFolder, const std::wstring& newFolder);

    /// <summary>
    /// Claude Code's project memory folder for a working folder: &lt;projects&gt;\&lt;name&gt;\memory, where the name is
    /// ClaudeProjectFolderName of the folder's CANONICAL git root (the main worktree of a linked worktree, else the git
    /// top level, else the folder itself) — Claude Code 2.1.322's resolveEntry/defaultKey.
    /// </summary>
    /// <param name="projectsDir">Claude Code's &lt;config&gt;\projects.</param>
    /// <param name="folder">The working folder.</param>
    /// <param name="canonicalRootOf">Answers the folder's canonical git root, or "" when it is in no repository (the app passes
    /// the main-worktree / git-root walk; a test passes its own; an empty function = the folder itself).</param>
    /// <returns>The memory folder's path; "" when either path is empty.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    /// <remarks>A MISSING folder has no git root to read: the caller passes an empty function for the old folder, so its
    /// memory is looked for under the folder's own name (a session started at a repository's root, the common case).</remarks>
    [[nodiscard]] std::wstring ClaudeMemoryFolderFor(const std::wstring& projectsDir, const std::wstring& folder, const std::function<std::wstring(const std::wstring&)>& canonicalRootOf);

    // ===== the move ============================================================================================================

    /// <summary>What "Choose the folder…" asks for: one session pointed at its folder's new place.</summary>
    struct SessionFolderMoveRequest
    {
        /// <summary>The session's conversation id (its transcript's file name). "" moves no transcript.</summary>
        std::wstring sessionId;
        /// <summary>The working folder the session has now (the missing one).</summary>
        std::wstring oldFolder;
        /// <summary>The folder the user picked (it must exist).</summary>
        std::wstring newFolder;
        /// <summary>Claude Code's &lt;config&gt;\projects folder.</summary>
        std::wstring projectsDir;
        /// <summary>Agentmaster's &lt;profile&gt;\backups folder: the originals go into a folder of their own under it.</summary>
        std::wstring backupRoot;
        /// <summary>False keeps every transcript where it is (a Codex session: its rollouts are filed by date, not by
        /// folder). The folder change itself is the caller's (the session's record).</summary>
        bool moveTranscript{ true };
        /// <summary>The old folder's project memory folder (ClaudeMemoryFolderFor); "" copies no memory.</summary>
        std::wstring memoryFrom;
        /// <summary>The new folder's project memory folder; "" copies no memory.</summary>
        std::wstring memoryTo;
        /// <summary>Plain text about the session as it was (its record's folder, title, id), written into the backup's
        /// README so a move can be undone by hand.</summary>
        std::wstring recordText;
        /// <summary>The local time stamp for the backup's folder name ("yyyy-MM-dd HH-mm-ss"); "" = now. A test pins it.</summary>
        std::wstring stamp;
        /// <summary>TESTS ONLY: the step (SessionFolderMoveStep) that reports a failure without doing anything, to prove the
        /// rollback; 0 = none.</summary>
        int failAtStep{ 0 };
    };

    /// <summary>The steps of MoveSessionFolder, in order — the numbers SessionFolderMoveRequest::failAtStep names.</summary>
    enum class SessionFolderMoveStep : int
    {
        None = 0,
        BackupFolder = 1, // the backup's folder and its README ("in progress")
        BackupCopies = 2, // the originals copied into the backup, each verified by SHA-256
        TargetCopies = 3, // the copies under temporary names in the new project folder, each verified
        MemoryCopy = 4, // the memory copied under a temporary name beside its place, each file verified
        SourceUnchanged = 5, // the original transcript hashed again: unchanged since the first read
        PlaceTranscript = 6, // the transcript's copy renamed into place
        PlaceSidecar = 7, // its folder's copy renamed into place
        PlaceMemory = 8, // the memory's copy renamed into place
        RemoveOriginal = 9, // the original transcript removed: the point of no return
        RemoveSidecar = 10, // the original's folder removed (best effort: a copy of whatever stays is in the backup)
        Finish = 11, // the README says what was done
    };

    /// <summary>What a move would do, read before anything changes: the confirmation dialog shows it.</summary>
    struct SessionFolderMovePlan
    {
        /// <summary>False: the move is refused (refusal says why) and nothing may change.</summary>
        bool ok{ false };
        /// <summary>Why the move is refused, in words for the dialog ("" when ok).</summary>
        std::wstring refusal;
        /// <summary>The transcript found for the session ("" = none: a session never messaged; nothing to move).</summary>
        std::wstring transcript;
        /// <summary>Its folder of tool results and agents beside it (&lt;id&gt;\), "" when it has none.</summary>
        std::wstring sidecar;
        /// <summary>The project folder the transcript is filed under now.</summary>
        std::wstring sourceProject;
        /// <summary>The new folder's project folder (&lt;projects&gt;\ClaudeProjectFolderName(newFolder)).</summary>
        std::wstring targetProject;
        /// <summary>True when a transcript exists, the request moves transcripts, and it is not filed under the target
        /// project already.</summary>
        bool transcriptMoves{ false };
        /// <summary>The transcript's size in bytes.</summary>
        uint64_t transcriptBytes{ 0 };
        /// <summary>The sidecar folder's files and their total size.</summary>
        uint32_t sidecarFiles{ 0 };
        uint64_t sidecarBytes{ 0 };
        /// <summary>True when the old folder's project memory will be copied.</summary>
        bool memoryCopies{ false };
        /// <summary>The memory's files (when it copies).</summary>
        uint32_t memoryFiles{ 0 };
        /// <summary>Why the memory is or is not copied, in words for the dialog.</summary>
        std::wstring memoryNote;
    };

    /// <summary>
    /// Reads what MoveSessionFolder would do, changing nothing: finds the session's transcript (refusing when two project
    /// folders hold one), its sidecar folder, the target project, and whether the memory copies. Refused when: the new folder
    /// does not exist or is the old one; the transcript is filed in two project folders; the target project already holds a
    /// transcript or folder of this id; a sidecar holds a link (a junction or symbolic link: copying it is not a move).
    /// </summary>
    /// <param name="request">The move asked for.</param>
    /// <returns>The plan. Never throws: a failure reads as a refusal naming it.</returns>
    /// <remarks>The caller checks first that no live claude runs the conversation (FindLiveClaudeOnConversation): a transcript
    /// a claude appends to must not be moved under it.</remarks>
    [[nodiscard]] SessionFolderMovePlan PlanSessionFolderMove(const SessionFolderMoveRequest& request) noexcept;

    /// <summary>What a move did.</summary>
    struct SessionFolderMoveResult
    {
        /// <summary>True when every step ran (leftovers aside).</summary>
        bool ok{ false };
        /// <summary>When !ok: what failed. Everything was put back as it was, unless rollbackIncomplete.</summary>
        std::wstring error;
        /// <summary>When !ok: some step could not be undone; error names what is where.</summary>
        bool rollbackIncomplete{ false };
        /// <summary>The backup's folder (the originals and the README); "" when no transcript moved.</summary>
        std::wstring backupFolder;
        /// <summary>Where the transcript is after the move ("" when there is none).</summary>
        std::wstring transcriptNow;
        /// <summary>True when the memory was copied.</summary>
        bool memoryCopied{ false };
        /// <summary>Files of the old sidecar folder that could not be removed (their copies are in the backup and in the new
        /// project folder): a warning, not a failure.</summary>
        std::vector<std::wstring> leftovers;
        /// <summary>One line per step done (for hooks.log).</summary>
        std::vector<std::wstring> steps;
    };

    /// <summary>
    /// Points one session's files at its folder's new place, as one transaction (FOLDER_GATE.md §4). Every original is
    /// first COPIED into &lt;backupRoot&gt;\&lt;stamp&gt; folder move &lt;id8&gt;\ and into the new project folder under
    /// temporary names, every copy verified by SHA-256; the original transcript is hashed again (unchanged); then the copies
    /// are renamed into place, and only then is the original transcript removed — the point of no return — and its sidecar
    /// folder after it. A failure before that point removes every copy made (the originals were never touched), so the files
    /// are as they were. The memory copy rides the same transaction: it is renamed into place with the transcript and taken
    /// away again on a rollback; the original memory always stays.
    /// </summary>
    /// <param name="request">The move asked for.</param>
    /// <param name="plan">PlanSessionFolderMove's answer for the same request (ok).</param>
    /// <returns>What happened. Never throws: an exception counts as a failure, rolled back like any other.</returns>
    /// <remarks>
    /// Runs on a worker thread (a transcript can be hundreds of MB: it is read four times and written twice). The README of
    /// the backup folder never starts with the version snapshots' marker, so their prune (StateBackups.h) never removes it.
    /// ⚠ Nothing may write the transcript meanwhile: the caller holds the session's start until the move answers.
    /// </remarks>
    [[nodiscard]] SessionFolderMoveResult MoveSessionFolder(const SessionFolderMoveRequest& request, const SessionFolderMovePlan& plan) noexcept;

    /// <summary>
    /// The SHA-256 of a file, read in 1 MiB blocks through Windows' CNG (any size; the engine's Sha256 takes one buffer).
    /// </summary>
    /// <param name="path">The file (a long path is read through \\?\).</param>
    /// <param name="hexDigest">Receives the digest as 64 lowercase hex digits.</param>
    /// <param name="bytes">Receives the number of bytes read.</param>
    /// <returns>True when the whole file was read and hashed. Never throws.</returns>
    [[nodiscard]] bool HashFileSha256(const std::wstring& path, std::wstring& hexDigest, uint64_t& bytes) noexcept;
}
