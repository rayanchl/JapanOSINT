/**
 * Cloud raster source specs (pure, for the Live Clouds feature). GMGSI tiles
 * and Himawari tiles go through the worldclouds:// protocol (cloudsProtocol.js),
 * which draws them in a worker.
 */
import { CLOUDS_ATTRIBUTION, CLOUDS_MAX_ZOOM } from './liveClouds.js';

export const CLOUDS_PROTOCOL = 'worldclouds';
export const HIMAWARI_ATTRIBUTION = 'Clouds: <a href="https://www.jma.go.jp/bosai/map.html#contents=himawari" target="_blank" rel="noopener">気象庁 ひまわり9号</a>';

/** Opacity by zoom, as OSIRIS's cloudOpacity: whole from space, gone by street level. */
export function cloudOpacityExpression(opacity) {
  return ['interpolate', ['linear'], ['zoom'], 6, opacity, 8.5, opacity * 0.4, 11, 0];
}

/** The raster source spec for the chosen cloud imagery at one frame. */
export function cloudSourceSpec(kind, frame) {
  if (kind === 'himawari') {
    const url = frame.tiles.replace('{basetime}', frame.basetime).replace('{validtime}', frame.validtime);
    return {
      type: 'raster', tileSize: 256, minzoom: frame.minzoom ?? 3, maxzoom: frame.maxzoom ?? 5,
      attribution: HIMAWARI_ATTRIBUTION,
      tiles: [`${CLOUDS_PROTOCOL}://himawari?u=${url}`],
    };
  }
  return {
    type: 'raster', tileSize: 256, maxzoom: CLOUDS_MAX_ZOOM, attribution: CLOUDS_ATTRIBUTION,
    tiles: [`${CLOUDS_PROTOCOL}://gmgsi/{z}/{x}/{y}?t=${encodeURIComponent(frame.time)}`],
  };
}


/** Parse a worldclouds:// URL into a worker tile request; null if malformed. */
export function parseCloudUrl(url) {
  const m = /^worldclouds:\/\/gmgsi\/(\d+)\/(\d+)\/(\d+)\?t=([^&]+)$/.exec(url);
  if (m) return { kind: 'gmgsi', z: +m[1], x: +m[2], y: +m[3], time: decodeURIComponent(m[4]) };
  const h = /^worldclouds:\/\/himawari\?u=(.+)$/.exec(url);
  if (h) return { kind: 'himawari', url: decodeURIComponent(h[1]) };
  return null;
}
