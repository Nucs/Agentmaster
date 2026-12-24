// SPDX-FileCopyrightText: 2026 Eli Belash
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - the voice2text editor page (pages/voice2text), checked in a real Chrome with Telegram's real script and a stand-in for the
// app around it. It matters more than a page's test usually does: the one published page serves every installed Agentmaster at once, so a
// mistake here breaks the editor for all of them, without any build.
//
//   PLAYWRIGHT_CORE=<a folder>/node_modules/playwright-core node pages/tests/voice2text.test.mjs [--shots <folder>] [--at <address>]
//
//   --shots   also writes a picture of each layout into the folder
//   --at      checks a page that is already served there (the published one) instead of this checkout's
//
// Chrome runs headless with a throw-away profile, and nothing here reaches the PC's clipboard (the copy calls are stood in for) or
// Telegram. The address and the answer are the very strings the C++ suite pins (tests_voice_text.cpp, "the editor page's address and
// answer"): the two sides meet in them.
import { createServer } from 'node:http';
import { readFile, mkdir } from 'node:fs/promises';
import { createRequire } from 'node:module';
import { dirname, extname, join, normalize, sep } from 'node:path';
import { fileURLToPath } from 'node:url';

const PAGES = dirname(dirname(fileURLToPath(import.meta.url)));
const CHROME = process.env.CHROME ?? 'C:/Program Files/Google/Chrome/Application/chrome.exe';
const { chromium } = createRequire(import.meta.url)(process.env.PLAYWRIGHT_CORE ?? 'playwright-core');

/** The C++ suite's own example: Hebrew, a dash, an accent, an emoji, a question mark. */
const WORDS = 'שלום — café 😀?';
const ADDRESS = '#v2t1.100.12155606.16nXnNeV150g4oCUIGNhZsOpIPCfmIA_';
/** What Telegram puts behind an address that has a '#' already: '?' by its own script's rule, '&' in some apps. */
const FROM_TELEGRAM = 'tgWebAppVersion=9.1&tgWebAppPlatform=android&tgWebAppThemeParams=';
const DARK = { bg_color: '#17212b', secondary_bg_color: '#232e3c', text_color: '#f5f5f5', hint_color: '#708499', link_color: '#6ab3f3', button_color: '#5288c1', button_text_color: '#ffffff', destructive_text_color: '#ec3942' };
const LIGHT = { bg_color: '#ffffff', secondary_bg_color: '#f1f1f1', text_color: '#000000', hint_color: '#707579', link_color: '#3390ec', button_color: '#3390ec', button_text_color: '#ffffff', destructive_text_color: '#df3f40' };

/**
 * The value behind an option of the command line.
 * @param {string} name The option ("--shots").
 * @returns {string | undefined} What follows it; undefined when it was not given.
 */
const argOf = (name) => (process.argv.includes(name) ? process.argv[process.argv.indexOf(name) + 1] : undefined);
const shots = argOf('--shots');
let checks = 0;
const failed = [];

/**
 * One named check.
 * @param {unknown} ok Truthy when it holds.
 * @param {string} what What holds, in words.
 * @param {unknown} [seen] What was seen instead.
 */
function check(ok, what, seen) {
  checks += 1;
  if (!ok) {
    failed.push(what);
    console.log(`  FAIL ${what}${seen === undefined ? '' : `\n       saw: ${JSON.stringify(seen)?.slice(0, 400)}`}`);
  }
}

/**
 * The editor's address for a text, as the bot writes it.
 * @param {string} words The text.
 * @param {string} [note] The note's number.
 * @param {string} [base] The words' fingerprint.
 * @returns {string} The part from '#'.
 */
const addressOf = (words, note = '100', base = '5') => `#v2t1.${note}.${base}.${Buffer.from(words, 'utf8').toString('base64url')}`;

/**
 * Serves the pages folder on this PC, the way GitHub Pages does.
 * @returns {Promise<{url: string, close: () => void}>} The site's address, with its trailing slash.
 */
async function serve() {
  const types = { '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8', '.js': 'application/javascript; charset=utf-8' };
  const server = createServer(async (request, answer) => {
    const path = normalize(join(PAGES, decodeURIComponent(new URL(request.url, 'http://x').pathname)));
    const file = path.endsWith(sep) ? join(path, 'index.html') : path;
    try {
      if (!file.startsWith(PAGES + sep)) {
        throw new Error('outside the folder');
      }
      const body = await readFile(file);
      answer.writeHead(200, { 'content-type': types[extname(file)] ?? 'application/octet-stream' });
      answer.end(body);
    } catch {
      answer.writeHead(404);
      answer.end();
    }
  });
  await new Promise((done) => server.listen(0, '127.0.0.1', done));
  return { url: `http://127.0.0.1:${server.address().port}/voice2text/`, close: () => server.close() };
}

/**
 * Opens the page the way Telegram does and answers with what the tests need of it.
 * @param {import('playwright-core').Browser} browser The browser.
 * @param {string} site The page's address.
 * @param {object} o What differs from the usual opening.
 * @param {string} [o.hash] The address from '#'.
 * @param {string} [o.telegram] What Telegram adds behind it, its separator included; '' = opened from a browser.
 * @param {object} [o.theme] The Telegram theme.
 * @param {[number, number]} [o.size] The window's width and height.
 * @param {boolean} [o.phone] A phone (touch, no mouse); true unless said otherwise.
 * @param {boolean} [o.noClipboard] The clipboard permission is refused, as in some of Telegram's web views.
 * @param {boolean} [o.noTelegramScript] telegram.org cannot be reached.
 * @returns {Promise<object>} The page, what it told the app (`told`, by event name), what it copied, the addresses it asked for, and what
 *   its policy refused.
 */
async function open(browser, site, o = {}) {
  const { hash = ADDRESS, telegram = `?${FROM_TELEGRAM}${encodeURIComponent(JSON.stringify(o.theme ?? DARK))}`, size = [412, 915], phone = true } = o;
  const context = await browser.newContext({ viewport: { width: size[0], height: size[1] }, hasTouch: phone, isMobile: phone, deviceScaleFactor: phone ? 2 : 1 });
  const page = await context.newPage();
  const asked = [];
  page.on('request', (r) => asked.push(r.url()));
  const errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  if (o.noTelegramScript) {
    await page.route('https://telegram.org/**', (route) => route.abort());
  }
  await page.addInitScript(({ inTelegram, refuse }) => {
    window.testTold = [];
    window.testCopied = [];
    window.testRefused = [];
    document.addEventListener('securitypolicyviolation', (e) => window.testRefused.push(`${e.effectiveDirective} ${e.blockedURI}`));
    if (inTelegram) {
      window.TelegramWebviewProxy = { postEvent: (name, data) => window.testTold.push([name, JSON.parse(data)]) };
    }
    // The PC's own clipboard must stay as it is: both ways to copy only write down what they were given.
    Object.defineProperty(navigator, 'clipboard', {
      value: { writeText: async (words) => {
        if (refuse) {
          throw new DOMException('Write permission denied.', 'NotAllowedError');
        }
        window.testCopied.push(['clipboard', words]);
      } },
    });
    document.execCommand = (name) => {
      const f = document.activeElement;
      window.testCopied.push([name, f.value.slice(f.selectionStart, f.selectionEnd)]);
      return true;
    };
  }, { inTelegram: telegram !== '', refuse: !!o.noClipboard });
  await page.goto(site + hash + telegram, { waitUntil: 'load' });
  return {
    page,
    asked,
    errors,
    told: async (name) => (await page.evaluate(() => window.testTold)).filter((t) => t[0] === name).map((t) => t[1]),
    copied: () => page.evaluate(() => window.testCopied),
    refused: () => page.evaluate(() => window.testRefused),
    fromApp: (name, data) => page.evaluate(([n, d]) => window.Telegram.WebView.receiveEvent(n, d), [name, data]),
    note: () => page.textContent('#note'),
    close: () => context.close(),
  };
}

/**
 * The contrast of the letters by WCAG 2.1, on the colors the browser really drew. Runs in the page, so it brings its own helpers.
 * @returns {Record<string, number>} The ratio (1 to 21) of the text field and of each button, by element id.
 */
const CONTRAST = () => {
  /**
   * A computed color as numbers.
   * @param {string} c "rgb(…)" or "rgba(…)".
   * @returns {number[]} Red, green, blue and, when it has one, its opacity.
   */
  const rgb = (c) => c.match(/[\d.]+/g).map(Number);
  /**
   * What is seen when a color lies over another: the gray button is see-through, so its own numbers say nothing.
   * @param {number[]} top The upper color, with its opacity.
   * @param {number[]} under The solid one below.
   * @returns {number[]} Red, green, blue.
   */
  const over = (top, under) => { const a = top[3] ?? 1; return top.slice(0, 3).map((v, i) => v * a + under[i] * (1 - a)); };
  /**
   * A color's relative luminance.
   * @param {number[]} c Red, green, blue.
   * @returns {number} 0 (black) to 1 (white).
   */
  const light = (c) => { const [r, g, b] = c.map((v) => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; }); return 0.2126 * r + 0.7152 * g + 0.0722 * b; };
  /**
   * Two colors' contrast.
   * @param {number[]} a One.
   * @param {number[]} b The other.
   * @returns {number} 1 (the same) to 21.
   */
  const ratio = (a, b) => { const [x, y] = [light(a), light(b)].sort((m, n) => n - m); return (x + 0.05) / (y + 0.05); };
  const back = rgb(getComputedStyle(document.body).backgroundColor).slice(0, 3);
  return Object.fromEntries(['words', 'copy', 'save'].map((id) => {
    const s = getComputedStyle(document.getElementById(id));
    return [id, ratio(rgb(s.color).slice(0, 3), over(rgb(s.backgroundColor), back))];
  }));
};

const TESTS = {
  async 'the text and its way back'(b, site) {
    for (const [how, telegram] of [['?', undefined], ['&', `&${FROM_TELEGRAM}%7B%7D`]]) {
      const t = await open(b, site, { telegram });
      check(await t.page.inputValue('#words') === WORDS, `the text is shown, whole (Telegram's parameters behind '${how}')`, await t.page.inputValue('#words'));
      check(await t.page.isVisible('#editor') && !(await t.page.isVisible('#about')), 'and nothing else is');
      await t.page.tap('#save');
      const sent = await t.told('web_app_data_send');
      check(sent.length === 1 && sent[0].data === `v2t1:100:12155606\n${WORDS}`, 'Save gives it back under the numbers it came with, once', sent);
      await t.page.tap('#save', { force: true });
      check((await t.told('web_app_data_send')).length === 1, 'a second tap sends nothing twice');
      check(t.errors.length === 0, 'without an error in the page', t.errors);
      await t.close();
    }
  },

  async 'an edit'(b, site) {
    const text = 'First line.\nSecond line with "quotes" & <b>tags</b>.\n\nשורה בעברית.';
    const t = await open(b, site, { hash: addressOf(text, '987654321', '16777215') });
    check(await t.page.inputValue('#words') === text, 'line breaks, quotes and tags come as they are', await t.page.inputValue('#words'));
    check((await t.told('web_app_setup_closing_behavior')).length === 0, 'an untouched text closes without a question');
    await t.page.fill('#words', `${text}\nAnd more.`);
    check((await t.told('web_app_setup_closing_behavior')).at(-1)?.need_confirmation === true, 'a changed one makes Telegram ask before it closes');
    await t.page.fill('#words', text);
    check((await t.told('web_app_setup_closing_behavior')).at(-1)?.need_confirmation === false, 'and the words of before end the question');
    await t.page.fill('#words', `${text}\nAnd more.`);
    await t.page.press('#words', 'Control+Enter');
    const sent = await t.told('web_app_data_send');
    check(sent.length === 1 && sent[0].data === `v2t1:987654321:16777215\n${text}\nAnd more.`, 'Ctrl+Enter saves too', sent);
    check((await t.told('web_app_setup_closing_behavior')).at(-1)?.need_confirmation === false, 'the saved page closes without a question');
    await t.close();
  },

  async 'too long, and empty'(b, site) {
    const t = await open(b, site, { hash: addressOf('x') });
    const room = 4096 - 'v2t1:100:5\n'.length;
    for (const [one, bytes] of [['a', 1], ['א', 2], ['😀', 4]]) {
      const most = Math.floor(room / bytes);
      await t.page.fill('#words', one.repeat(most));
      check(await t.page.isEnabled('#save') && (await t.note()) === '', `${most} × ${one} fits`, await t.note());
      await t.page.fill('#words', one.repeat(most + 1234));
      check(await t.page.isDisabled('#save') && (await t.note()).startsWith('1,234 characters too many to save.'), `1,234 more are counted as 1,234`, await t.note());
      await t.page.fill('#words', one.repeat(most + 1));
      check(await t.page.isDisabled('#save') && (await t.note()).startsWith('1 character too many'), 'one more is one', await t.note());
    }
    check(await t.page.isEnabled('#copy'), 'a text that is too long can still be copied');
    for (const nothing of ['', ' \n ']) {
      await t.page.fill('#words', nothing);
      check(await t.page.isDisabled('#save') && (await t.note()).startsWith('An empty text cannot be saved.'), 'an empty text is not saved', await t.note());
    }
    await t.page.press('#words', 'Control+Enter');
    check((await t.told('web_app_data_send')).length === 0, 'not by the keyboard either');
    await t.close();
  },

  async 'copying'(b, site) {
    for (const noClipboard of [false, true]) {
      const t = await open(b, site, { noClipboard });
      await t.page.fill('#words', `${WORDS}\nmore`);
      await t.page.tap('#copy');
      await t.page.waitForFunction(() => document.getElementById('note').textContent !== '');
      const got = await t.copied();
      check(got.length === 1 && got[0][0] === (noClipboard ? 'copy' : 'clipboard') && got[0][1] === `${WORDS}\nmore`, noClipboard ? 'without the permission it copies the old way, all of it' : 'every word is copied, unsaved ones too', got);
      check((await t.note()) === 'Copied: all 19 characters', 'and says how much', await t.note());
      check(await t.page.locator('.offstage').count() === 0, 'nothing of it stays on the page');
      await t.close();
    }
  },

  async 'when Telegram does not take the text'(b, site) {
    const t = await open(b, site);
    await t.page.tap('#save');
    check(await t.page.isDisabled('#save'), 'the button waits');
    await t.page.waitForFunction(() => document.getElementById('note').textContent !== '', null, { timeout: 8000 });
    check((await t.note()).startsWith('Telegram did not take the text.') && await t.page.isEnabled('#save') && await t.page.inputValue('#words') === WORDS, 'then the page says so, with the words still there', await t.note());
    await t.close();
  },

  async 'full screen'(b, site) {
    const t = await open(b, site);
    check((await t.told('web_app_expand')).length === 1 && (await t.told('web_app_request_fullscreen')).length === 1, 'it asks for the whole screen');
    check((await t.told('web_app_setup_swipe_behavior')).at(-1)?.allow_vertical_swipe === false, 'and scrolling the text does not pull the page down');
    await t.fromApp('fullscreen_changed', { is_fullscreen: true });
    await t.fromApp('safe_area_changed', { top: 40, bottom: 24, left: 0, right: 0 });
    await t.fromApp('content_safe_area_changed', { top: 46, bottom: 0, left: 0, right: 0 });
    const text = await t.page.locator('#words').boundingBox();
    const save = await t.page.locator('#save').boundingBox();
    check(text.y >= 86 && save.y + save.height <= 915 - 24, "Telegram's buttons, the status bar and the phone's own bar cover nothing", { text, save });
    if (shots) {
      await t.page.screenshot({ path: join(shots, 'full-screen.png') });
    }
    await t.close();
    const old = await open(b, site, { telegram: `?tgWebAppVersion=6.0&tgWebAppPlatform=android` });
    await old.page.tap('#save');
    check((await old.told('web_app_request_fullscreen')).length === 0 && (await old.told('web_app_data_send')).length === 1 && old.errors.length === 0, 'an old Telegram without any of this still edits and saves', old.errors);
    await old.close();
  },

  async 'every size'(b, site) {
    const long = Array.from({ length: 40 }, (_, i) => `Line ${i + 1} of a text that is longer than the screen.\nשורה ${i + 1} של טקסט ארוך מהמסך.`).join('\n');
    const sizes = { phone: [412, 915], 'small-phone': [320, 568], 'with-keyboard': [412, 420], sideways: [915, 412], 'sideways-with-keyboard': [915, 240], desktop: [1920, 1080] };
    await Promise.all(Object.entries(sizes).map(async ([name, size]) => {
      const t = await open(b, site, { hash: addressOf(long), size, phone: name !== 'desktop', theme: name === 'small-phone' || name === 'desktop' ? LIGHT : DARK });
      /**
       * Where an element stands on the screen.
       * @param {string} id Its selector.
       * @returns {Promise<{x: number, y: number, width: number, height: number}>} Its box, in the page's own pixels.
       */
      const box = async (id) => t.page.locator(id).boundingBox();
      const [text, copy, save] = [await box('#words'), await box('#copy'), await box('#save')];
      check(text.height >= 100 && copy.height >= 48 && save.height >= 48 && copy.width >= 120 && save.width >= 120, `${name}: room for the text, and buttons a finger hits`, { text, copy, save });
      check(save.y + save.height <= size[1] && save.x + save.width <= size[0] && text.y >= 0 && text.x >= 0, `${name}: everything is on the screen`, { text, save });
      check(await t.page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), `${name}: nothing sticks out`);
      const start = await t.page.evaluate(() => { const w = document.getElementById('words'); return [w.scrollTop, w.selectionStart, w.selectionEnd]; });
      check(start.every((n) => n === 0), `${name}: the text starts at its beginning, the cursor too`, start);
      check((await t.page.evaluate(() => document.activeElement.id)) === (name === 'desktop' ? 'words' : ''), `${name}: ${name === 'desktop' ? 'ready to type' : 'the keyboard waits for a tap'}`);
      const contrast = await t.page.evaluate(CONTRAST);
      // Telegram's own white on its own blue is 3.4 to 3.9: the user's theme, and large bold letters need 3.
      check(contrast.words >= 7 && contrast.copy >= 4.5 && contrast.save >= 3, `${name}: readable`, contrast);
      if (shots) {
        await t.page.screenshot({ path: join(shots, `${name}.png`) });
      }
      await t.close();
    }));
  },

  async 'when there is nothing to edit'(b, site) {
    const cases = [
      ['opened from a browser', { telegram: '' }, 'This is the editor behind the 📝 button'],
      ['opened without words', { hash: '#', telegram: FROM_TELEGRAM }, 'The text did not come along.'],
      ['an address of another version', { hash: '#v2t2.100.5.AAAA' }, 'The text did not come along.'],
      ['damaged words', { hash: '#v2t1.100.5.16nXnA' }, null],
      ['words cut inside a letter', { hash: '#v2t1.100.5.16nX' }, 'The text did not come along.'],
      ['telegram.org out of reach', { noTelegramScript: true }, 'Telegram’s own part of this page did not load.'],
    ];
    await Promise.all(cases.map(async ([name, how, says]) => {
      const t = await open(b, site, how);
      if (says === null) {
        // Two whole letters: cut at a letter's end nothing is damaged, and the page cannot know that more was there.
        check(await t.page.inputValue('#words') === 'של', `${name}: only whole letters are read`, await t.page.inputValue('#words'));
      } else {
        check(!(await t.page.isVisible('#editor')) && (await t.page.textContent('#why')).startsWith(says), `${name}: it says so`, await t.page.textContent('#why'));
      }
      check(t.errors.length === 0, `${name}: without an error`, t.errors);
      if (shots && name === 'opened from a browser') {
        await t.page.screenshot({ path: join(shots, 'about.png') });
      }
      await t.close();
    }));
  },

  async 'the words go nowhere else'(b, site) {
    const t = await open(b, site);
    await t.page.fill('#words', `${WORDS} and a secret`);
    await t.page.tap('#copy');
    await t.page.tap('#save');
    const own = [site, `${site}editor.css?v=`, `${site}editor.js?v=`, 'https://telegram.org/js/telegram-web-app.js'];
    const plain = t.asked.filter((u) => !u.startsWith('data:')).map((u) => u.replace(/#.*$/s, ''));
    check(plain.length === 4 && own.every((o) => plain.some((u) => u.startsWith(o))), "the page asks for its own three files and Telegram's script, and for nothing else", plain);
    check(plain.every((u) => !u.includes('16nX')), 'no address it asks for holds a word of the text');
    check((await t.refused()).length === 0, 'its policy has nothing to refuse', await t.refused());
    // And the promise does not rest on the script: the browser itself refuses every way out.
    const tried = await t.page.evaluate(async () => {
      const out = [];
      await fetch('https://example.com/?words').catch(() => out.push('fetch'));
      try { if (!navigator.sendBeacon('https://example.com/', 'words')) { out.push('beacon'); } } catch { out.push('beacon'); }
      await new Promise((done) => { const i = new Image(); i.onerror = () => { out.push('picture'); done(); }; i.onload = done; i.src = 'https://example.com/x.png?words'; });
      await new Promise((done) => { const s = document.createElement('script'); s.onerror = () => { out.push('script'); done(); }; s.onload = done; s.src = 'https://example.com/x.js?words'; document.head.append(s); });
      return out;
    });
    check(['fetch', 'picture', 'script'].every((w) => tried.includes(w)) && (await t.refused()).some((r) => r.startsWith('connect-src')), 'the browser refuses to send anything anywhere else', { tried, refused: await t.refused() });
    await t.close();
  },
};

const started = Date.now();
if (shots) {
  await mkdir(shots, { recursive: true });
}
const local = argOf('--at') ? { url: argOf('--at'), close: () => {} } : await serve();
const browser = await chromium.launch({ executablePath: CHROME, headless: true });
try {
  await Promise.all(Object.entries(TESTS).map(async ([name, run]) => {
    try {
      await run(browser, local.url);
    } catch (e) {
      check(false, `${name}: ${e.message.split('\n')[0]}`);
    }
  }));
} finally {
  await browser.close();
  local.close();
}
console.log(`${Object.keys(TESTS).length} tests, ${checks} checks, ${failed.length} failed, ${((Date.now() - started) / 1000).toFixed(1)} s (${local.url})`);
process.exitCode = failed.length ? 1 : 0;
