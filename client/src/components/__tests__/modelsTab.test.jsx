// Admin › Models (core/modelsapi.c): the tab must offer every generating
// model the SERVER lists, keep the embedding model locked, ask before a
// switch, and send the choice as PUT /api/admin/models/:role?model=<file>.
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, fireEvent, screen, waitFor, within } from '@testing-library/react';
import ModelsTab, { fileSize, choicesFor } from '../console/ModelsTab.jsx';

const realFetch = globalThis.fetch;
afterEach(() => { cleanup(); globalThis.fetch = realFetch; vi.restoreAllMocks(); });

const json = (status, body) => new Response(JSON.stringify(body), { status, headers: { 'content-type': 'application/json' } });
function mock(handler) {
  const calls = [];
  globalThis.fetch = vi.fn(async (input, init = {}) => {
    const url = typeof input === 'string' ? input : input.url;
    const method = init.method || 'GET';
    calls.push({ url, method });
    return handler(url, method);
  });
  return calls;
}

const listing = (sw = { state: 'idle' }) => ({
  switchable: true,
  models_dir: '/srv/models',
  roles: [
    { role: 'main', label: 'Main model', purpose: 'Search analysis', active: 'big-27b.gguf', selected: 'big-27b.gguf', switchable: true },
    { role: 'suggest', label: 'Suggest model', purpose: 'Suggestions', active: 'tiny.gguf', selected: 'tiny.gguf', switchable: true },
    { role: 'embed', label: 'Embedding model', purpose: 'Vectors', active: 'bge.gguf', selected: 'bge.gguf', switchable: false, locked_reason: 'the stored vectors were made by this model' },
  ],
  models: [
    { file: 'bge.gguf', size_bytes: 635000000, used_by: ['embed'] },
    { file: 'big-27b.gguf', size_bytes: 15700000000, used_by: ['main'] },
    { file: 'mid-12b.gguf', size_bytes: 7300000000, used_by: [] },
    { file: 'tiny.gguf', size_bytes: 986000000, used_by: ['suggest'] },
  ],
  switch: sw,
});

describe('model helpers', () => {
  it('prints file sizes', () => {
    expect(fileSize(15700000000)).toBe('15.7 GB');
    expect(fileSize(986000000)).toBe('986 MB');
    expect(fileSize(undefined)).toBe('—');
  });
  it('never offers the embedding file, and offers nothing for a locked role', () => {
    const l = listing();
    expect(choicesFor(l.roles[0], l.models).map((m) => m.file)).toEqual(['big-27b.gguf', 'mid-12b.gguf', 'tiny.gguf']);
    expect(choicesFor(l.roles[2], l.models)).toEqual([]);
  });
});

describe('ModelsTab', () => {
  it('lists every model per role, locks embedding, and switches after confirming', async () => {
    const calls = mock((url, method) => {
      if (method === 'PUT') return json(202, listing({ state: 'switching', role: 'main', model: 'mid-12b.gguf', elapsed_s: 0 }));
      return json(200, listing());
    });
    render(<ModelsTab />);
    const main = await screen.findByTestId('model-role-main');
    expect(within(main).getByText(/running big-27b\.gguf · 15\.7 GB/)).toBeTruthy();
    const select = within(main).getByLabelText('Main model file');
    expect([...select.options].map((o) => o.value)).toEqual(['big-27b.gguf', 'mid-12b.gguf', 'tiny.gguf']);

    const embed = screen.getByTestId('model-role-embed');
    expect(within(embed).queryByRole('combobox')).toBeNull();
    expect(within(embed).getByText(/stored vectors/)).toBeTruthy();

    // Nothing is sent until the operator has both picked and confirmed.
    const sw = within(main).getByText('Switch');
    expect(sw.closest('button').disabled).toBe(true);
    fireEvent.change(select, { target: { value: 'mid-12b.gguf' } });
    fireEvent.click(within(main).getByText('Switch'));
    expect(calls.some((c) => c.method === 'PUT')).toBe(false);
    fireEvent.click(await screen.findByText('Switch model'));
    await waitFor(() => expect(calls.some((c) => c.method === 'PUT'
      && c.url.endsWith('/api/admin/models/main?model=mid-12b.gguf'))).toBe(true));
    await screen.findByText(/loading mid-12b\.gguf/);
  });

  it('shows why a failed switch failed, and the server reason when switching is off', async () => {
    mock(() => json(200, { ...listing({ state: 'failed', role: 'main', model: 'mid-12b.gguf', detail: 'failed: mid-12b.gguf did not load; big-27b.gguf is running again' }) }));
    render(<ModelsTab />);
    await screen.findByText(/big-27b\.gguf is running again/);
    cleanup();
    mock(() => json(200, { switchable: false, reason: 'this server was not started by launch.sh', roles: [], models: [], switch: { state: 'idle' } }));
    render(<ModelsTab />);
    await screen.findByText(/not started by launch\.sh/);
  });
});
