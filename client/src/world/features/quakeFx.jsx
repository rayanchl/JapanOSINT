// Map feature "quakeFx" — mounted by FeatureHost with { map, mapReady, layers, layerData }.
//
// Clicking an earthquake (layer earthquakes, a seismic layer's quake rows, or any feature with quake fields)
// shakes the map by its magnitude, sends seismic rings out of the epicentre and
// opens one card with the cross-section and fault picture. USGS events get
// their ShakeMap contours; JMA events get JMA's observed station intensities.
// The card replaces MapPopup for these layers.
//
// Ported from OSIRIS src/lib/map-click-fx.ts and src/lib/popup-visuals.ts (MIT).
import { useCallback, useEffect, useRef, useState } from 'react';
import { isQuakeFeature, normalizeQuake } from '../interactions/quakeMath.js';
import { startQuakeFx } from '../interactions/quakeFx.js';
import QuakeCard from '../interactions/QuakeCard.jsx';
import { useCardSlot } from '../interactions/cardBits.jsx';

export default function QuakeFxFeature({ map, mapReady }) {
  const [sel, setSel] = useState(null); // { quake, key }
  const [details, setDetails] = useState(null);
  const fxRef = useRef(null);

  const close = useCallback(() => {
    fxRef.current?.stop();
    fxRef.current = null;
    setSel(null);
    setDetails(null);
  }, []);

  useEffect(() => {
    if (!map || !mapReady) return undefined;
    const onClick = (e) => {
      const { feature, layerType, lngLat } = e.detail || {};
      if (!feature || !isQuakeFeature(feature.properties, layerType)) return;
      e.preventDefault();
      const quake = normalizeQuake(feature, layerType, lngLat);
      fxRef.current?.stop();
      setDetails(null);
      setSel({ quake, key: `${layerType}:${quake.id}:${Date.now()}` });
      fxRef.current = startQuakeFx(map, quake, setDetails);
    };
    window.addEventListener('japanosint:featureclick', onClick);
    return () => window.removeEventListener('japanosint:featureclick', onClick);
  }, [map, mapReady]);

  useEffect(() => () => { fxRef.current?.stop(); fxRef.current = null; }, []);

  useCardSlot('quakeFx', !!sel, close);

  if (!sel) return null;
  return <QuakeCard key={sel.key} quake={sel.quake} details={details} onClose={close} />;
}
