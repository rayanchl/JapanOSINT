// A workspace switch re-keyed the query cache but left the search store, a
// module singleton, as it was: the old workspace's runs stayed on the Search
// page, streams included.
import { it, expect, vi, afterEach } from 'vitest';
import { renderHook, act, cleanup } from '@testing-library/react';
import { AuthProvider, useAuth } from '../AuthContext.jsx';
import { attachRun, getRun } from '../../store/searchStore.js';

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });

it('switching workspace drops the previous workspace\'s runs', async () => {
  vi.stubGlobal('fetch', vi.fn(async (input) => {
    const url = String(input);
    if (url.includes('/api/search/results/')) return new Response(JSON.stringify({ request_id: 'r1', query: 'x', phase: 'completed' }));
    if (url.includes('/api/me')) return new Response(JSON.stringify({ user: { id: 'u1' }, tenant: { id: 'b' }, memberships: [] }), { headers: { 'content-type': 'application/json' } });
    return new Response('{}', { status: 404 });
  }));
  const { result } = renderHook(() => useAuth(), { wrapper: ({ children }) => <AuthProvider>{children}</AuthProvider> });
  await act(async () => { await attachRun('r1'); });
  expect(getRun('r1')).not.toBeNull();
  await act(async () => { await result.current.switchTenant('b'); });
  expect(getRun('r1')).toBeNull();
});
