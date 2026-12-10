#!/usr/bin/env python3
"""Read both ends of every registered CKAN datastore table.

    ckan_fullscan.py TABLES OUT.jsonl      # TABLES from ckan_tables.py

For each table, the first 100 records in _id order and the last 100
(sort=_id desc, only when the table holds more than 100). One JSON line per
table:
  total                  the datastore's own count
  head_hash / tail_hash  sha1 of the field list + those records without _id
  head_hits / tail_hits  records' strings matching ckan_common.PAYLOAD
  samples                up to 3 matching values, for the evidence file
or `error` when either request failed. A scanner that writes into a portal's
datastore appends rows at the end, so the tail is what catches it; the hashes
feed ckan_dupcontent.py.

Resumable: ids already in OUT without an error are skipped, so re-running
retries the failures (the last line per id is the one read). Per host at most
PER_HOST (default 3) lanes, each paced by ckan_common.PACER.
"""
import os
import sys
import urllib.error

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402


def get(url):
    import time
    last = None
    for k in range(3):
        try:
            return C.get_result(url, timeout=90)
        except urllib.error.HTTPError as e:
            last = "HTTP:%d" % e.code
            if e.code in (400, 403, 404, 409):
                break
        except Exception as e:
            last = "ERR:" + type(e).__name__
        time.sleep(3 * (k + 1))
    raise RuntimeError(last)


def main():
    tables, outp = sys.argv[1], sys.argv[2]
    lanes = int(os.environ.get("PER_HOST", "3"))
    prev = C.read_jsonl_last(outp)
    rows = [line.rstrip("\n").split("\t")[:3] for line in open(tables, encoding="utf-8") if line.strip()]
    todo = [r for r in rows if r[0] not in prev or "error" in prev[r[0]]]
    print("tables", len(rows), "todo", len(todo), flush=True)
    out = C.Appender(outp)

    def one(r):
        jid, base, rid = r
        o = {"id": jid, "base": base, "rid": rid}
        try:
            head = get(C.datastore_url(base, rid))
            o["total"] = head.get("total")
            o["head_hash"], o["head_n"], hh = C.digest(head)
            if (o["total"] or 0) > 100:
                o["tail_hash"], o["tail_n"], th = C.digest(get(C.datastore_url(base, rid, desc=True)))
            else:
                o["tail_hash"], o["tail_n"], th = o["head_hash"], o["head_n"], hh
            o["head_hits"], o["tail_hits"] = len(hh), len(th)
            o["samples"] = [s[:120] for s in (th + hh)[:3]]
        except Exception as e:
            o["error"] = str(e)[:80]
        out.write(o)

    C.run_lanes(C.by_host(todo, lambda r: r[1], lanes), lambda lane: [one(r) for r in lane], threads=200)
    print("done", flush=True)


if __name__ == "__main__":
    main()
