import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, screen, waitFor } from '@testing-library/react';
import ServerReadoutsPage from '../console/ServerReadoutsPage.jsx';

let admin = false;
vi.mock('../../auth/AuthContext.jsx', () => ({ useAuth: () => ({ isPlatformAdmin: admin }) }));
const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); admin = false; });

function server() {
  const calls = [];
  globalThis.fetch = vi.fn(async (input) => {
    const url = String(typeof input === 'string' ? input : input.url);
    calls.push(url);
    if (url.includes('/api/vocab')) return new Response(JSON.stringify({ error: 'boom' }), { status: 500, headers: { 'content-type': 'application/json' } });
    if (url.includes('/api/metrics')) return new Response('jo_up 1\n', { status: 200, headers: { 'content-type': 'text/plain' } });
    return new Response(JSON.stringify({ total: 7 }), { status: 200, headers: { 'content-type': 'application/json' } });
  });
  return calls;
}

describe('ServerReadoutsPage', () => {
  it('shows answers raw and a failure as a failure; operator routes only for operators', async () => {
    const calls = server();
    render(<ServerReadoutsPage />);
    await waitFor(() => expect(screen.getAllByTestId('raw').length).toBe(2));
    expect(screen.getAllByTestId('raw')[0].textContent).toContain('"total": 7');
    expect(await screen.findByText(/Could not read Record-type vocabulary/)).toBeTruthy();
    expect(calls.some((u) => u.includes('/api/metrics'))).toBe(false);
  });

  it('operators also get metrics as text', async () => {
    admin = true;
    server();
    render(<ServerReadoutsPage />);
    await waitFor(() => expect(screen.getAllByTestId('raw').some((n) => n.textContent === 'jo_up 1\n')).toBe(true));
  });
});
