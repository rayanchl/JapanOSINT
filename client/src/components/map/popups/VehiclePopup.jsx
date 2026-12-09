import { useEffect, useState } from 'react';
import LineChip from './LineChip.jsx';
import { api, errorMessage, rejectBodyError } from '../../../api/client.js';

export default function VehiclePopup({ properties }) {
  const tripId = properties?.trip_id;
  const synthetic = properties?.synthetic === true || properties?.synthetic === 'true';
  const [data, setData] = useState(null);
  const [error, setError] = useState(null);

  useEffect(() => {
    if (synthetic || !tripId) return;   // nothing to look up; see the render below
    let cancelled = false;
    (async () => {
      try {
        // A 200 {"error":…} (the route's old not-found shape) is a failure,
        // and so is a body without `trip`: `data.trip.route_color` below
        // would otherwise throw and take the map down with it (2026-11-07).
        const body = rejectBodyError(await api.get(`/api/transit/vehicle/${encodeURIComponent(tripId)}/info`));
        if (!body || typeof body !== 'object' || !body.trip) throw new Error('the server returned no trip record');
        if (!cancelled) setData(body);
      } catch (e) {
        if (!cancelled) setError(errorMessage(e));
      }
    })();
    return () => { cancelled = true; };
  }, [tripId, synthetic]);

  // An estimated marker must say so plainly, and must not imply a real vehicle
  // sits here. The old copy for this case was "Not a schedule-backed vehicle",
  // which reads as a lookup failure rather than as "nothing observed this".
  if (synthetic) {
    return (
      <div className="space-y-1">
        <div className="text-xs font-medium text-amber-300">Estimated position</div>
        <div className="text-xs text-osint-muted">
          No live or scheduled position is available for this route, so this
          marker is drawn by moving along the route geometry at a constant speed.
          <span className="text-osint-muted"> Nothing observed a vehicle here.</span>
        </div>
        {properties?.estimate_basis && (
          <div className="text-[11px] font-mono text-osint-muted">{properties.estimate_basis}</div>
        )}
      </div>
    );
  }
  if (!tripId) {
    return <div className="text-xs text-osint-muted">No trip id on this vehicle.</div>;
  }
  if (error) return <div className="text-xs text-red-400">{error}</div>;
  if (!data) return <div className="text-xs text-osint-muted">Loading…</div>;

  const delayMin = data.next_stop?.delay_s != null
    ? Math.round(data.next_stop.delay_s / 60)
    : null;

  return (
    <div className="space-y-2">
      <div className="flex items-center gap-1.5">
        <LineChip
          color={data.trip.route_color}
          refText={data.trip.route_short}
          name={data.trip.route_long}
        />
        {data.trip.headsign && (
          <span className="text-sm text-osint-text truncate">→ {data.trip.headsign}</span>
        )}
      </div>
      {data.next_stop && (
        <div className="text-xs text-osint-muted">
          Next: <span className="text-osint-text">{data.next_stop.stop_id}</span>
          {delayMin != null && Math.abs(delayMin) > 0 && (
            <span className={`ml-2 font-mono ${delayMin > 0 ? 'text-red-300' : 'text-green-300'}`}>
              {delayMin > 0 ? '+' : ''}{delayMin}m
            </span>
          )}
        </div>
      )}
    </div>
  );
}
