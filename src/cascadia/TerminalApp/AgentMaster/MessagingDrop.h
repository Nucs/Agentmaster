// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — FILES dropped in Telegram (MESSAGING.md §21.68). The user's request (2026-12-24): "support file dropping … we can
// actually drop a file with the caption, where the caption is the prompt". Their picks the same day: a file WITHOUT a caption waits
// for their next message ("Wait for my words"), and the copy on the PC is TEMPORARY ("Telegram keeps them for us … so we can download
// temporarily to TEMP with flag for temporary after restart delete").
//
// How a file reaches Claude: it is downloaded to %TEMP%\agentmaster\<4 hex>\ and named in the prompt as an @-mention, `@"<path>"`.
// Measured on Claude Code 2.1.355 (the real TUI, a fake Messages API): the mention stays in the box as typed, the echo equals the
// prompt, an image reaches the model as an image and a text file as its text in the same request, any other type (pdf, docx, zip, mp4,
// a huge log) as the path the model opens itself, also outside the session's folder and in a session that asks for permissions.
// ⚠ Three forms do NOT work, and the rules below keep clear of them:
//   - a bare image path on a line of its own: claude takes the paste for a dropped image, rewrites the box to "[Image #1] …", and the
//     verified delivery refuses a box that is not its prompt;
//   - one file per line: more than 2 line breaks collapse the paste into "[Pasted text #1 …]" (as more than 800 characters do), so
//     every mention goes on ONE line;
//   - a name with right-to-left letters: the box is read back in visual order, so the delivery refuses it (flow defect PQR-K9): the
//     saved name is plain ASCII (SafeDropFileName).
//
// This header is the pure half (no Telegram call, no service, no file access): what a message carries, where it goes, the names, the
// mentions and how a prompt that has them is shown, the texts, and the records' JSON. The m5 suite pins every rule
// (tests_messaging_drop.cpp); the service is Messaging.Drop.cpp. The CAPTION's reading is in MessagingModels.h (ReadDropCaption: it
// needs the command parser there).

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Json.h"
#include "TelegramFormat.h" // TgEscapeHtml, TgFirstLine

namespace Agentmaster::Msg
{
    // ===== limits and marks ===========================================================================================

    /// <summary>The most bytes a bot may download (Bot API getFile: 20 MB). A larger file is refused when it ARRIVES, by Telegram's own size.</summary>
    inline constexpr size_t kDropMaxBytes = 20u << 20;

    /// <summary>
    /// How long an ALBUM stays open for its next item (ms after the last one). Telegram sends an album as one message per file, all
    /// with one media_group_id and no count, so its end can only be told by quiet; the items come within a second of each other.
    /// </summary>
    inline constexpr int64_t kDropAlbumQuietMs = 1500;

    /// <summary>
    /// The same for an album a new thread HELD (§21.17): its hand-over makes one paced Telegram call per message (~1.2 s), so its
    /// items reach the album further apart than live ones.
    /// </summary>
    inline constexpr int64_t kDropHeldAlbumQuietMs = 5000;

    /// <summary>
    /// How many downloaded files the bot remembers (MessagingState::dropFiles) so that one a prompt still waits with can be fetched
    /// from Telegram AGAIN when its temporary copy is gone (a PC restart, a cleaned TEMP). The oldest go first; a prompt that waited
    /// behind that many newer files names a path that may be gone.
    /// </summary>
    inline constexpr size_t kDropFilesRemembered = 80;

    /// <summary>The most characters a saved file keeps of its own name (without the message id and the extension): the prompt must stay short.</summary>
    inline constexpr size_t kDropNameMaxChars = 40;

    /// <summary>
    /// The member the service adds to a dropped file's message when it hands it to the topic's reading as TEXT (the caption and the
    /// mentions): the readings no file can be are skipped (the session's note, a side question, a ❌ / ➕ gesture). "am_" like the
    /// other marks: Telegram never sends such a member.
    /// </summary>
    inline constexpr std::wstring_view kDropMessageKey = L"am_drop";

    /// <summary>The button data of the waiting files' notice: ▶ send them now. Stateless: the topic the button sits in says which files.</summary>
    inline constexpr std::wstring_view kDropCallbackSend = L"fd:send";
    /// <summary>The button data of the waiting files' notice: 🗑 forget them.</summary>
    inline constexpr std::wstring_view kDropCallbackForget = L"fd:drop";

    /// <summary>The folder of %TEMP% that holds the temporary copies; each profile has its own 4-hex-digit folder in it (DropProfileTag).</summary>
    inline constexpr std::wstring_view kDropFolderName = L"agentmaster";

    // ===== what a message carries =====================================================================================

    /// <summary>A file as a Telegram message carries it (DroppedFileOf).</summary>
    struct DroppedFile
    {
        std::wstring fileId; // Telegram's file_id: getFile names the download (it stays valid while the message exists)
        std::wstring uniqueId; // file_unique_id: tells whether an EDIT of the message brought another file
        std::wstring name; // the name it was sent under ("" for a photo: Telegram gives it none)
        std::wstring mime; // its type ("" when unknown): gives a nameless file its extension
        int64_t size{ 0 }; // bytes (0 = unknown: the download is capped anyway)
        bool photo{ false }; // sent as a photo: Telegram's own JPEG copy, without a name
    };

    /// <summary>
    /// The file of a message the user DROPPED: a document (any type, a GIF included), a photo, a video — or an audio file WITH a
    /// caption (the caption says what to do with it). A voice note, a round video and an audio file without a caption are recordings
    /// to transcribe (MessagingVoice.h, VoiceNoteMedia); a sticker, a location, a contact and the like are no file.
    /// </summary>
    /// <param name="msg">The Telegram message.</param>
    /// <returns>The file, or nullopt. A photo gives the largest of its sizes the bot may download.</returns>
    /// <exception cref="std::bad_alloc">If the strings cannot be copied.</exception>
    inline std::optional<DroppedFile> DroppedFileOf(const json::Value& msg)
    {
        if (msg.type != json::Value::Type::Obj || msg.Find(L"voice") || msg.Find(L"video_note"))
        {
            return std::nullopt;
        }
        const auto read = [](const json::Value& media) {
            DroppedFile f;
            f.fileId = media.StrAt(L"file_id");
            f.uniqueId = media.StrAt(L"file_unique_id");
            f.name = media.StrAt(L"file_name");
            f.mime = media.StrAt(L"mime_type");
            f.size = (std::max)(int64_t{ 0 }, media.I64At(L"file_size", 0));
            return f;
        };
        // `document` first: Telegram repeats a GIF (`animation`) as a document, and both name the same file.
        for (const wchar_t* kind : { L"document", L"video", L"audio" })
        {
            const json::Value* media = msg.Find(kind);
            if (!media || media->type != json::Value::Type::Obj)
            {
                continue;
            }
            if (kind == std::wstring_view{ L"audio" } && msg.StrAt(L"caption").empty())
            {
                return std::nullopt; // no words with it: a recording, read as a voice note (§21.43)
            }
            return read(*media);
        }
        const json::Value* sizes = msg.Find(L"photo");
        if (!sizes || sizes->type != json::Value::Type::Arr)
        {
            return std::nullopt;
        }
        std::optional<DroppedFile> best;
        int64_t bestArea = -1;
        for (const auto& size : sizes->arr)
        {
            const int64_t area = size.I64At(L"width", 0) * size.I64At(L"height", 0);
            if (area <= bestArea || size.I64At(L"file_size", 0) > static_cast<int64_t>(kDropMaxBytes))
            {
                continue;
            }
            best = read(size);
            best->photo = true;
            bestArea = area;
        }
        return best;
    }

    /// <summary>
    /// The words a message was written with: its text, or a file's CAPTION. What names a thread opened for it, and what the readers
    /// that only know `text` must ask instead.
    /// </summary>
    /// <param name="msg">The Telegram message.</param>
    /// <returns>The words ("" for a file without a caption).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be copied.</exception>
    inline std::wstring MessageWords(const json::Value& msg)
    {
        std::wstring words = msg.StrAt(L"text");
        return words.empty() ? msg.StrAt(L"caption") : words;
    }

    // ===== where a file goes ==========================================================================================

    /// <summary>Where a dropped file goes (DecideDropRoute): the place a TYPED message of its thread goes.</summary>
    enum class DropRoute
    {
        Take, // a session's topic: downloaded now
        HoldInBind, // a session's topic whose new-thread bind still hands messages over: held behind them
        HoldForNewThread, // a thread no session owns yet: held by its new-thread wizard, downloaded once the session is up
        OpenThread, // the chat's main view: opens a new session's thread, which holds it (as words written there do, §21.48)
        RefuseSearch, // the 🔎 Search topic: it reads words
        RefuseVoiceText, // the 🎤 voice2text topic: it takes words, spoken or typed
        RefuseOrphan, // a recreated topic's old thread, about to be deleted
    };

    /// <summary>
    /// Where a dropped file goes. ⚠ Keep it in step with MessagingService::_handleMessage and DecideVoiceNoteRoute: a thread where a
    /// typed message starts a session must take a file too, and a dedicated topic (Search, voice2text) is never a new session's thread.
    /// </summary>
    /// <param name="hasSession">The thread is a session's topic.</param>
    /// <param name="bindHandingOver">Its new-thread bind still hands messages over (§21.17).</param>
    /// <param name="threadId">The message's thread (0 = the main view).</param>
    /// <param name="searchThread">The 🔎 Search topic (0 = none).</param>
    /// <param name="voiceTextThread">The 🎤 voice2text topic (0 = none).</param>
    /// <param name="orphan">The thread is a recreated topic's old one.</param>
    /// <returns>The route.</returns>
    inline DropRoute DecideDropRoute(bool hasSession, bool bindHandingOver, int64_t threadId, int64_t searchThread, int64_t voiceTextThread, bool orphan) noexcept
    {
        if (hasSession)
        {
            return bindHandingOver ? DropRoute::HoldInBind : DropRoute::Take;
        }
        if (threadId == 0)
        {
            return DropRoute::OpenThread;
        }
        if (threadId == searchThread)
        {
            return DropRoute::RefuseSearch;
        }
        if (threadId == voiceTextThread)
        {
            return DropRoute::RefuseVoiceText;
        }
        return orphan ? DropRoute::RefuseOrphan : DropRoute::HoldForNewThread;
    }

    /// <summary>The answer under a file its thread does not take ("" for a route that takes it). HTML-safe: no markup characters.</summary>
    /// <param name="route">The route.</param>
    /// <returns>The text, or "".</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring DropRouteRefusalText(DropRoute route)
    {
        switch (route)
        {
        case DropRoute::RefuseSearch:
            return L"\U0001F4CE The Search topic reads words only. Send the file in a session's topic, with what to do with it as its caption.";
        case DropRoute::RefuseVoiceText:
            return L"\U0001F4CE This topic takes voice notes and typed words only. Send the file in a session's topic, with what to do with it as its caption.";
        case DropRoute::RefuseOrphan:
            return L"\U0001F4CE This topic is being made again and goes away in a moment; send the file in its new topic.";
        case DropRoute::Take:
        case DropRoute::HoldInBind:
        case DropRoute::HoldForNewThread:
        case DropRoute::OpenThread:
        default:
            return {};
        }
    }

    // ===== the temporary copy's name ==================================================================================

    namespace detail
    {
        /// <summary>One character of a file name as plain ASCII: itself when it is safe, a Latin letter without its accent, else 0.</summary>
        /// <param name="c">A UTF-16 unit.</param>
        /// <returns>The ASCII character; 0 for one that has none (a Hebrew or Chinese letter, an emoji's half, a control, a shell's sign).</returns>
        inline wchar_t DropNameChar(wchar_t c) noexcept
        {
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9'))
            {
                return c;
            }
            // The punctuation that means nothing to PowerShell, bash or an @-mention. The rest ($ ` ! & ; ' " and the like) could make
            // a name that arrived with someone else's file run as a command once a shell line quotes the path.
            if (c == L' ' || c == L'.' || c == L'_' || c == L'-' || c == L'(' || c == L')' || c == L'+' || c == L',')
            {
                return c;
            }
            // U+00C0..U+00FF and U+0100..U+017F, letter by letter ('?' = a sign, not a letter).
            constexpr std::wstring_view latin1 = L"AAAAAAACEEEEIIIIDNOOOOO?OUUUUYTsaaaaaaaceeeeiiiidnooooo?ouuuuyty";
            constexpr std::wstring_view latinA = L"AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
            static_assert(latin1.size() == 0x40 && latinA.size() == 0x80, "one letter per code point of each block");
            wchar_t plain = L'?';
            if (c >= 0x00C0 && c <= 0x00FF)
            {
                plain = latin1[c - 0x00C0];
            }
            else if (c >= 0x0100 && c <= 0x017F)
            {
                plain = latinA[c - 0x0100];
            }
            return plain == L'?' ? wchar_t{ 0 } : plain;
        }

        /// <summary>The extension a file without one gets from its type (the common ones; "" = none: the path then has no extension).</summary>
        /// <param name="mime">The type Telegram gave.</param>
        /// <returns>The extension without its dot.</returns>
        inline std::wstring_view DropExtensionForMime(std::wstring_view mime) noexcept
        {
            constexpr std::pair<std::wstring_view, std::wstring_view> known[] = {
                { L"image/jpeg", L"jpg" }, { L"image/png", L"png" }, { L"image/gif", L"gif" }, { L"image/webp", L"webp" }, { L"image/heic", L"heic" },
                { L"video/mp4", L"mp4" }, { L"video/quicktime", L"mov" }, { L"audio/mpeg", L"mp3" }, { L"audio/mp4", L"m4a" }, { L"audio/ogg", L"ogg" },
                { L"application/pdf", L"pdf" }, { L"application/zip", L"zip" }, { L"application/json", L"json" }, { L"text/plain", L"txt" }, { L"text/csv", L"csv" },
            };
            for (const auto& [type, extension] : known)
            {
                if (type == mime)
                {
                    return extension;
                }
            }
            return {};
        }
    }

    /// <summary>
    /// The name of a file's temporary copy: "&lt;message id&gt;-&lt;its own name&gt;.&lt;ext&gt;", plain ASCII — "18391-invoice.pdf"; a photo, or a
    /// name with no letter ASCII can write, is the id alone ("18391.jpg"). The id keeps two files of one name apart (and makes a
    /// device name such as CON impossible). ASCII because a Hebrew letter in the prompt makes its delivery impossible (this file's
    /// header); no shell sign, because the name may come from someone else's file and ends up in Claude's shell commands.
    /// </summary>
    /// <param name="messageId">The Telegram message that carried it.</param>
    /// <param name="f">The file.</param>
    /// <returns>The leaf name (never empty, no path separator).</returns>
    /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
    inline std::wstring SafeDropFileName(int64_t messageId, const DroppedFile& f)
    {
        // The extension: the letters and digits after the last dot (at most ten), as sent; else the type's.
        std::wstring_view stem = f.name;
        std::wstring extension;
        if (const size_t dot = f.name.rfind(L'.'); dot != std::wstring::npos)
        {
            const std::wstring_view tail = std::wstring_view{ f.name }.substr(dot + 1);
            const bool plain = !tail.empty() && tail.size() <= 10 && std::all_of(tail.begin(), tail.end(), [](wchar_t c) {
                return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9');
            });
            if (plain)
            {
                extension = std::wstring{ tail };
                stem = stem.substr(0, dot);
            }
        }
        if (extension.empty())
        {
            extension = f.photo ? std::wstring{ L"jpg" } : std::wstring{ detail::DropExtensionForMime(f.mime) };
        }
        std::wstring kept;
        bool letters = false;
        for (const wchar_t c : stem)
        {
            if (c >= 0x0300 && c <= 0x036F)
            {
                continue; // a combining accent of a decomposed name (macOS, iOS): its letter came before it
            }
            const wchar_t plain = detail::DropNameChar(c);
            const wchar_t put = plain == 0 ? L'_' : plain;
            if ((put == L' ' || put == L'_') && (kept.empty() || kept.back() == L' ' || kept.back() == L'_'))
            {
                continue; // no name starts with a gap, and a run of dropped characters is one
            }
            letters = letters || (put != L' ' && put != L'_' && put != L'.' && put != L'-' && put != L'(' && put != L')' && put != L'+' && put != L',');
            kept += put;
            if (kept.size() >= kDropNameMaxChars)
            {
                break;
            }
        }
        while (!kept.empty() && (kept.back() == L' ' || kept.back() == L'_' || kept.back() == L'.'))
        {
            kept.pop_back(); // Windows drops a trailing dot or space from a name, and the prompt's path must be the file's
        }
        std::wstring out = std::to_wstring(messageId);
        if (letters)
        {
            out += L"-" + kept;
        }
        return extension.empty() ? out : out + L"." + extension;
    }

    /// <summary>
    /// The 4 hex digits that name a profile's folder in %TEMP%\agentmaster, so the bots of two installs (production, dev), whose
    /// message ids are counted apart, never write one file over the other's.
    /// </summary>
    /// <param name="profileDir">The profile's folder.</param>
    /// <returns>Four lower-case hex digits; the same for the same folder in any letter case.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring DropProfileTag(std::wstring_view profileDir)
    {
        uint32_t h = 2166136261u; // FNV-1a: a stable name, not a secret
        for (wchar_t c : profileDir)
        {
            c = c == L'/' ? L'\\' : (c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c);
            h = (h ^ static_cast<uint32_t>(c)) * 16777619u;
        }
        h ^= h >> 16;
        std::wstring out;
        for (int shift = 12; shift >= 0; shift -= 4)
        {
            out += L"0123456789abcdef"[(h >> shift) & 0xF];
        }
        return out;
    }

    /// <summary>
    /// Is a temporary copy left from before the PC last started? Those are deleted when the bot starts (the user's "after restart
    /// delete"). A minute of margin: a clock that was set after the boot moves the boot time this is compared with.
    /// </summary>
    /// <param name="writtenUnixMs">When the copy was written.</param>
    /// <param name="bootUnixMs">When Windows started.</param>
    /// <returns>True when it goes.</returns>
    inline bool DropCopyIsFromBeforeBoot(int64_t writtenUnixMs, int64_t bootUnixMs) noexcept
    {
        return writtenUnixMs + 60 * 1000 < bootUnixMs;
    }

    // ===== the prompt =================================================================================================

    /// <summary>One file mention found in a prompt (FindDropMentions).</summary>
    struct DropMention
    {
        size_t begin{ 0 }; // where `@"` starts
        size_t end{ 0 }; // one past its closing quote
        std::wstring path; // the path between the quotes
    };

    /// <summary>
    /// The mentions of dropped files in a prompt, in order: `@"…\agentmaster\&lt;4 hex&gt;\&lt;name&gt;"`. Any other mention (one typed at the
    /// PC) is left alone: only ours are shown by name, kept by an edit and fetched again.
    /// </summary>
    /// <param name="text">The prompt.</param>
    /// <returns>The mentions (empty for a prompt without files).</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<DropMention> FindDropMentions(std::wstring_view text)
    {
        std::vector<DropMention> out;
        size_t at = 0;
        while ((at = text.find(L"@\"", at)) != std::wstring_view::npos)
        {
            const size_t close = text.find_first_of(L"\"\r\n", at + 2);
            if (close == std::wstring_view::npos || text[close] != L'"')
            {
                at += 2; // an unclosed quote: no mention
                continue;
            }
            const std::wstring_view path = text.substr(at + 2, close - at - 2);
            const size_t leaf = path.rfind(L'\\');
            const size_t tag = leaf == std::wstring_view::npos || leaf == 0 ? std::wstring_view::npos : path.rfind(L'\\', leaf - 1);
            const size_t root = tag == std::wstring_view::npos || tag == 0 ? std::wstring_view::npos : path.rfind(L'\\', tag - 1);
            const bool ours = root != std::wstring_view::npos && leaf + 1 < path.size() && path.substr(root + 1, tag - root - 1) == kDropFolderName && leaf - tag == 5 &&
                              path.substr(tag + 1, 4).find_first_not_of(L"0123456789abcdef") == std::wstring_view::npos;
            if (ours)
            {
                out.push_back(DropMention{ at, close + 1, std::wstring{ path } });
            }
            at = close + 1;
        }
        return out;
    }

    /// <summary>
    /// A prompt with files put after its words: the words, a line break, every mention on ONE line. A text that has mentions already
    /// gets the new ones behind them. One line and one break on purpose: a third line break would collapse the paste (this file's
    /// header), so a caption of two lines still goes in as typed.
    /// </summary>
    /// <param name="text">The words ("" = the files alone).</param>
    /// <param name="paths">The files' temporary copies.</param>
    /// <returns>The prompt.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring AddDropMentions(std::wstring_view text, const std::vector<std::wstring>& paths)
    {
        std::wstring out{ text };
        while (!out.empty() && (out.back() == L'\n' || out.back() == L'\r' || out.back() == L' ' || out.back() == L'\t'))
        {
            out.pop_back();
        }
        const std::vector<DropMention> had = FindDropMentions(out);
        bool sameLine = !had.empty() && had.back().end == out.size();
        for (const auto& path : paths)
        {
            if (!out.empty())
            {
                out += sameLine ? L' ' : L'\n';
            }
            out += L"@\"" + path + L"\"";
            sameLine = true;
        }
        return out;
    }

    /// <summary>
    /// What an EDITED caption makes of a waiting prompt: the new words, with the files the prompt already has. A prompt without files
    /// becomes the new words, as any edit does.
    /// </summary>
    /// <param name="prompt">The prompt as it waits.</param>
    /// <param name="words">The new words.</param>
    /// <returns>The prompt with its new words.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring ReplaceDropWords(std::wstring_view prompt, std::wstring_view words)
    {
        std::vector<std::wstring> paths;
        for (auto& m : FindDropMentions(prompt))
        {
            paths.push_back(std::move(m.path));
        }
        return paths.empty() ? std::wstring{ words } : AddDropMentions(words, paths);
    }

    /// <summary>A dropped file's name as the user knows it, from its temporary copy's path: "invoice.pdf"; "photo" for a nameless picture.</summary>
    /// <param name="path">The copy's path (or its leaf).</param>
    /// <returns>The name (never empty).</returns>
    /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
    inline std::wstring DropNameOfPath(std::wstring_view path)
    {
        std::wstring_view leaf = path.substr(path.find_last_of(L"\\/") == std::wstring_view::npos ? 0 : path.find_last_of(L"\\/") + 1);
        const size_t digits = leaf.find_first_not_of(L"0123456789");
        if (digits != std::wstring_view::npos && digits > 0 && leaf[digits] == L'-' && digits + 1 < leaf.size())
        {
            return std::wstring{ leaf.substr(digits + 1) };
        }
        const bool idAlone = digits == std::wstring_view::npos || (digits > 0 && leaf[digits] == L'.');
        if (!idAlone)
        {
            return std::wstring{ leaf };
        }
        const std::wstring_view extension = digits == std::wstring_view::npos ? std::wstring_view{} : leaf.substr(digits);
        return extension == L".jpg" ? std::wstring{ L"photo" } : L"file" + std::wstring{ extension };
    }

    /// <summary>
    /// A prompt as TELEGRAM shows it: each dropped file as "📎 invoice.pdf" instead of its long temporary path. The prompt itself is
    /// never changed by this — Claude gets the path. A text without dropped files comes back as it is.
    /// </summary>
    /// <param name="text">The prompt.</param>
    /// <returns>The text to show (not escaped).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring DropTextForDisplay(std::wstring_view text)
    {
        const std::vector<DropMention> mentions = FindDropMentions(text);
        if (mentions.empty())
        {
            return std::wstring{ text };
        }
        std::wstring out;
        size_t from = 0;
        for (const auto& m : mentions)
        {
            out.append(text.substr(from, m.begin - from));
            out += L"\U0001F4CE " + DropNameOfPath(m.path);
            from = m.end;
        }
        out.append(text.substr(from));
        return out;
    }

    // ===== the records ================================================================================================

    /// <summary>A dropped file with its temporary copy, as the bot keeps it (waiting files, and the ones it can fetch again).</summary>
    struct DropFile
    {
        int64_t messageId{ 0 }; // the message that carried it
        std::wstring fileId; // Telegram's file_id
        std::wstring uniqueId; // Telegram's file_unique_id
        std::wstring name; // its own name, for the texts ("" = a photo)
        std::wstring path; // the temporary copy
        bool eyes{ false }; // its message wears the bot's 👀 (an album's first message only), taken off once its prompt is queued
    };

    /// <summary>The files that WAIT in one topic for the user's words (MessagingState::waitingDrops, by thread).</summary>
    struct WaitingDrop
    {
        std::wstring sessionId; // whose topic it is: finds the topic again when it is made anew (MoveWaitingDrop)
        std::vector<DropFile> files; // what waits, in the order it was sent
        std::wstring words; // words that came with files of which some could not be taken: they wait for the user's OK ("" = none)
        int64_t noticeId{ 0 }; // the bot's notice with ▶ and 🗑 (0 = none yet, -1 = its post is on its way)
        int64_t noticeAtMs{ 0 }; // when that notice was posted (a bot can delete its message for 48 hours only)
        // In memory only: what the notice must still say.
        uint64_t serial{ 0 }; // which waiting this is (a new one of the same topic has another): a late answer to an old notice is told apart
        bool noticeDue{ true }; // post the notice (anew): the files changed since the last one, or none was posted
        std::vector<std::wstring> failed; // the files that could not be taken, as "name: why" (said once, by the next notice)
    };

    /// <summary>A file's record as JSON (DropFilesFromJson reads it).</summary>
    /// <param name="files">The files.</param>
    /// <returns>An array (empty for none).</returns>
    /// <exception cref="std::bad_alloc">If the document cannot be allocated.</exception>
    inline json::Value DropFilesToJson(const std::vector<DropFile>& files)
    {
        auto arr = json::Value::MkArr();
        for (const auto& f : files)
        {
            auto o = json::Value::MkObj();
            o.Set(L"messageId", json::Value::MkNum(static_cast<double>(f.messageId)));
            o.Set(L"fileId", json::Value::MkStr(f.fileId));
            o.Set(L"uniqueId", json::Value::MkStr(f.uniqueId));
            o.Set(L"name", json::Value::MkStr(f.name));
            o.Set(L"path", json::Value::MkStr(f.path));
            if (f.eyes)
            {
                o.Set(L"eyes", json::Value::MkBool(true));
            }
            arr.Push(std::move(o));
        }
        return arr;
    }

    /// <summary>Reads files back. One without a path or a file_id is dropped: it names nothing the bot could use.</summary>
    /// <param name="v">DropFilesToJson's array, or null.</param>
    /// <returns>The files.</returns>
    /// <exception cref="std::bad_alloc">If the records cannot be allocated.</exception>
    inline std::vector<DropFile> DropFilesFromJson(const json::Value* v)
    {
        std::vector<DropFile> out;
        if (!v || v->type != json::Value::Type::Arr)
        {
            return out;
        }
        for (const auto& o : v->arr)
        {
            DropFile f;
            f.messageId = o.I64At(L"messageId", 0);
            f.fileId = o.StrAt(L"fileId");
            f.uniqueId = o.StrAt(L"uniqueId");
            f.name = o.StrAt(L"name");
            f.path = o.StrAt(L"path");
            f.eyes = o.BoolAt(L"eyes", false);
            if (!f.path.empty() && !f.fileId.empty())
            {
                out.push_back(std::move(f));
            }
        }
        return out;
    }

    /// <summary>The waiting files as JSON: an array of {thread, session, words, notice, noticeAt, files}.</summary>
    /// <param name="waiting">The waiting files by topic.</param>
    /// <returns>An array (empty for none).</returns>
    /// <exception cref="std::bad_alloc">If the document cannot be allocated.</exception>
    inline json::Value WaitingDropsToJson(const std::map<int64_t, WaitingDrop>& waiting)
    {
        auto arr = json::Value::MkArr();
        for (const auto& [thread, w] : waiting)
        {
            auto o = json::Value::MkObj();
            o.Set(L"thread", json::Value::MkNum(static_cast<double>(thread)));
            o.Set(L"session", json::Value::MkStr(w.sessionId));
            o.Set(L"words", json::Value::MkStr(w.words));
            // A notice still on its way is written as none: after a restart its answer never comes, and a new one is posted.
            o.Set(L"notice", json::Value::MkNum(static_cast<double>(w.noticeId > 0 ? w.noticeId : 0)));
            o.Set(L"noticeAt", json::Value::MkNum(static_cast<double>(w.noticeAtMs)));
            o.Set(L"files", DropFilesToJson(w.files));
            arr.Push(std::move(o));
        }
        return arr;
    }

    /// <summary>Reads the waiting files back; a topic without a file left is dropped. A record with a notice needs no new one.</summary>
    /// <param name="v">WaitingDropsToJson's array, or null.</param>
    /// <returns>The waiting files by topic.</returns>
    /// <exception cref="std::bad_alloc">If the records cannot be allocated.</exception>
    inline std::map<int64_t, WaitingDrop> WaitingDropsFromJson(const json::Value* v)
    {
        std::map<int64_t, WaitingDrop> out;
        if (!v || v->type != json::Value::Type::Arr)
        {
            return out;
        }
        for (const auto& o : v->arr)
        {
            const int64_t thread = o.I64At(L"thread", 0);
            WaitingDrop w;
            w.sessionId = o.StrAt(L"session");
            w.files = DropFilesFromJson(o.Find(L"files"));
            w.words = o.StrAt(L"words");
            w.noticeId = (std::max)(int64_t{ 0 }, o.I64At(L"notice", 0));
            w.noticeAtMs = o.I64At(L"noticeAt", 0);
            w.noticeDue = w.noticeId == 0;
            if (thread > 0 && !w.files.empty())
            {
                out[thread] = std::move(w);
            }
        }
        return out;
    }

    /// <summary>
    /// Moves the files that wait in a topic to the one made in its place (/recreate, a topic the user deleted while its session runs),
    /// where a new notice is due. The messages that carried them went with the old topic: nothing can quote or react to them any more, so
    /// their ids go (⚠ kept, the check before a send would read them as deleted by the user and leave the prompt out). Files that wait in
    /// the new topic already stay, after these.
    /// </summary>
    /// <param name="waiting">The waiting files by topic.</param>
    /// <param name="from">The topic that is gone (nothing waits there: no change).</param>
    /// <param name="to">The one made in its place.</param>
    /// <param name="serial">The new WaitingDrop::serial: the answer to a notice still on its way to the old topic is then not taken for the new one's.</param>
    /// <exception cref="std::bad_alloc">If the records cannot be allocated.</exception>
    inline void MoveWaitingDrop(std::map<int64_t, WaitingDrop>& waiting, int64_t from, int64_t to, uint64_t serial)
    {
        const auto old = waiting.find(from);
        if (old == waiting.end() || from == to)
        {
            return;
        }
        WaitingDrop moved = std::move(old->second);
        waiting.erase(old);
        for (auto& f : moved.files)
        {
            f.messageId = 0;
            f.eyes = false;
        }
        moved.noticeId = 0;
        moved.noticeAtMs = 0;
        moved.noticeDue = true;
        moved.serial = serial;
        if (const auto there = waiting.find(to); there != waiting.end())
        {
            WaitingDrop& w = there->second;
            moved.files.insert(moved.files.end(), w.files.begin(), w.files.end());
            moved.words += (moved.words.empty() || w.words.empty() ? L"" : L"\n") + w.words;
            moved.failed.insert(moved.failed.end(), w.failed.begin(), w.failed.end());
            if (w.noticeId > 0) // the new notice takes its place (one still on its way is deleted by its own answer: the serial moved)
            {
                moved.noticeId = w.noticeId;
                moved.noticeAtMs = w.noticeAtMs;
            }
        }
        waiting[to] = std::move(moved);
    }

    /// <summary>Adds a downloaded file to the ones the bot can fetch again: a record of the same path is replaced, and the oldest past the cap go.</summary>
    /// <param name="files">The records, oldest first.</param>
    /// <param name="f">The file.</param>
    /// <exception cref="std::bad_alloc">If the list cannot grow.</exception>
    inline void RememberDropFile(std::vector<DropFile>& files, DropFile f)
    {
        files.erase(std::remove_if(files.begin(), files.end(), [&f](const DropFile& x) { return x.path == f.path; }), files.end());
        files.push_back(std::move(f));
        if (files.size() > kDropFilesRemembered)
        {
            files.erase(files.begin(), files.begin() + static_cast<std::ptrdiff_t>(files.size() - kDropFilesRemembered));
        }
    }

    // ===== the texts ==================================================================================================

    /// <summary>A file's name for a text: its own, else "photo" (a picture sent without one).</summary>
    /// <param name="name">The name it was sent under.</param>
    /// <returns>The name (not escaped).</returns>
    /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
    inline std::wstring DropShownName(std::wstring_view name)
    {
        const std::wstring line = TgFirstLine(name, 60);
        return line.empty() ? std::wstring{ L"photo" } : line;
    }

    /// <summary>Why a file over the bots' limit is not taken, after its name ("it is 48 MB, and …").</summary>
    /// <param name="bytes">The file's size.</param>
    /// <returns>The reason (no markup, no full stop).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring DropTooLargeWhy(int64_t bytes)
    {
        // Rounded up: a file just over the limit must not read "it is 20 MB, and … 20 MB at most".
        return L"it is " + std::to_wstring((bytes + (1 << 20) - 1) >> 20) + L" MB, and Telegram lets a bot download 20 MB at most";
    }

    /// <summary>The reply when no file of a message could be taken: nothing went to the session.</summary>
    /// <param name="failed">The files, each as "name: why".</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring DropFailedHtml(const std::vector<std::wstring>& failed)
    {
        std::wstring html = failed.size() == 1 ? std::wstring{ L"\U0001F4CE Not taken \x2014 " } : L"\U0001F4CE None of the " + std::to_wstring(failed.size()) + L" files was taken:\n";
        for (size_t i = 0; i < failed.size(); ++i)
        {
            html += (i ? L"\n" : L"") + TgEscapeHtml(failed[i]);
        }
        return html + (failed.size() == 1 ? L"." : L"") + L"\nNothing went to the session.";
    }

    /// <summary>The reply under a file whose caption is one of the bot's own commands: neither is done, and it says how to do each.</summary>
    /// <param name="name">The command, without its slash.</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring DropCommandCaptionHtml(std::wstring_view name)
    {
        return L"\U0001F4CE <code>/" + TgEscapeHtml(name) + L"</code> takes no file. A file goes to Claude with its caption as the prompt; send the command as a message of its own.";
    }

    /// <summary>The waiting files' notice: what is in (and what is not), and that the next message goes with it.</summary>
    /// <param name="w">The waiting files (not empty).</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring DropNoticeHtml(const WaitingDrop& w)
    {
        std::wstring html;
        for (const auto& f : w.failed)
        {
            html += L"\U0001F4CE Not taken \x2014 " + TgEscapeHtml(f) + L".\n";
        }
        const bool one = w.files.size() == 1;
        std::wstring names;
        for (size_t i = 0; i < w.files.size() && i < 10; ++i)
        {
            names += (i ? L", " : L"") + TgEscapeHtml(DropShownName(w.files[i].name));
        }
        if (w.files.size() > 10)
        {
            names += L", \x2026";
        }
        html += one ? L"\U0001F4CE <b>" + names + L"</b> is in." : L"\U0001F4CE <b>" + std::to_wstring(w.files.size()) + L" files</b> are in: " + names + L".";
        if (!w.words.empty())
        {
            return html + L" Your prompt waits: send it without the rest?";
        }
        return html + (one ? L" Your next message here goes with it." : L" Your next message here goes with them.");
    }

    /// <summary>The notice's buttons: ▶ send now, 🗑 forget.</summary>
    /// <param name="w">The waiting files.</param>
    /// <returns>One row of (label, callback data).</returns>
    /// <exception cref="std::bad_alloc">If the buttons cannot be allocated.</exception>
    inline std::vector<std::vector<std::pair<std::wstring, std::wstring>>> DropNoticeButtons(const WaitingDrop& w)
    {
        const bool one = w.files.size() == 1;
        const std::wstring send = !w.words.empty() ? L"\x25B6 Send without the rest" : one ? L"\x25B6 Send it alone" : L"\x25B6 Send them alone";
        return { { { send, std::wstring{ kDropCallbackSend } }, { one ? L"\U0001F5D1 Drop it" : L"\U0001F5D1 Drop them", std::wstring{ kDropCallbackForget } } } };
    }
}
