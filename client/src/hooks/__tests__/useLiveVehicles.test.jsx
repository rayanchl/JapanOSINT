// useLiveVehicles states its failed fetches (they used to go to the console
// only, leaving an empty layer that read as "no vehicles"), and its redraw
// loop does not run below the layers' minzoom or while the tab is hidden.
import { describe, it, expect, vi, afterEach } from 'vitest';
import { renderHook, waitFor, cleanup } from '@testing-library/react';
import useLiveVehicles, { LIVE_VEHICLE_MIN_ZOOM } from '../useLiveVehicles.js';

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); });

function json(status, body) {
  return new Response(JSON.stringify(body), { status, headers: { 'content-type': 'application/json' } });
}

describe('useLiveVehicles', () => {
  it('returns the failed fetches as notices', async () => {
    globalThis.fetch = vi.fn(async () => json(502, { error: 'upstream down' }));
    const { result } = renderHook(() => useLiveVehicles('bus', true, null, 12));
    await waitFor(() => expect(result.current.errors.length).toBe(2));
    const codes = result.current.errors.map((e) => e.code).sort();
    expect(codes).toEqual(['live_routes_failed', 'live_trips_failed']);
    expect(result.current.errors[0].message).toContain('upstream down');
    expect(result.current.geojson.features).toEqual([]);
  });

  it('has no notices when disabled and makes no request', () => {
    globalThis.fetch = vi.fn(async () => json(200, {}));
    const { result } = renderHook(() => useLiveVehicles('bus', false, null, 12));
    expect(result.current.errors).toEqual([]);
    expect(globalThis.fetch).not.toHaveBeenCalled();
  });

  it('does not start the redraw loop below the minzoom', () => {
    globalThis.fetch = vi.fn(async () => json(200, { features: [], trips: [] }));
    const raf = vi.spyOn(window, 'requestAnimationFrame');
    renderHook(() => useLiveVehicles('train', true, null, LIVE_VEHICLE_MIN_ZOOM - 1));
    expect(raf).not.toHaveBeenCalled();
  });

  it('starts the redraw loop at the minzoom', () => {
    globalThis.fetch = vi.fn(async () => json(200, { features: [], trips: [] }));
    const raf = vi.spyOn(window, 'requestAnimationFrame').mockImplementation(() => 1);
    vi.spyOn(window, 'cancelAnimationFrame').mockImplementation(() => {});
    renderHook(() => useLiveVehicles('train', true, null, LIVE_VEHICLE_MIN_ZOOM));
    expect(raf).toHaveBeenCalled();
  });
});
