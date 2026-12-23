// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 harness — the CARD NOTIFICATIONS' engine half (doc/agentmaster/NOTIFICATIONS.md §11; the user's picks of
// 2026-11-27). What is pinned here, without a window, a notification or a model call:
//   * NotificationCard.h: the style's settings word both ways (anything but "windows" reads Card), the Do-not-disturb / full-
//     screen route (a card never breaks through Do not disturb), the click payload ("card:<id>" brings the card back; a bare id
//     jumps, as every older notification), the stack's layout (newest at the bottom, right-aligned, gaps), the on-screen clock
//     with its hover pause, and the card's words (the joined dim line, the one-line shortening, the queue line);
//   * NotificationSummary.h: the model's default and "off", the turn's head-and-tail cut, the user prompt's parts, and the
//     answer's cleaning (labels, quotes, Markdown, the two-line budget, an empty answer = no summary);
//   * StatusIconAnimation.h: the GIF loop's timeline (the ring's blink, the glow's key frames, the sparks' fade and climb, the
//     draft dots' wave) and that every motion ends where it began, so the loop has no seam;
//   * StatusIconPicture: a still and a looping picture drawn and DECODED back with WIC — the size, the frame count, each frame's
//     delay, the loop extension, the dot's color at its center, a transparent corner — the cache name, the folder cache's reuse
//     and its prune.

#include "m5_tests.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <optional>
#include <propvarutil.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include "../NotificationCard.h"
#include "../NotificationSummary.h"
#include "../StatusIconAnimation.h"
#include "../StatusIconPicture.h"

namespace
{
    /// <summary>A fresh scratch folder under %TEMP% for one block (never the live profile); it does not exist yet.</summary>
    /// <param name="what">A short tag naming the block.</param>
    /// <returns>The folder's path.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    std::wstring NotifyScratchDir(const wchar_t* what)
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        return std::wstring{ tmp } + L"am-notify-test-" + what + L"-" + NewSessionId();
    }

    /// <summary>What the decode of a GIF found (DecodeGif).</summary>
    struct DecodedGif
    {
        bool ok{ false };
        UINT frames{ 0 };
        UINT width{ 0 };
        UINT height{ 0 };
        std::vector<USHORT> delays; // each frame's /grctlext/Delay (hundredths), 0 when absent
        bool loops{ false }; // the NETSCAPE2.0 application extension is present
        std::vector<uint32_t> firstFrame; // the first frame as straight BGRA (0xAARRGGBB per pixel), top-down
    };

    /// <summary>Decodes a GIF's bytes with WIC: its frames, their delays, its loop extension and its first frame's pixels.</summary>
    /// <param name="bytes">The file's bytes.</param>
    /// <returns>What was found (ok = false on any failure).</returns>
    /// <remarks>Never throws: a failure reads as ok = false, which the checks report.</remarks>
    DecodedGif DecodeGif(const std::vector<uint8_t>& bytes) noexcept
    {
        using Microsoft::WRL::ComPtr;
        // COM for this call, released LAST: declared before every COM pointer below, so its destructor runs after theirs. A
        // CoUninitialize while WIC objects are still alive can unload WIC under them (an access violation at their Release).
        struct ComScope
        {
            HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            ~ComScope()
            {
                if (SUCCEEDED(hr))
                {
                    ::CoUninitialize();
                }
            }
        } com;
        DecodedGif d;
        try
        {
            ComPtr<IWICImagingFactory> wic;
            if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))))
            {
                return d;
            }
            ComPtr<IStream> stream;
            stream.Attach(::SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size())));
            ComPtr<IWICBitmapDecoder> decoder;
            if (!stream || FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)))
            {
                return d;
            }
            decoder->GetFrameCount(&d.frames);
            ComPtr<IWICMetadataQueryReader> global;
            if (SUCCEEDED(decoder->GetMetadataQueryReader(&global)))
            {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(global->GetMetadataByName(L"/appext/application", &v)))
                {
                    d.loops = (v.vt == (VT_UI1 | VT_VECTOR)) && v.caub.cElems == 11 && std::memcmp(v.caub.pElems, "NETSCAPE2.0", 11) == 0;
                    PropVariantClear(&v);
                }
            }
            for (UINT i = 0; i < d.frames; ++i)
            {
                ComPtr<IWICBitmapFrameDecode> frame;
                if (FAILED(decoder->GetFrame(i, &frame)))
                {
                    return d;
                }
                USHORT delay = 0;
                ComPtr<IWICMetadataQueryReader> meta;
                if (SUCCEEDED(frame->GetMetadataQueryReader(&meta)))
                {
                    PROPVARIANT v;
                    PropVariantInit(&v);
                    if (SUCCEEDED(meta->GetMetadataByName(L"/grctlext/Delay", &v)) && v.vt == VT_UI2)
                    {
                        delay = v.uiVal;
                    }
                    PropVariantClear(&v);
                }
                d.delays.push_back(delay);
                if (i == 0)
                {
                    frame->GetSize(&d.width, &d.height);
                    ComPtr<IWICFormatConverter> bgra;
                    if (FAILED(wic->CreateFormatConverter(&bgra)) ||
                        FAILED(bgra->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
                    {
                        return d;
                    }
                    d.firstFrame.resize(static_cast<size_t>(d.width) * d.height);
                    if (FAILED(bgra->CopyPixels(nullptr, d.width * 4, static_cast<UINT>(d.firstFrame.size() * 4), reinterpret_cast<BYTE*>(d.firstFrame.data()))))
                    {
                        return d;
                    }
                }
            }
            d.ok = true;
        }
        catch (...)
        {
            d.ok = false;
        }
        return d;
    }

    /// <summary>Whether two colors' RGB channels are each within a tolerance (the encoder's palette may move a channel a little).</summary>
    /// <param name="a">One color (0xAARRGGBB; alpha ignored).</param>
    /// <param name="b">The other.</param>
    /// <param name="tolerance">The largest difference per channel.</param>
    /// <returns>True when every channel is close.</returns>
    bool NearRgb(uint32_t a, uint32_t b, int tolerance) noexcept
    {
        for (int shift = 0; shift <= 16; shift += 8)
        {
            const int x = static_cast<int>((a >> shift) & 0xFF);
            const int y = static_cast<int>((b >> shift) & 0xFF);
            if (x - y > tolerance || y - x > tolerance)
            {
                return false;
            }
        }
        return true;
    }

    void TestNotificationRules()
    {
        std::wprintf(L"== NotificationCard.h: the style, the route, the payload, the stack, the clock, the words (NOTIFICATIONS.md section 11) ==\n");
        // The style's word: only "windows" picks the Windows style; everything else is the default card.
        CHECK(ParseNotificationStyle(L"windows") == NotificationStyle::Windows, "style: \"windows\" reads Windows");
        CHECK(ParseNotificationStyle(L"  WINDOWS \t") == NotificationStyle::Windows, "style: case and blanks are ignored");
        CHECK(ParseNotificationStyle(L"card") == NotificationStyle::Card, "style: \"card\" reads Card");
        CHECK(ParseNotificationStyle(L"") == NotificationStyle::Card, "style: an empty word reads the default Card");
        CHECK(ParseNotificationStyle(L"window") == NotificationStyle::Card, "style: a near miss reads Card, never Windows");
        CHECK(ParseNotificationStyle(L"popup-v2") == NotificationStyle::Card, "style: a newer build's word reads Card");
        CHECK(NotificationStyleToken(NotificationStyle::Windows) == L"windows" && NotificationStyleToken(NotificationStyle::Card) == L"card", "style: the words written back");
        CHECK(ParseNotificationStyle(NotificationStyleToken(NotificationStyle::Windows)) == NotificationStyle::Windows, "style: the word round-trips");
        // The original Windows notification (the user's pick of 2026-11-28): only "original" picks it.
        CHECK(ParseNotificationStyle(L"original") == NotificationStyle::WindowsOriginal, "style: \"original\" reads the original Windows notification");
        CHECK(ParseNotificationStyle(L" Original\t") == NotificationStyle::WindowsOriginal, "style: the original's word ignores case and blanks");
        CHECK(ParseNotificationStyle(L"origin") == NotificationStyle::Card && ParseNotificationStyle(L"originals") == NotificationStyle::Card,
              "style: a near miss of \"original\" reads Card");
        CHECK(NotificationStyleToken(NotificationStyle::WindowsOriginal) == L"original", "style: the original's word written back");
        for (const auto style : { NotificationStyle::Card, NotificationStyle::Windows, NotificationStyle::WindowsOriginal })
        {
            CHECK(ParseNotificationStyle(NotificationStyleToken(style)) == style, "style: every style's word round-trips");
        }
        // The picture: every style but the original carries it (the card's silent post and its Do-not-disturb fallback too).
        CHECK(NotificationStyleShowsPicture(NotificationStyle::Card) && NotificationStyleShowsPicture(NotificationStyle::Windows),
              "picture: the card and the Windows style carry the animated icon");
        CHECK(!NotificationStyleShowsPicture(NotificationStyle::WindowsOriginal), "picture: the original Windows notification carries none");

        // Windows' mode and the shell's state, folded.
        CHECK(SystemNotifyModeFromValue(0) == SystemNotifyMode::Unrestricted, "mode: 0 = Unrestricted");
        CHECK(SystemNotifyModeFromValue(1) == SystemNotifyMode::PriorityOnly, "mode: 1 = PriorityOnly (Do not disturb on)");
        CHECK(SystemNotifyModeFromValue(2) == SystemNotifyMode::AlarmsOnly, "mode: 2 = AlarmsOnly");
        CHECK(SystemNotifyModeFromValue(7) == SystemNotifyMode::PriorityOnly, "mode: an unknown value is a restriction");
        CHECK(ShellNotifyStateFromQuns(5) == ShellNotifyState::Accepts && ShellNotifyStateFromQuns(7) == ShellNotifyState::Accepts, "shell: accepts + a Store app = Accepts");
        for (const int busy : { 1, 2, 3, 4, 6 })
        {
            CHECK(ShellNotifyStateFromQuns(busy) == ShellNotifyState::Busy, "shell: not present / busy / D3D full screen / presentation / quiet time = Busy");
        }
        CHECK(ShellNotifyStateFromQuns(0) == ShellNotifyState::Unknown && ShellNotifyStateFromQuns(99) == ShellNotifyState::Unknown, "shell: out of range = Unknown");

        // The route: the card only while Windows notifies freely and the shell accepts; the Windows style always Windows'.
        using R = NotificationRoute;
        CHECK(DecideNotificationRoute(NotificationStyle::Card, SystemNotifyMode::Unrestricted, ShellNotifyState::Accepts) == R::CardAndSilentToast, "route: card, free, accepting -> the card");
        CHECK(DecideNotificationRoute(NotificationStyle::Card, SystemNotifyMode::Unknown, ShellNotifyState::Unknown) == R::CardAndSilentToast, "route: nothing readable (Windows 10, a failed query) -> the card");
        CHECK(DecideNotificationRoute(NotificationStyle::Card, SystemNotifyMode::PriorityOnly, ShellNotifyState::Accepts) == R::WindowsToast, "route: Do not disturb -> Windows' own notification (its priority list decides)");
        CHECK(DecideNotificationRoute(NotificationStyle::Card, SystemNotifyMode::AlarmsOnly, ShellNotifyState::Accepts) == R::WindowsToast, "route: alarms only -> Windows'");
        CHECK(DecideNotificationRoute(NotificationStyle::Card, SystemNotifyMode::Unrestricted, ShellNotifyState::Busy) == R::WindowsToast, "route: a full-screen app -> Windows' (it queues it)");
        CHECK(DecideNotificationRoute(NotificationStyle::Windows, SystemNotifyMode::Unrestricted, ShellNotifyState::Accepts) == R::WindowsToast, "route: the Windows style is always Windows'");
        for (const auto mode : { SystemNotifyMode::Unrestricted, SystemNotifyMode::PriorityOnly, SystemNotifyMode::AlarmsOnly, SystemNotifyMode::Unknown })
        {
            for (const auto shell : { ShellNotifyState::Accepts, ShellNotifyState::Busy, ShellNotifyState::Unknown })
            {
                CHECK(DecideNotificationRoute(NotificationStyle::WindowsOriginal, mode, shell) == R::WindowsToast,
                      "route: the original Windows notification is always Windows' own, never the card");
            }
        }

        // The click payload.
        CHECK(ToastLaunchToShowCard(L"abc-123") == L"card:abc-123", "launch: the card payload");
        {
            const ToastLaunch l = ParseToastLaunch(L"card:abc-123");
            CHECK(l.showCard && l.sessionId == L"abc-123", "launch: card:<id> brings the card back");
        }
        {
            const ToastLaunch l = ParseToastLaunch(L"  0c947da9-1111-2222-3333-444455556666 ");
            CHECK(!l.showCard && l.sessionId == L"0c947da9-1111-2222-3333-444455556666", "launch: a bare id (every older notification) jumps, trimmed");
        }
        {
            const ToastLaunch l = ParseToastLaunch(L"");
            CHECK(!l.showCard && l.sessionId.empty(), "launch: an empty payload names no session");
        }
        {
            const ToastLaunch l = ParseToastLaunch(L"card:");
            CHECK(l.showCard && l.sessionId.empty(), "launch: card: alone names no session");
        }

        // The stack: right-aligned, the newest on the bottom edge, older ones above with the gap.
        {
            const NotifyPixelRect work{ 0, 0, 1920, 1032 };
            const auto rects = LayoutNotificationCards(work, 364, { 100, 120, 80 }, 12, 8);
            CHECK(rects.size() == 3, "stack: one rect per card");
            CHECK(rects[2].right == 1908 && rects[2].left == 1544 && rects[2].bottom == 1020 && rects[2].top == 940, "stack: the newest on the bottom edge, 12 px in");
            CHECK(rects[1].bottom == 932 && rects[1].top == 812, "stack: the one before it 8 px above");
            CHECK(rects[0].bottom == 804 && rects[0].top == 704, "stack: the oldest at the top");
            CHECK(LayoutNotificationCards(work, 364, {}, 12, 8).empty(), "stack: no cards, no rects");
        }
        {
            // A work area that does not start at 0 (a taskbar on the left or the top) is honored.
            const NotifyPixelRect work{ 48, 40, 2560, 1440 };
            const auto rects = LayoutNotificationCards(work, 455, { 150 }, 15, 10);
            CHECK(rects.size() == 1 && rects[0].right == 2545 && rects[0].left == 2090 && rects[0].bottom == 1425 && rects[0].top == 1275, "stack: the work area's own edges");
        }
        {
            // The card's width (the owner's "add 20% width", 2026-11-28): Windows' 364 DIP banner + 20 %, and a stack at
            // that width keeps its right edge, so the card grows to the left.
            CHECK(kNotificationCardWidthDip == 437.0, "width: Windows' 364 DIP banner + 20 % = 437 DIP");
            const NotifyPixelRect work{ 0, 0, 1920, 1032 };
            const auto rects = LayoutNotificationCards(work, static_cast<int>(kNotificationCardWidthDip), { 100 }, 12, 8);
            CHECK(rects.size() == 1 && rects[0].right == 1908 && rects[0].left == 1471, "width: the wider card keeps the right edge and grows to the left");
        }

        // The clock: 25 s, standing still while hovered.
        {
            NotificationCardClock c;
            StartNotificationCardClock(c, 1000);
            CHECK(NotificationCardRemainingMs(c, 1000, kNotificationCardOnScreenMs) == 25000, "clock: the whole time at the start");
            CHECK(NotificationCardRemainingMs(c, 11000, kNotificationCardOnScreenMs) == 15000, "clock: 10 s later, 15 s left");
            PauseNotificationCardClock(c, 11000);
            CHECK(NotificationCardRemainingMs(c, 40000, kNotificationCardOnScreenMs) == 15000, "clock: a hover stops it (15 s left however long it lasts)");
            PauseNotificationCardClock(c, 30000);
            ResumeNotificationCardClock(c, 41000);
            CHECK(NotificationCardRemainingMs(c, 41000, kNotificationCardOnScreenMs) == 15000, "clock: a second pause call in one hover changes nothing; the leave resumes");
            CHECK(NotificationCardRemainingMs(c, 56000, kNotificationCardOnScreenMs) == 0, "clock: due when the rest ran out");
            CHECK(NotificationCardRemainingMs(c, 90000, kNotificationCardOnScreenMs) == 0, "clock: never negative");
            ResumeNotificationCardClock(c, 95000);
            CHECK(NotificationCardRemainingMs(c, 56000, kNotificationCardOnScreenMs) == 0, "clock: a resume while not paused changes nothing");
            StartNotificationCardClock(c, 100000);
            CHECK(NotificationCardRemainingMs(c, 100000, kNotificationCardOnScreenMs) == 25000, "clock: a re-show gives the whole time again");
        }
        {
            NotificationCardClock c;
            StartNotificationCardClock(c, 0);
            PauseNotificationCardClock(c, 0);
            CHECK(c.pausedSinceMs != 0, "clock: a pause at time 0 still pauses");
        }

        // The card's words.
        CHECK(JoinNotificationParts({ L"Opus 5.5", L"high" }) == L"Opus 5.5 \x00B7 high", "words: two parts joined with the dot");
        CHECK(JoinNotificationParts({ L"", L"high", L"" }) == L"high", "words: empty parts leave no stray dot");
        CHECK(JoinNotificationParts({}).empty(), "words: nothing joined is empty");
        CHECK(NotificationOneLine(L"  fix   the\tbug  ", 50) == L"fix the bug", "one line: blanks folded and trimmed");
        CHECK(NotificationOneLine(L"first line\nsecond line", 50) == L"first line\x2026", "one line: a further line is said with the ellipsis");
        CHECK(NotificationOneLine(L"\n\n  first\n   \n", 50) == L"first", "one line: blank lines before and after are no 'more'");
        CHECK(NotificationOneLine(L"abcdefghij", 4) == L"abcd\x2026", "one line: cut to the budget with the ellipsis");
        CHECK(NotificationOneLine(L"ab cd ef", 3) == L"ab\x2026", "one line: no blank before the ellipsis");
        {
            std::wstring s = L"ab";
            s += static_cast<wchar_t>(0xD83D);
            s += static_cast<wchar_t>(0xDE00); // an emoji, a surrogate pair
            s += L"cd";
            const std::wstring cut = NotificationOneLine(s, 3);
            CHECK(cut == L"ab\x2026", "one line: a surrogate pair is never torn");
        }
        CHECK(NotificationOneLine(L"   ", 10).empty(), "one line: a blank text is empty");
        CHECK(NotificationQueueLine(0, L"anything", 40).empty(), "queue line: nothing waits -> no line");
        CHECK(NotificationQueueLine(2, L"run the e2e smoke suite", 40) == L"2 queued \x00B7 next: run the e2e smoke suite", "queue line: count and next");
        CHECK(NotificationQueueLine(1, L"", 40) == L"1 queued", "queue line: the count alone when the next text is unknown");
    }

    void TestNotificationSettings()
    {
        std::wprintf(L"== the three settings keys (NOTIFICATIONS.md section 11) ==\n");
        // The three keys of NOTIFICATIONS.md §11: the defaults (the user's picks), the round trip, and a file without them.
        const AppSettings defaults;
        CHECK(defaults.notificationStyle == L"card" && defaults.notifySummary && defaults.notifySummaryModel == L"claude-haiku-5-5",
              "settings: the card, a summary, Haiku 5.5 by default");
        AppSettings set;
        set.notificationStyle = L"windows";
        set.notifySummary = false;
        set.notifySummaryModel = L"claude-sonnet-5-5";
        const AppSettings back = AppSettingsFromJson(ToJson(set));
        CHECK(back.notificationStyle == L"windows" && !back.notifySummary && back.notifySummaryModel == L"claude-sonnet-5-5", "settings: the three keys round-trip");
        const AppSettings absent = AppSettingsFromJson(json::Value::MkObj());
        CHECK(absent.notificationStyle == L"card" && absent.notifySummary && absent.notifySummaryModel == L"claude-haiku-5-5",
              "settings: a file without the keys reads the defaults");
        AppSettings odd;
        odd.notificationStyle = L"something-newer";
        CHECK(ParseNotificationStyle(AppSettingsFromJson(ToJson(odd)).notificationStyle) == NotificationStyle::Card,
              "settings: an unknown stored style reads as the card");
        // The original Windows notification survives a save and a load, with the summary left on (the user's note: on by default).
        AppSettings original;
        original.notificationStyle = std::wstring{ NotificationStyleToken(NotificationStyle::WindowsOriginal) };
        const AppSettings originalBack = AppSettingsFromJson(ToJson(original));
        CHECK(ParseNotificationStyle(originalBack.notificationStyle) == NotificationStyle::WindowsOriginal && originalBack.notifySummary,
              "settings: the original style round-trips, its summary still on by default");
    }

    void TestNotificationSummaryRules()
    {
        std::wprintf(L"== NotificationSummary.h: the model, the cut, the prompt, the cleaning (NOTIFICATIONS.md section 11.4) ==\n");
        CHECK(NotifySummaryModelOrDefault(L"") == L"claude-haiku-5-5", "summary model: blank = Haiku 5.5 (the user's pick)");
        CHECK(NotifySummaryModelOrDefault(L"  OFF ") == L"claude-haiku-5-5", "summary model: off is not a model");
        CHECK(NotifySummaryModelOrDefault(L" claude-sonnet-5-5 ") == L"claude-sonnet-5-5", "summary model: a model is kept, trimmed");
        CHECK(kNotifySummaryCallTimeoutMs < kNotifySummaryWaitMs, "summary: the call ends before the notification stops waiting");

        // The turn's cut: within budget untouched; past it head + marker + tail, within the budget.
        CHECK(CutNotifySummaryTurn(L"short turn", 100) == L"short turn", "summary cut: a short turn is untouched");
        {
            std::wstring turn = L"HEAD-";
            turn += std::wstring(5000, L'm');
            turn += L"-TAIL";
            const std::wstring cut = CutNotifySummaryTurn(turn, 1000);
            CHECK(cut.size() <= 1000, "summary cut: within the budget");
            CHECK(cut.rfind(L"HEAD-", 0) == 0, "summary cut: the head (the user's message) is kept");
            CHECK(cut.size() >= 5 && cut.substr(cut.size() - 5) == L"-TAIL", "summary cut: the tail (how it ended) is kept");
            CHECK(cut.find(L"left out") != std::wstring::npos, "summary cut: the marker says what went");
        }
        {
            // A cut that would fall inside a surrogate pair moves off it.
            std::wstring turn(300, L'x');
            turn[99] = static_cast<wchar_t>(0xD83D);
            turn[100] = static_cast<wchar_t>(0xDE00);
            const std::wstring cut = CutNotifySummaryTurn(turn, 250);
            bool torn = false;
            for (size_t i = 0; i < cut.size(); ++i)
            {
                const wchar_t c = cut[i];
                const bool high = c >= 0xD800 && c <= 0xDBFF;
                const bool low = c >= 0xDC00 && c <= 0xDFFF;
                if (high && (i + 1 >= cut.size() || !(cut[i + 1] >= 0xDC00 && cut[i + 1] <= 0xDFFF)))
                {
                    torn = true;
                }
                if (low && (i == 0 || !(cut[i - 1] >= 0xD800 && cut[i - 1] <= 0xDBFF)))
                {
                    torn = true;
                }
            }
            CHECK(!torn, "summary cut: no torn surrogate pair");
        }

        // The prompt's parts.
        {
            NotifySummaryFacts f;
            f.title = L"Agentmaster side panel";
            f.folder = L"K:\\source\\Agentmaster";
            f.stateLabel = L"waiting for you";
            f.span = L"3m12s";
            f.needs = L"";
            const std::wstring p = BuildNotifySummaryUserPrompt(f, L"the turn text");
            CHECK(p.find(L"Session title: Agentmaster side panel") != std::wstring::npos, "summary prompt: the title");
            CHECK(p.find(L"Folder: K:\\source\\Agentmaster") != std::wstring::npos, "summary prompt: the folder");
            CHECK(p.find(L"State now: waiting for you") != std::wstring::npos, "summary prompt: the state");
            CHECK(p.find(L"The turn ran for: 3m12s") != std::wstring::npos, "summary prompt: the span");
            CHECK(p.find(L"It waits on") == std::wstring::npos, "summary prompt: no 'waits on' line without one");
            CHECK(p.find(L"<turn>\nthe turn text\n</turn>") != std::wstring::npos, "summary prompt: the turn between tags");
            f.needs = L"API Error: Overloaded (529)";
            f.span.clear();
            const std::wstring q = BuildNotifySummaryUserPrompt(f, L"x");
            CHECK(q.find(L"It waits on / failed with: API Error: Overloaded (529)") != std::wstring::npos, "summary prompt: the failure");
            CHECK(q.find(L"The turn ran for") == std::wstring::npos, "summary prompt: no span line without a span");
        }
        CHECK(NotifySummarySystemPrompt().find(L"200 characters") != std::wstring::npos, "summary system prompt: the budget is stated");

        // The answer's cleaning.
        CHECK(CleanNotifySummary(L"  Rebased and fixed the conflicts.  ", 220) == std::optional<std::wstring>{ L"Rebased and fixed the conflicts." }, "clean: trimmed");
        CHECK(CleanNotifySummary(L"Summary: Rebased.", 220) == std::optional<std::wstring>{ L"Rebased." }, "clean: a 'Summary:' label goes");
        CHECK(CleanNotifySummary(L"\"Rebased the branch.\"", 220) == std::optional<std::wstring>{ L"Rebased the branch." }, "clean: wrapping quotes go");
        CHECK(CleanNotifySummary(L"\x201CRebased.\x201D", 220) == std::optional<std::wstring>{ L"Rebased." }, "clean: typographic quotes go");
        CHECK(CleanNotifySummary(L"**Rebased** the `main` branch.\nWaits for your review.", 220) ==
                  std::optional<std::wstring>{ L"Rebased the main branch. Waits for your review." },
              "clean: Markdown marks go, lines join");
        CHECK(CleanNotifySummary(L"# Done\n- fixed it", 220) == std::optional<std::wstring>{ L"Done fixed it" }, "clean: heading and bullet marks go");
        CHECK(!CleanNotifySummary(L"   \n  ", 220).has_value(), "clean: a blank answer is no summary");
        CHECK(!CleanNotifySummary(L"\"\"", 220).has_value(), "clean: empty quotes are no summary");
        {
            const auto long_ = CleanNotifySummary(L"one two three four five six seven eight nine ten", 20);
            CHECK(long_.has_value() && long_->size() <= 21 && long_->back() == L'\x2026', "clean: cut to the budget with the ellipsis");
            CHECK(long_.has_value() && *long_ == L"one two three four\x2026", "clean: cut at a word boundary (the last blank inside the budget)");
        }
    }

    void TestStatusIconTimeline()
    {
        std::wprintf(L"== StatusIconAnimation.h: the picture loop's timeline (NOTIFICATIONS.md section 11.3) ==\n");
        CHECK(StatusIconPhaseMs(-1, 1200) == 1199 && StatusIconPhaseMs(1200, 1200) == 0, "timeline: the phase is never negative");
        CHECK(StatusIconRingLitAt(0) && StatusIconRingLitAt(599) && !StatusIconRingLitAt(600) && !StatusIconRingLitAt(1199) && StatusIconRingLitAt(1200), "timeline: the ring blinks 600 ms on / 600 ms off, lit first");
        CHECK(std::abs(StatusIconGlowOpacityAt(0) - 0.45) < 1e-9, "timeline: the glow starts at its still opacity");
        CHECK(std::abs(StatusIconGlowOpacityAt(700) - 0.62) < 1e-9, "timeline: the glow's peak a quarter in");
        CHECK(std::abs(StatusIconGlowOpacityAt(2100) - 0.28) < 1e-9, "timeline: the glow's low three quarters in");
        CHECK(std::abs(StatusIconGlowOpacityAt(2800) - 0.45) < 1e-9, "timeline: the glow ends where it began");
        {
            const auto e0 = StatusIconEmberAt(0, 0);
            CHECK(e0.opacity == 0.0 && std::abs(e0.dyDip - 1.4) < 1e-9, "timeline: spark 0 starts hidden, low");
            const auto e0q = StatusIconEmberAt(0, 300);
            CHECK(std::abs(e0q.opacity - 1.0) < 1e-9, "timeline: a spark is fully lit a quarter in");
            const auto e1 = StatusIconEmberAt(1, 400);
            CHECK(e1.opacity == 0.0, "timeline: spark 1 runs a third of a cycle behind spark 0");
            const auto end = StatusIconEmberAt(0, 1199);
            CHECK(end.dyDip < -1.5 && end.opacity < 0.01, "timeline: a spark ends high and faded");
        }
        CHECK(std::abs(StatusIconDraftDotOpacityAt(0, 0) - 1.0) < 1e-9 && std::abs(StatusIconDraftDotOpacityAt(0, 525) - 0.3) < 1e-9, "timeline: a draft dot pulses 1.0 -> 0.3 half way");
        CHECK(std::abs(StatusIconDraftDotOpacityAt(1, 160) - 1.0) < 1e-9, "timeline: the next dot is 160 ms behind");
        // No seam: every motion at the loop's end equals the loop's start.
        bool seamless = true;
        for (int j = 0; j < 3; ++j)
        {
            seamless = seamless && std::abs(StatusIconDraftDotOpacityAt(j, kStatusIconLoopMs) - StatusIconDraftDotOpacityAt(j, 0)) < 1e-9;
            seamless = seamless && std::abs(StatusIconEmberAt(j, kStatusIconLoopMs).opacity - StatusIconEmberAt(j, 0).opacity) < 1e-9;
        }
        seamless = seamless && StatusIconRingLitAt(kStatusIconLoopMs) == StatusIconRingLitAt(0) &&
                   std::abs(StatusIconGlowOpacityAt(kStatusIconLoopMs) - StatusIconGlowOpacityAt(0)) < 1e-9;
        CHECK(seamless, "timeline: the loop has no seam");
    }

    void TestStatusIconPicture()
    {
        std::wprintf(L"== StatusIconPicture: GIFs drawn and decoded back, the cache (NOTIFICATIONS.md section 11.3) ==\n");
        StatusIconLook look;
        look.stateArgb = 0xFFDAA520; // Goldenrod: waiting for you
        look.ring = true;
        look.warm = true;
        look.draft = true;
        look.matteArgb = 0xFF1C1C1C;

        // Animated: the whole loop, each frame 5 hundredths, looping forever, 60 px square.
        {
            std::vector<uint8_t> bytes;
            const auto r = RenderStatusIconGif(look, 60, bytes);
            CHECK(r.ok && !bytes.empty(), "picture: an animated look is drawn");
            CHECK(r.frames == static_cast<size_t>(kStatusIconLoopMs / kStatusIconFrameMs), "picture: one frame per 50 ms of the loop");
            const DecodedGif d = DecodeGif(bytes);
            CHECK(d.ok, "picture: WIC decodes it back");
            CHECK(d.frames == kStatusIconLoopMs / kStatusIconFrameMs, "picture: the decoded frame count");
            CHECK(d.width == 60 && d.height == 60, "picture: the square's size");
            bool delays = !d.delays.empty();
            for (const auto dl : d.delays)
            {
                delays = delays && dl == kStatusIconFrameMs / 10;
            }
            CHECK(delays, "picture: every frame waits 5 hundredths");
            CHECK(d.loops, "picture: it loops forever (NETSCAPE2.0)");
            if (d.ok && d.width == 60)
            {
                // The dot's center: (30.5 + 9, 0.4 + 9) DIPs of a 48-DIP square, at 60 / 48 px per DIP.
                const int cx = static_cast<int>((kStatusIconLogoCellLeftDip + 9.0) * 60.0 / 48.0);
                const int cy = static_cast<int>((kStatusIconLogoCellTopDip + 9.0) * 60.0 / 48.0);
                const uint32_t center = d.firstFrame[static_cast<size_t>(cy) * 60 + cx];
                CHECK(NearRgb(center, 0xFFDAA520, 24), "picture: the dot's center is the state's color");
                CHECK((d.firstFrame[0] >> 24) == 0, "picture: the far corner is transparent");
                // The ring lit in the first frame: a pixel just outside the dot's black stroke is reddish.
                const int ry = static_cast<int>((kStatusIconLogoCellTopDip + 9.0) * 60.0 / 48.0);
                const int rx = static_cast<int>((kStatusIconLogoCellLeftDip + 9.0 + 6.2) * 60.0 / 48.0);
                const uint32_t ring = d.firstFrame[static_cast<size_t>(ry) * 60 + rx];
                CHECK(((ring >> 16) & 0xFF) > 150 && ((ring >> 8) & 0xFF) < 120, "picture: the first frame's ring is lit (red)");
            }
        }
        // Still: one frame, no motion.
        {
            StatusIconLook still = look;
            still.animate = false;
            std::vector<uint8_t> bytes;
            const auto r = RenderStatusIconGif(still, 48, bytes);
            CHECK(r.ok && r.frames == 1, "picture: a still look is one frame");
            const DecodedGif d = DecodeGif(bytes);
            CHECK(d.ok && d.frames == 1 && d.width == 48, "picture: the still decodes back");
        }
        // The cache name, the folder cache and the prune.
        {
            StatusIconLook other = look;
            other.ring = false;
            CHECK(StatusIconPictureKey(look, 60) == StatusIconPictureKey(look, 60), "picture key: stable");
            CHECK(StatusIconPictureKey(look, 60) != StatusIconPictureKey(other, 60), "picture key: another look, another name");
            CHECK(StatusIconPictureKey(look, 60) != StatusIconPictureKey(look, 90), "picture key: another size, another name");
            CHECK(StatusIconPictureKey(look, 60).rfind(L"si-", 0) == 0, "picture key: the prune's prefix");
            const std::wstring dir = NotifyScratchDir(L"icons");
            const auto first = EnsureStatusIconPicture(other, 60, dir);
            CHECK(first.ok && !first.reused && std::filesystem::exists(first.path), "picture cache: drawn and written");
            const auto second = EnsureStatusIconPicture(other, 60, dir);
            CHECK(second.ok && second.reused && second.path == first.path, "picture cache: the same look is reused");
            std::error_code ec;
            const std::filesystem::path keep = std::filesystem::path{ dir } / L"keep-me.txt";
            {
                std::ofstream o(keep);
                o << "not a picture";
            }
            std::filesystem::last_write_time(first.path, std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * 8), ec);
            PruneStatusIconPictures(dir, 7ll * 24 * 3600 * 1000);
            CHECK(!std::filesystem::exists(first.path), "picture cache: a picture older than the age goes");
            CHECK(std::filesystem::exists(keep), "picture cache: a file that is not a picture stays");
            std::filesystem::remove_all(dir, ec);
        }
    }
}

void TestNotifyCard()
{
    TestNotificationRules();
    TestNotificationSettings();
    TestNotificationSummaryRules();
    TestStatusIconTimeline();
    TestStatusIconPicture();
}
