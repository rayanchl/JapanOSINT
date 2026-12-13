#!/usr/bin/env python3
"""Check that the engine pages CKAN rows to the end (rule 2).

    ckan_paging_check.py BIN TEMPLATE_DB NMID NBIG CYCLES OUT.tsv [--batches 75-83]

Samples rows from docs/verified-sources-batch<N>.tsv (engine_verdict OK):
  mid  3,000-20,000 declared rows: one `BIN --run ID` must store all of them
       (FULL), distinct uids, no repeat;
  big  over 20,000 (half up to 70,000, half above): CYCLES runs on one DB; each
       must resume where the last stopped, stored growing by 20,000 a run with
       every uid distinct (RESUMES), else CHECK.
Each row runs on its own copy of TEMPLATE_DB (a migrated, empty scratch DB) in
$CKAN_WORKDIR/walk/. JOBS (default 12) rows run at once.
"""
import argparse
import concurrent.futures as cf
import csv
import os
import random
import shutil
import sqlite3
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402


def count(db, sid):
    c = sqlite3.connect("file:%s?mode=ro" % db, uri=True)
    q = ("SELECT COUNT(*),COUNT(DISTINCT uid) FROM intel_items WHERE source_id=? "
         "AND (record_type IS NULL OR record_type NOT LIKE 'collector-%')")
    r = c.execute(q, (sid,)).fetchone()
    c.close()
    return r


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bin")
    ap.add_argument("template")
    ap.add_argument("nmid", type=int)
    ap.add_argument("nbig", type=int)
    ap.add_argument("cycles", type=int)
    ap.add_argument("out")
    ap.add_argument("--batches", default="75-83")
    ap.add_argument("--seed", type=int, default=20261209)
    a = ap.parse_args()
    lo, hi = (int(x) for x in a.batches.split("-"))
    random.seed(a.seed)
    mid, big = [], []
    for b in range(lo, hi + 1):
        p = os.path.join(C.REPO, "docs", "verified-sources-batch%d.tsv" % b)
        if not os.path.exists(p):
            continue
        for r in csv.DictReader(open(p, encoding="utf-8"), delimiter="\t"):
            if r.get("engine_verdict") != "OK":
                continue
            n = int(r["rows_declared"])
            if 3000 < n <= 20000:
                mid.append((r["id"], r["portal"], n))
            elif n > 20000:
                big.append((r["id"], r["portal"], n))
    mid = random.sample(mid, min(a.nmid, len(mid)))
    small = [x for x in big if x[2] <= 70000]
    large = [x for x in big if x[2] > 70000]
    big = random.sample(small, min(a.nbig // 2, len(small))) + random.sample(large, min(a.nbig - a.nbig // 2, len(large)))
    wd = C.wpath("walk")
    os.makedirs(wd, exist_ok=True)

    def clean(db):
        for s in ("", "-wal", "-shm"):
            try:
                os.unlink(db + s)
            except OSError:
                pass

    def go(job):
        kind, (sid, portal, n) = job
        db = os.path.join(wd, "%s.db" % sid)
        clean(db)
        shutil.copyfile(a.template, db)
        env = dict(os.environ, JO_DB=db, JO_FTS_REBUILD="0", JO_SHAPE_NOTICES="0")
        res = []
        for _ in range(1 if kind == "mid" else a.cycles):
            try:
                p = subprocess.run([a.bin, "--run", sid], env=env, capture_output=True, text=True,
                                   errors="replace", timeout=1800, stdin=subprocess.DEVNULL)
                rc = p.returncode
                tail = " ".join(x for x in (p.stdout + p.stderr).splitlines()
                                if "resum" in x.lower() or "truncat" in x.lower())[:300]
            except subprocess.TimeoutExpired:
                rc, tail = "TIMEOUT", ""
            rows, dist = count(db, sid)
            res.append((rc, rows, dist, tail))
        clean(db)
        if kind == "mid":
            rc, rows, dist, tail = res[0]
            v = "FULL" if rows == dist == n else ("GREW" if rows == dist and rows > n else "SHORT")
            return [kind, sid, portal, n, v, rc, rows, dist, "", tail]
        want = [min(n, 20000 * (i + 1)) for i in range(a.cycles)]
        got = [r[1] for r in res]
        dist = [r[2] for r in res]
        ok = all(g == d for g, d in zip(got, dist)) and all(abs(g - w) <= max(50, w // 1000) for g, w in zip(got, want))
        return [kind, sid, portal, n, "RESUMES" if ok else "CHECK", res[-1][0], "/".join(map(str, got)),
                "/".join(map(str, dist)), "/".join(map(str, want)), res[-1][3]]

    jobs = [("mid", m) for m in mid] + [("big", x) for x in big]
    with open(a.out, "w", encoding="utf-8") as f, cf.ThreadPoolExecutor(int(os.environ.get("JOBS", "12"))) as ex:
        f.write("kind\tid\tportal\tdeclared\tverdict\trc\tstored\tdistinct\texpected\tlog\n")
        for r in ex.map(go, jobs):
            f.write("\t".join(map(str, r)) + "\n")
            f.flush()


if __name__ == "__main__":
    main()
