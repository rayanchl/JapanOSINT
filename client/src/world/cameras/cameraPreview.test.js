import { describe, it, expect } from 'vitest';
import { previewMedia, refreshInterval, freshen } from './cameraPreview.js';

describe('previewMedia', () => {
  it('treats a missing stream_type as a snapshot', () => {
    expect(previewMedia({ feed_url: 'https://x/cam.jpg' })).toEqual({ kind: 'jpg', url: 'https://x/cam.jpg' });
  });
  it('gives HLS, MP4 and MJPEG a tile off stream_url', () => {
    expect(previewMedia({ stream_type: 'hls', stream_url: 'https://x/a.m3u8' })).toEqual({ kind: 'hls', url: 'https://x/a.m3u8' });
    expect(previewMedia({ stream_type: 'mp4', stream_url: 'https://x/a.mp4' })).toEqual({ kind: 'mp4', url: 'https://x/a.mp4' });
    expect(previewMedia({ stream_type: 'mjpeg', stream_url: 'https://x/s' })).toEqual({ kind: 'mjpeg', url: 'https://x/s' });
  });
  it('plays YouTube iframes via nocookie, page embeds fall back to a thumbnail or a dot', () => {
    expect(previewMedia({ stream_type: 'iframe', stream_url: 'https://www.youtube.com/embed/abcdefghijk' }).url).toContain('youtube-nocookie.com');
    expect(previewMedia({ stream_type: 'iframe', stream_url: 'https://www.river.go.jp/x', feed_url: '/t.jpg' })).toEqual({ kind: 'jpg', url: '/t.jpg' });
    expect(previewMedia({ stream_type: 'iframe', stream_url: 'https://www.river.go.jp/x' })).toBeNull();
  });
  it('refuses a camera whose URL for its own kind is missing', () => {
    expect(previewMedia({ stream_type: 'mp4', feed_url: 'https://x/cam.jpg' })).toBeNull();
    expect(previewMedia({ stream_type: 'hls', stream_url: '   ' })).toBeNull();
    expect(previewMedia({ stream_type: 'rtsp', stream_url: 'rtsp://x' })).toBeNull();
    expect(previewMedia({})).toBeNull();
  });
  it('refreshes stills by kind', () => {
    expect(refreshInterval('jpg')).toBe(15000);
    expect(refreshInterval('mp4')).toBe(60000);
    expect(refreshInterval('hls')).toBe(0);
    expect(refreshInterval('still')).toBe(0);
    expect(freshen('/a?id=1', 5)).toBe('/a?id=1&_t=5');
    expect(freshen('/a.jpg', 5)).toBe('/a.jpg?_t=5');
  });
});
