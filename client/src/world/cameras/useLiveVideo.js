/**
 * Resolving YouTube links that name a channel rather than a video.
 *
 * Ported from OSIRIS src/lib/use-live-video.ts and the resolve effect of
 * src/components/CameraViewer.tsx (MIT); endpoint moved to
 * /api/world/cameras/resolve.
 *
 * Both hooks key their answer by the URL asked about, so a reply that arrives
 * late for a previous camera is simply not read.
 */
import { useEffect, useState } from 'react';
import { liveStreamChannelPage } from './youtube.js';
import { RESOLVE_ENDPOINT, readResolution } from './cameraFeed.js';
import apiUrl from '../../utils/apiUrl.js';

function resolveUrl(url) {
  return fetch(apiUrl(`${RESOLVE_ENDPOINT}?url=${encodeURIComponent(url)}`))
    .then((r) => (r.ok ? r.json() : null))
    .then(readResolution);
}

/**
 * The embed URL a `/embed/live_stream?channel=…` player should show instead.
 * undefined while pending, null when no lookup is needed or it failed (play
 * the link as given), else the nocookie embed of the current broadcast.
 */
export function useLiveStreamEmbed(url) {
  const page = url ? liveStreamChannelPage(url) : null;
  const [answer, setAnswer] = useState(null);

  useEffect(() => {
    if (!page) return undefined;
    let live = true;
    resolveUrl(page)
      .then((r) => { if (live) setAnswer({ page, embed: r.embed }); })
      .catch(() => { if (live) setAnswer({ page, embed: null }); });
    return () => { live = false; };
  }, [page]);

  if (!page) return null;
  return answer?.page === page ? answer.embed : undefined;
}

/**
 * Resolution of an off-platform link (`key`, or null for none).
 * Returns { resolving, embed, offline, kind }.
 */
export function useResolvedLink(key) {
  const [resolution, setResolution] = useState(null);

  useEffect(() => {
    if (!key) return undefined;
    let live = true;
    resolveUrl(key)
      .then((r) => { if (live) setResolution({ key, ...r }); })
      // A resolver failure is not a broken camera — it falls back to the link.
      .catch(() => { if (live) setResolution({ key, embed: null, offline: false }); });
    return () => { live = false; };
  }, [key]);

  const mine = resolution && resolution.key === key ? resolution : null;
  return {
    resolving: Boolean(key) && !mine,
    embed: mine?.embed ?? null,
    offline: Boolean(mine?.offline),
    kind: mine?.kind,
  };
}
