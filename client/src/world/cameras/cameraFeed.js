/**
 * OSIRIS — how the camera viewer decides what to show
 *
 * Some cameras arrive with nothing but a link to somebody else's page. A few
 * of those pages we know how to open up, so the feed can play in place
 * instead of sending the operator off-platform. This module holds that
 * decision, kept out of the component so the logic that runs is the logic
 * under test.
 *
 * Ported from OSIRIS src/lib/camera-feed.ts (MIT). The SkylineWebcams branch
 * is dropped: JapanOSINT routes those pages to its server snapshot pipeline,
 * so only YouTube links are resolved here (via /api/world/cameras/resolve).
 */

import { isYouTubeUrl, parseYouTubeUrl, youtubeEmbedUrl, YOUTUBE_ID } from './youtube.js';

export const RESOLVE_ENDPOINT = '/api/world/cameras/resolve';

/** True when the only thing we hold for a camera is a link to somebody else's page. */
export function isHostedOffPlatform(camera) {
  return Boolean(camera?.external_url && !camera.feed_url && !camera.stream_url);
}

/** An embed URL we can produce without asking anyone (a link naming a specific video). */
export function localEmbed(camera) {
  if (!isHostedOffPlatform(camera)) return null;
  const target = parseYouTubeUrl(camera.external_url);
  return target?.kind === 'video' ? youtubeEmbedUrl(target.videoId) : null;
}

/** True when the link needs a lookup before it can be played: a YouTube channel's live URL. */
export function needsResolution(camera) {
  if (!isHostedOffPlatform(camera)) return false;
  if (localEmbed(camera)) return false;
  const url = camera.external_url;
  return isYouTubeUrl(url) && parseYouTubeUrl(url)?.kind === 'live-channel';
}

/**
 * Reads whatever the resolver answered into { embed, offline, kind }.
 * Tolerant of shape: { embedUrl }, { videoId }, { url } naming a video, with
 * `embeddable: false` or kind 'offline'/'missing' meaning no inline play.
 * Anything unreadable is { embed: null, offline: false } — fall back to the link.
 */
export function readResolution(d) {
  if (!d || typeof d !== 'object') return { embed: null, offline: false, kind: undefined };
  const kind = typeof d.kind === 'string' ? d.kind : undefined;
  const offline = kind === 'offline' || kind === 'missing';
  if (d.embeddable === false || offline) return { embed: null, offline, kind };
  let embed = null;
  const id = typeof d.videoId === 'string' ? d.videoId : typeof d.video_id === 'string' ? d.video_id : null;
  if (id && YOUTUBE_ID.test(id)) embed = youtubeEmbedUrl(id);
  else {
    for (const k of ['embedUrl', 'embed_url', 'url']) {
      const t = typeof d[k] === 'string' ? parseYouTubeUrl(d[k]) : null;
      if (t?.kind === 'video') { embed = youtubeEmbedUrl(t.videoId); break; }
    }
  }
  return { embed, offline: false, kind };
}

/**
 * Which state the viewer paints for a camera.
 *   'resolving' — looking for a direct feed.
 *   'offline'   — the source says the camera is off air, or its page is gone.
 *   'external'  — no direct feed, but the page is live: offer the link.
 *   'inline'    — play it here.
 */
export function offPlatformView({ hostedOffPlatform, resolving, resolvedEmbed, offline }) {
  if (resolvedEmbed) return 'inline';
  if (hostedOffPlatform) {
    if (resolving) return 'resolving';
    return offline ? 'offline' : 'external';
  }
  return offline ? 'offline' : 'inline';
}
