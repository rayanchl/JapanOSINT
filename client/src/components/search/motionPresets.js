// Motion presets for the Search tab, taken from OSINTsaas (framer-motion,
// now the `motion` package) at its own values (docs/search-ui-osintsaas-
// spec.md section 2). Where OSINTsaas gives no transition, none is given
// here either, so motion's defaults apply exactly as they do there: a spring
// (stiffness 500, damping 25: one small overshoot) for x / y, and a 0.3 s
// ease for opacity.
//
// Every one of these animates WHEN something real happens (a run starts, a
// phase changes, the server sends a new entity or service, a run finishes);
// none of them stands in for progress. `MotionConfig reducedMotion="user"`
// on the Search page drops the transforms for reduced-motion readers (the
// opacity fades remain, and the global CSS rule shortens the rest).

/** The defaults motion applies when no transition is given, written out. */
export const springDrop = { type: 'spring', stiffness: 500, damping: 25, restSpeed: 10 };
export const fadeEase = { duration: 0.3, ease: [0.25, 0.1, 0.35, 1] };

/** search/page.js hero block: y 20 -> 0, 0.6 s. */
export const heroIn = {
  initial: { opacity: 0, y: 20 },
  animate: { opacity: 1, y: 0 },
  transition: { duration: 0.6 },
};

/** search/page.js search bar: y 30 -> 0, 0.6 s after 0.2 s. */
export const searchBarIn = {
  initial: { opacity: 0, y: 30 },
  animate: { opacity: 1, y: 0 },
  transition: { duration: 0.6, delay: 0.2 },
};

/** search/page.js "Quick Search Templates": fade in after 0.2 s. */
export const templatesIn = {
  initial: { opacity: 0 },
  animate: { opacity: 1 },
  transition: { delay: 0.2 },
};

/** SearchAutocomplete dropdown: y -10 with the default spring (a small
 *  bounce), opacity on the default ease; leaves the same way. */
export const dropdown = {
  initial: { opacity: 0, y: -10 },
  animate: { opacity: 1, y: 0 },
  exit: { opacity: 0, y: -10 },
};

/** SearchAutocomplete rows: x -20 -> 0 (spring), staggered `index * 0.05`. */
export function rowIn(index) {
  return {
    initial: { opacity: 0, x: -20 },
    animate: { opacity: 1, x: 0 },
    transition: { delay: Math.min(index, 10) * 0.05 },
  };
}

/** EntityReviewPanel chip: scale 0.9 pop in/out (AnimatePresence popLayout). */
export const chipPop = {
  initial: { opacity: 0, scale: 0.9 },
  animate: { opacity: 1, scale: 1 },
  exit: { opacity: 0, scale: 0.9 },
  transition: { duration: 0.18, ease: 'easeOut' },
};

/** Card entering a list: y 10 on the default spring, fade; exit scale 0.98. */
export const cardIn = {
  initial: { opacity: 0, y: 10 },
  animate: { opacity: 1, y: 0 },
  exit: { opacity: 0, scale: 0.98 },
  transition: {},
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

/** Hero compress once the first card appears (a JapanOSINT addition). */
export const heroLayout = { layout: { duration: 0.45, ease: [0.4, 0, 0.2, 1] } };

/** SkeletonLoader: bar `i` fades in after `i * 0.1` s. */
export function skeletonBar(i) {
  return { initial: { opacity: 0 }, animate: { opacity: 1 }, transition: { delay: i * 0.1 } };
}

/** Card-level folds (folded <-> expanded body, Raw results): OSINTsaas's slow
 *  grid-rows unfold, the height over 0.5 s with the opacity trailing 0.7 s. */
export const sectionFold = {
  height: { duration: 0.5, ease: [0.4, 0, 0.2, 1] },
  opacity: { duration: 0.7, ease: [0.4, 0, 0.2, 1] },
};
/** Inner collapsibles (panels inside the pipeline view): 0.2 s / 0.6 s. */
export const innerFold = {
  height: { duration: 0.2, ease: [0.4, 0, 0.2, 1] },
  opacity: { duration: 0.6, ease: [0.4, 0, 0.2, 1] },
};

/** `SwapFold` (one body replacing another in one height container): the
 *  height and the crossfade on ONE duration and ease, so they end together
 *  (no opacity trailing past a settled height). */
export const swapFold = {
  section: { duration: 0.45, ease: [0.4, 0, 0.2, 1] },
  inner: { duration: 0.3, ease: [0.4, 0, 0.2, 1] },
};

/** `Fold`'s default. `MotionConfig reducedMotion="user"` does not cover
 *  height (it only drops transforms and layout), so `Fold` reads the
 *  preference itself and snaps. */
export const heightFold = sectionFold;
export const heightFoldReduced = { duration: 0 };
