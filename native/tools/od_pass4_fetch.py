#!/usr/bin/env python3
"""Pass 4, step B input: fetch the DESCRIPTION of every open-data row whose publisher serves no tags and no
category (pass 3 note `no-tags`), from the publisher's own API, and write them to a cache + an evidence TSV.

    python3 tools/od_pass4_fetch.py fetch      # fetch (cached under /tmp/od_desc, a rerun costs nothing)
    python3 tools/od_pass4_fetch.py dump       # write docs/.../opendata-pass4-descriptions.tsv from the cache

Where the description lives (as served; nothing is invented, a row whose metadata was not obtained stays blank):
  socrata  api.us.socrata.com/api/catalog/v1?ids=<4x4,...>  -> resource.name, resource.description
  ckan     <host>/api/3/action/resource_show?id= -> package_id; package_show?id= -> notes, title
  ods      <host>/api/explore/v2.1/catalog/datasets/<id>    -> metas.default.title / description
Polite: one request at a time per host, >= 0.3 s apart, hosts in parallel; a host answering 403/429 is not retried.
"""
import sys, os, re, json, time, hashlib, html, threading, collections, urllib.parse, urllib.request, urllib.error
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import od_publisher_tags as T
import od_publisher_categories as pc
import jo_tls  # THE TLS context for tools (CLAUDE.md rule 4): reaches what the engine reaches

CACHE = '/tmp/od_desc'
HERE = os.path.dirname(os.path.abspath(__file__))
EVD = os.path.join(HERE, '..', '..', 'docs', 'audit-2026-11-14', 'reaudit-2026-12-02', 'opendata-pass4-descriptions.tsv')
UA = pc.UA
_blocked = set()
_lock = threading.Lock()
_last = collections.defaultdict(float)


def get(url):
    f = os.path.join(CACHE, hashlib.sha1(url.encode()).hexdigest() + '.json')
    if os.path.exists(f):
        try:
            return json.load(open(f))
        except Exception:
            pass
    host = urllib.parse.urlsplit(url).netloc
    if host in _blocked:
        return None
    w = 0.3 - (time.time() - _last[host])
    if w > 0:
        time.sleep(w)
    _last[host] = time.time()
    req = urllib.request.Request(url, headers={'User-Agent': UA, 'Accept': 'application/json'})
    try:
        with urllib.request.urlopen(req, timeout=40, context=jo_tls.context()) as resp:
            body = resp.read()
        if body[:2] == b'\x1f\x8b':
            import gzip
            body = gzip.decompress(body)
        j = json.loads(body)
    except urllib.error.HTTPError as e:
        if e.code in (403, 429):
            _blocked.add(host)
        return None
    except Exception:
        return None
    os.makedirs(CACHE, exist_ok=True)
    json.dump(j, open(f, 'w'))
    return j


def txt(x):
    return pc.txt(x)


def rows_b():
    ev = T.read3()
    for r in pc.unplaced():
        e = ev.get(r['id'])
        if e and e[8] == 'no-tags':
            yield r


def clean_desc(s):
    s = html.unescape(re.sub(r'<[^>]+>', ' ', s or ''))
    return re.sub(r'\s+', ' ', s).strip()


def socrata_batch(rs):
    out = {}
    ids = sorted({r['key'] for r in rs})
    for i in range(0, len(ids), 100):
        j = get('https://api.us.socrata.com/api/catalog/v1?limit=100&ids=' + ','.join(ids[i:i + 100]))
        for x in (j or {}).get('results', []):
            re_ = x.get('resource', {})
            out[re_.get('id')] = (txt(re_.get('name')), clean_desc(txt(re_.get('description'))))
    miss = [i for i in ids if i not in out]       # EU-hosted Socrata domains live in the EU catalogue
    for i in range(0, len(miss), 100):
        j = get('https://api.eu.socrata.com/api/catalog/v1?limit=100&ids=' + ','.join(miss[i:i + 100]))
        for x in (j or {}).get('results', []):
            re_ = x.get('resource', {})
            out[re_.get('id')] = (txt(re_.get('name')), clean_desc(txt(re_.get('description'))))
    return out


def one_host(item):
    host, rs = item
    out = {}
    for r in rs:
        p, k = r['platform'], r['key']
        if p == 'ods':
            j = get(f'https://{host}/api/explore/v2.1/catalog/datasets/{urllib.parse.quote(k)}')
            if j:
                m = (j.get('metas') or {}).get('default') or {}
                out[r['id']] = (txt(m.get('title')), clean_desc(txt(m.get('description'))))
        elif p == 'ckan':
            j = get(f'https://{host}/api/3/action/resource_show?id=' + urllib.parse.quote(k))
            if j and j.get('success'):
                pid = j['result'].get('package_id')
                j = get(f'https://{host}/api/3/action/package_show?id=' + urllib.parse.quote(str(pid)))
                if j and j.get('success'):
                    pk = j['result']
                    out[r['id']] = (txt(pk.get('title')), clean_desc(txt(pk.get('notes'))))
    return out


def fetch_all():
    rs = list(rows_b())
    soc = [r for r in rs if r['platform'] == 'socrata']
    other = collections.defaultdict(list)
    for r in rs:
        if r['platform'] in ('ods', 'ckan'):
            other[r['host']].append(r)
    res = {}
    sb_ = socrata_batch(soc)
    for r in soc:
        if r['key'] in sb_:
            res[r['id']] = sb_[r['key']]
    with ThreadPoolExecutor(8) as ex:
        for o in ex.map(one_host, list(other.items())):
            res.update(o)
    return rs, res


def tab(s):
    return re.sub(r'[\t\r\n]+', ' ', s or '').strip()


def cmd_dump():
    rs, res = fetch_all()
    mine = {r['id'] for r in rs}
    keep = []                      # MERGE: description lines of rows outside this run are kept as they are
    if os.path.exists(EVD):
        for l in open(EVD, encoding='utf-8'):
            if l.startswith('#') or l.startswith('id\t'):
                continue
            if l.split('\t', 1)[0] not in mine:
                keep.append(l if l.endswith('\n') else l + '\n')
    with open(EVD, 'w', encoding='utf-8') as f:
        f.write('# Pass 4, group B: description of each open-data row whose publisher serves no tags and no category,\n'
                '# as served (CKAN notes, Socrata description, ODS metas.default.description; HTML stripped, first 600 chars).\n'
                '# blank = metadata not obtained (host refused / dataset not found). Tool: tools/od_pass4_fetch.py\n'
                'id\ttable\tplatform\thost\tpackage_title\tdescription\n')
        lines = [(r['table'], r['id'], '\t'.join([r['id'], r['table'], r['platform'], r['host'], tab(t)[:200], tab(d)[:600]]) + '\n')
                 for r in rs for t, d in [res.get(r['id'], ('', ''))]]
        lines += [(l.split('\t')[1], l.split('\t')[0], l) for l in keep]
        for _t, _i, l in sorted(lines, key=lambda x: (x[0], x[1])):
            f.write(l)
    got = sum(1 for r in rs if r['id'] in res and res[r['id']][1])
    print(f'rows {len(rs)}, with description {got}, title only {sum(1 for r in rs if r["id"] in res) - got}')
    print(collections.Counter(r['platform'] for r in rs if not (r['id'] in res and res[r['id']][1])))


if __name__ == '__main__':
    if sys.argv[1:2] in (['fetch'], ['dump']):
        cmd_dump()
    else:
        raise SystemExit(__doc__)
