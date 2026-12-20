import React, { useState } from 'react';
import Fold from './Fold.jsx';
import { AnimatePresence, motion } from 'motion/react';
import {
  LuChevronDown, LuChevronUp, LuClock, LuCpu, LuFlaskConical, LuRocket, LuCog, LuFileSearch,
  LuChartColumn, LuSparkles, LuCircleCheck, LuCircleX, LuMessageSquareMore, LuImage, LuDownload, LuArrowRight,
} from 'react-icons/lu';
import EntityChips from './EntityChips.jsx';
import EntityHighlighter from './EntityHighlighter.jsx';
import PipelineView, { searchedValues } from './PipelineView.jsx';
import RunActions from './RunActions.jsx';
import { LinkHoverProvider } from './LinkHover.jsx';
import { StatsPills, ServiceStrip, ResultsPanel, SynthesisSkeleton } from './RunPanels.jsx';
import EntityReviewPanel from './EntityReviewPanel.jsx';
import { runEntities } from './links.js';
import { RunLoader } from '../ui/LiveStatus.jsx';
import { Button, cx } from '../ui/kit.jsx';
import { useT } from '../../i18n/index.js';
import { utcString } from '../../utils/time.js';
import { PHASE_LABEL, roundSuffix, isTerminal } from './pipeline.js';
import {
  HEADER_SLIDE_PX, headerSlide, spinnerOut, phaseFade, progressFade, skeletonBar,
} from './motionPresets.js';

// Phase -> icon / one-line description / left accent (OSINTsaas phaseIcons,
// phaseDescriptions, cardVariants), in this site's tokens. The descriptions
// say what the engine is doing in that phase, nothing more.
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
const PHASE_BORDER = {
  queued: 'border-l-osint-muted', image_analyzing: 'border-l-neon-purple', gpt_analyzing: 'border-l-accent',
  services_assigned: 'border-l-osint-border-bright', services_launching: 'border-l-neon-cyan', agents_working: 'border-l-neon-cyan',
  preliminary_results: 'border-l-neon-green', awaiting_review: 'border-l-accent', followup_analyzing: 'border-l-neon-purple',
  aggregating: 'border-l-accent', completed: 'border-l-neon-green', error: 'border-l-neon-red',
  cancelled: 'border-l-osint-muted',
};

// Expanded/folded per run, kept for the life of the tab so a card that moves
// from Active to Completed (a remount) keeps the state the reader left it in.
const expandedRuns = new Map();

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
      {i > 0 && <LuArrowRight size={15} className="inline mx-1.5 -mt-0.5 text-osint-muted" aria-label="then" />}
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

/**
 * One investigation (OSINTsaas SearchCard, in JapanOSINT's look): phase
 * header with the live spinner, inline progress and the real counters; the
 * entities, a live per-service strip and the synthesis while folded; the full
 * pipeline (stage diagram, linked ENTITIES / SERVICES panels, reasoning) when
 * open; and the raw results as code blocks either way.
 */
export default function SearchCard({ snapshot, query, onPivot, run, defaultExpanded = false }) {
  const { t } = useT();
  const s = snapshot;
  const requestId = run?.request_id || s?.request_id;
  const [expanded, setExpandedState] = useState(() => (requestId && expandedRuns.has(requestId) ? expandedRuns.get(requestId) : defaultExpanded));
  const setExpanded = (fn) => setExpandedState((v) => {
    const next = typeof fn === 'function' ? fn(v) : fn;
    if (requestId) expandedRuns.set(requestId, next);
    return next;
  });
  const streamError = run?.status === 'error' && !isTerminal(s) ? (run.error || 'live progress stream lost') : null;

  if (!s) {
    return (
      <div className="rounded-[10px] border border-osint-border border-l-[3px] border-l-osint-muted bg-osint-surface p-3 space-y-2">
        <div className="flex items-center gap-2">
          {streamError ? null : <RunLoader className="text-xl" label="starting" />}
          <div className="text-sm text-osint-text truncate flex-1">{query}</div>
          {streamError && <span className="text-[11px] text-neon-red">{streamError}</span>}
        </div>
        <div className="text-xs text-osint-muted">{streamError ? 'The run never reported progress.' : 'Starting…'}</div>
        {!streamError && (
          <div className="space-y-1.5 animate-pulse" aria-hidden="true">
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

  return (
    <LinkHoverProvider snap={s}>
      <article className={cx('rounded-[10px] border border-l-4 bg-osint-surface p-3 space-y-3 shadow-lg shadow-black/10 transition-colors duration-500',
        isError ? 'border-neon-red/40' : 'border-osint-border', PHASE_BORDER[phaseKey] || 'border-l-osint-border')}>
        {/* The whole header toggles the card (OSINTsaas), its own controls excepted. */}
        <header
          className="space-y-1.5 -mx-3 -mt-3 px-3 pt-3 pb-1 rounded-t-[10px] cursor-pointer hover:bg-osint-panel/40 transition-colors"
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
              <PhaseIcon size={18} className={cx('flex-shrink-0', isError ? 'text-neon-red' : finished ? 'text-neon-green' : 'text-accent', working && 'animate-pulse')} />
              <span className={cx('text-base font-semibold ml-1.5 truncate', isError ? 'text-neon-red' : 'text-osint-text', working && 'animate-pulse')}>
                {PHASE_LABEL[phaseKey] || phaseKey}{roundSuffix(s)}
              </span>
            </motion.div>
            <AnimatePresence mode="wait">
              {!finished && (
                <motion.span key="progress" className="flex items-center gap-2 ml-1 flex-shrink-0" {...progressFade}>
                  {/* The server's own progress_percent, eased between frames — never extrapolated. */}
                  <span className="hidden sm:block w-24 md:w-32 h-2 rounded-full bg-osint-border/60 overflow-hidden">
                    <span className={cx('block h-full rounded-full transition-[width] duration-300', isError ? 'bg-neon-red' : 'bg-accent')} style={{ width: `${pct}%` }} />
                  </span>
                  <span className={cx('text-xs font-mono tabular-nums', isError ? 'text-neon-red' : 'text-accent')}>{Math.round(pct)}%</span>
                </motion.span>
              )}
            </AnimatePresence>
            <button
              type="button"
              onClick={() => setExpanded((v) => !v)}
              className="ml-auto flex-shrink-0 rounded-md border border-osint-border p-1 text-osint-muted hover:text-accent hover:border-accent/40"
              aria-expanded={expanded}
              aria-label={expanded ? 'Fold the run' : 'Open the run'}
            >
              {expanded ? <LuChevronUp size={14} /> : <LuChevronDown size={14} />}
            </button>
          </div>
          <h3 className="text-lg font-bold text-osint-text truncate" title={s.query || query}><QueryTitle text={s.query || query} /></h3>
          <AnimatePresence mode="wait" initial={false}>
            <motion.p key={phaseKey} className={cx('text-xs text-osint-muted', working && 'animate-pulse')} {...phaseFade}>{PHASE_DESC[phaseKey] || ''}</motion.p>
          </AnimatePresence>
          <StatsPills snap={s} />
          {(started || ended) && (
            <div className="flex flex-wrap gap-x-4 font-mono text-[10px] text-osint-muted">
              {started && <span>started {started}</span>}
              {ended && <span>finished {ended}</span>}
              {took && <span>took {took}</span>}
            </div>
          )}
        </header>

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
        {Array.isArray(s.stage_errors) && s.stage_errors.length > 0 && (
          <div className={cx('rounded-md border px-2 py-1.5 space-y-1', s.degraded ? 'border-neon-red/50 bg-neon-red/10' : 'border-osint-border bg-osint-bg/40')}>
            <div className={cx('text-[11px] font-medium uppercase tracking-wide', s.degraded ? 'text-neon-red' : 'text-osint-muted')}>
              {s.degraded ? 'Degraded investigation' : 'Run notices'}
            </div>
            {s.degraded && (
              <div className="text-[11px] text-osint-text">
                Part of this run did not happen. What is shown below is what was actually collected, not a complete investigation.
              </div>
            )}
            {s.stage_errors.map((e, i) => (
              <div key={i} className="text-[11px] leading-snug">
                <span className={e.severity === 'notice' ? 'text-osint-muted' : 'text-accent'}>{e.stage} · {e.code}</span>
                {e.detail && <span className="text-osint-muted"> — {e.detail}</span>}
              </div>
            ))}
          </div>
        )}

        {s.awaiting_user_action && s.review && <EntityReviewPanel requestId={requestId} snap={s} />}

        {/* Folded summary and expanded detail swap with a height tween
            (Fold), so the card grows and shrinks instead of jumping. */}
        <Fold open={!expanded}>
          <div className="space-y-3">
            {s.gpt_thinking && <div className="text-xs text-osint-muted italic line-clamp-2">{s.gpt_thinking}</div>}
            <EntityChips entities={s.entities} discovered={s.discovered_entities} onPivot={onPivot} title={t('pipeline.entities')} />
            <ServiceStrip snap={s} />
            {s.results?.synthesis ? (
              <div className="rounded-[10px] border border-accent/25 bg-gradient-to-r from-accent/10 to-accent/[0.02] p-3 space-y-1.5">
                <div className="flex items-center gap-1.5 font-mono text-[10px] font-semibold uppercase tracking-[0.12em] text-accent"><LuSparkles size={11} /> Synthesis</div>
                <div className="text-sm text-osint-text whitespace-pre-wrap leading-relaxed">
                  <EntityHighlighter text={s.results.synthesis} entities={runEntities(s)} onPivot={onPivot} searched={searchedValues(s)} />
                </div>
              </div>
            ) : (working && s.phase === 'aggregating' ? <SynthesisSkeleton /> : null)}
          </div>
        </Fold>

        <Fold open={expanded}>
          <div className="border-t border-osint-border pt-3">
            <PipelineView run={runObj} onPivot={onPivot} />
          </div>
        </Fold>

        <ResultsPanel snap={s} requestId={requestId} />

        <div className="flex flex-wrap items-center justify-between gap-2 pt-1">
          <button
            type="button"
            onClick={() => setExpanded((v) => !v)}
            className="inline-flex items-center gap-1 text-[11px] text-osint-muted hover:text-accent"
            aria-expanded={expanded}
          >
            {expanded ? <LuChevronUp size={12} /> : <LuChevronDown size={12} />}
            {expanded ? 'Hide pipeline' : 'Pipeline & details'}
          </button>
          {finished && requestId && (
            <div className="flex flex-wrap items-center gap-1.5">
              <Button size="sm" onClick={() => exportRun(s, requestId)} title="Download this run (the snapshot the server sent) as JSON"><LuDownload size={12} /> Export JSON</Button>
              <RunActions requestId={requestId} query={s.query || query} link={`${typeof window !== 'undefined' ? window.location.origin : ''}/search?run=${encodeURIComponent(requestId)}`} />
            </div>
          )}
        </div>
      </article>
    </LinkHoverProvider>
  );
}
