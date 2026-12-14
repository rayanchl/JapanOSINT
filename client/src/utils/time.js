/**
 * Shared time formatters. Kept in one place so the panels don't drift apart
 * (SourcesPanel and DatabaseSchedulerTab used to carry divergent copies).
 */

// SQLite's datetime('now') / CURRENT_TIMESTAMP: `YYYY-MM-DD HH:MM:SS[.fff]`,
// always UTC, with no zone designator. `new Date()` reads a zone-less
// date-time as LOCAL time, so every such server timestamp was shifted by the
// viewer's UTC offset (9 h in Japan: "fetched 9h ago" for a fetch just now).
// Only the space-separated form is rewritten: that is SQLite's own spelling,
// whereas a `T`-separated zone-less string can come from an upstream feed and
// its zone is not ours to guess.
const SQLITE_UTC = /^(\d{4}-\d{2}-\d{2}) (\d{2}:\d{2}(?::\d{2}(?:\.\d+)?)?)$/;

/**
 * Parse a timestamp the SERVER produced. SQLite's zone-less
 * `YYYY-MM-DD HH:MM:SS` is UTC; anything else (ISO with `Z` or an offset, a
 * bare date, epoch ms) goes to the platform parser. Returns a Date (possibly
 * an Invalid Date — callers check).
 */
export function parseServerTime(v) {
  if (v instanceof Date) return v;
  if (typeof v === 'number') return new Date(v);
  if (typeof v !== 'string') return new Date(NaN);
  const s = v.trim();
  const m = SQLITE_UTC.exec(s);
  return new Date(m ? `${m[1]}T${m[2]}Z` : s);
}

/**
 * Compact relative time — `42s ago` / `3h ago`, and `in 42s` for timestamps
 * in the future (scheduler "next run" values).
 */
export function relativeTime(iso) {
  if (!iso) return 'never';
  const ts = parseServerTime(iso).getTime();
  if (Number.isNaN(ts)) return 'never';
  const now = Date.now();
  const diff = Math.abs(now - ts);
  const future = ts > now;
  const s = Math.floor(diff / 1000);
  const suffix = (v) => future ? `in ${v}` : `${v} ago`;
  if (s < 60) return suffix(`${s}s`);
  const m = Math.floor(s / 60);
  if (m < 60) return suffix(`${m}m`);
  const h = Math.floor(m / 60);
  if (h < 24) return suffix(`${h}h`);
  return suffix(`${Math.floor(h / 24)}d`);
}

const p2 = (n) => String(n).padStart(2, '0');

/** A Date as `YYYY-MM-DD HH:MM:SS UTC` (or `HH:MM:SS UTC` with `timeOnly`).
 *  Every absolute time the UI prints is UTC and says so (owner's decision
 *  2026-12-12: UTC everywhere). */
export function utcString(d, { timeOnly = false, seconds = true } = {}) {
  if (!(d instanceof Date) || Number.isNaN(d.getTime())) return '';
  const t = `${p2(d.getUTCHours())}:${p2(d.getUTCMinutes())}${seconds ? `:${p2(d.getUTCSeconds())}` : ''}`;
  if (timeOnly) return `${t} UTC`;
  return `${d.getUTCFullYear()}-${p2(d.getUTCMonth() + 1)}-${p2(d.getUTCDate())} ${t} UTC`;
}

const DATE_ONLY = /^\d{4}[-/]\d{1,2}[-/]\d{1,2}$/;
const HAS_ZONE = /(Z|[+-]\d{2}:?\d{2})$/i;
const ISO_LIKE = /^\d{4}-\d{2}-\d{2}[T ]\d{2}:\d{2}/;

/**
 * A timestamp as it was obtained, never a rewritten one:
 *   - a date with no time stays a date (no invented 00:00 or 09:00);
 *   - an instant that states its zone (`Z`, an offset, epoch, or SQLite's own
 *     UTC spelling) is shown in UTC and labelled;
 *   - a date-time with NO zone is printed as the upstream wrote it and marked
 *     `(zone not stated)`: its zone is not ours to guess;
 *   - anything else is returned unchanged.
 */
export function fmtObtainedTime(v) {
  if (v == null || v === '') return '—';
  if (v instanceof Date || typeof v === 'number') return utcString(parseServerTime(v)) || String(v);
  if (typeof v !== 'string') return String(v);
  const s = v.trim();
  if (DATE_ONLY.test(s)) return s;
  if (SQLITE_UTC.test(s)) return utcString(parseServerTime(s)) || s;
  if (!ISO_LIKE.test(s)) return s;
  if (!HAS_ZONE.test(s)) return `${s} (zone not stated)`;
  return utcString(new Date(s)) || s;
}

/** Absolute timestamp for display: UTC, labelled; see fmtObtainedTime. */
export function fmtAbs(iso) {
  return fmtObtainedTime(iso);
}
