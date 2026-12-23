import React from 'react';
import { AnimatePresence, motion, useReducedMotion } from 'motion/react';
import { sectionFold, innerFold, heightFoldReduced } from './motionPresets.js';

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
