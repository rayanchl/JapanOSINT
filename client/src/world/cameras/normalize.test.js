import { describe, it, expect } from 'vitest';
import { normalizeCamera } from './normalize.js';

const pt = (properties, coords = [139.7, 35.6]) => ({ type: 'Feature', geometry: { type: 'Point', coordinates: coords }, properties });

describe('normalizeCamera', () => {
  it('passes a world camera through', () => {
    const c = normalizeCamera(pt({ id: 'a1', name: 'Bridge', city: 'Paris', country: 'FR', source: 'x', region: 'eu',
      feed_url: '/api/world/cameras/frame?id=a1', stream_type: 'jpg' }, [2.3, 48.8]), 'cameras');
    expect(c).toMatchObject({ id: 'w:a1', name: 'Bridge', city: 'Paris', country: 'FR', stream_type: 'jpg',
      feed_url: '/api/world/cameras/frame?id=a1', lng: 2.3, lat: 48.8, layerType: 'cameras' });
  });
  it('keeps only http(s) and same-origin URLs of a world camera', () => {
    const js = 'javascript:alert(1)';
    const bad = normalizeCamera(pt({ id: 1, name: 'x', region: 'eu', feed_url: js, stream_url: js, external_url: ` ${js}` }), 'live-tv');
    expect([bad.feed_url, bad.stream_url, bad.external_url]).toEqual([undefined, undefined, undefined]);
    const ok = normalizeCamera(pt({ id: 1, name: 'x', region: 'eu', feed_url: '/api/f?id=1', external_url: 'https://tv.example/' }), 'live-tv');
    expect([ok.feed_url, ok.external_url]).toEqual(['/api/f?id=1', 'https://tv.example/']);
  });
  it('drops an unknown stream_type and ignores other layers and clusters', () => {
    expect(normalizeCamera(pt({ id: 1, name: 'x', region: 'eu', stream_type: 'rtsp' }), 'cameras').stream_type).toBeUndefined();
    expect(normalizeCamera(pt({ id: 1 }), 'flights')).toBeNull();
    expect(normalizeCamera(pt({ cluster: true, point_count: 4 }), 'cameras')).toBeNull();
    expect(normalizeCamera({ properties: {} }, 'cameras')).toBeNull();
  });
  it('maps a Japan YouTube camera to a nocookie iframe', () => {
    const c = normalizeCamera(pt({ camera_uid: 'u1', name: 'Shibuya', url: 'https://www.youtube.com/watch?v=abcdefghijk', discovery_channel: 'youtube' }), 'cameras');
    expect(c).toMatchObject({ id: 'jp:u1', stream_type: 'iframe', country: 'JP', source: 'youtube' });
    expect(c.stream_url).toContain('youtube-nocookie.com/embed/abcdefghijk');
    expect(c.external_url).toBe('https://www.youtube.com/watch?v=abcdefghijk');
  });
  it('maps thumbnails, image URLs, MJPEG, HLS', () => {
    expect(normalizeCamera(pt({ camera_uid: 'u', url: 'https://op.jp/page', thumbnail_url: 'https://op.jp/t.jpg' }), 'cameras'))
      .toMatchObject({ stream_type: 'jpg', feed_url: 'https://op.jp/t.jpg' });
    expect(normalizeCamera(pt({ camera_uid: 'u', url: 'http://1.2.3.4/snapshot.jpg' }), 'cameras'))
      .toMatchObject({ stream_type: 'jpg', feed_url: 'http://1.2.3.4/snapshot.jpg' });
    expect(normalizeCamera(pt({ camera_uid: 'u', url: 'http://1.2.3.4/mjpg/video.mjpg', camera_type: 'insecam' }), 'cameras'))
      .toMatchObject({ stream_type: 'mjpeg', stream_url: 'http://1.2.3.4/mjpg/video.mjpg' });
    expect(normalizeCamera(pt({ camera_uid: 'u', url: 'https://cdn.jp/live/a.m3u8' }), 'cameras'))
      .toMatchObject({ stream_type: 'hls' });
  });
  it('routes embed-blocked aggregators through the engine camera proxy by uid', () => {
    const c = normalizeCamera(pt({ camera_uid: 'u', url: 'https://www.skylinewebcams.com/en/webcam/japan/x.html', discovery_channel: 'skylinewebcams' }), 'cameras');
    expect(c.stream_type).toBe('still');
    expect(c.feed_url).toBe('/api/data/cameras/proxy?camera_uid=u');
    // without a camera_uid there is nothing to ask the proxy for: a link only
    const n = normalizeCamera(pt({ url: 'https://www.skylinewebcams.com/en/webcam/japan/x.html', discovery_channel: 'skylinewebcams' }), 'cameras');
    expect(n.feed_url).toBeUndefined();
  });
  it('reads engine rows (title/link/uid) and carries the stills id', () => {
    const c = normalizeCamera(pt({ uid: 'camera-discovery|abc', title: 'Port cam', link: 'https://op.jp/t.jpg' }), 'jp-cam-discovery');
    expect(c).toMatchObject({ name: 'Port cam', stream_type: 'jpg', feed_url: 'https://op.jp/t.jpg', stillsId: 'camera-discovery|abc', needsDetails: false });
  });
  it('iframes river cameras and leaves unknown pages as links', () => {
    expect(normalizeCamera(pt({ camera_uid: 'r', url: 'https://www.river.go.jp/kawabou/x', discovery_channel: 'mlit_river' }), 'cameras'))
      .toMatchObject({ stream_type: 'iframe', stream_url: 'https://www.river.go.jp/kawabou/x' });
    const c = normalizeCamera(pt({ camera_uid: 'z', url: 'https://example.jp/cam-page' }), 'cameras');
    expect(c.stream_type).toBeUndefined();
    expect(c.feed_url).toBeUndefined();
    expect(c.external_url).toBe('https://example.jp/cam-page');
  });
});
