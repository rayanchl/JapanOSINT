import React, { useCallback, useEffect, useRef, useState } from 'react';
import { useNavigate, useSearchParams } from 'react-router';
import { AnimatePresence, LayoutGroup, MotionConfig, motion } from 'motion/react';
import { LuBellPlus, LuClock, LuHistory, LuListChecks, LuSearch } from 'react-icons/lu';
import { useAuthOptional } from '../../auth/AuthContext.jsx';
import { canWriteWorkspace } from '../../auth/roles.js';
import { saveAsAlertPath } from '../../utils/saveAsAlert.js';
import { useSearchStore, useSearchSuggestions } from '../../hooks/useSearch.js';
import { attachRun, resumeRunningSearches } from '../../store/searchStore.js';
import { api } from '../../api/client.js';
import SearchCard from './SearchCard.jsx';
import SearchAura from './SearchAura.jsx';
import SearchHistoryDropdown from './SearchHistoryDropdown.jsx';
import SearchSuggestCard from './SearchSuggestCard.jsx';
import WorkspaceRuns from './WorkspaceRuns.jsx';
import Fold from './Fold.jsx';
import { isJapanese } from './pipeline.js';
import { Page, Pill, ErrorNotice, cx } from '../ui/kit.jsx';
import { useT } from '../../i18n/index.js';
import {
  searchBarIn, templatesIn, dropdown, cardIn, layoutGlide, heroIn,
} from './motionPresets.js';

const INPUT_ID = 'search-query';
/** OSINTsaas keeps its dropdown up 200 ms after the field blurs, so a click
 *  on a row lands before the card leaves. */
const BLUR_CLOSE_MS = 200;
/** The Review-rounds popover stays 150 ms after the pointer leaves it. */
const POPOVER_CLOSE_MS = 150;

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

/** The square buttons inside the bar: 40 px on phones, 44 px from 640 px. */
const SQUARE = 'relative inline-flex items-center justify-center w-10 h-10 sm:w-11 sm:h-11 rounded-lg flex-shrink-0 transition-colors duration-200';
const SQUARE_OFF = 'border border-osint-border text-osint-text hover:bg-osint-panel';
const SQUARE_ON = 'bg-search-fill text-white border border-transparent';

/**
 * Review rounds as a square in the bar (OSINTsaas Full Search button): on =
 * filled with a green dot; hover or focus opens a small card explaining it,
 * with a full-width Turn on / Turn off. Enter or Space toggles the square
 * itself; Escape hides the card.
 */
function ReviewRoundsButton({ on, onChange }) {
  const { t } = useT();
  const [show, setShow] = useState(false);
  const timer = useRef(null);
  const wrap = useRef(null);
  const openNow = () => { clearTimeout(timer.current); setShow(true); };
  const closeSoon = () => { clearTimeout(timer.current); timer.current = setTimeout(() => setShow(false), POPOVER_CLOSE_MS); };
  useEffect(() => () => clearTimeout(timer.current), []);
  return (
    <div
      ref={wrap}
      className="relative"
      onMouseEnter={openNow}
      onMouseLeave={closeSoon}
      onFocus={openNow}
      onBlur={(e) => { if (!wrap.current?.contains(e.relatedTarget)) closeSoon(); }}
      onKeyDown={(e) => { if (e.key === 'Escape') { clearTimeout(timer.current); setShow(false); } }}
    >
      <button
        type="button"
        onClick={() => onChange(!on)}
        aria-pressed={on}
        aria-label={t('search.reviewRounds')}
        title={t('search.reviewRoundsHint')}
        className={cx(SQUARE, on ? SQUARE_ON : SQUARE_OFF)}
      >
        <LuListChecks className="w-[18px] h-[18px] sm:w-5 sm:h-5" aria-hidden="true" />
        {on && <span className="absolute -top-1 -right-1.5 w-3 h-3 rounded-full bg-green-500 border-2 border-osint-surface light:border-osint-panel" aria-hidden="true" />}
      </button>
      <div
        role="tooltip"
        aria-hidden={!show}
        className={cx('absolute top-[calc(100%+0.5rem)] left-1/2 -translate-x-1/2 z-50 w-56 rounded-xl border border-osint-border bg-osint-surface p-3 shadow-search-popover transition-opacity duration-100',
          show ? 'opacity-100 pointer-events-auto' : 'opacity-0 pointer-events-none')}
      >
        <div className="flex justify-center mb-2">
          <span className="inline-flex items-center gap-1 px-2 py-1 text-xs font-medium rounded bg-purple-900/50 text-purple-300 light:bg-purple-100 light:text-purple-700">
            <LuListChecks size={12} aria-hidden="true" /> {t('search.reviewRounds')}
          </span>
        </div>
        <p className="text-xs text-osint-muted text-center mb-3">{t('search.reviewRoundsHint')}</p>
        <button
          type="button"
          tabIndex={show ? 0 : -1}
          onClick={() => onChange(!on)}
          className={cx('w-full rounded-md px-4 py-2 text-[13.6px] font-semibold text-white transition-colors duration-150',
            on ? 'bg-red-600 hover:bg-red-700' : 'bg-search-fill hover:bg-search-fill-hover')}
        >
          {on ? t('search.turnOff') : t('search.turnOn')}
        </button>
      </div>
    </div>
  );
}

/** A list heading (OSINTsaas claude-feature-title): serif 24 px with a 20 px
 *  icon in the accent; the count in the heading, any note on the right. */
function ListHeading({ icon: Icon, children, right, pulse }) {
  return (
    <div className="flex items-end justify-between gap-3 mb-4">
      <h2 className={cx('search-serif flex items-center gap-2 text-2xl font-semibold leading-tight text-osint-text', pulse && 'search-pulse')}>
        <Icon size={20} className="text-accent flex-shrink-0" aria-hidden="true" />
        {children}
      </h2>
      {right && <span className="text-xs text-osint-muted text-right">{right}</span>}
    </div>
  );
}

/**
 * Search tab — the ported entity-pivot search (iOS `SearchTab`). Query box +
 * LLM suggestions, live SSE progress cards, completed history. "Pivot" on any
 * entity starts a fresh investigation (the multi-round flow).
 *
 * Look and motion follow OSINTsaas's search page (docs/search-ui-osintsaas-
 * spec.md): a warm hero with one fat bar whose buttons sit inside it, a
 * suggestion card that drops under the bar with its rows staggered, the
 * recent-searches card on focus of an empty box, cards that glide from Active
 * to Completed, and a warm fade from the very top of the page that blooms
 * while a run is in flight. Every animation is triggered by something real (a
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
  // The suggestion card shows only while the field has focus (typing counts),
  // and leaves BLUR_CLOSE_MS after it loses it.
  const [focused, setFocused] = useState(false);
  const blurTimer = useRef(null);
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
      clearSuggestions(); setHistoryOpen(false); setFocused(false);
      return;
    }
    if (e.key !== 'Tab' || e.shiftKey || e.altKey || e.ctrlKey || e.metaKey) return;
    if (!query.trim() || !sugg.canExpand) return;
    e.preventDefault();
    sugg.expand();
  };

  const onFocus = () => {
    clearTimeout(blurTimer.current);
    setFocused(true);
    if (!query.trim()) setHistoryOpen(true);
  };
  const onBlur = () => {
    clearTimeout(blurTimer.current);
    blurTimer.current = setTimeout(() => setFocused(false), BLUR_CLOSE_MS);
  };
  useEffect(() => () => clearTimeout(blurTimer.current), []);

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

  // The fade is always on (owner's decision 2026-12-23, like iOS and the
  // OSINTsaas hero); it blooms only while a run is actually in flight.
  const aura = busy || active.length > 0 ? 1 : 0;
  const jp = isJapanese(query);
  const fetchFailed = Boolean(sugg.set && !sugg.set.expanded && sugg.set.failed);
  const hasSuggestions = items.length > 0 || sugg.canExpand || sugg.expanding || fetchFailed;
  const suggestOpen = focused && hasSuggestions && !historyOpen;
  const empty = active.length === 0 && completed.length === 0;
  // The hero compresses once the first card is on the page, so results do
  // not start 400 px down (a JapanOSINT addition; one boolean).
  const compact = !empty;
  const canRun = Boolean(query.trim()) && !busy;

  return (
    <MotionConfig reducedMotion="user">
      <Page
        skin="search"
        centered
        backdrop={<SearchAura intensity={aura} />}
        className="bg-osint-bg"
        bodyClassName="max-w-[62.5rem] !space-y-0 pt-[3.75rem] md:pt-6 pb-10"
      >
        <header className={cx('text-center transition-[padding] duration-[450ms] ease-[cubic-bezier(0.4,0,0.2,1)]', compact ? 'pt-2 pb-4 md:pt-4 md:pb-6' : 'pt-8 pb-10 md:pt-16 md:pb-16')}>
          <motion.div {...heroIn}>
            <h1
              className={cx('search-serif font-semibold tracking-[-0.01em] leading-tight bg-clip-text text-transparent bg-[linear-gradient(135deg,#da7756,#bd5d3a)] transition-[font-size] duration-[450ms] ease-[cubic-bezier(0.4,0,0.2,1)] inline-block',
                compact ? 'text-2xl' : 'text-[1.875rem] md:text-[2.25rem]')}
            >
              {t('search.title')}
            </h1>
            <Fold open={!compact}>
              <p className="mx-auto mt-3 max-w-2xl text-base md:text-lg font-medium leading-[1.625] text-search-subtitle">{t('search.subtitle')}</p>
            </Fold>
          </motion.div>

          <motion.div ref={barRef} className={cx('relative text-left transition-[margin] duration-[450ms]', compact ? 'mt-4' : 'mt-8 md:mt-10')} {...searchBarIn}>
            {/* One bar holding the field and its actions (OSINTsaas input bar):
              * the whole bar takes the 4 px orange focus ring. */}
            <form
              onSubmit={(e) => { e.preventDefault(); run(); }}
              className="flex items-center w-full h-[52px] sm:h-[58px] rounded-[14px] sm:rounded-2xl border border-osint-border light:border-osint-border-bright bg-osint-surface light:bg-osint-panel shadow-sm transition-all duration-150 focus-within:border-search-ring focus-within:shadow-search-ring"
            >
              <div className="relative flex-1 min-w-0 h-full">
                <LuSearch size={18} className="absolute left-4 sm:left-5 top-1/2 -translate-y-1/2 text-osint-muted pointer-events-none" aria-hidden="true" />
                <input
                  id={INPUT_ID}
                  value={query}
                  onChange={(e) => { setQuery(e.target.value); setFocused(true); if (e.target.value) setHistoryOpen(false); }}
                  onFocus={onFocus}
                  onBlur={onBlur}
                  onKeyDown={onKeyDown}
                  placeholder={t('search.placeholder')}
                  className="w-full h-full pl-10 sm:pl-12 pr-2 bg-transparent border-0 text-base text-osint-text placeholder:text-osint-muted/80 outline-none focus-visible:shadow-none"
                  autoComplete="off"
                  spellCheck={false}
                  role="combobox"
                  aria-expanded={suggestOpen}
                  aria-controls="search-suggestions"
                  aria-autocomplete="list"
                  aria-activedescendant={hi >= 0 ? `search-sugg-${hi}` : undefined}
                />
              </div>
              <div className="flex items-center gap-1.5 pr-1.5">
                <ReviewRoundsButton on={review} onChange={setReview} />
                <button
                  type="button"
                  onClick={() => setHistoryOpen((v) => !v)}
                  title={t('search.recent')}
                  aria-label={t('search.recent')}
                  aria-expanded={historyOpen}
                  className={cx(SQUARE, historyOpen ? SQUARE_ON : SQUARE_OFF)}
                >
                  <LuHistory className="w-[18px] h-[18px] sm:w-5 sm:h-5" aria-hidden="true" />
                </button>
                {canAlert && (
                  <button
                    type="button"
                    disabled={!query.trim()}
                    onClick={() => navigate(saveAsAlertPath({ mode: 'llm', nl_query: query }))}
                    title={t('search.saveAsAlertTitle')}
                    aria-label={t('search.saveAsAlert')}
                    className={cx(SQUARE, SQUARE_OFF, 'lg:w-auto lg:px-3 gap-1.5 text-sm font-medium disabled:opacity-40 disabled:cursor-not-allowed disabled:hover:bg-transparent')}
                  >
                    <LuBellPlus className="w-[18px] h-[18px] sm:w-5 sm:h-5" aria-hidden="true" />
                    <span className="hidden lg:inline">{t('search.saveAsAlert')}</span>
                  </button>
                )}
                <motion.button
                  type="submit"
                  disabled={!canRun}
                  aria-busy={busy || undefined}
                  whileHover={canRun ? { y: -1 } : undefined}
                  whileTap={canRun ? { scale: 0.97 } : undefined}
                  className={cx('inline-flex items-center justify-center gap-2 h-10 sm:h-11 px-3.5 sm:px-5 min-w-0 sm:min-w-[96px] lg:min-w-[120px] rounded-[0.65rem] text-[15.2px] font-semibold whitespace-nowrap flex-shrink-0 transition-colors duration-200',
                    canRun ? 'bg-search-fill hover:bg-search-fill-hover text-white' : 'cursor-not-allowed border')}
                  style={canRun ? undefined : (busy
                    ? { background: '#b85a3a', color: '#fff', borderColor: 'transparent', cursor: 'progress' }
                    : { background: 'var(--search-disabled-bg)', color: 'var(--search-disabled-fg)', borderColor: 'var(--search-disabled-border)' })}
                >
                  {busy && <span className="search-ring-spinner" aria-hidden="true" />}
                  {busy ? t('search.starting') : t('search.investigate')}
                </motion.button>
              </div>
            </form>

            <AnimatePresence>
              {historyOpen && (
                <motion.div key="history" className="absolute left-0 right-0 top-full mt-2 z-30" {...dropdown}>
                  <SearchHistoryDropdown open onRun={run} onClose={() => setHistoryOpen(false)} />
                </motion.div>
              )}
            </AnimatePresence>
            <SearchSuggestCard
              open={suggestOpen}
              items={items}
              hi={hi}
              onRun={run}
              onHover={(i) => setNav({ key: itemsKey, i })}
              sugg={sugg}
              meta={meta}
              fetchFailed={fetchFailed}
            />
          </motion.div>

          {!query.trim() && !suggestOpen && (
            <motion.div className="mt-5 flex flex-wrap items-center justify-center gap-2" {...templatesIn}>
              <span className="text-xs text-osint-muted mr-0.5" title={t('search.tryTitle')}>{t('search.try')}</span>
              {EXAMPLES.map((ex) => (
                <button
                  key={ex}
                  type="button"
                  onClick={() => { document.getElementById(INPUT_ID)?.focus(); setQuery(ex); setHistoryOpen(false); }}
                  className="px-3 py-1 rounded-full border border-search-accent/20 bg-search-accent/10 text-sm font-medium text-accent hover:border-search-accent/50 transition-colors duration-150"
                >
                  {ex}
                </button>
              ))}
            </motion.div>
          )}
        </header>

        <div className="space-y-4">
          {jp && (
            <div className="flex items-center justify-center gap-2 text-[11px] text-osint-muted">
              <Pill tone="accent">日本語</Pill>
              Japanese query — the corpus lookup normalises kana/kanji and romaji on the server; nothing is translated on this page.
            </div>
          )}

          {(err || lastError) && <ErrorNotice error={err || new Error(lastError)} title={t('search.couldNotStart')} />}
          {linkNotice && <div className="text-xs text-accent border border-accent/40 bg-accent/10 rounded-lg px-3 py-2">{linkNotice}</div>}

          <LayoutGroup>
            {active.length > 0 && (
              <section className="mb-8">
                <ListHeading icon={LuClock} pulse>{t('search.active')} ({active.length})</ListHeading>
                <div className="space-y-4">
                  <AnimatePresence initial={false} mode="popLayout">
                    {active.map((a) => (
                      <motion.div key={a.request_id} layout layoutId={`run-${a.request_id}`} {...cardIn} transition={{ ...cardIn.transition, ...layoutGlide }}>
                        <SearchCard run={a} snapshot={a.snapshot} query={a.query} onPivot={run} defaultExpanded />
                      </motion.div>
                    ))}
                  </AnimatePresence>
                </div>
              </section>
            )}

            {completed.length > 0 && (
              <section className="mb-8">
                <ListHeading icon={LuSearch} right={t('search.completedKept', { n: completed.length })}>{t('search.completed')} ({completed.length})</ListHeading>
                <div className="space-y-4">
                  <AnimatePresence initial={false} mode="popLayout">
                    {completed.map((c) => (
                      <motion.div key={c.request_id} layout layoutId={`run-${c.request_id}`} {...cardIn} transition={{ ...cardIn.transition, ...layoutGlide }}>
                        <SearchCard run={c} snapshot={c.snapshot} query={c.query} onPivot={run} />
                      </motion.div>
                    ))}
                  </AnimatePresence>
                </div>
              </section>
            )}
          </LayoutGroup>

          {empty && (
            <motion.div className="rounded-xl border border-osint-border bg-osint-surface shadow-sm text-center py-8 px-6 max-w-md mx-auto" initial={{ opacity: 0 }} animate={{ opacity: 1 }}>
              {/* OSINTsaas ClaudeEmptyState: a 56 px tinted icon tile. */}
              <div className="w-14 h-14 mx-auto mb-4 rounded-xl bg-search-accent/10 flex items-center justify-center text-accent" aria-hidden="true">
                <LuSearch size={26} />
              </div>
              <div className="search-serif text-lg font-semibold text-osint-text">{t('search.noneOpen')}</div>
              <div className="text-sm text-osint-muted mt-1">{t('search.noneOpenHint')}</div>
              <button
                type="button"
                className="mt-4 inline-flex items-center gap-1.5 rounded-[0.65rem] bg-search-fill hover:bg-search-fill-hover px-4 py-2 text-sm font-semibold text-white transition-colors duration-200"
                onClick={() => document.getElementById(INPUT_ID)?.focus()}
              >
                <LuSearch size={14} aria-hidden="true" /> {t('search.startSearching')}
              </button>
            </motion.div>
          )}

          {/* Every member's runs, not just this tab's: a run is the workspace's,
            * and opening one attaches it above through /api/search/results. */}
          <div className="pt-4">
            <WorkspaceRuns onOpen={attachRun} />
          </div>
        </div>
      </Page>
    </MotionConfig>
  );
}
