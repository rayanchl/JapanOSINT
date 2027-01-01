/**
 * One camera shape for the previews and the wall, whichever layer the camera
 * came from.
 *
 *   { id, name, city, country, source, region, lng, lat,
 *     feed_url?, stream_url?, stream_type?, external_url?, layerType }
 *
 * stream_type: 'jpg' | 'still' | 'mjpeg' | 'hls' | 'mp4' | 'iframe'.
 *
 * Two inputs:
 *   - a world-catalogue camera (fused into 'cameras'), already in the OSIRIS camera
 *     shape (id, name, city, country, source, region, feed_url, stream_url,
 *     stream_type, external_url).
 *   - 'cameras' — the Japan camera-discovery layer (server/src/utils/
 *     cameraStore.js rowToFeature): camera_uid, name, camera_type, url,
 *     thumbnail_url, discovery_channel, operator, country, location... Mapped
 *     with the same rules the Japan MapPopup CameraDetail uses (YouTube →
 *     embed, iframe-friendly hosts → iframe, thumbnails/image URLs → stills,
 *     embed-blocked aggregators → the engine's camera proxy by camera_uid).
 *
 * Feature properties read back from MapLibre (queryRenderedFeatures) have
 * nested values stringified; only scalar fields are read here.
 *
 * JapanOSINT original (no OSIRIS counterpart); the OSIRIS camera record
 * shape it targets is MIT (see server/src/world/OSIRIS-LICENSE.txt).
 */

import { parseYouTubeUrl, youtubeEmbedUrl, liveStreamChannelPage, isYouTubeUrl } from './youtube.js';
import { isSlimCamera, cachedDetails } from './details.js';
import { cameraIdForProperties } from '../../utils/cameraStills.js';

// The map's camera layers in this client: 'cameras' (GET /api/layers id
// 'cameras' — camera-discovery and every cat:cameras source, fused) and
// 'jp-cam-discovery' (core/layers.def). A world CCTV catalogue the engine adds
// is expected to fuse into 'cameras' (one layer per data type), not to arrive
// as a layer of its own.
export const CAMERA_LAYERS = ['cameras', 'jp-cam-discovery'];

// Layers that are not cameras but carry a playable stream in the same shape
// (stream_url / stream_type / external_url): 'live-tv' (core/layers.def, the
// iptv-org channels at their broadcaster's HQ; 'liveTv' is its client key). They open in the camera wall
// and its player; the map's camera-preview tiles stay cameras only.
export const STREAM_LAYERS = ['live-tv', 'liveTv'];

const STREAM_TYPES = new Set(['jpg', 'still', 'mjpeg', 'hls', 'mp4', 'iframe']);

/** Hosts whose live-cam pages can actually be iframed (mirrors MapPopup). */
const IFRAMEABLE_CAM_HOSTS = new Set([
  'river.go.jp', 'www.river.go.jp',
  'windy.com', 'www.windy.com',
  'livecam.asia', 'www.livecam.asia',
]);

/**
 * Embed-blocked hosts: their page cannot be iframed, so a camera from one is
 * shown through the engine's camera proxy (GET /api/data/cameras/proxy?
 * camera_uid=…, core/cameraproxy.c), which serves the record's own image URL
 * (thumbnail_url, snapshot_url, image, then url) when it is an image. Same
 * list as MapPopup's SNAPSHOT_CHANNELS, by host.
 */
const SNAPSHOT_HOSTS = new Set([
  'skylinewebcams.com', 'www.skylinewebcams.com', 'embed.skylinewebcams.com',
  'webcamtaxi.com', 'www.webcamtaxi.com',
  'geocam.ru', 'www.geocam.ru',
  'worldcams.tv', 'www.worldcams.tv',
  'webcamera24.com', 'www.webcamera24.com',
  'camstreamer.com', 'www.camstreamer.com',
  'earthcam.com', 'www.earthcam.com',
]);
const SNAPSHOT_CHANNELS = new Set([
  'skylinewebcams', 'earthcam', 'webcamtaxi', 'geocam', 'worldcams', 'webcamera24', 'camstreamer',
]);

const str = (v) => {
  if (v == null) return undefined;
  const s = String(v).trim();
  return s && s !== 'null' && s !== 'undefined' ? s : undefined;
};

function hostOf(url) {
  try { return new URL(url).hostname.toLowerCase(); } catch { return null; }
}

function isHttp(url) {
  try { return /^https?:$/.test(new URL(url, 'http://local/').protocol); } catch { return false; }
}

/** A record's URL when it is http(s) or a path on this server; anything else
 *  (`javascript:` above all) never reaches an href or an iframe src. */
const webUrl = (v) => { const s = str(v); return s && isHttp(s) ? s : undefined; };

export function isImageUrl(url) {
  if (!url) return false;
  return /\.(jpe?g|png|gif|bmp|webp)(\?.*)?$/i.test(url)
    || /snapshot|image\.cgi|\/camera\//i.test(url);
}

export function isMjpegUrl(url) {
  if (!url) return false;
  return /\.mjpe?g(\?.*)?$/i.test(url) || /mjpg\/video|video\.cgi|faststream|nphMotionJpeg|action=stream/i.test(url);
}

function coordsOf(feature) {
  const c = feature?.geometry?.coordinates;
  if (Array.isArray(c) && Number.isFinite(+c[0]) && Number.isFinite(+c[1])) return [+c[0], +c[1]];
  return [NaN, NaN];
}

/** A world-layer feature, already in the OSIRIS shape. */
function fromWorld(p, lng, lat) {
  const declared = str(p.stream_type)?.toLowerCase();
  const stream_type = declared && STREAM_TYPES.has(declared) ? declared : undefined;
  return {
    id: `w:${str(p.id) ?? `${lng.toFixed(5)},${lat.toFixed(5)}`}`,
    name: str(p.name) ?? str(p.title) ?? 'Camera',
    city: str(p.city),
    country: str(p.country),
    source: str(p.source),
    region: str(p.region),
    feed_url: webUrl(p.feed_url),
    stream_url: webUrl(p.stream_url),
    stream_type,
    external_url: webUrl(p.external_url),
  };
}

/** A Japan camera-discovery feature, mapped onto the same shape. */
function fromJapan(p, lng, lat) {
  const url = str(p.stream_url) ?? str(p.url) ?? str(p.link);
  const thumb = str(p.thumbnail_url) ?? str(p.thumbnail);
  const channel = str(p.discovery_channel);
  const base = {
    id: `jp:${str(p.camera_uid) ?? str(p.id) ?? `${lng.toFixed(5)},${lat.toFixed(5)}`}`,
    name: str(p.name) ?? str(p.station) ?? str(p.title) ?? 'Camera',
    city: str(p.city) ?? str(p.location) ?? str(p.prefecture),
    country: str(p.country) ?? 'JP',
    source: channel ?? str(p.operator) ?? str(p.camera_type) ?? str(p.source),
    region: str(p.region) ?? 'Japan',
    external_url: url && isHttp(url) ? url : undefined,
  };

  if (url && isYouTubeUrl(url)) {
    const t = parseYouTubeUrl(url);
    if (t?.kind === 'video') return { ...base, stream_type: 'iframe', stream_url: youtubeEmbedUrl(t.videoId) };
    if (liveStreamChannelPage(url)) return { ...base, stream_type: 'iframe', stream_url: url };
    // Channel /live link: the viewer resolves it; a thumbnail still previews.
    return thumb ? { ...base, stream_type: 'jpg', feed_url: thumb } : base;
  }
  if (url && /\.m3u8(\?.*)?$/i.test(url)) return { ...base, stream_type: 'hls', stream_url: url };
  if (url && /\.mp4(\?.*)?$/i.test(url)) return { ...base, stream_type: 'mp4', stream_url: url };
  if (url && isMjpegUrl(url)) return { ...base, stream_type: 'mjpeg', stream_url: url };

  const host = url ? hostOf(url) : null;
  if (url && (channel === 'mlit_river' || (host && IFRAMEABLE_CAM_HOSTS.has(host)))) {
    // Page embeds: the wall iframes them; previews leave them as dots.
    return thumb ? { ...base, stream_type: 'iframe', stream_url: url, feed_url: thumb } : { ...base, stream_type: 'iframe', stream_url: url };
  }
  if (thumb) return { ...base, stream_type: 'jpg', feed_url: thumb };
  if (url && isImageUrl(url)) return { ...base, stream_type: 'jpg', feed_url: url };
  const uid = str(p.camera_uid);
  if (uid && ((host && SNAPSHOT_HOSTS.has(host)) || SNAPSHOT_CHANNELS.has(channel))) {
    return { ...base, stream_type: 'still', feed_url: `/api/data/cameras/proxy?camera_uid=${encodeURIComponent(uid)}` };
  }
  return base; // external link only
}

/**
 * The internal camera for a GeoJSON feature of `layerType`, or null if it is
 * not a camera layer or has no position.
 */
export function normalizeCamera(feature, layerType) {
  if (!feature) return null;
  if (STREAM_LAYERS.includes(layerType)) {
    const p = feature.properties || {};
    if (p.cluster || p.point_count) return null;
    const [lng, lat] = coordsOf(feature);
    if (!Number.isFinite(lng) || !Number.isFinite(lat)) return null;
    return { ...fromWorld(p, lng, lat), lng, lat, layerType, needsDetails: false };
  }
  if (!CAMERA_LAYERS.includes(layerType)) return null;
  let p = feature.properties || {};
  if (p.cluster || p.point_count) return null;
  // The 'cameras' layer is slim (id + camera_type): use cached details when
  // present; otherwise flag the camera so callers fetch them (details.js).
  let needsDetails = false;
  if (isSlimCamera(p)) {
    const full = cachedDetails(p.id);
    if (full) p = full;
    else needsDetails = true;
  }
  const [lng, lat] = coordsOf(feature);
  if (!Number.isFinite(lng) || !Number.isFinite(lat)) return null;
  // A world-catalogue row fused into 'cameras' carries the OSIRIS contract
  // (region / stream_type / feed_url); a camera-discovery row does not.
  const isWorldShaped = (p.region && p.region !== 'japan-discovery')
    || (!!p.stream_type && !p.camera_type);
  const cam = isWorldShaped ? fromWorld(p, lng, lat) : fromJapan(p, lng, lat);
  // The id the stills timeline (CameraStills, /api/cameras/:id/stills) knows it by.
  const stillsId = cameraIdForProperties(p);
  return { ...cam, lng, lat, layerType, needsDetails, detailsId: needsDetails ? String(p.id) : undefined, stillsId };
}
