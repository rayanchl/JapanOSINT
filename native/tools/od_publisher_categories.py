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


if __name__ == '__main__':
    if sys.argv[1:2] == ['plan']:
        cmd_plan()
    else:
        raise SystemExit(__doc__)
