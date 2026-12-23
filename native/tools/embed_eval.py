#!/usr/bin/env python3
"""Compare embedding models on the retrieval the service menu actually does.

Question it answers: for the queries in docs/routing-eval.tsv, does the pivot
the author says must be offered rank in the top k of (a) the dense arm alone,
(b) the keyword arm alone, (c) their reciprocal-rank fusion (k=60, the engine's
VECINDEX_RRF_K)?  One row per (model, arm, k).  Nothing here changes the
product; it only measures.

CORPUS   the exact card text the service index embeds: `japanosint
         --dump-source-cards`, restricted to the ids `--list-pivots` prints
         (entity pivots; the set the menu ranges over).
QUERIES  docs/routing-eval.tsv: population<TAB>query<TAB>id|id|... (ALL must
         be retrieved, as the menu check requires).  The labels are the file's
         own, written from each row's description, not from any model.
KEYWORD  SQLite FTS5 unicode61 over the same cards, OR of the query's tokens of
         3+ characters: the shape of core/service_vec.c svec_fts_expr.  Japanese
         is NOT segmented there either; this tool reproduces that limit so a
         later segmentation change can be measured against it.
MODEL    any OpenAI-style /v1/embeddings server (--embed-url).  The id the
         server reports at /v1/models goes into every output row: a reading is
         for one model.  --query-prefix / --doc-prefix are applied and
         recorded (e5, Qwen3 and harrier want them; bge-m3 does not).

    python3 tools/embed_eval.py --embed-url http://127.0.0.1:8090 \
        --bin bin/japanosint --queries ../docs/routing-eval.tsv \
        --ks 5,10,20 --out ../docs/embed-eval-<model>.tsv

--selftest checks the arithmetic on a tiny synthetic corpus with a hashed
embedder.  It proves the scoring code, never a model; it prints no recall for
any real data.
"""
import argparse
import hashlib
import json
import math
import re
import sqlite3
import subprocess
import sys
import urllib.request

RRF_K = 60


def http_json(url, body=None, timeout=300):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(url, data=data,
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read())


def model_id(base):
    try:
        d = http_json(base.rstrip("/") + "/v1/models")
        return (d.get("data") or [{}])[0].get("id") or "unknown"
    except Exception as e:
        return "unknown(%s)" % type(e).__name__


def embed_all(base, texts, batch=16):
    out = []
    for i in range(0, len(texts), batch):
        d = http_json(base.rstrip("/") + "/v1/embeddings",
                      {"input": texts[i:i + batch]})
        rows = sorted(d["data"], key=lambda r: r.get("index", 0))
        out.extend(r["embedding"] for r in rows)
    return out


def norm(v):
    n = math.sqrt(sum(x * x for x in v)) or 1.0
    return [x / n for x in v]


def dense_rank(qv, dvs, ids):
    sc = [(sum(a * b for a, b in zip(qv, dv)), i) for dv, i in zip(dvs, ids)]
    sc.sort(key=lambda t: -t[0])
    return [i for _, i in sc]


TOK = re.compile(r"[0-9A-Za-z\u0080-\U0010ffff]+")


def fts_expr(q, max_tokens=12):
    toks = []
    for m in TOK.finditer(q):
        t = m.group(0)
        if len(t.encode()) < 3:         # the C counts bytes
            continue
        toks.append('"%s"' % t[:64].replace('"', ""))
        if len(toks) >= max_tokens:
            break
    return " OR ".join(toks)


CJK = re.compile(r"[\u3040-\u30ff\u3400-\u4dbf\u4e00-\u9fff\uf900-\ufaff\uff66-\uff9f]+")


def cjk_bigrams(text):
    """Every run of CJK/kana characters becomes overlapping character bigrams
    (a single character stays itself), space separated, so unicode61, which
    cannot find a word boundary in Japanese or Chinese, can match them. Other
    text is untouched.  Applied to the cards AND the query (--cjk-bigram)."""
    def run(m):
        t = m.group(0)
        return " " + " ".join(t[i:i + 2] for i in range(max(1, len(t) - 1))) + " "
    return CJK.sub(run, text)


class Fts:
    def __init__(self, cards):
        self.db = sqlite3.connect(":memory:")
        self.db.execute("create virtual table c using fts5(id unindexed, t,"
                        " tokenize='unicode61')")
        self.db.executemany("insert into c(id,t) values(?,?)", cards)

    def rank(self, q):
        e = fts_expr(q)
        if not e:
            return []
        try:
            return [r[0] for r in self.db.execute(
                "select id from c where c match ? order by rank", (e,))]
        except sqlite3.Error:
            return []


def rrf(*lists, weights=None):
    s = {}
    for n, lst in enumerate(lists):
        w = 1.0 if weights is None else weights[n]
        for r, i in enumerate(lst):
            s[i] = s.get(i, 0.0) + w / (RRF_K + r + 1)
    return [i for i, _ in sorted(s.items(), key=lambda t: -t[1])]


def score(ranked_by_query, expected_by_query, ks):
    """Fraction of queries whose expected ids are ALL within the top k."""
    res = {}
    for k in ks:
        ok = sum(1 for q, ex in expected_by_query.items()
                 if all(e in ranked_by_query[q][:k] for e in ex))
        res[k] = (ok, len(expected_by_query))
    return res


def worst_rank(ranked, expected):
    """1-based rank of the LOWEST-ranked expected id; 0 when one is absent."""
    pos = [ranked.index(e) + 1 if e in ranked else 0 for e in expected]
    return 0 if 0 in pos else max(pos)


def evaluate(embed, cards, queries, ks, qprefix="", dprefix="", detail=None,
             types=None, bigram=False):
    ids = [c[0] for c in cards]
    dvs = [norm(v) for v in embed([dprefix + c[1] for c in cards])]
    qtexts = [q for _, q, _ in queries]
    qvs = [norm(v) for v in embed([qprefix + q for q in qtexts])]
    fts = Fts([(i, cjk_bigrams(t)) for i, t in cards] if bigram else cards)
    fq = cjk_bigrams if bigram else (lambda x: x)
    FW = (0.5, 0.25)        # keyword-arm weights tried besides the engine's 1.0
    arms = {"dense": {}, "fts": {}, "rrf": {}}
    for w in FW:
        arms["rrf_fts%g" % w] = {}
    exp = {}
    pops = {}
    for (pop, q, ex), qv in zip(queries, qvs):
        d = dense_rank(qv, dvs, ids)
        f = fts.rank(fq(q))
        if types is not None:
            # ORACLE type filter: the router's type is taken from the labels'
            # own pivots, i.e. as if type detection were right. It measures
            # ranking WITHIN a type, which is what the menu does after
            # core/route_types.c has picked the type.
            want = set().union(*(types.get(e, set()) for e in ex))
            keep = {i for i in ids if types.get(i, set()) & want} if want else set(ids)
            d = [i for i in d if i in keep]
            f = [i for i in f if i in keep]
        arms["dense"][q], arms["fts"][q], arms["rrf"][q] = d, f, rrf(d, f)
        for w in FW:
            arms["rrf_fts%g" % w][q] = rrf(d, f, weights=(1.0, w))
        exp[q] = ex
        pops.setdefault(pop, set()).add(q)
    if detail is not None:
        for pop, q, ex in queries:
            detail.append((pop, q, "|".join(ex)) + tuple(
                worst_rank(arms[a][q], ex) for a in ("dense", "fts", "rrf")))
    rows = []
    for arm, rk in arms.items():
        for pop in ["all"] + sorted(pops):
            sel = {q: e for q, e in exp.items() if pop == "all" or q in pops[pop]}
            for k, (ok, n) in score(rk, sel, ks).items():
                rows.append((arm, pop, k, ok, n))
    return rows


def load_queries(path, known):
    out, skipped = [], 0
    for ln in open(path, encoding="utf-8"):
        if not ln.strip() or ln.startswith("#"):
            continue
        p = ln.rstrip("\n").split("\t")
        if len(p) < 3:
            continue
        ex = [x for x in p[2].split("|") if x]
        if not all(x in known for x in ex):   # a label with no card is not scored
            skipped += 1
            continue
        out.append((p[0], p[1], ex))
    return out, skipped


def load_cards(binpath):
    pivots = set()
    types = {}
    r = subprocess.run([binpath, "--list-pivots"], capture_output=True,
                       text=True, check=True)
    for ln in r.stdout.splitlines()[1:]:
        f = ln.split("\t")
        pivots.add(f[0])
        # route_types column (index 9): the router's own labels for the pivot
        types[f[0]] = set(x for x in (f[9] if len(f) > 9 else "").replace(
            "|", ",").split(",") if x)
    cards = []
    r = subprocess.run([binpath, "--dump-source-cards"], capture_output=True,
                       text=True, check=True)
    for ln in r.stdout.splitlines():
        p = ln.split("\t", 3)
        if len(p) == 4 and p[0] in pivots:
            txt = p[3].replace("\\n", "\n").replace("\\t", "\t").replace("\\\\", "\\")
            cards.append((p[0], txt))
    return cards, types


def hash_embed(texts, dim=64):
    out = []
    for t in texts:
        v = [0.0] * dim
        s = "  " + t.lower() + "  "
        for i in range(len(s) - 2):
            h = int(hashlib.md5(s[i:i + 3].encode()).hexdigest(), 16)
            v[h % dim] += 1.0 if (h >> 8) & 1 else -1.0
        out.append(v)
    return out


def selftest():
    cards = [("a", "dns lookup for a domain name"), ("b", "ip address geolocation"),
             ("c", "company registry search")]
    qs = [("bare", "domain dns", ["a"]), ("bare", "geolocation of ip", ["b"]),
          ("sentence", "company registry", ["c"])]
    rows = evaluate(hash_embed, cards, qs, [1, 3])
    got = {(a, p, k): (o, n) for a, p, k, o, n in rows}
    assert got[("fts", "all", 1)] == (3, 3), got
    assert got[("rrf", "all", 3)] == (3, 3), got
    assert got[("dense", "all", 3)] == (3, 3), got
    assert fts_expr("ab of domain") == '"domain"', fts_expr("ab of domain")
    assert rrf(["x", "y"], ["y", "x"])[0] in ("x", "y")
    print("selftest ok (arithmetic only; no model was measured)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--embed-url")
    ap.add_argument("--bin", default="bin/japanosint")
    ap.add_argument("--queries", default="../docs/routing-eval.tsv",
                    help="one file or a comma-separated list")
    ap.add_argument("--ks", default="5,10,20")
    ap.add_argument("--query-prefix", default="")
    ap.add_argument("--doc-prefix", default="")
    ap.add_argument("--typed", action="store_true",
                    help="oracle type filter (see evaluate): rank within the "
                    "route type of the expected pivots")
    ap.add_argument("--cjk-bigram", action="store_true",
                    help="segment CJK runs into character bigrams for the keyword arm (cards and queries)")
    ap.add_argument("--fts-only", action="store_true",
                    help="no embedding server: report the keyword arm only (dense and rrf rows are zeros)")
    ap.add_argument("--out")
    ap.add_argument("--misses", help="TSV: per query, the rank of its worst "
                    "expected id on each arm (0 = not retrieved at all)")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        selftest()
        return 0
    if not a.embed_url and not a.fts_only:
        print("embed_eval: --embed-url required (no offline substitute)",
              file=sys.stderr)
        return 2
    ks = [int(x) for x in a.ks.split(",")]
    cards, types = load_cards(a.bin)
    queries, skipped = [], 0
    for path in a.queries.split(","):       # several files: one population per language
        qs, sk = load_queries(path, {c[0] for c in cards})
        queries += qs
        skipped += sk
    if not cards or not queries:
        print("embed_eval: no cards or no queries", file=sys.stderr)
        return 1
    mid = "fts-only" if a.fts_only else model_id(a.embed_url)
    detail = [] if a.misses else None
    emb = (lambda t: [[1.0] for _ in t]) if a.fts_only else (lambda t: embed_all(a.embed_url, t))
    rows = evaluate(emb, cards, queries, ks, a.query_prefix, a.doc_prefix, detail,
                    types if a.typed else None, a.cjk_bigram)
    if a.fts_only:
        rows = [r for r in rows if r[0] == "fts"]
    if a.misses:
        with open(a.misses, "w", encoding="utf-8") as fh:
            fh.write("population\tquery\texpected\tdense\tfts\trrf\n")
            for d in detail:
                fh.write("\t".join(str(x) for x in d) + "\n")
    lines = ["model\ttyped\tquery_prefix\tdoc_prefix\tarm\tpopulation\tk\thit\tqueries\trecall"]
    for arm, pop, k, ok, n in rows:
        lines.append("%s\t%s\t%r\t%r\t%s\t%s\t%d\t%d\t%d\t%.3f" % (
            mid, "oracle" if a.typed else "no", a.query_prefix, a.doc_prefix, arm, pop, k, ok, n,
            ok / n if n else 0.0))
    txt = "\n".join(lines) + "\n"
    sys.stdout.write("cards=%d queries=%d skipped_labels=%d\n" %
                     (len(cards), len(queries), skipped))
    sys.stdout.write(txt)
    if a.out:
        open(a.out, "w", encoding="utf-8").write(txt)
    return 0


if __name__ == "__main__":
    sys.exit(main())
