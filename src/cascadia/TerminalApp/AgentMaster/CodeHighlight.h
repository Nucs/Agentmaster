// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - CODE HIGHLIGHTING in the transcript overlay, its pure half (doc/agentmaster/TRANSCRIPT_OVERLAY.md §3o; the
// sixteenth ask's fourth change: "I want the code styled and highlighted, get one that supports many many languages" - the
// user's picks "highlight.js + QuickJS-ng", "JetBrains Rider Dark" as the default with other themes to pick, and "Diff cards +
// every code block").
//
// The highlighting itself is highlight.js (BSD-3, ~190 languages) run by QuickJS-ng on ONE dedicated thread
// (CodeHighlighter.h - the user's "run in a separate thread, dont get the ui thread stuck"); it answers with highlight.js's
// HTML (`<span class="hljs-keyword">def</span> ...`). What lives HERE (no QuickJS, no WinRT; the m5 harness tests all of it):
//   * CodeScope - the highlight.js scopes a theme colors, and CodeScopeOfClass (a span's class -> its scope);
//   * ParseHighlightHtml - highlight.js's HTML -> the plain text and its RUNS (start, length, scope, the enclosing scope), the
//     offsets in UTF-16 units (std::wstring's, a JavaScript string's);
//   * SplitCodeRunsByLine - a text's runs cut per line (a Diff hunk is highlighted whole, then drawn line by line);
//   * DiffHunkSideText - a hunk's old or new side as one text, and which row each of its lines is;
//   * CodeLanguageForPath / CodeFenceLanguage - the highlight.js language for a file (a Diff card) or a code fence's word;
//   * CodeTheme / ResolveCodeStyle - a theme's colors and the fallback rules CSS would apply (a compound scope falls back to
//     its base, an unstyled scope to its enclosing one, then to the theme's text). The theme TABLE is generated
//     (CodeHighlightThemes.h, from highlight.js's own CSS and two hand-made palettes: tools/code-highlight).
//
// Every literal is ASCII. Never throws except std::bad_alloc, which the callers' nets contain.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Agentmaster
{
    // The highlight.js scopes a theme can color, in the order of kCodeScopeNames (and of every CodeTheme::styles row - the
    // generator writes them in this order; ⚠ append a new scope LAST and regenerate). Plain = no span (the theme's text).
    enum class CodeScope : uint8_t
    {
        Plain = 0,
        Keyword,
        BuiltIn,
        Type,
        Literal,
        Number,
        Operator,
        Punctuation,
        Property,
        Regexp,
        String,
        CharEscape,
        Subst,
        Symbol,
        Title,
        TitleClass,
        TitleClassInherited,
        TitleFunction,
        Params,
        Comment,
        Doctag,
        Meta,
        MetaKeyword,
        MetaString,
        Section,
        Tag,
        Name,
        Attr,
        Attribute,
        Variable,
        VariableLanguage,
        VariableConstant,
        Bullet,
        Code,
        Emphasis,
        Strong,
        Formula,
        Link,
        Quote,
        SelectorTag,
        SelectorId,
        SelectorClass,
        SelectorAttr,
        SelectorPseudo,
        TemplateTag,
        TemplateVariable,
        Addition,
        Deletion,
        Count,
    };
    inline constexpr size_t kCodeScopeCount = static_cast<size_t>(CodeScope::Count);

    // Each scope's highlight.js name, dotted the way highlight.js writes scopes ("title.function" is emitted as the classes
    // "hljs-title function_"). Plain has none.
    inline constexpr std::array<std::string_view, kCodeScopeCount> kCodeScopeNames{
        "",
        "keyword",
        "built_in",
        "type",
        "literal",
        "number",
        "operator",
        "punctuation",
        "property",
        "regexp",
        "string",
        "char.escape",
        "subst",
        "symbol",
        "title",
        "title.class",
        "title.class.inherited",
        "title.function",
        "params",
        "comment",
        "doctag",
        "meta",
        "meta.keyword",
        "meta.string",
        "section",
        "tag",
        "name",
        "attr",
        "attribute",
        "variable",
        "variable.language",
        "variable.constant",
        "bullet",
        "code",
        "emphasis",
        "strong",
        "formula",
        "link",
        "quote",
        "selector-tag",
        "selector-id",
        "selector-class",
        "selector-attr",
        "selector-pseudo",
        "template-tag",
        "template-variable",
        "addition",
        "deletion",
    };

    // The scope a dotted scope name means ("title.function" -> TitleFunction); Plain for an unknown name.
    // Parameters: name - a kCodeScopeNames entry.
    // Returns the scope. Never throws.
    inline CodeScope CodeScopeOfName(std::string_view name) noexcept
    {
        if (name.empty())
        {
            return CodeScope::Plain;
        }
        for (size_t i = 1; i < kCodeScopeCount; ++i)
        {
            if (kCodeScopeNames[i] == name)
            {
                return static_cast<CodeScope>(i);
            }
        }
        return CodeScope::Plain;
    }

    // The scope a compound scope falls back to when a theme leaves it unstyled - what CSS does, since the span still carries
    // the base class ("hljs-title function_" is also ".hljs-title"): TitleClass / TitleFunction -> Title, VariableLanguage
    // / VariableConstant -> Variable, MetaKeyword -> Keyword, MetaString -> String, TitleClassInherited -> TitleClass.
    // Returns the base, or Plain for a scope that has none. Never throws.
    inline CodeScope CodeScopeBase(CodeScope scope) noexcept
    {
        switch (scope)
        {
        case CodeScope::TitleClass:
        case CodeScope::TitleFunction:
            return CodeScope::Title;
        case CodeScope::TitleClassInherited:
            return CodeScope::TitleClass;
        case CodeScope::VariableLanguage:
        case CodeScope::VariableConstant:
            return CodeScope::Variable;
        case CodeScope::MetaKeyword:
            return CodeScope::Keyword;
        case CodeScope::MetaString:
            return CodeScope::String;
        default:
            return CodeScope::Plain;
        }
    }

    // A span's scope from its class attribute: highlight.js writes a scope "a.b.c" as the classes "hljs-a b_ c__" (each
    // later part one more underscore), and an embedded language's wrapper as "language-xml". Inside a Meta span a keyword or
    // a string is the meta's own (".hljs-meta .hljs-keyword" in the CSS), as are the v10-style names "hljs-meta-keyword" /
    // "hljs-meta-string". A wrapper or an unknown scope is transparent: it takes `enclosing` (its text keeps the color around
    // it, as CSS would give it).
    // Parameters: classAttr - the attribute's value; enclosing - the scope of the span it sits in (Plain at the top).
    // Returns the scope. Never throws.
    inline CodeScope CodeScopeOfClass(std::string_view classAttr, CodeScope enclosing) noexcept
    {
        // The first class names the scope; the rest are its sub-scope parts.
        std::string_view first;
        std::array<std::string_view, 3> parts{};
        size_t partCount = 0;
        size_t at = 0;
        while (at < classAttr.size())
        {
            while (at < classAttr.size() && classAttr[at] == ' ')
            {
                ++at;
            }
            size_t end = at;
            while (end < classAttr.size() && classAttr[end] != ' ')
            {
                ++end;
            }
            if (end > at)
            {
                const std::string_view token = classAttr.substr(at, end - at);
                if (first.empty())
                {
                    first = token;
                }
                else if (partCount < parts.size())
                {
                    parts[partCount++] = token;
                }
            }
            at = end;
        }
        constexpr std::string_view prefix = "hljs-";
        if (first.size() <= prefix.size() || first.substr(0, prefix.size()) != prefix)
        {
            return enclosing; // "language-xml" and anything else: a wrapper
        }
        std::string name{ first.substr(prefix.size()) };
        if (name == "meta-keyword")
        {
            return CodeScope::MetaKeyword;
        }
        if (name == "meta-string")
        {
            return CodeScope::MetaString;
        }
        for (size_t p = 0; p < partCount; ++p)
        {
            // "function_" / "inherited__": the part without its trailing underscores.
            std::string_view part = parts[p];
            while (!part.empty() && part.back() == '_')
            {
                part.remove_suffix(1);
            }
            name += '.';
            name += part;
        }
        if (enclosing == CodeScope::Meta || enclosing == CodeScope::MetaKeyword || enclosing == CodeScope::MetaString)
        {
            if (name == "keyword")
            {
                return CodeScope::MetaKeyword;
            }
            if (name == "string")
            {
                return CodeScope::MetaString;
            }
        }
        const CodeScope scope = CodeScopeOfName(name);
        if (scope != CodeScope::Plain)
        {
            return scope;
        }
        // "title.class.inherited" is listed; a longer compound we do not know falls back to its first known prefix
        // ("title.function.invoke" -> title.function -> title).
        while (true)
        {
            const size_t dot = name.rfind('.');
            if (dot == std::string::npos)
            {
                break;
            }
            name.erase(dot);
            if (const CodeScope shorter = CodeScopeOfName(name); shorter != CodeScope::Plain)
            {
                return shorter;
            }
        }
        return enclosing;
    }

    // One colored stretch of a text: [start, start + length) in UTF-16 units, its scope and the scope of the span it sits in
    // (Plain at the top) - the fallback when a theme leaves `scope` unstyled (ResolveCodeStyle).
    struct CodeRun
    {
        uint32_t start = 0;
        uint32_t length = 0;
        CodeScope scope = CodeScope::Plain;
        CodeScope outer = CodeScope::Plain;

        bool operator==(const CodeRun&) const = default;
    };

    // highlight.js's HTML -> the text it highlights and its runs. The HTML holds only `<span class="...">`, `</span>`, the
    // escapes highlight.js writes (&amp; &lt; &gt; &quot; &#x27;, plus any &#NN; / &#xHH;) and UTF-8 text; the runs cover
    // only the text inside spans (the rest is plain), each a stretch of one innermost scope, adjacent equal ones merged.
    // Parameters: html - the UTF-8 HTML; text - receives the decoded text (UTF-16); runs - receives the runs (in order).
    // Returns false for anything else (another tag, an unclosed span, a stray </span>, an unknown entity, broken UTF-8) - the
    // caller then draws the code plain. Throws std::bad_alloc only.
    inline bool ParseHighlightHtml(std::string_view html, std::wstring& text, std::vector<CodeRun>& runs)
    {
        text.clear();
        runs.clear();
        std::vector<CodeScope> stack;
        stack.reserve(8);
        const auto appendText = [&](char32_t cp) {
            const auto before = static_cast<uint32_t>(text.size());
            if (cp >= 0x10000)
            {
                cp -= 0x10000;
                text += static_cast<wchar_t>(0xD800 + (cp >> 10));
                text += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
            }
            else
            {
                text += static_cast<wchar_t>(cp);
            }
            if (stack.empty() || stack.back() == CodeScope::Plain)
            {
                return; // plain text - outside every span, or inside a transparent wrapper at the top ("hljs-function"): no run
            }
            const CodeScope scope = stack.back();
            const CodeScope outer = stack.size() >= 2 ? stack[stack.size() - 2] : CodeScope::Plain;
            const auto added = static_cast<uint32_t>(text.size()) - before;
            if (!runs.empty() && runs.back().scope == scope && runs.back().outer == outer && runs.back().start + runs.back().length == before)
            {
                runs.back().length += added;
                return;
            }
            runs.push_back(CodeRun{ before, added, scope, outer });
        };
        size_t i = 0;
        while (i < html.size())
        {
            const char ch = html[i];
            if (ch == '<')
            {
                constexpr std::string_view open = "<span class=\"";
                constexpr std::string_view close = "</span>";
                if (html.substr(i, close.size()) == close)
                {
                    if (stack.empty())
                    {
                        return false; // a stray </span>
                    }
                    stack.pop_back();
                    i += close.size();
                    continue;
                }
                if (html.substr(i, open.size()) != open)
                {
                    return false; // another tag: not highlight.js's output
                }
                const size_t valueStart = i + open.size();
                const size_t quote = html.find('"', valueStart);
                if (quote == std::string_view::npos || quote + 1 >= html.size() || html[quote + 1] != '>')
                {
                    return false;
                }
                stack.push_back(CodeScopeOfClass(html.substr(valueStart, quote - valueStart), stack.empty() ? CodeScope::Plain : stack.back()));
                i = quote + 2;
                continue;
            }
            if (ch == '&')
            {
                const size_t semi = html.find(';', i);
                if (semi == std::string_view::npos || semi - i > 10)
                {
                    return false;
                }
                const std::string_view entity = html.substr(i + 1, semi - i - 1);
                char32_t cp = 0;
                if (entity == "amp")
                {
                    cp = U'&';
                }
                else if (entity == "lt")
                {
                    cp = U'<';
                }
                else if (entity == "gt")
                {
                    cp = U'>';
                }
                else if (entity == "quot")
                {
                    cp = U'"';
                }
                else if (entity == "apos")
                {
                    cp = U'\'';
                }
                else if (entity.size() >= 2 && entity[0] == '#')
                {
                    const bool hex = entity[1] == 'x' || entity[1] == 'X';
                    const std::string_view digits = entity.substr(hex ? 2 : 1);
                    if (digits.empty())
                    {
                        return false;
                    }
                    for (const char d : digits)
                    {
                        uint32_t value = 0;
                        if (d >= '0' && d <= '9')
                        {
                            value = static_cast<uint32_t>(d - '0');
                        }
                        else if (hex && d >= 'a' && d <= 'f')
                        {
                            value = static_cast<uint32_t>(d - 'a' + 10);
                        }
                        else if (hex && d >= 'A' && d <= 'F')
                        {
                            value = static_cast<uint32_t>(d - 'A' + 10);
                        }
                        else
                        {
                            return false;
                        }
                        cp = cp * (hex ? 16u : 10u) + value;
                        if (cp > 0x10FFFF)
                        {
                            return false;
                        }
                    }
                }
                else
                {
                    return false;
                }
                appendText(cp);
                i = semi + 1;
                continue;
            }
            // UTF-8: a lead byte and its continuation bytes.
            const auto byte = static_cast<unsigned char>(ch);
            char32_t cp = 0;
            size_t extra = 0;
            if (byte < 0x80)
            {
                cp = byte;
            }
            else if ((byte & 0xE0) == 0xC0)
            {
                cp = byte & 0x1F;
                extra = 1;
            }
            else if ((byte & 0xF0) == 0xE0)
            {
                cp = byte & 0x0F;
                extra = 2;
            }
            else if ((byte & 0xF8) == 0xF0)
            {
                cp = byte & 0x07;
                extra = 3;
            }
            else
            {
                return false;
            }
            if (extra > 0 && i + extra >= html.size())
            {
                return false; // a sequence cut short by the end of the HTML
            }
            for (size_t k = 1; k <= extra; ++k)
            {
                const auto next = static_cast<unsigned char>(html[i + k]);
                if ((next & 0xC0) != 0x80)
                {
                    return false;
                }
                cp = (cp << 6) | (next & 0x3F);
            }
            appendText(cp);
            i += 1 + extra;
        }
        return stack.empty();
    }

    // A text's runs cut per line: line k is the text between the k-th and the (k+1)-th '\n' (a trailing '\r' belongs to
    // its line); each line's runs are relative to the line's start, the newline itself in no run.
    // Parameters: text - the highlighted text; runs - its runs (ParseHighlightHtml's, in order).
    // Returns one vector per line (the text's '\n' count + 1). Throws std::bad_alloc only.
    inline std::vector<std::vector<CodeRun>> SplitCodeRunsByLine(std::wstring_view text, const std::vector<CodeRun>& runs)
    {
        std::vector<size_t> lineStarts{ 0 };
        for (size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == L'\n')
            {
                lineStarts.push_back(i + 1);
            }
        }
        std::vector<std::vector<CodeRun>> lines(lineStarts.size());
        size_t line = 0;
        for (const auto& run : runs)
        {
            size_t start = run.start;
            const size_t end = (std::min)(static_cast<size_t>(run.start) + run.length, text.size());
            while (start < end)
            {
                while (line + 1 < lineStarts.size() && lineStarts[line + 1] <= start)
                {
                    ++line;
                }
                // The line ends at its newline (excluded), or at the text's end.
                const size_t lineEnd = line + 1 < lineStarts.size() ? lineStarts[line + 1] - 1 : text.size();
                const size_t pieceEnd = (std::min)(end, lineEnd);
                if (pieceEnd > start)
                {
                    lines[line].push_back(CodeRun{ static_cast<uint32_t>(start - lineStarts[line]), static_cast<uint32_t>(pieceEnd - start), run.scope, run.outer });
                }
                start = pieceEnd < end ? pieceEnd + 1 : end; // past the newline
            }
        }
        return lines;
    }

    // One side of a unified-diff hunk as ONE text, so highlighting sees its lines in context (a string or a comment over
    // several lines stays one): the new side is its context and added rows, the old side its context and removed rows; a
    // "\ No newline" marker belongs to neither. `rowOfLine` maps each line of the text to the row it came from.
    // Parameters: rows - the hunk's rows as DiffHunk keeps them (the mark first: ' ', '+', '-', '\\'); newSide - which side;
    //             rowOfLine - receives the row index of each line.
    // Returns the text (lines joined with '\n'). Throws std::bad_alloc only.
    inline std::wstring DiffHunkSideText(const std::vector<std::wstring>& rows, bool newSide, std::vector<size_t>& rowOfLine)
    {
        rowOfLine.clear();
        std::wstring text;
        for (size_t r = 0; r < rows.size(); ++r)
        {
            const std::wstring& row = rows[r];
            const wchar_t mark = row.empty() ? L' ' : row[0];
            const bool take = mark == L' ' || (newSide ? mark == L'+' : mark == L'-');
            if (!take)
            {
                continue;
            }
            if (!rowOfLine.empty())
            {
                text += L'\n';
            }
            text.append(row.empty() ? std::wstring_view{} : std::wstring_view{ row }.substr(1));
            rowOfLine.push_back(r);
        }
        return text;
    }

    namespace codehighlight_detail
    {
        // ASCII lower case of a wide string (file names and fence words are ASCII where it matters).
        inline std::string LowerAscii(std::wstring_view text)
        {
            std::string out;
            out.reserve(text.size());
            for (const wchar_t ch : text)
            {
                if (ch > 0x7F)
                {
                    return {}; // a non-ASCII extension or word names no highlight.js language
                }
                out += static_cast<char>(ch >= L'A' && ch <= L'Z' ? ch - L'A' + L'a' : ch);
            }
            return out;
        }
    }

    // The highlight.js language for a file, from its name: a few names that are languages of their own (Dockerfile,
    // Makefile, CMakeLists.txt), then its extension mapped where highlight.js knows it under another name (.h -> cpp, .xaml
    // and every MSBuild / manifest file -> xml, .ps1 -> powershell, .bat -> dos, .toml -> ini, ...), else the extension
    // itself (highlight.js resolves its own aliases: "py", "ts", "rs"...). "" for no extension, or one that is only ever
    // plain text (.txt, .log, .output, .csv): such a file is never highlighted and never guessed.
    // Parameters: path - the file (either separator).
    // Returns the language or alias, lower case. Throws std::bad_alloc only.
    inline std::string CodeLanguageForPath(std::wstring_view path)
    {
        const size_t slash = path.find_last_of(L"/\\");
        const std::wstring_view name = slash == std::wstring_view::npos ? path : path.substr(slash + 1);
        // The special names in lower case ("" for a name that is not ASCII: it is none of them - and its EXTENSION is still
        // read below, so "naïve.py" is Python).
        const std::string lowered = codehighlight_detail::LowerAscii(name);
        if (lowered == "dockerfile" || lowered.rfind("dockerfile.", 0) == 0)
        {
            return "dockerfile";
        }
        if (lowered == "makefile" || lowered == "gnumakefile")
        {
            return "makefile";
        }
        if (lowered == "cmakelists.txt")
        {
            return "cmake";
        }
        const size_t dot = name.rfind(L'.');
        if (dot == std::wstring_view::npos || dot + 1 == name.size())
        {
            return {};
        }
        const std::string ext = codehighlight_detail::LowerAscii(name.substr(dot + 1));
        if (ext.empty())
        {
            return {}; // a non-ASCII extension names no highlight.js language
        }
        struct Mapping
        {
            std::string_view ext;
            std::string_view language;
        };
        static constexpr Mapping kMappings[] = {
            { "h", "cpp" }, { "hh", "cpp" }, { "hpp", "cpp" }, { "hxx", "cpp" }, { "inl", "cpp" }, { "ipp", "cpp" }, { "idl", "cpp" },
            { "cc", "cpp" }, { "cxx", "cpp" }, { "c", "c" }, { "cs", "csharp" }, { "csx", "csharp" },
            { "xaml", "xml" }, { "csproj", "xml" }, { "vcxproj", "xml" }, { "vbproj", "xml" }, { "fsproj", "xml" }, { "wapproj", "xml" },
            { "props", "xml" }, { "targets", "xml" }, { "slnx", "xml" }, { "filters", "xml" }, { "resw", "xml" }, { "resx", "xml" },
            { "appxmanifest", "xml" }, { "manifest", "xml" }, { "config", "xml" }, { "nuspec", "xml" }, { "xsd", "xml" },
            { "xsl", "xml" }, { "xslt", "xml" }, { "svg", "xml" }, { "plist", "xml" }, { "html", "xml" }, { "htm", "xml" },
            { "xhtml", "xml" }, { "ps1", "powershell" }, { "psm1", "powershell" }, { "psd1", "powershell" },
            { "bat", "dos" }, { "cmd", "dos" }, { "sh", "bash" }, { "zsh", "bash" }, { "toml", "ini" }, { "cfg", "ini" },
            { "conf", "ini" }, { "jsonc", "json" }, { "jsonl", "json" }, { "ipynb", "json" }, { "mjs", "javascript" },
            { "cjs", "javascript" }, { "jsx", "javascript" }, { "mts", "typescript" }, { "cts", "typescript" }, { "tsx", "typescript" },
            { "kts", "kotlin" }, { "pyw", "python" }, { "pyi", "python" }, { "fsx", "fsharp" }, { "fsi", "fsharp" },
            { "vb", "vbnet" }, { "patch", "diff" }, { "markdown", "markdown" }, { "gql", "graphql" }, { "tex", "latex" },
        };
        for (const auto& mapping : kMappings)
        {
            if (mapping.ext == ext)
            {
                return std::string{ mapping.language };
            }
        }
        static constexpr std::string_view kPlain[] = { "txt", "log", "output", "out", "csv", "tsv", "lock" };
        for (const auto plain : kPlain)
        {
            if (plain == ext)
            {
                return {};
            }
        }
        return ext; // highlight.js's aliases cover the rest ("py", "ts", "rs", "go", "md", "yml", ...)
    }

    // What a code fence's info string asks for: its first word, lower case, pandoc's "{.python}" braces dropped, with
    // "c++" / "c#" spelled the way highlight.js knows them. "" = the fence names no language (the caller may guess one);
    // "plaintext" = it asks for plain text by name ("text", "plain", "txt", "output", "console", "log"): never highlighted,
    // never guessed.
    // Parameters: info - the fence's info string (MarkdownBlocks' MdBlock::info / infoRest).
    // Returns the language, "", or "plaintext". Throws std::bad_alloc only.
    inline std::string CodeFenceLanguage(std::wstring_view info)
    {
        size_t start = 0;
        while (start < info.size() && (info[start] == L' ' || info[start] == L'\t' || info[start] == L'{' || info[start] == L'.'))
        {
            ++start;
        }
        size_t end = start;
        while (end < info.size() && info[end] != L' ' && info[end] != L'\t' && info[end] != L'}' && info[end] != L',')
        {
            ++end;
        }
        std::string word = codehighlight_detail::LowerAscii(info.substr(start, end - start));
        if (word == "c++")
        {
            return "cpp";
        }
        if (word == "c#")
        {
            return "csharp";
        }
        if (word == "text" || word == "plain" || word == "txt" || word == "output" || word == "console" || word == "log" || word == "plaintext")
        {
            return "plaintext";
        }
        return word;
    }

    // Bounds on what is highlighted (each a code block, a hunk's side or a file): a text past kCodeHighlightMaxChars is drawn
    // plain (a highlighted 5,000-line block would be tens of thousands of XAML runs, and seconds of the highlighter); a fence
    // that names no language is GUESSED only between kCodeGuessMinChars and kCodeGuessMaxChars and up to kCodeGuessMaxLines
    // lines (a guess tries ~25 languages: ~150 ms for 10 lines, measured - and a two-word block guesses wrong).
    inline constexpr size_t kCodeHighlightMaxChars = 120'000;
    inline constexpr size_t kCodeGuessMinChars = 40;
    inline constexpr size_t kCodeGuessMaxChars = 6'000;
    inline constexpr size_t kCodeGuessMaxLines = 120;

    // Whether a code text may be guessed (a fence with no language): within the guess bounds above.
    // Parameters: code - the text.
    // Returns true when a guess is worth its cost. Never throws.
    inline bool CodeGuessable(std::wstring_view code) noexcept
    {
        if (code.size() < kCodeGuessMinChars || code.size() > kCodeGuessMaxChars)
        {
            return false;
        }
        size_t lines = 1;
        for (const wchar_t ch : code)
        {
            lines += ch == L'\n' ? 1 : 0;
        }
        return lines <= kCodeGuessMaxLines;
    }

    // One scope's look in a theme: its color (0xAARRGGBB; 0 = the theme sets none) and its weight / slant / underline.
    struct CodeStyle
    {
        uint32_t argb = 0;
        uint8_t flags = 0; // kCodeBold | kCodeItalic | kCodeUnderline
    };
    inline constexpr uint8_t kCodeBold = 1;
    inline constexpr uint8_t kCodeItalic = 2;
    inline constexpr uint8_t kCodeUnderline = 4;

    // A color theme: its settings id, the name the picker shows, its plain text color, and a style per scope (kCodeScopeNames
    // order). The table is CodeHighlightThemes.h (generated).
    struct CodeTheme
    {
        std::wstring_view id;
        std::wstring_view name;
        uint32_t text = 0xFFD4D4D4;
        std::array<CodeStyle, kCodeScopeCount> styles{};
    };

    // The look of a run in `theme`, as CSS would give it: the run's scope if the theme styles it, else that scope's base
    // (CodeScopeBase: "hljs-title function_" is also .hljs-title), else the enclosing span's scope and ITS base, else the
    // theme's text (no flags). A color comes from the first of those that sets one; the flags from the same step.
    // Parameters: theme - the theme; scope / outer - the run's (CodeRun).
    // Returns the style, its argb never 0. Never throws.
    inline CodeStyle ResolveCodeStyle(const CodeTheme& theme, CodeScope scope, CodeScope outer) noexcept
    {
        const CodeScope chain[] = { scope, CodeScopeBase(scope), CodeScopeBase(CodeScopeBase(scope)), outer, CodeScopeBase(outer) };
        for (const CodeScope candidate : chain)
        {
            if (candidate == CodeScope::Plain || static_cast<size_t>(candidate) >= kCodeScopeCount)
            {
                continue;
            }
            const CodeStyle& style = theme.styles[static_cast<size_t>(candidate)];
            if (style.argb != 0)
            {
                return style;
            }
        }
        return CodeStyle{ theme.text, 0 };
    }
}
