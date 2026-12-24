// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — VOICE.md §5.5: the session vocabulary of a dictated prompt (VoiceVocabulary.h) against the POC's
// reference (tools\voice-poc\vocab.py), through the goldens tests\voice\make_goldens.py wrote:
//   1. the rules per term: the squash key, the case split (Python's regex emulated, backtracking included), the generated
//      aliases, distinctive, hard;
//   2. the context terms mined from a sample CLAUDE.md (every filter: code-only spellings, shouted English, compounds of
//      everyday words, one-off mentions, two-letter acronyms);
//   3. six vocabularies (the glossary; a session's, with and without the owner's dictionary; a spoken SEARCH request's —
//      the fleet's folders and titles, VOICE.md §5.6 — at the default caps, with the owner's dictionary, and capped hard):
//      their terms, weights, sources and respell flags in order, Whisper's prompt at two budgets, the hotwords at two
//      limits, and the dictionary pass over 20 transcripts — the text AND the respellings it made; the search's default
//      caps are the reference's;
//   4. the owner's dictionary text read like the reference reads it;
//   5. properties the goldens do not spell out: the pass is idempotent, never rewrites an everyday word, keeps the
//      punctuation around a window, a search's fleet takes a slot only for a name that joins (a drive root, a judged name
//      and a lowercase one take none; the cap stops the reading), and nothing is asked that the reference never asked.
// The word test answers from tests\voice\plain_words.txt (the spell checker's answers the reference recorded), so this
// suite does not depend on the machine's dictionary; the live spell checker is VoiceSpellWords.h's (app-only).

#include "m5_tests.h"

#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../Json.h"
#include <shellapi.h> // CommandLineToArgvW: the command-line quoting is checked against Windows' own reader

#include "../MessagingVoice.h" // §21.43: where a voice note goes (TestVoiceNoteRoute)
#include "../VoiceCorrect.h"
#include "../VoiceRewrite.h"
#include "../VoiceProtocol.h"

#pragma comment(lib, "shell32.lib")
#include "../VoiceVocabulary.h"

using namespace Agentmaster;
using namespace Agentmaster::Voice;

namespace
{
    namespace fs = std::filesystem;

    /// <summary>The folder m5_tests.exe runs from (the fixtures sit in its voice\ subfolder, whatever the current folder).</summary>
    /// <returns>The folder; "." when the module path cannot be read.</returns>
    fs::path VoiceHarnessDir()
    {
        wchar_t buffer[MAX_PATH * 4]{};
        const DWORD n = ::GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
        if (n == 0 || n >= std::size(buffer))
        {
            return fs::path{ L"." };
        }
        return fs::path{ buffer }.parent_path();
    }

    /// <summary>A UTF-8 file as UTF-16 ("" when it cannot be read; the checks that need it then fail visibly).</summary>
    /// <param name="path">The file.</param>
    /// <returns>The text.</returns>
    std::wstring ReadVoiceUtf8(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (bytes.empty())
        {
            return {};
        }
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        std::wstring out(static_cast<size_t>((std::max)(n, 0)), L'\0');
        if (n > 0)
        {
            ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), out.data(), n);
        }
        return out;
    }

    /// <summary>
    /// The frozen dictionary: plain_words.txt's "spelling&lt;TAB&gt;1|0" lines as a WordTest. A spelling the reference never
    /// asked about is recorded in `unknown` (and answered "known": the safe answer), so a parity bug shows as a failed check
    /// rather than as a silently different golden.
    /// </summary>
    struct FrozenWords
    {
        std::map<std::wstring, bool> answers;
        std::set<std::wstring> unknown;

        /// <summary>The WordTest over this table (the table must outlive it).</summary>
        /// <returns>The test.</returns>
        WordTest Test()
        {
            return [this](std::wstring_view spelling) {
                const auto it = answers.find(std::wstring{ spelling });
                if (it == answers.end())
                {
                    unknown.insert(std::wstring{ spelling });
                    return true;
                }
                return it->second;
            };
        }
    };

    /// <summary>Reads plain_words.txt.</summary>
    /// <param name="text">The file's text.</param>
    /// <returns>The table.</returns>
    FrozenWords LoadFrozenWords(const std::wstring& text)
    {
        FrozenWords f;
        size_t start = 0;
        while (start < text.size())
        {
            size_t end = text.find(L'\n', start);
            if (end == std::wstring::npos)
            {
                end = text.size();
            }
            std::wstring line = text.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == L'\r')
            {
                line.pop_back();
            }
            const size_t tab = line.find(L'\t');
            if (tab != std::wstring::npos)
            {
                f.answers[line.substr(0, tab)] = line.substr(tab + 1) == L"1";
            }
        }
        return f;
    }

    /// <summary>A JSON array of strings as a vector.</summary>
    /// <param name="v">The array (anything else gives an empty vector).</param>
    /// <returns>The strings.</returns>
    std::vector<std::wstring> Strings(const json::Value* v)
    {
        std::vector<std::wstring> out;
        if (v && v->type == json::Value::Type::Arr)
        {
            for (const auto& e : v->arr)
            {
                out.push_back(e.AsStr());
            }
        }
        return out;
    }

    /// <summary>Prints a failed comparison's two sides (non-ASCII as \uXXXX, so the console cannot cut the line).</summary>
    /// <param name="what">What was compared.</param>
    /// <param name="expected">The golden.</param>
    /// <param name="actual">The port's value.</param>
    void ReportVoiceDiff(const std::wstring& what, const std::wstring& expected, const std::wstring& actual)
    {
        const auto esc = [](const std::wstring& s) {
            std::wstring out;
            for (const wchar_t c : s)
            {
                if (c < 0x80)
                {
                    out += c;
                }
                else
                {
                    wchar_t buf[8]{};
                    swprintf_s(buf, L"\\u%04X", static_cast<unsigned>(c));
                    out += buf;
                }
            }
            return out;
        };
        std::wprintf(L"    %s\n      expected: %s\n      actual:   %s\n", esc(what).c_str(), esc(expected).c_str(), esc(actual).c_str());
    }
}

void TestVoiceVocabulary()
{
    wprintf(L"== TestVoiceVocabulary (VOICE.md 5.5: the session vocabulary - rules, context terms, prompt, hotwords, the dictionary pass - vs vocab.py's goldens) ==\n");
    const fs::path dir = VoiceHarnessDir() / L"voice";
    const std::wstring goldensText = ReadVoiceUtf8(dir / L"vocab_goldens.json");
    const std::wstring sample = ReadVoiceUtf8(dir / L"context_sample.md");
    FrozenWords frozen = LoadFrozenWords(ReadVoiceUtf8(dir / L"plain_words.txt"));
    const auto goldens = json::Parse(goldensText);
    CHECK(goldens.has_value() && goldens->type == json::Value::Type::Obj, "voice\\vocab_goldens.json is there and parses");
    CHECK(!sample.empty() && !frozen.answers.empty(), "voice\\context_sample.md and voice\\plain_words.txt are there");
    if (!goldens || goldens->type != json::Value::Type::Obj)
    {
        return;
    }

    // ---- 1. the rules per term ----
    {
        const PlainWords plain{ frozen.Test() };
        int termsChecked = 0;
        if (const auto* terms = goldens->Find(L"terms"); terms && terms->type == json::Value::Type::Arr)
        {
            for (const auto& g : terms->arr)
            {
                const std::wstring term = g.StrAt(L"term");
                const auto aliases = SpokenAliases(term);
                const std::vector<std::wstring> gotAliases(aliases.begin(), aliases.end());
                const bool ok = Squash(term) == g.StrAt(L"squash") && CaseSplit(term) == Strings(g.Find(L"case_split")) &&
                                gotAliases == Strings(g.Find(L"aliases")) && IsDistinctive(term, plain) == g.BoolAt(L"distinctive") &&
                                IsHard(term, plain) == g.BoolAt(L"hard");
                if (!ok)
                {
                    ReportVoiceDiff(L"term " + term, L"(see vocab_goldens.json)", Squash(term) + L" | " + std::to_wstring(gotAliases.size()) + L" aliases | distinctive=" +
                                                                                   std::to_wstring(IsDistinctive(term, plain)) + L" hard=" + std::to_wstring(IsHard(term, plain)));
                }
                CHECK(ok, "a term's squash key, case split, aliases, distinctive and hard answers match the reference");
                ++termsChecked;
            }
        }
        CHECK(termsChecked >= 30, "the goldens pin 30+ terms one by one");
    }

    // ---- 2. the context terms of the sample CLAUDE.md ----
    {
        const PlainWords plain{ frozen.Test() };
        const auto got = ExtractContextTerms(sample, plain);
        std::vector<std::pair<std::wstring, int>> want;
        if (const auto* ctx = goldens->Find(L"context"))
        {
            if (const auto* terms = ctx->Find(L"terms"); terms && terms->type == json::Value::Type::Arr)
            {
                for (const auto& pair : terms->arr)
                {
                    if (pair.arr.size() == 2)
                    {
                        want.emplace_back(pair.arr[0].AsStr(), static_cast<int>(pair.arr[1].AsI64()));
                    }
                }
            }
        }
        if (got != want)
        {
            std::wstring a;
            for (const auto& [w, c] : got)
            {
                a += w + L":" + std::to_wstring(c) + L" ";
            }
            ReportVoiceDiff(L"context terms", L"(see vocab_goldens.json)", a);
        }
        CHECK(got == want, "the hard words mined from the sample CLAUDE.md, with their counts and order, match the reference");
        const auto has = [&](const wchar_t* w) { return std::any_of(got.begin(), got.end(), [&](const auto& p) { return p.first == w; }); };
        CHECK(has(L"ConPTY") && has(L"DuckDB") && has(L"MSIX") && has(L"UI"), "the hard names are kept (ConPTY, DuckDB, MSIX, and UI for being used 8+ times)");
        CHECK(!has(L"SessionState") && !has(L"TerminalPage") && !has(L"Scheduler"), "a compound of everyday words is not a context term");
        CHECK(!has(L"ON") && !has(L"NOT") && !has(L"BEFORE") && !has(L"USERPROFILE") && !has(L"English"), "shouted English, a long all-caps name and a proper noun are not");
        CHECK(!has(L"Get-AppxPackage") && !has(L"Debug-B") && !has(L"C2039") && !has(L"VM") && !has(L"Toolhelp"),
              "a cmdlet, a slot name, an error code, a rare two-letter acronym and a one-off mention are not");
        CHECK(!has(L"tabToken") && !has(L"kStateSettleMs") && !has(L"WriteAllUtf8") && !has(L"AgentmasterStateDir") && !has(L"SHGetKnownFolderPath") &&
                  !has(L"v9") && !has(L"m5") && !has(L"Xs"),
              "a name nobody dictates is not (lowerCamelCase, three or more word parts, two characters): they crowded Whisper's prompt");
    }

    // ---- 3. the vocabularies: the glossary; a session's, with and without the owner's dictionary; a spoken search's ----
    const std::wstring dictText = goldens->StrAt(L"dictionary_text");
    const auto dictionary = ParseDictionary(dictText);
    // MESSAGING.md §21.43 / VOICE.md §5.6: a note in the Search topic has no session; the fleet's folders and titles are its
    // vocabulary (SearchVocabulary), and the goldens carry the fleet they were computed from.
    const json::Value* searchArgs = goldens->Find(L"search_args");
    const std::vector<std::wstring> searchFolders = searchArgs ? Strings(searchArgs->Find(L"folders")) : std::vector<std::wstring>{};
    const std::vector<std::wstring> searchTitles = searchArgs ? Strings(searchArgs->Find(L"titles")) : std::vector<std::wstring>{};
    int searchVocabularies = 0;
    const auto build = [&](const std::wstring& name) -> VoiceVocabulary {
        if (name == L"builtin")
        {
            return VoiceVocabulary::Builtin(frozen.Test());
        }
        if (const json::Value* sargs = searchArgs ? searchArgs->Find(name) : nullptr; sargs && sargs->type == json::Value::Type::Obj)
        {
            ++searchVocabularies;
            const std::vector<DictionaryEntry> dict = sargs->BoolAt(L"dictionary") ? dictionary : std::vector<DictionaryEntry>{};
            if (sargs->BoolAt(L"defaults"))
            {
                // Built WITHOUT caps: the port's own defaults must give the reference's vocabulary (search_defaults pins them).
                return SearchVocabulary(frozen.Test(), searchFolders, searchTitles, dict);
            }
            return SearchVocabulary(frozen.Test(), searchFolders, searchTitles, dict, true, static_cast<size_t>(sargs->I64At(L"max_folders")),
                                    static_cast<size_t>(sargs->I64At(L"max_titles")));
        }
        const json::Value* args = goldens->Find(L"session_args") ? goldens->Find(L"session_args")->Find(name) : nullptr;
        const std::wstring workdir = args ? args->StrAt(L"workdir") : std::wstring{};
        const std::wstring title = args ? args->StrAt(L"title") : std::wstring{};
        const bool withDictionary = args && args->BoolAt(L"dictionary");
        return SessionVocabulary(frozen.Test(), workdir, title, sample, withDictionary ? dictionary : std::vector<DictionaryEntry>{});
    };
    if (const auto* vocabs = goldens->Find(L"vocabularies"); vocabs && vocabs->type == json::Value::Type::Obj)
    {
        for (const auto& [name, g] : vocabs->members)
        {
            const VoiceVocabulary v = build(name);
            // The terms, in order, with weight, source and respell flag.
            bool termsOk = true;
            const auto* terms = g.Find(L"terms");
            if (!terms || terms->arr.size() != v.Terms().size())
            {
                termsOk = false;
            }
            else
            {
                for (size_t i = 0; i < terms->arr.size(); ++i)
                {
                    const auto& t = terms->arr[i];
                    const auto& got = v.Terms()[i];
                    if (t.arr.size() != 4 || t.arr[0].AsStr() != got.text || t.arr[1].AsNum() != got.weight || t.arr[2].AsStr() != got.source ||
                        t.arr[3].AsBool() != got.respellSplit)
                    {
                        termsOk = false;
                        ReportVoiceDiff(name + L" term " + std::to_wstring(i), t.arr.empty() ? L"" : t.arr[0].AsStr(), got.text);
                        break;
                    }
                }
            }
            CHECK(termsOk, "a vocabulary's terms, weights, sources and respell flags match the reference, in order");
            const auto same = [&](const wchar_t* key, const std::wstring& actual) {
                const std::wstring want = g.StrAt(key);
                if (want != actual)
                {
                    ReportVoiceDiff(name + L" " + key, want, actual);
                }
                return want == actual;
            };
            CHECK(same(L"whisper_prompt", v.WhisperPrompt()), "Whisper's prompt matches the reference (highest weight last)");
            CHECK(same(L"whisper_prompt_200", v.WhisperPrompt(200)), "Whisper's prompt cut to 200 characters matches the reference (cut from the start, at a comma)");
            CHECK(same(L"hotwords", v.Hotwords()), "the hotwords match the reference (hard terms only, scores by weight)");
            CHECK(same(L"hotwords_10", v.Hotwords(2.0, 10)), "the hotwords cut to 10 match the reference");
            int applied = 0;
            if (const auto* cases = g.Find(L"apply"); cases && cases->type == json::Value::Type::Arr)
            {
                for (const auto& c : cases->arr)
                {
                    std::vector<VoiceReplacement> made;
                    const std::wstring out = v.Apply(c.StrAt(L"in"), &made);
                    std::vector<std::wstring> madeFlat;
                    for (const auto& m : made)
                    {
                        madeFlat.push_back(m.from + L"=>" + m.to);
                    }
                    std::vector<std::wstring> wantMade;
                    if (const auto* gm = c.Find(L"made"); gm && gm->type == json::Value::Type::Arr)
                    {
                        for (const auto& pair : gm->arr)
                        {
                            if (pair.arr.size() == 2)
                            {
                                wantMade.push_back(pair.arr[0].AsStr() + L"=>" + pair.arr[1].AsStr());
                            }
                        }
                    }
                    const bool ok = out == c.StrAt(L"out") && madeFlat == wantMade;
                    if (!ok)
                    {
                        ReportVoiceDiff(name + L" apply: " + c.StrAt(L"in"), c.StrAt(L"out"), out);
                    }
                    CHECK(ok, "the dictionary pass rewrites the transcript exactly as the reference does, with the same respellings");
                    // Idempotence: a second pass over the result changes nothing.
                    CHECK(v.Apply(out) == out, "the dictionary pass is idempotent");
                    ++applied;
                }
            }
            CHECK(applied >= 15, "every golden transcript was replayed");
        }
    }
    CHECK(searchVocabularies >= 3, "the spoken search's vocabularies were replayed (at the default caps, with the owner's dictionary, capped hard)");
    {
        const json::Value* d = goldens->Find(L"search_defaults");
        CHECK(d && static_cast<size_t>(d->I64At(L"max_folders")) == kSearchVocabularyMaxFolders &&
                  static_cast<size_t>(d->I64At(L"max_titles")) == kSearchVocabularyMaxTitles,
              "a spoken search's default caps (folder names, titles read) are the reference's");
    }

    // ---- 4. the owner's dictionary text ----
    {
        std::vector<std::wstring> got;
        for (const auto& e : dictionary)
        {
            std::wstring line = e.term + L"<-";
            for (const auto& t : e.triggers)
            {
                line += t + L"|";
            }
            got.push_back(line);
        }
        std::vector<std::wstring> want;
        if (const auto* d = goldens->Find(L"dictionary"); d && d->type == json::Value::Type::Arr)
        {
            for (const auto& pair : d->arr)
            {
                std::wstring line = (pair.arr.size() == 2 ? pair.arr[0].AsStr() : std::wstring{}) + L"<-";
                if (pair.arr.size() == 2)
                {
                    for (const auto& t : pair.arr[1].arr)
                    {
                        line += t.AsStr() + L"|";
                    }
                }
                want.push_back(line);
            }
        }
        CHECK(got == want, "the owner's dictionary text is read like the reference reads it (terms, '=>' triggers, comments and blanks skipped)");
    }

    // ---- 5. properties ----
    {
        const VoiceVocabulary v = SessionVocabulary(frozen.Test(), L"K:\\source\\Agentmaster", L"", sample, dictionary);
        CHECK(v.Apply(L"we go on and the server rejects it") == L"we go on and the server rejects it", "an everyday sentence passes through untouched");
        CHECK(v.Apply(L"(con PTY),") == L"(ConPTY),", "a window keeps the brackets and punctuation around it");
        CHECK(v.Apply(L"fluid boys said hi") == L"FluidVoice said hi", "the owner's own trigger respells (dictionary line 'fluid voice, fluid boys => FluidVoice')");
        CHECK(v.Apply(L"") == L"" && v.Apply(L"   ") == L"   ", "empty and blank transcripts come back as they were");
        CHECK(SessionVocabulary(frozen.Test(), L"K:\\", L"", L"").Terms().size() == VoiceVocabulary::Builtin(frozen.Test()).Terms().size(),
              "a drive root adds no folder name to the vocabulary");
        // A spoken search (SearchVocabulary): only the spellings the goldens asked about, so the frozen list answers each.
        const size_t builtinCount = VoiceVocabulary::Builtin(frozen.Test()).Terms().size();
        CHECK(SearchVocabulary(frozen.Test(), {}, {}).Terms().size() == builtinCount, "a search with no fleet (an empty registry) gets the glossary alone");
        const VoiceVocabulary fleet = SearchVocabulary(frozen.Test(), { L"K:\\", L"K:\\source\\Agentmaster", L"q:\\x\\agentmaster", L"K:\\source\\kvnode" }, {});
        CHECK(fleet.Terms().size() == builtinCount + 1 && fleet.Terms().back().text == L"Agentmaster" && fleet.Terms().back().weight == 3.0,
              "a drive root, a second clone of a name already judged (another case) and a lowercase name add nothing; the first spelling wins");
        const VoiceVocabulary one = SearchVocabulary(frozen.Test(), { L"K:\\source\\Agentmaster", L"C:\\Users\\me\\BetterClipboard" }, {}, {}, true, 1, 0);
        CHECK(one.Terms().size() == builtinCount + 1 && one.Terms().back().text == L"Agentmaster",
              "the folder-name cap counts names that JOINED: one name, and the folders after it are not read");
        CHECK(fleet.Apply(L"find the agent master sessions") == L"find the Agentmaster sessions",
              "a fleet folder's name is respelled from its spoken split, like a session's own folder");
    }
    if (!frozen.unknown.empty())
    {
        std::wstring list;
        for (const auto& w : frozen.unknown)
        {
            list += w + L" ";
        }
        ReportVoiceDiff(L"the port asked about spellings the reference never asked about", L"(none)", list);
    }
    CHECK(frozen.unknown.empty(), "the port asks the word test about exactly the spellings the reference asked about (no parity drift)");
}

void TestVoiceProtocol()
{
    wprintf(L"== TestVoiceProtocol (VOICE.md 6.2: the voice worker protocol - the request lines, the answer reader, the prompt text) ==\n");

    // ---- the request lines ----
    {
        const std::wstring hello = BuildHelloRequest(1);
        const auto doc = json::Parse(hello);
        CHECK(doc && doc->StrAt(L"op") == L"hello" && doc->I64At(L"id") == 1 && doc->I64At(L"v") == kVoiceProtocolVersion, "hello: op, id and version");
        const auto quit = json::Parse(BuildQuitRequest(9));
        CHECK(quit && quit->StrAt(L"op") == L"quit" && quit->I64At(L"id") == 9, "quit: op and id");

        VoiceWorkerRequest r;
        r.path = L"C:\\Users\\me\\.agentmaster\\messaging\\telegram\\voice\\14021.oga";
        r.language = L"en";
        r.prompt = L"A developer dictates.\nGlossary: \"ConPTY\", JSONL.";
        r.hotwords = L"ConPTY :2.5/JSONL :2.0";
        const std::wstring line = BuildTranscribeRequest(2, r);
        CHECK(line.find(L'\n') == std::wstring::npos && line.find(L'\r') == std::wstring::npos,
              "a transcribe request is ONE line even when its prompt holds a line break (the protocol is line-framed)");
        const auto t = json::Parse(line);
        CHECK(t && t->StrAt(L"op") == L"transcribe" && t->StrAt(L"path") == r.path && t->StrAt(L"prompt") == r.prompt &&
                  t->StrAt(L"hotwords") == r.hotwords && t->StrAt(L"language") == L"en",
              "transcribe: the path's backslashes, the prompt's quotes and line break and the hotwords round-trip through the line");
    }

    // ---- the answer reader ----
    {
        auto a = ParseWorkerAnswer(L"{\"v\":1,\"id\":2,\"ok\":true,\"text\":\"Check why the ConPTY host drops.\",\"audio_ms\":7480,\"decode_ms\":512,\"engine\":\"whisper-large-v3+prompt\"}");
        CHECK(a && a->ok && a->id == 2 && a->text == L"Check why the ConPTY host drops." && a->audioMs == 7480 && a->decodeMs == 512 &&
                  a->engine == L"whisper-large-v3+prompt",
              "a transcript answer: id, text, timings, engine");
        a = ParseWorkerAnswer(L"{\"v\":1,\"id\":1,\"ok\":true,\"engine\":\"parakeet-v2-beam+hotwords\",\"prompt\":false,\"hotwords\":true}");
        CHECK(a && a->ok && !a->takesPrompt && a->takesHotwords, "a hello answer: what the engine takes");
        CHECK(a && a->alternatives.empty(), "a single-engine answer has no alternatives");
        a = ParseWorkerAnswer(L"{\"v\":1,\"id\":5,\"ok\":true,\"text\":\"with a faulty lines\",\"alternatives\":[\"with a 40 lines\",\"\",7,\"third\"]}");
        CHECK(a && a->alternatives.size() == 2 && a->alternatives[0] == L"with a 40 lines" && a->alternatives[1] == L"third",
              "a fusion worker's other hearings are read; an empty or non-text entry is skipped, never an error");
        a = ParseWorkerAnswer(L"{\"v\":1,\"id\":3,\"ok\":false,\"error\":\"FileNotFoundError: x.oga\"}");
        CHECK(a && !a->ok && a->error == L"FileNotFoundError: x.oga", "a failure keeps the worker's reason");
        a = ParseWorkerAnswer(L"{\"id\":4,\"ok\":false}");
        CHECK(a && !a->ok && !a->error.empty(), "a failure without a reason still says something (never an empty error)");
        a = ParseWorkerAnswer(L"{\"ok\":false,\"error\":\"JSONDecodeError\"}");
        CHECK(a && a->id == 0 && !a->ok, "an answer without an id (a request the worker could not read) is read with id 0");
        CHECK(!ParseWorkerAnswer(L"Downloading model: 45%"), "a progress line is not an answer");
        CHECK(!ParseWorkerAnswer(L"{\"progress\":0.45}"), "a JSON object without 'ok' is not an answer");
        CHECK(!ParseWorkerAnswer(L"[1,2,3]") && !ParseWorkerAnswer(L""), "an array or an empty line is not an answer");
    }

    // ---- the prompt text ----
    {
        CHECK(NormalizeTranscriptForPrompt(L"  Check why\nthe  ConPTY\r\nhost\tdrops.  ") == L"Check why the ConPTY host drops.",
              "a transcript becomes one paragraph: trimmed, every run of white space one space");
        CHECK(NormalizeTranscriptForPrompt(L" \n\t ") == L"" && NormalizeTranscriptForPrompt(L"") == L"", "nothing heard stays empty");
        CHECK(NormalizeTranscriptForPrompt(L"a\x00A0" L"b") == L"a b", "a no-break space folds too (an engine's segment joint)");
        CHECK(NormalizeTranscriptForPrompt(L"\x05D1\x05D3\x05D9\x05E7\x05D4 \x05D0\x05D7\x05EA") == L"\x05D1\x05D3\x05D9\x05E7\x05D4 \x05D0\x05D7\x05EA",
              "a Hebrew transcript passes through unchanged");
    }
}

void TestVoiceCorrection()
{
    wprintf(L"== TestVoiceCorrection (VOICE.md 5.5: the correction layer - prompts vs llm_fix.py's goldens, the plausibility guard, the command line, the output) ==\n");
    const fs::path dir = VoiceHarnessDir() / L"voice";
    const auto goldens = json::Parse(ReadVoiceUtf8(dir / L"vocab_goldens.json"));
    FrozenWords frozen = LoadFrozenWords(ReadVoiceUtf8(dir / L"plain_words.txt"));
    const json::Value* g = goldens ? goldens->Find(L"correction") : nullptr;
    CHECK(g != nullptr, "the goldens carry the correction layer's cases");
    if (!g)
    {
        return;
    }

    // ---- the prompts, byte for byte ----
    CHECK(CorrectionSystemPrompt() == g->StrAt(L"system_prompt"), "the system prompt is llm_fix.py's SYSTEM_PROMPT verbatim");
    const std::wstring sample = ReadVoiceUtf8(dir / L"context_sample.md");
    const json::Value* args = goldens->Find(L"session_args") ? goldens->Find(L"session_args")->Find(L"session") : nullptr;
    const VoiceVocabulary session = SessionVocabulary(frozen.Test(), args ? args->StrAt(L"workdir") : L"", args ? args->StrAt(L"title") : L"", sample);
    CHECK(session.GlossaryLine(160) == g->StrAt(L"glossary_160") && session.GlossaryLine(5) == g->StrAt(L"glossary_5"),
          "the glossary line (highest weight first, 160 and 5 terms) matches the reference");
    if (const auto* cases = g->Find(L"cases"); cases && cases->type == json::Value::Type::Arr)
    {
        for (const auto& c : cases->arr)
        {
            std::vector<std::wstring> alts;
            if (const auto* a = c.Find(L"alternatives"))
            {
                for (const auto& x : a->arr)
                {
                    alts.push_back(x.AsStr());
                }
            }
            const std::wstring got = BuildCorrectionUserPrompt(c.StrAt(L"text"), session.GlossaryLine(5), alts);
            if (got != c.StrAt(L"user_prompt"))
            {
                ReportVoiceDiff(L"user prompt", c.StrAt(L"user_prompt"), got);
            }
            CHECK(got == c.StrAt(L"user_prompt"), "the user prompt (one transcript, or every engine's hearing labeled A, B, ...) matches the reference");
        }
    }

    // ---- the plausibility guard ----
    if (const auto* acc = g->Find(L"accept"); acc && acc->type == json::Value::Type::Arr)
    {
        for (const auto& c : acc->arr)
        {
            CHECK(AcceptCorrection(c.StrAt(L"before"), c.StrAt(L"after")) == c.BoolAt(L"accepted"),
                  "the guard takes a correction or keeps the transcript exactly as the reference does (blank, an answer, a cut)");
        }
    }

    // ---- the command line: every argument read back by Windows' own parser ----
    {
        const std::vector<std::wstring> tricky{
            L"plain", L"", L"two words", L"say \"hi\"", L"C:\\path with space\\", L"trailing\\\\", L"a\\\"b", L"line one\nline two",
            L"{\"verbose\":false,\"env\":{\"X\":\"1\"}}", L"\\\\server\\share\\x y",
        };
        for (const auto& arg : tricky)
        {
            const std::wstring line = L"x.exe " + QuoteCommandLineArg(arg);
            int argc = 0;
            LPWSTR* argv = ::CommandLineToArgvW(line.c_str(), &argc);
            const bool ok = argv && argc == 2 && std::wstring{ argv[1] } == arg;
            if (argv)
            {
                ::LocalFree(argv);
            }
            if (!ok)
            {
                ReportVoiceDiff(L"quoted argument", arg, line);
            }
            CHECK(ok, "an argument quoted for the command line reads back exactly (quotes, backslashes, spaces, line breaks, empty)");
        }
        const std::wstring all = L"claude.exe " + BuildCorrectionArgs(L"claude-sonnet-5-5", L"low", L"C:\\Users\\me\\.agentmaster\\voice\\correct-system.txt",
                                                                     L"Glossary: A, B\n\nTranscript:\nsay \"x\"\n");
        int argc = 0;
        LPWSTR* argv = ::CommandLineToArgvW(all.c_str(), &argc);
        std::vector<std::wstring> parsed;
        for (int i = 0; argv && i < argc; ++i)
        {
            parsed.emplace_back(argv[i]);
        }
        if (argv)
        {
            ::LocalFree(argv);
        }
        CHECK(parsed.size() == 21 && parsed[1] == L"-p" && parsed[3] == L"claude-sonnet-5-5" && parsed[10] == L"--system-prompt-file" &&
                  parsed[12] == L"--tools" && parsed[13].empty() && parsed[17].empty() &&
                  parsed[19] == L"{\"verbose\":false,\"env\":{\"CLAUDE_CODE_MAX_RETRIES\":\"2\",\"CLAUDE_CODE_RETRY_WATCHDOG\":\"0\",\"CLAUDE_CODE_EFFORT_LEVEL\":\"low\"}}" &&
                  parsed.back() == L"Glossary: A, B\n\nTranscript:\nsay \"x\"\n",
              "the whole correction command line reads back as the clean recipe's arguments, the user prompt last and intact");
    }

    // ---- the output reader ----
    {
        auto o = ParseCorrectionOutput(L"{\"type\":\"result\",\"is_error\":false,\"result\":\"Decode the note.\"}");
        CHECK(o.ok && o.text == L"Decode the note.", "a result object gives its text");
        o = ParseCorrectionOutput(L"[{\"type\":\"system\"},{\"type\":\"result\",\"is_error\":false,\"result\":\"Last.\"}]");
        CHECK(o.ok && o.text == L"Last.", "a verbose array gives its LAST object's text");
        o = ParseCorrectionOutput(L"{\"is_error\":true,\"result\":\"API Error: 529\"}");
        CHECK(!o.ok && o.error.find(L"API Error") != std::wstring::npos, "an error result is a failure with its reason");
        o = ParseCorrectionOutput(L"not json");
        CHECK(!o.ok && !o.error.empty(), "output that is not JSON is a failure");
        o = ParseCorrectionOutput(L"[]");
        CHECK(!o.ok, "an empty array is a failure");
    }
    CHECK(frozen.unknown.empty(), "the correction checks asked the word test about nothing the reference never asked");
}

// MESSAGING.md §21.66.8 — "say the change" (VoiceRewrite.h, pure): what the hidden claude is told and given, and how its answer is read. The
// call itself (VoiceCorrect.cpp) is not linked here.
void TestVoiceRewrite()
{
    wprintf(L"== TestVoiceRewrite (MESSAGING.md 21.66.8: a text changed by its owner's words - the prompts, the command line, the answer's readers) ==\n");
    using Agentmaster::Voice::BuildRewriteArgs;
    using Agentmaster::Voice::BuildRewriteInputLine;
    using Agentmaster::Voice::BuildRewriteUserPrompt;
    using Agentmaster::Voice::ReadRewriteAnswer;
    using Agentmaster::Voice::ReadRewriteStreamLine;

    // ---- what it is told ----
    const std::wstring& system = Agentmaster::Voice::RewriteSystemPrompt();
    CHECK(system.find(L"never answer it and never carry it out") != std::wstring::npos && system.find(L"<text> and </text>") != std::wstring::npos &&
              system.find(L"<cannot> and </cannot>") != std::wstring::npos && system.back() == L'.',
          "the prompt forbids carrying the text out, and names both ways to answer");
    CHECK(BuildRewriteUserPrompt(L"line one\nline <two>", L"make it \"shorter\"") ==
              L"<text>\nline one\nline <two>\n</text>\n\n<instruction>\nmake it \"shorter\"\n</instruction>",
          "the text and the instruction stand apart, both as they are");

    // ---- the command line and the one line on standard input ----
    {
        const std::wstring all = L"claude.exe " + BuildRewriteArgs(L"claude-sonnet-5-5", L"low", L"C:\\Users\\a b\\voice\\rewrite-system.txt");
        int argc = 0;
        LPWSTR* argv = ::CommandLineToArgvW(all.c_str(), &argc);
        std::vector<std::wstring> parsed;
        for (int i = 0; argv && i < argc; ++i)
        {
            parsed.emplace_back(argv[i]);
        }
        if (argv)
        {
            ::LocalFree(argv);
        }
        const auto after = [&parsed](std::wstring_view flag) -> std::wstring {
            for (size_t i = 0; i + 1 < parsed.size(); ++i)
            {
                if (parsed[i] == flag)
                {
                    return parsed[i + 1];
                }
            }
            return L"(missing)";
        };
        CHECK(parsed.size() > 1 && parsed[1] == L"-p" && after(L"--input-format") == L"stream-json" && after(L"--output-format") == L"stream-json" && after(L"--model") == L"claude-sonnet-5-5" &&
                  after(L"--system-prompt-file") == L"C:\\Users\\a b\\voice\\rewrite-system.txt" && after(L"--tools").empty() && after(L"--setting-sources").empty() &&
                  after(L"--permission-mode") == L"dontAsk" && after(L"--mcp-config") == L"{\"mcpServers\":{}}",
              "the call runs with no tools, no settings of the user's and no MCP server, its prompt on standard input");
        const auto settings = Agentmaster::json::Parse(after(L"--settings"));
        CHECK(settings && settings->Find(L"env") && settings->Find(L"env")->StrAt(L"CLAUDE_CODE_EFFORT_LEVEL") == L"low" && settings->Find(L"env")->StrAt(L"CLAUDE_CODE_MAX_RETRIES") == L"2",
              "its settings are one JSON object with the effort and the retries");
        const std::wstring prompt = BuildRewriteUserPrompt(L"a \"quoted\"\nline \\ \x05E9\x05DC\x05D5\x05DD", L"x");
        const std::wstring line = BuildRewriteInputLine(prompt);
        const auto doc = Agentmaster::json::Parse(line);
        CHECK(!line.empty() && line.back() == L'\n' && line.find(L'\n') == line.size() - 1 && doc && doc->StrAt(L"type") == L"user" && doc->Find(L"message") &&
                  doc->Find(L"message")->StrAt(L"role") == L"user" && doc->Find(L"message")->StrAt(L"content") == prompt,
              "the prompt goes in as ONE line that reads back whole");
    }

    // ---- the answer ----
    {
        auto r = ReadRewriteAnswer(L"<text>It is Tuesday.</text>", L"It is Thursday.");
        CHECK(r.ok && r.text == L"It is Tuesday." && r.error.empty(), "the text between the tags is the changed text");
        r = ReadRewriteAnswer(L"Here it is:\n<text>\n  two\nlines \n</text>\nAnything else?", L"x");
        CHECK(r.ok && r.text == L"two\nlines", "words around the tags are left out, and the blank edges inside them");
        r = ReadRewriteAnswer(L"<text>Put it between <text> and </text>, please.</text>", L"x");
        CHECK(r.ok && r.text == L"Put it between <text> and </text>, please.", "a text that names the tags itself survives");
        r = ReadRewriteAnswer(L"<cannot>The text names no city.</cannot>", L"x");
        CHECK(!r.ok && r.error == L"The text names no city." && r.text.empty(), "a reason is a refusal in Claude's words");
        bool refused = true;
        for (const wchar_t* bad : { L"I fixed the login bug.", L"", L"<text>", L"</text><text>", L"<text> \n </text>", L"<cannot></cannot>" })
        {
            const auto b = ReadRewriteAnswer(bad, L"fix the login bug");
            refused = refused && !b.ok && b.text.empty() && !b.error.empty();
        }
        CHECK(refused, "an answer without the tags, or with nothing between them, changes nothing (Claude carried the text out, or started to chat)");
        CHECK(ReadRewriteAnswer(L"<text>" + std::wstring(4040, L'x') + L"</text>", L"0123456789").ok && !ReadRewriteAnswer(L"<text>" + std::wstring(4041, L'x') + L"</text>", L"0123456789").ok,
              "an answer many times the text's length is something else than an edit");
    }

    // ---- the stream ----
    {
        CHECK(!ReadRewriteStreamLine(L"{\"type\":\"system\",\"tools\":[\"result\"]}") && !ReadRewriteStreamLine(L"{\"type\":\"assistant\"}") && !ReadRewriteStreamLine(L"") &&
                  !ReadRewriteStreamLine(L"\"result\" but no JSON"),
              "every line but the result line is passed by");
        auto r = ReadRewriteStreamLine(L"{\"type\":\"result\",\"is_error\":false,\"result\":\"<text>a\\nb</text>\"}");
        CHECK(r && r->ok && r->text == L"<text>a\nb</text>", "the result line carries the whole answer");
        r = ReadRewriteStreamLine(L"{\"type\":\"result\",\"is_error\":true,\"result\":\"You've hit your limit\"}");
        CHECK(r && !r->ok && r->error == L"Claude answered with an error: You've hit your limit", "an error says why");
        r = ReadRewriteStreamLine(L"{\"type\":\"result\",\"is_error\":true}");
        CHECK(r && !r->ok && r->error == L"Claude answered with an error", "with no words of its own when there are none");
    }
}

// MESSAGING.md §21.43 / VOICE.md §3 — where a voice note goes (MessagingVoice.h): where a TYPED message of its thread goes. The
// owner's report of 2026-10-28: a voice note sent in the chat's "All" view (which opens a new thread with it) was answered
// "this thread has no session", while a typed message there starts the session and becomes its first prompt. The owner's
// request of 2026-11-03: a voice note in the 🔎 Search topic was answered "reads typed searches only", while a typed message
// there is a search; it is now transcribed (the fleet's names as its vocabulary) and read as that search.
void TestVoiceNoteRoute()
{
    std::wprintf(L"\n== TestVoiceNoteRoute (MESSAGING.md 21.43: a voice note goes where a typed message of its thread goes - a new thread holds it for its session, the Search topic searches it) ==\n");
    using Msg::DecideVoiceNoteRoute;
    using Msg::VoiceNoteRoute;
    constexpr int64_t kSearch = 5;
    constexpr int64_t kNewThread = 37860; // the thread Telegram opened for the owner's note on 2026-10-28

    // ---- the route: the order _handleMessage reads a typed message in ----
    CHECK(DecideVoiceNoteRoute(false, false, kNewThread, kSearch, false) == VoiceNoteRoute::HoldForNewThread,
          "a note in a thread no session owns (one 'All' opened) is HELD by its new-thread wizard, like a typed first message");
    CHECK(DecideVoiceNoteRoute(false, false, kNewThread, 0, false) == VoiceNoteRoute::HoldForNewThread,
          "with no Search topic yet, a new thread still holds its note");
    CHECK(DecideVoiceNoteRoute(true, false, kNewThread, kSearch, false) == VoiceNoteRoute::Transcribe, "a session's topic transcribes the note now");
    CHECK(DecideVoiceNoteRoute(true, true, kNewThread, kSearch, false) == VoiceNoteRoute::HoldInBind,
          "a topic whose new-thread bind still hands over holds the note in the bind, behind what it holds (no 'send it again')");
    CHECK(DecideVoiceNoteRoute(false, false, 0, kSearch, false) == VoiceNoteRoute::RefuseMainView &&
              DecideVoiceNoteRoute(false, false, 0, 0, false) == VoiceNoteRoute::RefuseMainView,
          "the chat's main view (thread 0) refuses, with or without a Search topic");
    CHECK(DecideVoiceNoteRoute(false, false, kSearch, kSearch, false) == VoiceNoteRoute::TranscribeForSearch,
          "the Search topic transcribes the note now and reads it as a search request (until 2026-11-03 it refused: 'a search is typed')");
    CHECK(DecideVoiceNoteRoute(false, false, kSearch, kSearch, true) == VoiceNoteRoute::TranscribeForSearch,
          "the Search topic is read before the orphan mark, in _handleMessage's order");
    CHECK(DecideVoiceNoteRoute(false, false, kNewThread, kSearch, true) == VoiceNoteRoute::RefuseOrphanTopic,
          "a recreated topic's old thread refuses, pointing at the new topic");

    // ---- the refusals say where a note IS read; a route that takes the note answers nothing ----
    for (const VoiceNoteRoute r : { VoiceNoteRoute::Transcribe, VoiceNoteRoute::TranscribeForSearch, VoiceNoteRoute::HoldForNewThread, VoiceNoteRoute::HoldInBind })
    {
        CHECK(Msg::VoiceNoteRouteRefusalText(r).empty(), "a route that takes the note posts no refusal");
    }
    for (const VoiceNoteRoute r : { VoiceNoteRoute::RefuseMainView, VoiceNoteRoute::RefuseOrphanTopic })
    {
        const std::wstring t = Msg::VoiceNoteRouteRefusalText(r);
        CHECK(!t.empty() && t.find_first_of(L"<>&") == std::wstring::npos, "a refusal is posted, and holds nothing the HTML reply would read as markup");
        CHECK(t.find(L"no session") == std::wstring::npos, "no refusal blames a missing session any more (a new thread starts one)");
    }
    CHECK(Msg::VoiceNoteRouteRefusalText(VoiceNoteRoute::RefuseMainView).find(L"new thread") != std::wstring::npos,
          "the main view's answer says a new thread takes a note");
    CHECK(Msg::VoiceNoteRouteRefusalText(VoiceNoteRoute::RefuseMainView).find(L"Search") != std::wstring::npos,
          "the main view's answer says the Search topic takes a note too");

    // ---- VOICE.md §5.6: the titles a Search note's vocabulary reads (the open tabs', most recently active first) ----
    {
        const std::vector<Msg::VoiceSearchTitleSample> samples{
            { L"older tab", 100 }, { L"Agentmaster", 300 }, { L"agentmaster", 200 }, { L"   ", 400 }, { L"", 500 },
            { L" newest\r", 600 }, { L"tie A", 50 }, { L"tie B", 50 },
        };
        const std::vector<std::wstring> want{ L"newest", L"Agentmaster", L"older tab", L"tie A", L"tie B" };
        CHECK(Msg::OrderVoiceSearchTitles(samples) == want,
              "the most recent first, each once ignoring ASCII case (the newer spelling kept), trimmed, blanks dropped, ties in input order");
        CHECK(Msg::OrderVoiceSearchTitles({}).empty(), "no open tab: no title");
    }

    // ---- why a note cannot be read at all: asked at arrival, in this order ----
    CHECK(Msg::VoiceNoteUnreadableText(true, true, false, true, 300000).empty(), "voice on, a transcriber, a file under the cap: readable");
    CHECK(Msg::VoiceNoteUnreadableText(true, true, false, true, 0).empty(), "an unknown size (0) is readable: the download is capped anyway");
    CHECK(Msg::VoiceNoteUnreadableText(true, true, false, true, static_cast<int64_t>(Msg::kVoiceMaxBytes)).empty(), "a file of exactly 20 MB is readable");
    CHECK(Msg::VoiceNoteUnreadableText(true, true, false, true, static_cast<int64_t>(Msg::kVoiceMaxBytes) + 1).find(L"20 MB") != std::wstring::npos,
          "a file over 20 MB is refused at arrival, never after a folder pick");
    CHECK(Msg::VoiceNoteUnreadableText(false, false, true, false, 1 << 30).find(L"off") != std::wstring::npos, "voice notes off is said first");
    CHECK(Msg::VoiceNoteUnreadableText(true, false, true, false, 0).find(L"not available") != std::wstring::npos,
          "no transcriber (the m5 harness) is said before the rest");
    CHECK(Msg::VoiceNoteUnreadableText(true, true, true, false, 0).find(L"stopping") != std::wstring::npos, "a stopping bot is said before a missing file");
    CHECK(Msg::VoiceNoteUnreadableText(true, true, false, false, 0).find(L"no file") != std::wstring::npos, "a note with no file_id is refused");

    // ---- which messages are voice notes ----
    const auto parse = [](const wchar_t* text) { return json::Parse(text).value_or(json::Value{}); };
    std::wstring kind;
    CHECK(Msg::VoiceNoteMedia(parse(L"{\"message_id\":1,\"voice\":{\"file_id\":\"a\",\"duration\":8}}"), kind) && kind == L"voice", "a voice note is one");
    CHECK(Msg::VoiceNoteMedia(parse(L"{\"audio\":{\"file_id\":\"b\"}}"), kind) && kind == L"audio", "an audio file is one");
    CHECK(Msg::VoiceNoteMedia(parse(L"{\"video_note\":{\"file_id\":\"c\"}}"), kind) && kind == L"video_note", "a round video note is one");
    CHECK(!Msg::IsVoiceNoteMessage(parse(L"{\"text\":\"run the tests\"}")) && !Msg::IsVoiceNoteMessage(parse(L"{\"photo\":[{\"file_id\":\"d\"}]}")),
          "a typed message and a photo are not");
    CHECK(!Msg::IsVoiceNoteMessage(parse(L"{\"voice\":\"not an object\"}")), "a malformed voice field is not one");
}

// MESSAGING.md §21.43 / §21.30 "Your words in full" — the 🎤 echo under a voice note (BuildVoiceEchoPages): until 2026-12-21 a
// transcript past 3,500 characters was cut with "…"; now the echo is never cut — a long one goes on in the next messages.
void TestVoiceEchoPages()
{
    std::wprintf(L"\n== TestVoiceEchoPages (MESSAGING.md 21.43: the voice note's echo shows the whole transcript, over several messages when it must) ==\n");
    using Msg::BuildVoiceEchoPages;

    // ---- a usual note: ONE message, exactly the echo it always was ----
    CHECK(BuildVoiceEchoPages(L"Run the tests & <check> them", L"") == std::vector<std::wstring>{ L"\U0001F3A4 <i>Run the tests &amp; &lt;check&gt; them</i>" },
          "a short transcript is one echo, '🎤 ' and the words in italics, escaped");
    CHECK(BuildVoiceEchoPages(L"Run the tests", L"claude.exe not found") ==
              std::vector<std::wstring>{ L"\U0001F3A4 <i>Run the tests</i>\n\x26A0\xFE0F not corrected: claude.exe not found" },
          "a failed correction says so under the words, as before");
    CHECK(BuildVoiceEchoPages(L"one\ntwo", L"") == std::vector<std::wstring>{ L"\U0001F3A4 <i>one</i>\n<i>two</i>" }, "the transcript's line breaks are kept, each line in its tags");

    // ---- a long note (about ten minutes of speech): every word, over several messages ----
    std::wstring spoken;
    for (int i = 0; spoken.size() < 9000; ++i)
    {
        spoken += (i ? L" " : L"") + std::wstring{ (i % 9 == 0) ? L"R&D" : (i % 13 == 0 ? L"\U0001F4C4" : L"session") };
    }
    const auto pages = BuildVoiceEchoPages(spoken, L"timed out");
    bool inBudget = true;
    bool headed = true;
    bool pointed = true;
    std::wstring back;
    for (size_t i = 0; i < pages.size(); ++i)
    {
        const std::wstring& page = pages[i];
        inBudget = inBudget && page.size() <= Msg::kVoiceEchoPageMaxChars;
        headed = headed && (i == 0 ? page.rfind(L"\U0001F3A4 <i>", 0) == 0
                                   : page.rfind(L"\x21AA\xFE0F \U0001F3A4 <i>continued</i> \x00B7 " + std::to_wstring(i + 1) + L" of " + std::to_wstring(pages.size()) + L"\n<i>", 0) == 0);
        pointed = pointed && ((i + 1 < pages.size()) == (page.find(L"continued below") != std::wstring::npos));
        // The words: every italic span but the bot's own ("continued", "continued below").
        for (size_t a = page.find(L"<i>"); a != std::wstring::npos; a = page.find(L"<i>", a + 3))
        {
            const size_t b = page.find(L"</i>", a);
            const std::wstring span = Msg::TgStripTags(std::wstring_view{ page }.substr(a + 3, b - a - 3));
            if (span != L"continued" && span != L"continued below")
            {
                back += span;
            }
        }
    }
    CHECK(pages.size() >= 3 && inBudget, "a 9,000-character transcript goes over three or more echo messages, each within the budget");
    CHECK(headed && pointed, "the first echo looks as always; each next one is headed 'continued · k of n'; all but the last point on");
    CHECK(back == spoken && pages.back().find(L"not corrected: timed out") != std::wstring::npos && spoken.find(L"\x2026") == std::wstring::npos,
          "the echoes' words put together are the transcript, character for character, and the failed correction is said last");
}
