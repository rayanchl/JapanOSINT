import React, { Suspense } from 'react';
import { Navigate, useLocation, useSearchParams } from 'react-router-dom';
import { Segmented, LoadingState } from '../ui/kit.jsx';

/**
 * One destination, several segments — the web counterpart of an iOS screen
 * with a segmented control at the top. Each segment's body is an existing
 * page component, rendered unchanged below the control.
 *
 * The selected segment lives in `?tab=`; the default segment is the bare URL.
 * Switching segment drops every other query parameter, because those belong
 * to the segment being left (a case scope on the timeline, a rule preset).
 * `infer(params)` lets a deep link that predates the segments pick its own
 * (e.g. `/console/alerts?aoi=…` is a Rules link).
 *
 * segments: [{ value, label, element }] — the first one is the default.
 */
export function activeSegment(segments, params, infer) {
  const asked = params.get('tab');
  if (segments.some((s) => s.value === asked)) return asked;
  const inferred = infer?.(params);
  if (segments.some((s) => s.value === inferred)) return inferred;
  return segments[0].value;
}

export default function SegmentHub({ segments, infer, label }) {
  const [params, setParams] = useSearchParams();
  const tab = activeSegment(segments, params, infer);
  const setTab = (v) => setParams(v === segments[0].value ? {} : { tab: v });
  const current = segments.find((s) => s.value === tab);
  return (
    <div className="h-full flex flex-col">
      <div className="flex-shrink-0 border-b border-osint-border bg-osint-surface px-4 md:px-6 py-2" role="navigation" aria-label={label}>
        <Segmented size="md" value={tab} onChange={setTab} options={segments.map(({ value, label: l }) => ({ value, label: l }))} />
      </div>
      <div className="flex-1 min-h-0" data-testid={`segment-${tab}`}>
        <Suspense fallback={<LoadingState />}>{current.element}</Suspense>
      </div>
    </div>
  );
}

/** An old URL that is now a segment: go there, keeping the query string
 *  (`/timeline?case_id=7` → `/console/alerts?tab=timeline&case_id=7`). */
export function SegmentRedirect({ to, tab }) {
  const location = useLocation();
  const qs = new URLSearchParams(location.search);
  if (tab) qs.set('tab', tab); else qs.delete('tab');
  const s = qs.toString();
  return <Navigate to={`${to}${s ? `?${s}` : ''}`} replace />;
}
