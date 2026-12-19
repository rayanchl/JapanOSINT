import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';

// The server refuses a request it will not queue (HTTP 429 per user, 503 for
// the whole pool) with `retry_after_sec`. The map page starts its layer data
// fetches beside GET /api/layers, so the catalogue is the one that gets
// refused; that refusal is "ask again", not "the catalogue was not obtained".
vi.mock('../../api/client.js', async () => {
  const actual = await vi.importActual('../../api/client.js');
  return { ...actual, api: { get: vi.fn() } };
});

import { api, ApiError } from '../../api/client.js';
import { loadServerLayers, _resetLayerCatalogForTests } from '../useLayerCatalog.js';

const busy = (status = 429) => new ApiError(status, 'you already have 4 long-running requests in flight', {
  error: 'too_many_requests_in_flight', retry_after_sec: 1,
});

describe('loadServerLayers when the server is busy', () => {
  beforeEach(() => { vi.useFakeTimers(); api.get.mockReset(); _resetLayerCatalogForTests(); sessionStorage.clear(); });
  afterEach(() => { vi.useRealTimers(); });

  it('asks again after a 429 and returns the catalogue', async () => {
    api.get.mockRejectedValueOnce(busy(429)).mockRejectedValueOnce(busy(503))
      .mockResolvedValueOnce([{ id: 'a' }]);
    const p = loadServerLayers({ force: true });
    await vi.runAllTimersAsync();
    expect(await p).toEqual([{ id: 'a' }]);
    expect(api.get).toHaveBeenCalledTimes(3);
  });

  it('does not retry a failure that is not a busy refusal', async () => {
    api.get.mockRejectedValueOnce(new ApiError(500, 'server_error', { error: 'server_error' }));
    const p = loadServerLayers({ force: true });
    await vi.runAllTimersAsync();
    expect(await p).toBeNull();
    expect(api.get).toHaveBeenCalledTimes(1);
  });

  it('gives up, and says so, when the server stays busy', async () => {
    api.get.mockRejectedValue(busy(429));
    const p = loadServerLayers({ force: true });
    await vi.runAllTimersAsync();
    expect(await p).toBeNull();
    expect(api.get.mock.calls.length).toBeGreaterThan(3);
    expect(api.get.mock.calls.length).toBeLessThan(20);
  });
});
