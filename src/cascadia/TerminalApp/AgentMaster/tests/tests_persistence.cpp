// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster M5 engine test harness (7 partial files)
// Standalone engine test harness (NOT in the msbuild) -- run-m5-tests.bat compiles every TU
// unity-style without the WinRT PCH and links the engine .cpp. The tests + benches were
// split out of the former 6006-line m5_tests.cpp into themed TUs that share m5_tests.h.
//
// Partial files in this group (★ marks THIS file):
//   m5_tests.cpp              - the RUNNER: wmain (calls every entry point, in order) + the g_checks/g_failures defs
//   m5_tests.h                - shared header: the CHECK macro, the extern counters, the fixtures (MakeSession/Msg/UPS/NowMsTest), and all test entry-point declarations
//   tests_state.cpp           - state machine / ordered-state / wire / registry / fanout / fork-echo / typed-capture / ObserveClaude / supersede
//   tests_spawn_sched.cpp     - spawn builders / profile bootstrap / bridge round-trip / scheduler / enter-retry / build-prompt / scheduler integration / updater version+prefs
// ★ tests_persistence.cpp     - persistence / manager layout / window record / app settings / tab naming + color / engine window lifecycle
//   tests_transcript.cpp      - transcript scan + reconcilers / ProcessInspect tree+parse / transcript resolve / Codex / store / lineage / search / live / bring-to-front
//   tests_summary_anchor.cpp  - summary table-trim + user-msg noise / PromptAnchor (+ edge/corpus/benches) / pending-input
// ======================================================================================
//
// Agentmaster - M5 standalone test harness: persistence tests. Shared CHECK/fixtures/decls
// live in m5_tests.h; the runner (m5_tests.cpp) calls each entry point. See run-m5-tests.bat.
#include "m5_tests.h"

#include "../Engine.h" // the window-lifecycle `...In` seams (TestEngineWindowLifecycle)
#include "../LaunchPresets.h" // PERSISTENCE.md §17: launch-presets.json's consumed migration key (TestStateCompat)
#include "../SidePanelHistory.h" // SIDE_PANEL.md §2r: the "Sess" scope bits whose tokens the settings and the window record store (TestWindowRecord, TestAppSettings)
#include "../SidePanelCardReach.h" // SIDE_PANEL.md §2t: the collapsed card's day count, stored per window record (TestWindowRecord)
#include "../SidePanelFilters.h" // SIDE_PANEL.md §2l "The sections remember": the funnel panel's section bits, stored as tokens in settings.json (TestAppSettings)
#include "../StateBackups.h" // PERSISTENCE.md §17: the snapshots, the shadow paths, the version-change check (TestStateCompat)
#include "../StateCompat.h" // PERSISTENCE.md §17: the residue, the lookups, the writer stamp, the older-writer repair (TestStateCompat)
#include "../WindowName.h" // AGENT_MANAGER.md "The window name": the header's name rules (TestWindowRecord)

#include <algorithm> // TestUnreadableStateFiles: the kept copies in name (= creation) order
#include <fstream> // TestUnreadableStateFiles: raw bytes planted / read back (a BOM, NULs, a torn write)
#include <vector>

void TestPersistence()
{
    std::wprintf(L"Persistence (JSON + sessions + templates):\n");

    // Agentmaster (launch-model picker -> "Specify..."): the durable MODEL LIST. It is what fills
    // the prompt's drop-down, so its rules ARE the feature — a model you specified once must come
    // back, in the order you last used it, spelled the way you last typed it.
    {
        auto m = PushModelListEntry({}, L"claude-opus-4-8");
        CHECK(m.size() == 1 && m[0] == L"claude-opus-4-8", "model list: first push lands at the front");
        m = PushModelListEntry(m, L"gpt-5.6-sol");
        CHECK(m.size() == 2 && m[0] == L"gpt-5.6-sol" && m[1] == L"claude-opus-4-8", "model list: newest first");
        // Re-using an old model MOVES it (never duplicates), and the NEW spelling wins — the list
        // should read back what the user last typed, not an older casing of the same id.
        m = PushModelListEntry(m, L"Claude-Opus-4-8");
        CHECK(m.size() == 2 && m[0] == L"Claude-Opus-4-8" && m[1] == L"gpt-5.6-sol", "model list: re-use moves to front, case-insensitively, keeping the new spelling");
        // Surrounding whitespace comes free with a pasted id.
        m = PushModelListEntry(m, L"  opus  ");
        CHECK(m.size() == 3 && m[0] == L"opus", "model list: a pasted id is trimmed");
        // "" is Default — never an MRU entry.
        CHECK(PushModelListEntry(m, L"").size() == 3 && PushModelListEntry(m, L"   \t ").size() == 3, "model list: empty/blank is a no-op (Default is not a model)");
        // The cap drops the OLDEST, never the newest.
        std::vector<std::wstring> big;
        for (int i = 0; i < 40; ++i)
        {
            big = PushModelListEntry(big, L"m" + std::to_wstring(i), 5);
        }
        CHECK(big.size() == 5 && big[0] == L"m39" && big[4] == L"m35", "model list: capped, oldest dropped");
        // Disk round-trip (the file the prompt reads on every open).
        const auto text = SerializeModelList({ L"opus", L"claude-fable-5" });
        const auto back = DeserializeModelList(text);
        CHECK(back.size() == 2 && back[0] == L"opus" && back[1] == L"claude-fable-5", "model list: JSON round-trip preserves order");
        CHECK(DeserializeModelList(L"").empty() && DeserializeModelList(L"{ not json").empty(), "model list: a missing/corrupt file reads as none (the prompt still works)");

        // The LAST SPECIFIED model rides the same document (its "last" key): what the prompt opens
        // with. Absent when there is none, so a pre-"last" file and a never-committed profile read the
        // same, and every malformed value reads as "no pre-fill" rather than a wrong one.
        const auto withLast = SerializeModelList({ L"opus" }, L"claude-fable-5");
        CHECK(DeserializeLastSpecifiedModel(withLast) == L"claude-fable-5" && DeserializeModelList(withLast) == std::vector<std::wstring>({ L"opus" }),
              "last model: JSON round-trip, the list beside it untouched");
        CHECK(SerializeModelList({ L"opus" }).find(L"\"last\"") == std::wstring::npos && DeserializeLastSpecifiedModel(SerializeModelList({ L"opus" })).empty(),
              "last model: none remembered -> no key in the file");
        CHECK(DeserializeLastSpecifiedModel(L"").empty() && DeserializeLastSpecifiedModel(L"{ not json").empty(), "last model: a missing/corrupt file reads as none");
        CHECK(DeserializeLastSpecifiedModel(LR"j({"version":1,"models":[],"last":42})j").empty() && DeserializeLastSpecifiedModel(LR"j({"version":1,"models":[],"last":"  "})j").empty(),
              "last model: a non-string or blank value reads as none");
        CHECK(DeserializeLastSpecifiedModel(LR"j({"version":1,"models":[],"last":" opus "})j") == L"opus", "last model: a hand-edited value is trimmed");
    }

    // The "Fetch models" RESET semantics, on disk: the list is REPLACED by what came back (order
    // kept), not merged into. Runs against a scratch profile so the live one is never touched.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-modellist-" + NewSessionId();
        std::filesystem::create_directories(std::filesystem::path{ dir });
        std::wstring prevEnv;
        {
            wchar_t buf[1024]{};
            const DWORD got = ::GetEnvironmentVariableW(L"AGENTMASTER_PROFILE", buf, 1024);
            prevEnv.assign(buf, got);
        }
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", dir.c_str());

        CHECK(LoadModelList().empty(), "model list: a fresh profile starts with no saved models");
        CHECK(LoadLastSpecifiedModel().empty(), "last model: a fresh profile remembers none (the prompt opens with an empty box)");
        RememberSpecifiedModel(L"my-custom-model");
        RememberSpecifiedModel(L"another-one");
        CHECK(LoadModelList() == std::vector<std::wstring>({ L"another-one", L"my-custom-model" }), "model list: a SPECIFIED model is saved, newest first");
        // The remembered model is the newest COMMIT; every window reads it from this one file.
        CHECK(LoadLastSpecifiedModel() == L"another-one", "last model: the newest commit is remembered");
        // ...and it persists: a second read (a reopened prompt / another window) sees it.
        CHECK(LoadModelList().size() == 2, "model list: the saved list persists across reads");
        // Fetch RESETS: the specified ids are gone, replaced by the catalog in the given order.
        ResetModelList({ L"claude-opus-4-8", L"claude-sonnet-5", L"gpt-5.6-sol" });
        CHECK(LoadModelList() == std::vector<std::wstring>({ L"claude-opus-4-8", L"claude-sonnet-5", L"gpt-5.6-sol" }),
              "model list: Fetch REPLACES the list (order preserved), dropping earlier entries");
        // ...but a fetch is not a model the user chose: the prompt still opens with their last commit.
        CHECK(LoadLastSpecifiedModel() == L"another-one", "last model: a Fetch reset KEEPS it, though the rebuilt list no longer holds it");
        // Specifying after a reset prepends to the fetched list rather than starting over.
        RememberSpecifiedModel(L"typed-after-fetch");
        CHECK(LoadModelList().size() == 4 && LoadModelList()[0] == L"typed-after-fetch", "model list: a model specified after a Fetch joins the rebuilt list");
        CHECK(LoadLastSpecifiedModel() == L"typed-after-fetch", "last model: a commit after a Fetch replaces it");
        // A blank commit is "Default", not a model: it must neither reach the list nor clear the memory.
        RememberSpecifiedModel(L"  \t ");
        CHECK(LoadModelList().size() == 4 && LoadLastSpecifiedModel() == L"typed-after-fetch", "last model: a blank commit changes neither the list nor the remembered model");
        // Trimmed, and spelled exactly like the list's front entry (a re-used id keeps the NEW spelling).
        RememberSpecifiedModel(L"  Claude-Opus-4-8  ");
        CHECK(LoadModelList().size() == 4 && LoadModelList()[0] == L"Claude-Opus-4-8" && LoadLastSpecifiedModel() == L"Claude-Opus-4-8",
              "last model: trimmed, same spelling as the list's front entry");
        // A reset that dedupes / drops blanks still lands a clean list.
        ResetModelList({ L"a", L"", L"A", L"b" });
        CHECK(LoadModelList() == std::vector<std::wstring>({ L"a", L"b" }), "model list: reset dedupes case-insensitively (first spelling) and drops blanks");
        // An EMPTY reset is legal - it clears the list (the configured models still show, they are
        // merged in from settings at display time).
        ResetModelList({});
        CHECK(LoadModelList().empty(), "model list: an empty reset clears the saved list");
        CHECK(LoadLastSpecifiedModel() == L"Claude-Opus-4-8", "last model: even an empty reset keeps it");

        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", prevEnv.empty() ? nullptr : prevEnv.c_str());
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // Agentmaster: the published model-list parsers (ModelCatalog.h) behind the prompt's "Fetch
    // list". Both are TOTAL — anything unrecognized yields NO rows rather than a partial guess,
    // because a wrong id in the drop-down would launch a session that dies on an unknown model.
    {
        // Claude: the Models API's {"data":[{id, display_name}]} envelope.
        const auto claude = ParseAnthropicModelsJson(
            LR"j({"data":[{"type":"model","id":"claude-opus-4-5-20251101","display_name":"Claude Opus 4.5","created_at":"2025-11-01T00:00:00Z"},)j"
            LR"j({"type":"model","id":"claude-sonnet-5","display_name":"Claude Sonnet 5"}],"has_more":false,"first_id":"a","last_id":"b"})j");
        CHECK(claude.size() == 2, "catalog(claude): both models parse");
        CHECK(claude[0].id == L"claude-opus-4-5-20251101" && claude[0].displayName == L"Claude Opus 4.5", "catalog(claude): id + display_name, order preserved");
        CHECK(claude[1].id == L"claude-sonnet-5", "catalog(claude): second row");
        // Codex: the models-manager catalog — the id is `slug`, buried among ~40 tuning fields.
        const auto codex = ParseCodexModelsJson(
            LR"j({"models":[{"slug":"gpt-5.6-sol","display_name":"GPT-5.6 Sol","context_window":400000,"truncation_policy":{"mode":"tokens","limit":10000}},)j"
            LR"j({"slug":"gpt-5.4-mini","display_name":"GPT-5.4 mini"}]})j");
        CHECK(codex.size() == 2 && codex[0].id == L"gpt-5.6-sol" && codex[0].displayName == L"GPT-5.6 Sol", "catalog(codex): slug is the id, display_name the label");
        CHECK(codex[1].id == L"gpt-5.4-mini", "catalog(codex): later rows parse past the nested objects");
        // The dispatcher can't confuse the two shapes.
        CHECK(ParseModelCatalog(ModelCatalogSource::Claude, LR"j({"data":[{"id":"x"}]})j").size() == 1, "catalog: dispatch -> Claude shape");
        CHECK(ParseModelCatalog(ModelCatalogSource::Codex, LR"j({"models":[{"slug":"y"}]})j").size() == 1, "catalog: dispatch -> Codex shape");
        CHECK(ParseAnthropicModelsJson(LR"j({"models":[{"slug":"y"}]})j").empty(), "catalog: the WRONG shape yields nothing (never a partial guess)");
        // Rows with no usable id are dropped; a repeated id (paginated fetch) lists once.
        CHECK(ParseAnthropicModelsJson(LR"j({"data":[{"display_name":"no id"},{"id":"","display_name":"blank"},{"id":"ok"}]})j").size() == 1, "catalog: id-less rows dropped");
        const auto dup = ParseAnthropicModelsJson(LR"j({"data":[{"id":"dup","display_name":"first"},{"id":"dup","display_name":"second"}]})j");
        CHECK(dup.size() == 1 && dup[0].displayName == L"first", "catalog: a duplicate id lists once (first wins)");
        // Garbage / an error body / an empty response must never throw or invent rows.
        CHECK(ParseAnthropicModelsJson(L"").empty() && ParseCodexModelsJson(L"").empty(), "catalog: empty body -> no rows");
        CHECK(ParseAnthropicModelsJson(L"<html>401</html>").empty(), "catalog: an HTML error page -> no rows");
        CHECK(ParseAnthropicModelsJson(LR"j({"type":"error","error":{"type":"authentication_error"}})j").empty(), "catalog: an API error envelope -> no rows (a 401 offers nothing)");
        CHECK(ParseCodexModelsJson(LR"j({"models":"not-an-array"})j").empty(), "catalog: a wrong-typed models key -> no rows");
        CHECK(CatalogModelIds(claude) == std::vector<std::wstring>({ L"claude-opus-4-5-20251101", L"claude-sonnet-5" }), "catalog: ids extracted in order");
    }

    // Agentmaster: the drop-down's ORDER — the product rule, pinned. Groups in order:
    // [configured Launch models] [saved model list] [fetched Anthropic] [fetched Codex]. The configured
    // list is ALWAYS present (a fetch adds, never replaces) and Anthropic outranks Codex, because
    // this picker launches Claude sessions.
    {
        const std::vector<std::wstring> configured{ L"fable", L"opus", L"sonnet" };
        const std::vector<std::wstring> recent{ L"claude-opus-4-8", L"opus" }; // "opus" repeats the configured one
        const std::vector<std::wstring> anthropic{ L"claude-sonnet-5", L"claude-opus-4-8" }; // the 2nd repeats the MRU
        const std::vector<std::wstring> codex{ L"gpt-5.6-sol", L"gpt-5.4" };
        const auto merged = MergeModelIdGroups({ configured, recent, anthropic, codex });
        CHECK(merged == std::vector<std::wstring>({ L"fable", L"opus", L"sonnet", L"claude-opus-4-8", L"claude-sonnet-5", L"gpt-5.6-sol", L"gpt-5.4" }),
              "merge: configured -> recent -> Anthropic -> Codex, each id once, first occurrence wins");
        // The two guarantees the user asked for, stated as their own checks so a future reorder
        // trips on the RULE rather than on an incidental list.
        for (const auto& c : configured)
        {
            CHECK(std::find(merged.begin(), merged.end(), c) != merged.end(), "merge: every configured model is ALWAYS offered");
        }
        const auto firstCodex = std::find(merged.begin(), merged.end(), L"gpt-5.6-sol") - merged.begin();
        const auto lastClaude = std::find(merged.begin(), merged.end(), L"claude-sonnet-5") - merged.begin();
        CHECK(lastClaude < firstCodex, "merge: Anthropic ids come before Codex ids");
        // A fetch that returns NOTHING (no key, no network) must leave the base list intact.
        CHECK(MergeModelIdGroups({ configured, recent, {}, {} }) == std::vector<std::wstring>({ L"fable", L"opus", L"sonnet", L"claude-opus-4-8" }),
              "merge: an empty fetch leaves configured + recent exactly as they were");
        // Codex-ONLY (the no-API-key case that used to WIPE the box down to Codex ids).
        const auto codexOnly = MergeModelIdGroups({ configured, {}, {}, codex });
        CHECK(codexOnly.size() == 5 && codexOnly[0] == L"fable" && codexOnly[3] == L"gpt-5.6-sol",
              "merge: a Codex-only fetch APPENDS (the configured models keep the top)");
        // Case-insensitive dedupe, keeping the FIRST spelling (the configured list is the reference).
        const auto cased = MergeModelIdGroups({ { L"Opus" }, { L"opus", L"OPUS" } });
        CHECK(cased == std::vector<std::wstring>({ L"Opus" }), "merge: one model, one entry (case-insensitive, first spelling kept)");
        CHECK(MergeModelIdGroups({}).empty() && MergeModelIdGroups({ { L"", L"x", L"" } }) == std::vector<std::wstring>({ L"x" }), "merge: no groups / blank ids -> dropped");
    }

    // Agentmaster: where the drop-down lists the PRE-FILLED id (PlaceSeedAheadOfLongerIds). On focus the
    // editable ComboBox replaces its text with the FIRST listed id that starts with it (unless that id
    // equals the text), so the pre-filled model must come first among those ids, or the prompt would
    // open showing a model the user never chose.
    {
        // The ComboBox's rule, checked on every result: the first listed id that starts with the seed
        // (ASCII case folded) IS the seed, so the focus-time type-ahead finds the text itself.
        const auto typeAheadKeepsSeed = [](const std::vector<std::wstring>& ids, const std::wstring& seed) {
            const auto lowerAscii = [](const std::wstring& s) {
                std::wstring f = s;
                for (auto& c : f)
                {
                    if (c >= L'A' && c <= L'Z')
                    {
                        c = static_cast<wchar_t>(c - L'A' + L'a');
                    }
                }
                return f;
            };
            const std::wstring want = lowerAscii(seed);
            for (const auto& id : ids)
            {
                const std::wstring have = lowerAscii(id);
                if (have.size() >= want.size() && have.compare(0, want.size(), want) == 0)
                {
                    return have == want;
                }
            }
            return true; // no listed id starts with the seed: nothing can rewrite it
        };
        const std::vector<std::wstring> base{ L"fable", L"opus", L"sonnet", L"claude-opus-4-8" };
        // The usual case: a specified model heads the saved list, so the designed order stands.
        CHECK(PlaceSeedAheadOfLongerIds(base, L"claude-opus-4-8") == base, "seed: already first among the ids it prefixes -> list unchanged");
        CHECK(PlaceSeedAheadOfLongerIds(base, L"") == base, "seed: no seed -> list unchanged");
        CHECK(PlaceSeedAheadOfLongerIds(base, L"my-custom-model") == base, "seed: no listed id starts with it -> unchanged (nothing can capture it)");
        CHECK(PlaceSeedAheadOfLongerIds(base, L"OPUS") == base, "seed: a case variant of a listed id IS that id -> unchanged");
        // After a Fetch: a dated catalog id extends the alias the user typed, and the alias left the list.
        const std::vector<std::wstring> fetched{ L"fable", L"opus", L"sonnet", L"claude-opus-4-1-20250805", L"gpt-5.6-sol" };
        const auto inserted = PlaceSeedAheadOfLongerIds(fetched, L"claude-opus-4-1");
        CHECK(inserted == std::vector<std::wstring>({ L"fable", L"opus", L"sonnet", L"claude-opus-4-1", L"claude-opus-4-1-20250805", L"gpt-5.6-sol" }),
              "seed: absent and a longer id starts with it -> inserted just before that id");
        // Listed, but after a longer id that starts with it -> moved up, keeping the list's spelling.
        const auto moved = PlaceSeedAheadOfLongerIds({ L"gpt-5.6-sol", L"opus", L"GPT-5" }, L"gpt-5");
        CHECK(moved == std::vector<std::wstring>({ L"GPT-5", L"gpt-5.6-sol", L"opus" }), "seed: listed after a longer match -> moved in front of it, list spelling kept, no duplicate");
        // A configured id is no exception: a remembered "son" would otherwise open as "sonnet".
        const auto beforeConfigured = PlaceSeedAheadOfLongerIds(base, L"son");
        CHECK(beforeConfigured == std::vector<std::wstring>({ L"fable", L"opus", L"son", L"sonnet", L"claude-opus-4-8" }), "seed: a configured id it prefixes is handled the same way");
        CHECK(typeAheadKeepsSeed(inserted, L"claude-opus-4-1") && typeAheadKeepsSeed(moved, L"gpt-5") && typeAheadKeepsSeed(beforeConfigured, L"son") &&
                  typeAheadKeepsSeed(PlaceSeedAheadOfLongerIds(base, L"OPUS"), L"OPUS") && typeAheadKeepsSeed(PlaceSeedAheadOfLongerIds(base, L"claude-opus-4-8"), L"claude-opus-4-8"),
              "seed: on every result the first id that starts with the seed is the seed itself");
        // Without the placement the trap is real: the unplaced Fetch list fails the ComboBox's rule.
        CHECK(!typeAheadKeepsSeed(fetched, L"claude-opus-4-1"), "seed: (control) the raw Fetch list WOULD rewrite the pre-filled id");
    }

    // JSON round-trip of a small document.
    {
        auto o = json::Value::MkObj();
        o.Set(L"a", json::Value::MkStr(L"he\"llo\n"));
        o.Set(L"n", json::Value::MkNum(42));
        o.Set(L"b", json::Value::MkBool(true));
        auto arr = json::Value::MkArr();
        arr.Push(json::Value::MkNum(1));
        arr.Push(json::Value::MkStr(L"two"));
        o.Set(L"arr", std::move(arr));
        const auto text = json::Dump(o);
        const auto rt = json::Parse(text);
        CHECK(rt.has_value(), "json parses its own dump");
        CHECK(rt && rt->StrAt(L"a") == L"he\"llo\n", "json string escape round-trip");
        CHECK(rt && rt->I64At(L"n") == 42, "json number round-trip");
        CHECK(rt && rt->BoolAt(L"b") == true, "json bool round-trip");
        CHECK(rt && rt->Find(L"arr") && rt->Find(L"arr")->arr.size() == 2, "json array round-trip");
    }

    // enum round-trips.
    CHECK(SessionStateFromString(ToString(SessionState::NeedsApproval)) == SessionState::NeedsApproval, "state enum round-trip");
    CHECK(AutorunnerModeFromString(ToString(AutorunnerMode::Full)) == AutorunnerMode::Full && AutorunnerModeFromString(ToString(AutorunnerMode::Off)) == AutorunnerMode::Off, "mode enum round-trip (both modes)");
    // The stored words are the machine vocabulary and must never change: every sessions.json / settings.json
    // on disk carries them (the UI's "Paused" / "Auto" wording is AutorunnerModeDisplayName, a separate thing).
    CHECK(ToString(AutorunnerMode::Full) == L"Full" && ToString(AutorunnerMode::Off) == L"Off", "mode enum: the persisted words stay Off / Full");
    // The SemiAuto mode was removed (2026-10-09). A value an older build stored must load as Off (paused) —
    // never as Full: a session whose user asked to confirm each send must not start sending by itself.
    CHECK(AutorunnerModeFromString(L"SemiAuto") == AutorunnerMode::Off, "mode enum: a stored SemiAuto (removed mode) loads as Off, the safe direction");
    CHECK(AutorunnerModeFromString(L"anything else") == AutorunnerMode::Off && AutorunnerModeFromString(L"") == AutorunnerMode::Off, "mode enum: an unknown or empty word loads as Off");
    {
        // ...end to end through the two places a mode is stored: the cog's default and a session record.
        const auto legacySettings = DeserializeAppSettings(L"{\"settings\":{\"defaultAutorunnerMode\":\"SemiAuto\"}}");
        CHECK(legacySettings.defaultAutorunnerMode == AutorunnerMode::Off, "settings: a stored SemiAuto default loads as Off");
    }
    CHECK(PromptStatusFromString(ToString(PromptStatus::Held)) == PromptStatus::Held, "status enum round-trip");
    CHECK(PromptGateFromString(ToString(PromptGate::Manual)) == PromptGate::Manual, "gate enum round-trip");

    // Session round-trip (queue + autorunner preserved, incl. Sent status — no replay).
    {
        SessionInfo s;
        s.id = L"sid-1";
        s.title = L"My Task";
        s.workingDir = L"K:/api";
        s.state = SessionState::WaitingForInput;
        s.lastActivityUnixMs = 123456789;
        s.lastMessageWasQuestion = true; // PERSISTED (Rule #16): the question-guard must survive a crash so a queued prompt can't auto-answer it on reopen
        s.external = true; // adopted session: must survive the round-trip
        s.forkParentId = L"src-conv-7"; // a never-messaged fork remembers its source across restart (PERSISTED)
        s.tabColorHex = L"#61AFEF"; // tab color modes (Individual): the session's own color survives close/restore (PERSISTED)
        s.inferredWorkingDir = L"K:/api/src/deep"; // tab color modes (Inferred): the inferred-workdir cache survives restart (PERSISTED)
        s.pendingInput = L"an unsent draft\nwith a second line"; // PENDING_INPUT.md §5: the draft memory survives restart (PERSISTED)
        s.pendingInputUnixMs = 1784800000123; // the observation stamp keeps the staleness display honest
        s.pendingPasteRefs = L"paste #1 (+273 lines) -> bf8eefafa3e80676.txt"; // the paste-cache resolution annotation
        s.turnStartUnixMs = 1784800001000; // MOST RECENT sort: the turn-boundary stamps survive restart (PERSISTED) — a dormant session keeps its place
        s.turnEndUnixMs = 1784800002000;
        s.needsApprovalEdgeUnixMs = 1784800003000; // ...and so does the third instant it reads, the last needs-approval edge (2026-11-21)
        QueuedPrompt a;
        a.id = L"p1";
        a.label = L"add tests";
        a.text = L"please add unit tests";
        a.status = PromptStatus::Sent;
        a.sentAtUnixMs = 999;
        a.origin = PromptOrigin::Typed; // a directly-typed message must survive the round-trip
        QueuedPrompt b;
        b.id = L"p2";
        b.label = L"commit";
        b.text = L"commit it";
        b.gate = PromptGate::Manual;
        b.guardPattern = L"answers-a-question:ok";
        s.queue = { a, b };
        s.autorunner.mode = AutorunnerMode::Full;
        s.autorunner.throttleMs = 750;
        s.autorunner.stopOnError = false;
        s.autorunner.maxAutoSends = 7;
        s.autorunner.approval.pauseForHuman = false;
        s.autorunner.approval.autoApproveTools = { L"Read", L"Bash(git *)" };

        const auto text = SerializeSessions({ s });
        const auto back = DeserializeSessions(text);
        CHECK(back.size() == 1, "sessions round-trip count");
        if (back.size() == 1)
        {
            const auto& r = back[0];
            CHECK(r.id == L"sid-1" && r.title == L"My Task" && r.workingDir == L"K:/api", "session metadata");
            CHECK(r.state == SessionState::WaitingForInput, "session state");
            CHECK(r.lastMessageWasQuestion, "question-guard flag preserved (PERSISTED: a crash mustn't drop the guard and auto-answer a pending question)");
            CHECK(r.turnStartUnixMs == 1784800001000 && r.turnEndUnixMs == 1784800002000, "MOST RECENT turn-boundary stamps round-trip (PERSISTED: a dormant restored session keeps its order)");
            CHECK(r.needsApprovalEdgeUnixMs == 1784800003000 && MostRecentSortKeyMs(r) == 1784800003000,
                  "MOST RECENT needs-approval edge round-trips and still leads the key after the restore (PERSISTED: a card lifted by an approval keeps its place)");
            CHECK(r.external, "external flag preserved");
            CHECK(r.forkParentId == L"src-conv-7", "forkParentId preserved (PERSISTED: restores a never-messaged fork)");
            CHECK(r.tabColorHex == L"#61AFEF", "tabColorHex preserved (PERSISTED: an Individual-mode session keeps ITS color across restore)");
            CHECK(r.inferredWorkingDir == L"K:/api/src/deep", "inferredWorkingDir preserved (PERSISTED: a reopened session wears its inferred color immediately)");
            CHECK(r.pendingInput == L"an unsent draft\nwith a second line", "pendingInput preserved (PENDING_INPUT.md §5: the unsent-draft memory survives restart)");
            CHECK(r.pendingInputUnixMs == 1784800000123, "pendingInputUnixMs preserved (the staleness stamp)");
            CHECK(r.pendingPasteRefs == L"paste #1 (+273 lines) -> bf8eefafa3e80676.txt", "pendingPasteRefs preserved (the paste-cache annotation)");
            CHECK(r.queue.size() == 2, "queue size");
            CHECK(r.queue.size() == 2 && r.queue[0].status == PromptStatus::Sent && r.queue[0].sentAtUnixMs == 999, "Sent status preserved (no replay)");
            // DELIVERY.md RC3: a loaded Sent prompt's echo happened in a past run (or never will) —
            // it loads CONSUMED, so the Enter-retry watchdog can never read it as an in-flight,
            // un-acknowledged send and blind-press Enters on reopen (the restart press-storms).
            CHECK(r.queue.size() == 2 && r.queue[0].echoed, "a loaded Sent prompt reads echoed=true (restart press-storm fix)");
            CHECK(r.queue.size() == 2 && !r.queue[1].echoed, "a loaded Pending prompt stays echoed=false");
            CHECK(r.queue.size() == 2 && r.queue[0].origin == PromptOrigin::Typed && r.queue[1].origin == PromptOrigin::Autorun, "prompt origin preserved (Typed vs Flight)");
            CHECK(r.queue.size() == 2 && r.queue[1].gate == PromptGate::Manual && r.queue[1].guardPattern == L"answers-a-question:ok", "prompt gate+guard preserved");
            CHECK(r.autorunner.mode == AutorunnerMode::Full && r.autorunner.throttleMs == 750 && !r.autorunner.stopOnError && r.autorunner.maxAutoSends == 7, "autorunner preserved");
            CHECK(!r.autorunner.approval.pauseForHuman && r.autorunner.approval.autoApproveTools.size() == 2, "approval policy preserved");
        }

        // A sessions.json written by a build that still had the SemiAuto mode: the same record with its
        // stored mode word replaced. It must load as Off (paused) and keep everything else — the queue
        // above all (the removed mode must not cost a session its queued prompts).
        {
            std::wstring legacy = text;
            const auto modeAt = legacy.find(L"\"Full\"");
            CHECK(modeAt != std::wstring::npos, "legacy SemiAuto: the serialized record carries its mode word");
            if (modeAt != std::wstring::npos)
            {
                legacy.replace(modeAt, 6, L"\"SemiAuto\"");
                const auto old = DeserializeSessions(legacy);
                CHECK(old.size() == 1 && old[0].autorunner.mode == AutorunnerMode::Off, "legacy SemiAuto: a stored SemiAuto session mode loads as Off");
                CHECK(old.size() == 1 && old[0].queue.size() == 2 && old[0].autorunner.maxAutoSends == 7, "legacy SemiAuto: the queue and the other autorunner fields are kept");
            }
        }
        // No interrupt hold in that record: the pair is not written at all (a record without a hold stays byte-unchanged).
        CHECK(text.find(L"interruptHeld") == std::wstring::npos, "interrupt hold: absent from a record without one");
    }

    // The INTERRUPT HOLD is part of the persisted mode (2026-10-26, DELIVERY.md §14 — "we need the mode per session
    // persisted"): a session parked by an Esc ("Paused → Auto on your next message") comes back held after a restart, so
    // the user's next message resumes the mode they chose; an incoherent pair on disk never resumes anything.
    {
        SessionInfo held;
        held.id = L"held-1";
        held.title = L"held";
        held.workingDir = L"C:/w";
        held.autorunner.mode = AutorunnerMode::Full;
        CHECK(TakeInterruptHold(held.autorunner, 1792900000123), "interrupt hold: taken on an Auto session");
        const auto text = SerializeSessions({ held });
        CHECK(text.find(L"\"interruptHeldMode\"") != std::wstring::npos && text.find(L"\"interruptHeldUnixMs\"") != std::wstring::npos,
              "interrupt hold: the held mode and the marker's stamp are written");
        const auto back = DeserializeSessions(text);
        CHECK(back.size() == 1 && back[0].autorunner.mode == AutorunnerMode::Off && InterruptHoldActive(back[0].autorunner),
              "interrupt hold: loads held (Paused now, a resume pending)");
        CHECK(back.size() == 1 && back[0].autorunner.interruptHeldMode == AutorunnerMode::Full && back[0].autorunner.interruptHeldUnixMs == 1792900000123,
              "interrupt hold: the held mode and the resume anchor round-trip");
        if (back.size() == 1)
        {
            // The loaded hold behaves as the live one did: a message stamped before the marker resumes nothing, one
            // after it resumes the held mode.
            auto a = back[0].autorunner;
            CHECK(ResumeInterruptHold(a, 1792900000000) == AutorunnerMode::Off && InterruptHoldActive(a),
                  "interrupt hold: a reloaded hold ignores a message older than the marker");
            CHECK(ResumeInterruptHold(a, 1792900001000) == AutorunnerMode::Full && a.mode == AutorunnerMode::Full && !InterruptHoldActive(a),
                  "interrupt hold: a reloaded hold resumes on the user's next message");
        }
        // Incoherent pairs on disk (a hand edit, a half-written record) are dropped, never resumed.
        const auto incoherent = [](const std::wstring& autorunnerJson) {
            const auto r = DeserializeSessions(L"{\"version\":1,\"sessions\":[{\"id\":\"x\",\"title\":\"x\",\"workingDir\":\"C:/w\",\"autorunner\":" +
                                               autorunnerJson + L"}]}");
            return r.size() == 1 && !InterruptHoldActive(r[0].autorunner) && r[0].autorunner.interruptHeldMode == AutorunnerMode::Off &&
                   r[0].autorunner.interruptHeldUnixMs == 0;
        };
        CHECK(incoherent(L"{\"mode\":\"Full\",\"interruptHeldMode\":\"Full\",\"interruptHeldUnixMs\":1792900000123}"),
              "interrupt hold: dropped when the mode is not Off (no hold is running)");
        CHECK(incoherent(L"{\"mode\":\"Off\",\"interruptHeldMode\":\"Full\"}"), "interrupt hold: dropped without the marker's stamp");
        CHECK(incoherent(L"{\"mode\":\"Off\",\"interruptHeldMode\":\"Off\",\"interruptHeldUnixMs\":1792900000123}"),
              "interrupt hold: dropped when nothing is held");
        CHECK(incoherent(L"{\"mode\":\"Off\",\"interruptHeldMode\":\"SemiAuto\",\"interruptHeldUnixMs\":1792900000123}"),
              "interrupt hold: a held SemiAuto (a removed mode, read as Off) holds nothing");
    }

    // The two pauses the engine makes on its own (DELIVERY.md §22) are part of the persisted mode as well: the ERROR HOLD, because
    // the app restart that cut a turn off is often followed by another before the session works again, and the pause after an
    // UNDELIVERED prompt, because the user must still be told why the runner is Paused. A Paused nobody but the user made stays
    // without either.
    {
        const auto record = [](const wchar_t* id) {
            SessionInfo s;
            s.id = id;
            s.title = id;
            s.workingDir = L"C:/w";
            s.autorunner.mode = AutorunnerMode::Off;
            return s;
        };
        auto error = record(L"error-1");
        error.autorunner.stopOnErrorPausedMode = AutorunnerMode::Full;
        error.autorunner.stopOnErrorPausedEpisodeMs = 1792900000456;
        auto lost = record(L"lost-1");
        lost.autorunner.mode = AutorunnerMode::Full;
        PauseForUndeliveredPrompt(lost.autorunner, L"prompt-7");
        const auto back = DeserializeSessions(SerializeSessions({ error, lost }));
        CHECK(back.size() == 2 && ErrorHoldActive(back[0].autorunner) && back[0].autorunner.stopOnErrorPausedMode == AutorunnerMode::Full &&
                  back[0].autorunner.stopOnErrorPausedEpisodeMs == 1792900000456,
              "error hold: the mode it gives back and its episode round-trip");
        CHECK(back.size() == 2 && WhyRunnerPaused(back[1].autorunner) == RunnerPauseCause::Undelivered && back[1].autorunner.undeliveredPausedMode == AutorunnerMode::Full &&
                  back[1].autorunner.undeliveredPausedPromptId == L"prompt-7",
              "undelivered pause: the reason and its prompt round-trip");
        const auto byUser = SerializeSessions({ record(L"user-1") });
        CHECK(byUser.find(L"stopOnErrorPaused") == std::wstring::npos && byUser.find(L"undeliveredPaused") == std::wstring::npos, "pause records: absent from a Paused the user chose");
        error.autorunner.mode = AutorunnerMode::Full; // the user switched it back on; a record under Auto means nothing
        CHECK(SerializeSessions({ error }).find(L"stopOnErrorPaused") == std::wstring::npos, "error hold: not written once the runner is on Auto");

        // What a hand edit or a half-written record can hold: at most one reason is loaded, and none under Auto.
        const auto loaded = [](const std::wstring& autorunnerJson) {
            const auto r = DeserializeSessions(L"{\"version\":1,\"sessions\":[{\"id\":\"x\",\"title\":\"x\",\"workingDir\":\"C:/w\",\"autorunner\":" +
                                               autorunnerJson + L"}]}");
            return r.size() == 1 ? r[0].autorunner : AutorunnerState{};
        };
        const auto underAuto = loaded(L"{\"mode\":\"Full\",\"stopOnErrorPausedMode\":\"Full\",\"stopOnErrorPausedEpisodeMs\":5,\"undeliveredPausedMode\":\"Full\"}");
        CHECK(underAuto.mode == AutorunnerMode::Full && underAuto.stopOnErrorPausedMode == AutorunnerMode::Off && underAuto.undeliveredPausedMode == AutorunnerMode::Off,
              "pause records: dropped under Auto");
        const auto withHold = loaded(L"{\"mode\":\"Off\",\"interruptHeldMode\":\"Full\",\"interruptHeldUnixMs\":1792900000123,\"stopOnErrorPausedMode\":\"Full\"}");
        CHECK(WhyRunnerPaused(withHold) == RunnerPauseCause::Interrupted && withHold.stopOnErrorPausedMode == AutorunnerMode::Off, "pause records: the interrupt hold is the one reason kept");
        const auto both = loaded(L"{\"mode\":\"Off\",\"stopOnErrorPausedMode\":\"Full\",\"undeliveredPausedMode\":\"Full\",\"undeliveredPausedPromptId\":\"p\"}");
        CHECK(WhyRunnerPaused(both) == RunnerPauseCause::Error && both.undeliveredPausedMode == AutorunnerMode::Off && both.undeliveredPausedPromptId.empty(), "pause records: an error hold before an undelivered pause");
        CHECK(WhyRunnerPaused(loaded(L"{\"mode\":\"Off\",\"stopOnErrorPausedMode\":\"SemiAuto\",\"undeliveredPausedMode\":\"SemiAuto\"}")) == RunnerPauseCause::None,
              "pause records: a removed mode (read as Off) is nothing to give back");
    }

    // Codex managed session: the agent kind + the rollout resume target (codexSessionId) round-trip,
    // and a default (Claude) session carries NEITHER key, so an all-Claude sessions.json is unchanged.
    {
        SessionInfo cx;
        cx.id = L"codex-handle-1"; // OUR durable handle (the registry / persistence / tab-map key)
        cx.title = L"proxmox homelab";
        cx.workingDir = L"K:/source/proxmox";
        cx.kind = AgentKind::Codex;
        cx.codexSessionId = L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a"; // the codex resume uuid
        SessionInfo claudeDefault;
        claudeDefault.id = L"claude-1";
        const auto text = SerializeSessions({ cx, claudeDefault });
        const auto back = DeserializeSessions(text);
        CHECK(back.size() == 2, "codex+claude sessions round-trip count");
        if (back.size() == 2)
        {
            CHECK(back[0].kind == AgentKind::Codex, "codex session kind preserved");
            CHECK(back[0].codexSessionId == L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", "codex resume uuid (codexSessionId) preserved");
            CHECK(back[1].kind == AgentKind::Claude && back[1].codexSessionId.empty(), "default session is Claude with no codex uuid");
            CHECK(back[0].forkParentId.empty() && back[1].forkParentId.empty(), "a non-fork session carries no forkParentId (key omitted when empty)");
            CHECK(back[0].tabColorHex.empty() && back[1].tabColorHex.empty() && back[0].inferredWorkingDir.empty() && back[1].inferredWorkingDir.empty(),
                  "default sessions carry no tab-color-mode fields");
        }
        // Tab color modes: both new keys are OMITTED when empty, so a pre-feature sessions.json is
        // byte-unchanged (the forkParentId/codexSessionId omission contract).
        CHECK(text.find(L"tabColorHex") == std::wstring::npos && text.find(L"inferredWorkingDir") == std::wstring::npos,
              "empty tabColorHex/inferredWorkingDir keys omitted from the serialized document");
        // PENDING_INPUT.md §5: the draft trio is likewise omitted when there is no draft.
        CHECK(text.find(L"pendingInput") == std::wstring::npos && text.find(L"pendingPasteRefs") == std::wstring::npos,
              "draft-free sessions carry no pendingInput/pendingInputUnixMs/pendingPasteRefs keys");
    }

    // Templates: capture-from-queue resets ids/status; apply assigns fresh ids + Pending.
    {
        std::vector<QueuedPrompt> queue;
        QueuedPrompt a;
        a.id = L"x";
        a.label = L"impl";
        a.text = L"implement";
        a.status = PromptStatus::Sent; // should NOT carry into the template/apply
        queue.push_back(a);

        const auto tmpl = MakeTemplateFromQueue(L"impl-test-fix", queue);
        CHECK(tmpl.name == L"impl-test-fix" && tmpl.prompts.size() == 1, "template captured");
        CHECK(tmpl.prompts.size() == 1 && tmpl.prompts[0].id.empty(), "template prompt id reset");

        const auto ttext = SerializeTemplates({ tmpl });
        const auto tback = DeserializeTemplates(ttext);
        CHECK(tback.size() == 1 && tback[0].name == L"impl-test-fix", "templates round-trip");

        std::vector<QueuedPrompt> target;
        AppendTemplateToQueue(target, tmpl);
        CHECK(target.size() == 1, "apply appends");
        CHECK(target.size() == 1 && !target[0].id.empty() && target[0].status == PromptStatus::Pending, "apply: fresh id + Pending");
        AppendTemplateToQueue(target, tmpl);
        CHECK(target.size() == 2 && target[0].id != target[1].id, "apply twice: distinct ids");
    }
}

void TestManagerLayout()
{
    std::wprintf(L"Manager layout (splitter geometry persistence):\n");
    auto approx = [](double a, double b) { return (a > b ? a - b : b - a) < 1e-9; };

    // Round-trip of in-band fractions.
    {
        ManagerLayout in;
        in.boardFraction = 0.55;
        in.treeFraction = 0.62;
        const auto out = DeserializeLayout(SerializeLayout(in));
        CHECK(approx(out.boardFraction, 0.55), "layout boardFraction round-trip");
        CHECK(approx(out.treeFraction, 0.62), "layout treeFraction round-trip");
    }

    // Empty / unparseable text -> defaults (no throw, no zero that would vanish a pane).
    {
        const auto out = DeserializeLayout(L"");
        CHECK(approx(out.boardFraction, 0.4) && approx(out.treeFraction, 0.4), "layout defaults on empty");
        const auto out2 = DeserializeLayout(L"not json at all");
        CHECK(approx(out2.boardFraction, 0.4) && approx(out2.treeFraction, 0.4), "layout defaults on garbage");
    }

    // Out-of-band values are rejected back to the default (a corrupt file can't collapse a pane).
    {
        const auto out = DeserializeLayout(L"{\"boardFraction\":0.99,\"treeFraction\":0.0}");
        CHECK(approx(out.boardFraction, 0.4), "layout rejects too-large board -> default");
        CHECK(approx(out.treeFraction, 0.4), "layout rejects zero tree -> default");
        const auto out2 = DeserializeLayout(L"{\"boardFraction\":-3,\"treeFraction\":0.5}");
        CHECK(approx(out2.boardFraction, 0.4), "layout rejects negative board -> default");
        CHECK(approx(out2.treeFraction, 0.5), "layout keeps in-band tree alongside a bad board");
    }

    // A missing field keeps its default; a present in-band field is honored.
    {
        const auto out = DeserializeLayout(L"{\"treeFraction\":0.3}");
        CHECK(approx(out.boardFraction, 0.4), "layout missing board -> default");
        CHECK(approx(out.treeFraction, 0.3), "layout present tree honored");
    }
}

// Agentmaster M10: the per-window WindowRecord — per-window UI state (geometry + lens + ORDERED
// tab refs) layered OVER the session-archive model (sessions.json stays the session source of
// truth, so a Claude tab here is just a sessionId reference, never a copy). Verify the whole
// tree round-trips: geometry (incl. a negative coordinate from a 2nd monitor), ordered Claude
// (ref) + Other (opaque actionsJson) tabs, and the Manager lens. Plus the one-file-per-window
// disk path (Save/Load/Delete), self-cleaning.
void TestWindowRecord()
{
    std::wprintf(L"Window record (per-window workspace persistence, M10):\n");
    auto approx = [](double a, double b) { return (a > b ? a - b : b - a) < 1e-9; };

    WindowRecord in;
    in.windowId = L"win-guid-1";
    in.geometry.hasPosition = true;
    in.geometry.x = 120;
    in.geometry.y = -40; // a real negative coordinate (2nd monitor) must survive
    in.geometry.hasSize = true;
    in.geometry.width = 1280;
    in.geometry.height = 800;
    in.geometry.launchMode = L"maximized";
    // PERSISTENCE.md §21: the window's normal rectangle (screen pixels, its monitor's DPI) — every field non-default, with a
    // negative left (a monitor left of the primary), so a dropped or swapped field fails the round-trip.
    in.geometry.hasNormalRect = true;
    in.geometry.normalLeft = -1700;
    in.geometry.normalTop = 120;
    in.geometry.normalWidth = 1163;
    in.geometry.normalHeight = 990;
    in.geometry.normalDpi = 144;

    // A Claude tab is a REFERENCE — just the session id (its full record lives in sessions.json).
    TabEntry claude;
    claude.kind = TabKind::Claude;
    claude.tabColor = L"#FFD700";
    claude.sessionId = L"conv-abc";
    in.tabs.push_back(claude);

    // An Other tab is opaque: actionsJson is WT ActionAndArgs — itself JSON, so this also tests
    // nested-JSON-as-a-string escaping survives the round-trip.
    TabEntry other;
    other.kind = TabKind::Other;
    other.actionsJson = L"[{\"action\":\"newTab\",\"profile\":\"pwsh\"}]";
    in.tabs.push_back(other);

    // A Codex tab is a REFERENCE like Claude (the resume uuid lives on the referenced SessionInfo).
    TabEntry codex;
    codex.kind = TabKind::Codex;
    codex.sessionId = L"codex-handle-1";
    in.tabs.push_back(codex);

    // Selected tab persisted by stable identity (Claude conversation id preferred; index is the shell
    // fallback). Both set to non-default values so a dropped field FAILS the round-trip (a -1 default
    // would otherwise mask a missing index).
    in.selectedSessionId = L"conv-abc";
    in.selectedTabIndex = 1;
    // The window name (AGENT_MANAGER.md "The window name"): non-empty so a dropped key fails the round-trip, with an em
    // dash and a Hebrew letter so the escaper's non-ASCII path is pinned too (a name is free text the user typed).
    in.name = L"Research \x2014 \x05D0";
    in.managerTabColor = L"#3A6EA5"; // the RETIRED pinned-Manager-tab per-window color — the Manager is a page now and nothing reads it, but the key must still round-trip so an older record is never wiped (non-default so a dropped field fails the round-trip)

    in.manager.selectedId = L"conv-abc";
    in.manager.scopeDir = L"K:/api";
    in.manager.selectedPromptId = L"q1";
    in.manager.collapsedDirs.push_back(L"K:/old");
    in.manager.layout.boardFraction = 0.5;
    in.manager.layout.treeFraction = 0.45;
    in.manager.treeScope = 2; // EXTERNAL — non-default so a dropped field fails the round-trip
    // The board's bookmark-tag filter (OR semantics), persisted per window. TWO tags in a
    // deliberate non-alphabetical order, so both the multi-tag case and the click ORDER are pinned.
    in.manager.boardTagFilter = { L"Release", L"bug" };
    in.manager.boardShowUntagged = false; // non-default (it defaults ON) so a dropped field fails the round-trip

    // Side panel per-window layout: all three SET (in-band / committed), so a dropped field fails
    // the round-trip (the unset sentinels 0 / -1 would otherwise mask it).
    in.sidePanelWidthFraction = 0.3;
    in.sidePanelSplitFraction = 0.6;
    in.sidePanelCollapsed = 1; // collapsed (the tri-state's TRUE)
    in.sidePanelSummaryHidden = 1; // the "Sum" toggle OFF (the tri-state's TRUE) — set so a dropped key fails the round-trip
    in.sidePanelAiMode = 1; // the filter box's "AI" toggle ON (SIDE_PANEL.md §2h; the tri-state's TRUE) — set so a dropped key fails the round-trip
    in.sidePanelHistory = 1; // the header's "Sess" toggle ON (SIDE_PANEL.md §2r; the tri-state's TRUE) — set so a dropped key fails the round-trip
    in.sidePanelHistoryScopes = static_cast<int>(kSidePanelHistoryScopePaths | kSidePanelHistoryScopeReplies); // two non-adjacent scopes, so a dropped or shifted bit fails
    in.sidePanelHistoryOnly = 1; // the Closed button's third view, "only closed" (SIDE_PANEL.md §2w; the tri-state's TRUE)
    in.sidePanelSearchHidden = 1; // the Search button: the filter box hidden (SIDE_PANEL.md §2w; the tri-state's TRUE)
    in.sidePanelGlobal = true; // GLOBAL card scope — non-default (LOCAL is the fixed default; an absent key == false) so a dropped key fails the round-trip

    const auto out = DeserializeWindowRecord(SerializeWindowRecord(in));

    CHECK(out.windowId == L"win-guid-1", "record windowId round-trip");
    CHECK(out.geometry.hasPosition && approx(out.geometry.x, 120) && approx(out.geometry.y, -40), "geometry position (negative y) round-trip");
    CHECK(out.geometry.hasSize && approx(out.geometry.width, 1280) && approx(out.geometry.height, 800), "geometry size round-trip");
    CHECK(out.geometry.launchMode == L"maximized", "geometry launchMode round-trip");
    CHECK(out.geometry.hasNormalRect && approx(out.geometry.normalLeft, -1700) && approx(out.geometry.normalTop, 120) &&
              approx(out.geometry.normalWidth, 1163) && approx(out.geometry.normalHeight, 990) && approx(out.geometry.normalDpi, 144),
          "geometry normal rectangle round-trip (PERSISTENCE.md §21)");
    {
        // A record an older build wrote (no normal rectangle) reads as none, and writes none back: it stays what it was.
        WindowRecord older = in;
        older.geometry.hasNormalRect = false;
        const auto olderText = SerializeWindowRecord(older);
        CHECK(olderText.find(L"hasNormalRect") == std::wstring::npos && olderText.find(L"normalWidth") == std::wstring::npos,
              "geometry without a normal rectangle writes none of its keys (an older record is unchanged)");
        CHECK(!DeserializeWindowRecord(olderText).geometry.hasNormalRect, "geometry without a normal rectangle reads as none");
        // Trusted only whole: a zero size or an impossible DPI reads as none (the restore then takes the older fields), never
        // as a 0-px window.
        WindowRecord zero = in;
        zero.geometry.normalWidth = 0;
        CHECK(!DeserializeWindowRecord(SerializeWindowRecord(zero)).geometry.hasNormalRect, "a normal rectangle with no width reads as none");
        WindowRecord badDpi = in;
        badDpi.geometry.normalDpi = 5000;
        CHECK(!DeserializeWindowRecord(SerializeWindowRecord(badDpi)).geometry.hasNormalRect, "a normal rectangle with an impossible DPI reads as none");
    }

    CHECK(out.tabs.size() == 3, "tab count + order preserved");
    if (out.tabs.size() == 3)
    {
        CHECK(out.tabs[0].kind == TabKind::Claude, "tab[0] is Claude");
        CHECK(out.tabs[0].tabColor == L"#FFD700", "Claude tab color round-trip");
        CHECK(out.tabs[0].sessionId == L"conv-abc", "Claude tab sessionId reference round-trip");
        CHECK(out.tabs[1].kind == TabKind::Other, "tab[1] is Other");
        CHECK(out.tabs[1].actionsJson == L"[{\"action\":\"newTab\",\"profile\":\"pwsh\"}]", "Other tab actionsJson (nested JSON) round-trip");
        CHECK(out.tabs[2].kind == TabKind::Codex, "tab[2] is Codex");
        CHECK(out.tabs[2].sessionId == L"codex-handle-1", "Codex tab sessionId reference round-trip");
    }

    CHECK(out.selectedSessionId == L"conv-abc", "selected tab persisted by stable Claude id (round-trip)");
    CHECK(out.selectedTabIndex == 1, "selectedTabIndex shell fallback (round-trip)");
    CHECK(out.name == L"Research \x2014 \x05D0", "the window name (the caption while set) round-trips, non-ASCII kept");
    CHECK(out.managerTabColor == L"#3A6EA5", "managerTabColor (retired Manager-tab color, kept for back-compat) round-trip");

    CHECK(out.manager.selectedId == L"conv-abc", "lens selectedId round-trip");
    CHECK(out.manager.scopeDir == L"K:/api", "lens scopeDir round-trip");
    CHECK(out.manager.selectedPromptId == L"q1", "lens selectedPromptId round-trip");
    CHECK(out.manager.collapsedDirs.size() == 1 && out.manager.collapsedDirs[0] == L"K:/old", "lens collapsedDirs round-trip");
    CHECK(approx(out.manager.layout.boardFraction, 0.5) && approx(out.manager.layout.treeFraction, 0.45), "lens splitter fractions round-trip");
    CHECK(out.manager.treeScope == 2, "lens treeScope (shared tree/board scope) round-trip");
    CHECK(out.manager.boardTagFilter.size() == 2 &&
              out.manager.boardTagFilter[0] == L"Release" &&
              out.manager.boardTagFilter[1] == L"bug",
          "lens boardTagFilter (board bookmark-tag filter) round-trip, order + casing preserved");
    CHECK(out.manager.boardShowUntagged == false, "lens boardShowUntagged (the board's Untagged chip) round-trip");
    CHECK(approx(out.sidePanelWidthFraction, 0.3), "sidePanelWidthFraction (per-window separator) round-trip");
    CHECK(approx(out.sidePanelSplitFraction, 0.6), "sidePanelSplitFraction (per-window cards/summary split) round-trip");
    CHECK(out.sidePanelCollapsed == 1, "sidePanelCollapsed committed TRUE round-trips as 1 (not the -1 unset)");
    CHECK(out.sidePanelSummaryHidden == 1, "sidePanelSummaryHidden (the Sum toggle OFF) committed TRUE round-trips as 1 (not the -1 unset)");
    CHECK(out.sidePanelAiMode == 1, "sidePanelAiMode (the AI toggle ON) committed TRUE round-trips as 1 (not the -1 unset)");
    CHECK(out.sidePanelHistory == 1, "sidePanelHistory (the Sess toggle ON) committed TRUE round-trips as 1 (not the -1 unset)");
    CHECK(out.sidePanelHistoryScopes == static_cast<int>(kSidePanelHistoryScopePaths | kSidePanelHistoryScopeReplies), "sidePanelHistoryScopes (the Sess hover panel's scopes) round-trip through their tokens");
    CHECK(SerializeWindowRecord(in).find(L"\"sidePanelHistoryScopes\":\"paths replies\"") != std::wstring::npos, "sidePanelHistoryScopes is stored as its tokens, never the bit mask");
    CHECK(out.sidePanelHistoryOnly == 1, "sidePanelHistoryOnly (the Closed button's 'only closed') committed TRUE round-trips as 1 (not the -1 unset)");
    CHECK(out.sidePanelSearchHidden == 1, "sidePanelSearchHidden (the filter box hidden by the Search button) committed TRUE round-trips as 1 (not the -1 unset)");
    CHECK(out.sidePanelGlobal == true, "sidePanelGlobal (the per-window card-list scope) round-trips GLOBAL");

    // Tolerant of a missing / corrupt document.
    {
        const auto empty = DeserializeWindowRecord(L"");
        CHECK(empty.windowId.empty() && empty.tabs.empty(), "empty text -> empty record (no throw)");
        const auto garbage = DeserializeWindowRecord(L"}{not json");
        CHECK(garbage.windowId.empty(), "garbage text -> empty record (no throw)");
        // An older record (no treeScope key) and an out-of-range value both land on LOCAL (0).
        const auto legacy = DeserializeWindowRecord(L"{\"windowId\":\"w\",\"manager\":{\"selectedId\":\"s\"}}");
        CHECK(legacy.manager.treeScope == 0, "missing treeScope -> LOCAL (older record)");
        CHECK(legacy.managerTabColor.empty(), "missing managerTabColor -> empty (older record, no Manager-tab color)");
        // The board's tag chips: a record predating them must read "no filter, untagged SHOWN" —
        // the untagged default matters as much as the round-trip above, since a false here would
        // reopen every existing window with its untagged cards silently hidden.
        CHECK(legacy.manager.boardTagFilter.empty(), "missing boardTagFilter -> no tag filter (older record)");
        CHECK(legacy.manager.boardShowUntagged == true, "missing boardShowUntagged -> ON (older record still shows untagged cards)");
        const auto outOfRange = DeserializeWindowRecord(L"{\"windowId\":\"w\",\"manager\":{\"treeScope\":7}}");
        CHECK(outOfRange.manager.treeScope == 0, "out-of-range treeScope clamps to LOCAL");
        // Side panel: a pre-feature record reads UNSET (0 fractions / -1 collapsed) — "follow the
        // GLOBAL default at open", so the last-adjustment-anywhere rule keeps seeding it. NOTE the
        // {"version":1,"window":{...}} ENVELOPE — DeserializeWindowRecord only reads the "window"
        // object (an un-enveloped body parses to a default record, making any check vacuous).
        const auto sideLegacy = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\"}}");
        CHECK(sideLegacy.windowId == L"w", "envelope sanity: the legacy side-panel probe actually parsed a record");
        CHECK(sideLegacy.sidePanelWidthFraction == 0.0 && sideLegacy.sidePanelSplitFraction == 0.0, "missing sidePanel fractions -> unset (older record follows the global defaults)");
        CHECK(sideLegacy.sidePanelCollapsed == -1, "missing sidePanelCollapsed -> -1 unset (older record follows the global default)");
        CHECK(sideLegacy.sidePanelSummaryHidden == -1, "missing sidePanelSummaryHidden -> -1 unset (a record from before the Sum toggle follows the global default)");
        CHECK(sideLegacy.sidePanelAiMode == -1, "missing sidePanelAiMode -> -1 unset (a record from before the AI toggle follows the global default)");
        CHECK(sideLegacy.sidePanelHistory == -1, "missing sidePanelHistory -> -1 unset (a record from before the Sess toggle follows the global default)");
        CHECK(sideLegacy.sidePanelHistoryScopes == -1, "missing sidePanelHistoryScopes -> -1 unset (a record from before the Sess scopes follows the global default)");
        CHECK(sideLegacy.sidePanelHistoryOnly == -1 && sideLegacy.sidePanelSearchHidden == -1, "missing sidePanelHistoryOnly / sidePanelSearchHidden -> -1 unset (a record from before SIDE_PANEL.md §2w)");
        // The card-list scope has NO global default: an absent key is LOCAL, full stop — a
        // pre-feature record must never reopen listing another window's tabs.
        CHECK(sideLegacy.sidePanelGlobal == false, "missing sidePanelGlobal -> LOCAL (a pre-feature record never lists another window's tabs)");
        // The window name: a record from before it reads UNNAMED, so the window keeps the caption it always had (the
        // focused tab's title); a hand-edited non-string value is no name either, never a crash or a "42" caption.
        CHECK(sideLegacy.name.empty(), "missing name -> unnamed (a record from before the window name keeps the tab-title caption)");
        {
            const auto nameBad = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"name\":42}}");
            CHECK(nameBad.windowId == L"w" && nameBad.name.empty(), "a non-string name -> unnamed");
        }
        // ⚠ The name is written even when EMPTY: only a member every save writes is in the default document's template,
        // and only such a member can be put back by the older-writer repair (PERSISTENCE.md §17) after a build that
        // predates the feature rewrote the file. Pinned so an "omit it when empty" tidy-up cannot silently lose names.
        {
            WindowRecord unnamed;
            unnamed.windowId = L"w-unnamed";
            CHECK(SerializeWindowRecord(unnamed).find(L"\"name\":\"\"") != std::wstring::npos, "an unnamed window still writes \"name\":\"\" (the older-writer repair's template needs it)");
        }
        // An out-of-band stored fraction degrades to UNSET (the global default), never a
        // degenerate layout; a committed FALSE stays 0 (distinct from the -1 unset); a non-bool
        // scope value (hand-edited) reads LOCAL — the safe direction.
        const auto sideBad = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelWidthFraction\":0.9,\"sidePanelSplitFraction\":0.01,\"sidePanelCollapsed\":false,\"sidePanelSummaryHidden\":false,\"sidePanelGlobal\":\"yes\"}}");
        CHECK(sideBad.windowId == L"w", "envelope sanity: the out-of-band side-panel probe actually parsed a record");
        CHECK(sideBad.sidePanelWidthFraction == 0.0 && sideBad.sidePanelSplitFraction == 0.0, "out-of-band sidePanel fractions -> unset (degrade to the global defaults)");
        CHECK(sideBad.sidePanelCollapsed == 0, "sidePanelCollapsed committed FALSE reads 0 (a real choice, not the -1 unset)");
        CHECK(sideBad.sidePanelSummaryHidden == 0, "sidePanelSummaryHidden committed FALSE reads 0 (the Sum toggle ON chosen, not the -1 unset)");
        // A non-bool "Sum" value (hand-edited) is no choice at all: it stays UNSET and follows the global default.
        const auto sumBad = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelSummaryHidden\":\"yes\"}}");
        CHECK(sumBad.windowId == L"w" && sumBad.sidePanelSummaryHidden == -1, "sidePanelSummaryHidden non-bool -> -1 unset (follows the global default)");
        // An unset value is OMITTED on save (the record keeps meaning "follow the global default").
        {
            WindowRecord unsetSum;
            unsetSum.windowId = L"w";
            CHECK(SerializeWindowRecord(unsetSum).find(L"sidePanelSummaryHidden") == std::wstring::npos, "sidePanelSummaryHidden -1 unset is not written (absent == follow the global default)");
            CHECK(SerializeWindowRecord(unsetSum).find(L"sidePanelAiMode") == std::wstring::npos, "sidePanelAiMode -1 unset is not written (absent == follow the global default)");
        }
        // The "AI" toggle (SIDE_PANEL.md §2h) — the same tri-state rules as "Sum": a committed FALSE is a real choice (0, the
        // cards chosen), and a non-bool value (hand-edited) is no choice at all (-1, the global default decides).
        {
            const auto aiOff = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelAiMode\":false}}");
            CHECK(aiOff.windowId == L"w" && aiOff.sidePanelAiMode == 0, "sidePanelAiMode committed FALSE reads 0 (the cards chosen, not the -1 unset)");
            const auto aiBad = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelAiMode\":1}}");
            CHECK(aiBad.windowId == L"w" && aiBad.sidePanelAiMode == -1, "sidePanelAiMode non-bool (a number) -> -1 unset (follows the global default)");
            WindowRecord aiChosenOff;
            aiChosenOff.windowId = L"w";
            aiChosenOff.sidePanelAiMode = 0;
            CHECK(DeserializeWindowRecord(SerializeWindowRecord(aiChosenOff)).sidePanelAiMode == 0, "sidePanelAiMode committed FALSE round-trips as 0 (written, unlike the unset -1)");
        }
        // The "Sess" toggle and its scopes (SIDE_PANEL.md §2r) — the same tri-state rules: unset is not written; a committed
        // FALSE and an EMPTY scope list are real choices (0) that round-trip; a value of the wrong type is no choice (-1); an
        // unknown token is skipped, never an error, so a newer build's scope or a hand edit can only search less widely.
        {
            WindowRecord unsetSess;
            unsetSess.windowId = L"w";
            const auto unsetText = SerializeWindowRecord(unsetSess);
            CHECK(unsetText.find(L"sidePanelHistory") == std::wstring::npos, "sidePanelHistory and its scopes -1 unset are not written (absent == follow the global defaults)");
            WindowRecord sessChosenOff;
            sessChosenOff.windowId = L"w";
            sessChosenOff.sidePanelHistory = 0;
            sessChosenOff.sidePanelHistoryScopes = 0;
            const auto offBack = DeserializeWindowRecord(SerializeWindowRecord(sessChosenOff));
            CHECK(offBack.sidePanelHistory == 0, "sidePanelHistory committed FALSE round-trips as 0 (written, unlike the unset -1)");
            CHECK(offBack.sidePanelHistoryScopes == 0, "sidePanelHistoryScopes committed EMPTY round-trips as 0 (no scope chosen, unlike the unset -1)");
            const auto sessBad = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelHistory\":\"yes\",\"sidePanelHistoryScopes\":3}}");
            CHECK(sessBad.windowId == L"w" && sessBad.sidePanelHistory == -1 && sessBad.sidePanelHistoryScopes == -1, "a non-bool Sess and non-string scopes -> -1 unset (follow the global defaults)");
            const auto sessOdd = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelHistoryScopes\":\"Fuzzy, telepathy;prompts\"}}");
            CHECK(sessOdd.sidePanelHistoryScopes == static_cast<int>(kSidePanelHistoryScopeFuzzy | kSidePanelHistoryScopePrompts), "scope tokens read without case and with any separator; an unknown token is skipped");
        }
        // The third view and the Search button (SIDE_PANEL.md §2w) - the same tri-state rules again.
        {
            WindowRecord unset;
            unset.windowId = L"w";
            CHECK(SerializeWindowRecord(unset).find(L"sidePanelSearchHidden") == std::wstring::npos, "sidePanelSearchHidden -1 unset is not written (absent == follow the global default)");
            WindowRecord chosen;
            chosen.windowId = L"w";
            chosen.sidePanelHistory = 1;
            chosen.sidePanelHistoryOnly = 0;
            chosen.sidePanelSearchHidden = 0;
            const auto text = SerializeWindowRecord(chosen);
            const auto back = DeserializeWindowRecord(text);
            CHECK(back.sidePanelHistory == 1 && back.sidePanelHistoryOnly == 0 && back.sidePanelSearchHidden == 0, "the third view and the Search button committed FALSE round-trip as 0 (real choices, unlike the unset -1)");
            // What an older build reads of a window that lists only closed sessions: a plain true, "open and closed".
            chosen.sidePanelHistoryOnly = 1;
            CHECK(SerializeWindowRecord(chosen).find(L"\"sidePanelHistory\":true") != std::wstring::npos && SerializeWindowRecord(chosen).find(L"\"sidePanelHistoryOnly\":true") != std::wstring::npos,
                  "'only closed' is a key of its own beside a sidePanelHistory that stays a boolean (a build from before it reads open and closed)");
            const auto bad = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelHistoryOnly\":1,\"sidePanelSearchHidden\":\"yes\"}}");
            CHECK(bad.windowId == L"w" && bad.sidePanelHistoryOnly == -1 && bad.sidePanelSearchHidden == -1, "a non-bool third view and Search button -> -1 unset (follow the global defaults)");
        }
        CHECK(sideBad.sidePanelGlobal == false, "sidePanelGlobal non-bool -> LOCAL (never another window's tabs on a corrupt value)");
        // The scope key is written ONLY for a GLOBAL choice: `false` carries no information (no
        // global default exists to override), so a never-flipped window's record stays byte-identical
        // to a pre-feature one. Pinned both ways so a future "always write it" can't silently change
        // what an absent key means.
        {
            WindowRecord localOnly;
            localOnly.windowId = L"w-local";
            CHECK(SerializeWindowRecord(localOnly).find(L"sidePanelGlobal") == std::wstring::npos, "sidePanelGlobal LOCAL (false) is OMITTED from the record");
            WindowRecord global;
            global.windowId = L"w-global";
            global.sidePanelGlobal = true;
            const auto text = SerializeWindowRecord(global);
            CHECK(text.find(L"sidePanelGlobal") != std::wstring::npos, "sidePanelGlobal GLOBAL (true) is written");
            CHECK(DeserializeWindowRecord(text).sidePanelGlobal == true, "sidePanelGlobal GLOBAL survives the on-disk shape");
        }
        // The collapsed card's REACH (SIDE_PANEL.md §2t): this window's count of the days of use without opening its panel, and
        // the day it last moved — per window, written together as "yyyy-mm-dd" text and a number, only once the count moved.
        {
            CHECK(sideLegacy.sidePanelCardLastDay == 0 && sideLegacy.sidePanelCardDaysUnopened == 0,
                  "missing sidePanelCard* -> no day, 0 days (a pre-feature record keeps the whole edge)");
            WindowRecord counted;
            counted.windowId = L"w-card";
            counted.sidePanelCardLastDay = SidePanelCardDayNumber(2026, 11, 27);
            counted.sidePanelCardDaysUnopened = 6;
            const auto text = SerializeWindowRecord(counted);
            CHECK(text.find(L"\"sidePanelCardLastDay\":\"2026-11-27\"") != std::wstring::npos, "sidePanelCardLastDay is stored as its yyyy-mm-dd text");
            CHECK(text.find(L"\"sidePanelCardDaysUnopened\":6") != std::wstring::npos, "sidePanelCardDaysUnopened is stored as a number");
            const auto back = DeserializeWindowRecord(text);
            CHECK(back.sidePanelCardLastDay == SidePanelCardDayNumber(2026, 11, 27) && back.sidePanelCardDaysUnopened == 6,
                  "the card's count and its day round-trip through the on-disk shape");
            WindowRecord never;
            never.windowId = L"w-never";
            CHECK(SerializeWindowRecord(never).find(L"sidePanelCard") == std::wstring::npos,
                  "a count that never moved is OMITTED (the record stays byte-identical to a pre-feature one)");
            WindowRecord openedToday;
            openedToday.windowId = L"w-open";
            openedToday.sidePanelCardLastDay = SidePanelCardDayNumber(2026, 11, 27);
            openedToday.sidePanelCardDaysUnopened = 0; // the panel was open today: the count started over
            const auto openText = SerializeWindowRecord(openedToday);
            CHECK(openText.find(L"\"sidePanelCardLastDay\":\"2026-11-27\"") != std::wstring::npos && openText.find(L"\"sidePanelCardDaysUnopened\":0") != std::wstring::npos,
                  "a count that started over today is written (its day is what keeps the rest of today from counting)");
            const auto bad = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelCardLastDay\":\"2026-02-30\",\"sidePanelCardDaysUnopened\":-4}}");
            CHECK(bad.windowId == L"w" && bad.sidePanelCardLastDay == 0 && bad.sidePanelCardDaysUnopened == 0,
                  "an impossible day and a negative count read as no day, 0 days");
            const auto wrongTypes = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelCardLastDay\":20784,\"sidePanelCardDaysUnopened\":\"6\"}}");
            CHECK(wrongTypes.windowId == L"w" && wrongTypes.sidePanelCardLastDay == 0 && wrongTypes.sidePanelCardDaysUnopened == 0,
                  "a numeric day and a text count (hand edits) read as no day, 0 days");
            const auto odd = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelCardLastDay\":\"2026-11-27\",\"sidePanelCardDaysUnopened\":7.5}}");
            CHECK(odd.sidePanelCardLastDay == SidePanelCardDayNumber(2026, 11, 27) && odd.sidePanelCardDaysUnopened == 7, "a fractional count is cut to whole days");
            const auto huge = DeserializeWindowRecord(L"{\"version\":1,\"window\":{\"windowId\":\"w\",\"sidePanelCardDaysUnopened\":1e15}}");
            CHECK(huge.sidePanelCardDaysUnopened == kSidePanelCardMaxDays && huge.sidePanelCardLastDay == 0, "a runaway count stops at the cap; a count without a day keeps its count");
            CHECK(DeserializeWindowRecord(SerializeWindowRecord(huge)).sidePanelCardDaysUnopened == kSidePanelCardMaxDays, "the capped count is written and read back as the cap");
        }
    }

    // The Agent Manager header's name rules (WindowName.h): one line, no blank ends, a cap that never splits a surrogate
    // pair — and an empty result UNNAMES the window (its caption follows the focused tab again).
    {
        CHECK(NormalizeWindowName(L"Research") == L"Research", "window name: a plain name is kept as typed");
        CHECK(NormalizeWindowName(L"  Deep  work \x05D0  ") == L"Deep  work \x05D0", "window name: blank ends dropped, inner spacing and non-ASCII kept");
        CHECK(NormalizeWindowName(L"a\r\nb\tc") == L"a  b c", "window name: CR, LF and TAB become spaces (a caption is one line)");
        CHECK(NormalizeWindowName(L"x\x2028y\x0085z\x007F") == L"x y z", "window name: line / paragraph separators, NEL and DEL become spaces; a trailing one is trimmed");
        CHECK(NormalizeWindowName(L"").empty() && NormalizeWindowName(L" \t\r\n").empty(), "window name: empty or blank -> \"\" (unname the window)");
        CHECK(NormalizeWindowName(L"\x00A0\x3000\x200B\xFEFF").empty(), "window name: only invisible blanks -> \"\" (never an invisible caption)");
        CHECK(NormalizeWindowName(L"\xFEFFName\x00A0") == L"Name", "window name: a BOM / no-break space at the ends is trimmed");
        {
            const std::wstring longName(kMaxWindowNameLength + 50, L'w');
            CHECK(NormalizeWindowName(longName).size() == kMaxWindowNameLength, "window name: capped at kMaxWindowNameLength code units");
            // A surrogate pair straddling the cap: its high half would end the name, so it is dropped with its low half.
            std::wstring straddle(kMaxWindowNameLength - 1, L'a');
            straddle += L"\xD83D\xDE00"; // U+1F600, its high half at index cap-1
            straddle += L"tail";
            const auto cut = NormalizeWindowName(straddle);
            CHECK(cut.size() == kMaxWindowNameLength - 1 && cut.back() == L'a', "window name: the cap never ends on half of a surrogate pair");
            // A cut that lands in a run of spaces leaves no trailing blank.
            std::wstring spaced(kMaxWindowNameLength - 2, L'b');
            spaced += L"      end";
            CHECK(NormalizeWindowName(spaced) == std::wstring(kMaxWindowNameLength - 2, L'b'), "window name: a cut inside spaces is trimmed again");
        }
        CHECK(kQuakeWindowName == L"_quake", "window name: the quake switch is WT's \"_quake\" (the caption and the record skip it)");
    }

    // Disk round-trip (one file per window under .agentmaster\windows\). Uses a sentinel id and
    // cleans up, so it neither collides with nor leaves residue among real window records.
    {
        WindowRecord rec;
        rec.windowId = L"__m5test_window__";
        rec.geometry.hasSize = true;
        rec.geometry.width = 640;
        rec.tabs.push_back(TabEntry{}); // one default (Claude) tab
        SaveWindowRecord(rec);
        bool found = false;
        for (const auto& w : LoadWindowRecords())
        {
            if (w.windowId == L"__m5test_window__")
            {
                found = true;
                CHECK(w.geometry.hasSize && approx(w.geometry.width, 640), "disk record geometry survives Save/Load");
                CHECK(w.tabs.size() == 1, "disk record tabs survive Save/Load");
            }
        }
        CHECK(found, "SaveWindowRecord then LoadWindowRecords finds it");
        DeleteWindowRecord(L"__m5test_window__");
        bool stillThere = false;
        for (const auto& w : LoadWindowRecords())
        {
            stillThere = stillThere || (w.windowId == L"__m5test_window__");
        }
        CHECK(!stillThere, "DeleteWindowRecord prunes the file");
    }
}

void TestAppSettings()
{
    std::wprintf(L"App settings (the Settings cog):\n");

    // Round-trip every field with non-default values.
    {
        AppSettings in;
        in.skipPermissions = false;
        in.shimSkipPermissions = false; // non-default (default true = the claude shim's behaviour before it had a switch)
        in.model = L"opus";
        in.launchModels = L"Opus 4.6 | claude-opus-4-6\nMine | my-model"; // non-default (default = the shipped 3-model kDefaultLaunchModels list) — launch-model picker
        in.includeCoAuthoredBy = false;
        in.defaultAutorunnerMode = AutorunnerMode::Full;
        in.maxAutoSends = 7;
        in.stopOnError = false;
        in.pauseOnHumanInput = false;
        in.draftSwapUseCtrlS = false; // non-default (default true = Ctrl+S stash is the swap's first rung)
        in.preserveDraftOnSend = false; // non-default (default true = the DRAFT SWAP is on) — PENDING_INPUT.md §9
        in.restoreDraftOnResume = false; // non-default (default true = the restore RE-FILL is on) — PENDING_INPUT.md §10
        in.carryDraftOnFork = false; // non-default (default true = the FORK CARRY is on) — PENDING_INPUT.md §11
        in.resumeApiErrorTurns = false; // non-default (default true = the API-ERROR REWIND before a resume) — HOOKS.md "API-error turns"
        in.autoRestartOnConnectionLost = false; // non-default (default true = the automatic restart after a lost connection) — HOOKS.md "Connection lost mid-response — the automatic restart"
        in.confirmBeforeKill = false;
        in.reapOrphanedSessions = false; // non-default (default true = the §13a orphan reaper is armed) — OBSERVER.md
        in.uiStallAutoRestart = false; // non-default (default true = the ui-stall RESTART tier is armed) — Engine.h escalation
        in.reopenWindowsAtStart = ReopenWindowsAtStart::OneWindow; // non-default (default Ask = the question) — PERSISTENCE.md §18
        in.softwareRendering = true; // non-default (default false = the GPU) — RENDERING.md: every terminal on the CPU (WARP)
        in.pauseHiddenTerminals = false; // non-default (default true) — RENDERING.md §4c: hidden terminals keep drawing
        in.releaseHiddenTerminalDevices = false; // non-default (default true) — RENDERING.md §4c: hidden terminals keep their GPU device
        in.releaseHiddenTerminalDevicesAfterSeconds = 0; // non-default (default 60) — 0 is meaningful: release at once
        in.tabRenameCommitMode = TabRenameCommitMode::ClickAwayOrEnter; // non-default (default is ClickAwayOrShiftEnter)
        in.favoriteIcon = FavoriteIcon::Star; // non-default (default is Crown)
        in.sidePanelCardLeather = SidePanelCardLeather::Charcoal; // non-default (default Cognac) — SIDE_PANEL.md §2q, the collapsed card's leather
        in.tabColorMode = TabColorMode::Individual; // non-default (default is WorkingDirectory) — tab color modes
        in.inferGitRoot = false; // non-default (default true) — "Use .git folder to infer" OFF
        in.flashRingColor = L"#8000FF00"; // non-default (default #CCFF0000) — 50%-opaque green flash ring (alpha byte = opacity)
        in.pendingDotsLightColor = L"#FF112233"; // non-default (default #FFE0A92B) — pending "3 dots" shown on a DARK tab/card bg
        in.pendingDotsDarkColor = L"#FF445566"; // non-default (default #FF5A3E00) — pending "3 dots" shown on a LIGHT tab/card bg
        in.defaultLaunchDir = L"K:/work";
        in.env = L"FOO=bar;BAZ=qux";
        in.archiveSplitFraction = 0.33;
        in.summaryPanelWidthFraction = 0.4; // in-band (0.08..0.5)
        in.summaryPanelHeightFraction = 0.6; // in-band (0.06..0.75)
        in.summaryPanelWrapNewlines = true; // non-default (default false = the literal-\n look)
        in.summaryPanelTruncate = false; // non-default (default true = truncate long messages)
        in.tabColorPickerCustomOpen = false; // non-default (default true = the tab color picker opens with Custom expanded)
        in.tabColorPickerAdvancedOpen = false; // non-default (default true = ... and its More/Less "advanced" inputs expanded)
        in.transcriptOverlayLevel = L"compact"; // non-default (default "default") — the transcript overlay's last-picked level tab
        in.transcriptOverlayWrapLines = false; // non-default (default true = long lines wrap) — the transcript overlay's line-wrap toggle
        in.transcriptOverlayShowChain = false; // non-default (default true = every session of the chain shows) — the transcript overlay's chain toggle (TRANSCRIPT_OVERLAY.md §3p)
        in.transcriptOverlayFullScreen = true; // non-default (default false = the 94% x 84% card) — the transcript overlay's full-screen toggle (TRANSCRIPT_OVERLAY.md §3n)
        in.transcriptOverlayDiffShowTemp = false; // non-default (default true = every file shows) — the Diff tab's temp button (TRANSCRIPT_OVERLAY.md §3l "Temp files")
        in.transcriptOverlayDiffSyncOutline = false; // non-default (default true = the outline follows the page) — the Diff tab's sync button (§3l "Scroll sync")
        in.transcriptOverlayDiffOutlineWidth = 312.0; // non-default (default 0 = the 240 DIP default) — the Diff outline's dragged width
        // Non-default (default "rider-dark") — the code highlighting theme (TRANSCRIPT_OVERLAY.md §3o); an id no build knows,
        // so the round trip also proves an unknown theme is kept verbatim (a newer build's theme survives an older build's save).
        in.transcriptOverlayCodeTheme = L"future-theme";
        // Non-default (default: every list empty = every box clear) — the transcript overlay's box tabs (TRANSCRIPT_OVERLAY.md §3j),
        // each its own list; "futureBox" stands for a newer build's box this one does not know, which must survive verbatim.
        in.transcriptOverlayCustomBoxes = { L"ops", L"narration" };
        in.transcriptOverlayUserOnlyBoxes = { L"answers", L"futureBox" };
        in.transcriptOverlayAssistantOnlyBoxes = { L"stats" };
        in.launcherKind = L"profile:{574e775e-4f2a-5b96-ac1e-a2962a402336}"; // non-default (default "claude") — the launcher card's remembered kind (a shell)
        in.sessionsAiThinkingLevel = L"xhigh"; // non-default (default "low") — the Sessions AI search's strip toggle
        in.sessionsAiParkMinutes = 45; // non-default (default 120) — the AI search's park delay (the cog's SESSIONS tab, "AI SEARCH")
        in.showTabCloseButton = false; // non-default (default true = show the X / theme-driven)
        in.closeTabOnMiddleClick = false; // non-default (default true = middle-click closes a tab)
        in.showTabIcon = true; // non-default (default false = tab icons HIDDEN)
        in.autoHideTabRow = true; // non-default (default false = the row always shown) - TAB_STRIP.md "Auto-hiding the tab row"
        in.tabArrowsNeighbor = true; // non-default (default false = along the tab trail) - TAB_TRAIL.md, what a click on the arrows does
        // Tab sizing (the cog's TAB SIZE section): every field non-default AND in-band, so a lossy
        // (de)serializer or an over-eager clamp would show up as a mismatch below.
        in.tabWidthMode = TabStripWidthMode::TitleLength; // non-default (default Terminal = follow Terminal's own tabWidthMode)
        in.tabMinWidth = 90; // non-default (default 130)
        in.tabMaxWidth = 400; // non-default (default 240)
        in.tabTitleFontSize = 15; // non-default (default 12)
        in.tabTitleFontWeight = TabTitleFontWeight::SemiBold; // non-default (default Normal)
        in.tabMinHeight = 44; // non-default (default 32)
        in.waitingForYouTimeoutMinutes = 0; // 0 = never decay — MUST round-trip as 0, not fall back to the default
        in.serverCacheMinutes = 17; // non-default (default 5) — the ⚡ "still cached" window
        in.treeSort = ExplorerSort::ByPid; // non-default (default MostRecent) — Explorer Tree sort
        in.boardSort = ExplorerSort::Newest; // non-default (default MostRecent) — Triage Board sort
        in.autoTestingShowsSummary = false; // non-default (default true = Summary) — Manager Auto-Testing pane tab
        // System notifications (the cog's "Notifications" tab): every switch defaults ON, so store OFF.
        in.notificationsEnabled = false;
        in.notifyOnWaiting = false;
        in.notifyOnNeedsApproval = false;
        in.notifyOnIdle = false;
        in.notifyOnDone = false;
        in.notifyOnError = false;
        in.notifySuppressFocused = false;
        in.notifySound = false;
        in.taskbarUnreadBadge = false; // the taskbar-button unread count (NOTIFICATIONS.md section 8)
        in.taskbarUnreadThumbnailFrame = false; // the per-window taskbar preview frame (NOTIFICATIONS.md section 9)
        in.hiddenSessionIds = { L"11111111-1111-1111-1111-111111111111", L"22222222-2222-2222-2222-222222222222" };
        // Side panel (window chrome) new-window defaults — all four non-default.
        in.sidePanelOnLeft = false; // non-default (default true = dock LEFT) — an explicit RIGHT must survive
        in.sidePanelWidthFraction = 0.35; // in-band (0.10..0.50); default 0.22
        in.sidePanelSplitFraction = 0.7; // in-band (0.15..0.85); default 0.5
        in.sidePanelCollapsed = true; // non-default (default false = expanded)
        in.sidePanelSummaryHidden = true; // non-default (default false = the summary area shown) — the "Sum" toggle OFF
        in.sidePanelAiMode = true; // non-default (default false = the session cards) — the filter box's "AI" toggle ON (SIDE_PANEL.md §2h)
        in.sidePanelHistory = true; // non-default (default false = the open cards alone) — the header's "Sess" toggle ON (SIDE_PANEL.md §2r)
        in.sidePanelHistoryScopes = kSidePanelHistoryScopePrompts | kSidePanelHistoryScopeFuzzy; // non-default (default 0 = names only)
        in.sidePanelHistoryOnly = true; // non-default (default false) — the Closed button's third view, "only closed" (SIDE_PANEL.md §2w)
        in.sidePanelSearchHidden = true; // non-default (default false = the filter box shown) — the Search button (SIDE_PANEL.md §2w)
        in.sidePanelHiddenButtons = L"sum FutureButton closed"; // non-default (default "" = every button) — a newer build's word and the words' order must come back as they stand
        // The side panel's "Scroll to the selected tab" (SIDE_PANEL.md §2x; a GLOBAL preference, not a new-window default):
        // an explicit OFF must survive the round-trip (the default is ON).
        in.sidePanelTabCardInView = false;
        const auto out = DeserializeAppSettings(SerializeAppSettings(in));
        CHECK(out.skipPermissions == false, "settings skipPermissions round-trip");
        CHECK(out.shimSkipPermissions == false, "settings shimSkipPermissions round-trip");
        CHECK(out.env == L"FOO=bar;BAZ=qux", "settings env round-trip");
        CHECK(out.model == L"opus", "settings model round-trip");
        CHECK(out.launchModels == L"Opus 4.6 | claude-opus-4-6\nMine | my-model", "settings launchModels round-trip (verbatim)");
        CHECK(out.includeCoAuthoredBy == false, "settings includeCoAuthoredBy round-trip");
        CHECK(out.defaultAutorunnerMode == AutorunnerMode::Full, "settings defaultAutorunnerMode round-trip");
        CHECK(out.maxAutoSends == 7u, "settings maxAutoSends round-trip");
        CHECK(out.stopOnError == false, "settings stopOnError round-trip");
        CHECK(out.pauseOnHumanInput == false, "settings pauseOnHumanInput round-trip");
        CHECK(out.preserveDraftOnSend == false, "settings preserveDraftOnSend round-trip (draft swap OFF)");
        CHECK(out.draftSwapUseCtrlS == false, "settings draftSwapUseCtrlS round-trip (Ctrl+S stash rung OFF)");
        CHECK(out.restoreDraftOnResume == false, "settings restoreDraftOnResume round-trip (restore re-fill OFF)");
        CHECK(out.carryDraftOnFork == false, "settings carryDraftOnFork round-trip (fork carry OFF)");
        CHECK(DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}").carryDraftOnFork == true, "settings carryDraftOnFork: an absent key (a pre-§11 settings.json) reads ON");
        CHECK(out.resumeApiErrorTurns == false, "settings resumeApiErrorTurns round-trip (the API-error rewind OFF)");
        CHECK(DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}").resumeApiErrorTurns == true, "settings resumeApiErrorTurns: an absent key (every settings.json before the rewind) reads ON");
        CHECK(out.autoRestartOnConnectionLost == false, "settings autoRestartOnConnectionLost round-trip (the automatic restart after a lost connection OFF)");
        CHECK(DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}").autoRestartOnConnectionLost == true, "settings autoRestartOnConnectionLost: an absent key (every settings.json before the automatic restart) reads ON");
        CHECK(out.confirmBeforeKill == false, "settings confirmBeforeKill round-trip");
        CHECK(out.reapOrphanedSessions == false, "settings reapOrphanedSessions round-trip (orphan reaper OFF)");
        CHECK(out.uiStallAutoRestart == false, "settings uiStallAutoRestart round-trip (restart tier OFF)");
        // PERSISTENCE.md §18: the remembered choice round-trips as its word, and an absent key (every settings.json from
        // before the setting) reads Ask, so an upgrade keeps asking exactly as before.
        CHECK(out.reopenWindowsAtStart == ReopenWindowsAtStart::OneWindow, "settings reopenWindowsAtStart round-trip (start with a single window)");
        CHECK(SerializeAppSettings(in).find(L"\"reopenWindowsAtStart\":\"oneWindow\"") != std::wstring::npos,
              "settings reopenWindowsAtStart is stored as its word inside the settings object");
        CHECK(DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}").reopenWindowsAtStart == ReopenWindowsAtStart::Ask,
              "settings reopenWindowsAtStart: an absent key reads Ask (the question, as before the setting)");
        CHECK(out.softwareRendering == true, "settings softwareRendering round-trip (CPU rendering ON)");
        CHECK(DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}").softwareRendering == false,
              "settings softwareRendering: an absent key (every pre-RENDERING.md settings.json) reads OFF = the GPU");
        // RENDERING.md §4c ("Hidden tabs"): both switches + the seconds round-trip, a stored 0 survives
        // (it means "release at once", not "unset"), absent keys read the new defaults (ON, ON, 60 — an
        // existing install gets the savings without visiting the cog), and a hand-edited huge value
        // pins to the one-day ceiling.
        CHECK(out.pauseHiddenTerminals == false, "settings pauseHiddenTerminals round-trip (OFF)");
        CHECK(out.releaseHiddenTerminalDevices == false, "settings releaseHiddenTerminalDevices round-trip (OFF)");
        CHECK(out.releaseHiddenTerminalDevicesAfterSeconds == 0, "settings releaseHiddenTerminalDevicesAfterSeconds round-trip keeps a stored 0 (release at once)");
        {
            const auto absent = DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}");
            CHECK(absent.pauseHiddenTerminals == true && absent.releaseHiddenTerminalDevices == true && absent.releaseHiddenTerminalDevicesAfterSeconds == 60,
                  "settings hidden-terminal keys: absent keys read ON / ON / 60 s");
            const auto huge = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"releaseHiddenTerminalDevicesAfterSeconds\":9999999}}");
            CHECK(huge.releaseHiddenTerminalDevicesAfterSeconds == 86400, "settings releaseHiddenTerminalDevicesAfterSeconds clamps to one day on load");
        }
        // The ONE combiner the engine-init publish, the cog Save and the broadcast all use.
        {
            AppSettings s{};
            CHECK(HiddenTerminalReleaseDelayMs(s) == 60000u, "HiddenTerminalReleaseDelayMs: defaults = 60 s");
            s.releaseHiddenTerminalDevicesAfterSeconds = 0;
            CHECK(HiddenTerminalReleaseDelayMs(s) == 0u, "HiddenTerminalReleaseDelayMs: 0 s = release at once");
            s.releaseHiddenTerminalDevicesAfterSeconds = 4000000000u;
            CHECK(HiddenTerminalReleaseDelayMs(s) == 86400000u, "HiddenTerminalReleaseDelayMs: an out-of-band value pins to one day (never reads as INFINITE)");
            s.releaseHiddenTerminalDevices = false;
            CHECK(HiddenTerminalReleaseDelayMs(s) == 0xFFFFFFFFu, "HiddenTerminalReleaseDelayMs: release switch OFF = never");
            s.releaseHiddenTerminalDevices = true;
            s.pauseHiddenTerminals = false;
            CHECK(HiddenTerminalReleaseDelayMs(s) == 0xFFFFFFFFu, "HiddenTerminalReleaseDelayMs: pause OFF = never (a terminal that keeps drawing keeps its device)");
        }
        CHECK(out.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOrEnter, "settings tabRenameCommitMode round-trip");
        CHECK(out.favoriteIcon == FavoriteIcon::Star, "settings favoriteIcon round-trip");
        CHECK(out.sidePanelCardLeather == SidePanelCardLeather::Charcoal, "settings sidePanelCardLeather round-trip (whole struct)");
        CHECK(out.tabColorMode == TabColorMode::Individual, "settings tabColorMode round-trip");
        CHECK(out.inferGitRoot == false, "settings inferGitRoot round-trip (stored OFF)");
        CHECK(out.flashRingColor == L"#8000FF00", "settings flashRingColor round-trip");
        CHECK(out.pendingDotsLightColor == L"#FF112233", "settings pendingDotsLightColor round-trip");
        CHECK(out.pendingDotsDarkColor == L"#FF445566", "settings pendingDotsDarkColor round-trip");
        CHECK(out.defaultLaunchDir == L"K:/work", "settings defaultLaunchDir round-trip");
        CHECK(out.archiveSplitFraction > 0.329 && out.archiveSplitFraction < 0.331, "settings archiveSplitFraction round-trip");
        CHECK(out.summaryPanelWidthFraction > 0.399 && out.summaryPanelWidthFraction < 0.401, "settings summaryPanelWidthFraction round-trip");
        CHECK(out.summaryPanelHeightFraction > 0.599 && out.summaryPanelHeightFraction < 0.601, "settings summaryPanelHeightFraction round-trip");
        CHECK(out.summaryPanelWrapNewlines == true, "settings summaryPanelWrapNewlines round-trip");
        CHECK(out.summaryPanelTruncate == false, "settings summaryPanelTruncate round-trip");
        CHECK(out.tabColorPickerCustomOpen == false, "settings tabColorPickerCustomOpen round-trip");
        CHECK(out.tabColorPickerAdvancedOpen == false, "settings tabColorPickerAdvancedOpen round-trip");
        CHECK(out.transcriptOverlayLevel == L"compact", "settings transcriptOverlayLevel round-trip (the remembered level name)");
        CHECK(out.transcriptOverlayWrapLines == false, "settings transcriptOverlayWrapLines round-trip (the transcript overlay's line-wrap toggle)");
        CHECK(out.transcriptOverlayShowChain == false, "settings transcriptOverlayShowChain round-trip (the transcript overlay's chain toggle)");
        CHECK(out.transcriptOverlayFullScreen == true, "settings transcriptOverlayFullScreen round-trip (the transcript overlay's full-screen toggle)");
        CHECK(out.transcriptOverlayDiffShowTemp == false, "settings transcriptOverlayDiffShowTemp round-trip (the Diff tab's temp button)");
        CHECK(out.transcriptOverlayDiffSyncOutline == false, "settings transcriptOverlayDiffSyncOutline round-trip (the Diff tab's sync button)");
        CHECK(out.transcriptOverlayDiffOutlineWidth == 312.0, "settings transcriptOverlayDiffOutlineWidth round-trip (the Diff outline's dragged width)");
        CHECK(out.transcriptOverlayCodeTheme == L"future-theme", "settings transcriptOverlayCodeTheme round-trip, an unknown id kept verbatim (the code highlighting theme)");
        // Named first: a braced list's commas would split CHECK's macro arguments (braces do not shield commas from the preprocessor).
        const std::vector<std::wstring> wantCustomBoxes{ L"ops", L"narration" };
        const std::vector<std::wstring> wantUserOnlyBoxes{ L"answers", L"futureBox" };
        const std::vector<std::wstring> wantAssistantOnlyBoxes{ L"stats" };
        CHECK(out.transcriptOverlayCustomBoxes == wantCustomBoxes && out.transcriptOverlayUserOnlyBoxes == wantUserOnlyBoxes &&
                  out.transcriptOverlayAssistantOnlyBoxes == wantAssistantOnlyBoxes,
              "settings transcriptOverlay<Tab>Boxes round-trip (each box tab's ticks, in order, an unknown name kept verbatim)");
        CHECK(out.launcherKind == L"profile:{574e775e-4f2a-5b96-ac1e-a2962a402336}", "settings launcherKind round-trip (the launcher card's remembered kind, kept verbatim)");
        CHECK(out.sessionsAiThinkingLevel == L"xhigh", "settings sessionsAiThinkingLevel round-trip (the AI search's thinking level word)");
        CHECK(out.sessionsAiParkMinutes == 45, "settings sessionsAiParkMinutes round-trip (the AI search's park delay)");
        CHECK(out.showTabCloseButton == false, "settings showTabCloseButton round-trip");
        CHECK(out.closeTabOnMiddleClick == false, "settings closeTabOnMiddleClick round-trip");
        CHECK(out.showTabIcon == true, "settings showTabIcon round-trip");
        CHECK(out.autoHideTabRow == true, "settings autoHideTabRow round-trip (the strip menu item / cog switch ON, kept)");
        CHECK(out.tabArrowsNeighbor == true, "settings tabArrowsNeighbor round-trip (a click on the arrows goes to the tab beside, kept)");
        CHECK(out.tabWidthMode == TabStripWidthMode::TitleLength, "settings tabWidthMode round-trip (fit to title)");
        CHECK(out.tabMinWidth == 90u && out.tabMaxWidth == 400u, "settings tabMinWidth / tabMaxWidth round-trip");
        CHECK(out.tabTitleFontSize == 15u, "settings tabTitleFontSize round-trip");
        CHECK(out.tabTitleFontWeight == TabTitleFontWeight::SemiBold, "settings tabTitleFontWeight round-trip");
        CHECK(out.tabMinHeight == 44u, "settings tabMinHeight round-trip");
        CHECK(out.waitingForYouTimeoutMinutes == 0u, "settings waitingForYouTimeoutMinutes stored 0 (= never) round-trips as 0");
        CHECK(out.serverCacheMinutes == 17u, "settings serverCacheMinutes round-trip");
        CHECK(out.treeSort == ExplorerSort::ByPid, "settings treeSort round-trip");
        CHECK(out.boardSort == ExplorerSort::Newest, "settings boardSort round-trip");
        CHECK(out.autoTestingShowsSummary == false, "settings autoTestingShowsSummary round-trip");
        CHECK(out.notificationsEnabled == false, "settings notificationsEnabled round-trip (stored OFF)");
        CHECK(out.notifyOnWaiting == false && out.notifyOnNeedsApproval == false && out.notifyOnIdle == false &&
                  out.notifyOnDone == false && out.notifyOnError == false,
              "settings notifyOn* target-state switches round-trip (all stored OFF)");
        CHECK(out.notifySuppressFocused == false, "settings notifySuppressFocused round-trip (stored OFF)");
        CHECK(out.notifySound == false, "settings notifySound round-trip (stored OFF)");
        CHECK(out.taskbarUnreadBadge == false, "settings taskbarUnreadBadge round-trip (stored OFF)");
        CHECK(out.taskbarUnreadThumbnailFrame == false, "settings taskbarUnreadThumbnailFrame round-trip (stored OFF)");
        CHECK(out.hiddenSessionIds.size() == 2 &&
                  out.hiddenSessionIds[0] == L"11111111-1111-1111-1111-111111111111" &&
                  out.hiddenSessionIds[1] == L"22222222-2222-2222-2222-222222222222",
              "settings hiddenSessionIds round-trip (order preserved)");
        CHECK(out.sidePanelOnLeft == false, "settings sidePanelOnLeft round-trip (an explicit dock RIGHT stored + honored)");
        CHECK(out.sidePanelWidthFraction > 0.349 && out.sidePanelWidthFraction < 0.351, "settings sidePanelWidthFraction round-trip");
        CHECK(out.sidePanelSplitFraction > 0.699 && out.sidePanelSplitFraction < 0.701, "settings sidePanelSplitFraction round-trip");
        CHECK(out.sidePanelCollapsed == true, "settings sidePanelCollapsed round-trip (collapsed stored)");
        CHECK(out.sidePanelSummaryHidden == true, "settings sidePanelSummaryHidden round-trip (the Sum toggle OFF stored)");
        CHECK(out.sidePanelAiMode == true, "settings sidePanelAiMode round-trip (the AI toggle ON stored as the new-window default)");
        CHECK(out.sidePanelHistory == true, "settings sidePanelHistory round-trip (the Sess toggle ON stored as the new-window default)");
        CHECK(out.sidePanelHistoryScopes == (kSidePanelHistoryScopePrompts | kSidePanelHistoryScopeFuzzy), "settings sidePanelHistoryScopes round-trip (through their tokens)");
        CHECK(out.sidePanelHistoryOnly == true && out.sidePanelSearchHidden == true, "settings sidePanelHistoryOnly / sidePanelSearchHidden round-trip (the third view and the hidden filter box stored as the new-window defaults)");
        CHECK(out.sidePanelHiddenButtons == L"sum FutureButton closed", "settings sidePanelHiddenButtons round-trip as they stand (a word this build does not know, and the order, kept)");
        CHECK(out.sidePanelTabCardInView == false, "settings sidePanelTabCardInView round-trip (the scroll-to-tab item's explicit OFF stored + honored)");
    }

    // Agentmaster (launch-model picker): launchModels gates its default on key PRESENCE — an
    // ABSENT key (a pre-picker settings.json) seeds the shipped kDefaultLaunchModels, while a
    // PRESENT empty string is a deliberate "no models" (the user cleared the cog box) and stays "".
    // (The on-disk shape is the {"version":1,"settings":{…}} wrapper SerializeAppSettings writes.)
    {
        const auto absent = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"model\":\"opus\"}}");
        CHECK(absent.model == L"opus" && absent.launchModels == std::wstring{ kDefaultLaunchModels }, "settings launchModels ABSENT key -> the shipped defaults");
        const auto cleared = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"launchModels\":\"\"}}");
        CHECK(cleared.launchModels.empty(), "settings launchModels PRESENT-but-empty stays empty (deliberate 'just Default')");
        // ...and a PRESENT value that is still a RETIRED shipped default (the pinned
        // "Opus 4.8 | claude-opus-4-8" era) upgrades to the current one — otherwise presence-gating
        // alone would pin every existing install to the stale versioned ids forever.
        const auto stale = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"launchModels\":\"Fable 5 | claude-fable-5\\nOpus 4.8 | claude-opus-4-8\\nSonnet 5 | claude-sonnet-5\"}}");
        CHECK(stale.launchModels == std::wstring{ kDefaultLaunchModels }, "settings launchModels: a pristine RETIRED default upgrades to the current aliases");
        // A list the user actually edited is theirs — read back VERBATIM, never upgraded.
        const auto mine = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"launchModels\":\"Opus 4.8 | claude-opus-4-8\"}}");
        CHECK(mine.launchModels == L"Opus 4.8 | claude-opus-4-8", "settings launchModels: a USER-edited list (even pinned ids) is kept verbatim");
    }

    // Agentmaster (QUESTION TOOLS — HOOKS.md "Question tools"): questionTools gates its default on key PRESENCE, the
    // launchModels idiom. An ABSENT key (every settings.json from before the feature) loads the shipped default, so the
    // ask-user-html-question mod's tool reads Needs approval on existing installs too; a PRESENT empty string is the user's
    // "nothing beyond AskUserQuestion" and must stay empty; a present non-string (a hand edit) keeps the default; and the
    // box's text round-trips VERBATIM (notes, blank lines and the XAML box's CR newlines included).
    {
        const auto absent = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"model\":\"opus\"}}");
        CHECK(absent.questionTools == std::wstring{ kDefaultQuestionTools }, "settings questionTools ABSENT key -> the shipped default (the AskUserHtmlQuestion tool)");
        const auto cleared = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"questionTools\":\"\"}}");
        CHECK(cleared.questionTools.empty(), "settings questionTools PRESENT-but-empty stays empty (the user's AskUserQuestion-only)");
        const auto odd = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"questionTools\":7}}");
        CHECK(odd.questionTools == std::wstring{ kDefaultQuestionTools }, "settings questionTools of another type -> the shipped default stays");
        AppSettings in;
        in.questionTools = L"# mine\rmcp__srv__*\r\rmcp__a__ask";
        const auto out = DeserializeAppSettings(SerializeAppSettings(in));
        CHECK(out.questionTools == in.questionTools, "settings questionTools round-trips verbatim (notes, blank lines, CR newlines)");
        AppSettings none;
        none.questionTools.clear();
        CHECK(DeserializeAppSettings(SerializeAppSettings(none)).questionTools.empty(), "settings questionTools: a cleared box is WRITTEN (empty) and never re-seeded");
        CHECK(DeserializeAppSettings(L"").questionTools == std::wstring{ kDefaultQuestionTools }, "settings questionTools defaults on an empty / missing file");
    }

    // Agentmaster (SIDE PANEL): the dock side defaults to LEFT on BOTH load paths — the struct default
    // (a missing/corrupt file; the empty/garbage block below) AND AppSettingsFromJson's absent-key
    // fallback (a VALID settings.json written before the key existed), which only this block reaches.
    // The two must agree, else a pre-panel file would dock one way and a missing file the other. A
    // PRESENT false is an explicit RIGHT and is honored as-is, never "upgraded" to the new default.
    {
        const auto prePanel = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"model\":\"opus\"}}");
        CHECK(prePanel.model == L"opus" && prePanel.sidePanelOnLeft == true, "settings sidePanelOnLeft ABSENT key (a pre-side-panel settings.json) -> dock LEFT (the default)");
        const auto right = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelOnLeft\":false}}");
        CHECK(right.sidePanelOnLeft == false, "settings sidePanelOnLeft PRESENT false == an explicit dock RIGHT -> kept (never migrated to the LEFT default)");
    }

    // Agentmaster (SIDE_PANEL.md §2x): the side panel's "Scroll to the selected tab" defaults ON on BOTH load paths, like the
    // dock side above: the struct default (a missing/corrupt file, the empty/garbage block below) AND the
    // absent-key fallback (a VALID settings.json from before the key existed, which only this block
    // reaches). If the two disagreed, upgrading would silently turn the feature off for every existing
    // install. A PRESENT false is the user's explicit OFF and must be kept.
    {
        const auto preKey = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"model\":\"opus\",\"sidePanelOnLeft\":false}}");
        CHECK(preKey.model == L"opus" && preKey.sidePanelTabCardInView == true, "settings sidePanelTabCardInView ABSENT key (an older settings.json) -> ON (the default)");
        const auto off = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelTabCardInView\":false}}");
        CHECK(off.sidePanelTabCardInView == false, "settings sidePanelTabCardInView PRESENT false == the user's explicit OFF -> kept");
        const auto on = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelTabCardInView\":true}}");
        CHECK(on.sidePanelTabCardInView == true, "settings sidePanelTabCardInView PRESENT true -> ON");
        // The key it replaced switched a plain scroll to the nearest edge. An OFF stored for that is no answer to this one, and
        // the two never mix: neither reads or decides the other.
        const auto oldOff = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelScrollToSelectedTab\":false}}");
        CHECK(oldOff.sidePanelTabCardInView == true, "settings sidePanelTabCardInView: an OFF stored under the older sidePanelScrollToSelectedTab is not read -> ON");
        const auto both = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelScrollToSelectedTab\":true,\"sidePanelTabCardInView\":false}}");
        CHECK(both.sidePanelTabCardInView == false, "settings sidePanelTabCardInView: its own OFF wins over the older key's ON");
    }

    // Agentmaster (SIDE_PANEL.md §2l "The sections remember"; the user's request of 2026-12-04): the funnel panel's expanded
    // sections are ONE app-wide memory. The default (Active within open) must hold on BOTH load paths - the struct default (a
    // missing file) and the absent-key fallback (a settings.json from before the setting) - while a PRESENT "" is the user's
    // "every section folded" and must win; the stored form is the tokens, never the mask's number.
    {
        const uint32_t active = SidePanelFacetBit(SidePanelFacet::Active);
        const uint32_t state = SidePanelFacetBit(SidePanelFacet::State);
        const uint32_t tag = SidePanelFacetBit(SidePanelFacet::Tag);
        CHECK(AppSettings{}.sidePanelFilterSections == active, "settings sidePanelFilterSections struct default: Active within open, By State and By Tag folded");
        const auto preSetting = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"model\":\"opus\"}}");
        CHECK(preSetting.model == L"opus" && preSetting.sidePanelFilterSections == active,
              "settings sidePanelFilterSections ABSENT key (a settings.json from before the setting) -> Active within open (the default)");
        const auto folded = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelFilterSections\":\"\"}}");
        CHECK(folded.sidePanelFilterSections == 0u, "settings sidePanelFilterSections PRESENT \"\" == every section folded -> kept (not the default)");
        const auto odd = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelFilterSections\":\"Tag, telepathy;STATE\"}}");
        CHECK(odd.sidePanelFilterSections == (state | tag), "settings sidePanelFilterSections tokens read without case and with any separator; an unknown token is skipped");
        const auto damaged = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelFilterSections\":7}}");
        CHECK(damaged.sidePanelFilterSections == active, "settings sidePanelFilterSections that is no string reads as absent -> the default (never 'everything folded')");
        AppSettings in;
        in.sidePanelFilterSections = state | active; // two non-adjacent sections, so a dropped or shifted bit fails
        const std::wstring text = SerializeAppSettings(in);
        CHECK(text.find(L"\"sidePanelFilterSections\":\"state active\"") != std::wstring::npos, "settings sidePanelFilterSections is stored as its tokens, in the panel's order");
        CHECK(DeserializeAppSettings(text).sidePanelFilterSections == (state | active), "settings sidePanelFilterSections round-trips through its tokens");
        AppSettings none;
        none.sidePanelFilterSections = 0;
        const auto noneBack = DeserializeAppSettings(SerializeAppSettings(none));
        CHECK(noneBack.sidePanelFilterSections == 0u, "settings sidePanelFilterSections 0 (every section folded) round-trips as 0, not as the default");
        AppSettings stray;
        stray.sidePanelFilterSections = SidePanelFacetBit(SidePanelFacet::Draft) | tag; // a bit that is no section is never stored
        CHECK(DeserializeAppSettings(SerializeAppSettings(stray)).sidePanelFilterSections == tag, "settings sidePanelFilterSections stores section bits only");
        // By Queue's section (SIDE_PANEL.md §2l "By Queue"), whose facet bit stands far from the other sections'.
        AppSettings queue;
        queue.sidePanelFilterSections = SidePanelFacetBit(SidePanelFacet::Queued) | tag;
        const std::wstring queueText = SerializeAppSettings(queue);
        CHECK(queueText.find(L"\"sidePanelFilterSections\":\"queue tag\"") != std::wstring::npos && DeserializeAppSettings(queueText).sidePanelFilterSections == queue.sidePanelFilterSections,
              "settings sidePanelFilterSections: By Queue is stored as 'queue', in the panel's order, and comes back");
    }

    // Agentmaster (TAB_STRIP.md "Auto-hiding the tab row"): the setting is OFF on both load paths - the struct default (a
    // missing file, the empty block below) AND the absent-key fallback (a VALID settings.json from before the setting
    // existed). If they disagreed, an upgrade would hide every existing user's tab row. A PRESENT true is the user's ON.
    {
        const auto preSetting = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"model\":\"opus\",\"showTabIcon\":true}}");
        CHECK(preSetting.model == L"opus" && preSetting.autoHideTabRow == false, "settings autoHideTabRow ABSENT key (a pre-setting settings.json) -> OFF (the row always shown)");
        const auto on = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"autoHideTabRow\":true}}");
        CHECK(on.autoHideTabRow == true, "settings autoHideTabRow PRESENT true == the user's ON -> kept");
        const auto off = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"autoHideTabRow\":false}}");
        CHECK(off.autoHideTabRow == false, "settings autoHideTabRow PRESENT false -> OFF");
        const auto wrongType = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"autoHideTabRow\":\"yes\"}}");
        CHECK(wrongType.autoHideTabRow == false, "settings autoHideTabRow of the wrong type (a hand edit) -> OFF, never a guess");
    }

    // Agentmaster (SIDE_PANEL.md §2w, TAB_TRAIL.md "What a click on ‹ › does"): a settings.json from before the four keys, and one
    // that holds them damaged, both read as the behavior before them — every button on the line, the filter box shown, open and
    // closed sessions, the arrows along the trail. Damage must never take a button away.
    {
        const auto preSetting = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"model\":\"opus\",\"sidePanelHistory\":true}}");
        CHECK(preSetting.model == L"opus" && preSetting.sidePanelHistory == true && preSetting.sidePanelHistoryOnly == false,
              "settings sidePanelHistoryOnly ABSENT key -> false: a Closed toggle left on lists open and closed sessions, as it did");
        CHECK(preSetting.sidePanelSearchHidden == false && preSetting.sidePanelHiddenButtons.empty() && preSetting.tabArrowsNeighbor == false,
              "settings sidePanelSearchHidden / sidePanelHiddenButtons / tabArrowsNeighbor ABSENT keys -> the box shown, every button on the line, the arrows along the trail");
        const auto damaged = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelHistoryOnly\":\"yes\",\"sidePanelSearchHidden\":1,\"sidePanelHiddenButtons\":63,\"tabArrowsNeighbor\":\"left\"}}");
        CHECK(damaged.sidePanelHistoryOnly == false && damaged.sidePanelSearchHidden == false && damaged.sidePanelHiddenButtons.empty() && damaged.tabArrowsNeighbor == false,
              "settings: the four keys of the wrong type (a hand edit) read as absent, never a guess");
        const auto chosen = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sidePanelHiddenButtons\":\"trail new\",\"tabArrowsNeighbor\":true,\"sidePanelSearchHidden\":true}}");
        CHECK(chosen.sidePanelHiddenButtons == L"trail new" && chosen.tabArrowsNeighbor == true && chosen.sidePanelSearchHidden == true, "settings: PRESENT values == the user's choices -> kept");
    }

    // Empty / garbage -> all defaults (a missing settings.json must change nothing).
    {
        const auto out = DeserializeAppSettings(L"");
        CHECK(out.skipPermissions == true && out.includeCoAuthoredBy == true, "settings defaults on empty");
        CHECK(out.launchModels == std::wstring{ kDefaultLaunchModels }, "settings launchModels defaults (Fable / Opus / Sonnet aliases) on empty");
        CHECK(out.defaultAutorunnerMode == AutorunnerMode::Full && out.maxAutoSends == 100u, "settings autorunner default Full on empty");
        CHECK(out.archiveSplitFraction > 0.499 && out.archiveSplitFraction < 0.501, "settings archiveSplitFraction default 0.5 on empty");
        CHECK(out.summaryPanelWidthFraction == 0.0 && out.summaryPanelHeightFraction == 0.0, "settings summaryPanel size fractions default 0 (auto) on empty");
        CHECK(out.summaryPanelWrapNewlines == false, "settings summaryPanelWrapNewlines default false (literal-\\n look) on empty");
        CHECK(out.summaryPanelTruncate == true, "settings summaryPanelTruncate default true (truncate) on empty");
        CHECK(out.tabColorPickerCustomOpen == true && out.tabColorPickerAdvancedOpen == true, "settings tab color picker opens with Custom + advanced expanded by default on empty");
        CHECK(out.transcriptOverlayLevel == L"default", "settings transcriptOverlayLevel default \"default\" (the overlay opens at Default) on empty");
        CHECK(out.transcriptOverlayWrapLines == true, "settings transcriptOverlayWrapLines default true (long lines wrap) on empty");
        CHECK(out.transcriptOverlayShowChain == true, "settings transcriptOverlayShowChain default true (every session of the chain shows: \"checked by default\") on empty");
        CHECK(out.transcriptOverlayFullScreen == false, "settings transcriptOverlayFullScreen default false (the 94% x 84% card) on empty");
        CHECK(out.transcriptOverlayDiffShowTemp == true, "settings transcriptOverlayDiffShowTemp default true (every file shows) on empty");
        CHECK(out.transcriptOverlayDiffSyncOutline == true, "settings transcriptOverlayDiffSyncOutline default true (the outline follows the page) on empty");
        CHECK(out.transcriptOverlayDiffOutlineWidth == 0.0, "settings transcriptOverlayDiffOutlineWidth default 0 (the default width) on empty");
        CHECK(out.transcriptOverlayCodeTheme == L"rider-dark", "settings transcriptOverlayCodeTheme default \"rider-dark\" (JetBrains Rider Dark, the user's pick) on empty");
        CHECK(out.transcriptOverlayCustomBoxes.empty() && out.transcriptOverlayUserOnlyBoxes.empty() && out.transcriptOverlayAssistantOnlyBoxes.empty(),
              "settings transcriptOverlay<Tab>Boxes default empty (every box clear: each box tab starts at its side of Minimal) on empty");
        CHECK(out.launcherKind == L"claude", "settings launcherKind default \"claude\" (every launcher opened on Claude before the kind chip) on empty");
        CHECK(out.sessionsAiThinkingLevel == L"low", "settings sessionsAiThinkingLevel default \"low\" (the fastest level that works: off fails every request on Claude Code 2.1.310) on empty");
        CHECK(out.sessionsAiParkMinutes == 120, "settings sessionsAiParkMinutes default 120 (2 hours) on empty");
        CHECK(out.showTabCloseButton == true, "settings showTabCloseButton default true (show X) on empty");
        CHECK(out.closeTabOnMiddleClick == true, "settings closeTabOnMiddleClick default true (middle-click closes) on empty");
        CHECK(out.showTabIcon == false, "settings showTabIcon default false (tab icons HIDDEN) on empty");
        CHECK(out.autoHideTabRow == false, "settings autoHideTabRow default false (the tab row always shown) on empty");
        CHECK(out.tabArrowsNeighbor == false, "settings tabArrowsNeighbor default false (a click on the arrows goes along the trail: \"the default is previous approach\") on empty");
        // Tab sizing: a missing settings.json must leave the strip exactly as it was before the TAB SIZE
        // section existed — Terminal's own width mode, App.xaml's 130 px floor, MUX's 240 px cap, its
        // 12 pt Normal title and its 32 px minimum height.
        CHECK(out.tabWidthMode == TabStripWidthMode::Terminal, "settings tabWidthMode default (follow Terminal's own tabWidthMode) on empty");
        CHECK(out.tabMinWidth == 130u && out.tabMaxWidth == 240u, "settings tab width bounds default 130..240 px on empty");
        CHECK(out.tabTitleFontSize == 12u && out.tabTitleFontWeight == TabTitleFontWeight::Normal, "settings tab title font default 12 / Normal on empty");
        CHECK(out.tabMinHeight == 32u, "settings tabMinHeight default 32 px on empty");
        CHECK(out.waitingForYouTimeoutMinutes == 4320u, "settings waitingForYouTimeoutMinutes default 4320 (3d Waiting-for-you timeout) on empty");
        CHECK(out.serverCacheMinutes == 5u, "settings serverCacheMinutes default 5 (server cache lifetime) on empty");
        CHECK(out.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOrShiftEnter, "settings tabRenameCommitMode default (Shift+Enter) on empty");
        CHECK(out.favoriteIcon == FavoriteIcon::Crown, "settings favoriteIcon default (Crown) on empty");
        CHECK(out.sidePanelCardLeather == SidePanelCardLeather::Cognac, "settings sidePanelCardLeather default (Cognac) on empty");
        CHECK(out.tabColorMode == TabColorMode::WorkingDirectory, "settings tabColorMode default (shared per working dir) on empty");
        CHECK(out.inferGitRoot == true, "settings inferGitRoot default ON (\"Use .git folder to infer\") on empty");
        CHECK(out.flashRingColor == L"#CCFF0000", "settings flashRingColor default (80% red) on empty");
        CHECK(out.pendingDotsLightColor == L"#FFE0A92B", "settings pendingDotsLightColor default (gold, on dark) on empty");
        CHECK(out.pendingDotsDarkColor == L"#FF5A3E00", "settings pendingDotsDarkColor default (amber, on light) on empty");
        // Every sort that offers MOST RECENT starts on it (the owner's pick, 2026-11-27): the tree, and the board with the
        // side panel's card order, which share boardSort. An absent key reads as the same default a fresh AppSettings has.
        CHECK(out.treeSort == ExplorerSort::MostRecent, "settings treeSort default (MostRecent) on empty");
        CHECK(out.boardSort == ExplorerSort::MostRecent, "settings boardSort default (MostRecent) on empty");
        const AppSettings fresh{};
        CHECK(fresh.treeSort == ExplorerSort::MostRecent && fresh.boardSort == ExplorerSort::MostRecent,
              "AppSettings' own sort defaults are MostRecent, the same as an absent key");
        CHECK(out.autoTestingShowsSummary == true, "settings autoTestingShowsSummary default (Summary) on empty");
        // System notifications: a pre-feature settings.json gets the default rule — a toast on
        // Running -> ANYTHING else (master + every target state + skip-focused + sound all ON).
        CHECK(out.notificationsEnabled == true, "settings notificationsEnabled default ON on empty");
        CHECK(out.notifyOnWaiting == true && out.notifyOnNeedsApproval == true && out.notifyOnIdle == true &&
                  out.notifyOnDone == true && out.notifyOnError == true,
              "settings notifyOn* target-state switches default ON on empty (the 'Running to anything else' rule)");
        CHECK(out.notifySuppressFocused == true, "settings notifySuppressFocused default ON on empty");
        CHECK(out.notifySound == true, "settings notifySound default ON on empty");
        CHECK(out.taskbarUnreadBadge == true, "settings taskbarUnreadBadge default ON on empty (a pre-feature settings.json gets the count)");
        CHECK(out.taskbarUnreadThumbnailFrame == true, "settings taskbarUnreadThumbnailFrame default ON on empty (a pre-feature settings.json gets the frame)");
        CHECK(out.hiddenSessionIds.empty(), "settings hiddenSessionIds empty on empty");
        // Side panel defaults: dock LEFT, 22% wide, 50/50 split, expanded — and unlike the
        // summary-panel fractions there is NO 0 "auto" sentinel (these ARE the new-window values).
        CHECK(out.sidePanelOnLeft == true, "settings sidePanelOnLeft default true (dock LEFT) on empty");
        CHECK(out.sidePanelWidthFraction > 0.219 && out.sidePanelWidthFraction < 0.221, "settings sidePanelWidthFraction default 0.22 on empty");
        CHECK(out.sidePanelSplitFraction > 0.499 && out.sidePanelSplitFraction < 0.501, "settings sidePanelSplitFraction default 0.5 on empty");
        CHECK(out.sidePanelCollapsed == false, "settings sidePanelCollapsed default false (expanded) on empty");
        CHECK(out.sidePanelSummaryHidden == false, "settings sidePanelSummaryHidden default false (the summary area shown — the pre-toggle layout) on empty");
        CHECK(out.sidePanelAiMode == false, "settings sidePanelAiMode default false (the session cards — the pre-toggle layout) on empty");
        CHECK(out.sidePanelHistory == false, "settings sidePanelHistory default false (the open cards alone) on empty");
        CHECK(out.sidePanelHistoryScopes == 0u, "settings sidePanelHistoryScopes default 0 (names, folders, branches, ids only) on empty");
        CHECK(out.sidePanelHistoryOnly == false && out.sidePanelSearchHidden == false && out.sidePanelHiddenButtons.empty(),
              "settings sidePanelHistoryOnly / sidePanelSearchHidden / sidePanelHiddenButtons default to open and closed, the box shown, every button on the line on empty");
        CHECK(out.sidePanelTabCardInView == true, "settings sidePanelTabCardInView default true (scroll-to-tab ON) on empty");
        CHECK(out.sidePanelFilterSections == SidePanelFacetBit(SidePanelFacet::Active), "settings sidePanelFilterSections default Active within open on empty");
        const auto out2 = DeserializeAppSettings(L"not json");
        CHECK(out2.skipPermissions == true && out2.confirmBeforeKill == true, "settings defaults on garbage");
        CHECK(out2.uiStallAutoRestart == true, "settings uiStallAutoRestart defaults ON on garbage (the restart tier is a default-armed backstop)");
        CHECK(out2.reapOrphanedSessions == true, "settings reapOrphanedSessions defaults ON on garbage (a dead-console session is unreachable by construction)");
        CHECK(out2.softwareRendering == false, "settings softwareRendering defaults OFF on garbage (an unreadable file must not move the fleet onto the CPU)");
        CHECK(out2.pauseHiddenTerminals == true && out2.releaseHiddenTerminalDevices == true && out2.releaseHiddenTerminalDevicesAfterSeconds == 60,
              "settings hidden-terminal keys default ON / ON / 60 s on garbage");
    }

    // Agentmaster: the legacy "waitingDecayMinutes" key was RENAMED to "waitingForYouTimeoutMinutes"
    // because the Waiting-for-you behavior changed (a 5-minute cache window -> a read-gated unread
    // timeout). A pre-existing settings.json carries the OLD key with a value tuned for the old
    // behavior (often 5); it must be INVALIDATED — ignored, falling back to the new 4320 (3d) default,
    // NOT carried over as a 5-minute unread timeout. The new key, when present, reads normally.
    {
        const auto legacy = DeserializeAppSettings(L"{\"settings\":{\"waitingDecayMinutes\":5}}");
        CHECK(legacy.waitingForYouTimeoutMinutes == 4320u, "settings legacy waitingDecayMinutes key is IGNORED -> 4320 (3d) default (rename invalidates the stale value)");
        const auto fresh = DeserializeAppSettings(L"{\"settings\":{\"waitingForYouTimeoutMinutes\":120}}");
        CHECK(fresh.waitingForYouTimeoutMinutes == 120u, "settings new waitingForYouTimeoutMinutes key is read");
    }

    // Agentmaster (SESSIONS.md §9.6, SIDE_PANEL.md §2h): the AI search's PARK delay. One clamp for every reader: 0 — an
    // absent key, a blank or garbage cog box, a hand-edited 0 — is the 120-minute default (a park of 0 would end the process
    // after every answer and lose the model's context between two follow-ups), and nothing parks later than a day.
    {
        CHECK(ClampSessionsAiParkMinutes(0) == 120 && ClampSessionsAiParkMinutes(1) == 1 && ClampSessionsAiParkMinutes(1440) == 1440 &&
                  ClampSessionsAiParkMinutes(1441) == 1440 && ClampSessionsAiParkMinutes(4000000000u) == 1440,
              "ClampSessionsAiParkMinutes: 0 -> 120, 1..1440 kept, past a day -> 1440");
        const auto zero = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sessionsAiParkMinutes\":0}}");
        CHECK(zero.sessionsAiParkMinutes == 120, "settings sessionsAiParkMinutes 0 (hand-edited) -> 120 (never a park after every answer)");
        const auto huge = DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"sessionsAiParkMinutes\":100000}}");
        CHECK(huge.sessionsAiParkMinutes == 1440, "settings sessionsAiParkMinutes past a day -> 1440");
        AppSettings unclamped;
        unclamped.sessionsAiParkMinutes = 0; // an in-memory value no reader would accept
        CHECK(DeserializeAppSettings(SerializeAppSettings(unclamped)).sessionsAiParkMinutes == 120, "settings sessionsAiParkMinutes is written clamped (an in-memory 0 saves as the default)");
    }

    // ExplorerSort token parsing for treeSort/boardSort: each token -> its mode; an unknown token falls
    // back to MostRecent, the default of both, as an absent KEY does (above). A stored "newest" or "active" (the
    // earlier defaults, written by every save before 2026-11-27) is a choice and keeps its order.
    {
        const auto a = DeserializeAppSettings(L"{\"settings\":{\"boardSort\":\"alpha\",\"treeSort\":\"active\"}}");
        CHECK(a.boardSort == ExplorerSort::Alpha, "settings boardSort 'alpha' honored");
        CHECK(a.treeSort == ExplorerSort::MostActive, "settings treeSort 'active' honored");
        const auto act = DeserializeAppSettings(L"{\"settings\":{\"boardSort\":\"active\"}}");
        CHECK(act.boardSort == ExplorerSort::MostActive, "settings boardSort 'active' honored");
        // MOST RECENT (the turn-boundary order) rides the "recent" token on BOTH sorts, round-trip + parse.
        AppSettings rec;
        rec.boardSort = ExplorerSort::MostRecent;
        rec.treeSort = ExplorerSort::MostRecent;
        const auto recBack = DeserializeAppSettings(SerializeAppSettings(rec));
        CHECK(recBack.boardSort == ExplorerSort::MostRecent && recBack.treeSort == ExplorerSort::MostRecent, "settings MostRecent round-trips through its 'recent' token for both sorts");
        const auto recTok = DeserializeAppSettings(L"{\"settings\":{\"boardSort\":\"recent\",\"treeSort\":\"recent\"}}");
        CHECK(recTok.boardSort == ExplorerSort::MostRecent && recTok.treeSort == ExplorerSort::MostRecent, "settings 'recent' token -> MostRecent for both sorts");
        const auto bad = DeserializeAppSettings(L"{\"settings\":{\"boardSort\":\"bogus\",\"treeSort\":\"\"}}");
        CHECK(bad.boardSort == ExplorerSort::MostRecent, "settings boardSort unknown token -> MostRecent (the default)");
        CHECK(bad.treeSort == ExplorerSort::MostRecent, "settings treeSort empty token -> MostRecent (the default)");
        const auto earlier = DeserializeAppSettings(L"{\"settings\":{\"boardSort\":\"active\",\"treeSort\":\"newest\"}}");
        CHECK(earlier.boardSort == ExplorerSort::MostActive && earlier.treeSort == ExplorerSort::Newest,
              "settings a stored earlier default ('active' board, 'newest' tree) is kept, never moved to the new default");
        CHECK(ExplorerSortFromString(L"newest") == ExplorerSort::Newest && ExplorerSortFromString(L"Newest") == ExplorerSort::MostRecent,
              "ExplorerSortFromString: 'newest' by name; a word in another case is unknown -> MostRecent");
        for (const auto order : { ExplorerSort::Newest, ExplorerSort::Oldest, ExplorerSort::MostActive, ExplorerSort::MostRecent, ExplorerSort::Alpha, ExplorerSort::ByPid })
        {
            CHECK(ExplorerSortFromString(ToString(order)) == order, "ExplorerSortFromString(ToString(order)) round-trips every order");
        }
    }

    // tabRenameCommitMode: each token parses to its mode; an unknown token falls back to the default.
    {
        const auto none = DeserializeAppSettings(L"{\"settings\":{\"tabRenameCommitMode\":\"clickAway\"}}");
        CHECK(none.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOnly, "settings tabRenameCommitMode 'clickAway' honored");
        const auto ent = DeserializeAppSettings(L"{\"settings\":{\"tabRenameCommitMode\":\"enter\"}}");
        CHECK(ent.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOrEnter, "settings tabRenameCommitMode 'enter' honored");
        const auto se = DeserializeAppSettings(L"{\"settings\":{\"tabRenameCommitMode\":\"shiftEnter\"}}");
        CHECK(se.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOrShiftEnter, "settings tabRenameCommitMode 'shiftEnter' honored");
        const auto bad = DeserializeAppSettings(L"{\"settings\":{\"tabRenameCommitMode\":\"bogus\"}}");
        CHECK(bad.tabRenameCommitMode == TabRenameCommitMode::ClickAwayOrShiftEnter, "settings tabRenameCommitMode unknown -> default (Shift+Enter)");
    }

    // favoriteIcon (FAVORITES.md §5a): each token parses to its glyph; an unknown/absent token falls
    // back to Crown (the prior behavior).
    {
        const auto crown = DeserializeAppSettings(L"{\"settings\":{\"favoriteIcon\":\"crown\"}}");
        CHECK(crown.favoriteIcon == FavoriteIcon::Crown, "settings favoriteIcon 'crown' honored");
        const auto star = DeserializeAppSettings(L"{\"settings\":{\"favoriteIcon\":\"star\"}}");
        CHECK(star.favoriteIcon == FavoriteIcon::Star, "settings favoriteIcon 'star' honored");
        const auto bad = DeserializeAppSettings(L"{\"settings\":{\"favoriteIcon\":\"bogus\"}}");
        CHECK(bad.favoriteIcon == FavoriteIcon::Crown, "settings favoriteIcon unknown -> default (Crown)");
    }

    // sidePanelCardLeather (SIDE_PANEL.md §2q): the collapsed card's leather round-trips as its WORD, never the integer; an
    // absent, empty or unknown word (a file from before the setting, a hand edit, a newer build's leather) draws the
    // default Cognac card.
    {
        AppSettings charcoal{};
        charcoal.sidePanelCardLeather = SidePanelCardLeather::Charcoal;
        const auto text = SerializeAppSettings(charcoal);
        CHECK(text.find(L"\"sidePanelCardLeather\":\"charcoal\"") != std::wstring::npos, "settings sidePanelCardLeather is stored as its word");
        CHECK(DeserializeAppSettings(text).sidePanelCardLeather == SidePanelCardLeather::Charcoal, "settings sidePanelCardLeather round-trip (charcoal)");
        CHECK(SerializeAppSettings(AppSettings{}).find(L"\"sidePanelCardLeather\":\"cognac\"") != std::wstring::npos,
              "settings sidePanelCardLeather: the default is written as 'cognac'");
        CHECK(DeserializeAppSettings(L"{\"settings\":{\"sidePanelCardLeather\":\"cognac\"}}").sidePanelCardLeather == SidePanelCardLeather::Cognac,
              "settings sidePanelCardLeather 'cognac' honored");
        CHECK(DeserializeAppSettings(L"{\"settings\":{}}").sidePanelCardLeather == SidePanelCardLeather::Cognac,
              "settings sidePanelCardLeather: an absent key reads Cognac (the default card)");
        CHECK(DeserializeAppSettings(L"{\"settings\":{\"sidePanelCardLeather\":\"Charcoal\"}}").sidePanelCardLeather == SidePanelCardLeather::Cognac,
              "settings sidePanelCardLeather: the word is case-sensitive (an unknown spelling reads Cognac)");
        CHECK(DeserializeAppSettings(L"{\"settings\":{\"sidePanelCardLeather\":7}}").sidePanelCardLeather == SidePanelCardLeather::Cognac,
              "settings sidePanelCardLeather: a number (never written) reads Cognac");
    }

    // Tab sizing (the cog's TAB SIZE section): each tabWidthMode / tabTitleFontWeight token parses to
    // its value and an unknown one falls back to the default (Terminal / Normal); the numeric fields
    // are band-clamped with 0 meaning "unset" (-> the default, never the band floor); and a crossed
    // width pair RAISES the maximum to the minimum, so MUX's equal-width std::clamp(w, min, max) can
    // never be handed min > max by a hand-edited settings.json.
    {
        const auto eq = DeserializeAppSettings(L"{\"settings\":{\"tabWidthMode\":\"equal\"}}");
        CHECK(eq.tabWidthMode == TabStripWidthMode::Equal, "settings tabWidthMode 'equal' honored");
        const auto tl = DeserializeAppSettings(L"{\"settings\":{\"tabWidthMode\":\"titleLength\"}}");
        CHECK(tl.tabWidthMode == TabStripWidthMode::TitleLength, "settings tabWidthMode 'titleLength' honored");
        const auto cp = DeserializeAppSettings(L"{\"settings\":{\"tabWidthMode\":\"compact\"}}");
        CHECK(cp.tabWidthMode == TabStripWidthMode::Compact, "settings tabWidthMode 'compact' honored");
        const auto term = DeserializeAppSettings(L"{\"settings\":{\"tabWidthMode\":\"terminal\"}}");
        CHECK(term.tabWidthMode == TabStripWidthMode::Terminal, "settings tabWidthMode 'terminal' honored");
        const auto badMode = DeserializeAppSettings(L"{\"settings\":{\"tabWidthMode\":\"bogus\"}}");
        CHECK(badMode.tabWidthMode == TabStripWidthMode::Terminal, "settings tabWidthMode unknown -> default (follow Terminal)");

        const auto bold = DeserializeAppSettings(L"{\"settings\":{\"tabTitleFontWeight\":\"bold\"}}");
        CHECK(bold.tabTitleFontWeight == TabTitleFontWeight::Bold, "settings tabTitleFontWeight 'bold' honored");
        const auto semi = DeserializeAppSettings(L"{\"settings\":{\"tabTitleFontWeight\":\"semiBold\"}}");
        CHECK(semi.tabTitleFontWeight == TabTitleFontWeight::SemiBold, "settings tabTitleFontWeight 'semiBold' honored");
        const auto badWeight = DeserializeAppSettings(L"{\"settings\":{\"tabTitleFontWeight\":\"heavy\"}}");
        CHECK(badWeight.tabTitleFontWeight == TabTitleFontWeight::Normal, "settings tabTitleFontWeight unknown -> default (Normal)");

        // Every ToString token parses back to the value it came from (all four modes, all three weights).
        for (const auto m : { TabStripWidthMode::Terminal, TabStripWidthMode::Equal, TabStripWidthMode::TitleLength, TabStripWidthMode::Compact })
        {
            CHECK(TabStripWidthModeFromString(ToString(m)) == m, "settings tabWidthMode token round-trips through ToString");
        }
        for (const auto w : { TabTitleFontWeight::Normal, TabTitleFontWeight::SemiBold, TabTitleFontWeight::Bold })
        {
            CHECK(TabTitleFontWeightFromString(ToString(w)) == w, "settings tabTitleFontWeight token round-trips through ToString");
        }

        // 0 == unset -> the default (not the band floor); out-of-band values pin to the band edges.
        const auto zeros = DeserializeAppSettings(L"{\"settings\":{\"tabMinWidth\":0,\"tabMaxWidth\":0,\"tabTitleFontSize\":0,\"tabMinHeight\":0}}");
        CHECK(zeros.tabMinWidth == 130u && zeros.tabMaxWidth == 240u, "settings tab width bounds 0 (unset) -> the 130 / 240 defaults");
        CHECK(zeros.tabTitleFontSize == 12u && zeros.tabMinHeight == 32u, "settings tab font size / min height 0 (unset) -> the 12 / 32 defaults");
        const auto tiny = DeserializeAppSettings(L"{\"settings\":{\"tabMinWidth\":5,\"tabMaxWidth\":6,\"tabTitleFontSize\":2,\"tabMinHeight\":3}}");
        CHECK(tiny.tabMinWidth == kTabWidthBandMin && tiny.tabMaxWidth == kTabWidthBandMin, "settings tab width bounds below the band -> pinned to its 40 px floor");
        CHECK(tiny.tabTitleFontSize == kTabTitleFontSizeBandMin && tiny.tabMinHeight == kTabMinHeightBandMin, "settings tab font size / min height below the band -> pinned to the floor");
        const auto huge = DeserializeAppSettings(L"{\"settings\":{\"tabMinWidth\":5000,\"tabMaxWidth\":9000,\"tabTitleFontSize\":99,\"tabMinHeight\":999}}");
        CHECK(huge.tabMinWidth == kTabWidthBandMax && huge.tabMaxWidth == kTabWidthBandMax, "settings tab width bounds above the band -> pinned to its 1000 px ceiling");
        CHECK(huge.tabTitleFontSize == kTabTitleFontSizeBandMax && huge.tabMinHeight == kTabMinHeightBandMax, "settings tab font size / min height above the band -> pinned to the ceiling");

        // A crossed pair keeps the user's minimum and raises the maximum to it (never the reverse).
        const auto crossed = DeserializeAppSettings(L"{\"settings\":{\"tabMinWidth\":300,\"tabMaxWidth\":200}}");
        CHECK(crossed.tabMinWidth == 300u && crossed.tabMaxWidth == 300u, "settings crossed tab width pair -> the max is raised to the min");
        uint32_t lo = 500, hi = 0; // hi unset -> the 240 default, which is below the min -> raised to 500
        NormalizeTabWidthRange(lo, hi);
        CHECK(lo == 500u && hi == 500u, "NormalizeTabWidthRange: an unset max below the min is raised to the min");
        CHECK(ClampTabSizeSetting(0, 7, 1, 9) == 7u && ClampTabSizeSetting(10, 7, 1, 9) == 9u && ClampTabSizeSetting(5, 7, 1, 9) == 5u,
              "ClampTabSizeSetting: 0 -> default, above -> ceiling, in-band -> unchanged");

        // Tab title fit: an Equal-width strip holds its selected tab at the maximum tab width while that
        // tab is renamed, never narrower than the 200 px floor that keeps the rename box usable.
        CHECK(RenamingTabWidth(260) == 260u, "RenamingTabWidth: a maximum above the floor is the held width");
        CHECK(RenamingTabWidth(150) == kRenamingTabFloorWidth && kRenamingTabFloorWidth == 200u, "RenamingTabWidth: a maximum below the floor is raised to 200 px");
        CHECK(RenamingTabWidth(0) == 240u, "RenamingTabWidth: an unset maximum is the 240 px default");
        CHECK(RenamingTabWidth(5000) == kTabWidthBandMax, "RenamingTabWidth: an out-of-band maximum is clamped to the band first");
    }

    // tabColorMode (tab color modes): each token parses to its mode; an unknown/absent token falls
    // back to WorkingDirectory (the prior shared-per-dir behavior).
    {
        const auto wd = DeserializeAppSettings(L"{\"settings\":{\"tabColorMode\":\"workingDirectory\"}}");
        CHECK(wd.tabColorMode == TabColorMode::WorkingDirectory, "settings tabColorMode 'workingDirectory' honored");
        const auto ind = DeserializeAppSettings(L"{\"settings\":{\"tabColorMode\":\"individual\"}}");
        CHECK(ind.tabColorMode == TabColorMode::Individual, "settings tabColorMode 'individual' honored");
        const auto inf = DeserializeAppSettings(L"{\"settings\":{\"tabColorMode\":\"inferredWorkingDirectory\"}}");
        CHECK(inf.tabColorMode == TabColorMode::InferredWorkingDirectory, "settings tabColorMode 'inferredWorkingDirectory' honored");
        const auto bad = DeserializeAppSettings(L"{\"settings\":{\"tabColorMode\":\"bogus\"}}");
        CHECK(bad.tabColorMode == TabColorMode::WorkingDirectory, "settings tabColorMode unknown -> default (shared per working dir)");
    }

    // A present subset is honored; the rest keep defaults.
    {
        const auto out = DeserializeAppSettings(L"{\"settings\":{\"model\":\"sonnet\",\"maxAutoSends\":3}}");
        CHECK(out.model == L"sonnet", "settings present model honored");
        CHECK(out.maxAutoSends == 3u, "settings present maxAutoSends honored");
        CHECK(out.skipPermissions == true, "settings missing skipPermissions -> default");
        CHECK(out.shimSkipPermissions == true, "settings missing shimSkipPermissions -> on, as the shim always was");
    }

    // Tab title naming trio: present values honored (incl. the branch tokens); absent keys land
    // the defaults (LastWord / Default case / no underscores).
    {
        const auto out = DeserializeAppSettings(L"{\"settings\":{\"tabTitleNaming\":\"capitals\",\"tabTitleCase\":\"upper\",\"tabTitleSpacesToUnderscores\":true}}");
        CHECK(out.tabTitleNaming == TabTitleNaming::Capitals, "settings tabTitleNaming honored");
        CHECK(out.tabTitleCase == TabTitleCase::Upper, "settings tabTitleCase honored");
        CHECK(out.tabTitleSpacesToUnderscores == true, "settings tabTitleSpacesToUnderscores honored");
        const auto br = DeserializeAppSettings(L"{\"settings\":{\"tabTitleNaming\":\"branchTwoFolders\"}}");
        CHECK(br.tabTitleNaming == TabTitleNaming::BranchTwoFolders, "settings tabTitleNaming branch token honored");
        const auto def = DeserializeAppSettings(L"{\"settings\":{}}");
        CHECK(def.tabTitleNaming == TabTitleNaming::LastWord, "settings tabTitleNaming absent -> LastWord");
        CHECK(def.tabTitleCase == TabTitleCase::Default, "settings tabTitleCase absent -> Default");
        CHECK(def.tabTitleSpacesToUnderscores == false, "settings tabTitleSpacesToUnderscores absent -> off");
    }

    // archiveSplitFraction: a sane value is honored; an extreme/corrupt one falls back to 0.5
    // (the same sane-band rule as the Manager layout fractions — a pane must never collapse).
    {
        const auto ok = DeserializeAppSettings(L"{\"settings\":{\"archiveSplitFraction\":0.7}}");
        CHECK(ok.archiveSplitFraction > 0.699 && ok.archiveSplitFraction < 0.701, "settings archiveSplitFraction honored in-band");
        const auto lo = DeserializeAppSettings(L"{\"settings\":{\"archiveSplitFraction\":0.001}}");
        CHECK(lo.archiveSplitFraction > 0.499 && lo.archiveSplitFraction < 0.501, "settings archiveSplitFraction clamped (too small)");
        const auto hi = DeserializeAppSettings(L"{\"settings\":{\"archiveSplitFraction\":1.5}}");
        CHECK(hi.archiveSplitFraction > 0.499 && hi.archiveSplitFraction < 0.501, "settings archiveSplitFraction clamped (too large)");
    }

    // summaryPanel size fractions (TAB_OVERLAY.md resize): an in-band value is honored; 0 (auto) or an
    // out-of-band/corrupt value falls back to 0 (auto), so a bad value can't wedge the panel at a
    // degenerate size. Bands: width (0.08, 0.5], height (0.06, 0.75].
    {
        const auto ok = DeserializeAppSettings(L"{\"settings\":{\"summaryPanelWidthFraction\":0.45,\"summaryPanelHeightFraction\":0.7}}");
        CHECK(ok.summaryPanelWidthFraction > 0.449 && ok.summaryPanelWidthFraction < 0.451, "settings summaryPanelWidthFraction honored in-band");
        CHECK(ok.summaryPanelHeightFraction > 0.699 && ok.summaryPanelHeightFraction < 0.701, "settings summaryPanelHeightFraction honored in-band");
        const auto zero = DeserializeAppSettings(L"{\"settings\":{\"summaryPanelWidthFraction\":0,\"summaryPanelHeightFraction\":0}}");
        CHECK(zero.summaryPanelWidthFraction == 0.0 && zero.summaryPanelHeightFraction == 0.0, "settings summaryPanel size 0 (auto) preserved");
        const auto wide = DeserializeAppSettings(L"{\"settings\":{\"summaryPanelWidthFraction\":0.9}}");
        CHECK(wide.summaryPanelWidthFraction == 0.0, "settings summaryPanelWidthFraction out-of-band (too wide) -> 0 (auto)");
        const auto tall = DeserializeAppSettings(L"{\"settings\":{\"summaryPanelHeightFraction\":0.95}}");
        CHECK(tall.summaryPanelHeightFraction == 0.0, "settings summaryPanelHeightFraction out-of-band (too tall) -> 0 (auto)");
        const auto tiny = DeserializeAppSettings(L"{\"settings\":{\"summaryPanelWidthFraction\":0.02}}");
        CHECK(tiny.summaryPanelWidthFraction == 0.0, "settings summaryPanelWidthFraction out-of-band (too thin) -> 0 (auto)");
    }

    // Side panel new-window defaults: an in-band stored value is honored; an out-of-band/corrupt
    // one falls back to the SHIPPED defaults (0.22 width / 0.5 split) — NOT 0 (there is no "auto"
    // sentinel here: these ARE the values a fresh window opens with, so a corrupt settings.json
    // must not collapse the terminal or wedge a panel area). Bands mirror the drag clamps:
    // width [0.10, 0.50], split [0.15, 0.85].
    {
        const auto ok = DeserializeAppSettings(L"{\"settings\":{\"sidePanelWidthFraction\":0.4,\"sidePanelSplitFraction\":0.2}}");
        CHECK(ok.sidePanelWidthFraction > 0.399 && ok.sidePanelWidthFraction < 0.401, "settings sidePanelWidthFraction honored in-band");
        CHECK(ok.sidePanelSplitFraction > 0.199 && ok.sidePanelSplitFraction < 0.201, "settings sidePanelSplitFraction honored in-band");
        const auto wide = DeserializeAppSettings(L"{\"settings\":{\"sidePanelWidthFraction\":0.9}}");
        CHECK(wide.sidePanelWidthFraction > 0.219 && wide.sidePanelWidthFraction < 0.221, "settings sidePanelWidthFraction out-of-band (over half) -> the 0.22 default");
        const auto thin = DeserializeAppSettings(L"{\"settings\":{\"sidePanelWidthFraction\":0.02}}");
        CHECK(thin.sidePanelWidthFraction > 0.219 && thin.sidePanelWidthFraction < 0.221, "settings sidePanelWidthFraction out-of-band (too thin) -> the 0.22 default");
        const auto splitHi = DeserializeAppSettings(L"{\"settings\":{\"sidePanelSplitFraction\":0.95}}");
        CHECK(splitHi.sidePanelSplitFraction > 0.499 && splitHi.sidePanelSplitFraction < 0.501, "settings sidePanelSplitFraction out-of-band (too high) -> the 0.5 default");
        const auto splitLo = DeserializeAppSettings(L"{\"settings\":{\"sidePanelSplitFraction\":0.05}}");
        CHECK(splitLo.sidePanelSplitFraction > 0.499 && splitLo.sidePanelSplitFraction < 0.501, "settings sidePanelSplitFraction out-of-band (too low) -> the 0.5 default");
    }
}

// Agentmaster (the summary's conversation chain): its two persisted pieces. A session's RECORDED predecessor
// (SessionInfo::continuedFromId / continuedVia — the /clear predecessor or /handover origin no transcript
// records) rides sessions.json, so a reopened session keeps its history; and the ⏮ whole-conversation toggle
// (AppSettings::summaryPanelShowHistory) defaults ON under a NEW key, because the key it replaced
// (summaryPanelShowPrevious) holds a stored `false` in every install.
void TestSummaryHistoryPersistence()
{
    std::wprintf(L"Summary conversation chain (persistence):\n");
    {
        SessionInfo s = MakeSession(L"chain-successor");
        s.continuedFromId = L"chain-origin";
        s.continuedVia = L"handover";
        const auto back = DeserializeSessions(SerializeSessions({ s }));
        CHECK(back.size() == 1 && back[0].continuedFromId == L"chain-origin" && back[0].continuedVia == L"handover",
              "chain: continuedFromId + continuedVia round-trip through sessions.json");
        const std::wstring plainText = SerializeSessions({ MakeSession(L"chain-plain") });
        const auto plain = DeserializeSessions(plainText);
        CHECK(plain.size() == 1 && plain[0].continuedFromId.empty() && plain[0].continuedVia.empty(),
              "chain: a session that continues nothing reads back with no link");
        CHECK(plainText.find(L"continuedFromId") == std::wstring::npos && plainText.find(L"continuedVia") == std::wstring::npos,
              "chain: an empty link is omitted from sessions.json");
    }
    {
        CHECK(AppSettings{}.summaryPanelShowHistory, "chain: the whole-conversation view defaults ON");
        CHECK(DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}").summaryPanelShowHistory, "chain: an absent key reads ON");
        CHECK(!DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"summaryPanelShowHistory\":false}}").summaryPanelShowHistory,
              "chain: an explicit OFF is kept");
        CHECK(DeserializeAppSettings(L"{\"version\":1,\"settings\":{\"summaryPanelShowPrevious\":false}}").summaryPanelShowHistory,
              "chain: the replaced key summaryPanelShowPrevious is not read (every install stored its false)");
        AppSettings off;
        off.summaryPanelShowHistory = false;
        const std::wstring text = SerializeAppSettings(off);
        CHECK(!DeserializeAppSettings(text).summaryPanelShowHistory, "chain: OFF round-trips through settings.json");
        CHECK(text.find(L"summaryPanelShowPrevious") == std::wstring::npos, "chain: the replaced key is no longer written");
    }
}

void TestTabNamingAndColor()
{
    std::wprintf(L"[tab naming + per-dir color]\n");

    // --- DeriveSessionTitle: walk up past generic segments, then the configured naming technique
    // + output transforms. The 2-arg form is PURE (options passed in); TitleNamingOptions{} == the
    // defaults (LastWord / Default case / no underscores) — the 1-arg form reads the cog settings
    // from disk, so tests always pass options explicitly. ---
    const TitleNamingOptions optDefault{};
    CHECK(DeriveSessionTitle(L"K:\\source\\NumSharp", optDefault) == L"NumSharp", "one-word leaf stays whole (LastWord default)");
    CHECK(DeriveSessionTitle(L"K:\\source\\NumSharp\\bin\\Debug", optDefault) == L"NumSharp", "walk up past bin/Debug");
    CHECK(DeriveSessionTitle(L"K:\\proj\\obj\\x64\\Release", optDefault) == L"proj", "walk up past obj/x64/Release");
    CHECK(DeriveSessionTitle(L"K:\\source\\NumSharp\\", optDefault) == L"NumSharp", "trailing slash tolerated");
    CHECK(DeriveSessionTitle(L"K:/source/NumSharp", optDefault) == L"NumSharp", "forward slashes tolerated");
    CHECK(DeriveSessionTitle(L"C:\\bin", optDefault) == L"bin", "all-generic falls back to the leaf");
    CHECK(DeriveSessionTitle(L"", optDefault) == L"claude", "empty dir -> claude");

    // LastWord (the default technique): the last '.'/' '/'-'/'_'-separated word; whole when no separator.
    CHECK(DeriveSessionTitle(L"C:\\repos\\Potato.Tomato.SlangGang", optDefault) == L"SlangGang", "LastWord: dotted name -> last segment");
    CHECK(DeriveSessionTitle(L"C:\\x\\PotatoTomato", optDefault) == L"PotatoTomato", "LastWord: no separators -> whole name");
    CHECK(DeriveSessionTitle(L"C:\\x\\Potato Tomato Slang", optDefault) == L"Slang", "LastWord: spaces separate words");
    CHECK(DeriveSessionTitle(L"C:\\x\\Potato.Tomato", optDefault) == L"Tomato", "LastWord: two segments -> the last");
    CHECK(DeriveSessionTitle(L"C:\\x\\potato-tomato_gang", optDefault) == L"gang", "LastWord: '-' and '_' separate too");
    CHECK(DeriveSessionTitle(L"C:\\x\\Potato.Tomato.", optDefault) == L"Tomato", "LastWord: trailing separator ignored");
    CHECK(DeriveSessionTitle(L"C:\\x\\...", optDefault) == L"...", "LastWord: nothing but separators -> whole (never empty)");

    // FolderName: the meaningful folder name as-is (the generic walk still applies).
    TitleNamingOptions optAsIs{};
    optAsIs.naming = TabTitleNaming::FolderName;
    CHECK(DeriveSessionTitle(L"C:\\repos\\Potato.Tomato.SlangGang", optAsIs) == L"Potato.Tomato.SlangGang", "FolderName: name kept verbatim");
    CHECK(DeriveSessionTitle(L"K:\\source\\NumSharp\\bin\\Debug", optAsIs) == L"NumSharp", "FolderName: generic walk still applies");
    {
        // The trim is a 255-char SAFETY NET only — real (even long) names stay whole; past 255 the
        // title becomes its first 252 chars + "..." (== 255 total).
        const std::wstring leaf(100, L'a');
        CHECK(DeriveSessionTitle(L"C:\\x\\" + leaf, optAsIs) == leaf, "FolderName: a 100-char name is NOT trimmed (the cap is 255)");
        const std::wstring exact(255, L'a');
        CHECK(DeriveSessionTitle(L"C:\\x\\" + exact, optAsIs) == exact, "FolderName: exactly 255 chars stays whole");
        const std::wstring huge(300, L'a');
        CHECK(DeriveSessionTitle(L"C:\\x\\" + huge, optAsIs) == std::wstring(252, L'a') + L"...", "FolderName: >255 chars trims to 252 + ... (255 total)");
    }

    // TwoFolders: "<parent>/<folder>"; a folder directly under the drive root has no parent folder.
    TitleNamingOptions optTwo{};
    optTwo.naming = TabTitleNaming::TwoFolders;
    CHECK(DeriveSessionTitle(L"C:\\repos\\Potato.Tomato.SlangGang", optTwo) == L"repos/Potato.Tomato.SlangGang", "TwoFolders: parent/folder");
    CHECK(DeriveSessionTitle(L"C:\\OnlyFolder", optTwo) == L"OnlyFolder", "TwoFolders: no parent below the drive root -> folder alone");
    CHECK(DeriveSessionTitle(L"K:\\source\\NumSharp\\bin\\Debug", optTwo) == L"source/NumSharp", "TwoFolders: parent of the MEANINGFUL folder (generic walk first)");

    // Capitals: the capitals only; a no-capitals name falls back to word initials (>=2 words) else as-is.
    TitleNamingOptions optCaps{};
    optCaps.naming = TabTitleNaming::Capitals;
    CHECK(DeriveSessionTitle(L"C:\\x\\PotaTo.Tomato.Slang", optCaps) == L"PTTS", "Capitals: every capital collected");
    CHECK(DeriveSessionTitle(L"C:\\x\\PotatoTomato", optCaps) == L"PT", "Capitals: camel-case capitals");
    CHECK(DeriveSessionTitle(L"C:\\x\\Potato Tomato Slang", optCaps) == L"PTS", "Capitals: spaced words");
    CHECK(DeriveSessionTitle(L"C:\\x\\MyVeryLongProjectName", optCaps) == L"MVLPN", "Capitals: the legacy capitals-only rule");
    CHECK(DeriveSessionTitle(L"C:\\x\\potato tomato", optCaps) == L"PT", "Capitals: no capitals -> word initials uppercased");
    CHECK(DeriveSessionTitle(L"C:\\x\\agentmaster", optCaps) == L"agentmaster", "Capitals: single lowercase word -> as-is");

    // Branch / BranchFolder / BranchTwoFolders: the branch is an INPUT (opts.branch — the 2-arg
    // form stays pure; the 1-arg configured form resolves it via ReadGitBranchForDir). An empty
    // branch drops the component + its separator; the bare Branch technique then falls back to the
    // folder name (never empty).
    {
        TitleNamingOptions o{};
        o.naming = TabTitleNaming::Branch;
        o.branch = L"feature/issue123";
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"feature/issue123", "Branch: the branch name alone");
        o.branch.clear();
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"Agentmaster", "Branch: no branch -> the folder name");

        o.naming = TabTitleNaming::BranchFolder;
        o.branch = L"feature/ui";
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"feature/ui/Agentmaster", "BranchFolder: <branch>/<folder>");
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster\\bin\\Debug", o) == L"feature/ui/Agentmaster", "BranchFolder: generic walk still applies");
        o.branch.clear();
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"Agentmaster", "BranchFolder: no branch -> folder alone (no dangling '/')");

        o.naming = TabTitleNaming::BranchTwoFolders;
        o.branch = L"main";
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"main/source/Agentmaster", "BranchTwoFolders: <branch>/<parent>/<folder>");
        CHECK(DeriveSessionTitle(L"C:\\OnlyFolder", o) == L"main/OnlyFolder", "BranchTwoFolders: no parent below the drive root -> branch/folder");
        o.branch.clear();
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"source/Agentmaster", "BranchTwoFolders: no branch -> the TwoFolders output");
        o.branch = L"feature/a-very-long-branch-name";
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"feature/a-very-long-branch-name/source/Agentmaster", "BranchTwoFolders: a long (but <255) combo stays whole");
        o.branch = std::wstring(300, L'b');
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == std::wstring(252, L'b') + L"...", "BranchTwoFolders: past 255 trims to 252 + ... (255 total)");
    }

    // '\' -> '/' normalization is UNCONDITIONAL (no setting) and title-wide — a backslash in any
    // component (only a caller-supplied branch can realistically carry one) reads as '/'.
    {
        TitleNamingOptions o{};
        o.naming = TabTitleNaming::BranchFolder;
        o.branch = L"feature\\ui";
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"feature/ui/Agentmaster", "normalization: '\\' in the branch reads as '/'");
        o.naming = TabTitleNaming::Branch;
        o.branch = L"a\\b\\c";
        CHECK(DeriveSessionTitle(L"K:\\source\\Agentmaster", o) == L"a/b/c", "normalization: every '\\' normalized");
    }

    // Case + whitespace transforms compose over any technique.
    {
        TitleNamingOptions o{};
        o.naming = TabTitleNaming::FolderName;
        o.caseMode = TabTitleCase::Upper;
        CHECK(DeriveSessionTitle(L"C:\\x\\Potato Tomato", o) == L"POTATO TOMATO", "case: Uppercase");
        o.caseMode = TabTitleCase::Lower;
        CHECK(DeriveSessionTitle(L"C:\\x\\Potato Tomato", o) == L"potato tomato", "case: Lowercase");
        o.caseMode = TabTitleCase::Default;
        o.spacesToUnderscores = true;
        CHECK(DeriveSessionTitle(L"C:\\x\\Potato Tomato Slang", o) == L"Potato_Tomato_Slang", "whitespace -> underscores");
        o.caseMode = TabTitleCase::Upper;
        CHECK(DeriveSessionTitle(L"C:\\x\\Potato Tomato", o) == L"POTATO_TOMATO", "case + underscores compose");
        o = TitleNamingOptions{};
        o.naming = TabTitleNaming::TwoFolders;
        o.caseMode = TabTitleCase::Lower;
        CHECK(DeriveSessionTitle(L"C:\\Repos\\NumSharp", o) == L"repos/numsharp", "TwoFolders lowercased");
    }

    // --- DeriveForkTitle: first fork appends " (fork)", forking a fork BUMPS the counter ---
    CHECK(DeriveForkTitle(L"NumSharp") == L"NumSharp (fork)", "first fork appends (fork)");
    CHECK(DeriveForkTitle(L"NumSharp (fork)") == L"NumSharp (fork 2)", "fork of a fork -> (fork 2), not (fork) (fork)");
    CHECK(DeriveForkTitle(L"NumSharp (fork 2)") == L"NumSharp (fork 3)", "(fork 2) -> (fork 3)");
    CHECK(DeriveForkTitle(L"NumSharp (fork 9)") == L"NumSharp (fork 10)", "multi-digit counter increments");
    CHECK(DeriveForkTitle(L"Foo (bar)") == L"Foo (bar) (fork)", "non-fork trailing paren is preserved, gets (fork)");
    CHECK(DeriveForkTitle(L"Foo (1.0)") == L"Foo (1.0) (fork)", "non-numeric-after-fork trailer untouched");
    CHECK(DeriveForkTitle(L"My App (beta) (fork)") == L"My App (beta) (fork 2)", "only the trailing fork group is bumped (nested paren safe)");
    CHECK(DeriveForkTitle(L"") == L" (fork)", "empty source -> ' (fork)' (degenerate; caller derives a base first)");
    CHECK(DeriveForkTitle(L"(fork)") == L"(fork) (fork)", "no prefix before (fork) -> append (not bump; degenerate)");
    CHECK(DeriveForkTitle(L"x (fork )") == L"x (fork ) (fork)", "trailing space inside the group is not a counter -> append");

    // --- IsGenericDirName (case-folded) ---
    CHECK(IsGenericDirName(L"bin") && IsGenericDirName(L"BIN") && IsGenericDirName(L"Obj"), "generic names case-insensitive");
    CHECK(!IsGenericDirName(L"NumSharp"), "project name not generic");

    // --- NormDirKey: slash + trailing + (windows) case fold collapse to one key ---
    CHECK(NormDirKey(L"K:\\A\\B\\") == NormDirKey(L"K:/a/b"), "case/slash/trailing variants share a key");

    // --- AutoDirColorHex (preview): deterministic, palette form, stable across path spelling ---
    SeedDirColors(0xA11CE5EEull); // fix the seed so probe orders are deterministic in this test
    const auto c1 = AutoDirColorHex(L"K:\\source\\NumSharp");
    CHECK(c1.size() == 7 && c1[0] == L'#', "auto color is #RRGGBB");
    CHECK(c1 == AutoDirColorHex(L"K:\\source\\NumSharp"), "auto color deterministic");
    CHECK(c1 == AutoDirColorHex(L"k:/source/numsharp"), "auto color stable across spelling");

    // --- ChooseDirColor (PURE permanent allocator; no disk): permanence, uniqueness, exhaustion reset ---
    {
        const uint64_t seed = 0xA11CE5EEull;
        using Map = std::vector<std::pair<std::wstring, std::wstring>>;

        // (0) An already-assigned folder keeps its color — permanence (independent of seed/open set).
        const Map one = { { L"k:\\a", L"#123456" } };
        CHECK(ChooseDirColor(L"k:\\a", one, {}, seed) == L"#123456", "assigned folder keeps its color (permanent)");
        CHECK(ChooseDirColor(L"k:\\a", one, {}, 999ull) == L"#123456", "permanence is seed-independent");

        // (1) Assigning palette-many folders in turn (each appended to the map) yields all-DISTINCT
        // colors — the "two folders, same color" fix: a new folder avoids every color already assigned.
        const size_t n = 14; // == kAutoPalette size in Persistence.cpp
        Map existing;
        std::unordered_set<std::wstring> seen;
        bool distinct = true;
        for (size_t i = 0; i < n; ++i)
        {
            const std::wstring key = NormDirKey(L"k:\\fleet\\dir" + std::to_wstring(i));
            const auto c = ChooseDirColor(key, existing, {}, seed);
            existing.emplace_back(key, c);
            if (!seen.insert(c).second)
            {
                distinct = false;
            }
        }
        CHECK(distinct && seen.size() == n, "palette-many folders get distinct colors (collision-free)");

        // (2) Palette exhausted (all 14 assigned): a new folder RESETS the collection and reuses, but
        // avoids the colors open tabs are actively showing.
        const std::wstring activeHex = existing.front().second;
        const auto reused = ChooseDirColor(L"k:\\fleet\\extra", existing, { activeHex }, seed);
        CHECK(reused.size() == 7 && reused[0] == L'#', "exhausted -> still a palette color");
        CHECK(reused != activeHex, "exhausted reuse avoids an actively-shown color");

        // (3) Every palette color is active (more open dirs than colors): reuse is unavoidable, but the
        // result is still a valid palette color.
        std::unordered_set<std::wstring> allActive;
        for (const auto& [k, h] : existing)
        {
            allActive.insert(h);
        }
        const auto forced = ChooseDirColor(L"k:\\fleet\\extra2", existing, allActive, seed);
        CHECK(forced.size() == 7 && forced[0] == L'#', "all-active -> fallback is still a palette color");
    }

    // --- DeCollideDirColors (v1->v2 migration core): fix duplicate palette colors, keep user picks ---
    {
        const std::vector<std::pair<std::wstring, std::wstring>> in = {
            { L"k:\\desktop", L"#E06C75" }, // palette
            { L"k:\\eli", L"#E06C75" }, // dup of desktop -> reassign
            { L"k:\\numsharp", L"#2BBAC5" }, // palette
            { L"k:\\grimes", L"#2BBAC5" }, // dup of numsharp -> reassign
            { L"k:\\agentmaster", L"#9E696A" }, // off-palette user pick -> keep verbatim
        };
        const auto out = DeCollideDirColors(in, 0xD3C0DEull);
        CHECK(out.size() == in.size(), "de-collide keeps every folder");
        const auto colorOf = [&](const std::wstring& key) -> std::wstring {
            for (const auto& [k, h] : out)
            {
                if (k == key)
                {
                    return h;
                }
            }
            return L"";
        };
        CHECK(colorOf(L"k:\\desktop") == L"#E06C75", "first occurrence keeps its palette color");
        CHECK(colorOf(L"k:\\numsharp") == L"#2BBAC5", "first occurrence keeps its palette color (2)");
        CHECK(colorOf(L"k:\\agentmaster") == L"#9E696A", "off-palette user pick preserved verbatim");
        CHECK(colorOf(L"k:\\eli") != L"#E06C75", "duplicate reassigned away from desktop");
        CHECK(colorOf(L"k:\\grimes") != L"#2BBAC5", "duplicate reassigned away from numsharp");
        std::unordered_set<std::wstring> palSeen;
        bool allUnique = true;
        for (const auto& [k, h] : out)
        {
            if (h == L"#9E696A")
            {
                continue; // off-palette user pick — not a palette slot
            }
            if (!palSeen.insert(h).second)
            {
                allUnique = false;
            }
        }
        CHECK(allUnique, "de-collide leaves no two folders sharing a palette color");
    }
    CHECK(SerializeDirColors({}).find(L"\"version\":2") != std::wstring::npos, "dir-colors serializes at version 2");

    // --- DirColors serialize round-trip (pure; no disk) ---
    {
        std::vector<std::pair<std::wstring, std::wstring>> in = {
            { L"k:\\a", L"#112233" }, { L"k:\\b", L"#AABBCC" }
        };
        const auto out = DeserializeDirColors(SerializeDirColors(in));
        CHECK(out.size() == 2, "dir-colors round-trip count");
        CHECK(out.size() == 2 && out[0].first == L"k:\\a" && out[0].second == L"#112233", "dir-colors round-trip [0]");
        CHECK(out.size() == 2 && out[1].first == L"k:\\b" && out[1].second == L"#AABBCC", "dir-colors round-trip [1]");
    }
    CHECK(DeserializeDirColors(L"").empty(), "empty dir-colors -> empty");
    CHECK(DeserializeDirColors(L"not json").empty(), "garbage dir-colors -> empty");
}


void TestTabColorModes()
{
    std::wprintf(L"[tab color modes]\n");

    // --- enum <-> string round-trip + unknown-token fallback ---
    CHECK(TabColorModeFromString(ToString(TabColorMode::WorkingDirectory)) == TabColorMode::WorkingDirectory, "tabColorMode workingDirectory round-trip");
    CHECK(TabColorModeFromString(ToString(TabColorMode::Individual)) == TabColorMode::Individual, "tabColorMode individual round-trip");
    CHECK(TabColorModeFromString(ToString(TabColorMode::InferredWorkingDirectory)) == TabColorMode::InferredWorkingDirectory, "tabColorMode inferredWorkingDirectory round-trip");
    CHECK(TabColorModeFromString(ToString(TabColorMode::NoColor)) == TabColorMode::NoColor, "tabColorMode noColor round-trip");
    CHECK(ToString(TabColorMode::NoColor) == L"noColor", "tabColorMode NoColor serializes as the 'noColor' token");
    CHECK(TabColorModeFromString(L"nonsense") == TabColorMode::WorkingDirectory, "tabColorMode unknown token -> WorkingDirectory (the prior behavior)");

    // --- tab title naming enums: <-> string round-trip + unknown-token fallback ---
    CHECK(TabTitleNamingFromString(ToString(TabTitleNaming::LastWord)) == TabTitleNaming::LastWord, "tabTitleNaming lastWord round-trip");
    CHECK(TabTitleNamingFromString(ToString(TabTitleNaming::FolderName)) == TabTitleNaming::FolderName, "tabTitleNaming folderName round-trip");
    CHECK(TabTitleNamingFromString(ToString(TabTitleNaming::TwoFolders)) == TabTitleNaming::TwoFolders, "tabTitleNaming twoFolders round-trip");
    CHECK(TabTitleNamingFromString(ToString(TabTitleNaming::Capitals)) == TabTitleNaming::Capitals, "tabTitleNaming capitals round-trip");
    CHECK(TabTitleNamingFromString(ToString(TabTitleNaming::Branch)) == TabTitleNaming::Branch, "tabTitleNaming branch round-trip");
    CHECK(TabTitleNamingFromString(ToString(TabTitleNaming::BranchFolder)) == TabTitleNaming::BranchFolder, "tabTitleNaming branchFolder round-trip");
    CHECK(TabTitleNamingFromString(ToString(TabTitleNaming::BranchTwoFolders)) == TabTitleNaming::BranchTwoFolders, "tabTitleNaming branchTwoFolders round-trip");
    CHECK(TabTitleNamingFromString(L"nonsense") == TabTitleNaming::LastWord, "tabTitleNaming unknown token -> LastWord (the default technique)");
    CHECK(TitleNamingUsesBranch(TabTitleNaming::Branch) && TitleNamingUsesBranch(TabTitleNaming::BranchFolder) && TitleNamingUsesBranch(TabTitleNaming::BranchTwoFolders), "TitleNamingUsesBranch: the Branch* trio");
    CHECK(!TitleNamingUsesBranch(TabTitleNaming::LastWord) && !TitleNamingUsesBranch(TabTitleNaming::FolderName) && !TitleNamingUsesBranch(TabTitleNaming::TwoFolders) && !TitleNamingUsesBranch(TabTitleNaming::Capitals), "TitleNamingUsesBranch: folder-only techniques don't read the branch");
    CHECK(TabTitleCaseFromString(ToString(TabTitleCase::Default)) == TabTitleCase::Default, "tabTitleCase default round-trip");
    CHECK(TabTitleCaseFromString(ToString(TabTitleCase::Lower)) == TabTitleCase::Lower, "tabTitleCase lower round-trip");
    CHECK(TabTitleCaseFromString(ToString(TabTitleCase::Upper)) == TabTitleCase::Upper, "tabTitleCase upper round-trip");
    CHECK(TabTitleCaseFromString(L"nonsense") == TabTitleCase::Default, "tabTitleCase unknown token -> Default");

    // --- SessionColorKeyDir: which dir KEYS a session's color under each mode ---
    {
        SessionInfo s;
        s.id = L"sid-key";
        s.workingDir = L"K:\\repo";
        CHECK(SessionColorKeyDir(TabColorMode::WorkingDirectory, s) == L"K:\\repo", "key dir: default mode -> the working dir");
        CHECK(SessionColorKeyDir(TabColorMode::InferredWorkingDirectory, s) == L"K:\\repo", "key dir: inferred mode with NO inference yet -> the working dir (no interim color flip)");
        s.inferredWorkingDir = L"K:\\repo\\src\\area";
        CHECK(SessionColorKeyDir(TabColorMode::InferredWorkingDirectory, s) == L"K:\\repo\\src\\area", "key dir: inferred mode with an inference -> the inferred dir");
        CHECK(SessionColorKeyDir(TabColorMode::WorkingDirectory, s) == L"K:\\repo", "key dir: default mode IGNORES a stored inference (mode switch keeps dir semantics)");
        CHECK(SessionColorKeyDir(TabColorMode::Individual, s) == L"K:\\repo", "key dir: individual mode returns the working dir (callers branch on the mode before grouping)");
        CHECK(SessionColorKeyDir(TabColorMode::NoColor, s) == L"K:\\repo", "key dir: NoColor mode returns the working dir too (grouping keeps classic dir semantics)");
    }

    // --- EffectiveWorkingDir: the ONE "which directory does this session WORK in" answer, shared
    // by every semantic surface (tree grouping / dir scope / board card / launch pre-aim /
    // Open-New-Here / overlay subline+Open Path+Copy Path). SessionColorKeyDir builds on it, adding
    // ONLY a git-worktree -> main-repo canonicalization for COLOR (see the worktree test below), so
    // for every NON-worktree dir the color key == the effective dir — a card/row can't sit in one
    // directory group while its tab wears another group's color. ---
    {
        SessionInfo s;
        s.id = L"sid-eff";
        s.workingDir = L"K:\\launchcwd";
        CHECK(EffectiveWorkingDir(TabColorMode::WorkingDirectory, s) == L"K:\\launchcwd", "effective dir: default mode -> the launch cwd");
        CHECK(EffectiveWorkingDir(TabColorMode::InferredWorkingDirectory, s) == L"K:\\launchcwd", "effective dir: inferred mode, no inference yet -> the launch cwd (fresh session behaves classic)");
        s.inferredWorkingDir = L"Q:\\other\\repo";
        CHECK(EffectiveWorkingDir(TabColorMode::InferredWorkingDirectory, s) == L"Q:\\other\\repo", "effective dir: inferred mode + an inference -> the INFERRED dir (where the session actually works)");
        CHECK(EffectiveWorkingDir(TabColorMode::WorkingDirectory, s) == L"K:\\launchcwd", "effective dir: default mode ignores a dormant inference (mode switch restores cwd semantics)");
        CHECK(EffectiveWorkingDir(TabColorMode::Individual, s) == L"K:\\launchcwd", "effective dir: Individual mode ignores the inference too (deliberate cwd — the dormant inference never leaks)");
        CHECK(EffectiveWorkingDir(TabColorMode::NoColor, s) == L"K:\\launchcwd", "effective dir: NoColor mode ignores the inference too (colors off, deliberate-cwd semantics classic)");
        // The never-drift contract for NON-worktree dirs (these paths aren't linked worktrees): the
        // color key IS the effective dir, in every mode x inference state. (The one deliberate
        // divergence — a git worktree keying its main repo's color — is exercised below.)
        for (const auto mode : { TabColorMode::WorkingDirectory, TabColorMode::Individual, TabColorMode::InferredWorkingDirectory, TabColorMode::NoColor })
        {
            CHECK(SessionColorKeyDir(mode, s) == EffectiveWorkingDir(mode, s), "never-drift: SessionColorKeyDir == EffectiveWorkingDir (with an inference)");
            SessionInfo bare = s;
            bare.inferredWorkingDir.clear();
            CHECK(SessionColorKeyDir(mode, bare) == EffectiveWorkingDir(mode, bare), "never-drift: SessionColorKeyDir == EffectiveWorkingDir (no inference)");
        }
    }

    // --- SessionColorKeyDir worktree sharing (the tab-color change): a git WORKTREE cwd/inferred dir
    // keys the MAIN repo's COLOR, while EffectiveWorkingDir (grouping + mechanics) stays the worktree
    // — the SINGLE deliberate divergence. So a repo and all its worktrees land on ONE color key and
    // wear ONE color. Builds the minimal git-worktree admin layout under %TEMP% (the shape `git
    // worktree add` writes) so the .git-file + commondir resolution runs on the real filesystem. ---
    {
        wchar_t tmp[MAX_PATH]{};
        const DWORD tn = ::GetTempPathW(MAX_PATH, tmp);
        if (tn > 0 && tn < MAX_PATH)
        {
            const std::wstring base = std::wstring(tmp, tn) + L"am-wt-keytest";
            const std::wstring mainRoot = base + L"\\main";
            const std::wstring wtAdmin = mainRoot + L"\\.git\\worktrees\\wt";
            const std::wstring wtRoot = base + L"\\wt";

            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(wtAdmin), ec);
            std::filesystem::create_directories(std::filesystem::path(wtRoot), ec);
            const auto writeFile = [](const std::wstring& path, const std::string& content) {
                const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE)
                {
                    DWORD w = 0;
                    ::WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &w, nullptr);
                    ::CloseHandle(h);
                }
            };
            const auto narrow = [](const std::wstring& w) { return std::string(w.begin(), w.end()); }; // ASCII temp paths
            writeFile(wtAdmin + L"\\commondir", "../..\n"); // -> main\.git
            writeFile(wtRoot + L"\\.git", "gitdir: " + narrow(wtAdmin) + "\n");

            // A session whose cwd IS the worktree: grouping stays the worktree, color remaps to main.
            SessionInfo wt;
            wt.id = L"sid-wt";
            wt.workingDir = wtRoot;
            CHECK(NormDirKey(EffectiveWorkingDir(TabColorMode::WorkingDirectory, wt)) == NormDirKey(wtRoot), "worktree color: EffectiveWorkingDir stays the WORKTREE (grouping/mechanics unchanged)");
            CHECK(NormDirKey(SessionColorKeyDir(TabColorMode::WorkingDirectory, wt)) == NormDirKey(mainRoot), "worktree color: SessionColorKeyDir remaps the worktree cwd -> the MAIN repo root");
            CHECK(NormDirKey(SessionColorKeyDir(TabColorMode::WorkingDirectory, wt)) != NormDirKey(EffectiveWorkingDir(TabColorMode::WorkingDirectory, wt)), "worktree color: the color key DIVERGES from the effective dir (the deliberate exception)");

            // A session in the MAIN checkout keeps its own cwd as the key -> it MATCHES the worktree's
            // color key, so the repo and its worktree wear ONE color.
            SessionInfo mn;
            mn.id = L"sid-main";
            mn.workingDir = mainRoot;
            CHECK(NormDirKey(SessionColorKeyDir(TabColorMode::WorkingDirectory, mn)) == NormDirKey(mainRoot), "worktree color: the MAIN checkout keeps its own cwd as the color key");
            CHECK(NormDirKey(SessionColorKeyDir(TabColorMode::WorkingDirectory, wt)) == NormDirKey(SessionColorKeyDir(TabColorMode::WorkingDirectory, mn)), "worktree color: repo + worktree share ONE color key");

            // Inferred mode: an INFERRED worktree dir remaps the same way (cwd is elsewhere).
            SessionInfo inf;
            inf.id = L"sid-inf";
            inf.workingDir = L"K:\\elsewhere";
            inf.inferredWorkingDir = wtRoot;
            CHECK(NormDirKey(SessionColorKeyDir(TabColorMode::InferredWorkingDirectory, inf)) == NormDirKey(mainRoot), "worktree color: an INFERRED worktree dir also remaps to the main repo root");

            std::filesystem::remove_all(std::filesystem::path(base), ec); // best-effort temp cleanup
        }
    }

    // --- SessionInfersWorkingDir + the HOME-DIR forcing: a session LAUNCHED in the user's home
    // directory (%USERPROFILE% — the Launch box's empty-`defaultLaunchDir` fallback) INFERS in
    // EVERY mode (its cwd is meaningless — the user just opened a tab and ran claude), while a
    // deliberately-chosen cwd infers only under InferredWorkingDirectory. Uses the REAL
    // %USERPROFILE% (the predicate's cached env read), so this exercises the live resolution. ---
    {
        wchar_t homeBuf[2048]{};
        const DWORD homeLen = ::GetEnvironmentVariableW(L"USERPROFILE", homeBuf, 2048);
        CHECK(homeLen > 0 && homeLen < 2048, "home-dir forcing: %USERPROFILE% resolvable on this machine (the predicate's input)");
        if (homeLen > 0 && homeLen < 2048)
        {
            const std::wstring home{ homeBuf };
            const auto allModes = { TabColorMode::WorkingDirectory, TabColorMode::Individual, TabColorMode::InferredWorkingDirectory, TabColorMode::NoColor };

            SessionInfo athome;
            athome.id = L"sid-home";
            athome.workingDir = home;
            for (const auto mode : allModes)
            {
                CHECK(SessionInfersWorkingDir(mode, athome), "home-dir forcing: a %USERPROFILE% launch infers in EVERY mode");
            }
            // Consumers, no inference yet: the launch cwd answers (a fresh home session behaves classic).
            CHECK(EffectiveWorkingDir(TabColorMode::WorkingDirectory, athome) == home, "home-dir forcing: no inference yet -> the home cwd answers (fresh session classic)");
            // Consumers, inference known: the INFERRED dir answers in EVERY mode — grouping, color
            // key, and every semantic surface follow where the session actually works.
            athome.inferredWorkingDir = L"K:\\source\\Agentmaster";
            for (const auto mode : allModes)
            {
                CHECK(EffectiveWorkingDir(mode, athome) == L"K:\\source\\Agentmaster", "home-dir forcing: effective dir == the INFERRED dir in every mode");
                CHECK(SessionColorKeyDir(mode, athome) == EffectiveWorkingDir(mode, athome), "home-dir forcing: never-drift holds (color key == effective dir)");
            }
            // NormDirKey folding: case / slash / trailing variants of the home dir still force.
            SessionInfo variant = athome;
            std::wstring shouty = home;
            for (auto& c : shouty)
            {
                if (c >= L'a' && c <= L'z')
                {
                    c = static_cast<wchar_t>(c - L'a' + L'A');
                }
            }
            std::wstring slashy = shouty + L"/";
            for (auto& c : slashy)
            {
                if (c == L'\\')
                {
                    c = L'/';
                }
            }
            variant.workingDir = slashy;
            CHECK(SessionInfersWorkingDir(TabColorMode::WorkingDirectory, variant), "home-dir forcing: case/slash/trailing variants of %USERPROFILE% still force (NormDirKey folding)");
            CHECK(EffectiveWorkingDir(TabColorMode::WorkingDirectory, variant) == L"K:\\source\\Agentmaster", "home-dir forcing: the variant-cwd session answers its inferred dir too");
            // A deliberate launch — a SUBfolder of home, or any other dir — never forces: exact-dir
            // match only, so ~/Desktop keeps classic per-cwd semantics outside the Inferred mode.
            SessionInfo sub = athome;
            sub.workingDir = home + L"\\Desktop";
            CHECK(!SessionInfersWorkingDir(TabColorMode::WorkingDirectory, sub), "home-dir forcing: a SUBfolder of home is a deliberate cwd -> no forcing");
            CHECK(EffectiveWorkingDir(TabColorMode::WorkingDirectory, sub) == home + L"\\Desktop", "home-dir forcing: the subfolder session keeps its cwd (dormant inference stays dormant)");
            SessionInfo elsewhere = athome;
            elsewhere.workingDir = L"K:\\repo";
            CHECK(!SessionInfersWorkingDir(TabColorMode::WorkingDirectory, elsewhere), "home-dir forcing: a deliberately-chosen cwd does not force outside the Inferred mode");
            CHECK(SessionInfersWorkingDir(TabColorMode::InferredWorkingDirectory, elsewhere), "home-dir forcing: the Inferred mode still admits every session (the global opt-in)");
        }
    }

    // --- ResolveSessionColorHex: the one read-side resolution every display surface shares ---
    {
        SeedDirColors(0xA11CE5EEull); // deterministic probe orders (no disk write — the seed is in-memory)
        SessionInfo s;
        s.id = L"sid-resolve";
        s.workingDir = L"K:\\repo";
        s.tabColorHex = L"#ABCDEF";
        CHECK(ResolveSessionColorHex(TabColorMode::Individual, s) == L"#ABCDEF", "resolve: Individual -> the session's own persisted color");
        // Dir modes always resolve SOME "#RRGGBB" (persisted dir color, else the AutoDirColorHex
        // preview) — the exact hue depends on this machine's dir-colors.json, so shape-check only.
        const auto wd = ResolveSessionColorHex(TabColorMode::WorkingDirectory, s);
        CHECK(wd.size() == 7 && wd[0] == L'#', "resolve: WorkingDirectory -> a #RRGGBB (persisted or auto preview)");
        SessionInfo bare = s;
        bare.tabColorHex.clear();
        const auto fallback = ResolveSessionColorHex(TabColorMode::Individual, bare);
        CHECK(fallback.size() == 7 && fallback[0] == L'#', "resolve: Individual with NO dealt color falls back to the dir-keyed precedence");
        CHECK(fallback == wd, "resolve: the Individual fallback IS the dir-keyed color (matches the tab until the first deal)");
        // NoColor ("Remove colors"): EMPTY in every state — even with a dealt tabColorHex and a
        // resolvable dir color on record, nothing is read (and, being read-only, nothing dropped):
        // every display surface renders its neutral fallback, matching the uncolored tab.
        CHECK(ResolveSessionColorHex(TabColorMode::NoColor, s).empty(), "resolve: NoColor -> empty even with a persisted session color (kept, not loaded)");
        CHECK(ResolveSessionColorHex(TabColorMode::NoColor, bare).empty(), "resolve: NoColor -> empty for a bare session too (no dir-keyed fallback)");
    }

    // --- The BATCH resolve (SIDE_PANEL.md 2c): ResolveSessionColorHex(mode, s, LoadDirColorIndex()) answers
    //     exactly what the per-session form answers, for every mode — one shared precedence ---
    {
        SeedDirColors(0xA11CE5EEull);
        const std::wstring painted = L"K:\\am-index-test\\painted";
        const std::wstring unpainted = L"K:\\am-index-test\\unpainted";
        const std::wstring inferred = L"K:\\am-index-test\\inferred";
        SetDirColor(painted, std::wstring{ L"#123456" });
        SetDirColor(inferred, std::wstring{ L"#654321" });
        const auto index = LoadDirColorIndex();
        CHECK(index.Find(painted) == std::optional<std::wstring>{ L"#123456" }, "dir color index: a persisted folder's color");
        CHECK(index.Find(L"k:/AM-INDEX-TEST/painted/") == std::optional<std::wstring>{ L"#123456" },
              "dir color index: a case/slash/trailing variant finds the same entry (NormDirKey, as GetDirColor)");
        CHECK(!index.Find(unpainted).has_value(), "dir color index: a folder with no persisted color -> nullopt");
        CHECK(index.Find(painted) == GetDirColor(painted) && index.Find(unpainted) == GetDirColor(unpainted),
              "dir color index: Find agrees with GetDirColor");

        SessionInfo s;
        s.id = L"sid-batch";
        s.workingDir = painted;
        SessionInfo dealt = s;
        dealt.tabColorHex = L"#ABCDEF";
        SessionInfo autoColor = s;
        autoColor.workingDir = unpainted;
        SessionInfo inferring = s;
        inferring.inferredWorkingDir = inferred;
        bool allAgree = true;
        for (const auto mode : { TabColorMode::WorkingDirectory, TabColorMode::Individual, TabColorMode::InferredWorkingDirectory, TabColorMode::NoColor })
        {
            for (const SessionInfo* session : { &s, &dealt, &autoColor, &inferring })
            {
                allAgree = allAgree && ResolveSessionColorHex(mode, *session, index) == ResolveSessionColorHex(mode, *session);
            }
        }
        CHECK(allAgree, "batch resolve: equals the per-session resolve for every mode and session shape");
        CHECK(ResolveSessionColorHex(TabColorMode::WorkingDirectory, s, index) == L"#123456", "batch resolve: a persisted dir color");
        CHECK(ResolveSessionColorHex(TabColorMode::WorkingDirectory, autoColor, index) == AutoDirColorHex(unpainted),
              "batch resolve: no persisted color -> the AutoDirColorHex preview");
        CHECK(ResolveSessionColorHex(TabColorMode::Individual, dealt, index) == L"#ABCDEF", "batch resolve: Individual -> the session's own color");
        CHECK(ResolveSessionColorHex(TabColorMode::InferredWorkingDirectory, inferring, index) == L"#654321",
              "batch resolve: Inferred -> the inferred dir's color");
        CHECK(ResolveSessionColorHex(TabColorMode::NoColor, dealt, index).empty(), "batch resolve: NoColor -> empty");

        // Clean up the scratch profile's dir-colors.json for the tests after this one.
        SetDirColor(painted, std::nullopt);
        SetDirColor(inferred, std::nullopt);
        CHECK(!LoadDirColorIndex().Find(painted).has_value(), "dir color index: a fresh snapshot sees a removed color gone");
    }

    // --- ChooseSessionAutoColor: the per-SESSION deal (Individual mode) ---
    {
        SeedDirColors(0xA11CE5EEull); // the session deal shares the dir-color seed
        using Pairs = std::vector<std::pair<std::wstring, std::wstring>>;

        // Deterministic: the same session id + the same live set -> the same color.
        const auto c1 = ChooseSessionAutoColor(L"11111111-aaaa-bbbb-cccc-000000000001", {}, {});
        CHECK(c1.size() == 7 && c1[0] == L'#', "session deal yields a #RRGGBB palette color");
        CHECK(c1 == ChooseSessionAutoColor(L"11111111-aaaa-bbbb-cccc-000000000001", {}, {}), "session deal deterministic");

        // Collision avoidance: dealing palette-many sessions in turn (each fed back as live) yields
        // all-DISTINCT colors — no two open tabs share a color while palette colors remain.
        const size_t n = 14; // == kAutoPalette size in Persistence.cpp
        Pairs live;
        std::unordered_set<std::wstring> active;
        std::unordered_set<std::wstring> seen;
        bool distinct = true;
        for (size_t i = 0; i < n; ++i)
        {
            const std::wstring sid = L"22222222-aaaa-bbbb-cccc-0000000000" + std::to_wstring(10 + i);
            const auto c = ChooseSessionAutoColor(sid, live, active);
            live.emplace_back(sid, c);
            active.insert(c);
            if (!seen.insert(c).second)
            {
                distinct = false;
            }
        }
        CHECK(distinct && seen.size() == n, "palette-many OPEN sessions get distinct colors (collision-free)");

        // Palette exhausted: the deal resets + reuses but still avoids actively-shown colors when any
        // slack remains; with EVERY color active, reuse is unavoidable but stays a palette color.
        const auto forced = ChooseSessionAutoColor(L"33333333-aaaa-bbbb-cccc-000000000001", live, active);
        CHECK(forced.size() == 7 && forced[0] == L'#', "session deal all-active fallback is still a palette color");
        std::unordered_set<std::wstring> nearlyAll = active;
        nearlyAll.erase(c1); // free exactly one color
        const auto slack = ChooseSessionAutoColor(L"44444444-aaaa-bbbb-cccc-000000000001", live, nearlyAll);
        CHECK(slack == c1, "session deal exhausted-reset picks the one color no open tab is showing");
    }
}

// ---------------------------------------------------------------------------------------------
// Engine window lifecycle (PERSISTENCE.md 13.5 / Correctness Rule #16): the open-at-exit
// manifest's SKIP-EMPTY rule, claim-by-id vs the no-arg front-pop, the reclaimable pool, the
// Manager-only record deletion, and the race-safe Manager-only close reservation. Runs on LOCAL
// Engine instances through the `...In` seams (Engine.h) — NEVER SharedEngine(): its first access
// wires + STARTS the bridge (which would collide with TestBridgeRoundTrip's pipe on the same
// `agentmaster.<pid>` name), the observer, and the scheduler. All disk I/O (windows/<id>.json +
// open-windows.json) lands in the harness's scratch profile (AGENTMASTER_PROFILE — exported by
// run-m5-tests.bat; wmain self-defaults it for a direct exe run).
// ---------------------------------------------------------------------------------------------
void TestEngineWindowLifecycle()
{
    std::wprintf(L"Engine window lifecycle (claim / manifest skip-empty / reclaim / reserve):\n");

    const std::wstring idA = L"__m5eng_a__";
    const std::wstring idB = L"__m5eng_b__";
    const std::wstring idC = L"__m5eng_c__";
    auto wipe = [&] {
        DeleteWindowRecord(idA);
        DeleteWindowRecord(idB);
        DeleteWindowRecord(idC);
    };
    wipe(); // stale residue from a crashed earlier run

    auto mkRec = [](const std::wstring& id, bool withTab) {
        WindowRecord r;
        r.windowId = id;
        r.geometry.hasSize = true;
        r.geometry.width = 800;
        r.geometry.height = 600;
        if (withTab)
        {
            TabEntry t;
            t.kind = TabKind::Claude;
            t.sessionId = L"conv-" + id;
            r.tabs.push_back(t);
        }
        return r;
    };
    auto has = [](const std::vector<std::wstring>& v, const std::wstring& id) {
        for (const auto& x : v)
        {
            if (x == id)
            {
                return true;
            }
        }
        return false;
    };

    // A + B carry a tab ref (content-full); C held only the pinned Manager tab (no tab refs).
    SaveWindowRecord(mkRec(idA, true));
    SaveWindowRecord(mkRec(idB, true));
    SaveWindowRecord(mkRec(idC, false));

    // --- claim-by-id draws from the startup pool exactly once; unknown/empty ids miss ---
    {
        Engine e;
        auto a = ClaimWindowRecordIn(e, idA);
        CHECK(a && a->windowId == idA && a->tabs.size() == 1, "claim by id returns the saved record");
        CHECK(!ClaimWindowRecordIn(e, idA).has_value(), "second claim of the same id misses (single owner)");
        CHECK(!ClaimWindowRecordIn(e, L"__m5eng_none__").has_value(), "unknown id misses (window mints fresh)");
        CHECK(!ClaimWindowRecordIn(e, L"").has_value(), "empty id misses");
    }

    // --- the open-at-exit manifest: register writes the live set, unregister prunes a closed
    //     window, and SKIP-EMPTY preserves the final snapshot (Rule #16's "closed slowly" rule) ---
    {
        Engine e;
        RegisterLiveWindowIn(e, idA);
        RegisterLiveWindowIn(e, idB);
        auto m = LoadOpenWindows();
        CHECK(has(m, idA) && has(m, idB), "manifest carries both live windows");
        CHECK(LiveWindowIdsIn(e).size() == 2, "live-id snapshot has both");
        UnregisterLiveWindowIn(e, idA);
        m = LoadOpenWindows();
        CHECK(!has(m, idA) && has(m, idB), "a closed window is pruned from the manifest (not re-offered)");
        UnregisterLiveWindowIn(e, idB); // would EMPTY the manifest
        m = LoadOpenWindows();
        CHECK(has(m, idB), "skip-empty: the LAST unregister keeps the final open-at-exit snapshot");
    }

    // --- the restoring-windows count behind the Telegram bot's start-up hold (MESSAGING.md §21.4): a window
    //     counts from its registration until its first-layout restore is reported done; a close mid-restore
    //     drops it too; an unknown id and a second "done" change nothing ---
    {
        Engine e;
        CHECK(WindowsStillRestoringIn(e) == 0, "no window registered: nothing restoring");
        RegisterLiveWindowIn(e, idA);
        RegisterLiveWindowIn(e, idB);
        CHECK(WindowsStillRestoringIn(e) == 2, "two registered windows are both restoring until they say otherwise");
        NoteWindowRestoreDoneIn(e, idA);
        CHECK(WindowsStillRestoringIn(e) == 1, "a window's restore-done leaves the count to the other");
        NoteWindowRestoreDoneIn(e, idA);
        NoteWindowRestoreDoneIn(e, L"__m5eng_never_registered__");
        NoteWindowRestoreDoneIn(e, L"");
        CHECK(WindowsStillRestoringIn(e) == 1, "a repeated / unknown / empty restore-done changes nothing");
        UnregisterLiveWindowIn(e, idB); // closed before its restore ended
        CHECK(WindowsStillRestoringIn(e) == 0, "a window closed mid-restore no longer counts (no hold forever)");
        UnregisterLiveWindowIn(e, idA);
    }

    // --- the reclaimable pool: a claimed-then-closed record re-claims BY ID (real id + lens);
    //     the no-arg front-pop NEVER draws from it (a plain "+ new window" must not adopt a
    //     closed window's layout); a double teardown pools exactly ONE copy ---
    {
        Engine e;
        auto a = ClaimWindowRecordIn(e, idA); // startup-pool claim (loads windows/*.json once)
        CHECK(a.has_value(), "reclaim scenario: startup claim");
        RegisterLiveWindowIn(e, idA);
        RegisterLiveWindowIn(e, idB);
        UnregisterLiveWindowIn(e, idA); // A closes mid-session -> its record returns to the pool
        auto a2 = ClaimWindowRecordIn(e, idA);
        CHECK(a2 && a2->windowId == idA, "closed-this-session record re-claims by id (recover-button path)");
        UnregisterLiveWindowIn(e, idA); // back to the pool...
        UnregisterLiveWindowIn(e, idA); // ...and a double teardown must not stack a second copy
        while (ClaimWindowRecordIn(e).has_value())
        {
            // drain the startup pool (front-pop) so only the reclaimable pool remains
        }
        CHECK(!ClaimWindowRecordIn(e).has_value(), "front-pop never draws from the reclaimable pool");
        CHECK(ClaimWindowRecordIn(e, idA).has_value(), "...but the by-id claim finds the closed record");
        CHECK(!ClaimWindowRecordIn(e, idA).has_value(), "dedup: the double teardown pooled exactly one copy");
    }

    // --- Manager-only record deletion: a MID-SESSION-closed window whose record has NO tab refs
    //     is deleted from disk (reopening it reconstructs "+ new window" = noise); the LAST window
    //     out KEEPS its record — the open-at-exit geometry snapshot the next launch claims ---
    {
        Engine e;
        RegisterLiveWindowIn(e, idB);
        RegisterLiveWindowIn(e, idC);
        UnregisterLiveWindowIn(e, idC); // C: no tabs + another window remains -> record deleted
        CHECK(!LoadWindowRecord(idC).has_value(), "mid-session-closed Manager-only record is deleted from disk");
        UnregisterLiveWindowIn(e, idB); // B: last one out (live set empties) -> record kept
        CHECK(LoadWindowRecord(idB).has_value(), "the LAST window out keeps its record (open-at-exit snapshot)");
    }

    // --- RecoverableWindows = on-disk records − live − content-less, each indexed by its
    //     CANONICAL LoadWindowRecords position (the `-s <idx>` the reopen dispatch uses) ---
    {
        Engine e;
        SaveWindowRecord(mkRec(idC, false)); // re-seed the Manager-only record
        RegisterLiveWindowIn(e, idB); // B is open
        const auto rec = RecoverableWindowsIn(e);
        bool offersA = false, offersB = false, offersC = false;
        int idxA = -1;
        for (const auto& r : rec)
        {
            if (r.record.windowId == idA)
            {
                offersA = true;
                idxA = r.index;
            }
            offersB = offersB || r.record.windowId == idB;
            offersC = offersC || r.record.windowId == idC;
        }
        CHECK(offersA, "recoverable: a not-open, content-full record is offered");
        CHECK(!offersB, "recoverable: a live window is never offered");
        CHECK(!offersC, "recoverable: a Manager-only (no-tabs) record is never offered");
        const auto all = LoadWindowRecords();
        int want = -1;
        for (int i = 0; i < static_cast<int>(all.size()); ++i)
        {
            if (all[i].windowId == idA)
            {
                want = i;
            }
        }
        CHECK(want >= 0 && idxA == want, "recoverable index == canonical LoadWindowRecords position (-s <idx>)");
    }

    // --- ReserveManagerOnlyClose: N windows emptying at once can never ALL close — the last
    //     effective window stays (remaining==1), and a completed close clears its reservation ---
    {
        Engine e;
        RegisterLiveWindowIn(e, idA);
        RegisterLiveWindowIn(e, idB);
        RegisterLiveWindowIn(e, idC);
        CHECK(ReserveManagerOnlyCloseIn(e, idA), "reserve: 1st of 3 may close");
        CHECK(ReserveManagerOnlyCloseIn(e, idB), "reserve: 2nd of 3 may close (one would remain)");
        CHECK(!ReserveManagerOnlyCloseIn(e, idC), "reserve: the last effective window must STAY");
        UnregisterLiveWindowIn(e, idA); // the close completes -> its reservation clears with it
        CHECK(!ReserveManagerOnlyCloseIn(e, idC), "reserve: still last-effective after A finished closing");
        UnregisterLiveWindowIn(e, idB);
        CHECK(!ReserveManagerOnlyCloseIn(e, idC), "reserve: a lone window can never reserve");
        CHECK(!ReserveManagerOnlyCloseIn(e, L""), "reserve: empty id refused");
    }

    wipe(); // leave no records behind (the scratch profile is wiped per bat run anyway)
}

// Agentmaster: the ui-stall ESCALATION decision (Engine.h's escalation block — the 2026-08-22
// release freeze: XAML's CoreMessaging dispatch latched dead under machine-wide commit exhaustion
// while the Win32 pump stayed alive, so every window ate no clicks for 18+ minutes with the engine
// lanes running). The ladder is a pure function over pass-stamped clocks; these checks pin its
// gates — most importantly the ones that must NEVER fire: wake-from-sleep, pump-dead stalls, a
// half-alive process, the settings veto, and the once-per-process latch.
void TestUiStallEscalation()
{
    std::wprintf(L"UI-stall escalation (rescue/restart ladder):\n");
    const uint64_t t0 = 1000000; // arbitrary tick base

    // Below the declare threshold — never escalated, whatever the ladder state claims.
    {
        UiStallEscalation e;
        e.firstObservedMs = t0;
        e.rescueAttempts = kUiStallRestartMinRescues;
        e.lastPumpAlive = true;
        CHECK(DecideUiStallAction(t0 + kUiStallRestartAfterMs, kUiStallDeclareMs - 1, e, true, true, false) == UiStallAction::None,
              "ui-stall: below the declare threshold never escalates");
    }
    // A stall no checker pass has OBSERVED yet (firstObservedMs == 0) — the pass stamps first.
    {
        UiStallEscalation e;
        CHECK(DecideUiStallAction(t0, 10 * 60 * 1000, e, true, true, false) == UiStallAction::None,
              "ui-stall: an unobserved stall never escalates (the pass stamps the clock first)");
    }
    // Wake-from-sleep safety: GetTickCount64 counts through standby, so the beat's age (quiet) can
    // be huge the instant the machine wakes — but the OBSERVED span is zero, and the revived
    // dispatcher's next beat clears the stall before the ladder can move.
    {
        UiStallEscalation e;
        e.firstObservedMs = t0;
        CHECK(DecideUiStallAction(t0, 45 * 60 * 1000, e, true, true, false) == UiStallAction::None,
              "ui-stall: wake-from-sleep (huge quiet, zero observed) never escalates");
    }
    // First rescue at 45s observed; not a second earlier.
    {
        UiStallEscalation e;
        e.firstObservedMs = t0;
        CHECK(DecideUiStallAction(t0 + kUiStallRescueAfterMs - 1000, kUiStallRescueAfterMs, e, true, true, false) == UiStallAction::None,
              "ui-stall: below 45s observed holds");
        CHECK(DecideUiStallAction(t0 + kUiStallRescueAfterMs, kUiStallRescueAfterMs, e, true, true, false) == UiStallAction::Rescue,
              "ui-stall: first rescue at 45s observed");
    }
    // Rescue retries respect the 30s spacing (a slow/failed rescue can never hot-loop).
    {
        UiStallEscalation e;
        e.firstObservedMs = t0;
        e.lastRescueMs = t0 + kUiStallRescueAfterMs;
        e.rescueAttempts = 1;
        const uint64_t early = e.lastRescueMs + kUiStallRescueRetryMs - 1000;
        const uint64_t due = e.lastRescueMs + kUiStallRescueRetryMs;
        CHECK(DecideUiStallAction(early, early - t0, e, true, true, false) == UiStallAction::None,
              "ui-stall: rescue retry respects the 30s spacing");
        CHECK(DecideUiStallAction(due, due - t0, e, true, true, false) == UiStallAction::Rescue,
              "ui-stall: rescue retries once the spacing elapses");
    }
    // The restart bar — and every one of its gates vetoing individually.
    {
        UiStallEscalation e;
        e.firstObservedMs = t0;
        e.rescueAttempts = kUiStallRestartMinRescues;
        e.lastPumpAlive = true;
        e.lastRescueMs = t0 + kUiStallRestartAfterMs - 5000; // recent — Rescue's spacing wouldn't fire here anyway
        const uint64_t now = t0 + kUiStallRestartAfterMs;
        CHECK(DecideUiStallAction(now, now - t0, e, true, true, false) == UiStallAction::Restart,
              "ui-stall: restart fires when every gate is met");
        CHECK(DecideUiStallAction(now - 1000, now - 1000 - t0, e, true, true, false) != UiStallAction::Restart,
              "ui-stall: under 180s observed never restarts");
        UiStallEscalation few = e;
        few.rescueAttempts = kUiStallRestartMinRescues - 1;
        CHECK(DecideUiStallAction(now, now - t0, few, true, true, false) != UiStallAction::Restart,
              "ui-stall: fewer than the minimum rescues never restarts");
        UiStallEscalation dead = e;
        dead.lastPumpAlive = false;
        CHECK(DecideUiStallAction(now, now - t0, dead, true, true, false) != UiStallAction::Restart,
              "ui-stall: a pump-DEAD stall (a blocked UI thread, not the dispatch wedge) never restarts");
        CHECK(DecideUiStallAction(now, now - t0, e, false, true, false) != UiStallAction::Restart,
              "ui-stall: a half-alive process (not every window stalled) never restarts");
        CHECK(DecideUiStallAction(now, now - t0, e, true, false, false) != UiStallAction::Restart,
              "ui-stall: uiStallAutoRestart OFF never restarts");
        CHECK(DecideUiStallAction(now, now - t0, e, true, true, true) != UiStallAction::Restart,
              "ui-stall: the once-per-process latch never restarts twice");
    }
    // A restart-vetoed stall keeps RESCUING on the retry cadence — the ladder degrades, it never
    // goes idle (the drain attempts are themselves the recovery lever).
    {
        UiStallEscalation e;
        e.firstObservedMs = t0;
        e.rescueAttempts = kUiStallRestartMinRescues;
        e.lastPumpAlive = false; // pump-dead — restart permanently vetoed
        e.lastRescueMs = t0 + 100 * 1000;
        const uint64_t now = e.lastRescueMs + kUiStallRescueRetryMs;
        CHECK(DecideUiStallAction(now, now - t0, e, true, true, false) == UiStallAction::Rescue,
              "ui-stall: a restart-vetoed stall keeps rescuing on the retry cadence");
    }
    // The LIMP guard: a drain can force-pump the queued beats ("recovered") while delivery stays
    // latched — each such recovery resets the per-episode ladder, so repeated drain-assisted
    // recoveries inside the window must cross the restart bar on their own.
    {
        UiStallEpisodeHistory h;
        CHECK(NoteUiStallRescuedRecovery(h, t0) == false && h.rescuedRecoveries == 1 && h.firstMs == t0,
              "ui-stall limp: the first drain-assisted recovery opens the window at 1");
        CHECK(NoteUiStallRescuedRecovery(h, t0 + 90 * 1000) == false && h.rescuedRecoveries == 2,
              "ui-stall limp: the second inside the window accumulates");
        CHECK(NoteUiStallRescuedRecovery(h, t0 + 180 * 1000) == true && h.rescuedRecoveries == kUiStallMaxRescuedEpisodes,
              "ui-stall limp: the third inside the window crosses the restart bar");
        // Outside the window the counting RESTARTS — sparse recoveries never accumulate to a restart.
        UiStallEpisodeHistory sparse;
        NoteUiStallRescuedRecovery(sparse, t0);
        NoteUiStallRescuedRecovery(sparse, t0 + 5 * 60 * 1000);
        CHECK(NoteUiStallRescuedRecovery(sparse, t0 + 5 * 60 * 1000 + kUiStallEpisodeWindowMs + 1) == false && sparse.rescuedRecoveries == 1,
              "ui-stall limp: a recovery outside the window re-opens the count at 1");
        // A rewound clock (nowMs < firstMs) resets instead of underflowing.
        UiStallEpisodeHistory rewound;
        rewound.firstMs = t0 + 1000;
        rewound.rescuedRecoveries = 2;
        CHECK(NoteUiStallRescuedRecovery(rewound, t0) == false && rewound.rescuedRecoveries == 1 && rewound.firstMs == t0,
              "ui-stall limp: a rewound clock resets the window instead of underflowing");
    }
}

// Agentmaster (UI_THREAD.md §19, LOGGING.md "[ui-latency]"): the latency monitor's pure tally (UiLatency.h). The monitor
// thread itself only sends WM_NULL and times it; WHAT reaches hooks.log is decided here, so these checks pin it: a quiet
// minute writes nothing, a minute with stalls writes ONE summary at the check that closes it (counts, the sum, the
// longest, each stall with its seconds before the line), a wait of 1 s or more also writes its own line at once (capped
// per minute), a timed-out check reads "<timeout>+", the list is capped with "+N more", and a clock that goes backwards
// closes the window without negative numbers. The clock is a plain counter: the tally never reads time itself.
void TestUiLatencyTally()
{
    std::wprintf(L"UI latency tally (UI_THREAD.md 19, LOGGING.md [ui-latency]):\n");

    // A quiet minute: 1,200 prompt answers every 50 ms, then the closing check — not one line.
    {
        UiLatencyTally quiet{ L"UI thread 7" };
        size_t lines = 0;
        int64_t t = 1000;
        for (int i = 0; i < 1200; ++i, t += 50)
        {
            lines += quiet.Note(2, t, false).size();
        }
        lines += quiet.Note(3, 1000 + kUiLatencyWindowMs, false).size();
        CHECK(lines == 0, "ui-latency: a minute with no wait of 100 ms or more writes no line, its closing check included");
        CHECK(quiet.Checks() == 1 && quiet.Stalls() == 0, "ui-latency: the closing check opens the next window and is counted in it");
    }

    // A minute with stalls: the exact summary line at the closing check, and nothing before it.
    {
        UiLatencyTally tally{ L"UI thread 7" };
        size_t early = 0;
        early += tally.Note(2, 0, false).size(); // opens the window at 0
        early += tally.Note(104, 7900, false).size();
        early += tally.Note(166, 15900, false).size();
        early += tally.Note(300, 23900, false).size();
        early += tally.Note(121, 31900, false).size();
        early += tally.Note(3, 59999, false).size(); // still inside the window (59,999 < 60,000)
        CHECK(early == 0, "ui-latency: stalls under 1 s write nothing until the window closes");
        CHECK(tally.Checks() == 6 && tally.Stalls() == 4, "ui-latency: every check counts; 4 of them waited 100 ms or more");
        const auto closing = tally.Note(2, 60000, false);
        CHECK(closing.size() == 1, "ui-latency: the check that closes a window with stalls writes exactly one line");
        CHECK(closing.size() == 1 &&
                  closing[0] == L"[ui-latency] UI thread 7, the last 60 s: input waited 100 ms or more 4 times (250 ms or more: 1, 1 s or more: 0), "
                                L"0.7 s in all, the longest 300 ms; each wait in ms @ seconds before this line: 104@52.1 166@44.1 300@36.1 121@28.1; "
                                L"6 checks\n",
              "ui-latency: the summary line, word for word (counts, the sum, the longest, each stall's seconds before the line)");
        CHECK(tally.Checks() == 1 && tally.Stalls() == 0, "ui-latency: a new window opens at the closing check");
    }

    // A wait of 1 s or more writes its own line at once; a single stall reads "1 time".
    {
        UiLatencyTally tally{ L"UI thread 7" };
        (void)tally.Note(2, 0, false);
        const auto longOne = tally.Note(1842, 5000, false);
        CHECK(longOne.size() == 1 && longOne[0] == L"[ui-latency] UI thread 7 kept input waiting 1842 ms (answered just now)\n",
              "ui-latency: a wait of 1 s or more writes its own line at once");
        const auto closing = tally.Note(2, 60000, false);
        CHECK(closing.size() == 1 && closing[0].find(L"input waited 100 ms or more 1 time (250 ms or more: 1, 1 s or more: 1)") != std::wstring::npos &&
                  closing[0].find(L"the longest 1842 ms") != std::wstring::npos && closing[0].find(L" 1842@55.0;") != std::wstring::npos,
              "ui-latency: one stall reads \"1 time\", and the long one is in the summary too");
    }

    // A timed-out check: its own line names the timeout; the summary writes it "<timeout>+".
    {
        UiLatencyTally tally{ L"UI thread 7" };
        (void)tally.Note(2, 0, false);
        const auto timedOut = tally.Note(kUiLatencyCheckTimeoutMs, 20000, true);
        CHECK(timedOut.size() == 1 &&
                  timedOut[0] == L"[ui-latency] UI thread 7 did not answer for 10000 ms or more; past 20 s the [ui-stall] watchdog takes over\n",
              "ui-latency: a timed-out check's own line");
        const auto closing = tally.Note(2, 60000, false);
        CHECK(closing.size() == 1 && closing[0].find(L"the longest 10000+ ms") != std::wstring::npos &&
                  closing[0].find(L" 10000+@40.0;") != std::wstring::npos && closing[0].find(L"10.0 s in all") != std::wstring::npos,
              "ui-latency: the summary writes a timed-out wait as \"10000+\" (at least that long)");
    }

    // The caps: at most kUiLatencyLongLinesPerWindow long-stall lines per window, at most kUiLatencyListedStalls listed.
    {
        UiLatencyTally tally{ L"T" };
        (void)tally.Note(1, 0, false);
        size_t longLines = 0;
        for (int i = 1; i <= 15; ++i)
        {
            longLines += tally.Note(1500, i * 1000, false).size();
        }
        CHECK(longLines == static_cast<size_t>(kUiLatencyLongLinesPerWindow), "ui-latency: a window writes at most 10 long-stall lines");
        const auto closing = tally.Note(1, 60000, false);
        CHECK(closing.size() == 1 && closing[0].find(L"15 times (250 ms or more: 15, 1 s or more: 15), 22.5 s in all") != std::wstring::npos,
              "ui-latency: the summary still counts and sums every stall past the line cap");
        CHECK(closing.size() == 1 && closing[0].find(L" 1500@59.0 ") != std::wstring::npos && closing[0].find(L" 1500@48.0 +3 more; 16 checks\n") != std::wstring::npos,
              "ui-latency: the first 12 stalls are listed, the rest counted as \"+N more\"");
    }

    // A clock that goes backwards closes the window; no negative span or offset is written.
    {
        UiLatencyTally tally{ L"B" };
        (void)tally.Note(1, 100000, false);
        (void)tally.Note(200, 100100, false);
        const auto back = tally.Note(1, 50000, false);
        CHECK(back.size() == 1 && back[0].find(L"[ui-latency] B, the last 0 s: input waited 100 ms or more 1 time") == 0 &&
                  back[0].find(L" 200@0.0;") != std::wstring::npos,
              "ui-latency: a clock that went back closes the window, written with 0 s, never a negative number");
    }

    // A window's summary and the closing check's own long line come in that order, from one check.
    {
        UiLatencyTally tally{ L"T" };
        (void)tally.Note(1, 0, false);
        (void)tally.Note(150, 1000, false);
        const auto both = tally.Note(2500, 61000, false);
        CHECK(both.size() == 2 && both[0].find(L"[ui-latency] T, the last 61 s: input waited 100 ms or more 1 time") == 0 &&
                  both[1] == L"[ui-latency] T kept input waiting 2500 ms (answered just now)\n",
              "ui-latency: the closed window's summary first, then the closing check's own long-stall line");
        CHECK(tally.Stalls() == 1 && tally.Checks() == 1, "ui-latency: the closing long stall belongs to the new window");
    }
}

// Agentmaster (PERSISTENCE.md "Unreadable state files", 2026-10-26): every loader fails OPEN — a state file that cannot
// be read or parsed loads as "nothing saved" — and the 2026-10-26 report of a profile that looked "reset" after an install
// is where that leads at startup: an empty fleet re-homes no tab, Manager-only windows delete their records, and the next
// save writes the empty fleet over sessions.json. This proves the layers that stop the loss: the JSON reader (a BOM is
// skipped; a NUL-filled or garbage root and a non-finite token no longer read as "the number 0" or sink the whole
// document), the state-file reader (missing vs unreadable, the retries, the quiet window), the guard before every replace
// (an unreadable file is not replaced, an unparseable one is kept aside first, a file the startup read could not use is
// kept whatever it holds), the startup fleet read with its recovery snapshot, and the session store's read-modify-write.
// Every disk case runs in a scratch profile (AGENTMASTER_PROFILE), never the live one.
void TestUnreadableStateFiles()
{
    std::wprintf(L"Unreadable state files (JSON reader, state-file reader, replace guard, startup snapshot, store RMW):\n");

    // Raw bytes in and out: the cases ARE byte patterns (a BOM, NULs, a torn write), so no text API may touch them.
    const auto writeBytes = [](const std::wstring& path, const std::string& bytes) {
        std::ofstream f(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto readBytes = [](const std::wstring& path) {
        std::ifstream f(std::filesystem::path{ path }, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    // The copies the guard kept of `leaf` in `dir` ("<leaf>.could-not-read-<stamp>[-n]"), in name order.
    const auto keptCopies = [](const std::wstring& dir, const std::wstring& leaf) {
        std::vector<std::wstring> out;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator{ std::filesystem::path{ dir }, ec })
        {
            const std::wstring name = e.path().filename().wstring();
            if (name.rfind(leaf + L".could-not-read-", 0) == 0)
            {
                out.push_back(e.path().wstring());
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    // UTF-16 -> UTF-8, for planting a serialized document as its real bytes.
    const auto utf8 = [](const std::wstring& w) {
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
        if (n > 0)
        {
            ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
        }
        return out;
    };
    // A scratch folder for one block, removed when the block ends. AgentmasterStateDir() is resolved ONCE per process (the
    // harness's own scratch profile), so these blocks never redirect it: they pass folders to the `...In` seams and drive
    // the guard on paths of their own. The guard's memory is reset on entry and exit, since the other tests write files
    // through it too.
    struct ScratchDir
    {
        std::wstring dir;
        explicit ScratchDir(const wchar_t* tag)
        {
            wchar_t tmp[MAX_PATH]{};
            ::GetTempPathW(MAX_PATH, tmp);
            dir = std::wstring{ tmp } + tag + NewSessionId();
            std::filesystem::create_directories(std::filesystem::path{ dir });
            ResetStateFileGuardForTests();
        }
        ~ScratchDir()
        {
            ResetStateFileGuardForTests();
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
        }
    };

    // ---- the JSON reader ----
    {
        const auto bom = json::Parse(std::wstring(1, static_cast<wchar_t>(0xFEFF)) + L"{\"sessions\":[{\"id\":\"a\"}]}");
        CHECK(bom && bom->type == json::Value::Type::Obj && bom->Find(L"sessions") && bom->Find(L"sessions")->arr.size() == 1,
              "json: a leading BOM is skipped (a BOM'd sessions.json used to parse as the number 0 = an empty fleet)");
        CHECK(!json::Parse(std::wstring(64, L'\0')), "json: a NUL-filled file (what a power loss can leave) is a failed parse, not the number 0");
        CHECK(!json::Parse(L"hello") && !json::Parse(L"}") && !json::Parse(L"#x"), "json: a root that starts with no value is a failed parse");
        CHECK(!json::Parse(L"") && !json::Parse(L"   "), "json: empty and blank text still fail");
        CHECK(!json::Parse(L"{\"a\":x}") && !json::Parse(L"[1,?]"), "json: an unknown value inside an object or array still fails (unchanged)");
        const auto nums = json::Parse(L"[-5, 0, 3.25, 1e3, -0.5, 12345678901234]");
        CHECK(nums && nums->arr.size() == 6 && nums->arr[0].num == -5 && nums->arr[2].num == 3.25 && nums->arr[3].num == 1000 && nums->arr[4].num == -0.5 &&
                  nums->arr[5].AsI64() == 12345678901234LL,
              "json: ordinary numbers parse as before");
        const auto lits = json::Parse(L"{\"t\":true,\"f\":false,\"n\":null}");
        CHECK(lits && lits->BoolAt(L"t") && !lits->BoolAt(L"f", true) && lits->Find(L"n")->type == json::Value::Type::Null, "json: true / false / null unchanged");
        // Non-finite tokens — what Dump wrote for a NaN or an infinity until 2026-10-26 (MSVC's "%g"), and Python's
        // spellings — read as null: the field takes its default, and the rest of the document survives.
        const auto nf = json::Parse(L"{\"a\":nan,\"b\":-nan(ind),\"c\":inf,\"d\":-inf,\"e\":NaN,\"f\":Infinity,\"g\":-Infinity,\"h\":nan(snan),\"k\":7}");
        CHECK(nf && nf->members.size() == 9, "json: a document holding non-finite tokens parses whole (one used to sink the whole file)");
        bool allNull = static_cast<bool>(nf);
        for (const wchar_t* key : { L"a", L"b", L"c", L"d", L"e", L"f", L"g", L"h" })
        {
            const auto* m = nf ? nf->Find(key) : nullptr;
            allNull = allNull && m && m->type == json::Value::Type::Null;
        }
        CHECK(allNull, "json: nan, -nan(ind), inf, -inf, NaN, Infinity, -Infinity and nan(snan) each read as null");
        CHECK(nf && nf->NumAt(L"a", 0.25) == 0.25 && nf->NumAt(L"k", 0) == 7, "json: a null field takes the reader's default; the next field is intact");
        CHECK(!json::Parse(L"{\"a\":nanx}") && !json::Parse(L"{\"a\":infinite}"), "json: a word that only starts like one is still garbage");
        // Dump never writes them again.
        json::Value o = json::Value::MkObj();
        o.Set(L"n", json::Value::MkNum(std::nan("")));
        o.Set(L"i", json::Value::MkNum(-HUGE_VAL));
        o.Set(L"k", json::Value::MkNum(2));
        const std::wstring dumped = json::Dump(o);
        CHECK(dumped == L"{\"n\":null,\"i\":null,\"k\":2}", "json: Dump writes null for NaN and infinity (JSON has neither)");
        CHECK(json::Parse(dumped).has_value(), "json: what Dump writes always parses back");
    }

    // ---- the state-file reader ----
    {
        ScratchDir sp(L"am-unreadable-read-");
        const std::wstring p = sp.dir + L"\\x.json";
        CHECK(ReadStateFileUtf8(p).status == StateFileStatus::Missing, "read: a missing file is Missing (not Unreadable)");
        CHECK(ReadStateFileUtf8(sp.dir + L"\\no-such-folder\\x.json").status == StateFileStatus::Missing, "read: a missing folder is Missing too");
        writeBytes(p, "\xEF\xBB\xBF{\"a\":1}");
        const auto r = ReadStateFileUtf8(p);
        CHECK(r.status == StateFileStatus::Read && r.text == L"{\"a\":1}", "read: the text, the UTF-8 BOM dropped");
        writeBytes(p, "");
        CHECK(ReadStateFileUtf8(p).status == StateFileStatus::Read && ReadStateFileUtf8(p).text.empty(), "read: an empty file is Read (empty), not Missing");
        writeBytes(p, "{\"a\":1}");
        // Another program holding the file with no sharing.
        const HANDLE lock = ::CreateFileW(p.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(lock != INVALID_HANDLE_VALUE, "read: (setup) the file is held with no sharing");
        const uint64_t t0 = ::GetTickCount64();
        const auto locked = ReadStateFileUtf8(p, 200);
        const uint64_t took = ::GetTickCount64() - t0;
        CHECK(locked.status == StateFileStatus::Unreadable && locked.error == ERROR_SHARING_VIOLATION && locked.text.empty(),
              "read: a file held with no sharing is Unreadable (sharing violation) - never Missing, never an empty Read");
        CHECK(took >= 150, "read: a sharing violation is retried for the budget");
        const uint64_t t1 = ::GetTickCount64();
        const auto again = ReadStateFileUtf8(p, 3000);
        CHECK(again.status == StateFileStatus::Unreadable && ::GetTickCount64() - t1 < 1500,
              "read: inside the quiet window a still-unreadable file costs one attempt, not the whole budget again");
        // A lock that ends while the reader waits: the retry gets the text.
        ResetStateFileGuardForTests(); // out of the quiet window
        std::thread releaser([lock]() {
            ::Sleep(150);
            ::CloseHandle(lock);
        });
        const auto waited = ReadStateFileUtf8(p, 3000);
        releaser.join();
        CHECK(waited.status == StateFileStatus::Read && waited.text == L"{\"a\":1}", "read: a lock that ends inside the budget is ridden out");
    }

    // ---- the guard before every replace: its rules, on a scratch file, through the sequence every writer runs around its
    //      atomic replace (PrepareStateFileReplace -> write -> MarkStateFileSafeToReplace) ----
    {
        ScratchDir sd(L"am-unreadable-guard-");
        const std::wstring f = sd.dir + L"\\state.json";
        // What WriteAllUtf8 and SessionStore's AtomicWriteUtf8 do; "ours" writes are long, so an outside write of another
        // length can never share their stamp.
        const auto guardedWrite = [&](const std::string& bytes) {
            if (!PrepareStateFileReplace(f))
            {
                return false;
            }
            writeBytes(f, bytes);
            MarkStateFileSafeToReplace(f);
            return true;
        };
        const std::string ours1 = "{\"version\":1,\"settings\":{\"maxTags\":9,\"note\":\"written by this process (1)\"}}";
        const std::string ours2 = "{\"version\":1,\"settings\":{\"maxTags\":9,\"note\":\"written by this process (two)\"}}";
        CHECK(guardedWrite(ours1) && keptCopies(sd.dir, L"state.json").empty(), "guard: a first write (no file yet) has nothing to check or keep");
        CHECK(guardedWrite(ours2) && keptCopies(sd.dir, L"state.json").empty(), "guard: a file this process wrote is replaced without a copy (the stamp's fast path)");
        const std::string torn = "{\"version\":1,\"settings\":{\"maxTags\":7";
        writeBytes(f, torn); // someone else: a torn write
        CHECK(guardedWrite(ours1), "guard: a write over a file that does not parse goes through...");
        auto copies = keptCopies(sd.dir, L"state.json");
        CHECK(copies.size() == 1 && readBytes(copies[0]) == torn && readBytes(f) == ours1, "guard: ...after its bytes were kept aside, byte for byte");
        writeBytes(f, "garbage!");
        CHECK(guardedWrite(ours2) && keptCopies(sd.dir, L"state.json").size() == 2, "guard: a file someone else broke after our write is judged again (and kept)");
        writeBytes(f, "{\"version\":1,\"settings\":{}}");
        CHECK(guardedWrite(ours1) && keptCopies(sd.dir, L"state.json").size() == 2, "guard: a file someone else changed but that parses is replaced without a copy");
        writeBytes(f, "  \r\n");
        CHECK(guardedWrite(ours2) && keptCopies(sd.dir, L"state.json").size() == 2, "guard: a blank file has nothing to keep");
        // Unreadable: refused, and the file keeps its bytes.
        const std::string held = "{\"version\":1,\"settings\":{\"maxTags\":3}}";
        writeBytes(f, held);
        const HANDLE lock = ::CreateFileW(f.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(!PrepareStateFileReplace(f), "guard: a file that cannot be read is NOT to be replaced (its bytes could be neither checked nor kept)");
        ::CloseHandle(lock);
        CHECK(readBytes(f) == held && keptCopies(sd.dir, L"state.json").size() == 2, "guard: ...it keeps its bytes, and no copy pretends to hold it");
        ResetStateFileGuardForTests(); // out of the lock's quiet window
        CHECK(guardedWrite(ours1) && readBytes(f) == ours1, "guard: once it can be read again, the write goes through");
        // Keep-before-replace: a file a loader could not use is kept even when it parses by the time of the write.
        MarkStateFileKeepBeforeReplace(f);
        CHECK(guardedWrite(ours2), "guard: (a write after a keep mark)");
        copies = keptCopies(sd.dir, L"state.json");
        CHECK(copies.size() == 3 && readBytes(copies.back()) == ours1, "guard: a keep-before-replace file is kept although it parses (what replaces it did not come from it)");
        CHECK(guardedWrite(ours1) && keptCopies(sd.dir, L"state.json").size() == 3, "guard: ...once");
        // A file that vanished is simply a first write again.
        std::filesystem::remove(std::filesystem::path{ f });
        CHECK(PrepareStateFileReplace(f), "guard: a missing file may be written");
        // The copies end in no ".json", so a "*.json" scan never reads one as live state.
        bool noJsonCopy = true;
        for (const auto& c : keptCopies(sd.dir, L"state.json"))
        {
            noJsonCopy = noJsonCopy && std::filesystem::path{ c }.extension() != L".json";
        }
        CHECK(noJsonCopy, "guard: a kept copy's name does not end in .json");
    }

    // ---- the guard inside the real saver: SaveAppSettings -> WriteAllUtf8, in the harness's own profile (its
    //      settings.json is put back afterwards, byte for byte, for the tests that follow) ----
    {
        ResetStateFileGuardForTests();
        const std::wstring profile = AgentmasterStateDir();
        const std::wstring settingsPath = profile + L"\\settings.json";
        const bool had = std::filesystem::exists(std::filesystem::path{ settingsPath });
        const std::string before = had ? readBytes(settingsPath) : std::string{};
        const auto copiesBefore = keptCopies(profile, L"settings.json");
        const std::string torn = "{\"version\":1,\"settings\":{\"maxTags\":7";
        writeBytes(settingsPath, torn);
        CHECK(LoadAppSettings().maxTags == AppSettings{}.maxTags, "save: (setup) a torn settings.json reads as all defaults");
        AppSettings s;
        s.maxTags = 9;
        SaveAppSettings(s);
        const auto copiesAfter = keptCopies(profile, L"settings.json");
        std::vector<std::wstring> made;
        for (const auto& c : copiesAfter)
        {
            if (std::find(copiesBefore.begin(), copiesBefore.end(), c) == copiesBefore.end())
            {
                made.push_back(c);
            }
        }
        CHECK(made.size() == 1 && readBytes(made[0]) == torn, "save: SaveAppSettings keeps a torn settings.json aside before it writes the defaults over it");
        CHECK(LoadAppSettings().maxTags == 9, "save: ...and then writes");
        for (const auto& c : made)
        {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path{ c }, ec);
        }
        if (had)
        {
            writeBytes(settingsPath, before);
        }
        else
        {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path{ settingsPath }, ec);
        }
        ResetStateFileGuardForTests();
    }

    // ---- the startup read of sessions.json and the recovery snapshot (on a scratch profile folder, through the `...In`
    //      seams; the registry save that follows at startup is played by the guard sequence WriteAllUtf8 runs). Since the
    //      fleet store (SESSIONS_STORE.md), LoadSessionsForStartupIn opens sessions.db; the sessions.json read these rules
    //      cover is ReadSessionsJsonForStartupIn: what the one-time migration decides on, and what a run that cannot use
    //      the store (FleetMode::Json) loads and saves through. The store's own cases are in tests_fleetdb.cpp. ----
    {
        ScratchDir sp(L"am-unreadable-fleet-");
        const std::wstring sessionsPath = sp.dir + L"\\sessions.json";
        const auto save = [&](const std::vector<SessionInfo>& fleet) {
            if (!PrepareStateFileReplace(sessionsPath))
            {
                return false;
            }
            writeBytes(sessionsPath, utf8(SerializeSessions(fleet)));
            MarkStateFileSafeToReplace(sessionsPath);
            return true;
        };
        const auto fresh = ReadSessionsJsonForStartupIn(sp.dir);
        CHECK(fresh.usable && fresh.fileStatus == StateFileStatus::Missing && fresh.sessions.empty(), "fleet: a fresh profile is usable (nothing to lose)");
        CHECK(save({ MakeSession(L"5e55a0a0-0000-4000-8000-000000000001"), MakeSession(L"5e55a0a0-0000-4000-8000-000000000002") }), "fleet: (setup) a fleet of two");
        ResetStateFileGuardForTests();
        const auto good = ReadSessionsJsonForStartupIn(sp.dir);
        CHECK(good.usable && good.fileStatus == StateFileStatus::Read && good.sessions.size() == 2 && good.sessions[1].id == L"5e55a0a0-0000-4000-8000-000000000002",
              "fleet: a good sessions.json loads whole");
        writeBytes(sessionsPath, "\xEF\xBB\xBF" + readBytes(sessionsPath));
        CHECK(ReadSessionsJsonForStartupIn(sp.dir).sessions.size() == 2, "fleet: a BOM'd sessions.json loads (it used to read as an empty fleet)");
        writeBytes(sessionsPath, "{\"version\":1,\"sessions\":[]}");
        const auto empty = ReadSessionsJsonForStartupIn(sp.dir);
        CHECK(empty.usable && empty.sessions.empty(), "fleet: a fleet saved empty is usable (an empty list is a real answer)");
        writeBytes(sessionsPath, "{\"version\":1}");
        CHECK(!ReadSessionsJsonForStartupIn(sp.dir).usable, "fleet: a document with no \"sessions\" list is not usable");

        // A damaged fleet beside a window record and the open-at-exit manifest.
        std::filesystem::create_directories(std::filesystem::path{ sp.dir + L"\\windows" });
        const std::string windowRecord = "{\"version\":1,\"window\":{\"windowId\":\"w1\"}}";
        const std::string manifest = "{\"version\":1,\"open\":[\"w1\"]}";
        writeBytes(sp.dir + L"\\windows\\w1.json", windowRecord);
        writeBytes(sp.dir + L"\\open-windows.json", manifest);
        const std::string damaged(4096, '\0');
        writeBytes(sessionsPath, damaged);
        ResetStateFileGuardForTests();
        const auto bad = ReadSessionsJsonForStartupIn(sp.dir);
        CHECK(!bad.usable && bad.sessions.empty() && bad.fileStatus == StateFileStatus::Read && bad.problem.find(L"not valid JSON") != std::wstring::npos,
              "fleet: a NUL-filled sessions.json is reported as unusable (not valid JSON), not read as an empty fleet");
        const std::wstring kept = PreserveWorkspaceForRecoveryIn(sp.dir, bad.problem);
        CHECK(!kept.empty() && std::filesystem::path{ kept }.parent_path().filename() == L"recovery", "fleet: the snapshot is <profile>\\recovery\\<stamp>");
        CHECK(readBytes(kept + L"\\sessions.json") == damaged && readBytes(kept + L"\\windows\\w1.json") == windowRecord && readBytes(kept + L"\\open-windows.json") == manifest,
              "fleet: sessions.json, every window record and the manifest are copied byte for byte");
        CHECK(readBytes(kept + L"\\README.txt").find("copy these files back") != std::string::npos, "fleet: a README says how to put them back");
        // What the restore does next — save the empty fleet over sessions.json — now loses nothing, and keeps no second copy.
        CHECK(save({ MakeSession(L"5e55a0a0-0000-4000-8000-000000000003") }), "fleet: the save after the snapshot goes through");
        CHECK(keptCopies(sp.dir, L"sessions.json").empty(), "fleet: the snapshot holds sessions.json, so the save keeps no second copy");
        CHECK(readBytes(kept + L"\\sessions.json") == damaged, "fleet: the snapshot is untouched by the save");
        // Without the snapshot (the load's keep mark alone), the save keeps the damaged bytes itself.
        writeBytes(sessionsPath, damaged);
        ResetStateFileGuardForTests();
        CHECK(!ReadSessionsJsonForStartupIn(sp.dir).usable && save({ MakeSession(L"5e55a0a0-0000-4000-8000-000000000007") }), "fleet: (an unusable load, then a save)");
        const auto markCopies = keptCopies(sp.dir, L"sessions.json");
        CHECK(markCopies.size() == 1 && readBytes(markCopies[0]) == damaged, "fleet: an unusable sessions.json is kept aside by the first save even with no snapshot");
        for (const auto& c : markCopies)
        {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path{ c }, ec);
        }

        // A lock through the whole startup read (longer than its budget): the snapshot cannot copy sessions.json, so its
        // keep-before-replace mark stays — and the first save after the lock ended keeps what the file then holds.
        CHECK(save({ MakeSession(L"5e55a0a0-0000-4000-8000-000000000004"), MakeSession(L"5e55a0a0-0000-4000-8000-000000000005") }), "fleet: (setup) a good fleet");
        const std::string goodFleet = readBytes(sessionsPath);
        ResetStateFileGuardForTests();
        const HANDLE lock = ::CreateFileW(sessionsPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        const uint64_t lockT0 = ::GetTickCount64();
        const auto lockedLoad = ReadSessionsJsonForStartupIn(sp.dir); // waits kStartupStateReadRetryBudgetMs
        CHECK(!lockedLoad.usable && lockedLoad.fileStatus == StateFileStatus::Unreadable && lockedLoad.problem.find(L"32") != std::wstring::npos,
              "fleet: a sessions.json locked through the startup read is Unreadable (error 32), not an empty fleet");
        CHECK(::GetTickCount64() - lockT0 >= kStartupStateReadRetryBudgetMs - 200, "fleet: the startup read waits its longer budget for a lock to clear");
        const std::wstring keptWhileLocked = PreserveWorkspaceForRecoveryIn(sp.dir, lockedLoad.problem);
        CHECK(!keptWhileLocked.empty() && !std::filesystem::exists(std::filesystem::path{ keptWhileLocked + L"\\sessions.json" }) &&
                  readBytes(keptWhileLocked + L"\\windows\\w1.json") == windowRecord,
              "fleet: the snapshot still keeps the window records when sessions.json itself is locked");
        CHECK(readBytes(keptWhileLocked + L"\\README.txt").find("Could not be copied: sessions.json") != std::string::npos, "fleet: ...and its README says what it could not copy");
        CHECK(!save({ MakeSession(L"5e55a0a0-0000-4000-8000-000000000008") }), "fleet: a save while the lock lasts is refused");
        // The app's order of events: the lock ends, then the next registry save (still inside the read's quiet window, so
        // the guard's read is one attempt — and succeeds now). The file is read back only here: while the test holds it
        // with no sharing, no reader (readBytes included) can open it.
        ::CloseHandle(lock);
        CHECK(readBytes(sessionsPath) == goodFleet, "fleet: ...and the refused save left the good fleet as it was");
        CHECK(save({ MakeSession(L"5e55a0a0-0000-4000-8000-000000000006") }), "fleet: the save after the lock ended goes through");
        const auto fleetCopies = keptCopies(sp.dir, L"sessions.json");
        CHECK(fleetCopies.size() == 1 && readBytes(fleetCopies[0]) == goodFleet,
              "fleet: ...after the good fleet was kept aside (the in-memory fleet that replaces it did not come from it)");
    }

    // ---- the session store's read-modify-write ----
    {
        ScratchDir sp(L"am-unreadable-store-");
        const std::wstring store = sp.dir + L"\\session-store";
        // A draft over the display read's 1 MiB cap: the next write must keep the title and the tags.
        const std::wstring sid = L"5e55a0a0-0000-4000-8000-0000000000a1";
        const std::wstring rec = store + L"\\" + sid + L".json";
        CHECK(SetSessionStoreFieldIn(store, sid, kSessionStoreTitleKey, L"My title") && SetSessionStoreFieldIn(store, sid, kSessionStoreTagsKey, L"red"),
              "store: (setup) a title and a tag");
        const std::wstring bigDraft(600 * 1024, static_cast<wchar_t>(0x05D0)); // Hebrew alef: 2 UTF-8 bytes each, ~1.2 MB on disk
        CHECK(SetSessionStoreFieldIn(store, sid, kSessionStoreDraftKey, bigDraft) && std::filesystem::file_size(std::filesystem::path{ rec }) > (1u << 20),
              "store: (setup) a stored draft makes the record larger than 1 MiB");
        CHECK(SetSessionStoreFieldIn(store, sid, kSessionStoreFavoriteKey, L"1"), "store: a write into the big record succeeds");
        const auto big = json::Parse(ReadStateFileUtf8(rec).text);
        CHECK(big && big->StrAt(kSessionStoreTitleKey) == L"My title" && big->StrAt(kSessionStoreTagsKey) == L"red" && big->StrAt(kSessionStoreFavoriteKey) == L"1" &&
                  big->StrAt(kSessionStoreDraftKey).size() == bigDraft.size(),
              "store: a record over 1 MiB keeps every key through a read-modify-write (it used to keep only the written one)");
        // A record that does not parse: the write keeps its bytes aside first.
        const std::wstring sid2 = L"5e55a0a0-0000-4000-8000-0000000000a2";
        const std::string tornRecord = "{\"title\":\"Old ti";
        writeBytes(store + L"\\" + sid2 + L".json", tornRecord);
        CHECK(SetSessionStoreFieldIn(store, sid2, kSessionStoreTitleKey, L"New"), "store: a write over a torn record goes through");
        const auto storeCopies = keptCopies(store, sid2 + L".json");
        CHECK(storeCopies.size() == 1 && readBytes(storeCopies[0]) == tornRecord, "store: ...after the torn record's bytes were kept aside");
        // A record that cannot be read: not rewritten.
        const std::wstring sid3 = L"5e55a0a0-0000-4000-8000-0000000000a3";
        const std::wstring rec3 = store + L"\\" + sid3 + L".json";
        CHECK(SetSessionStoreFieldIn(store, sid3, kSessionStoreTitleKey, L"Keep me"), "store: (setup) a titled record");
        const HANDLE lock = ::CreateFileW(rec3.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(!SetSessionStoreFieldIn(store, sid3, kSessionStoreTagsKey, L"blue"), "store: a record that cannot be read is not rewritten (the write would drop keys it never saw)");
        ::CloseHandle(lock);
        ResetStateFileGuardForTests();
        const auto rec3Now = json::Parse(ReadStateFileUtf8(rec3).text);
        CHECK(rec3Now && rec3Now->StrAt(kSessionStoreTitleKey) == L"Keep me" && rec3Now->Find(kSessionStoreTagsKey) == nullptr, "store: ...and keeps its title");
        CHECK(SetSessionStoreFieldIn(store, sid3, kSessionStoreTagsKey, L"blue") && GetSessionStoreFieldIn(store, sid3, kSessionStoreTitleKey) == L"Keep me",
              "store: once readable, the write goes through and the title stays");
    }
}

// ===== PERSISTENCE.md §16: the engine's held-session set (the Telegram bot's WINDOW HOLD) ===============================
//
// A window whose restore could not make some of its saved tabs HOLDS their refs (tests_restorewake.cpp, TestHeldTabRefs) and
// publishes their sessions here; the bot asks IsSessionHeldByAWindow before it deletes a topic as "closed", so a start without
// Claude Code no longer deletes every tab's topic and history. On a LOCAL engine (the window-lifecycle seams' pattern).

void TestEngineHeldSessions()
{
    std::wprintf(L"Engine held sessions (PERSISTENCE.md 16: what the Telegram bot asks before it deletes a topic as closed):\n");
    Agentmaster::Engine e;
    CHECK(!Agentmaster::IsSessionHeldByAWindowIn(e, L"s1"), "engine: nothing is held at first");
    Agentmaster::NoteWindowHeldSessionsIn(e, L"{w1}", { L"s1", L"s2", L"" });
    Agentmaster::NoteWindowHeldSessionsIn(e, L"{w2}", { L"s3" });
    CHECK(Agentmaster::IsSessionHeldByAWindowIn(e, L"s1") && Agentmaster::IsSessionHeldByAWindowIn(e, L"s2") && Agentmaster::IsSessionHeldByAWindowIn(e, L"s3"),
          "engine: every window's held sessions are held");
    CHECK(!Agentmaster::IsSessionHeldByAWindowIn(e, L"s4") && !Agentmaster::IsSessionHeldByAWindowIn(e, L""), "engine: another session, and an empty id, are not");
    Agentmaster::NoteWindowHeldSessionsIn(e, L"{w1}", { L"s2" });
    CHECK(!Agentmaster::IsSessionHeldByAWindowIn(e, L"s1") && Agentmaster::IsSessionHeldByAWindowIn(e, L"s2"),
          "engine: a window's new list REPLACES its old one (s1's tab came back)");
    Agentmaster::NoteWindowHeldSessionsIn(e, L"{w1}", {});
    CHECK(!Agentmaster::IsSessionHeldByAWindowIn(e, L"s2") && Agentmaster::IsSessionHeldByAWindowIn(e, L"s3") && e.heldSessionIdsByWindow.count(L"{w1}") == 0,
          "engine: an empty list clears the window's entry, and no other window's");
    Agentmaster::NoteWindowHeldSessionsIn(e, L"", { L"s9" });
    CHECK(!Agentmaster::IsSessionHeldByAWindowIn(e, L"s9"), "engine: an empty window id is ignored");
    // Closing a window is the user's close of its tabs: its held sessions stop being held (the bot may then treat them as
    // closed, as for any closed tab). The window was never registered live here, so nothing is written to disk.
    Agentmaster::UnregisterLiveWindowIn(e, L"{w2}");
    CHECK(!Agentmaster::IsSessionHeldByAWindowIn(e, L"s3"), "engine: a closed window's held sessions are no longer held");
}

// ===== PERSISTENCE.md §16: the overrides the 2026-10-28 audit found ======================================================
//
// The owner's question: "is there ANY other chance we will EVER override accidentally those files". Beside the restore's held
// tab refs (tests_restorewake.cpp) and the transcript lookup (tests_spawn_sched.cpp), three writers could still replace a
// file with state that did not come from it:
//   * a loader whose read failed (a lock past the reader's retries) built its defaults, and the lock ended BEFORE its save:
//     the guard then found a readable, valid file and replaced it with no copy;
//   * tags.json and tag-colors.json read for their read-modify-write through the display read, which reads a locked file as
//     empty: an add replaced the whole registry with one tag, a color pick every picked color with one;
//   * a session-store record that EMPTIED was deleted without the guard, and a member this version's string store cannot
//     carry (a newer build's) was dropped by any write without a copy.

void TestStateFileOverrides()
{
    std::wprintf(L"State-file overrides (PERSISTENCE.md 16: the read mark, the tag files' update read, the store's guarded delete):\n");

    const auto writeBytes = [](const std::wstring& path, const std::string& bytes) {
        std::ofstream f(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto readBytes = [](const std::wstring& path) {
        std::ifstream f(std::filesystem::path{ path }, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    // The copies the guard kept of `leaf` in `dir` ("<leaf>.could-not-read-<stamp>[-n]"), in name order.
    const auto keptCopies = [](const std::wstring& dir, const std::wstring& leaf) {
        std::vector<std::wstring> out;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator{ std::filesystem::path{ dir }, ec })
        {
            const std::wstring name = e.path().filename().wstring();
            if (name.rfind(leaf + L".could-not-read-", 0) == 0)
            {
                out.push_back(e.path().wstring());
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    // Another program holding `path` with no sharing — what an antivirus scan or a sync client can do for a moment.
    const auto holdExclusively = [](const std::wstring& path) {
        return ::CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    };
    // A scratch folder for one block, removed when the block ends; the guard's memory is reset on entry and exit (the other
    // tests write through it too). AgentmasterStateDir() is never redirected: the blocks use the `...In` seams.
    struct ScratchDir
    {
        std::wstring dir;
        explicit ScratchDir(const wchar_t* tag)
        {
            wchar_t tmp[MAX_PATH]{};
            ::GetTempPathW(MAX_PATH, tmp);
            dir = std::wstring{ tmp } + tag + NewSessionId();
            std::filesystem::create_directories(std::filesystem::path{ dir });
            ResetStateFileGuardForTests();
        }
        ~ScratchDir()
        {
            ResetStateFileGuardForTests();
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
        }
    };

    // ---- a loader's failed read marks the file: the save after the lock ended keeps a copy ----
    {
        ScratchDir sd(L"am-override-read-");
        const std::wstring f = sd.dir + L"\\dir-colors.json";
        const std::string original = "{\"version\":2,\"colors\":{\"k:/work\":\"#FF8800\"}}";
        writeBytes(f, original);
        const HANDLE lock = holdExclusively(f);
        CHECK(lock != INVALID_HANDLE_VALUE, "read mark: (setup) the file is held with no sharing");
        CHECK(ReadStateFileUtf8(f, 100).status == StateFileStatus::Unreadable, "read mark: (setup) a loader's read while it is held fails, so the loader builds its defaults");
        ::CloseHandle(lock);
        // The loader's caller now saves what it built from nothing. The lock is over: the file reads fine and parses.
        CHECK(PrepareStateFileReplace(f), "read mark: the save goes through once the file can be read...");
        const auto copies = keptCopies(sd.dir, L"dir-colors.json");
        CHECK(copies.size() == 1 && readBytes(copies[0]) == original,
              "read mark: ...after the file a read could not use was kept aside byte for byte (it used to be replaced with no copy)");
        writeBytes(f, "{\"version\":2,\"colors\":{}}");
        MarkStateFileSafeToReplace(f);
        CHECK(PrepareStateFileReplace(f) && keptCopies(sd.dir, L"dir-colors.json").size() == 1, "read mark: ...once per failed read, not at every save after it");
    }

    // ---- tags.json and tag-colors.json: an update read refuses a file it cannot read ----
    {
        ScratchDir st(L"am-override-tags-");
        CHECK(RegisterKnownTagIn(st.dir, L"alpha") && RegisterKnownTagIn(st.dir, L"beta"), "tags: (setup) two kept tags");
        CHECK(SetTagColorIn(st.dir, L"alpha", L"#FF112233"), "tags: (setup) a picked color");
        const std::wstring tagsPath = st.dir + L"\\tags.json";
        HANDLE lock = holdExclusively(tagsPath);
        CHECK(!RegisterKnownTagIn(st.dir, L"gamma"), "tags: a registry that cannot be read is not rewritten (the add would have kept gamma alone)");
        CHECK(!UnregisterKnownTagIn(st.dir, L"beta"), "tags: ...nor rewritten by a delete");
        ::CloseHandle(lock);
        CHECK((LoadKnownTagsIn(st.dir) == std::vector<std::wstring>{ L"alpha", L"beta" }), "tags: ...so every kept tag is still there");
        CHECK(RegisterKnownTagIn(st.dir, L"gamma") && (LoadKnownTagsIn(st.dir) == std::vector<std::wstring>{ L"alpha", L"beta", L"gamma" }),
              "tags: once readable, the add goes through and keeps the others");
        CHECK(keptCopies(st.dir, L"tags.json").size() == 1, "tags: ...and the failed read's mark kept a copy of the registry before that write");
        // THE RACE the update read closes: a lock that ENDS between a read-modify-write's read and its write (an antivirus
        // scan of a few hundred ms). The display read gave up at once and returned an empty registry, and the guard's own
        // read then rode the lock out and let the write replace the whole registry with the one new tag. The update read
        // rides the lock out itself, so the add sees every tag. (A lock held through the whole call proves nothing here:
        // the guard refuses then with or without the fix.)
        ResetStateFileGuardForTests(); // out of the quiet window the refusals above opened, so every read gets its retries
        const HANDLE raceLock = holdExclusively(tagsPath);
        CHECK(raceLock != INVALID_HANDLE_VALUE, "tags race: (setup) the registry is held when the add starts");
        std::thread releaser([raceLock]() {
            ::Sleep(150);
            ::CloseHandle(raceLock);
        });
        const bool added = RegisterKnownTagIn(st.dir, L"delta");
        releaser.join();
        CHECK(added && (LoadKnownTagsIn(st.dir) == std::vector<std::wstring>{ L"alpha", L"beta", L"gamma", L"delta" }),
              "tags race: a lock that ends during an add keeps every tag (the old read gave up, and the write kept delta alone)");
        const std::wstring colorsPath = st.dir + L"\\tag-colors.json";
        lock = holdExclusively(colorsPath);
        CHECK(!SetTagColorIn(st.dir, L"beta", L"#FF445566"), "colors: a tag-colors.json that cannot be read is not rewritten (the pick would have kept beta's alone)");
        ::CloseHandle(lock);
        CHECK(GetTagColorIn(st.dir, L"alpha") == L"#FF112233", "colors: ...so the picked color is still there");
        CHECK(SetTagColorIn(st.dir, L"beta", L"#FF445566") && GetTagColorIn(st.dir, L"alpha") == L"#FF112233" && GetTagColorIn(st.dir, L"beta") == L"#FF445566",
              "colors: once readable, the pick goes through and keeps the other color");
        // The same race for a color pick: the lock ends while the pick runs.
        ResetStateFileGuardForTests();
        const HANDLE colorLock = holdExclusively(colorsPath);
        CHECK(colorLock != INVALID_HANDLE_VALUE, "colors race: (setup) tag-colors.json is held when the pick starts");
        std::thread colorReleaser([colorLock]() {
            ::Sleep(150);
            ::CloseHandle(colorLock);
        });
        const bool picked = SetTagColorIn(st.dir, L"gamma", L"#FF778899");
        colorReleaser.join();
        CHECK(picked && GetTagColorIn(st.dir, L"alpha") == L"#FF112233" && GetTagColorIn(st.dir, L"beta") == L"#FF445566" &&
                  GetTagColorIn(st.dir, L"gamma") == L"#FF778899",
              "colors race: a lock that ends during a pick keeps every picked color (the old read gave up, and the write kept gamma's alone)");
    }

    // ---- the session store: a guarded delete, and a member this version cannot carry ----
    {
        ScratchDir ss(L"am-override-store-");
        const std::wstring store = ss.dir + L"\\session-store";
        std::filesystem::create_directories(std::filesystem::path{ store });
        // A record a NEWER build wrote: a title, plus a member that is not a string (this version's store holds strings only).
        const std::string foreign = "{\"title\":\"T\",\"future\":{\"x\":1}}";
        const std::wstring sid1 = L"5e55a0a0-0000-4000-8000-0000000000c1";
        const std::wstring rec1 = store + L"\\" + sid1 + L".json";
        writeBytes(rec1, foreign);
        CHECK(SetSessionStoreFieldIn(store, sid1, kSessionStoreTitleKey, L""), "store: clearing the record's last string key goes through");
        // PERSISTENCE.md §17: the member this version cannot carry is written back IN PLACE (it used to be dropped, with only a
        // kept copy left), so the record is not empty and is never deleted.
        CHECK(std::filesystem::exists(std::filesystem::path{ rec1 }) && readBytes(rec1) == "{\"future\":{\"x\":1}}",
              "store: ...and the record, which still holds a member this version cannot carry, is rewritten with it - not deleted");
        CHECK(keptCopies(store, sid1 + L".json").empty(), "store: ...so no copy is kept aside (nothing was dropped)");
        const std::wstring sid2 = L"5e55a0a0-0000-4000-8000-0000000000c2";
        writeBytes(store + L"\\" + sid2 + L".json", foreign);
        CHECK(SetSessionStoreFieldIn(store, sid2, kSessionStoreFavoriteKey, L"1"), "store: a write into such a record goes through");
        CHECK(keptCopies(store, sid2 + L".json").empty() && readBytes(store + L"\\" + sid2 + L".json").find("\"future\":{\"x\":1}") != std::string::npos,
              "store: ...and keeps the member in the record itself");
        CHECK(GetSessionStoreFieldIn(store, sid2, kSessionStoreTitleKey) == L"T", "store: ...and the record keeps its string keys");
        // A record that cannot be read is never deleted (its read-modify-write refuses before the delete is reached).
        const std::wstring sid3 = L"5e55a0a0-0000-4000-8000-0000000000c3";
        const std::wstring rec3 = store + L"\\" + sid3 + L".json";
        CHECK(SetSessionStoreFieldIn(store, sid3, kSessionStoreTitleKey, L"Only"), "store: (setup) a record with one key");
        const HANDLE lock = holdExclusively(rec3);
        CHECK(!SetSessionStoreFieldIn(store, sid3, kSessionStoreTitleKey, L""), "store: clearing the one key of a record that cannot be read is refused");
        ::CloseHandle(lock);
        CHECK(std::filesystem::exists(std::filesystem::path{ rec3 }) && GetSessionStoreFieldIn(store, sid3, kSessionStoreTitleKey) == L"Only",
              "store: ...and the record is still there, title and all");
    }
}

// ============================================================================================================================
// PERSISTENCE.md §17 (the owner's task of 2026-10-28: "making sure that any case will always migrate successfully without
// hurting the existing files and their data"): state files across versions — the residue a save keeps (StateCompat.h), the
// writer stamp, the shadows and the older-writer repair (Persistence.cpp), the snapshots (StateBackups.h).
// ============================================================================================================================
void TestStateCompat()
{
    std::wprintf(L"State files across versions (PERSISTENCE.md 17: the residue, the writer stamp, the shadows, the older-writer repair, the snapshots):\n");
    namespace SC = Agentmaster::StateCompat;
    namespace SB = Agentmaster::StateBackups;
    // Parse a literal document (an empty value when it does not parse, which every check below would then fail).
    const auto P = [](std::wstring_view text) {
        auto v = json::Parse(text);
        return v ? *v : json::Value{};
    };
    const auto writeText = [](const std::wstring& path, const std::wstring& text) {
        std::filesystem::create_directories(std::filesystem::path{ path }.parent_path());
        const std::string bytes = Profiles::detail::WideToUtf8(text);
        std::ofstream f(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto readText = [](const std::wstring& path) {
        std::ifstream f(std::filesystem::path{ path }, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return Profiles::detail::Utf8ToWide(bytes);
    };
    const auto readDoc = [&](const std::wstring& path) {
        auto v = json::Parse(readText(path));
        return v ? *v : json::Value{};
    };
    // Move a file's last-write time `secondsBack` seconds into the past (an older shadow, a file put back from a backup).
    const auto ageFile = [](const std::wstring& path, int secondsBack) {
        FILETIME now{};
        ::GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER t{};
        t.LowPart = now.dwLowDateTime;
        t.HighPart = now.dwHighDateTime;
        t.QuadPart -= static_cast<ULONGLONG>(secondsBack) * 10'000'000ull;
        FILETIME back{ t.LowPart, t.HighPart };
        const HANDLE h = ::CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        const bool ok = h != INVALID_HANDLE_VALUE && ::SetFileTime(h, nullptr, nullptr, &back);
        if (h != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(h);
        }
        return ok;
    };
    const auto lastWrite = [](const std::wstring& path) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
        {
            return int64_t{ 0 };
        }
        return static_cast<int64_t>((static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime);
    };
    // A scratch PROFILE for one block (the `...In` seams take it; AgentmasterStateDir() is never redirected). The guard's and
    // the compatibility layer's memories are reset on entry and exit — each block plays a fresh process start.
    struct ScratchProfile
    {
        std::wstring dir;
        explicit ScratchProfile(const wchar_t* tag)
        {
            wchar_t tmp[MAX_PATH]{};
            ::GetTempPathW(MAX_PATH, tmp);
            dir = std::wstring{ tmp } + tag + NewSessionId();
            std::filesystem::create_directories(std::filesystem::path{ dir });
            ResetStateFileGuardForTests();
            ResetStateDocumentsForTests();
        }
        ~ScratchProfile()
        {
            ResetStateFileGuardForTests();
            ResetStateDocumentsForTests();
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
        }
    };
    SetStateRepairSnapshotsInBackground(false); // the repair's snapshot is read at once below

    // ---- 1. the residue (pure): what this build does not write is kept; what it writes and changed wins ----
    {
        const json::Value disk = P(LR"j({"version":1,"writer":{"app":"Agentmaster","version":"9.9.9.9","install":"release"},"a":1,"future":{"x":[1,2]},"mode":"Hyper"})j");
        const json::Value rt = P(LR"j({"version":1,"a":1,"mode":"Off"})j");
        const auto residue = SC::ExtractResidue(disk, rt);
        CHECK(SC::CountResidue(residue) == 2, "residue: a member the round trip does not write and a value it writes differently are residue - the root's version and writer never are");
        json::Value fresh = P(LR"j({"version":1,"a":2,"mode":"Off"})j");
        const auto carried = SC::ApplyResidue(fresh, residue);
        CHECK(fresh.NumAt(L"a") == 2, "residue: a member this build writes keeps this build's value");
        CHECK(fresh.Find(L"future") && SC::Equal(*fresh.Find(L"future"), *disk.Find(L"future")), "residue: the newer build's member is put back whole");
        CHECK(fresh.StrAt(L"mode") == L"Hyper", "residue: a value this build cannot represent is restored while this build holds what it read it as");
        CHECK(SC::CountResidue(carried) == 2, "residue: both entries took effect (the carried residue the written file holds)");
        json::Value changed = P(LR"j({"version":1,"a":2,"mode":"Full"})j");
        const auto carried2 = SC::ApplyResidue(changed, residue);
        CHECK(changed.StrAt(L"mode") == L"Full" && SC::CountResidue(carried2) == 1, "residue: a value this build CHANGED wins, and its entry is spent");
        json::Value back = P(LR"j({"version":1,"a":2,"mode":"Off"})j");
        SC::ApplyResidue(back, carried2);
        CHECK(back.StrAt(L"mode") == L"Off", "residue: once spent, a change back to the old value is the user's - never mistaken for 'unchanged'");
        CHECK(!SC::FormatIsNewer(disk, fresh) && SC::FormatIsNewer(P(LR"j({"version":3})j"), fresh), "format: a file whose root version is newer than the build's is recognized");
        CHECK(SC::Equal(P(LR"j({"a":1,"b":[1,{"c":2}]})j"), P(LR"j({"b":[1,{"c":2}],"a":1})j")) && !SC::Equal(P(L"[1,2]"), P(L"[2,1]")),
              "equal: objects compare as maps, arrays in order");
    }

    // ---- 2. lookups (pure): a member the loader asked for is understood — a consumed migration key is not kept ----
    {
        const json::Value disk = P(LR"j({"version":1,"seeded":["x"],"unknown":5,"keep":1})j");
        SC::LookedKeys looked;
        json::Value rt = json::Value::MkObj();
        {
            SC::ObserveLookups observe{ looked };
            // A loader that reads "seeded" only to run a one-time cleanup, reads "keep", and never looks at "unknown".
            CHECK(disk.Find(L"seeded") != nullptr, "lookups: (setup) the loader reads its migration key");
            rt.Set(L"version", json::Value::MkNum(1));
            rt.Set(L"keep", json::Value::MkNum(disk.NumAt(L"keep")));
        }
        CHECK(json::detail::t_findObserver == nullptr, "lookups: the observer is removed when its scope ends");
        CHECK(looked.Complete() && looked.Looked(disk, L"seeded") && !looked.Looked(disk, L"unknown"), "lookups: what the loader asked for is recorded, per object");
        json::Value fresh = rt;
        SC::ApplyResidue(fresh, SC::ExtractResidue(disk, rt, true, &looked));
        CHECK(!fresh.Find(L"seeded"), "lookups: a consumed migration key (read, not written) is NOT kept - it would re-run its migration at every load");
        CHECK(fresh.NumAt(L"unknown") == 5, "lookups: a member the loader never looked at is kept");
        CHECK(SC::CountResidue(SC::ExtractResidue(disk, rt)) == 2, "lookups: (control) without the evidence both would be kept");
    }

    // ---- 3. records (pure): identity-matched arrays ----
    {
        const json::Value disk = P(LR"j({"version":1,"sessions":[{"id":"a","t":"A","new":1},{"id":"b","t":"B","new":2},{"id":"z","t":"Z","alien":true}]})j");
        // The round trip writes a and b without "new", and drops z (a record it cannot represent).
        const json::Value rt = P(LR"j({"version":1,"sessions":[{"id":"a","t":"A"},{"id":"b","t":"B"}]})j");
        const auto residue = SC::ExtractResidue(disk, rt);
        // Since the file was read: a was renamed, b closed (removed), c created.
        json::Value fresh = P(LR"j({"version":1,"sessions":[{"id":"a","t":"A2"},{"id":"c","t":"C"}]})j");
        SC::ApplyResidue(fresh, residue);
        const auto* arr = fresh.Find(L"sessions");
        CHECK(arr && arr->arr.size() == 3, "records: a, c and the dropped z - b's removal stands (never resurrected)");
        CHECK(arr && arr->arr.size() == 3 && arr->arr[0].StrAt(L"t") == L"A2" && arr->arr[0].NumAt(L"new") == 1, "records: a keeps this build's rename AND its newer member");
        CHECK(arr && arr->arr.size() == 3 && !arr->arr[1].Find(L"new") && arr->arr[2].StrAt(L"id") == L"z" && arr->arr[2].BoolAt(L"alien"),
              "records: c gets nothing, and z (a record this build could not read) is appended back as it was");
        json::Value noDropped = P(LR"j({"version":1,"sessions":[{"id":"a","t":"A"}]})j");
        SC::ApplyResidue(noDropped, SC::ExtractResidue(disk, rt, false));
        CHECK(noDropped.Find(L"sessions")->arr.size() == 1 && noDropped.Find(L"sessions")->arr[0].NumAt(L"new") == 1,
              "records: keepDropped false - a dropped record stays dropped (a deliberate migration), members of kept ones are still kept");
        // A whole-compared array (duplicate ids) in a keepDropped=false file is never restored: it would bring the dropped back.
        const json::Value dupDisk = P(LR"j({"version":1,"presets":[{"id":"p"},{"id":"p"},{"id":"q"}]})j");
        const json::Value dupRt = P(LR"j({"version":1,"presets":[{"id":"p"},{"id":"q"}]})j");
        json::Value dupFresh = dupRt;
        SC::ApplyResidue(dupFresh, SC::ExtractResidue(dupDisk, dupRt, false));
        CHECK(dupFresh.Find(L"presets")->arr.size() == 2, "records: keepDropped false never restores a whole array either");
    }

    // ---- 4. the writer stamp (pure) ----
    {
        json::Value doc = P(LR"j({"version":1,"a":1})j");
        SC::SetWriterStamp(doc, SC::WriterStamp(L"1.2.3.4", L"dev"));
        const std::wstring text = json::Dump(doc);
        CHECK(text.rfind(L"{\"writer\":", 0) == 0 && SC::TextStartsWithWriterStamp(text) && SC::HasWriterStamp(doc),
              "stamp: written as the FIRST member, so the file's first characters tell a stamped file");
        SC::SetWriterStamp(doc, SC::WriterStamp(L"1.2.3.5", L"dev"));
        CHECK(doc.members.size() == 3 && doc.Find(L"writer")->StrAt(L"version") == L"1.2.3.5", "stamp: a second stamp replaces the first (never two)");
        CHECK(SC::TextStartsWithWriterStamp(L"\xFEFF \r\n{ \"writer\" : {}}") && !SC::TextStartsWithWriterStamp(L"{\"version\":1,\"writer\":{}}") &&
                  !SC::TextStartsWithWriterStamp(L"") && !SC::TextStartsWithWriterStamp(L"[\"writer\"]"),
              "stamp: the text check skips a BOM and blanks, and proves nothing for a stamp elsewhere (parse then)");
    }

    // ---- 5. the older-writer repair (pure) ----
    {
        const json::Value shadow = P(LR"j({"writer":{"app":"Agentmaster"},"version":1,"settings":{"a":1,"newer":"N","alsoNew":false},
            "sessions":[{"id":"s1","t":"T","created":5,"draft":"d","q":[{"id":"p1","x":1,"stamp":9}]},{"id":"s2","t":"U","created":6},{"id":"s3","t":"gone","created":7}]})j");
        // The older writer: knew settings.a and the sessions' t and q (with x), not "newer", "alsoNew", "created", "stamp";
        // it closed s3 and made s4.
        json::Value main = P(LR"j({"version":1,"settings":{"a":2},"sessions":[{"id":"s1","t":"T2","q":[{"id":"p1","x":2}]},{"id":"s2","t":"U"},{"id":"s4","t":"new"}]})j");
        const json::Value templ = P(LR"j({"version":1,"settings":{"a":0,"newer":"","alsoNew":true},"sessions":[]})j");
        const std::set<std::wstring, std::less<>> never = { L"sessions[].draft" };
        std::vector<std::wstring> paths;
        const size_t n = SC::RestoreKeysDroppedByOlderWriter(main, shadow, templ, &never, paths);
        const auto* settings = main.Find(L"settings");
        const auto* sessions = main.Find(L"sessions");
        CHECK(n == 5, "repair: newer + alsoNew (settings), created on s1 and s2, and the queue's stamp - nothing else");
        CHECK(settings && settings->NumAt(L"a") == 2 && settings->StrAt(L"newer") == L"N" && settings->Find(L"alsoNew") && !settings->BoolAt(L"alsoNew", true),
              "repair: a singleton gets back the members this build always writes; the older writer's value of a member it knew stands");
        CHECK(sessions && sessions->arr.size() == 3 && sessions->arr[0].NumAt(L"created") == 5 && sessions->arr[1].NumAt(L"created") == 6 &&
                  sessions->arr[0].StrAt(L"t") == L"T2",
              "repair: a column no record of the collection has is put back per record, matched by id; values it wrote stand");
        CHECK(sessions && !sessions->arr[0].Find(L"draft"), "repair: a VOLATILE member is never put back (a cleared draft would be typed into the box again)");
        CHECK(sessions && sessions->arr[0].Find(L"q") && sessions->arr[0].Find(L"q")->arr[0].NumAt(L"stamp") == 9 && sessions->arr[0].Find(L"q")->arr[0].NumAt(L"x") == 2,
              "repair: nested collections too (a session's queue)");
        CHECK(sessions && sessions->arr[2].StrAt(L"id") == L"s4" && !sessions->arr[2].Find(L"created"), "repair: a record the older writer made keeps what it has; s3 stays closed");
        // The column rule: one record that HAS the member proves the writer knew it — the others' absence is then its own.
        json::Value knew = P(LR"j({"version":1,"sessions":[{"id":"s1","t":"T"},{"id":"s2","t":"U","created":0}]})j");
        std::vector<std::wstring> paths2;
        SC::RestoreKeysDroppedByOlderWriter(knew, shadow, P(LR"j({"version":1,"sessions":[]})j"), nullptr, paths2);
        CHECK(!knew.Find(L"sessions")->arr[0].Find(L"created"), "repair: a member one record carries is known to the writer - not put back on the others");
    }

    // ---- 5b. the window name survives a build that predates it (AGENT_MANAGER.md "The window name") ----
    // The repair puts back a singleton member only when this build's TEMPLATE (the document a default record saves to)
    // carries it. The template here is the real one, built by the window record's own round trip — so this fails the day
    // a tidy-up stops writing an empty name, which would make every user's window name unrecoverable after a rollback.
    {
        const json::Value templ = WindowRecordRoundTrip(json::Value::MkObj());
        const auto* templWindow = templ.Find(L"window");
        CHECK(templWindow && templWindow->Find(L"name"), "window name: the window record's template carries \"name\" (written even when empty)");
        const json::Value shadow = P(LR"j({"writer":{"app":"Agentmaster"},"version":1,"window":{"windowId":"w1","name":"Research","selectedTabIndex":-1}})j");
        // The older build rewrote the record without the name it never knew (and moved the focus, a member it knew).
        json::Value main = P(LR"j({"version":1,"window":{"windowId":"w1","selectedTabIndex":2}})j");
        std::vector<std::wstring> paths;
        const size_t n = SC::RestoreKeysDroppedByOlderWriter(main, shadow, templ, nullptr, paths);
        const auto* window = main.Find(L"window");
        CHECK(n == 1 && window && window->StrAt(L"name") == L"Research", "window name: the name an older build dropped comes back from the shadow");
        CHECK(window && window->NumAt(L"selectedTabIndex") == 2, "window name: ...and the older build's own change to a member it knew stands");
    }

    // ---- 6. a save keeps a newer build's members, stamps the file and writes its shadow ----
    {
        ScratchProfile sp(L"am-compat-save-");
        const std::wstring path = sp.dir + L"\\sessions.json";
        SessionInfo s1;
        s1.id = L"aaaaaaaa-0000-4000-8000-000000000001";
        s1.title = L"one";
        s1.workingDir = L"C:\\w";
        SessionInfo s2 = s1;
        s2.id = L"aaaaaaaa-0000-4000-8000-000000000002";
        s2.title = L"two";
        // The file a NEWER build wrote: a member per session, a root member, and one record kind this build drops? (none here:
        // SessionFromJson reads any object) — and its own stamp.
        json::Value newer = P(SerializeSessions({ s1, s2 }));
        newer.Set(L"fleetNote", json::Value::MkStr(L"kept"));
        for (auto& e : newer.members[1].second.arr)
        {
            e.Set(L"futureMember", json::Value::MkStr(L"F-" + e.StrAt(L"id")));
        }
        SC::SetWriterStamp(newer, SC::WriterStamp(L"9.9.9.9", L"release"));
        writeText(path, json::Dump(newer));
        // The engine judges sessions.json ahead of its first save (on a background thread): that must write nothing.
        const std::wstring beforePrime = readText(path);
        PrimeStateDocument(path, &SessionsRoundTrip);
        CHECK(readText(path) == beforePrime && !std::filesystem::exists(std::filesystem::path{ sp.dir + L"\\shadow\\sessions.json" }),
              "prime: judging the file ahead of its first save writes nothing (neither the file nor a shadow)");
        s1.title = L"one renamed"; // this build's own change
        CHECK(WriteStateDocumentIn(sp.dir, path, P(SerializeSessions({ s1, s2 })), &SessionsRoundTrip), "save: the save goes through");
        const json::Value after = readDoc(path);
        const auto* arr = after.Find(L"sessions");
        CHECK(arr && arr->arr.size() == 2 && arr->arr[0].StrAt(L"futureMember") == L"F-aaaaaaaa-0000-4000-8000-000000000001" && arr->arr[1].Find(L"futureMember"),
              "save: every session keeps the newer build's member");
        CHECK(arr && arr->arr.size() == 2 && arr->arr[0].StrAt(L"title") == L"one renamed", "save: ...and this build's change is saved");
        CHECK(after.StrAt(L"fleetNote") == L"kept", "save: a root member of the newer build is kept");
        const std::wstring text = readText(path);
        CHECK(SC::TextStartsWithWriterStamp(text) && after.Find(L"writer")->StrAt(L"version") != L"9.9.9.9", "save: the file now carries THIS build's stamp, first");
        const std::wstring shadow = sp.dir + L"\\shadow\\sessions.json";
        CHECK(std::filesystem::exists(std::filesystem::path{ shadow }) && readText(shadow) == text, "save: the run's first write of the file writes its shadow at once, byte for byte");
        // A second save inside the throttle: the file changes, the shadow waits; the flush brings it up to date.
        s2.title = L"two renamed";
        CHECK(WriteStateDocumentIn(sp.dir, path, P(SerializeSessions({ s1, s2 })), &SessionsRoundTrip), "save: a second save goes through");
        const json::Value second = readDoc(path);
        CHECK(second.Find(L"sessions")->arr[1].StrAt(L"futureMember").size() > 0 && second.Find(L"sessions")->arr[1].StrAt(L"title") == L"two renamed",
              "save: the cached residue keeps the newer members at the next save (no re-read of the file)");
        CHECK(readText(shadow) == text, "save: the shadow is throttled (still the first write)");
        FlushStateShadows();
        CHECK(readText(shadow) == readText(path), "save: FlushStateShadows brings it up to the last write");
    }

    // ---- 7. the format guard: a newer FORMAT is never written ----
    {
        ScratchProfile sp(L"am-compat-format-");
        const std::wstring path = sp.dir + L"\\dir-colors.json";
        const std::wstring v3 = LR"j({"version":3,"colors":{"k:\\w":{"hue":12}}})j";
        writeText(path, v3);
        CHECK(!WriteStateDocumentIn(sp.dir, path, P(SerializeDirColors({ { L"k:\\w", L"#FF0000" } })), &DirColorsRoundTrip), "format: a save over a newer format is refused");
        CHECK(readText(path) == v3, "format: ...and the file keeps every byte (the newer build finds it as it left it)");
    }

    // ---- 8. launch-presets.json: the consumed "seededTemplates" key is not kept, the user's presets are ----
    {
        ScratchProfile sp(L"am-compat-presets-");
        const std::wstring path = sp.dir + L"\\launch-presets.json";
        writeText(path, LR"j({"version":1,"seededTemplates":["never-there"],"providers":[],"presets":[{"id":"mine","fields":{"model":"x"},"newerFlag":true}],"newerRoot":7})j");
        LaunchPresetsConfig cfg = LaunchPresetsConfigFromJson(readText(path));
        CHECK(cfg.presets.size() == 1, "presets: (setup) the user's preset loads");
        CHECK(WriteStateDocumentIn(sp.dir, path, P(LaunchPresetsConfigToJson(cfg)), &LaunchPresetsRoundTrip, false), "presets: the save goes through");
        const json::Value after = readDoc(path);
        CHECK(!after.Find(L"seededTemplates"), "presets: the consumed migration list is NOT written back (it would prune at every load)");
        CHECK(after.NumAt(L"newerRoot") == 7 && after.Find(L"presets")->arr.size() == 1 && after.Find(L"presets")->arr[0].BoolAt(L"newerFlag"),
              "presets: a newer build's members are kept");
    }

    // ---- 9. settings.json: a value this build cannot represent survives until the user changes it, and then never returns ----
    {
        ScratchProfile sp(L"am-compat-settings-");
        const std::wstring path = sp.dir + L"\\settings.json";
        json::Value newer = P(SerializeAppSettings(AppSettings{}));
        for (auto& [k, v] : newer.members)
        {
            if (k == L"settings")
            {
                for (auto& [sk, sv] : v.members)
                {
                    if (sk == L"defaultAutorunnerMode")
                    {
                        sv = json::Value::MkStr(L"Hyper"); // a mode word from a newer build: this one reads it as Off
                    }
                }
                v.Set(L"newerSetting", json::Value::MkNum(42));
            }
        }
        writeText(path, json::Dump(newer));
        AppSettings loaded = DeserializeAppSettings(readText(path));
        CHECK(loaded.defaultAutorunnerMode == AutorunnerMode::Off, "settings: (setup) the newer word reads as Off here");
        CHECK(WriteStateDocumentIn(sp.dir, path, P(SerializeAppSettings(loaded)), &AppSettingsRoundTrip), "settings: a save of the untouched setting");
        CHECK(readDoc(path).Find(L"settings")->StrAt(L"defaultAutorunnerMode") == L"Hyper" && readDoc(path).Find(L"settings")->NumAt(L"newerSetting") == 42,
              "settings: ...keeps the newer word and the newer setting");
        loaded.defaultAutorunnerMode = AutorunnerMode::Full;
        CHECK(WriteStateDocumentIn(sp.dir, path, P(SerializeAppSettings(loaded)), &AppSettingsRoundTrip) &&
                  readDoc(path).Find(L"settings")->StrAt(L"defaultAutorunnerMode") == L"Full",
              "settings: the user's change in this build is saved");
        loaded.defaultAutorunnerMode = AutorunnerMode::Off;
        CHECK(WriteStateDocumentIn(sp.dir, path, P(SerializeAppSettings(loaded)), &AppSettingsRoundTrip) &&
                  readDoc(path).Find(L"settings")->StrAt(L"defaultAutorunnerMode") == L"Off",
              "settings: ...and a later change back to Off is the user's Off (the newer word does not come back)");
        CHECK(readDoc(path).Find(L"settings")->NumAt(L"newerSetting") == 42, "settings: the newer setting is still there after all of it");
    }

    // ---- 10. the older-writer repair, end to end ----
    {
        ScratchProfile sp(L"am-compat-repair-");
        const std::wstring path = sp.dir + L"\\settings.json";
        AppSettings s;
        s.voiceWorkerCommand = L"python worker.py";
        s.model = L"opus";
        CHECK(WriteStateDocumentIn(sp.dir, path, P(SerializeAppSettings(s)), &AppSettingsRoundTrip), "repair: (setup) this build saves settings.json (stamped, shadowed)");
        const std::wstring shadow = sp.dir + L"\\shadow\\settings.json";
        CHECK(std::filesystem::exists(std::filesystem::path{ shadow }), "repair: (setup) the shadow exists");
        // An OLDER build saves the file: no stamp, no voiceWorkerCommand (it does not know it), its own model change.
        json::Value older = readDoc(path);
        older.members.erase(older.members.begin()); // the stamp (the first member)
        for (auto& [k, v] : older.members)
        {
            if (k == L"settings")
            {
                v.members.erase(std::remove_if(v.members.begin(), v.members.end(), [](const auto& m) { return m.first == L"voiceWorkerCommand"; }), v.members.end());
                for (auto& [sk, sv] : v.members)
                {
                    if (sk == L"model")
                    {
                        sv = json::Value::MkStr(L"sonnet");
                    }
                }
            }
        }
        writeText(path, json::Dump(older));
        CHECK(ageFile(shadow, 3600), "repair: (setup) the shadow is older than the older build's save");
        ResetStateDocumentsForTests(); // a new start
        const size_t restored = RepairStateFilesWrittenByOlderBuilds(sp.dir);
        const json::Value repaired = readDoc(path);
        CHECK(restored == 1 && repaired.Find(L"settings")->StrAt(L"voiceWorkerCommand") == L"python worker.py",
              "repair: the member the older build dropped is back from the shadow");
        CHECK(repaired.Find(L"settings")->StrAt(L"model") == L"sonnet", "repair: ...and the older build's own change to a member it knew stands");
        CHECK(SC::TextStartsWithWriterStamp(readText(path)), "repair: the repaired file is stamped (the next start does not repair it again)");
        // The snapshot before the repair holds the file as the older build left it.
        size_t snapshots = 0;
        std::wstring snapshotCopy;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator{ std::filesystem::path{ sp.dir + L"\\backups" }, ec })
        {
            ++snapshots;
            snapshotCopy = readText(e.path().wstring() + L"\\settings.json");
            CHECK(readText(e.path().wstring() + L"\\README.txt").rfind(std::wstring{ SB::kSnapshotMarker }, 0) == 0, "repair: the snapshot's README starts with the marker (pruning finds it)");
        }
        CHECK(snapshots == 1 && snapshotCopy == json::Dump(older), "repair: one snapshot, taken BEFORE the repair, holds the older build's file byte for byte");
        CHECK(RepairStateFilesWrittenByOlderBuilds(sp.dir) == 0, "repair: a second start finds nothing to repair");
        // A file put back by hand from a backup is OLDER than its shadow: the user's restore stands.
        writeText(path, json::Dump(older));
        CHECK(ageFile(path, 7200), "repair: (setup) the restored file keeps its old time (a copy does)");
        ResetStateDocumentsForTests();
        CHECK(RepairStateFilesWrittenByOlderBuilds(sp.dir) == 0 && !readDoc(path).Find(L"settings")->Find(L"voiceWorkerCommand"),
              "repair: a file restored from a backup (older than the shadow) is left as the user put it");
        // No shadow at all (the first run of a build with §17): nothing to repair, nothing written.
        const std::wstring layout = sp.dir + L"\\layout.json";
        writeText(layout, LR"j({"version":1,"boardFraction":0.5,"treeFraction":0.4})j");
        const int64_t before = lastWrite(layout);
        CHECK(RepairStateFilesWrittenByOlderBuilds(sp.dir) == 0 && lastWrite(layout) == before, "repair: a file without a shadow is not touched");
    }

    // ---- 11. the snapshots and the version-change check ----
    {
        ScratchProfile sp(L"am-compat-snap-");
        writeText(sp.dir + L"\\sessions.json", L"{\"version\":1,\"sessions\":[]}");
        writeText(sp.dir + L"\\session-store\\abc.json", L"{\"title\":\"T\"}");
        writeText(sp.dir + L"\\windows\\w1.json", L"{\"version\":1,\"window\":{}}");
        CHECK(ageFile(sp.dir + L"\\sessions.json", 600), "snapshot: (setup) an old file time");
        std::wstring summary;
        const std::wstring snap = SB::SnapshotProfileState(sp.dir, L"a test", L"t1", summary, false);
        CHECK(!snap.empty() && readText(snap + L"\\sessions.json") == L"{\"version\":1,\"sessions\":[]}" && readText(snap + L"\\session-store\\abc.json") == L"{\"title\":\"T\"}" &&
                  readText(snap + L"\\windows\\w1.json").size() > 0,
              "snapshot: the state files, the window records and the session store are copied");
        CHECK(lastWrite(snap + L"\\sessions.json") == lastWrite(sp.dir + L"\\sessions.json"), "snapshot: a copy keeps the file's time (a restore must look older than its shadow)");
        CHECK(summary.rfind(L"3 file(s)", 0) == 0, "snapshot: the summary counts the copies");
        CHECK(SB::ShadowPathFor(sp.dir, sp.dir + L"\\windows\\w1.json") == sp.dir + L"\\shadow\\windows\\w1.json" && SB::ShadowPathFor(sp.dir, L"C:\\elsewhere\\x.json").empty() &&
                  SB::ShadowPathFor(sp.dir, sp.dir + L"\\shadow\\x.json").empty() && SB::ShadowPathFor(sp.dir, sp.dir + L"\\backups\\x.json").empty(),
              "shadow path: inside the profile only, never a shadow of a shadow or of a backup");
        // Pruning: only OUR snapshots count (a folder without the marker README is never removed).
        std::filesystem::create_directories(std::filesystem::path{ sp.dir + L"\\backups\\00000000-000000 not ours" });
        std::wstring s2, s3;
        ::Sleep(1100); // one second apart: the folder names carry the time
        SB::SnapshotProfileState(sp.dir, L"a test", L"t2", s2, false);
        ::Sleep(1100);
        SB::SnapshotProfileState(sp.dir, L"a test", L"t3", s3, false);
        CHECK(SB::PruneSnapshots(sp.dir, 2) == 1 && !std::filesystem::exists(std::filesystem::path{ snap }) &&
                  std::filesystem::exists(std::filesystem::path{ sp.dir + L"\\backups\\00000000-000000 not ours" }),
              "prune: the oldest of OUR snapshots goes; a folder that is not ours stays");
        // The version-change check: a first run snapshots and records the build; the same build again does nothing.
        const std::wstring first = SB::SnapshotOnVersionChange(sp.dir, false);
        CHECK(first.rfind(L"[migrate] ", 0) == 0 && std::filesystem::exists(std::filesystem::path{ sp.dir + L"\\last-run.json" }),
              "version change: the first start of a build with the check snapshots and records the build");
        CHECK(SB::SnapshotOnVersionChange(sp.dir, false).empty(), "version change: the same build again takes no snapshot");
        writeText(sp.dir + L"\\last-run.json", L"{\"writer\":\"0.1.0.0 release\"}");
        const std::wstring changed = SB::SnapshotOnVersionChange(sp.dir, false);
        CHECK(changed.find(L"0.1.0.0 release to ") != std::wstring::npos, "version change: another build ran last - a snapshot, named from-to");
    }

    // ---- 12. the tag files keep what this version cannot read, and refuse a format they do not know ----
    {
        ScratchProfile sp(L"am-compat-tags-");
        writeText(sp.dir + L"\\tags.json", LR"j(["alpha",{"name":"future","color":"#123"},"beta"])j");
        CHECK(RegisterKnownTagIn(sp.dir, L"gamma"), "tags: an add into a registry with a newer entry goes through");
        const json::Value tags = readDoc(sp.dir + L"\\tags.json");
        CHECK(tags.type == json::Value::Type::Arr && tags.arr.size() == 4 && tags.arr[3].type == json::Value::Type::Obj && tags.arr[3].StrAt(L"name") == L"future",
              "tags: ...and the entry this version cannot read is written back");
        writeText(sp.dir + L"\\tags.json", LR"j({"version":2,"tags":["x"]})j");
        CHECK(!RegisterKnownTagIn(sp.dir, L"gamma") && readText(sp.dir + L"\\tags.json") == LR"j({"version":2,"tags":["x"]})j",
              "tags: a registry in a format this version does not know is not rewritten");
        writeText(sp.dir + L"\\tag-colors.json", LR"j({"alpha":"#FF112233","future":{"gradient":["#1","#2"]}})j");
        CHECK(SetTagColorIn(sp.dir, L"beta", L"#FF445566"), "colors: a pick into a file with a newer entry goes through");
        const json::Value colors = readDoc(sp.dir + L"\\tag-colors.json");
        CHECK(colors.StrAt(L"alpha") == L"#FF112233" && colors.StrAt(L"beta") == L"#FF445566" && colors.Find(L"future") && colors.Find(L"future")->type == json::Value::Type::Obj,
              "colors: ...and the entry this version cannot read is written back");
        writeText(sp.dir + L"\\tag-colors.json", L"[\"x\"]");
        CHECK(!SetTagColorIn(sp.dir, L"beta", L"#FF445566") && readText(sp.dir + L"\\tag-colors.json") == L"[\"x\"]",
              "colors: a file in a format this version does not know is not rewritten");
    }

    // ---- 13. the session store keeps a member it cannot carry IN PLACE ----
    {
        ScratchProfile sp(L"am-compat-store-");
        const std::wstring store = sp.dir + L"\\session-store";
        const std::wstring sid = L"5e55a0a0-0000-4000-8000-0000000000d1";
        writeText(store + L"\\" + sid + L".json", LR"j({"title":"T","future":{"x":1}})j");
        CHECK(SetSessionStoreFieldIn(store, sid, kSessionStoreFavoriteKey, L"1"), "store: a write into a record with a newer member goes through");
        const json::Value rec = readDoc(store + L"\\" + sid + L".json");
        CHECK(rec.StrAt(L"title") == L"T" && rec.StrAt(kSessionStoreFavoriteKey) == L"1" && rec.Find(L"future") && rec.Find(L"future")->NumAt(L"x") == 1,
              "store: ...and the record keeps the member (in place, not only in a kept copy)");
        CHECK(SetSessionStoreFieldIn(store, sid, kSessionStoreTitleKey, L"") && SetSessionStoreFieldIn(store, sid, kSessionStoreFavoriteKey, L""),
              "store: clearing every string key goes through");
        CHECK(std::filesystem::exists(std::filesystem::path{ store + L"\\" + sid + L".json" }) && readDoc(store + L"\\" + sid + L".json").Find(L"future"),
              "store: ...and the record is NOT deleted - it still holds the newer member");
        writeText(store + L"\\" + sid + L".json", LR"j({"tags":["a"],"other":[1]})j");
        CHECK(SetSessionStoreFieldIn(store, sid, kSessionStoreTagsKey, L"x,y"), "store: this version writing a key a newer build stored as a non-string");
        const std::wstring text = readText(store + L"\\" + sid + L".json");
        CHECK(text.find(L"\"tags\":\"x,y\"") != std::wstring::npos && text.find(L"[\"a\"]") == std::wstring::npos && text.find(L"\"other\":[1]") != std::wstring::npos,
              "store: ...writes its own value once (no duplicate key), and keeps the other member");
    }

    SetStateRepairSnapshotsInBackground(true);
}
