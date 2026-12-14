import { describe, it, expect } from 'vitest';
import { greatCirclePath, arcifyLines, ARC_DATA_TYPES } from '../modalityRenderers.js';

const line = (a, b, properties = {}) => ({ type: 'Feature', geometry: { type: 'LineString', coordinates: [a, b] }, properties });

describe('observed-link arcs', () => {
  it('declares the malware-links data type as an arc layer', () => {
    expect(ARC_DATA_TYPES.has('malware-observed-link')).toBe(true);
  });
  it('keeps both observed end points exactly', () => {
    const p = greatCirclePath([2.35, 48.85], [139.69, 35.69]);
    expect(p[0]).toEqual([2.35, 48.85]);
    expect(p[p.length - 1]).toEqual([139.69, 35.69]);
    expect(p.length).toBe(33);
  });
  it('bows a long east-west link poleward (a great circle, not a chord)', () => {
    const p = greatCirclePath([-74, 40.7], [139.7, 35.7]);
    const maxLat = Math.max(...p.map((c) => c[1]));
    expect(maxLat).toBeGreaterThan(60);
  });
  it('unwraps across the antimeridian so the path is continuous', () => {
    const p = greatCirclePath([170, 0], [-170, 0]);
    for (let i = 1; i < p.length; i += 1) expect(Math.abs(p[i][0] - p[i - 1][0])).toBeLessThan(5);
    expect(p[p.length - 1][0]).toBeCloseTo(190, 6);       // -170 + 360: same meridian
  });
  it('densifies only two-point LineStrings and leaves everything else alone', () => {
    const pt = { type: 'Feature', geometry: { type: 'Point', coordinates: [1, 2] }, properties: {} };
    const long = { type: 'Feature', geometry: { type: 'LineString', coordinates: [[0, 0], [1, 1], [2, 2]] }, properties: {} };
    const out = arcifyLines({ type: 'FeatureCollection', features: [line([0, 0], [10, 10], { a: 1 }), pt, long] });
    expect(out.features[0].geometry.coordinates.length).toBe(33);
    expect(out.features[0].properties).toEqual({ a: 1 });
    expect(out.features[1]).toBe(pt);
    expect(out.features[2]).toBe(long);
  });
  it('returns a degenerate link (same point twice) unchanged in shape', () => {
    expect(greatCirclePath([5, 5], [5, 5])).toEqual([[5, 5], [5, 5]]);
  });
});
