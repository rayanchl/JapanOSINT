// The suggestion card that drops under the search bar (OSINTsaas
// SearchAutocomplete): it shows only while the field has focus and there is
// something to show, keeps the listbox / option roles, leaves on Escape and
// on blur (after the 200 ms grace a click needs), and its "thinking" frame
// appears only while the expand request is actually in flight.
import React from 'react';
import { describe, it, expect, vi, afterEach, beforeEach } from 'vitest';
import { render, cleanup, fireEvent, screen, act } from '@testing-library/react';
import { MemoryRouter } from 'react-router';
import { MotionGlobalConfig } from 'motion/react';
import SearchPage from '../SearchPage.jsx';
import { SUGGEST_DEBOUNCE_MS } from '../../../hooks/useSearch.js';

const realFetch = globalThis.fetch;
// motion's frame loop keeps the clock it first ran on, and these tests swap
// fake clocks between cases: with animations skipped, an exit completes on
// the next frame instead of waiting on a stale clock. What is tested is that
// the card leaves, not how long its motion takes.
beforeEach(() => { vi.useFakeTimers(); MotionGlobalConfig.skipAnimations = true; });
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); vi.useRealTimers(); MotionGlobalConfig.skipAnimations = false; });

const RETRIEVED = (q) => ({
  suggestions: [`${q} history`, `${q} saved`],
  items: [{ text: `${q} history`, source: 'history' }, { text: `${q} saved`, source: 'saved' }],
  meta: { retrieval: 'embedding', candidates: 2, shown: 2, cut_at: 9, truncated: false, llm: 'not_requested' },
});

function mockFetch(suggest = (q) => RETRIEVED(q)) {
  globalThis.fetch = vi.fn(async (input) => {
    const url = typeof input === 'string' ? input : input.url;
    let out = {};
    if (url.includes('/api/search/suggest')) {
      const u = new URL(url, 'http://x');
      out = await suggest(u.searchParams.get('q'), u.searchParams.get('expand') === '1');
    }
    return new Response(JSON.stringify(out), { status: 200, headers: { 'content-type': 'application/json' } });
  });
}
const box = () => screen.getByPlaceholderText(/email, IP, domain/);
const card = () => screen.queryByTestId('suggest-card');
async function wait(ms) { await act(async () => { await vi.advanceTimersByTimeAsync(ms); }); }
async function gone() {
  await wait(1000);
  expect(card()).toBeNull();
}
async function typeFocused(v) {
  await act(async () => { fireEvent.focus(box()); fireEvent.change(box(), { target: { value: v } }); });
}

describe('suggestion card', () => {
  it('is closed until there is an answer, then drops under the bar with option rows', async () => {
    mockFetch();
    render(<MemoryRouter><SearchPage /></MemoryRouter>);
    expect(card()).toBeNull();
    await typeFocused('kobe');
    expect(card()).toBeNull();
    await wait(SUGGEST_DEBOUNCE_MS);
    expect(card()).toBeTruthy();
    // Anchored inside the bar's wrapper (the form's parent), not in the page flow.
    expect(card().parentElement.contains(box())).toBe(true);
    const list = screen.getByRole('listbox', { name: 'Suggestions' });
    expect(list.id).toBe('search-suggestions');
    const opts = screen.getAllByRole('option');
    expect(opts).toHaveLength(2);
    expect(opts[0].id).toBe('search-sugg-0');
    // Each row names its source.
    expect(screen.getByText('Recent search')).toBeTruthy();
    expect(screen.getByText('Saved search')).toBeTruthy();
    expect(screen.getByRole('button', { name: /More ideas/ })).toBeTruthy();
  });

  it('marks the keyboard selection with "Press Enter"', async () => {
    mockFetch();
    render(<MemoryRouter><SearchPage /></MemoryRouter>);
    await typeFocused('kobe');
    await wait(SUGGEST_DEBOUNCE_MS);
    expect(screen.queryByText('Press Enter')).toBeNull();
    fireEvent.keyDown(box(), { key: 'ArrowDown' });
    expect(screen.getAllByRole('option')[0].getAttribute('aria-selected')).toBe('true');
    expect(screen.getByText('Press Enter')).toBeTruthy();
  });

  it('leaves on Escape', async () => {
    mockFetch();
    render(<MemoryRouter><SearchPage /></MemoryRouter>);
    await typeFocused('kobe');
    await wait(SUGGEST_DEBOUNCE_MS);
    expect(card()).toBeTruthy();
    await act(async () => { fireEvent.keyDown(box(), { key: 'Escape' }); });
    await gone();
    expect(card()).toBeNull();
  });

  it('leaves 200 ms after the field loses focus, not before', async () => {
    mockFetch();
    render(<MemoryRouter><SearchPage /></MemoryRouter>);
    await typeFocused('kobe');
    await wait(SUGGEST_DEBOUNCE_MS);
    await act(async () => { fireEvent.blur(box()); });
    await wait(150);
    expect(card()).toBeTruthy();
    await gone();
    expect(card()).toBeNull();
    // Focus again: the answer is still held, so the card comes back.
    await act(async () => { fireEvent.focus(box()); });
    await wait(0);
    expect(card()).toBeTruthy();
  });

  it('shows the thinking banner only while the expand request is in flight', async () => {
    let release;
    const late = new Promise((r) => { release = r; });
    mockFetch((q, expand) => (expand ? late.then(() => ({ ...RETRIEVED(q), meta: { ...RETRIEVED(q).meta, llm: 'included' } })) : RETRIEVED(q)));
    render(<MemoryRouter><SearchPage /></MemoryRouter>);
    await typeFocused('kobe');
    await wait(SUGGEST_DEBOUNCE_MS);
    expect(screen.queryByRole('button', { name: /Asking the model/ })).toBeNull();
    await act(async () => { fireEvent.click(screen.getByRole('button', { name: /More ideas/ })); });
    expect(screen.getByRole('button', { name: /Asking the model/ }).getAttribute('aria-busy')).toBe('true');
    expect(screen.getByText('local model')).toBeTruthy();
    await act(async () => { release(); await vi.advanceTimersByTimeAsync(0); });
    expect(screen.queryByRole('button', { name: /Asking the model/ })).toBeNull();
    expect(screen.queryByText('local model')).toBeNull();
  });
});
