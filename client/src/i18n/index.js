/**
 * Minimal i18n: a locale held in localStorage, a `t(key, vars)` lookup over
 * src/i18n/messages.js, and `useT()` for components (re-renders on change).
 * English is the default and the fallback for a missing key; a key missing
 * from English renders as the key itself, visibly, rather than as blank.
 */
import { useEffect, useState, useCallback } from 'react';
import { MESSAGES } from './messages.js';

export const LOCALES = [
  { value: 'en', label: 'English' },
  { value: 'ja', label: '日本語' },
];
const KEY = 'osint:locale';
const EVENT = 'osint:locale-change';

export function getLocale() {
  try {
    const v = window.localStorage.getItem(KEY);
    if (v && MESSAGES[v]) return v;
  } catch { /* storage unavailable */ }
  return 'en';
}

export function setLocale(locale) {
  if (!MESSAGES[locale]) return;
  try { window.localStorage.setItem(KEY, locale); } catch { /* storage unavailable */ }
  try { document.documentElement.setAttribute('lang', locale); } catch { /* no document */ }
  window.dispatchEvent(new CustomEvent(EVENT, { detail: locale }));
}

export function translate(locale, key, vars) {
  const msg = MESSAGES[locale]?.[key] ?? MESSAGES.en[key] ?? key;
  if (!vars) return msg;
  return msg.replace(/\{(\w+)\}/g, (m, k) => (vars[k] === undefined || vars[k] === null ? m : String(vars[k])));
}

/** Non-React callers: the current locale's text. */
export function t(key, vars) { return translate(getLocale(), key, vars); }

/** `const { t, locale, setLocale } = useT();` */
export function useT() {
  const [locale, setL] = useState(getLocale);
  useEffect(() => {
    const on = (e) => setL(e?.detail && MESSAGES[e.detail] ? e.detail : getLocale());
    const onStorage = (e) => { if (e.key === KEY) setL(getLocale()); };
    window.addEventListener(EVENT, on);
    window.addEventListener('storage', onStorage);
    return () => { window.removeEventListener(EVENT, on); window.removeEventListener('storage', onStorage); };
  }, []);
  const tt = useCallback((key, vars) => translate(locale, key, vars), [locale]);
  return { t: tt, locale, setLocale };
}

/** Navigation rows (shell/navConfig.js) by route; the row's own English
 *  label when the catalogue has no entry for it. */
export function navText(tt, row, which = 'label') {
  const key = which === 'subtitle' ? `nav.${row.to}.sub` : `nav.${row.to}`;
  return MESSAGES.en[key] ? tt(key) : row[which];
}
export function navGroupText(tt, group) {
  const key = `nav.group.${group}`;
  return MESSAGES.en[key] ? tt(key) : group;
}
