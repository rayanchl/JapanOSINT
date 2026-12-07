#!/usr/bin/env python3
"""Pass 3: place the open-data portal rows that passes 1 (title) and 2 (publisher category) left
unplaced, by the publisher's own TAGS / KEYWORDS (CKAN package tags, Socrata domain_tags, OpenDataSoft
keywords) read together with its category, and by the dataset's own title.

    python3 tools/od_publisher_tags.py map                 # classify every unplaced row, write the evidence TSV
    python3 tools/od_publisher_tags.py plan-file P.tsv     # plan for `split_beats_by_theme.py apply|manifest P.tsv ...`
    python3 tools/od_publisher_tags.py sample N [seed]     # N random placed rows (title, category, tags, subject)

Inputs: the pass 2 evidence TSV (opendata-publisher-categories.tsv: category and tags as served, written by
`od_publisher_categories.py fetch`; this pass re-fetched the hosts pass 2 could not reach) and the rows' own
description (CKAN: the dataset title). Output: opendata-publisher-tags.tsv, one line per row examined
(subject blank = left unplaced, `basis` says which signal decided, `note` says why not).

Rules (precision over coverage; everything unmatched stays in its portal collector):
  * a row is placed only when the set of subjects named by ALL its matching tags is exactly one subject.
    Tags that name no subject (generic words, places, dates, format names, programme names) are ignored; two
    tags naming different subjects leave the row unplaced;
  * the subject must be consistent with the publisher's category: a category that itself names a subject
    (pass 2 `mixed` rows: "Education, culture and sport") restricts the answer to that set; a category
    that names nothing does not constrain it;
  * the dataset's own title (CKAN: the package title in the row's description) is run through the first pass's
    title rules; a title that names a DIFFERENT subject than the tags vetoes the row; a title that names the same
    subject is recorded as `tags+title`;
  * rows whose tags are empty are placed from the dataset title alone only when the first pass's title rules name
    a subject for the PACKAGE title (basis `pkg-title`); the first pass saw only the resource name;
  * generic buckets (Government, Administration, Other, Reference...) never decide a subject: pass 2's PUB_NEVER.
Subjects are the existing ones (split_beats_by_theme.OD_SUBJECTS); no subject is added.
"""
import sys, os, re, collections, datetime
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import split_beats_by_theme as sb
import od_publisher_categories as pc

HERE = os.path.dirname(os.path.abspath(__file__))
EVID3 = os.path.join(HERE, '..', '..', 'docs', 'audit-2026-11-14', 'reaudit-2026-12-02', 'opendata-publisher-tags.tsv')

# tag -> subject, first match per tag over the FOLDED tag. A plain word is a stem at a word start.
# Deliberately absent: station, gis, map, community, service(s), survey, age, race, pipe, property, permits,
# planning, water, internet, agro* (pass 2 filed agriculture under health; tags do not repeat that), tax.
T = lambda *p: re.compile(r'(?<![a-z0-9])(?:' + '|'.join(p) + r')', re.I)
TAG_RULES = [
    ('telecom', T(r'broadband', r'telecom', r'wi-?fi\b', r'\b5g\b', r'fib(er|re|ra)\b', r'mobile network', r'antenn')),
    ('transport', T(r'traffic', r'trafic', r'verkehr', r'roads?\b', r'roadway', r'vehicl', r'vehicul', r'fahrrad', r'^rad$', r'raddauer',
                    r'cycl', r'bicycl', r'bike', r'\bvelos?\b', r'parking', r'stationnement', r'parcometre', r'bus(es)?\b', r'autobus',
                    r'transit\b', r'gtfs', r'trams?\b', r'tramway', r'metro\b', r'subway', r'airport', r'aeroport', r'railway',
                    r'rail\b', r'train\b', r'ferry', r'mobili(?!ty|er)', r'movilidad', r'transport', r'signalisation',
                    r'headway', r'turn up and go', r'garaz', r'ridership', r'passenger',
                    r'автобус', r'метро', r'транспорт', r'маршрут', r'перевізники', r'道路', r'交通', r'バス', r'鉄道', r'駐車')),
    ('safety', T(r'polic', r'crimes?\b', r'crimen', r'criminal', r'arrests?\b', r'^fire$', r'firefight', r'bomberos', r'pompiers?',
                 r'emergency (management|response|service|call)', r'911', r'crash', r'collision', r'accident(?! and emergency)', r'justice', r'justicia', r'courts?\b', r'jail', r'prison',
                 r'inmate', r'detenus', r'deaths in custody', r'sheriff', r'public safety',
                 r'犯罪', r'消防', r'警察', r'火災')),
    ('health', T(r'health', r'sante\b', r'santé', r'salud', r'gesundheit', r'hospital', r'clinic', r'medical(?! subject)', r'coronavirus', r'vaccin', r'disease', r'\bhiv\b', r'cancer', r'diabet', r'epidemi', r'mortality', r'nursing home',
                 r'dental', r'pharmac', r'食品営業', r'病院', r'医療', r'保健', r'感染')),
    ('education', T(r'educaci', r'^education$', r'educacao', r'schul', r'school(?!-)', r'^ecoles?\b', r'escuela',
                    r'^students?$', r'estudiante', r'universit', r'college', r'degree', r'gymnasium', r'literacy', r'apprentis',
                    r'学校', r'大学', r'教育')),
    ('environment', T(r'weather', r'meteo', r'meteorolog', r'μετεωρολογ', r'καιρός', r'climat', r'cambio climatico', r'biodiversit',
                      r'pollution', r'air quality', r'qualite de l.air', r'dechets?', r'waste', r'abfall', r'residuos', r'recycl',
                      r'forest', r'foret', r'water quality', r'rainfall', r'precipitation', r'hidrolog', r'hydrolog',
                      r'umwelt', r'environment', r'environnement', r'ecolog', r'espace naturel', r'flood', r'環境', r'気象')),
    ('energy_utilities', T(r'energy', r'energie', r'energia', r'electricit', r'electric', r'^gas$', r'^gaz$', r'gaz naturel', r'reseau de gaz', r'gas pipe', r'pipeline',
                           r'substation', r'solar', r'\bwind\b', r'battery storage', r'distributed generator', r'ltds$',
                           r'long term development statement', r'sewer', r'wastewater', r'utilities', r'電力', r'下水', r'水道')),
    ('economy', T(r'^business', r'employment', r'empleo(?! publico)', r'emploi', r'unemployment', r'chomage', r'^jobs?$', r'econom',
                  r'wirtschaft', r'industry', r'industri', r'manufactur', r'consumer price', r'prezzi al consumo', r'inflation',
                  r'price index', r'経済', r'雇用', r'産業')),
    ('culture', T(r'librar', r'bibliothe', r'biblioteca', r'bibliotek', r'museum', r'musee', r'theat', r'cinema', r'touris', r'turism',
                  r'turistica', r'sports?\b', r'football', r'playground', r'^parks?$', r'recreation', r'heritage', r'patrimoine',
                  r'\bzoo\b', r'tierpark', r'festival', r'monument', r'cultur', r'観光', r'文化', r'スポーツ', r'公園', r'図書館')),
    ('budget', T(r'budget', r'presupuest', r'presupueto', r'haushaltsplan', r'proracun', r'^finances$', r'finances publiques', r'financial (report|statement)', r'compte financier', r'rapport financier', r'financier', r'financije', r'finanzen', r'^gastos', r'gastos diretos',
                 r'despesa', r'receita aberta', r'receita dados abertos', r'dados abertos receita', r'liquidacao', r'execucao orcamentaria', r'spending', r'expenditure', r'procurement', r'marches? publics?',
                 r'commande publique', r'licitaci', r'payroll', r'folha de pagamento', r'remuneraco', r'予算', r'決算')),
    ('government', T(r'election', r'elezion', r'eleccion', r'wahlen?$', r'^wahl$', r'referendum', r'^candidates?$', r'campaign (finance|spending|contributions)',
                     r'political contributions', r'^311$', r'^sj311$', r'san jose 311', r'311 montreal', r'city council', r'^council$', r'elus$', r'maires?$', r'deliberation',
                     r'actes administratifs', r'gestion de intereses', r'audiencias', r'lobby', r'legislat', r'parliament')),
    ('budget_tax', T(r'imposto', r'iptu', r'itbi', r'property tax', r'impuesto')),
    ('geo', T(r'cadastr', r'boundar', r'cartograph', r'openstreetmap', r'^osm$', r'lidar', r'altimetr', r'topograph',
              r'geoidf', r'geospatial', r'base-adresse', r'adresu registrs', r'adrešu reģistrs', r'zemes dienests', r'land registry', r'地図')),
    ('population', T(r'^population', r'bevolkerung', r'befolkning', r'folketal', r'indbygg', r'einwohner', r'demograph', r'demografi',
                     r'census', r'recensement', r'poblacion', r'popolazione', r'hauptwohn', r'altersklasse', r'altenquotient',
                     r'jugendquotient', r'wanderung', r'zuzug', r'wegzug', r'zuzuge', r'wegzuge', r'geburt', r'geborene', r'gestorbene',
                     r'sterbefall', r'erwerbsfahig', r'personenhaushalt', r'haushalte-mit', r'alleinerziehend', r'人口')),
    ('housing_planning', T(r'housing', r'logement', r'vivienda', r'wohnen', r'wohnung', r'urbanis', r'zoning', r'land use',
                           r'construction', r'building permit', r'permis de construire', r'imoveis', r'imovel', r'imobiliaria',
                           r'real estate', r'immobilier', r'inmueble', r'tenants?\b', r'住宅', r'都市計画')),
]


def tag_subject(tag):
    f = sb.od_fold(tag.strip())
    for subj, rx in TAG_RULES:
        if rx.search(f):
            return subj
    return ''


PKG_RX = re.compile(r'(?:of|from) dataset (.*?) on [\w.\-]+(?:\.|,| \(|$)')


def pkg_title(r):
    m = PKG_RX.search(r['desc'])
    return m.group(1) if m else ''


def cat_hits(served_cat):
    """subjects named by the publisher category (pass 2's rule, all categories), '' list when none."""
    hits = set()
    for t in [t.strip() for t in re.split(r';|\|', served_cat or '') if t.strip()]:
        f = sb.od_fold(t)
        if pc.PUB_NEVER.search(f):
            continue
        for subj, rx in pc.PUB_RULES:
            if rx.search(f):
                hits.add(subj)
    return hits


def b74_check(r, e, subj, tags, ch):
    """Batch 74 (Socrata) tag placements are DROPPED unless the dataset's own title and the publisher's labels
    back the tag (2026-12-07 hand read: a lone `housing` tag on a contractor-usage table, `school` on a meal
    payment table, `traffic` on a web-analytics table). -> note when dropped, '' when kept."""
    import od_pass4 as P4
    title = sb.od_title(r['name'])
    if pc.TITLE_VETO.search(sb.od_fold(title)):
        return 'title-vetoed'
    if not pc.confirmed(e[4] if e else '', title):
        return 'category-not-confirmed-by-title'
    cats = [x.strip() for x in re.split(r';|\|', e[4] if e else '') if x.strip()]
    if cats and all(pc.CAT_VETO.search(sb.od_fold(x)) for x in cats):
        return 'category-vetoed'
    th = P4.desc_subjects(title)
    if th and subj not in th:
        return 'tag-vs-title'
    n_tags = sum(1 for t in tags if tag_subject(t) == subj)
    if subj in th or subj in ch:
        return ''
    if n_tags >= 2 and not (e and e[4] and not ch):
        return ''           # two tags back it, unless the publisher's category exists and our rules cannot read it (Sanità, Seguretat)
    return 'one-tag-unbacked'


def classify(r, e):
    """-> (subject, basis, note). e = pass 2 evidence line (or None)."""
    cat = e[4] if e else ''
    tags = [t for t in re.split(r';\s*', e[5]) if t.strip()] if e else []
    ch = cat_hits(cat)
    # the pass-2 category rule is applied by the pass-2 tool; a single-subject category never reaches here
    pk = pkg_title(r)
    if pk.startswith('{'):
        pk = ''
    pkt = sb.od_subject(pk) if pk else None
    ts = collections.Counter(s for s in (tag_subject(t) for t in tags) if s)
    if not tags and not e:
        return '', '', 'no-evidence'
    if ts:
        if len(ts) > 1:
            return '', '', 'tags-disagree'
        subj = next(iter(ts))
        if ch and subj not in ch:
            return '', '', 'tag-vs-category'
        if len(ch) > 1 and sum(1 for t in tags if tag_subject(t)) < 2:
            return '', '', 'mixed-category-one-tag'
        if pkt and pkt != subj:
            return '', '', 'tag-vs-title'
        if subj not in sb.OD_SUBJECTS:      # budget_tax is a veto marker (a tax roll is not a housing table), never a subject
            return '', '', 'tax-tag'
        if r.get('base') == 'hp3b74_socrata':
            why = b74_check(r, e, subj, tags, ch)
            if why:
                return '', '', why
        return subj, 'tags+title' if pkt == subj else 'tags', ''
    if pkt and not (ch and pkt not in ch) and not tags:
        return pkt, 'pkg-title', ''
    if tags:
        return '', '', 'tags-name-no-subject'
    return '', '', e[7] if e and e[7] else 'no-tags'


HEAD3 = ('# Pass 3 (2026-12-06): publisher tags / keywords / domain_tags and the dataset title, for the open-data rows\n'
         '# passes 1 and 2 left unplaced. category/tags are as served (pass 2 evidence); subject blank = left unplaced;\n'
         '# basis = tags | tags+title | pkg-title | category (host re-fetched) ; note = why not placed. Tool: tools/od_publisher_tags.py\n'
         'id\ttable\tplatform\thost\tserved_category\tserved_tags\tsubject\tbasis\tnote\tdate\n')


def cmd_map():
    ev = pc.read_evidence()
    today = str(datetime.date.today())
    out = []
    notes = collections.Counter()
    placed = collections.Counter()
    for r in pc.unplaced():
        e = ev.get(r['id'])
        if r['platform'] == 'ckanhost':
            out.append([r['id'], r['table'], r['platform'], r['host'], '', '', '', '', 'not-a-dataset-row', today]); notes['catalogue'] += 1; continue
        # pass-2 category rule first (rows whose host was unreachable in pass 2 and has now been read)
        s, basis, note = '', '', ''
        if e and e[4]:
            ps, why = pc.pub_subject_for(e[4], sb.od_title(r['name']))
            if ps:
                s, basis = ps, 'category'
        if not s:
            s, basis, note = classify(r, e)
            if not s and e and e[7] and not e[5] and not e[4]:
                note = e[7]
        out.append([r['id'], r['table'], r['platform'], r['host'], (e[4] if e else ''), (e[5] if e else ''), s, basis, note, today])
        if s:
            placed[(s, basis)] += 1
        else:
            notes[note] += 1
    order = {t: i for i, t in enumerate(sb.OD_TABLES)}
    # MERGE: evidence of rows outside this run (earlier passes, rows since placed) is kept as it is
    mine = {l[0] for l in out}
    out += [f for k, f in read3().items() if k not in mine]
    out.sort(key=lambda f: (order.get(f[1], 99), f[0]))
    with open(EVID3, 'w', encoding='utf-8') as f:
        f.write(HEAD3)
        for l in out:
            f.write('\t'.join(pc.clean(x) if i in (4, 5) else x for i, x in enumerate(l)) + '\n')
    print('placed', sum(placed.values()))
    for (s, b), n in sorted(placed.items()):
        print(f'  {s:18s} {b:11s} {n}')
    print('unplaced', sum(notes.values()))
    for k, n in notes.most_common():
        print(f'  {k:28s} {n}')


def read3():
    ev = {}
    if os.path.exists(EVID3):
        for l in open(EVID3, encoding='utf-8'):
            if l.startswith('#') or l.startswith('id\t'):
                continue
            f = l.rstrip('\n').split('\t')
            if len(f) >= 10:
                ev[f[0]] = f
    return ev


def cmd_plan(out):
    ev = read3()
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


def cmd_sample(n, seed):
    import random
    ev = read3()
    names = {r['id']: r['name'] for r in pc.unplaced()}
    ids = sorted(k for k, f in ev.items() if f[6] and k in names)
    random.Random(seed).shuffle(ids)
    for k in ids[:n]:
        f = ev[k]
        print(f'{k}\t{f[6]}\t{f[7]}\t{names.get(k, "")[:110]}\t{f[4][:50]}\t{f[5][:100]}')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['map']:
        cmd_map()
    elif a[:1] == ['plan-file']:
        cmd_plan(a[1])
    elif a[:1] == ['sample']:
        cmd_sample(int(a[1]), int(a[2]) if len(a) > 2 else 20261206)
    else:
        raise SystemExit(__doc__)
