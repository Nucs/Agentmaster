# SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Agentmaster - the transcript overlay's CODE HIGHLIGHTING data (doc/agentmaster/TRANSCRIPT_OVERLAY.md §3o): writes the two
# generated headers from a pinned highlight.js release.
#
#   CodeHighlightBundle.h - the JavaScript QuickJS-ng runs on the highlighter thread (CodeHighlighter.cpp, the app's only
#                           includer; the m5 harness's TestCodeHighlight includes it too, to check its size and hash): a
#                           console stub, highlight.js's core, EVERY language it ships (192 in 11.11.1), and Agentmaster's
#                           glue (__amHighlight), as string pieces that stay under MSVC's literal limits.
#   CodeHighlightThemes.h - the color themes the overlay's picker offers, in CodeHighlight.h's scope order: six parsed from
#                           highlight.js's own CSS (GitHub Dark, One Dark, Monokai, Dracula, Nord, Tokyo Night) and two made
#                           by hand (JetBrains Rider Dark - the default, the user's pick - and VS Code Dark+).
#
# Commands:
#   python tools/code-highlight/code_highlight.py fetch   downloads the pinned release into obj/code-highlight (once; the
#                                                          SHA-256 is checked, a mismatch stops everything)
#   python tools/code-highlight/code_highlight.py gen     writes both headers (fetching first when needed)
#   python tools/code-highlight/code_highlight.py check   regenerates in memory and fails when a committed header differs
#
# Licenses: highlight.js is BSD-3-Clause (its LICENSE is kept in NOTICE.md / THIRD-PARTY-NOTICES.txt); the themes' CSS
# carries its authors' notices in highlight.js's repository.
"""Generate the transcript overlay's code-highlighting headers from a pinned highlight.js release.

`fetch` downloads the pinned tarball (SHA-256 checked), `gen` writes CodeHighlightBundle.h (the JavaScript QuickJS-ng runs)
and CodeHighlightThemes.h (the color themes), `check` fails when a committed header differs from a fresh generation. See
the comment block above for what each header holds and why.
"""

import hashlib
import io
import os
import re
import sys
import tarfile
import urllib.request

VERSION = "11.11.1"
URL = f"https://github.com/highlightjs/cdn-release/archive/refs/tags/{VERSION}.tar.gz"
SHA256 = "775d3b84a570a1861f05188178b15ca7e54daf630ecf8ec85d30f5b41f6dc9ae"

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CACHE = os.path.join(ROOT, "obj", "code-highlight")
TARBALL = os.path.join(CACHE, f"highlightjs-cdn-release-{VERSION}.tar.gz")
AM = os.path.join(ROOT, "src", "cascadia", "TerminalApp", "AgentMaster")
BUNDLE_H = os.path.join(AM, "CodeHighlightBundle.h")
THEMES_H = os.path.join(AM, "CodeHighlightThemes.h")
PREFIX = f"cdn-release-{VERSION}/build/"

# CodeHighlight.h's kCodeScopeNames, in order (index 0 = Plain). ⚠ Keep in step with the header: TestCodeHighlight checks
# that every theme row has kCodeScopeCount entries.
SCOPES = [
    "", "keyword", "built_in", "type", "literal", "number", "operator", "punctuation", "property", "regexp", "string",
    "char.escape", "subst", "symbol", "title", "title.class", "title.class.inherited", "title.function", "params", "comment",
    "doctag", "meta", "meta.keyword", "meta.string", "section", "tag", "name", "attr", "attribute", "variable",
    "variable.language", "variable.constant", "bullet", "code", "emphasis", "strong", "formula", "link", "quote",
    "selector-tag", "selector-id", "selector-class", "selector-attr", "selector-pseudo", "template-tag", "template-variable",
    "addition", "deletion",
]

# The languages a fence that names none is GUESSED among (highlightAuto over all ~190 would take seconds per block in
# QuickJS, and rare grammars win guesses they should not).
GUESS_SUBSET = [
    "bash", "c", "cpp", "csharp", "css", "diff", "dos", "go", "ini", "java", "javascript", "json", "kotlin", "markdown",
    "php", "powershell", "python", "ruby", "rust", "shell", "sql", "swift", "typescript", "xml", "yaml",
]

# The glue: the one function the highlighter thread calls. A known language is highlighted with it; otherwise, when the
# caller allows a guess, highlight.js guesses among GUESS_SUBSET and a weak guess (relevance < 5) counts as none. The
# answer's first line is the language used, the rest highlight.js's HTML; null = draw it plain.
GLUE = """
(function () {
  var subset = %SUBSET%;
  globalThis.__amHighlight = function (code, lang, guess) {
    try {
      if (lang && lang !== 'plaintext' && hljs.getLanguage(lang)) {
        return lang + '\\n' + hljs.highlight(code, { language: lang, ignoreIllegals: true }).value;
      }
      if (!guess || lang === 'plaintext') { return null; }
      var r = hljs.highlightAuto(code, subset);
      if (!r.language || r.relevance < 5) { return null; }
      return r.language + '\\n' + r.value;
    } catch (e) {
      return null;
    }
  };
  globalThis.__amLanguageCount = hljs.listLanguages().length;
})();
"""

# QuickJS-ng without its libc has no console; highlight.js warns through it in a few paths.
CONSOLE_STUB = "if (typeof console === 'undefined') { globalThis.console = { log: function () {}, info: function () {}, warn: function () {}, error: function () {}, debug: function () {} }; }\n"

# ---- the themes ----

# CSS selectors (whitespace collapsed, "a > b" as "a>b") -> the scope they style. Anything else (language-specific
# selectors, pseudo-classes, the v10 wrappers) is ignored.
SELECTORS = {
    ".hljs-keyword": "keyword", ".hljs-built_in": "built_in", ".hljs-type": "type", ".hljs-literal": "literal",
    ".hljs-number": "number", ".hljs-operator": "operator", ".hljs-punctuation": "punctuation", ".hljs-property": "property",
    ".hljs-regexp": "regexp", ".hljs-string": "string", ".hljs-char.escape_": "char.escape", ".hljs-subst": "subst",
    ".hljs-symbol": "symbol", ".hljs-title": "title", ".hljs-title.class_": "title.class", ".hljs-class .hljs-title": "title.class",
    ".hljs-title.class_.inherited__": "title.class.inherited", ".hljs-title.function_": "title.function",
    ".hljs-function .hljs-title": "title.function", ".hljs-function>.hljs-title": "title.function",
    ".hljs-title.hljs-function": "title.function", ".hljs-params": "params", ".hljs-comment": "comment",
    ".hljs-doctag": "doctag", ".hljs-meta": "meta", ".hljs-meta .hljs-keyword": "meta.keyword",
    ".hljs-meta-keyword": "meta.keyword", ".hljs-meta .hljs-string": "meta.string", ".hljs-meta-string": "meta.string",
    ".hljs-section": "section", ".hljs-tag": "tag", ".hljs-name": "name", ".hljs-attr": "attr", ".hljs-attribute": "attribute",
    ".hljs-variable": "variable", ".hljs-variable.language_": "variable.language", ".hljs-variable.constant_": "variable.constant",
    ".hljs-bullet": "bullet", ".hljs-code": "code", ".hljs-emphasis": "emphasis", ".hljs-strong": "strong",
    ".hljs-formula": "formula", ".hljs-link": "link", ".hljs-quote": "quote", ".hljs-selector-tag": "selector-tag",
    ".hljs-selector-id": "selector-id", ".hljs-selector-class": "selector-class", ".hljs-selector-attr": "selector-attr",
    ".hljs-selector-pseudo": "selector-pseudo", ".hljs-template-tag": "template-tag",
    ".hljs-template-variable": "template-variable", ".hljs-addition": "addition", ".hljs-deletion": "deletion",
}
NAMED_COLORS = {"white": "#ffffff", "black": "#000000"}

# The themes parsed from highlight.js's CSS: (id, the name the picker shows, the style file).
CSS_THEMES = [
    ("github-dark", "GitHub Dark", "styles/github-dark.min.css"),
    ("one-dark", "One Dark", "styles/atom-one-dark.min.css"),
    ("monokai", "Monokai", "styles/monokai.min.css"),
    ("dracula", "Dracula", "styles/base16/dracula.min.css"),
    ("nord", "Nord", "styles/nord.min.css"),
    ("tokyo-night", "Tokyo Night", "styles/tokyo-night-dark.min.css"),
]

B, I, U = 1, 2, 4  # CodeHighlight.h kCodeBold / kCodeItalic / kCodeUnderline

# JetBrains Rider's dark scheme (the user's default pick): blue keywords, amber strings, green comments, purple types,
# teal-green methods, cyan fields - Rider's own colors where highlight.js has a matching scope.
RIDER_DARK = ("rider-dark", "JetBrains Rider Dark", "#bdbdbd", {
    "keyword": "#6c95eb", "built_in": "#39cc8f", "type": "#c191ff", "literal": "#6c95eb", "number": "#ed94c0",
    "regexp": "#c9a26d", "string": "#c9a26d", "char.escape": "#ed94c0", "symbol": "#ed94c0", "title": "#39cc8f",
    "title.class": "#c191ff", "title.function": "#39cc8f", "comment": "#85c46c", "doctag": ("#85c46c", B), "meta": "#bbb529",
    "meta.string": "#c9a26d", "section": ("#6c95eb", B), "tag": "#6c95eb", "name": "#6c95eb", "attr": "#66c3cc",
    "attribute": "#66c3cc", "variable.language": "#6c95eb", "variable.constant": "#66c3cc", "property": "#66c3cc",
    "bullet": "#6c95eb", "code": "#c9a26d", "emphasis": ("#bdbdbd", I), "strong": ("#bdbdbd", B), "formula": "#c9a26d",
    "link": ("#66c3cc", U), "quote": "#85c46c", "selector-tag": "#6c95eb", "selector-id": "#ed94c0", "selector-class": "#c191ff",
    "selector-attr": "#66c3cc", "selector-pseudo": "#39cc8f", "template-tag": "#6c95eb", "template-variable": "#66c3cc",
    "addition": "#85c46c", "deletion": "#e06c75",
})
# VS Code's default dark theme (Dark+): its token colors where highlight.js has a matching scope.
VSCODE_DARK_PLUS = ("vscode-dark-plus", "VS Code Dark+", "#d4d4d4", {
    "keyword": "#569cd6", "built_in": "#dcdcaa", "type": "#4ec9b0", "literal": "#569cd6", "number": "#b5cea8",
    "regexp": "#d16969", "string": "#ce9178", "char.escape": "#d7ba7d", "symbol": "#b5cea8", "title": "#dcdcaa",
    "title.class": "#4ec9b0", "title.function": "#dcdcaa", "params": "#9cdcfe", "comment": "#6a9955", "doctag": "#569cd6",
    "meta": "#c586c0", "meta.keyword": "#c586c0", "meta.string": "#ce9178", "section": ("#569cd6", B), "tag": "#569cd6",
    "name": "#569cd6", "attr": "#9cdcfe", "attribute": "#9cdcfe", "variable": "#9cdcfe", "variable.language": "#569cd6",
    "variable.constant": "#4fc1ff", "property": "#9cdcfe", "bullet": "#6796e6", "code": "#ce9178", "emphasis": ("#d4d4d4", I),
    "strong": ("#d4d4d4", B), "formula": "#ce9178", "link": ("#3794ff", U), "quote": "#6a9955", "selector-tag": "#d7ba7d",
    "selector-id": "#d7ba7d", "selector-class": "#d7ba7d", "selector-attr": "#d7ba7d", "selector-pseudo": "#d7ba7d",
    "template-tag": "#569cd6", "template-variable": "#9cdcfe", "addition": "#b5cea8", "deletion": "#ce9178",
})


def die(message):
    """Stop the script with an error: nothing is written after a failed step.

    Args:
        message: what went wrong, printed to stderr after the script's name.

    Raises:
        SystemExit: always (exit code 1).
    """
    print("code_highlight: " + message, file=sys.stderr)
    sys.exit(1)


def fetch():
    """Make sure the pinned release is in the cache, downloading it once, and check its SHA-256.

    A mismatch stops everything: a tampered or truncated download must never reach the generated headers.

    Returns:
        The cached tarball's path.

    Raises:
        SystemExit: the download's hash does not match SHA256.
        urllib.error.URLError / OSError: the download or the cache write failed (no partial file is left as the tarball).
    """
    if not os.path.exists(TARBALL):
        os.makedirs(CACHE, exist_ok=True)
        print(f"downloading {URL}")
        with urllib.request.urlopen(URL) as response:
            data = response.read()
        with open(TARBALL + ".part", "wb") as f:
            f.write(data)
        os.replace(TARBALL + ".part", TARBALL)
    with open(TARBALL, "rb") as f:
        digest = hashlib.sha256(f.read()).hexdigest()
    if digest != SHA256:
        die(f"{TARBALL}: SHA-256 {digest}, expected {SHA256} - delete it and fetch again, or check the pin")
    return TARBALL


def release_files():
    """Read every file under the release's build/ folder.

    Returns:
        {path under build/ (forward slashes): its bytes}.

    Raises:
        SystemExit: the cached tarball fails its hash check (fetch).
        tarfile.TarError / OSError: the tarball cannot be read.
    """
    files = {}
    with tarfile.open(fetch(), "r:gz") as t:
        for member in t.getmembers():
            if member.isfile() and member.name.startswith(PREFIX):
                files[member.name[len(PREFIX):]] = t.extractfile(member).read()
    return files


def normalize_selector(selector):
    """One spelling per CSS selector, so SELECTORS can be looked up directly.

    Args:
        selector: one selector of a rule's comma-separated list.

    Returns:
        The selector with its whitespace collapsed to single spaces and none around a child combinator (">").
    """
    selector = re.sub(r"\s+", " ", selector.strip())
    return re.sub(r"\s*>\s*", ">", selector)


def parse_color(value):
    """A CSS color as "#rrggbb", for the colors highlight.js's themes write.

    Args:
        value: the declaration's value ("#abc", "#aabbcc", "white", "rgba(...)").

    Returns:
        "#rrggbb" lower case, or None for anything else (rgba() and friends only ever color backgrounds here).
    """
    value = value.strip().lower()
    value = NAMED_COLORS.get(value, value)
    m = re.fullmatch(r"#([0-9a-f]{3}|[0-9a-f]{6})", value)
    if not m:
        return None  # rgba(...) and the like: only backgrounds use them here
    hexes = m.group(1)
    if len(hexes) == 3:
        hexes = "".join(c * 2 for c in hexes)
    return "#" + hexes


def parse_css_theme(css):
    """Read a highlight.js style sheet into a theme: the text color and each scope's color and flags.

    Rules are merged in order (a later declaration of a property wins, as in CSS); selectors SELECTORS does not know are
    ignored (language-specific ones, pseudo-classes, the v10 wrappers), and so are backgrounds.

    Args:
        css: the style sheet's text (minified or not).

    Returns:
        (text color "#rrggbb", {scope name: [color "#rrggbb" or None, flags]}).

    Raises:
        SystemExit: the sheet sets no text color on .hljs.
    """
    css = re.sub(r"/\*.*?\*/", "", css, flags=re.S)
    text = None
    styles = {}
    for selectors, body in re.findall(r"([^{}]+)\{([^{}]*)\}", css):
        props = {}
        for declaration in body.split(";"):
            if ":" not in declaration:
                continue
            name, value = declaration.split(":", 1)
            props[name.strip().lower()] = value.strip().lower()
        for selector in selectors.split(","):
            selector = normalize_selector(selector)
            if selector == ".hljs":
                if "color" in props and parse_color(props["color"]):
                    text = parse_color(props["color"])
                continue
            scope = SELECTORS.get(selector)
            if scope is None:
                continue
            entry = styles.setdefault(scope, [None, 0])
            if "color" in props and parse_color(props["color"]):
                entry[0] = parse_color(props["color"])
            if "font-weight" in props:
                bold = props["font-weight"] in ("bold", "bolder", "600", "700", "800", "900")
                entry[1] = (entry[1] | B) if bold else (entry[1] & ~B)
            if "font-style" in props:
                italic = props["font-style"] == "italic"
                entry[1] = (entry[1] | I) if italic else (entry[1] & ~I)
            if "text-decoration" in props:
                under = "underline" in props["text-decoration"]
                entry[1] = (entry[1] | U) if under else (entry[1] & ~U)
    if text is None:
        die("a theme without a .hljs text color")
    return text, styles


def hand_theme(spec):
    """A hand-made theme in the shape parse_css_theme returns.

    Args:
        spec: (id, picker name, text color, {scope: color or (color, flags)}).

    Returns:
        (id, name, text color, {scope: [color, flags]}).

    Raises:
        SystemExit: the table names a scope SCOPES does not have (a typo would silently color nothing).
    """
    theme_id, name, text, table = spec
    styles = {}
    for scope, value in table.items():
        if scope not in SCOPES:
            die(f"{theme_id}: unknown scope {scope}")
        styles[scope] = [value[0], value[1]] if isinstance(value, tuple) else [value, 0]
    return theme_id, name, text, styles


def argb(color):
    """A "#rrggbb" color as the opaque 0xAARRGGBB literal CodeStyle holds.

    Args:
        color: "#rrggbb".

    Returns:
        "0xFFRRGGBB".
    """
    return "0xFF" + color[1:].upper()


def wide(text):
    """A C++ wide string literal of plain ASCII text (theme ids and names).

    Args:
        text: the text.

    Returns:
        'L"text"'.

    Raises:
        SystemExit: the text needs escaping (a quote, a backslash, non-ASCII) - the theme names never should.
    """
    if any(ord(c) > 0x7E or c in '"\\' for c in text):
        die(f"not plain ASCII: {text!r}")
    return f'L"{text}"'


def themes_header(files):
    """Write CodeHighlightThemes.h's text: every theme, the default first, as CodeTheme rows in the scopes' order.

    Args:
        files: the release's files (release_files), for the CSS themes.

    Returns:
        The header's text.

    Raises:
        SystemExit: a theme fails to parse or names an unknown scope.
        KeyError: a CSS_THEMES file is missing from the release (a different pin).
    """
    themes = [hand_theme(RIDER_DARK)]
    for theme_id, name, path in CSS_THEMES:
        text, styles = parse_css_theme(files[path].decode("utf-8"))
        themes.append((theme_id, name, text, styles))
    # Keep GitHub Dark and VS Code Dark+ right after the default, in the order the user saw them.
    hand_vscode = hand_theme(VSCODE_DARK_PLUS)
    themes.insert(2, hand_vscode)
    out = io.StringIO()
    out.write("// GENERATED by tools/code-highlight/code_highlight.py gen. Do not edit: change the script (the hand-made themes, the\n")
    out.write("// selector table) or its pinned highlight.js release and run `gen` again. doc/agentmaster/TRANSCRIPT_OVERLAY.md §3o.\n")
    out.write("//\n")
    out.write("// The color themes of the transcript overlay's code highlighting, in CodeHighlight.h's scope order (kCodeScopeNames):\n")
    out.write(f"// JetBrains Rider Dark (the default, made by hand) and VS Code Dark+ (by hand), and from highlight.js {VERSION}'s own CSS\n")
    out.write("// GitHub Dark, One Dark, Monokai, Dracula, Nord and Tokyo Night (only colors, weights, slants and underlines are taken:\n")
    out.write("// the overlay keeps its own backgrounds). A style that sets only a weight or a slant gets the theme's text color, so it\n")
    out.write("// still shows. 0 = the theme leaves the scope to ResolveCodeStyle's fallbacks.\n\n")
    out.write("#pragma once\n\n#include \"CodeHighlight.h\"\n\nnamespace Agentmaster\n{\n")
    out.write(f"    static_assert(kCodeScopeCount == {len(SCOPES)}, \"CodeHighlightThemes.h was generated for {len(SCOPES)} scopes: regenerate it\");\n\n")
    out.write("    // Every theme the picker offers, the default (kDefaultCodeThemeId) first.\n")
    out.write("    inline constexpr CodeTheme kCodeThemes[] = {\n")
    for theme_id, name, text, styles in themes:
        out.write(f"        CodeTheme{{ {wide(theme_id)}, {wide(name)}, {argb(text)}, {{ {{\n")
        for index, scope in enumerate(SCOPES):
            color, flags = styles.get(scope, [None, 0]) if scope else (None, 0)
            if color is None and flags:
                color = text
            value = argb(color) if color else "0"
            out.write(f"            CodeStyle{{ {value}, {flags} }}, // {scope or '(plain)'}\n")
        out.write("        } } },\n")
    out.write("    };\n\n")
    out.write(f"    // The default theme's id (the user's pick: JetBrains Rider Dark).\n")
    out.write(f"    inline constexpr std::wstring_view kDefaultCodeThemeId = {wide(themes[0][0])};\n\n")
    out.write("    // The theme with id `id`, or the default for an unknown or empty one (a hand edit, a theme a later build dropped).\n")
    out.write("    // Parameters: id - the theme's settings id (AppSettings::transcriptOverlayCodeTheme).\n")
    out.write("    // Returns the theme. Never throws.\n")
    out.write("    inline const CodeTheme& FindCodeTheme(std::wstring_view id) noexcept\n    {\n")
    out.write("        for (const auto& theme : kCodeThemes)\n        {\n            if (theme.id == id)\n            {\n                return theme;\n            }\n        }\n")
    out.write("        return kCodeThemes[0];\n    }\n}\n")
    return out.getvalue()


def escape_piece(data):
    """One C++ narrow string literal's body for bytes of the script.

    Printable ASCII stays as it is (a backslash and a quote escaped), newline and tab as \\n and \\t, every other byte as a
    THREE-digit octal escape - never a hex escape, which would swallow a following hex-digit character.

    Args:
        data: the bytes.

    Returns:
        The literal's body (without its quotes).
    """
    out = []
    for byte in data:
        ch = chr(byte)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif 0x20 <= byte <= 0x7E:
            out.append(ch)
        else:
            out.append("\\%03o" % byte)
    return "".join(out)


def bundle_bytes(files):
    """The whole script the highlighter evaluates, in order: the console stub, the core, every language (sorted by file
    name, so a regeneration is byte-identical), the glue.

    Args:
        files: the release's files (release_files).

    Returns:
        (the script's bytes, how many languages it registers).

    Raises:
        SystemExit: the release has no language files.
        KeyError: the release has no highlight.min.js.
    """
    languages = sorted(name for name in files if name.startswith("languages/") and name.endswith(".min.js"))
    if not languages:
        die("no languages in the release")
    parts = [CONSOLE_STUB.encode("utf-8"), files["highlight.min.js"], b"\n"]
    for name in languages:
        parts.append(files[name])
        parts.append(b"\n")
    parts.append(GLUE.replace("%SUBSET%", "[" + ",".join(f"'{lang}'" for lang in GUESS_SUBSET) + "]").encode("utf-8"))
    return b"".join(parts), len(languages)


def bundle_header(files):
    """Write CodeHighlightBundle.h's text: the script as string_view pieces with its size, hash, version and language count.

    Args:
        files: the release's files (release_files).

    Returns:
        The header's text.

    Raises:
        SystemExit / KeyError: as bundle_bytes.
    """
    data, language_count = bundle_bytes(files)
    digest = hashlib.sha256(data).hexdigest()
    # Pieces of at most PIECE bytes: an escaped piece stays well under MSVC's 16,380-character literal limit (octal escapes
    # cost 4 characters a byte, and minified JavaScript is almost all printable ASCII).
    piece = 3000
    pieces = [data[i:i + piece] for i in range(0, len(data), piece)]
    out = io.StringIO()
    out.write("// GENERATED by tools/code-highlight/code_highlight.py gen. Do not edit: change the script or its pinned highlight.js\n")
    out.write("// release and run `gen` again. doc/agentmaster/TRANSCRIPT_OVERLAY.md §3o.\n")
    out.write("//\n")
    out.write(f"// The JavaScript the code highlighter's thread runs in QuickJS-ng (CodeHighlighter.cpp - the app's only includer, so\n")
    out.write(f"// these {len(data):,} bytes live in one of its translation units): a console stub, highlight.js {VERSION}'s core and\n")
    out.write(f"// all of its {language_count} languages (BSD-3-Clause, Copyright (c) 2006-2019, Ivan Sagalaev; NOTICE.md), then Agentmaster's\n")
    out.write("// glue __amHighlight(code, language, guess) -> \"<language>\\n<highlight.js HTML>\" or null. The m5 harness includes it\n")
    out.write("// too (TestCodeHighlight: the pieces add up to kSize and hash to kSha256, so a damaged or hand-edited copy fails).\n\n")
    out.write("#pragma once\n\n#include <cstddef>\n#include <string_view>\n\nnamespace Agentmaster::CodeHighlightBundle\n{\n")
    out.write(f"    inline constexpr std::string_view kHighlightJsVersion = \"{VERSION}\";\n")
    out.write(f"    inline constexpr int kLanguageCount = {language_count};\n")
    out.write(f"    inline constexpr std::size_t kSize = {len(data)};\n")
    out.write(f"    inline constexpr std::string_view kSha256 = \"{digest}\";\n\n")
    out.write("    // The script in order: join the pieces (their sizes add up to kSize).\n")
    out.write("    inline constexpr std::string_view kPieces[] = {\n")
    for chunk in pieces:
        out.write(f"        std::string_view{{ \"{escape_piece(chunk)}\", {len(chunk)} }},\n")
    out.write("    };\n}\n")
    return out.getvalue()


def outputs():
    """Both generated headers, made from one read of the release.

    Returns:
        {header path: its text}.

    Raises:
        SystemExit / KeyError / OSError: as release_files, bundle_header and themes_header.
    """
    files = release_files()
    return {BUNDLE_H: bundle_header(files), THEMES_H: themes_header(files)}


def main():
    """Run the command named on the command line (fetch | gen | check; check by default).

    Raises:
        SystemExit: an unknown command, a stale header (check), or any failure of the steps above.
    """
    command = sys.argv[1] if len(sys.argv) > 1 else "check"
    if command == "fetch":
        print(fetch())
        return
    generated = outputs()
    if command == "gen":
        for path, text in generated.items():
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
            print(f"wrote {os.path.relpath(path, ROOT)} ({len(text):,} characters)")
        return
    if command == "check":
        stale = []
        for path, text in generated.items():
            try:
                with open(path, encoding="utf-8", newline="") as f:
                    current = f.read()
            except FileNotFoundError:
                current = None
            if current != text:
                stale.append(os.path.relpath(path, ROOT))
        if stale:
            die("stale (run gen): " + ", ".join(stale))
        print("code highlight headers up to date")
        return
    die(f"unknown command {command!r} (fetch | gen | check)")


if __name__ == "__main__":
    main()
