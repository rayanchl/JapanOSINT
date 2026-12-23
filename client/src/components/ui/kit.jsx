import React, { useEffect, useMemo, useRef, useState } from 'react';
import { createPortal } from 'react-dom';
import { Link } from 'react-router';
import { LuArrowDown, LuArrowLeft, LuArrowUp, LuChevronsUpDown, LuRefreshCw, LuSearch, LuX } from 'react-icons/lu';
import { errorMessage } from '../../api/client.js';

/* ------------------------------------------------------------------------
 * Shared UI kit — the web counterpart of the iOS design tokens
 * (`Theme.swift`): one card radius, one section-label style, one pill, one
 * honest error notice. Pages compose these instead of re-inventing them.
 * ---------------------------------------------------------------------- */

export function cx(...parts) { return parts.filter(Boolean).join(' '); }

/* ---- Page system --------------------------------------------------------
 * Every routed page has the same skeleton, in the same place:
 *
 *   ← Back link                                   (optional)
 *   Title  [badge]                       [actions]
 *   Subtitle — same colour as the title, one size down
 *   meta line (muted, mono)                       (optional)
 *   [tabs]                                        (optional; hub segments land here too)
 *   ── body: toolbar → content → footer
 *
 * One measure (`max-w-page`) and one padding for every page, so switching
 * pages never moves the title. Tool pages that own their own scrolling
 * (camera stream, follow log, table browser) pass `fill`: same header, body
 * stretched to the remaining height instead of scrolling with the page.
 * ---------------------------------------------------------------------- */

/** Hub segments (Cases · Saved · Searches, Inbox · Rules · Timeline) are
 *  provided by SegmentHub and drawn by the page header, in the tabs slot. */
export const SegmentContext = React.createContext(null);

/** Back link above a page title (`to` for a route, or `onClick`). */
export function BackLink({ to, onClick, children = 'Back', className }) {
  const cls = cx('inline-flex items-center gap-1 text-xs text-osint-muted hover:text-accent transition-colors', className);
  const body = <><LuArrowLeft size={13} aria-hidden="true" />{children}</>;
  if (to) return <Link to={to} className={cls}>{body}</Link>;
  return <button type="button" onClick={onClick} className={cls}>{body}</button>;
}

export function PageHeader({ title, subtitle, badge, actions, back, meta, tabs, className }) {
  const hub = React.useContext(SegmentContext);
  const claim = hub?.claim;
  React.useLayoutEffect(() => (claim ? claim() : undefined), [claim]);
  const hubTabs = hub && (
    <Tabs label={hub.label} value={hub.value} onChange={hub.onChange} options={hub.options} />
  );
  const backEl = back == null ? null
    : React.isValidElement(back) ? back
      : <BackLink to={back.to} onClick={back.onClick}>{back.label || 'Back'}</BackLink>;
  if (!title && !actions && !backEl && !badge && !tabs && !hubTabs) return null;
  return (
    <header className={cx('space-y-3', className)}>
      {backEl && <div>{backEl}</div>}
      <div className="flex items-start justify-between gap-x-4 gap-y-2 flex-wrap">
        <div className="min-w-0 flex-1">
          <div className="flex items-center gap-2 min-w-0 flex-wrap">
            {badge}
            {title && <h1 className="font-mono text-page-title text-osint-text break-words min-w-0">{title}</h1>}
          </div>
          {/* Title and subtitle share one colour (owner's call, 2026-12-09):
            * the subtitle is the page's own sentence, not secondary chrome. */}
          {subtitle && <div className="text-[13px] leading-5 text-osint-text mt-1 max-w-3xl">{subtitle}</div>}
          {meta && <div className="text-caption font-mono text-osint-muted mt-1">{meta}</div>}
        </div>
        {actions && <div className="flex items-center gap-2 flex-wrap flex-shrink-0">{actions}</div>}
      </div>
      {(hubTabs || tabs) && (
        <div className="flex items-center gap-2 flex-wrap">
          {hubTabs}
          {tabs}
        </div>
      )}
    </header>
  );
}

/** Page scaffold. `wide` is accepted for older call sites; every page now
 *  shares one measure.
 *
 *   backdrop  a full-bleed layer painted behind the body (the Search aura). It
 *             is a direct child of the scroll container, OUTSIDE the spaced
 *             body: inside it, `space-y-4` gave it a 16 px top margin and a
 *             grey strip showed above the fade.
 *   skin      sets `data-skin` on the scroll container (index.css scopes).
 *   centered  centres the body column (`mx-auto`). */
export function Page({ title, subtitle, actions, children, wide, fill = false, back, badge, meta, tabs, className, bodyClassName, backdrop, skin, centered = false }) {
  const hub = React.useContext(SegmentContext);
  const header = <PageHeader title={title} subtitle={subtitle} actions={actions} back={back} badge={badge} meta={meta} tabs={tabs} />;
  if (fill) {
    const hasHeader = Boolean(title || actions || back || tabs || badge || hub);
    return (
      <div className={cx('h-full flex flex-col overflow-hidden', className)}>
        {hasHeader && <div className="flex-shrink-0 px-4 md:px-6 pt-4 md:pt-6 pb-3 border-b border-osint-border">{header}</div>}
        <div className={cx('flex-1 min-h-0', bodyClassName)}>{children}</div>
      </div>
    );
  }
  return (
    <div data-skin={skin} data-testid={backdrop ? 'page-scroll' : undefined} className={cx('h-full overflow-auto', backdrop && 'relative isolate', className)}>
      {backdrop && (
        <div aria-hidden="true" data-testid="page-backdrop" className="pointer-events-none absolute inset-x-0 top-0 h-full -z-10">
          {backdrop}
        </div>
      )}
      <div className={cx('max-w-page p-4 md:p-6 space-y-4', centered && 'mx-auto', bodyClassName)}>
        {header}
        {children}
      </div>
    </div>
  );
}

/** A row of controls above content: search, filters, then actions on the
 *  right. Every child is `h-control` tall, so the row lines up. */
export function Toolbar({ children, right, className }) {
  return (
    <div className={cx('flex items-center gap-2 flex-wrap', className)}>
      {children}
      {right && <div className="ml-auto flex items-center gap-2 flex-wrap">{right}</div>}
    </div>
  );
}

/** Text input with a leading search glyph. */
export function SearchInput({ className, inputClassName, ...rest }) {
  return (
    <div className={cx('relative flex-1 min-w-[12rem]', className)}>
      <LuSearch size={14} aria-hidden="true" className="absolute left-2.5 top-1/2 -translate-y-1/2 text-osint-muted pointer-events-none" />
      <Input type="search" className={cx('pl-8', inputClassName)} {...rest} />
    </div>
  );
}

/** One metric. A value that is not a number (not measured, unknown) is set
 *  small instead of filling the tile in display type. */
export function StatTile({ label, value, hint, tone, className, onClick }) {
  const numeric = typeof value === 'number' || (typeof value === 'string' && /^[\d.,\s%+−-]+[a-z%]{0,3}$/i.test(value.trim()));
  const toneCls = tone === 'success' ? 'text-neon-green' : tone === 'danger' ? 'text-neon-red'
    : tone === 'warning' || tone === 'accent' ? 'text-accent' : tone === 'cyan' ? 'text-neon-cyan' : 'text-osint-text';
  const Tag = onClick ? 'button' : 'div';
  return (
    <Tag type={onClick ? 'button' : undefined} onClick={onClick}
      className={cx('rounded-card border border-osint-border bg-osint-surface px-3 py-2.5 text-left min-w-0',
        onClick && 'hover:border-accent/50 transition-colors', className)}>
      <div className="text-caption text-osint-muted truncate">{label}</div>
      <div className={cx('font-mono mt-0.5 truncate', numeric ? 'text-xl font-semibold tabular-nums' : 'text-sm', value == null ? 'text-osint-muted' : toneCls)}>
        {value == null ? '—' : value}
      </div>
      {hint && <div className="text-caption text-osint-muted mt-0.5 truncate">{hint}</div>}
    </Tag>
  );
}

/** Uppercase tracked section label (`sectionLabel` on iOS). */
export function SectionLabel({ children, right, className }) {
  return (
    <div className={cx('flex items-center justify-between gap-2', className)}>
      <div className="font-mono text-[10px] font-semibold uppercase tracking-[0.12em] text-osint-muted">{children}</div>
      {right}
    </div>
  );
}

export function Card({ children, className, padded = true, onClick, as: Tag = 'div', ...rest }) {
  return (
    <Tag
      onClick={onClick}
      className={cx(
        'rounded-card border border-osint-border bg-osint-surface jo-card',
        padded && 'p-3 md:p-4',
        onClick && 'cursor-pointer hover:border-accent/50 transition-colors text-left w-full',
        className,
      )}
      {...rest}
    >
      {children}
    </Tag>
  );
}

/** Section = label + card, the inset-grouped-list idiom from iOS. */
export function Section({ label, right, children, className, padded = true }) {
  return (
    <section className={cx('space-y-1.5', className)}>
      {label && <SectionLabel right={right}>{label}</SectionLabel>}
      <Card padded={padded}>{children}</Card>
    </section>
  );
}

/** A labelled row inside a Section (`LabeledContent`). */
export function Row({ label, children, hint, className, onClick }) {
  const Tag = onClick ? 'button' : 'div';
  return (
    <Tag
      type={onClick ? 'button' : undefined}
      onClick={onClick}
      className={cx(
        'flex items-center justify-between gap-3 py-2 first:pt-0 last:pb-0 border-b border-osint-border last:border-0 w-full text-left',
        onClick && 'hover:text-accent',
        className,
      )}
    >
      <div className="min-w-0">
        <div className="text-sm text-osint-text">{label}</div>
        {hint && <div className="text-[11px] text-osint-muted">{hint}</div>}
      </div>
      <div className="text-sm text-osint-muted font-mono text-right flex-shrink-0 flex items-center gap-2">{children}</div>
    </Tag>
  );
}

const TONES = {
  neutral: 'border-osint-border text-osint-muted bg-osint-panel',
  accent: 'border-accent/40 text-accent bg-accent/10',
  cyan: 'border-neon-cyan/40 text-neon-cyan bg-neon-cyan/10',
  success: 'border-neon-green/40 text-neon-green bg-neon-green/10',
  warning: 'border-accent/40 text-accent bg-accent/10',
  danger: 'border-neon-red/40 text-neon-red bg-neon-red/10',
  purple: 'border-neon-purple/40 text-neon-purple bg-neon-purple/10',
  // Source / run health — the same five states as the map dots and iOS.
  online: 'border-status-online/40 text-status-online bg-status-online/10',
  degraded: 'border-status-degraded/40 text-status-degraded bg-status-degraded/10',
  offline: 'border-status-offline/40 text-status-offline bg-status-offline/10',
  pending: 'border-osint-border text-osint-muted bg-osint-panel',
  gated: 'border-osint-border text-osint-muted bg-transparent border-dashed',
};

/** Tone for a health/status word, shared by StatusBadge and pages. */
export function statusTone(status) {
  const k = String(status || '').toLowerCase();
  if (k === 'online' || k === 'ok' || k === 'healthy' || k === 'success' || k === 'done') return 'online';
  if (k === 'degraded' || k === 'warn' || k === 'warning' || k === 'stale' || k === 'partial') return 'degraded';
  if (k === 'offline' || k === 'error' || k === 'failed' || k === 'down') return 'offline';
  if (k === 'gated' || k === 'needs_key' || k === 'needs key') return 'gated';
  return 'pending';
}

/** Coloured health dot (the map / sidebar / iOS status dot). */
export function StatusDot({ status, className, title }) {
  return <span title={title} aria-hidden={title ? undefined : 'true'} className={cx('status-dot flex-shrink-0', `status-${statusTone(status)}`, className)} />;
}

export function Pill({ tone = 'neutral', children, className, title, mono = true }) {
  return (
    <span
      title={title}
      className={cx('inline-flex items-center gap-1 px-1.5 py-0.5 rounded-full border text-caption whitespace-nowrap',
        mono && 'font-mono', TONES[tone] || TONES.neutral, className)}
    >
      {children}
    </span>
  );
}

const BTN = {
  primary: 'bg-accent/15 text-accent border-accent/40 hover:bg-accent/25',
  secondary: 'bg-transparent text-osint-text border-osint-border hover:border-accent/40 hover:text-accent',
  ghost: 'bg-transparent text-osint-muted border-transparent hover:text-osint-text hover:bg-osint-panel',
  danger: 'bg-neon-red/10 text-neon-red border-neon-red/40 hover:bg-neon-red/20',
  cyan: 'bg-neon-cyan/10 text-neon-cyan border-neon-cyan/40 hover:bg-neon-cyan/20',
};

/**
 * Control heights, one system for the whole site (tokens in index.css,
 * exposed as h-control-sm / h-control / h-control-lg). `md` is the toolbar
 * height shared by Input, Select, Segmented and Button; `lg` is a page's
 * single primary row (the Search query: field, Investigate and Save alert
 * are all `lg`, so they are exactly the same height). `icon` makes a square
 * button (pass an aria-label).
 */
export const CONTROL_HEIGHT = { sm: 'h-control-sm', md: 'h-control', lg: 'h-control-lg' };
/* Type size per control height. The dense size (`sm`, 26px) is for panel
 * toolbars, table rows and chips; its text stays at 12px, so a dense control
 * is smaller than a toolbar one but never drops below what reads easily (the
 * Follow, Database and Camera panels had 9–10px buttons before 2026-12-11). */
export const CONTROL_TEXT = { sm: 'text-xs', md: 'text-xs', lg: 'text-sm' };
const BTN_SIZE = {
  sm: 'h-control-sm px-2 text-xs',
  md: 'h-control px-3 text-xs',
  lg: 'h-control-lg px-4 text-sm',
};
const BTN_ICON = { sm: 'h-control-sm w-control-sm', md: 'h-control w-control', lg: 'h-control-lg w-control-lg' };

export function Button({ variant = 'secondary', size = 'md', icon = false, busy = false, disabled, className, children, type = 'button', ...rest }) {
  const sz = icon ? cx(BTN_ICON[size] || BTN_ICON.md, 'p-0') : (BTN_SIZE[size] || BTN_SIZE.md);
  return (
    <button
      type={type}
      disabled={disabled || busy}
      className={cx('inline-flex items-center justify-center gap-1.5 rounded-control border font-medium whitespace-nowrap transition-colors disabled:opacity-40 disabled:cursor-not-allowed flex-shrink-0',
        sz, BTN[variant] || BTN.secondary, className)}
      {...rest}
    >
      {busy && <Spinner size={12} />}
      {children}
    </button>
  );
}

/** The one reload control: a square icon button with an accessible name.
 *  Page headers use the default size; section headers pass size="sm". */
export function RefreshButton({ onClick, busy = false, label = 'Reload', size = 'md', className }) {
  return (
    <Button icon size={size} variant={size === 'sm' ? 'ghost' : 'secondary'} onClick={onClick} disabled={busy} title={label} aria-label={label} className={className}>
      <LuRefreshCw size={size === 'sm' ? 12 : 14} aria-hidden="true" className={busy ? 'animate-spin' : undefined} />
    </Button>
  );
}

/** A navigation that looks like a Button (same height, same variants), so
 *  a header's actions row is one family of controls. `href` opens an
 *  external page in a new tab (no referrer); `to` is an in-app route. */
export function LinkButton({ to, href, variant = 'secondary', size = 'md', className, children, ...rest }) {
  const cls = cx('inline-flex items-center justify-center gap-1.5 rounded-control border font-medium whitespace-nowrap transition-colors flex-shrink-0',
    BTN_SIZE[size] || BTN_SIZE.md, BTN[variant] || BTN.secondary, className);
  if (href) return <a href={href} target="_blank" rel="noreferrer" className={cls} {...rest}>{children}</a>;
  return <Link to={to} className={cls} {...rest}>{children}</Link>;
}

/** Content that opens and closes by growing its own height, so the card around
 *  it resizes with a transition instead of jumping. `open` toggles it; the
 *  children stay mounted while it closes, so the close is smooth too.
 *  Timings and the reduced-motion rule live in styles/index.css (.jo-collapse). */
export function Collapse({ open, children, className }) {
  return (
    <div className={cx('jo-collapse', className)} data-open={open ? 'true' : 'false'} aria-hidden={open ? undefined : true}>
      <div className="jo-collapse-inner">{children}</div>
    </div>
  );
}

export function Spinner({ size = 16, className }) {
  return (
    <span
      className={cx('inline-block rounded-full border-2 border-osint-border border-t-accent animate-spin', className)}
      style={{ width: size, height: size }}
      aria-label="loading"
    />
  );
}

/** `size="lg"` pins the field to CONTROL_HEIGHT.lg, the same as Button lg;
 *  `size="sm"` is the dense panel size (same height as Button sm). */
export function Input({ className, mono, size, ...rest }) {
  return (
    <input
      className={cx('w-full rounded-control bg-osint-bg border border-osint-border text-osint-text placeholder:text-osint-muted/70 focus:border-accent/60 outline-none',
        size === 'sm' ? 'px-2 text-xs' : 'px-3 text-sm',
        CONTROL_HEIGHT[size] || CONTROL_HEIGHT.md, mono && 'font-mono', className)}
      {...rest}
    />
  );
}

export function TextArea({ className, mono, ...rest }) {
  return (
    <textarea
      className={cx('w-full px-3 py-2 rounded-control bg-osint-bg border border-osint-border text-sm text-osint-text placeholder:text-osint-muted/70 focus:border-accent/60 outline-none min-h-[80px]',
        mono && 'font-mono', className)}
      {...rest}
    />
  );
}

export function Select({ className, children, size, ...rest }) {
  return (
    <select
      className={cx('pl-2 pr-7 rounded-control bg-osint-bg border border-osint-border text-xs text-osint-text focus:border-accent/60 outline-none',
        CONTROL_HEIGHT[size] || CONTROL_HEIGHT.md, className)}
      {...rest}
    >
      {children}
    </select>
  );
}

export function Field({ label, hint, children, className }) {
  return (
    <label className={cx('block space-y-1', className)}>
      {label && <div className="text-[11px] font-medium text-osint-muted">{label}</div>}
      {children}
      {hint && <div className="text-[11px] text-osint-muted/80">{hint}</div>}
    </label>
  );
}

/** Switch. Inline by default (label right next to the switch, so it sits in
 *  a toolbar); `block` spreads label and switch across a settings row. */
export function Toggle({ on, onChange, label, disabled, block = false, className }) {
  return (
    <button
      type="button"
      role="switch"
      aria-checked={on}
      disabled={disabled}
      onClick={() => onChange?.(!on)}
      className={cx('flex items-center gap-2 disabled:opacity-40 flex-shrink-0',
        block ? 'w-full justify-between' : 'inline-flex h-control', className)}
    >
      {label && <span className={cx('text-osint-text whitespace-nowrap', block ? 'text-sm' : 'text-xs')}>{label}</span>}
      <span className={cx('toggle-switch flex-shrink-0', on && 'on')} />
    </button>
  );
}

/** Segmented control (`FilterControl` on iOS). options: [{value,label,count?}]
 *  `md` (default) matches the toolbar control height; `sm` for dense rows. */
export function Segmented({ value, onChange, options, className, size = 'md', role, label }) {
  const itemRole = role === 'tablist' ? 'tab' : undefined;
  return (
    <div role={role || 'group'} aria-label={label}
      className={cx('inline-flex items-stretch rounded-control border border-osint-border bg-osint-bg p-0.5 gap-0.5 max-w-full overflow-x-auto flex-shrink-0',
        size === 'sm' ? 'h-control-sm' : 'h-control', className)}>
      {options.map((o) => {
        const selected = value === o.value;
        return (
          <button
            key={String(o.value)}
            type="button"
            role={itemRole}
            aria-selected={itemRole === 'tab' ? selected : undefined}
            aria-pressed={itemRole ? undefined : selected}
            onClick={() => onChange(o.value)}
            className={cx('inline-flex items-center rounded px-2.5 font-medium transition-colors whitespace-nowrap',
              CONTROL_TEXT[size] || CONTROL_TEXT.md,
              selected ? 'bg-accent/15 text-accent' : 'text-osint-muted hover:text-osint-text')}
          >
            {o.label}
            {o.count != null && <span className="ml-1 font-mono opacity-70">{o.count}</span>}
          </button>
        );
      })}
    </div>
  );
}

/** Page-level tabs: a Segmented with tab semantics. Used by the page header
 *  for hub segments and for a page's own panes. */
export function Tabs(props) {
  return <Segmented {...props} role="tablist" />;
}

/**
 * A failed request, rendered as such. Never render an empty state on an
 * error — that is a claim about the data made out of a 500.
 */
export function ErrorNotice({ error, title = 'Request failed', onRetry, className, children }) {
  if (!error && !children) return null;
  return (
    <div className={cx('rounded-card border border-neon-red/40 bg-neon-red/10 px-3 py-2 text-xs text-neon-red', className)} role="alert">
      <div className="flex items-start justify-between gap-2">
        <div className="min-w-0">
          <span className="font-semibold">{title}</span>
          {error && <span className="font-mono"> — {errorMessage(error)}</span>}
          {children && <div className="mt-1 text-neon-red/80">{children}</div>}
          <div className="mt-0.5 text-neon-red/70">This is not a statement that nothing exists.</div>
        </div>
        {onRetry && <Button size="sm" variant="danger" onClick={onRetry}>Retry</Button>}
      </div>
    </div>
  );
}

/** Alias: the page system calls it ErrorState next to Empty/LoadingState. */
export const ErrorState = (props) => <ErrorNotice {...props} />;

/** Nothing to show (a measured empty result, never a failed request). */
export function EmptyState({ icon, title, children, action, className }) {
  return (
    <div className={cx('text-center py-10 px-4', className)}>
      {icon && <div className="flex justify-center mb-2 text-osint-muted text-2xl" aria-hidden="true">{icon}</div>}
      <div className="text-sm text-osint-text font-medium">{title}</div>
      {children && <div className="text-xs text-osint-muted mt-1 max-w-md mx-auto">{children}</div>}
      {action && <div className="mt-3">{action}</div>}
    </div>
  );
}

export function LoadingState({ label = 'Loading…', className }) {
  return (
    <div role="status" className={cx('flex items-center gap-2 text-xs text-osint-muted py-6 justify-center', className)}>
      <Spinner size={14} /> {label}
    </div>
  );
}

/** Data value in mono accent (`Typography.mono`). */
export function Mono({ children, className, tone }) {
  return <span className={cx('font-mono', tone === 'accent' ? 'text-accent' : tone === 'cyan' ? 'text-neon-cyan' : '', className)}>{children}</span>;
}

/**
 * "Showing N of M" — a bounded view must state the bound in-band.
 *
 *   total    a total the SERVER measured. Never pass an invented one: the old
 *            `rows.length + 1` stand-in printed "showing 100 of 101" for a
 *            list that might hold thousands.
 *   atLeast  a lower bound the server measured (`page.total_gte`).
 *   more     the server said more rows exist (a next cursor) but sent no total.
 *
 * With none of the three, nothing is rendered: silence is better than a number
 * nobody measured.
 */
export function BoundNote({ shown, total, atLeast, more = false, noun = 'records', className }) {
  if (shown == null) return null;
  const muted = cx('text-[11px] text-osint-muted font-mono', className);
  const accent = cx('text-[11px] text-accent font-mono', className);
  if (total != null) {
    if (shown >= total) return <div className={muted}>{total} {noun}</div>;
    return <div className={accent}>showing {shown} of {total} {noun}</div>;
  }
  if (atLeast != null && atLeast > shown) return <div className={accent}>showing {shown} of at least {atLeast} {noun}</div>;
  if (more) return <div className={accent}>{shown} {noun} loaded · more on the server (no total reported)</div>;
  if (atLeast != null) return <div className={muted}>{shown} {noun}</div>;
  return null;
}

/**
 * Footer of an offset-paged list: the measured bound ("showing 50 of 700") and
 * a button for the next page while the server says more exist. `total` and
 * `hasMore` come from the server's page block; a null total with more pending
 * falls back to BoundNote's "more on the server (no total reported)".
 */
export function PagedFooter({ shown, total, hasMore = false, busy = false, onMore, error, noun = 'records', className }) {
  if (shown == null) return null;
  return (
    <div className={cx('flex items-center gap-2 flex-wrap', className)}>
      <BoundNote shown={shown} total={total} more={hasMore && total == null} noun={noun} />
      {hasMore && onMore && <Button size="sm" busy={busy} onClick={onMore}>Load more</Button>}
      {error && <span className="text-[11px] text-neon-red font-mono">next page failed: {error.message || String(error)}</span>}
    </div>
  );
}

/* ---- Table ---------------------------------------------------------------
 * The one data table. Every list of records with columns goes through it, so
 * header type, row height, hover, sorting and the empty / loading / error
 * states are the same on every page.
 *
 *   columns   [{ key, header, align: 'left'|'right'|'center', sortable,
 *               sortKey (the server's name for it, default key),
 *               sortValue(row) (client sort; default row[key]),
 *               defaultDir: 'asc'|'desc', render(row, i), title (header
 *               tooltip), className (cell), headerClassName, nowrap }]
 *   rows      the records
 *   rowKey    (row, i) => key, or the name of a field (default 'id')
 *
 * Sorting. With `onSortChange` the sort is CONTROLLED: the header reports
 * `{ key, dir }` and the caller asks the server, which sorts the whole result.
 * A paged list must sort on the server: sorting only the loaded page in the
 * browser would show "the largest of the first 50" as the largest overall.
 * Without `onSortChange` the table sorts its rows itself (`defaultSort`),
 * which is only honest for a list that is complete in the browser.
 *
 * States. `error` renders the kit's ErrorNotice (never an empty state: a
 * failed request is not a statement that nothing exists); `loading` with no
 * rows renders LoadingState; no rows renders EmptyState (`empty` is its title,
 * or a node). An error with rows still on screen says so above them.
 *
 * Layout. The header is sticky inside the table's own scroll box, which also
 * scrolls sideways when the columns are wider than the page. `scroll`:
 * 'auto' caps the box at 70% of the viewport (sticky header on long lists),
 * 'fill' stretches it to its parent (tool pages), 'none' lets it grow (short
 * tables inside popups and cards). `dense` is the panel size: 11px rows.
 * ---------------------------------------------------------------------- */

const TABLE_SCROLL = {
  auto: 'max-h-[70vh] overflow-auto',
  fill: 'h-full overflow-auto',
  none: 'overflow-x-auto',
};

function defaultCompare(a, b) {
  if (typeof a === 'number' && typeof b === 'number') return a - b;
  return String(a).localeCompare(String(b), undefined, { numeric: true, sensitivity: 'base' });
}

/** Sort a complete list by one column; missing values go last either way. */
export function sortRows(rows, columns, sort) {
  if (!sort?.key) return rows;
  const col = columns.find((c) => (c.sortKey || c.key) === sort.key);
  if (!col) return rows;
  const get = col.sortValue || ((r) => r?.[col.key]);
  const sign = sort.dir === 'desc' ? -1 : 1;
  return rows
    .map((r, i) => ({ r, i, v: get(r) }))
    .sort((x, y) => {
      const xn = x.v == null || x.v === '', yn = y.v == null || y.v === '';
      if (xn || yn) return xn === yn ? x.i - y.i : xn ? 1 : -1;
      return sign * defaultCompare(x.v, y.v) || x.i - y.i;
    })
    .map((e) => e.r);
}

const ALIGN = { right: 'text-right', center: 'text-center', left: 'text-left' };

export function Table({
  columns, rows, rowKey = 'id', caption, dense = false, scroll = 'auto', framed = true,
  loading = false, loadingLabel, error, errorTitle, onRetry, empty = 'Nothing to show.',
  sort: sortProp, onSortChange, defaultSort = null,
  onRowClick, rowClassName, renderExpanded, className, testId,
}) {
  const [ownSort, setOwnSort] = useState(defaultSort);
  const controlled = typeof onSortChange === 'function';
  const sort = controlled ? sortProp : ownSort;
  const shown = useMemo(() => {
    const list = Array.isArray(rows) ? rows : [];
    return controlled ? list : sortRows(list, columns, ownSort);
  }, [controlled, rows, columns, ownSort]);
  const keyOf = typeof rowKey === 'function' ? rowKey : (r, i) => r?.[rowKey] ?? i;
  const pad = dense ? 'px-2 py-1' : 'px-3 py-2';
  const text = dense ? 'text-caption' : 'text-xs';

  const clickSort = (col) => {
    const k = col.sortKey || col.key;
    const first = col.defaultDir || (col.align === 'right' ? 'desc' : 'asc');
    const next = sort?.key === k ? { key: k, dir: sort.dir === 'asc' ? 'desc' : 'asc' } : { key: k, dir: first };
    if (controlled) onSortChange(next); else setOwnSort(next);
  };

  const frame = framed ? 'rounded-card border border-osint-border bg-osint-surface' : '';
  if (error && shown.length === 0) {
    return <div className={className}><ErrorNotice error={error} title={errorTitle} onRetry={onRetry} /></div>;
  }
  if (shown.length === 0) {
    const body = loading ? <LoadingState label={loadingLabel} />
      : React.isValidElement(empty) ? empty : <EmptyState title={empty} />;
    return <div className={cx(frame, className)} data-testid={testId}>{body}</div>;
  }

  return (
    <div className={cx('relative min-w-0 space-y-2', className)} data-testid={testId}>
      {error && <ErrorNotice error={error} title={errorTitle || 'Refresh failed: the rows below are from the last successful request'} onRetry={onRetry} />}
      {/* Reloading with rows on screen: the old rows stay, marked as being replaced. */}
      {loading && <span role="status" aria-label="Updating" className="absolute right-2 top-2 z-20"><Spinner size={12} /></span>}
      <div className={cx(frame, TABLE_SCROLL[scroll] || TABLE_SCROLL.auto, loading && 'opacity-70')} aria-busy={loading || undefined}>
        <table className={cx('w-full border-separate border-spacing-0', text)}>
          {caption && <caption className="sr-only">{caption}</caption>}
          <thead>
            <tr>
              {columns.map((c) => {
                const k = c.sortKey || c.key;
                const active = c.sortable && sort?.key === k;
                const dir = active ? sort.dir : null;
                const SortIcon = dir === 'asc' ? LuArrowUp : dir === 'desc' ? LuArrowDown : LuChevronsUpDown;
                return (
                  <th key={c.key} scope="col" title={c.title}
                    aria-sort={active ? (dir === 'asc' ? 'ascending' : 'descending') : undefined}
                    className={cx('sticky top-0 z-10 bg-osint-surface font-medium text-osint-muted whitespace-nowrap align-bottom',
                      'shadow-[inset_0_-1px_0_rgb(var(--osint-border))]', pad, ALIGN[c.align] || ALIGN.left, c.headerClassName)}>
                    {c.sortable ? (
                      <button type="button" onClick={() => clickSort(c)}
                        className={cx('inline-flex items-center gap-1 hover:text-osint-text transition-colors', c.align === 'right' && 'flex-row-reverse', active && 'text-osint-text')}>
                        {c.header}
                        <SortIcon size={11} aria-hidden="true" className={active ? 'text-accent' : 'opacity-40'} />
                      </button>
                    ) : c.header}
                  </th>
                );
              })}
            </tr>
          </thead>
          <tbody>
            {shown.map((r, i) => {
              const key = keyOf(r, i);
              const extra = renderExpanded ? renderExpanded(r, i) : null;
              const clickable = typeof onRowClick === 'function';
              return (
                <React.Fragment key={key}>
                  <tr
                    onClick={clickable ? () => onRowClick(r, i) : undefined}
                    onKeyDown={clickable ? (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); onRowClick(r, i); } } : undefined}
                    tabIndex={clickable ? 0 : undefined}
                    aria-expanded={renderExpanded && clickable ? Boolean(extra) : undefined}
                    className={cx('group hover:bg-osint-panel', clickable && 'cursor-pointer', extra && 'bg-osint-panel',
                      typeof rowClassName === 'function' ? rowClassName(r, i) : rowClassName)}>
                    {columns.map((c) => (
                      <td key={c.key}
                        className={cx('border-b border-osint-border/50 align-top', pad, ALIGN[c.align] || ALIGN.left,
                          c.align === 'right' && 'tabular-nums', c.nowrap && 'whitespace-nowrap', c.className)}>
                        {c.render ? c.render(r, i) : (r?.[c.key] ?? '—')}
                      </td>
                    ))}
                  </tr>
                  {extra && (
                    <tr><td colSpan={columns.length} className={cx('border-b border-osint-border/50 bg-osint-bg', pad)}>{extra}</td></tr>
                  )}
                </React.Fragment>
              );
            })}
          </tbody>
        </table>
      </div>
    </div>
  );
}

/* ---- Drawer ----------------------------------------------------------------
 * A side panel over the page: the page stays visible to the left, the drawer
 * takes the right edge at full height (the whole screen on a phone). Used for
 * a tool that belongs to the page it opens from (the Sources page's probe
 * detail), where a separate route would lose the page's filters. Closes on
 * Escape, on the backdrop and on its close button; focus moves into it on open
 * and back to the opener on close.
 * ---------------------------------------------------------------------- */
export function Drawer({ open, onClose, title, subtitle, actions, footer, children, width = 'sm:w-[40rem]', label }) {
  const panel = useRef(null);
  // Held in a ref so a caller's inline onClose does not re-run the effect
  // (which would re-capture the drawer itself as the element to refocus).
  const closeRef = useRef(onClose);
  useEffect(() => { closeRef.current = onClose; }, [onClose]);
  useEffect(() => {
    if (!open) return undefined;
    const opener = document.activeElement;
    panel.current?.focus({ preventScroll: true });
    const onKey = (e) => { if (e.key === 'Escape') closeRef.current?.(); };
    window.addEventListener('keydown', onKey);
    return () => {
      window.removeEventListener('keydown', onKey);
      if (opener && typeof opener.focus === 'function') opener.focus();
    };
  }, [open]);
  if (!open) return null;
  // Portalled to <body>: a page ancestor that creates a containing block
  // (the shell's scroll area) would otherwise offset a fixed overlay.
  return createPortal(
    <div className="fixed inset-0 z-[100] flex justify-end bg-black/40"
      onMouseDown={(e) => { if (e.target === e.currentTarget) onClose?.(); }}>
      <aside ref={panel} tabIndex={-1} role="dialog" aria-modal="true" aria-label={label || (typeof title === 'string' ? title : undefined)}
        className={cx('drawer-in h-full w-full flex flex-col bg-osint-surface border-l border-osint-border shadow-2xl outline-none', width)}>
        <div className="flex-shrink-0 px-4 py-3 border-b border-osint-border flex items-start gap-3">
          <div className="min-w-0 flex-1">
            {title && <h2 className="text-section-title text-osint-text">{title}</h2>}
            {subtitle && <div className="text-xs text-osint-muted mt-0.5">{subtitle}</div>}
          </div>
          {actions && <div className="flex items-center gap-2 flex-shrink-0">{actions}</div>}
          <Button icon size="sm" variant="ghost" onClick={onClose} aria-label="Close" title="Close (Esc)"><LuX size={15} aria-hidden="true" /></Button>
        </div>
        <div className="flex-1 min-h-0 overflow-auto">{children}</div>
        {footer && <div className="flex-shrink-0 px-4 py-2 border-t border-osint-border">{footer}</div>}
      </aside>
    </div>,
    document.body,
  );
}

const FOCUSABLE = 'a[href], button:not([disabled]), input:not([disabled]), select:not([disabled]), textarea:not([disabled]), [tabindex]:not([tabindex="-1"])';

/** Modal sheet. Closes on backdrop click / Escape. Focus moves into the
 *  sheet on open, Tab / Shift+Tab cycle inside it (a modal's focus trap), and
 *  focus returns to whatever held it before the sheet opened. */
export function Sheet({ open, onClose, title, children, footer, width = 'max-w-lg' }) {
  const ref = useRef(null);
  useEffect(() => {
    if (!open) return undefined;
    const onKey = (e) => { if (e.key === 'Escape') onClose?.(); };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [open, onClose]);
  useEffect(() => {
    if (!open) return undefined;
    const before = typeof document !== 'undefined' ? document.activeElement : null;
    const box = ref.current;
    if (box && !box.contains(document.activeElement)) {
      const first = box.querySelector(FOCUSABLE);
      (first || box).focus?.();
    }
    const onTab = (e) => {
      if (e.key !== 'Tab' || !ref.current) return;
      const items = [...ref.current.querySelectorAll(FOCUSABLE)];
      if (items.length === 0) { e.preventDefault(); ref.current.focus?.(); return; }
      const first = items[0]; const last = items[items.length - 1];
      const at = document.activeElement;
      if (e.shiftKey && (at === first || !ref.current.contains(at))) { e.preventDefault(); last.focus(); }
      else if (!e.shiftKey && (at === last || !ref.current.contains(at))) { e.preventDefault(); first.focus(); }
    };
    document.addEventListener('keydown', onTab);
    return () => {
      document.removeEventListener('keydown', onTab);
      if (before && typeof before.focus === 'function' && document.contains(before)) before.focus();
    };
  }, [open]);
  if (!open) return null;
  return (
    <div
      className="fixed inset-0 z-[100] flex items-end md:items-center justify-center bg-black/60 backdrop-blur-sm p-0 md:p-6"
      onMouseDown={(e) => { if (e.target === e.currentTarget) onClose?.(); }}
    >
      <div
        ref={ref}
        role="dialog"
        aria-modal="true"
        aria-label={typeof title === 'string' ? title : undefined}
        tabIndex={-1}
        className={cx('w-full rounded-t-2xl md:rounded-sheet border border-osint-border bg-osint-surface shadow-2xl max-h-[92vh] flex flex-col', width)}
      >
        {title && (
          <div className="flex items-center justify-between px-4 py-3 border-b border-osint-border">
            <h2 className="font-mono text-sm font-semibold text-osint-text">{title}</h2>
            <button type="button" onClick={onClose} className="text-osint-muted hover:text-osint-text p-1 rounded-control" aria-label="Close"><LuX size={16} /></button>
          </div>
        )}
        <div className="p-4 overflow-auto flex-1">{children}</div>
        {footer && <div className="px-4 py-3 border-t border-osint-border flex justify-end gap-2">{footer}</div>}
      </div>
    </div>
  );
}

/** Destructive confirmation (`confirmationDialog`). */
export function ConfirmDialog({ open, onClose, onConfirm, title, message, confirmLabel = 'Confirm', danger = true, busy }) {
  return (
    <Sheet open={open} onClose={onClose} title={title} width="max-w-sm"
      footer={(
        <>
          <Button onClick={onClose}>Cancel</Button>
          <Button variant={danger ? 'danger' : 'primary'} busy={busy} onClick={onConfirm}>{confirmLabel}</Button>
        </>
      )}
    >
      <div className="text-sm text-osint-muted">{message}</div>
    </Sheet>
  );
}

/** Lightweight toast bus. `toast('saved')` from anywhere; <Toaster/> in shell. */
const toastListeners = new Set();
export function toast(message, { tone = 'neutral', ttl = 3500 } = {}) {
  const t = { id: Math.random().toString(36).slice(2), message, tone, ttl };
  toastListeners.forEach((l) => l(t));
}
export function Toaster() {
  const [items, setItems] = useState([]);
  useEffect(() => {
    const l = (t) => {
      setItems((xs) => [...xs, t]);
      setTimeout(() => setItems((xs) => xs.filter((x) => x.id !== t.id)), t.ttl);
    };
    toastListeners.add(l);
    return () => toastListeners.delete(l);
  }, []);
  if (!items.length) return null;
  return (
    <div className="fixed bottom-16 md:bottom-4 left-1/2 -translate-x-1/2 z-[120] space-y-1.5 pointer-events-none">
      {items.map((t) => (
        <div key={t.id} className={cx('px-3 py-1.5 rounded-md border text-xs font-mono shadow-lg backdrop-blur', TONES[t.tone] || TONES.neutral)}>
          {t.message}
        </div>
      ))}
    </div>
  );
}

/** Copy-to-clipboard button with feedback. */
export function CopyButton({ text, label = 'Copy', size = 'sm' }) {
  const [done, setDone] = useState(false);
  return (
    <Button size={size} onClick={async () => {
      try { await navigator.clipboard.writeText(text); setDone(true); setTimeout(() => setDone(false), 1200); }
      catch { toast('Clipboard unavailable', { tone: 'danger' }); }
    }}>
      {done ? 'Copied' : label}
    </Button>
  );
}

/** Key/value grid for detail views. `pairs`: [[k, v], …]; nullish v skipped. */
export function KV({ pairs, className }) {
  const rows = (pairs || []).filter(Boolean).filter(([, v]) => v !== null && v !== undefined && v !== '');
  if (!rows.length) return null;
  return (
    <dl className={cx('grid grid-cols-[auto,1fr] gap-x-3 gap-y-1 text-xs', className)}>
      {rows.map(([k, v]) => (
        <React.Fragment key={k}>
          <dt className="text-osint-muted whitespace-nowrap">{k}</dt>
          <dd className="font-mono text-osint-text break-all min-w-0">{typeof v === 'object' && !React.isValidElement(v) ? JSON.stringify(v) : v}</dd>
        </React.Fragment>
      ))}
    </dl>
  );
}
