/**
 * An <img> that can show our own API's image routes.
 *
 * A browser image request never passes through window.fetch, so the session
 * interceptor (auth/session.js) cannot add the bearer token, and an <img
 * src="/api/…"> against a server that requires a session is a 401 drawn as a
 * broken picture. Same-API sources (the camera proxy,
 * /api/data/cameras/proxy?camera_uid=…) are therefore fetched with fetch()
 * through utils/authedImage.js and shown from a blob: URL; a refusal reaches
 * onError like any failed image. Third-party URLs are plain <img>s.
 */
import { useEffect, useState } from 'react';
import apiUrl from '../../utils/apiUrl.js';
import fetchImageObjectUrl from '../../utils/authedImage.js';

export const isApiImage = (src) => typeof src === 'string' && src.startsWith('/api/');

export default function AuthedImg({ src, onLoad, onError, ...rest }) {
  const api = isApiImage(src);
  const [blob, setBlob] = useState({ for: null, url: null });

  useEffect(() => {
    if (!api) return undefined;
    let cancelled = false;
    let made = null;
    fetchImageObjectUrl(apiUrl(src))
      .then((u) => {
        if (cancelled) { URL.revokeObjectURL(u); return; }
        made = u;
        setBlob({ for: src, url: u });
      })
      .catch(() => { if (!cancelled) onError?.(); });
    return () => {
      cancelled = true;
      if (made) URL.revokeObjectURL(made);
    };
  // onError is a callback prop; re-fetching when its identity changes would loop.
  // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [api, src]);

  if (!api) return <img src={src} onLoad={onLoad} onError={onError} {...rest} />;
  if (blob.for !== src || !blob.url) return null;
  return <img src={blob.url} onLoad={onLoad} onError={onError} {...rest} />;
}
