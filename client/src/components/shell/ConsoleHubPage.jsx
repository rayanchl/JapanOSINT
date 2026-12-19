import React, { useState } from 'react';
import { Link } from 'react-router-dom';
import { useAuth } from '../../auth/AuthContext.jsx';
import { visibleConsoleNav, groupBy } from './navConfig.js';
import { useUnreadCount } from './AppShell.jsx';
import { Page, Section, Row, Button, ConfirmDialog, cx } from '../ui/kit.jsx';
import { useT, navText, navGroupText } from '../../i18n/index.js';

/**
 * The Console hub — the phone's fourth tab on iOS (`ConsoleHub`). On wide
 * screens the sidebar already lists every destination; this page still
 * serves as the landing for `/console` and carries the account section.
 */
export default function ConsoleHubPage() {
  const auth = useAuth();
  const unread = useUnreadCount();
  const [confirmOut, setConfirmOut] = useState(false);
  const groups = groupBy(visibleConsoleNav(auth));
  const { t } = useT();

  return (
    <Page title={t('console.title')} subtitle={t('console.subtitle')}>
      {groups.map((g) => (
        <Section key={g.group} label={navGroupText(t, g.group)} padded={false}>
          <ul className="divide-y divide-osint-border">
            {g.rows.map((r) => (
              <li key={r.to}>
                <Link to={r.to} className="flex items-center gap-3 px-3 py-2.5 hover:bg-osint-panel">
                  <span className="flex items-center justify-center w-7 h-7 rounded-md bg-accent/10 text-accent flex-shrink-0">
                    <r.icon size={15} />
                  </span>
                  <span className="min-w-0 flex-1">
                    <span className="block text-sm font-medium text-osint-text">{navText(t, r)}</span>
                    <span className="block text-[11px] text-osint-muted">{navText(t, r, 'subtitle')}</span>
                  </span>
                  {r.badge === 'unread' && unread > 0 && (
                    <span className="font-mono text-[10px] rounded-full bg-accent text-black px-1.5">{unread}</span>
                  )}
                  <span className="text-osint-muted">›</span>
                </Link>
              </li>
            ))}
          </ul>
        </Section>
      ))}

      <Section label={t('console.account')}>
        {auth.accountEmail && <Row label={t('console.signedInAs')}>{auth.accountEmail}</Row>}
        {auth.tenantName && <Row label={t('console.workspace')}>{auth.tenantName}{auth.role ? ` · ${auth.role}` : ''}</Row>}
        <Row label={<span className="text-neon-red">{t('shell.disconnect')}</span>} hint={t('console.disconnectHint')}>
          <Button variant="danger" size="sm" onClick={() => setConfirmOut(true)}>{t('shell.disconnect')}</Button>
        </Row>
      </Section>

      <ConfirmDialog
        open={confirmOut}
        onClose={() => setConfirmOut(false)}
        onConfirm={() => { setConfirmOut(false); auth.signOut(); }}
        title={t('shell.disconnectQ')}
        confirmLabel={t('shell.disconnect')}
        message={t('shell.disconnectMsg')}
      />
      <div className={cx('h-4')} />
    </Page>
  );
}
