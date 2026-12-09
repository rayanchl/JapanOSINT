/**
 * Camera details for the slim 'cameras' map layer.
 *
 * The layer's features carry only { id, camera_type } and a position (see
 * server/src/world/cameras/details.js); stream links, thumbnails, city and
 * source come from GET /api/world/cameras/details?ids=… for the few cameras
 * the previews or the wall actually show. Results are cached for the session;
 * concurrent asks for the same ids share one request.
 */

import apiUrl from '../../utils/apiUrl.js';

const ENDPOINT = '/api/world/cameras/details';
const BATCH = 200;

const cache = new Map(); // id -> full properties
const pending = new Map(); // id -> Promise<void>
const missing = new Set(); // ids the server did not know (don't ask again)

/** True when a feature's properties are the slim map shape (details not inline). */
export function isSlimCamera(props) {
  // An engine row (GET /api/layers/:id/geojson) always carries its intel uid
  // and its whole record, so it is never slim.
  return !!props && props.uid == null && props.id != null && props.name == null && props.title == null
    && props.feed_url == null && props.stream_url == null && props.external_url == null && props.url == null;
}

/** Cached full properties for this id, or undefined. */
export function cachedDetails(id) {
  return id == null ? undefined : cache.get(String(id));
}

async function fetchBatch(ids, fetchImpl) {
  const res = await fetchImpl(apiUrl(`${ENDPOINT}?ids=${ids.map(encodeURIComponent).join(',')}`));
  if (!res.ok) throw new Error(`camera details HTTP ${res.status}`);
  const body = await res.json();
  const got = body?.cameras || {};
  for (const id of ids) {
    if (got[id]) cache.set(id, got[id]);
    else missing.add(id);
  }
}

/**
 * Make sure details for these ids are cached. Resolves to true when anything
 * new arrived (callers re-render then). Never rejects.
 */
export async function ensureDetails(ids, { fetchImpl = fetch } = {}) {
  const want = [...new Set((ids || []).map(String))].filter((id) => !cache.has(id) && !missing.has(id));
  const waitOn = [];
  const toFetch = [];
  for (const id of want) {
    if (pending.has(id)) waitOn.push(pending.get(id));
    else toFetch.push(id);
  }
  for (let i = 0; i < toFetch.length; i += BATCH) {
    const chunk = toFetch.slice(i, i + BATCH);
    const p = fetchBatch(chunk, fetchImpl)
      .catch(() => { /* transient: a later call may retry */ })
      .finally(() => { for (const id of chunk) pending.delete(id); });
    for (const id of chunk) pending.set(id, p);
    waitOn.push(p);
  }
  if (!waitOn.length) return false;
  await Promise.all(waitOn);
  return want.some((id) => cache.has(id));
}

/** For tests. */
export function _resetDetails() {
  cache.clear();
  pending.clear();
  missing.clear();
}
