import { describe, it, expect, vi, beforeEach } from 'vitest';

const mock = vi.hoisted(() => {
  const state = { supported: true, instances: [] };
  class FakeHls {
    static isSupported() { return state.supported; }
    static Events = { ERROR: 'hlsError', MANIFEST_PARSED: 'hlsManifestParsed' };
    static ErrorTypes = { NETWORK_ERROR: 'networkError', MEDIA_ERROR: 'mediaError', OTHER_ERROR: 'otherError' };
    constructor() {
      this.handlers = {};
      this.loadSource = vi.fn();
      this.attachMedia = vi.fn();
      this.startLoad = vi.fn();
      this.recoverMediaError = vi.fn();
      this.destroy = vi.fn();
      state.instances.push(this);
    }
    on(ev, fn) { this.handlers[ev] = fn; }
    emit(ev, data) { this.handlers[ev]?.(ev, data); }
  }
  return { state, FakeHls };
});

vi.mock('hls.js', () => ({ default: mock.FakeHls }));

import { attachHls, canPlayHlsNatively, resetHlsLoaderForTests } from './hls.js';

function fakeVideo(nativeAnswer = '') {
  return {
    src: '',
    canPlayType: vi.fn(() => nativeAnswer),
    play: vi.fn(() => Promise.resolve()),
    removeAttribute: vi.fn(function (name) { if (name === 'src') this.src = ''; }),
    load: vi.fn(),
  };
}

const STREAM = 'https://example.test/live/index.m3u8';

beforeEach(() => {
  mock.state.supported = true;
  mock.state.instances.length = 0;
  resetHlsLoaderForTests();
});

describe('canPlayHlsNatively', () => {
  it('reads the browser answer for the HLS mime type', () => {
    expect(canPlayHlsNatively(fakeVideo('maybe'))).toBe(true);
    expect(canPlayHlsNatively(fakeVideo(''))).toBe(false);
    expect(canPlayHlsNatively(null)).toBe(false);
  });
});

describe('attachHls', () => {
  it('uses the native player when the browser has one and never loads hls.js', async () => {
    const video = fakeVideo('probably');
    const detach = attachHls(video, STREAM);
    expect(await detach.ready).toBe('native');
    expect(video.src).toBe(STREAM);
    expect(video.play).toHaveBeenCalled();
    expect(mock.state.instances).toHaveLength(0);
    detach();
    expect(video.removeAttribute).toHaveBeenCalledWith('src');
    expect(video.load).toHaveBeenCalled();
  });

  it('falls back to hls.js over MSE and destroys it on detach', async () => {
    const video = fakeVideo('');
    const detach = attachHls(video, STREAM);
    expect(await detach.ready).toBe('hlsjs');
    const [hls] = mock.state.instances;
    expect(hls.loadSource).toHaveBeenCalledWith(STREAM);
    expect(hls.attachMedia).toHaveBeenCalledWith(video);
    expect(video.src).toBe('');
    hls.emit('hlsManifestParsed', {});
    expect(video.play).toHaveBeenCalled();
    detach();
    expect(hls.destroy).toHaveBeenCalledTimes(1);
    detach();
    expect(hls.destroy).toHaveBeenCalledTimes(1);
  });

  it('reports a browser with neither native HLS nor MSE as unsupported', async () => {
    mock.state.supported = false;
    const onUnsupported = vi.fn();
    const onError = vi.fn();
    const video = fakeVideo('');
    const detach = attachHls(video, STREAM, { onUnsupported, onError });
    expect(await detach.ready).toBe('unsupported');
    expect(onUnsupported).toHaveBeenCalledTimes(1);
    expect(onError).not.toHaveBeenCalled();
    expect(mock.state.instances).toHaveLength(0);
    expect(video.src).toBe('');
  });

  it('creates nothing when detached while hls.js is still loading', async () => {
    const onUnsupported = vi.fn();
    const detach = attachHls(fakeVideo(''), STREAM, { onUnsupported });
    detach();
    expect(await detach.ready).toBe('cancelled');
    expect(mock.state.instances).toHaveLength(0);
    expect(onUnsupported).not.toHaveBeenCalled();
  });

  it('retries a fatal network error once, then gives up honestly', async () => {
    const onError = vi.fn();
    const detach = attachHls(fakeVideo(''), STREAM, { onError });
    await detach.ready;
    const [hls] = mock.state.instances;
    hls.emit('hlsError', { fatal: false, type: 'networkError' });
    expect(hls.startLoad).not.toHaveBeenCalled();
    hls.emit('hlsError', { fatal: true, type: 'networkError', details: 'manifestLoadError' });
    expect(hls.startLoad).toHaveBeenCalledTimes(1);
    expect(onError).not.toHaveBeenCalled();
    hls.emit('hlsError', { fatal: true, type: 'networkError', details: 'manifestLoadError' });
    expect(hls.startLoad).toHaveBeenCalledTimes(1);
    expect(hls.destroy).toHaveBeenCalledTimes(1);
    expect(onError).toHaveBeenCalledWith({ reason: 'network', details: 'manifestLoadError' });
    detach();
    expect(hls.destroy).toHaveBeenCalledTimes(1);
  });

  it('recovers a fatal media error once, and reports other fatal errors at once', async () => {
    const onError = vi.fn();
    const detach = attachHls(fakeVideo(''), STREAM, { onError });
    await detach.ready;
    const [hls] = mock.state.instances;
    hls.emit('hlsError', { fatal: true, type: 'mediaError', details: 'bufferStalledError' });
    expect(hls.recoverMediaError).toHaveBeenCalledTimes(1);
    expect(onError).not.toHaveBeenCalled();
    hls.emit('hlsError', { fatal: true, type: 'otherError', details: 'internalException' });
    expect(onError).toHaveBeenCalledWith({ reason: 'fatal', details: 'internalException' });
    expect(hls.destroy).toHaveBeenCalledTimes(1);
  });

  it('ignores errors arriving after detach', async () => {
    const onError = vi.fn();
    const detach = attachHls(fakeVideo(''), STREAM, { onError });
    await detach.ready;
    const [hls] = mock.state.instances;
    detach();
    hls.emit('hlsError', { fatal: true, type: 'otherError' });
    expect(onError).not.toHaveBeenCalled();
  });
});
