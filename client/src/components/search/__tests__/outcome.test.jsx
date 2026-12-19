// The server's judged outcome and provenance block reach the screen: an honest
// empty and a refusal no longer both read as a red "no data".
import { describe, it, expect, afterEach } from 'vitest';
import React from 'react';
import { render, screen, cleanup } from '@testing-library/react';
import { OutcomeText, ProvenanceLine, outcomeOf } from '../Outcome.jsx';

afterEach(cleanup);

describe('OutcomeText', () => {
  it('keeps data, empty and not_obtained apart', () => {
    const { rerender } = render(<OutcomeText result={{ outcome: 'data', success: true }} />);
    expect(screen.getByTestId('outcome').dataset.outcome).toBe('data');
    rerender(<OutcomeText result={{ outcome: 'empty', success: false }} />);
    expect(screen.getByTestId('outcome').dataset.outcome).toBe('empty');
    expect(screen.getByTestId('outcome').textContent).toBe('empty');
    expect(screen.getByTestId('outcome').className).not.toMatch(/red/);
    rerender(<OutcomeText result={{ outcome: 'not_obtained', outcome_why: 'refused', success: false }} />);
    expect(screen.getByTestId('outcome').dataset.outcome).toBe('not_obtained');
    expect(screen.getByTestId('outcome').textContent).toBe('not obtained (refused by the upstream)');
  });

  it('reads only the judged outcome: success alone is not an outcome', () => {
    render(<OutcomeText result={{ success: true, jo_outcome: 'data' }} />);
    expect(screen.getByTestId('outcome').dataset.outcome).toBe('unreported');
    expect(screen.getByTestId('outcome').textContent).toBe('outcome not reported');
  });

  it('prints a reason it does not know as the server sent it', () => {
    render(<OutcomeText result={{ outcome: 'not_obtained', outcome_why: 'bot_wall' }} />);
    expect(screen.getByTestId('outcome').textContent).toBe('not obtained (bot_wall)');
    expect(outcomeOf({ outcome: 'weird' }).label).toBe('weird');
  });
});

describe('ProvenanceLine', () => {
  it('shows how, host, status, time (UTC) and evidence', () => {
    render(<ProvenanceLine provenance={{ obtained: 'live_query', host: 'api.example.org', http_status: 200, observed_at: '2026-12-10T01:02:03Z', is_evidence: true }} />);
    const t = screen.getByTestId('provenance').textContent;
    expect(t).toContain('obtained: live query');
    expect(t).toContain('host: api.example.org');
    expect(t).toContain('HTTP: 200');
    expect(t).toContain('at: 2026-12-10 01:02:03 UTC');
    expect(t).toContain('evidence: yes');
  });

  it('prints what is not known as unknown', () => {
    render(<ProvenanceLine provenance={{ obtained: 'unknown', host: null, http_status: null, observed_at: null, is_evidence: false }} />);
    const t = screen.getByTestId('provenance').textContent;
    expect(t).toBe('obtained: unknownhost: unknownHTTP: unknownat: unknownevidence: no');
  });

  it('says so when the block is missing', () => {
    render(<ProvenanceLine provenance={undefined} />);
    expect(screen.getByTestId('provenance').textContent).toBe('provenance: not reported');
  });
});
