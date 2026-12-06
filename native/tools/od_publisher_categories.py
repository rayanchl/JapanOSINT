#!/usr/bin/env python3
"""Place the open-data portal rows the title rules could not, by the PUBLISHER'S OWN
classification (RA-14 remainder, 2026-12-06).

    python3 tools/od_publisher_categories.py plan                 # per table/platform counts
    python3 tools/od_publisher_categories.py fetch [--table T]    # fetch + cache metadata (polite, one host at a time)
    python3 tools/od_publisher_categories.py map [--table T]      # categories -> subjects, updates the evidence TSV
    python3 tools/od_publisher_categories.py apply                # write per-row .collector for the mapped rows

Unplaced rows are read through split_beats_by_theme.od_rows() (the first pass's code path):
rows with no explicit `.collector`. Platform and metadata key per row:
  socrata  /resource/<4x4>.json          -> api.us.socrata.com catalog ids=<..> (100 per call):
                                            classification.domain_category, categories, domain_tags
  ckan     datastore_search?resource_id= -> the host's package_search listing (all packages, with
                                            their resources) gives resource_id -> package groups/tags
  ods      /catalog/datasets/<id>/records -> the host's /catalog/datasets listing: metas.default.theme
  ckanhost package_search (a catalogue row, not a dataset) -> not placeable
Every response is cached under /tmp/od_cache/ (a rerun costs nothing). One host at a time, >= 0.3 s
between requests; a host that answers 429/403 is recorded in hosts.json and not retried; an unreachable
host is recorded as unreachable. Nothing is guessed for a row whose metadata was not obtained.
"""
import sys, os, re, json, time, hashlib, collections, datetime, urllib.parse, urllib.request, urllib.error
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import split_beats_by_theme as sb

CACHE = '/tmp/od_cache'
HERE = os.path.dirname(os.path.abspath(__file__))
EVID = os.path.join(HERE, '..', '..', 'docs', 'audit-2026-11-14', 'reaudit-2026-12-02', 'opendata-publisher-categories.tsv')
HOSTS = os.path.join(CACHE, 'hosts.json')
DELAY = 0.3
UA = 'JapanOSINT-od-categories/1.0 (open-data classification audit)'
SOC_RX = re.compile(r'/resource/([a-z0-9]{4}-[a-z0-9]{4})\.json')
ODS_RX = re.compile(r'/api/explore/v2\.1/catalog/datasets/([^/?]+)/(?:records|exports)')
CKAN_RX = re.compile(r'[?&]resource_id=([^&]+)')


def platform_of(r):
    u = r['url']
    m = SOC_RX.search(u)
    if m:
        return 'socrata', m.group(1), urllib.parse.urlsplit(u).netloc
    m = ODS_RX.search(u)
    if m:
        return 'ods', urllib.parse.unquote(m.group(1)), urllib.parse.urlsplit(u).netloc
    m = CKAN_RX.search(u)
    if m and 'datastore_search' in u:
        return 'ckan', m.group(1).lower(), urllib.parse.urlsplit(u).netloc
    if 'package_search' in u:
        return 'ckanhost', '', urllib.parse.urlsplit(u).netloc
    return 'unknown', '', urllib.parse.urlsplit(u).netloc


def unplaced():
    for r in sb.od_rows():
        if r['collector']:
            continue
        r['platform'], r['key'], r['host'] = platform_of(r)
        yield r


def cmd_plan():
    c = collections.Counter(); h = collections.Counter()
    for r in unplaced():
        c[(r['table'], r['platform'])] += 1
        h[(r['platform'], r['host'])] += 1
    for (t, p), n in sorted(c.items()):
        print(f'{t:18s} {p:9s} {n:6d}')
    print(f'total {sum(c.values())}; hosts {len(h)}')
    for (p, host), n in h.most_common(15):
        print(f'  {p:9s} {host:40s} {n}')


# ---------------------------------------------------------------- fetch layer
def load_hosts():
    try:
        return json.load(open(HOSTS))
    except Exception:
        return {}


def save_hosts(d):
    os.makedirs(CACHE, exist_ok=True)
    json.dump(d, open(HOSTS, 'w'), indent=1, sort_keys=True)


_last = [0.0]


def get(url, hosts):
    """Cached GET. Returns parsed JSON or None. Records blocked/unreachable hosts."""
    host = urllib.parse.urlsplit(url).netloc
    st = hosts.get(host)
    f = os.path.join(CACHE, hashlib.sha1(url.encode()).hexdigest() + '.json')
    if os.path.exists(f):
        try:
            return json.load(open(f))
        except Exception:
            pass
    if st and st['state'] in ('blocked', 'unreachable'):
        return None
    wait = DELAY - (time.time() - _last[0])
    if wait > 0:
        time.sleep(wait)
    _last[0] = time.time()
    req = urllib.request.Request(url, headers={'User-Agent': UA, 'Accept': 'application/json'})
    try:
        with urllib.request.urlopen(req, timeout=40) as resp:
            body = resp.read()
        j = json.loads(body)
    except urllib.error.HTTPError as e:
        code = e.code
        if code in (429, 403):
            hosts[host] = dict(state='blocked', code=code, url=url, date=str(datetime.date.today()))
        else:
            hosts.setdefault(host, dict(state='ok', errors=[]))
            hosts[host].setdefault('errors', []).append([code, url])
            hosts[host]['errors'] = hosts[host]['errors'][-5:]
        save_hosts(hosts)
        return None
    except Exception as e:
        hosts[host] = dict(state='unreachable', why=str(e)[:150], url=url, date=str(datetime.date.today()))
        save_hosts(hosts)
        return None
    json.dump(j, open(f, 'w'))
    return j


def socrata_meta(ids, hosts):
    out = {}
    ids = sorted(set(ids))
    for i in range(0, len(ids), 100):
        chunk = ids[i:i + 100]
        j = get('https://api.us.socrata.com/api/catalog/v1?limit=100&ids=' + ','.join(chunk), hosts)
        if j is None:
            print('socrata catalog batch failed', i, file=sys.stderr)
            if hosts.get('api.us.socrata.com', {}).get('state') == 'blocked':
                break
            continue
        for x in j.get('results', []):
            cl = x.get('classification', {})
            out[x['resource']['id']] = dict(cat=cl.get('domain_category') or '', cats=cl.get('categories') or [],
                                            tags=cl.get('domain_tags') or [], dom=x.get('metadata', {}).get('domain', ''))
        print(f'socrata {min(i+100,len(ids))}/{len(ids)}', file=sys.stderr)
    return out


def ckan_meta(host, hosts):
    """resource_id -> dict(groups, tags, org, pkg) from the host's whole package_search listing."""
    out = {}
    start = 0
    rows = 100
    total = None
    while total is None or start < total:
        j = get(f'https://{host}/api/3/action/package_search?rows={rows}&start={start}&sort=id+asc', hosts)
        if not j or not j.get('success'):
            return out if out else None
        res = j['result']
        total = res.get('count', 0)
        pk = res.get('results', [])
        if not pk:
            break
        for p in pk:
            info = dict(pkg=p.get('name', ''), groups=[g.get('title') or g.get('name') for g in p.get('groups', [])],
                        tags=[t.get('name') for t in p.get('tags', [])], org=(p.get('organization') or {}).get('title', ''))
            for rs in p.get('resources', []):
                out[(rs.get('id') or '').lower()] = info
        start += rows
        if start % 1000 == 0:
            print(f'ckan {host} {start}/{total}', file=sys.stderr)
    return out


def ods_meta(host, hosts):
    """dataset_id -> dict(theme, kw) from the host's catalogue listing."""
    out = {}
    offset = 0
    total = None
    while total is None or offset < total:
        j = get(f'https://{host}/api/explore/v2.1/catalog/datasets?limit=100&offset={offset}&select=dataset_id,metas', hosts)
        if not j:
            return out if out else None
        total = j.get('total_count', 0)
        rs = j.get('results', [])
        if not rs:
            break
        for d in rs:
            m = (d.get('metas') or {}).get('default') or {}
            out[d.get('dataset_id')] = dict(theme=m.get('theme') or [], kw=m.get('keyword') or m.get('keywords') or [])
        offset += 100
    return out


TABLE_ORDER = ['hp3b67_socrata', 'hp3b66_socrata', 'hp3b64_ods', 'hp3b65_ods', 'hp3b64_ckands', 'hp3b65_ckands',
               'hp3b66_ckands', 'hp3b63_euods', 'hp3b67_ckands', 'hp3b67_ods', 'hp3b66_ods', 'hp3b67_ckanhost']
BIG = 3000   # a listing bigger than this is read per row instead of whole


def served(r, hosts, ctx):
    """(category-as-served, tags-as-served, note) for one row; ('', '', note) when not obtained."""
    p, k, h = r['platform'], r['key'], r['host']
    st = hosts.get(h, {})
    if p == 'socrata':
        m = ctx['socrata'].get(k)
        if m is None:
            return '', '', 'no-metadata'
        cat = m['cat'] or '; '.join(m['cats'])
        return cat, '; '.join(m['tags']), ''
    if p == 'ckan':
        if h not in ctx['ckan']:
            ctx['ckan'][h] = ckan_listing_or_none(h, hosts)
        L = ctx['ckan'][h]
        if L is None:
            return '', '', hostnote(h, hosts)
        m = L.get(k.lower())
        if m is None:
            m = ckan_row(h, k, hosts)
        if m is None:
            return '', '', hostnote(h, hosts, 'no-metadata')
        return '; '.join(x for x in m['groups'] if x), '; '.join(x for x in m['tags'] if x), ''
    if p == 'ods':
        if h not in ctx['ods']:
            ctx['ods'][h] = ods_listing_or_none(h, hosts)
        L = ctx['ods'][h]
        if L is None:
            return '', '', hostnote(h, hosts)
        m = L.get(k)
        if m is None:
            m = ods_row(h, k, hosts)
        if m is None:
            return '', '', hostnote(h, hosts, 'no-metadata')
        return '; '.join(m['theme']) if isinstance(m['theme'], list) else str(m['theme']), '; '.join(m['kw']) if isinstance(m['kw'], list) else str(m['kw']), ''
    return '', '', 'not-a-dataset-row'


def hostnote(h, hosts, dflt='host-unreachable'):
    s = hosts.get(h, {}).get('state')
    if s == 'blocked':
        return f"host-blocked-{hosts[h]['code']}"
    if s == 'unreachable':
        return 'host-unreachable'
    return dflt


def ckan_listing_or_none(h, hosts):
    if hosts.get(h, {}).get('state') in ('blocked', 'unreachable'):
        return None
    j = get(f'https://{h}/api/3/action/package_search?rows=0', hosts)
    if not j or not j.get('success'):
        return {} if hosts.get(h, {}).get('state') not in ('blocked', 'unreachable') else None
    if j['result'].get('count', 0) > BIG:
        return {}
    return ckan_meta(h, hosts) or {}


def ckan_row(h, rid, hosts):
    if hosts.get(h, {}).get('state') in ('blocked', 'unreachable'):
        return None
    j = get(f'https://{h}/api/3/action/resource_show?id=' + urllib.parse.quote(rid), hosts)
    if not j or not j.get('success'):
        return None
    pid = j['result'].get('package_id')
    j = get(f'https://{h}/api/3/action/package_show?id=' + urllib.parse.quote(str(pid)), hosts)
    if not j or not j.get('success'):
        return None
    p = j['result']
    return dict(pkg=p.get('name', ''), groups=[g.get('title') or g.get('name') for g in p.get('groups', [])],
                tags=[t.get('name') for t in p.get('tags', [])], org=(p.get('organization') or {}).get('title', ''))


def ods_listing_or_none(h, hosts):
    if hosts.get(h, {}).get('state') in ('blocked', 'unreachable'):
        return None
    j = get(f'https://{h}/api/explore/v2.1/catalog/datasets?limit=1&select=dataset_id', hosts)
    if not j:
        return None
    if j.get('total_count', 0) > BIG:
        return {}
    return ods_meta(h, hosts) or {}


def ods_row(h, did, hosts):
    if hosts.get(h, {}).get('state') in ('blocked', 'unreachable'):
        return None
    j = get(f'https://{h}/api/explore/v2.1/catalog/datasets/{urllib.parse.quote(did)}?select=dataset_id,metas', hosts)
    if not j:
        return None
    m = (j.get('metas') or {}).get('default') or {}
    return dict(theme=m.get('theme') or [], kw=m.get('keyword') or m.get('keywords') or [])


def read_evidence():
    ev = {}
    if os.path.exists(EVID):
        for l in open(EVID, encoding='utf-8'):
            if l.startswith('#') or l.startswith('id\t'):
                continue
            f = l.rstrip('\n').split('\t')
            if len(f) >= 9:
                ev[f[0]] = f
    return ev


HEAD = ('# Publisher-served classification of the open-data portal rows the title rules left in their portal collector.\n'
        '# served_category/served_tags are as the publisher serves them (Socrata domain_category|categories, CKAN package groups,\n'
        '# ODS metas.default.theme); subject is assigned by tools/od_publisher_categories.py map (blank = left unplaced);\n'
        '# note: blank when obtained, else why not. Fetched with tools/od_publisher_categories.py fetch.\n'
        'id\ttable\tplatform\thost\tserved_category\tserved_tags\tsubject\tnote\tdate\n')


def write_evidence(ev):
    order = {t: i for i, t in enumerate(sb.OD_TABLES)}
    with open(EVID, 'w', encoding='utf-8') as f:
        f.write(HEAD)
        for k in sorted(ev, key=lambda k: (order.get(ev[k][1], 99), k)):
            f.write('\t'.join(ev[k]) + '\n')


def clean(s):
    return re.sub(r'[\t\r\n]+', ' ', s or '').strip()[:300]


def cmd_fetch(tables):
    hosts = load_hosts()
    ev = read_evidence()
    today = str(datetime.date.today())
    for t in tables:
        rows = [r for r in unplaced() if r['table'] == t]
        ctx = dict(socrata={}, ckan={}, ods={})
        if any(r['platform'] == 'socrata' for r in rows):
            ctx['socrata'] = socrata_meta([r['key'] for r in rows if r['platform'] == 'socrata'], hosts)
        # one host at a time: group rows by host
        rows.sort(key=lambda r: (r['host'], r['id']))
        n = got = 0
        for r in rows:
            c, tg, note = served(r, hosts, ctx)
            ev[r['id']] = [r['id'], t, r['platform'], r['host'], clean(c), clean(tg), ev.get(r['id'], [0] * 9)[6] if r['id'] in ev else '', note, today]
            n += 1
            got += bool(c)
        write_evidence(ev)
        print(f'{t}: {n} rows, {got} with a served category', file=sys.stderr)
    save_hosts(hosts)


if __name__ == '__main__':
    if sys.argv[1:2] == ['plan']:
        cmd_plan()
    elif sys.argv[1:2] == ['fetch']:
        a = sys.argv[2:]
        cmd_fetch(a[a.index('--table') + 1:a.index('--table') + 2] if '--table' in a else TABLE_ORDER)
    else:
        raise SystemExit(__doc__)
