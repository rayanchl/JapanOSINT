import React, { useState } from 'react';
import { Link, useSearchParams } from 'react-router-dom';
import { useRecordSearch } from '../../api/searchHistory.js';
import { LuBellPlus, LuChartPie } from 'react-icons/lu';
import { useApi } from '../../hooks/useApi.js';
import { useAuthOptional } from '../../auth/AuthContext.jsx';
import { canWriteWorkspace } from '../../auth/roles.js';
import { saveAsAlertPath } from '../../utils/saveAsAlert.js';
import { useIntelItems, SINCE_PRESETS, useSinceIso } from '../../hooks/useIntel.js';
import { Page, Pill, Button, Input, Select, Segmented, Toggle, ErrorNotice, EmptyState, LoadingState, BoundNote, SectionLabel } from '../ui/kit.jsx';
import IntelItemRow from './IntelItemRow.jsx';
import { useT } from '../../i18n/index.js';

/**
 * Intel tab — Search · Recent (iOS `IntelTab` + `CrossSourceSearchView`):
 * the stored items across every source. The source catalogue is not browsed
 * here — that is Console › Sources, which this page links to; a source's own
 * item list (`/intel/sources/:id`) is reached from there.
 */
export default function IntelPage() {
  const [params, setParams] = useSearchParams();
  // Anything but `recent` is the search — including `view=sources`, the
  // catalogue tab this page used to open on, still found in old links.
  const view = params.get('view') === 'recent' ? 'recent' : 'search';
  const setView = (v) => { const p = new URLSearchParams(params); p.set('view', v); setParams(p, { replace: true }); };
  const { t } = useT();
  return (
    <Page title={t('intel.title')} subtitle={t('intel.subtitle')} wide
      actions={(
        <>
          <Link to="/console/sources" className="inline-flex items-center gap-1 text-xs text-accent hover:underline whitespace-nowrap"><LuChartPie size={13} /> {t('intel.browseSources')}</Link>
          <Segmented value={view} onChange={setView} size="md" options={[{ value: 'search', label: t('intel.search') }, { value: 'recent', label: t('intel.recent') }]} />
        </>
      )}>
      {view === 'search' && <SearchView />}
      {view === 'recent' && <RecentView />}
    </Page>
  );
}

/* ----------------------------------------------------------------- search */

function SearchView() {
  const { t } = useT();
  const [params, setParams] = useSearchParams();
  // Creating a rule needs analyst or above (alertsapi.c); a viewer is not
  // offered a button whose editor the server would refuse.
  const canAlert = canWriteWorkspace(useAuthOptional()?.role);
  const mode = params.get('mode') || 'fts';
  const q = params.get('q') || '';
  const [draft, setDraft] = useState(q);
  const [sort, setSort] = useState('relevance');
  const [semMode, setSemMode] = useState('hybrid');
  const [near, setNear] = useState(params.get('near') || '');
  const [radius, setRadius] = useState(params.get('radius_m') || '2000');
  const [view, setView] = useState('original');
  // Semantic filters (S1): source / record_type / since run INSIDE the KNN on
  // the server, bbox is a post-filter whose drops the server counts.
  const [semSource, setSemSource] = useState('');
  const [semType, setSemType] = useState('');
  const [semSince, setSemSince] = useState('');
  const [semBbox, setSemBbox] = useState('');

  const commit = (patch) => {
    const p = new URLSearchParams(params);
    for (const [k, v] of Object.entries(patch)) { if (v) p.set(k, v); else p.delete(k); }
    setParams(p, { replace: true });
  };

  const submit = (e) => {
    e?.preventDefault();
    if (mode === 'near') commit({ near: near.trim(), radius_m: radius, q: draft.trim() });
    else commit({ q: draft.trim() });
  };

  return (
    <div className="space-y-3">
      <div className="flex flex-wrap items-center gap-2">
        <Segmented value={mode} onChange={(m) => commit({ mode: m })} size="md"
          options={[{ value: 'fts', label: 'Full-text' }, { value: 'semantic', label: 'Semantic' }, { value: 'near', label: 'Nearby' }]} />
        {mode === 'fts' && <Segmented value={sort} onChange={setSort} options={[{ value: 'relevance', label: 'relevance' }, { value: 'trust', label: 'trust' }]} />}
        {mode === 'semantic' && <Segmented value={semMode} onChange={setSemMode} options={[{ value: 'hybrid', label: 'hybrid' }, { value: 'vector', label: 'vector only' }]} />}
        {/* Full-text and Nearby: both routes apply lang_view on the server
          * (httpd.c intel_lang_view), so rows carry their stored translation. */}
        {mode !== 'semantic' && <Segmented value={view} onChange={setView} options={[{ value: 'original', label: '原文' }, { value: 'translated', label: 'EN' }, { value: 'both', label: 'both' }]} />}
      </div>
      {mode === 'semantic' && (
        <div className="flex flex-wrap items-center gap-2">
          <SectionLabel>filters</SectionLabel>
          <Input mono className="w-[220px]" aria-label="Source ids, comma-separated" placeholder="source ids, comma-separated" value={semSource} onChange={(e) => setSemSource(e.target.value)} />
          <Input mono className="w-[150px]" aria-label="Record type" placeholder="record_type" value={semType} onChange={(e) => setSemType(e.target.value)} />
          <Segmented value={semSince} onChange={setSemSince} options={SINCE_PRESETS} />
          <Input mono className="w-[200px]" aria-label="Bounding box west,south,east,north" placeholder="bbox w,s,e,n" value={semBbox} onChange={(e) => setSemBbox(e.target.value)} />
        </div>
      )}
      <form onSubmit={submit} className="flex flex-wrap gap-2">
        {mode === 'near' && (
          <>
            <Input mono className="w-[200px]" aria-label="Latitude, longitude" placeholder="lat,lon" value={near} onChange={(e) => setNear(e.target.value)} />
            <Input mono className="w-[110px]" aria-label="Radius in metres" type="number" min="50" step="50" placeholder="radius m" value={radius} onChange={(e) => setRadius(e.target.value)} />
          </>
        )}
        {/* In Nearby mode q RANKS the radius by similarity when the server has
          * an embedding index (nearapi.c, meta.q_mode "semantic"), and falls
          * back to the full-text filter without one (meta.q_mode "fts"). */}
        <Input className="flex-1 min-w-[200px]" aria-label={t('intel.queryLabel')} placeholder={mode === 'semantic' ? t('intel.phSemantic') : mode === 'near' ? t('intel.phNear') : t('intel.phFts')} value={draft} onChange={(e) => setDraft(e.target.value)} />
        <Button type="submit" variant="primary">{t('intel.search')}</Button>
        {/* The committed query as a new alert rule: full-text → an FTS rule,
          * semantic → a "describe it in words" rule. Nearby has no rule form. */}
        {canAlert && mode !== 'near' && q && (
          <Link to={saveAsAlertPath(mode === 'semantic' ? { mode: 'llm', nl_query: q } : { mode: 'fts', q })} title={t('intel.saveAsAlertTitle')}>
            <Button><LuBellPlus size={13} /> {t('search.saveAsAlert')}</Button>
          </Link>
        )}
      </form>
      {mode === 'fts' && q && <FtsResults q={q} sort={sort} view={view} />}
      {mode === 'semantic' && q && <SemanticResults q={q} semMode={semMode} filters={{ source: semSource, record_type: semType, since: semSince, bbox: semBbox }} />}
      {mode === 'near' && params.get('near') && <NearResults near={params.get('near')} radius={params.get('radius_m')} q={q} view={view} />}
      {!q && mode !== 'near' && <EmptyState title={t('intel.enterQuery')}>{mode === 'semantic' ? t('intel.semanticHint') : t('intel.ftsHint')}</EmptyState>}
    </div>
  );
}

function FeedList({ feed, view, emptyTitle, noun = 'items' }) {
  const { t } = useT();
  const { items, error, loading, loadingMore, hasMore, loadMore, reload, total, totalGte, meta } = feed;
  return (
    <div className="space-y-2">
      {loading && items.length === 0 && <LoadingState />}
      {error && <ErrorNotice error={error} title={t('intel.feedFailed')} onRetry={reload} />}
      {!loading && !error && (
        <div className="flex flex-wrap items-center gap-3">
          <BoundNote shown={items.length} total={total ?? (totalGte == null && !hasMore ? items.length : null)} atLeast={totalGte} more={hasMore} noun={noun} />
          {meta?.q_applied === false && <Pill tone="danger">query NOT applied by the server</Pill>}
          {meta?.match === 'any_token' && <Pill tone="warning" title={t('intel.matchedAnyTitle')}>{t('intel.matchedAny')}</Pill>}
          {meta?.collapsed > 0 && <span className="font-mono text-[11px] text-osint-muted">{meta.collapsed} near-duplicates collapsed</span>}
          {meta?.rerank?.bounded && <span className="font-mono text-[11px] text-accent" title={meta.rerank.formula}>reranked within a window of {meta.rerank.window}</span>}
          {Array.isArray(meta?.notes) && meta.notes.map((n, i) => <Pill key={i} tone="warning">{typeof n === 'string' ? n : JSON.stringify(n)}</Pill>)}
        </div>
      )}
      {!loading && !error && items.length === 0 && <EmptyState title={emptyTitle ?? t('intel.noMatch')} />}
      {items.map((it) => <IntelItemRow key={it.uid} item={it} view={view} />)}
      {hasMore && <div className="flex justify-center"><Button busy={loadingMore} onClick={loadMore}>{t('common.loadMore')}</Button></div>}
    </div>
  );
}

function FtsResults({ q, sort, view }) {
  const feed = useIntelItems('/api/intel/search', { q, sort, total: '1', collapse: '1', limit: 50, lang_view: 'both' });
  // Recorded once the first page is in, with the server's total — the search
  // was committed when q reached the URL (submit, a link, a history re-run).
  useRecordSearch('intel', { view: 'search', mode: 'fts', q }, {
    ready: !feed.loading && !feed.error, resultCount: feed.total ?? feed.items?.length,
  });
  return <FeedList feed={feed} view={view} />;
}

export function nearParams({ near, radius, q }) {
  return { near, radius_m: radius || undefined, q: q || undefined, limit: 200, lang_view: 'both' };
}

function NearResults({ near, radius, q, view }) {
  const feed = useIntelItems('/api/intel/items', nearParams({ near, radius, q }));
  useRecordSearch('intel', { view: 'search', mode: 'near', near, radius_m: radius, q }, {
    ready: !feed.loading && !feed.error, resultCount: feed.total ?? feed.items?.length,
  });
  return (
    <div className="space-y-2">
      {feed.meta?.note && <div className="text-[11px] text-accent font-mono">{feed.meta.note}</div>}
      {q && feed.meta?.q_mode === 'semantic' && (
        <div className="text-[11px] font-mono text-osint-muted" title={feed.meta.semantic?.note}>
          ranked by similarity to “{q}” · {feed.meta.semantic?.ranked ?? 0} ranked
          {feed.meta.semantic?.unembedded > 0 && ` · ${feed.meta.semantic.unembedded} without a vector (listed after, by distance)`}
          {feed.meta.semantic?.beyond_cap > 0 && ` · ${feed.meta.semantic.beyond_cap} past the ${feed.meta.semantic.cap}-row ranking cap`}
        </div>
      )}
      {q && feed.meta?.q_mode === 'fts' && (
        <div className="text-[11px] font-mono text-osint-muted">text filter (no embedding index{feed.meta.semantic_unavailable?.error ? `: ${feed.meta.semantic_unavailable.error}` : ''})</div>
      )}
      <FeedList feed={feed} view={view} emptyTitle={q ? 'Nothing within that radius matched the text filter.' : 'Nothing stored within that radius.'} noun={feed.meta?.q_mode === 'semantic' ? 'items by similarity' : 'items by distance'} />
    </div>
  );
}

/** /api/intel/semantic URL with the S1 filters; empty ones are not sent.
 *  `since` is an ISO instant (already anchored by useSinceIso). */
export function semanticPath({ q, semMode, source, record_type: rt, since, bbox }) {
  const p = new URLSearchParams({ q, mode: semMode || 'hybrid', limit: '50' });
  const src = String(source || '').split(',').map((x) => x.trim()).filter(Boolean).join(',');
  if (src) p.set('source', src);
  if (rt?.trim()) p.set('record_type', rt.trim());
  if (since) p.set('since', since);
  if (bbox?.trim()) p.set('bbox', bbox.replace(/\s+/g, ''));
  return `/api/intel/semantic?${p.toString()}`;
}

function SemanticResults({ q, semMode, filters = {} }) {
  // The since preset is anchored once per preset change (useSinceIso), so the
  // request key does not move every render.
  const sinceAt = useSinceIso(filters.since);
  const path = semanticPath({ q, semMode, ...filters, since: sinceAt });
  const { data, error, loading, reload } = useApi(path, { deps: [path] });
  const rows = Array.isArray(data?.data) ? data.data : [];
  const meta = data?.meta;
  const cov = error?.body?.meta?.coverage || meta?.coverage;
  useRecordSearch('intel', { view: 'search', mode: 'semantic', q }, {
    ready: !loading && !error && Boolean(data), resultCount: rows.length,
  });
  return (
    <div className="space-y-2">
      {loading && <LoadingState label="Embedding the query…" />}
      {error && (
        <ErrorNotice error={error} title={error.status === 503 ? 'Semantic search is unavailable on this server' : 'Semantic search failed'} onRetry={reload}>
          {error.status === 503 && 'The embedding pod is not configured or has not built an index yet. This is not an empty result.'}
          {cov && <div className="font-mono mt-1 text-[10px]">coverage: {JSON.stringify(cov)}</div>}
        </ErrorNotice>
      )}
      {meta && (
        <div className="flex flex-wrap gap-2 items-center">
          <BoundNote shown={meta.shown} total={meta.total} noun="semantic hits" />
          <span className="font-mono text-[11px] text-osint-muted">{meta.mode} · vector {meta.vector_hits}{meta.fts_hits != null ? ` · fts ${meta.fts_hits}` : ''} · {meta.embed_ms} ms embed · {meta.total_ms} ms</span>
          {meta.tenant_withheld > 0 && <Pill tone="warning">{meta.tenant_withheld} withheld (other tenants)</Pill>}
          {meta.filters?.in_knn?.length > 0 && <span className="font-mono text-[11px] text-osint-muted">in KNN: {meta.filters.in_knn.join(', ')}</span>}
          {meta.filters?.dropped_total > 0 && (
            <Pill tone="warning" title={meta.filters.post_note}>
              {meta.filters.dropped_total} of the k nearest dropped by {meta.filters.post?.join(', ') || 'post-filters'}
            </Pill>
          )}
        </div>
      )}
      {!loading && !error && data && rows.length === 0 && <EmptyState title="No semantic match." />}
      {rows.map((it) => <IntelItemRow key={it.uid} item={it} />)}
    </div>
  );
}

/* ----------------------------------------------------------------- recent */

function RecentView() {
  const [since, setSince] = useState('24h');
  const [rt, setRt] = useState('');
  const [geo, setGeo] = useState(false);
  const [lang, setLang] = useState('');
  const [view, setView] = useState('original');
  const sinceAt = useSinceIso(since);
  // has_geom takes yes|no on the server (intelapi.c); '1' matched neither and
  // the "geolocated only" toggle silently filtered nothing.
  const feed = useIntelItems('/api/intel/items', {
    since: sinceAt, record_type: rt.trim() || undefined, has_geom: geo ? 'yes' : undefined,
    lang: lang || undefined, limit: 50, total: '1', lang_view: 'both',
  });
  return (
    <div className="space-y-3">
      <div className="flex flex-wrap items-center gap-2">
        <SectionLabel>since</SectionLabel>
        <Segmented value={since} onChange={setSince} options={SINCE_PRESETS} />
        <Input className="w-[150px]" aria-label="Record type" placeholder="record_type" value={rt} onChange={(e) => setRt(e.target.value)} />
        <Select value={lang} onChange={(e) => setLang(e.target.value)}><option value="">any language</option><option value="ja">ja</option><option value="en">en</option></Select>
        <Toggle on={geo} onChange={setGeo} label="geolocated only" />
        <Segmented value={view} onChange={setView} options={[{ value: 'original', label: '原文' }, { value: 'translated', label: 'EN' }, { value: 'both', label: 'both' }]} />
      </div>
      <FeedList feed={feed} view={view} emptyTitle="Nothing stored in this window." />
    </div>
  );
}
