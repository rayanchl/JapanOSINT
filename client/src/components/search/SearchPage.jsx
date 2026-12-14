import React, { useCallback, useEffect, useRef, useState } from 'react';
import { useNavigate, useSearchParams } from 'react-router-dom';
import { LuBellPlus, LuHistory, LuSearch, LuSparkles } from 'react-icons/lu';
import { useAuthOptional } from '../../auth/AuthContext.jsx';
import { canWriteWorkspace } from '../../auth/roles.js';
import { saveAsAlertPath } from '../../utils/saveAsAlert.js';
import { useSearchStore, useSearchSuggestions } from '../../hooks/useSearch.js';
import { attachRun, resumeRunningSearches } from '../../store/searchStore.js';
import { api } from '../../api/client.js';
import SearchCard from './SearchCard.jsx';
import SearchAura from './SearchAura.jsx';
import SearchHistoryDropdown from './SearchHistoryDropdown.jsx';
import WorkspaceRuns from './WorkspaceRuns.jsx';
import { isJapanese } from './pipeline.js';
import { Button, Input, Pill, SectionLabel, ErrorNotice, EmptyState, cx } from '../ui/kit.jsx';
import { useT } from '../../i18n/index.js';

/**
 * Search tab — the ported entity-pivot search (iOS `SearchTab`). Query box +
 * LLM suggestions, live SSE progress cards, completed history. "Pivot" on any
 * entity starts a fresh investigation (the multi-round flow).
 *
 * Deep links: `?q=<query>` runs a query; `?run=<request_id>` re-attaches to a
 * run; `?t=<permalink token>` resolves a view-state token (kind osint/intel
 * with params.q) — see RunActions.SearchShareSheet.
 *
 * "Save as alert" turns the typed query into a "describe it in words" alert
 * rule (the editor opens pre-filled; required keywords are added there). It
 * was the one thing only Console › Workspace › Queries could do.
 */
export default function SearchPage() {
  const { t } = useT();
  const { active, completed, lastError, startSearch } = useSearchStore();
  const [query, setQuery] = useState('');
  // Debounced suggestions (SUGGEST_DEBOUNCE_MS), plus the LLM's extra ideas
  // (expand=1) on "More ideas", Tab, or one long pause — see the hook.
  const sugg = useSearchSuggestions(query);
  const { clear: clearSuggestions } = sugg;
  const items = sugg.set?.items || [];
  const meta = sugg.set?.meta || null;
  const [busy, setBusy] = useState(false);
  const [err, setErr] = useState(null);
  const [historyOpen, setHistoryOpen] = useState(false);
  const [linkNotice, setLinkNotice] = useState(null);
  const [searchParams, setSearchParams] = useSearchParams();
  const consumed = useRef(false);
  const navigate = useNavigate();
  // Creating a rule needs analyst or above (alertsapi.c).
  const canAlert = canWriteWorkspace(useAuthOptional()?.role);

  const run = useCallback(async (q) => {
    const qq = (q ?? query).trim();
    if (!qq || busy) return;
    setBusy(true); setErr(null); clearSuggestions(); setHistoryOpen(false);
    try { await startSearch(qq); setQuery(''); }
    catch (e) { setErr(e); }
    finally { setBusy(false); }
  }, [query, busy, startSearch, clearSuggestions]);

  // Tab in the box asks for more ideas while suggestions are on show for this
  // query; otherwise it moves focus as usual.
  const onKeyDown = (e) => {
    if (e.key !== 'Tab' || e.shiftKey || e.altKey || e.ctrlKey || e.metaKey) return;
    if (!query.trim() || !sugg.canExpand) return;
    e.preventDefault();
    sugg.expand();
  };

  // After a reload the tab has forgotten its runs; the server has not.
  useEffect(() => { resumeRunningSearches(); }, []);

  // Consume a deep link exactly once, then strip it so a refresh doesn't
  // replay the run.
  useEffect(() => {
    if (consumed.current) return;
    const q = searchParams.get('q');
    const runId = searchParams.get('run');
    const token = searchParams.get('t');
    if (!q && !runId && !token) return;
    consumed.current = true;
    (async () => {
      try {
        if (q) { await run(q); }
        else if (runId) { await attachRun(runId); }
        else if (token) {
          const r = await api.get(`/api/permalink/${encodeURIComponent(token)}`);
          const st = r?.data || {};
          const pq = st.params?.q ?? st.params?.query;
          if (st.params?.request_id) {
            try { await attachRun(st.params.request_id); }
            catch { if (pq) await run(pq); else throw new Error('the linked run is no longer on the server and the link carried no query'); }
          } else if (pq) {
            await run(pq);
          } else {
            setLinkNotice(`This link opens a “${st.kind || 'unknown'}” view, not an OSINT search — nothing to run here.`);
          }
        }
      } catch (e) {
        setErr(e);
      } finally {
        setSearchParams({}, { replace: true });
      }
    })();
  }, [searchParams, setSearchParams, run]);

  const aura = busy || active.length > 0 ? 1 : 0;
  const jp = isJapanese(query);

  return (
    <div className="h-full overflow-auto relative">
      <SearchAura intensity={aura} />
      <div className="relative max-w-3xl mx-auto p-4 md:p-6 space-y-4">
        <header>
          <h1 className="font-mono text-xl font-bold tracking-tight text-osint-text">{t('search.title')}</h1>
          <p className="text-xs text-osint-muted">
            Pivot on any entity — person, org, domain, IP, vessel, location — across external sources and the JapanOSINT corpus.
          </p>
        </header>

        <div className="relative">
          <form onSubmit={(e) => { e.preventDefault(); run(); }} className="flex gap-2">
            <div className="relative flex-1">
              <LuSearch size={14} className="absolute left-2.5 top-1/2 -translate-y-1/2 text-osint-muted pointer-events-none" />
              <Input
                value={query}
                onChange={(e) => setQuery(e.target.value)}
                onFocus={() => setHistoryOpen(false)}
                onKeyDown={onKeyDown}
                placeholder={t('search.placeholder')}
                className="pl-8 pr-8"
                autoComplete="off"
                spellCheck={false}
              />
              <button
                type="button"
                onClick={() => setHistoryOpen((v) => !v)}
                title={t('search.recent')}
                aria-label={t('search.recent')}
                className={cx('absolute right-2 top-1/2 -translate-y-1/2', historyOpen ? 'text-accent' : 'text-osint-muted hover:text-accent')}
              >
                <LuHistory size={14} />
              </button>
            </div>
            <Button type="submit" variant="primary" size="lg" busy={busy} disabled={!query.trim()}>{t('search.investigate')}</Button>
            {canAlert && (
              <Button size="lg" disabled={!query.trim()} onClick={() => navigate(saveAsAlertPath({ mode: 'llm', nl_query: query }))}
                title={t('search.saveAsAlertTitle')} aria-label={t('search.saveAsAlert')}>
                <LuBellPlus size={14} /> <span className="hidden sm:inline">{t('search.saveAsAlert')}</span>
              </Button>
            )}
          </form>
          {historyOpen && (
            <div className="absolute left-0 right-0 top-full mt-1 z-30">
              <SearchHistoryDropdown open={historyOpen} onRun={run} onClose={() => setHistoryOpen(false)} />
            </div>
          )}
        </div>

        {jp && (
          <div className="flex items-center gap-2 text-[11px] text-osint-muted">
            <Pill tone="accent">日本語</Pill>
            Japanese query — the corpus lookup normalises kana/kanji and romaji on the server; nothing is translated on this page.
          </div>
        )}

        {(err || lastError) && <ErrorNotice error={err || new Error(lastError)} title={t('search.couldNotStart')} />}
        {linkNotice && <div className="text-xs text-accent border border-accent/40 bg-accent/10 rounded-md px-3 py-2">{linkNotice}</div>}
        {sugg.set && !sugg.set.expanded && sugg.set.failed && (
          <div className="text-[10px] text-osint-muted" data-testid="suggest-failed">Suggestions could not be fetched (request failed).</div>
        )}

        {(items.length > 0 || sugg.canExpand || sugg.expanding) && (
          <div className="space-y-1" data-testid="search-suggestions">
            <div className="flex flex-wrap gap-1.5">
              {items.map((s, i) => (s.source === 'llm' ? (
                <button
                  key={i}
                  type="button"
                  onClick={() => run(s.text)}
                  title="AI suggestion — generated by the model, not found in history, saved searches or the service index"
                  className="inline-flex items-center gap-1 text-[11px] px-2 py-1 rounded-full border border-dashed border-accent/50 text-accent/90 hover:text-accent hover:border-accent"
                >
                  <LuSparkles size={10} aria-label="AI suggestion" />
                  {s.text}
                </button>
              ) : (
                <button
                  key={i}
                  type="button"
                  onClick={() => run(s.text)}
                  title={s.source ? `from ${s.source}` : undefined}
                  className="text-[11px] px-2 py-1 rounded-full border border-osint-border text-osint-muted hover:text-accent hover:border-accent/40"
                >
                  {s.text}
                </button>
              )))}
              {(sugg.canExpand || sugg.expanding) && (
                <button
                  type="button"
                  onClick={() => sugg.expand()}
                  disabled={sugg.expanding}
                  title="Ask the model for more ideas (Tab)"
                  className="inline-flex items-center gap-1 text-[11px] px-2 py-1 rounded-full border border-accent/40 text-accent hover:bg-accent/10 disabled:opacity-60"
                >
                  <LuSparkles size={10} />
                  {sugg.expanding ? 'Asking the model…' : 'More ideas'}
                </button>
              )}
            </div>
            {meta?.truncated && (
              <div className="text-[10px] text-osint-muted">
                Showing {meta.shown} of {meta.candidates} suggestions (the list is cut at {meta.cut_at}).
              </div>
            )}
            {sugg.set?.expanded && sugg.set.failed && (
              <div className="text-[10px] text-osint-muted">The model could not be asked for more ideas (request failed).</div>
            )}
            {sugg.set?.expanded && !sugg.set.failed && meta?.llm && meta.llm !== 'included' && (
              <div className="text-[10px] text-osint-muted">More ideas: {meta.llm}.</div>
            )}
          </div>
        )}

        {active.length > 0 && (
          <section className="space-y-2">
            <SectionLabel right={<span className="font-mono text-[10px] text-osint-muted">{active.length}</span>}>{t('search.active')}</SectionLabel>
            {active.map((a) => (
              <SearchCard key={a.request_id} run={a} snapshot={a.snapshot} query={a.query} onPivot={run} defaultExpanded />
            ))}
          </section>
        )}

        {completed.length > 0 && (
          <section className="space-y-2">
            <SectionLabel right={<span className="font-mono text-[10px] text-osint-muted">{t('search.completedKept', { n: completed.length })}</span>}>{t('search.completed')}</SectionLabel>
            {completed.map((c) => (
              <SearchCard key={c.request_id} run={c} snapshot={c.snapshot} query={c.query} onPivot={run} />
            ))}
          </section>
        )}

        {active.length === 0 && completed.length === 0 && (
          <EmptyState title={t('search.noneOpen')}>{t('search.noneOpenHint')}</EmptyState>
        )}

        {/* Every member's runs, not just this tab's: a run is the workspace's,
          * and opening one attaches it above through /api/search/results. */}
        <WorkspaceRuns onOpen={attachRun} />
      </div>
    </div>
  );
}
