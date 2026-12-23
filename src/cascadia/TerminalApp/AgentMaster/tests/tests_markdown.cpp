// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: MARKDOWN BLOCKS — the transcript overlay's Markdown flattener
// (AgentMaster/MarkdownBlocks.{h,cpp}: cmark's tree walked once into flat render blocks, each carrying the
// quotes / list items around it). Pins what the overlay's XAML builder relies on: block kinds and order,
// the container chain + ids (a quote bar runs through the gap between two paragraphs of ONE quote, never
// across two quotes), list markers (only on an item's first block; numbered lists keep their numbers and
// share one marker width), the gaps MdGapAbove picks, raw HTML kept as text, soft breaks kept as line
// breaks, the caps, a real transcript_turns golden parsed end to end, the TOOL AREAS the overlay folds
// (MdFindToolAreas / MdToolAreaFoldable / MdToolAreaSummary — which lists are areas, the item counts, the
// "(no tool calls)" note, the summary text) over an inline fixture and five goldens, and the SESSION CHAIN
// LINKS (MdFindSessionChain / MdFindSessionRefs / MdSessionHeadingNumber — which list is the chain, which
// heading is each session's, which "session N" mentions the overlay links: never inside a word, a code span
// or a quoted title, never past 4096, only where the session has a heading) over an inline fixture, the
// edge cases and four chain goldens. Plus the overlay's ITEMS (TestTranscriptItems, AgentMaster/TranscriptItems.h:
// what a virtualized view builds and releases): the model held, item by item, to a restatement of the old
// sequential build's walk over an inline fixture, a Diff tab fixture and all 55 goldens; the shared block helpers;
// the estimates.
//
// cmark is the one dependency the rest of the harness doesn't have: run-m5-tests.bat compiles this test
// for real only when it finds cmark in the vcpkg tree a full msbuild installs (obj\x64\vcpkg — it defines
// AM_HAVE_CMARK and links cmark.lib); otherwise the entry point reports a skip, so the suite never fails
// to build for want of a build tree. Shared CHECK/fixtures/decls live in m5_tests.h.
#include "m5_tests.h"

#ifdef AM_HAVE_CMARK

#include "../MarkdownBlocks.h"
#include "../TranscriptItems.h" // the overlay's items: the old build's walk made once, the shapes, the estimates (TestTranscriptItems)

#include <fstream>
#include <iterator> // std::size / istreambuf_iterator

namespace
{
    namespace fs = std::filesystem;

    // The concatenated text of a block's runs (what the overlay's TextBlock shows, styles aside).
    std::wstring BlockText(const MdBlock& block)
    {
        std::wstring text;
        for (const auto& run : block.runs)
        {
            text += run.text;
        }
        return text;
    }

    // The folder m5_tests.exe lives in (the turns\expected goldens sit beside it); "." when unreadable.
    fs::path MarkdownHarnessDir()
    {
        wchar_t buffer[MAX_PATH * 4]{};
        const DWORD n = ::GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
        if (n == 0 || n >= std::size(buffer))
        {
            return fs::path{ L"." };
        }
        return fs::path{ buffer }.parent_path();
    }

    // A UTF-8 file as UTF-16 ("" when it can't be read — the caller's checks then fail visibly).
    std::wstring ReadUtf8File(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (bytes.empty())
        {
            return {};
        }
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        if (n <= 0)
        {
            return {};
        }
        std::wstring out(static_cast<size_t>(n), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), out.data(), n);
        return out;
    }

    // The tool areas of one turns\expected golden (read + parsed + found), for the fold checks. An
    // unreadable golden yields no areas — the caller's size checks then fail visibly.
    // Parameters: leaf — the golden's file name, e.g. L"agents-c1c1c1c1-default.md".
    std::vector<MdToolArea> GoldenToolAreas(const wchar_t* leaf)
    {
        const auto text = ReadUtf8File(MarkdownHarnessDir() / L"turns" / L"expected" / leaf);
        return MdFindToolAreas(ParseMarkdownBlocks(text).blocks);
    }

    // How many of `areas` the overlay folds (MdToolAreaFoldable).
    size_t CountFoldable(const std::vector<MdToolArea>& areas)
    {
        size_t n = 0;
        for (const auto& area : areas)
        {
            n += MdToolAreaFoldable(area) ? 1 : 0;
        }
        return n;
    }

    // One turns\expected golden, read + parsed, for the session-chain checks. An unreadable golden parses
    // to no blocks — the caller's checks then fail visibly.
    // Parameters: leaf — the golden's file name, e.g. L"chain-a4a4a4a4-default.md".
    std::vector<MdBlock> GoldenBlocks(const wchar_t* leaf)
    {
        return ParseMarkdownBlocks(ReadUtf8File(MarkdownHarnessDir() / L"turns" / L"expected" / leaf)).blocks;
    }

    // The mentions the transcript overlay turns into links in block `index` — AgentTranscriptOverlay::
    // _BuildNext's rule, kept here in step with it: only a block of the chain list, and only a mention whose
    // session has a heading to scroll to.
    // Parameters: blocks / chain — a parsed level and its MdFindSessionChain; index — the block.
    // Returns the linked mentions in text order; empty outside the chain list.
    std::vector<MdSessionRef> OverlaySessionLinks(const std::vector<MdBlock>& blocks, const MdSessionChain& chain, size_t index)
    {
        std::vector<MdSessionRef> links;
        if (index < chain.first || index >= chain.end || index >= blocks.size())
        {
            return links;
        }
        for (const auto& ref : MdFindSessionRefs(blocks[index]))
        {
            if (ref.session < chain.headings.size() && chain.headings[ref.session] != kMdNoBlock)
            {
                links.push_back(ref);
            }
        }
        return links;
    }

    // The session numbers of `refs`, in order — the compact form the checks compare.
    std::vector<size_t> RefSessions(const std::vector<MdSessionRef>& refs)
    {
        std::vector<size_t> sessions;
        for (const auto& ref : refs)
        {
            sessions.push_back(ref.session);
        }
        return sessions;
    }

    // Every link the overlay would draw over the whole chain list (OverlaySessionLinks for each row).
    size_t CountOverlaySessionLinks(const std::vector<MdBlock>& blocks, const MdSessionChain& chain)
    {
        size_t n = 0;
        for (size_t i = chain.first; i < chain.end; ++i)
        {
            n += OverlaySessionLinks(blocks, chain, i).size();
        }
        return n;
    }
}

#endif // AM_HAVE_CMARK

void TestMarkdownBlocks()
{
    std::wprintf(L"\n[MarkdownBlocks]\n");
#ifndef AM_HAVE_CMARK
    std::wprintf(L"  [info] skipped: cmark not found under obj\\x64\\vcpkg (run one full msbuild of the solution, then re-run)\n");
#else
    // ---- empty input ----
    {
        CHECK(ParseMarkdownBlocks(L"").blocks.empty(), "md: an empty document has no blocks");
        CHECK(ParseMarkdownBlocks(L"   \n\n  \n").blocks.empty(), "md: a whitespace-only document has no blocks");
    }

    // ---- a transcript_turns turn: heading, speaker label, quoted message (soft break kept) ----
    {
        const auto r = ParseMarkdownBlocks(L"### Turn 1 \x00B7 Jan 02 10:00\n\n**\x276F User**\n> list the files\n> and run the scan\n");
        CHECK(!r.failed && r.blocks.size() == 3, "md: heading + label + quote -> 3 blocks");
        if (r.blocks.size() == 3)
        {
            CHECK(r.blocks[0].kind == MdBlockKind::Heading && r.blocks[0].headingLevel == 3, "md: ### is a level-3 heading");
            CHECK(BlockText(r.blocks[0]) == L"Turn 1 \x00B7 Jan 02 10:00", "md: heading text");
            CHECK(MdIsLabelParagraph(r.blocks[1]), "md: **U+276F User** is a label line");
            CHECK(r.blocks[1].runs.size() == 1 && (r.blocks[1].runs[0].style & kMdBold) != 0, "md: the label is one bold run");
            CHECK(r.blocks[2].containers.size() == 1 && r.blocks[2].containers[0].kind == MdContainerKind::Quote, "md: the message sits in one quote");
            CHECK(BlockText(r.blocks[2]) == L"list the files\nand run the scan", "md: a soft break stays a line break");
            CHECK(MdGapAbove(nullptr, r.blocks[0]) == 0.0, "md: no gap above the first block");
            CHECK(MdGapAbove(&r.blocks[0], r.blocks[1]) == 6.0, "md: the block under a heading sits close");
            CHECK(MdGapAbove(&r.blocks[1], r.blocks[2]) == 4.0, "md: the block under a label sits close");
        }
        // Full / Max: the stats line follows the label with ONE newline, so CommonMark folds both into one
        // paragraph — it must still count as a label (first line bold), and the list under it sit close.
        const auto stats = ParseMarkdownBlocks(L"**\x25CF Claude**\n_3 tool calls \x00B7 1m 30s_\n- \xD83D\xDCAC looking\n"); // the speech-balloon narration glyph as its UTF-16 surrogate pair (one \x escape holds 16 bits)
        CHECK(stats.blocks.size() == 2 && MdIsLabelParagraph(stats.blocks[0]), "md: a label with a folded stats line is still a label");
        CHECK(stats.blocks.size() == 2 && MdGapAbove(&stats.blocks[0], stats.blocks[1]) == 4.0, "md: the list under a label + stats sits close");
        CHECK(!MdIsLabelParagraph(ParseMarkdownBlocks(L"**\x25CF finder-a** \x00B7 teammate \x00B7 scan").blocks.front()), "md: bold + plain text on the first line is not a label");
        MdParseOptions joined;
        joined.softBreaksAsLineBreaks = false;
        const auto j = ParseMarkdownBlocks(L"a\nb", joined);
        CHECK(j.blocks.size() == 1 && BlockText(j.blocks[0]) == L"a b", "md: soft breaks as spaces when asked");
    }

    // ---- a tight list with a nested list: markers, continuation, gaps ----
    {
        const auto r = ParseMarkdownBlocks(L"- one\n- two\n  - nested\n- three\n");
        CHECK(r.blocks.size() == 4, "md: tight list -> 4 paragraphs");
        if (r.blocks.size() == 4)
        {
            const auto& b = r.blocks;
            CHECK(b[0].containers.size() == 1 && b[0].containers[0].kind == MdContainerKind::Item && b[0].containers[0].marker == L"\x2022", "md: first item shows a bullet");
            CHECK(b[0].containers[0].tightList, "md: the list is tight");
            CHECK(b[1].containers.size() == 1 && b[1].containers[0].marker == L"\x2022", "md: second item shows a bullet");
            CHECK(b[2].containers.size() == 2, "md: the nested item sits inside item two");
            CHECK(b[2].containers.size() == 2 && b[2].containers[0].marker.empty() && b[2].containers[0].id == b[1].containers[0].id,
                  "md: item two's later block carries no marker (same container id)");
            CHECK(b[2].containers.size() == 2 && b[2].containers[1].marker == L"\x25E6", "md: a nested bullet steps to the hollow glyph");
            CHECK(b[0].containers[0].listId == b[3].containers[0].listId && b[0].containers[0].id != b[3].containers[0].id,
                  "md: sibling items share the list id, not the item id");
            CHECK(MdGapAbove(&b[0], b[1]) == 3.0, "md: tight sibling items are packed");
            CHECK(MdGapAbove(&b[1], b[2]) == 3.0, "md: a nested tight list starts packed");
            CHECK(MdGapAbove(&b[2], b[3]) == 3.0, "md: back to the outer list, still packed");
            CHECK(MdSharedContainerDepth(b[1], b[2]) == 1, "md: item two is shared with its nested list");
        }
        const auto loose = ParseMarkdownBlocks(L"- one\n\n- two\n");
        CHECK(loose.blocks.size() == 2 && !loose.blocks[0].containers.empty() && !loose.blocks[0].containers[0].tightList, "md: a blank line makes the list loose");
        CHECK(loose.blocks.size() == 2 && MdGapAbove(&loose.blocks[0], loose.blocks[1]) == 8.0, "md: loose items get paragraph spacing");
    }

    // ---- ordered lists keep their numbers and one marker width ----
    {
        const auto r = ParseMarkdownBlocks(L"9. nine\n10. ten\n");
        CHECK(r.blocks.size() == 2, "md: ordered list -> 2 items");
        if (r.blocks.size() == 2)
        {
            CHECK(r.blocks[0].containers[0].ordered && r.blocks[0].containers[0].marker == L"9.", "md: the first number is kept");
            CHECK(r.blocks[1].containers[0].marker == L"10.", "md: numbering continues");
            CHECK(r.blocks[0].containers[0].markerChars == 3 && r.blocks[1].containers[0].markerChars == 3, "md: both items size for the widest marker (10.)");
        }
        const auto paren = ParseMarkdownBlocks(L"1) a\n2) b\n");
        CHECK(paren.blocks.size() == 2 && paren.blocks[1].containers[0].marker == L"2)", "md: a paren delimiter is kept");
    }

    // ---- quotes: one quote's paragraphs share it; two quotes don't ----
    {
        const auto one = ParseMarkdownBlocks(L"> a\n>\n> b\n");
        CHECK(one.blocks.size() == 2 && MdSharedContainerDepth(one.blocks[0], one.blocks[1]) == 1, "md: two paragraphs of one quote share it");
        CHECK(one.blocks.size() == 2 && MdGapAbove(&one.blocks[0], one.blocks[1]) == 8.0, "md: a quote's paragraphs keep paragraph spacing");
        const auto two = ParseMarkdownBlocks(L"> a\n\n> b\n");
        CHECK(two.blocks.size() == 2 && MdSharedContainerDepth(two.blocks[0], two.blocks[1]) == 0, "md: two separate quotes share nothing");
        const auto nested = ParseMarkdownBlocks(L"> outer\n>\n> > inner\n");
        CHECK(nested.blocks.size() == 2 && nested.blocks[1].containers.size() == 2, "md: a nested quote has two containers");
        const auto listInQuote = ParseMarkdownBlocks(L"> - x\n> - y\n");
        CHECK(listInQuote.blocks.size() == 2 && listInQuote.blocks[0].containers.size() == 2 &&
                  listInQuote.blocks[0].containers[0].kind == MdContainerKind::Quote && listInQuote.blocks[0].containers[1].kind == MdContainerKind::Item,
              "md: a list inside a quote nests outermost-first");
    }

    // ---- raw HTML is kept as text ----
    {
        const auto inlineHtml = ParseMarkdownBlocks(L"use List<int> here");
        CHECK(inlineHtml.blocks.size() == 1 && BlockText(inlineHtml.blocks[0]) == L"use List<int> here", "md: inline HTML is kept, plain");
        const auto blockHtml = ParseMarkdownBlocks(L"<details>\nsome text\n</details>\n");
        CHECK(blockHtml.blocks.size() == 1 && blockHtml.blocks[0].rawHtml, "md: an HTML block becomes a raw-HTML paragraph");
        CHECK(blockHtml.blocks.size() == 1 && !blockHtml.blocks[0].runs.empty() && (blockHtml.blocks[0].runs[0].style & kMdCode) != 0 &&
                  BlockText(blockHtml.blocks[0]).find(L"<details>") != std::wstring::npos,
              "md: the HTML block keeps its literal text, monospace");
    }

    // ---- code, rule, inline styles, links, images ----
    {
        const auto code = ParseMarkdownBlocks(L"```bash title=x\nls -la\npwd\n```\n");
        CHECK(code.blocks.size() == 1 && code.blocks[0].kind == MdBlockKind::Code, "md: a fenced block is Code");
        CHECK(code.blocks.size() == 1 && code.blocks[0].code == L"ls -la\npwd", "md: code without the trailing newline");
        CHECK(code.blocks.size() == 1 && code.blocks[0].info == L"bash", "md: the info string's first word is the language");
        // The rest of the info string (MdBlock::infoRest): the transcript overlay's Diff tab reads its file and what the block
        // is from it ("```diff <file> · <what>", TRANSCRIPT_OVERLAY.md 3l) - a tilde fence carries a backtick in it.
        CHECK(code.blocks.size() == 1 && code.blocks[0].infoRest == L"title=x", "md: the info string after its first word is kept too");
        const auto diff = ParseMarkdownBlocks(L"````diff src/a b.py \x00B7 2 edits\n--- a\n+++ b\n````\n");
        CHECK(diff.blocks.size() == 1 && diff.blocks[0].info == L"diff" && diff.blocks[0].infoRest == L"src/a b.py \x00B7 2 edits" &&
                  diff.blocks[0].code == L"--- a\n+++ b",
              "md: a diff fence's info keeps its file (spaces and all) and its description");
        const auto tilde = ParseMarkdownBlocks(L"~~~diff we`ird.txt\n-a\n+b\n~~~\n");
        CHECK(tilde.blocks.size() == 1 && tilde.blocks[0].kind == MdBlockKind::Code && tilde.blocks[0].info == L"diff" && tilde.blocks[0].infoRest == L"we`ird.txt",
              "md: a tilde fence's info may hold a backtick");
        const auto bare = ParseMarkdownBlocks(L"```\nx\n```\n");
        CHECK(bare.blocks.size() == 1 && bare.blocks[0].info.empty() && bare.blocks[0].infoRest.empty(), "md: a fence with no info has neither part");
        const auto rule = ParseMarkdownBlocks(L"a\n\n---\n\nb\n");
        CHECK(rule.blocks.size() == 3 && rule.blocks[1].kind == MdBlockKind::Rule, "md: a thematic break is a Rule");
        CHECK(rule.blocks.size() == 3 && MdGapAbove(&rule.blocks[0], rule.blocks[1]) == 6.0, "md: a rule gets a little more air");

        const auto styled = ParseMarkdownBlocks(L"**bold** and *it* and `code` and [link](https://example.com/x)");
        CHECK(styled.blocks.size() == 1, "md: one styled paragraph");
        if (styled.blocks.size() == 1)
        {
            const auto& runs = styled.blocks[0].runs;
            CHECK(runs.size() == 7, "md: seven runs (styled pieces + plain joins)");
            if (runs.size() == 7)
            {
                CHECK(runs[0].text == L"bold" && runs[0].style == kMdBold, "md: bold run");
                CHECK(runs[1].text == L" and " && runs[1].style == 0, "md: plain join");
                CHECK(runs[2].text == L"it" && runs[2].style == kMdItalic, "md: italic run");
                CHECK(runs[4].text == L"code" && runs[4].style == kMdCode, "md: code span");
                CHECK(runs[6].text == L"link" && runs[6].style == kMdLink && runs[6].url == L"https://example.com/x", "md: link run + url");
            }
        }
        const auto image = ParseMarkdownBlocks(L"![a chart](https://example.com/c.png)");
        CHECK(image.blocks.size() == 1 && BlockText(image.blocks[0]) == L"[image: a chart]", "md: an image is never fetched - it reads [image: alt]");
        CHECK(image.blocks.size() == 1 && !image.blocks[0].runs.empty() && image.blocks[0].runs[0].url == L"https://example.com/c.png", "md: ...linked to its URL");
    }

    // ---- an empty list item still shows its marker ----
    {
        const auto r = ParseMarkdownBlocks(L"-\n- x\n");
        CHECK(r.blocks.size() == 2 && r.blocks[0].runs.empty() && !r.blocks[0].containers.empty() && r.blocks[0].containers[0].marker == L"\x2022",
              "md: an empty item emits an empty paragraph carrying its bullet");
    }

    // ---- the caps ----
    {
        MdParseOptions capped;
        capped.maxBlocks = 2;
        const auto r = ParseMarkdownBlocks(L"a\n\nb\n\nc\n", capped);
        CHECK(r.blocks.size() == 2 && r.truncatedBlocks, "md: maxBlocks stops the walk and flags it");
        MdParseOptions narrow;
        narrow.maxBlockChars = 5;
        const auto t = ParseMarkdownBlocks(L"abcdefghij", narrow);
        CHECK(t.blocks.size() == 1 && BlockText(t.blocks[0]) == L"abcde" && t.blocks[0].truncated, "md: maxBlockChars cuts the block and flags it");
        const auto c = ParseMarkdownBlocks(L"```\n0123456789\n```\n", narrow);
        CHECK(c.blocks.size() == 1 && c.blocks[0].code == L"01234" && c.blocks[0].truncated, "md: maxBlockChars cuts a code block too");
    }

    // ---- GitHub-style pipe tables (MdParseOptions::tables): off by default, GFM's rules when on ----
    {
        // The cell text of row `r`, column `c` (its runs joined), or "<missing>" past the table's edge.
        const auto cell = [](const MdBlock& table, size_t r, size_t c) {
            if (r >= table.tableRows.size() || c >= table.tableRows[r].cells.size())
            {
                return std::wstring{ L"<missing>" };
            }
            std::wstring text;
            for (const auto& run : table.tableRows[r].cells[c])
            {
                text += run.text;
            }
            return text;
        };
        MdParseOptions tables;
        tables.tables = true;
        const std::wstring simple = L"| Name | Count | Note |\n|:--|:-:|--:|\n| **a** | `1` | x |\n| b | 2 |\n";

        const auto off = ParseMarkdownBlocks(simple);
        CHECK(off.blocks.size() == 1 && off.blocks[0].kind == MdBlockKind::Paragraph,
              "md tables: off (the default), a table stays one paragraph - every other caller's blocks are unchanged");

        const auto on = ParseMarkdownBlocks(simple, tables);
        CHECK(on.blocks.size() == 1 && on.blocks[0].kind == MdBlockKind::Table, "md tables: on, the paragraph becomes one Table block");
        if (on.blocks.size() == 1 && on.blocks[0].kind == MdBlockKind::Table)
        {
            const auto& t = on.blocks[0];
            CHECK(t.tableAlign.size() == 3 && t.tableAlign[0] == MdAlign::Left && t.tableAlign[1] == MdAlign::Center && t.tableAlign[2] == MdAlign::Right,
                  "md tables: the delimiter row's colons give each column's alignment");
            CHECK(t.tableRows.size() == 3 && cell(t, 0, 0) == L"Name" && cell(t, 0, 2) == L"Note", "md tables: the header row comes first, trimmed");
            CHECK(cell(t, 1, 0) == L"a" && !t.tableRows[1].cells[0].empty() && (t.tableRows[1].cells[0][0].style & kMdBold) != 0 &&
                      cell(t, 1, 1) == L"1" && (t.tableRows[1].cells[1][0].style & kMdCode) != 0,
                  "md tables: a cell's inline Markdown is parsed (bold, code)");
            CHECK(t.tableRows[2].cells.size() == 3 && cell(t, 2, 1) == L"2" && cell(t, 2, 2).empty(), "md tables: a short body row is padded with empty cells");
        }

        // Inside a quote (the turns view quotes every reply), with an escaped pipe and a long row.
        const auto quoted = ParseMarkdownBlocks(L"> | a | b |\n> |---|---|\n> | x \\| y | `p \\| q` | extra |\n", tables);
        CHECK(quoted.blocks.size() == 1 && quoted.blocks[0].kind == MdBlockKind::Table && quoted.blocks[0].containers.size() == 1 &&
                  quoted.blocks[0].containers[0].kind == MdContainerKind::Quote,
              "md tables: a quoted table is found, and keeps its quote container");
        if (quoted.blocks.size() == 1 && quoted.blocks[0].kind == MdBlockKind::Table)
        {
            const auto& t = quoted.blocks[0];
            CHECK(t.tableRows.size() == 2 && t.tableRows[1].cells.size() == 2, "md tables: a long body row's extra cells are dropped");
            CHECK(cell(t, 1, 0) == L"x | y" && cell(t, 1, 1) == L"p | q", "md tables: \\| is a literal pipe, inside a code span too (GFM)");
        }

        // Lines above the header row stay a paragraph; a table inside a list item; not-tables stay paragraphs.
        const auto lead = ParseMarkdownBlocks(L"Here it is:\n| a | b |\n| - | - |\n| 1 | 2 |\n", tables);
        CHECK(lead.blocks.size() == 2 && lead.blocks[0].kind == MdBlockKind::Paragraph && BlockText(lead.blocks[0]) == L"Here it is:" &&
                  lead.blocks[1].kind == MdBlockKind::Table && lead.blocks[1].tableRows.size() == 2,
              "md tables: the paragraph's lines above the header stay a paragraph, the rest is the table");
        const auto item = ParseMarkdownBlocks(L"- | a | b |\n  |---|---|\n  | 1 | 2 |\n", tables);
        CHECK(item.blocks.size() == 1 && item.blocks[0].kind == MdBlockKind::Table && item.blocks[0].containers.size() == 1 &&
                  item.blocks[0].containers[0].kind == MdContainerKind::Item && !item.blocks[0].containers[0].marker.empty(),
              "md tables: a table as a list item's first block carries the item's marker");
        const auto mismatch = ParseMarkdownBlocks(L"| a | b |\n|---|\n| 1 | 2 |\n", tables);
        CHECK(mismatch.blocks.size() == 1 && mismatch.blocks[0].kind == MdBlockKind::Paragraph,
              "md tables: a delimiter row with another cell count than the header is no table");
        const auto noDelimiter = ParseMarkdownBlocks(L"| a | b |\n| 1 | 2 |\n", tables);
        CHECK(noDelimiter.blocks.size() == 1 && noDelimiter.blocks[0].kind == MdBlockKind::Paragraph, "md tables: no delimiter row, no table");
        const auto noPipe = ParseMarkdownBlocks(L"Ratio\n:--\n", tables);
        CHECK(noPipe.blocks.size() == 1 && noPipe.blocks[0].kind == MdBlockKind::Paragraph, "md tables: a header and delimiter without any pipe are no table");
        const auto code = ParseMarkdownBlocks(L"```\n| a | b |\n|---|---|\n```\n", tables);
        CHECK(code.blocks.size() == 1 && code.blocks[0].kind == MdBlockKind::Code, "md tables: a table inside a code block stays code");

        // The character cap keeps the header and the rows that fit.
        MdParseOptions cappedTables = tables;
        cappedTables.maxBlockChars = 6;
        const auto capped = ParseMarkdownBlocks(L"| h |\n|---|\n| aaaa |\n| bbbb |\n", cappedTables);
        CHECK(capped.blocks.size() == 1 && capped.blocks[0].kind == MdBlockKind::Table && capped.blocks[0].tableRows.size() == 2 && capped.blocks[0].truncated,
              "md tables: maxBlockChars keeps the header and the body rows that fit, and flags the block");

        // The user's own table (this session's comparison, 2026-10-31), as the turns view quotes it in a reply.
        const std::wstring comparison =
            L"> | Content | Minimal | Compact | Default | Full | Max |\n"
            L"> |---|:-:|:-:|:-:|:-:|:-:|\n"
            L"> | Your messages and each turn's final reply | \x2713 | \x2713 | \x2713 | \x2713 | \x2713 |\n"
            L"> | Every tool call on one line: its main arguments and how it ended (ok, \x2717 exit 1, 40 of 120 lines, created) | \x00B7 | \x00B7 | \x2713 | \x2713 | \x2713 |\n"
            L"> | A stats line per turn | \x00B7 | \x00B7 | \x00B7 | \x00B7 | \x2713 |\n";
        const auto real = ParseMarkdownBlocks(comparison, tables);
        CHECK(real.blocks.size() == 1 && real.blocks[0].kind == MdBlockKind::Table && real.blocks[0].tableAlign.size() == 6 &&
                  real.blocks[0].tableAlign[0] == MdAlign::Default && real.blocks[0].tableAlign[5] == MdAlign::Center &&
                  real.blocks[0].tableRows.size() == 4 && cell(real.blocks[0], 2, 0).find(L"ok, \x2717 exit 1") != std::wstring::npos &&
                  cell(real.blocks[0], 3, 5) == L"\x2713",
              "md tables: the user's comparison table (a quoted reply) parses to 6 columns x 4 rows, its alignments and marks kept");

        // The gap: a table gets a code block's extra air.
        if (lead.blocks.size() == 2)
        {
            CHECK(MdGapAbove(&lead.blocks[0], lead.blocks[1]) == 6.0, "md tables: a table sits a code block's gap below a paragraph");
        }
    }

    // ---- tool areas: what the overlay folds (every item kind, the empty note, a list that is NOT an area) ----
    {
        // Blocks: 0 heading · 1 user label · 2 its quote · 3 Claude label · 4..10 the first area (4 remark,
        // 5 Bash, 6 nested output, 7 Bash, 8 Write, 9 AskUserQuestion, 10 nested answer) · 11 reply ·
        // 12 label · 13 "(no tool calls)" · 14 reply · 15 "Session chain" paragraph · 16 its list ·
        // 17 label · 18 compaction · 19 Compact-level answer · 20 reply.
        const std::wstring doc =
            L"### Turn 1\n\n"
            L"**\x276F User**\n> do it\n\n"
            L"**\x25CF Claude**\n"
            L"- \xD83D\xDCAC Looking.\n" // the speech-balloon remark glyph as its surrogate pair
            L"- **Bash** \x2014 List: `ls` \x00B7 ok\n"
            L"  - \x21E2 `a.txt`\n"
            L"- **Bash** \x2014 Again \x00B7 ok\n"
            L"- **Write** `x.py` (2 lines) \x00B7 created\n"
            L"- **AskUserQuestion** \x2014 Which? \x00B7 ok\n"
            L"  - \x276F Which? \x2192 **A**\n\n"
            L"> Done.\n\n"
            L"**\x25CF Claude**\n- (no tool calls)\n\n> Nothing.\n\n"
            L"**Session chain**, oldest first:\n- `a` \x2014 gone\n\n"
            L"**\x25CF Claude**\n"
            L"- \xD83D\xDDDC context compacted\n" // the clamp compaction glyph as its surrogate pair
            L"- \x276F Which? \x2192 **B**\n\n"
            L"> Compact-level.\n";
        const auto r = ParseMarkdownBlocks(doc);
        CHECK(!r.failed && r.blocks.size() == 21, "md areas: the fixture parses into 21 blocks");
        const auto areas = MdFindToolAreas(r.blocks);
        CHECK(areas.size() == 3, "md areas: three areas - the Session chain list (under a plain paragraph) is not one");
        if (r.blocks.size() == 21 && areas.size() == 3)
        {
            const auto& a = areas[0];
            CHECK(a.first == 4 && a.end == 11, "md areas: the first area spans the list's blocks only (the reply after it is outside)");
            CHECK(a.toolCalls == 4 && a.remarks == 1 && a.answers == 1 && a.messages == 0 && a.prompts == 0 && a.compactions == 0 && a.others == 0,
                  "md areas: 4 calls, 1 remark, 1 nested answer (the nested output line is not counted)");
            CHECK(a.tools.size() == 3 && a.tools[0].first == L"Bash" && a.tools[0].second == 2 && a.tools[1].first == L"Write" && a.tools[2].first == L"AskUserQuestion",
                  "md areas: tool names from the bold lead, in first-call order, with counts");
            CHECK(MdToolAreaFoldable(a) && !a.empty, "md areas: an area with calls folds");
            CHECK(MdToolAreaSummary(a) == L"4 tool calls: Bash \x00D7" L"2, Write, AskUserQuestion \x00B7 1 remark \x00B7 1 answer",
                  "md areas: the summary names the calls (most-called first) and every other count");
            CHECK(MdToolAreaSummary(a, 1) == L"4 tool calls: Bash \x00D7" L"2 +2 more \x00B7 1 remark \x00B7 1 answer", "md areas: past maxTools the names collapse into +N more");
            CHECK(MdToolAreaSummary(a, 0) == L"4 tool calls \x00B7 1 remark \x00B7 1 answer", "md areas: maxTools 0 keeps only the count");
            CHECK(areas[1].first == 13 && areas[1].end == 14 && areas[1].empty && !MdToolAreaFoldable(areas[1]),
                  "md areas: a lone (no tool calls) item is an EMPTY area - not folded");
            CHECK(areas[2].first == 18 && areas[2].end == 20 && areas[2].compactions == 1 && areas[2].prompts == 1 && areas[2].toolCalls == 0,
                  "md areas: a Compact-shaped list counts its compaction + its top-level prompt");
            CHECK(!MdToolAreaFoldable(areas[2]), "md areas: a list with no call and no remark (Compact's content) stays open");
            CHECK(MdToolAreaSummary(areas[2]) == L"1 prompt \x00B7 1 compaction", "md areas: the summary of a call-less list");
        }
        // An agent entry header (bold name + plain details) is a speaker header too; a ❯ / ✉ label is not.
        const auto agent = MdFindToolAreas(ParseMarkdownBlocks(L"**\x25CF finder-a** \x00B7 teammate\n- \x2709 **lead**: go\n- **Read** `a.cpp`\n").blocks);
        CHECK(agent.size() == 1 && agent[0].messages == 1 && agent[0].toolCalls == 1 && MdToolAreaFoldable(agent[0]), "md areas: an agent entry's list is an area");
        const auto userList = MdFindToolAreas(ParseMarkdownBlocks(L"**\x276F User**\n- **Bash** \x00B7 ok\n").blocks);
        CHECK(userList.empty(), "md areas: a list under a non-speaker label is not an area");
        const auto quoted = MdFindToolAreas(ParseMarkdownBlocks(L"> **\x25CF Claude**\n> - **Bash** \x00B7 ok\n").blocks);
        CHECK(quoted.empty(), "md areas: a header + list inside a quoted message is not an area");
        // A very long tool name (an MCP tool) is cut to 40 characters, the last one an ellipsis. (Hyphens, not
        // the real "__" separators: intraword underscores are emphasis-neutral in CommonMark, but a test
        // input should not lean on that rule.)
        const auto longName = MdFindToolAreas(ParseMarkdownBlocks(L"**\x25CF Claude**\n- **mcp-catalog-server-with-an-extraordinarily-long-tool-name** \x00B7 ok\n").blocks);
        CHECK(longName.size() == 1 && longName[0].tools.size() == 1 && longName[0].tools[0].first.size() == 40 && longName[0].tools[0].first.back() == L'\x2026',
              "md areas: a long tool name is cut with an ellipsis");
        CHECK(MdFindToolAreas({}).empty() && MdToolAreaSummary(MdToolArea{}).empty(), "md areas: nothing in, nothing out");
    }

    // ---- tool areas over real transcript_turns goldens (every level shape the overlay meets) ----
    {
        const auto agentsDefault = GoldenToolAreas(L"agents-c1c1c1c1-default.md");
        CHECK(agentsDefault.size() == 9, "md golden areas: agents default - 5 speaker lists + 1 lead turn + 3 (no tool calls)");
        CHECK(CountFoldable(agentsDefault) == 6, "md golden areas: agents default - the six lists with calls fold");
        if (agentsDefault.size() == 9)
        {
            CHECK(agentsDefault[0].toolCalls == 3 && agentsDefault[0].remarks == 1 && MdToolAreaSummary(agentsDefault[0]) == L"3 tool calls: Agent \x00D7" L"3 \x00B7 1 remark",
                  "md golden areas: the lead's turn 1 - three Agent calls and a remark");
            CHECK(agentsDefault[1].messages == 2 && agentsDefault[1].remarks == 2 && agentsDefault[1].toolCalls == 2, "md golden areas: finder-a - 2 messages, 2 remarks, 2 calls");
            CHECK(agentsDefault[2].prompts == 1 && agentsDefault[2].toolCalls == 2, "md golden areas: Explore - its brief (a top-level prompt) + 2 calls");
            CHECK(agentsDefault[6].empty && agentsDefault[7].empty && agentsDefault[8].empty, "md golden areas: the three (no tool calls) turns are empty areas");
        }
        // Since transcript_turns v10 Compact lists every call as a reason line ("**Bash**: why"), so its lists hold calls and
        // read as foldable CONTENT - which is why the overlay itself never folds Compact or Minimal: it looks for fold areas only
        // from Default up (AgentTranscriptOverlay::_RenderLevel). Here: 6 lists (the lead's two turns with calls, four agents).
        const auto agentsCompact = GoldenToolAreas(L"agents-c1c1c1c1-compact.md");
        CHECK(agentsCompact.size() == 6 && CountFoldable(agentsCompact) == 6,
              "md golden areas: agents compact (v10) - 6 lists of reason lines (2 lead turns + 4 agents), each with calls");
        const auto sessionMax = GoldenToolAreas(L"fixture_session-max.md");
        CHECK(sessionMax.size() == 3 && CountFoldable(sessionMax) == 2, "md golden areas: session max - the stats line inside the header does not hide the list");
        if (sessionMax.size() == 3)
        {
            CHECK(sessionMax[0].toolCalls == 4 && sessionMax[0].remarks == 2 && sessionMax[0].answers == 0 && sessionMax[0].tools.size() == 2 &&
                      sessionMax[0].tools[0].first == L"Bash" && sessionMax[0].tools[0].second == 3,
                  "md golden areas: session max turn 1 - Bash x3 + Write, 2 remarks; nested code / output / background lines are not answers");
            CHECK(sessionMax[1].empty, "md golden areas: session max turn 2 - (no tool calls) under a header with a stats line");
        }
        const auto questions = GoldenToolAreas(L"fixture_questions-default.md");
        CHECK(questions.size() == 2 && questions[1].toolCalls == 3 && questions[1].answers == 4 &&
                  MdToolAreaSummary(questions[1]) == L"3 tool calls: AskUserQuestion \x00D7" L"3 \x00B7 4 answers",
              "md golden areas: questions default turn 2 - 3 questions, 4 nested answers");
        const auto compaction = GoldenToolAreas(L"fixture_compaction-default.md");
        CHECK(compaction.size() == 5 && compaction[0].empty, "md golden areas: compaction default - the work-before-the-first-prompt turn is empty");
        if (compaction.size() == 5)
        {
            CHECK(compaction[1].toolCalls == 2 && compaction[1].remarks == 2 && compaction[1].compactions == 1 && compaction[1].answers == 1,
                  "md golden areas: compaction default turn 1 - calls, remarks, a compaction and an answer");
        }
        const auto chain = GoldenToolAreas(L"chain-b3b3b3b3-default.md");
        CHECK(chain.size() == 1 && chain[0].empty, "md golden areas: chain default - the Session chain list is not an area");
    }

    // ---- session chain links: the chain list, the session headings, the "session N" mentions ----
    {
        // Blocks: 0 the intro · 1 a gone-parent row · 2 session 1's row · 3 session 2's row (its quoted title
        // says "session 9" and "session 2") · 4 session 1's heading · 5 a turn heading · 6 a "## Session 2 of
        // 2" the user typed into a quote · 7 session 2's heading. (The title's opening quote ends its literal:
        // "\x201C" followed by "fix" would read as the hex escape \x201Cf.)
        const std::wstring doc =
            L"**Session chain**, oldest first (the last one is this session):\n"
            L"- `b0b0` \x2014 its transcript is gone; session 1 was restarted from it\n"
            L"- session 1 \x00B7 `a1a1` \x2014 started Jan 10 08:00\n"
            L"- session 2 \x00B7 `a2a2` \x00B7 \x201C"
            L"fix session 9 and session 2\x201D \x2014 forked from session 1 on Jan 10 11:00 \x00B7 this session\n\n"
            L"## Session 1 of 2 \x00B7 `a1a1` \x00B7 started Jan 10 08:00\n\n"
            L"### Turn 1\n\n"
            L"> ## Session 2 of 2\n\n"
            L"## Session 2 of 2 \x00B7 `a2a2` \x00B7 forked from session 1 on Jan 10 11:00 \x00B7 this session\n";
        const auto r = ParseMarkdownBlocks(doc);
        CHECK(!r.failed && r.blocks.size() == 8, "md chain: the fixture parses into 8 blocks");
        const auto chain = MdFindSessionChain(r.blocks);
        CHECK(chain.first == 1 && chain.end == 4, "md chain: the list's three rows are blocks 1..3 (the intro is not a row)");
        CHECK(chain.headings.size() == 3 && chain.headings[0] == kMdNoBlock && chain.headings[1] == 4 && chain.headings[2] == 7,
              "md chain: session 1's heading is block 4, session 2's block 7 (the quoted copy at 6 does not count)");
        if (r.blocks.size() == 8)
        {
            std::vector<size_t> numbers;
            for (const auto& block : r.blocks)
            {
                numbers.push_back(MdSessionHeadingNumber(block));
            }
            CHECK((numbers == std::vector<size_t>{ 0, 0, 0, 0, 1, 0, 0, 2 }),
                  "md chain: only the two top-level 'Session N of M' headings are session headings (not the intro, a row, a turn heading or a quoted heading)");
            const auto gone = MdFindSessionRefs(r.blocks[1]);
            CHECK(gone.size() == 1 && gone[0].session == 1 && gone[0].run == 1,
                  "md chain: the gone-parent row names session 1 in its text after the id (run 1)");
            const auto first = MdFindSessionRefs(r.blocks[2]);
            CHECK(first.size() == 1 && first[0].run == 0 && first[0].offset == 0 && first[0].length == 9 && first[0].session == 1,
                  "md chain: a row's own label is a mention - run 0, offset 0, 9 units ('session 1')");
            const auto second = MdFindSessionRefs(r.blocks[3]);
            CHECK(RefSessions(second) == (std::vector<size_t>{ 2, 1 }) && second.size() == 2 && second[0].run == 0 && second[1].run == 2,
                  "md chain: a row's label + its 'forked from session 1' - the quoted title's 'session 9' / 'session 2' are skipped, and so is 'this session'");
            CHECK(RefSessions(OverlaySessionLinks(r.blocks, chain, 1)) == (std::vector<size_t>{ 1 }) &&
                      RefSessions(OverlaySessionLinks(r.blocks, chain, 2)) == (std::vector<size_t>{ 1 }) &&
                      RefSessions(OverlaySessionLinks(r.blocks, chain, 3)) == (std::vector<size_t>{ 2, 1 }),
                  "md chain: the overlay links every row mention whose session has a heading");
            CHECK(OverlaySessionLinks(r.blocks, chain, 4).empty() && OverlaySessionLinks(r.blocks, chain, 7).empty(),
                  "md chain: nothing outside the list links (a heading's own 'forked from session 1' stays plain)");
        }

        // What is NOT a mention: inside a word, session 0, a 5-digit number, the capitalized word, a code span.
        const auto edge = ParseMarkdownBlocks(L"- subsession 1, session 0, session 12345, Session 1, `session 1` and session 3.\n");
        CHECK(edge.blocks.size() == 1 && RefSessions(MdFindSessionRefs(edge.blocks[0])) == (std::vector<size_t>{ 3 }),
              "md chain: of 'subsession 1, session 0, session 12345, Session 1, `session 1`, session 3' only session 3 is a mention");
        const auto big = ParseMarkdownBlocks(L"- session 4096 and session 4097\n");
        CHECK(big.blocks.size() == 1 && RefSessions(MdFindSessionRefs(big.blocks[0])) == (std::vector<size_t>{ 4096 }),
              "md chain: kMdMaxSessionNumber (4096) is the largest session number");

        // What is NOT a session heading.
        const auto headingNumber = [](const wchar_t* markdown) {
            const auto parsed = ParseMarkdownBlocks(markdown);
            return parsed.blocks.size() == 1 ? MdSessionHeadingNumber(parsed.blocks[0]) : static_cast<size_t>(-1);
        };
        CHECK(headingNumber(L"## Session 3 of 4\n") == 3, "md chain: '## Session 3 of 4' is session 3's heading");
        CHECK(headingNumber(L"#### Session 3 of 4 \x00B7 `id`\n") == 3, "md chain: any heading level counts, details after M too");
        CHECK(headingNumber(L"## Session 3 of\n") == 0, "md chain: '## Session 3 of' (no M) is not a session heading");
        CHECK(headingNumber(L"## Sessions 3 of 4\n") == 0, "md chain: '## Sessions 3 of 4' is not a session heading");
        CHECK(headingNumber(L"## Session 12345 of 4\n") == 0, "md chain: a 5-digit N is not a session number");
        CHECK(headingNumber(L"## `Session 1 of 2`\n") == 0, "md chain: a heading whose text is a code span is not a session heading");
        CHECK(headingNumber(L"Session 1 of 2\n") == 0, "md chain: a paragraph is not a session heading");

        // What is NOT a chain list.
        CHECK(MdFindSessionChain(ParseMarkdownBlocks(L"> **Session chain**, oldest first:\n> - session 1 \x00B7 `x`\n").blocks).end == 0,
              "md chain: a Session chain pasted into a quoted message is not the chain");
        CHECK(MdFindSessionChain(ParseMarkdownBlocks(L"**Session chain**, oldest first:\n\nsome text\n- session 1\n").blocks).end == 0,
              "md chain: the intro must be followed directly by the list");
        CHECK(MdFindSessionChain(ParseMarkdownBlocks(L"Session chain, oldest first:\n- session 1\n").blocks).end == 0,
              "md chain: the intro's 'Session chain' must be bold");
        const auto headingsOnly = MdFindSessionChain(ParseMarkdownBlocks(L"## Session 1 of 2\n").blocks);
        CHECK(headingsOnly.first == 0 && headingsOnly.end == 0 && headingsOnly.headings.size() == 2 && headingsOnly.headings[1] == 0,
              "md chain: headings without a chain list are still found (the overlay then has no list to link from)");
        CHECK(MdFindSessionChain({}).end == 0 && MdFindSessionChain({}).headings.empty() && MdFindSessionRefs(MdBlock{}).empty() && MdSessionHeadingNumber(MdBlock{}) == 0,
              "md chain: nothing in, nothing out");
    }

    // ---- session chain links over real transcript_turns goldens ----
    {
        const auto a4 = GoldenBlocks(L"chain-a4a4a4a4-default.md");
        const auto a4Chain = MdFindSessionChain(a4);
        CHECK(a4Chain.first == 1 && a4Chain.end == 4, "md golden chain: a4 default - three rows under the intro");
        CHECK(a4Chain.headings.size() == 4 && a4Chain.headings[1] == a4Chain.end, "md golden chain: a4 default - session 1's heading directly follows the list");
        bool headingsRight = a4Chain.headings.size() == 4;
        for (size_t n = 1; headingsRight && n < a4Chain.headings.size(); ++n)
        {
            headingsRight = a4Chain.headings[n] != kMdNoBlock && a4Chain.headings[n] < a4.size() && MdSessionHeadingNumber(a4[a4Chain.headings[n]]) == n &&
                            (n == 1 || a4Chain.headings[n] > a4Chain.headings[n - 1]);
        }
        CHECK(headingsRight, "md golden chain: a4 default - sessions 1..3 each have a 'Session N of 3' heading, in order");
        const auto a4Row3 = OverlaySessionLinks(a4, a4Chain, 3);
        CHECK(RefSessions(a4Row3) == (std::vector<size_t>{ 3, 2 }) && a4Row3[0].run == 0 && a4Row3[0].offset == 0 && a4Row3[0].length == 9 && a4Row3[1].run == 2,
              "md golden chain: a4 default row 3 - its label (session 3) + 'forked from session 2'");
        CHECK(CountOverlaySessionLinks(a4, a4Chain) == 5, "md golden chain: a4 default - 5 links (3 labels + 2 'forked from')");

        const auto a4Max = GoldenBlocks(L"chain-a4a4a4a4-max.md");
        const auto a4MaxChain = MdFindSessionChain(a4Max);
        CHECK(a4MaxChain.end - a4MaxChain.first == 3 && CountOverlaySessionLinks(a4Max, a4MaxChain) == 5, "md golden chain: a4 max - the same 3 rows + 5 links at the longest level");

        const auto b2 = GoldenBlocks(L"chain-b2b2b2b2-default.md");
        const auto b2Chain = MdFindSessionChain(b2);
        CHECK(b2Chain.first == 1 && b2Chain.end == 3 && CountOverlaySessionLinks(b2, b2Chain) == 3,
              "md golden chain: b2 default - a plan restart's 2 rows, 3 links ('restarted from session 1' included)");

        const auto b3 = GoldenBlocks(L"chain-b3b3b3b3-default.md");
        const auto b3Chain = MdFindSessionChain(b3);
        CHECK(b3Chain.first == 1 && b3Chain.end == 3 && b3Chain.headings.empty(), "md golden chain: b3 default - a gone parent + session 1, and no session headings");
        CHECK(b3.size() > 2 && RefSessions(MdFindSessionRefs(b3[1])) == (std::vector<size_t>{ 1 }) && CountOverlaySessionLinks(b3, b3Chain) == 0,
              "md golden chain: b3 default - 'session 1' is mentioned but links nowhere (a one-session chain has no heading)");

        const auto a1Chain = MdFindSessionChain(GoldenBlocks(L"chain-a1a1a1a1-default.md"));
        CHECK(a1Chain.end == 0 && a1Chain.headings.empty(), "md golden chain: a1 default - a transcript that continues nothing has no chain");
    }

    // ---- a real transcript_turns golden, end to end ----
    {
        const auto path = MarkdownHarnessDir() / L"turns" / L"expected" / L"agents-c1c1c1c1-max.md";
        const auto text = ReadUtf8File(path);
        CHECK(!text.empty(), "md: the agents max golden is readable (turns\\expected beside m5_tests.exe)");
        const auto r = ParseMarkdownBlocks(text);
        CHECK(!r.failed && r.blocks.size() > 30, "md: the golden parses into many blocks");
        size_t headings = 0;
        size_t labels = 0;
        bool bashCode = false;
        for (const auto& b : r.blocks)
        {
            headings += b.kind == MdBlockKind::Heading ? 1 : 0;
            labels += MdIsLabelParagraph(b) ? 1 : 0;
            bashCode = bashCode || (b.kind == MdBlockKind::Code && b.info == L"bash");
        }
        CHECK(headings == 5, "md: the golden's five ### Turn headings");
        CHECK(labels >= 10, "md: the golden's speaker labels are recognized");
        CHECK(bashCode, "md: the golden's bash block (inside a list item) is a Code block");
    }
#endif
}

#ifdef AM_HAVE_CMARK
namespace
{
    // One element as the OLD sequential build made it (AgentTranscriptOverlay::_BuildNext before the views were
    // virtualized): its kind, its block and the facts the build carried to it.
    struct OldBuildStep
    {
        TranscriptItemKind kind = TranscriptItemKind::Block;
        size_t block = 0;
        TranscriptSpeaker speaker = TranscriptSpeaker::None;
        int fold = -1;
        bool firstInFold = false;
        int turn = 0;
        size_t session = 0;
        bool chainRow = false;
    };

    // The model's ORACLE: _BuildNext's walk restated in its own shape - a `built` index, the area walk with its belt, an
    // open fold's panel until its area ends, an empty area's note skipping its blocks, the Diff tab's three special forms
    // ahead of everything else outside a fold, and _BuildBlockContent's speaker bar (a heading resets it, a non-HTML label
    // with a known glyph sets it, recorded after the block's own change). BuildTranscriptItems must make exactly these
    // steps, item by item.
    //   blocks / areas / chain - a parsed level, its tool areas, its chain; diff - the Diff tab.
    //   returns - the steps in build order.
    std::vector<OldBuildStep> OldSequentialBuild(const std::vector<MdBlock>& blocks, const std::vector<MdToolArea>& areas, const MdSessionChain& chain, bool diff)
    {
        std::vector<OldBuildStep> steps;
        TranscriptSpeaker speakerBar = TranscriptSpeaker::None;
        size_t built = 0;
        size_t nextArea = 0;
        bool areaPanel = false;
        size_t areaEnd = 0;
        int foldsBuilt = 0;
        while (built < blocks.size())
        {
            const size_t index = built;
            if (areaPanel && index >= areaEnd)
            {
                areaPanel = false;
                areaEnd = 0;
            }
            while (nextArea < areas.size() && areas[nextArea].first < index)
            {
                ++nextArea;
            }
            bool firstInFold = false;
            if (!areaPanel && nextArea < areas.size() && areas[nextArea].first == index)
            {
                const auto& area = areas[nextArea];
                ++nextArea;
                if (area.empty)
                {
                    OldBuildStep note;
                    note.kind = TranscriptItemKind::EmptyNote;
                    note.block = index;
                    note.speaker = speakerBar;
                    steps.push_back(note);
                    built = (std::max)(area.end, index + 1);
                    continue;
                }
                if (MdToolAreaFoldable(area))
                {
                    OldBuildStep row;
                    row.kind = TranscriptItemKind::FoldRow;
                    row.block = index;
                    row.speaker = speakerBar;
                    row.fold = foldsBuilt;
                    steps.push_back(row);
                    areaPanel = true;
                    areaEnd = area.end;
                    firstInFold = true;
                    ++foldsBuilt;
                }
            }
            const auto& block = blocks[index];
            if (diff && !areaPanel)
            {
                OldBuildStep special;
                special.block = index;
                if (block.kind == MdBlockKind::Code && block.containers.empty() && block.info == L"diff")
                {
                    special.kind = TranscriptItemKind::DiffCard;
                }
                else if (IsTranscriptDiffBashRow(block))
                {
                    special.kind = TranscriptItemKind::DiffBashRow;
                }
                else if (const int turn = TranscriptTurnHeadingNumber(block); turn > 0)
                {
                    special.kind = TranscriptItemKind::DiffHeading;
                    special.turn = turn;
                    speakerBar = TranscriptSpeaker::None;
                }
                if (special.kind != TranscriptItemKind::Block)
                {
                    special.speaker = speakerBar;
                    steps.push_back(special);
                    ++built;
                    continue;
                }
            }
            if (block.kind == MdBlockKind::Heading)
            {
                speakerBar = TranscriptSpeaker::None;
            }
            else if (block.kind == MdBlockKind::Paragraph && !block.rawHtml && MdIsLabelParagraph(block))
            {
                switch (TranscriptLabelGlyph(block))
                {
                case L'\x276F':
                    speakerBar = TranscriptSpeaker::User;
                    break;
                case L'\x25CF':
                    speakerBar = TranscriptSpeaker::Claude;
                    break;
                case L'\x2709':
                    speakerBar = TranscriptSpeaker::Peer;
                    break;
                default:
                    break;
                }
            }
            OldBuildStep step;
            step.block = index;
            step.speaker = speakerBar;
            step.fold = areaPanel ? foldsBuilt - 1 : -1;
            step.firstInFold = firstInFold;
            step.turn = TranscriptTurnHeadingNumber(block);
            step.chainRow = chain.end > chain.first && index >= chain.first && index < chain.end;
            if (const size_t session = MdSessionHeadingNumber(block); session > 0 && session < chain.headings.size() && chain.headings[session] == index)
            {
                step.session = session;
            }
            steps.push_back(step);
            ++built;
        }
        return steps;
    }

    // How many of a model's items differ from the oracle's steps (kind, block, speaker, fold, first-in-fold, turn,
    // session, chain row), plus every structural rule of the model: the folds' ranges, the turn and session lookups, the
    // card lookup, the gaps, the indents and the shapes. Prints the first difference.
    //   name - the document's name (for the print); blocks / areas / chain / diff - as for OldSequentialBuild;
    //   model - BuildTranscriptItems' answer (closingNote false).
    //   returns - the number of problems (0 = the model is the old build).
    size_t CompareItemsWithOldBuild(const wchar_t* name,
                                    const std::vector<MdBlock>& blocks,
                                    const std::vector<MdToolArea>& areas,
                                    const MdSessionChain& chain,
                                    bool diff,
                                    const TranscriptItemModel& model)
    {
        size_t problems = 0;
        const auto report = [&problems, name](size_t item, const wchar_t* what) {
            if (problems++ == 0)
            {
                std::wprintf(L"    %ls: item %zu: %ls\n", name, item, what);
            }
        };
        const auto steps = OldSequentialBuild(blocks, areas, chain, diff);
        if (steps.size() != model.items.size())
        {
            report(0, L"a different number of items than the old build made elements");
        }
        size_t lines = 0;
        for (size_t i = 0; i < (std::min)(steps.size(), model.items.size()); ++i)
        {
            const auto& want = steps[i];
            const auto& got = model.items[i];
            if (got.kind != want.kind || got.block != want.block)
            {
                report(i, L"kind or block");
            }
            else if (got.speaker != want.speaker)
            {
                report(i, L"speaker");
            }
            else if (got.fold != want.fold || got.firstInFold != want.firstInFold)
            {
                report(i, L"fold");
            }
            else if (got.turn != want.turn || got.session != want.session || got.chainRow != want.chainRow)
            {
                report(i, L"turn / session / chain row");
            }
            // The gap and the indent the old build gave the element.
            if (got.kind == TranscriptItemKind::Block)
            {
                const double gap = got.firstInFold ? kTranscriptFoldFirstGap : MdGapAbove(got.block > 0 ? &blocks[got.block - 1] : nullptr, blocks[got.block]);
                double indent = 0.0;
                for (const auto& container : blocks[got.block].containers)
                {
                    indent += container.kind == MdContainerKind::Quote ? 13.0 : TranscriptMarkerColumnWidth(container);
                }
                if (std::fabs(got.gap - gap) > 1e-4 || std::fabs(got.indent - indent) > 1e-4)
                {
                    report(i, L"gap or indent");
                }
            }
            // Every text item has at least one hard line; a rule none.
            const bool rule = got.kind == TranscriptItemKind::Block && blocks[got.block].kind == MdBlockKind::Rule;
            if (got.lineBegin != lines || (rule ? got.lineCount != 0 : got.lineCount == 0))
            {
                report(i, L"shape");
            }
            lines += got.lineCount;
        }
        if (lines != model.lineLengths.size())
        {
            report(model.items.size(), L"the shapes do not cover lineLengths exactly");
        }
        // The folds: a FoldRow, then exactly its area's blocks as Block items of that fold.
        for (size_t f = 0; f < model.folds.size(); ++f)
        {
            const auto& fold = model.folds[f];
            const bool shape = fold.area < areas.size() && fold.row < model.items.size() && model.items[fold.row].kind == TranscriptItemKind::FoldRow &&
                               fold.first == fold.row + 1 && fold.end >= fold.first && fold.end <= model.items.size() &&
                               fold.end - fold.first == areas[fold.area].end - areas[fold.area].first;
            if (!shape)
            {
                report(fold.row, L"a fold's range");
                continue;
            }
            for (uint32_t i = fold.first; i < fold.end; ++i)
            {
                if (model.items[i].kind != TranscriptItemKind::Block || model.items[i].fold != static_cast<int32_t>(f) ||
                    model.items[i].block != areas[fold.area].first + (i - fold.first))
                {
                    report(i, L"a fold's block");
                }
            }
        }
        // The lookups: every turn heading in order, every session heading, every card.
        size_t turns = 0;
        size_t cards = 0;
        for (size_t i = 0; i < model.items.size(); ++i)
        {
            const auto& item = model.items[i];
            if (item.turn > 0)
            {
                if (turns >= model.turns.size() || model.turns[turns].first != item.turn || model.turns[turns].second != i)
                {
                    report(i, L"the turn lookup");
                }
                ++turns;
            }
            if (item.session > 0 && (item.session >= model.sessions.size() || model.sessions[item.session] != i))
            {
                report(i, L"the session lookup");
            }
            if (item.kind == TranscriptItemKind::DiffCard)
            {
                if (cards >= model.cards.size() || model.cards[cards].first != item.block || model.cards[cards].second != i)
                {
                    report(i, L"the card lookup");
                }
                ++cards;
            }
        }
        if (turns != model.turns.size() || cards != model.cards.size())
        {
            report(model.items.size(), L"a lookup lists an item that is no heading / card");
        }
        return problems;
    }

    // A turns-view document in the Default level's shape with every kind of item: a chain list, two session headings, three
    // turns, labels of all three speakers, a foldable tool list, an empty "(no tool calls)" area, a quoted reply, a table,
    // a code block, a rule and raw HTML.
    constexpr const wchar_t* kItemsFixture =
        L"**Session chain**, oldest first (the last one is this session):\n"
        L"- session 1 \x00B7 `26c59294` \x2014 started Oct 01 21:25\n"
        L"- session 2 \x00B7 `f48cd627` \x2014 forked from session 1 on Oct 04 08:09 \x00B7 this session\n"
        L"\n"
        L"## Session 1 of 2 \x00B7 `26c59294` \x00B7 started Oct 01 21:25\n"
        L"\n"
        L"### Turn 1 \x00B7 Oct 01 21:25\n"
        L"\n"
        L"**\x276F User**\n"
        L"\n"
        L"> Fix the greeting\n"
        L"\n"
        L"**\x25CF Claude**\n"
        L"\n"
        L"- **Bash** \x2014 List files \x00B7 ok\n"
        L"- \U0001F4AC looking around\n"
        L"- **Write** `x.py` \x00B7 created\n"
        L"\n"
        L"> Greeting fixed.\n"
        L"> Second line of the reply.\n"
        L"\n"
        L"### Turn 2 \x00B7 Oct 01 21:30\n"
        L"\n"
        L"**\x276F User**\n"
        L"\n"
        L"> thanks\n"
        L"\n"
        L"**\x25CF Claude**\n"
        L"\n"
        L"- (no tool calls)\n"
        L"\n"
        L"> You're welcome.\n"
        L"\n"
        L"## Session 2 of 2 \x00B7 `f48cd627` \x00B7 forked from session 1 on Oct 04 08:09 \x00B7 this session\n"
        L"\n"
        L"### Turn 3 \x00B7 Oct 04 08:10\n"
        L"\n"
        L"**\x2709 finder-a**\n"
        L"\n"
        L"> a message from a teammate\n"
        L"\n"
        L"| a | b |\n"
        L"|---|---|\n"
        L"| 1 | a longer cell |\n"
        L"\n"
        L"```python\n"
        L"print('hi')\n"
        L"print('bye')\n"
        L"```\n"
        L"\n"
        L"---\n"
        L"\n"
        L"<details>raw html</details>\n";

    // A Diff tab document: a turn heading with its counts, Bash rows, a card, a quoted diff that stays code, a reply.
    constexpr const wchar_t* kDiffFixture =
        L"### Turn 1 \x00B7 Oct 01 21:25 \x00B7 1 file \x00B7 +2 -1\n"
        L"\n"
        L"**\x276F User**\n"
        L"\n"
        L"> Fix the greeting\n"
        L"\n"
        L"- `$` Run the tests \x00D7" L"2\n"
        L"- `$` List files\n"
        L"\n"
        L"```diff app.py \x00B7 2 edits\n"
        L"--- C:/w/app.py\n"
        L"+++ C:/w/app.py\n"
        L"@@ -3,2 +3,3 @@\n"
        L" import sys\n"
        L"-print('hi')\n"
        L"+print('hello')\n"
        L"+print('farewell')\n"
        L"```\n"
        L"\n"
        L"**\x25CF Claude**\n"
        L"\n"
        L"> Greeting fixed.\n"
        L">\n"
        L"> ```diff\n"
        L"> -quoted\n"
        L"> +stays code\n"
        L"> ```\n"
        L"\n"
        L"### Turn 2 \x00B7 Oct 01 21:30\n"
        L"\n"
        L"**\x276F User**\n"
        L"\n"
        L"> thanks\n";

    // The parse options the overlay uses (_RenderLevel): GitHub tables on.
    MdParseOptions OverlayParseOptions()
    {
        MdParseOptions options;
        options.tables = true;
        return options;
    }

    // The first item of `model` with `kind` whose block's text contains `words` (kNoTranscriptItem when none).
    //   model / blocks - the view; kind - the kind wanted; words - a piece of the block's text.
    uint32_t FindItem(const TranscriptItemModel& model, const std::vector<MdBlock>& blocks, TranscriptItemKind kind, std::wstring_view words)
    {
        for (size_t i = 0; i < model.items.size(); ++i)
        {
            const auto& item = model.items[i];
            if (item.kind != kind || item.block >= blocks.size())
            {
                continue;
            }
            const auto& block = blocks[item.block];
            const std::wstring text = block.kind == MdBlockKind::Code ? block.code : BlockText(block);
            if (text.find(words) != std::wstring::npos)
            {
                return static_cast<uint32_t>(i);
            }
        }
        return kNoTranscriptItem;
    }
}
#endif // AM_HAVE_CMARK

// TranscriptItems.h (TRANSCRIPT_PERF.md "The design of the picks", P1, milestone 2): the transcript overlay's ITEMS - what a
// virtualized view builds and releases, each with the facts the old sequential build carried to it - and the estimate of
// an item's height before it is built.
void TestTranscriptItems()
{
    std::wprintf(L"\n[TranscriptItems] the transcript overlay's items: the old build's walk made once, the shapes, the estimates\n");
#ifndef AM_HAVE_CMARK
    std::wprintf(L"  [info] skipped: cmark not found under obj\\x64\\vcpkg (run one full msbuild of the solution, then re-run)\n");
#else
    // ---- the block helpers the build and the model share ----
    {
        const auto parse = [](const wchar_t* markdown) { return ParseMarkdownBlocks(markdown, OverlayParseOptions()).blocks; };
        const auto first = [&parse](const wchar_t* markdown) {
            auto blocks = parse(markdown);
            return blocks.empty() ? MdBlock{} : blocks.front();
        };
        CHECK(TranscriptLabelGlyph(first(L"**\x276F User**")) == L'\x276F' && TranscriptLabelGlyph(first(L"**\x25CF Claude**")) == L'\x25CF' &&
                  TranscriptLabelGlyph(first(L"**\x2709 finder-a**")) == L'\x2709',
              "items helpers: the three speaker glyphs are read off a label's first visible character");
        CHECK(TranscriptLabelGlyph(first(L"**Note**")) == 0 && TranscriptLabelGlyph(MdBlock{}) == 0, "items helpers: any other first character, or none, is 0");
        CHECK(TranscriptTurnHeadingNumber(first(L"### Turn 12 \x00B7 Oct 01")) == 12, "items helpers: a top-level '### Turn 12' heading is turn 12");
        CHECK(TranscriptTurnHeadingNumber(first(L"## Turn 12")) == 0 && TranscriptTurnHeadingNumber(first(L"> ### Turn 12")) == 0 &&
                  TranscriptTurnHeadingNumber(first(L"### Work before the first prompt")) == 0 && TranscriptTurnHeadingNumber(first(L"### Turn x")) == 0,
              "items helpers: another level, a quoted heading, the work before the first prompt and a non-number are no turn");
        CHECK(TranscriptTurnHeadingNumber(first(L"### Turn 99999999999")) == 0, "items helpers: an absurd number is no turn heading");
        CHECK(IsTranscriptDiffBashRow(first(L"- `$` Run the tests")) && !IsTranscriptDiffBashRow(first(L"- `ls` Run")) &&
                  !IsTranscriptDiffBashRow(first(L"> - `$` quoted")) && !IsTranscriptDiffBashRow(first(L"`$` not an item")),
              "items helpers: a Bash row is a top-level item opening with the code span '$'");
        CHECK(IsTranscriptDiffCardBlock(first(L"```diff a.py\n-a\n+b\n```")) && !IsTranscriptDiffCardBlock(first(L"```python\nx\n```")) &&
                  !IsTranscriptDiffCardBlock(first(L"> ```diff\n> -a\n> ```")),
              "items helpers: a card is a top-level diff code block - a quoted one stays code");
        CHECK(TranscriptHeadingFontSize(1) == 22.0 && TranscriptHeadingFontSize(3) == 16.5 && TranscriptHeadingFontSize(6) == 14.5,
              "items helpers: the heading sizes");
        MdContainer bullet;
        bullet.kind = MdContainerKind::Item;
        MdContainer ordered = bullet;
        ordered.ordered = true;
        ordered.markerChars = 3;
        CHECK(TranscriptMarkerColumnWidth(bullet) == 16.0 && TranscriptMarkerColumnWidth(ordered) == 8.0 + 22.5, "items helpers: a marker column's width");
    }

    // ---- the fixture: every kind of item, item by item against the old build ----
    {
        const auto blocks = ParseMarkdownBlocks(kItemsFixture, OverlayParseOptions()).blocks;
        const auto areas = MdFindToolAreas(blocks);
        const auto chain = MdFindSessionChain(blocks);
        const auto model = BuildTranscriptItems(blocks, areas, chain, false, false);
        CHECK(CompareItemsWithOldBuild(L"fixture", blocks, areas, chain, false, model) == 0, "items: the fixture's items are the old build's elements, fact for fact");
        CHECK(model.folds.size() == 1 && areas.size() == 2, "items: one foldable tool list, one empty area");
        const uint32_t row = FindItem(model, blocks, TranscriptItemKind::FoldRow, L"List files");
        CHECK(row != kNoTranscriptItem && model.items[row].fold == 0 && model.folds[0].row == row && model.folds[0].end - model.folds[0].first == 3,
              "items: the tool list is a fold row followed by its three items' blocks");
        CHECK(row != kNoTranscriptItem && model.items[row + 1].firstInFold && model.items[row + 1].gap == static_cast<float>(kTranscriptFoldFirstGap) &&
                  !model.items[row + 2].firstInFold,
              "items: the fold's first block starts its panel with the panel's 3 DIPs, the next ones with their own gaps");
        CHECK(FindItem(model, blocks, TranscriptItemKind::EmptyNote, L"no tool calls") != kNoTranscriptItem &&
                  FindItem(model, blocks, TranscriptItemKind::Block, L"no tool calls") == kNoTranscriptItem,
              "items: '(no tool calls)' is one note - its block is no item of its own");
        const auto speakerOf = [&](std::wstring_view words) {
            const uint32_t i = FindItem(model, blocks, TranscriptItemKind::Block, words);
            return i == kNoTranscriptItem ? TranscriptSpeaker::None : model.items[i].speaker;
        };
        CHECK(speakerOf(L"Fix the greeting") == TranscriptSpeaker::User && speakerOf(L"Greeting fixed.") == TranscriptSpeaker::Claude &&
                  speakerOf(L"You're welcome.") == TranscriptSpeaker::Claude && speakerOf(L"a message from a teammate") == TranscriptSpeaker::Peer,
              "items: each quote wears its speaker's bar - the user's message, Claude's replies, the teammate's message");
        CHECK(speakerOf(L"\x276F User") == TranscriptSpeaker::User && speakerOf(L"Turn 2") == TranscriptSpeaker::None,
              "items: a label carries its own speaker; a heading resets it");
        CHECK(model.turns.size() == 3 && model.turns[0].first == 1 && model.turns[2].first == 3, "items: the three turn headings, in order");
        CHECK(model.sessions.size() == 3 && model.sessions[1] != kNoTranscriptItem && model.sessions[2] != kNoTranscriptItem &&
                  model.items[model.sessions[2]].session == 2,
              "items: each session's heading is found by its number");
        const uint32_t chainRow = FindItem(model, blocks, TranscriptItemKind::Block, L"forked from session 1 on");
        CHECK(chainRow != kNoTranscriptItem && model.items[chainRow].chainRow && !model.items[model.sessions[1]].chainRow,
              "items: the chain list's rows are marked; the headings are not");
        const uint32_t reply = FindItem(model, blocks, TranscriptItemKind::Block, L"Greeting fixed.");
        CHECK(reply != kNoTranscriptItem && model.items[reply].lineCount == 2 && model.lineLengths[model.items[reply].lineBegin] == 15 &&
                  model.items[reply].indent == 13.0f,
              "items: a two-line quoted reply's shape - two hard lines, the first 15 characters - under one quote's indent");
        const auto closed = BuildTranscriptItems(blocks, areas, chain, false, true);
        CHECK(closed.items.size() == model.items.size() + 1 && closed.items.back().kind == TranscriptItemKind::Closing &&
                  closed.items.back().block == blocks.size(),
              "items: a cut or failed view ends with its closing note");
        const auto plain = BuildTranscriptItems(blocks, {}, chain, false, false);
        CHECK(plain.folds.empty() && plain.items.size() == blocks.size(), "items: without areas (Minimal, Compact) every block is one item");
    }

    // ---- the Diff tab: its three special forms ----
    {
        const auto blocks = ParseMarkdownBlocks(kDiffFixture, OverlayParseOptions()).blocks;
        const MdSessionChain chain = MdFindSessionChain(blocks);
        const auto model = BuildTranscriptItems(blocks, {}, chain, true, false);
        CHECK(CompareItemsWithOldBuild(L"diff fixture", blocks, {}, chain, true, model) == 0, "items diff: the Diff fixture's items are the old build's elements");
        const uint32_t heading = FindItem(model, blocks, TranscriptItemKind::DiffHeading, L"Turn 1");
        CHECK(heading != kNoTranscriptItem && model.items[heading].turn == 1 && model.turns.size() == 2, "items diff: a turn heading with its counts is a Diff heading, turn 1");
        CHECK(FindItem(model, blocks, TranscriptItemKind::DiffBashRow, L"Run the tests") != kNoTranscriptItem &&
                  FindItem(model, blocks, TranscriptItemKind::DiffBashRow, L"List files") != kNoTranscriptItem,
              "items diff: both Bash rows are chip rows");
        const uint32_t card = FindItem(model, blocks, TranscriptItemKind::DiffCard, L"print('hello')");
        CHECK(card != kNoTranscriptItem && model.cards.size() == 1 && model.cards[0].second == card && model.items[card].lineCount == 7,
              "items diff: the diff block is a card, listed for the outline, its seven diff lines its shape");
        CHECK(FindItem(model, blocks, TranscriptItemKind::Block, L"-quoted") != kNoTranscriptItem, "items diff: a diff QUOTED in a reply stays a code block");
        const auto asText = BuildTranscriptItems(blocks, {}, chain, false, false);
        CHECK(asText.cards.empty() && FindItem(asText, blocks, TranscriptItemKind::Block, L"print('hello')") != kNoTranscriptItem,
              "items diff: the same document on a text level has no special forms");
    }

    // ---- every turns golden at every level: the model is the old build ----
    {
        size_t documents = 0;
        size_t items = 0;
        size_t folds = 0;
        size_t different = 0;
        std::error_code error;
        for (const auto& entry : fs::directory_iterator(MarkdownHarnessDir() / L"turns" / L"expected", error))
        {
            const auto leaf = entry.path().filename().wstring();
            if (entry.path().extension() != L".md")
            {
                continue;
            }
            const auto blocks = ParseMarkdownBlocks(ReadUtf8File(entry.path()), OverlayParseOptions()).blocks;
            // Areas only where the overlay finds them: the levels whose full call lines show (Default, Full, Max).
            const bool folding = leaf.find(L"-default.") != std::wstring::npos || leaf.find(L"-full.") != std::wstring::npos ||
                                 leaf.find(L"-max.") != std::wstring::npos;
            const auto areas = folding ? MdFindToolAreas(blocks) : std::vector<MdToolArea>{};
            const auto chain = MdFindSessionChain(blocks);
            const auto model = BuildTranscriptItems(blocks, areas, chain, false, false);
            different += CompareItemsWithOldBuild(leaf.c_str(), blocks, areas, chain, false, model) > 0 ? 1 : 0;
            ++documents;
            items += model.items.size();
            folds += model.folds.size();
        }
        CHECK(documents == 55, "items goldens: all 55 turns goldens were read");
        CHECK(different == 0, "items goldens: in every golden the model's items are the old build's elements, fact for fact");
        CHECK(items > 1000 && folds > 20, "items goldens: a thousand items and the goldens' folds were compared");
    }

    // ---- the estimates ----
    {
        const auto blocks = ParseMarkdownBlocks(kItemsFixture, OverlayParseOptions()).blocks;
        const auto areas = MdFindToolAreas(blocks);
        const auto chain = MdFindSessionChain(blocks);
        const auto model = BuildTranscriptItems(blocks, areas, chain, false, true);
        TranscriptItemMetrics wide;
        wide.width = 900.0;
        bool positive = true;
        for (size_t i = 0; i < model.items.size(); ++i)
        {
            positive = positive && EstimateTranscriptItemHeight(model, i, blocks, wide, true) > 0.0;
        }
        CHECK(positive, "estimates: every item of every kind has a height");
        CHECK(EstimateTranscriptItemHeight(model, model.items.size(), blocks, wide, true) == 0.0, "estimates: an item past the end has none");

        const uint32_t code = FindItem(model, blocks, TranscriptItemKind::Block, L"print('bye')");
        CHECK(code != kNoTranscriptItem &&
                  std::fabs(EstimateTranscriptItemHeight(model, code, blocks, wide, true) - (model.items[code].gap + 16.0 + 2.0 * 12.5 * 1.3)) < 1e-9,
              "estimates: a two-line code block is its gap, its padding and two mono lines");

        // One long paragraph: narrower is taller, no wrap is one line.
        const auto longBlocks = ParseMarkdownBlocks(std::wstring(2000, L'x') + L" end", OverlayParseOptions()).blocks;
        const auto longModel = BuildTranscriptItems(longBlocks, {}, MdSessionChain{}, false, false);
        TranscriptItemMetrics narrow = wide;
        narrow.width = 400.0;
        TranscriptItemMetrics noWrap = wide;
        noWrap.wrap = false;
        const double atWide = EstimateTranscriptItemHeight(longModel, 0, longBlocks, wide, true);
        const double atNarrow = EstimateTranscriptItemHeight(longModel, 0, longBlocks, narrow, true);
        const double unwrapped = EstimateTranscriptItemHeight(longModel, 0, longBlocks, noWrap, true);
        CHECK(atNarrow > atWide && atWide > unwrapped && std::fabs(unwrapped - 14.0 * 1.33) < 1e-9,
              "estimates: a 2004-character paragraph is taller in a narrower column, one line without wrap");

        // A heading of the same words is taller at a bigger level.
        const auto h1 = ParseMarkdownBlocks(L"# The same words", OverlayParseOptions()).blocks;
        const auto h3 = ParseMarkdownBlocks(L"### The same words", OverlayParseOptions()).blocks;
        CHECK(EstimateTranscriptItemHeight(BuildTranscriptItems(h1, {}, MdSessionChain{}, false, false), 0, h1, wide, true) >
                  EstimateTranscriptItemHeight(BuildTranscriptItems(h3, {}, MdSessionChain{}, false, false), 0, h3, wide, true),
              "estimates: an h1 is taller than an h3 of the same words");

        // A card: open = its header, its rows and its expand rows; closed = its header alone.
        const auto diffBlocks = ParseMarkdownBlocks(kDiffFixture, OverlayParseOptions()).blocks;
        const auto diffModel = BuildTranscriptItems(diffBlocks, {}, MdFindSessionChain(diffBlocks), true, false);
        const uint32_t card = FindItem(diffModel, diffBlocks, TranscriptItemKind::DiffCard, L"print('hello')");
        if (card != kNoTranscriptItem)
        {
            const double gap = diffModel.items[card].gap;
            const double open = EstimateTranscriptItemHeight(diffModel, card, diffBlocks, wide, true);
            const double closedCard = EstimateTranscriptItemHeight(diffModel, card, diffBlocks, wide, false);
            CHECK(std::fabs(closedCard - (gap + 32.0)) < 1e-9, "estimates: a closed card is its header bar");
            CHECK(std::fabs(open - (gap + 32.0 + 5.0 * 19.0 + 2.0 * 24.0)) < 1e-9,
                  "estimates: an open card adds its five drawn rows (the @@ row and four lines) and its two expand rows");
        }
        else
        {
            CHECK(false, "estimates: the Diff fixture has its card");
        }
    }
#endif
}
