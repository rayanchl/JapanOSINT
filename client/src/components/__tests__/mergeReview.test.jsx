// Entity merge review (core/entity_review.h): list, approve behind a
// confirmation (irreversible), reject, and the server's 409 shown as such.
import React from 'react';
import { describe, it, expect, vi, afterEach, beforeEach } from 'vitest';
import { render, cleanup, fireEvent, screen, waitFor, within } from '@testing-library/react';
import { MemoryRouter } from 'react-router-dom';
import MergeReviewPage, { listUrl } from '../entities/MergeReviewPage.jsx';

vi.mock('../../auth/AuthContext.jsx', () => ({ useAuthOptional: () => globalThis.__testAuth ?? null }));

const realFetch = globalThis.fetch;
beforeEach(() => { globalThis.__testAuth = { isPlatformAdmin: true }; });
afterEach(() => { cleanup(); globalThis.fetch = realFetch; delete globalThis.__testAuth; vi.restoreAllMocks(); });
const json = (status, body) => new Response(JSON.stringify(body), { status, headers: { 'content-type': 'application/json' } });

const pair = (a, b, over = {}) => ({
  entity_a: a, entity_b: b, type: 'person', canonical_a: `name ${a}`, canonical_b: `name ${b}`,
  confidence: 0.82, reason: 'same birth date', model: 'm1', corroboration: 'no shared identifier',
  status: 'pending', created_at: '2026-12-12T00:00:00Z', decided_at: null, decided_by: null, ...over,
});

function server({ approve = 200 } = {}) {
  const calls = [];
  globalThis.fetch = vi.fn(async (input, init = {}) => {
    const url = String(typeof input === 'string' ? input : input.url);
    const method = init.method || 'GET';
    calls.push({ url, method, body: init.body ? JSON.parse(init.body) : undefined });
    if (method === 'GET') return json(200, { data: [pair('a1', 'b1'), pair('a2', 'b2')], meta: { status: 'pending', total: 2, limit: 50, offset: 0 } });
    const body = init.body ? JSON.parse(init.body) : {};
    if (url.endsWith('/approve')) return approve === 200 ? json(200, { ok: true, entity_a: body.entity_a, entity_b: body.entity_b, status: 'approved' }) : json(approve, { error: 'not_pending' });
    if (url.endsWith('/reject')) return json(200, { ok: true, entity_a: body.entity_a, entity_b: body.entity_b, status: 'rejected' });
    return json(404, {});
  });
  return calls;
}

const renderPage = () => render(<MemoryRouter><MergeReviewPage /></MemoryRouter>);

describe('MergeReviewPage', () => {
  it('builds the list URL', () => {
    expect(listUrl('pending')).toBe('/api/entities/merge-review?limit=50&offset=0&status=pending');
    expect(listUrl('all', 50)).toBe('/api/entities/merge-review?limit=50&offset=50');
  });

  it('lists pairs with the total and the judge fields', async () => {
    server();
    renderPage();
    expect(await screen.findByTestId('review-a1-b1')).toBeTruthy();
    expect(screen.getByText('Pairs · 2')).toBeTruthy();
    expect(within(screen.getByTestId('review-a1-b1')).getByText('judge: “same birth date”')).toBeTruthy();
  });

  it('approve asks first, then posts the pair and drops it from pending', async () => {
    const calls = server();
    renderPage();
    const row = await screen.findByTestId('review-a1-b1');
    fireEvent.click(within(row).getByText(/Approve merge/));
    expect(calls.some((c) => c.method === 'POST')).toBe(false);
    fireEvent.click(await screen.findByRole('button', { name: 'Merge' }));
    await waitFor(() => expect(screen.queryByTestId('review-a1-b1')).toBeNull());
    const post = calls.find((c) => c.method === 'POST');
    expect(post.url).toContain('/api/entities/merge-review/approve');
    expect(post.body).toEqual({ entity_a: 'a1', entity_b: 'b1' });
    expect(screen.getByText('Pairs · 1')).toBeTruthy();
  });

  it('reject posts at once', async () => {
    const calls = server();
    renderPage();
    const row = await screen.findByTestId('review-a2-b2');
    fireEvent.click(within(row).getByText(/Reject/));
    await waitFor(() => expect(screen.queryByTestId('review-a2-b2')).toBeNull());
    expect(calls.find((c) => c.method === 'POST').url).toContain('/reject');
  });

  it('a non-operator sees the queue read-only: no approve or reject', async () => {
    globalThis.__testAuth = { isPlatformAdmin: false };
    const calls = server();
    renderPage();
    const row = await screen.findByTestId('review-a1-b1');
    expect(within(row).queryByText(/Approve merge/)).toBeNull();
    expect(within(row).queryByText(/Reject/)).toBeNull();
    expect(within(row).getByTestId('review-readonly')).toBeTruthy();
    expect(calls.some((c) => c.method === 'POST')).toBe(false);
  });

  it('operator status unknown (no auth answer yet) stays read-only', async () => {
    globalThis.__testAuth = { isPlatformAdmin: null };
    server();
    renderPage();
    const row = await screen.findByTestId('review-a1-b1');
    expect(within(row).queryByText(/Approve merge/)).toBeNull();
  });

  it('under "all" the row takes the status the server recorded', async () => {
    server();
    renderPage();
    await screen.findByTestId('review-a1-b1');
    fireEvent.click(screen.getByText('All'));
    const row = await screen.findByTestId('review-a2-b2');
    fireEvent.click(within(row).getByText(/Reject/));
    await waitFor(() => expect(within(screen.getByTestId('review-a2-b2')).getByText('rejected')).toBeTruthy());
  });

  it('a 409 stays on the row and says why', async () => {
    server({ approve: 409 });
    renderPage();
    const row = await screen.findByTestId('review-a1-b1');
    fireEvent.click(within(row).getByText(/Approve merge/));
    fireEvent.click(await screen.findByRole('button', { name: 'Merge' }));
    expect(await screen.findByText(/Not applied \(409\)/)).toBeTruthy();
    expect(screen.getByTestId('review-a1-b1')).toBeTruthy();
  });
});
