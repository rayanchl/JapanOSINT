#!/usr/bin/env python3
"""audit_pivot_capability.py — could a scheduled row answer an entity, and
could a pivot be read whole?

Two questions the registry never asked of itself:

  * A SCHEDULED row reads a collection on a timer. If its upstream also takes a
    search parameter, the same row could answer "what does this source hold
    about X" ON DEMAND — before the scheduler has fetched it, or when the
    stored slice is not the whole collection. That is a DERIVED PIVOT: the
    row's own URL with the platform's search parameter set to the entity.
  * A PIVOT answers one entity at a time. Where the same endpoint asked with an
    empty query lists the whole collection, and no scheduled row reads that
    host, the pivot's collection is unread until somebody happens to ask.

`classify` is static (no network): it names each row's PLATFORM from its URL
and, per platform, whether and how a search parameter can be set. A platform
rule is a claim about the platform, never about the row — rule 4d says an
upstream may accept a filter and ignore it — so `probe` measures it, per row,
on a sample: the row's own URL (the unfiltered answer), the derived URL asked
for a word taken FROM that answer (must find something), and the derived URL
asked for a word that cannot exist (must find nothing, or much less than the
unfiltered answer). A comparison that could not be made is UNCHECKED, never
honoured.

  audit_pivot_capability.py classify --urls urls.tsv --out cap.tsv
  audit_pivot_capability.py probe --cap cap.tsv --per-family 12 --out probe.tsv

`urls.tsv` is `./bin/japanosint --list-urls`.
"""
import argparse, collections, csv, html, json, random, re, sys, urllib.parse

sys.path.insert(0, __import__("os").path.dirname(__file__))

IMPOSSIBLE = "zqxjvkwpfh"      # letters only: a digit splits some tokenisers

# ── platform rules ──────────────────────────────────────────────────────────
# Each rule: (family, matcher(url) -> bool, derive(url) -> template or None,
# whole(url) -> template or None). `derive` returns the row's URL with the
# platform's search parameter set to {q}; `whole` (pivots only) returns the
# pivot URL with the query emptied. None means the platform has no such form.

def _qs(url):
    p = urllib.parse.urlsplit(url)
    return p, urllib.parse.parse_qsl(p.query, keep_blank_values=True)


def _set(url, key, val, drop=()):
    p, q = _qs(url)
    q = [(k, v) for k, v in q if k != key and k not in drop]
    q.append((key, val))
    s = urllib.parse.urlencode(q, safe="{}:%*,/")
    return urllib.parse.urlunsplit((p.scheme, p.netloc, p.path, s, p.fragment))


def _has(url, key):
    return any(k == key for k, _ in _qs(url)[1])


def _origin(url):
    p = urllib.parse.urlsplit(url)
    return "%s://%s" % (p.scheme, p.netloc)


# The DERIVATION rule is the engine's (lib/derive_pivot.c): `--list-urls`
# prints each hp row's family, whether that family is enabled, and the derived
# template, and this tool measures exactly that (CLAUDE.md rule 4c - it used
# to carry its own copy of the rules, which is how two readers drift).
# What stays here is the inverse question, which the engine never runs: the
# WHOLE form of a pivot, keyed on the engine's family name.
WHOLE = {
    "ckan-package-search": lambda u: _set(u, "q", ""),
    "wp-rest": lambda u: _set(u, "search", ""),
    "ods-v1": lambda u: _set(u, "q", ""),
    "weko-records": lambda u: _set(u, "q", ""),
    "dspace-discover": lambda u: _set(u, "query", ""),
}
NEEDS_FIELD = {"arcgis-query", "wfs", "odata"}


def classify_row(r):
    fam = r.get("derive_family", "-")
    fam = "other" if fam in ("-", "") else fam
    if r["kind"] == "pivot":
        w = WHOLE.get(fam)
        if not w:
            return fam, "", "no-whole-form"
        return fam, w(r["url"]), "whole-candidate"
    t = r.get("derived", "-")
    t = "" if t == "-" else t
    if r["method"] == "POST":
        return fam, "", "post-body"      # the search would have to go in the body
    if fam in NEEDS_FIELD:
        return fam, "", "needs-field"
    if not t:
        return fam, "", "no-search" if fam != "other" else "unknown"
    return fam, t, "derivable" if r.get("derive_enabled") == "1" else "derivable-unmeasured"


def cmd_classify(a):
    rows = list(csv.DictReader(open(a.urls, encoding="utf-8"), delimiter="\t"))
    sched_hosts = collections.Counter()
    for r in rows:
        if r["kind"] == "scheduled":
            sched_hosts[urllib.parse.urlsplit(r["url"]).netloc.lower()] += 1
    out = csv.writer(open(a.out, "w", encoding="utf-8", newline=""), delimiter="\t",
                     lineterminator="\n")
    out.writerow(["id", "kind", "engine", "category", "family", "verdict",
                  "host_scheduled_rows", "url", "derived"])
    tally = collections.Counter()
    fam_tally = collections.Counter()
    for r in rows:
        if r["kind"] not in ("scheduled", "pivot"):
            continue
        if not r["url"].startswith("http"):
            fam, t, v = "no-url", "", "not-an-endpoint"
        elif r["engine"] == "native":
            # a hand-written collector's def url is its PORTAL, not its request
            fam, t, v = "native", "", "portal-only"
        else:
            fam, t, v = classify_row(r)
        host = urllib.parse.urlsplit(r["url"]).netloc.lower()
        hs = sched_hosts.get(host, 0)
        if r["kind"] == "pivot" and v == "whole-candidate" and hs:
            v = "whole-host-already-scheduled"
        out.writerow([r["id"], r["kind"], r["engine"], r["category"], fam, v, hs,
                      r["url"], t])
        tally[(r["kind"], v)] += 1
        fam_tally[(r["kind"], fam, v)] += 1
    for (k, v), n in sorted(tally.items(), key=lambda x: (x[0][0], -x[1])):
        print("%-10s %-30s %7d" % (k, v, n))
    print()
    for (k, f, v), n in sorted(fam_tally.items(), key=lambda x: -x[1])[:40]:
        print("%-10s %-22s %-30s %7d" % (k, f, v, n))


# ── probe ───────────────────────────────────────────────────────────────────

def count_and_word(body, ctype):
    """-> (count or -1 when it cannot be counted, a word taken from the first
    record's text or None). A count the tool cannot make is not estimated."""
    txt = body.decode("utf-8", "replace")
    s = txt.lstrip()
    if s.startswith("{") or s.startswith("["):
        try:
            d = json.loads(s)
        except Exception:
            return -1, None
        recs = None
        total = None
        if isinstance(d, list):
            recs = d
        elif isinstance(d, dict) and isinstance(d.get("result"), list):
            recs = d["result"]                       # CKAN package_list
        elif isinstance(d, dict):
            res = d.get("result") if isinstance(d.get("result"), dict) else None
            for cand in (
                (res or {}).get("records"), (res or {}).get("results"),
                d.get("results"), d.get("records"), d.get("items"), d.get("features"),
                (d.get("hits") or {}).get("hits") if isinstance(d.get("hits"), dict) else None,
                (d.get("query") or {}).get("search") if isinstance(d.get("query"), dict) else None,
                (d.get("_embedded") or {}).get("searchResult", {}).get("_embedded", {}).get("objects")
                if isinstance(d.get("_embedded"), dict) else None,
                d.get("list"),
            ):
                if isinstance(cand, list):
                    recs = cand
                    break
            for t in ((res or {}).get("total"), (res or {}).get("count"), d.get("total_count"),
                      d.get("total"), d.get("hit"),
                      (d.get("hits") or {}).get("total") if isinstance(d.get("hits"), dict) else None):
                if isinstance(t, dict):
                    t = t.get("value")
                if isinstance(t, int):
                    total = t
                    break
            if recs is None:
                # last resort, as hp_path does: the longest list of OBJECTS one
                # or two levels down (MediaWiki's query.recentchanges, …)
                best = None
                for v in d.values():
                    for c in ([v] + (list(v.values()) if isinstance(v, dict) else [])):
                        if isinstance(c, list) and c and isinstance(c[0], dict):
                            if best is None or len(c) > len(best):
                                best = c
                recs = best
        if recs is None:
            return -1, None
        n = total if total is not None else len(recs)
        word = None
        for r in recs[:8]:
            word = _word_from_record(r)
            if word:
                break
        return n, word
    if re.search(r"<(rss|feed|rdf:RDF)[\s>]", txt[:4000]):
        n = len(re.findall(r"<item[\s>]", txt)) + len(re.findall(r"<entry[\s>]", txt))
        m = re.search(r"<(?:item|entry)[\s>].*?<title[^>]*>(.*?)</title>", txt, re.S)
        return n, _word_from(html.unescape(re.sub(r"<!\[CDATA\[|\]\]>", "", m.group(1)))) if m else None
    return -1, None


# values that describe a record's SHAPE, not its content: a search for them
# tests nothing (GeoJSON "Point", ODS "domain", WordPress "publish")
SHAPE_KEYS = {"type", "status", "format", "lang", "language", "mimetype", "mime_type",
              "geometry", "geo_shape", "geo_point_2d", "_links", "links", "url", "href",
              "link", "guid", "id", "uuid", "slug", "template", "license", "rights"}


def _strings(o, key=None, depth=0):
    if depth > 4 or (key or "").lower() in SHAPE_KEYS:
        return
    if isinstance(o, str):
        yield o
    elif isinstance(o, dict):
        for k, v in o.items():
            yield from _strings(v, k, depth + 1)
    elif isinstance(o, list):
        for v in o[:20]:
            yield from _strings(v, key, depth + 1)


def _word_from_record(r):
    if isinstance(r, str):
        return _word_from(r)
    vals = sorted((s for s in _strings(r) if not s.startswith("http")), key=len, reverse=True)
    for s in vals[:10]:
        w = _word_from(s)
        if w:
            return w
    return None


STOP = set("""the and for with from that this http https www com org json html
null true false data http type name title value features properties attributes
""".split())


def _word_from(text):
    text = re.sub(r'"[A-Za-z_@:.$]+"\s*:', " ", text)          # drop JSON keys
    text = re.sub(r"https?://\S+", " ", text)
    for w in re.findall(r"[A-Za-zÀ-ÿ]{5,}|[\u3040-\u30ff\u4e00-\u9fff]{2,6}", text):
        if w.lower() not in STOP:
            return w
    return None


def cmd_probe(a):
    from jo_http import fetch_any
    rows = [r for r in csv.DictReader(open(a.cap, encoding="utf-8"), delimiter="\t")
            if r["kind"] == "scheduled" and r["verdict"].startswith("derivable")]
    by = collections.defaultdict(list)
    for r in rows:
        by[r["family"]].append(r)
    rnd = random.Random(a.seed)
    out = csv.writer(open(a.out, "w", encoding="utf-8", newline=""), delimiter="\t",
                     lineterminator="\n")
    out.writerow(["family", "id", "verdict", "base_n", "word", "real_n", "impossible_n",
                  "statuses", "derived"])
    summary = collections.Counter()
    for fam, lst in sorted(by.items()):
        # one row per host first: a family's answer is about the platform, and
        # twelve rows on one host are one reading
        seen, sample = set(), []
        rnd.shuffle(lst)
        for r in lst:
            h = urllib.parse.urlsplit(r["url"]).netloc
            if h in seen:
                continue
            seen.add(h)
            sample.append(r)
            if len(sample) >= a.per_family:
                break
        for r in sample:
            st0, ct0, b0, _ = fetch_any(r["url"], timeout=a.timeout, max_bytes=8 << 20)
            n0, word = count_and_word(b0, ct0) if st0 == 200 else (-1, None)
            verdict, n1, n2, st1, st2 = "", -1, -1, "", ""
            if st0 != 200:
                verdict = "BASE_FAILED"
            elif n0 <= 0 or not word:
                verdict = "UNCHECKED_NO_WORD" if n0 > 0 else "UNCHECKED_BASE_EMPTY"
            else:
                d = r["derived"]
                st1, ct1, b1, _ = fetch_any(d.replace("{q}", urllib.parse.quote(word)),
                                            timeout=a.timeout, max_bytes=8 << 20)
                st2, ct2, b2, _ = fetch_any(d.replace("{q}", IMPOSSIBLE),
                                            timeout=a.timeout, max_bytes=8 << 20)
                n1 = count_and_word(b1, ct1)[0] if st1 == 200 else -1
                n2 = count_and_word(b2, ct2)[0] if st2 == 200 else -1
                if st1 != 200 and st2 != 200:
                    verdict = "REFUSED"
                elif n1 < 0 or n2 < 0:
                    verdict = "UNCHECKED_UNCOUNTABLE"
                elif n2 == 0 and n1 > 0:
                    verdict = "HONOURED"
                elif n2 >= n0 and n0 > 0:
                    verdict = "IGNORED"
                elif n2 < n0 and n1 > 0:
                    verdict = "HONOURED_PARTIAL"     # narrower but not empty: fuzzy search
                elif n1 == 0:
                    verdict = "REAL_WORD_EMPTY"      # filter applied, our word not found
                else:
                    verdict = "UNCLEAR"
            summary[(fam, verdict)] += 1
            out.writerow([fam, r["id"], verdict, n0, word or "", n1, n2,
                          "%s/%s/%s" % (st0, st1, st2), r["derived"]])
            sys.stderr.write("%-20s %-24s %s\n" % (fam, verdict, r["id"]))
    print()
    for (f, v), n in sorted(summary.items()):
        print("%-22s %-24s %d" % (f, v, n))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sp = ap.add_subparsers(dest="cmd", required=True)
    c = sp.add_parser("classify")
    c.add_argument("--urls", required=True)
    c.add_argument("--out", required=True)
    p = sp.add_parser("probe")
    p.add_argument("--cap", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--per-family", type=int, default=12)
    p.add_argument("--timeout", type=int, default=25)
    p.add_argument("--seed", type=int, default=7)
    a = ap.parse_args()
    {"classify": cmd_classify, "probe": cmd_probe}[a.cmd](a)


if __name__ == "__main__":
    main()
