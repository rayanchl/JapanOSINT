/**
 * HLS playback: the browser's own player where it has one (Safari, iOS,
 * some Android), otherwise hls.js over Media Source Extensions. hls.js is
 * imported dynamically, so it lives in its own chunk and is fetched only the
 * first time an HLS stream is shown on a browser without native HLS.
 *
 * Where neither exists the caller is told so (onUnsupported) and shows the
 * stream's link; a stream that fails is reported (onError), never papered
 * over with a picture that is not playing.
 */
export function canPlayHlsNatively(video) {
  try {
    return !!video?.canPlayType && video.canPlayType('application/vnd.apple.mpegurl') !== '';
  } catch {
    return false;
  }
}

/** Loads hls.js on first use; one shared import for every player. */
let hlsModule = null;
function loadHls() {
  if (!hlsModule) {
    hlsModule = import('hls.js').then((m) => m.default ?? m).catch((err) => {
      hlsModule = null; // a failed chunk fetch may succeed on the next attempt
      throw err;
    });
  }
  return hlsModule;
}

/** Test hook: forget the cached module so each test sees its own mock. */
export function resetHlsLoaderForTests() {
  hlsModule = null;
}

function tryPlay(video) {
  try {
    const p = video.play?.();
    if (p && typeof p.catch === 'function') p.catch(() => { /* autoplay refused: the frame still shows */ });
  } catch { /* no play() (old engine or test DOM) */ }
}

/**
 * Plays an HLS url in a <video>.
 *
 * opts.onError(info)   the stream failed and will not recover; info is
 *                      { reason, details? } (reason: 'network' | 'media' |
 *                      'fatal' | 'load').
 * opts.onUnsupported() this browser has neither native HLS nor MSE.
 *
 * Returns detach(): stops playback and frees the hls.js instance. It is safe
 * to call while hls.js is still being fetched (the late instance is never
 * created). detach.ready resolves to the path taken: 'native' | 'hlsjs' |
 * 'unsupported' | 'failed' | 'cancelled'.
 */
export function attachHls(video, url, { onError, onUnsupported } = {}) {
  let cancelled = false;
  let hls = null;
  let native = false;

  const detach = () => {
    if (cancelled) return;
    cancelled = true;
    if (hls) {
      try { hls.destroy(); } catch { /* already torn down */ }
      hls = null;
    }
    if (native) {
      try {
        video.removeAttribute('src');
        video.load();
      } catch { /* element already gone */ }
    }
  };

  if (!video || !url) {
    detach.ready = Promise.resolve('cancelled');
    return detach;
  }

  if (canPlayHlsNatively(video)) {
    native = true;
    video.src = url;
    tryPlay(video);
    detach.ready = Promise.resolve('native');
    return detach;
  }

  detach.ready = loadHls().then(
    (Hls) => {
      if (cancelled) return 'cancelled';
      if (!Hls?.isSupported?.()) {
        onUnsupported?.();
        return 'unsupported';
      }
      const instance = new Hls();
      hls = instance;
      let networkRetried = false;
      let mediaRetried = false;
      instance.on(Hls.Events.ERROR, (_event, data) => {
        if (cancelled || hls !== instance || !data?.fatal) return;
        if (data.type === Hls.ErrorTypes.NETWORK_ERROR && !networkRetried) {
          networkRetried = true;
          instance.startLoad();
          return;
        }
        if (data.type === Hls.ErrorTypes.MEDIA_ERROR && !mediaRetried) {
          mediaRetried = true;
          instance.recoverMediaError();
          return;
        }
        try { instance.destroy(); } catch { /* already torn down */ }
        hls = null;
        const reason = data.type === Hls.ErrorTypes.NETWORK_ERROR ? 'network'
          : data.type === Hls.ErrorTypes.MEDIA_ERROR ? 'media' : 'fatal';
        onError?.({ reason, details: data.details });
      });
      instance.on(Hls.Events.MANIFEST_PARSED, () => {
        if (!cancelled && hls === instance) tryPlay(video);
      });
      instance.loadSource(url);
      instance.attachMedia(video);
      return 'hlsjs';
    },
    (err) => {
      if (cancelled) return 'cancelled';
      onError?.({ reason: 'load', details: String(err?.message || err) });
      return 'failed';
    },
  );
  return detach;
}
