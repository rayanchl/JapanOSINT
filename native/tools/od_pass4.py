#!/usr/bin/env python3
"""Pass 4: place open-data portal rows that passes 1-3 left unplaced.

    python3 tools/od_pass4.py map                 # classify groups A and B, write opendata-pass4.tsv
    python3 tools/od_pass4.py plan-file P.tsv     # plan for `split_beats_by_theme.py apply|manifest P.tsv ...`
    python3 tools/od_pass4.py sample A|B N SEED   # N random placed rows of a group (for the by-hand read)
    python3 tools/od_pass4.py tags                # most frequent tags of group A that name no subject (rule authoring)

Group A: rows whose publisher tags named no subject under pass 3's mapping (note `tags-name-no-subject`).
  Rule: pass 3's TAG_RULES widened by TAG_RULES4 below; the SAME agreement rules as pass 3 (every tag that names a
  subject must name the same one; the subject must lie inside the publisher category's subjects; a category naming
  several subjects needs two agreeing tags; a package title naming another subject vetoes; generic words never decide).
Group B: rows whose publisher serves no tags and no category (note `no-tags`). Rule: keyword rules DESC_RULES on the
  dataset title + description as served (od_pass4_fetch.py; CKAN notes, Socrata description, ODS description). A row is placed
  only when exactly ONE subject's keywords occur (count >= 1 distinct keyword) and no other subject's keyword occurs
  anywhere in title+description; the title rules of pass 1 (the row's own name) may only confirm, never contradict.
No LLM and no per-row judgement: the placement is a pure function of the served text and the rules in this file.
"""
import sys, os, re, collections, datetime, random
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import split_beats_by_theme as sb
import od_publisher_categories as pc
import od_publisher_tags as T

HERE = os.path.dirname(os.path.abspath(__file__))
DOC = os.path.join(HERE, '..', '..', 'docs', 'audit-2026-11-14', 'reaudit-2026-12-02')
EVID4 = os.path.join(DOC, 'opendata-pass4.tsv')
EVD = os.path.join(DOC, 'opendata-pass4-descriptions.tsv')

R = lambda *p: re.compile(r'(?<![a-z0-9])(?:' + '|'.join(p) + r')', re.I)

# ---------------------------------------------------------------- group A: extra tag -> subject rules (folded tags)
TAG_RULES4 = [
    ('telecom', R(r'openwifi', r'wifi', r'connectivit', r'telephon', r'cell tower', r'cell site', r'mobile phone', r'smartphone')),
    ('transport', R(r'micromobil', r'taxis?\b', r'covoiturage', r'carsharing', r'car sharing', r'autoroute', r'aviation',
                    r'oepnv', r'opnv', r'nahverkehr', r'haltestell', r'fahrzeug', r'scooter', r'trottinette', r'carretera', r'rodovia',
                    r'^transito$', r'trafego', r'tarifas? (de )?transporte', r'public transport', r'transports? (en commun|public)',
                    r'horaires? (de )?(bus|train)', r'timetable', r'peage', r'\btoll', r'logistic')),
    ('safety', R(r'防犯', r'救急', r'civil protection', r'protection civile', r'protezione civile', r'disaster', r'desastre',
                 r'seguranca publica', r'seguridad publica', r'sicurezza', r'securite publique', r'bombeiros', r'vigili del fuoco',
                 r'incendio', r'wildfire', r'homicid', r'delito', r'delincu', r'criminalit', r'kriminal', r'polizei', r'gendarmerie',
                 r'carabinieri', r'tribunal', r'gericht', r'justiz', r'judiciaire', r'judicial', r'disaster', r'sinistre')),
    ('health', R(r'saglik', r'hastalik', r'sanidad', r'sanitari', r'saude', r'salute', r'gezondheid', r'ziekenhuis', r'hopital',
                 r'pandemi', r'patient', r'paciente', r'medicament', r'medicin', r'nutrition', r'obesit', r'suicid', r'tobacco', r'tabac', r'ambulance', r'enfermer', r'infirmi',
                 r'emergency care', r'accident and emergency', r'a&e\b', r'病気', r'健診', r'健康')),
    ('education', R(r'enseignement', r'ensino', r'ensenanza', r'scuol[ae]', r'istruzione', r'onderwijs', r'bildung', r'hochschul',
                    r'teachers?\b', r'enseignant', r'docentes?\b', r'alumn', r'matricula', r'pupils?\b', r'kindergarten', r'preschool',
                    r'curriculum', r'doctorat', r'ecoles?\b', r'lycee', r'collegi', r'colegios?\b', r'escolar', r'scolaire')),
    ('environment', R(r'大気', r'qualite de l.eau', r'cours d.eau', r'ruisseau', r'groundwater',
                      r'aquifer', r'benthic', r'habitats?\b', r'\bmarine\b', r'\bnoise\b', r'bruit', r'ruido', r'\btrees\b', r'arbres\b',
                      r'arvores?', r'arboles?', r'emissions?\b', r'greenhouse', r'rifiuti', r'afval', r'garbage', r'\btrash\b',
                      r'litter', r'ordures', r'drought', r'sequia', r'wetland', r'biosphere', r'protected areas?',
                      r'natura 2000', r'espaces? verts?', r'green space', r'espacio verde', r'spazi verdi')),
    ('energy_utilities', R(r'elektriciteit', r'aardgas', r'voltage', r'electricidad', r'\bstrom\b', r'stromnetz', r'netzbetreiber',
                           r'smart meter', r'compteur', r'\bkwh\b', r'\bmwh\b', r'renewable', r'renouvelable', r'eolien', r'photovolta',
                           r'fotovolt', r'hydroelectric', r'nuclear', r'nucleaire', r'chauffage', r'district heating', r'fernwarme',
                           r'eau potable', r'drinking water', r'water supply', r'assainissement', r'abwasser', r'trinkwasser',
                           r'acquedott', r'distribution d.eau', r'gas network', r'electricity network', r'power grid', r'\bgrid\b')),
    ('economy', R(r'\bexports?\b', r'\bgdp\b', r'\bpib\b', r'startup', r'entrepreneur', r'camara de comercio', r'chambre de commerce',
                  r'arbeitsmarkt', r'arbeitslos', r'labou?r market', r'marche du travail', r'mercado de trabajo', r'mercato del lavoro')),
    ('culture', R(r'oktoberfest', r'wiesn', r'artist', r'music', r'musique', r'musica', r'musik', r'\bfilms?\b', r'\bdance\b',
                  r'\bdanse\b', r'deporte', r'esporte', r'sportif', r'sportstatten', r'piscines?\b', r'swimming pool', r'stadium',
                  r'religi', r'archaeolog', r'arqueolog', r'monumento', r'\bparcs?\b', r'parques?\b', r'jardins?\b', r'zoo\b', r'cultural')),
    ('budget', R(r'adjudica', r'tenders?\b', r'appels? d.offres', r'ausschreibung',
                 r'appalt', r'purchase order', r'suppliers?\b', r'fournisseurs?', r'fornecedor', r'empenho',
                 r'\bdebt\b', r'\bdette\b', r'\bdeuda\b', r'treasury', r'accounting', r'comptab', r'\bledger\b', r'financial (data|transparency)', r'\bgrants?\b', r'subventions?\b', r'subsidi')),
    ('government', R(r'diario oficial', r'arretes?\b', r'decrets?\b', r'decretos?\b', r'ordonnance', r'journal officiel', r'amtsblatt',
                     r'розпорядження', r'рішення', r'municipal code', r'conseil municipal', r'gemeinderat',
                     r'stadtrat', r'consejo municipal', r'(?<!adulto )(?<!colombia )(?<!persona )mayors?\b', r'alcaldes?\b', r'prefeit', r'vereador', r'votacion', r'\bvoters?\b',
                     r'\bballots?\b', r'scrutin', r'turnout', r'public servants?', r'fonctionnaires')),
    ('geo', R(r'limites administratives', r'limites administrativas', r'orthophoto', r'ortofoto',
              r'digital elevation', r'gazetteer', r'nomenclator', r'callejero', r'stradario', r'strassenverzeichnis', r'street index',
              r'toponym', r'toponim', r'satellite imag', r'plan cadastral', r'carte topographique')),
    ('population', R(r'etat.civil', r'prenoms?\b', r'first names', r'vornamen', r'naissances', r'\bbirths\b',
                     r'\bdeces\b', r'\binhabitants', r'habitants',
                     r'veteran population', r'population (estimate|projection|density)', r'resident population',
                     r'total population', r'転入', r'転出', r'世帯', r'年齢別人口')),
    ('housing_planning', R(r'committee of adjustment', r'minor variance', r'site plan', r'planning (application|permission)', r'dwelling',
                           r'loyers?\b', r'alquiler', r'affitt', r'mietspiegel', r'\bmiete', r'vacanc',
                           r'bebauungsplan', r'flachennutzung', r'land-use', r'eviction', r'foreclosure', r'tenancy', r'plan local d.urbanisme')),
]


def tag_subject4(tag):
    """pass 3's subject for the tag, else pass 4's; budget_tax (veto marker) is kept as pass 3 has it."""
    s = T.tag_subject(tag)
    if s:
        return s
    f = sb.od_fold(tag.strip())
    for subj, rx in TAG_RULES4:
        if rx.search(f):
            return subj
    return ''


def classify_a(r, e):
    """Same agreement logic as od_publisher_tags.classify, with tag_subject4."""
    cat = e[4]
    tags = [t for t in re.split(r';\s*', e[5]) if t.strip()]
    ch = T.cat_hits(cat)
    pk = T.pkg_title(r)
    if pk.startswith('{'):
        pk = ''
    pkt = sb.od_subject(pk) if pk else None
    ts = collections.Counter(s for s in (tag_subject4(t) for t in tags) if s)
    if not ts:
        return '', '', 'tags-name-no-subject'
    if len(ts) > 1:
        return '', '', 'tags-disagree'
    subj = next(iter(ts))
    if ch and subj not in ch:
        return '', '', 'tag-vs-category'
    if len(ch) > 1 and sum(1 for t in tags if tag_subject4(t)) < 2:
        return '', '', 'mixed-category-one-tag'
    if pkt and pkt != subj:
        return '', '', 'tag-vs-title'
    if subj not in sb.OD_SUBJECTS:
        return '', '', 'tax-tag'
    if r.get('base') == 'hp3b74_socrata':
        why = b74_check4(r, e, subj, tags)
        if why:
            return '', '', why
    return subj, 'tags4+title' if pkt == subj else 'tags4', ''


def b74_check4(r, e, subj, tags):
    """Batch 74 (Socrata): the pass-3 check (od_publisher_tags.b74_check) with this pass's tag vocabulary."""
    title = sb.od_title(r['name'])
    if pc.TITLE_VETO.search(sb.od_fold(title)):
        return 'title-vetoed'
    if not pc.confirmed(e[4], title):
        return 'category-not-confirmed-by-title'
    cats = [x.strip() for x in re.split(r';|\|', e[4]) if x.strip()]
    if cats and all(pc.CAT_VETO.search(sb.od_fold(x)) for x in cats):
        return 'category-vetoed'
    th = desc_subjects(title)
    if th and subj not in th:
        return 'tag-vs-title'
    n_tags = sum(1 for t in tags if tag_subject4(t) == subj)
    ch = T.cat_hits(e[4])
    if subj in th or subj in ch:
        return ''
    if n_tags >= 2:
        return ''
    return 'one-tag-unbacked'


# ---------------------------------------------------------------- group B: description keyword rules
# Each keyword is a regex over the folded title + description. A row is placed when exactly one subject has a hit
# and no other subject has any. Strong, specific words only; words that occur across subjects are deliberately absent.
DESC_RULES = [
    ('transport', R(r'public transport', r'bus (stops?|routes?|lines?|network|service)', r'\bgtfs\b', r'tram (stops?|lines?|network)',
                    r'traffic (counts?|flow|volume|data|signal|count)', r'road (network|traffic|safety|works|closures?|conditions?)',
                    r'cycl(e|ing) (counts?|paths?|lanes?|routes?)', r'bicycle', r'\bpedestrian counts?', r'parking (spaces?|meters?|lots?|garages?|zones?|tickets?)',
                    r'railway', r'train stations?', r'\bairports?\b', r'\bferry\b', r'vehicle (registrations?|counts?|fleet)', r'comptages? routiers?',
                    r'stationnement', r'transports? (public|en commun)', r'arrets? de (bus|tram)', r'lignes? de (bus|tram|metro)',
                    r'verkehr', r'fahrrad', r'haltestelle', r'autobus', r'\bmetro (stations?|lines?)', r'\bsubway\b', r'carretera', r'trafic routier',
                    r'ridership', r'passenger (numbers|counts|traffic)')),
    ('safety', R(r'\bcrimes?\b', r'crime (data|statistics|incidents?)', r'\bpolice\b', r'\bpolicing\b', r'arrests?\b', r'fire (incidents?|brigade|department|service|stations?)',
                 r'firefight', r'emergency (calls?|services?|management|response)', r'\b911\b', r'traffic (collisions?|accidents?)', r'road (accidents?|crashes)',
                 r'accidents? de la route', r'\bpompiers\b', r'\bcriminal', r'\bprisons?\b', r'\binmates?\b', r'\bcourts?\b (of|data|cases)',
                 r'polizei', r'feuerwehr', r'delitos?', r'violence', r'fire hydrants?', r'disaster')),
    ('health', R(r'\bhospitals?\b', r'\bhealth(care)?\b', r'\bclinics?\b', r'\bpatients?\b', r'\bcovid', r'coronavirus', r'vaccin', r'\bdiseases?\b',
                 r'\bmortality\b', r'\bcancer\b', r'\bdiabet', r'\bepidemi', r'\bpharmac', r'\bnursing homes?\b', r'\bmedical\b', r'\bsante\b',
                 r'\bsalud\b', r'\bsaude\b', r'gesundheit', r'\bhopital', r'\bmedic(ine|al|ament)s?\b', r'\bdoctors?\b', r'\bnurses?\b',
                 r'life expectancy', r'infection', r'\bmental health')),
    ('education', R(r'\bschools?\b', r'\bstudents?\b', r'\buniversit', r'\bcolleges?\b', r'\beducation', r'\bteachers?\b', r'\bpupils?\b',
                    r'\bkindergarten', r'\bcurricul', r'\bescuelas?\b', r'\bcolegios?\b', r'\bestudiantes?\b', r'\becoles?\b', r'\beleves?\b',
                    r'\benseignement', r'\bscuol', r'\bschulen?\b', r'\bschuler', r'\buniversidad', r'\bensino\b', r'\balunos?\b',
                    r'\bgraduat', r'\benrol?lment')),
    ('environment', R(r'air quality', r'qualite de l.air', r'\bpollution\b', r'\bclimate (change|data|action)', r'\bweather (stations?|data|forecasts?|observations?)', r'\bbiodiversity',
                      r'\bwaste\b', r'\brecycl', r'\bdechets?\b', r'\bforests?\b', r'\bwildlife\b', r'\bflood (zones?|risk|maps?|plains?)', r'\bgreenhouse', r'\bemissions?\b',
                      r'\bwater quality\b', r'\brainfall\b', r'\bprecipitation\b', r'\bluftqualitat', r'\bumwelt', r'\babfall', r'\bmedio ambiente',
                      r'\bmeio ambiente', r'\bnature reserves?\b', r'\bendangered\b', r'\btemperature (data|record|measure)', r'\bnoise (levels?|map|pollution)')),
    ('energy_utilities', R(r'\belectricity\b', r'\belectric (power|network|grid|vehicle charging)', r'\benergy\b', r'\bnatural gas\b', r'\bgas (network|pipeline|pipe|main)',
                           r'\bsubstations?\b', r'\bsolar\b', r'\bwind (farm|turbine|power|energy)', r'\bsewer', r'\bwastewater\b', r'\bdrinking water\b',
                           r'\bwater (supply|network|mains?|utility|consumption)', r'\benergie\b', r'\benergia\b', r'\belectricite\b', r'\belectricidad\b',
                           r'\bstrom(netz|verbrauch)?\b', r'\bkwh\b', r'\bmwh\b', r'\brenewable', r'\bphotovolta', r'\bdistribution network operator',
                           r'\butilit(y|ies)\b', r'\bpower (plant|station|outage)')),
    ('economy', R(r'\bunemployment\b', r'\bemployment (rate|data|statistics|figures)', r'\blabou?r (force|market|statistics)', r'\bgdp\b', r'\binflation\b',
                  r'\bconsumer price', r'\bbusiness (licen|registr|permits?)', r'\beconomic (development|indicators?|activity)', r'\bchomage\b', r'\bwirtschaftsdaten', r'\bjob (vacanc|market|seekers?)', r'\blabor statistics\b')),
    ('culture', R(r'\blibrar(y|ies)\b', r'\bmuseums?\b', r'\btheat(re|er)s?\b', r'\bcinemas?\b', r'\btouris[mt]', r'\bheritage\b', r'\bfestivals?\b',
                  r'\bmonuments?\b', r'\bsports? (facilit|club|ground|centre|center|hall|field)', r'\bplaygrounds?\b', r'\bpublic parks?\b', r'\bzoo\b',
                  r'\bgalleries\b', r'\bgallery\b', r'\bbibliothe', r'\bbiblioteca', r'\bmusee', r'\bturism', r'\bpatrimoine\b', r'\bcultur(e|al)\b',
                  r'\bart (gallery|collection|museum)', r'\barchives?\b', r'\blibraries\b', r'\bswimming pools?\b', r'\brecreation')),
    ('budget', R(r'\bbudgets?\b', r'\bexpenditures?\b', r'\bspending\b', r'\bprocurement\b', r'\bpurchase orders?\b', r'\bpayroll\b', r'\bvendor payments?\b',
                 r'\bpresupuesto', r'\bgastos\b', r'\bdespesas?\b', r'\bempenho', r'\blicitaci', r'\bmarches? publics\b', r'\bhaushalt(s|plan)', r'\bcontracts? awarded\b',
                 r'\bcapital (plan|projects?|budget)', r'\bfinancial statements?\b', r'\bappropriations?\b', r'\bgrants? (awards?|payments?|funding)\b',
                 r'\brecettes\b', r'\bsalaries\b', r'\bsalary (data|scale|range)')),
    ('government', R(r'\belections?\b', r'\bvoter', r'\bballots?\b', r'\bcity council\b', r'\bcouncil (meetings?|members?|minutes|decisions?)',
                     r'\bcampaign (finance|contribution)', r'\bparliament', r'\bwahl(en|ergebnis)', r'\belecciones\b', r'\belezioni\b', r'\belections\b',
                     r'(?<!adulto )(?<!colombia )(?<!persona )\bmayors?\b', r'\b311\b', r'\bconseil municipal\b',
                     r'\bgemeinderat', r'\bstadtrat')),
    ('geo', R(r'\bcadastr', r'\bboundar(y|ies)\b', r'\bgeospatial\b', r'\bshapefiles?\b', r'\blidar\b', r'\borthophoto', r'\btopograph',
              r'\bdigital elevation\b', r'\baerial (imagery|photo)', r'\bsatellite imag', r'\bgeoreferenc', r'\bgis (layer|data)', r'\bgazetteer\b',
              r'\bland registry\b', r'\bcensus (tracts?|blocks?|block groups?)', r'\bsupervisor districts?\b',  r'\bstreet (names?|centerlines?|network|index)', r'\bcoordinate reference', r'\bwms\b', r'\bwfs\b')),
    ('telecom', R(r'\bbroadband\b', r'\btelecom', r'\bwi-?fi\b', r'\b5g\b', r'\bfib(er|re) optic', r'\bmobile (network|coverage|phone)', r'\bcell (towers?|sites?)',
                  r'\binternet (access|speed|coverage|connectivity)', r'\bantennas?\b', r'\bradio spectrum\b')),
    ('population', R(r'\bpopulation (estimates?|projections?|density|growth|change|statistics|by (age|sex|gender|ward|district|region|county|city|state))', r'\btotal population\b', r'\bcensus\b', r'\bdemograph', r'\binhabitants\b', r'\bbirths\b',
                     r'\bpoblacion (total|por)', r'\bbevolkerung\b', r'\beinwohner\b', r'\bhabitants\b', r'\brecensement\b',
                     r'\bpopolazione\b', r'\bmigration\b', r'\bimmigra')),
    ('housing_planning', R(r'\bhousing\b', r'\bzoning\b', r'\bland use\b', r'\bbuilding permits?\b', r'\bplanning (applications?|permission|permits?)',
                           r'\bconstruction (permits?|sites?|projects?)', r'\breal estate\b', r'\bdwellings?\b', r'\blogements?\b', r'\bvivienda', r'\bwohn',
                           r'\burban (planning|development)', r'\burbanisme\b', r'\btenants?\b', r'\brent(al)? (prices?|levels?|index)', r'\bpermis de construire\b',
                           r'\bbuilding (inspections?|licen[cs]es?|footprints?)')),
]


def desc_subjects(text):
    f = sb.od_fold(text)
    hits = collections.OrderedDict()
    for subj, rx in DESC_RULES:
        m = sorted({x.group(0).lower() for x in rx.finditer(f)})
        if m:
            hits[subj] = m
    return hits


def load_desc():
    d = {}
    if os.path.exists(EVD):
        for l in open(EVD, encoding='utf-8'):
            if l.startswith('#') or l.startswith('id\t'):
                continue
            f = l.rstrip('\n').split('\t')
            if len(f) >= 6:
                d[f[0]] = (f[4], f[5])
    return d


B74_GEO_TITLE = re.compile(r'district|boundar|footprint|\\bplaces\\b|tract|polling|offices', re.I)


def classify_b(r, desc):
    t, d = desc.get(r['id'], ('', ''))
    if not (t or d):
        return '', '', '', 'no-description'
    own = sb.od_title(r['name'])
    hits = desc_subjects(' . '.join([own, t, d]))
    if not hits:
        return '', '', '', 'description-names-no-subject'
    if len(hits) > 1:
        return '', '', '+'.join(hits), 'description-names-several'
    subj = next(iter(hits))
    if subj not in sb.OD_SUBJECTS:
        return '', '', '', 'bad-subject'
    # a keyword in the dataset's own title decides; description-only evidence needs two distinct keywords
    in_title = subj in desc_subjects(' . '.join([own, t]))
    if not in_title and len(hits[subj]) < 2:
        return '', '', '+'.join(hits[subj]), 'one-description-keyword'
    p1 = sb.od_subject(own)
    if p1 and p1 != subj:
        return '', '', '', 'description-vs-title'
    if r.get('base') == 'hp3b74_socrata':
        # hand read of the whole pool 2026-12-07: a census/school/housing word in the DESCRIPTION of a district, boundary,
        # footprint, place or office layer names the layer's attribute, not its subject -> only geo may place those
        if pc.TITLE_VETO.search(sb.od_fold(own)):
            return '', '', '', 'title-vetoed'
        if subj != 'geo' and B74_GEO_TITLE.search(sb.od_fold(own)):
            return '', '', '', 'title-geographic'
    return subj, 'desc' + ('+title' if p1 == subj else ''), ','.join(hits[subj][:6]), ''


HEAD4 = ('# Pass 4 (2026-12-06): group A = publisher tags widened (TAG_RULES4), group B = dataset title+description keyword rules (DESC_RULES).\n'
         '# group A rows have served tags naming no subject under pass 3; group B rows have no tags and no category. subject blank = left unplaced;\n'
         '# evidence = the served tags (A) or the matched keywords (B); note = why not placed. Tool: tools/od_pass4.py\n'
         'id\ttable\tplatform\thost\tgroup\tserved_category\tserved_tags\tsubject\tbasis\tevidence\tnote\tdate\n')


def all_rows():
    for r in sb.od_rows():
        r['platform'], r['key'], r['host'] = pc.platform_of(r)
        yield r


def cmd_map():
    ev3 = T.read3()
    desc = load_desc()
    today = str(datetime.date.today())
    out = []
    placed = collections.Counter()
    notes = collections.Counter()
    for r in all_rows():   # idempotent: rows pass 4 already placed are re-derived, not skipped
        e = ev3.get(r['id'])
        if not e or e[6] or e[8] not in ('tags-name-no-subject', 'no-tags'):
            continue
        if e[8] == 'tags-name-no-subject':
            g = 'A'
            s, basis, note = classify_a(r, e)
            ev = '; '.join(f'{t}={tag_subject4(t)}' for t in re.split(r';\s*', e[5]) if t.strip() and tag_subject4(t)) if s else ''
            cat, tg = e[4], e[5]
        else:
            g = 'B'
            s, basis, ev, note = classify_b(r, desc)
            cat, tg = '', ''
        out.append([r['id'], r['table'], r['platform'], r['host'], g, cat, tg, s, basis, ev, note, today])
        (placed.update([(g, s, basis)]) if s else notes.update([(g, note)]))
    order = {t: i for i, t in enumerate(sb.OD_TABLES)}
    mine = {l[0] for l in out}
    out += [f for k, f in read4().items() if k not in mine]       # MERGE: rows outside this run are kept as they are
    out.sort(key=lambda f: (f[4], order.get(f[1], 99), f[0]))
    with open(EVID4, 'w', encoding='utf-8') as f:
        f.write(HEAD4)
        for l in out:
            f.write('\t'.join(pc.clean(x) if i in (5, 6, 9) else re.sub(r'[\t\r\n]+', ' ', x) for i, x in enumerate(l)) + '\n')
    for g in 'AB':
        print('group', g, 'placed', sum(n for (gg, s, b), n in placed.items() if gg == g))
        for (gg, s, b), n in sorted(placed.items()):
            if gg == g:
                print(f'  {s:18s} {b:12s} {n}')
        for (gg, k), n in notes.most_common():
            if gg == g:
                print(f'  left: {k:34s} {n}')


def read4():
    ev = {}
    if os.path.exists(EVID4):
        for l in open(EVID4, encoding='utf-8'):
            if l.startswith('#') or l.startswith('id\t'):
                continue
            f = l.rstrip('\n').split('\t')
            if len(f) >= 12:
                ev[f[0]] = f
    return ev


def cmd_plan(out):
    ev = read4()
    ok = set(sb.OD_SUBJECTS)
    n = collections.Counter()
    with open(out, 'w') as f:
        for r in sb.od_rows():
            e = ev.get(r['id'])
            key = '-'
            if not r['placed'] and e and e[7] in ok:
                key = sb.od_key(r, e[7])
                n[(r['base'], e[7])] += 1
            f.write(f"{r['id']}\t{r['table']}\t{key}\t{r['cat']}\n")
    for (t, s_), c in sorted(n.items()):
        print(f'{t:18s} {s_:18s} {c:6d}')
    print('rows to place:', sum(n.values()))


def cmd_sample(g, n, seed):
    ev = read4()
    desc = load_desc()
    names = {r['id']: r['name'] for r in all_rows()}
    ids = sorted(k for k, f in ev.items() if f[7] and f[4] == g and k in names)
    random.Random(seed).shuffle(ids)
    for k in ids[:n]:
        f = ev[k]
        t, d = desc.get(k, ('', ''))
        print(f'{k[:10]}\t{f[7]}\t{names.get(k, "")[:90]}\t[{f[9][:70]}]' + (f'\ttags: {f[6][:80]}' if g == 'A' else f'\tD: {(t + " | " + d)[:260]}'))


def cmd_tags():
    ev = T.read3()
    c = collections.Counter()
    for f in ev.values():
        if f[8] == 'tags-name-no-subject':
            for t in re.split(r';\s*', f[5]):
                if t.strip() and not tag_subject4(t):
                    c[sb.od_fold(t.strip())] += 1
    for t, k in c.most_common(300):
        print(k, t)


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['map']:
        cmd_map()
    elif a[:1] == ['plan-file']:
        cmd_plan(a[1])
    elif a[:1] == ['sample']:
        cmd_sample(a[1], int(a[2]), int(a[3]))
    elif a[:1] == ['tags']:
        cmd_tags()
    else:
        raise SystemExit(__doc__)
