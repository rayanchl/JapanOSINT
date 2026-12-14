import React from 'react';
import { useParams, useSearchParams, useNavigate } from 'react-router-dom';
import apiUrl from '../../utils/apiUrl.js';
import { entityVisual } from '../../utils/entityVisuals.js';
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

export default function EntityProfile() {
  const { type, id } = useParams();
  const navigate = useNavigate();
  const { resolved, missing, error, retry } = useResolvedId(type, id);
  const [tab, setTab] = React.useState('graph');

  if (error) {
    return (
      <div className="p-8 text-sm text-red-400" role="alert">
        Could not look the entity up: {error}.{' '}
        <button type="button" onClick={retry} className="underline text-gray-300 hover:text-gray-100">Retry</button>
      </div>
    );
  }
  if (missing) {
    return <div className="p-8 text-sm text-gray-500">Entity not found. It may not have been extracted yet.</div>;
  }
  if (!resolved) {
    return <div className="p-8 text-sm text-gray-500">Resolving…</div>;
  }
  return <Loaded type={type} entityId={resolved} tab={tab} setTab={setTab} navigate={navigate} />;
}

function Loaded({ type, entityId, tab, setTab, navigate }) {
  const { profile, graph, mentions, depth, setDepth, loading, errors, placeholder } = useEntity(type, entityId);
  const v = entityVisual(type);

  return (
    <div className="h-full overflow-auto p-4">
      <div className="max-w-4xl mx-auto space-y-4">
        <button type="button" onClick={() => navigate(-1)} className="text-xs text-gray-500 hover:text-gray-300">
          ← back
        </button>

        <div className="flex items-baseline gap-3">
          <span className={`px-2 py-0.5 rounded border text-xs ${v.color}`}>{v.label}</span>
          <h1 className="text-lg font-semibold text-gray-100">
            {loading ? 'Loading…' : (profile?.value || entityId)}
          </h1>
          {profile && (
            <span className="text-xs text-gray-500">
              {profile.mention_count} mention{profile.mention_count === 1 ? '' : 's'}
            </span>
          )}
          {/* Save/pin take the name from this entity's own answer, never from
            * an earlier answer still on show while it loads. */}
          {!placeholder && !loading && (
            <span className="ml-auto flex items-center gap-1">
              <SaveStarButton size="sm" item={{ kind: 'entity', refId: entityId, displayName: profile?.value || entityId, properties: { type } }} />
              <PinToCaseButton refType="entity" refId={entityId} label={profile?.value || entityId} />
            </span>
          )}
        </div>

        {errors.profile && (
          <div className="rounded border border-red-500/40 bg-red-500/10 px-3 py-2 text-xs text-red-300">
            Could not load this entity ({errors.profile}) — the fields below are missing, not empty.
          </div>
        )}

        {profile && (
          <div className="text-xs">
            <IdentityBadge identity={profile.identity ?? null} note={profile.identity_note} showNote />
          </div>
        )}

        {profile?.aliases?.length > 0 && (
          <div className="text-xs text-gray-500">aliases: {profile.aliases.join(' · ')}</div>
        )}

        <div className="flex gap-1 border-b border-osint-border">
          {['graph', 'timeline', 'breaches', 'raw'].map((t) => (
            <button
              key={t}
              type="button"
              onClick={() => setTab(t)}
              className={`px-3 py-1.5 text-sm ${tab === t ? 'text-neon-cyan border-b-2 border-neon-cyan' : 'text-gray-500 hover:text-gray-300'}`}
            >
              {t === 'graph' ? 'Relationships' : t === 'timeline' ? 'Timeline' : t === 'breaches' ? 'Breaches' : 'Raw'}
            </button>
          ))}
        </div>

        {tab === 'graph' && (
          <div className="space-y-2">
            <div className="flex items-center gap-2 text-xs text-gray-500">
              depth:
              {[1, 2, 3].map((d) => (
                <button
                  key={d}
                  type="button"
                  onClick={() => setDepth(d)}
                  className={`px-2 py-0.5 rounded border ${depth === d ? 'text-neon-cyan border-neon-cyan/40' : 'border-osint-border hover:text-gray-300'}`}
                >
                  {d}
                </button>
              ))}
            </div>
            {errors.graph ? (
              <div className="rounded border border-red-500/40 bg-red-500/10 px-3 py-2 text-xs text-red-300">
                Could not load relationships ({errors.graph}). Not the same as having none.
              </div>
            ) : (
              <EntityGraph graph={graph} rootId={entityId} />
            )}
          </div>
        )}

        {tab === 'timeline' && (
          <ul className="space-y-2">
            {/* State the bound. useSearch.js requests ?limit=50, and this very
              * component already prints profile.mention_count in the header —
              * so a profile with 1,234 mentions showed 50 of them with nothing
              * saying so, while the true total sat a few lines above. Showing a
              * slice is allowed; showing it silently is not. */}
            {mentions.length > 0 && profile?.mention_count > mentions.length && (
              <li className="text-xs text-amber-400/80 pb-1">
                Showing the {mentions.length} most recent of {profile.mention_count.toLocaleString()} mentions.
              </li>
            )}
            {/* The total lives on the profile, so when THAT request is the one
              * that failed the bound still has to be stated — just without a
              * denominator we do not have. */}
            {mentions.length >= MENTION_LIMIT && profile?.mention_count == null && (
              <li className="text-xs text-amber-400/80 pb-1">
                Showing the {mentions.length} most recent mentions; the total is unknown
                {errors.profile ? ' (the profile request failed)' : ''}.
              </li>
            )}
            {errors.mentions && (
              <li className="rounded border border-red-500/40 bg-red-500/10 px-3 py-2 text-xs text-red-300">
                Could not load the mention timeline ({errors.mentions}). Not the same as having none.
              </li>
            )}
            {!errors.mentions && mentions.length === 0 && (
              <li className="text-sm text-gray-600">No mentions.</li>
            )}
            {mentions.map((m, i) => (
              <li key={i} className="rounded border border-osint-border bg-osint-surface p-2">
                <div className="text-xs text-gray-500">
                  {m.source_id} · {m.field} · {m.published_at || m.created_at}
                </div>
                <div className="text-sm text-gray-200">{m.title || m.surface || '(untitled)'}</div>
                {m.summary && <div className="text-xs text-gray-400 mt-0.5">{m.summary}</div>}
                {/* m.link is the mention's source URL, extracted from ingested
                  * collector data across every source — not a value this
                  * client generated. Gate to http(s) so a `javascript:` URI
                  * in an ingested record can't execute when clicked. */}
                {m.link && isSafeUrl(m.link) && (
                  <a href={m.link} target="_blank" rel="noreferrer" className="text-xs text-neon-cyan hover:underline">
                    source ↗
                  </a>
                )}
              </li>
            ))}
          </ul>
        )}

        {tab === 'breaches' && <EntityBreaches type={type} entityId={entityId} />}

        {tab === 'raw' && (
          <pre className="text-xs text-gray-400 bg-black/20 rounded p-3 overflow-auto">
            {JSON.stringify(profile, null, 2)}
          </pre>
        )}
      </div>
    </div>
  );
}
