import React, { Suspense } from 'react';
import { Routes, Route, Navigate, useLocation } from 'react-router-dom';
import { AuthProvider, useAuth, GATE } from './auth/AuthContext.jsx';
import { sessionStore } from './auth/session.js';
import AppShell from './components/shell/AppShell.jsx';
import ConsoleHubPage from './components/shell/ConsoleHubPage.jsx';
import { SegmentRedirect } from './components/shell/SegmentHub.jsx';
import OnboardingFlow from './components/auth/OnboardingFlow.jsx';
import AuthCallback from './components/auth/AuthCallback.jsx';
import useDataSources from './hooks/useDataSources';
import { Button, LoadingState, Page, EmptyState } from './components/ui/kit.jsx';
import { ServerSettings } from './components/auth/OnboardingFlow.jsx';
import ErrorBoundary from './components/ui/ErrorBoundary.jsx';

const lazy = (loader) => React.lazy(loader);
const MapPage = lazy(() => import('./components/map/MapPage'));
const IntelPage = lazy(() => import('./components/intel/IntelPage.jsx'));
const SourcesListPage = lazy(() => import('./components/sources/SourcesListPage.jsx'));
const SourceDetailPage = lazy(() => import('./components/sources/SourceDetailPage.jsx'));
const CollectorsPage = lazy(() => import('./components/collectors/CollectorsPage.jsx'));
const CollectorDetailPage = lazy(() => import('./components/collectors/CollectorDetailPage.jsx'));
const IntelSourceItemsPage = lazy(() => import('./components/intel/IntelSourceItemsPage.jsx'));
const IntelItemPage = lazy(() => import('./components/intel/IntelItemPage.jsx'));
const CasesHubPage = lazy(() => import('./components/cases/CasesHubPage.jsx'));
const CaseDetailPage = lazy(() => import('./components/cases/CaseDetailPage.jsx'));
const AlertsHubPage = lazy(() => import('./components/alerts/AlertsHubPage.jsx'));
const AOIPage = lazy(() => import('./components/alerts/AOIPage.jsx'));
const WatchlistsPage = lazy(() => import('./components/alerts/WatchlistsPage.jsx'));
const BreachMonitorsPage = lazy(() => import('./components/alerts/BreachMonitorsPage.jsx'));
const ApiKeysPage = lazy(() => import('./components/console/ApiKeysPage.jsx'));
const WorkspacePage = lazy(() => import('./components/console/WorkspacePage.jsx'));
const SettingsPage = lazy(() => import('./components/console/SettingsPage.jsx'));
const AdminPage = lazy(() => import('./components/console/AdminPage.jsx'));
const SearchPage = lazy(() => import('./components/search/SearchPage'));
const EntitiesPage = lazy(() => import('./components/entities/EntitiesPage'));
const EntityProfile = lazy(() => import('./components/entities/EntityProfile'));
const CameraDiscoveryThread = lazy(() => import('./components/panels/CameraDiscoveryThread.jsx'));
const DatabasePanel = lazy(() => import('./components/panels/DatabasePanel.jsx'));
const FollowPanel = lazy(() => import('./components/panels/FollowPanel.jsx'));
const MergeReviewPage = lazy(() => import('./components/entities/MergeReviewPage.jsx'));
const ServerReadoutsPage = lazy(() => import('./components/console/ServerReadoutsPage.jsx'));

const THEME_STORAGE_KEY = 'osint:theme';

function readInitialTheme() {
  if (typeof window === 'undefined') return 'dark';
  try {
    const stored = window.localStorage.getItem(THEME_STORAGE_KEY);
    if (stored === 'light' || stored === 'dark') return stored;
  } catch { /* ignore */ }
  if (window.matchMedia?.('(prefers-color-scheme: light)').matches) return 'light';
  return 'dark';
}

export function useTheme() {
  const [theme, setTheme] = React.useState(readInitialTheme);
  React.useEffect(() => {
    document.documentElement.setAttribute('data-theme', theme);
    try { window.localStorage.setItem(THEME_STORAGE_KEY, theme); } catch { /* ignore */ }
  }, [theme]);
  // Settings › Appearance changes the theme too; keep the sidebar toggle in sync.
  React.useEffect(() => {
    const onChange = (e) => { const t = e?.detail; if (t === 'light' || t === 'dark') setTheme(t); };
    window.addEventListener('osint:theme-change', onChange);
    return () => window.removeEventListener('osint:theme-change', onChange);
  }, []);
  const toggle = React.useCallback(() => setTheme((t) => (t === 'dark' ? 'light' : 'dark')), []);
  return { theme, toggle, setTheme };
}

/** Launch spinner with the backend-unreachable escape (iOS `LoadingGate`). */
function LoadingGate() {
  const auth = useAuth();
  const [slow, setSlow] = React.useState(false);
  const [showSettings, setShowSettings] = React.useState(false);
  React.useEffect(() => { const t = setTimeout(() => setSlow(true), 3000); return () => clearTimeout(t); }, []);
  return (
    <div className="h-screen w-screen flex items-center justify-center bg-osint-bg text-osint-text p-6">
      <div className="w-full max-w-sm text-center space-y-3">
        <LoadingState label="Connecting…" />
        {auth.connectionStalled && (
          <div>
            <div className="text-sm font-semibold">Can&apos;t reach the backend</div>
            <div className="text-xs text-osint-muted">The API on this origin is not answering. Check that the server is running.</div>
          </div>
        )}
        {(auth.connectionStalled || slow) && (
          <div className="flex justify-center gap-2">
            <Button onClick={auth.retryBootstrap}>Retry connection</Button>
            <Button variant="ghost" onClick={() => setShowSettings((v) => !v)}>Server settings</Button>
            <Button variant="ghost" onClick={auth.signOut}>Sign in again</Button>
          </div>
        )}
        {showSettings && <div className="text-left"><ServerSettings /></div>}
      </div>
    </div>
  );
}

/** Operator-only surfaces render the server's own refusal, not a blank. */
function OperatorOnly({ children }) {
  const auth = useAuth();
  if (auth.isPlatformAdmin === false) {
    return (
      <Page title="Platform operators only">
        <EmptyState title="This surface affects every workspace on the host.">
          The server answered 403 for this account. Operators are listed by user id in PLATFORM_OPERATOR_IDS.
        </EmptyState>
      </Page>
    );
  }
  return children;
}

function Fallback() { return <LoadingState />; }

function Shell() {
  const { stats, isConnected, liveAvailable, lastUpdate, error: sourcesError } = useDataSources();
  const { theme, toggle } = useTheme();
  const status = { isConnected, liveAvailable, activeSources: stats?.online, sourcesError, lastUpdate };
  const location = useLocation();

  // A page that throws while rendering fails inside the shell (navigation
  // stays usable) and the boundary resets on the next route.
  return (
    <AppShell theme={theme} onToggleTheme={toggle} status={status}>
      <ErrorBoundary label="This page" resetKey={location.pathname}>
      <Suspense fallback={<Fallback />}>
        <Routes>
          <Route path="/" element={<MapPage />} />
          <Route path="/intel" element={<IntelPage />} />
          <Route path="/intel/sources/:id" element={<IntelSourceItemsPage />} />
          <Route path="/intel/items/:uid" element={<IntelItemPage />} />
          <Route path="/search" element={<SearchPage />} />
          {/* Cases · Saved · Searches (?tab=) */}
          <Route path="/cases" element={<CasesHubPage />} />
          <Route path="/cases/:id" element={<CaseDetailPage />} />
          <Route path="/entities" element={<EntitiesPage />} />
          <Route path="/entities/:type/:id" element={<EntityProfile />} />

          <Route path="/console" element={<ConsoleHubPage />} />
          <Route path="/console/sources" element={<SourcesListPage />} />
          <Route path="/console/sources/:id" element={<SourceDetailPage />} />
          <Route path="/console/collectors" element={<CollectorsPage />} />
          <Route path="/console/collectors/:key" element={<CollectorDetailPage />} />
          <Route path="/console/cameras" element={<div className="h-full overflow-hidden"><CameraDiscoveryThread /></div>} />
          {/* Inbox · Rules · Timeline (?tab=) */}
          <Route path="/console/alerts" element={<AlertsHubPage />} />
          <Route path="/console/aoi" element={<AOIPage />} />
          <Route path="/console/watchlists" element={<WatchlistsPage />} />
          <Route path="/console/breach-monitors" element={<BreachMonitorsPage />} />
          <Route path="/console/merge-review" element={<MergeReviewPage />} />
          <Route path="/console/readouts" element={<ServerReadoutsPage />} />
          <Route path="/console/api-keys" element={<ApiKeysPage />} />
          {/* Every member may open it: the Switch tab is the only place a
            * viewer/analyst can change workspace. WorkspacePage gates its
            * Members tab on the owner/admin role itself. */}
          <Route path="/console/workspace" element={<WorkspacePage />} />
          <Route path="/console/settings" element={<SettingsPage />} />
          <Route path="/console/admin" element={<OperatorOnly><AdminPage /></OperatorOnly>} />
          <Route path="/console/database" element={<OperatorOnly><div className="h-full overflow-auto p-4 flex justify-center"><DatabasePanel /></div></OperatorOnly>} />
          <Route path="/console/scheduler" element={<OperatorOnly><div className="h-full overflow-auto p-4 flex justify-center"><DatabasePanel initialTab="scheduler" /></div></OperatorOnly>} />
          <Route path="/console/follow" element={<OperatorOnly><div className="h-full overflow-hidden"><FollowPanel embedded /></div></OperatorOnly>} />

          {/* Old paths. The four below became segments of Cases and Alerts;
            * the query string is carried over (a case-scoped timeline link). */}
          <Route path="/sources" element={<Navigate to="/console/sources" replace />} />
          <Route path="/saved" element={<SegmentRedirect to="/cases" tab="saved" />} />
          <Route path="/console/saved-searches" element={<SegmentRedirect to="/cases" tab="searches" />} />
          <Route path="/console/inbox" element={<SegmentRedirect to="/console/alerts" />} />
          <Route path="/timeline" element={<SegmentRedirect to="/console/alerts" tab="timeline" />} />
          <Route path="*" element={<Navigate to="/" replace />} />
        </Routes>
      </Suspense>
      </ErrorBoundary>
    </AppShell>
  );
}

/** A social sign-in landing. Supabase only returns to `redirect_to` when that
 *  URL is on the project's allowlist; otherwise it falls back to the Site URL,
 *  so the `?code=` (or `?error=`) can arrive on ANY path. Dropping it there
 *  left the user on the sign-in screen as if the button did nothing — so a
 *  provider result counts as a callback wherever it lands, BUT only when this
 *  tab has a pending sign-in it started (sessionStore.pendingOAuthFlow: tab-
 *  bound nonce + TTL). Without that binding any link carrying `?code=` or
 *  `#access_token=` was routed into the callback, even for a signed-in user,
 *  and could swap their session for someone else's. A fragment token is never
 *  a landing: this client runs PKCE only.
 *
 *  `/auth/callback` with no pending flow is shown (as "no sign-in in
 *  progress") only to a signed-out user; a signed-in user is never routed into
 *  a callback they did not start — the shell's catch-all sends them home. */
export function isOAuthLanding(location, { hasSession = false } = {}) {
  const pending = Boolean(sessionStore.pendingOAuthFlow());
  const q = new URLSearchParams(location.search);
  const carriesResult = q.has('code') || q.has('error') || q.has('error_description');
  if (pending) return location.pathname === '/auth/callback' || carriesResult;
  return location.pathname === '/auth/callback' && !hasSession;
}

function Gate() {
  const auth = useAuth();
  const location = useLocation();
  // Decided once per location: completing the callback consumes the pending
  // flow and creates a session, and re-deciding mid-flight would unmount
  // AuthCallback before it navigates away.
  const landing = React.useMemo(
    () => isOAuthLanding(location, { hasSession: auth.hasSession }),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [location.key],
  );
  if (landing) return <AuthCallback />;
  switch (auth.gate) {
    case GATE.loading: return <LoadingGate />;
    case GATE.onboarding: return <OnboardingFlow />;
    default: return <Shell />;
  }
}

export default function App() {
  return (
    // The root boundary: there was none anywhere until 2026-11-07, so any
    // render-time exception unmounted the whole application to a blank page.
    <ErrorBoundary label="The application">
      <AuthProvider>
        <Gate />
      </AuthProvider>
    </ErrorBoundary>
  );
}
