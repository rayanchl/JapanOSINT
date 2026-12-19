import { describe, it, expect } from 'vitest';
import { serviceStatusView, callStatus, statusCounts, messageText } from '../serviceStatus.js';
import { heldDelay, spinnerFrame, SPINNER_GLYPHS, statusView } from '../../ui/liveStatus.js';

describe('service status mapping (rule 1: outcomes stay distinct)', () => {
  it('gives empty, gated, failed and skipped their own label and tone', () => {
    const v = (status, extra = {}) => serviceStatusView({ status, ...extra });
    expect(v('empty', { status_message: 'no_data' })).toMatchObject({ label: 'empty', tone: 'neutral', note: 'nothing found', settled: true });
    expect(v('gated', { status_message: 'needs_credential' })).toMatchObject({ label: 'needs key', tone: 'warning', note: 'needs an API key' });
    expect(v('failed', { status_message: 'fetch_failed' })).toMatchObject({ label: 'failed', tone: 'danger', note: 'fetch failed' });
    expect(v('skipped', { status_message: 'not_implemented' })).toMatchObject({ label: 'skipped', note: 'not implemented' });
    const labels = ['completed', 'empty', 'gated', 'failed', 'skipped'].map((s) => v(s).label);
    expect(new Set(labels).size).toBe(5);
  });
  it('only a running service is live; pending is a queued dot', () => {
    expect(serviceStatusView({ status: 'running', status_message: 'querying example.com' })).toMatchObject({ live: true, glyph: 'spin', note: 'querying example.com' });
    expect(serviceStatusView({ status: 'pending' })).toMatchObject({ live: false, glyph: 'dot', label: 'queued' });
    expect(serviceStatusView({})).toMatchObject({ status: 'pending' });
  });
  it('counts results only when there are some', () => {
    expect(serviceStatusView({ status: 'completed', results_count: 3 }).note).toBe('3 results');
    expect(serviceStatusView({ status: 'completed', results_count: 0 }).note).toBe('');
  });
  it('keeps an unknown status as its own word instead of guessing', () => {
    expect(statusView('throttled')).toMatchObject({ status: 'throttled', label: 'throttled', tone: 'neutral' });
    expect(messageText('rate_limited')).toBe('rate limited');
  });
  it('maps a results call the way pipeline.c does', () => {
    expect(callStatus({ success: true })).toBe('completed');
    expect(callStatus({ success: false, error: 'no_data' })).toBe('empty');
    expect(callStatus({ success: false, error: 'needs_credential' })).toBe('gated');
    expect(callStatus({ success: false, error: 'service_error' })).toBe('failed');
  });
  it('reads the judged outcome before success when the server sends one', () => {
    expect(callStatus({ success: true, outcome: 'not_obtained', outcome_why: 'refused' })).toBe('failed');
    expect(callStatus({ success: true, outcome: 'empty' })).toBe('empty');
    expect(callStatus({ success: false, outcome: 'not_obtained', outcome_why: 'not_configured' })).toBe('gated');
    expect(callStatus({ success: false, outcome: 'data' })).toBe('completed');
  });
  it('counts statuses, folding the error alias into failed', () => {
    const c = statusCounts([{ status: 'running' }, { status: 'error' }, { status: 'failed' }, { status: 'gated' }, { status: 'weird' }]);
    expect(c).toMatchObject({ running: 1, failed: 2, gated: 1, other: 1 });
  });
});

describe('live indicator timing', () => {
  it('holds a status for the minimum time, then lets the next through', () => {
    expect(heldDelay(1000, 1200, 900)).toBe(700);
    expect(heldDelay(1000, 2500, 900)).toBe(0);
  });
  it('cycles the Claude glyphs forward then back', () => {
    const frames = Array.from({ length: 12 }, (_, i) => spinnerFrame(i));
    expect(frames.slice(0, 6)).toEqual(SPINNER_GLYPHS);
    expect(frames.slice(6, 10)).toEqual([...SPINNER_GLYPHS].reverse().slice(1, 5));
    expect(spinnerFrame(10)).toBe(SPINNER_GLYPHS[0]);
  });
});
