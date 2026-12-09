/**
 * Popups for the world/scm-arcs-tv layers, on the shared kit (KV, Pill).
 *
 *   MalwareLinkDetail   'malware-links': one OBSERVED payload-host -> C2 link
 *                       (collectors/sources/world_c2_links.c). Shows the two
 *                       ends, the family, first/last seen and both evidence
 *                       records with their links.
 *   LiveTvDetail        'live-tv': an iptv-org channel at its broadcaster's HQ
 *                       (collectors/sources/world_live_tv.c). Shows how it was
 *                       placed and every stream; the header's Wall button
 *                       plays it (world/cameras/normalize.js STREAM_LAYERS).
 *   SupplySiteDetail    'supply-chain-facilities': a registry production site.
 *
 * Feature properties read back from MapLibre arrive with nested values
 * stringified, so arrays/objects are parsed back here (parseNested) and a value
 * that does not parse is shown as it came.
 */
import { KV, Pill } from '../../ui/kit.jsx';
import { isSafeUrl } from '../../../utils/safeUrl.js';

export function parseNested(v) {
  if (v == null) return null;
  if (typeof v === 'object') return v;
  if (typeof v !== 'string') return null;
  const s = v.trim();
  if (!(s.startsWith('{') || s.startsWith('['))) return null;
  try { return JSON.parse(s); } catch { return null; }
}

function ExtLink({ href, children }) {
  if (!href || !isSafeUrl(href)) return children ? <span>{children}</span> : null;
  return (
    <a href={href} target="_blank" rel="noopener noreferrer" className="text-accent hover:underline break-all">
      {children || href}
    </a>
  );
}

export function MalwareLinkDetail({ properties: p }) {
  const from = parseNested(p.from) || {};
  const to = parseNested(p.to) || {};
  const evidence = parseNested(p.evidence) || [];
  const fromUrl = parseNested(from.urlhaus_url) || {};
  const sample = parseNested(p.sample) || {};
  return (
    <div className="space-y-2">
      <div className="flex items-center gap-2">
        <span className="text-sm font-medium text-osint-text">{p.family || 'Malware link'}</span>
        <Pill tone="danger">observed</Pill>
      </div>
      <KV pairs={[
        ['From (served payload)', from.host || p.from_ip],
        ['URL', fromUrl.url],
        ['To (C2)', to.ip ? `${to.ip}${to.port ? `:${to.port}` : ''}` : p.to_ip],
        ['Sample sha256', p.sha256 || sample.sha256_hash],
        ['First seen', p.first_seen],
        ['Last seen', p.last_seen],
        ['Placement', p.geo_precision],
      ]} />
      {Array.isArray(evidence) && evidence.length > 0 && (
        <div className="space-y-1">
          <div className="text-[10px] uppercase tracking-wider text-osint-muted">Evidence</div>
          {evidence.map((e, i) => (
            <div key={`${e.source}-${e.record || i}`} className="text-xs">
              <Pill tone="neutral">{e.source}</Pill>{' '}
              <ExtLink href={e.link}>{e.record ? `#${e.record}` : 'record'}</ExtLink>
              {e.states && <span className="text-osint-muted"> — {e.states}</span>}
            </div>
          ))}
        </div>
      )}
      {p.basis && <p className="text-[11px] text-osint-muted">{p.basis}</p>}
    </div>
  );
}

export function LiveTvDetail({ properties: p }) {
  const streams = parseNested(p.streams) || [];
  const categories = parseNested(p.categories);
  return (
    <div className="space-y-2">
      <div className="flex items-center gap-2">
        <span className="text-sm font-medium text-osint-text">{p.name || p.id}</span>
        {p.geo_precision && <Pill tone="cyan" title={p.geo_basis || undefined}>{p.geo_precision}</Pill>}
      </div>
      <KV pairs={[
        ['Channel id', p.id],
        ['Country', p.country],
        ['Network', p.network],
        ['Categories', Array.isArray(categories) ? categories.join(', ') : null],
        ['Website', p.external_url ? <ExtLink href={p.external_url} /> : null],
        ['Wikidata', p.wikidata_items],
        ['HQ item', p.hq_item],
        ['Placement', p.geo_status],
      ]} />
      {Array.isArray(streams) && streams.length > 0 && (
        <div className="space-y-1">
          <div className="text-[10px] uppercase tracking-wider text-osint-muted">
            Streams ({streams.length})
          </div>
          {streams.map((s, i) => (
            <div key={s.url || i} className="text-xs flex flex-wrap items-center gap-1">
              {s.quality && <Pill tone="neutral">{s.quality}</Pill>}
              {(s.labels || []).map((l) => <Pill key={l} tone="warning">{l}</Pill>)}
              <ExtLink href={s.url}>{s.title || s.url}</ExtLink>
            </div>
          ))}
        </div>
      )}
      <p className="text-[11px] text-osint-muted">Source: iptv-org (public domain); placement: Wikidata.</p>
    </div>
  );
}

export function SupplySiteDetail({ properties: p }) {
  // The WD_* rows store each SPARQL binding flattened ("itemLabel.value");
  // an Open Supply Hub row carries plain fields.
  const v = (k) => {
    const x = p[`${k}.value`] ?? p[k];
    if (x && typeof x === 'object' && 'value' in x) return x.value;
    return typeof x === 'string' || typeof x === 'number' ? x : null;
  };
  const item = v('item');
  return (
    <div className="space-y-2">
      <span className="text-sm font-medium text-osint-text">{v('itemLabel') || p.name || p.title || item}</span>
      <KV pairs={[
        ['Kind', v('classLabel') || p.record_type],
        ['Country', v('countryLabel')],
        ['Operator', v('operatorLabel')],
        ['Owner', v('ownerLabel')],
        ['Products', v('productLabel')],
        ['Industry', v('industryLabel')],
        ['Since', v('inception')],
        ['Dissolved', v('dissolved')],
        ['Wikidata', item ? <ExtLink href={item} /> : null],
      ]} />
    </div>
  );
}
