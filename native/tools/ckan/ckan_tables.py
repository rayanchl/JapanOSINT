#!/usr/bin/env python3
"""List the registered CKAN datastore tables, read out of the C files.

    ckan_tables.py [OUT.tsv]      # id, base, resource_id, batch, declared rows, name

The input of ckan_fullscan.py; stdout when OUT is not given.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402

out = open(sys.argv[1], "w", encoding="utf-8") if len(sys.argv) > 1 else sys.stdout
for t in C.registered_tables():
    out.write("%s\t%s\t%s\t%d\t%d\t%s\n" % (t["id"], t["base"], t["rid"], t["batch"], t["rows"], t["name"]))
