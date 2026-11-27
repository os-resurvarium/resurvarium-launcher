// The page's texts in the player's language: a lookup with {name} placeholders, English when a text is missing.
import {EN} from '../texts/en.js';
import {RU} from '../texts/ru.js';
import {UK} from '../texts/uk.js';
import {page} from './store.js';

export const TEXTS = {en: EN, ru: RU, uk: UK};

export function translate(language, key, values = {}) {
  const text = (TEXTS[language] && TEXTS[language][key]) || TEXTS.en[key] || key;
  return text.replace(/\{(\w+)\}/g, (placeholder, name) => values[name] ?? '');
}

// The game's own names (modes, leagues) exist only for the values the English table knows.
export function hasText(key) {
  return Boolean(TEXTS.en[key]);
}

export function isLanguage(language) {
  return Boolean(TEXTS[language]);
}

export function t(key, values = {}) {
  return translate(page.lang, key, values);
}
