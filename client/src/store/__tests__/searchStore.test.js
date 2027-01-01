import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';
import { attachRun, getRun, resetSearchStore } from '../searchStore.js';

let streams;
class FakeEventSource {
  static CLOSED = 2;
  constructor(url) { this.url = url; this.on = {}; this.readyState = 1; streams.push(this); }
  addEventListener(type, fn) { this.on[type] = fn; }
  close() { this.readyState = 2; }
}
const reply = (body, status = 200) => new Response(JSON.stringify(body), { status });
const snap = (phase) => ({ request_id: 'r1', query: 'x', phase, stream_key: 'k' });
const flush = () => new Promise((r) => { setTimeout(r, 0); });

async function loseStream(es) {
  for (let i = 0; i < 3; i += 1) es.on.error();
  await flush();
}

beforeEach(() => {
  streams = [];
  vi.stubGlobal('EventSource', FakeEventSource);
  resetSearchStore();
});
afterEach(() => { resetSearchStore(); vi.unstubAllGlobals(); });

describe('a run whose progress stream was lost', () => {
  it('shows the finished result when it is opened again', async () => {
    let phase = 'services';
    vi.stubGlobal('fetch', vi.fn(async () => reply(snap(phase))));
    await attachRun('r1');
    await loseStream(streams[0]);
    expect(getRun('r1').status).toBe('error');

    phase = 'completed';
    await attachRun('r1');
    expect(getRun('r1').status).toBe('completed');
  });

  it('gets a new stream when it is still running', async () => {
    vi.stubGlobal('fetch', vi.fn(async () => reply(snap('services'))));
    await attachRun('r1');
    await loseStream(streams[0]);
    await attachRun('r1');
    expect(streams).toHaveLength(2);
    expect(getRun('r1')).toMatchObject({ status: 'running', error: null });
  });

  it('stays an error, and says why, when the server still does not answer', async () => {
    vi.stubGlobal('fetch', vi.fn(async () => reply(snap('services'))));
    await attachRun('r1');
    await loseStream(streams[0]);
    fetch.mockImplementation(async () => reply({}, 502));
    await expect(attachRun('r1')).rejects.toThrow('HTTP 502');
    expect(getRun('r1').status).toBe('error');
  });

  it('leaves a run with a live stream alone', async () => {
    vi.stubGlobal('fetch', vi.fn(async () => reply(snap('services'))));
    await attachRun('r1');
    await attachRun('r1');
    expect(fetch).toHaveBeenCalledTimes(1);
    expect(streams).toHaveLength(1);
  });
});

describe('resetSearchStore', () => {
  it('closes streams, and an answer already in flight does not bring its run back', async () => {
    let answer;
    vi.stubGlobal('fetch', vi.fn(async () => reply(snap('services'))));
    await attachRun('r1');
    fetch.mockImplementation(() => new Promise((r) => { answer = r; }));
    const late = attachRun('r2');
    resetSearchStore();
    expect(streams[0].readyState).toBe(2);
    answer(reply({ ...snap('services'), request_id: 'r2' }));
    expect(await late).toBeNull();
    expect(getRun('r1')).toBeNull();
    expect(getRun('r2')).toBeNull();
    expect(streams).toHaveLength(1);
  });
});
