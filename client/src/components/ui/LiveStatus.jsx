import React, { useEffect, useRef, useState, useSyncExternalStore } from 'react';
import { LuCheck, LuX, LuMinus, LuLock, LuSkipForward } from 'react-icons/lu';
import { cx, Pill } from './kit.jsx';
import {
  spinnerFrame, loaderFrame, LOADER_TICK_MS, heldDelay, statusView, normalizeStatus,
} from './liveStatus.js';

/* ------------------------------------------------------------------------
 * Live per-request indicators "à la Claude": every request shows its own
 * status — a soft dot while queued, the cycling glyph while it runs, then a
 * settled mark (done / empty / needs key / failed / skipped). One shared
 * ticker drives every spinner on the page, so fifty running requests cost
 * one interval, not fifty. Generic: give it any status string that
 * liveStatus.js knows (unknown ones render as a neutral dot + their word).
 * ---------------------------------------------------------------------- */

/** One shared ticker per period: every spinner of a kind costs one interval. */
function makeTicker(ms) {
  let tick = 0;
  let timer = null;
  const subs = new Set();
  const subscribe = (fn) => {
    subs.add(fn);
    if (!timer) timer = setInterval(() => { tick += 1; subs.forEach((f) => f()); }, ms);
    return () => {
      subs.delete(fn);
      if (!subs.size && timer) { clearInterval(timer); timer = null; }
    };
  };
  return { subscribe, get: () => tick };
}
const TICK_MS = 130;
const spinTicker = makeTicker(TICK_MS);
const loaderTicker = makeTicker(LOADER_TICK_MS);
const subscribe = spinTicker.subscribe;
const getTick = spinTicker.get;

function prefersReducedMotion() {
  try { return window.matchMedia?.('(prefers-reduced-motion: reduce)')?.matches === true; } catch { return false; }
}

/** The Claude tool-call glyph spinner. Inherits font size; accent colour. */
export function ClaudeSpinner({ className, label = 'running' }) {
  const t = useSyncExternalStore(subscribe, getTick, getTick);
  const still = prefersReducedMotion();
  return (
    <span
      role="status"
      aria-label={label}
      className={cx('inline-flex w-[1em] justify-center font-mono font-bold leading-none text-accent select-none', className)}
    >
      {still ? '✻' : spinnerFrame(t)}
    </span>
  );
}

/** The OSINTsaas run loader (`ClaudeLoader`): twelve glyphs at 400 ms, in
 *  the accent. Run-level only (card header, synthesis being written, the
 *  model being asked); inherits font size. */
export function RunLoader({ className, label = 'working' }) {
  const t = useSyncExternalStore(loaderTicker.subscribe, loaderTicker.get, loaderTicker.get);
  const still = prefersReducedMotion();
  return (
    <span
      role="status"
      aria-label={label}
      className={cx('inline-flex w-[1.1em] justify-center font-mono font-bold leading-none text-accent select-none', className)}
    >
      {still ? '✻' : loaderFrame(t)}
    </span>
  );
}

/** A value that stays up at least `minMs` before the next one replaces it,
 *  with a 150 ms fade between them (OSINTsaas ServiceStatusBadge). */
export function useHeldValue(value, minMs = 900) {
  const [shown, setShown] = useState(value);
  const [fading, setFading] = useState(false);
  const lastChange = useRef(0);
  useEffect(() => { lastChange.current = Date.now(); }, []);
  useEffect(() => {
    if (value === shown) return undefined;
    const wait = heldDelay(lastChange.current, Date.now(), minMs);
    let t2;
    const t1 = setTimeout(() => {
      setFading(true);
      t2 = setTimeout(() => { setShown(value); lastChange.current = Date.now(); setFading(false); }, minMs > 0 ? 150 : 0);
    }, wait);
    return () => { clearTimeout(t1); clearTimeout(t2); };
  }, [value, shown, minMs]);
  return { shown, fading };
}

const GLYPH_ICON = { check: LuCheck, x: LuX, minus: LuMinus, lock: LuLock, skip: LuSkipForward };
const GLYPH_TONE = {
  success: 'text-neon-green', danger: 'text-neon-red', warning: 'text-accent', cyan: 'text-neon-cyan', neutral: 'text-osint-muted',
};

/** Just the mark: dot / spinner / settled icon. */
export function StatusMark({ status, size = 11, className }) {
  const v = statusView(status);
  if (v.glyph === 'spin') return <ClaudeSpinner className={cx('text-[13px]', className)} />;
  if (v.glyph === 'dot') {
    return (
      <span className={cx('inline-flex w-[13px] justify-center', className)} aria-label={v.label}>
        <span className="w-1.5 h-1.5 rounded-full bg-osint-muted/70 animate-pulse" />
      </span>
    );
  }
  const Icon = GLYPH_ICON[v.glyph] || LuMinus;
  return <Icon size={size} className={cx(GLYPH_TONE[v.tone], className)} aria-label={v.label} />;
}

/** Pill with held transitions: mark + label in the status tone. `title` is
 *  the hover note. */
export function LiveStatusBadge({ status, title, hold = 900 }) {
  const { shown, fading } = useHeldValue(normalizeStatus(status), hold);
  const v = statusView(shown);
  return (
    <Pill tone={v.tone} className={cx('transition-opacity duration-150', fading ? 'opacity-0' : 'opacity-100')} title={title || v.label}>
      <StatusMark status={shown} size={10} />
      {v.label}
    </Pill>
  );
}
