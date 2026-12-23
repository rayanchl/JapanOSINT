import React, { useEffect, useState } from 'react';
import { NavLink, useLocation, useNavigate } from 'react-router';
import { LuPanelLeftClose, LuPanelLeftOpen, LuSun, LuMoon, LuLogOut } from 'react-icons/lu';
import { useAuth } from '../../auth/AuthContext.jsx';
import { WORKSPACE_NAV, TAB_BAR, visibleConsoleNav, groupBy } from './navConfig.js';
import { cx, ConfirmDialog, Toaster } from '../ui/kit.jsx';
import { useApi } from '../../hooks/useApi.js';
import { utcString } from '../../utils/time.js';
import { useT, navText, navGroupText } from '../../i18n/index.js';

const COLLAPSE_KEY = 'osint:sidebar-collapsed';

function readCollapsed() {
  try { return window.localStorage.getItem(COLLAPSE_KEY) === '1'; } catch { return false; }
}

/** Unread alert-events count for the Console tab and Alerts row badges. */
export function useUnreadCount() {
  const { data } = useApi('/api/alert-events/unread-count', { poll: 60_000 });
  if (!data) return 0;
  const n = data.unread ?? data.count ?? data.unread_count ?? 0;
  return Number.isFinite(Number(n)) ? Number(n) : 0;
}

/* UTC, labelled: every absolute time in the UI is UTC (owner's decision
 * 2026-12-12), so the clock is the same zone the timestamps are read against. */
function UTCClock({ className }) {
  const [time, setTime] = useState('');
  useEffect(() => {
    const update = () => setTime(utcString(new Date()));
    update();
    const t = setInterval(update, 1000);
    return () => clearInterval(t);
  }, []);
  return <span className={cx('font-mono text-[11px] text-osint-muted tabular-nums', className)}>{time}</span>;
}

function NavItem(row) {
  const { t } = useT();
  return <NavItemView {...row} label={navText(t, row)} subtitle={row.subtitle ? navText(t, row, 'subtitle') : row.subtitle} />;
}

function NavItemView({ to, end, label, icon: Icon, badge, collapsed, subtitle }) {
  return (
    <NavLink
      to={to}
      end={end}
      title={collapsed ? label : subtitle}
      className={({ isActive }) => cx(
        'flex items-center gap-2.5 rounded-md px-2 py-1.5 text-sm transition-colors relative',
        collapsed && 'justify-center px-0',
        isActive ? 'bg-accent/10 text-accent' : 'text-osint-muted hover:text-osint-text hover:bg-osint-panel',
      )}
    >
      {({ isActive }) => (
        <>
          <span className={cx('flex items-center justify-center w-7 h-7 rounded-md flex-shrink-0', isActive ? 'bg-accent/15' : 'bg-transparent')}>
            <Icon size={16} />
          </span>
          {!collapsed && <span className="truncate flex-1">{label}</span>}
          {badge > 0 && (
            <span className={cx('font-mono text-[10px] rounded-full bg-accent text-black px-1.5 min-w-[18px] text-center',
              collapsed && 'absolute -top-0.5 -right-0.5')}>
              {badge > 99 ? '99+' : badge}
            </span>
          )}
        </>
      )}
    </NavLink>
  );
}

function SectionHeader({ children, collapsed }) {
  if (collapsed) return <div className="h-px bg-osint-border my-2 mx-2" />;
  return <div className="px-2 pt-3 pb-1 font-mono text-[10px] font-semibold uppercase tracking-[0.12em] text-osint-muted">{children}</div>;
}

export default function AppShell({ children, theme, onToggleTheme, status }) {
  const auth = useAuth();
  const [collapsed, setCollapsed] = useState(readCollapsed);
  const [confirmOut, setConfirmOut] = useState(false);
  const unread = useUnreadCount();
  const location = useLocation();
  const navigate = useNavigate();

  useEffect(() => { try { window.localStorage.setItem(COLLAPSE_KEY, collapsed ? '1' : '0'); } catch { /* ignore */ } }, [collapsed]);

  const consoleRows = visibleConsoleNav(auth);
  const groups = groupBy(consoleRows);
  const isMap = location.pathname === '/';
  // On Search the phone top bar floats, transparent, over the page's warm
  // fade, so the fade reaches the top of the screen (the page pads its body
  // by the bar's height below md).
  const floatBar = location.pathname === '/search';
  const { t } = useT();

  return (
    <div className="h-screen w-screen flex bg-osint-bg text-osint-text overflow-hidden">
      {/* Sidebar (md+) */}
      <aside className={cx('hidden md:flex flex-col border-r border-osint-border bg-osint-surface flex-shrink-0 transition-[width] duration-200', collapsed ? 'w-14' : 'w-60')}>
        <div className={cx('flex items-center border-b border-osint-border h-12 px-3', collapsed ? 'justify-center' : 'justify-between')}>
          {!collapsed && (
            <NavLink to="/" className="font-mono text-base font-bold tracking-tight">
              <span>Japan</span><span className="text-accent">OSINT</span>
            </NavLink>
          )}
          <button type="button" onClick={() => setCollapsed((v) => !v)} className="text-osint-muted hover:text-osint-text" title={collapsed ? t('shell.expandSidebar') : t('shell.collapseSidebar')}>
            {collapsed ? <LuPanelLeftOpen size={16} /> : <LuPanelLeftClose size={16} />}
          </button>
        </div>

        <nav className="flex-1 overflow-y-auto px-2 py-1">
          <SectionHeader collapsed={collapsed}>{t('shell.workspace')}</SectionHeader>
          {WORKSPACE_NAV.map((r) => <NavItem key={r.to} {...r} collapsed={collapsed} />)}
          {groups.map((g) => (
            <React.Fragment key={g.group}>
              <SectionHeader collapsed={collapsed}>{navGroupText(t, g.group)}</SectionHeader>
              {g.rows.map((r) => <NavItem key={r.to} {...r} collapsed={collapsed} badge={r.badge === 'unread' ? unread : 0} />)}
            </React.Fragment>
          ))}
        </nav>

        <div className="border-t border-osint-border p-2 space-y-1.5">
          {!collapsed && status && (
            <div className="px-1 space-y-0.5">
              <div className="flex items-center gap-2 text-[11px]">
                {status.liveAvailable === false ? (
                  // No live stream on this server (native: no /ws). Nothing is
                  // disconnected; what the shell has is the stats poll.
                  <>
                    <span className={cx('w-2 h-2 rounded-full', status.sourcesError ? 'bg-amber-400' : 'bg-gray-500')} />
                    <span
                      className={status.sourcesError ? 'text-amber-400' : 'text-osint-muted'}
                      title={status.lastUpdate ? t('shell.lastPolled', { at: status.lastUpdate }) : ''}
                    >
                      {status.sourcesError ? t('shell.pollFailed') : t('shell.noLiveStream')}
                    </span>
                  </>
                ) : (
                  <>
                    <span className={cx('w-2 h-2 rounded-full', status.isConnected ? 'status-online pulse-live' : 'status-offline')} />
                    <span className={status.isConnected ? 'text-neon-green' : 'text-neon-red'}>{status.isConnected ? t('shell.live') : t('shell.disconnected')}</span>
                  </>
                )}
                <span className="text-osint-muted ml-auto font-mono" title={status.sourcesError || ''}>
                  {status.activeSources == null ? (status.sourcesError ? t('shell.sourcesUnavailable') : '—') : t('shell.sourcesOnline', { n: status.activeSources })}
                </span>
              </div>
              <UTCClock />
            </div>
          )}
          <div className={cx('flex items-center gap-1', collapsed ? 'flex-col' : 'justify-between')}>
            {!collapsed && (
              <div className="min-w-0 px-1">
                <div className="text-[11px] text-osint-text truncate font-mono" title={auth.accountEmail || ''}>{auth.accountEmail || t('shell.signedIn')}</div>
                <div className="text-[10px] text-osint-muted truncate" title={auth.tenantName || ''}>{auth.tenantName || ''}{auth.role ? ` · ${auth.role}` : ''}</div>
              </div>
            )}
            <div className="flex items-center gap-0.5">
              <button type="button" onClick={onToggleTheme} className="p-1.5 rounded text-osint-muted hover:text-accent" title={theme === 'dark' ? t('shell.toLight') : t('shell.toDark')} aria-label={t('shell.toggleTheme')}>
                {theme === 'dark' ? <LuSun size={14} /> : <LuMoon size={14} />}
              </button>
              <button type="button" onClick={() => setConfirmOut(true)} className="p-1.5 rounded text-osint-muted hover:text-neon-red" title={t('shell.disconnect')} aria-label={t('shell.disconnect')}>
                <LuLogOut size={14} />
              </button>
            </div>
          </div>
        </div>
      </aside>

      {/* Content */}
      <div className="flex-1 min-w-0 flex flex-col relative">
        {/* Phone top bar — the map draws its own chrome */}
        {!isMap && (
          <div className={cx('md:hidden flex items-center justify-between h-11 px-3 border-b flex-shrink-0',
            floatBar ? 'absolute inset-x-0 top-0 z-20 bg-transparent border-transparent' : 'border-osint-border bg-osint-surface')}>
            <NavLink to="/" className="font-mono text-sm font-bold"><span>Japan</span><span className="text-accent">OSINT</span></NavLink>
            <div className="flex items-center gap-2">
              <span className={cx('w-2 h-2 rounded-full', status?.isConnected ? 'status-online' : 'status-offline')} />
              <button type="button" onClick={onToggleTheme} className="text-osint-muted" aria-label={t('shell.toggleTheme')}>
                {theme === 'dark' ? <LuSun size={14} /> : <LuMoon size={14} />}
              </button>
            </div>
          </div>
        )}
        <main className="flex-1 relative overflow-hidden pb-14 md:pb-0">
          {children}
        </main>
      </div>

      {/* Phone tab bar */}
      <nav className="md:hidden fixed bottom-0 inset-x-0 h-14 border-t border-osint-border bg-osint-surface/95 backdrop-blur flex items-stretch z-[90]">
        {TAB_BAR.map((tab) => (
          <NavLink
            key={tab.to}
            to={tab.to}
            end={tab.end}
            className={({ isActive }) => cx('flex-1 flex flex-col items-center justify-center gap-0.5 text-[10px] relative',
              isActive || (tab.to === '/console' && location.pathname.startsWith('/console')) ? 'text-accent' : 'text-osint-muted')}
          >
            <tab.icon size={18} />
            {navText(t, tab)}
            {tab.badge === 'unread' && unread > 0 && (
              <span className="absolute top-1.5 right-1/4 font-mono text-[9px] rounded-full bg-accent text-black px-1 min-w-[16px] text-center">{unread > 99 ? '99+' : unread}</span>
            )}
          </NavLink>
        ))}
      </nav>

      <ConfirmDialog
        open={confirmOut}
        onClose={() => setConfirmOut(false)}
        onConfirm={() => { setConfirmOut(false); auth.signOut(); navigate('/'); }}
        title={t('shell.disconnectQ')}
        confirmLabel={t('shell.disconnect')}
        message={t('shell.disconnectMsg')}
      />
      <Toaster />
    </div>
  );
}
