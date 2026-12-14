// Live-transit vehicle simulator. Fetches /api/transit/routes for the given
// mode, spawns vehicles along each route, advances them once per second via
// requestAnimationFrame, and returns a GeoJSON FeatureCollection the MapView
// can push to a map source via `setData`.
//
// Slice A (constant-speed) and Slice C (schedule-grounded) BOTH feed the
// same emitted FeatureCollection. The tick loop advances Slice-A vehicles;
// a parallel 20-second poll against /api/transit/active-trips fills
// `scheduleTripsRef` with real GTFS-backed positions. When a schedule-backed
// trip covers a given route, its position takes priority over the simulator.

import { useEffect, useRef, useState } from 'react';
import { segmentLengthsMeters, advanceAlongLine } from '../utils/polylineTraversal';
import { darkenHex } from '../utils/colorOps.js';
import { api, errorMessage, rejectBodyError } from '../api/client.js';

// Mode-specific constants.
const MODE_SPEED_MPS = {
  train: (60 * 1000) / 3600,   // 60 km/h — Shinkansen average including stops
  subway: (40 * 1000) / 3600,  // 40 km/h
  bus: (25 * 1000) / 3600,     // 25 km/h
};
const VEHICLE_SPACING_M = {
  train: 6_000,
  subway: 3_000,
  bus: 4_000,
};
const MAX_VEHICLES_PER_ROUTE = 25;
// Skip tiny branches/connectors; a ~500 m "line" is almost always a stub.
const MIN_ROUTE_LENGTH_M = 500;
// Render a fresh frame at most every RENDER_MS; motion math runs every rAF
// so the vehicles move smoothly, but we only re-serialize the GeoJSON at
// this cadence to keep setState / source.setData cheap.
const RENDER_MS = 100;
// The vehicle layers are drawn from this zoom (MapView's minzoom); below it
// nothing would be painted, so the loop does not serialize at all.
export const LIVE_VEHICLE_MIN_ZOOM = 10;

const EMPTY_FC = { type: 'FeatureCollection', features: [] };
/** Trips asked of /api/transit/active-trips per poll (the route takes no cursor). */
export const TRIPS_LIMIT = 500;

function documentHidden() {
  return typeof document !== 'undefined' && document.visibilityState === 'hidden';
}

function spawnVehiclesForRoute(feature, mode) {
  const coords = feature?.geometry?.coordinates;
  if (!Array.isArray(coords) || coords.length < 2) return [];
  const segLens = segmentLengthsMeters(coords);
  const total = segLens.reduce((a, b) => a + b, 0);
  if (total < MIN_ROUTE_LENGTH_M) return [];
  const spacing = VEHICLE_SPACING_M[mode];
  const n = Math.min(MAX_VEHICLES_PER_ROUTE, Math.max(1, Math.floor(total / spacing)));
  const rawColor = feature.properties?.line_color || null;
  const color = rawColor ? darkenHex(rawColor, 0.8) : null;
  const routeId = feature.properties?.route_id || null;
  const vehicles = [];
  for (let i = 0; i < n; i++) {
    // Evenly spaced along the total length; walk forward through segments
    // to find the starting (segIdx, segOffset).
    const nSegs = segLens.length;
    let segIdx = 0;
    let segOffset = (total * i) / n;
    let safetySteps = 0;
    while (segOffset > segLens[segIdx]) {
      segOffset -= segLens[segIdx];
      segIdx = (segIdx + 1) % nSegs;
      safetySteps++;
      if (safetySteps > nSegs) break;
    }
    vehicles.push({ routeId, mode, color, coords, segLens, segIdx, segOffset });
  }
  return vehicles;
}

// Returns { geojson, errors }. `errors` lists the fetches that failed, as
// { code, message } notices, so the map can state them next to the layer
// toggle instead of drawing an empty layer that looks like "no vehicles".
// `zoom`: below LIVE_VEHICLE_MIN_ZOOM (and while the tab is hidden) the
// redraw loop is paused; the polls keep their last answer.
export default function useLiveVehicles(mode, enabled, viewport = null, zoom = null) {
  const [geojson, setGeojson] = useState(EMPTY_FC);
  const [routesError, setRoutesError] = useState(null);
  const [tripsError, setTripsError] = useState(null);
  // The poll asks for at most TRIPS_LIMIT trips and the route has no paging:
  // an answer that fills the limit may have left trips out, and says so.
  const [tripsCapped, setTripsCapped] = useState(false);
  const [hidden, setHidden] = useState(documentHidden);
  useEffect(() => {
    if (typeof document === 'undefined') return undefined;
    const onVis = () => setHidden(documentHidden());
    document.addEventListener('visibilitychange', onVis);
    return () => document.removeEventListener('visibilitychange', onVis);
  }, []);
  const drawing = enabled && !hidden && (zoom == null || zoom >= LIVE_VEHICLE_MIN_ZOOM);
  const vehiclesRef = useRef([]);
  const scheduleTripsRef = useRef([]);
  const rafRef = useRef(null);
  const lastTickRef = useRef(null);

  // Disabling clears what is on show; done while rendering (the React-documented
  // reset-on-prop-change pattern), not by an effect.
  const [prevEnabled, setPrevEnabled] = useState(enabled);
  if (prevEnabled !== enabled) {
    setPrevEnabled(enabled);
    if (!enabled) {
      setGeojson(EMPTY_FC);
      setRoutesError(null);
      setTripsError(null);
    }
  }

  // Stable viewport key — the poll effect only re-fires when the string
  // representation actually changes, not on every rerender.
  const viewportKey = viewport
    ? `${viewport.minLng.toFixed(3)},${viewport.minLat.toFixed(3)},${viewport.maxLng.toFixed(3)},${viewport.maxLat.toFixed(3)}`
    : null;

  // Fetch routes + spawn vehicles when the hook becomes enabled (or the mode
  // changes). Clears state when disabled.
  useEffect(() => {
    if (!enabled) {
      vehiclesRef.current = [];
      return undefined;
    }
    let cancelled = false;
    (async () => {
      try {
        // Shared client (2026-11-07): a refusal keeps the server's error body.
        const data = rejectBodyError(await api.get(`/api/transit/routes?mode=${encodeURIComponent(mode)}`)) || {};
        if (cancelled) return;
        const spawned = [];
        for (const f of data.features || []) {
          const routeVehicles = spawnVehiclesForRoute(f, mode);
          spawned.push(...routeVehicles);
        }
        vehiclesRef.current = spawned;
        setRoutesError(null);
      } catch (err) {
        if (cancelled) return;
        vehiclesRef.current = [];
        setRoutesError(errorMessage(err));
      }
    })();
    return () => { cancelled = true; };
  }, [mode, enabled]);

  // Slice C — poll /api/transit/active-trips every 20s for schedule-backed
  // positions. Today only the bus mode has any GTFS coverage via gtfs-data.jp,
  // but we hit the endpoint for every mode and just merge whatever comes
  // back; as train/subway GTFS feeds are added the same code picks them up.
  useEffect(() => {
    if (!enabled) { scheduleTripsRef.current = []; return; }
    let cancelled = false;
    let timer = null;
    async function poll() {
      if (cancelled) return;
      try {
        const qs = new URLSearchParams();
        if (viewportKey) qs.set('bbox', viewportKey);
        qs.set('limit', String(TRIPS_LIMIT));
        const body = rejectBodyError(await api.get(`/api/transit/active-trips?${qs.toString()}`)) || {};
        if (!cancelled) {
          scheduleTripsRef.current = Array.isArray(body.trips) ? body.trips : [];
          setTripsCapped(scheduleTripsRef.current.length >= TRIPS_LIMIT);
          setTripsError(null);
        }
      } catch (err) {
        if (!cancelled) {
          // A failed poll must not keep showing the previous answer's
          // positions as if they were current.
          scheduleTripsRef.current = [];
          setTripsCapped(false);
          setTripsError(errorMessage(err));
        }
      } finally {
        if (!cancelled) timer = setTimeout(poll, documentHidden() ? 60_000 : 20_000);
      }
    }
    poll();
    return () => {
      cancelled = true;
      if (timer) clearTimeout(timer);
      scheduleTripsRef.current = [];
    };
  }, [mode, enabled, viewportKey]);

  // rAF tick loop — advance motion every frame using real dt so movement is
  // smooth. Serialize GeoJSON at most every RENDER_MS to avoid thrashing
  // setState / source.setData at 60 Hz.
  useEffect(() => {
    if (!drawing) return;
    const speed = MODE_SPEED_MPS[mode];
    let lastRenderAt = 0;
    const tick = (t) => {
      if (lastTickRef.current === null) lastTickRef.current = t;
      const dt = (t - lastTickRef.current) / 1000; // seconds since last frame
      lastTickRef.current = t;
      const delta = speed * dt;

      // Always advance positions — motion stays smooth at display refresh.
      // Build a new array of new objects so the throttled GeoJSON serializer
      // below sees a coherent snapshot rather than half-mutated vehicles.
      vehiclesRef.current = vehiclesRef.current.map((v) => {
        const next = advanceAlongLine(
          v.coords,
          v.segLens,
          { segIdx: v.segIdx, segOffset: v.segOffset },
          delta,
        );
        return {
          ...v,
          segIdx: next.segIdx,
          segOffset: next.segOffset,
          lng: next.lng,
          lat: next.lat,
          bearing: next.bearing,
        };
      });

      // Throttle the GeoJSON rebuild. 100 ms = 10 Hz is smooth enough to
      // look continuous without hammering MapLibre's parser.
      if (t - lastRenderAt >= RENDER_MS) {
        lastRenderAt = t;
        // Schedule-backed trips override the sim for their route_id so we
        // don't double-render a bus (simulator + real position) on the
        // same route. Any route_id we haven't seen in schedule data falls
        // back to the simulator vehicles.
        const scheduledRouteIds = new Set();
        for (const st of scheduleTripsRef.current) {
          if (st.route_id) scheduledRouteIds.add(st.route_id);
        }
        const simVehicles = vehiclesRef.current;
        const estimatedCount = scheduleTripsRef.current.length + simVehicles.length;
        const features = [];
        features.length = 0;
        // (a) simulator vehicles for routes with no schedule data.
        //
        // `synthetic: true` is NOT decoration. These positions were computed
        // here, from a route polyline and a hardcoded constant speed — nothing
        // observed them. Until this property existed they were pushed into the
        // same FeatureCollection as the schedule-backed positions below, with
        // no distinguishing field, and MapView drew both through one symbol
        // layer with one icon and one opacity. A user watching the map, or
        // screenshotting it as evidence, could not tell an estimate from an
        // observation. That is the fabrication the house rules forbid, so the
        // marker has to travel WITH the data, not live in a comment.
        for (const v of simVehicles) {
          if (v.routeId && scheduledRouteIds.has(v.routeId)) continue;
          features.push({
            type: 'Feature',
            geometry: { type: 'Point', coordinates: [v.lng, v.lat] },
            properties: {
              route_id: v.routeId,
              mode: v.mode,
              line_color: v.color,
              bearing: v.bearing,
              synthetic: true,
              schedule_backed: false,
              estimate_basis: `constant ${Math.round(MODE_SPEED_MPS[v.mode] * 3.6)} km/h along the route polyline`,
            },
          });
        }
        // (b) schedule-backed positions
        for (const st of scheduleTripsRef.current) {
          features.push({
            type: 'Feature',
            geometry: { type: 'Point', coordinates: [st.lon, st.lat] },
            properties: {
              trip_id: st.trip_id,
              route_id: st.route_id,
              mode,
              line_color: st.route_color,
              headsign: st.headsign || null,
              schedule_backed: true,
              synthetic: false,
            },
          });
        }
        if (features.length > 0 || estimatedCount > 0) {
          setGeojson({ type: 'FeatureCollection', features });
        }
      }

      rafRef.current = requestAnimationFrame(tick);
    };
    rafRef.current = requestAnimationFrame(tick);
    return () => {
      if (rafRef.current) cancelAnimationFrame(rafRef.current);
      rafRef.current = null;
      lastTickRef.current = null;
    };
  }, [mode, drawing]);

  const errors = [];
  if (routesError) errors.push({ code: 'live_routes_failed', message: `Live ${mode} routes could not be fetched (${routesError}); no estimated vehicles are drawn.` });
  if (tripsError) errors.push({ code: 'live_trips_failed', message: `Schedule-backed ${mode} positions could not be fetched (${tripsError}); only estimates, if any, are drawn.` });
  if (enabled && !tripsError && tripsCapped) errors.push({ code: 'live_trips_capped', message: `Schedule-backed ${mode} positions: the server's answer filled the ${TRIPS_LIMIT}-trip limit, so trips beyond it in this view may not be drawn. Zoom in to see them all.` });
  return { geojson, errors };
}
