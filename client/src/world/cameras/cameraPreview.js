/**
 * OSIRIS — what a camera can show inside a map preview tile.
 *
 * The tiles started out as JPEG snapshots only, which left MP4-clip and HLS
 * webcams as bare dots at every zoom — reading as "no camera here" rather
 * than "this one needs a player". Both play in a <video>, so both get a tile.
 *
 * Kept out of the component so the rules are testable without a map.
 *
 * Ported from OSIRIS src/lib/camera-preview.ts (MIT). JapanOSINT additions:
 *   - 'still': a server-captured snapshot (cached server-side for 24 h), shown
 *     as an <img> but never cache-busted — re-requesting gains nothing.
 *   - 'iframe': YouTube videos only, via youtube-nocookie. OSIRIS leaves all
 *     embeds as dots; here they share the rationed "heavy" budget instead.
 */

import { parseYouTubeUrl, youtubeEmbedUrl } from './youtube.js';

/** Kinds that need a <video> rather than an <img>. */
export const VIDEO_KINDS = new Set(['mp4', 'hls']);

/**
 * Kinds expensive enough to ration: decoders, embedded players, and stills
 * that cost the server a headless-browser capture on first view.
 */
export const HEAVY_KINDS = new Set(['mp4', 'hls', 'iframe', 'still']);

/**
 * The URL a tile should render, and how — or null when the camera stays a
 * dot (a non-YouTube embed, or no usable URL for the kind it claims).
 */
export function previewMedia(cam) {
  if (!cam) return null;
  const declared = String(cam.stream_type ?? 'jpg').toLowerCase();
  const stream = typeof cam.stream_url === 'string' ? cam.stream_url.trim() : '';
  const feed = typeof cam.feed_url === 'string' ? cam.feed_url.trim() : '';

  if (declared === 'mp4' || declared === 'hls') {
    return stream ? { kind: declared, url: stream } : null;
  }

  if (declared === 'mjpeg') {
    /* A single response that never ends: an <img>, never cache-busted, or
       every refresh restarts the stream. */
    return stream ? { kind: 'mjpeg', url: stream } : null;
  }

  if (declared === 'jpg' || declared === 'still') {
    const url = feed || stream;
    return url ? { kind: declared, url } : null;
  }

  if (declared === 'iframe') {
    const t = stream ? parseYouTubeUrl(stream) : null;
    if (t?.kind === 'video') return { kind: 'iframe', url: youtubeEmbedUrl(t.videoId) };
    /* A page embed is too heavy for a postage stamp; its thumbnail is not. */
    return feed ? { kind: 'jpg', url: feed } : null;
  }

  return null;
}

/** Cache-buster: snapshot feeds are one URL that returns a new frame each time. */
export function freshen(url, now = Date.now()) {
  return url.includes('?') ? `${url}&_t=${now}` : `${url}?_t=${now}`;
}

/**
 * How often a tile should re-request, in ms — or 0 for kinds that keep
 * themselves current (HLS, MJPEG, iframe) or never change ('still').
 * MP4 clips loop and go stale, but re-pointing a <video> restarts playback,
 * so they refresh far less often than snapshots.
 */
export function refreshInterval(kind) {
  if (kind === 'jpg') return 15000;
  if (kind === 'mp4') return 60000;
  return 0;
}
