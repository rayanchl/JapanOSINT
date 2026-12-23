import React, { useEffect, useState } from 'react';
import apiUrl from '../../utils/apiUrl.js';
import fetchImageObjectUrl from '../../utils/authedImage.js';
import { cx } from '../ui/kit.jsx';

/* ------------------------------------------------------------------------
 * A source's own icon, or nothing.
 *
 * The icon is fetched by OUR server (GET /api/search/icon?host=, core/
 * favicon.h), never by the browser from the host or from a third-party
 * favicon service: either would tell an outsider which sources a search
 * touched. The server answers 404 when the host has no icon; then, and on
 * any other refusal, nothing is drawn: no placeholder, no broken image.
 * ---------------------------------------------------------------------- */

/** A plain DNS name worth asking about (the server checks again). */
export function iconHost(name) {
  const h = String(name || '').trim().toLowerCase();
  if (!h || h.length > 253 || !/^[a-z0-9.-]+$/.test(h) || !h.includes('.')) return null;
  if (/^[0-9.]+$/.test(h) || h.startsWith('.') || h.endsWith('.') || h.includes('..')) return null;
  return h;
}

// One request per host per page load: host -> Promise<blob URL | null>.
// The blob URLs live as long as the page (a few dozen small icons).
const cache = new Map();

export function loadHostIcon(host) {
  if (!cache.has(host)) {
    cache.set(host, fetchImageObjectUrl(apiUrl(`/api/search/icon?host=${encodeURIComponent(host)}`))
      .catch(() => null));
  }
  return cache.get(host);
}

/** Test hook: forget every cached answer. */
export function resetHostIconCache() { cache.clear(); }

export default function HostIcon({ host, size = 12, className }) {
  const h = iconHost(host);
  const [shown, setShown] = useState({ for: null, url: null });
  useEffect(() => {
    if (!h) return undefined;
    let live = true;
    loadHostIcon(h).then((url) => { if (live && url) setShown({ for: h, url }); });
    return () => { live = false; };
  }, [h]);
  if (!h || shown.for !== h || !shown.url) return null;
  return (
    <img
      src={shown.url}
      alt=""
      aria-hidden="true"
      width={size}
      height={size}
      className={cx('flex-shrink-0 rounded-[2px] object-contain', className)}
      style={{ width: size, height: size }}
      onError={() => setShown({ for: null, url: null })}
    />
  );
}
