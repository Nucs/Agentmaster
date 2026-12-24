// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TEAMS_CHANNEL.md: the bot-less Teams connector's PURE core (header-only, no Win32, no I/O; tested by
// tests\tests_teams.cpp). The connector writes AS THE OWNER through Microsoft Graph into one private channel: a thread per
// session (the root post is the session's card), emoji reactions as the buttons, an @mention of the owner as the alert,
// and polling for the owner's replies and reactions. Everything here decides or formats; TeamsService does the calls.
//
//   1. Text helpers: UTF-8 <-> UTF-16, Base64url, Graph's ISO times, the plain text of a Teams HTML body.
//   2. Emoji: the legend's emoji in the exact forms Graph accepts, the keycaps, the comparison without U+FE0F; the three
//      SIGNS every post of Agentmaster's starts with, and the signing of a post body (TEAMS_CHANNEL.md section 15.2).
//   3. Actions: which emoji on which kind of message is which action (TEAMS_CHANNEL.md §8), and which need a confirm.
//   4. The legend post and the session card (subject, body, the card's own legend line, the change hash).
//   5. Post bodies: the Graph JSON of a post, with the owner's @mention and the importance of an alert (§6.4).
//   6. Telegram HTML -> Teams HTML, and a post split under Graph's size limit (§6.2).
//   7. The poll's cadence (§7.3).
//   8. Reactions: read from a message, compared with the last read, and the journal of Agentmaster's own.
//   9. Tokens: the JWT claims a token carries, and which token may make which Graph call (§4.2).
//  10. Inbound messages: parsed; whose message one is (ClassifyInbound: the sign rule, section 15.2); what its age lets it
//      do (ClassifyAge, section 15.9); and the rule for "the owner wrote a new post" (§7.2, §9.1).
//  11. The channel state and its document (the row store's rows, TEAMS_CHANNEL.md section 15.11): threads, watched
//      messages, the journal of Agentmaster's own reactions, the delta link; what leaves the state, and when.
//  12. Graph addresses (a token only ever goes to Graph), the paths of a channel's messages, the sign-in forms, errors.
//  13. The sign-in's answers: the device code, the token endpoint, where a sign-in stands, the Azure CLI's output.
//  14. The refresh token's parts in Credential Manager (one credential holds 2,560 bytes).
//  15. Pacing (the send gap, retries, a 429, a 403's memory), the state store's name, the cog's status line.
//  16. The service's settings (TeamsConfig from AppSettings) and when a change restarts it.
//  17. Threads, the card and the mirror: who gets a thread, the card's facts from a session, the posts' Teams forms, the
//      live mirror's decisions (held texts, the final reply, alerts, the commit that never passes a held text), the
//      history's packing and where it hands over to the live mirror.
//  18. Inbound: a delta page, a session thread's paged read against its memory (section 15.8), the owner's new replies
//      in a thread with one time mark, a prompt's status emoji, the backlog offer, the answers to refused commands and the
//      commands' help.
//  19. Emoji actions: the confirm of a restart or a park mid-turn, the screen's text as a post, what is not here yet.
//  20. Pictures in a post: Base64, and a reply that shows a PNG as its own hosted content.
//  21. A new session from a new post: the folder step's text and the payload its watch keeps.
//  22. The whole conversation as pictures (📜, /allscreen): the part height, the captions, the cut notice, the usage.
//  23. A fork from Teams (🔀, /forksession): the situations, what each answer launches, the question, its payload.
//  24. The 🔎 Search thread: its root, an answer's lines, a reply classified.
//  25. One install per channel, the channel's kind, how much Teams may do, lost capabilities (sections 15.3 to 15.6, 15.10).
//  26. The row store: a card's footer and its reader, and a lost store's threads found again (section 15.11).
//  27. Claude's questions answered from Teams (section 15.12): a question as a reply with its legend, the answers step,
//      a typed reply read ("2: words", "1,3"), a pick and a reply applied, the decision for the question hook, the
//      watches' payload, and where an answer came from.
//  28. The conversation hold, the automatic restart, /retitle, /note and /btw (section 15.12): the hold's notice and
//      which notices are due, the answers to the card's restart emoji, and each command's texts.
//  29. The cog's channel list and the PC's notification of a lost reader (sections 15.4, 15.10): the two list requests
//      and their readers, the list's order, a channel's line, the line under the list, the notification's two texts.

#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AskQuestion.h" // Claude Code's question dialog: its questions, the answers composed as the PC composes them, the hook's decision lines (section 27; the Telegram bot's pure core, called, not copied)
#include "ConversationHold.h" // ConversationHoldFile: what a waiting gate's HELD file says, for the hold's notice (section 28)
#include "InterruptedTurns.h" // ForkTurnChoice: what a fork question's answers launch (section 23)
#include "Json.h"
#include "MessagingBtw.h" // ParseBtwMessage, BtwTokenCount: /btw's reading and the answer's footer (section 28; the Telegram bot's own rules, called, not copied)
#include "MessagingCardEdits.h" // DecideCardEdit, CardContextWorthAnEdit: which card edits are worth a call (section 17; the Telegram bot's own rules, called, not copied)
#include "MessagingHold.h" // Msg::HoldStartAnywayResult: what a start of a held tab came to (section 28)
#include "MessagingModels.h" // StateGlyph, StateLabel, TopicDisplayName, TgTitleColorSquare, TgEscapeHtml, CardButtonFacts, CardAutoRestartLine
#include "MessagingNewThreadWizard.h" // the model step's list, the window step's plan, a typed model id (section 21; the Telegram wizard's own rules, called, not copied)
#include "MessagingNote.h" // ParseNoteCommandArgs, ComposeWindowNote: /note's reading and "add a line" (section 28; the Telegram bot's own rules, called, not copied)
#include "MessagingQueueTickets.h" // DecideQueuedEdit: an edit of a waiting reply is read like a typed reply (section 18; the Telegram bot's own rule, called, not copied)
#include "SessionModels.h"
#include "Sha256.h" // Sha256Hex: an install's id in the channel (section 25)

namespace Agentmaster::Teams
{
    // ===== 1. Text helpers =================================================================================================

    /// <summary>
    /// The number of UTF-8 bytes a UTF-16 text takes, counted without building it: Graph limits a post by its size on the
    /// wire (JSON in UTF-8), and the split (§6.2) measures every piece with this. A lone surrogate counts as U+FFFD (3 bytes),
    /// which is what Utf8FromUtf16 writes for it.
    /// </summary>
    /// <param name="w">The text.</param>
    /// <returns>Its size in UTF-8 bytes.</returns>
    inline size_t Utf8Length(std::wstring_view w) noexcept
    {
        size_t n = 0;
        for (size_t i = 0; i < w.size(); ++i)
        {
            const uint32_t c = static_cast<uint16_t>(w[i]);
            if (c < 0x80)
            {
                n += 1;
            }
            else if (c < 0x800)
            {
                n += 2;
            }
            else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size() && static_cast<uint16_t>(w[i + 1]) >= 0xDC00 &&
                     static_cast<uint16_t>(w[i + 1]) <= 0xDFFF)
            {
                // A valid surrogate pair: one code point above U+FFFF, 4 bytes.
                n += 4;
                ++i;
            }
            else
            {
                // A BMP code point, or a lone surrogate written as U+FFFD: 3 bytes either way.
                n += 3;
            }
        }
        return n;
    }

    /// <summary>
    /// UTF-16 to UTF-8: what goes on the wire to Graph. A lone surrogate becomes U+FFFD, the same rule as the Telegram
    /// connector's FlUtf8 (a text that cannot round-trip is never sent half-broken).
    /// </summary>
    /// <param name="w">The text.</param>
    /// <returns>The UTF-8 bytes.</returns>
    /// <exception cref="std::bad_alloc">If the bytes cannot be allocated.</exception>
    inline std::string Utf8FromUtf16(std::wstring_view w)
    {
        std::string out;
        out.reserve(w.size() + w.size() / 2);
        for (size_t i = 0; i < w.size(); ++i)
        {
            uint32_t cp = static_cast<uint16_t>(w[i]);
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < w.size())
            {
                const uint32_t lo = static_cast<uint16_t>(w[i + 1]);
                if (lo >= 0xDC00 && lo <= 0xDFFF)
                {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    ++i;
                }
                else
                {
                    cp = 0xFFFD;
                }
            }
            else if (cp >= 0xD800 && cp <= 0xDFFF)
            {
                cp = 0xFFFD;
            }
            if (cp < 0x80)
            {
                out.push_back(static_cast<char>(cp));
            }
            else if (cp < 0x800)
            {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            else if (cp < 0x10000)
            {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            else
            {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }
        return out;
    }

    /// <summary>
    /// UTF-8 to UTF-16: what Graph's answers and a token's claims become. A malformed or cut sequence becomes U+FFFD and the
    /// decoding goes on at the next byte, so one bad byte never hides the rest of an answer.
    /// </summary>
    /// <param name="s">The UTF-8 bytes.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring Utf16FromUtf8(std::string_view s)
    {
        std::wstring out;
        out.reserve(s.size());
        size_t i = 0;
        while (i < s.size())
        {
            const unsigned char lead = static_cast<unsigned char>(s[i]);
            uint32_t cp = 0xFFFD;
            size_t len = 1;
            if (lead < 0x80)
            {
                cp = lead;
            }
            else if ((lead & 0xE0) == 0xC0)
            {
                len = 2;
                cp = lead & 0x1F;
            }
            else if ((lead & 0xF0) == 0xE0)
            {
                len = 3;
                cp = lead & 0x0F;
            }
            else if ((lead & 0xF8) == 0xF0)
            {
                len = 4;
                cp = lead & 0x07;
            }
            if (len > 1)
            {
                if (i + len > s.size())
                {
                    // A sequence cut by the end of the input: one replacement character, then the next byte.
                    cp = 0xFFFD;
                    len = 1;
                }
                else
                {
                    for (size_t k = 1; k < len; ++k)
                    {
                        const unsigned char cont = static_cast<unsigned char>(s[i + k]);
                        if ((cont & 0xC0) != 0x80)
                        {
                            cp = 0xFFFD;
                            len = 1;
                            break;
                        }
                        cp = (cp << 6) | (cont & 0x3F);
                    }
                }
            }
            if (cp >= 0x10000 && cp <= 0x10FFFF)
            {
                cp -= 0x10000;
                out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
                out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
            }
            else if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            {
                out.push_back(L'\xFFFD');
            }
            else
            {
                out.push_back(static_cast<wchar_t>(cp));
            }
            i += len;
        }
        return out;
    }

    /// <summary>
    /// Base64url (RFC 4648 §5) to bytes, padding optional: a JWT's payload (§9). The standard alphabet's '+' and '/' are
    /// read too, so a token copied through a tool that rewrote it still decodes.
    /// </summary>
    /// <param name="s">The encoded text.</param>
    /// <returns>The bytes, or nothing when a character is outside both alphabets.</returns>
    /// <exception cref="std::bad_alloc">If the bytes cannot be allocated.</exception>
    inline std::optional<std::string> Base64UrlDecode(std::string_view s)
    {
        std::string out;
        out.reserve(s.size() * 3 / 4 + 3);
        uint32_t acc = 0;
        int bits = 0;
        for (const char c : s)
        {
            if (c == '=')
            {
                break;
            }
            int v = -1;
            if (c >= 'A' && c <= 'Z')
            {
                v = c - 'A';
            }
            else if (c >= 'a' && c <= 'z')
            {
                v = c - 'a' + 26;
            }
            else if (c >= '0' && c <= '9')
            {
                v = c - '0' + 52;
            }
            else if (c == '-' || c == '+')
            {
                v = 62;
            }
            else if (c == '_' || c == '/')
            {
                v = 63;
            }
            if (v < 0)
            {
                return std::nullopt;
            }
            // Six bits in; a byte out every time eight are waiting. The high bits that overflow `acc` are already written.
            acc = (acc << 6) | static_cast<uint32_t>(v);
            bits += 6;
            if (bits >= 8)
            {
                bits -= 8;
                out.push_back(static_cast<char>((acc >> bits) & 0xFF));
            }
        }
        return out;
    }

    /// <summary>
    /// The days from 1970-01-01 to a civil date (proleptic Gregorian; H. Hinnant's days_from_civil): the clock of Graph's
    /// ISO times without the C runtime's time zone.
    /// </summary>
    /// <param name="y">The year.</param>
    /// <param name="m">The month, 1-12.</param>
    /// <param name="d">The day, 1-31.</param>
    /// <returns>The day number (0 = 1970-01-01).</returns>
    inline int64_t DaysFromCivil(int64_t y, int m, int d) noexcept
    {
        y -= (m <= 2) ? 1 : 0;
        const int64_t era = (y >= 0 ? y : y - 399) / 400;
        const int64_t yoe = y - era * 400; // [0, 399]
        const int64_t mp = (m + 9) % 12; // March = 0 … February = 11
        const int64_t doy = (153 * mp + 2) / 5 + d - 1; // [0, 365]
        const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; // [0, 146096]
        return era * 146097 + doe - 719468;
    }

    /// <summary>
    /// A Graph time ("2026-11-18T11:42:29.199Z", any number of fraction digits, or an offset "+02:00") as Unix ms. Graph
    /// writes UTC with "Z"; the offset form is read for safety.
    /// </summary>
    /// <param name="iso">The time.</param>
    /// <returns>Unix ms, or 0 when the text is not such a time (0 never counts as "newer").</returns>
    inline int64_t ParseGraphTimeMs(std::wstring_view iso) noexcept
    {
        // Reads `count` digits at `at` into `out`; false when one is not a digit or the text is too short.
        const auto digits = [&](size_t at, size_t count, int64_t& out) noexcept {
            if (at + count > iso.size())
            {
                return false;
            }
            out = 0;
            for (size_t k = 0; k < count; ++k)
            {
                const wchar_t c = iso[at + k];
                if (c < L'0' || c > L'9')
                {
                    return false;
                }
                out = out * 10 + (c - L'0');
            }
            return true;
        };
        int64_t y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
        if (!digits(0, 4, y) || iso.size() < 19 || iso[4] != L'-' || !digits(5, 2, mo) || iso[7] != L'-' || !digits(8, 2, d) ||
            (iso[10] != L'T' && iso[10] != L't' && iso[10] != L' ') || !digits(11, 2, h) || iso[13] != L':' || !digits(14, 2, mi) ||
            iso[16] != L':' || !digits(17, 2, s))
        {
            return 0;
        }
        if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60)
        {
            return 0;
        }
        size_t at = 19;
        int64_t ms = 0;
        if (at < iso.size() && iso[at] == L'.')
        {
            // The first three fraction digits are the ms; any more are read past.
            ++at;
            int taken = 0;
            while (at < iso.size() && iso[at] >= L'0' && iso[at] <= L'9')
            {
                if (taken < 3)
                {
                    ms = ms * 10 + (iso[at] - L'0');
                    ++taken;
                }
                ++at;
            }
            while (taken < 3)
            {
                ms *= 10;
                ++taken;
            }
        }
        int64_t offsetMs = 0;
        if (at < iso.size() && (iso[at] == L'+' || iso[at] == L'-'))
        {
            int64_t oh = 0, om = 0;
            if (digits(at + 1, 2, oh) && at + 3 < iso.size() && iso[at + 3] == L':' && digits(at + 4, 2, om))
            {
                offsetMs = (oh * 60 + om) * 60'000 * (iso[at] == L'+' ? 1 : -1);
            }
        }
        const int64_t days = DaysFromCivil(y, static_cast<int>(mo), static_cast<int>(d));
        return ((days * 24 + h) * 60 + mi) * 60'000 + s * 1000 + ms - offsetMs;
    }

    namespace detail
    {
        /// <summary>
        /// The lower-case name of an HTML tag ("&lt;Pre class=x&gt;" → "pre", "&lt;/p&gt;" → "/p", "&lt;br/&gt;" → "br"): what the
        /// adapter, the split and the plain-text reader decide by. ASCII letters only are folded; HTML tag names are ASCII.
        /// </summary>
        /// <param name="tag">The whole tag, from '&lt;' to '&gt;'.</param>
        /// <returns>The name, with a leading '/' for a closing tag.</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
        inline std::wstring TagNameLower(std::wstring_view tag)
        {
            std::wstring name;
            size_t i = 1;
            if (i < tag.size() && tag[i] == L'/')
            {
                name.push_back(L'/');
                ++i;
            }
            while (i < tag.size())
            {
                const wchar_t c = tag[i];
                if (c == L'>' || c == L'/' || c == L' ' || c == L'\t' || c == L'\r' || c == L'\n')
                {
                    break;
                }
                name.push_back((c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c);
                ++i;
            }
            return name;
        }

        /// <summary>Is a character white space for the trims here (space, tab, CR, LF, NBSP)?</summary>
        /// <param name="c">The character.</param>
        /// <returns>True for white space.</returns>
        inline bool IsSpace(wchar_t c) noexcept
        {
            return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\xA0';
        }

        /// <summary>A text without the white space at both ends (IsSpace).</summary>
        /// <param name="s">The text.</param>
        /// <returns>The trimmed text.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        inline std::wstring Trim(std::wstring_view s)
        {
            size_t a = 0;
            size_t b = s.size();
            while (a < b && IsSpace(s[a]))
            {
                ++a;
            }
            while (b > a && IsSpace(s[b - 1]))
            {
                --b;
            }
            return std::wstring{ s.substr(a, b - a) };
        }

        /// <summary>Appends a code point (any plane) as UTF-16; one outside Unicode becomes U+FFFD.</summary>
        /// <param name="out">The text to append to.</param>
        /// <param name="cp">The code point.</param>
        /// <exception cref="std::bad_alloc">If the text cannot grow.</exception>
        inline void AppendCodePoint(std::wstring& out, uint32_t cp)
        {
            if (cp >= 0x10000 && cp <= 0x10FFFF)
            {
                cp -= 0x10000;
                out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
                out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
            }
            else if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) || cp == 0)
            {
                out.push_back(L'\xFFFD');
            }
            else
            {
                out.push_back(static_cast<wchar_t>(cp));
            }
        }

        /// <summary>
        /// Escapes text for an HTML attribute value in double quotes (an href): &amp;, &lt;, &gt;, " and '. The Telegram
        /// escaper (TgEscapeHtml) leaves quotes alone, which is right for text and wrong inside an attribute.
        /// </summary>
        /// <param name="s">The value.</param>
        /// <returns>The escaped value.</returns>
        /// <exception cref="std::bad_alloc">If the value cannot be allocated.</exception>
        inline std::wstring EscapeAttribute(std::wstring_view s)
        {
            std::wstring out;
            out.reserve(s.size() + 8);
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
                case L'"':
                    out += L"&quot;";
                    break;
                case L'\'':
                    out += L"&#39;";
                    break;
                default:
                    out.push_back(c);
                    break;
                }
            }
            return out;
        }

        /// <summary>
        /// The value of one attribute of an HTML tag, as written (entities not decoded): `alt` of
        /// `&lt;emoji id="1f916_robot" alt="🤖" title="Robot"&gt;`. The attributes are read one after the other, so a name that
        /// only appears INSIDE another attribute's value (`title="alt=x"`) is never taken for the attribute. The name is
        /// compared without case (ASCII); a value may be in double quotes, in single quotes, or bare.
        /// </summary>
        /// <param name="tag">The whole tag, from '&lt;' to '&gt;'.</param>
        /// <param name="name">The attribute's name, in lower case ("alt").</param>
        /// <returns>The value; "" when the tag has no such attribute, or the attribute has no value.</returns>
        /// <exception cref="std::bad_alloc">If the value cannot be allocated.</exception>
        inline std::wstring TagAttribute(std::wstring_view tag, std::wstring_view name)
        {
            const auto isBlank = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
            size_t i = 1;
            // The tag's own name is not an attribute: skipped up to the first blank.
            while (i < tag.size() && !isBlank(tag[i]) && tag[i] != L'>')
            {
                ++i;
            }
            while (i < tag.size())
            {
                while (i < tag.size() && (isBlank(tag[i]) || tag[i] == L'/'))
                {
                    ++i;
                }
                if (i >= tag.size() || tag[i] == L'>')
                {
                    break;
                }
                std::wstring attr;
                while (i < tag.size() && !isBlank(tag[i]) && tag[i] != L'=' && tag[i] != L'>' && tag[i] != L'/')
                {
                    const wchar_t c = tag[i];
                    attr.push_back((c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c);
                    ++i;
                }
                while (i < tag.size() && isBlank(tag[i]))
                {
                    ++i;
                }
                std::wstring value;
                if (i < tag.size() && tag[i] == L'=')
                {
                    ++i;
                    while (i < tag.size() && isBlank(tag[i]))
                    {
                        ++i;
                    }
                    if (i < tag.size() && (tag[i] == L'"' || tag[i] == L'\''))
                    {
                        const wchar_t quote = tag[i];
                        const size_t end = tag.find(quote, i + 1);
                        if (end == std::wstring_view::npos)
                        {
                            return {}; // an unclosed value: nothing can be told about the rest of the tag
                        }
                        value = std::wstring{ tag.substr(i + 1, end - i - 1) };
                        i = end + 1;
                    }
                    else
                    {
                        while (i < tag.size() && !isBlank(tag[i]) && tag[i] != L'>')
                        {
                            value.push_back(tag[i]);
                            ++i;
                        }
                    }
                }
                if (attr.empty())
                {
                    ++i; // a stray character (a lone '='): stepped over, so the loop always moves on
                    continue;
                }
                if (attr == name)
                {
                    return value;
                }
            }
            return {};
        }
    }

    /// <summary>
    /// The plain text of a Teams message body (HTML): what the owner typed, as a prompt or a command (§7.5). Tags go; a line
    /// break, a paragraph end, a list item end and a table row end become a newline; the common entities and numeric
    /// references are decoded; the result is trimmed. A plain-text body (contentType "text") passes through unchanged but
    /// trimmed, as it has no tags.
    /// </summary>
    /// <remarks>
    /// Not an HTML parser: Teams writes simple, well-formed bodies (&lt;p&gt;, &lt;br&gt;, &lt;div&gt;, inline styles), and an
    /// unclosed '&lt;' ends the reading rather than guessing.
    /// An EMOJI is kept (TEAMS_CHANNEL.md §15.2): the Teams client stores one as an element, `&lt;emoji alt="🤖" …&gt;` or an
    /// `&lt;img&gt;` whose `itemtype` names an emoji, and the element's `alt` text is the character. Without it an emoji the
    /// owner typed would be missing from their prompt, and a sign or a marker emoji at a post's start would not be seen.
    /// </remarks>
    /// <param name="html">The body.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring PlainTextFromTeamsHtml(std::wstring_view html)
    {
        std::wstring out;
        out.reserve(html.size());
        size_t i = 0;
        while (i < html.size())
        {
            const wchar_t c = html[i];
            if (c == L'<')
            {
                const size_t close = html.find(L'>', i);
                if (close == std::wstring_view::npos)
                {
                    break;
                }
                const std::wstring_view tag = html.substr(i, close - i + 1);
                const std::wstring name = detail::TagNameLower(tag);
                if (name == L"br" || name == L"/p" || name == L"/div" || name == L"/li" || name == L"/tr" || name == L"/h1" ||
                    name == L"/h2" || name == L"/h3" || name == L"/blockquote" || name == L"/pre")
                {
                    out.push_back(L'\n');
                }
                else if (name == L"emoji" || (name == L"img" && detail::TagAttribute(tag, L"itemtype").find(L"Emoji") != std::wstring::npos))
                {
                    // The element's alt text is the emoji itself. It holds no tag, so reading it as a body only decodes an
                    // entity (a numeric reference) when Teams wrote one; a picture that is no emoji keeps no alt text.
                    const std::wstring alt = detail::TagAttribute(tag, L"alt");
                    if (!alt.empty() && alt.find(L'<') == std::wstring::npos)
                    {
                        out += PlainTextFromTeamsHtml(alt);
                    }
                }
                i = close + 1;
                continue;
            }
            if (c == L'&')
            {
                const size_t semi = html.find(L';', i);
                if (semi != std::wstring_view::npos && semi - i <= 10)
                {
                    const std::wstring_view ent = html.substr(i + 1, semi - i - 1);
                    bool decoded = true;
                    if (ent == L"amp")
                    {
                        out.push_back(L'&');
                    }
                    else if (ent == L"lt")
                    {
                        out.push_back(L'<');
                    }
                    else if (ent == L"gt")
                    {
                        out.push_back(L'>');
                    }
                    else if (ent == L"quot")
                    {
                        out.push_back(L'"');
                    }
                    else if (ent == L"apos")
                    {
                        out.push_back(L'\'');
                    }
                    else if (ent == L"nbsp")
                    {
                        out.push_back(L' ');
                    }
                    else if (ent.size() >= 2 && ent[0] == L'#')
                    {
                        // &#NNN; or &#xHH;
                        uint32_t cp = 0;
                        const bool hex = ent[1] == L'x' || ent[1] == L'X';
                        bool ok = ent.size() > (hex ? 2u : 1u);
                        for (size_t k = hex ? 2 : 1; ok && k < ent.size(); ++k)
                        {
                            const wchar_t d = ent[k];
                            uint32_t v = 0;
                            if (d >= L'0' && d <= L'9')
                            {
                                v = d - L'0';
                            }
                            else if (hex && d >= L'a' && d <= L'f')
                            {
                                v = d - L'a' + 10;
                            }
                            else if (hex && d >= L'A' && d <= L'F')
                            {
                                v = d - L'A' + 10;
                            }
                            else
                            {
                                ok = false;
                                break;
                            }
                            cp = cp * (hex ? 16 : 10) + v;
                            if (cp > 0x10FFFF)
                            {
                                ok = false;
                            }
                        }
                        if (ok)
                        {
                            detail::AppendCodePoint(out, cp);
                        }
                        else
                        {
                            decoded = false;
                        }
                    }
                    else
                    {
                        decoded = false;
                    }
                    if (decoded)
                    {
                        i = semi + 1;
                        continue;
                    }
                }
            }
            out.push_back(c);
            ++i;
        }
        return detail::Trim(out);
    }

    // ===== 2. Emoji =========================================================================================================
    //
    // Graph checks a reaction against the Teams emoji set and refuses a form without its variation selector (🖼 without
    // U+FE0F answered 400, TEAMS.md §15.4), so every emoji Agentmaster SENDS is written here in its fully qualified form,
    // and every emoji it READS is compared through NormalizeEmoji, which drops the selectors.

    inline constexpr std::wstring_view kEmojiScreen = L"\U0001F5BC\uFE0F"; // 🖼️ a card: send the screen
    inline constexpr std::wstring_view kEmojiStatus = L"\U0001F4CA"; // 📊 a card: /status
    inline constexpr std::wstring_view kEmojiEsc = L"\U0001F6D1"; // 🛑 a card: one Esc into the running turn
    inline constexpr std::wstring_view kEmojiEnter = L"↩\uFE0F"; // ↩️ a card: the RAW Enter key, whatever the screen shows (TEAMS_CHANNEL.md 15.9: it sends the prompt in the box, or takes a dialog's highlighted choice)
    inline constexpr std::wstring_view kEmojiAllScreen = L"\U0001F4DC"; // 📜 a card: the whole conversation as pictures
    inline constexpr std::wstring_view kEmojiFork = L"\U0001F500"; // 🔀 a card: fork the session
    inline constexpr std::wstring_view kEmojiPark = L"\U0001F319"; // 🌙 a card: park (deactivate) the tab
    inline constexpr std::wstring_view kEmojiWake = L"☀\uFE0F"; // ☀️ a card: wake a parked tab
    inline constexpr std::wstring_view kEmojiRestart = L"\U0001F504"; // 🔄 a card: restart the session (always confirmed)
    inline constexpr std::wstring_view kEmojiYes = L"✅"; // ✅ a question's send, a confirm's yes, a backlog's send
    inline constexpr std::wstring_view kEmojiNo = L"❌"; // ❌ a question's cancel, a queued prompt's unqueue, a backlog's drop
    inline constexpr std::wstring_view kEmojiNew = L"➕"; // ➕ the legend: start a new session
    inline constexpr std::wstring_view kEmojiKeycapTen = L"\U0001F51F"; // 🔟 the tenth option (1️⃣–9️⃣ are built by KeycapEmoji)
    // TEAMS_CHANNEL.md 15.9, 15.12 (M15). Agentmaster never SETS these: it reads the owner's and removes them in the form it read.
    inline constexpr std::wstring_view kEmojiSendNow = L"\u26A1"; // the owner's waiting reply: send it now (/steer's path)
    inline constexpr std::wstring_view kEmojiMoveFirst = L"\u23EB"; // the owner's waiting reply: move it first in the queue
    inline constexpr std::wstring_view kEmojiStart = L"\u25B6\uFE0F"; // a conversation hold's notice: start the tab anyway
    inline constexpr std::wstring_view kEmojiRestartNow = L"\U0001F501"; // a card with an automatic restart planned: run it now
    inline constexpr std::wstring_view kEmojiStopRestart = L"\u270B"; // a card with an automatic restart planned: stop it

    // Agentmaster's own STATUS reactions on the owner's prompts (§6.1). None of them is an action on any kind of message, so
    // a status reaction that reads as the owner's (Agentmaster writes as the owner) can never run an action.
    inline constexpr std::wstring_view kEmojiSeen = L"\U0001F440"; // 👀 queued, and waiting for longer than kPromptSeenAfterMs (a prompt that goes at once never shows it)
    inline constexpr std::wstring_view kEmojiWorking = L"\U0001F468\u200D\U0001F4BB"; // 👨‍💻 its turn is running
    inline constexpr std::wstring_view kEmojiFromQueue = L"\U0001FAE1"; // 🫡 sent from the queue (it waited)
    inline constexpr std::wstring_view kEmojiDone = L"\U0001F44C"; // 👌 its turn ended; an action was done
    inline constexpr std::wstring_view kEmojiWarn = L"⚠\uFE0F"; // ⚠️ an error; an action was refused

    /// <summary>
    /// An emoji without its variation selectors (U+FE0F, U+FE0E): the form two emoji are compared in. Teams may report a
    /// reaction with or without the selector, and Agentmaster sends the selector form Graph insists on.
    /// </summary>
    /// <param name="emoji">The emoji.</param>
    /// <returns>The emoji without selectors.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring NormalizeEmoji(std::wstring_view emoji)
    {
        std::wstring out;
        out.reserve(emoji.size());
        for (const wchar_t c : emoji)
        {
            if (c != L'\xFE0F' && c != L'\xFE0E')
            {
                out.push_back(c);
            }
        }
        return out;
    }

    /// <summary>Are two emoji the same, selectors aside (NormalizeEmoji)?</summary>
    /// <param name="a">One emoji.</param>
    /// <param name="b">The other.</param>
    /// <returns>True when they are the same emoji.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline bool SameEmoji(std::wstring_view a, std::wstring_view b)
    {
        return NormalizeEmoji(a) == NormalizeEmoji(b);
    }

    /// <summary>
    /// The keycap emoji of an option number: 1️⃣–9️⃣ (the digit, U+FE0F, U+20E3 — the fully qualified form Graph accepts) and
    /// 🔟 for 10. A question offers at most ten options this way (AskUserQuestion offers at most four).
    /// </summary>
    /// <param name="n">The number, 1-10.</param>
    /// <returns>The emoji, or "" for a number outside 1-10.</returns>
    /// <exception cref="std::bad_alloc">If the emoji cannot be allocated.</exception>
    inline std::wstring KeycapEmoji(int n)
    {
        if (n >= 1 && n <= 9)
        {
            std::wstring s;
            s.push_back(static_cast<wchar_t>(L'0' + n));
            s.push_back(L'\xFE0F');
            s.push_back(L'\x20E3');
            return s;
        }
        if (n == 10)
        {
            return std::wstring{ kEmojiKeycapTen };
        }
        return {};
    }

    /// <summary>The option number a keycap emoji stands for (KeycapEmoji's inverse, selectors ignored).</summary>
    /// <param name="emoji">The emoji.</param>
    /// <returns>1-10, or nothing when the emoji is no keycap of 1-10.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline std::optional<int> KeycapNumber(std::wstring_view emoji)
    {
        const std::wstring e = NormalizeEmoji(emoji);
        if (e.size() == 2 && e[0] >= L'1' && e[0] <= L'9' && e[1] == L'\x20E3')
        {
            return static_cast<int>(e[0] - L'0');
        }
        if (e == NormalizeEmoji(kEmojiKeycapTen))
        {
            return 10;
        }
        return std::nullopt;
    }

    /// <summary>Is an emoji one of Agentmaster's own status reactions (👀 👨‍💻 🫡 👌 ⚠️), which are never actions?</summary>
    /// <param name="emoji">The emoji.</param>
    /// <returns>True for a status emoji.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline bool IsStatusEmoji(std::wstring_view emoji)
    {
        const std::wstring e = NormalizeEmoji(emoji);
        for (const std::wstring_view s : { kEmojiSeen, kEmojiWorking, kEmojiFromQueue, kEmojiDone, kEmojiWarn })
        {
            if (e == NormalizeEmoji(s))
            {
                return true;
            }
        }
        return false;
    }

    // ----- The three SIGNS (TEAMS_CHANNEL.md §15.2) -----
    //
    // Agentmaster and the owner write under ONE name, and a reply in a session's thread runs on the PC with the owner's
    // rights. So every post Agentmaster makes starts with one of three signs, and a message that starts with a sign is
    // never the owner's words. The rule needs no memory: a lost answer, a sleep of the PC, a restart or a lost state file
    // cannot turn Claude's own reply into the owner's prompt.

    /// <summary>🤖 Claude's words: a turn's final reply, a remark, a question, a plan, an API error.</summary>
    inline constexpr std::wstring_view kSignClaude = L"\U0001F916";
    /// <summary>👤 The owner's words that were written somewhere else (at the PC, in Telegram): the mirror's "You" lines.</summary>
    inline constexpr std::wstring_view kSignOwner = L"\U0001F464";
    /// <summary>⚙️ Agentmaster itself: an answer, a step, a notice, a card's body, the legend's body.</summary>
    inline constexpr std::wstring_view kSignAgentmaster = L"\u2699\uFE0F";

    /// <summary>
    /// The sign a text starts with (§15.2), white space before it skipped and variation selectors ignored (Teams may store
    /// ⚙️ with or without U+FE0F).
    /// </summary>
    /// <param name="plainText">A post's plain text (PlainTextFromTeamsHtml).</param>
    /// <returns>kSignClaude, kSignOwner or kSignAgentmaster; an empty view when the text starts with none of them.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline std::wstring_view SignOf(std::wstring_view plainText)
    {
        size_t at = 0;
        while (at < plainText.size() && detail::IsSpace(plainText[at]))
        {
            ++at;
        }
        // Only the text's first characters can be the sign: 8 units cover the longest sign with a selector.
        const std::wstring head = NormalizeEmoji(plainText.substr(at, 8));
        for (const std::wstring_view sign : { kSignClaude, kSignOwner, kSignAgentmaster })
        {
            const std::wstring s = NormalizeEmoji(sign);
            if (head.compare(0, s.size(), s) == 0)
            {
                return sign;
            }
        }
        return {};
    }

    /// <summary>Does a text start with one of Agentmaster's signs (SignOf)? Such a message is never the owner's words.</summary>
    /// <param name="plainText">A post's plain text.</param>
    /// <returns>True when it starts with a sign.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline bool StartsWithSign(std::wstring_view plainText)
    {
        return !SignOf(plainText).empty();
    }

    /// <summary>
    /// A post body that carries a sign (§15.2): the body as it is when its text starts with one already (the mirror's own
    /// "🤖 Claude" and "👤 You" lines do), else the sign, a space and the body. EVERY body Agentmaster sends goes through this
    /// (BuildPostJson, BuildImagePostJson), so no post can leave without a sign, whatever its builder forgot.
    /// </summary>
    /// <param name="html">The body's Teams HTML.</param>
    /// <param name="sign">The sign a body without one gets (a later part of a split post takes its first part's).</param>
    /// <returns>The signed body.</returns>
    /// <exception cref="std::bad_alloc">If the body cannot be allocated.</exception>
    inline std::wstring SignedPostHtml(std::wstring_view html, std::wstring_view sign = kSignAgentmaster)
    {
        // The body's first 512 units decide: a sign is at the very start, and a tag cut by the limit only ends the reading.
        if (StartsWithSign(PlainTextFromTeamsHtml(html.substr(0, 512))))
        {
            return std::wstring{ html };
        }
        std::wstring out{ sign.empty() ? kSignAgentmaster : sign };
        out += L" ";
        out += html;
        return out;
    }

    // ===== 3. Actions =======================================================================================================

    /// <summary>What a message in the channel is, for the reactions it takes (§8). Persisted by word (MessageKindWord).</summary>
    enum class MessageKind
    {
        /// <summary>A session thread's root: the card. Takes the card actions.</summary>
        SessionCard,
        /// <summary>A question (AskUserQuestion, an approval, a menu): takes the keycaps, ✅ and ❌.</summary>
        Question,
        /// <summary>A confirm request ("Restart …? React ✅ within 60 s"): takes ✅ and ❌.</summary>
        Confirm,
        /// <summary>The owner's prompt while it waits in the queue: takes ❌ (unqueue), ⚡ (send it now) and ⏫ (move it first).</summary>
        QueuedPrompt,
        /// <summary>The legend post: takes ➕ (a new session).</summary>
        Legend,
        /// <summary>The answer to a reply written while Agentmaster was closed: takes ✅ (send it) and ❌ (drop it).</summary>
        Backlog,
        /// <summary>A step of the new-session wizard (folder, model, window): takes the keycaps.</summary>
        Step,
        /// <summary>
        /// A fork question (🔀, HOOKS.md "Interrupted turns"): takes 1️⃣ (fork interrupted), 2️⃣ (fork uninterrupted) and ❌ (no
        /// fork). Persisted as "fork".
        /// </summary>
        ForkChoice,
        /// <summary>
        /// The notice that a session's tab waits at the conversation hold's gate (OBSERVER.md 22; TEAMS_CHANNEL.md 15.12):
        /// takes ▶️ (start the tab anyway). Persisted as "hold". Added LAST before Other: no code keeps a kind by its number.
        /// </summary>
        Hold,
        /// <summary>Anything else: takes nothing.</summary>
        Other
    };

    /// <summary>An action a reaction asks for (§8).</summary>
    enum class Action
    {
        /// <summary>No action: the emoji means nothing on this kind of message.</summary>
        None,
        /// <summary>🖼️: post the session's screen.</summary>
        Screen,
        /// <summary>📊: post the /status report.</summary>
        Status,
        /// <summary>🛑: one Esc into the running turn.</summary>
        Esc,
        /// <summary>↩️: one Enter on the prompt waiting in the box.</summary>
        Enter,
        /// <summary>📜: the whole conversation as pictures.</summary>
        AllScreen,
        /// <summary>🔀: fork the session.</summary>
        Fork,
        /// <summary>🌙: park the tab.</summary>
        Park,
        /// <summary>☀️: wake a parked tab.</summary>
        Wake,
        /// <summary>🔄: restart the session.</summary>
        Restart,
        /// <summary>A keycap: pick option ReactionAction::pick.</summary>
        Pick,
        /// <summary>✅: yes, send, confirm.</summary>
        Yes,
        /// <summary>❌: no, cancel, drop, unqueue.</summary>
        No,
        /// <summary>➕: start a new session.</summary>
        NewSession,
        /// <summary>⚡ on the owner's waiting reply: send its prompt now (TEAMS_CHANNEL.md 15.9).</summary>
        SendNow,
        /// <summary>⏫ on the owner's waiting reply: move its prompt first in the queue.</summary>
        MoveFirst,
        /// <summary>▶️ on a conversation hold's notice: start the tab anyway (TEAMS_CHANNEL.md 15.12).</summary>
        Start,
        /// <summary>🔁 on a card: run the planned automatic restart now.</summary>
        RestartNow,
        /// <summary>✋ on a card: stop the automatic restart of the session's error.</summary>
        StopRestart
    };

    /// <summary>The action of one reaction, with the option number of a pick.</summary>
    struct ReactionAction
    {
        /// <summary>The action (None = the reaction is ignored).</summary>
        Action action{ Action::None };
        /// <summary>The option number, 1-10, for Action::Pick; 0 otherwise.</summary>
        int pick{ 0 };
    };

    /// <summary>
    /// What an emoji asks for on a message of a given kind (§8, TEAMS.md §15.4's legend). Selectors are ignored. An emoji
    /// outside the kind's set — Agentmaster's own status emoji included — is no action, so a reaction meant as a feeling
    /// never runs anything.
    /// </summary>
    /// <param name="kind">The message's kind.</param>
    /// <param name="emoji">The reaction's emoji.</param>
    /// <returns>The action (None when it means nothing here).</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline ReactionAction ActionForReaction(MessageKind kind, std::wstring_view emoji)
    {
        const std::wstring e = NormalizeEmoji(emoji);
        const auto is = [&](std::wstring_view candidate) { return e == NormalizeEmoji(candidate); };
        ReactionAction r;
        switch (kind)
        {
        case MessageKind::SessionCard:
            if (is(kEmojiScreen))
            {
                r.action = Action::Screen;
            }
            else if (is(kEmojiStatus))
            {
                r.action = Action::Status;
            }
            else if (is(kEmojiEsc))
            {
                r.action = Action::Esc;
            }
            else if (is(kEmojiEnter))
            {
                r.action = Action::Enter;
            }
            else if (is(kEmojiAllScreen))
            {
                r.action = Action::AllScreen;
            }
            else if (is(kEmojiFork))
            {
                r.action = Action::Fork;
            }
            else if (is(kEmojiPark))
            {
                r.action = Action::Park;
            }
            else if (is(kEmojiWake))
            {
                r.action = Action::Wake;
            }
            else if (is(kEmojiRestart))
            {
                r.action = Action::Restart;
            }
            else if (is(kEmojiRestartNow))
            {
                r.action = Action::RestartNow;
            }
            else if (is(kEmojiStopRestart))
            {
                r.action = Action::StopRestart;
            }
            break;
        case MessageKind::Question:
        case MessageKind::Step:
            if (const auto n = KeycapNumber(e))
            {
                r.action = Action::Pick;
                r.pick = *n;
            }
            else if (kind == MessageKind::Question && is(kEmojiYes))
            {
                r.action = Action::Yes;
            }
            else if (kind == MessageKind::Question && is(kEmojiNo))
            {
                r.action = Action::No;
            }
            break;
        case MessageKind::Confirm:
        case MessageKind::Backlog:
            if (is(kEmojiYes))
            {
                r.action = Action::Yes;
            }
            else if (is(kEmojiNo))
            {
                r.action = Action::No;
            }
            break;
        case MessageKind::QueuedPrompt:
            if (is(kEmojiNo))
            {
                r.action = Action::No;
            }
            else if (is(kEmojiSendNow))
            {
                r.action = Action::SendNow;
            }
            else if (is(kEmojiMoveFirst))
            {
                r.action = Action::MoveFirst;
            }
            break;
        case MessageKind::Hold:
            if (is(kEmojiStart))
            {
                r.action = Action::Start;
            }
            break;
        case MessageKind::Legend:
            if (is(kEmojiNew))
            {
                r.action = Action::NewSession;
            }
            break;
        case MessageKind::ForkChoice:
            // Only the question's two numbers: a 3️⃣ means nothing here (the step's own keycaps go to MessageKind::Step).
            if (const auto pick = KeycapNumber(e); pick && (*pick == 1 || *pick == 2))
            {
                r.action = Action::Pick;
                r.pick = *pick;
            }
            else if (is(kEmojiNo))
            {
                r.action = Action::No;
            }
            break;
        case MessageKind::Other:
        default:
            break;
        }
        return r;
    }

    /// <summary>
    /// Does an action wait for a ✅ on a confirm reply (§8)? A restart always does (it ends a claude); a park does while a
    /// turn runs (it cuts the turn off), the same rule as Telegram's 🌙 ("asks first mid-turn").
    /// </summary>
    /// <param name="a">The action.</param>
    /// <param name="turnInFlight">A turn runs now (CardButtonFacts::turnInFlight).</param>
    /// <returns>True when Agentmaster asks first.</returns>
    inline bool ActionNeedsConfirm(Action a, bool turnInFlight) noexcept
    {
        return a == Action::Restart || (a == Action::Park && turnInFlight);
    }

    /// <summary>An action's word for the log and the replies ("screen", "restart", "pick", …).</summary>
    /// <param name="a">The action.</param>
    /// <returns>The word (a static string).</returns>
    inline const wchar_t* ActionWord(Action a) noexcept
    {
        switch (a)
        {
        case Action::Screen:
            return L"screen";
        case Action::Status:
            return L"status";
        case Action::Esc:
            return L"esc";
        case Action::Enter:
            return L"enter";
        case Action::AllScreen:
            return L"allscreen";
        case Action::Fork:
            return L"fork";
        case Action::Park:
            return L"park";
        case Action::Wake:
            return L"wake";
        case Action::Restart:
            return L"restart";
        case Action::Pick:
            return L"pick";
        case Action::Yes:
            return L"yes";
        case Action::No:
            return L"no";
        case Action::NewSession:
            return L"newsession";
        case Action::SendNow:
            return L"sendnow";
        case Action::MoveFirst:
            return L"movefirst";
        case Action::Start:
            return L"start";
        case Action::RestartNow:
            return L"restartnow";
        case Action::StopRestart:
            return L"stoprestart";
        case Action::None:
        default:
            return L"none";
        }
    }

    // ===== 4. The legend post and the session card ========================================================================

    /// <summary>One row of the legend table (§8): on which message, which emoji, what it does.</summary>
    struct LegendRow
    {
        /// <summary>The kind of message ("a session card"); "" continues the row above.</summary>
        std::wstring_view on;
        /// <summary>The emoji, as shown.</summary>
        std::wstring_view emoji;
        /// <summary>What the emoji does.</summary>
        std::wstring_view action;
    };

    /// <summary>
    /// The legend's rows, in the order the legend post shows them (TEAMS.md §15.4). One table, so the post, the card's line
    /// and the docs cannot drift apart: the tests hold ActionForReaction to it.
    /// </summary>
    /// <returns>The rows (a static table).</returns>
    inline const std::vector<LegendRow>& LegendRows()
    {
        static const std::vector<LegendRow> rows{
            { L"a session card", kEmojiScreen, L"send the screen now" },
            { L"", kEmojiStatus, L"status (model, context, usage)" },
            { L"", kEmojiEsc, L"Esc: stop the running turn" },
            { L"", kEmojiEnter, L"Enter, the key itself: it sends the prompt in the box, or takes a dialog's highlighted choice" },
            { L"", kEmojiAllScreen, L"the whole conversation as pictures" },
            { L"", kEmojiFork, L"fork the session" },
            { L"", kEmojiPark, L"park the tab (asks first during a turn)" },
            { L"", kEmojiWake, L"wake a parked tab" },
            { L"", kEmojiRestart, L"restart (always asks first)" },
            { L"", kEmojiRestartNow, L"while the card shows a planned automatic restart: run it now" },
            { L"", kEmojiStopRestart, L"while the card shows a planned automatic restart: stop it (the error is yours)" },
            { L"a question", L"1\uFE0F\u20E3 … \U0001F51F", L"pick that option (several for a multi-pick)" },
            { L"", L"✅ / ❌", L"send the answers / cancel the question; a reply with words is your own answer" },
            { L"a confirm request", kEmojiYes, L"yes, within 60 s" },
            { L"your queued prompt", kEmojiNo, L"take it out of the queue (so does deleting the reply; an edit changes its words)" },
            { L"", kEmojiSendNow, L"send it now, into a running turn too" },
            { L"", kEmojiMoveFirst, L"move it first in the queue" },
            { L"a notice that a tab waits", kEmojiStart, L"start that tab anyway" },
            { L"this post", kEmojiNew, L"start a new session" },
            { L"a step under your new post", L"1\uFE0F\u20E3 … \U0001F51F", L"pick that folder, model or window (reply 1d, 7d, 14d, 1m or 3m first to keep the pick as that step's default)" },
            { L"a search answer", L"1\uFE0F\u20E3 … \U0001F51F", L"open that session" },
        };
        return rows;
    }

    /// <summary>One session on the legend's fleet board.</summary>
    struct FleetLine
    {
        /// <summary>The session's title.</summary>
        std::wstring title;
        /// <summary>Its tab color ("#RRGGBB"; "" = none).</summary>
        std::wstring colorHex;
        /// <summary>Its state.</summary>
        SessionState state{ SessionState::Idle };
        /// <summary>Its thread's deep link (the root's webUrl; "" = no thread yet).</summary>
        std::wstring webUrl;
    };

    /// <summary>
    /// The most sessions the legend's fleet board lists (the most recent first): a fleet of hundreds of tabs would pass Graph's
    /// size limit, and the channel's own thread list shows every session anyway. The rest are counted ("… and N more").
    /// </summary>
    inline constexpr size_t kLegendFleetMax = 50;

    /// <summary>
    /// The legend post's body (§5): the legend table, then the fleet board — each session's color square and title, linked to
    /// its thread, and its state. Agentmaster edits this post in place; the owner pins it once by hand.
    /// </summary>
    /// <param name="fleet">The sessions, in the board's order (the caller keeps at most kLegendFleetMax).</param>
    /// <param name="updatedWord">When the board was made, as the owner reads it ("14:09"); "" = not shown.</param>
    /// <param name="moreCount">How many sessions the caller left out of `fleet` (0 = none: no "… and N more" line).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the body cannot be allocated.</exception>
    inline std::wstring BuildLegendHtml(const std::vector<FleetLine>& fleet, std::wstring_view updatedWord, size_t moreCount = 0)
    {
        std::wstring h;
        h += L"<b>\U0001F4CC Agentmaster — legend</b> (react on the right message; I remove your emoji when I act)";
        h += L"<table><tr><th>On</th><th>Emoji</th><th>Action</th></tr>";
        for (const LegendRow& row : LegendRows())
        {
            h += L"<tr><td>";
            h += Msg::TgEscapeHtml(row.on);
            h += L"</td><td>";
            h += Msg::TgEscapeHtml(row.emoji);
            h += L"</td><td>";
            h += Msg::TgEscapeHtml(row.action);
            h += L"</td></tr>";
        }
        h += L"</table>";
        // §15.2: the three signs, and their price — said where the owner looks for the rules. A message of the owner's that
        // starts with a sign is taken for a tool's post, so it gets no status emoji: this line says why.
        h += L"<i>My posts start with " + std::wstring{ kSignClaude } + L" (Claude's words), " + std::wstring{ kSignOwner } +
             L" (your words, written somewhere else) or " + std::wstring{ kSignAgentmaster } +
             L" (Agentmaster). Do not start a message of yours with one of them: I take it for a post of mine and do nothing with it.</i><br>";
        // §15.12: this post's own thread is the place for what belongs to no session.
        h += L"<i>Reply under this post: <code>/defaults</code> (a new session's defaults), <code>/status</code>, <code>/help</code>.</i><br>";
        h += L"<b>Fleet</b>";
        if (!updatedWord.empty())
        {
            h += L" <span style=\"color:#888\">(updated ";
            h += Msg::TgEscapeHtml(updatedWord);
            h += L")</span>";
        }
        if (fleet.empty())
        {
            h += L"<br><i>No sessions yet.</i>";
            return h;
        }
        h += L"<ul>";
        for (const FleetLine& f : fleet)
        {
            const std::wstring_view square = Msg::TgTitleColorSquare(f.colorHex);
            std::wstring name = Msg::TgEscapeHtml(Msg::TgOneLineTitle(f.title));
            if (!square.empty())
            {
                name = std::wstring{ square } + L" " + name;
            }
            h += L"<li>";
            if (!f.webUrl.empty())
            {
                h += L"<a href=\"";
                h += detail::EscapeAttribute(f.webUrl);
                h += L"\">";
                h += name;
                h += L"</a>";
            }
            else
            {
                h += name;
            }
            h += L" · ";
            h += Msg::StateLabel(f.state);
            h += L"</li>";
        }
        if (moreCount > 0)
        {
            h += L"<li><i>… and " + std::to_wstring(moreCount) + L" more</i></li>";
        }
        h += L"</ul>";
        return h;
    }

    /// <summary>
    /// The most of the owner's first prompt a card shows (§9.1), in UTF-16 units: every card edit carries the whole card, and a
    /// post has a size limit, so a long pasted prompt is cut on the card (the session has all of it).
    /// </summary>
    inline constexpr size_t kCardFirstPromptMaxChars = 4000;
    /// <summary>
    /// The most of the session's NOTE a card shows (TEAMS_CHANNEL.md §15.12), in UTF-16 units: a note may hold 5,000
    /// (kMaxSessionNoteLength) and every card edit carries the card's whole body, so the card shows the note's start and
    /// `/note` answers with all of it.
    /// </summary>
    inline constexpr size_t kCardNoteShownChars = 600;
    /// <summary>The most LINES of the note a card shows: a list of many short lines must not make the card a page.</summary>
    inline constexpr size_t kCardNoteShownLines = 8;

    /// <summary>
    /// A text of several lines as Teams HTML: escaped, with each line break (LF) written as a &lt;br&gt; — Teams collapses
    /// a line break in the text itself. For the owner's own multi-line words where their lines matter (a session's note).
    /// </summary>
    /// <param name="text">The plain text (LF line breaks; a CR is dropped).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the HTML cannot be allocated.</exception>
    inline std::wstring TextLinesHtml(std::wstring_view text)
    {
        std::wstring h;
        for (const wchar_t c : Msg::TgEscapeHtml(text))
        {
            if (c == L'\n')
            {
                h += L"<br>";
            }
            else if (c != L'\r')
            {
                h.push_back(c);
            }
        }
        return h;
    }

    /// <summary>The part of a session's note that its card shows (CardNoteShown).</summary>
    struct CardNotePart
    {
        /// <summary>The shown text, with the note's own line breaks (LF, as the session store keeps them).</summary>
        std::wstring text;
        /// <summary>The note holds more than the card shows.</summary>
        bool cut{ false };
    };

    /// <summary>
    /// The part of a note the card shows (§15.12): its first kCardNoteShownLines lines, and of those at most
    /// kCardNoteShownChars UTF-16 units — never cut inside a surrogate pair (Graph refuses a text that is not valid UTF-16).
    /// </summary>
    /// <param name="note">The note as the session store keeps it (NormalizeSessionNote's form; "" = none).</param>
    /// <returns>The shown part, and whether the note holds more.</returns>
    /// <exception cref="std::bad_alloc">If the part cannot be allocated.</exception>
    inline CardNotePart CardNoteShown(std::wstring_view note)
    {
        // The lines first: the line break after the last shown line ends the part.
        size_t end = note.size();
        size_t lines = 1;
        for (size_t i = 0; i < note.size(); ++i)
        {
            if (note[i] != L'\n')
            {
                continue;
            }
            if (lines == kCardNoteShownLines)
            {
                end = i;
                break;
            }
            ++lines;
        }
        // Then the size.
        const std::wstring_view shown = Msg::detail::TgPrefixUnits(note.substr(0, end), kCardNoteShownChars);
        CardNotePart part;
        part.text = std::wstring{ shown };
        part.cut = shown.size() < note.size();
        return part;
    }

    /// <summary>What the session card shows (§2, §5); the caller formats the times in the owner's local clock.</summary>
    struct CardFacts
    {
        /// <summary>The session's state.</summary>
        SessionState state{ SessionState::Idle };
        /// <summary>Since when, as the owner reads it ("since 14:09"); "" = not shown.</summary>
        std::wstring sinceWord;
        /// <summary>
        /// The moment `sinceWord` names, as a count of whole minutes since 1970 (0 = not shown). The FACT behind the word
        /// (TEAMS_CHANNEL.md §15.10): the word itself changes at midnight ("since 14:09" becomes "since 22 Dec 14:09") while
        /// the moment does not, and an edit that only writes the same moment differently is not worth a call of its own
        /// (CardFactsHash reads this, never the word).
        /// </summary>
        int64_t sinceMinute{ 0 };
        /// <summary>The session's title.</summary>
        std::wstring title;
        /// <summary>The tab color ("#RRGGBB"; "" = none).</summary>
        std::wstring colorHex;
        /// <summary>The effective working folder.</summary>
        std::wstring folder;
        /// <summary>The git branch ("" = none).</summary>
        std::wstring branch;
        /// <summary>The model's short label ("opus").</summary>
        std::wstring model;
        /// <summary>The effort ("max"; "" = default).</summary>
        std::wstring effort;
        /// <summary>The context in use ("182K"; "" = unknown).</summary>
        std::wstring contextWord;
        /// <summary>The Prompt Queue Runner is Auto (else Paused).</summary>
        bool runnerAuto{ false };
        /// <summary>How many prompts wait in the queue.</summary>
        size_t queued{ 0 };
        /// <summary>The session has an open tab this run (SessionInfo::live).</summary>
        bool live{ true };
        /// <summary>
        /// The text of the owner's post that this card replaced (§9.1: a new session from a new post), kept on the card;
        /// "" = none.
        /// </summary>
        std::wstring firstPrompt;
        /// <summary>The actions the session offers now (CardButtonFactsFor).</summary>
        Msg::CardButtonFacts buttons;
        /// <summary>
        /// The card's last line (CardFooterText): the install that keeps the thread, and the session's first characters.
        /// A store that was lost finds its threads again by it (TEAMS_CHANNEL.md §15.11). It never changes for a thread, so
        /// it is no fact of the card (CardFactsHash leaves it out). "" = no footer (a card built with no install in hand).
        /// </summary>
        std::wstring footer;
        /// <summary>
        /// The session's NOTE, whole (SESSION_NOTES.md; TEAMS_CHANNEL.md §15.12: the card shows it under its title, cut by
        /// CardNoteShown). "" = no note. A session's record does not hold its note (it is in the session store), so
        /// CardFactsFromSession leaves this empty and the service sets it from the notes it shows.
        /// </summary>
        std::wstring note;
        /// <summary>
        /// The automatic restart's plan as the card's line (§15.12; Msg::CardAutoRestartLine: "🔁 Restarts by itself at
        /// 07:00 · try 2 · until 12:54", or why it waits), ALREADY escaped HTML. "" = none is planned.
        /// </summary>
        std::wstring restartPlanHtml;
        /// <summary>
        /// The FACT behind that line (CardRestartPlanKey): what is planned, for which minute, which try. CardFactsHash
        /// reads this, never the line — the line writes its times differently on another day ("07:00", "24 Dec 07:00"),
        /// and how the same plan is drawn is no reason for an edit of its own (§15.10). "" = none is planned.
        /// </summary>
        std::wstring restartPlanKey;
    };

    /// <summary>
    /// What the card's state line says after the state when its session has no open tab (BuildCardHtml writes it,
    /// CardSaysClosed reads it back from a card found in the channel, TEAMS_CHANNEL.md §15.11).
    /// </summary>
    inline constexpr std::wstring_view kCardClosedMark = L" · closed";
    /// <summary>
    /// What stands before the session's note on a card (§15.12; BuildCardHtml writes it at the start of a line of its own,
    /// CardFirstPromptOf knows a card with a note by it). Its emoji is U+1F5D2 with the variation selector; a reader
    /// compares the emoji alone, because Teams may store it with or without the selector.
    /// </summary>
    inline constexpr std::wstring_view kCardNoteLead = L"\U0001F5D2\uFE0F ";
    /// <summary>What the card says after a note that it shows only the start of (BuildCardHtml; not the owner's words).</summary>
    inline constexpr std::wstring_view kCardNoteCut = L"… (/note shows all of it)";
    /// <summary>
    /// What stands before the owner's first prompt on a card (§9.1; BuildCardHtml writes it, CardFirstPromptOf finds the
    /// prompt by it on a card found in the channel).
    /// </summary>
    inline constexpr std::wstring_view kCardFirstPromptLead = L"\U0001F4DD first prompt: ";
    /// <summary>What the card says after a first prompt that it shows only the start of (BuildCardHtml; not the owner's words).</summary>
    inline constexpr std::wstring_view kCardFirstPromptCut = L"… (cut here: the session has all of it)";

    /// <summary>
    /// The card's subject (the thread's name in the channel): the state glyph, the color square and the title, exactly as a
    /// Telegram topic's name in its glyph form (`🟡 🟦 drag crash fix`), cut like it. A title-less session shows "session".
    /// </summary>
    /// <param name="s">The state.</param>
    /// <param name="colorHex">The tab color ("" = no square).</param>
    /// <param name="title">The title.</param>
    /// <returns>The subject.</returns>
    /// <exception cref="std::bad_alloc">If the subject cannot be allocated.</exception>
    inline std::wstring CardSubject(SessionState s, std::wstring_view colorHex, std::wstring_view title)
    {
        return Msg::TopicDisplayName(s, Msg::TgTitleColorSquare(colorHex), title.empty() ? std::wstring_view{ L"session" } : title);
    }

    /// <summary>
    /// The card's own legend line (§2): the emoji that do something on THIS session now. 🖼️ and ↩️ need a tab with a
    /// screen (a started tab Agentmaster launched, or a claude that reads keys); 🛑 needs a running turn too; 🌙 a tab
    /// that can be parked; ☀️ a parked, errored or exited session; 🔄 a session with a tab or one that ended; 📊, 📜 and
    /// 🔀 always (they read the transcript). While the hosting window plans an automatic restart of the session
    /// (§15.12), 🔁 and ✋ are named too: run the plan now (it CONTINUES the session in place when its background work
    /// must keep running), or stop it.
    /// </summary>
    /// <param name="f">The session's action facts (CardButtonFactsFor).</param>
    /// <returns>Plain text ("🖼️ screen · 📊 status · …").</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring CardLegendLine(const Msg::CardButtonFacts& f)
    {
        std::vector<std::wstring> items;
        const bool hasScreen = f.takesEsc || f.deactivatable;
        if (hasScreen)
        {
            items.push_back(std::wstring{ kEmojiScreen } + L" screen");
        }
        items.push_back(std::wstring{ kEmojiStatus } + L" status");
        if (f.takesEsc && f.turnInFlight)
        {
            items.push_back(std::wstring{ kEmojiEsc } + L" Esc");
        }
        if (f.takesEsc)
        {
            items.push_back(std::wstring{ kEmojiEnter } + L" Enter");
        }
        items.push_back(std::wstring{ kEmojiAllScreen } + L" all");
        items.push_back(std::wstring{ kEmojiFork } + L" fork");
        if (f.deactivatable)
        {
            items.push_back(std::wstring{ kEmojiPark } + L" park");
        }
        if (f.reactivatable)
        {
            items.push_back(std::wstring{ kEmojiWake } + L" wake");
        }
        if (f.autoRestartPlanned)
        {
            // §15.12: the plan's own two emoji, before the plain restart (which still works, and still asks first).
            items.push_back(std::wstring{ kEmojiRestartNow } + (f.autoRestartInPlace ? L" continue now" : L" restart now"));
            items.push_back(std::wstring{ kEmojiStopRestart } + L" stop the plan");
        }
        if (hasScreen || f.error || f.done)
        {
            items.push_back(std::wstring{ kEmojiRestart } + L" restart");
        }
        std::wstring line;
        for (size_t k = 0; k < items.size(); ++k)
        {
            if (k > 0)
            {
                line += L" · ";
            }
            line += items[k];
        }
        return line;
    }

    /// <summary>
    /// The card's body (§2): the state line, the title line, the automatic restart's plan while one is planned and the
    /// session's note when it has one (§15.12), the facts line, the runner line, the kept first prompt, the legend line,
    /// and the footer (§15.11: the install and the session, on a line of its own at the very end — the reader of a card
    /// found in the channel takes the LAST such line, ParseCardFooter). Every value is escaped; an empty fact is left out
    /// of its line.
    /// </summary>
    /// <remarks>
    /// ⚠ The note stands ABOVE the runner line, and the first prompt right below it: a card found in the channel gives its
    /// first prompt back as what stands between the prompt's lead and the legend line (CardFirstPromptOf), so a line that
    /// is the owner's own words must never come between those two.
    /// </remarks>
    /// <param name="f">What the card shows.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the body cannot be allocated.</exception>
    inline std::wstring BuildCardHtml(const CardFacts& f)
    {
        std::wstring h;
        h += L"<b>";
        h += Msg::StateLabel(f.state);
        if (!f.live)
        {
            h += kCardClosedMark; // read back from a card found in the channel (CardSaysClosed)
        }
        if (!f.sinceWord.empty())
        {
            h += L" ";
            h += Msg::TgEscapeHtml(f.sinceWord);
        }
        h += L"</b><br><b>";
        const std::wstring_view square = Msg::TgTitleColorSquare(f.colorHex);
        if (!square.empty())
        {
            h += square;
            h += L" ";
        }
        h += Msg::TgEscapeHtml(Msg::TgOneLineTitle(f.title.empty() ? std::wstring_view{ L"session" } : std::wstring_view{ f.title }));
        h += L"</b>";
        if (!f.restartPlanHtml.empty())
        {
            // §15.12: what happens to the error by itself, and when — right under the state and the title. Escaped by its
            // builder (Msg::CardAutoRestartLine), so it is added as it is.
            h += L"<br>";
            h += f.restartPlanHtml;
        }
        if (!f.note.empty())
        {
            // §15.12: the session's note under its title, with the note's own line breaks. Only its start (CardNoteShown):
            // every edit of the card carries the whole body.
            const CardNotePart note = CardNoteShown(f.note);
            h += L"<br>";
            h += kCardNoteLead;
            h += L"<i>";
            h += TextLinesHtml(note.text);
            if (note.cut)
            {
                h += kCardNoteCut;
            }
            h += L"</i>";
        }
        std::wstring facts;
        for (const std::wstring* part : { &f.folder, &f.branch, &f.model, &f.effort, &f.contextWord })
        {
            if (part->empty())
            {
                continue;
            }
            if (!facts.empty())
            {
                facts += L" · ";
            }
            facts += Msg::TgEscapeHtml(*part);
        }
        if (!facts.empty())
        {
            h += L"<br><code>";
            h += facts;
            h += L"</code>";
        }
        h += L"<br><i>Runner ";
        h += f.runnerAuto ? L"Auto" : L"Paused";
        h += L" · ";
        h += std::to_wstring(f.queued);
        h += L" queued</i>";
        if (!f.firstPrompt.empty())
        {
            // At most kCardFirstPromptMaxChars of it, never cut inside a surrogate pair: every card edit carries it.
            const std::wstring_view shown = Msg::detail::TgPrefixUnits(f.firstPrompt, kCardFirstPromptMaxChars);
            h += L"<br>";
            h += kCardFirstPromptLead;
            h += L"<i>";
            h += Msg::TgEscapeHtml(shown);
            if (shown.size() < f.firstPrompt.size())
            {
                h += kCardFirstPromptCut;
            }
            h += L"</i>";
        }
        h += L"<br><span style=\"color:#888\">";
        h += Msg::TgEscapeHtml(CardLegendLine(f.buttons));
        h += L"</span>";
        if (!f.footer.empty())
        {
            // §15.11: the LAST line, so that nothing the owner or a session wrote higher up (a title, a first prompt) can be
            // read as the footer.
            h += L"<br><span style=\"color:#888\">";
            h += Msg::TgEscapeHtml(f.footer);
            h += L"</span>";
        }
        return h;
    }

    /// <summary>FNV-1a over UTF-16 code units: a cheap, stable fingerprint (not security).</summary>
    /// <param name="s">The text.</param>
    /// <param name="seed">The running hash (the offset basis to start).</param>
    /// <returns>The hash.</returns>
    inline uint64_t Fnv1a64(std::wstring_view s, uint64_t seed = 14695981039346656037ull) noexcept
    {
        uint64_t h = seed;
        for (const wchar_t c : s)
        {
            h ^= static_cast<uint16_t>(c);
            h *= 1099511628211ull;
        }
        return h;
    }

    /// <summary>
    /// The card's change hash: its subject and body together, so a change of either is one edit, and an unchanged card is
    /// never edited (§5: at most one edit per card per 10 s, and none when nothing changed).
    /// </summary>
    /// <param name="subject">The subject.</param>
    /// <param name="body">The body.</param>
    /// <returns>The hash.</returns>
    inline uint64_t CardHash(std::wstring_view subject, std::wstring_view body) noexcept
    {
        // A separator that neither part contains keeps "ab"+"c" and "a"+"bc" apart.
        return Fnv1a64(body, Fnv1a64(L"\x1F", Fnv1a64(subject)));
    }

    /// <summary>
    /// The hash of a card's FACTS (TEAMS_CHANNEL.md §15.10; the Telegram bot's CardExtras::factsOnly): what must differ
    /// before a card whose text changed is worth an edit of its own. In it, each as the card SHOWS it: the state, open or
    /// closed, the moment "since" names (its minute, not its word), the title, the color square, the folder, the branch,
    /// the runner with its waiting prompts, the kept first prompt, the planned automatic restart (its key: what is
    /// planned, for which minute, which try — CardRestartPlanKey) and the shown part of the session's note (§15.12).
    /// </summary>
    /// <remarks>
    /// Left out, because each has a rule of its own (DecideCardStep): the model, the effort and the context size (a
    /// restart loses them until the transcript is read again, and the size ticks while a turn runs); how the "since"
    /// moment is written (the word gains a date at midnight); and the card's own legend line — it is a hint of what the
    /// emoji do on this session now, and a press is judged by the session's state at that moment whatever the line says.
    /// A change of one of these alone waits for the card's next real change, or goes one card at a time.
    /// </remarks>
    /// <param name="f">What the card shows.</param>
    /// <returns>The hash; never 0 (in a thread's row 0 stands for "not known": Thread::cardFactsHash).</returns>
    /// <exception cref="std::bad_alloc">If the facts cannot be put together.</exception>
    inline uint64_t CardFactsHash(const CardFacts& f)
    {
        // One text with a separator that no fact contains, so two facts can never run together into another card's text.
        std::wstring t;
        const auto add = [&t](std::wstring_view part) {
            t += part;
            t += L'\x1F';
        };
        add(Msg::StateLabel(f.state));
        add(f.live ? L"open" : L"closed");
        add(std::to_wstring(f.sinceMinute));
        add(Msg::TgOneLineTitle(f.title.empty() ? std::wstring_view{ L"session" } : std::wstring_view{ f.title }));
        add(Msg::TgTitleColorSquare(f.colorHex));
        add(f.folder);
        add(f.branch);
        add(f.runnerAuto ? L"auto" : L"paused");
        add(std::to_wstring(f.queued));
        add(Msg::detail::TgPrefixUnits(f.firstPrompt, kCardFirstPromptMaxChars));
        // §15.12 (M15): the planned automatic restart and the shown part of the note are facts too. Each is added ONLY
        // when the card has one, under a word of its own: a card with neither keeps the hash it had before these two
        // existed (a hash that changed for every card would read as a changed fact on every card at one start).
        if (!f.restartPlanKey.empty())
        {
            add(L"restart-plan");
            add(f.restartPlanKey);
        }
        if (!f.note.empty())
        {
            const CardNotePart note = CardNoteShown(f.note);
            add(L"note");
            add(note.text);
            add(note.cut ? L"cut" : L"whole");
        }
        const uint64_t h = Fnv1a64(t);
        return h == 0 ? 1 : h;
    }

    /// <summary>
    /// What one post or edit puts on a card (TEAMS_CHANNEL.md §15.10; the Telegram bot's Msg::CardFace): what the card's
    /// step compares, and what the thread's row records once GRAPH took the write (Thread::cardHash, cardFactsHash,
    /// stateLine, cardModel, cardEffort, cardContextK). A queued write records nothing: "shown" is what Graph answered.
    /// </summary>
    struct CardFace
    {
        /// <summary>CardHash of the subject and the body: the card's whole text.</summary>
        uint64_t hash{ 0 };
        /// <summary>CardFactsHash of what the card shows.</summary>
        uint64_t factsHash{ 0 };
        /// <summary>The subject: the thread's name in the channel, which is also its state line.</summary>
        std::wstring subject;
        /// <summary>The place line's model, effort and context size, as the card shows them.</summary>
        Msg::CardPlaceFacts place;
    };

    /// <summary>
    /// Puts the place line's three facts on a card (§15.10): the model, the effort and the context size as the caller
    /// decided them — the session's own, with each one that this run has not read yet taken from what the card showed last
    /// (CardPlaceFactsForThread).
    /// </summary>
    /// <param name="f">The card's facts (changed in place).</param>
    /// <param name="place">The place facts to show (an empty model or effort, or a size of 0, is left out of the card).</param>
    /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
    inline void ApplyCardPlace(CardFacts& f, const Msg::CardPlaceFacts& place)
    {
        f.model = place.model;
        f.effort = place.effort;
        f.contextWord = place.contextK > 0 ? std::to_wstring(place.contextK) + L"K" : std::wstring{};
    }

    // ===== 5. Post bodies ===================================================================================================

    /// <summary>Why a post alerts the owner (§6.4).</summary>
    enum class AlertKind
    {
        /// <summary>A silent post (everything that is not an alert).</summary>
        None,
        /// <summary>The final reply of a turn: one sound per turn.</summary>
        TurnEnd,
        /// <summary>Claude needs the owner (a question, an approval, a menu): with high importance.</summary>
        NeedsYou,
        /// <summary>An error.</summary>
        Error
    };

    /// <summary>The owner, as Graph names them: the @mention's target.</summary>
    struct Owner
    {
        /// <summary>The Entra object id (the token's `oid`).</summary>
        std::wstring id;
        /// <summary>The display name (the token's `name`; "" = "you").</summary>
        std::wstring name;
    };

    /// <summary>
    /// The JSON body of a post or a reply (POST …/messages, …/replies) or of an edit (PATCH): the subject (a root's only), the
    /// HTML, and — for an alert — the owner's @mention (an `&lt;at id="0"&gt;` in the HTML and its `mentions` entry, which
    /// must name the same text) and, for NeedsYou, `importance: high`. A post that @mentions the owner notifies them; nothing
    /// else does (TEAMS.md §15.1 #11).
    /// </summary>
    /// <remarks>
    /// ⚠ An edit of a ROOT must carry its subject: a PATCH without it clears the subject (TEAMS.md §15.4).
    /// ⚠ The body is SIGNED here (SignedPostHtml, TEAMS_CHANNEL.md §15.2): a body whose text starts with none of the three
    /// signs gets `sign` in front. This function and BuildImagePostJson make every body Agentmaster sends, so no post leaves
    /// without a sign; a hash of the card (CardHash) is made of the unsigned body on both sides and is not touched by it.
    /// </remarks>
    /// <param name="html">The body's HTML (Teams HTML).</param>
    /// <param name="subject">The subject ("" = none: a reply, or a root without one).</param>
    /// <param name="alert">Why the post alerts the owner (None = silent).</param>
    /// <param name="owner">The owner (an alert without an owner id stays silent).</param>
    /// <param name="sign">The sign a body without one gets (Agentmaster's own by default; a later part of a split post
    /// takes the sign of its first part).</param>
    /// <returns>The body.</returns>
    /// <exception cref="std::bad_alloc">If the body cannot be allocated.</exception>
    inline json::Value BuildPostJson(std::wstring_view html, std::wstring_view subject, AlertKind alert, const Owner& owner,
                                     std::wstring_view sign = kSignAgentmaster)
    {
        json::Value post = json::Value::MkObj();
        if (!subject.empty())
        {
            post.Set(L"subject", json::Value::MkStr(std::wstring{ subject }));
        }
        std::wstring content = SignedPostHtml(html, sign);
        if (alert != AlertKind::None && !owner.id.empty())
        {
            if (alert == AlertKind::NeedsYou)
            {
                post.Set(L"importance", json::Value::MkStr(L"high"));
            }
            const std::wstring name = owner.name.empty() ? std::wstring{ L"you" } : owner.name;
            content += L"<br><at id=\"0\">";
            content += Msg::TgEscapeHtml(name);
            content += L"</at>";
            json::Value user = json::Value::MkObj();
            user.Set(L"id", json::Value::MkStr(owner.id));
            user.Set(L"displayName", json::Value::MkStr(name));
            user.Set(L"userIdentityType", json::Value::MkStr(L"aadUser"));
            json::Value mentioned = json::Value::MkObj();
            mentioned.Set(L"user", std::move(user));
            json::Value mention = json::Value::MkObj();
            mention.Set(L"id", json::Value::MkNum(0));
            mention.Set(L"mentionText", json::Value::MkStr(name));
            mention.Set(L"mentioned", std::move(mentioned));
            json::Value mentions = json::Value::MkArr();
            mentions.Push(std::move(mention));
            post.Set(L"mentions", std::move(mentions));
        }
        json::Value body = json::Value::MkObj();
        body.Set(L"contentType", json::Value::MkStr(L"html"));
        body.Set(L"content", json::Value::MkStr(std::move(content)));
        post.Set(L"body", std::move(body));
        return post;
    }

    // ===== 6. Telegram HTML -> Teams HTML, and the split ===================================================================

    /// <summary>The size a post is split at (§6.2): Graph accepted 80 KB and refused 120 KB (TEAMS.md §15.1 #9).</summary>
    inline constexpr size_t kTeamsPostMaxBytes = 60 * 1024;

    /// <summary>
    /// Telegram HTML (what the Telegram connector's builders write) as Teams HTML (§6.2): a newline outside &lt;pre&gt;
    /// becomes &lt;br&gt; (Telegram keeps newlines as text; Teams collapses them); a CR goes; &lt;tg-spoiler&gt; becomes a
    /// plain &lt;span&gt;; &lt;blockquote expandable&gt; a plain &lt;blockquote&gt;; &lt;tg-emoji&gt; keeps only its emoji;
    /// every other tag and all text pass unchanged (they are already escaped).
    /// </summary>
    /// <param name="tg">The Telegram HTML.</param>
    /// <returns>The Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the HTML cannot be allocated.</exception>
    inline std::wstring TeamsHtmlFromTelegramHtml(std::wstring_view tg)
    {
        std::wstring out;
        out.reserve(tg.size() + tg.size() / 8);
        bool inPre = false;
        size_t i = 0;
        while (i < tg.size())
        {
            const wchar_t c = tg[i];
            if (c == L'<')
            {
                const size_t close = tg.find(L'>', i);
                if (close == std::wstring_view::npos)
                {
                    // Telegram HTML escapes a literal '<'; an unclosed one is copied as it is rather than guessed at.
                    out.append(tg.substr(i));
                    break;
                }
                const std::wstring_view tag = tg.substr(i, close - i + 1);
                const std::wstring name = detail::TagNameLower(tag);
                if (name == L"pre")
                {
                    inPre = true;
                    out.append(tag);
                }
                else if (name == L"/pre")
                {
                    inPre = false;
                    out.append(tag);
                }
                else if (name == L"tg-spoiler")
                {
                    out += L"<span>";
                }
                else if (name == L"/tg-spoiler")
                {
                    out += L"</span>";
                }
                else if (name == L"blockquote")
                {
                    out += L"<blockquote>";
                }
                else if (name == L"tg-emoji" || name == L"/tg-emoji")
                {
                    // The custom emoji's tag goes; the plain emoji between the tags stays.
                }
                else
                {
                    out.append(tag);
                }
                i = close + 1;
                continue;
            }
            if (c == L'\r')
            {
                ++i;
                continue;
            }
            if (c == L'\n' && !inPre)
            {
                out += L"<br>";
                ++i;
                continue;
            }
            out.push_back(c);
            ++i;
        }
        return out;
    }

    /// <summary>
    /// Splits a post's HTML into pieces of at most `maxBytes` UTF-8 bytes (§6.2), each cut after a line break or the end of
    /// a block (&lt;br&gt;, &lt;/p&gt;, &lt;/pre&gt;, &lt;/blockquote&gt;, &lt;/table&gt;, &lt;/ul&gt;, &lt;/ol&gt;,
    /// &lt;/li&gt;, &lt;/h1-3&gt;) when the piece has one, else between two characters — never inside a tag, an entity or a
    /// surrogate pair. Joined again, the pieces are the input exactly. A single tag larger than the limit stays whole.
    /// </summary>
    /// <param name="html">The HTML.</param>
    /// <param name="maxBytes">The limit (at least 64 is used).</param>
    /// <returns>The pieces, in order (one piece when the HTML fits; none for an empty input).</returns>
    /// <exception cref="std::bad_alloc">If the pieces cannot be allocated.</exception>
    inline std::vector<std::wstring> SplitTeamsHtml(std::wstring_view html, size_t maxBytes = kTeamsPostMaxBytes)
    {
        if (maxBytes < 64)
        {
            maxBytes = 64;
        }
        std::vector<std::wstring> parts;
        std::wstring cur;
        size_t curBytes = 0;
        size_t lastBreak = std::wstring::npos; // index in `cur` just after the last safe break
        size_t i = 0;
        while (i < html.size())
        {
            // The next unit: a whole tag, a whole entity, a surrogate pair, or one character.
            size_t end = i + 1;
            const wchar_t c = html[i];
            if (c == L'<')
            {
                const size_t close = html.find(L'>', i);
                end = (close == std::wstring_view::npos) ? html.size() : close + 1;
            }
            else if (c == L'&')
            {
                const size_t semi = html.find(L';', i);
                if (semi != std::wstring_view::npos && semi - i <= 10)
                {
                    end = semi + 1;
                }
            }
            else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < html.size())
            {
                end = i + 2;
            }
            const std::wstring_view unit = html.substr(i, end - i);
            const size_t unitBytes = Utf8Length(unit);
            if (!cur.empty() && curBytes + unitBytes > maxBytes)
            {
                if (lastBreak != std::wstring::npos && lastBreak > 0 && lastBreak < cur.size())
                {
                    // Cut at the last safe break; what follows it starts the next piece.
                    parts.push_back(cur.substr(0, lastBreak));
                    cur.erase(0, lastBreak);
                    curBytes = Utf8Length(cur);
                }
                else
                {
                    parts.push_back(std::move(cur));
                    cur.clear();
                    curBytes = 0;
                }
                lastBreak = std::wstring::npos;
                if (!cur.empty() && curBytes + unitBytes > maxBytes)
                {
                    // The rest after the break and this unit still do not fit together: the rest goes alone.
                    parts.push_back(std::move(cur));
                    cur.clear();
                    curBytes = 0;
                }
            }
            cur.append(unit);
            curBytes += unitBytes;
            if (unit.size() > 1 && unit[0] == L'<')
            {
                const std::wstring name = detail::TagNameLower(unit);
                if (name == L"br" || name == L"/p" || name == L"/pre" || name == L"/blockquote" || name == L"/table" ||
                    name == L"/ul" || name == L"/ol" || name == L"/li" || name == L"/h1" || name == L"/h2" || name == L"/h3")
                {
                    lastBreak = cur.size();
                }
            }
            i = end;
        }
        if (!cur.empty())
        {
            parts.push_back(std::move(cur));
        }
        return parts;
    }

    // ===== 7. The poll's cadence ============================================================================================

    // The owner's pace (D-C14, TEAMS_CHANNEL.md §15.7, 2026-12-23): "5s for 10m, 20s for 60m, 60s for the rest and the
    // session's state change also triggers a poll." It is counted from the last TRIGGER: an alert that Agentmaster posted
    // (a turn's end, Claude needs the owner, an error), the owner's own action in Teams (a reply, a new post, an emoji that
    // acts), or the connector's start. v1 polled every 5 s for as long as ANY session waited for the owner, which is all
    // day with a fleet (§15.1).

    /// <summary>The poll's delay for kPollHotWindowMs after a trigger.</summary>
    inline constexpr int64_t kPollHotMs = 5'000;
    /// <summary>The poll's delay for the kPollWarmWindowMs after that.</summary>
    inline constexpr int64_t kPollWarmMs = 20'000;
    /// <summary>The poll's delay for the rest of the time.</summary>
    inline constexpr int64_t kPollColdMs = 60'000;
    /// <summary>How long after a trigger the poll runs every kPollHotMs.</summary>
    inline constexpr int64_t kPollHotWindowMs = 10 * 60'000;
    /// <summary>How long, after the hot window, the poll runs every kPollWarmMs.</summary>
    inline constexpr int64_t kPollWarmWindowMs = 60 * 60'000;
    /// <summary>
    /// The least time between two reads. Graph allows 1 read a second per channel, and counts a sustained rate of about 83
    /// percent of that over a longer window (§15.14): 1.25 s is 80 percent. v1's 1.1 s was over the sustained limit.
    /// </summary>
    inline constexpr int64_t kMinReadGapMs = 1'250;

    /// <summary>What the poll's pace is decided by.</summary>
    struct PollFacts
    {
        /// <summary>The clock (Unix ms).</summary>
        int64_t nowMs{ 0 };
        /// <summary>
        /// When the last trigger was (Unix ms): an alert posted, the owner's action in Teams, or the connector's start
        /// (so it is never 0 in a running service; 0 reads as "long ago").
        /// </summary>
        int64_t lastTriggerMs{ 0 };
    };

    /// <summary>
    /// The delay before the next poll (D-C14): kPollHotMs for kPollHotWindowMs after the last trigger, kPollWarmMs for the
    /// kPollWarmWindowMs after that, kPollColdMs for the rest. A session that waits for the owner for hours does not keep
    /// the poll fast: its alert was the trigger, and the next one is the owner's own action.
    /// </summary>
    /// <param name="f">The facts.</param>
    /// <returns>The delay in ms.</returns>
    inline int64_t NextPollDelayMs(const PollFacts& f) noexcept
    {
        if (f.lastTriggerMs <= 0)
        {
            return kPollColdMs;
        }
        const int64_t since = f.nowMs - f.lastTriggerMs;
        if (since < kPollHotWindowMs)
        {
            return kPollHotMs; // also for a trigger "in the future" (the clock was set back): it reads as just now
        }
        if (since < kPollHotWindowMs + kPollWarmWindowMs)
        {
            return kPollWarmMs;
        }
        return kPollColdMs;
    }

    /// <summary>
    /// When the next poll runs (Unix ms): the pace's time, pulled forward by a wish for a poll SOON — a session's state
    /// changed (D-C14), never sooner than kPollHotMs after the poll before it — and by a thread's second read that is due
    /// (§15.8). Never later than the pace's time.
    /// </summary>
    /// <param name="pacedAtMs">The time the pace gives (the last poll's end plus NextPollDelayMs).</param>
    /// <param name="soonWanted">A poll was asked for soon (a session's state changed).</param>
    /// <param name="lastPollEndMs">When the last poll ended (Unix ms).</param>
    /// <param name="secondReadDueMs">When the earliest second read of a thread is due (Unix ms; 0 = none waits).</param>
    /// <returns>The time of the next poll.</returns>
    inline int64_t NextPollAtMs(int64_t pacedAtMs, bool soonWanted, int64_t lastPollEndMs, int64_t secondReadDueMs) noexcept
    {
        int64_t at = pacedAtMs;
        if (soonWanted)
        {
            at = (std::min)(at, lastPollEndMs + kPollHotMs);
        }
        if (secondReadDueMs > 0)
        {
            at = (std::min)(at, secondReadDueMs);
        }
        return at;
    }

    /// <summary>The most threads one poll reads after the delta (§15.7): with the reads' gap that is about 10 s of reading.</summary>
    inline constexpr size_t kThreadReadsPerPoll = 8;
    /// <summary>A thread that did not fit into this many polls is read first, whatever its class (nothing waits for ever).</summary>
    inline constexpr int kThreadReadMaxWaitPolls = 3;
    /// <summary>A thread counts as active for this long after an alert in it or the owner's action in it.</summary>
    inline constexpr int64_t kThreadActiveWindowMs = 10 * 60'000;
    /// <summary>A thread that changed and showed nothing new is read once more this much later (§15.8).</summary>
    inline constexpr int64_t kThreadSecondReadMs = 5'000;
    /// <summary>
    /// A thread whose read FAILED (a page that could not be read) is read again at the next polls, this many times in all.
    /// v1 and M9 waited for the thread's next change, so the owner's reply in a quiet thread could wait without end.
    /// </summary>
    inline constexpr int kThreadReadMaxFailures = 5;

    /// <summary>What decides a thread's place among the reads of a poll (§15.7).</summary>
    struct ThreadReadFacts
    {
        /// <summary>Something waits for the owner under it: a question, a confirm, a step, an offer, a prompt in the queue.</summary>
        bool openWatch{ false };
        /// <summary>It was alerted in, or the owner acted in it, during the last kThreadActiveWindowMs.</summary>
        bool recentlyActive{ false };
        /// <summary>Its place in the order the delta listed the changes (a thread that waits keeps its older number).</summary>
        uint64_t arrival{ 0 };
        /// <summary>How many polls it did not fit into.</summary>
        int waitedPolls{ 0 };
    };

    /// <summary>
    /// The order in which a poll reads the threads that changed (§15.7): first the ones that waited kThreadReadMaxWaitPolls
    /// polls, then the ones with an open watch (the owner's answer is expected there), then the ones active in the last 10
    /// minutes, then the others; inside one class the order the delta gave, so a thread that waited comes before the same
    /// class's new changes. The caller reads the first kThreadReadsPerPoll and keeps the rest for its next poll.
    /// </summary>
    /// <param name="reads">The threads that wait for a read.</param>
    /// <returns>Their indices, in the order to read them.</returns>
    /// <exception cref="std::bad_alloc">If the order cannot be allocated.</exception>
    inline std::vector<size_t> OrderThreadReads(const std::vector<ThreadReadFacts>& reads)
    {
        std::vector<size_t> order(reads.size());
        for (size_t i = 0; i < order.size(); ++i)
        {
            order[i] = i;
        }
        const auto classOf = [&reads](size_t i) noexcept {
            const ThreadReadFacts& r = reads[i];
            if (r.waitedPolls >= kThreadReadMaxWaitPolls)
            {
                return 0;
            }
            if (r.openWatch)
            {
                return 1;
            }
            return r.recentlyActive ? 2 : 3;
        };
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            const int ca = classOf(a);
            const int cb = classOf(b);
            return ca != cb ? ca < cb : reads[a].arrival < reads[b].arrival;
        });
        return order;
    }

    /// <summary>
    /// Is a thread that changed read once more, kThreadSecondReadMs later (§15.8)? Yes when its read showed nothing new —
    /// no reply the thread had not seen, no change of an emoji on its card or on a watched reply — and nothing explains the
    /// change: Graph can list a reply a moment after it reports the thread as changed (TEAMS.md open check O10). No when a
    /// write of Agentmaster's own into the thread ended since the poll before (that write is what the delta reported), and
    /// no for a read that is itself the second one (one more read per change, never a chain).
    /// </summary>
    /// <param name="sawSomethingNew">The read found a new reply or a changed emoji.</param>
    /// <param name="ownWriteSince">A write of Agentmaster's into the thread ended since the poll before.</param>
    /// <param name="isSecondRead">This read is the second one.</param>
    /// <returns>True when a second read is planned.</returns>
    inline bool ShouldReadThreadAgain(bool sawSomethingNew, bool ownWriteSince, bool isSecondRead) noexcept
    {
        return !sawSomethingNew && !ownWriteSince && !isSecondRead;
    }

    // ===== 8. Reactions =====================================================================================================

    /// <summary>One reaction on a message, as Graph reports it.</summary>
    struct Reaction
    {
        /// <summary>The emoji, normalized (NormalizeEmoji).</summary>
        std::wstring emoji;
        /// <summary>Who reacted (an Entra object id).</summary>
        std::wstring userId;
        /// <summary>When (Unix ms; 0 = unknown).</summary>
        int64_t atMs{ 0 };
    };

    /// <summary>A message's reactions (its `reactions` array), each emoji normalized; an entry without an emoji is skipped.</summary>
    /// <param name="message">The chatMessage JSON.</param>
    /// <returns>The reactions, in Graph's order.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<Reaction> ParseReactions(const json::Value& message)
    {
        std::vector<Reaction> out;
        const json::Value* arr = message.Find(L"reactions");
        if (!arr || arr->type != json::Value::Type::Arr)
        {
            return out;
        }
        for (const json::Value& r : arr->arr)
        {
            Reaction x;
            x.emoji = NormalizeEmoji(r.StrAt(L"reactionType"));
            if (const json::Value* who = r.Find(L"user"))
            {
                if (const json::Value* user = who->Find(L"user"))
                {
                    x.userId = user->StrAt(L"id");
                }
            }
            x.atMs = ParseGraphTimeMs(r.StrAt(L"createdDateTime"));
            if (!x.emoji.empty())
            {
                out.push_back(std::move(x));
            }
        }
        return out;
    }

    /// <summary>What changed in a message's reactions between two reads.</summary>
    struct ReactionDiff
    {
        /// <summary>Reactions in the new read that the old one did not have.</summary>
        std::vector<Reaction> added;
        /// <summary>Reactions the old read had that the new one does not.</summary>
        std::vector<Reaction> removed;
    };

    /// <summary>
    /// Compares two reads of a message's reactions (§7.2). A reaction is the same when its emoji, its user AND its time are:
    /// an emoji the owner removed and put back between two reads has a new time and counts as added again — so pressing
    /// the same emoji twice runs the action twice, like a button. Graph keeps no history of reactions for channel messages
    /// (messageHistory is empty, TEAMS.md §15.4), so this comparison is the only way to see one.
    /// </summary>
    /// <param name="before">The last read.</param>
    /// <param name="now">This read.</param>
    /// <returns>What was added and removed.</returns>
    /// <exception cref="std::bad_alloc">If the lists cannot be allocated.</exception>
    inline ReactionDiff DiffReactions(const std::vector<Reaction>& before, const std::vector<Reaction>& now)
    {
        const auto key = [](const Reaction& r) { return r.emoji + L"|" + r.userId + L"|" + std::to_wstring(r.atMs); };
        std::set<std::wstring> had;
        for (const Reaction& r : before)
        {
            had.insert(key(r));
        }
        std::set<std::wstring> has;
        for (const Reaction& r : now)
        {
            has.insert(key(r));
        }
        ReactionDiff d;
        for (const Reaction& r : now)
        {
            if (!had.count(key(r)))
            {
                d.added.push_back(r);
            }
        }
        for (const Reaction& r : before)
        {
            if (!has.count(key(r)))
            {
                d.removed.push_back(r);
            }
        }
        return d;
    }

    /// <summary>A reaction Agentmaster set itself (the journal, §7.2): it reads as the owner's, and must never act.</summary>
    struct OwnReaction
    {
        /// <summary>The message it is on.</summary>
        std::wstring messageId;
        /// <summary>The emoji, normalized.</summary>
        std::wstring emoji;
        /// <summary>
        /// When Agentmaster queued it (Unix ms, in Graph's clock since M9: the PC's clock corrected by the Date header of
        /// Graph's answers, TEAMS_CHANNEL.md §15.5).
        /// </summary>
        int64_t atMs{ 0 };
    };

    /// <summary>
    /// How far apart the time Agentmaster queued a reaction and Graph's time of the same reaction may be and still match:
    /// the reaction waits in the outbox behind other writes before Graph sets it.
    /// </summary>
    inline constexpr int64_t kOwnReactionClockSlackMs = 120'000;

    /// <summary>
    /// The owner's NEW reactions on a message that may be actions: the added ones by the owner, minus those Agentmaster set
    /// itself (the journal: same message, same emoji, times within kOwnReactionClockSlackMs) and minus status emoji (a belt:
    /// ActionForReaction ignores them anyway).
    /// </summary>
    /// <param name="messageId">The message.</param>
    /// <param name="diff">The comparison of its two reads.</param>
    /// <param name="ownerId">The owner's object id.</param>
    /// <param name="ours">The journal of Agentmaster's own reactions.</param>
    /// <returns>The owner's reactions to act on, oldest first.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<Reaction> OwnerReactionsToAct(std::wstring_view messageId, const ReactionDiff& diff, std::wstring_view ownerId,
                                                     const std::vector<OwnReaction>& ours)
    {
        std::vector<Reaction> out;
        for (const Reaction& r : diff.added)
        {
            if (r.userId != ownerId || IsStatusEmoji(r.emoji))
            {
                continue;
            }
            bool own = false;
            for (const OwnReaction& o : ours)
            {
                if (o.messageId == messageId && o.emoji == r.emoji &&
                    (r.atMs == 0 || (r.atMs >= o.atMs - kOwnReactionClockSlackMs && r.atMs <= o.atMs + kOwnReactionClockSlackMs)))
                {
                    own = true;
                    break;
                }
            }
            if (!own)
            {
                out.push_back(r);
            }
        }
        std::stable_sort(out.begin(), out.end(), [](const Reaction& a, const Reaction& b) { return a.atMs < b.atMs; });
        return out;
    }

    // ===== 9. Tokens ========================================================================================================

    /// <summary>What a Graph access token says about itself (its JWT payload; §4).</summary>
    struct JwtClaims
    {
        /// <summary>The delegated scopes (`scp`, space-separated in the token).</summary>
        std::vector<std::wstring> scopes;
        /// <summary>The signed-in user's object id (`oid`): the owner.</summary>
        std::wstring oid;
        /// <summary>The user's display name (`name`).</summary>
        std::wstring name;
        /// <summary>The app's display name (`app_displayname`), for the log.</summary>
        std::wstring appName;
        /// <summary>The tenant (`tid`).</summary>
        std::wstring tenantId;
        /// <summary>When the token expires (`exp` in Unix ms; 0 = unknown).</summary>
        int64_t expiresMs{ 0 };
    };

    /// <summary>
    /// Reads a JWT's payload without checking its signature: Agentmaster only reads its OWN tokens to know their scopes,
    /// owner and expiry; Graph checks the signature. Never logs or keeps the token.
    /// </summary>
    /// <param name="token">The access token ("header.payload.signature").</param>
    /// <returns>The claims, or nothing for a token that is not a readable JWT.</returns>
    /// <exception cref="std::bad_alloc">If the claims cannot be allocated.</exception>
    inline std::optional<JwtClaims> ReadJwtClaims(std::wstring_view token)
    {
        const size_t a = token.find(L'.');
        if (a == std::wstring_view::npos)
        {
            return std::nullopt;
        }
        const size_t b = token.find(L'.', a + 1);
        if (b == std::wstring_view::npos)
        {
            return std::nullopt;
        }
        std::string payload;
        payload.reserve(b - a);
        for (size_t i = a + 1; i < b; ++i)
        {
            const wchar_t c = token[i];
            if (c > 0x7F)
            {
                return std::nullopt;
            }
            payload.push_back(static_cast<char>(c));
        }
        const auto bytes = Base64UrlDecode(payload);
        if (!bytes)
        {
            return std::nullopt;
        }
        const auto v = json::Parse(Utf16FromUtf8(*bytes));
        if (!v || v->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        JwtClaims c;
        const std::wstring scp = v->StrAt(L"scp");
        size_t at = 0;
        while (at < scp.size())
        {
            const size_t space = scp.find(L' ', at);
            const size_t end = space == std::wstring::npos ? scp.size() : space;
            if (end > at)
            {
                c.scopes.push_back(scp.substr(at, end - at));
            }
            at = end + 1;
        }
        c.oid = v->StrAt(L"oid");
        c.name = v->StrAt(L"name");
        c.appName = v->StrAt(L"app_displayname");
        c.tenantId = v->StrAt(L"tid");
        c.expiresMs = static_cast<int64_t>(v->NumAt(L"exp")) * 1000;
        return c;
    }

    /// <summary>A Graph call's kind, for the token router (§4.2).</summary>
    enum class GraphOp
    {
        /// <summary>Post a root or a reply.</summary>
        Post,
        /// <summary>Edit (PATCH) a message.</summary>
        Edit,
        /// <summary>Read messages, replies, the delta.</summary>
        Read,
        /// <summary>Set or unset a reaction.</summary>
        React,
        /// <summary>Upload a file to OneDrive.</summary>
        Upload,
        /// <summary>Delete (softDelete) a message.</summary>
        Delete,
        /// <summary>
        /// Read the channel's own facts — its kind, `membershipType` — with GET /teams/{team}/channels/{channel}
        /// (TEAMS_CHANNEL.md §15.4). Not a read of messages: other scopes allow it.
        /// </summary>
        ReadMeta
    };

    /// <summary>
    /// The scopes that let a token make a kind of call, best first (§4.2, as MEASURED: `Group.ReadWrite.All` posts and edits
    /// but is refused for reads and reactions, although the docs list it for reads).
    /// </summary>
    /// <remarks>
    /// ReadMeta's scopes are the ones Microsoft documents for "Get channel"; the last one is the one that was MEASURED to
    /// work (the Azure CLI's token, TEAMS_CHANNEL.md §15.14). A token that holds one of them and is still refused (403)
    /// only makes the channel's kind unknown: the connector then runs and says so (§15.4).
    /// </remarks>
    /// <param name="op">The kind of call.</param>
    /// <returns>The scopes (a static table).</returns>
    inline const std::vector<std::wstring_view>& ScopesFor(GraphOp op)
    {
        static const std::vector<std::wstring_view> post{ L"ChannelMessage.Send", L"Group.ReadWrite.All" };
        static const std::vector<std::wstring_view> edit{ L"ChannelMessage.ReadWrite", L"Group.ReadWrite.All" };
        static const std::vector<std::wstring_view> read{ L"ChannelMessage.Read.All" };
        static const std::vector<std::wstring_view> react{ L"ChannelMessage.Send" };
        static const std::vector<std::wstring_view> upload{ L"Files.ReadWrite", L"Files.ReadWrite.All" };
        static const std::vector<std::wstring_view> remove{ L"ChannelMessage.ReadWrite" };
        static const std::vector<std::wstring_view> meta{ L"Channel.ReadBasic.All", L"ChannelSettings.Read.All", L"ChannelSettings.ReadWrite.All", L"Group.Read.All",
                                                          L"Group.ReadWrite.All" };
        switch (op)
        {
        case GraphOp::Post:
            return post;
        case GraphOp::Edit:
            return edit;
        case GraphOp::Read:
            return read;
        case GraphOp::React:
            return react;
        case GraphOp::Upload:
            return upload;
        case GraphOp::ReadMeta:
            return meta;
        case GraphOp::Delete:
        default:
            return remove;
        }
    }

    /// <summary>A kind of call's word for the log and the status line ("post", "edit", …).</summary>
    /// <param name="op">The kind of call.</param>
    /// <returns>The word (a static string).</returns>
    inline const wchar_t* GraphOpWord(GraphOp op) noexcept
    {
        switch (op)
        {
        case GraphOp::Post:
            return L"post";
        case GraphOp::Edit:
            return L"edit";
        case GraphOp::Read:
            return L"read";
        case GraphOp::React:
            return L"react";
        case GraphOp::Upload:
            return L"upload";
        case GraphOp::ReadMeta:
            return L"read the channel's kind";
        case GraphOp::Delete:
        default:
            return L"delete";
        }
    }

    namespace detail
    {
        /// <summary>Do two scope names match? Scope names are case-insensitive (ASCII).</summary>
        /// <param name="a">One name.</param>
        /// <param name="b">The other.</param>
        /// <returns>True when they name the same scope.</returns>
        inline bool ScopeEquals(std::wstring_view a, std::wstring_view b) noexcept
        {
            if (a.size() != b.size())
            {
                return false;
            }
            for (size_t i = 0; i < a.size(); ++i)
            {
                wchar_t x = a[i];
                wchar_t y = b[i];
                x = (x >= L'A' && x <= L'Z') ? static_cast<wchar_t>(x - L'A' + L'a') : x;
                y = (y >= L'A' && y <= L'Z') ? static_cast<wchar_t>(y - L'A' + L'a') : y;
                if (x != y)
                {
                    return false;
                }
            }
            return true;
        }
    }

    /// <summary>
    /// The best rank of a token's scopes for a kind of call: 0 = it holds the first (most specific) scope of ScopesFor, 1 =
    /// the second, …; -1 = it holds none and cannot make the call.
    /// </summary>
    /// <param name="scopes">The token's scopes.</param>
    /// <param name="op">The kind of call.</param>
    /// <returns>The rank, or -1.</returns>
    inline int ScopeRank(const std::vector<std::wstring>& scopes, GraphOp op) noexcept
    {
        const auto& wanted = ScopesFor(op);
        for (size_t rank = 0; rank < wanted.size(); ++rank)
        {
            for (const std::wstring& s : scopes)
            {
                if (detail::ScopeEquals(s, wanted[rank]))
                {
                    return static_cast<int>(rank);
                }
            }
        }
        return -1;
    }

    /// <summary>A token source as the router sees it (§4.1): its name, its scopes, and whether it has a token now.</summary>
    struct TokenSourceView
    {
        /// <summary>"azure-cli" or "app", for the log.</summary>
        std::wstring name;
        /// <summary>The scopes its current token holds.</summary>
        std::vector<std::wstring> scopes;
        /// <summary>It has a token now (signed in, not expired).</summary>
        bool available{ false };
    };

    /// <summary>A (source index, kind of call) pair that answered 403, so the router skips it for a while (§4.2).</summary>
    using RefusedPair = std::pair<size_t, GraphOp>;

    /// <summary>
    /// Which token source makes a kind of call (§4.2): among the available sources not refused for it, the one with the best
    /// ScopeRank; a tie goes to the lower index. With the Azure CLI (Group.ReadWrite.All) and an app (ChannelMessage.Send,
    /// ChannelMessage.Read.All, Files.ReadWrite): posts, reads, reactions and uploads go to the app, edits to the CLI.
    /// </summary>
    /// <param name="op">The kind of call.</param>
    /// <param name="sources">The sources.</param>
    /// <param name="refused">Pairs that answered 403 recently.</param>
    /// <returns>The source's index, or nothing when no source can make the call (the feature then degrades).</returns>
    inline std::optional<size_t> PickTokenFor(GraphOp op, const std::vector<TokenSourceView>& sources, const std::vector<RefusedPair>& refused)
    {
        std::optional<size_t> best;
        int bestRank = -1;
        for (size_t k = 0; k < sources.size(); ++k)
        {
            if (!sources[k].available)
            {
                continue;
            }
            if (std::find(refused.begin(), refused.end(), RefusedPair{ k, op }) != refused.end())
            {
                continue;
            }
            const int rank = ScopeRank(sources[k].scopes, op);
            if (rank < 0)
            {
                continue;
            }
            if (!best || rank < bestRank)
            {
                best = k;
                bestRank = rank;
            }
        }
        return best;
    }

    // ===== 10. Inbound messages =============================================================================================

    /// <summary>A channel message as the poll reads it (§7).</summary>
    struct InboundMessage
    {
        /// <summary>Its id (also its creation time in ms, as Teams makes ids; never relied on).</summary>
        std::wstring id;
        /// <summary>The root it replies to ("" = it is a root).</summary>
        std::wstring replyToId;
        /// <summary>The user who wrote it ("" = an app or the system).</summary>
        std::wstring fromUserId;
        /// <summary>Its body's HTML (or text).</summary>
        std::wstring html;
        /// <summary>Its plain text (PlainTextFromTeamsHtml).</summary>
        std::wstring text;
        /// <summary>A root's subject.</summary>
        std::wstring subject;
        /// <summary>"message", "systemEventMessage", …</summary>
        std::wstring messageType;
        /// <summary>The deep link.</summary>
        std::wstring webUrl;
        /// <summary>When it was written (Unix ms).</summary>
        int64_t createdMs{ 0 };
        /// <summary>When it last changed, a reaction included (Unix ms).</summary>
        int64_t modifiedMs{ 0 };
        /// <summary>
        /// When its author last EDITED its words (Graph's lastEditedDateTime, Unix ms; 0 = never edited). A reaction does not
        /// move it, so it tells an edit from every other change (TEAMS_CHANNEL.md 15.9: a waiting reply that was edited).
        /// </summary>
        int64_t editedMs{ 0 };
        /// <summary>It was deleted (deletedDateTime set).</summary>
        bool deleted{ false };
        /// <summary>Its reactions.</summary>
        std::vector<Reaction> reactions;
    };

    /// <summary>Reads a chatMessage JSON into an InboundMessage; a missing field is left empty.</summary>
    /// <param name="m">The chatMessage.</param>
    /// <returns>The message.</returns>
    /// <exception cref="std::bad_alloc">If the message cannot be allocated.</exception>
    inline InboundMessage ParseInboundMessage(const json::Value& m)
    {
        InboundMessage x;
        x.id = m.StrAt(L"id");
        x.replyToId = m.StrAt(L"replyToId");
        x.messageType = m.StrAt(L"messageType");
        x.subject = m.StrAt(L"subject");
        x.webUrl = m.StrAt(L"webUrl");
        x.createdMs = ParseGraphTimeMs(m.StrAt(L"createdDateTime"));
        x.modifiedMs = ParseGraphTimeMs(m.StrAt(L"lastModifiedDateTime"));
        x.editedMs = ParseGraphTimeMs(m.StrAt(L"lastEditedDateTime")); // null for a message that was never edited: 0
        if (const json::Value* del = m.Find(L"deletedDateTime"))
        {
            x.deleted = del->type == json::Value::Type::Str && !del->str.empty();
        }
        if (const json::Value* from = m.Find(L"from"))
        {
            if (const json::Value* user = from->Find(L"user"))
            {
                x.fromUserId = user->StrAt(L"id");
            }
        }
        if (const json::Value* body = m.Find(L"body"))
        {
            x.html = body->StrAt(L"content");
            x.text = body->StrAt(L"contentType") == L"text" ? detail::Trim(x.html) : PlainTextFromTeamsHtml(x.html);
        }
        x.reactions = ParseReactions(m);
        return x;
    }

    /// <summary>
    /// Does a text start with one of the markers in a space-separated list (`teamsForeignMarkers`, §10)? Leading white space
    /// of the text is skipped; markers are compared selectors aside, so "🤖" matches "🤖️".
    /// </summary>
    /// <param name="text">The text.</param>
    /// <param name="markers">The markers, separated by spaces ("" = none).</param>
    /// <returns>True when the text starts with one.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline bool StartsWithAnyMarker(std::wstring_view text, std::wstring_view markers)
    {
        const std::wstring t = NormalizeEmoji(detail::Trim(text));
        size_t at = 0;
        while (at < markers.size())
        {
            const size_t space = markers.find(L' ', at);
            const size_t end = space == std::wstring_view::npos ? markers.size() : space;
            if (end > at)
            {
                const std::wstring m = NormalizeEmoji(markers.substr(at, end - at));
                if (!m.empty() && t.compare(0, m.size(), m) == 0)
                {
                    return true;
                }
            }
            at = end + 1;
        }
        return false;
    }

    /// <summary>Whose message one read from the channel is (TEAMS_CHANNEL.md §15.2).</summary>
    enum class InboundKind
    {
        /// <summary>Another user wrote it, or no user at all (an app): ignored. Only the owner commands.</summary>
        Other,
        /// <summary>A system message, or a deleted one: ignored.</summary>
        System,
        /// <summary>It starts with one of the three signs, or with a marker of another tool: a tool's post, never the owner's words.</summary>
        Tool,
        /// <summary>Its id is in the list of Agentmaster's own posts: the belt for a post whose sign was not seen.</summary>
        Own,
        /// <summary>The owner's own words: a prompt, a command, an answer.</summary>
        Owner
    };

    /// <summary>An inbound kind's word in the state file (a thread's memory keeps it with each reply, Thread::seen).</summary>
    /// <param name="k">The kind.</param>
    /// <returns>The word (a static string).</returns>
    inline const wchar_t* InboundKindWord(InboundKind k) noexcept
    {
        switch (k)
        {
        case InboundKind::System:
            return L"system";
        case InboundKind::Tool:
            return L"tool";
        case InboundKind::Own:
            return L"own";
        case InboundKind::Owner:
            return L"owner";
        case InboundKind::Other:
        default:
            return L"other";
        }
    }

    /// <summary>An inbound kind from its word (InboundKindWord's inverse; an unknown word = Other).</summary>
    /// <param name="w">The word.</param>
    /// <returns>The kind.</returns>
    inline InboundKind InboundKindFromWord(std::wstring_view w) noexcept
    {
        for (const InboundKind k : { InboundKind::System, InboundKind::Tool, InboundKind::Own, InboundKind::Owner })
        {
            if (w == InboundKindWord(k))
            {
                return k;
            }
        }
        return InboundKind::Other;
    }

    /// <summary>
    /// The reader's tests for one message, in their order (TEAMS_CHANNEL.md §15.2): another user's → Other; a deleted
    /// message, or one whose type is not "message" (a system message, an object with no type) → System; a text that starts
    /// with a sign (SignOf) or with a marker of another tool → Tool; an id in Agentmaster's own list → Own; anything else →
    /// Owner. Both Agentmaster and the owner write as the owner, so the USER of a message cannot tell them apart: the sign
    /// does, and it needs no memory.
    /// </summary>
    /// <param name="m">The message (its `text` is the plain text, emoji kept: PlainTextFromTeamsHtml).</param>
    /// <param name="ownerId">The owner's object id ("" = not known: nothing is the owner's).</param>
    /// <param name="ownPostIds">The ids of the posts Agentmaster made (the belt): for a reply in a session's thread that
    /// thread's own list (Thread::ownPosts), anywhere else the service's run-long list.</param>
    /// <param name="foreignMarkers">Other tools' markers (`teamsForeignMarkers`, space-separated; "" = none).</param>
    /// <returns>Whose message it is.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline InboundKind ClassifyInbound(const InboundMessage& m, std::wstring_view ownerId, const std::map<std::wstring, int64_t>& ownPostIds,
                                       std::wstring_view foreignMarkers)
    {
        if (ownerId.empty() || m.fromUserId != ownerId)
        {
            return InboundKind::Other;
        }
        // Only a plain message can be anybody's words. A message with no type at all (an object that is not a whole
        // chatMessage) is not taken for one: nothing that is not clearly the owner's may run on the PC.
        if (m.deleted || m.messageType != L"message")
        {
            return InboundKind::System;
        }
        if (StartsWithSign(m.text) || StartsWithAnyMarker(m.text, foreignMarkers))
        {
            return InboundKind::Tool;
        }
        if (ownPostIds.find(m.id) != ownPostIds.end())
        {
            return InboundKind::Own;
        }
        return InboundKind::Owner;
    }

    /// <summary>
    /// Did the owner write this message (§7.2, §15.2)? ClassifyInbound's Owner verdict with no marker of another tool: the
    /// owner is its user, it is a plain message that is not deleted, its text starts with none of Agentmaster's signs, and
    /// its id is not in Agentmaster's own list.
    /// </summary>
    /// <param name="m">The message.</param>
    /// <param name="ownerId">The owner's object id.</param>
    /// <param name="ownPostIds">The ids of the posts Agentmaster made.</param>
    /// <returns>True for the owner's own message.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline bool IsOwnerMessage(const InboundMessage& m, std::wstring_view ownerId, const std::map<std::wstring, int64_t>& ownPostIds)
    {
        return ClassifyInbound(m, ownerId, ownPostIds, {}) == InboundKind::Owner;
    }

    /// <summary>A reply or a new post older than this when it is first read is history: nothing is offered for it (§15.9).</summary>
    inline constexpr int64_t kBacklogOfferMaxAgeMs = 24LL * 3'600'000;

    /// <summary>What the age of the owner's message, when it is first read, lets it do (TEAMS_CHANNEL.md §15.9).</summary>
    enum class AgeVerdict
    {
        /// <summary>Younger than 10 minutes (the Telegram bot's kBacklogAgeMs): it acts.</summary>
        Act,
        /// <summary>Older, up to 24 hours: it is offered (✅ sends it or opens its session, ❌ drops it).</summary>
        Offer,
        /// <summary>Older than 24 hours: history. Nothing is posted for it.</summary>
        History
    };

    /// <summary>
    /// The age rule (§15.9), the Telegram bot's own (Msg::IsBacklogUpdate): a message the owner wrote long ago must not run
    /// as if it were written now, so one that is 10 minutes old or more when it is first read is offered instead of run; one
    /// older than a day is history, so the first read of an old channel offers nothing. Both times are Graph's
    /// (TEAMS_CHANNEL.md §15.5): the PC's clock takes no part.
    /// </summary>
    /// <param name="createdMs">When the message was written (Graph's createdDateTime, Unix ms; 0 = not known: it acts).</param>
    /// <param name="graphNowMs">Graph's time now (the PC's clock corrected by Graph's Date header).</param>
    /// <returns>The verdict.</returns>
    inline AgeVerdict ClassifyAge(int64_t createdMs, int64_t graphNowMs) noexcept
    {
        if (!Msg::IsBacklogUpdate(createdMs, graphNowMs))
        {
            return AgeVerdict::Act;
        }
        return graphNowMs - createdMs < kBacklogOfferMaxAgeMs ? AgeVerdict::Offer : AgeVerdict::History;
    }

    /// <summary>What a new root in the channel is (§7.2, §9.1).</summary>
    enum class NewRootVerdict
    {
        /// <summary>Not for Agentmaster: its own post, another tool's (a marker), someone else's, a system message, an empty post.</summary>
        Ignore,
        /// <summary>The owner's new post: it opens a new session, its text the first prompt (D-C9).</summary>
        NewSession
    };

    /// <summary>The rule for a new root post (§9.1, D-C9).</summary>
    /// <param name="m">The root.</param>
    /// <param name="ownerId">The owner's object id.</param>
    /// <param name="ownPostIds">The ids of the posts Agentmaster made.</param>
    /// <param name="foreignMarkers">Other tools' markers (`teamsForeignMarkers`).</param>
    /// <returns>The verdict.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline NewRootVerdict ClassifyNewRoot(const InboundMessage& m, std::wstring_view ownerId, const std::map<std::wstring, int64_t>& ownPostIds,
                                          std::wstring_view foreignMarkers)
    {
        // §15.2: a root that starts with a sign is a tool's (a card, the legend, the Search root — Agentmaster's own or
        // another install's), whatever any list of ids says; only the owner's own words open a session.
        if (!m.replyToId.empty() || m.text.empty() || ClassifyInbound(m, ownerId, ownPostIds, foreignMarkers) != InboundKind::Owner)
        {
            return NewRootVerdict::Ignore;
        }
        return NewRootVerdict::NewSession;
    }

    // ===== 11. The channel state ============================================================================================

    /// <summary>The state document's format version (§5).</summary>
    inline constexpr int kChannelStateVersion = 1;
    /// <summary>
    /// How long the journal keeps Agentmaster's own REACTIONS (ChannelState::ownReactions, §7.2): one day. An entry is
    /// needed only until the next read of its message took the reaction in (the read's "reactions at the last read" holds
    /// it from then on), and every reaction Agentmaster sets is a status emoji, which no rule reads as an action
    /// (IsStatusEmoji). The list is in the store's HEAD row, which a poll writes again (the delta link changes), so it
    /// must stay short (TEAMS_CHANNEL.md §15.11). v1 kept 14 days here, together with the ids of every post — those are
    /// in each thread's own row now (Thread::ownPosts).
    /// </summary>
    inline constexpr int64_t kJournalKeepMs = 24LL * 3'600'000;
    /// <summary>
    /// How long the row of a CLOSED session's thread stays in the store after the session was found closed
    /// (TEAMS_CHANNEL.md §15.11): 30 days. The thread itself stays in Teams; a session resumed later gets a new one.
    /// </summary>
    inline constexpr int64_t kClosedThreadKeepMs = 30LL * 24 * 3'600'000;
    /// <summary>
    /// The most of Agentmaster's own posts a thread's row keeps by id (Thread::ownPosts). A read of the thread takes them
    /// out again, so the list is this long only when 200 posts went into one thread between two reads of it.
    /// </summary>
    inline constexpr size_t kThreadOwnPostsMax = 200;

    /// <summary>How long a root that was handled as a new post stays in the state (ChannelState::doneRoots).</summary>
    /// <remarks>Twice kBacklogOfferMaxAgeMs: a post older than a day is history by its age alone, so its entry is not needed.</remarks>
    inline constexpr int64_t kDoneRootKeepMs = 2 * kBacklogOfferMaxAgeMs;

    /// <summary>One reply a thread's read has seen (§15.8): its id, when it was written, and whose it was.</summary>
    struct SeenReply
    {
        /// <summary>The reply's id.</summary>
        std::wstring id;
        /// <summary>When it was written (Graph's createdDateTime, Unix ms).</summary>
        int64_t ms{ 0 };
        /// <summary>
        /// Whose the read found it to be (ClassifyInbound). Kept for the person who reads the state file: a seen reply is
        /// never handled again whatever its kind, so no decision reads this.
        /// </summary>
        InboundKind kind{ InboundKind::Other };
    };

    /// <summary>A session's thread (§5).</summary>
    struct Thread
    {
        /// <summary>The session.</summary>
        std::wstring sessionId;
        /// <summary>The root post (the card).</summary>
        std::wstring rootId;
        /// <summary>The root's deep link.</summary>
        std::wstring webUrl;
        /// <summary>The card's last posted hash (CardHash); 0 = not posted.</summary>
        uint64_t cardHash{ 0 };
        /// <summary>
        /// The FACTS of the card Graph last took (CardFactsHash, TEAMS_CHANNEL.md §15.10); 0 = not known (a row written
        /// before this member, or a post of the owner's that became the card): the card's next difference then counts as a
        /// changed fact, and is edited once.
        /// </summary>
        uint64_t cardFactsHash{ 0 };
        /// <summary>
        /// The thread's STATE LINE as the channel shows it now: the root's subject as Graph last took it, or — while no
        /// source can edit (§4.2) — the line last told in a reply. "" = not known. Kept in the row so that a start tells
        /// no state line a second time.
        /// </summary>
        std::wstring stateLine;
        /// <summary>
        /// The model the card shows ("" = none): one of the three facts a restart loses until the session's transcript was
        /// read again (the Telegram bot's TopicRecord::cardModel, MESSAGING.md §21.67). The card's next render takes it
        /// where this run does not know the session's own yet (CardPlaceFactsForThread), so a start edits no card.
        /// </summary>
        std::wstring cardModel;
        /// <summary>The effort the card shows ("" = none); as cardModel. Known of a running claude only.</summary>
        std::wstring cardEffort;
        /// <summary>The context size the card shows, in thousands of tokens (0 = none); as cardModel.</summary>
        int64_t cardContextK{ 0 };
        /// <summary>
        /// When the thread of a CLOSED session was finished (Unix ms; 0 = it is not): its card says "closed" (Graph took
        /// it) and its transcript is mirrored to its end. From then on the thread is not visited (§15.10: a closed
        /// session's card is written once and never again) — until the session is open again, which clears this.
        /// </summary>
        int64_t closedShownMs{ 0 };
        /// <summary>
        /// When the session was found CLOSED (Unix ms, the PC's clock; 0 = it is open, or was not found closed yet). The
        /// row leaves the store kClosedThreadKeepMs after it (§15.11, DropExpiredClosedThreads). A session that is open
        /// again clears it.
        /// </summary>
        int64_t closedAtMs{ 0 };
        /// <summary>
        /// The row was ADOPTED from a card found in the channel (§15.11: a store that was lost), and Graph took no card
        /// from this row since: the card's hashes are not known (0), only its state line (the root's subject) and whether
        /// it said "closed". The card's step treats such a card by those two (AdoptedCardVerdict); the first card Graph
        /// takes clears this (RecordCardFace).
        /// </summary>
        bool adopted{ false };
        /// <summary>The adopted card said "closed" when it was found (CardSaysClosed). Read only while `adopted` is set.</summary>
        bool adoptedClosed{ false };
        /// <summary>
        /// The mirror takes this thread up at its transcript's END (§15.11: an adopted thread's history is in the thread
        /// already, by its earlier life): when the mirror first knows the transcript, the cursor is set to the end of its
        /// last complete line, and this is cleared. A transcript that does not exist then is read from its start.
        /// </summary>
        bool mirrorFromEnd{ false };
        /// <summary>When the thread was made (Unix ms; an adopted thread: when Graph says its root was written).</summary>
        int64_t createdMs{ 0 };
        /// <summary>When the card was last edited (Unix ms).</summary>
        int64_t lastCardEditMs{ 0 };
        /// <summary>The transcript the mirror reads.</summary>
        std::wstring transcriptPath;
        /// <summary>How far the mirror has read it (bytes).</summary>
        int64_t transcriptOffset{ 0 };
        /// <summary>The history replay is finished.</summary>
        bool historyDone{ false };
        /// <summary>
        /// The thread's memory (§15.8): its newest replies that a read has classified — the owner's, Agentmaster's and any
        /// tool's alike —, oldest first, kThreadSeenMax at most. A reply whose id is here is never handled again, and a read
        /// stops paging when it meets one. A reply that Graph lists late (after a newer one was read) is not here yet, so it
        /// is still taken: this is what one time mark (v1's lastReplyMs) could not do.
        /// </summary>
        std::vector<SeenReply> seen;
        /// <summary>
        /// The creation time under which nothing in the thread is read (Unix ms, Graph's clock): the thread's start, the last
        /// reply a new post's steps read (§9.1), or the oldest id still in `seen` once older ones were dropped from it.
        /// </summary>
        int64_t floorMs{ 0 };
        /// <summary>The root's reactions at the last read.</summary>
        std::vector<Reaction> rootReactions;
        /// <summary>
        /// The owner's words of the post this thread's root WAS (§9.1: a new session from a new post): the card keeps them,
        /// since Agentmaster edits that post into the card. "" = a root Agentmaster posted itself.
        /// </summary>
        std::wstring firstPrompt;
        /// <summary>
        /// The posts Agentmaster made in this thread whose answers came and that no read of the thread has met yet:
        /// message id → when Graph wrote it (Unix ms; 0 = not said). §15.2's fourth test: a reply whose id is here is
        /// Agentmaster's, whatever its text starts with — the belt for a post whose sign Teams stored in a form nobody
        /// measured. kThreadOwnPostsMax at most; a read takes out the ones it met (ForgetReadOwnPosts). v1 kept every
        /// post id of 14 days in one list for the whole channel; that list was written whole at every save.
        /// </summary>
        /// <remarks>
        /// ⚠ Never put such an id into `seen` instead: an id that is there before a read met its reply ends a paged read
        /// at that reply (ReadThreadPage's reachedKnown), and a burst of them raises the floor (RememberSeen) above a
        /// reply of the owner's that no read has seen yet.
        /// </remarks>
        std::map<std::wstring, int64_t> ownPosts;
    };

    /// <summary>A message whose reactions the poll watches (§7.2): an open question, a confirm, a queued prompt, a backlog answer, a wizard step.</summary>
    struct Watched
    {
        /// <summary>The message.</summary>
        std::wstring messageId;
        /// <summary>Its thread's root.</summary>
        std::wstring rootId;
        /// <summary>What it is.</summary>
        MessageKind kind{ MessageKind::Other };
        /// <summary>The session it is about ("" = none: the legend, a wizard before its session).</summary>
        std::wstring sessionId;
        /// <summary>What it carries: a question's id, a queued prompt's id, the confirmed action's word, a backlog's text.</summary>
        std::wstring payload;
        /// <summary>When it stops being watched (Unix ms; 0 = never on its own).</summary>
        int64_t expiresMs{ 0 };
        /// <summary>Its reactions at the last read.</summary>
        std::vector<Reaction> reactions;
    };

    // ----- A new session's steps, and a step's default for a period (TEAMS_CHANNEL.md §15.12; the owner's D-C16) -----
    //
    // A new post of the owner's opens a session in three steps: the folder, the model, the window. The owner can keep a
    // step's pick as its DEFAULT for a period ("1d", "7d", "14d", "1m", "3m" — the owner's own list): while it runs, that
    // step is not asked. The defaults are the connector's state (they outlive a restart), so their types stand here,
    // before the state; the steps' texts and rules are in section 21.

    /// <summary>A step of a new session from a new post (D-C16: "Three steps").</summary>
    enum class WizardStep
    {
        /// <summary>Which folder the session works in.</summary>
        Folder,
        /// <summary>Which model it runs (the settings' model, a listed model, a preset).</summary>
        Model,
        /// <summary>Which window its tab opens in.</summary>
        Window
    };

    /// <summary>A step's word in a watch's payload, in the state and in the owner's `/defaults stop …`.</summary>
    /// <param name="step">The step.</param>
    /// <returns>"folder", "model" or "window" (a static string; "folder" for a value outside the enum).</returns>
    inline const wchar_t* WizardStepWord(WizardStep step) noexcept
    {
        switch (step)
        {
        case WizardStep::Model:
            return L"model";
        case WizardStep::Window:
            return L"window";
        case WizardStep::Folder:
        default:
            return L"folder";
        }
    }

    /// <summary>WizardStepWord's inverse.</summary>
    /// <param name="word">The word (exact, lower case).</param>
    /// <returns>The step; nothing for any other word.</returns>
    inline std::optional<WizardStep> WizardStepFromWord(std::wstring_view word) noexcept
    {
        for (const WizardStep step : { WizardStep::Folder, WizardStep::Model, WizardStep::Window })
        {
            if (word == WizardStepWord(step))
            {
                return step;
            }
        }
        return std::nullopt;
    }

    /// <summary>The longest period a default runs for: "3m", 90 days. A stored end past now + this is cut back to it (a PC clock that jumped).</summary>
    inline constexpr int64_t kNewSessionDefaultMaxMs = 90LL * 24 * 60 * 60 * 1000;

    /// <summary>One period the owner can keep a pick for (D-C16: "1d, 7d, 14d, 1m, 3m").</summary>
    struct DefaultPeriod
    {
        /// <summary>The word the owner replies ("7d").</summary>
        std::wstring_view word;
        /// <summary>How long it runs (ms).</summary>
        int64_t ms;
        /// <summary>The period in the owner's words ("7 days").</summary>
        std::wstring_view said;
    };

    /// <summary>The periods, in the owner's order. A month is 30 days: a default must end at a time the owner can foresee.</summary>
    inline constexpr DefaultPeriod kDefaultPeriods[] = {
        { L"1d", 1LL * 24 * 60 * 60 * 1000, L"1 day" },
        { L"7d", 7LL * 24 * 60 * 60 * 1000, L"7 days" },
        { L"14d", 14LL * 24 * 60 * 60 * 1000, L"14 days" },
        { L"1m", 30LL * 24 * 60 * 60 * 1000, L"30 days" },
        { L"3m", 90LL * 24 * 60 * 60 * 1000, L"90 days" },
    };

    /// <summary>
    /// The period a reply under a step asks for: the reply is ONE of the period words and nothing else ("7d", " 1M ";
    /// letters in either case). A reply with any other word beside it is no period: "7d please" is words.
    /// </summary>
    /// <param name="text">The reply's plain text.</param>
    /// <returns>The period, or null when the reply is not one.</returns>
    /// <exception cref="std::bad_alloc">If the trimmed text cannot be allocated.</exception>
    inline const DefaultPeriod* ParseDefaultPeriod(std::wstring_view text)
    {
        std::wstring word = detail::Trim(text);
        for (wchar_t& c : word)
        {
            if (c >= L'A' && c <= L'Z')
            {
                c = static_cast<wchar_t>(c - L'A' + L'a');
            }
        }
        for (const DefaultPeriod& p : kDefaultPeriods)
        {
            if (word == p.word)
            {
                return &p;
            }
        }
        return nullptr;
    }

    /// <summary>The period in the owner's words for a length in ms ("7 days"); the days counted for a length that is no listed period.</summary>
    /// <param name="ms">The length (ms).</param>
    /// <returns>The words.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline std::wstring DefaultPeriodSaid(int64_t ms)
    {
        for (const DefaultPeriod& p : kDefaultPeriods)
        {
            if (p.ms == ms)
            {
                return std::wstring{ p.said };
            }
        }
        const int64_t days = (std::max)(int64_t{ 1 }, ms / (24LL * 60 * 60 * 1000));
        return std::to_wstring(days) + (days == 1 ? L" day" : L" days");
    }

    /// <summary>One step's default: what the step takes by itself, and until when.</summary>
    struct NewSessionDefault
    {
        /// <summary>
        /// What the step takes. Folder: the folder's path. Model: the launch target (a model id, "@preset"; "" = the
        /// settings' model). Window: the window's id; "" = the RULE "the window of the folder's newest open tab, right
        /// after it", which is worked out anew for each post.
        /// </summary>
        std::wstring value;
        /// <summary>What the owner reads for it (the folder's path, the model's name, the window's name).</summary>
        std::wstring label;
        /// <summary>When it ends (the PC's clock, Unix ms); 0 = the step has no default.</summary>
        int64_t untilMs{ 0 };
    };

    /// <summary>The three steps' defaults (ChannelState::newSessionDefaults).</summary>
    struct NewSessionDefaults
    {
        /// <summary>The folder step's.</summary>
        NewSessionDefault folder;
        /// <summary>The model step's.</summary>
        NewSessionDefault model;
        /// <summary>The window step's.</summary>
        NewSessionDefault window;
    };

    /// <summary>A step's default (to read or to change).</summary>
    /// <param name="d">The defaults.</param>
    /// <param name="step">The step.</param>
    /// <returns>Its default.</returns>
    inline NewSessionDefault& DefaultOf(NewSessionDefaults& d, WizardStep step) noexcept
    {
        return step == WizardStep::Model ? d.model : (step == WizardStep::Window ? d.window : d.folder);
    }

    /// <summary>A step's default (to read).</summary>
    /// <param name="d">The defaults.</param>
    /// <param name="step">The step.</param>
    /// <returns>Its default.</returns>
    inline const NewSessionDefault& DefaultOf(const NewSessionDefaults& d, WizardStep step) noexcept
    {
        return step == WizardStep::Model ? d.model : (step == WizardStep::Window ? d.window : d.folder);
    }

    /// <summary>Does a step's default run now?</summary>
    /// <param name="d">The default.</param>
    /// <param name="nowMs">The clock (the PC's, Unix ms).</param>
    /// <returns>True while its end is ahead.</returns>
    inline bool NewSessionDefaultRuns(const NewSessionDefault& d, int64_t nowMs) noexcept
    {
        return d.untilMs > nowMs;
    }

    /// <summary>
    /// Keeps a step's pick as that step's default for a period (D-C16). A period that is not positive sets nothing; one
    /// past kNewSessionDefaultMaxMs is cut back to it.
    /// </summary>
    /// <param name="d">The defaults (changed in place).</param>
    /// <param name="step">The step.</param>
    /// <param name="value">What the step takes (NewSessionDefault::value).</param>
    /// <param name="label">What the owner reads for it.</param>
    /// <param name="nowMs">The clock (the PC's, Unix ms).</param>
    /// <param name="periodMs">How long it runs (ms).</param>
    /// <returns>True when a default was set.</returns>
    /// <exception cref="std::bad_alloc">If the value or the label cannot be stored.</exception>
    inline bool SetNewSessionDefault(NewSessionDefaults& d, WizardStep step, std::wstring value, std::wstring label, int64_t nowMs, int64_t periodMs)
    {
        if (periodMs <= 0)
        {
            return false;
        }
        NewSessionDefault& slot = DefaultOf(d, step);
        slot.value = std::move(value);
        slot.label = std::move(label);
        slot.untilMs = nowMs + (std::min)(periodMs, kNewSessionDefaultMaxMs);
        return true;
    }

    /// <summary>Ends a step's default.</summary>
    /// <param name="d">The defaults (changed in place).</param>
    /// <param name="step">The step.</param>
    /// <returns>True when the step had a default (running or ended and not pruned yet).</returns>
    inline bool StopNewSessionDefault(NewSessionDefaults& d, WizardStep step) noexcept
    {
        NewSessionDefault& slot = DefaultOf(d, step);
        const bool had = slot.untilMs != 0;
        slot = NewSessionDefault{};
        return had;
    }

    /// <summary>
    /// Drops the defaults that ended, and cuts an end that lies further ahead than the longest period back to it (the PC's
    /// clock was set back after the default was made).
    /// </summary>
    /// <param name="d">The defaults (changed in place).</param>
    /// <param name="nowMs">The clock (the PC's, Unix ms).</param>
    /// <returns>True when anything changed (the state is then saved).</returns>
    inline bool PruneNewSessionDefaults(NewSessionDefaults& d, int64_t nowMs) noexcept
    {
        bool changed = false;
        for (const WizardStep step : { WizardStep::Folder, WizardStep::Model, WizardStep::Window })
        {
            NewSessionDefault& slot = DefaultOf(d, step);
            if (slot.untilMs == 0)
            {
                continue;
            }
            if (slot.untilMs <= nowMs)
            {
                slot = NewSessionDefault{};
                changed = true;
            }
            else if (slot.untilMs > nowMs + kNewSessionDefaultMaxMs)
            {
                slot.untilMs = nowMs + kNewSessionDefaultMaxMs;
                changed = true;
            }
        }
        return changed;
    }

    /// <summary>The defaults as the state's JSON: one member per step that HAS a default ("folder", "model", "window"), each {value, label, untilMs}.</summary>
    /// <param name="d">The defaults.</param>
    /// <returns>The object (empty when no step has one).</returns>
    /// <exception cref="std::bad_alloc">If the object cannot be allocated.</exception>
    inline json::Value NewSessionDefaultsToJson(const NewSessionDefaults& d)
    {
        json::Value root = json::Value::MkObj();
        for (const WizardStep step : { WizardStep::Folder, WizardStep::Model, WizardStep::Window })
        {
            const NewSessionDefault& slot = DefaultOf(d, step);
            if (slot.untilMs == 0)
            {
                continue;
            }
            json::Value o = json::Value::MkObj();
            o.Set(L"value", json::Value::MkStr(slot.value));
            o.Set(L"label", json::Value::MkStr(slot.label));
            o.Set(L"untilMs", json::Value::MkNum(static_cast<double>(slot.untilMs)));
            root.Set(WizardStepWord(step), std::move(o));
        }
        return root;
    }

    /// <summary>NewSessionDefaultsToJson's inverse. A member that is missing, is no object or has no end reads as "no default".</summary>
    /// <param name="v">The state's member (null = the state has none).</param>
    /// <returns>The defaults.</returns>
    /// <exception cref="std::bad_alloc">If a value cannot be allocated.</exception>
    inline NewSessionDefaults NewSessionDefaultsFromJson(const json::Value* v)
    {
        NewSessionDefaults d;
        if (!v || v->type != json::Value::Type::Obj)
        {
            return d;
        }
        for (const WizardStep step : { WizardStep::Folder, WizardStep::Model, WizardStep::Window })
        {
            const json::Value* o = v->Find(WizardStepWord(step));
            if (!o || o->type != json::Value::Type::Obj || o->I64At(L"untilMs") <= 0)
            {
                continue;
            }
            NewSessionDefault& slot = DefaultOf(d, step);
            slot.value = o->StrAt(L"value");
            slot.label = o->StrAt(L"label");
            slot.untilMs = o->I64At(L"untilMs");
        }
        return d;
    }

    /// <summary>
    /// The connector's persisted state (§5, §15.11): one row store per channel, `messaging\teams\state-&lt;8 hex&gt;.db`
    /// (ChannelStateDbLeaf; the Telegram bot's Msg::StateDb). The store keeps the state's document cut into rows: one row
    /// per thread (the document's `topics` list, each element keyed by its `sessionId`) and one HEAD row for everything
    /// else. A save writes only the rows whose text changed — so what changes often and belongs to one thread lives in
    /// that thread's row, and the head stays small (a poll writes it again: the delta link).
    /// </summary>
    struct ChannelState
    {
        /// <summary>The format version.</summary>
        int version{ kChannelStateVersion };
        /// <summary>The team the state belongs to (a changed setting starts a new state).</summary>
        std::wstring teamId;
        /// <summary>The channel the state belongs to.</summary>
        std::wstring channelId;
        /// <summary>The legend post's id ("" = not made yet).</summary>
        std::wstring legendId;
        /// <summary>The 🔎 Search thread's root ("" = not made yet).</summary>
        std::wstring searchId;
        /// <summary>The delta link of the last read ("" = start with a full sync).</summary>
        std::wstring deltaLink;
        /// <summary>The threads, by session id.</summary>
        std::map<std::wstring, Thread> threads;
        /// <summary>The watched messages.</summary>
        std::vector<Watched> watched;
        /// <summary>The journal of Agentmaster's own reactions (kept kJournalKeepMs).</summary>
        std::vector<OwnReaction> ownReactions;
        /// <summary>The legend's reactions at the last read.</summary>
        std::vector<Reaction> legendReactions;
        /// <summary>
        /// The owner's new posts that were handled once (TEAMS_CHANNEL.md §15.9): root id → when (the PC's clock, Unix ms). A
        /// post gets its folder step, or its offer, ONE time; the delta returns the post again at every reply under it, and
        /// after a restart nothing in memory says that it was handled. Entries leave after kDoneRootKeepMs.
        /// </summary>
        std::map<std::wstring, int64_t> doneRoots;
        /// <summary>
        /// When Graph says the legend post was written (Unix ms; 0 = not known): when two installs posted a legend at the
        /// same moment, the OLDER post is the legend (TEAMS_CHANNEL.md §15.3).
        /// </summary>
        int64_t legendCreatedMs{ 0 };
        /// <summary>The connector could READ this channel at some time (§15.10): only then is "it cannot read" a loss to tell.</summary>
        bool couldRead{ false };
        /// <summary>The connector could EDIT in this channel at some time (§15.10).</summary>
        bool couldEdit{ false };
        /// <summary>The owner was told that the connector cannot read (told once per loss; its end is told once, and clears this).</summary>
        bool toldReadLost{ false };
        /// <summary>The owner was told that the connector cannot edit (as toldReadLost).</summary>
        bool toldEditLost{ false };
        /// <summary>
        /// The owner was told AT THE PC, by a notification, that the connector cannot read (§15.10; told once per loss, and
        /// its end clears this). A mark of its own beside toldReadLost: the channel's notice needs a legend and a token
        /// that still posts, and the PC's notification needs neither, so one can be told while the other still waits.
        /// </summary>
        bool toldReadLostAtPc{ false };
        /// <summary>
        /// The channel is being read from its start with NO thread row in the store (TEAMS_CHANNEL.md §15.11: a first
        /// start, or a store that was lost). Until that read reaches the channel's present while this install works, a
        /// card of this install's that the read lists is a candidate for adoption, and no new thread is posted (for
        /// kAdoptHoldMaxMs of a run at most). Kept in the store: a run that ends in between starts the read over
        /// (ResetForAdoption), since the cards it had found were only in memory.
        /// </summary>
        bool adopting{ false };
        /// <summary>
        /// The steps of a new session that are NOT asked now, each with what it takes and until when (TEAMS_CHANNEL.md
        /// §15.12, D-C16). In the head row: it changes only when the owner sets or stops a default, or one ends.
        /// </summary>
        NewSessionDefaults newSessionDefaults;
        /// <summary>
        /// The time of the newest reply of the owner's under the LEGEND that was handled (Graph's clock, Unix ms; 0 = none
        /// yet): a command written there (`/defaults`, `/status`, `/help`) runs once, also across a restart.
        /// </summary>
        int64_t legendReadToMs{ 0 };
    };

    /// <summary>A message kind's word in the state file.</summary>
    /// <param name="k">The kind.</param>
    /// <returns>The word (a static string).</returns>
    inline const wchar_t* MessageKindWord(MessageKind k) noexcept
    {
        switch (k)
        {
        case MessageKind::SessionCard:
            return L"card";
        case MessageKind::Question:
            return L"question";
        case MessageKind::Confirm:
            return L"confirm";
        case MessageKind::QueuedPrompt:
            return L"queued";
        case MessageKind::Legend:
            return L"legend";
        case MessageKind::Backlog:
            return L"backlog";
        case MessageKind::Step:
            return L"step";
        case MessageKind::ForkChoice:
            return L"fork";
        case MessageKind::Hold:
            return L"hold";
        case MessageKind::Other:
        default:
            return L"other";
        }
    }

    /// <summary>A message kind from its word (MessageKindWord's inverse; an unknown word = Other).</summary>
    /// <param name="w">The word.</param>
    /// <returns>The kind.</returns>
    inline MessageKind MessageKindFromWord(std::wstring_view w) noexcept
    {
        for (const MessageKind k : { MessageKind::SessionCard, MessageKind::Question, MessageKind::Confirm, MessageKind::QueuedPrompt,
                                     MessageKind::Legend, MessageKind::Backlog, MessageKind::Step, MessageKind::ForkChoice, MessageKind::Hold })
        {
            if (w == MessageKindWord(k))
            {
                return k;
            }
        }
        return MessageKind::Other;
    }

    namespace detail
    {
        /// <summary>A 64-bit value as 16 hex digits (a JSON number would lose the low bits above 2^53).</summary>
        /// <param name="v">The value.</param>
        /// <returns>The hex text.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        inline std::wstring HexU64(uint64_t v)
        {
            static constexpr wchar_t digits[] = L"0123456789abcdef";
            std::wstring s(16, L'0');
            for (int k = 15; k >= 0; --k)
            {
                s[static_cast<size_t>(k)] = digits[v & 0xF];
                v >>= 4;
            }
            return s;
        }

        /// <summary>HexU64's inverse; anything that is not hex reads as 0 (a card that is then edited once more).</summary>
        /// <param name="s">The hex text.</param>
        /// <returns>The value.</returns>
        inline uint64_t ParseHexU64(std::wstring_view s) noexcept
        {
            uint64_t v = 0;
            for (const wchar_t c : s)
            {
                uint64_t d = 0;
                if (c >= L'0' && c <= L'9')
                {
                    d = static_cast<uint64_t>(c - L'0');
                }
                else if (c >= L'a' && c <= L'f')
                {
                    d = static_cast<uint64_t>(c - L'a' + 10);
                }
                else if (c >= L'A' && c <= L'F')
                {
                    d = static_cast<uint64_t>(c - L'A' + 10);
                }
                else
                {
                    return 0;
                }
                v = (v << 4) | d;
            }
            return v;
        }

        /// <summary>Reactions as JSON: [{"e": emoji, "u": user, "t": ms}].</summary>
        /// <param name="rs">The reactions.</param>
        /// <returns>The array.</returns>
        /// <exception cref="std::bad_alloc">If the array cannot be allocated.</exception>
        inline json::Value ReactionsToJson(const std::vector<Reaction>& rs)
        {
            json::Value arr = json::Value::MkArr();
            for (const Reaction& r : rs)
            {
                json::Value o = json::Value::MkObj();
                o.Set(L"e", json::Value::MkStr(r.emoji));
                o.Set(L"u", json::Value::MkStr(r.userId));
                o.Set(L"t", json::Value::MkNum(static_cast<double>(r.atMs)));
                arr.Push(std::move(o));
            }
            return arr;
        }

        /// <summary>ReactionsToJson's inverse; a missing or malformed member gives no reactions.</summary>
        /// <param name="v">The array (may be null).</param>
        /// <returns>The reactions.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        inline std::vector<Reaction> ReactionsFromJson(const json::Value* v)
        {
            std::vector<Reaction> out;
            if (!v || v->type != json::Value::Type::Arr)
            {
                return out;
            }
            for (const json::Value& o : v->arr)
            {
                Reaction r;
                r.emoji = o.StrAt(L"e");
                r.userId = o.StrAt(L"u");
                r.atMs = o.I64At(L"t");
                if (!r.emoji.empty())
                {
                    out.push_back(std::move(r));
                }
            }
            return out;
        }
    }

    /// <summary>
    /// The state as its JSON document (§5, §15.11). The thread list is named `topics` and every element carries its
    /// `sessionId`: by these two the row store (Msg::StateDb, SplitStateDocument) cuts the document into one row per
    /// thread and one head row for the rest. ⚠ A member that changes often and belongs to one thread goes INTO that
    /// thread's element — in the head it would make every save write the head row.
    /// </summary>
    /// <param name="s">The state.</param>
    /// <returns>The document.</returns>
    /// <exception cref="std::bad_alloc">If the document cannot be allocated.</exception>
    inline json::Value ChannelStateToJson(const ChannelState& s)
    {
        json::Value root = json::Value::MkObj();
        root.Set(L"version", json::Value::MkNum(s.version));
        root.Set(L"teamId", json::Value::MkStr(s.teamId));
        root.Set(L"channelId", json::Value::MkStr(s.channelId));
        root.Set(L"legendId", json::Value::MkStr(s.legendId));
        root.Set(L"searchId", json::Value::MkStr(s.searchId));
        root.Set(L"deltaLink", json::Value::MkStr(s.deltaLink));
        json::Value threads = json::Value::MkArr();
        for (const auto& [sid, t] : s.threads)
        {
            json::Value o = json::Value::MkObj();
            o.Set(L"sessionId", json::Value::MkStr(sid));
            o.Set(L"rootId", json::Value::MkStr(t.rootId));
            o.Set(L"webUrl", json::Value::MkStr(t.webUrl));
            o.Set(L"cardHash", json::Value::MkStr(detail::HexU64(t.cardHash)));
            // §15.10: what the card Graph last took shows — its facts, its state line, the three place facts a restart
            // loses — and when a closed session's thread was finished.
            o.Set(L"cardFactsHash", json::Value::MkStr(detail::HexU64(t.cardFactsHash)));
            o.Set(L"stateLine", json::Value::MkStr(t.stateLine));
            o.Set(L"cardModel", json::Value::MkStr(t.cardModel));
            o.Set(L"cardEffort", json::Value::MkStr(t.cardEffort));
            o.Set(L"cardContextK", json::Value::MkNum(static_cast<double>(t.cardContextK)));
            o.Set(L"closedShownMs", json::Value::MkNum(static_cast<double>(t.closedShownMs)));
            // §15.11: when the session was found closed (the row's 30 days count from it), and what is known of a card
            // that was adopted from the channel.
            o.Set(L"closedAtMs", json::Value::MkNum(static_cast<double>(t.closedAtMs)));
            o.Set(L"adopted", json::Value::MkBool(t.adopted));
            o.Set(L"adoptedClosed", json::Value::MkBool(t.adoptedClosed));
            o.Set(L"mirrorFromEnd", json::Value::MkBool(t.mirrorFromEnd));
            o.Set(L"createdMs", json::Value::MkNum(static_cast<double>(t.createdMs)));
            o.Set(L"lastCardEditMs", json::Value::MkNum(static_cast<double>(t.lastCardEditMs)));
            o.Set(L"transcriptPath", json::Value::MkStr(t.transcriptPath));
            o.Set(L"transcriptOffset", json::Value::MkNum(static_cast<double>(t.transcriptOffset)));
            o.Set(L"historyDone", json::Value::MkBool(t.historyDone));
            // §15.8: the thread's memory — the replies a read has classified (id and time), and the floor under which
            // nothing is read. "t" is the time, as in the journal's entries.
            json::Value seen = json::Value::MkArr();
            for (const SeenReply& r : t.seen)
            {
                json::Value e = json::Value::MkObj();
                e.Set(L"id", json::Value::MkStr(r.id));
                e.Set(L"t", json::Value::MkNum(static_cast<double>(r.ms)));
                e.Set(L"k", json::Value::MkStr(InboundKindWord(r.kind)));
                seen.Push(std::move(e));
            }
            o.Set(L"seen", std::move(seen));
            o.Set(L"floorMs", json::Value::MkNum(static_cast<double>(t.floorMs)));
            o.Set(L"rootReactions", detail::ReactionsToJson(t.rootReactions));
            o.Set(L"firstPrompt", json::Value::MkStr(t.firstPrompt));
            // §15.2's fourth test: this thread's own posts that no read has met yet ("t" = when, as in `seen`).
            json::Value posted = json::Value::MkArr();
            for (const auto& [id, ms] : t.ownPosts)
            {
                json::Value e = json::Value::MkObj();
                e.Set(L"id", json::Value::MkStr(id));
                e.Set(L"t", json::Value::MkNum(static_cast<double>(ms)));
                posted.Push(std::move(e));
            }
            o.Set(L"ownPosts", std::move(posted));
            threads.Push(std::move(o));
        }
        // ⚠ "topics", each element with its "sessionId": the row store cuts the document along exactly this list
        // (Msg::SplitStateDocument). Another name would put every thread into the head row.
        root.Set(L"topics", std::move(threads));
        json::Value watched = json::Value::MkArr();
        for (const Watched& w : s.watched)
        {
            json::Value o = json::Value::MkObj();
            o.Set(L"messageId", json::Value::MkStr(w.messageId));
            o.Set(L"rootId", json::Value::MkStr(w.rootId));
            o.Set(L"kind", json::Value::MkStr(MessageKindWord(w.kind)));
            o.Set(L"sessionId", json::Value::MkStr(w.sessionId));
            o.Set(L"payload", json::Value::MkStr(w.payload));
            o.Set(L"expiresMs", json::Value::MkNum(static_cast<double>(w.expiresMs)));
            o.Set(L"reactions", detail::ReactionsToJson(w.reactions));
            watched.Push(std::move(o));
        }
        root.Set(L"watched", std::move(watched));
        json::Value reactions = json::Value::MkArr();
        for (const OwnReaction& r : s.ownReactions)
        {
            json::Value o = json::Value::MkObj();
            o.Set(L"m", json::Value::MkStr(r.messageId));
            o.Set(L"e", json::Value::MkStr(r.emoji));
            o.Set(L"t", json::Value::MkNum(static_cast<double>(r.atMs)));
            reactions.Push(std::move(o));
        }
        root.Set(L"ownReactions", std::move(reactions));
        root.Set(L"legendReactions", detail::ReactionsToJson(s.legendReactions));
        // §15.9: the owner's new posts handled once, as the journal's entries are written ("t" = when).
        json::Value done = json::Value::MkArr();
        for (const auto& [id, ms] : s.doneRoots)
        {
            json::Value o = json::Value::MkObj();
            o.Set(L"id", json::Value::MkStr(id));
            o.Set(L"t", json::Value::MkNum(static_cast<double>(ms)));
            done.Push(std::move(o));
        }
        root.Set(L"doneRoots", std::move(done));
        // §15.3 / §15.10: the legend's own time, and what the owner was told about a lost reader or editor.
        root.Set(L"legendCreatedMs", json::Value::MkNum(static_cast<double>(s.legendCreatedMs)));
        root.Set(L"couldRead", json::Value::MkBool(s.couldRead));
        root.Set(L"couldEdit", json::Value::MkBool(s.couldEdit));
        root.Set(L"toldReadLost", json::Value::MkBool(s.toldReadLost));
        root.Set(L"toldEditLost", json::Value::MkBool(s.toldEditLost));
        root.Set(L"toldReadLostAtPc", json::Value::MkBool(s.toldReadLostAtPc));
        // §15.11: the read of the whole channel for this install's cards is under way.
        root.Set(L"adopting", json::Value::MkBool(s.adopting));
        // §15.12: a new session's defaults (an empty object while no step has one), and how far the legend's own replies
        // were handled.
        root.Set(L"newSessionDefaults", NewSessionDefaultsToJson(s.newSessionDefaults));
        root.Set(L"legendReadToMs", json::Value::MkNum(static_cast<double>(s.legendReadToMs)));
        return root;
    }

    /// <summary>
    /// The state from its document (§5). A document of a NEWER format (a greater version) is refused, so an older build
    /// never writes over what it does not understand (Rule #16); a missing member reads as empty. The thread list is read
    /// from `topics` (§15.11), or from `threads`, the list's name before the row store.
    /// </summary>
    /// <param name="v">The document.</param>
    /// <returns>The state, or nothing for a document that is not an object or is of a newer format.</returns>
    /// <exception cref="std::bad_alloc">If the state cannot be allocated.</exception>
    inline std::optional<ChannelState> ChannelStateFromJson(const json::Value& v)
    {
        if (v.type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        ChannelState s;
        s.version = static_cast<int>(v.I64At(L"version", kChannelStateVersion));
        if (s.version > kChannelStateVersion)
        {
            return std::nullopt;
        }
        s.version = kChannelStateVersion;
        s.teamId = v.StrAt(L"teamId");
        s.channelId = v.StrAt(L"channelId");
        s.legendId = v.StrAt(L"legendId");
        s.searchId = v.StrAt(L"searchId");
        s.deltaLink = v.StrAt(L"deltaLink");
        // §15.11: the list is "topics" (the name the row store cuts the document by). "threads" was its name before the
        // row store; a document that still has it is read the same way, and the next save writes "topics".
        const json::Value* threads = v.Find(L"topics");
        if (!threads || threads->type != json::Value::Type::Arr)
        {
            threads = v.Find(L"threads");
        }
        if (threads && threads->type == json::Value::Type::Arr)
        {
            for (const json::Value& o : threads->arr)
            {
                Thread t;
                t.sessionId = o.StrAt(L"sessionId");
                t.rootId = o.StrAt(L"rootId");
                if (t.sessionId.empty() || t.rootId.empty())
                {
                    continue;
                }
                t.webUrl = o.StrAt(L"webUrl");
                t.cardHash = detail::ParseHexU64(o.StrAt(L"cardHash"));
                // A row written before these members reads them as "not known" and "not finished": its card's next
                // difference is edited once, and a closed session's thread is finished again (one look, no post).
                t.cardFactsHash = detail::ParseHexU64(o.StrAt(L"cardFactsHash"));
                t.stateLine = o.StrAt(L"stateLine");
                t.cardModel = o.StrAt(L"cardModel");
                t.cardEffort = o.StrAt(L"cardEffort");
                t.cardContextK = o.I64At(L"cardContextK");
                t.closedShownMs = o.I64At(L"closedShownMs");
                // A row that was finished before `closedAtMs` existed: its session was closed by then at the latest, so
                // its 30 days count from there (a row with no close time at all would never leave the store).
                t.closedAtMs = o.I64At(L"closedAtMs");
                if (t.closedAtMs == 0 && t.closedShownMs > 0)
                {
                    t.closedAtMs = t.closedShownMs;
                }
                t.adopted = o.BoolAt(L"adopted");
                t.adoptedClosed = o.BoolAt(L"adoptedClosed");
                t.mirrorFromEnd = o.BoolAt(L"mirrorFromEnd");
                t.createdMs = o.I64At(L"createdMs");
                t.lastCardEditMs = o.I64At(L"lastCardEditMs");
                t.transcriptPath = o.StrAt(L"transcriptPath");
                t.transcriptOffset = o.I64At(L"transcriptOffset");
                t.historyDone = o.BoolAt(L"historyDone");
                if (const json::Value* seen = o.Find(L"seen"); seen && seen->type == json::Value::Type::Arr)
                {
                    for (const json::Value& e : seen->arr)
                    {
                        SeenReply r;
                        r.id = e.StrAt(L"id");
                        r.ms = e.I64At(L"t");
                        r.kind = InboundKindFromWord(e.StrAt(L"k"));
                        if (!r.id.empty())
                        {
                            t.seen.push_back(std::move(r));
                        }
                    }
                }
                // A row written before the thread's memory existed carried one time mark, the newest reply read: nothing at
                // or under it is read again, which is what a floor one millisecond above it says.
                const int64_t legacyMark = o.I64At(L"lastReplyMs");
                t.floorMs = o.Find(L"floorMs") ? o.I64At(L"floorMs") : (legacyMark > 0 ? legacyMark + 1 : 0);
                t.rootReactions = detail::ReactionsFromJson(o.Find(L"rootReactions"));
                t.firstPrompt = o.StrAt(L"firstPrompt");
                if (const json::Value* posted = o.Find(L"ownPosts"); posted && posted->type == json::Value::Type::Arr)
                {
                    for (const json::Value& e : posted->arr)
                    {
                        const std::wstring postId = e.StrAt(L"id");
                        if (!postId.empty())
                        {
                            t.ownPosts[postId] = e.I64At(L"t");
                        }
                    }
                }
                // The key is copied first: the map's slot must be found before `t` is moved into it.
                const std::wstring key = t.sessionId;
                s.threads[key] = std::move(t);
            }
        }
        if (const json::Value* watched = v.Find(L"watched"); watched && watched->type == json::Value::Type::Arr)
        {
            for (const json::Value& o : watched->arr)
            {
                Watched w;
                w.messageId = o.StrAt(L"messageId");
                if (w.messageId.empty())
                {
                    continue;
                }
                w.rootId = o.StrAt(L"rootId");
                w.kind = MessageKindFromWord(o.StrAt(L"kind"));
                w.sessionId = o.StrAt(L"sessionId");
                w.payload = o.StrAt(L"payload");
                w.expiresMs = o.I64At(L"expiresMs");
                w.reactions = detail::ReactionsFromJson(o.Find(L"reactions"));
                s.watched.push_back(std::move(w));
            }
        }
        // v1's journal of every post id (the head's "ownPosts") is gone (§15.11: a thread's own posts are in its row,
        // Thread::ownPosts). The member is LOOKED AT here and not read: the save's residue rule (PERSISTENCE.md §17,
        // StateCompat::LookedKeys) then knows it as a member this build understands and drops, and does not carry it on as
        // "a newer build's" in a head row that every poll writes.
        (void)v.Find(L"ownPosts");
        if (const json::Value* reactions = v.Find(L"ownReactions"); reactions && reactions->type == json::Value::Type::Arr)
        {
            for (const json::Value& o : reactions->arr)
            {
                OwnReaction r;
                r.messageId = o.StrAt(L"m");
                r.emoji = o.StrAt(L"e");
                r.atMs = o.I64At(L"t");
                if (!r.messageId.empty() && !r.emoji.empty())
                {
                    s.ownReactions.push_back(std::move(r));
                }
            }
        }
        s.legendReactions = detail::ReactionsFromJson(v.Find(L"legendReactions"));
        if (const json::Value* done = v.Find(L"doneRoots"); done && done->type == json::Value::Type::Arr)
        {
            for (const json::Value& o : done->arr)
            {
                const std::wstring id = o.StrAt(L"id");
                if (!id.empty())
                {
                    s.doneRoots[id] = o.I64At(L"t");
                }
            }
        }
        s.legendCreatedMs = v.I64At(L"legendCreatedMs");
        s.couldRead = v.BoolAt(L"couldRead");
        s.couldEdit = v.BoolAt(L"couldEdit");
        s.toldReadLost = v.BoolAt(L"toldReadLost");
        s.toldEditLost = v.BoolAt(L"toldEditLost");
        s.toldReadLostAtPc = v.BoolAt(L"toldReadLostAtPc"); // a document written before this member has none: not told yet
        s.adopting = v.BoolAt(L"adopting");
        // A document written before these members has none: no default runs, and the legend's replies are handled from
        // this run's start on (TeamsService::_legendCommands never acts on a reply older than the run).
        s.newSessionDefaults = NewSessionDefaultsFromJson(v.Find(L"newSessionDefaults"));
        s.legendReadToMs = v.I64At(L"legendReadToMs");
        return s;
    }

    /// <summary>
    /// Drops what the state's HEAD no longer needs (§5): own reactions older than kJournalKeepMs, watched messages past
    /// their expiry, handled new posts older than kDoneRootKeepMs, and a new session's defaults that ended (§15.12). No
    /// thread row is dropped here: a closed session's row leaves through DropExpiredClosedThreads (§15.11), and an open
    /// session's thread lives as long as the session.
    /// </summary>
    /// <param name="s">The state.</param>
    /// <param name="nowMs">The clock (Unix ms).</param>
    /// <returns>True when anything was dropped (the state is then saved).</returns>
    inline bool PruneChannelState(ChannelState& s, int64_t nowMs)
    {
        bool changed = PruneNewSessionDefaults(s.newSessionDefaults, nowMs);
        for (auto it = s.doneRoots.begin(); it != s.doneRoots.end();)
        {
            if (nowMs - it->second > kDoneRootKeepMs)
            {
                it = s.doneRoots.erase(it);
                changed = true;
            }
            else
            {
                ++it;
            }
        }
        const size_t reactionsBefore = s.ownReactions.size();
        s.ownReactions.erase(std::remove_if(s.ownReactions.begin(), s.ownReactions.end(),
                                            [&](const OwnReaction& r) { return nowMs - r.atMs > kJournalKeepMs; }),
                             s.ownReactions.end());
        const size_t watchedBefore = s.watched.size();
        s.watched.erase(std::remove_if(s.watched.begin(), s.watched.end(),
                                       [&](const Watched& w) { return w.expiresMs > 0 && w.expiresMs < nowMs; }),
                        s.watched.end());
        return changed || reactionsBefore != s.ownReactions.size() || watchedBefore != s.watched.size();
    }

    /// <summary>
    /// Takes the rows of sessions that were closed longer than kClosedThreadKeepMs ago out of the state (TEAMS_CHANNEL.md
    /// §15.11), with the watches that name those sessions (nothing reads their threads any more). The threads stay in
    /// Teams; a session resumed later gets a new thread. An OPEN session's row never leaves this way: it has no close
    /// time (Thread::closedAtMs is cleared when the session is seen open), and a row that was never found closed has none.
    /// </summary>
    /// <param name="s">The state (changed in place).</param>
    /// <param name="nowMs">The clock (Unix ms, the PC's: the close times are the PC's too).</param>
    /// <returns>The sessions whose rows left ("" never; empty = none left).</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated (the state may then have lost some of the rows already).</exception>
    inline std::vector<std::wstring> DropExpiredClosedThreads(ChannelState& s, int64_t nowMs)
    {
        std::vector<std::wstring> dropped;
        for (auto it = s.threads.begin(); it != s.threads.end();)
        {
            if (it->second.closedAtMs > 0 && nowMs - it->second.closedAtMs > kClosedThreadKeepMs)
            {
                dropped.push_back(it->first);
                it = s.threads.erase(it);
            }
            else
            {
                ++it;
            }
        }
        if (!dropped.empty())
        {
            s.watched.erase(std::remove_if(s.watched.begin(), s.watched.end(),
                                           [&dropped](const Watched& w) {
                                               return !w.sessionId.empty() && std::find(dropped.begin(), dropped.end(), w.sessionId) != dropped.end();
                                           }),
                            s.watched.end());
        }
        return dropped;
    }

    // ===== 12. Graph addresses and the sign-in forms ========================================================================

    /// <summary>The one host a Graph call goes to (§4): the owner's bearer token is never sent to any other host.</summary>
    inline constexpr std::wstring_view kGraphHost = L"graph.microsoft.com";
    /// <summary>The Microsoft identity platform's host: the device-code sign-in and the token refresh (§4.1).</summary>
    inline constexpr std::wstring_view kLoginHost = L"login.microsoftonline.com";

    namespace detail
    {
        /// <summary>An ASCII letter in lower case; any other character as it is.</summary>
        /// <param name="c">The character.</param>
        /// <returns>The character, an ASCII capital lowered.</returns>
        inline wchar_t AsciiLower(wchar_t c) noexcept
        {
            return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
        }

        /// <summary>Do two texts match with ASCII letters compared without case (a URL's scheme and host)?</summary>
        /// <param name="a">One text.</param>
        /// <param name="b">The other.</param>
        /// <returns>True when they match.</returns>
        inline bool EqualsAsciiNoCase(std::wstring_view a, std::wstring_view b) noexcept
        {
            if (a.size() != b.size())
            {
                return false;
            }
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (AsciiLower(a[i]) != AsciiLower(b[i]))
                {
                    return false;
                }
            }
            return true;
        }

        /// <summary>Does a text start with a prefix, ASCII letters compared without case?</summary>
        /// <param name="text">The text.</param>
        /// <param name="prefix">The prefix.</param>
        /// <returns>True when it does.</returns>
        inline bool StartsWithAsciiNoCase(std::wstring_view text, std::wstring_view prefix) noexcept
        {
            return text.size() >= prefix.size() && EqualsAsciiNoCase(text.substr(0, prefix.size()), prefix);
        }

        /// <summary>
        /// A member that Microsoft sends as a number in one answer and as a string of digits in another (`expires_in` and
        /// `interval` of the sign-in, `expires_on` of the Azure CLI).
        /// </summary>
        /// <param name="o">The object.</param>
        /// <param name="key">The member.</param>
        /// <param name="def">The value for a missing member, or one that is neither a number nor up to 18 digits.</param>
        /// <returns>The value.</returns>
        /// <exception cref="std::bad_alloc">Only from Json.h's lookup observer, which runs during a state document's round trip
        /// (PERSISTENCE.md §17) and never around the sign-in.</exception>
        inline int64_t NumberOrDigits(const json::Value& o, std::wstring_view key, int64_t def)
        {
            const json::Value* v = o.type == json::Value::Type::Obj ? o.Find(key) : nullptr;
            if (!v)
            {
                return def;
            }
            if (v->type == json::Value::Type::Num)
            {
                return static_cast<int64_t>(v->num);
            }
            if (v->type != json::Value::Type::Str || v->str.empty() || v->str.size() > 18)
            {
                return def;
            }
            int64_t n = 0;
            for (const wchar_t c : v->str)
            {
                if (c < L'0' || c > L'9')
                {
                    return def;
                }
                n = n * 10 + (c - L'0');
            }
            return n;
        }

        /// <summary>
        /// The first line of a text, trimmed and cut: the sign-in's `error_description` runs over several lines of trace and
        /// correlation ids, and only its first line says what went wrong.
        /// </summary>
        /// <param name="text">The text.</param>
        /// <param name="maxChars">The most characters kept; a longer line ends in "…".</param>
        /// <returns>The line.</returns>
        /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
        inline std::wstring FirstLine(std::wstring_view text, size_t maxChars)
        {
            std::wstring line = Trim(text.substr(0, text.find_first_of(L"\r\n")));
            if (line.size() > maxChars)
            {
                line.resize(maxChars);
                // Never end on half a surrogate pair: the status line would show a broken character.
                if (!line.empty() && line.back() >= 0xD800 && line.back() <= 0xDBFF)
                {
                    line.pop_back();
                }
                line += L"…";
            }
            return line;
        }

        /// <summary>Appends one byte as an RFC 3986 percent escape ("%2F").</summary>
        /// <typeparam name="Text">std::string or std::wstring.</typeparam>
        /// <param name="out">The text to append to.</param>
        /// <param name="c">The byte.</param>
        /// <exception cref="std::bad_alloc">If the text cannot grow.</exception>
        template<typename Text>
        void AppendPercentByte(Text& out, unsigned char c)
        {
            static constexpr char kHex[] = "0123456789ABCDEF";
            out.push_back(static_cast<typename Text::value_type>('%'));
            out.push_back(static_cast<typename Text::value_type>(kHex[c >> 4]));
            out.push_back(static_cast<typename Text::value_type>(kHex[c & 0xF]));
        }

        /// <summary>Is a byte an RFC 3986 unreserved character (A–Z a–z 0–9 - . _ ~)?</summary>
        /// <param name="c">The byte.</param>
        /// <returns>True when it is.</returns>
        inline bool IsUnreservedByte(unsigned char c) noexcept
        {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~';
        }
    }

    /// <summary>
    /// The path (with its query) of a Graph call, from what the caller holds: a path the service builds ("/v1.0/teams/…") or a
    /// link Graph handed back (a delta link "https://graph.microsoft.com/v1.0/…?$deltatoken=…", an @odata.nextLink). A link to
    /// ANY other host is refused, so the owner's bearer token only ever travels to Graph: a next link read from the network
    /// cannot send it elsewhere. User info ("x@host"), a port, another scheme, a dot segment, a backslash, a fragment, a space
    /// or a control character is refused too: WinHTTP or a proxy might read them differently than this check does.
    /// </summary>
    /// <param name="pathOrUrl">A path under "/v1.0/" or "/beta/", or an https URL on graph.microsoft.com.</param>
    /// <returns>The path to request, or nothing when the address is not a plain Graph address.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    inline std::optional<std::wstring> GraphRequestPath(std::wstring_view pathOrUrl)
    {
        std::wstring_view rest = pathOrUrl;
        constexpr std::wstring_view kScheme = L"https://";
        if (detail::StartsWithAsciiNoCase(rest, kScheme))
        {
            rest.remove_prefix(kScheme.size());
            const size_t slash = rest.find(L'/');
            // The whole authority must be the host: "graph.microsoft.com:443", "x@graph.microsoft.com" and
            // "graph.microsoft.com.example.com" all differ from it.
            if (slash == std::wstring_view::npos || !detail::EqualsAsciiNoCase(rest.substr(0, slash), kGraphHost))
            {
                return std::nullopt;
            }
            rest.remove_prefix(slash);
        }
        // A path of the API's two versions only: this also refuses "//host/…" (a scheme-relative link) and "http://…".
        if (rest.substr(0, 6) != L"/v1.0/" && rest.substr(0, 6) != L"/beta/")
        {
            return std::nullopt;
        }
        for (const wchar_t c : rest)
        {
            if (c <= L' ' || c == 0x7F || c == L'\\' || c == L'#')
            {
                return std::nullopt;
            }
        }
        if (rest.find(L"/../") != std::wstring_view::npos || rest.find(L"/./") != std::wstring_view::npos ||
            (rest.size() >= 3 && rest.substr(rest.size() - 3) == L"/.."))
        {
            return std::nullopt;
        }
        return std::wstring{ rest };
    }

    /// <summary>
    /// A text as one application/x-www-form-urlencoded value (the sign-in forms, §4.1): its UTF-8 bytes, every byte that is not
    /// an unreserved character written as %XX. A space becomes %20, which the identity platform reads like "+".
    /// </summary>
    /// <param name="value">The value.</param>
    /// <returns>The encoded value.</returns>
    /// <exception cref="std::bad_alloc">If the value cannot be allocated.</exception>
    inline std::string FormUrlEncode(std::wstring_view value)
    {
        const std::string bytes = Utf8FromUtf16(value);
        std::string out;
        out.reserve(bytes.size() * 3);
        for (const char ch : bytes)
        {
            const auto c = static_cast<unsigned char>(ch);
            if (detail::IsUnreservedByte(c))
            {
                out.push_back(static_cast<char>(c));
            }
            else
            {
                detail::AppendPercentByte(out, c);
            }
        }
        return out;
    }

    /// <summary>
    /// One id as a URL path segment: RFC 3986's pchar characters stay (the unreserved ones, ':' and '@' — a channel id is
    /// "19:…@thread.tacv2"), every other byte of its UTF-8 becomes %XX, so no id can add a segment or a query.
    /// </summary>
    /// <param name="id">The id.</param>
    /// <returns>The segment.</returns>
    /// <exception cref="std::bad_alloc">If the segment cannot be allocated.</exception>
    inline std::wstring PathSegment(std::wstring_view id)
    {
        std::wstring out;
        out.reserve(id.size());
        for (const char ch : Utf8FromUtf16(id))
        {
            const auto c = static_cast<unsigned char>(ch);
            if (detail::IsUnreservedByte(c) || c == ':' || c == '@')
            {
                out.push_back(static_cast<wchar_t>(c));
            }
            else
            {
                detail::AppendPercentByte(out, c);
            }
        }
        return out;
    }

    /// <summary>The channel's messages: "/v1.0/teams/{team}/channels/{channel}/messages" (posts go here, and its /delta is the poll).</summary>
    /// <param name="teamId">The team (teamsTeamId).</param>
    /// <param name="channelId">The channel (teamsChannelId).</param>
    /// <returns>The path.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    inline std::wstring ChannelMessagesPath(std::wstring_view teamId, std::wstring_view channelId)
    {
        return L"/v1.0/teams/" + PathSegment(teamId) + L"/channels/" + PathSegment(channelId) + L"/messages";
    }

    /// <summary>One message of the channel: a root ("…/messages/{root}") or a reply ("…/messages/{root}/replies/{reply}").</summary>
    /// <param name="teamId">The team.</param>
    /// <param name="channelId">The channel.</param>
    /// <param name="rootId">The root.</param>
    /// <param name="replyId">The reply ("" = the root itself).</param>
    /// <returns>The path (an edit PATCHes it; "/setReaction" after it reacts).</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    inline std::wstring MessagePath(std::wstring_view teamId, std::wstring_view channelId, std::wstring_view rootId, std::wstring_view replyId = L"")
    {
        std::wstring path = ChannelMessagesPath(teamId, channelId) + L"/" + PathSegment(rootId);
        if (!replyId.empty())
        {
            path += L"/replies/" + PathSegment(replyId);
        }
        return path;
    }

    /// <summary>A root's replies: "…/messages/{root}/replies" (a reply is posted here; its GET lists them newest first).</summary>
    /// <param name="teamId">The team.</param>
    /// <param name="channelId">The channel.</param>
    /// <param name="rootId">The root.</param>
    /// <returns>The path.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    inline std::wstring RepliesPath(std::wstring_view teamId, std::wstring_view channelId, std::wstring_view rootId)
    {
        return MessagePath(teamId, channelId, rootId) + L"/replies";
    }

    /// <summary>
    /// Is a tenant safe in the sign-in's path ("/{tenant}/oauth2/v2.0/…")? A tenant id, "organizations", "common" or a domain:
    /// letters, digits, '.' and '-', not starting with '.' or '-', at most 100 characters. Anything else (a slash, a '?', a
    /// space) is refused, so the setting can never reshape the request.
    /// </summary>
    /// <param name="tenant">The tenant (teamsTenantId).</param>
    /// <returns>True when it is safe.</returns>
    inline bool IsTenantWord(std::wstring_view tenant) noexcept
    {
        if (tenant.empty() || tenant.size() > 100 || tenant.front() == L'.' || tenant.front() == L'-')
        {
            return false;
        }
        for (const wchar_t c : tenant)
        {
            const bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'-';
            if (!ok)
            {
                return false;
            }
        }
        return true;
    }

    /// <summary>Is a client id an application id's form (hex digits and '-', 8 to 64 characters)? Anything else is a typo.</summary>
    /// <param name="clientId">The client id (teamsClientId).</param>
    /// <returns>True when it has the form.</returns>
    inline bool IsClientIdWord(std::wstring_view clientId) noexcept
    {
        if (clientId.size() < 8 || clientId.size() > 64)
        {
            return false;
        }
        for (const wchar_t c : clientId)
        {
            const bool ok = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F') || c == L'-';
            if (!ok)
            {
                return false;
            }
        }
        return true;
    }

    /// <summary>A Graph or sign-in refusal, as its answer's body names it.</summary>
    struct GraphError
    {
        /// <summary>Graph's `error.code` ("Forbidden"), or the sign-in's `error` ("authorization_pending"); "" = none.</summary>
        std::wstring code;
        /// <summary>Graph's `error.message`, or the first line of the sign-in's `error_description`.</summary>
        std::wstring message;
    };

    /// <summary>
    /// Reads the refusal in an answer's body: Graph's form `{"error": {"code", "message"}}` or the identity platform's
    /// `{"error": "…", "error_description": "…"}`.
    /// </summary>
    /// <param name="body">The parsed body (any value).</param>
    /// <returns>The refusal; empty for a body that carries none.</returns>
    /// <exception cref="std::bad_alloc">If the texts cannot be allocated.</exception>
    inline GraphError ReadGraphError(const json::Value& body)
    {
        GraphError e;
        const json::Value* err = body.type == json::Value::Type::Obj ? body.Find(L"error") : nullptr;
        if (!err)
        {
            return e;
        }
        if (err->type == json::Value::Type::Obj)
        {
            e.code = err->StrAt(L"code");
            e.message = detail::FirstLine(err->StrAt(L"message"), 300);
        }
        else if (err->type == json::Value::Type::Str)
        {
            e.code = err->str;
            e.message = detail::FirstLine(body.StrAt(L"error_description"), 300);
        }
        return e;
    }

    // ===== 13. The sign-in's answers ========================================================================================

    /// <summary>The scope every token of the app is asked for: everything the tenant let the app have, and a refresh token.</summary>
    inline constexpr std::wstring_view kAppScope = L"https://graph.microsoft.com/.default offline_access";

    /// <summary>The device-code answer (POST /{tenant}/oauth2/v2.0/devicecode, §4.1).</summary>
    struct DeviceCodeAnswer
    {
        /// <summary>⚠ A secret: it redeems the tokens once the owner signed in. Never logged or shown.</summary>
        std::wstring deviceCode;
        /// <summary>What the owner types at the address ("ABCD1234").</summary>
        std::wstring userCode;
        /// <summary>The address ("https://microsoft.com/devicelogin").</summary>
        std::wstring verificationUri;
        /// <summary>How long the code is good for (seconds; 900 when the answer names none).</summary>
        int64_t expiresInSec{ 900 };
        /// <summary>How often the token endpoint may be asked (seconds, 1–60; 5 when the answer names none).</summary>
        int64_t intervalSec{ 5 };
    };

    /// <summary>Reads the device-code answer.</summary>
    /// <param name="body">The parsed body.</param>
    /// <returns>The answer, or nothing when a code, the user code or the address is missing.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::optional<DeviceCodeAnswer> ParseDeviceCodeAnswer(const json::Value& body)
    {
        if (body.type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        DeviceCodeAnswer a;
        a.deviceCode = body.StrAt(L"device_code");
        a.userCode = body.StrAt(L"user_code");
        a.verificationUri = body.StrAt(L"verification_uri");
        if (a.verificationUri.empty())
        {
            a.verificationUri = body.StrAt(L"verification_url"); // the older endpoint's spelling
        }
        if (a.deviceCode.empty() || a.userCode.empty() || a.verificationUri.empty())
        {
            return std::nullopt;
        }
        a.expiresInSec = detail::NumberOrDigits(body, L"expires_in", 900);
        if (a.expiresInSec <= 0)
        {
            a.expiresInSec = 900;
        }
        a.intervalSec = detail::NumberOrDigits(body, L"interval", 5);
        a.intervalSec = a.intervalSec < 1 ? 5 : (a.intervalSec > 60 ? 60 : a.intervalSec);
        return a;
    }

    /// <summary>The token endpoint's answer (a device-code redemption or a refresh, §4.1).</summary>
    struct TokenAnswer
    {
        /// <summary>⚠ A secret: the access token ("" = refused).</summary>
        std::wstring accessToken;
        /// <summary>⚠ A secret: the new refresh token ("" = none sent; the stored one stays good).</summary>
        std::wstring refreshToken;
        /// <summary>The access token's lifetime (seconds; 0 = not named).</summary>
        int64_t expiresInSec{ 0 };
        /// <summary>The refusal, when there is no access token.</summary>
        GraphError error;
    };

    /// <summary>Reads the token endpoint's answer.</summary>
    /// <param name="body">The parsed body.</param>
    /// <returns>The answer (no access token and an error for a refusal or a body that is no answer).</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline TokenAnswer ParseTokenAnswer(const json::Value& body)
    {
        TokenAnswer a;
        if (body.type != json::Value::Type::Obj)
        {
            a.error.code = L"no_answer";
            return a;
        }
        a.accessToken = body.StrAt(L"access_token");
        a.refreshToken = body.StrAt(L"refresh_token");
        a.expiresInSec = detail::NumberOrDigits(body, L"expires_in", 0);
        if (a.accessToken.empty())
        {
            a.error = ReadGraphError(body);
            if (a.error.code.empty())
            {
                a.error.code = L"no_token";
            }
        }
        return a;
    }

    /// <summary>Where a device-code sign-in stands after one ask of the token endpoint (RFC 8628 §3.5).</summary>
    enum class SignInPoll
    {
        /// <summary>The owner has not finished yet: ask again after the interval.</summary>
        Pending,
        /// <summary>Asked too often: add 5 s to the interval, then ask again.</summary>
        SlowDown,
        /// <summary>Signed in: the answer carries the tokens.</summary>
        Done,
        /// <summary>The owner declined.</summary>
        Declined,
        /// <summary>The code expired: a new sign-in is needed.</summary>
        Expired,
        /// <summary>Any other refusal (a wrong client id, a tenant that does not allow the app, …).</summary>
        Failed
    };

    /// <summary>Classifies a token answer during a device-code sign-in.</summary>
    /// <param name="a">The answer.</param>
    /// <returns>Where the sign-in stands.</returns>
    inline SignInPoll ClassifySignInPoll(const TokenAnswer& a) noexcept
    {
        if (!a.accessToken.empty())
        {
            return SignInPoll::Done;
        }
        const std::wstring& c = a.error.code;
        if (c == L"authorization_pending")
        {
            return SignInPoll::Pending;
        }
        if (c == L"slow_down")
        {
            return SignInPoll::SlowDown;
        }
        if (c == L"authorization_declined" || c == L"access_denied")
        {
            return SignInPoll::Declined;
        }
        if (c == L"expired_token" || c == L"code_expired")
        {
            return SignInPoll::Expired;
        }
        return SignInPoll::Failed;
    }

    /// <summary>The Azure CLI's answer to `az account get-access-token --output json` (§4.1).</summary>
    struct AzCliTokenAnswer
    {
        /// <summary>⚠ A secret: the access token.</summary>
        std::wstring accessToken;
        /// <summary>When it expires (Unix ms, from `expires_on`; 0 = not named: the caller reads the token's own `exp`).</summary>
        int64_t expiresMs{ 0 };
    };

    /// <summary>
    /// Reads the Azure CLI's output: one JSON object with `accessToken` and `expires_on` (Unix seconds, a number or a string of
    /// digits, by the CLI's version). Text before the first '{' (a warning an older CLI printed to its output) is skipped.
    /// </summary>
    /// <param name="out">The command's standard output.</param>
    /// <returns>The answer, or nothing when the output holds no token.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::optional<AzCliTokenAnswer> ParseAzCliTokenAnswer(std::wstring_view out)
    {
        const size_t brace = out.find(L'{');
        if (brace == std::wstring_view::npos)
        {
            return std::nullopt;
        }
        const auto v = json::Parse(out.substr(brace));
        if (!v || v->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        AzCliTokenAnswer a;
        a.accessToken = v->StrAt(L"accessToken");
        if (a.accessToken.empty())
        {
            return std::nullopt;
        }
        const int64_t seconds = detail::NumberOrDigits(*v, L"expires_on", 0);
        a.expiresMs = seconds > 0 ? seconds * 1000 : 0;
        return a;
    }

    // ===== 14. The refresh token's parts in Credential Manager ==============================================================

    /// <summary>The most bytes one Windows credential holds (wincred.h CRED_MAX_CREDENTIAL_BLOB_SIZE, 5 × 512).</summary>
    inline constexpr size_t kCredentialPartBytes = 5 * 512;
    /// <summary>The most parts a stored secret may take (20 KB; a refresh token is 1–3 KB, so more is not a token).</summary>
    inline constexpr size_t kCredentialMaxParts = 8;

    /// <summary>
    /// A secret cut into Credential Manager's parts (§4.1): a Microsoft refresh token, even as UTF-8, can be longer than one
    /// credential holds, so it is stored over several. Every part but the last is full.
    /// </summary>
    /// <param name="secret">The secret's bytes.</param>
    /// <returns>The parts in order; empty for an empty secret, or for one that needs more than kCredentialMaxParts (refused).</returns>
    /// <exception cref="std::bad_alloc">If the parts cannot be allocated.</exception>
    inline std::vector<std::string> SplitSecretParts(std::string_view secret)
    {
        std::vector<std::string> parts;
        if (secret.empty() || secret.size() > kCredentialPartBytes * kCredentialMaxParts)
        {
            return parts;
        }
        for (size_t at = 0; at < secret.size(); at += kCredentialPartBytes)
        {
            parts.emplace_back(secret.substr(at, kCredentialPartBytes));
        }
        return parts;
    }

    /// <summary>A part's credential target: the first is the base itself, the others "base#2", "base#3", ….</summary>
    /// <param name="base">The first part's target ("Agentmaster:messaging:teams:&lt;profile leaf&gt;").</param>
    /// <param name="index">The part's index (0 = the first).</param>
    /// <returns>The target.</returns>
    /// <exception cref="std::bad_alloc">If the target cannot be allocated.</exception>
    inline std::wstring CredentialPartTarget(std::wstring_view base, size_t index)
    {
        std::wstring target{ base };
        if (index > 0)
        {
            target += L"#" + std::to_wstring(index + 1);
        }
        return target;
    }

    /// <summary>
    /// The first part's user name: "teams:&lt;parts&gt;:&lt;client id&gt;" — how many parts to read, and the app the token
    /// belongs to (a refresh token works only for the client that got it, so a changed client id asks for a new sign-in).
    /// </summary>
    /// <param name="parts">The number of parts.</param>
    /// <param name="clientId">The app's client id.</param>
    /// <returns>The user name.</returns>
    /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
    inline std::wstring CredentialUserWord(size_t parts, std::wstring_view clientId)
    {
        return L"teams:" + std::to_wstring(parts) + L":" + std::wstring{ clientId };
    }

    /// <summary>CredentialUserWord's inverse.</summary>
    /// <param name="user">The first part's user name.</param>
    /// <returns>The number of parts (1..kCredentialMaxParts) and the client id, or nothing for any other name.</returns>
    /// <exception cref="std::bad_alloc">If the client id cannot be allocated.</exception>
    inline std::optional<std::pair<size_t, std::wstring>> ParseCredentialUserWord(std::wstring_view user)
    {
        constexpr std::wstring_view kPrefix = L"teams:";
        if (user.substr(0, kPrefix.size()) != kPrefix)
        {
            return std::nullopt;
        }
        user.remove_prefix(kPrefix.size());
        const size_t colon = user.find(L':');
        if (colon == std::wstring_view::npos || colon == 0 || colon > 2 || colon + 1 >= user.size())
        {
            return std::nullopt;
        }
        size_t parts = 0;
        for (const wchar_t c : user.substr(0, colon))
        {
            if (c < L'0' || c > L'9')
            {
                return std::nullopt;
            }
            parts = parts * 10 + static_cast<size_t>(c - L'0');
        }
        if (parts < 1 || parts > kCredentialMaxParts)
        {
            return std::nullopt;
        }
        return std::make_pair(parts, std::wstring{ user.substr(colon + 1) });
    }

    // ===== 15. Pacing, the state file's name, the status line ===============================================================

    /// <summary>The send gap (§6.5): one call every 1.2 s for the whole channel (Graph allows one a second, ~83 % sustained).</summary>
    inline constexpr int64_t kSendGapMs = 1200;
    /// <summary>How long a 403 keeps a (token source, kind of call) pair out of the router (§4.2).</summary>
    inline constexpr int64_t kRefusedForMs = 30LL * 60 * 1000;
    /// <summary>A token is renewed this long before it expires, so no call goes out with one that dies on the way.</summary>
    inline constexpr int64_t kTokenEarlyRefreshMs = 5LL * 60 * 1000;
    /// <summary>The legend's fleet board is edited at most this often (§5).</summary>
    inline constexpr int64_t kLegendEditGapMs = 60'000;
    /// <summary>The legend post's subject (§5): the line the owner pins.</summary>
    inline constexpr std::wstring_view kLegendSubject = L"\U0001F4CC Agentmaster · legend and fleet";

    /// <summary>The wait before a retry (§6.5): 1 s, 2 s, 4 s … then 60 s for every later attempt.</summary>
    /// <param name="attempt">The attempt that failed (1 = the first).</param>
    /// <returns>The wait in ms.</returns>
    inline int64_t RetryBackoffMs(int attempt) noexcept
    {
        int64_t ms = 1000;
        for (int k = 1; k < attempt && ms < 60'000; ++k)
        {
            ms *= 2;
        }
        return ms > 60'000 ? 60'000 : ms;
    }

    /// <summary>The wait after a 429 (§6.5): its Retry-After (at most 10 minutes), else 5 s.</summary>
    /// <param name="retryAfterSec">The answer's Retry-After (0 = none).</param>
    /// <returns>The wait in ms.</returns>
    inline int64_t ThrottleWaitMs(int retryAfterSec) noexcept
    {
        if (retryAfterSec <= 0)
        {
            return 5000;
        }
        return (retryAfterSec > 600 ? 600 : retryAfterSec) * 1000LL;
    }

    /// <summary>
    /// The name of a channel's state store (TEAMS_CHANNEL.md §15.11): "state-&lt;8 hex&gt;.db" from the team and the channel.
    /// One store per channel, so a channel switched away from and back to finds its threads again; the ids are also inside
    /// the store's head row, which settles a clash of two channels on one name. v1's design named a JSON file with the same
    /// stem ("state-&lt;8 hex&gt;.json"): no build ever wrote one, and one found beside the store is not read.
    /// </summary>
    /// <param name="teamId">The team.</param>
    /// <param name="channelId">The channel.</param>
    /// <returns>The file name (no folder).</returns>
    /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
    inline std::wstring ChannelStateDbLeaf(std::wstring_view teamId, std::wstring_view channelId)
    {
        std::wstring key{ teamId };
        key += L'|';
        key += channelId;
        return L"state-" + detail::HexU64(Fnv1a64(key)).substr(0, 8) + L".db";
    }

    /// <summary>What the cog's status line says (§10); the service fills it, BuildStatusLine words it.</summary>
    struct StatusFacts
    {
        /// <summary>teamsEnabled.</summary>
        bool enabled{ false };
        /// <summary>A team and a channel are set.</summary>
        bool channelSet{ false };
        /// <summary>The service's threads run.</summary>
        bool running{ false };
        /// <summary>A device-code sign-in waits for the owner: the address ("" = no sign-in waits).</summary>
        std::wstring signInUri;
        /// <summary>…its code.</summary>
        std::wstring signInCode;
        /// <summary>…until when, as the owner reads it ("14:32"; "" = not shown).</summary>
        std::wstring signInUntil;
        /// <summary>The owner's name, from a token ("" = not known yet).</summary>
        std::wstring ownerName;
        /// <summary>The source that posts ("the app", "the Azure CLI"; "" = none).</summary>
        std::wstring postsBy;
        /// <summary>The source that edits ("" = none).</summary>
        std::wstring editsBy;
        /// <summary>The source that reads ("" = none).</summary>
        std::wstring readsBy;
        /// <summary>The source that reacts ("" = none).</summary>
        std::wstring reactsBy;
        /// <summary>How many sessions have a thread.</summary>
        size_t threads{ 0 };
        /// <summary>The legend post exists.</summary>
        bool legendPosted{ false };
        /// <summary>The newest problem, one line ("" = none).</summary>
        std::wstring problem;
        /// <summary>
        /// teamsSoleMemberConfirmed (TEAMS_CHANNEL.md §15.4). Without the owner's word the connector does not start, and the
        /// line says what to do. True by default, so a caller that does not know the setting changes nothing.
        /// </summary>
        bool soleMemberConfirmed{ true };
        /// <summary>
        /// Why the RUNNING connector does no work, as a whole sentence ("" = it works): the channel's kind refused it,
        /// another install holds the channel, or the start's checks still run (§15.3, §15.4; HeldLine).
        /// </summary>
        std::wstring held;
        /// <summary>
        /// What is said after the routing: that the channel's kind is not known, what `teamsInbound` switched off
        /// (StatusNotes). Empty, or parts that each start with " · ".
        /// </summary>
        std::wstring notes;
    };

    /// <summary>
    /// The cog's status line (§10): off, what to set, the sign-in to finish, or "on" with who makes which call — the degraded
    /// features named (§4.2: no edit, no read = a mirror only, no reactions) — and the newest problem.
    /// </summary>
    /// <param name="f">The facts.</param>
    /// <returns>The line.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring BuildStatusLine(const StatusFacts& f)
    {
        if (!f.enabled)
        {
            return L"Teams: off";
        }
        if (!f.channelSet)
        {
            return L"Teams: set the team and the channel (teamsTeamId, teamsChannelId)";
        }
        if (!f.soleMemberConfirmed)
        {
            // §15.4: every post reads as the owner's own words, so the connector waits for the owner's word about who else
            // can read them.
            return L"Teams: not started. Confirm in Settings that you are the only member of the channel (teamsSoleMemberConfirmed)";
        }
        std::wstring s = L"Teams: ";
        if (!f.running)
        {
            s += L"stopped";
        }
        else
        {
            if (!f.signInCode.empty())
            {
                s += L"sign in: open " + f.signInUri + L" and enter " + f.signInCode;
                if (!f.signInUntil.empty())
                {
                    s += L" (until " + f.signInUntil + L")";
                }
                s += L" · ";
            }
            if (!f.held.empty())
            {
                s += f.held; // §15.3, §15.4: it runs, and does no work — the reason stands in place of the routing
            }
            else if (f.postsBy.empty())
            {
                s += L"nothing can post yet (sign in to the app, or run az login)";
            }
            else
            {
                s += L"on";
                if (!f.ownerName.empty())
                {
                    s += L" as " + f.ownerName;
                }
                s += L" · " + std::to_wstring(f.threads) + (f.threads == 1 ? L" thread" : L" threads");
                s += L" · posts by " + f.postsBy;
                if (f.editsBy.empty())
                {
                    s += L", no edits";
                }
                else
                {
                    s += L", edits by " + f.editsBy;
                }
                if (f.readsBy.empty())
                {
                    s += L", no reads (a mirror only)";
                }
                else
                {
                    s += L", reads by " + f.readsBy;
                }
                if (f.reactsBy.empty())
                {
                    s += L", no reactions";
                }
                else
                {
                    s += L", reactions by " + f.reactsBy;
                }
                if (!f.legendPosted)
                {
                    s += L" · the legend is not posted yet";
                }
                s += f.notes;
            }
        }
        if (!f.problem.empty())
        {
            s += L" · " + f.problem;
        }
        return s;
    }

    // ===== 16. The service's settings =======================================================================================

    namespace detail
    {
        /// <summary>
        /// Decodes the %XX escapes of ASCII characters: a channel id copied from a channel's link comes encoded
        /// (19%3a…%40thread.tacv2). An escape of a byte above 0x7F, or a malformed one ("%4", "%zz"), stays as it is, so a
        /// text without escapes comes back unchanged.
        /// </summary>
        /// <param name="s">The text.</param>
        /// <returns>The decoded text.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        inline std::wstring PercentDecodeAscii(std::wstring_view s)
        {
            const auto hexValue = [](wchar_t c) -> int {
                if (c >= L'0' && c <= L'9')
                {
                    return c - L'0';
                }
                if (c >= L'a' && c <= L'f')
                {
                    return c - L'a' + 10;
                }
                if (c >= L'A' && c <= L'F')
                {
                    return c - L'A' + 10;
                }
                return -1;
            };
            std::wstring out;
            out.reserve(s.size());
            for (size_t i = 0; i < s.size(); ++i)
            {
                if (s[i] == L'%' && i + 2 < s.size())
                {
                    const int high = hexValue(s[i + 1]);
                    const int low = hexValue(s[i + 2]);
                    // ASCII only (a first digit below 8): an encoded UTF-8 byte would need the whole sequence decoded together.
                    if (high >= 0 && high < 8 && low >= 0)
                    {
                        out.push_back(static_cast<wchar_t>(high * 16 + low));
                        i += 2;
                        continue;
                    }
                }
                out.push_back(s[i]);
            }
            return out;
        }
    }

    /// <summary>How much the owner's Teams account may do on the PC (`teamsInbound`, TEAMS_CHANNEL.md §15.6).</summary>
    enum class InboundMode
    {
        /// <summary>Prompts, commands and emoji actions (the default).</summary>
        All,
        /// <summary>
        /// Emoji actions only. No WORDS written in Teams reach the PC: a reply in a session's thread is answered with one
        /// line and not sent, a new post opens no session (its words would be the first prompt), and a request in the Search
        /// thread is not run. Every emoji that acts still acts, a fork's included: an emoji carries no words.
        /// </summary>
        Actions,
        /// <summary>A mirror with alerts: nothing the owner does in Teams acts, and the channel is not read.</summary>
        None
    };

    /// <summary>The mode a `teamsInbound` setting names. Compared without case; anything unknown is All, the default.</summary>
    /// <param name="word">The setting ("all", "actions", "none").</param>
    /// <returns>The mode.</returns>
    inline InboundMode InboundModeFromWord(std::wstring_view word) noexcept
    {
        const std::wstring_view trimmed = [&]() {
            size_t a = 0;
            size_t b = word.size();
            while (a < b && detail::IsSpace(word[a]))
            {
                ++a;
            }
            while (b > a && detail::IsSpace(word[b - 1]))
            {
                --b;
            }
            return word.substr(a, b - a);
        }();
        if (detail::EqualsAsciiNoCase(trimmed, L"actions"))
        {
            return InboundMode::Actions;
        }
        if (detail::EqualsAsciiNoCase(trimmed, L"none"))
        {
            return InboundMode::None;
        }
        return InboundMode::All;
    }

    /// <summary>A mode's word in the settings file and the status line.</summary>
    /// <param name="mode">The mode.</param>
    /// <returns>"all", "actions" or "none" (a static string).</returns>
    inline const wchar_t* InboundModeWord(InboundMode mode) noexcept
    {
        switch (mode)
        {
        case InboundMode::Actions:
            return L"actions";
        case InboundMode::None:
            return L"none";
        case InboundMode::All:
        default:
            return L"all";
        }
    }

    /// <summary>The settings the service runs with (§10): AppSettings' teams* members, read at each Apply.</summary>
    struct TeamsConfig
    {
        /// <summary>teamsEnabled.</summary>
        bool enabled{ false };
        /// <summary>teamsTeamId, trimmed.</summary>
        std::wstring teamId;
        /// <summary>teamsChannelId, trimmed.</summary>
        std::wstring channelId;
        /// <summary>teamsClientId, trimmed ("" = no app).</summary>
        std::wstring clientId;
        /// <summary>teamsTenantId, trimmed ("organizations" when empty).</summary>
        std::wstring tenant{ L"organizations" };
        /// <summary>teamsUseAzureCli.</summary>
        bool useAzureCli{ true };
        /// <summary>teamsVerbose.</summary>
        bool verbose{ false };
        /// <summary>teamsForeignMarkers.</summary>
        std::wstring foreignMarkers;
        /// <summary>teamsSoleMemberConfirmed: the owner's word that they are the channel's only member (§15.4).</summary>
        bool soleMemberConfirmed{ false };
        /// <summary>teamsAllowSharedChannel: a channel that is not private is accepted (§15.4).</summary>
        bool allowSharedChannel{ false };
        /// <summary>teamsInbound: how much the owner's Teams account may do (§15.6).</summary>
        InboundMode inbound{ InboundMode::All };
    };

    /// <summary>
    /// The service's settings from AppSettings. The ids are trimmed: a channel id pasted from a link often carries a space or
    /// a line break, and Graph would answer it 404.
    /// </summary>
    /// <param name="s">The settings.</param>
    /// <returns>The config.</returns>
    /// <exception cref="std::bad_alloc">If the texts cannot be copied.</exception>
    inline TeamsConfig TeamsConfigFrom(const AppSettings& s)
    {
        TeamsConfig c;
        c.enabled = s.teamsEnabled;
        c.teamId = detail::Trim(s.teamsTeamId);
        // A channel id copied from a channel's link is percent-encoded (19%3a…%40thread.tacv2): decoded here, since the Graph
        // paths encode it again (PathSegment) and a doubly encoded id is answered 404.
        c.channelId = detail::PercentDecodeAscii(detail::Trim(s.teamsChannelId));
        c.clientId = detail::Trim(s.teamsClientId);
        c.tenant = detail::Trim(s.teamsTenantId);
        if (c.tenant.empty())
        {
            c.tenant = L"organizations";
        }
        c.useAzureCli = s.teamsUseAzureCli;
        c.verbose = s.teamsVerbose;
        c.foreignMarkers = s.teamsForeignMarkers;
        c.soleMemberConfirmed = s.teamsSoleMemberConfirmed;
        c.allowSharedChannel = s.teamsAllowSharedChannel;
        c.inbound = InboundModeFromWord(s.teamsInbound);
        return c;
    }

    /// <summary>
    /// Should the service run with this config? Switched on, with a team and a channel, and with the owner's word that
    /// they are the channel's only member (§15.4): every post reads as the owner's own words, and nothing but that word
    /// says who else can read them.
    /// </summary>
    /// <param name="c">The config.</param>
    /// <returns>True when the threads should run.</returns>
    inline bool WantsToRun(const TeamsConfig& c) noexcept
    {
        return c.enabled && !c.teamId.empty() && !c.channelId.empty() && c.soleMemberConfirmed;
    }

    /// <summary>
    /// Does a running service have to stop and start again for a new config? Another channel (another state file and other
    /// threads), another app or tenant (another identity), the Azure CLI switched (the router's sources), the switch for a
    /// channel that is not private (the start's check of the channel's kind runs again, §15.4), or reading switched on or
    /// off (`teamsInbound` to or from "none": the start's checks differ with and without a reader, §15.6). Verbose, the
    /// foreign markers and a change between "all" and "actions" apply while it runs.
    /// </summary>
    /// <param name="running">The config the service runs with.</param>
    /// <param name="next">The new config.</param>
    /// <returns>True when it must restart.</returns>
    inline bool RestartNeeded(const TeamsConfig& running, const TeamsConfig& next) noexcept
    {
        return running.teamId != next.teamId || running.channelId != next.channelId || running.clientId != next.clientId || running.tenant != next.tenant ||
               running.useAzureCli != next.useAzureCli || running.allowSharedChannel != next.allowSharedChannel ||
               (running.inbound == InboundMode::None) != (next.inbound == InboundMode::None);
    }

    // ===== 17. Threads, the card and the mirror =============================================================================

    /// <summary>
    /// How fresh an item must be to alert the owner (§6.4): an older one — a backlog read after a restart, the newest turn
    /// replayed when a thread is made — is posted silently, so a restart never rings for turns that ended long ago.
    /// </summary>
    inline constexpr int64_t kAlertFreshMs = 10LL * 60 * 1000;
    /// <summary>A card is edited at most this often (§5); the changes in between are merged into the next edit.</summary>
    inline constexpr int64_t kCardEditGapMs = 10'000;
    /// <summary>
    /// Edits that only DRAW the same facts differently keep this far apart across the whole channel (TEAMS_CHANNEL.md
    /// §15.10; the Telegram bot's slow lane, MESSAGING.md §21.67): one card per 10 s, so a change that comes to every card
    /// at once — a new day, a start after which every tab is parked — never fills the outbox. Nobody waits for one.
    /// </summary>
    inline constexpr int64_t kCardSlowEditGapMs = 10'000;
    /// <summary>
    /// The START-UP HOLD (TEAMS_CHANNEL.md §15.10; the Telegram bot's own, MESSAGING.md §21.4, with its two times): at an
    /// app start every session reads "not open" until its window has re-homed its tabs. For this long after the
    /// connector's start, a thread whose session was not seen open in this run is not taken for closed — or the first
    /// pass of every start would edit every card to "closed", and the next minute edit it back.
    /// </summary>
    inline constexpr int64_t kStartupCloseHoldMinMs = 120LL * 1000;
    /// <summary>
    /// The hold also lasts while a window still restores its tabs (ServiceHooks::windowsRestoring), up to this long after
    /// the start: a window that never finishes must not hold the cards for ever.
    /// </summary>
    inline constexpr int64_t kStartupCloseHoldCapMs = 30LL * 60 * 1000;
    /// <summary>
    /// A question or a plan posted this recently already told the owner that Claude needs them: the approval notice of the
    /// same moment is not posted (one alert, §6.4).
    /// </summary>
    inline constexpr int64_t kNeedsYouQuietMs = 30'000;

    /// <summary>
    /// Should a session get a thread (§5)? Telegram's rule (Msg::QualifiesForTopic): a Claude Code session with a tab that is
    /// not Idle, a pinned one, or one used within the idle grace (a new or resumed tab is listed before its first message). A
    /// thread, once made, stays: this only decides when one is MADE.
    /// </summary>
    /// <param name="s">The session (a lean record is enough: no queue or text is read).</param>
    /// <param name="nowMs">The clock (Unix ms).</param>
    /// <param name="idleGraceMs">The idle grace (AppSettings::messagingIdleGraceMinutes, shared with Telegram).</param>
    /// <returns>True when the session should have a thread.</returns>
    inline bool QualifiesForThread(const SessionInfo& s, int64_t nowMs, int64_t idleGraceMs) noexcept
    {
        Msg::TabFact f;
        f.state = s.state;
        f.live = s.live;
        f.inTab = !s.tabToken.empty();
        f.claude = s.kind == AgentKind::Claude;
        f.pinned = s.pinned;
        f.lastActivityMs = s.lastActivityUnixMs;
        return Msg::QualifiesForTopic(f, nowMs, idleGraceMs);
    }

    /// <summary>
    /// The FACT behind the card's line for a planned automatic restart (TEAMS_CHANNEL.md §15.12; the line itself is
    /// Msg::CardAutoRestartLine): what waits — a restart, a continuation in place, or a hold with its reason —, the
    /// minute it is due, its number in the series, and the minute the series gives up. Exactly what the line shows, and
    /// nothing of how it writes a time: the card's hash reads this key (CardFactsHash), so the same plan drawn on another
    /// day ("07:00" becomes "24 Dec 07:00") is no changed fact.
    /// </summary>
    /// <param name="s">The session (a lean record is enough).</param>
    /// <returns>The key; "" when no automatic restart is planned (Msg::SessionHasAutoRestartPlan).</returns>
    /// <exception cref="std::bad_alloc">If the key cannot be allocated.</exception>
    inline std::wstring CardRestartPlanKey(const SessionInfo& s)
    {
        if (!Msg::SessionHasAutoRestartPlan(s))
        {
            return {};
        }
        const std::wstring tryWord = std::to_wstring(s.autoRestartTry > 0 ? s.autoRestartTry : 1);
        if (!s.autoRestartHold.empty())
        {
            // A hold shows its reason and the try: no time (the line names none while something holds the restart).
            return L"hold " + Msg::TgFirstLine(s.autoRestartHold, 120) + L" try " + tryWord;
        }
        return std::wstring{ s.autoRestartInPlace ? L"continue" : L"restart" } + L" at " + std::to_wstring(s.autoRestartDueUnixMs / 60'000) + L" try " + tryWord +
               L" until " + std::to_wstring(s.autoRestartSeriesEndUnixMs > 0 ? s.autoRestartSeriesEndUnixMs / 60'000 : 0);
    }

    /// <summary>
    /// The card's facts from a session (§2, §5), read as Telegram's card reads them (Msg::BuildCardText): the state and since
    /// when (a clock word from persisted stamps, so a restart changes nothing), the title, the effective folder's last two
    /// segments, the branch, the model's short label, the effort, the context size, the runner and its pending prompts,
    /// open or closed, the actions the session offers now, and the automatic restart its window plans (§15.12). The
    /// session's note is not in its record: the caller sets CardFacts::note.
    /// </summary>
    /// <param name="s">The session (a record whose queue holds at least its open prompts: SnapshotLiveForScan, Get).</param>
    /// <param name="colorHex">The tab's color ("" = none).</param>
    /// <param name="nowMs">The clock (an OPEN session's since-word drops its date on the same day; a closed session's
    /// always names the day).</param>
    /// <param name="firstPrompt">The owner's post this card replaced (§9.1; "" = none).</param>
    /// <returns>The facts. The model, the effort and the context size are the session's own as this run knows them: the
    /// card's step replaces them with ApplyCardPlace, so that what a restart lost is taken from the card itself.</returns>
    /// <exception cref="std::bad_alloc">If the texts cannot be allocated.</exception>
    inline CardFacts CardFactsFromSession(const SessionInfo& s, std::wstring_view colorHex, int64_t nowMs, std::wstring_view firstPrompt = {})
    {
        CardFacts f;
        f.state = s.state;
        if (const int64_t since = Msg::CardStateSinceMs(s); since > 0 && nowMs >= since)
        {
            // A CLOSED session's card names the day too, whatever today is (TgClockText against time 0, which is never
            // "today"): that card is written once and never again (§15.10), so it must read right on every later day.
            f.sinceWord = L"since " + Msg::TgClockText(since, s.live ? nowMs : 0);
            f.sinceMinute = since / 60'000; // the fact behind the word (CardFactsHash): it does not change at midnight
        }
        f.title = s.title.empty() ? s.id.substr(0, 8) : s.title;
        f.colorHex = std::wstring{ colorHex };
        const std::wstring& dir = s.inferredWorkingDir.empty() ? s.workingDir : s.inferredWorkingDir;
        f.folder = Msg::detail::ShortPath(dir, 2, false);
        f.branch = s.branch;
        f.model = Msg::CardModelLabel(s.currentModel.empty() ? s.model : s.currentModel);
        f.effort = s.effort;
        if (s.contextTokens > 0)
        {
            f.contextWord = std::to_wstring(s.contextTokens / 1000) + L"K";
        }
        f.runnerAuto = s.autorunner.mode == AutorunnerMode::Full;
        for (const auto& q : s.queue)
        {
            if (q.status == PromptStatus::Pending)
            {
                ++f.queued;
            }
        }
        f.live = s.live;
        f.firstPrompt = std::wstring{ firstPrompt };
        f.buttons = Msg::CardButtonFactsFor(s);
        // §15.12: the automatic restart the hosting window plans for a session in Error — the line the Telegram card shows
        // (a clock time, never a countdown), and the fact behind it for the card's hash. Both are empty with no plan.
        f.restartPlanHtml = Msg::CardAutoRestartLine(s, nowMs);
        f.restartPlanKey = CardRestartPlanKey(s);
        return f;
    }

    /// <summary>
    /// The place line's facts for a thread's card (TEAMS_CHANNEL.md §15.10): the session's own model, effort and context
    /// size, and for each one that this run has not read yet, what the card showed last (Thread::cardModel, cardEffort,
    /// cardContextK). It is the Telegram bot's rule (Msg::CardPlaceFactsFor), called with this card's memory: the model the
    /// card showed goes before the launch model, an unknown effort and an unknown size are filled from the card.
    /// </summary>
    /// <remarks>
    /// Without it every start would edit every card: the model of the newest reply, the effort and the context size are
    /// read from the running claude and its transcript and are not saved with the session, so the first render after a
    /// start would show a card with fewer facts than the one in the channel. The remembered facts are only as old as the
    /// card, which shows them anyway.
    /// </remarks>
    /// <param name="s">The session.</param>
    /// <param name="t">Its thread (what the card showed last).</param>
    /// <returns>The facts to show.</returns>
    /// <exception cref="std::bad_alloc">If a copy cannot be allocated.</exception>
    inline Msg::CardPlaceFacts CardPlaceFactsForThread(const SessionInfo& s, const Thread& t)
    {
        Msg::TopicRecord shown; // only the three members the rule reads are set
        shown.cardModel = t.cardModel;
        shown.cardEffort = t.cardEffort;
        shown.cardContextK = t.cardContextK;
        return Msg::CardPlaceFactsFor(s, shown);
    }

    /// <summary>
    /// Records in a thread's row the card that GRAPH just took (§15.10): its hash, its facts, its state line and its three
    /// place facts. Called from a write's successful answer only — a queued write records nothing, so "what the card
    /// shows" is never ahead of the channel.
    /// </summary>
    /// <param name="t">The thread's row (changed in place).</param>
    /// <param name="face">The card the write carried.</param>
    /// <exception cref="std::bad_alloc">If a text cannot be copied.</exception>
    inline void RecordCardFace(Thread& t, const CardFace& face)
    {
        t.cardHash = face.hash;
        t.cardFactsHash = face.factsHash;
        t.stateLine = face.subject;
        t.cardModel = face.place.model;
        t.cardEffort = face.place.effort;
        t.cardContextK = face.place.contextK;
        // §15.11: Graph took a card from this row, so what the card shows is known from here on — a row that was adopted
        // from the channel is a row like any other now.
        t.adopted = false;
        t.adoptedClosed = false;
    }

    /// <summary>What the card's step does about a card whose text differs from what Graph last took (DecideCardStep).</summary>
    enum class CardStepVerdict
    {
        /// <summary>Edit it now: a fact changed, or the context size is worth a call, and the card's own gap has passed.</summary>
        Edit,
        /// <summary>Worth an edit, but not yet: one is in the outbox already, or the card's gap has not passed. A later pass decides again.</summary>
        Wait,
        /// <summary>Only how the same facts are drawn differs: one card at a time across the channel (SlowCardEditDue).</summary>
        Slow,
        /// <summary>Not worth a call: the card stays as it is, and its next real change brings the difference along.</summary>
        Leave
    };

    /// <summary>What decides DecideCardStep: the card as it is wanted, against the card Graph last took.</summary>
    struct CardStepFacts
    {
        /// <summary>An edit of this card is in the outbox: its answer says what the card shows then.</summary>
        bool editQueued{ false };
        /// <summary>The card's facts differ from the ones Graph last took (CardFactsHash against Thread::cardFactsHash).</summary>
        bool factsChanged{ false };
        /// <summary>The session is closed: its card is written for a changed FACT only (it says "closed" then), never for a
        /// number or for how something is drawn (§15.10: written once and never again).</summary>
        bool closed{ false };
        /// <summary>The context size to show, in thousands of tokens (0 = unknown).</summary>
        int64_t contextK{ 0 };
        /// <summary>The context size the card shows (0 = none).</summary>
        int64_t shownContextK{ 0 };
        /// <summary>The session is in no turn and its context size has stood still for Msg::kCardContextSettleMs.</summary>
        bool contextSettled{ false };
        /// <summary>How long ago the card was last edited (ms).</summary>
        int64_t sinceLastEditMs{ 0 };
    };

    /// <summary>
    /// Whether, and when, a card whose text differs from what Graph last took is worth an edit (TEAMS_CHANNEL.md §15.10):
    /// the Telegram bot's rule (Msg::DecideCardEdit, MESSAGING.md §21.67) with this channel's facts. A changed FACT is
    /// edited, at most once per card per kCardEditGapMs. The context size alone is worth a call when it moved by
    /// Msg::kCardContextStepK while its session works, or by anything once the session rests and the number stood still;
    /// until then it rides along with the card's next change. Anything else — the same facts drawn differently: a new
    /// day's date in "since", a place fact that came back after a restart, the legend line of a tab that was parked — goes
    /// one card at a time (Slow).
    /// </summary>
    /// <remarks>
    /// Call it only for a card that differs: equal texts need no decision. Teams has none of the Telegram card's other
    /// inputs — no button waits for the edit, no draft is quoted, and the card is the thread's root, never posted again —
    /// so those stay at their defaults, and no change skips the card's gap (§15.10: one edit per card per 10 s).
    /// </remarks>
    /// <param name="f">The card.</param>
    /// <returns>The verdict.</returns>
    inline CardStepVerdict DecideCardStep(const CardStepFacts& f) noexcept
    {
        if (f.editQueued)
        {
            return CardStepVerdict::Wait;
        }
        if (f.closed && !f.factsChanged)
        {
            return CardStepVerdict::Leave;
        }
        Msg::CardEditInput in;
        in.factsChanged = f.factsChanged;
        in.contextK = f.contextK;
        in.shownContextK = f.shownContextK;
        in.contextSettled = f.contextSettled;
        in.gapPassed = f.sinceLastEditMs >= kCardEditGapMs;
        switch (Msg::DecideCardEdit(in))
        {
        case Msg::CardEditVerdict::Now:
            return CardStepVerdict::Edit;
        case Msg::CardEditVerdict::Later:
            return CardStepVerdict::Wait;
        case Msg::CardEditVerdict::Slow:
            return CardStepVerdict::Slow;
        case Msg::CardEditVerdict::Ride:
        default:
            return CardStepVerdict::Leave;
        }
    }

    /// <summary>
    /// What the card's step does with a card that was ADOPTED from the channel (TEAMS_CHANNEL.md §15.11, Thread::adopted)
    /// and differs from the card that is wanted. Its hashes are not known, so DecideCardStep's "did a fact change" cannot
    /// be asked. Two things ARE known, exactly: the state line (the root's subject, which Graph returns as plain text) and
    /// whether the card said "closed". They are what the owner scans in the channel's list of threads.
    /// </summary>
    /// <remarks>
    /// A wrong state line, or a wrong open-or-closed, is edited now (inside the card's gap: a little later). A card with
    /// both right is only redrawn: an open session's in the drawing lane (one card per 10 s across the channel,
    /// SlowCardEditDue — after a lost store EVERY card is such a card, and they must not fill the outbox before the
    /// mirror's posts), a closed session's not at all (it is final). The edit's answer records the card, and the row
    /// is a row like any other from then on (RecordCardFace).
    /// </remarks>
    /// <param name="editQueued">An edit of this card is in the outbox.</param>
    /// <param name="sameStateLine">The wanted card's subject is the adopted root's subject.</param>
    /// <param name="sameClosed">The wanted card says "closed" exactly when the adopted card did.</param>
    /// <param name="closed">The session is closed.</param>
    /// <param name="sinceLastEditMs">How long ago this card was last edited by this row (a large value = never).</param>
    /// <returns>The verdict.</returns>
    inline CardStepVerdict AdoptedCardVerdict(bool editQueued, bool sameStateLine, bool sameClosed, bool closed, int64_t sinceLastEditMs) noexcept
    {
        if (editQueued)
        {
            return CardStepVerdict::Wait;
        }
        if (!sameStateLine || !sameClosed)
        {
            return sinceLastEditMs >= kCardEditGapMs ? CardStepVerdict::Edit : CardStepVerdict::Wait;
        }
        return closed ? CardStepVerdict::Leave : CardStepVerdict::Slow;
    }

    /// <summary>
    /// May a drawing-only edit of a card go now (§15.10, CardStepVerdict::Slow)? One card at a time across the channel:
    /// not while another such edit still waits in the outbox, not sooner than kCardSlowEditGapMs after the last one was
    /// queued, not in the first Msg::kCardSlowEditsOpenMs of a run (the sessions' states and facts settle in the first
    /// minutes: the windows re-home their tabs, the scanner reads every transcript), and never inside the card's own gap.
    /// </summary>
    /// <param name="sinceStartMs">How long ago this run of the connector started.</param>
    /// <param name="sinceLastSlowEditMs">How long ago the last drawing-only edit was queued (a large value = never).</param>
    /// <param name="slowEditWaits">A drawing-only edit is still in the outbox.</param>
    /// <param name="sinceLastEditMs">How long ago THIS card was last edited.</param>
    /// <returns>True when the edit may be queued.</returns>
    inline bool SlowCardEditDue(int64_t sinceStartMs, int64_t sinceLastSlowEditMs, bool slowEditWaits, int64_t sinceLastEditMs) noexcept
    {
        return !slowEditWaits && sinceStartMs >= Msg::kCardSlowEditsOpenMs && sinceLastSlowEditMs >= kCardSlowEditGapMs && sinceLastEditMs >= kCardEditGapMs;
    }

    /// <summary>
    /// A thread's transcript is asked for at least this often, also while the transcript watch says that nothing was
    /// written to it (TEAMS_CHANNEL.md §15.11; the Telegram bot's kFollowResyncMs): a belt under the watch.
    /// </summary>
    inline constexpr int64_t kMirrorResyncMs = 30'000;

    /// <summary>What decides whether a pass of the live mirror may leave a thread's transcript alone (MirrorReadCanBeSkipped).</summary>
    struct MirrorFollowFacts
    {
        /// <summary>The transcript watch is healthy: it reports every change to every transcript (TranscriptWatchStamp::healthy).</summary>
        bool watchHealthy{ false };
        /// <summary>The mirror's last read reached the transcript's end (no torn last line, no capped read, no failed read).</summary>
        bool caughtUp{ false };
        /// <summary>The mirror holds a text or a narrative: the session's STATE can make it the final reply with no new line in the file.</summary>
        bool holdsSomething{ false };
        /// <summary>The thread still reads the transcript that read was of.</summary>
        bool samePath{ false };
        /// <summary>The watch's index was not built again since that read (the same epoch).</summary>
        bool sameEpoch{ false };
        /// <summary>The watch counted no change to this session's transcript since that read (the same sequence).</summary>
        bool sameTranscriptSeq{ false };
        /// <summary>How long ago the transcript was last asked for (ms).</summary>
        int64_t sinceLastLookMs{ 0 };
    };

    /// <summary>
    /// May a pass of the live mirror leave a thread's transcript alone — no stat, no read (TEAMS_CHANNEL.md §15.11; the
    /// Telegram bot's follow, PRESSURE_POINTS.md §6)? Only when the watch is healthy and counted no change since a read
    /// that reached the file's end, nothing is held, and the file was asked for less than kMirrorResyncMs ago. Without the
    /// watch (it starts, an outage, a host that has none) every pass asks the file, as before.
    /// </summary>
    /// <param name="f">The facts. The watch's stamp must be taken BEFORE the read it is compared with later: a change that
    /// lands during a read moves the sequence again, and the next pass reads.</param>
    /// <returns>True when the pass may skip the transcript.</returns>
    inline bool MirrorReadCanBeSkipped(const MirrorFollowFacts& f) noexcept
    {
        return f.watchHealthy && f.caughtUp && !f.holdsSomething && f.samePath && f.sameEpoch && f.sameTranscriptSeq && f.sinceLastLookMs < kMirrorResyncMs;
    }

    /// <summary>What decides whether a thread's session that is not open now is CLOSED (ThreadSessionIsClosed).</summary>
    struct ClosedThreadFacts
    {
        /// <summary>The session was seen open in this run: it had its tab, and left.</summary>
        bool seenOpenThisRun{ false };
        /// <summary>How long ago this run of the connector started (ms).</summary>
        int64_t sinceStartMs{ 0 };
        /// <summary>How many windows have not finished restoring their tabs (ServiceHooks::windowsRestoring; 0 = none, or
        /// the host does not say).</summary>
        size_t windowsRestoring{ 0 };
        /// <summary>A window holds a saved tab of the session that its restore could not bring back (ServiceHooks::sessionHeld,
        /// PERSISTENCE.md §16): the session reads "not open" only because its tab could not be made.</summary>
        bool heldByAWindow{ false };
    };

    /// <summary>
    /// Is a thread's session, which is not in the open set now, CLOSED (TEAMS_CHANNEL.md §15.10)? Only then is its card
    /// edited to "closed" and its transcript finished. The Telegram bot's two holds (MESSAGING.md §21.4, PERSISTENCE.md
    /// §16): a session a window still holds is never closed; a session that was open in this run and left is closed at
    /// once; any other one — it was not seen open yet — is closed only after the start-up hold (kStartupCloseHoldMinMs,
    /// and while a window still restores its tabs, up to kStartupCloseHoldCapMs).
    /// </summary>
    /// <param name="f">The facts.</param>
    /// <returns>True when the session is closed.</returns>
    inline bool ThreadSessionIsClosed(const ClosedThreadFacts& f) noexcept
    {
        if (f.heldByAWindow)
        {
            return false;
        }
        if (f.seenOpenThisRun)
        {
            return true;
        }
        if (f.sinceStartMs < kStartupCloseHoldMinMs)
        {
            return false;
        }
        return !(f.windowsRestoring > 0 && f.sinceStartMs < kStartupCloseHoldCapMs);
    }

    /// <summary>The turn's final reply as a post (§6.1): "🤖 Claude · 14:05", then the reply's Markdown as Teams HTML.</summary>
    /// <param name="it">The reply (a Text item).</param>
    /// <param name="nowMs">The clock (the time drops its date on the same day; a 0 item time shows none).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring ReplyPostHtml(const Msg::TopicItem& it, int64_t nowMs)
    {
        std::wstring h = L"<b>\U0001F916 Claude</b>";
        if (it.tsMs > 0)
        {
            h += L" · " + Msg::TgClockText(it.tsMs, nowMs);
        }
        return h + L"<br>" + TeamsHtmlFromTelegramHtml(Msg::TgMarkdownToHtml(it.text));
    }

    /// <summary>A remark (a text that a tool call followed) for the verbose narrative: the Markdown as Teams HTML, in italics' place a 💬.</summary>
    /// <param name="it">The remark (a Text item).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RemarkHtml(const Msg::TopicItem& it)
    {
        return L"\U0001F4AC " + TeamsHtmlFromTelegramHtml(Msg::TgMarkdownToHtml(it.text));
    }

    /// <summary>
    /// A question (AskUserQuestion) as a post (§6.1, §8): "🤖 ❓ the question" and its options numbered, as Telegram's history
    /// shows it; M5's emoji answer it (1️⃣ … 🔟). Claude asks, so the post carries Claude's sign (§15.2).
    /// </summary>
    /// <param name="it">The question item.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring QuestionPostHtml(const Msg::TopicItem& it)
    {
        std::wstring h = std::wstring{ kSignClaude } + L" ❓ <b>" + Msg::TgEscapeHtml(it.text) + L"</b>";
        for (size_t o = 0; o < it.options.size(); ++o)
        {
            h += L"<br>" + std::to_wstring(o + 1) + L". " + Msg::TgEscapeHtml(it.options[o]);
        }
        return h;
    }

    /// <summary>
    /// A plan waiting for approval (ExitPlanMode) as a post: "🤖 📋 Plan" and the plan's Markdown (cut at 20,000 characters).
    /// The plan is Claude's, so the post carries Claude's sign (§15.2).
    /// </summary>
    /// <param name="it">The plan item.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring PlanPostHtml(const Msg::TopicItem& it)
    {
        const std::wstring text = it.text.size() > 20000 ? it.text.substr(0, 20000) + L"…" : it.text;
        return std::wstring{ kSignClaude } + L" \U0001F4CB <b>Plan</b><br>" + TeamsHtmlFromTelegramHtml(Msg::TgMarkdownToHtml(text));
    }

    /// <summary>
    /// An API error that ended a turn, as a post: "🤖 ⚠ API error" and the message (cut at 2,000 characters). It stands
    /// where Claude's reply would stand, so the post carries Claude's sign (§15.2).
    /// </summary>
    /// <param name="it">The error item.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring ApiErrorPostHtml(const Msg::TopicItem& it)
    {
        const std::wstring text = it.text.size() > 2000 ? it.text.substr(0, 2000) : it.text;
        return std::wstring{ kSignClaude } + L" ⚠ <b>API error</b><br>" + TeamsHtmlFromTelegramHtml(Msg::TgEscapeHtml(text));
    }

    /// <summary>
    /// The notice that Claude waits for an approval at the PC (§6.4): a permission prompt is in no transcript, so the state
    /// change itself is posted (a NeedsYou alert). The screen (🖼️) shows the prompt.
    /// </summary>
    /// <remarks>
    /// Since M13 (TEAMS_CHANNEL.md §15.12) the notice carries the screen as a picture when the hosting window gave it in time
    /// (kApprovalScreenWaitMs), and says how the owner answers from Teams: the card's Enter takes the choice the prompt
    /// highlights (the raw key, §15.9), and the card's Esc dismisses the prompt.
    /// </remarks>
    /// <param name="withScreen">The post carries the screen's picture, so it does not point to the card's screen emoji.</param>
    /// <returns>Teams HTML (the caption of the picture, or the whole post).</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring ApprovalPostHtml(bool withScreen = false)
    {
        std::wstring h = L"\U0001F7E0 <b>Claude needs your approval</b> · on the card, " + std::wstring{ kEmojiEnter } +
                         L" presses Enter (it takes the highlighted choice) and " + std::wstring{ kEmojiEsc } + L" presses Esc";
        if (!withScreen)
        {
            h += L" · " + std::wstring{ kEmojiScreen } + L" shows the screen";
        }
        return h;
    }

    /// <summary>
    /// How long the approval notice waits for the picture of the screen (TEAMS_CHANNEL.md §15.12): the hosting window is
    /// asked for the screen when a session starts to wait for an approval, and the notice is posted with the picture as soon
    /// as it is drawn. After this time the notice goes without it: the alert matters more than the picture.
    /// </summary>
    inline constexpr int64_t kApprovalScreenWaitMs = 6'000;

    /// <summary>One transcript line as the live mirror reads it (§6.1): where it starts and ends in the file, and its items.</summary>
    struct MirrorLine
    {
        /// <summary>The line's first byte.</summary>
        int64_t at{ 0 };
        /// <summary>The byte after its newline.</summary>
        int64_t end{ 0 };
        /// <summary>Msg::ClassifyTranscriptLine's items (live mode).</summary>
        std::vector<Msg::TopicItem> items;
    };

    /// <summary>One post of the live mirror (§6.1).</summary>
    struct MirrorPost
    {
        /// <summary>Its Teams HTML.</summary>
        std::wstring html;
        /// <summary>Whether it alerts the owner (§6.4).</summary>
        AlertKind alert{ AlertKind::None };
        /// <summary>
        /// Where the thread's transcript cursor may move once this post is answered: the end of the lines it covers, never past
        /// a text still held (0 = no move). The service commits on the answer, so a restart re-reads what was not posted.
        /// </summary>
        int64_t commitTo{ 0 };
    };

    /// <summary>
    /// What the live mirror of one thread carries between reads (§6.1). In memory only: a restart reads again from the
    /// committed cursor, which never passes a held text, so nothing it held is lost.
    /// </summary>
    struct MirrorState
    {
        /// <summary>A text of the running turn waits: a REMARK if a tool call, a question or another text follows, the FINAL
        /// reply if the turn ends after it.</summary>
        bool holding{ false };
        /// <summary>The held text.</summary>
        Msg::TopicItem held;
        /// <summary>The held text's line start: no commit passes it while it is held.</summary>
        int64_t heldAt{ 0 };
        /// <summary>The held text's line end.</summary>
        int64_t heldEnd{ 0 };
        /// <summary>Verbose only: remarks and tool lines not posted yet (Teams HTML), posted as one post at the next stop.</summary>
        std::wstring narrative;
        /// <summary>The end of the last line folded into the narrative.</summary>
        int64_t narrativeTo{ 0 };
        /// <summary>
        /// A question of the transcript (an AskUserQuestion call) waits for its dialog's request over the ask pipe
        /// (TEAMS_CHANNEL.md §15.12): the request comes about a second after the transcript's line, and a dialog that takes
        /// the question shows it as its own replies — the mirror then posts nothing for it. It waits until
        /// Msg::kAskPairWaitMs after the line's own time; then, or when the question's result follows, it is posted to be
        /// answered at the PC.
        /// </summary>
        bool questionHeld{ false };
        /// <summary>The held question.</summary>
        Msg::TopicItem question;
        /// <summary>Whether the held question alerts when the mirror posts it (decided when it was read: only a fresh one does).</summary>
        AlertKind questionAlert{ AlertKind::None };
        /// <summary>The held question's line start: no commit passes it while it is held (a restart reads it again).</summary>
        int64_t questionAt{ 0 };
        /// <summary>The held question's line end.</summary>
        int64_t questionEnd{ 0 };
    };

    /// <summary>What the service does with a question that the mirror met in the transcript (TEAMS_CHANNEL.md §15.12).</summary>
    enum class QuestionShow
    {
        /// <summary>Nothing here can take the question: the mirror posts it now, to be answered at the PC.</summary>
        Post,
        /// <summary>
        /// A request of its dialog may still come over the ask pipe: the mirror holds the question (until
        /// Msg::kAskPairWaitMs after the line's own time, or until the question's result follows it).
        /// </summary>
        Wait,
        /// <summary>A dialog shows the question as its own replies: the mirror posts nothing for it.</summary>
        Taken
    };

    /// <summary>
    /// A question the mirror posts itself (§15.12): QuestionPostHtml, and one line that says where it is answered — the
    /// post shows numbered options, and without the line the owner would try to pick one here.
    /// </summary>
    /// <param name="it">The question item.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring ShowOnlyQuestionHtml(const Msg::TopicItem& it)
    {
        return QuestionPostHtml(it) + L"<br><i>Answer it at the PC: this one cannot be answered from Teams.</i>";
    }

    /// <summary>
    /// The live mirror's decisions for newly read lines (§6.1, §6.4), pure. A turn's prompt (and a message typed while it
    /// ran, an answer, a command) is posted at once, silently; a question or a plan at once with a NeedsYou alert; an API
    /// error with an Error alert; an interrupt silently. A text is HELD until what follows tells: a tool call, a question, an
    /// error or another text makes it a remark (posted only when verbose, in the narrative with the tool lines); the turn's
    /// end makes it the FINAL reply, posted with a TurnEnd alert — the turn ends when the text's own stop reason ends it,
    /// when the next turn's prompt arrives, or when the session rests and the reader has read everything (`turnAtRest`).
    /// Only items newer than `alertSinceMs` alert.
    /// </summary>
    /// <param name="st">The thread's mirror state (in/out).</param>
    /// <param name="lines">The lines read, in file order.</param>
    /// <param name="readTo">Where the read ended (the end of the last complete line).</param>
    /// <param name="turnAtRest">The session is not working (not Running, not NeedsApproval) and the read reached the file's end:
    /// a held text is the final reply.</param>
    /// <param name="verbose">teamsVerbose: remarks and tool lines are posted too.</param>
    /// <param name="alertSinceMs">Items older than this post silently (the service passes now − kAlertFreshMs).</param>
    /// <param name="nowMs">The clock, for the reply's time word.</param>
    /// <param name="promptSource">Where a prompt came from (§7.5: "typed at the PC", the runner); empty = the PC.</param>
    /// <param name="postedInTeams">True for a prompt the owner wrote IN the thread (§7.5): their own reply shows it already, so
    /// the mirror posts no "👤 You" line for it (the turn still starts there). Called once per prompt; empty = none.</param>
    /// <param name="questionShown">
    /// §15.12: what the service does with a question (QuestionShow). Called when a question is read, and again at every
    /// later pass while the mirror holds it (a dialog may have taken it meanwhile). Empty = the questions are posted as
    /// they are read, as before M13 (nothing answers one from Teams).
    /// </param>
    /// <param name="questionResult">
    /// §15.12: told of every tool result that names its call (an answer, and a result that is an error: a question
    /// dismissed at the PC ends its dialog too). For an ANSWER its return is where the answer was given ("answered from
    /// Teams", plain text), which the answer's line then says; "" = nothing to say. Empty = none.
    /// </param>
    /// <returns>The posts, in the order they are to be sent.</returns>
    /// <exception cref="std::bad_alloc">If the posts cannot be allocated.</exception>
    inline std::vector<MirrorPost> MirrorLines(MirrorState& st, const std::vector<MirrorLine>& lines, int64_t readTo, bool turnAtRest, bool verbose,
                                               int64_t alertSinceMs, int64_t nowMs, const std::function<Msg::PromptSource(const std::wstring&)>& promptSource = {},
                                               const std::function<bool(const std::wstring&)>& postedInTeams = {},
                                               const std::function<QuestionShow(const Msg::TopicItem&)>& questionShown = {},
                                               const std::function<std::wstring(const Msg::TopicItem&)>& questionResult = {})
    {
        std::vector<MirrorPost> out;
        const auto alertFor = [alertSinceMs](const Msg::TopicItem& it, AlertKind kind) { return it.tsMs >= alertSinceMs ? kind : AlertKind::None; };
        // Every post commits at most to the held text's line start, and to a held question's: a restart must read what
        // is held again.
        const auto post = [&](std::wstring html, AlertKind alert, int64_t to) {
            MirrorPost p;
            p.html = std::move(html);
            p.alert = alert;
            p.commitTo = st.holding ? (std::min)(to, st.heldAt) : to;
            if (st.questionHeld)
            {
                p.commitTo = (std::min)(p.commitTo, st.questionAt);
            }
            out.push_back(std::move(p));
        };
        // §15.12: the question that waits for its dialog's request. A dialog that took it meanwhile shows it: nothing is
        // posted. Else it is posted when its time is up (the request comes about a second after the line, so a line older
        // than Msg::kAskPairWaitMs waits for nothing), when nothing here can take a question any more, or when `force` says
        // that what follows it in the transcript is about to be posted (its own result, the next turn).
        const auto settleQuestion = [&](bool force) {
            if (!st.questionHeld)
            {
                return;
            }
            const QuestionShow show = questionShown ? questionShown(st.question) : QuestionShow::Post;
            if (show == QuestionShow::Taken)
            {
                st.questionHeld = false;
                return;
            }
            const bool timeIsUp = st.question.tsMs <= 0 || nowMs - st.question.tsMs >= Msg::kAskPairWaitMs;
            if (show == QuestionShow::Post || force || timeIsUp)
            {
                st.questionHeld = false; // first: its own post's commit is not held back by it
                post(ShowOnlyQuestionHtml(st.question), st.questionAlert, st.questionEnd);
            }
        };
        // Does an item end a held question's wait? Everything but what can stand between a question and its result when
        // Claude called another tool beside it: that tool's call and its result, and a compaction note.
        const auto endsQuestionWait = [&](const Msg::TopicItem& it) {
            switch (it.kind)
            {
            case Msg::TopicItemKind::ToolCall:
            case Msg::TopicItemKind::Compaction:
            case Msg::TopicItemKind::Recap:
            case Msg::TopicItemKind::None:
                return false;
            case Msg::TopicItemKind::ToolResult:
                return it.toolUseId.empty() || st.question.toolUseId.empty() || it.toolUseId == st.question.toolUseId;
            default:
                return true;
            }
        };
        settleQuestion(false);
        const auto flushNarrative = [&]() {
            if (!st.narrative.empty())
            {
                // §15.2: the narrative is what Claude said and did while it worked, so the post carries Claude's sign.
                post(std::wstring{ kSignClaude } + L" " + st.narrative, AlertKind::None, st.narrativeTo);
                st.narrative.clear();
            }
        };
        const auto addNarrative = [&](const std::wstring& html, int64_t to) {
            if (!st.narrative.empty())
            {
                st.narrative += L"<br>";
            }
            st.narrative += html;
            st.narrativeTo = (std::max)(st.narrativeTo, to);
        };
        // The held text was a remark: shown in the verbose narrative only.
        const auto releaseAsRemark = [&]() {
            if (!st.holding)
            {
                return;
            }
            st.holding = false;
            if (verbose)
            {
                addNarrative(RemarkHtml(st.held), st.heldEnd);
            }
        };
        // The held text was the turn's final reply: the narrative goes first (its commit still limited by the held text),
        // then the reply.
        const auto finalize = [&](int64_t to) {
            if (!st.holding)
            {
                return;
            }
            flushNarrative();
            st.holding = false;
            post(ReplyPostHtml(st.held, nowMs), alertFor(st.held, AlertKind::TurnEnd), to);
        };
        const auto source = [&](const std::wstring& text) { return promptSource ? promptSource(text) : Msg::PromptSource::Pc; };
        for (const MirrorLine& line : lines)
        {
            for (const Msg::TopicItem& it : line.items)
            {
                if (st.questionHeld && endsQuestionWait(it))
                {
                    // §15.12: what follows the held question in the transcript is about to be posted — the question goes
                    // first (unless a dialog took it), so the thread keeps the transcript's order.
                    settleQuestion(true);
                }
                switch (it.kind)
                {
                case Msg::TopicItemKind::Prompt:
                    if (!it.midTurn)
                    {
                        // A new turn: what the last one held was its final reply (everything before this line is done).
                        finalize(line.at);
                        flushNarrative();
                    }
                    if (!(postedInTeams && postedInTeams(it.text)))
                    {
                        post(TeamsHtmlFromTelegramHtml(Msg::BuildPromptLineHtml(it.tsMs, source(it.text), it.text, Msg::PromptTurnStatus::None, it.midTurn)),
                             AlertKind::None, line.end);
                    }
                    break;
                case Msg::TopicItemKind::Answer:
                {
                    std::wstring answerHtml = TeamsHtmlFromTelegramHtml(Msg::BuildAnswerLineHtml(it.tsMs, it.text));
                    // §15.12: where the answer was given ("answered from Teams", "answered in Telegram", "answered at the
                    // PC"), when a dialog of this connector showed the question — the other connector's answer is named.
                    if (const std::wstring where = questionResult ? questionResult(it) : std::wstring{}; !where.empty())
                    {
                        answerHtml += L"<br><i>" + Msg::TgEscapeHtml(where) + L"</i>";
                    }
                    post(std::move(answerHtml), AlertKind::None, line.end);
                    break;
                }
                case Msg::TopicItemKind::Command:
                    post(TeamsHtmlFromTelegramHtml(Msg::BuildCommandLineHtml(it.tsMs, it.text)), AlertKind::None, line.end);
                    break;
                case Msg::TopicItemKind::Text:
                    releaseAsRemark(); // a second text: the first was a remark
                    st.holding = true;
                    st.held = it;
                    st.heldAt = line.at;
                    st.heldEnd = line.end;
                    if (it.turnEnds)
                    {
                        finalize(line.end); // its own stop reason ends the turn
                    }
                    break;
                case Msg::TopicItemKind::ToolCall:
                    releaseAsRemark();
                    if (verbose)
                    {
                        addNarrative(L"\U0001F527 " + Msg::TgEscapeHtml(it.summary.empty() ? it.toolName : it.summary), line.end);
                    }
                    break;
                case Msg::TopicItemKind::ToolResult:
                    if (questionResult && !it.toolUseId.empty())
                    {
                        // §15.12: a question that was dismissed at the PC (Esc, "Chat about this") ends with an ERROR result,
                        // which is no answer item. The service is told of it, so the question's dialog ends; nothing is said.
                        (void)questionResult(it);
                    }
                    if (verbose && it.isError)
                    {
                        addNarrative(L"✗ " + Msg::TgEscapeHtml(it.toolName.empty() ? std::wstring{ L"a tool" } : it.toolName) + L" failed: " +
                                         Msg::TgEscapeHtml(Msg::TgFirstLine(it.text, 160)),
                                     line.end);
                    }
                    break;
                case Msg::TopicItemKind::Question:
                case Msg::TopicItemKind::Plan:
                    releaseAsRemark();
                    flushNarrative();
                    if (it.kind == Msg::TopicItemKind::Question && questionShown)
                    {
                        // §15.12: the service may show the question itself, as the replies of its dialog (answered by
                        // emoji and by words). The dialog's request comes over the ask pipe about a second after this line,
                        // so a FRESH question waits for it; an old line (a backlog read after a restart) waits for nothing.
                        const QuestionShow show = questionShown(it);
                        if (show == QuestionShow::Taken)
                        {
                            break; // its dialog shows it, and alerts with its first reply
                        }
                        const bool requestMayCome = it.tsMs > 0 && nowMs - it.tsMs < Msg::kAskPairWaitMs;
                        if (show == QuestionShow::Wait && requestMayCome)
                        {
                            st.questionHeld = true;
                            st.question = it;
                            st.questionAlert = alertFor(it, AlertKind::NeedsYou);
                            st.questionAt = line.at;
                            st.questionEnd = line.end;
                            break;
                        }
                        post(ShowOnlyQuestionHtml(it), alertFor(it, AlertKind::NeedsYou), line.end);
                        break;
                    }
                    post(it.kind == Msg::TopicItemKind::Question ? QuestionPostHtml(it) : PlanPostHtml(it), alertFor(it, AlertKind::NeedsYou), line.end);
                    break;
                case Msg::TopicItemKind::ApiError:
                    releaseAsRemark();
                    flushNarrative();
                    post(ApiErrorPostHtml(it), alertFor(it, AlertKind::Error), line.end);
                    break;
                case Msg::TopicItemKind::Interrupt:
                    releaseAsRemark();
                    flushNarrative();
                    post(L"■ <i>interrupted</i>", AlertKind::None, line.end);
                    break;
                case Msg::TopicItemKind::Compaction:
                    if (verbose)
                    {
                        addNarrative(L"<i>the conversation was compacted</i>", line.end);
                    }
                    break;
                default:
                    break; // a recap, bookkeeping
                }
            }
        }
        if (turnAtRest)
        {
            // A session at rest waits in no dialog: a question still held is posted now (unless its dialog took it).
            settleQuestion(true);
            finalize(readTo);
            flushNarrative();
        }
        return out;
    }

    /// <summary>One post of a thread's history replay (§6.3): history entries packed up to the post limit, and the cursor it commits.</summary>
    struct HistoryChunk
    {
        /// <summary>Teams HTML ("" = nothing to post: only the commit, for turns that rendered nothing).</summary>
        std::wstring html;
        /// <summary>The newest turn end it holds (0 = none: the cursor stays).</summary>
        int64_t commitTo{ 0 };
    };

    /// <summary>
    /// Packs a history window's posts (Msg::PlanHistoryPosts, turn by turn) into Teams posts of at most `maxBytes` (§6.3):
    /// Telegram's per-message limit does not apply, so consecutive entries share a post, a blank line between them — a long
    /// session's history becomes a few dozen posts instead of hundreds. A post commits the newest turn end among its entries;
    /// one entry larger than the limit is a post of its own (the sender splits it, SplitTeamsHtml). Nothing in a history
    /// alerts.
    /// </summary>
    /// <param name="plan">The planned posts, in order.</param>
    /// <param name="maxBytes">The size limit of one post (UTF-8 bytes).</param>
    /// <returns>The chunks in order; a last chunk with no HTML carries a commit only.</returns>
    /// <exception cref="std::bad_alloc">If the chunks cannot be allocated.</exception>
    inline std::vector<HistoryChunk> PackHistoryPosts(const std::vector<Msg::HistoryPlanPost>& plan, size_t maxBytes = kTeamsPostMaxBytes)
    {
        constexpr std::wstring_view kSeparator = L"<br><br>";
        std::vector<HistoryChunk> out;
        HistoryChunk cur;
        size_t curBytes = 0;
        for (const Msg::HistoryPlanPost& p : plan)
        {
            const std::wstring html = TeamsHtmlFromTelegramHtml(p.post.html);
            if (!html.empty())
            {
                const size_t bytes = Utf8Length(html);
                if (!cur.html.empty() && curBytes + kSeparator.size() + bytes > maxBytes)
                {
                    out.push_back(std::move(cur));
                    cur = HistoryChunk{};
                    curBytes = 0;
                }
                if (!cur.html.empty())
                {
                    cur.html += kSeparator;
                    curBytes += kSeparator.size();
                }
                cur.html += html;
                curBytes += bytes;
            }
            if (p.commitTo > 0)
            {
                cur.commitTo = (std::max)(cur.commitTo, p.commitTo);
            }
        }
        if (!cur.html.empty() || cur.commitTo > 0)
        {
            out.push_back(std::move(cur));
        }
        return out;
    }

    /// <summary>
    /// Where a thread's history replay stops (§6.3): before the window's NEWEST turn, which the live mirror takes — its final
    /// reply, when the turn ended recently, then alerts like any other. Drops that turn's items from the window (a window
    /// that is the replay's last one) and returns its line start.
    /// </summary>
    /// <param name="w">The window (Msg::SplitHistoryWindow with `reachedEnd`), its `items` and `itemAt` cut in place.</param>
    /// <returns>The offset where the live mirror starts (the newest turn's first line); the window's `consumedTo` when it holds no
    /// turn start.</returns>
    inline int64_t CutNewestTurn(Msg::HistoryWindow& w)
    {
        for (size_t k = w.items.size(); k-- > 0;)
        {
            if (w.items[k].kind == Msg::TopicItemKind::Prompt && !w.items[k].midTurn && k < w.itemAt.size())
            {
                const int64_t at = w.itemAt[k];
                // Every item of that line and after it goes to the live mirror (a line can hold several items).
                size_t first = k;
                while (first > 0 && first - 1 < w.itemAt.size() && w.itemAt[first - 1] == at)
                {
                    --first;
                }
                w.items.resize(first);
                w.itemAt.resize(first);
                w.consumedTo = at;
                w.turnContinues = false;
                return at;
            }
        }
        return w.consumedTo;
    }

    // ===== 18. Inbound: the poll's pages, the owner's replies, prompts from Teams ===========================================

    /// <summary>
    /// The replies one page of a thread's read asks for (`replies?$top=`, newest first, §7.2): 50, the most Graph gives
    /// (TEAMS_CHANNEL.md §15.14). v1 asked for 20 and read one page, so a reply of the owner's under more than 20 newer
    /// replies was never seen (§15.1 #3).
    /// </summary>
    inline constexpr int kRepliesPerRead = 50;
    /// <summary>The most pages one read of a thread follows (§15.8): past 500 unseen replies the thread's floor moves up.</summary>
    inline constexpr int kMaxReplyPagesPerRead = 10;
    /// <summary>How many of a thread's newest replies its memory keeps by id (Thread::seen, §15.8).</summary>
    inline constexpr size_t kThreadSeenMax = 100;
    /// <summary>A prompt's status reactions are followed this long at most (a turn that never ends does not keep it forever).</summary>
    inline constexpr int64_t kPromptTrackMaxMs = 6LL * 3'600'000;
    /// <summary>A backlog offer waits this long for the owner's ✅ or ❌ (§7.4).</summary>
    inline constexpr int64_t kBacklogOfferMs = 2LL * 3'600'000;

    /// <summary>One page of the channel's delta (§7.1).</summary>
    struct DeltaPage
    {
        /// <summary>The roots that changed (a new or edited root, a new reply, a reaction on any of its messages).</summary>
        std::vector<InboundMessage> roots;
        /// <summary>The next page ("" = this is the last one).</summary>
        std::wstring nextLink;
        /// <summary>The link of the next poll (only on the last page).</summary>
        std::wstring deltaLink;
    };

    /// <summary>Reads one page of `GET …/messages/delta` (or of its links): the changed roots and the links.</summary>
    /// <param name="body">The answer's body.</param>
    /// <returns>The page (empty for a body that is not one).</returns>
    /// <exception cref="std::bad_alloc">If the page cannot be allocated.</exception>
    inline DeltaPage ParseDeltaPage(const json::Value& body)
    {
        DeltaPage page;
        if (body.type != json::Value::Type::Obj)
        {
            return page;
        }
        if (const json::Value* value = body.Find(L"value"); value && value->type == json::Value::Type::Arr)
        {
            for (const json::Value& m : value->arr)
            {
                InboundMessage msg = ParseInboundMessage(m);
                if (!msg.id.empty())
                {
                    page.roots.push_back(std::move(msg));
                }
            }
        }
        page.nextLink = body.StrAt(L"@odata.nextLink");
        page.deltaLink = body.StrAt(L"@odata.deltaLink");
        return page;
    }

    /// <summary>One page of a session thread's replies, as the paged read takes it (TEAMS_CHANNEL.md §15.8).</summary>
    struct ThreadPage
    {
        /// <summary>
        /// The page's replies that the thread has not seen and that are not under its floor, in the page's own order (newest
        /// first). Every kind is here — the owner's, Agentmaster's, a tool's, a deleted one: the caller classifies each and
        /// remembers all of them.
        /// </summary>
        std::vector<InboundMessage> unseen;
        /// <summary>
        /// The page met known ground: a reply the thread has seen, or one under its floor. No older page is needed. The rest
        /// of THIS page is still read, because Graph can list a reply after a newer one.
        /// </summary>
        bool reachedKnown{ false };
        /// <summary>The next, older page ("" = this is the last one).</summary>
        std::wstring nextLink;
    };

    /// <summary>
    /// Reads one page of `GET …/replies?$top=50` (newest first) against a thread's memory (§15.8): which replies are new to
    /// the thread, and whether the read must go on to an older page.
    /// </summary>
    /// <param name="body">The answer's body (`value`: the replies; `@odata.nextLink`: the older page).</param>
    /// <param name="seen">The thread's memory (Thread::seen).</param>
    /// <param name="floorMs">The thread's floor (Thread::floorMs): a reply written before it is never read.</param>
    /// <returns>The page (empty, with reachedKnown, for a body that is no page: the read must not go on from nothing).</returns>
    /// <exception cref="std::bad_alloc">If the page cannot be allocated.</exception>
    inline ThreadPage ReadThreadPage(const json::Value& body, const std::vector<SeenReply>& seen, int64_t floorMs)
    {
        ThreadPage page;
        const json::Value* value = body.type == json::Value::Type::Obj ? body.Find(L"value") : nullptr;
        if (!value || value->type != json::Value::Type::Arr)
        {
            page.reachedKnown = true;
            return page;
        }
        for (const json::Value& r : value->arr)
        {
            InboundMessage m = ParseInboundMessage(r);
            if (m.id.empty())
            {
                continue;
            }
            if (m.createdMs > 0 && m.createdMs < floorMs)
            {
                page.reachedKnown = true; // under the floor: this reply and every older page are behind the thread
                continue;
            }
            const bool known = std::any_of(seen.begin(), seen.end(), [&m](const SeenReply& s) { return s.id == m.id; });
            if (known)
            {
                page.reachedKnown = true;
                continue;
            }
            page.unseen.push_back(std::move(m));
        }
        page.nextLink = body.StrAt(L"@odata.nextLink");
        return page;
    }

    /// <summary>
    /// Every message of one page of a thread's replies, as Graph listed it (newest first), seen or not (§15.8). A reply's
    /// emoji come with the page, so a WATCHED reply among a thread's newest 50 needs no request of its own: the service
    /// reads the watched replies' emoji from the first page of the read it makes anyway.
    /// </summary>
    /// <param name="body">The answer's body (`value`: the replies).</param>
    /// <returns>The messages that have an id (empty for a body that is no page).</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<InboundMessage> MessagesOfPage(const json::Value& body)
    {
        std::vector<InboundMessage> out;
        const json::Value* value = body.type == json::Value::Type::Obj ? body.Find(L"value") : nullptr;
        if (!value || value->type != json::Value::Type::Arr)
        {
            return out;
        }
        out.reserve(value->arr.size());
        for (const json::Value& r : value->arr)
        {
            InboundMessage m = ParseInboundMessage(r);
            if (!m.id.empty())
            {
                out.push_back(std::move(m));
            }
        }
        return out;
    }

    /// <summary>
    /// Adds the replies of one read to a thread's memory (§15.8) and keeps the memory at kThreadSeenMax: the oldest entries
    /// go, and the floor rises to the oldest entry kept — so a reply that fell out of the memory is under the floor and can
    /// never read as new again.
    /// </summary>
    /// <param name="seen">The thread's memory (Thread::seen), oldest first; changed in place.</param>
    /// <param name="floorMs">The thread's floor (Thread::floorMs); raised when entries were dropped, never lowered.</param>
    /// <param name="read">The replies a read classified (any order; one whose id is in the memory already is skipped).</param>
    /// <exception cref="std::bad_alloc">If the memory cannot grow.</exception>
    inline void RememberSeen(std::vector<SeenReply>& seen, int64_t& floorMs, const std::vector<SeenReply>& read)
    {
        for (const SeenReply& r : read)
        {
            if (r.id.empty() || std::any_of(seen.begin(), seen.end(), [&r](const SeenReply& s) { return s.id == r.id; }))
            {
                continue;
            }
            seen.push_back(r);
        }
        // Oldest first by the time each was written; equal times keep the order they came in.
        std::stable_sort(seen.begin(), seen.end(), [](const SeenReply& a, const SeenReply& b) { return a.ms < b.ms; });
        if (seen.size() > kThreadSeenMax)
        {
            // The first entry kept. Replies written in the same millisecond stay together (the memory may then hold a few
            // more than kThreadSeenMax): the floor below is that millisecond, and a reply AT the floor is not behind it —
            // one of them dropped from the memory would read as new again. At most kThreadSeenMax more are kept this way,
            // so replies that all carry one time (none at all: 0) cannot make the memory grow without end.
            size_t keepFrom = seen.size() - kThreadSeenMax;
            const size_t leastKeepFrom = keepFrom > kThreadSeenMax ? keepFrom - kThreadSeenMax : 0;
            while (keepFrom > leastKeepFrom && seen[keepFrom - 1].ms == seen[keepFrom].ms)
            {
                --keepFrom;
            }
            seen.erase(seen.begin(), seen.begin() + static_cast<std::ptrdiff_t>(keepFrom));
            if (!seen.empty() && seen.front().ms > floorMs)
            {
                floorMs = seen.front().ms;
            }
        }
    }

    /// <summary>
    /// Notes a post of Agentmaster's own in a list of such posts (Thread::ownPosts for a session's thread; the service's
    /// run-long list for every other place), and keeps the list at `most`: the oldest entries go. The list is §15.2's
    /// fourth test — an id that is in it is Agentmaster's whatever its text starts with.
    /// </summary>
    /// <param name="ownPosts">The list (message id → when Graph wrote it, Unix ms); changed in place.</param>
    /// <param name="messageId">The post ("" = nothing is noted).</param>
    /// <param name="writtenMs">When Graph says it was written (Unix ms; 0 = not said).</param>
    /// <param name="most">The list's bound.</param>
    /// <exception cref="std::bad_alloc">If the list cannot grow.</exception>
    inline void NoteOwnPost(std::map<std::wstring, int64_t>& ownPosts, const std::wstring& messageId, int64_t writtenMs, size_t most = kThreadOwnPostsMax)
    {
        if (messageId.empty())
        {
            return;
        }
        ownPosts[messageId] = writtenMs;
        while (ownPosts.size() > most && !ownPosts.empty())
        {
            // The oldest by its time (the map is ordered by id, which says nothing): a list this long is rare, and short.
            const auto oldest = std::min_element(ownPosts.begin(), ownPosts.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
            ownPosts.erase(oldest);
        }
    }

    /// <summary>
    /// After a read of a thread: takes out of the thread's own-posts list (Thread::ownPosts) every post the read has met
    /// — it is in the thread's memory now (`seen`), which no read handles twice — and every post under the thread's floor,
    /// which no read reaches. What stays are the posts no read has met yet.
    /// </summary>
    /// <param name="ownPosts">The list (changed in place).</param>
    /// <param name="seen">The thread's memory after the read (Thread::seen).</param>
    /// <param name="floorMs">The thread's floor after the read (Thread::floorMs).</param>
    /// <returns>True when an entry was taken out.</returns>
    inline bool ForgetReadOwnPosts(std::map<std::wstring, int64_t>& ownPosts, const std::vector<SeenReply>& seen, int64_t floorMs) noexcept
    {
        bool changed = false;
        for (auto it = ownPosts.begin(); it != ownPosts.end();)
        {
            const std::wstring& id = it->first;
            const bool met = std::any_of(seen.begin(), seen.end(), [&id](const SeenReply& r) { return r.id == id; });
            // A post with no time (0) is never "under the floor": it stays until a read meets it, or the list's bound drops it.
            if (met || (it->second > 0 && it->second < floorMs))
            {
                it = ownPosts.erase(it);
                changed = true;
            }
            else
            {
                ++it;
            }
        }
        return changed;
    }

    /// <summary>
    /// The owner's NEW replies in a thread that keeps ONE time mark, oldest first (§7.2): from a `replies?$top=N` answer
    /// (newest first), the replies that are the owner's own words (ClassifyInbound: the owner's user, a plain message, no
    /// sign, no marker of another tool, not in Agentmaster's own list) and newer than the last one read. The Search thread
    /// and a new post's steps read this way; a session's thread reads by pages against its memory (ReadThreadPage).
    /// </summary>
    /// <param name="body">The answer's body (`value`: the replies).</param>
    /// <param name="ownerId">The owner.</param>
    /// <param name="ownPosts">Agentmaster's list of its own posts (the belt).</param>
    /// <param name="lastReplyMs">The newest reply already read (a time mark, Unix ms).</param>
    /// <param name="foreignMarkers">Other tools' markers (`teamsForeignMarkers`; "" = none).</param>
    /// <returns>The new replies, oldest first.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<InboundMessage> NewOwnerReplies(const json::Value& body, std::wstring_view ownerId, const std::map<std::wstring, int64_t>& ownPosts,
                                                       int64_t lastReplyMs, std::wstring_view foreignMarkers = {})
    {
        std::vector<InboundMessage> out;
        const json::Value* value = body.type == json::Value::Type::Obj ? body.Find(L"value") : nullptr;
        if (!value || value->type != json::Value::Type::Arr)
        {
            return out;
        }
        for (const json::Value& r : value->arr)
        {
            InboundMessage m = ParseInboundMessage(r);
            if (m.id.empty() || m.createdMs <= lastReplyMs)
            {
                continue;
            }
            if (ClassifyInbound(m, ownerId, ownPosts, foreignMarkers) != InboundKind::Owner)
            {
                continue;
            }
            out.push_back(std::move(m));
        }
        std::stable_sort(out.begin(), out.end(), [](const InboundMessage& a, const InboundMessage& b) { return a.createdMs < b.createdMs; });
        return out;
    }

    /// <summary>
    /// The status a prompt from Teams shows on the owner's reply (§2: 👀 → 👨‍💻 → 👌): 👀 while it waits in the queue (or was
    /// sent and not echoed yet), 👨‍💻 while the turn it started runs, 👌 when that turn is over, ⚠️ when it failed.
    /// </summary>
    /// <param name="s">The session (a FULL record: the queue's sent prompts are read — Get, not a lean snapshot).</param>
    /// <param name="promptId">The prompt.</param>
    /// <returns>The emoji, or "" when the queue no longer holds the prompt (the follow ends without a change).</returns>
    /// <exception cref="std::bad_alloc">If the emoji cannot be allocated.</exception>
    inline std::wstring PromptReactionFor(const SessionInfo& s, std::wstring_view promptId)
    {
        for (const QueuedPrompt& q : s.queue)
        {
            if (q.id != promptId)
            {
                continue;
            }
            switch (q.status)
            {
            case PromptStatus::Pending:
            case PromptStatus::Held:
                return std::wstring{ kEmojiSeen };
            case PromptStatus::Failed:
            case PromptStatus::Skipped:
                return std::wstring{ kEmojiWarn };
            case PromptStatus::Sent:
            default:
                if (!q.echoed)
                {
                    return std::wstring{ kEmojiSeen };
                }
                return (s.live && (s.state == SessionState::Running || s.state == SessionState::NeedsApproval)) ? std::wstring{ kEmojiWorking } :
                                                                                                                    std::wstring{ kEmojiDone };
            }
        }
        return {};
    }

    /// <summary>Is a status emoji the last one of a prompt's follow (👌 or ⚠️: nothing changes after it)?</summary>
    /// <param name="emoji">The emoji shown.</param>
    /// <returns>True for the final ones.</returns>
    inline bool IsFinalPromptReaction(std::wstring_view emoji)
    {
        return SameEmoji(emoji, kEmojiDone) || SameEmoji(emoji, kEmojiWarn);
    }

    /// <summary>
    /// How long a prompt from Teams must have waited before 👀 is put on the owner's reply (TEAMS_CHANNEL.md §15.10). A
    /// prompt that goes at once never shows it: its first emoji is 👨‍💻 when its turn starts, so its whole follow costs 3
    /// calls (set 👨‍💻, remove it, set 👌) where v1 made 5 (👀 set and removed first).
    /// </summary>
    inline constexpr int64_t kPromptSeenAfterMs = 5'000;

    /// <summary>
    /// The status emoji a prompt's follow puts on the owner's reply NOW (§15.10), from the one its queue entry asks for
    /// (PromptReactionFor): 👀 only once the prompt has waited longer than kPromptSeenAfterMs with nothing shown yet; every
    /// other emoji at once.
    /// </summary>
    /// <param name="wanted">PromptReactionFor's emoji.</param>
    /// <param name="shown">The emoji on the reply now ("" = none yet).</param>
    /// <param name="waitedMs">How long ago the prompt was queued.</param>
    /// <returns>The emoji the reply should show now; "" = nothing is set yet (the caller changes an emoji only when the
    /// answer is not empty and differs from `shown`).</returns>
    /// <exception cref="std::bad_alloc">If the emoji cannot be allocated.</exception>
    inline std::wstring PromptStatusToShow(std::wstring_view wanted, std::wstring_view shown, int64_t waitedMs)
    {
        if (shown.empty() && waitedMs <= kPromptSeenAfterMs && SameEmoji(wanted, kEmojiSeen))
        {
            return {};
        }
        return std::wstring{ wanted };
    }

    /// <summary>
    /// The answer to a reply of the owner's that was old when it was first read (§7.4, §15.9, Telegram's backlog rule:
    /// AgeVerdict::Offer): it is not run; it is offered, quoted, to send now (✅) or drop (❌). The service watches the answer
    /// (MessageKind::Backlog). Why it is old is not said, because the connector cannot know it: Agentmaster was closed, the
    /// PC slept, or the sign-in that reads the channel was lost.
    /// </summary>
    /// <param name="text">The reply's text.</param>
    /// <param name="ageWord">How old it is ("2 h"), as the owner reads it.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring BacklogOfferHtml(std::wstring_view text, std::wstring_view ageWord)
    {
        return L"\U0001F4E5 <b>Written " + Msg::TgEscapeHtml(ageWord) + L" ago</b>, so it was not sent by itself: “" + Msg::TgEscapeHtml(Msg::TgFirstLine(text, 160)) +
               L"” — react " + std::wstring{ kEmojiYes } + L" to send it now, " + std::wstring{ kEmojiNo } + L" to drop it.";
    }

    /// <summary>
    /// The answer to a NEW POST of the owner's that was old when it was first read (§15.9, AgeVerdict::Offer): no session
    /// is opened for it by itself; ✅ on this answer opens one (the folder step follows), ❌ leaves the post as it is. The
    /// service watches the answer (MessageKind::Backlog with no session).
    /// </summary>
    /// <param name="ageWord">How old the post is ("2 h"), as the owner reads it.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring NewPostOfferHtml(std::wstring_view ageWord)
    {
        return L"\U0001F4E5 <b>This post was written " + Msg::TgEscapeHtml(ageWord) + L" ago</b>, so no session was opened for it by itself — react " +
               std::wstring{ kEmojiYes } + L" to open one now, " + std::wstring{ kEmojiNo } + L" to leave it.";
    }

    /// <summary>
    /// The notice of a thread's read that met more new replies than it follows (§15.8: kMaxReplyPagesPerRead pages of
    /// kRepliesPerRead): the older ones were not read, and are never read later (the thread's floor moved above them).
    /// </summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the notice cannot be allocated.</exception>
    inline std::wstring ThreadReadCutNoticeHtml()
    {
        return L"<i>More than " + std::to_wstring(kRepliesPerRead * kMaxReplyPagesPerRead) +
               L" replies were new in this thread. The older ones were not read: write again what you still want done.</i>";
    }

    /// <summary>The answer to a Claude Code command that cannot be sent from Teams (Msg::ParseRemoteCommand's refusals, §7.5).</summary>
    /// <param name="cmd">The command.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring RefusedCommandHtml(const Msg::RemoteCommand& cmd)
    {
        const std::wstring name = L"<code>/" + Msg::TgEscapeHtml(cmd.name) + L"</code>";
        if (cmd.kind == Msg::RemoteKind::RefusedLeavesTab)
        {
            return name + L" would take the conversation out of its tab: not sent.";
        }
        return name + L" runs at the PC only (it leaves nothing in the conversation): not sent.";
    }

    /// <summary>The commands a session's thread reads (§7.5), for /help and for a command Teams does not run yet.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TeamsCommandsHelpHtml()
    {
        return L"<b>In a session's thread</b><br>"
               L"a plain reply: queued, sent when the session is ready (next before the runner's own prompts)<br>"
               L"<code>/steer &lt;words&gt;</code>: send the words now, into a running turn too<br>"
               L"<code>/enter</code>: press Enter on the prompt waiting in the box<br>"
               L"<code>/interrupt</code>: one Esc (stops the running turn)<br>"
               L"<code>/deactivate</code>: park the tab<br>"
               L"<code>/status</code>: Claude Code's status, account and plan usage<br>"
               L"<code>/queue</code>: what waits in the queue (on a waiting reply of yours: \u274C takes it out, \u26A1 sends it now, \u23EB moves it first; "
               L"an edit changes its words, deleting it takes it out)<br>"
               L"<code>/screen</code>: the terminal's screen as a picture<br>"
               L"<code>/allscreen [level] [diffs] [last]</code>: the whole conversation as pictures (drawn from the transcript)<br>"
               L"<code>/forksession [model]</code>: fork the session into a new tab (it may ask interrupted or uninterrupted first)<br>"
               L"<code>/newsession [model]</code>: a new session in this session's folder (its own thread comes up)<br>"
               L"<code>/btw &lt;question&gt;</code>: a side question about the session, answered here while it works (no tools, nothing added to "
               L"the conversation); <code>/btw clear</code> starts the side thread over<br>"
               L"<code>/note</code>: the session's note (<code>/note &lt;text&gt;</code> writes it, <code>/note + &lt;text&gt;</code> adds a line, "
               L"<code>/note -</code> removes it); the card shows it under the title<br>"
               L"<code>/retitle [wish]</code>: a new title written by AI from the conversation (words after it steer the title)<br>"
               L"<code>/cc /command</code>: send a Claude Code command whose name is also Agentmaster's<br>"
               L"The card's emoji do the same (the legend post lists them).<br>"
               L"<b>In the channel</b>: a NEW post opens a session in a folder you pick; its words are the first prompt.";
    }

    // ----- A reply that waits in the queue (TEAMS_CHANNEL.md §15.9; M15) -----
    //
    // The owner's reply is a prompt that waits until its session is ready. While it waits, the owner can change their
    // mind in the Teams client: edit the reply (the prompt takes the new words), delete it (the prompt leaves the queue),
    // or set an emoji on it (❌ take it out, ⚡ send it now, ⏫ move it first). The reply is looked at when its thread is
    // read, and once more right before the prompt is sent (the scheduler's check).

    /// <summary>What a look at the owner's reply changes for the prompt that still waits (DecideWaitingReply).</summary>
    enum class WaitingReplyVerdict
    {
        /// <summary>Nothing: the reply stands as it was queued.</summary>
        Keep,
        /// <summary>The owner edited it: the prompt takes the new words (WaitingReplyDecision::text).</summary>
        Replace,
        /// <summary>The owner edited it into something that cannot wait in a queue (a command): the prompt keeps its words, and the owner hears why.</summary>
        Refuse,
        /// <summary>The owner deleted it: the prompt leaves the queue.</summary>
        Remove
    };

    /// <summary>A look at a waiting reply, as DecideWaitingReply read it.</summary>
    struct WaitingReplyDecision
    {
        /// <summary>What changes.</summary>
        WaitingReplyVerdict verdict{ WaitingReplyVerdict::Keep };
        /// <summary>Replace: the words as they go to the session (an edit into "/cc /x" gives "/x").</summary>
        std::wstring text;
        /// <summary>Refuse: why, as Teams HTML.</summary>
        std::wstring refusalHtml;
    };

    /// <summary>
    /// Reads the owner's reply again while its prompt waits. A deleted reply takes the prompt out. A reply that Graph marks
    /// as EDITED (lastEditedDateTime) is read like a typed reply — the Telegram bot's own rule (Msg::DecideQueuedEdit): new
    /// words replace the prompt's; an edit into a command that would be refused when typed, or into one of Agentmaster's
    /// own commands, is refused and the prompt keeps its words. A reply that was never edited is kept whatever its body
    /// reads as now: only the edit mark makes a change of words an edit.
    /// </summary>
    /// <param name="promptText">The prompt's words as they wait in the queue.</param>
    /// <param name="reply">The owner's reply as Graph has it now.</param>
    /// <returns>The decision.</returns>
    /// <exception cref="std::bad_alloc">If the words or the reason cannot be allocated.</exception>
    inline WaitingReplyDecision DecideWaitingReply(std::wstring_view promptText, const InboundMessage& reply)
    {
        WaitingReplyDecision d;
        if (reply.deleted)
        {
            d.verdict = WaitingReplyVerdict::Remove;
            return d;
        }
        const std::wstring text = detail::Trim(reply.text);
        if (reply.editedMs <= 0 || text.empty())
        {
            return d; // never edited; or edited into a picture alone, which has no words to send: the prompt stands
        }
        const Msg::QueuedEditDecision edit = Msg::DecideQueuedEdit(Msg::ParseRemoteCommand(text));
        if (edit.outcome == Msg::QueuedEditOutcome::RefuseEmpty)
        {
            return d;
        }
        if (edit.outcome != Msg::QueuedEditOutcome::Replace)
        {
            d.verdict = WaitingReplyVerdict::Refuse;
            d.refusalHtml = TeamsHtmlFromTelegramHtml(Msg::QueuedEditRefusalHtml(edit));
            return d;
        }
        const std::wstring words = edit.text.empty() ? text : edit.text;
        if (words == promptText)
        {
            return d; // the words that wait already (this edit was taken at an earlier look)
        }
        d.verdict = WaitingReplyVerdict::Replace;
        d.text = words;
        return d;
    }

    /// <summary>Gives a waiting prompt new words (the owner edited its reply). Only a prompt that still waits is changed.</summary>
    /// <param name="queue">The session's queue (changed in place).</param>
    /// <param name="promptId">The prompt.</param>
    /// <param name="text">The new words.</param>
    /// <returns>True when the prompt waited and has the words now.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be stored.</exception>
    inline bool ReplaceWaitingPromptText(std::vector<QueuedPrompt>& queue, std::wstring_view promptId, const std::wstring& text)
    {
        for (QueuedPrompt& q : queue)
        {
            if (q.id == promptId && q.status == PromptStatus::Pending)
            {
                q.text = text;
                q.label = Msg::TgFirstLine(text, 56); // the label _queueTeamsPrompt gives a prompt
                return true;
            }
        }
        return false;
    }

    /// <summary>Takes a waiting prompt out of a queue and hands back its words (⚡ sends them now; a deleted reply drops them).</summary>
    /// <param name="queue">The session's queue (changed in place).</param>
    /// <param name="promptId">The prompt.</param>
    /// <returns>The prompt's words; nothing when it no longer waits (it was sent, or is gone).</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be copied.</exception>
    inline std::optional<std::wstring> TakeWaitingPrompt(std::vector<QueuedPrompt>& queue, std::wstring_view promptId)
    {
        const auto it = std::find_if(queue.begin(), queue.end(), [promptId](const QueuedPrompt& q) { return q.id == promptId && q.status == PromptStatus::Pending; });
        if (it == queue.end())
        {
            return std::nullopt;
        }
        std::wstring text = it->text;
        queue.erase(it);
        return text;
    }

    /// <summary>
    /// Moves a waiting prompt to the first waiting place of its queue (⏫): where a steer that waits is put
    /// (Msg::SteerInsertIndex), before every other prompt that waits, the runner's own included.
    /// </summary>
    /// <param name="queue">The session's queue (changed in place).</param>
    /// <param name="promptId">The prompt.</param>
    /// <returns>True when the prompt waited (it is first now, also when it was first already).</returns>
    /// <exception cref="std::bad_alloc">If the prompt cannot be moved.</exception>
    inline bool MoveWaitingPromptFirst(std::vector<QueuedPrompt>& queue, std::wstring_view promptId)
    {
        const auto it = std::find_if(queue.begin(), queue.end(), [promptId](const QueuedPrompt& q) { return q.id == promptId && q.status == PromptStatus::Pending; });
        if (it == queue.end())
        {
            return false;
        }
        QueuedPrompt moved = std::move(*it);
        queue.erase(it);
        queue.insert(queue.begin() + static_cast<std::ptrdiff_t>(Msg::SteerInsertIndex(queue)), std::move(moved));
        return true;
    }

    /// <summary>The most prompts `/queue` lists (a queue of hundreds of planned prompts would pass a post's size).</summary>
    inline constexpr size_t kQueueListMax = 20;

    /// <summary>
    /// The answer to `/queue` (§15.9): the prompts that wait, in the order they go, each with its first line and where it
    /// came from (a reply in Teams, a message in Telegram, the runner's own plan), then what the owner can do with a
    /// waiting reply of their own.
    /// </summary>
    /// <param name="s">The session (a FULL record: the queue is read).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring QueueListHtml(const SessionInfo& s)
    {
        std::wstring lines;
        size_t waiting = 0;
        for (const QueuedPrompt& q : s.queue)
        {
            if (q.status != PromptStatus::Pending && q.status != PromptStatus::Held)
            {
                continue;
            }
            ++waiting;
            if (waiting > kQueueListMax)
            {
                continue;
            }
            const wchar_t* from = q.remoteSource.rfind(L"teams:", 0) == 0 ? L"from Teams" : (q.remoteSource.rfind(L"telegram:", 0) == 0 ? L"from Telegram" : L"the runner's own");
            lines += L"<br><b>" + std::to_wstring(waiting) + L".</b> " + Msg::TgEscapeHtml(Msg::TgFirstLine(q.text, 100)) + L" \x00B7 <i>" + from + L"</i>";
        }
        if (waiting == 0)
        {
            return L"\U0001F4CB <i>Nothing waits in this session's queue.</i>";
        }
        std::wstring h = L"\U0001F4CB <b>Queue</b>: " + std::to_wstring(waiting) + (waiting == 1 ? L" prompt waits" : L" prompts wait") + lines;
        if (waiting > kQueueListMax)
        {
            h += L"<br><i>\x2026 and " + std::to_wstring(waiting - kQueueListMax) + L" more.</i>";
        }
        h += L"<br><i>On a waiting reply of yours: " + std::wstring{ kEmojiNo } + L" takes it out, " + std::wstring{ kEmojiSendNow } + L" sends it now, " +
             std::wstring{ kEmojiMoveFirst } + L" moves it first; an edit changes its words, and deleting it takes it out.</i>";
        return h;
    }

    /// <summary>The answer when an edit of a waiting reply gave its prompt new words.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring WaitingReplyEditedHtml()
    {
        return L"<i>Edited: the queued prompt has your new words.</i>";
    }

    /// <summary>The answer when a waiting reply was deleted and its prompt left the queue.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring WaitingReplyDeletedHtml()
    {
        return L"<i>A waiting reply was deleted: its prompt is out of the queue.</i>";
    }

    /// <summary>The answer to ⏫ on a waiting reply.</summary>
    /// <param name="moved">The prompt waited and is first now.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring MovedFirstHtml(bool moved)
    {
        return moved ? std::wstring{ L"\x23EB <i>Moved first: it goes next.</i>" } : std::wstring{ L"<i>It was sent already (or is no longer queued).</i>" };
    }

    /// <summary>The start of QueuedPrompt::remoteSource for a prompt that came from Teams ("teams:&lt;reply or root id&gt;"): what the scheduler's check is installed under.</summary>
    inline constexpr std::wstring_view kTeamsSourcePrefix = L"teams:";
    /// <summary>How long the scheduler's check before a send may wait for Graph (ms): the scheduler's one worker serves every session.</summary>
    inline constexpr uint32_t kPreSendCheckTimeoutMs = 5000;
    /// <summary>How long a reply that the check found as it was queued counts as checked (ms): a send that was declined and is tried again costs no second read.</summary>
    inline constexpr int64_t kPreSendCheckReuseMs = 15'000;

    /// <summary>How long a post Agentmaster sent is remembered by its fingerprint (PostFingerprint).</summary>
    inline constexpr int64_t kOwnPostFingerprintMs = 10LL * 60 * 1000;

    /// <summary>
    /// A post's FINGERPRINT (§7.2): an FNV-1a hash of its plain text's ASCII letters and digits, lowercased — nothing else. Both
    /// Agentmaster and the owner write as the owner, and the poll can read a post of Agentmaster's own BEFORE the send's answer
    /// has journaled its id; read as the owner's, Claude's reply would come back as a prompt. So every post is fingerprinted
    /// when it is queued, and a reply whose fingerprint matches one of the thread's recent posts is Agentmaster's. Only letters
    /// and digits count, because Teams rewrites what it stores (emoji become &lt;emoji&gt; elements, spacing and tags change).
    /// </summary>
    /// <param name="plainText">The post's plain text (PlainTextFromTeamsHtml of what was sent, or of what was read).</param>
    /// <returns>The fingerprint; 0 when the text holds no letter or digit (such a post is never matched).</returns>
    inline uint64_t PostFingerprint(std::wstring_view plainText) noexcept
    {
        uint64_t h = 14695981039346656037ull;
        bool any = false;
        for (const wchar_t c : plainText)
        {
            wchar_t x = c;
            if (x >= L'A' && x <= L'Z')
            {
                x = static_cast<wchar_t>(x - L'A' + L'a');
            }
            else if (!((x >= L'a' && x <= L'z') || (x >= L'0' && x <= L'9')))
            {
                continue;
            }
            h ^= static_cast<uint16_t>(x);
            h *= 1099511628211ull;
            any = true;
        }
        return any ? h : 0;
    }

    /// <summary>
    /// The fingerprint of a queued post, from its JSON as it is sent (BuildPostJson and BuildImagePostJson put the signed
    /// HTML in `body.content`): what a read of the channel is compared with when the send got no answer (FindSentPost).
    /// </summary>
    /// <param name="postJson">The post's JSON body.</param>
    /// <returns>The fingerprint; 0 when the JSON is no post or its text holds no letter or digit.</returns>
    /// <exception cref="std::bad_alloc">If the plain text cannot be allocated.</exception>
    inline uint64_t PostFingerprintOfBody(const json::Value& postJson)
    {
        const json::Value* body = postJson.type == json::Value::Type::Obj ? postJson.Find(L"body") : nullptr;
        return body ? PostFingerprint(PlainTextFromTeamsHtml(body->StrAt(L"content"))) : 0;
    }

    /// <summary>
    /// How far before a send's start a message may have been written and still be that send's post (FindSentPost): Graph's
    /// clock is taken from the Date header of its answers, which counts whole seconds, and an answer takes a moment to
    /// arrive.
    /// </summary>
    inline constexpr int64_t kSentPostSlackMs = 5'000;

    /// <summary>
    /// Finds, on one page of messages, the post of a send that got NO ANSWER (TEAMS_CHANNEL.md §15.10): a timeout, a
    /// sleep of the PC or a gateway's error says nothing about whether Graph stored the post, and a post sent a second
    /// time is a second message in the channel. So before the next try the place the post goes to is read — a thread's
    /// newest replies, or the channel's newest roots — and a message there is the post when ALL of this holds: it is the
    /// owner's plain message (every post of Agentmaster's is, to Graph) of the same kind (a reply, or a root); its text
    /// starts with a sign; it was written after the send's FIRST try began, by Graph's clock (kSentPostSlackMs before it at
    /// the earliest); its text has the post's fingerprint; and its id is not one of the posts whose own answers came.
    /// </summary>
    /// <remarks>
    /// The last test keeps two posts with the same words apart (two equal answers a few seconds apart): the first one's
    /// answer came in this run, so its id is known, and it is never taken for the second. Of several messages that fit,
    /// the OLDEST is the post (the first try made it). A post whose text holds no letter or digit has no fingerprint and is
    /// never found: it is sent again, as every post was before this rule.
    /// </remarks>
    /// <param name="pageBody">The page read: `…/messages/{root}/replies?$top=50` for a reply, `…/messages?$top=50` for a root.</param>
    /// <param name="ownerId">The owner's object id ("" = not known: nothing is found).</param>
    /// <param name="fingerprint">PostFingerprintOfBody of the queued post (0 = none: nothing is found).</param>
    /// <param name="sendBeganMs">Graph's time when the send's first try began (Unix ms).</param>
    /// <param name="answeredPostIds">The posts whose OWN answers came in this run, by message id (TeamsService::_answeredPostMs).
    /// ⚠ Not a list of every post that is KNOWN as Agentmaster's (Thread::ownPosts, the service's run-long list): a read of
    /// the channel can put this very post into such a list by its fingerprint before the look runs, and the look must still
    /// find it.</param>
    /// <param name="wantRoot">The queued post is a root (true) or a reply (false).</param>
    /// <returns>The message's JSON inside `pageBody` — the answer the send would have got —, or null when the post is not
    /// on the page.</returns>
    /// <exception cref="std::bad_alloc">If a message cannot be read into memory.</exception>
    inline const json::Value* FindSentPost(const json::Value& pageBody, std::wstring_view ownerId, uint64_t fingerprint, int64_t sendBeganMs,
                                           const std::map<std::wstring, int64_t>& answeredPostIds, bool wantRoot)
    {
        if (fingerprint == 0 || ownerId.empty())
        {
            return nullptr;
        }
        const json::Value* value = pageBody.type == json::Value::Type::Obj ? pageBody.Find(L"value") : nullptr;
        if (!value || value->type != json::Value::Type::Arr)
        {
            return nullptr;
        }
        const json::Value* found = nullptr;
        int64_t foundMs = 0;
        for (const json::Value& v : value->arr)
        {
            const InboundMessage m = ParseInboundMessage(v);
            if (m.id.empty() || m.deleted || m.messageType != L"message" || m.fromUserId != ownerId || m.replyToId.empty() != wantRoot)
            {
                continue;
            }
            // A message with no time (0) cannot be shown to be younger than the send, so it is never the post.
            if (m.createdMs < sendBeganMs - kSentPostSlackMs || !StartsWithSign(m.text) || answeredPostIds.find(m.id) != answeredPostIds.end())
            {
                continue;
            }
            if (PostFingerprint(m.text) != fingerprint)
            {
                continue;
            }
            if (!found || m.createdMs < foundMs)
            {
                found = &v;
                foundMs = m.createdMs;
            }
        }
        return found;
    }

    /// <summary>A span the owner reads ("45 s", "12 min", "3 h", "2 d"): how old a backlog reply is.</summary>
    /// <param name="ms">The span (ms).</param>
    /// <returns>The words.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline std::wstring SpanWord(int64_t ms)
    {
        const int64_t s = ms < 0 ? 0 : ms / 1000;
        if (s < 60)
        {
            return std::to_wstring(s) + L" s";
        }
        if (s < 3600)
        {
            return std::to_wstring(s / 60) + L" min";
        }
        if (s < 86'400)
        {
            return std::to_wstring(s / 3600) + L" h";
        }
        return std::to_wstring(s / 86'400) + L" d";
    }

    // ===== 19. Emoji actions: confirms, the screen's text, what is not here yet =============================================

    /// <summary>How long a confirm waits for its ✅ (§8).</summary>
    inline constexpr int64_t kConfirmWindowMs = 60'000;
    /// <summary>The most characters of a screen's text posted (its END is kept: the box and the newest lines are there).</summary>
    inline constexpr size_t kScreenTextMaxChars = 40'000;

    /// <summary>
    /// The confirm a restart (always) or a park during a turn asks (§8, ActionNeedsConfirm): what it ends, and "react ✅
    /// within 60 s". The service watches it (MessageKind::Confirm) and acts on the owner's ✅.
    /// </summary>
    /// <param name="a">Action::Restart or Action::Park.</param>
    /// <param name="title">The session's title ("" = "this session").</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring ConfirmPostHtml(Action a, std::wstring_view title)
    {
        const std::wstring name = Msg::TgEscapeHtml(Msg::TgOneLineTitle(title.empty() ? std::wstring_view{ L"this session" } : title));
        if (a == Action::Restart)
        {
            return std::wstring{ kEmojiRestart } + L" <b>Restart " + name + L"?</b> Its claude ends and starts again (the conversation goes on). React " +
                   std::wstring{ kEmojiYes } + L" within 60 s.";
        }
        return std::wstring{ kEmojiPark } + L" <b>Park " + name + L" now?</b> A turn is running: parking cuts it off. React " + std::wstring{ kEmojiYes } +
               L" within 60 s.";
    }

    /// <summary>The word a confirm's watch carries (Watched::payload) for its action.</summary>
    /// <param name="a">The action.</param>
    /// <returns>"restart", "park", or "" for an action that is never confirmed.</returns>
    inline const wchar_t* ConfirmWord(Action a) noexcept
    {
        return a == Action::Restart ? L"restart" : (a == Action::Park ? L"park" : L"");
    }

    /// <summary>ConfirmWord's inverse.</summary>
    /// <param name="w">The word.</param>
    /// <returns>The action; Action::None for any other word.</returns>
    inline Action ConfirmActionFromWord(std::wstring_view w) noexcept
    {
        if (w == L"restart")
        {
            return Action::Restart;
        }
        if (w == L"park")
        {
            return Action::Park;
        }
        return Action::None;
    }

    /// <summary>
    /// The terminal's visible text as a post (🖼️ until the picture comes, §8): a code block of the text, trailing blank lines
    /// dropped, its END kept past kScreenTextMaxChars (never starting on half a surrogate pair).
    /// </summary>
    /// <param name="text">The window's answer to the "screen" action.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring ScreenTextPostHtml(std::wstring_view text)
    {
        std::wstring t{ text };
        while (!t.empty() && (t.back() == L'\n' || t.back() == L'\r' || t.back() == L' '))
        {
            t.pop_back();
        }
        if (t.size() > kScreenTextMaxChars)
        {
            t = t.substr(t.size() - kScreenTextMaxChars);
            if (!t.empty() && t.front() >= 0xDC00 && t.front() <= 0xDFFF)
            {
                t.erase(0, 1);
            }
        }
        if (t.empty())
        {
            return L"<i>The screen is empty.</i>";
        }
        return L"<b>\U0001F5A5 Screen</b><pre>" + Msg::TgEscapeHtml(t) + L"</pre>";
    }

    /// <summary>The answer for an emoji whose action this build does not run from Teams yet (§8).</summary>
    /// <param name="a">The action.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring NotYetHtml(Action a)
    {
        return L"<i>" + std::wstring{ ActionWord(a) } + L" from Teams comes with a later update: use the PC (or the Telegram bot) for it now.</i>";
    }

    /// <summary>
    /// The answer to the card's ↩️ (the raw Enter key, §15.9) for a tab that waits at the conversation hold's gate
    /// (OBSERVER.md §22): nothing was pressed, and why. It points to the hold's own notice in the thread, whose ▶️ is the
    /// way to start the tab anyway (§15.12, HoldNoticeHtml).
    /// </summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring EnterKeyHeldHtml()
    {
        return L"<i>Nothing was pressed: its tab waits while another claude runs this conversation, and an Enter there would "
               L"start a second claude on it. React " +
               std::wstring{ kEmojiStart } + L" on the notice that its tab waits if you want that.</i>";
    }

    /// <summary>The answer to a second ↩️ within Msg::kRemoteEnterKeyGapMs of the last one (§15.9): a double press stays ONE key.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring EnterKeyRepeatedHtml()
    {
        return L"<i>An Enter went a moment ago. One goes per 3 s, so that a double press never goes into what the first one "
               L"opened: react again in a moment if you meant a second one.</i>";
    }

    /// <summary>The answer when NO window answered a ↩️ (no window hosts the tab, or its UI thread did not get to it): worded so that it is true either way.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring EnterKeyUnansweredHtml()
    {
        return L"<i>No window answered for its tab (it is closing, or the PC is busy): the Enter may not have been pressed.</i>";
    }

    /// <summary>
    /// What the owner is told about the card's ↩️, the RAW Enter key (§15.9; the Telegram card's ⏎, MESSAGING.md §21.61, in
    /// this channel's words). A pressed key says what it MET — the hosting window's read right before it — because the
    /// owner cannot see the PC's screen: a prompt it submitted, a dialog whose highlighted choice it took, an empty box.
    /// It claims nothing about what Claude Code did with the key beyond what the key does at the PC; a refusal claims no
    /// press.
    /// </summary>
    /// <param name="a">The window's answer (Msg::ParseRemoteEnterKeyReply), or the service's own early verdict.</param>
    /// <param name="stateAtPress">The session's state when the owner pressed: a prompt submitted into a RUNNING turn is taken in at the turn's next step.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring EnterKeyOutcomeHtml(const Msg::RemoteEnterKeyAnswer& a, SessionState stateAtPress)
    {
        const std::wstring enter{ kEmojiEnter };
        switch (a.result)
        {
        case Msg::RemoteEnterKeyResult::Pressed:
        {
            // «the prompt's or the option's first line», cut (Msg::RemoteEnterKeyQuote): the owner's or Claude's text, so escaped.
            const std::wstring quoted = Msg::TgEscapeHtml(Msg::RemoteEnterKeyQuote(a.detail));
            switch (a.screen)
            {
            case Msg::RemoteEnterKeyScreen::Prompt:
                return enter + L" Enter pressed on the prompt in its box" + (quoted.empty() ? std::wstring{} : L": " + quoted) +
                       (stateAtPress == SessionState::Running ? std::wstring{ L". A turn was running, so Claude Code takes it in at its next step." } : std::wstring{ L"." });
            case Msg::RemoteEnterKeyScreen::Menu:
                return enter + L" Enter pressed into the menu or dialog on its screen: as at the PC, it takes " +
                       (quoted.empty() ? std::wstring{ L"the choice it highlights." } : L"the highlighted choice " + quoted + L".");
            case Msg::RemoteEnterKeyScreen::Empty:
                return enter + L" Enter pressed. Its input box held no typed prompt.";
            case Msg::RemoteEnterKeyScreen::NoBox:
                return enter + L" Enter pressed. Its screen showed no input box (a dialog over it, or claude still drawing), so the key went to what was there.";
            case Msg::RemoteEnterKeyScreen::Unknown:
            default:
                return enter + L" Enter pressed. Its screen could not be read first, so what the key met is not known: " + std::wstring{ kEmojiScreen } +
                       L" on the card shows the screen now.";
            }
        }
        case Msg::RemoteEnterKeyResult::NotRunning:
            return L"<i>Its claude is not running (a parked tab, or claude exited), so there is nothing to press Enter into.</i>";
        case Msg::RemoteEnterKeyResult::NotClaude:
            return L"<i>Enter goes to Claude Code sessions only: Agentmaster types nothing into a Codex session.</i>";
        case Msg::RemoteEnterKeyResult::Busy:
            return L"<i>A prompt is being typed into its input box right now: react " + enter + L" again in a few seconds.</i>";
        case Msg::RemoteEnterKeyResult::Held:
            return EnterKeyHeldHtml();
        case Msg::RemoteEnterKeyResult::Failed:
        default:
            return L"<i>The Enter could not be written (no input is bound to the session): hooks.log says why.</i>";
        }
    }

    // ===== 20. Pictures in a post ===========================================================================================

    /// <summary>
    /// The largest picture one post carries (its PNG bytes): the post is one JSON request, the picture in it as Base64 (4/3 of
    /// its size), and Graph refuses a request past ~4 MB.
    /// </summary>
    inline constexpr size_t kImagePostMaxBytes = 2'800'000;

    /// <summary>Standard Base64 (RFC 4648 §4, with padding): a picture's bytes in a post's `hostedContents`.</summary>
    /// <param name="bytes">The bytes.</param>
    /// <returns>The text ("" for no bytes).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::string Base64Encode(std::string_view bytes)
    {
        static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve((bytes.size() + 2) / 3 * 4);
        size_t i = 0;
        for (; i + 3 <= bytes.size(); i += 3)
        {
            const uint32_t v = (static_cast<uint32_t>(static_cast<unsigned char>(bytes[i])) << 16) |
                               (static_cast<uint32_t>(static_cast<unsigned char>(bytes[i + 1])) << 8) | static_cast<unsigned char>(bytes[i + 2]);
            out.push_back(kAlphabet[(v >> 18) & 0x3F]);
            out.push_back(kAlphabet[(v >> 12) & 0x3F]);
            out.push_back(kAlphabet[(v >> 6) & 0x3F]);
            out.push_back(kAlphabet[v & 0x3F]);
        }
        const size_t rest = bytes.size() - i;
        if (rest > 0)
        {
            uint32_t v = static_cast<uint32_t>(static_cast<unsigned char>(bytes[i])) << 16;
            if (rest == 2)
            {
                v |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[i + 1])) << 8;
            }
            out.push_back(kAlphabet[(v >> 18) & 0x3F]);
            out.push_back(kAlphabet[(v >> 12) & 0x3F]);
            out.push_back(rest == 2 ? kAlphabet[(v >> 6) & 0x3F] : '=');
            out.push_back('=');
        }
        return out;
    }

    /// <summary>
    /// A reply that shows a PNG inline (§8's 🖼️, M6's whole conversation): the caption, then the picture as the post's own
    /// hosted content (`<img src="../hostedContents/1/$value">` and a `hostedContents` entry with temporary id 1 — measured to
    /// work, TEAMS.md §15.1). The caller keeps the PNG under kImagePostMaxBytes.
    /// </summary>
    /// <param name="captionHtml">The caption (Teams HTML; "" = none).</param>
    /// <param name="png">The picture's bytes.</param>
    /// <param name="alert">
    /// Why the post alerts the owner (None = silent, the default): the approval notice with the screen is a NeedsYou
    /// alert (TEAMS_CHANNEL.md §15.12). An alert adds the owner's @mention after the caption — and `importance: high` for
    /// NeedsYou —, exactly as BuildPostJson does for a post of words.
    /// </param>
    /// <param name="owner">The owner (an alert without an owner id stays silent).</param>
    /// <returns>The post's JSON body.</returns>
    /// <exception cref="std::bad_alloc">If the body cannot be allocated.</exception>
    inline json::Value BuildImagePostJson(std::wstring_view captionHtml, std::string_view png, AlertKind alert = AlertKind::None, const Owner& owner = {})
    {
        // The body is signed like every post (TEAMS_CHANNEL.md §15.2): a caption without a sign gets Agentmaster's, and a
        // picture with no caption is the sign alone above the picture — it is never read back as the owner's reply.
        std::wstring content = captionHtml.empty() ? std::wstring{ kSignAgentmaster } : SignedPostHtml(captionHtml);
        json::Value post = json::Value::MkObj();
        if (alert != AlertKind::None && !owner.id.empty())
        {
            // The @mention is what notifies (TEAMS.md §15.1 #11): the `<at>` in the body and its `mentions` entry must name
            // the same text. Before the picture, so the caption's line carries the owner's name.
            if (alert == AlertKind::NeedsYou)
            {
                post.Set(L"importance", json::Value::MkStr(L"high"));
            }
            const std::wstring name = owner.name.empty() ? std::wstring{ L"you" } : owner.name;
            content += L"<br><at id=\"0\">";
            content += Msg::TgEscapeHtml(name);
            content += L"</at>";
            json::Value user = json::Value::MkObj();
            user.Set(L"id", json::Value::MkStr(owner.id));
            user.Set(L"displayName", json::Value::MkStr(name));
            user.Set(L"userIdentityType", json::Value::MkStr(L"aadUser"));
            json::Value mentioned = json::Value::MkObj();
            mentioned.Set(L"user", std::move(user));
            json::Value mention = json::Value::MkObj();
            mention.Set(L"id", json::Value::MkNum(0));
            mention.Set(L"mentionText", json::Value::MkStr(name));
            mention.Set(L"mentioned", std::move(mentioned));
            json::Value mentions = json::Value::MkArr();
            mentions.Push(std::move(mention));
            post.Set(L"mentions", std::move(mentions));
        }
        content += L"<br>";
        content += L"<img src=\"../hostedContents/1/$value\">";
        json::Value body = json::Value::MkObj();
        body.Set(L"contentType", json::Value::MkStr(L"html"));
        body.Set(L"content", json::Value::MkStr(std::move(content)));
        json::Value hosted = json::Value::MkObj();
        hosted.Set(L"@microsoft.graph.temporaryId", json::Value::MkStr(L"1"));
        hosted.Set(L"contentBytes", json::Value::MkStr(Utf16FromUtf8(Base64Encode(png))));
        hosted.Set(L"contentType", json::Value::MkStr(L"image/png"));
        json::Value list = json::Value::MkArr();
        list.Push(std::move(hosted));
        post.Set(L"body", std::move(body));
        post.Set(L"hostedContents", std::move(list));
        return post;
    }

    // ===== 21. A new session from a new post (§9.1) =========================================================================

    /// <summary>How long the folder step of a new post waits for the owner's pick.</summary>
    inline constexpr int64_t kWizardStepMs = 60LL * 60 * 1000;
    /// <summary>The most folders the step lists (one keycap each: 1️⃣ … 🔟).</summary>
    inline constexpr size_t kWizardMaxFolders = 10;

    /// <summary>One choice of the model step (§15.12): what the owner reads, and what the launch is given.</summary>
    struct WizardModelChoice
    {
        /// <summary>The launch target: a model id, "@preset", or "" for the settings' model.</summary>
        std::wstring target;
        /// <summary>What the step shows for it.</summary>
        std::wstring label;
    };

    /// <summary>One choice of the window step (§15.12): the window, and the tab its new tab opens right after.</summary>
    struct WizardWindowChoice
    {
        /// <summary>The window's record id (RemoteLaunchRequest::windowId).</summary>
        std::wstring windowId;
        /// <summary>The session whose tab the new tab opens right after (RemoteLaunchRequest::afterSessionId); "" = the strip's end.</summary>
        std::wstring afterSessionId;
        /// <summary>What names the window in a sentence (plain text): "Research (window 2)", or "window 2" for an unnamed one.</summary>
        std::wstring name;
        /// <summary>The name the owner gave the window at the PC ("" = unnamed): a typed reply picks a window by it.</summary>
        std::wstring ownName;
        /// <summary>What the step says after the name (plain text): the default's reason, or the window's tab count and newest tab.</summary>
        std::wstring detail;
        /// <summary>The choice is the RULE (the window of the folder's newest open tab), not a window the owner named: kept as a default, it is worked out anew for each post.</summary>
        bool rule{ false };
    };

    /// <summary>A window choice as its step's line shows it (plain text): "The default: window 2 — next to …", "Research (window 2) · 3 tabs · newest: …".</summary>
    /// <param name="c">The choice.</param>
    /// <returns>The line's words.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline std::wstring WizardWindowLine(const WizardWindowChoice& c)
    {
        std::wstring line = (c.rule ? std::wstring{ L"The default: " } : std::wstring{}) + c.name;
        if (!c.detail.empty())
        {
            line += (c.rule ? L" \x2014 " : L" \x00B7 ") + c.detail;
        }
        return line;
    }

    /// <summary>What a window choice is called as a step's DEFAULT (NewSessionDefault::label): the rule in words, or the window's name.</summary>
    /// <param name="c">The choice.</param>
    /// <returns>The label.</returns>
    /// <exception cref="std::bad_alloc">If the label cannot be allocated.</exception>
    inline std::wstring WizardWindowDefaultLabel(const WizardWindowChoice& c)
    {
        return c.rule ? std::wstring{ L"the window of the folder's newest open tab" } : c.name;
    }

    /// <summary>A step that a default took for this post, for the "Opening…" line (§15.12: it names each default in use and its end).</summary>
    struct WizardDefaultUse
    {
        /// <summary>The step.</summary>
        WizardStep step{ WizardStep::Folder };
        /// <summary>When that default ends (the PC's clock, Unix ms).</summary>
        int64_t untilMs{ 0 };
        /// <summary>The default was SET by this post's pick (the owner asked for a period first); false = it ran already.</summary>
        bool setNow{ false };
    };

    /// <summary>
    /// What a new post's step carries in its watch (Watched::payload), so a restart in the middle still knows it: the first
    /// prompt (the post's words), the post's deep link, which step is asked, what the earlier steps took, the choices this
    /// step listed in their order, a period the owner asked for before the pick, and how far the owner's replies under the
    /// post were read.
    /// </summary>
    struct WizardData
    {
        /// <summary>The owner's words: the session's first prompt.</summary>
        std::wstring prompt;
        /// <summary>The post's deep link (the thread's webUrl once the session is live).</summary>
        std::wstring webUrl;
        /// <summary>The folders the folder step listed, 1️⃣ first.</summary>
        std::vector<std::wstring> folders;
        /// <summary>The step that is asked.</summary>
        WizardStep step{ WizardStep::Folder };
        /// <summary>The folder taken (set from the model step on).</summary>
        std::wstring folder;
        /// <summary>The model taken (set at the window step): the launch target, "" = the settings' model.</summary>
        std::wstring modelTarget;
        /// <summary>The taken model's name, as the owner reads it.</summary>
        std::wstring modelLabel;
        /// <summary>The models the model step listed, 1️⃣ first.</summary>
        std::vector<WizardModelChoice> models;
        /// <summary>The windows the window step listed, 1️⃣ first.</summary>
        std::vector<WizardWindowChoice> windows;
        /// <summary>The period the owner asked for at THIS step, before the pick (ms; 0 = none): the pick is then kept as the step's default.</summary>
        int64_t periodMs{ 0 };
        /// <summary>The steps a default took for this post so far (or that this post's pick made a default).</summary>
        std::vector<WizardDefaultUse> used;
        /// <summary>The time of the newest reply of the owner's under the post that a step read (Graph's clock, Unix ms): a later step, also after a restart, reads none of them again.</summary>
        int64_t readToMs{ 0 };
    };

    /// <summary>
    /// The wizard's watch payload: a JSON object ("v": 2). Members that are empty are left out. (Before the model and the
    /// window steps the payload was the prompt, the link and the folders joined by U+001F: ParseWizardPayload still reads
    /// that form, as a folder step.)
    /// </summary>
    /// <param name="d">The data.</param>
    /// <returns>The payload.</returns>
    /// <exception cref="std::bad_alloc">If the payload cannot be allocated.</exception>
    inline std::wstring WizardPayload(const WizardData& d)
    {
        json::Value root = json::Value::MkObj();
        root.Set(L"v", json::Value::MkNum(2));
        root.Set(L"step", json::Value::MkStr(WizardStepWord(d.step)));
        root.Set(L"prompt", json::Value::MkStr(d.prompt));
        root.Set(L"webUrl", json::Value::MkStr(d.webUrl));
        if (!d.folders.empty())
        {
            json::Value folders = json::Value::MkArr();
            for (const std::wstring& f : d.folders)
            {
                folders.Push(json::Value::MkStr(f));
            }
            root.Set(L"folders", std::move(folders));
        }
        if (!d.folder.empty())
        {
            root.Set(L"folder", json::Value::MkStr(d.folder));
        }
        if (!d.modelTarget.empty() || !d.modelLabel.empty())
        {
            root.Set(L"modelTarget", json::Value::MkStr(d.modelTarget));
            root.Set(L"modelLabel", json::Value::MkStr(d.modelLabel));
        }
        if (!d.models.empty())
        {
            json::Value models = json::Value::MkArr();
            for (const WizardModelChoice& m : d.models)
            {
                json::Value o = json::Value::MkObj();
                o.Set(L"t", json::Value::MkStr(m.target));
                o.Set(L"l", json::Value::MkStr(m.label));
                models.Push(std::move(o));
            }
            root.Set(L"models", std::move(models));
        }
        if (!d.windows.empty())
        {
            json::Value windows = json::Value::MkArr();
            for (const WizardWindowChoice& w : d.windows)
            {
                json::Value o = json::Value::MkObj();
                o.Set(L"w", json::Value::MkStr(w.windowId));
                o.Set(L"a", json::Value::MkStr(w.afterSessionId));
                o.Set(L"n", json::Value::MkStr(w.name));
                o.Set(L"o", json::Value::MkStr(w.ownName));
                o.Set(L"d", json::Value::MkStr(w.detail));
                o.Set(L"r", json::Value::MkBool(w.rule));
                windows.Push(std::move(o));
            }
            root.Set(L"windows", std::move(windows));
        }
        if (d.periodMs > 0)
        {
            root.Set(L"periodMs", json::Value::MkNum(static_cast<double>(d.periodMs)));
        }
        if (!d.used.empty())
        {
            json::Value used = json::Value::MkArr();
            for (const WizardDefaultUse& u : d.used)
            {
                json::Value o = json::Value::MkObj();
                o.Set(L"s", json::Value::MkStr(WizardStepWord(u.step)));
                o.Set(L"u", json::Value::MkNum(static_cast<double>(u.untilMs)));
                o.Set(L"n", json::Value::MkBool(u.setNow));
                used.Push(std::move(o));
            }
            root.Set(L"used", std::move(used));
        }
        if (d.readToMs > 0)
        {
            root.Set(L"readToMs", json::Value::MkNum(static_cast<double>(d.readToMs)));
        }
        return json::Dump(root);
    }

    /// <summary>
    /// WizardPayload's inverse. A payload that is a JSON object with "v": 2 and a step's word is read as that; any other
    /// text is the form before the model and the window steps — the prompt, the link and the folders joined by U+001F —
    /// and reads as a folder step (a payload without a separator is all prompt). A prompt that happens to be a JSON object
    /// without those two members is still a prompt.
    /// </summary>
    /// <param name="payload">The payload.</param>
    /// <returns>The data.</returns>
    /// <exception cref="std::bad_alloc">If the data cannot be allocated.</exception>
    inline WizardData ParseWizardPayload(std::wstring_view payload)
    {
        WizardData d;
        if (!payload.empty() && payload.front() == L'{')
        {
            const auto root = json::Parse(payload);
            const std::optional<WizardStep> step = root && root->type == json::Value::Type::Obj && root->I64At(L"v") == 2 ?
                                                       WizardStepFromWord(root->StrAt(L"step")) :
                                                       std::nullopt;
            if (step)
            {
                d.step = *step;
                d.prompt = root->StrAt(L"prompt");
                d.webUrl = root->StrAt(L"webUrl");
                if (const json::Value* folders = root->Find(L"folders"); folders && folders->type == json::Value::Type::Arr)
                {
                    for (const json::Value& f : folders->arr)
                    {
                        if (f.type == json::Value::Type::Str && !f.str.empty())
                        {
                            d.folders.push_back(f.str);
                        }
                    }
                }
                d.folder = root->StrAt(L"folder");
                d.modelTarget = root->StrAt(L"modelTarget");
                d.modelLabel = root->StrAt(L"modelLabel");
                if (const json::Value* models = root->Find(L"models"); models && models->type == json::Value::Type::Arr)
                {
                    for (const json::Value& o : models->arr)
                    {
                        if (o.type == json::Value::Type::Obj)
                        {
                            d.models.push_back(WizardModelChoice{ o.StrAt(L"t"), o.StrAt(L"l") });
                        }
                    }
                }
                if (const json::Value* windows = root->Find(L"windows"); windows && windows->type == json::Value::Type::Arr)
                {
                    for (const json::Value& o : windows->arr)
                    {
                        if (o.type == json::Value::Type::Obj)
                        {
                            d.windows.push_back(WizardWindowChoice{ o.StrAt(L"w"), o.StrAt(L"a"), o.StrAt(L"n"), o.StrAt(L"o"), o.StrAt(L"d"), o.BoolAt(L"r") });
                        }
                    }
                }
                d.periodMs = (std::max)(int64_t{ 0 }, root->I64At(L"periodMs"));
                if (const json::Value* used = root->Find(L"used"); used && used->type == json::Value::Type::Arr)
                {
                    for (const json::Value& o : used->arr)
                    {
                        const std::optional<WizardStep> usedStep = o.type == json::Value::Type::Obj ? WizardStepFromWord(o.StrAt(L"s")) : std::nullopt;
                        if (usedStep)
                        {
                            d.used.push_back(WizardDefaultUse{ *usedStep, o.I64At(L"u"), o.BoolAt(L"n") });
                        }
                    }
                }
                d.readToMs = (std::max)(int64_t{ 0 }, root->I64At(L"readToMs"));
                return d;
            }
        }
        std::vector<std::wstring> parts;
        size_t at = 0;
        for (;;)
        {
            const size_t sep = payload.find(L'\x1F', at);
            parts.emplace_back(payload.substr(at, sep == std::wstring_view::npos ? std::wstring_view::npos : sep - at));
            if (sep == std::wstring_view::npos)
            {
                break;
            }
            at = sep + 1;
        }
        d.prompt = parts[0];
        if (parts.size() > 1)
        {
            d.webUrl = parts[1];
        }
        for (size_t k = 2; k < parts.size(); ++k)
        {
            if (!parts[k].empty())
            {
                d.folders.push_back(parts[k]);
            }
        }
        return d;
    }

    /// <summary>
    /// The folder step of a new session (§9.1): the post's first line quoted, then "📁 Which folder? React 1️⃣ … or reply with
    /// a folder's path", the folders numbered with their keycaps. With no folder to list, only the typed path is asked for.
    /// </summary>
    /// <param name="prompt">The post's words.</param>
    /// <param name="folders">The folders (at most kWizardMaxFolders are listed).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring WizardStepHtml(std::wstring_view prompt, const std::vector<std::wstring>& folders)
    {
        std::wstring h = L"\U0001F195 <b>New session</b> for “" + Msg::TgEscapeHtml(Msg::TgFirstLine(prompt, 120)) + L"”<br>\U0001F4C1 Which folder? ";
        if (folders.empty())
        {
            return h + L"Reply with the folder's full path.";
        }
        h += L"React with its number, or reply with a folder's full path:";
        const size_t n = (std::min)(folders.size(), kWizardMaxFolders);
        for (size_t k = 0; k < n; ++k)
        {
            h += L"<br>" + KeycapEmoji(static_cast<int>(k + 1)) + L" <code>" + Msg::TgEscapeHtml(folders[k]) + L"</code>";
        }
        return h;
    }

    // ----- The three steps and their defaults (TEAMS_CHANNEL.md §15.12; the owner's D-C16) -----

    /// <summary>The most choices the model step and the window step list: one keycap each (1️⃣ … 🔟).</summary>
    inline constexpr size_t kWizardMaxChoices = 10;
    /// <summary>The longest window name a step prints (a longer one ends in "…").</summary>
    inline constexpr size_t kWizardWindowNameChars = 40;

    /// <summary>A step's name as the owner reads it ("Folder", "Model", "Window").</summary>
    /// <param name="step">The step.</param>
    /// <returns>The name (a static string).</returns>
    inline const wchar_t* WizardStepName(WizardStep step) noexcept
    {
        switch (step)
        {
        case WizardStep::Model:
            return L"Model";
        case WizardStep::Window:
            return L"Window";
        case WizardStep::Folder:
        default:
            return L"Folder";
        }
    }

    /// <summary>
    /// The line every step ends with (D-C16): how the owner keeps this step's pick as its default. The period is a reply
    /// of its own BEFORE the pick, so one tap still picks.
    /// </summary>
    /// <returns>Teams HTML (it starts with a line break).</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring WizardPeriodHintHtml()
    {
        return L"<br><i>To keep your pick as this step's default, reply 1d, 7d, 14d, 1m or 3m first (a day, a week, two weeks, 30 or 90 days).</i>";
    }

    /// <summary>The folder step as it is posted: WizardStepHtml, and how a pick is kept as the default.</summary>
    /// <param name="prompt">The post's words.</param>
    /// <param name="folders">The folders (at most kWizardMaxFolders are listed).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring WizardFolderStepHtml(std::wstring_view prompt, const std::vector<std::wstring>& folders)
    {
        return WizardStepHtml(prompt, folders) + WizardPeriodHintHtml();
    }

    /// <summary>
    /// What a kept default calls the settings' model (NewSessionDefault::label for an empty value). The default keeps the
    /// RULE "whatever the settings name", not the model the settings named on the day it was made, so its label must not
    /// carry that model's name: the owner may change the settings while the default runs.
    /// </summary>
    inline constexpr std::wstring_view kWizardSettingsModelDefaultLabel = L"the settings' model";

    /// <summary>The settings' model as a step and the "Opening…" reply show it now: "Default (claude-opus-5-5)", or "Default (the settings' model)" when the settings name none.</summary>
    /// <param name="settingsModel">The settings' model ("" = Claude Code's own default).</param>
    /// <returns>The label.</returns>
    /// <exception cref="std::bad_alloc">If the label cannot be allocated.</exception>
    inline std::wstring WizardSettingsModelLabel(std::wstring_view settingsModel)
    {
        return settingsModel.empty() ? std::wstring{ L"Default (the settings' model)" } : L"Default (" + std::wstring{ settingsModel } + L")";
    }

    /// <summary>
    /// The model step's choices (§15.12): the settings' model first — "Default (claude-opus-5-5)" —, then the launch
    /// menu's own list, the configured launch models and every visible preset (Msg::BuildNewThreadModelChoices: a target
    /// listed twice shows once). kWizardMaxChoices at most: each choice has a keycap; a model past them is typed
    /// (`/model &lt;id&gt;`).
    /// </summary>
    /// <param name="settingsModel">The settings' model ("" = Claude Code's own default).</param>
    /// <param name="entries">{display name, launch target} pairs, in the menu's order (Msg::LaunchMenuInfo::entries).</param>
    /// <returns>The choices, 1️⃣ first; never empty (the default is always offered).</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<WizardModelChoice> BuildWizardModelChoices(std::wstring_view settingsModel, const std::vector<std::pair<std::wstring, std::wstring>>& entries)
    {
        std::vector<WizardModelChoice> out;
        out.push_back(WizardModelChoice{ std::wstring{}, WizardSettingsModelLabel(settingsModel) });
        for (const Msg::NewThreadModelChoice& c : Msg::BuildNewThreadModelChoices(entries, std::wstring_view{}))
        {
            if (out.size() >= kWizardMaxChoices)
            {
                break;
            }
            out.push_back(WizardModelChoice{ c.target, c.preset ? L"preset " + c.label : c.label });
        }
        return out;
    }

    /// <summary>The first lines of the model and the window steps: the post's first line, and what the earlier steps took.</summary>
    /// <param name="prompt">The post's words.</param>
    /// <param name="folder">The folder taken.</param>
    /// <param name="modelLabel">The model taken ("" = not taken yet: the model step).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the lines cannot be allocated.</exception>
    inline std::wstring WizardStepHeadHtml(std::wstring_view prompt, std::wstring_view folder, std::wstring_view modelLabel)
    {
        std::wstring h = L"\U0001F195 <b>New session</b> for “" + Msg::TgEscapeHtml(Msg::TgFirstLine(prompt, 120)) + L"”<br>\U0001F4C1 <code>" + Msg::TgEscapeHtml(folder) + L"</code>";
        if (!modelLabel.empty())
        {
            h += L" \x00B7 " + Msg::TgEscapeHtml(modelLabel);
        }
        return h;
    }

    /// <summary>
    /// The model step (§15.12): what was taken so far, then "Which model?" and the choices with their keycaps; another
    /// model is typed as `/model &lt;id&gt;` (a bare word under a post is too easily a remark to be taken for a model),
    /// and a preset of the launch menu that the list has no line for as `/model @name`.
    /// </summary>
    /// <param name="prompt">The post's words.</param>
    /// <param name="folder">The folder taken.</param>
    /// <param name="models">The choices (BuildWizardModelChoices).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring WizardModelStepHtml(std::wstring_view prompt, std::wstring_view folder, const std::vector<WizardModelChoice>& models)
    {
        std::wstring h = WizardStepHeadHtml(prompt, folder, std::wstring_view{}) +
                         L"<br>\U0001F9E0 Which model? React with its number, or reply <code>/model &lt;id&gt;</code> for another one "
                         L"(a preset of the launch menu: <code>/model @name</code>):";
        const size_t n = (std::min)(models.size(), kWizardMaxChoices);
        for (size_t k = 0; k < n; ++k)
        {
            h += L"<br>" + KeycapEmoji(static_cast<int>(k + 1)) + L" " + Msg::TgEscapeHtml(models[k].label);
        }
        return h + WizardPeriodHintHtml();
    }

    /// <summary>
    /// The window step's choices (§15.12) from the windows' plan (Msg::BuildNewThreadWindowPlan): first THE DEFAULT — the
    /// window of the folder's newest open tab, the new tab right after it (the plan's own default and its reason) —, then
    /// each window in the census order, the new tab after that window's own newest tab of the folder when it has one.
    /// kWizardMaxChoices at most.
    /// </summary>
    /// <param name="plan">The windows' plan.</param>
    /// <returns>The choices, 1️⃣ first; empty when no window answered.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<WizardWindowChoice> BuildWizardWindowChoices(const Msg::NewThreadWindowPlan& plan)
    {
        std::vector<WizardWindowChoice> out;
        if (plan.defaultIndex >= 0 && static_cast<size_t>(plan.defaultIndex) < plan.windows.size())
        {
            const Msg::NewThreadWindowChoice& w = plan.windows[static_cast<size_t>(plan.defaultIndex)];
            WizardWindowChoice rule;
            rule.windowId = w.windowId;
            rule.afterSessionId = w.anchorSessionId;
            rule.name = Msg::NewThreadWindowLabel(w.number, w.name, kWizardWindowNameChars);
            rule.ownName = w.name;
            rule.detail = plan.defaultReason;
            rule.rule = true;
            out.push_back(std::move(rule));
        }
        for (const Msg::NewThreadWindowChoice& w : plan.windows)
        {
            if (out.size() >= kWizardMaxChoices)
            {
                break;
            }
            WizardWindowChoice c;
            c.windowId = w.windowId;
            c.afterSessionId = w.anchorSessionId;
            c.name = Msg::NewThreadWindowLabel(w.number, w.name, kWizardWindowNameChars);
            c.ownName = w.name;
            c.detail = std::to_wstring(w.tabCount) + (w.tabCount == 1 ? L" tab" : L" tabs");
            if (!w.newestTitle.empty())
            {
                c.detail += L" \x00B7 newest: “" + w.newestTitle + L"”";
            }
            out.push_back(std::move(c));
        }
        return out;
    }

    /// <summary>
    /// One window of a plan as the choice a default or a lone window takes (§15.12): the window, the new tab right after
    /// its newest tab of the folder when it has one, and its name.
    /// </summary>
    /// <param name="w">The plan's window.</param>
    /// <param name="rule">The choice stands for the RULE (the window of the folder's newest tab), not for this window by name.</param>
    /// <returns>The choice (no detail: it is not a step's line).</returns>
    /// <exception cref="std::bad_alloc">If the choice cannot be allocated.</exception>
    inline WizardWindowChoice WizardWindowChoiceOf(const Msg::NewThreadWindowChoice& w, bool rule)
    {
        WizardWindowChoice c;
        c.windowId = w.windowId;
        c.afterSessionId = w.anchorSessionId;
        c.name = Msg::NewThreadWindowLabel(w.number, w.name, kWizardWindowNameChars);
        c.ownName = w.name;
        c.rule = rule;
        return c;
    }

    /// <summary>The window step (§15.12): what was taken so far, then "Which window?" and the choices with their keycaps; a window is also picked by its name.</summary>
    /// <param name="prompt">The post's words.</param>
    /// <param name="folder">The folder taken.</param>
    /// <param name="modelLabel">The model taken.</param>
    /// <param name="windows">The choices (BuildWizardWindowChoices).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the post cannot be allocated.</exception>
    inline std::wstring WizardWindowStepHtml(std::wstring_view prompt, std::wstring_view folder, std::wstring_view modelLabel, const std::vector<WizardWindowChoice>& windows)
    {
        std::wstring h = WizardStepHeadHtml(prompt, folder, modelLabel) + L"<br>Which window? React with its number, or reply with a window's name:";
        const size_t n = (std::min)(windows.size(), kWizardMaxChoices);
        for (size_t k = 0; k < n; ++k)
        {
            h += L"<br>" + KeycapEmoji(static_cast<int>(k + 1)) + L" " + Msg::TgEscapeHtml(WizardWindowLine(windows[k]));
        }
        return h + WizardPeriodHintHtml();
    }

    /// <summary>A reply under the model step, as ParseWizardModelReply read it.</summary>
    struct WizardModelReply
    {
        /// <summary>The reply is a `/model …` command (anything else is not for the model step).</summary>
        bool command{ false };
        /// <summary>The model id it names, checked (Msg::ParseNewThreadModelId); "" when the command names none that can be used.</summary>
        std::wstring id;
        /// <summary>Why the command names no usable id (a sentence); "" when `id` is set, or the reply is no command.</summary>
        std::wstring problem;
        /// <summary>
        /// A PRESET the command names ("@name", as the owner typed it, on one word); "" for anything else. It is never
        /// launched as typed: the service takes the launch menu's own target that equals it (WizardPresetInMenu), so a
        /// preset the menu does not list cannot be asked for, and no typed text reaches a command line.
        /// </summary>
        std::wstring preset;
    };

    /// <summary>
    /// Reads a reply under the model step: `/model &lt;id&gt;` names another model (the Telegram wizard's own form and its
    /// check of the id, which goes onto claude's command line), `/model @name` a preset of the launch menu. Any other
    /// reply is not for the step.
    /// </summary>
    /// <param name="text">The reply's plain text.</param>
    /// <returns>The reply as read.</returns>
    /// <exception cref="std::bad_alloc">If the id or the reason cannot be allocated.</exception>
    inline WizardModelReply ParseWizardModelReply(std::wstring_view text)
    {
        WizardModelReply r;
        const std::optional<std::wstring> arg = Msg::NewThreadModelCommandArg(text);
        if (!arg)
        {
            return r;
        }
        r.command = true;
        if (arg->size() > 1 && arg->front() == L'@' && arg->find_first_of(L" \t\r\n") == std::wstring::npos)
        {
            // A preset's token. It is no model id (an id starts with a letter or a digit), so it is told apart here; the
            // menu decides whether it names anything.
            r.preset = *arg;
            return r;
        }
        std::wstring reason;
        if (const std::optional<std::wstring> id = Msg::ParseNewThreadModelId(*arg, &reason))
        {
            r.id = *id;
        }
        else
        {
            r.problem = reason;
        }
        return r;
    }

    /// <summary>
    /// The launch menu's entry that a typed preset names (`/model @name`): the preset whose target equals the typed
    /// token, in any case. What launches is the MENU's own target and what the owner reads is the menu's name — the
    /// typed text only selects, so a preset the menu does not list cannot be asked for.
    /// </summary>
    /// <param name="entries">The launch menu's {display name, launch target} pairs (every one, not the step's ten).</param>
    /// <param name="typed">The typed token ("@name").</param>
    /// <returns>The choice — its target in the menu's spelling, its label as the step shows a preset ("preset Local") —
    /// or nothing when the menu lists no such preset.</returns>
    /// <exception cref="std::bad_alloc">If the choice cannot be allocated.</exception>
    inline std::optional<WizardModelChoice> WizardPresetInMenu(const std::vector<std::pair<std::wstring, std::wstring>>& entries, std::wstring_view typed)
    {
        if (typed.size() < 2 || typed.front() != L'@')
        {
            return std::nullopt;
        }
        for (const auto& entry : entries)
        {
            if (!entry.second.empty() && entry.second.front() == L'@' && Msg::NewThreadTargetsEqual(entry.second, typed))
            {
                return WizardModelChoice{ entry.second, L"preset " + (entry.first.empty() ? entry.second : entry.first) };
            }
        }
        return std::nullopt;
    }

    /// <summary>
    /// The window a NAME typed under the window step picks: the one listed window whose own name (the name the owner gave
    /// it at the PC), or whose name in the step ("window 2", "Research (window 2)"), is the whole reply — on one line, in
    /// any case. The default's line is not matched (it is picked by its number). A name that two listed windows carry
    /// picks neither.
    /// </summary>
    /// <param name="text">The reply's plain text.</param>
    /// <param name="windows">The step's choices.</param>
    /// <param name="ambiguous">Set to true when two windows or more carry the name (false otherwise).</param>
    /// <returns>The choice's 0-based index; nothing for a text that names no window, or several.</returns>
    /// <exception cref="std::bad_alloc">If the trimmed text cannot be allocated.</exception>
    inline std::optional<size_t> MatchWizardWindowReply(std::wstring_view text, const std::vector<WizardWindowChoice>& windows, bool& ambiguous)
    {
        ambiguous = false;
        // The names went through TgTitleLine when the plan was built; the text goes through it too (no cut), so both sides
        // are one trimmed line and compare as the owner sees them.
        const std::wstring typed = Msg::TgTitleLine(text, 0);
        if (typed.empty())
        {
            return std::nullopt;
        }
        std::optional<size_t> found;
        for (size_t k = 0; k < windows.size(); ++k)
        {
            const WizardWindowChoice& c = windows[k];
            if (c.rule || !((!c.ownName.empty() && Msg::NewThreadTargetsEqual(c.ownName, typed)) || Msg::NewThreadTargetsEqual(c.name, typed)))
            {
                continue;
            }
            if (found)
            {
                ambiguous = true;
                return std::nullopt;
            }
            found = k;
        }
        return found;
    }

    /// <summary>What a step's default does for a post.</summary>
    enum class WizardDefaultVerdict
    {
        /// <summary>No default runs: the step is asked.</summary>
        None,
        /// <summary>The default takes the step.</summary>
        Take,
        /// <summary>The default names something that is no longer there (a preset the menu lost, a window that closed): it ENDS, and the step is asked.</summary>
        Gone
    };

    /// <summary>
    /// Whether the model step's default takes the step. The settings' model and a model id are taken as they are (a model
    /// id needs no listing); a PRESET ("@id") must still be in the launch menu — one the menu lost cannot launch, so its
    /// default ends.
    /// </summary>
    /// <param name="d">The model step's default.</param>
    /// <param name="entries">The launch menu's {display name, launch target} pairs (every one, not the step's ten).</param>
    /// <param name="nowMs">The clock (the PC's, Unix ms).</param>
    /// <returns>The verdict.</returns>
    inline WizardDefaultVerdict ModelDefaultVerdict(const NewSessionDefault& d, const std::vector<std::pair<std::wstring, std::wstring>>& entries, int64_t nowMs) noexcept
    {
        if (!NewSessionDefaultRuns(d, nowMs))
        {
            return WizardDefaultVerdict::None;
        }
        if (d.value.empty() || d.value.front() != L'@')
        {
            return WizardDefaultVerdict::Take;
        }
        for (const auto& entry : entries)
        {
            if (Msg::NewThreadTargetsEqual(entry.second, d.value))
            {
                return WizardDefaultVerdict::Take;
            }
        }
        return WizardDefaultVerdict::Gone;
    }

    /// <summary>
    /// Whether the window step's default takes the step, and which window it takes. The RULE (an empty value) takes the
    /// plan's own default — the window of the folder's newest open tab — when a window answered. A window the owner named
    /// must still be open; one that closed ends the default.
    /// </summary>
    /// <param name="d">The window step's default.</param>
    /// <param name="plan">The windows' plan for this post's folder.</param>
    /// <param name="nowMs">The clock (the PC's, Unix ms).</param>
    /// <param name="index">Receives the taken window's place in `plan.windows` (set only for Take).</param>
    /// <returns>The verdict. None also when the rule runs and no window answered: the launch then goes to the engine's choice.</returns>
    inline WizardDefaultVerdict WindowDefaultVerdict(const NewSessionDefault& d, const Msg::NewThreadWindowPlan& plan, int64_t nowMs, size_t& index) noexcept
    {
        if (!NewSessionDefaultRuns(d, nowMs))
        {
            return WizardDefaultVerdict::None;
        }
        if (d.value.empty())
        {
            if (plan.defaultIndex < 0 || static_cast<size_t>(plan.defaultIndex) >= plan.windows.size())
            {
                return WizardDefaultVerdict::None;
            }
            index = static_cast<size_t>(plan.defaultIndex);
            return WizardDefaultVerdict::Take;
        }
        for (size_t k = 0; k < plan.windows.size(); ++k)
        {
            if (plan.windows[k].windowId == d.value)
            {
                index = k;
                return WizardDefaultVerdict::Take;
            }
        }
        return WizardDefaultVerdict::Gone;
    }

    /// <summary>One line of the "Opening…" reply about a step's default (WizardOpeningHtml).</summary>
    struct WizardDefaultNote
    {
        /// <summary>The step.</summary>
        WizardStep step{ WizardStep::Folder };
        /// <summary>When the default ends, as the owner reads it ("2027-01-02 14:09"; the caller's local clock).</summary>
        std::wstring untilWord;
        /// <summary>The default was set by this post's pick; false = it ran already and took the step.</summary>
        bool setNow{ false };
    };

    /// <summary>
    /// The reply that says a session is opening (§15.12): the folder, the model and the window, then one line per default
    /// in use — "took your default" or "kept as the default" — with its end, and where the defaults are shown and ended.
    /// </summary>
    /// <param name="folder">The folder.</param>
    /// <param name="modelLabel">The model, as the owner reads it ("" = not said).</param>
    /// <param name="windowLabel">The window, as the owner reads it ("" = the PC's own choice of window).</param>
    /// <param name="notes">The defaults in use for this post, in the steps' order.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring WizardOpeningHtml(std::wstring_view folder, std::wstring_view modelLabel, std::wstring_view windowLabel, const std::vector<WizardDefaultNote>& notes)
    {
        std::wstring h = L"<i>Opening a session in</i> <code>" + Msg::TgEscapeHtml(folder) + L"</code>";
        if (!modelLabel.empty())
        {
            h += L" \x00B7 " + Msg::TgEscapeHtml(modelLabel);
        }
        if (!windowLabel.empty())
        {
            h += L" \x00B7 " + Msg::TgEscapeHtml(windowLabel);
        }
        h += L"\x2026";
        for (const WizardDefaultNote& note : notes)
        {
            h += L"<br>\x23F1 " + std::wstring{ WizardStepName(note.step) } +
                 (note.setNow ? L": kept as your default until " : L": your default, until ") + Msg::TgEscapeHtml(note.untilWord);
        }
        if (!notes.empty())
        {
            h += L"<br><i>Reply <code>/defaults</code> under the legend post to see or end them.</i>";
        }
        return h;
    }

    /// <summary>What a reply of the owner's under the LEGEND asks for (§15.12: the legend's thread is the place for what belongs to no session).</summary>
    enum class LegendCommandKind
    {
        /// <summary>Words that are no command.</summary>
        None,
        /// <summary>`/defaults`: the running defaults.</summary>
        Defaults,
        /// <summary>`/defaults stop folder | model | window | all`.</summary>
        DefaultsStop,
        /// <summary>`/defaults` with words it does not know: the usage.</summary>
        DefaultsUsage,
        /// <summary>`/status`: the connector's status.</summary>
        Status,
        /// <summary>`/help` or `/start`.</summary>
        Help,
        /// <summary>Another command: it does nothing under the legend.</summary>
        Unknown
    };

    /// <summary>A reply under the legend, as ParseLegendCommand read it.</summary>
    struct LegendCommand
    {
        /// <summary>What it asks for.</summary>
        LegendCommandKind kind{ LegendCommandKind::None };
        /// <summary>DefaultsStop: every default ends.</summary>
        bool all{ false };
        /// <summary>DefaultsStop: the one step whose default ends (when `all` is false).</summary>
        WizardStep step{ WizardStep::Folder };
        /// <summary>Unknown: the command's name without its slash, lower case.</summary>
        std::wstring name;
    };

    /// <summary>
    /// Reads a reply under the legend: `/defaults`, `/defaults stop &lt;folder|model|window|all&gt;`, `/status`, `/help`
    /// (and `/start`); letters in either case, a "@name" after the command dropped. Anything that starts with no slash is
    /// no command.
    /// </summary>
    /// <param name="text">The reply's plain text.</param>
    /// <returns>The command as read.</returns>
    /// <exception cref="std::bad_alloc">If a word cannot be allocated.</exception>
    inline LegendCommand ParseLegendCommand(std::wstring_view text)
    {
        LegendCommand c;
        const std::wstring trimmed = detail::Trim(text);
        if (trimmed.size() < 2 || trimmed.front() != L'/')
        {
            return c;
        }
        // The words, lower case, split at blanks; the command's own word loses its slash and a "@name".
        std::vector<std::wstring> words;
        std::wstring word;
        for (size_t i = 1; i <= trimmed.size(); ++i)
        {
            const wchar_t ch = i < trimmed.size() ? trimmed[i] : L' ';
            if (detail::IsSpace(ch))
            {
                if (!word.empty())
                {
                    words.push_back(std::move(word));
                    word.clear();
                }
                continue;
            }
            word.push_back((ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch);
        }
        if (words.empty())
        {
            return c;
        }
        if (const size_t at = words[0].find(L'@'); at != std::wstring::npos)
        {
            words[0].resize(at);
        }
        c.name = words[0];
        if (c.name == L"help" || c.name == L"start")
        {
            c.kind = LegendCommandKind::Help;
        }
        else if (c.name == L"status")
        {
            c.kind = LegendCommandKind::Status;
        }
        else if (c.name == L"defaults")
        {
            if (words.size() == 1)
            {
                c.kind = LegendCommandKind::Defaults;
            }
            else if (words.size() == 3 && words[1] == L"stop" && words[2] == L"all")
            {
                c.kind = LegendCommandKind::DefaultsStop;
                c.all = true;
            }
            else if (const std::optional<WizardStep> step = words.size() == 3 && words[1] == L"stop" ? WizardStepFromWord(words[2]) : std::nullopt)
            {
                c.kind = LegendCommandKind::DefaultsStop;
                c.step = *step;
            }
            else
            {
                c.kind = LegendCommandKind::DefaultsUsage;
            }
        }
        else
        {
            c.kind = LegendCommandKind::Unknown;
        }
        return c;
    }

    /// <summary>
    /// The answer to `/defaults` (§15.12): each step whose default runs, what it takes and until when; and how a default
    /// is made and ended.
    /// </summary>
    /// <param name="d">The defaults.</param>
    /// <param name="nowMs">The clock (the PC's, Unix ms).</param>
    /// <param name="whenWord">A time as the owner reads it (the caller's local clock: "2027-01-02 14:09").</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring DefaultsReportHtml(const NewSessionDefaults& d, int64_t nowMs, const std::function<std::wstring(int64_t)>& whenWord)
    {
        std::wstring h = L"\x23F1 <b>A new session's defaults</b>";
        bool any = false;
        for (const WizardStep step : { WizardStep::Folder, WizardStep::Model, WizardStep::Window })
        {
            const NewSessionDefault& slot = DefaultOf(d, step);
            if (!NewSessionDefaultRuns(slot, nowMs))
            {
                continue;
            }
            any = true;
            h += L"<br>" + std::wstring{ WizardStepName(step) } + L": <b>" + Msg::TgEscapeHtml(slot.label.empty() ? slot.value : slot.label) + L"</b> until " +
                 Msg::TgEscapeHtml(whenWord ? whenWord(slot.untilMs) : std::wstring{}) + L" (" + Msg::TgShortSpan(slot.untilMs - nowMs) + L" left)";
        }
        if (!any)
        {
            h += L"<br><i>None runs: a new post asks its folder, its model and its window.</i>";
        }
        h += L"<br>To keep a pick: under a step, reply 1d, 7d, 14d, 1m or 3m, then pick. To end one: <code>/defaults stop folder</code> (or <code>model</code>, <code>window</code>, <code>all</code>).";
        return h;
    }

    /// <summary>The answer to `/defaults` with words it does not know.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring DefaultsUsageHtml()
    {
        return L"Usage: <code>/defaults</code> shows a new session's defaults; <code>/defaults stop folder</code>, <code>/defaults stop model</code>, "
               L"<code>/defaults stop window</code> or <code>/defaults stop all</code> ends them.";
    }

    /// <summary>What the legend's thread reads (§15.12), for `/help` there and for words that are no command.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring LegendHelpHtml()
    {
        return L"<b>Under the legend</b> (what belongs to no session)<br>"
               L"<code>/defaults</code>: a new session's defaults; <code>/defaults stop folder|model|window|all</code> ends them<br>"
               L"<code>/status</code>: what the connector is doing<br>"
               L"<code>/help</code>: this list<br>"
               L"A NEW post in the channel opens a session: its folder, its model and its window are asked under it. "
               L"A reply in a session's thread is a prompt; <code>/help</code> there lists its commands.";
    }

    // ===== 22. The whole conversation as pictures (📜, /allscreen) ==========================================================

    /// <summary>
    /// The tallest picture of a conversation in Teams (§8 📜), in pixels with its padding. A part is a post's own hosted content
    /// and must stay under kImagePostMaxBytes; Telegram's 32,000 px parts go as documents, which a Teams post here cannot
    /// carry. 8,000 px (~330 rows of text) is an ESTIMATE, not measured in Teams: a part past the bytes cap is told in words
    /// (TeamsService::_postImage). Ten parts hold ~3,300 rows; a longer conversation keeps its most recent rows.
    /// </summary>
    inline constexpr int kAllScreenPartHeightPx = 8000;

    /// <summary>
    /// A conversation picture's caption (§8 📜; Telegram's §21.39 caption, as Teams HTML): what was drawn, which part, and which
    /// turns it shows — "📜 <title> · conversation (full + diffs) · 2/4 · turns 12–31", "📜 <title> · last turn (max) · turn 31".
    /// </summary>
    /// <param name="titleLine">The session's one-line title (escaped here).</param>
    /// <param name="lastTurnOnly">Last Turn: only the newest turn was drawn.</param>
    /// <param name="levelName">The level's name (TurnsLevelName).</param>
    /// <param name="diffs">File Diffs: every file change drawn as a diff.</param>
    /// <param name="index">The part, 0-based.</param>
    /// <param name="count">How many parts the conversation has (the part is named only when there are several).</param>
    /// <param name="firstTurn">The turn of the part's first row (0 or less = the rows above the first turn: read as turn 1).</param>
    /// <param name="lastTurn">The turn of its last row (0 = no turn: no turns named).</param>
    /// <returns>The caption, Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the caption cannot be allocated.</exception>
    inline std::wstring AllScreenCaptionHtml(std::wstring_view titleLine, bool lastTurnOnly, std::wstring_view levelName, bool diffs, size_t index, size_t count, int firstTurn, int lastTurn)
    {
        std::wstring caption = L"\U0001F4DC <b>" + Msg::TgEscapeHtml(titleLine) + L"</b> \x00B7 " + (lastTurnOnly ? L"last turn" : L"conversation") + L" (" +
                               std::wstring{ levelName } + (diffs ? L" + diffs" : L"") + L")";
        if (count > 1)
        {
            caption += L" \x00B7 " + std::to_wstring(index + 1) + L"/" + std::to_wstring(count);
        }
        if (lastTurn > 0)
        {
            // The sheet counts the rows above the first turn heading (the path legend, a Last Turn's note) as that turn; the 1
            // only guards a sheet with none.
            const int first = (std::max)(1, firstTurn);
            caption += first == lastTurn ? L" \x00B7 turn " + std::to_wstring(first) : L" \x00B7 turns " + std::to_wstring(first) + L"\x2013" + std::to_wstring(lastTurn);
        }
        return caption;
    }

    /// <summary>
    /// The line after pictures that left the START of a long conversation out (§8 📜; Telegram's §21.39 notice): how many rows,
    /// through which turn, and what draws more of it — a shorter level (typed, Teams has no level picker), or no diffs.
    /// </summary>
    /// <param name="lastTurnOnly">Last Turn was asked for (its rows are all one turn's: no "through turn").</param>
    /// <param name="parts">How many pictures were drawn.</param>
    /// <param name="droppedRows">The rows left out at the top.</param>
    /// <param name="droppedThroughTurn">The last turn that lost rows (0 = not known).</param>
    /// <param name="level">The level drawn.</param>
    /// <param name="diffs">File Diffs was asked for.</param>
    /// <returns>The line, Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring AllScreenCutNoticeHtml(bool lastTurnOnly, size_t parts, int droppedRows, int droppedThroughTurn, TurnsLevel level, bool diffs)
    {
        const std::wstring typedLast = lastTurnOnly ? L" last" : L"";
        std::wstring h = std::wstring{ lastTurnOnly ? L"The last turn" : L"The conversation" } + L" is longer than " + std::to_wstring(parts) + L" pictures hold: its first " +
                         std::to_wstring(droppedRows) + L" rows";
        if (droppedThroughTurn > 0 && !lastTurnOnly)
        {
            h += L" (through turn " + std::to_wstring(droppedThroughTurn) + L")";
        }
        h += L" are left out.";
        // Full (the default) keeps the most per turn, so a long session reaches the cap there first.
        if (level >= TurnsLevel::Full)
        {
            h += L" A shorter level draws more of it: <code>/allscreen default" + typedLast + L"</code> or <code>/allscreen compact" + typedLast + L"</code>.";
        }
        else if (level == TurnsLevel::Default)
        {
            h += L" Compact draws more of it: <code>/allscreen compact" + typedLast + L"</code>.";
        }
        if (diffs)
        {
            h += L" Without diffs the pictures are shorter too.";
        }
        return h;
    }

    /// <summary>The answer to a /allscreen whose words are not a level, "diffs" or "last" (Telegram's §21.39 usage, as Teams HTML).</summary>
    /// <param name="defaultLevel">The level a bare /allscreen draws (the cog's Messaging tab: one setting for both connectors).</param>
    /// <returns>The usage, Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring AllScreenUsageHtml(TurnsLevel defaultLevel)
    {
        return L"Usage: <code>/allscreen [minimal|compact|default|full|max] [diffs] [last]</code>. Bare, it draws " + std::wstring{ Msg::AllScreenLevelWord(defaultLevel) } +
               L" (the default level, set in the cog's Messaging tab); <code>diffs</code> adds every file change as a diff, whatever the level; <code>last</code> "
               L"draws the last turn only.";
    }

    // ===== 23. A fork from Teams (🔀, /forksession) =========================================================================

    /// <summary>How long a fork question waits for the owner's pick (Telegram's single-use buttons live an hour).</summary>
    inline constexpr int64_t kForkQuestionMs = 60LL * 60 * 1000;

    /// <summary>
    /// Why a fork is asked about (HOOKS.md "Interrupted turns"): AssessForkContinuation's three situations, each with its own
    /// meaning of "Fork interrupted" and "Fork uninterrupted" (ForkChoiceFor). Persisted in a question's payload by word.
    /// </summary>
    enum class ForkSituation
    {
        /// <summary>A: the fork would continue the source's turn by itself (the source runs, or its tail is one Claude Code continues).</summary>
        Continues,
        /// <summary>B: the source's turn died on an API error after output began: the fork would wait at the error.</summary>
        ApiError,
        /// <summary>C: the owner interrupted the source's turn: the fork would wait at the interrupt.</summary>
        UserInterrupt
    };

    /// <summary>A situation's word in a question's payload ("continues", "api-error", "user-interrupt").</summary>
    /// <param name="s">The situation.</param>
    /// <returns>The word (a static string; "continues" for a value outside the enum).</returns>
    inline const wchar_t* ForkSituationWord(ForkSituation s) noexcept
    {
        switch (s)
        {
        case ForkSituation::ApiError:
            return L"api-error";
        case ForkSituation::UserInterrupt:
            return L"user-interrupt";
        case ForkSituation::Continues:
        default:
            return L"continues";
        }
    }

    /// <summary>ForkSituationWord's inverse.</summary>
    /// <param name="w">The word.</param>
    /// <returns>The situation; nothing for an unknown word (a payload this build cannot read asks nothing: no fork).</returns>
    inline std::optional<ForkSituation> ForkSituationFromWord(std::wstring_view w) noexcept
    {
        for (const ForkSituation s : { ForkSituation::Continues, ForkSituation::ApiError, ForkSituation::UserInterrupt })
        {
            if (w == ForkSituationWord(s))
            {
                return s;
            }
        }
        return std::nullopt;
    }

    /// <summary>
    /// What an answer of a fork question launches (Telegram's tokens, Messaging.Inbound.cpp): 1️⃣ "Fork interrupted" or 2️⃣
    /// "Fork uninterrupted", in the question's situation. A: Interrupted (the stop watch) / Uninterrupted. B: TakeBackAndInterrupt
    /// (the error taken back AND the stop watch: a regular interrupt replaces the error) / TakeBackAndContinue. C: Uninterrupted
    /// (a plain fork that waits at the interrupt, which is a regular one already) / TakeBackAndContinue (the interrupt taken back).
    /// </summary>
    /// <param name="s">The question's situation.</param>
    /// <param name="uninterrupted">True for 2️⃣ "Fork uninterrupted", false for 1️⃣ "Fork interrupted".</param>
    /// <returns>The fork's turn choice (RemoteLaunchRequest::forkTurn).</returns>
    inline ForkTurnChoice ForkChoiceFor(ForkSituation s, bool uninterrupted) noexcept
    {
        switch (s)
        {
        case ForkSituation::ApiError:
            return uninterrupted ? ForkTurnChoice::TakeBackAndContinue : ForkTurnChoice::TakeBackAndInterrupt;
        case ForkSituation::UserInterrupt:
            return uninterrupted ? ForkTurnChoice::TakeBackAndContinue : ForkTurnChoice::Uninterrupted;
        case ForkSituation::Continues:
        default:
            return uninterrupted ? ForkTurnChoice::Uninterrupted : ForkTurnChoice::Interrupted;
        }
    }

    /// <summary>What a fork question carries in its watch (Watched::payload), so its answer forks exactly what was asked.</summary>
    struct ForkQuestionData
    {
        /// <summary>The situation the question was asked in (what its two answers mean).</summary>
        ForkSituation situation{ ForkSituation::Continues };
        /// <summary>The source's working folder (the fork runs there).</summary>
        std::wstring dir;
        /// <summary>The source's title (the window derives the fork's own: "(fork)", "(fork 2)" …).</summary>
        std::wstring title;
        /// <summary>A per-launch model (/forksession's argument; "" = the settings' model).</summary>
        std::wstring model;
    };

    /// <summary>A fork question's payload: the situation's word, the folder, the title and the model, joined by U+001F.</summary>
    /// <param name="d">The data.</param>
    /// <returns>The payload (a U+001F inside a field is replaced by a space: it would cut the field short).</returns>
    /// <exception cref="std::bad_alloc">If the payload cannot be allocated.</exception>
    inline std::wstring ForkQuestionPayload(const ForkQuestionData& d)
    {
        const auto field = [](std::wstring_view v) {
            std::wstring f{ v };
            std::replace(f.begin(), f.end(), L'\x1F', L' ');
            return f;
        };
        return std::wstring{ ForkSituationWord(d.situation) } + L'\x1F' + field(d.dir) + L'\x1F' + field(d.title) + L'\x1F' + field(d.model);
    }

    /// <summary>ForkQuestionPayload's inverse.</summary>
    /// <param name="payload">The payload.</param>
    /// <returns>The data; nothing for a payload this build cannot read (an unknown situation, a missing folder): no fork.</returns>
    /// <exception cref="std::bad_alloc">If the data cannot be allocated.</exception>
    inline std::optional<ForkQuestionData> ParseForkQuestionPayload(std::wstring_view payload)
    {
        std::vector<std::wstring_view> parts;
        size_t at = 0;
        for (;;)
        {
            const size_t sep = payload.find(L'\x1F', at);
            parts.push_back(payload.substr(at, sep == std::wstring_view::npos ? std::wstring_view::npos : sep - at));
            if (sep == std::wstring_view::npos)
            {
                break;
            }
            at = sep + 1;
        }
        const auto situation = ForkSituationFromWord(parts[0]);
        if (!situation || parts.size() < 2 || parts[1].empty())
        {
            return std::nullopt;
        }
        ForkQuestionData d;
        d.situation = *situation;
        d.dir = std::wstring{ parts[1] };
        d.title = parts.size() > 2 ? std::wstring{ parts[2] } : std::wstring{};
        d.model = parts.size() > 3 ? std::wstring{ parts[3] } : std::wstring{};
        return d;
    }

    /// <summary>The facts a fork question says (AssessForkContinuation's outlook, read by the service), so its words are built purely.</summary>
    struct ForkQuestionFacts
    {
        /// <summary>The situation.</summary>
        ForkSituation situation{ ForkSituation::Continues };
        /// <summary>A: the source runs a turn right now (else it stopped in the middle of one).</summary>
        bool sourceRunning{ false };
        /// <summary>A: the tool call the source was running, which runs again in the fork ("" = none).</summary>
        std::wstring droppedTool;
        /// <summary>B: the API error's words ("" = not known).</summary>
        std::wstring errorText;
        /// <summary>C: the owner interrupted a tool call (else the middle of a reply).</summary>
        bool duringToolUse{ false };
        /// <summary>C: "Fork uninterrupted" sends the interrupted prompt again (the interrupt plan's target is a prompt).</summary>
        bool sendsPromptAgain{ false };
        /// <summary>C: that prompt's words ("" = not shown).</summary>
        std::wstring promptText;
        /// <summary>B, C: CLAUDE_CODE_RESUME_INTERRUPTED_TURN is off in a settings file, so the fork cannot carry on by itself.</summary>
        bool switchOffInSettings{ false };
    };

    /// <summary>
    /// The fork question (§8 🔀; Telegram's _askForkTurnBeforeLaunch words, as Teams HTML with numbered answers instead of
    /// buttons): what the source's turn is, then 1️⃣ "Fork interrupted" and 2️⃣ "Fork uninterrupted" with what each does in the
    /// situation, and how to answer (react 1️⃣ or 2️⃣ within an hour, ❌ for no fork).
    /// </summary>
    /// <param name="title">The source's title (escaped here; "" = "the session").</param>
    /// <param name="f">The facts.</param>
    /// <returns>The question, Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring ForkQuestionHtml(std::wstring_view title, const ForkQuestionFacts& f)
    {
        const std::wstring one = KeycapEmoji(1);
        const std::wstring two = KeycapEmoji(2);
        std::wstring h = L"\U0001F500 <b>" + Msg::TgEscapeHtml(title.empty() ? std::wstring_view{ L"the session" } : title) + L"</b> ";
        // The take-back's own words (B and C): one line in the SOURCE's transcript, which the fork reads once at its start.
        const std::wstring takeBackTail = f.switchOffInSettings ?
                                              std::wstring{ L"; CLAUDE_CODE_RESUME_INTERRUPTED_TURN is off in your settings, so your next message in the fork continues the turn." } :
                                              std::wstring{};
        switch (f.situation)
        {
        case ForkSituation::ApiError:
            h += L"stopped on an API error";
            if (!f.errorText.empty())
            {
                h += L": <i>" + Msg::TgEscapeHtml(f.errorText) + L"</i>";
            }
            h += L". A fork starts from the same conversation, so it would wait at that error too.<br><br>";
            h += one + (f.switchOffInSettings ? L" <b>Fork interrupted</b>: Agentmaster takes the error back for the fork too, and the fork waits for you." :
                                                L" <b>Fork interrupted</b>: Agentmaster takes the error back for the fork too, then presses Esc the moment the fork starts the turn, "
                                                L"so it waits for you with a regular interrupt in place of the error.");
            h += L"<br>" + two + L" <b>Fork uninterrupted</b>: Agentmaster takes the error back for the fork (one line added to the source's transcript; the source stays where it is)";
            h += f.switchOffInSettings ? takeBackTail : std::wstring{ L", and the fork starts at once and carries on with the turn by itself." };
            break;
        case ForkSituation::UserInterrupt:
            h += f.duringToolUse ? L"was interrupted by you during a tool call." : L"was interrupted by you in the middle of a reply.";
            h += L" A fork starts from the same conversation, so it would wait at your interrupt too.<br><br>";
            h += one + L" <b>Fork interrupted</b>: the fork waits for you, interrupted like its source.";
            h += L"<br>" + two + L" <b>Fork uninterrupted</b>: Agentmaster takes the interrupt back for the fork (one line added to the source's transcript; the source stays where it is)";
            if (f.switchOffInSettings)
            {
                h += takeBackTail;
            }
            else if (f.sendsPromptAgain)
            {
                h += L", and the fork starts at once and sends your prompt";
                if (!f.promptText.empty())
                {
                    h += L" \x201C" + Msg::TgEscapeHtml(f.promptText) + L"\x201D";
                }
                h += L" again.";
            }
            else
            {
                h += L", and the fork starts at once and carries on from the last step that finished.";
            }
            break;
        case ForkSituation::Continues:
        default:
            h += f.sourceRunning ? L"is in the middle of a turn." : L"stopped in the middle of a turn.";
            h += L" Claude Code continues that turn in the fork by itself as soon as the fork's Claude starts";
            if (!f.droppedTool.empty())
            {
                h += L" \x2014 the <code>" + Msg::TgEscapeHtml(f.droppedTool) + L"</code> call it was running runs again in the fork";
            }
            h += L".<br><br>" + one + L" <b>Fork interrupted</b>: Agentmaster locks the fork's tab and presses Esc the moment it starts running, so the fork waits for you.";
            h += L"<br>" + two + L" <b>Fork uninterrupted</b>: the fork runs the turn on its own.";
            break;
        }
        h += L"<br>React " + one + L" or " + two + L" within an hour, " + std::wstring{ kEmojiNo } + L" for no fork.";
        return h;
    }

    // ===== 24. The 🔎 Search thread (§9.3) ==================================================================================

    /// <summary>The Search thread root's subject (the channel's thread list shows it).</summary>
    inline constexpr std::wstring_view kSearchSubject = L"\U0001F50E Agentmaster \x00B7 search your sessions";
    /// <summary>The most sessions one answer lists; the rest are counted ("… and 4 more").</summary>
    inline constexpr size_t kSearchListMax = 30;

    /// <summary>One session a search answer lists: the agent's row (Msg::SearchRow) as the service copies it, with where it stands.</summary>
    struct SearchListing
    {
        /// <summary>The session.</summary>
        std::wstring sessionId;
        /// <summary>Its title ("" = its id's start is shown).</summary>
        std::wstring title;
        /// <summary>Its working folder ("" = not known).</summary>
        std::wstring dir;
        /// <summary>Its last activity (Unix ms; 0 = not known).</summary>
        int64_t lastActivityMs{ 0 };
        /// <summary>The prompts the owner typed in it.</summary>
        int prompts{ 0 };
        /// <summary>The model's one line of evidence for it ("" = none).</summary>
        std::wstring why;
        /// <summary>A tab hosts it now (a pick tells where it is; a closed one is resumed).</summary>
        bool open{ false };
    };

    /// <summary>The Search thread's root post: what it does and how to use it (the answers come as replies under it).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring SearchRootHtml()
    {
        return L"\U0001F50E <b>Search your sessions</b><br>"
               L"Reply here in plain words (\x201Cthe drag crash fix last week\x201D): Claude searches every Claude Code session on the PC "
               L"and lists the ones that fit, numbered, with why.<br>"
               L"Reply with a number to open one: an open session is named with its thread; a closed one is resumed into a tab and gets "
               L"a thread.<br><code>/clear</code> starts the search conversation over.";
    }

    /// <summary>
    /// A search answer (§9.3; Telegram's evidence cards, §21.10, as lines): the model's sentence, then one entry per listed
    /// session — its number, its title (▶ when a tab hosts it), its folder, how long ago it was used, its prompts — with the
    /// model's why under it; past kSearchListMax, a count; then how to pick.
    /// </summary>
    /// <param name="answer">The model's sentence ("" = none).</param>
    /// <param name="rows">The sessions it showed, in its order.</param>
    /// <param name="nowMs">The clock (Unix ms), for "2h ago".</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring SearchAnswerHtml(std::wstring_view answer, const std::vector<SearchListing>& rows, int64_t nowMs)
    {
        std::wstring h = L"\U0001F50E " + (answer.empty() ? std::wstring{ L"<i>No answer text.</i>" } : Msg::TgEscapeHtml(answer));
        const size_t listed = (std::min)(rows.size(), kSearchListMax);
        for (size_t k = 0; k < listed; ++k)
        {
            const SearchListing& r = rows[k];
            const std::wstring title = r.title.empty() ? (r.sessionId.size() > 8 ? r.sessionId.substr(0, 8) : r.sessionId) : Msg::TgOneLineTitle(r.title);
            h += L"<br><b>" + std::to_wstring(k + 1) + L".</b> " + (r.open ? L"\x25B6 " : L"") + L"<b>" + Msg::TgEscapeHtml(title) + L"</b>";
            if (!r.dir.empty())
            {
                h += L" \x00B7 <code>" + Msg::TgEscapeHtml(r.dir) + L"</code>";
            }
            if (r.lastActivityMs > 0)
            {
                h += L" \x00B7 " + Msg::TgShortSpan(nowMs - r.lastActivityMs) + L" ago";
            }
            if (r.prompts > 0)
            {
                h += L" \x00B7 " + std::to_wstring(r.prompts) + (r.prompts == 1 ? L" prompt" : L" prompts");
            }
            if (!r.why.empty())
            {
                h += L"<br>&nbsp;&nbsp;<i>" + Msg::TgEscapeHtml(r.why) + L"</i>";
            }
        }
        if (rows.size() > listed)
        {
            h += L"<br><i>\x2026 and " + std::to_wstring(rows.size() - listed) + L" more: ask more narrowly to see them.</i>";
        }
        if (listed > 0)
        {
            h += L"<br>Reply with a number to open it, or react with its number, " + KeycapEmoji(1) + L" to " + KeycapEmoji(10) +
                 L" (\x25B6 = open in a tab; a closed one is resumed into a tab).";
        }
        return h;
    }

    /// <summary>The start of the watch payload of a search answer ("search:&lt;key&gt;"): the answer takes the number emoji as picks (§15.12).</summary>
    inline constexpr std::wstring_view kSearchAnswerPayloadPrefix = L"search:";
    /// <summary>
    /// How long the newest search answer is watched for the owner's number emoji: six hours. After it, or after a newer
    /// answer, a pick is a typed number (the rows stay known until the next answer or a restart).
    /// </summary>
    inline constexpr int64_t kSearchAnswerWatchMs = 6LL * 60 * 60 * 1000;

    /// <summary>
    /// The watch payload of a search answer. The key names the answer (the run and the answer's count in it): only the
    /// NEWEST answer's rows are known, so an emoji on an older answer, or on one of an earlier run, picks nothing.
    /// </summary>
    /// <param name="key">The answer's key.</param>
    /// <returns>The payload.</returns>
    /// <exception cref="std::bad_alloc">If the payload cannot be allocated.</exception>
    inline std::wstring SearchAnswerPayload(std::wstring_view key)
    {
        return std::wstring{ kSearchAnswerPayloadPrefix } + std::wstring{ key };
    }

    /// <summary>Is a watch's payload a search answer's (SearchAnswerPayload)?</summary>
    /// <param name="payload">The payload.</param>
    /// <returns>True when it starts with the prefix.</returns>
    inline bool IsSearchAnswerPayload(std::wstring_view payload) noexcept
    {
        return payload.substr(0, kSearchAnswerPayloadPrefix.size()) == kSearchAnswerPayloadPrefix;
    }

    /// <summary>The answer to a number emoji on a search answer that is not the newest one (its rows are no longer known).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring SearchOldAnswerHtml()
    {
        return L"<i>That answer is not the newest one: react on the newest answer, or search again.</i>";
    }

    /// <summary>What a reply in the Search thread is (§9.3).</summary>
    enum class SearchReplyKind
    {
        /// <summary>Words: a search request to the agent.</summary>
        Request,
        /// <summary>A number (or a keycap emoji typed): the session with that number in the last answer.</summary>
        Pick,
        /// <summary>/clear or /reset: the search conversation starts over.</summary>
        Clear,
        /// <summary>/help or /start: the root's own text again.</summary>
        Help
    };

    /// <summary>A reply in the Search thread, classified (ClassifySearchReply).</summary>
    struct SearchReply
    {
        /// <summary>What it is.</summary>
        SearchReplyKind kind{ SearchReplyKind::Request };
        /// <summary>The number of a Pick (1 or more); 0 otherwise.</summary>
        int pick{ 0 };
        /// <summary>The request's words (trimmed); "" for the other kinds.</summary>
        std::wstring text;
    };

    /// <summary>
    /// Classifies a reply in the Search thread: "/clear" and "/reset" clear, "/help" and "/start" show help, a lone number 1-999
    /// (a "#" before it allowed) or a keycap emoji picks, anything else is a request. A reply that is only another slash
    /// command is still a request: the model reads it as words.
    /// </summary>
    /// <param name="text">The reply's plain text.</param>
    /// <returns>The classification.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be copied.</exception>
    inline SearchReply ClassifySearchReply(std::wstring_view text)
    {
        SearchReply r;
        const std::wstring t = detail::Trim(text);
        const auto isCommand = [&t](std::wstring_view name) {
            if (t.size() < name.size() + 1 || t[0] != L'/' || t.compare(1, name.size(), name) != 0)
            {
                return false;
            }
            // The word ends there: "/clear", "/clear now", "/clear@bot" — not "/clearly".
            return t.size() == name.size() + 1 || t[name.size() + 1] == L' ' || t[name.size() + 1] == L'@';
        };
        if (isCommand(L"clear") || isCommand(L"reset"))
        {
            r.kind = SearchReplyKind::Clear;
            return r;
        }
        if (isCommand(L"help") || isCommand(L"start"))
        {
            r.kind = SearchReplyKind::Help;
            return r;
        }
        std::wstring_view digits = t;
        if (!digits.empty() && digits.front() == L'#')
        {
            digits.remove_prefix(1);
        }
        if (!digits.empty() && digits.size() <= 3 && std::all_of(digits.begin(), digits.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
        {
            const int n = std::stoi(std::wstring{ digits });
            if (n >= 1)
            {
                r.kind = SearchReplyKind::Pick;
                r.pick = n;
                return r;
            }
        }
        if (const auto keycap = KeycapNumber(t))
        {
            r.kind = SearchReplyKind::Pick;
            r.pick = *keycap;
            return r;
        }
        r.text = t;
        return r;
    }

    // ===== 25. One install per channel, the channel's kind, how much Teams may do, lost capabilities =======================
    //
    // TEAMS_CHANNEL.md §15.3 (D-C13), §15.4, §15.6, §15.10. Everything here decides or formats; TeamsService does the calls.

    /// <summary>An install of Agentmaster as a channel names it (§15.3).</summary>
    struct InstallIdentity
    {
        /// <summary>
        /// Its id: the first 8 hex characters of the SHA-256 of the lowercased computer name, '|', and the profile folder's
        /// normalized path. A lost state file does not change it.
        /// </summary>
        std::wstring id;
        /// <summary>What the owner reads: the computer's name and the profile folder's last segment ("WORK-PC · .agentmaster").</summary>
        std::wstring label;
    };

    /// <summary>
    /// The identity of an install (§15.3), from two facts that outlive a lost state file. The engine allows ONE live
    /// Agentmaster per profile on a machine, so two running installs never share an id; the dev and the production install
    /// of one PC have two profiles, and so two ids.
    /// </summary>
    /// <param name="computerName">The computer's name ("" = not known: the label says "this PC").</param>
    /// <param name="profileDir">The active profile's folder.</param>
    /// <returns>The identity.</returns>
    /// <exception cref="std::bad_alloc">If the texts cannot be allocated.</exception>
    inline InstallIdentity InstallIdentityOf(std::wstring_view computerName, std::wstring_view profileDir)
    {
        // The profile's path in ONE spelling: '\' for every separator, none at the end, ASCII letters lowered (the
        // file system compares without case, and the same folder must give the same id however it was typed).
        std::wstring path;
        path.reserve(profileDir.size());
        for (const wchar_t c : profileDir)
        {
            path.push_back(c == L'/' ? L'\\' : detail::AsciiLower(c));
        }
        while (!path.empty() && (path.back() == L'\\' || detail::IsSpace(path.back())))
        {
            path.pop_back();
        }
        std::wstring name;
        name.reserve(computerName.size());
        for (const wchar_t c : detail::Trim(computerName))
        {
            name.push_back(detail::AsciiLower(c));
        }
        InstallIdentity identity;
        identity.id = Utf16FromUtf8(Sha256Hex(Utf8FromUtf16(name + L"|" + path))).substr(0, 8);
        const size_t slash = path.find_last_of(L'\\');
        // The label keeps the letters as they were typed: it is for the owner's eyes, and decides nothing.
        std::wstring leaf{ profileDir };
        while (!leaf.empty() && (leaf.back() == L'\\' || leaf.back() == L'/' || detail::IsSpace(leaf.back())))
        {
            leaf.pop_back();
        }
        if (slash != std::wstring::npos && slash + 1 < leaf.size())
        {
            leaf = leaf.substr(slash + 1);
        }
        const std::wstring shownName = detail::Trim(computerName);
        identity.label = (shownName.empty() ? std::wstring{ L"this PC" } : shownName) + L" \x00B7 " + (leaf.empty() ? std::wstring{ L"profile" } : leaf);
        return identity;
    }

    /// <summary>🔑 what a lease reply shows after the sign (§15.3).</summary>
    inline constexpr std::wstring_view kLeaseKey = L"\U0001F511";
    /// <summary>The words between an install's label and the time in a lease reply: the reader finds the label by them.</summary>
    inline constexpr std::wstring_view kLeaseHolds = L" holds this channel since ";

    /// <summary>What a lease reply says (§15.3).</summary>
    struct LeaseInfo
    {
        /// <summary>The holding install's id (8 hex characters).</summary>
        std::wstring id;
        /// <summary>Its label ("WORK-PC · .agentmaster").</summary>
        std::wstring label;
        /// <summary>Since when it holds the channel, as the lease says it ("2026-12-23 14:05").</summary>
        std::wstring since;
    };

    /// <summary>
    /// A lease reply (§15.3): "🔑 &lt;label&gt; holds this channel since &lt;time&gt; · &lt;id&gt;". The sender signs it
    /// (⚙️), like every post. It is posted under the legend; the NEWEST one names the install that may work in the channel.
    /// There is no heartbeat: a lease costs one post, and moving it is the owner's click (Take over).
    /// </summary>
    /// <param name="install">The install that takes the channel.</param>
    /// <param name="sinceWord">The time, as the owner reads it.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring LeaseHtml(const InstallIdentity& install, std::wstring_view sinceWord)
    {
        return std::wstring{ kLeaseKey } + L" <b>" + Msg::TgEscapeHtml(install.label) + L"</b>" + std::wstring{ kLeaseHolds } + Msg::TgEscapeHtml(sinceWord) + L" \x00B7 <code>" +
               install.id + L"</code>";
    }

    /// <summary>
    /// Reads a lease reply's plain text back (LeaseHtml's inverse). It must start with Agentmaster's sign and the key, and
    /// end with a middle dot and 8 hex digits; the label is what stands between the key and "holds this channel since".
    /// </summary>
    /// <param name="plainText">The reply's plain text (PlainTextFromTeamsHtml).</param>
    /// <returns>The lease; nothing for a text that is no lease.</returns>
    /// <exception cref="std::bad_alloc">If the texts cannot be allocated.</exception>
    inline std::optional<LeaseInfo> ParseLease(std::wstring_view plainText)
    {
        // Teams may store a space beside an element as a no-break space: one spelling of a space for the searches below.
        std::wstring t{ plainText };
        std::replace(t.begin(), t.end(), L'\x00A0', L' ');
        if (SignOf(t) != kSignAgentmaster)
        {
            return std::nullopt;
        }
        const size_t key = t.find(kLeaseKey);
        if (key == std::wstring::npos || NormalizeEmoji(detail::Trim(std::wstring_view{ t }.substr(0, key))) != NormalizeEmoji(kSignAgentmaster))
        {
            return std::nullopt; // the key must come right after the sign: any other post that names a key is no lease
        }
        const size_t holds = t.find(kLeaseHolds, key);
        const size_t dot = t.rfind(L'\x00B7');
        if (holds == std::wstring::npos || dot == std::wstring::npos || dot < holds + kLeaseHolds.size())
        {
            return std::nullopt;
        }
        LeaseInfo lease;
        lease.label = detail::Trim(std::wstring_view{ t }.substr(key + kLeaseKey.size(), holds - key - kLeaseKey.size()));
        lease.since = detail::Trim(std::wstring_view{ t }.substr(holds + kLeaseHolds.size(), dot - holds - kLeaseHolds.size()));
        lease.id = detail::Trim(std::wstring_view{ t }.substr(dot + 1));
        const bool hexId = lease.id.size() == 8 && std::all_of(lease.id.begin(), lease.id.end(), [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'); });
        if (!hexId || lease.label.empty())
        {
            return std::nullopt;
        }
        return lease;
    }

    /// <summary>
    /// The leases in one page of the legend's replies (`value`, newest first), newest first. Only the OWNER's messages count
    /// (an install posts as the owner; another member of the team cannot write a lease), and a deleted one does not: when the
    /// owner deletes a lease reply in Teams, the lease before it holds again.
    /// </summary>
    /// <param name="body">The page's body.</param>
    /// <param name="ownerId">The owner's object id ("" = not known: no lease counts).</param>
    /// <returns>The leases, newest first.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<LeaseInfo> LeasesInPage(const json::Value& body, std::wstring_view ownerId)
    {
        std::vector<LeaseInfo> out;
        const json::Value* value = body.type == json::Value::Type::Obj ? body.Find(L"value") : nullptr;
        if (!value || value->type != json::Value::Type::Arr || ownerId.empty())
        {
            return out;
        }
        for (const json::Value& r : value->arr)
        {
            const InboundMessage m = ParseInboundMessage(r);
            if (m.deleted || m.messageType != L"message" || m.fromUserId != ownerId)
            {
                continue;
            }
            if (auto lease = ParseLease(m.text))
            {
                out.push_back(std::move(*lease));
            }
        }
        return out;
    }

    /// <summary>Who holds the channel, for one install (§15.3).</summary>
    enum class LeaseVerdict
    {
        /// <summary>No lease is posted: the channel is free, and this install takes it (it posts a lease).</summary>
        Free,
        /// <summary>The newest lease is this install's: it works.</summary>
        Mine,
        /// <summary>The newest lease names another install: this one is silent until the owner presses Take over.</summary>
        Other
    };

    /// <summary>Reads the verdict from the newest lease (§15.3).</summary>
    /// <param name="newest">The newest lease under the legend; nothing when there is none.</param>
    /// <param name="myId">This install's id.</param>
    /// <returns>The verdict.</returns>
    inline LeaseVerdict DecideLease(const std::optional<LeaseInfo>& newest, std::wstring_view myId) noexcept
    {
        if (!newest)
        {
            return LeaseVerdict::Free;
        }
        return newest->id == myId ? LeaseVerdict::Mine : LeaseVerdict::Other;
    }

    /// <summary>What kind of channel the connector was pointed at (Graph's `membershipType`, §15.4).</summary>
    enum class ChannelKind
    {
        /// <summary>Not known: no token could read it.</summary>
        Unknown,
        /// <summary>A private channel: only its members read it.</summary>
        Private,
        /// <summary>A standard channel: open to its whole team.</summary>
        Standard,
        /// <summary>A shared channel: open to people of other teams too.</summary>
        Shared
    };

    /// <summary>A channel's kind from Graph's word. Compared without case; any other word is Unknown.</summary>
    /// <param name="membershipType">"private", "standard" or "shared".</param>
    /// <returns>The kind.</returns>
    inline ChannelKind ChannelKindFromWord(std::wstring_view membershipType) noexcept
    {
        if (detail::EqualsAsciiNoCase(membershipType, L"private"))
        {
            return ChannelKind::Private;
        }
        if (detail::EqualsAsciiNoCase(membershipType, L"standard"))
        {
            return ChannelKind::Standard;
        }
        if (detail::EqualsAsciiNoCase(membershipType, L"shared"))
        {
            return ChannelKind::Shared;
        }
        return ChannelKind::Unknown;
    }

    /// <summary>A kind's word for the status line and the log.</summary>
    /// <param name="kind">The kind.</param>
    /// <returns>The word (a static string).</returns>
    inline const wchar_t* ChannelKindWord(ChannelKind kind) noexcept
    {
        switch (kind)
        {
        case ChannelKind::Private:
            return L"private";
        case ChannelKind::Standard:
            return L"standard";
        case ChannelKind::Shared:
            return L"shared";
        case ChannelKind::Unknown:
        default:
            return L"unknown";
        }
    }

    /// <summary>The channel's own facts: "/v1.0/teams/{team}/channels/{channel}?$select=membershipType" (§15.4).</summary>
    /// <param name="teamId">The team.</param>
    /// <param name="channelId">The channel.</param>
    /// <returns>The path.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    inline std::wstring ChannelFactsPath(std::wstring_view teamId, std::wstring_view channelId)
    {
        return L"/v1.0/teams/" + PathSegment(teamId) + L"/channels/" + PathSegment(channelId) + L"?$select=membershipType";
    }

    /// <summary>
    /// May the connector work in a channel of this kind (§15.4)? A private one, yes. One whose kind nobody could read, yes
    /// (the status line then says that it is not known). A standard or a shared one only with `teamsAllowSharedChannel`:
    /// every post there reads as the owner's own words to people the owner did not choose.
    /// </summary>
    /// <param name="kind">The channel's kind.</param>
    /// <param name="allowShared">teamsAllowSharedChannel.</param>
    /// <returns>True when it may work there.</returns>
    inline bool ChannelKindAllowed(ChannelKind kind, bool allowShared) noexcept
    {
        return kind == ChannelKind::Private || kind == ChannelKind::Unknown || allowShared;
    }

    /// <summary>The app's token, as a bit in a set of token sources (§15.4: which sources were there when the kind was asked).</summary>
    inline constexpr unsigned kSourceBitApp = 1u;
    /// <summary>The Azure CLI's token, as a bit in a set of token sources.</summary>
    inline constexpr unsigned kSourceBitCli = 2u;

    /// <summary>
    /// How long a start waits for a source that the settings name and that is not here yet before it runs with a kind that
    /// nobody could read (§15.4). The Azure CLI's token comes from a background run and the app's from a sign-in; the one
    /// that is late may be the only one that can read the kind, and a start that did not wait would skip the check.
    /// </summary>
    inline constexpr int64_t kKindWaitForSourceMs = 30'000;

    /// <summary>
    /// Is the channel's kind to be asked now (§15.4)? Not without a token. Once at a start. And again for a kind that
    /// nobody could read, when a source is here that was not asked (the owner signed in, the Azure CLI's token arrived). A
    /// kind that Graph named stands for the whole run.
    /// </summary>
    /// <param name="decided">The kind was decided in this run.</param>
    /// <param name="known">The kind as it was decided.</param>
    /// <param name="sourcesHere">The sources that have a token now (kSourceBitApp, kSourceBitCli).</param>
    /// <param name="sourcesAsked">The sources that were there when the kind was decided.</param>
    /// <returns>True when it is asked now.</returns>
    inline bool ShouldAskChannelKind(bool decided, ChannelKind known, unsigned sourcesHere, unsigned sourcesAsked) noexcept
    {
        if (sourcesHere == 0)
        {
            return false; // nothing is signed in yet: nothing works anyway
        }
        if (!decided)
        {
            return true;
        }
        return known == ChannelKind::Unknown && (sourcesHere & ~sourcesAsked) != 0;
    }

    /// <summary>
    /// Does a start wait before it decides "the kind is not known" (§15.4)? Yes while a source that the settings name has
    /// no token yet and the run is younger than kKindWaitForSourceMs. Asked only when nobody here could read the kind.
    /// </summary>
    /// <param name="cliWanted">teamsUseAzureCli.</param>
    /// <param name="appWanted">An app is configured (teamsClientId).</param>
    /// <param name="sourcesHere">The sources that have a token now (kSourceBitApp, kSourceBitCli).</param>
    /// <param name="sinceStartMs">How long the run lasts (ms).</param>
    /// <returns>True when the decision waits.</returns>
    inline bool ShouldWaitForKindSource(bool cliWanted, bool appWanted, unsigned sourcesHere, int64_t sinceStartMs) noexcept
    {
        const bool awaited = (cliWanted && (sourcesHere & kSourceBitCli) == 0) || (appWanted && (sourcesHere & kSourceBitApp) == 0);
        return awaited && sinceStartMs < kKindWaitForSourceMs;
    }

    /// <summary>Where a running connector stands with the start's checks (§15.3, §15.4).</summary>
    enum class Hold
    {
        /// <summary>The checks still run (the channel's kind, the search for a legend, the lease): no work yet.</summary>
        Checking,
        /// <summary>It works: it holds the channel, or it cannot read and only mirrors.</summary>
        Working,
        /// <summary>The channel's kind refused it.</summary>
        NotPrivate,
        /// <summary>Another install holds the channel: it posts nothing and reads nothing.</summary>
        Silent
    };

    /// <summary>The status line's sentence for a connector that runs and does no work (StatusFacts::held; "" while it works).</summary>
    /// <param name="hold">Where it stands.</param>
    /// <param name="kind">The channel's kind (for NotPrivate).</param>
    /// <param name="holder">The install that holds the channel (for Silent).</param>
    /// <returns>The sentence.</returns>
    /// <exception cref="std::bad_alloc">If the sentence cannot be allocated.</exception>
    inline std::wstring HeldLine(Hold hold, ChannelKind kind, const LeaseInfo& holder)
    {
        switch (hold)
        {
        case Hold::Checking:
            return L"checking the channel (its kind, and which install holds it)";
        case Hold::NotPrivate:
            return std::wstring{ L"not started: the channel is " } + ChannelKindWord(kind) +
                   (kind == ChannelKind::Shared ? L" (people of other teams read it)" : L" (its whole team reads it)") +
                   L". Use a private channel, or allow this one (teamsAllowSharedChannel)";
        case Hold::Silent:
            return L"silent: " + (holder.label.empty() ? std::wstring{ L"another install" } : holder.label) + L" holds this channel" +
                   (holder.since.empty() ? std::wstring{} : L" since " + holder.since) + L". Press Take over to work here instead";
        case Hold::Working:
        default:
            return {};
        }
    }

    /// <summary>The status line's notes for a connector that works (StatusFacts::notes): each part starts with " · ".</summary>
    /// <param name="kind">The channel's kind (Unknown is said; a channel that is not private and was allowed is said too).</param>
    /// <param name="inbound">teamsInbound (anything but All is said).</param>
    /// <returns>The notes ("" = nothing to say).</returns>
    /// <exception cref="std::bad_alloc">If the notes cannot be allocated.</exception>
    inline std::wstring StatusNotes(ChannelKind kind, InboundMode inbound)
    {
        std::wstring notes;
        if (kind == ChannelKind::Unknown)
        {
            notes += L" \x00B7 the channel's kind is not known (no token could read it)";
        }
        else if (kind != ChannelKind::Private)
        {
            notes += std::wstring{ L" \x00B7 the channel is " } + ChannelKindWord(kind) + L" (allowed in the settings)";
        }
        if (inbound == InboundMode::Actions)
        {
            notes += L" \x00B7 inbound: emoji actions only (no words from Teams reach Claude)";
        }
        else if (inbound == InboundMode::None)
        {
            notes += L" \x00B7 inbound: none (a mirror: nothing in Teams is read)";
        }
        return notes;
    }

    /// <summary>The answer to a reply in a session's thread while `teamsInbound` is "actions" (§15.6): the words were not sent.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring InboundOffReplyHtml()
    {
        return L"<i>Prompts from Teams are switched off on this PC (teamsInbound: actions): your words were not sent. The emoji on the card still act.</i>";
    }

    /// <summary>
    /// The answer to a new post while `teamsInbound` is "actions" (§15.6): the post's words would be a session's first
    /// prompt, so no session is opened from it.
    /// </summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring InboundOffPostHtml()
    {
        return L"<i>Sessions are not opened from Teams on this PC now (teamsInbound: actions): open it at the PC.</i>";
    }

    /// <summary>The answer to a reply in the Search thread while `teamsInbound` is "actions" (§15.6): the request was not run.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring InboundOffSearchHtml()
    {
        return L"<i>Requests from Teams are switched off on this PC (teamsInbound: actions): this one was not run.</i>";
    }

    /// <summary>The answer to a command under the legend while `teamsInbound` is "actions" (§15.6, §15.12): the command was not run.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring InboundOffLegendHtml()
    {
        return L"<i>Commands from Teams are switched off on this PC (teamsInbound: actions): this one was not run.</i>";
    }

    /// <summary>A capability that is gone for this long is told to the owner (§15.10): a token's renewal or a short loss of the network is not.</summary>
    inline constexpr int64_t kCapabilityLossGraceMs = 2 * 60'000;

    /// <summary>What to tell the owner about one capability — reading, or editing — at a tick (§15.10).</summary>
    enum class CapabilityNotice
    {
        /// <summary>Nothing.</summary>
        None,
        /// <summary>It is lost: told once per loss.</summary>
        Lost,
        /// <summary>It is back after a told loss: told once.</summary>
        Back
    };

    /// <summary>
    /// Decides the notice for one capability (§15.10). A loss is told only when the connector HAD the capability in this
    /// channel at some time (a first start that waits for its sign-in lost nothing), when the loss lasted
    /// kCapabilityLossGraceMs, and once; its end is told once, to an owner who was told the loss.
    /// </summary>
    /// <param name="canNow">The router has a source for it now.</param>
    /// <param name="couldBefore">It worked in this channel at some time (ChannelState::couldRead / couldEdit).</param>
    /// <param name="toldLost">The loss was told and its end was not (ChannelState::toldReadLost / toldEditLost).</param>
    /// <param name="lostSinceMs">Since when it is gone in this run (Unix ms; 0 = it is not gone, or not seen gone yet).</param>
    /// <param name="nowMs">The clock (Unix ms).</param>
    /// <returns>The notice.</returns>
    inline CapabilityNotice DecideCapabilityNotice(bool canNow, bool couldBefore, bool toldLost, int64_t lostSinceMs, int64_t nowMs) noexcept
    {
        if (canNow)
        {
            return toldLost ? CapabilityNotice::Back : CapabilityNotice::None;
        }
        if (couldBefore && !toldLost && lostSinceMs > 0 && nowMs - lostSinceMs >= kCapabilityLossGraceMs)
        {
            return CapabilityNotice::Lost;
        }
        return CapabilityNotice::None;
    }

    /// <summary>The notice that the connector cannot read the channel any more (§15.10): posted under the legend with an @mention.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the notice cannot be allocated.</exception>
    inline std::wstring ReadLostNoticeHtml()
    {
        return std::wstring{ kEmojiWarn } + L" <b>Agentmaster cannot read your replies.</b> Sign in again at the PC (Settings, Messaging, Teams: Sign in). Until then this "
                                            L"channel is a mirror: nothing you write or react here acts.";
    }

    /// <summary>The notice that reading works again, after ReadLostNoticeHtml was posted (§15.10).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the notice cannot be allocated.</exception>
    inline std::wstring ReadBackNoticeHtml()
    {
        return std::wstring{ kEmojiYes } + L" Agentmaster reads your replies again.";
    }

    /// <summary>The notice that the connector cannot edit its posts any more (§15.10): the cards stay as they are.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the notice cannot be allocated.</exception>
    inline std::wstring EditLostNoticeHtml()
    {
        return std::wstring{ kEmojiWarn } + L" Agentmaster cannot edit its posts now (the Azure CLI's sign-in is gone: run <code>az login</code> at the PC). The cards stay "
                                            L"as they are, and a session's state changes are posted as replies.";
    }

    /// <summary>The notice that editing works again, after EditLostNoticeHtml was posted (§15.10).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the notice cannot be allocated.</exception>
    inline std::wstring EditBackNoticeHtml()
    {
        return std::wstring{ kEmojiYes } + L" Agentmaster edits its cards again.";
    }

    /// <summary>
    /// Is a root a legend post (§15.3)? The owner's, a plain message, with the legend's subject and Agentmaster's sign.
    /// At a first start in a channel such a root is adopted instead of posting a second legend, and of two legends the
    /// older one is the legend.
    /// </summary>
    /// <param name="m">The root as the delta gave it.</param>
    /// <param name="ownerId">The owner's object id.</param>
    /// <returns>True for a legend post.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline bool IsLegendRoot(const InboundMessage& m, std::wstring_view ownerId)
    {
        return m.replyToId.empty() && !m.deleted && m.messageType == L"message" && !ownerId.empty() && m.fromUserId == ownerId && m.subject == kLegendSubject &&
               SignOf(m.text) == kSignAgentmaster;
    }

    // ===== 26. The row store: a card's footer, and a lost store's threads found again =======================================
    //
    // TEAMS_CHANNEL.md §15.11. The store itself is the Telegram bot's Msg::StateDb (MessagingStateDb.h), which TeamsService
    // opens, reads and writes; everything here decides or formats, and is tested without a file or a channel.
    //
    // Why threads are "found again": the store is the only record of which root is which session's thread. When it is lost
    // (a new profile folder, a damaged file that was set aside), every open session would get a SECOND thread. So each card
    // names, on its last line, the install that keeps it and its session; a run that starts with no thread row reads the
    // whole channel anyway (the first sync), and takes each of its own cards back as that session's thread.

    /// <summary>
    /// The words between the install's id and the session's characters on a card's last line: the reader finds both by
    /// them (ParseCardFooter). Never change them: a card posted with other words is not found again.
    /// </summary>
    inline constexpr std::wstring_view kCardFooterSession = L" · session ";
    /// <summary>
    /// How long, in one run, new threads wait for the read of the whole channel that looks for this install's cards
    /// (ChannelState::adopting): 10 minutes. A channel of thousands of threads is read in a few (50 roots a request, one
    /// request a second); a read that cannot finish (the reader is gone) must not keep new sessions without a thread for
    /// good, so past this time a session gets a new thread whether or not an old card of it exists.
    /// </summary>
    inline constexpr int64_t kAdoptHoldMaxMs = 10LL * 60'000;

    /// <summary>What a card's last line says (ParseCardFooter).</summary>
    struct CardFooter
    {
        /// <summary>The id of the install that keeps the thread (InstallIdentity::id: 8 hex characters).</summary>
        std::wstring installId;
        /// <summary>That install's label ("WORK-PC · .agentmaster"): for the owner's eyes and the log; it decides nothing.</summary>
        std::wstring label;
        /// <summary>The session id's first 8 characters (all of a shorter id).</summary>
        std::wstring sessionPrefix;
    };

    /// <summary>
    /// A card's last line (§15.11): "&lt;label&gt; · &lt;install id&gt; · session &lt;the session's first 8 characters&gt;", for
    /// example "WORK-PC · .agentmaster · 1a2b3c4d · session 9f8e7d6c". The owner reads which PC and profile host the
    /// session; a run whose store was lost reads whose card it is.
    /// </summary>
    /// <param name="install">The install that posts the card.</param>
    /// <param name="sessionId">The session.</param>
    /// <returns>Plain text (the card's builder escapes it).</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring CardFooterText(const InstallIdentity& install, std::wstring_view sessionId)
    {
        std::wstring line = install.label;
        line += L" · ";
        line += install.id;
        line += kCardFooterSession;
        line += sessionId.substr(0, 8);
        return line;
    }

    /// <summary>
    /// Reads a card's last line back from the card's plain text (CardFooterText's inverse). The LAST " · session " of the
    /// text is taken — the footer is the card's last line, and a title or a first prompt that holds the same words stands
    /// above it. What follows it on its line is the session's characters (1 to 8, none of them white space or a middle
    /// dot); the 8 lower-case hex digits between the middle dot before it and it are the install's id.
    /// </summary>
    /// <param name="plainText">The root's plain text (PlainTextFromTeamsHtml).</param>
    /// <returns>The footer; nothing for a text with no such line (the legend, the Search root, a card of v1).</returns>
    /// <exception cref="std::bad_alloc">If the texts cannot be allocated.</exception>
    inline std::optional<CardFooter> ParseCardFooter(std::wstring_view plainText)
    {
        // Teams may store a space beside an element as a no-break space: one spelling of a space for the searches below.
        std::wstring t{ plainText };
        std::replace(t.begin(), t.end(), L'\x00A0', L' ');
        const size_t marker = t.rfind(kCardFooterSession);
        if (marker == std::wstring::npos)
        {
            return std::nullopt;
        }
        const size_t after = marker + kCardFooterSession.size();
        size_t lineEnd = t.find(L'\n', after);
        if (lineEnd == std::wstring::npos)
        {
            lineEnd = t.size();
        }
        CardFooter footer;
        footer.sessionPrefix = detail::Trim(std::wstring_view{ t }.substr(after, lineEnd - after));
        const bool prefixOk = !footer.sessionPrefix.empty() && footer.sessionPrefix.size() <= 8 &&
                              std::none_of(footer.sessionPrefix.begin(), footer.sessionPrefix.end(), [](wchar_t c) { return detail::IsSpace(c) || c == L'\x00B7'; });
        if (!prefixOk)
        {
            return std::nullopt;
        }
        // The footer's own line, from its start to the marker: "<label> · <install id>".
        const size_t lineBreak = marker == 0 ? std::wstring::npos : t.rfind(L'\n', marker - 1);
        const size_t lineStart = lineBreak == std::wstring::npos ? 0 : lineBreak + 1;
        const std::wstring_view head = std::wstring_view{ t }.substr(lineStart, marker - lineStart);
        const size_t dot = head.rfind(L'\x00B7');
        if (dot == std::wstring_view::npos)
        {
            return std::nullopt;
        }
        footer.installId = detail::Trim(head.substr(dot + 1));
        footer.label = detail::Trim(head.substr(0, dot));
        const bool hexId = footer.installId.size() == 8 &&
                           std::all_of(footer.installId.begin(), footer.installId.end(), [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'); });
        if (!hexId || footer.label.empty())
        {
            return std::nullopt;
        }
        return footer;
    }

    /// <summary>
    /// Does a card found in the channel say that its session is closed (§15.11)? The card's FIRST line is its state line,
    /// and BuildCardHtml writes kCardClosedMark there for a session with no open tab.
    /// </summary>
    /// <param name="plainText">The root's plain text.</param>
    /// <returns>True when the state line says "closed".</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be copied.</exception>
    inline bool CardSaysClosed(std::wstring_view plainText)
    {
        std::wstring line{ plainText.substr(0, plainText.find(L'\n')) };
        std::replace(line.begin(), line.end(), L'\x00A0', L' ');
        return line.find(kCardClosedMark) != std::wstring::npos;
    }

    /// <summary>
    /// The owner's first prompt as a card found in the channel shows it (§9.1, §15.11): a session that a post opened keeps
    /// that post's words on its card, and the card is the only place in the thread that has them. They are what stands
    /// between kCardFirstPromptLead and the card's last two lines (its legend and its footer), without the card's own
    /// notice of a cut prompt.
    /// </summary>
    /// <remarks>
    /// Taken only from a card whose shape is beyond doubt: its second-to-last line must be the legend line (it always
    /// names 📊 status). A card that Teams stored with another line structure gives "" — its first prompt is then left
    /// off the card at the next edit, which loses a line of the card and can never write a wrong line into it.
    /// A card that shows the session's note (§15.12: the owner's own words, above the runner line) gives its first prompt
    /// only from the place the card writes it, the line right after the runner line: a note that holds the prompt's lead
    /// is never read as a first prompt.
    /// </remarks>
    /// <param name="plainText">The root's plain text.</param>
    /// <returns>The words; "" for a card with no first prompt, or one whose shape is not the expected one.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring CardFirstPromptOf(std::wstring_view plainText)
    {
        std::wstring t{ plainText };
        std::replace(t.begin(), t.end(), L'\x00A0', L' ');
        size_t lead = t.find(kCardFirstPromptLead);
        if (lead == std::wstring::npos)
        {
            return {};
        }
        // §15.12: a card may show the session's NOTE above (a line of its own that starts with the note's emoji) — the
        // owner's own words, which could hold the prompt's lead. Under a note the lead is taken only where the card writes
        // it: at the start of the line right after the runner line ("… queued"). The emoji is compared without its
        // selector (Teams may store it either way). A card with no note is read as before.
        if (const size_t noteAt = t.find(L"\n\U0001F5D2"); noteAt != std::wstring::npos && noteAt < lead)
        {
            const std::wstring afterRunner = L" queued\n" + std::wstring{ kCardFirstPromptLead };
            const size_t at = t.find(afterRunner, noteAt);
            if (at == std::wstring::npos)
            {
                return {}; // no first prompt on this card: what looked like its lead is part of the note
            }
            lead = at + afterRunner.size() - kCardFirstPromptLead.size();
        }
        // The card's last two lines are its own: the footer (last) and the legend (before it).
        const size_t footerBreak = t.rfind(L'\n');
        if (footerBreak == std::wstring::npos || footerBreak == 0 || footerBreak <= lead)
        {
            return {};
        }
        const size_t legendBreak = t.rfind(L'\n', footerBreak - 1);
        if (legendBreak == std::wstring::npos || legendBreak <= lead)
        {
            return {};
        }
        const std::wstring_view legendLine = std::wstring_view{ t }.substr(legendBreak + 1, footerBreak - legendBreak - 1);
        if (NormalizeEmoji(legendLine).find(NormalizeEmoji(kEmojiStatus) + L" status") == std::wstring::npos)
        {
            return {}; // not the legend line: the card's lines are not where they are expected
        }
        const size_t from = lead + kCardFirstPromptLead.size();
        std::wstring words = detail::Trim(std::wstring_view{ t }.substr(from, legendBreak - from));
        if (words.size() >= kCardFirstPromptCut.size() && words.compare(words.size() - kCardFirstPromptCut.size(), kCardFirstPromptCut.size(), kCardFirstPromptCut) == 0)
        {
            words.resize(words.size() - kCardFirstPromptCut.size());
        }
        return words;
    }

    /// <summary>
    /// Is a root one of THIS install's session cards (§15.11)? The owner's (an install posts as the owner), a plain
    /// message that was not deleted, with Agentmaster's sign and a footer that names this install.
    /// </summary>
    /// <param name="root">The root as the delta gave it.</param>
    /// <param name="ownerId">The owner's object id ("" = not known: no root counts).</param>
    /// <param name="installId">This install's id (InstallIdentity::id).</param>
    /// <returns>The card's footer; nothing for any other root.</returns>
    /// <exception cref="std::bad_alloc">If the texts cannot be allocated.</exception>
    inline std::optional<CardFooter> OwnCardFooter(const InboundMessage& root, std::wstring_view ownerId, std::wstring_view installId)
    {
        if (!root.replyToId.empty() || root.deleted || root.messageType != L"message" || ownerId.empty() || root.fromUserId != ownerId ||
            SignOf(root.text) != kSignAgentmaster)
        {
            return std::nullopt;
        }
        std::optional<CardFooter> footer = ParseCardFooter(root.text);
        if (!footer || footer->installId != installId)
        {
            return std::nullopt;
        }
        return footer;
    }

    /// <summary>
    /// Is a root a 🔎 Search thread's root (§9.3, §15.11)? The owner's, a plain message, with the Search subject and
    /// Agentmaster's sign. A run whose store was lost takes the youngest one as its Search thread, so no second one is
    /// posted (one install works in a channel, §15.3: any Search root in it is this channel's).
    /// </summary>
    /// <param name="m">The root as the delta gave it.</param>
    /// <param name="ownerId">The owner's object id.</param>
    /// <returns>True for a Search root.</returns>
    /// <exception cref="std::bad_alloc">If a normalized form cannot be allocated.</exception>
    inline bool IsSearchRoot(const InboundMessage& m, std::wstring_view ownerId)
    {
        return m.replyToId.empty() && !m.deleted && m.messageType == L"message" && !ownerId.empty() && m.fromUserId == ownerId && m.subject == kSearchSubject &&
               SignOf(m.text) == kSignAgentmaster;
    }

    /// <summary>A card of this install's that a read of the whole channel found: a thread that may be taken back (§15.11).</summary>
    struct AdoptCandidate
    {
        /// <summary>The card: the thread's root.</summary>
        std::wstring rootId;
        /// <summary>The root's deep link.</summary>
        std::wstring webUrl;
        /// <summary>The root's subject: the card's state line as the channel shows it.</summary>
        std::wstring subject;
        /// <summary>When Graph says the root was written (Unix ms).</summary>
        int64_t createdMs{ 0 };
        /// <summary>When Graph says it last changed (Unix ms; 0 = not said).</summary>
        int64_t changedMs{ 0 };
        /// <summary>The card says "closed" (CardSaysClosed).</summary>
        bool saysClosed{ false };
        /// <summary>The first prompt the card shows (CardFirstPromptOf; "" = none).</summary>
        std::wstring firstPrompt;
        /// <summary>The root's reactions as the read listed them: nothing that is on the card already is an action later.</summary>
        std::vector<Reaction> reactions;
    };

    /// <summary>
    /// Keeps a card as a candidate, by its session's characters (§15.11). Of several cards that name one session (an old
    /// thread whose row had left the store, and the thread made after it) the YOUNGEST is the session's thread; the same
    /// card listed again replaces its own entry (its subject may have changed).
    /// </summary>
    /// <param name="candidates">The candidates, by the session's first characters (changed in place).</param>
    /// <param name="footer">The card's footer (OwnCardFooter).</param>
    /// <param name="root">The card.</param>
    /// <exception cref="std::bad_alloc">If the candidate cannot be kept.</exception>
    inline void NoteAdoptCandidate(std::map<std::wstring, AdoptCandidate>& candidates, const CardFooter& footer, const InboundMessage& root)
    {
        const auto it = candidates.find(footer.sessionPrefix);
        if (it != candidates.end() && it->second.rootId != root.id && it->second.createdMs >= root.createdMs)
        {
            return; // a younger card of this session is kept already
        }
        AdoptCandidate c;
        c.rootId = root.id;
        c.webUrl = root.webUrl;
        c.subject = root.subject;
        c.createdMs = root.createdMs;
        c.changedMs = root.modifiedMs;
        c.saysClosed = CardSaysClosed(root.text);
        c.firstPrompt = CardFirstPromptOf(root.text);
        c.reactions = root.reactions;
        candidates[footer.sessionPrefix] = std::move(c);
    }

    /// <summary>How many of the registry's sessions start with the same 8 characters, and the first of them.</summary>
    struct PrefixMatch
    {
        /// <summary>How many sessions share the characters.</summary>
        size_t count{ 0 };
        /// <summary>The first session that has them (the only one when count is 1).</summary>
        std::wstring id;
    };

    /// <summary>
    /// The registry's session ids by their first 8 characters (§15.11): what a card's footer is looked up in. Built once
    /// per look from SessionRegistry::Ids (ids only: no record is copied).
    /// </summary>
    /// <param name="ids">Every session id the registry knows, open or not.</param>
    /// <returns>The index.</returns>
    /// <exception cref="std::bad_alloc">If the index cannot be allocated.</exception>
    inline std::map<std::wstring, PrefixMatch> SessionPrefixIndex(const std::vector<std::wstring>& ids)
    {
        std::map<std::wstring, PrefixMatch> index;
        for (const std::wstring& id : ids)
        {
            if (id.empty())
            {
                continue;
            }
            PrefixMatch& match = index[id.substr(0, 8)];
            if (match.count == 0)
            {
                match.id = id;
            }
            ++match.count;
        }
        return index;
    }

    /// <summary>What is done with a candidate card at one look (DecideAdoption).</summary>
    enum class AdoptVerdict
    {
        /// <summary>Not now: the registry does not know such a session yet (the fleet loads after the connector starts), or
        /// the session is closed and its card is older than a closed session's row is kept. The candidate stays.</summary>
        Wait,
        /// <summary>The card becomes the session's thread (AdoptedThread).</summary>
        Adopt,
        /// <summary>The candidate goes: two sessions share its characters, or the session has a thread already.</summary>
        Drop
    };

    /// <summary>What decides DecideAdoption.</summary>
    struct AdoptFacts
    {
        /// <summary>How many of the registry's sessions start with the footer's characters (PrefixMatch::count).</summary>
        size_t sessionsWithPrefix{ 0 };
        /// <summary>That session has a thread row already.</summary>
        bool sessionHasThread{ false };
        /// <summary>That session has an open tab now (SessionInfo::live).</summary>
        bool sessionOpen{ false };
        /// <summary>When the card last changed, else when it was written (Graph's times, Unix ms; 0 = not known).</summary>
        int64_t cardChangedMs{ 0 };
        /// <summary>Graph's time now.</summary>
        int64_t graphNowMs{ 0 };
    };

    /// <summary>
    /// Whether a card found in the channel becomes its session's thread now (§15.11). An OPEN session takes its card back
    /// whatever the card's age. A session with no open tab takes it back while the card is younger than
    /// kClosedThreadKeepMs — an older one's row would have left the store anyway — and waits otherwise: opened later in
    /// this run, it still finds its card. A card whose characters two sessions share belongs to nobody (the wrong one of
    /// the two would get the other's thread).
    /// </summary>
    /// <param name="f">The facts.</param>
    /// <returns>The verdict.</returns>
    inline AdoptVerdict DecideAdoption(const AdoptFacts& f) noexcept
    {
        if (f.sessionsWithPrefix == 0)
        {
            return AdoptVerdict::Wait;
        }
        if (f.sessionsWithPrefix > 1 || f.sessionHasThread)
        {
            return AdoptVerdict::Drop;
        }
        if (f.sessionOpen)
        {
            return AdoptVerdict::Adopt;
        }
        const bool olderThanARowIsKept = f.cardChangedMs > 0 && f.graphNowMs - f.cardChangedMs > kClosedThreadKeepMs;
        return olderThanARowIsKept ? AdoptVerdict::Wait : AdoptVerdict::Adopt;
    }

    /// <summary>
    /// The row of a thread that was taken back from a card found in the channel (§15.11): its history counts as replayed
    /// (the thread holds it, from its earlier life), its mirror takes the transcript up at its end, and nothing that was
    /// written under it before now is read (the floor) — neither a reply nor an emoji on the card acts after the fact.
    /// What the card shows is not known (Thread::adopted), but for its state line and whether it said "closed".
    /// </summary>
    /// <param name="sessionId">The session.</param>
    /// <param name="c">The card.</param>
    /// <param name="graphNowMs">Graph's time now: the thread's floor.</param>
    /// <returns>The row.</returns>
    /// <exception cref="std::bad_alloc">If the row cannot be allocated.</exception>
    inline Thread AdoptedThread(const std::wstring& sessionId, const AdoptCandidate& c, int64_t graphNowMs)
    {
        Thread t;
        t.sessionId = sessionId;
        t.rootId = c.rootId;
        t.webUrl = c.webUrl;
        t.createdMs = c.createdMs;
        t.stateLine = c.subject;
        t.adopted = true;
        t.adoptedClosed = c.saysClosed;
        t.firstPrompt = c.firstPrompt;
        t.historyDone = true;
        t.mirrorFromEnd = true;
        t.floorMs = graphNowMs;
        t.rootReactions = c.reactions;
        return t;
    }

    /// <summary>
    /// A run that begins while the read for this install's cards was under way starts that read over (§15.11): the cards a
    /// stopped run had found were only in its memory, and a read that goes on from a saved link would never list them
    /// again. The delta link is cleared, so the first poll reads the channel from its start.
    /// </summary>
    /// <param name="s">The state as it was loaded (changed in place).</param>
    /// <returns>True when the link was cleared (the state is then saved).</returns>
    inline bool ResetForAdoption(ChannelState& s) noexcept
    {
        if (!s.adopting || s.deltaLink.empty())
        {
            return false;
        }
        s.deltaLink.clear();
        return true;
    }

    /// <summary>
    /// The byte after the last line break in the tail of a file (§15.11): where a mirror that takes a transcript up at
    /// its END starts — the end of the last COMPLETE line, so a line that claude is still writing is read whole later.
    /// </summary>
    /// <param name="tail">The file's last bytes.</param>
    /// <param name="tailStart">The offset of the tail's first byte in the file.</param>
    /// <returns>The offset; -1 when the tail holds no line break (the caller reads a longer tail).</returns>
    inline int64_t OffsetAfterLastLineBreak(std::string_view tail, int64_t tailStart) noexcept
    {
        const size_t lineBreak = tail.rfind('\n');
        return lineBreak == std::string_view::npos ? -1 : tailStart + static_cast<int64_t>(lineBreak) + 1;
    }

    // ===== 27. Claude's questions, answered from Teams (TEAMS_CHANNEL.md §15.12; the owner's D-C15) =======================
    //
    // An AskUserQuestion dialog of a session reaches the connector through the ask registry (HooksBridge.h), beside the
    // dialog at the PC, which stays usable: the first answer wins. In the session's thread each question is ONE reply —
    // line 1 "🤖 ❓ Claude asks (1 of 2)" with the alert, line 2 the LEGEND (the owner's "with legend above the question"),
    // then the question and its numbered options. The owner picks by number emoji, or writes: "2: words" is their own
    // answer to question 2, words alone answer the first open question, and "1" or "1,3" names options. One question with
    // one pick is answered by the tap. Several questions, or a question that takes several picks, end with a STEP that
    // shows every answer: ✅ sends them, ❌ cancels the question.
    //
    // The answers are composed exactly as the PC composes them (AskQuestion.h: ComposeAskAnswers, BuildAskAllowLine), so the
    // model reads the very text a PC answer gives it. Everything here decides or formats; TeamsService keeps the open
    // dialogs and talks to the registry.

    /// <summary>How long a question's replies are watched for the owner's emoji: a day, the question hook's own wait.</summary>
    inline constexpr int64_t kQuestionWatchMs = 24LL * 3'600'000;
    /// <summary>
    /// How long a request waits for its session's thread before this connector lets go of it (the Telegram bot's time for a
    /// topic): a session that just became busy gets its thread at the threads' next pass.
    /// </summary>
    inline constexpr int64_t kQuestionNoThreadMs = 30'000;
    /// <summary>
    /// How long a dialog that ended is remembered: the mirror's answer line asks where the answer was given, and an emoji
    /// the owner sets on one of its replies after the end is answered once.
    /// </summary>
    inline constexpr int64_t kQuestionKeepMs = 30LL * 60'000;
    /// <summary>The longest preview one option shows in a question's reply (Claude Code shows 2,000 characters at most; a longer one ends in "…").</summary>
    inline constexpr size_t kQuestionPreviewMaxChars = 1500;
    /// <summary>The longest answer the answers step shows for one question (the step is a view: the words go to Claude whole).</summary>
    inline constexpr size_t kQuestionStepAnswerMaxChars = 300;
    /// <summary>
    /// A result that the transcript dates this long before a decision was handed to the question hook is not that
    /// decision's (QuestionAnsweredNote): Claude Code writes the result 0.01-0.02 s AFTER the hook's answer, on the same
    /// clock, so only a timer's grain needs room.
    /// </summary>
    inline constexpr int64_t kQuestionResultSlackMs = 250;
    /// <summary>ParseQuestionReply: the reply names no question.</summary>
    inline constexpr size_t kNoQuestion = static_cast<size_t>(-1);

    /// <summary>The answers of one dialog so far: its questions and one choice for each (AskQuestion.h's own types).</summary>
    struct QuestionAnswers
    {
        /// <summary>The dialog's questions, as the request carried them.</summary>
        std::vector<Msg::AskQuestion> questions;
        /// <summary>What the owner chose for each question so far (always one entry per question).</summary>
        std::vector<Msg::AskChoice> choices;
    };

    /// <summary>
    /// Does a dialog end with the answers STEP (§15.12)? Several questions, or a question that takes several picks: such a
    /// dialog is sent by the ✅ on the step. A dialog of ONE question with ONE pick has none: the owner's tap, or their
    /// words, answer it at once — as Enter does in the PC's dialog.
    /// </summary>
    /// <param name="questions">The dialog's questions.</param>
    /// <returns>True when the dialog has a step.</returns>
    inline bool QuestionDialogHasStep(const std::vector<Msg::AskQuestion>& questions) noexcept
    {
        if (questions.size() > 1)
        {
            return true;
        }
        for (const Msg::AskQuestion& q : questions)
        {
            if (q.multiSelect)
            {
                return true;
            }
        }
        return false;
    }

    /// <summary>How many of a dialog's questions have an answer (Msg::AskQuestionAnswered: a pick, the owner's words, or a preview question's note).</summary>
    /// <param name="a">The dialog's answers.</param>
    /// <returns>The count.</returns>
    /// <exception cref="std::bad_alloc">If an answer cannot be computed.</exception>
    inline size_t AnsweredQuestionCount(const QuestionAnswers& a)
    {
        size_t answered = 0;
        for (size_t i = 0; i < a.questions.size() && i < a.choices.size(); ++i)
        {
            answered += Msg::AskQuestionAnswered(a.questions[i], a.choices[i]) ? 1 : 0;
        }
        return answered;
    }

    /// <summary>The first question without an answer: the one a reply that names no question is for.</summary>
    /// <param name="a">The dialog's answers.</param>
    /// <returns>Its index; the question count when every question has an answer.</returns>
    /// <exception cref="std::bad_alloc">If an answer cannot be computed.</exception>
    inline size_t FirstOpenQuestion(const QuestionAnswers& a)
    {
        for (size_t i = 0; i < a.questions.size() && i < a.choices.size(); ++i)
        {
            if (!Msg::AskQuestionAnswered(a.questions[i], a.choices[i]))
            {
                return i;
            }
        }
        return a.questions.size();
    }

    /// <summary>
    /// A question reply's LEGEND line (D-C15: "with legend above the question"): which emoji pick, how words are written
    /// for this question, and that the PC's dialog still works. A question of a dialog with several questions takes its
    /// words with its number in front ("2: words"), so that a reply cannot land on the wrong question.
    /// </summary>
    /// <param name="q">The question.</param>
    /// <param name="index">Its place in the dialog, 0-based.</param>
    /// <param name="count">How many questions the dialog has.</param>
    /// <returns>Plain text (the caller escapes it).</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring QuestionLegendLine(const Msg::AskQuestion& q, size_t index, size_t count)
    {
        std::wstring line;
        // A keycap exists for 1 to 10 (KeycapEmoji); an option past the tenth is named by a typed number.
        const size_t withEmoji = (std::min)(q.options.size(), static_cast<size_t>(10));
        if (withEmoji == 1)
        {
            line = KeycapEmoji(1) + L" pick";
        }
        else if (withEmoji > 1)
        {
            line = KeycapEmoji(1) + L"–" + KeycapEmoji(static_cast<int>(withEmoji)) + (q.multiSelect ? std::wstring{ L" pick one or more" } : std::wstring{ L" pick" });
        }
        if (!line.empty())
        {
            line += L" · ";
        }
        line += count > 1 ? L"reply “" + std::to_wstring(index + 1) + L": words” " : std::wstring{ L"reply with words " };
        // A preview question's only free text is its NOTE (the PC's Notes field); any other question takes the owner's own answer.
        line += q.previewLayout ? L"to add a note" : (q.multiSelect ? L"to add your own answer" : L"for your own answer");
        if (count == 1 && !q.multiSelect && q.previewLayout)
        {
            // One preview question has no answers step: a note is sent with the pick, or alone by the ✅ on the question.
            line += L" (" + std::wstring{ kEmojiYes } + L" here sends a note alone)";
        }
        line += L" · the PC's dialog works too";
        return line;
    }

    /// <summary>
    /// One question of a dialog as a reply in the session's thread (§15.12): line 1 "🤖 ❓ Claude asks (1 of 2)" — Claude
    /// asks, so the reply carries Claude's sign (§15.2) —, line 2 the legend, then the question (its header in front) and
    /// its options, numbered as the emoji and a typed number name them, each with its description and its preview.
    /// </summary>
    /// <param name="q">The question.</param>
    /// <param name="index">Its place in the dialog, 0-based.</param>
    /// <param name="count">How many questions the dialog has (the "(1 of 2)" is left out for one).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring AskQuestionPostHtml(const Msg::AskQuestion& q, size_t index, size_t count)
    {
        std::wstring h = std::wstring{ kSignClaude } + L" ❓ <b>Claude asks</b>";
        if (count > 1)
        {
            h += L" (" + std::to_wstring(index + 1) + L" of " + std::to_wstring(count) + L")";
        }
        h += L"<br><i>" + Msg::TgEscapeHtml(QuestionLegendLine(q, index, count)) + L"</i>";
        const std::wstring asked = q.header.empty() ? q.question : q.header + L": " + q.question;
        h += L"<br><b>" + TeamsHtmlFromTelegramHtml(Msg::TgEscapeHtml(asked)) + L"</b>";
        for (size_t o = 0; o < q.options.size(); ++o)
        {
            const Msg::AskOption& option = q.options[o];
            h += L"<br>" + std::to_wstring(o + 1) + L". <b>" + Msg::TgEscapeHtml(option.label) + L"</b>";
            if (!option.description.empty())
            {
                h += L" — " + TeamsHtmlFromTelegramHtml(Msg::TgEscapeHtml(option.description));
            }
            if (option.previewKind == ClaudePreviewKind::Full)
            {
                // The preview as the model wrote it (a mockup, code): a block of its own, its line breaks kept.
                std::wstring preview = option.preview;
                if (preview.size() > kQuestionPreviewMaxChars)
                {
                    preview.resize(kQuestionPreviewMaxChars);
                    if (!preview.empty() && preview.back() >= 0xD800 && preview.back() <= 0xDBFF)
                    {
                        preview.pop_back(); // never end on the first half of a surrogate pair
                    }
                    preview += L"\n…";
                }
                h += L"<pre>" + Msg::TgEscapeHtml(preview) + L"</pre>";
            }
            else if (option.previewKind == ClaudePreviewKind::Withheld)
            {
                h += L"<br><i>" + Msg::TgEscapeHtml(Msg::kAskWithheldPreviewText) + L"</i>"; // the PC's own words for it
            }
        }
        return h;
    }

    /// <summary>
    /// The answers STEP of a dialog (§15.12): every question with its answer so far — "no answer yet" for an open one —
    /// and what ✅ and ❌ do. Posted under the questions, and shown anew whenever an answer changes. A long answer is cut
    /// here (kQuestionStepAnswerMaxChars): the step is a view, and the words go to Claude whole.
    /// </summary>
    /// <param name="a">The dialog's answers.</param>
    /// <returns>Teams HTML (the post builder adds Agentmaster's sign).</returns>
    /// <exception cref="std::bad_alloc">If the step cannot be allocated.</exception>
    inline std::wstring QuestionStepHtml(const QuestionAnswers& a)
    {
        const size_t count = a.questions.size();
        std::wstring h = L"\U0001F4DD <b>Your answers</b> (" + std::to_wstring(AnsweredQuestionCount(a)) + L" of " + std::to_wstring(count) + L")";
        for (size_t i = 0; i < count; ++i)
        {
            const Msg::AskQuestion& q = a.questions[i];
            const Msg::AskChoice choice = i < a.choices.size() ? a.choices[i] : Msg::AskChoice{};
            const std::wstring name = q.header.empty() ? L"Question " + std::to_wstring(i + 1) : q.header;
            const std::wstring answer = Msg::AskAnswerFor(q, choice);
            h += L"<br>" + std::to_wstring(i + 1) + L". " + Msg::TgEscapeHtml(name) + L" — ";
            h += answer.empty() ? std::wstring{ L"<i>no answer yet</i>" } : L"<b>" + Msg::TgEscapeHtml(Msg::detail::AskCut(answer, kQuestionStepAnswerMaxChars)) + L"</b>";
            if (const std::wstring note = q.previewLayout ? Msg::detail::AskJsTrim(choice.note) : std::wstring{}; !note.empty())
            {
                h += L" · \U0001F4DD " + Msg::TgEscapeHtml(Msg::detail::AskCut(note, kQuestionStepAnswerMaxChars));
            }
        }
        h += L"<br>" + std::wstring{ kEmojiYes } + L" send them · " + std::wstring{ kEmojiNo } +
             L" cancel the question (Claude stops this turn and waits for you, as after Esc at the PC)";
        return h;
    }

    /// <summary>A typed reply while a question is open, as ParseQuestionReply read it.</summary>
    struct QuestionReply
    {
        /// <summary>The question the reply names by its number ("2: words"), 0-based; kNoQuestion when it names none.</summary>
        size_t question{ kNoQuestion };
        /// <summary>The option numbers the reply lists (1-based, in the order written) when its words are ONLY numbers ("1", "1,3", "1 3"); empty otherwise.</summary>
        std::vector<int> picks;
        /// <summary>The reply's words without the question's number, trimmed ("" for a reply that is only a number and a colon).</summary>
        std::wstring words;
    };

    /// <summary>
    /// Reads a typed reply while a question is open (§15.12): "2: words" names question 2 and leaves "words"; a reply
    /// without such a number names no question (it is for the first open one); and words that are only numbers, separated
    /// by commas, semicolons or blanks, are option numbers. A number in front that names no question of the dialog is part
    /// of the words ("10: I am not sure" in a dialog of two questions is an answer that starts with "10"), and so is a
    /// number whose colon is followed by a digit ("2:30 works for me" is a time, not question 2).
    /// </summary>
    /// <param name="text">The reply's plain text.</param>
    /// <param name="questionCount">How many questions the dialog has.</param>
    /// <returns>The reply as read. Whether a listed number IS an option of its question is the caller's to check
    /// (ApplyQuestionReply): only then are the numbers picks, and not the owner's own words.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline QuestionReply ParseQuestionReply(std::wstring_view text, size_t questionCount)
    {
        QuestionReply r;
        const std::wstring trimmed = detail::Trim(text);
        r.words = trimmed;
        // "N: words": one or two digits, then a colon (blanks between them allowed).
        size_t at = 0;
        size_t number = 0;
        while (at < trimmed.size() && at < 2 && trimmed[at] >= L'0' && trimmed[at] <= L'9')
        {
            number = number * 10 + static_cast<size_t>(trimmed[at] - L'0');
            ++at;
        }
        if (at > 0)
        {
            size_t colon = at;
            while (colon < trimmed.size() && detail::IsSpace(trimmed[colon]))
            {
                ++colon;
            }
            // A digit right after the colon makes the number a time or a ratio ("2:30", "1:1"), not a question's number.
            const bool digitAfterColon = colon + 1 < trimmed.size() && trimmed[colon + 1] >= L'0' && trimmed[colon + 1] <= L'9';
            if (colon < trimmed.size() && trimmed[colon] == L':' && !digitAfterColon && number >= 1 && number <= questionCount)
            {
                r.question = number - 1;
                r.words = detail::Trim(std::wstring_view{ trimmed }.substr(colon + 1));
            }
        }
        // Only numbers? Each of one or two digits; anything else in the words makes them words.
        std::vector<int> numbers;
        size_t i = 0;
        bool onlyNumbers = !r.words.empty();
        while (onlyNumbers && i < r.words.size())
        {
            const wchar_t c = r.words[i];
            if (c == L',' || c == L';' || detail::IsSpace(c))
            {
                ++i;
                continue;
            }
            if (c < L'0' || c > L'9')
            {
                onlyNumbers = false;
                break;
            }
            int value = 0;
            size_t digits = 0;
            while (i < r.words.size() && r.words[i] >= L'0' && r.words[i] <= L'9')
            {
                value = value * 10 + static_cast<int>(r.words[i] - L'0');
                ++i;
                ++digits;
                if (digits > 2)
                {
                    onlyNumbers = false; // "2024" is no option number: a year, a count — the owner's words
                    break;
                }
            }
            numbers.push_back(value);
        }
        if (onlyNumbers && !numbers.empty())
        {
            r.picks = std::move(numbers);
        }
        return r;
    }

    /// <summary>What a pick or a typed reply did to a dialog's answers.</summary>
    struct QuestionAct
    {
        /// <summary>An answer changed: a dialog with a step shows the step anew.</summary>
        bool changed{ false };
        /// <summary>The dialog is complete by this act (one question, one pick): its answer is sent now.</summary>
        bool send{ false };
        /// <summary>What to answer the owner in the thread (Teams HTML; "" = nothing).</summary>
        std::wstring say;
    };

    /// <summary>
    /// A pick by a number emoji on a question's reply (§15.12). A question of one pick: the option becomes the answer (the
    /// owner's own words are dropped, a note is kept), and a dialog without a step is SENT. A question of several picks:
    /// the option is toggled — a tap on a picked number takes it out —, and a tick joins the END of the picks, because the
    /// PC's answer lists the labels in tick order (AskQuestion.h AskChoice::picks).
    /// </summary>
    /// <param name="a">The dialog's answers (changed in place).</param>
    /// <param name="question">The question, 0-based.</param>
    /// <param name="option">The option's number, 1-based (the keycap's).</param>
    /// <returns>What happened; an option the question does not have changes nothing and says so.</returns>
    /// <exception cref="std::bad_alloc">If a choice cannot grow.</exception>
    inline QuestionAct ApplyQuestionPick(QuestionAnswers& a, size_t question, int option)
    {
        QuestionAct act;
        if (question >= a.questions.size() || question >= a.choices.size())
        {
            return act;
        }
        const Msg::AskQuestion& q = a.questions[question];
        Msg::AskChoice& choice = a.choices[question];
        if (option < 1 || static_cast<size_t>(option) > q.options.size())
        {
            act.say = L"<i>That question has no option " + std::to_wstring(option) + L".</i>";
            return act;
        }
        const size_t index = static_cast<size_t>(option) - 1;
        act.changed = true;
        if (q.multiSelect)
        {
            if (const auto it = std::find(choice.picks.begin(), choice.picks.end(), index); it != choice.picks.end())
            {
                choice.picks.erase(it);
            }
            else
            {
                choice.picks.push_back(index);
            }
            return act;
        }
        choice.picks.assign(1, index);
        choice.otherText.clear();
        act.send = !QuestionDialogHasStep(a.questions);
        return act;
    }

    /// <summary>
    /// A typed reply applied to a dialog's answers (§15.12). Its question: the one it names, else the first open one — and,
    /// in a dialog of ONE question whose question has an answer already, that question (the words then replace or join the
    /// answer). Numbers that are all options of that question are PICKS: one pick's question takes the last one; a
    /// several-picks question gets each one ADDED (a typed number never takes a pick out: writing "1,3" twice gives the
    /// same answer). Any other words are the owner's OWN answer — for a preview question, its NOTE (the PC's Notes field
    /// is such a question's only free text). A dialog without a step is sent by an answer; a note alone sends nothing.
    /// </summary>
    /// <param name="a">The dialog's answers (changed in place).</param>
    /// <param name="r">The reply (ParseQuestionReply).</param>
    /// <returns>What happened, and what to tell the owner when nothing could be done with the reply.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be stored.</exception>
    inline QuestionAct ApplyQuestionReply(QuestionAnswers& a, const QuestionReply& r)
    {
        QuestionAct act;
        const size_t count = (std::min)(a.questions.size(), a.choices.size());
        size_t target = r.question;
        if (target == kNoQuestion)
        {
            target = FirstOpenQuestion(a);
            if (target >= count)
            {
                if (count != 1)
                {
                    act.say = L"<i>Every question has an answer. To change one, write its number first (“2: words”); to send them, react " +
                              std::wstring{ kEmojiYes } + L" on the answers step.</i>";
                    return act;
                }
                target = 0; // one question: the reply is for it, whatever it holds
            }
        }
        if (target >= count)
        {
            return act;
        }
        if (r.words.empty())
        {
            act.say = L"<i>Write the answer after the number (“" + std::to_wstring(target + 1) + L": your words”).</i>";
            return act;
        }
        const Msg::AskQuestion& q = a.questions[target];
        Msg::AskChoice& choice = a.choices[target];
        const bool picksAreOptions = !r.picks.empty() && std::all_of(r.picks.begin(), r.picks.end(), [&q](int n) {
            return n >= 1 && static_cast<size_t>(n) <= q.options.size();
        });
        if (picksAreOptions)
        {
            act.changed = true;
            if (q.multiSelect)
            {
                for (const int n : r.picks)
                {
                    const size_t index = static_cast<size_t>(n) - 1;
                    if (std::find(choice.picks.begin(), choice.picks.end(), index) == choice.picks.end())
                    {
                        choice.picks.push_back(index);
                    }
                }
                return act;
            }
            choice.picks.assign(1, static_cast<size_t>(r.picks.back()) - 1);
            choice.otherText.clear();
            act.send = !QuestionDialogHasStep(a.questions);
            return act;
        }
        if (r.words.size() > Msg::kAskAnswerMaxChars)
        {
            act.say = L"<i>That text is longer than 8,192 characters, the most Claude Code takes as one answer: send a shorter one.</i>";
            return act;
        }
        act.changed = true;
        if (q.previewLayout)
        {
            choice.note = r.words;
            if (!QuestionDialogHasStep(a.questions))
            {
                act.say = L"<i>\U0001F4DD Note added. Pick an option to send it with your pick, or react " + std::wstring{ kEmojiYes } +
                          L" on the question to send the note alone.</i>";
            }
            return act;
        }
        choice.otherText = r.words;
        if (q.multiSelect)
        {
            return act; // it joins the picks: the step shows it, and its ✅ sends
        }
        choice.picks.clear();
        act.send = !QuestionDialogHasStep(a.questions);
        return act;
    }

    /// <summary>What sending a dialog's answers gives: the question hook's decision line, or why nothing is sent.</summary>
    struct QuestionDecision
    {
        /// <summary>The hook's ALLOW line (AskQuestion.h BuildAskAllowLine: ASCII JSON, no line break); "" = nothing is sent.</summary>
        std::string line;
        /// <summary>Why nothing is sent (Teams HTML; "" when `line` is set).</summary>
        std::wstring refusal;
    };

    /// <summary>
    /// The decision for a dialog's answers (§15.12): composed exactly as the PC composes them (Msg::ComposeAskAnswers), and
    /// held to Claude Code's own bounds for an answer from elsewhere (8,192 characters each, 32,768 in all), which its hook
    /// path does not check. Questions without an answer are left out, as the PC leaves them out — but a dialog with NO
    /// answer at all is not sent: an empty answer is a stray ✅, not a decision.
    /// </summary>
    /// <param name="toolInput">The call's input as the request carried it.</param>
    /// <param name="a">The dialog's answers.</param>
    /// <returns>The decision line, or the refusal.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline QuestionDecision BuildQuestionDecision(const json::Value& toolInput, const QuestionAnswers& a)
    {
        QuestionDecision d;
        if (AnsweredQuestionCount(a) == 0)
        {
            d.refusal = L"<i>Nothing is answered yet: pick an option, or reply with your own words.</i>";
            return d;
        }
        json::Value answers;
        json::Value annotations;
        Msg::ComposeAskAnswers(a.questions, a.choices, answers, annotations);
        if (!Msg::AskAnswersWithinBounds(answers))
        {
            d.refusal = L"<i>The answers are too long for Claude Code (8,192 characters each, 32,768 in all): shorten your own answer.</i>";
            return d;
        }
        d.line = Msg::BuildAskAllowLine(toolInput, answers, annotations);
        return d;
    }

    /// <summary>
    /// A dialog's key in its replies' watches: the run it belongs to and the registry's id of its request. A watch that an
    /// EARLIER run saved names a key no dialog of this run has, so an emoji on a question of an earlier run is answered
    /// with "not open here any more" and never acts on another dialog.
    /// </summary>
    /// <param name="runStartMs">When the connector's run started (TeamsService::_startedMs).</param>
    /// <param name="askId">The request's id in the ask registry (unique within the process).</param>
    /// <returns>The key ("73451234-17"): digits and one hyphen, no colon.</returns>
    /// <exception cref="std::bad_alloc">If the key cannot be allocated.</exception>
    inline std::wstring MakeQuestionKey(int64_t runStartMs, uint64_t askId)
    {
        const int64_t run = runStartMs >= 0 ? runStartMs % 100'000'000 : 0;
        return std::to_wstring(run) + L"-" + std::to_wstring(askId);
    }

    /// <summary>Which reply of a dialog a watch is on.</summary>
    struct QuestionWatchRef
    {
        /// <summary>The dialog's key (MakeQuestionKey).</summary>
        std::wstring key;
        /// <summary>The reply is the answers step (it takes ✅ and ❌ only).</summary>
        bool step{ false };
        /// <summary>The question, 0-based, when the reply is a question.</summary>
        size_t question{ 0 };
    };

    /// <summary>The payload of the watch on a question's reply: "&lt;key&gt;:&lt;question number, 0-based&gt;".</summary>
    /// <param name="key">The dialog's key.</param>
    /// <param name="question">The question, 0-based.</param>
    /// <returns>The payload.</returns>
    /// <exception cref="std::bad_alloc">If the payload cannot be allocated.</exception>
    inline std::wstring QuestionWatchPayload(std::wstring_view key, size_t question)
    {
        return std::wstring{ key } + L":" + std::to_wstring(question);
    }

    /// <summary>The payload of the watch on a dialog's answers step: "&lt;key&gt;:step".</summary>
    /// <param name="key">The dialog's key.</param>
    /// <returns>The payload.</returns>
    /// <exception cref="std::bad_alloc">If the payload cannot be allocated.</exception>
    inline std::wstring QuestionStepPayload(std::wstring_view key)
    {
        return std::wstring{ key } + L":step";
    }

    /// <summary>Reads a question watch's payload (QuestionWatchPayload, QuestionStepPayload).</summary>
    /// <param name="payload">The payload.</param>
    /// <returns>The dialog's key and which of its replies the watch is on; nothing for a payload of another form (a watch
    /// an older build saved).</returns>
    /// <exception cref="std::bad_alloc">If the key cannot be allocated.</exception>
    inline std::optional<QuestionWatchRef> ParseQuestionWatchPayload(std::wstring_view payload)
    {
        const size_t colon = payload.rfind(L':');
        if (colon == std::wstring_view::npos || colon == 0 || colon + 1 >= payload.size())
        {
            return std::nullopt;
        }
        QuestionWatchRef ref;
        ref.key = std::wstring{ payload.substr(0, colon) };
        const std::wstring_view rest = payload.substr(colon + 1);
        if (rest == L"step")
        {
            ref.step = true;
            return ref;
        }
        if (rest.size() > 3)
        {
            return std::nullopt; // a question's number has at most three digits here (a dialog has four questions at most)
        }
        size_t number = 0;
        for (const wchar_t c : rest)
        {
            if (c < L'0' || c > L'9')
            {
                return std::nullopt;
            }
            number = number * 10 + static_cast<size_t>(c - L'0');
        }
        ref.question = number;
        return ref;
    }

    /// <summary>
    /// Where an answer was given, for the mirror's answer line (§15.12: "the other connector shows who answered"). The
    /// transcript's result says WHAT was answered, never where. A connector's decision is the answer only when the result
    /// follows it: a result that the transcript dates before the decision was handed to the hook is the PC's (the owner
    /// answered there, and a pick in Teams came a moment too late for the dialog to be told).
    /// </summary>
    /// <param name="byTeams">This connector's decision won the request (AskEntryInfo::answeredBy names it).</param>
    /// <param name="elsewhere">Another connector's decision won it, in words ("in Telegram": HooksBridge.h AskAnsweredWhere); "" = none did.</param>
    /// <param name="decisionMs">When the decision was handed to the hook (the PC's clock, Unix ms; 0 = not known).</param>
    /// <param name="resultMs">The time the transcript gives the result (the same clock; 0 = not known).</param>
    /// <returns>"answered from Teams", "answered in Telegram" or "answered at the PC" (plain text).</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline std::wstring QuestionAnsweredNote(bool byTeams, std::wstring_view elsewhere, int64_t decisionMs, int64_t resultMs)
    {
        const bool decided = byTeams || !elsewhere.empty();
        const bool resultFollowsDecision = decided && (resultMs <= 0 || decisionMs <= 0 || resultMs >= decisionMs - kQuestionResultSlackMs);
        if (!resultFollowsDecision)
        {
            return L"answered at the PC";
        }
        return byTeams ? std::wstring{ L"answered from Teams" } : L"answered " + std::wstring{ elsewhere };
    }

    /// <summary>The answer to an emoji on a question's reply whose dialog this run does not know (an earlier run's, or one forgotten after its end).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring QuestionNotOpenHtml()
    {
        return L"<i>This question is not open here any more: answer it at the PC, if its dialog is still there.</i>";
    }

    /// <summary>The answer to a pick, a ✅ or a typed reply that came after the dialog ended.</summary>
    /// <param name="where">Where it was answered, in words ("in Telegram", "from Teams"); "" = at the PC, or it was closed.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring QuestionTooLateHtml(std::wstring_view where)
    {
        return where.empty() ? std::wstring{ L"<i>Too late: this question was answered or closed at the PC first.</i>" } :
                               L"<i>Too late: this question was answered " + Msg::TgEscapeHtml(where) + L" first.</i>";
    }

    /// <summary>The answer to the ❌ on a question or on its answers step: the PC's Esc was sent.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring QuestionCancelledHtml()
    {
        return std::wstring{ kEmojiNo } + L" <i>Cancelled: Claude stops this turn and waits for you, as after Esc at the PC.</i>";
    }

    // ===== 28. The conversation hold, the automatic restart, /retitle, /note and /btw (TEAMS_CHANNEL.md §15.12; M15) ======

    // ----- The conversation hold (OBSERVER.md §22; the Telegram bot's MESSAGING.md §21.60) -----
    //
    // A managed tab's resume WAITS in its tab while another live claude runs its conversation, and the gate keeps a HELD
    // file while it waits (ConversationHold.h). An owner who sent a prompt to such a session from Teams would see nothing
    // happen. So the connector posts ONE notice per waiting gate into the session's thread, and the owner's ▶️ on the
    // notice writes the GO file that starts the tab anyway. The connector and the gate meet only through the two files:
    // nothing here asks a window.

    /// <summary>A hold's notice that could not be posted is tried again after this long (a refusal must not be asked every pass).</summary>
    inline constexpr int64_t kHoldNoticeRetryMs = 60'000;

    /// <summary>
    /// The notice of a conversation hold (§15.12), one per waiting gate: which claude runs the conversation (its process,
    /// when it started, its folder — as the gate found it), what the tab does by itself, and the emoji that starts it
    /// anyway. Silent (no alert): it explains why nothing runs, and asks nothing of the owner.
    /// </summary>
    /// <param name="file">What the gate's HELD file says.</param>
    /// <returns>Teams HTML (every value of the file escaped).</returns>
    /// <exception cref="std::bad_alloc">If the notice cannot be allocated.</exception>
    inline std::wstring HoldNoticeHtml(const ConversationHoldFile& file)
    {
        std::wstring h = L"⏸\uFE0F <b>Waiting: this conversation already runs in another claude</b><br>pid " + std::to_wstring(file.holderPid);
        if (!file.holderStart.empty())
        {
            h += L", started " + Msg::TgEscapeHtml(file.holderStart);
        }
        if (!file.holderCwd.empty())
        {
            h += L", in <code>" + Msg::TgEscapeHtml(file.holderCwd) + L"</code>";
        }
        h += L". Two agents in one conversation would repeat each other's work, so its tab waits, and starts by itself when that "
             L"claude ends. A prompt sent now waits in the queue until then.<br>React ";
        h += kEmojiStart;
        h += L" on this message to start the tab anyway.";
        return h;
    }

    /// <summary>What a hold notice's watch carries (Watched::payload): the waiting gate's process, in digits.</summary>
    /// <param name="gatePid">The gate's process (ConversationHoldFile::gatePid).</param>
    /// <returns>The payload.</returns>
    /// <exception cref="std::bad_alloc">If the payload cannot be allocated.</exception>
    inline std::wstring HoldWatchPayload(uint32_t gatePid)
    {
        return std::to_wstring(gatePid);
    }

    /// <summary>HoldWatchPayload's inverse: digits only, and within a process id's range.</summary>
    /// <param name="payload">A hold watch's payload.</param>
    /// <returns>The gate's process; 0 for anything that is not such a number (0 is no process: it matches no gate).</returns>
    inline uint32_t HoldGatePidFromPayload(std::wstring_view payload) noexcept
    {
        if (payload.empty())
        {
            return 0;
        }
        uint64_t value = 0;
        for (const wchar_t c : payload)
        {
            if (c < L'0' || c > L'9')
            {
                return 0;
            }
            value = value * 10 + static_cast<uint64_t>(c - L'0');
            if (value > UINT32_MAX)
            {
                return 0;
            }
        }
        return static_cast<uint32_t>(value);
    }

    /// <summary>
    /// What a run remembers about the notice of one session's hold (PlanHoldNotices): which gate it was for, and — when
    /// the post was refused — when it may be tried again. Run memory only: a notice that was posted is known across a
    /// restart by its watch.
    /// </summary>
    struct HoldNoticed
    {
        /// <summary>The waiting gate the notice was made for.</summary>
        uint32_t gatePid{ 0 };
        /// <summary>0 = the notice is queued or posted. Else: its post was refused, and it is not posted again before this time (Unix ms).</summary>
        int64_t retryAtMs{ 0 };
    };

    /// <summary>What one look at the waiting gates asks of the service (PlanHoldNotices).</summary>
    struct HoldNoticePlan
    {
        /// <summary>The sessions whose waiting gate gets its notice now.</summary>
        std::vector<std::wstring> post;
        /// <summary>The notices (message ids) whose hold ended, or whose gate is another one now: watched no longer.</summary>
        std::vector<std::wstring> endWatches;
        /// <summary>The sessions whose remembered notice belongs to a hold that ended: forgotten, so that a NEW hold of the same conversation is told again.</summary>
        std::vector<std::wstring> forget;
    };

    /// <summary>
    /// Decides the hold notices of one pass (§15.12). ONE notice per waiting gate: a gate whose notice is watched has it;
    /// a gate whose notice this run queued, or was refused a moment ago, is not told a second time; a gate of a session
    /// without a thread is looked at again later (an idle session has no thread, and may get one). A watched notice
    /// whose gate no longer waits — it started, its tab closed, the app restarted — ends its watch: its ▶️ would start
    /// nothing.
    /// </summary>
    /// <param name="waiting">The gates that wait now: session id -> the gate's process (never 0).</param>
    /// <param name="watched">Every watched message (only the MessageKind::Hold ones are read).</param>
    /// <param name="noticed">What this run remembers of its notices, by session (HoldNoticed).</param>
    /// <param name="withThread">The waiting sessions that have a thread.</param>
    /// <param name="nowMs">The clock (Unix ms): a refused notice is tried again once its retry time has come.</param>
    /// <returns>What to post, which watches to end, what to forget. `forget` is applied before `post`: a session may be in both.</returns>
    /// <exception cref="std::bad_alloc">If the plan cannot be allocated.</exception>
    inline HoldNoticePlan PlanHoldNotices(const std::map<std::wstring, uint32_t>& waiting, const std::vector<Watched>& watched,
                                          const std::map<std::wstring, HoldNoticed>& noticed, const std::set<std::wstring>& withThread, int64_t nowMs)
    {
        HoldNoticePlan plan;
        std::set<std::wstring> shown; // the sessions whose waiting gate has its watched notice
        for (const Watched& w : watched)
        {
            if (w.kind != MessageKind::Hold)
            {
                continue;
            }
            const auto gate = waiting.find(w.sessionId);
            if (gate != waiting.end() && gate->second == HoldGatePidFromPayload(w.payload))
            {
                shown.insert(w.sessionId);
            }
            else
            {
                plan.endWatches.push_back(w.messageId);
            }
        }
        for (const auto& entry : waiting)
        {
            if (shown.count(entry.first) > 0 || withThread.count(entry.first) == 0)
            {
                continue;
            }
            const auto told = noticed.find(entry.first);
            if (told != noticed.end() && told->second.gatePid == entry.second && (told->second.retryAtMs == 0 || nowMs < told->second.retryAtMs))
            {
                continue; // this gate's notice is on its way (or posted with no watch yet), or was refused a moment ago
            }
            plan.post.push_back(entry.first);
        }
        for (const auto& entry : noticed)
        {
            const auto gate = waiting.find(entry.first);
            if (gate == waiting.end() || gate->second != entry.second.gatePid)
            {
                plan.forget.push_back(entry.first);
            }
        }
        return plan;
    }

    /// <summary>The answer to ▶️ on a hold's notice (§15.12): what the start came to.</summary>
    /// <param name="result">Started (the GO file names the waiting gate), NotWaiting (no gate waits any more) or Failed (the file could not be written).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring HoldStartAnswerHtml(Msg::HoldStartAnywayResult result)
    {
        switch (result)
        {
        case Msg::HoldStartAnywayResult::Started:
            return std::wstring{ kEmojiStart } + L" Starting its tab anyway: two claudes work in this conversation until one of them ends.";
        case Msg::HoldStartAnywayResult::NotWaiting:
            return L"<i>Its tab is not waiting any more: it started, or it was closed.</i>";
        case Msg::HoldStartAnywayResult::Failed:
        default:
            return L"<i>The tab could not be told to start (hooks.log says why). React " + std::wstring{ kEmojiStart } + L" on the notice again to try once more.</i>";
        }
    }

    // ----- The automatic restart's two emoji on the card (HOOKS.md "the automatic restart"; MESSAGING.md §21.62) -----

    /// <summary>
    /// The answer to 🔁 (run the planned automatic restart now) and ✋ (stop it) on a card (§15.12): the hosting window's
    /// word, said as the Telegram card's toast says it (Msg::AutoRestartControlToast) — restarting, continuing in place,
    /// held, stopped, nothing planned, or no answer.
    /// </summary>
    /// <param name="result">The window's answer (Msg::ParseAutoRestartControlResult), or the service's own early verdict.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring AutoRestartAnswerHtml(Msg::AutoRestartControlResult result)
    {
        return Msg::TgEscapeHtml(std::wstring{ Msg::AutoRestartControlToast(result) });
    }

    // ----- /retitle (AI_TITLES.md §12; MESSAGING.md §21.63) -----
    //
    // Teams' own texts where the Telegram bot's name `/rename`, a command a Teams thread does not have. The rest
    // (Msg::RetitleBusyHtml, Msg::RetitleNotTakenHtml) is said as the bot says it.

    /// <summary>The answer to a `/retitle` that renamed the session: the new title, and the one it replaced. The card and the thread's name follow by themselves.</summary>
    /// <param name="from">The title the session had ("" = not known).</param>
    /// <param name="to">The new title.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring RetitleDoneHtml(std::wstring_view from, std::wstring_view to)
    {
        std::wstring h = L"✍\uFE0F New title: <b>" + Msg::TgEscapeHtml(Msg::TgOneLineTitle(to)) + L"</b>";
        if (!from.empty())
        {
            h += L" (it was " + Msg::TgEscapeHtml(Msg::TgOneLineTitle(from)) + L")";
        }
        return h;
    }

    /// <summary>
    /// The answer to a `/retitle` that KEPT the title: why, as the titler put it (a plain sentence), the AI's refused answer
    /// when it had one, and how to go on.
    /// </summary>
    /// <param name="why">AiRetitleOutcome::why (plain text; "" reads as "it could not be done").</param>
    /// <param name="answer">The AI's refused answer (plain text; "" = none, or it only repeats the title the session has).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring RetitleKeptTeamsHtml(std::wstring_view why, std::wstring_view answer)
    {
        const std::wstring_view reason = why.empty() ? std::wstring_view{ L"it could not be done" } : why;
        // A reason that ends its sentence already (Claude Code's own error text often does) gets no second period.
        const bool ended = reason.back() == L'.' || reason.back() == L'!' || reason.back() == L'?' || reason.back() == L'\x2026';
        std::wstring h = L"✍\uFE0F <b>Title kept:</b> " + Msg::TgEscapeHtml(reason) + (ended ? L"" : L".");
        if (!answer.empty())
        {
            h += L"<br>The AI's answer: «" + Msg::TgEscapeHtml(answer) + L"»";
        }
        h += L"<br>Send <code>/retitle</code> again (words after it steer the title: <code>/retitle shorter</code>), or rename the tab at the PC.";
        return h;
    }

    /// <summary>The refusal of `/retitle` for a session that runs Codex: the titler reads a Claude Code conversation.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring RetitleNotClaudeTeamsHtml()
    {
        return L"<code>/retitle</code> reads a Claude Code conversation; this session runs Codex.";
    }

    // ----- /note (SESSION_NOTES.md; MESSAGING.md §21.59) -----
    //
    // The note is the session store's (one value for the PC's editor, the Telegram card and this card). Teams' own texts:
    // the Telegram bot's carry its title-row marker and name its card's buttons.

    /// <summary>The answer to a bare `/note`: the whole note with when it was written, or how to write one.</summary>
    /// <param name="note">The note as stored ("" = none).</param>
    /// <param name="atMs">When it was last saved (Unix ms; 0 = not known: no time is named).</param>
    /// <param name="nowMs">The clock (a time of today is written without its date).</param>
    /// <returns>Teams HTML (the note escaped, its line breaks kept).</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring NoteShowTeamsHtml(std::wstring_view note, int64_t atMs, int64_t nowMs)
    {
        if (note.empty())
        {
            return std::wstring{ kCardNoteLead } + L"<b>No note.</b> <code>/note &lt;text&gt;</code> writes one.";
        }
        std::wstring h = std::wstring{ kCardNoteLead } + L"<b>Note</b>";
        if (atMs > 0)
        {
            h += L" · edited " + Msg::TgEscapeHtml(Msg::TgClockText(atMs, nowMs));
        }
        h += L"<br>" + TextLinesHtml(note);
        return h;
    }

    /// <summary>The usage line of `/note` (a `/note +` with nothing after it).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring NoteUsageTeamsHtml()
    {
        return L"<code>/note</code> shows the note · <code>/note &lt;text&gt;</code> writes it · <code>/note + &lt;text&gt;</code> adds a line · "
               L"<code>/note -</code> removes it.";
    }

    /// <summary>
    /// The answer to a `/note` that changed the note: written, a line added, or removed — and, for a note that lost its tail
    /// to the cap (kMaxSessionNoteLength), that it was cut. The card shows the note from its next edit on.
    /// </summary>
    /// <param name="kind">What the command asked (Set, Append or Remove).</param>
    /// <param name="cut">The cap cut the text.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring NoteWrittenTeamsHtml(Msg::NoteCommandKind kind, bool cut)
    {
        std::wstring h{ kCardNoteLead };
        if (kind == Msg::NoteCommandKind::Remove)
        {
            return h + L"<i>Note removed.</i>";
        }
        h += kind == Msg::NoteCommandKind::Append ? L"<i>Line added to the note (the card shows it)." : L"<i>Note written (the card shows it).";
        if (cut)
        {
            h += L" It was cut: a note keeps its first " + std::to_wstring(kMaxSessionNoteLength) + L" characters.";
        }
        h += L"</i>";
        return h;
    }

    /// <summary>The answer to `/note -` for a session that has no note.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring NoteNothingToRemoveTeamsHtml()
    {
        return std::wstring{ kCardNoteLead } + L"<i>This session has no note.</i>";
    }

    // ----- /btw (MESSAGING.md §21.56): a side question about the session, answered in its thread while it works -----
    //
    // In a Teams thread /btw is a COMMAND only: a reply that merely starts with the words "btw" or "by the way" stays a
    // prompt for Claude (the thread's replies are prompts; the Telegram bot reads those words as a side question, which
    // its owner asked for there). The forms are the bot's (Msg::ParseBtwMessage): /btw <question>, /btw, /btw clear,
    // /btw_clear, /clear_btw and "/clear btw" — the last one read BEFORE the command rules, where a bare /clear would be
    // Claude Code's own.

    /// <summary>The longest answer posted, in characters of Claude's Markdown: a runaway answer is cut with a note, never a flood (the Telegram bot's cap).</summary>
    inline constexpr size_t kBtwAnswerMaxChars = 30'000;
    /// <summary>The most of the question the answer's second line quotes (its first line, cut).</summary>
    inline constexpr size_t kBtwQuestionShownChars = 200;
    /// <summary>The most side questions answered at one time (each may load a whole conversation); one per session keeps its thread in order.</summary>
    inline constexpr size_t kBtwMaxRunning = 2;
    /// <summary>The most side questions that wait for their turn; one more is refused (something is stuck).</summary>
    inline constexpr size_t kBtwMaxWaiting = 16;

    /// <summary>The answer to a bare `/btw`: what it does, how to start over, and how many exchanges the session's btw thread holds.</summary>
    /// <param name="exchanges">The thread's exchanges now.</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    inline std::wstring BtwUsageTeamsHtml(size_t exchanges)
    {
        std::wstring h = L"☁\uFE0F <b>/btw &lt;question&gt;</b> asks a side question about this session, the way Claude Code's own /btw does: "
                         L"Claude answers from what the conversation already holds (no tools, nothing added to the session) while the "
                         L"session keeps working.<br><code>/btw clear</code> starts the btw thread over.<br>";
        h += exchanges == 0 ? std::wstring{ L"This session's btw thread is empty." } :
                              L"This session's btw thread holds " + std::to_wstring(exchanges) + (exchanges == 1 ? L" exchange" : L" exchanges") +
                                  L": each new /btw sees them.";
        return h;
    }

    /// <summary>
    /// A side question's answer as a reply in the thread: Claude's sign (the words are Claude's, §15.2), the header
    /// ("☁️ /btw · 14:02 · #2"), the question it answers (a thread's reply quotes nothing by itself, and several
    /// questions may wait), the answer — Claude's Markdown as Teams HTML —, and a last line that says how it was answered
    /// and what it cost the prompt cache.
    /// </summary>
    /// <param name="question">The owner's question (its first line is quoted, cut at kBtwQuestionShownChars).</param>
    /// <param name="answerMarkdown">The answer (cut here at kBtwAnswerMaxChars, with a note of its full size).</param>
    /// <param name="fallbackNotice">A refusal fallback's notice (another model answered); "" = none.</param>
    /// <param name="answeredAtMs">When the answer came (Unix ms; 0 = no clock in the header).</param>
    /// <param name="number">The exchange's number in the btw thread (1 = the first; shown from 2 on).</param>
    /// <param name="footer">The last line's words (Msg::BtwFooterText; plain text, escaped here).</param>
    /// <param name="synthetic">The answer is Claude Code's placeholder, not the model's words: shown, never kept in the thread.</param>
    /// <returns>Teams HTML, signed.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring BtwAnswerHtml(std::wstring_view question, std::wstring_view answerMarkdown, std::wstring_view fallbackNotice, int64_t answeredAtMs,
                                      size_t number, std::wstring_view footer, bool synthetic)
    {
        std::wstring h = std::wstring{ kSignClaude } + L" ☁\uFE0F <b>/btw</b>";
        if (answeredAtMs > 0)
        {
            // The answer's own time as "now": the clock is "HH:MM" (the reply is posted as it is answered).
            h += L" · " + Msg::TgEscapeHtml(Msg::TgClockText(answeredAtMs, answeredAtMs));
        }
        if (number > 1)
        {
            h += L" · #" + std::to_wstring(number);
        }
        if (const std::wstring asked = Msg::TgFirstLine(question, kBtwQuestionShownChars); !asked.empty())
        {
            h += L"<br><i>“" + Msg::TgEscapeHtml(asked) + L"”</i>";
        }
        if (!fallbackNotice.empty())
        {
            h += L"<br>⚠\uFE0F " + Msg::TgEscapeHtml(fallbackNotice);
        }
        std::wstring body{ answerMarkdown };
        if (body.size() > kBtwAnswerMaxChars)
        {
            // Never inside a surrogate pair (Graph refuses a text that is not valid UTF-16).
            body = std::wstring{ Msg::detail::TgPrefixUnits(answerMarkdown, kBtwAnswerMaxChars) } + L"\n\n… (cut: the answer was " +
                   std::to_wstring(answerMarkdown.size()) + L" characters)";
        }
        h += L"<br>" + TeamsHtmlFromTelegramHtml(Msg::TgMarkdownToHtml(body));
        h += L"<br><i>" + Msg::TgEscapeHtml(footer);
        if (synthetic)
        {
            h += L" · Claude Code's placeholder, not kept in the btw thread";
        }
        h += L"</i>";
        return h;
    }

    /// <summary>The reply when a side question got no answer.</summary>
    /// <param name="error">Why (plain text; "" reads as "no reason given").</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring BtwFailedTeamsHtml(std::wstring_view error)
    {
        return L"⚠\uFE0F <code>/btw</code> got no answer: " + Msg::TgEscapeHtml(error.empty() ? std::wstring_view{ L"no reason given" } : error) + L".";
    }

    /// <summary>The refusal of `/btw` for a session that runs Codex (Claude Code's side question is Claude's alone).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring BtwNotClaudeTeamsHtml()
    {
        return L"☁\uFE0F <code>/btw</code> asks Claude Code about its conversation; this session runs Codex.";
    }

    /// <summary>The reply to `/btw` for a session that has no conversation yet (nothing to ask about).</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring BtwNoConversationTeamsHtml()
    {
        return L"☁\uFE0F There is nothing to ask about yet: this session has no conversation. Send it a message first.";
    }

    /// <summary>The refusal of one more `/btw` while kBtwMaxWaiting already wait.</summary>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
    inline std::wstring BtwTooManyTeamsHtml()
    {
        return L"☁\uFE0F Too many side questions wait for their answer right now: send <code>/btw</code> again in a minute.";
    }

    /// <summary>
    /// The question asked BEFORE a side question that would pay for the whole conversation again (§15.12; the Telegram
    /// bot's "Ask anyway?"): the session's prompt cache most likely expired. The owner's ✅ on it within 60 s asks anyway
    /// (a MessageKind::Confirm watch whose payload is BtwConfirmPayload).
    /// </summary>
    /// <param name="idleMs">How long ago the session's last request was.</param>
    /// <param name="contextTokens">The conversation's size in tokens (0 = not known).</param>
    /// <returns>Teams HTML.</returns>
    /// <exception cref="std::bad_alloc">If the question cannot be allocated.</exception>
    inline std::wstring BtwColdCacheConfirmHtml(int64_t idleMs, int64_t contextTokens)
    {
        std::wstring h = L"☁\uFE0F This session's prompt cache has most likely expired: its last request was " + Msg::TgEscapeHtml(Msg::TgShortSpan(idleMs)) +
                         L" ago, and Claude Code keeps it an hour. This <code>/btw</code> would pay for the whole conversation again";
        if (contextTokens > 0)
        {
            h += L" (~" + Msg::BtwTokenCount(contextTokens) + L" tokens)";
        }
        h += L". React ";
        h += kEmojiYes;
        h += L" within 60 s to ask anyway.";
        return h;
    }

    /// <summary>The word a side question's confirm carries first in its watch's payload (BtwConfirmPayload): no confirmed ACTION has this word (ConfirmWord).</summary>
    inline constexpr std::wstring_view kBtwConfirmWord = L"btw";

    /// <summary>A side question that waits for the owner's ✅ (ParseBtwConfirmPayload).</summary>
    struct BtwConfirm
    {
        /// <summary>The owner's reply that asked ("" = not known): its status emoji is set when the question is taken.</summary>
        std::wstring replyId;
        /// <summary>The question.</summary>
        std::wstring question;
    };

    /// <summary>
    /// The payload of a cold-cache confirm's watch (Watched::payload): the word "btw", the asking reply's id and the
    /// question, each after a unit separator (U+001F: no id holds one, and it is dropped from the question).
    /// </summary>
    /// <param name="replyId">The owner's reply that asked.</param>
    /// <param name="question">The question.</param>
    /// <returns>The payload.</returns>
    /// <exception cref="std::bad_alloc">If the payload cannot be allocated.</exception>
    inline std::wstring BtwConfirmPayload(std::wstring_view replyId, std::wstring_view question)
    {
        std::wstring p{ kBtwConfirmWord };
        p.push_back(L'\x1F');
        for (const wchar_t c : replyId)
        {
            if (c != L'\x1F')
            {
                p.push_back(c);
            }
        }
        p.push_back(L'\x1F');
        p.append(question); // the last field: a separator inside it is part of it
        return p;
    }

    /// <summary>BtwConfirmPayload's inverse.</summary>
    /// <param name="payload">A confirm watch's payload.</param>
    /// <returns>The waiting question; nothing for any other payload (a confirmed action's word, a damaged one, an empty question).</returns>
    /// <exception cref="std::bad_alloc">If the parts cannot be allocated.</exception>
    inline std::optional<BtwConfirm> ParseBtwConfirmPayload(std::wstring_view payload)
    {
        if (payload.size() <= kBtwConfirmWord.size() || payload.substr(0, kBtwConfirmWord.size()) != kBtwConfirmWord || payload[kBtwConfirmWord.size()] != L'\x1F')
        {
            return std::nullopt;
        }
        const size_t idFrom = kBtwConfirmWord.size() + 1;
        const size_t idEnd = payload.find(L'\x1F', idFrom);
        if (idEnd == std::wstring_view::npos)
        {
            return std::nullopt;
        }
        BtwConfirm c;
        c.replyId = std::wstring{ payload.substr(idFrom, idEnd - idFrom) };
        c.question = std::wstring{ payload.substr(idEnd + 1) };
        if (c.question.empty())
        {
            return std::nullopt;
        }
        return c;
    }

    // ===== 29. The cog's channel list, and the PC's notification of a lost reader (TEAMS_CHANNEL.md §15.4, §15.10; M16) ====

    // ----- The channel list (§15.4) -----
    //
    // The cog lists the owner's teams and their channels with each channel's kind, so the team id and the channel id need
    // no typing: one request for the teams (GET /me/joinedTeams) and one per team for its channels (GET
    // /teams/{id}/channels). Both were measured to answer 200 for the Azure CLI's token (§15.14). The list is a
    // convenience: a typed id still works, and the connector's own check of the channel's kind (§15.4) decides at a start.

    /// <summary>
    /// The most teams whose channels the list asks for, one request each: an owner who is in hundreds of teams must not
    /// start hundreds of requests with one click. The teams beyond it are counted as left out, and the cog says so.
    /// </summary>
    inline constexpr size_t kChannelListMaxTeams = 60;
    /// <summary>The most pages of one list that are followed (Graph pages a long list by `@odata.nextLink`).</summary>
    inline constexpr size_t kChannelListMaxPages = 5;
    /// <summary>
    /// How long the list waits for the Azure CLI's token (ms): its first read is a background run of `az`, which takes
    /// seconds and is given 30 s (AzureCliSource).
    /// </summary>
    inline constexpr int64_t kChannelListCliWaitMs = 35'000;
    /// <summary>
    /// How long the list still waits when the Azure CLI's state names a failure (ms). The state is the LAST run's: a new
    /// run that the list's own question started may end well a moment later (the owner ran `az login` and pressed again).
    /// </summary>
    inline constexpr int64_t kChannelListCliFailWaitMs = 6'000;
    /// <summary>The list looks for the Azure CLI's token this often while it waits (ms).</summary>
    inline constexpr int64_t kChannelListCliPollMs = 500;

    /// <summary>One team of the owner's, as GET /me/joinedTeams names it.</summary>
    struct JoinedTeam
    {
        /// <summary>The team's id (a GUID: teamsTeamId).</summary>
        std::wstring id;
        /// <summary>The team's name, as Teams shows it ("" when Graph named none).</summary>
        std::wstring name;
    };

    /// <summary>One channel the owner can pick in the cog (§15.4): the two ids the connector needs, and what the owner reads.</summary>
    struct ChannelChoice
    {
        /// <summary>The team's id (teamsTeamId).</summary>
        std::wstring teamId;
        /// <summary>The team's name.</summary>
        std::wstring teamName;
        /// <summary>The channel's id ("19:…@thread.tacv2": teamsChannelId).</summary>
        std::wstring channelId;
        /// <summary>The channel's name.</summary>
        std::wstring channelName;
        /// <summary>The channel's kind (Graph's membershipType; Unknown when Graph named none).</summary>
        ChannelKind kind{ ChannelKind::Unknown };
    };

    /// <summary>What the cog's channel list came to (TeamsService::ListChannels).</summary>
    struct ChannelListResult
    {
        /// <summary>The channels, in the list's order (SortChannelChoices).</summary>
        std::vector<ChannelChoice> choices;
        /// <summary>The teams whose channels were read.</summary>
        size_t teamsRead{ 0 };
        /// <summary>The teams whose channels could not be read, and the teams beyond kChannelListMaxTeams.</summary>
        size_t teamsLeftOut{ 0 };
        /// <summary>Why there is no list ("" = the teams were listed): no sign-in that can list them, a refusal, no answer. One line.</summary>
        std::wstring problem;
    };

    /// <summary>The owner's teams: "/v1.0/me/joinedTeams" with the two members the list reads.</summary>
    /// <returns>The path.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    inline std::wstring JoinedTeamsPath()
    {
        return L"/v1.0/me/joinedTeams?$select=id,displayName";
    }

    /// <summary>A team's channels: "/v1.0/teams/{team}/channels" with the three members the list reads.</summary>
    /// <param name="teamId">The team.</param>
    /// <returns>The path.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    inline std::wstring TeamChannelsPath(std::wstring_view teamId)
    {
        return L"/v1.0/teams/" + PathSegment(teamId) + L"/channels?$select=id,displayName,membershipType";
    }

    /// <summary>Reads one page of GET /me/joinedTeams. An entry without an id is left out (it could not be asked for its channels).</summary>
    /// <param name="body">The answer's body (`value`: the teams).</param>
    /// <returns>The teams of this page, in Graph's order.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<JoinedTeam> ParseJoinedTeams(const json::Value& body)
    {
        std::vector<JoinedTeam> teams;
        const json::Value* value = body.type == json::Value::Type::Obj ? body.Find(L"value") : nullptr;
        if (!value || value->type != json::Value::Type::Arr)
        {
            return teams;
        }
        teams.reserve(value->arr.size());
        for (const json::Value& t : value->arr)
        {
            if (t.type != json::Value::Type::Obj)
            {
                continue;
            }
            JoinedTeam team;
            team.id = t.StrAt(L"id");
            team.name = t.StrAt(L"displayName");
            if (!team.id.empty())
            {
                teams.push_back(std::move(team));
            }
        }
        return teams;
    }

    /// <summary>Reads one page of GET /teams/{team}/channels. An entry without an id is left out.</summary>
    /// <param name="body">The answer's body (`value`: the channels).</param>
    /// <param name="team">The team that was asked: every channel of the page carries its id and its name.</param>
    /// <returns>The channels of this page, in Graph's order.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<ChannelChoice> ParseTeamChannels(const json::Value& body, const JoinedTeam& team)
    {
        std::vector<ChannelChoice> channels;
        const json::Value* value = body.type == json::Value::Type::Obj ? body.Find(L"value") : nullptr;
        if (!value || value->type != json::Value::Type::Arr)
        {
            return channels;
        }
        channels.reserve(value->arr.size());
        for (const json::Value& c : value->arr)
        {
            if (c.type != json::Value::Type::Obj)
            {
                continue;
            }
            ChannelChoice choice;
            choice.teamId = team.id;
            choice.teamName = team.name;
            choice.channelId = c.StrAt(L"id");
            choice.channelName = c.StrAt(L"displayName");
            choice.kind = ChannelKindFromWord(c.StrAt(L"membershipType"));
            if (!choice.channelId.empty())
            {
                channels.push_back(std::move(choice));
            }
        }
        return channels;
    }

    namespace detail
    {
        /// <summary>Orders two texts with ASCII letters compared without case; texts that differ only in case keep one fixed order.</summary>
        /// <param name="a">One text.</param>
        /// <param name="b">The other.</param>
        /// <returns>True when `a` comes first.</returns>
        inline bool LessAsciiNoCase(std::wstring_view a, std::wstring_view b) noexcept
        {
            const size_t n = (std::min)(a.size(), b.size());
            for (size_t i = 0; i < n; ++i)
            {
                const wchar_t x = AsciiLower(a[i]);
                const wchar_t y = AsciiLower(b[i]);
                if (x != y)
                {
                    return x < y;
                }
            }
            if (a.size() != b.size())
            {
                return a.size() < b.size();
            }
            return a < b; // the same letters: the exact text decides, so the order never depends on the input's order
        }

        /// <summary>A kind's place in the cog's list: the kind the connector wants first.</summary>
        /// <param name="kind">The kind.</param>
        /// <returns>0 for private, then unknown, standard, shared.</returns>
        inline int ChannelKindListRank(ChannelKind kind) noexcept
        {
            switch (kind)
            {
            case ChannelKind::Private:
                return 0;
            case ChannelKind::Unknown:
                return 1;
            case ChannelKind::Standard:
                return 2;
            case ChannelKind::Shared:
            default:
                return 3;
            }
        }
    }

    /// <summary>
    /// Puts the cog's list in its order: the private channels first (the only kind the connector runs in without the
    /// owner's extra switch), then the ones whose kind Graph did not name, the standard and the shared ones; inside a
    /// kind by the team's name, then the channel's name, then the two ids (so two channels with one name keep one order).
    /// </summary>
    /// <param name="choices">The channels (sorted in place).</param>
    inline void SortChannelChoices(std::vector<ChannelChoice>& choices)
    {
        std::sort(choices.begin(), choices.end(), [](const ChannelChoice& a, const ChannelChoice& b) {
            const int ra = detail::ChannelKindListRank(a.kind);
            const int rb = detail::ChannelKindListRank(b.kind);
            if (ra != rb)
            {
                return ra < rb;
            }
            if (a.teamName != b.teamName)
            {
                return detail::LessAsciiNoCase(a.teamName, b.teamName);
            }
            if (a.channelName != b.channelName)
            {
                return detail::LessAsciiNoCase(a.channelName, b.channelName);
            }
            if (a.teamId != b.teamId)
            {
                return a.teamId < b.teamId;
            }
            return a.channelId < b.channelId;
        });
    }

    /// <summary>
    /// A channel's line in the cog's list: "Team › Channel · private". A kind that is not private says who reads it, since
    /// every post there reads as the owner's own words (§15.4); a kind Graph did not name is not worded.
    /// </summary>
    /// <param name="c">The channel.</param>
    /// <returns>The line (plain text).</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring ChannelChoiceLabel(const ChannelChoice& c)
    {
        std::wstring line = c.teamName.empty() ? std::wstring{ L"(a team without a name)" } : c.teamName;
        line += L" › ";
        line += c.channelName.empty() ? std::wstring{ L"(a channel without a name)" } : c.channelName;
        switch (c.kind)
        {
        case ChannelKind::Private:
            line += L" · private";
            break;
        case ChannelKind::Standard:
            line += L" · standard (its whole team reads it)";
            break;
        case ChannelKind::Shared:
            line += L" · shared (people of other teams read it)";
            break;
        case ChannelKind::Unknown:
        default:
            break;
        }
        return line;
    }

    /// <summary>
    /// The cog's line under the channel list: why there is no list, or how many channels it holds, how many of them are
    /// private, and what was left out.
    /// </summary>
    /// <param name="r">What the list came to.</param>
    /// <returns>The line (plain text).</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    inline std::wstring ChannelListSummary(const ChannelListResult& r)
    {
        if (!r.problem.empty())
        {
            return L"No list: " + r.problem;
        }
        size_t privateOnes = 0;
        for (const ChannelChoice& c : r.choices)
        {
            if (c.kind == ChannelKind::Private)
            {
                ++privateOnes;
            }
        }
        std::wstring s = std::to_wstring(r.choices.size()) + (r.choices.size() == 1 ? L" channel" : L" channels") + L" in " + std::to_wstring(r.teamsRead) +
                         (r.teamsRead == 1 ? L" team" : L" teams") + L", " + std::to_wstring(privateOnes) + L" private";
        if (r.teamsLeftOut > 0)
        {
            s += L" · " + std::to_wstring(r.teamsLeftOut) + (r.teamsLeftOut == 1 ? L" team was left out" : L" teams were left out") +
                 L" (not readable, or beyond the first " + std::to_wstring(kChannelListMaxTeams) + L")";
        }
        s += r.choices.empty() ? L". Type the two ids above instead." : L". Pick one: its two ids go into the boxes above (then Save).";
        return s;
    }

    // ----- Take over (§15.3) -----

    /// <summary>
    /// Does the cog offer Take over (§15.3)? Only while the connector RUNS and another install's lease keeps it silent:
    /// then the owner's click moves the channel to this install. While the checks run, while it works, in a channel whose
    /// kind refused it and while it is stopped there is nothing to take, and the button is greyed.
    /// </summary>
    /// <param name="running">The connector's threads run.</param>
    /// <param name="hold">Where it stands with the start's checks.</param>
    /// <returns>True when the button acts.</returns>
    inline bool TakeOverIsOffered(bool running, Hold hold) noexcept
    {
        return running && hold == Hold::Silent;
    }

    // ----- The PC's notification of a lost reader (§15.10) -----
    //
    // When the app's sign-in is lost, the channel goes deaf: the owner's replies and emoji do nothing. The channel is told
    // under the legend (ReadLostNoticeHtml) — which needs a legend and a token that still posts. The PC is told by a
    // notification, which needs neither. Each is told once per loss (ChannelState::toldReadLost, toldReadLostAtPc).

    /// <summary>The title of the PC's notification that the connector cannot read the channel any more.</summary>
    /// <returns>The title (plain text).</returns>
    /// <exception cref="std::bad_alloc">If the title cannot be allocated.</exception>
    inline std::wstring ReadLostPcTitle()
    {
        return L"Agentmaster cannot read your Teams replies";
    }

    /// <summary>The text of the PC's notification that the connector cannot read the channel any more: what to do, and what it means until then.</summary>
    /// <returns>The text (plain text).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring ReadLostPcText()
    {
        return L"Its sign-in to Teams was lost. Open Settings, Messaging, Teams channel and press Sign in. Until then nothing that you write or react in the channel acts.";
    }
}
