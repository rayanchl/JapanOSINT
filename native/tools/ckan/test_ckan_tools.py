#!/usr/bin/env python3
"""Offline self-test of the CKAN tooling (make tools-selftest): no network.

Pins what a later batch depends on: the registry id formula, that the C files
read back into the tables ckan_gen.py wrote, the title picker, the digest
ignoring _id, the payload pattern, and ckan_gen's escaping and cut().
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402
import ckan_gen as G  # noqa: E402


def check(cond, what):
    if not cond:
        print("FAIL:", what)
        sys.exit(1)


def main():
    # the id of a registered row, recomputed from its portal and resource id
    tabs = C.registered_tables()
    check(len(tabs) > 100000, "registered CKAN tables read back from the C (%d)" % len(tabs))
    for t in tabs[:: max(1, len(tabs) // 500)]:
        check(C.row_id(t["batch"], t["base"], t["rid"]) == t["id"], "row_id formula for %s" % t["id"])
    check(len({t["id"] for t in tabs}) == len(tabs), "registry ids unique")

    recs = [{"_id": i, "code": str(1000 + i), "name": "Station %d" % i, "url": "https://x/%d" % i}
            for i in range(20)]
    check(C.pick_title(recs) == "name", "title picker prefers a named, distinct text column")
    check(C.pick_title([]) == "", "no records, no title")

    a = {"fields": [{"id": "_id"}, {"id": "v"}], "records": [{"_id": 1, "v": "x"}]}
    b = {"fields": [{"id": "_id"}, {"id": "v"}], "records": [{"_id": 7, "v": "x"}]}
    c = {"fields": [{"id": "_id"}, {"id": "v"}], "records": [{"_id": 1, "v": "y"}]}
    check(C.digest(a)[0] == C.digest(b)[0], "digest ignores _id")
    check(C.digest(a)[0] != C.digest(c)[0], "digest sees a changed value")
    p = {"fields": [], "records": [{"q": "../../../../etc/passwd"}, {"q": "Brisbane"}]}
    check(C.digest(p)[2] == ["../../../../etc/passwd"], "payload pattern")

    check(G.cs('a "b" http://c\\d') == 'a \\"b\\" c\\\\d', "C string escaping drops URL schemes")
    check(G.cut("ab\\\\", 3) == "ab", "cut never leaves half an escape")
    check(G.cut("ab\\\\", 4) == "ab\\\\", "cut keeps a whole escape")
    check(C.datastore_url("https://p", "r", desc=True).endswith("sort=_id%20desc"), "tail URL")
    print("ckan tools self-test: ok")


if __name__ == "__main__":
    main()
