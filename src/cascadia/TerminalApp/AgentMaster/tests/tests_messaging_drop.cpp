// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — MESSAGING.md §21.68: FILES dropped in Telegram, the caption the prompt.
//   TestMessagingDrop: the pure half (MessagingDrop.h, ReadDropCaption in MessagingModels.h) — which messages carry a file, where it goes,
//      the copy's safe name, the @-mentions (written, found, shown by name, kept by an edit), the caption's reading, the texts, the records
//      and their state round trip.
//   TestMessagingDropService: the REAL MessagingService (messaging_test_peer.h: no thread, no network; the download is stood in for) from a
//      file's message to the prompt in the session's queue: a caption, no caption, an album, a file that could not be taken, an edit, a
//      restart, an idle topic, a topic made again, a voice note sent after a file.

#include "m5_tests.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../Json.h"
#include "../Messaging.h"
#include "../MessagingDrop.h"
#include "../MessagingModels.h" // ReadDropCaption, the state document, the card
#include "../MessagingQueueTickets.h" // the /queue list's and the ticket's texts, kQueueCallbackPrefix
#include "../MessagingVoice.h" // IsVoiceNoteMessage: an audio file is one or the other
#include "../Scheduler.h"
#include "../SessionRegistry.h"
#include "messaging_test_peer.h"

using namespace Agentmaster;
using namespace Agentmaster::Msg;

namespace
{
    /// <summary>A JSON number.</summary>
    /// <param name="n">The number.</param>
    /// <returns>The value.</returns>
    json::Value Num(int64_t n)
    {
        return json::Value::MkNum(static_cast<double>(n));
    }

    /// <summary>A file object as Telegram sends it (document, video, audio, one size of a photo).</summary>
    /// <param name="id">Its file_id (the unique id is "u-" + id).</param>
    /// <param name="name">Its file_name ("" = none).</param>
    /// <param name="mime">Its mime_type ("" = none).</param>
    /// <param name="size">Its file_size.</param>
    /// <returns>The object.</returns>
    json::Value Media(const std::wstring& id, const std::wstring& name, const std::wstring& mime, int64_t size)
    {
        auto o = json::Value::MkObj();
        o.Set(L"file_id", json::Value::MkStr(id));
        o.Set(L"file_unique_id", json::Value::MkStr(L"u-" + id));
        if (!name.empty())
        {
            o.Set(L"file_name", json::Value::MkStr(name));
        }
        if (!mime.empty())
        {
            o.Set(L"mime_type", json::Value::MkStr(mime));
        }
        o.Set(L"file_size", Num(size));
        return o;
    }

    /// <summary>One size of a photo.</summary>
    /// <param name="id">Its file_id.</param>
    /// <param name="width">Its width (the height is the same).</param>
    /// <param name="size">Its file_size.</param>
    /// <returns>The PhotoSize object.</returns>
    json::Value PhotoSize(const std::wstring& id, int64_t width, int64_t size)
    {
        auto o = Media(id, L"", L"", size);
        o.Set(L"width", Num(width));
        o.Set(L"height", Num(width));
        return o;
    }

    /// <summary>A message holding one member, and a caption.</summary>
    /// <param name="kind">The member's name ("document", "photo", …).</param>
    /// <param name="media">Its value.</param>
    /// <param name="caption">The caption ("" = none).</param>
    /// <returns>The message.</returns>
    json::Value With(const wchar_t* kind, json::Value media, const std::wstring& caption = L"")
    {
        auto msg = json::Value::MkObj();
        msg.Set(kind, std::move(media));
        if (!caption.empty())
        {
            msg.Set(L"caption", json::Value::MkStr(caption));
        }
        return msg;
    }

    /// <summary>How many line breaks a text has: more than two and Claude Code collapses the paste.</summary>
    /// <param name="text">The text.</param>
    /// <returns>The count.</returns>
    size_t Breaks(const std::wstring& text)
    {
        return static_cast<size_t>(std::count(text.begin(), text.end(), L'\n'));
    }

    /// <summary>The path of a copy of the harness's profile tag, for the pure cases.</summary>
    /// <param name="leaf">The file's name.</param>
    /// <returns>The path.</returns>
    std::wstring CopyPath(const std::wstring& leaf)
    {
        return L"C:\\Users\\me\\AppData\\Local\\Temp\\agentmaster\\3f2a\\" + leaf;
    }
}

void TestMessagingDrop()
{
    std::wprintf(L"\n== TestMessagingDrop (MESSAGING.md 21.68: files dropped in Telegram - what a message carries, the names, the mentions, the caption, the records) ==\n");

    // ---- 1. which messages carry a file ----
    {
        const auto doc = DroppedFileOf(With(L"document", Media(L"d1", L"invoice.pdf", L"application/pdf", 5000)));
        CHECK(doc && doc->fileId == L"d1" && doc->uniqueId == L"u-d1" && doc->name == L"invoice.pdf" && doc->mime == L"application/pdf" && doc->size == 5000 && !doc->photo,
              "a document is a file, with its id, name, type and size");
        const auto video = DroppedFileOf(With(L"video", Media(L"v1", L"clip.mp4", L"video/mp4", 9000)));
        CHECK(video && video->fileId == L"v1", "a video is a file");
        auto gif = With(L"animation", Media(L"g1", L"cat.gif.mp4", L"video/mp4", 100));
        gif.Set(L"document", Media(L"g1", L"cat.gif.mp4", L"video/mp4", 100));
        CHECK(DroppedFileOf(gif) && DroppedFileOf(gif)->fileId == L"g1", "a GIF (Telegram repeats it as a document) is one file");

        auto sizes = json::Value::MkArr();
        sizes.Push(PhotoSize(L"p-small", 90, 1000));
        sizes.Push(PhotoSize(L"p-big", 1280, 200'000));
        sizes.Push(PhotoSize(L"p-middle", 800, 90'000));
        sizes.Push(PhotoSize(L"p-huge", 9000, static_cast<int64_t>(kDropMaxBytes) + 1));
        const auto photo = DroppedFileOf(With(L"photo", sizes));
        CHECK(photo && photo->fileId == L"p-big" && photo->photo && photo->name.empty(), "a photo gives its largest size the bot may download, whatever their order");
        CHECK(!DroppedFileOf(With(L"photo", json::Value::MkArr())), "a photo without sizes is no file");

        const auto captioned = With(L"audio", Media(L"a1", L"call.mp3", L"audio/mpeg", 700), L"summarize this call");
        const auto bare = With(L"audio", Media(L"a1", L"call.mp3", L"audio/mpeg", 700));
        CHECK(DroppedFileOf(captioned) && !DroppedFileOf(bare), "an audio file with a caption is a file; without one it is a recording to transcribe");
        CHECK(!IsVoiceNoteMessage(captioned) && IsVoiceNoteMessage(bare), "and the voice notes' own rule reads the two the other way round, so exactly one of them takes it");
        for (const wchar_t* kind : { L"voice", L"video_note" })
        {
            const auto note = With(kind, Media(L"n1", L"", L"", 300), L"words");
            CHECK(!DroppedFileOf(note) && IsVoiceNoteMessage(note), "a voice note or a round video is no file, whatever its caption");
        }
        auto text = json::Value::MkObj();
        text.Set(L"text", json::Value::MkStr(L"hello"));
        CHECK(!DroppedFileOf(text) && !DroppedFileOf(With(L"sticker", Media(L"s1", L"", L"", 10))) && !DroppedFileOf(json::Value{}), "a text, a sticker and nothing at all are no file");
        CHECK(MessageWords(text) == L"hello" && MessageWords(captioned) == L"summarize this call" && MessageWords(bare).empty(), "a message's words are its text, else its caption");
    }

    // ---- 2. where a file goes: the place a typed message of its thread goes ----
    {
        CHECK(DecideDropRoute(true, false, 10, 61, 62, false) == DropRoute::Take, "route: a session's topic takes it");
        CHECK(DecideDropRoute(true, true, 10, 61, 62, false) == DropRoute::HoldInBind, "route: a topic whose new-thread bind still hands over holds it");
        CHECK(DecideDropRoute(false, false, 0, 61, 62, false) == DropRoute::OpenThread, "route: the main view opens a new session's thread with it");
        CHECK(DecideDropRoute(false, false, 61, 61, 62, false) == DropRoute::RefuseSearch, "route: the Search topic reads words only");
        CHECK(DecideDropRoute(false, false, 62, 61, 62, false) == DropRoute::LinkToText, "route: the voice2text topic links it to a text");
        CHECK(DecideDropRoute(false, false, 63, 61, 62, true) == DropRoute::RefuseOrphan, "route: a recreated topic's old thread goes away in a moment");
        CHECK(DecideDropRoute(false, false, 63, 61, 62, false) == DropRoute::HoldForNewThread, "route: a thread no session owns yet holds it for its session");
        for (const auto route : { DropRoute::RefuseSearch, DropRoute::RefuseOrphan })
        {
            const std::wstring why = DropRouteRefusalText(route);
            CHECK(!why.empty() && why.find_first_of(L"<>&") == std::wstring::npos, "route: a refusal says why, without markup");
        }
        for (const auto route : { DropRoute::Take, DropRoute::HoldInBind, DropRoute::HoldForNewThread, DropRoute::OpenThread, DropRoute::LinkToText })
        {
            CHECK(DropRouteRefusalText(route).empty(), "route: a route that takes the file has no refusal");
        }
    }

    // ---- 3. the copy's name: the message id, then plain ASCII no shell can run ----
    {
        const auto named = [](const std::wstring& name, const std::wstring& mime = L"", bool photo = false) {
            DroppedFile f;
            f.name = name;
            f.mime = mime;
            f.photo = photo;
            return SafeDropFileName(18391, f);
        };
        CHECK(named(L"invoice.pdf") == L"18391-invoice.pdf", "name: the message id, then the file's own name");
        CHECK(named(L"", L"", true) == L"18391.jpg" && named(L"", L"application/pdf") == L"18391.pdf" && named(L"", L"application/x-odd") == L"18391",
              "name: a photo, a nameless file by its type, and one with no known type");
        CHECK(named(L"\x05D7\x05E9\x05D1\x05D5\x05E0\x05D9\x05EA.pdf") == L"18391.pdf", "name: Hebrew has no ASCII, and in the prompt it would make the delivery impossible: the id alone");
        CHECK(named(L"\x05D7\x05E9\x05D1\x05D5\x05E0\x05D9\x05EA 2026 (1).pdf") == L"18391-2026 (1).pdf", "name: what ASCII can write is kept");
        CHECK(named(L"r\x00E9sum\x00E9 \x0141\x00F3" L"d\x017A.docx") == L"18391-resume Lodz.docx" && named(L"re\x0301sume\x0301.txt") == L"18391-resume.txt",
              "name: a Latin letter loses its accent, composed or not");
        const std::wstring odd = named(L"a$(calc)`b`;c&d|e<f>g\"h'i!j%k^l.sh");
        CHECK(odd.find_first_of(L"$`;&|<>\"'!%^\\/:*?") == std::wstring::npos && odd.rfind(L"18391-a", 0) == 0 && odd.size() > 3 && odd.substr(odd.size() - 3) == L".sh",
              "name: no sign a shell reads (the name may come from someone else's file, and Claude puts the path in its commands)");
        CHECK(named(L"..\\..\\Windows\\evil.exe").find_first_of(L"\\/") == std::wstring::npos && named(L"../../x.txt").find_first_of(L"\\/") == std::wstring::npos,
              "name: no path separator survives");
        const std::wstring longName = named(std::wstring(300, L'x') + L".tar");
        CHECK(longName.size() == 6 + kDropNameMaxChars + 4, "name: a long name is cut, its extension kept (the prompt must stay under Claude Code's paste limit)");
        CHECK(named(L"notes. ") == L"18391-notes" && named(L"   .txt") == L"18391.txt" && named(L"---.txt") == L"18391.txt", "name: no trailing dot or space (Windows drops them), and signs alone are no name");
        CHECK(named(L"CON.txt") == L"18391-CON.txt" && named(L"archive.tar.gz") == L"18391-archive.tar.gz", "name: a device name cannot happen behind the id; the last extension is the one kept");
        CHECK(DropProfileTag(L"C:\\Users\\Me\\.agentmaster") == DropProfileTag(L"c:/users/me/.AGENTMASTER") && DropProfileTag(L"C:\\Users\\Me\\.agentmaster").size() == 4 &&
                  DropProfileTag(L"C:\\Users\\Me\\.agentmaster") != DropProfileTag(L"C:\\Users\\Me\\.agentmaster-dev"),
              "tag: one folder per profile, the same in any spelling (production's and dev's message ids are counted apart)");
        CHECK(DropCopyIsFromBeforeBoot(1'000'000, 1'100'000) && !DropCopyIsFromBeforeBoot(1'000'000, 1'050'000) && !DropCopyIsFromBeforeBoot(2'000'000, 1'000'000),
              "sweep: a copy written before Windows started goes, one within a minute of it or after it stays");
    }

    // ---- 4. the mentions: written, found, shown, kept ----
    const std::wstring pdf = CopyPath(L"18391-invoice.pdf");
    const std::wstring png = CopyPath(L"18392.jpg");
    {
        const std::wstring one = AddDropMentions(L"Book this", { pdf });
        CHECK(one == L"Book this\n@\"" + pdf + L"\"", "prompt: the words, a line break, the mention");
        CHECK(AddDropMentions(L"Book this \n", { pdf, png }) == L"Book this\n@\"" + pdf + L"\" @\"" + png + L"\"", "prompt: every file on ONE line, no blank line between");
        CHECK(Breaks(AddDropMentions(L"line one\nline two", { pdf, png, pdf })) == 2, "prompt: a two-line caption with files stays within two line breaks: Claude Code shows it as typed");
        CHECK(AddDropMentions(L"", { pdf }) == L"@\"" + pdf + L"\"", "prompt: a file alone is its mention alone");
        CHECK(AddDropMentions(one, { png }) == one + L" @\"" + png + L"\"", "prompt: files added to a prompt that ends with files join their line");
        CHECK(AddDropMentions(L"words", {}) == L"words", "prompt: no file, no change");

        const auto found = FindDropMentions(AddDropMentions(L"see @\"C:\\work\\plan.md\" and", { pdf, png }));
        CHECK(found.size() == 2 && found[0].path == pdf && found[1].path == png, "find: only the files the bot put there, in order (a mention typed at the PC is not ours)");
        for (const std::wstring& other : { std::wstring{ L"C:\\Temp\\agentmaster\\3f2a\\" }, std::wstring{ L"C:\\Temp\\agentmaster\\zzzz\\a.txt" }, std::wstring{ L"C:\\Temp\\agentmaster\\3f2ab\\a.txt" },
                                           std::wstring{ L"C:\\Temp\\other\\3f2a\\a.txt" }, std::wstring{ L"a.txt" }, std::wstring{} })
        {
            CHECK(FindDropMentions(L"x @\"" + other + L"\" y").empty(), "find: a path that is not ours");
        }
        CHECK(FindDropMentions(L"x @\"" + pdf).empty() && FindDropMentions(L"x @\"" + pdf + L"\n\"").empty(), "find: an unclosed quote is no mention");

        CHECK(ReplaceDropWords(one, L"Pay it") == L"Pay it\n@\"" + pdf + L"\"", "edit: new words, the same file");
        CHECK(ReplaceDropWords(L"no file here", L"Pay it") == L"Pay it", "edit: a prompt without files becomes the new words");

        CHECK(DropNameOfPath(pdf) == L"invoice.pdf" && DropNameOfPath(png) == L"photo" && DropNameOfPath(CopyPath(L"18393.pdf")) == L"file.pdf" && DropNameOfPath(CopyPath(L"18394")) == L"file" &&
                  DropNameOfPath(CopyPath(L"18395-2026 (1).pdf")) == L"2026 (1).pdf",
              "shown: the file's own name; photo or file when it had none");
        CHECK(DropTextForDisplay(AddDropMentions(L"Book this", { pdf, png })) == L"Book this\n\U0001F4CE invoice.pdf \U0001F4CE photo", "shown: files by name, never the temporary path");
        CHECK(DropTextForDisplay(L"plain @\"C:\\x.txt\"") == L"plain @\"C:\\x.txt\"", "shown: a text without dropped files as it is");
    }

    // ---- 5. the caption, read before any download ----
    {
        const auto kindOf = [](const wchar_t* caption) { return ReadDropCaption(caption).kind; };
        CHECK(kindOf(L"") == DropCaptionKind::NoWords && kindOf(L" \n ") == DropCaptionKind::NoWords, "caption: none: the file waits for words");
        CHECK(kindOf(L"Book this") == DropCaptionKind::Prompt && ReadDropCaption(L"Book this").words == L"Book this", "caption: the prompt");
        CHECK(kindOf(L"btw, here is the logo") == DropCaptionKind::Prompt, "caption: 'btw …' is the prompt (a side question cannot open a file)");
        const auto skill = ReadDropCaption(L"/review this file");
        CHECK(skill.kind == DropCaptionKind::Prompt && skill.words == L"/review this file", "caption: a Claude Code command (a skill) takes the file");
        const auto steer = ReadDropCaption(L"/steer use this one");
        CHECK(steer.kind == DropCaptionKind::Steer && steer.words == L"use this one", "caption: /steer sends it now");
        CHECK(kindOf(L"/steer") == DropCaptionKind::Steer && ReadDropCaption(L"/steer").words.empty(), "caption: a bare /steer sends the file now");
        for (const wchar_t* refused : { L"/queue", L"/note keep this", L"/btw what is it", L"/newsession", L"/add-dir C:\\x", L"/exit", L"/resume", L"/config" })
        {
            const auto read = ReadDropCaption(refused);
            CHECK(read.kind == DropCaptionKind::Refused && !read.name.empty() && read.words.empty(), "caption: a command that takes no file is refused by name");
        }
        CHECK(DropCommandCaptionHtml(L"a<b").find(L"/a&lt;b") != std::wstring::npos, "caption: the refusal names it, escaped");
    }

    // ---- 6. the texts ----
    {
        const int64_t limit = static_cast<int64_t>(kDropMaxBytes);
        CHECK(DropTooLargeWhy(limit + 1).find(L"it is 21 MB") == 0 && DropTooLargeWhy(48ll << 20).find(L"it is 48 MB") == 0, "too large: rounded up, so it never reads 20 MB against 20 MB");
        CHECK(DropFailedHtml({ L"a&b.pdf: it is 48 MB" }) == L"\U0001F4CE Not taken \x2014 a&amp;b.pdf: it is 48 MB.\nNothing went to the session.", "failed: one file, escaped");
        CHECK(DropFailedHtml({ L"a: x", L"b: y" }) == L"\U0001F4CE None of the 2 files was taken:\na: x\nb: y\nNothing went to the session.", "failed: several");

        WaitingDrop w;
        w.files.push_back(DropFile{ 1, L"f1", L"u1", L"in<v>.pdf", pdf, true });
        CHECK(DropNoticeHtml(w) == L"\U0001F4CE <b>in&lt;v&gt;.pdf</b> is in. Your next message here goes with it.", "notice: one file waits for words");
        CHECK(DropNoticeButtons(w) == (std::vector<std::vector<std::pair<std::wstring, std::wstring>>>{ { { L"\x25B6 Send it alone", L"fd:send" }, { L"\U0001F5D1 Drop it", L"fd:drop" } } }), "notice: its two buttons");
        w.files.push_back(DropFile{ 2, L"f2", L"u2", L"", png, false });
        CHECK(DropNoticeHtml(w) == L"\U0001F4CE <b>2 files</b> are in: in&lt;v&gt;.pdf, photo. Your next message here goes with them." && DropNoticeButtons(w)[0][0].first == L"\x25B6 Send them alone",
              "notice: several files, a photo by that word");
        w.words = L"compare these";
        w.failed = { L"big.zip: it is 48 MB" };
        CHECK(DropNoticeHtml(w).find(L"\U0001F4CE Not taken \x2014 big.zip: it is 48 MB.\n") == 0 && DropNoticeHtml(w).find(L"Your prompt waits: send it without the rest?") != std::wstring::npos &&
                  DropNoticeButtons(w)[0][0].first == L"\x25B6 Send without the rest",
              "notice: words that came with a file that could not be taken wait for the user's OK");
        for (const std::wstring_view data : { kDropCallbackSend, kDropCallbackForget })
        {
            CHECK(data.size() <= 64 && data.rfind(kQueueCallbackPrefix, 0) != 0, "notice: the button data fits Telegram's 64 bytes and is no queue button's");
        }
    }

    // ---- 6b. a file sent as a reply (21.69): what a reply is, what a prompt takes, the order a new thread hands over ----
    {
        auto doc = With(L"document", Media(L"d1", L"a.pdf", L"application/pdf", 5));
        auto typed = json::Value::MkObj();
        typed.Set(L"message_id", Num(5));
        auto reply = doc;
        reply.Set(L"reply_to_message", typed);
        CHECK(QuotedMessageOf(reply, 62) && QuotedMessageOf(reply, 62)->I64At(L"message_id", 0) == 5, "reply: the quoted message");
        CHECK(!QuotedMessageOf(doc, 62), "reply: none");
        auto created = json::Value::MkObj();
        created.Set(L"message_id", Num(62));
        auto inTopic = doc;
        inTopic.Set(L"reply_to_message", created);
        CHECK(!QuotedMessageOf(inTopic, 62), "reply: a topic's every message replies to its creation message, which is no reply");

        auto own = reply;
        own.Set(L"message_id", Num(9));
        own.Set(L"message_thread_id", Num(62));
        own.Set(std::wstring{ kDropMessageKey }, json::Value::MkBool(true));
        const json::Value moved = DropMessageFor(own, 400, 77);
        CHECK(moved.I64At(L"message_thread_id", 0) == 400 && moved.I64At(L"message_id", 0) == 9 && moved.Find(L"document") && !moved.Find(kDropMessageKey), "moved: the same message and file, in the other thread, without the service's marks");
        CHECK(QuotedMessageOf(moved, 400) && QuotedMessageOf(moved, 400)->I64At(L"message_id", 0) == 77, "moved: it replies to the message it goes with there");

        const std::wstring one = AddDropMentions(L"words", { CopyPath(L"1-a.pdf") });
        CHECK(DropWordsOf(one) == L"words" && DropPathsIn(one).size() == 1 && !IsDropFilesOnly(one) && IsDropFilesOnly(AddDropMentions(L"", { CopyPath(L"1-a.pdf") })) && !IsDropFilesOnly(L""),
              "prompt: its words, its files, and whether it is files alone");
        const std::wstring more = AddToDropText(one, L"and more", { CopyPath(L"2-b.pdf") });
        CHECK(more == L"words\nand more\n@\"" + CopyPath(L"1-a.pdf") + L"\" @\"" + CopyPath(L"2-b.pdf") + L"\"" && Breaks(more) == 2, "prompt: more words on a line of their own, every file on ONE last line");
        CHECK(AddToDropText(L"words", L"", {}) == L"words", "prompt: nothing to add changes nothing");

        // The held messages of a new thread: a file that replies to one goes right behind it.
        const auto held = [](int64_t id, int64_t repliesTo, bool file, const wchar_t* album = nullptr) {
            json::Value m = file ? With(L"document", Media(L"f", L"f.pdf", L"", 5)) : json::Value::MkObj();
            if (!file)
            {
                m.Set(L"text", json::Value::MkStr(L"words"));
            }
            m.Set(L"message_id", Num(id));
            if (repliesTo > 0)
            {
                auto q = json::Value::MkObj();
                q.Set(L"message_id", Num(repliesTo));
                m.Set(L"reply_to_message", q);
            }
            if (album)
            {
                m.Set(L"media_group_id", json::Value::MkStr(album));
            }
            return m;
        };
        const std::vector<json::Value> mixed{ held(1, 0, false), held(2, 0, false), held(3, 1, true), held(4, 3, true), held(5, 2, true, L"g"), held(6, 0, true, L"g"), held(7, 99, true) };
        std::vector<size_t> order;
        std::vector<bool> linked;
        for (const auto& t : HeldHandOverOrder(mixed, 62))
        {
            order.push_back(t.index);
            linked.push_back(t.linked);
        }
        CHECK(order == (std::vector<size_t>{ 0, 2, 3, 1, 4, 5, 6 }), "held: a file behind the message it replies to (a reply to a linked file too), an album with its first reply, others as sent");
        CHECK(linked == (std::vector<bool>{ false, true, true, false, true, true, false }), "held: and it knows which are linked");
        CHECK(HeldHandOverOrder({}, 62).empty(), "held: nothing is nothing");

        CHECK(DropNotLinkedHtml({ L"a&b.pdf: it is 48 MB" }) == L"\U0001F4CE Not linked \x2014 a&amp;b.pdf: it is 48 MB.", "not linked: escaped, one line each");
        CHECK(MessageForDisplay(With(L"document", Media(L"d", L"a.pdf", L"", 5), L"see")) == L"see\n\U0001F4CE a.pdf" && MessageForDisplay(With(L"photo", json::Value::MkArr())).empty(), "display: words, then the file by name");

        WaitingDrop w;
        w.files.push_back(DropFile{ 1, L"f1", L"u1", L"a.pdf", CopyPath(L"1-a.pdf"), true });
        w.late = true;
        CHECK(DropNoticeHtml(w) == L"\U0001F4CE <b>a.pdf</b> is in. The message it replies to is with Claude already. Your next message here goes with it.", "notice: a file that replied to a message Claude has says why it waits");
    }

    // ---- 7. the records ----
    {
        std::map<int64_t, WaitingDrop> waiting;
        WaitingDrop& w = waiting[10];
        w.sessionId = L"s-1";
        w.files = { DropFile{ 1, L"f1", L"u1", L"a.pdf", pdf, true }, DropFile{ 2, L"f2", L"u2", L"", png, false } };
        w.words = L"words";
        w.noticeId = 77;
        w.noticeAtMs = 1'234;
        w.noticeDue = false;
        waiting[11].files = { DropFile{ 3, L"f3", L"u3", L"b.txt", CopyPath(L"3-b.txt"), true } };
        waiting[11].noticeId = -1; // its post is on its way
        MessagingState state;
        state.waitingDrops = waiting;
        state.dropFiles = { DropFile{ 1, L"f1", L"u1", L"a.pdf", pdf, false } };
        auto pending = json::Value::MkObj();
        pending.Set(L"thread", Num(10));
        pending.Set(L"message", With(L"document", Media(L"d9", L"c.pdf", L"", 5)));
        state.pendingDrops = { pending };
        const auto back = StateFromJson(StateToJson(state));
        CHECK(back && back->waitingDrops.size() == 2 && back->dropFiles.size() == 1 && back->dropFiles[0].path == pdf && back->pendingDrops.size() == 1, "state: the waiting, the remembered and the pending files come back");
        if (back && back->waitingDrops.size() == 2)
        {
            const WaitingDrop& r = back->waitingDrops.at(10);
            CHECK(r.sessionId == L"s-1" && r.files.size() == 2 && r.files[0].messageId == 1 && r.files[0].eyes && r.files[0].name == L"a.pdf" && r.files[1].fileId == L"f2" && r.files[1].uniqueId == L"u2" &&
                      r.files[1].path == png && !r.files[1].eyes && r.words == L"words" && r.noticeId == 77 && r.noticeAtMs == 1'234 && !r.noticeDue,
                  "state: a waiting file with everything about it, and its notice stands");
            CHECK(back->waitingDrops.at(11).noticeId == 0 && back->waitingDrops.at(11).noticeDue, "state: a notice that was on its way is posted again");
            const auto message = back->pendingDrops[0].Find(L"message");
            CHECK(message && DroppedFileOf(*message) && DroppedFileOf(*message)->fileId == L"d9", "state: a message whose file was being downloaded comes back whole");
        }
        CHECK(!StateToJson(MessagingState{}).Find(L"waitingDrops") && !StateToJson(MessagingState{}).Find(L"dropFiles") && !StateToJson(MessagingState{}).Find(L"pendingDrops"), "state: no key while there is nothing");
        CHECK(WaitingDropsFromJson(nullptr).empty() && DropFilesFromJson(nullptr).empty(), "state: a file written before 21.68 has none");
        auto damaged = json::Value::MkArr();
        auto noFiles = json::Value::MkObj();
        noFiles.Set(L"thread", Num(5));
        damaged.Push(noFiles);
        damaged.Push(json::Value::MkStr(L"x"));
        CHECK(WaitingDropsFromJson(&damaged).empty(), "state: a record without a file, or no record at all, is dropped");

        std::vector<DropFile> known;
        for (size_t i = 0; i < kDropFilesRemembered + 5; ++i)
        {
            RememberDropFile(known, DropFile{ static_cast<int64_t>(i), L"f", L"u", L"", CopyPath(std::to_wstring(i)), false });
        }
        CHECK(known.size() == kDropFilesRemembered && known.front().messageId == 5, "remembered: the newest, the oldest go");
        RememberDropFile(known, DropFile{ 10, L"newer", L"u", L"", CopyPath(L"10"), false });
        CHECK(known.size() == kDropFilesRemembered && known.back().fileId == L"newer" && std::count_if(known.begin(), known.end(), [](const DropFile& f) { return f.messageId == 10; }) == 1, "remembered: one record per copy");

        // A topic made again: its files follow it, without the messages that went with the old one.
        auto moved = waiting;
        MoveWaitingDrop(moved, 10, 20, 9);
        CHECK(moved.count(10) == 0 && moved.count(20) == 1 && moved[20].files.size() == 2 && moved[20].files[0].messageId == 0 && !moved[20].files[0].eyes && moved[20].files[0].path == pdf && moved[20].words == L"words" &&
                  moved[20].noticeId == 0 && moved[20].noticeDue && moved[20].serial == 9,
              "moved: the files and the words go to the new topic, a new notice is due, and no id of a message that is gone stays");
        MoveWaitingDrop(moved, 20, 11, 12);
        CHECK(moved.size() == 1 && moved[11].files.size() == 3 && moved[11].files[2].messageId == 3 && moved[11].noticeDue, "moved: files that wait in the new topic already stay, behind these");
        auto same = waiting;
        MoveWaitingDrop(same, 10, 10, 1);
        MoveWaitingDrop(same, 99, 10, 1);
        CHECK(same.size() == 2 && same[10].noticeId == 77, "moved: to itself, or from a topic where nothing waits, changes nothing");
    }

    // ---- 8. Telegram's texts name a file, never its path ----
    {
        SessionInfo s = MakeSession(L"card-1", SessionState::Running);
        s.live = true;
        QueuedPrompt q;
        q.id = L"q1";
        q.text = AddDropMentions(L"", { pdf });
        q.status = PromptStatus::Pending;
        s.queue.push_back(q);
        const std::wstring card = BuildCardText(s, NowMsTest(), 0, false);
        CHECK(card.find(L"invoice.pdf") != std::wstring::npos && card.find(L"AppData") == std::wstring::npos, "card: the next prompt's file by its name");
        CHECK(AgainPostHtml(NowMsTest(), q.text).find(L"AppData") == std::wstring::npos && RepostedPromptHtml(q.text).find(L"\U0001F4CE invoice.pdf") != std::wstring::npos, "a prompt queued again, or posted again in a new topic: by its name");
    }
}

namespace
{
    using Peer = MessagingServiceTestPeer;

    /// <summary>The session's topic in the service cases.</summary>
    constexpr int64_t kThread = 101;

    /// <summary>One bot that was never started, one open session with its topic, and a stand-in for Telegram's files.</summary>
    struct DropBot
    {
        std::shared_ptr<SessionRegistry> registry = std::make_shared<SessionRegistry>();
        std::shared_ptr<Scheduler> scheduler = std::make_shared<Scheduler>(registry);
        std::shared_ptr<MessagingService> bot = std::make_shared<MessagingService>(registry, scheduler, L"Q:\\does-not-exist\\am-test", ServiceHooks{});
        std::vector<std::wstring> downloads; // the file ids asked for, in order
        std::map<std::wstring, std::wstring> failing; // file id -> why its download fails
        int64_t nextId{ 9000 }; // the id Telegram gives the bot's next message

        /// <summary>Makes the session s-1 (at rest, its claude running) and its topic.</summary>
        DropBot()
        {
            SessionInfo s = MakeSession(L"s-1", SessionState::WaitingForInput);
            s.live = true;
            s.started = true;
            registry->Upsert(s);
            TopicRecord t;
            t.sessionId = L"s-1";
            t.threadId = kThread;
            t.title = s.title;
            Peer::AddTopic(*bot, t);
        }

        /// <summary>A message of the user's in a topic: what every update carries around the content.</summary>
        /// <param name="content">The content (With, or a text).</param>
        /// <param name="id">The message id.</param>
        /// <param name="thread">The thread (0 = the main view).</param>
        /// <param name="album">Its media_group_id ("" = none).</param>
        /// <returns>The message.</returns>
        static json::Value Sent(json::Value content, int64_t id, int64_t thread = kThread, const std::wstring& album = L"")
        {
            auto who = json::Value::MkObj();
            who.Set(L"id", Num(777));
            content.Set(L"from", who);
            content.Set(L"chat", who);
            content.Set(L"message_id", Num(id));
            content.Set(L"date", Num(NowMsTest() / 1000));
            if (thread != 0)
            {
                content.Set(L"message_thread_id", Num(thread));
            }
            if (!album.empty())
            {
                content.Set(L"media_group_id", json::Value::MkStr(album));
            }
            return content;
        }

        /// <summary>A typed message.</summary>
        /// <param name="text">Its words.</param>
        /// <param name="id">The message id.</param>
        /// <param name="thread">The thread.</param>
        /// <returns>The message.</returns>
        static json::Value Typed(const std::wstring& text, int64_t id, int64_t thread = kThread)
        {
            auto o = json::Value::MkObj();
            o.Set(L"text", json::Value::MkStr(text));
            return Sent(std::move(o), id, thread);
        }

        /// <summary>A document with a caption.</summary>
        /// <param name="fileId">Its file id (its name is fileId + ".pdf").</param>
        /// <param name="caption">The caption ("" = none).</param>
        /// <param name="id">The message id.</param>
        /// <param name="album">Its album.</param>
        /// <param name="size">Its size.</param>
        /// <returns>The message.</returns>
        static json::Value File(const std::wstring& fileId, const std::wstring& caption, int64_t id, const std::wstring& album = L"", int64_t size = 5000)
        {
            return Sent(With(L"document", Media(fileId, fileId + L".pdf", L"application/pdf", size), caption), id, kThread, album);
        }

        /// <summary>The same message, sent as a REPLY to another one.</summary>
        /// <param name="message">The message.</param>
        /// <param name="to">The message it replies to.</param>
        /// <returns>The message, quoting.</returns>
        static json::Value Reply(json::Value message, int64_t to)
        {
            auto quoted = json::Value::MkObj();
            quoted.Set(L"message_id", Num(to));
            message.Set(L"reply_to_message", std::move(quoted));
            return message;
        }

        /// <summary>The user sends a message.</summary>
        /// <param name="message">The message.</param>
        /// <param name="edited">It is an edit.</param>
        void Say(const json::Value& message, bool edited = false)
        {
            Peer::Receive(*bot, message, edited);
        }

        /// <summary>Every file still to come is downloaded (or fails, `failing`), and the tick reads what is in.</summary>
        void Download()
        {
            Peer::SettleDrops(*bot, [this](const DropFile& f) {
                downloads.push_back(f.fileId);
                const auto it = failing.find(f.fileId);
                return it == failing.end() ? std::wstring{} : it->second;
            });
            Peer::DropTick(*bot);
        }

        /// <summary>The session's waiting prompts, as texts.</summary>
        /// <returns>The texts in queue order.</returns>
        std::vector<std::wstring> Queue()
        {
            const auto s = registry->Get(L"s-1"); // a copy of its own: a range over a member of the temporary would dangle
            std::vector<std::wstring> texts;
            for (const auto& q : s->queue)
            {
                texts.push_back(q.text);
            }
            return texts;
        }

        /// <summary>Checks the session's waiting prompts, in order; a mismatch prints both sides.</summary>
        /// <param name="want">The texts they must have.</param>
        /// <param name="what">What the check shows.</param>
        void Expect(const std::vector<std::wstring>& want, const char* what)
        {
            const auto got = Queue();
            CHECK(got == want, what);
            for (size_t i = 0; got != want && i < (std::max)(got.size(), want.size()); ++i)
            {
                std::wprintf(L"         %zu got  [%ls]\n           want [%ls]\n", i, i < got.size() ? got[i].c_str() : L"(none)", i < want.size() ? want[i].c_str() : L"(none)");
            }
        }

        /// <summary>Where a file's copy goes in this bot (read from what the service itself remembers).</summary>
        /// <param name="fileId">The file.</param>
        /// <returns>The path ("" when the bot does not know it).</returns>
        std::wstring PathOf(const std::wstring& fileId)
        {
            for (const auto& f : Peer::State(*bot).dropFiles)
            {
                if (f.fileId == fileId)
                {
                    return f.path;
                }
            }
            return {};
        }

        /// <summary>A prompt's text as it must read: the words, then these files.</summary>
        /// <param name="words">The words.</param>
        /// <param name="fileIds">The files, in order.</param>
        /// <returns>The text.</returns>
        std::wstring Prompt(const std::wstring& words, const std::vector<std::wstring>& fileIds)
        {
            std::vector<std::wstring> paths;
            for (const auto& id : fileIds)
            {
                paths.push_back(PathOf(id));
            }
            return AddDropMentions(words, paths);
        }

        /// <summary>One call the bot would make, as the user sees it.</summary>
        struct Seen
        {
            std::wstring method;
            std::wstring text; // the text it carries
            int64_t messageId{ 0 }; // the message it changes, or the one Telegram gave the post
            int64_t thread{ 0 };
            int64_t quotes{ 0 };
            std::wstring emoji; // a reaction's ("" = taken off)
            std::vector<std::wstring> buttons; // the callback data, row by row
        };

        /// <summary>Sends everything that waits, as Telegram would take it, and tells what went.</summary>
        /// <returns>The calls in the order they were sent.</returns>
        std::vector<Seen> Flush()
        {
            std::vector<Seen> out;
            while (auto item = Peer::Take(*bot))
            {
                Seen seen;
                seen.method = item->method;
                seen.text = item->params.StrAt(L"text");
                if (const auto* rich = item->params.Find(L"rich_message"))
                {
                    seen.text += json::Dump(*rich); // a titled message goes in the rich form: its words are in there
                }
                seen.messageId = item->params.I64At(L"message_id", 0);
                seen.thread = item->params.I64At(L"message_thread_id", 0);
                if (const auto* reply = item->params.Find(L"reply_parameters"))
                {
                    seen.quotes = reply->I64At(L"message_id", 0);
                }
                if (const auto* reaction = item->params.Find(L"reaction"); reaction && !reaction->arr.empty())
                {
                    seen.emoji = reaction->arr[0].StrAt(L"emoji");
                }
                if (const auto* markup = item->params.Find(L"reply_markup"); markup && markup->Find(L"inline_keyboard"))
                {
                    for (const auto& row : markup->Find(L"inline_keyboard")->arr)
                    {
                        for (const auto& button : row.arr)
                        {
                            seen.buttons.push_back(button.StrAt(L"callback_data"));
                        }
                    }
                }
                TgResult yes;
                yes.ok = true;
                yes.httpStatus = 200;
                yes.result = json::Value::MkObj();
                if (seen.method == L"sendMessage" || seen.method == L"sendRichMessage")
                {
                    seen.messageId = nextId++;
                }
                yes.result.Set(L"message_id", Num(seen.messageId));
                yes.result.Set(L"message_thread_id", Num(400)); // the thread a createForumTopic made
                yes.result.Set(L"rich_message", json::Value::MkObj());
                Peer::Finish(*bot, *item, yes);
                out.push_back(std::move(seen));
            }
            return out;
        }

        /// <summary>The first call whose text holds these words.</summary>
        /// <param name="calls">Flush's answer.</param>
        /// <param name="words">The words.</param>
        /// <returns>The call, or nullopt.</returns>
        static std::optional<Seen> Find(const std::vector<Seen>& calls, const std::wstring& words)
        {
            const auto it = std::find_if(calls.begin(), calls.end(), [&](const Seen& s) { return s.text.find(words) != std::wstring::npos; });
            return it == calls.end() ? std::nullopt : std::optional<Seen>{ *it };
        }

        /// <summary>The last reaction these calls put on a message ("-" = none was sent).</summary>
        /// <param name="calls">Flush's answer.</param>
        /// <param name="messageId">The message.</param>
        /// <returns>The emoji; "" = taken off.</returns>
        static std::wstring ReactionOn(const std::vector<Seen>& calls, int64_t messageId)
        {
            std::wstring last = L"-";
            for (const auto& s : calls)
            {
                if (s.method == L"setMessageReaction" && s.messageId == messageId)
                {
                    last = s.emoji;
                }
            }
            return last;
        }

        /// <summary>Did these calls delete a message?</summary>
        /// <param name="calls">Flush's answer.</param>
        /// <param name="messageId">The message.</param>
        /// <returns>True when they did.</returns>
        static bool Deleted(const std::vector<Seen>& calls, int64_t messageId)
        {
            return std::any_of(calls.begin(), calls.end(), [&](const Seen& s) { return s.method == L"deleteMessage" && s.messageId == messageId; });
        }
    };

    const std::wstring kEyes = L"\U0001F440";
    const std::wstring kPencil = L"\x270D";
}

void TestMessagingDropService()
{
    std::wprintf(L"\n== TestMessagingDropService (MESSAGING.md 21.68: the real service from a file's message to the queued prompt) ==\n");

    // ---- 1. a file with a caption: the caption is the prompt ----
    {
        DropBot b;
        b.Say(DropBot::File(L"inv", L"Book this invoice", 11));
        CHECK(b.Queue().empty() && DropBot::ReactionOn(b.Flush(), 11) == kEyes && Peer::State(*b.bot).pendingDrops.size() == 1, "a file is seen (its eyes) and not queued before it is in; a stop now would not lose it");
        b.Say(DropBot::Typed(L"and then mail it", 12));
        CHECK(b.Queue().empty(), "a message sent after it waits behind it");
        b.Download();
        b.Expect({ b.Prompt(L"Book this invoice", { L"inv" }), L"and then mail it" }, "in: the caption is the prompt, with the file's mention; the later message comes after it");
        const auto s = b.registry->Get(L"s-1");
        CHECK(s->queue.size() == 2 && s->queue[0].remoteSource == L"telegram:11" && s->queue[0].remoteThreadId == kThread && s->queue[0].status == PromptStatus::Pending && s->queue[0].label == L"Book this invoice" && s->readUnixMs > 0,
              "the prompt is the file's message in every respect: its source, its topic, its label; the session reads as read");
        CHECK(DropBot::ReactionOn(b.Flush(), 11) == kPencil && Peer::State(*b.bot).pendingDrops.empty() && Peer::State(*b.bot).waitingDrops.empty(), "its message shows the queued mark, and nothing is left to do");
        CHECK(b.PathOf(L"inv").find(L"\\agentmaster\\") != std::wstring::npos && b.PathOf(L"inv").size() > 11 && b.PathOf(L"inv").substr(b.PathOf(L"inv").size() - 10) == L"11-inv.pdf", "the copy is under the temp folder, by the message's id and the file's name");
    }

    // ---- 2. no caption: the user's next message is its prompt ----
    {
        DropBot b;
        b.Say(DropBot::File(L"logo", L"", 21));
        b.Download();
        CHECK(b.Queue().empty() && Peer::State(*b.bot).waitingDrops.count(kThread) == 1, "a file without words waits");
        auto calls = b.Flush();
        const auto notice = DropBot::Find(calls, L"Your next message here goes with it.");
        CHECK(notice && notice->thread == kThread && notice->quotes == 21 && notice->buttons == (std::vector<std::wstring>{ L"fd:send", L"fd:drop" }), "the bot says so under it, with its two buttons");
        Peer::DropTick(*b.bot);
        CHECK(!DropBot::Find(b.Flush(), L"Your next message here goes with it."), "once: the next tick says nothing");
        b.Say(DropBot::Typed(L"/queue", 22));
        CHECK(b.Queue().empty() && Peer::State(*b.bot).waitingDrops.count(kThread) == 1, "a command passes by: the file goes on waiting");
        b.Flush();
        b.Say(DropBot::Typed(L"use this logo on the page", 23));
        b.Expect({ b.Prompt(L"use this logo on the page", { L"logo" }) }, "the next message takes the file: one prompt");
        CHECK(b.registry->Get(L"s-1")->queue.size() == 1 && b.registry->Get(L"s-1")->queue[0].remoteSource == L"telegram:23", "and it is that message's");
        calls = b.Flush();
        CHECK(notice && DropBot::Deleted(calls, notice->messageId) && DropBot::ReactionOn(calls, 21).empty() && DropBot::ReactionOn(calls, 23) == kPencil && Peer::State(*b.bot).waitingDrops.empty(),
              "the notice goes, the file's eyes come off, the message shows the queued mark");
        b.Say(DropBot::Typed(L"thanks", 24));
        b.Expect({ b.Prompt(L"use this logo on the page", { L"logo" }), L"thanks" }, "the message after that is a message like any other");
    }

    // ---- 3. several files, then the words; words typed before the notice was posted ----
    {
        DropBot b;
        b.Say(DropBot::File(L"one", L"", 31));
        b.Say(DropBot::File(L"two", L"", 32));
        b.Say(DropBot::Typed(L"compare these", 33));
        CHECK(b.Queue().empty() && Peer::State(*b.bot).pendingDrops.size() == 2, "the words wait behind the downloads; the second file does not wait for the first (a stop now would lose neither)");
        b.Download();
        b.Expect({ b.Prompt(L"compare these", { L"one", L"two" }) }, "two files and the words after them are one prompt");
        CHECK(!DropBot::Find(b.Flush(), L"are in"), "nothing had to wait, so no notice was posted");

        // A file with a caption takes the one that waits along.
        b.Say(DropBot::File(L"three", L"", 34));
        b.Download();
        b.Say(DropBot::File(L"four", L"now with this one", 35));
        b.Download();
        b.Expect({ b.Prompt(L"compare these", { L"one", L"two" }), b.Prompt(L"now with this one", { L"four", L"three" }) }, "a captioned file's prompt takes the waiting file too");
    }

    // ---- 4. the notice's buttons ----
    {
        DropBot b;
        b.Say(DropBot::File(L"log", L"", 41));
        b.Download();
        auto notice = DropBot::Find(b.Flush(), L"is in.");
        CHECK(notice.has_value() && Peer::TapDrop(*b.bot, kDropCallbackSend, kThread, notice ? notice->messageId : 0) == L"\x25B6 Queued.", "Send it alone: a toast");
        b.Expect({ b.Prompt(L"", { L"log" }) }, "the file alone is the prompt");
        CHECK(b.registry->Get(L"s-1")->queue.size() == 1 && b.registry->Get(L"s-1")->queue[0].label == L"\U0001F4CE log.pdf" && b.registry->Get(L"s-1")->queue[0].remoteSource == L"telegram:41",
              "labelled by its name, and the file's message is the prompt's");
        CHECK(notice && DropBot::Deleted(b.Flush(), notice->messageId), "and the notice goes");
        CHECK(!Peer::TapDrop(*b.bot, kDropCallbackSend, kThread, 555).empty() && b.Queue().size() == 1 && DropBot::Deleted(b.Flush(), 555), "a second tap sends nothing and takes the dead notice away");

        // Drop it: the bot's copy is deleted. The stand-in download writes a real one here.
        b.Say(DropBot::File(L"junk", L"", 42));
        std::wstring copy;
        Peer::SettleDrops(*b.bot, [&](const DropFile& f) {
            copy = f.path;
            const size_t leaf = f.path.rfind(L'\\');
            const size_t tag = f.path.rfind(L'\\', leaf - 1);
            ::CreateDirectoryW(f.path.substr(0, tag).c_str(), nullptr);
            ::CreateDirectoryW(f.path.substr(0, leaf).c_str(), nullptr);
            const HANDLE file = ::CreateFileW(f.path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                ::CloseHandle(file);
            }
            return std::wstring{};
        });
        Peer::DropTick(*b.bot);
        const bool there = ::GetFileAttributesW(copy.c_str()) != INVALID_FILE_ATTRIBUTES;
        notice = DropBot::Find(b.Flush(), L"is in.");
        CHECK(there && notice && Peer::TapDrop(*b.bot, kDropCallbackForget, kThread, notice->messageId) == L"\U0001F5D1 Dropped." && b.Queue().size() == 1, "Drop it: nothing is queued");
        CHECK(::GetFileAttributesW(copy.c_str()) == INVALID_FILE_ATTRIBUTES && b.PathOf(L"junk").empty() && Peer::State(*b.bot).waitingDrops.empty(), "its copy is deleted and forgotten");
        ::RemoveDirectoryW(copy.substr(0, copy.rfind(L'\\')).c_str()); // this test's own tag folder; stays when anything else is in it
    }

    // ---- 5. an album is ONE prompt ----
    {
        DropBot b;
        b.Say(DropBot::File(L"a1", L"", 51, L"album-1"));
        b.Say(DropBot::File(L"a2", L"which is best?", 52, L"album-1"));
        b.Say(DropBot::File(L"a3", L"", 53, L"album-1"));
        CHECK(Peer::State(*b.bot).pendingDrops.size() == 3, "every item of it is remembered for a stop");
        b.Download();
        b.Expect({ b.Prompt(L"which is best?", { L"a1", L"a2", L"a3" }) }, "one prompt with every file in order");
        CHECK(b.registry->Get(L"s-1")->queue.size() == 1 && b.registry->Get(L"s-1")->queue[0].remoteSource == L"telegram:52", "its message is the one that has the words");
        auto calls = b.Flush();
        CHECK(DropBot::ReactionOn(calls, 51).empty() && DropBot::ReactionOn(calls, 52) == kPencil, "the eyes leave the first picture, the queued mark goes on the one with the words");
        auto cross = DropBot::Typed(L"\x274C", 54);
        auto to = json::Value::MkObj();
        to.Set(L"message_id", Num(53));
        cross.Set(L"reply_to_message", to);
        b.Say(cross);
        CHECK(b.Queue().empty(), "an X in reply to ANY picture of the album takes the prompt out of the queue");
    }

    // ---- 6. a file that could not be taken ----
    {
        DropBot b;
        b.failing[L"bad"] = L"the download failed (timeout)";
        b.Say(DropBot::File(L"bad", L"Book this", 61));
        b.Download();
        auto calls = b.Flush();
        const auto told = DropBot::Find(calls, L"bad.pdf: the download failed (timeout)");
        CHECK(b.Queue().empty() && told && told->quotes == 61 && DropBot::ReactionOn(calls, 61).empty(), "nothing goes to the session, the bot says why under the file, and its eyes come off");

        b.Say(DropBot::File(L"ok1", L"compare them", 62, L"album-2"));
        b.Say(DropBot::File(L"bad", L"", 63, L"album-2"));
        b.Say(DropBot::File(L"huge", L"", 64, L"album-2", static_cast<int64_t>(kDropMaxBytes) + 5));
        b.Download();
        CHECK(b.Queue().empty() && Peer::State(*b.bot).waitingDrops.count(kThread) == 1 && std::count(b.downloads.begin(), b.downloads.end(), L"huge") == 0, "an album some of which is missing waits (one too large is never asked for)");
        const auto notice = DropBot::Find(b.Flush(), L"send it without the rest?");
        CHECK(notice && notice->text.find(L"bad.pdf") != std::wstring::npos && notice->text.find(L"huge.pdf") != std::wstring::npos && notice->text.find(L"ok1.pdf") != std::wstring::npos, "the notice names what is in and what is not");
        b.Say(DropBot::Typed(L"another thing", 65));
        b.Expect({ L"another thing" }, "a message does not take it");
        CHECK(Peer::State(*b.bot).waitingDrops.count(kThread) == 1, "it has its words, and waits for the OK");
        b.Say(DropBot::File(L"ok1", L"compare the two", 62, L"album-2"), true);
        b.Expect({ L"another thing" }, "an edit of its caption is no OK: it goes on waiting");
        Peer::TapDrop(*b.bot, kDropCallbackSend, kThread, notice ? notice->messageId : 0);
        b.Expect({ L"another thing", b.Prompt(L"compare the two", { L"ok1" }) }, "Send without the rest: the newest words, with the files that are in");
    }

    // ---- 7. refused at once: a command as the caption, a file over the limit, a closed session, the dedicated topics ----
    {
        DropBot b;
        const auto refused = [&](const json::Value& message, const std::wstring& words, const char* what) {
            b.Say(message);
            const auto told = DropBot::Find(b.Flush(), words);
            CHECK(told && told->quotes == message.I64At(L"message_id", 0) && Peer::State(*b.bot).pendingDrops.empty() && b.Queue().empty(), what);
        };
        refused(DropBot::File(L"x", L"/rename new name", 71), L"/rename", "a bot command as the caption is refused before any download");
        refused(DropBot::File(L"x", L"/exit", 72), L"/exit", "so is a Claude Code command that is refused when typed");
        refused(DropBot::File(L"x", L"Book this", 73, L"", static_cast<int64_t>(kDropMaxBytes) + 5), L"Telegram lets a bot download 20 MB at most", "a file over the limit is refused when it arrives");
        b.Say(DropBot::File(L"y1", L"/note keep it", 74, L"album-3"));
        b.Say(DropBot::File(L"y2", L"", 75, L"album-3"));
        const auto calls = b.Flush();
        CHECK(DropBot::Find(calls, L"/note") && std::count_if(calls.begin(), calls.end(), [](const DropBot::Seen& s) { return s.quotes != 0; }) == 1 && Peer::State(*b.bot).pendingDrops.empty(), "a refused album is answered once");
        Peer::SetDedicatedTopics(*b.bot, 61, 62);
        refused(DropBot::Sent(With(L"document", Media(L"x", L"x.pdf", L"", 9), L"find this"), 76, 61), L"reads words only", "the Search topic");
        // §21.69: the voice2text topic takes a file: with no text to link it to, it says how to link it.
        b.Say(DropBot::Sent(With(L"document", Media(L"x", L"x.pdf", L"", 9)), 77, 62));
        const auto vt = DropBot::Find(b.Flush(), L"No text has this file yet");
        CHECK(vt && vt->quotes == 77, "the voice2text topic");
        b.registry->Update(L"s-1", [](SessionInfo& s) { s.live = false; });
        refused(DropBot::File(L"x", L"Book this", 78), L"This session is closed", "a closed session's topic");
        CHECK(b.downloads.empty(), "nothing was downloaded for any of them");
    }

    // ---- 8. /steer as the caption ----
    {
        DropBot b;
        b.registry->Update(L"s-1", [](SessionInfo& s) { s.started = false; }); // a parked tab: the steer waits FIRST in the queue, where it can be read
        b.Say(DropBot::Typed(L"planned before", 80));
        b.Say(DropBot::File(L"fix", L"/steer use this patch", 81));
        b.Download();
        b.Expect({ b.Prompt(L"use this patch", { L"fix" }), L"planned before" }, "a /steer caption goes the steer's way, with its file: ahead of what waits");
        b.Say(DropBot::File(L"raw", L"", 82));
        b.Download();
        b.Say(DropBot::Typed(L"/steer and this one", 83));
        b.Expect({ b.Prompt(L"and this one", { L"raw" }), b.Prompt(L"use this patch", { L"fix" }), L"planned before" }, "a typed /steer takes the file that waits (the newest steer goes first, as ever)");
    }

    // ---- 9. edits ----
    {
        DropBot b;
        b.Say(DropBot::File(L"e1", L"first words", 91));
        b.Say(DropBot::File(L"e1", L"better words", 91), true);
        b.Download();
        b.Expect({ b.Prompt(L"better words", { L"e1" }) }, "a caption changed while its file comes in: the new words go");
        b.Say(DropBot::File(L"e1", L"best words", 91), true);
        b.Expect({ b.Prompt(L"best words", { L"e1" }) }, "changed while the prompt waits: the new words, the same file");
        b.Flush();
        b.Say(DropBot::File(L"other", L"best words", 91), true);
        CHECK(DropBot::Find(b.Flush(), L"An edit cannot change a file").has_value(), "another file put into the message is refused");
        b.Expect({ b.Prompt(L"best words", { L"e1" }) }, "and nothing changes");

        b.Say(DropBot::File(L"e2", L"", 92));
        b.Download();
        b.Flush();
        b.Say(DropBot::File(L"e2", L"these are the words", 92), true);
        b.Expect({ b.Prompt(L"best words", { L"e1" }), b.Prompt(L"these are the words", { L"e2" }) }, "a caption added to a file that waits is its prompt");
        CHECK(Peer::State(*b.bot).waitingDrops.empty(), "and nothing waits any more");
    }

    // ---- 10. a stop during the download: the next start takes the file again ----
    {
        DropBot before;
        before.Say(DropBot::File(L"r1", L"Book this", 101));
        before.Say(DropBot::File(L"r2", L"", 102, L"album-4"));
        before.Say(DropBot::File(L"r3", L"both of these", 103, L"album-4"));
        const json::Value saved = Peer::Saved(*before.bot);

        DropBot after;
        Peer::Restart(*after.bot, saved, true);
        after.registry->Update(L"s-1", [](SessionInfo& s) { s.live = false; }); // its window has not brought the tab back
        Peer::DropTick(*after.bot);
        CHECK(!DropBot::Find(after.Flush(), L"This session is closed") && Peer::State(*after.bot).pendingDrops.size() == 3, "a start: the session still reads closed, so its files wait - and nobody is told it is closed");
        after.registry->Update(L"s-1", [](SessionInfo& s) { s.live = true; });
        after.Say(DropBot::File(L"r4", L"sent meanwhile", 104));
        CHECK(Peer::State(*after.bot).pendingDrops.size() == 4, "the tab is back; a new file is remembered like the others");
        Peer::DropTick(*after.bot);
        after.Download();
        after.Expect({ after.Prompt(L"sent meanwhile", { L"r4" }), after.Prompt(L"Book this", { L"r1" }), after.Prompt(L"both of these", { L"r2", L"r3" }) },
                     "what the LAST run left is taken now, inside the hold still, the album as one prompt - and the new file not a second time");
        after.Download();
        CHECK(after.Queue().size() == 3 && Peer::State(*after.bot).pendingDrops.empty(), "once");

        DropBot closed;
        Peer::Restart(*closed.bot, saved, true);
        closed.registry->Update(L"s-1", [](SessionInfo& s) { s.live = false; });
        Peer::EndStartupHold(*closed.bot);
        Peer::DropTick(*closed.bot);
        const auto told = closed.Flush();
        CHECK(std::count_if(told.begin(), told.end(), [](const DropBot::Seen& s) { return s.text.find(L"This session is closed") != std::wstring::npos; }) == 2 && Peer::State(*closed.bot).pendingDrops.empty(),
              "a session that did not come back: its topic says so under each message once the hold is over, and nothing is kept");
    }

    // ---- 11. the topic of a waiting file ----
    {
        DropBot b;
        CHECK(!Peer::IdleDeleteWaits(*b.bot, L"s-1"), "an idle session's topic leaves the list");
        b.Say(DropBot::File(L"w1", L"", 111));
        CHECK(Peer::IdleDeleteWaits(*b.bot, L"s-1"), "not while a file for it is being downloaded");
        b.Download();
        CHECK(Peer::IdleDeleteWaits(*b.bot, L"s-1"), "nor while the file waits there for its words, however long that takes");
        auto notice = DropBot::Find(b.Flush(), L"is in.");

        // The topic is made again: the file follows it.
        Peer::ForgetTopic(*b.bot, L"s-1");
        Peer::DropTick(*b.bot);
        CHECK(Peer::State(*b.bot).waitingDrops.count(kThread) == 1 && !DropBot::Find(b.Flush(), L"is in."), "a topic that is gone while its session runs: the file waits for the new one");
        TopicRecord again;
        again.sessionId = L"s-1";
        again.threadId = 301;
        Peer::AddTopic(*b.bot, again);
        Peer::DropTick(*b.bot);
        notice = DropBot::Find(b.Flush(), L"is in.");
        CHECK(notice && notice->thread == 301 && notice->quotes == 0 && Peer::State(*b.bot).waitingDrops.count(301) == 1, "its new topic has the file and a notice of its own (the file's message is gone: nothing to quote)");
        b.Say(DropBot::Typed(L"use it", 112, 301));
        b.Expect({ b.Prompt(L"use it", { L"w1" }) }, "and the next message there takes it");

        // The session is closed: its topic goes, and the file with it.
        b.Say(DropBot::Sent(With(L"document", Media(L"w2", L"w2.pdf", L"", 9)), 113, 301));
        b.Download();
        Peer::ForgetTopic(*b.bot, L"s-1");
        b.registry->Update(L"s-1", [](SessionInfo& s) { s.live = false; });
        Peer::DropTick(*b.bot);
        CHECK(Peer::State(*b.bot).waitingDrops.empty(), "a closed session's waiting file goes with its topic");
    }

    // ---- 12. a voice note sent after a file ----
    {
        DropBot b;
        Peer::VoiceEngineThatNeverRuns(*b.bot);
        b.Say(DropBot::File(L"pic", L"", 121));
        b.Say(DropBot::Sent(With(L"voice", Media(L"v1", L"", L"audio/ogg", 900)), 122));
        CHECK(b.Queue().empty(), "a note sent while a file comes in takes no place in the queue yet");
        Peer::Transcribe(*b.bot, L"what is in this picture");
        Peer::DropTick(*b.bot);
        CHECK(b.Queue().empty(), "its words are in first, and still wait for the file");
        b.Download();
        b.Expect({ b.Prompt(L"what is in this picture", { L"pic" }) }, "the spoken words are the file's prompt");
        CHECK(b.registry->Get(L"s-1")->queue.size() == 1 && b.registry->Get(L"s-1")->queue[0].remoteSource == L"telegram:122", "and the note is the prompt's message");

        // While the file waits, a message typed after the note does not take the file from it.
        b.Say(DropBot::File(L"pic2", L"", 123));
        b.Download();
        b.Say(DropBot::Sent(With(L"voice", Media(L"v2", L"", L"audio/ogg", 900)), 124));
        b.Say(DropBot::Typed(L"typed later", 125));
        CHECK(b.Queue().size() == 1, "the typed message waits behind the note");
        Peer::Transcribe(*b.bot, L"and this one");
        Peer::DropTick(*b.bot);
        b.Expect({ b.Prompt(L"what is in this picture", { L"pic" }), b.Prompt(L"and this one", { L"pic2" }), L"typed later" }, "the note takes the file it was sent after, the typed message comes behind it");

        // Without a file a note keeps its place in the queue from its arrival (21.65).
        b.Say(DropBot::Sent(With(L"voice", Media(L"v3", L"", L"audio/ogg", 900)), 126));
        CHECK(b.Queue().size() == 4 && b.registry->Get(L"s-1")->queue[3].remoteTranscribing, "a note with no file before it is a queued prompt at once, as ever");
    }

    // ---- 13. a caption no other reading may take ----
    {
        DropBot b;
        b.Say(DropBot::File(L"c1", L"btw here is the logo", 131));
        b.Say(DropBot::File(L"c2", L"\x274C", 132));
        b.Download();
        b.Expect({ b.Prompt(L"btw here is the logo", { L"c1" }), b.Prompt(L"\x274C", { L"c2" }) }, "a caption that starts with btw, or is an X, is a file's prompt: no side question, no queue gesture");
    }

    // ---- 14. the copy is gone when the prompt goes ----
    {
        DropBot b;
        b.Say(DropBot::File(L"gone", L"Book this", 141));
        b.Download();
        b.Flush();
        const auto prompt = b.registry->Get(L"s-1")->queue[0];
        Peer::FetchMissing(*b.bot, L"s-1", prompt);
        const auto told = DropBot::Find(b.Flush(), L"The PC no longer has a file of this prompt");
        CHECK(told && told->quotes == 141 && told->text.find(L"gone.pdf") != std::wstring::npos, "a copy that is gone and cannot be fetched again is told, by its name");
        QueuedPrompt plain = prompt;
        plain.text = L"no file";
        Peer::FetchMissing(*b.bot, L"s-1", plain);
        CHECK(b.Flush().empty(), "a prompt without files costs nothing");
    }

    // ---- 15. a file in the main view, and in a thread no session owns ----
    {
        DropBot b;
        b.Say(DropBot::Sent(With(L"document", Media(L"m1", L"m1.pdf", L"", 9), L"Start with this"), 151, 0));
        const auto opened = b.Flush();
        CHECK(std::any_of(opened.begin(), opened.end(), [](const DropBot::Seen& s) { return s.method == L"createForumTopic"; }) && b.downloads.empty(), "a file written in the main view opens a new session's thread; nothing is downloaded yet");
        // The thread's start runs on a worker of the service: waited for, or it would outlive this test (its picker is its last post).
        std::vector<DropBot::Seen> started;
        const auto picker = [&] { return std::any_of(started.begin(), started.end(), [](const DropBot::Seen& s) { return s.thread == 400 && !s.buttons.empty(); }); };
        for (int i = 0; i < 200 && !picker(); ++i)
        {
            ::Sleep(25);
            const auto more = b.Flush();
            started.insert(started.end(), more.begin(), more.end());
        }
        CHECK(picker() && DropBot::ReactionOn(started, 151) == kEyes, "that thread holds the file and asks where the session starts");
        b.Say(DropBot::Sent(With(L"document", Media(L"m2", L"m2.pdf", L"", 9), L"for the new one"), 152, 401));
        CHECK(DropBot::ReactionOn(b.Flush(), 152) == kEyes && Peer::State(*b.bot).pendingDrops.empty() && b.Queue().empty(), "a thread no session owns holds it for its session, like its words");
    }

    // ---- 16. a file sent as a reply to a waiting message is LINKED to it (21.69) ----
    {
        DropBot b;
        b.Say(DropBot::Typed(L"compare with this", 201));
        b.Flush();
        b.Say(DropBot::Reply(DropBot::File(L"shot", L"", 202), 201));
        CHECK(b.Queue().size() == 1 && Peer::State(*b.bot).waitingDrops.empty(), "linked: no prompt of its own and nothing waits, before the download");
        b.Download();
        b.Expect({ b.Prompt(L"compare with this", { L"shot" }) }, "linked: the message's prompt has the file");
        const auto linked = b.registry->Get(L"s-1")->queue[0];
        CHECK(linked.remoteSource == L"telegram:201" && linked.remoteParts.size() == 2 && linked.remoteParts[1].messageId == 202 && linked.remoteParts[1].linked, "linked: it keeps its own message, the file is a part behind it");
        CHECK(DropBot::ReactionOn(b.Flush(), 202) == std::wstring{ kDropLinkedReaction }, "linked: the file's message says so");

        // A lone cross replying to the FILE takes only the file.
        b.Say(DropBot::Reply(DropBot::Typed(L"\x274C", 203), 202));
        b.Expect({ L"compare with this" }, "a cross on a linked file takes only that file");
        CHECK(DropBot::ReactionOn(b.Flush(), 202).empty(), "and its mark comes off");
    }

    // ---- 17. a reply to a voice note that is still being transcribed, and an album ----
    {
        DropBot b;
        Peer::VoiceEngineThatNeverRuns(*b.bot);
        b.Say(DropBot::Sent(With(L"voice", Media(L"v1", L"", L"audio/ogg", 900)), 210));
        b.Say(DropBot::Reply(DropBot::File(L"pic", L"", 211), 210));
        b.Download();
        CHECK(b.Queue().size() == 1, "slot: the file joins the note's slot");
        Peer::Transcribe(*b.bot, L"what is this");
        Peer::DropTick(*b.bot);
        b.Expect({ b.Prompt(L"what is this", { L"pic" }) }, "slot: the transcript and the file are one prompt");

        DropBot a;
        a.Say(DropBot::Typed(L"look at these", 220));
        a.Say(DropBot::Reply(DropBot::File(L"a1", L"", 221, L"al"), 220));
        a.Say(DropBot::File(L"a2", L"", 222, L"al"));
        a.Say(DropBot::File(L"a3", L"", 223, L"al"));
        a.Download();
        a.Expect({ a.Prompt(L"look at these", { L"a1", L"a2", L"a3" }) }, "album: items that repeat no reply follow the first, all on one line");
        CHECK(a.registry->Get(L"s-1")->queue[0].remoteParts.size() == 2, "album: one part");
    }

    // ---- 18. a reply to a message Claude has already, and a command as the caption ----
    {
        DropBot b;
        b.Say(DropBot::Typed(L"already sent", 230));
        b.registry->Update(L"s-1", [](SessionInfo& s) { s.queue[0].status = PromptStatus::Sent; });
        b.Say(DropBot::Reply(DropBot::File(L"late", L"", 231), 230));
        b.Download();
        const auto told = DropBot::Find(b.Flush(), L"is with Claude already");
        CHECK(told && b.Queue().size() == 1 && Peer::State(*b.bot).waitingDrops.count(kThread) == 1, "late: it waits for the next message, and the notice says why");
        b.Say(DropBot::Typed(L"now use it", 232));
        b.Expect({ L"already sent", b.Prompt(L"now use it", { L"late" }) }, "late: the next message takes it");

        DropBot c;
        c.Say(DropBot::Typed(L"type", 240));
        c.Say(DropBot::Reply(DropBot::File(L"cmd", L"/review this", 241), 240));
        c.Download();
        const auto queue = c.Queue();
        CHECK(queue.size() == 2 && queue[0] == L"type" && queue[1].find(L"/review this") == 0, "command: a caption that is a command is a prompt of its own, whatever it replies to");
    }

    // ---- 19. a reply to a message that still waits in the topic's lane ----
    {
        DropBot b;
        b.Say(DropBot::File(L"first", L"look", 261));
        b.Say(DropBot::Typed(L"and this", 262)); // behind the download
        b.Say(DropBot::Reply(DropBot::File(L"pic", L"", 263), 262));
        CHECK(b.Queue().empty() && Peer::State(*b.bot).pendingDrops.size() == 2, "lane: it waits behind what it replies to");
        b.Download(); // the first file; the lane then hands over the message and the file linked to it
        b.Download(); // the linked file's own copy
        b.Expect({ b.Prompt(L"look", { L"first" }), b.Prompt(L"and this", { L"pic" }) }, "lane: it is linked in its turn");
        CHECK(Peer::State(*b.bot).waitingDrops.empty() && Peer::State(*b.bot).pendingDrops.empty(), "lane: nothing is left");
    }
}
