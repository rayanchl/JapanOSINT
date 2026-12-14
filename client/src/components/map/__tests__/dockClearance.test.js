// The top-right map panels stop above the bottom-centre dock (item: map
// overlap on short screens). dockClearance decides how much height they leave.
import { describe, it, expect } from 'vitest';
import { dockClearance, INFO_BAR_CLEAR_PX } from '../overlays/useDockClearance.js';

const rect = (left, top, right, bottom) => ({ left, top, right, bottom, width: right - left, height: bottom - top });

describe('dockClearance', () => {
  it('clears the dock when it reaches under the panel column', () => {
    // 1366x600 map, dock 560 wide centred right of the layer panel
    const box = rect(0, 0, 1366, 600);
    const dock = rect(560, 480, 1120, 564);
    expect(dockClearance(box, dock)).toBe(600 - 480 + 8);
  });
  it('only keeps the info bar clear when the dock ends left of the panels', () => {
    const box = rect(0, 0, 2560, 900);
    const dock = rect(1000, 800, 1560, 864);
    expect(dockClearance(box, dock)).toBe(INFO_BAR_CLEAR_PX);
  });
  it('falls back to the info bar when the dock is hidden or unmeasured', () => {
    expect(dockClearance(rect(0, 0, 390, 844), rect(0, 0, 0, 0))).toBe(INFO_BAR_CLEAR_PX);
    expect(dockClearance(null, null)).toBe(INFO_BAR_CLEAR_PX);
  });
});
