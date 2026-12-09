/**
 * OSIRIS — the picture inside a camera viewer: one camera, whatever it is.
 *
 * JPEG snapshots re-requested with a cache-buster, server stills shown once,
 * MJPEG as an endless <img>, HLS where the browser plays it natively (this
 * client does not bundle hls.js; elsewhere an HLS camera says so and offers
 * its source page),
 * MP4 as a muted loop, and YouTube in a youtube-nocookie iframe. A camera that
 * is only a link to someone's page is resolved through
 * /api/world/cameras/resolve when it is a YouTube channel's live URL, and
 * otherwise offered as a link.
 *
 * Ported from OSIRIS src/components/CameraViewer.tsx (MIT), player logic only:
 * the panel chrome lives in features/cameraWall.jsx and the AI
 * Analyze / vision parts are not ported.
 */
import { useCallback, useEffect, useRef, useState } from 'react';
import { freshen } from './cameraPreview.js';
import { canPlayHlsNatively } from './hls.js';
import AuthedImg from './AuthedImg.jsx';
import { isHostedOffPlatform, localEmbed, needsResolution, offPlatformView } from './cameraFeed.js';
import { useLiveStreamEmbed, useResolvedLink } from './useLiveVideo.js';
import { toNoCookieEmbed } from './youtube.js';

/**
 * OPSEC for embeds (OSINTsaas AUDIT §5.5: a script-enabled, same-origin,
 * referrer-carrying iframe on a third-party page tells that page who is
 * looking). YouTube's nocookie player needs its origin to play and is not the
 * party under study; any other camera page gets scripts but no same-origin
 * and no referrer.
 */
function iframeOpsec(src) {
  let host = '';
  try { host = new URL(src).hostname; } catch { /* relative or bad: treat as third-party */ }
  if (host === 'www.youtube-nocookie.com' || host === 'youtube-nocookie.com') {
    return { referrerPolicy: 'strict-origin-when-cross-origin' };
  }
  return { referrerPolicy: 'no-referrer', sandbox: 'allow-scripts allow-popups' };
}

/** The full viewer refreshes snapshots faster than the map tiles. */
const VIEWER_JPG_REFRESH_MS = 5000;

function Overlay({ children }) {
  return (
    <div className="absolute inset-0 z-20 flex flex-col items-center justify-center bg-black/90 p-3 text-center">
      {children}
    </div>
  );
}

function Spinner({ label }) {
  return (
    <Overlay>
      <div className="mb-2 h-5 w-5 animate-spin rounded-full border-2 border-neon-cyan/40 border-t-transparent" />
      <span className="font-mono text-[10px] tracking-[0.2em] text-neon-cyan">{label}</span>
    </Overlay>
  );
}

function HlsVideo({ url, fitClass, onLoaded, onError, onUnsupported }) {
  const ref = useRef(null);
  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    if (!canPlayHlsNatively(el)) { onUnsupported(); return; }
    el.src = url;
    el.play().catch(() => {});
  }, [url, onUnsupported]);
  return (
    <video ref={ref} className={fitClass} autoPlay muted playsInline onLoadedData={onLoaded} onError={onError} />
  );
}

/**
 * camera: the normalised camera (see normalize.js).
 * fit: 'cover' | 'contain'.
 * refreshKey: bump to force a snapshot re-request.
 * onState: (state) => void, state ∈ 'loading' | 'live' | 'error' | 'external' | 'offline' | 'resolving'.
 */
export default function CameraPlayer({ camera, fit = 'cover', refreshKey = 0, onState }) {
  const [retry, setRetry] = useState(0);
  const hostedOffPlatform = isHostedOffPlatform(camera);
  const directEmbed = localEmbed(camera);
  const resolveKey = needsResolution(camera) ? camera.external_url : null;
  const resolved = useResolvedLink(resolveKey);
  const resolvedEmbed = directEmbed ?? resolved.embed;
  const view = offPlatformView({ hostedOffPlatform, resolving: resolved.resolving, resolvedEmbed, offline: resolved.offline });

  const declared = resolvedEmbed ? 'iframe' : (camera.stream_type || 'jpg');
  const rawIframe = resolvedEmbed || camera.stream_url;
  // A live_stream?channel= player is swapped for the channel's current video when the lookup succeeds.
  const liveEmbed = useLiveStreamEmbed(declared === 'iframe' && !resolvedEmbed ? camera.stream_url : null);
  const iframeSrc = declared === 'iframe' ? (liveEmbed || toNoCookieEmbed(rawIframe)) : null;
  const imageTarget = camera.feed_url || camera.stream_url;

  // Everything the picture's own state starts from: a change remounts the
  // body (fresh loading/error state) instead of resetting it in an effect.
  const resetKey = [camera.id, declared, view, imageTarget, retry].join('|');
  return (
    <PlayerBody
      key={resetKey}
      camera={camera} fit={fit} refreshKey={refreshKey} onState={onState}
      view={view} declared={declared} resolved={resolved} liveEmbed={liveEmbed} iframeSrc={iframeSrc}
      imageTarget={imageTarget} retry={retry} onRetry={() => setRetry((n) => n + 1)}
    />
  );
}

const isImageKind = (k) => k === 'jpg' || k === 'still';

function PlayerBody({ camera, fit, refreshKey, onState, view, declared, resolved, liveEmbed, iframeSrc, imageTarget, retry, onRetry }) {
  const inline = view === 'inline';
  const noImage = inline && isImageKind(declared) && !imageTarget;
  const [loading, setLoading] = useState(() => inline && !noImage && declared !== 'iframe' && declared !== 'mp4');
  const [error, setError] = useState(noImage);
  const [hlsUnsupported, setHlsUnsupported] = useState(false);
  const onHlsUnsupported = useCallback(() => { setLoading(false); setHlsUnsupported(true); }, []);
  // Snapshot URL: re-requested every VIEWER_JPG_REFRESH_MS and on the refresh
  // button (refreshKey), each with its own cache-buster; a 'still' never.
  const [stamp] = useState(() => Date.now());
  const [tick, setTick] = useState(0);
  const imageUrl = !imageTarget ? null
    : declared === 'jpg' ? freshen(imageTarget, `${stamp}.${tick}.${refreshKey}`) : imageTarget;

  const fitClass = `h-full w-full ${fit === 'contain' ? 'object-contain' : 'object-cover'}`;
  const onLoaded = useCallback(() => setLoading(false), []);
  const onError = useCallback(() => { setLoading(false); setError(true); }, []);

  useEffect(() => {
    if (declared !== 'jpg' || !imageTarget || !inline) return undefined;
    const iv = setInterval(() => setTick((n) => n + 1), VIEWER_JPG_REFRESH_MS);
    return () => clearInterval(iv);
  }, [declared, imageTarget, inline]);

  const state = view !== 'inline' ? view : error ? 'error' : hlsUnsupported ? 'external' : loading ? 'loading' : 'live';
  useEffect(() => { onState?.(state); }, [state, onState]);

  let body = null;
  if (view === 'resolving') {
    body = <Spinner label="LOCATING LIVE FEED" />;
  } else if (view === 'offline') {
    body = (
      <Overlay>
        <p className="font-mono text-[11px] uppercase tracking-widest text-osint-text">
          {resolved.kind === 'missing' ? 'Camera withdrawn' : 'Camera offline'}
        </p>
        <p className="mt-1 font-mono text-[9px] uppercase text-osint-muted">
          {resolved.kind === 'missing' ? 'No longer published at source' : 'The operator has this feed off air'}
        </p>
      </Overlay>
    );
  } else if (view === 'external') {
    body = (
      <Overlay>
        <p className="font-mono text-[11px] uppercase tracking-widest text-neon-cyan">Hosted off-platform</p>
        <p className="mt-1 font-mono text-[9px] uppercase text-osint-muted">This feed plays on the operator&apos;s page</p>
        <a
          href={camera.external_url}
          target="_blank"
          rel="noopener noreferrer"
          className="mt-3 rounded border border-osint-border px-3 py-1.5 font-mono text-[10px] font-bold tracking-widest text-neon-cyan hover:bg-neon-cyan/10"
        >
          OPEN SOURCE PAGE
        </a>
      </Overlay>
    );
  } else if (error) {
    body = (
      <Overlay>
        <span className="mb-1 block font-mono text-[10px] tracking-widest text-neon-red">FEED UNAVAILABLE</span>
        <span className="font-mono text-[9px] text-osint-muted">Camera may be offline or restricted</span>
        <button
          type="button"
          onClick={onRetry}
          className="mt-2 rounded border border-neon-purple/40 px-3 py-1 font-mono text-[9px] tracking-wider text-neon-purple hover:bg-neon-purple/10"
        >
          RETRY
        </button>
      </Overlay>
    );
  } else if (declared === 'hls' && camera.stream_url && hlsUnsupported) {
    body = (
      <Overlay>
        <p className="font-mono text-[11px] uppercase tracking-widest text-neon-cyan">HLS stream</p>
        <p className="mt-1 font-mono text-[9px] uppercase text-osint-muted">This browser has no native HLS player (Safari does)</p>
        {(camera.external_url || camera.stream_url) && (
          <a
            href={camera.external_url || camera.stream_url}
            target="_blank"
            rel="noopener noreferrer"
            className="mt-3 rounded border border-osint-border px-3 py-1.5 font-mono text-[10px] font-bold tracking-widest text-neon-cyan hover:bg-neon-cyan/10"
          >
            OPEN STREAM
          </a>
        )}
      </Overlay>
    );
  } else if (declared === 'hls' && camera.stream_url) {
    body = <HlsVideo onUnsupported={onHlsUnsupported} key={`${camera.id}:${retry}`} url={camera.stream_url} fitClass={fitClass} onLoaded={onLoaded} onError={onError} />;
  } else if (declared === 'mjpeg' && camera.stream_url) {
    body = <img key={retry} src={camera.stream_url} alt={camera.name} className={fitClass} onLoad={onLoaded} onError={onError} draggable={false} />;
  } else if (declared === 'mp4' && camera.stream_url) {
    body = <video key={retry} src={camera.stream_url} className={fitClass} autoPlay muted playsInline loop onError={onError} />;
  } else if (declared === 'iframe' && iframeSrc) {
    body = liveEmbed === undefined
      ? <Spinner label="LOCATING LIVE FEED" />
      : (
        <iframe
          key={retry}
          src={iframeSrc}
          title={camera.name}
          className="h-full w-full border-0"
          allow="autoplay; encrypted-media; fullscreen; picture-in-picture"
          allowFullScreen
          {...iframeOpsec(iframeSrc)}
        />
      );
  } else if (imageUrl) {
    body = <AuthedImg src={imageUrl} alt={camera.name} className={fitClass} onLoad={onLoaded} onError={onError} draggable={false} />;
  }

  return (
    <div className="relative h-full w-full overflow-hidden bg-black">
      {body}
      {state === 'loading' && view === 'inline' && !(declared === 'iframe') && <Spinner label="LINKING FEED" />}
      {state === 'live' && (
        <div className="pointer-events-none absolute left-2 top-2 z-10 flex items-center gap-1.5 bg-black/75 px-1.5 py-0.5">
          <span className="h-1.5 w-1.5 animate-pulse rounded-full bg-neon-red" />
          <span className="font-mono text-[8px] tracking-[0.2em] text-white/80">
            {declared === 'still' ? 'SNAPSHOT' : declared === 'jpg' ? 'LIVE STILLS' : 'LIVE'}
          </span>
        </div>
      )}
    </div>
  );
}
