#!/usr/bin/env python3
"""WFS servers as a method: ask a public OGC Web Feature Service what it
serves, probe each feature type, and write batch manifests.

  wfs_sweep.py caps     --roots FILE --out DIR [--jobs N]
  wfs_sweep.py probe    --out DIR [--tree-urls FILE] [--per-root N] [--jobs N]
  wfs_sweep.py manifest --out DIR --docs DIR --batch N [--per-root N] [--min-rows N] [--engine-refused TSV]
                        [--page-bytes TSV] [--page-override TSV]
  wfs_sweep.py --self-test

`--roots` is a TSV of `endpoint<TAB>publisher label<TAB>country code`.
`caps` sends each endpoint ONE GetCapabilities and keeps every FeatureType it
lists (name, title, abstract, WGS84 box). `probe` then asks each chosen type
three or four things, paced per host through tools/jo_http.py:

  * five features as GeoJSON in EPSG:4326 — does the type serve JSON at all,
    what are its properties, does a feature carry an `id`, how many bytes is
    one feature, and the server's own numberMatched;
  * features 3 and 4 again by `startIndex=2&count=2` — does an offset land
    where it says. GeoServer refuses `startIndex` on a type with no primary
    key ("Cannot do natural order without a primary key"), which batch 63
    learned from 123 rows that 400'd in the engine; here it is asked BEFORE a
    row is written;
  * where that is refused, the same pair under `sortBy=<a property>` for each
    integer property that was distinct on the sample.

`manifest` writes one row per type that serves JSON, carries a usable key and
either pages or fits in one request. What it will NOT do, each for a measured
reason recorded in the rejected TSV: guess an output format, page a type whose
offset it could not verify, or key a type whose features carry no id.

A paged row asks for up to PAGE_MAX features a request and there is no byte
bound on a RUN (2026-12-02): a type that fits in 200 requests is read whole
every run, whatever it weighs. The page itself is sized so that one response
stays near PAGE_MEM_BYTES, because the engine holds a page as a parsed tree
about thirteen times the size of its text (measured: a 578 MB page of
fishing-effort polygons cost 7.5 GB of memory). That bounds what one request
holds, not what is read. The weight of a feature comes from the engine's own
reading where there is one (--page-bytes), else from the five-feature sample.
The publisher is named from the roots file — never inferred from a host that
several organisations share — and the category is read off the words of the
layer's own title, falling back to `geospatial`.
"""
import argparse, collections, datetime, hashlib, json, math, os, re, sys, threading
import urllib.parse
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

PAGE_MAX = 1000                     # features a request for a paged row
PAGE_MEM_BYTES = 32_000_000         # one response's text; ~0.4 GB once parsed
PAGED_LADDER = (1000, 500, 200, 100, 50, 20, 10, 5)
# The size of ONE request for a type that cannot page (no offset): the whole
# type has to fit in it. Sized from the five-feature sample, as it was when the
# rows were selected, so the set of single-request rows does not move.
SAMPLE_BYTES_MAX = 2_500_000
PAGE_LADDER = (1000, 500, 200, 100, 50, 20)
JSON_FORMATS = ("application/json", "geojson")

# What a layer's own title says it is. First match wins; the order puts the
# narrower subjects first so "police station" is safety, not transport.
CATEGORY_WORDS = [
    ("safety", r"polic|polis|bomber|fire ?stat|incend|crime|delit|emergenc|hazard|riesgo|risco|risque|flood|inunda|"
               r"seism|sism|earthquake|volcan|tsunami|landslide|desliz|evacu|shelter|refugio|accident|unfall|olycka|\brisk"),
    ("health", r"hospital|health|salud|saude|sant[eé]\b|clinic|pharm|farmac|terveys|sairaala|krankenh|medic"),
    ("education", r"school|escuela|escola|colegio|educa|universi|[ée]cole|koulu|schule|skole|skola|kinder"),
    ("transport", r"\broads?\b|\broutes?\b|railway|\brail\b|ferro|bus ?stop|airport|aeropuerto|aeroporto|aerodrom|harbou?r|"
                  r"puerto|\bportos?\b|\bports?\b|carretera|\bvial|viaire|transport|\btram|\bmetro\b|bridge|puente|"
                  r"\bpontes?\b|ferry|traffic|trafic|verkehr|parking|cycl|ciclov|\bv[ée]lo|strasse|\bhaltes?\b|"
                  r"\bstations?\b|estaci[oó]n|\bgares?\b"),
    ("infrastructure", r"\bpower|energ|electric|pipeline|gasod|oleod|\boil\b|petrol|\bmines?\b|\bminas?\b|mining|"
                       r"miner[ií]a|telecom|antenn?a|\btowers?\b|\btorres?\b|\bdams?\b|represa|barrage|sewer|waste|"
                       r"residu|d[ée]chet|landfill|vertedero|\bwells?\b|\bpozos?\b|borehole|boring|cable|substation|"
                       r"subestac|\bwind|e[oó]lic|\bsolar|turbine"),
    ("government", r"admin|boundar|l[ií]mite|municip|kommun|gemeinde|district|distrito|provinc|census|censo|"
                   r"election|elector|parcel|cadastr|catastro|kataster|zoning|zonif|\bplans?\b|planning|permit|licen|"
                   r"concess|conces|tenure|property|propie|address|adres|postal|building|edific|b[aâ]timent"),
    ("environment", r"protected|protegid|prot[eé]g|forest|bosque|floresta|for[eê]t|\bwald|\bskog|mets[aä]|deforest|"
                    r"\bparks?\b|\bparques?\b|wetland|humedal|habitat|species|especie|esp[eè]ce|pollut|contamin|"
                    r"air ?qual|emission|biodiv|natura|\bwater|\baguas?\b|[aá]gua|\beaux?\b|river|\br[ií]os?\b|"
                    r"\blakes?\b|\blagos?\b|coast|marine|\bmarin|\bsoils?\b|suelo|\bsolos?\b|geolog"),
]
# What makes a type worth one of a server's slots: named things, registers,
# facilities. Rasters, grids, tile indexes and scratch layers are skipped.
VALUE_WORDS = (r"hospital|school|escuela|escola|polic|bomber|fire|station|estaci|airport|aero|port|puerto|harbou?r|mine|mina|"
               r"mining|concess|conces|licen|permit|tenure|parcel|cadastr|catastro|pipeline|gasod|oleod|power|energ|electric|"
               r"substation|tower|torre|antenn|telecom|dam|represa|waste|residu|landfill|contamin|protected|protegid|"
               r"indigen|border|frontier|militar|defen[cs]|prison|c[aá]rcel|custom|aduana|election|elector|census|censo|"
               r"health|salud|saude|educa|company|empresa|industr|factory|f[aá]brica|facility|instal|equip|camera|c[aá]mara|"
               r"radar|sensor|monitor|accident|crime|delit|hazard|riesgo|risk|flood|inunda|well|pozo|borehole|quarry|cantera|"
               r"address|adres|building|edific|bridge|puente|road|carretera|rail|ferro|bus|tram|metro|market|mercado|"
               r"cemeter|cementer|church|iglesia|mosque|temple|heritage|patrimon|monument|archaeolog|arqueol|shelter|refug|"
               r"camp|settlement|asentam|village|localidad|comunidad|municip|district|distrito")
SKIP_WORDS = r"(^|[_:. -])(test|tmp|temp|prueba|teste|backup|bak|copy|copia|old|raster|grid|tile|mosaic|index|hillshade|" \
             r"contour|curvas?_de_nivel|isoline|pixel|dem|dtm|dsm|ortho|orto|landsat|sentinel|modis|ndvi)([_:. -]|$)"
NAME_KEYS = [r"^name$", r"^nombre$", r"^nome$", r"^nom$", r"^naam$", r"^nimi$", r"^namn$", r"^navn$", r"^nazwa$", r"^bezeichnung$",
             r"^title$", r"^titulo$", r"^titre$", r"^denominaci[oó]n$", r"^denomina", r"^label$", r"^libelle$", r"^descripcion$",
             r"^description$", r"^descricao$", r"^toponim", r"name$", r"^name", r"nombre", r"nome", r"_nom$", r"^nom_", r"naam",
             r"nimi", r"namn", r"navn", r"titul", r"title", r"descrip", r"design", r"bezeichn", r"address", r"direcc", r"adres"]
SORT_KEYS = r"(?i)^(objectid|object_id|fid|gid|id|ogc_fid|ogr_fid|pk|cod|codigo|code|.*_id|id_.*|.*_fid|.*_gid|.*_pk|.*objectid.*)$"
REGION = dict(latam="ar bo br cl co cr do ec gt gy ht mx pa pe py sv uy ve".split(),
              namerica="us ca".split(),
              asiapac="au nz bd lk mm in tw kz mn np ph pf jp cn th vn id".split(),
              africa="mw ke ug sn tz za gh ng et mz zm".split(),
              intl=["int"])


def beat_of(cc):
    for b, ccs in REGION.items():
        if cc in ccs:
            return b
    return "europe"


def clean(s):
    return re.sub(r"\s+", " ", (s or "").replace("|", "/").replace("\\", "/").replace(";", ",")).strip()


def strip_ns(tag):
    return tag.rsplit("}", 1)[-1] if "}" in tag else tag


def parse_caps(xml_bytes):
    """-> (version, [ {name,title,abstract,bbox} ], json_declared). Namespace-blind:
    servers disagree on prefixes, never on local names."""
    root = ET.fromstring(xml_bytes)
    if strip_ns(root.tag).lower().endswith("exceptionreport") or strip_ns(root.tag) == "ServiceExceptionReport":
        raise ValueError("exception report: " + " ".join((root.itertext().__next__() or "").split())[:160])
    version = root.attrib.get("version", "")
    types, json_declared = [], False
    for el in root.iter():
        t = strip_ns(el.tag)
        if t in ("Format", "Value") and el.text and "json" in el.text.lower():
            json_declared = True
        if t != "FeatureType":
            continue
        d = {}
        for ch in el:
            c = strip_ns(ch.tag)
            if c in ("Name", "Title", "Abstract") and c.lower() not in d:
                d[c.lower()] = (ch.text or "").strip()
            elif c == "WGS84BoundingBox":
                lo = hi = None
                for g in ch:
                    if strip_ns(g.tag) == "LowerCorner":
                        lo = g.text
                    elif strip_ns(g.tag) == "UpperCorner":
                        hi = g.text
                try:
                    a, b = [float(x) for x in lo.split()], [float(x) for x in hi.split()]
                    d["bbox"] = [a[0], a[1], b[0], b[1]]
                except Exception:
                    pass
        if d.get("name"):
            types.append(d)
    return version, types, json_declared


def join(root, query):
    return root + ("&" if "?" in root else "?") + query


def feature_url(root, name, fmt, count, start=None, srs=True, sort=None):
    q = "service=WFS&version=2.0.0&request=GetFeature&typeNames=%s&outputFormat=%s&count=%d" % (
        urllib.parse.quote(name, safe=""), urllib.parse.quote(fmt, safe=""), count)
    if start is not None:
        q += "&startIndex=%d" % start
    if srs:
        q += "&srsName=EPSG%3A4326"
    if sort:
        q += "&sortBy=" + urllib.parse.quote(sort, safe="")
    return join(root, q)


def value_score(t):
    text = " ".join([t.get("name", ""), t.get("title", ""), t.get("abstract", "")[:300]]).lower()
    if re.search(SKIP_WORDS, t.get("name", "").lower()):
        return -1
    return len(set(re.findall(VALUE_WORDS, text)))


def category_of(title, name):
    text = (title + " " + name.replace("_", " ")).lower()
    for cat, pat in CATEGORY_WORDS:
        if re.search(pat, text):
            return cat
    return "geospatial"


def name_keys(props):
    """Name-like STRING properties of the sample, strongest first."""
    keys = [k for k in props if re.fullmatch(r"[^,+;|\"\\]{1,60}", k)]
    picks = []
    for pat in NAME_KEYS:
        for k in keys:
            vals = props[k]
            if k in picks or not re.search(pat, k.lower()):
                continue
            if sum(1 for v in vals if isinstance(v, str) and v.strip() and not v.strip().isdigit()) >= max(1, len(vals) // 2):
                picks.append(k)
        if len(picks) >= 2:
            break
    return picks[:2]


def sort_candidates(props, n):
    out = []
    for k, vals in props.items():
        if not re.fullmatch(r"[A-Za-z0-9_.:-]{1,60}", k) or not re.match(SORT_KEYS, k):
            continue
        if len(vals) == n and all(isinstance(v, int) and not isinstance(v, bool) for v in vals) and len(set(vals)) == n:
            out.append(k)
    return sorted(out, key=lambda k: (0 if re.match(r"(?i)^(objectid|fid|gid|id|ogc_fid)$", k) else 1, k))


def read_features(raw):
    try:
        d = json.loads(raw.decode("utf-8", "replace"))
    except Exception:
        return None, None
    if not isinstance(d, dict) or not isinstance(d.get("features"), list):
        return None, None
    tot = d.get("numberMatched", d.get("totalFeatures"))
    return d["features"], tot if isinstance(tot, int) and not isinstance(tot, bool) else None


def fid(f):
    v = f.get("id") if isinstance(f, dict) else None
    return v if isinstance(v, (str, int)) and not isinstance(v, bool) and str(v) != "" else None


def paged_page_for(bytes_per_feature):
    """Features a request for a type that pages: the largest step whose
    response stays near PAGE_MEM_BYTES."""
    for p in PAGED_LADDER:
        if p * bytes_per_feature <= PAGE_MEM_BYTES:
            return p
    return PAGED_LADDER[-1]


def page_for(bytes_per_feature):
    for p in PAGE_LADDER:
        if p * bytes_per_feature * 2 <= SAMPLE_BYTES_MAX:      # x2: five features are a small sample of a layer
            return p
    return PAGE_LADDER[-1]


# ── caps ─────────────────────────────────────────────────────────────────
def read_roots(path):
    out = []
    for l in open(path, encoding="utf-8"):
        l = l.rstrip("\n")
        if not l.strip() or l.startswith("#"):
            continue
        p = l.split("\t")
        out.append(dict(root=p[0].strip(), label=(p[1] if len(p) > 1 else "").strip(), cc=(p[2] if len(p) > 2 else "").strip()))
    return out


def run_pool(items, fn, jobs):
    lock, it = threading.Lock(), iter(items)

    def work():
        while True:
            with lock:
                x = next(it, None)
            if x is None:
                return
            try:
                fn(x)
            except Exception as e:                           # one bad root must not end the sweep
                sys.stderr.write("worker: %s: %s\n" % (type(e).__name__, e))
    ts = [threading.Thread(target=work, daemon=True) for _ in range(max(1, jobs))]
    for t in ts:
        t.start()
    for t in ts:
        t.join()


def cmd_caps(a):
    import jo_http
    os.makedirs(a.out, exist_ok=True)
    roots, lock = read_roots(a.roots), threading.Lock()
    out = open(os.path.join(a.out, "caps.jsonl"), "w", encoding="utf-8")

    def one(r):
        u = join(r["root"], "service=WFS&version=2.0.0&acceptversions=2.0.0&request=GetCapabilities")
        st, ct, raw, err = jo_http.fetch_any(u, timeout=a.timeout, mode="xml")
        rec = dict(r, status=st, bytes=len(raw), err=err)
        if st == 200 and raw:
            try:
                rec["version"], rec["types"], rec["json_declared"] = parse_caps(raw)
            except Exception as e:
                rec["err"] = "caps did not parse: %s: %s" % (type(e).__name__, str(e)[:120])
        with lock:
            out.write(json.dumps(rec, ensure_ascii=False) + "\n")
            out.flush()
            print("%-70s %s %s types=%s %s" % (r["root"][:70], st, rec.get("version", "-"), len(rec.get("types", [])), rec.get("err", "")[:60]))
    run_pool(roots, one, a.jobs)


# ── probe ────────────────────────────────────────────────────────────────
def probe_type(jo_http, root, t, timeout):
    name, rec = t["name"], dict(name=t["name"])
    feats = None
    for fmt in JSON_FORMATS:
        for srs in (True, False):
            st, ct, raw, err = jo_http.fetch_any(feature_url(root, name, fmt, 5, srs=srs), timeout=timeout, mode="json")
            feats, tot = read_features(raw) if st == 200 else (None, None)
            if feats is not None:
                rec.update(fmt=fmt, srs=srs, total=tot, sample_bytes=len(raw))
                break
            rec["refusal"] = "%s %s" % (st, " ".join(raw[:160].decode("utf-8", "replace").split()) or err)
            if st in (-1, 401, 403, 404, 429) or st >= 500:
                break                                         # not a format question; do not spend the other spellings
        if feats is not None or rec.get("refusal", "").split(" ")[0] in ("-1", "401", "403", "404", "429"):
            break
    if feats is None:
        rec["verdict"] = "NO_JSON"
        return rec
    rec.pop("refusal", None)
    rec["n"] = len(feats)
    if not feats:
        rec["verdict"] = "EMPTY"
        return rec
    props = collections.OrderedDict()
    for f in feats:
        for k, v in (f.get("properties") or {}).items():
            props.setdefault(k, []).append(v)
    ids = [fid(f) for f in feats]
    geoms = [(f.get("geometry") or {}).get("type") for f in feats]
    rec.update(props=list(props)[:60], n_props=len(props), ids_ok=(None not in ids and len(set(ids)) == len(ids)),
               geom=next((g for g in geoms if g), None), name_keys=name_keys(props),
               bpf=max(1, rec["sample_bytes"] // len(feats)))
    g0 = (feats[0].get("geometry") or {})
    if g0.get("type") == "Point" and rec["srs"] and isinstance(g0.get("coordinates"), list) and len(g0["coordinates"]) >= 2:
        x, y = g0["coordinates"][0], g0["coordinates"][1]
        bb = t.get("bbox")
        if isinstance(x, (int, float)) and isinstance(y, (int, float)) and -180 <= x <= 180 and -90 <= y <= 90:
            # lon,lat when the point is inside the layer's own WGS84 box that way round and not the other
            inside = bb and bb[0] - 1 <= x <= bb[2] + 1 and bb[1] - 1 <= y <= bb[3] + 1
            swapped = bb and bb[0] - 1 <= y <= bb[2] + 1 and bb[1] - 1 <= x <= bb[3] + 1
            rec["point_order"] = "lonlat" if inside and not swapped else ("latlon" if swapped and not inside else "ambiguous")
    if rec["total"] is None:
        st, ct, raw, err = jo_http.fetch_any(join(root, "service=WFS&version=2.0.0&request=GetFeature&typeNames=%s&resultType=hits"
                                                  % urllib.parse.quote(name, safe="")), timeout=timeout, mode="xml")
        m = re.search(rb'numberMatched="(\d+)"', raw or b"")
        rec["total"] = int(m.group(1)) if m else None
    if len(feats) < 5:                                        # the whole type is on the sample
        rec["verdict"], rec["paging"] = "OK", "whole"
        rec["total"] = rec["total"] if rec["total"] is not None else len(feats)
        return rec

    def pair(sort):
        st, ct, raw, err = jo_http.fetch_any(feature_url(root, name, rec["fmt"], 2, start=2, srs=rec["srs"], sort=sort),
                                             timeout=timeout, mode="json")
        fs, _ = read_features(raw) if st == 200 else (None, None)
        if fs is None:
            return "REFUSED %s %s" % (st, " ".join(raw[:140].decode("utf-8", "replace").split()) or err), None
        return "OK", [fid(f) for f in fs]
    why, got = pair(None)
    if why == "OK" and rec["ids_ok"] and got == ids[2:4]:
        rec["verdict"], rec["paging"] = "OK", "offset"
        return rec
    if why == "OK" and got and None not in got:
        # A request with NO startIndex and one with startIndex=0 are not the same
        # page on every server: the first is the store's natural order, the
        # second the primary-key order (CLAUDE.md, the Hungarian cadastre). A
        # row always binds startIndex=0, so that is the page to compare with.
        st, ct, raw, err = jo_http.fetch_any(feature_url(root, name, rec["fmt"], 5, start=0, srs=rec["srs"]), timeout=timeout, mode="json")
        fs, _ = read_features(raw) if st == 200 else (None, None)
        bids = [fid(f) for f in fs] if fs else []
        if len(bids) == 5 and None not in bids and len(set(bids)) == 5 and got == bids[2:4]:
            rec.update(verdict="OK", paging="offset", ids_ok=True, first_page_differs_unbound=(bids != ids))
            return rec
    rec["offset_plain"] = why if why != "OK" else "MISMATCH %s vs %s" % (got, ids[2:4])
    for k in sort_candidates(props, len(feats))[:3]:
        st, ct, raw, err = jo_http.fetch_any(feature_url(root, name, rec["fmt"], 5, srs=rec["srs"], sort=k), timeout=timeout, mode="json")
        fs, _ = read_features(raw) if st == 200 else (None, None)
        if not fs or len(fs) < 5:
            continue
        sids = [fid(f) for f in fs]
        vals = [(f.get("properties") or {}).get(k) for f in fs]
        why, got = pair(k)
        if why == "OK" and None not in sids and len(set(sids)) == 5 and got == sids[2:4] and vals == sorted(vals):
            rec.update(verdict="OK", paging="offset+sort", sort=k, ids_ok=True)
            return rec
    rec["verdict"], rec["paging"] = "OK", "none"              # one request is all this type gives
    return rec


def cmd_probe(a):
    import jo_http
    have = set()
    if a.tree_urls:
        for l in open(a.tree_urls, encoding="utf-8"):
            p = urllib.parse.urlsplit(l.strip())
            q = dict((k.lower(), v) for k, v in urllib.parse.parse_qsl(p.query))
            tn = q.get("typenames") or q.get("typename")
            if tn:
                have.add((p.netloc.lower(), tn.lower()))
    caps = [json.loads(l) for l in open(os.path.join(a.out, "caps.jsonl"), encoding="utf-8")]
    out, lock = open(os.path.join(a.out, "probe.jsonl"), "a", encoding="utf-8"), threading.Lock()
    done = set()
    try:
        for l in open(os.path.join(a.out, "probe.jsonl"), encoding="utf-8"):
            d = json.loads(l)
            done.add((d["root"], d["name"]))
    except Exception:
        pass

    def one(c):
        if c.get("version", "") < "2.0.0" or not c.get("types"):
            return
        host = urllib.parse.urlsplit(c["root"]).netloc.lower()
        ranked = sorted(((value_score(t), i, t) for i, t in enumerate(c["types"])), key=lambda x: (-x[0], x[1]))
        chosen = [t for s, i, t in ranked if s >= 0 and (host, t["name"].lower()) not in have][:a.per_root]
        fails = 0
        for t in chosen:
            if (c["root"], t["name"]) in done:
                continue
            rec = probe_type(jo_http, c["root"], t, a.timeout)
            rec.update(root=c["root"], label=c["label"], cc=c["cc"], title=t.get("title", ""), abstract=t.get("abstract", "")[:400],
                       score=value_score(t))
            with lock:
                out.write(json.dumps(rec, ensure_ascii=False) + "\n")
                out.flush()
            fails = fails + 1 if rec["verdict"] == "NO_JSON" else 0
            if fails >= 6:                                    # a server that serves no JSON says so on every type
                with lock:
                    print("%s: six types in a row serve no JSON (%s); leaving it" % (c["root"], rec.get("refusal", "")[:80]))
                return
        with lock:
            print("%s: probed %d" % (c["root"], len(chosen)))
    run_pool(caps, one, a.jobs)


# ── manifest ─────────────────────────────────────────────────────────────
def cmd_manifest(a):
    today = datetime.date.today().isoformat()
    rows = [json.loads(l) for l in open(os.path.join(a.out, "probe.jsonl"), encoding="utf-8")]
    rej, keep = [], collections.defaultdict(list)
    refused = {}
    if a.engine_refused:
        for l in open(a.engine_refused, encoding="utf-8"):
            p = l.rstrip("\n").split("\t")
            if p and p[0].strip():
                refused[p[0].strip()] = p[1] if len(p) > 1 else "failed twice in the engine"
    page_override = {}
    if a.page_override:
        for l in open(a.page_override, encoding="utf-8"):
            p = l.rstrip("\n").split("\t")
            if len(p) >= 2 and p[0].strip() and p[1].strip().isdigit():
                page_override[p[0].strip()] = int(p[1])
    page_bytes = {}
    if a.page_bytes:
        for l in open(a.page_bytes, encoding="utf-8"):
            p = l.rstrip("\n").split("\t")
            if len(p) >= 2 and p[0].strip() and p[1].strip().isdigit() and int(p[1]) > 0:
                page_bytes[p[0].strip()] = int(p[1])
    for r in rows:
        tot = r.get("total")
        why = next((w for h, w in refused.items() if urllib.parse.urlsplit(r["root"]).netloc == h), None)
        if why and r["verdict"] == "OK":
            # The engine's reading outranks the probe's: this tool goes through
            # tools/jo_tls.py, which accepts a handshake the engine refuses.
            rej.append((r, "ENGINE_REFUSED", why))
        elif r["verdict"] == "NO_JSON":
            rej.append((r, "NO_JSON", r.get("refusal", "")))
        elif r["verdict"] == "EMPTY" or (tot is not None and tot < a.min_rows) or (tot is None and r.get("n", 0) < 5):
            rej.append((r, "BELOW_MIN_ROWS", "%s features, under --min-rows %d" % (tot if tot is not None else r.get("n"), a.min_rows)))
        elif not re.search(r"[^\W\d_]{4,}", (r.get("title") or "") + " " + r["name"].split(":")[-1].replace("_", " ")):
            # "s7001t": a library's accession code. The row would be named after
            # nothing a reader could search for.
            rej.append((r, "OPAQUE_TITLE", "neither the title nor the type name holds a word"))
        elif r.get("paging") == "none" and (tot is None or tot > page_for(r.get("bpf", 1))):
            rej.append((r, "OFFSET_REFUSED", "holds more than one request returns and its offset could not be verified: "
                        + (r.get("offset_plain") or "")[:200]))
        elif not r.get("ids_ok"):
            rej.append((r, "NO_FEATURE_ID", "the sample's features carry no distinct `id`, and no sortable property stood in"))
        else:
            keep[r["root"]].append(r)
    beats = collections.defaultdict(list)
    for root, rs in keep.items():
        # A type that pages, or fits in one request, before one that can only
        # ever show its first page; then the title's value words, a name
        # column, and size.
        def reach(r):
            whole = r["paging"] != "none" or (r.get("total") or 0) <= page_for(r["bpf"])
            return 0 if whole else 1
        rs.sort(key=lambda r: (reach(r), -r.get("score", 0), 0 if r.get("name_keys") else 1, -(r.get("total") or 0)))
        seen_titles = set()
        uniq = []
        for r in rs:                                          # one edition of a layer a server publishes per year
            k = re.sub(r"\d{2,4}", "#", (r.get("title") or r["name"]).lower())
            if k in seen_titles:
                rej.append((r, "SAME_TITLE_SERIES", "another type on this server has the same title apart from its digits"))
                continue
            seen_titles.add(k)
            uniq.append(r)
        rs = uniq
        for r in rs[a.per_root:]:
            rej.append((r, "OVER_ROOT_CAP", "measured and usable; --per-root %d kept this server's higher-ranked types" % a.per_root))
        for r in rs[:a.per_root]:
            beats["wfs" + beat_of(r["cc"])].append(r)
    for beat, rs in sorted(beats.items()):
        path = os.path.join(a.docs, "candidate-sources-batch%s.%s.txt" % (a.batch, beat))
        with open(path, "w", encoding="utf-8") as f:
            for r in rs:
                host = urllib.parse.urlsplit(r["root"]).netloc
                ident = "JO%s_WFS_%s" % (a.batch, hashlib.sha1((r["root"] + "|" + r["name"]).encode()).hexdigest()[:10].upper())
                paged = r["paging"] in ("offset", "offset+sort")
                tot = r.get("total")
                page = (page_override.get(ident) or paged_page_for(page_bytes.get(ident, r["bpf"]))) if paged else page_for(r["bpf"])
                url = feature_url(r["root"], r["name"], r["fmt"], page, start=0 if paged else None, srs=r["srs"], sort=r.get("sort"))
                opts = ["array_path=features", "id_keys=id",
                        "title_keys=" + ",".join(["properties." + k for k in r.get("name_keys", [])] + ["id"])]
                how = "one request of up to %d features, which holds the whole type" % page
                if paged:
                    opts += ["page_param=startIndex", "page_size=%d" % page, "page_zero_based=1"]
                    pages = math.ceil((tot or page) / page)
                    how = "%d features a page by startIndex" % page + (", ordered by %s" % r["sort"] if r.get("sort") else "")
                    # No byte bound on a run (2026-12-02, the owner's decision:
                    # "no 60mb or 50mb cap anywhere"). A type that fits in 200
                    # pages is read whole every run, whatever it weighs; only a
                    # type needing MORE than 200 requests cycles, which is the
                    # tree's request-count convention and not a size limit.
                    if pages > 200:
                        opts += ["page_max=200", "page_resume=1"]
                        how += ", read over a cycle of 200 pages a run"
                    elif pages > 15:
                        opts += ["page_max=%d" % min(200, pages + max(4, pages // 4))]
                if r.get("geom") == "Point" and r.get("point_order") == "lonlat":
                    opts += ["lon_key=geometry.coordinates.0", "lat_key=geometry.coordinates.1"]
                if not paged:
                    opts += ["pagination_ok=the whole type (%s features) fits in this one request of %d"
                             % ("{:,}".format(tot) if tot is not None else "under five", page)]
                opts += ["interval=604800", "timeout_ms=180000"]
                title = clean(r.get("title") or r["name"])
                cat = category_of(title, r["name"])
                name = clean("%s — %s [%s]" % (r["label"] or host, title, r["name"]))[:200]
                cols = ", ".join(r.get("props", [])[:8]) + (", ..." if r.get("n_props", 0) > 8 else "")
                desc = clean("WFS 2.0 feature type '%s' ('%s') served by %s (%s). GetFeature as GeoJSON%s, %s. "
                             "The server declared %s features on %s; %d properties (%s); geometry %s. "
                             "Enumerated from the server's own GetCapabilities."
                             % (r["name"], title, r["label"] or host, host, " in EPSG:4326" if r["srs"] else "", how,
                                "{:,}".format(tot) if tot is not None else "no count of its", today, r.get("n_props", 0), cols,
                                r.get("geom") or "none"))
                tags = ",".join(x for x in ["wfs", "gis", r["cc"], cat] if x)
                f.write("|".join([ident, "json", "any", cat, "gis-feature", tags, "https://" + host, name, name, url, url, desc,
                                  ";".join(opts)]) + "\n")
        print("%s: %d rows -> %s" % (beat, len(rs), path))
    rp = os.path.join(a.docs, "rejected-sources-batch%s.tsv" % a.batch)
    with open(rp, "w", encoding="utf-8") as f:
        # `id`: the id the type would have had (the same hash as the manifest
        # rows above), so id-keyed tools can join a rejected type; a whole
        # server refused below has no type and so no id.
        f.write("root\ttype\ttitle\tverdict\tdetail\tid\n")
        for r, v, d in rej:
            rid = "JO%s_WFS_%s" % (a.batch, hashlib.sha1((r["root"] + "|" + r["name"]).encode()).hexdigest()[:10].upper())
            f.write("\t".join([r["root"], r["name"], clean(r.get("title", "")), v, clean(d)[:300], rid]) + "\n")
        caps_path = os.path.join(a.out, "caps.jsonl")
        if os.path.exists(caps_path):
            for l in open(caps_path, encoding="utf-8"):
                c = json.loads(l)
                if not c.get("types"):
                    f.write("\t".join([c["root"], "", "", "NO_CAPABILITIES", clean("%s %s" % (c.get("status"), c.get("err", "")))[:300], ""]) + "\n")
                elif c.get("version", "") < "2.0.0":
                    f.write("\t".join([c["root"], "", "", "NOT_WFS_2", "the server answered version %s; count/startIndex are WFS 2.0" % c.get("version"), ""]) + "\n")
    print("rejected: %d -> %s" % (len(rej), rp))


# ── self-test ────────────────────────────────────────────────────────────
def self_test():
    caps = b"""<?xml version="1.0"?><wfs:WFS_Capabilities version="2.0.0" xmlns:wfs="http://www.opengis.net/wfs/2.0"
      xmlns:ows="http://www.opengis.net/ows/1.1"><ows:OperationsMetadata><ows:Operation name="GetFeature">
      <ows:Parameter name="outputFormat"><ows:AllowedValues><ows:Value>application/json</ows:Value></ows:AllowedValues>
      </ows:Parameter></ows:Operation></ows:OperationsMetadata><wfs:FeatureTypeList>
      <wfs:FeatureType><wfs:Name>ws:hospitales</wfs:Name><wfs:Title>Hospitales</wfs:Title>
        <ows:WGS84BoundingBox><ows:LowerCorner>-70 -23</ows:LowerCorner><ows:UpperCorner>-57 -9</ows:UpperCorner></ows:WGS84BoundingBox>
      </wfs:FeatureType><wfs:FeatureType><wfs:Name>ws:dem_tile_index</wfs:Name><wfs:Title>x</wfs:Title></wfs:FeatureType>
      </wfs:FeatureTypeList></wfs:WFS_Capabilities>"""
    fails = []

    def ok(cond, what):
        print("  %s  %s" % ("ok  " if cond else "FAIL", what))
        if not cond:
            fails.append(what)
    v, types, js = parse_caps(caps)
    ok(v == "2.0.0" and len(types) == 2 and js, "1 caps: version, two types, JSON declared — whatever the prefixes")
    ok(types[0]["bbox"] == [-70.0, -23.0, -57.0, -9.0], "2 caps: the WGS84 box is read lower/upper")
    ok(value_score(types[0]) > 0 and value_score(types[1]) == -1, "3 a tile index is skipped, a hospital layer is wanted")
    ok(category_of("Hospitales", "ws:hospitales") == "health" and category_of("Capa 7", "ws:c7") == "geospatial",
       "4 category from the title's own words, else geospatial")
    ok(category_of("Police stations", "x") == "safety", "5 'police station' is safety, not transport")
    props = collections.OrderedDict([("gid", [1, 2, 3, 4, 5]), ("nombre", ["a", "b", "c", "d", "e"]), ("tipo", [1, 1, 2, 2, 3]),
                                     ("codigo", ["1", "2", "3", "4", "5"])])
    ok(name_keys(props) == ["nombre"], "6 a name key is a string column; an all-digit one is not a name")
    ok(sort_candidates(props, 5) == ["gid"], "7 a sort key is integer AND distinct on the sample")
    ok(page_for(600) == 1000 and page_for(40_000) == 20 and page_for(6_000) == 200, "8 a single request for an unpageable type is sized from the sample")
    ok(paged_page_for(16_000) == 1000 and paged_page_for(578_000) == 50 and paged_page_for(50_000_000) == 5,
       "8b a paged request is sized so one response stays near PAGE_MEM_BYTES")
    u = feature_url("https://h/geoserver/ows", "ws:a b", "application/json", 500, start=0, srs=True, sort="gid")
    ok("typeNames=ws%3Aa%20b" in u and "startIndex=0" in u and u.endswith("&sortBy=gid") and "?service=WFS" in u,
       "9 the URL binds startIndex=0, encodes the type name and carries the sort")
    ok(feature_url("https://h/cgi?map=x", "a", "geojson", 5, srs=False).startswith("https://h/cgi?map=x&service=WFS"),
       "10 an endpoint that already has a query string is joined with &")
    ok(read_features(b'{"type":"FeatureCollection","features":[],"numberMatched":7}') == ([], 7)
       and read_features(b"<html>") == (None, None), "11 a page is not a feature collection; numberMatched is read")
    ok(fid({"id": "a.1"}) == "a.1" and fid({"id": ""}) is None and fid({}) is None, "12 an empty id is no id")
    print("self-test %s" % ("passed (0 failing)" if not fails else "FAILED: %d" % len(fails)))
    return 1 if fails else 0


def main():
    if "--self-test" in sys.argv:
        sys.exit(self_test())
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("caps")
    c.add_argument("--roots", required=True)
    c.add_argument("--out", required=True)
    c.add_argument("--jobs", type=int, default=16)
    c.add_argument("--timeout", type=int, default=60)
    p = sub.add_parser("probe")
    p.add_argument("--out", required=True)
    p.add_argument("--tree-urls")
    p.add_argument("--per-root", type=int, default=60)
    p.add_argument("--jobs", type=int, default=16)
    p.add_argument("--timeout", type=int, default=45)
    m = sub.add_parser("manifest")
    m.add_argument("--out", required=True)
    m.add_argument("--docs", required=True)
    m.add_argument("--batch", required=True)
    m.add_argument("--per-root", type=int, default=30)
    m.add_argument("--min-rows", type=int, default=10)
    m.add_argument("--engine-refused", help="TSV of host<TAB>reason: servers the ENGINE could not read")
    m.add_argument("--page-bytes", help="TSV of id<TAB>bytes per feature, as the ENGINE measured them")
    m.add_argument("--page-override", help="TSV of id<TAB>page<TAB>reason: rows the ENGINE measured unable to serve the page their size asks for")
    a = ap.parse_args()
    {"caps": cmd_caps, "probe": cmd_probe, "manifest": cmd_manifest}[a.cmd](a)


if __name__ == "__main__":
    main()
