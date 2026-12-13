/**
 * OSIRIS — Live Clouds on the main thread: hands tile requests to the worker
 * (liveClouds.worker.js) and gets drawn cloud back.
 *
 * Ported from OSIRIS src/lib/live-clouds-client.ts (MIT). MapLibre 4.7
 * adaptation: the drawn tiles are served to plain raster sources through a
 * custom protocol, `worldclouds://gmgsi/{z}/{x}/{y}?t=<hourly ISO>` and
 * `worldclouds://himawari?u=<JMA tile URL>`, instead of OSIRIS's 3D mesh layer.
 */
import maplibregl from '../../utils/maplibre.js';

import { CLOUDS_PROTOCOL, parseCloudUrl } from './cloudSources.js';

export { CLOUDS_PROTOCOL };

let worker = null;
let nextId = 0;
const waiting = new Map();

/** A fully transparent 1×1 PNG, for tiles outside a satellite's view. */
const EMPTY_PNG = Uint8Array.from(atob('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg=='), (c) => c.charCodeAt(0)).buffer;

function getWorker() {
  if (worker) return worker;
  worker = new Worker(new URL('./liveClouds.worker.js', import.meta.url), { type: 'module' });
  worker.onmessage = ({ data }) => {
    const job = waiting.get(data.id);
    if (!job) return;
    waiting.delete(data.id);
    if (data.png) job.resolve(data.png);
    else job.reject(Object.assign(new Error(data.error || 'Clouds tile failed'), { status: data.status }));
  };
  worker.onerror = (event) => {
    for (const job of waiting.values()) job.reject(new Error(event.message || 'Clouds worker failed'));
    waiting.clear();
    worker = null;
  };
  return worker;
}

function requestTile(tile, signal) {
  if (signal.aborted) return Promise.reject(new Error('aborted'));
  const id = ++nextId;
  const target = getWorker();
  return new Promise((resolve, reject) => {
    waiting.set(id, { resolve, reject });
    signal.addEventListener('abort', () => {
      if (!waiting.delete(id)) return;
      target.postMessage({ type: 'cancel', id });
      reject(new Error('aborted'));
    }, { once: true });
    target.postMessage({ type: 'tile', id, tile });
  });
}

let registered = false;
export function registerCloudsProtocol() {
  if (registered) return;
  registered = true;
  maplibregl.addProtocol(CLOUDS_PROTOCOL, async (params, abortController) => {
    const tile = parseCloudUrl(params.url);
    if (!tile) throw new Error(`bad clouds url ${params.url}`);
    try {
      return { data: await requestTile(tile, abortController.signal) };
    } catch (err) {
      // Outside the satellite's disk / zoom range: an empty tile, not an error in the console.
      if (err.status === 404) return { data: EMPTY_PNG.slice(0) };
      throw err;
    }
  });
}
