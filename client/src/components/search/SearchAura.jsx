import React from 'react';

/**
 * The Search tab's background (SearchAuraBackground.swift), merged with the
 * OSINTsaas hero band: a warm top-lit fade that is always on and blooms while
 * a run is in flight. `intensity` 0 = idle, 1 = running.
 *
 * Two layers: a fixed warm base (peach to transparent in light, umber in
 * dark) and a terra-cotta glow. The glow is painted twice, at its idle and
 * its running strength, and the two cross-fade their opacity over 1.4 s: CSS
 * cannot transition a value inside a gradient. The 48 s breath moves the
 * whole stack; `prefers-reduced-motion` freezes it and keeps the still fade.
 * Never intercepts pointer events. Rendered through `Page backdrop`, so it
 * starts at the very top of the scroll container (no grey strip above it).
 */
export default function SearchAura({ intensity = 0 }) {
  const lit = Math.max(0, Math.min(1, Number(intensity) || 0));
  return (
    <div aria-hidden="true" data-intensity={lit} className="search-aura pointer-events-none absolute inset-0 overflow-hidden">
      <div className="search-aura-stack">
        <div className="search-aura-base" />
        <div className="search-aura-glow search-aura-idle" style={{ opacity: 1 - lit }} />
        <div className="search-aura-glow search-aura-run" style={{ opacity: lit }} />
      </div>
      <style>{`
        .search-aura-stack {
          position: absolute; inset: 0;
          transform-origin: top center;
          animation: search-aura-breath 48s ease-in-out infinite;
        }
        .search-aura-stack > div { position: absolute; inset: 0; }
        .search-aura-glow { transition: opacity 1.4s ease-in-out; }
        .search-aura-base {
          background: linear-gradient(180deg, #2d1f16 0%, #251a14 24%, #1c1410 44%, rgba(28, 20, 16, 0) 64%);
        }
        .search-aura-idle {
          background: linear-gradient(180deg, rgb(var(--accent) / 0.14) 0%, rgb(var(--accent) / 0.049) 30%, transparent 62%);
        }
        .search-aura-run {
          background: linear-gradient(180deg, rgb(var(--accent) / 0.40) 0%, rgb(var(--accent) / 0.14) 30%, transparent 62%);
        }
        :root[data-theme='light'] .search-aura-base {
          background: linear-gradient(180deg, rgb(var(--accent) / 0.22) 0%, rgb(var(--accent) / 0.12) 24%, rgb(var(--accent) / 0.05) 44%, rgb(var(--accent) / 0) 64%);
        }
        :root[data-theme='light'] .search-aura-idle {
          background: linear-gradient(180deg, rgb(var(--accent) / 0.06) 0%, rgb(var(--accent) / 0.021) 30%, transparent 62%);
        }
        :root[data-theme='light'] .search-aura-run {
          background: linear-gradient(180deg, rgb(var(--accent) / 0.20) 0%, rgb(var(--accent) / 0.07) 30%, transparent 62%);
        }
        @keyframes search-aura-breath {
          0%, 100% { transform: translateY(0) scaleY(1); }
          50% { transform: translateY(-2%) scaleY(1.06); }
        }
        @media (prefers-reduced-motion: reduce) {
          .search-aura-stack { animation: none; }
        }
      `}</style>
    </div>
  );
}
