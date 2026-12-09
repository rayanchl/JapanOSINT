/**
 * OSIRIS — where a preview tile sits relative to the marker it belongs to.
 *
 * The set of tiles to show is chosen when the map settles, and the tiles are
 * then repositioned on every frame of a pan. If those two passes disagreed
 * about where a tile lands, the overlap check would run against coordinates
 * nothing is ever drawn at — which is what once let a tile clamped back
 * inside the viewport come to rest on top of its neighbour. So both passes
 * call this, and neither does placement arithmetic of its own.
 *
 * Ported from OSIRIS src/lib/map-tile-layout.ts (MIT). JapanOSINT change: the
 * edge insets are a parameter, since this app's chrome (layer panel on the
 * left, search box on top, info bar at the bottom) differs from OSIRIS'.
 *
 * geom: { width, imageHeight, labelHeight, gap }
 * placement: { x, y, flipped, anchored }
 */

/** OSIRIS' own insets: viewport edge / layer rail, header, view controls + ticker. */
export const DEFAULT_INSETS = { left: 60, right: 60, top: 96, bottom: 156 };

export function tileHeight(geom) {
  return geom.imageHeight + geom.labelHeight;
}

/** Where the tile for a marker at `pt` ends up inside a `width`×`height` canvas. */
export function layoutTile(pt, viewport, geom, insets = DEFAULT_INSETS) {
  const h = tileHeight(geom);
  const maxX = viewport.width - geom.width - insets.right;
  const maxY = viewport.height - h - insets.bottom;

  /* Above the marker by default; below it when there is no room, so a marker
     near the top of the screen still gets a visible tile. */
  const above = pt.y - h - geom.gap;
  const flipped = above < insets.top;
  const wantX = pt.x - geom.width / 2;
  const wantY = flipped ? pt.y + geom.gap : above;

  const x = Math.min(Math.max(wantX, insets.left), Math.max(insets.left, maxX));
  const y = Math.min(Math.max(wantY, insets.top), Math.max(insets.top, maxY));

  return {
    x,
    y,
    flipped,
    anchored: Math.abs(x - wantX) < 1 && Math.abs(y - wantY) < 1,
  };
}

/** Whether two placed tiles would visually collide. */
export function tilesOverlap(a, b, geom) {
  return Math.abs(a.x - b.x) < geom.width + 8
    && Math.abs(a.y - b.y) < tileHeight(geom) + geom.gap;
}

/**
 * Which candidates get a tile: nearest the middle of the screen first (`d`),
 * skipping any whose placement (`box`) would land on one already taken, and
 * rationing the expensive ones (`isHeavy(c)`) separately — a heavy candidate
 * past its cap is skipped rather than ending the search, so the cheap one
 * behind it can still have the slot.
 *
 * From the selection pass of OSIRIS src/components/CctvPreviews.tsx (MIT).
 */
export function pickTiles(candidates, geom, { maxTiles = 8, maxHeavy = 4, isHeavy = () => false } = {}) {
  const sorted = [...candidates].sort((a, b) => a.d - b.d);
  const picked = [];
  let heavy = 0;
  for (const c of sorted) {
    if (picked.length >= maxTiles) break;
    const h = isHeavy(c);
    if (h && heavy >= maxHeavy) continue;
    if (picked.some((p) => tilesOverlap(p.box, c.box, geom))) continue;
    picked.push(c);
    if (h) heavy++;
  }
  return picked;
}
