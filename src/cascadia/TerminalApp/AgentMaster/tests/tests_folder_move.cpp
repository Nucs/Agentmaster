// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — THE MISSING-FOLDER GATE's engine half (FOLDER_GATE.md; SessionFolderMove.{h,cpp}):
//   1. Claude Code's project folder name: the vectors of Claude Code 2.1.322's own rule (computed by the Python port that the
//      2026-12-05 resume-after-a-move test proved against the binary), the 200-unit boundary, surrogate pairs;
//   2. the folder probe (present, missing, a file, empty), the nearest existing folder, the folder comparison and re-rooting,
//      the memory folder's path;
//   3. the streaming SHA-256 against the standard "abc" vector;
//   4. the plan (what moves, the memory's verdicts) and its refusals (two project folders, the target taken, no new folder,
//      the same folder);
//   5. the move: the transcript, its folder and the memory in their new place, byte for byte, the originals in the backup
//      with a README, and nothing left under a temporary name;
//   6. THE ROLLBACK: a failure injected at every step before the point of no return leaves the files exactly as they were
//      (the originals byte for byte, no copy, no temporary name, no backup), and a failure after it leaves the move done.
// Everything happens in a scratch folder under %TEMP%: the user's ~\.claude and the profile are never touched.

#include "m5_tests.h"

#include <windows.h>

#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "../SessionFolderMove.h"

namespace
{
    namespace fs = std::filesystem;
    using Agentmaster::ClaudeMemoryFolderFor;
    using Agentmaster::ClaudeProjectFolderName;
    using Agentmaster::HashFileSha256;
    using Agentmaster::MoveSessionFolder;
    using Agentmaster::NearestExistingFolder;
    using Agentmaster::PlanSessionFolderMove;
    using Agentmaster::ProbeWorkingFolder;
    using Agentmaster::RerootPathUnderFolder;
    using Agentmaster::SameWorkingFolder;
    using Agentmaster::SessionFolderMoveRequest;
    using Agentmaster::SessionFolderMoveStep;
    using Agentmaster::WorkingFolderState;

    constexpr wchar_t kSession[] = L"9ad57a4c-1111-4222-8333-944455556666";

    /// <summary>Writes a file's bytes (creating its folder).</summary>
    void WriteBytes(const fs::path& path, const std::string& bytes)
    {
        fs::create_directories(path.parent_path());
        std::ofstream out{ path, std::ios::binary | std::ios::trunc };
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    /// <summary>A file's bytes ("" when it cannot be read).</summary>
    std::string ReadBytes(const fs::path& path)
    {
        std::ifstream in{ path, std::ios::binary };
        return std::string{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
    }

    /// <summary>True when any entry directly in a folder starts with the prefix (a leftover temporary name).</summary>
    bool AnyEntryStartsWith(const fs::path& folder, const std::wstring& prefix)
    {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator{ folder, ec })
        {
            if (entry.path().filename().wstring().rfind(prefix, 0) == 0)
            {
                return true;
            }
        }
        return false;
    }

    /// <summary>The number of entries directly in a folder (0 when it does not exist).</summary>
    size_t EntryCount(const fs::path& folder)
    {
        std::error_code ec;
        size_t n = 0;
        for (auto it = fs::directory_iterator{ folder, ec }; !ec && it != fs::directory_iterator{}; it.increment(ec))
        {
            ++n;
        }
        return n;
    }

    /// <summary>One scratch world: a projects folder, the old (missing) and new folders, a backups folder.</summary>
    struct World
    {
        fs::path root, projects, backups, newFolder;
        std::wstring oldFolder;
        fs::path oldProject, transcript, sidecarFile, memoryFile;
        std::string transcriptBytes, sidecarBytes, memoryBytes;

        /// <summary>Builds the world: the session's transcript, its tool-result file and the old folder's memory are filed
        /// under the OLD folder's project; the old folder itself does not exist (it "moved").</summary>
        explicit World(const std::wstring& tag)
        {
            root = fs::temp_directory_path() / (L"am-folder-move-" + std::to_wstring(::GetCurrentProcessId()) + L"-" + tag);
            std::error_code ec;
            fs::remove_all(root, ec);
            projects = root / L"claude" / L"projects";
            backups = root / L"profile" / L"backups";
            oldFolder = (root / L"work" / L"KvNode").wstring(); // never created: the folder that moved
            newFolder = root / L"work" / L"moved" / L"KvNode";
            fs::create_directories(newFolder);
            oldProject = projects / ClaudeProjectFolderName(oldFolder);
            transcript = oldProject / (std::wstring{ kSession } + L".jsonl");
            sidecarFile = oldProject / kSession / L"tool-results" / L"r1.txt";
            memoryFile = oldProject / L"memory" / L"MEMORY.md";
            transcriptBytes = "{\"type\":\"user\",\"cwd\":\"K:\\\\source\\\\KvNode\"}\n{\"type\":\"assistant\"}\n";
            transcriptBytes += std::string(1200000, 'x'); // past HashFileSha256's 1 MiB block: the streaming hash reads it in two
            sidecarBytes = "tool output\n";
            memoryBytes = "# Memory\n- the KvNode notes\n";
            WriteBytes(transcript, transcriptBytes);
            WriteBytes(sidecarFile, sidecarBytes);
            WriteBytes(memoryFile, memoryBytes);
        }

        ~World()
        {
            std::error_code ec;
            fs::remove_all(root, ec);
        }

        /// <summary>The request "Choose the folder…" makes for this world.</summary>
        SessionFolderMoveRequest Request() const
        {
            SessionFolderMoveRequest request;
            request.sessionId = kSession;
            request.oldFolder = oldFolder;
            request.newFolder = newFolder.wstring();
            request.projectsDir = projects.wstring();
            request.backupRoot = backups.wstring();
            request.memoryFrom = ClaudeMemoryFolderFor(request.projectsDir, oldFolder, {});
            request.memoryTo = ClaudeMemoryFolderFor(request.projectsDir, request.newFolder, {});
            request.recordText = L"title: httpasm";
            request.stamp = L"2026-12-05 21-30-00";
            return request;
        }

        /// <summary>The new folder's project folder.</summary>
        fs::path NewProject() const
        {
            return projects / ClaudeProjectFolderName(newFolder.wstring());
        }

        /// <summary>True when every original is where and as it was, and no copy, temporary name or backup exists.</summary>
        bool Untouched() const
        {
            const fs::path target = NewProject();
            return ReadBytes(transcript) == transcriptBytes && ReadBytes(sidecarFile) == sidecarBytes && ReadBytes(memoryFile) == memoryBytes &&
                   !fs::exists(target / (std::wstring{ kSession } + L".jsonl")) && !fs::exists(target / kSession) && !fs::exists(target / L"memory") &&
                   !AnyEntryStartsWith(target, L".") && EntryCount(backups) == 0;
        }
    };

    void TestProjectFolderName()
    {
        CHECK(ClaudeProjectFolderName(L"K:\\source\\KvNode") == L"K--source-KvNode", "project name: K:\\source\\KvNode -> K--source-KvNode (Claude Code's own folder)");
        CHECK(ClaudeProjectFolderName(L"C:\\work\\proj A.b_c") == L"C--work-proj-A-b-c", "project name: spaces, dots and underscores become dashes");
        CHECK(ClaudeProjectFolderName(L"C:\\\u05e4\u05e8\u05d5\u05d9\u05e7\u05d8\\x\U0001F600y") == L"C---------x--y", "project name: every UTF-16 unit that is not ASCII alnum is one dash (a surrogate pair is two)");
        CHECK(ClaudeProjectFolderName(L"").empty(), "project name: an empty folder names nothing");
        // The 200-unit boundary: 200 stays whole, 201 is cut and hashed.
        const std::wstring exactly200 = L"C:\\" + std::wstring(197, L'a');
        CHECK(ClaudeProjectFolderName(exactly200) == L"C--" + std::wstring(197, L'a'), "project name: a 200-unit name is kept whole");
        CHECK(ClaudeProjectFolderName(L"C:\\" + std::wstring(198, L'a')) == L"C--" + std::wstring(197, L'a') + L"-8x5zet", "project name: 201 units -> cut at 200 + the hash (vector -8x5zet)");
        CHECK(ClaudeProjectFolderName(L"C:\\" + std::wstring(199, L'a')) == L"C--" + std::wstring(197, L'a') + L"-7kaq2s", "project name: 202 units -> the hash vector -7kaq2s");
        CHECK(ClaudeProjectFolderName(L"C:\\" + std::wstring(250, L'Z')) == L"C--" + std::wstring(197, L'Z') + L"-vod5gl", "project name: 253 units -> the hash vector -vod5gl");
        std::wstring longPath = L"C:";
        for (int i = 0; i < 12; ++i)
        {
            wchar_t part[32]{};
            std::swprintf(part, 32, L"\\segment%02d_abcdefghij", i);
            longPath += part;
        }
        std::wstring dashed;
        for (const wchar_t c : longPath)
        {
            dashed.push_back(((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) ? c : L'-');
        }
        CHECK(ClaudeProjectFolderName(longPath) == dashed.substr(0, 200) + L"-ckif8x", "project name: a 254-unit path -> its first 200 units + the hash vector -ckif8x");
    }

    void TestProbeAndPaths()
    {
        const fs::path scratch = fs::temp_directory_path() / (L"am-folder-probe-" + std::to_wstring(::GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(scratch, ec);
        fs::create_directories(scratch / L"present");
        WriteBytes(scratch / L"afile", "x");
        CHECK(ProbeWorkingFolder((scratch / L"present").wstring()).state == WorkingFolderState::Present, "probe: an existing folder is Present");
        CHECK(ProbeWorkingFolder((scratch / L"gone").wstring()).state == WorkingFolderState::Missing, "probe: a folder that is not there is Missing");
        CHECK(ProbeWorkingFolder((scratch / L"gone" / L"deeper").wstring()).state == WorkingFolderState::Missing, "probe: a folder under a missing one is Missing (path not found)");
        CHECK(ProbeWorkingFolder((scratch / L"afile").wstring()).state == WorkingFolderState::NotAFolder, "probe: a FILE with the folder's name is NotAFolder");
        CHECK(ProbeWorkingFolder(L"").state == WorkingFolderState::Present, "probe: no folder recorded is never blocked");
        CHECK(!Agentmaster::WorkingFolderProblemText(ProbeWorkingFolder((scratch / L"gone").wstring())).empty(), "probe: a missing folder has words for the dialog");
        CHECK(Agentmaster::WorkingFolderProblemText(ProbeWorkingFolder((scratch / L"present").wstring())).empty(), "probe: a present folder has no problem words");
        CHECK(SameWorkingFolder(NearestExistingFolder((scratch / L"gone" / L"deeper").wstring()), scratch.wstring()), "nearest existing folder: two missing levels up to the scratch folder");
        CHECK(SameWorkingFolder(NearestExistingFolder((scratch / L"present").wstring()), (scratch / L"present").wstring()), "nearest existing folder: an existing folder is its own answer");
        fs::remove_all(scratch, ec);

        CHECK(SameWorkingFolder(L"K:\\Source\\KvNode\\", L"k:/source/kvnode"), "same folder: case, slashes and a trailing separator do not matter (Rule #8)");
        CHECK(!SameWorkingFolder(L"K:\\source\\KvNode", L"K:\\source\\KvNode2"), "same folder: a longer name is another folder");
        CHECK(!SameWorkingFolder(L"", L""), "same folder: empty spellings name nothing");
        CHECK(RerootPathUnderFolder(L"K:\\source\\KvNode\\src\\a", L"K:\\source\\KvNode", L"D:\\moved\\KvNode") == L"D:\\moved\\KvNode\\src\\a", "re-root: a path under the folder moves with it");
        CHECK(RerootPathUnderFolder(L"k:\\SOURCE\\kvnode", L"K:\\source\\KvNode", L"D:\\moved\\KvNode") == L"D:\\moved\\KvNode", "re-root: the folder itself (any case) becomes the new folder");
        CHECK(RerootPathUnderFolder(L"K:\\source\\KvNode2\\x", L"K:\\source\\KvNode", L"D:\\m") == L"K:\\source\\KvNode2\\x", "re-root: a sibling whose name starts the same stays");
        CHECK(RerootPathUnderFolder(L"K:\\other", L"K:\\source\\KvNode", L"D:\\m") == L"K:\\other", "re-root: a path elsewhere stays");
        CHECK(ClaudeMemoryFolderFor(L"C:\\cfg\\projects", L"K:\\source\\KvNode", {}) == L"C:\\cfg\\projects\\K--source-KvNode\\memory", "memory folder: <projects>\\<the folder's name>\\memory");
        CHECK(ClaudeMemoryFolderFor(L"C:\\cfg\\projects", L"K:\\repo\\sub", [](const std::wstring&) { return std::wstring{ L"K:\\repo" }; }) == L"C:\\cfg\\projects\\K--repo\\memory",
              "memory folder: keyed by the canonical git root, as Claude Code 2.1.322 keys it");

        // The streaming SHA-256 against the standard vector.
        const fs::path abc = fs::temp_directory_path() / (L"am-folder-hash-" + std::to_wstring(::GetCurrentProcessId()) + L".txt");
        WriteBytes(abc, "abc");
        std::wstring hex;
        uint64_t bytes = 0;
        CHECK(HashFileSha256(abc.wstring(), hex, bytes) && bytes == 3 && hex == L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha-256: the file \"abc\" hashes to the standard vector");
        fs::remove(abc, ec);
        CHECK(!HashFileSha256((fs::temp_directory_path() / L"am-no-such-file-xyz.txt").wstring(), hex, bytes) && hex.empty(), "sha-256: a missing file is a failure with no digest");
    }

    void TestPlanAndRefusals()
    {
        {
            World w{ L"plan" };
            const auto plan = PlanSessionFolderMove(w.Request());
            CHECK(plan.ok && plan.transcriptMoves, "plan: a transcript under the old folder's project moves");
            CHECK(SameWorkingFolder(plan.sourceProject, w.oldProject.wstring()) && SameWorkingFolder(plan.targetProject, w.NewProject().wstring()), "plan: from the old project to the new folder's project");
            CHECK(plan.transcriptBytes == w.transcriptBytes.size() && plan.sidecarFiles == 1 && plan.sidecarBytes == w.sidecarBytes.size(), "plan: the transcript's size and its folder's one file");
            CHECK(plan.memoryCopies && plan.memoryFiles == 1, "plan: the old folder's memory (1 file) is copied when the new folder has none");
            CHECK(w.Untouched(), "plan: planning changes nothing");
        }
        {
            World w{ L"plan-target-memory" };
            WriteBytes(w.NewProject() / L"memory" / L"OWN.md", "own");
            const auto plan = PlanSessionFolderMove(w.Request());
            CHECK(plan.ok && !plan.memoryCopies && plan.memoryNote.find(L"own") != std::wstring::npos, "plan: a new folder with memory of its own gets nothing merged or overwritten");
        }
        {
            World w{ L"plan-empty-memory" };
            fs::create_directories(w.NewProject() / L"memory");
            const auto plan = PlanSessionFolderMove(w.Request());
            CHECK(plan.ok && plan.memoryCopies, "plan: an EMPTY memory folder in the new place counts as none (the copy goes in)");
        }
        {
            World w{ L"plan-two" };
            WriteBytes(w.projects / L"C--elsewhere" / (std::wstring{ kSession } + L".jsonl"), "other");
            const auto plan = PlanSessionFolderMove(w.Request());
            CHECK(!plan.ok && plan.refusal.find(L"2 project folders") != std::wstring::npos, "plan: a conversation filed in two project folders is refused");
        }
        {
            // The id's FOLDER in the target (a transcript there would read as a second filing, refused above).
            World w{ L"plan-taken" };
            WriteBytes(w.NewProject() / kSession / L"stray.txt", "taken");
            const auto plan = PlanSessionFolderMove(w.Request());
            CHECK(!plan.ok && plan.refusal.find(L"already holds") != std::wstring::npos, "plan: a target project that holds this id's folder already is refused");
        }
        {
            World w{ L"plan-nofolder" };
            auto request = w.Request();
            request.newFolder = (w.root / L"not-made").wstring();
            CHECK(!PlanSessionFolderMove(request).ok, "plan: a new folder that does not exist is refused");
            request = w.Request();
            request.newFolder = w.oldFolder;
            fs::create_directories(w.oldFolder);
            CHECK(!PlanSessionFolderMove(request).ok, "plan: the folder the session has already is refused");
        }
        {
            World w{ L"plan-codex" };
            auto request = w.Request();
            request.moveTranscript = false;
            request.memoryFrom.clear();
            request.memoryTo.clear();
            const auto plan = PlanSessionFolderMove(request);
            CHECK(plan.ok && !plan.transcriptMoves && !plan.memoryCopies, "plan: a session whose files are not filed by folder (Codex) moves nothing");
            const auto result = MoveSessionFolder(request, plan);
            CHECK(result.ok && w.Untouched(), "move: nothing to move is a success that touches nothing");
        }
    }

    void TestMoveAndRollback()
    {
        {
            World w{ L"move" };
            const auto request = w.Request();
            const auto plan = PlanSessionFolderMove(request);
            const auto result = MoveSessionFolder(request, plan);
            const fs::path target = w.NewProject();
            CHECK(result.ok && result.error.empty() && result.leftovers.empty(), "move: done, nothing left over");
            CHECK(ReadBytes(target / (std::wstring{ kSession } + L".jsonl")) == w.transcriptBytes, "move: the transcript is in the new project, byte for byte");
            CHECK(ReadBytes(target / kSession / L"tool-results" / L"r1.txt") == w.sidecarBytes, "move: its folder moved with it");
            CHECK(SameWorkingFolder(result.transcriptNow, (target / (std::wstring{ kSession } + L".jsonl")).wstring()), "move: the result names the transcript's new place");
            CHECK(!fs::exists(w.transcript) && !fs::exists(w.oldProject / kSession), "move: the originals left the old project");
            CHECK(ReadBytes(target / L"memory" / L"MEMORY.md") == w.memoryBytes && ReadBytes(w.memoryFile) == w.memoryBytes && result.memoryCopied, "move: the memory was COPIED (the original stays)");
            const fs::path backup = fs::path{ result.backupFolder };
            CHECK(ReadBytes(backup / w.oldProject.filename() / (std::wstring{ kSession } + L".jsonl")) == w.transcriptBytes, "move: the backup holds the original transcript");
            CHECK(ReadBytes(backup / w.oldProject.filename() / kSession / L"tool-results" / L"r1.txt") == w.sidecarBytes, "move: the backup holds the original folder");
            const std::string readme = ReadBytes(backup / L"README.txt");
            CHECK(readme.find("Status: DONE") != std::string::npos && readme.find("title: httpasm") != std::string::npos, "move: the README says DONE and keeps the session's record");
            CHECK(readme.rfind("\xEF\xBB\xBF" "Agentmaster state snapshot", 0) != 0 && readme.find("Agentmaster moved a session") != std::string::npos,
                  "move: the README is never a version snapshot's (their prune must not remove it)");
            CHECK(!AnyEntryStartsWith(target, L"."), "move: no temporary name is left in the new project");
        }
        // Every step before the point of no return: the files exactly as they were.
        for (int step = static_cast<int>(SessionFolderMoveStep::BackupFolder); step <= static_cast<int>(SessionFolderMoveStep::RemoveOriginal); ++step)
        {
            World w{ L"rollback-" + std::to_wstring(step) };
            auto request = w.Request();
            request.failAtStep = step;
            const auto plan = PlanSessionFolderMove(request);
            const auto result = MoveSessionFolder(request, plan);
            const std::string label = "rollback at step " + std::to_string(step) + ": the move fails and every file is as it was (originals byte for byte, no copy, no temp name, no backup)";
            CHECK(!result.ok && !result.rollbackIncomplete && !result.error.empty() && w.Untouched(), label.c_str());
        }
        {
            // An empty memory folder taken away for the copy comes back when the move rolls back after placing the memory.
            World w{ L"rollback-empty-memory" };
            fs::create_directories(w.NewProject() / L"memory");
            auto request = w.Request();
            request.failAtStep = static_cast<int>(SessionFolderMoveStep::RemoveOriginal);
            const auto result = MoveSessionFolder(request, PlanSessionFolderMove(request));
            CHECK(!result.ok && fs::is_directory(w.NewProject() / L"memory") && EntryCount(w.NewProject() / L"memory") == 0 && ReadBytes(w.transcript) == w.transcriptBytes,
                  "rollback: an empty memory folder that gave way is put back, empty");
        }
        {
            // After the point of no return a failure is a leftover, never a rollback.
            World w{ L"leftover" };
            auto request = w.Request();
            request.failAtStep = static_cast<int>(SessionFolderMoveStep::RemoveSidecar);
            const auto result = MoveSessionFolder(request, PlanSessionFolderMove(request));
            CHECK(result.ok && result.leftovers.size() == 1 && !fs::exists(w.transcript) && fs::exists(w.NewProject() / (std::wstring{ kSession } + L".jsonl")),
                  "leftover: a failure after the original transcript went leaves the move done and names what stayed");
        }
        {
            // A session never messaged has no transcript: only the memory copies.
            World w{ L"no-transcript" };
            fs::remove(w.transcript);
            fs::remove_all(w.oldProject / kSession);
            const auto request = w.Request();
            const auto plan = PlanSessionFolderMove(request);
            const auto result = MoveSessionFolder(request, plan);
            CHECK(plan.ok && !plan.transcriptMoves && result.ok && result.memoryCopied && result.backupFolder.empty(), "move: no transcript -> only the memory copies, no backup is made");
        }
    }
}

void TestSessionFolderMove()
{
    TestProjectFolderName();
    TestProbeAndPaths();
    TestPlanAndRefusals();
    TestMoveAndRollback();
}
