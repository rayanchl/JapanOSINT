import { describe, it, expect } from 'vitest';
import { normalizeCamera, STREAM_LAYERS, CAMERA_LAYERS } from './normalize.js';
import { parseNested } from '../../components/map/popups/WorldLinkPopups.jsx';

const pt = (properties, coords = [-118.24, 34.05]) => ({ type: 'Feature', geometry: { type: 'Point', coordinates: coords }, properties });

describe('live-tv channels on the camera wall', () => {
  it('is a stream layer, not a camera layer (map previews stay cameras only)', () => {
    expect(STREAM_LAYERS).toContain('live-tv');
    expect(STREAM_LAYERS).toContain('liveTv');
    expect(CAMERA_LAYERS).not.toContain('live-tv');
  });
  it('plays the stream the record carries, with its website as the fallback link', () => {
    const c = normalizeCamera(pt({ id: '00sReplay.us', name: '00s Replay', country: 'US', source: 'iptv-org',
      stream_url: 'https://jmp2.uk/plu-62ba.m3u8', stream_type: 'hls',
      external_url: 'https://pluto.tv/live-tv/00s-replay/details', streams: '[{"url":"x"}]' }), 'live-tv');
    expect(c).toMatchObject({ id: 'w:00sReplay.us', name: '00s Replay', country: 'US', source: 'iptv-org',
      stream_type: 'hls', stream_url: 'https://jmp2.uk/plu-62ba.m3u8',
      external_url: 'https://pluto.tv/live-tv/00s-replay/details', lng: -118.24, lat: 34.05, layerType: 'live-tv',
      needsDetails: false });
  });
  it('accepts the client key and drops an unknown stream_type rather than guessing', () => {
    const c = normalizeCamera(pt({ id: 'x', name: 'X', stream_url: 'https://a/b.mpd', stream_type: 'dash' }), 'liveTv');
    expect(c.stream_type).toBeUndefined();
    expect(c.stream_url).toBe('https://a/b.mpd');
  });
  it('has no position for an unplaced channel', () => {
    expect(normalizeCamera({ type: 'Feature', geometry: null, properties: { id: 'x' } }, 'live-tv')).toBeNull();
  });
});

describe('parseNested (MapLibre stringifies nested properties)', () => {
  it('parses arrays and objects back and leaves scalars alone', () => {
    expect(parseNested('[{"url":"u"}]')).toEqual([{ url: 'u' }]);
    expect(parseNested('{"a":1}')).toEqual({ a: 1 });
    expect(parseNested([1])).toEqual([1]);
    expect(parseNested('plain')).toBeNull();
    expect(parseNested('[not json')).toBeNull();
    expect(parseNested(null)).toBeNull();
  });
});
