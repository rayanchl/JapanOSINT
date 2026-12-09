import { describe, it, expect, beforeEach } from 'vitest';
import {
  himawariFrames, jmaNowcastFrames, jmaStampToMs, parseHimawari, parseJmaNowcast, parseRainViewer, rainIndex, rainViewerFrames,
} from './frames.js';

const ok = (body) => Promise.resolve({ ok: true, status: 200, json: () => Promise.resolve(body) });
const fail = (status) => Promise.resolve({ ok: false, status, json: () => Promise.resolve({}) });

describe('frame index parsers', () => {
  it('reads a JMA stamp as UTC', () => {
    expect(jmaStampToMs('20261206232000')).toBe(Date.UTC(2026, 11, 6, 23, 20, 0));
    expect(jmaStampToMs('bad')).toBeNaN();
  });
  it('keeps only well-formed RainViewer frames, oldest first', () => {
    const r = parseRainViewer({ host: 'https://tilecache.rainviewer.com', radar: { past: [
      { time: 200, path: '/v2/radar/b' }, { time: 100, path: '/v2/radar/a' }, { time: 300, path: 'javascript:x' },
    ] } });
    expect(r.frames).toEqual([{ time: 100000, path: '/v2/radar/a' }, { time: 200000, path: '/v2/radar/b' }]);
    expect(() => parseRainViewer({ host: 'http://x', radar: { past: [{ time: 1, path: '/v2/radar/a' }] } })).toThrow();
    expect(() => parseRainViewer({ host: 'https://x', radar: { past: [] } })).toThrow();
  });
  it('thins JMA nowcast to a 10-minute grid over two hours, keeping the newest', () => {
    const list = [];
    for (let m = 0; m <= 150; m += 5) {
      const d = new Date(Date.UTC(2026, 11, 6, 20, 0) + m * 60_000);
      const st = d.toISOString().replace(/[-:T]/g, '').slice(0, 14);
      list.push({ basetime: st, validtime: st, elements: ['hrpns'] });
    }
    list.push({ basetime: list[0].basetime, validtime: list[1].validtime }); // a forecast: dropped
    const f = parseJmaNowcast(list);
    expect(f.at(-1).time).toBe(Date.UTC(2026, 11, 6, 22, 30));
    expect(f[0].time).toBe(Date.UTC(2026, 11, 6, 20, 30));
    expect(f.every((x) => Math.round(x.time / 60_000) % 10 === 0)).toBe(true);
    expect(() => parseJmaNowcast([])).toThrow();
  });
  it('keeps three hours of Himawari frames', () => {
    const f = parseHimawari([{ basetime: '20261206200000', validtime: '20261206200000' }, { basetime: '20261206235000', validtime: '20261206235000' }]);
    expect(f).toHaveLength(1);
  });
});

describe('rainIndex', () => {
  beforeEach(() => { rainViewerFrames.reset(); jmaNowcastFrames.reset(); himawariFrames.reset(); });
  it('returns either source with the other one\'s error', async () => {
    const fetchImpl = (url) => (url.includes('rainviewer')
      ? ok({ host: 'https://h', radar: { past: [{ time: 1, path: '/v2/radar/a' }] } })
      : fail(503));
    const body = await rainIndex(fetchImpl);
    expect(body.rainviewer.frames).toHaveLength(1);
    expect(body.jma).toBeNull();
    expect(body.errors.jma).toContain('503');
  });
  it('rejects (never invents frames) when both fail', async () => {
    await expect(rainIndex(() => fail(500))).rejects.toThrow('Rain radar unavailable');
  });
});
