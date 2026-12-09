/**
 * OSIRIS — Live Clouds worker: fetches satellite imagery and draws cloud tiles
 * off the main thread, so a world's worth of tiles never stalls the map.
 *
 * Messages in:  { type: 'tile', id, tile: { kind: 'gmgsi' | 'himawari', z, x, y, time, url? } }
 *               { type: 'cancel', id }
 * Messages out: { id, png: ArrayBuffer } or { id, error }; nothing for a cancelled tile.
 *
 * Ported from OSIRIS src/lib/live-clouds.worker.ts (MIT). Deviation: OSIRIS
 * hands the lit RGBA plus a cloud-top height field to a 3D mesh layer; on
 * MapLibre 4 the lit, alpha-keyed RGBA (margin cropped off) is encoded as a
 * PNG and served to an ordinary raster source through addProtocol.
 */
import {
  PAD, PADDED, REF_HEIGHT, REF_WIDTH, TILE,
  applyLut, clearSky, isCloudTile, keyHimawari, matchLut, referenceFootprint, referenceHistogram, referenceUrl,
  renderClouds, tileClearSky, tileDaylight, tileHistogram, tileUrl,
} from './liveClouds.js';

const jobs = new Map();

async function pixels(url, signal) {
  const response = await fetch(url, { signal, credentials: 'omit' });
  if (!response.ok) {
    const err = new Error(`HTTP ${response.status}`);
    err.status = response.status;
    throw err;
  }
  const bitmap = await createImageBitmap(await response.blob());
  const canvas = new OffscreenCanvas(bitmap.width, bitmap.height);
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  ctx.drawImage(bitmap, 0, 0);
  bitmap.close();
  return { rgba: ctx.getImageData(0, 0, canvas.width, canvas.height).data, width: canvas.width, height: canvas.height };
}

/** A tile's pixels, refused unless NOAA sent the size asked for: anything else is an error page, not imagery. */
async function tilePixels(url, signal) {
  const { rgba } = await pixels(url, signal);
  if (rgba.length !== PADDED * PADDED * 4) throw new Error('Tile came back the wrong size');
  return rgba;
}

/** Each band's world reference for a frame, fetched once and shared by every tile of it. */
const references = new Map();
function reference(band, time) {
  const key = `${band}@${time}`;
  let ref = references.get(key);
  if (!ref) {
    for (const old of references.keys()) if (!old.endsWith(`@${time}`)) references.delete(old);
    ref = pixels(referenceUrl(band, time)).then(({ rgba }) => {
      if (rgba.length !== REF_WIDTH * REF_HEIGHT * 4) throw new Error('Reference came back the wrong size');
      const grey = new Uint8Array(REF_WIDTH * REF_HEIGHT);
      for (let i = 0; i < grey.length; i++) grey[i] = rgba[i * 4];
      return grey;
    }).catch(() => {
      // Tiles still draw, unmatched, and the next one asks again.
      references.delete(key);
      return null;
    });
    references.set(key, ref);
  }
  return ref;
}

let sky = null;
function clearSkyFor(time, ref) {
  if (sky?.time !== time) sky = { time, grid: clearSky(ref) };
  return sky.grid;
}

function match(rgba, ref, tile) {
  if (!ref) return;
  const lut = matchLut(tileHistogram(rgba), referenceHistogram(ref, referenceFootprint(tile.z, tile.x, tile.y)));
  if (lut) applyLut(rgba, lut);
}

async function encode(rgba, size, offset = 0, stride = size) {
  const out = new Uint8ClampedArray(size * size * 4);
  for (let j = 0; j < size; j++) {
    const from = ((j + offset) * stride + offset) * 4;
    out.set(rgba.subarray(from, from + size * 4), j * size * 4);
  }
  const canvas = new OffscreenCanvas(size, size);
  canvas.getContext('2d').putImageData(new ImageData(out, size, size), 0, 0);
  const blob = await canvas.convertToBlob({ type: 'image/png' });
  return blob.arrayBuffer();
}

async function drawGmgsi(tile, signal) {
  if (!isCloudTile(tile)) throw new Error('Invalid clouds tile');
  const time = Date.parse(tile.time);
  const daylit = tileDaylight(tile.z, tile.x, tile.y, time) > 0;
  const [ir, vis, refIr, refVis] = await Promise.all([
    tilePixels(tileUrl('ir', tile), signal),
    daylit ? tilePixels(tileUrl('vis', tile), signal) : null,
    reference('ir', tile.time),
    daylit ? reference('vis', tile.time) : null,
  ]);
  match(ir, refIr, tile);
  if (vis) match(vis, refVis, tile);
  const clear = refIr ? tileClearSky(tile.z, tile.x, tile.y, clearSkyFor(tile.time, refIr)) : undefined;
  const { rgba } = renderClouds({ ir, clear, vis, z: tile.z, x: tile.x, y: tile.y, time });
  return encode(rgba, TILE, PAD, PADDED);
}

const HIMAWARI_URL = /^https:\/\/www\.jma\.go\.jp\/bosai\/himawari\/data\/satimg\/\d{14}\/fd\/\d{14}\/B13\/TBB\/\d+\/\d+\/\d+\.jpg$/;

async function drawHimawari(tile, signal) {
  if (!HIMAWARI_URL.test(tile.url || '')) throw new Error('Invalid Himawari tile');
  const { rgba, width, height } = await pixels(tile.url, signal);
  if (width !== height) throw new Error('Himawari tile not square');
  keyHimawari(rgba);
  return encode(rgba, width);
}

self.onmessage = async ({ data }) => {
  if (data.type === 'cancel') {
    jobs.get(data.id)?.abort();
    jobs.delete(data.id);
    return;
  }
  const controller = new AbortController();
  jobs.set(data.id, controller);
  try {
    const png = data.tile.kind === 'himawari'
      ? await drawHimawari(data.tile, controller.signal)
      : await drawGmgsi(data.tile, controller.signal);
    if (!controller.signal.aborted) self.postMessage({ id: data.id, png }, [png]);
  } catch (error) {
    if (!controller.signal.aborted) self.postMessage({ id: data.id, error: String(error?.message || error), status: error?.status });
  } finally {
    jobs.delete(data.id);
  }
};
