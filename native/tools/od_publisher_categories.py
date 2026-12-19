#!/usr/bin/env python3
"""Place the open-data portal rows the title rules could not, by the PUBLISHER'S OWN
classification (RA-14 remainder, 2026-12-06).

    python3 tools/od_publisher_categories.py plan                 # per table/platform counts
    python3 tools/od_publisher_categories.py fetch [--table T]    # fetch + cache metadata (polite, one host at a time)
    python3 tools/od_publisher_categories.py map [--table T]      # categories -> subjects, updates the evidence TSV
    python3 tools/od_publisher_categories.py plan-file P.tsv      # plan (id, table, collector|-, category) for
                                                                  # `split_beats_by_theme.py apply|manifest P.tsv ...`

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
import jo_tls  # THE TLS context for tools (CLAUDE.md rule 4): reaches what the engine reaches

CACHE = '/tmp/od_cache'
HERE = os.path.dirname(os.path.abspath(__file__))
EVID = os.path.join(HERE, '..', '..', 'docs', 'audit-2026-11-14', 'reaudit-2026-12-02', 'opendata-publisher-categories.tsv')
HOSTS = os.path.join(CACHE, 'hosts.json')
DELAY = 0.3
UA = 'Mozilla/5.0 (compatible; JapanOSINT-od-categories/1.1; open-data classification audit)'   # 1.0 without the Mozilla prefix drew 403s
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
        if r['placed']:
            continue
        r['platform'], r['key'], r['host'] = platform_of(r)
        yield r


def cmd_plan_counts():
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
        with urllib.request.urlopen(req, timeout=40, context=jo_tls.context()) as resp:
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
        if 'api.us.socrata.com' in url or 'api.eu.socrata.com' in url:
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
    # Socrata keeps the EU-hosted domains (dati.lombardia.it, transparenciacatalunya.cat, opendata.rdw.nl, ...) in a
    # separate catalogue: ids the US one does not know are asked of api.eu.socrata.com (batch 74, 2026-12-07).
    miss = [i for i in ids if i not in out]
    for i in range(0, len(miss), 100):
        chunk = miss[i:i + 100]
        j = get('https://api.eu.socrata.com/api/catalog/v1?limit=100&ids=' + ','.join(chunk), hosts)
        for x in (j or {}).get('results', []):
            cl = x.get('classification', {})
            out[x['resource']['id']] = dict(cat=cl.get('domain_category') or '', cats=cl.get('categories') or [],
                                            tags=cl.get('domain_tags') or [], dom=x.get('metadata', {}).get('domain', ''))
        print(f'socrata-eu {min(i+100,len(miss))}/{len(miss)}', file=sys.stderr)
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
               'hp3b66_ckands', 'hp3b63_euods', 'hp3b67_ckands', 'hp3b67_ods', 'hp3b66_ods', 'hp3b67_ckanhost',
               'hp3b74_socrata_1', 'hp3b74_socrata_2', 'hp3b74_socrata_3', 'hp3b74_socrata_4', 'hp3b74_socrata_5']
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
    ('telecom', r'(wireline|wireless|e-rate|broadband|telecom|rural health care|lifeline|internet access)'),
    ('transport', r'\b(transport|transit|traffic|roadway|roads?\b|roadside|streets?\b|highway|bridges?\b|aviation|airport|railroad|rail\b|'
                  r'railway|maritime|automobile|vehicle|trucking|bike|bicycl|pedestrian|pavement|mobilit|parking|fleet|'
                  r'movilidad|transporte|verkehr|mobilite|deplacement|trafic|voirie|routes?\b|bus et tram|trasporti|verkeer|'
                  r'montees voyageurs)|交通|道路|鉄道'),
    ('health', r'\b(health|salud|sante\b|sanidad|gesundheit|saude|sanitaire|medic|hospital|covid|disease|chronic|epidemi|vaccin|'
               r'behavioral risk|nutrition|mortality|wellness|wellbeing|well-being|clinical|pharma|hiv\b|stds?\b|'
               r'opioid|mental|ptsd|telehealth|laboratory surveillance|maladies?|infectieuses|saglik|sundhed|helse|'
               r'agricultur|agricol|landwirtschaft|agricultura|agroaliment|agro\b|food|nutri|drug|heart)|医療|健康|保健'),
    ('safety', r'\b(public safety|police|crime|law enforcement|fire\b|emergency|corrections|justice|justicia|judicial|court|'
               r'use of force|securite|seguridad|sicherheit|sheriff|jail|prison|inmate|911|safety countermeasures|community safety)|司法'),
    ('education', r'\b(education|educaci|uddannelse|istruzione|educacao|school|students?|teachers?|college|universit|learning|early childhood|'
                  r'enseignement|scolar|ecole|bildung|schule|escola|assessment and accountability|eleves|apprentis)|教育|学校|子育て'),
    ('environment', r'\b(environment(?!al utilities)|environnement|medio ambiente|umwelt|ambiente|natural resources?|climate|climat|'
                    r'weather|meteo|air quality|pollution|waste|recycl|dechet|residuos|forest|wildlife|biodiversit|'
                    r'conservation|sustainability|ecolog|nature\b|natuur|flood|lands, forests|fishing|aquaculture|'
                    r'mines and minerals|emisiones|emissions)|環境|気象'),
    ('energy_utilities', r'\b(energy|energie|energia|energi\b|electric|utilities|utility|power\b|gas\b|gaz\b|oil|water\b|'
                         r'sewer|wastewater|stormwater|drainage|solar|pipeline)|電力|水道'),
    ('economy', r'\b(economy|economic|economia|economie|economi|wirtschaft|business|commerce|comercio|industry|industria|labor\b|labour|'
                r'employment|workforce|trabajo|empleo|jobs|trade|insurance|prosperity|emploi|chomage|arbeit)|経済|雇用'),
    ('culture', r'\b(culture|cultural|cultura|cultuur|kultur|arts?\b|museum|librar|recreation|parks?\b|sports?\b|'
                r'tourism|turismo|turisme|tourisme|heritage|patrimoine|historic|history|leisure|loisirs|literature|events?\b|festival|deporte|ocio)|文化|観光|スポーツ'),
    ('budget', r'\b(budget|finance|financ|finanz|finanzas|expenditures?|expenses|spending|revenue|payroll|procurement|purchasing|'
               r'contracts?\b|tax\b|taxation|fiscal|treasury|audits?|presupuesto|haushalt|salaries|'
               r'public accounts|liabilities|retirement systems?|pension|commande publique|marches publics|contratacion|licitaci)|予算|決算'),
    ('government', r'\b(elections?|voting|voters?|politics|political|candidatura|legislat|council|citoyennete|democrati|'
                   r'institutions?\b|eleccion|wahl)'),
    ('geo', r'\b(geospatial|geograph|gis\b|geonb|geograf|maps?\b|mapping|boundar|cartograph|base maps|shapefile|census geography|'
            r'statewide gis|cadastr|land records|ordenamiento|jurisdiction|plats)|地図'),
    ('population', r'^(population|populations|demographics?|demography|demographic|census|population and demographics|bevolkerung|'
                   r'poblacion|popolazione|demografie|bevolkerung, demografie)$|人口'),
    ('housing_planning', r'\b(housing|logement|vivienda|wohnen|urbanis|urbanism|town planning|spatial planning|city planning|'
                         r'land use|zoning|permit|building|property|properties|real estate|construction|amenagement|planning|'
                         r'development services|code compliance|blight|infraestructuras)|住宅|都市計画|^住まい$'),
]
PUB_RULES = [(sub, re.compile(r, re.I)) for sub, r in PUB_RULES]
# generic buckets and departments: never a subject, whatever keyword they contain
PUB_NEVER = re.compile(r'^(other|others|uncategori[sz]ed|miscellaneous|general|government|city government|county government|'
                       r'local government|administrative|administration|city administration|county administration|services|'
                       r'community|neighborhoods?|city services|public services|agency|archive|reference|reference data|'
                       r'national|county|counties|cities|municipalities|dc|baltimore|los angeles|operations|performance|'
                       r'statistics|research and statistics|regulatory|information technology|human services|'
                       r'health and human services|health & human services|hhs|energy and environment|environment and energy|'
                       r'government & finance|government and finance|health and safety|healthy and safe community|'
                       r'built environment|population and housing|environmental utilities|city infrastructure & service requests|'
                       r'state|federal|city|town|region|regional|sample \d+|test|see category tile)$|^territoire|^territory|curtin cultural makathon|administra.*financ|financ.*administra|gouvernement et finances|ekonomija i financije|banca y finanzas', re.I)
# Subjects beyond the first pass's (telecom, population, housing_planning) live in split_beats_by_theme.OD_SUBJECTS;
# each shipped only because >= NEW_MIN rows needed it.
NEW_MIN = 50

# Batch 74 (2026-12-07), found by the hand read of the Socrata catalogue's own categories: a placement is
# DROPPED (the row stays in its portal collector) when the dataset's title says it is not what its portal's
# category bucket says -- Colombian transparency-law documents (publication scheme, classified-information
# index, information-asset registers) filed under whatever department publishes them -- or when the category
# is a department/permit bucket rather than a subject. Only ever removes a placement.
TITLE_VETO = re.compile(r'esquema de publicacion|informacion (clasificada|reservada)|(clasificada|reservada) y (clasificada|reservada)|'
                        r'activos? de (la )?informacion|registros? de activos|transferencia documental|cuadro_? ?clasificacion|'
                        r'tabla de retencion|inventario documental|plan (anual )?de adquisicion|^apps\b|divipola|pensionados|^trd\b|^contratacion\b|'
                        r'codebook|crosswalk|facturacion|well (application )?permit|community districts', re.I)
# A broad portal-bucket category places a row only when the dataset's own TITLE carries a word of that
# subject (hand reads 2026-12-07: "Ordenamiento Territorial" held a hardware-store list and a road network,
# "Business" an alcohol-free-schools map, "Finance & ..." a hearing-report table). (category regex, title regex)
CAT_CONFIRM = [
    (r'^ordenamiento territorial$', r'catastr|cartogr|limite|parcel|predial|geograf|zonific|uso del suelo|poligon|mapa|shape|division|barrio|vereda|capa\b|perimetro|sector|manzana'),
    (r'^vivienda, ciudad y territorio$', r'vivienda|habitacion|inmueble|predio|barrio|urban|subsidio|hogar|construc|licencia|lote|catastr|asentamiento|propiedad|propiedades|legaliz|deficit|estrato|ocupacion'),
    (r'^(business|business and economy|economic development|economy|trabajo|community (&|and) economic development|michigan economic development corporation)$',
     r'business|econom|commerc|empresa|employ|\bjobs?\b|trade|industr|licen|wage|gdp|sales|income|labou?r|workforce|vendor|bidder|compan|corporat|filing|ucc|real estate|retail|tourism|empleo|trabajo|ocupa|desempleo|salari|venta|renaissance|zone|bond|loan|permit|startup|tax|lodging|rental|notary|beverage|handle|commission'),
    (r'^(finance|city financial data|finance application|auditor|revenue (&|and) expense|public accounts|tax and revenue)$',
     r'budget|financ|tax|revenue|expens|payment|spend|fund|bond|salar|payroll|presupuest|\bcost|levy|apprais|assess|valu|price|fiscal|contract|account|\bbills?\b|debt|treasur|retire|pension|allocation|disburse|sale|expenditure|credit|deposit|loan'),
    (r'^(seguridad y defensa|justicia y derecho|legal (&|and) judicial)$',
     r'crim|homicid|justic|polic|court|juridic|jurisprud|defens|delit|violen|seguridad|\bcase|\bcaso|proceso|fire|emergenc|\bcall|offense|arrest|sheriff|armad|desmoviliz|hearing|defender|judicial|tutela|conciliac|penal|carcel|inpec|victim|incident|casa de justicia|tiro|militar|\barma|investigation|custody|tribunal|sentenc|inmate'),
    (r'^(recreation and culture|natural and cultural resources|recreation|arts, culture and history|community and culture)$',
     r'park|recreat|swim|pool|sport|cultur|museum|librar|festival|\bart\b|arts|music|trail|golf|field|playground|heritage|histor|lectura|deport|cancha|escenario|event|tourism|zoo|fair|theat|cine|marriage|pension|camp|beach|boat'),
    (r'^(natural resources (&|and) environment|natural resources|environment|environment and natural resources|sustainability|fishing and aquaculture|nature and environment|environmental services)$',
     r'environment|water|\bair\b|climate|waste|recycl|pollut|emission|forest|wildlife|habitat|\btrees?\b|species|\bfish|marine|wetland|river|lake|flood|storm|energy|conserv|soil|natural|ecolog|tide|\bwave|sea level|litter|contamin|storage tank|monitor|enforcement|sustain|permit|radioact|gas\b|green|bay|coast|ocean|hazard|risk|vulnerab'),
    (r'^public safety( and preparedness)?$',
     r'crim|polic|\bfire|emergenc|\bcalls?\b|offense|arrest|homicid|shoot|overdose|\bems\b|crash|incident|sheriff|911|dispatch|officer|enforcement|violence|theft|\bforce|jail|court|cadet|collision|response|preparedness|hazard|safety|firearm|gun|prison|inmate|victim|investigation|disaster|rescue|outreach'),
    (r'^transportation$',
     r'\bmta\b|transit|\bbus|\brail|road|highway|traffic|\btoll|vehicle|speed|driver|licen|crossing|airport|aeropuerto|aviation|\bbike|bicycl|pedestrian|ferry|vessel|\bport|parking|street|\blane|signal|semaf|bridge|route|fleet|taxi|crash|train|subway|gtfs|paratransit|thruway|cdta|nyct|lirr|dmv|motor|truck|freight|mobility|intersection|comparendo|transport|runt|inmoviliz|despacho|carga|mile|vision zero|bart\b|ridership|passenger'),
    (r'^(roadway data|roadside data)$', r'road|width|speed|lane|pavement|surface|traffic|median|shoulder|curb|route|highway|hawaii|\btt\d|bridge|sign\b|guardrail'),
    (r'^(agricultura y desarrollo rural|agriculture)$',
     r'agro|agric|cultiv|produc|cosecha|pecuari|ganad|rendimiento|evaluacion|cafe|arroz|panela|cerdo|bovin|porcin|asociacion|campesin|siembra|finca|alimento|leche|pesca|fruta|vacun|predios|animal|farm|rural|plantas|semillas'),
    (r'^(housing (&|and) development|housing and infrastructure|zoning (&|and) property|real estate|land use|building and development|housing|planning, zoning|development services|property (&|and) assessments|facilities and planning|housing and real estate)$',
     r'hous|dwell|propert|parcel|zoning|zone|\bplan|permit|build|construct|\bland\b|real estate|tax roll|assess|vacant|residen|\brent|\bhome|neighbo|develop|inspection|\bcode|violation|\bsales?\b|\blot|apartment|subsid|\bunits?\b|design|district|\bsite|tenant|evict|condo|mortgage|blight|abandon|demoli|historic|reservation|unhoused|homeless|canal|permits|cases'),
]
CAT_CONFIRM = [(re.compile(c, re.I), re.compile(t, re.I)) for c, t in CAT_CONFIRM]
# a title with fewer than two words of four letters or more ("layer_1", "Zip Code", "Vendor") confirms nothing
def _opaque(title):
    return len([w for w in re.split(r'[^a-z]+', title) if len(w) >= 4]) < 2


def confirmed(served_cat, title):
    """False when a broad bucket category is not backed by the title (see CAT_CONFIRM)."""
    t = sb.od_fold(title)
    if _opaque(t):
        return False
    toks = [sb.od_fold(x.strip()) for x in re.split(r';|\|', served_cat or '') if x.strip()]
    for crx, trx in CAT_CONFIRM:
        if any(crx.search(x) for x in toks) and not trx.search(t):
            return False
    return True


CAT_VETO = re.compile(r'^(finance (&|and) operations|permits? (&|and) licen[cs]ing|legislacio-justicia|urbanisme-infraestructures)$', re.I)


def pub_subject(served_cat):
    """-> (subject or '', reason). Considers only the publisher CATEGORY/GROUP string, never tags or the title."""
    toks = [t.strip() for t in re.split(r';|\|', served_cat or '') if t.strip()]
    if not toks:
        return '', 'no-category'
    hits = set()
    for t in toks:
        f = sb.od_fold(t)
        if PUB_NEVER.search(f):
            continue
        for subj, rx in PUB_RULES:
            if rx.search(f):
                hits.add(subj)
    if not hits:
        return '', 'uninformative'
    if len(hits) > 1:
        return '', 'mixed'
    return hits.pop(), ''


def pub_subject_for(served_cat, title):
    """pub_subject with the batch-74 drop-only checks (TITLE_VETO, CAT_VETO, CAT_CONFIRM) that need the title."""
    s, why = pub_subject(served_cat)
    if s and (TITLE_VETO.search(sb.od_fold(title)) or
              all(CAT_VETO.search(sb.od_fold(t.strip())) for t in re.split(r';|\|', served_cat) if t.strip())):
        return '', 'vetoed'
    if s and not confirmed(served_cat, title):
        return '', 'category-not-confirmed-by-title'
    return s, why


def cmd_map(tables):
    ev = read_evidence()
    ns = collections.Counter()
    names = {r['id']: r['name'] for r in sb.od_rows()} if tables else {}   # titles: only for a scoped run
    for k, f in ev.items():
        if tables and f[1] not in tables:
            continue
        if not f[4]:
            f[6] = ''
            continue
        s, why = pub_subject_for(f[4], sb.od_title(names[k])) if k in names else pub_subject(f[4])
        f[6] = s
        if not s and not f[7]:
            f[7] = why
        elif s:
            f[7] = ''
        ns[(f[1], s or '(' + why + ')')] += 1
    write_evidence(ev)
    for (t, s), n in sorted(ns.items()):
        print(f'{t:18s} {s:20s} {n:6d}')


def cmd_plan(out):
    """Every row of the 12 tables (apply/manifest need all of them): the mapped ones get <table>_<subject>."""
    ev = read_evidence()
    ok = set(sb.OD_SUBJECTS)
    n = collections.Counter()
    with open(out, 'w') as f:
        for r in sb.od_rows():
            e = ev.get(r['id'])
            key = '-'
            if not r['placed'] and e and e[6] in ok:
                key = sb.od_key(r, e[6])
                n[(r['base'], e[6])] += 1
            f.write(f"{r['id']}\t{r['table']}\t{key}\t{r['cat']}\n")
    for (t, s_), c in sorted(n.items()):
        print(f'{t:18s} {s_:18s} {c:6d}')
    print('rows to place:', sum(n.values()))


if __name__ == '__main__':
    if sys.argv[1:2] == ['plan']:
        cmd_plan_counts()
    elif sys.argv[1:2] == ['plan-file']:
        cmd_plan(sys.argv[2])
    elif sys.argv[1:2] == ['map']:
        a = sys.argv[2:]
        cmd_map(a[a.index('--table') + 1:a.index('--table') + 2] if '--table' in a else [])
    elif sys.argv[1:2] == ['retry-hosts']:
        # forget blocked/unreachable verdicts (pass 3: retried with the 1.1 user agent)
        hs = load_hosts()
        for h in [h for h, v in hs.items() if v['state'] != 'ok']:
            del hs[h]
        save_hosts(hs)
    elif sys.argv[1:2] == ['fetch']:
        a = sys.argv[2:]
        cmd_fetch(a[a.index('--table') + 1:a.index('--table') + 2] if '--table' in a else TABLE_ORDER)
    else:
        raise SystemExit(__doc__)
