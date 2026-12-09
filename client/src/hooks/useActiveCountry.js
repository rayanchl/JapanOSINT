import { useEffect, useRef, useState } from 'react';
import { api, errorMessage } from '../api/client.js';

// The ACTIVE country = the country under the map centre, re-asked when the
// map settles after a pan (GET /api/countries/at — the server's point rule:
// inside a country; else the nearest coast within 200 nmi; else none).
// Answers are memoised per 0.1° cell so small pans cost nothing.
//
// Returns { status: 'idle'|'loading'|'ready'|'error', data, error }.
// On a failed request the previous answer (if any) is kept and status says
// 'error' — the panel then states that it could not scope.

const DEBOUNCE_MS = 350;

export function centreCellKey(lat, lon) {
  return `${Math.round(lat * 10)}:${Math.round(lon * 10)}`;
}

export default function useActiveCountry(mapRef, readyTick) {
  const [state, setState] = useState({ status: 'idle', data: null, error: null });
  const memo = useRef(new Map());
  const seq = useRef(0);

  useEffect(() => {
    const map = mapRef?.current;
    if (!map || typeof map.on !== 'function') return undefined;
    let timer = null;
    const ask = () => {
      const c = map.getCenter?.();
      if (!c || !Number.isFinite(c.lat) || !Number.isFinite(c.lng)) return;
      let lon = c.lng;
      while (lon > 180) lon -= 360;
      while (lon < -180) lon += 360;
      const key = centreCellKey(c.lat, lon);
      const hit = memo.current.get(key);
      if (hit) { setState({ status: 'ready', data: hit, error: null }); return; }
      const my = ++seq.current;
      setState((s) => ({ ...s, status: 'loading' }));
      api.get(`/api/countries/at?lat=${c.lat.toFixed(4)}&lon=${lon.toFixed(4)}`)
        .then((body) => {
          if (my !== seq.current) return;
          memo.current.set(key, body);
          setState({ status: 'ready', data: body, error: null });
        })
        .catch((err) => {
          if (my !== seq.current) return;
          setState((s) => ({ status: 'error', data: s.data, error: errorMessage(err) }));
        });
    };
    const onMove = () => { clearTimeout(timer); timer = setTimeout(ask, DEBOUNCE_MS); };
    map.on('moveend', onMove);
    ask();
    return () => { clearTimeout(timer); map.off?.('moveend', onMove); };
  }, [mapRef, readyTick]);

  return state;
}
