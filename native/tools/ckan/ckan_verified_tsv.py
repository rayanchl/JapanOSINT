#!/usr/bin/env python3
"""Step 5: write docs/verified-sources-batch<B>.tsv from the engine audit.

    ckan_verified_tsv.py BATCH AUDIT.tsv [RETRY.tsv]

AUDIT is tools/audit_registry_emit.py's output for the batch's ids (run with
JO_PAGE_MAX=3); RETRY is the same audit re-run, slower, on the ids that failed
the first time. A row counts as good when either reading is OK/COLLISION or a
SLOW run had already stored rows; the better reading is written. Ids good in
neither go to $CKAN_WORKDIR/down<B>.txt (left out, or marked down).
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402


def rd(f):
    out = {}
    with open(f, encoding="utf-8") as fh:
        for i, line in enumerate(fh):
            p = line.rstrip("\n").split("\t")
            if i == 0 or len(p) < 6:
                continue
            out[p[0]] = p
    return out


def stored(v):
    if not v:
        return -1
    if v[1] in ("OK", "COLLISION"):
        return int(v[5] or 0)
    if v[1] == "SLOW":
        m = re.search(r"(\d+) rows already stored", v[-1])
        return int(m[1]) if m else 0
    return -1


def good(v):
    return stored(v) > 0 or bool(v and v[1] in ("OK", "COLLISION"))


def main():
    b = sys.argv[1]
    first = rd(sys.argv[2])
    retry = rd(sys.argv[3]) if len(sys.argv) > 3 else {}
    probe = {}
    for o in C.read_jsonl_last(C.wpath("ckan_probe.jsonl")).values():
        if o.get("v") == "OK":
            probe[C.row_id(b, o["base"], o["id"])] = o
    rows = sorted(t["id"] for t in C.registered_tables() if t["batch"] == int(b))
    down = []
    with open(os.path.join(C.REPO, "docs", "verified-sources-batch%s.tsv" % b), "w", encoding="utf-8") as w:
        w.write("id\tportal\tresource_id\trows_declared\ttitle_key\tengine_verdict\t"
                "engine_emitted_3pages\tengine_stored_3pages\n")
        for i in rows:
            o = probe[i]
            v = retry.get(i) if good(retry.get(i)) else first.get(i)
            if not good(v) and not good(first.get(i)):
                down.append(i)
                v = retry.get(i) or first.get(i)
            s = v[5] if v else ""
            if v and v[1] == "SLOW":
                s = "%d (killed at the clock)" % stored(v)
            w.write("\t".join(map(str, [i, o["base"], o["id"], o["n"], re.sub(r"\s+", " ", o.get("title", "")),
                                         v[1] if v else "NOT_RUN", v[4] if v else "", s])) + "\n")
    with open(C.wpath("down%s.txt" % b), "w") as f:
        f.write("\n".join(down) + "\n")
    print("rows", len(rows), "down", len(down))


if __name__ == "__main__":
    main()
