// The page's texts and number formats (ui/app/page/i18n.js, format.js), without a page.
//     node --test tests/ui/        (tests/test_ui.py runs it when Node.js is installed)
import assert from 'node:assert/strict';
import test from 'node:test';

import {formatBytes, formatNumber} from '../../ui/app/page/format.js';
import {hasText, isLanguage, translate, TEXTS} from '../../ui/app/page/i18n.js';

test('a text fills its placeholders, and an unknown value leaves its place empty', () => {
  assert.equal(translate('en', 'files_count', {done: 40, total: 120}), '40 of 120 files');
  assert.equal(translate('en', 'files_count', {done: 40}), '40 of  files');
});

test('a missing translation falls back to English, then to the key itself', () => {
  assert.equal(translate('ru', 'mode_1'), TEXTS.en.mode_1);  // the game's own English mode names
  assert.equal(translate('xx', 'play'), 'Play');
  assert.equal(translate('en', 'no_such_text'), 'no_such_text');
});

test('every language says the same failure in its own words', () => {
  const texts = ['en', 'ru', 'uk'].map(language => translate(language, 'problem_download'));
  assert.equal(new Set(texts).size, 3);
});

test('only the game names the English table knows count as names', () => {
  assert.ok(hasText('mode_9'));
  assert.ok(!hasText('mode_8'));
  assert.ok(isLanguage('uk'));
  assert.ok(!isLanguage('de'));
});

test('sizes: one decimal from 1 GB, whole megabytes below, never 0 MB for something', () => {
  assert.equal(formatBytes(23 * 2 ** 30, 'en'), '23 GB');
  assert.equal(formatBytes(1.25 * 2 ** 30, 'en'), '1.3 GB');
  assert.equal(formatBytes(1.25 * 2 ** 30, 'ru'), '1,3 GB');
  assert.equal(formatBytes(300 * 2 ** 20, 'en'), '300 MB');
  assert.equal(formatBytes(10, 'en'), '1 MB');
  assert.equal(formatBytes(0, 'en'), '0 MB');
});

test('counts group their digits in the language; a missing count is 0', () => {
  assert.equal(formatNumber(123456, 'en'), '123,456');
  assert.equal(formatNumber(undefined, 'en'), '0');
});
