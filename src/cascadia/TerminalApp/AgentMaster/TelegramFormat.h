// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TelegramFormat: the PURE text half of the Telegram connector (MESSAGING.md §10.3).
//
// Everything a topic shows is text that Telegram renders in its HTML parse mode, with hard limits
// Telegram enforces (4,096 characters per message, balanced tags, only `<`, `>` and `&` escaped).
// This header turns Agentmaster's texts — Claude's Markdown replies, tool-call lines, raw screen
// text — into that HTML and splits it into messages that fit. It is header-only and pure (no I/O,
// no Win32, no WinRT), so the m5 harness pins every rule (tests_messaging.cpp) and the service
// (Messaging.cpp) is the only other includer.
//
// Why a converter of our own instead of Telegram's MarkdownV2 mode: MarkdownV2 requires escaping
// 18 punctuation characters everywhere outside code, and one missed escape makes Telegram REFUSE
// the whole message (a 400 with the offset). HTML mode fails only on unbalanced tags and bare
// `<`, which this converter never produces: it escapes first and adds tags from its own structure.
// The conversion is deliberately conservative — a Markdown feature it does not recognize comes
// through as plain (escaped) text, never as a broken tag.
//
// Since §21.11 Claude's own Markdown (replies, remarks, plans) goes out as a RICH message (Bot API
// 10.1), which Telegram renders from the Markdown itself — tables included, which HTML mode has no
// form for. TgPrepareRichMarkdown / TgChunkMarkdown / TgMdEscapeText below serve that path; the HTML
// converter stays the fallback when a rich send is refused.

#pragma once

#include <algorithm>
#include <cmath> // std::fabs / std::fmod: TgTitleColorSquare's hue (§21.13)
#include <cstdint>
#include <ctime>
#include <cwctype>
#include <string>
#include <string_view>
#include <utility> // std::pair: the rich converter's stack of open inline tags (§21.15)
#include <vector>

namespace Agentmaster::Msg
{
    // Telegram's limit for a message's text (characters). A longer text must be split (TgChunkHtml).
    inline constexpr size_t kTelegramMessageMaxChars = 4096;

    // Telegram's limit for a caption and for a `copy_text` button's text.
    inline constexpr size_t kTelegramCopyTextMaxChars = 256;

    // Telegram's six topic icon colors (createForumTopic `icon_color`), as 0xRRGGBB. Only these values
    // are accepted; a topic keeps its color for life (editForumTopic cannot change it).
    inline constexpr uint32_t kTelegramTopicColors[] = { 0x6FB9F0, 0xFFD67E, 0xCB86DB, 0x8EEE98, 0xFF93B2, 0xFB6F5F };

    /// <summary>
    /// Escapes text for Telegram's HTML parse mode. Call it on EVERY piece of text that is not a tag
    /// this header itself emits: an unescaped `<` in a reply ("a &lt;T&gt; generic") is a 400 from
    /// Telegram, and an unescaped `&` is silently mis-rendered.
    /// </summary>
    /// <param name="s">The raw text.</param>
    /// <returns>The text with `&`, `<` and `>` replaced by their entities; nothing else changed.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgEscapeHtml(std::wstring_view s)
    {
        std::wstring out;
        out.reserve(s.size() + 16);
        for (const wchar_t c : s)
        {
            switch (c)
            {
            case L'&':
                out += L"&amp;";
                break;
            case L'<':
                out += L"&lt;";
                break;
            case L'>':
                out += L"&gt;";
                break;
            default:
                out += c;
                break;
            }
        }
        return out;
    }

    /// <summary>
    /// Escapes text for an HTML attribute value this header emits (`href="…"`): the three entities of
    /// TgEscapeHtml plus the double quote, which would otherwise end the attribute early.
    /// </summary>
    /// <param name="s">The raw attribute text.</param>
    /// <returns>The escaped text.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgEscapeAttr(std::wstring_view s)
    {
        std::wstring out = TgEscapeHtml(s);
        std::wstring quoted;
        quoted.reserve(out.size() + 8);
        for (const wchar_t c : out)
        {
            if (c == L'"')
            {
                quoted += L"&quot;";
            }
            else
            {
                quoted += c;
            }
        }
        return quoted;
    }

    /// <summary>
    /// The first line of a text, trimmed and capped — what a work-log line or a queue preview shows.
    /// </summary>
    /// <param name="text">The whole text (any line breaks).</param>
    /// <param name="maxChars">The cap; a longer first line is cut here and ends with "…".</param>
    /// <returns>The first non-empty line, or "" for a blank text. Never longer than maxChars.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgFirstLine(std::wstring_view text, size_t maxChars)
    {
        size_t start = 0;
        // Skip leading blank lines: the first NON-EMPTY line is the one that says what the text is.
        while (start < text.size())
        {
            const size_t end = text.find_first_of(L"\r\n", start);
            const std::wstring_view line = text.substr(start, end == std::wstring_view::npos ? std::wstring_view::npos : end - start);
            const size_t a = line.find_first_not_of(L" \t");
            if (a != std::wstring_view::npos)
            {
                const size_t b = line.find_last_not_of(L" \t");
                std::wstring_view trimmed = line.substr(a, b - a + 1);
                if (maxChars > 0 && trimmed.size() > maxChars)
                {
                    // Cut one short of the cap so the ellipsis keeps the result within it.
                    return std::wstring{ trimmed.substr(0, maxChars > 1 ? maxChars - 1 : 0) } + L"\x2026";
                }
                return std::wstring{ trimmed };
            }
            if (end == std::wstring_view::npos)
            {
                break;
            }
            start = end + 1;
        }
        return {};
    }

    namespace detail
    {
        // The inline Markdown of one text run (no code spans inside): escaped, then `**bold**`,
        // `[text](url)` links and `~~strike~~`. Italic with `*` or `_` is deliberately NOT converted:
        // `_` is in every identifier (snake_case) and a lone `*` in prose is more often a bullet or a
        // glob than emphasis, and a wrong pair would eat the characters. Paired `**` is unambiguous.
        //   raw — the run's raw text (never contains a backtick span; the caller split those out).
        // Returns HTML with balanced <b>, <s> and <a> tags. Throws std::bad_alloc only.
        inline std::wstring InlineRun(std::wstring_view raw)
        {
            std::wstring out;
            out.reserve(raw.size() + 16);
            size_t i = 0;
            bool bold = false;
            bool strike = false;
            while (i < raw.size())
            {
                // Bold: `**` toggles, but only when the pair closes on this run (an unpaired `**` stays text).
                if (raw.compare(i, 2, L"**") == 0)
                {
                    if (!bold)
                    {
                        const size_t close = raw.find(L"**", i + 2);
                        if (close != std::wstring_view::npos && close > i + 2)
                        {
                            out += L"<b>";
                            bold = true;
                            i += 2;
                            continue;
                        }
                    }
                    else
                    {
                        out += L"</b>";
                        bold = false;
                        i += 2;
                        continue;
                    }
                }
                if (raw.compare(i, 2, L"~~") == 0)
                {
                    if (!strike)
                    {
                        const size_t close = raw.find(L"~~", i + 2);
                        if (close != std::wstring_view::npos && close > i + 2)
                        {
                            out += L"<s>";
                            strike = true;
                            i += 2;
                            continue;
                        }
                    }
                    else
                    {
                        out += L"</s>";
                        strike = false;
                        i += 2;
                        continue;
                    }
                }
                // A link: `[text](url)` with no line break inside and a scheme-looking url.
                if (raw[i] == L'[')
                {
                    const size_t closeText = raw.find(L']', i + 1);
                    if (closeText != std::wstring_view::npos && closeText + 1 < raw.size() && raw[closeText + 1] == L'(')
                    {
                        // The url's closing ')' — parentheses INSIDE the url must balance (CommonMark's rule), or a
                        // Wikipedia link like .../Jordan_King_(basketball) lost its last ')' and left a stray one after
                        // the link (seen in the §21.9 history replay). A url has no whitespace: one ends the search.
                        size_t closeUrl = std::wstring_view::npos;
                        int depth = 0;
                        for (size_t k = closeText + 2; k < raw.size(); ++k)
                        {
                            const wchar_t c = raw[k];
                            if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n')
                            {
                                break;
                            }
                            if (c == L'(')
                            {
                                ++depth;
                            }
                            else if (c == L')')
                            {
                                if (depth == 0)
                                {
                                    closeUrl = k;
                                    break;
                                }
                                --depth;
                            }
                        }
                        if (closeUrl != std::wstring_view::npos)
                        {
                            const std::wstring_view text = raw.substr(i + 1, closeText - i - 1);
                            const std::wstring_view url = raw.substr(closeText + 2, closeUrl - closeText - 2);
                            const bool isUrl = (url.rfind(L"http://", 0) == 0 || url.rfind(L"https://", 0) == 0 || url.rfind(L"tg://", 0) == 0) &&
                                               url.find_first_of(L" \t\r\n") == std::wstring_view::npos;
                            if (isUrl && !text.empty() && text.find_first_of(L"\r\n") == std::wstring_view::npos)
                            {
                                out += L"<a href=\"" + TgEscapeAttr(url) + L"\">" + TgEscapeHtml(text) + L"</a>";
                                i = closeUrl + 1;
                                continue;
                            }
                        }
                    }
                }
                // Plain character, escaped.
                switch (raw[i])
                {
                case L'&':
                    out += L"&amp;";
                    break;
                case L'<':
                    out += L"&lt;";
                    break;
                case L'>':
                    out += L"&gt;";
                    break;
                default:
                    out += raw[i];
                    break;
                }
                ++i;
            }
            // Balance: a run can end while a tag is open only when the opener was accepted without its
            // closer having been consumed (a closer inside a later code span); close it so Telegram
            // never sees an unbalanced tag.
            if (bold)
            {
                out += L"</b>";
            }
            if (strike)
            {
                out += L"</s>";
            }
            return out;
        }

        // One Markdown LINE outside a fenced block: backtick code spans become <code>, the runs between
        // them go through InlineRun. A backtick without a partner stays a literal backtick.
        //   line — the raw line.
        // Returns the HTML. Throws std::bad_alloc only.
        inline std::wstring InlineLine(std::wstring_view line)
        {
            std::wstring out;
            size_t i = 0;
            while (i < line.size())
            {
                const size_t tick = line.find(L'`', i);
                if (tick == std::wstring_view::npos)
                {
                    out += InlineRun(line.substr(i));
                    break;
                }
                // A span may be delimited by one or more backticks (`` a`b `` style); match the same count.
                size_t ticks = 0;
                while (tick + ticks < line.size() && line[tick + ticks] == L'`')
                {
                    ++ticks;
                }
                const std::wstring_view delim = line.substr(tick, ticks);
                const size_t close = line.find(delim, tick + ticks);
                if (close == std::wstring_view::npos)
                {
                    // No partner: the backticks are text.
                    out += InlineRun(line.substr(i, tick + ticks - i));
                    i = tick + ticks;
                    continue;
                }
                out += InlineRun(line.substr(i, tick - i));
                std::wstring_view code = line.substr(tick + ticks, close - tick - ticks);
                // CommonMark strips one leading and one trailing space when both are present.
                if (code.size() >= 2 && code.front() == L' ' && code.back() == L' ')
                {
                    code = code.substr(1, code.size() - 2);
                }
                out += L"<code>" + TgEscapeHtml(code) + L"</code>";
                i = close + ticks;
            }
            return out;
        }

        // Is this line a fence opener/closer (``` or ~~~, at most three leading spaces)? Returns the
        // fence characters' count (0 = not a fence) and the info string after it (the language).
        inline size_t FenceOf(std::wstring_view line, wchar_t& ch, std::wstring_view& info)
        {
            size_t i = 0;
            while (i < line.size() && i < 3 && line[i] == L' ')
            {
                ++i;
            }
            if (i >= line.size() || (line[i] != L'`' && line[i] != L'~'))
            {
                return 0;
            }
            ch = line[i];
            size_t n = 0;
            while (i + n < line.size() && line[i + n] == ch)
            {
                ++n;
            }
            if (n < 3)
            {
                return 0;
            }
            info = line.substr(i + n);
            const size_t a = info.find_first_not_of(L" \t");
            info = a == std::wstring_view::npos ? std::wstring_view{} : info.substr(a);
            const size_t b = info.find_first_of(L" \t`");
            if (b != std::wstring_view::npos)
            {
                info = info.substr(0, b);
            }
            return n;
        }
    }

    /// <summary>
    /// Converts Claude's Markdown to Telegram HTML. Fenced code blocks become `<pre><code>` (the
    /// language as `class="language-x"` when given — Telegram shows it), inline code `<code>`,
    /// `**bold**` `<b>`, `~~strike~~` `<s>`, `[text](url)` `<a>`, `# headings` bold lines, `> quotes`
    /// `<blockquote>`, and list bullets `-`/`*` the bullet "•". Everything else is escaped text.
    /// </summary>
    /// <param name="md">The Markdown text (any line breaks).</param>
    /// <returns>HTML whose tags are balanced, ready for parse_mode=HTML. Line breaks are kept as "\n".</returns>
    /// <remarks>
    /// Italic and tables are NOT converted (see detail::InlineRun). An unterminated fence runs to the
    /// end of the text and is closed there, so the result is always balanced. The result can exceed
    /// Telegram's size limit: pass it through TgChunkHtml before sending.
    /// </remarks>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgMarkdownToHtml(std::wstring_view md)
    {
        std::wstring out;
        out.reserve(md.size() + md.size() / 8 + 64);
        bool inFence = false;
        wchar_t fenceChar = L'`';
        size_t fenceLen = 0;
        bool inQuote = false;
        // Closes an open <blockquote>: the quoted lines each ended with "\n", and a line break INSIDE the
        // tag would render as an empty last line of the quote, so it moves outside.
        const auto closeQuote = [&]() {
            if (!out.empty() && out.back() == L'\n')
            {
                out.pop_back();
            }
            out += L"</blockquote>\n";
            inQuote = false;
        };
        size_t pos = 0;
        while (pos <= md.size())
        {
            const size_t nl = md.find(L'\n', pos);
            std::wstring_view line = md.substr(pos, nl == std::wstring_view::npos ? std::wstring_view::npos : nl - pos);
            if (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            const bool last = (nl == std::wstring_view::npos);

            wchar_t ch = L'`';
            std::wstring_view info;
            const size_t fence = detail::FenceOf(line, ch, info);
            if (inFence)
            {
                if (fence >= fenceLen && ch == fenceChar && info.empty())
                {
                    out += L"</code></pre>";
                    inFence = false;
                }
                else
                {
                    out += TgEscapeHtml(line);
                    out += L'\n';
                }
            }
            else if (fence)
            {
                if (inQuote)
                {
                    closeQuote();
                }
                inFence = true;
                fenceChar = ch;
                fenceLen = fence;
                out += L"<pre><code";
                if (!info.empty())
                {
                    out += L" class=\"language-" + TgEscapeAttr(info) + L"\"";
                }
                out += L">";
            }
            else
            {
                std::wstring_view body = line;
                // Block quote lines: consecutive `> ` lines share one <blockquote>.
                const size_t firstNs = body.find_first_not_of(L' ');
                const bool quoted = firstNs != std::wstring_view::npos && firstNs <= 3 && body[firstNs] == L'>';
                if (quoted)
                {
                    body = body.substr(firstNs + 1);
                    if (!body.empty() && body.front() == L' ')
                    {
                        body.remove_prefix(1);
                    }
                    if (!inQuote)
                    {
                        out += L"<blockquote>";
                        inQuote = true;
                    }
                }
                else if (inQuote)
                {
                    closeQuote();
                }
                // Heading: `#`… + space → a bold line.
                size_t hashes = 0;
                while (hashes < body.size() && hashes < 6 && body[hashes] == L'#')
                {
                    ++hashes;
                }
                if (hashes > 0 && hashes < body.size() && body[hashes] == L' ')
                {
                    std::wstring_view text = body.substr(hashes + 1);
                    out += L"<b>" + detail::InlineLine(text) + L"</b>";
                }
                else
                {
                    // List bullet: `- ` / `* ` / `+ ` after indentation → "• ".
                    const size_t ind = body.find_first_not_of(L' ');
                    if (ind != std::wstring_view::npos && ind + 1 < body.size() && (body[ind] == L'-' || body[ind] == L'*' || body[ind] == L'+') && body[ind + 1] == L' ')
                    {
                        out.append(body.substr(0, ind));
                        out += L"\x2022 ";
                        out += detail::InlineLine(body.substr(ind + 2));
                    }
                    else
                    {
                        out += detail::InlineLine(body);
                    }
                }
                if (!last)
                {
                    out += L'\n';
                }
            }
            if (last)
            {
                break;
            }
            pos = nl + 1;
        }
        if (inFence)
        {
            out += L"</code></pre>";
        }
        if (inQuote)
        {
            closeQuote();
            out.pop_back(); // the closer's own "\n": nothing follows it
        }
        return out;
    }

    namespace detail
    {
        // Splits a long HTML text at a safe point at or before `limit`: the last "\n" before it, else
        // the last space, else exactly at the limit. Never splits inside an entity ("&amp;") or a tag.
        inline size_t SafeCut(std::wstring_view s, size_t limit)
        {
            if (s.size() <= limit)
            {
                return s.size();
            }
            size_t cut = s.rfind(L'\n', limit);
            if (cut == std::wstring_view::npos || cut < limit / 2)
            {
                cut = s.rfind(L' ', limit);
            }
            if (cut == std::wstring_view::npos || cut < limit / 2)
            {
                cut = limit;
            }
            // Back out of an entity or a tag the cut landed in.
            const size_t amp = s.rfind(L'&', cut);
            if (amp != std::wstring_view::npos && s.find(L';', amp) >= cut && cut - amp < 8)
            {
                cut = amp;
            }
            const size_t lt = s.rfind(L'<', cut);
            if (lt != std::wstring_view::npos)
            {
                const size_t gt = s.find(L'>', lt);
                if (gt == std::wstring_view::npos || gt >= cut)
                {
                    cut = lt;
                }
            }
            return cut == 0 ? limit : cut;
        }
    }

    /// <summary>
    /// Splits HTML (TgMarkdownToHtml's output, or escaped text wrapped in `<pre>`) into messages
    /// that fit Telegram's limit. A `<pre>` block is split at line breaks and re-opened in the next
    /// chunk; anything else is split at paragraph, then line, then word boundaries.
    /// </summary>
    /// <param name="html">The HTML to split.</param>
    /// <param name="limit">The per-message limit (kTelegramMessageMaxChars by default).</param>
    /// <returns>At least one chunk (an empty text yields one empty chunk); every chunk has balanced
    /// `<pre>`/`<code>` tags and is within the limit, except a single unbreakable token longer than it.</returns>
    /// <remarks>
    /// Only `<pre>`/`<code>` are tracked across chunks: the other inline tags this header emits are
    /// line-local (InlineRun balances them per run), and a cut never lands inside a tag or an entity
    /// (detail::SafeCut). A chunk opened with `<pre><code>` is closed before the cut and re-opened after,
    /// so the code's language class is lost from the second chunk on (cosmetic).
    /// </remarks>
    /// <exception cref="std::bad_alloc">If the chunks cannot be allocated.</exception>
    inline std::vector<std::wstring> TgChunkHtml(std::wstring_view html, size_t limit = kTelegramMessageMaxChars)
    {
        std::vector<std::wstring> chunks;
        if (html.size() <= limit)
        {
            chunks.emplace_back(html);
            return chunks;
        }
        constexpr std::wstring_view kPreOpen = L"<pre><code";
        constexpr std::wstring_view kPreClose = L"</code></pre>";
        constexpr std::wstring_view kReopen = L"<pre><code>";
        const size_t reserve = kPreClose.size() + 1;
        std::wstring_view rest = html;
        bool inPre = false;
        while (!rest.empty())
        {
            size_t budget = limit - (inPre ? reserve + kReopen.size() : reserve);
            if (budget < 64)
            {
                budget = 64;
            }
            // Where a <pre> opens or closes inside the window decides the tracking after the cut.
            size_t cut = detail::SafeCut(rest, budget);
            std::wstring piece{ rest.substr(0, cut) };
            // Track pre state through the piece.
            bool preAfter = inPre;
            {
                size_t p = 0;
                for (;;)
                {
                    const size_t o = piece.find(kPreOpen, p);
                    const size_t c = piece.find(kPreClose, p);
                    if (o == std::wstring::npos && c == std::wstring::npos)
                    {
                        break;
                    }
                    if (c != std::wstring::npos && (o == std::wstring::npos || c < o))
                    {
                        preAfter = false;
                        p = c + kPreClose.size();
                    }
                    else
                    {
                        preAfter = true;
                        p = o + kPreOpen.size();
                    }
                }
            }
            std::wstring chunk;
            if (inPre)
            {
                chunk += kReopen;
            }
            chunk += piece;
            rest.remove_prefix(cut);
            // Swallow the line break the cut landed on, so chunks do not start with a blank line.
            if (!rest.empty() && rest.front() == L'\n')
            {
                rest.remove_prefix(1);
            }
            if (preAfter && !rest.empty())
            {
                chunk += kPreClose;
            }
            inPre = preAfter;
            chunks.push_back(std::move(chunk));
        }
        return chunks;
    }

    // ===== The user's own words, WHOLE across messages (MESSAGING.md §21.30 "Your words in full", §21.43) ====================
    //
    // A text the user wrote or said — an answer to Claude's question, a note, a reply, a voice note's transcript — is shown
    // whole. The user's report of 2026-12-21: a 67-second voice note answered a question card, and the card showed its first
    // 300 of 648 characters ("it's shrunk. It's cutting in the end and I don't want it to cut"). When the words do not fit
    // one message, they go on in the next one, and no character is left out.
    //
    // TgChunkHtml cannot do that for styled text: it carries only <pre>/<code> across a cut, so a <b> or <i> that spans the
    // cut leaves both messages unbalanced, and Telegram refuses an unbalanced message with a 400. These helpers keep the
    // words as LINES of one style each, so every rendered line is a balanced fragment. A line too long for the room left
    // is split at a word boundary into two balanced pieces of the same style.

    /// <summary>How a line of the user's words is drawn (TgRenderWordsLine).</summary>
    enum class TgWordsStyle
    {
        Plain, // the words escaped, no tag
        Bold, // <b>…</b>: an answer, as the question card has always drawn it
        Italic, // <i>…</i>: a note, the open card's own answer, a voice note's echo
    };

    /// <summary>
    /// One LINE of the user's words: a LEAD that is already Telegram HTML and is never split (a label such as "📝 " or
    /// "Layout → "), then that line's words as plain text in one style. TgWordsLinesOf makes these from a text.
    /// </summary>
    /// <remarks>
    /// The lead is the caller's own balanced HTML and is measured as it stands. Never put the user's words in the lead:
    /// only `text` is escaped, and only `text` may be split.
    /// </remarks>
    struct TgWordsLine
    {
        std::wstring lead; // Telegram HTML, balanced; it goes whole with the line's first piece ("" = none)
        std::wstring text; // plain text without a line break; "" = the lead alone, or a blank line of the user's own
        TgWordsStyle style{ TgWordsStyle::Plain };
    };

    namespace detail
    {
        /// <summary>The tags that wrap a line's words in a style ("" for Plain).</summary>
        /// <param name="style">The style.</param>
        /// <param name="openTag">Receives the opening tag.</param>
        /// <param name="closeTag">Receives the closing tag.</param>
        inline void TgWordsTags(TgWordsStyle style, std::wstring_view& openTag, std::wstring_view& closeTag) noexcept
        {
            switch (style)
            {
            case TgWordsStyle::Bold:
                openTag = L"<b>";
                closeTag = L"</b>";
                return;
            case TgWordsStyle::Italic:
                openTag = L"<i>";
                closeTag = L"</i>";
                return;
            case TgWordsStyle::Plain:
            default:
                openTag = {};
                closeTag = {};
                return;
            }
        }

        /// <summary>How many characters one UTF-16 unit takes once TgEscapeHtml escaped it ("&amp;" 5, "&lt;" / "&gt;" 4).</summary>
        /// <param name="c">The unit.</param>
        /// <returns>Its escaped width.</returns>
        inline size_t TgEscapedWidth(wchar_t c) noexcept
        {
            switch (c)
            {
            case L'&':
                return 5;
            case L'<':
            case L'>':
                return 4;
            default:
                return 1;
            }
        }

        /// <summary>
        /// How many units of a line's words can go on the room left so that the piece (the lead, the tags, the escaped head)
        /// fits in it. The cut never falls between the halves of a surrogate pair. It comes right after the last space when
        /// that keeps more than half of what fits; otherwise it comes where the room ends, inside a long token such as a URL.
        /// The space stays at the end of the head, so no character is lost.
        /// </summary>
        /// <param name="line">The line, its lead included (the lead goes with the head).</param>
        /// <param name="avail">The room left on the page, in characters.</param>
        /// <returns>The head's length in units of `line.text`; 0 when not even one character fits beside the lead and the tags
        /// (or the line has no words to split).</returns>
        inline size_t TgWordsHeadThatFits(const TgWordsLine& line, size_t avail) noexcept
        {
            std::wstring_view openTag;
            std::wstring_view closeTag;
            TgWordsTags(line.style, openTag, closeTag);
            const size_t fixed = line.lead.size() + openTag.size() + closeTag.size();
            if (line.text.empty() || avail <= fixed)
            {
                return 0;
            }
            const size_t budget = avail - fixed;
            size_t k = 0;
            size_t width = 0;
            while (k < line.text.size())
            {
                const size_t w = TgEscapedWidth(line.text[k]);
                if (width + w > budget)
                {
                    break;
                }
                width += w;
                ++k;
            }
            // Never end on the high half of a pair whose low half stays behind: either half alone is not a character.
            if (k > 0 && k < line.text.size() && line.text[k - 1] >= 0xD800 && line.text[k - 1] <= 0xDBFF && line.text[k] >= 0xDC00 && line.text[k] <= 0xDFFF)
            {
                --k;
            }
            if (k == 0 || k >= line.text.size())
            {
                return k;
            }
            // A word boundary near the end of what fits: the head ends with that space. The search goes no further back than
            // half of what fits, so a long token is cut where the room ends instead of leaving most of the page empty.
            for (size_t s = k; s > k / 2 + 1; --s)
            {
                if (line.text[s - 1] == L' ')
                {
                    return s;
                }
            }
            return k;
        }
    }

    /// <summary>
    /// A text as TgWordsLines: one line per line of the text, the first carrying `lead`. CR LF and a lone CR count as line
    /// breaks. Blanks and line breaks at the very end are dropped, because they show nothing. An empty text gives the lead
    /// alone, or no line at all when the lead is empty too.
    /// </summary>
    /// <param name="lead">The first line's lead (Telegram HTML, balanced; "" = none).</param>
    /// <param name="text">The user's words (plain text).</param>
    /// <param name="style">The words' style.</param>
    /// <returns>The lines.</returns>
    /// <exception cref="std::bad_alloc">If the lines cannot be allocated.</exception>
    inline std::vector<TgWordsLine> TgWordsLinesOf(std::wstring_view lead, std::wstring_view text, TgWordsStyle style)
    {
        std::vector<TgWordsLine> lines;
        size_t end = text.size();
        while (end > 0 && (text[end - 1] == L' ' || text[end - 1] == L'\t' || text[end - 1] == L'\n' || text[end - 1] == L'\r'))
        {
            --end;
        }
        const std::wstring_view words = text.substr(0, end);
        if (words.empty())
        {
            if (!lead.empty())
            {
                lines.push_back(TgWordsLine{ std::wstring{ lead }, std::wstring{}, style });
            }
            return lines;
        }
        size_t pos = 0;
        for (;;)
        {
            const size_t br = words.find_first_of(L"\r\n", pos);
            const std::wstring_view part = words.substr(pos, br == std::wstring_view::npos ? std::wstring_view::npos : br - pos);
            lines.push_back(TgWordsLine{ lines.empty() ? std::wstring{ lead } : std::wstring{}, std::wstring{ part }, style });
            if (br == std::wstring_view::npos)
            {
                break;
            }
            // CR LF is ONE break: the LF after a CR is part of it, not a blank line of its own.
            pos = br + ((words[br] == L'\r' && br + 1 < words.size() && words[br + 1] == L'\n') ? 2 : 1);
        }
        return lines;
    }

    /// <summary>One line rendered: its lead, then its words escaped and wrapped in the style's tags (no tags around no words).</summary>
    /// <param name="line">The line.</param>
    /// <returns>Telegram HTML, balanced when the lead is.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TgRenderWordsLine(const TgWordsLine& line)
    {
        std::wstring out = line.lead;
        if (line.text.empty())
        {
            return out;
        }
        std::wstring_view openTag;
        std::wstring_view closeTag;
        detail::TgWordsTags(line.style, openTag, closeTag);
        out.append(openTag);
        out += TgEscapeHtml(line.text);
        out.append(closeTag);
        return out;
    }

    /// <summary>Lines rendered and joined by "\n": the words in one piece, for a message that has room for all of them.</summary>
    /// <param name="lines">The lines.</param>
    /// <returns>Telegram HTML ("" for no lines).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TgWordsHtml(const std::vector<TgWordsLine>& lines)
    {
        std::wstring out;
        for (size_t i = 0; i < lines.size(); ++i)
        {
            if (i)
            {
                out += L'\n';
            }
            out += TgRenderWordsLine(lines[i]);
        }
        return out;
    }

    /// <summary>
    /// Splits lines into PAGES of Telegram HTML without leaving out a character. The first page holds at most `firstRoom`
    /// characters, every other page at most `pageRoom`. Lines go on whole while they fit, joined by "\n". A line that does not
    /// fit the room left:
    /// <list type="bullet">
    /// <item>goes whole to the next page when the page already holds something and the line fits a page whole. So a line that
    /// a page can hold is never torn in two over a page break.</item>
    /// <item>else is split (TgWordsHeadThatFits: after a space near the end of the room, never inside a surrogate pair). Its
    /// head ends this page, and the rest, in the same style and without the lead, opens the next. That happens only to a
    /// line longer than a page, or to the first line of a page too small for it (a card's own room: the card then still
    /// shows the start of the words).</item>
    /// </list>
    /// A blank line never opens a page.
    /// </summary>
    /// <param name="lines">The lines (TgWordsLinesOf).</param>
    /// <param name="firstRoom">The first page's room, in characters (may be 0: the words then open on the second page).</param>
    /// <param name="pageRoom">Every other page's room; it must hold a lead, its tags and a character (a caller's mistake
    /// otherwise: a page then holds one character past its room, so the split still ends).</param>
    /// <returns>At least one page; the first may be "" when `firstRoom` holds nothing. Concatenating every page's words gives the
    /// text back, with page breaks where the line breaks or the splits were.</returns>
    /// <exception cref="std::bad_alloc">If the pages cannot be allocated.</exception>
    inline std::vector<std::wstring> TgSplitWords(const std::vector<TgWordsLine>& lines, size_t firstRoom, size_t pageRoom)
    {
        std::vector<std::wstring> pages(1);
        size_t room = firstRoom;
        const auto newPage = [&pages, &room, pageRoom]() {
            pages.emplace_back();
            room = pageRoom;
        };
        for (const TgWordsLine& line : lines)
        {
            TgWordsLine rest = line; // what is left of this line: its lead goes only with its first piece
            for (;;)
            {
                const bool blank = rest.lead.empty() && rest.text.empty();
                if (blank && pages.back().empty())
                {
                    break; // a blank line carries no character: never the first line of a page
                }
                const size_t sep = pages.back().empty() ? 0 : 1;
                std::wstring whole = TgRenderWordsLine(rest);
                if (pages.back().size() + sep + whole.size() <= room)
                {
                    if (sep)
                    {
                        pages.back() += L'\n';
                    }
                    pages.back() += whole;
                    break;
                }
                const size_t avail = room > pages.back().size() + sep ? room - pages.back().size() - sep : 0;
                // A line a fresh page holds whole moves there instead of being torn over the break. An EMPTY page never passes
                // its line on: it is the first page (whose small room the line then fills) or a fresh one (where it fits).
                if (!pages.back().empty() && whole.size() <= pageRoom)
                {
                    newPage();
                    continue;
                }
                size_t take = detail::TgWordsHeadThatFits(rest, avail);
                if (take == 0)
                {
                    if (!pages.back().empty() || pages.size() == 1)
                    {
                        // Nothing more fits on this page (or the first page's room holds not even the lead): the line opens the next.
                        newPage();
                        continue;
                    }
                    // A fresh page that cannot hold the lead and one character: pageRoom is too small (a caller's mistake). One
                    // character goes anyway (a surrogate pair whole), so the split always ends. The page is then over its room.
                    if (rest.text.empty())
                    {
                        pages.back() += whole;
                        break;
                    }
                    take = (rest.text.size() > 1 && rest.text[0] >= 0xD800 && rest.text[0] <= 0xDBFF) ? 2 : 1;
                }
                TgWordsLine head{ rest.lead, rest.text.substr(0, take), rest.style };
                if (sep)
                {
                    pages.back() += L'\n';
                }
                pages.back() += TgRenderWordsLine(head);
                rest.lead.clear();
                rest.text.erase(0, take);
                if (rest.text.empty())
                {
                    break;
                }
                newPage();
            }
        }
        return pages;
    }

    /// <summary>
    /// A stable 64-bit fingerprint of pages (FNV-1a over every unit, with a separator between pages). A caller that posts
    /// continuation pages keeps it to tell "already posted" from "new words" without keeping the words themselves.
    /// </summary>
    /// <param name="pages">The pages.</param>
    /// <returns>The hash; never 0 (0 means "nothing posted" to the callers).</returns>
    inline uint64_t TgPagesHash(const std::vector<std::wstring>& pages) noexcept
    {
        uint64_t h = 1469598103934665603ull;
        const auto mix = [&h](uint64_t v) noexcept {
            h ^= v;
            h *= 1099511628211ull;
        };
        for (const std::wstring& page : pages)
        {
            for (const wchar_t c : page)
            {
                mix(static_cast<uint64_t>(c));
            }
            mix(0x10000ull); // the page break: a value no UTF-16 unit has, so ["ab", "c"] and ["a", "bc"] differ
        }
        return h == 0 ? 1 : h;
    }

    // ===== Rich messages (Bot API 10.1, MESSAGING.md §21.11) =================================
    //
    // A RICH message (sendRichMessage) takes GitHub-flavored Markdown as it is — tables, headings, lists, task lists,
    // fenced code, quotes, collapsible <details> blocks — and Telegram renders it natively: what a Claude reply IS.
    // Measured with the dev bot on 2026-10-17: a table with links, bold and code in its cells came back as a real table
    // block; "$5 and $10", "a == b" and "x || y" stayed plain text; but every '<' that looks like a tag is DROPPED
    // ("List<int> … <T>" arrived as "List … "), "&lt;" restores it, and "\<" is shown as typed. A single line break
    // inside a paragraph is a space (GitHub's rule); two trailing spaces keep it. The limits: 32,768 characters, 500
    // blocks (a list item, a table row, a quote each count), 20 table columns.

    // A rich message's text limit is 32,768 UTF-8 characters; a chunk stays well under it in UTF-16 units (every
    // character is at least one unit, so this many units are at most this many characters). The room above it is for
    // what TgPrepareRichMarkdown adds after the split (an "&lt;" for each '<', two spaces per hard break).
    inline constexpr size_t kRichChunkMaxChars = 24000;
    // The most a prepared part may hold and still go as a rich message (under Telegram's 32,768 with a margin): a part
    // that grew past it in preparation (thousands of '<') goes as HTML instead (Messaging.cpp).
    inline constexpr size_t kRichMessageMaxChars = 32000;
    // The 500-block limit, kept with room: a chunk holds at most this many lines (a line is at most one block — a list
    // item, a table row, a paragraph line).
    inline constexpr size_t kRichChunkMaxLines = 400;

    namespace detail
    {
        // A fenced code block's opening or closing line: up to three spaces, then a run of at least three '`' or '~'.
        // Returns the run's length and character, or 0 when the line is no fence.
        inline size_t MdFenceRun(std::wstring_view line, wchar_t& ch) noexcept
        {
            size_t i = 0;
            while (i < line.size() && i < 3 && line[i] == L' ')
            {
                ++i;
            }
            if (i >= line.size() || (line[i] != L'`' && line[i] != L'~'))
            {
                return 0;
            }
            const wchar_t c = line[i];
            size_t n = 0;
            while (i + n < line.size() && line[i + n] == c)
            {
                ++n;
            }
            if (n < 3)
            {
                return 0;
            }
            ch = c;
            return n;
        }

        // Whether a line closes the fence opened by a run of `n` × `c`: the same character, at least as long, nothing
        // after it but spaces.
        inline bool MdClosesFence(std::wstring_view line, wchar_t c, size_t n) noexcept
        {
            wchar_t ch = 0;
            const size_t run = MdFenceRun(line, ch);
            if (run < n || ch != c)
            {
                return false;
            }
            size_t i = line.find_first_not_of(L' ');
            i += run;
            for (; i < line.size(); ++i)
            {
                if (line[i] != L' ' && line[i] != L'\t')
                {
                    return false;
                }
            }
            return true;
        }

        // Splits a text into lines (LF; a CR before it is dropped). The last line has no LF after it.
        inline std::vector<std::wstring_view> MdLines(std::wstring_view md)
        {
            std::vector<std::wstring_view> lines;
            size_t p = 0;
            while (p <= md.size())
            {
                const size_t nl = md.find(L'\n', p);
                std::wstring_view line = md.substr(p, nl == std::wstring_view::npos ? std::wstring_view::npos : nl - p);
                if (!line.empty() && line.back() == L'\r')
                {
                    line.remove_suffix(1);
                }
                lines.push_back(line);
                if (nl == std::wstring_view::npos)
                {
                    break;
                }
                p = nl + 1;
            }
            return lines;
        }

        // Escapes '<' as "&lt;" outside inline code spans of one line (a span is a run of N backticks closed by the next
        // run of exactly N on the line; an unclosed run is literal text). Inside a span nothing changes: no entity is
        // decoded in code, so an escape there would show as typed.
        inline void MdEscapeTagsInLine(std::wstring_view line, std::wstring& out)
        {
            size_t i = 0;
            while (i < line.size())
            {
                const wchar_t c = line[i];
                if (c == L'`')
                {
                    size_t n = 0;
                    while (i + n < line.size() && line[i + n] == L'`')
                    {
                        ++n;
                    }
                    // Find the closing run of exactly n backticks.
                    size_t j = i + n;
                    size_t close = std::wstring_view::npos;
                    while (j < line.size())
                    {
                        if (line[j] == L'`')
                        {
                            size_t m = 0;
                            while (j + m < line.size() && line[j + m] == L'`')
                            {
                                ++m;
                            }
                            if (m == n)
                            {
                                close = j;
                                break;
                            }
                            j += m;
                        }
                        else
                        {
                            ++j;
                        }
                    }
                    if (close == std::wstring_view::npos)
                    {
                        out.append(line.substr(i, n)); // no closing run: the backticks are text
                        i += n;
                        continue;
                    }
                    out.append(line.substr(i, close + n - i)); // the whole span, as written
                    i = close + n;
                    continue;
                }
                if (c == L'<')
                {
                    out += L"&lt;";
                }
                else
                {
                    out += c;
                }
                ++i;
            }
        }

        // A COLLAPSIBLE BLOCK's tag line: "<details>", "<details open>" or "</details>" at the start of a line (up to three
        // spaces before it), a "<summary>…</summary>" right after the opening tag. Telegram's rich Markdown renders
        // <details> as a collapsible block and parses Markdown inside it (the history's tool groups are such blocks,
        // MessagingModels.h RenderHistory); these tags are kept, the text around them escaped like any line. Returns
        // false (writing nothing) for any other line.
        inline bool MdKeepCollapsibleTags(std::wstring_view line, std::wstring& out)
        {
            size_t i = 0;
            while (i < line.size() && i < 3 && line[i] == L' ')
            {
                ++i;
            }
            const std::wstring_view rest = line.substr(i);
            std::wstring_view tag;
            for (const std::wstring_view t : { std::wstring_view{ L"<details>" }, std::wstring_view{ L"<details open>" }, std::wstring_view{ L"</details>" } })
            {
                if (rest.substr(0, t.size()) == t)
                {
                    tag = t;
                    break;
                }
            }
            if (tag.empty())
            {
                return false;
            }
            out.append(line.substr(0, i));
            out.append(tag);
            std::wstring_view tail = rest.substr(tag.size());
            constexpr std::wstring_view kOpen{ L"<summary>" };
            constexpr std::wstring_view kClose{ L"</summary>" };
            if (tag != L"</details>" && tail.substr(0, kOpen.size()) == kOpen)
            {
                const size_t close = tail.rfind(kClose);
                if (close != std::wstring_view::npos && close >= kOpen.size())
                {
                    out.append(kOpen);
                    MdEscapeTagsInLine(tail.substr(kOpen.size(), close - kOpen.size()), out);
                    out.append(kClose);
                    tail = tail.substr(close + kClose.size());
                }
            }
            MdEscapeTagsInLine(tail, out);
            return true;
        }
    }

    /// <summary>
    /// Prepares Markdown — a Claude reply or remark as written — for a Telegram RICH message's `markdown` field: every
    /// '&lt;' outside code becomes "&amp;lt;" (Telegram drops a tag it does not know, and with it the text: "List&lt;int&gt;"
    /// came out as "List"), and every line that another non-blank line follows ends with two spaces (a hard break: Claude
    /// writes for a terminal that keeps its line breaks, where Markdown would join the lines). Fenced code blocks and
    /// inline code spans are copied exactly. Two exceptions: a table row (a line that starts with '|') gets no hard break
    /// — the rows are separate lines of the table already — and a collapsible block's tag line ("&lt;details&gt;" … at
    /// the start of a line, see detail::MdKeepCollapsibleTags) keeps its tags. Lines are joined with LF.
    /// </summary>
    /// <param name="md">The Markdown.</param>
    /// <returns>The text to send as `rich_message.markdown`.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TgPrepareRichMarkdown(std::wstring_view md)
    {
        const auto lines = detail::MdLines(md);
        std::wstring out;
        out.reserve(md.size() + md.size() / 16 + 16);
        bool inFence = false;
        wchar_t fenceCh = 0;
        size_t fenceLen = 0;
        for (size_t k = 0; k < lines.size(); ++k)
        {
            const std::wstring_view line = lines[k];
            if (k > 0)
            {
                out += L'\n';
            }
            if (inFence)
            {
                out.append(line);
                if (detail::MdClosesFence(line, fenceCh, fenceLen))
                {
                    inFence = false;
                }
                continue;
            }
            wchar_t ch = 0;
            if (const size_t run = detail::MdFenceRun(line, ch); run > 0)
            {
                out.append(line); // the opening line, its info string included
                inFence = true;
                fenceCh = ch;
                fenceLen = run;
                continue;
            }
            if (!detail::MdKeepCollapsibleTags(line, out))
            {
                detail::MdEscapeTagsInLine(line, out);
            }
            // A hard break when a non-blank line follows (not a fence's opening line: the code block starts a block of
            // its own, and a break at the end of a paragraph is ignored anyway). Not after a table row: a row is a line of
            // the table already, and two spaces after its closing pipe would be a cell's text to a strict parser.
            const size_t firstChar = line.find_first_not_of(L" \t");
            const bool blank = firstChar == std::wstring_view::npos;
            const bool tableRow = !blank && line[firstChar] == L'|';
            if (!blank && !tableRow && k + 1 < lines.size())
            {
                const std::wstring_view next = lines[k + 1];
                const bool nextBlank = next.find_first_not_of(L" \t") == std::wstring_view::npos;
                const bool endsWithBreak = line.size() >= 2 ? (line.substr(line.size() - 2) == L"  " || line.back() == L'\\') : line.back() == L'\\';
                if (!nextBlank && !endsWithBreak)
                {
                    out += L"  ";
                }
            }
        }
        return out;
    }

    /// <summary>
    /// Splits Markdown into parts that each fit one rich message: at most <paramref name="maxChars"/> UTF-16 units and
    /// <paramref name="maxLines"/> lines (the 500-block limit), cut at a blank line outside code where one exists, else
    /// at a line end. A part that ends inside a fenced code block closes the fence, and the next part opens it again with
    /// the same opening line, so every part is valid Markdown. A text that fits is one part, unchanged.
    /// </summary>
    /// <param name="md">The Markdown (unprepared: TgPrepareRichMarkdown runs on each part).</param>
    /// <param name="maxChars">The most UTF-16 units in one part.</param>
    /// <param name="maxLines">The most lines in one part.</param>
    /// <returns>The parts, in order; at least one (possibly empty).</returns>
    /// <exception cref="std::bad_alloc">If the parts cannot be allocated.</exception>
    inline std::vector<std::wstring> TgChunkMarkdown(std::wstring_view md, size_t maxChars = kRichChunkMaxChars, size_t maxLines = kRichChunkMaxLines)
    {
        std::vector<std::wstring> parts;
        const auto lines = detail::MdLines(md);
        if (md.size() <= maxChars && lines.size() <= maxLines)
        {
            parts.emplace_back(md);
            return parts;
        }
        maxChars = std::max<size_t>(maxChars, 200);
        maxLines = std::max<size_t>(maxLines, 10);
        std::wstring cur;
        size_t curLines = 0;
        size_t lastBlankCut = std::wstring::npos; // a cut point in `cur`: just after a blank line outside code
        size_t lastBlankLines = 0;
        bool inFence = false;
        wchar_t fenceCh = 0;
        size_t fenceLen = 0;
        std::wstring fenceOpen; // the open fence's opening line (re-opened in the next part)
        const auto closeAndPush = [&](std::wstring part, bool fenceOpenAtCut) {
            if (fenceOpenAtCut)
            {
                if (!part.empty() && part.back() != L'\n')
                {
                    part += L'\n';
                }
                part += std::wstring(fenceLen, fenceCh);
            }
            while (!part.empty() && (part.back() == L'\n' || part.back() == L' '))
            {
                part.pop_back();
            }
            parts.push_back(std::move(part));
        };
        for (size_t k = 0; k < lines.size(); ++k)
        {
            const std::wstring_view line = lines[k];
            const size_t add = line.size() + 1;
            if (!cur.empty() && (cur.size() + add > maxChars || curLines + 1 > maxLines))
            {
                if (!inFence && lastBlankCut != std::wstring::npos && lastBlankCut > 0)
                {
                    // Cut at the last blank line: what follows it starts the next part.
                    std::wstring rest = cur.substr(lastBlankCut);
                    const size_t restLines = curLines - lastBlankLines;
                    closeAndPush(cur.substr(0, lastBlankCut), false);
                    cur = std::move(rest);
                    curLines = restLines;
                }
                else
                {
                    // No blank line to cut at (one long paragraph, list, table or code block): cut here.
                    closeAndPush(cur, inFence);
                    cur.clear();
                    curLines = 0;
                    if (inFence)
                    {
                        cur = fenceOpen + L'\n';
                        curLines = 1;
                    }
                }
                lastBlankCut = std::wstring::npos;
                lastBlankLines = 0;
            }
            // A single line longer than a part: hard pieces (never between the two halves of a surrogate pair: a lone half
            // is not valid UTF-16, and the UTF-8 the request carries could not encode it).
            std::wstring_view rem = line;
            while (rem.size() + 1 > maxChars)
            {
                size_t take = maxChars - 1 - std::min<size_t>(cur.size(), maxChars - 2);
                if (take > 1 && rem[take - 1] >= 0xD800 && rem[take - 1] <= 0xDBFF)
                {
                    --take;
                }
                cur.append(rem.substr(0, take));
                closeAndPush(cur, inFence);
                cur = inFence ? fenceOpen + L'\n' : std::wstring{};
                curLines = inFence ? 1 : 0;
                rem.remove_prefix(take);
            }
            cur.append(rem);
            cur += L'\n';
            ++curLines;
            if (inFence)
            {
                if (detail::MdClosesFence(line, fenceCh, fenceLen))
                {
                    inFence = false;
                }
            }
            else
            {
                wchar_t ch = 0;
                if (const size_t run = detail::MdFenceRun(line, ch); run > 0)
                {
                    inFence = true;
                    fenceCh = ch;
                    fenceLen = run;
                    fenceOpen.assign(line);
                }
                else if (line.find_first_not_of(L" \t") == std::wstring_view::npos)
                {
                    lastBlankCut = cur.size();
                    lastBlankLines = curLines;
                }
            }
        }
        if (!cur.empty() || parts.empty())
        {
            closeAndPush(cur, inFence);
        }
        return parts;
    }

    /// <summary>
    /// Plain text (a question, an option, a tool line, an error) as Markdown that shows it as typed: the characters
    /// Markdown would read as formatting are backslash-escaped, '&lt;' becomes "&amp;lt;" (the one escape Telegram's rich
    /// Markdown honours for it), a line that starts like an ordered list item ("1. ", "2) ") keeps its number as text, and
    /// every line break is kept (a hard break).
    /// </summary>
    /// <param name="text">The plain text.</param>
    /// <returns>The Markdown.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TgMdEscapeText(std::wstring_view text)
    {
        std::wstring out;
        out.reserve(text.size() + text.size() / 8 + 8);
        bool lineStart = true; // only spaces since the start of the line
        for (size_t i = 0; i < text.size(); ++i)
        {
            const wchar_t c = text[i];
            if (lineStart && c >= L'0' && c <= L'9')
            {
                // "12. text" / "3) text" at a line's start is an ordered list item to Markdown: the digits stay, the
                // '.' or ')' after them is escaped. Any other run of digits is plain text.
                size_t j = i;
                while (j < text.size() && text[j] >= L'0' && text[j] <= L'9')
                {
                    ++j;
                }
                out.append(text.substr(i, j - i));
                if (j < text.size() && (text[j] == L'.' || text[j] == L')'))
                {
                    out += L'\\';
                    out += text[j];
                    ++j;
                }
                i = j - 1;
                lineStart = false;
                continue;
            }
            lineStart = (c == L'\n') || (lineStart && (c == L' ' || c == L'\r'));
            switch (c)
            {
            case L'\\':
            case L'`':
            case L'*':
            case L'_':
            case L'[':
            case L']':
            case L'#':
            case L'|':
            case L'~':
            case L'=':
            case L'$':
            case L'!':
            case L'>':
            case L'-':
            case L'+':
                out += L'\\';
                out += c;
                break;
            case L'<':
                out += L"&lt;";
                break;
            case L'&':
                out += L"&amp;";
                break;
            case L'\r':
                break;
            case L'\n':
                out += L"  \n";
                break;
            default:
                out += c;
                break;
            }
        }
        return out;
    }

    /// <summary>
    /// Picks the nearest of Telegram's six topic icon colors to a tab color, so a topic reads like
    /// its tab. Telegram accepts ONLY those six values, and only at creation.
    /// </summary>
    /// <param name="hex">The tab color as "#RRGGBB" or "#AARRGGBB" (the alpha is ignored); "" or a
    /// malformed value picks the first color (blue).</param>
    /// <returns>One of kTelegramTopicColors, as 0xRRGGBB.</returns>
    inline uint32_t TgTopicIconColor(std::wstring_view hex) noexcept
    {
        uint32_t rgb = 0;
        bool ok = false;
        if (!hex.empty() && hex.front() == L'#' && (hex.size() == 7 || hex.size() == 9))
        {
            ok = true;
            for (size_t i = 1; i < hex.size(); ++i)
            {
                const wchar_t c = hex[i];
                uint32_t v = 0;
                if (c >= L'0' && c <= L'9')
                {
                    v = static_cast<uint32_t>(c - L'0');
                }
                else if (c >= L'a' && c <= L'f')
                {
                    v = static_cast<uint32_t>(c - L'a' + 10);
                }
                else if (c >= L'A' && c <= L'F')
                {
                    v = static_cast<uint32_t>(c - L'A' + 10);
                }
                else
                {
                    ok = false;
                    break;
                }
                rgb = (rgb << 4) | v;
            }
            rgb &= 0xFFFFFFu; // drop a leading alpha byte
        }
        if (!ok)
        {
            return kTelegramTopicColors[0];
        }
        const int r = static_cast<int>((rgb >> 16) & 0xFF);
        const int g = static_cast<int>((rgb >> 8) & 0xFF);
        const int b = static_cast<int>(rgb & 0xFF);
        uint32_t best = kTelegramTopicColors[0];
        long bestD = -1;
        for (const uint32_t c : kTelegramTopicColors)
        {
            const int cr = static_cast<int>((c >> 16) & 0xFF);
            const int cg = static_cast<int>((c >> 8) & 0xFF);
            const int cb = static_cast<int>(c & 0xFF);
            // A weighted squared distance (the common 2/4/3 luminance weighting), good enough to pick
            // "the blue-ish one" for a blue tab.
            const long d = 2L * (r - cr) * (r - cr) + 4L * (g - cg) * (g - cg) + 3L * (b - cb) * (b - cb);
            if (bestD < 0 || d < bestD)
            {
                bestD = d;
                best = c;
            }
        }
        return best;
    }

    // ===== the title's color marker (MESSAGING.md §21.13) ==========================================

    /// <summary>
    /// Parses a tab color, "#RRGGBB" or "#AARRGGBB" (the alpha byte is ignored), into 0xRRGGBB. Total: a malformed value
    /// is refused, never half-read. (TgTopicIconColor keeps its own parse, which falls back to blue instead of refusing.)
    /// </summary>
    /// <param name="hex">The color text.</param>
    /// <param name="rgb">Receives 0xRRGGBB when the text parses; untouched otherwise.</param>
    /// <returns>True when the text is a well-formed color.</returns>
    inline bool TgParseRgbHex(std::wstring_view hex, uint32_t& rgb) noexcept
    {
        if (hex.empty() || hex.front() != L'#' || (hex.size() != 7 && hex.size() != 9))
        {
            return false;
        }
        uint32_t v = 0;
        for (size_t i = 1; i < hex.size(); ++i)
        {
            const wchar_t c = hex[i];
            uint32_t d = 0;
            if (c >= L'0' && c <= L'9')
            {
                d = static_cast<uint32_t>(c - L'0');
            }
            else if (c >= L'a' && c <= L'f')
            {
                d = static_cast<uint32_t>(c - L'a' + 10);
            }
            else if (c >= L'A' && c <= L'F')
            {
                d = static_cast<uint32_t>(c - L'A' + 10);
            }
            else
            {
                return false;
            }
            v = (v << 4) | d;
        }
        rgb = v & 0xFFFFFFu; // "#AARRGGBB": the alpha byte shifted out above the low 24 bits
        return true;
    }

    /// <summary>
    /// The COLORED SQUARE emoji that stands for a tab's color wherever the bot prints a session's title (§21.13: the topic
    /// name, the card, the Search answers, the command replies) — the closest Telegram has to a colored background behind
    /// a title. Measured against the API on 2026-10-17 (scratchpad colortest.py, thread 26785 of the dev chat): classic
    /// HTML refuses &lt;span style&gt; and &lt;mark&gt;; a rich message keeps &lt;mark&gt; / ==marked== but the client
    /// paints the highlight in its OWN color and drops a style; a custom emoji entity is dropped unless the bot's owner has
    /// Telegram Premium; a topic icon color is one of six and fixed at creation. A square emoji works in a topic name (plain
    /// text) and in every message, and an edit changes it, so it can follow the tab.
    /// The pick goes by HUE, not by distance: the tab palette is pastel (One Dark), and a plain RGB or Lab distance to the
    /// vivid emoji maps its reds and corals to the brown square. HSL buckets: very dark ⇒ ⬛, very light ⇒ ⬜, unsaturated ⇒
    /// ⬛ / ⬜ by lightness, a dark warm hue ⇒ 🟫, then red [330°, 12°) · orange [12°, 35°) · yellow [35°, 70°) · green
    /// [70°, 165°) · blue [165°, 255°) (cyan joins blue: there is no cyan square) · purple [255°, 330°). The 14 palette
    /// colors land on 6 squares (🟥 🟧 🟨 🟩 🟦 🟪), so two folders can share a square — it marks a color, it is not unique.
    /// </summary>
    /// <param name="hex">The tab color ("#RRGGBB" / "#AARRGGBB"); "" (the "Remove colors" mode, or no color known) or a
    /// malformed value gives no square.</param>
    /// <returns>The square as a static UTF-16 string, or "" (never null).</returns>
    inline const wchar_t* TgTitleColorSquare(std::wstring_view hex) noexcept
    {
        uint32_t rgb = 0;
        if (!TgParseRgbHex(hex, rgb))
        {
            return L"";
        }
        const double r = static_cast<double>((rgb >> 16) & 0xFF) / 255.0;
        const double g = static_cast<double>((rgb >> 8) & 0xFF) / 255.0;
        const double b = static_cast<double>(rgb & 0xFF) / 255.0;
        const double mx = (std::max)({ r, g, b }); // (std::max): the <windows.h> macro
        const double mn = (std::min)({ r, g, b });
        const double l = (mx + mn) / 2.0;
        const double d = mx - mn;
        // HSL saturation; d == 0 is a grey (and covers pure black and white, where the divisor would be 0).
        const double s = d == 0.0 ? 0.0 : d / (1.0 - std::fabs(2.0 * l - 1.0));
        double h = 0.0;
        if (d != 0.0)
        {
            if (mx == r)
            {
                h = 60.0 * std::fmod((g - b) / d, 6.0);
            }
            else if (mx == g)
            {
                h = 60.0 * ((b - r) / d + 2.0);
            }
            else
            {
                h = 60.0 * ((r - g) / d + 4.0);
            }
            if (h < 0.0)
            {
                h += 360.0;
            }
        }
        if (l < 0.15)
        {
            return L"\x2B1B";
        }
        if (l > 0.92)
        {
            return L"\x2B1C";
        }
        if (s < 0.18)
        {
            return l < 0.5 ? L"\x2B1B" : L"\x2B1C";
        }
        if (h < 45.0 && l < 0.42)
        {
            return L"\U0001F7EB"; // brown: a dark red / orange / amber
        }
        if (h >= 330.0 || h < 12.0)
        {
            return L"\U0001F7E5";
        }
        if (h < 35.0)
        {
            return L"\U0001F7E7";
        }
        if (h < 70.0)
        {
            return L"\U0001F7E8";
        }
        if (h < 165.0)
        {
            return L"\U0001F7E9";
        }
        if (h < 255.0)
        {
            return L"\U0001F7E6";
        }
        return L"\U0001F7EA";
    }

    /// <summary>
    /// The prefix a printed title takes (§21.13): the tab color's square and a space ("🟦 "), or "" when there is no color —
    /// so a caller writes <c>TgTitleColorPrefix(hex) + "&lt;b&gt;" + title + "&lt;/b&gt;"</c> and a colorless session reads
    /// as before.
    /// </summary>
    /// <param name="hex">The tab color ("" = none).</param>
    /// <returns>"🟦 " or "".</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TgTitleColorPrefix(std::wstring_view hex)
    {
        const wchar_t* sq = TgTitleColorSquare(hex);
        return *sq ? std::wstring{ sq } + L" " : std::wstring{};
    }

    // ===== the title chip (§21.15) ===============================================================================================
    //
    // The user's "Go for 10 with copy_text button is great, even better if we can specify hex color code or equivalent of hex
    // color code" (2026-10-17, after the color tests in thread 26785 of the dev chat): a session's title, wherever the bot prints
    // it, is a CHIP — an in-text copy_text button of a rich message (Bot API 10.3), in the Telegram look nearest the tab's color,
    // the §21.13 square inside its label; a tap copies the title. A builder writes a title TOKEN where the title goes
    // (TgTitleToken), and the send layer renders the message one of two ways: classic HTML — the §21.13 square before the title,
    // byte for byte what the builders printed before (TgRenderTitleTokensClassic), so a card's hash, taken over that render, does
    // not change with the upgrade — or a rich message whose titles are chips (TgRichHtmlFromClassic). The rich form needs the
    // cog's rich switch; without it, or when Telegram refuses the rich message, the classic render goes in its place.

    /// <summary>
    /// The Telegram button LOOK nearest a tab color (§21.15). The Bot API gives a button no color of its own: `style` is one of
    /// “danger” (red), “success” (green) and “primary” (blue) — a rich message's button adds “link”, a borderless link — and
    /// "Apps may use theme-specific colors for the button background and text based on the style" (the docs). So no hex color
    /// can be asked for, and the shade on the screen is the app's. The square's color FAMILY picks the look when the family has
    /// one (🟦 primary, 🟩 success, 🟥 danger); every other square (🟧 🟨 🟪 🟫 ⬛ ⬜) and no square get the app's plain button
    /// rather than a neighbor's color — an orange tab with a red chip would read as a red tab — and the chip's label keeps the
    /// square, which names the family either way. Of the 14 tab palette colors, 8 get a colored chip.
    /// </summary>
    /// <param name="colorSquare">TgTitleColorSquare of the tab color ("" = none).</param>
    /// <returns>"primary", "success", "danger", or "" for the plain look (a static string, never null).</returns>
    inline const wchar_t* TgTitleChipStyle(std::wstring_view colorSquare) noexcept
    {
        if (colorSquare == L"\U0001F7E6")
        {
            return L"primary";
        }
        if (colorSquare == L"\U0001F7E9")
        {
            return L"success";
        }
        if (colorSquare == L"\U0001F7E5")
        {
            return L"danger";
        }
        return L"";
    }

    /// <summary>
    /// How a title TOKEN reads in a CLASSIC (HTML) message (§21.15). Each form is what its place printed before the chips, so a
    /// classic render is byte for byte the old text. A rich message shows the chip alone in every form: its quotes, its bold
    /// and a bare square all give way to the button.
    /// </summary>
    enum class TgTitleForm : wchar_t
    {
        Plain = L'p', // "🟦 title" — the §21.13 mention (TitleMentionHtml's text); the caller's own tags wrap it
        Bold = L'b', // "🟦 <b>title</b>" — the title line of the card and of a Search answer's row
        Quoted = L'q', // "“🟦 title”" — a title the change line names
        Square = L's', // "🟦" — the change line's new color (the plain mention when there is no square)
    };

    // The private-use characters that frame a title token: OPEN, the form, the square, MID, the escaped title, CLOSE. They never
    // reach Telegram: every send path renders the tokens, and the outbox renders a stray one classic (MessagingService::_enqueue).
    inline constexpr wchar_t kTgTitleTokenOpen = L'\xE000';
    inline constexpr wchar_t kTgTitleTokenMid = L'\xE001';
    inline constexpr wchar_t kTgTitleTokenClose = L'\xE002';
    // §21.17: the start of a token's THREAD part — the session's topic, as decimal digits, between the square and MID. A title
    // with a thread is a LINK to its topic once the send layer knows the bot's username (the user's "Other titles that are not,
    // should jump to the thread"); a token without one (every token written before §21.17, a session that has no topic yet)
    // renders as before: a copy chip, or the plain classic mention.
    inline constexpr wchar_t kTgTitleTokenThread = L'\xE003';
    // §21.54: the ROW MARKER — where a builder puts its session's TITLE ROW when that row is not the message's first line: a
    // message that opens with a header line of the bot's own ("📋 Plan ready for approval", "⚠ API error", a replay's day line)
    // carries the row on its SECOND line (the user's rule of 2026-11-14: "the title … at the first line, or at the second line if
    // there's info like in the bottom pinned one"). Builders of HTML write the row token itself there (WithTopicTitleRowAfterHeader);
    // Markdown cannot hold a token through TgPrepareRichMarkdown (it escapes every '<'), so a Markdown builder writes this character
    // on its own line instead (MarkdownTitleRowAfterHeader), and the send layer puts the rendered row in its place
    // (WithTopicTitleRow / WithTopicTitleRowMarkdown). A private-use character like the token's frame: every renderer drops a stray
    // one (TgIsTitleTokenMarker), so it never reaches Telegram, and a title that holds one loses it in TgTitleToken.
    inline constexpr wchar_t kTgTitleRowMarker = L'\xE004';

    // §21.54: the ⤴ LIFT — a small in-text CALLBACK button right after a title row's chip, in a RICH message only, that puts the
    // topic FIRST in the chat's thread list. It is the directory dot's own action (§21.16.7, MessagingService::_bringTopicToFront:
    // the topic's sticky card is posted again, so the topic has the chat's newest message), so its data is the dot's —
    // "d:front:<thread>"; MessagingDirectory.h asserts that kDirectoryFrontCallbackPrefix is this very prefix. Why it exists: the
    // chip is a LINK to the topic, which Telegram Desktop opens, but Telegram for Android cannot open a bot chat's topic from any
    // link (§21.16.3; re-read in 13.2.2's LaunchActivity and tried on the owner's phone, 2026-11-14: a user peer gets only
    // user_id + message_id, so the link lands in "All"). There the lift, then the first thread tab, is the way in. Telegram's
    // classic HTML has no in-text callback button, so a classic render shows the linked title alone.
    inline constexpr std::wstring_view kTgTopicLiftCallbackPrefix = L"d:front:";
    // The lift's label: "⤴" (U+2934), an arrow that rises — the topic goes up the list.
    inline constexpr std::wstring_view kTgTopicLiftLabel = L"\x2934";

    // A chip's label shows at most this many UTF-16 units of the title (an ellipsis past it: a button is no place for a
    // paragraph); its copy is the whole title up to Telegram's CopyTextButton limit, "1-256 characters".
    inline constexpr size_t kTgTitleChipLabelMaxChars = 100;
    inline constexpr size_t kTgCopyTextMaxChars = 256;

    namespace detail
    {
        /// <summary>
        /// Whether a character is one of the bot's own private-use marks: a title token's frame (§21.15), or the §21.54 row marker.
        /// Such a character is dropped from a token's parts (TgTitleToken), and every renderer drops a stray one, so none of them
        /// ever reaches Telegram.
        /// </summary>
        /// <param name="c">The character.</param>
        /// <returns>True for OPEN, MID, CLOSE, (§21.17) THREAD and (§21.54) the row marker.</returns>
        inline constexpr bool TgIsTitleTokenMarker(wchar_t c) noexcept
        {
            return c == kTgTitleTokenOpen || c == kTgTitleTokenMid || c == kTgTitleTokenClose || c == kTgTitleTokenThread || c == kTgTitleRowMarker;
        }

        /// <summary>
        /// Undoes TgEscapeHtml exactly (§21.15): a token carries its title escaped, so the token can sit inside HTML, and the
        /// chip needs the text back to cut it and to quote it in an attribute. Only the three entities TgEscapeHtml writes are
        /// read; any other '&amp;' stays as it is.
        /// </summary>
        /// <param name="s">Text escaped by TgEscapeHtml.</param>
        /// <returns>The text before escaping.</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        inline std::wstring TgUnescapeOwnHtml(std::wstring_view s)
        {
            std::wstring out;
            out.reserve(s.size());
            for (size_t i = 0; i < s.size();)
            {
                if (s[i] == L'&')
                {
                    const std::wstring_view rest = s.substr(i);
                    if (rest.rfind(L"&amp;", 0) == 0)
                    {
                        out += L'&';
                        i += 5;
                        continue;
                    }
                    if (rest.rfind(L"&lt;", 0) == 0)
                    {
                        out += L'<';
                        i += 4;
                        continue;
                    }
                    if (rest.rfind(L"&gt;", 0) == 0)
                    {
                        out += L'>';
                        i += 4;
                        continue;
                    }
                }
                out += s[i];
                ++i;
            }
            return out;
        }

        /// <summary>
        /// The longest prefix of at most `maxUnits` UTF-16 units that does not end inside a surrogate pair: a lone high
        /// surrogate would make the text invalid UTF-16, which Telegram refuses.
        /// </summary>
        /// <param name="s">The text.</param>
        /// <param name="maxUnits">The cap, in UTF-16 units.</param>
        /// <returns>The prefix (the whole text when it fits).</returns>
        inline std::wstring_view TgPrefixUnits(std::wstring_view s, size_t maxUnits) noexcept
        {
            if (s.size() <= maxUnits)
            {
                return s;
            }
            size_t n = maxUnits;
            if (n > 0 && s[n - 1] >= 0xD800 && s[n - 1] <= 0xDBFF)
            {
                --n; // the cut would split a pair: the whole pair stays out
            }
            return s.substr(0, n);
        }

        /// <summary>TgEscapeHtml plus the double quote: a value for a double-quoted HTML attribute.</summary>
        /// <param name="s">The raw text.</param>
        /// <returns>The escaped text.</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        inline std::wstring TgEscapeHtmlAttribute(std::wstring_view s)
        {
            std::wstring out;
            out.reserve(s.size() + 16);
            for (const wchar_t c : TgEscapeHtml(s))
            {
                if (c == L'"')
                {
                    out += L"&quot;";
                }
                else
                {
                    out += c;
                }
            }
            return out;
        }

        /// <summary>
        /// Reads the title token that starts at `pos` (§21.15): its form, its square, its escaped title, (§21.17) the thread it
        /// links to and (§21.54) whether it carries the ⤴ lift — an UPPER-CASE form letter ('P', 'B'), so a token without the lift
        /// is byte for byte what it was before §21.54.
        /// </summary>
        /// <param name="s">The text.</param>
        /// <param name="pos">The index of a kTgTitleTokenOpen.</param>
        /// <param name="form">Receives the form (Plain for an unknown form character; Plain / Bold for 'P' / 'B').</param>
        /// <param name="square">Receives the color square ("" = none).</param>
        /// <param name="escapedTitle">Receives the title, escaped by TgEscapeHtml.</param>
        /// <param name="threadId">Receives the topic the title links to: 0 for a token without a THREAD part, or with one that is
        /// not a positive decimal number (a token is our own text, so that only happens to a token cut by a caller).</param>
        /// <param name="lift">Receives true when the token asks for the ⤴ lift after its chip (TgTitleToken's `lift`); the rich
        /// render draws it only when the token also names a thread.</param>
        /// <returns>The index just past the token's CLOSE; npos when no well-formed token starts at `pos` (the caller drops
        /// the stray OPEN and goes on).</returns>
        /// <exception cref="std::bad_alloc">If a part cannot be copied.</exception>
        inline size_t TgParseTitleToken(std::wstring_view s, size_t pos, TgTitleForm& form, std::wstring& square, std::wstring& escapedTitle, int64_t& threadId, bool& lift)
        {
            threadId = 0;
            lift = false;
            if (pos + 2 >= s.size() || s[pos] != kTgTitleTokenOpen)
            {
                return std::wstring_view::npos;
            }
            const size_t mid = s.find(kTgTitleTokenMid, pos + 2);
            if (mid == std::wstring_view::npos)
            {
                return std::wstring_view::npos;
            }
            const size_t close = s.find(kTgTitleTokenClose, mid + 1);
            const size_t nextOpen = s.find(kTgTitleTokenOpen, pos + 1);
            if (close == std::wstring_view::npos || (nextOpen != std::wstring_view::npos && nextOpen < close))
            {
                return std::wstring_view::npos; // a token that never closes, or one cut off by the next token
            }
            switch (s[pos + 1])
            {
            case L'P':
                // §21.54: a Plain token that carries the ⤴ lift (a title row: TopicTitleRow).
                form = TgTitleForm::Plain;
                lift = true;
                break;
            case L'B':
                // §21.54: a Bold token that carries the ⤴ lift (the sticky card's title line).
                form = TgTitleForm::Bold;
                lift = true;
                break;
            case static_cast<wchar_t>(TgTitleForm::Bold):
                form = TgTitleForm::Bold;
                break;
            case static_cast<wchar_t>(TgTitleForm::Quoted):
                form = TgTitleForm::Quoted;
                break;
            case static_cast<wchar_t>(TgTitleForm::Square):
                form = TgTitleForm::Square;
                break;
            default:
                form = TgTitleForm::Plain;
                break;
            }
            // §21.17: the square ends at the THREAD marker when the token has one; the digits after it run up to MID. Digits
            // only, at most 18 of them (a topic id is far below; more could overflow), else the title links to nothing.
            size_t squareEnd = mid;
            if (const size_t threadAt = s.find(kTgTitleTokenThread, pos + 2); threadAt != std::wstring_view::npos && threadAt < mid)
            {
                squareEnd = threadAt;
                const std::wstring_view digits = s.substr(threadAt + 1, mid - threadAt - 1);
                int64_t value = 0;
                bool valid = !digits.empty() && digits.size() <= 18;
                for (const wchar_t c : digits)
                {
                    if (c < L'0' || c > L'9')
                    {
                        valid = false;
                        break;
                    }
                    value = value * 10 + (c - L'0');
                }
                threadId = valid ? value : 0;
            }
            square.assign(s.substr(pos + 2, squareEnd - pos - 2));
            escapedTitle.assign(s.substr(mid + 1, close - mid - 1));
            return close + 1;
        }

        /// <summary>
        /// TgParseTitleToken for a caller that has no use for the §21.54 lift (the classic render, which cannot draw one): the same
        /// parse, the lift read and dropped.
        /// </summary>
        /// <param name="s">The text.</param>
        /// <param name="pos">The index of a kTgTitleTokenOpen.</param>
        /// <param name="form">Receives the form.</param>
        /// <param name="square">Receives the color square ("" = none).</param>
        /// <param name="escapedTitle">Receives the title, escaped by TgEscapeHtml.</param>
        /// <param name="threadId">Receives the topic the title links to (0 = none).</param>
        /// <returns>The index just past the token's CLOSE; npos when no well-formed token starts at `pos`.</returns>
        /// <exception cref="std::bad_alloc">If a part cannot be copied.</exception>
        inline size_t TgParseTitleToken(std::wstring_view s, size_t pos, TgTitleForm& form, std::wstring& square, std::wstring& escapedTitle, int64_t& threadId)
        {
            bool lift = false;
            return TgParseTitleToken(s, pos, form, square, escapedTitle, threadId, lift);
        }
    }

    /// <summary>
    /// The link of a topic of the bot's private chat (§21.16, §21.17): https://t.me/&lt;bot&gt;/&lt;topic&gt;?topic=&lt;topic&gt; —
    /// the MESSAGE link of the topic's creation message (the deep-link spec's form for a topic: "the topic ID is actually the ID
    /// of the service message that created the topic") plus the `topic` parameter the apps' link code reads. What a tap does
    /// differs per app (MessagingDirectory.h's header note, MESSAGING.md §21.16.3): Telegram Desktop opens the topic, Telegram
    /// Android lands in the chat's "All" view at the topic's first message.
    /// </summary>
    /// <param name="botUsername">The bot's username, with or without its leading '@'.</param>
    /// <param name="threadId">The topic's message_thread_id (the Bot API's, which is the user-space id).</param>
    /// <returns>The link; "" when either part is missing (no link can be made).</returns>
    /// <exception cref="std::bad_alloc">If the link cannot be allocated.</exception>
    inline std::wstring TgTopicUrl(std::wstring_view botUsername, int64_t threadId)
    {
        if (!botUsername.empty() && botUsername.front() == L'@')
        {
            botUsername.remove_prefix(1);
        }
        if (botUsername.empty() || threadId <= 0)
        {
            return {};
        }
        const std::wstring id = std::to_wstring(threadId);
        return L"https://t.me/" + std::wstring{ botUsername } + L"/" + id + L"?topic=" + id;
    }

    /// <summary>
    /// A title on ONE line, the way the bot prints it (the user's rule of 2026-10-18, after a topic was told
    /// "“🟪 BetterClipboard” changed the title to “🟪 BetterClipboard”"). A tab title can have several lines: the tab's rename
    /// box takes a line break and stores it as a lone CR (so do all 187 multi-line titles of the production fleet and the 12 of
    /// dev's, counted that day; none had an LF). A topic name, a chip and a line of a message are one line, so every line
    /// break becomes ONE space: a CR LF pair, an LF and a lone CR alike. The spaces and tabs right around a break, and a run of
    /// breaks (an empty line), go into that one space, and a break at the start or the end of the title leaves nothing:
    /// `BetterClipboard\ron-launch` prints as `BetterClipboard on-launch`, `produce chinese models \rparameters` as
    /// `produce chinese models parameters`.
    /// Only line breaks change: a one-line title comes back byte for byte (its own spaces and tabs included), so a place that
    /// prints a one-line title prints it as before, and a second application changes nothing. The tab, the registry and the
    /// topic record keep the title as typed (the sync compares those): this is the PRINTED form only.
    /// </summary>
    /// <param name="title">The title as the tab has it (any line breaks).</param>
    /// <returns>The title with each run of line breaks, and the blanks around it, as one space, and none at its ends.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgOneLineTitle(std::wstring_view title)
    {
        if (title.find_first_of(L"\r\n") == std::wstring_view::npos)
        {
            return std::wstring{ title }; // the usual title: one line already
        }
        std::wstring out;
        out.reserve(title.size());
        // A run of breaks (and the blanks around it) is held here and written as ONE space only once a character of the next
        // part arrives: so a run at the end writes nothing, and one at the start (nothing written yet) writes nothing either.
        bool breakPending = false;
        for (const wchar_t c : title)
        {
            if (c == L'\r' || c == L'\n')
            {
                // The blanks just before the break belong to it: without this, "models \rparameters" would print two spaces.
                while (!out.empty() && (out.back() == L' ' || out.back() == L'\t'))
                {
                    out.pop_back();
                }
                breakPending = true;
                continue;
            }
            if (breakPending)
            {
                if (c == L' ' || c == L'\t')
                {
                    continue; // the blanks just after a break belong to it too (an indented second line)
                }
                if (!out.empty())
                {
                    out += L' ';
                }
                breakPending = false;
            }
            out += c;
        }
        return out;
    }

    /// <summary>
    /// A title for a place that shows at most `maxChars` of it (a "👤 You" line's title row, the change line, a Search card,
    /// a new thread's picker): TgOneLineTitle, trimmed of spaces and tabs, and cut with an ellipsis. It replaces TgFirstLine for
    /// TITLES: the first line of a two-line title is not the title — the change line compared the whole titles but showed
    /// only their first lines, so a second line typed into a tab title was announced as "“🟪 BetterClipboard” changed the
    /// title to “🟪 BetterClipboard”" (2026-10-18). For a one-line title the result is TgFirstLine's, except that a cut never
    /// splits a surrogate pair (a lone high surrogate makes the text invalid UTF-16, which Telegram refuses).
    /// </summary>
    /// <param name="title">The title as the tab has it (any line breaks).</param>
    /// <param name="maxChars">The cap in UTF-16 units, the ellipsis included (0 = no cap, as for TgFirstLine).</param>
    /// <returns>The title on one line, trimmed and capped; "" for a blank title.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgTitleLine(std::wstring_view title, size_t maxChars)
    {
        const std::wstring line = TgOneLineTitle(title);
        const size_t a = line.find_first_not_of(L" \t");
        if (a == std::wstring::npos)
        {
            return {};
        }
        const std::wstring_view trimmed = std::wstring_view{ line }.substr(a, line.find_last_not_of(L" \t") - a + 1);
        if (maxChars > 0 && trimmed.size() > maxChars)
        {
            // One unit short of the cap (fewer when the cut would split a pair) so the ellipsis keeps the result within it.
            return std::wstring{ detail::TgPrefixUnits(trimmed, maxChars - 1) } + L"\x2026";
        }
        return std::wstring{ trimmed };
    }

    /// <summary>
    /// A title TOKEN (§21.15): what a builder writes where a message names a session, instead of the title. The send layer
    /// renders it, classic (TgRenderTitleTokensClassic: the §21.13 square and title, in the given form) or as a chip
    /// (TgRichHtmlFromClassic). To every HTML helper in between (chunking, the plain-text fallback) a token is ordinary text:
    /// private-use characters frame it, and the title inside is already escaped. A title or square that carries one of the
    /// framing characters loses it here, so a token always parses.
    /// §21.17: a token that names the session's TOPIC (`threadId` &gt; 0) is a link to that topic wherever the send layer knows
    /// the bot's username — a URL chip in a rich message, an &lt;a&gt; around the title in a classic one; without a thread it
    /// stays a copy chip (rich) or the plain mention (classic), as before.
    /// A title with line breaks is printed on ONE line (TgOneLineTitle, 2026-10-18): every message that names a session goes
    /// through here, so its classic render and its chip now read the same — the classic mention carried the breaks into the
    /// message, and only the chip flattened them.
    /// </summary>
    /// <param name="form">How the classic render reads (TgTitleForm).</param>
    /// <param name="colorSquare">TgTitleColorSquare of the tab color ("" = none).</param>
    /// <param name="title">The title as is: put on one line and escaped here; the caller cuts it where its place wants it cut
    /// (TgTitleLine, which puts it on one line first, so the cut counts what is shown).</param>
    /// <param name="threadId">The session's topic (its message_thread_id); 0 (the default) = no link — a session with no topic
    /// yet, or a place that names no topic.</param>
    /// <param name="lift">§21.54: true asks for the ⤴ LIFT after the chip in a RICH render (TgTopicLiftButtonHtml: the topic goes
    /// first in the thread list, Android's way into a topic). Kept only for a Plain or Bold token that names its topic (`threadId`
    /// &gt; 0) — written as the form letter upper-cased, so the token without it stays byte for byte as before. The classic render
    /// never shows it (classic HTML has no in-text button), so a hash taken over the classic render does not move with it.</param>
    /// <returns>The token.</returns>
    /// <exception cref="std::bad_alloc">If the token cannot be allocated.</exception>
    inline std::wstring TgTitleToken(TgTitleForm form, std::wstring_view colorSquare, std::wstring_view title, int64_t threadId = 0, bool lift = false)
    {
        const std::wstring oneLine = TgOneLineTitle(title);
        std::wstring clean;
        clean.reserve(oneLine.size());
        for (const wchar_t c : oneLine)
        {
            if (!detail::TgIsTitleTokenMarker(c))
            {
                clean += c;
            }
        }
        std::wstring token;
        token.reserve(colorSquare.size() + clean.size() + 40);
        token += kTgTitleTokenOpen;
        // §21.54: the lift rides the form letter ('P' / 'B'). Only a token that names its topic can lift it, and only the two forms a
        // title row and the card's title line use; any other request writes the plain form letter, so it renders exactly as before.
        if (lift && threadId > 0 && form == TgTitleForm::Plain)
        {
            token += L'P';
        }
        else if (lift && threadId > 0 && form == TgTitleForm::Bold)
        {
            token += L'B';
        }
        else
        {
            token += static_cast<wchar_t>(form);
        }
        for (const wchar_t c : colorSquare)
        {
            if (!detail::TgIsTitleTokenMarker(c))
            {
                token += c;
            }
        }
        if (threadId > 0)
        {
            // §21.17: THREAD and the digits, between the square and MID (TgParseTitleToken reads them back).
            token += kTgTitleTokenThread;
            token += std::to_wstring(threadId);
        }
        token += kTgTitleTokenMid;
        token += TgEscapeHtml(clean);
        token += kTgTitleTokenClose;
        return token;
    }

    /// <summary>Whether a text carries a title token (§21.15) — what makes the send layer render it.</summary>
    /// <param name="text">The text.</param>
    /// <returns>True when a token OPEN is in it.</returns>
    inline bool TgHasTitleTokens(std::wstring_view text) noexcept
    {
        return text.find(kTgTitleTokenOpen) != std::wstring_view::npos;
    }

    /// <summary>
    /// A text's title tokens rendered CLASSIC (§21.15): each token becomes the §21.13 mention in its form — "🟦 title",
    /// "🟦 &lt;b&gt;title&lt;/b&gt;", "“🟦 title”" or the bare square — so the result is byte for byte what the builders
    /// printed before the chips, and a card's hash taken over it is the hash its topic record already holds. A stray framing
    /// character is dropped.
    /// §21.17: given the bot's username, a token that names its topic gets its title wrapped in a link to that topic
    /// (&lt;a href="https://t.me/…"&gt;title&lt;/a&gt;, the square left outside the link), so a classic message's titles jump to
    /// their threads too. ⚠ Every HASH of a text is taken WITHOUT the username (the default), so it stays the hash of the
    /// pre-link render: a topic record's card hash does not move with the links, and the cards are re-edited by the slow form
    /// upgrade (TopicRecord::cardLinked), never in a burst.
    /// </summary>
    /// <param name="text">Telegram HTML with title tokens.</param>
    /// <param name="botUsername">The bot's username for the topic links ("" = no links: the pre-§21.17 render, byte for
    /// byte).</param>
    /// <returns>Telegram HTML without them (the text itself when it has none).</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgRenderTitleTokensClassic(std::wstring_view text, std::wstring_view botUsername = {})
    {
        if (std::find_if(text.begin(), text.end(), detail::TgIsTitleTokenMarker) == text.end())
        {
            return std::wstring{ text };
        }
        std::wstring out;
        out.reserve(text.size());
        for (size_t i = 0; i < text.size();)
        {
            const wchar_t c = text[i];
            if (c == kTgTitleTokenOpen)
            {
                TgTitleForm form{ TgTitleForm::Plain };
                std::wstring square;
                std::wstring title;
                int64_t threadId = 0;
                const size_t end = detail::TgParseTitleToken(text, i, form, square, title, threadId);
                if (end == std::wstring_view::npos)
                {
                    ++i; // a stray OPEN: dropped
                    continue;
                }
                // §21.17: the title as a link to its topic when one can be made (the square stays outside: an emoji inside a
                // link would take the link's color on some clients).
                const std::wstring url = TgTopicUrl(botUsername, threadId);
                const std::wstring shown = url.empty() || title.empty() ? title : L"<a href=\"" + detail::TgEscapeHtmlAttribute(url) + L"\">" + title + L"</a>";
                const std::wstring mention = square.empty() ? shown : square + L" " + shown;
                switch (form)
                {
                case TgTitleForm::Bold:
                    out += (square.empty() ? std::wstring{} : square + L" ") + L"<b>" + shown + L"</b>";
                    break;
                case TgTitleForm::Quoted:
                    out += L"\x201C" + mention + L"\x201D";
                    break;
                case TgTitleForm::Square:
                    out += square.empty() ? mention : square; // the bare square names no title: it links nowhere
                    break;
                default:
                    out += mention;
                    break;
                }
                i = end;
                continue;
            }
            if (!detail::TgIsTitleTokenMarker(c))
            {
                out += c;
            }
            ++i;
        }
        return out;
    }

    /// <summary>
    /// A title CHIP (§21.15): a copy_text button inside a rich message's text, in the look nearest the tab's color
    /// (TgTitleChipStyle), its label the square and the title, a tap copying the title. Measured on the dev bot (thread 26785,
    /// messages 904 / 905, 2026-10-17): Telegram keeps the button and its style inside a paragraph. The label is one line cut at
    /// kTgTitleChipLabelMaxChars; the copy is that line up to kTgCopyTextMaxChars. A blank title has nothing to copy (a copy text
    /// needs one character), so it stays the plain mention.
    /// §21.17: with a `url` (the title names its topic and the bot's username is known) the chip is a URL button instead — the
    /// same look and label, a tap opening the topic (the user's "Other titles that are not, should jump to the thread"; the
    /// directory's chips, §21.16, are the same button). The title is no longer copied by a tap then: /sessionid and the PC's copy
    /// menus still give it.
    /// </summary>
    /// <param name="colorSquare">TgTitleColorSquare of the tab color ("" = none: the plain look, no square in the label).</param>
    /// <param name="escapedTitle">The title escaped by TgEscapeHtml, as a token carries it.</param>
    /// <param name="url">The topic's link (TgTopicUrl); "" (the default) = a copy chip.</param>
    /// <returns>Rich-message HTML: one &lt;tg-button&gt; element (or the plain mention for a blank title).</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgTitleChipHtml(std::wstring_view colorSquare, std::wstring_view escapedTitle, std::wstring_view url = {})
    {
        // One line, trimmed: a line break or a tab would split the label of a button that sits inside a line of text. The
        // breaks follow TgOneLineTitle's rule (a token's title is on one line already, since TgTitleToken applies it, so this
        // is a belt), and a tab becomes a space.
        std::wstring line = TgOneLineTitle(detail::TgUnescapeOwnHtml(escapedTitle));
        for (auto& c : line)
        {
            if (c == L'\r' || c == L'\n' || c == L'\t')
            {
                c = L' ';
            }
        }
        const size_t a = line.find_first_not_of(L' ');
        if (a == std::wstring::npos)
        {
            return colorSquare.empty() ? std::wstring{ escapedTitle } : std::wstring{ colorSquare } + L" " + std::wstring{ escapedTitle };
        }
        line = line.substr(a, line.find_last_not_of(L' ') - a + 1);
        std::wstring label = line;
        if (label.size() > kTgTitleChipLabelMaxChars)
        {
            label = std::wstring{ detail::TgPrefixUnits(label, kTgTitleChipLabelMaxChars - 1) } + L"\x2026";
        }
        // §21.17: a URL button opens the topic; without a link the chip copies the title, as before.
        std::wstring chip = url.empty() ? std::wstring{ L"<tg-button type=\"copy_text\"" } : std::wstring{ L"<tg-button type=\"url\"" };
        if (const wchar_t* style = TgTitleChipStyle(colorSquare); *style)
        {
            chip += L" style=\"";
            chip += style;
            chip += L"\"";
        }
        if (url.empty())
        {
            chip += L" text=\"" + detail::TgEscapeHtmlAttribute(detail::TgPrefixUnits(line, kTgCopyTextMaxChars)) + L"\">";
        }
        else
        {
            chip += L" url=\"" + detail::TgEscapeHtmlAttribute(url) + L"\">";
        }
        if (!colorSquare.empty())
        {
            chip += std::wstring{ colorSquare } + L" ";
        }
        chip += TgEscapeHtml(label) + L"</tg-button>";
        return chip;
    }

    /// <summary>
    /// The ⤴ LIFT button of a title row (§21.54): an in-text callback_data button whose data is the directory dot's
    /// ("d:front:&lt;thread&gt;", kTgTopicLiftCallbackPrefix), so a tap reaches MessagingService::_bringTopicToFront — the topic's
    /// sticky card is posted again and the topic goes FIRST in the chat's thread list (Android's way into a topic: the first thread
    /// tab). No style attribute: the app's plain button, small beside the chip. Measured 2026-11-14 on the dev bot (a throwaway
    /// topic): Telegram keeps it inside a rich HTML message and inside a rich MARKDOWN message (an inline tag in a paragraph), and
    /// the data comes back verbatim. The data is at most 8 + 18 bytes, under Telegram's 64.
    /// </summary>
    /// <param name="threadId">The topic to lift (its message_thread_id).</param>
    /// <returns>Rich-message HTML: one &lt;tg-button&gt; element; "" when `threadId` names no topic (&lt;= 0).</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgTopicLiftButtonHtml(int64_t threadId)
    {
        if (threadId <= 0)
        {
            return {};
        }
        return L"<tg-button type=\"callback_data\" data=\"" + std::wstring{ kTgTopicLiftCallbackPrefix } + std::to_wstring(threadId) + L"\">" +
               std::wstring{ kTgTopicLiftLabel } + L"</tg-button>";
    }

    namespace detail
    {
        /// <summary>The index just past the HTML tag that starts at `pos` (a '&lt;'), quotes in its attributes respected.</summary>
        /// <param name="s">The text.</param>
        /// <param name="pos">The index of the '&lt;'.</param>
        /// <returns>The index after the tag's '&gt;'; npos when the tag never ends.</returns>
        inline size_t TgTagEnd(std::wstring_view s, size_t pos) noexcept
        {
            wchar_t quote = 0;
            for (size_t i = pos + 1; i < s.size(); ++i)
            {
                const wchar_t c = s[i];
                if (quote != 0)
                {
                    if (c == quote)
                    {
                        quote = 0;
                    }
                }
                else if (c == L'"' || c == L'\'')
                {
                    quote = c;
                }
                else if (c == L'>')
                {
                    return i + 1;
                }
            }
            return std::wstring_view::npos;
        }

        /// <summary>A tag's name in lower case: "b" for "&lt;b&gt;", "&lt;/b&gt;" and "&lt;b/&gt;".</summary>
        /// <param name="tag">The whole tag, '&lt;' to '&gt;'.</param>
        /// <returns>The name ("" for a malformed tag).</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
        inline std::wstring TgTagName(std::wstring_view tag)
        {
            size_t i = 1;
            if (i < tag.size() && tag[i] == L'/')
            {
                ++i;
            }
            std::wstring name;
            for (; i < tag.size(); ++i)
            {
                const wchar_t c = tag[i];
                if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-')
                {
                    name += c;
                }
                else if (c >= L'A' && c <= L'Z')
                {
                    name += static_cast<wchar_t>(c - L'A' + L'a');
                }
                else
                {
                    break;
                }
            }
            return name;
        }

        /// <summary>Whether a tag formats text inside a line (bold, a link, a spoiler …) rather than making a block.</summary>
        /// <param name="name">The tag's lower-case name.</param>
        /// <returns>True for an inline tag of Telegram's rich tag set.</returns>
        inline bool TgIsInlineTag(std::wstring_view name) noexcept
        {
            static constexpr std::wstring_view kInline[] = { L"b", L"strong", L"i", L"em", L"u", L"ins", L"s", L"strike", L"del", L"code", L"a",
                                                              L"tg-spoiler", L"span", L"mark", L"sub", L"sup", L"tg-emoji", L"tg-time" };
            for (const auto n : kInline)
            {
                if (n == name)
                {
                    return true;
                }
            }
            return false;
        }

        /// <summary>
        /// Drops the EMPTY inline pairs ("&lt;b&gt;&lt;/b&gt;", an empty link …) that a chip leaves when it is lifted out of the
        /// formatting around it (TgRichFromClassicCore), until none is left, so nested empty pairs go too.
        /// </summary>
        /// <param name="s">Rich-message HTML.</param>
        /// <returns>The same HTML without empty inline pairs.</returns>
        /// <exception cref="std::bad_alloc">If a tag name cannot be allocated.</exception>
        inline std::wstring TgDropEmptyInlinePairs(std::wstring s)
        {
            bool changed = true;
            while (changed)
            {
                changed = false;
                for (size_t i = s.find(L'<'); i != std::wstring::npos; i = s.find(L'<', i + 1))
                {
                    if (i + 1 >= s.size() || s[i + 1] == L'/')
                    {
                        continue;
                    }
                    const size_t end = TgTagEnd(s, i);
                    if (end == std::wstring::npos)
                    {
                        break;
                    }
                    const std::wstring name = TgTagName(std::wstring_view{ s }.substr(i, end - i));
                    if (name.empty() || !TgIsInlineTag(name))
                    {
                        continue;
                    }
                    const std::wstring close = L"</" + name + L">";
                    if (s.compare(end, close.size(), close) == 0)
                    {
                        s.erase(i, end - i + close.size());
                        changed = true;
                        break; // the positions moved: scan again from the start
                    }
                }
            }
            return s;
        }

        /// <summary>Trims a rich paragraph's edges: spaces, tabs and line breaks ("&lt;br&gt;") before its first and after its last visible part.</summary>
        /// <param name="p">The paragraph's HTML, trimmed in place.</param>
        inline void TgTrimRichBreaks(std::wstring& p)
        {
            bool trimmed = true;
            while (trimmed)
            {
                trimmed = false;
                if (p.rfind(L"<br>", 0) == 0)
                {
                    p.erase(0, 4);
                    trimmed = true;
                }
                else if (!p.empty() && (p.front() == L' ' || p.front() == L'\t'))
                {
                    p.erase(0, 1);
                    trimmed = true;
                }
                if (p.size() >= 4 && p.compare(p.size() - 4, 4, L"<br>") == 0)
                {
                    p.erase(p.size() - 4);
                    trimmed = true;
                }
                else if (!p.empty() && (p.back() == L' ' || p.back() == L'\t'))
                {
                    p.pop_back();
                    trimmed = true;
                }
            }
        }

        /// <summary>
        /// The converter's core (TgRichHtmlFromClassic): with `blocks`, paragraphs and block elements; without (the body of a
        /// quote), one inline run in which a blank line is two line breaks.
        /// </summary>
        /// <param name="html">Classic Telegram HTML with title tokens.</param>
        /// <param name="blocks">True for a whole message, false for a quote's body.</param>
        /// <param name="botUsername">§21.17: the bot's username — a token that names its topic becomes a URL chip to it; "" = every
        /// chip copies its title (the §21.15 chip).</param>
        /// <returns>Rich-message HTML.</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        inline std::wstring TgRichFromClassicCore(std::wstring_view html, bool blocks, std::wstring_view botUsername)
        {
            std::wstring out; // the finished blocks (blocks == true)
            std::wstring run; // the paragraph being built (the whole result when blocks == false)
            // The inline tags open in `run`, outermost first: names and opening tags. A chip closes them before itself and opens
            // them again after it, so a button never sits inside bold or italic: Telegram's own examples never put one there,
            // and a button's label may hold plain text only.
            std::vector<std::pair<std::wstring, std::wstring>> open;
            const auto flush = [&]() {
                std::wstring p = TgDropEmptyInlinePairs(std::move(run));
                run.clear();
                TgTrimRichBreaks(p);
                if (!p.empty())
                {
                    out += L"<p>" + p + L"</p>";
                }
            };
            const size_t n = html.size();
            size_t i = 0;
            while (i < n)
            {
                const wchar_t c = html[i];
                if (c == kTgTitleTokenOpen)
                {
                    TgTitleForm form{ TgTitleForm::Plain };
                    std::wstring square;
                    std::wstring title;
                    int64_t threadId = 0;
                    bool lift = false;
                    const size_t end = TgParseTitleToken(html, i, form, square, title, threadId, lift);
                    if (end == std::wstring_view::npos)
                    {
                        ++i; // a stray OPEN: dropped
                        continue;
                    }
                    for (auto it = open.rbegin(); it != open.rend(); ++it)
                    {
                        run += L"</" + it->first + L">";
                    }
                    run += TgTitleChipHtml(square, title, TgTopicUrl(botUsername, threadId)); // §21.17: a link chip when it names its topic
                    if (lift && threadId > 0)
                    {
                        // §21.54: the ⤴ lift right after the chip, outside every inline tag like the chip itself. It needs no username
                        // (a callback, not a link), so it shows even while the chip is still a copy chip (before the first getMe).
                        run += L" " + TgTopicLiftButtonHtml(threadId);
                    }
                    for (const auto& o : open)
                    {
                        run += o.second;
                    }
                    i = end;
                    continue;
                }
                if (TgIsTitleTokenMarker(c) || c == L'\r')
                {
                    ++i;
                    continue;
                }
                if (c == L'<')
                {
                    const size_t end = TgTagEnd(html, i);
                    if (end == std::wstring_view::npos)
                    {
                        run += L"&lt;"; // never from our builders (they escape '<'): shown as text, not as a broken tag
                        ++i;
                        continue;
                    }
                    const std::wstring_view tag = html.substr(i, end - i);
                    const bool closing = tag.size() > 1 && tag[1] == L'/';
                    const bool selfClosing = tag.size() > 2 && tag[tag.size() - 2] == L'/';
                    const std::wstring name = TgTagName(tag);
                    if (blocks && !closing && open.empty() && (name == L"blockquote" || name == L"pre"))
                    {
                        // A block: the paragraph before it ends, and the block goes whole. Our builders write these tags in lower
                        // case and never nest a quote, so the first closing tag is this block's.
                        const std::wstring closeTag = L"</" + name + L">";
                        const size_t closeAt = html.find(closeTag, end);
                        const size_t innerEnd = closeAt == std::wstring_view::npos ? n : closeAt;
                        flush();
                        std::wstring_view inner = html.substr(end, innerEnd - end);
                        out += tag;
                        if (name == L"pre")
                        {
                            out += TgRenderTitleTokensClassic(inner); // code keeps its line breaks; a title inside code stays text
                        }
                        else
                        {
                            // The quote's body: one run whose line breaks are "<br>" (the docs' rich quote is written that way).
                            while (!inner.empty() && (inner.front() == L'\n' || inner.front() == L'\r'))
                            {
                                inner.remove_prefix(1);
                            }
                            while (!inner.empty() && (inner.back() == L'\n' || inner.back() == L'\r'))
                            {
                                inner.remove_suffix(1);
                            }
                            std::wstring body = TgRichFromClassicCore(inner, false, botUsername);
                            TgTrimRichBreaks(body);
                            out += body;
                        }
                        out += closeTag;
                        i = closeAt == std::wstring_view::npos ? n : closeAt + closeTag.size();
                        if (i < n && html[i] == L'\n')
                        {
                            ++i; // the line break that ends the block's line belongs to the block
                        }
                        continue;
                    }
                    if (closing)
                    {
                        for (size_t k = open.size(); k-- > 0;)
                        {
                            if (open[k].first == name)
                            {
                                open.erase(open.begin() + static_cast<std::ptrdiff_t>(k));
                                break;
                            }
                        }
                    }
                    else if (!selfClosing && TgIsInlineTag(name))
                    {
                        open.emplace_back(name, std::wstring{ tag });
                    }
                    run += tag;
                    i = end;
                    continue;
                }
                if (c == L'\n')
                {
                    size_t breaks = 0;
                    while (i < n && (html[i] == L'\n' || html[i] == L'\r'))
                    {
                        breaks += html[i] == L'\n' ? 1 : 0;
                        ++i;
                    }
                    if (blocks && breaks >= 2 && open.empty())
                    {
                        flush(); // a blank line: the paragraph ends
                    }
                    else
                    {
                        run += breaks >= 2 ? L"<br><br>" : L"<br>"; // inside formatting a paragraph cannot end: two breaks
                    }
                    continue;
                }
                run += c;
                ++i;
            }
            if (blocks)
            {
                flush();
                return out;
            }
            return TgDropEmptyInlinePairs(std::move(run));
        }
    }

    /// <summary>
    /// A classic Telegram HTML message as RICH-message HTML (§21.15), its title tokens as chips. Measured on the dev bot
    /// (thread 26785, 2026-10-17): rich HTML reads a raw line break as a space and runs the whole text into one paragraph
    /// (message 907), so the structure is made explicit — a blank line ends a paragraph ("&lt;p&gt;"), a line break is
    /// "&lt;br&gt;" (message 908: kept as a break), a quote or a code block is a block of its own. Every other tag (b, i, u, s,
    /// code, a, tg-spoiler — all in the rich tag set) and every entity stays as written. A chip is lifted out of the inline
    /// formatting around it (closed before it, opened again after it; the empty pairs that leaves are dropped).
    /// </summary>
    /// <param name="html">Classic Telegram HTML as the builders write it, with title tokens.</param>
    /// <param name="botUsername">§21.17: the bot's username — a title that names its topic becomes a URL chip that opens it;
    /// "" (the default) = every chip copies its title, the §21.15 render byte for byte.</param>
    /// <returns>Rich-message HTML for rich_message.html ("" for a text with nothing visible).</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgRichHtmlFromClassic(std::wstring_view html, std::wstring_view botUsername = {})
    {
        return detail::TgRichFromClassicCore(html, true, botUsername);
    }

    /// <summary>
    /// A title ROW (§21.54: a title token, usually with the ⤴ lift) as INLINE rich HTML — the chip, and the lift after it — with no
    /// paragraph around it: what a rich MARKDOWN message (Claude's own text, MessagingService::_sendRich) takes as inline HTML.
    /// Telegram's rich Markdown "can contain arbitrary HTML", and a &lt;tg-button&gt; that opens a line followed by text is an inline
    /// tag of that line's paragraph, not an HTML block (GFM's block rule needs the opening tag alone on its line) — measured
    /// 2026-11-14 on the dev bot: both buttons came back as one paragraph, the row first and the row after a header line alike.
    /// </summary>
    /// <param name="rowToken">The row: Telegram HTML holding title tokens (TopicTitleRow's token, alone).</param>
    /// <param name="botUsername">The bot's username for the chip's topic link ("" = a copy chip; the lift needs none).</param>
    /// <returns>Inline rich HTML ("" for an empty row).</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgTitleRowRichInline(std::wstring_view rowToken, std::wstring_view botUsername = {})
    {
        if (rowToken.empty())
        {
            return {};
        }
        // blocks == false: one inline run, no <p> around it — the caller places it in its own Markdown paragraph or line.
        return detail::TgRichFromClassicCore(rowToken, false, botUsername);
    }

    /// <summary>
    /// A moment as a LOCAL clock time for a message that is edited in place: "19:04" when it falls on the same
    /// local calendar day as <paramref name="nowMs"/>, else "16 Oct 19:04". Use it, never a relative span, in
    /// any text the bot re-renders and compares (the topic card, an idle note): a span ("3m", "45s") changes
    /// every minute or every render, so 47 cards re-edited themselves 47 times a minute and Telegram answered
    /// with a 429 and a 21-minute `retry_after` (2026-10-16); a clock time changes once, at the next midnight.
    /// </summary>
    /// <param name="unixMs">The moment (Unix ms).</param>
    /// <param name="nowMs">The clock the "same day" test is made against (Unix ms).</param>
    /// <returns>"HH:MM" or "D Mon HH:MM" in local time; "?" when the CRT cannot convert the moment.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TgClockText(int64_t unixMs, int64_t nowMs)
    {
        const auto toLocal = [](int64_t ms, std::tm& out) noexcept -> bool {
            const time_t t = static_cast<time_t>(ms / 1000);
            return localtime_s(&out, &t) == 0; // the CRT's thread-safe form; it writes nothing on failure
        };
        std::tm when{};
        std::tm now{};
        if (!toLocal(unixMs, when))
        {
            return L"?";
        }
        const auto two = [](int v) { return (v < 10 ? L"0" : L"") + std::to_wstring(v); };
        std::wstring clock = two(when.tm_hour) + L":" + two(when.tm_min);
        if (toLocal(nowMs, now) && now.tm_year == when.tm_year && now.tm_yday == when.tm_yday)
        {
            return clock;
        }
        static constexpr const wchar_t* kMonths[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
        const int mon = when.tm_mon >= 0 && when.tm_mon < 12 ? when.tm_mon : 0;
        return std::to_wstring(when.tm_mday) + L" " + kMonths[mon] + L" " + clock;
    }

    /// <summary>
    /// Telegram HTML back to plain text: the tags this header emits are dropped and the three entities
    /// `TgEscapeHtml` writes are turned back. For text that is REUSED as data — the recap's "last reply" head
    /// taken from a message already rendered for Telegram — never for display (a `<pre>` block loses its line
    /// structure only in the sense that nothing marks it any more).
    /// </summary>
    /// <param name="html">Telegram HTML as this header produces it.</param>
    /// <returns>The text without tags, entities unescaped.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgStripTags(std::wstring_view html)
    {
        std::wstring out;
        out.reserve(html.size());
        bool inTag = false;
        for (size_t i = 0; i < html.size(); ++i)
        {
            const wchar_t c = html[i];
            if (c == L'<')
            {
                inTag = true;
            }
            else if (c == L'>' && inTag)
            {
                inTag = false;
            }
            else if (!inTag)
            {
                out += c;
            }
        }
        // The entities, longest first so "&amp;lt;" (an escaped "&lt;") comes back as "&lt;", not "<".
        const auto replaceAll = [&out](std::wstring_view from, std::wstring_view to) {
            size_t pos = 0;
            while ((pos = out.find(from, pos)) != std::wstring::npos)
            {
                out.replace(pos, from.size(), to);
                pos += to.size();
            }
        };
        replaceAll(L"&lt;", L"<");
        replaceAll(L"&gt;", L">");
        replaceAll(L"&amp;", L"&");
        return out;
    }

    /// <summary>
    /// Formats a duration for a one-shot reply line: "3m", "1h12m", "2d4h", "45s". Never in a text that is re-rendered
    /// and compared (the card): a span changes every minute — use TgClockText there.
    /// </summary>
    /// <param name="ms">The span in milliseconds; a negative value reads as 0.</param>
    /// <returns>The short text.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    inline std::wstring TgShortSpan(int64_t ms)
    {
        if (ms < 0)
        {
            ms = 0;
        }
        const int64_t s = ms / 1000;
        if (s < 60)
        {
            return std::to_wstring(s) + L"s";
        }
        const int64_t m = s / 60;
        if (m < 60)
        {
            return std::to_wstring(m) + L"m";
        }
        const int64_t h = m / 60;
        if (h < 24)
        {
            return std::to_wstring(h) + L"h" + (m % 60 ? std::to_wstring(m % 60) + L"m" : std::wstring{});
        }
        const int64_t d = h / 24;
        return std::to_wstring(d) + L"d" + (h % 24 ? std::to_wstring(h % 24) + L"h" : std::wstring{});
    }

    /// <summary>
    /// The LOCAL calendar day of a moment as a number, yyyymmdd — what a history replay compares to put a day line
    /// between turns of different days (MESSAGING.md §21.9).
    /// </summary>
    /// <param name="unixMs">The moment (Unix ms); &lt;= 0 = unknown.</param>
    /// <returns>yyyymmdd; 0 when the moment is unknown or the CRT cannot convert it.</returns>
    inline int64_t TgDayKey(int64_t unixMs) noexcept
    {
        if (unixMs <= 0)
        {
            return 0;
        }
        const time_t t = static_cast<time_t>(unixMs / 1000);
        std::tm when{};
        if (localtime_s(&when, &t) != 0) // the CRT's thread-safe form; it writes nothing on failure
        {
            return 0;
        }
        return static_cast<int64_t>(when.tm_year + 1900) * 10000 + static_cast<int64_t>(when.tm_mon + 1) * 100 + when.tm_mday;
    }

    /// <summary>A history replay's day line: the LOCAL day of a moment, "Fri 16 Oct 2026".</summary>
    /// <param name="unixMs">The moment (Unix ms).</param>
    /// <returns>The day; "?" when the CRT cannot convert the moment.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TgDayText(int64_t unixMs)
    {
        const time_t t = static_cast<time_t>(unixMs / 1000);
        std::tm when{};
        if (unixMs <= 0 || localtime_s(&when, &t) != 0)
        {
            return L"?";
        }
        static constexpr const wchar_t* kDays[] = { L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat" };
        static constexpr const wchar_t* kMonths[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
        const int wday = when.tm_wday >= 0 && when.tm_wday < 7 ? when.tm_wday : 0;
        const int mon = when.tm_mon >= 0 && when.tm_mon < 12 ? when.tm_mon : 0;
        return std::wstring{ kDays[wday] } + L" " + std::to_wstring(when.tm_mday) + L" " + kMonths[mon] + L" " + std::to_wstring(when.tm_year + 1900);
    }
}
