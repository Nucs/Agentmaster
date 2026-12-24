// SPDX-FileCopyrightText: 2026 Eli Belash
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - the voice2text editor (doc/agentmaster/MESSAGING.md, section 21.66.8), a Telegram Mini App opened by the button that
// tapping the notepad under a text puts below the input box.
//
// The two texts it exchanges with the bot are written and read by MessagingVoiceText.h (VoiceTextSheetUrl, ReadVoiceTextSheetData):
//   in:   the address  #v2t1.<note>.<base>.<the words, UTF-8 in base64url without padding>
//   out:  sendData     v2t1:<note>:<base> LF <the words>
// <note> names the text and <base> the words it was opened with, so the bot can tell that the text changed meanwhile. The page gives both
// back as they came and never reads anything into them.
//
// Any installed Agentmaster, older ones too, opens the one published page: a change of either text gets a new tag beside this one, and
// "v2t1" keeps working.
'use strict';

(() => {
  /** What the address and the answer start with (MessagingVoiceText.h, kVoiceTextSheetTag). */
  const TAG = 'v2t1';

  /** The most bytes Telegram lets a page send back. Its script throws on a longer text, so Save is closed before that. */
  const MOST_BYTES = 4096;

  /** How long Telegram may take to close the page after a Save before the page says that it did not work. */
  const SAVE_PATIENCE_MS = 4000;

  /** Telegram's object, or undefined when its script did not load (no connection, telegram.org blocked). */
  const app = window.Telegram && window.Telegram.WebApp;

  /**
   * An element of index.html.
   * @param {string} id Its id.
   * @returns {HTMLElement} The element.
   */
  const el = (id) => document.getElementById(id);

  /**
   * How many bytes a text takes on its way through Telegram, which counts bytes and not letters (a Hebrew letter is two, an emoji four).
   * @param {string} text The text.
   * @returns {number} Its size in UTF-8.
   */
  const bytesOf = (text) => new TextEncoder().encode(text).length;

  /**
   * Runs one call that an older Telegram does not know and answers with an exception. None of these calls is needed for the editor to
   * work, so nothing is said about it.
   * @param {() => void} call The call.
   */
  const ifItCan = (call) => {
    try {
      call();
    } catch (e) {
      console.info('voice2text: this Telegram cannot do that:', e.message);
    }
  };

  /**
   * Reads the text out of the address.
   * @param {string} hash location.hash. Telegram puts its own parameters behind ours ('?tgWebApp...' or '&tgWebApp...'), so the reading
   *   ends at the first character that is none of ours.
   * @returns {{note: string, base: string, words: string} | null} The text and the two numbers to give back; null when it is not there or
   *   is damaged.
   */
  function readAddress(hash) {
    const m = new RegExp(`^#${TAG}\\.(\\d{1,15})\\.(\\d{1,8})\\.([A-Za-z0-9_-]+)`).exec(hash);
    if (!m) {
      return null;
    }
    try {
      const raw = atob(m[3].replace(/-/g, '+').replace(/_/g, '/'));
      // fatal: words with a hole in them must never be shown as the text, since Save would put the hole into the chat.
      const words = new TextDecoder('utf-8', { fatal: true }).decode(Uint8Array.from(raw, (c) => c.charCodeAt(0)));
      return { note: m[1], base: m[2], words };
    } catch (e) {
      console.warn('voice2text: the words in the address are damaged:', e.message);
      return null;
    }
  }

  /**
   * Shows the page's other face: why there is nothing to edit.
   * @param {string} why One or two sentences.
   */
  function explain(why) {
    el('why').textContent = why;
    el('about').hidden = false;
  }

  /**
   * Copies a text without the clipboard permission, which some of Telegram's web views never give: the old way, from a selected field.
   * @param {string} text The text.
   * @returns {boolean} Whether the browser says it copied.
   */
  function copyByHand(text) {
    const field = document.createElement('textarea');
    field.value = text;
    field.readOnly = true; // a field that can be typed into would open the phone's keyboard
    field.className = 'offstage';
    document.body.append(field);
    field.select();
    field.setSelectionRange(0, text.length); // select() alone selects nothing on an iPhone
    let copied = false;
    try {
      copied = document.execCommand('copy');
    } catch (e) {
      console.warn('voice2text: the browser refused to copy:', e.message);
    }
    field.remove();
    return copied;
  }

  /**
   * Opens the editor on one text.
   * @param {{note: string, base: string, words: string}} text What readAddress read.
   */
  function edit(text) {
    const box = el('words');
    const note = el('note');
    const save = el('save');
    const head = `${TAG}:${text.note}:${text.base}\n`;
    box.value = text.words;
    const opened = box.value; // as the field keeps it (its line breaks are its own), so an untouched text compares equal
    let asks = false; // whether Telegram asks before it closes the page

    /**
     * Writes the line above the buttons (a screen reader reads it out).
     * @param {string} words The line; '' empties it.
     * @param {boolean} [wrong] In the warning color.
     */
    const say = (words, wrong = false) => {
      note.textContent = words;
      note.classList.toggle('wrong', wrong);
    };

    /**
     * How many characters must go, counted from the text's end, before Telegram takes it back.
     * @param {string} words The text.
     * @returns {number} 0 when it fits.
     */
    const tooMany = (words) => {
      let over = bytesOf(head + words) - MOST_BYTES;
      const all = over > 0 ? Array.from(words) : []; // by whole characters: half an emoji cannot be taken out
      let n = 0;
      while (over > 0 && n < all.length) {
        n += 1;
        over -= bytesOf(all[all.length - n]);
      }
      return n;
    };

    /** Brings Save, the line and Telegram's "changes may not be saved" question in step with the text. After every change of it. */
    const refresh = () => {
      const words = box.value;
      const empty = !words.trim();
      const extra = empty ? 0 : tooMany(words);
      save.disabled = empty || extra > 0;
      if (extra > 0) {
        say(`${extra.toLocaleString('en-US')} ${extra === 1 ? 'character' : 'characters'} too many to save. Shorten the text, or copy it.`, true);
      } else {
        say(empty ? 'An empty text cannot be saved. The ❌ in the chat deletes a text.' : '', empty);
      }
      // Asked only when there is something to lose: a question at every close would soon be answered without reading it. And told only
      // when it changes, since every call goes through the app.
      if (asks !== (words !== opened)) {
        asks = !asks;
        ifItCan(() => (asks ? app.enableClosingConfirmation() : app.disableClosingConfirmation()));
      }
    };

    /** Copy all: every word as it stands in the field, saved or not. */
    const copyAll = async () => {
      const words = box.value;
      let copied = false;
      try {
        await navigator.clipboard.writeText(words);
        copied = true;
      } catch (e) {
        console.info('voice2text: no clipboard permission, copying from a field:', e.message);
        copied = copyByHand(words);
      }
      say(copied ? `Copied: all ${Array.from(words).length.toLocaleString('en-US')} characters` :
                   'Copying did not work here. Press and hold the text, then Select all and Copy.', !copied);
      ifItCan(() => app.HapticFeedback.notificationOccurred(copied ? 'success' : 'error'));
    };

    /**
     * Save: gives the text back and Telegram closes the page. Words that did not change are sent too: the bot then takes its button away
     * at once instead of after its fifteen minutes.
     */
    const saveIt = () => {
      if (save.disabled) {
        return;
      }
      save.disabled = true; // a second tap must not send twice
      asks = false; // the page is about to close with the text safe: no question then
      ifItCan(() => app.disableClosingConfirmation());
      try {
        app.sendData(head + box.value);
      } catch (e) {
        refresh();
        say(`Telegram did not take the text (${e.message}). Copy it instead.`, true);
        return;
      }
      // Telegram answers nothing; the page simply ends. Still here means it did not take the text (a page opened in some other way than
      // by the button may not send), and then the words must not be lost.
      setTimeout(() => {
        refresh();
        say('Telegram did not take the text. Copy it instead.', true);
      }, SAVE_PATIENCE_MS);
    };

    el('editor').hidden = false;
    refresh();
    box.addEventListener('input', refresh);
    box.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) { // Ctrl+Enter saves, as in Agentmaster's own note editor
        e.preventDefault();
        saveIt();
      }
    });
    el('copy').addEventListener('click', copyAll);
    save.addEventListener('click', saveIt);
    box.setSelectionRange(0, 0); // a filled field has its cursor at the end, and taking the keyboard would scroll there
    // On a phone the keyboard would cover half of a text nobody has read yet, so there the field waits for a tap.
    if (window.matchMedia('(hover: hover) and (pointer: fine)').matches) {
      box.focus();
    }
    box.scrollTop = 0;
  }

  /** Keeps the page as tall as the part of the screen the keyboard leaves free (an iPhone does not make the page itself shorter). */
  function fit() {
    const seen = window.visualViewport;
    if (seen.scale === 1) { // while the page is pinched bigger its visible part says nothing about the keyboard
      document.documentElement.style.setProperty('--height', `${seen.height}px`);
      document.documentElement.style.setProperty('--shift', `${seen.offsetTop}px`);
    }
  }

  if (window.visualViewport) {
    window.visualViewport.addEventListener('resize', fit);
    window.visualViewport.addEventListener('scroll', fit);
    fit();
  }

  if (!app) {
    explain('Telegram’s own part of this page did not load. Check the connection, close this page and open it again.');
    return;
  }
  if (app.platform === 'unknown') {
    explain('This is the editor behind the 📝 button in Agentmaster’s voice2text topic. It opens from Telegram: tap 📝 under a text, then the button below your input box.');
    return;
  }
  app.ready();
  app.expand();
  ifItCan(() => app.requestFullscreen());
  ifItCan(() => app.disableVerticalSwipes()); // scrolling the text back to its start must not pull the whole page down
  ifItCan(() => app.setHeaderColor('secondary_bg_color'));
  ifItCan(() => app.setBackgroundColor('secondary_bg_color'));
  ifItCan(() => app.setBottomBarColor('secondary_bg_color'));
  const text = readAddress(window.location.hash);
  if (text) {
    edit(text);
  } else {
    explain('The text did not come along. Close this page and tap 📝 under the text again.');
  }
})();
