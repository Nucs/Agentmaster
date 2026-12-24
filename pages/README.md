# The project's web pages

Small static pages that Agentmaster opens, served by GitHub Pages at `https://nucs.github.io/Agentmaster/` from the `gh-pages` branch.

| Folder | What it is |
|---|---|
| `voice2text/` | The full-screen editor behind 📝 in the Telegram bot's voice2text topic: a Telegram Mini App (`doc/agentmaster/MESSAGING.md` §21.66.8) |
| `tests/` | The checks, never published |

## Rules

- **One published page serves every installed Agentmaster at once**, older ones too. Never change what a page reads or answers in place:
  add a new form beside the old one (`v2t1` stays `v2t1`), and keep the old one working.
- **No page may send the user's words anywhere.** They come in the address behind its `#`, which a browser never sends to the site, and go
  back through Telegram. Each page's Content-Security-Policy forbids every other way out, and its test tries them.
- After a change to a page's `.css` or `.js`, raise its `?v=` in the page's `index.html`: browsers keep a page's files for ten minutes.
- No build step and no package: what is in the folder is what is served.

## Test

In a headless Chrome with a throw-away profile, Telegram's real script and a stand-in for the app (about 6 s):

```bash
PLAYWRIGHT_CORE=<a folder>/node_modules/playwright-core node pages/tests/voice2text.test.mjs
PLAYWRIGHT_CORE=… node pages/tests/voice2text.test.mjs --shots <folder>                                        # and pictures of every size
PLAYWRIGHT_CORE=… node pages/tests/voice2text.test.mjs --at https://nucs.github.io/Agentmaster/voice2text/     # the published page
```

The address and the answer it checks are the very strings the C++ suite pins (`tests_voice_text.cpp`, *the editor page's address and answer*).

## Publish

```bash
python pages/publish.py          # what would change
python pages/publish.py --push   # publish the last commit's pages, and wait until the site shows them
```

It publishes a commit, never the working files, and touches neither the checkout nor the current branch. The site follows a push within about
half a minute. GitHub switched Pages on by itself when the `gh-pages` branch first appeared (2026-12-24); by hand it is:

```bash
gh api -X POST repos/Nucs/Agentmaster/pages -f "source[branch]=gh-pages" -f "source[path]=/"
```
