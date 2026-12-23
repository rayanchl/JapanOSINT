import React, { useMemo, useState } from 'react';
import { LuCopy, LuCheck, LuBraces, LuFileText } from 'react-icons/lu';
import { cx, toast } from './kit.jsx';
import { tokenizeJson, clipText } from './jsonTokens.js';

/* ------------------------------------------------------------------------
 * The raw-result viewer (OSINTsaas results section, a code snippet): a
 * header strip with the language, line count and a copy button, then the
 * payload in mono with line numbers, JSON syntax colours and caller-supplied
 * values (`highlights`: [{ value, className, title }]) marked inside string
 * values. Long payloads are clipped on a line boundary and SAY so; "show all" renders the rest. Copy always copies the whole payload.
 *
 * tone="ember" is the Search page's look (OSINTsaas): monochrome terra-cotta
 * on parchment (dark: on #1f1f1f), no window chrome. Highlighted entity
 * values keep their own colours there: they are what makes a value
 * pivotable. Every other tone keeps the app's syntax colours.
 * ---------------------------------------------------------------------- */

const TOKEN_CLASS = {
  key: 'text-accent-alt',
  string: 'text-neon-green/90',
  number: 'text-accent',
  bool: 'text-neon-purple',
  null: 'text-neon-purple/80 italic',
  punct: 'text-osint-muted',
  ws: '',
  text: 'text-osint-text',
};

const EMBER_CLASS = {
  key: 'text-search-code-fg',
  string: 'text-search-code-fg',
  number: 'text-search-code-fg',
  bool: 'text-search-code-fg italic',
  null: 'text-search-code-fg italic',
  punct: 'text-search-code-fg/55',
  ws: '',
  text: 'text-search-code-fg',
};

const LOOK = {
  default: {
    outer: 'rounded-[10px] border border-osint-border bg-osint-bg/80',
    head: 'px-2.5 py-1.5 border-b border-osint-border bg-osint-panel/70',
    title: 'text-[11px] text-osint-text',
    lang: 'text-osint-muted',
    copy: 'border-osint-border text-osint-muted hover:text-accent hover:border-accent/40',
    gutter: 'py-2 pl-2.5 text-osint-muted/50 border-r border-osint-border/60',
    code: 'py-2 px-3 text-[11px]',
    foot: 'border-osint-border',
    footText: 'text-accent',
    mark: 'rounded px-0.5 border bg-transparent',
  },
  ember: {
    outer: 'rounded-lg bg-search-code-bg',
    head: 'px-3 py-2 border-b border-search-code-fg/15',
    title: 'text-xs text-search-code-fg',
    lang: 'text-search-code-fg/60',
    copy: 'border-search-code-fg/30 text-search-code-fg hover:bg-search-code-fg/10',
    gutter: 'py-3 pl-3 text-[11px] text-search-code-fg/35 border-r border-search-code-fg/[0.12]',
    code: 'p-3 text-xs',
    foot: 'border-search-code-fg/15',
    footText: 'text-search-code-fg',
    mark: 'px-1.5 py-0.5 rounded-md border',
  },
};

function esc(s) { return String(s).replace(/[.*+?^${}()|[\]\\]/g, '\\$&'); }

/** Split a string on the highlight values -> nodes with marked hits. */
function markValues(text, re, byLower, keyBase, markCls) {
  if (!re) return text;
  const parts = text.split(re);
  if (parts.length === 1) return text;
  return parts.map((p, i) => {
    const h = byLower.get(p.toLowerCase());
    if (!h) return p || null;
    return <mark key={`${keyBase}-${i}`} className={cx(markCls, 'bg-transparent', h.className)} title={h.title}>{p}</mark>;
  });
}

async function copy(text, setDone) {
  try { await navigator.clipboard.writeText(text); setDone(true); setTimeout(() => setDone(false), 1200); }
  catch { toast('Clipboard unavailable', { tone: 'danger' }); }
}

export default function CodeBlock({ code, language = 'json', title, meta, highlights = [], maxChars = 4000, className, maxHeight = 'max-h-80', tone = 'default' }) {
  const [all, setAll] = useState(false);
  const [done, setDone] = useState(false);
  const ember = tone === 'ember';
  const look = ember ? LOOK.ember : LOOK.default;
  const tokenClass = ember ? EMBER_CLASS : TOKEN_CLASS;
  const full = String(code ?? '');
  const { text, clipped, total } = useMemo(() => clipText(full, all ? 0 : maxChars), [full, all, maxChars]);
  const lines = useMemo(() => full.split('\n').length, [full]);

  const { re, byLower } = useMemo(() => {
    const vals = [...new Set((highlights || []).map((h) => String(h?.value ?? '').trim()).filter((v) => v.length >= 3))];
    if (!vals.length) return { re: null, byLower: new Map() };
    vals.sort((a, b) => b.length - a.length);
    const m = new Map();
    for (const h of highlights) { const v = String(h?.value ?? '').trim(); if (v.length >= 3 && !m.has(v.toLowerCase())) m.set(v.toLowerCase(), h); }
    return { re: new RegExp(`(${vals.map(esc).join('|')})`, 'gi'), byLower: m };
  }, [highlights]);

  const body = useMemo(() => {
    if (language !== 'json') return markValues(text, re, byLower, 't', look.mark);
    return tokenizeJson(text).map((tok, i) => {
      const cls = tokenClass[tok.t];
      const inner = tok.t === 'string' ? markValues(tok.v, re, byLower, `s${i}`, look.mark) : tok.v;
      return cls ? <span key={i} className={cls}>{inner}</span> : <React.Fragment key={i}>{inner}</React.Fragment>;
    });
  }, [text, language, re, byLower, tokenClass, look.mark]);

  const shownLines = text.split('\n').length;
  const LangIcon = language === 'json' ? LuBraces : LuFileText;

  return (
    <div className={cx(look.outer, 'overflow-hidden', className)} data-tone={tone}>
      <div className={cx('flex items-center gap-2', look.head)}>
        {!ember && (
          <span className="flex gap-1" aria-hidden="true">
            <span className="w-2 h-2 rounded-full bg-neon-red/50" />
            <span className="w-2 h-2 rounded-full bg-accent/50" />
            <span className="w-2 h-2 rounded-full bg-neon-green/50" />
          </span>
        )}
        {title && <span className={cx('min-w-0 truncate font-mono', look.title)}>{title}</span>}
        <span className="ml-auto flex items-center gap-2 flex-shrink-0">
          {meta}
          <span className={cx('inline-flex items-center gap-1 font-mono text-[10px] uppercase tracking-wider', look.lang)}>
            <LangIcon size={11} /> {language} · {lines.toLocaleString()} line{lines === 1 ? '' : 's'}
          </span>
          <button
            type="button"
            onClick={() => copy(full, setDone)}
            className={cx('inline-flex items-center gap-1 rounded border px-1.5 py-0.5 font-mono text-[10px] transition-colors', look.copy)}
            title="Copy the whole payload"
            aria-label="Copy payload"
          >
            {done ? <LuCheck size={11} className="text-neon-green" /> : <LuCopy size={11} />}
            {done ? 'copied' : 'copy'}
          </button>
        </span>
      </div>
      <div className={cx('overflow-auto', maxHeight)}>
        <div className={cx('flex min-w-0 font-mono leading-[1.55]', ember ? 'text-xs' : 'text-[11px]')}>
          <pre aria-hidden="true" className={cx('select-none pr-2 text-right', look.gutter)}>
            {Array.from({ length: shownLines }, (_, i) => i + 1).join('\n')}
          </pre>
          <pre className={cx('flex-1 min-w-0 whitespace-pre-wrap break-all', look.code)}><code>{body}</code></pre>
        </div>
      </div>
      {clipped && (
        <div className={cx('flex items-center justify-between gap-2 px-3 py-1 border-t text-[10px] font-mono', look.foot)}>
          <span className={look.footText}>Showing the first {text.length.toLocaleString()} of {total.toLocaleString()} characters.</span>
          <button type="button" onClick={() => setAll(true)} className={cx('hover:underline', ember ? 'text-search-code-fg' : 'text-osint-muted hover:text-accent')}>show all</button>
        </div>
      )}
    </div>
  );
}
