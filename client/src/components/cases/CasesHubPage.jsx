import React from 'react';
import SegmentHub from '../shell/SegmentHub.jsx';

const CasesPage = React.lazy(() => import('./CasesPage.jsx'));
const SavedPage = React.lazy(() => import('../saved/SavedPage.jsx'));
const SavedSearchesPage = React.lazy(() => import('../alerts/SavedSearchesPage.jsx'));

/**
 * `/cases` — the one place for what the workspace keeps: case files, starred
 * items and saved searches. `/saved` and `/console/saved-searches` redirect
 * to their segment (App.jsx).
 */
export const CASES_SEGMENTS = [
  { value: 'cases', label: 'Cases', element: <CasesPage /> },
  { value: 'saved', label: 'Saved', element: <SavedPage /> },
  { value: 'searches', label: 'Searches', element: <SavedSearchesPage /> },
];

export default function CasesHubPage() {
  return <SegmentHub label="Cases sections" segments={CASES_SEGMENTS} />;
}
