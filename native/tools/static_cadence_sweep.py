#!/usr/bin/env python3
"""Classify the scheduled rows that read data which does not move in time.

A registry, a boundary layer, a WordPress page collection, a dataset
catalogue: re-reading one every six hours costs the upstream a request and
stores nothing new. This sweep reads every scheduled row's own declaration
(`./bin/japanosint --source-meta`) and names the ones that are STATIC, with
the rule that matched, so the scheduler can read them monthly or weekly
instead (core/static_cadence.def, core/static_cadence.c).

It is deliberately conservative, because the cost of a wrong answer is not
symmetric: a static row read too often costs a request; a live row read once
a month loses a month of events. So:

  * a row is a candidate only if nothing about it is time-relative: no
    {date}/{ago}/{wstart} token, no date window, not adaptive (a feed whose
    item dates already set its cadence), not transport and not realtime
    (declared under an hour), not a maintenance pod;
  * ANY volatile word in its name, description, record type or URL keeps it
    as declared — incidents, alerts, traffic, prices, procurement, news,
    observations, sensors, sanctions, vulnerabilities, positions, and their
    Japanese, French, Spanish, German, Italian, Portuguese and Dutch forms;
  * and then it must match a POSITIVE static class. A row no class names is
    left alone, whatever it is.

A classified row keeps its own declared interval if that is already slower.
Its reading is not frozen: while a page_resume cycle is in progress it runs
at the policy cadence, and the scheduler's stability measure only stretches
a static row further after complete reads that changed nothing.

Usage:
  ./bin/japanosint --source-meta > meta.tsv
  python3 tools/static_cadence_sweep.py meta.tsv \\
      --tsv ../docs/static-cadence-<date>.tsv --def core/static_cadence.def
  python3 tools/static_cadence_sweep.py --self-test
"""
import argparse
import collections
import csv
import multiprocessing
import os
import re
import sys

DAY = 86400
WEEK = 7 * DAY
MONTH = 30 * DAY

# ── what makes a row NOT static ─────────────────────────────────────────────
# Matched against name + description + record_type + url, lower-cased. Word
# boundaries where a short English word would otherwise hit inside another
# ("ais" in "raisons", "live" in "delivery").
VOLATILE = [
    r"\bincident", r"\boutage", r"\bclosure", r"\balert", r"\bwarning",
    r"\badvisor(y|ies)\b", r"\bemergenc", r"\blive\b", r"real[- ]?time",
    r"\btoday\b", r"\blatest\b", r"\brecent\b", r"\bnews\b", r"\bpress\b",
    r"\bevents?\b", r"\bcrime", r"\barrest", r"\b311\b", r"service request",
    r"\bdispatch", r"\btraffic", r"congestion", r"road ?works?", r"\bdetour",
    r"\bdelay", r"\bstatus\b", r"\bactive\b", r"\bcurrent\b", r"wildfire",
    r"\bfire (perimeter|incident|point|hotspot)", r"hot ?spot", r"earthquake",
    r"\bquake", r"seismic", r"tsunami", r"flood (warning|alert|watch)",
    r"river level", r"water level", r"\bgauge", r"rainfall", r"precipitation",
    r"\bweather", r"forecast", r"\bradar\b", r"observation", r"air quality",
    r"pollution", r"\bsensor", r"telemetry", r"\bprices?\b", r"\btariff",
    r"\bmarket", r"\btrad(e|ing)\b", r"exchange rate", r"\bstock", r"\bbids?\b",
    r"\btender", r"procurement", r"contract award", r"\bauction",
    r"\bapplications?\b", r"\brequests?\b", r"\bpermits?\b", r"\bissued\b", r"complaint", r"violation",
    r"inspection", r"enforcement", r"\brecalls?\b", r"sanction", r"\bcves?\b", r"\bcve-\d",
    r"vulnerab", r"malware", r"phish", r"\bthreat", r"\bioc\b", r"blocklist",
    r"botnet", r"\babuse", r"\bspam", r"\bflights?\b", r"\bvessel", r"\bais\b",
    r"ads-?b", r"\bpositions?\b", r"tracking", r"\bcamera", r"webcam",
    r"availability", r"occupancy", r"\bparking", r"bike ?share", r"vacanc",
    r"\bjobs?\b", r"listing", r"\bfor sale\b", r"rental", r"election",
    r"\bpoll", r"covid", r"outbreak", r"\bcases\b", r"mortality", r"\bdaily\b",
    r"\bhourly\b", r"\bweekly\b", r"\bminute", r"\bnotices?\b", r"bulletin",
    r"\bfeed\b", r"\brss\b", r"\batom\b", r"announcement", r"gazette",
    r"\bfilings?\b", r"disclosure", r"\bdocket", r"hearing", r"\bagenda",
    r"\bminutes\b", r"\bvotes?\b", r"\bbills?\b", r"question", r"\bposts?\b",
    r"\bcomments?\b", r"activity", r"timeline", r"\bchanges?\b", r"\bdiff\b",
    r"\bupdates?\b", r"snapshot", r"\bstream", r"capture", r"wayback",
    r"\bcert(ificate)?s? (log|transparency)", r"\bdns\b", r"\bbgp\b",
    r"\bscan", r"exposure", r"\bleak", r"\bbreach", r"\bpaste",
    r"\bcontracts?\b", r"sighting", r"survey ?123", r"appearance map",
    r"wait ?times?", r"progress", r"provisional", r"\bopen now\b",
    r"目撃", r"出没",
    # Japanese
    r"速報", r"警報", r"注意報", r"地震", r"津波", r"気象", r"天気", r"雨量",
    r"水位", r"停電", r"通行止", r"規制", r"事故", r"事件", r"災害情報",
    r"避難(情報|指示|勧告)", r"新着", r"お知らせ", r"最新", r"入札", r"公告",
    r"求人", r"価格", r"相場", r"運行", r"遅延", r"混雑", r"空き", r"開催",
    r"イベント", r"ニュース", r"更新情報", r"発表", r"報道", r"現在", r"時点",
    r"被害", r"感染", r"患者", r"火災", r"台風", r"降水", r"観測",
    # French, Spanish, Portuguese, Italian, German, Dutch
    r"\balerte", r"travaux", r"circulation", r"actualit", r"\bavis\b",
    r"march[ée]s? publics?", r"appel d.offres", r"perturbation", r"incidencia",
    r"\balerta", r"tr[áa]fico", r"\bobras\b", r"licitaci", r"noticias?",
    r"st[öo]rung", r"baustelle", r"\bverkehr", r"warnung", r"meldung",
    r"ausschreibung", r"\bstoring", r"wegwerkzaamheden", r"\bverkeer",
    r"melding", r"aanbesteding", r"\bavviso", r"\bbando", r"\bgara\b",
    r"notizie", r"aviso", r"not[íi]cias?", r"ocorr[êe]ncia",
]
# `\b` treats "_" as a word character, and GIS layer names are snake_case
# ("Active_Hurricanes"); these boundaries treat it as a separator.
def _bounds(p):
    """A `\\b` that opens an alternative becomes "no letter or digit before",
    any other `\\b` "no letter or digit after"."""
    p = re.sub(r"(^|(?<=[|(]))\\b", lambda m: r"(?<![A-Za-z0-9])", p)
    return p.replace(r"\b", r"(?![A-Za-z0-9])")


VOLATILE_RE = re.compile(_bounds("|".join(VOLATILE)), re.I)
TIME_TOKEN_RE = re.compile(r"\{(date|ago|wstart|wend)", re.I)

# ── what makes a row static ─────────────────────────────────────────────────
# (class, interval, url regex or None, text regex or None). The first class
# whose url AND text both match (a None side always matches) decides.
REFERENCE_WORDS = (
    r"regist(er|ry|re)\b|registr|directory|\binventor(y|ies)|boundar|"
    r"\bdistricts?\b|\bzon(e|es|ing)\b|parcel|cadastr|kadast|\baddress|"
    r"\bstreets?\b|centerline|centreline|\bbuildings?\b|footprint|"
    r"\bfacilit|\bstations?\b|\bschools?\b|hospital|\bclinics?\b|pharmac|"
    r"librar(y|ies)|museum|\bparks?\b|playground|monument|heritage|historic|"
    r"protected|land ?use|geolog|\bsoils?\b|contour|elevation|hydrograph|"
    r"watershed|catchment|\bcensus|\btracts?\b|municipalit|\bcommunes?\b|"
    r"\bwards?\b|postcode|postal code|\bzip ?codes?\b|code ?list|"
    r"classification|taxonom|gazetteer|place ?names|toponym|nomenclat|"
    r"glossary|\bhydrants?\b|\bvalves?\b|manhole|\bpipes?\b|\bmains\b|"
    r"\bculverts?\b|\bbridges?\b|\btrees?\b|\bwells?\b|\bmines?\b|deposit|"
    r"\bplots?\b|\blots?\b|\bblocks?\b|neighbou?rhood|\bpolygons?\b|"
    r"\bplan(ning)? ?(area|zone|unit)|\bschema\b|metadata|"
    r"一覧|名簿|区域|境界|地番|施設|所在地|台帳|地名|文化財|公園|学校|"
    r"避難所|指定|用途地域|土地利用|地質|河川区域|"
    r"limite|cadastre|parcelle|\bvoirie|b[âa]timent|[ée]quipement|"
    r"catastro|parcela|l[íi]mite|equipamiento|"
    r"flurst[üu]ck|grenze|geb[äa]ude|liegenschaft|perceel|grens|gebouw|"
    r"confin|particell|edifici"
)
REFERENCE_RE = re.compile(_bounds(REFERENCE_WORDS), re.I)

CLASSES = [
    # A GIS layer that is not about events is reference geography.
    ("gis-layer", MONTH,
     re.compile(r"/(feature|map|image)server/|service=wfs|request=getfeature|"
                r"typenames?=|/ows\?|/wfs\b", re.I), None),
    # WordPress pages, users and taxonomies: the site's furniture, not its news.
    ("wordpress-static", MONTH,
     re.compile(r"/wp-json/wp/v2/(pages|users|categories|tags|taxonomies|types)\b",
                re.I), None),
    # A data portal's list of its own datasets.
    ("dataset-catalogue", WEEK,
     re.compile(r"package_search|package_list|current_package_list|"
                r"/api/catalog/v1|/catalog/datasets|/metastore/schemas/dataset|"
                r"/api/3/action/organization_list|/api/datasets/?\?|"
                r"/views\.json|/data\.json\b", re.I), None),
    # A dataset or file whose own words say it is a register or reference.
    ("reference-dataset", MONTH,
     re.compile(r"/resource/[a-z0-9]{4}-[a-z0-9]{4}|datastore_search|"
                r"/api/1/datastore|/api/(explore|records)/|/exports/|\$skip|"
                r"\$top|sparql|\.(csv|zip|xlsx?|json|geojson|tsv|txt|kml|"
                r"kmz|xml)(\?|$)", re.I), REFERENCE_RE),
]


def text_of(r):
    """The row's own words and its URL PATH. Never the query string: parameter
    NAMES are protocol, not content (`request=GetFeature` is every WFS row,
    `status=` a filter), and reading them as words kept every WFS layer live."""
    url = r.get("url", "")
    path = re.sub(r"[?#].*$", "", url)
    return " ".join([r.get("name", ""), r.get("description", ""),
                     r.get("record_type", ""), path])


def classify(r):
    """(class, interval, reason) or (None, None, reason)."""
    if r.get("collector", "").startswith("_"):
        return None, None, "maintenance pod"
    try:
        declared = int(r.get("declared") or 0)
    except ValueError:
        return None, None, "declared interval unreadable"
    if declared <= 0:
        return None, None, "not scheduled"
    if declared < 3600:
        return None, None, "realtime (declared under an hour)"
    if (r.get("category") or "") == "transport":
        return None, None, "transport (realtime by policy)"
    if r.get("adaptive") == "1":
        return None, None, "adaptive: its item dates set its cadence"
    if (r.get("window_days") or "0") not in ("", "0"):
        return None, None, "date window: a live tail"
    url = r.get("url", "")
    if TIME_TOKEN_RE.search(url):
        return None, None, "time-relative url token"
    m = VOLATILE_RE.search(text_of(r))
    if m:
        return None, None, "volatile word: " + m.group(0)
    # The positive class reads the row's own WORDS, never its URL: a host or
    # path ("/street-view/", "boundary-api") says nothing about the data.
    text = " ".join([r.get("name", ""), r.get("description", ""),
                     r.get("record_type", "")])
    for cls, iv, url_re, text_re in CLASSES:
        if url_re and not url_re.search(url):
            continue
        if text_re:
            t = text_re.search(text)
            if not t:
                continue
            return cls, max(iv, declared), "reference word: " + t.group(0)
        return cls, max(iv, declared), "url shape"
    # Its author already declared it a week or slower, and nothing about it is
    # live: honour that declaration above the system-wide policy too.
    if declared >= WEEK:
        return "declared-static", declared, "declared %d s, no volatile word" % declared
    return None, None, "no static class matched"


def classify_all(rows):
    """[classify(r) for r in rows], in order, over forked workers: each row is
    independent and the word lists are long, so one process took minutes."""
    n = min(8, os.cpu_count() or 1)
    if n <= 1 or len(rows) < 5000 or "fork" not in multiprocessing.get_all_start_methods():
        return [classify(r) for r in rows]
    with multiprocessing.get_context("fork").Pool(n) as pool:
        return pool.map(classify, rows, chunksize=2000)


def read_meta(path):
    csv.field_size_limit(1 << 30)
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        return list(csv.DictReader(f, delimiter="\t", quoting=csv.QUOTE_NONE))


def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("meta", nargs="?")
    ap.add_argument("--tsv", help="per-row evidence: every classified row")
    ap.add_argument("--def", dest="defpath", help="write core/static_cadence.def")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args(argv)
    if a.self_test:
        return self_test()
    if not a.meta:
        ap.error("meta TSV required")
    rows = read_meta(a.meta)
    out, why = [], collections.Counter()
    for r, (cls, iv, reason) in zip(rows, classify_all(rows)):
        if cls is None:
            why[reason.split(":")[0]] += 1
            continue
        out.append((r["id"], cls, iv, int(r["declared"]), reason, r.get("name", "")))
    out.sort(key=lambda o: o[0].encode())   # strcmp order: the C side bsearches
    by = collections.Counter(o[1] for o in out)
    print(f"{len(rows)} scheduled rows; {len(out)} classified static")
    for k, v in by.most_common():
        print(f"  {k:20s} {v}")
    print("left as declared:")
    for k, v in why.most_common():
        print(f"  {k:45s} {v}")
    if a.tsv:
        with open(a.tsv, "w", encoding="utf-8") as f:
            f.write("id\tclass\tinterval_sec\tdeclared_sec\treason\tname\n")
            for o in out:
                f.write("\t".join([o[0], o[1], str(o[2]), str(o[3]),
                                   o[4].replace("\t", " "),
                                   o[5].replace("\t", " ")[:160]]) + "\n")
    if a.defpath:
        with open(a.defpath, "w", encoding="utf-8") as f:
            f.write("/* core/static_cadence.def — GENERATED by "
                    "tools/static_cadence_sweep.py; do not edit by hand.\n"
                    " * One line per scheduled row whose data does not move in "
                    "time: SC(id, interval_sec, class).\n * Evidence per row: "
                    "docs/static-cadence-*.tsv. Sorted by id (bsearch). */\n")
            for o in out:
                f.write(f"SC({c_str(o[0])}, {o[2]}, {c_str(o[1])})\n")
    return 0


def self_test():
    fails = 0

    def row(**kw):
        base = dict(id="x", collector="c", category="government", declared="86400",
                    adaptive="0", record_type="", page_resume="0", window_days="0",
                    url="", name="", description="")
        base.update(kw)
        return base

    cases = [
        (row(url="https://g/arcgis/rest/services/a/FeatureServer/0/query?f=json",
             name="City — Parcels"), "gis-layer"),
        (row(url="https://g/arcgis/rest/services/a/FeatureServer/0/query",
             name="City — Traffic Incidents"), None),          # volatile
        (row(url="https://g/arcgis/rest/services/a/MapServer/2/query",
             name="停電状況"), None),                             # Japanese volatile
        (row(url="https://s/wp-json/wp/v2/pages?per_page=100"), "wordpress-static"),
        (row(url="https://s/wp-json/wp/v2/posts?per_page=100"), None),
        (row(url="https://d/api/3/action/package_search?rows=100"), "dataset-catalogue"),
        (row(url="https://d/resource/abcd-1234.json", name="Building permits issued"), None),
        (row(url="https://d/resource/abcd-1234.json", name="School locations"), "reference-dataset"),
        (row(url="https://d/resource/abcd-1234.json", name="Payroll"), None),  # no class
        (row(url="https://g/FeatureServer/0/query?where=d>'{date-7d}'"), None),
        (row(url="https://g/FeatureServer/0/query", adaptive="1"), None),
        (row(url="https://g/FeatureServer/0/query", category="transport"), None),
        (row(url="https://g/FeatureServer/0/query", declared="1800"), None),
        (row(url="https://g/FeatureServer/0/query", window_days="7"), None),
        (row(url="https://g/FeatureServer/0/query", collector="_maint"), None),
        (row(url="https://e/exports/csv", name="Sanctions list"), None),
        (row(url="https://g/ows?service=WFS&request=GetFeature&typeNames=a:dams", name="africa dams"), "gis-layer"),
        (row(url="https://g/FeatureServer/3/query", name="Active_Hurricanes_Sampler"), None),
        (row(url="https://g/FeatureServer/0/query", name="Bear sighting points"), None),
        (row(url="https://g/FeatureServer/0/query", name="LOD1_UseDistrict"), "gis-layer"),
        (row(url="https://d/street-tree/resource/abcd-1234.json", name="Payroll"), None),
    ]
    for r, want in cases:
        got = classify(r)[0]
        if got != want:
            fails += 1
            print(f"FAIL {r['name'] or r['url']}: got {got}, want {want}")
    # a row already declared slower keeps its own (slower) interval
    cls, iv, _ = classify(row(url="https://g/FeatureServer/0/query", declared=str(365 * DAY)))
    if iv != 365 * DAY:
        fails += 1
        print(f"FAIL slower declaration not kept: {iv}")
    # a quiet row its author declared weekly is honoured; a live one is not
    for r, want in [(row(url="https://x/api?x=1", name="Payroll", declared=str(WEEK)), "declared-static"),
                    (row(url="https://x/api?x=1", name="Crime Incidents", declared=str(WEEK)), None)]:
        if classify(r)[0] != want:
            fails += 1
            print(f"FAIL declared-static {r['name']}: {classify(r)[0]}")
    print("self-test passed (0 failing)" if not fails else f"self-test: {fails} failing")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
