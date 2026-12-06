// Row 1 of the web audit: the collector and category pickers must reach EVERY
// collector and category (typeahead, server-side), not the top-N of a facet;
// and an engine notice is shown as a notice, never as a finding.
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, screen, waitFor, fireEvent } from '@testing-library/react';
import { MemoryRouter } from 'react-router-dom';
import Typeahead from '../../ui/Typeahead.jsx';
import IntelItemRow from '../../intel/IntelItemRow.jsx';
import { categoryOptions, categoryFooter, collectorOptions, collectorFooter, CHOICE_LIMIT } from '../SourcesListPage.jsx';
import { MapLayerNote } from '../SourceDetailPage.jsx';
import { isNoticeType, noticeTone } from '../../../utils/sourceFormat.js';

vi.mock('../../panels/SourcesPanel.jsx', () => ({ default: () => null }));
vi.mock('../../saved/SaveStarButton.jsx', () => ({ default: () => <span data-testid="save" /> }));
vi.mock('../../cases/CasePickerSheet.jsx', () => ({ default: () => <span data-testid="pin" /> }));

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); });

describe('picker option builders', () => {
  it('categories: every row the server sends is an option, and the footer says what is not shown', () => {
    const j = { data: [{ key: 'news', count: 9 }, { key: 'rare-cat', count: 1 }], page: { total: 412, has_more: true } };
    expect(categoryOptions(j).map((o) => o.value)).toEqual(['news', 'rare-cat']);
    expect(categoryFooter(j)).toMatch(/2 of 412 categories shown/);
    expect(categoryFooter({ data: [{ key: 'a', count: 1 }], page: { total: 1 } })).toBeNull();
  });
  it('collectors: more than CHOICE_LIMIT matches is stated, not silently cut', () => {
    const data = Array.from({ length: CHOICE_LIMIT + 7 }, (_, i) => ({ key: `c${i}`, sources: 1 }));
    expect(collectorOptions({ data })).toHaveLength(CHOICE_LIMIT);
    expect(collectorFooter({ data })).toMatch(new RegExp(`${CHOICE_LIMIT} of ${CHOICE_LIMIT + 7} collectors`));
    expect(collectorFooter({ data: data.slice(0, 3) })).toBeNull();
  });
});

describe('Typeahead', () => {
  it('asks the server for what was typed and shows the bounded-list footer', async () => {
    const urls = [];
    globalThis.fetch = vi.fn(async (input) => {
      const url = typeof input === 'string' ? input : input.url;
      urls.push(url);
      return new Response(JSON.stringify({ data: [{ key: 'obscure-cat', count: 2 }], page: { total: 300 } }), { status: 200, headers: { 'content-type': 'application/json' } });
    });
    const onChange = vi.fn();
    render(<Typeahead label="Category" value="" onChange={onChange} placeholder="cats"
      pathFor={(t) => `/api/sources/category-values?limit=40${t ? `&q=${encodeURIComponent(t)}` : ''}`}
      pick={categoryOptions} footer={categoryFooter} />);
    const box = screen.getByRole('combobox', { name: 'Category' });
    fireEvent.focus(box);
    fireEvent.change(box, { target: { value: 'obsc' } });
    await waitFor(() => expect(screen.getByText('obscure-cat')).toBeTruthy());
    expect(urls.some((u) => u.includes('/api/sources/category-values') && u.includes('q=obsc'))).toBe(true);
    expect(screen.getByTestId('typeahead-note').textContent).toMatch(/1 of 300 categories/);
    fireEvent.mouseDown(screen.getByText('obscure-cat'));
    expect(onChange).toHaveBeenCalledWith('obscure-cat', expect.anything());
  });
});

describe('engine notices are not findings', () => {
  it('classifies collector-* record types', () => {
    expect(isNoticeType('collector-fetch-failure')).toBe(true);
    expect(isNoticeType('news')).toBe(false);
    expect(noticeTone('collector-fetch-failure')).toBe('danger');
    expect(noticeTone('collector-needs-credential')).toBe('warning');
    expect(noticeTone('collector-truncation-notice')).toBe('warning');
  });
  it('IntelItemRow marks a notice and withholds save/pin; a finding keeps them', () => {
    const wrap = (item) => render(<MemoryRouter><IntelItemRow item={item} /></MemoryRouter>);
    const a = wrap({ uid: 'n1', source_id: 's', record_type: 'collector-fetch-failure', title: 'HTTP 403' });
    expect(screen.getByText('engine notice')).toBeTruthy();
    expect(screen.queryByTestId('save')).toBeNull();
    a.unmount();
    wrap({ uid: 'f1', source_id: 's', record_type: 'news', title: 'A finding' });
    expect(screen.queryByText('engine notice')).toBeNull();
    expect(screen.getByTestId('save')).toBeTruthy();
  });
});

describe('MapLayerNote', () => {
  const text = (el) => { const r = render(<MemoryRouter>{el}</MemoryRouter>); const t = r.container.textContent; r.unmount(); return t; };
  it('says plainly when a source cannot appear on the map, and when it is not yet known', () => {
    expect(text(<MapLayerNote layerId="research" geocoded={0} itemCount={40} />)).toMatch(/none of its 40 stored records has coordinates: it cannot appear on the map/);
    expect(text(<MapLayerNote layerId="research" geocoded={0} itemCount={0} />)).toMatch(/nothing stored yet/);
    expect(text(<MapLayerNote layerId="quakes" geocoded={12} itemCount={20} />)).toMatch(/quakes.*open on the map.*12 geocoded/);
    expect(text(<MapLayerNote layerId={null} geocoded={5} itemCount={5} />)).toMatch(/catch-all layer/);
  });
});
