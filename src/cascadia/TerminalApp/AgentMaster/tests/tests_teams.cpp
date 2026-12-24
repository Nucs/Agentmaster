// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — TEAMS_CHANNEL.md: the bot-less Teams connector's pure core (TeamsModels.h). This file pins:
//   1. the text helpers: UTF-8 both ways, Base64url, Graph's ISO times (values computed outside the code, by Python's
//      datetime), the plain text of a Teams body;
//   2. the emoji: the exact forms sent, the keycaps, the comparison without variation selectors, the status set;
//   3. the actions: every legend emoji on every kind of message, the confirm rule;
//   4. the legend post and the card: the subject (Telegram's topic name), the card's own legend line per state, the body's
//      escaping, the change hash;
//   5. the post JSON: silent posts, the owner's @mention of an alert, high importance for "needs you";
//   6. Telegram HTML -> Teams HTML, and the split under the size limit (never inside a tag or an entity; joined = input);
//   7. the poll's pace (5 s / 20 s / 60 s after the last trigger), when the next poll comes, the order of a poll's thread
//      reads, and when a thread is read a second time;
//   8. reactions: read from a message, compared between reads, the owner's to act on (the journal and the status emoji);
//   9. tokens: a JWT's claims (a test token built by Python, a non-ASCII name included), the scope ranks, the router;
//  10. inbound messages: parsing, "the owner wrote it", the new-post rule with other tools' markers;
//  11. the state's document: a full round trip (a hash above 2^53 included), a newer format refused, the head's pruning;
//  12. Graph addresses: the guard that keeps a bearer token on graph.microsoft.com, the paths, the form encoding, the
//      tenant and client id checks, both error forms;
//  13. the sign-in's answers: the device code (numbers sent as digits too), every token-endpoint outcome, the Azure CLI's
//      output with and without its expiry;
//  14. the refresh token's parts in Credential Manager and the first part's user word;
//  15. the retry and 429 waits, the state store's name per channel, the cog's status line in each state;
//  16. the connector's settings (AppSettings' teams* members): their defaults and their JSON round trip (Persistence.cpp);
//  17. who gets a thread, the card's facts from a session, the live mirror (held texts, the final reply by stop reason, by
//      the next prompt and at rest, alerts and their freshness, commits that never pass a held text, the verbose
//      narrative), the history's packing and its hand-over to the live mirror;
//  18. a delta page and its links, the owner's new replies (journal, other users, system messages, age), a prompt's
//      status emoji, the backlog offer, refused commands, spans in words, the post fingerprint;
//  19. the confirms of a restart and a park, their watch words, the screen's text, the not-yet answer;
//  20. Base64 (RFC 4648's test vectors) and the body of a post that shows a PNG as its own hosted content;
//  21. a new session from a new post: the folder step's payload (a round trip, the older form's separator inside the
//      prompt, words alone), its text (the first line quoted, the keycaps, a typed path when nothing is listed), a
//      thread's kept first prompt in the state file, and the card's cut of a long first prompt (in 4);
//  22. the whole conversation as pictures: the part height, the captions (the part, the turns, Last Turn, diffs), the cut
//      notice (the levels it suggests, typed) and the usage line;
//  23. a fork from Teams: what each answer launches in each situation (Telegram's tokens), the situations' words, the
//      question's payload (a round trip, what it refuses), its words in each situation; the fork question's emoji (in 3);
//  24. the Search thread: a reply classified (/clear, /reset, /help, a number, a keycap, words), the answer's lines (the
//      model's sentence, an open session's mark, the folder, the age, the prompts, the why, the cap's count), the root;
//  25. v2 (TEAMS_CHANNEL.md §15): the three signs and whose a message is, the age rule, a thread's paged read and its
//      memory, one install per channel (the identity, the lease, the channel's kind, the holds, `teamsInbound`, a lost
//      reader or editor);
//  26. the card's rules (§15.10): the facts hash (what is a fact of a card and what is only how it is drawn), the place
//      facts a restart loses, which difference is worth an edit, the slow lane of drawing-only edits, and when a
//      thread's session is closed (the start-up hold, the window hold); a closed card's date;
//  27. a post whose send got no answer, found on a page of the channel (§15.10): the owner's signed message of the same
//      kind, written after the send began, with the post's fingerprint, that is no post whose own answer came;
//  28. the tick (§15.11): when a pass of the live mirror may leave a transcript alone (the watch's stamp, a read that
//      reached the end, nothing held, 30 s at most);
//  29. the row store (§15.11): the document cut into one row per thread and a head (a moved cursor, a post into a thread,
//      a poll's link and a row that left, each as the rows it writes), the list's older name and the head's old journal,
//      a closed session's 30 days, a thread's own posts (their bound, the read that takes them out, the reader's fourth
//      test), the card's footer and its reader (what a title or a first prompt says above it, no-break spaces, a card
//      that says closed, the first prompt it keeps), whose card a root is, the candidates (the youngest card of a
//      session), the sessions by their first 8 characters, when a card becomes a thread, the adopted row and its card's
//      step, a read for the cards that starts over, and where a mirror takes a transcript up at its end;
//  30. Claude's questions answered from Teams (§15.12): which dialog ends with the answers step, the legend line above
//      each question, a question as a reply (its options numbered, a preview as a block), the step, a typed reply read
//      ("2: words", "1,3", a time that is no question's number) and applied (the first open question, a note for a
//      preview question, numbers that are options and numbers that are words), a pick applied (one pick answers, several
//      toggle in tick order), the decision line, the watches' payload, where an answer came from; the live mirror's
//      held question (taken by a dialog, posted when its time is up or when its answer follows, an old line that waits
//      for nothing) and the answer's note; the approval notice with the screen and a picture post that alerts; the raw
//      Enter's words; and when the question hook is wanted (ClaudeSpawn.h QuestionHookWanted against the connector's own
//      reading of `teamsInbound`);
//  31. a new session's THREE steps and their defaults (§15.12, the owner's D-C16): the steps' words, the periods (1d, 7d,
//      14d, 1m = 30 days, 3m; one word and nothing else), a step's default (set, cut at 90 days, stopped, pruned, its
//      JSON, the state's round trip and a state from before it), a step's data in its watch (every member; the form
//      before the steps read as a folder step; words that only look like it), the model step's choices (the settings'
//      model first, a preset marked, ten at most) and its text, the window step's choices from the windows' plan (the
//      default first with its reason, a window's line, what a default keeps), a typed window name (the own name, the
//      name in the step, a name two windows carry) and `/model <id>`, what a default does for a post (taken, gone),
//      the "Opening…" reply with the defaults in use, the legend's commands (`/defaults`, `/defaults stop …`,
//      `/status`, `/help`, another command, words) and their answers, and a search answer's watch payload;
//  32. a reply that waits in the queue (§15.9): Graph's edit mark on a message, what a look at the owner's waiting
//      reply changes (kept, new words, an edit into a command refused, a deleted reply), the queue's three changes
//      (new words and label, taken out, moved first — each only for a prompt that still waits), `/queue`'s list (its
//      count, each line's source, its cap), and the new emoji with their actions and words: the bolt and the double
//      arrow on a waiting reply, the play emoji on a hold's notice, the repeat emoji and the hand on a card;
//  33. the conversation hold, the automatic restart, the note and three commands (§15.12): the hold's notice (the
//      holder named and escaped, Agentmaster's sign), its watch's payload, and which notices are due — one per waiting
//      gate, none for a session with no thread, none twice while one is on its way or watched, a refused one after its
//      retry time, a hold that ended (its watch ends, it is forgotten), another gate of the same conversation told
//      again, no other kind of watch touched —, the start's three answers; the automatic restart's line on the card
//      (the Telegram card's own), its key (the plan's facts, the same on another day), the card's legend line with the
//      plan's two emoji, a next try and a hold as changed facts, the answers to the two emoji; the note on the card
//      (shown whole, by lines, by size, never through a surrogate pair; under the title with its line breaks; a fact
//      by its shown part) and a first prompt still found under a note that holds the prompt's lead; and the texts of
//      /note, /retitle and /btw, with a side question's confirm payload and what '/clear btw' is.
//  34. the cog's channel list, Take over's offer and the PC's notification (§15.4, §15.3, §15.10): the two requests
//      (Graph addresses; an id adds no segment and no query), their readers (an entry without an id is left out, the
//      kind is read without case), the list's order (private first, then no kind, standard, shared; by team and
//      channel name without case; the same whatever order the channels came in), a channel's line, the line under the
//      list (counts, the teams left out, the singular, a list that could not be read), when Take over is offered, and
//      the notification's title and text; and the state's new mark (told at the PC) round-trips.
// The service's half runs against a stand-in for the channel in tests_teams_service.cpp; what needs Graph and a window is
// checked by the owner's live run at home (TEAMS_CHANNEL.md §13).

#include "m5_tests.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "../ClaudeSpawn.h" // QuestionHookWanted: when the question hook is written (§15.12)
#include "../MessagingStateDb.h" // SplitStateDocument, PlanStateDbWrite: how the row store cuts the state's document (§15.11)
#include "../Persistence.h" // AppSettingsFromJson / ToJson: the connector's settings (§10)
#include "../StateCompat.h" // LookedKeys, ExtractResidue: what a save carries on of a stored document (§15.11)
#include "../TeamsModels.h"

using namespace Agentmaster;

namespace
{
    namespace T = Agentmaster::Teams;

    /// <summary>A reaction for the comparison tests, its emoji normalized as ParseReactions leaves it.</summary>
    /// <param name="emoji">The emoji (a view: the tests pass the header's constants and KeycapEmoji's results).</param>
    /// <param name="user">Who reacted.</param>
    /// <param name="atMs">When.</param>
    /// <returns>The reaction.</returns>
    /// <exception cref="std::bad_alloc">If the strings cannot be allocated.</exception>
    T::Reaction R(std::wstring_view emoji, const std::wstring& user, int64_t atMs)
    {
        T::Reaction r;
        r.emoji = T::NormalizeEmoji(emoji);
        r.userId = user;
        r.atMs = atMs;
        return r;
    }

    /// <summary>Pins the text helpers (§1).</summary>
    void TestTeamsText()
    {
        CHECK(T::Utf8Length(L"a") == 1, "teams: Utf8Length of ASCII is 1");
        CHECK(T::Utf8Length(L"\u00E9") == 2, "teams: Utf8Length of e-acute is 2");
        CHECK(T::Utf8Length(L"\u2705") == 3, "teams: Utf8Length of a BMP emoji is 3");
        CHECK(T::Utf8Length(L"\U0001F44C") == 4, "teams: Utf8Length of a surrogate pair is 4");
        CHECK(T::Utf8Length(std::wstring(1, static_cast<wchar_t>(0xD800))) == 3, "teams: a lone surrogate counts as U+FFFD (3)");
        const std::wstring mixed = L"a \u00E9 \u2705 \U0001F44C";
        CHECK(T::Utf16FromUtf8(T::Utf8FromUtf16(mixed)) == mixed, "teams: UTF-8 round trip keeps the text");
        CHECK(T::Utf8FromUtf16(mixed).size() == T::Utf8Length(mixed), "teams: Utf8Length equals the encoded size");
        CHECK(T::Utf16FromUtf8(std::string("\xC3")) == L"\xFFFD", "teams: a cut UTF-8 sequence becomes U+FFFD");
        CHECK(T::Utf16FromUtf8(std::string("a\xFF" "b")) == L"a\xFFFD" L"b", "teams: a bad byte becomes U+FFFD and decoding goes on");

        CHECK(T::Base64UrlDecode("aGVsbG8").value_or("") == "hello", "teams: base64url without padding");
        CHECK(T::Base64UrlDecode("aGVsbG8=").value_or("") == "hello", "teams: base64url with padding");
        CHECK(T::Base64UrlDecode("_-8").value_or("") == std::string("\xFF\xEF"), "teams: base64url's - and _");
        CHECK(!T::Base64UrlDecode("a*b").has_value(), "teams: base64url refuses a foreign character");

        // Expected values: Python's datetime (2026-11-18, TEAMS_CHANNEL.md's measurements' day).
        CHECK(T::ParseGraphTimeMs(L"2026-11-18T11:42:29.199Z") == 1795002149199LL, "teams: a Graph time with ms");
        CHECK(T::ParseGraphTimeMs(L"2026-11-18T11:42:29.1993Z") == 1795002149199LL, "teams: fraction digits past 3 are read past");
        CHECK(T::ParseGraphTimeMs(L"2026-11-18T13:42:29+02:00") == 1795002149000LL, "teams: an offset time");
        CHECK(T::ParseGraphTimeMs(L"1970-01-01T00:00:00Z") == 0, "teams: the epoch");
        CHECK(T::ParseGraphTimeMs(L"2000-02-29T12:00:00.5Z") == 951825600500LL, "teams: a leap day and one fraction digit");
        CHECK(T::ParseGraphTimeMs(L"garbage") == 0, "teams: not a time reads 0");
        CHECK(T::ParseGraphTimeMs(L"2026-13-01T00:00:00Z") == 0, "teams: month 13 reads 0");
        CHECK(T::ParseGraphTimeMs(L"") == 0, "teams: an empty time reads 0");

        CHECK(T::PlainTextFromTeamsHtml(L"<p>hello</p>") == L"hello", "teams: plain text of a paragraph");
        CHECK(T::PlainTextFromTeamsHtml(L"<p>line1</p><p>line2</p>") == L"line1\nline2", "teams: paragraphs become lines");
        CHECK(T::PlainTextFromTeamsHtml(L"x<br>y<br/>z") == L"x\ny\nz", "teams: <br> becomes a newline");
        CHECK(T::PlainTextFromTeamsHtml(L"a &amp; b &lt;c&gt; &#39;d&#39; &quot;e&quot; &#x1F44C;") == L"a & b <c> 'd' \"e\" \U0001F44C",
              "teams: entities and numeric references are decoded");
        CHECK(T::PlainTextFromTeamsHtml(L"&unknown; text") == L"&unknown; text", "teams: an unknown entity stays as it is");
        CHECK(T::PlainTextFromTeamsHtml(L"  <div><span style=\"x\">trim</span></div>  ") == L"trim", "teams: tags go, ends are trimmed");
        CHECK(T::PlainTextFromTeamsHtml(L"a&nbsp;b") == L"a b", "teams: &nbsp; is a space");
    }

    /// <summary>Pins the emoji (§2).</summary>
    void TestTeamsEmoji()
    {
        CHECK(T::NormalizeEmoji(T::kEmojiScreen) == L"\U0001F5BC", "teams: the picture without its selector");
        CHECK(T::SameEmoji(L"\U0001F5BC", T::kEmojiScreen), "teams: the picture with and without its selector is one emoji");
        CHECK(!T::SameEmoji(T::kEmojiYes, T::kEmojiNo), "teams: two different emoji differ");
        CHECK(T::KeycapEmoji(1) == L"1\uFE0F\u20E3", "teams: keycap 1 is fully qualified");
        CHECK(T::KeycapEmoji(10) == std::wstring{ T::kEmojiKeycapTen }, "teams: keycap 10 is the ten emoji");
        CHECK(T::KeycapEmoji(0).empty() && T::KeycapEmoji(11).empty(), "teams: no keycap outside 1-10");
        CHECK(T::KeycapNumber(L"1\u20E3").value_or(0) == 1, "teams: keycap 1 without its selector reads 1");
        for (int n = 1; n <= 10; ++n)
        {
            CHECK(T::KeycapNumber(T::KeycapEmoji(n)).value_or(0) == n, "teams: every keycap reads back its number");
        }
        CHECK(!T::KeycapNumber(L"\U0001F44C").has_value(), "teams: an emoji that is no keycap has no number");
        CHECK(!T::KeycapNumber(L"0\uFE0F\u20E3").has_value(), "teams: keycap 0 is no option");
        for (const std::wstring_view s : { T::kEmojiSeen, T::kEmojiWorking, T::kEmojiFromQueue, T::kEmojiDone, T::kEmojiWarn })
        {
            CHECK(T::IsStatusEmoji(s), "teams: every status emoji is one");
        }
        CHECK(!T::IsStatusEmoji(T::kEmojiScreen) && !T::IsStatusEmoji(T::kEmojiYes), "teams: action emoji are no status emoji");
    }

    /// <summary>Pins the actions (§3).</summary>
    void TestTeamsActions()
    {
        using T::Action;
        using T::MessageKind;
        const auto act = [](MessageKind k, std::wstring_view e) { return T::ActionForReaction(k, e).action; };
        CHECK(act(MessageKind::SessionCard, T::kEmojiScreen) == Action::Screen, "teams: picture on a card = screen");
        CHECK(act(MessageKind::SessionCard, L"\U0001F5BC") == Action::Screen, "teams: picture without selector on a card = screen");
        CHECK(act(MessageKind::SessionCard, T::kEmojiStatus) == Action::Status, "teams: chart on a card = status");
        CHECK(act(MessageKind::SessionCard, T::kEmojiEsc) == Action::Esc, "teams: stop sign on a card = esc");
        CHECK(act(MessageKind::SessionCard, T::kEmojiEnter) == Action::Enter, "teams: return arrow on a card = enter");
        CHECK(act(MessageKind::SessionCard, T::kEmojiAllScreen) == Action::AllScreen, "teams: scroll on a card = all screen");
        CHECK(act(MessageKind::SessionCard, T::kEmojiFork) == Action::Fork, "teams: shuffle on a card = fork");
        CHECK(act(MessageKind::SessionCard, T::kEmojiPark) == Action::Park, "teams: moon on a card = park");
        CHECK(act(MessageKind::SessionCard, T::kEmojiWake) == Action::Wake, "teams: sun on a card = wake");
        CHECK(act(MessageKind::SessionCard, T::kEmojiRestart) == Action::Restart, "teams: arrows on a card = restart");
        CHECK(act(MessageKind::SessionCard, T::kEmojiYes) == Action::None, "teams: a check on a card is nothing");
        CHECK(act(MessageKind::SessionCard, T::kEmojiDone) == Action::None, "teams: a status emoji on a card is nothing");
        CHECK(act(MessageKind::SessionCard, L"\U0001F44D") == Action::None, "teams: a thumbs up on a card is nothing");

        const T::ReactionAction pick = T::ActionForReaction(MessageKind::Question, T::KeycapEmoji(3));
        CHECK(pick.action == Action::Pick && pick.pick == 3, "teams: keycap 3 on a question picks 3");
        CHECK(act(MessageKind::Question, T::kEmojiYes) == Action::Yes, "teams: check on a question sends");
        CHECK(act(MessageKind::Question, T::kEmojiNo) == Action::No, "teams: cross on a question cancels");
        CHECK(act(MessageKind::Question, T::kEmojiScreen) == Action::None, "teams: picture on a question is nothing");
        CHECK(T::ActionForReaction(MessageKind::Step, T::KeycapEmoji(2)).pick == 2, "teams: keycap on a wizard step picks");
        CHECK(act(MessageKind::Step, T::kEmojiYes) == Action::None, "teams: check on a wizard step is nothing");
        const T::ReactionAction forkTwo = T::ActionForReaction(MessageKind::ForkChoice, T::KeycapEmoji(2));
        CHECK(forkTwo.action == Action::Pick && forkTwo.pick == 2, "teams: keycap 2 on a fork question = uninterrupted");
        CHECK(T::ActionForReaction(MessageKind::ForkChoice, T::KeycapEmoji(1)).pick == 1, "teams: keycap 1 on a fork question = interrupted");
        CHECK(act(MessageKind::ForkChoice, T::KeycapEmoji(3)) == Action::None, "teams: a third number on a fork question is nothing");
        CHECK(act(MessageKind::ForkChoice, T::kEmojiNo) == Action::No, "teams: cross on a fork question = no fork");
        CHECK(act(MessageKind::ForkChoice, T::kEmojiYes) == Action::None, "teams: check on a fork question is nothing");
        CHECK(act(MessageKind::Confirm, T::kEmojiYes) == Action::Yes, "teams: check on a confirm = yes");
        CHECK(act(MessageKind::Confirm, T::kEmojiNo) == Action::No, "teams: cross on a confirm = no");
        CHECK(act(MessageKind::Confirm, T::KeycapEmoji(1)) == Action::None, "teams: keycap on a confirm is nothing");
        CHECK(act(MessageKind::Backlog, T::kEmojiYes) == Action::Yes, "teams: check on a backlog answer sends it");
        CHECK(act(MessageKind::QueuedPrompt, T::kEmojiNo) == Action::No, "teams: cross on a queued prompt unqueues it");
        CHECK(act(MessageKind::QueuedPrompt, T::kEmojiYes) == Action::None, "teams: check on a queued prompt is nothing");
        CHECK(act(MessageKind::Legend, T::kEmojiNew) == Action::NewSession, "teams: plus on the legend = new session");
        CHECK(act(MessageKind::Legend, T::kEmojiScreen) == Action::None, "teams: picture on the legend is nothing");
        CHECK(act(MessageKind::Other, T::kEmojiScreen) == Action::None, "teams: nothing acts on another message");

        // The legend's card rows (the first nine) all act on a card: the post and the code cannot drift apart.
        const auto& rows = T::LegendRows();
        CHECK(rows.size() >= 9, "teams: the legend lists the card's nine actions");
        for (size_t k = 0; k < 9 && k < rows.size(); ++k)
        {
            CHECK(act(MessageKind::SessionCard, rows[k].emoji) != Action::None, "teams: each card row of the legend is an action");
        }
        CHECK(T::ActionNeedsConfirm(Action::Restart, false), "teams: a restart always asks");
        CHECK(!T::ActionNeedsConfirm(Action::Park, false), "teams: a park between turns does not ask");
        CHECK(T::ActionNeedsConfirm(Action::Park, true), "teams: a park during a turn asks");
        CHECK(!T::ActionNeedsConfirm(Action::Screen, true), "teams: a screenshot never asks");
        CHECK(std::wstring{ T::ActionWord(Action::Restart) } == L"restart", "teams: the action's word");
    }

    /// <summary>Pins the legend post and the session card (§4).</summary>
    void TestTeamsCard()
    {
        const std::wstring empty = T::BuildLegendHtml({}, L"");
        CHECK(empty.find(L"No sessions yet.") != std::wstring::npos, "teams: an empty fleet says so");
        CHECK(empty.find(L"<table>") != std::wstring::npos && empty.find(L"(updated") == std::wstring::npos,
              "teams: the legend table, and no update time when none is given");
        CHECK(empty.find(T::kSignClaude) != std::wstring::npos && empty.find(T::kSignOwner) != std::wstring::npos && empty.find(T::kSignAgentmaster) != std::wstring::npos &&
                  empty.find(L"Do not start a message of yours with one of them") != std::wstring::npos,
              "teams: the legend names the three signs and what a message of the owner's must not start with");
        T::FleetLine line;
        line.title = L"drag <crash> fix";
        line.state = SessionState::WaitingForInput;
        line.webUrl = L"https://teams.example/l/message/1?a=1&b=\"2\"";
        const std::wstring legend = T::BuildLegendHtml({ line }, L"14:09");
        CHECK(legend.find(L"drag &lt;crash&gt; fix") != std::wstring::npos, "teams: the fleet line's title is escaped");
        CHECK(legend.find(L"a=1&amp;b=&quot;2&quot;") != std::wstring::npos, "teams: the deep link is escaped for an attribute");
        CHECK(legend.find(Msg::StateLabel(SessionState::WaitingForInput)) != std::wstring::npos, "teams: the fleet line's state");
        CHECK(legend.find(L"(updated 14:09)") != std::wstring::npos, "teams: the board's update time");

        CHECK(T::CardSubject(SessionState::WaitingForInput, L"#4FC1FF", L"drag crash fix") ==
                  Msg::TopicDisplayName(SessionState::WaitingForInput, Msg::TgTitleColorSquare(L"#4FC1FF"), L"drag crash fix"),
              "teams: the subject is Telegram's topic name in its glyph form");
        CHECK(T::CardSubject(SessionState::Idle, L"", L"").find(L"session") != std::wstring::npos, "teams: a title-less card says session");

        Msg::CardButtonFacts idle;
        CHECK(T::CardLegendLine(idle) == L"\U0001F4CA status · \U0001F4DC all · \U0001F500 fork",
              "teams: a session with no tab offers status, all and fork");
        Msg::CardButtonFacts running;
        running.takesEsc = true;
        running.turnInFlight = true;
        running.deactivatable = true;
        const std::wstring runningLine = T::CardLegendLine(running);
        for (const std::wstring_view e : { T::kEmojiScreen, T::kEmojiEsc, T::kEmojiEnter, T::kEmojiPark, T::kEmojiRestart })
        {
            CHECK(runningLine.find(e) != std::wstring::npos, "teams: a running tab offers screen, Esc, Enter, park and restart");
        }
        CHECK(runningLine.find(T::kEmojiWake) == std::wstring::npos, "teams: a running tab is not woken");
        Msg::CardButtonFacts parked;
        parked.reactivatable = true;
        CHECK(T::CardLegendLine(parked).find(T::kEmojiWake) != std::wstring::npos, "teams: a parked tab offers wake");
        CHECK(T::CardLegendLine(parked).find(T::kEmojiScreen) == std::wstring::npos, "teams: a parked tab has no screen");
        Msg::CardButtonFacts errored;
        errored.error = true;
        CHECK(T::CardLegendLine(errored).find(T::kEmojiRestart) != std::wstring::npos, "teams: an errored session offers restart");

        T::CardFacts f;
        f.state = SessionState::Running;
        f.sinceWord = L"since 14:02";
        f.title = L"a<b";
        f.folder = L"/src/app";
        f.branch = L"main";
        f.model = L"opus";
        f.runnerAuto = true;
        f.queued = 2;
        f.buttons = running;
        const std::wstring card = T::BuildCardHtml(f);
        CHECK(card.find(Msg::StateLabel(SessionState::Running)) != std::wstring::npos, "teams: the card's state line");
        CHECK(card.find(L"a&lt;b") != std::wstring::npos, "teams: the card's title is escaped");
        CHECK(card.find(L"/src/app · main · opus") != std::wstring::npos, "teams: the card's facts, empty ones left out");
        CHECK(card.find(L"Runner Auto · 2 queued") != std::wstring::npos, "teams: the card's runner line");
        CHECK(card.find(T::kEmojiEsc) != std::wstring::npos, "teams: the card ends with its legend line");
        CHECK(card.find(L"closed") == std::wstring::npos, "teams: a live card does not say closed");
        f.live = false;
        f.firstPrompt = L"fix it";
        const std::wstring closed = T::BuildCardHtml(f);
        CHECK(closed.find(L" · closed") != std::wstring::npos, "teams: a closed session's card says so");
        CHECK(closed.find(L"first prompt: <i>fix it</i>") != std::wstring::npos, "teams: the kept first prompt");
        f.firstPrompt = std::wstring(T::kCardFirstPromptMaxChars + 50, L'x');
        const std::wstring longCard = T::BuildCardHtml(f);
        CHECK(longCard.find(std::wstring(T::kCardFirstPromptMaxChars, L'x') + L"\x2026 (cut here") != std::wstring::npos &&
                  longCard.find(std::wstring(T::kCardFirstPromptMaxChars + 1, L'x')) == std::wstring::npos,
              "teams: a long first prompt is cut on the card");

        CHECK(T::CardHash(L"s", L"b") == T::CardHash(L"s", L"b"), "teams: the same card hashes the same");
        CHECK(T::CardHash(L"s", L"b") != T::CardHash(L"t", L"b"), "teams: a changed subject changes the hash");
        CHECK(T::CardHash(L"s", L"b") != T::CardHash(L"s", L"c"), "teams: a changed body changes the hash");
        CHECK(T::CardHash(L"ab", L"c") != T::CardHash(L"a", L"bc"), "teams: the subject and body stay apart in the hash");
    }

    /// <summary>Pins the post JSON (§5).</summary>
    void TestTeamsPostJson()
    {
        T::Owner owner;
        owner.id = L"11111111-2222-3333-4444-555555555555";
        owner.name = L"Test Owner";
        const json::Value silent = T::BuildPostJson(L"<p>x</p>", L"", T::AlertKind::None, owner);
        CHECK(silent.Find(L"mentions") == nullptr && silent.Find(L"importance") == nullptr && silent.Find(L"subject") == nullptr,
              "teams: a silent reply has no mention, importance or subject");
        const json::Value* body = silent.Find(L"body");
        // §15.2: every body leaves signed — one without a sign gets Agentmaster's in front (the sign's own tests: TestTeamsSigns).
        CHECK(body && body->StrAt(L"contentType") == L"html" && body->StrAt(L"content") == L"⚙\uFE0F <p>x</p>", "teams: the body is the HTML, signed");

        const json::Value turnEnd = T::BuildPostJson(L"<p>done</p>", L"", T::AlertKind::TurnEnd, owner);
        const json::Value* mentions = turnEnd.Find(L"mentions");
        CHECK(mentions && mentions->type == json::Value::Type::Arr && mentions->arr.size() == 1, "teams: an alert carries one mention");
        if (mentions && mentions->arr.size() == 1)
        {
            const json::Value& m = mentions->arr[0];
            const json::Value* mentioned = m.Find(L"mentioned");
            const json::Value* user = mentioned ? mentioned->Find(L"user") : nullptr;
            CHECK(user && user->StrAt(L"id") == owner.id, "teams: the mention names the owner's id");
            CHECK(m.StrAt(L"mentionText") == owner.name, "teams: the mention's text is the owner's name");
        }
        const json::Value* turnBody = turnEnd.Find(L"body");
        CHECK(turnBody && turnBody->StrAt(L"content").find(L"<at id=\"0\">Test Owner</at>") != std::wstring::npos,
              "teams: the HTML carries the <at> tag the mention matches");
        CHECK(turnEnd.Find(L"importance") == nullptr, "teams: a turn's end is not important, only audible");

        const json::Value needs = T::BuildPostJson(L"<p>?</p>", L"", T::AlertKind::NeedsYou, owner);
        CHECK(needs.StrAt(L"importance") == L"high", "teams: Claude needs you = high importance");
        const json::Value root = T::BuildPostJson(L"<p>card</p>", L"\U0001F7E1 title", T::AlertKind::None, owner);
        CHECK(root.StrAt(L"subject") == L"\U0001F7E1 title", "teams: a root carries its subject");
        T::Owner nobody;
        const json::Value noOwner = T::BuildPostJson(L"<p>x</p>", L"", T::AlertKind::Error, nobody);
        CHECK(noOwner.Find(L"mentions") == nullptr, "teams: an alert without a known owner stays silent");
    }

    /// <summary>Pins the HTML adapter and the split (§6).</summary>
    void TestTeamsHtml()
    {
        CHECK(T::TeamsHtmlFromTelegramHtml(L"a\nb") == L"a<br>b", "teams: a newline becomes <br>");
        CHECK(T::TeamsHtmlFromTelegramHtml(L"a\r\nb") == L"a<br>b", "teams: CR goes");
        CHECK(T::TeamsHtmlFromTelegramHtml(L"<pre>x\ny</pre>\nz") == L"<pre>x\ny</pre><br>z", "teams: newlines in <pre> stay");
        CHECK(T::TeamsHtmlFromTelegramHtml(L"<pre><code class=\"language-cpp\">a\nb</code></pre>") ==
                  L"<pre><code class=\"language-cpp\">a\nb</code></pre>",
              "teams: a code block keeps its language and lines");
        CHECK(T::TeamsHtmlFromTelegramHtml(L"<tg-spoiler>s</tg-spoiler>") == L"<span>s</span>", "teams: a spoiler is a span");
        CHECK(T::TeamsHtmlFromTelegramHtml(L"<blockquote expandable>q</blockquote>") == L"<blockquote>q</blockquote>",
              "teams: an expandable quote is a quote");
        CHECK(T::TeamsHtmlFromTelegramHtml(L"<tg-emoji emoji-id=\"5\">\U0001F44D</tg-emoji>") == L"\U0001F44D",
              "teams: a custom emoji keeps only its emoji");
        CHECK(T::TeamsHtmlFromTelegramHtml(L"<b>x</b> &amp; <a href=\"u\">y</a>") == L"<b>x</b> &amp; <a href=\"u\">y</a>",
              "teams: other tags and entities pass unchanged");

        CHECK(T::SplitTeamsHtml(L"").empty(), "teams: nothing to split, no pieces");
        const std::vector<std::wstring> one = T::SplitTeamsHtml(L"<p>small</p>");
        CHECK(one.size() == 1 && one[0] == L"<p>small</p>", "teams: a small post is one piece");

        std::wstring lines;
        for (int k = 0; k < 200; ++k)
        {
            lines += L"line " + std::to_wstring(k) + L" \u2705<br>";
        }
        const std::vector<std::wstring> parts = T::SplitTeamsHtml(lines, 200);
        CHECK(parts.size() > 1, "teams: a long post splits");
        std::wstring joined;
        bool allFit = true;
        bool cutAtBreaks = true;
        for (size_t k = 0; k < parts.size(); ++k)
        {
            joined += parts[k];
            allFit = allFit && T::Utf8Length(parts[k]) <= 200;
            if (k + 1 < parts.size())
            {
                cutAtBreaks = cutAtBreaks && parts[k].size() >= 4 && parts[k].compare(parts[k].size() - 4, 4, L"<br>") == 0;
            }
        }
        CHECK(joined == lines, "teams: the pieces join back into the post exactly");
        CHECK(allFit, "teams: every piece fits the limit");
        CHECK(cutAtBreaks, "teams: pieces are cut after a <br>");

        std::wstring run;
        for (int k = 0; k < 120; ++k)
        {
            run += L"a&amp;\U0001F44C";
        }
        const std::vector<std::wstring> runParts = T::SplitTeamsHtml(run, 100);
        std::wstring runJoined;
        bool whole = true;
        for (const std::wstring& p : runParts)
        {
            runJoined += p;
            whole = whole && T::Utf8Length(p) <= 100;
            // Never a piece that ends inside an entity or between the halves of a surrogate pair.
            const size_t amp = p.rfind(L'&');
            whole = whole && (amp == std::wstring::npos || p.find(L';', amp) != std::wstring::npos);
            whole = whole && !(static_cast<uint16_t>(p.back()) >= 0xD800 && static_cast<uint16_t>(p.back()) <= 0xDBFF);
        }
        CHECK(runJoined == run && whole, "teams: a run with no breaks splits between whole characters and entities");
    }

    /// <summary>
    /// Pins the poll's pace (TEAMS_CHANNEL.md §15.7, the owner's D-C14: "5s for 10m, 20s for 60m, 60s for the rest and the
    /// session's state change also triggers a poll"), when the next poll runs, the order of a poll's thread reads, and when
    /// a thread is read a second time (§15.8).
    /// </summary>
    void TestTeamsPoll()
    {
        const int64_t now = 1'795'000'000'000LL;
        const int64_t minute = 60'000;
        // 1. The pace, from the time since the last trigger.
        T::PollFacts f;
        f.nowMs = now;
        f.lastTriggerMs = now;
        CHECK(T::NextPollDelayMs(f) == 5'000, "teams: right after a trigger: 5 s");
        f.lastTriggerMs = now - (10 * minute - 1);
        CHECK(T::NextPollDelayMs(f) == 5'000, "teams: one millisecond under 10 minutes: still 5 s");
        f.lastTriggerMs = now - 10 * minute;
        CHECK(T::NextPollDelayMs(f) == 20'000, "teams: 10 minutes after the trigger: 20 s");
        f.lastTriggerMs = now - (70 * minute - 1);
        CHECK(T::NextPollDelayMs(f) == 20'000, "teams: one millisecond under 70 minutes: still 20 s");
        f.lastTriggerMs = now - 70 * minute;
        CHECK(T::NextPollDelayMs(f) == 60'000, "teams: 70 minutes after the trigger: 60 s");
        f.lastTriggerMs = now - 24 * 60 * minute;
        CHECK(T::NextPollDelayMs(f) == 60'000, "teams: a day after it: 60 s, however many sessions wait for the owner");
        f.lastTriggerMs = now + 30'000;
        CHECK(T::NextPollDelayMs(f) == 5'000, "teams: a trigger ahead of the clock (the clock was set back) reads as just now");
        T::PollFacts zero;
        zero.nowMs = now;
        CHECK(T::NextPollDelayMs(zero) == 60'000, "teams: no trigger at all: the slow pace");
        CHECK(T::kPollHotMs == 5'000 && T::kPollWarmMs == 20'000 && T::kPollColdMs == 60'000 && T::kPollHotWindowMs == 10 * minute && T::kPollWarmWindowMs == 60 * minute,
              "teams: the owner's pace: 5 s for 10 minutes, 20 s for 60 minutes, 60 s for the rest");
        CHECK(T::kMinReadGapMs == 1'250, "teams: reads keep 1.25 s apart (80 percent of Graph's one read a second)");

        // 2. When the next poll runs: the pace's time, pulled forward — never pushed back.
        const int64_t paced = now + 60'000;
        CHECK(T::NextPollAtMs(paced, false, now, 0) == paced, "teams: with nothing else, the pace's time");
        CHECK(T::NextPollAtMs(paced, true, now, 0) == now + 5'000, "teams: a session's state change polls 5 s after the poll before");
        CHECK(T::NextPollAtMs(paced, true, now - 20'000, 0) == now - 15'000, "teams: at once when that poll is longer ago");
        CHECK(T::NextPollAtMs(now + 2'000, true, now, 0) == now + 2'000, "teams: a state change never makes the next poll later");
        CHECK(T::NextPollAtMs(paced, false, now, now + 5'000) == now + 5'000, "teams: a thread's second read that is due pulls the poll forward");
        CHECK(T::NextPollAtMs(now + 1'000, false, now, now + 5'000) == now + 1'000, "teams: and never pushes it back");

        // 3. The order of a poll's thread reads: who waited too long, an open watch, an active thread, the others; inside a
        //    class the order the changes came in.
        std::vector<T::ThreadReadFacts> reads(5);
        reads[0].arrival = 1; // quiet
        reads[1].arrival = 2; // active
        reads[1].recentlyActive = true;
        reads[2].arrival = 3; // an open watch
        reads[2].openWatch = true;
        reads[3].arrival = 4; // quiet, and it waited three polls
        reads[3].waitedPolls = T::kThreadReadMaxWaitPolls;
        reads[4].arrival = 5; // an open watch too, later
        reads[4].openWatch = true;
        reads[4].recentlyActive = true;
        const std::vector<size_t> order = T::OrderThreadReads(reads);
        CHECK(order.size() == 5 && order[0] == 3 && order[1] == 2 && order[2] == 4 && order[3] == 1 && order[4] == 0,
              "teams: a poll reads first what waited three polls, then the open watches, then the active threads, then the others");
        std::vector<T::ThreadReadFacts> same(3);
        same[0].arrival = 30;
        same[1].arrival = 10; // it waited one poll: its number is older
        same[1].waitedPolls = 1;
        same[2].arrival = 20;
        const std::vector<size_t> sameOrder = T::OrderThreadReads(same);
        CHECK(sameOrder.size() == 3 && sameOrder[0] == 1 && sameOrder[1] == 2 && sameOrder[2] == 0, "teams: inside one class the older arrival goes first, so a thread that waited comes before new changes");
        CHECK(T::OrderThreadReads({}).empty(), "teams: nothing waits, nothing is ordered");
        CHECK(T::kThreadReadsPerPoll == 8 && T::kThreadReadMaxWaitPolls == 3 && T::kThreadActiveWindowMs == 10 * minute, "teams: 8 thread reads a poll; 3 polls of waiting; active for 10 minutes");

        // 4. A thread is read a second time only when nothing explains why the delta listed it.
        CHECK(T::ShouldReadThreadAgain(false, false, false), "teams: nothing new, no write of our own, a first read: read once more");
        CHECK(!T::ShouldReadThreadAgain(true, false, false), "teams: something new was found: no second read");
        CHECK(!T::ShouldReadThreadAgain(false, true, false), "teams: a write of Agentmaster's own explains the listing: no second read");
        CHECK(!T::ShouldReadThreadAgain(false, false, true), "teams: a second read plans no third");
        CHECK(T::kThreadSecondReadMs == 5'000 && T::kThreadReadMaxFailures == 5, "teams: the second read comes 5 s later; a read that fails is made 5 times in all");
    }

    /// <summary>Pins the reactions (§8).</summary>
    void TestTeamsReactions()
    {
        const auto message = json::Parse(
            L"{\"reactions\":["
            L"{\"reactionType\":\"1\uFE0F\u20E3\",\"createdDateTime\":\"2026-11-18T11:43:08.177Z\",\"user\":{\"user\":{\"id\":\"owner\"}}},"
            L"{\"reactionType\":\"\U0001F44C\",\"createdDateTime\":\"2026-11-18T11:44:50.723Z\",\"user\":{\"user\":{\"id\":\"owner\"}}},"
            L"{\"reactionType\":\"\",\"user\":{\"user\":{\"id\":\"owner\"}}}"
            L"]}");
        CHECK(message.has_value(), "teams: the reactions sample parses");
        if (message)
        {
            const std::vector<T::Reaction> rs = T::ParseReactions(*message);
            CHECK(rs.size() == 2, "teams: two reactions read, the empty one skipped");
            if (rs.size() == 2)
            {
                CHECK(rs[0].emoji == L"1\u20E3" && rs[0].userId == L"owner", "teams: a reaction's emoji normalized and its user");
                CHECK(rs[0].atMs == T::ParseGraphTimeMs(L"2026-11-18T11:43:08.177Z"), "teams: a reaction's time");
            }
        }
        CHECK(T::ParseReactions(json::Value::MkObj()).empty(), "teams: a message without reactions has none");

        const T::Reaction a = R(T::KeycapEmoji(1), L"owner", 1000);
        const T::Reaction b = R(T::kEmojiScreen, L"owner", 2000);
        T::ReactionDiff d = T::DiffReactions({ a }, { a, b });
        CHECK(d.added.size() == 1 && d.added[0].emoji == b.emoji && d.removed.empty(), "teams: an added reaction");
        d = T::DiffReactions({ a }, {});
        CHECK(d.added.empty() && d.removed.size() == 1, "teams: a removed reaction");
        d = T::DiffReactions({ a }, { R(T::KeycapEmoji(1), L"owner", 5000) });
        CHECK(d.added.size() == 1 && d.removed.size() == 1, "teams: the same emoji put back later counts as added again");

        T::ReactionDiff mixed;
        mixed.added = { R(T::kEmojiScreen, L"owner", 3000), R(T::kEmojiDone, L"owner", 1500), R(T::kEmojiFork, L"other", 1600),
                        R(T::KeycapEmoji(2), L"owner", 2500) };
        std::vector<T::OwnReaction> ours;
        const std::vector<T::Reaction> act = T::OwnerReactionsToAct(L"m1", mixed, L"owner", ours);
        CHECK(act.size() == 2, "teams: the owner's two action emoji, not the status emoji or another user's");
        CHECK(act.size() == 2 && act[0].atMs == 2500 && act[1].atMs == 3000, "teams: oldest first");
        ours.push_back({ L"m1", T::NormalizeEmoji(T::kEmojiScreen), 3000 + 60'000 });
        CHECK(T::OwnerReactionsToAct(L"m1", mixed, L"owner", ours).size() == 1, "teams: a reaction Agentmaster set itself is not acted on");
        CHECK(T::OwnerReactionsToAct(L"m2", mixed, L"owner", ours).size() == 2, "teams: the journal is per message");
        ours.back().atMs = 3000 + 10 * 60'000;
        CHECK(T::OwnerReactionsToAct(L"m1", mixed, L"owner", ours).size() == 2, "teams: a journal entry far in time does not match");
    }

    /// <summary>Pins the tokens and the router (§9).</summary>
    void TestTeamsTokens()
    {
        // Built by Python: header {"alg":"none","typ":"JWT"}, a payload with four scopes and a non-ASCII name, signature "sig".
        const wchar_t* token =
            L"eyJhbGciOiJub25lIiwidHlwIjoiSldUIn0."
            L"eyJhdWQiOiJodHRwczovL2dyYXBoLm1pY3Jvc29mdC5jb20iLCJzY3AiOiJDaGFubmVsTWVzc2FnZS5SZWFkLkFsbCBDaGFubmVsTWVzc2FnZS5TZW5kIEZpbGVzLlJl"
            L"YWRXcml0ZSBVc2VyLlJlYWQiLCJvaWQiOiIxMTExMTExMS0yMjIyLTMzMzMtNDQ0NC01NTU1NTU1NTU1NTUiLCJuYW1lIjoiw4lsb2RpZSBUZXN0IiwiYXBwX2Rpc3Bs"
            L"YXluYW1lIjoiVGVzdCBBcHAiLCJ0aWQiOiJ0ZW5hbnQtMSIsImV4cCI6MTc5NTAwMDAwMH0.c2ln";
        const auto claims = T::ReadJwtClaims(token);
        CHECK(claims.has_value(), "teams: the test token's claims are read");
        if (claims)
        {
            CHECK(claims->scopes.size() == 4 && claims->scopes[0] == L"ChannelMessage.Read.All" && claims->scopes[3] == L"User.Read",
                  "teams: the scopes, in order");
            CHECK(claims->oid == L"11111111-2222-3333-4444-555555555555", "teams: the owner's object id");
            CHECK(claims->name == L"\u00C9lodie Test", "teams: a non-ASCII name decoded from UTF-8");
            CHECK(claims->appName == L"Test App" && claims->tenantId == L"tenant-1", "teams: the app and the tenant");
            CHECK(claims->expiresMs == 1'795'000'000'000LL, "teams: the expiry in ms");
        }
        CHECK(!T::ReadJwtClaims(L"nodots").has_value(), "teams: a token without dots is no JWT");
        CHECK(!T::ReadJwtClaims(L"a.!!!.c").has_value(), "teams: a payload that is no base64url is refused");
        CHECK(!T::ReadJwtClaims(L"a.aGVsbG8.c").has_value(), "teams: a payload that is no JSON object is refused");

        CHECK(T::ScopeRank({ L"ChannelMessage.Send" }, T::GraphOp::Post) == 0, "teams: the best scope for a post");
        CHECK(T::ScopeRank({ L"Group.ReadWrite.All" }, T::GraphOp::Post) == 1, "teams: the second scope for a post");
        CHECK(T::ScopeRank({ L"group.readwrite.all" }, T::GraphOp::Edit) == 1, "teams: scope names are case-insensitive");
        CHECK(T::ScopeRank({ L"Group.ReadWrite.All" }, T::GraphOp::Read) == -1, "teams: Group.ReadWrite.All cannot read (measured)");
        CHECK(T::ScopeRank({ L"Group.ReadWrite.All" }, T::GraphOp::React) == -1, "teams: Group.ReadWrite.All cannot react (measured)");
        CHECK(T::ScopeRank({}, T::GraphOp::Delete) == -1, "teams: no scope, no call");

        std::vector<T::TokenSourceView> sources(2);
        sources[0].name = L"azure-cli";
        sources[0].scopes = { L"Directory.AccessAsUser.All", L"Group.ReadWrite.All", L"User.Read.All" };
        sources[0].available = true;
        sources[1].name = L"app";
        sources[1].scopes = { L"ChannelMessage.Read.All", L"ChannelMessage.Send", L"Files.ReadWrite" };
        sources[1].available = true;
        const std::vector<T::RefusedPair> none;
        CHECK(T::PickTokenFor(T::GraphOp::Post, sources, none).value_or(9) == 1, "teams: posts go to the app");
        CHECK(T::PickTokenFor(T::GraphOp::Edit, sources, none).value_or(9) == 0, "teams: edits go to the Azure CLI");
        CHECK(T::PickTokenFor(T::GraphOp::Read, sources, none).value_or(9) == 1, "teams: reads go to the app");
        CHECK(T::PickTokenFor(T::GraphOp::React, sources, none).value_or(9) == 1, "teams: reactions go to the app");
        CHECK(T::PickTokenFor(T::GraphOp::Upload, sources, none).value_or(9) == 1, "teams: uploads go to the app");
        CHECK(!T::PickTokenFor(T::GraphOp::Delete, sources, none).has_value(), "teams: no token may delete");
        CHECK(T::PickTokenFor(T::GraphOp::Post, sources, { { 1, T::GraphOp::Post } }).value_or(9) == 0,
              "teams: a post refused by the app falls back to the Azure CLI");
        sources[1].available = false;
        CHECK(!T::PickTokenFor(T::GraphOp::Read, sources, none).has_value(), "teams: no app token, no reads");
        CHECK(T::PickTokenFor(T::GraphOp::Post, sources, none).value_or(9) == 0, "teams: no app token, posts by the Azure CLI");
        CHECK(std::wstring{ T::GraphOpWord(T::GraphOp::Edit) } == L"edit", "teams: the call's word");

        // TEAMS_CHANNEL.md §15.4: the channel's own facts (its kind) are read with other scopes than its messages are.
        sources[1].available = true;
        CHECK(T::ScopeRank({ L"ChannelMessage.Read.All" }, T::GraphOp::ReadMeta) == -1, "teams: the scope that reads messages does not read the channel's kind");
        CHECK(T::ScopeRank({ L"Group.ReadWrite.All" }, T::GraphOp::ReadMeta) == 4 && T::ScopeRank({ L"Channel.ReadBasic.All" }, T::GraphOp::ReadMeta) == 0,
              "teams: the kind's scopes, the least one first, the Azure CLI's measured one last");
        CHECK(T::PickTokenFor(T::GraphOp::ReadMeta, sources, none).value_or(9) == 0, "teams: the kind is read by the Azure CLI when the app holds no scope for it");
        CHECK(!T::PickTokenFor(T::GraphOp::ReadMeta, sources, { { 0, T::GraphOp::ReadMeta } }).has_value(), "teams: and by nobody once that source was refused");
        sources[1].scopes.push_back(L"Channel.ReadBasic.All");
        CHECK(T::PickTokenFor(T::GraphOp::ReadMeta, sources, none).value_or(9) == 1, "teams: a source with the better scope reads it");
        CHECK(std::wstring{ T::GraphOpWord(T::GraphOp::ReadMeta) } == L"read the channel's kind", "teams: the kind call's word");
    }

    /// <summary>Pins the inbound messages (§10).</summary>
    void TestTeamsInbound()
    {
        const auto m = json::Parse(
            L"{\"id\":\"1795001790638\",\"replyToId\":null,\"messageType\":\"message\",\"subject\":null,"
            L"\"createdDateTime\":\"2026-11-18T11:43:08.177Z\",\"lastModifiedDateTime\":\"2026-11-18T11:44:00Z\",\"deletedDateTime\":null,"
            L"\"from\":{\"user\":{\"id\":\"owner\",\"displayName\":\"Owner\"}},"
            L"\"body\":{\"contentType\":\"html\",\"content\":\"<p>fix &amp; test</p>\"},"
            L"\"webUrl\":\"https://teams.example/l/1\",\"reactions\":[]}");
        CHECK(m.has_value(), "teams: the message sample parses");
        if (!m)
        {
            return;
        }
        const T::InboundMessage x = T::ParseInboundMessage(*m);
        CHECK(x.id == L"1795001790638" && x.replyToId.empty() && x.messageType == L"message", "teams: the message's id, root and type");
        CHECK(x.fromUserId == L"owner" && x.text == L"fix & test", "teams: the writer and the plain text");
        CHECK(x.createdMs == T::ParseGraphTimeMs(L"2026-11-18T11:43:08.177Z") && !x.deleted, "teams: the time; not deleted");
        CHECK(x.webUrl == L"https://teams.example/l/1", "teams: the deep link");

        std::map<std::wstring, int64_t> ours;
        CHECK(T::IsOwnerMessage(x, L"owner", ours), "teams: the owner's own message");
        CHECK(!T::IsOwnerMessage(x, L"someone", ours), "teams: another user's message is not the owner's");
        CHECK(!T::IsOwnerMessage(x, L"", ours), "teams: no known owner, no owner's message");
        ours[x.id] = 1;
        CHECK(!T::IsOwnerMessage(x, L"owner", ours), "teams: a post Agentmaster made is not the owner's");
        ours.clear();
        T::InboundMessage del = x;
        del.deleted = true;
        CHECK(!T::IsOwnerMessage(del, L"owner", ours), "teams: a deleted message is nobody's");
        T::InboundMessage sys = x;
        sys.messageType = L"systemEventMessage";
        CHECK(!T::IsOwnerMessage(sys, L"owner", ours), "teams: a system message is nobody's");

        const std::wstring markers = L"\U0001F916";
        CHECK(T::ClassifyNewRoot(x, L"owner", ours, markers) == T::NewRootVerdict::NewSession, "teams: the owner's new post opens a session");
        T::InboundMessage tool = x;
        tool.text = L"\U0001F916\uFE0F Claude \u00B7 [label] question";
        CHECK(T::ClassifyNewRoot(tool, L"owner", ours, markers) == T::NewRootVerdict::Ignore, "teams: another tool's post (its marker) is ignored");
        T::InboundMessage reply = x;
        reply.replyToId = L"1";
        CHECK(T::ClassifyNewRoot(reply, L"owner", ours, markers) == T::NewRootVerdict::Ignore, "teams: a reply is no new post");
        T::InboundMessage blank = x;
        blank.text.clear();
        CHECK(T::ClassifyNewRoot(blank, L"owner", ours, markers) == T::NewRootVerdict::Ignore, "teams: an empty post is ignored");

        CHECK(T::StartsWithAnyMarker(L"  \U0001F916\uFE0F hi", L"\U0001F916 x"), "teams: a marker after leading spaces, selector aside");
        CHECK(T::StartsWithAnyMarker(L"bcd", L"a b"), "teams: the second marker of the list");
        CHECK(!T::StartsWithAnyMarker(L"hello", L""), "teams: no markers, no match");
        CHECK(!T::StartsWithAnyMarker(L"hello", L"x  y"), "teams: double spaces in the list are no empty marker");
    }

    /// <summary>Pins the state file (§11).</summary>
    void TestTeamsState()
    {
        T::ChannelState s;
        s.teamId = L"team";
        s.channelId = L"19:abc@thread.tacv2";
        s.legendId = L"100";
        s.searchId = L"101";
        s.deltaLink = L"https://graph.microsoft.com/v1.0/x/messages/delta?$deltatoken=abc";
        T::Thread t;
        t.sessionId = L"sid-1";
        t.rootId = L"200";
        t.webUrl = L"https://teams.example/l/200";
        t.cardHash = 0xFEDCBA9876543210ull; // above 2^53: a JSON number would lose it
        // §15.10: what the card Graph last took shows, and when a closed session's thread was finished.
        t.cardFactsHash = 0x0123456789ABCDEFull;
        t.stateLine = L"the state line";
        t.cardModel = L"opus-5-5";
        t.cardEffort = L"max";
        t.cardContextK = 182;
        t.closedShownMs = 1'795'000'003'000LL;
        // §15.11: when the session was found closed, what is known of a card that was adopted, and the thread's own posts.
        t.closedAtMs = 1'795'000'002'500LL;
        t.adopted = true;
        t.adoptedClosed = true;
        t.mirrorFromEnd = true;
        t.ownPosts[L"212"] = 1'795'000'002'100LL;
        t.createdMs = 1'795'000'000'000LL;
        t.lastCardEditMs = 1'795'000'001'000LL;
        t.transcriptPath = L"C:\\Users\\x\\.claude\\projects\\p\\sid-1.jsonl";
        t.transcriptOffset = 123456;
        t.historyDone = true;
        // §15.8: the thread's memory (two replies a read classified) and its floor.
        t.seen = { T::SeenReply{ L"210", 1'795'000'001'500LL, T::InboundKind::Tool }, T::SeenReply{ L"211", 1'795'000'002'000LL, T::InboundKind::Owner } };
        t.floorMs = 1'795'000'001'000LL;
        t.rootReactions = { R(T::kEmojiScreen, L"owner", 7) };
        s.threads[t.sessionId] = t;
        T::Thread broken;
        broken.sessionId = L"sid-2";
        s.threads[broken.sessionId] = broken; // no root: dropped when read back
        T::Watched w;
        w.messageId = L"300";
        w.rootId = L"200";
        w.kind = T::MessageKind::Question;
        w.sessionId = L"sid-1";
        w.payload = L"q-1";
        w.expiresMs = 1'795'000'100'000LL;
        w.reactions = { R(T::KeycapEmoji(2), L"owner", 9) };
        s.watched.push_back(w);
        s.adopting = true; // §15.11: the channel is being read for this install's cards
        s.ownReactions.push_back({ L"200", T::NormalizeEmoji(T::kEmojiDone), 1'795'000'000'500LL });
        s.legendReactions = { R(T::kEmojiNew, L"owner", 11) };
        s.doneRoots[L"400"] = 1'795'000'000'700LL; // §15.9: a new post that had its step or its offer
        // §15.3 / §15.10: the legend's own time, and what the owner was told about a lost reader or editor.
        s.legendCreatedMs = 1'795'000'000'100LL;
        s.couldRead = true;
        s.toldEditLost = true;
        s.toldReadLostAtPc = true; // §15.10 (M16): the PC's own notification of a lost reader was shown

        const auto back = json::Parse(json::Dump(T::ChannelStateToJson(s)));
        CHECK(back.has_value(), "teams: the state's JSON parses");
        const auto r = back ? T::ChannelStateFromJson(*back) : std::nullopt;
        CHECK(r.has_value(), "teams: the state reads back");
        if (r)
        {
            CHECK(r->teamId == s.teamId && r->channelId == s.channelId && r->legendId == s.legendId && r->searchId == s.searchId &&
                      r->deltaLink == s.deltaLink,
                  "teams: the channel's ids and the delta link round-trip");
            CHECK(r->threads.size() == 1 && r->threads.count(L"sid-1") == 1, "teams: a thread without a root is dropped");
            if (r->threads.count(L"sid-1") == 1)
            {
                const T::Thread& u = r->threads.at(L"sid-1");
                CHECK(u.rootId == t.rootId && u.webUrl == t.webUrl && u.cardHash == t.cardHash, "teams: the root and the 64-bit hash");
                CHECK(u.cardFactsHash == t.cardFactsHash && u.stateLine == t.stateLine && u.cardModel == t.cardModel && u.cardEffort == t.cardEffort &&
                          u.cardContextK == t.cardContextK && u.closedShownMs == t.closedShownMs,
                      "teams: what the card shows (its facts, its state line, its place facts) and the closed mark round-trip");
                CHECK(u.createdMs == t.createdMs && u.lastCardEditMs == t.lastCardEditMs && u.floorMs == t.floorMs, "teams: the thread's times and its floor");
                CHECK(u.seen.size() == 2 && u.seen[0].id == L"210" && u.seen[0].ms == 1'795'000'001'500LL && u.seen[0].kind == T::InboundKind::Tool &&
                          u.seen[1].id == L"211" && u.seen[1].kind == T::InboundKind::Owner,
                      "teams: the thread's memory round-trips (id, time, whose)");
                CHECK(u.transcriptPath == t.transcriptPath && u.transcriptOffset == t.transcriptOffset && u.historyDone,
                      "teams: the mirror's cursor");
                CHECK(u.rootReactions.size() == 1 && u.rootReactions[0].emoji == t.rootReactions[0].emoji && u.rootReactions[0].atMs == 7,
                      "teams: the root's reactions");
                CHECK(u.closedAtMs == t.closedAtMs && u.adopted && u.adoptedClosed && u.mirrorFromEnd,
                      "teams: when the session was found closed, and what is known of an adopted card, round-trip");
                CHECK(u.ownPosts.size() == 1 && u.ownPosts.count(L"212") == 1 && u.ownPosts.at(L"212") == 1'795'000'002'100LL,
                      "teams: the thread's own posts are in the thread's row");
            }
            CHECK(r->watched.size() == 1 && r->watched[0].kind == T::MessageKind::Question && r->watched[0].payload == L"q-1" &&
                      r->watched[0].expiresMs == w.expiresMs && r->watched[0].reactions.size() == 1,
                  "teams: a watched question round-trips");
            CHECK(r->adopting, "teams: the read for this install's cards round-trips");
            CHECK(r->ownReactions.size() == 1 && r->ownReactions[0].messageId == L"200", "teams: the reactions journal");
            CHECK(r->legendReactions.size() == 1, "teams: the legend's reactions");
            CHECK(r->doneRoots.size() == 1 && r->doneRoots.count(L"400") == 1 && r->doneRoots.at(L"400") == 1'795'000'000'700LL, "teams: the handled new posts round-trip");
            CHECK(r->legendCreatedMs == 1'795'000'000'100LL, "teams: the legend's own time round-trips");
            CHECK(r->couldRead && !r->couldEdit && !r->toldReadLost && r->toldEditLost, "teams: what worked here, and what the owner was told is lost, round-trip");
            CHECK(r->toldReadLostAtPc, "teams: that the lost reader was told at the PC round-trips");
        }
        if (const auto empty = T::ChannelStateFromJson(json::Value::MkObj()))
        {
            CHECK(empty->legendCreatedMs == 0 && !empty->couldRead && !empty->couldEdit && !empty->toldReadLost && !empty->toldEditLost,
                  "teams: a state written before these members reads them as not known and not told");
            CHECK(!empty->toldReadLostAtPc, "teams: a state written before the PC's notification reads it as not told");
            CHECK(!empty->adopting, "teams: a state with no word about it reads no card read under way");
        }
        // §15.11: the document's thread list is "topics" — the name the row store cuts a document by — and the head holds no
        // list of post ids any more.
        {
            const json::Value doc = T::ChannelStateToJson(s);
            const json::Value* topics = doc.Find(L"topics");
            CHECK(topics && topics->type == json::Value::Type::Arr && topics->arr.size() == 2 && doc.Find(L"threads") == nullptr,
                  "teams: the document's thread list is named topics");
            CHECK(doc.Find(L"ownPosts") == nullptr, "teams: the head holds no journal of post ids");
            CHECK(topics && !topics->arr.empty() && topics->arr[0].StrAt(L"sessionId") == L"sid-1" && topics->arr[0].Find(L"ownPosts") != nullptr,
                  "teams: every thread element carries its session id, and its own posts");
        }

        // A row written before the thread's memory existed (v1): its one time mark becomes the floor, one millisecond later,
        // so nothing at or under the mark is read again; it has no memory yet.
        {
            const auto old = json::Parse(L"{\"version\":1,\"teamId\":\"team\",\"channelId\":\"c\",\"threads\":[{\"sessionId\":\"sid-9\",\"rootId\":\"900\","
                                         L"\"lastReplyMs\":1795000002000}]}");
            const auto oldState = old ? T::ChannelStateFromJson(*old) : std::nullopt;
            CHECK(oldState && oldState->threads.count(L"sid-9") == 1, "teams: a v1 thread row reads");
            if (oldState && oldState->threads.count(L"sid-9") == 1)
            {
                const T::Thread& legacy = oldState->threads.at(L"sid-9");
                CHECK(legacy.floorMs == 1'795'000'002'001LL && legacy.seen.empty(), "teams: a v1 time mark becomes the floor one millisecond above it");
                CHECK(legacy.cardFactsHash == 0 && legacy.stateLine.empty() && legacy.cardModel.empty() && legacy.cardEffort.empty() && legacy.cardContextK == 0 &&
                          legacy.closedShownMs == 0,
                      "teams: a row written before the card's memory reads it as not known, and its thread as not finished");
            }
            // A row with neither has no floor: its first read takes every reply under the root.
            const auto bare = json::Parse(L"{\"version\":1,\"threads\":[{\"sessionId\":\"sid-8\",\"rootId\":\"800\"}]}");
            const auto bareState = bare ? T::ChannelStateFromJson(*bare) : std::nullopt;
            CHECK(bareState && bareState->threads.count(L"sid-8") == 1 && bareState->threads.at(L"sid-8").floorMs == 0, "teams: a row without a mark has no floor");
        }

        for (const T::InboundKind k : { T::InboundKind::Other, T::InboundKind::System, T::InboundKind::Tool, T::InboundKind::Own, T::InboundKind::Owner })
        {
            CHECK(T::InboundKindFromWord(T::InboundKindWord(k)) == k, "teams: every inbound kind round-trips by word");
        }
        CHECK(T::InboundKindFromWord(L"nonsense") == T::InboundKind::Other, "teams: an unknown inbound kind reads Other");

        json::Value newer = T::ChannelStateToJson(s);
        for (auto& [k, v] : newer.members)
        {
            if (k == L"version")
            {
                v = json::Value::MkNum(T::kChannelStateVersion + 1);
            }
        }
        CHECK(!T::ChannelStateFromJson(newer).has_value(), "teams: a newer format is refused (never written over)");
        CHECK(!T::ChannelStateFromJson(json::Value::MkArr()).has_value(), "teams: a document that is no object is refused");
        CHECK(T::ChannelStateFromJson(json::Value::MkObj()).has_value(), "teams: an empty object is an empty state");

        for (const T::MessageKind k : { T::MessageKind::SessionCard, T::MessageKind::Question, T::MessageKind::Confirm,
                                        T::MessageKind::QueuedPrompt, T::MessageKind::Legend, T::MessageKind::Backlog,
                                        T::MessageKind::Step, T::MessageKind::ForkChoice, T::MessageKind::Other })
        {
            CHECK(T::MessageKindFromWord(T::MessageKindWord(k)) == k, "teams: every message kind round-trips by word");
        }
        CHECK(T::MessageKindFromWord(L"nonsense") == T::MessageKind::Other, "teams: an unknown kind reads Other");

        // Past the keep time of the reactions journal's entry above (1'795'000'000'500): one day (§15.11: the journal is in the
        // store's head row, which a poll writes again, so it is kept short).
        CHECK(T::kJournalKeepMs == 24LL * 3'600'000, "teams: Agentmaster's own reactions are remembered for a day");
        const int64_t now = 1'795'000'001'000LL + T::kJournalKeepMs + 1;
        T::ChannelState p = s;
        p.ownReactions.push_back({ L"new", T::NormalizeEmoji(T::kEmojiSeen), now });
        T::Watched open;
        open.messageId = L"keep";
        p.watched.push_back(open); // never expires on its own
        p.doneRoots[L"old"] = now - T::kDoneRootKeepMs - 1; // older than the keep time: it leaves
        p.doneRoots[L"fresh"] = now - T::kDoneRootKeepMs; // exactly at the keep time: it stays (only an older one leaves)
        p.doneRoots.erase(L"400");
        CHECK(T::PruneChannelState(p, now), "teams: pruning drops something");
        CHECK(p.doneRoots.size() == 1 && p.doneRoots.count(L"fresh") == 1, "teams: a handled post leaves the state after two days, a younger one stays");
        CHECK(p.ownReactions.size() == 1 && p.ownReactions[0].messageId == L"new", "teams: old reactions leave the journal");
        CHECK(p.watched.size() == 1 && p.watched[0].messageId == L"keep", "teams: an expired watch leaves, an open one stays");
        CHECK(p.threads.size() == s.threads.size(), "teams: the head's prune drops no thread (a closed session's row leaves by its own rule)");
        CHECK(!T::PruneChannelState(p, now), "teams: a second prune changes nothing");
    }

    /// <summary>Pins the Graph addresses, the paths and the sign-in forms (§12): a bearer token can only ever go to Graph.</summary>
    void TestTeamsGraphAddress()
    {
        const auto path = [](std::wstring_view a) { return T::GraphRequestPath(a).value_or(L"<refused>"); };
        CHECK(path(L"/v1.0/me") == L"/v1.0/me", "teams: a v1.0 path is taken as it is");
        CHECK(path(L"/beta/teams/t/channels") == L"/beta/teams/t/channels", "teams: a beta path is taken as it is");
        CHECK(path(L"https://graph.microsoft.com/v1.0/teams/t/channels/c/messages/delta?$deltatoken=ab-_%3D") ==
                  L"/v1.0/teams/t/channels/c/messages/delta?$deltatoken=ab-_%3D",
              "teams: a delta link becomes its path and query");
        CHECK(path(L"HTTPS://Graph.Microsoft.COM/v1.0/x") == L"/v1.0/x", "teams: the scheme and the host are compared without case");
        CHECK(path(L"https://example.com/v1.0/x") == L"<refused>", "teams: another host is refused");
        CHECK(path(L"https://graph.microsoft.com.example.com/v1.0/x") == L"<refused>", "teams: a host that only starts like Graph is refused");
        CHECK(path(L"https://graph.microsoft.com@example.com/v1.0/x") == L"<refused>", "teams: a URL whose host is after user info is refused");
        CHECK(path(L"https://x@graph.microsoft.com/v1.0/x") == L"<refused>", "teams: user info before Graph is refused");
        CHECK(path(L"https://graph.microsoft.com:443/v1.0/x") == L"<refused>", "teams: a port is refused");
        CHECK(path(L"http://graph.microsoft.com/v1.0/x") == L"<refused>", "teams: plain http is refused");
        CHECK(path(L"//example.com/v1.0/x") == L"<refused>", "teams: a scheme-relative link is refused");
        CHECK(path(L"https://graph.microsoft.com") == L"<refused>", "teams: a host without a path is refused");
        CHECK(path(L"/v2.0/x") == L"<refused>", "teams: a path outside v1.0 and beta is refused");
        CHECK(path(L"/v1.0/a b") == L"<refused>", "teams: a space is refused");
        CHECK(path(L"/v1.0/a\\b") == L"<refused>", "teams: a backslash is refused");
        CHECK(path(L"/v1.0/a#b") == L"<refused>", "teams: a fragment is refused");
        CHECK(path(L"/v1.0/../x") == L"<refused>", "teams: a dot-dot segment is refused");
        CHECK(path(L"/v1.0/a/..") == L"<refused>", "teams: a trailing dot-dot segment is refused");
        CHECK(path(L"") == L"<refused>", "teams: an empty address is refused");

        CHECK(T::FormUrlEncode(T::kAppScope) == "https%3A%2F%2Fgraph.microsoft.com%2F.default%20offline_access",
              "teams: the scope is form-encoded byte by byte");
        CHECK(T::FormUrlEncode(L"a-b.c_d~e") == "a-b.c_d~e", "teams: unreserved characters stay");
        CHECK(T::FormUrlEncode(L"é") == "%C3%A9", "teams: a non-ASCII character is its UTF-8 bytes escaped");
        CHECK(T::PathSegment(L"19:abc_DEF-1.2~@thread.tacv2") == L"19:abc_DEF-1.2~@thread.tacv2", "teams: a channel id stays as it is");
        CHECK(T::PathSegment(L"a b/c?d") == L"a%20b%2Fc%3Fd", "teams: a space, a slash and a '?' are escaped in a segment");
        CHECK(T::ChannelMessagesPath(L"team-1", L"19:c@thread.tacv2") == L"/v1.0/teams/team-1/channels/19:c@thread.tacv2/messages",
              "teams: the channel's messages path");
        CHECK(T::MessagePath(L"t", L"c", L"123") == L"/v1.0/teams/t/channels/c/messages/123", "teams: a root's path");
        CHECK(T::MessagePath(L"t", L"c", L"123", L"456") == L"/v1.0/teams/t/channels/c/messages/123/replies/456", "teams: a reply's path");
        CHECK(T::RepliesPath(L"t", L"c", L"123") == L"/v1.0/teams/t/channels/c/messages/123/replies", "teams: a root's replies");
        CHECK(T::GraphRequestPath(T::MessagePath(L"t", L"19:c@thread.tacv2", L"1", L"2")).has_value(), "teams: a built path passes the guard");

        CHECK(T::IsTenantWord(L"organizations") && T::IsTenantWord(L"common"), "teams: the shared tenants are words");
        CHECK(T::IsTenantWord(L"11111111-2222-3333-4444-555555555555"), "teams: a tenant id is a word");
        CHECK(T::IsTenantWord(L"example.onmicrosoft.com"), "teams: a domain is a word");
        CHECK(!T::IsTenantWord(L"") && !T::IsTenantWord(L"a/b") && !T::IsTenantWord(L"a?b") && !T::IsTenantWord(L"a b"),
              "teams: a tenant that would reshape the path is refused");
        CHECK(!T::IsTenantWord(L"..") && !T::IsTenantWord(L"-x"), "teams: a tenant starting with a dot or a dash is refused");
        CHECK(!T::IsTenantWord(std::wstring(101, L'a')), "teams: a tenant over 100 characters is refused");
        CHECK(T::IsClientIdWord(L"11111111-2222-3333-4444-555555555555"), "teams: a client id is a GUID");
        CHECK(!T::IsClientIdWord(L"") && !T::IsClientIdWord(L"abc&x=1") && !T::IsClientIdWord(L"short"), "teams: anything else is no client id");

        const auto graphError = json::Parse(LR"({"error":{"code":"Forbidden","message":"Missing scope permissions on the request."}})");
        CHECK(graphError.has_value(), "teams: the Graph error parses");
        if (graphError)
        {
            const T::GraphError e = T::ReadGraphError(*graphError);
            CHECK(e.code == L"Forbidden" && e.message == L"Missing scope permissions on the request.", "teams: Graph's error form");
        }
        const auto oauthError = json::Parse(LR"({"error":"invalid_grant","error_description":"AADSTS70000: The grant is not valid.\r\nTrace ID: x\r\nTimestamp: y"})");
        CHECK(oauthError.has_value(), "teams: the sign-in error parses");
        if (oauthError)
        {
            const T::GraphError e = T::ReadGraphError(*oauthError);
            CHECK(e.code == L"invalid_grant" && e.message == L"AADSTS70000: The grant is not valid.", "teams: the sign-in's form, its first line only");
        }
        CHECK(T::ReadGraphError(json::Value::MkObj()).code.empty(), "teams: a body without an error has none");
    }

    /// <summary>Pins the sign-in's answers (§13): the device code, the token endpoint's outcomes, the Azure CLI's output.</summary>
    void TestTeamsSignInAnswers()
    {
        const auto code = json::Parse(
            LR"({"user_code":"ABCD1234","device_code":"DC-secret","verification_uri":"https://microsoft.com/devicelogin","expires_in":900,"interval":5,"message":"To sign in, use a web browser"})");
        CHECK(code.has_value(), "teams: the device-code answer parses");
        if (code)
        {
            const auto a = T::ParseDeviceCodeAnswer(*code);
            CHECK(a.has_value(), "teams: a full device-code answer is read");
            if (a)
            {
                CHECK(a->userCode == L"ABCD1234" && a->deviceCode == L"DC-secret", "teams: the codes");
                CHECK(a->verificationUri == L"https://microsoft.com/devicelogin", "teams: the address");
                CHECK(a->expiresInSec == 900 && a->intervalSec == 5, "teams: the lifetime and the interval");
            }
        }
        const auto codeAsText = json::Parse(LR"({"user_code":"X","device_code":"D","verification_url":"https://u","expires_in":"600","interval":"0"})");
        if (codeAsText)
        {
            const auto a = T::ParseDeviceCodeAnswer(*codeAsText);
            CHECK(a && a->verificationUri == L"https://u", "teams: the older spelling verification_url is read");
            CHECK(a && a->expiresInSec == 600, "teams: a lifetime sent as digits is read");
            CHECK(a && a->intervalSec == 5, "teams: an interval of 0 reads as 5 s");
        }
        const auto codeSlow = json::Parse(LR"({"user_code":"X","device_code":"D","verification_uri":"https://u","interval":600})");
        if (codeSlow)
        {
            const auto a = T::ParseDeviceCodeAnswer(*codeSlow);
            CHECK(a && a->intervalSec == 60 && a->expiresInSec == 900, "teams: an interval is capped at 60 s; a missing lifetime is 900 s");
        }
        const auto noCode = json::Parse(LR"({"user_code":"X","verification_uri":"https://u"})");
        CHECK(noCode && !T::ParseDeviceCodeAnswer(*noCode).has_value(), "teams: an answer without a device code is none");

        const auto ok = json::Parse(LR"({"token_type":"Bearer","scope":"x","expires_in":3599,"access_token":"AT","refresh_token":"RT"})");
        if (ok)
        {
            const T::TokenAnswer a = T::ParseTokenAnswer(*ok);
            CHECK(a.accessToken == L"AT" && a.refreshToken == L"RT" && a.expiresInSec == 3599, "teams: a token answer is read");
            CHECK(T::ClassifySignInPoll(a) == T::SignInPoll::Done, "teams: a token is Done");
        }
        const auto poll = [](const wchar_t* errorCode) {
            json::Value body = json::Value::MkObj();
            body.Set(L"error", json::Value::MkStr(errorCode));
            body.Set(L"error_description", json::Value::MkStr(L"AADSTS0: words\r\nTrace ID: x"));
            return T::ClassifySignInPoll(T::ParseTokenAnswer(body));
        };
        CHECK(poll(L"authorization_pending") == T::SignInPoll::Pending, "teams: pending");
        CHECK(poll(L"slow_down") == T::SignInPoll::SlowDown, "teams: slow down");
        CHECK(poll(L"authorization_declined") == T::SignInPoll::Declined, "teams: declined");
        CHECK(poll(L"expired_token") == T::SignInPoll::Expired, "teams: expired");
        CHECK(poll(L"invalid_grant") == T::SignInPoll::Failed, "teams: any other refusal fails");
        CHECK(T::ClassifySignInPoll(T::ParseTokenAnswer(json::Value::MkArr())) == T::SignInPoll::Failed, "teams: a body that is no answer fails");

        const auto az = T::ParseAzCliTokenAnswer(
            L"{\n  \"accessToken\": \"AT\",\n  \"expiresOn\": \"2026-11-18 15:04:05.000000\",\n  \"expires_on\": 1795000000,\n  \"tokenType\": \"Bearer\"\n}\n");
        CHECK(az && az->accessToken == L"AT" && az->expiresMs == 1795000000000LL, "teams: the Azure CLI's token and expiry");
        const auto azText = T::ParseAzCliTokenAnswer(L"WARNING: a note\n{\"accessToken\": \"AT2\", \"expires_on\": \"1795000000\"}");
        CHECK(azText && azText->accessToken == L"AT2" && azText->expiresMs == 1795000000000LL,
              "teams: text before the object is skipped; an expiry as digits is read");
        const auto azNoExpiry = T::ParseAzCliTokenAnswer(L"{\"accessToken\": \"AT3\"}");
        CHECK(azNoExpiry && azNoExpiry->expiresMs == 0, "teams: no expiry reads as 0 (the token's own exp is used)");
        CHECK(!T::ParseAzCliTokenAnswer(L"{\"tokenType\": \"Bearer\"}").has_value(), "teams: an answer without a token is none");
        CHECK(!T::ParseAzCliTokenAnswer(L"ERROR: Please run 'az login' to setup account.").has_value(), "teams: an error text is none");
    }

    /// <summary>Pins the refresh token's parts in Credential Manager (§14).</summary>
    void TestTeamsCredentialParts()
    {
        CHECK(T::SplitSecretParts("").empty(), "teams: an empty secret has no parts");
        CHECK(T::SplitSecretParts(std::string(T::kCredentialPartBytes, 'a')).size() == 1, "teams: a full part is one part");
        const auto two = T::SplitSecretParts(std::string(T::kCredentialPartBytes + 1, 'b'));
        CHECK(two.size() == 2 && two[0].size() == T::kCredentialPartBytes && two[1].size() == 1, "teams: one byte more is a second part");
        const std::string secret = std::string(3000, 'x') + "tail";
        std::string joined;
        for (const std::string& p : T::SplitSecretParts(secret))
        {
            joined += p;
        }
        CHECK(joined == secret, "teams: the parts join back to the secret");
        CHECK(T::SplitSecretParts(std::string(T::kCredentialPartBytes * T::kCredentialMaxParts, 'c')).size() == T::kCredentialMaxParts,
              "teams: the largest secret fills every part");
        CHECK(T::SplitSecretParts(std::string(T::kCredentialPartBytes * T::kCredentialMaxParts + 1, 'c')).empty(), "teams: a larger one is refused");
        CHECK(T::CredentialPartTarget(L"base", 0) == L"base" && T::CredentialPartTarget(L"base", 1) == L"base#2",
              "teams: the first part is the base, the next ones are numbered from 2");
        CHECK(T::CredentialUserWord(3, L"cid") == L"teams:3:cid", "teams: the user word");
        const auto parsed = T::ParseCredentialUserWord(L"teams:3:cid");
        CHECK(parsed && parsed->first == 3 && parsed->second == L"cid", "teams: the user word reads back");
        CHECK(!T::ParseCredentialUserWord(L"teams:0:cid") && !T::ParseCredentialUserWord(L"teams:9:cid"), "teams: a part count outside 1..8 is refused");
        CHECK(!T::ParseCredentialUserWord(L"bot") && !T::ParseCredentialUserWord(L"teams:2:") && !T::ParseCredentialUserWord(L"teams:x:cid"),
              "teams: any other name is refused");
    }

    /// <summary>Pins the pacing, the state file's name and the status line (§15).</summary>
    void TestTeamsStatusAndPacing()
    {
        CHECK(T::RetryBackoffMs(0) == 1000 && T::RetryBackoffMs(1) == 1000, "teams: the first retry waits 1 s");
        CHECK(T::RetryBackoffMs(2) == 2000 && T::RetryBackoffMs(3) == 4000, "teams: the wait doubles");
        CHECK(T::RetryBackoffMs(7) == 60'000 && T::RetryBackoffMs(100) == 60'000, "teams: the wait stops at 60 s");
        CHECK(T::ThrottleWaitMs(0) == 5000 && T::ThrottleWaitMs(3) == 3000 && T::ThrottleWaitMs(100'000) == 600'000,
              "teams: a 429 waits its Retry-After, 5 s without one, 10 minutes at most");

        const std::wstring leaf = T::ChannelStateDbLeaf(L"team", L"19:c@thread.tacv2");
        CHECK(leaf.size() == 17 && leaf.substr(0, 6) == L"state-" && leaf.substr(14) == L".db", "teams: the state store is state-<8 hex>.db");
        CHECK(leaf == T::ChannelStateDbLeaf(L"team", L"19:c@thread.tacv2"), "teams: the same channel, the same store");
        CHECK(leaf != T::ChannelStateDbLeaf(L"team", L"19:d@thread.tacv2"), "teams: another channel, another store");

        T::StatusFacts f;
        CHECK(T::BuildStatusLine(f) == L"Teams: off", "teams: off");
        f.enabled = true;
        CHECK(T::BuildStatusLine(f) == L"Teams: set the team and the channel (teamsTeamId, teamsChannelId)", "teams: no channel");
        f.channelSet = true;
        f.problem = L"the legend could not be posted (HTTP 403)";
        CHECK(T::BuildStatusLine(f) == L"Teams: stopped · the legend could not be posted (HTTP 403)", "teams: stopped, with the problem");
        f.problem.clear();
        f.running = true;
        f.signInUri = L"https://microsoft.com/devicelogin";
        f.signInCode = L"ABCD1234";
        f.signInUntil = L"14:32";
        CHECK(T::BuildStatusLine(f) ==
                  L"Teams: sign in: open https://microsoft.com/devicelogin and enter ABCD1234 (until 14:32) · nothing can post yet (sign in to the app, or run az login)",
              "teams: a sign-in waits and nothing can post");
        f.signInUri.clear();
        f.signInCode.clear();
        f.signInUntil.clear();
        f.ownerName = L"Owner";
        f.postsBy = L"the app";
        f.editsBy = L"the Azure CLI";
        f.readsBy = L"the app";
        f.reactsBy = L"the app";
        f.threads = 1;
        f.legendPosted = true;
        CHECK(T::BuildStatusLine(f) ==
                  L"Teams: on as Owner · 1 thread · posts by the app, edits by the Azure CLI, reads by the app, reactions by the app",
              "teams: on, every call routed");
        f.editsBy.clear();
        f.readsBy.clear();
        f.reactsBy.clear();
        f.threads = 2;
        f.legendPosted = false;
        CHECK(T::BuildStatusLine(f) ==
                  L"Teams: on as Owner · 2 threads · posts by the app, no edits, no reads (a mirror only), no reactions · the legend is not posted yet",
              "teams: on, the degraded features named");

        // TEAMS_CHANNEL.md §15.6 / §15.4: what is switched off, and a kind nobody could read, are said after the routing.
        f.notes = T::StatusNotes(T::ChannelKind::Unknown, T::InboundMode::Actions);
        CHECK(T::BuildStatusLine(f) ==
                  L"Teams: on as Owner · 2 threads · posts by the app, no edits, no reads (a mirror only), no reactions · the legend is not posted yet · the "
                  L"channel's kind is not known (no token could read it) · inbound: emoji actions only (no words from Teams reach Claude)",
              "teams: the notes follow the routing");
        f.notes.clear();
        // §15.3 / §15.4: a connector that runs and does no work says why, in place of the routing.
        T::LeaseInfo holder;
        holder.id = L"4b2952cd";
        holder.label = L"HOME-PC · .agentmaster";
        holder.since = L"2026-12-23 14:05";
        f.held = T::HeldLine(T::Hold::Silent, T::ChannelKind::Private, holder);
        CHECK(T::BuildStatusLine(f) == L"Teams: silent: HOME-PC · .agentmaster holds this channel since 2026-12-23 14:05. Press Take over to work here instead",
              "teams: a silent install names the holder and the way out");
        f.held = T::HeldLine(T::Hold::NotPrivate, T::ChannelKind::Standard, T::LeaseInfo{});
        f.problem = L"x";
        CHECK(T::BuildStatusLine(f) ==
                  L"Teams: not started: the channel is standard (its whole team reads it). Use a private channel, or allow this one (teamsAllowSharedChannel) · x",
              "teams: a channel that is not private, with the newest problem after it");
        f.problem.clear();
        f.held.clear();
        // §15.4: without the owner's word that the channel is theirs alone, nothing starts, and the line says what to do.
        f.soleMemberConfirmed = false;
        CHECK(T::BuildStatusLine(f) == L"Teams: not started. Confirm in Settings that you are the only member of the channel (teamsSoleMemberConfirmed)",
              "teams: the owner's confirmation is asked for before anything else of a set channel");
    }

    /// <summary>Pins the connector's settings (§10): what a settings.json written before them reads as, and a round trip.</summary>
    void TestTeamsSettings()
    {
        const AppSettings fresh = AppSettingsFromJson(json::Value::MkObj());
        CHECK(!fresh.teamsEnabled && fresh.teamsTeamId.empty() && fresh.teamsChannelId.empty() && fresh.teamsClientId.empty(),
              "teams: absent settings read as off, no channel, no app");
        CHECK(fresh.teamsTenantId == L"organizations" && fresh.teamsUseAzureCli && !fresh.teamsVerbose && fresh.teamsForeignMarkers == L"\U0001F916",
              "teams: absent settings read as the shared tenant, the Azure CLI on, no tool lines, the robot marker");
        CHECK(!fresh.teamsSoleMemberConfirmed && !fresh.teamsAllowSharedChannel && fresh.teamsInbound == L"all",
              "teams: absent settings read as not confirmed, a private channel only, and every inbound kind");
        AppSettings s;
        s.teamsEnabled = true;
        s.teamsTeamId = L"team";
        s.teamsChannelId = L"19:c@thread.tacv2";
        s.teamsClientId = L"11111111-2222-3333-4444-555555555555";
        s.teamsTenantId = L"tenant-1";
        s.teamsUseAzureCli = false;
        s.teamsVerbose = true;
        s.teamsForeignMarkers = L"[bot] \U0001F916";
        s.teamsSoleMemberConfirmed = true;
        s.teamsAllowSharedChannel = true;
        s.teamsInbound = L"actions";
        const AppSettings back = AppSettingsFromJson(ToJson(s));
        CHECK(back.teamsEnabled && back.teamsTeamId == L"team" && back.teamsChannelId == L"19:c@thread.tacv2" && back.teamsClientId == s.teamsClientId,
              "teams: the switch, the channel and the app round-trip");
        CHECK(back.teamsTenantId == L"tenant-1" && !back.teamsUseAzureCli && back.teamsVerbose && back.teamsForeignMarkers == s.teamsForeignMarkers,
              "teams: the tenant, the Azure CLI switch, verbose and the markers round-trip");
        CHECK(back.teamsSoleMemberConfirmed && back.teamsAllowSharedChannel && back.teamsInbound == L"actions",
              "teams: the confirmation, the shared-channel switch and the inbound mode round-trip");

        AppSettings pasted = s;
        pasted.teamsTeamId = L" team\r\n";
        pasted.teamsChannelId = L"\t19:c@thread.tacv2 ";
        pasted.teamsTenantId = L"  ";
        const T::TeamsConfig c = T::TeamsConfigFrom(pasted);
        CHECK(c.teamId == L"team" && c.channelId == L"19:c@thread.tacv2", "teams: pasted ids are trimmed");
        CHECK(c.tenant == L"organizations", "teams: a blank tenant reads as organizations");
        AppSettings linked = s;
        linked.teamsChannelId = L" 19%3ac%40thread.tacv2\n";
        CHECK(T::TeamsConfigFrom(linked).channelId == L"19:c@thread.tacv2", "teams: a channel id copied from a link is decoded");
        CHECK(T::detail::PercentDecodeAscii(L"a%4 b%zz c%E2%9C") == L"a%4 b%zz c%E2%9C" && T::detail::PercentDecodeAscii(L"%41%3A") == L"A:",
              "teams: only whole ASCII escapes are decoded");
        CHECK(c.soleMemberConfirmed && c.allowSharedChannel && c.inbound == T::InboundMode::Actions, "teams: the three v2 settings reach the config");
        CHECK(T::WantsToRun(c), "teams: on with a team, a channel and the owner's confirmation runs");
        T::TeamsConfig off = c;
        off.enabled = false;
        CHECK(!T::WantsToRun(off), "teams: off does not run");
        T::TeamsConfig noChannel = c;
        noChannel.channelId.clear();
        CHECK(!T::WantsToRun(noChannel), "teams: no channel does not run");
        T::TeamsConfig unconfirmed = c;
        unconfirmed.soleMemberConfirmed = false;
        CHECK(!T::WantsToRun(unconfirmed), "teams: without the owner's word that the channel is theirs alone, it does not run");
        T::TeamsConfig live = c;
        live.verbose = !c.verbose;
        live.foreignMarkers = L"x";
        live.inbound = T::InboundMode::All;
        CHECK(!T::RestartNeeded(c, live), "teams: verbose, the markers and a change between all and actions apply while running");
        T::TeamsConfig other = c;
        other.channelId = L"19:d@thread.tacv2";
        CHECK(T::RestartNeeded(c, other), "teams: another channel restarts");
        other = c;
        other.clientId = L"22222222-2222-3333-4444-555555555555";
        CHECK(T::RestartNeeded(c, other), "teams: another app restarts");
        other = c;
        other.useAzureCli = !c.useAzureCli;
        CHECK(T::RestartNeeded(c, other), "teams: the Azure CLI switch restarts");
        other = c;
        other.allowSharedChannel = !c.allowSharedChannel;
        CHECK(T::RestartNeeded(c, other), "teams: the shared-channel switch restarts (the start's check of the kind runs again)");
        other = c;
        other.inbound = T::InboundMode::None;
        CHECK(T::RestartNeeded(c, other) && T::RestartNeeded(other, c), "teams: reading switched off or on restarts");

        // teamsInbound's words (§15.6): anything unknown is the default.
        CHECK(T::InboundModeFromWord(L"all") == T::InboundMode::All && T::InboundModeFromWord(L" Actions\n") == T::InboundMode::Actions &&
                  T::InboundModeFromWord(L"NONE") == T::InboundMode::None,
              "teams: the three inbound words, any case, blanks aside");
        CHECK(T::InboundModeFromWord(L"") == T::InboundMode::All && T::InboundModeFromWord(L"off") == T::InboundMode::All, "teams: no word, or an unknown one, is all");
        for (const T::InboundMode mode : { T::InboundMode::All, T::InboundMode::Actions, T::InboundMode::None })
        {
            CHECK(T::InboundModeFromWord(T::InboundModeWord(mode)) == mode, "teams: every inbound mode round-trips by word");
        }

        std::vector<T::FleetLine> fleet(1);
        fleet[0].title = L"one";
        CHECK(T::BuildLegendHtml(fleet, L"", 7).find(L"… and 7 more") != std::wstring::npos, "teams: the board counts the sessions it leaves out");
        CHECK(T::BuildLegendHtml(fleet, L"").find(L"more</i>") == std::wstring::npos, "teams: a board that lists every session counts none");
    }

    /// <summary>A transcript item for the mirror tests.</summary>
    /// <param name="kind">Its kind.</param>
    /// <param name="text">Its text.</param>
    /// <param name="tsMs">Its time (Unix ms).</param>
    /// <param name="turnEnds">Its stop reason ends the turn (a Text).</param>
    /// <returns>The item.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be copied.</exception>
    Msg::TopicItem Item(Msg::TopicItemKind kind, const std::wstring& text, int64_t tsMs, bool turnEnds = false)
    {
        Msg::TopicItem it;
        it.kind = kind;
        it.text = text;
        it.tsMs = tsMs;
        it.turnEnds = turnEnds;
        return it;
    }

    /// <summary>A transcript line of one item for the mirror tests.</summary>
    /// <param name="at">Its first byte.</param>
    /// <param name="end">The byte after its newline.</param>
    /// <param name="it">Its item.</param>
    /// <returns>The line.</returns>
    /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
    T::MirrorLine Line(int64_t at, int64_t end, Msg::TopicItem it)
    {
        T::MirrorLine line;
        line.at = at;
        line.end = end;
        line.items.push_back(std::move(it));
        return line;
    }

    /// <summary>Pins section 17: who gets a thread, the card's facts, the live mirror's decisions and commits, the history's packing and hand-over.</summary>
    void TestTeamsMirror()
    {
        using K = Msg::TopicItemKind;
        const int64_t now = 1'795'000'000'000LL;
        const int64_t fresh = now - 1000;
        const int64_t alertSince = now - T::kAlertFreshMs;

        SessionInfo q;
        q.kind = AgentKind::Claude;
        q.live = true;
        q.tabToken = L"tab";
        q.state = SessionState::Running;
        CHECK(T::QualifiesForThread(q, now, 600'000), "teams: a running Claude tab gets a thread");
        q.state = SessionState::Idle;
        q.lastActivityUnixMs = now - 1000;
        CHECK(T::QualifiesForThread(q, now, 600'000), "teams: an idle tab used within the grace gets one");
        q.lastActivityUnixMs = now - 3'600'000;
        CHECK(!T::QualifiesForThread(q, now, 600'000), "teams: an idle tab past the grace does not");
        q.pinned = true;
        CHECK(T::QualifiesForThread(q, now, 600'000), "teams: a pinned tab does");
        q.pinned = false;
        q.state = SessionState::Running;
        q.tabToken.clear();
        CHECK(!T::QualifiesForThread(q, now, 600'000), "teams: a session without a tab does not");
        q.tabToken = L"tab";
        q.kind = AgentKind::Codex;
        CHECK(!T::QualifiesForThread(q, now, 600'000), "teams: a Codex session does not");

        SessionInfo s;
        s.id = L"12345678-aaaa-bbbb";
        s.state = SessionState::Running;
        s.workingDir = L"C:\\src\\app\\sub";
        s.branch = L"main";
        s.model = L"claude-opus-5-5";
        s.effort = L"max";
        s.contextTokens = 182'000;
        s.autorunner.mode = AutorunnerMode::Full;
        s.live = true;
        QueuedPrompt pending;
        pending.status = PromptStatus::Pending;
        s.queue.push_back(pending);
        QueuedPrompt sent;
        sent.status = PromptStatus::Sent;
        s.queue.push_back(sent);
        const T::CardFacts card = T::CardFactsFromSession(s, L"#3366FF", 0, L"first words");
        CHECK(card.title == L"12345678", "teams: an untitled session's card names its id's first 8 characters");
        CHECK(card.folder.find(L"sub") != std::wstring::npos && card.branch == L"main", "teams: the card's folder and branch");
        CHECK(card.model == Msg::CardModelLabel(L"claude-opus-5-5") && card.effort == L"max" && card.contextWord == L"182K", "teams: the card's model, effort, context");
        CHECK(card.runnerAuto && card.queued == 1, "teams: the runner and only the PENDING prompts");
        CHECK(card.live && card.colorHex == L"#3366FF" && card.firstPrompt == L"first words", "teams: open, the color, the kept first prompt");

        // A prompt posts at once, silently; a reply whose stop reason ends the turn posts with the turn's alert.
        {
            T::MirrorState st;
            const auto posts = T::MirrorLines(st, { Line(0, 100, Item(K::Prompt, L"fix it", fresh)), Line(100, 200, Item(K::Text, L"done", fresh, true)) }, 200,
                                              false, false, alertSince, now);
            CHECK(posts.size() == 2, "teams: a prompt and its reply are two posts");
            if (posts.size() == 2)
            {
                CHECK(posts[0].alert == T::AlertKind::None && posts[0].commitTo == 100 && posts[0].html.find(L"fix it") != std::wstring::npos,
                      "teams: the prompt is silent and commits its line");
                CHECK(posts[1].alert == T::AlertKind::TurnEnd && posts[1].commitTo == 200 && posts[1].html.find(L"Claude") != std::wstring::npos &&
                          posts[1].html.find(L"done") != std::wstring::npos,
                      "teams: the final reply alerts and commits its line");
                // §15.2: each post carries the sign of whose words it holds, at its very start.
                CHECK(T::SignOf(T::PlainTextFromTeamsHtml(posts[0].html)) == T::kSignOwner, "teams: a prompt typed at the PC carries the owner's sign");
                CHECK(T::SignOf(T::PlainTextFromTeamsHtml(posts[1].html)) == T::kSignClaude, "teams: Claude's final reply carries Claude's sign");
            }
            CHECK(!st.holding, "teams: nothing is held after the turn ended");
        }
        // A text without an ending stop reason is held, and a tool call makes it a remark (not posted unless verbose).
        {
            T::MirrorState st;
            auto posts = T::MirrorLines(st, { Line(0, 100, Item(K::Prompt, L"p", fresh)), Line(100, 200, Item(K::Text, L"let me look", fresh)) }, 200, false,
                                        false, alertSince, now);
            CHECK(posts.size() == 1 && st.holding && st.heldAt == 100, "teams: a text that may be a remark is held");
            Msg::TopicItem call = Item(K::ToolCall, L"", fresh);
            call.summary = L"Bash: ls";
            posts = T::MirrorLines(st, { Line(200, 300, call) }, 300, false, false, alertSince, now);
            CHECK(posts.empty() && !st.holding, "teams: a tool call makes the held text a remark, not posted when not verbose");
        }
        // While a text is held, no commit passes its line: a restart reads it again.
        {
            T::MirrorState st;
            Msg::TopicItem mid = Item(K::Prompt, L"also this", fresh);
            mid.midTurn = true;
            const auto posts = T::MirrorLines(st, { Line(0, 100, Item(K::Prompt, L"p", fresh)), Line(100, 200, Item(K::Text, L"working", fresh)), Line(200, 300, mid) },
                                              300, false, false, alertSince, now);
            CHECK(posts.size() == 2 && posts[1].commitTo == 100, "teams: a message typed mid-turn commits only up to the held text");
        }
        // The session rests and everything was read: the held text is the final reply.
        {
            T::MirrorState st;
            const auto posts =
                T::MirrorLines(st, { Line(0, 100, Item(K::Prompt, L"p", fresh)), Line(100, 200, Item(K::Text, L"answer", fresh)) }, 200, true, false, alertSince, now);
            CHECK(posts.size() == 2 && posts[1].alert == T::AlertKind::TurnEnd && posts[1].commitTo == 200, "teams: at rest, the held text is the final reply");
        }
        // The next turn's prompt ends the last turn: its held text is the final reply, committed up to the new prompt.
        {
            T::MirrorState st;
            T::MirrorLines(st, { Line(0, 100, Item(K::Prompt, L"p", fresh)), Line(100, 200, Item(K::Text, L"answer", fresh)) }, 200, false, false, alertSince, now);
            const auto posts = T::MirrorLines(st, { Line(300, 400, Item(K::Prompt, L"next", fresh)) }, 400, false, false, alertSince, now);
            CHECK(posts.size() == 2 && posts[0].alert == T::AlertKind::TurnEnd && posts[0].commitTo == 300 && posts[1].commitTo == 400,
                  "teams: a new turn's prompt makes the held text the last turn's final reply");
        }
        // An old item never rings (a restart's backlog).
        {
            T::MirrorState st;
            const auto posts = T::MirrorLines(st, { Line(0, 100, Item(K::Text, L"old", now - T::kAlertFreshMs - 1, true)) }, 100, false, false, alertSince, now);
            CHECK(posts.size() == 1 && posts[0].alert == T::AlertKind::None, "teams: an old reply posts silently");
        }
        // A question and a plan alert as "needs you", an API error as an error, an interrupt not at all.
        {
            T::MirrorState st;
            Msg::TopicItem question = Item(K::Question, L"Which one?", fresh);
            question.options = { L"A", L"B" };
            const auto posts = T::MirrorLines(st,
                                              { Line(0, 100, question), Line(100, 200, Item(K::Plan, L"1. do it", fresh)), Line(200, 300, Item(K::ApiError, L"overloaded", fresh)),
                                                Line(300, 400, Item(K::Interrupt, L"", fresh)) },
                                              400, false, false, alertSince, now);
            CHECK(posts.size() == 4, "teams: four posts");
            if (posts.size() == 4)
            {
                CHECK(posts[0].alert == T::AlertKind::NeedsYou && posts[0].html.find(L"1. A<br>2. B") != std::wstring::npos, "teams: a question alerts, its options numbered");
                CHECK(posts[1].alert == T::AlertKind::NeedsYou, "teams: a plan alerts");
                CHECK(posts[2].alert == T::AlertKind::Error, "teams: an API error alerts as an error");
                CHECK(posts[3].alert == T::AlertKind::None && posts[3].html.find(L"interrupted") != std::wstring::npos, "teams: an interrupt is silent");
                // §15.2: a question, a plan and an API error stand for Claude's words; the interrupt notice has no sign of
                // its own (the sender gives it Agentmaster's).
                CHECK(T::SignOf(T::PlainTextFromTeamsHtml(posts[0].html)) == T::kSignClaude && T::SignOf(T::PlainTextFromTeamsHtml(posts[1].html)) == T::kSignClaude &&
                          T::SignOf(T::PlainTextFromTeamsHtml(posts[2].html)) == T::kSignClaude,
                      "teams: a question, a plan and an API error carry Claude's sign");
                CHECK(T::SignOf(T::PlainTextFromTeamsHtml(posts[3].html)).empty() &&
                          T::SignOf(T::PlainTextFromTeamsHtml(T::SignedPostHtml(posts[3].html))) == T::kSignAgentmaster,
                      "teams: the interrupt notice is signed by the sender, as Agentmaster's");
            }
        }
        // Verbose: the remark and the tool line are one narrative post, committed up to the held reply, then the reply.
        {
            T::MirrorState st;
            Msg::TopicItem call = Item(K::ToolCall, L"", fresh);
            call.summary = L"Bash: npm test";
            const auto posts = T::MirrorLines(st,
                                              { Line(0, 100, Item(K::Prompt, L"p", fresh)), Line(100, 200, Item(K::Text, L"checking", fresh)), Line(200, 300, call),
                                                Line(300, 400, Item(K::Text, L"all green", fresh, true)) },
                                              400, false, true, alertSince, now);
            CHECK(posts.size() == 3, "teams: verbose: the prompt, the narrative, the reply");
            if (posts.size() == 3)
            {
                CHECK(posts[1].html.find(L"checking") != std::wstring::npos && posts[1].html.find(L"npm test") != std::wstring::npos && posts[1].commitTo == 300,
                      "teams: the narrative holds the remark and the tool line, committed up to the reply's line");
                CHECK(T::SignOf(T::PlainTextFromTeamsHtml(posts[1].html)) == T::kSignClaude, "teams: the narrative carries Claude's sign");
                CHECK(posts[2].alert == T::AlertKind::TurnEnd && posts[2].commitTo == 400, "teams: the reply follows");
            }
        }
        // A prompt the owner wrote in the thread is not posted again; its turn still starts there.
        {
            T::MirrorState st;
            int asked = 0;
            const std::function<bool(const std::wstring&)> postedInTeams = [&asked](const std::wstring& text) {
                ++asked;
                return text == L"from teams";
            };
            const auto posts = T::MirrorLines(st, { Line(0, 100, Item(K::Prompt, L"from teams", fresh)), Line(100, 200, Item(K::Text, L"ok", fresh, true)) }, 200,
                                              false, false, alertSince, now, {}, postedInTeams);
            CHECK(asked == 1 && posts.size() == 1 && posts[0].alert == T::AlertKind::TurnEnd, "teams: only the reply is posted for a prompt written in Teams");
        }

        // The history's packing: entries share a post up to the limit; a post commits its newest turn end.
        {
            std::vector<Msg::HistoryPlanPost> plan(3);
            plan[0].post.html = L"a\nb";
            plan[1].post.html = L"c";
            plan[1].commitTo = 50;
            plan[2].commitTo = 80; // a turn that rendered nothing hands its end on
            const auto chunks = T::PackHistoryPosts(plan);
            CHECK(chunks.size() == 1 && chunks[0].html == L"a<br>b<br><br>c" && chunks[0].commitTo == 80, "teams: entries share one post, which commits the newest end");
            std::vector<Msg::HistoryPlanPost> big(3);
            for (size_t k = 0; k < big.size(); ++k)
            {
                big[k].post.html = std::wstring(40, L'x');
                big[k].commitTo = static_cast<int64_t>(10 * (k + 1));
            }
            const auto split = T::PackHistoryPosts(big, 90);
            CHECK(split.size() == 2 && split[0].commitTo == 20 && split[1].commitTo == 30, "teams: the size limit starts a new post");
            CHECK(T::PackHistoryPosts({}).empty(), "teams: an empty plan has no posts");
            std::vector<Msg::HistoryPlanPost> only(1);
            only[0].commitTo = 5;
            const auto commitOnly = T::PackHistoryPosts(only);
            CHECK(commitOnly.size() == 1 && commitOnly[0].html.empty() && commitOnly[0].commitTo == 5, "teams: a commit with nothing to post");
        }
        // The hand-over: the history stops before the window's newest turn.
        {
            Msg::HistoryWindow w;
            w.items = { Item(K::Prompt, L"one", 1), Item(K::Text, L"r1", 2), Item(K::Prompt, L"two", 3), Item(K::Text, L"r2", 4) };
            w.itemAt = { 0, 100, 200, 300 };
            w.consumedTo = 400;
            CHECK(T::CutNewestTurn(w) == 200 && w.items.size() == 2 && w.consumedTo == 200, "teams: the newest turn goes to the live mirror");
            Msg::HistoryWindow one;
            one.items = { Item(K::Prompt, L"only", 1), Item(K::Text, L"r", 2) };
            one.itemAt = { 0, 100 };
            one.consumedTo = 200;
            CHECK(T::CutNewestTurn(one) == 0 && one.items.empty() && one.consumedTo == 0, "teams: a window of one turn leaves no history");
            Msg::HistoryWindow none;
            none.items = { Item(K::Text, L"mid-turn", 1) };
            none.itemAt = { 0 };
            none.consumedTo = 100;
            CHECK(T::CutNewestTurn(none) == 100 && none.items.size() == 1, "teams: a window with no turn start is all history");
        }
    }

    /// <summary>Pins section 18: a delta page, the owner's new replies, a prompt's status emoji, the backlog offer, the answers.</summary>
    void TestTeamsInboundPoll()
    {
        const auto first = json::Parse(
            LR"({"@odata.nextLink":"https://graph.microsoft.com/v1.0/teams/t/channels/c/messages/delta?$skiptoken=1","value":[{"id":"1","createdDateTime":"2026-11-18T10:00:00Z","from":{"user":{"id":"owner"}},"body":{"contentType":"html","content":"<p>hi</p>"}},{"id":""}]})");
        CHECK(first.has_value(), "teams: the delta page parses");
        if (first)
        {
            const T::DeltaPage p = T::ParseDeltaPage(*first);
            CHECK(p.roots.size() == 1 && p.roots[0].id == L"1", "teams: a delta page's roots (one without an id is left out)");
            CHECK(p.nextLink.find(L"skiptoken=1") != std::wstring::npos && p.deltaLink.empty(), "teams: a middle page has a next link");
        }
        const auto last = json::Parse(LR"({"@odata.deltaLink":"https://graph.microsoft.com/v1.0/teams/t/channels/c/messages/delta?$deltatoken=2","value":[]})");
        if (last)
        {
            const T::DeltaPage p = T::ParseDeltaPage(*last);
            CHECK(p.roots.empty() && p.nextLink.empty() && p.deltaLink.find(L"deltatoken=2") != std::wstring::npos, "teams: the last page has the delta link");
        }
        CHECK(T::ParseDeltaPage(json::Value::MkArr()).roots.empty(), "teams: a body that is no page has nothing");

        const auto replies = json::Parse(LR"({"value":[
            {"id":"30","createdDateTime":"2026-11-18T10:00:30Z","messageType":"message","from":{"user":{"id":"owner"}},"body":{"content":"third"}},
            {"id":"20","createdDateTime":"2026-11-18T10:00:20Z","messageType":"message","from":{"user":{"id":"owner"}},"body":{"content":"ours"}},
            {"id":"15","createdDateTime":"2026-11-18T10:00:15Z","messageType":"message","from":{"user":{"id":"someone"}},"body":{"content":"other"}},
            {"id":"13","createdDateTime":"2026-11-18T10:00:13Z","messageType":"systemEventMessage","from":{"user":{"id":"owner"}},"body":{"content":"joined"}},
            {"id":"12","createdDateTime":"2026-11-18T10:00:12Z","messageType":"message","from":{"user":{"id":"owner"}},"body":{"content":"first"}},
            {"id":"5","createdDateTime":"2026-11-18T10:00:05Z","messageType":"message","from":{"user":{"id":"owner"}},"body":{"content":"old"}}]})");
        CHECK(replies.has_value(), "teams: the replies parse");
        if (replies)
        {
            const std::map<std::wstring, int64_t> own{ { L"20", 1 } };
            const auto fresh = T::NewOwnerReplies(*replies, L"owner", own, T::ParseGraphTimeMs(L"2026-11-18T10:00:10Z"));
            CHECK(fresh.size() == 2, "teams: two new replies of the owner");
            if (fresh.size() == 2)
            {
                CHECK(fresh[0].id == L"12" && fresh[1].id == L"30", "teams: oldest first; Agentmaster's own, another user's, a system message and an old reply are left out");
                CHECK(fresh[0].text == L"first", "teams: a reply's plain text");
            }
        }

        SessionInfo s;
        s.live = true;
        s.state = SessionState::Running;
        const auto prompt = [](const wchar_t* id, PromptStatus status, bool echoed) {
            QueuedPrompt q;
            q.id = id;
            q.status = status;
            q.echoed = echoed;
            return q;
        };
        s.queue = { prompt(L"a", PromptStatus::Pending, false), prompt(L"b", PromptStatus::Sent, false), prompt(L"c", PromptStatus::Sent, true),
                    prompt(L"d", PromptStatus::Failed, false) };
        CHECK(T::PromptReactionFor(s, L"a") == T::kEmojiSeen && T::PromptReactionFor(s, L"b") == T::kEmojiSeen, "teams: queued, or sent and not echoed: seen");
        CHECK(T::PromptReactionFor(s, L"c") == T::kEmojiWorking, "teams: echoed while the turn runs: working");
        CHECK(T::PromptReactionFor(s, L"d") == T::kEmojiWarn, "teams: failed: the warning");
        CHECK(T::PromptReactionFor(s, L"zz").empty(), "teams: a prompt the queue no longer holds: nothing");
        s.state = SessionState::WaitingForInput;
        CHECK(T::PromptReactionFor(s, L"c") == T::kEmojiDone, "teams: echoed and the turn is over: done");
        CHECK(T::IsFinalPromptReaction(T::kEmojiDone) && T::IsFinalPromptReaction(T::kEmojiWarn) && !T::IsFinalPromptReaction(T::kEmojiSeen),
              "teams: done and the warning end a prompt's follow");
        // §15.10: the eyes only for a prompt that has WAITED; every other status at once.
        CHECK(T::PromptStatusToShow(T::kEmojiSeen, L"", T::kPromptSeenAfterMs).empty(), "teams: a prompt that waits in its first 5 s shows no emoji yet");
        CHECK(T::PromptStatusToShow(T::kEmojiSeen, L"", T::kPromptSeenAfterMs + 1) == T::kEmojiSeen, "teams: one that has waited longer shows the eyes");
        CHECK(T::PromptStatusToShow(T::kEmojiWorking, L"", 0) == T::kEmojiWorking, "teams: a prompt whose turn runs shows that at once, with no eyes before");
        CHECK(T::PromptStatusToShow(T::kEmojiDone, T::kEmojiWorking, 0) == T::kEmojiDone && T::PromptStatusToShow(T::kEmojiWarn, L"", 0) == T::kEmojiWarn,
              "teams: the end of a follow is shown at once");
        CHECK(T::PromptStatusToShow(T::kEmojiSeen, T::kEmojiWorking, 0) == T::kEmojiSeen, "teams: a status that is shown follows the queue back to waiting too");

        const std::wstring offer = T::BacklogOfferHtml(L"fix it\nand more", L"2 h");
        CHECK(offer.find(L"2 h ago") != std::wstring::npos && offer.find(L"fix it") != std::wstring::npos && offer.find(L"and more") == std::wstring::npos,
              "teams: the backlog offer quotes the first line and its age");
        CHECK(offer.find(T::kEmojiYes) != std::wstring::npos && offer.find(T::kEmojiNo) != std::wstring::npos, "teams: the offer names the yes and no emoji");
        Msg::RemoteCommand leaves;
        leaves.kind = Msg::RemoteKind::RefusedLeavesTab;
        leaves.name = L"resume";
        CHECK(T::RefusedCommandHtml(leaves).find(L"out of its tab") != std::wstring::npos, "teams: a command that leaves the tab is refused");
        Msg::RemoteCommand noRecord;
        noRecord.kind = Msg::RemoteKind::RefusedNoRecord;
        noRecord.name = L"config";
        CHECK(T::RefusedCommandHtml(noRecord).find(L"at the PC only") != std::wstring::npos, "teams: a command with no record is refused");
        CHECK(T::SpanWord(45'000) == L"45 s" && T::SpanWord(12 * 60'000) == L"12 min" && T::SpanWord(3 * 3'600'000) == L"3 h" && T::SpanWord(2 * 86'400'000LL) == L"2 d",
              "teams: spans in words");

        // The fingerprint reads letters and digits only, without case: what Teams rewrites (emoji, spacing, tags) does not count.
        CHECK(T::PostFingerprint(L"Hello, World 42!") == T::PostFingerprint(L"hello world42"), "teams: the fingerprint ignores case, spacing and punctuation");
        CHECK(T::PostFingerprint(L"\U0001F916 Claude · 14:05 done") == T::PostFingerprint(L"Claude 1405 done"), "teams: emoji and separators do not count");
        CHECK(T::PostFingerprint(L"done") != T::PostFingerprint(L"don e1"), "teams: other letters, another fingerprint");
        CHECK(T::PostFingerprint(L"\U0001F44C !") == 0, "teams: a post with no letter or digit has none");
    }

    /// <summary>Pins section 19: the confirms, their words, the screen's text, the answer for an action not built yet.</summary>
    void TestTeamsEmojiActions()
    {
        const std::wstring restart = T::ConfirmPostHtml(T::Action::Restart, L"drag fix");
        CHECK(restart.find(L"Restart drag fix?") != std::wstring::npos && restart.find(L"60 s") != std::wstring::npos, "teams: the restart confirm names the session");
        const std::wstring park = T::ConfirmPostHtml(T::Action::Park, L"");
        CHECK(park.find(L"this session") != std::wstring::npos && park.find(L"cuts it off") != std::wstring::npos, "teams: the park confirm says what it cuts");
        CHECK(T::ConfirmActionFromWord(T::ConfirmWord(T::Action::Restart)) == T::Action::Restart, "teams: the restart word reads back");
        CHECK(T::ConfirmActionFromWord(T::ConfirmWord(T::Action::Park)) == T::Action::Park, "teams: the park word reads back");
        CHECK(T::ConfirmActionFromWord(L"fork") == T::Action::None && std::wstring{ T::ConfirmWord(T::Action::Fork) }.empty(), "teams: nothing else is confirmed");
        CHECK(T::ScreenTextPostHtml(L"a < b\n\n") == L"<b>\U0001F5A5 Screen</b><pre>a &lt; b</pre>", "teams: the screen is an escaped code block, blank tail dropped");
        CHECK(T::ScreenTextPostHtml(L"  \n") == L"<i>The screen is empty.</i>", "teams: an empty screen says so");
        std::wstring big(T::kScreenTextMaxChars + 10, L'x');
        big[0] = L'Q';
        CHECK(T::ScreenTextPostHtml(big).find(L'Q') == std::wstring::npos, "teams: a long screen keeps its end");
        CHECK(T::NotYetHtml(T::Action::Fork).find(T::ActionWord(T::Action::Fork)) != std::wstring::npos, "teams: the not-yet answer names the action");
    }

    /// <summary>Pins section 20: Base64 (RFC 4648's own test vectors) and the picture post's body.</summary>
    void TestTeamsPictures()
    {
        CHECK(T::Base64Encode("").empty(), "teams: no bytes, no text");
        CHECK(T::Base64Encode("f") == "Zg==" && T::Base64Encode("fo") == "Zm8=" && T::Base64Encode("foo") == "Zm9v", "teams: RFC 4648 vectors 1-3");
        CHECK(T::Base64Encode("foob") == "Zm9vYg==" && T::Base64Encode("fooba") == "Zm9vYmE=" && T::Base64Encode("foobar") == "Zm9vYmFy", "teams: RFC 4648 vectors 4-6");
        CHECK(T::Base64Encode(std::string("\xFF\xFE", 2)) == "//4=", "teams: bytes above 0x7F");
        const json::Value post = T::BuildImagePostJson(L"<b>Screen</b>", std::string("\x89PNG", 4));
        const json::Value* body = post.Find(L"body");
        CHECK(body && body->StrAt(L"content") == L"⚙\uFE0F <b>Screen</b><br><img src=\"../hostedContents/1/$value\">",
              "teams: the signed caption and the picture's reference");
        const json::Value* hosted = post.Find(L"hostedContents");
        CHECK(hosted && hosted->type == json::Value::Type::Arr && hosted->arr.size() == 1, "teams: one hosted content");
        if (hosted && hosted->arr.size() == 1)
        {
            const json::Value& h = hosted->arr[0];
            CHECK(h.StrAt(L"@microsoft.graph.temporaryId") == L"1" && h.StrAt(L"contentType") == L"image/png" && h.StrAt(L"contentBytes") == L"iVBORw==",
                  "teams: the picture's id, type and Base64 bytes");
        }
        CHECK(T::BuildImagePostJson(L"", std::string("x", 1)).Find(L"body")->StrAt(L"content") == L"⚙\uFE0F<br><img src=\"../hostedContents/1/$value\">",
              "teams: no caption, the sign alone above the picture");
        CHECK(T::BuildImagePostJson(L"\U0001F916 <b>Claude's screen</b>", std::string("x", 1)).Find(L"body")->StrAt(L"content").rfind(L"\U0001F916 <b>", 0) == 0,
              "teams: a caption that carries a sign keeps it");
    }

    /// <summary>Pins section 21: the new-session step's payload and its text; and the thread record's kept first prompt.</summary>
    void TestTeamsWizard()
    {
        T::WizardData d;
        d.prompt = L"fix the crash\nplease";
        d.webUrl = L"https://teams.example/l/message/1";
        d.folders = { L"C:\\src\\a", L"D:\\b" };
        const T::WizardData back = T::ParseWizardPayload(T::WizardPayload(d));
        CHECK(back.prompt == d.prompt && back.webUrl == d.webUrl && back.folders == d.folders, "teams: the step's payload round-trips");
        // The payload is a JSON object (§15.12), so the prompt is kept whole: the older form's separator inside it is a
        // character like any other (TestTeamsNewSessionSteps pins the older form and every member of the new one).
        T::WizardData sep;
        sep.prompt = std::wstring(L"a") + L'\x1F' + L"b";
        CHECK(T::ParseWizardPayload(T::WizardPayload(sep)).prompt == sep.prompt, "teams: the older form's separator inside the prompt is kept");
        CHECK(T::ParseWizardPayload(L"only words").prompt == L"only words" && T::ParseWizardPayload(L"only words").folders.empty(), "teams: a payload of words only");
        const std::wstring step = T::WizardStepHtml(d.prompt, d.folders);
        CHECK(step.find(L"fix the crash") != std::wstring::npos && step.find(L"please") == std::wstring::npos, "teams: the step quotes the first line");
        CHECK(step.find(T::KeycapEmoji(1) + L" <code>C:\\src\\a</code>") != std::wstring::npos && step.find(T::KeycapEmoji(2)) != std::wstring::npos,
              "teams: the folders are numbered with their keycaps");
        CHECK(T::WizardStepHtml(L"x", {}).find(L"Reply with the folder's full path.") != std::wstring::npos, "teams: no folder to list: a typed path");

        T::ChannelState s;
        s.teamId = L"t";
        s.channelId = L"c";
        T::Thread t;
        t.sessionId = L"sid";
        t.rootId = L"root";
        t.firstPrompt = L"the owner's words";
        s.threads[L"sid"] = t;
        const auto loaded = T::ChannelStateFromJson(T::ChannelStateToJson(s));
        CHECK(loaded && loaded->threads.count(L"sid") == 1 && loaded->threads.at(L"sid").firstPrompt == L"the owner's words", "teams: a thread's first prompt round-trips");
    }

    /// <summary>
    /// Pins a new session's THREE steps and their defaults (TEAMS_CHANNEL.md §15.12, the owner's D-C16): the steps' words,
    /// the periods, a step's default (set, cut, stopped, pruned; its JSON and the state's), a step's data in its watch
    /// (every member, the form before the steps, words that only look like it), the model and the window steps' choices
    /// and texts, the typed replies (`/model &lt;id&gt;`, a window's name), what a default does for a post, the
    /// "Opening…" reply, the legend's commands and their answers, and a search answer's watch.
    /// </summary>
    void TestTeamsNewSessionSteps()
    {
        constexpr auto npos = std::wstring::npos;
        using T::WizardStep;
        const int64_t now = 1'800'000'000'000LL;
        const int64_t day = 24LL * 3'600'000;

        // 1. The steps' words (a watch's payload, the state, `/defaults stop …`) and their names.
        CHECK(std::wstring{ T::WizardStepWord(WizardStep::Folder) } == L"folder" && std::wstring{ T::WizardStepWord(WizardStep::Model) } == L"model" &&
                  std::wstring{ T::WizardStepWord(WizardStep::Window) } == L"window",
              "teams steps: each step has its word");
        CHECK(T::WizardStepFromWord(L"model") == WizardStep::Model && T::WizardStepFromWord(L"window") == WizardStep::Window && T::WizardStepFromWord(L"folder") == WizardStep::Folder,
              "teams steps: a word names its step");
        CHECK(!T::WizardStepFromWord(L"Model") && !T::WizardStepFromWord(L"all") && !T::WizardStepFromWord(L""), "teams steps: any other word names none");
        CHECK(std::wstring{ T::WizardStepName(WizardStep::Window) } == L"Window" && std::wstring{ T::WizardStepName(WizardStep::Folder) } == L"Folder",
              "teams steps: a step's name as the owner reads it");

        // 2. The periods (D-C16: 1d, 7d, 14d, 1m, 3m): one word and nothing else; a month is 30 days.
        const T::DefaultPeriod* week = T::ParseDefaultPeriod(L"7d");
        CHECK(week && week->ms == 7 * day && week->said == L"7 days", "teams steps: 7d is seven days");
        const T::DefaultPeriod* month = T::ParseDefaultPeriod(L" 1M ");
        CHECK(month && month->ms == 30 * day, "teams steps: 1m is 30 days, in either case, with blanks around it");
        const T::DefaultPeriod* quarter = T::ParseDefaultPeriod(L"3m");
        CHECK(quarter && quarter->ms == T::kNewSessionDefaultMaxMs && T::ParseDefaultPeriod(L"1d") && T::ParseDefaultPeriod(L"14d"),
              "teams steps: 3m is the longest period; 1d and 14d are periods too");
        CHECK(!T::ParseDefaultPeriod(L"7d please") && !T::ParseDefaultPeriod(L"2d") && !T::ParseDefaultPeriod(L"7 d") && !T::ParseDefaultPeriod(L""),
              "teams steps: a period with other words, another length, or nothing is no period");
        CHECK(T::DefaultPeriodSaid(day) == L"1 day" && T::DefaultPeriodSaid(14 * day) == L"14 days" && T::DefaultPeriodSaid(3 * day) == L"3 days" && T::DefaultPeriodSaid(1000) == L"1 day",
              "teams steps: a period in the owner's words");

        // 3. A step's default: set for a period, cut at the longest one, stopped, pruned; its JSON.
        T::NewSessionDefaults d;
        CHECK(!T::NewSessionDefaultRuns(d.folder, now) && !T::SetNewSessionDefault(d, WizardStep::Folder, L"C:\\src", L"C:\\src", now, 0) && d.folder.untilMs == 0,
              "teams steps: no default at first, and a period of nothing sets none");
        CHECK(T::SetNewSessionDefault(d, WizardStep::Folder, L"C:\\src", L"C:\\src", now, 7 * day) && d.folder.value == L"C:\\src" && d.folder.untilMs == now + 7 * day,
              "teams steps: a pick kept for 7 days ends 7 days later");
        CHECK(T::NewSessionDefaultRuns(d.folder, now + 7 * day - 1) && !T::NewSessionDefaultRuns(d.folder, now + 7 * day), "teams steps: it runs until its end, not at it");
        CHECK(T::SetNewSessionDefault(d, WizardStep::Model, L"@local", L"preset Local", now, 400 * day) && d.model.untilMs == now + T::kNewSessionDefaultMaxMs,
              "teams steps: a period past the longest one is cut back to it");
        CHECK(T::SetNewSessionDefault(d, WizardStep::Window, L"", L"the window of the folder's newest open tab", now, day) && d.window.value.empty() &&
                  T::NewSessionDefaultRuns(d.window, now),
              "teams steps: the window's default can be the rule (no window's id)");
        CHECK(&T::DefaultOf(d, WizardStep::Folder) == &d.folder && &T::DefaultOf(d, WizardStep::Model) == &d.model && &T::DefaultOf(d, WizardStep::Window) == &d.window,
              "teams steps: each step has its own default");
        const json::Value defaultsJson = T::NewSessionDefaultsToJson(d);
        const T::NewSessionDefaults dBack = T::NewSessionDefaultsFromJson(&defaultsJson);
        CHECK(dBack.folder.value == L"C:\\src" && dBack.folder.label == L"C:\\src" && dBack.folder.untilMs == now + 7 * day && dBack.model.value == L"@local" &&
                  dBack.model.label == L"preset Local" && dBack.model.untilMs == now + T::kNewSessionDefaultMaxMs && dBack.window.value.empty() &&
                  dBack.window.label == L"the window of the folder's newest open tab" && dBack.window.untilMs == now + day,
              "teams steps: the defaults round-trip through the state's JSON");
        T::NewSessionDefaults onlyModel;
        T::SetNewSessionDefault(onlyModel, WizardStep::Model, L"claude-opus-5-5", L"Opus 5.5", now, day);
        const json::Value onlyModelJson = T::NewSessionDefaultsToJson(onlyModel);
        CHECK(!onlyModelJson.Find(L"folder") && onlyModelJson.Find(L"model") && !onlyModelJson.Find(L"window"), "teams steps: a step with no default has no member");
        CHECK(T::NewSessionDefaultsFromJson(nullptr).model.untilMs == 0 && T::NewSessionDefaultsFromJson(&onlyModelJson).folder.untilMs == 0 &&
                  T::NewSessionDefaultsFromJson(&onlyModelJson).model.value == L"claude-opus-5-5",
              "teams steps: no member, no default");
        CHECK(T::StopNewSessionDefault(d, WizardStep::Folder) && d.folder.untilMs == 0 && d.folder.value.empty() && !T::StopNewSessionDefault(d, WizardStep::Folder),
              "teams steps: a stopped default is gone, and a second stop says there was none");
        T::NewSessionDefaults pruned;
        pruned.folder = T::NewSessionDefault{ L"C:\\a", L"C:\\a", now - 1 };
        pruned.model = T::NewSessionDefault{ L"opus", L"opus", now + 200 * day };
        pruned.window = T::NewSessionDefault{ L"{w1}", L"window 1", now + day };
        CHECK(T::PruneNewSessionDefaults(pruned, now) && pruned.folder.untilMs == 0 && pruned.model.untilMs == now + T::kNewSessionDefaultMaxMs && pruned.window.untilMs == now + day,
              "teams steps: the prune drops a default that ended and cuts an end that lies too far ahead");
        CHECK(!T::PruneNewSessionDefaults(pruned, now), "teams steps: and it changes nothing more");

        // 4. The state keeps the defaults and how far the legend's own replies were handled; a document from before
        //    them has neither.
        T::ChannelState state;
        state.teamId = L"t";
        state.channelId = L"c";
        T::SetNewSessionDefault(state.newSessionDefaults, WizardStep::Folder, L"C:\\src\\app", L"C:\\src\\app", now, 7 * day);
        state.legendReadToMs = now + 123'456;
        const auto loaded = T::ChannelStateFromJson(T::ChannelStateToJson(state));
        CHECK(loaded && loaded->newSessionDefaults.folder.value == L"C:\\src\\app" && loaded->newSessionDefaults.folder.untilMs == now + 7 * day &&
                  loaded->newSessionDefaults.model.untilMs == 0 && loaded->legendReadToMs == now + 123'456,
              "teams steps: the state round-trips the defaults and the legend's read mark");
        const auto bare = T::ChannelStateFromJson(json::Value::MkObj());
        CHECK(bare && bare->newSessionDefaults.folder.untilMs == 0 && bare->legendReadToMs == 0, "teams steps: a state from before them has no default and no mark");
        CHECK(T::PruneChannelState(state, now + 8 * day) && state.newSessionDefaults.folder.untilMs == 0, "teams steps: the head's prune ends a default whose period is over");

        // 5. A step's data in its watch: every member round-trips; the form before the steps still reads, as a folder step.
        T::WizardData w;
        w.prompt = L"fix the crash\nplease";
        w.webUrl = L"https://teams.example/l/1";
        w.step = WizardStep::Window;
        w.folder = L"C:\\src\\app";
        w.modelTarget = L"@local";
        w.modelLabel = L"preset Local";
        w.models = { { L"", L"Default (claude-opus-5-5)" }, { L"claude-sonnet-5-5", L"Sonnet 5.5" } };
        T::WizardWindowChoice ruleLine;
        ruleLine.windowId = L"{w2}";
        ruleLine.afterSessionId = L"sid-a";
        ruleLine.name = L"Research (window 2)";
        ruleLine.ownName = L"Research";
        ruleLine.detail = L"next to the newest tab";
        ruleLine.rule = true;
        T::WizardWindowChoice plainLine;
        plainLine.windowId = L"{w1}";
        plainLine.name = L"window 1";
        plainLine.detail = L"3 tabs";
        w.windows = { ruleLine, plainLine };
        w.periodMs = 7 * day;
        w.used = { T::WizardDefaultUse{ WizardStep::Folder, now + day, false }, T::WizardDefaultUse{ WizardStep::Model, now + 2 * day, true } };
        w.readToMs = now + 777;
        const T::WizardData back = T::ParseWizardPayload(T::WizardPayload(w));
        CHECK(back.prompt == w.prompt && back.webUrl == w.webUrl && back.step == WizardStep::Window && back.folder == w.folder && back.modelTarget == L"@local" &&
                  back.modelLabel == L"preset Local" && back.periodMs == 7 * day && back.readToMs == now + 777,
              "teams steps: a step's data round-trips through its watch");
        CHECK(back.models.size() == 2 && back.models[0].target.empty() && back.models[0].label == L"Default (claude-opus-5-5)" && back.models[1].target == L"claude-sonnet-5-5",
              "teams steps: with the model step's choices, in their order");
        CHECK(back.windows.size() == 2 && back.windows[0].windowId == L"{w2}" && back.windows[0].afterSessionId == L"sid-a" && back.windows[0].name == L"Research (window 2)" &&
                  back.windows[0].ownName == L"Research" && back.windows[0].detail == L"next to the newest tab" && back.windows[0].rule && back.windows[1].windowId == L"{w1}" &&
                  !back.windows[1].rule && back.windows[1].ownName.empty(),
              "teams steps: and the window step's choices, the rule's line marked");
        CHECK(back.used.size() == 2 && back.used[0].step == WizardStep::Folder && back.used[0].untilMs == now + day && !back.used[0].setNow &&
                  back.used[1].step == WizardStep::Model && back.used[1].setNow,
              "teams steps: and the defaults this post used");
        T::WizardData first;
        first.prompt = std::wstring(L"a") + L'\x1F' + L"b {not json";
        first.folders = { L"C:\\src\\a", L"D:\\b" };
        const T::WizardData firstBack = T::ParseWizardPayload(T::WizardPayload(first));
        CHECK(firstBack.step == WizardStep::Folder && firstBack.prompt == first.prompt && firstBack.folders == first.folders && firstBack.models.empty() && firstBack.periodMs == 0,
              "teams steps: a folder step keeps the prompt whole, the older form's separator included");
        const std::wstring olderForm = std::wstring{ L"words" } + L'\x1F' + L"https://teams.example/l/2" + L'\x1F' + L"C:\\a" + L'\x1F' + L"D:\\b";
        const T::WizardData olderBack = T::ParseWizardPayload(olderForm);
        CHECK(olderBack.step == WizardStep::Folder && olderBack.prompt == L"words" && olderBack.webUrl == L"https://teams.example/l/2" && olderBack.folders.size() == 2 &&
                  olderBack.folders[1] == L"D:\\b" && olderBack.readToMs == 0,
              "teams steps: a watch written before the steps reads as a folder step");
        CHECK(T::ParseWizardPayload(L"{\"a\":1}").prompt == L"{\"a\":1}" && T::ParseWizardPayload(L"{\"v\":2,\"step\":\"nonsense\"}").prompt == L"{\"v\":2,\"step\":\"nonsense\"}",
              "teams steps: words that only look like a step's data are a prompt");

        // 6. The folder and the model steps' texts, and the model step's choices.
        const std::wstring folderStep = T::WizardFolderStepHtml(w.prompt, first.folders);
        CHECK(folderStep.find(T::WizardStepHtml(w.prompt, first.folders)) == 0 && folderStep.find(L"reply 1d, 7d, 14d, 1m or 3m first") != npos,
              "teams steps: the folder step ends with how a pick is kept as the default");
        const std::vector<std::pair<std::wstring, std::wstring>> menu = { { L"Opus 5.5", L"claude-opus-5-5" }, { L"Sonnet 5.5", L"claude-sonnet-5-5" },
                                                                         { L"", L"claude-haiku-5-5" },         { L"Local", L"@local" },
                                                                         { L"again", L"CLAUDE-OPUS-5-5" },     { L"nothing", L"" } };
        const std::vector<T::WizardModelChoice> models = T::BuildWizardModelChoices(L"claude-opus-5-5", menu);
        CHECK(models.size() == 5 && models[0].target.empty() && models[0].label == L"Default (claude-opus-5-5)", "teams steps: the model step starts with the settings' model");
        CHECK(models.size() == 5 && models[1].target == L"claude-opus-5-5" && models[1].label == L"Opus 5.5" && models[3].label == L"claude-haiku-5-5" &&
                  models[4].target == L"@local" && models[4].label == L"preset Local",
              "teams steps: then the menu: a nameless model by its id, a preset marked, a target listed twice once, an empty target left out");
        CHECK(T::BuildWizardModelChoices(L"", {}).size() == 1 && T::BuildWizardModelChoices(L"", {})[0].label == L"Default (the settings' model)",
              "teams steps: with no menu and no model in the settings, the default alone");
        CHECK(T::WizardSettingsModelLabel(L"claude-opus-5-5") == L"Default (claude-opus-5-5)" && T::WizardSettingsModelLabel(L"") == L"Default (the settings' model)" &&
                  T::kWizardSettingsModelDefaultLabel == L"the settings' model",
              "teams steps: the settings' model is shown by its name of today, and kept as a default by its rule");
        std::vector<std::pair<std::wstring, std::wstring>> longMenu;
        for (int k = 0; k < 15; ++k)
        {
            longMenu.emplace_back(L"Model " + std::to_wstring(k), L"model-" + std::to_wstring(k));
        }
        CHECK(T::BuildWizardModelChoices(L"x", longMenu).size() == T::kWizardMaxChoices, "teams steps: ten choices at most (one keycap each)");
        const std::wstring modelStep = T::WizardModelStepHtml(w.prompt, w.folder, models);
        CHECK(modelStep.find(L"fix the crash") != npos && modelStep.find(L"please") == npos && modelStep.find(L"<code>C:\\src\\app</code>") != npos,
              "teams steps: the model step names the post and the folder taken");
        CHECK(modelStep.find(L"Which model?") != npos && modelStep.find(T::KeycapEmoji(1) + L" Default (claude-opus-5-5)") != npos &&
                  modelStep.find(T::KeycapEmoji(5) + L" preset Local") != npos && modelStep.find(L"/model &lt;id&gt;") != npos && modelStep.find(L"/model @name") != npos &&
                  modelStep.find(L"reply 1d, 7d, 14d, 1m or 3m first") != npos,
              "teams steps: its choices with their keycaps, how another model or a preset is typed, and the default's hint");
        CHECK(T::WizardStepHeadHtml(w.prompt, w.folder, L"Sonnet 5.5").find(L"</code> \u00B7 Sonnet 5.5") != npos, "teams steps: a later step names the model taken too");

        // 7. The window step: the windows' plan becomes the choices, the default first with its reason.
        WindowCensus one;
        one.windowId = L"{w1}";
        one.lastActive = true;
        WindowTabInfo shellTab;
        shellTab.index = 0;
        shellTab.title = L"pwsh";
        WindowTabInfo otherTab;
        otherTab.index = 1;
        otherTab.title = L"other work";
        otherTab.sessionId = L"sid-o";
        one.tabs = { shellTab, otherTab };
        WindowCensus two;
        two.windowId = L"{w2}";
        two.name = L"Research";
        WindowTabInfo importerTab;
        importerTab.index = 0;
        importerTab.title = L"importer";
        importerTab.sessionId = L"sid-a";
        WindowTabInfo olderTab;
        olderTab.index = 1;
        olderTab.title = L"older";
        olderTab.sessionId = L"sid-b";
        two.tabs = { importerTab, olderTab };
        std::unordered_map<std::wstring, Msg::NewThreadTabFacts> facts;
        facts[L"sid-o"] = Msg::NewThreadTabFacts{ L"k:other", L"", 100, 100 };
        facts[L"sid-a"] = Msg::NewThreadTabFacts{ L"k:app", L"", 300, 300 };
        facts[L"sid-b"] = Msg::NewThreadTabFacts{ L"k:app", L"", 200, 200 };
        const Msg::NewThreadWindowPlan plan = Msg::BuildNewThreadWindowPlan({ one, two }, facts, L"k:app", L"app");
        CHECK(plan.windows.size() == 2 && plan.defaultIndex == 1, "teams steps: (the plan's default is the window of the folder's newest tab)");
        const std::vector<T::WizardWindowChoice> windows = T::BuildWizardWindowChoices(plan);
        CHECK(windows.size() == 3 && windows[0].rule && windows[0].windowId == L"{w2}" && windows[0].afterSessionId == L"sid-a" && windows[0].name == L"Research (window 2)" &&
                  windows[0].ownName == L"Research",
              "teams steps: the window step's first line is the default: that window, the new tab right after the folder's newest tab");
        CHECK(windows.size() == 3 && !windows[1].rule && windows[1].windowId == L"{w1}" && windows[1].name == L"window 1" && windows[1].ownName.empty() &&
                  windows[1].afterSessionId.empty() && windows[2].windowId == L"{w2}" && windows[2].afterSessionId == L"sid-a" && !windows[2].rule,
              "teams steps: then every window in its order, each with its own anchor tab");
        CHECK(windows.size() == 3 && T::WizardWindowLine(windows[0]) == L"The default: Research (window 2) \u2014 next to \u201Cimporter\u201D, the newest tab in app",
              "teams steps: the default's line says why");
        CHECK(windows.size() == 3 && T::WizardWindowLine(windows[1]) == L"window 1 \u00B7 2 tabs \u00B7 newest: \u201Cother work\u201D",
              "teams steps: a window's line: its tabs and its newest tab");
        CHECK(windows.size() == 3 && T::WizardWindowDefaultLabel(windows[0]) == L"the window of the folder's newest open tab" && T::WizardWindowDefaultLabel(windows[1]) == L"window 1",
              "teams steps: kept as a default, the first line is the rule and any other line the window");
        const T::WizardWindowChoice byRule = plan.windows.size() == 2 ? T::WizardWindowChoiceOf(plan.windows[1], true) : T::WizardWindowChoice{};
        CHECK(byRule.rule && byRule.windowId == L"{w2}" && byRule.afterSessionId == L"sid-a" && byRule.name == L"Research (window 2)" && byRule.detail.empty(),
              "teams steps: a plan's window as the choice a default takes");
        CHECK(T::BuildWizardWindowChoices(Msg::NewThreadWindowPlan{}).empty(), "teams steps: no window answered: nothing to list");
        const std::wstring windowStep = T::WizardWindowStepHtml(w.prompt, w.folder, L"Sonnet 5.5", windows);
        CHECK(windowStep.find(L"Which window?") != npos && windowStep.find(T::KeycapEmoji(1) + L" The default: Research (window 2)") != npos &&
                  windowStep.find(T::KeycapEmoji(2) + L" window 1") != npos && windowStep.find(L"\u00B7 Sonnet 5.5") != npos &&
                  windowStep.find(L"reply 1d, 7d, 14d, 1m or 3m first") != npos,
              "teams steps: the window step's text");

        // 8. The typed replies: a window's name, `/model <id>`.
        bool ambiguous = true;
        CHECK(T::MatchWizardWindowReply(L"research", windows, ambiguous) == size_t{ 2 } && !ambiguous,
              "teams steps: a window's own name picks it (never the default's line), in any case");
        CHECK(T::MatchWizardWindowReply(L" Window 1 ", windows, ambiguous) == size_t{ 1 } && T::MatchWizardWindowReply(L"Research (window 2)", windows, ambiguous) == size_t{ 2 },
              "teams steps: so does its name in the step");
        CHECK(!T::MatchWizardWindowReply(L"2", windows, ambiguous) && !ambiguous && !T::MatchWizardWindowReply(L"somewhere", windows, ambiguous) &&
                  !T::MatchWizardWindowReply(L"  ", windows, ambiguous),
              "teams steps: a bare number and other words name no window");
        T::WizardWindowChoice workA;
        workA.name = L"Work (window 1)";
        workA.ownName = L"Work";
        T::WizardWindowChoice workB;
        workB.name = L"Work (window 2)";
        workB.ownName = L"Work";
        CHECK(!T::MatchWizardWindowReply(L"work", { workA, workB }, ambiguous) && ambiguous, "teams steps: a name two windows carry picks neither, and says so");
        CHECK(T::MatchWizardWindowReply(L"Work (window 2)", { workA, workB }, ambiguous) == size_t{ 1 } && !ambiguous, "teams steps: the name with its number still picks");
        const T::WizardModelReply typedModel = T::ParseWizardModelReply(L"/model claude-opus-5-5[1m]");
        CHECK(typedModel.command && typedModel.id == L"claude-opus-5-5[1m]" && typedModel.problem.empty(), "teams steps: /model <id> names another model");
        CHECK(T::ParseWizardModelReply(L"/MODEL  opus ").id == L"opus" && T::ParseWizardModelReply(L"/model@bot sonnet[1m]").id == L"sonnet[1m]",
              "teams steps: in any case, and addressed to a name");
        const T::WizardModelReply bareModel = T::ParseWizardModelReply(L"/model");
        const T::WizardModelReply twoWords = T::ParseWizardModelReply(L"/model two words");
        CHECK(bareModel.command && bareModel.id.empty() && !bareModel.problem.empty() && twoWords.command && twoWords.id.empty() && !twoWords.problem.empty(),
              "teams steps: /model with no id, or with one that cannot be a model id, says why");
        CHECK(!T::ParseWizardModelReply(L"/models").command && !T::ParseWizardModelReply(L"opus").command && !T::ParseWizardModelReply(L"").command,
              "teams steps: any other reply is not for the model step");
        const T::WizardModelReply typedPreset = T::ParseWizardModelReply(L"/model @Local");
        CHECK(typedPreset.command && typedPreset.preset == L"@Local" && typedPreset.id.empty() && typedPreset.problem.empty() && typedModel.preset.empty(),
              "teams steps: /model @name names a preset, which is no model id");
        CHECK(T::ParseWizardModelReply(L"/model @").preset.empty() && !T::ParseWizardModelReply(L"/model @").problem.empty() && T::ParseWizardModelReply(L"/model @a b").preset.empty(),
              "teams steps: a bare @, or two words, names no preset");
        const std::optional<T::WizardModelChoice> inMenu = T::WizardPresetInMenu(menu, L"@LOCAL");
        CHECK(inMenu && inMenu->target == L"@local" && inMenu->label == L"preset Local", "teams steps: a typed preset takes the launch menu's own target and name, in any case");
        CHECK(!T::WizardPresetInMenu(menu, L"@nope") && !T::WizardPresetInMenu(menu, L"claude-opus-5-5") && !T::WizardPresetInMenu({}, L"@local") &&
                  !T::WizardPresetInMenu(menu, L"@"),
              "teams steps: a preset the menu does not list, a model id, an empty menu and a bare @ name none");
        const std::optional<T::WizardModelChoice> nameless = T::WizardPresetInMenu({ { L"", L"@bare" } }, L"@bare");
        CHECK(nameless && nameless->label == L"preset @bare", "teams steps: a preset with no name in the menu is shown by its token");

        // 9. What a step's default does for a post: taken, or gone (it then ends and the step is asked).
        using T::WizardDefaultVerdict;
        const std::vector<std::pair<std::wstring, std::wstring>> presets = { { L"Local", L"@LOCAL" } };
        CHECK(T::ModelDefaultVerdict(T::NewSessionDefault{}, presets, now) == WizardDefaultVerdict::None, "teams steps: no default: the model step is asked");
        CHECK(T::ModelDefaultVerdict(T::NewSessionDefault{ L"", L"Default (x)", now + day }, {}, now) == WizardDefaultVerdict::Take &&
                  T::ModelDefaultVerdict(T::NewSessionDefault{ L"claude-opus-5-5", L"Opus", now + day }, {}, now) == WizardDefaultVerdict::Take,
              "teams steps: the settings' model and a model id are taken as they are");
        CHECK(T::ModelDefaultVerdict(T::NewSessionDefault{ L"@local", L"preset Local", now + day }, presets, now) == WizardDefaultVerdict::Take &&
                  T::ModelDefaultVerdict(T::NewSessionDefault{ L"@local", L"preset Local", now + day }, {}, now) == WizardDefaultVerdict::Gone,
              "teams steps: a preset must still be in the menu: one the menu lost ends its default");
        CHECK(T::ModelDefaultVerdict(T::NewSessionDefault{ L"@local", L"preset Local", now - 1 }, {}, now) == WizardDefaultVerdict::None, "teams steps: a default that ended takes nothing");
        size_t index = 99;
        CHECK(T::WindowDefaultVerdict(T::NewSessionDefault{}, plan, now, index) == WizardDefaultVerdict::None && index == 99, "teams steps: no default: the window step is asked");
        CHECK(T::WindowDefaultVerdict(T::NewSessionDefault{ L"", L"the rule", now + day }, plan, now, index) == WizardDefaultVerdict::Take && index == 1,
              "teams steps: the rule takes the window of the folder's newest tab for THIS post");
        CHECK(T::WindowDefaultVerdict(T::NewSessionDefault{ L"", L"the rule", now + day }, Msg::NewThreadWindowPlan{}, now, index) == WizardDefaultVerdict::None,
              "teams steps: the rule with no window that answered takes nothing");
        CHECK(T::WindowDefaultVerdict(T::NewSessionDefault{ L"{w1}", L"window 1", now + day }, plan, now, index) == WizardDefaultVerdict::Take && index == 0,
              "teams steps: a window the owner named is that window while it is open");
        CHECK(T::WindowDefaultVerdict(T::NewSessionDefault{ L"{gone}", L"Old", now + day }, plan, now, index) == WizardDefaultVerdict::Gone,
              "teams steps: a named window that closed ends its default");

        // 10. The "Opening…" reply names the folder, the model, the window and every default in use.
        const std::vector<T::WizardDefaultNote> notes = { T::WizardDefaultNote{ WizardStep::Folder, L"2027-01-02 14:09", false },
                                                          T::WizardDefaultNote{ WizardStep::Model, L"2027-01-08 09:00", true } };
        const std::wstring opening = T::WizardOpeningHtml(L"C:\\src\\app", L"Sonnet 5.5", L"Research (window 2)", notes);
        CHECK(opening.find(L"<i>Opening a session in</i> <code>C:\\src\\app</code> \u00B7 Sonnet 5.5 \u00B7 Research (window 2)\u2026") == 0,
              "teams steps: the opening reply names the folder, the model and the window");
        CHECK(opening.find(L"Folder: your default, until 2027-01-02 14:09") != npos && opening.find(L"Model: kept as your default until 2027-01-08 09:00") != npos &&
                  opening.find(L"/defaults") != npos,
              "teams steps: and each default in use: one that ran, one that this post's pick made, and where they are ended");
        CHECK(T::WizardOpeningHtml(L"C:\\a", L"", L"", {}) == L"<i>Opening a session in</i> <code>C:\\a</code>\u2026", "teams steps: with no default in use, the one line");

        // 11. The legend's commands (its thread is the place for what belongs to no session).
        using T::LegendCommandKind;
        CHECK(T::ParseLegendCommand(L"/defaults").kind == LegendCommandKind::Defaults && T::ParseLegendCommand(L" /Defaults ").kind == LegendCommandKind::Defaults,
              "teams legend: /defaults, in any case");
        const T::LegendCommand stopModel = T::ParseLegendCommand(L"/defaults stop model");
        const T::LegendCommand stopAll = T::ParseLegendCommand(L"/defaults stop ALL");
        CHECK(stopModel.kind == LegendCommandKind::DefaultsStop && !stopModel.all && stopModel.step == WizardStep::Model && stopAll.kind == LegendCommandKind::DefaultsStop && stopAll.all,
              "teams legend: /defaults stop names one step, or all");
        CHECK(T::ParseLegendCommand(L"/defaults stop").kind == LegendCommandKind::DefaultsUsage && T::ParseLegendCommand(L"/defaults stop everything").kind == LegendCommandKind::DefaultsUsage &&
                  T::ParseLegendCommand(L"/defaults show").kind == LegendCommandKind::DefaultsUsage,
              "teams legend: /defaults with words it does not know is answered with its usage");
        CHECK(T::ParseLegendCommand(L"/status").kind == LegendCommandKind::Status && T::ParseLegendCommand(L"/status@agentmaster").kind == LegendCommandKind::Status &&
                  T::ParseLegendCommand(L"/help").kind == LegendCommandKind::Help && T::ParseLegendCommand(L"/start").kind == LegendCommandKind::Help,
              "teams legend: /status, /help and /start");
        const T::LegendCommand otherCommand = T::ParseLegendCommand(L"/Retitle the importer");
        CHECK(otherCommand.kind == LegendCommandKind::Unknown && otherCommand.name == L"retitle", "teams legend: another command is known as one, by its name");
        CHECK(T::ParseLegendCommand(L"defaults").kind == LegendCommandKind::None && T::ParseLegendCommand(L"/").kind == LegendCommandKind::None &&
                  T::ParseLegendCommand(L"").kind == LegendCommandKind::None && T::ParseLegendCommand(L"see /defaults").kind == LegendCommandKind::None,
              "teams legend: words that start with no slash are no command");

        // 12. The answers under the legend.
        T::NewSessionDefaults running;
        T::SetNewSessionDefault(running, WizardStep::Folder, L"C:\\src\\<app>", L"C:\\src\\<app>", now, 7 * day);
        T::SetNewSessionDefault(running, WizardStep::Window, L"", L"the window of the folder's newest open tab", now, day);
        const std::function<std::wstring(int64_t)> when = [](int64_t ms) { return L"T" + std::to_wstring(ms); };
        const std::wstring report = T::DefaultsReportHtml(running, now, when);
        CHECK(report.find(L"Folder: <b>C:\\src\\&lt;app&gt;</b> until T" + std::to_wstring(now + 7 * day) + L" (7d left)") != npos,
              "teams legend: /defaults lists a running default: what it takes, until when, and how long that is");
        CHECK(report.find(L"Window: <b>the window of the folder's newest open tab</b>") != npos && report.find(L"Model:") == npos && report.find(L"/defaults stop folder") != npos,
              "teams legend: the rule in words, no line for a step with no default, and how one is ended");
        CHECK(T::DefaultsReportHtml(T::NewSessionDefaults{}, now, when).find(L"None runs") != npos, "teams legend: with no default the report says that every step is asked");
        const std::wstring laterReport = T::DefaultsReportHtml(running, now + 2 * day, when);
        CHECK(laterReport.find(L"Folder:") != npos && laterReport.find(L"Window:") == npos && laterReport.find(L"(5d left)") != npos, "teams legend: a default that ended is not listed");
        CHECK(T::DefaultsReportHtml(running, now, {}).find(L"Folder:") != npos, "teams legend: a caller with no clock word still lists them");
        CHECK(T::DefaultsUsageHtml().find(L"/defaults stop all") != npos && T::LegendHelpHtml().find(L"/status") != npos && T::LegendHelpHtml().find(L"/defaults") != npos,
              "teams legend: the usage line and the help name the commands");
        CHECK(T::InboundOffLegendHtml().find(L"teamsInbound") != npos, "teams legend: a command written while words from Teams are off has its own answer");

        // 13. A search answer takes number emoji; the legend post says so, and names its own commands.
        CHECK(T::SearchAnswerPayload(L"123-4") == L"search:123-4" && T::IsSearchAnswerPayload(L"search:123-4") && !T::IsSearchAnswerPayload(T::WizardPayload(w)) &&
                  !T::IsSearchAnswerPayload(L"") && !T::IsSearchAnswerPayload(L"sear"),
              "teams steps: a search answer's watch is told from a step's by its payload");
        T::SearchListing listed;
        listed.sessionId = L"aaaaaaaa-1111";
        CHECK(T::SearchAnswerHtml(L"One fits.", { listed }, now).find(L"react with its number, " + T::KeycapEmoji(1) + L" to " + T::KeycapEmoji(10)) != npos &&
                  !T::SearchOldAnswerHtml().empty() && T::kSearchAnswerWatchMs == 6LL * 3'600'000,
              "teams steps: the answer says that a number emoji picks; an older answer has its own words");
        bool stepRow = false;
        bool searchRow = false;
        for (const T::LegendRow& legendRow : T::LegendRows())
        {
            stepRow = stepRow || legendRow.on == L"a step under your new post";
            searchRow = searchRow || legendRow.on == L"a search answer";
        }
        CHECK(stepRow && searchRow && T::BuildLegendHtml({}, L"").find(L"/defaults") != npos, "teams steps: the legend names both, and its own commands");
        CHECK(T::ActionForReaction(T::MessageKind::Step, T::KeycapEmoji(1)).action == T::Action::Pick && T::ActionForReaction(T::MessageKind::Step, T::KeycapEmoji(10)).pick == 10 &&
                  T::ActionForReaction(T::MessageKind::Step, T::kEmojiYes).action == T::Action::None,
              "teams steps: on a step and on a search answer only a number acts");
    }

    /// <summary>A prompt for the queue tests.</summary>
    /// <param name="id">Its id.</param>
    /// <param name="text">Its words.</param>
    /// <param name="status">Its status.</param>
    /// <param name="source">Its remote source ("" = the runner's own).</param>
    /// <returns>The prompt.</returns>
    /// <exception cref="std::bad_alloc">If the prompt cannot be allocated.</exception>
    QueuedPrompt QueueEntry(const std::wstring& id, const std::wstring& text, PromptStatus status, const std::wstring& source)
    {
        QueuedPrompt q;
        q.id = id;
        q.text = text;
        q.status = status;
        q.remoteSource = source;
        return q;
    }

    /// <summary>
    /// Pins a reply that waits in the queue (TEAMS_CHANNEL.md §15.9; M15): the edit mark Graph gives a message, what a
    /// look at the owner's waiting reply changes (kept, new words, a refused command, out of the queue), the queue's
    /// three changes (new words, taken out, moved first), `/queue`'s list, and the new emoji and their actions (⚡ ⏫ on
    /// a waiting reply, ▶️ on a hold's notice, 🔁 ✋ on a card).
    /// </summary>
    void TestTeamsWaitingReply()
    {
        constexpr auto npos = std::wstring::npos;
        using T::Action;
        using T::MessageKind;
        using T::WaitingReplyVerdict;

        // 1. Graph's edit mark: lastEditedDateTime is read, and its absence is "never edited".
        const auto edited = json::Parse(L"{\"id\":\"7\",\"createdDateTime\":\"2026-11-18T11:42:29.199Z\",\"lastEditedDateTime\":\"2026-11-18T11:43:29.199Z\",\"body\":{\"contentType\":\"html\",\"content\":\"<p>x</p>\"}}");
        const auto plain = json::Parse(L"{\"id\":\"8\",\"createdDateTime\":\"2026-11-18T11:42:29.199Z\",\"lastEditedDateTime\":null,\"body\":{\"contentType\":\"html\",\"content\":\"<p>x</p>\"}}");
        CHECK(edited && T::ParseInboundMessage(*edited).editedMs == T::ParseInboundMessage(*edited).createdMs + 60'000, "teams queue: a message's edit time is read");
        CHECK(plain && T::ParseInboundMessage(*plain).editedMs == 0, "teams queue: a message that was never edited has none");

        // 2. A look at the owner's waiting reply.
        T::InboundMessage reply;
        reply.text = L"fix the build and the tests";
        CHECK(T::DecideWaitingReply(L"fix the build", reply).verdict == WaitingReplyVerdict::Keep, "teams queue: a reply that Graph does not mark as edited is kept, whatever its body reads as");
        reply.editedMs = 1'800'000'000'000LL;
        const T::WaitingReplyDecision newWords = T::DecideWaitingReply(L"fix the build", reply);
        CHECK(newWords.verdict == WaitingReplyVerdict::Replace && newWords.text == L"fix the build and the tests", "teams queue: an edited reply gives its prompt the new words");
        CHECK(T::DecideWaitingReply(L"fix the build and the tests", reply).verdict == WaitingReplyVerdict::Keep, "teams queue: an edit that was taken already changes nothing");
        reply.text = L"  \n ";
        CHECK(T::DecideWaitingReply(L"fix the build", reply).verdict == WaitingReplyVerdict::Keep, "teams queue: an edit that left no words keeps the prompt");
        reply.text = L"/steer now";
        const T::WaitingReplyDecision intoCommand = T::DecideWaitingReply(L"fix the build", reply);
        CHECK(intoCommand.verdict == WaitingReplyVerdict::Refuse && !intoCommand.refusalHtml.empty() && intoCommand.text.empty(),
              "teams queue: an edit into one of Agentmaster's commands is refused, and the prompt keeps its words");
        reply.text = L"/exit";
        CHECK(T::DecideWaitingReply(L"fix the build", reply).verdict == WaitingReplyVerdict::Refuse, "teams queue: an edit into a command that is refused when typed is refused too");
        reply.deleted = true;
        CHECK(T::DecideWaitingReply(L"fix the build", reply).verdict == WaitingReplyVerdict::Remove, "teams queue: a deleted reply takes its prompt out");

        // 3. The queue's three changes act on a prompt that still WAITS, never on one that was sent.
        std::vector<QueuedPrompt> queue = { QueueEntry(L"s", L"sent already", PromptStatus::Sent, L"teams:1"), QueueEntry(L"a", L"first", PromptStatus::Pending, L"teams:2"),
                                            QueueEntry(L"b", L"second", PromptStatus::Pending, L"telegram:3"), QueueEntry(L"c", L"third", PromptStatus::Pending, L"") };
        CHECK(T::MoveWaitingPromptFirst(queue, L"c") && queue.size() == 4 && queue[0].id == L"s" && queue[1].id == L"c" && queue[2].id == L"a" && queue[3].id == L"b",
              "teams queue: a waiting prompt moves to the first waiting place, behind what was sent");
        CHECK(T::MoveWaitingPromptFirst(queue, L"c") && queue[1].id == L"c" && !T::MoveWaitingPromptFirst(queue, L"s") && !T::MoveWaitingPromptFirst(queue, L"nope"),
              "teams queue: a prompt that is first stays first; a sent or an unknown one does not move");
        CHECK(T::ReplaceWaitingPromptText(queue, L"a", L"first, with more\nwords") && queue[2].text == L"first, with more\nwords" && queue[2].label == L"first, with more" &&
                  !T::ReplaceWaitingPromptText(queue, L"s", L"x") && queue[0].text == L"sent already",
              "teams queue: a waiting prompt takes new words and a new label; a sent one keeps its own");
        const std::optional<std::wstring> taken = T::TakeWaitingPrompt(queue, L"b");
        CHECK(taken && *taken == L"second" && queue.size() == 3 && !T::TakeWaitingPrompt(queue, L"b") && !T::TakeWaitingPrompt(queue, L"s") && queue.size() == 3,
              "teams queue: a waiting prompt is taken out with its words, once; a sent one is not");

        // 4. /queue: the prompts that wait, in order, with where each came from.
        SessionInfo s;
        s.queue = { QueueEntry(L"s", L"sent already", PromptStatus::Sent, L"teams:1"), QueueEntry(L"a", L"fix <the> build\nnow", PromptStatus::Pending, L"teams:2"),
                    QueueEntry(L"b", L"deploy", PromptStatus::Pending, L"telegram:3"), QueueEntry(L"c", L"the plan's step", PromptStatus::Held, L"") };
        const std::wstring list = T::QueueListHtml(s);
        CHECK(list.find(L"<b>Queue</b>: 3 prompts wait") != npos && list.find(L"sent already") == npos, "teams queue: /queue counts and lists what waits, not what was sent");
        CHECK(list.find(L"<b>1.</b> fix &lt;the&gt; build \u00B7 <i>from Teams</i>") != npos && list.find(L"<b>2.</b> deploy \u00B7 <i>from Telegram</i>") != npos &&
                  list.find(L"<b>3.</b> the plan's step \u00B7 <i>the runner's own</i>") != npos,
              "teams queue: each line is the prompt's first line, escaped, and where it came from");
        CHECK(list.find(std::wstring{ T::kEmojiSendNow } + L" sends it now") != npos && list.find(std::wstring{ T::kEmojiMoveFirst } + L" moves it first") != npos,
              "teams queue: the list says what a waiting reply's emoji do");
        SessionInfo one;
        one.queue = { QueueEntry(L"a", L"only", PromptStatus::Pending, L"teams:2") };
        CHECK(T::QueueListHtml(one).find(L"1 prompt waits") != npos && T::QueueListHtml(SessionInfo{}).find(L"Nothing waits") != npos, "teams queue: one prompt, and none");
        SessionInfo many;
        for (size_t k = 0; k < T::kQueueListMax + 4; ++k)
        {
            many.queue.push_back(QueueEntry(L"p" + std::to_wstring(k), L"prompt " + std::to_wstring(k), PromptStatus::Pending, L""));
        }
        CHECK(T::QueueListHtml(many).find(L"and 4 more") != npos && T::QueueListHtml(many).find(L"<b>" + std::to_wstring(T::kQueueListMax + 1) + L".</b>") == npos,
              "teams queue: past its cap the list counts the rest");
        CHECK(!T::WaitingReplyEditedHtml().empty() && !T::WaitingReplyDeletedHtml().empty() && T::MovedFirstHtml(true) != T::MovedFirstHtml(false) && T::kTeamsSourcePrefix == L"teams:",
              "teams queue: the answers have their words, and a prompt from Teams its source prefix");

        // 5. The new emoji act only where the legend says, and each has its word.
        const auto act = [](MessageKind kind, std::wstring_view emoji) { return T::ActionForReaction(kind, emoji).action; };
        CHECK(act(MessageKind::QueuedPrompt, T::kEmojiSendNow) == Action::SendNow && act(MessageKind::QueuedPrompt, T::kEmojiMoveFirst) == Action::MoveFirst &&
                  act(MessageKind::QueuedPrompt, T::kEmojiNo) == Action::No && act(MessageKind::QueuedPrompt, T::kEmojiYes) == Action::None,
              "teams queue: on a waiting reply the bolt sends now, the double arrow moves first, the cross takes out");
        CHECK(act(MessageKind::Hold, T::kEmojiStart) == Action::Start && act(MessageKind::Hold, T::kEmojiYes) == Action::None && act(MessageKind::SessionCard, T::kEmojiStart) == Action::None,
              "teams queue: the play emoji starts a held tab from its notice, and nowhere else");
        CHECK(act(MessageKind::SessionCard, T::kEmojiRestartNow) == Action::RestartNow && act(MessageKind::SessionCard, T::kEmojiStopRestart) == Action::StopRestart &&
                  act(MessageKind::SessionCard, T::kEmojiRestart) == Action::Restart && act(MessageKind::QueuedPrompt, T::kEmojiRestartNow) == Action::None &&
                  act(MessageKind::SessionCard, T::kEmojiSendNow) == Action::None,
              "teams queue: on a card the repeat emoji runs the planned restart now and the hand stops it; neither is the restart that asks first");
        CHECK(std::wstring{ T::ActionWord(Action::SendNow) } == L"sendnow" && std::wstring{ T::ActionWord(Action::MoveFirst) } == L"movefirst" &&
                  std::wstring{ T::ActionWord(Action::Start) } == L"start" && std::wstring{ T::ActionWord(Action::RestartNow) } == L"restartnow" &&
                  std::wstring{ T::ActionWord(Action::StopRestart) } == L"stoprestart",
              "teams queue: each new action has its word");
        CHECK(std::wstring{ T::MessageKindWord(MessageKind::Hold) } == L"hold" && T::MessageKindFromWord(L"hold") == MessageKind::Hold, "teams queue: a hold's notice is a kind of its own in the state");
        bool sendNowRow = false;
        bool moveFirstRow = false;
        bool startRow = false;
        bool restartNowRow = false;
        bool stopRestartRow = false;
        for (const T::LegendRow& row : T::LegendRows())
        {
            sendNowRow = sendNowRow || T::SameEmoji(row.emoji, T::kEmojiSendNow);
            moveFirstRow = moveFirstRow || T::SameEmoji(row.emoji, T::kEmojiMoveFirst);
            startRow = startRow || T::SameEmoji(row.emoji, T::kEmojiStart);
            restartNowRow = restartNowRow || T::SameEmoji(row.emoji, T::kEmojiRestartNow);
            stopRestartRow = stopRestartRow || T::SameEmoji(row.emoji, T::kEmojiStopRestart);
        }
        CHECK(sendNowRow && moveFirstRow && startRow && restartNowRow && stopRestartRow, "teams queue: the legend post lists every new emoji");
    }

    /// <summary>
    /// Pins section 28 (TEAMS_CHANNEL.md §15.12; M15, part 2): the conversation hold's notice and which notices are due,
    /// the automatic restart's plan on the card and the answers to its two emoji, the session's note on the card (its
    /// cut, its place in the facts, a first prompt still found under it), and the texts of /retitle, /note and /btw
    /// with the confirm payload of a side question.
    /// </summary>
    void TestTeamsHoldRestartNoteBtw()
    {
        constexpr auto npos = std::wstring::npos;
        const std::wstring a = L"11111111-aaaa-bbbb-cccc-000000000001";
        const std::wstring b = L"11111111-aaaa-bbbb-cccc-000000000002";

        // 1. The hold's notice: which claude runs the conversation (escaped), and the emoji that starts the tab.
        ConversationHoldFile held;
        held.gatePid = 4242;
        held.holderPid = 30120;
        held.holderStart = L"06:37:58";
        held.holderCwd = L"K:\\a<b\\repo";
        const std::wstring notice = T::HoldNoticeHtml(held);
        CHECK(notice.find(L"pid 30120, started 06:37:58, in <code>K:\\a&lt;b\\repo</code>") != npos && notice.find(std::wstring{ T::kEmojiStart } + L" on this message") != npos,
              "teams hold: the notice names the claude that runs the conversation, escaped, and the emoji that starts the tab");
        ConversationHoldFile bare;
        bare.gatePid = 1;
        bare.holderPid = 7;
        CHECK(T::HoldNoticeHtml(bare).find(L"pid 7. Two agents") != npos, "teams hold: a holder with no start and no folder is named by its process alone");
        CHECK(T::SignOf(T::PlainTextFromTeamsHtml(T::SignedPostHtml(notice))) == T::kSignAgentmaster, "teams hold: the notice is posted under Agentmaster's own sign");
        CHECK(T::HoldWatchPayload(4242) == L"4242" && T::HoldGatePidFromPayload(L"4242") == 4242u && T::HoldGatePidFromPayload(L"") == 0u && T::HoldGatePidFromPayload(L"42x") == 0u &&
                  T::HoldGatePidFromPayload(L"99999999999") == 0u && T::HoldGatePidFromPayload(L"4294967295") == 4294967295u,
              "teams hold: the watch's payload is the gate's process, and only a process id reads back");

        // 2. Which notices are due: ONE per waiting gate.
        const auto holdWatch = [](const std::wstring& messageId, const std::wstring& sessionId, uint32_t gatePid) {
            T::Watched w;
            w.messageId = messageId;
            w.kind = T::MessageKind::Hold;
            w.sessionId = sessionId;
            w.payload = T::HoldWatchPayload(gatePid);
            return w;
        };
        std::map<std::wstring, uint32_t> waiting;
        waiting[a] = 100;
        waiting[b] = 200;
        std::vector<T::Watched> watched;
        std::map<std::wstring, T::HoldNoticed> noticed;
        const std::vector<std::wstring> onlyA{ a };
        const std::vector<std::wstring> onlyB{ b };
        T::HoldNoticePlan plan = T::PlanHoldNotices(waiting, watched, noticed, { a }, 1000);
        CHECK(plan.post == onlyA && plan.endWatches.empty() && plan.forget.empty(), "teams hold: a new hold of a session with a thread is told; one without a thread waits for its thread");
        noticed[a] = T::HoldNoticed{ 100, 0 };
        plan = T::PlanHoldNotices(waiting, watched, noticed, { a }, 2000);
        CHECK(plan.post.empty() && plan.forget.empty(), "teams hold: a notice that is on its way is not queued a second time");
        watched.push_back(holdWatch(L"m1", a, 100));
        plan = T::PlanHoldNotices(waiting, watched, noticed, { a, b }, 3000);
        CHECK(plan.post == onlyB && plan.endWatches.empty() && plan.forget.empty(), "teams hold: a watched notice is its gate's one notice; the other session has its thread now and is told");
        plan = T::PlanHoldNotices(waiting, watched, {}, { a }, 4000);
        CHECK(plan.post.empty() && plan.endWatches.empty(), "teams hold: after a restart the watch alone keeps the notice from a second post");
        noticed.clear();
        noticed[b] = T::HoldNoticed{ 200, 10'000 };
        plan = T::PlanHoldNotices(waiting, watched, noticed, { a, b }, 9'999);
        CHECK(plan.post.empty(), "teams hold: a notice whose post was refused waits for its retry time");
        plan = T::PlanHoldNotices(waiting, watched, noticed, { a, b }, 10'000);
        CHECK(plan.post == onlyB, "teams hold: and is tried again once that time has come");
        const std::vector<std::wstring> onlyM1{ L"m1" };
        waiting.erase(a);
        noticed.clear();
        noticed[a] = T::HoldNoticed{ 100, 0 };
        plan = T::PlanHoldNotices(waiting, watched, noticed, { b }, 11'000);
        CHECK(plan.endWatches == onlyM1 && plan.forget == onlyA && plan.post == onlyB, "teams hold: a hold that ended ends its watch and is forgotten");
        waiting[a] = 300;
        plan = T::PlanHoldNotices(waiting, watched, noticed, { a }, 12'000);
        CHECK(plan.post == onlyA && plan.endWatches == onlyM1 && plan.forget == onlyA,
              "teams hold: another gate of the same conversation is a new hold - told again, and the old notice is watched no longer");
        T::Watched confirm;
        confirm.messageId = L"c1";
        confirm.kind = T::MessageKind::Confirm;
        confirm.sessionId = b;
        confirm.payload = L"200";
        plan = T::PlanHoldNotices({}, { confirm }, {}, {}, 13'000);
        CHECK(plan.endWatches.empty() && plan.post.empty() && plan.forget.empty(), "teams hold: the hold's look ends no watch of another kind");
        CHECK(T::HoldStartAnswerHtml(Msg::HoldStartAnywayResult::Started).find(T::kEmojiStart) == 0 &&
                  T::HoldStartAnswerHtml(Msg::HoldStartAnywayResult::NotWaiting).find(L"not waiting any more") != npos &&
                  T::HoldStartAnswerHtml(Msg::HoldStartAnywayResult::Failed).find(L"could not be told to start") != npos,
              "teams hold: the start's three answers");
        CHECK(T::EnterKeyHeldHtml().find(std::wstring{ T::kEmojiStart } + L" on the notice") != npos, "teams hold: the raw Enter's refusal at a waiting gate points to the notice's emoji");

        // 3. The automatic restart's plan on the card: the Telegram card's own line, and a key that is the plan's facts.
        const int64_t now = 1'800'000'000'000LL;
        SessionInfo errored = MakeSession(a, SessionState::Error);
        errored.live = true;
        errored.started = true;
        CHECK(T::CardRestartPlanKey(errored).empty() && T::CardFactsFromSession(errored, L"", now).restartPlanHtml.empty(), "teams restart: an error with no plan shows no plan");
        errored.autoRestartDueUnixMs = now + 4 * 60'000;
        errored.autoRestartTry = 2;
        errored.autoRestartSeriesEndUnixMs = now + 6 * 3'600'000LL;
        const T::CardFacts planned = T::CardFactsFromSession(errored, L"", now);
        CHECK(!planned.restartPlanHtml.empty() && planned.restartPlanHtml == Msg::CardAutoRestartLine(errored, now) && planned.buttons.autoRestartPlanned,
              "teams restart: the card's line is the Telegram card's line for the same plan");
        CHECK(T::BuildCardHtml(planned).find(L"</b><br>" + planned.restartPlanHtml + L"<br>") != npos, "teams restart: the plan stands right under the title");
        CHECK(planned.restartPlanKey == L"restart at " + std::to_wstring((now + 4 * 60'000) / 60'000) + L" try 2 until " + std::to_wstring((now + 6 * 3'600'000LL) / 60'000),
              "teams restart: the key is what is planned, its minute, its try and the minute the series ends");
        const std::wstring plannedLegend = T::CardLegendLine(planned.buttons);
        CHECK(plannedLegend.find(std::wstring{ T::kEmojiRestartNow } + L" restart now") != npos && plannedLegend.find(std::wstring{ T::kEmojiStopRestart } + L" stop the plan") != npos,
              "teams restart: the card's legend line names the plan's two emoji");
        const T::CardFacts noPlan = T::CardFactsFromSession(MakeSession(a, SessionState::Error), L"", now);
        CHECK(T::CardLegendLine(noPlan.buttons).find(T::kEmojiRestartNow) == npos, "teams restart: with no plan they are not named");
        const uint64_t plannedHash = T::CardFactsHash(planned);
        // The same plan on another day: the line is drawn with a date, the key and the hash stay.
        const T::CardFacts otherDay = T::CardFactsFromSession(errored, L"", now - 3 * 86'400'000LL);
        CHECK(otherDay.restartPlanHtml != planned.restartPlanHtml && otherDay.restartPlanKey == planned.restartPlanKey, "teams restart: the same plan drawn on another day has the same key");
        SessionInfo nextTry = errored;
        nextTry.autoRestartTry = 3;
        nextTry.autoRestartDueUnixMs = now + 8 * 60'000;
        CHECK(T::CardFactsHash(T::CardFactsFromSession(nextTry, L"", now)) != plannedHash, "teams restart: the next try is a changed fact of the card");
        SessionInfo inPlace = errored;
        inPlace.autoRestartInPlace = true;
        CHECK(T::CardRestartPlanKey(inPlace).rfind(L"continue at ", 0) == 0 && T::CardLegendLine(Msg::CardButtonFactsFor(inPlace)).find(L" continue now") != npos,
              "teams restart: a try that continues the session in place says so, on the line's key and on the legend line");
        SessionInfo heldPlan = errored;
        heldPlan.autoRestartHold = L"you are typing in its input box";
        CHECK(T::CardRestartPlanKey(heldPlan) == L"hold you are typing in its input box try 2" && T::CardFactsFromSession(heldPlan, L"", now).restartPlanHtml.find(L"waits") != npos,
              "teams restart: a hold shows its reason, and is a fact of its own");
        SessionInfo closedError = errored;
        closedError.live = false;
        CHECK(T::CardRestartPlanKey(closedError).empty(), "teams restart: a closed session has no plan");
        T::CardFacts plain;
        plain.title = L"t";
        const uint64_t plainHash = T::CardFactsHash(plain);
        T::CardFacts withPlanKey = plain;
        withPlanKey.restartPlanKey = L"restart at 1 try 1 until 0";
        T::CardFacts withPlanLineOnly = plain;
        withPlanLineOnly.restartPlanHtml = L"drawn differently";
        CHECK(T::CardFactsHash(withPlanKey) != plainHash && T::CardFactsHash(withPlanLineOnly) == plainHash, "teams restart: the key is the fact; the line alone is how it is drawn");
        CHECK(T::AutoRestartAnswerHtml(Msg::AutoRestartControlResult::Restarting) == Msg::TgEscapeHtml(std::wstring{ Msg::AutoRestartControlToast(Msg::AutoRestartControlResult::Restarting) }) &&
                  T::AutoRestartAnswerHtml(Msg::AutoRestartControlResult::NothingPlanned).find(L"Nothing to do") != npos &&
                  T::AutoRestartAnswerHtml(Msg::AutoRestartControlResult::Stopped) != T::AutoRestartAnswerHtml(Msg::AutoRestartControlResult::Failed),
              "teams restart: the answers are the window's own words");

        // 4. The session's note on the card.
        CHECK(T::CardNoteShown(L"").text.empty() && !T::CardNoteShown(L"").cut && T::CardNoteShown(L"one\ntwo").text == L"one\ntwo" && !T::CardNoteShown(L"one\ntwo").cut,
              "teams note: a short note is shown whole");
        std::wstring manyLines;
        for (size_t k = 1; k <= T::kCardNoteShownLines + 2; ++k)
        {
            manyLines += (k > 1 ? L"\n" : L"") + std::wstring{ L"line " } + std::to_wstring(k);
        }
        const T::CardNotePart firstLines = T::CardNoteShown(manyLines);
        CHECK(firstLines.cut && firstLines.text.find(L"line " + std::to_wstring(T::kCardNoteShownLines)) != npos && firstLines.text.find(L"line " + std::to_wstring(T::kCardNoteShownLines + 1)) == npos &&
                  firstLines.text.back() != L'\n',
              "teams note: a note of many lines shows its first lines");
        const T::CardNotePart longNote = T::CardNoteShown(std::wstring(T::kCardNoteShownChars + 40, L'x'));
        CHECK(longNote.cut && longNote.text.size() == T::kCardNoteShownChars, "teams note: a long note shows its start");
        // A surrogate pair across the cut: the whole pair stays out.
        const T::CardNotePart pairCut = T::CardNoteShown(std::wstring(T::kCardNoteShownChars - 1, L'x') + L"\U0001F44C" + L"tail");
        CHECK(pairCut.cut && pairCut.text.size() == T::kCardNoteShownChars - 1, "teams note: the cut never splits a surrogate pair");
        CHECK(T::TextLinesHtml(L"a<b\r\nc & d") == L"a&lt;b<br>c &amp; d", "teams note: a text of several lines is escaped, and its line breaks are kept as breaks");
        T::CardFacts noted = plain;
        noted.note = L"wait for <review>\nthen merge";
        const std::wstring notedCard = T::BuildCardHtml(noted);
        CHECK(notedCard.find(L"</b><br>" + std::wstring{ T::kCardNoteLead } + L"<i>wait for &lt;review&gt;<br>then merge</i><br><i>Runner ") != npos,
              "teams note: the note stands under the title, escaped, with its own line breaks, above the runner line");
        CHECK(T::BuildCardHtml(plain).find(T::kCardNoteLead) == npos, "teams note: a session with no note shows no note line");
        T::CardFacts cutNoted = plain;
        cutNoted.note = std::wstring(T::kCardNoteShownChars + 1, L'y');
        CHECK(T::BuildCardHtml(cutNoted).find(std::wstring(T::kCardNoteShownChars, L'y') + std::wstring{ T::kCardNoteCut }) != npos, "teams note: a cut note says that /note shows all of it");
        T::CardFacts otherNote = noted;
        otherNote.note = L"wait for <review>\nthen merge it";
        T::CardFacts longTail = cutNoted;
        longTail.note += L"more that the card does not show";
        CHECK(T::CardFactsHash(noted) != plainHash && T::CardFactsHash(otherNote) != T::CardFactsHash(noted) && T::CardFactsHash(longTail) == T::CardFactsHash(cutNoted),
              "teams note: the shown part of the note is a fact of the card; what the card does not show is not");
        // A first prompt is still found on a card that shows a note - also when the note holds the prompt's lead.
        T::CardFacts both = plain;
        both.buttons = Msg::CardButtonFacts{};
        both.footer = L"Agentmaster \u00B7 pc \u00B7 0a1b2c3d \u00B7 11111111";
        both.firstPrompt = L"fix the build";
        both.note = std::wstring{ T::kCardFirstPromptLead } + L"not a prompt";
        const std::wstring bothText = T::PlainTextFromTeamsHtml(T::BuildCardHtml(both));
        CHECK(T::CardFirstPromptOf(bothText) == L"fix the build", "teams note: under a note the first prompt is taken from its own line, never from the note");
        both.firstPrompt.clear();
        CHECK(T::CardFirstPromptOf(T::PlainTextFromTeamsHtml(T::BuildCardHtml(both))).empty(), "teams note: a note that holds the prompt's lead is no first prompt");
        both.note.clear();
        both.firstPrompt = L"fix the build";
        CHECK(T::CardFirstPromptOf(T::PlainTextFromTeamsHtml(T::BuildCardHtml(both))) == L"fix the build", "teams note: a card with no note gives its first prompt as before");

        // 5. /note's texts.
        CHECK(T::NoteShowTeamsHtml(L"", 0, now).find(L"No note.") != npos && T::NoteShowTeamsHtml(L"a<b\nc", 0, now).find(L"<b>Note</b><br>a&lt;b<br>c") != npos &&
                  T::NoteShowTeamsHtml(L"x", now, now).find(L"edited " + Msg::TgClockText(now, now)) != npos,
              "teams note: /note shows the whole note, escaped, with when it was written - or how to write one");
        CHECK(T::NoteWrittenTeamsHtml(Msg::NoteCommandKind::Set, false).find(L"Note written") != npos && T::NoteWrittenTeamsHtml(Msg::NoteCommandKind::Append, false).find(L"Line added") != npos &&
                  T::NoteWrittenTeamsHtml(Msg::NoteCommandKind::Remove, false).find(L"Note removed") != npos &&
                  T::NoteWrittenTeamsHtml(Msg::NoteCommandKind::Set, true).find(std::to_wstring(kMaxSessionNoteLength)) != npos &&
                  T::NoteWrittenTeamsHtml(Msg::NoteCommandKind::Set, false).find(std::to_wstring(kMaxSessionNoteLength)) == npos,
              "teams note: what /note did, and that a note was cut at the cap");
        CHECK(T::NoteUsageTeamsHtml().find(L"/note +") != npos && T::NoteNothingToRemoveTeamsHtml().find(L"no note") != npos, "teams note: the usage, and nothing to remove");

        // 6. /retitle's texts.
        CHECK(T::RetitleDoneHtml(L"old <one>", L"new\ntitle").find(L"New title: <b>new title</b> (it was old &lt;one&gt;)") != npos && T::RetitleDoneHtml(L"", L"n").find(L"it was") == npos,
              "teams retitle: the new title on one line, and the one it replaced");
        const std::wstring kept = T::RetitleKeptTeamsHtml(L"the model answered the title it already has", L"a <b> title");
        CHECK(kept.find(L"<b>Title kept:</b> the model answered the title it already has.") != npos && kept.find(L"a &lt;b&gt; title") != npos && kept.find(L"/rename") == npos,
              "teams retitle: why the title was kept and the AI's answer, with no command a Teams thread does not have");
        CHECK(T::RetitleKeptTeamsHtml(L"It failed.", L"").find(L"It failed.<br>") != npos && T::RetitleKeptTeamsHtml(L"", L"").find(L"it could not be done.") != npos,
              "teams retitle: a reason that ends its sentence gets no second period; no reason says so");
        CHECK(T::RetitleNotClaudeTeamsHtml().find(L"Codex") != npos, "teams retitle: a Codex session is refused");

        // 7. /btw's texts and its confirm.
        CHECK(T::BtwUsageTeamsHtml(0).find(L"btw thread is empty") != npos && T::BtwUsageTeamsHtml(1).find(L"holds 1 exchange:") != npos && T::BtwUsageTeamsHtml(3).find(L"holds 3 exchanges:") != npos,
              "teams btw: the usage says how long the session's btw thread is");
        const std::wstring answer = T::BtwAnswerHtml(L"why did <it> fail?\nsecond line", L"Because **x** broke.", L"", now, 2, L"in the session \u00B7 8 s", false);
        CHECK(T::SignOf(T::PlainTextFromTeamsHtml(answer)) == T::kSignClaude && answer.find(L"<b>/btw</b> \u00B7 " + Msg::TgClockText(now, now) + L" \u00B7 #2") != npos,
              "teams btw: the answer is Claude's words under Claude's sign, with its time and its number in the thread");
        CHECK(answer.find(L"why did &lt;it&gt; fail?") != npos && answer.find(L"second line") == npos && answer.find(L"<b>x</b>") != npos && answer.find(L"<i>in the session \u00B7 8 s</i>") != npos,
              "teams btw: it quotes the question's first line, draws Claude's Markdown, and ends with how it was answered");
        const std::wstring first = T::BtwAnswerHtml(L"q", L"a", L"another model answered", 0, 1, L"a headless fork", true);
        CHECK(first.find(L"#1") == npos && first.find(L"another model answered") != npos && first.find(L"not kept in the btw thread") != npos,
              "teams btw: the first exchange has no number; a fallback's notice and a placeholder are said");
        const std::wstring cutAnswer = T::BtwAnswerHtml(L"q", std::wstring(T::kBtwAnswerMaxChars + 10, L'z'), L"", 0, 1, L"f", false);
        CHECK(cutAnswer.find(L"(cut: the answer was " + std::to_wstring(T::kBtwAnswerMaxChars + 10) + L" characters)") != npos && cutAnswer.find(std::wstring(T::kBtwAnswerMaxChars + 1, L'z')) == npos,
              "teams btw: a runaway answer is cut, with its full size");
        CHECK(T::BtwFailedTeamsHtml(L"").find(L"no reason given.") != npos && T::BtwFailedTeamsHtml(L"a <b>").find(L"a &lt;b&gt;.") != npos && T::BtwNotClaudeTeamsHtml().find(L"Codex") != npos &&
                  !T::BtwNoConversationTeamsHtml().empty() && !T::BtwTooManyTeamsHtml().empty(),
              "teams btw: the refusals have their words");
        CHECK(T::BtwColdCacheConfirmHtml(2 * 3'600'000LL, 548'100).find(L"(~548.1k tokens)") != npos && T::BtwColdCacheConfirmHtml(2 * 3'600'000LL, 0).find(L"tokens)") == npos &&
                  T::BtwColdCacheConfirmHtml(2 * 3'600'000LL, 0).find(std::wstring{ T::kEmojiYes } + L" within 60 s") != npos,
              "teams btw: the cost question names the conversation's size when it is known, and the emoji that asks anyway");
        const std::optional<T::BtwConfirm> confirmBack = T::ParseBtwConfirmPayload(T::BtwConfirmPayload(L"1700", L"why\x1F did it fail?\nline two"));
        CHECK(confirmBack && confirmBack->replyId == L"1700" && confirmBack->question == L"why\x1F did it fail?\nline two", "teams btw: the confirm's payload carries the asking reply and the whole question");
        CHECK(!T::ParseBtwConfirmPayload(L"restart") && !T::ParseBtwConfirmPayload(L"park") && !T::ParseBtwConfirmPayload(L"btw") && !T::ParseBtwConfirmPayload(L"") &&
                  !T::ParseBtwConfirmPayload(T::BtwConfirmPayload(L"9", L"")) && T::ConfirmActionFromWord(T::BtwConfirmPayload(L"9", L"q")) == T::Action::None,
              "teams btw: a confirmed action's word is no side question, and a side question is no confirmed action");
        const Msg::BtwMessage clearForm = Msg::ParseBtwMessage(L"/clear btw", false);
        const Msg::BtwMessage wordsForm = Msg::ParseBtwMessage(L"btw why did it fail", false);
        const Msg::BtwMessage askForm = Msg::ParseBtwMessage(L"/btw why did it fail", false);
        CHECK(clearForm.verb == Msg::BtwVerb::Clear && wordsForm.verb == Msg::BtwVerb::None && askForm.verb == Msg::BtwVerb::Ask && askForm.question == L"why did it fail",
              "teams btw: '/clear btw' is the btw thread's, the words 'btw ...' stay a prompt, and /btw asks");
        const std::wstring help = T::TeamsCommandsHelpHtml();
        CHECK(help.find(L"/btw &lt;question&gt;") != npos && help.find(L"<code>/note</code>") != npos && help.find(L"/retitle [wish]") != npos, "teams: the commands' help names the three new commands");
    }

    /// <summary>Pins section 29: the cog's channel list (its requests, readers, order and lines), Take over's offer and the PC's notification texts.</summary>
    void TestTeamsChannelListAndPcNotice()
    {
        constexpr auto npos = std::wstring::npos;

        // 1. The two requests: Graph addresses, with only the members the list reads; a team's id is one path segment.
        CHECK(T::JoinedTeamsPath() == L"/v1.0/me/joinedTeams?$select=id,displayName" && T::GraphRequestPath(T::JoinedTeamsPath()).has_value(),
              "teams channels: the request for the owner's teams");
        CHECK(T::TeamChannelsPath(L"11111111-aaaa-bbbb-cccc-000000000001") == L"/v1.0/teams/11111111-aaaa-bbbb-cccc-000000000001/channels?$select=id,displayName,membershipType",
              "teams channels: the request for a team's channels");
        CHECK(T::TeamChannelsPath(L"a/b?c").find(L"/v1.0/teams/a%2Fb%3Fc/channels?") == 0 && T::GraphRequestPath(T::TeamChannelsPath(L"a/b?c")).has_value(),
              "teams channels: an id can add no segment and no query to the request");

        // 2. The readers: Graph's `value` lists; an entry without an id, and anything that is no object, is left out.
        const auto teamsBody = json::Parse(L"{\"value\":[{\"id\":\"t1\",\"displayName\":\"Build\"},{\"displayName\":\"no id\"},7,{\"id\":\"t2\"}]}");
        const std::vector<T::JoinedTeam> teams = teamsBody ? T::ParseJoinedTeams(*teamsBody) : std::vector<T::JoinedTeam>{};
        CHECK(teams.size() == 2 && teams[0].id == L"t1" && teams[0].name == L"Build" && teams[1].id == L"t2" && teams[1].name.empty(), "teams channels: the teams are read; one without an id is left out");
        CHECK(T::ParseJoinedTeams(json::Value::MkObj()).empty() && T::ParseJoinedTeams(json::Value::MkArr()).empty(), "teams channels: a body with no list reads as no team");
        T::JoinedTeam build;
        build.id = L"t1";
        build.name = L"Build";
        const auto channelsBody = json::Parse(L"{\"value\":[{\"id\":\"19:a@thread.tacv2\",\"displayName\":\"General\",\"membershipType\":\"standard\"},"
                                              L"{\"id\":\"19:b@thread.tacv2\",\"displayName\":\"mine\",\"membershipType\":\"Private\"},"
                                              L"{\"id\":\"19:c@thread.tacv2\",\"displayName\":\"partners\",\"membershipType\":\"shared\"},"
                                              L"{\"id\":\"19:d@thread.tacv2\",\"displayName\":\"odd\"},{\"displayName\":\"no id\",\"membershipType\":\"private\"}]}");
        std::vector<T::ChannelChoice> channels = channelsBody ? T::ParseTeamChannels(*channelsBody, build) : std::vector<T::ChannelChoice>{};
        CHECK(channels.size() == 4 && channels[0].teamId == L"t1" && channels[0].teamName == L"Build" && channels[0].channelId == L"19:a@thread.tacv2" &&
                  channels[0].channelName == L"General" && channels[0].kind == T::ChannelKind::Standard,
              "teams channels: a channel carries its team, its id, its name and its kind");
        CHECK(channels.size() == 4 && channels[1].kind == T::ChannelKind::Private && channels[2].kind == T::ChannelKind::Shared && channels[3].kind == T::ChannelKind::Unknown,
              "teams channels: the kind is read without case, and a channel with no kind named is unknown");

        // 3. The list's order: private first, then no kind, standard, shared; inside a kind by team and channel name
        //    without case; two channels with one name keep one order whatever order they came in.
        T::JoinedTeam agents;
        agents.id = L"t0";
        agents.name = L"agents";
        const auto more = json::Parse(L"{\"value\":[{\"id\":\"19:z@thread.tacv2\",\"displayName\":\"Zeta\",\"membershipType\":\"private\"},"
                                      L"{\"id\":\"19:y@thread.tacv2\",\"displayName\":\"alpha\",\"membershipType\":\"private\"}]}");
        if (more)
        {
            for (T::ChannelChoice& c : T::ParseTeamChannels(*more, agents))
            {
                channels.push_back(std::move(c));
            }
        }
        std::vector<T::ChannelChoice> reversed(channels.rbegin(), channels.rend()); // parentheses: the range constructor, never a list of two
        T::SortChannelChoices(channels);
        T::SortChannelChoices(reversed);
        const auto ids = [](const std::vector<T::ChannelChoice>& list) {
            std::wstring s;
            for (const T::ChannelChoice& c : list)
            {
                s += c.channelId.substr(3, 1); // the letter after "19:"
            }
            return s;
        };
        CHECK(ids(channels) == L"yzbdac", "teams channels: private first (agents before Build, alpha before Zeta), then no kind, standard, shared");
        CHECK(ids(reversed) == ids(channels), "teams channels: the order does not depend on the order the channels came in");
        CHECK(T::detail::LessAsciiNoCase(L"alpha", L"Zeta") && !T::detail::LessAsciiNoCase(L"Zeta", L"alpha") && T::detail::LessAsciiNoCase(L"ab", L"abc") &&
                  !T::detail::LessAsciiNoCase(L"same", L"same") && (T::detail::LessAsciiNoCase(L"Same", L"same") != T::detail::LessAsciiNoCase(L"same", L"Same")),
              "teams channels: names are ordered without case, a prefix first, and two that differ only in case keep one order");

        // 4. A channel's line, and the line under the list.
        T::ChannelChoice c;
        c.teamName = L"Build";
        c.channelName = L"mine";
        c.kind = T::ChannelKind::Private;
        CHECK(T::ChannelChoiceLabel(c) == L"Build › mine · private", "teams channels: a private channel's line");
        c.kind = T::ChannelKind::Standard;
        CHECK(T::ChannelChoiceLabel(c).find(L"standard (its whole team reads it)") != npos, "teams channels: a standard channel's line says who reads it");
        c.kind = T::ChannelKind::Unknown;
        c.teamName.clear();
        c.channelName.clear();
        CHECK(T::ChannelChoiceLabel(c) == L"(a team without a name) › (a channel without a name)", "teams channels: a channel with no names and no kind still has a line");
        T::ChannelListResult result;
        result.choices = channels;
        result.teamsRead = 2;
        CHECK(T::ChannelListSummary(result).find(L"6 channels in 2 teams, 3 private. Pick one") == 0, "teams channels: the line under the list counts the channels, the teams and the private ones");
        result.teamsLeftOut = 3;
        CHECK(T::ChannelListSummary(result).find(L"3 teams were left out (not readable, or beyond the first 60)") != npos, "teams channels: the teams left out are counted");
        result.choices.resize(1);
        result.teamsRead = 1;
        result.teamsLeftOut = 1;
        CHECK(T::ChannelListSummary(result).find(L"1 channel in 1 team, 1 private") == 0 && T::ChannelListSummary(result).find(L"1 team was left out") != npos,
              "teams channels: one channel, one team, one left out are worded in the singular");
        result.problem = L"the Azure CLI: run az login";
        CHECK(T::ChannelListSummary(result) == L"No list: the Azure CLI: run az login", "teams channels: a list that could not be read says why, and nothing else");

        // 5. Take over is offered only to a running connector that another install's lease keeps silent.
        CHECK(T::TakeOverIsOffered(true, T::Hold::Silent) && !T::TakeOverIsOffered(false, T::Hold::Silent) && !T::TakeOverIsOffered(true, T::Hold::Working) &&
                  !T::TakeOverIsOffered(true, T::Hold::Checking) && !T::TakeOverIsOffered(true, T::Hold::NotPrivate),
              "teams install: Take over is offered only while a running connector is silent");

        // 6. The PC's notification of a lost reader: what happened in the title, what to do in the text.
        CHECK(T::ReadLostPcTitle() == L"Agentmaster cannot read your Teams replies" && T::ReadLostPcText().find(L"press Sign in") != npos &&
                  T::ReadLostPcText().find(L"nothing that you write or react in the channel acts") != npos,
              "teams pc notice: the title says what happened, the text what to do and what it means until then");
    }

    /// <summary>Pins section 22: the conversation pictures' part height, captions, cut notice and usage line.</summary>
    void TestTeamsAllScreen()
    {
        constexpr auto npos = std::wstring::npos;
        CHECK(T::kAllScreenPartHeightPx > 0 && T::kAllScreenPartHeightPx <= 32000, "teams: a part is never taller than Telegram's");

        // The literal is cut after the en dash: "\x2013" "7" keeps the 7 out of the escape.
        CHECK(T::AllScreenCaptionHtml(L"a<b", false, L"full", false, 0, 1, 1, 7) == L"\U0001F4DC <b>a&lt;b</b> \x00B7 conversation (full) \x00B7 turns 1\x2013" L"7",
              "teams: one part: the title escaped, no part number, the turns");
        const std::wstring part = T::AllScreenCaptionHtml(L"t", true, L"max", true, 1, 4, 31, 31);
        CHECK(part.find(L"last turn (max + diffs)") != npos && part.find(L"\x00B7 2/4") != npos && part.find(L"\x00B7 turn 31") != npos,
              "teams: Last Turn, diffs, the part's number, one turn");
        CHECK(T::AllScreenCaptionHtml(L"t", false, L"default", false, 0, 2, 0, 0).find(L"turn") == npos, "teams: no turn named when the sheet has none");
        CHECK(T::AllScreenCaptionHtml(L"t", false, L"default", false, 0, 2, -3, 5).find(L"turns 1\x2013" L"5") != npos, "teams: the rows above the first turn read as turn 1");

        const std::wstring cut = T::AllScreenCutNoticeHtml(false, 10, 1200, 14, TurnsLevel::Full, true);
        CHECK(cut.find(L"The conversation is longer than 10 pictures hold: its first 1200 rows (through turn 14) are left out.") == 0, "teams: the cut's size and its turn");
        CHECK(cut.find(L"<code>/allscreen default</code>") != npos && cut.find(L"<code>/allscreen compact</code>") != npos, "teams: Full suggests the shorter levels, typed");
        CHECK(cut.find(L"Without diffs") != npos, "teams: diffs take room too");
        const std::wstring lastCut = T::AllScreenCutNoticeHtml(true, 3, 50, 9, TurnsLevel::Default, false);
        CHECK(lastCut.find(L"The last turn is longer") == 0 && lastCut.find(L"through turn") == npos && lastCut.find(L"<code>/allscreen compact last</code>") != npos &&
                  lastCut.find(L"diffs") == npos,
              "teams: Last Turn names no turn, keeps \"last\" in the typed form, and says nothing of diffs");
        CHECK(T::AllScreenCutNoticeHtml(false, 10, 5, 1, TurnsLevel::Compact, false).find(L"/allscreen") == npos, "teams: Compact and below suggest no level");

        CHECK(T::AllScreenUsageHtml(TurnsLevel::Full).find(L"Bare, it draws full") != npos, "teams: the usage names the default level");
        CHECK(T::TeamsCommandsHelpHtml().find(L"/allscreen") != npos, "teams: the help lists /allscreen");
    }

    /// <summary>Pins section 23: what a fork question's answers launch, its payload, and its words in each situation.</summary>
    void TestTeamsFork()
    {
        constexpr auto npos = std::wstring::npos;
        using T::ForkSituation;
        // The answers per situation: Telegram's tokens (Messaging.Inbound.cpp), 1 = "Fork interrupted", 2 = "Fork uninterrupted".
        CHECK(T::ForkChoiceFor(ForkSituation::Continues, false) == ForkTurnChoice::Interrupted && T::ForkChoiceFor(ForkSituation::Continues, true) == ForkTurnChoice::Uninterrupted,
              "teams: A: the stop watch, or the turn goes on");
        CHECK(T::ForkChoiceFor(ForkSituation::ApiError, false) == ForkTurnChoice::TakeBackAndInterrupt &&
                  T::ForkChoiceFor(ForkSituation::ApiError, true) == ForkTurnChoice::TakeBackAndContinue,
              "teams: B: both take the error back; interrupted adds the stop watch");
        CHECK(T::ForkChoiceFor(ForkSituation::UserInterrupt, false) == ForkTurnChoice::Uninterrupted &&
                  T::ForkChoiceFor(ForkSituation::UserInterrupt, true) == ForkTurnChoice::TakeBackAndContinue,
              "teams: C: a plain fork that waits, or the interrupt taken back");
        for (const ForkSituation s : { ForkSituation::Continues, ForkSituation::ApiError, ForkSituation::UserInterrupt })
        {
            CHECK(T::ForkSituationFromWord(T::ForkSituationWord(s)) == s, "teams: every fork situation round-trips by word");
        }
        CHECK(!T::ForkSituationFromWord(L"nonsense"), "teams: an unknown situation reads nothing");

        T::ForkQuestionData d;
        d.situation = ForkSituation::ApiError;
        d.dir = L"C:\\src\\app";
        d.title = std::wstring(L"a") + L'\x1F' + L"b";
        d.model = L"opus";
        const auto back = T::ParseForkQuestionPayload(T::ForkQuestionPayload(d));
        CHECK(back && back->situation == ForkSituation::ApiError && back->dir == d.dir && back->title == L"a b" && back->model == L"opus",
              "teams: the fork payload round-trips (a separator in the title replaced)");
        CHECK(!T::ParseForkQuestionPayload(L"nonsense\x1F" L"C:\\x"), "teams: a payload of an unknown situation forks nothing");
        CHECK(!T::ParseForkQuestionPayload(L"continues\x1F"), "teams: a payload without a folder forks nothing");
        const auto shortForm = T::ParseForkQuestionPayload(L"continues\x1F" L"C:\\x");
        CHECK(shortForm && shortForm->title.empty() && shortForm->model.empty(), "teams: a payload's title and model may be missing");

        T::ForkQuestionFacts a;
        a.sourceRunning = true;
        a.droppedTool = L"Bash";
        const std::wstring qa = T::ForkQuestionHtml(L"x<y", a);
        CHECK(qa.find(L"<b>x&lt;y</b> is in the middle of a turn.") != npos && qa.find(L"<code>Bash</code> call it was running") != npos,
              "teams: A: the running turn and the call that runs again");
        CHECK(qa.find(T::KeycapEmoji(1) + L" <b>Fork interrupted</b>: Agentmaster locks") != npos && qa.find(T::KeycapEmoji(2) + L" <b>Fork uninterrupted</b>") != npos,
              "teams: A: the two numbered answers");
        CHECK(qa.find(L"within an hour") != npos && qa.find(std::wstring{ T::kEmojiNo } + L" for no fork") != npos, "teams: how to answer");
        T::ForkQuestionFacts b;
        b.situation = ForkSituation::ApiError;
        b.errorText = L"Overloaded";
        const std::wstring qb = T::ForkQuestionHtml(L"t", b);
        CHECK(qb.find(L"stopped on an API error: <i>Overloaded</i>") != npos && qb.find(L"carries on with the turn by itself") != npos, "teams: B: the error and the carry-on");
        b.switchOffInSettings = true;
        const std::wstring qbOff = T::ForkQuestionHtml(L"t", b);
        CHECK(qbOff.find(L"is off in your settings") != npos && qbOff.find(L"the fork waits for you.") != npos, "teams: B with the switch off: nothing carries on");
        T::ForkQuestionFacts c;
        c.situation = ForkSituation::UserInterrupt;
        c.duringToolUse = true;
        c.sendsPromptAgain = true;
        c.promptText = L"fix it";
        const std::wstring qc = T::ForkQuestionHtml(L"", c);
        CHECK(qc.find(L"<b>the session</b> was interrupted by you during a tool call.") != npos && qc.find(L"sends your prompt \x201C" L"fix it\x201D again.") != npos,
              "teams: C: the interrupt and the prompt sent again");
        CHECK(T::TeamsCommandsHelpHtml().find(L"/forksession") != npos && T::TeamsCommandsHelpHtml().find(L"/newsession") != npos &&
                  T::TeamsCommandsHelpHtml().find(L"a NEW post opens a session") != npos,
              "teams: the help lists /forksession, /newsession and the new post");
    }

    /// <summary>Pins section 24: the Search thread's replies (requests, picks, /clear, /help) and its answer.</summary>
    void TestTeamsSearch()
    {
        constexpr auto npos = std::wstring::npos;
        using T::SearchReplyKind;
        CHECK(T::ClassifySearchReply(L"/clear").kind == SearchReplyKind::Clear && T::ClassifySearchReply(L"/reset now").kind == SearchReplyKind::Clear,
              "teams: /clear and /reset start over");
        CHECK(T::ClassifySearchReply(L"/clearly the crash").kind == SearchReplyKind::Request, "teams: a word that only starts like /clear is a request");
        CHECK(T::ClassifySearchReply(L"/help").kind == SearchReplyKind::Help && T::ClassifySearchReply(L"/start").kind == SearchReplyKind::Help, "teams: /help and /start show the help");
        const T::SearchReply three = T::ClassifySearchReply(L" 3 ");
        CHECK(three.kind == SearchReplyKind::Pick && three.pick == 3, "teams: a lone number picks");
        CHECK(T::ClassifySearchReply(L"#12").pick == 12, "teams: a number after # picks");
        CHECK(T::ClassifySearchReply(T::KeycapEmoji(2)).pick == 2, "teams: a keycap typed picks");
        CHECK(T::ClassifySearchReply(L"0").kind == SearchReplyKind::Request && T::ClassifySearchReply(L"1234").kind == SearchReplyKind::Request,
              "teams: 0 and a long number are words");
        const T::SearchReply words = T::ClassifySearchReply(L"  the drag crash fix  ");
        CHECK(words.kind == SearchReplyKind::Request && words.text == L"the drag crash fix", "teams: words are a request, trimmed");

        const int64_t now = 1'795'000'000'000LL;
        T::SearchListing a;
        a.sessionId = L"aaaaaaaa-1111";
        a.title = L"drag <crash>";
        a.dir = L"C:\\src\\app";
        a.lastActivityMs = now - 2LL * 3'600'000;
        a.prompts = 1;
        a.why = L"it fixed the drag crash";
        a.open = true;
        T::SearchListing b;
        b.sessionId = L"bbbbbbbb-2222";
        b.prompts = 4;
        const std::wstring answer = T::SearchAnswerHtml(L"Two fit <well>", { a, b }, now);
        CHECK(answer.find(L"Two fit &lt;well&gt;") != npos, "teams: the model's sentence, escaped");
        CHECK(answer.find(L"<b>1.</b> \x25B6 <b>drag &lt;crash&gt;</b> \x00B7 <code>C:\\src\\app</code> \x00B7 2h ago \x00B7 1 prompt") != npos,
              "teams: an open session's line: the play mark, the folder, the age, one prompt");
        CHECK(answer.find(L"<i>it fixed the drag crash</i>") != npos, "teams: the model's why under it");
        CHECK(answer.find(L"<b>2.</b> <b>bbbbbbbb</b> \x00B7 4 prompts") != npos, "teams: an untitled closed session: its id's start, the plural");
        CHECK(answer.find(L"Reply with a number") != npos, "teams: how to pick");
        CHECK(T::SearchAnswerHtml(L"Nothing fits.", {}, now).find(L"Reply with a number") == npos, "teams: no list, no pick line");
        std::vector<T::SearchListing> many(T::kSearchListMax + 3, b);
        CHECK(T::SearchAnswerHtml(L"x", many, now).find(L"and 3 more") != npos, "teams: past the cap, a count");
        CHECK(T::SearchRootHtml().find(L"/clear") != npos && !T::kSearchSubject.empty(), "teams: the Search root's text and subject");
    }

    /// <summary>A message of the channel for the reader's tests: a plain message by `user` with this text.</summary>
    /// <param name="id">Its id.</param>
    /// <param name="user">Who wrote it.</param>
    /// <param name="text">Its plain text.</param>
    /// <returns>The message.</returns>
    /// <exception cref="std::bad_alloc">If the strings cannot be allocated.</exception>
    T::InboundMessage Said(const std::wstring& id, const std::wstring& user, const std::wstring& text)
    {
        T::InboundMessage m;
        m.id = id;
        m.fromUserId = user;
        m.messageType = L"message";
        m.text = text;
        return m;
    }

    /// <summary>
    /// Pins the sign rule (TEAMS_CHANNEL.md §15.2): the text reader keeps an emoji element's character; the three signs and
    /// how a text's sign is read; the signing of a body (once, never twice); and whose message one is, test by test.
    /// </summary>
    void TestTeamsSigns()
    {
        // 1. The text reader keeps emoji in both forms Teams stores them in: an <emoji> element, an <img> marked as an emoji.
        CHECK(T::PlainTextFromTeamsHtml(L"<p><emoji id=\"1f916_robot\" alt=\"\U0001F916\" title=\"Robot\"></emoji> hi</p>") == L"\U0001F916 hi",
              "teams: an <emoji> element reads as its alt character");
        CHECK(T::PlainTextFromTeamsHtml(L"go <img alt=\"\U0001F44D\" itemtype=\"http://schema.skype.com/Emoji\" src=\"https://x/y.png\"> now") == L"go \U0001F44D now",
              "teams: an <img> marked as an emoji reads as its alt character");
        CHECK(T::PlainTextFromTeamsHtml(L"a<img alt=\"a photo\" src=\"https://x/y.png\">b") == L"ab", "teams: a picture that is no emoji keeps no alt text");
        CHECK(T::PlainTextFromTeamsHtml(L"<emoji title=\"alt=x\" alt=\"A\">") == L"A", "teams: a name inside another attribute's value is not the attribute");
        CHECK(T::PlainTextFromTeamsHtml(L"<emoji alt='B'><EMOJI ALT=C>") == L"BC", "teams: single quotes, a bare value, any case of the names");
        CHECK(T::PlainTextFromTeamsHtml(L"<emoji alt=\"&#x1F916;\">") == L"\U0001F916", "teams: a numeric reference in the alt text is decoded");
        CHECK(T::PlainTextFromTeamsHtml(L"x<emoji id=\"1\">y").empty() == false && T::PlainTextFromTeamsHtml(L"x<emoji id=\"1\">y") == L"xy",
              "teams: an emoji element without an alt text adds nothing");
        CHECK(T::detail::TagAttribute(L"<a href=\"u\" title=one>", L"title") == L"one" && T::detail::TagAttribute(L"<a href=\"u\">", L"title").empty(),
              "teams: an attribute's value, and none for an attribute the tag lacks");
        CHECK(T::detail::TagAttribute(L"<a title=\"open", L"href").empty(), "teams: an unclosed value ends the reading");

        // 2. The three signs, and the sign a text starts with (white space before it skipped, selectors aside).
        CHECK(T::SignOf(L"\U0001F916 Claude · 14:05") == T::kSignClaude, "teams: Claude's sign");
        CHECK(T::SignOf(L"\U0001F464 You · 14:02") == T::kSignOwner, "teams: the owner's sign (words written elsewhere)");
        CHECK(T::SignOf(L"⚙\uFE0F Opening a session") == T::kSignAgentmaster, "teams: Agentmaster's sign, with its selector");
        CHECK(T::SignOf(L" \n⚙ Opening a session") == T::kSignAgentmaster, "teams: Agentmaster's sign without the selector, after white space");
        CHECK(T::SignOf(L"fix the build").empty() && T::SignOf(L"").empty() && T::SignOf(L"   ").empty(), "teams: words, nothing and blanks have no sign");
        CHECK(T::SignOf(L"hello \U0001F916").empty(), "teams: a sign that is not at the start is no sign");
        CHECK(T::SignOf(L"\U0001F465 the team").empty(), "teams: a neighbouring emoji (two people) is not the owner's sign");
        CHECK(T::StartsWithSign(L"\U0001F916 x") && !T::StartsWithSign(L"x \U0001F916"), "teams: StartsWithSign follows SignOf");

        // 3. Signing a body: a body with no sign gets one, a signed body is left as it is, whichever form its sign has.
        CHECK(T::SignedPostHtml(L"<p>x</p>") == L"⚙\uFE0F <p>x</p>", "teams: a body with no sign gets Agentmaster's");
        CHECK(T::SignedPostHtml(L"<p>x</p>", T::kSignClaude) == L"\U0001F916 <p>x</p>", "teams: or the sign the caller names (a later part of a split reply)");
        CHECK(T::SignedPostHtml(L"<p>x</p>", L"") == L"⚙\uFE0F <p>x</p>", "teams: no sign named = Agentmaster's");
        CHECK(T::SignedPostHtml(L"<b>\U0001F916 Claude</b><br>done") == L"<b>\U0001F916 Claude</b><br>done", "teams: a signed body is not signed twice");
        CHECK(T::SignedPostHtml(L"<p><emoji alt=\"\U0001F464\"></emoji> You</p>", T::kSignClaude) == L"<p><emoji alt=\"\U0001F464\"></emoji> You</p>",
              "teams: a sign stored as an emoji element counts");
        CHECK(T::SignedPostHtml(T::SignedPostHtml(L"notice")) == T::SignedPostHtml(L"notice"), "teams: signing twice changes nothing");
        T::Owner nobody;
        const json::Value later = T::BuildPostJson(L"the second half", L"", T::AlertKind::None, nobody, T::kSignClaude);
        CHECK(later.Find(L"body") && later.Find(L"body")->StrAt(L"content") == L"\U0001F916 the second half", "teams: a post's JSON carries the named sign");

        // 4. Whose message is it: the reader's tests, in their order.
        const std::map<std::wstring, int64_t> none;
        const std::map<std::wstring, int64_t> ours{ { L"7", 1 } };
        CHECK(T::ClassifyInbound(Said(L"1", L"owner", L"fix it"), L"owner", none, L"") == T::InboundKind::Owner, "teams: the owner's own words");
        CHECK(T::ClassifyInbound(Said(L"1", L"someone", L"fix it"), L"owner", none, L"") == T::InboundKind::Other, "teams: another user's message");
        CHECK(T::ClassifyInbound(Said(L"1", L"", L"fix it"), L"owner", none, L"") == T::InboundKind::Other, "teams: an app's message (no user)");
        CHECK(T::ClassifyInbound(Said(L"1", L"owner", L"fix it"), L"", none, L"") == T::InboundKind::Other, "teams: with no known owner nothing is the owner's");
        T::InboundMessage deleted = Said(L"1", L"owner", L"fix it");
        deleted.deleted = true;
        CHECK(T::ClassifyInbound(deleted, L"owner", none, L"") == T::InboundKind::System, "teams: a deleted message");
        T::InboundMessage systemEvent = Said(L"1", L"owner", L"joined");
        systemEvent.messageType = L"systemEventMessage";
        CHECK(T::ClassifyInbound(systemEvent, L"owner", none, L"") == T::InboundKind::System, "teams: a system message");
        T::InboundMessage untyped = Said(L"1", L"owner", L"fix it");
        untyped.messageType.clear();
        CHECK(T::ClassifyInbound(untyped, L"owner", none, L"") == T::InboundKind::System, "teams: a message with no type is nobody's words");
        CHECK(T::ClassifyInbound(Said(L"1", L"owner", L"\U0001F916 Claude · done"), L"owner", none, L"") == T::InboundKind::Tool,
              "teams: a message that starts with Claude's sign is a tool's, with no list and no marker");
        CHECK(T::ClassifyInbound(Said(L"1", L"owner", L"⚙ Opening a session"), L"owner", none, L"") == T::InboundKind::Tool, "teams: Agentmaster's sign, the same");
        CHECK(T::ClassifyInbound(Said(L"1", L"owner", L"\U0001F464 You · typed at the PC"), L"owner", none, L"") == T::InboundKind::Tool,
              "teams: the owner's words written elsewhere are a tool's post, not a prompt");
        CHECK(T::ClassifyInbound(Said(L"1", L"owner", L"[bot] build 42 failed"), L"owner", none, L"[bot] \U0001F4E3") == T::InboundKind::Tool,
              "teams: a marker of another tool makes a tool's message, in a reply too");
        CHECK(T::ClassifyInbound(Said(L"7", L"owner", L"words whose sign was lost"), L"owner", ours, L"") == T::InboundKind::Own,
              "teams: an id in Agentmaster's own list is the belt under the sign");
        CHECK(T::ClassifyInbound(Said(L"7", L"owner", L"\U0001F916 Claude"), L"owner", ours, L"") == T::InboundKind::Tool, "teams: the sign is tested before the list");
        CHECK(T::ClassifyInbound(Said(L"7", L"someone", L"\U0001F916 Claude"), L"owner", ours, L"") == T::InboundKind::Other, "teams: the user is tested first of all");

        // A reply as Graph gives it back when the Teams client stored the sign as an element: still a tool's.
        const auto stored = json::Parse(LR"({"id":"9","messageType":"message","from":{"user":{"id":"owner"}},"body":{"contentType":"html","content":"<p><emoji id=\"1f916_robot\" alt=\"🤖\" title=\"Robot\"></emoji>&nbsp;Claude: done</p>"}})");
        CHECK(stored.has_value(), "teams: the stored-emoji sample parses");
        if (stored)
        {
            const T::InboundMessage m = T::ParseInboundMessage(*stored);
            CHECK(m.text == L"\U0001F916 Claude: done", "teams: the stored element reads as the character");
            CHECK(T::ClassifyInbound(m, L"owner", none, L"") == T::InboundKind::Tool, "teams: a sign stored as an element is seen");
        }

        // The rules built on it.
        CHECK(!T::IsOwnerMessage(Said(L"1", L"owner", L"\U0001F916 Claude"), L"owner", none), "teams: a signed message is not the owner's");
        CHECK(T::ClassifyNewRoot(Said(L"1", L"owner", L"⚙\uFE0F \U0001F7E2 card"), L"owner", none, L"") == T::NewRootVerdict::Ignore,
              "teams: a signed root (a card of any install) opens no session");
        CHECK(T::ClassifyNewRoot(Said(L"1", L"owner", L"build the thing"), L"owner", none, L"") == T::NewRootVerdict::NewSession, "teams: the owner's words do");
    }

    /// <summary>
    /// Pins the age rule (TEAMS_CHANNEL.md §15.9) and the offers' texts: under 10 minutes a message acts, up to a day it is
    /// offered, older it is history — by the two times alone.
    /// </summary>
    void TestTeamsAge()
    {
        const int64_t now = 1'795'000'000'000LL;
        CHECK(T::ClassifyAge(now - 1, now) == T::AgeVerdict::Act && T::ClassifyAge(now, now) == T::AgeVerdict::Act, "teams: written now: it acts");
        CHECK(T::ClassifyAge(now - (10 * 60'000 - 1), now) == T::AgeVerdict::Act, "teams: one millisecond under 10 minutes: it acts");
        CHECK(T::ClassifyAge(now - 10 * 60'000, now) == T::AgeVerdict::Offer, "teams: 10 minutes old: it is offered");
        CHECK(T::ClassifyAge(now - (T::kBacklogOfferMaxAgeMs - 1), now) == T::AgeVerdict::Offer, "teams: one millisecond under a day: still offered");
        CHECK(T::ClassifyAge(now - T::kBacklogOfferMaxAgeMs, now) == T::AgeVerdict::History, "teams: a day old: history");
        CHECK(T::ClassifyAge(now - 30LL * 86'400'000, now) == T::AgeVerdict::History, "teams: a month old: history");
        CHECK(T::ClassifyAge(0, now) == T::AgeVerdict::Act, "teams: a message with no time acts (it cannot be called old)");
        CHECK(T::ClassifyAge(now + 5'000, now) == T::AgeVerdict::Act, "teams: a time a few seconds ahead of the clock acts");
        CHECK(T::kBacklogOfferMaxAgeMs == 24LL * 3'600'000 && T::kDoneRootKeepMs == 2 * T::kBacklogOfferMaxAgeMs, "teams: the offer's day, and two days for a handled post");

        const std::wstring offer = T::NewPostOfferHtml(L"2 h");
        CHECK(offer.find(L"written 2 h ago") != std::wstring::npos && offer.find(T::kEmojiYes) != std::wstring::npos && offer.find(T::kEmojiNo) != std::wstring::npos,
              "teams: a new post's offer says its age and names the yes and no emoji");
        CHECK(T::BacklogOfferHtml(L"x", L"12 min").find(L"Written 12 min ago") != std::wstring::npos, "teams: a reply's offer says its age, not why it is old");
        CHECK(T::ThreadReadCutNoticeHtml().find(L"500") != std::wstring::npos, "teams: the cut notice names how many replies a read follows");
    }

    /// <summary>One reply of a thread page for the read's tests, as Graph lists it.</summary>
    /// <param name="id">Its id.</param>
    /// <param name="createdIso">Its createdDateTime.</param>
    /// <param name="user">Who wrote it.</param>
    /// <param name="content">Its body's HTML.</param>
    /// <returns>The chatMessage JSON.</returns>
    /// <exception cref="std::bad_alloc">If the object cannot be allocated.</exception>
    json::Value ReplyJson(const std::wstring& id, const std::wstring& createdIso, const std::wstring& user, const std::wstring& content)
    {
        json::Value who = json::Value::MkObj();
        who.Set(L"id", json::Value::MkStr(user));
        json::Value from = json::Value::MkObj();
        from.Set(L"user", std::move(who));
        json::Value body = json::Value::MkObj();
        body.Set(L"contentType", json::Value::MkStr(L"html"));
        body.Set(L"content", json::Value::MkStr(content));
        json::Value m = json::Value::MkObj();
        m.Set(L"id", json::Value::MkStr(id));
        m.Set(L"messageType", json::Value::MkStr(L"message"));
        m.Set(L"createdDateTime", json::Value::MkStr(createdIso));
        m.Set(L"from", std::move(from));
        m.Set(L"body", std::move(body));
        return m;
    }

    /// <summary>A page of replies (`value`, newest first) with an optional link to the older page.</summary>
    /// <param name="replies">The replies, newest first.</param>
    /// <param name="nextLink">The older page's link ("" = the last page).</param>
    /// <returns>The page's JSON.</returns>
    /// <exception cref="std::bad_alloc">If the object cannot be allocated.</exception>
    json::Value PageJson(std::vector<json::Value> replies, const std::wstring& nextLink)
    {
        json::Value value = json::Value::MkArr();
        for (json::Value& r : replies)
        {
            value.Push(std::move(r));
        }
        json::Value page = json::Value::MkObj();
        page.Set(L"value", std::move(value));
        if (!nextLink.empty())
        {
            page.Set(L"@odata.nextLink", json::Value::MkStr(nextLink));
        }
        return page;
    }

    /// <summary>
    /// Pins the paged thread read and the thread's memory (TEAMS_CHANNEL.md §15.8): which replies of a page are new, when
    /// the read must go on, a reply that Graph lists late, the floor, and the memory's size.
    /// </summary>
    void TestTeamsThreadRead()
    {
        const std::wstring t10 = L"2026-11-18T10:00:10Z";
        const std::wstring t20 = L"2026-11-18T10:00:20Z";
        const std::wstring t30 = L"2026-11-18T10:00:30Z";
        const std::wstring t40 = L"2026-11-18T10:00:40Z";
        const int64_t ms10 = T::ParseGraphTimeMs(t10);
        const int64_t ms20 = T::ParseGraphTimeMs(t20);
        const int64_t ms30 = T::ParseGraphTimeMs(t30);
        const int64_t ms40 = T::ParseGraphTimeMs(t40);
        CHECK(ms10 > 0 && ms20 == ms10 + 10'000 && ms40 == ms10 + 30'000, "teams: the samples' times");

        // A thread that has seen nothing: everything is new, and the read goes on while there is an older page.
        {
            const json::Value page = PageJson({ ReplyJson(L"40", t40, L"owner", L"d"), ReplyJson(L"30", t30, L"owner", L"c") }, L"https://graph.microsoft.com/v1.0/next");
            const T::ThreadPage p = T::ReadThreadPage(page, {}, 0);
            CHECK(p.unseen.size() == 2 && p.unseen[0].id == L"40" && p.unseen[1].id == L"30", "teams: with no memory every reply is new, in the page's order");
            CHECK(!p.reachedKnown && p.nextLink == L"https://graph.microsoft.com/v1.0/next", "teams: nothing known was met, so the older page is read");
        }
        // A reply the thread has seen ends the paging, but the rest of the page is still read.
        {
            const std::vector<T::SeenReply> seen{ T::SeenReply{ L"30", ms30, T::InboundKind::Tool } };
            const json::Value page = PageJson({ ReplyJson(L"40", t40, L"owner", L"d"), ReplyJson(L"30", t30, L"owner", L"c"), ReplyJson(L"20", t20, L"owner", L"late") },
                                              L"https://graph.microsoft.com/v1.0/next");
            const T::ThreadPage p = T::ReadThreadPage(page, seen, 0);
            CHECK(p.reachedKnown, "teams: a seen reply is known ground");
            CHECK(p.unseen.size() == 2 && p.unseen[0].id == L"40" && p.unseen[1].id == L"20",
                  "teams: a reply listed AFTER a seen one is still new (Graph listed it late): one time mark would have lost it");
        }
        // The floor: a reply written before it is behind the thread, whatever the memory holds.
        {
            const json::Value page = PageJson({ ReplyJson(L"40", t40, L"owner", L"d"), ReplyJson(L"20", t20, L"owner", L"b"), ReplyJson(L"10", t10, L"owner", L"a") }, L"");
            const T::ThreadPage p = T::ReadThreadPage(page, {}, ms20);
            CHECK(p.unseen.size() == 2 && p.unseen[1].id == L"20", "teams: a reply AT the floor is not behind it");
            CHECK(p.reachedKnown && p.nextLink.empty(), "teams: a reply under the floor is known ground");
        }
        // A body that is no page: the read must not go on from nothing.
        {
            const T::ThreadPage p = T::ReadThreadPage(json::Value::MkArr(), {}, 0);
            CHECK(p.unseen.empty() && p.reachedKnown, "teams: no page, nothing new, and no older page asked for");
        }
        // A reply without an id is skipped; one without a time is never under the floor.
        {
            const json::Value page = PageJson({ ReplyJson(L"", t40, L"owner", L"x"), ReplyJson(L"77", L"", L"owner", L"no time") }, L"");
            const T::ThreadPage p = T::ReadThreadPage(page, {}, ms40);
            CHECK(p.unseen.size() == 1 && p.unseen[0].id == L"77" && !p.reachedKnown, "teams: no id = skipped; no time = read");
        }
        // Every message of a page, seen or not: the watched replies' emoji are read from it (no request of their own).
        {
            const json::Value page = PageJson({ ReplyJson(L"40", t40, L"owner", L"d"), ReplyJson(L"", t30, L"owner", L"no id"), ReplyJson(L"20", t20, L"someone", L"b") }, L"");
            const std::vector<T::InboundMessage> all = T::MessagesOfPage(page);
            CHECK(all.size() == 2 && all[0].id == L"40" && all[1].id == L"20", "teams: a page's messages, in its order, without the ones that have no id");
            CHECK(T::MessagesOfPage(json::Value::MkArr()).empty() && T::MessagesOfPage(json::Value::MkObj()).empty(), "teams: a body that is no page has no messages");
        }

        // The memory: new ids are added once, kept oldest first.
        std::vector<T::SeenReply> seen;
        int64_t floorMs = 0;
        T::RememberSeen(seen, floorMs, { T::SeenReply{ L"30", ms30, T::InboundKind::Owner }, T::SeenReply{ L"10", ms10, T::InboundKind::Tool }, T::SeenReply{ L"", ms40 } });
        CHECK(seen.size() == 2 && seen[0].id == L"10" && seen[1].id == L"30" && floorMs == 0, "teams: the memory is oldest first; an empty id is not kept; no floor yet");
        T::RememberSeen(seen, floorMs, { T::SeenReply{ L"30", ms30 }, T::SeenReply{ L"20", ms20, T::InboundKind::Owner } });
        CHECK(seen.size() == 3 && seen[1].id == L"20" && seen[2].kind == T::InboundKind::Owner, "teams: an id already there is not added again, and keeps what it was");

        // Past its size the oldest entries go, and the floor rises to the oldest one kept.
        std::vector<T::SeenReply> many;
        int64_t manyFloor = 5;
        std::vector<T::SeenReply> batch;
        for (size_t k = 0; k < T::kThreadSeenMax + 20; ++k)
        {
            batch.push_back(T::SeenReply{ L"r" + std::to_wstring(k), 1000 + static_cast<int64_t>(k) * 10, T::InboundKind::Tool });
        }
        T::RememberSeen(many, manyFloor, batch);
        CHECK(many.size() == T::kThreadSeenMax && many.front().id == L"r20" && many.back().id == L"r" + std::to_wstring(T::kThreadSeenMax + 19),
              "teams: the memory keeps the newest replies");
        CHECK(manyFloor == 1000 + 20 * 10, "teams: the floor rises to the oldest reply kept");
        // What fell out of the memory is under the floor: it can never read as new again.
        {
            const json::Value page = PageJson({ ReplyJson(L"r5", L"1970-01-01T00:00:01.050Z", L"owner", L"old") }, L"");
            const T::ThreadPage p = T::ReadThreadPage(page, many, manyFloor);
            CHECK(p.unseen.empty() && p.reachedKnown, "teams: a reply that fell out of the memory is behind the floor");
        }
        // Replies written in the same millisecond stay together at the cut: one AT the floor is not behind it.
        std::vector<T::SeenReply> ties;
        int64_t tiesFloor = 0;
        std::vector<T::SeenReply> tieBatch;
        tieBatch.push_back(T::SeenReply{ L"a", 500, T::InboundKind::Tool });
        tieBatch.push_back(T::SeenReply{ L"b", 600, T::InboundKind::Tool });
        tieBatch.push_back(T::SeenReply{ L"c", 600, T::InboundKind::Tool });
        for (size_t k = 0; k + 1 < T::kThreadSeenMax; ++k)
        {
            tieBatch.push_back(T::SeenReply{ L"n" + std::to_wstring(k), 700 + static_cast<int64_t>(k), T::InboundKind::Tool });
        }
        T::RememberSeen(ties, tiesFloor, tieBatch);
        CHECK(ties.size() == T::kThreadSeenMax + 1 && ties[0].id == L"b" && ties[1].id == L"c" && tiesFloor == 600,
              "teams: two replies of one millisecond are kept together, and the floor is their time");
        // A floor never goes down.
        int64_t highFloor = 9'000;
        std::vector<T::SeenReply> few;
        T::RememberSeen(few, highFloor, { T::SeenReply{ L"z", 100, T::InboundKind::Tool } });
        CHECK(highFloor == 9'000, "teams: remembering never lowers a floor");

        // NewOwnerReplies (the Search thread's and a new post's steps' reader) knows the sign and the markers too.
        const json::Value page = PageJson({ ReplyJson(L"40", t40, L"owner", L"<p>\U0001F916 Claude: answer</p>"), ReplyJson(L"30", t30, L"owner", L"<p>[bot] noise</p>"),
                                            ReplyJson(L"20", t20, L"owner", L"<p>find the drag fix</p>") },
                                          L"");
        const std::map<std::wstring, int64_t> none;
        const auto fresh = T::NewOwnerReplies(page, L"owner", none, ms10, L"[bot]");
        CHECK(fresh.size() == 1 && fresh[0].id == L"20", "teams: a signed reply and a marked reply are not the owner's words in a step either");
        CHECK(T::NewOwnerReplies(page, L"owner", none, ms10).size() == 2, "teams: without the marker list only the sign is known");
        CHECK(T::kRepliesPerRead == 50 && T::kMaxReplyPagesPerRead == 10 && T::kThreadSeenMax == 100, "teams: a page of 50, 10 pages, a memory of 100");
    }

    /// <summary>
    /// Pins section 25 (TEAMS_CHANNEL.md §15.3, §15.4, §15.6, §15.10): an install's identity; the lease reply, its reader
    /// and who holds the channel; the channel's kind and when it is asked; what a legend post is; the sentences of a
    /// connector that runs without working; the answers of a mode that takes no words; and when a lost capability is told.
    /// </summary>
    void TestTeamsInstalls()
    {
        // 1. An install's identity: the computer's name and the profile's folder, however they are spelled.
        const T::InstallIdentity work = T::InstallIdentityOf(L"WORK-PC", L"C:\\Users\\me\\.agentmaster");
        CHECK(work.id == L"875f83b1", "teams: an install's id is the first 8 hex digits of SHA-256(lowered name | normalized path)");
        CHECK(work.label == L"WORK-PC \u00B7 .agentmaster", "teams: its label is the computer's name and the profile folder's last segment");
        CHECK(T::InstallIdentityOf(L" work-pc ", L"C:/Users/me/.agentmaster/").id == work.id, "teams: case, slashes, a trailing slash and blanks do not change the id");
        CHECK(T::InstallIdentityOf(L"WORK-PC", L"C:\\Users\\me\\.agentmaster-dev").id == L"27243d98", "teams: another profile on the same PC is another install");
        CHECK(T::InstallIdentityOf(L"HOME-PC", L"C:\\Users\\me\\.agentmaster").id == L"4b2952cd", "teams: the same profile path on another PC is another install");
        CHECK(T::InstallIdentityOf(L"", L"C:\\Users\\me\\.agentmaster").label == L"this PC \u00B7 .agentmaster", "teams: an unknown computer name reads as this PC");
        CHECK(T::InstallIdentityOf(L"PC", L"").label == L"PC \u00B7 profile", "teams: an empty profile folder still has a label");
        CHECK(T::InstallIdentityOf(L"PC", L"D:\\").label == L"PC \u00B7 D:", "teams: a profile that is a drive's root is named by the drive");

        // 2. The lease reply and its reader.
        const std::wstring leaseHtml = T::LeaseHtml(work, L"2026-12-23 14:05");
        CHECK(leaseHtml == L"\U0001F511 <b>WORK-PC \u00B7 .agentmaster</b> holds this channel since 2026-12-23 14:05 \u00B7 <code>875f83b1</code>", "teams: the lease reply's words");
        const auto lease = T::ParseLease(T::PlainTextFromTeamsHtml(T::SignedPostHtml(leaseHtml)));
        CHECK(lease.has_value() && lease->id == work.id && lease->label == work.label && lease->since == L"2026-12-23 14:05", "teams: a posted lease reads back: id, label, time");
        T::InstallIdentity odd;
        odd.id = L"0a1b2c3d";
        odd.label = L"R&D <PC> \u00B7 my profile";
        const auto oddLease = T::ParseLease(T::PlainTextFromTeamsHtml(T::SignedPostHtml(T::LeaseHtml(odd, L"2026-12-23 09:00"))));
        CHECK(oddLease.has_value() && oddLease->label == odd.label && oddLease->id == L"0a1b2c3d", "teams: a label with HTML's own characters survives the post and the read");
        // As Teams may store it: no selector on the sign, and no-break spaces beside the elements.
        CHECK(T::ParseLease(L"\u2699\u00A0\U0001F511\u00A0WORK-PC \u00B7 .agentmaster holds this channel since 2026-12-23 14:05\u00A0\u00B7 875f83b1").has_value(),
              "teams: a lease is read with no selector on the sign and with no-break spaces");
        CHECK(!T::ParseLease(L"\U0001F511 WORK-PC holds this channel since 2026-12-23 14:05 \u00B7 875f83b1").has_value(), "teams: words with no sign are no lease (they are the owner's own)");
        CHECK(!T::ParseLease(L"\u2699\uFE0F Opening a session \u00B7 875f83b1").has_value(), "teams: a signed post with no key is no lease");
        CHECK(!T::ParseLease(L"\u2699\uFE0F note: \U0001F511 PC holds this channel since now \u00B7 875f83b1").has_value(), "teams: the key must come right after the sign");
        CHECK(!T::ParseLease(L"\u2699\uFE0F \U0001F511 PC holds this channel since now \u00B7 875F83B1").has_value(), "teams: an id that is not 8 lowercase hex digits is no lease");
        CHECK(!T::ParseLease(L"\u2699\uFE0F \U0001F511 PC holds this channel since now \u00B7 875f83").has_value(), "teams: nor a shorter one");
        CHECK(!T::ParseLease(L"\u2699\uFE0F \U0001F511 holds this channel since now \u00B7 875f83b1").has_value(), "teams: a lease names its install");
        CHECK(!T::ParseLease(L"\u2699\uFE0F \U0001F511 PC \u00B7 profile holds this channel since now 875f83b1").has_value(), "teams: the id stands after the last middle dot");
        CHECK(!T::ParseLease(L"").has_value(), "teams: nothing is no lease");

        // The leases in a page of the legend's replies: the owner's, not deleted, newest first.
        T::InstallIdentity home;
        home.id = L"4b2952cd";
        home.label = L"HOME-PC \u00B7 .agentmaster";
        json::Value gone = ReplyJson(L"5", L"2026-12-23T14:50:00Z", L"owner", L"");
        gone.Set(L"deletedDateTime", json::Value::MkStr(L"2026-12-23T14:51:00Z"));
        std::vector<json::Value> leaseReplies;
        leaseReplies.push_back(std::move(gone));
        leaseReplies.push_back(ReplyJson(L"4", L"2026-12-23T14:40:00Z", L"someone", T::SignedPostHtml(T::LeaseHtml(odd, L"2026-12-23 14:40"))));
        leaseReplies.push_back(ReplyJson(L"3", L"2026-12-23T14:30:00Z", L"owner", T::SignedPostHtml(T::LeaseHtml(home, L"2026-12-23 14:30"))));
        leaseReplies.push_back(ReplyJson(L"2", L"2026-12-23T14:20:00Z", L"owner", T::SignedPostHtml(T::ReadLostNoticeHtml())));
        leaseReplies.push_back(ReplyJson(L"1", L"2026-12-23T14:05:00Z", L"owner", T::SignedPostHtml(leaseHtml)));
        const json::Value leasePage = PageJson(std::move(leaseReplies), L"");
        const std::vector<T::LeaseInfo> leases = T::LeasesInPage(leasePage, L"owner");
        CHECK(leases.size() == 2, "teams: a page's leases are the owner's: not a deleted one, not another user's, not a notice");
        if (leases.size() == 2)
        {
            CHECK(leases[0].id == home.id && leases[0].since == L"2026-12-23 14:30" && leases[1].id == work.id, "teams: newest first");
            CHECK(T::DecideLease(leases[0], home.id) == T::LeaseVerdict::Mine && T::DecideLease(leases[0], work.id) == T::LeaseVerdict::Other,
                  "teams: the newest lease names the holder: its install works, every other one is silent");
        }
        CHECK(T::DecideLease(std::nullopt, work.id) == T::LeaseVerdict::Free, "teams: no lease: the channel is free");
        CHECK(T::LeasesInPage(leasePage, L"").empty() && T::LeasesInPage(json::Value::MkArr(), L"owner").empty(), "teams: with no known owner, or no page, there is no lease");

        // 3. The channel's kind, and when it is asked.
        CHECK(T::ChannelKindFromWord(L"private") == T::ChannelKind::Private && T::ChannelKindFromWord(L"Standard") == T::ChannelKind::Standard &&
                  T::ChannelKindFromWord(L"SHARED") == T::ChannelKind::Shared,
              "teams: Graph's three words, any case");
        CHECK(T::ChannelKindFromWord(L"") == T::ChannelKind::Unknown && T::ChannelKindFromWord(L"unknownFutureValue") == T::ChannelKind::Unknown,
              "teams: no word, or a word of a later Graph, is unknown");
        CHECK(std::wstring{ T::ChannelKindWord(T::ChannelKind::Shared) } == L"shared" && std::wstring{ T::ChannelKindWord(T::ChannelKind::Unknown) } == L"unknown", "teams: a kind's word");
        CHECK(T::ChannelKindAllowed(T::ChannelKind::Private, false) && T::ChannelKindAllowed(T::ChannelKind::Unknown, false),
              "teams: a private channel, and one whose kind nobody could read, are worked in");
        CHECK(!T::ChannelKindAllowed(T::ChannelKind::Standard, false) && !T::ChannelKindAllowed(T::ChannelKind::Shared, false), "teams: a standard and a shared channel are refused");
        CHECK(T::ChannelKindAllowed(T::ChannelKind::Standard, true) && T::ChannelKindAllowed(T::ChannelKind::Shared, true), "teams: unless the owner allowed them");
        const std::wstring factsPath = T::ChannelFactsPath(L"team", L"19:c@thread.tacv2");
        CHECK(factsPath == L"/v1.0/teams/team/channels/19:c@thread.tacv2?$select=membershipType", "teams: the channel's facts path");
        CHECK(T::GraphRequestPath(factsPath).has_value(), "teams: and it passes the guard of the Graph addresses");
        const unsigned app = T::kSourceBitApp;
        const unsigned cli = T::kSourceBitCli;
        CHECK(!T::ShouldAskChannelKind(false, T::ChannelKind::Unknown, 0, 0), "teams: with no token the kind is not asked");
        CHECK(T::ShouldAskChannelKind(false, T::ChannelKind::Unknown, app, 0), "teams: it is asked at a start, with the first token");
        CHECK(!T::ShouldAskChannelKind(true, T::ChannelKind::Private, app | cli, app), "teams: a kind that Graph named stands for the run, whoever comes later");
        CHECK(!T::ShouldAskChannelKind(true, T::ChannelKind::Unknown, app, app) && !T::ShouldAskChannelKind(true, T::ChannelKind::Unknown, app, app | cli),
              "teams: an unknown kind is not asked again of the sources that were asked");
        CHECK(T::ShouldAskChannelKind(true, T::ChannelKind::Unknown, app | cli, app), "teams: it is asked again when a source comes that was not asked");
        CHECK(T::ShouldWaitForKindSource(true, false, app, 0) && T::ShouldWaitForKindSource(true, false, app, T::kKindWaitForSourceMs - 1),
              "teams: an unknown kind waits for the Azure CLI's token while the run is young");
        CHECK(!T::ShouldWaitForKindSource(true, false, app, T::kKindWaitForSourceMs), "teams: and no longer than that");
        CHECK(T::ShouldWaitForKindSource(false, true, cli, 0), "teams: or for the app's token, when an app is configured");
        CHECK(!T::ShouldWaitForKindSource(true, true, app | cli, 0) && !T::ShouldWaitForKindSource(false, false, app, 0),
              "teams: it waits for nobody when every source the settings name is here");

        // 4. What a legend post is: the owner's plain root with the legend's subject and Agentmaster's sign.
        T::InboundMessage legend = Said(L"100", L"owner", L"\u2699\uFE0F The fleet, and what every emoji does");
        legend.subject = std::wstring{ T::kLegendSubject };
        CHECK(T::IsLegendRoot(legend, L"owner"), "teams: a signed root of the owner's with the legend's subject is a legend");
        CHECK(!T::IsLegendRoot(legend, L"someone") && !T::IsLegendRoot(legend, L""), "teams: not for another owner, and not while no owner is known");
        T::InboundMessage folded = legend;
        folded.subject = L"\u00B7";
        CHECK(!T::IsLegendRoot(folded, L"owner"), "teams: a legend that was edited down to a dot is no legend any more");
        T::InboundMessage typed = legend;
        typed.text = L"The fleet";
        CHECK(!T::IsLegendRoot(typed, L"owner"), "teams: the owner's own post with that subject, and no sign, is not one");
        T::InboundMessage reply = legend;
        reply.replyToId = L"7";
        T::InboundMessage removed = legend;
        removed.deleted = true;
        CHECK(!T::IsLegendRoot(reply, L"owner") && !T::IsLegendRoot(removed, L"owner"), "teams: nor a reply, nor a deleted post");

        // 5. A connector that runs without working says why; one that works says what is off.
        const T::LeaseInfo nobody{};
        CHECK(T::HeldLine(T::Hold::Working, T::ChannelKind::Private, nobody).empty(), "teams: a working connector has no such sentence");
        CHECK(T::HeldLine(T::Hold::Checking, T::ChannelKind::Unknown, nobody) == L"checking the channel (its kind, and which install holds it)", "teams: while the checks run");
        CHECK(T::HeldLine(T::Hold::NotPrivate, T::ChannelKind::Shared, nobody) ==
                  L"not started: the channel is shared (people of other teams read it). Use a private channel, or allow this one (teamsAllowSharedChannel)",
              "teams: a shared channel names who reads it");
        CHECK(T::HeldLine(T::Hold::Silent, T::ChannelKind::Private, nobody) == L"silent: another install holds this channel. Press Take over to work here instead",
              "teams: a holder whose lease could not be read is another install");
        CHECK(T::StatusNotes(T::ChannelKind::Private, T::InboundMode::All).empty(), "teams: a private channel with everything on needs no note");
        CHECK(T::StatusNotes(T::ChannelKind::Standard, T::InboundMode::None) ==
                  L" \u00B7 the channel is standard (allowed in the settings) \u00B7 inbound: none (a mirror: nothing in Teams is read)",
              "teams: an allowed channel that is not private, and a mirror, are said");

        // 6. The answers of a mode that takes no words (teamsInbound: actions) name the setting, and differ by place.
        CHECK(T::InboundOffReplyHtml().find(L"teamsInbound") != std::wstring::npos && T::InboundOffReplyHtml().find(L"not sent") != std::wstring::npos,
              "teams: a reply in a thread hears that its words were not sent, and why");
        CHECK(T::InboundOffPostHtml().find(L"teamsInbound") != std::wstring::npos && T::InboundOffSearchHtml().find(L"teamsInbound") != std::wstring::npos,
              "teams: so do a new post and a request in the Search thread");
        CHECK(T::InboundOffReplyHtml() != T::InboundOffPostHtml() && T::InboundOffPostHtml() != T::InboundOffSearchHtml(), "teams: each place has its own words");

        // 7. A lost capability is told once it HAD worked here, after its grace, once; and its end once.
        const int64_t now = 1'795'000'000'000LL;
        const int64_t grace = T::kCapabilityLossGraceMs;
        CHECK(T::DecideCapabilityNotice(true, true, false, 0, now) == T::CapabilityNotice::None, "teams: a capability that is there: nothing to tell");
        CHECK(T::DecideCapabilityNotice(false, false, false, now - 10 * grace, now) == T::CapabilityNotice::None,
              "teams: one that never worked in this channel is no loss (a first start waits for its sign-in)");
        CHECK(T::DecideCapabilityNotice(false, true, false, now - (grace - 1), now) == T::CapabilityNotice::None, "teams: a loss younger than its grace is not told (a token's renewal)");
        CHECK(T::DecideCapabilityNotice(false, true, false, now - grace, now) == T::CapabilityNotice::Lost, "teams: a loss as old as its grace is told");
        CHECK(T::DecideCapabilityNotice(false, true, true, now - 10 * grace, now) == T::CapabilityNotice::None, "teams: and only once");
        CHECK(T::DecideCapabilityNotice(false, true, false, 0, now) == T::CapabilityNotice::None, "teams: a loss with no start time is not told yet");
        CHECK(T::DecideCapabilityNotice(true, true, true, 0, now) == T::CapabilityNotice::Back, "teams: its end is told to an owner who was told the loss");
        CHECK(T::DecideCapabilityNotice(true, false, true, 0, now) == T::CapabilityNotice::Back, "teams: whatever else the state says");
        CHECK(T::SignOf(T::PlainTextFromTeamsHtml(T::SignedPostHtml(T::ReadLostNoticeHtml()))) == T::kSignAgentmaster && T::ReadLostNoticeHtml().find(L"Sign in again") != std::wstring::npos,
              "teams: the lost reader's notice is Agentmaster's, and says what to do");
        CHECK(T::EditLostNoticeHtml().find(L"az login") != std::wstring::npos && T::ReadBackNoticeHtml() != T::EditBackNoticeHtml(), "teams: the lost editor's notice names the fix; each end has its words");
    }

    /// <summary>
    /// Pins the card's rules of TEAMS_CHANNEL.md §15.10: the facts hash, the place facts a restart loses, which difference
    /// is worth an edit, the slow lane of drawing-only edits, when a thread's session is closed, and a closed card's date.
    /// </summary>
    void TestTeamsCardRules()
    {
        // 1. The facts hash: what a card shows as FACTS, and nothing else.
        T::CardFacts f;
        f.state = SessionState::WaitingForInput;
        f.sinceWord = L"since 14:02";
        f.sinceMinute = 29'916'842;
        f.title = L"drag crash fix";
        f.colorHex = L"#4FC1FF";
        f.folder = L"src/app";
        f.branch = L"main";
        f.model = L"opus-5-5";
        f.effort = L"max";
        f.contextWord = L"182K";
        f.runnerAuto = true;
        f.queued = 2;
        f.firstPrompt = L"fix it";
        const uint64_t base = T::CardFactsHash(f);
        CHECK(base != 0 && base == T::CardFactsHash(f), "teams card: the same facts hash the same, and never to 0");
        T::CardFacts drawn = f;
        drawn.sinceWord = L"since 22 Dec 14:02";
        drawn.model = L"sonnet-5-5";
        drawn.effort.clear();
        drawn.contextWord = L"207K";
        drawn.buttons.reactivatable = true;
        drawn.colorHex = L"#3366FF"; // another blue: the same square on the card
        CHECK(T::CardFactsHash(drawn) == base, "teams card: the model, the effort, the context size, how 'since' is written, the legend line and a color of the same square are no facts");
        const auto differs = [&f, base](const std::function<void(T::CardFacts&)>& change) {
            T::CardFacts c = f;
            change(c);
            return T::CardFactsHash(c) != base;
        };
        CHECK(differs([](T::CardFacts& c) { c.state = SessionState::Running; }) && differs([](T::CardFacts& c) { c.live = false; }) &&
                  differs([](T::CardFacts& c) { c.sinceMinute += 1; }) && differs([](T::CardFacts& c) { c.title = L"another title"; }),
              "teams card: the state, open or closed, the moment 'since' names and the title are facts");
        CHECK(differs([](T::CardFacts& c) { c.colorHex = L"#FF0000"; }) && differs([](T::CardFacts& c) { c.folder = L"src/other"; }) &&
                  differs([](T::CardFacts& c) { c.branch = L"dev"; }) && differs([](T::CardFacts& c) { c.runnerAuto = false; }) &&
                  differs([](T::CardFacts& c) { c.queued = 3; }) && differs([](T::CardFacts& c) { c.firstPrompt = L"fix it now"; }),
              "teams card: the color square, the folder, the branch, the runner, its waiting prompts and the first prompt are facts");

        // 2. The place facts: the session's own; what this run does not know yet is taken from the card's row.
        SessionInfo s;
        s.id = L"12345678-aaaa";
        s.currentModel = L"claude-opus-5-5";
        s.effort = L"max";
        s.contextTokens = 182'400;
        T::Thread row;
        row.cardModel = L"sonnet-5-5";
        row.cardEffort = L"high";
        row.cardContextK = 90;
        const Msg::CardPlaceFacts own = T::CardPlaceFactsForThread(s, row);
        CHECK(own.model == L"opus-5-5" && own.effort == L"max" && own.contextK == 182, "teams card: a session that knows its model, effort and size shows its own");
        SessionInfo restarted;
        restarted.id = s.id;
        restarted.model = L"claude-haiku-5-5"; // right after a start only the launch model is known
        const Msg::CardPlaceFacts kept = T::CardPlaceFactsForThread(restarted, row);
        CHECK(kept.model == L"sonnet-5-5" && kept.effort == L"high" && kept.contextK == 90,
              "teams card: after a start the card's own model, effort and size are shown (the model it showed goes before the launch model)");
        CHECK(T::CardPlaceFactsForThread(restarted, T::Thread{}).model == L"haiku-5-5", "teams card: with nothing remembered, the launch model");
        T::CardFacts placed = f;
        T::ApplyCardPlace(placed, kept);
        CHECK(placed.model == L"sonnet-5-5" && placed.effort == L"high" && placed.contextWord == L"90K", "teams card: the place facts go onto the card");
        T::ApplyCardPlace(placed, Msg::CardPlaceFacts{});
        CHECK(placed.model.empty() && placed.effort.empty() && placed.contextWord.empty(), "teams card: an unknown place fact is left out of the card");
        T::CardFace face;
        face.hash = 7;
        face.factsHash = 9;
        face.subject = L"the subject";
        face.place = kept;
        T::Thread recorded;
        T::RecordCardFace(recorded, face);
        CHECK(recorded.cardHash == 7 && recorded.cardFactsHash == 9 && recorded.stateLine == L"the subject" && recorded.cardModel == L"sonnet-5-5" &&
                  recorded.cardEffort == L"high" && recorded.cardContextK == 90,
              "teams card: the row records the whole face of the card Graph took");

        // 3. Which difference is worth an edit (the card's text differs in every case here).
        const int64_t gap = T::kCardEditGapMs;
        using V = T::CardStepVerdict;
        T::CardStepFacts step;
        step.sinceLastEditMs = gap;
        step.factsChanged = true;
        CHECK(T::DecideCardStep(step) == V::Edit, "teams card: a changed fact is edited");
        step.sinceLastEditMs = gap - 1;
        CHECK(T::DecideCardStep(step) == V::Wait, "teams card: not inside the card's 10-s gap");
        step.sinceLastEditMs = gap;
        step.editQueued = true;
        CHECK(T::DecideCardStep(step) == V::Wait, "teams card: an edit that is on its way is waited for");
        step = T::CardStepFacts{};
        step.sinceLastEditMs = gap;
        step.contextK = 190;
        step.shownContextK = 182;
        CHECK(T::DecideCardStep(step) == V::Leave, "teams card: a context size that ticks while the session works costs no call");
        step.contextK = 182 + Msg::kCardContextStepK;
        CHECK(T::DecideCardStep(step) == V::Edit, "teams card: 25K further it does");
        step.contextK = 150;
        CHECK(T::DecideCardStep(step) == V::Edit, "teams card: a compaction's drop is a step too");
        step.contextK = 190;
        step.contextSettled = true;
        CHECK(T::DecideCardStep(step) == V::Edit, "teams card: a session at rest shows the exact size");
        step.sinceLastEditMs = gap - 1;
        CHECK(T::DecideCardStep(step) == V::Wait, "teams card: inside the card's gap that waits too");
        step = T::CardStepFacts{};
        step.sinceLastEditMs = gap;
        step.contextK = 182;
        step.shownContextK = 182;
        CHECK(T::DecideCardStep(step) == V::Slow, "teams card: the same facts drawn differently go one card at a time");
        step.shownContextK = 0;
        CHECK(T::DecideCardStep(step) == V::Slow, "teams card: a card's first context size goes that way too");
        step.closed = true;
        CHECK(T::DecideCardStep(step) == V::Leave, "teams card: a closed session's card is not written for a drawing");
        step.contextK = 400;
        step.shownContextK = 182;
        step.contextSettled = true;
        CHECK(T::DecideCardStep(step) == V::Leave, "teams card: nor for a number");
        step.factsChanged = true;
        CHECK(T::DecideCardStep(step) == V::Edit, "teams card: only for a fact: it says closed then");

        // 4. The slow lane of drawing-only edits.
        const int64_t laneOpens = Msg::kCardSlowEditsOpenMs;
        const int64_t slowGap = T::kCardSlowEditGapMs;
        CHECK(T::SlowCardEditDue(laneOpens, slowGap, false, gap), "teams card: a drawing-only edit goes when the lane is open and free and both gaps passed");
        CHECK(!T::SlowCardEditDue(laneOpens - 1, slowGap, false, gap), "teams card: not in a run's first minutes");
        CHECK(!T::SlowCardEditDue(laneOpens, slowGap - 1, false, gap), "teams card: not sooner than 10 s after the one before");
        CHECK(!T::SlowCardEditDue(laneOpens, slowGap, true, gap), "teams card: not while one still waits in the outbox");
        CHECK(!T::SlowCardEditDue(laneOpens, slowGap, false, gap - 1), "teams card: not inside the card's own gap");

        // 5. Closed, or only not re-homed yet?
        T::ClosedThreadFacts c;
        c.sinceStartMs = 1000;
        CHECK(!T::ThreadSessionIsClosed(c), "teams card: right after a start a session that is not open is not closed");
        c.seenOpenThisRun = true;
        CHECK(T::ThreadSessionIsClosed(c), "teams card: one that was open in this run and left is");
        c.heldByAWindow = true;
        CHECK(!T::ThreadSessionIsClosed(c), "teams card: a session its window still holds is never closed");
        c = T::ClosedThreadFacts{};
        c.sinceStartMs = T::kStartupCloseHoldMinMs - 1;
        CHECK(!T::ThreadSessionIsClosed(c), "teams card: the hold lasts two minutes");
        c.sinceStartMs = T::kStartupCloseHoldMinMs;
        CHECK(T::ThreadSessionIsClosed(c), "teams card: after it a session that never came back is closed");
        c.windowsRestoring = 1;
        CHECK(!T::ThreadSessionIsClosed(c), "teams card: not while a window still restores its tabs");
        c.sinceStartMs = T::kStartupCloseHoldCapMs;
        CHECK(T::ThreadSessionIsClosed(c), "teams card: a window that never finishes holds nothing past the cap");

        // 6. The card's facts from a session: the minute behind "since", and a closed card's date. The clock is the moment
        //    itself, which is the same local day in every time zone.
        SessionInfo openSession;
        openSession.live = true;
        openSession.state = SessionState::WaitingForInput;
        openSession.turnEndUnixMs = 1'795'000'000'000LL;
        const T::CardFacts openCard = T::CardFactsFromSession(openSession, L"", openSession.turnEndUnixMs);
        SessionInfo closedSession = openSession;
        closedSession.live = false;
        const T::CardFacts closedCard = T::CardFactsFromSession(closedSession, L"", openSession.turnEndUnixMs);
        CHECK(openCard.sinceMinute == openSession.turnEndUnixMs / 60'000 && closedCard.sinceMinute == openCard.sinceMinute, "teams card: the minute behind 'since'");
        CHECK(openCard.sinceWord.size() == 11 && closedCard.sinceWord.size() > 11, "teams card: an open card of today shows the clock time; a closed card names the day too");
        CHECK(T::CardFactsHash(openCard) != T::CardFactsHash(closedCard), "teams card: open and closed are different facts");
        CHECK(T::CardFactsFromSession(openSession, L"", 0).sinceMinute == 0, "teams card: a card with no 'since' has no minute");
    }

    /// <summary>
    /// Pins the tick's rule of TEAMS_CHANNEL.md §15.11 (MirrorReadCanBeSkipped): when a pass of the live mirror may leave a
    /// thread's transcript alone.
    /// </summary>
    void TestTeamsTick()
    {
        T::MirrorFollowFacts f;
        f.watchHealthy = true;
        f.caughtUp = true;
        f.samePath = true;
        f.sameEpoch = true;
        f.sameTranscriptSeq = true;
        f.sinceLastLookMs = T::kMirrorResyncMs - 1;
        CHECK(T::MirrorReadCanBeSkipped(f), "teams tick: nothing was written since a read that reached the end: the transcript is left alone");
        const auto without = [&f](const std::function<void(T::MirrorFollowFacts&)>& change) {
            T::MirrorFollowFacts c = f;
            change(c);
            return !T::MirrorReadCanBeSkipped(c);
        };
        CHECK(without([](T::MirrorFollowFacts& c) { c.watchHealthy = false; }), "teams tick: without a healthy watch every pass asks the file");
        CHECK(without([](T::MirrorFollowFacts& c) { c.caughtUp = false; }), "teams tick: a read that did not reach the end is made again");
        CHECK(without([](T::MirrorFollowFacts& c) { c.holdsSomething = true; }), "teams tick: a held text may become the final reply with no new line: the pass runs");
        CHECK(without([](T::MirrorFollowFacts& c) { c.samePath = false; }), "teams tick: another transcript is read at once");
        CHECK(without([](T::MirrorFollowFacts& c) { c.sameEpoch = false; }), "teams tick: a watch that indexed everything again says nothing about before");
        CHECK(without([](T::MirrorFollowFacts& c) { c.sameTranscriptSeq = false; }), "teams tick: a change the watch counted is read");
        CHECK(without([](T::MirrorFollowFacts& c) { c.sinceLastLookMs = T::kMirrorResyncMs; }), "teams tick: after 30 s the file is asked for whatever the watch says");
        CHECK(!T::MirrorReadCanBeSkipped(T::MirrorFollowFacts{}), "teams tick: with nothing known the transcript is read");
    }

    /// <summary>
    /// Pins the look for a post whose send got no answer (TEAMS_CHANNEL.md §15.10, FindSentPost): which message on a page
    /// of the channel is that post, and which is not.
    /// </summary>
    void TestTeamsSentPost()
    {
        T::Owner owner;
        owner.id = L"owner";
        owner.name = L"Test Owner";
        const std::wstring html = L"<b>\U0001F916 Claude</b><br>All 48 tests pass.";
        const json::Value post = T::BuildPostJson(html, L"", T::AlertKind::None, owner, T::kSignClaude);
        const uint64_t print = T::PostFingerprintOfBody(post);
        CHECK(print != 0 && print == T::PostFingerprint(T::PlainTextFromTeamsHtml(T::SignedPostHtml(html, T::kSignClaude))),
              "teams sent post: a queued post's fingerprint is that of its body as it is sent");
        CHECK(T::PostFingerprintOfBody(json::Value::MkObj()) == 0 && T::PostFingerprintOfBody(json::Value::MkArr()) == 0, "teams sent post: a JSON that is no post has none");
        const json::Value alerting = T::BuildPostJson(html, L"", T::AlertKind::TurnEnd, owner, T::kSignClaude);
        CHECK(T::PostFingerprintOfBody(alerting) != print, "teams sent post: an alert's @mention is part of what is sent, and of its fingerprint");

        const std::wstring sent = post.Find(L"body") ? post.Find(L"body")->StrAt(L"content") : std::wstring{};
        // A chatMessage as Graph lists it, with the members the reader takes.
        const auto message = [](const wchar_t* id, const wchar_t* replyTo, const wchar_t* user, const std::wstring& content, const wchar_t* createdIso, bool deleted = false) {
            json::Value m = json::Value::MkObj();
            m.Set(L"id", json::Value::MkStr(id));
            if (replyTo[0] != L'\0')
            {
                m.Set(L"replyToId", json::Value::MkStr(replyTo));
            }
            m.Set(L"messageType", json::Value::MkStr(L"message"));
            m.Set(L"createdDateTime", json::Value::MkStr(createdIso));
            if (deleted)
            {
                m.Set(L"deletedDateTime", json::Value::MkStr(createdIso));
            }
            json::Value who = json::Value::MkObj();
            who.Set(L"id", json::Value::MkStr(user));
            json::Value from = json::Value::MkObj();
            from.Set(L"user", std::move(who));
            m.Set(L"from", std::move(from));
            json::Value body = json::Value::MkObj();
            body.Set(L"contentType", json::Value::MkStr(L"html"));
            body.Set(L"content", json::Value::MkStr(content));
            m.Set(L"body", std::move(body));
            return m;
        };
        const auto page = [](std::vector<json::Value> messages) {
            json::Value value = json::Value::MkArr();
            for (json::Value& m : messages)
            {
                value.Push(std::move(m));
            }
            json::Value p = json::Value::MkObj();
            p.Set(L"value", std::move(value));
            return p;
        };
        const int64_t began = T::ParseGraphTimeMs(L"2026-12-23T10:00:00.000Z");
        const std::map<std::wstring, int64_t> none;
        const auto idOf = [](const json::Value* m) { return m ? m->StrAt(L"id") : std::wstring{ L"<none>" }; };
        const wchar_t* after = L"2026-12-23T10:00:02.000Z";

        const json::Value there = page({ message(L"501", L"100", L"owner", sent, after) });
        CHECK(idOf(T::FindSentPost(there, L"owner", print, began, none, false)) == L"501", "teams sent post: the owner's signed reply with the post's words, written after the send began, is the post");
        CHECK(T::FindSentPost(there, L"owner", print, began, none, true) == nullptr, "teams sent post: a reply is never a root's post");
        CHECK(T::FindSentPost(there, L"owner", 0, began, none, false) == nullptr && T::FindSentPost(there, L"", print, began, none, false) == nullptr,
              "teams sent post: with no fingerprint or no owner nothing is found");
        CHECK(T::FindSentPost(json::Value::MkObj(), L"owner", print, began, none, false) == nullptr, "teams sent post: a body that is no page holds nothing");
        CHECK(T::FindSentPost(page({ message(L"502", L"100", L"someone-else", sent, after) }), L"owner", print, began, none, false) == nullptr,
              "teams sent post: another user's message is not it");
        CHECK(T::FindSentPost(page({ message(L"503", L"100", L"owner", sent, after, true) }), L"owner", print, began, none, false) == nullptr,
              "teams sent post: a deleted message is not it");
        CHECK(T::FindSentPost(page({ message(L"504", L"100", L"owner", L"<p>Claude All 48 tests pass.</p>", after) }), L"owner", print, began, none, false) == nullptr,
              "teams sent post: the owner's own words with the same letters carry no sign: not it");
        CHECK(T::FindSentPost(page({ message(L"505", L"100", L"owner", L"\U0001F916 <b>Claude</b><br>All 49 tests pass.", after) }), L"owner", print, began, none, false) == nullptr,
              "teams sent post: other words, not it");
        CHECK(T::FindSentPost(page({ message(L"506", L"100", L"owner", sent, L"2026-12-23T09:59:50.000Z") }), L"owner", print, began, none, false) == nullptr,
              "teams sent post: a message written before the send began is not it");
        CHECK(idOf(T::FindSentPost(page({ message(L"507", L"100", L"owner", sent, L"2026-12-23T09:59:56.000Z") }), L"owner", print, began, none, false)) == L"507",
              "teams sent post: Graph's clock is known to a few seconds: 4 s before the send's start still counts");
        const std::map<std::wstring, int64_t> answered{ { L"501", 1 } };
        CHECK(T::FindSentPost(there, L"owner", print, began, answered, false) == nullptr, "teams sent post: a post whose own answer came is another post, however alike");
        const json::Value two = page({ message(L"509", L"100", L"owner", sent, L"2026-12-23T10:00:05.000Z"), message(L"508", L"100", L"owner", sent, after) });
        CHECK(idOf(T::FindSentPost(two, L"owner", print, began, none, false)) == L"508", "teams sent post: of two that fit, the older one is the post");
        const json::Value root = page({ message(L"600", L"", L"owner", sent, after) });
        CHECK(idOf(T::FindSentPost(root, L"owner", print, began, none, true)) == L"600" && T::FindSentPost(root, L"owner", print, began, none, false) == nullptr,
              "teams sent post: a root is looked for among roots only");
    }

    /// <summary>
    /// Pins the row store's document, the rows that leave it, each thread's own posts, the card's footer and a lost store's
    /// threads found again (TEAMS_CHANNEL.md §15.11). The store's file itself (Msg::StateDb) is the Telegram bot's, with tests
    /// of its own (tests_messaging_statedb.cpp); what the service does with it runs in tests_teams_service.cpp.
    /// </summary>
    void TestTeamsRowStore()
    {
        const int64_t day = 24LL * 3'600'000;

        // 1. The document cut into rows: one per thread, keyed by its session; a change touches the rows it belongs to.
        {
            T::ChannelState s;
            s.teamId = L"team";
            s.channelId = L"c";
            s.legendId = L"100";
            s.deltaLink = L"link-1";
            for (const wchar_t* sessionId : { L"sid-a", L"sid-b", L"sid-c" })
            {
                T::Thread t;
                t.sessionId = sessionId;
                t.rootId = std::wstring{ L"root-" } + sessionId;
                s.threads[t.sessionId] = t;
            }
            const Msg::StateDbRows rows = Msg::SplitStateDocument(T::ChannelStateToJson(s));
            CHECK(rows.topics.size() == 3 && rows.topics[0].key == L"sid-a" && rows.topics[1].key == L"sid-b" && rows.topics[2].key == L"sid-c",
                  "teams store: the document is cut into one row per thread, keyed by its session");
            CHECK(rows.head.find(L"root-sid-a") == std::wstring::npos && rows.head.find(L"link-1") != std::wstring::npos,
                  "teams store: the head row holds the delta link, and no thread");
            std::unordered_map<std::wstring, Msg::StateDbRowStamp> stored;
            for (const Msg::StateDbRow& row : rows.topics)
            {
                stored[row.key] = Msg::StampStateDbText(row.text);
            }
            const Msg::StateDbRowStamp storedHead = Msg::StampStateDbText(rows.head);
            const auto planOf = [&stored, &storedHead](const T::ChannelState& changed) {
                return Msg::PlanStateDbWrite(Msg::SplitStateDocument(T::ChannelStateToJson(changed)), true, storedHead, stored);
            };
            CHECK(planOf(s).Empty(), "teams store: a save of an unchanged state writes nothing");
            T::ChannelState moved = s;
            moved.threads[L"sid-b"].transcriptOffset = 4096;
            CHECK(!planOf(moved).writeHead && planOf(moved).upserts == std::vector<size_t>{ 1 } && planOf(moved).deletes.empty(),
                  "teams store: a thread's cursor that moved is one row (v1 wrote the whole file)");
            T::ChannelState posted = s;
            T::NoteOwnPost(posted.threads[L"sid-b"].ownPosts, L"9001", 5);
            CHECK(!planOf(posted).writeHead && planOf(posted).upserts == std::vector<size_t>{ 1 },
                  "teams store: a post into a thread is noted in that thread's row, and the head stays as it is (v1: the head's journal of every post)");
            T::ChannelState polled = s;
            polled.deltaLink = L"link-2";
            CHECK(planOf(polled).writeHead && planOf(polled).upserts.empty(), "teams store: a poll's new link is the head row alone");
            T::ChannelState gone = s;
            gone.threads.erase(L"sid-c");
            CHECK(!planOf(gone).writeHead && planOf(gone).upserts.empty() && planOf(gone).deletes == std::vector<std::wstring>{ L"sid-c" },
                  "teams store: a row that left the state is deleted from the store");
        }

        // 2. The list's name before the row store is still read, a finished row with no close time takes its finish as the
        //    close, and the head's old journal is a member this build knows: no save carries it on.
        {
            const auto old = json::Parse(L"{\"version\":1,\"teamId\":\"team\",\"channelId\":\"c\",\"ownPosts\":[{\"id\":\"1\",\"t\":2}],"
                                         L"\"threads\":[{\"sessionId\":\"sid-9\",\"rootId\":\"900\",\"closedShownMs\":77}]}");
            const auto oldState = old ? T::ChannelStateFromJson(*old) : std::nullopt;
            CHECK(oldState && oldState->threads.count(L"sid-9") == 1 && oldState->threads.at(L"sid-9").closedAtMs == 77,
                  "teams store: a list named threads is read, and a finished row with no close time counts its 30 days from the finish");
            if (old && oldState)
            {
                StateCompat::LookedKeys looked;
                json::Value roundTrip;
                {
                    StateCompat::ObserveLookups observe{ looked };
                    if (const auto again = T::ChannelStateFromJson(*old))
                    {
                        roundTrip = T::ChannelStateToJson(*again);
                    }
                }
                CHECK(StateCompat::ExtractResidue(*old, roundTrip, true, &looked).empty(),
                      "teams store: the head's old journal and the list's old name are members this build knows: no save carries them on");
            }
        }

        // 3. A closed session's row leaves 30 days after the session was found closed; an open one's never.
        {
            const int64_t now = 1'795'000'000'000LL;
            T::ChannelState c;
            const auto add = [&c](const wchar_t* sessionId, int64_t closedAtMs) {
                T::Thread t;
                t.sessionId = sessionId;
                t.rootId = std::wstring{ L"root-" } + sessionId;
                t.closedAtMs = closedAtMs;
                c.threads[t.sessionId] = t;
                T::Watched w;
                w.messageId = std::wstring{ L"watch-" } + sessionId;
                w.sessionId = sessionId;
                c.watched.push_back(w);
            };
            add(L"open", 0);
            add(L"closed-today", now - day);
            add(L"closed-at-the-keep", now - T::kClosedThreadKeepMs);
            add(L"closed-long-ago", now - T::kClosedThreadKeepMs - 1);
            T::Watched legendWatch;
            legendWatch.messageId = L"watch-legend"; // names no session: it stays
            c.watched.push_back(legendWatch);
            CHECK(T::kClosedThreadKeepMs == 30 * day, "teams store: a closed session's row is kept 30 days");
            const std::vector<std::wstring> left = T::DropExpiredClosedThreads(c, now);
            CHECK(left == std::vector<std::wstring>{ L"closed-long-ago" } && c.threads.size() == 3 && c.threads.count(L"closed-long-ago") == 0,
                  "teams store: the row of a session closed more than 30 days ago leaves; one closed exactly 30 days ago, one closed today and an open one stay");
            CHECK(c.watched.size() == 4 && std::none_of(c.watched.begin(), c.watched.end(), [](const T::Watched& w) { return w.sessionId == L"closed-long-ago"; }),
                  "teams store: the watches of a row that left go with it, and no other watch");
            CHECK(T::DropExpiredClosedThreads(c, now).empty(), "teams store: a second pass drops nothing");
        }

        // 4. A thread's own posts: noted, bounded, taken out by the read that met them, and the reader's fourth test.
        {
            std::map<std::wstring, int64_t> own;
            T::NoteOwnPost(own, L"", 5);
            CHECK(own.empty(), "teams store: a post with no id is not noted");
            T::NoteOwnPost(own, L"a", 10, 2);
            T::NoteOwnPost(own, L"b", 20, 2);
            T::NoteOwnPost(own, L"c", 30, 2);
            CHECK(own.size() == 2 && own.count(L"a") == 0 && own.count(L"b") == 1 && own.count(L"c") == 1, "teams store: at its bound the list drops its OLDEST post");
            const std::vector<T::SeenReply> seen{ T::SeenReply{ L"b", 20, T::InboundKind::Tool } };
            CHECK(T::ForgetReadOwnPosts(own, seen, 0) && own.size() == 1 && own.count(L"c") == 1, "teams store: a post that a read met leaves the list (the thread's memory has it)");
            T::NoteOwnPost(own, L"d", 0); // Graph did not say when
            CHECK(T::ForgetReadOwnPosts(own, {}, 31) && own.count(L"c") == 0 && own.count(L"d") == 1,
                  "teams store: a post under the thread's floor leaves the list; one with no time stays until a read meets it");
            CHECK(!T::ForgetReadOwnPosts(own, {}, 31), "teams store: nothing more to take out");
            T::InboundMessage m;
            m.id = L"d";
            m.fromUserId = L"owner";
            m.messageType = L"message";
            m.text = L"a reply that starts with no sign";
            CHECK(T::ClassifyInbound(m, L"owner", own, L"") == T::InboundKind::Own && T::ClassifyInbound(m, L"owner", {}, L"") == T::InboundKind::Owner,
                  "teams store: a reply whose id is in its thread's list is Agentmaster's, whatever its text starts with");
        }

        // 5. The card's footer: written last, read back from the last line whatever stands above it.
        const T::InstallIdentity install = T::InstallIdentityOf(L"WORK-PC", L"C:\\Users\\me\\.agentmaster");
        const std::wstring sessionId = L"9f8e7d6c-1111-2222-3333-444444444444";
        const std::wstring footer = T::CardFooterText(install, sessionId);
        CHECK(footer == install.label + L" · " + install.id + L" · session 9f8e7d6c", "teams footer: the install's label and id, and the session's first 8 characters");
        T::CardFacts f;
        f.state = SessionState::Idle;
        f.title = L"a title · session with words";
        f.firstPrompt = L"fix it\nand say · session 00000000";
        f.footer = footer;
        const std::wstring plain = T::PlainTextFromTeamsHtml(T::SignedPostHtml(T::BuildCardHtml(f)));
        const std::optional<T::CardFooter> parsed = T::ParseCardFooter(plain);
        CHECK(parsed && parsed->installId == install.id && parsed->label == install.label && parsed->sessionPrefix == L"9f8e7d6c",
              "teams footer: read back from the card's LAST line, whatever a title or a first prompt says above it");
        CHECK(!T::ParseCardFooter(L"\u2699\uFE0F a card with no footer\nits legend line"), "teams footer: a card with no footer has none");
        CHECK(!T::ParseCardFooter(L"label · 1a2b3c4d · session "), "teams footer: a footer with no session is none");
        CHECK(!T::ParseCardFooter(L"label · 1A2B3C4D · session 9f8e7d6c") && !T::ParseCardFooter(L"label · 1a2b3c · session 9f8e7d6c"),
              "teams footer: the install's id is 8 lower-case hex digits");
        CHECK(!T::ParseCardFooter(L" · 1a2b3c4d · session 9f8e7d6c") && !T::ParseCardFooter(L"1a2b3c4d · session 9f8e7d6c"), "teams footer: a footer with no label is none");
        CHECK(!T::ParseCardFooter(L"label · 1a2b3c4d · session 9f8e7d6c1"), "teams footer: more than 8 session characters is no footer of ours");
        {
            std::wstring stored = L"PC · profile · 1a2b3c4d · session 9f8e7d6c";
            std::replace(stored.begin(), stored.end(), L' ', L'\x00A0'); // Teams may store a space as a no-break space
            const auto fromStored = T::ParseCardFooter(stored);
            CHECK(fromStored && fromStored->installId == L"1a2b3c4d" && fromStored->sessionPrefix == L"9f8e7d6c" && fromStored->label == L"PC · profile",
                  "teams footer: no-break spaces read like spaces");
            const auto shortId = T::ParseCardFooter(L"PC · profile · 1a2b3c4d · session sid-9");
            CHECK(shortId && shortId->sessionPrefix == L"sid-9" && T::CardFooterText(install, L"sid-9").find(L"session sid-9") != std::wstring::npos,
                  "teams footer: a session id shorter than 8 characters is written and read whole");
        }
        CHECK(!T::CardSaysClosed(plain), "teams footer: an open session's card does not say closed");
        CHECK(T::CardFirstPromptOf(plain) == L"fix it\nand say · session 00000000", "teams footer: the first prompt is what stands between its lead and the card's last two lines");
        {
            T::CardFacts closedCard = f;
            closedCard.live = false;
            closedCard.firstPrompt = std::wstring(T::kCardFirstPromptMaxChars + 10, L'x');
            const std::wstring closedPlain = T::PlainTextFromTeamsHtml(T::SignedPostHtml(T::BuildCardHtml(closedCard)));
            CHECK(T::CardSaysClosed(closedPlain), "teams footer: a closed session's card says closed on its first line");
            CHECK(T::CardFirstPromptOf(closedPlain) == std::wstring(T::kCardFirstPromptMaxChars, L'x'), "teams footer: the card's own notice of a cut prompt is not the owner's words");
            T::CardFacts plainCard = f;
            plainCard.firstPrompt.clear();
            CHECK(T::CardFirstPromptOf(T::PlainTextFromTeamsHtml(T::SignedPostHtml(T::BuildCardHtml(plainCard)))).empty(), "teams footer: a card with no first prompt gives none");
            CHECK(T::CardFirstPromptOf(std::wstring{ L"\u2699\uFE0F state\n" } + std::wstring{ T::kCardFirstPromptLead } + L"words\nnot the legend line\nfooter").empty(),
                  "teams footer: a card whose lines are not where they are expected gives no first prompt (never a wrong one)");
        }

        // 6. Whose card a root is.
        T::InboundMessage root;
        root.id = L"700";
        root.fromUserId = L"owner";
        root.messageType = L"message";
        root.text = plain;
        root.subject = L"the card's subject";
        root.webUrl = L"https://teams.example/l/700";
        root.createdMs = 1000;
        root.modifiedMs = 2000;
        root.reactions = { R(T::kEmojiEsc, L"owner", 7) };
        CHECK(T::OwnCardFooter(root, L"owner", install.id).has_value(), "teams adopt: the owner's signed root with this install's footer is one of its cards");
        CHECK(!T::OwnCardFooter(root, L"owner", L"ffffffff"), "teams adopt: another install's card is not");
        CHECK(!T::OwnCardFooter(root, L"someone-else", install.id) && !T::OwnCardFooter(root, L"", install.id), "teams adopt: another user's root, or an owner nobody knows, is not");
        {
            T::InboundMessage reply = root;
            reply.replyToId = L"1";
            T::InboundMessage deleted = root;
            deleted.deleted = true;
            T::InboundMessage systemMessage = root;
            systemMessage.messageType = L"systemEventMessage";
            T::InboundMessage unsignedRoot = root;
            unsignedRoot.text = T::PlainTextFromTeamsHtml(T::BuildCardHtml(f)); // the same lines with no sign: the owner's own post that quotes a card
            CHECK(!T::OwnCardFooter(reply, L"owner", install.id) && !T::OwnCardFooter(deleted, L"owner", install.id) && !T::OwnCardFooter(systemMessage, L"owner", install.id) &&
                      !T::OwnCardFooter(unsignedRoot, L"owner", install.id),
                  "teams adopt: a reply, a deleted root, a system message and a root with no sign are no cards");
            T::InboundMessage search;
            search.fromUserId = L"owner";
            search.messageType = L"message";
            search.subject = std::wstring{ T::kSearchSubject };
            search.text = L"\u2699\uFE0F Ask here";
            T::InboundMessage searchOfAnother = search;
            searchOfAnother.fromUserId = L"someone-else";
            CHECK(T::IsSearchRoot(search, L"owner") && !T::IsSearchRoot(root, L"owner") && !T::IsSearchRoot(searchOfAnother, L"owner") && !T::IsSearchRoot(search, L""),
                  "teams adopt: a Search root is the owner's signed root with the Search subject");
        }

        // 7. Candidates: the youngest card of a session is its thread; the same card listed again replaces itself.
        std::map<std::wstring, T::AdoptCandidate> candidates;
        if (parsed)
        {
            T::NoteAdoptCandidate(candidates, *parsed, root);
            T::InboundMessage younger = root;
            younger.id = L"701";
            younger.createdMs = 5000;
            T::NoteAdoptCandidate(candidates, *parsed, younger);
            T::InboundMessage older = root;
            older.id = L"699";
            older.createdMs = 500;
            T::NoteAdoptCandidate(candidates, *parsed, older);
            CHECK(candidates.size() == 1 && candidates.count(L"9f8e7d6c") == 1 && candidates.at(L"9f8e7d6c").rootId == L"701", "teams adopt: of several cards of one session the youngest is kept");
            T::InboundMessage edited = younger;
            edited.subject = L"another subject";
            T::NoteAdoptCandidate(candidates, *parsed, edited);
            const T::AdoptCandidate& kept = candidates.at(L"9f8e7d6c");
            CHECK(kept.rootId == L"701" && kept.subject == L"another subject" && kept.createdMs == 5000 && kept.changedMs == 2000 && !kept.saysClosed &&
                      kept.firstPrompt == L"fix it\nand say · session 00000000" && kept.reactions.size() == 1 && kept.webUrl == L"https://teams.example/l/700",
                  "teams adopt: the same card listed again replaces itself, and a candidate keeps what the card shows");
        }

        // 8. Whose session: the registry's ids by their first 8 characters.
        {
            const auto index = T::SessionPrefixIndex({ sessionId, L"9f8e7d6c-ffff", L"abcdef01-1", L"", L"short" });
            CHECK(index.size() == 3 && index.at(L"9f8e7d6c").count == 2 && index.at(L"abcdef01").count == 1 && index.at(L"abcdef01").id == L"abcdef01-1" &&
                      index.at(L"short").count == 1 && index.count(L"") == 0,
                  "teams adopt: sessions are looked up by their first 8 characters; an id shorter than that by all of it");
        }

        // 9. Whether a card becomes its session's thread now.
        {
            T::AdoptFacts a;
            a.graphNowMs = 100 * day;
            CHECK(T::DecideAdoption(a) == T::AdoptVerdict::Wait, "teams adopt: a card whose session the registry does not know waits (the fleet loads after the connector starts)");
            a.sessionsWithPrefix = 2;
            CHECK(T::DecideAdoption(a) == T::AdoptVerdict::Drop, "teams adopt: a card whose characters two sessions share belongs to nobody");
            a.sessionsWithPrefix = 1;
            a.sessionHasThread = true;
            CHECK(T::DecideAdoption(a) == T::AdoptVerdict::Drop, "teams adopt: a session that has a thread takes no card");
            a.sessionHasThread = false;
            a.sessionOpen = true;
            a.cardChangedMs = 1;
            CHECK(T::DecideAdoption(a) == T::AdoptVerdict::Adopt, "teams adopt: an open session takes its card back whatever the card's age");
            a.sessionOpen = false;
            a.cardChangedMs = a.graphNowMs - T::kClosedThreadKeepMs;
            CHECK(T::DecideAdoption(a) == T::AdoptVerdict::Adopt, "teams adopt: a closed session takes back a card that is not older than a closed row is kept");
            a.cardChangedMs = a.graphNowMs - T::kClosedThreadKeepMs - 1;
            CHECK(T::DecideAdoption(a) == T::AdoptVerdict::Wait, "teams adopt: a closed session's older card waits (its row would have left the store)");
            a.cardChangedMs = 0;
            CHECK(T::DecideAdoption(a) == T::AdoptVerdict::Adopt, "teams adopt: a card whose time is not known counts as young");
        }

        // 10. The row of an adopted thread, and the card's step for it.
        if (candidates.count(L"9f8e7d6c") == 1)
        {
            const T::Thread row = T::AdoptedThread(sessionId, candidates.at(L"9f8e7d6c"), 9'000);
            CHECK(row.sessionId == sessionId && row.rootId == L"701" && row.webUrl == L"https://teams.example/l/700" && row.createdMs == 5000,
                  "teams adopt: the row is the session's, with the card as its root");
            CHECK(row.adopted && !row.adoptedClosed && row.cardHash == 0 && row.cardFactsHash == 0 && row.stateLine == L"another subject",
                  "teams adopt: what the card shows is not known, but for its state line and whether it said closed");
            CHECK(row.historyDone && row.mirrorFromEnd && row.transcriptOffset == 0 && row.transcriptPath.empty(),
                  "teams adopt: the history counts as replayed, and the mirror takes the transcript up at its end");
            CHECK(row.floorMs == 9'000 && row.seen.empty() && row.rootReactions.size() == 1, "teams adopt: nothing written before now is read, and an emoji that is on the card already is no action");
            CHECK(row.firstPrompt == L"fix it\nand say · session 00000000", "teams adopt: the first prompt the card shows stays on it");
            T::Thread recorded = row;
            T::CardFace face;
            face.hash = 5;
            face.factsHash = 6;
            face.subject = L"s";
            T::RecordCardFace(recorded, face);
            CHECK(!recorded.adopted && !recorded.adoptedClosed && recorded.cardHash == 5 && recorded.cardFactsHash == 6 && recorded.stateLine == L"s",
                  "teams adopt: the first card Graph takes makes the row a row like any other");
        }
        {
            const int64_t longAgo = 3'600'000;
            using V = T::CardStepVerdict;
            CHECK(T::AdoptedCardVerdict(true, false, false, false, longAgo) == V::Wait, "teams adopt: an edit on its way is waited for");
            CHECK(T::AdoptedCardVerdict(false, false, true, false, longAgo) == V::Edit, "teams adopt: a wrong state line is edited now");
            CHECK(T::AdoptedCardVerdict(false, true, false, true, longAgo) == V::Edit, "teams adopt: a closed session whose card does not say so is edited now");
            CHECK(T::AdoptedCardVerdict(false, true, false, false, longAgo) == V::Edit, "teams adopt: an open session whose card says closed is edited now");
            CHECK(T::AdoptedCardVerdict(false, false, true, false, 0) == V::Wait, "teams adopt: inside the card's gap the edit waits");
            CHECK(T::AdoptedCardVerdict(false, true, true, false, longAgo) == V::Slow, "teams adopt: an open session's card that is right is redrawn one card at a time");
            CHECK(T::AdoptedCardVerdict(false, true, true, true, longAgo) == V::Leave, "teams adopt: a closed session's card that is right is final");
        }

        // 11. A run that ended in the middle of the read for its cards starts that read over.
        {
            T::ChannelState r;
            r.deltaLink = L"a link";
            CHECK(!T::ResetForAdoption(r) && r.deltaLink == L"a link", "teams adopt: a state that reads no cards keeps its link");
            r.adopting = true;
            CHECK(T::ResetForAdoption(r) && r.deltaLink.empty() && r.adopting, "teams adopt: a read for the cards that a run left unfinished starts over");
            CHECK(!T::ResetForAdoption(r), "teams adopt: a link that is empty already is no change");
        }

        // 12. Where a mirror that takes a transcript up at its end starts: after the last COMPLETE line.
        CHECK(T::OffsetAfterLastLineBreak("ab\ncd\nef", 100) == 106 && T::OffsetAfterLastLineBreak("ab\n", 0) == 3, "teams adopt: the byte after the tail's last line break");
        CHECK(T::OffsetAfterLastLineBreak("abc", 7) == -1 && T::OffsetAfterLastLineBreak("", 7) == -1, "teams adopt: a tail with no line break has no such byte");

        // 13. The footer is part of the card's text and no fact of the card.
        {
            T::CardFacts g;
            g.title = L"t";
            const uint64_t factsBefore = T::CardFactsHash(g);
            const std::wstring bodyBefore = T::BuildCardHtml(g);
            g.footer = footer;
            const std::wstring bodyAfter = T::BuildCardHtml(g);
            const std::wstring lastWords = L"session 9f8e7d6c</span>";
            CHECK(T::CardFactsHash(g) == factsBefore && bodyAfter != bodyBefore && bodyAfter.size() > lastWords.size() &&
                      bodyAfter.compare(bodyAfter.size() - lastWords.size(), lastWords.size(), lastWords) == 0,
                  "teams footer: the footer ends the card's body, and is no fact of the card");
        }
    }

    /// <summary>A question for the question tests: its header, its text and its options' labels.</summary>
    /// <param name="header">The header ("" = none).</param>
    /// <param name="text">The question's text (the key of its answer).</param>
    /// <param name="labels">The options' labels, in order.</param>
    /// <param name="multiSelect">It takes several picks.</param>
    /// <returns>The question (no descriptions, no previews: a test adds what it needs).</returns>
    /// <exception cref="std::bad_alloc">If the question cannot be allocated.</exception>
    Msg::AskQuestion Question(const std::wstring& header, const std::wstring& text, const std::vector<std::wstring>& labels, bool multiSelect = false)
    {
        Msg::AskQuestion q;
        q.header = header;
        q.question = text;
        q.multiSelect = multiSelect;
        for (const std::wstring& label : labels)
        {
            Msg::AskOption option;
            option.label = label;
            q.options.push_back(std::move(option));
        }
        return q;
    }

    /// <summary>The answer a decision line carries for one question (the hook's ALLOW line, read back as JSON).</summary>
    /// <param name="line">The decision line (ASCII JSON: BuildAskAllowLine).</param>
    /// <param name="question">The question's text.</param>
    /// <returns>The answer; "" when the line is no allow line or holds no answer for the question.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring DecisionAnswer(const std::string& line, const std::wstring& question)
    {
        const auto root = json::Parse(std::wstring{ line.begin(), line.end() }); // ASCII only: each byte is its character
        const json::Value* hook = root ? root->Find(L"hookSpecificOutput") : nullptr;
        const json::Value* decision = hook ? hook->Find(L"decision") : nullptr;
        const json::Value* updated = decision && decision->StrAt(L"behavior") == L"allow" ? decision->Find(L"updatedInput") : nullptr;
        const json::Value* answers = updated ? updated->Find(L"answers") : nullptr;
        return answers ? answers->StrAt(question) : std::wstring{};
    }

    /// <summary>
    /// Pins section 27 (TEAMS_CHANNEL.md §15.12): Claude's questions answered from Teams — which dialog has the answers
    /// step, the legend line, a question as a reply, the step, a typed reply read and applied, a pick applied, the decision,
    /// the watches' payload, where an answer came from; the live mirror's held question and its answer's note; the
    /// approval notice with the screen; the raw Enter's words; and when the question hook is wanted.
    /// </summary>
    void TestTeamsQuestions()
    {
        const std::wstring::size_type npos = std::wstring::npos;
        const Msg::AskQuestion color = Question(L"Color", L"Which color?", { L"Red", L"Blue", L"Green" });
        const Msg::AskQuestion extras = Question(L"Extras", L"Which extras?", { L"A", L"B", L"C" }, true);
        Msg::AskQuestion preview = Question(L"Layout", L"Which layout?", { L"Left", L"Right" });
        preview.previewLayout = true;
        preview.options[0].preview = L"+--+\n|  |";
        preview.options[0].previewKind = ClaudePreviewKind::Full;
        preview.options[1].preview = L"x";
        preview.options[1].previewKind = ClaudePreviewKind::Withheld;

        // 1. Which dialog ends with the answers step.
        CHECK(!T::QuestionDialogHasStep({ color }) && !T::QuestionDialogHasStep({ preview }) && !T::QuestionDialogHasStep({}),
              "teams ask: one question of one pick has no step: the tap answers it");
        CHECK(T::QuestionDialogHasStep({ color, extras }) && T::QuestionDialogHasStep({ extras }), "teams ask: several questions, or a question of several picks, end with the step");

        // 2. The legend line: which emoji pick, how words are written for THIS question, the PC's dialog.
        {
            const std::wstring one = T::QuestionLegendLine(color, 0, 1);
            CHECK(one.rfind(T::KeycapEmoji(1), 0) == 0 && one.find(T::KeycapEmoji(3) + L" pick ") != npos && one.find(T::KeycapEmoji(4)) == npos,
                  "teams ask: the legend names the first and the last number emoji of the question");
            CHECK(one.find(L"reply with words for your own answer") != npos && one.find(L": words") == npos, "teams ask: one question takes words with no number in front");
            CHECK(one.size() > 25 && one.compare(one.size() - 25, 25, L"the PC's dialog works too") == 0, "teams ask: the legend ends with the PC's dialog");
            const std::wstring second = T::QuestionLegendLine(extras, 1, 2);
            CHECK(second.find(L" pick one or more ") != npos && second.find(L"2: words") != npos && second.find(L"to add your own answer") != npos,
                  "teams ask: a question of several picks, in a dialog of several questions, takes \"2: words\"");
            const std::wstring note = T::QuestionLegendLine(preview, 0, 1);
            CHECK(note.find(L"to add a note") != npos && note.find(std::wstring{ T::kEmojiYes } + L" here sends a note alone") != npos,
                  "teams ask: a preview question's words are its note, and one such question says how a note alone is sent");
            CHECK(T::QuestionLegendLine(preview, 0, 2).find(L"sends a note alone") == npos, "teams ask: in a dialog with a step the step sends");
            CHECK(T::QuestionLegendLine(Question(L"", L"Sure?", { L"Yes" }), 0, 1).rfind(T::KeycapEmoji(1) + L" pick ", 0) == 0, "teams ask: one option is one emoji");
            CHECK(T::QuestionLegendLine(Question(L"", L"Say it", {}), 0, 1).rfind(L"reply with words", 0) == 0, "teams ask: a question with no option takes words only");
        }

        // 3. A question as a reply: Claude's sign, "(n of m)", the legend ABOVE the question, the options numbered.
        {
            const std::wstring post = T::AskQuestionPostHtml(extras, 1, 2);
            CHECK(T::SignOf(T::PlainTextFromTeamsHtml(post)) == T::kSignClaude, "teams ask: the reply carries Claude's sign (Claude asks)");
            CHECK(post.find(L"<b>Claude asks</b> (2 of 2)<br><i>") != npos, "teams ask: line 1 says which question of how many, and the legend follows");
            CHECK(post.find(L"<br><i>") != npos && post.find(L"<br><b>Extras: Which extras?</b>") != npos && post.find(L"<br><i>") < post.find(L"<br><b>Extras: Which extras?</b>"),
                  "teams ask: the legend stands above the question (D-C15)");
            CHECK(post.find(L"<br>1. <b>A</b><br>2. <b>B</b><br>3. <b>C</b>") != npos, "teams ask: the options are numbered as the emoji name them");
            const std::wstring single = T::AskQuestionPostHtml(color, 0, 1);
            CHECK(single.find(L"<b>Claude asks</b><br><i>") != npos && single.find(L" of 1)") == npos, "teams ask: one question has no \"(1 of 1)\"");
            Msg::AskQuestion described = color;
            described.header.clear();
            described.question = L"Which <one>?";
            described.options[0].description = L"warm & bright";
            const std::wstring withText = T::AskQuestionPostHtml(described, 0, 1);
            CHECK(withText.find(L"<br><b>Which &lt;one&gt;?</b>") != npos && withText.find(L"warm &amp; bright") != npos, "teams ask: the question and a description are escaped");
            const std::wstring withPreview = T::AskQuestionPostHtml(preview, 0, 1);
            CHECK(withPreview.find(L"<pre>+--+\n|  |</pre>") != npos, "teams ask: a preview is a block of its own, its line breaks kept");
            CHECK(withPreview.find(Msg::TgEscapeHtml(Msg::kAskWithheldPreviewText)) != npos, "teams ask: a withheld preview says so, in the PC's words");
            Msg::AskQuestion longPreview = preview;
            longPreview.options[0].preview = std::wstring(2000, L'x');
            const std::wstring cut = T::AskQuestionPostHtml(longPreview, 0, 1);
            CHECK(cut.find(std::wstring(T::kQuestionPreviewMaxChars, L'x') + L"\n") != npos && cut.find(std::wstring(T::kQuestionPreviewMaxChars + 1, L'x')) == npos,
                  "teams ask: a long preview is cut");
        }

        // 4. The answers step.
        {
            T::QuestionAnswers a;
            a.questions = { color, extras };
            a.choices.resize(2);
            std::wstring step = T::QuestionStepHtml(a);
            CHECK(step.find(L"<b>Your answers</b> (0 of 2)") != npos && step.find(L"<br>1. Color") != npos && step.find(L"<br>2. Extras") != npos &&
                      step.find(L"<i>no answer yet</i>") != npos,
                  "teams ask: the step lists every question, an open one as \"no answer yet\"");
            CHECK(step.find(T::kEmojiYes) != npos && step.find(T::kEmojiNo) != npos && step.find(L"send them") != npos && step.find(L"cancel the question") != npos,
                  "teams ask: the step says what its two emoji do");
            CHECK(T::SignOf(T::PlainTextFromTeamsHtml(T::SignedPostHtml(step))) == T::kSignAgentmaster, "teams ask: the step is Agentmaster's post");
            a.choices[0].picks = { 1 };
            a.choices[1].picks = { 2, 0 };
            a.choices[1].otherText = L"my <own>";
            step = T::QuestionStepHtml(a);
            CHECK(step.find(L"(2 of 2)") != npos && step.find(L"<b>Blue</b>") != npos && step.find(L"<b>C, A, my &lt;own&gt;</b>") != npos && step.find(L"no answer yet") == npos,
                  "teams ask: the step shows each answer as Claude gets it (several picks in tick order, the owner's words last)");
            T::QuestionAnswers noted;
            noted.questions = { preview };
            noted.choices.resize(1);
            noted.choices[0].note = L"  wider  ";
            const std::wstring noteStep = T::QuestionStepHtml(noted);
            CHECK(noteStep.find(L"(1 of 1)") != npos && noteStep.find(L"\U0001F4DD wider") != npos, "teams ask: a preview question's note is shown, and a note alone is an answer");
            T::QuestionAnswers longAnswer;
            longAnswer.questions = { color };
            longAnswer.choices.resize(1);
            longAnswer.choices[0].otherText = std::wstring(1000, L'z');
            CHECK(T::QuestionStepHtml(longAnswer).find(std::wstring(T::kQuestionStepAnswerMaxChars, L'z')) == npos, "teams ask: a long answer is cut in the step (it goes to Claude whole)");
        }

        // 5. A typed reply, read.
        {
            T::QuestionReply r = T::ParseQuestionReply(L"  2: plus my own  ", 3);
            CHECK(r.question == 1 && r.words == L"plus my own" && r.picks.empty(), "teams ask: \"2: words\" names question 2 and leaves the words");
            r = T::ParseQuestionReply(L"just words", 3);
            CHECK(r.question == T::kNoQuestion && r.words == L"just words" && r.picks.empty(), "teams ask: words alone name no question");
            r = T::ParseQuestionReply(L"1,3", 3);
            CHECK(r.question == T::kNoQuestion && r.picks == std::vector<int>({ 1, 3 }), "teams ask: \"1,3\" is two option numbers");
            r = T::ParseQuestionReply(L"2: 1 3", 3);
            CHECK(r.question == 1 && r.picks == std::vector<int>({ 1, 3 }) && r.words == L"1 3", "teams ask: \"2: 1 3\" names question 2 and two options");
            r = T::ParseQuestionReply(L"2:30 works for me", 3);
            CHECK(r.question == T::kNoQuestion && r.words == L"2:30 works for me" && r.picks.empty(), "teams ask: a time is no question's number");
            r = T::ParseQuestionReply(L"10: I am not sure", 2);
            CHECK(r.question == T::kNoQuestion && r.words == L"10: I am not sure" && r.picks.empty(), "teams ask: a number that names no question of the dialog is part of the words");
            r = T::ParseQuestionReply(L"4: x", 3);
            CHECK(r.question == T::kNoQuestion && r.words == L"4: x", "teams ask: no question 4 in a dialog of three");
            r = T::ParseQuestionReply(L"0: x", 3);
            CHECK(r.question == T::kNoQuestion, "teams ask: no question 0");
            r = T::ParseQuestionReply(L"3:", 3);
            CHECK(r.question == 2 && r.words.empty() && r.picks.empty(), "teams ask: a number and a colon alone carry no words");
            r = T::ParseQuestionReply(L"2024", 3);
            CHECK(r.picks.empty() && r.words == L"2024", "teams ask: a year is no option number");
            r = T::ParseQuestionReply(L"2 apples", 3);
            CHECK(r.question == T::kNoQuestion && r.picks.empty() && r.words == L"2 apples", "teams ask: a number followed by words is words");
            r = T::ParseQuestionReply(L"   ", 3);
            CHECK(r.question == T::kNoQuestion && r.picks.empty() && r.words.empty(), "teams ask: a blank reply is nothing");
        }

        // 6. A pick applied.
        {
            T::QuestionAnswers one;
            one.questions = { color };
            one.choices.resize(1);
            T::QuestionAct act = T::ApplyQuestionPick(one, 0, 2);
            CHECK(act.changed && act.send && one.choices[0].picks == std::vector<size_t>({ 1 }), "teams ask: one question, one pick: the tap answers it at once");
            act = T::ApplyQuestionPick(one, 0, 9);
            CHECK(!act.changed && !act.send && !act.say.empty() && one.choices[0].picks == std::vector<size_t>({ 1 }), "teams ask: a number the question has no option for changes nothing, and says so");
            act = T::ApplyQuestionPick(one, 5, 1);
            CHECK(!act.changed && !act.send, "teams ask: a question the dialog does not have changes nothing");
            T::QuestionAnswers two;
            two.questions = { color, extras };
            two.choices.resize(2);
            act = T::ApplyQuestionPick(two, 0, 1);
            CHECK(act.changed && !act.send && two.choices[0].picks == std::vector<size_t>({ 0 }), "teams ask: in a dialog with a step a pick only changes the answers");
            two.choices[0].otherText = L"mine";
            act = T::ApplyQuestionPick(two, 0, 3);
            CHECK(two.choices[0].picks == std::vector<size_t>({ 2 }) && two.choices[0].otherText.empty(), "teams ask: a pick replaces a pick, and the owner's own words");
            T::ApplyQuestionPick(two, 1, 3);
            T::ApplyQuestionPick(two, 1, 1);
            CHECK(two.choices[1].picks == std::vector<size_t>({ 2, 0 }), "teams ask: several picks are kept in tick order");
            act = T::ApplyQuestionPick(two, 1, 3);
            CHECK(act.changed && !act.send && two.choices[1].picks == std::vector<size_t>({ 0 }), "teams ask: a number set again takes its pick out");
        }

        // 7. A typed reply applied.
        {
            T::QuestionAnswers open;
            open.questions = { color, extras };
            open.choices.resize(2);
            T::QuestionAct act = T::ApplyQuestionReply(open, T::ParseQuestionReply(L"teal", 2));
            CHECK(act.changed && !act.send && act.say.empty() && open.choices[0].otherText == L"teal" && T::FirstOpenQuestion(open) == 1,
                  "teams ask: words with no number answer the first open question");
            act = T::ApplyQuestionReply(open, T::ParseQuestionReply(L"1, 2", 2));
            CHECK(act.changed && open.choices[1].picks == std::vector<size_t>({ 0, 1 }), "teams ask: numbers with no question go to the first open one, as picks");
            act = T::ApplyQuestionReply(open, T::ParseQuestionReply(L"2: 1,3", 2));
            CHECK(open.choices[1].picks == std::vector<size_t>({ 0, 1, 2 }), "teams ask: a typed number adds a pick and never takes one out");
            act = T::ApplyQuestionReply(open, T::ParseQuestionReply(L"2: and a note", 2));
            CHECK(act.changed && !act.send && open.choices[1].otherText == L"and a note" && open.choices[1].picks.size() == 3, "teams ask: the owner's words join the picks of a several-picks question");
            act = T::ApplyQuestionReply(open, T::ParseQuestionReply(L"something else", 2));
            CHECK(!act.changed && !act.say.empty() && open.choices[0].otherText == L"teal", "teams ask: with every question answered, words that name none are not taken, and the owner is told how");
            act = T::ApplyQuestionReply(open, T::ParseQuestionReply(L"1: 2", 2));
            CHECK(act.changed && !act.send && open.choices[0].picks == std::vector<size_t>({ 1 }) && open.choices[0].otherText.empty(), "teams ask: a named question's answer is replaced");
            act = T::ApplyQuestionReply(open, T::ParseQuestionReply(L"1:", 2));
            CHECK(!act.changed && !act.say.empty(), "teams ask: a number and a colon alone are answered with how to write it");

            T::QuestionAnswers own;
            own.questions = { color };
            own.choices.resize(1);
            act = T::ApplyQuestionReply(own, T::ParseQuestionReply(L"something of my own", 1));
            CHECK(act.changed && act.send && own.choices[0].otherText == L"something of my own", "teams ask: one question: the owner's words answer it at once");
            act = T::ApplyQuestionReply(own, T::ParseQuestionReply(L"or this", 1));
            CHECK(act.changed && own.choices[0].otherText == L"or this", "teams ask: one question takes a second reply as its answer too");
            own.choices[0] = Msg::AskChoice{};
            act = T::ApplyQuestionReply(own, T::ParseQuestionReply(L"42", 1));
            CHECK(act.send && own.choices[0].otherText == L"42" && own.choices[0].picks.empty(), "teams ask: a number that is no option is the owner's own answer");
            act = T::ApplyQuestionReply(own, T::ParseQuestionReply(L"2", 1));
            CHECK(act.send && own.choices[0].picks == std::vector<size_t>({ 1 }) && own.choices[0].otherText.empty(), "teams ask: a number that is an option is a pick");
            own.choices[0] = Msg::AskChoice{};
            act = T::ApplyQuestionReply(own, T::ParseQuestionReply(std::wstring(Msg::kAskAnswerMaxChars + 1, L'x'), 1));
            CHECK(!act.changed && !act.send && !act.say.empty() && own.choices[0].otherText.empty(), "teams ask: words past Claude Code's bound are refused, never cut");

            T::QuestionAnswers noted;
            noted.questions = { preview };
            noted.choices.resize(1);
            act = T::ApplyQuestionReply(noted, T::ParseQuestionReply(L"make it wider", 1));
            CHECK(act.changed && !act.send && noted.choices[0].note == L"make it wider" && !act.say.empty(), "teams ask: a preview question's words are its note, and a note alone sends nothing");
            CHECK(Msg::AskAnswerFor(noted.questions[0], noted.choices[0]) == Msg::kAskNotesOnlyAnswer, "teams ask: a note without a pick is Claude Code's notes-only answer");
            act = T::ApplyQuestionPick(noted, 0, 1);
            CHECK(act.send && noted.choices[0].note == L"make it wider", "teams ask: a pick sends, and keeps the note");
        }

        // 8. The decision for the question hook.
        {
            const auto input = json::Parse(
                LR"({"questions":[{"question":"Which color?","header":"Color","options":[{"label":"Red"},{"label":"Blue"},{"label":"Green"}],"multiSelect":false}]})");
            CHECK(input.has_value(), "teams ask: the test's input parses");
            if (input)
            {
                T::QuestionAnswers a;
                a.questions = { color };
                a.choices.resize(1);
                T::QuestionDecision decision = T::BuildQuestionDecision(*input, a);
                CHECK(decision.line.empty() && !decision.refusal.empty(), "teams ask: with no answer at all nothing is sent");
                a.choices[0].picks = { 1 };
                decision = T::BuildQuestionDecision(*input, a);
                CHECK(decision.refusal.empty() && DecisionAnswer(decision.line, L"Which color?") == L"Blue", "teams ask: the decision is the hook's allow line with the picked label");
                CHECK(decision.line.find('\n') == std::string::npos && std::all_of(decision.line.begin(), decision.line.end(), [](char c) { return static_cast<unsigned char>(c) < 0x7F; }),
                      "teams ask: one line of pure ASCII");
                a.choices[0].picks.clear();
                a.choices[0].otherText = std::wstring(Msg::kAskAnswerMaxChars + 1, L'y');
                decision = T::BuildQuestionDecision(*input, a);
                CHECK(decision.line.empty() && !decision.refusal.empty(), "teams ask: an answer past Claude Code's bounds is not sent");
            }
        }

        // 9. The watches' payload, and a dialog's key.
        {
            const std::wstring key = T::MakeQuestionKey(1'795'000'123'456LL, 17);
            CHECK(key == L"123456-17" && key.find(L':') == npos, "teams ask: a dialog's key is its run and its request, with no colon");
            CHECK(T::MakeQuestionKey(1'795'000'123'456LL, 18) != key && T::MakeQuestionKey(1'795'000'123'457LL, 17) != key, "teams ask: another request, or another run, is another key");
            const auto question = T::ParseQuestionWatchPayload(T::QuestionWatchPayload(key, 2));
            CHECK(question && question->key == key && !question->step && question->question == 2, "teams ask: a question's watch names its dialog and its question");
            const auto step = T::ParseQuestionWatchPayload(T::QuestionStepPayload(key));
            CHECK(step && step->key == key && step->step, "teams ask: the step's watch names its dialog");
            CHECK(!T::ParseQuestionWatchPayload(L"") && !T::ParseQuestionWatchPayload(L"nokey") && !T::ParseQuestionWatchPayload(L"k:") && !T::ParseQuestionWatchPayload(L":1") &&
                      !T::ParseQuestionWatchPayload(L"k:x1") && !T::ParseQuestionWatchPayload(L"k:1234"),
                  "teams ask: a payload of another form names nothing");
        }

        // 10. Where an answer was given.
        CHECK(T::QuestionAnsweredNote(true, L"", 1000, 1010) == L"answered from Teams", "teams ask: this connector's decision, and the result after it");
        CHECK(T::QuestionAnsweredNote(true, L"", 5000, 1000) == L"answered at the PC", "teams ask: a result the transcript dates before the decision is the PC's");
        CHECK(T::QuestionAnsweredNote(true, L"", 1000, 1000 - T::kQuestionResultSlackMs) == L"answered from Teams" &&
                  T::QuestionAnsweredNote(true, L"", 1000, 999 - T::kQuestionResultSlackMs) == L"answered at the PC",
              "teams ask: the clock's grain has its room, and no more");
        CHECK(T::QuestionAnsweredNote(false, L"in Telegram", 0, 1000) == L"answered in Telegram", "teams ask: the other connector's answer is named");
        CHECK(T::QuestionAnsweredNote(false, L"", 0, 1000) == L"answered at the PC" && T::QuestionAnsweredNote(true, L"", 0, 0) == L"answered from Teams",
              "teams ask: no connector decided = the PC; a time that is not known decides nothing");

        // 11. The live mirror and a question of the transcript.
        {
            using K = Msg::TopicItemKind;
            using Shown = std::function<T::QuestionShow(const Msg::TopicItem&)>;
            using Result = std::function<std::wstring(const Msg::TopicItem&)>;
            const int64_t now = 1'795'000'000'000LL;
            const int64_t fresh = now - 1000;
            const int64_t alertSince = now - T::kAlertFreshMs;
            Msg::TopicItem asked = Item(K::Question, L"Color: Which color?", fresh);
            asked.toolUseId = L"toolu_1";
            asked.options = { L"Red", L"Blue" };
            Msg::TopicItem answer = Item(K::Answer, L"Blue", fresh + 4000);
            answer.toolUseId = L"toolu_1";
            const Shown wait = [](const Msg::TopicItem&) { return T::QuestionShow::Wait; };
            // A dialog shows the question: the mirror posts nothing for it.
            {
                T::MirrorState st;
                int calls = 0;
                const Shown taken = [&calls](const Msg::TopicItem&) {
                    ++calls;
                    return T::QuestionShow::Taken;
                };
                const auto posts = T::MirrorLines(st, { Line(0, 100, Item(K::Prompt, L"p", fresh)), Line(100, 200, asked) }, 200, false, false, alertSince, now, {}, {}, taken);
                CHECK(calls == 1 && posts.size() == 1 && !st.questionHeld, "teams ask mirror: a question that a dialog shows is not posted by the mirror");
            }
            // No dialog yet: a FRESH question waits for its request, and a dialog that takes it meanwhile ends the wait.
            {
                T::MirrorState st;
                T::QuestionShow verdict = T::QuestionShow::Wait;
                const Shown shown = [&verdict](const Msg::TopicItem&) { return verdict; };
                auto posts = T::MirrorLines(st, { Line(100, 200, asked) }, 200, false, false, alertSince, now, {}, {}, shown);
                CHECK(posts.empty() && st.questionHeld && st.questionAt == 100 && st.questionEnd == 200, "teams ask mirror: a fresh question waits for its dialog's request");
                verdict = T::QuestionShow::Taken;
                posts = T::MirrorLines(st, {}, 200, false, false, alertSince, now + 2000, {}, {}, shown);
                CHECK(posts.empty() && !st.questionHeld, "teams ask mirror: the dialog took it: nothing is posted");
            }
            // No request comes: when its time is up the mirror posts it, to be answered at the PC.
            {
                T::MirrorState st;
                auto posts = T::MirrorLines(st, { Line(100, 200, asked) }, 200, false, false, alertSince, now, {}, {}, wait);
                posts = T::MirrorLines(st, {}, 200, false, false, alertSince, fresh + Msg::kAskPairWaitMs - 1, {}, {}, wait);
                CHECK(posts.empty() && st.questionHeld, "teams ask mirror: within its time the question still waits");
                posts = T::MirrorLines(st, {}, 200, false, false, alertSince, fresh + Msg::kAskPairWaitMs, {}, {}, wait);
                CHECK(posts.size() == 1 && !st.questionHeld, "teams ask mirror: when its time is up the mirror posts the question");
                if (posts.size() == 1)
                {
                    CHECK(posts[0].alert == T::AlertKind::NeedsYou && posts[0].commitTo == 200 && posts[0].html.find(L"1. Red<br>2. Blue") != npos &&
                              posts[0].html.find(L"Answer it at the PC") != npos,
                          "teams ask mirror: with its alert, its line's commit, and where it is answered");
                }
            }
            // The answer follows before any request (the owner answered at the PC): the question first, then the answer.
            {
                T::MirrorState st;
                std::vector<std::wstring> results;
                const Result result = [&results](const Msg::TopicItem& item) {
                    results.push_back(item.toolUseId);
                    return std::wstring{ L"answered at the PC" };
                };
                auto posts = T::MirrorLines(st, { Line(100, 200, asked) }, 200, false, false, alertSince, now, {}, {}, wait, result);
                posts = T::MirrorLines(st, { Line(200, 300, answer) }, 300, false, false, alertSince, now + 1000, {}, {}, wait, result);
                CHECK(posts.size() == 2 && !st.questionHeld && results == std::vector<std::wstring>({ L"toolu_1" }), "teams ask mirror: the answer ends the wait, and its call is reported");
                if (posts.size() == 2)
                {
                    CHECK(posts[0].html.find(L"Which color?") != npos && posts[0].commitTo == 200, "teams ask mirror: the question is posted first");
                    CHECK(posts[1].html.find(L"Blue") != npos && posts[1].html.find(L"<br><i>answered at the PC</i>") != npos && posts[1].commitTo == 300,
                          "teams ask mirror: then the answer, which says where it was given");
                }
            }
            // Another tool's call and result beside the question do not end the wait; the question's own result does.
            {
                T::MirrorState st;
                Msg::TopicItem call = Item(K::ToolCall, L"", fresh);
                call.toolUseId = L"toolu_2";
                call.summary = L"Bash: ls";
                Msg::TopicItem otherResult = Item(K::ToolResult, L"", fresh);
                otherResult.toolUseId = L"toolu_2";
                Msg::TopicItem dismissed = Item(K::ToolResult, L"rejected", fresh + 3000);
                dismissed.toolUseId = L"toolu_1";
                dismissed.isError = true;
                std::vector<std::wstring> results;
                const Result result = [&results](const Msg::TopicItem& item) {
                    results.push_back(item.toolUseId);
                    return std::wstring{};
                };
                T::QuestionShow verdict = T::QuestionShow::Wait;
                const Shown shown = [&verdict](const Msg::TopicItem&) { return verdict; };
                auto posts = T::MirrorLines(st, { Line(100, 200, asked), Line(200, 300, call), Line(300, 400, otherResult) }, 400, false, false, alertSince, now, {}, {}, shown, result);
                CHECK(posts.empty() && st.questionHeld && results == std::vector<std::wstring>({ L"toolu_2" }),
                      "teams ask mirror: another tool's call and result do not end the wait (each result that names its call is reported)");
                verdict = T::QuestionShow::Taken;
                posts = T::MirrorLines(st, { Line(400, 500, dismissed) }, 500, false, false, alertSince, now + 3000, {}, {}, shown, result);
                CHECK(posts.empty() && !st.questionHeld && results.size() == 2 && results[1] == L"toolu_1",
                      "teams ask mirror: a dismissal is reported too, and a question its dialog took is not posted");
            }
            // An old line waits for nothing; nothing here can take a question = posted at once; a session at rest holds none.
            {
                Msg::TopicItem old = asked;
                old.tsMs = now - Msg::kAskPairWaitMs - 1;
                T::MirrorState st;
                const auto posts = T::MirrorLines(st, { Line(0, 100, old) }, 100, false, false, alertSince, now, {}, {}, wait);
                CHECK(posts.size() == 1 && !st.questionHeld && posts[0].html.find(L"Answer it at the PC") != npos, "teams ask mirror: an old line's request will not come: posted at once");
                T::MirrorState st2;
                const Shown postNow = [](const Msg::TopicItem&) { return T::QuestionShow::Post; };
                const auto posts2 = T::MirrorLines(st2, { Line(0, 100, asked) }, 100, false, false, alertSince, now, {}, {}, postNow);
                CHECK(posts2.size() == 1 && !st2.questionHeld, "teams ask mirror: nothing here takes a question: posted at once");
                T::MirrorState st3;
                T::MirrorLines(st3, { Line(0, 100, asked) }, 100, false, false, alertSince, now, {}, {}, wait);
                const auto posts3 = T::MirrorLines(st3, {}, 100, true, false, alertSince, now + 1, {}, {}, wait);
                CHECK(st3.questionHeld == false && posts3.size() == 1, "teams ask mirror: a session at rest waits in no dialog: the held question is posted");
            }
            // An answer with no dialog says nothing about where; and with no callbacks the mirror is as before M13.
            {
                T::MirrorState st;
                const Result silent = [](const Msg::TopicItem&) { return std::wstring{}; };
                const auto posts = T::MirrorLines(st, { Line(0, 100, answer) }, 100, false, false, alertSince, now, {}, {}, {}, silent);
                CHECK(posts.size() == 1 && posts[0].html.find(L"<i>answered") == npos, "teams ask mirror: an answer of no dialog says nothing about where");
                T::MirrorState plain;
                const auto before = T::MirrorLines(plain, { Line(0, 100, asked) }, 100, false, false, alertSince, now);
                CHECK(before.size() == 1 && before[0].html == T::QuestionPostHtml(asked) && !plain.questionHeld, "teams ask mirror: with no question registry a question is posted as before");
            }
        }

        // 12. The approval notice, and a picture post that alerts.
        {
            const std::wstring withScreen = T::ApprovalPostHtml(true);
            CHECK(withScreen.find(T::kEmojiEnter) != npos && withScreen.find(T::kEmojiEsc) != npos && withScreen.find(T::kEmojiScreen) == npos,
                  "teams ask: the notice with the screen names the card's Enter and Esc, and not the screen emoji");
            CHECK(T::ApprovalPostHtml(false).find(T::kEmojiScreen) != npos && T::ApprovalPostHtml().find(T::kEmojiEnter) != npos, "teams ask: without the picture it points to the screen emoji");
            T::Owner owner;
            owner.id = L"owner-1";
            owner.name = L"Ada";
            const json::Value alerting = T::BuildImagePostJson(withScreen, std::string("\x89PNG", 4), T::AlertKind::NeedsYou, owner);
            const json::Value* body = alerting.Find(L"body");
            const std::wstring content = body ? body->StrAt(L"content") : std::wstring{};
            CHECK(alerting.StrAt(L"importance") == L"high" && alerting.Find(L"mentions") && alerting.Find(L"hostedContents"), "teams ask: a picture post that alerts carries the mention and the importance");
            CHECK(content.find(L"<at id=\"0\">Ada</at>") != npos && content.find(L"<img ") != npos && content.find(L"<at id=") < content.find(L"<img "),
                  "teams ask: the owner's name stands with the caption, before the picture");
            CHECK(!T::BuildImagePostJson(L"x", std::string("x", 1)).Find(L"mentions") && !T::BuildImagePostJson(L"x", std::string("x", 1)).Find(L"importance"),
                  "teams ask: a picture post is silent unless it is told to alert");
            CHECK(!T::BuildImagePostJson(L"x", std::string("x", 1), T::AlertKind::NeedsYou, T::Owner{}).Find(L"mentions"), "teams ask: an alert without an owner stays silent");
            CHECK(T::kApprovalScreenWaitMs == 6000, "teams ask: the notice waits 6 s for the picture");
        }

        // 13. The card's raw Enter: what the owner is told.
        {
            Msg::RemoteEnterKeyAnswer pressed;
            pressed.result = Msg::RemoteEnterKeyResult::Pressed;
            pressed.screen = Msg::RemoteEnterKeyScreen::Menu;
            pressed.detail = L"1. Yes <b>";
            const std::wstring menu = T::EnterKeyOutcomeHtml(pressed, SessionState::NeedsApproval);
            CHECK(menu.find(L"highlighted choice") != npos && menu.find(L"&lt;b&gt;") != npos && menu.find(L"<b>") == npos, "teams enter: a dialog's highlighted choice is quoted, escaped");
            pressed.screen = Msg::RemoteEnterKeyScreen::Prompt;
            pressed.detail = L"fix it";
            CHECK(T::EnterKeyOutcomeHtml(pressed, SessionState::Running).find(L"next step") != npos &&
                      T::EnterKeyOutcomeHtml(pressed, SessionState::WaitingForInput).find(L"next step") == npos &&
                      T::EnterKeyOutcomeHtml(pressed, SessionState::WaitingForInput).find(L"fix it") != npos,
                  "teams enter: a prompt in the box is quoted, and a running turn takes it in at its next step");
            pressed.screen = Msg::RemoteEnterKeyScreen::Unknown;
            CHECK(T::EnterKeyOutcomeHtml(pressed, SessionState::Idle).find(T::kEmojiScreen) != npos, "teams enter: a screen nobody read points to the card's screen emoji");
            Msg::RemoteEnterKeyAnswer refused;
            refused.result = Msg::RemoteEnterKeyResult::Busy;
            CHECK(T::EnterKeyOutcomeHtml(refused, SessionState::Idle).find(L"again in a few seconds") != npos, "teams enter: a busy box asks to press again");
            refused.result = Msg::RemoteEnterKeyResult::Held;
            CHECK(T::EnterKeyOutcomeHtml(refused, SessionState::Idle) == T::EnterKeyHeldHtml() && T::EnterKeyHeldHtml().find(L"Nothing was pressed") != npos,
                  "teams enter: a tab at the hold's gate takes no key");
            for (const Msg::RemoteEnterKeyResult result : { Msg::RemoteEnterKeyResult::NotRunning, Msg::RemoteEnterKeyResult::NotClaude, Msg::RemoteEnterKeyResult::Failed })
            {
                refused.result = result;
                const std::wstring text = T::EnterKeyOutcomeHtml(refused, SessionState::Idle);
                CHECK(!text.empty() && text.find(L"Enter pressed") == npos, "teams enter: a refusal claims no press");
            }
            CHECK(!T::EnterKeyRepeatedHtml().empty() && !T::EnterKeyUnansweredHtml().empty(), "teams enter: the repeated and the unanswered press have their words");
            const auto& rows = T::LegendRows();
            CHECK(rows.size() > 3 && T::SameEmoji(rows[3].emoji, T::kEmojiEnter) && std::wstring{ rows[3].action }.find(L"the key itself") != npos,
                  "teams enter: the legend says that the card's Enter is the key itself");
        }

        // 14. When the question hook is wanted: the Telegram bot, or the Teams connector unless it is a mirror — read
        //     by the connector's own rule for `teamsInbound`.
        {
            AppSettings settings;
            CHECK(!QuestionHookWanted(settings), "teams ask: with both connectors off no question hook is written");
            settings.messagingEnabled = true;
            CHECK(QuestionHookWanted(settings), "teams ask: the Telegram bot wants the hook");
            settings.messagingEnabled = false;
            settings.teamsEnabled = true;
            for (const wchar_t* word : { L"all", L"actions", L"none", L" NONE ", L"None", L"nonee", L"non", L"", L"\xA0none\xA0", L"anything" })
            {
                settings.teamsInbound = word;
                CHECK(QuestionHookWanted(settings) == (T::InboundModeFromWord(word) != T::InboundMode::None),
                      "teams ask: the hook's rule and the connector's read one `teamsInbound` word the same way");
            }
            settings.teamsInbound = L"none";
            settings.teamsEnabled = false;
            CHECK(!QuestionHookWanted(settings), "teams ask: the connector off wants no hook, whatever its word");
        }
    }
}

void TestTeams()
{
    TestTeamsText();
    TestTeamsEmoji();
    TestTeamsActions();
    TestTeamsCard();
    TestTeamsPostJson();
    TestTeamsHtml();
    TestTeamsPoll();
    TestTeamsReactions();
    TestTeamsTokens();
    TestTeamsInbound();
    TestTeamsState();
    TestTeamsGraphAddress();
    TestTeamsSignInAnswers();
    TestTeamsCredentialParts();
    TestTeamsStatusAndPacing();
    TestTeamsSettings();
    TestTeamsMirror();
    TestTeamsInboundPoll();
    TestTeamsEmojiActions();
    TestTeamsPictures();
    TestTeamsWizard();
    TestTeamsNewSessionSteps();
    TestTeamsWaitingReply();
    TestTeamsHoldRestartNoteBtw();
    TestTeamsChannelListAndPcNotice();
    TestTeamsAllScreen();
    TestTeamsFork();
    TestTeamsSearch();
    TestTeamsSigns();
    TestTeamsAge();
    TestTeamsThreadRead();
    TestTeamsInstalls();
    TestTeamsCardRules();
    TestTeamsTick();
    TestTeamsSentPost();
    TestTeamsRowStore();
    TestTeamsQuestions();
}
