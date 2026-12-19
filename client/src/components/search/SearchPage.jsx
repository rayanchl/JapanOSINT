import React, { useCallback, useEffect, useRef, useState } from 'react';
import { useNavigate, useSearchParams } from 'react-router-dom';
import { AnimatePresence, LayoutGroup, MotionConfig, motion } from 'motion/react';
import { LuBellPlus, LuClock, LuHistory, LuSearch, LuSparkles } from 'react-icons/lu';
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
import { RunLoader } from '../ui/LiveStatus.jsx';
import { Page, Button, Input, Pill, SectionLabel, ErrorNotice, Toggle, cx } from '../ui/kit.jsx';
import { useT } from '../../i18n/index.js';
import {
  searchBarIn, templatesIn, dropdown, rowIn, cardIn, layoutGlide, heroIn,
} from './motionPresets.js';

const INPUT_ID = 'search-query';

/**
 * Input FORMATS to try (OSINTsaas "Quick Search Templates"). A click fills
 * the box and nothing runs until Investigate — these are examples of what
 * the box accepts, not results, and nothing on the page claims otherwise.
 */
const EXAMPLES = [
  'info@example.com',
  '8.8.8.8',
  'example.com',
  '+81 3-1234-5678',
  'Toyota Motor Corporation',
  '東京都千代田区丸の内',
];

/**
 * Search tab — the ported entity-pivot search (iOS `SearchTab`). Query box +
 * LLM suggestions, live SSE progress cards, completed history. "Pivot" on any
 * entity starts a fresh investigation (the multi-round flow).
 *
 * Motion and structure follow OSINTsaas's search page (framer-motion, now the
 * `motion` package): the search bar rises in, the suggestion list drops in
 * with its rows staggered, the recent-searches panel opens on focus of an
 * empty box, cards glide from Active to Completed, and the empty state fades
 * in with its icon tile. Every animation is triggered by something real (a
 * suggestion answer, a run starting or ending); none stands in for progress.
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
  // Opt-in: pause between rounds to review the discovered entities
  // (core/progress.h). Off = the run is exactly what it always was.
  const [review, setReview] = useState(false);
  // Keyboard selection in the suggestion list (OSINTsaas ↑↓ / Enter). Tied to
  // the list it was made on, so a new answer starts unselected.
  const itemsKey = items.map((s) => s.text).join('\u0001');
  const [nav, setNav] = useState({ key: '', i: -1 });
  const hi = nav.key === itemsKey ? nav.i : -1;
  const [searchParams, setSearchParams] = useSearchParams();
  const consumed = useRef(false);
  const barRef = useRef(null);
  const navigate = useNavigate();
  // Creating a rule needs analyst or above (alertsapi.c).
  const canAlert = canWriteWorkspace(useAuthOptional()?.role);

  const run = useCallback(async (q) => {
    const qq = (q ?? query).trim();
    if (!qq || busy) return;
    setBusy(true); setErr(null); clearSuggestions(); setHistoryOpen(false);
    try { await startSearch(qq, { review }); setQuery(''); }
    catch (e) { setErr(e); }
    finally { setBusy(false); }
  }, [query, busy, startSearch, clearSuggestions, review]);

  // Tab in the box asks for more ideas while suggestions are on show for this
  // query; otherwise it moves focus as usual. ↑/↓ walk the suggestions,
  // Enter runs the selected one, Escape closes the lists.
  const onKeyDown = (e) => {
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      if (!items.length) return;
      e.preventDefault();
      const next = e.key === 'ArrowDown' ? Math.min(hi + 1, items.length - 1) : Math.max(hi - 1, -1);
      setNav({ key: itemsKey, i: next });
      return;
    }
    if (e.key === 'Enter' && hi >= 0 && items[hi]) {
      e.preventDefault();
      run(items[hi].text);
      return;
    }
    if (e.key === 'Escape') {
      clearSuggestions(); setHistoryOpen(false);
      return;
    }
    if (e.key !== 'Tab' || e.shiftKey || e.altKey || e.ctrlKey || e.metaKey) return;
    if (!query.trim() || !sugg.canExpand) return;
    e.preventDefault();
    sugg.expand();
  };

  // The recent-searches panel opens on focus of an empty box (OSINTsaas);
  // a press anywhere outside the bar and its panel closes it.
  useEffect(() => {
    if (!historyOpen) return undefined;
    const onDown = (e) => { if (barRef.current && !barRef.current.contains(e.target)) setHistoryOpen(false); };
    document.addEventListener('mousedown', onDown);
    return () => document.removeEventListener('mousedown', onDown);
  }, [historyOpen]);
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
  const showSuggestions = items.length > 0 || sugg.canExpand || sugg.expanding;
  const empty = active.length === 0 && completed.length === 0;
  const kbd = 'px-1 rounded border border-osint-border bg-osint-panel font-mono';

  return (
    <MotionConfig reducedMotion="user">
      <Page
        className="relative isolate"
        title={t('search.title')}
        subtitle="Pivot on any entity — person, org, domain, IP, vessel, location — across external sources and the JapanOSINT corpus."
      >
        {/* The aura is run feedback, not decoration: it lights only while an
          * investigation is in flight, so an idle Search page looks like every
          * other page (shared header, measure and background). */}
        {aura > 0 && <div className="absolute inset-0 -z-10"><SearchAura intensity={aura} /></div>}

        <motion.div ref={barRef} className="relative" {...searchBarIn}>
          {/* One bar holding the field and its actions (OSINTsaas input bar):
            * the whole bar takes the amber focus ring, not the field alone. */}
          <form
            onSubmit={(e) => { e.preventDefault(); run(); }}
            className="flex items-center gap-1.5 rounded-card border border-osint-border bg-osint-surface p-1.5 shadow-sm transition-all duration-200 focus-within:border-accent/60 focus-within:ring-4 focus-within:ring-accent/15"
          >
            <div className="relative flex-1 min-w-0">
              <LuSearch size={15} className="absolute left-2.5 top-1/2 -translate-y-1/2 text-osint-muted pointer-events-none" />
              <Input
                id={INPUT_ID}
                value={query}
                onChange={(e) => { setQuery(e.target.value); if (e.target.value) setHistoryOpen(false); }}
                onFocus={() => { if (!query.trim()) setHistoryOpen(true); }}
                onKeyDown={onKeyDown}
                placeholder={t('search.placeholder')}
                size="lg"
                className="pl-8 !border-transparent !bg-transparent !shadow-none"
                autoComplete="off"
                spellCheck={false}
                aria-controls="search-suggestions"
                aria-activedescendant={hi >= 0 ? `search-sugg-${hi}` : undefined}
              />
            </div>
            <Button
              size="lg"
              icon
              onClick={() => setHistoryOpen((v) => !v)}
              title={t('search.recent')}
              aria-label={t('search.recent')}
              aria-expanded={historyOpen}
              className={cx(historyOpen ? 'text-accent border-accent/40 bg-accent/10' : 'border-transparent text-osint-muted')}
            >
              <LuHistory size={15} />
            </Button>
            <span title="Pause after each follow-up round so you can choose which discovered entities are queried next">
              <Toggle on={review} onChange={setReview} label="Review rounds" />
            </span>
            {canAlert && (
              <Button size="lg" disabled={!query.trim()} onClick={() => navigate(saveAsAlertPath({ mode: 'llm', nl_query: query }))}
                className="border-transparent"
                title={t('search.saveAsAlertTitle')} aria-label={t('search.saveAsAlert')}>
                <LuBellPlus size={14} /> <span className="hidden sm:inline">{t('search.saveAsAlert')}</span>
              </Button>
            )}
            <motion.span className="inline-flex" whileHover={query.trim() ? { y: -1 } : undefined} whileTap={query.trim() ? { scale: 0.97 } : undefined}>
              <Button type="submit" variant="primary" size="lg" busy={busy} disabled={!query.trim()} className="min-w-[7.5rem] font-semibold">
                {t('search.investigate')}
              </Button>
            </motion.span>
          </form>
          <AnimatePresence>
            {historyOpen && (
              <motion.div key="history" className="absolute left-0 right-0 top-full mt-1.5 z-30" {...dropdown}>
                <SearchHistoryDropdown open onRun={run} onClose={() => setHistoryOpen(false)} />
              </motion.div>
            )}
          </AnimatePresence>
        </motion.div>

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

        {showSuggestions && (
          <motion.div key="suggestions" className="space-y-1.5" data-testid="search-suggestions" id="search-suggestions" {...dropdown}>
            <div className="flex flex-wrap gap-1.5" role="listbox" aria-label="Suggestions">
              {items.map((s, i) => {
                const ai = s.source === 'llm';
                const sel = i === hi;
                return (
                  <motion.button
                    key={`${s.source || ''}|${s.text}`}
                    id={`search-sugg-${i}`}
                    role="option"
                    aria-selected={sel}
                    type="button"
                    onClick={() => run(s.text)}
                    onMouseEnter={() => setNav({ key: itemsKey, i })}
                    title={ai ? 'AI suggestion — generated by the model, not found in history, saved searches or the service index' : (s.source ? `from ${s.source}` : undefined)}
                    className={cx('inline-flex items-center gap-1 text-[11px] px-2 py-1 rounded-full border transition-colors',
                      ai ? 'border-dashed border-accent/50 text-accent/90 hover:text-accent hover:border-accent'
                        : 'border-osint-border text-osint-muted hover:text-accent hover:border-accent/40',
                      sel && 'bg-accent/15 !border-accent !text-accent')}
                    {...rowIn(i)}
                  >
                    {ai && <LuSparkles size={10} aria-label="AI suggestion" />}
                    {s.text}
                  </motion.button>
                );
              })}
              {(sugg.canExpand || sugg.expanding) && (
                <button
                  type="button"
                  onClick={() => sugg.expand()}
                  disabled={sugg.expanding}
                  title="Ask the model for more ideas (Tab)"
                  className="inline-flex items-center gap-1 text-[11px] px-2 py-1 rounded-full border border-accent/40 text-accent hover:bg-accent/10 disabled:opacity-80"
                >
                  {sugg.expanding ? <RunLoader className="text-[12px]" label="asking the model" /> : <LuSparkles size={10} />}
                  {sugg.expanding ? 'Asking the model…' : 'More ideas'}
                </button>
              )}
            </div>
            {items.length > 0 && (
              <div className="text-[10px] text-osint-muted">
                <kbd className={kbd}>↑</kbd> <kbd className={kbd}>↓</kbd> to choose, <kbd className={kbd}>Enter</kbd> to run it
                {sugg.canExpand && <>, <kbd className={kbd}>Tab</kbd> for more ideas</>}.
              </div>
            )}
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
          </motion.div>
        )}

        {!query.trim() && !showSuggestions && (
          <motion.div className="flex flex-wrap items-center gap-1.5" {...templatesIn}>
            <span className="font-mono text-[10px] font-semibold uppercase tracking-[0.12em] text-osint-muted mr-1" title="Examples of what the box accepts. A click fills the box; nothing runs until Investigate.">Try</span>
            {EXAMPLES.map((ex) => (
              <button
                key={ex}
                type="button"
                onClick={() => { document.getElementById(INPUT_ID)?.focus(); setQuery(ex); setHistoryOpen(false); }}
                className="text-[11px] px-2.5 py-0.5 rounded-full border border-accent/20 bg-accent/10 text-accent/90 hover:text-accent hover:border-accent/50 transition-colors"
              >
                {ex}
              </button>
            ))}
          </motion.div>
        )}

        <LayoutGroup>
          {active.length > 0 && (
            <section className="space-y-2">
              <SectionLabel right={<span className="font-mono text-[10px] text-osint-muted">{active.length}</span>}>
                <span className="inline-flex items-center gap-1.5 animate-pulse"><LuClock size={11} /> {t('search.active')}</span>
              </SectionLabel>
              <AnimatePresence initial={false} mode="popLayout">
                {active.map((a) => (
                  <motion.div key={a.request_id} layout layoutId={`run-${a.request_id}`} {...cardIn} transition={{ ...cardIn.transition, ...layoutGlide }}>
                    <SearchCard run={a} snapshot={a.snapshot} query={a.query} onPivot={run} defaultExpanded />
                  </motion.div>
                ))}
              </AnimatePresence>
            </section>
          )}

          {completed.length > 0 && (
            <section className="space-y-2">
              <SectionLabel right={<span className="font-mono text-[10px] text-osint-muted">{t('search.completedKept', { n: completed.length })}</span>}>
                <span className="inline-flex items-center gap-1.5"><LuSearch size={11} /> {t('search.completed')}</span>
              </SectionLabel>
              <AnimatePresence initial={false} mode="popLayout">
                {completed.map((c) => (
                  <motion.div key={c.request_id} layout layoutId={`run-${c.request_id}`} {...cardIn} transition={{ ...cardIn.transition, ...layoutGlide }}>
                    <SearchCard run={c} snapshot={c.snapshot} query={c.query} onPivot={run} />
                  </motion.div>
                ))}
              </AnimatePresence>
            </section>
          )}
        </LayoutGroup>

        {empty && (
          <motion.div className="rounded-card border border-osint-border bg-osint-surface/60 text-center py-8 px-6 max-w-md mx-auto" {...heroIn}>
            {/* OSINTsaas ClaudeEmptyState: a 56 px tinted icon tile. */}
            <div className="w-14 h-14 mx-auto mb-4 rounded-card bg-accent/10 flex items-center justify-center text-accent" aria-hidden="true">
              <LuSearch size={26} />
            </div>
            <div className="text-sm font-semibold text-osint-text">{t('search.noneOpen')}</div>
            <div className="text-xs text-osint-muted mt-1">{t('search.noneOpenHint')}</div>
            <Button className="mt-4" variant="primary" onClick={() => document.getElementById(INPUT_ID)?.focus()}>
              <LuSearch size={12} /> Start searching
            </Button>
          </motion.div>
        )}

        {/* Every member's runs, not just this tab's: a run is the workspace's,
          * and opening one attaches it above through /api/search/results. */}
        <WorkspaceRuns onOpen={attachRun} />
      </Page>
    </MotionConfig>
  );
}
