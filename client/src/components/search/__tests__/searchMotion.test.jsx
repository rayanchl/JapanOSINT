// The OSINTsaas search behaviours ported with the motion layer: the run
// loader's glyph cycle, ↑↓/Enter over the suggestions, and the input-format
// examples that only FILL the box (nothing runs, nothing is fetched).
import React from 'react';
import { describe, it, expect, vi, afterEach, beforeEach } from 'vitest';
import { render, cleanup, fireEvent, screen, act } from '@testing-library/react';
import { MemoryRouter } from 'react-router-dom';
import SearchPage from '../SearchPage.jsx';
import { SUGGEST_DEBOUNCE_MS } from '../../../hooks/useSearch.js';
import { loaderFrame, LOADER_GLYPHS, LOADER_TICK_MS } from '../../ui/liveStatus.js';

const realFetch = globalThis.fetch;
beforeEach(() => { vi.useFakeTimers(); });
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); vi.useRealTimers(); });

const SUGGEST = (q) => ({
  suggestions: [`${q} one`, `${q} two`],
  items: [{ text: `${q} one`, source: 'history' }, { text: `${q} two`, source: 'saved' }],
  meta: { retrieval: 'embedding', candidates: 2, shown: 2, cut_at: 9, truncated: false, llm: 'not_requested' },
});

function mockFetch() {
  const calls = [];
  globalThis.fetch = vi.fn(async (input, init = {}) => {
    const url = typeof input === 'string' ? input : input.url;
    calls.push({ url, method: (init.method || 'GET').toUpperCase(), body: init.body });
    if (url.includes('/api/search/suggest')) {
      const q = new URL(url, 'http://x').searchParams.get('q');
      return new Response(JSON.stringify(SUGGEST(q)), { status: 200, headers: { 'content-type': 'application/json' } });
    }
    // analyze refused: the test only reads what was asked for, no stream opens.
    if (url.includes('/api/search/analyze')) return new Response('{}', { status: 503, headers: { 'content-type': 'application/json' } });
    return new Response('{}', { status: 200, headers: { 'content-type': 'application/json' } });
  });
  return calls;
}
const box = () => screen.getByPlaceholderText(/email, IP, domain/);
async function wait(ms) { await act(async () => { await vi.advanceTimersByTimeAsync(ms); }); }
const renderPage = () => render(<MemoryRouter><SearchPage /></MemoryRouter>);

describe('OSINTsaas run loader', () => {
  it('cycles its twelve glyphs in order at 400 ms', () => {
    expect(LOADER_TICK_MS).toBe(400);
    expect(LOADER_GLYPHS).toHaveLength(12);
    expect(Array.from({ length: 12 }, (_, i) => loaderFrame(i))).toEqual(LOADER_GLYPHS);
    expect(loaderFrame(12)).toBe(LOADER_GLYPHS[0]);
    expect(loaderFrame(-1)).toBe(LOADER_GLYPHS[11]);
  });
});

describe('search box (OSINTsaas autocomplete behaviour)', () => {
  it('↓ ↓ Enter runs the second suggestion, not the typed text', async () => {
    const calls = mockFetch();
    renderPage();
    await act(async () => { fireEvent.change(box(), { target: { value: 'kobe' } }); });
    await wait(SUGGEST_DEBOUNCE_MS);
    expect(screen.getByText('kobe two')).toBeTruthy();
    fireEvent.keyDown(box(), { key: 'ArrowDown' });
    fireEvent.keyDown(box(), { key: 'ArrowDown' });
    expect(screen.getByText('kobe two').closest('button').getAttribute('aria-selected')).toBe('true');
    await act(async () => { fireEvent.keyDown(box(), { key: 'Enter' }); });
    await wait(0);
    const posts = calls.filter((c) => c.url.includes('/api/search/analyze'));
    expect(posts).toHaveLength(1);
    expect(JSON.parse(posts[0].body)).toEqual({ query: 'kobe two' });
  });

  it('an example fills the box and runs nothing', async () => {
    const calls = mockFetch();
    renderPage();
    await act(async () => { fireEvent.click(screen.getByRole('button', { name: 'example.com' })); });
    expect(box().value).toBe('example.com');
    await wait(0);
    expect(calls.filter((c) => c.url.includes('/api/search/analyze'))).toHaveLength(0);
  });
});
