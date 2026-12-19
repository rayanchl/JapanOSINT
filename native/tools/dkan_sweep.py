#!/usr/bin/env python3
"""DKAN datastores as a method: ask a DKAN portal's own metastore what it
publishes, probe each dataset's datastore once, and write batch manifests.

  dkan_sweep.py probe    --out DIR [SITE ...]      one request per dataset, paced per host
  dkan_sweep.py manifest --out DIR --tree-ids FILE --batch N --docs DIR [--sites a,b] [--min-rows N]

`probe` reads <base>/api/1/metastore/schemas/dataset/items and, per dataset,
<base>/api/1/datastore/query/<id>/0?limit=3&rowIds=true (count, columns,
record_number). `manifest` turns the probe files into
candidate-sources-batch<N>.<site>.txt rows plus a rejected TSV.

What the probe MEASURED about this API family (2026-11-27, four CMS portals):
  * `limit` is validated: 500 is the maximum on openpaymentsdata.cms.gov and
    data.healthcare.gov (501 answers HTTP 400 naming the bound), so every row
    asks for 500;
  * `rowIds=true` adds `record_number`, the datastore's own serial key (step 5
    on these hosts: 1, 6, 11 ...), which is the only field unique on every
    dataset — the datasets publish no row id of their own;
  * `sorts[0][property]=record_number` is validated too (an unknown column is
    HTTP 400) and honoured (asc and desc answer different pages), so an offset
    walk under it is stable; an unknown PARAMETER is ignored;
  * `count` is the dataset's declared total, on every page.

And what the first engine sweep measured (2026-11-29, openpaymentsdata.cms.gov):
  * a LARGE page is cut short under concurrency, with HTTP 200 and no error —
    the body simply ends mid-record — and the portal's cache then serves that
    cut copy for up to an hour (`cache-control: max-age` ~3600), so a retry
    reads the same truncated bytes. Pages of 5.7 MB (500 rows x 252 columns):
    0 of 24 cut read one at a time, 4 of 24 at two concurrent requests, 3 of
    18 at six. Pages of 2.3 MB and 1.2 MB (200 and 100 rows): 0 of 30 each at
    two concurrent. So `manifest --page-bytes <probe TSV>` sizes each row's
    page to stay at or under PAGE_BYTES_MAX: 500 rows, else 200, else 100.
"""
import argparse, json, math, os, re, ssl, sys, threading, time
import urllib.error, urllib.parse, urllib.request
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jo_tls                                                  # noqa: E402

# The project identity, as core/host_agents.def's HA_NOCOLLECTOR states it.
UA = "JapanOSINT/1.0 (+https://github.com/RCorp/OSINTsaas; contact via repo issues)"
SITES = {
    "cmspd":    dict(base="https://data.cms.gov/provider-data", label="CMS Provider Data Catalog", tag="cms,provider-data"),
    "openpay":  dict(base="https://openpaymentsdata.cms.gov", label="CMS Open Payments", tag="cms,open-payments"),
    "hcgov":    dict(base="https://data.healthcare.gov", label="HealthCare.gov data", tag="cms,healthcare-gov,insurance"),
    "medicaid": dict(base="https://data.medicaid.gov", label="Medicaid.gov data", tag="cms,medicaid", app_stores=True),
}


def nonprod(title):
    """Why a dataset is an application's NON-PRODUCTION backing store, or None.

    data.medicaid.gov's metastore lists, beside its published datasets, the
    tables its own web applications read (DQ Atlas: `<env>Auto_*`; the Medicaid
    Scorecard and Core Set sites: `Scorecard|CoreSet <table> v<ver> (<env>)`),
    once per deployment environment. Measured 2026-11-30 on 430 usable
    datasets: 134 are such tables and 17 of them are the production copy.
    A development, test or local copy answers, parses and stores like any
    other dataset, and would be filed as Medicaid data under a real-looking
    name, so only a copy whose own title says production is kept; one whose
    title names no environment is not guessed at."""
    t = title or ""
    m = re.match(r"([A-Za-z]+)Auto_", t)
    if m:
        return None if m.group(1) == "prod" else "the %s copy of an application table (%sAuto_*)" % (m.group(1), m.group(1))
    if re.search(r"scorecard|coreset", t, re.I):
        e = re.search(r"\(([^)]*)\)\s*$", t)
        if not e:
            return "an application table whose title names no environment"
        return None if e.group(1).strip().lower() in ("production", "prod") else "the '%s' copy of an application table" % e.group(1).strip()
    return None
SORT = "rowIds=true&sorts%5B0%5D%5Bproperty%5D=record_number&sorts%5B0%5D%5Border%5D=asc"
PAGE = 500
PAGE_BYTES_MAX = 2_500_000      # measured safe at 2.3 MB; cuts seen from 4.2 MB up


def _ctx():
    # THE TLS context for tools (native/tools/jo_tls.py; CLAUDE.md rule 4):
    # the system roots plus the intermediates the engine loads, verification
    # on. CURL_CA_BUNDLE, which the old private context honoured, is added on
    # top so a run that relied on it reaches the same hosts.
    c = jo_tls.context()
    ca = os.environ.get("CURL_CA_BUNDLE")
    if ca and os.path.exists(ca):
        c.load_verify_locations(ca)
    assert c.verify_mode == ssl.CERT_REQUIRED and c.check_hostname
    return c


def get(u, t=90):
    req = urllib.request.Request(u, headers={"User-Agent": UA, "Accept": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=t, context=_ctx()) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()
    except Exception as e:                      # transport: recorded, never guessed
        return 0, str(e).encode()


def probe_site(key, out, gap):
    base = SITES[key]["base"]
    st, b = get(base + "/api/1/metastore/schemas/dataset/items?show-reference-ids=false", 180)
    if st != 200:
        print("%s: metastore HTTP %s" % (key, st), file=sys.stderr)
        return
    ds = json.loads(b)
    p = os.path.join(out, key + "_probe.jsonl")
    done = set()
    if os.path.exists(p):
        for l in open(p):
            try:
                done.add(json.loads(l)["id"])
            except Exception:
                pass
    with open(p, "a") as f:
        for d in ds:
            i = d.get("identifier")
            if not i or i in done:
                continue
            u = base + "/api/1/datastore/query/%s/0?limit=3&offset=0&rowIds=true&count=true&schema=true" % urllib.parse.quote(i)
            st, b = get(u)
            if st in (0, 429, 502, 503, 504):
                time.sleep(8)
                st, b = get(u)
            th = [(x.get("data") if isinstance(x, dict) else str(x)) for x in (d.get("theme") or [])]
            rec = {"id": i, "title": d.get("title"), "status": st, "modified": d.get("modified"),
                   "theme": [t for t in th if t], "desc": (d.get("description") or "")[:600]}
            try:
                j = json.loads(b)
                rs = j.get("results") or []
                rec["count"] = j.get("count")
                rec["n"] = len(rs)
                rec["cols"] = list(rs[0].keys()) if rs else []
                rec["rn"] = [x.get("record_number") for x in rs]
                if st != 200:
                    rec["err"] = str(j)[:200]
            except Exception:
                rec["err"] = b[:200].decode("utf-8", "replace")
            f.write(json.dumps(rec, ensure_ascii=False) + "\n")
            f.flush()
            time.sleep(gap)
    print("%s: %d datasets in the metastore" % (key, len(ds)))


def clean(s):
    return re.sub(r"\s+", " ", (s or "").replace("|", "/").replace("\\", "/")).strip()


NAMEPAT = [r"^facility_name$", r"^provider_name$", r"^hospital_name$", r"^organization_name$",
           r"^legal_business_name$", r"^company_name$", r"^plan_marketing_name$", r"^issuer_name$",
           r"^amgpo_name$", r"^recipient_name$", r"^teaching_hospital_name$", r"^measure_name$",
           r"^ndc_description$", r"^product_name$", r"^drug_name$",
           r"name$", r"_name_", r"^name", r"title", r"description$", r"question"]


QUALPAT = (r"state|state_name|state_abbreviation|stateid|ndc|ndc11|year|quarter|month|"
           r"measure_id|measureid|reporting_period|enrollment_year|enrollment_month|plan_year|period")


def title_keys(cols):
    cols = [c for c in cols if c != "record_number"]
    picks = []
    for p in NAMEPAT:
        for c in cols:
            if re.search(p, c) and c not in picks:
                picks.append(c)
                break
        if len(picks) >= 2:
            break
    if not picks and cols:
        picks = [cols[0]]
    # The name alone is often a DIMENSION ("Alabama" on every enrolment row of
    # a state, one labeler on thousands of drug rows; the DQ Atlas tables read
    # "6" for every record). Where the table also carries the usual qualifiers,
    # the first candidate composes them; a record missing one falls back to the
    # bare name. Titles only: the id is record_number either way.
    quals = [c for c in cols if c not in picks and re.fullmatch(QUALPAT, c)][:3]
    if quals and picks:
        picks = ["+".join([picks[0]] + quals)] + picks
    return picks + ["record_number"]


def ident(batch, key, i):
    if re.fullmatch(r"[0-9a-z]{4}-[0-9a-z]{4}", i):
        return "JO%s_%s_%s" % (batch, key.upper(), i.upper().replace("-", "_"))
    if re.fullmatch(r"[0-9a-f]{8}-[0-9a-f-]{27}", i.lower()):
        return "JO%s_%s_%s" % (batch, key.upper(), i.replace("-", "")[:10].upper())
    # any other identifier (a slug): its own letters and digits, so the id reads
    # as the dataset it names and two slugs cannot collapse to one empty suffix
    return "JO%s_%s_%s" % (batch, key.upper(), re.sub(r"[^0-9A-Za-z]+", "_", i).strip("_").upper()[:40])


def page_bytes(path):
    """id -> bytes per row, from a probe_hp_batch.py TSV (id, url, verdict, kind, items, http, bytes)."""
    out = {}
    if not path:
        return out
    for l in open(path):
        c = l.rstrip("\n").split("\t")
        if len(c) >= 7 and c[4].isdigit() and c[6].isdigit() and int(c[4]) > 0:
            out[c[0]] = int(c[6]) / int(c[4])
    return out


def page_for(per_row):
    """The largest of 500 / 200 / 100 / 50 / 20 / 5 rows whose page stays under
    PAGE_BYTES_MAX. The small steps exist for tables whose one column is a
    serialised document: data.medicaid.gov's prodAuto_states_measures is about
    425 KB a ROW, and its datastore answers HTTP 503 ("Technical Difficulties")
    to a 100-row page of it."""
    if per_row is None:
        return PAGE
    for n in (PAGE, 200, 100, 50, 20, 5):
        if per_row * n <= PAGE_BYTES_MAX:
            return n
    return 5


def manifest(a):
    tree = set(open(a.tree_ids).read().split()) if a.tree_ids else set()
    per_row = page_bytes(a.page_bytes)
    since = dict(x.split("=", 1) for x in a.modified_since.split(",") if "=" in x)
    rej = []
    for key in (a.sites.split(",") if a.sites else SITES):
        si = SITES[key]
        p = os.path.join(a.out, key + "_probe.jsonl")
        if not os.path.exists(p):
            continue
        rows, seen = [], set()
        for l in open(p):
            r = json.loads(l)
            i = r["id"]
            if i in seen:
                continue
            seen.add(i)
            if i.lower() in tree:
                rej.append((key, i, r.get("title"), "ALREADY_REGISTERED", "a registered row already reads this datastore"))
                continue
            if r["status"] != 200:
                rej.append((key, i, r.get("title"), "HTTP_%s" % r["status"], (r.get("err") or "")[:160]))
                continue
            cnt = int(r.get("count") or 0)
            if not r.get("n") or cnt <= 0:
                rej.append((key, i, r.get("title"), "EMPTY_RESULTSET", "the datastore answers 200 with no rows"))
                continue
            if not r.get("rn") or not r["rn"][0]:
                rej.append((key, i, r.get("title"), "NO_ROW_ID", "rowIds=true returned no record_number"))
                continue
            if cnt < a.min_rows:
                rej.append((key, i, r.get("title"), "BELOW_MIN_ROWS", "%d rows, under --min-rows %d" % (cnt, a.min_rows)))
                continue
            why = nonprod(r.get("title")) if si.get("app_stores") else None
            if why:
                rej.append((key, i, r.get("title"), "NON_PRODUCTION", why))
                continue
            if key in since and (r.get("modified") or "")[:10] < since[key]:
                rej.append((key, i, r.get("title"), "NOT_CURRENT",
                            "modified %s, before the %s cut-off for this portal" % ((r.get("modified") or "?")[:10], since[key])))
                continue
            page = page_for(per_row.get(ident(a.batch, key, i)))
            pages = math.ceil(cnt / page)
            opts = ["array_path=results", "id_keys=record_number", "title_keys=" + ",".join(title_keys(r["cols"])),
                    "page_param=offset", "page_size=%d" % page]
            if pages > 200:
                opts += ["page_max=200", "page_resume=1"]
            elif pages > 15:
                # headroom: an exact ceiling files a false notice, and these
                # tables GROW (a DQ Atlas table went 1,905 -> 2,141 rows in the
                # days between its probe and its first run, landing exactly
                # on a +4 ceiling)
                opts += ["page_max=%d" % min(200, pages + max(4, pages // 4))]
            stale = bool(a.stale_before) and (r.get("modified") or "9999")[:10] < a.stale_before
            opts += ["interval=%d" % (2592000 if stale else 604800), "timeout_ms=60000"]
            url = "%s/api/1/datastore/query/%s/0?limit=%d&offset=0&%s" % (si["base"], i, page, SORT)
            cols = [c for c in r["cols"] if c != "record_number"]
            th = r.get("theme") or []
            desc = ("%s dataset %s%s: %s rows when probed, %d columns (%s%s). Read through the DKAN datastore "
                    "query API %d rows a page in the datastore's own row order (record_number ascending), %s. %s") % (
                si["label"], i, (" (" + ", ".join(th) + ")") if th else "", format(cnt, ","), len(cols),
                ", ".join(cols[:8]), ", ..." if len(cols) > 8 else "", page,
                ("the whole table each run" if pages <= 200 else "200 pages a run over a resumed cycle")
                + (", declared monthly because the portal last modified it on %s" % (r.get("modified") or "?")[:10] if stale else ""),
                clean(re.sub(r"<[^>]+>", " ", r.get("desc") or ""))[:300])
            tags = si["tag"] + ",dkan,usa" + "".join("," + re.sub(r"[^a-z0-9]+", "-", t.lower()).strip("-") for t in th[:2])
            name = "%s - %s" % (si["label"], clean(r["title"]))
            rows.append("|".join([ident(a.batch, key, i), "json", "any", "health", "dataset-record", tags,
                                  si["base"], name, name, url, url, clean(desc), ";".join(opts)]))
        if rows:
            mp = os.path.join(a.docs, "candidate-sources-batch%s.%s.txt" % (a.batch, key))
            open(mp, "w").write("\n".join(rows) + "\n")
            print("%s: %d rows -> %s" % (key, len(rows), mp))
    rp = os.path.join(a.docs, "rejected-sources-batch%s.tsv" % a.batch)
    with open(rp, "w") as f:
        f.write("site\tdataset_id\ttitle\tverdict\tdetail\n")
        for r in rej:
            f.write("\t".join(clean(str(x)) for x in r) + "\n")
    print("rejected: %d -> %s" % (len(rej), rp))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("probe")
    p.add_argument("--out", required=True)
    p.add_argument("--gap", type=float, default=0.7)
    p.add_argument("sites", nargs="*")
    m = sub.add_parser("manifest")
    m.add_argument("--out", required=True)
    m.add_argument("--docs", required=True)
    m.add_argument("--batch", required=True)
    m.add_argument("--tree-ids")
    m.add_argument("--sites")
    m.add_argument("--min-rows", type=int, default=1)
    m.add_argument("--page-bytes", default="",
                   help="a probe_hp_batch.py TSV: size each row's page so it stays under %d bytes" % PAGE_BYTES_MAX)
    m.add_argument("--stale-before", default="",
                   help="YYYY-MM-DD: a dataset the portal says was last modified before that day is declared monthly, not weekly")
    m.add_argument("--modified-since", default="",
                   help="site=YYYY-MM-DD[,site=...]: keep only datasets the portal says were modified on or after that day")
    a = ap.parse_args()
    if a.cmd == "probe":
        os.makedirs(a.out, exist_ok=True)
        ts = [threading.Thread(target=probe_site, args=(k, a.out, a.gap)) for k in (a.sites or SITES)]
        [t.start() for t in ts]
        [t.join() for t in ts]
    else:
        manifest(a)


if __name__ == "__main__":
    main()
