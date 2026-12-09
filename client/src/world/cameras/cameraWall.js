/**
 * OSIRIS camera wall: up to eight cameras open side by side.
 *
 * Clicking a camera on the map adds it to the wall. Once eight are open a
 * ninth is refused until one is closed, so a watch the reader started is
 * never closed for them. Pure, so the page and the tests share it.
 *
 * Ported from OSIRIS src/lib/camera-wall.ts (MIT). The vision totals
 * (wallTotals) are not ported — JapanOSINT has no AI Analyze.
 */

export const WALL_MAX = 8;

/**
 * The wall with `cameras` added at its end; `makeRoom` closes the
 * longest-open others to fit them.
 * Returns { wall, added, open (already there), refused (wall full) }.
 */
export function addToWall(wall, cameras, makeRoom = false) {
  const asked = cameras.filter((c, i) => cameras.findIndex((d) => d.id === c.id) === i);
  const open = asked.filter((c) => wall.some((w) => w.id === c.id));
  const fresh = asked.filter((c) => !wall.some((w) => w.id === c.id));
  const next = [...wall];
  if (makeRoom) {
    const wanted = new Set(asked.map((c) => c.id));
    while (next.length + fresh.length > WALL_MAX) {
      const i = next.findIndex((w) => !wanted.has(w.id));
      if (i < 0) break;
      next.splice(i, 1);
    }
  }
  const room = Math.max(0, WALL_MAX - next.length);
  const added = fresh.slice(0, room);
  return { wall: [...next, ...added], added, open, refused: fresh.slice(room) };
}

/** The wall without camera `id`. */
export function removeFromWall(wall, id) {
  return wall.filter((c) => c.id !== id);
}

/** How many columns `n` tiles sit in. */
export function wallColumns(n) {
  return n <= 1 ? 1 : n <= 4 ? 2 : n <= 6 ? 3 : 4;
}

/** Which camera Escape closes: the focused one if still open, else the last opened. */
export function escapeTarget(wall, focusedId) {
  if (!wall.length) return null;
  if (focusedId && wall.some((c) => c.id === focusedId)) return focusedId;
  return wall[wall.length - 1].id;
}

/** GeoJSON of the open cameras, each carrying its 1-based slot, for the numbered markers. */
export function wallMarkers(wall) {
  return {
    type: 'FeatureCollection',
    features: wall
      .map((c, i) => ({ c, n: i + 1 }))
      .filter(({ c }) => Number.isFinite(c.lng) && Number.isFinite(c.lat))
      .map(({ c, n }) => ({
        type: 'Feature',
        geometry: { type: 'Point', coordinates: [c.lng, c.lat] },
        properties: { id: c.id, n, label: String(n) },
      })),
  };
}
