#!/usr/bin/env python3
"""Mirror the SHIPPED C back into the batch manifests.

CLAUDE.md, "Batch tooling": after a beat ships the C is the maintained copy,
and repairs land there. "Mirror an opts change back into the manifest when it
is cheap — it keeps the probe gates honest for a future re-probe." This tool
does that for every row tools/audit_manifest_drift.py calls DRIFTED or
ANNOTATED: it rewrites the manifest LINE so that gen_hp_batch.emit_row()
renders the row's behaviour exactly as the C has it.

What is mirrored: the url, mode and want columns; category, portal,
record_type and tags; every opt the generator knows (STR_OPTS, INT_OPTS,
free_tier, header1..3). An opt the manifest has and the C no longer has is
removed. Documentation opts (pagination_ok, probe_entity) and the prose
columns (name, name_ja, description) are left alone: the C's description
carries repair evidence the manifest format has nowhere to put, and the
manifest's describes how the row was probed.

What is NOT mirrored, and reported instead, row by row:
  NOT_LITERAL   a C field is an expression or macro (RIPE("whois"), 86400*7)
  UNWRITABLE    a value contains '|' or a newline (the format cannot hold it)
  UNKNOWN_FIELD the C sets a field the generator cannot emit
The C is never touched. Re-run audit_manifest_drift.py afterwards: a
mirrored row reads SAME (or DESC_ONLY).

Usage:  python3 tools/mirror_c_to_manifest.py [--dry-run] [--report out.tsv]
"""
import argparse
import collections
import glob
import io
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import audit_manifest_drift as drift  # noqa: E402
import gen_hp_batch as gen            # noqa: E402
import manifest                       # noqa: E402

NATIVE = os.path.dirname(HERE)
STR = drift.STR
RMODE = {v: k for k, v in gen.MODE.items()}
RWANT = {v: k for k, v in gen.WANT.items()}
COLUMN_MIRROR = {"url", "mode", "want", "category", "portal", "record_type", "tags"}
PROSE = {"name", "name_ja", "description"}
OPT_KEYS = set(gen.STR_OPTS) | set(gen.INT_OPTS)
INT_RE = re.compile(r"^-?\d+$")


def c_unescape(lit_body):
    """The inverse of what the generator does to a value: it writes `"` as
    `\\"` and a bidirectional control as its universal character name
    (gen.BIDI_CONTROLS), and nothing else, so only those are undone."""
    for ch in gen.BIDI_CONTROLS:
        lit_body = lit_body.replace("\\u%04X" % ord(ch), ch)
    return lit_body.replace('\\"', '"')


def c_rows_raw():
    rows = {}
    for path in glob.glob(os.path.join(NATIVE, "collectors", "**", "*.c"),
                          recursive=True):
        src = open(path, encoding="utf-8", errors="replace").read()
        if ".id" in src:
            src = strip_comments(src) if "strip_comments" in globals() else drift.strip_comments(src)
        if ".id" not in src:
            continue
        for m in drift.ROW.finditer(src):
            rid = drift.unq(m.group(1))
            rows.setdefault(rid, m.group(2))
    return rows


# A brace group is read as string literals, so a `}` INSIDE one
# ("X-api-token: {key}") does not end it.
FIELD_RAW = re.compile(r"\.(\w+)\s*=\s*(\{(?:\s*(?:" + STR + r"|NULL)\s*,?)*\s*\}"
                       r"|(?:" + STR + r"\s*)+|[^,\n]+)")


def parse_c_row(text):
    """field -> ('str', value) | ('int', value) | ('enum', value) |
    ('hdrs', [values]) | ('expr', text)."""
    out = {}
    text = drift.strip_comments(text)
    for m in FIELD_RAW.finditer(text):
        k, v = m.group(1), m.group(2).strip()
        if k in out:
            continue
        if v.startswith("{"):
            lits = re.findall(STR, v)
            out[k] = ("hdrs", [c_unescape(x[1:-1]) for x in lits])
        elif v.startswith('"'):
            parts = re.findall(STR, v)
            if "".join(parts).replace(" ", "") != re.sub(r"\s+", "", v):
                out[k] = ("expr", v)
            else:
                out[k] = ("str", c_unescape("".join(p[1:-1] for p in parts)))
        elif INT_RE.match(v):
            out[k] = ("int", v)
        elif re.match(r"^HP_[A-Z0-9]+$", v):
            out[k] = ("enum", v)
        else:
            out[k] = ("expr", v)
    return out


def escape_opt(v):
    return v.replace(";", "\\;")


def mirror_row(cols, c):
    """New column list for a manifest row, or (None, reason)."""
    cols = dict(cols)
    for k, (kind, v) in c.items():
        if k == "id" or k in PROSE:
            continue
        if kind == "expr":
            return None, "NOT_LITERAL", k
    # columns
    if "url" in c:
        cols["url"] = c["url"][1]
    # An omitted enum is its zero value: HP_JSON / HP_ANY.
    c.setdefault("mode", ("enum", "HP_JSON"))
    c.setdefault("want", ("enum", "HP_ANY"))
    if "mode" in c and c["mode"][1] in RMODE:
        cols["mode"] = RMODE[c["mode"][1]]
    if "want" in c and c["want"][1] in RWANT:
        cols["want"] = RWANT[c["want"][1]]
    for k in ("category", "portal", "record_type"):
        if k in c:
            cols[k] = c[k][1]
    if "tags" in c:
        cols["tags"] = ",".join(re.findall(r'"([^"]*)"', c["tags"][1].replace('\\"', '"')))
    # opts
    o, dups, junk = manifest.parse_opts(cols.get("opts", ""))
    order = [kv.partition("=")[0].strip() for kv in manifest.split_opts(cols.get("opts", "")) if kv]
    new = collections.OrderedDict()
    for k in order:
        if k in o and k not in new:
            new[k] = o[k]
    for k in list(new):
        if k in OPT_KEYS or k in gen.HDR_OPTS:
            del new[k]                            # re-set from the C below
    for k, (kind, v) in sorted(c.items()):
        if k in ("id", "url", "mode", "want", "category", "portal",
                 "record_type", "tags") or k in PROSE:
            continue
        if k == "headers":
            if len(v) > len(gen.HDR_OPTS):
                return None, "UNKNOWN_FIELD", "headers>3"
            for i, h in enumerate(v):
                new[gen.HDR_OPTS[i]] = h
            continue
        if k not in OPT_KEYS:
            return None, "UNKNOWN_FIELD", k
        new[k] = v
    cols["opts"] = ";".join("%s=%s" % (k, escape_opt(v)) for k, v in new.items())
    for k in manifest.COLS:
        if "|" in cols.get(k, "") or "\n" in cols.get(k, ""):
            return None, "UNWRITABLE", k
    return cols, "MIRRORED", ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--report")
    a = ap.parse_args()
    shipped = drift.c_rows()
    raw = c_rows_raw()
    tally = collections.Counter()
    report = []
    for path in sorted(glob.glob(os.path.join(NATIVE, "..", "docs",
                                              "candidate-sources-batch*.txt"))):
        rows, _p = manifest.load([path], strict=False)
        want = {}
        for r in rows:
            rid = r["id"]
            if rid not in shipped:
                continue
            try:
                exp = drift.fields(gen.emit_row(r))
            except (Exception, SystemExit):
                continue
            got = shipped[rid][1]
            diff = [k for k in set(exp) | set(got)
                    if k != "id" and k not in PROSE and exp.get(k) != got.get(k)]
            if diff:
                want[rid] = r
        if not want:
            continue
        data = io.open(path, encoding="utf-8", newline="").read()
        nl = "\r\n" if "\r\n" in data else "\n"
        lines = data.split(nl)
        changed = 0
        for i, line in enumerate(lines):
            parts = line.split("|")
            if len(parts) != len(manifest.COLS) or parts[0].strip() not in want:
                continue
            rid = parts[0].strip()
            cols = dict(zip(manifest.COLS, parts))
            new, verdict, why = mirror_row(cols, parse_c_row(raw[rid]))
            tally[verdict] += 1
            report.append((os.path.basename(path), rid, verdict, why))
            if new:
                lines[i] = "|".join(new[k] for k in manifest.COLS)
                changed += 1
        if changed and not a.dry_run:
            io.open(path, "w", encoding="utf-8", newline="").write(nl.join(lines))
    for k, n in tally.most_common():
        print("  %-14s %6d" % (k, n))
    if a.report:
        with open(a.report, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("manifest\tid\tverdict\tdetail\n")
            for r in report:
                fh.write("\t".join(r) + "\n")
        print("wrote", a.report)


if __name__ == "__main__":
    main()
