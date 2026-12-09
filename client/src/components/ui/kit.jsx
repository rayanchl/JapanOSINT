import React, { useEffect, useRef, useState } from 'react';
import { Link } from 'react-router-dom';
import { LuArrowLeft, LuRefreshCw, LuSearch, LuX } from 'react-icons/lu';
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
 *  shares one measure. */
// eslint-disable-next-line no-unused-vars
export function Page({ title, subtitle, actions, children, wide, fill = false, back, badge, meta, tabs, className, bodyClassName }) {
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
    <div className={cx('h-full overflow-auto', className)}>
      <div className={cx('max-w-page p-4 md:p-6 space-y-4', bodyClassName)}>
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
        'rounded-card border border-osint-border bg-osint-surface',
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
      className={cx('inline-flex items-center gap-1 px-1.5 py-0.5 rounded-full border text-[10px] leading-4 whitespace-nowrap',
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
const BTN_SIZE = {
  sm: 'h-control-sm px-2 text-[11px]',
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

export function Spinner({ size = 16, className }) {
  return (
    <span
      className={cx('inline-block rounded-full border-2 border-osint-border border-t-accent animate-spin', className)}
      style={{ width: size, height: size }}
      aria-label="loading"
    />
  );
}

/** `size="lg"` pins the field to CONTROL_HEIGHT.lg, the same as Button lg. */
export function Input({ className, mono, size, ...rest }) {
  return (
    <input
      className={cx('w-full px-3 rounded-control bg-osint-bg border border-osint-border text-sm text-osint-text placeholder:text-osint-muted/70 focus:border-accent/60 outline-none',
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

export function Select({ className, children, ...rest }) {
  return (
    <select
      className={cx('h-control pl-2 pr-7 rounded-control bg-osint-bg border border-osint-border text-xs text-osint-text focus:border-accent/60 outline-none', className)}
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
              size === 'sm' ? 'text-[11px]' : 'text-xs',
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

/** Modal sheet. Closes on backdrop click / Escape. */
export function Sheet({ open, onClose, title, children, footer, width = 'max-w-lg' }) {
  const ref = useRef(null);
  useEffect(() => {
    if (!open) return undefined;
    const onKey = (e) => { if (e.key === 'Escape') onClose?.(); };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [open, onClose]);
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
  const rows = (pairs || []).filter(([, v]) => v !== null && v !== undefined && v !== '');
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
