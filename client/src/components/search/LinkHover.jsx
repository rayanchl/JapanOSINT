import React, { createContext, useCallback, useContext, useId, useMemo, useState } from 'react';
import { buildLinkIndex, linkState, entityKey } from './links.js';

/* ------------------------------------------------------------------------
 * One hover state per run card. Pointing at an entity tag lights that
 * entity's tags (here and in the other panel); pointing at a service tag
 * lights that tag alone. Nothing lights across kinds, and only tags take
 * the highlight, never the row or card around them (links.js linkState).
 * Keyboard focus does the same. Also carries "reveal this service's raw
 * result" for the service cards and the link index for the cross-link lists.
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
 * For a tag ({ kind: 'entity', value } | { kind: 'service', name }):
 * { state: null|'self', bind: {...handlers} }. Outside a provider it is inert.
 */
export function useLink(item) {
  const ctx = useContext(Ctx);
  const id = useId();
  const norm = item.kind === 'entity' ? { kind: 'entity', key: entityKey(item.value), id } : { kind: 'service', name: item.name, id };
  if (!ctx) return { state: null, bind: {} };
  const state = linkState(ctx.hover, norm);
  // mouseover (not enter) so the innermost tag wins when tags nest.
  const enter = (e) => { e?.stopPropagation?.(); ctx.setHover((h) => (h && h.id === norm.id ? h : norm)); };
  const leave = () => ctx.setHover((h) => (h && h.id === norm.id ? null : h));
  return { state, bind: { onMouseOver: enter, onMouseLeave: leave, onFocus: enter, onBlur: leave } };
}

/** Tailwind classes for a link state: the site accent, one ring. */
export function linkClass(state) {
  if (state === 'self') return 'ring-1 ring-accent shadow-[0_0_10px_rgb(var(--accent)/0.3)]';
  return '';
}
