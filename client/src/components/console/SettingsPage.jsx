import React, { useEffect, useState } from 'react';
import { Link } from 'react-router';
import { LuWifi, LuCircleCheck, LuCircleX, LuSun, LuMoon } from 'react-icons/lu';
import { api } from '../../api/client.js';
import { useAuth } from '../../auth/AuthContext.jsx';
import { savedStore } from '../../store/savedStore.js';
import { clearLayerCatalogCache } from '../../hooks/useLayerCatalog.js';
import { clearMapLayerCache } from '../../hooks/useMapLayers.js';
import { relativeTime, fmtAbs } from '../../utils/time.js';
import { useT, LOCALES } from '../../i18n/index.js';
import { useThemeValue, setTheme } from '../../utils/theme.js';
import {
  Page, Section, Row, Pill, Button, Segmented, ConfirmDialog,
  ErrorNotice, Collapse, toast,
} from '../ui/kit.jsx';

/**
 * Settings — port of the iOS `SettingsTab`.
 * Device-only preferences live in localStorage; server-side settings talk to:
 *   GET /api/health                       {status,timestamp}
 *   GET /api/sources/search               paged search (probe consent list)
 *   GET /api/status/:id                   one status row (probe consent lives on probeConsent)
 * Source schedules are not edited here: see the Scheduler and each source's page.
 */

export default function SettingsPage() {
  return (
    <Page title="Settings" subtitle="Backend, appearance and limits for this browser and this workspace.">
      <div className="grid gap-4 md:grid-cols-2">
        <div className="space-y-4">
          <BackendSection />
          <AppearanceSection />
          <DataCacheSection />
        </div>
        <div className="space-y-4">
          <CredentialsSection />
          <AccountSection />
        </div>
      </div>
    </Page>
  );
}

/* ---------------------------------------------------------------- backend */

const MIN_SPIN_MS = 500;

function BackendSection() {
  const [phase, setPhase] = useState('idle'); // idle | checking | live | failure
  const [result, setResult] = useState(null);
  const origin = typeof window !== 'undefined'
    ? (import.meta.env?.VITE_API_HOST ? `${window.location.protocol}//${import.meta.env.VITE_API_HOST}` : window.location.origin)
    : '';

  const check = async () => {
    setPhase('checking');
    const started = Date.now();
    let outcome;
    try {
      const r = await api.get('/api/health');
      outcome = { res: { ok: true, status: r?.status || 'unknown', timestamp: r?.timestamp || null, ms: Date.now() - started }, phase: 'live' };
    } catch (e) {
      outcome = { res: { ok: false, error: e }, phase: 'failure' };
    }
    // The spinner shows for at least half a second: a check that answers in
    // 40 ms looks like nothing happened otherwise.
    const wait = MIN_SPIN_MS - (Date.now() - started);
    if (wait > 0) await new Promise((r) => setTimeout(r, wait));
    setResult(outcome.res);
    setPhase(outcome.phase);
    setTimeout(() => setPhase('idle'), 5000);
  };

  return (
    <Section label="Backend">
      <Row label="API origin" hint="The web client always talks to the origin that served it (or VITE_API_HOST).">
        <span className="text-osint-text break-all text-left">{origin}</span>
      </Row>
      <div className="pt-2">
        <Button variant={phase === 'live' ? 'primary' : phase === 'failure' ? 'danger' : 'secondary'} busy={phase === 'checking'} onClick={check} className="w-full justify-start">
          {phase === 'live' ? <LuCircleCheck size={14} className="text-neon-green" /> : phase === 'failure' ? <LuCircleX size={14} /> : <LuWifi size={14} />}
          {phase === 'idle' && 'Check connection'}
          {phase === 'checking' && 'Checking…'}
          {phase === 'live' && 'Server live'}
          {phase === 'failure' && 'Connection failed'}
        </Button>
      </div>
      <Collapse open={!!result}>
        {result?.ok && (
          <div className="mt-2 rounded-md border border-osint-border bg-osint-bg p-2 space-y-1 text-xs">
            <div className="flex items-center justify-between"><span className="text-osint-muted font-semibold">Health response</span><Pill tone="success">HTTP 200 · {result.ms}ms</Pill></div>
            <div className="flex items-center justify-between"><span className="text-osint-muted">Status</span><Pill tone={result.status === 'ok' ? 'success' : 'warning'}>{result.status}</Pill></div>
            {result.timestamp && (
              <div className="flex items-center justify-between"><span className="text-osint-muted">Timestamp</span>
                <span className="font-mono text-right">{fmtAbs(result.timestamp)}<br /><span className="text-osint-muted">{relativeTime(result.timestamp)}</span></span>
              </div>
            )}
          </div>
        )}
        {result && !result.ok && <ErrorNotice error={result.error} title="Health check failed" className="mt-2" />}
      </Collapse>
    </Section>
  );
}

/* ------------------------------------------------------------- appearance */

function AppearanceSection() {
  const theme = useThemeValue();
  const { t, locale, setLocale } = useT();
  return (
    <Section label="Appearance">
      <Row label="Theme" hint="Situation-room dark (the iOS cyberpunk palette) or light.">
        <Segmented value={theme} onChange={setTheme}
          options={[{ value: 'dark', label: 'Dark' }, { value: 'light', label: 'Light' }]} />
      </Row>
      <Row label={t('settings.language')} hint={t('settings.languageHint')}>
        <Segmented value={locale} onChange={setLocale} options={LOCALES} />
      </Row>
      <Row label="Preview">
        <span className="flex items-center gap-1">{theme === 'dark' ? <LuMoon size={13} /> : <LuSun size={13} />}<span className="font-mono">{theme}</span></span>
      </Row>
    </Section>
  );
}

/* ------------------------------------------------------------ data & cache */

function countCache() {
  let layers = 0; let catalog = 0;
  try {
    for (let i = 0; i < sessionStorage.length; i += 1) {
      const k = sessionStorage.key(i);
      if (k && k.startsWith('useMapLayers:cache:')) layers += 1;
      // The catalogue key carries the workspace (useLayerCatalog:v2:<tenant>).
      if (k && k.startsWith('useLayerCatalog:v2')) catalog = 1;
    }
  } catch { /* blocked storage */ }
  return { layers, catalog };
}

function DataCacheSection() {
  const [cache, setCache] = useState(countCache);
  const [savedCount, setSavedCount] = useState(() => savedStore.all().length);
  const [confirm, setConfirm] = useState(null);
  useEffect(() => savedStore.subscribe((xs) => setSavedCount(xs.length)), []);

  const clearLayerCache = () => {
    // The same helpers sign-out uses: memory and storage, every workspace key.
    clearMapLayerCache();
    clearLayerCatalogCache();
    setCache(countCache());
    toast('Layer cache cleared — layers refetch on next map open', { tone: 'success' });
  };

  return (
    <Section label="Data & cache">
      <Row label="Cached layers" hint="Session cache of fetched layer features and the layer catalogue.">
        <span>{cache.layers} layer{cache.layers === 1 ? '' : 's'}{cache.catalog ? ' + catalogue' : ''}</span>
        <Button size="sm" variant="danger" disabled={!cache.layers && !cache.catalog} onClick={() => setConfirm('layers')}>Clear</Button>
      </Row>
      <Row label="Saved items" hint="Bookmarks kept in this browser only.">
        <span>{savedCount}</span>
        <Button size="sm" variant="danger" disabled={!savedCount} onClick={() => setConfirm('saved')}>Clear</Button>
      </Row>
      <Row label="Saved list"><Link to="/cases?tab=saved" className="text-accent hover:underline">Open ›</Link></Row>
      <ConfirmDialog
        open={confirm === 'layers'}
        onClose={() => setConfirm(null)}
        onConfirm={() => { setConfirm(null); clearLayerCache(); }}
        title="Clear cached layers?"
        confirmLabel="Clear and refetch"
        message="The cached layer features and catalogue are wiped from this tab and re-fetched from the backend the next time the map needs them."
      />
      <ConfirmDialog
        open={confirm === 'saved'}
        onClose={() => setConfirm(null)}
        onConfirm={() => { setConfirm(null); savedStore.clear(); toast('Saved items cleared'); }}
        title="Clear saved items?"
        confirmLabel={`Clear ${savedCount} items`}
        message="This removes every bookmark from this browser. Cases on the server are untouched."
      />
    </Section>
  );
}

/* ------------------------------------------------------------ credentials */

function CredentialsSection() {
  const auth = useAuth();
  return (
    <Section label="Credentials">
      <Row label="API keys (BYOK)" hint="Stored encrypted per workspace and used for this workspace's entity pivots. Scheduled collection runs on the platform keys.">
        <Link to="/console/api-keys" className="text-accent hover:underline">Open ›</Link>
      </Row>
      {auth.role === 'owner' && (
        <Row label="Key-edit policy" hint="Who, besides owner and admins, may edit this workspace's keys.">
          <Link to="/console/workspace" className="text-accent hover:underline">Workspace ›</Link>
        </Row>
      )}
    </Section>
  );
}

/* ---------------------------------------------------------------- account */

function AccountSection() {
  const auth = useAuth();
  const [confirm, setConfirm] = useState(false);
  return (
    <Section label="Account">
      {auth.accountEmail && <Row label="Signed in as"><span className="text-osint-text break-all">{auth.accountEmail}</span></Row>}
      {auth.tenantName && <Row label="Workspace">{auth.tenantName}</Row>}
      {auth.role && <Row label="Role"><Pill tone={auth.role === 'owner' ? 'accent' : 'neutral'}>{auth.role}</Pill></Row>}
      <Row label="Platform operator">
        {auth.isPlatformAdmin === null ? <span>unknown</span> : <Pill tone={auth.isPlatformAdmin ? 'accent' : 'neutral'}>{auth.isPlatformAdmin ? 'yes' : 'no'}</Pill>}
      </Row>
      <Row label={<span className="text-neon-red">Disconnect</span>} hint="Switch backend, workspace or account without reinstalling anything.">
        <Button variant="danger" size="sm" onClick={() => setConfirm(true)}>Disconnect</Button>
      </Row>
      <ConfirmDialog
        open={confirm}
        onClose={() => setConfirm(false)}
        onConfirm={() => { setConfirm(false); auth.signOut(); }}
        title="Disconnect?"
        confirmLabel="Disconnect"
        message="Signs you out and returns to the sign-in screen. Saved items and cached layers in this browser are kept."
      />
    </Section>
  );
}

