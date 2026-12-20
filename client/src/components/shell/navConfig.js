import {
  LuMap, LuNewspaper, LuSearch, LuFolder, LuNetwork,
  LuChartPie, LuVideo, LuBellRing, LuMapPin, LuEye, LuShieldHalf,
  LuKey, LuUsers, LuSettings, LuLockKeyhole, LuDatabase, LuClock, LuScrollText,
  LuSlidersHorizontal, LuLayers, LuGitMerge, LuActivity,
} from 'react-icons/lu';

/**
 * Navigation model — mirrors the iOS `RootView` sidebar (iPad) and
 * `ConsoleHub` list (phone) so both clients expose the same destinations
 * under the same names. `requires` gates a row on the signed-in identity:
 * 'manage' = workspace owner/admin, 'operator' = platform operator.
 *
 * Structure after the overlap consolidation (the same on iOS):
 *  - Intel is cross-source item search plus Recent; the source catalogue
 *    lives only under Console › Sources (Intel links to it).
 *  - Cases is one destination with three segments — Cases · Saved · Searches
 *    (`/cases?tab=saved|searches`). There is no separate Saved row and no
 *    Console › Saved searches row; `/saved` and `/console/saved-searches`
 *    redirect to their segment.
 *  - Alerts is one destination with three segments — Inbox (default) · Rules
 *    · Timeline (`/console/alerts?tab=rules|timeline`). There is no separate
 *    Inbox or Timeline row; `/console/inbox` and `/timeline` redirect. The
 *    unread badge sits on the Alerts row and on the phone's Console tab.
 *  - Workspace has no query builder: full-text queries live in Intel, LLM
 *    investigations in Search, and both offer "Save as alert".
 *  - Source schedules: the fleet-wide Scheduler (operators) and the Frequency
 *    section of each source's page; Settings no longer lists them.
 */
export const WORKSPACE_NAV = [
  { to: '/', end: true, label: 'Map', icon: LuMap },
  { to: '/intel', label: 'Intel', icon: LuNewspaper },
  { to: '/search', label: 'Search', icon: LuSearch },
  { to: '/cases', label: 'Cases', icon: LuFolder },
  { to: '/entities', label: 'Entities', icon: LuNetwork },
];

export const CONSOLE_NAV = [
  { group: 'Operations', to: '/console/sources', label: 'Sources', subtitle: 'Every registered source, searched on the server', icon: LuChartPie },
  { group: 'Operations', to: '/console/collectors', label: 'Collectors', subtitle: 'Sources grouped by the beat they were authored in', icon: LuLayers },

  { group: 'Discovery', to: '/console/cameras', label: 'Camera discovery', subtitle: 'Probe public webcams', icon: LuVideo },
  { group: 'Discovery', to: '/console/alerts', label: 'Alerts', subtitle: 'Inbox, rules and channels, timeline', icon: LuBellRing, badge: 'unread' },
  { group: 'Discovery', to: '/console/aoi', label: 'Areas of interest', subtitle: 'Saved geofences for alert rules', icon: LuMapPin },
  { group: 'Discovery', to: '/console/watchlists', label: 'Watchlists', subtitle: 'Entities the workspace follows', icon: LuEye },
  { group: 'Discovery', to: '/console/merge-review', label: 'Merge review', subtitle: 'Entity merges waiting for a decision', icon: LuGitMerge },
  { group: 'Discovery', to: '/console/breach-monitors', label: 'Breach monitors', subtitle: 'Watch an address or domain', icon: LuShieldHalf },

  { group: 'Configuration', to: '/console/api-keys', label: 'API keys', subtitle: 'Credentials & overlays', icon: LuKey },
  // Every member: the Switch tab lives here. Members is gated inside.
  { group: 'Configuration', to: '/console/workspace', label: 'Workspace', subtitle: 'Switch workspace · members (owner/admin) · report template', icon: LuUsers },
  { group: 'Configuration', to: '/console/readouts', label: 'Server readouts', subtitle: 'Entity stats, vocabulary, categories, stories, metrics', icon: LuActivity },
  { group: 'Configuration', to: '/console/settings', label: 'Settings', subtitle: 'Appearance, language, limits', icon: LuSettings },

  { group: 'Admin', to: '/console/admin', label: 'Admin panel', subtitle: 'Maintenance, breach corpus, thresholds, server', icon: LuLockKeyhole, requires: 'operator' },
  { group: 'Admin', to: '/console/database', label: 'Database', subtitle: 'Raw table browser', icon: LuDatabase, requires: 'operator' },
  { group: 'Admin', to: '/console/scheduler', label: 'Scheduler', subtitle: 'Run history and intervals', icon: LuClock, requires: 'operator' },
  { group: 'Admin', to: '/console/follow', label: 'Follow log', subtitle: 'Live collector output', icon: LuScrollText, requires: 'operator' },
];

/** Phone bottom tab bar — the iOS 5-tab layout. The four workspace tabs are
 *  picked by route, not by position, so reordering or removing a workspace
 *  row cannot silently change (or blank) a tab. */
const TAB_BAR_ROUTES = ['/', '/intel', '/search', '/cases'];
export const TAB_BAR = [
  ...TAB_BAR_ROUTES.map((to) => WORKSPACE_NAV.find((r) => r.to === to)).filter(Boolean),
  { to: '/console', label: 'Console', icon: LuSlidersHorizontal, badge: 'unread' },
];

export function visibleConsoleNav({ canManageWorkspace, isPlatformAdmin }) {
  return CONSOLE_NAV.filter((r) => {
    if (r.requires === 'manage') return canManageWorkspace;
    if (r.requires === 'operator') return isPlatformAdmin === true;
    return true;
  });
}

export function groupBy(rows) {
  const out = [];
  for (const r of rows) {
    let g = out.find((x) => x.group === r.group);
    if (!g) { g = { group: r.group, rows: [] }; out.push(g); }
    g.rows.push(r);
  }
  return out;
}
