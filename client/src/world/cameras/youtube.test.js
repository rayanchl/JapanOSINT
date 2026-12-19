import { describe, it, expect } from 'vitest';
import { isYouTubeUrl, parseYouTubeUrl, liveStreamChannelPage, youtubeEmbedUrl, toNoCookieEmbed } from './youtube.js';

describe('youtube', () => {
  it('compares the host, not the string', () => {
    expect(isYouTubeUrl('https://www.youtube.com/watch?v=abcdefghijk')).toBe(true);
    expect(isYouTubeUrl('https://youtube.com.evil.example/x')).toBe(false);
    expect(isYouTubeUrl('not a url')).toBe(false);
  });
  it('reads a specific video out of every link shape', () => {
    for (const u of ['https://youtu.be/abcdefghijk', 'https://www.youtube.com/watch?v=abcdefghijk',
      'https://www.youtube.com/embed/abcdefghijk', 'https://www.youtube.com/live/abcdefghijk']) {
      expect(parseYouTubeUrl(u)).toEqual({ kind: 'video', videoId: 'abcdefghijk' });
    }
  });
  it('separates a channel that happens to be live', () => {
    expect(parseYouTubeUrl('https://www.youtube.com/@somecam/live')).toEqual({ kind: 'live-channel' });
  });
  it('rejects ids that are not ids', () => {
    expect(parseYouTubeUrl('https://youtu.be/short')).toBeNull();
  });
  it('builds a muted autoplaying nocookie embed', () => {
    const u = new URL(youtubeEmbedUrl('abcdefghijk'));
    expect(u.hostname).toBe('www.youtube-nocookie.com');
    expect(u.searchParams.get('mute')).toBe('1');
    expect(u.searchParams.get('autoplay')).toBe('1');
  });
  it('turns a live_stream player into the channel live page', () => {
    const ch = 'UC' + 'a'.repeat(22);
    expect(liveStreamChannelPage(`https://www.youtube.com/embed/live_stream?channel=${ch}`))
      .toBe(`https://www.youtube.com/channel/${ch}/live`);
    expect(liveStreamChannelPage('https://www.youtube.com/embed/abcdefghijk')).toBeNull();
  });
  it('rewrites video links to nocookie and leaves others alone', () => {
    expect(toNoCookieEmbed('https://www.youtube.com/embed/abcdefghijk')).toContain('youtube-nocookie.com/embed/abcdefghijk');
    expect(toNoCookieEmbed('https://www.river.go.jp/x')).toBe('https://www.river.go.jp/x');
  });
});
