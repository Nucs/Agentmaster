// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 - the transcript overlay's CODE HIGHLIGHTING, its pure half (TRANSCRIPT_OVERLAY.md §3o; the sixteenth ask's
// fourth change - the user's picks "highlight.js + QuickJS-ng", "JetBrains Rider Dark" as the default with others to pick,
// "Diff cards + every code block"). What is checked here (CodeHighlight.h, CodeHighlightThemes.h, CodeHighlightBundle.h):
//   1. the scopes: every name maps to its scope and back; the compound scopes' bases (what CSS falls back to);
//   2. a span's class -> its scope: highlight.js's "hljs-a b_ c__" form, an unknown longer compound falling back to its
//      known prefix, a meta's own keyword / string (both spellings), a wrapper ("language-xml", "hljs-function") taking the
//      scope around it;
//   3. highlight.js's HTML -> text + runs: nesting (each run's enclosing scope), adjacent equal runs merged, the escapes
//      (named, decimal, hex), UTF-8 up to a surrogate pair (UTF-16 offsets), a wrapper at the top drawing plain, and every
//      malformed input refused (another tag, an unclosed or stray span, an unknown or broken entity, cut or bad UTF-8);
//   4. runs cut per line (a run over a newline, an empty line, a trailing '\r' kept in its line, a run past the end);
//   5. a Diff hunk's side as one text, and which row each line came from (context in both, a "\ No newline" in neither);
//   6. the language for a file (mapped extensions, special names, plain-text files, a non-ASCII name) and for a fence
//      (braces, c++ / c#, plain words, attributes after the word);
//   7. the guess bounds;
//   8. a style's resolution (the scope, its base, its base's base, the enclosing scope and its base, the theme's text);
//   9. the generated theme table (8 themes, the default first and found by id, unknown ids -> the default, every color
//      opaque or unset, the scopes every code view needs colored);
//  10. the generated script: its pieces add up to kSize and hash to kSha256 (a damaged or hand-edited bundle fails here).
// The QuickJS-ng half (CodeHighlighter.cpp: the thread, the engine, highlight.js's answers) needs the vcpkg quickjs-ng the
// harness does not link; it is checked against the real bundle by a scratch end-to-end probe and live after the build.

#include "m5_tests.h"

#include <string>
#include <string_view>
#include <vector>

#include "../CodeHighlight.h"
#include "../CodeHighlightBundle.h"
#include "../CodeHighlightThemes.h"
#include "../Sha256.h"

namespace
{
    using Agentmaster::CodeFenceLanguage;
    using Agentmaster::CodeGuessable;
    using Agentmaster::CodeLanguageForPath;
    using Agentmaster::CodeRun;
    using Agentmaster::CodeScope;
    using Agentmaster::CodeScopeBase;
    using Agentmaster::CodeScopeOfClass;
    using Agentmaster::CodeScopeOfName;
    using Agentmaster::CodeStyle;
    using Agentmaster::CodeTheme;
    using Agentmaster::DiffHunkSideText;
    using Agentmaster::ParseHighlightHtml;
    using Agentmaster::ResolveCodeStyle;
    using Agentmaster::SplitCodeRunsByLine;

    // A run, spelled briefly in the expectations below. Parameters: start, length - its span; scope, outer - its scopes.
    // Returns the run. Never throws.
    CodeRun Run(uint32_t start, uint32_t length, CodeScope scope, CodeScope outer = CodeScope::Plain) noexcept
    {
        return CodeRun{ start, length, scope, outer };
    }

    // Parse `html` and compare with the expected text and runs. Parameters: html - highlight.js's HTML (UTF-8); text - the
    // decoded text expected; runs - the runs expected. Returns true when the parse succeeds and both match. Throws
    // std::bad_alloc only.
    bool ParsesTo(std::string_view html, std::wstring_view text, const std::vector<CodeRun>& runs)
    {
        std::wstring gotText;
        std::vector<CodeRun> gotRuns;
        return ParseHighlightHtml(html, gotText, gotRuns) && gotText == text && gotRuns == runs;
    }

    // Whether `html` is refused (ParseHighlightHtml answers false: the caller then draws the code plain).
    // Parameters: html - the input. Returns true when refused. Throws std::bad_alloc only.
    bool Refused(std::string_view html)
    {
        std::wstring text;
        std::vector<CodeRun> runs;
        return !ParseHighlightHtml(html, text, runs);
    }

    // One theme made for the resolution checks: text 0xFF111111; Keyword blue bold, Title green, String red italic, Variable
    // gray underlined; everything else unset. Returns the theme. Never throws.
    CodeTheme SyntheticTheme() noexcept
    {
        CodeTheme theme{ L"synthetic", L"Synthetic", 0xFF111111u, {} };
        theme.styles[static_cast<size_t>(CodeScope::Keyword)] = CodeStyle{ 0xFF0000FFu, Agentmaster::kCodeBold };
        theme.styles[static_cast<size_t>(CodeScope::Title)] = CodeStyle{ 0xFF00FF00u, 0 };
        theme.styles[static_cast<size_t>(CodeScope::String)] = CodeStyle{ 0xFFFF0000u, Agentmaster::kCodeItalic };
        theme.styles[static_cast<size_t>(CodeScope::Variable)] = CodeStyle{ 0xFF808080u, Agentmaster::kCodeUnderline };
        return theme;
    }

    // Whether a resolved style is exactly (argb, flags). Parameters: style - the style; argb, flags - expected.
    // Returns true on a match. Never throws.
    bool StyleIs(const CodeStyle& style, uint32_t argb, uint8_t flags) noexcept
    {
        return style.argb == argb && style.flags == flags;
    }

    void TestScopes()
    {
        bool everyName = true;
        for (size_t i = 1; i < Agentmaster::kCodeScopeCount; ++i)
        {
            everyName = everyName && CodeScopeOfName(Agentmaster::kCodeScopeNames[i]) == static_cast<CodeScope>(i);
        }
        CHECK(everyName, "code scopes: every kCodeScopeNames entry maps back to its own scope");
        CHECK(CodeScopeOfName("") == CodeScope::Plain && CodeScopeOfName("nope") == CodeScope::Plain && CodeScopeOfName("Keyword") == CodeScope::Plain,
              "code scopes: an empty, unknown or wrongly cased name is Plain");
        CHECK(CodeScopeOfName("title.function") == CodeScope::TitleFunction && CodeScopeOfName("selector-tag") == CodeScope::SelectorTag,
              "code scopes: dotted and dashed names resolve");
        CHECK(CodeScopeBase(CodeScope::TitleFunction) == CodeScope::Title && CodeScopeBase(CodeScope::TitleClass) == CodeScope::Title,
              "code scope bases: title.function / title.class -> title");
        CHECK(CodeScopeBase(CodeScope::TitleClassInherited) == CodeScope::TitleClass, "code scope bases: title.class.inherited -> title.class");
        CHECK(CodeScopeBase(CodeScope::VariableLanguage) == CodeScope::Variable && CodeScopeBase(CodeScope::VariableConstant) == CodeScope::Variable,
              "code scope bases: variable.language / variable.constant -> variable");
        CHECK(CodeScopeBase(CodeScope::MetaKeyword) == CodeScope::Keyword && CodeScopeBase(CodeScope::MetaString) == CodeScope::String,
              "code scope bases: meta.keyword -> keyword, meta.string -> string (the CSS selectors a theme may leave out)");
        CHECK(CodeScopeBase(CodeScope::Keyword) == CodeScope::Plain && CodeScopeBase(CodeScope::Plain) == CodeScope::Plain,
              "code scope bases: a simple scope has none");
    }

    void TestClasses()
    {
        CHECK(CodeScopeOfClass("hljs-keyword", CodeScope::Plain) == CodeScope::Keyword, "code classes: hljs-keyword");
        CHECK(CodeScopeOfClass("hljs-title function_", CodeScope::Plain) == CodeScope::TitleFunction, "code classes: \"hljs-title function_\" = title.function");
        CHECK(CodeScopeOfClass("hljs-title class_ inherited__", CodeScope::Plain) == CodeScope::TitleClassInherited,
              "code classes: \"hljs-title class_ inherited__\" = title.class.inherited (one more underscore per part)");
        CHECK(CodeScopeOfClass("hljs-title function_ invoke__", CodeScope::Plain) == CodeScope::TitleFunction,
              "code classes: an unknown longer compound falls back to its known prefix (title.function.invoke -> title.function)");
        CHECK(CodeScopeOfClass("hljs-variable language_", CodeScope::Plain) == CodeScope::VariableLanguage, "code classes: variable.language");
        CHECK(CodeScopeOfClass("hljs-char escape_", CodeScope::String) == CodeScope::CharEscape, "code classes: char.escape inside a string");
        CHECK(CodeScopeOfClass("  hljs-number  ", CodeScope::Plain) == CodeScope::Number, "code classes: surrounding spaces are ignored");
        CHECK(CodeScopeOfClass("hljs-keyword", CodeScope::Meta) == CodeScope::MetaKeyword && CodeScopeOfClass("hljs-string", CodeScope::Meta) == CodeScope::MetaString,
              "code classes: a keyword / string inside a meta span is the meta's own (\".hljs-meta .hljs-keyword\")");
        CHECK(CodeScopeOfClass("hljs-string", CodeScope::MetaKeyword) == CodeScope::MetaString, "code classes: still the meta's inside a meta keyword");
        CHECK(CodeScopeOfClass("hljs-meta-keyword", CodeScope::Plain) == CodeScope::MetaKeyword && CodeScopeOfClass("hljs-meta-string", CodeScope::Plain) == CodeScope::MetaString,
              "code classes: the v10 spellings hljs-meta-keyword / hljs-meta-string");
        CHECK(CodeScopeOfClass("hljs-keyword", CodeScope::String) == CodeScope::Keyword, "code classes: a keyword outside a meta stays a keyword");
        CHECK(CodeScopeOfClass("language-xml", CodeScope::String) == CodeScope::String && CodeScopeOfClass("language-xml", CodeScope::Plain) == CodeScope::Plain,
              "code classes: an embedded language's wrapper is transparent (takes the scope around it)");
        CHECK(CodeScopeOfClass("hljs-function", CodeScope::Plain) == CodeScope::Plain && CodeScopeOfClass("hljs-class", CodeScope::Keyword) == CodeScope::Keyword,
              "code classes: a scope no theme colors (hljs-function, hljs-class) is transparent");
        CHECK(CodeScopeOfClass("hljs-", CodeScope::Number) == CodeScope::Number && CodeScopeOfClass("", CodeScope::Plain) == CodeScope::Plain,
              "code classes: a bare prefix or an empty class is transparent");
    }

    void TestHtml()
    {
        CHECK(ParsesTo("", L"", {}), "code html: empty in, nothing out");
        CHECK(ParsesTo("x = 1", L"x = 1", {}), "code html: text with no span is plain (no run)");
        CHECK(ParsesTo("<span class=\"hljs-keyword\">def</span> f():", L"def f():", { Run(0, 3, CodeScope::Keyword) }), "code html: one span");
        CHECK(ParsesTo("<span class=\"hljs-string\">&quot;a<span class=\"hljs-subst\">${x}</span>b&quot;</span>", L"\"a${x}b\"",
                       { Run(0, 2, CodeScope::String), Run(2, 4, CodeScope::Subst, CodeScope::String), Run(6, 2, CodeScope::String) }),
              "code html: nesting - the inner run names its enclosing scope, the outer one resumes after it");
        CHECK(ParsesTo("<span class=\"hljs-keyword\">a</span><span class=\"hljs-keyword\">b</span>", L"ab", { Run(0, 2, CodeScope::Keyword) }),
              "code html: adjacent runs of one scope merge");
        CHECK(ParsesTo("<span class=\"hljs-keyword\">a</span> <span class=\"hljs-keyword\">b</span>", L"a b", { Run(0, 1, CodeScope::Keyword), Run(2, 1, CodeScope::Keyword) }),
              "code html: runs apart stay apart");
        CHECK(ParsesTo("<span class=\"hljs-string\">&quot;&lt;&amp;&gt;&#x27;&#39;&apos;&#X41;</span>", L"\"<&>'''A", { Run(0, 8, CodeScope::String) }),
              "code html: the escapes highlight.js writes, decimal and hex (either case)");
        // "# h" e-acute "llo " U+1F600: 2-, 3- and 4-byte UTF-8; the emoji is a surrogate pair, so the run counts 2 units for it.
        CHECK(ParsesTo("<span class=\"hljs-comment\"># h\xC3\xA9llo \xE2\x82\xAC \xF0\x9F\x98\x80</span>", L"# h\u00E9llo \u20AC \xD83D\xDE00",
                       { Run(0, 12, CodeScope::Comment) }),
              "code html: UTF-8 (2, 3 and 4 bytes) decodes to UTF-16, the run's length in UTF-16 units");
        CHECK(ParsesTo("<span class=\"hljs-function\">int <span class=\"hljs-title\">f</span>()</span>", L"int f()", { Run(4, 1, CodeScope::Title) }),
              "code html: a transparent wrapper at the top draws plain; a span inside it is a run with no enclosing scope");
        CHECK(ParsesTo("<span class=\"language-xml\"><span class=\"hljs-tag\">&lt;a&gt;</span></span>", L"<a>", { Run(0, 3, CodeScope::Tag) }),
              "code html: an embedded language's wrapper adds no run");
        CHECK(ParsesTo("<span class=\"hljs-meta\">#<span class=\"hljs-keyword\">include</span> <span class=\"hljs-string\">&lt;x&gt;</span></span>", L"#include <x>",
                       { Run(0, 1, CodeScope::Meta), Run(1, 7, CodeScope::MetaKeyword, CodeScope::Meta), Run(8, 1, CodeScope::Meta),
                         Run(9, 3, CodeScope::MetaString, CodeScope::Meta) }),
              "code html: a C++ #include - the meta's own keyword and string");
        CHECK(Refused("<b>x</b>"), "code html: another tag is refused");
        CHECK(Refused("<span class=\"hljs-keyword\">x"), "code html: an unclosed span is refused");
        CHECK(Refused("x</span>"), "code html: a stray </span> is refused");
        CHECK(Refused("<span class=\"hljs-keyword\"x>y</span>"), "code html: a span tag without its closing quote-bracket is refused");
        CHECK(Refused("<span class=\"hljs-keyword"), "code html: a span tag cut at the end is refused");
        CHECK(Refused("a &bogus; b"), "code html: an unknown entity is refused");
        CHECK(Refused("a & b"), "code html: a bare ampersand is refused (highlight.js always escapes it)");
        CHECK(Refused("&#;") && Refused("&#x;") && Refused("&#xZZ;") && Refused("&#12a;"), "code html: a numeric entity without digits or with a bad digit is refused");
        CHECK(Refused("&#x110000;"), "code html: a code point past U+10FFFF is refused");
        CHECK(Refused("ab\xC3"), "code html: a UTF-8 sequence cut by the end is refused");
        CHECK(Refused("a\xC3\x28") && Refused("a\xFF") && Refused("\x80"), "code html: a bad continuation, an invalid lead or a lone continuation byte is refused");
    }

    void TestLines()
    {
        // "ab\ncd\n\nef": lines "ab", "cd", "", "ef".
        const std::wstring text = L"ab\ncd\n\nef";
        const auto lines = SplitCodeRunsByLine(text, { Run(1, 4, CodeScope::String), Run(7, 2, CodeScope::Keyword) });
        CHECK(lines.size() == 4, "code lines: one entry per line, an empty line included");
        CHECK(lines.size() == 4 && lines[0] == std::vector<CodeRun>{ Run(1, 1, CodeScope::String) } && lines[1] == std::vector<CodeRun>{ Run(0, 2, CodeScope::String) },
              "code lines: a run over a newline is cut at it, each piece relative to its line, the newline in neither");
        CHECK(lines.size() == 4 && lines[2].empty() && lines[3] == std::vector<CodeRun>{ Run(0, 2, CodeScope::Keyword) }, "code lines: an empty line has no run; the last line's run");
        const auto overEmpty = SplitCodeRunsByLine(text, { Run(2, 5, CodeScope::Comment) });
        CHECK(overEmpty.size() == 4 && overEmpty[0].empty() && overEmpty[1] == std::vector<CodeRun>{ Run(0, 2, CodeScope::Comment) } && overEmpty[2].empty() && overEmpty[3].empty(),
              "code lines: a run that starts on a newline and crosses an empty line colors only the text between");
        const auto crlf = SplitCodeRunsByLine(L"a\r\nb", { Run(0, 2, CodeScope::String), Run(3, 1, CodeScope::String) });
        CHECK(crlf.size() == 2 && crlf[0] == std::vector<CodeRun>{ Run(0, 2, CodeScope::String) } && crlf[1] == std::vector<CodeRun>{ Run(0, 1, CodeScope::String) },
              "code lines: a trailing '\\r' belongs to its line");
        const auto past = SplitCodeRunsByLine(L"ab", { Run(1, 9, CodeScope::Number) });
        CHECK(past.size() == 1 && past[0] == std::vector<CodeRun>{ Run(1, 1, CodeScope::Number) }, "code lines: a run past the text's end is clipped");
        const auto nested = SplitCodeRunsByLine(L"x\ny", { Run(0, 3, CodeScope::Subst, CodeScope::String) });
        CHECK(nested.size() == 2 && nested[1] == std::vector<CodeRun>{ Run(0, 1, CodeScope::Subst, CodeScope::String) }, "code lines: each piece keeps its run's enclosing scope");
    }

    void TestHunkSides()
    {
        const std::vector<std::wstring> rows{ L" ctx1", L"-old", L"+new1", L"+new2", L"\\ No newline at end of file", L"", L" ctx2" };
        std::vector<size_t> rowOfLine;
        const std::wstring newSide = DiffHunkSideText(rows, true, rowOfLine);
        CHECK(newSide == L"ctx1\nnew1\nnew2\n\nctx2", "code hunk sides: the new side = context + added rows, the marks dropped, an empty row an empty context line");
        CHECK((rowOfLine == std::vector<size_t>{ 0, 2, 3, 5, 6 }), "code hunk sides: the new side's lines map to rows 0, 2, 3, 5, 6 (no \"\\ No newline\")");
        const std::wstring oldSide = DiffHunkSideText(rows, false, rowOfLine);
        CHECK(oldSide == L"ctx1\nold\n\nctx2", "code hunk sides: the old side = context + removed rows");
        CHECK((rowOfLine == std::vector<size_t>{ 0, 1, 5, 6 }), "code hunk sides: the old side's lines map to rows 0, 1, 5, 6");
        const std::wstring onlyAdded = DiffHunkSideText({ L"+a", L"+b" }, false, rowOfLine);
        CHECK(onlyAdded.empty() && rowOfLine.empty(), "code hunk sides: a created file's hunk has no old side");
    }

    void TestLanguages()
    {
        CHECK(CodeLanguageForPath(L"src/app.py") == "py" && CodeLanguageForPath(L"temp/x.rs") == "rs", "code languages: an extension highlight.js knows as an alias goes as it is");
        CHECK(CodeLanguageForPath(L"C:\\x\\Widget.H") == "cpp" && CodeLanguageForPath(L"a.hpp") == "cpp" && CodeLanguageForPath(L"a.idl") == "cpp",
              "code languages: C++ headers (any case, either separator) are cpp");
        CHECK(CodeLanguageForPath(L"Page.xaml") == "xml" && CodeLanguageForPath(L"x.vcxproj") == "xml" && CodeLanguageForPath(L"Package.appxmanifest") == "xml",
              "code languages: XAML and MSBuild / manifest files are xml");
        CHECK(CodeLanguageForPath(L"run.ps1") == "powershell" && CodeLanguageForPath(L"go.BAT") == "dos" && CodeLanguageForPath(L"Cargo.toml") == "ini",
              "code languages: PowerShell, batch files, TOML");
        CHECK(CodeLanguageForPath(L"a.tsx") == "typescript" && CodeLanguageForPath(L"a.mjs") == "javascript" && CodeLanguageForPath(L"a.cs") == "csharp",
              "code languages: tsx, mjs, cs");
        CHECK(CodeLanguageForPath(L"a/Dockerfile") == "dockerfile" && CodeLanguageForPath(L"Dockerfile.dev") == "dockerfile",
              "code languages: a Dockerfile, with or without a suffix");
        CHECK(CodeLanguageForPath(L"GNUmakefile") == "makefile" && CodeLanguageForPath(L"Makefile") == "makefile" && CodeLanguageForPath(L"src/CMakeLists.txt") == "cmake",
              "code languages: the special names (makefiles, CMakeLists.txt) win over their extension");
        CHECK(CodeLanguageForPath(L"notes.txt").empty() && CodeLanguageForPath(L"build.log").empty() && CodeLanguageForPath(L"x.csv").empty() &&
                  CodeLanguageForPath(L"package-lock.lock").empty(),
              "code languages: plain-text files are never highlighted");
        CHECK(CodeLanguageForPath(L"README").empty() && CodeLanguageForPath(L"x.").empty() && CodeLanguageForPath(L"").empty() && CodeLanguageForPath(L"dir/").empty(),
              "code languages: no extension, a trailing dot, nothing at all - no language");
        CHECK(CodeLanguageForPath(L"na\u00EFve.py") == "py" && CodeLanguageForPath(L"x.p\u00FF").empty(),
              "code languages: a non-ASCII NAME keeps its extension's language; a non-ASCII extension names none");
        CHECK(CodeFenceLanguage(L"python") == "python" && CodeFenceLanguage(L"  {.Python}") == "python", "code fences: a word, lower case, pandoc braces dropped");
        CHECK(CodeFenceLanguage(L"C++") == "cpp" && CodeFenceLanguage(L"c#") == "csharp", "code fences: c++ and c# spelled the way highlight.js knows them");
        CHECK(CodeFenceLanguage(L"text") == "plaintext" && CodeFenceLanguage(L"console") == "plaintext" && CodeFenceLanguage(L"Output") == "plaintext" &&
                  CodeFenceLanguage(L"log") == "plaintext",
              "code fences: plain-text words ask for no highlighting (never guessed)");
        CHECK(CodeFenceLanguage(L"").empty() && CodeFenceLanguage(L"   ").empty(), "code fences: no word = no language named (the caller may guess)");
        CHECK(CodeFenceLanguage(L"js title=x") == "js" && CodeFenceLanguage(L"py,linenos") == "py", "code fences: only the first word counts");
    }

    void TestGuess()
    {
        CHECK(!CodeGuessable(std::wstring(39, L'x')) && CodeGuessable(std::wstring(40, L'x')), "code guess: from 40 characters");
        CHECK(CodeGuessable(std::wstring(6000, L'x')) && !CodeGuessable(std::wstring(6001, L'x')), "code guess: up to 6,000 characters");
        std::wstring lines120;
        for (int i = 0; i < 119; ++i)
        {
            lines120 += L"x\n";
        }
        lines120 += L"x";
        CHECK(CodeGuessable(lines120) && !CodeGuessable(lines120 + L"\nx"), "code guess: up to 120 lines");
    }

    void TestStyles()
    {
        const CodeTheme theme = SyntheticTheme();
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::Keyword, CodeScope::Plain), 0xFF0000FFu, Agentmaster::kCodeBold), "code styles: a styled scope's own look");
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::TitleFunction, CodeScope::Plain), 0xFF00FF00u, 0), "code styles: an unstyled compound takes its base (title.function -> title)");
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::TitleClassInherited, CodeScope::Plain), 0xFF00FF00u, 0),
              "code styles: then its base's base (title.class.inherited -> title.class -> title)");
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::Subst, CodeScope::String), 0xFFFF0000u, Agentmaster::kCodeItalic),
              "code styles: an unstyled scope takes the enclosing span's look (CSS inheritance)");
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::MetaString, CodeScope::Meta), 0xFFFF0000u, Agentmaster::kCodeItalic), "code styles: meta.string -> string");
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::Number, CodeScope::VariableLanguage), 0xFF808080u, Agentmaster::kCodeUnderline),
              "code styles: then the enclosing scope's base (variable.language -> variable)");
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::Number, CodeScope::Plain), 0xFF111111u, 0) && StyleIs(ResolveCodeStyle(theme, CodeScope::Plain, CodeScope::Plain), 0xFF111111u, 0),
              "code styles: nothing styled = the theme's text, no weight / slant / underline");
        CHECK(StyleIs(ResolveCodeStyle(theme, CodeScope::Count, CodeScope::Count), 0xFF111111u, 0), "code styles: an out-of-range scope reads as the text");
    }

    void TestThemes()
    {
        constexpr size_t count = std::size(Agentmaster::kCodeThemes);
        CHECK(count == 8, "code themes: eight themes");
        CHECK(Agentmaster::kCodeThemes[0].id == Agentmaster::kDefaultCodeThemeId && Agentmaster::kDefaultCodeThemeId == L"rider-dark",
              "code themes: the default is JetBrains Rider Dark (the user's pick), listed first");
        CHECK(Agentmaster::kCodeThemes[0].name == L"JetBrains Rider Dark", "code themes: the default's name in the picker");
        bool uniqueIds = true;
        bool named = true;
        bool opaque = true;
        bool coreColored = true;
        for (size_t i = 0; i < count; ++i)
        {
            const auto& theme = Agentmaster::kCodeThemes[i];
            named = named && !theme.id.empty() && !theme.name.empty();
            for (size_t j = i + 1; j < count; ++j)
            {
                uniqueIds = uniqueIds && theme.id != Agentmaster::kCodeThemes[j].id;
            }
            opaque = opaque && (theme.text >> 24) == 0xFFu;
            for (const auto& style : theme.styles)
            {
                opaque = opaque && (style.argb == 0 || (style.argb >> 24) == 0xFFu);
            }
            // What every code view leans on: keywords, strings, comments and numbers stand apart from the text.
            for (const CodeScope scope : { CodeScope::Keyword, CodeScope::String, CodeScope::Comment, CodeScope::Number })
            {
                coreColored = coreColored && ResolveCodeStyle(theme, scope, CodeScope::Plain).argb != theme.text;
            }
        }
        CHECK(uniqueIds && named, "code themes: every theme has a name and an id of its own");
        CHECK(opaque, "code themes: every color is opaque or unset (a translucent run would show the card under it)");
        CHECK(coreColored, "code themes: every theme colors keywords, strings, comments and numbers apart from its text");
        CHECK(&Agentmaster::FindCodeTheme(L"monokai") != &Agentmaster::kCodeThemes[0] && Agentmaster::FindCodeTheme(L"monokai").id == L"monokai",
              "code themes: found by id");
        CHECK(&Agentmaster::FindCodeTheme(L"future-theme") == &Agentmaster::kCodeThemes[0] && &Agentmaster::FindCodeTheme(L"") == &Agentmaster::kCodeThemes[0],
              "code themes: an unknown or empty id is the default");
        CHECK(&Agentmaster::FindCodeTheme(L"Monokai") == &Agentmaster::kCodeThemes[0], "code themes: ids are exact (a settings value is written by the picker)");
    }

    void TestBundle()
    {
        std::string script;
        script.reserve(Agentmaster::CodeHighlightBundle::kSize);
        for (const auto piece : Agentmaster::CodeHighlightBundle::kPieces)
        {
            script.append(piece);
        }
        CHECK(script.size() == Agentmaster::CodeHighlightBundle::kSize, "code bundle: the pieces add up to kSize");
        CHECK(Agentmaster::Sha256Hex(script) == Agentmaster::CodeHighlightBundle::kSha256, "code bundle: the joined script hashes to kSha256");
        CHECK(Agentmaster::CodeHighlightBundle::kHighlightJsVersion == "11.11.1" && Agentmaster::CodeHighlightBundle::kLanguageCount >= 190,
              "code bundle: highlight.js 11.11.1 with every language it ships (190+)");
        CHECK(script.find("__amHighlight") != std::string::npos && script.find("hljs") != std::string::npos, "code bundle: the glue and highlight.js are both in it");
    }
}

void TestCodeHighlight()
{
    TestScopes();
    TestClasses();
    TestHtml();
    TestLines();
    TestHunkSides();
    TestLanguages();
    TestGuess();
    TestStyles();
    TestThemes();
    TestBundle();
}
