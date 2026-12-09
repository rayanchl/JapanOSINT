import React, { Suspense } from 'react';
import { Navigate, useLocation, useSearchParams } from 'react-router-dom';
import { LoadingState, Page, SegmentContext, Tabs } from '../ui/kit.jsx';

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
  // The segment control is drawn by the segment page's own header (Page →
  // PageHeader reads SegmentContext), directly under its title and subtitle —
  // the same place every other page shows its tabs. It used to be a separate
  // bar ABOVE the page, which pushed the title of Cases and Alerts 48px lower
  // than on every other page.
  //
  // A segment body that does not render a page header (none today, but a
  // segment must never become unreachable) gets the control in a bar of its
  // own: headers claim the control while mounted (layout effect, so the
  // fallback never paints when a header is present).
  const [claims, setClaims] = React.useState(0);
  const claim = React.useCallback(() => {
    setClaims((n) => n + 1);
    return () => setClaims((n) => n - 1);
  }, []);
  const options = React.useMemo(() => segments.map(({ value, label: l }) => ({ value, label: l })), [segments]);
  const ctx = React.useMemo(() => ({ label, value: tab, onChange: setTab, options, claim }),
  // eslint-disable-next-line react-hooks/exhaustive-deps
    [label, tab, options, claim]);
  return (
    <SegmentContext.Provider value={ctx}>
      <div className="h-full flex flex-col" data-testid={`segment-${tab}`}>
        {claims === 0 && (
          <div className="flex-shrink-0 px-4 md:px-6 pt-4">
            <Tabs label={label} value={tab} onChange={setTab} options={options} />
          </div>
        )}
        <div className="flex-1 min-h-0">
          <Suspense fallback={<Page><LoadingState /></Page>}>{current.element}</Suspense>
        </div>
      </div>
    </SegmentContext.Provider>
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
