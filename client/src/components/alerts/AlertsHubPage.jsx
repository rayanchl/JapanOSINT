import React from 'react';
import SegmentHub from '../shell/SegmentHub.jsx';

const AlertInboxPage = React.lazy(() => import('./AlertInboxPage.jsx'));
const AlertsPage = React.lazy(() => import('./AlertsPage.jsx'));
const AlertDigestPage = React.lazy(() => import('./AlertDigestPage.jsx'));
const TimelinePage = React.lazy(() => import('../timeline/TimelinePage.jsx'));

/**
 * `/console/alerts` — what the rules matched (Inbox, the default), the rules
 * themselves, the per-country digest of stored alert/hazard/conflict/news
 * records (GET /api/world/digest), and the merged temporal stream.
 * `/console/inbox` and `/timeline` redirect to their segment (App.jsx).
 */
export const ALERTS_SEGMENTS = [
  { value: 'inbox', label: 'Inbox', element: <AlertInboxPage /> },
  { value: 'rules', label: 'Rules', element: <AlertsPage /> },
  { value: 'digest', label: 'Digest', element: <AlertDigestPage /> },
  { value: 'timeline', label: 'Timeline', element: <TimelinePage /> },
];

/** Links written before the segments existed carry no `tab`: a new-rule
 *  preset (`?aoi=`, `?new=1`) is a Rules link, a case scope a Timeline one,
 *  a `?country=` a Digest one. */
export function inferAlertsSegment(params) {
  if (params.get('aoi') || params.get('new')) return 'rules';
  if (params.get('case_id')) return 'timeline';
  if (params.get('country')) return 'digest';
  return null;
}

export default function AlertsHubPage() {
  return <SegmentHub label="Alerts sections" segments={ALERTS_SEGMENTS} infer={inferAlertsSegment} />;
}
