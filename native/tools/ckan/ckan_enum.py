#!/usr/bin/env python3
"""Step 1: list every datastore-active resource on the given CKAN portals that
the registry does not already hold.

    ckan_enum.py PORTALS            # one base URL a line (a leading count is ignored)

Pages package_search 1,000 at a time in id order (falling back to 100 when a
portal refuses 1,000) to the end of the catalogue: nothing is capped. Writes
$CKAN_WORKDIR/ckan_enum.jsonl (base, id, name, pkg, org) and ckan_enum.log
(packages read, datastore resources seen, new) per portal.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402


def main():
    bases = []
    for line in open(sys.argv[1], encoding="utf-8"):
        p = line.split()
        if p:
            bases.append(p[-1].rstrip("/"))
    reg = {t["rid"] for t in C.registered_tables()}
    reg |= {rid for (_, rid) in C.registered_rids_anywhere()}
    out = C.Appender(C.wpath("ckan_enum.jsonl"))
    log = C.Appender(C.wpath("ckan_enum.log"))

    def work(lane):
        for b in lane:
            start, rows, seen, new, total, fails = 0, 1000, 0, 0, None, 0
            while True:
                u = "%s/api/3/action/package_search?rows=%d&start=%d&sort=id%%20asc" % (b, rows, start)
                try:
                    d = C.get_result(u, timeout=90)
                    fails = 0
                except Exception as e:
                    fails += 1
                    if rows > 100:
                        rows = 100
                        continue
                    if fails >= 3:
                        log.write(dict(base=b, error=str(e)[:120], read=start))
                        break
                    time.sleep(5)
                    continue
                total = d.get("count")
                res = d.get("results") or []
                for p in res:
                    for r in p.get("resources") or []:
                        if not r.get("datastore_active"):
                            continue
                        seen += 1
                        if r["id"] in reg:
                            continue
                        new += 1
                        out.write(dict(base=b, id=r["id"], name=r.get("name") or "",
                                       pkg=p.get("title") or p.get("name") or "",
                                       org=(p.get("organization") or {}).get("title") or ""))
                if not res:
                    break
                start += len(res)
                if total is not None and start >= total:
                    break
            log.write(dict(base=b, packages=total, read=start, datastore=seen, new=new))

    C.run_lanes([[b] for b in bases], work, threads=30)
    print("done")


if __name__ == "__main__":
    main()
