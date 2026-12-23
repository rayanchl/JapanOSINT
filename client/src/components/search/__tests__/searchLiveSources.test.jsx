import { describe, it, expect, afterEach, beforeEach, vi } from 'vitest';
import { render as rtlRender, screen, cleanup, fireEvent, within, waitFor, act } from '@testing-library/react';
import { MemoryRouter } from 'react-router';
import React from 'react';
import SearchCard from '../SearchCard.jsx';
import EntityHighlighter from '../EntityHighlighter.jsx';
import EntityChips from '../EntityChips.jsx';
import HostIcon, { iconHost, resetHostIconCache } from '../HostIcon.jsx';
import { SynthesisSection } from '../PipelineView.jsx';
import { liveSourceView, finalSourceStatus } from '../serviceStatus.js';
import EntityTypeChip from '../../ui/EntityTypeChip.jsx';
import { TAG_RADIUS } from '../../../utils/entityVisuals.js';

const render = (ui) => rtlRender(<MemoryRouter>{ui}</MemoryRouter>);

// Icons come from our server only; default: it has none (404).
let fetchMock;
beforeEach(() => {
  resetHostIconCache();
  fetchMock = vi.spyOn(globalThis, 'fetch').mockResolvedValue({
    ok: false, status: 404, headers: { get: () => 'application/json' }, json: async () => ({ error: 'no_icon' }),
  });
});
afterEach(() => { cleanup(); vi.restoreAllMocks(); });

const running = {
  request_id: 'r-live',
  query: 'rayan',
  phase: 'agents_working',
  progress_percent: 40,
  entities: [{ type: 'username', value: 'rayan' }],
  discovered_entities: [],
  stage_errors: [],
  services: [
    {
      name: 'SOCIAL_USERNAME', status: 'running', entities: 'rayan', status_message: 'querying rayan',
      sources_live: [
        { name: 'www.reddit.com', kind: 'host', state: 'running', requests: 0, failed_requests: 0, records: null },
        { name: 'github.com', kind: 'host', state: 'answered', requests: 2, failed_requests: 0, records: null, http_status: 200 },
        { name: 'gitlab.com', kind: 'host', state: 'http_error', requests: 1, failed_requests: 1, records: null, http_status: 404 },
      ],
      sources_live_untracked: 0,
    },
    {
      name: 'WEKO3', status: 'running', entities: 'rayan',
      sources_live: [
        { name: 'WEKO_A', kind: 'source', state: 'data', requests: 1, failed_requests: 0, records: 7, host: 'repo-a.example.ac.jp' },
        { name: 'WEKO_B', kind: 'source', state: 'empty', requests: 1, failed_requests: 0, records: 0 },
        { name: 'WEKO_C', kind: 'source', state: 'gated', requests: 0, failed_requests: 0, records: 0 },
        { name: 'WEKO_D', kind: 'source', state: 'failed', requests: 1, failed_requests: 1, records: 0 },
        { name: 'WEKO_E', kind: 'source', state: 'waiting', requests: 0, failed_requests: 0, records: null },
        { name: 'WEKO_F', kind: 'source', state: 'running', requests: 0, failed_requests: 0, records: null },
      ],
      sources_live_untracked: 12,
    },
  ],
};

describe('live per-source states in the service cards', () => {
  it('shows every source a running service is asking, each with its own observed state', () => {
    render(<SearchCard query="q" snapshot={running} defaultExpanded />);
    const lists = screen.getAllByTestId('live-sources');
    expect(lists.length).toBe(2);
    const social = lists[0];
    const rows = within(social).getAllByTestId('source-line');
    expect(rows.map((r) => r.getAttribute('data-state'))).toEqual(['running', 'answered', 'http_error']);
    // the running host draws the page's spinner, not a dot or a check
    expect(within(rows[0]).getByRole('status').getAttribute('aria-label')).toBe('running');
    expect(rows[1].textContent).toContain('2 req');
    expect(rows[1].textContent).toContain('answered');
    expect(rows[2].textContent).toContain('HTTP 404');
    // a host answer is never claimed as data or empty
    expect(social.textContent).not.toMatch(/\bdata\b|\bempty\b/);
  });

  it('keeps waiting, data, empty, needs key and failed apart, and counts what the engine did not list', () => {
    render(<SearchCard query="q" snapshot={running} defaultExpanded />);
    const weko = screen.getAllByTestId('live-sources')[1];
    const text = weko.textContent;
    expect(text).toContain('1 running · 1 waiting');
    // five shown, the sixth behind a counted toggle, plus the engine's own count
    expect(within(weko).getAllByTestId('source-line').length).toBe(5);
    expect(text).toContain('1 more');
    expect(text).toContain('+12 more not listed by the engine');
    expect(text).toContain('(18)');
    for (const w of ['7 rec · data', 'empty', 'needs key', 'failed', 'waiting']) expect(text).toContain(w);
    fireEvent.click(within(weko).getByText('1 more'));
    expect(within(weko).getAllByTestId('source-line').length).toBe(6);
  });

  it('updates live as new snapshots arrive, then gives way to the final attribution', () => {
    const { rerender } = render(<SearchCard query="q" snapshot={running} defaultExpanded />);
    const next = structuredClone(running);
    next.services[0].sources_live[0] = { ...next.services[0].sources_live[0], state: 'answered', requests: 3 };
    rerender(<MemoryRouter><SearchCard query="q" snapshot={next} defaultExpanded /></MemoryRouter>);
    const row = within(screen.getAllByTestId('live-sources')[0]).getAllByTestId('source-line')[0];
    expect(row.getAttribute('data-state')).toBe('answered');
    expect(row.textContent).toContain('3 req');

    const done = structuredClone(next);
    done.phase = 'completed';
    done.services[0].status = 'completed';
    done.services[1].status = 'completed';
    done.results = { synthesis: '', services: [{ name: 'SOCIAL_USERNAME', entity: 'rayan', success: true, record_count: 1, data: null, sources: [{ name: 'www.reddit.com', status: 'empty', records: null, requests: 3 }] }] };
    rerender(<MemoryRouter><SearchCard query="q" snapshot={done} defaultExpanded /></MemoryRouter>);
    expect(screen.queryAllByTestId('live-sources').length).toBe(0);
    // today's finished row is still there (hover reveal + raw result)
    expect(document.body.textContent).toContain('3 req · empty');
  });

  it('maps every engine state honestly', () => {
    expect(liveSourceView({ state: 'waiting' })).toEqual({ status: 'pending', label: 'waiting' });
    expect(liveSourceView({ state: 'running' }).status).toBe('running');
    expect(liveSourceView({ state: 'gated' }).label).toBe('needs key');
    expect(liveSourceView({ state: 'not_run' }).label).toBe('not run');
    expect(liveSourceView({ state: 'http_error', http_status: 503 }).label).toBe('HTTP 503');
    expect(liveSourceView({}).label).toBe('status not reported');
    expect(finalSourceStatus('ok')).toBe('completed');
    expect(finalSourceStatus(null)).toBe('unknown');
  });
});

describe('source icons come from our server, and only when it has one', () => {
  it('draws nothing when the server answers 404', async () => {
    const { container } = render(<HostIcon host="www.reddit.com" />);
    await waitFor(() => expect(fetchMock).toHaveBeenCalled());
    const url = String(fetchMock.mock.calls[0][0]);
    expect(url).toContain('/api/search/icon?host=www.reddit.com');
    expect(url).not.toMatch(/reddit\.com\/favicon|google|duckduckgo|icon\.horse/);
    await act(async () => { await Promise.resolve(); });
    expect(container.querySelector('img')).toBeNull();
  });

  it('draws the icon once it loads, and asks once per host', async () => {
    fetchMock.mockResolvedValue({
      ok: true, status: 200, headers: { get: () => 'image/png' }, blob: async () => new Blob(['x']),
    });
    URL.createObjectURL = vi.fn(() => 'blob:icon-1');
    const { container } = render(<><HostIcon host="github.com" /><HostIcon host="GitHub.com" /></>);
    await waitFor(() => expect(container.querySelectorAll('img').length).toBe(2));
    expect(container.querySelector('img').getAttribute('src')).toBe('blob:icon-1');
    expect(fetchMock).toHaveBeenCalledTimes(1);
  });

  it('asks nothing for a source id that is not a host', () => {
    expect(iconHost('WEKO3_REPO')).toBeNull();
    expect(iconHost('127.0.0.1')).toBeNull();
    expect(iconHost('repo.example.ac.jp')).toBe('repo.example.ac.jp');
    render(<HostIcon host="WEKO3_REPO" />);
    expect(fetchMock).not.toHaveBeenCalled();
  });
});

describe('entity tags are rounded squares, like the service cards', () => {
  it('uses the service radius on every entity tag, never a full pill', () => {
    const { container } = render(
      <>
        <EntityTypeChip type="ip" />
        <EntityChips entities={[{ type: 'email', value: 'a@example.org' }]} title="Entities" />
        <EntityHighlighter text="mail a@example.org now" entities={[{ type: 'email', value: 'a@example.org' }]} onPivot={() => {}} />
      </>,
    );
    const tags = [...container.querySelectorAll('.border')].filter((n) => /text-|border-/.test(n.className));
    expect(tags.length).toBeGreaterThan(2);
    for (const t of tags) {
      expect(t.className).not.toContain('rounded-full');
    }
    expect(container.querySelectorAll(`.${TAG_RADIUS}`).length).toBeGreaterThanOrEqual(3);
    render(<SearchCard query="q" snapshot={running} defaultExpanded />);
    const card = screen.getAllByText('WEKO3').map((n) => n.closest('.group\\/svc')).find(Boolean);
    expect(card.className).toContain(TAG_RADIUS);
  });

  it('gives the folded entities heading the services heading type', () => {
    render(<SearchCard query="q" snapshot={running} />);
    const heads = [...document.querySelectorAll('div.search-serif')];
    const ents = heads.find((d) => d.textContent.startsWith('Entities'));
    const svcs = heads.find((d) => d.textContent.startsWith('Services'));
    expect(ents && svcs).toBeTruthy();
    expect(ents.className).toBe(svcs.className);
  });
});

describe('synthesis', () => {
  const snapDone = {
    ...running, phase: 'completed',
    services: [],
    results: { synthesis: 'The handle rayan appears on two sites.', services: [] },
  };

  it('an inline entity gets the pivot eye and no green dot', () => {
    const onPivot = vi.fn();
    render(<EntityHighlighter text={snapDone.results.synthesis} entities={snapDone.entities} onPivot={onPivot} searched={new Set(['rayan'])} />);
    const eye = screen.getByLabelText('Pivot on rayan');
    expect(eye.getAttribute('title')).toBe('Pivot — run a new investigation on this entity');
    expect(eye.querySelector('svg')).toBeTruthy();
    fireEvent.click(eye);
    expect(onPivot).toHaveBeenCalledWith('rayan');
    expect(screen.queryByLabelText('already searched')).toBeNull();
    expect(document.querySelector('.bg-neon-green')).toBeNull();
  });

  it('is a card like entities and services that folds and unfolds from its header', () => {
    render(<SynthesisSection snap={snapDone} finished />);
    const toggle = screen.getByRole('button', { name: /synthesis/i });
    expect(toggle.getAttribute('aria-expanded')).toBe('true');
    expect(toggle.closest('section').className).toContain('rounded-lg border');
    expect(toggle.querySelector('svg.text-accent')).toBeTruthy();
    fireEvent.click(toggle);
    expect(toggle.getAttribute('aria-expanded')).toBe('false');
    fireEvent.click(toggle);
    expect(toggle.getAttribute('aria-expanded')).toBe('true');
    expect(document.body.textContent).toContain('appears on two sites');
  });
});
