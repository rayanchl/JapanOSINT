// Settings is what every member of a workspace sees. Operator controls (probe
// consent, the sign-in provider, platform keys, scheduling) live on the Admin
// panel; the platform-operator tag is lower case; a connection check spins for
// at least half a second.
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, screen, fireEvent, waitFor } from '@testing-library/react';
import { MemoryRouter } from 'react-router';

vi.mock('../../../auth/AuthContext.jsx', () => ({
  useAuth: () => ({ isPlatformAdmin: globalThis.__op === true, role: 'owner', accountEmail: 'a@b.c', tenantName: 'T', signOut: () => {} }),
  useAuthOptional: () => null,
}));
import SettingsPage from '../SettingsPage.jsx';

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; delete globalThis.__op; vi.restoreAllMocks(); });

const mount = () => render(<MemoryRouter><SettingsPage /></MemoryRouter>);

describe('Settings', () => {
  it('no longer carries operator controls, even for an operator', () => {
    globalThis.__op = true;
    mount();
    for (const t of ['Probe consent', 'Source scheduling', 'Connection', 'Platform keys']) {
      expect(screen.queryByText(t)).toBeNull();
    }
    expect(screen.queryByText(/operator-only route/)).toBeNull();
  });

  it('shows the platform-operator tag in lower case', () => {
    globalThis.__op = true;
    mount();
    expect(screen.getByText('yes')).toBeTruthy();
    cleanup();
    globalThis.__op = false;
    mount();
    expect(screen.getByText('no')).toBeTruthy();
  });

  it('a fast health check still spins for at least 500 ms', async () => {
    globalThis.fetch = vi.fn(async () => new Response(JSON.stringify({ status: 'ok', timestamp: '2026-12-23T00:00:00Z' }), { status: 200, headers: { 'content-type': 'application/json' } }));
    mount();
    const t0 = Date.now();
    fireEvent.click(screen.getByText('Check connection'));
    expect(screen.getByText('Checking…')).toBeTruthy();
    await waitFor(() => expect(screen.getByText('Server live')).toBeTruthy(), { timeout: 3000 });
    expect(Date.now() - t0).toBeGreaterThanOrEqual(480);
  });
});
