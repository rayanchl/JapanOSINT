#!/usr/bin/env python3
"""Step 4c: evidence rows for the duplicates a dupcheck found.

    ckan_evidence.py DUP.tsv OUT.tsv --context TEXT [--date D] [--middle]

DUP.tsv is ckan_dupcheck.py's or ckan_dupcontent.py's output; every row with
a dup_of becomes one line of docs/removed-sources-<date>-duplicate.tsv's shape
(appended to OUT; the header is written when OUT is new). --context says when
it was removed ("left out of batch 82 before registration", "removed after
registration"); whether the titles match is read from DUP itself; --middle that groups
over 200 rows were also confirmed on the 100 records at the middle.
"""
import argparse
import csv
import datetime
import os

HEADER = "date\tid\tportal\tresource_id\tname\tduplicate_of\tduplicate_of_resource_id\tevidence\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dup")
    ap.add_argument("out")
    ap.add_argument("--context", required=True)
    ap.add_argument("--date", default=datetime.date.today().isoformat())
    ap.add_argument("--middle", action="store_true")
    a = ap.parse_args()
    rows = list(csv.DictReader(open(a.dup, encoding="utf-8"), delimiter="\t"))
    name = {r["id"]: r["name"] for r in rows}
    new = not os.path.exists(a.out)
    n = 0
    with open(a.out, "a", encoding="utf-8") as o:
        if new:
            o.write(HEADER)
        for r in rows:
            if not r["dup_of"]:
                continue
            total = int(r["total"])
            if total <= 100:
                how = "identical records (all of them)"
            elif total <= 200 or not a.middle:
                how = "identical first and last 100 records"
            else:
                how = "identical first, middle and last 100 records"
            same = "the same title" if name.get(r["dup_of"]) == r["name"] else "a different title"
            o.write("\t".join([a.date, r["id"], r["portal"], r["resource_id"], r["name"], r["dup_of"],
                               r["dup_of_resource_id"],
                               "%s: same portal, %s and the same total (%d rows) as %s; identical field list "
                               "and %s excluding _id, measured %s" % (a.context, same, total, r["dup_of"], how,
                                                                     a.date)]) + "\n")
            n += 1
    print(n, "evidence rows")


if __name__ == "__main__":
    main()
