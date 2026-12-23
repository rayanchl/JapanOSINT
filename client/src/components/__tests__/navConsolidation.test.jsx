// The overlap consolidation: Saved + Cases + Saved searches are one
// destination (/cases), Inbox + Alerts + Timeline another (/console/alerts),
// each with its segment in ?tab=; the old URLs redirect; Workspace has no
// query builder and "Save as alert" lives on Search and Intel › Search; the
// per-source schedule mode is edited on the source's page only.
import React from 'react';
import { describe, it, expect, vi, afterEach, beforeEach } from 'vitest';
import { render, cleanup, screen, fireEvent, waitFor } from '@testing-library/react';
import { MemoryRouter, Routes, Route, useLocation } from 'react-router';

vi.mock('../../auth/AuthContext.jsx', () => ({
  useAuth: () => globalThis.__testAuth ?? {},
  useAuthOptional: () => globalThis.__testAuth ?? null,
}));
// The segment bodies are the existing pages, unchanged; here they are stubs so
// the test is about which one a URL selects.
vi.mock('../cases/CasesPage.jsx', () => ({ default: () => <div>body:cases</div> }));
vi.mock('../saved/SavedPage.jsx', () => ({ default: () => <div>body:saved</div> }));
vi.mock('../alerts/SavedSearchesPage.jsx', () => ({ default: () => <div>body:searches</div> }));
vi.mock('../alerts/AlertInboxPage.jsx', () => ({ default: () => <div>body:inbox</div> }));
vi.mock('../alerts/AlertsPage.jsx', () => ({ default: () => <div>body:rules</div> }));
vi.mock('../timeline/TimelinePage.jsx', () => ({ default: () => <div>body:timeline</div> }));

import { WORKSPACE_NAV, CONSOLE_NAV, TAB_BAR } from '../shell/navConfig.js';
import { SegmentRedirect } from '../shell/SegmentHub.jsx';
import CasesHubPage from '../cases/CasesHubPage.jsx';
import AlertsHubPage, { inferAlertsSegment } from '../alerts/AlertsHubPage.jsx';
import { saveAsAlertPath } from '../../utils/saveAsAlert.js';
import IntelPage from '../intel/IntelPage.jsx';
import WorkspacePage from '../console/WorkspacePage.jsx';
import { ScheduleModeControl } from '../sources/SourceDetailPage.jsx';

const realFetch = globalThis.fetch;
beforeEach(() => { globalThis.__testAuth = { role: 'analyst', memberships: [] }; });
afterEach(() => { cleanup(); globalThis.fetch = realFetch; delete globalThis.__testAuth; vi.restoreAllMocks(); });

function Where() { const l = useLocation(); return <div data-testid="where">{l.pathname}{l.search}</div>; }

/** The redirect and hub routes exactly as App.jsx declares them. */
function mount(at) {
  return render(
    <MemoryRouter initialEntries={[at]}>
      <Where />
      <Routes>
        <Route path="/cases" element={<CasesHubPage />} />
        <Route path="/console/alerts" element={<AlertsHubPage />} />
        <Route path="/saved" element={<SegmentRedirect to="/cases" tab="saved" />} />
        <Route path="/console/saved-searches" element={<SegmentRedirect to="/cases" tab="searches" />} />
        <Route path="/console/inbox" element={<SegmentRedirect to="/console/alerts" />} />
        <Route path="/timeline" element={<SegmentRedirect to="/console/alerts" tab="timeline" />} />
      </Routes>
    </MemoryRouter>,
  );
}
const where = () => screen.getByTestId('where').textContent;

describe('navigation model', () => {
  const to = (rows) => rows.map((r) => r.to);
  it('the workspace nav has no Saved or Timeline row', () => {
    expect(WORKSPACE_NAV.map((r) => r.label)).toEqual(['Map', 'Intel', 'Search', 'Cases', 'Entities']);
    expect(to(WORKSPACE_NAV)).toEqual(['/', '/intel', '/search', '/cases', '/entities']);
  });
  it('the console nav has one Alerts row, carrying the unread badge, and no Inbox or Saved searches row', () => {
    expect(to(CONSOLE_NAV)).not.toContain('/console/inbox');
    expect(to(CONSOLE_NAV)).not.toContain('/console/saved-searches');
    const alerts = CONSOLE_NAV.filter((r) => r.to === '/console/alerts');
    expect(alerts).toHaveLength(1);
    expect(alerts[0].badge).toBe('unread');
    expect(CONSOLE_NAV.filter((r) => r.badge === 'unread')).toHaveLength(1);
    expect(CONSOLE_NAV.find((r) => r.to === '/console/workspace').subtitle).not.toMatch(/quer/i);
    expect(CONSOLE_NAV.find((r) => r.to === '/console/settings').subtitle).not.toMatch(/schedul/i);
  });
  it('the Admin group has one Admin panel destination; database, scheduler and follow log live inside it', () => {
    const admin = CONSOLE_NAV.filter((r) => r.group === 'Admin');
    expect(admin.map((r) => r.to)).toEqual(['/console/admin']);
    expect(admin[0].requires).toBe('operator');
    expect(to(CONSOLE_NAV)).not.toContain('/console/database');
    expect(to(CONSOLE_NAV)).not.toContain('/console/scheduler');
    expect(to(CONSOLE_NAV)).not.toContain('/console/follow');
  });
  it('the tab bar is Map, Intel, Search, Cases and Console, every entry defined', () => {
    expect(TAB_BAR.every((t) => t && t.to && t.label && t.icon)).toBe(true);
    expect(to(TAB_BAR)).toEqual(['/', '/intel', '/search', '/cases', '/console']);
    expect(TAB_BAR[4].badge).toBe('unread');
  });
});

describe('Cases · Saved · Searches', () => {
  it('/cases opens the cases list; ?tab= selects the other segments', async () => {
    mount('/cases');
    expect(await screen.findByText('body:cases')).toBeTruthy();
    cleanup();
    mount('/cases?tab=saved');
    expect(await screen.findByText('body:saved')).toBeTruthy();
    cleanup();
    mount('/cases?tab=searches');
    expect(await screen.findByText('body:searches')).toBeTruthy();
  });
  it('choosing a segment writes it to the URL, and the default one clears it', async () => {
    mount('/cases');
    await screen.findByText('body:cases');
    fireEvent.click(screen.getByRole('tab', { name: 'Searches' }));
    expect(await screen.findByText('body:searches')).toBeTruthy();
    expect(where()).toBe('/cases?tab=searches');
    fireEvent.click(screen.getByRole('tab', { name: 'Cases' }));
    expect(await screen.findByText('body:cases')).toBeTruthy();
    expect(where()).toBe('/cases');
  });
  it('the old URLs land on their segment', async () => {
    mount('/saved');
    expect(await screen.findByText('body:saved')).toBeTruthy();
    expect(where()).toBe('/cases?tab=saved');
    cleanup();
    mount('/console/saved-searches');
    expect(await screen.findByText('body:searches')).toBeTruthy();
    expect(where()).toBe('/cases?tab=searches');
  });
  it('an unknown tab falls back to the cases list', async () => {
    mount('/cases?tab=nope');
    expect(await screen.findByText('body:cases')).toBeTruthy();
  });
});

describe('Inbox · Rules · Timeline', () => {
  it('/console/alerts opens the inbox; ?tab= selects rules and timeline', async () => {
    mount('/console/alerts');
    expect(await screen.findByText('body:inbox')).toBeTruthy();
    cleanup();
    mount('/console/alerts?tab=rules');
    expect(await screen.findByText('body:rules')).toBeTruthy();
    cleanup();
    mount('/console/alerts?tab=timeline');
    expect(await screen.findByText('body:timeline')).toBeTruthy();
  });
  it('the old URLs land on their segment, keeping their query', async () => {
    mount('/console/inbox');
    expect(await screen.findByText('body:inbox')).toBeTruthy();
    expect(where()).toBe('/console/alerts');
    cleanup();
    mount('/timeline?case_id=c7');
    expect(await screen.findByText('body:timeline')).toBeTruthy();
    expect(where()).toBe('/console/alerts?case_id=c7&tab=timeline');
  });
  it('a new-rule deep link without a tab is a Rules link, not the inbox', async () => {
    mount('/console/alerts?aoi=a1');
    expect(await screen.findByText('body:rules')).toBeTruthy();
    cleanup();
    mount('/console/alerts?new=1&mode=fts&q=kobe');
    expect(await screen.findByText('body:rules')).toBeTruthy();
    const p = (s) => new URLSearchParams(s);
    expect(inferAlertsSegment(p('case_id=c7'))).toBe('timeline');
    expect(inferAlertsSegment(p(''))).toBeNull();
  });
  it('leaving a segment drops that segment\'s parameters', async () => {
    mount('/console/alerts?tab=rules&new=1&q=kobe');
    await screen.findByText('body:rules');
    fireEvent.click(screen.getByRole('tab', { name: 'Timeline' }));
    expect(await screen.findByText('body:timeline')).toBeTruthy();
    expect(where()).toBe('/console/alerts?tab=timeline');
  });
});

describe('Save as alert (moved out of Workspace › Queries)', () => {
  it('builds the Rules deep link the alert editor reads', () => {
    expect(saveAsAlertPath({ mode: 'fts', q: ' kobe port ' })).toBe('/console/alerts?tab=rules&new=1&mode=fts&q=kobe+port');
    expect(saveAsAlertPath({ mode: 'llm', nl_query: 'phishing targeting JP banks' }))
      .toBe('/console/alerts?tab=rules&new=1&mode=llm&nl_query=phishing+targeting+JP+banks');
    // nl_query belongs to the llm mode only
    expect(saveAsAlertPath({ mode: 'fts', q: 'x', nl_query: 'y' })).toBe('/console/alerts?tab=rules&new=1&mode=fts&q=x');
  });

  const intel = (at) => render(<MemoryRouter initialEntries={[at]}><IntelPage /></MemoryRouter>);
  const stubFetch = () => { globalThis.fetch = vi.fn(async () => new Response(JSON.stringify({ data: [], page: { total: 0 }, meta: {} }), { status: 200, headers: { 'content-type': 'application/json' } })); };

  it('Intel › Search offers it for a committed full-text query, and as a semantic rule in semantic mode', () => {
    stubFetch();
    intel('/intel?view=search&q=kobe');
    expect(screen.getByRole('link', { name: /Save as alert/ }).getAttribute('href')).toBe('/console/alerts?tab=rules&new=1&mode=fts&q=kobe');
    cleanup();
    intel('/intel?view=search&mode=semantic&q=port+strike');
    expect(screen.getByRole('link', { name: /Save as alert/ }).getAttribute('href')).toBe('/console/alerts?tab=rules&new=1&mode=llm&nl_query=port+strike');
  });
  it('not before a query is committed, and not to a viewer (the server refuses the rule)', () => {
    stubFetch();
    intel('/intel?view=search');
    expect(screen.queryByRole('link', { name: /Save as alert/ })).toBeNull();
    cleanup();
    globalThis.__testAuth = { role: 'viewer' };
    intel('/intel?view=search&q=kobe');
    expect(screen.queryByRole('link', { name: /Save as alert/ })).toBeNull();
  });

  it('Workspace has no Queries tab', () => {
    globalThis.fetch = vi.fn(async () => new Response(JSON.stringify({ members: [], invites: [] }), { status: 200, headers: { 'content-type': 'application/json' } }));
    globalThis.__testAuth = { role: 'owner', canManageWorkspace: true, memberships: [] };
    render(<MemoryRouter><WorkspacePage /></MemoryRouter>);
    expect(screen.getByRole('tab', { name: 'Members' })).toBeTruthy();
    expect(screen.queryByRole('tab', { name: 'Queries' })).toBeNull();
    expect(screen.queryByText(/Save as alert/)).toBeNull();
  });
});

describe('per-source schedule mode (moved from Settings to the source page)', () => {
  it('PUTs the chosen mode for that source and reports it', async () => {
    const calls = [];
    globalThis.fetch = vi.fn(async (input, init = {}) => {
      calls.push({ url: typeof input === 'string' ? input : input.url, method: init.method || 'GET', body: init.body });
      return new Response('{}', { status: 200, headers: { 'content-type': 'application/json' } });
    });
    const onSaved = vi.fn();
    render(<ScheduleModeControl sourceId="jp src" mode={null} onSaved={onSaved} />);
    fireEvent.click(screen.getByRole('button', { name: 'Search only' }));
    await waitFor(() => expect(onSaved).toHaveBeenCalledWith('search_only'));
    expect(calls).toHaveLength(1);
    expect(calls[0].method).toBe('PUT');
    expect(new URL(calls[0].url, 'http://x').pathname).toBe('/api/sources/jp%20src/schedule');
    expect(JSON.parse(calls[0].body)).toEqual({ mode: 'search_only' });
  });
});
