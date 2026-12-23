import React, { useEffect, useState } from 'react';
import Fold, { SwapFold } from './Fold.jsx';
import { AnimatePresence, motion } from 'motion/react';
import {
  LuChevronDown, LuChevronUp, LuClock, LuCpu, LuFlaskConical, LuRocket, LuCog, LuFileSearch,
  LuChartColumn, LuSparkles, LuCircleCheck, LuCircleX, LuMessageSquareMore, LuImage, LuDownload, LuArrowRight,
} from 'react-icons/lu';
import EntityChips from './EntityChips.jsx';
import EntityHighlighter from './EntityHighlighter.jsx';
import PipelineView, { searchedValues } from './PipelineView.jsx';
import RunActions, { ACTION_ICON_BTN } from './RunActions.jsx';
import { LinkHoverProvider } from './LinkHover.jsx';
import { StatsPills, ServiceStrip, ResultsPanel, SynthesisSkeleton } from './RunPanels.jsx';
import EntityReviewPanel from './EntityReviewPanel.jsx';
import { runEntities } from './links.js';
import { RunLoader } from '../ui/LiveStatus.jsx';
import { Button, cx } from '../ui/kit.jsx';
import { useT } from '../../i18n/index.js';
import { utcString } from '../../utils/time.js';
import { PHASE_LABEL, roundSuffix, isTerminal, isDegraded, stageErrorHeadline, stageErrorStageLabel } from './pipeline.js';
import {
  HEADER_SLIDE_PX, headerSlide, spinnerOut, phaseFade, progressFade, skeletonBar,
} from './motionPresets.js';

// Phase -> icon / one-line description / left edge (OSINTsaas phaseIcons,
// phaseDescriptions, cardVariants). The descriptions say what the engine is
// doing in that phase, nothing more.
const PHASE_ICON = {
  queued: LuClock, image_analyzing: LuImage, gpt_analyzing: LuFlaskConical, services_assigned: LuCpu,
  services_launching: LuRocket, agents_working: LuCog, preliminary_results: LuFileSearch,
  awaiting_review: LuMessageSquareMore, followup_analyzing: LuFlaskConical, aggregating: LuChartColumn,
  completed: LuCircleCheck, error: LuCircleX, cancelled: LuCircleX,
};
const PHASE_DESC = {
  queued: 'Waiting for a pipeline slot.',
  image_analyzing: 'Reading the image and its metadata.',
  gpt_analyzing: 'The model is reading the query to pick out entities and services.',
  services_assigned: 'Services chosen for the entities found.',
  services_launching: 'Starting the services.',
  agents_working: 'Services are querying their sources — each one reports its own status below.',
  preliminary_results: 'First answers are in and being checked.',
  awaiting_review: 'Waiting for review of the discovered entities.',
  followup_analyzing: 'The model is reading the results for entities worth a follow-up round.',
  aggregating: 'Combining every answer into the synthesis.',
  completed: 'Finished. Everything below is what the services actually returned.',
  error: 'The run stopped with an error.',
  cancelled: 'Cancelled by its owner at an entity review. Everything below is what was gathered before that.',
};
// OSINTsaas phase edge hues (SearchCard.js cardVariants, Tailwind 500s).
const PHASE_BORDER = {
  queued: 'border-l-gray-500', image_analyzing: 'border-l-purple-500', gpt_analyzing: 'border-l-search-accent',
  services_assigned: 'border-l-gray-600', services_launching: 'border-l-blue-500', agents_working: 'border-l-blue-400',
  preliminary_results: 'border-l-green-500', awaiting_review: 'border-l-search-accent', followup_analyzing: 'border-l-purple-500',
  aggregating: 'border-l-search-accent', completed: 'border-l-green-500', error: 'border-l-red-500',
  cancelled: 'border-l-gray-500',
};

// Expanded/folded per run, kept for the life of the tab so a card that moves
// from Active to Completed (a remount) keeps the state the reader left it in.
const expandedRuns = new Map();

/** At 768 px and up the finished run's actions sit in the header as icon
 *  buttons; below, they stay in the footer with their labels. */
const WIDE_QUERY = '(min-width: 768px)';
function useWide() {
  const [wide, setWide] = useState(() => (typeof window !== 'undefined' && typeof window.matchMedia === 'function' ? window.matchMedia(WIDE_QUERY).matches : false));
  useEffect(() => {
    if (typeof window === 'undefined' || typeof window.matchMedia !== 'function') return undefined;
    const mq = window.matchMedia(WIDE_QUERY);
    const on = () => setWide(mq.matches);
    mq.addEventListener?.('change', on);
    return () => mq.removeEventListener?.('change', on);
  }, []);
  return wide;
}

function fmtTime(sec) {
  if (!Number.isFinite(sec) || sec <= 0) return null;
  return utcString(new Date(sec * 1000), { timeOnly: true });
}
function fmtDuration(sec) {
  if (!Number.isFinite(sec) || sec < 0) return null;
  if (sec < 60) return `${Math.round(sec)} s`;
  const m = Math.floor(sec / 60);
  return `${m} min ${Math.round(sec % 60)} s`;
}

/** OSINTsaas splits "original → AI context" queries with an arrow glyph. */
function QueryTitle({ text }) {
  const parts = String(text || '').split(' → ');
  if (parts.length < 2) return <>{text}</>;
  return parts.map((p, i) => (
    <React.Fragment key={i}>
      {i > 0 && <LuArrowRight size={16} className="inline mx-1.5 -mt-0.5 text-osint-muted" aria-label="then" />}
      {p}
    </React.Fragment>
  ));
}

/** Clicks on the header toggle the card, except on its own controls. */
function isControl(target) {
  return Boolean(target?.closest?.('button, a, input, select, textarea, [role="button"]'));
}

function exportRun(snapshot, requestId) {
  const blob = new Blob([JSON.stringify(snapshot, null, 2)], { type: 'application/json' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = `japanosint-search-${requestId || 'run'}.json`;
  a.click();
  URL.revokeObjectURL(url);
}

/** The synthesis band (OSINTsaas summary band): warm gradient, its own
 *  chevron folds the body. */
function SynthesisBand({ text, snap, onPivot }) {
  const [open, setOpen] = useState(true);
  return (
    <div className="rounded-lg p-4" style={{ background: 'var(--search-summary)' }}>
      <button type="button" onClick={() => setOpen((v) => !v)} aria-expanded={open} className="w-full flex items-center gap-2 text-left">
        <LuSparkles size={16} className="text-search-load flex-shrink-0" aria-hidden="true" />
        <span className="text-sm font-medium text-search-load">Synthesis</span>
        <LuChevronDown size={16} className={cx('ml-auto text-search-load transition-transform duration-200', !open && '-rotate-90')} aria-hidden="true" />
      </button>
      <Fold open={open} keepMounted speed="inner">
        <div className="pt-2 text-sm text-osint-text whitespace-pre-wrap leading-relaxed">
          <EntityHighlighter text={text} entities={runEntities(snap)} onPivot={onPivot} searched={searchedValues(snap)} />
        </div>
      </Fold>
    </div>
  );
}

const CARD = 'rounded-xl bg-search-card shadow-search-card overflow-hidden border-l-4 transition-colors duration-500';

/**
 * One investigation (OSINTsaas SearchCard): a white / near-black card with a
 * 4 px phase edge; a header with the glyph loader in a fixed 28 px slot, the
 * phase, the server's own progress, the query in serif, the real counters and
 * the times; the entities, a live per-service strip and the synthesis while
 * folded; the full pipeline (stage diagram, linked ENTITIES / SERVICES
 * panels, reasoning) when open; and the raw results as code either way.
 */
export default function SearchCard({ snapshot, query, onPivot, run, defaultExpanded = false }) {
  const { t } = useT();
  const wide = useWide();
  const s = snapshot;
  const requestId = run?.request_id || s?.request_id;
  const [notesOpen, setNotesOpen] = useState(false);
  const [expanded, setExpandedState] = useState(() => (requestId && expandedRuns.has(requestId) ? expandedRuns.get(requestId) : defaultExpanded));
  const setExpanded = (fn) => setExpandedState((v) => {
    const next = typeof fn === 'function' ? fn(v) : fn;
    if (requestId) expandedRuns.set(requestId, next);
    return next;
  });
  const streamError = run?.status === 'error' && !isTerminal(s) ? (run.error || 'live progress stream lost') : null;

  if (!s) {
    return (
      <div className={cx(CARD, 'border-l-gray-500 p-4 sm:p-6 space-y-3')}>
        <div className="flex items-center gap-2">
          {streamError ? null : <RunLoader className="text-xl" label="starting" />}
          <div className="search-serif text-xl font-bold text-osint-text truncate flex-1">{query}</div>
          {streamError && <span className="text-[11px] text-neon-red">{streamError}</span>}
        </div>
        <div className="text-sm text-osint-muted">{streamError ? 'The run never reported progress.' : 'Starting…'}</div>
        {!streamError && (
          <div className="space-y-2 animate-pulse" aria-hidden="true">
            {['w-2/3', 'w-1/2', 'w-5/6'].map((w, i) => (
              <motion.div key={w} className={cx('h-2 rounded bg-accent/15', w)} {...skeletonBar(i)} />
            ))}
          </div>
        )}
      </div>
    );
  }

  const isError = s.phase === 'error';
  const finished = isTerminal(s);
  const working = !finished && !streamError;
  const pct = Math.max(0, Math.min(100, s.progress_percent || 0));
  const runObj = run || { request_id: requestId, snapshot: s, status: finished ? (isError ? 'error' : 'completed') : 'running' };
  const phaseKey = finished && !isError && s.phase !== 'cancelled' ? 'completed' : s.phase;
  const PhaseIcon = PHASE_ICON[phaseKey] || LuCog;
  const started = fmtTime(s.created_at);
  const ended = finished ? fmtTime(s.updated_at) : null;
  const took = finished && s.created_at && s.updated_at ? fmtDuration(s.updated_at - s.created_at) : null;
  const link = `${typeof window !== 'undefined' ? window.location.origin : ''}/search?run=${encodeURIComponent(requestId)}`;
  const showActions = finished && requestId;
  const hasNotes = streamError || (Array.isArray(s.stage_errors) && s.stage_errors.length > 0);
  // Both start folded; a degraded run's tag stays red so it reads at a glance.
  const notesShown = notesOpen;
  const degraded = isDegraded(s);
  const notesId = `run-notices-${requestId || 'live'}`;

  return (
    <LinkHoverProvider snap={s}>
      {/* An error run keeps a red outline: it must not look like a success. */}
      <article className={cx(CARD, isError && 'border border-neon-red/40 border-l-4', PHASE_BORDER[phaseKey] || 'border-l-gray-500')}>
        {/* The whole header toggles the card (OSINTsaas), its own controls excepted. */}
        <header
          className="pt-4 px-4 pb-3 sm:pt-6 sm:px-6 sm:pb-4 cursor-pointer hover:bg-search-hover transition-colors duration-150"
          onClick={(e) => { if (!isControl(e.target)) setExpanded((v) => !v); }}
        >
          <div className="flex items-center gap-2 min-w-0">
            {/* OSINTsaas phase row: a fixed 28 px loader slot, then icon and
              * label. When the run ends the loader fades out and the row
              * slides into its slot. */}
            <motion.div className="flex items-center gap-px min-w-0" initial={false} animate={{ x: finished || streamError ? HEADER_SLIDE_PX : 0 }} transition={headerSlide}>
              <span className="w-7 h-7 flex items-center justify-center flex-shrink-0">
                <AnimatePresence>
                  {working && (
                    <motion.span key="loader" className="inline-flex" {...spinnerOut}>
                      <RunLoader className="text-xl" label="run in progress" />
                    </motion.span>
                  )}
                </AnimatePresence>
              </span>
              <PhaseIcon className={cx('w-5 h-5 flex-shrink-0', isError ? 'text-neon-red' : finished ? 'text-neon-green' : 'text-accent', working && 'animate-pulse')} />
              <span className={cx('text-lg font-semibold ml-1.5 truncate', isError ? 'text-neon-red' : 'text-osint-text', working && 'animate-pulse')}>
                {PHASE_LABEL[phaseKey] || phaseKey}{roundSuffix(s)}
              </span>
            </motion.div>
            <AnimatePresence mode="wait">
              {!finished && (
                <motion.span key="progress" className="flex items-center gap-2 ml-1 flex-shrink-0" {...progressFade}>
                  {/* The server's own progress_percent, eased between frames — never extrapolated. */}
                  <span className="hidden sm:block w-24 md:w-32 h-2 rounded-full bg-osint-border overflow-hidden">
                    <span className={cx('block h-full rounded-full transition-all duration-300', isError ? 'bg-neon-red' : 'bg-search-accent')} style={{ width: `${pct}%` }} />
                  </span>
                  <span className={cx('text-xs tabular-nums', isError ? 'text-neon-red' : 'text-osint-muted')}>{Math.round(pct)}%</span>
                </motion.span>
              )}
            </AnimatePresence>
            <div className="ml-auto flex items-center gap-1.5 flex-shrink-0">
              {showActions && wide && (
                <>
                  <button type="button" onClick={() => exportRun(s, requestId)} title="Download this run (the snapshot the server sent) as JSON" aria-label="Export JSON" className={ACTION_ICON_BTN}>
                    <LuDownload size={16} aria-hidden="true" />
                  </button>
                  <RunActions compact requestId={requestId} query={s.query || query} link={link} />
                </>
              )}
              <button
                type="button"
                onClick={() => setExpanded((v) => !v)}
                className={ACTION_ICON_BTN}
                aria-expanded={expanded}
                aria-label={expanded ? 'Fold the run' : 'Open the run'}
              >
                {expanded ? <LuChevronUp size={16} /> : <LuChevronDown size={16} />}
              </button>
            </div>
          </div>
          <h3 className="search-serif mt-2 text-xl font-bold leading-tight text-osint-text truncate" title={s.query || query}><QueryTitle text={s.query || query} /></h3>
          <AnimatePresence mode="wait" initial={false}>
            <motion.p key={phaseKey} className={cx('mt-1 text-sm text-osint-muted', working && 'animate-pulse')} {...phaseFade}>{PHASE_DESC[phaseKey] || ''}</motion.p>
          </AnimatePresence>
          <div className="mt-3"><StatsPills snap={s} /></div>
          {(started || ended) && (
            <div className="mt-2 flex flex-wrap gap-x-4 text-[13px] text-osint-muted">
              {started && <span>started {started}</span>}
              {ended && <span>finished {ended}</span>}
              {took && <span>took {took}</span>}
            </div>
          )}
        </header>

        {hasNotes && (
          <div className="px-4 sm:px-6 pb-4 space-y-3">
            {streamError && (
              <div className="rounded-md border border-neon-red/40 bg-neon-red/10 px-2 py-1.5 text-[11px] text-neon-red">
                Live progress lost — {streamError}. What is shown is the last snapshot the server gave us.
              </div>
            )}

            {/* A run whose ANALYSIS STAGE FAILED must not look like one that
                succeeded. When llama-server is unreachable the pipeline still walks
                the whole phase ladder to "completed" at 100%, so the progress bar
                says nothing is wrong. The server names every stage it could not
                complete (`stage_errors`, severity error|notice) and this is where
                the user sees it. `notice` rows are not failures: they are
                bounded-view disclosures, e.g. the service catalogue being trimmed
                to a prompt budget. */}
            {/* Folded behind a counted tag: notices are on every run and
                cluttered the card. Both start folded; a degraded run's tag
                stays red, so a partial run never looks like a clean one. This
                is the one place stage failures are listed (the pipeline view
                no longer repeats them), so each row carries the human stage
                label and headline as well as the raw stage · code. */}
            {Array.isArray(s.stage_errors) && s.stage_errors.length > 0 && (
              <div>
                <button
                  type="button"
                  onClick={() => setNotesOpen(!notesShown)}
                  aria-expanded={notesShown}
                  aria-controls={notesId}
                  className={cx('inline-flex items-center gap-1.5 rounded-full px-2.5 py-0.5 text-[11px] font-medium uppercase tracking-wide transition-colors duration-150',
                    degraded ? 'bg-neon-red/15 text-neon-red hover:bg-neon-red/25' : 'bg-osint-bg/60 text-osint-muted hover:text-osint-text')}
                >
                  {degraded ? 'Degraded investigation' : 'Run notices'}
                  <span className={cx('rounded-full px-1.5 tabular-nums normal-case', degraded ? 'bg-neon-red/20' : 'bg-osint-border')}>{s.stage_errors.length}</span>
                  <LuChevronDown size={12} aria-hidden="true" className={cx('transition-transform duration-200', notesShown && 'rotate-180')} />
                </button>
                <Fold open={notesShown} keepMounted id={notesId}>
                  <div className={cx('mt-2 rounded-md px-2.5 py-2 space-y-1.5', degraded ? 'bg-neon-red/10' : 'bg-osint-bg/60')}>
                    {degraded && (
                      <div className="text-[11px] text-osint-text">{t('pipeline.degradedMsg')}</div>
                    )}
                    {s.stage_errors.map((e, i) => {
                      const notice = e.severity === 'notice';
                      return (
                        <div key={i} className="text-[11px] leading-snug" data-severity={notice ? 'notice' : 'error'}>
                          <span className={notice ? 'text-osint-text' : 'text-neon-red'}>{stageErrorStageLabel(e.stage)}: {stageErrorHeadline(e.code)}</span>
                          <span className={cx('ml-1.5 font-mono', notice ? 'text-osint-muted' : 'text-accent')}>{e.stage} · {e.code}</span>
                          {e.detail && <div className="text-osint-muted font-mono break-words">{e.detail}</div>}
                        </div>
                      );
                    })}
                  </div>
                </Fold>
              </div>
            )}
          </div>
        )}

        {s.awaiting_user_action && s.review && (
          <div className="px-4 sm:px-6 pb-6"><EntityReviewPanel requestId={requestId} snap={s} /></div>
        )}

        {/* Folded summary and expanded detail replace each other in one
            height container (SwapFold): the card grows and shrinks in one
            tween while the bodies crossfade, and settles without a jump.
            The strip's border and tint stay put; only the bodies fade. */}
        <SwapFold swapKey={expanded ? 'expanded' : 'folded'} className="border-t border-osint-border bg-search-strip">
          {expanded ? (
            <div className="px-4 sm:px-6 py-4">
              <PipelineView run={runObj} onPivot={onPivot} />
            </div>
          ) : (
            <div className="px-4 sm:px-6 py-4 space-y-3">
              {s.gpt_thinking && <div className="text-sm text-osint-muted italic line-clamp-2">{s.gpt_thinking}</div>}
              <EntityChips entities={s.entities} discovered={s.discovered_entities} onPivot={onPivot} title={t('pipeline.entities')} />
              <ServiceStrip snap={s} />
              {s.results?.synthesis ? (
                <SynthesisBand text={s.results.synthesis} snap={s} onPivot={onPivot} />
              ) : (working && s.phase === 'aggregating' ? <SynthesisSkeleton /> : null)}
            </div>
          )}
        </SwapFold>

        <ResultsPanel snap={s} requestId={requestId} variant="strip" />

        <div className="border-t border-osint-border px-4 sm:px-6 py-3 flex flex-wrap items-center justify-between gap-2">
          <button
            type="button"
            onClick={() => setExpanded((v) => !v)}
            className="inline-flex items-center gap-1 text-xs text-osint-muted hover:text-accent transition-colors duration-150"
            aria-expanded={expanded}
          >
            {expanded ? <LuChevronUp size={14} /> : <LuChevronDown size={14} />}
            {expanded ? 'Hide pipeline' : 'Pipeline & details'}
          </button>
          {showActions && !wide && (
            <div className="flex flex-wrap items-center gap-1.5">
              <Button size="sm" onClick={() => exportRun(s, requestId)} title="Download this run (the snapshot the server sent) as JSON"><LuDownload size={12} /> Export JSON</Button>
              <RunActions requestId={requestId} query={s.query || query} link={link} />
            </div>
          )}
        </div>
      </article>
    </LinkHoverProvider>
  );
}
