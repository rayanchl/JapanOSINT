import { describe, it, expect, afterEach, vi } from 'vitest';
import { render as rtlRender, screen, cleanup, fireEvent, within } from '@testing-library/react';
import { MemoryRouter } from 'react-router';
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
  it('a hovered entity rings its own tags in the accent, never its row or its services', () => {
    render(<SearchCard query="q" snapshot={snap} defaultExpanded />);
    // the entity pill in the ENTITIES panel
    const pill = screen.getAllByTitle('Open Domain profile')[0].closest('span');
    fireEvent.mouseOver(pill);
    expect(pill.className).toContain('ring-accent');
    expect(pill.className).not.toMatch(/cyan|blue|sky/);
    // the row around it takes no highlight
    expect(pill.closest('.group\\/ent').className).not.toMatch(/ring-|hover:bg/);
    // the same entity in a service card is its one counterpart
    const mini = screen.getAllByText('example.com').map((n) => n.closest('span.rounded-lg'))
      .filter((n) => n && n.closest('.group\\/svc'));
    expect(mini.length).toBeGreaterThan(0);
    mini.forEach((m) => expect(m.className).toContain('ring-accent'));
    // services are neither lit nor dimmed
    const card = (name) => screen.getAllByText(name).map((n) => n.closest('.group\\/svc')).find(Boolean);
    for (const n of ['DOMAIN_WHOIS', 'BREACH_LOOKUP', 'PERSON_SEARCH']) {
      expect([...card(n).classList].some((k) => ['ring-accent', 'opacity-40'].includes(k) || k.startsWith('ring-neon'))).toBe(false);
    }
    document.querySelectorAll('.group\\/ent span.font-mono').forEach((t) => expect(t.className).not.toContain('ring-accent'));
    fireEvent.mouseLeave(pill);
    expect(pill.className).not.toContain('ring-accent');
  });

  it('a hovered service tag in an entity row rings that tag only, not the entity', () => {
    render(<SearchCard query="q" snapshot={snap} defaultExpanded />);
    const row = screen.getAllByTitle('Open Domain profile')[0].closest('.group\\/ent');
    const tags = within(row).getAllByText('DOMAIN_WHOIS').map((n) => n.closest('span'));
    const tag = tags[0];
    fireEvent.mouseOver(tag);
    expect(tag.className).toContain('ring-accent');
    const pill = within(row).getByTitle('Open Domain profile').closest('span');
    expect(pill.className).not.toContain('ring-accent');
    expect(row.className).not.toMatch(/ring-/);
    // the service's own card is not lit either
    const card = screen.getAllByText('DOMAIN_WHOIS').map((n) => n.closest('.group\\/svc')).find(Boolean);
    expect(card.classList.contains('ring-accent')).toBe(false);
    // and no element anywhere carries two highlight rings
    expect(document.querySelectorAll('.ring-accent').length).toBe(1);
    fireEvent.mouseLeave(tag);
    expect(tag.className).not.toContain('ring-accent');
  });

  it('pivots with an eye button, keeping its name', () => {
    const onPivot = vi.fn();
    render(<SearchCard query="q" snapshot={snap} defaultExpanded onPivot={onPivot} />);
    const btn = screen.getAllByLabelText('Pivot on example.com')[0];
    expect(btn.getAttribute('title')).toBe('Pivot — run a new investigation on this entity');
    expect(btn.textContent).not.toContain('⤳');
    expect(btn.querySelector('svg')).toBeTruthy();
    fireEvent.click(btn);
    expect(onPivot).toHaveBeenCalledWith('example.com');
  });

  it('drops the green "services were called" dot from entity rows', () => {
    render(<SearchCard query="q" snapshot={snap} defaultExpanded />);
    expect(screen.queryByTitle('Services were called for this entity')).toBeNull();
    expect(screen.getAllByTitle('services called for this entity').length).toBeGreaterThan(0);
  });

  it('collapses the outcome pills to icon + count with the label kept for readers', () => {
    render(<SearchCard query="q" snapshot={snap} />);
    for (const [n, label] of [[1, 'empty'], [1, 'need a key'], [1, 'failed']]) {
      const pill = screen.getByTitle(`${n} ${label}`);
      expect(pill.getAttribute('tabindex')).toBe('0');
      expect(pill.querySelector('svg')).toBeTruthy();
      expect(pill.textContent).toBe(`${n} ${label}`);
      const reveal = pill.querySelector('.grid');
      expect(reveal.className).toContain('grid-cols-[0fr]');
      expect(reveal.className).toContain('group-hover/stat:grid-cols-[1fr]');
      expect(reveal.className).toContain('group-focus-visible/stat:grid-cols-[1fr]');
      expect(reveal.className).toContain('ease-in-out');
    }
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

  it('a running service shows one running clue: the spinner before its name, no trailing pill', () => {
    render(<SearchCard query="q" snapshot={snap} defaultExpanded />);
    const running = screen.getAllByText('PERSON_SEARCH').map((n) => n.closest('.group\\/svc')).find(Boolean);
    const spinners = within(running).getAllByRole('status');
    expect(spinners).toHaveLength(1);
    const name = within(running).getByText('PERSON_SEARCH');
    expect(spinners[0].compareDocumentPosition(name) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(within(running).queryByText('running')).toBeNull();
    // a finished one still carries its status pill
    const done = screen.getAllByText('DOMAIN_WHOIS').map((n) => n.closest('.group\\/svc')).find(Boolean);
    expect(within(done).getByText('done')).toBeTruthy();
  });

  it('the running pipeline stage reads in the primary text colour, pulsing, never cyan', () => {
    render(<SearchCard query="q" snapshot={snap} defaultExpanded />);
    const stage = screen.getAllByText('Running services').find((n) => n.parentElement.className.includes('items-baseline'));
    expect(stage.className).toContain('animate-pulse');
    expect(stage.parentElement.className).toContain('text-osint-text');
    expect(stage.parentElement.className).not.toMatch(/cyan|blue|accent-alt/);
  });

  it('renders a raw result as a code block with a copy control', () => {
    render(<SearchCard query="q" snapshot={snap} />);
    expect(screen.getByLabelText('Copy payload')).toBeTruthy();
    expect(screen.getByText(/json · 3 lines/i)).toBeTruthy();
  });
});
