import React, { useLayoutEffect, useRef, useState } from 'react';
import { AnimatePresence, motion, useReducedMotion } from 'motion/react';
import { sectionFold, innerFold, heightFoldReduced, swapFold } from './motionPresets.js';

const now = () => (typeof performance !== 'undefined' ? performance.now() : Date.now());

/**
 * Two bodies that replace each other in ONE height container (the folded
 * card summary <-> the expanded pipeline; the one-line stage <-> the whole
 * diagram). Two Folds swapping side by side jittered and snapped: their
 * heights summed while one exited and one entered, the entering body's
 * layout="position" rows (panels re-render right after mount) were measured
 * against a page position the shrinking body above them kept moving, and in
 * a `space-y` parent the exiting body kept its margin until it unmounted
 * at the end of its longer opacity fade, then dropped it in one step.
 *
 * Here the container tweens its own height between the two measured bodies
 * (ResizeObserver on a flow-root, so a child's margin cannot collapse out of
 * the measurement), the outgoing body pops out of the flow (popLayout) and
 * fades on top, clipped, and height and opacity share one duration and ease,
 * so both end on the same frame. Size changes that are not a swap (a live run
 * adding a row) follow at once instead of lagging behind a tween.
 */
export function SwapFold({ swapKey, children, className, speed = 'section' }) {
  const reduced = useReducedMotion();
  const t = swapFold[speed] || swapFold.section;
  const inner = useRef(null);
  const swappedAt = useRef(-Infinity);
  const [size, setSize] = useState({ h: null, tween: false });
  // Before the browser lays out the new body (and the observer fires).
  useLayoutEffect(() => { swappedAt.current = now(); }, [swapKey]);
  useLayoutEffect(() => {
    const el = inner.current;
    if (!el || typeof ResizeObserver === 'undefined') return undefined;
    const ro = new ResizeObserver(() => {
      const h = el.getBoundingClientRect().height;
      setSize((s) => (s.h === h ? s : { h, tween: s.h !== null && now() - swappedAt.current < t.duration * 1000 + 100 }));
    });
    ro.observe(el);
    return () => ro.disconnect();
  }, [t.duration]);
  const transition = !reduced && size.tween ? t : heightFoldReduced;
  return (
    <motion.div
      initial={false}
      animate={{ height: size.h ?? 'auto' }}
      transition={transition}
      style={{ overflow: 'hidden' }}
      className={className}
    >
      <div ref={inner} className="relative" style={{ display: 'flow-root' }}>
        <AnimatePresence initial={false} mode="popLayout">
          <motion.div
            key={swapKey}
            initial={{ opacity: 0 }}
            animate={{ opacity: 1 }}
            exit={{ opacity: 0 }}
            transition={reduced ? heightFoldReduced : t}
            style={{ display: 'flow-root' }}
          >
            {children}
          </motion.div>
        </AnimatePresence>
      </div>
    </motion.div>
  );
}

/**
 * A body that opens and folds with a height tween (motion), so a panel
 * changing size shows where its content went instead of jumping.
 *
 *   keepMounted  the body stays in the DOM while folded (height 0, hidden
 *                from assistive tech), for panels whose content find-in-page
 *                and tests must still reach; otherwise it unmounts on exit.
 *
 *   speed        'section' (default: card-level folds, height 0.5 s with the
 *                opacity trailing 0.7 s, OSINTsaas grid-rows unfold) or
 *                'inner' (panels inside the pipeline view, 0.2 s / 0.6 s).
 *   transition   an explicit transition, overriding `speed`.
 *
 * Reduced motion: the height snaps (duration 0). MotionConfig's
 * reducedMotion="user" only removes transforms, not height.
 */
export default function Fold({ open, keepMounted = false, children, className, id, speed = 'section', transition: custom }) {
  const reduced = useReducedMotion();
  const transition = reduced ? heightFoldReduced : (custom || (speed === 'inner' ? innerFold : sectionFold));
  if (keepMounted) {
    return (
      <motion.div
        id={id}
        initial={false}
        animate={open ? { height: 'auto', opacity: 1 } : { height: 0, opacity: 0 }}
        transition={transition}
        style={{ overflow: 'hidden' }}
        aria-hidden={!open}
        className={className}
      >
        {children}
      </motion.div>
    );
  }
  return (
    <AnimatePresence initial={false}>
      {open && (
        <motion.div
          key="fold"
          id={id}
          initial={{ height: 0, opacity: 0 }}
          animate={{ height: 'auto', opacity: 1 }}
          exit={{ height: 0, opacity: 0 }}
          transition={transition}
          style={{ overflow: 'hidden' }}
          className={className}
        >
          {children}
        </motion.div>
      )}
    </AnimatePresence>
  );
}
