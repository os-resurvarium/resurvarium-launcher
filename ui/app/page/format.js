// Numbers as the player reads them, in the page's language.

const GIGABYTE = 2 ** 30;
const MEGABYTE = 2 ** 20;

export function formatBytes(value, language) {
  const gigabytes = value / GIGABYTE;
  if (gigabytes >= 1) {
    return gigabytes.toLocaleString(language, {maximumFractionDigits: 1}) + ' GB';
  }
  return Math.max(value ? 1 : 0, Math.round(value / MEGABYTE)).toLocaleString(language) + ' MB';
}

export function formatNumber(value, language) {
  return Number(value || 0).toLocaleString(language);
}
