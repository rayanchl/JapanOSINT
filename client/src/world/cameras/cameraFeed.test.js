import { describe, it, expect } from 'vitest';
import { isHostedOffPlatform, localEmbed, needsResolution, offPlatformView, readResolution } from './cameraFeed.js';

describe('cameraFeed', () => {
  it('knows a camera that is only a link', () => {
    expect(isHostedOffPlatform({ external_url: 'https://x' })).toBe(true);
    expect(isHostedOffPlatform({ external_url: 'https://x', feed_url: '/f' })).toBe(false);
  });
  it('embeds a video link without asking anyone', () => {
    const c = { external_url: 'https://youtu.be/abcdefghijk' };
    expect(localEmbed(c)).toContain('abcdefghijk');
    expect(needsResolution(c)).toBe(false);
  });
  it('resolves a channel live link', () => {
    expect(needsResolution({ external_url: 'https://www.youtube.com/@cam/live' })).toBe(true);
    expect(needsResolution({ external_url: 'https://example.com/cam' })).toBe(false);
  });
  it('reads resolver answers of several shapes, and failure as "play the link"', () => {
    expect(readResolution({ videoId: 'abcdefghijk' }).embed).toContain('abcdefghijk');
    expect(readResolution({ embeddable: true, embedUrl: 'https://www.youtube.com/embed/abcdefghijk' }).embed).toContain('nocookie');
    expect(readResolution({ videoId: 'bad id!' }).embed).toBeNull();
    expect(readResolution({ kind: 'offline' })).toEqual({ embed: null, offline: true, kind: 'offline' });
    expect(readResolution(null)).toEqual({ embed: null, offline: false, kind: undefined });
  });
  it('picks the view to paint', () => {
    expect(offPlatformView({ hostedOffPlatform: true, resolving: true, resolvedEmbed: null })).toBe('resolving');
    expect(offPlatformView({ hostedOffPlatform: true, resolving: false, resolvedEmbed: null })).toBe('external');
    expect(offPlatformView({ hostedOffPlatform: true, resolving: false, resolvedEmbed: 'e' })).toBe('inline');
    expect(offPlatformView({ hostedOffPlatform: false, resolving: false, resolvedEmbed: null, offline: true })).toBe('offline');
  });
});
