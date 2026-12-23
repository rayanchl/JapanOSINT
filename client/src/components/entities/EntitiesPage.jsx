import React from 'react';
import { useNavigate, useSearchParams } from 'react-router';
import { LuDownload, LuNetwork, LuSearchX } from 'react-icons/lu';
import { useEntitySearch } from '../../hooks/useSearch.js';
import { IdentityBadge } from './identity.jsx';
import { recordSearch, useRecordSearch } from '../../api/searchHistory.js';
import { downloadExport } from '../../hooks/useCases.js';
import { errorMessage } from '../../api/client.js';
import { Page, Toolbar, SearchInput, Toggle, Button, Card, ErrorNotice, EmptyState, LoadingState } from '../ui/kit.jsx';
import EntityTypeChip from '../ui/EntityTypeChip.jsx';

/** Entities landing — FTS search across the unified entity graph (collector
 *  NER + OSINT-search discoveries). Kanji-substring works (kuromoji FTS).
 *  `/entities?q=…` pre-fills the box (saved-search runs and deep links). */
export default function EntitiesPage() {
  const navigate = useNavigate();
  const [params] = useSearchParams();
  const [q, setQ] = React.useState(() => params.get('q') || '');
  // A new ?q= (deep link, history re-run) pre-fills the box: derived while rendering.
  const [seenParams, setSeenParams] = React.useState(params);
  if (seenParams !== params) {
    setSeenParams(params);
    const pq = params.get('q');
    if (pq != null && pq !== '') setQ(pq);
  }
  // Hybrid = FTS + the entity vector index fused by RRF (?mode=hybrid,
  // entityapi.c). Off by default: it embeds the query on every settled
  // keystroke, and the plain FTS answer is what this box always gave.
  const [hybrid, setHybrid] = React.useState(false);
  const { results, loading, error, resolved, meta } = useEntitySearch(q, undefined, hybrid ? 'hybrid' : undefined);
  const arms = meta?.arms;
  // GET /api/export/entities?q= — every matching entity (full-text, the
  // export's own filter), not just the results on screen; the server states
  // its row cap in the file. Wired 2026-11-07; there was no UI for it.
  const [exportState, setExportState] = React.useState({ busy: false, error: null });
  const exportEntities = async () => {
    setExportState({ busy: true, error: null });
    try { await downloadExport('entities', { q: q.trim() || undefined }, 'csv'); setExportState({ busy: false, error: null }); }
    catch (e) { setExportState({ busy: false, error: errorMessage(e) }); }
  };
  // The box searches as you type, so a keystroke is never recorded. A search
  // is committed by Enter, by opening a result, or by arriving with ?q= (a
  // link, a history or saved-search re-run) once its results are in.
  const settled = !loading && !error && q.trim() !== '' && resolved === q.trim();
  const commit = () => { if (settled) recordSearch('entity', { q: q.trim() }, results.length); };
  const arrivedQ = params.get('q') || '';
  useRecordSearch('entity', { q: arrivedQ.trim() }, {
    enabled: arrivedQ.trim() !== '' && q.trim() === arrivedQ.trim(),
    ready: settled, resultCount: results.length,
  });

  let armsNote = null;
  if (hybrid && !loading && !error) {
    if (arms) {
      armsNote = arms.mode === 'hybrid'
        ? `fused ${arms.fusion || 'rrf'}: full-text ${arms.fts?.hits ?? 0} hit(s)${arms.fts?.total != null ? ` of ${arms.fts.total}` : ''}, vector ${arms.vector?.hits ?? 0} hit(s) — each arm's top ${arms.window ?? '?'}`
        : `vector arm not used${(arms.vector?.error ?? arms.vector?.reason) ? ` — ${arms.vector.error ?? arms.vector.reason}` : ''}; this is the plain full-text answer`;
    } else if (meta) {
      armsNote = `the server answered without a vector arm${meta.note ? ` — ${meta.note}` : ''}; this is the plain full-text answer`;
    }
  }

  return (
    <Page
      title="Entities"
      subtitle="Every person, org, domain, IP, vessel and location linked across all sources."
      actions={(
        <Button busy={exportState.busy} onClick={exportEntities}>
          <LuDownload size={13} aria-hidden="true" />
          {q.trim() ? 'Export matching entities (CSV)' : 'Export all entities (CSV)'}
        </Button>
      )}
    >
      <Toolbar>
        <SearchInput
          value={q}
          onChange={(e) => setQ(e.target.value)}
          onKeyDown={(e) => { if (e.key === 'Enter') commit(); }}
          placeholder="search entities (kanji or romaji)…"
          aria-label="Search entities"
        />
        <Toggle on={hybrid} onChange={setHybrid} label="Also match by meaning" />
      </Toolbar>
      {exportState.error && <ErrorNotice title="Export refused" error={exportState.error} />}
      {armsNote && <div className="text-caption text-osint-muted font-mono">{armsNote}</div>}

      {loading && <LoadingState label="Searching…" />}

      {/* A search that could not be run says so. Rendering it as an empty
        * result list would be a claim about the corpus we never obtained. */}
      {!loading && error && (
        <ErrorNotice title="Entity search failed" error={error}>Not a statement that nothing matched.</ErrorNotice>
      )}

      {/* No entity matched every word, so the server answered entities that
        * match ANY of them (filters.match = "any_token"): a weaker match. */}
      {!loading && !error && meta?.filters?.match === 'any_token' && results.length > 0 && (
        <div className="text-caption text-accent">
          Matched any word: no entity matched every word of the query, so these match at least one.
        </div>
      )}

      {results.length > 0 && (
        <Card padded={false}>
          <ul className="divide-y divide-osint-border">
            {results.map((e) => (
              <li key={e.entity_id}>
                <button
                  type="button"
                  onClick={() => { commit(); navigate(`/entities/${encodeURIComponent(String(e.type).toLowerCase())}/${encodeURIComponent(e.entity_id)}`); }}
                  className="w-full flex items-center gap-3 text-left px-3 py-2.5 hover:bg-osint-panel transition-colors"
                >
                  <EntityTypeChip type={e.type} />
                  <span className="text-sm text-osint-text flex-1 truncate">{e.value}</span>
                  <IdentityBadge identity={e.identity ?? null} />
                  <span className="text-caption font-mono text-osint-muted tabular-nums">{e.mention_count} mentions</span>
                </button>
              </li>
            ))}
          </ul>
        </Card>
      )}
      {!loading && !error && q && results.length === 0 && (
        <EmptyState icon={<LuSearchX />} title="No matching entities.">
          Try the other script (kanji or romaji), or also match by meaning.
        </EmptyState>
      )}
      {!q && !loading && (
        <EmptyState icon={<LuNetwork />} title="Search the entity graph.">
          People, organisations, domains, IPs, vessels and places extracted from every source and from your investigations.
        </EmptyState>
      )}
    </Page>
  );
}
