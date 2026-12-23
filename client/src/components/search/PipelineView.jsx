import React, { useEffect, useRef, useState } from 'react';
import Fold, { SwapFold } from './Fold.jsx';
import { LuCheck, LuX, LuChevronDown, LuChevronUp, LuSparkles } from 'react-icons/lu';
import EntityHighlighter from './EntityHighlighter.jsx';
import { cx, SectionLabel, Pill } from '../ui/kit.jsx';
import { useT } from '../../i18n/index.js';
import { ClaudeSpinner } from '../ui/LiveStatus.jsx';
import { EntitiesPanel, ServicesPanel, SynthesisSkeleton } from './RunPanels.jsx';
import { runEntities, parseServiceEntities, entityKey } from './links.js';
import {
  STAGES, LAST_STAGE, pipelineStages, targetStageIndex, roundSuffix, isTerminal,
  stageFailures, stageErrorHeadline, stageErrorStageLabel,
} from './pipeline.js';

/* ------------------------------------------------------------------------
 * Port of the iOS PipelineView: the walked stage diagram, the degraded
 * banner, the synthesis, the service queue with per-service attribution, the
 * entity cross-link rows and the LLM reasoning block.
 * ---------------------------------------------------------------------- */

/** StageAnimator: walks the DISPLAYED stage forward one step per second so a
 *  backend that jumps several phases between frames still reads. Forward-only;
 *  an already-finished run seeds straight to done. */
export function useStageAnimator(snap, finished) {
  const errored = snap?.phase === 'error';
  const target = (finished && !errored) ? LAST_STAGE : targetStageIndex(snap);
  const seeded = useRef(false);
  const [shown, setShown] = useState(() => (finished ? LAST_STAGE : targetStageIndex(snap)));
  const targetRef = useRef(target);
  useEffect(() => {
    if (!seeded.current) { seeded.current = true; return; }
    targetRef.current = Math.max(targetRef.current, target);
  }, [target]);
  useEffect(() => {
    if (shown >= targetRef.current) return undefined;
    const t = setTimeout(() => setShown((s) => Math.min(s + 1, targetRef.current)), 1000);
    return () => clearTimeout(t);
  }, [shown, target]);
  return { shown: Math.min(shown, LAST_STAGE), finished, errored };
}

function StageGlyph({ state }) {
  if (state === 'done') return <span className="w-5 h-5 rounded-full bg-neon-green/15 text-neon-green flex items-center justify-center"><LuCheck size={12} /></span>;
  if (state === 'current') return <span className="w-5 h-5 flex items-center justify-center text-[15px]"><ClaudeSpinner /></span>;
  if (state === 'error') return <span className="w-5 h-5 rounded-full bg-neon-red/15 text-neon-red flex items-center justify-center"><LuX size={12} /></span>;
  return <span className="w-5 h-5 flex items-center justify-center"><span className="w-2.5 h-2.5 rounded-full border border-osint-border-bright" /></span>;
}

function StageRow({ stage, state, isLast, connectorDone, suffix }) {
  const tone = state === 'done' ? 'text-osint-text' : state === 'current' ? 'text-neon-cyan' : state === 'error' ? 'text-neon-red' : 'text-osint-muted';
  return (
    <div className="flex items-stretch gap-3">
      <div className="flex flex-col items-center">
        <StageGlyph state={state} />
        {!isLast && <span className={cx('w-px flex-1 my-0.5', connectorDone ? 'bg-neon-green/40' : 'bg-osint-border')} />}
      </div>
      <div className={cx('text-sm pb-3 flex items-baseline gap-2 min-w-0', tone)}>
        <span className="truncate">{stage.title}{suffix}</span>
        <span className="text-[10px] font-mono text-osint-muted">{state === 'done' ? 'done' : state === 'current' ? 'in progress' : state === 'error' ? 'failed' : 'pending'}</span>
      </div>
    </div>
  );
}

export function StageDiagram({ snap, finished, animator }) {
  const { shown, errored } = animator;
  const staticRows = pipelineStages(snap);
  const rows = STAGES.map((s, i) => {
    let state;
    if (i < shown) state = 'done';
    else if (i === shown) state = errored ? 'error' : (finished && i >= LAST_STAGE ? 'done' : 'current');
    else state = 'pending';
    // Once the walk has caught up with a finished run, paint the real
    // per-stage verdict (a stage that produced nothing is an error).
    if (finished && !errored && shown >= LAST_STAGE) state = staticRows[i].state;
    return { stage: s, state };
  });
  return (
    <div className="pt-1">
      {rows.map((r, i) => (
        <StageRow
          key={r.stage.key}
          stage={r.stage}
          state={r.state}
          isLast={i === rows.length - 1}
          connectorDone={r.state === 'done'}
          suffix={r.stage.key === 'followup_analyzing' ? roundSuffix(snap) : ''}
        />
      ))}
    </div>
  );
}

export function DegradedSection({ snap }) {
  const { t } = useT();
  const failures = stageFailures(snap);
  if (!failures.length) return null;
  return (
    <section className="rounded-[10px] border border-neon-red/40 bg-neon-red/10 p-3 space-y-2">
      <div className="font-mono text-[10px] font-semibold uppercase tracking-[0.12em] text-neon-red">{t('pipeline.degraded')}</div>
      <p className="text-xs text-osint-text">
        {t('pipeline.degradedMsg')}
      </p>
      <ul className="space-y-1">
        {failures.map((f, i) => (
          <li key={i} className="text-xs">
            <span className="text-osint-text">{stageErrorStageLabel(f.stage)}</span>
            <span className="text-osint-muted"> · </span>
            <span className="text-neon-red">{stageErrorHeadline(f.code)}</span>
            {f.detail && <div className="text-[11px] text-osint-muted font-mono break-words">{f.detail}</div>}
          </li>
        ))}
      </ul>
    </section>
  );
}

/** Every lower-cased entity value some service was called for (the
 *  OSINTsaas "searched" dot in highlighted text). */
export function searchedValues(snap) {
  const out = new Set();
  for (const s of snap?.services || []) for (const e of parseServiceEntities(s.entities)) out.add(entityKey(e.value));
  for (const r of snap?.results?.services || []) if (r.entity) out.add(entityKey(r.entity));
  return out;
}

export function SynthesisSection({ snap, onPivot, finished }) {
  const { t } = useT();
  const text = snap?.results?.synthesis;
  // A run that is aggregating has not written its synthesis yet: say so
  // instead of leaving a hole.
  if (!text) return !finished && snap?.phase === 'aggregating' ? <SynthesisSkeleton /> : null;
  const degraded = stageFailures(snap).some((f) => f.stage === 'synthesis');
  return (
    <section className="space-y-1.5">
      <SectionLabel right={degraded ? <Pill tone="danger">{t('pipeline.fallbackSynthesis')}</Pill> : null}>
        <span className="inline-flex items-center gap-1 text-accent"><LuSparkles size={11} /> {t('pipeline.synthesis')}</span>
      </SectionLabel>
      <div className="rounded-[10px] border border-accent/25 bg-gradient-to-r from-accent/10 to-accent/[0.02] p-3 text-sm text-osint-text leading-relaxed whitespace-pre-wrap">
        <EntityHighlighter text={text} entities={runEntities(snap)} onPivot={onPivot} searched={searchedValues(snap)} />
      </div>
    </section>
  );
}

export function ThinkingSection({ snap }) {
  const { t } = useT();
  const text = snap?.gpt_thinking;
  const [open, setOpen] = useState(false);
  if (!text) return null;
  return (
    <section className="space-y-1.5">
      <button type="button" onClick={() => setOpen((v) => !v)} className="w-full" aria-expanded={open}>
        <SectionLabel right={open ? <LuChevronUp size={12} className="text-osint-muted" /> : <LuChevronDown size={12} className="text-osint-muted" />}>{t('pipeline.reasoning')}</SectionLabel>
      </button>
      <Fold open={open} speed="inner"><div className="text-xs text-osint-muted italic whitespace-pre-wrap leading-relaxed">{text}</div></Fold>
    </section>
  );
}

/** The full detail view (SearchRunDetailView), used inside an expanded card:
 *  the walked stage diagram, degraded banner, synthesis, the ENTITIES and
 *  SERVICES panels (linked on hover) and the LLM reasoning. Raw results are
 *  the card's own panel, so they exist folded or not. */
export default function PipelineView({ run, onPivot }) {
  const { t } = useT();
  const snap = run?.snapshot;
  const finished = Boolean(run?.status === 'completed' || run?.status === 'error' || isTerminal(snap));
  const animator = useStageAnimator(snap, finished);
  const [collapsed, setCollapsed] = useState(false);
  const cur = STAGES[Math.min(animator.shown, LAST_STAGE)];
  return (
    <div className="space-y-3">
      <section className="space-y-1.5">
        <button type="button" onClick={() => setCollapsed((v) => !v)} className="w-full" aria-expanded={!collapsed}>
          <SectionLabel right={collapsed ? <LuChevronDown size={12} className="text-osint-muted" /> : <LuChevronUp size={12} className="text-osint-muted" />}>{t('pipeline.pipeline')}</SectionLabel>
        </button>
        {/* The diagram folds to its current stage: one height container,
          * the two bodies crossfading (SwapFold), so the section neither
          * jitters nor snaps a margin when it settles. */}
        <SwapFold swapKey={collapsed ? 'stage' : 'diagram'} speed="inner">
          {collapsed ? (
            <StageRow stage={cur} state={animator.errored ? 'error' : (finished && animator.shown >= LAST_STAGE ? 'done' : 'current')} isLast connectorDone={false} suffix={cur.key === 'followup_analyzing' ? roundSuffix(snap) : ''} />
          ) : (
            <StageDiagram snap={snap} finished={finished} animator={animator} />
          )}
        </SwapFold>
      </section>
      <DegradedSection snap={snap} />
      <SynthesisSection snap={snap} onPivot={onPivot} finished={finished} />
      <EntitiesPanel snap={snap} onPivot={onPivot} />
      <ServicesPanel snap={snap} />
      <ThinkingSection snap={snap} />
    </div>
  );
}
