import { useLayoutEffect } from 'react';

/**
 * The map's top-right panels (feature stats, travel time) and the
 * bottom-centre dock (location search, time controls) share the right half of
 * the map. On a short screen a panel capped at "100% minus a constant" ran
 * down over the dock. This measures how much of the map's height the dock
 * occupies (its top edge to the container's bottom, plus a gap) and publishes
 * it on the container as --map-dock-clear; `.map-side-panel` (index.css)
 * subtracts it from its max height, so the panel always ends above the dock
 * and scrolls inside itself instead. Re-measured whenever the dock or the
 * container changes size (time slider opened, window resized).
 */
export const DOCK_GAP_PX = 8;
/** The widest top-right panel (travel time, 360px) plus its right-3 inset. */
export const SIDE_PANEL_SPAN_PX = 360 + 12;
/** What a panel keeps clear when the dock is not under it: the info bar. */
export const INFO_BAR_CLEAR_PX = 44;

/** Height a top-right panel must leave free at the bottom of the map. The
 *  dock only counts when it reaches under the panel column; it is centred,
 *  so on a wide map it can end left of the panels. */
export function dockClearance(containerRect, dockRect, gap = DOCK_GAP_PX) {
  if (!containerRect || !dockRect || dockRect.height === 0) return INFO_BAR_CLEAR_PX;
  const panelLeft = containerRect.right - SIDE_PANEL_SPAN_PX;
  if (dockRect.right + gap <= panelLeft) return INFO_BAR_CLEAR_PX;
  return Math.max(INFO_BAR_CLEAR_PX, Math.ceil(containerRect.bottom - dockRect.top + gap));
}

export default function useDockClearance(dockRef) {
  useLayoutEffect(() => {
    const dock = dockRef.current;
    const box = dock?.parentElement;
    if (!dock || !box) return undefined;
    const measure = () => {
      const px = dockClearance(box.getBoundingClientRect(), dock.getBoundingClientRect());
      box.style.setProperty('--map-dock-clear', `${px}px`);
    };
    measure();
    if (typeof ResizeObserver === 'undefined') {
      window.addEventListener('resize', measure);
      return () => window.removeEventListener('resize', measure);
    }
    const ro = new ResizeObserver(measure);
    ro.observe(dock);
    ro.observe(box);
    return () => ro.disconnect();
  }, [dockRef]);
}
