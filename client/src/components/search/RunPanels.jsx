import React, { useEffect, useMemo, useState } from 'react';
import {
  LuChevronDown, LuTag, LuWrench, LuChartNoAxesColumn, LuSparkles, LuCog, LuSearch, LuGlobe,
  LuExternalLink, LuArrowRight, LuCheck, LuUserRound, LuBot, LuCircleDashed, LuKeyRound, LuX,
} from 'react-icons/lu';
import { useNavigate } from 'react-router';
import { AnimatePresence, motion } from 'motion/react';
import Fold from './Fold.jsx';
import { cx, Pill } from '../ui/kit.jsx';
import { EntityPill, entityProfilePath } from './EntityChips.jsx';
import CodeBlock from '../ui/CodeBlock.jsx';
import { ClaudeSpinner, LiveStatusBadge, RunLoader, StatusMark } from '../ui/LiveStatus.jsx';
import { useLink, useLinkContext, linkClass } from './LinkHover.jsx';
import {
  runEntities, servicesForEntity, entitiesForService, entityKey, entityFacts, parseCoordinates, REL_LABEL,
} from './links.js';
import {
  serviceStatusView, callStatus, statusCounts, STATUS_VIEW, liveSourceView, finalSourceStatus,
} from './serviceStatus.js';
import HostIcon from './HostIcon.jsx';
import { formatPayload } from '../ui/jsonTokens.js';
import { OutcomeText, ProvenanceLine } from './Outcome.jsx';
import { SearchLinks, serviceDisplayName } from './pipeline.js';
import { entityVisual, TAG_RADIUS } from '../../utils/entityVisuals.js';
import { chipPop, skeletonBar } from './motionPresets.js';
import { formatElapsed, isTimedRunning, queryingLabel, serviceElapsedMs } from './serviceTiming.js';

/**
 * Milliseconds since the snapshot carrying `snap.snapshot_at_ms` arrived,
 * re-rendered every 250 ms while any service is running. A running row's
 * elapsed figure is the engine's reading plus this — never the client's own
 * guess of when the service started (serviceTiming.js).
 */
export function useSinceSnapshot(snap) {
  const at = snap?.snapshot_at_ms ?? null;
  // Arrival time and the clock are both read in callbacks, never during
  // render (react-hooks purity): `received` notes when this snapshot
  // arrived, `now` is advanced by the 250 ms ticker while a row runs.
  const [received, setReceived] = useState({ at: null, t: 0 });
  const [now, setNow] = useState(0);
  useEffect(() => {
    const id = setTimeout(() => { const t = Date.now(); setReceived({ at, t }); setNow(t); }, 0);
    return () => clearTimeout(id);
  }, [at]);
  const live = (snap?.services || []).some(isTimedRunning);
  useEffect(() => {
    if (!live) return undefined;
    const h = setInterval(() => setNow(Date.now()), 250);
    return () => clearInterval(h);
  }, [live]);
  if (at == null || received.at !== at) return 0;
  return Math.max(0, now - received.t);
}

/** "querying X · 3.2 s" / "4.1 s" for a row, from the engine's readings. */
function TimingNote({ svc, since, className }) {
  const el = formatElapsed(serviceElapsedMs(svc, since));
  const q = isTimedRunning(svc) ? queryingLabel(svc) : '';
  if (!el && !q) return null;
  return (
    <span className={cx('font-mono text-[10px] tabular-nums truncate', className)}
      title={q ? (svc.querying || []).map((s) => s.source_id).join(', ') : 'measured by the engine'}>
      {q}{q && el ? ' · ' : ''}{el}
    </span>
  );
}

/* ------------------------------------------------------------------------
 * The expanded run sections, transposed from OSINTsaas SearchCard:
 * collapsible ENTITIES / SERVICES / RESULTS panels with a count in the
 * header, entity rows and service cards that reveal their cross-links on
 * hover, live per-service status, and the raw results as code blocks.
 * ---------------------------------------------------------------------- */

export function slug(s) { return String(s || '').toLowerCase().replace(/[^a-z0-9]+/g, '-'); }

/** Header + body that folds with a height tween (Fold). The body stays
 *  mounted while folded (find-in-page and tests still see it).
 *
 *   variant  'panel' (a rounded tile, inside the pipeline view) or 'strip'
 *            (a full-bleed section of the card, OSINTsaas's grey strips).
 *   speed    the fold speed: inner panels 'inner', card sections 'section'. */
export function Collapsible({ icon: Icon, iconClassName, title, count, right, open, onToggle, children, className, variant = 'panel', speed = 'inner' }) {
  const strip = variant === 'strip';
  return (
    <section className={cx(strip ? 'border-t border-osint-border bg-search-strip' : 'rounded-lg border border-osint-border bg-search-strip', className)}>
      <button type="button" onClick={onToggle} aria-expanded={open}
        className={cx('w-full flex items-center gap-2 text-left', strip ? 'px-4 sm:px-6 pt-4 pb-2' : 'px-3 py-2.5')}>
        {Icon && <Icon size={16} className={cx(iconClassName || 'text-osint-muted', 'flex-shrink-0')} aria-hidden="true" />}
        <span className="search-serif text-sm font-medium text-osint-text">{title}</span>
        {count !== undefined && <span className="text-xs tabular-nums text-osint-muted">({count})</span>}
        <span className="ml-auto flex items-center gap-2">{right}</span>
        <LuChevronDown size={16} className={cx('text-osint-muted transition-transform duration-200 flex-shrink-0', !open && '-rotate-90')} />
      </button>
      <Fold open={open} keepMounted speed={speed}>
        <div className={strip ? 'px-4 sm:px-6 pt-2 pb-4' : 'px-3 pb-3'}>{children}</div>
      </Fold>
    </section>
  );
}

/** Hover-reveal body (OSINTsaas `group-hover:grid-rows-[1fr]`), also opened
 *  by keyboard focus and pinned open by `pinned`. */
function HoverReveal({ group, pinned, children }) {
  const hoverCls = group === 'svc'
    ? 'group-hover/svc:grid-rows-[1fr] group-focus-within/svc:grid-rows-[1fr]'
    : 'group-hover/ent:grid-rows-[1fr] group-focus-within/ent:grid-rows-[1fr]';
  return (
    <div className={cx('grid transition-[grid-template-rows] duration-200', pinned ? 'grid-rows-[1fr]' : cx('grid-rows-[0fr]', hoverCls))}>
      <div className="overflow-hidden">{children}</div>
    </div>
  );
}

function LinkLine({ icon: Icon, label, children }) {
  return (
    <div className="flex flex-wrap items-center gap-1.5">
      <span className="inline-flex items-center gap-1 text-[10px] uppercase tracking-wide text-osint-muted"><Icon size={10} />{label}</span>
      {children}
    </div>
  );
}

/** A service name as a small chip, with its live status mark. */
function ServiceTag({ name, svc, rels }) {
  const { state, bind } = useLink({ kind: 'service', name });
  return (
    <span {...bind} className={cx('inline-flex items-center gap-1 rounded border border-osint-border bg-osint-panel px-1.5 py-0.5 font-mono text-[10px] text-osint-text transition-all', linkClass(state))}
      title={rels?.length ? rels.map((r) => REL_LABEL[r] || r).join(', ') : undefined}>
      {svc && <StatusMark status={svc.status} size={9} />}
      {name}
    </span>
  );
}

/** Small entity tag (icon + type + value) used inside service cards. */
function MiniEntity({ entity, discovered }) {
  const v = entityVisual(entity.type || 'keyword');
  const Icon = v.icon;
  const { state, bind } = useLink({ kind: 'entity', value: entity.value });
  return (
    <span {...bind} className={cx('inline-flex items-center gap-1 border px-1.5 py-0.5 text-[10px] max-w-[220px] transition-all', TAG_RADIUS, v.color, discovered && 'border-dashed', linkClass(state))}>
      <Icon size={10} className="flex-shrink-0" />
      <span className="font-mono uppercase opacity-70">{entity.type ? v.label : 'query'}</span>
      <span className="truncate">{entity.value}</span>
    </span>
  );
}

/* ============================== stats ================================ */

/** Stat pill tones (OSINTsaas SearchCard stats summary): Tailwind 100 / 700
 *  in light, 900/30 / 400 in dark. Empty, need-a-key and failed stay three
 *  different colours (rule 5: empty is not failed, gated is not failed). */
const STAT_TONE = {
  purple: 'bg-purple-900/30 text-purple-400 light:bg-purple-100 light:text-purple-700',
  accent: 'bg-search-accent/20 text-accent',
  green: 'bg-green-900/30 text-green-400 light:bg-green-100 light:text-green-700',
  blue: 'bg-blue-900/30 text-blue-400 light:bg-blue-100 light:text-blue-700',
  cyan: 'bg-neon-cyan/10 text-neon-cyan',
  neutral: 'bg-osint-panel text-osint-muted border border-osint-border',
  amber: 'bg-amber-900/30 text-amber-400 light:bg-amber-100 light:text-amber-700',
  red: 'bg-red-900/30 text-red-400 light:bg-red-100 light:text-red-700',
  gray: 'bg-gray-800/40 text-gray-400 light:bg-gray-100 light:text-gray-600',
};
function Stat({ tone, children }) {
  return <span className={cx('inline-flex items-center gap-1 rounded-full px-2 py-1 text-xs font-medium whitespace-nowrap', STAT_TONE[tone])}>{children}</span>;
}

/** An outcome pill shown as icon + count; pointing at it or focusing it
 *  eases it open (grid column 0fr -> 1fr) and fades its label in, and it
 *  closes again on leave. The label stays in the DOM (clipped), so the
 *  accessible name is always "N label"; reduced motion opens it at once. */
function CompactStat({ tone, icon: Icon, count, label }) {
  return (
    <span tabIndex={0} title={`${count} ${label}`}
      className={cx('group/stat inline-flex items-center rounded-full px-2 py-1 text-xs font-medium whitespace-nowrap outline-none focus-visible:ring-1 focus-visible:ring-accent', STAT_TONE[tone])}>
      <Icon size={12} className="flex-shrink-0" aria-hidden="true" />
      <span className="ml-1 tabular-nums">{count}</span>
      <span className="grid grid-cols-[0fr] group-hover/stat:grid-cols-[1fr] group-focus-visible/stat:grid-cols-[1fr] transition-[grid-template-columns] duration-300 ease-in-out motion-reduce:transition-none">
        <span className="overflow-hidden min-w-0">
          <span className="block pl-1 opacity-0 group-hover/stat:opacity-100 group-focus-visible/stat:opacity-100 transition-opacity duration-300 ease-in-out motion-reduce:transition-none">{` ${label}`}</span>
        </span>
      </span>
    </span>
  );
}

/** OSINTsaas "stats summary" pills, from the real counters. */
export function StatsPills({ snap }) {
  const ents = runEntities(snap).length;
  const st = snap?.stats || {};
  const c = statusCounts(snap?.services);
  const total = st.total_services ?? (snap?.services || []).length;
  const pills = [];
  if (ents) pills.push(<Stat key="e" tone="purple"><LuTag size={12} />{ents} entit{ents === 1 ? 'y' : 'ies'}</Stat>);
  if (total) pills.push(<Stat key="s" tone="accent"><LuArrowRight size={12} />{total} service{total === 1 ? '' : 's'} launched</Stat>);
  if (c.running) pills.push(<Stat key="r" tone="cyan"><ClaudeSpinner className="text-[12px] text-neon-cyan" />{c.running} running</Stat>);
  const withData = st.completed_services ?? c.completed;
  // The four outcomes collapse to icon + count and open on hover / focus.
  if (total) pills.push(<CompactStat key="c" tone="green" icon={LuCheck} count={withData} label="with data" />);
  const empty = st.empty_services ?? c.empty;
  if (empty) pills.push(<CompactStat key="m" tone="neutral" icon={LuCircleDashed} count={empty} label="empty" />);
  const gated = st.gated_services ?? c.gated;
  if (gated) pills.push(<CompactStat key="g" tone="amber" icon={LuKeyRound} count={gated} label="need a key" />);
  const failed = st.failed_services ?? c.failed;
  if (failed) pills.push(<CompactStat key="f" tone="red" icon={LuX} count={failed} label="failed" />);
  if (c.skipped) pills.push(<Stat key="k" tone="gray">{c.skipped} skipped</Stat>);
  const results = Number(snap?.total_results) || 0;
  if (results) pills.push(<Stat key="t" tone="blue"><LuChartNoAxesColumn size={12} />{results.toLocaleString()} result{results === 1 ? '' : 's'}</Stat>);
  if (!pills.length) return null;
  return <div className="flex flex-wrap gap-2">{pills}</div>;
}

/* ============================= entities ============================== */

function EntityRow({ entity, snap, onPivot }) {
  const navigate = useNavigate();
  const ctx = useLinkContext();
  const [pinned, setPinned] = useState(false);
  const svcByName = useMemo(() => new Map((snap?.services || []).map((s) => [serviceDisplayName(s.name), s])), [snap]);
  const links = servicesForEntity(ctx?.index, entity.value);
  const called = links.filter((l) => l.rels.includes('called'));
  const mentioned = links.filter((l) => l.rels.includes('mentioned') && !l.rels.includes('called'));
  const discoveredBy = SearchLinks.discoveredBy(entity, snap);
  const facts = entityFacts(snap, entity.value);
  const coords = canonical(entity.type) === 'coordinates' ? parseCoordinates(entity.value) : null;
  const isUrl = ['url', 'domain'].includes(canonical(entity.type));
  const anyLive = called.some((l) => serviceStatusView(svcByName.get(l.service)).live);
  const hasMore = Boolean(discoveredBy || called.length || mentioned.length || facts.length || coords || isUrl);

  // The row itself never highlights: only the entity pill (and the service
  // tags in its cross-links) take the hover ring, one layer per element.
  return (
    <div className="group/ent rounded-lg border border-osint-border bg-osint-panel">
      <div className="flex items-center gap-2 px-2 py-1.5 min-w-0">
        <EntityPill entity={entity} discovered={entity._disc} onPivot={onPivot} />
        {anyLive && <ClaudeSpinner className="text-[12px]" label="a service is running for this entity" />}
        <span className="ml-auto flex items-center gap-1 flex-shrink-0">
          {called.length > 0 && <span className="font-mono text-[10px] text-osint-muted tabular-nums" title="services called for this entity">{called.length} svc</span>}
          {hasMore && (
            <button type="button" onClick={() => setPinned((v) => !v)} aria-expanded={pinned} aria-label="Cross-links" className="p-0.5 text-osint-muted hover:text-osint-text">
              <LuChevronDown size={13} className={cx('transition-transform', pinned ? '' : '-rotate-90')} />
            </button>
          )}
        </span>
      </div>
      {hasMore && (
        <HoverReveal group="ent" pinned={pinned}>
          <div className="px-2 pb-2 pt-0.5 space-y-1.5 text-[11px]">
            {discoveredBy && (
              <LinkLine icon={LuSparkles} label="Discovered by"><ServiceTag name={serviceDisplayName(discoveredBy)} svc={svcByName.get(serviceDisplayName(discoveredBy))} /></LinkLine>
            )}
            {called.length > 0 && (
              <LinkLine icon={LuCog} label="Services called for">
                {called.map((l) => <ServiceTag key={l.service} name={l.service} svc={svcByName.get(l.service)} rels={l.rels} />)}
              </LinkLine>
            )}
            {mentioned.length > 0 && (
              <LinkLine icon={LuSearch} label="Encountered again by">
                {mentioned.map((l) => <ServiceTag key={l.service} name={l.service} svc={svcByName.get(l.service)} rels={l.rels} />)}
              </LinkLine>
            )}
            {facts.length > 0 && (
              <dl className="grid grid-cols-[auto,1fr] gap-x-2 gap-y-0.5 rounded bg-osint-bg/70 border border-osint-border/60 p-1.5 font-mono text-[10px]">
                {facts.map((f, i) => (
                  <React.Fragment key={i}>
                    <dt className="text-osint-muted whitespace-nowrap" title={`from ${f.service}`}>{f.key}</dt>
                    <dd className="text-osint-text break-all min-w-0">{f.value}</dd>
                  </React.Fragment>
                ))}
              </dl>
            )}
            <div className="flex flex-wrap gap-1.5">
              <button type="button" onClick={() => navigate(entityProfilePath(entity))} className="inline-flex items-center gap-1 rounded border border-osint-border px-1.5 py-0.5 text-[10px] text-osint-muted hover:text-accent"><LuUserRound size={10} /> Profile</button>
              {coords && (
                <a href={`https://www.openstreetmap.org/?mlat=${coords.lat}&mlon=${coords.lon}#map=14/${coords.lat}/${coords.lon}`} target="_blank" rel="noopener noreferrer" className="inline-flex items-center gap-1 rounded border border-osint-border px-1.5 py-0.5 text-[10px] text-osint-muted hover:text-accent"><LuExternalLink size={10} /> Open in OpenStreetMap</a>
              )}
              {isUrl && (
                <a href={/^https?:\/\//i.test(entity.value) ? entity.value : `https://${entity.value}`} target="_blank" rel="noopener noreferrer nofollow" className="inline-flex items-center gap-1 rounded border border-osint-border px-1.5 py-0.5 text-[10px] text-osint-muted hover:text-accent" title="Opens the target itself in a new tab — that is a direct visit, not a passive lookup"><LuExternalLink size={10} /> Open URL</a>
              )}
            </div>
          </div>
        </HoverReveal>
      )}
    </div>
  );
}

function canonical(t) { return String(t || '').toLowerCase().replace(/^coords$/, 'coordinates'); }

export function EntitiesPanel({ snap, onPivot, defaultOpen = true }) {
  const [open, setOpen] = useState(defaultOpen);
  const ents = runEntities(snap);
  if (!ents.length) return null;
  return (
    <Collapsible icon={LuTag} title="Entities" count={ents.length} open={open} onToggle={() => setOpen((v) => !v)}
      right={<span className="hidden sm:inline text-[10px] text-osint-muted">hover to see the services behind each</span>}>
      <ul className="grid grid-cols-1 md:grid-cols-2 gap-1.5 items-start">
        {/* Rows already there when the panel opens sit still; an entity the
          * server adds mid-run pops in (OSINTsaas EntityReviewPanel chip). */}
        <AnimatePresence initial={false}>
          {ents.map((e) => (
            <motion.li key={`${e.type}|${entityKey(e.value)}`} layout="position" {...chipPop}>
              <EntityRow entity={e} snap={snap} onPivot={onPivot} />
            </motion.li>
          ))}
        </AnimatePresence>
      </ul>
    </Collapsible>
  );
}

/* ============================= services ============================== */

/** A source's mark: the live-status glyph for the vocabulary's own keys
 *  (running = the spinner), a still hollow ring for an observation that is
 *  not an outcome ("answered", "returned", not reported). */
function SourceMark({ status }) {
  if (STATUS_VIEW[status]) return <StatusMark status={status} size={9} />;
  return (
    <span className="inline-flex w-[13px] justify-center" aria-hidden="true">
      <span className="w-1.5 h-1.5 rounded-full border border-osint-muted" />
    </span>
  );
}

/** One source row, live or final, in one shape: its icon (only when the
 *  server has one), its name, its mark, and what was measured. */
function SourceLine({ src, live = false }) {
  // Live rows carry `state` (progress.c sources_live); final rows carry the
  // attribution's `status` (ok | empty | error). No status from the server is
  // "status not reported", in a neutral colour: never green, which would
  // claim an answer nobody reported.
  const view = live ? liveSourceView(src) : { status: finalSourceStatus(src.status), label: src.status || 'status not reported' };
  const tone = view.status === 'completed' ? 'text-neon-green' : (view.status === 'failed' || view.status === 'gated') ? 'text-accent' : 'text-osint-text';
  const host = src.kind === 'source' ? src.host : src.name;
  // `records` is null when the server could only attribute by HTTP host;
  // printing 0 there would state a measurement nobody made.
  const measured = typeof src.records === 'number' ? `${src.records} rec`
    : typeof src.requests === 'number' && (src.requests > 0 || !live) ? `${src.requests} req`
      : live ? '' : 'rec n/a';
  return (
    <span data-testid="source-line" data-state={live ? src.state : src.status || ''}
      className={cx('inline-flex items-center gap-1 border border-osint-border bg-osint-bg/70 px-1.5 py-0.5 font-mono text-[10px]', TAG_RADIUS)}
      title={[src.detail, src.kind === 'source' && src.host ? `via ${src.host}` : null].filter(Boolean).join(' · ') || view.label}>
      <SourceMark status={view.status} />
      <HostIcon host={host} size={11} />
      <span className={tone}>{src.name}</span>
      <span className="text-osint-muted">
        {measured}{measured ? ' · ' : ''}{view.label}
      </span>
    </span>
  );
}

const SOURCES_SHOWN = 5;

/** Every source, folded past SOURCES_SHOWN behind a counted toggle; rows the
 *  engine could not keep are counted too (rule 2: never a silent slice). */
function SourcesList({ sources, live = false, untracked = 0, label = 'Sources' }) {
  const [all, setAll] = useState(false);
  const shown = all ? sources : sources.slice(0, SOURCES_SHOWN);
  const hidden = sources.length - SOURCES_SHOWN;
  return (
    <LinkLine icon={LuGlobe} label={`${label} (${sources.length + untracked})`}>
      {shown.map((s, i) => <SourceLine key={`${s.kind || ''}|${s.name}|${i}`} src={s} live={live} />)}
      {hidden > 0 && (
        <button type="button" onClick={(e) => { e.stopPropagation(); setAll((v) => !v); }} className="rounded border border-osint-border px-1.5 py-0.5 text-[10px] text-osint-muted hover:text-accent">
          {all ? 'show less' : `${hidden} more`}
        </button>
      )}
      {untracked > 0 && (
        <span className="text-[10px] text-osint-muted" title="the engine keeps at most this many rows per service; the rest are counted, not listed">
          +{untracked} more not listed by the engine
        </span>
      )}
    </LinkLine>
  );
}

/** Live counts by state for the card while running: "3 running · 5 waiting". */
function liveSummary(rows) {
  const c = {};
  for (const r of rows) c[r.state] = (c[r.state] || 0) + 1;
  return ['running', 'waiting'].filter((k) => c[k]).map((k) => `${c[k]} ${k}`).join(' · ');
}

function ServiceCard({ svc, snap, since = 0 }) {
  const ctx = useLinkContext();
  const name = serviceDisplayName(svc.name);
  const view = serviceStatusView(svc);
  const linked = entitiesForService(ctx?.index, name);
  const ents = runEntities(snap);
  const byKey = new Map(ents.map((e) => [entityKey(e.value), e]));
  const calledFor = linked.filter((l) => l.rels.includes('called')).map((l) => byKey.get(l.key) || { type: null, value: l.key });
  const found = SearchLinks.entitiesDiscoveredBy(name, snap);
  const finalSources = SearchLinks.sourcesOf(name, snap);
  // What the service is asking right now (progress.c sources_live). Shown
  // open while it runs; once it has settled the final attribution takes the
  // hover reveal as before, and the live rows stand in only when the run has
  // no final attribution for it.
  const liveRows = Array.isArray(svc.sources_live) ? svc.sources_live : [];
  const untracked = Number(svc.sources_live_untracked) || 0;
  const showLive = view.live && (liveRows.length > 0 || untracked > 0);
  const useLiveAfter = !view.live && finalSources.length === 0 && liveRows.length > 0;
  const sources = useLiveAfter ? liveRows : finalSources;
  const hasCall = SearchLinks.callsOf(name, snap).length > 0;
  const hasReveal = calledFor.length > 0 || found.length > 0 || (sources.length > 0 && !showLive);
  // The card is a container: hovering it opens its cross-links but never
  // highlights it, so an entity tag inside lit on hover is the only ring.
  return (
    <div
      role={hasCall ? 'button' : undefined}
      tabIndex={0}
      onClick={hasCall ? () => ctx?.revealResult(name) : undefined}
      onKeyDown={hasCall ? (e) => { if (e.key === 'Enter') ctx?.revealResult(name); } : undefined}
      title={hasCall ? 'Show this service’s raw result' : undefined}
      className={cx('group/svc border bg-osint-panel', TAG_RADIUS, 'outline-none focus-visible:ring-1 focus-visible:ring-accent/60',
        view.live ? 'border-neon-cyan/40' : 'border-osint-border',
        hasCall && 'cursor-pointer')}
    >
      <div className="flex items-center gap-2 px-2 py-1.5 min-w-0">
        {/* One running clue: the leading spinner. The trailing status pill
            only appears once the service is no longer running. */}
        {view.live && <ClaudeSpinner className="text-[13px] flex-shrink-0" label="running" />}
        <span className="text-xs font-mono text-osint-text truncate">{name}</span>
        {svc.is_followup && <Pill tone="purple">follow-up</Pill>}
        <span className="ml-auto flex items-center gap-1.5 flex-shrink-0">
          {view.note && <span className={cx('text-[10px] font-mono truncate max-w-[140px]', view.live ? 'text-neon-cyan/80' : 'text-osint-muted')}>{view.note}</span>}
          <TimingNote svc={svc} since={since} className={cx('max-w-[200px]', view.live ? 'text-neon-cyan/80' : 'text-osint-muted')} />
          {!view.live && <LiveStatusBadge status={svc.status} title={view.note || undefined} />}
        </span>
      </div>
      {showLive && (
        <div className="px-2 pb-2 pt-0.5" data-testid="live-sources">
          <SourcesList sources={liveRows} live untracked={untracked}
            label={liveSummary(liveRows) ? `Sources, ${liveSummary(liveRows)}` : 'Sources'} />
        </div>
      )}
      {hasReveal && (
        <HoverReveal group="svc">
          <div className="px-2 pb-2 pt-0.5 space-y-1.5">
            {calledFor.length > 0 && (
              <LinkLine icon={LuCog} label="Called for">{calledFor.map((e) => <MiniEntity key={e.value} entity={e} discovered={e._disc} />)}</LinkLine>
            )}
            {found.length > 0 && (
              <LinkLine icon={LuSparkles} label={found.length === 1 ? 'Entity discovered' : 'Entities discovered'}>{found.map((e) => <MiniEntity key={`${e.type}|${e.value}`} entity={e} discovered />)}</LinkLine>
            )}
            {sources.length > 0 && !showLive && <SourcesList sources={sources} live={useLiveAfter} untracked={useLiveAfter ? untracked : 0} />}
          </div>
        </HoverReveal>
      )}
    </div>
  );
}

export function ServicesPanel({ snap, defaultOpen = true }) {
  const [open, setOpen] = useState(defaultOpen);
  const since = useSinceSnapshot(snap);
  const svcs = snap?.services || [];
  if (!svcs.length) return null;
  const c = statusCounts(svcs);
  const live = c.running > 0;
  return (
    <Collapsible icon={LuWrench} title="Services" count={svcs.length} open={open} onToggle={() => setOpen((v) => !v)}
      right={(
        <span className="flex items-center gap-1.5 font-mono text-[10px] text-osint-muted">
          {live && <><ClaudeSpinner className="text-[11px]" />{c.running} running ·</>}
          {['completed', 'empty', 'gated', 'failed', 'skipped', 'pending'].filter((k) => c[k]).map((k) => (
            <span key={k} className="inline-flex items-center gap-0.5"><StatusMark status={k} size={9} />{c[k]}</span>
          ))}
        </span>
      )}>
      <div className="grid grid-cols-1 md:grid-cols-2 gap-1.5 items-start">
        <AnimatePresence initial={false}>
          {svcs.map((s) => (
            <motion.div key={s.name + (s.entities || '')} layout="position" {...chipPop}>
              <ServiceCard svc={s} snap={snap} since={since} />
            </motion.div>
          ))}
        </AnimatePresence>
      </div>
    </Collapsible>
  );
}

/** Compact live strip for the folded card: every service with its own mark. */
export function ServiceStrip({ snap }) {
  const since = useSinceSnapshot(snap);
  const svcs = snap?.services || [];
  if (!svcs.length) return null;
  return (
    <div className="space-y-1">
      <div className="search-serif text-sm font-medium text-osint-text">Services <span className="font-sans text-xs text-osint-muted">({svcs.length})</span></div>
      <div className="flex flex-wrap gap-1.5">
        <AnimatePresence initial={false}>
          {svcs.map((s) => (
            <motion.span key={s.name + (s.entities || '')} className="inline-flex" layout="position" {...chipPop}>
              <StripItem svc={s} since={since} />
            </motion.span>
          ))}
        </AnimatePresence>
      </div>
    </div>
  );
}

function StripItem({ svc, since = 0 }) {
  const name = serviceDisplayName(svc.name);
  const view = serviceStatusView(svc);
  const { state, bind } = useLink({ kind: 'service', name });
  return (
    <span {...bind} tabIndex={0} title={view.note || view.label}
      className={cx('inline-flex items-center gap-1 rounded-full border px-2 py-0.5 font-mono text-[11px] transition-all outline-none',
        view.live ? 'border-neon-cyan/40 text-osint-text' : 'border-osint-border text-osint-muted', linkClass(state))}>
      <StatusMark status={svc.status} size={10} />
      <span className="text-osint-text">{name}</span>
      {/* `entities` is which entity this service was dispatched ON — the
          other half of the attribution. */}
      {svc.entities && <span className="opacity-60 truncate max-w-[140px]">({svc.entities})</span>}
      <span className="opacity-60">· {view.label}</span>
      {svc.results_count > 0 && <span className="opacity-60">· {svc.results_count}</span>}
      <TimingNote svc={svc} since={since} className="opacity-60 max-w-[220px]" />
    </span>
  );
}

/* ============================== results ============================== */

const CALL_TONE = { completed: 'success', empty: 'neutral', gated: 'warning', failed: 'danger' };

function ResultBlock({ call, snap, anchorId, flash }) {
  const name = serviceDisplayName(call.name);
  const st = callStatus(call);
  const payload = formatPayload(call.data);
  const highlights = useMemo(() => runEntities(snap).map((e) => { const v = entityVisual(e.type); return { value: String(e.value), className: v.color, title: `${v.label}: ${e.value}` }; }), [snap]);
  const ev = call.entity ? { value: call.entity } : null;
  const meta = (
    <>
      <Pill tone={CALL_TONE[st] || 'neutral'}><StatusMark status={st} size={9} />{st === 'completed' ? 'ok' : (STATUS_VIEW[st]?.label || st)}</Pill>
      {/* The server's own figure, labelled as such (0 included); the
        * current server no longer sends one. Not a measurement this page made. */}
      {typeof call.confidence === 'number' && Number.isFinite(call.confidence) && (
        <Pill tone="neutral" title="Confidence as reported by the server for this call">server confidence {Math.round(call.confidence)}</Pill>
      )}
    </>
  );
  return (
    <div id={anchorId} className={cx('scroll-mt-4 rounded-lg bg-search-block p-3 transition-all', flash && 'ring-2 ring-search-accent ring-offset-2 ring-offset-osint-bg')}>
      {/* OSINTsaas result block: the name, then where it puts its confidence
        * pill this page puts the OUTCOME and the provenance (rule 1: there is
        * no confidence pill and `success` is never read). */}
      <div className="mb-1 flex flex-wrap items-center gap-x-2 gap-y-0.5 text-[11px] font-mono">
        <span className="font-sans text-sm font-medium text-osint-text">{name}</span>
        {ev && <span className="text-osint-muted">→ {call.entity}</span>}
        {call.resolved_from && <span className="text-accent" title={call.resolver ? `matched by ${call.resolver}` : undefined}>asked as {call.resolved_from}</span>}
        <span className="text-osint-muted">·</span><OutcomeText result={call} />
        {typeof call.record_count === 'number' && (
          <span className="text-osint-muted">· {call.record_count.toLocaleString()} record{call.record_count === 1 ? '' : 's'} stored</span>
        )}
      </div>
      <ProvenanceLine provenance={call.provenance} className="mb-2" />
      {/* Which upstream providers this call actually hit, and how many
          records each returned (results.services[i].sources). */}
      {Array.isArray(call.sources) && call.sources.length > 0 && (
        <div className="mb-1 flex flex-wrap gap-1">{call.sources.map((s, i) => <SourceLine key={`${s.name}-${i}`} src={s} />)}</div>
      )}
      {payload ? (
        <CodeBlock code={payload.text} language={payload.language} title={`${slug(name)}${call.entity ? ` · ${call.entity}` : ''}.${payload.language === 'json' ? 'json' : 'txt'}`} meta={meta} highlights={highlights} tone="ember" />
      ) : (
        <div className="rounded-md border border-dashed border-osint-border px-2 py-1.5 text-[11px] text-osint-muted">
          No payload was returned for this call{st === 'gated' ? ' — the service needs an API key and made no request' : st === 'empty' ? ' — the service answered with nothing' : ''}.
        </div>
      )}
    </div>
  );
}

export function ResultsPanel({ snap, requestId, defaultOpen = false, variant = 'panel' }) {
  const calls = useMemo(() => snap?.results?.services || [], [snap]);
  const ctx = useLinkContext();
  const [open, setOpen] = useState(defaultOpen);
  const [flash, setFlash] = useState(null);
  const base = `result-${slug(requestId || snap?.request_id || 'run')}`;
  const firstIdx = useMemo(() => {
    const m = new Map();
    calls.forEach((c, i) => { const n = serviceDisplayName(c.name); if (!m.has(n)) m.set(n, i); });
    return m;
  }, [calls]);
  // A service card asked to show its result: open the panel and mark the
  // block (adjusted while rendering, not in an effect)…
  const [seenReveal, setSeenReveal] = useState(null);
  const reveal = ctx?.reveal;
  if (reveal && reveal !== seenReveal) {
    setSeenReveal(reveal);
    const i = firstIdx.get(reveal.name);
    if (i !== undefined) { setOpen(true); setFlash(i); }
  }
  // …then scroll to it once the panel has unfolded, and let the ring fade.
  useEffect(() => {
    if (flash === null) return undefined;
    const t1 = setTimeout(() => document.getElementById(`${base}-${flash}`)?.scrollIntoView?.({ behavior: 'smooth', block: 'center' }), 320);
    const t2 = setTimeout(() => setFlash(null), 2000);
    return () => { clearTimeout(t1); clearTimeout(t2); };
  }, [flash, base]);
  if (!calls.length) return null;
  const withPayload = calls.filter((c) => formatPayload(c.data)).length;
  return (
    <Collapsible icon={LuChartNoAxesColumn} title="Raw results" count={calls.length} open={open} onToggle={() => setOpen((v) => !v)}
      variant={variant} speed="section"
      right={<span className="text-xs text-osint-muted">{withPayload} with a payload</span>}>
      <div className="space-y-3 max-h-[36rem] overflow-y-auto pr-1">
        {calls.map((c, i) => <ResultBlock key={`${c.name}|${c.entity}|${i}`} call={c} snap={snap} anchorId={`${base}-${i}`} flash={flash === i} />)}
      </div>
    </Collapsible>
  );
}

/* ============================ synthesis ============================== */

/** Loading state while the run is aggregating and no synthesis exists yet
 *  (OSINTsaas summary band: three skeleton bars, then the loader line). */
export function SynthesisSkeleton() {
  return (
    <div className="rounded-lg p-4 space-y-3" style={{ background: 'var(--search-summary)' }} aria-busy="true">
      {/* Shape only: no text is shown until the server sends the synthesis. */}
      <div className="space-y-2 animate-pulse" aria-hidden="true">
        {['w-full', 'w-5/6', 'w-2/3'].map((w, i) => (
          <motion.div key={w} className={cx('h-3 rounded', w)} style={{ background: 'var(--search-skeleton)' }} {...skeletonBar(i)} />
        ))}
      </div>
      <div className="flex items-center justify-center gap-3">
        <RunLoader className="text-2xl !text-search-load-2" label="writing the synthesis" />
        <span className="text-center">
          <span className="block text-sm font-medium text-search-load">Writing the synthesis</span>
          <span className="block text-xs text-search-load-2">from what the services returned…</span>
        </span>
        <LuBot size={24} className="text-search-load-2" aria-hidden="true" />
      </div>
    </div>
  );
}
