// The Search fade must start at the very top of the page. It used to be a
// child of Page's spaced body, where `space-y-4` gave it a 16 px top margin
// and a grey strip showed above it. Now it is Page's `backdrop`: a direct
// child of the scroll container, outside the spaced body. jsdom computes no
// Tailwind, so these test the structure, not the pixels.
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, screen } from '@testing-library/react';
import { MemoryRouter } from 'react-router';
import { Page } from '../../ui/kit.jsx';
import SearchPage from '../SearchPage.jsx';

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); });

describe('Page backdrop', () => {
  it('renders the backdrop outside the spaced body, as a direct child of the scroll container', () => {
    render(<Page backdrop={<i data-testid="bd" />} skin="search"><p>first</p><p>second</p></Page>);
    const scroll = screen.getByTestId('page-scroll');
    const wrapper = screen.getByTestId('bd').parentElement;
    expect(wrapper.getAttribute('data-testid')).toBe('page-backdrop');
    expect(wrapper.parentElement).toBe(scroll);
    const body = screen.getByText('first').parentElement;
    expect(body).not.toBe(scroll);
    expect(body.contains(wrapper)).toBe(false);
    expect(body.className).toMatch(/space-y-4/);
    expect(scroll.getAttribute('data-skin')).toBe('search');
    expect(wrapper.getAttribute('aria-hidden')).toBe('true');
  });

  it('a page without a backdrop is unchanged: no wrapper, no skin', () => {
    const { container } = render(<Page><p>only</p></Page>);
    expect(screen.queryByTestId('page-backdrop')).toBeNull();
    expect(container.firstChild.getAttribute('data-skin')).toBeNull();
  });
});

describe('Search page fade', () => {
  it('is always on, idle with no run, and painted from the scroll container, not the body', () => {
    globalThis.fetch = vi.fn(async () => new Response('{}', { status: 200, headers: { 'content-type': 'application/json' } }));
    const { container } = render(<MemoryRouter><SearchPage /></MemoryRouter>);
    const aura = container.querySelector('.search-aura');
    expect(aura).toBeTruthy();
    expect(aura.getAttribute('data-intensity')).toBe('0');
    const wrapper = aura.closest('[data-testid="page-backdrop"]');
    const scroll = screen.getByTestId('page-scroll');
    expect(wrapper.parentElement).toBe(scroll);
    // The body (which holds the hero and the search box) does not contain it.
    const body = [...scroll.children].find((c) => c !== wrapper);
    expect(body.contains(screen.getByPlaceholderText(/email, IP, domain/))).toBe(true);
    expect(body.contains(aura)).toBe(false);
    expect(scroll.firstElementChild).toBe(wrapper);
    expect(scroll.getAttribute('data-skin')).toBe('search');
  });
});
