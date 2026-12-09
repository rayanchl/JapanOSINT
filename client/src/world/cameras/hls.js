/**
 * HLS playback without hls.js: this client does not bundle it, so an HLS
 * camera plays only where the browser has a native HLS player (Safari, iOS,
 * some Android). Elsewhere callers show the camera's link instead of a
 * picture they cannot draw.
 */
export function canPlayHlsNatively(video) {
  try {
    return !!video?.canPlayType && video.canPlayType('application/vnd.apple.mpegurl') !== '';
  } catch {
    return false;
  }
}
