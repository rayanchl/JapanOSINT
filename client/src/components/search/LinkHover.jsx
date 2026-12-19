import React, { createContext, useCallback, useContext, useMemo, useState } from 'react';
import { buildLinkIndex, linkState, linkRelations, entityKey } from './links.js';

/* ------------------------------------------------------------------------
 * One hover state per run card: pointing at an entity lights the services
 * that were called for it (or that discovered / mentioned it) and dims the
 * rest; pointing at a service does the reverse. Keyboard focus does the same.
 * Also carries "reveal this service's raw result" for the service cards.
 * ---------------------------------------------------------------------- */

const Ctx = createContext(null);

export function LinkHoverProvider({ snap, children }) {
  const [hover, setHover] = useState(null);
  const [reveal, setReveal] = useState(null); // { name, nonce }
  const index = useMemo(() => buildLinkIndex(snap), [snap]);
  const revealResult = useCallback((name) => setReveal({ name, nonce: Date.now() }), []);
  const value = useMemo(() => ({ hover, setHover, index, reveal, revealResult }), [hover, index, reveal, revealResult]);
  return <Ctx.Provider value={value}>{children}</Ctx.Provider>;
}

export function useLinkContext() {
  return useContext(Ctx);
}

/**
 * For an item ({ kind: 'entity', value } | { kind: 'service', name }):
 * { state: null|'self'|'linked'|'dim', rels: [...], bind: {...handlers} }.
 * Outside a provider it is inert.
 */
export function useLink(item) {
  const ctx = useContext(Ctx);
  const norm = item.kind === 'entity' ? { kind: 'entity', key: entityKey(item.value) } : { kind: 'service', name: item.name };
  if (!ctx) return { state: null, rels: [], bind: {} };
  const state = linkState(ctx.hover, norm, ctx.index);
  const rels = state === 'linked' ? linkRelations(ctx.hover, norm, ctx.index) : [];
  // mouseover (not enter) so the innermost linked item wins and moving
  // back out of a nested one onto its row re-claims the row's hover.
  const enter = (e) => { e?.stopPropagation?.(); ctx.setHover((h) => (h && h.kind === norm.kind && (h.key ?? h.name) === (norm.key ?? norm.name) ? h : norm)); };
  const leave = () => ctx.setHover((h) => (h && h.kind === norm.kind && (h.key ?? h.name) === (norm.key ?? norm.name) ? null : h));
  return { state, rels, bind: { onMouseOver: enter, onMouseLeave: leave, onFocus: enter, onBlur: leave } };
}

/** Tailwind classes for a link state. */
export function linkClass(state) {
  if (state === 'self') return 'ring-1 ring-accent/70';
  if (state === 'linked') return 'ring-1 ring-neon-cyan/70 shadow-[0_0_12px_rgb(var(--neon-cyan-rgb)/0.25)]';
  if (state === 'dim') return 'opacity-40';
  return '';
}
