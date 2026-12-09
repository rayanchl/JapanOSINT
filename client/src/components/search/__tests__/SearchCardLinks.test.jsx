import { describe, it, expect, afterEach } from 'vitest';
import { render as rtlRender, screen, cleanup, fireEvent, within } from '@testing-library/react';
import { MemoryRouter } from 'react-router-dom';
import React from 'react';
import SearchCard from '../SearchCard.jsx';

const render = (ui) => rtlRender(<MemoryRouter>{ui}</MemoryRouter>);
afterEach(cleanup);

const snap = {
  request_id: 'r-links',
  query: 'rayan chouial example.com',
  phase: 'agents_working',
  progress_percent: 40,
  entities: [{ type: 'person', value: 'rayan chouial' }, { type: 'domain', value: 'example.com' }],
  discovered_entities: [],
  services: [
    { name: 'PERSON_SEARCH', status: 'running', entities: 'rayan chouial', status_message: 'querying rayan chouial' },
    { name: 'DOMAIN_WHOIS', status: 'completed', entities: 'example.com', results_count: 2 },
    { name: 'BREACH_LOOKUP', status: 'gated', entities: 'example.com', status_message: 'needs_credential' },
    { name: 'ACADEMIC', status: 'empty', entities: 'rayan chouial', status_message: 'no_data' },
    { name: 'RDAP_X', status: 'failed', entities: 'example.com', status_message: 'fetch_failed' },
  ],
  stage_errors: [],
  results: {
    services: [
      { name: 'DOMAIN_WHOIS', entity: 'example.com', success: true, record_count: 2, data: { registrar: 'IANA' }, sources: [] },
    ],
  },
};

describe('SearchCard entity <-> service hover', () => {
  it('lights the services called for a hovered entity and dims the others', () => {
    render(<SearchCard query="q" snapshot={snap} defaultExpanded />);
    // the entity row in the ENTITIES panel
    const pill = screen.getAllByTitle('Open Domain profile')[0].closest('span');
    fireEvent.mouseOver(pill);
    const card = (name) => screen.getAllByText(name).map((n) => n.closest('.group\\/svc')).find(Boolean);
    expect(card('DOMAIN_WHOIS').className).toContain('ring-neon-cyan');
    expect(card('BREACH_LOOKUP').className).toContain('ring-neon-cyan');
    expect(card('PERSON_SEARCH').className).toContain('opacity-40');
    fireEvent.mouseLeave(pill);
    expect(card('PERSON_SEARCH').className).not.toContain('opacity-40');
  });

  it('shows each service with its own real status, never folding empty/gated into failed', () => {
    const { container } = render(<SearchCard query="q" snapshot={snap} defaultExpanded />);
    const text = container.textContent;
    expect(text).toContain('needs key');
    expect(text).toContain('empty');
    expect(text).toContain('failed');
    expect(text).toContain('fetch failed');
    expect(text).toContain('querying rayan chouial');
    // a running service carries the live spinner
    const running = screen.getAllByText('PERSON_SEARCH').map((n) => n.closest('.group\\/svc')).find(Boolean);
    expect(within(running).getAllByRole('status').length).toBeGreaterThan(0);
  });

  it('renders a raw result as a code block with a copy control', () => {
    render(<SearchCard query="q" snapshot={snap} />);
    expect(screen.getByLabelText('Copy payload')).toBeTruthy();
    expect(screen.getByText(/json · 3 lines/i)).toBeTruthy();
  });
});
