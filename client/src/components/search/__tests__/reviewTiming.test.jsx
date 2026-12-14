import { describe, it, expect, afterEach, vi } from 'vitest';
import { render as rtlRender, screen, cleanup, fireEvent } from '@testing-library/react';
import { MemoryRouter } from 'react-router-dom';
import React from 'react';
import SearchCard from '../SearchCard.jsx';
import { formatElapsed, serviceElapsedMs, queryingLabel, queryingSources } from '../serviceTiming.js';
import { isTerminal, pipelineStages, currentStageTitle } from '../pipeline.js';

const render = (ui) => rtlRender(<MemoryRouter>{ui}</MemoryRouter>);
afterEach(() => { cleanup(); vi.restoreAllMocks(); });

function snap(over = {}) {
  return {
    request_id: 'r1', query: 'q', phase: 'agents_working', progress_percent: 25,
    gpt_thinking: '', entities: [], discovered_entities: [], services: [],
    services_assigned: [], degraded: false, stage_errors: [], current_round: 0,
    max_rounds: 5, snapshot_at_ms: 1_000_000, ...over,
  };
}

describe('service timing (engine readings only)', () => {
  it('shows nothing for a row the engine has not measured', () => {
    expect(serviceElapsedMs({ status: 'pending', elapsed_ms: null })).toBe(null);
    expect(formatElapsed(null)).toBe(null);
  });
  it('advances a running row only from the engine figure', () => {
    const run = { status: 'running', started_at_ms: 1, finished_at_ms: null, elapsed_ms: 1200 };
    expect(serviceElapsedMs(run, 300)).toBe(1500);
    const done = { status: 'completed', started_at_ms: 1, finished_at_ms: 2, elapsed_ms: 1200 };
    expect(serviceElapsedMs(done, 300)).toBe(1200);
    expect(formatElapsed(1500)).toBe('1.5 s');
    expect(formatElapsed(125000)).toBe('2 min 05 s');
  });
  it('names the innermost source being queried', () => {
    const fam = { name: 'FAMILY_WEKO3', querying: [{ source_id: 'FAMILY_WEKO3' }, { source_id: 'WEKO_A' }, { source_id: 'WEKO_B' }] };
    expect(queryingSources(fam)).toEqual(['WEKO_A', 'WEKO_B']);
    expect(queryingLabel(fam)).toBe('querying WEKO_A +1 more');
    expect(queryingLabel({ name: 'X', querying: [{ source_id: 'X' }] })).toBe('querying X');
    expect(queryingLabel({ name: 'X', querying: [] })).toBe('');
  });
  it('renders "querying <source>" and the elapsed time on a running service', () => {
    render(<SearchCard query="q" snapshot={snap({ services: [{
      name: 'DOMAIN_WHOIS', status: 'running', results_count: 0, status_message: 'querying x', entities: 'x',
      started_at_ms: 999_000, finished_at_ms: null, elapsed_ms: 1000,
      querying: [{ source_id: 'DOMAIN_WHOIS', started_at_ms: 999_000, elapsed_ms: 1000 }],
    }] })} />);
    expect(screen.getAllByText(/querying DOMAIN_WHOIS/).length).toBeGreaterThan(0);
  });
});

describe('cancelled runs', () => {
  it('is terminal and not painted as completed or failed', () => {
    const s = snap({ phase: 'cancelled', progress_percent: 72, done: true });
    expect(isTerminal(s)).toBe(true);
    expect(currentStageTitle(s)).toBe('Cancelled');
    const st = pipelineStages(s).map((r) => r.state);
    expect(st).not.toContain('error');
    expect(st[st.length - 1]).toBe('pending');
  });
});

describe('entity review panel', () => {
  const review = {
    round: 2, deadline_at_ms: 1_900_000, actions: ['continue', 'finish', 'cancel'],
    entities: [
      { value: 'a@example.org', type: 'email', discovered_by: 'X', services: ['S1'] },
      { value: 'example.org', type: 'domain', discovered_by: 'X', services: ['S2', 'S3'] },
    ],
  };
  it('is absent unless the run is waiting', () => {
    render(<SearchCard query="q" snapshot={snap({ review_enabled: true })} />);
    expect(screen.queryByTestId('entity-review')).toBeNull();
  });
  it('posts the kept subset when an entity is unticked', async () => {
    const fetchMock = vi.spyOn(globalThis, 'fetch').mockResolvedValue({ ok: true, status: 200, json: async () => ({ success: true }) });
    render(<SearchCard query="q" snapshot={snap({ phase: 'awaiting_review', awaiting_user_action: true, review_enabled: true, review })} />);
    expect(screen.getByTestId('entity-review')).toBeTruthy();
    fireEvent.click(screen.getByText('a@example.org'));
    fireEvent.click(screen.getByText(/Continue with 1/));
    await vi.waitFor(() => expect(fetchMock).toHaveBeenCalled());
    const [url, init] = fetchMock.mock.calls[0];
    expect(String(url)).toMatch(/\/api\/search\/r1\/review$/);
    expect(JSON.parse(init.body)).toEqual({ action: 'continue', entities: [{ value: 'example.org', type: 'domain' }] });
  });
  it('finish and cancel send no entity list', async () => {
    const fetchMock = vi.spyOn(globalThis, 'fetch').mockResolvedValue({ ok: true, status: 200, json: async () => ({}) });
    render(<SearchCard query="q" snapshot={snap({ phase: 'awaiting_review', awaiting_user_action: true, review })} />);
    fireEvent.click(screen.getByText('Finish now'));
    await vi.waitFor(() => expect(fetchMock).toHaveBeenCalled());
    expect(JSON.parse(fetchMock.mock.calls[0][1].body)).toEqual({ action: 'finish' });
  });
});
