import { describe, it, expect } from 'vitest';
import { layoutTile, tilesOverlap, tileHeight, pickTiles } from './mapTileLayout.js';

const G = { width: 176, imageHeight: 99, labelHeight: 20, gap: 26 };
const V = { width: 1200, height: 800 };

describe('layoutTile', () => {
  it('centres the tile above its marker when there is room', () => {
    const b = layoutTile({ x: 600, y: 400 }, V, G);
    expect(b).toEqual({ x: 600 - 88, y: 400 - tileHeight(G) - 26, flipped: false, anchored: true });
  });
  it('flips below a marker near the top', () => {
    const b = layoutTile({ x: 600, y: 120 }, V, G);
    expect(b.flipped).toBe(true);
    expect(b.y).toBe(146);
  });
  it('clamps at the left inset and reports it unanchored', () => {
    const b = layoutTile({ x: 10, y: 400 }, V, G, { left: 270, right: 60, top: 60, bottom: 50 });
    expect(b.x).toBe(270);
    expect(b.anchored).toBe(false);
  });
  it('never escapes a viewport too small to hold a tile', () => {
    const b = layoutTile({ x: 50, y: 50 }, { width: 100, height: 100 }, G);
    expect(b.x).toBeGreaterThanOrEqual(60);
    expect(b.y).toBeGreaterThanOrEqual(96);
  });
});

describe('tilesOverlap / pickTiles', () => {
  const at = (x, y) => ({ x, y, flipped: false, anchored: true });
  it('detects overlap', () => {
    expect(tilesOverlap(at(0, 0), at(0, 0), G)).toBe(true);
    expect(tilesOverlap(at(0, 0), at(200, 0), G)).toBe(false);
  });
  it('takes the nearest, skips overlaps, rations heavy kinds', () => {
    const c = (id, x, d, heavy = false) => ({ id, heavy, box: at(x, 100), d });
    const picked = pickTiles(
      [c('far', 1000, 9), c('near', 0, 1), c('clash', 10, 2), c('v1', 300, 3, true), c('v2', 600, 4, true)],
      G,
      { maxTiles: 8, maxHeavy: 1, isHeavy: (x) => x.heavy },
    );
    expect(picked.map((p) => p.id)).toEqual(['near', 'v1', 'far']);
  });
  it('caps the count', () => {
    const many = Array.from({ length: 20 }, (_, i) => ({ id: i, box: at(i * 300, 0), d: i }));
    expect(pickTiles(many, G, { maxTiles: 8 })).toHaveLength(8);
  });
});
