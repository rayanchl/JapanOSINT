#!/usr/bin/env python3
"""Step 3: write the hpengine table files for a batch.

    ckan_gen.py BATCH OUTDIR [IDS]

Every OK probe with a declared total and an _id column becomes one row:
datastore_search 1,000 a page in _id order (page_param offset, page_max 20),
with page_resume above 20,000 rows so a large table is read over a cycle.
IDS (optional, one registry id or resource id a line) restricts the batch to
those rows, which is how duplicates and engine failures are left out after
the first pass. Files are hp3b<BATCH>_ckan_<k>.c, 3,000 rows each; the ids
written go to $CKAN_WORKDIR/ckan_ids_<BATCH>.txt.

Env: CKAN_PDATE (probe date in descriptions), CKAN_HDR (the second line of
each file's header comment; `\\n` becomes a newline).
After the generator runs, the C is the maintained copy: re-running over an
existing file needs --force.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ckan_common as C  # noqa: E402

PER = 3000


def cs(s):
    if isinstance(s, dict):
        s = s.get("en") or next((v for v in s.values() if isinstance(v, str) and v), "")
    if not isinstance(s, str):
        s = str(s) if s else ""
    # a URL quoted in a title is text, never fetched: drop its scheme so
    # lint-sources' dup-endpoint does not read it as a request
    return re.sub(r"https?://", "", re.sub(r"\s+", " ", s)).replace("\\", "\\\\").replace('"', '\\"').strip()


def cut(s, n):
    # cut an ESCAPED string without leaving half an escape (a lone trailing
    # backslash would eat the closing quote)
    s = s[:n]
    k = len(s) - len(s.rstrip("\\"))
    return s[:-1] if k % 2 else s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("batch")
    ap.add_argument("outdir")
    ap.add_argument("ids", nargs="?")
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    only = set(open(a.ids).read().split()) if a.ids else None
    pdate = os.environ.get("CKAN_PDATE", "")
    hdr = os.environ.get("CKAN_HDR", "enumerated whole on %s and\n * probed one request each." % pdate)
    hdr = hdr.replace("\\n", "\n")
    meta = C.read_jsonl_last(C.wpath("ckan_enum.jsonl"))
    # A resource some other registered row already reads (any file, any limit)
    # is not generated again; this batch's own files are left out of the
    # check so a --force regeneration still writes them.
    own = "hp3b%s_ckan_" % a.batch
    taken = {k: [f for f in v if own not in os.path.basename(f)]
             for k, v in C.registered_rids_anywhere().items()}
    skipped = []
    rows = []
    for p in C.read_jsonl_last(C.wpath("ckan_probe.jsonl")).values():
        if p.get("v") != "OK" or not p.get("n") or not p.get("hasid"):
            continue
        m = meta[p["id"]]
        base = p["base"]
        host = base.split("//")[1]
        rid = C.row_id(a.batch, base, p["id"])
        if only is not None and rid not in only and p["id"] not in only:
            continue
        if taken.get((C.CANON.get(base.rstrip("/"), base.rstrip("/")), p["id"])):
            skipped.append((p["id"], taken[(C.CANON.get(base.rstrip("/"), base.rstrip("/")), p["id"])]))
            continue
        label = cs(m["name"]) or cs(m["pkg"])
        if m["pkg"] and cs(m["pkg"]) != label:
            label = cs(m["pkg"]) + " - " + label
        label = cut(label, 150)
        big = p["n"] > 20000
        t = p.get("title") or ""
        ok = t and not any(ch in t for ch in ',+\n\r\t"\\') and len(t) < 100
        tk = (t + ",_id") if ok else "_id"
        tk = tk.replace("\\", "\\\\").replace('"', '\\"')
        desc = ("CKAN datastore resource %s on %s (%s): %d rows when probed on %s, read 1,000 a page "
                "in _id order%s. %s"
                % (p["id"], host, label, p["n"], pdate, ", over a cycle" if big else "",
                   "Title column measured on its first 100 rows." if not p.get("title_repeats") else
                   "No column tells its first 100 rows apart; the title column names what a row is about and repeats."))
        if m.get("org"):
            desc += " Publisher: %s." % cut(cs(m["org"]), 120)
        s = '''  { .id = "%s", .name = "%s - %s",
    .name_ja = "%s - %s",
    .category = "open-data", .portal = "%s/",
    .record_type = "dataset-record", .collector = "hp3b%s_ckan",
    .tags = "\\"ckan\\",\\"datastore\\",\\"open-data\\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "%s",
    .array_path = "result.records",
    .id_keys = "_id",
    .title_keys = "%s",
    .interval = 604800,
    .page_param = "offset",
    .page_size = 1000,
    .page_max = 20,%s
    .timeout_ms = 60000,
    .description = "%s" },
''' % (rid, host, label, host, label, base, a.batch, C.datastore_url(base, p["id"], 1000), tk, "\n    .page_resume = 1," if big else "", cs(desc))
        rows.append((rid, s))
    for rid_, files in skipped:
        print("already registered, not generated: %s (%s)" % (rid_, ", ".join(os.path.basename(f) for f in files)),
              file=sys.stderr)
    rows.sort()
    ids = [r[0] for r in rows]
    assert len(ids) == len(set(ids)), "duplicate registry ids"
    for n in range(0, len(rows), PER):
        k = n // PER + 1
        sym = "HP3B%s_CKAN_%d" % (a.batch, k)
        path = "%s/hp3b%s_ckan_%d.c" % (a.outdir, a.batch, k)
        if os.path.exists(path) and not a.force:
            sys.exit("%s exists: the C is the maintained copy (use --force to overwrite)" % path)
        with open(path, "w", encoding="utf-8") as f:
            f.write("/* Batch %s: CKAN datastore tables of the portals the registry already reads,\n"
                    " * %s docs/verified-sources-batch%s.tsv has the readings. */\n"
                    '#include "lib/hpengine.h"\n\nstatic const hp_source %s[] = {\n' % (a.batch, hdr, a.batch, sym))
            for _, s in rows[n:n + PER]:
                f.write(s)
            f.write("};\nHP_REGISTER_TABLE(%s)\n" % sym)
    with open(C.wpath("ckan_ids_%s.txt" % a.batch), "w") as f:
        f.write("\n".join(ids) + "\n")
    print(len(rows), "rows in", (len(rows) + PER - 1) // PER, "files")


if __name__ == "__main__":
    main()
