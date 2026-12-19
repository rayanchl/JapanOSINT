import { describe, it, expect, beforeEach } from 'vitest';
import { addToWall, removeFromWall, wallColumns, escapeTarget, wallMarkers, WALL_MAX } from './cameraWall.js';
import { openCamera, closeCamera, getWallState, _resetWall } from './wallStore.js';

const cam = (id) => ({ id: String(id), lng: id, lat: id });

describe('camera wall rules', () => {
  it('adds once each and leaves an open one in place', () => {
    const r = addToWall([cam(1)], [cam(2), cam(1), cam(2)]);
    expect(r.wall.map((c) => c.id)).toEqual(['1', '2']);
    expect(r.open.map((c) => c.id)).toEqual(['1']);
  });
  it('holds eight, refusing a ninth', () => {
    const full = Array.from({ length: WALL_MAX }, (_, i) => cam(i));
    const r = addToWall(full, [cam(99)]);
    expect(r.wall).toHaveLength(8);
    expect(r.refused.map((c) => c.id)).toEqual(['99']);
  });
  it('makes room when asked', () => {
    const full = Array.from({ length: WALL_MAX }, (_, i) => cam(i));
    const r = addToWall(full, [cam(99)], true);
    expect(r.wall.map((c) => c.id)).toEqual(['1', '2', '3', '4', '5', '6', '7', '99']);
  });
  it('sits tiles in up to four columns', () => {
    expect([1, 2, 4, 5, 6, 7, 8].map(wallColumns)).toEqual([1, 2, 2, 3, 3, 4, 4]);
  });
  it('closes the focused tile on Escape, else the last', () => {
    const w = [cam(1), cam(2), cam(3)];
    expect(escapeTarget(w, '2')).toBe('2');
    expect(escapeTarget(w, 'gone')).toBe('3');
    expect(escapeTarget([], null)).toBeNull();
    expect(removeFromWall(w, '2').map((c) => c.id)).toEqual(['1', '3']);
  });
  it('numbers the markers by slot', () => {
    const fc = wallMarkers([cam(5), { id: 'x', lng: NaN, lat: 0 }, cam(7)]);
    expect(fc.features.map((f) => f.properties.n)).toEqual([1, 3]);
  });
});

describe('wall store', () => {
  beforeEach(() => _resetWall());
  it('opens, pulses a repeat, refuses a ninth with a notice', () => {
    for (let i = 0; i < 8; i++) expect(openCamera(cam(i))).toBe('added');
    expect(openCamera(cam(3))).toBe('open');
    expect(getWallState().pulse.id).toBe('3');
    expect(openCamera(cam(9))).toBe('refused');
    expect(getWallState().notice.text).toMatch(/full/i);
    closeCamera('0');
    expect(openCamera(cam(9))).toBe('added');
    expect(getWallState().cameras.at(-1).id).toBe('9');
  });
});
