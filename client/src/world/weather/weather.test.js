import { describe, expect, it } from 'vitest';
import { ago, bracketTime, dayMarks, halfHours, relative, HOUR, MIN } from './time.js';
import { blendWind, describeWind, sampleWind, bandOf } from './windField.js';
import {
  bakeWindStreamlines, boundsContain, createWindBaker, padBounds, windHeightFade, cameraHeight, windLevel, WIND_STRIDE,
} from './windStreamlines.js';
import { worldCopies } from './windGlLayer.js';
import { classify, frameOpacities, framesOf, framesToShow, jmaTileUrl, rainViewerTileUrl, tileAt, MAX_LOADING } from './rain.js';
import {
  frameTime, isCloudTile, keyHimawari, matchLut, PADDED, renderClouds, tileBbox, tileUrl, TROPICAL_CLEAR,
} from './liveClouds.js';
import { cloudOpacityExpression, cloudSourceSpec, parseCloudUrl } from './cloudSources.js';

// A 4×3 grid from 90N at lon 0, 90° apart: u is the column, v the row (OSIRIS's fixture).
const field = {
  ni: 4, nj: 3, la1: 90, lo1: 0, dx: 90, dy: 90,
  u: [0, 10, 20, 30, 0, 10, 20, 30, 0, 10, 20, 30],
  v: [0, 0, 0, 0, 10, 10, 10, 10, 20, 20, 20, 20],
};
const uniform = (u, v) => ({ ni: 360, nj: 181, la1: 90, lo1: 0, dx: 1, dy: 1, u: new Float32Array(360 * 181).fill(u), v: new Float32Array(360 * 181).fill(v) });

describe('time helpers', () => {
  it('brackets a time between frames and holds at the ends', () => {
    expect(bracketTime([0, 10, 20, 30], 15)).toEqual([1, 2, 0.5]);
    expect(bracketTime([0, 10, 20, 30], -5)).toEqual([0, 1, 0]);
    expect(bracketTime([0, 10, 20, 30], 99)).toEqual([2, 3, 1]);
  });
  it('formats how long ago and how far from now', () => {
    expect(ago(40 * MIN)).toBe('−40MIN');
    expect(ago(80 * MIN)).toBe('−1H 20MIN');
    expect(relative(1000, 0)).toBe('NOW');
    expect(relative(30 * HOUR, 0)).toBe('+1D 6H');
    expect(relative(-18 * HOUR, 0)).toBe('−18H');
  });
  it('marks half hours and days', () => {
    const t0 = new Date(2026, 11, 7, 10, 5).getTime();
    expect(halfHours(t0, t0 + 2 * HOUR)).toHaveLength(4);
    const marks = dayMarks(t0, t0 + 3 * 24 * HOUR);
    expect(marks.length).toBeGreaterThanOrEqual(3);
  });
});

describe('wind field', () => {
  it('interpolates, wraps the antimeridian, and stops at the poles', () => {
    expect(sampleWind(field, 45, 45)).toEqual([5, 5]);
    expect(sampleWind(field, -45, 0)[0]).toBeCloseTo(15);
    expect(sampleWind(field, 0, 95)).toBeNull();
  });
  it('blends two frames in tenths into m/s, reusing arrays', () => {
    const calm = { ...field, u: field.u.map(() => 0), v: field.v.map(() => 0) };
    const half = blendWind(calm, field, 0.5);
    expect(half.u[3]).toBeCloseTo(1.5);
    expect(blendWind(field, field, 1, half).u).toBe(half.u);
  });
  it('describes the wind the meteorological way', () => {
    const north = describeWind([0, -5]); // blowing toward the south = from the north
    expect(north.point).toBe('N');
    expect(north.speed).toBe(5);
    expect(describeWind([5, 0]).point).toBe('W');
    expect(bandOf(30)).toBe(7);
    expect(bandOf(0)).toBe(0);
  });
});

describe('wind streamlines', () => {
  it('bakes curves that run with a uniform westerly', () => {
    const lines = bakeWindStreamlines(uniform(10, 0), { count: 400 });
    expect(lines.paths).toBeGreaterThan(50);
    expect(lines.vertices.length).toBeGreaterThanOrEqual(lines.count * WIND_STRIDE);
    // Along each curve, mercator x increases (eastward wind) while `along` rises.
    let checked = 0;
    for (let i = 1; i < lines.count; i++) {
      const a = (i - 1) * WIND_STRIDE, b = i * WIND_STRIDE;
      if (lines.vertices[b + 2] <= lines.vertices[a + 2]) continue; // next curve
      const dx = lines.vertices[b] - lines.vertices[a];
      if (Math.abs(dx) < 0.5) { expect(dx).toBeGreaterThan(0); checked++; }
    }
    expect(checked).toBeGreaterThan(100);
  });
  it('draws nothing in still air and keeps its curves when baked again', () => {
    expect(bakeWindStreamlines(uniform(0, 0), { count: 400 }).paths).toBe(0);
    const bake = createWindBaker();
    const a = bake(uniform(8, 3), { kind: 'globe', count: 400, level: 0 });
    const b = bake(uniform(8, 3), { kind: 'globe', count: 400, level: 0 });
    expect(b.paths).toBe(a.paths);
  });
  it('box and level helpers', () => {
    expect(boundsContain([-180, -90, 180, 90], [170, 0, 190, 10])).toBe(true);
    expect(boundsContain([0, 0, 10, 10], [5, 5, 15, 6])).toBe(false);
    expect(padBounds([0, 0, 10, 10], 0.1)).toEqual([-1, -1, 11, 11]);
    expect(windLevel(2)).toBe(0);
    expect(windLevel(6)).toBe(2);
    expect(windHeightFade(cameraHeight(3, 35, 900))).toBe(1);
    expect(windHeightFade(cameraHeight(14, 35, 900))).toBe(0);
  });
  it('draws a world copy for each repeat of the flat map in view', () => {
    expect(worldCopies(-170, 170)).toEqual([0]);
    expect(worldCopies(150, 220)).toEqual([0, 1]);
    expect(worldCopies(-250, -100)).toEqual([-1, 0]);
  });
});

describe('rain radar', () => {
  const index = {
    rainviewer: { host: 'https://tilecache.rainviewer.com', frames: [{ time: 1, path: '/v2/radar/abc' }] },
    jma: { tiles: 'https://www.jma.go.jp/bosai/jmatile/data/nowc/{basetime}/none/{validtime}/surf/hrpns/{z}/{x}/{y}.png', frames: [{ time: 2, basetime: '20261206232000', validtime: '20261206232000' }] },
  };
  it('builds tile templates for both sources', () => {
    expect(rainViewerTileUrl('https://h', '/v2/radar/abc', true)).toBe('https://h/v2/radar/abc/512/{z}/{x}/{y}/2/1_1.png');
    expect(framesOf(index, 'rainviewer', false)[0].tiles).toMatch(/\/512\/\{z\}\/\{x\}\/\{y\}\/2\/1_0\.png$/);
    expect(framesOf(index, 'jma')[0].tiles).toBe('https://www.jma.go.jp/bosai/jmatile/data/nowc/20261206232000/none/20261206232000/surf/hrpns/{z}/{x}/{y}.png');
    expect(jmaTileUrl('{basetime}/{validtime}', { basetime: 'a', validtime: 'b' })).toBe('a/b');
    expect(framesOf(null, 'jma')).toEqual([]);
  });
  it('keeps to the tile budget: never more than two frames loading', () => {
    const times = [0, 10, 20, 30, 40, 50];
    const none = new Set();
    const playing = framesToShow({ times, i0: 1, i1: 2, w: 0.5, playing: true, busy: false, loaded: none });
    expect(playing.size).toBe(MAX_LOADING);
    const warm = framesToShow({ times, i0: 1, i1: 2, w: 0.5, playing: true, busy: false, loaded: new Set([10, 20]) });
    expect([...warm]).toEqual([10, 20, 30, 40]);
    expect([...framesToShow({ times, i0: 1, i1: 2, w: 0.5, playing: true, busy: true, loaded: none })]).toEqual([50]);
    expect([...framesToShow({ times, i0: 1, i1: 2, w: 0, playing: false, busy: false, loaded: none, painted: new Set([0]) })]).toEqual([10, 0]);
  });
  it('crossfades between the frames either side of the slider', () => {
    const ops = frameOpacities({ times: [0, 10, 20], i0: 0, i1: 1, w: 0.25, loaded: new Set([0, 10]), opacity: 0.8 });
    expect(ops.get(0)).toBeCloseTo(0.6);
    expect(ops.get(10)).toBeCloseTo(0.2);
    expect(ops.get(20)).toBe(0);
    expect(frameOpacities({ times: [0, 10], i0: 0, i1: 1, w: 0.5, loaded: new Set(), opacity: 1 })).toBeNull();
  });
  it('reads a radar pixel back to its scale', () => {
    expect(classify([0, 0, 0, 0])).toBe('none');
    expect(classify([255, 238, 0, 255]).value).toBe('35');
    expect(classify([0x0, 0x41, 0xff, 255], 'jma')).toMatchObject({ value: '20', unit: 'mm/h' });
    const t = tileAt(139.7, 35.68, 4);
    expect([t.tx, t.ty]).toEqual([14, 6]);
  });
});

describe('live clouds', () => {
  it('tile maths and frame times', () => {
    const [minx, , maxx] = tileBbox(0, 0, 0);
    expect(maxx - minx).toBeCloseTo(2 * 20037508.342789244);
    expect(frameTime(Date.UTC(2026, 11, 7, 10, 15))).toBe('2026-12-07T09:00:00Z');
    expect(frameTime(Date.UTC(2026, 11, 7, 10, 25))).toBe('2026-12-07T10:00:00Z');
    expect(isCloudTile({ z: 3, x: 1, y: 1, time: '2026-12-07T10:00:00Z' })).toBe(true);
    expect(isCloudTile({ z: 9, x: 1, y: 1, time: '2026-12-07T10:00:00Z' })).toBe(false);
    expect(tileUrl('ir', { z: 1, x: 0, y: 0, time: '2026-12-07T10:00:00Z' })).toMatch(/global_longwave_imagery_mosaic.*TIME=2026-12-07T10%3A00%3A00Z/);
  });
  it('matches histograms monotonically', () => {
    const tile = new Uint32Array(256); const ref = new Uint32Array(256);
    for (let v = 0; v < 100; v++) { tile[v] = 10; ref[v + 100] = 10; }
    const lut = matchLut(tile, ref);
    expect(lut[0]).toBeGreaterThanOrEqual(99);
    expect(lut[99]).toBeLessThanOrEqual(200);
    for (let v = 1; v < 100; v++) expect(lut[v]).toBeGreaterThanOrEqual(lut[v - 1]);
    expect(matchLut(new Uint32Array(256), ref)).toBeNull();
  });
  it('renders cold IR as opaque cloud and warm IR as clear sky', () => {
    const ir = new Uint8ClampedArray(PADDED * PADDED * 4);
    for (let k = 0; k < ir.length; k += 4) {
      const j = Math.floor(k / 4 / PADDED);
      const v = j < PADDED / 2 ? 230 : TROPICAL_CLEAR;
      ir[k] = ir[k + 1] = ir[k + 2] = v; ir[k + 3] = 255;
    }
    const { rgba } = renderClouds({ ir, vis: null, z: 4, x: 8, y: 7, time: Date.UTC(2026, 11, 7, 0) });
    const alphaAt = (j, i) => rgba[(j * PADDED + i) * 4 + 3];
    expect(alphaAt(20, 100)).toBeGreaterThan(200);
    expect(alphaAt(PADDED - 20, 100)).toBe(0);
  });
  it('keys Himawari grey to cloud alpha', () => {
    const px = Uint8ClampedArray.from([0, 0, 0, 255, 80, 80, 80, 255, 230, 230, 230, 255]);
    keyHimawari(px);
    expect(px[3]).toBe(0);
    expect(px[7]).toBe(0);
    expect(px[11]).toBe(255);
  });
  it('builds sources for the protocol and parses them back', () => {
    const g = cloudSourceSpec('gmgsi', { time: '2026-12-07T10:00:00Z' });
    expect(g.maxzoom).toBe(6);
    const url = g.tiles[0].replace('{z}', 3).replace('{x}', 4).replace('{y}', 2);
    expect(parseCloudUrl(url)).toEqual({ kind: 'gmgsi', z: 3, x: 4, y: 2, time: '2026-12-07T10:00:00Z' });
    const h = cloudSourceSpec('himawari', {
      tiles: 'https://www.jma.go.jp/bosai/himawari/data/satimg/{basetime}/fd/{validtime}/B13/TBB/{z}/{x}/{y}.jpg',
      basetime: '20261206232000', validtime: '20261206232000', minzoom: 3, maxzoom: 5,
    });
    const hu = h.tiles[0].replace('{z}', 4).replace('{x}', 14).replace('{y}', 6);
    expect(parseCloudUrl(hu)).toEqual({ kind: 'himawari', url: 'https://www.jma.go.jp/bosai/himawari/data/satimg/20261206232000/fd/20261206232000/B13/TBB/4/14/6.jpg' });
    expect(parseCloudUrl('worldclouds://evil')).toBeNull();
    expect(cloudOpacityExpression(1)).toEqual(['interpolate', ['linear'], ['zoom'], 6, 1, 8.5, 0.4, 11, 0]);
  });
});

