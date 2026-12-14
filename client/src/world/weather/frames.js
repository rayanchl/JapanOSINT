/**
 * Frame indexes for the Rain and Clouds boxes, read straight from each
 * provider by the browser. RainViewer's weather-maps.json and JMA's bosai
 * targetTimes lists all answer `Access-Control-Allow-Origin: *` (checked
 * 2026-12-09), as do their tiles, so no engine route stands between the map
 * and them; the engine is not asked for something it would only relay.
 *
 *  - RainViewer public radar mosaic: the last two hours, a frame every ten
 *    minutes. Ported from OSIRIS src/app/api/rain/route.ts (MIT).
 *  - JMA 高解像度降水ナウキャスト (hrpns): 5-minute frames over Japan, thinned to
 *    ten minutes over the last two hours to match RainViewer and halve tile load.
 *  - JMA Himawari-9 full-disk B13 (10.4 µm IR) brightness-temperature tiles.
 *
 * A failed upstream is reported as such (an `errors` entry / a rejection);
 * nothing here invents a frame. A brief TTL cache keeps several boxes (and a
 * re-mount) from asking twice; when a refresh fails the last good list is kept
 * and marked `stale: true`.
 */

const MIN = 60_000;
const RAIN_TTL_MS = 2 * MIN;
const HIMAWARI_TTL_MS = 5 * MIN;
const RAINVIEWER_PATH = /^\/v2\/radar\/[0-9a-z]+$/i;
const JMA_STAMP = /^\d{14}$/;

export const RAINVIEWER_URL = 'https://api.rainviewer.com/public/weather-maps.json';
export const JMA_NOWC_URL = 'https://www.jma.go.jp/bosai/jmatile/data/nowc/targetTimes_N1.json';
export const JMA_HIMAWARI_URL = 'https://www.jma.go.jp/bosai/himawari/data/satimg/targetTimes_fd.json';
export const JMA_NOWC_TILES = 'https://www.jma.go.jp/bosai/jmatile/data/nowc/{basetime}/none/{validtime}/surf/hrpns/{z}/{x}/{y}.png';
export const HIMAWARI_TILES = 'https://www.jma.go.jp/bosai/himawari/data/satimg/{basetime}/fd/{validtime}/B13/TBB/{z}/{x}/{y}.jpg';

async function getJson(url, fetchImpl) {
  // credentials: 'omit' — a third-party host gets no cookie of ours.
  const res = await fetchImpl(url, { credentials: 'omit', headers: { Accept: 'application/json' } });
  if (!res.ok) throw new Error(`${new URL(url).host} HTTP ${res.status}`);
  return res.json();
}

/** "20261206232000" (UTC) -> ms. */
export function jmaStampToMs(stamp) {
  if (!JMA_STAMP.test(String(stamp))) return NaN;
  const s = String(stamp);
  return Date.UTC(+s.slice(0, 4), +s.slice(4, 6) - 1, +s.slice(6, 8), +s.slice(8, 10), +s.slice(10, 12), +s.slice(12, 14));
}

/** RainViewer's weather-maps.json -> { host, frames: [{ time, path }] }, oldest first. */
export function parseRainViewer(maps) {
  const host = typeof maps?.host === 'string' && maps.host.startsWith('https://') ? maps.host : null;
  const frames = (Array.isArray(maps?.radar?.past) ? maps.radar.past : [])
    .filter((f) => Number.isFinite(f?.time) && typeof f?.path === 'string' && RAINVIEWER_PATH.test(f.path))
    .map((f) => ({ time: f.time * 1000, path: f.path }))
    .sort((a, b) => a.time - b.time);
  if (!host || !frames.length) throw new Error('RainViewer: no radar frames');
  return { host, frames };
}

/**
 * JMA nowcast targetTimes_N1.json -> frames of the last `spanMin` minutes on a
 * `stepMin` grid, oldest first: [{ time, basetime, validtime }].
 */
export function parseJmaNowcast(list, { spanMin = 120, stepMin = 10, element = 'hrpns' } = {}) {
  const frames = (Array.isArray(list) ? list : [])
    .filter((f) => JMA_STAMP.test(f?.basetime) && JMA_STAMP.test(f?.validtime) && f.basetime === f.validtime
      && (!Array.isArray(f.elements) || f.elements.includes(element)))
    .map((f) => ({ time: jmaStampToMs(f.validtime), basetime: f.basetime, validtime: f.validtime }))
    .filter((f) => Number.isFinite(f.time))
    .sort((a, b) => a.time - b.time);
  if (!frames.length) throw new Error('JMA nowcast: no frames');
  const newestT = frames.at(-1).time;
  return frames.filter((f) => (f.time >= newestT - spanMin * MIN && Math.round(f.time / MIN) % stepMin === 0)
    || f.time === newestT);
}

/** JMA Himawari targetTimes_fd.json -> the last `spanMin` minutes of frames, oldest first. */
export function parseHimawari(list, { spanMin = 180 } = {}) {
  const frames = (Array.isArray(list) ? list : [])
    .filter((f) => JMA_STAMP.test(f?.basetime) && JMA_STAMP.test(f?.validtime))
    .map((f) => ({ time: jmaStampToMs(f.validtime), basetime: f.basetime, validtime: f.validtime }))
    .filter((f) => Number.isFinite(f.time))
    .sort((a, b) => a.time - b.time);
  if (!frames.length) throw new Error('Himawari: no frames');
  const newestT = frames.at(-1).time;
  return frames.filter((f) => f.time >= newestT - spanMin * MIN);
}

/** A tiny TTL cache that keeps serving the last good value (marked stale) when the upstream fails. */
function cached(ttlMs, load) {
  let entry = null; // { at, value }
  let pending = null;
  const get = async (fetchImpl = (...a) => fetch(...a)) => {
    if (entry && Date.now() - entry.at < ttlMs) return entry.value;
    pending ??= load(fetchImpl)
      .then((value) => { entry = { at: Date.now(), value }; return value; })
      .catch((err) => {
        if (entry) return { ...entry.value, stale: true };
        throw err;
      })
      .finally(() => { pending = null; });
    return pending;
  };
  get.reset = () => { entry = null; pending = null; };
  return get;
}

export const rainViewerFrames = cached(RAIN_TTL_MS, async (f) => parseRainViewer(await getJson(RAINVIEWER_URL, f)));
export const jmaNowcastFrames = cached(RAIN_TTL_MS, async (f) => ({
  tiles: JMA_NOWC_TILES,
  frames: parseJmaNowcast(await getJson(JMA_NOWC_URL, f)),
}));
export const himawariFrames = cached(HIMAWARI_TTL_MS, async (f) => ({
  tiles: HIMAWARI_TILES,
  minzoom: 3,
  maxzoom: 5,
  frames: parseHimawari(await getJson(JMA_HIMAWARI_URL, f)),
}));

/**
 * Both radar sources at once: { rainviewer, jma, errors }. Either may be null
 * with its error; rejects only when both failed (the box then says so).
 */
export async function rainIndex(fetchImpl) {
  const [rv, jma] = await Promise.allSettled([rainViewerFrames(fetchImpl), jmaNowcastFrames(fetchImpl)]);
  const body = {
    rainviewer: rv.status === 'fulfilled' ? rv.value : null,
    jma: jma.status === 'fulfilled' ? jma.value : null,
    errors: {
      ...(rv.status === 'rejected' ? { rainviewer: String(rv.reason?.message || rv.reason) } : {}),
      ...(jma.status === 'rejected' ? { jma: String(jma.reason?.message || jma.reason) } : {}),
    },
  };
  if (!body.rainviewer && !body.jma) {
    const e = new Error('Rain radar unavailable');
    e.body = body;
    throw e;
  }
  return body;
}
