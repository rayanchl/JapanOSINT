#!/usr/bin/env python3
"""data.gouv.fr tabular-API rows: from probed candidates to hpengine tables.

    frtab_gen.py BATCH POOL.json PROBE.jsonl OUTDIR [--limit N] [--exclude IDS] [--force]

POOL.json: one object per data.gouv.fr resource (rid, rtitle, sha, mod, d = its
dataset: title, slug, organization, tags, metric.views), cut from the daily
catalogue export. PROBE.jsonl: one line per rid (v, n = meta.total, rows = the
first 100 records), last line wins. Every OK table of 5 to 300,000 rows
(MAXROWS: 30 runs of 10,000; a larger one would be stale before it was read once)
becomes one scheduled row reading the whole table 200 a page (the API's
maximum) in __id order, by the API's own links.next: a page past the last one
answers HTTP 500, so a page-number walk would spend retries on every table and
call a table of exactly N x 200 rows a failed walk. Left out, with a count per reason: a table whose total
and first rows equal an earlier one's, a resource any collector already names,
and a dataset whose (specific) title a registered row already carries.

After a beat ships the C is the maintained copy; --force to overwrite.
"""
import argparse
import collections
import glob
import hashlib
import json
import os
import re
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "ckan"))
import ckan_common as C  # noqa: E402

MAXROWS = 300000
# (beat, category, record_type, pattern over title + tags). First match wins.
THEMES = [
    ("frsafe", "crime", "safety-record", r"delinquan|crimes?\b|delits|infraction|police|gendarmerie|penitenti|detenu|"
     r"main de justice|judiciaire|justice|incendie|secours|sapeur|accident|violences|stupefiant|securite (civile|routiere|interieure)|videoprotection|radars|\bsirenes\b|alerte"),
    ("frpol", "politics", "political-record", r"election|electora|scrutin|bureaux? de vote|\belus?\b|elue|parrainage|deliberation|conseil municipal|"
     r"conseil communautaire|temps de parole|referendum|depute|senat|legislatives|municipales|presidentielle|candidat"),
    ("frhealth", "health", "health-record", r"\bsante\b|hopita|medicament|medecin|covid|vaccin|epidemi|soins|handicap|ehpad|deces|maladie|"
     r"pharmac|defibrillateur|\bdae\b|grippe|cancer|hospitali|autonomie|medic|baignade|variole|virus|dentaire|infirmier|addict|sanitaire"),
    ("frmob", "transport", "transport-record", r"transport|covoiturage|recharge|irve|sdirve|mobilite|velo|cyclable|parking|stationnement|trafic|"
     r"routier|\bgares?\b|ferroviaire|aeroport|aviation|\bbus\b|tramway|vehicul|circulation|\bports?\b|navigation|voirie"),
    ("frenv", "environment", "environment-record", r"environnement|\beaux?\b|dechet|energie|energetique|climat|foret|biodivers|espece|pollution|"
     r"\bair\b|emission|carbone|ecolog|arbres?\b|risque|inondation|electricite|\bgaz\b|photovolta|eolien|assainissement|epuration|captage|cours d eau|riviere|chasse|meteo|agricol|agricult|"
     r"bilan (de )?ges|recyclage|tri selectif|artificialis|nature|faune|flore|bois\b|peche|pesticide|phyto"),
    ("frfin", "finance", "public-finance-record", r"budget|subvention|marches? publics?|commande publique|decp|compte administratif|comptes? |"
     r"depense|finance|fiscal|impot|\btaxe|dotation|dette|achats?|emprunt|tarif|aides? |fonds|credits|recettes"),
    ("fredu", "education", "education-record", r"ecoles?\b|college|lycee|enseign|eleve|etudiant|universit|educati|scolaire|recherche|diplome|\bformations?\b|creche|petite enfance"),
    ("frcult", "culture", "culture-record", r"cultur|musee|patrimoine|monument|bibliothe|mediathe|\barchives\b|tourisme|touristique|sport|festival|spectacle|"
     r"cinema|\blivres?\b|\bart\b|sculpture|oeuvre|photograph|histor|associations?|loisir|hebergement|musique|theatre|camping|jeux|prenoms?"),
]
ELSE = ("frgov", "government", "government-record")


def norm(s):
    return re.sub(r"[^a-z0-9]+", " ", unicodedata.normalize("NFKD", (s or "").lower()).encode("ascii", "ignore").decode()).strip()


def theme(d):
    for b, cat, rt, pat in THEMES:
        if re.search(pat, norm(d["title"])):
            return b, cat, rt
    # No theme word in the title: the theme MOST of the tags name. A tag list
    # can mention everything once, so a tie is no answer.
    n = collections.Counter()
    for i, (_, _, _, pat) in enumerate(THEMES):
        n[i] = sum(1 for t in d["tags"].split(",") if re.search(pat, norm(t)))
    top = n.most_common(2)
    if top[0][1] > top[1][1]:
        return THEMES[top[0][0]][:3]
    return ELSE


def cs(s, n):
    s = re.sub(r"https?://", "", re.sub(r"\s+", " ", str(s or ""))).strip()
    if len(s) > n:
        s = s[:n].rsplit(" ", 1)[0] + "..."
    # `??(`-style trigraphs are text in C17 but -Wall warns about them
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("??", "? ?")


BADKEY = re.compile(r'[,+"\\;|.\[\]\n\r\t]')


def usable(k):
    return not k.startswith("_") and not BADKEY.search(k) and k == k.strip() and 0 < len(k) < 80


def title_keys(recs):
    """A naming column (ckan_common.pick_title), else the first up to three
    filled text/year columns composed, so a statistic is named by its
    dimensions and not by its row number."""
    t = C.pick_title([{k: v for k, v in r.items() if usable(k)} for r in recs])
    if t:
        return t
    dims = []
    for k in recs[0]:
        if not usable(k):
            continue
        v = [r.get(k) for r in recs if r.get(k) not in (None, "")]
        if len(v) < 0.8 * len(recs) or (len(recs) > 1 and len(set(map(str, v))) == 1):
            continue
        if all(isinstance(x, str) and len(x) < 90 and not x.startswith("http") for x in v) or \
           all(isinstance(x, int) and not isinstance(x, bool) and 1900 <= x <= 2100 for x in v):
            dims.append(k)
        if len(dims) == 3:
            break
    return "+".join(dims)


def date_key(recs):
    for k in recs[0]:
        if not usable(k) or re.search(r"naiss|birth|fin\b|echeance|expir", norm(k)):
            continue
        v = [r.get(k) for r in recs if r.get(k)]
        if len(v) >= 0.8 * len(recs) and all(isinstance(x, str) and re.match(r"(19|20)\d\d-\d\d-\d\d", x) for x in v):
            return k
    return ""


def registered():
    rids, names = set(), set()
    for f in glob.glob(os.path.join(NATIVE, "collectors", "**", "*.[ci]*"), recursive=True):
        with open(f, encoding="utf-8", errors="replace") as fh:
            t = fh.read()
        if ".fr" not in t and "opendatasoft" not in t:
            continue
        if "data.gouv.fr" in t and "hp3b97_fr" not in f:
            rids.update(re.findall(r"data\.gouv\.fr/[^\"]*?([0-9a-f]{8}-[0-9a-f-]{27})", t))
        if "hp3b97_fr" not in f:
            for n in re.findall(r'\.name = "((?:[^"\\]|\\.)*)"', t):
                for part in [n] + re.split(r" [-—–:|] ", n):
                    if len(norm(part)) > 30:
                        names.add(norm(part))
    return rids, names


def self_test():
    d = {"title": "", "tags": ""}
    for title, tags, want in (("Base Sirene des entreprises", "", "frgov"), ("Sirènes d'alerte", "", "frsafe"),
                              ("Registre des informations publiques", "", "frgov"), ("Formations continues", "", "fredu"),
                              ("Budget primitif 2017", "", "frfin"), ("Liste", "velo,parking,sante", "frmob"),
                              ("Liste", "velo,sante", "frgov")):
        assert theme(dict(d, title=title, tags=tags))[0] == want, (title, theme(dict(d, title=title, tags=tags)))
    recs = [{"__id": i, "reg": "R%d" % (i % 2), "src": "x", "mois": "2020-0%d-01" % (i % 3 + 1), "n": i, "a,b": "k"} for i in range(9)]
    assert title_keys(recs) == "reg+mois", title_keys(recs)
    assert date_key(recs) == "mois"
    assert date_key([{"Date de naissance": "1950-01-01"}]) == ""
    assert cs('a "b" http://x\n y', 50) == 'a \\"b\\" x y'
    print("frtab_gen self-test: OK")


def main():
    if sys.argv[1:] == ["--self-test"]:
        return self_test()
    ap = argparse.ArgumentParser()
    for x in ("batch", "pool", "probe", "outdir"):
        ap.add_argument(x)
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--org-cap", type=int, default=45)
    ap.add_argument("--exclude", help="file of ids to leave out (engine failures)")
    ap.add_argument("--only", help="file of ids to choose from (the audited ones)")
    ap.add_argument("--pdate", required=True)
    ap.add_argument("--tsv", help="write id, dataset, publisher, resource, rows")
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    out = set(open(a.exclude).read().split()) if a.exclude else set()
    only = set(open(a.only).read().split()) if a.only else None
    probe = C.read_jsonl_last(a.probe, "rid")
    rids, names = registered()
    why, seen, orgs, rows = collections.Counter(), set(), collections.Counter(), []
    pool = json.load(open(a.pool, encoding="utf-8"))
    pool.sort(key=lambda r: (r.get("extra", 0), -int(r["d"]["metric.views"] or 0), r["rid"]))
    for r in pool:
        d, p = r["d"], probe.get(r["rid"])
        id_ = "JO%s_FRTAB_%s" % (a.batch, hashlib.sha1(r["rid"].encode()).hexdigest()[:10].upper())
        if not p or p["v"] != "OK":
            why["probe " + (p["v"] if p else "none")] += 1
            continue
        dg = hashlib.sha1(json.dumps([p["n"], [{k: v for k, v in x.items() if k != "__id"} for x in p["rows"]]],
                                     sort_keys=True).encode()).hexdigest()
        w = ("under 5 rows" if p["n"] < 5 else "over %d rows" % MAXROWS if p["n"] > MAXROWS else
             "resource already registered" if r["rid"] in rids else
             "dataset title already registered" if norm(d["title"]) in names else
             "same content as another table" if dg in seen else
             "one column" if len(p["rows"][0]) < 3 else
             "scanner payload" if any(isinstance(v, str) and C.PAYLOAD.search(v) for x in p["rows"] for v in x.values()) else
             "no usable title column" if not title_keys(p["rows"]) else
             "engine" if id_ in out else
             "not audited" if only is not None and id_ not in only else
             "publisher cap" if orgs[d["organization"]] >= a.org_cap else "")
        if w:
            why[w] += 1
            continue
        if a.limit and len(rows) >= a.limit:
            why["over the limit"] += 1
            continue
        seen.add(dg)
        orgs[d["organization"]] += 1
        rows.append((theme(d), id_, r, p))
    print(len(rows), "rows,", len(orgs), "publishers;", dict(why))
    beats = collections.defaultdict(list)
    for t, id_, r, p in rows:
        beats[t[0]].append((id_, t, r, p))
    for b, lst in sorted(beats.items()):
        path = "%s/hp3b%s_%s.c" % (a.outdir, a.batch, b)
        if os.path.exists(path) and not a.force:
            sys.exit("%s exists: the C is the maintained copy (--force to overwrite)" % path)
        lst.sort()
        with open(path, "w", encoding="utf-8") as f:
            f.write("/* Batch %s: French public bodies' tables on data.gouv.fr, read whole through its\n"
                    " * tabular API. First written by tools/frtab/frtab_gen.py; readings in\n"
                    " * docs/verified-sources-batch%s.tsv. */\n"
                    '#include "lib/hpengine.h"\n\nstatic const hp_source HP3B%s_%s[] = {\n' % (a.batch, a.batch, a.batch, b.upper()))
            for id_, (_, cat, rt), r, p in lst:
                d = r["d"]
                big = p["n"] > 3800
                nm = cs(d["title"], 110)
                if r.get("extra") and norm(r["rtitle"]) != norm(d["title"]):
                    nm += " - " + cs(r["rtitle"], 70)
                dk = date_key(p["rows"])
                f.write('''  { .id = "%s", .name = "%s (%s)",
    .category = "%s", .portal = "https://www.data.gouv.fr/datasets/%s",
    .record_type = "%s",
    .tags = "\\"france\\",\\"data-gouv\\",\\"tabular-api\\",\\"open-data\\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://tabular-api.data.gouv.fr/api/resources/%s/data/?__id__sort=asc&page=1&page_size=200",
    .array_path = "data",
    .id_keys = "__id",
    .title_keys = "%s",%s
    .interval = 604800,
    .next_path = "links.next",
    .page_max = %d,%s
    .total_path = "meta.total",
    .timeout_ms = 60000,
    .description = "%s. Table '%s' of this data.gouv.fr dataset, published by %s: %d rows when probed on %s, "
      "read whole in row order, 200 a page%s." },
''' % (id_, nm, cs(d["organization"], 60), cat, d["slug"], rt, r["rid"], title_keys(p["rows"]),
                    '\n    .date_keys = "%s",' % dk if dk else "", 50 if big else 20,
                    "\n    .page_resume = 1," if big else "", cs(d["title"], 200), cs(r["rtitle"], 120),
                    cs(d["organization"], 120), p["n"], a.pdate, ", over a cycle when it does not fit one run" if big else ""))
            f.write("};\nHP_REGISTER_TABLE(HP3B%s_%s)\n" % (a.batch, b.upper()))
        print("  %s %d" % (b, len(lst)))
    if a.tsv:
        with open(a.tsv, "w", encoding="utf-8") as f:
            f.write("id\tbeat\tresource_id\tdataset\tpublisher\trows_declared\ttitle_keys\n")
            for t, id_, r, p in sorted(rows, key=lambda x: x[1]):
                f.write("\t".join(re.sub(r"\s+", " ", str(x)) for x in (id_, t[0], r["rid"], r["d"]["title"], r["d"]["organization"],
                                                 p["n"], title_keys(p["rows"]))) + "\n")


if __name__ == "__main__":
    main()
