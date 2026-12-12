// Motion presets for the Search tab, taken from OSINTsaas (framer-motion)
// and shortened where it ran long. Each names the OSINTsaas element it comes
// from (docs/osintsaas-search-essence-2026-12-10.md has the full inventory).
//
// Every one of these animates WHEN something real happens (a run starts, a
// phase changes, the server sends a new entity or service, a run finishes);
// none of them stands in for progress. `MotionConfig reducedMotion="user"`
// on the Search page drops the transforms for reduced-motion readers (the
// opacity fades remain, and the global CSS rule shortens the rest).

/** search/page.js hero block: y 20 -> 0, 0.6 s (here 0.45 s). */
export const heroIn = {
  initial: { opacity: 0, y: 20 },
  animate: { opacity: 1, y: 0 },
  transition: { duration: 0.45, ease: 'easeOut' },
};

/** search/page.js search bar: y 30 -> 0, 0.6 s after 0.2 s (here 0.45 / 0.12). */
export const searchBarIn = {
  initial: { opacity: 0, y: 30 },
  animate: { opacity: 1, y: 0 },
  transition: { duration: 0.45, delay: 0.12, ease: 'easeOut' },
};

/** search/page.js "Quick Search Templates": fade in after 0.2 s. */
export const templatesIn = {
  initial: { opacity: 0 },
  animate: { opacity: 1 },
  transition: { duration: 0.3, delay: 0.2 },
};

/** SearchAutocomplete dropdown: y -10, fade, with an exit. */
export const dropdown = {
  initial: { opacity: 0, y: -10 },
  animate: { opacity: 1, y: 0 },
  exit: { opacity: 0, y: -10 },
  transition: { duration: 0.18, ease: 'easeOut' },
};

/** SearchAutocomplete rows: x -20 -> 0, staggered `index * 0.05`. */
export function rowIn(index) {
  return {
    initial: { opacity: 0, x: -20 },
    animate: { opacity: 1, x: 0 },
    exit: { opacity: 0, x: -8 },
    transition: { duration: 0.2, delay: Math.min(index, 10) * 0.05 },
  };
}

/** EntityReviewPanel chip: scale 0.9 pop in/out (AnimatePresence popLayout). */
export const chipPop = {
  initial: { opacity: 0, scale: 0.9 },
  animate: { opacity: 1, scale: 1 },
  exit: { opacity: 0, scale: 0.9 },
  transition: { duration: 0.18, ease: 'easeOut' },
};

/** Card entering a list (EntityReviewPanel panel: y 10, fade). */
export const cardIn = {
  initial: { opacity: 0, y: 10 },
  animate: { opacity: 1, y: 0 },
  exit: { opacity: 0, scale: 0.98 },
  transition: { duration: 0.25, ease: 'easeOut' },
};

/** SearchCard phase description: AnimatePresence mode="wait", 0.3 s fade. */
export const phaseFade = {
  initial: { opacity: 0 },
  animate: { opacity: 1 },
  exit: { opacity: 0 },
  transition: { duration: 0.3 },
};

/** SearchCard progress block: fade 0.15 s easeOut, exits when the run ends. */
export const progressFade = {
  initial: { opacity: 0 },
  animate: { opacity: 1 },
  exit: { opacity: 0 },
  transition: { duration: 0.15, ease: 'easeOut' },
};

/** SearchCard header row: slides -28 px into the spinner's slot when the run
 *  is terminal; the spinner fades out over 0.2 s. */
export const HEADER_SLIDE_PX = -28;
export const headerSlide = { duration: 0.3, ease: 'easeOut' };
export const spinnerOut = { initial: { opacity: 1 }, exit: { opacity: 0 }, transition: { duration: 0.2 } };

/** Layout glide (a card moving from Active to Completed). */
export const layoutGlide = { layout: { duration: 0.3, ease: 'easeOut' } };

/** SkeletonLoader: bar `i` fades in after `i * 0.1` s. */
export function skeletonBar(i) {
  return { initial: { opacity: 0 }, animate: { opacity: 1 }, transition: { delay: i * 0.1 } };
}

/** Folding panels (collapsibles, the card's folded/expanded body, the
 *  pipeline diagram, LLM reasoning): height 0 <-> auto with a fade, 0.28 s.
 *  `MotionConfig reducedMotion="user"` does not cover height (it only drops
 *  transforms and layout), so `Fold` reads the preference itself and snaps. */
export const heightFold = { duration: 0.28, ease: [0.4, 0, 0.2, 1] };
export const heightFoldReduced = { duration: 0 };
