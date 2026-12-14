/**
 * OSIRIS — YouTube feed primitives
 *
 * A surprising number of public cameras are ultimately a YouTube livestream:
 * either directly, or wrapped in an operator's page. This module knows about
 * YouTube itself — ids, embed URLs, and the several shapes a link to a stream
 * can take.
 *
 * Ported from OSIRIS src/lib/youtube.ts (MIT). Client parts only: the HTML
 * id extractor lives server-side.
 */

/** YouTube video ids are exactly 11 characters of [A-Za-z0-9_-]. */
export const YOUTUBE_ID = /^[A-Za-z0-9_-]{11}$/;

const YOUTUBE_HOSTS = ['youtube.com', 'youtube-nocookie.com', 'youtu.be'];

/** Host comparison, not a substring test — this gates what gets fetched. */
export function isYouTubeUrl(url) {
  let host;
  try {
    host = new URL(url).hostname.toLowerCase();
  } catch {
    return false;
  }
  return YOUTUBE_HOSTS.some((h) => host === h || host.endsWith('.' + h));
}

/**
 * Classifies a YouTube link.
 *   { kind: 'video', videoId } — a specific stream, known without asking anyone.
 *   { kind: 'live-channel' }   — whatever the channel is broadcasting now.
 *
 * `/live/VIDEO_ID` is one specific broadcast, while `/@handle/live` is
 * whatever that channel happens to be showing.
 */
export function parseYouTubeUrl(url) {
  let u;
  try {
    u = new URL(url);
  } catch {
    return null;
  }
  if (!isYouTubeUrl(url)) return null;

  const host = u.hostname.toLowerCase();
  const segments = u.pathname.split('/').filter(Boolean);

  if (host === 'youtu.be' || host.endsWith('.youtu.be')) {
    const id = segments[0];
    return id && YOUTUBE_ID.test(id) ? { kind: 'video', videoId: id } : null;
  }

  const v = u.searchParams.get('v');
  if (v && YOUTUBE_ID.test(v)) return { kind: 'video', videoId: v };

  if (segments.length >= 2 && ['embed', 'v', 'live', 'shorts'].includes(segments[0])) {
    const id = segments[1];
    if (YOUTUBE_ID.test(id)) return { kind: 'video', videoId: id };
  }

  if (segments.length >= 2 && segments[segments.length - 1] === 'live') {
    return { kind: 'live-channel' };
  }

  return null;
}

/**
 * The channel live page behind a `/embed/live_stream?channel=UC…` player.
 * That player sometimes shows "This video is unavailable" while the stream
 * itself embeds fine; resolving through the channel page avoids that.
 */
export function liveStreamChannelPage(url) {
  let u;
  try {
    u = new URL(url);
  } catch {
    return null;
  }
  if (!isYouTubeUrl(url) || u.pathname !== '/embed/live_stream') return null;
  const channel = u.searchParams.get('channel');
  return channel && /^UC[A-Za-z0-9_-]{22}$/.test(channel)
    ? `https://www.youtube.com/channel/${channel}/live`
    : null;
}

/** Privacy-preserving host, muted autoplay so browsers allow it. */
export function youtubeEmbedUrl(videoId) {
  const params = new URLSearchParams({
    autoplay: '1',
    mute: '1',
    playsinline: '1',
    rel: '0',
    modestbranding: '1',
    iv_load_policy: '3',
  });
  return `https://www.youtube-nocookie.com/embed/${videoId}?${params.toString()}`;
}

/**
 * Any YouTube link that names a specific video, rewritten to the nocookie
 * embed. Anything else comes back unchanged.
 */
export function toNoCookieEmbed(url) {
  if (!url) return url;
  const t = parseYouTubeUrl(url);
  return t?.kind === 'video' ? youtubeEmbedUrl(t.videoId) : url;
}
