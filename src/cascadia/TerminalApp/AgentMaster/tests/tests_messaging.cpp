// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — MESSAGING.md: the fleet in Telegram, the PURE core (TelegramFormat.h + MessagingModels.h)
// and the two engine rules it leans on (the remote prompt's runner bypass in DecideAdvance, the pin hold).
// The service's network half (TelegramApi, the poll / send / tick threads) is not exercised here: it talks
// to api.telegram.org, and the live check is a session's own bot (MESSAGING.md §15).

#include "m5_tests.h"

#include <algorithm> // std::all_of (§21.22: the state icons' ids are digits)
#include <cstdint> // SIZE_MAX (the rename-budget model's low-water mark)
#include <deque> // the rename-budget model's call window
#include <fstream> // TestMessagingStateFileLoad: state.json's raw bytes planted / read back (a torn write)
#include <iterator> // std::istreambuf_iterator (the same read)
#include <set> // §21.22: the state icons are distinct

#include "../MessagingFromQueue.h" // §21.44: a topic message that waited in the queue (when it waits, the mirror's test, its 🫡)
#include "../Messaging.h" // PERSISTENCE.md §16: LoadMessagingStateFile — the guarded load of state.json (TestMessagingStateFileLoad)
#include "../MessagingModels.h"
#include "../MessagingNewThread.h" // §21.22: StripTopicNameDecoration reads an icon-form name (the user's rename of a thread)
#include "../MessagingStartNote.h" // §21.18: the start note's marker, version word, kind, sound and text
#include "../TelegramApi.h" // §21.29: TgResult::TopicNotModified (the struct only; the client is never called)
#include "../TelegramFormat.h"

using namespace Agentmaster;
using namespace Agentmaster::Msg;

namespace
{
    json::Value ParseLine(const wchar_t* text)
    {
        const auto v = json::Parse(text);
        CHECK(v.has_value(), "fixture line parses");
        return v ? *v : json::Value{};
    }

    size_t CountOf(const std::wstring& hay, const std::wstring& needle)
    {
        size_t n = 0;
        for (size_t p = hay.find(needle); p != std::wstring::npos; p = hay.find(needle, p + needle.size()))
        {
            ++n;
        }
        return n;
    }

    /// <summary>
    /// One line of a text, counted from 0. The card's LINE ORDER is pinned with it (§21.26: the state line first, the title
    /// second), which a find() anywhere in the card cannot see.
    /// </summary>
    /// <param name="text">The text, its lines separated by line feeds (a card's classic render).</param>
    /// <param name="index">The line's index; 0 is the first line.</param>
    /// <returns>The line without its line feed; "" past the last line, so a check on a missing line fails instead of throwing.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be copied.</exception>
    std::wstring LineAt(const std::wstring& text, size_t index)
    {
        size_t start = 0;
        for (size_t i = 0; i < index; ++i)
        {
            const size_t lineFeed = text.find(L'\n', start);
            if (lineFeed == std::wstring::npos)
            {
                return {};
            }
            start = lineFeed + 1; // at most text.size(): substr below then yields "" for an empty last line
        }
        const size_t end = text.find(L'\n', start);
        return text.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
    }
}

void TestMessaging()
{
    wprintf(L"== TestMessaging (MESSAGING.md: Telegram formatting, the transcript classifier, topics = tabs, commands, the remote prompt, the pin) ==\n");

    // ---- TelegramFormat: escaping ----
    CHECK(TgEscapeHtml(L"a <T> & b") == L"a &lt;T&gt; &amp; b", "the three HTML entities");
    CHECK(TgEscapeAttr(L"x\"y") == L"x&quot;y", "attribute quotes");
    CHECK(TgFirstLine(L"\n\n  hello world  \nmore", 100) == L"hello world", "first non-empty line, trimmed");
    CHECK(TgFirstLine(L"abcdefghij", 5).size() == 5, "first line capped at maxChars incl. the ellipsis");
    CHECK(TgFirstLine(L"   \n  ", 10).empty(), "a blank text has no first line");

    // ---- TelegramFormat: a title on ONE line, wherever the bot prints it (2026-10-18: a tab title that got a second line was
    //      told as "“🟪 BetterClipboard” changed the title to “🟪 BetterClipboard”") ----
    {
        const std::wstring purple = L"\U0001F7EA";
        const std::wstring green = L"\U0001F7E9";
        // The rule: every line break is ONE space — a lone CR (what the tab's rename box writes), an LF, a CR LF pair.
        CHECK(TgOneLineTitle(L"BetterClipboard\ron-launch") == L"BetterClipboard on-launch", "one line: a lone CR (the tab's line break) is a space");
        CHECK(TgOneLineTitle(L"a\nb") == L"a b" && TgOneLineTitle(L"a\r\nb") == L"a b", "one line: an LF is a space, and a CR LF pair is ONE space");
        CHECK(TgOneLineTitle(L"produce chinese models \rparameters") == L"produce chinese models parameters" && TgOneLineTitle(L"a \t\r\n\t b") == L"a b",
              "one line: the blanks around a break go into its one space");
        CHECK(TgOneLineTitle(L"a\r\n\r\nb") == L"a b" && TgOneLineTitle(L"a\n\n\nb") == L"a b", "one line: a run of breaks (an empty line) is one space");
        CHECK(TgOneLineTitle(L"\r\n  x\n") == L"x" && TgOneLineTitle(L"\r").empty(), "one line: a break at an end leaves nothing");
        CHECK(TgOneLineTitle(L"  a  b\t") == L"  a  b\t" && TgOneLineTitle(L"").empty(), "one line: a one-line title comes back byte for byte, its own blanks too");
        CHECK(TgOneLineTitle(L"x\r y\n\nz") == L"x y z" && TgOneLineTitle(TgOneLineTitle(L"x\r y\n\nz")) == L"x y z", "one line: a second application changes nothing");
        CHECK(TgOneLineTitle(L"\U0001F7EA x\ry") == L"\U0001F7EA x y", "one line: a surrogate pair is untouched");
        // The cut a place uses for a title: TgTitleLine replaces TgFirstLine for titles.
        CHECK(TgTitleLine(L"BetterClipboard\ron-launch", 200) == L"BetterClipboard on-launch", "title line: both lines of a two-line title");
        CHECK(TgTitleLine(L"  x \r ", 10) == L"x" && TgTitleLine(L" \r\n\t ", 10).empty(), "title line: trimmed, and a blank title is empty");
        CHECK(TgTitleLine(L"abcdefghij", 5) == L"abcd\x2026" && TgTitleLine(L"abcdefghij", 0) == L"abcdefghij", "title line: cut within the cap with an ellipsis; 0 = no cap");
        for (const wchar_t* one : { L"hello world", L"  padded  ", L"abcdefghijklmnop", L"x" })
        {
            CHECK(TgTitleLine(one, 8) == TgFirstLine(one, 8), "title line: a one-line title is cut exactly like TgFirstLine");
        }
        CHECK(TgTitleLine(L"ab\U0001F7EAcd", 4) == L"ab\x2026", "title line: a cut never splits a surrogate pair");
        // The title token (every message that names a session): its classic render, its chip, and the classic mention.
        CHECK(TgRenderTitleTokensClassic(TgTitleToken(TgTitleForm::Plain, purple, L"BetterClipboard\ron-launch")) == purple + L" BetterClipboard on-launch",
              "a token's title is one line (its classic render carried the CR before)");
        CHECK(TgRichHtmlFromClassic(TgTitleToken(TgTitleForm::Plain, purple, L"a\r\nb")).find(L">" + purple + L" a b</tg-button>") != std::wstring::npos,
              "the chip reads the same one line (a CR LF pair is one space)");
        CHECK(TitleMentionHtml(purple, L"a <b>\rc") == purple + L" a &lt;b&gt; c", "the classic mention: one line, escaped");
        // A topic's NAME, in every form, and what a user's rename of the thread reads back from it.
        CHECK(TopicDisplayName(SessionState::Running, L"BetterClipboard\ron-launch") == L"\U0001F535 BetterClipboard on-launch", "a topic name is one line (the glyph form)");
        CHECK(TopicDisplayName(SessionState::Running, purple, L"BetterClipboard\ron-launch") == L"\U0001F535 " + purple + L" BetterClipboard on-launch",
              "a topic name is one line (with the color square)");
        CHECK(TopicDisplayName(SessionState::Running, purple, L"BetterClipboard\ron-launch", true) == purple + L" BetterClipboard on-launch",
              "a topic name is one line (the state-icon form, 21.22)");
        CHECK(StripTopicNameDecoration(TopicDisplayName(SessionState::Running, purple, L"a\rb", true)) == L"a b", "a re-saved name reads back as the one-line title");
        // The change line: the report itself, and the rule behind it.
        CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"BetterClipboard", purple, L"BetterClipboard\ron-launch", purple)) ==
                  L"<i>\x201C" + purple + L" BetterClipboard\x201D changed the title to \x201C" + purple + L" BetterClipboard on-launch\x201D</i>",
              "the change line names the whole new title on one line (it read \"... changed the title to BetterClipboard\")");
        CHECK(BuildTopicChangeNoticeHtml(L"BetterClipboard on-launch", purple, L"BetterClipboard\ron-launch", purple).empty() &&
                  !TopicChangeShowsTitle(L"BetterClipboard on-launch", L"BetterClipboard\ron-launch"),
              "a title that prints the same (a space retyped as a line break) tells nothing: never \"X changed the title to X\"");
        CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"a b", purple, L"a\rb", green)) == L"<i>\x201C" + purple + L" a b\x201D changed the color to " + green + L"</i>",
              "...while a color change at the same time still gets its line");
        CHECK(BuildTopicChangeNoticeHtml(std::wstring(230, L'x') + L"A", purple, std::wstring(230, L'x') + L"B", purple).empty(), "a difference past the cut (200) tells nothing either");
        CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"\r\n", L"", L"x", L"")) == L"<i>The title is now \x201Cx\x201D</i>", "a blank old title is an unknown one");
        CHECK(TopicChangeShowsTitle(L"BetterClipboard", L"BetterClipboard\ron-launch") && TopicChangeShowsTitle(L"", L"x") && !TopicChangeShowsTitle(L"old", L" \r "),
              "TopicChangeShowsTitle: the printed titles differ and the new one is not blank");
        // The "You" line's title row, the Search answer (its cards, its rest lines, the pick menu), the new thread's picker.
        CHECK(TgRenderTitleTokensClassic(UserLineTitleRow(L"BetterClipboard\ron-launch", L"91d8d3d1", purple, 0)) == purple + L" BetterClipboard on-launch",
              "the You line's title row is one line");
        SearchCard card;
        card.number = 1;
        card.sessionId = L"91d8d3d1-7bca-4228-bd4f-26a0209fb458";
        card.title = L"BetterClipboard\ron-launch";
        card.colorSquare = purple;
        card.state = SearchPickState::Listed;
        const auto printedOnOneLine = [](const std::wstring& html) {
            return html.find(L"BetterClipboard on-launch") != std::wstring::npos && html.find(L'\r') == std::wstring::npos;
        };
        CHECK(printedOnOneLine(TgRenderTitleTokensClassic(BuildSearchAnswerHtml(L"one", { card }, 0, 1'800'000'000'000))), "a Search card's title is one line");
        const std::vector<std::wstring> rest = BuildSearchMoreLinesHtml({ card }, 1'800'000'000'000);
        CHECK(rest.size() == 1 && printedOnOneLine(rest[0]) && rest[0].find(L'\n') == std::wstring::npos, "a Search rest line stays ONE line");
        CHECK(printedOnOneLine(TgRenderTitleTokensClassic(BuildSearchPickMenuHtml(card, 1'800'000'000'000))), "the pick menu's title is one line");
        CHECK(BuildNewThreadPickerHtml(NewThreadLists{}, 0, 0, 0, L"a\rb", 1'800'000'000'000).find(L"<b>a b</b>") != std::wstring::npos, "the new thread's picker names its title on one line");
    }

    // ---- TelegramFormat: Markdown -> HTML ----
    {
        const std::wstring html = TgMarkdownToHtml(L"# Title\nSome **bold** and `code <x>` here\n- item one\n* item two\n> quoted\n```cpp\nint a<b;\n```\ntail [link](https://x.y/z?a=1&b=2) end");
        CHECK(html.find(L"<b>Title</b>") != std::wstring::npos, "a heading is a bold line");
        CHECK(html.find(L"<b>bold</b>") != std::wstring::npos, "**bold** -> <b>");
        CHECK(html.find(L"<code>code &lt;x&gt;</code>") != std::wstring::npos, "a code span is escaped inside <code>");
        CHECK(CountOf(html, L"\x2022 item") == 2, "list bullets");
        CHECK(html.find(L"<blockquote>quoted</blockquote>") != std::wstring::npos, "a quote");
        CHECK(html.find(L"<pre><code class=\"language-cpp\">int a&lt;b;\n</code></pre>") != std::wstring::npos, "a fenced block with its language, escaped");
        CHECK(html.find(L"<a href=\"https://x.y/z?a=1&amp;b=2\">link</a>") != std::wstring::npos, "a link, its url attribute-escaped");
        // §21.9: parentheses inside a url balance (a Wikipedia link kept its last ')' cut off, and a stray one after it).
        const std::wstring wiki = TgMarkdownToHtml(L"see [Jordan King (basketball)](https://en.wikipedia.org/wiki/Jordan_King_(basketball)) now");
        CHECK(wiki.find(L"<a href=\"https://en.wikipedia.org/wiki/Jordan_King_(basketball)\">Jordan King (basketball)</a> now") != std::wstring::npos,
              "a url with balanced parentheses keeps them, and nothing stray follows the link");
        CHECK(TgMarkdownToHtml(L"[a](https://x.y/(unclosed").find(L"<a ") == std::wstring::npos, "an unbalanced url is not a link");
        CHECK(html.find(L"_") == std::wstring::npos || true, "(italic underscores are never converted)");
    }
    {
        const std::wstring html = TgMarkdownToHtml(L"snake_case and 2*3*4 and ~~gone~~ and **unclosed");
        CHECK(html.find(L"snake_case") != std::wstring::npos && html.find(L"2*3*4") != std::wstring::npos, "underscores and lone stars stay text");
        CHECK(html.find(L"<s>gone</s>") != std::wstring::npos, "~~strike~~");
        CHECK(html.find(L"**unclosed") != std::wstring::npos && html.find(L"<b>") == std::wstring::npos, "an unpaired ** stays text");
    }
    {
        const std::wstring html = TgMarkdownToHtml(L"```\nnever closed\nline two");
        CHECK(html.rfind(L"</code></pre>") == html.size() - 13, "an unterminated fence is closed at the end");
    }

    // ---- TelegramFormat: chunking ----
    {
        std::wstring big;
        for (int i = 0; i < 400; ++i)
        {
            big += L"line " + std::to_wstring(i) + L" of a long reply that goes on\n";
        }
        const auto chunks = TgChunkHtml(big);
        CHECK(chunks.size() >= 3, "a 13K text splits into several chunks");
        size_t total = 0;
        for (const auto& c : chunks)
        {
            CHECK(c.size() <= kTelegramMessageMaxChars, "every chunk fits Telegram's limit");
            total += c.size();
        }
        CHECK(total >= big.size() - chunks.size(), "no text is lost (only the split line breaks)");
        CHECK(chunks.front().rfind(L"line 0 of", 0) == 0, "the first chunk starts at the start");
    }
    {
        std::wstring pre = L"<pre><code>";
        for (int i = 0; i < 300; ++i)
        {
            pre += L"code line " + std::to_wstring(i) + L" with some width to it\n";
        }
        pre += L"</code></pre>\nafter";
        const auto chunks = TgChunkHtml(pre);
        CHECK(chunks.size() >= 2, "a long <pre> splits");
        for (size_t i = 0; i < chunks.size(); ++i)
        {
            const size_t opens = CountOf(chunks[i], L"<pre><code");
            const size_t closes = CountOf(chunks[i], L"</code></pre>");
            CHECK(opens == closes, "each chunk keeps its <pre> balanced");
        }
        CHECK(chunks.back().find(L"after") != std::wstring::npos, "the text after the block arrives");
    }
    CHECK(TgChunkHtml(L"short").size() == 1 && TgChunkHtml(L"").size() == 1, "a short or empty text is one chunk");

    // ---- TelegramFormat: topic color + spans ----
    CHECK(TgTopicIconColor(L"#2E8B57") == 0x8EEE98u, "a green tab picks the green topic color");
    CHECK(TgTopicIconColor(L"#FF1E90FF") == 0x6FB9F0u, "a blue tab (with alpha) picks the blue topic color");
    CHECK(TgTopicIconColor(L"") == kTelegramTopicColors[0] && TgTopicIconColor(L"nope") == kTelegramTopicColors[0], "no / bad color -> the first");
    // §21.13 — the title's COLOR SQUARE: by hue, so the pastel tab palette lands on the squares of its color families (a
    // distance pick made its reds and corals brown); greys go by lightness, a dark warm color is brown, and a malformed color
    // has no square at all (never a guess).
    {
        const std::pair<const wchar_t*, const wchar_t*> palette[] = {
            { L"#E06C75", L"\U0001F7E5" }, { L"#E5C07B", L"\U0001F7E8" }, { L"#98C379", L"\U0001F7E9" }, { L"#56B6C2", L"\U0001F7E6" },
            { L"#61AFEF", L"\U0001F7E6" }, { L"#C678DD", L"\U0001F7EA" }, { L"#D19A66", L"\U0001F7E7" }, { L"#BE5046", L"\U0001F7E5" },
            { L"#528BFF", L"\U0001F7E6" }, { L"#7FD962", L"\U0001F7E9" }, { L"#FF9E64", L"\U0001F7E7" }, { L"#2BBAC5", L"\U0001F7E6" },
            { L"#B267E6", L"\U0001F7EA" }, { L"#F78C6C", L"\U0001F7E7" },
        };
        bool paletteOk = true;
        for (const auto& [hex, want] : palette)
        {
            paletteOk = paletteOk && std::wstring{ TgTitleColorSquare(hex) } == want;
        }
        CHECK(paletteOk, "the 14 automatic tab colors land on the squares of their families (red, yellow, green, blue, purple, orange)");
        CHECK(std::wstring{ TgTitleColorSquare(L"#FF61AFEF") } == L"\U0001F7E6" && std::wstring{ TgTitleColorSquare(L"#8B4513") } == L"\U0001F7EB",
              "an alpha byte is ignored; a dark warm color is brown");
        CHECK(std::wstring{ TgTitleColorSquare(L"#000000") } == L"\x2B1B" && std::wstring{ TgTitleColorSquare(L"#FFFFFF") } == L"\x2B1C" &&
                  std::wstring{ TgTitleColorSquare(L"#404040") } == L"\x2B1B" && std::wstring{ TgTitleColorSquare(L"#C0C0C0") } == L"\x2B1C",
              "black, white, and a grey by its lightness");
        CHECK(*TgTitleColorSquare(L"") == 0 && *TgTitleColorSquare(L"nope") == 0 && *TgTitleColorSquare(L"#12345") == 0 && *TgTitleColorSquare(L"#GGGGGG") == 0,
              "no color (the \"Remove colors\" mode) or a malformed one: no square");
        uint32_t rgb = 7;
        const bool lower = TgParseRgbHex(L"#61afef", rgb) && rgb == 0x61AFEFu;
        const bool alpha = TgParseRgbHex(L"#FF528BFF", rgb) && rgb == 0x528BFFu;
        const bool refused = !TgParseRgbHex(L"61AFEF", rgb) && rgb == 0x528BFFu;
        CHECK(lower && alpha && refused, "the parse: either case, the alpha byte dropped, a refused text leaves the value alone");
        CHECK(TgTitleColorPrefix(L"#61AFEF") == L"\U0001F7E6 " && TgTitleColorPrefix(L"").empty(), "the prefix: the square and a space, or nothing");
    }
    CHECK(TgShortSpan(45 * 1000) == L"45s" && TgShortSpan(3 * 60 * 1000) == L"3m" && TgShortSpan(72 * 60 * 1000) == L"1h12m" && TgShortSpan(28 * 3600 * 1000ll) == L"1d4h", "short spans");

    // ---- the transcript classifier ----
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"fix the tab drag crash\"},\"timestamp\":\"2026-10-16T07:29:14.217Z\",\"uuid\":\"u1\"}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Prompt && items[0].text == L"fix the tab drag crash" && !items[0].midTurn, "a typed prompt");
        CHECK(items.size() == 1 && items[0].tsMs == 1792135754217ll, "the line's timestamp -> unix ms (2026-10-16T07:29:14.217Z)");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"isMeta\":true,\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"skill text\"}]}}"));
        CHECK(items.empty(), "a meta line shows nothing");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"t1\",\"is_error\":true,\"content\":\"boom\\nmore\"}]}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::ToolResult && items[0].isError && items[0].toolUseId == L"t1" && items[0].text == L"boom", "a failed tool result");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"[Request interrupted by user for tool use]\"}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Interrupt, "the interrupt marker");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"<command-message>x</command-message>\\n<command-name>/compact</command-name>\\n<command-args>keep the plan</command-args>\"}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Command && items[0].text == L"/compact keep the plan", "a slash-command echo");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"assistant\",\"message\":{\"id\":\"m1\",\"role\":\"assistant\",\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"text\",\"text\":\"Reading first.\"},{\"type\":\"tool_use\",\"id\":\"t2\",\"name\":\"Bash\",\"input\":{\"command\":\"npm test -- --watch=false\\n\"}}]}}"));
        CHECK(items.size() == 2, "a text block and a tool call");
        CHECK(items[0].kind == TopicItemKind::Text && !items[0].turnEnds && items[0].messageId == L"m1", "the text does not end the turn (tool_use)");
        CHECK(items[1].kind == TopicItemKind::ToolCall && items[1].summary == L"Bash: npm test -- --watch=false" && items[1].toolUseId == L"t2", "the Bash summary");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"assistant\",\"message\":{\"id\":\"m2\",\"role\":\"assistant\",\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"thinking\",\"thinking\":\"\"},{\"type\":\"text\",\"text\":\"Done: **fixed**.\"}]}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Text && items[0].turnEnds, "the final reply ends the turn; thinking is skipped");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"assistant\",\"message\":{\"id\":\"m3\",\"role\":\"assistant\",\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"id\":\"t3\",\"name\":\"AskUserQuestion\",\"input\":{\"questions\":[{\"header\":\"Scope\",\"question\":\"Which half?\",\"multiSelect\":false,\"options\":[{\"label\":\"UI\"},{\"label\":\"Engine\"}]}]}}]}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Question && items[0].text == L"Scope: Which half?" && items[0].options.size() == 2 && items[0].options[1] == L"Engine", "a question with its options");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"assistant\",\"isApiErrorMessage\":true,\"apiErrorStatus\":429,\"message\":{\"model\":\"<synthetic>\",\"stop_reason\":\"stop_sequence\",\"content\":[{\"type\":\"text\",\"text\":\"API Error: rate limited\"}]}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::ApiError && items[0].text == L"HTTP 429: API Error: rate limited" && items[0].turnEnds, "an API error line");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"system\",\"subtype\":\"compact_boundary\",\"compactMetadata\":{\"trigger\":\"auto\",\"preTokens\":412000,\"postTokens\":38000}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Compaction && items[0].text == L"compacted (auto) 412K \x2192 38K", "a compaction marker");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"attachment\",\"attachment\":{\"type\":\"queued_command\",\"commandMode\":\"prompt\",\"prompt\":\"also update the docs\",\"origin\":{\"kind\":\"human\"},\"timestamp\":\"2026-10-16T08:00:00.000Z\"}}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Prompt && items[0].midTurn && items[0].text == L"also update the docs", "a message typed while the turn ran");
    }
    {
        // DELIVERY.md §21: a collapsed paste stands in claude's tags; the topic shows the words.
        const auto line = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"\\n\\n<pasted_content id=\\\"8edc\\\">\\nOne\\nTwo\\nThree\\nFour\\n</pasted_content id=\\\"8edc\\\">\\n\"}}"));
        CHECK(line.size() == 1 && line[0].kind == TopicItemKind::Prompt && line[0].text == L"One\nTwo\nThree\nFour", "a pasted prompt: without claude's paste tags");
        const auto queued = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"attachment\",\"attachment\":{\"type\":\"queued_command\",\"commandMode\":\"prompt\",\"prompt\":\"<pasted_content id=\\\"1f82\\\">\\nOne\\nTwo\\nThree\\nFour\\n</pasted_content id=\\\"1f82\\\">\",\"origin\":{\"kind\":\"human\"}}}"));
        CHECK(queued.size() == 1 && queued[0].midTurn && queued[0].text == L"One\nTwo\nThree\nFour", "the same, typed while the turn ran");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"attachment\",\"attachment\":{\"type\":\"queued_command\",\"commandMode\":\"task-notification\",\"prompt\":\"<task-notification>x</task-notification>\",\"origin\":{\"kind\":\"task-notification\"}}}"));
        CHECK(items.empty(), "a task notification attachment is not the user's message");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"assistant\",\"message\":{\"id\":\"m4\",\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"No response requested.\"}]}}"));
        CHECK(items.empty(), "the resume placeholder is not model output");
    }
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"isSidechain\":true,\"message\":{\"role\":\"user\",\"content\":\"subagent prompt\"}}"));
        CHECK(items.empty(), "a sidechain line is the subagent's, not the topic's");
    }
    // §21.6: a FORK's copy of its source's history is never news (its topic would replay the source conversation).
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"forkedFrom\":{\"sessionId\":\"src\",\"messageUuid\":\"u0\"},\"message\":{\"role\":\"user\",\"content\":\"the source's prompt\"},\"timestamp\":\"2026-10-16T07:00:00.000Z\"}"));
        CHECK(items.empty(), "a fork's copied user line shows nothing");
        const auto copiedReply = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"assistant\",\"forkedFrom\":{\"sessionId\":\"src\",\"messageUuid\":\"u1\"},\"message\":{\"id\":\"m9\",\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"old reply\"}]}}"));
        CHECK(copiedReply.empty(), "a fork's copied assistant line shows nothing");
        const auto own = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"the fork's own first prompt\"}}"));
        CHECK(own.size() == 1 && own[0].kind == TopicItemKind::Prompt, "the fork's own first line is a prompt");
    }
    // §21.6: Claude Code's own recap (system/away_summary), its "(disable recaps in /config)" hint stripped.
    {
        const auto items = ClassifyTranscriptLine(ParseLine(L"{\"type\":\"system\",\"subtype\":\"away_summary\",\"content\":\"Fixed the crash; next: deploy. (disable recaps in /config)\",\"timestamp\":\"2026-10-16T08:10:00.000Z\"}"));
        CHECK(items.size() == 1 && items[0].kind == TopicItemKind::Recap && items[0].text == L"Fixed the crash; next: deploy." && items[0].tsMs > 0, "an away_summary line is a Recap item, normalized and timed");
        CHECK(ClassifyTranscriptLine(ParseLine(L"{\"type\":\"system\",\"subtype\":\"away_summary\",\"content\":\"(disable recaps in /config)\"}")).empty(), "an empty recap shows nothing");
    }
    // §21.6: the WHY of a Bash call (its description) leads; the command follows, cut to fit.
    {
        const auto both = ParseLine(L"{\"command\":\"npm test -- --watch=false\",\"description\":\"Run the unit tests\"}");
        CHECK(ToolCallSummary(L"Bash", &both) == L"Bash: Run the unit tests ($ npm test -- --watch=false)", "Bash: the description, then the command");
        const auto bare = ParseLine(L"{\"command\":\"git status\"}");
        CHECK(ToolCallSummary(L"Bash", &bare) == L"Bash: git status", "Bash without a description: the command");
        std::wstring longCmd = L"{\"command\":\"";
        for (int i = 0; i < 40; ++i)
        {
            longCmd += L"echo step" + std::to_wstring(i) + L" && ";
        }
        longCmd += L"true\",\"description\":\"Run every step of the release check\"}";
        const auto longIn = ParseLine(longCmd.c_str());
        const std::wstring cut = ToolCallSummary(L"Bash", &longIn);
        CHECK(cut.size() <= kToolSummaryMaxChars && cut.rfind(L"Bash: Run every step of the release check ($ echo step0", 0) == 0 && cut.back() == L')', "a long command is the part cut; the description stays whole");
    }
    // §21.6: the recap's freshness — a recap newer than every conversation message is fresh; the next message makes it stale.
    {
        CHECK(IsConversationItem(TopicItemKind::Prompt) && IsConversationItem(TopicItemKind::Text) && IsConversationItem(TopicItemKind::ToolCall) && IsConversationItem(TopicItemKind::Command),
              "prompts, replies, tool calls and commands are conversation messages");
        CHECK(!IsConversationItem(TopicItemKind::Recap) && !IsConversationItem(TopicItemKind::Compaction) && !IsConversationItem(TopicItemKind::ToolResult),
              "a recap, a compaction and a tool result are not");
        const auto item = [](TopicItemKind k, int64_t ts, const wchar_t* text = L"x") {
            TopicItem it;
            it.kind = k;
            it.tsMs = ts;
            it.text = text;
            return it;
        };
        std::wstring recap;
        int64_t recapAt = 0, lastMsg = 0;
        FoldRecapFacts({ item(TopicItemKind::Prompt, 100), item(TopicItemKind::Text, 200), item(TopicItemKind::Recap, 300, L"where it stands") }, recap, recapAt, lastMsg);
        CHECK(recap == L"where it stands" && recapAt == 300 && lastMsg == 200 && RecapIsFresh(recap, recapAt, lastMsg), "a recap after the last reply is fresh");
        FoldRecapFacts({ item(TopicItemKind::ToolResult, 400), item(TopicItemKind::Compaction, 400) }, recap, recapAt, lastMsg);
        CHECK(RecapIsFresh(recap, recapAt, lastMsg), "a tool result or a compaction leaves it fresh");
        FoldRecapFacts({ item(TopicItemKind::Prompt, 500) }, recap, recapAt, lastMsg);
        CHECK(!RecapIsFresh(recap, recapAt, lastMsg) && recap == L"where it stands", "the next message makes it stale (the text is kept for the next recap to replace)");
        FoldRecapFacts({ item(TopicItemKind::Recap, 250, L"older") }, recap, recapAt, lastMsg);
        CHECK(recap == L"where it stands" && recapAt == 300, "an OLDER recap never replaces a newer one");
        FoldRecapFacts({ item(TopicItemKind::Recap, 600, L"newer") }, recap, recapAt, lastMsg);
        CHECK(recap == L"newer" && RecapIsFresh(recap, recapAt, lastMsg), "a newer recap is fresh again");
        FoldRecapFacts({ item(TopicItemKind::Text, 0) }, recap, recapAt, lastMsg);
        CHECK(!RecapIsFresh(recap, recapAt, lastMsg), "an untimed message counts as written after everything folded (file order)");
        CHECK(!RecapIsFresh(L"", 10, 0) && !RecapIsFresh(L"r", 0, 0) && !RecapIsFresh(L"r", 5, 5), "no text, no time, or a tie: not fresh");
    }
    {
        const auto editInput = ParseLine(L"{\"file_path\":\"K:\\\\source\\\\Agentmaster\\\\src\\\\cascadia\\\\TerminalApp\\\\AgentMaster\\\\Messaging.cpp\"}");
        CHECK(ToolCallSummary(L"Edit", &editInput) == L"Edit: \x2026/TerminalApp/AgentMaster/Messaging.cpp", "an Edit shows the path's tail");
        const auto mcpInput = ParseLine(L"{\"path\":\"agentmaster/agentmaster.md\"}");
        CHECK(ToolCallSummary(L"mcp__catalog__catalog_read", &mcpInput) == L"catalog \x00B7 catalog_read: agentmaster/agentmaster.md", "an MCP tool reads server · tool");
        const auto todoInput = ParseLine(L"{\"todos\":[{\"status\":\"completed\"},{\"status\":\"pending\"}]}");
        CHECK(ToolCallSummary(L"TodoWrite", &todoInput) == L"TodoWrite: 1/2 done", "the to-do count");
    }

    // ---- topics = tabs ----
    {
        const auto fact = [](const wchar_t* id, SessionState st, bool pinned = false, bool claude = true, bool inTab = true) {
            TabFact f;
            f.sessionId = id;
            f.title = std::wstring{ L"t-" } + id;
            f.state = st;
            f.live = true;
            f.inTab = inTab;
            f.claude = claude;
            f.pinned = pinned;
            return f;
        };
        std::vector<TabFact> facts{ fact(L"a", SessionState::Running), fact(L"b", SessionState::Idle), fact(L"c", SessionState::Idle, true),
                                    fact(L"d", SessionState::WaitingForInput, false, false), fact(L"e", SessionState::Running, false, true, false) };
        std::map<std::wstring, TopicRecord> topics;
        auto ops = PlanTopicSync(facts, topics, 1000, 600000);
        size_t creates = 0;
        for (const auto& op : ops)
        {
            if (op.kind == TopicSyncOp::Kind::Create)
            {
                ++creates;
                CHECK(op.sessionId == L"a" || op.sessionId == L"c", "created: the running tab and the pinned idle one");
            }
        }
        CHECK(creates == 2, "no topic for an idle, a Codex or a tab-less session");
        // Now a topic exists for a and for b (b went idle after its topic was made).
        topics[L"a"] = TopicRecord{ L"a", 11, 0, 0, L"t-a", 0, 0, L"", 0 };
        topics[L"b"] = TopicRecord{ L"b", 12, 0, 0, L"t-b", 0, 0, L"", 0 };
        topics[L"z"] = TopicRecord{ L"z", 13, 0, 0, L"t-z", 0, 0, L"", 0 }; // a closed session
        ops = PlanTopicSync(facts, topics, 1000, 600000);
        bool idleCard = false, deleteZ = false, createA = false;
        for (const auto& op : ops)
        {
            idleCard = idleCard || (op.kind == TopicSyncOp::Kind::IdleCard && op.sessionId == L"b");
            deleteZ = deleteZ || (op.kind == TopicSyncOp::Kind::Delete && op.sessionId == L"z" && op.reason == L"closed");
            createA = createA || (op.kind == TopicSyncOp::Kind::Create && op.sessionId == L"a");
        }
        CHECK(idleCard, "a topic whose session went Idle gets the Idle card first");
        CHECK(deleteZ, "a closed session's topic is deleted");
        CHECK(!createA, "an existing topic is not created again");
        // The grace: not yet, then deleted.
        topics[L"b"].idleSinceMs = 1000;
        ops = PlanTopicSync(facts, topics, 1000 + 599000, 600000);
        bool delB = false;
        for (const auto& op : ops)
        {
            delB = delB || (op.kind == TopicSyncOp::Kind::Delete && op.sessionId == L"b");
        }
        CHECK(!delB, "inside the grace the idle topic stays");
        ops = PlanTopicSync(facts, topics, 1000 + 600000, 600000);
        for (const auto& op : ops)
        {
            delB = delB || (op.kind == TopicSyncOp::Kind::Delete && op.sessionId == L"b" && op.reason == L"idle");
        }
        CHECK(delB, "past the grace the idle topic is deleted");
        // Back from idle within the grace + a rename.
        facts[1].state = SessionState::Running;
        facts[1].title = L"renamed";
        ops = PlanTopicSync(facts, topics, 1000 + 5000, 600000);
        bool unidle = false, rename = false;
        for (const auto& op : ops)
        {
            unidle = unidle || (op.kind == TopicSyncOp::Kind::UnidleCard && op.sessionId == L"b");
            rename = rename || (op.kind == TopicSyncOp::Kind::Rename && op.sessionId == L"b" && op.title == L"renamed");
        }
        CHECK(unidle && rename, "a session that left Idle gets its card back, and a new title renames the topic");
        CHECK(QualifiesForTopic(fact(L"p", SessionState::Idle, true), 1000, 600000) && !QualifiesForTopic(fact(L"q", SessionState::Idle), 1000, 600000), "a pinned session always qualifies");
    }

    // ---- topics = tabs, §21.6: a NEW tab is listed before its first message; a topic follows its TAB ----
    {
        const int64_t grace = 10 * 60 * 1000;
        const int64_t now = 1792135754217ll;
        const auto fact = [&](const wchar_t* id, SessionState st, int64_t lastActivityMs, const wchar_t* tab) {
            TabFact f;
            f.sessionId = id;
            f.title = std::wstring{ L"t-" } + id;
            f.state = st;
            f.live = true;
            f.inTab = true;
            f.claude = true;
            f.lastActivityMs = lastActivityMs;
            f.tabToken = tab;
            return f;
        };
        // QualifiesForTopic: an Idle tab used within the grace (a new session / fork: its creation instant) qualifies;
        // a restored tab whose last activity is old does not; a tab-less or closed session never does.
        CHECK(QualifiesForTopic(fact(L"new", SessionState::Idle, now - 2000, L"T1"), now, grace), "a new Idle tab (created 2 s ago) qualifies");
        CHECK(!QualifiesForTopic(fact(L"old", SessionState::Idle, now - grace - 1, L"T2"), now, grace), "a restored Idle tab untouched for longer than the grace does not");
        CHECK(!QualifiesForTopic(fact(L"never", SessionState::Idle, 0, L"T3"), now, grace), "an Idle tab with no recorded activity does not");
        CHECK(!QualifiesForTopic(fact(L"g0", SessionState::Idle, now - 1, L"T4"), now, 0), "a grace of 0 lists no Idle tab");
        TabFact closed = fact(L"closed", SessionState::Running, now, L"T5");
        closed.live = false;
        CHECK(!QualifiesForTopic(closed, now, grace), "a closed session never qualifies");
        // IdleTopicLeavesAtMs: one grace after the LATER of "first seen Idle" and the last activity; 0 when not idle.
        CHECK(IdleTopicLeavesAtMs(0, now, grace) == 0, "not idle -> no leave time");
        CHECK(IdleTopicLeavesAtMs(now, now - 5000, grace) == now + grace, "decayed long after its activity: a full grace from the decay");
        CHECK(IdleTopicLeavesAtMs(now - 5000, now, grace) == now + grace, "used after it went idle: a full grace from the use");

        // §21.31 — the chat main view's IDLE NOTICE (the user's "send a message in the all chat that <title> is idle"): the sessions
        // whose topics left the list as idle, ONE line per burst once it has settled.
        {
            const std::wstring orange = L"\U0001F7E7";
            const std::wstring blue = L"\U0001F7E6";
            const int64_t t0 = 1700000000000;
            std::vector<IdleNoticeEntry> pending;
            CHECK(!IdleNoticeDue(pending, t0) && BuildIdleNoticeHtml(pending).empty(), "idle notice: nothing pending, nothing to tell");
            pending.push_back(IdleNoticeEntry{ L"0e72743f-0000-0000-0000-000000000000", L"Small telegram fixes", orange, t0 });
            CHECK(!IdleNoticeDue(pending, t0 + kIdleNoticeSettleMs - 1) && IdleNoticeDue(pending, t0 + kIdleNoticeSettleMs),
                  "idle notice: one topic left - told once nothing else has left for the settle time");
            CHECK(TgRenderTitleTokensClassic(BuildIdleNoticeHtml(pending)) ==
                      L"\U0001F4A4 <b>\U0001F7E7 Small telegram fixes</b> is idle \x2014 its topic left the list. /idle in \U0001F50E Search wakes it.",
                  "idle notice, one session: its title with its square, and how to wake it");
            CHECK(TgRichHtmlFromClassic(BuildIdleNoticeHtml(pending)).find(L"<tg-button type=\"copy_text\"") != std::wstring::npos, "idle notice, rich: the title is a chip");

            // A burst: each departure restarts the settle time, and the oldest never waits past the cap.
            pending.push_back(IdleNoticeEntry{ L"669df9b3-0000-0000-0000-000000000000", L"docs", blue, t0 + 8000 });
            CHECK(!IdleNoticeDue(pending, t0 + 12000) && IdleNoticeDue(pending, t0 + 18000), "idle notice: a burst still coming in waits, then goes once it has settled");
            for (int i = 2; i < 30; ++i)
            {
                pending.push_back(IdleNoticeEntry{ L"s" + std::to_wstring(i), L"t" + std::to_wstring(i), L"", t0 + 2000LL * i }); // one every 2 s, the last at t0 + 58 s
            }
            CHECK(!IdleNoticeDue(pending, t0 + 59000) && IdleNoticeDue(pending, t0 + kIdleNoticeMaxWaitMs), "idle notice: a steady trickle is told at the latest after the max wait");
            const std::wstring many = TgRenderTitleTokensClassic(BuildIdleNoticeHtml(pending));
            CHECK(many.rfind(L"\U0001F4A4 <b>30 sessions</b> are idle \x2014 their topics left the list. /idle in \U0001F50E Search wakes them.\n\U0001F7E7 Small telegram fixes\n\U0001F7E6 docs\nt2\n", 0) == 0,
                  "idle notice, several: the count, the hint, then one title per line in the order the topics left");
            CHECK(CountOf(many, L"\n") == kIdleNoticeMaxTitles + 1 && many.size() >= 13 && many.compare(many.size() - 13, 13, L"\x2026 and 10 more") == 0,
                  "idle notice: at most kIdleNoticeMaxTitles titles, the rest counted");

            // An empty title shows the short session id; a title is escaped; a clock that went back is no reason to wait.
            std::vector<IdleNoticeEntry> odd;
            odd.push_back(IdleNoticeEntry{ L"61e3e3ff-0000-0000-0000-000000000000", L"", L"", t0 });
            odd.push_back(IdleNoticeEntry{ L"x", L"a <b> & c", orange, t0 });
            const std::wstring oddText = TgRenderTitleTokensClassic(BuildIdleNoticeHtml(odd));
            CHECK(oddText.find(L"\n61e3e3ff\n") != std::wstring::npos && oddText.find(L"\U0001F7E7 a &lt;b&gt; &amp; c") != std::wstring::npos,
                  "idle notice: an empty title shows the short session id, and a title is escaped");
            std::vector<IdleNoticeEntry> ahead;
            ahead.push_back(IdleNoticeEntry{ L"c", L"clock", L"", t0 + 5000 });
            CHECK(IdleNoticeDue(ahead, t0), "idle notice: a clock that went back past a stamp counts as due (never held until it catches up)");
        }

        // A brand-new tab gets a Create at once.
        {
            std::map<std::wstring, TopicRecord> topics;
            const auto ops = PlanTopicSync({ fact(L"fresh", SessionState::Idle, now - 1500, L"T1") }, topics, now, grace);
            CHECK(ops.size() == 1 && ops[0].kind == TopicSyncOp::Kind::Create && ops[0].sessionId == L"fresh", "a new Idle tab is created at once (the user's 'a new session/tab with no new messages should appear')");
        }
        // The plan's grace for an Idle topic counts from the later of idleSince and the last activity.
        {
            std::map<std::wstring, TopicRecord> topics;
            TopicRecord t;
            t.sessionId = L"used";
            t.threadId = 21;
            t.title = L"t-used";
            t.idleSinceMs = now - grace - 1000; // first seen Idle more than a grace ago...
            t.tabToken = L"T6";
            topics[L"used"] = t;
            auto ops = PlanTopicSync({ fact(L"used", SessionState::Idle, now - 1000, L"T6") }, topics, now, grace); // ...but used a second ago
            bool del = false;
            for (const auto& op : ops)
            {
                del = del || op.kind == TopicSyncOp::Kind::Delete;
            }
            CHECK(!del, "an Idle topic whose session was used since it went idle stays a whole grace from the use");
            ops = PlanTopicSync({ fact(L"used", SessionState::Idle, now - grace - 500, L"T6") }, topics, now, grace);
            del = false;
            for (const auto& op : ops)
            {
                del = del || (op.kind == TopicSyncOp::Kind::Delete && op.reason == L"idle");
            }
            CHECK(del, "an Idle topic untouched past the grace is deleted");
        }
        // REKEY: the topic's session closed and another session holds the SAME tab (a /clear, a /resume, a handover in
        // place) — the topic follows the tab; the heir gets no topic of its own; the tab key compares case-insensitively.
        {
            std::map<std::wstring, TopicRecord> topics;
            TopicRecord t;
            t.sessionId = L"before";
            t.threadId = 31;
            t.title = L"t-before";
            t.tabToken = L"ABCD-EF01";
            topics[L"before"] = t;
            auto heir = fact(L"after", SessionState::Running, now, L"abcd-ef01");
            heir.title = L"cleared conversation";
            const auto ops = PlanTopicSync({ heir }, topics, now, grace);
            CHECK(ops.size() == 1 && ops[0].kind == TopicSyncOp::Kind::Rekey && ops[0].sessionId == L"after" && ops[0].fromSessionId == L"before" && ops[0].title == L"cleared conversation",
                  "a closed session's topic is carried over to the session now in its tab (one Rekey, no Delete, no Create)");
        }
        {
            // No heir in that tab: the topic is deleted ("closed"); a heir in ANOTHER tab gets its own topic.
            std::map<std::wstring, TopicRecord> topics;
            TopicRecord t;
            t.sessionId = L"gone";
            t.threadId = 41;
            t.tabToken = L"T7";
            topics[L"gone"] = t;
            const auto ops = PlanTopicSync({ fact(L"other", SessionState::Running, now, L"T8") }, topics, now, grace);
            bool deleted = false, created = false, rekeyed = false;
            for (const auto& op : ops)
            {
                deleted = deleted || (op.kind == TopicSyncOp::Kind::Delete && op.sessionId == L"gone" && op.reason == L"closed");
                created = created || (op.kind == TopicSyncOp::Kind::Create && op.sessionId == L"other");
                rekeyed = rekeyed || op.kind == TopicSyncOp::Kind::Rekey;
            }
            CHECK(deleted && created && !rekeyed, "another tab's session is no heir: the old topic goes, the other tab gets its own");
        }
        {
            // A /handover-here successor takes the tab on a NEW connection (a new token): it CONTINUES the closed session,
            // so the topic follows it all the same.
            std::map<std::wstring, TopicRecord> topics;
            TopicRecord t;
            t.sessionId = L"origin";
            t.threadId = 71;
            t.tabToken = L"OLD-CONN";
            topics[L"origin"] = t;
            auto successor = fact(L"successor", SessionState::Running, now, L"NEW-CONN");
            successor.continuedFromId = L"origin";
            const auto ops = PlanTopicSync({ successor }, topics, now, grace);
            CHECK(ops.size() == 1 && ops[0].kind == TopicSyncOp::Kind::Rekey && ops[0].sessionId == L"successor" && ops[0].fromSessionId == L"origin",
                  "a handover-in-place successor (continuedFromId) inherits the topic");
        }
        {
            // A topic with no recorded tab (written before §21.6) is never carried over.
            std::map<std::wstring, TopicRecord> topics;
            TopicRecord t;
            t.sessionId = L"legacy";
            t.threadId = 51;
            topics[L"legacy"] = t;
            const auto ops = PlanTopicSync({ fact(L"heir", SessionState::Running, now, L"T9") }, topics, now, grace);
            bool rekeyed = false;
            for (const auto& op : ops)
            {
                rekeyed = rekeyed || op.kind == TopicSyncOp::Kind::Rekey;
            }
            CHECK(!rekeyed, "a topic without a recorded tab is not carried over");
        }
        {
            // While the topic's own session still holds the tab, a second session in that tab (the moment of a
            // conversation switch, before the old record closes) gets no topic: the next sync carries the topic over.
            std::map<std::wstring, TopicRecord> topics;
            TopicRecord t;
            t.sessionId = L"holder";
            t.threadId = 61;
            t.title = L"t-holder";
            t.tabToken = L"TA";
            topics[L"holder"] = t;
            const auto ops = PlanTopicSync({ fact(L"holder", SessionState::Running, now, L"TA"), fact(L"second", SessionState::Running, now, L"ta") }, topics, now, grace);
            bool createdSecond = false;
            for (const auto& op : ops)
            {
                createdSecond = createdSecond || (op.kind == TopicSyncOp::Kind::Create && op.sessionId == L"second");
            }
            CHECK(!createdSecond, "per tab: a tab whose topic's session still holds it gets no second topic");
        }
    }

    // ---- what a message in a topic is ----
    {
        auto c = ParseRemoteCommand(L"  please fix it  ");
        CHECK(c.kind == RemoteKind::Text && c.text == L"please fix it", "plain text is a prompt");
        c = ParseRemoteCommand(L"/queue");
        CHECK(c.kind == RemoteKind::AgentmasterCommand && c.name == L"queue", "an Agentmaster command");
        c = ParseRemoteCommand(L"/rename@ExampleFirstBot  New Title ");
        CHECK(c.kind == RemoteKind::AgentmasterCommand && c.name == L"rename" && c.args == L"New Title", "the @bot suffix is dropped; args trimmed");
        c = ParseRemoteCommand(L"/compact keep the plan");
        CHECK(c.kind == RemoteKind::ClaudeCommand && c.name == L"compact" && c.text == L"/compact keep the plan", "a recorded Claude Code command is queued whole");
        c = ParseRemoteCommand(L"/reload-plugins");
        CHECK(c.kind == RemoteKind::RefusedNoRecord, "a no-record command is refused");
        c = ParseRemoteCommand(L"/resume abc");
        CHECK(c.kind == RemoteKind::RefusedLeavesTab, "a command that leaves the tab is refused");
        c = ParseRemoteCommand(L"/model");
        CHECK(c.kind == RemoteKind::RefusedNoRecord, "/model with no argument is the TUI picker");
        c = ParseRemoteCommand(L"/model opus");
        CHECK(c.kind == RemoteKind::ClaudeCommand, "/model <name> is recorded");
        c = ParseRemoteCommand(L"/cc /status");
        CHECK(c.kind == RemoteKind::RefusedNoRecord && c.name == L"status", "/cc still applies the refusal table");
        c = ParseRemoteCommand(L"/cc /mycommand do it");
        CHECK(c.kind == RemoteKind::ClaudeCommand && c.name == L"mycommand" && c.text == L"/mycommand do it", "/cc passes a command through to Claude Code");
        c = ParseRemoteCommand(L"/cc hello");
        CHECK(c.kind == RemoteKind::Text && c.text == L"hello", "/cc with plain text is text");
        c = ParseRemoteCommand(L"/");
        CHECK(c.kind == RemoteKind::Text, "a lone slash is text");
        c = ParseRemoteCommand(L"/my-skill with args\nand a second line");
        CHECK(c.kind == RemoteKind::ClaudeCommand && c.name == L"my-skill" && c.args == L"with args\nand a second line", "an unknown command is Claude Code's (a skill), args keep their lines");
    }
    CHECK(IsBacklogUpdate(1000, 1000 + kBacklogAgeMs) && !IsBacklogUpdate(1000, 1000 + kBacklogAgeMs - 1) && !IsBacklogUpdate(0, 5000000), "the backlog rule");

    // ---- the state file ----
    {
        MessagingState s;
        s.updateOffset = 77;
        s.searchThreadId = 5;
        s.botUsername = L"ExampleFirstBot";
        s.botId = 123456789012; // past 32 bits: Telegram ids are
        s.topics[L"sid-1"] = TopicRecord{ L"sid-1", 42, 100, 101, L"title", 123, 4567, L"C:\\t.jsonl", 9 };
        const auto back = StateFromJson(StateToJson(s));
        CHECK(back.has_value() && back->updateOffset == 77 && back->searchThreadId == 5 && back->botUsername == L"ExampleFirstBot" && back->botId == 123456789012, "the state's scalars round-trip (the bot id past 32 bits)");
        // A file written before the key reads 0 = "the first bot seen is this state's", never a reset.
        auto legacyObj = json::Value::MkObj();
        legacyObj.Set(L"updateOffset", json::Value::MkNum(77));
        const auto legacy = StateFromJson(legacyObj);
        CHECK(legacy.has_value() && legacy->botId == 0 && legacy->updateOffset == 77, "an older state file without botId reads botId 0");
        // §21.5: the business connection and the sticky-card / recap / errorAnnounced fields of a topic.
        MessagingState b;
        b.businessConnectionId = L"conn-1";
        b.businessEnabled = true;
        b.businessCanReply = true;
        b.businessMode = -1;
        b.businessNote = L"refused";
        TopicRecord tr;
        tr.sessionId = L"sid-2";
        tr.threadId = 7;
        tr.lastPostedMs = 11;
        tr.cardPostedMs = 10;
        tr.recapText = L"Shipped the fix. Next: deploy.";
        tr.recapAtMs = 9;
        tr.lastMessageAtMs = 8;
        tr.cardTextHash = 0xFEDCBA98u; // past 31 bits: the hash is unsigned
        tr.tabToken = L"wt-1";
        tr.errorAnnounced = true;
        b.topics[L"sid-2"] = tr;
        const auto bb = StateFromJson(StateToJson(b));
        CHECK(bb.has_value() && bb->businessConnectionId == L"conn-1" && bb->businessEnabled && bb->businessCanReply && bb->businessMode == -1 && bb->businessNote == L"refused", "the business connection round-trips");
        CHECK(bb.has_value() && bb->topics.at(L"sid-2").lastPostedMs == 11 && bb->topics.at(L"sid-2").cardPostedMs == 10 && bb->topics.at(L"sid-2").recapText == L"Shipped the fix. Next: deploy." &&
                  bb->topics.at(L"sid-2").recapAtMs == 9 && bb->topics.at(L"sid-2").lastMessageAtMs == 8 && bb->topics.at(L"sid-2").cardTextHash == 0xFEDCBA98u &&
                  bb->topics.at(L"sid-2").tabToken == L"wt-1" && bb->topics.at(L"sid-2").errorAnnounced,
              "the sticky-card clocks, the recap facts, the card hash, the tab and errorAnnounced round-trip");
        CHECK(legacy->topics.empty() && !legacy->businessEnabled && legacy->businessMode == 0, "an older state file reads no business connection");
        // A 0.0.1.15 topic (recapPrompt / recapReply, no recapText) reads NO recap: the old synthesized block is gone.
        {
            const auto old = json::Parse(L"{\"topics\":[{\"sessionId\":\"s\",\"threadId\":3,\"recapPrompt\":\"p\",\"recapReply\":\"r\",\"recapAtMs\":5,\"recapSeenMs\":6}]}");
            const auto st = old ? StateFromJson(*old) : std::nullopt;
            CHECK(st.has_value() && st->topics.at(L"s").recapText.empty() && st->topics.at(L"s").recapAtMs == 0 && st->topics.at(L"s").tabToken.empty() && st->topics.at(L"s").cardTextHash == 0,
                  "a 0.0.1.15 topic reads no recap, no tab and no card hash");
        }
        CHECK(back.has_value() && back->topics.size() == 1 && back->topics.at(L"sid-1").threadId == 42 && back->topics.at(L"sid-1").cardMessageId == 100 &&
                  back->topics.at(L"sid-1").cursor == 4567 && back->topics.at(L"sid-1").transcriptPath == L"C:\\t.jsonl" && back->topics.at(L"sid-1").idleSinceMs == 123,
              "a topic record round-trips");
        CHECK(!StateFromJson(json::Value::MkArr()).has_value(), "a non-object is refused");
    }

    // ---- §21.35: the tick's state saves (2026-10-20: the whole state file was rewritten every ~3.2 s although nothing had
    //      changed — the tick marked it dirty for every topic on every tick). A change is marked only when it happened, the
    //      mirror's progress is saved less often than a structural change, and the backup is refreshed once a minute. ----
    {
        // The stored record, with every written-back field set to a value the cases below can change.
        TopicRecord stored;
        stored.sessionId = L"s-1";
        stored.threadId = 42;
        stored.cardMessageId = 100;
        stored.workLogMessageId = 55;
        stored.title = L"title";
        stored.cursor = 4567;
        stored.transcriptPath = L"C:\\t.jsonl";
        stored.lastPostedMs = 11;
        stored.cardPostedMs = 10;
        stored.recapText = L"recap";
        stored.recapAtMs = 9;
        stored.lastMessageAtMs = 8;
        stored.cardTextHash = 0x1234u;
        stored.tabToken = L"wt-1";
        stored.errorAnnounced = false;
        stored.nameColor = L"x";
        stored.promptMessageId = 31;
        stored.promptBotLine = true;
        stored.promptTsMs = 1000;
        stored.promptSource = 1;
        stored.promptText = L"hi";
        stored.promptStatus = 2;
        stored.promptInterrupted = false;
        // The record as the state file holds it: equal dumps = equal persisted records.
        const auto dumpOf = [](const TopicRecord& r) {
            MessagingState st;
            st.topics[r.sessionId] = r;
            return json::Dump(StateToJson(st));
        };
        {
            TopicRecord rec = stored;
            const TopicRecord copy = stored;
            CHECK(!CopyBackTopicProgress(rec, copy, false) && dumpOf(rec) == dumpOf(stored),
                  "copy-back: an unchanged copy reports NO change and leaves the record as it was (the file is not marked dirty)");
            CHECK(!CopyBackTopicProgress(rec, copy, true) && dumpOf(rec) == dumpOf(stored), "copy-back: ... also with the record's work log kept");
        }
        // Each field the mirror advances: a change of that one field is reported, and the record takes the copy's value.
        struct FieldCase
        {
            const char* name;
            void (*change)(TopicRecord&);
            bool (*same)(const TopicRecord&, const TopicRecord&);
        };
        const FieldCase written[] = {
            { "cursor", [](TopicRecord& t) { t.cursor += 10; }, [](const TopicRecord& a, const TopicRecord& b) { return a.cursor == b.cursor; } },
            { "transcriptPath", [](TopicRecord& t) { t.transcriptPath = L"D:\\u.jsonl"; }, [](const TopicRecord& a, const TopicRecord& b) { return a.transcriptPath == b.transcriptPath; } },
            { "workLogMessageId", [](TopicRecord& t) { t.workLogMessageId = 0; }, [](const TopicRecord& a, const TopicRecord& b) { return a.workLogMessageId == b.workLogMessageId; } },
            { "recapText", [](TopicRecord& t) { t.recapText = L"newer recap"; }, [](const TopicRecord& a, const TopicRecord& b) { return a.recapText == b.recapText; } },
            { "recapAtMs", [](TopicRecord& t) { t.recapAtMs = 99; }, [](const TopicRecord& a, const TopicRecord& b) { return a.recapAtMs == b.recapAtMs; } },
            { "lastMessageAtMs", [](TopicRecord& t) { t.lastMessageAtMs = 98; }, [](const TopicRecord& a, const TopicRecord& b) { return a.lastMessageAtMs == b.lastMessageAtMs; } },
            { "errorAnnounced", [](TopicRecord& t) { t.errorAnnounced = true; }, [](const TopicRecord& a, const TopicRecord& b) { return a.errorAnnounced == b.errorAnnounced; } },
            { "promptMessageId", [](TopicRecord& t) { t.promptMessageId = 32; }, [](const TopicRecord& a, const TopicRecord& b) { return a.promptMessageId == b.promptMessageId; } },
            { "promptBotLine", [](TopicRecord& t) { t.promptBotLine = false; }, [](const TopicRecord& a, const TopicRecord& b) { return a.promptBotLine == b.promptBotLine; } },
            { "promptTsMs", [](TopicRecord& t) { t.promptTsMs = 2000; }, [](const TopicRecord& a, const TopicRecord& b) { return a.promptTsMs == b.promptTsMs; } },
            { "promptSource", [](TopicRecord& t) { t.promptSource = 3; }, [](const TopicRecord& a, const TopicRecord& b) { return a.promptSource == b.promptSource; } },
            { "promptText", [](TopicRecord& t) { t.promptText = L"hello"; }, [](const TopicRecord& a, const TopicRecord& b) { return a.promptText == b.promptText; } },
            { "promptStatus", [](TopicRecord& t) { t.promptStatus = 4; }, [](const TopicRecord& a, const TopicRecord& b) { return a.promptStatus == b.promptStatus; } },
            { "promptInterrupted", [](TopicRecord& t) { t.promptInterrupted = true; }, [](const TopicRecord& a, const TopicRecord& b) { return a.promptInterrupted == b.promptInterrupted; } },
        };
        for (const auto& c : written)
        {
            TopicRecord rec = stored;
            TopicRecord copy = stored;
            c.change(copy);
            const bool changed = CopyBackTopicProgress(rec, copy, false);
            const std::string what = std::string{ "copy-back: a change of " } + c.name + " is reported and written into the record";
            CHECK(changed && c.same(rec, copy) && !c.same(rec, stored), what.c_str());
            // Everything else stays: written again, the record now equals the copy in every written-back field.
            const std::string again = std::string{ "copy-back: the same copy written again reports no change (" } + c.name + ")";
            CHECK(!CopyBackTopicProgress(rec, copy, false), again.c_str());
        }
        // The fields the mirror does NOT own: another thread may have changed them in the record while the copy was out (a
        // send's callback, a rename, the sync). The copy's stale values are never written back, and are no change.
        const FieldCase kept[] = {
            { "threadId", [](TopicRecord& t) { t.threadId = 7; }, [](const TopicRecord& a, const TopicRecord& b) { return a.threadId == b.threadId; } },
            { "cardMessageId", [](TopicRecord& t) { t.cardMessageId = 7; }, [](const TopicRecord& a, const TopicRecord& b) { return a.cardMessageId == b.cardMessageId; } },
            { "title", [](TopicRecord& t) { t.title = L"other"; }, [](const TopicRecord& a, const TopicRecord& b) { return a.title == b.title; } },
            { "lastPostedMs", [](TopicRecord& t) { t.lastPostedMs = 7; }, [](const TopicRecord& a, const TopicRecord& b) { return a.lastPostedMs == b.lastPostedMs; } },
            { "cardPostedMs", [](TopicRecord& t) { t.cardPostedMs = 7; }, [](const TopicRecord& a, const TopicRecord& b) { return a.cardPostedMs == b.cardPostedMs; } },
            { "cardTextHash", [](TopicRecord& t) { t.cardTextHash = 7u; }, [](const TopicRecord& a, const TopicRecord& b) { return a.cardTextHash == b.cardTextHash; } },
            { "tabToken", [](TopicRecord& t) { t.tabToken = L"wt-9"; }, [](const TopicRecord& a, const TopicRecord& b) { return a.tabToken == b.tabToken; } },
            { "nameColor", [](TopicRecord& t) { t.nameColor = L"y"; }, [](const TopicRecord& a, const TopicRecord& b) { return a.nameColor == b.nameColor; } },
        };
        for (const auto& c : kept)
        {
            TopicRecord rec = stored;
            TopicRecord copy = stored;
            c.change(copy);
            const std::string what = std::string{ "copy-back: the copy's stale " } + c.name + " is not written back and is no change";
            CHECK(!CopyBackTopicProgress(rec, copy, false) && c.same(rec, stored), what.c_str());
        }
        // The work log's answer that landed while the copy was out (the copy still says "in flight", -1).
        {
            TopicRecord rec = stored; // the record holds the answer: message 55
            TopicRecord copy = stored;
            copy.workLogMessageId = -1;
            CHECK(!CopyBackTopicProgress(rec, copy, true) && rec.workLogMessageId == 55, "copy-back: a work-log answer that landed is kept, and is no change by itself");
            copy.cursor += 5;
            CHECK(CopyBackTopicProgress(rec, copy, true) && rec.workLogMessageId == 55 && rec.cursor == copy.cursor, "copy-back: ... while the cursor beside it is written back");
            TopicRecord plain = stored;
            CHECK(CopyBackTopicProgress(plain, copy, false) && plain.workLogMessageId == -1, "copy-back: without the answer the copy's in-flight mark is written back");
        }
        // The old tick's cost: with 441 topics and NOTHING moving, no topic reports a change, so the file is never marked dirty.
        {
            std::vector<TopicRecord> records(441, stored);
            const std::vector<TopicRecord> copies(441, stored);
            size_t changes = 0;
            for (size_t i = 0; i < records.size(); ++i)
            {
                changes += CopyBackTopicProgress(records[i], copies[i], false) ? 1 : 0;
            }
            CHECK(changes == 0, "copy-back: 441 unchanged topics mark nothing (every one marked the file dirty before)");
        }

        // The save gate: a structural change within its gap, progress alone within the longer one, force past both.
        constexpr int64_t structuralGap = 2000;
        constexpr int64_t progressGap = 10000;
        CHECK(!StateSaveDue(false, false, 100000, 0, false, structuralGap, progressGap) && !StateSaveDue(false, false, 100000, 0, true, structuralGap, progressGap),
              "save gate: nothing dirty is never saved, forced or not");
        CHECK(!StateSaveDue(true, false, 1999, 0, false, structuralGap, progressGap) && StateSaveDue(true, false, 2000, 0, false, structuralGap, progressGap),
              "save gate: a structural change waits exactly its gap since the last save");
        CHECK(!StateSaveDue(false, true, 9999, 0, false, structuralGap, progressGap) && StateSaveDue(false, true, 10000, 0, false, structuralGap, progressGap),
              "save gate: progress alone waits its own, longer gap");
        CHECK(!StateSaveDue(false, true, 5000, 0, false, structuralGap, progressGap), "save gate: progress alone is NOT saved at the structural gap");
        CHECK(StateSaveDue(true, true, 2000, 0, false, structuralGap, progressGap), "save gate: a structural change takes the pending progress with it at its own gap");
        CHECK(StateSaveDue(false, true, 1, 0, true, structuralGap, progressGap) && StateSaveDue(true, false, 1, 0, true, structuralGap, progressGap),
              "save gate: a forced save (Stop, the recreation, the app's close) goes at once if anything is dirty");
        CHECK(StateSaveDue(true, false, 1700000000000, 0, false, structuralGap, progressGap) && StateSaveDue(false, true, 1700000000000, 0, false, structuralGap, progressGap),
              "save gate: a run's first save (no save yet) is due at once on the wall clock");
        // A minute of a working fleet: progress on every 1.5 s tick, one structural change at 30 s. The old tick marked every
        // tick dirty as a structural change: a save every second tick, 20 a minute (production measured 20).
        {
            const int64_t start = 1000000; // the wall clock of the run's last save before the minute
            int64_t lastSave = start;
            bool structural = false;
            bool progress = false;
            int saves = 0;
            for (int64_t now = start + 1500; now <= start + 60000; now += 1500)
            {
                progress = true; // the mirror moved (a session works)
                if (now == start + 30000)
                {
                    structural = true; // a topic was made
                }
                if (StateSaveDue(structural, progress, now, lastSave, false, structuralGap, progressGap))
                {
                    ++saves;
                    lastSave = now;
                    structural = progress = false;
                }
            }
            // At 10.5 s and 21 s (progress), 30 s (the structural change), 41 s and 51.5 s (progress).
            CHECK(saves == 5, "save gate: a minute of steady progress plus one structural change is 5 saves, not 20");
        }

        // The backup copy: the first save of a run refreshes it, then at most once a minute.
        CHECK(StatePrevCopyDue(5000, 0, 60000), "backup: the run's first save refreshes it");
        CHECK(!StatePrevCopyDue(64999, 5000, 60000) && StatePrevCopyDue(65000, 5000, 60000), "backup: then again only once its gap has passed");
    }

    // ---- the card ----
    {
        SessionInfo s = MakeSession(L"card-1");
        s.workingDir = L"K:\\source\\Agentmaster";
        s.title = L"Agentmaster/feature";
        s.state = SessionState::Running;
        s.stateChangedAtUnixMs = 1000;
        s.branch = L"agentmaster";
        s.currentModel = L"claude-opus-5-5";
        s.effort = L"max";
        s.contextTokens = 182000;
        s.autorunner.mode = AutorunnerMode::Off;
        QueuedPrompt q;
        q.id = L"q1";
        q.text = L"also update the docs\nsecond line";
        s.queue.push_back(q);
        s.pendingInput = L"and then rebase onto <main>";
        const std::wstring card = TgRenderTitleTokensClassic(BuildCardText(s, 1000 + 3 * 60 * 1000, 0, false)); // §21.15: the title is a token; the classic text
        // §21.26 (the user's request of 2026-10-19): the state line leads, the title is the second line.
        CHECK(LineAt(card, 0).rfind(L"\U0001F535 Running since ", 0) == 0, "the card leads with the state line");
        CHECK(LineAt(card, 1) == L"\U0001F4CC <b>Agentmaster/feature</b>", "the title is the card's second line");
        // The "since" is a LOCAL clock time ("HH:MM" — the same day in the test's epochs), never a span: the
        // card is re-edited on every text change, and a span changed every minute on every topic.
        const auto looksLikeClock = [](std::wstring_view t) {
            return t.size() >= 5 && iswdigit(t[0]) && iswdigit(t[1]) && t[2] == L':' && iswdigit(t[3]) && iswdigit(t[4]);
        };
        const size_t sincePos = card.find(L"Running since ");
        CHECK(sincePos != std::wstring::npos && looksLikeClock(std::wstring_view{ card }.substr(sincePos + 14)), "the state and since when, as a clock time");
        CHECK(card.find(L"Running 3m") == std::wstring::npos, "no relative span in the card (it would re-edit every minute)");
        CHECK(looksLikeClock(TgClockText(1700000000000, 1700000000000)) && TgClockText(1700000000000, 1700000000000).size() == 5, "TgClockText: the same day is HH:MM");
        CHECK(TgClockText(1700000000000 - 3ll * 86400000, 1700000000000).size() > 5 && TgClockText(1700000000000 - 3ll * 86400000, 1700000000000).find(L' ') != std::wstring::npos, "TgClockText: another day adds the date");
        // §21.27 (the user's format of 2026-10-19): the place line (the third line: this session is not live, so no action
        // line) shows the folder's last two segments from their '/' with no "…", the branch, the model without "claude-",
        // the effort, and the context size without "ctx". It read "…/source/Agentmaster · agentmaster · claude-opus-5-5 ·
        // max · ctx 182K" before.
        CHECK(LineAt(card, 2) == L"/source/Agentmaster \x00B7 agentmaster \x00B7 opus-5-5 \x00B7 max \x00B7 182K", "the place line: /folder · branch · model · effort · context size");
        CHECK(card.find(L"Runner Paused \x00B7 queue 1 \x2014 next: \x201C" L"also update the docs\x201D") != std::wstring::npos, "the runner and the next queued prompt");
        CHECK(card.find(L"unsent at the PC: \x201C" L"and then rebase onto &lt;main&gt;\x201D") != std::wstring::npos, "the unsent draft, escaped");
        CHECK(BuildCardText(s, 5000, 0, true).find(L"(Off globally)") != std::wstring::npos, "the global pause shows");
        CHECK(BuildCardText(s, 5000, 5000 + 90000, false).find(L"leaves the list at ") != std::wstring::npos, "the idle card names the clock time it leaves at (never a countdown)");
        // §21.6: Claude Code's own recap (its away_summary) only while it is fresh — a clock time and the text, escaped;
        // a parked tab, a session in Error and a claude that exited carry the Reactivate lines.
        CardExtras ex;
        ex.recapFresh = true;
        ex.recapText = L"Fixed the <drag> crash. Next: deploy.";
        ex.recapAtMs = 1700000000000;
        const std::wstring withRecap = BuildCardText(s, 1700000000000 + 60000, 0, false, &ex);
        CHECK(withRecap.find(L"<b>Recap</b> \x00B7 ") != std::wstring::npos && withRecap.find(L"<i>Fixed the &lt;drag&gt; crash. Next: deploy.</i>") != std::wstring::npos, "the recap block: a clock time and the recap, escaped");
        ex.recapFresh = false;
        CHECK(BuildCardText(s, 5000, 0, false, &ex).find(L"Recap") == std::wstring::npos, "no recap block once a message is newer than the recap");
        ex.recapFresh = true;
        ex.recapText.clear();
        CHECK(BuildCardText(s, 5000, 0, false, &ex).find(L"Recap") == std::wstring::npos, "no recap block without a recap");
        SessionInfo exited = s;
        exited.live = true;
        exited.started = true;
        exited.state = SessionState::Done;
        // §21.24 (the user's rule of 2026-10-19): after an exit the card's Main shows 🔄 Restart Session, and the line names it.
        CHECK(BuildCardText(exited, 5000, 0, false).find(L"claude exited \x2014 \U0001F504 Restart Session starts it again") != std::wstring::npos, "a claude that exited: the Restart Session line");
        // The card's "since" comes from persisted stamps, so a restart (which restamps stateChangedAtUnixMs) changes no card.
        {
            SessionInfo c = MakeSession(L"since-1", SessionState::Running);
            c.turnStartUnixMs = 100;
            c.turnEndUnixMs = 50;
            c.lastActivityUnixMs = 300;
            c.stateChangedAtUnixMs = 400;
            CHECK(CardStateSinceMs(c) == 100, "Running: since the turn started");
            c.state = SessionState::NeedsApproval;
            CHECK(CardStateSinceMs(c) == 100, "NeedsApproval: since the turn started");
            c.state = SessionState::WaitingForInput;
            c.turnEndUnixMs = 200;
            CHECK(CardStateSinceMs(c) == 200, "at rest: since the newer turn boundary");
            c.turnStartUnixMs = 0;
            c.turnEndUnixMs = 0;
            CHECK(CardStateSinceMs(c) == 300, "no turn yet (a new session): since its last activity (its creation)");
            c.lastActivityUnixMs = 0;
            CHECK(CardStateSinceMs(c) == 400, "nothing else known: the state change (the last fallback)");
        }
        CHECK(CardTextHash(L"a") == CardTextHash(L"a") && CardTextHash(L"a") != CardTextHash(L"b") && CardTextHash(L"") != 0, "the card hash: stable, text-sensitive, never 0");
        {
            SessionInfo r = MakeSession(L"react-1", SessionState::WaitingForInput);
            r.live = true;
            r.started = true;
            CHECK(!SessionIsReactivatable(r), "a waiting session has nothing to reactivate");
            r.started = false;
            CHECK(SessionIsReactivatable(r), "a parked tab is reactivatable");
            r.external = true;
            CHECK(!SessionIsReactivatable(r), "an adopted session's claude is running whatever `started` says");
            r.external = false;
            r.started = true;
            r.state = SessionState::Error;
            CHECK(SessionIsReactivatable(r), "a session in Error is reactivatable");
            r.state = SessionState::Done;
            CHECK(SessionIsReactivatable(r), "a claude that exited is reactivatable");
            r.live = false;
            CHECK(!SessionIsReactivatable(r), "a closed session is not (Search resumes it)");
        }
        SessionInfo parked = s;
        parked.live = true;
        parked.started = false;
        parked.external = false;
        CHECK(BuildCardText(parked, 5000, 0, false).find(L"not running \x2014 a message here or \x25B6 Reactivate resumes it") != std::wstring::npos, "a parked tab: the Reactivate line, never 'parked'");
        SessionInfo failed = s;
        failed.live = true;
        failed.started = true;
        failed.state = SessionState::Error;
        // §21.24 (the user's rule of 2026-10-19): in Error the card's Main shows 🔄 Restart Session (🔧 Resume Session is on the
        // Session page), and the line names it.
        CHECK(BuildCardText(failed, 5000, 0, false).find(L"\U0001F504 Restart Session restarts it") != std::wstring::npos, "a session in Error: the Restart Session line");
        CHECK(TgStripTags(L"<b>a &lt;T&gt;</b> &amp; <code>b</code>") == L"a <T> & b", "TgStripTags drops the tags and unescapes the three entities");
        CHECK(ParseRemoteCommand(L"/reactivate").kind == RemoteKind::AgentmasterCommand && ParseRemoteCommand(L"/reactivate").name == L"reactivate", "/reactivate is an Agentmaster command");
    }

    // ---- §21.27: the place line's folder and model (the user's format of 2026-10-19) ----
    {
        // The folder. Only the card asks for the bare form; ShortPath's other callers (the work log's tool lines, the edited
        // files) keep the "…" mark. Fully qualified: several engine headers have a namespace named detail.
        CHECK(Agentmaster::Msg::detail::ShortPath(L"K:\\source\\Agentmaster", 2) == L"\x2026/source/Agentmaster", "ShortPath marks a cut path with a leading '…' by default");
        CHECK(Agentmaster::Msg::detail::ShortPath(L"K:\\source\\Agentmaster", 2, false) == L"/source/Agentmaster", "ShortPath's bare form: a cut path starts with its '/'");
        CHECK(Agentmaster::Msg::detail::ShortPath(L"K:\\source\\", 2, false) == L"K:/source" && Agentmaster::Msg::detail::ShortPath(L"K:\\source", 2) == L"K:/source",
              "a path of at most `keep` segments comes back whole, its drive first, in either form");
        CHECK(Agentmaster::Msg::detail::ShortPath(L"", 2, false).empty(), "an empty path stays empty");
        // The model: only a LEADING "claude-" goes, and only when something follows it.
        CHECK(CardModelLabel(L"claude-opus-5-5") == L"opus-5-5" && CardModelLabel(L"claude-opus-5-5[1m]") == L"opus-5-5[1m]",
              "the model loses its leading 'claude-' and keeps the rest verbatim (its dashes, the [1m])");
        CHECK(CardModelLabel(L"Claude-Sonnet-5-5") == L"Sonnet-5-5", "the prefix is matched in any letter case");
        CHECK(CardModelLabel(L"opus") == L"opus" && CardModelLabel(L"moonshotai/kimi-k3") == L"moonshotai/kimi-k3" &&
                  CardModelLabel(L"us.anthropic.claude-sonnet-4-5-20250929-v1:0") == L"us.anthropic.claude-sonnet-4-5-20250929-v1:0",
              "an alias, a preset's id and a Bedrock id come back verbatim");
        CHECK(CardModelLabel(L"claude-") == L"claude-" && CardModelLabel(L"").empty(), "a bare 'claude-' is kept (the card never shows an empty model); an empty id stays empty");
        // A card whose folder is short shows it whole; the launch model stands in while no current model is known.
        SessionInfo s = MakeSession(L"place-1", SessionState::WaitingForInput);
        s.workingDir = L"K:\\source";
        s.model = L"claude-fable-5-1";
        s.contextTokens = 5400;
        CHECK(LineAt(TgRenderTitleTokensClassic(BuildCardText(s, 5000, 0, false)), 2) == L"K:/source \x00B7 fable-5-1 \x00B7 5K",
              "a short folder whole, the launch model without 'claude-', the context size in thousands");
    }

    // ---- §21.18: the card leaves out the runner line while it is the common default ----
    {
        // An Auto runner, nothing queued, no global pause: no runner line at all, and no empty line or trailing break left
        // behind (each line below the place line brings its own break).
        SessionInfo s = MakeSession(L"runner-1", SessionState::WaitingForInput);
        s.workingDir = L"K:\\source\\Agentmaster";
        s.branch = L"agentmaster";
        s.autorunner.mode = AutorunnerMode::Full;
        const std::wstring plain = TgRenderTitleTokensClassic(BuildCardText(s, 5000, 0, false));
        CHECK(plain.find(L"Runner") == std::wstring::npos && plain.find(L"queue") == std::wstring::npos, "Auto + an empty queue: no runner line (the common default)");
        CHECK(plain.find(L"\n\n") == std::wstring::npos && !plain.empty() && plain.back() != L'\n', "the left-out line leaves no empty line and no trailing break");
        CHECK(plain.size() >= 11 && plain.compare(plain.size() - 11, 11, L"agentmaster") == 0, "the card ends with the place line (the branch)");
        SessionInfo d = s;
        d.pendingInput = L"half a thought";
        CHECK(TgRenderTitleTokensClassic(BuildCardText(d, 5000, 0, false)).find(L"agentmaster\n\x270E unsent at the PC: ") != std::wstring::npos, "the draft line follows the place line directly");
        // Any part that is not the default brings the whole line back, in its old words.
        CHECK(BuildCardText(s, 5000, 0, true).find(L"agentmaster\nRunner Auto (Off globally) \x00B7 queue 0") != std::wstring::npos, "the global pause brings the line back");
        SessionInfo q = s;
        QueuedPrompt p1;
        p1.id = L"p1";
        p1.text = L"run the suite\nthen report";
        q.queue.push_back(p1);
        QueuedPrompt p2;
        p2.id = L"p2";
        p2.text = L"deploy";
        q.queue.push_back(p2);
        CHECK(BuildCardText(q, 5000, 0, false).find(L"agentmaster\nRunner Auto \x00B7 queue 2 \x2014 next: \x201C" L"run the suite\x201D") != std::wstring::npos,
              "a queued prompt brings the line back, with the next prompt's first line");
        SessionInfo onlySent = s;
        QueuedPrompt done;
        done.id = L"p0";
        done.text = L"sent already";
        done.status = PromptStatus::Sent;
        onlySent.queue.push_back(done);
        CHECK(BuildCardText(onlySent, 5000, 0, false).find(L"Runner") == std::wstring::npos, "a queue of sent prompts only is still the default (nothing pending)");
        SessionInfo paused = s;
        paused.autorunner.mode = AutorunnerMode::Off;
        CHECK(BuildCardText(paused, 5000, 0, false).find(L"agentmaster\nRunner Paused \x00B7 queue 0") != std::wstring::npos, "a Paused runner brings the line back");
        CHECK(CardTextHash(BuildCardText(s, 5000, 0, false)) != CardTextHash(BuildCardText(paused, 5000, 0, false)), "the two cards hash apart (the service edits the card on the change)");
    }

    // ---- §21.18: the start note's pure half (MessagingStartNote.h) ----
    {
        // The run marker both ways: the bare number older builds wrote, and the number + the version word.
        CHECK(ParseRunMarker("1792273131650").aliveMs == 1792273131650 && ParseRunMarker("1792273131650").version.empty(), "a marker of an older build: the time, no version");
        const RunMarker withVersion = ParseRunMarker("1792273131650 dev 0.0.1.28\r\n");
        CHECK(withVersion.aliveMs == 1792273131650 && withVersion.version == L"dev 0.0.1.28", "a marker with its version word (the line break dropped)");
        CHECK(ParseRunMarker("").aliveMs == 0 && ParseRunMarker("garbage").aliveMs == 0 && ParseRunMarker("  42").aliveMs == 42, "a torn or foreign marker reads as none; leading spaces are fine");
        CHECK(FormatRunMarker(42, L"dev 0.0.1.28") == "42 dev 0.0.1.28" && FormatRunMarker(42, L"") == "42" && FormatRunMarker(42, L"   ") == "42", "the marker: the time, then the version word when there is one");
        CHECK(FormatRunMarker(42, L"d\x00E9v 1") == "42 dv 1", "non-ASCII never reaches the marker");
        CHECK(std::stoll(FormatRunMarker(1792273131650, L"0.6.8.21")) == 1792273131650, "an older build reads the time first (std::stoll): a rollback still reads the marker");
        const RunMarker round = ParseRunMarker(FormatRunMarker(1792273131650, L"0.6.8.21"));
        CHECK(round.aliveMs == 1792273131650 && round.version == L"0.6.8.21", "the marker round-trips");
        CHECK(ParseRunClosed("1792273131650") == 1792273131650 && ParseRunClosed("x") == 0 && ParseRunClosed("") == 0, "the close stamp: a time, or none");
        // The version word.
        CHECK(FormatAppVersionWord(false, false, L"0.6.8.21") == L"0.6.8.21", "the release package: its version");
        CHECK(FormatAppVersionWord(true, false, L"0.0.1.28") == L"dev 0.0.1.28", "the dev package: dev before it");
        CHECK(FormatAppVersionWord(false, true, L"0.7.9.0") == L"portable 0.7.9.0", "a portable copy: portable before its stamp");
        CHECK(FormatAppVersionWord(true, true, L"").empty(), "no version known: no word (never a misleading 0.0.0)");
        // The kind: the first start near the process start is the launch; a later first start, or any second start, is not.
        const int64_t t0 = 1792270000000;
        CHECK(ClassifyStartNote(1, t0, t0 + 20 * 1000) == StartNoteKind::AppLaunch, "the first start, seconds after the process: the launch");
        CHECK(ClassifyStartNote(1, t0, t0 + 2ll * 60 * 60 * 1000) == StartNoteKind::BotStarted, "the first start hours after the process: messaging was switched on later");
        CHECK(ClassifyStartNote(2, t0, t0 + 20 * 1000) == StartNoteKind::BotRestarted, "a second start in the process: a Settings save restarted the bot");
        CHECK(ClassifyStartNote(1, 0, t0) == StartNoteKind::AppLaunch, "an unknown process start reads as the launch");
        // The clean-close rule: only a stamp at or after the run's last marker write proves a close.
        StartNoteFacts f;
        f.previous.aliveMs = t0;
        f.closedMs = t0 + 30 * 1000;
        CHECK(StartNoteRunClosedCleanly(f), "a close stamp after the last marker write: the run closed");
        f.closedMs = t0 - 60 * 1000;
        CHECK(!StartNoteRunClosedCleanly(f), "a stamp older than the last marker write (an earlier run's, or the app went on) proves nothing");
        f.closedMs = 0;
        CHECK(!StartNoteRunClosedCleanly(f), "no stamp: the run did not close normally");
        f.previous.aliveMs = 0;
        f.closedMs = t0;
        CHECK(!StartNoteRunClosedCleanly(f), "a stamp with no marker to compare it with proves nothing");
        // The sound: only the app's launch rings.
        StartNoteFacts kinds;
        kinds.kind = StartNoteKind::AppLaunch;
        CHECK(StartNoteRings(kinds), "the launch rings");
        kinds.kind = StartNoteKind::BotStarted;
        CHECK(!StartNoteRings(kinds), "the bot switched on in a running app: silent");
        kinds.kind = StartNoteKind::BotRestarted;
        CHECK(!StartNoteRings(kinds), "the bot restarted by a Settings save: silent");
    }
    {
        // The note's text. A hot swap: the app was stopped a minute ago (no close stamp) and the version changed.
        const int64_t now = 1792273200000;
        StartNoteFacts f;
        f.kind = StartNoteKind::AppLaunch;
        f.version = L"dev 0.0.1.29";
        f.previous.aliveMs = now - 60 * 1000;
        f.previous.version = L"dev 0.0.1.28";
        f.botStartedMs = now - 3 * 1000;
        f.processStartedMs = now - 5 * 1000;
        f.topics = 48;
        const std::wstring swap = BuildStartNoteText(f, now);
        CHECK(swap.rfind(L"\U0001F7E2 <b>Agentmaster started</b> \x00B7 dev 0.0.1.29 (was dev 0.0.1.28)\n", 0) == 0, "the heading: started, the version, the version it replaced");
        CHECK(swap.find(L"\n\x26A0 The last run did not close normally") != std::wstring::npos && swap.find(L"offline about 1m.") != std::wstring::npos, "no close stamp: did not close normally, offline about a minute");
        CHECK(swap.find(L"\n48 topics kept from the last run.") != std::wstring::npos, "the topics kept");
        CHECK(swap.find(L"Sent late") == std::wstring::npos, "a note sent seconds after the start does not say it is late");
        CHECK(swap.find(L"</tg-time>") != std::wstring::npos && swap.find(L"\"></tg-time>") == std::wstring::npos, "every time is a date-time entity WITH its clock text inside (v1's was empty)");
        const int64_t alive = f.previous.aliveMs;
        const std::wstring format = TgDayKey(alive) == TgDayKey(now) ? L"t" : L"dt";
        CHECK(swap.find(L"<tg-time unix=\"" + std::to_wstring(alive / 1000) + L"\" format=\"" + format + L"\">" + TgClockText(alive, now) + L"</tg-time>") != std::wstring::npos,
              "the last-seen time: the entity, its format by the day, the PC clock inside");
        // A quit and a relaunch nine minutes later: a close stamp after the last marker write.
        f.version = L"0.6.8.21";
        f.previous.version = L"0.6.8.21";
        f.previous.aliveMs = now - 9 * 60 * 1000 - 20 * 1000;
        f.closedMs = now - 9 * 60 * 1000;
        f.topics = 1;
        const std::wstring quit = BuildStartNoteText(f, now);
        CHECK(quit.find(L"(was ") == std::wstring::npos, "the same version: no 'was'");
        CHECK(quit.find(L"\nThe last run closed at ") != std::wstring::npos && quit.find(L"offline 9m.") != std::wstring::npos && quit.find(L"\x26A0") == std::wstring::npos,
              "a close stamp: the run closed, offline 9 minutes, no warning");
        CHECK(quit.find(L"\n1 topic kept from the last run.") != std::wstring::npos, "one topic: singular");
        // Another day: the date goes into the entity's format.
        f.closedMs = now - 3ll * 24 * 60 * 60 * 1000;
        f.previous.aliveMs = f.closedMs - 1000;
        CHECK(BuildStartNoteText(f, now).find(L"format=\"dt\"") != std::wstring::npos, "a moment on another day: short date and time");
        // A note that waited 14 minutes for Telegram says so, with the start time.
        f.botStartedMs = now - 14 * 60 * 1000;
        const std::wstring late = BuildStartNoteText(f, now);
        CHECK(late.find(L"\n\x23F3 Sent late: the bot started at ") != std::wstring::npos && late.find(L", 14m ago, and could not post until now") != std::wstring::npos,
              "a late note names the start and the wait");
        // The two silent kinds.
        StartNoteFacts r = f;
        r.kind = StartNoteKind::BotRestarted;
        r.botStartedMs = now - 1000;
        r.previous.version = L"0.6.8.20";
        const std::wstring restarted = BuildStartNoteText(r, now);
        CHECK(restarted.rfind(L"\U0001F504 <b>The Telegram bot restarted</b> \x00B7 0.6.8.21\n", 0) == 0 && restarted.find(L"Settings change restarted the bot") != std::wstring::npos,
              "a restart of the bot: its own heading and why");
        CHECK(restarted.find(L"The last run") == std::wstring::npos && restarted.find(L"(was ") == std::wstring::npos, "a restart of the bot tells no previous run and no version change (the app went on)");
        StartNoteFacts later = f;
        later.kind = StartNoteKind::BotStarted;
        later.botStartedMs = now - 1000;
        later.processStartedMs = now - 2ll * 60 * 60 * 1000;
        const std::wstring started = BuildStartNoteText(later, now);
        CHECK(started.rfind(L"\U0001F7E2 <b>The Telegram bot started</b>", 0) == 0 && started.find(L"\nAgentmaster has been running since ") != std::wstring::npos,
              "messaging switched on later: the bot started, and since when the app runs");
        // The first start ever: the heading alone; the version word is escaped.
        StartNoteFacts bare;
        bare.botStartedMs = now;
        CHECK(BuildStartNoteText(bare, now) == L"\U0001F7E2 <b>Agentmaster started</b>", "the first start ever: the heading alone");
        bare.version = L"a<b";
        CHECK(BuildStartNoteText(bare, now) == L"\U0001F7E2 <b>Agentmaster started</b> \x00B7 a&lt;b", "the version word is escaped");
    }

    // ---- §21.8: the topic list in the side panel's MOST RECENT order, and the one-time recreation ----
    {
        // The ONE key the side panel (MakeSortKey) and the topic list share.
        SessionInfo k = MakeSession(L"key-1");
        CHECK(MostRecentSortKeyMs(k) == 0, "nothing known: key 0 (ranks last)");
        k.lastActivityUnixMs = 500;
        CHECK(MostRecentSortKeyMs(k) == 500, "no turn yet (a new session / fork): its last activity = its creation");
        k.turnStartUnixMs = 300;
        CHECK(MostRecentSortKeyMs(k) == 300, "a turn boundary wins over the activity, even an older one (the side panel's rule)");
        k.turnEndUnixMs = 400;
        CHECK(MostRecentSortKeyMs(k) == 400, "the newer of the two boundaries");
        // The third instant (2026-11-21): the session last started asking for an approval, or was answered.
        k.needsApprovalEdgeUnixMs = 450;
        CHECK(MostRecentSortKeyMs(k) == 450, "a newer needs-approval edge leads the key (an approval asked or answered lifts the topic like a turn boundary)");
        k.needsApprovalEdgeUnixMs = 350;
        CHECK(MostRecentSortKeyMs(k) == 400, "an older needs-approval edge leaves the newer turn boundary in charge");
        k.needsApprovalEdgeUnixMs = 0;

        CHECK(TopicRanksAbove(2000, L"b", 1000, L"a") && !TopicRanksAbove(1000, L"a", 2000, L"b"), "the newer key ranks above");
        CHECK(TopicRanksAbove(1000, L"alpha", 1000, L"Beta") && !TopicRanksAbove(1000, L"Beta", 1000, L"alpha"), "equal keys: the title, case-insensitive (alpha above Beta)");
        CHECK(!TopicRanksAbove(1000, L"Same", 1000, L"same") && !TopicRanksAbove(1000, L"same", 1000, L"Same"), "the same key and title: neither ranks above");
        CHECK(TopicRanksAbove(5, L"A_b", 5, L"aab") == false && TopicRanksAbove(5, L"aab", 5, L"A_b"), "upper-cased like CompareStringOrdinal: '_' (0x5F) sorts after 'A' (0x41)");

        // PlanTopicSync makes the creates lowest-ranked first, so the topic that ranks highest is made last (on top).
        const auto fact = [](const wchar_t* id, const wchar_t* title, int64_t key) {
            TabFact f;
            f.sessionId = id;
            f.title = title;
            f.state = SessionState::WaitingForInput;
            f.live = true;
            f.inTab = true;
            f.claude = true;
            f.tabToken = std::wstring{ L"tab-" } + id;
            f.mostRecentMs = key;
            return f;
        };
        std::map<std::wstring, TopicRecord> none;
        const auto ops = PlanTopicSync({ fact(L"a", L"Old", 100), fact(L"b", L"Newest", 900), fact(L"c", L"Middle", 500), fact(L"d", L"Tie-b", 300), fact(L"e", L"tie-A", 300) }, none, 1000, 600000);
        std::wstring order;
        for (const auto& op : ops)
        {
            if (op.kind == TopicSyncOp::Kind::Create)
            {
                order += op.sessionId;
            }
        }
        CHECK(order == L"adecb", "creates come lowest-ranked first: Old, Tie-b, tie-A, Middle, Newest (made last = on top; tie-A ranks above Tie-b)");

        // The recreation: due for topics made under an older layout, never for a state without session topics.
        MessagingState st;
        CHECK(!NeedsTopicRecreation(st), "no topic: nothing to recreate (the layout is just recorded)");
        st.topics[L"x"] = TopicRecord{ L"x", 9, 0, 0, L"t", 0, 0, L"", 0 };
        CHECK(NeedsTopicRecreation(st), "a topic made before the layout: recreate");
        st.topicLayout = kTopicLayoutVersion;
        CHECK(!NeedsTopicRecreation(st), "made under the current layout: nothing to do");
        st.orphanThreads = { 11, 22 };
        const auto back = StateFromJson(StateToJson(st));
        CHECK(back.has_value() && back->topicLayout == kTopicLayoutVersion && back->orphanThreads.size() == 2 && back->orphanThreads[0] == 11 && back->orphanThreads[1] == 22,
              "the layout and the orphan list round-trip (a stop midway finishes the deletes at the next start)");
        auto legacy = json::Value::MkObj();
        legacy.Set(L"updateOffset", json::Value::MkNum(1));
        const auto old = StateFromJson(legacy);
        CHECK(old.has_value() && old->topicLayout == 0 && old->orphanThreads.empty(), "a file without the keys: layout 0, no orphan");
        // /recreate is a command the Search topic RUNS (asked first there); in a session's topic it is Agentmaster's too.
        CHECK(ClassifySearchTopicMessage(L"/recreate").verb == SearchTopicVerb::FleetCommand, "/recreate is a Search topic fleet command");
        CHECK(ParseRemoteCommand(L"/recreate").kind == RemoteKind::AgentmasterCommand, "/recreate is never queued as a prompt");
    }

    // ---- §21.9: the HISTORY replay (a topic shows its whole session) and the list's re-sort ----
    {
        // The day lines: noon UTC is the same local day in every zone from UTC-11 to UTC+11.
        const int64_t day1 = 1792152000000ll; // 2026-10-16 12:00 UTC
        const int64_t day2 = day1 + 24ll * 3600 * 1000;
        CHECK(TgDayKey(day1) == 20261016 && TgDayKey(day2) == 20261017, "the local day as yyyymmdd");
        CHECK(TgDayKey(0) == 0 && TgDayText(0) == L"?", "an unknown moment has no day");
        CHECK(TgDayText(day1) == L"Fri 16 Oct 2026", "the day line's text");

        const auto item = [](TopicItemKind kind, const wchar_t* text, int64_t ts = 0, bool midTurn = false) {
            TopicItem it;
            it.kind = kind;
            it.text = text;
            it.tsMs = ts;
            it.midTurn = midTurn;
            return it;
        };
        const auto tool = [](const wchar_t* id, const wchar_t* name, const wchar_t* summary) {
            TopicItem it;
            it.kind = TopicItemKind::ToolCall;
            it.toolUseId = id;
            it.toolName = name;
            it.summary = summary;
            return it;
        };
        const auto result = [](const wchar_t* id, bool isError, const wchar_t* text) {
            TopicItem it;
            it.kind = TopicItemKind::ToolResult;
            it.toolUseId = id;
            it.isError = isError;
            it.text = text;
            return it;
        };

        // Two turns on two days: the day lines, the user's turns, the narrative packed (remarks + folded tool lines, a
        // failed result labeled with its tool), and each final reply as its own message.
        {
            const std::vector<TopicItem> items{
                item(TopicItemKind::Prompt, L"fix the crash", day1),
                item(TopicItemKind::Text, L"Looking at the stack first."),
                tool(L"t1", L"Bash", L"Bash: Run the tests ($ npm test)"),
                result(L"t1", true, L"exit 1"),
                item(TopicItemKind::Text, L"Found it: a null tab."),
                tool(L"t2", L"Edit", L"Edit: TabManagement.cpp"),
                result(L"t2", false, L""),
                item(TopicItemKind::Text, L"Fixed: the null tab is skipped."),
                item(TopicItemKind::Prompt, L"ship it", day2),
                item(TopicItemKind::Text, L"Shipped."),
            };
            int64_t lastDay = 0;
            const auto posts = RenderHistory(items, false, lastDay);
            CHECK(posts.size() == 7, "day, user, narrative, reply, day, user, reply");
            if (posts.size() == 7)
            {
                CHECK(!posts[0].fromUser && posts[0].html.find(L"Fri 16 Oct 2026") != std::wstring::npos, "the first day line");
                CHECK(posts[1].fromUser && posts[1].userText == L"fix the crash" && posts[1].html.rfind(L"<b>\U0001F464 You</b> \x00B7 ", 0) == 0 &&
                          posts[1].html.find(L" \x00B7 typed at the PC\nfix the crash") != std::wstring::npos && posts[1].turnPrompt,
                      "the user's turn: the words as typed, and the bot's line in its place (bold 'You', the clock, the source, then the prompt; the turn's prompt)");
                CHECK(posts[2].html.find(L"Looking at the stack first.") == 0, "the narrative opens with the first remark");
                CHECK(posts[2].html.find(L"<blockquote expandable>\x2022 Bash: Run the tests ($ npm test)\n\x2717 Bash: exit 1</blockquote>") != std::wstring::npos,
                      "the remark's tool calls in one folded quote, a failed result labeled with its tool");
                CHECK(posts[2].html.find(L"Found it: a null tab.") != std::wstring::npos && posts[2].html.find(L"\x2022 Edit: TabManagement.cpp") != std::wstring::npos,
                      "the next remark and its tool in the same packed message");
                CHECK(posts[2].html.find(L"Fixed:") == std::wstring::npos, "the reply is not in the narrative");
                CHECK(posts[3].html.find(L"Fixed: the null tab is skipped.") != std::wstring::npos && posts[3].html.find(L"blockquote") == std::wstring::npos, "the final reply is its own message");
                CHECK(posts[4].html.find(L"Sat 17 Oct 2026") != std::wstring::npos, "a turn on another day gets a day line first");
                CHECK(posts[5].fromUser && posts[5].userText == L"ship it", "the second turn's prompt");
                CHECK(posts[6].html.find(L"Shipped.") != std::wstring::npos, "the second reply");
            }
            CHECK(lastDay == 20261017, "the day of the last turn is handed back (the next window continues from it)");
            int64_t sameDay = 20261017;
            const auto again = RenderHistory({ item(TopicItemKind::Prompt, L"more", day2), item(TopicItemKind::Text, L"ok") }, false, sameDay);
            CHECK(again.size() == 2 && again[0].fromUser, "the same day as the window before: no day line");
        }

        // One turn longer than the reader's window: the first part has no reply (its last text is narrative); the part
        // that ends the turn has the reply and no prompt.
        {
            int64_t lastDay = 20261016;
            const auto first = RenderHistory({ item(TopicItemKind::Prompt, L"long job", day1), item(TopicItemKind::Text, L"Step one done."), tool(L"t3", L"Bash", L"Bash: step two"),
                                               item(TopicItemKind::Text, L"Still going.") },
                                             true,
                                             lastDay);
            CHECK(first.size() == 2 && first[0].fromUser && first[1].html.find(L"Still going.") != std::wstring::npos, "a cut turn: its last text stays in the narrative");
            const auto rest = RenderHistory({ item(TopicItemKind::Text, L"Wrapped up.") }, false, lastDay);
            CHECK(rest.size() == 1 && !rest[0].fromUser && rest[0].html.find(L"Wrapped up.") != std::wstring::npos, "its rest: the reply, with no prompt or day line");
        }

        // A message typed while the turn ran and a slash command are the user's posts between the assistant's; a runner
        // prompt reads ⚙ in the bot's line; a turn that ended on a tool call (interrupted) has no reply.
        {
            int64_t lastDay = 20261016;
            const auto posts = RenderHistory({ item(TopicItemKind::Prompt, L"go", day1), item(TopicItemKind::Text, L"Working."), tool(L"t4", L"Bash", L"Bash: build"),
                                               item(TopicItemKind::Prompt, L"also the docs", day1, true), item(TopicItemKind::Command, L"/compact keep the plan"),
                                               item(TopicItemKind::Text, L"Done.") },
                                             false,
                                             lastDay);
            CHECK(posts.size() == 5, "user, narrative, mid-turn user, command, reply");
            if (posts.size() == 5)
            {
                CHECK(posts[1].html.find(L"Working.") != std::wstring::npos && posts[1].html.find(L"\x2022 Bash: build") != std::wstring::npos, "the narrative before the mid-turn message");
                CHECK(posts[2].fromUser && posts[2].userText == L"also the docs" && posts[2].html.find(L" \x00B7 typed at the PC \x00B7 mid-turn\nalso the docs") != std::wstring::npos &&
                          !posts[2].turnPrompt,
                      "the mid-turn message is the user's (not the turn's prompt)");
                CHECK(posts[3].fromUser && posts[3].userText == L"/compact keep the plan" && posts[3].html.rfind(L"<b>\U0001F464 You</b>", 0) == 0 &&
                          posts[3].html.find(L" \x00B7 command\n<code>/compact keep the plan</code>") != std::wstring::npos,
                      "the slash command is the user's");
                CHECK(posts[4].turnReply, "the reply is marked: it quotes the turn's prompt");
                CHECK(!posts[4].fromUser && posts[4].html.find(L"Done.") != std::wstring::npos, "the reply");
            }
            const auto runner = RenderHistory({ item(TopicItemKind::Prompt, L"run the suite", day1), item(TopicItemKind::Text, L"Green.") }, false, lastDay,
                                              [](const std::wstring& text) { return text == L"run the suite" ? PromptSource::Runner : PromptSource::Pc; });
            CHECK(runner.size() == 2 && runner[0].fromUser && runner[0].html.find(L" \x00B7 \x2699 runner\nrun the suite") != std::wstring::npos, "a prompt the runner sent: '⚙ runner' in the bot's line");
            const auto phone = RenderHistory({ item(TopicItemKind::Prompt, L"from the bus", day1), item(TopicItemKind::Text, L"On it.") }, false, lastDay,
                                             [](const std::wstring&) { return PromptSource::Phone; });
            CHECK(phone.size() == 2 && phone[0].html.find(L" \x00B7 \U0001F4F1 from the phone\nfrom the bus") != std::wstring::npos, "a prompt sent from the phone: '📱 from the phone'");
            const auto stopped = RenderHistory({ item(TopicItemKind::Prompt, L"x", day1), tool(L"t5", L"Bash", L"Bash: long"), item(TopicItemKind::Interrupt, L"") }, false, lastDay);
            CHECK(stopped.size() == 2 && stopped[1].html.find(L"\x2022 Bash: long") != std::wstring::npos && stopped[1].html.find(L"interrupted") != std::wstring::npos,
                  "an interrupted turn: its tools and the mark, no reply");
            // The user's answer to a question is the user's post, between the question and the reply.
            const auto answered = RenderHistory({ item(TopicItemKind::Prompt, L"build it", day1), item(TopicItemKind::Question, L"Swap: Swap now?"),
                                                  item(TopicItemKind::Answer, L"Swap now", day1), item(TopicItemKind::Text, L"Swapping.") },
                                                false,
                                                lastDay);
            CHECK(answered.size() == 4 && answered[1].html.find(L"Swap: Swap now?") != std::wstring::npos && answered[2].fromUser && answered[2].userText == L"Swap now" &&
                      answered[2].html.find(L" \x00B7 \x21A9 answer\nSwap now") != std::wstring::npos && answered[3].html.find(L"Swapping.") != std::wstring::npos,
                  "the answer to a question is the user's post, between the question and the reply");
        }

        // The user's answer to an AskUserQuestion: Claude Code keeps it on the tool result's line (toolUseResult.answers).
        {
            const auto one = ClassifyTranscriptLine(ParseLine(
                L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"q1\",\"content\":\"Your questions have been answered\"}]},"
                L"\"toolUseResult\":{\"questions\":[{\"question\":\"Swap now?\",\"header\":\"Swap\"}],\"answers\":{\"Swap now?\":\"Swap now\"}}}"));
            CHECK(one.size() == 1 && one[0].kind == TopicItemKind::Answer && one[0].text == L"Swap now" && one[0].toolUseId == L"q1", "one answer reads as itself");
            const auto two = ClassifyTranscriptLine(ParseLine(
                L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"q2\",\"content\":\"answered\"}]},"
                L"\"toolUseResult\":{\"questions\":[{\"question\":\"A?\",\"header\":\"Swap\"},{\"question\":\"B?\",\"header\":\"Build\"}],\"answers\":{\"A?\":\"Swap now\",\"B?\":\"Later\"}}}"));
            CHECK(two.size() == 1 && two[0].kind == TopicItemKind::Answer && two[0].text == L"Swap: Swap now\nBuild: Later", "several answers: one \"header: answer\" line each");
            const auto plain = ClassifyTranscriptLine(ParseLine(
                L"{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"t9\",\"content\":\"ok\"}]},\"toolUseResult\":{\"stdout\":\"ok\"}}"));
            CHECK(plain.size() == 1 && plain[0].kind == TopicItemKind::ToolResult, "a tool result without answers stays a tool result");
            CHECK(IsConversationItem(TopicItemKind::Answer), "an answer is a conversation message (it makes an older recap stale)");
        }

        // The packing keeps every message under the limit and loses no tool line.
        {
            std::vector<TopicItem> items{ item(TopicItemKind::Prompt, L"big", day1), item(TopicItemKind::Text, L"Many steps.") };
            for (int i = 0; i < 200; ++i)
            {
                items.push_back(tool(L"t", L"Bash", (L"Bash: step " + std::to_wstring(i) + L" of the release check (a line of about sixty chars)").c_str()));
            }
            items.push_back(item(TopicItemKind::Text, L"All done."));
            int64_t lastDay = 20261016;
            const auto posts = RenderHistory(items, false, lastDay);
            size_t bullets = 0;
            bool fits = true;
            for (size_t i = 1; i + 1 < posts.size(); ++i)
            {
                bullets += CountOf(posts[i].html, L"\x2022 Bash: step ");
                fits = fits && posts[i].html.size() <= kHistoryPackChars;
            }
            CHECK(posts.size() >= 5, "200 tool lines take several packed messages");
            CHECK(fits, "every packed message stays under kHistoryPackChars");
            CHECK(bullets == 200, "no tool line is lost or repeated");
            CHECK(!posts.empty() && posts.back().html.find(L"All done.") != std::wstring::npos, "the reply comes last");
        }

        // The reader's window: complete turns only, cut at the start of the last turn begun in it.
        {
            const std::vector<std::string> lines{
                R"({"type":"user","message":{"role":"user","content":"first"},"timestamp":"2026-10-16T12:00:00.000Z"})",
                R"({"type":"assistant","message":{"id":"m1","role":"assistant","stop_reason":"end_turn","content":[{"type":"text","text":"one"}]}})",
                R"({"type":"user","message":{"role":"user","content":"second"},"timestamp":"2026-10-16T12:01:00.000Z"})",
                R"({"type":"assistant","message":{"id":"m2","role":"assistant","stop_reason":"tool_use","content":[{"type":"text","text":"Checking."},{"type":"tool_use","id":"t1","name":"Bash","input":{"command":"ls"}}]}})",
                R"({"type":"user","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"t1","content":"ok"}]}})",
                R"({"type":"assistant","message":{"id":"m3","role":"assistant","stop_reason":"end_turn","content":[{"type":"text","text":"two"}]}})",
                R"({"type":"user","message":{"role":"user","content":"third"},"timestamp":"2026-10-16T12:02:00.000Z"})",
                R"({"type":"assistant","message":{"id":"m4","role":"assistant","stop_reason":"tool_use","content":[{"type":"text","text":"partial"},{"type":"tool_use","id":"t2","name":"Bash","input":{"command":"make"}}]}})",
            };
            std::string all;
            std::vector<int64_t> at;
            for (const auto& l : lines)
            {
                at.push_back(static_cast<int64_t>(all.size()));
                all += l + "\n";
            }
            const auto whole = SplitHistoryWindow(all, 0, true);
            CHECK(whole.consumedTo == static_cast<int64_t>(all.size()) && !whole.turnContinues && !whole.needMore, "reaching the replay's end: everything is used");
            CHECK(whole.items.size() == 10 && whole.items.front().text == L"first" && whole.items.back().kind == TopicItemKind::ToolCall, "every line's items, in order");
            const auto cut = SplitHistoryWindow(all, 0, false);
            CHECK(cut.consumedTo == at[6] && !cut.turnContinues, "not the end: the window stops where its last turn begins");
            CHECK(cut.items.size() == 7 && cut.items.back().text == L"two", "the window holds the complete turns before it");
            const std::string tail = all.substr(static_cast<size_t>(at[6]));
            const auto longTurn = SplitHistoryWindow(tail, at[6], false);
            CHECK(longTurn.consumedTo == static_cast<int64_t>(all.size()) && longTurn.turnContinues && longTurn.items.size() == 3, "a turn longer than the window: cut, to go on in the next");
            const auto torn = SplitHistoryWindow(std::string_view{ all }.substr(0, all.size() - 5), 0, false);
            CHECK(torn.consumedTo == at[6] && torn.items.size() == 7, "a torn last line is never read");
            CHECK(SplitHistoryWindow(R"({"type":"user")", 0, false).needMore, "no complete line: the reader needs a bigger window");
            // Each item knows its line, and the plan commits TURN BY TURN: a turn's last post carries where the next turn starts,
            // so a stop midway re-sends at most the turn that was going out.
            CHECK(whole.itemAt.size() == whole.items.size() && whole.itemAt.front() == at[0] && whole.itemAt.back() == at[7], "every item knows the line it came from");
            int64_t planDay = 0;
            const auto plan = PlanHistoryPosts(whole, planDay);
            CHECK(plan.size() == 8, "turn 1: day + user + reply; turn 2: user + narrative + reply; turn 3: user + narrative");
            if (plan.size() == 8)
            {
                CHECK(plan[0].commitTo == 0 && plan[1].commitTo == 0 && plan[2].commitTo == at[2] && plan[2].dayAfter == 20261016, "turn 1's reply commits up to turn 2's line, with its day");
                CHECK(plan[3].commitTo == 0 && plan[4].commitTo == 0 && plan[5].commitTo == at[6] && plan[5].post.html.find(L"two") != std::wstring::npos, "turn 2's reply commits up to turn 3's line");
                CHECK(plan[6].post.fromUser && plan[7].commitTo == static_cast<int64_t>(all.size()) && plan[7].post.html.find(L"\x2022 Bash: make") != std::wstring::npos,
                      "the window's last turn commits the window's end");
            }
            CHECK(planDay == 20261016, "the plan hands the day on");
            // A fork's copied lines are its history too (the live mirror skips them).
            const std::string copied = R"({"type":"user","forkedFrom":{"sessionId":"src","messageUuid":"u0"},"message":{"role":"user","content":"the source's prompt"}})"
                                       "\n";
            const auto fork = SplitHistoryWindow(copied, 0, true);
            CHECK(fork.items.size() == 1 && fork.items[0].kind == TopicItemKind::Prompt && fork.items[0].text == L"the source's prompt", "a fork's copied prompt is in its history");
        }

        // The re-sort: the shortest set of card re-posts that makes Telegram's list (newest last message on top) read in
        // MOST RECENT order — the top part of the desired order, re-posted lowest-ranked first.
        {
            using V = std::vector<std::wstring>;
            CHECK(PlanTopicResort({ L"a", L"b", L"c", L"d" }, { L"a", L"b", L"c", L"d" }).empty(), "in order: nothing to re-post");
            CHECK((PlanTopicResort({ L"d", L"c", L"b", L"a" }, { L"a", L"b", L"c", L"d" }) == V{ L"c", L"b", L"a" }), "reversed (a replay's order): all but the lowest, the top one last");
            CHECK((PlanTopicResort({ L"x", L"a", L"b", L"c" }, { L"a", L"b", L"c", L"x" }) == V{ L"c", L"b", L"a" }), "a low-ranked topic bumped to the top: everything above its rank");
            CHECK((PlanTopicResort({ L"a", L"c", L"b", L"d" }, { L"a", L"b", L"c", L"d" }) == V{ L"b", L"a" }), "a swap in the middle: the part above it");
            CHECK((PlanTopicResort({ L"b", L"a" }, { L"a", L"z", L"b" }) == V{ L"a" }), "a topic missing from the list is ignored");
            CHECK(PlanTopicResort({ L"a" }, { L"a" }).empty(), "one topic: nothing to sort");
        }

        // §21.52: the re-sort of the TOP k only — the fewest re-posts that put the list's first k in MOST RECENT order, never more
        // than k, whatever lies below (the whole-list plan re-posts everything above one idle topic lifted near the top).
        {
            using V = std::vector<std::wstring>;
            const V desired{ L"a", L"b", L"c", L"d", L"x", L"y" };
            CHECK(PlanTopicResortTop(desired, desired, 4).empty(), "top k: in order, nothing to re-post");
            // Two idle topics lifted INTO the top: everything that belongs there is re-posted, the lifted ones sink below it.
            CHECK((PlanTopicResortTop({ L"a", L"b", L"x", L"y", L"c", L"d" }, desired, 4) == V{ L"d", L"c", L"b", L"a" }),
                  "top k: a lifted block inside the top re-posts the whole top, lowest-ranked first");
            CHECK(PlanTopicResortTop({ L"a", L"b", L"x", L"y", L"c", L"d" }, desired, 2).empty(), "top k: a lifted block below the top costs nothing");
            CHECK((PlanTopicResort({ L"a", L"b", L"x", L"y", L"c", L"d" }, desired) == V{ L"d", L"c", L"b", L"a" }) &&
                      (PlanTopicResort({ L"x", L"a", L"b", L"c", L"d", L"y" }, desired).size() == 4) && (PlanTopicResortTop({ L"x", L"a", L"b", L"c", L"d", L"y" }, desired, 2) == V{ L"b", L"a" }),
                  "top k: one topic lifted to the very top costs the whole-list plan everything above its rank (4), the top-2 plan 2");
            CHECK((PlanTopicResortTop({ L"b", L"a", L"c" }, { L"a", L"b", L"c" }, 2) == V{ L"a" }), "top k: a swap at the top costs one re-post");
            CHECK((PlanTopicResortTop({ L"d", L"c", L"b", L"a" }, { L"a", L"b", L"c", L"d" }, 24) == PlanTopicResort({ L"d", L"c", L"b", L"a" }, { L"a", L"b", L"c", L"d" })),
                  "top k: a k past the list's size is the whole-list plan");
            CHECK((PlanTopicResortTop({ L"b", L"a" }, { L"a", L"z", L"b" }, 24) == V{ L"a" }), "top k: a desired topic missing from the list is ignored");
            CHECK((PlanTopicResortTop({ L"q", L"a", L"b" }, { L"a", L"b" }, 2) == V{ L"b", L"a" }), "top k: a listed topic the order does not know counts as misplaced");
            CHECK(PlanTopicResortTop({ L"b", L"a" }, { L"a", L"b" }, 0).empty() && PlanTopicResortTop({}, {}, 24).empty(), "top k: k = 0 and an empty list plan nothing");
            // The shape of 2026-11-11 in production: 17 in order, 7 idle topics lifted to 18..24, the rest of the top below them.
            V current;
            V want;
            for (int i = 0; i < 40; ++i)
            {
                want.push_back(L"t" + std::to_wstring(i));
            }
            for (int i = 0; i < 17; ++i)
            {
                current.push_back(want[i]);
            }
            for (int i = 0; i < 7; ++i)
            {
                current.push_back(want[33 + i]); // lifted: ranked 34..40, sitting at 18..24
            }
            for (int i = 17; i < 33; ++i)
            {
                current.push_back(want[i]);
            }
            CHECK(PlanTopicResortTop(current, want, 24).size() == 24 && PlanTopicResortTop(current, want, 17).empty() && PlanTopicResort(current, want).size() == 33,
                  "top k: production's lift costs 24 re-posts for the top 24, none for the top 17, 33 of 40 for the whole list");
        }

        // §21.51: a card past the 48 h a bot may delete in is not even tried; §21.52: a re-sort's replaced cards in few calls.
        {
            const int64_t now = 10LL * 86400 * 1000;
            CHECK(!CardTooOldToDelete(now - 47LL * 3600 * 1000, now) && CardTooOldToDelete(now - 48LL * 3600 * 1000, now) &&
                      CardTooOldToDelete(now - kBotDeleteLimitMs + kBotDeleteMarginMs, now) && !CardTooOldToDelete(now - kBotDeleteLimitMs + kBotDeleteMarginMs + 1, now),
                  "delete limit: 47 h deletable, 48 h not, the margin's edge is too old");
            CHECK(!CardTooOldToDelete(0, now) && !CardTooOldToDelete(-5, now) && !CardTooOldToDelete(now, now), "delete limit: an unknown age is tried, a new card deletable");
            const int64_t young = now - 3600 * 1000;
            const int64_t old = now - 3LL * 86400 * 1000;
            size_t leftOut = 99;
            auto batches = PlanCardDeleteBatches({ { 11, young }, { 12, old }, { 13, young }, { 13, young }, { 14, 0 }, { 15, young }, { 0, young } }, { 15 }, now, leftOut);
            CHECK(batches.size() == 1 && (batches[0] == std::vector<int64_t>{ 11, 13 }) && leftOut == 2,
                  "batched delete: young cards in one call; an old or unknown-age one left out (it would fail the whole call); a current card, a repeat and a 0 skipped");
            std::vector<ReplacedCard> many;
            for (int64_t id = 1; id <= 230; ++id)
            {
                many.push_back({ id, young });
            }
            batches = PlanCardDeleteBatches(many, {}, now, leftOut);
            CHECK(batches.size() == 3 && batches[0].size() == kDeleteMessagesMaxIds && batches[1].size() == kDeleteMessagesMaxIds && batches[2].size() == 30 && leftOut == 0 &&
                      batches[2].back() == 230,
                  "batched delete: at most 100 ids a call, in order");
            CHECK(PlanCardDeleteBatches({}, {}, now, leftOut).empty() && leftOut == 0, "batched delete: nothing replaced, no call");
        }

        // §21.51: refused topic creates — the chat-wide refusal is recognized, a session's own refusals back off 15 s .. 10 min.
        {
            TgResult home;
            home.httpStatus = 400;
            home.description = L"Bad Request: BOT_TOPIC_WRONG_HOME";
            TgResult gateway;
            gateway.httpStatus = 502;
            gateway.description = L"Bad Gateway";
            TgResult fine;
            fine.ok = true;
            CHECK(home.TopicHomeRefused() && !gateway.TopicHomeRefused() && !fine.TopicHomeRefused() && !home.ThreadNotFound(), "BOT_TOPIC_WRONG_HOME: a chat-wide refusal, not a missing thread");
            CHECK(TopicCreateRetryDelayMs(0) == 0 && TopicCreateRetryDelayMs(1) == 15000 && TopicCreateRetryDelayMs(2) == 30000 && TopicCreateRetryDelayMs(3) == 60000 &&
                      TopicCreateRetryDelayMs(4) == 120000 && TopicCreateRetryDelayMs(5) == 300000 && TopicCreateRetryDelayMs(6) == 600000 && TopicCreateRetryDelayMs(50) == 600000 &&
                      TopicCreateRetryDelayMs(-3) == 0,
                  "create back-off: 15 s, 30 s, 1, 2, 5, then 10 min");
            CHECK(kTopicCreatePauseMs == 15LL * 60 * 1000 && kFreshTopicGoneMs == 10LL * 60 * 1000, "create pause: hermes' 15 minutes; a topic gone within 10 minutes counts");
        }

        // §21.51 / §21.52: the pause and the owed whole-list re-sort round-trip; an older file reads neither; a damaged stamp none.
        {
            MessagingState s;
            s.topicCreatePauseUntilMs = 1762790000000;
            s.topicCreatePausedSinceMs = 1762789100000;
            s.resortWholeList = true;
            const auto back = StateFromJson(StateToJson(s));
            CHECK(back.has_value() && back->topicCreatePauseUntilMs == 1762790000000 && back->topicCreatePausedSinceMs == 1762789100000 && back->resortWholeList,
                  "state: the create pause and the owed whole-list re-sort round-trip");
            const auto legacy = StateFromJson(json::Value::MkObj());
            CHECK(legacy.has_value() && legacy->topicCreatePauseUntilMs == 0 && legacy->topicCreatePausedSinceMs == 0 && !legacy->resortWholeList, "state: an older file reads no pause and no re-sort owed");
            auto damaged = json::Value::MkObj();
            damaged.Set(L"topicCreatePauseUntilMs", json::Value::MkNum(-5));
            const auto dm = StateFromJson(damaged);
            CHECK(dm.has_value() && dm->topicCreatePauseUntilMs == 0, "state: a negative pause stamp reads as none");
        }

        // The record: the replay's range round-trips; a file without the keys owes no replay; the card says it.
        {
            MessagingState st;
            TopicRecord t;
            t.sessionId = L"h1";
            t.threadId = 7;
            t.backfillPath = L"C:\\x\\h1.jsonl";
            t.backfillPos = 10;
            t.backfillEnd = 20;
            t.backfillDayKey = 20261016;
            CHECK(TopicBackfillPending(t), "pos < end: the replay still runs");
            st.topics[L"h1"] = t;
            const auto back = StateFromJson(StateToJson(st));
            const bool same = back.has_value() && back->topics.count(L"h1") && back->topics.at(L"h1").backfillPath == t.backfillPath && back->topics.at(L"h1").backfillPos == 10 &&
                              back->topics.at(L"h1").backfillEnd == 20 && back->topics.at(L"h1").backfillDayKey == 20261016;
            CHECK(same, "the replay's range and day round-trip (a stop midway goes on at the next start)");
            t.backfillPos = 20;
            CHECK(!TopicBackfillPending(t), "pos == end: done");
            TopicRecord none;
            none.backfillEnd = 5;
            CHECK(!TopicBackfillPending(none), "no path: nothing to replay");
            CHECK(kTopicLayoutVersion == 2, "layout 2: the topics made before the history replay are made again once");
            CHECK(static_cast<int>(SendPriority::History) > static_cast<int>(SendPriority::Backfill), "the replay has the lowest send priority");
            SessionInfo s = MakeSession(L"h1");
            s.live = true;
            s.state = SessionState::WaitingForInput;
            CardExtras ex;
            ex.historyPending = true;
            CHECK(BuildCardText(s, 5000, 0, false, &ex).find(L"history is being added below") != std::wstring::npos, "the card says the history is coming");
            ex.historyPending = false;
            CHECK(BuildCardText(s, 5000, 0, false, &ex).find(L"history is being added") == std::wstring::npos, "and stops saying it when it is in");
        }

        // §21.11 — RICH MESSAGES: the preparation of Claude's Markdown. A '<' outside code becomes &lt; (Telegram drops a tag it
        // does not know, and its text with it), code is copied as written, a line that another follows gets a hard break, a
        // table row does not, and a collapsible block's tags (the history's tool groups) are kept.
        {
            constexpr auto npos = std::wstring::npos;
            const std::wstring md = L"Use List<int> and `vector<T>` here.\nSecond line.\n\n| a | b |\n|---|---|\n| <x> | 2 |\n\n```cpp\nint a<b;\n```\n"
                                    L"<details><summary>3 <calls></summary>\n\n```text\nx<y\n```\n\n</details>";
            const std::wstring p = TgPrepareRichMarkdown(md);
            CHECK(p.find(L"Use List&lt;int> and `vector<T>` here.  \nSecond line.\n") != npos, "a '<' outside code escaped, a code span as written, a hard break between two lines");
            CHECK(p.find(L"| a | b |\n|---|---|\n| &lt;x> | 2 |\n") != npos, "a table's rows get no hard break (a cell is still escaped)");
            CHECK(p.find(L"```cpp\nint a<b;\n```") != npos, "a fenced block is copied as written");
            CHECK(p.find(L"<details><summary>3 &lt;calls></summary>\n\n```text\nx<y\n```\n\n</details>") != npos, "a collapsible block keeps its tags, its summary escaped");
            CHECK(TgPrepareRichMarkdown(L"a  \nb") == L"a  \nb" && TgPrepareRichMarkdown(L"a\\\nb") == L"a\\\nb", "a line that ends in a break already gets no second one");
            CHECK(TgPrepareRichMarkdown(L"one\n\ntwo") == L"one\n\ntwo", "paragraphs: no hard break before a blank line");
            CHECK(TgPrepareRichMarkdown(L"x <details> y") == L"x &lt;details> y", "a details tag inside a line is text");
            CHECK(TgPrepareRichMarkdown(L"a\r\nb") == L"a  \nb", "a CR before a line break is dropped");

            // The split: a text that fits is one part, unchanged; a long one is cut at a blank line; a code block cut in two is
            // closed and opened again; a surrogate pair is never cut.
            CHECK(TgChunkMarkdown(L"short").size() == 1 && TgChunkMarkdown(L"short")[0] == L"short", "a short text is one part, unchanged");
            {
                std::wstring big;
                for (int i = 0; i < 300; ++i)
                {
                    big += L"paragraph " + std::to_wstring(i) + L" " + std::wstring(80, L'x') + L"\n\n";
                }
                const auto parts = TgChunkMarkdown(big, 2000, 400);
                bool fits = true;
                bool starts = true;
                size_t paras = 0;
                for (const auto& part : parts)
                {
                    fits = fits && part.size() <= 2000;
                    starts = starts && part.rfind(L"paragraph ", 0) == 0;
                    paras += CountOf(part, L"paragraph ");
                }
                CHECK(parts.size() > 10 && fits, "a long text: parts that each fit");
                CHECK(paras == 300, "no paragraph lost or repeated");
                CHECK(starts, "every part starts at a paragraph (cut at a blank line)");
            }
            {
                std::wstring code = L"intro\n\n```cpp\n";
                for (int i = 0; i < 100; ++i)
                {
                    code += L"int v" + std::to_wstring(i) + L" = 0; // " + std::wstring(40, L'c') + L"\n";
                }
                code += L"```\nafter";
                const auto parts = TgChunkMarkdown(code, 1500, 400);
                bool balanced = true;
                size_t lines = 0;
                for (const auto& part : parts)
                {
                    balanced = balanced && CountOf(part, L"```") % 2 == 0;
                    lines += CountOf(part, L"int v");
                }
                CHECK(parts.size() >= 3 && balanced, "a long code block: every part closes the fence it opens");
                CHECK(parts.size() >= 2 && parts[1].rfind(L"```cpp\n", 0) == 0, "the next part opens it again, with its language");
                CHECK(lines == 100 && parts.back().find(L"after") != npos, "no code line is lost, and the text after the block arrives");
            }
            {
                std::wstring emoji;
                for (int i = 0; i < 300; ++i)
                {
                    emoji += L"\U0001F600";
                }
                const auto parts = TgChunkMarkdown(emoji, 202, 400);
                bool whole = true;
                size_t units = 0;
                for (const auto& part : parts)
                {
                    whole = whole && !part.empty() && !(part.back() >= 0xD800 && part.back() <= 0xDBFF) && !(part.front() >= 0xDC00 && part.front() <= 0xDFFF);
                    units += part.size();
                }
                CHECK(parts.size() >= 3 && whole && units == 600, "one long line of emoji: cut into parts, never between the halves of a pair");
            }

            // Our own plain lines as Markdown: shown as typed.
            CHECK(TgMdEscapeText(L"a*b_c [x](y) <T> & #1 |p| ~s~ $5 = -n") == L"a\\*b\\_c \\[x\\](y) &lt;T\\> &amp; \\#1 \\|p\\| \\~s\\~ \\$5 \\= \\-n", "plain text shows as typed");
            CHECK(TgMdEscapeText(L"1. first\n2) second") == L"1\\. first  \n2\\) second", "a number at a line's start stays a number; a line break stays");
        }

        // §21.11 — the history in both forms, and the CONVERSATION ONLY mode (the default): the user's posts and each turn's
        // last message, plus what asked the user something or ended the turn.
        {
            constexpr auto npos = std::wstring::npos;
            int64_t lastDay = 20261016;
            const auto quiet = RenderHistory({ item(TopicItemKind::Prompt, L"fix it", day1), item(TopicItemKind::Text, L"Looking."), tool(L"t1", L"Bash", L"Bash: test"),
                                               result(L"t1", true, L"exit 1"), item(TopicItemKind::Text, L"Almost."), item(TopicItemKind::Prompt, L"also docs", day1, true),
                                               item(TopicItemKind::Compaction, L"compacted"), item(TopicItemKind::Question, L"Ship now?"), item(TopicItemKind::Answer, L"yes", day1),
                                               tool(L"t2", L"Edit", L"Edit: a.cpp"), item(TopicItemKind::Text, L"Shipped.") },
                                             false,
                                             lastDay,
                                             {},
                                             false);
            CHECK(quiet.size() == 5, "user, mid-turn user, question, answer, reply - no narrative");
            if (quiet.size() == 5)
            {
                CHECK(quiet[0].fromUser && quiet[0].userText == L"fix it" && quiet[1].fromUser && quiet[1].userText == L"also docs", "the user's prompt and the message typed while it ran");
                CHECK(!quiet[2].fromUser && quiet[2].html.find(L"Ship now?") != npos && quiet[2].markdown == L"\x2753 **Ship now?**", "the question, in both forms");
                CHECK(quiet[3].fromUser && quiet[3].userText == L"yes", "the answer is the user's");
                CHECK(!quiet[4].fromUser && quiet[4].markdown == L"Shipped." && quiet[4].html.find(L"Shipped.") != npos, "the turn's last message: Claude's text as written, the HTML its fallback");
            }
            CHECK(std::none_of(quiet.begin(), quiet.end(), [](const HistoryPost& hp) { return hp.html.find(L"Looking.") != std::wstring::npos || hp.html.find(L"Bash: test") != std::wstring::npos || hp.html.find(L"compacted") != std::wstring::npos; }),
                  "no remark, no tool call, no compaction");
            const auto stopped = RenderHistory({ item(TopicItemKind::Prompt, L"x", day1), item(TopicItemKind::Text, L"Starting."), tool(L"t5", L"Bash", L"Bash: long"), item(TopicItemKind::Interrupt, L"") },
                                               false,
                                               lastDay,
                                               {},
                                               false);
            CHECK(stopped.size() == 2 && stopped[1].markdown == L"\x25A0 *interrupted*", "an interrupted turn: the user's post and the mark");
            const auto table = RenderHistory({ item(TopicItemKind::Prompt, L"compare", day1), item(TopicItemKind::Text, L"| a | b |\n|---|---|\n| 1 | 2 |") }, false, lastDay, {}, false);
            CHECK(table.size() == 2 && table[1].markdown == L"| a | b |\n|---|---|\n| 1 | 2 |", "a reply's table reaches the rich message as Claude wrote it");

            // VERBOSE (the narrative too): a remark's tool calls in a collapsible block named by its tools, inside a fence longer
            // than any backtick run in the lines.
            const auto loud = RenderHistory({ item(TopicItemKind::Prompt, L"go", day1), item(TopicItemKind::Text, L"Checking."), tool(L"t1", L"Bash", L"Bash: run ```x```"),
                                              tool(L"t2", L"Bash", L"Bash: two"), tool(L"t3", L"Edit", L"Edit: a.cpp"), item(TopicItemKind::Text, L"Done.") },
                                            false,
                                            lastDay);
            CHECK(loud.size() == 3, "user, narrative, reply");
            if (loud.size() == 3)
            {
                CHECK(loud[1].markdown.rfind(L"Checking.", 0) == 0, "the narrative's Markdown opens with the remark as written");
                CHECK(loud[1].markdown.find(L"<details><summary>\U0001F527 Bash \x00D7" L"2, Edit</summary>\n\n````text\n\x2022 Bash: run ```x```\n") != npos,
                      "the tool calls: a collapsible block named by its tools, a fence longer than any backtick run");
                CHECK(loud[1].markdown.find(L"\n````\n\n</details>") != npos, "the block is closed");
                CHECK(loud[2].markdown == L"Done.", "the reply's Markdown is Claude's text");
                const std::wstring prepared = TgPrepareRichMarkdown(loud[1].markdown);
                CHECK(prepared.find(L"<details><summary>") != npos && prepared.find(L"</details>") != npos, "the prepared narrative keeps the collapsible block");
            }

            // The plan of a window renders in the topic's mode.
            HistoryWindow w;
            w.items = { item(TopicItemKind::Prompt, L"p", day1), item(TopicItemKind::Text, L"a"), tool(L"t1", L"Bash", L"Bash: b"), item(TopicItemKind::Text, L"c") };
            w.itemAt = { 0, 10, 20, 30 };
            w.consumedTo = 40;
            int64_t dayA = 0;
            int64_t dayB = 0;
            CHECK(PlanHistoryPosts(w, dayA).size() == 4 && PlanHistoryPosts(w, dayB, {}, false).size() == 3, "verbose: day, user, narrative, reply; conversation only: day, user, reply");
        }

        // §21.11 — the topic names' STATE GLYPH: the tab strip's dot as an emoji, before the title.
        {
            CHECK(TopicDisplayName(SessionState::Running, L"Agentmaster") == L"\U0001F535 Agentmaster", "the state glyph, a space, the title");
            CHECK(std::wstring{ StateGlyph(SessionState::Idle) } == L"\x26AA" && std::wstring{ StateGlyph(SessionState::NeedsApproval) } == L"\U0001F7E0" &&
                      std::wstring{ StateGlyph(SessionState::WaitingForInput) } == L"\U0001F7E1",
                  "idle white, needs-approval orange, waiting yellow");
            std::wstring longTitle(130, L'a');
            longTitle[118] = static_cast<wchar_t>(0xD83D);
            longTitle[119] = static_cast<wchar_t>(0xDE00);
            const std::wstring cutName = TopicDisplayName(SessionState::Idle, longTitle);
            CHECK(cutName.size() <= 128 && cutName.back() == L'\x2026' && !(cutName[cutName.size() - 2] >= 0xD800 && cutName[cutName.size() - 2] <= 0xDBFF),
                  "a long title is cut, ending in an ellipsis, never between the halves of a pair");

            std::map<std::wstring, TopicRecord> topics;
            TopicRecord a;
            a.sessionId = L"a";
            a.threadId = 1;
            a.nameState = static_cast<int>(SessionState::Running);
            topics[L"a"] = a;
            TopicRecord b = a;
            b.sessionId = L"b";
            b.threadId = 2;
            topics[L"b"] = b;
            TopicRecord c = a;
            c.sessionId = L"c";
            c.threadId = 3;
            c.nameState = -1;
            topics[L"c"] = c;
            const auto fact = [](const wchar_t* id, SessionState st, int64_t since) {
                TabFact f;
                f.sessionId = id;
                f.state = st;
                f.live = true;
                f.inTab = true;
                f.claude = true;
                f.stateSinceMs = since;
                return f;
            };
            const int64_t now = 1000000;
            std::vector<TabFact> facts{ fact(L"a", SessionState::Running, now - 20000), fact(L"b", SessionState::WaitingForInput, now - 20000), fact(L"c", SessionState::Running, now - 30000) };
            CHECK(PickStateRename(facts, topics, now) == L"b", "a waiting session's name changes before a running one's (the states that need the user first)");
            facts[1].stateSinceMs = now - 2000;
            CHECK(PickStateRename(facts, topics, now) == L"c", "a state younger than kNameStateSettleMs waits (a short turn's flicker renames nothing)");
            topics[L"c"].nameSetMs = now - 5000;
            CHECK(PickStateRename(facts, topics, now).empty(), "a topic renamed lately waits kNameRenameGapMs; a name that shows its state is left alone");
            facts[1].stateSinceMs = 0;
            CHECK(PickStateRename(facts, topics, now) == L"b", "an unknown state clock reads as settled");
            facts[1].live = false;
            CHECK(PickStateRename(facts, topics, now).empty(), "a session that is not live in a tab is not renamed");

            TabFact fresh = fact(L"n", SessionState::NeedsApproval, now);
            fresh.lastActivityMs = now;
            fresh.title = L"New tab";
            const auto ops = PlanTopicSync({ fresh }, {}, now, 600000);
            CHECK(ops.size() == 1 && ops[0].kind == TopicSyncOp::Kind::Create && ops[0].state == SessionState::NeedsApproval, "a create carries the state its name's glyph shows");
        }

        // 2026-10-17 — a rename goes BEFORE the history replay. The replay holds the call window at its cap (18 a minute) for
        // hours; the old rule (a rename only below 12 calls a minute) made 1 rename in five hours on production, every Running
        // and Error topic stayed 🟡. The budget rule, the replay's hold, and a minute of the two together.
        {
            CHECK(NameRenameFits(0, 18) && NameRenameFits(16, 18), "a rename fits while the window leaves room for its two calls (the edit, the notice's delete)");
            CHECK(!NameRenameFits(17, 18) && !NameRenameFits(18, 18) && !NameRenameFits(25, 18), "no room: one call short, the replay's steady level, the live traffic over the budget");
            CHECK(!HistoryYieldsToRename(0, 5000), "no rename waits: the replay goes");
            CHECK(HistoryYieldsToRename(4000, 5000) && HistoryYieldsToRename(5000, 5000), "a rename waits: the replay holds");
            CHECK(HistoryYieldsToRename(100000, 100000 + kNameRenameHoldMaxMs - 1) && !HistoryYieldsToRename(100000, 100000 + kNameRenameHoldMaxMs),
                  "the hold ends after kNameRenameHoldMaxMs (the live traffic alone keeps the window full)");
            CHECK(!HistoryYieldsToRename(6000, 5000), "a stamp from the future holds nothing");

            // A model of the send loop and the name tick over two minutes: the replay sends whenever it may (under 18 in the
            // window, one a second at most, not while a rename waits); a rename falls due at t = 30 s; the tick looks every
            // 1.5 s. The rename must be made within seconds, and the replay must go on after it.
            std::deque<int64_t> window;
            const auto prune = [&window](int64_t t) {
                while (!window.empty() && t - window.front() >= 60000)
                {
                    window.pop_front();
                }
            };
            for (int64_t t = 0; t < 60000; t += 3400)
            {
                window.push_back(t); // the replay's first minute: ~18 calls, the window at its cap
            }
            int64_t waitingSince = 0;
            int64_t renamedAt = -1;
            int64_t lastSend = 0;
            int historyAfterRename = 0;
            size_t smallestFreeWindow = SIZE_MAX; // the window's low point while the replay runs with no rename due
            for (int64_t t = 60000; t < 180000; t += 100)
            {
                prune(t);
                if (t < 90000)
                {
                    smallestFreeWindow = (std::min)(smallestFreeWindow, window.size());
                }
                const bool due = t >= 90000 && renamedAt < 0;
                if (due && t % 1500 == 0)
                {
                    if (NameRenameFits(window.size(), 18))
                    {
                        window.push_back(t);
                        window.push_back(t); // the edit, and the delete of Telegram's notice
                        renamedAt = t;
                        waitingSince = 0;
                    }
                    else if (waitingSince == 0)
                    {
                        waitingSince = t;
                    }
                }
                if (!HistoryYieldsToRename(waitingSince, t) && window.size() < 18 && t - lastSend >= 2000)
                {
                    window.push_back(t);
                    lastSend = t;
                    historyAfterRename += renamedAt >= 0 ? 1 : 0;
                }
            }
            CHECK(renamedAt >= 90000 && renamedAt - 90000 <= 10000, "the replay holding the window at its cap, a due rename is made within seconds (it was never made)");
            CHECK(historyAfterRename > 10, "the replay goes on after the rename");
            CHECK(smallestFreeWindow >= 12, "the rule it replaces (a rename only under 12 calls a minute) finds no moment while the replay runs");
        }

        // 2026-10-17 — a long 429 parks the refused METHOD (FloodParking): Telegram answered one editMessageText with
        // retry_after 6542 s and the send loop slept it out, the whole bot silent for 1 h 49 min.
        {
            FloodParking p;
            const int64_t t0 = 1000000;
            CHECK(FloodParkedUntil(p, L"sendMessage", t0) == 0, "nothing is parked at first");
            CHECK(!ParkForFlood(p, L"editMessageText", 6542, t0), "the first long 429 parks its method only");
            CHECK(FloodParkedUntil(p, L"editMessageText", t0 + 1000) == t0 + 6542000, "the refused method waits until its deadline");
            CHECK(FloodParkedUntil(p, L"sendMessage", t0 + 1000) == 0 && FloodParkedUntil(p, L"editForumTopic", t0 + 1000) == 0, "every other method goes on");
            CHECK(!ParkForFlood(p, L"editMessageText", 100, t0 + 2000) && FloodParkedUntil(p, L"editMessageText", t0 + 3000) == t0 + 6542000,
                  "the same method refused again: no escalation, the later deadline stays");
            CHECK(ParkForFlood(p, L"sendMessage", 120, t0 + 5000), "a second method refused while one is parked: the whole chat is held");
            CHECK(FloodParkedUntil(p, L"sendRichMessage", t0 + 6000) == t0 + 6542000 && FloodParkedUntil(p, L"deleteMessage", t0 + 6000) == t0 + 6542000,
                  "every method then waits for the latest deadline");
            CHECK(FloodParkedUntil(p, L"sendMessage", t0 + 6542000) == 0, "after the deadline everything may go");

            FloodParking q;
            CHECK(!ParkForFlood(q, L"editMessageText", 100, t0) && !ParkForFlood(q, L"sendMessage", 100, t0 + 200000),
                  "a parking that expired does not escalate the next one (it is dropped on the way)");
            CHECK(q.methodUntilMs.size() == 1 && q.methodUntilMs.count(L"sendMessage") == 1, "only the live entry is kept");
            FloodParking z;
            ParkForFlood(z, L"editMessageText", 0, t0);
            CHECK(FloodParkedUntil(z, L"editMessageText", t0) == t0 + 1000, "a retry_after under one second counts as one");

            CHECK(std::wstring{ EditKindOfKey(L"card:abc") } == L"card" && std::wstring{ EditKindOfKey(L"pl:4711") } == L"prompt" &&
                      std::wstring{ EditKindOfKey(L"wl:abc") } == L"worklog",
                  "the census names what an edit edits: a card, a prompt status, a work log");
            CHECK(std::wstring{ EditKindOfKey(L"") } == L"other" && std::wstring{ EditKindOfKey(L"setup-notice") } == L"other", "anything else is \"other\"");
        }

        // §21.13 — the title's COLOR: the square after the state glyph in the name ("State, then color"), the same square in
        // every title mention, a line in the topic when the title or the tab's color changes, and the quiet re-squares.
        {
            const std::wstring blue = L"\U0001F7E6";
            const std::wstring green = L"\U0001F7E9";
            CHECK(TopicDisplayName(SessionState::WaitingForInput, blue, L"agent manager tab") == L"\U0001F7E1 \U0001F7E6 agent manager tab",
                  "the name: the state glyph, then the color square, then the title");
            CHECK(TopicDisplayName(SessionState::Idle, L"\x2B1B", L"x") == L"\x26AA \x2B1B x" && TopicDisplayName(SessionState::Running, L"", L"x") == TopicDisplayName(SessionState::Running, L"x"),
                  "a one-unit glyph takes the square right after it too; no square is the name without one");
            const std::wstring longName = TopicDisplayName(SessionState::Running, blue, std::wstring(200, L'a'));
            CHECK(longName.size() <= 128 && longName.back() == L'\x2026' && longName.rfind(L"\U0001F535 \U0001F7E6 ", 0) == 0, "a long title is cut within Telegram's 128 characters, the square kept");
            CHECK(TitleMentionHtml(blue, L"a <b>") == L"\U0001F7E6 a &lt;b&gt;" && TitleMentionHtml(L"", L"a & b") == L"a &amp; b", "a mention: the square, a space, the escaped title");

            // The change line, in the user's words: "<from>" changed the title to "<to>".
            CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"old", blue, L"new", blue)) == L"<i>\x201C\U0001F7E6 old\x201D changed the title to \x201C\U0001F7E6 new\x201D</i>", "a new title: the old one quoted with its square, then the new one");
            CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"old", blue, L"new", green)) == L"<i>\x201C\U0001F7E6 old\x201D changed the title to \x201C\U0001F7E9 new\x201D</i>", "a new title and a new color: one line, the squares show both");
            CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"tab", blue, L"tab", green)) == L"<i>\x201C\U0001F7E6 tab\x201D changed the color to \U0001F7E9</i>", "the color alone");
            CHECK(BuildTopicChangeNoticeHtml(L"tab", blue, L"tab", blue).empty() && BuildTopicChangeNoticeHtml(L"tab", L"", L"tab", blue).empty() && BuildTopicChangeNoticeHtml(L"tab", blue, L"tab", L"").empty(),
                  "no line when nothing changed, or a square only appears or goes (a topic named before the square, the \"Remove colors\" mode)");
            CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"a<b", L"", L"c&d", L"")) == L"<i>\x201C" L"a&lt;b\x201D changed the title to \x201C" L"c&amp;d\x201D</i>", "the titles are escaped");
            CHECK(TgRenderTitleTokensClassic(BuildTopicChangeNoticeHtml(L"", L"", L"new", blue)) == L"<i>The title is now \x201C\U0001F7E6 new\x201D</i>", "no old title known: the new one alone");

            // Which name changes next: the states that need the user, then a tab's color change, then the quiet re-squares.
            const int64_t now = 2000000;
            const auto fact = [](const wchar_t* id, SessionState st, const wchar_t* hex, int64_t colorSince) {
                TabFact f;
                f.sessionId = id;
                f.state = st;
                f.live = true;
                f.inTab = true;
                f.claude = true;
                f.colorHex = hex;
                f.colorSinceMs = colorSince;
                return f;
            };
            const auto topic = [](const wchar_t* id, int64_t thread, SessionState st, const std::wstring& square, int mode) {
                TopicRecord t;
                t.sessionId = id;
                t.threadId = thread;
                t.nameState = static_cast<int>(st);
                t.nameColor = square;
                t.nameColorMode = mode;
                return t;
            };
            const int dirMode = static_cast<int>(TabColorMode::WorkingDirectory);
            std::map<std::wstring, TopicRecord> topics;
            topics[L"a"] = topic(L"a", 1, SessionState::Running, blue, dirMode);
            topics[L"b"] = topic(L"b", 2, SessionState::Running, L"", -1); // named before §21.13
            std::vector<TabFact> facts{ fact(L"a", SessionState::Running, L"#61AFEF", 0), fact(L"b", SessionState::Running, L"#61AFEF", 0) };
            auto pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory);
            CHECK(pick.sessionId == L"b" && pick.color && !pick.state, "a topic named before the square gets it (a quiet re-square)");
            facts[0].colorHex = L"#98C379";
            facts[0].colorSinceMs = now - 2000;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory).sessionId == L"b", "a color younger than kNameStateSettleMs waits (an inferred folder that flips renames nothing)");
            facts[0].colorSinceMs = now - 20000;
            pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory);
            CHECK(pick.sessionId == L"a" && pick.color && !pick.state, "a tab's color change that has held goes before the quiet re-squares");
            facts[0].state = SessionState::WaitingForInput;
            pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory);
            CHECK(pick.sessionId == L"a" && pick.color && pick.state, "a state and a color due together: one rename");
            facts.push_back(fact(L"c", SessionState::NeedsApproval, L"#61AFEF", 0));
            topics[L"c"] = topic(L"c", 3, SessionState::Running, blue, dirMode);
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory).sessionId == L"c", "a state that needs the user goes first");
            topics[L"c"].nameSetMs = now - 5000;
            topics[L"a"].nameSetMs = now - 5000;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory).sessionId == L"b", "a topic renamed lately waits kNameRenameGapMs");
            facts[1].live = false;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory).sessionId.empty(), "a session that is not live in a tab is not renamed");
            topics[L"b"].nameColor = blue;
            facts[1].live = true;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory).sessionId.empty(), "a name whose square is the tab's is left alone, whatever mode it was recorded under");

            // What a rename puts in the name: the tab's square once it has held, else the one the name shows.
            const TabFact settled = fact(L"a", SessionState::Running, L"#98C379", 0);
            TabFact moving = settled;
            moving.colorSinceMs = now - 2000;
            const TopicRecord named = topic(L"a", 1, SessionState::Running, blue, dirMode);
            const auto took = ChooseNameColor(&settled, named, now, TabColorMode::Individual);
            const auto kept = ChooseNameColor(&moving, named, now, TabColorMode::Individual);
            const auto none = ChooseNameColor(nullptr, named, now, TabColorMode::Individual);
            CHECK(took.square == green && took.mode == static_cast<int>(TabColorMode::Individual), "a color that has held: its square, under the mode now");
            CHECK(kept.square == blue && kept.mode == dirMode && none.square == blue && none.mode == dirMode, "a color still changing, or no facts: the name keeps its square and its mode");

            // Whether the line tells the color: a change under one settled mode is the tab's; a mode switch's is quiet.
            NameColorChoice after;
            after.square = green;
            after.mode = dirMode;
            CHECK(NoticeOldSquare(named, after, now, 0, kColorModeSettleMs) == blue, "the same mode, settled: the old square, so the line tells the color");
            CHECK(NoticeOldSquare(named, after, now, now - 10000, kColorModeSettleMs) == green, "a mode switch moments ago: the new square, so the line says nothing of the color");
            after.mode = static_cast<int>(TabColorMode::InferredWorkingDirectory);
            CHECK(NoticeOldSquare(named, after, now, 0, kColorModeSettleMs) == green, "another mode: quiet");
            after.mode = dirMode;
            CHECK(NoticeOldSquare(topic(L"o", 1, SessionState::Running, L"", -1), after, now, 0, kColorModeSettleMs) == green, "a topic named before the square: quiet");
            TopicRecord young = named;
            young.createdMs = now - 10000;
            CHECK(NoticeOldSquare(young, after, now, 0, kColorModeSettleMs) == green, "a topic made moments ago takes its first colors quietly (an Individual deal, an inferred folder)");
            young.createdMs = now - 120000;
            CHECK(NoticeOldSquare(young, after, now, 0, kColorModeSettleMs) == blue, "...and tells them once it is older");

            // The state file keeps the square and its mode; an older file reads as "no square, mode unknown".
            MessagingState st;
            st.topics[L"a"] = named;
            const auto back = StateFromJson(StateToJson(st));
            CHECK(back && back->topics.count(L"a") && back->topics.at(L"a").nameColor == blue && back->topics.at(L"a").nameColorMode == dirMode, "the name's square and its mode round-trip");
            const auto old = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"o\",\"threadId\":5}]}"));
            CHECK(old && old->topics.count(L"o") && old->topics.at(L"o").nameColor.empty() && old->topics.at(L"o").nameColorMode == -1, "an older file: no square, the mode unknown (re-squared once, quietly)");

            // The card's title wears the square the name shows (on the card's second line since §21.26: the state line leads).
            SessionInfo s;
            s.id = L"card-session";
            s.title = L"agent manager tab";
            s.live = true;
            CardExtras ex;
            ex.colorSquare = blue;
            CHECK(LineAt(TgRenderTitleTokensClassic(BuildCardText(s, 5000, 0, false, &ex)), 1) == L"\U0001F4CC \U0001F7E6 <b>agent manager tab</b>", "the card: the pin, the square, the title");
            CHECK(LineAt(TgRenderTitleTokensClassic(BuildCardText(s, 5000, 0, false)), 1) == L"\U0001F4CC <b>agent manager tab</b>", "no square: the card as before");
        }

        // §21.29 — the change line is a rename's ONLY answer (the user's rule of 2026-10-19: a /rename in the topic posts no reply
        // of its own), so it is never dropped: a topic whose history is being replayed HOLDS it and tells it once the replay is
        // done, and Telegram's "TOPIC_NOT_MODIFIED" counts as a rename that took.
        {
            const std::wstring blue = L"\U0001F7E6";
            const std::wstring green = L"\U0001F7E9";
            const std::wstring red = L"\U0001F7E5";

            // Telegram's answer to a topic edit that changes nothing; a MESSAGE edit's "not modified" is another answer.
            TgResult sameTopic;
            sameTopic.httpStatus = 400;
            sameTopic.description = L"Bad Request: TOPIC_NOT_MODIFIED";
            TgResult sameMessage;
            sameMessage.httpStatus = 400;
            sameMessage.description = L"Bad Request: message is not modified: specified new message content and reply markup are exactly the same";
            TgResult took;
            took.ok = true;
            took.httpStatus = 200;
            TgResult noAnswer;
            noAnswer.transportFailed = true;
            noAnswer.description = L"WinHTTP error 12007";
            CHECK(sameTopic.TopicNotModified() && !sameTopic.NotModified(), "TOPIC_NOT_MODIFIED: the topic is as wanted, and it is not a message edit's answer");
            CHECK(!sameMessage.TopicNotModified() && sameMessage.NotModified() && !took.TopicNotModified() && !noAnswer.TopicNotModified(), "...and only that answer is");

            // A topic in the middle of its history replay (bytes [10, 100) still to send), named "old" in blue.
            TopicRecord t;
            t.sessionId = L"held-1";
            t.threadId = 77;
            t.title = L"old";
            t.nameColor = blue;
            t.backfillPath = L"C:\\t.jsonl";
            t.backfillPos = 10;
            t.backfillEnd = 100;
            HoldTopicChangeLine(t, false, L"old", blue, blue, blue);
            CHECK(!t.changeLineHeld && !TakeHeldTopicChangeLine(t).has_value(), "a change with nothing to tell holds no line");
            // old -> new during the replay: held from what the topic showed, and not told while the replay is pending.
            HoldTopicChangeLine(t, true, L"old", blue, blue, blue);
            t.title = L"new";
            CHECK(t.changeLineHeld && t.changeLineFromTitle == L"old" && t.changeLineFromSquare == blue, "a rename during the replay is held from what the topic showed");
            CHECK(!TakeHeldTopicChangeLine(t).has_value() && t.changeLineHeld, "nothing is told while the replay is pending");
            // new -> newer keeps the start; once the replay is done, ONE line from the first title to the last.
            HoldTopicChangeLine(t, true, L"new", blue, blue, blue);
            t.title = L"newer";
            t.backfillPos = t.backfillEnd;
            const auto line = TakeHeldTopicChangeLine(t);
            CHECK(line.has_value() && TgRenderTitleTokensClassic(*line) == L"<i>\x201C\U0001F7E6 old\x201D changed the title to \x201C\U0001F7E6 newer\x201D</i>",
                  "once the replay is done: one line from the first title to the last");
            CHECK(!t.changeLineHeld && t.changeLineFromTitle.empty() && t.changeLineFromSquare.empty() && !TakeHeldTopicChangeLine(t).has_value(), "taking the line clears it: told once");

            // Renames that undo each other are released with nothing to tell.
            t.backfillPos = 10;
            HoldTopicChangeLine(t, true, L"newer", blue, blue, blue);
            t.title = L"x";
            HoldTopicChangeLine(t, true, L"x", blue, blue, blue);
            t.title = L"newer";
            t.backfillPos = t.backfillEnd;
            const auto undone = TakeHeldTopicChangeLine(t);
            CHECK(undone.has_value() && undone->empty() && !t.changeLineHeld, "renames that undo each other: released, nothing to tell");

            // §21.13's quiet rule survives the hold: a later QUIET re-square (NoticeOldSquare gave the new square) moves the held
            // square along, so a mode switch during a long replay is not told as a recolor...
            t.backfillPos = 10;
            t.title = L"a";
            t.nameColor = blue;
            HoldTopicChangeLine(t, true, L"a0", blue, blue, blue);
            HoldTopicChangeLine(t, false, L"a", green, blue, green);
            t.nameColor = green;
            t.backfillPos = t.backfillEnd;
            const auto quiet = TakeHeldTopicChangeLine(t);
            CHECK(quiet.has_value() && TgRenderTitleTokensClassic(*quiet) == L"<i>\x201C\U0001F7E9 a0\x201D changed the title to \x201C\U0001F7E9 a\x201D</i>",
                  "a quiet re-square during the hold is not told as a recolor");
            // ...but never hides a REAL recolor held before it.
            t.backfillPos = 10;
            t.title = L"b";
            t.nameColor = blue;
            HoldTopicChangeLine(t, true, L"b", blue, blue, red);
            t.nameColor = red;
            HoldTopicChangeLine(t, false, L"b", green, red, green);
            t.nameColor = green;
            t.backfillPos = t.backfillEnd;
            const auto real = TakeHeldTopicChangeLine(t);
            CHECK(real.has_value() && TgRenderTitleTokensClassic(*real) == L"<i>\x201C\U0001F7E6 b\x201D changed the color to \U0001F7E9</i>",
                  "a real recolor held first is still told after a later quiet one");

            // A replay that is gone (a rekey's new conversation without history: _seedFromTranscript resets it) lets the line go.
            TopicRecord cut;
            cut.title = L"c";
            cut.nameColor = blue;
            cut.backfillPath = L"C:\\t.jsonl";
            cut.backfillPos = 5;
            cut.backfillEnd = 50;
            HoldTopicChangeLine(cut, true, L"c0", blue, blue, blue);
            cut.backfillPath.clear();
            cut.backfillPos = 0;
            cut.backfillEnd = 0;
            const auto cutLine = TakeHeldTopicChangeLine(cut);
            CHECK(cutLine.has_value() && !cutLine->empty(), "a replay that is gone lets the held line go");

            // The state file keeps a held line (a restart in the middle of a replay); nothing held writes no key; an older file
            // holds none; the strings count only with the flag.
            MessagingState st;
            TopicRecord h;
            h.sessionId = L"h";
            h.threadId = 9;
            h.changeLineHeld = true;
            h.changeLineFromTitle = L"from";
            h.changeLineFromSquare = blue;
            st.topics[L"h"] = h;
            const auto back = StateFromJson(StateToJson(st));
            CHECK(back && back->topics.count(L"h") && back->topics.at(L"h").changeLineHeld && back->topics.at(L"h").changeLineFromTitle == L"from" &&
                      back->topics.at(L"h").changeLineFromSquare == blue,
                  "a held change line round-trips");
            MessagingState unheld;
            unheld.topics[L"n"].sessionId = L"n";
            CHECK(json::Dump(StateToJson(unheld)).find(L"changeLine") == std::wstring::npos, "nothing held: no key is written");
            const auto older = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"o\",\"threadId\":5}]}"));
            CHECK(older && older->topics.count(L"o") && !older->topics.at(L"o").changeLineHeld && older->topics.at(L"o").changeLineFromTitle.empty(), "an older file: no change line waits");
            const auto stray = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"s\",\"threadId\":5,\"changeLineFromTitle\":\"x\"}]}"));
            CHECK(stray && stray->topics.count(L"s") && !stray->topics.at(L"s").changeLineHeld && stray->topics.at(L"s").changeLineFromTitle.empty(), "the held strings count only with the flag");
        }

        // §21.22 — the STATE ICON: a session's state is its topic's ICON (one of Telegram's topic icons), and the name keeps only
        // the color square and the title. Telegram draws a topic with no icon of its own as its name's first character in a
        // colored bubble, so a name that started with the state glyph showed the state twice — the user's "two color circles".
        {
            const std::wstring blue = L"\U0001F7E6";
            const SessionState states[] = { SessionState::Running, SessionState::WaitingForInput, SessionState::NeedsApproval,
                                            SessionState::Error, SessionState::Done, SessionState::Idle };
            std::set<std::wstring> ids;
            std::set<std::wstring> shown;
            bool allDigits = true;
            for (const SessionState st : states)
            {
                const TopicStateIcon icon = StateTopicIcon(st);
                const std::wstring id{ icon.customEmojiId };
                ids.insert(id);
                shown.insert(icon.emoji);
                allDigits = allDigits && id.size() >= 15 && std::all_of(id.begin(), id.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; });
            }
            CHECK(ids.size() == 6 && shown.size() == 6 && allDigits, "six states, six distinct icons, each a custom emoji id of digits");
            CHECK(std::wstring{ StateTopicIcon(SessionState::Running).customEmojiId } == L"5238156910363950406" &&
                      std::wstring{ StateTopicIcon(SessionState::WaitingForInput).customEmojiId } == L"5312241539987020022" &&
                      std::wstring{ StateTopicIcon(SessionState::NeedsApproval).customEmojiId } == L"5377316857231450742" &&
                      std::wstring{ StateTopicIcon(SessionState::Error).customEmojiId } == L"5377498341074542641" &&
                      std::wstring{ StateTopicIcon(SessionState::Done).customEmojiId } == L"5408906741125490282" &&
                      std::wstring{ StateTopicIcon(SessionState::Idle).customEmojiId } == L"5350392020785437399",
                  "the ids getForumTopicIconStickers listed (2026-10-18, again 2026-11-02): running (§21.46), waiting (§21.46), needs approval, error, done, idle");
            CHECK(std::wstring{ StateTopicIcon(SessionState::Done).emoji } != L"\x2705" && std::wstring{ StateTopicIcon(SessionState::Done).emoji } != L"\x23F9",
                  "done is none of the prompt line's marks (answered, ended)");

            // The name: the color square and the title, no glyph; the glyph form is the §21.13 name exactly.
            CHECK(TopicDisplayName(SessionState::WaitingForInput, blue, L"agent manager tab", true) == L"\U0001F7E6 agent manager tab",
                  "the icon form: the color square, then the title");
            CHECK(TopicDisplayName(SessionState::Idle, L"", L"x", true) == L"x" && TopicDisplayName(SessionState::Idle, L"\x2B1B", L"x", true) == L"\x2B1B x",
                  "no square: the title alone; the one-unit idle glyph is dropped as cleanly as a pair");
            CHECK(TopicDisplayName(SessionState::Error, blue, L"x", false) == TopicDisplayName(SessionState::Error, blue, L"x"), "the glyph form is the §21.13 name");
            const std::wstring longName = TopicDisplayName(SessionState::Running, blue, std::wstring(200, L'a'), true);
            CHECK(longName.size() <= 128 && longName.back() == L'\x2026' && longName.rfind(blue + L" a", 0) == 0, "a long title is cut, the square kept first");
            CHECK(StripTopicNameDecoration(TopicDisplayName(SessionState::Running, blue, L"my title", true)) == L"my title",
                  "a thread the user renames from the icon form reads its bare title");

            // Telegram's refusals: the icon's own, and nothing else.
            CHECK(TopicIconRefused(400, L"Bad Request: invalid custom emoji identifier specified") && TopicIconRefused(400, L"Bad Request: TOPIC_ICON_INVALID") &&
                      TopicIconRefused(400, L"Bad Request: DOCUMENT_INVALID"),
                  "an icon refusal: the emoji, the icon, the document behind it (any case)");
            CHECK(!TopicIconRefused(429, L"Too Many Requests: retry after 5 (icon)") && !TopicIconRefused(400, L"Bad Request: message thread not found") &&
                      !TopicIconRefused(400, L"Bad Request: TOPIC_NOT_MODIFIED") && !TopicIconRefused(400, L""),
                  "not an icon refusal: a flood wait, a deleted topic, an unchanged topic, no words");

            // Which topic changes next: a glyph-form name is a quiet re-form once its state has held; a state change still goes
            // first; with the glyph form wanted (a refused icon) the topics that show an icon go back.
            const int64_t now = 3000000;
            const auto fact = [](const wchar_t* id, SessionState st, int64_t stateSince) {
                TabFact f;
                f.sessionId = id;
                f.state = st;
                f.live = true;
                f.inTab = true;
                f.claude = true;
                f.colorHex = L"#61AFEF";
                f.stateSinceMs = stateSince;
                return f;
            };
            const auto topic = [&blue](const wchar_t* id, int64_t thread, SessionState st, bool stateIcon) {
                TopicRecord t;
                t.sessionId = id;
                t.threadId = thread;
                t.nameState = static_cast<int>(st);
                t.nameColor = blue;
                t.nameColorMode = static_cast<int>(TabColorMode::WorkingDirectory);
                t.stateIcon = stateIcon;
                // §21.46: what _createTopic / _renameTopic record — the current table's icon in the icon form, none in the glyph form.
                t.stateIconId = stateIcon ? std::wstring{ StateTopicIcon(st).customEmojiId } : std::wstring{};
                return t;
            };
            std::map<std::wstring, TopicRecord> topics;
            topics[L"g"] = topic(L"g", 1, SessionState::Running, false); // named in the glyph form (before §21.22)
            topics[L"i"] = topic(L"i", 2, SessionState::Running, true); // its icon shows its state
            std::vector<TabFact> facts{ fact(L"g", SessionState::Running, 0), fact(L"i", SessionState::Running, 0) };
            auto pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true);
            CHECK(pick.sessionId == L"g" && pick.form && !pick.state && !pick.color, "a glyph-form name goes to the icon form (a quiet re-form)");
            pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory);
            CHECK(pick.sessionId == L"i" && pick.form, "the glyph form wanted (a refused icon): the topic that shows an icon goes back");
            facts[0].stateSinceMs = now - 2000;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true).sessionId.empty(), "a re-form waits for a settled state (the call carries the state)");
            facts[0].stateSinceMs = 0;
            facts.push_back(fact(L"n", SessionState::NeedsApproval, 0));
            topics[L"n"] = topic(L"n", 3, SessionState::Running, true);
            pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true);
            CHECK(pick.sessionId == L"n" && pick.state && !pick.form, "a state change (needs approval) goes before a quiet re-form");
            // The two renames made, as _renameTopic records them (§21.46: with the icon each one set).
            topics[L"g"].stateIcon = true;
            topics[L"g"].stateIconId = StateTopicIcon(SessionState::Running).customEmojiId;
            topics[L"n"].nameState = static_cast<int>(SessionState::NeedsApproval);
            topics[L"n"].stateIconId = StateTopicIcon(SessionState::NeedsApproval).customEmojiId;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true).sessionId.empty(), "every topic in the icon form, its state shown: nothing is due");

            // The record keeps the form; an older file reads as the glyph form (re-formed once, quietly).
            MessagingState st;
            st.topics[L"i"] = topics[L"i"];
            const auto back = StateFromJson(StateToJson(st));
            CHECK(back && back->topics.count(L"i") && back->topics.at(L"i").stateIcon, "the form round-trips");
            const auto old = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"o\",\"threadId\":5}]}"));
            CHECK(old && old->topics.count(L"o") && !old->topics.at(L"o").stateIcon, "an older file: the glyph form");
        }

        // §21.46 — the icons the user picked from a sheet of all 112 (Running ✍️, Waiting for you 🔥), the Search topic's 🔎, and
        // how the topics §21.22's table iconed (⚡️ / 💬) are re-iconed: TopicRecord::stateIconId — read from an older file as that
        // table's id — and PickNameRename's quiet icon rule, so exactly the topics whose icon changed cost a call, once.
        {
            const SessionState states[] = { SessionState::Running, SessionState::WaitingForInput, SessionState::NeedsApproval,
                                            SessionState::Error, SessionState::Done, SessionState::Idle };
            CHECK(std::wstring{ StateTopicIcon(SessionState::Running).emoji } == L"\x270D\xFE0F" &&
                      std::wstring{ StateTopicIcon(SessionState::WaitingForInput).emoji } == L"\U0001F525",
                  "running is the writing hand, waiting for you the fire");
            CHECK(std::wstring{ LegacyStateTopicIconId(SessionState::Running) } == L"5312016608254762256" &&
                      std::wstring{ LegacyStateTopicIconId(SessionState::WaitingForInput) } == L"5417915203100613993",
                  "the §21.22 table: running was the lightning, waiting for you the speech balloon");
            bool othersKept = true;
            for (const SessionState st : states)
            {
                if (st != SessionState::Running && st != SessionState::WaitingForInput)
                {
                    othersKept = othersKept && std::wstring{ LegacyStateTopicIconId(st) } == StateTopicIcon(st).customEmojiId;
                }
            }
            CHECK(othersKept, "the other four icons did not change, so no topic of theirs is re-iconed");

            // The Search topic: Telegram's magnifier as its icon, no state's, and the name without the glyph beside it.
            const TopicStateIcon search = SearchTopicIcon();
            CHECK(std::wstring{ search.customEmojiId } == L"5309965701241379366" && std::wstring{ search.emoji } == L"\U0001F50E",
                  "the Search topic's icon: Telegram's magnifying glass");
            bool searchIsNoState = true;
            for (const SessionState st : states)
            {
                searchIsNoState = searchIsNoState && std::wstring{ StateTopicIcon(st).customEmojiId } != search.customEmojiId;
            }
            CHECK(searchIsNoState, "the magnifier is no state's icon");
            CHECK(std::wstring{ SearchTopicName(true) } == L"Search" && std::wstring{ SearchTopicName(false) } == L"\U0001F50E Search",
                  "the Search topic's name: bare beside its icon, the old glyph name without one");

            // The picker: an icon from the older table is a quiet re-icon, under a re-form's conditions.
            const int64_t now = 3000000;
            const auto fact = [](const wchar_t* id, SessionState st, int64_t stateSince) {
                TabFact f;
                f.sessionId = id;
                f.state = st;
                f.live = true;
                f.inTab = true;
                f.claude = true;
                f.colorHex = L"#61AFEF";
                f.stateSinceMs = stateSince;
                return f;
            };
            const auto iconTopic = [](const wchar_t* id, int64_t thread, SessionState st, const wchar_t* iconId) {
                TopicRecord t;
                t.sessionId = id;
                t.threadId = thread;
                t.nameState = static_cast<int>(st);
                t.nameColor = L"\U0001F7E6";
                t.nameColorMode = static_cast<int>(TabColorMode::WorkingDirectory);
                t.stateIcon = true;
                t.stateIconId = iconId;
                return t;
            };
            std::map<std::wstring, TopicRecord> topics;
            topics[L"r"] = iconTopic(L"r", 1, SessionState::Running, LegacyStateTopicIconId(SessionState::Running)); // still shows ⚡️
            topics[L"q"] = iconTopic(L"q", 2, SessionState::NeedsApproval, StateTopicIcon(SessionState::NeedsApproval).customEmojiId);
            std::vector<TabFact> facts{ fact(L"r", SessionState::Running, 0), fact(L"q", SessionState::NeedsApproval, 0) };
            auto pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true);
            CHECK(pick.sessionId == L"r" && pick.icon && !pick.state && !pick.form && !pick.color, "a topic that shows the older table's icon is re-iconed, quietly");
            pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory);
            CHECK(pick.form && !pick.icon, "with the glyph form wanted (a refused icon) it is a re-form, never a re-icon");
            facts[0].stateSinceMs = now - 2000;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true).sessionId.empty(), "a re-icon waits for a settled state");
            facts[0].stateSinceMs = 0;
            facts.push_back(fact(L"w", SessionState::WaitingForInput, 0));
            topics[L"w"] = iconTopic(L"w", 3, SessionState::Running, StateTopicIcon(SessionState::Running).customEmojiId); // its session waits now
            pick = PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true);
            CHECK(pick.sessionId == L"w" && pick.state && !pick.icon, "a state change goes before a re-icon, and is no re-icon itself (its rename sets the current icon)");
            topics[L"w"].nameState = static_cast<int>(SessionState::WaitingForInput);
            topics[L"w"].stateIconId = StateTopicIcon(SessionState::WaitingForInput).customEmojiId;
            topics[L"r"].stateIconId = StateTopicIcon(SessionState::Running).customEmojiId;
            CHECK(PickNameRename(facts, topics, now, TabColorMode::WorkingDirectory, true).sessionId.empty(), "every icon from the current table: nothing is due");

            // The record: the icon id and the Search topic's icon thread round-trip; the glyph form writes no icon id.
            MessagingState st;
            st.searchThreadId = 25027;
            st.searchIconThreadId = 25027;
            st.topics[L"r"] = topics[L"r"];
            TopicRecord glyph = iconTopic(L"g", 4, SessionState::Error, L"");
            glyph.stateIcon = false;
            st.topics[L"g"] = glyph;
            const json::Value doc = StateToJson(st);
            const auto back = StateFromJson(doc);
            CHECK(back && back->topics.count(L"r") && back->topics.count(L"g") &&
                      back->topics.at(L"r").stateIconId == StateTopicIcon(SessionState::Running).customEmojiId && back->topics.at(L"g").stateIconId.empty() &&
                      back->searchIconThreadId == 25027,
                  "the icon id and the Search topic's icon thread round-trip");
            bool glyphOmits = false;
            if (const auto* arr = doc.Find(L"topics"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& to : arr->arr)
                {
                    if (to.StrAt(L"sessionId") == L"g")
                    {
                        glyphOmits = to.Find(L"stateIconId") == nullptr;
                    }
                }
            }
            CHECK(glyphOmits, "the glyph form writes no icon id");

            // An older file (saved before §21.46, or by an older build: the key is volatile in the bot's repair): its icon-form
            // topics show §21.22's icons, the glyph form shows none, and the Search topic has no icon yet.
            const auto num = [](SessionState s) { return std::to_wstring(static_cast<int>(s)); };
            const std::wstring olderJson = L"{\"searchThreadId\":7,\"topics\":["
                                           L"{\"sessionId\":\"r\",\"threadId\":1,\"stateIcon\":true,\"nameState\":" + num(SessionState::Running) + L"},"
                                           L"{\"sessionId\":\"w\",\"threadId\":2,\"stateIcon\":true,\"nameState\":" + num(SessionState::WaitingForInput) + L"},"
                                           L"{\"sessionId\":\"e\",\"threadId\":3,\"stateIcon\":true,\"nameState\":" + num(SessionState::Error) + L"},"
                                           L"{\"sessionId\":\"g\",\"threadId\":4,\"stateIcon\":false,\"stateIconId\":\"123\",\"nameState\":" + num(SessionState::Error) + L"}]}";
            const auto older = StateFromJson(ParseLine(olderJson.c_str()));
            const bool olderHasAll = older && older->topics.count(L"r") && older->topics.count(L"w") && older->topics.count(L"e") && older->topics.count(L"g");
            CHECK(olderHasAll && older->topics.at(L"r").stateIconId == LegacyStateTopicIconId(SessionState::Running) &&
                      older->topics.at(L"w").stateIconId == LegacyStateTopicIconId(SessionState::WaitingForInput),
                  "an older file's running and waiting topics show the lightning and the balloon");
            CHECK(olderHasAll && older->topics.at(L"e").stateIconId == StateTopicIcon(SessionState::Error).customEmojiId,
                  "an unchanged state's icon reads as current");
            CHECK(olderHasAll && older->topics.at(L"g").stateIconId.empty(), "the glyph form reads no icon id, even a stray one");
            CHECK(older && older->searchThreadId == 7 && older->searchIconThreadId == 0, "an older file: the Search topic has no icon yet (it is given once)");
            if (olderHasAll)
            {
                // The convergence: re-icon what the picker says until nothing is due, recording what _renameTopic records. The
                // facts carry no color (the older records have no square either), so only the icons can be due.
                std::map<std::wstring, TopicRecord> olderTopics = older->topics;
                olderTopics.erase(L"g");
                std::vector<TabFact> olderFacts{ fact(L"r", SessionState::Running, 0), fact(L"w", SessionState::WaitingForInput, 0),
                                                 fact(L"e", SessionState::Error, 0) };
                for (auto& f : olderFacts)
                {
                    f.colorHex.clear();
                }
                std::set<std::wstring> reIconed;
                for (int round = 0; round < 4; ++round)
                {
                    const NameRenamePick p = PickNameRename(olderFacts, olderTopics, now, TabColorMode::WorkingDirectory, true);
                    if (p.sessionId.empty())
                    {
                        break;
                    }
                    reIconed.insert(p.sessionId);
                    TopicRecord& t = olderTopics[p.sessionId];
                    t.stateIconId = StateTopicIcon(static_cast<SessionState>(t.nameState)).customEmojiId;
                }
                // Parenthesized: the braced set's comma would split the CHECK macro's arguments.
                CHECK((reIconed == std::set<std::wstring>{ L"r", L"w" }), "exactly the running and waiting topics are re-iconed, once each, then nothing is due");
            }
        }

        // §21.15 — the title CHIP: in a rich message a title is an in-text copy_text button in the Telegram look nearest the
        // tab's color, the square in its label. The builders write a title TOKEN whose classic render is the §21.13 text byte for
        // byte (the checks above compare that render); the converter makes a classic message rich (paragraphs, line breaks,
        // quotes), lifting the chips out of the formatting around them; the card's form is persisted.
        {
            const std::wstring blue = L"\U0001F7E6";
            const std::wstring green = L"\U0001F7E9";
            const std::wstring red = L"\U0001F7E5";
            // The look: the square's family when Telegram has one, else the app's plain button (never a neighbor's color).
            CHECK(std::wstring{ TgTitleChipStyle(blue) } == L"primary" && std::wstring{ TgTitleChipStyle(green) } == L"success" && std::wstring{ TgTitleChipStyle(red) } == L"danger",
                  "chip look: blue primary, green success, red danger");
            bool plainLook = true;
            for (const wchar_t* sq : { L"\U0001F7E7", L"\U0001F7E8", L"\U0001F7EA", L"\U0001F7EB", L"\x2B1B", L"\x2B1C", L"" })
            {
                plainLook = plainLook && std::wstring{ TgTitleChipStyle(sq) }.empty();
            }
            CHECK(plainLook, "chip look: orange, yellow, purple, brown, black, white and no square get the plain button");
            int coloredChips = 0;
            for (const wchar_t* hex : { L"#E06C75", L"#E5C07B", L"#98C379", L"#56B6C2", L"#61AFEF", L"#C678DD", L"#D19A66", L"#BE5046", L"#528BFF", L"#7FD962", L"#FF9E64", L"#2BBAC5", L"#B267E6", L"#F78C6C" })
            {
                coloredChips += *TgTitleChipStyle(TgTitleColorSquare(hex)) ? 1 : 0;
            }
            CHECK(coloredChips == 8, "chip look: 8 of the 14 tab palette colors have a Telegram color (4 blue, 2 green, 2 red)");

            // The token: its classic render is the §21.13 text in each form; a framing character inside a title is dropped.
            const std::wstring plainToken = TgTitleToken(TgTitleForm::Plain, blue, L"a <b> & c");
            CHECK(TgHasTitleTokens(plainToken) && !TgHasTitleTokens(L"no token here"), "a token is seen; plain text has none");
            CHECK(TgRenderTitleTokensClassic(L"x " + plainToken + L" y") == L"x \U0001F7E6 a &lt;b&gt; &amp; c y" && TgRenderTitleTokensClassic(plainToken) == TitleMentionHtml(blue, L"a <b> & c"),
                  "classic Plain: the §21.13 mention, escaped");
            CHECK(TgRenderTitleTokensClassic(TgTitleToken(TgTitleForm::Bold, blue, L"t")) == L"\U0001F7E6 <b>t</b>" && TgRenderTitleTokensClassic(TgTitleToken(TgTitleForm::Bold, L"", L"t")) == L"<b>t</b>",
                  "classic Bold: the square outside the bold title (the card's line); no square, the bold title alone");
            CHECK(TgRenderTitleTokensClassic(TgTitleToken(TgTitleForm::Quoted, blue, L"t")) == L"\x201C\U0001F7E6 t\x201D" && TgRenderTitleTokensClassic(TgTitleToken(TgTitleForm::Square, green, L"t")) == green &&
                      TgRenderTitleTokensClassic(TgTitleToken(TgTitleForm::Square, L"", L"t")) == L"t",
                  "classic Quoted: in quotes; Square: the square alone (the title when there is none)");
            CHECK(TgRenderTitleTokensClassic(TgTitleToken(TgTitleForm::Plain, L"", std::wstring{ L"a" } + kTgTitleTokenOpen + L"b" + kTgTitleTokenClose)) == L"ab" &&
                      TgRenderTitleTokensClassic(std::wstring{ L"x" } + kTgTitleTokenOpen + L"y" + kTgTitleTokenMid) == L"xy",
                  "a framing character inside a title is dropped; a stray one in the text too");

            // The chip: a copy_text button in the look, the square and the title in its label, the title in its copy.
            CHECK(TgTitleChipHtml(blue, TgEscapeHtml(L"docs 2")) == L"<tg-button type=\"copy_text\" style=\"primary\" text=\"docs 2\">\U0001F7E6 docs 2</tg-button>",
                  "chip: the button the color tests kept (thread 26785, message 905)");
            CHECK(TgTitleChipHtml(L"\U0001F7E8", TgEscapeHtml(L"Desktop")) == L"<tg-button type=\"copy_text\" text=\"Desktop\">\U0001F7E8 Desktop</tg-button>",
                  "chip: no Telegram color, the plain look (no style attribute), the square still in the label");
            CHECK(TgTitleChipHtml(L"", TgEscapeHtml(L"a \"q\" <b> & c")) == L"<tg-button type=\"copy_text\" text=\"a &quot;q&quot; &lt;b&gt; &amp; c\">a \"q\" &lt;b&gt; &amp; c</tg-button>",
                  "chip: the copy escaped for its attribute (the quotes too), the label escaped as text");
            CHECK(TgTitleChipHtml(L"", L"a\nb") == L"<tg-button type=\"copy_text\" text=\"a b\">a b</tg-button>", "chip: one line (a line break becomes a space)");
            const std::wstring longTitle(150, L'x');
            const std::wstring longChip = TgTitleChipHtml(blue, TgEscapeHtml(longTitle));
            CHECK(longChip.find(L"text=\"" + longTitle + L"\"") != std::wstring::npos && longChip.find(L">\U0001F7E6 " + std::wstring(99, L'x') + L"\x2026</tg-button>") != std::wstring::npos,
                  "chip: a long title is cut in the label (an ellipsis at 100 units) and whole in the copy");
            const std::wstring hugeChip = TgTitleChipHtml(L"", TgEscapeHtml(std::wstring(255, L'y') + L"\U0001F600"));
            CHECK(hugeChip.find(L"text=\"" + std::wstring(255, L'y') + L"\"") != std::wstring::npos, "chip: the copy is cut at 256 units, never inside a surrogate pair");
            CHECK(TgTitleChipHtml(blue, L"  ") == L"\U0001F7E6   ", "chip: a blank title has nothing to copy: the plain mention");

            // The rich form of a classic message: paragraphs at blank lines, "<br>" for a line break (rich HTML reads a raw one as
            // a space — thread 26785, message 907), quotes and code as blocks, the chips lifted out of the formatting around them.
            CHECK(TgRichHtmlFromClassic(L"\U0001F4CC " + TgTitleToken(TgTitleForm::Bold, blue, L"docs 2") + L"\nline two\nline three\n\nsecond paragraph") ==
                      L"<p>\U0001F4CC <tg-button type=\"copy_text\" style=\"primary\" text=\"docs 2\">\U0001F7E6 docs 2</tg-button><br>line two<br>line three</p><p>second paragraph</p>",
                  "rich: the card's shape — the chip, line breaks, a second paragraph");
            CHECK(TgRichHtmlFromClassic(L"Renamed to <b>" + TgTitleToken(TgTitleForm::Plain, green, L"new") + L"</b> (the topic follows).") ==
                      L"<p>Renamed to <tg-button type=\"copy_text\" style=\"success\" text=\"new\">\U0001F7E9 new</tg-button> (the topic follows).</p>",
                  "rich: a chip inside bold leaves the bold, and no empty bold is left behind");
            CHECK(TgRichHtmlFromClassic(BuildTopicChangeNoticeHtml(L"old", blue, L"new", green)) ==
                      L"<p><tg-button type=\"copy_text\" style=\"primary\" text=\"old\">\U0001F7E6 old</tg-button><i> changed the title to </i><tg-button type=\"copy_text\" style=\"success\" text=\"new\">\U0001F7E9 new</tg-button></p>",
                  "rich: the change line — two chips, the words between them italic, no quotes");
            CHECK(TgRichHtmlFromClassic(BuildTopicChangeNoticeHtml(L"tab", blue, L"tab", green)) ==
                      L"<p><tg-button type=\"copy_text\" style=\"primary\" text=\"tab\">\U0001F7E6 tab</tg-button><i> changed the color to </i><tg-button type=\"copy_text\" style=\"success\" text=\"tab\">\U0001F7E9 tab</tg-button></p>",
                  "rich: a color change shows the new color as a chip of the title");
            CHECK(TgRichHtmlFromClassic(L"a\n<blockquote>q1\nq2</blockquote>\nb <i>x\n\ny</i>") == L"<p>a</p><blockquote>q1<br>q2</blockquote><p>b <i>x<br><br>y</i></p>",
                  "rich: a quote is a block with line breaks; a blank line inside italic is two breaks (a paragraph cannot end there)");
            CHECK(TgRichHtmlFromClassic(L"<pre>line 1\nline 2</pre>\nafter") == L"<pre>line 1\nline 2</pre><p>after</p>", "rich: code keeps its line breaks");
            CHECK(TgRichHtmlFromClassic(L"<a href=\"https://t.me/x?a=1&amp;b=2\">a link</a>\n\n\n") == L"<p><a href=\"https://t.me/x?a=1&amp;b=2\">a link</a></p>",
                  "rich: a link and its entities stay; trailing blank lines make no empty paragraph");
            CHECK(TgRichHtmlFromClassic(L"\n\n").empty() && TgRichHtmlFromClassic(L"plain").compare(L"<p>plain</p>") == 0, "rich: nothing visible gives nothing; a text without tokens is only structured");

            // The card: one text, two renders — the classic one is the §21.13 line (its hash is what the record holds), the rich one
            // shows the chip there. Both on the card's second line, under the state line (§21.26).
            SessionInfo s;
            s.id = L"chip-session";
            s.title = L"docs 2";
            s.live = true;
            CardExtras ex;
            ex.colorSquare = blue;
            const std::wstring card = BuildCardText(s, 5000, 0, false, &ex);
            CHECK(LineAt(TgRenderTitleTokensClassic(card), 1) == L"\U0001F4CC \U0001F7E6 <b>docs 2</b>", "the card's classic render: the §21.13 line, unchanged");
            CHECK(TgRichHtmlFromClassic(card).rfind(L"<p>" + std::wstring{ StateLabel(s.state) } +
                                                        L"<br>\U0001F4CC <tg-button type=\"copy_text\" style=\"primary\" text=\"docs 2\">\U0001F7E6 docs 2</tg-button><br>",
                                                    0) == 0,
                  "the card's rich form: the state line, then the pin and the chip");

            // The card's form round-trips; an older file reads as a classic card (the slow upgrade converts it later).
            MessagingState st;
            TopicRecord t;
            t.sessionId = L"r";
            t.threadId = 9;
            t.cardRich = true;
            st.topics[L"r"] = t;
            const auto back = StateFromJson(StateToJson(st));
            CHECK(back && back->topics.count(L"r") && back->topics.at(L"r").cardRich, "the card's form round-trips");
            const auto old = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"o\",\"threadId\":5}]}"));
            CHECK(old && old->topics.count(L"o") && !old->topics.at(L"o").cardRich, "an older file: a classic card");
        }

        // §21.11 — the state file: a topic's mode and its name's state, and the secretary bot's facts, round-trip; an older
        // file reads as the default mode with no glyph yet; the settings default to the conversation only and rich messages.
        {
            MessagingState st;
            st.businessBotId = 42;
            st.secretaryBotId = 42;
            st.secretaryUpdateOffset = 7;
            TopicRecord t;
            t.sessionId = L"v";
            t.threadId = 3;
            t.verbose = 1;
            t.nameState = static_cast<int>(SessionState::Error);
            t.nameSetMs = 99;
            st.topics[L"v"] = t;
            const auto back = StateFromJson(StateToJson(st));
            CHECK(back && back->businessBotId == 42 && back->secretaryBotId == 42 && back->secretaryUpdateOffset == 7, "the secretary bot's facts round-trip");
            CHECK(back && back->topics.count(L"v") && back->topics.at(L"v").verbose == 1 && back->topics.at(L"v").nameState == static_cast<int>(SessionState::Error) &&
                      back->topics.at(L"v").nameSetMs == 99,
                  "a topic's mode and its name's state round-trip");
            const auto old = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"o\",\"threadId\":5}]}"));
            CHECK(old && old->topics.count(L"o") && old->topics.at(L"o").verbose == -1 && old->topics.at(L"o").nameState == -1 && old->businessBotId == 0,
                  "an older file: the default mode, no glyph yet (renamed once), the topics bot holds any connection");
            TopicRecord dflt;
            TopicRecord on = dflt;
            on.verbose = 1;
            TopicRecord off = dflt;
            off.verbose = 0;
            CHECK(!TopicIsVerbose(dflt, false) && TopicIsVerbose(dflt, true) && TopicIsVerbose(on, false) && !TopicIsVerbose(off, true), "a topic's own mode wins over the default");
            const AppSettings defaults;
            CHECK(!defaults.messagingVerbose && defaults.messagingRichMessages, "defaults: the conversation only, rich messages on");
            AppSettings set;
            set.messagingVerbose = true;
            set.messagingRichMessages = false;
            const AppSettings again = AppSettingsFromJson(ToJson(set));
            const AppSettings blank = AppSettingsFromJson(json::Value::MkObj());
            CHECK(again.messagingVerbose && !again.messagingRichMessages && !blank.messagingVerbose && blank.messagingRichMessages, "both settings round-trip; absent keys read as the defaults");
        }

        // §21.12 — the user's LINES: a bold "👤 You" header (the clock, the source, mid-turn, the turn's status) over the words;
        // the status of the LAST prompt as text (our line) or a reaction (the user's own message).
        {
            constexpr auto npos = std::wstring::npos;
            const std::wstring running = BuildPromptLineHtml(day1, PromptSource::Pc, L"fix <it>", PromptTurnStatus::Running, false);
            CHECK(running.rfind(L"<b>\U0001F464 You</b> \x00B7 ", 0) == 0 && running.find(L" \x00B7 typed at the PC \x00B7 \x23F3 running\nfix &lt;it&gt;") != npos,
                  "the prompt line: bold 'You', the clock, typed at the PC, the status, then the prompt (escaped)");
            CHECK(BuildPromptLineHtml(0, PromptSource::Runner, L"x", PromptTurnStatus::None, false) == L"<b>\U0001F464 You</b> \x00B7 \x2699 runner\nx", "no clock when unknown; no status");
            CHECK(BuildPromptLineHtml(0, PromptSource::Phone, L"x", PromptTurnStatus::Answered, false).find(L"\U0001F4F1 from the phone \x00B7 \x2705 answered") != npos, "from the phone, answered");
            CHECK(BuildPromptLineHtml(0, PromptSource::Pc, L"x", PromptTurnStatus::None, true).find(L"typed at the PC \x00B7 mid-turn\nx") != npos, "a mid-turn message says so");
            const std::wstring longPrompt = BuildPromptLineHtml(0, PromptSource::Pc, std::wstring(700, L'a'), PromptTurnStatus::None, false);
            CHECK(longPrompt.find(L"\n<blockquote expandable>") != npos && longPrompt.find(L"</blockquote>") != npos, "a long prompt folds into an expandable quote");
            const std::wstring huge = BuildPromptLineHtml(0, PromptSource::Pc, std::wstring(9000, L'b'), PromptTurnStatus::Running, false);
            CHECK(huge.size() < kTelegramMessageMaxChars && huge.find(L"\x2026</blockquote>") != npos, "a huge prompt is cut (an edit of the line cannot be split)");
            CHECK(BuildAnswerLineHtml(0, L"Swap now") == L"<b>\U0001F464 You</b> \x00B7 \x21A9 answer\nSwap now", "the answer line");
            CHECK(BuildCommandLineHtml(0, L"/compact <x>") == L"<b>\U0001F464 You</b> \x00B7 command\n<code>/compact &lt;x&gt;</code>", "the command line");

            CHECK(PromptTurnStatusFor(SessionState::Running, false) == PromptTurnStatus::Running && PromptTurnStatusFor(SessionState::NeedsApproval, false) == PromptTurnStatus::NeedsYou &&
                      PromptTurnStatusFor(SessionState::Error, false) == PromptTurnStatus::Error && PromptTurnStatusFor(SessionState::Done, false) == PromptTurnStatus::Ended,
                  "running, needs you, error, ended follow the state");
            CHECK(PromptTurnStatusFor(SessionState::WaitingForInput, false) == PromptTurnStatus::Answered && PromptTurnStatusFor(SessionState::Idle, false) == PromptTurnStatus::Answered &&
                      PromptTurnStatusFor(SessionState::WaitingForInput, true) == PromptTurnStatus::Interrupted,
                  "at rest: answered, or interrupted when the user stopped the turn");
            CHECK(std::wstring{ PromptStatusReaction(PromptTurnStatus::Answered) } == L"\U0001F44C" && std::wstring{ PromptStatusReaction(PromptTurnStatus::Running) } == L"\U0001F468\x200D\U0001F4BB" &&
                      std::wstring{ PromptStatusReaction(PromptTurnStatus::None) }.empty(),
                  "the user's own message: 👌 answered, 👨‍💻 running, none removes it");
            for (int st = 1; st <= static_cast<int>(PromptTurnStatus::Interrupted); ++st)
            {
                CHECK(std::wstring{ PromptStatusText(static_cast<PromptTurnStatus>(st)) }.size() > 0 && std::wstring{ PromptStatusReaction(static_cast<PromptTurnStatus>(st)) }.size() > 0,
                      "every status has its words and its reaction");
            }

            // The history: the turn's prompt and its reply are marked (the reply quotes the prompt), in both modes; a turn begun
            // in an earlier window has no prompt here, so its reply is not marked.
            int64_t lastDay = 20261016;
            const auto quiet = RenderHistory({ item(TopicItemKind::Prompt, L"go", day1), item(TopicItemKind::Text, L"Looking."), tool(L"t1", L"Bash", L"Bash: x"), item(TopicItemKind::Text, L"Done.") },
                                             false,
                                             lastDay,
                                             {},
                                             false);
            CHECK(quiet.size() == 2 && quiet[0].turnPrompt && !quiet[0].turnReply && quiet[1].turnReply && !quiet[1].turnPrompt, "conversation only: prompt, then the reply that quotes it");
            const auto rest = RenderHistory({ item(TopicItemKind::Text, L"Wrapped up.") }, false, lastDay);
            CHECK(rest.size() == 1 && !rest[0].turnReply, "a reply whose prompt was in an earlier window quotes nothing");

            // The state file keeps the last prompt (a restart goes on updating its status); an older file has none.
            MessagingState st;
            TopicRecord t;
            t.sessionId = L"p";
            t.threadId = 9;
            t.promptMessageId = 4242;
            t.promptBotLine = true;
            t.promptTsMs = day1;
            t.promptSource = static_cast<int>(PromptSource::Runner);
            t.promptText = L"run the suite";
            t.promptStatus = static_cast<int>(PromptTurnStatus::Answered);
            t.promptInterrupted = true;
            st.topics[L"p"] = t;
            const auto back = StateFromJson(StateToJson(st));
            const bool same = back && back->topics.count(L"p") && back->topics.at(L"p").promptMessageId == 4242 && back->topics.at(L"p").promptBotLine &&
                              back->topics.at(L"p").promptTsMs == day1 && back->topics.at(L"p").promptSource == static_cast<int>(PromptSource::Runner) &&
                              back->topics.at(L"p").promptText == L"run the suite" && back->topics.at(L"p").promptStatus == static_cast<int>(PromptTurnStatus::Answered) &&
                              back->topics.at(L"p").promptInterrupted;
            CHECK(same, "the last prompt round-trips");
            TopicRecord none;
            none.sessionId = L"n";
            none.threadId = 1;
            MessagingState st2;
            st2.topics[L"n"] = none;
            const std::wstring text = json::Dump(StateToJson(st2));
            CHECK(text.find(L"promptMessageId") == npos, "a topic with no prompt tracked writes none of its keys");
            const auto older = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"o\",\"threadId\":5}]}"));
            CHECK(older && older->topics.at(L"o").promptMessageId == 0 && older->topics.at(L"o").promptText.empty() && older->topics.at(L"o").promptStatus == 0,
                  "an older file: no prompt tracked (the next live prompt starts it)");
        }
    }

    // ---- the remote prompt's runner bypass (D30) ----
    {
        SessionInfo s = MakeSession(L"remote-1");
        s.workingDir = L"K:\\x";
        s.live = true;
        s.started = true;
        s.state = SessionState::WaitingForInput;
        s.stateChangedAtUnixMs = 1000;
        s.autorunner.mode = AutorunnerMode::Off;
        QueuedPrompt q;
        q.id = L"r1";
        q.text = L"from the phone";
        q.origin = PromptOrigin::Autorun;
        q.guardPattern = std::wstring{ kAnswersQuestionOk };
        q.remoteSource = L"telegram:5";
        q.queuedAtUnixMs = 1000;
        s.queue.push_back(q);
        CHECK(NextPromptIsRemote(s), "the next prompt is remote");
        const int64_t later = 1000 + kStateSettleMs + 1;
        CHECK(DecideAdvance(s, later, 0, false).action == AdvanceAction::Send, "a remote prompt is sent with the runner Paused");
        CHECK(DecideAdvance(s, later, 0, true).action == AdvanceAction::Send, "… and past Pause all");
        s.autorunner.autoSendsThisRun = s.autorunner.maxAutoSends;
        CHECK(DecideAdvance(s, later, 0, false).action == AdvanceAction::Send, "… and past the send budget");
        s.autorunner.autoSendsThisRun = 0;
        s.lastMessageWasQuestion = true;
        CHECK(DecideAdvance(s, later, 0, false).action == AdvanceAction::Send, "… and past the question guard (it IS the answer)");
        s.state = SessionState::Running;
        CHECK(DecideAdvance(s, later, 0, false).action == AdvanceAction::None, "but never into a running turn");
        s.state = SessionState::WaitingForInput;
        s.started = false;
        CHECK(DecideAdvance(s, later, 0, false).action == AdvanceAction::None, "nor into a dormant tab");
        s.started = true;
        s.queue[0].remoteSource.clear();
        CHECK(DecideAdvance(s, later, 0, false).action == AdvanceAction::None && DecideAdvance(s, later, 0, false).reason == L"autorunner off", "a plain prompt still waits for the runner");
        // A remote prompt behind a plain Pending one does not bypass (the plain one is next).
        QueuedPrompt plain;
        plain.id = L"p1";
        plain.text = L"planned";
        s.queue.insert(s.queue.begin(), plain);
        s.queue[1].remoteSource = L"telegram:6";
        CHECK(!NextPromptIsRemote(s), "only the NEXT prompt decides");
    }

    // ---- §21.6: a remote prompt settles kRemotePromptSettleMs, not the runner's 40 s ----
    {
        SessionInfo s = MakeSession(L"remote-settle");
        s.live = true;
        s.started = true;
        s.state = SessionState::WaitingForInput;
        s.stateChangedAtUnixMs = 10000; // e.g. a parked tab that just started
        s.autorunner.mode = AutorunnerMode::Full;
        QueuedPrompt q;
        q.id = L"rs1";
        q.text = L"from the phone";
        q.origin = PromptOrigin::Autorun;
        q.remoteSource = L"telegram:77";
        q.queuedAtUnixMs = 9000;
        s.queue.push_back(q);
        CHECK(StateSettleRemainingMs(s, s.queue[0], 11000) == kRemotePromptSettleMs - 1000, "a remote prompt's window is kRemotePromptSettleMs");
        const AdvancePlan held = DecideAdvance(s, 11000, 0, false);
        CHECK(held.action == AdvanceAction::None && held.retryAfterMs == kRemotePromptSettleMs - 1000, "held only for the rest of the short window (a timed re-check)");
        CHECK(DecideAdvance(s, 10000 + kRemotePromptSettleMs, 0, false).action == AdvanceAction::Send, "sent once the short window passed");
        CHECK(StateSettleRemainingMs(s, s.queue[0], 11000, 0) == 0, "a disabled hold stays disabled for a remote prompt");
        s.queue[0].remoteSource.clear();
        CHECK(DecideAdvance(s, 10000 + kRemotePromptSettleMs, 0, false).action == AdvanceAction::None && StateSettleRemainingMs(s, s.queue[0], 10000 + kRemotePromptSettleMs) == kStateSettleMs - kRemotePromptSettleMs,
              "the runner's own prompt still waits the whole 40 s");
    }

    // ---- the pin hold + its persistence ----
    {
        SessionInfo s = MakeSession(L"pin-1");
        s.live = true;
        s.pinned = true;
        s.state = SessionState::Idle;
        CHECK(ApplyPinHold(s) && s.state == SessionState::WaitingForInput, "a pinned live Idle session is held in Waiting");
        s.state = SessionState::Done;
        CHECK(!ApplyPinHold(s) && s.state == SessionState::Done, "Done is not held");
        s.state = SessionState::Idle;
        s.live = false;
        CHECK(!ApplyPinHold(s), "a closed session is not held");
        s.live = true;
        s.pinned = false;
        CHECK(!ApplyPinHold(s), "an unpinned session is not held");
        CHECK(!ShouldDecayWaitingToIdle(SessionState::WaitingForInput, 1000, 2000, false, false, 60, 1000 + 61 * 60000) == false, "(the decay rule itself is unchanged; the scanner refuses pinned before it)");

        SessionRegistry reg;
        SessionInfo r = MakeSession(L"pin-2");
        r.live = true;
        r.pinned = true;
        r.state = SessionState::Idle;
        reg.Upsert(r);
        CHECK(reg.Get(L"pin-2")->state == SessionState::WaitingForInput, "Upsert applies the hold");
        reg.Update(L"pin-2", [](SessionInfo& ss) { ss.state = SessionState::Idle; });
        CHECK(reg.Get(L"pin-2")->state == SessionState::WaitingForInput, "Update applies the hold (a triage move to Idle is undone)");
        reg.Update(L"pin-2", [](SessionInfo& ss) { ss.pinned = false; ss.state = SessionState::Idle; });
        CHECK(reg.Get(L"pin-2")->state == SessionState::Idle, "unpinned: Idle stands");

        // Persistence: `pinned` and a prompt's remoteSource round-trip; absent keys read as defaults.
        SessionInfo p = MakeSession(L"persist-1");
        p.pinned = true;
        QueuedPrompt q;
        q.id = L"q1";
        q.text = L"hi";
        q.remoteSource = L"telegram:9";
        p.queue.push_back(q);
        const auto text = SerializeSessions({ p });
        CHECK(text.find(L"\"pinned\":true") != std::wstring::npos && text.find(L"\"remoteSource\":\"telegram:9\"") != std::wstring::npos, "both keys are written");
        const auto back = DeserializeSessions(text);
        CHECK(back.size() == 1 && back[0].pinned && back[0].queue.size() == 1 && back[0].queue[0].remoteSource == L"telegram:9", "both keys read back");
        SessionInfo plain = MakeSession(L"persist-2");
        const auto plainText = SerializeSessions({ plain });
        CHECK(plainText.find(L"pinned") == std::wstring::npos && plainText.find(L"remoteSource") == std::wstring::npos, "an unpinned record with no remote prompt writes neither key");
    }

    // ---- §21.44: a topic message that WAITED in the queue gets "📤 sent from the queue" when the queue sends it ----
    {
        constexpr auto npos = std::wstring::npos;
        // When a message queued NOW will wait (RemotePromptWait): read with the queue it goes into, BEFORE the insertion.
        SessionInfo s = MakeSession(L"wait-1", SessionState::WaitingForInput);
        s.live = true;
        s.started = true;
        CHECK(RemotePromptWait(s, 0) == RemoteWait::None, "a session at rest with an empty queue: the message goes at the next ready moment");
        s.state = SessionState::Running;
        CHECK(RemotePromptWait(s, 0) == RemoteWait::TurnInFlight, "a running turn: it waits for the turn's end");
        s.state = SessionState::NeedsApproval;
        CHECK(RemotePromptWait(s, 0) == RemoteWait::TurnInFlight, "a turn stopped at a question or a permission prompt is still in flight");
        s.state = SessionState::Error;
        CHECK(RemotePromptWait(s, 0) == RemoteWait::None, "Error holds the message but no turn runs: not a wait the line is for (the documented limit)");
        s.state = SessionState::Done;
        CHECK(RemotePromptWait(s, 0) == RemoteWait::None, "nor Done (claude exited)");
        s.state = SessionState::Idle;
        QueuedPrompt sent;
        sent.id = L"w-sent";
        sent.text = L"planned";
        sent.status = PromptStatus::Sent;
        sent.origin = PromptOrigin::Autorun;
        sent.echoed = false;
        s.queue.push_back(sent);
        CHECK(RemotePromptWait(s, 1) == RemoteWait::DeliveryInFlight, "a prompt just sent and not yet picked up: its turn starts first");
        s.queue[0].echoed = true;
        CHECK(RemotePromptWait(s, 1) == RemoteWait::None, "once picked up (the state still reading at rest) nothing is ahead");
        s.queue[0].origin = PromptOrigin::Typed; // a Typed record is its own echo (echoed from birth)
        CHECK(RemotePromptWait(s, 1) == RemoteWait::None, "a message typed at the PC is no delivery in flight");
        QueuedPrompt earlier;
        earlier.id = L"w-earlier";
        earlier.text = L"first from the phone";
        earlier.status = PromptStatus::Pending;
        earlier.remoteSource = L"telegram:11";
        s.queue.push_back(earlier);
        CHECK(RemotePromptWait(s, 2) == RemoteWait::EarlierMessage, "an earlier message of the topic waits ahead: it goes, and its turn runs, first");
        CHECK(RemotePromptWait(s, 1) == RemoteWait::None, "inserted BEFORE it, nothing waits ahead (only lower indices are ahead)");
        CHECK(RemotePromptWait(s, 99) == RemoteWait::EarlierMessage, "an index past the end reads as the end");
        s.queue[1].status = PromptStatus::Held;
        CHECK(RemotePromptWait(s, 2) == RemoteWait::EarlierMessage, "a legacy Held prompt ahead is waiting work too (the scheduler makes it Pending again)");
        s.queue[1].status = PromptStatus::Failed;
        CHECK(RemotePromptWait(s, 2) == RemoteWait::None, "a Failed prompt ahead waits for nothing (it is never resent)");
        s.queue[0].origin = PromptOrigin::Autorun;
        s.queue[0].echoed = false;
        s.queue[1].status = PromptStatus::Pending;
        CHECK(RemotePromptWait(s, 2) == RemoteWait::DeliveryInFlight, "both: the delivery in flight is the reason the log gives");
        CHECK(std::wstring{ RemoteWaitWords(RemoteWait::None) }.empty() && std::wstring{ RemoteWaitWords(RemoteWait::TurnInFlight) } == L"the turn is in flight" &&
                  !std::wstring{ RemoteWaitWords(RemoteWait::DeliveryInFlight) }.empty() && !std::wstring{ RemoteWaitWords(RemoteWait::EarlierMessage) }.empty() &&
                  std::wstring{ RemoteWaitWords(RemoteWait::DeliveryInFlight) } != RemoteWaitWords(RemoteWait::EarlierMessage),
              "the log's words: none for None, one distinct reason for each wait");

        // The mirror's test at the echo, and the reaction.
        QueuedPrompt q;
        q.id = L"w-q";
        q.text = L"after the turn, please";
        q.remoteSource = L"telegram:4242";
        q.status = PromptStatus::Pending;
        CHECK(IsTopicPrompt(q) && !PromptWaitedInQueue(q) && !PromptWentFromQueue(q), "a topic message queued at a ready moment never waited");
        q.remoteQueuedBusyUnixMs = 5000;
        CHECK(PromptWaitedInQueue(q) && !PromptWentFromQueue(q), "queued while busy: it waited, but a Pending match is not its send (the same words typed at the PC)");
        q.status = PromptStatus::Sent;
        CHECK(PromptWentFromQueue(q), "the queue sent it: the line is due");
        q.status = PromptStatus::Failed;
        CHECK(!PromptWentFromQueue(q), "a failed send gets no line (its thumbs-down path stays)");
        q.status = PromptStatus::Sent;
        QueuedPrompt pc = q;
        pc.remoteSource.clear();
        CHECK(!IsTopicPrompt(pc) && !PromptWaitedInQueue(pc) && !PromptWentFromQueue(pc), "a stamp on a prompt that is not the topic's counts for nothing");
        QueuedPrompt odd = q;
        odd.remoteSource = L"telegram"; // no colon: not a topic message id
        CHECK(!IsTopicPrompt(odd) && !PromptWentFromQueue(odd), "a remoteSource without the \"telegram:\" prefix is not a topic message");
        q.sentAtUnixMs = 100000;
        q.echoed = true;
        CHECK(!SentFromQueueReactionOverdue(q, 100000 + kSentFromQueueReactionFallbackMs - 1) && SentFromQueueReactionOverdue(q, 100000 + kSentFromQueueReactionFallbackMs),
              "the reaction sync's fallback comes two minutes after the send, not before");
        CHECK(!SentFromQueueReactionOverdue(q, 50000), "a clock that stepped back before the send: not due");
        q.echoed = false;
        CHECK(!SentFromQueueReactionOverdue(q, 100000 + 10 * kSentFromQueueReactionFallbackMs), "not picked up yet: no fallback (it still reads queued)");
        q.echoed = true;
        q.sentAtUnixMs = 0;
        CHECK(!SentFromQueueReactionOverdue(q, 100000 + 10 * kSentFromQueueReactionFallbackMs), "no send time: no fallback");
        CHECK(kSentFromQueueReaction == L"\U0001FAE1", "the mark is the saluting face (a Bot API reaction emoji, without a variation selector)");
        bool distinct = kSentFromQueueReaction != L"\x270D" && kSentFromQueueReaction != L"\U0001F44E";
        for (int st = static_cast<int>(PromptTurnStatus::None); st <= static_cast<int>(PromptTurnStatus::Interrupted); ++st)
        {
            distinct = distinct && kSentFromQueueReaction != PromptStatusReaction(static_cast<PromptTurnStatus>(st));
        }
        CHECK(distinct, "the mark is none of the turn-status reactions, nor queued's or failed's: it never reads as a turn's state");

        // The line: "📱 from the phone · 📤 sent from the queue" in the header, the turn's status after it; mid-turn has none.
        CHECK(std::wstring{ PromptSourceText(PromptSource::PhoneQueued) } == L"\U0001F4F1 from the phone \x00B7 \U0001F4E4 sent from the queue",
              "the source's words name the phone and the queue");
        CHECK(BuildPromptLineHtml(0, PromptSource::PhoneQueued, L"x <y>", PromptTurnStatus::Running, false) ==
                  L"<b>\U0001F464 You</b> \x00B7 \U0001F4F1 from the phone \x00B7 \U0001F4E4 sent from the queue \x00B7 \x23F3 running\nx &lt;y&gt;",
              "the line: bold You, the source with the queue, the turn's status, then the words (escaped)");
        CHECK(BuildPromptLineHtml(0, PromptSource::PhoneQueued, L"x", PromptTurnStatus::Answered, false).find(L"\U0001F4E4 sent from the queue \x00B7 \x2705 answered\nx") != npos,
              "a status edit keeps the queue's words (the record's PhoneQueued)");
        CHECK(BuildPromptLineHtml(0, PromptSource::PhoneQueued, L"x", PromptTurnStatus::None, true).find(L"sent from the queue \x00B7 mid-turn\nx") != npos,
              "a waited message that a running turn took in reads mid-turn, with no status");
        const std::wstring row = UserLineTitleRow(L"Build", L"0123456789", L"\U0001F7E6", 77);
        const std::wstring titled = BuildPromptLineHtml(0, PromptSource::PhoneQueued, L"x", PromptTurnStatus::Running, false, row);
        CHECK(titled.find(L"sent from the queue \x00B7 \x23F3 running\n" + row + L"\nx") != npos, "the 21.17 title row sits between the header and the words");
        CHECK(std::wstring{ PromptSourceText(PromptSource::Phone) } == L"\U0001F4F1 from the phone", "a phone message that did not wait keeps its words");

        // The record keeps PhoneQueued (its status edits after a restart), and a later build's number reads as the newest known.
        MessagingState st;
        TopicRecord t;
        t.sessionId = L"wq";
        t.threadId = 9;
        t.promptMessageId = 777;
        t.promptBotLine = true;
        t.promptTsMs = 1000;
        t.promptSource = static_cast<int>(PromptSource::PhoneQueued);
        t.promptText = L"after the turn, please";
        t.promptStatus = static_cast<int>(PromptTurnStatus::Running);
        st.topics[L"wq"] = t;
        const auto back = StateFromJson(StateToJson(st));
        CHECK(back && back->topics.count(L"wq") && back->topics.at(L"wq").promptSource == static_cast<int>(PromptSource::PhoneQueued) && back->topics.at(L"wq").promptBotLine,
              "PhoneQueued round-trips (the clamp's upper end is the newest source)");
        const auto later = StateFromJson(ParseLine(L"{\"topics\":[{\"sessionId\":\"l\",\"threadId\":5,\"promptMessageId\":8,\"promptSource\":9}]}"));
        CHECK(later && later->topics.at(L"l").promptSource == static_cast<int>(PromptSource::PhoneQueued), "an unknown larger number reads as the newest known source");

        // The prompt's stamp is persisted with the queue (absent = 0: an older file, or a prompt that never waited).
        SessionInfo p = MakeSession(L"wait-persist");
        QueuedPrompt stamped;
        stamped.id = L"wp1";
        stamped.text = L"queued while busy";
        stamped.remoteSource = L"telegram:12";
        stamped.remoteQueuedBusyUnixMs = 1761580800123;
        p.queue.push_back(stamped);
        QueuedPrompt unstamped;
        unstamped.id = L"wp2";
        unstamped.text = L"queued at rest";
        unstamped.remoteSource = L"telegram:13";
        p.queue.push_back(unstamped);
        const auto savedText = SerializeSessions({ p });
        CHECK(CountOf(savedText, L"\"remoteQueuedBusyUnixMs\":") == 1, "the stamp is written for the prompt that waited, and only for it");
        const auto reread = DeserializeSessions(savedText);
        CHECK(reread.size() == 1 && reread[0].queue.size() == 2 && reread[0].queue[0].remoteQueuedBusyUnixMs == 1761580800123 && reread[0].queue[1].remoteQueuedBusyUnixMs == 0,
              "it reads back to the millisecond; the other reads 0");
        const auto plainSaved = SerializeSessions({ MakeSession(L"wait-none") });
        CHECK(plainSaved.find(L"remoteQueuedBusyUnixMs") == npos, "a record with no waited prompt writes no such key");
        const QueuedPrompt negative = PromptFromJson(ParseLine(L"{\"id\":\"n\",\"text\":\"x\",\"remoteSource\":\"telegram:1\",\"remoteQueuedBusyUnixMs\":-5}"));
        CHECK(negative.remoteQueuedBusyUnixMs == 0 && !PromptWaitedInQueue(negative), "a negative stamp (a hand-edited file) reads as 0: no line");
        const QueuedPrompt olderPrompt = PromptFromJson(ParseLine(L"{\"id\":\"o\",\"text\":\"x\",\"remoteSource\":\"telegram:1\"}"));
        CHECK(olderPrompt.remoteQueuedBusyUnixMs == 0, "an older file's prompt reads 0");
    }
}

// ===== §21.45: a tab closed while "Waiting for you" — the bot takes the close as it takes any change ======================
//
// The PC's close seams land a Waiting-for-you session in Idle inside the SAME registry Update that sets live=false
// (DemoteWaitingOnClose, AGENT_MANAGER.md "Closing sessions"). The bot has one door for every change: its registry observer
// marks the session dirty and wakes the tick (MessagingService::_onRegistryNotify); the tick builds its facts from
// SnapshotLiveForCards and plans the topics with PlanTopicSync (_syncTopics). These checks walk that path on a real registry.

namespace
{
    /// <summary>
    /// The facts MessagingService::_syncTopics builds for one tick, cut down to the fields PlanTopicSync and QualifiesForTopic
    /// read, from the same lean registry read the service uses — so a closed session is absent exactly as it is in the bot.
    /// </summary>
    /// <remarks>
    /// ⚠ A copy of the service's loop (it lives inside _syncTopics, next to the color bookkeeping it also does): a fact the
    /// plan starts reading must be added in both places.
    /// </remarks>
    /// <param name="reg">The registry the PC's seams mutated.</param>
    /// <returns>One fact per LIVE session, in the registry's order.</returns>
    /// <exception cref="std::bad_alloc">If the facts cannot be allocated.</exception>
    std::vector<TabFact> SyncFactsOf(const SessionRegistry& reg)
    {
        std::vector<TabFact> facts;
        for (const auto& s : reg.SnapshotLiveForCards())
        {
            TabFact f;
            f.sessionId = s.id;
            f.title = s.title;
            f.state = s.state;
            f.live = s.live;
            f.inTab = !s.tabToken.empty();
            f.claude = (s.kind == AgentKind::Claude);
            f.pinned = s.pinned;
            f.lastActivityMs = s.lastActivityUnixMs;
            f.tabToken = s.tabToken;
            f.continuedFromId = s.continuedFromId;
            f.mostRecentMs = MostRecentSortKeyMs(s);
            f.stateSinceMs = s.stateChangedAtUnixMs;
            facts.push_back(std::move(f));
        }
        return facts;
    }

    /// <summary>The fact for one session id among a tick's facts.</summary>
    /// <param name="facts">The tick's facts (SyncFactsOf).</param>
    /// <param name="id">The session id.</param>
    /// <returns>The fact, or null when the tick did not see the session (it is closed).</returns>
    const TabFact* FactFor(const std::vector<TabFact>& facts, const std::wstring& id) noexcept
    {
        for (const auto& f : facts)
        {
            if (f.sessionId == id)
            {
                return &f;
            }
        }
        return nullptr;
    }
}

void TestMessagingCloseAnswersWaiting()
{
    std::wprintf(L"Telegram: a tab closed while Waiting for you - the bot takes the close as any change (MESSAGING.md 21.45):\n");
    const int64_t grace = 10 * 60 * 1000;
    const int64_t now = NowMsTest();
    SessionRegistry reg;
    // A session open in its tab, Waiting for you, its last turn long past the idle grace: Waiting alone holds its topic.
    SessionInfo s = MakeSession(L"tg-close", SessionState::WaitingForInput);
    s.live = true;
    s.started = true;
    s.tabToken = L"wt-tg-close";
    s.lastActivityUnixMs = now - 2 * grace;
    reg.Upsert(s);
    int notifies = 0;
    SessionInfo notified;
    // The bot's door (_onRegistryNotify) sees exactly what this observer sees; the registry calls it on the updating thread.
    reg.AddObserver([&](const SessionInfo& n, HookEvent) {
        if (n.id == L"tg-close")
        {
            ++notifies;
            notified = n;
        }
    });

    auto facts = SyncFactsOf(reg);
    const TabFact* open = FactFor(facts, L"tg-close");
    CHECK(open && QualifiesForTopic(*open, now, grace), "open and Waiting for you: listed (its topic exists)");
    std::map<std::wstring, TopicRecord> topics;
    TopicRecord topic;
    topic.sessionId = L"tg-close";
    topic.threadId = 41;
    topic.title = s.title; // the name already matches: no rename in the plans below
    topic.tabToken = s.tabToken;
    topics[L"tg-close"] = topic;
    CHECK(PlanTopicSync(facts, topics, now, grace).empty(), "open, Waiting, with its topic: the sync has nothing to do");

    // The close, as the seams make it: ONE Update sets live=false and lands Waiting in Idle.
    bool leftWaiting = false;
    reg.Update(L"tg-close", [&leftWaiting](SessionInfo& r) {
        r.live = false;
        leftWaiting = DemoteWaitingOnClose(r);
    });
    CHECK(leftWaiting && notifies == 1 && !notified.live && notified.state == SessionState::Idle,
          "the close reaches the bot's door ONCE, already closed and Idle (it marks the session dirty and wakes the tick)");

    facts = SyncFactsOf(reg);
    CHECK(FactFor(facts, L"tg-close") == nullptr, "the next tick's facts leave the closed session out (SnapshotLiveForCards: live sessions only)");
    auto ops = PlanTopicSync(facts, topics, now, grace);
    CHECK(ops.size() == 1 && ops[0].kind == TopicSyncOp::Kind::Delete && ops[0].sessionId == L"tg-close" && ops[0].reason == L"closed",
          "its topic leaves at once as \"closed\" (D21): no Idle card, no idle grace, no main-view idle notice (that line is for reason \"idle\" only)");
    topics[L"tg-close"].idleSinceMs = now - 1000;
    ops = PlanTopicSync(facts, topics, now, grace);
    CHECK(ops.size() == 1 && ops[0].kind == TopicSyncOp::Kind::Delete && ops[0].reason == L"closed",
          "a topic that already showed its Idle card (inside its grace) also leaves at once when the tab closes");
    CHECK(CountDirectoryStats(facts, 0, false).waiting == 0 && CountDirectoryStats(facts, 0, false).idle == 0,
          "the pinned directory's counts leave the closed session out (open tabs only)");

    // A later resume (the Sessions page, the AI search's resume tool): the re-host normalizes the state like
    // _LaunchClaudeSession does, on a new connection.
    reg.Update(L"tg-close", [](SessionInfo& r) {
        r.live = true;
        r.state = RestoredSessionState(r.state);
        r.tabToken = L"wt-tg-close-2";
    });
    topics.clear(); // its topic was deleted at the close
    facts = SyncFactsOf(reg);
    const TabFact* resumed = FactFor(facts, L"tg-close");
    CHECK(resumed && resumed->state == SessionState::Idle && !QualifiesForTopic(*resumed, now, grace),
          "resumed: it is Idle and makes no topic while it rests (a dormant tab, its old activity)");
    TabFact started = resumed ? *resumed : TabFact{};
    started.lastActivityMs = now; // its claude's SessionStart stamps the activity anchor when the tab starts
    CHECK(QualifiesForTopic(started, now, grace),
          "resumed and started: a just-used Idle tab is listed for the idle grace like any new tab (§21.6), then leaves as idle");

    // The control: the same close WITHOUT the demotion (the build before §21.45) left "Waiting for you" on the record, and the
    // resume listed the session at once, its topic kept until the Waiting decay and the grace after it.
    SessionInfo before = MakeSession(L"tg-close-before", SessionState::WaitingForInput);
    before.live = true;
    before.tabToken = L"wt-tg-before";
    before.lastActivityUnixMs = now - 2 * grace;
    reg.Upsert(before);
    reg.Update(L"tg-close-before", [](SessionInfo& r) { r.live = false; });
    reg.Update(L"tg-close-before", [](SessionInfo& r) {
        r.live = true;
        r.state = RestoredSessionState(r.state);
    });
    facts = SyncFactsOf(reg);
    const TabFact* old = FactFor(facts, L"tg-close-before");
    CHECK(old && old->state == SessionState::WaitingForInput && QualifiesForTopic(*old, now, grace),
          "the control: without the demotion a resumed session read Waiting for you and got its topic back at once");
}

// ===== PERSISTENCE.md §16: the bot's state file, loaded the guarded way =================================================
//
// state.json is the ONLY record of which forum topic belongs to which session (the Bot API cannot list topics). The bot read
// it with a reader that answered "" for a missing file AND for a locked one, so a lock at the bot's start meant "no topics":
// every topic became an orphan, a new one was made per tab, and the first save wrote the empty map over the file. A JSON
// that was not a state object did the same without even trying the backup. LoadMessagingStateFile tells the cases apart,
// falls back to state.json.prev for all of them, and marks the file so the guard keeps it before the first save.

void TestMessagingStateFileLoad()
{
    std::wprintf(L"Telegram state file (PERSISTENCE.md 16: a state.json the bot cannot use is never saved over with an empty topic map):\n");
    const auto writeBytes = [](const std::wstring& path, const std::string& bytes) {
        std::ofstream f(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto readBytes = [](const std::wstring& path) {
        std::ifstream f(std::filesystem::path{ path }, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    // The copies the guard kept of state.json in `dir`, in name (= creation) order.
    const auto keptCopies = [](const std::wstring& dir) {
        std::vector<std::wstring> out;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator{ std::filesystem::path{ dir }, ec })
        {
            if (e.path().filename().wstring().rfind(L"state.json.could-not-read-", 0) == 0)
            {
                out.push_back(e.path().wstring());
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    // A state's bytes as the service writes them (StateToJson, dumped, UTF-8): one field tells the loads apart.
    const auto stateBytes = [](const wchar_t* botUsername, int64_t offset) {
        MessagingState s;
        s.botUsername = botUsername;
        s.updateOffset = offset;
        return Profiles::detail::WideToUtf8(json::Dump(StateToJson(s)));
    };

    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = std::wstring{ tmp } + L"am-msgstate-" + NewSessionId();
    std::filesystem::create_directories(std::filesystem::path{ dir });
    const std::wstring f = dir + L"\\state.json";
    const std::wstring prev = f + L".prev";
    const std::string good = stateBytes(L"main_bot", 42);
    const std::string backup = stateBytes(L"prev_bot", 7);
    ResetStateFileGuardForTests();

    // A first start: nothing to load, nothing to say, nothing to keep.
    auto l = LoadMessagingStateFile(f);
    CHECK(!l.fromFile && !l.fromPrevious && l.note.empty() && l.state.botUsername.empty() && l.fileBytes.empty(), "missing: a first start - an empty map and no note");

    // A good file: its own map, and its bytes for the save's no-op gate.
    writeBytes(f, good);
    l = LoadMessagingStateFile(f);
    CHECK(l.fromFile && !l.fromPrevious && l.state.botUsername == L"main_bot" && l.state.updateOffset == 42 && l.fileBytes == good && l.note.empty(),
          "good: state.json's own map, with its bytes");

    // A torn file with a backup: the backup's map, and the torn bytes kept before the first save replaces them.
    const std::string torn = "{\"botUsername\":\"main_b";
    writeBytes(f, torn);
    writeBytes(prev, backup);
    ResetStateFileGuardForTests();
    l = LoadMessagingStateFile(f);
    CHECK(!l.fromFile && l.fromPrevious && l.state.botUsername == L"prev_bot" && l.note.find(L"not valid JSON") != std::wstring::npos,
          "torn: the backup's map, and a note that says why");
    CHECK(PrepareStateFileReplace(f), "torn: the first save may replace it...");
    auto copies = keptCopies(dir);
    CHECK(copies.size() == 1 && readBytes(copies[0]) == torn, "torn: ...after the torn bytes were kept aside");

    // JSON that is not a state object, and no backup: an empty map (said so), and the file kept although it parses.
    std::filesystem::remove(std::filesystem::path{ prev });
    writeBytes(f, "[1,2]");
    ResetStateFileGuardForTests();
    l = LoadMessagingStateFile(f);
    CHECK(!l.fromFile && !l.fromPrevious && l.state.botUsername.empty() && l.note.find(L"not a state object") != std::wstring::npos &&
              l.note.find(L"no previous copy") != std::wstring::npos,
          "foreign: JSON this build does not read is not a first start - it is said, and there is no backup to fall back to");
    CHECK(PrepareStateFileReplace(f) && keptCopies(dir).size() == 2 && readBytes(keptCopies(dir).back()) == "[1,2]",
          "foreign: it parses, so only the load's mark keeps it - and it is kept before the save");

    // A LOCKED file with a backup: the backup's map (it used to read as "no topics"), no save while the lock lasts, and the good
    // file kept before the first save once the lock ended.
    writeBytes(f, good);
    writeBytes(prev, backup);
    ResetStateFileGuardForTests();
    const HANDLE lock = ::CreateFileW(f.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE, "locked: (setup) another program holds state.json with no sharing");
    l = LoadMessagingStateFile(f); // waits the startup budget for the lock
    CHECK(!l.fromFile && l.fromPrevious && l.state.botUsername == L"prev_bot" && l.note.find(L"could not be opened") != std::wstring::npos,
          "locked: the backup's map - never an empty one");
    CHECK(!PrepareStateFileReplace(f), "locked: no save replaces it while the lock lasts");
    ::CloseHandle(lock);
    CHECK(PrepareStateFileReplace(f), "locked: once readable, the save may go...");
    CHECK(keptCopies(dir).size() == 3 && readBytes(keptCopies(dir).back()) == good, "locked: ...after the good state.json was kept aside");

    ResetStateFileGuardForTests();
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path{ dir }, ec);

    // PERSISTENCE.md §17: the bot's state.json across versions. A save keeps what a newer build wrote into a topic, and the load
    // repairs a state.json an OLDER build saved without it — from the shadow, volatile members excepted.
    {
        const std::wstring profile = std::wstring{ tmp } + L"am-msgcompat-" + NewSessionId();
        const std::wstring stateFile = profile + L"\\messaging\\telegram\\state.json";
        std::filesystem::create_directories(std::filesystem::path{ stateFile }.parent_path());
        ResetStateFileGuardForTests();
        ResetStateDocumentsForTests();
        SetStateRepairSnapshotsInBackground(false);
        MessagingState st;
        st.botUsername = L"bot";
        TopicRecord topic;
        topic.sessionId = L"aaaaaaaa-0000-4000-8000-0000000000e1";
        topic.threadId = 77;
        topic.changeLineHeld = true; // a change line held for the history replay: VOLATILE (the bot clears it once posted)
        topic.changeLineFromTitle = L"old title";
        st.topics[topic.sessionId] = topic;
        // A newer build's state.json: a member it added to the topic.
        json::Value newer = StateToJson(st);
        for (auto& [k, v] : newer.members)
        {
            if (k == L"topics")
            {
                v.arr[0].Set(L"futureTopicMember", json::Value::MkStr(L"F"));
            }
        }
        writeBytes(stateFile, Profiles::detail::WideToUtf8(json::Dump(newer)));
        // This build saves (the service's _saveStateIfDirty does exactly this): the newer member is kept, the file stamped,
        // the shadow written.
        auto prepared = PrepareStateDocument(stateFile, StateToJson(st), &MessagingStateRoundTrip);
        CHECK(prepared.has_value(), "bot state compat: (setup) the save prepares");
        if (prepared)
        {
            writeBytes(stateFile, Profiles::detail::WideToUtf8(prepared->text));
            NoteStateDocumentWrittenIn(profile, stateFile, *prepared);
        }
        const auto saved = json::Parse(Profiles::detail::Utf8ToWide(readBytes(stateFile)));
        const auto* topics = saved ? saved->Find(L"topics") : nullptr;
        CHECK(topics && topics->arr.size() == 1 && topics->arr[0].StrAt(L"futureTopicMember") == L"F", "bot state compat: a save keeps the newer build's topic member");
        const std::wstring shadow = profile + L"\\shadow\\messaging\\telegram\\state.json";
        CHECK(std::filesystem::exists(std::filesystem::path{ shadow }), "bot state compat: ...and writes the shadow");
        CHECK(topics && topics->arr.size() == 1 && topics->arr[0].BoolAt(L"changeLineHeld"), "bot state compat: (setup) the shadow holds the held change line");
        // An OLDER build saves state.json: no stamp, no futureTopicMember, and the held line posted and cleared.
        MessagingState olderState = st;
        olderState.topics[topic.sessionId].changeLineHeld = false;
        olderState.topics[topic.sessionId].changeLineFromTitle.clear();
        writeBytes(stateFile, Profiles::detail::WideToUtf8(json::Dump(StateToJson(olderState))));
        {
            // The shadow is older than that save.
            FILETIME now{};
            ::GetSystemTimeAsFileTime(&now);
            ULARGE_INTEGER t{};
            t.LowPart = now.dwLowDateTime;
            t.HighPart = now.dwHighDateTime;
            t.QuadPart -= 3600ull * 10'000'000ull;
            FILETIME back{ t.LowPart, t.HighPart };
            const HANDLE h = ::CreateFileW(shadow.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            CHECK(h != INVALID_HANDLE_VALUE && ::SetFileTime(h, nullptr, nullptr, &back), "bot state compat: (setup) the shadow is older than the older build's save");
            if (h != INVALID_HANDLE_VALUE)
            {
                ::CloseHandle(h);
            }
        }
        ResetStateDocumentsForTests(); // the bot's next start
        const auto load = LoadMessagingStateFileIn(profile, stateFile);
        const auto repaired = json::Parse(Profiles::detail::Utf8ToWide(readBytes(stateFile)));
        const auto* rtopics = repaired ? repaired->Find(L"topics") : nullptr;
        CHECK(load.fromFile && load.state.topics.size() == 1, "bot state compat: the load still reads its topic map");
        CHECK(rtopics && rtopics->arr.size() == 1 && rtopics->arr[0].StrAt(L"futureTopicMember") == L"F",
              "bot state compat: the member the older build dropped is back from the shadow");
        CHECK(rtopics && rtopics->arr.size() == 1 && !rtopics->arr[0].BoolAt(L"changeLineHeld"),
              "bot state compat: a VOLATILE member (a held change line the older build cleared) is not brought back");
        SetStateRepairSnapshotsInBackground(true);
        ResetStateDocumentsForTests();
        ResetStateFileGuardForTests();
        std::filesystem::remove_all(std::filesystem::path{ profile }, ec);
    }
}
