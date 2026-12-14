import { describe, it, expect, beforeEach } from 'vitest';
import { ensureDetails, cachedDetails, isSlimCamera, _resetDetails } from './details.js';
import { normalizeCamera } from './normalize.js';

function fakeFetch(known, calls) {
  return async (url) => {
    const ids = decodeURIComponent(new URL(url, 'http://x').searchParams.get('ids')).split(',');
    calls.push(ids);
    const cameras = {};
    for (const id of ids) if (known[id]) cameras[id] = known[id];
    return { ok: true, json: async () => ({ cameras }) };
  };
}

const FULL = {
  'jpn-road-1': {
    id: 'jpn-road-1', name: 'R20 Pass', city: 'Nagano', country: 'Japan', source: 'MLIT road-info',
    region: 'japan-roads', feed_url: '/api/world/cameras/frame?id=1', stream_type: 'jpg',
  },
};

describe('camera details cache', () => {
  beforeEach(() => _resetDetails());

  it('recognises slim map features', () => {
    expect(isSlimCamera({ id: 'a', camera_type: 'cctv' })).toBe(true);
    expect(isSlimCamera({ id: 'a', name: 'x' })).toBe(false);
    expect(isSlimCamera({ id: 'a', feed_url: 'u' })).toBe(false);
  });

  it('fetches once, caches, and shares concurrent requests', async () => {
    const calls = [];
    const fetchImpl = fakeFetch(FULL, calls);
    const [a, b] = await Promise.all([
      ensureDetails(['jpn-road-1'], { fetchImpl }),
      ensureDetails(['jpn-road-1'], { fetchImpl }),
    ]);
    expect(a || b).toBe(true);
    expect(calls).toHaveLength(1);
    expect(cachedDetails('jpn-road-1').name).toBe('R20 Pass');
    expect(await ensureDetails(['jpn-road-1'], { fetchImpl })).toBe(false);
    expect(calls).toHaveLength(1);
  });

  it('does not re-ask for ids the server does not know', async () => {
    const calls = [];
    const fetchImpl = fakeFetch({}, calls);
    expect(await ensureDetails(['nope'], { fetchImpl })).toBe(false);
    await ensureDetails(['nope'], { fetchImpl });
    expect(calls).toHaveLength(1);
  });

  it('batches at 200 ids per request', async () => {
    const calls = [];
    const ids = Array.from({ length: 450 }, (_, i) => `c${i}`);
    await ensureDetails(ids, { fetchImpl: fakeFetch({}, calls) });
    expect(calls.map((c) => c.length)).toEqual([200, 200, 50]);
  });

  it('normalizeCamera flags a slim feature, then uses cached details', async () => {
    const feature = { type: 'Feature', geometry: { type: 'Point', coordinates: [138.1, 36.2] }, properties: { id: 'jpn-road-1', camera_type: 'cctv' } };
    const before = normalizeCamera(feature, 'cameras');
    expect(before.needsDetails).toBe(true);
    expect(before.detailsId).toBe('jpn-road-1');
    await ensureDetails(['jpn-road-1'], { fetchImpl: fakeFetch(FULL, []) });
    const after = normalizeCamera(feature, 'cameras');
    expect(after.needsDetails).toBe(false);
    expect(after.name).toBe('R20 Pass');
    expect(after.feed_url).toBe('/api/world/cameras/frame?id=1');
  });
});
