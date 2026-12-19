import React, { useState } from 'react';
import { LuRefreshCw } from 'react-icons/lu';
import { api, ApiError } from '../../api/client.js';
import { useApi } from '../../hooks/useApi.js';
import { useAuth } from '../../auth/AuthContext.jsx';
import { Page, Section, Button, Input, ErrorNotice, LoadingState } from '../ui/kit.jsx';

/**
 * Server readouts: routes the server answers that had no web UI (audit
 * 2026-12-12, "unfinished"): entity stats, the record-type vocabulary, source
 * categories, a story by id, breach search and the Prometheus metrics. Each
 * answer is shown exactly as the server sent it (pretty-printed JSON or the
 * raw text), with no interpretation, so nothing here can say more than the
 * server did. A refusal is shown as the server's refusal.
 */

function refusalTitle(e, what) {
  if (e instanceof ApiError && e.status === 403) return `The server refused this account for ${what} (403)`;
  return `Could not read ${what}`;
}

export function Raw({ value }) {
  if (value == null) return null;
  const text = typeof value === 'string' ? value : JSON.stringify(value, null, 2);
  return (
    <pre className="m-0 p-3 text-[11px] font-mono text-osint-text whitespace-pre-wrap break-all max-h-96 overflow-auto" data-testid="raw">{text}</pre>
  );
}

function Readout({ label, path, note, enabled = true }) {
  const { data, error, loading, reload } = useApi(path, { enabled });
  return (
    <Section label={label} right={<Button size="sm" variant="ghost" onClick={() => reload()} aria-label={`Reload ${label}`}><LuRefreshCw size={12} /></Button>} padded={false}>
      <div className="px-3 pt-2 text-[11px] text-osint-muted">GET <span className="font-mono">{path}</span>{note ? ` · ${note}` : ''}</div>
      {loading && !data && <LoadingState />}
      {error && <div className="p-2"><ErrorNotice error={error} title={refusalTitle(error, label)} onRetry={reload} /></div>}
      {!error && <Raw value={data} />}
    </Section>
  );
}

/** One request on demand (a form), its answer shown raw. */
function Lookup({ label, placeholder, build, note }) {
  const [v, setV] = useState('');
  const [state, setState] = useState({ busy: false, data: null, error: null });
  const go = async (e) => {
    e.preventDefault();
    if (!v.trim()) return;
    setState({ busy: true, data: null, error: null });
    try { setState({ busy: false, data: await api.get(build(v.trim())), error: null }); }
    catch (err) { setState({ busy: false, data: null, error: err }); }
  };
  return (
    <Section label={label} padded={false}>
      {note && <div className="px-3 pt-2 text-[11px] text-osint-muted">{note}</div>}
      <form className="flex gap-2 p-3" onSubmit={go}>
        <Input aria-label={label} className="flex-1" placeholder={placeholder} value={v} onChange={(e) => setV(e.target.value)} />
        <Button type="submit" size="sm" busy={state.busy} disabled={!v.trim()}>Ask</Button>
      </form>
      {state.error && <div className="px-2 pb-2"><ErrorNotice error={state.error} title={refusalTitle(state.error, label)} /></div>}
      <Raw value={state.data} />
    </Section>
  );
}

export default function ServerReadoutsPage() {
  const auth = useAuth();
  const operator = auth?.isPlatformAdmin === true;
  return (
    <Page title="Server readouts" subtitle="Answers from server routes that have no dedicated screen yet, shown exactly as returned.">
      <Readout label="Entity stats" path="/api/entities/stats" />
      <Readout label="Record-type vocabulary" path="/api/vocab" note="grouped from the stored items; cached on the server" />
      <Readout label="Source categories" path="/api/sources/categories" />
      <Lookup label="Story" placeholder="story id" build={(id) => `/api/stories/${encodeURIComponent(id)}`} />
      {operator && (
        <>
          <Lookup
            label="Breach search"
            placeholder="email, domain or username"
            note="Platform operators only. Metadata only: the server never returns leaked secrets on this route."
            build={(q) => `/api/breach/search?q=${encodeURIComponent(q)}`}
          />
          <Readout label="Metrics" path="/api/metrics" note="Prometheus text format, platform operators only" />
        </>
      )}
    </Page>
  );
}
