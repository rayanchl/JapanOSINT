#!/usr/bin/env python3
"""Step 4a: same-title duplicate candidates for a new batch.

    ckan_dupcand.py NEWBATCH TABLEDIR OUT

Groups every CKAN row in TABLEDIR/hp3b*_ckan_*.c (the registered tables plus
the new batch's freshly generated files copied there) by portal, name and
declared rows, and writes each group that contains a NEWBATCH row, oldest
batch first, so the row already registered is the one kept:
    portal  rows  name  id:resource_id ...
ckan_dupcheck.py decides which candidates really are the same data.
"""
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402

nb, d, outp = int(sys.argv[1]), sys.argv[2], sys.argv[3]
g = collections.defaultdict(list)
for t in C.registered_tables(d):
    g[(t["base"], t["rows"], t["name"])].append((t["batch"], t["id"], t["rid"]))
n = 0
with open(outp, "w", encoding="utf-8") as o:
    for (portal, rows, name), v in g.items():
        if len(v) > 1 and any(b == nb for b, _, _ in v):
            v.sort()
            n += 1
            o.write("%s\t%d\t%s\t%s\n" % (portal, rows, name, " ".join("%s:%s" % (i, r) for _, i, r in v)))
print(n, "groups")
