#!/usr/bin/env python3
"""Step 2: one datastore_search request per enumerated resource.

    ckan_probe.py [--lanes N]

Reads $CKAN_WORKDIR/ckan_enum.jsonl, appends to ckan_probe.jsonl one line per
resource: v = OK (with n = declared total, title = picked title column, nf =
field count, hasid = whether records carry _id), EMPTY, HTTP:<code>, ERR:<type>
or SKIPHOST. Resumable: ids with a final verdict are skipped; SKIPHOST ids are
tried again on the next run (the last line per id is the one read).

Per host lane: a 404 is the resource's own answer and does not count against
the host; ten other failures in a row pause the lane 180 s (up to six times)
before the rest of that lane is marked SKIPHOST.
"""
import argparse
import os
import sys
import time
import urllib.error

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lanes", type=int, default=2, help="concurrent lanes per host")
    ap.add_argument("--exclude", action="append", default=[], help="portal base to leave out")
    a = ap.parse_args()
    sel = {}
    for o in C.read_jsonl_last(C.wpath("ckan_enum.jsonl")).values():
        o["base"] = C.CANON.get(o["base"], o["base"])
        sel[o["id"]] = o
    prev = C.read_jsonl_last(C.wpath("ckan_probe.jsonl"))
    todo = [o for i, o in sel.items()
            if o["base"] not in a.exclude and (i not in prev or prev[i].get("v") == "SKIPHOST")]
    print("todo", len(todo), flush=True)
    out = C.Appender(C.wpath("ckan_probe.jsonl"))

    def work(lane):
        fails = pauses = 0
        for o in lane:
            r = dict(id=o["id"], base=o["base"])
            if fails >= 10 and pauses < 6:
                time.sleep(180)
                pauses += 1
                fails = 5
            if fails >= 10:
                r["v"] = "SKIPHOST"
            else:
                try:
                    d = C.get_result(C.datastore_url(o["base"], o["id"]))
                    fails = 0
                    recs = d.get("records") or []
                    if not recs:
                        r["v"] = "EMPTY"
                    else:
                        r.update(v="OK", n=d.get("total"), title=C.pick_title(recs),
                                 nf=len(recs[0]), hasid="_id" in recs[0])
                        if not r["title"]:
                            r["title"] = C.fallback_title(list(recs[0]), recs[0])
                            r["title_repeats"] = bool(r["title"])
                except urllib.error.HTTPError as e:
                    r["v"] = "HTTP:%d" % e.code
                    fails = 0 if e.code == 404 else fails + 1
                except Exception as e:
                    r["v"] = "ERR:" + type(e).__name__
                    fails += 1
            out.write(r)

    C.run_lanes(C.by_host(todo, lambda o: o["base"], a.lanes), work, threads=80)
    print("done", flush=True)


if __name__ == "__main__":
    main()
