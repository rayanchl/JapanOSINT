import React from 'react';
import { useNavigate } from 'react-router-dom';
import { Page, Tabs } from '../ui/kit.jsx';
import CameraDiscoveryThread, { CAMERA_DISCOVERY_INTRO } from '../panels/CameraDiscoveryThread.jsx';
import DatabaseExplorerTab from '../panels/DatabaseExplorerTab.jsx';
import DatabaseSchedulerTab from '../panels/DatabaseSchedulerTab.jsx';
import FollowPanel from '../panels/FollowPanel.jsx';

/* Console tool pages. Each was a bare panel dropped into the content area —
 * the camera stream and follow log with no title at all, the database as a
 * 720px floating glass box in the middle of an empty page. They now share
 * the page header with every other page and stretch the tool to the rest of
 * the height (`Page fill`), so the tool keeps its own scrolling. */

export function CameraDiscoveryPage() {
  return (
    <Page fill title="Camera discovery" subtitle={CAMERA_DISCOVERY_INTRO}>
      <CameraDiscoveryThread hideIntro />
    </Page>
  );
}

const DB_TABS = [
  { value: 'tables', label: 'Tables', to: '/console/database' },
  { value: 'scheduler', label: 'Scheduler', to: '/console/scheduler' },
];

/** /console/database and /console/scheduler: one page, two tabs. Each tab
 *  keeps its own URL (the console navigation links to both). */
export function DatabasePage({ initialTab = 'tables' }) {
  const navigate = useNavigate();
  const tab = initialTab;
  return (
    <Page
      fill
      title="Database"
      subtitle={tab === 'scheduler'
        ? 'Every scheduled job, its cadence and its run history.'
        : 'Browse the tables the collectors write, read-only.'}
      tabs={<Tabs label="Database sections" value={tab} onChange={(v) => navigate(DB_TABS.find((t) => t.value === v).to)} options={DB_TABS} />}
    >
      {tab === 'scheduler' ? <DatabaseSchedulerTab /> : <DatabaseExplorerTab />}
    </Page>
  );
}

export function FollowPage() {
  return (
    <Page fill title="Follow log" subtitle="Every request the collectors make, live: method, status, host, latency and records stored.">
      <FollowPanel embedded />
    </Page>
  );
}
