import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';
import { api } from '../client.js';

const json = (body, status = 200) => new Response(JSON.stringify(body), { status, headers: { 'content-type': 'application/json' } });
const busy = (status = 429) => json({ error: status === 503 ? 'server_busy' : 'too_many_requests_in_flight', retry_after_sec: 1 }, status);
const outcome = (p) => p.then((v) => ({ v }), (e) => ({ e }));

beforeEach(() => { vi.useFakeTimers(); vi.stubGlobal('fetch', vi.fn()); });
afterEach(() => { vi.useRealTimers(); vi.unstubAllGlobals(); });

describe('a refusal because the server has no free worker', () => {
  it('is asked again for a GET', async () => {
    fetch.mockImplementationOnce(async () => busy(429)).mockImplementationOnce(async () => busy(503)).mockImplementation(async () => json({ ok: 1 }));
    const p = outcome(api.get('/api/x'));
    await vi.runAllTimersAsync();
    expect((await p).v).toEqual({ ok: 1 });
    expect(fetch).toHaveBeenCalledTimes(3);
  });
  it('becomes the error after a bounded number of tries', async () => {
    fetch.mockImplementation(async () => busy());
    const p = outcome(api.get('/api/x'));
    await vi.runAllTimersAsync();
    expect((await p).e.status).toBe(429);
    expect(fetch).toHaveBeenCalledTimes(4);
  });
  it('is final for a write, for retryBusy: false and for a rate limit', async () => {
    fetch.mockImplementation(async () => busy());
    expect((await outcome(api.post('/api/x', {}))).e.status).toBe(429);
    expect((await outcome(api.get('/api/x', { retryBusy: false }))).e.status).toBe(429);
    fetch.mockImplementation(async () => json({ error: 'too_many_requests', retry_after_sec: 9 }, 429));
    expect((await outcome(api.get('/api/x'))).e.status).toBe(429);
    expect(fetch).toHaveBeenCalledTimes(3);
  });
  it('stops waiting when the caller aborts', async () => {
    fetch.mockImplementation(async () => busy());
    const c = new AbortController();
    const p = outcome(api.get('/api/x', { signal: c.signal }));
    await vi.advanceTimersByTimeAsync(10);
    c.abort();
    expect((await p).e.name).toBe('AbortError');
    expect(fetch).toHaveBeenCalledTimes(1);
  });
});
