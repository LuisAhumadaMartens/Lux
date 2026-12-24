import assert from "node:assert/strict";
import test from "node:test";

import { uiLocaleDirections, uiStrings } from "./generated/ui_strings.mjs";
import { formatClock, formatMessage, resolveUiLocale, uiDirection, uiString , videoFillCss } from "./ui_format.mjs";

test("plain arguments are substituted", () => {
  assert.equal(formatMessage("Ad {index} of {count}", { index: 2, count: 3 }), "Ad 2 of 3");
});

test("plural branches follow the locale rules and substitute the number", () => {
  const pattern = "{seconds, plural, one {# second} other {# seconds}}";
  assert.equal(formatMessage(pattern, { seconds: 1 }, "en"), "1 second");
  assert.equal(formatMessage(pattern, { seconds: 5 }, "en"), "5 seconds");
  const russian = "{n, plural, one {# секунда} few {# секунды} many {# секунд} other {# секунды}}";
  assert.equal(formatMessage(russian, { n: 1 }, "ru"), "1 секунда");
  assert.equal(formatMessage(russian, { n: 3 }, "ru"), "3 секунды");
  assert.equal(formatMessage(russian, { n: 11 }, "ru"), "11 секунд");
});

test("select branches fall back to other", () => {
  const pattern = "{category, select, network {Network {code}.} other {Stopped {code}.}}";
  assert.equal(formatMessage(pattern, { category: "network", code: 7 }), "Network 7.");
  assert.equal(formatMessage(pattern, { category: "decode", code: 9 }), "Stopped 9.");
});

test("malformed patterns are rejected", () => {
  assert.throws(() => formatMessage("{unterminated"), SyntaxError);
  assert.throws(() => formatMessage("stray }"), SyntaxError);
  assert.throws(() => formatMessage("{n, plural, one {x}}", { n: 1 }), SyntaxError);
  assert.throws(() => formatMessage("{n, number}", { n: 1 }), SyntaxError);
});

test("every catalogue message renders in every locale with sample arguments", () => {
  const samples = { seconds: 2, index: 1, count: 3, code: 4, position_s: 5, category: "network", behind_s: 6, percent: 7, elapsed_s: 8, total_s: 9, text: "English" };
  for (const [key, locales] of Object.entries(uiStrings)) {
    for (const locale of Object.keys(uiLocaleDirections)) {
      const text = uiString(key, samples, locale);
      assert.ok(text.length > 0, `${key} in ${locale}`);
      assert.ok(!/[{}]/.test(text), `${key} in ${locale} left a brace in ${text}`);
    }
    assert.ok(locales.en !== undefined);
  }
});

test("locale resolution prefers exact tags, then the language", () => {
  assert.equal(resolveUiLocale("ru-RU"), "ru");
  assert.equal(resolveUiLocale("en-XA"), "en-XA");
  assert.equal(resolveUiLocale("fr"), "en");
  assert.equal(resolveUiLocale(undefined), "en");
  assert.equal(uiDirection("ar-XB"), "rtl");
  assert.equal(uiDirection("ar-EG"), "rtl");
  assert.equal(uiDirection("he-IL"), "rtl");
  assert.equal(uiDirection("ar-Latn"), "ltr");
  assert.equal(uiDirection("en-GB"), "ltr");
  assert.equal(uiDirection("malformed!"), "ltr");
  assert.equal(uiString("control.play", {}, "he-IL"), "Play");
});

test("an unknown key is an error", () => {
  assert.throws(() => uiString("control.missing"), RangeError);
});

test("clock text covers minutes, hours and invalid input", () => {
  assert.equal(formatClock(0), "0:00");
  assert.equal(formatClock(75.9), "1:15");
  assert.equal(formatClock(3725), "1:02:05");
  assert.equal(formatClock(Number.NaN), "0:00");
  assert.equal(formatClock(-4), "0:00");
});

test("a video fill maps a token reference to its CSS variable and keeps a hex colour", () => {
  assert.equal(videoFillCss("{player.video.backdrop}"), "var(--lux-player-video-backdrop)");
  assert.equal(videoFillCss("{color.surface.ad_band}"), "var(--lux-color-surface-ad_band)");
  assert.equal(videoFillCss("#102030"), "#102030");
  assert.equal(videoFillCss("#10203040"), "#10203040");
  for (const bad of ["", "red", "#123", "{player}", "{Player.video}", "url(x)", 7, undefined]) {
    assert.equal(videoFillCss(bad), null);
  }
});
