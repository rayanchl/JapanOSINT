import { useEffect, useState } from 'react';
import LineChip from './LineChip.jsx';
import DeparturesBoard from './DeparturesBoard.jsx';
import { api, errorMessage, rejectBodyError } from '../../../api/client.js';

// The popup is too small for an unbounded alert list; it shows this many and
// states the bound.
const ALERTS_SHOWN = 3;

export default function StationPopup({ properties }) {
  const stationUid = properties?.station_uid || properties?.stationUid;
  const [data, setData] = useState(null);
  const [error, setError] = useState(null);

  useEffect(() => {
    if (!stationUid) return undefined;
    let cancelled = false;
    (async () => {
      try {
        // The route answered HTTP 200 {"error":"station not found"} for an
        // unknown station (2026-11-07), and `data.station.name` below then
        // threw and unmounted the whole map. A body error is a failure
        // whatever the status, and a payload without `station` is one too.
        const body = rejectBodyError(await api.get(`/api/transit/station/${encodeURIComponent(stationUid)}/summary`));
        if (!body || typeof body !== 'object' || !body.station) throw new Error('the server returned no station record');
        if (!cancelled) setData(body);
      } catch (e) {
        if (!cancelled) setError(errorMessage(e));
      }
    })();
    return () => { cancelled = true; };
  }, [stationUid]);

  const shownError = stationUid ? error : 'No stationUid';
  if (shownError) return <div className="text-xs text-red-400">{shownError}</div>;
  if (!data) return <div className="text-xs text-osint-muted">Loading…</div>;

  // The timetable is Japan service time (UTC+9, no DST): read the JST wall
  // clock from UTC, never the viewer's own zone.
  const now = new Date(new Date().getTime() + 9 * 3600_000);
  const nowSec = now.getUTCHours() * 3600 + now.getUTCMinutes() * 60 + now.getUTCSeconds();

  const lines = Array.isArray(data.lines) ? data.lines : [];
  const alerts = Array.isArray(data.alerts) ? data.alerts : [];
  const isCluster = !!data.station?.cluster_uid;
  const memberCount = data.station?.member_count;

  return (
    <div className="space-y-2">
      <div className="flex items-baseline justify-between gap-2">
        <div className="text-sm font-medium text-osint-text">{data.station.name}</div>
        {isCluster && memberCount > 1 && (
          <span className="text-[9px] uppercase tracking-wider text-osint-muted">
            {memberCount} platforms
          </span>
        )}
      </div>
      {data.station.name_ja && data.station.name_ja !== data.station.name && (
        <div className="text-[11px] text-osint-muted">{data.station.name_ja}</div>
      )}
      {data.station.operator && (
        <div className="text-[10px] text-osint-muted font-mono">{data.station.operator}</div>
      )}
      {lines.length > 0 && (
        <div className="flex flex-wrap gap-1">
          {lines.map((l, i) => (
            <LineChip key={i} color={l.color} refText={l.ref} name={l.name} />
          ))}
        </div>
      )}
      {alerts.length > 0 && (
        <div className="text-xs text-amber-300 bg-amber-900/30 rounded px-1.5 py-1 space-y-0.5">
          {alerts.slice(0, ALERTS_SHOWN).map((a, i) => (
            <div key={i}>{a.header_text || a.description_text}</div>
          ))}
          {/* Three fitted in the popup; the fourth disruption did not, and the
            * reader had no way to know it existed. */}
          {alerts.length > ALERTS_SHOWN && (
            <div className="text-amber-200/70">
              Showing {ALERTS_SHOWN} of {alerts.length} active alerts.
            </div>
          )}
        </div>
      )}
      <DeparturesBoard
        title="Departures"
        rows={data.departures}
        emptyMsg="No upcoming departures today."
        nowSec={nowSec}
      />
      <DeparturesBoard
        title="Arrivals"
        rows={data.arrivals}
        emptyMsg="No upcoming arrivals today."
        nowSec={nowSec}
      />
    </div>
  );
}
