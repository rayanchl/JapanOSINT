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
        if body[:2] == b'\x1f\x8b':
            import gzip
            body = gzip.decompress(body)
        try:
            j = json.loads(body)
        except ValueError:
            hosts[host] = dict(state='unreachable', why='not-json body (HTTP 200)', url=url, date=str(datetime.date.today()))
            save_hosts(hosts)
            return None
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
    j = trim(url, j)
    json.dump(j, open(f, 'w'))
    return j


def txt(x):
    """A CKAN title/name may be a multilingual dict: flatten to one string."""
    if isinstance(x, dict):
        return ' / '.join(str(v) for v in x.values() if v)
    return '' if x is None else str(x)


def _ods_one(d):
    m = (d.get('metas') or {}).get('default') or {}
    return dict(dataset_id=d.get('dataset_id'), metas=dict(default=dict(
        title=txt(m.get('title')), theme=m.get('theme'), keyword=m.get('keyword') or m.get('keywords'))))


def trim(url, j):
    """Cache only what the classification reads (full ODS / CKAN pages are ~1 MB per 100 rows)."""
    try:
        if '/api/explore/v2.1/catalog/datasets' in url:
            if 'results' in j:
                return dict(total_count=j.get('total_count'), results=[_ods_one(d) for d in j['results']])
            return _ods_one(j)
        if 'package_search' in url and j.get('success'):
            r = j['result']
            return dict(success=True, result=dict(count=r.get('count'), results=[dict(
                name=p.get('name'), groups=[dict(title=g.get('title'), name=g.get('name')) for g in p.get('groups') or []],
                tags=[dict(name=t.get('name')) for t in p.get('tags') or []],
                organization=dict(title=(p.get('organization') or {}).get('title')),
                resources=[dict(id=x.get('id')) for x in p.get('resources') or []]) for p in r.get('results') or []]))
        if 'api.us.socrata.com' in url:
            return dict(results=[dict(resource=dict(id=x['resource']['id']), classification=x.get('classification'),
                                      metadata=dict(domain=(x.get('metadata') or {}).get('domain'))) for x in j.get('results', [])])
    except Exception:
        pass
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
            info = dict(pkg=p.get('name', ''), groups=[txt(g.get('title')) or txt(g.get('name')) for g in p.get('groups', [])],
                        tags=[txt(t.get('name')) for t in p.get('tags', [])], org=txt((p.get('organization') or {}).get('title')))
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
        j = get(f'https://{host}/api/explore/v2.1/catalog/datasets?limit=100&offset={offset}', hosts)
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
    return dict(pkg=p.get('name', ''), groups=[txt(g.get('title')) or txt(g.get('name')) for g in p.get('groups', [])],
                tags=[txt(t.get('name')) for t in p.get('tags', [])], org=txt((p.get('organization') or {}).get('title')))


def ods_listing_or_none(h, hosts):
    if hosts.get(h, {}).get('state') in ('blocked', 'unreachable'):
        return None
    j = get(f'https://{h}/api/explore/v2.1/catalog/datasets?limit=1', hosts)
    if not j:
        return None
    if j.get('total_count', 0) > BIG:
        return {}
    return ods_meta(h, hosts) or {}


def ods_row(h, did, hosts):
    if hosts.get(h, {}).get('state') in ('blocked', 'unreachable'):
        return None
    j = get(f'https://{h}/api/explore/v2.1/catalog/datasets/{urllib.parse.quote(did)}', hosts)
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


# ---------------------------------------------------------------- publisher category -> subject
# The vocabulary is the first pass's (split_beats_by_theme.OD_SUBJECTS) plus any subject that >= 50 rows
# need. Rules are first-match over the FOLDED publisher category string (one category at a time; a row
# with several categories/groups is placed only when every category that maps agrees). Left unplaced on
# purpose: generic buckets ("Government", "Administrative", "City Services", "Other", "Uncategorized",
# a department or programme name, "Community", "Neighborhoods"), and mixed ones ("Health and Human
# Services", "Energy and Environment", "Government & Finance").
PUB_RULES = [
    ('transport', r'\b(transport|transit|traffic|roadway|roads?\b|streets?\b|highway|bridges?\b|aviation|airport|railroad|rail\b|'
                  r'railway|maritime|automobile|vehicle|trucking|bike|bicycl|pedestrian|pavement|mobilit|parking|fleet|'
                  r'public transit|movilidad|transporte|verkehr|mobilite|circulation|deplacement|trafic|voirie|trottinette)'),
    ('health', r'\b(health|salud|sante|sanidad|gesundheit|saude|medic|hospital|covid|disease|chronic|epidemi|vaccin|'
               r'behavioral risk|nutrition|mortality|wellness|wellbeing|well-being|clinical|pharma|sida|\bhiv\b|stds?\b|'
               r'opioid|mental|public health|health care|healthcare|ptsd|telehealth|laboratory surveillance)'),
    ('safety', r'\b(public safety|police|crime|law enforcement|fire\b|emergency|corrections|justice|judicial|court|'
               r'use of force|safety|securite|seguridad|sicherheit|sheriff|jail|prison|inmate|incident|911)'),
    ('education', r'\b(education|educaci|school|students?|teachers?|college|universit|learning|early childhood|'
                  r'enseignement|scolar|ecole|bildung|schule|educacao|escola|academic|assessment and accountability)'),
    ('environment', r'\b(environment|environnement|medio ambiente|umwelt|ambiente|natural resources?|climate|climat|'
                    r'weather|meteo|air quality|pollution|waste|recycl|dechet|residuos|forest|wildlife|biodiversit|'
                    r'conservation|sustainab|ecolog|nature\b|flood|lands, forests|fishing|aquaculture|mines and minerals)'),
    ('energy_utilities', r'\b(energy|energie|energia|electric|utilities|utility|power\b|gas\b|water\b|water resources|'
                         r'sewer|wastewater|stormwater|drainage|solar|pipeline|telecom|broadband|wireline|wireless|e-rate)'),
    ('culture', r'\b(culture|cultural|cultura|kultur|arts?\b|museum|library|libraries|recreation|parks?\b|sports?\b|'
                r'tourism|turismo|tourisme|heritage|historic|history|leisure|loisirs|literature|events?\b|festival|deporte|ocio)'),
    ('budget', r'\b(budget|finance|financial|financ|expenditures?|expenses|spending|revenue|payroll|procurement|purchasing|'
               r'contracts?\b|tax\b|taxation|fiscal|treasury|accounts?\b|audits?|presupuesto|haushalt|budgets?|salaries|'
               r'public accounts|liabilities|retirement systems?|pension|capital improvement|cip\b)'),
    ('economy', r'\b(economy|economic|economia|economie|wirtschaft|business|commerce|comercio|industry|industria|labor|labour|'
                r'employment|workforce|trabajo|empleo|jobs|trade|agriculture|agricultur|insurance|real estate|prosperity)'),
    ('government', r'\b(elections?|voting|voters?|politics|political|candidat|legislat|council)'),
    ('geo', r'\b(geospatial|geograph|gis\b|maps?\b|mapping|boundar|cartograph|base maps|shapefile|census geography|'
            r'statewide gis|cadastr|land records|territorial|ordenamiento|jurisdiction)'),
]
PUB_RULES = [(s, re.compile(r, re.I)) for s, r in PUB_RULES]
# categories that look like a subject by keyword but are NOT one (checked first)
PUB_NEVER = re.compile(r'^(other|others|uncategori[sz]ed|miscellaneous|general|government|city government|county government|'
                       r'local government|administrative|administration|city administration|county administration|services|'
                       r'community|neighborhoods?|city services|public services|agency|archive|reference|reference data|'
                       r'national|county|counties|cities|municipalities|dc|baltimore|los angeles|operations|performance|'
                       r'statistics|research and statistics|regulatory|information technology|human services|'
                       r'health and human services|health & human services|hhs|energy and environment|environment and energy|'
                       r'government & finance|government and finance|health and safety|healthy and safe community|'
                       r'public safety and health|state|federal|city|town|region|regional|sample \d+|test|see category tile)$', re.I)
# 'health and human services' & co are mixed on purpose; a keyword rule below must not rescue them


def pub_subject(served_cat, tags=''):
    """-> (subject or '', reason). Considers only the publisher CATEGORY/GROUP string, never tags or the title."""
    toks = [t.strip() for t in re.split(r';|\|', served_cat or '') if t.strip()]
    if not toks:
        return '', 'no-category'
    hits = set(); informative = False
    for t in toks:
        f = sb.od_fold(t)
        if PUB_NEVER.match(f):
            continue
        for subj, rx in PUB_RULES:
            if rx.search(f):
                hits.add(subj); break
    if not hits:
        return '', 'uninformative'
    if len(hits) > 1:
        return '', 'mixed'
    return hits.pop(), ''


def cmd_map(tables):
    ev = read_evidence()
    ns = collections.Counter()
    for k, f in ev.items():
        if tables and f[1] not in tables:
            continue
        if not f[4]:
            f[6] = ''
            continue
        s, why = pub_subject(f[4])
        f[6] = s
        if not s and not f[7]:
            f[7] = why
        elif s:
            f[7] = ''
        ns[(f[1], s or '(' + why + ')')] += 1
    write_evidence(ev)
    for (t, s), n in sorted(ns.items()):
        print(f'{t:18s} {s:20s} {n:6d}')


if __name__ == '__main__':
    if sys.argv[1:2] == ['plan']:
        cmd_plan()
    elif sys.argv[1:2] == ['map']:
        a = sys.argv[2:]
        cmd_map(a[a.index('--table') + 1:a.index('--table') + 2] if '--table' in a else [])
    elif sys.argv[1:2] == ['fetch']:
        a = sys.argv[2:]
        cmd_fetch(a[a.index('--table') + 1:a.index('--table') + 2] if '--table' in a else TABLE_ORDER)
    else:
        raise SystemExit(__doc__)
