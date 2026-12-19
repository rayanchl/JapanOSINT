import React from 'react';
import { useParams, useSearchParams, useNavigate } from 'react-router-dom';
import apiUrl from '../../utils/apiUrl.js';
import { LuExternalLink, LuSearchX } from 'react-icons/lu';
import EntityTypeChip from '../ui/EntityTypeChip.jsx';
import { Page, Tabs, Toolbar, Segmented, Card, ErrorNotice, EmptyState, LoadingState } from '../ui/kit.jsx';
import { useEntity, MENTION_LIMIT } from '../../hooks/useSearch.js';
import EntityGraph from './EntityGraph.jsx';
import { IdentityBadge } from './identity.jsx';
import { isSafeUrl } from '../../utils/safeUrl.js';
import EntityBreaches from './EntityBreaches.jsx';
import SaveStarButton from '../saved/SaveStarButton.jsx';
import PinToCaseButton from '../cases/CasePickerSheet.jsx';

/** Resolve a /:type/lookup?q=value chip link to a concrete entity_id. */
function useResolvedId(type, id) {
  const [params] = useSearchParams();
  const lookup = id === 'lookup';
  const q = params.get('q');
  // The lookup's answer is stored with the (type, q) it answers, so a stale
  // answer never reads as the current one; a plain id needs no state at all.
  const lookupKey = `${type}\u0000${q}`;
  const [answer, setAnswer] = React.useState({ key: null, resolved: null, missing: false, error: null });
  const [attempt, setAttempt] = React.useState(0);
  React.useEffect(() => {
    if (!lookup || !q) return undefined;
    let live = true;
    (async () => {
      let next;
      // Only a search that answered with no match is "not found"; a refused
      // or failed search said nothing about the entity and reads as an error.
      try {
        const r = await fetch(apiUrl(`/api/entities/search?q=${encodeURIComponent(q)}&type=${encodeURIComponent(type)}&limit=1`));
        if (!r.ok) throw new Error(`HTTP ${r.status}`);
        const j = await r.json();
        if (!j || !Array.isArray(j.results)) throw new Error('unreadable response');
        next = j.results[0] ? { resolved: j.results[0].entity_id, missing: false, error: null } : { resolved: null, missing: true, error: null };
      } catch (e) { next = { resolved: null, missing: false, error: e?.message || 'request failed' }; }
      if (live) setAnswer({ key: `${lookupKey}\u0000${attempt}`, ...next });
    })();
    return () => { live = false; };
  }, [type, lookup, q, lookupKey, attempt]);
  const current = answer.key === `${lookupKey}\u0000${attempt}` ? answer : null;
  const resolved = lookup ? (current?.resolved ?? null) : id;
  const missing = lookup ? (!q || Boolean(current?.missing)) : false;
  const error = lookup ? (current?.error ?? null) : null;
  const retry = React.useCallback(() => setAttempt((n) => n + 1), []);
  return { resolved, missing, error, retry };
}

const back = (navigate) => ({ onClick: () => navigate(-1), label: 'Back' });

export default function EntityProfile() {
  const { type, id } = useParams();
  const navigate = useNavigate();
  const { resolved, missing, error, retry } = useResolvedId(type, id);
  const [tab, setTab] = React.useState('graph');

  if (error) {
    return (
      <Page back={back(navigate)} title="Entity lookup failed" badge={<EntityTypeChip type={type} />}>
        <ErrorNotice title="Could not look the entity up" error={error} onRetry={retry}>Not a statement that the entity does not exist.</ErrorNotice>
      </Page>
    );
  }
  if (missing) {
    return (
      <Page back={back(navigate)} title="Entity not found" badge={<EntityTypeChip type={type} />}>
        <EmptyState icon={<LuSearchX />} title="No entity with this value yet.">It may not have been extracted yet.</EmptyState>
      </Page>
    );
  }
  if (!resolved) {
    return <Page back={back(navigate)}><LoadingState label="Resolving…" /></Page>;
  }
  return <Loaded type={type} entityId={resolved} tab={tab} setTab={setTab} navigate={navigate} />;
}

const TABS = [
  { value: 'graph', label: 'Relationships' },
  { value: 'timeline', label: 'Timeline' },
  { value: 'breaches', label: 'Breaches' },
  { value: 'raw', label: 'Raw' },
];

function Loaded({ type, entityId, tab, setTab, navigate }) {
  const { profile, graph, mentions, depth, setDepth, loading, errors, placeholder } = useEntity(type, entityId);
  const name = profile?.value || entityId;

  return (
    <Page
      back={back(navigate)}
      badge={<EntityTypeChip type={type} />}
      title={loading ? 'Loading…' : name}
      subtitle={profile?.aliases?.length > 0 ? `Also known as ${profile.aliases.join(', ')}` : null}
      meta={profile?.mention_count != null ? `${profile.mention_count.toLocaleString()} mention${profile.mention_count === 1 ? "" : "s"}` : null}
      /* Save/pin take the name from this entity's own answer, never from an
       * earlier answer still on show while it loads. */
      actions={placeholder || loading ? null : (
        <>
          <SaveStarButton size="sm" item={{ kind: 'entity', refId: entityId, displayName: name, properties: { type } }} />
          <PinToCaseButton refType="entity" refId={entityId} label={name} />
        </>
      )}
      tabs={<Tabs label="Entity sections" value={tab} onChange={setTab} options={TABS} />}
    >
      {errors.profile && (
        <ErrorNotice title="Could not load this entity" error={errors.profile}>The fields below are missing, not empty.</ErrorNotice>
      )}

      {profile && (
        <div className="text-xs">
          <IdentityBadge identity={profile.identity ?? null} note={profile.identity_note} showNote />
        </div>
      )}

      {tab === 'graph' && (
        <div className="space-y-3">
          <Toolbar>
            <span className="text-xs text-osint-muted">Depth</span>
            <Segmented size="sm" label="Graph depth" value={depth} onChange={setDepth} options={[1, 2, 3].map((d) => ({ value: d, label: String(d) }))} />
          </Toolbar>
          {errors.graph ? (
            <ErrorNotice title="Could not load relationships" error={errors.graph}>Not the same as having none.</ErrorNotice>
          ) : (
            <EntityGraph graph={graph} rootId={entityId} />
          )}
        </div>
      )}

      {tab === 'timeline' && (
        <div className="space-y-2">
          {/* State the bound. useSearch.js requests ?limit=50, and this very
            * component already prints profile.mention_count in the header —
            * so a profile with 1,234 mentions showed 50 of them with nothing
            * saying so, while the true total sat a few lines above. Showing a
            * slice is allowed; showing it silently is not. */}
          {mentions.length > 0 && profile?.mention_count > mentions.length && (
            <div className="text-xs text-accent">
              Showing the {mentions.length} most recent of {profile.mention_count.toLocaleString()} mentions.
            </div>
          )}
          {/* The total lives on the profile, so when THAT request is the one
            * that failed the bound still has to be stated — just without a
            * denominator we do not have. */}
          {mentions.length >= MENTION_LIMIT && profile?.mention_count == null && (
            <div className="text-xs text-accent">
              Showing the {mentions.length} most recent mentions; the total is unknown
              {errors.profile ? ' (the profile request failed)' : ''}.
            </div>
          )}
          {errors.mentions && (
            <ErrorNotice title="Could not load the mention timeline" error={errors.mentions}>Not the same as having none.</ErrorNotice>
          )}
          {!errors.mentions && mentions.length === 0 && (
            <EmptyState title="No mentions.">No stored item mentions this entity yet.</EmptyState>
          )}
          {mentions.length > 0 && (
            <Card padded={false}>
              <ul className="divide-y divide-osint-border">
                {mentions.map((m, i) => (
                  <li key={i} className="px-3 py-2.5 space-y-0.5">
                    <div className="text-caption font-mono text-osint-muted">
                      {m.source_id} · {m.field} · {m.published_at || m.created_at}
                    </div>
                    <div className="text-sm text-osint-text">{m.title || m.surface || '(untitled)'}</div>
                    {m.summary && <div className="text-xs text-osint-muted">{m.summary}</div>}
                    {/* m.link is the mention's source URL, extracted from ingested
                      * collector data across every source — not a value this
                      * client generated. Gate to http(s) so a `javascript:` URI
                      * in an ingested record can't execute when clicked. */}
                    {m.link && isSafeUrl(m.link) && (
                      <a href={m.link} target="_blank" rel="noreferrer" className="inline-flex items-center gap-1 text-xs text-accent hover:underline">
                        Source <LuExternalLink size={11} aria-hidden="true" />
                      </a>
                    )}
                  </li>
                ))}
              </ul>
            </Card>
          )}
        </div>
      )}

      {tab === 'breaches' && <EntityBreaches type={type} entityId={entityId} />}

      {tab === 'raw' && (
        <pre className="text-xs font-mono text-osint-muted bg-osint-panel border border-osint-border rounded-card p-3 overflow-auto">
          {JSON.stringify(profile, null, 2)}
        </pre>
      )}
    </Page>
  );
}
