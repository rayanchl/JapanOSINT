/**
 * Time helpers shared by the weather boxes (rain, wind, clouds).
 * Ported from OSIRIS src/components/TimeBox.tsx, RainBar.tsx, WindBar.tsx and
 * src/lib/wind-layer.ts (MIT).
 */

export const MIN = 60_000;
export const HOUR = 3600_000;
export const DAYS = ['SUN', 'MON', 'TUE', 'WED', 'THU', 'FRI', 'SAT'];
export const MONTHS = ['JAN', 'FEB', 'MAR', 'APR', 'MAY', 'JUN', 'JUL', 'AUG', 'SEP', 'OCT', 'NOV', 'DEC'];
export const pad = (n) => String(n).padStart(2, '0');
export const clock = (d) => `${pad(d.getHours())}:${pad(d.getMinutes())}`;
export const zulu = (d) => `${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())}Z`;

/** The two frames either side of `t`, and how far it is from the first to the second: [i0, i1, w]. */
export function bracketTime(times, t) {
  if (times.length < 2) return [0, 0, 0];
  let i = 0;
  while (i < times.length - 2 && times[i + 1] <= t) i++;
  const w = (t - times[i]) / (times[i + 1] - times[i]);
  return [i, i + 1, Math.min(1, Math.max(0, w))];
}

/** "−40MIN", "−1H 20MIN" — how long before now. */
export function ago(ms) {
  const mins = Math.max(0, Math.round(ms / MIN));
  const h = Math.floor(mins / 60);
  const m = mins % 60;
  return `−${h ? `${h}H` : ''}${h && m ? ' ' : ''}${m || !h ? `${m}MIN` : ''}`;
}

/** "+1D 6H", "−18H", "NOW" — how far `t` is from now, in whole hours. */
export function relative(t, now) {
  const hours = Math.round((t - now) / HOUR);
  if (Math.abs(t - now) < HOUR / 2 || hours === 0) return 'NOW';
  const sign = hours > 0 ? '+' : '−';
  const d = Math.floor(Math.abs(hours) / 24);
  const h = Math.abs(hours) % 24;
  return `${sign}${d ? `${d}D` : ''}${d && h ? ' ' : ''}${h ? `${h}H` : ''}`;
}

/** Local half hours in range. */
export function halfHours(first, last) {
  const d = new Date(first);
  d.setMinutes(d.getMinutes() <= 30 ? 30 : 60, 0, 0);
  if (d.getTime() - 30 * MIN >= first) d.setTime(d.getTime() - 30 * MIN);
  const out = [];
  for (let t = d.getTime(); t <= last; t += 30 * MIN) out.push(t);
  return out;
}

/** Local midnights in range, and a day label centred on each day's stretch when there's room. */
export function dayMarks(first, last) {
  const out = [];
  const start = new Date(first);
  start.setHours(0, 0, 0, 0);
  for (let d = start; d.getTime() < last; d = new Date(d.getFullYear(), d.getMonth(), d.getDate() + 1)) {
    const at = d.getTime();
    const end = new Date(d.getFullYear(), d.getMonth(), d.getDate() + 1).getTime();
    const from = Math.max(at, first);
    const to = Math.min(end, last);
    const roomy = to - from >= 14 * HOUR;
    out.push({ at: from, mid: (from + to) / 2, label: roomy ? DAYS[d.getDay()] : null });
  }
  return out;
}

/** Read a JSON settings blob from localStorage, keeping only keys `pick` accepts. */
export function readStored(key, defaults, pick) {
  const out = { ...defaults };
  try {
    const saved = JSON.parse(localStorage.getItem(key) ?? 'null');
    if (saved && typeof saved === 'object') pick(saved, out);
  } catch { /* storage blocked or corrupt */ }
  return out;
}

export function writeStored(key, value) {
  try { localStorage.setItem(key, JSON.stringify(value)); } catch { /* storage blocked */ }
}
