/* The one place the colour theme lives.
 *
 * It used to be two: App.jsx kept React state and Settings kept its own copy,
 * and they were kept in step by a window event. Whatever one wrote, the other
 * had to hear, and a second reader (or a reload between the two) could leave
 * the attribute, the storage and the toggle disagreeing. Now the document
 * attribute is the state: setTheme() writes it (and storage and the browser's
 * colour-scheme hint), every reader subscribes to it. */
import { useSyncExternalStore } from 'react';

export const THEME_KEY = 'osint:theme';
const listeners = new Set();

function systemTheme() {
  try {
    if (window.matchMedia?.('(prefers-color-scheme: light)').matches) return 'light';
  } catch { /* ignore */ }
  return 'dark';
}

/** The theme in force: the document attribute, else storage, else the system's. */
export function getTheme() {
  if (typeof document === 'undefined') return 'dark';
  const a = document.documentElement.getAttribute('data-theme');
  if (a === 'light' || a === 'dark') return a;
  try {
    const s = window.localStorage.getItem(THEME_KEY);
    if (s === 'light' || s === 'dark') return s;
  } catch { /* ignore */ }
  return systemTheme();
}

export function setTheme(t) {
  if (t !== 'light' && t !== 'dark') return;
  const root = document.documentElement;
  root.setAttribute('data-theme', t);
  root.style.colorScheme = t;
  try { window.localStorage.setItem(THEME_KEY, t); } catch { /* ignore */ }
  listeners.forEach((l) => l());
  // Kept for any listener written before the store existed.
  window.dispatchEvent(new CustomEvent('osint:theme-change', { detail: t }));
}

export function toggleTheme() { setTheme(getTheme() === 'dark' ? 'light' : 'dark'); }

function subscribe(cb) {
  listeners.add(cb);
  // Another tab changing the theme, or anything writing the attribute directly.
  const onStorage = (e) => { if (e.key === THEME_KEY && (e.newValue === 'light' || e.newValue === 'dark')) setTheme(e.newValue); };
  window.addEventListener('storage', onStorage);
  const mo = new MutationObserver(cb);
  mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
  return () => { listeners.delete(cb); window.removeEventListener('storage', onStorage); mo.disconnect(); };
}

export function useThemeValue() {
  return useSyncExternalStore(subscribe, getTheme, () => 'dark');
}
