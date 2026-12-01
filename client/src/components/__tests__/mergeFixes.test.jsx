// SourcePicker (server-searched suggestions) and DeliveriesPanel (keyed
// answer) after their set-state-in-effect restructure: mount + one behaviour.
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, fireEvent, screen, waitFor } from '@testing-library/react';
import SourcePicker from '../sources/SourcePicker.jsx';
import { DeliveriesPanel } from '../alerts/AlertInboxPage.jsx';

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); });
const json = (body) => new Response(JSON.stringify(body), { status: 200, headers: { 'content-type': 'application/json' } });

describe('SourcePicker', () => {
  it('follows the value prop and offers server suggestions for a typed query', async () => {
    globalThis.fetch = vi.fn(async () => json({ data: [{ id: 'jma-quake', name: 'JMA quake' }], page: { total: 1 } }));
    const { rerender, container } = render(<SourcePicker value="" onChange={() => {}} />);
    fireEvent.change(container.querySelector('input'), { target: { value: 'jma' } });
    await waitFor(() => expect(container.querySelector('option[value="jma-quake"]')).not.toBeNull());
    rerender(<SourcePicker value="other" onChange={() => {}} />);
    expect(container.querySelector('input').value).toBe('other');
    expect(container.querySelector('option[value="jma-quake"]')).toBeNull();
  });
});

describe('DeliveriesPanel', () => {
  it('shows loading, then the ledger, and reloads for a new event id', async () => {
    const urls = [];
    globalThis.fetch = vi.fn(async (input) => {
      const url = typeof input === 'string' ? input : input.url;
      urls.push(url);
      return json({ data: [], summary: { total_attempts: url.includes('e2') ? 7 : 3 } });
    });
    const { rerender } = render(<DeliveriesPanel eventId="e1" />);
    expect(screen.getByText(/Loading delivery attempts/)).toBeTruthy();
    await waitFor(() => expect(screen.getByText(/3 attempts/)).toBeTruthy());
    rerender(<DeliveriesPanel eventId="e2" />);
    expect(screen.getByText(/Loading delivery attempts/)).toBeTruthy();
    await waitFor(() => expect(screen.getByText(/7 attempts/)).toBeTruthy());
    expect(urls.length).toBe(2);
  });
});
