/**
 * CSS for the interaction features (quake rings and shake, cards), injected
 * once at runtime so the shared stylesheet stays untouched.
 *
 * Ported from OSIRIS src/app/globals.css ("On the map", .osp-ripple / .osp-shake) (MIT).
 */

const CSS = `
.world-ripple { position: relative; width: var(--world-ripple-size); height: var(--world-ripple-size); pointer-events: none !important; }
.world-ripple i { position: absolute; inset: 0; border: 1.5px solid var(--world-ripple-color); border-radius: 50%; opacity: 0; animation: world-ripple 2.6s cubic-bezier(0.2, 0.6, 0.35, 1) infinite; }
.world-ripple i:nth-child(2) { animation-delay: 0.87s; }
.world-ripple i:nth-child(3) { animation-delay: 1.73s; }
@keyframes world-ripple { 0% { transform: scale(0.06); opacity: 0.95; } 100% { transform: scale(1); opacity: 0; } }
.world-shake { animation: world-shake 0.8s cubic-bezier(0.36, 0.07, 0.19, 0.97) both; }
@keyframes world-shake {
  10% { transform: translate(calc(var(--world-shake) * -1), calc(var(--world-shake) * 0.4)); }
  20% { transform: translate(var(--world-shake), calc(var(--world-shake) * -0.6)); }
  30% { transform: translate(calc(var(--world-shake) * -0.9), calc(var(--world-shake) * 0.5)); }
  45% { transform: translate(calc(var(--world-shake) * 0.7), calc(var(--world-shake) * -0.3)); }
  60% { transform: translate(calc(var(--world-shake) * -0.45), calc(var(--world-shake) * 0.2)); }
  75% { transform: translate(calc(var(--world-shake) * 0.25), 0); }
  100% { transform: none; }
}
.world-ac-marker { width: 30px; height: 30px; pointer-events: none !important; }
.world-ac-marker svg { width: 100%; height: 100%; filter: drop-shadow(0 0 6px rgba(0, 240, 255, 0.7)); }
.world-ac-marker .halo { position: absolute; inset: -8px; border: 1.5px solid rgba(0, 240, 255, 0.55); border-radius: 50%; animation: world-ripple 2.2s ease-out infinite; }
.world-card { scrollbar-width: thin; }
@media (prefers-reduced-motion: reduce) {
  .world-visual *, .world-ripple i, .world-ac-marker .halo { animation: none !important; }
  .world-visual .world-anim { display: none; }
  .world-ripple i:first-child { opacity: 0.6; transform: scale(0.5); }
}
`;

export function ensureInteractionStyles() {
  if (typeof document === 'undefined' || document.getElementById('world-interact-styles')) return;
  const el = document.createElement('style');
  el.id = 'world-interact-styles';
  el.textContent = CSS;
  document.head.appendChild(el);
}

export const reducedMotion = () => typeof window !== 'undefined' && !!window.matchMedia?.('(prefers-reduced-motion: reduce)').matches;
