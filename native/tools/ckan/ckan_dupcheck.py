#!/usr/bin/env python3
"""Step 4b: which same-title candidates hold the same data.

    ckan_dupcheck.py CANDIDATES OUT.tsv      # CANDIDATES from ckan_dupcand.py

Reads every member's total, first 100 records (_id asc) and, above 100 rows,
last 100 (_id desc). A member whose field list, records (without _id) and
total equal an EARLIER member's is a duplicate of it (dup_of). A member whose
reading failed is never called a duplicate. OUT feeds ckan_evidence.py.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402

HEADER = "id\tportal\tresource_id\tname\trows\ttotal\thead_hash\ttail_hash\tdup_of\tdup_of_resource_id\n"


def reading(base, rid):
    err = ""
    for a in range(3):
        try:
            head = C.get_result(C.datastore_url(base, rid), timeout=90)
            total = head.get("total") or 0
            hh = C.digest(head)[0]
            th = C.digest(C.get_result(C.datastore_url(base, rid, desc=True), timeout=90))[0] if total > 100 else hh
            return total, hh, th
        except Exception as e:
            err = str(e)[:80]
            time.sleep(2 + 3 * a)
    return None, "ERR " + err, ""


def main():
    groups = []
    for line in open(sys.argv[1], encoding="utf-8"):
        portal, rows, name, mem = line.rstrip("\n").split("\t")
        groups.append((portal, rows, name, [m.split(":", 1) for m in mem.split()]))
    jobs = [(g[0], i, r) for g in groups for i, r in g[3]]
    res = {}
    C.run_lanes(C.by_host(jobs, lambda j: j[0]), lambda lane: [res.__setitem__(i, reading(p, r)) for p, i, r in lane])
    with open(sys.argv[2], "w", encoding="utf-8") as o:
        o.write(HEADER)
        for portal, rows, name, mem in groups:
            first = {}
            for i, r in mem:
                total, hh, th = res[i]
                d = ("", "")
                if total is not None:
                    d = first.setdefault((total, hh, th), (i, r))
                    d = ("", "") if d[0] == i else d
                o.write("\t".join(map(str, [i, portal, r, name, rows, total, hh, th, d[0], d[1]])) + "\n")


if __name__ == "__main__":
    main()
