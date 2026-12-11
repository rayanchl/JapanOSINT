#!/usr/bin/env python3
"""Same data under a different title: duplicates across every table of a portal.

    ckan_dupcontent.py SCAN.jsonl TABLES OUT.tsv [--middle]

SCAN is ckan_fullscan.py's output, TABLES ckan_tables.py's. Tables of one
portal with the same total, the same first-100 digest and the same last-100
digest form a group; the earliest batch's row (then the lowest id) is kept and
each other member gets dup_of. With --middle, every group over 200 rows is
confirmed on a third reading, the 100 records at offset total/2, re-read for
each member; a member that differs there is not a duplicate. Tables whose
reading failed are never grouped. OUT has ckan_dupcheck.py's columns, so
ckan_evidence.py reads either.
"""
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402
from ckan_dupcheck import HEADER  # noqa: E402


def main():
    scan = C.read_jsonl_last(sys.argv[1])
    meta = {}
    for line in open(sys.argv[2], encoding="utf-8"):
        p = line.rstrip("\n").split("\t")
        meta[p[0]] = dict(batch=int(p[3]), rows=p[4], name=p[5])
    g = collections.defaultdict(list)
    for o in scan.values():
        if "error" in o or not o.get("total") or o["id"] not in meta:
            continue
        g[(o["base"], o["total"], o["head_hash"], o["tail_hash"])].append(o)
    groups = [sorted(v, key=lambda o: (meta[o["id"]]["batch"], o["id"])) for v in g.values() if len(v) > 1]
    mid = {}
    if "--middle" in sys.argv:
        jobs = [o for v in groups if v[0]["total"] > 200 for o in v]

        def read_mid(lane):
            for o in lane:
                try:
                    url = C.datastore_url(o["base"], o["rid"], offset=o["total"] // 2)
                    mid[o["id"]] = C.digest(C.get_result(url, timeout=90))[0]
                except Exception as e:
                    mid[o["id"]] = "ERR " + str(e)[:60]
        C.run_lanes(C.by_host(jobs, lambda o: o["base"], 2), read_mid)
    n = 0
    with open(sys.argv[3], "w", encoding="utf-8") as out:
        out.write(HEADER)
        for v in groups:
            keep = v[0]
            for o in v:
                d = ("", "")
                if o is not keep:
                    m = mid.get(o["id"]), mid.get(keep["id"])
                    if "--middle" not in sys.argv or o["total"] <= 200 or (m[0] == m[1] and not m[0].startswith("ERR")):
                        d = (keep["id"], keep["rid"])
                        n += 1
                out.write("\t".join(map(str, [o["id"], o["base"], o["rid"], meta[o["id"]]["name"],
                                               meta[o["id"]]["rows"], o["total"], o["head_hash"],
                                               o["tail_hash"], d[0], d[1]])) + "\n")
    print(len(groups), "groups,", n, "duplicates")


if __name__ == "__main__":
    main()
