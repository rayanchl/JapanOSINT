#!/usr/bin/env python3
"""How far the shipped C has moved from the manifests it was generated from.

Policy (CLAUDE.md, "Batch tooling"): after a beat ships, the C is the
maintained copy and the manifest is the record of how it was probed. Repairs
land in the C. This tool MEASURES that divergence; it changes nothing.

Row-level, not file-level: each manifest row is rendered with the generator's
own emit_row() and compared FIELD BY FIELD with the row of the same id in
collectors/**/*.c. A whole-file diff would mostly measure the hand-written
file headers and the order rows were grouped in, which say nothing about
whether a row's behaviour changed.

Per row:
  SAME        every field equal
  DESC_ONLY   only name/name_ja/description differ (prose)
  ANNOTATED   only an annotation the C gained later (lang) or the collector
              group a row is filed under differs
  DRIFTED     a behavioural field differs (url, keys, paths, paging, …)
  HAND_WRITTEN  the id is registered, but by a hand-written source_def
              (`static const source_def x = { .id = "ID", … }` or `.id = SID`
              with `#define SID "ID"`), not an hpengine table row: still
              registered, nothing to compare field by field
  NOT_IN_C    the id is in no C table and no source_def (rejected at a gate,
              renamed, or retired)
  UNRENDERED  emit_row() refused the manifest row

Usage:
  python3 tools/audit_manifest_drift.py [--tsv out.tsv] [manifests...]
  (default manifests: ../docs/candidate-sources-batch*.txt)
"""
import argparse
import collections
import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_hp_batch  # noqa: E402
import manifest      # noqa: E402

NATIVE = os.path.dirname(HERE)
PROSE = {"name", "name_ja", "description"}
# Fields a later sweep ADDED to the C that the generator does not emit: an
# annotation of the row, not a change to how it fetches. `lang` was set on
# ~15k rows after their beats shipped.
# `collector` is the group a row is filed under: main re-grouped ~24k rows
# into themed collectors (2026-12-09) without changing how any of them
# fetches, and counted as a behaviour change it buried the real drift.
ANNOT = {"lang", "collector"}
STR = r'"(?:[^"\\]|\\.)*"'
ROW = re.compile(r'\{\s*\.id\s*=\s*(' + STR + r')(.*?)\}\s*,?\s*(?=\{\s*\.id|\};|\Z)', re.S)
FIELD = re.compile(r'\.(\w+)\s*=\s*((?:' + STR + r'\s*)+|[^,\n]+)')


def unq(v):
    v = v.strip()
    if v.startswith('"'):
        return "".join(p[1:-1] for p in re.findall(STR, v))
    return re.sub(r"\s+", " ", v)


def strip_comments(text):
    """Comments out, string literals untouched (a `//` inside a URL stays)."""
    out, i = [], 0
    for m in re.finditer(STR + r"|/\*.*?\*/|//[^\n]*", text, re.S):
        out.append(text[i:m.start()])
        out.append(m.group(0) if m.group(0).startswith('"') else " ")
        i = m.end()
    out.append(text[i:])
    return "".join(out)


def fields(text):
    text = strip_comments(text)
    out = {}
    # `.headers = { "A: b", "C: d" }` is an array: compare its strings, not
    # the spacing around the braces.
    hm = re.search(r"\.headers\s*=\s*\{((?:\s*(?:" + STR + r"|NULL)\s*,?)*)\s*\}", text)
    if hm:
        out["headers"] = "\n".join(p[1:-1] for p in re.findall(STR, hm.group(1)))
        text = text[:hm.start()] + text[hm.end():]
    for m in FIELD.finditer(text):
        out.setdefault(m.group(1), unq(m.group(2)))
    # An omitted enum is its zero value (lib/hpengine.h: HP_JSON = 0,
    # HP_ANY = 0); a row that leaves it out behaves as one that spells it.
    out.setdefault("mode", "HP_JSON")
    out.setdefault("want", "HP_ANY")
    return out


def c_rows():
    rows = {}
    for path in glob.glob(os.path.join(NATIVE, "collectors", "**", "*.c"),
                          recursive=True):
        src = open(path, encoding="utf-8", errors="replace").read()
        if ".id" in src:
            src = strip_comments(src) if "strip_comments" in globals() else drift.strip_comments(src)
        if ".id" not in src:
            continue
        for m in ROW.finditer(src):
            rid = unq(m.group(1))
            if rid not in rows:
                rows[rid] = (os.path.relpath(path, NATIVE), fields(m.group(2)))
    return rows


SDEF = re.compile(r'\bsource_def\s+\w+(?:\s*\[\s*\])?\s*=\s*\{(.*?)\};', re.S)
SDEF_ID = re.compile(r'\.id\s*=\s*(' + STR + r'(?:\s*' + STR + r')*|[A-Za-z_]\w*)')
DEFINE = re.compile(r'^\s*#\s*define\s+([A-Za-z_]\w*)\s+(' + STR + r')', re.M)


def hand_written_ids():
    """Ids a hand-written `source_def name = { .id = … };` registers, with the
    file. An `.id` that is a macro resolves through that file's own #define;
    an id built any other way is not read (and stays NOT_IN_C)."""
    ids = {}
    for path in glob.glob(os.path.join(NATIVE, "collectors", "**", "*.c"),
                          recursive=True):
        src = open(path, encoding="utf-8", errors="replace").read()
        if "source_def" not in src:
            continue
        src = strip_comments(src)
        defs = {m.group(1): unq(m.group(2)) for m in DEFINE.finditer(src)}
        for m in SDEF.finditer(src):
            for im in SDEF_ID.finditer(m.group(1)):
                v = im.group(1)
                rid = unq(v) if v.startswith('"') else defs.get(v)
                if rid:
                    ids.setdefault(rid, os.path.relpath(path, NATIVE))
    return ids


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("manifests", nargs="*")
    ap.add_argument("--tsv")
    a = ap.parse_args()
    paths = a.manifests or sorted(glob.glob(os.path.join(
        NATIVE, "..", "docs", "candidate-sources-batch*.txt")))
    shipped = c_rows()
    hand = hand_written_ids()

    per = collections.OrderedDict()
    fhist = collections.Counter()
    out = []
    for p in paths:
        try:
            rows, _problems = manifest.load([p], strict=False)
        except (Exception, SystemExit) as e:  # a manifest the parser refuses is reported
            per[p] = collections.Counter({"UNPARSEABLE_MANIFEST": 1})
            out.append((os.path.basename(p), "-", "UNPARSEABLE_MANIFEST", str(e)[:120]))
            continue
        c = collections.Counter()
        for r in rows:
            rid = r.get("id")
            try:
                exp = fields(gen_hp_batch.emit_row(r))
            except (Exception, SystemExit) as e:
                c["UNRENDERED"] += 1
                out.append((os.path.basename(p), rid, "UNRENDERED", str(e)[:120]))
                continue
            if rid not in shipped and rid in hand:
                c["HAND_WRITTEN"] += 1
                out.append((os.path.basename(p), rid, "HAND_WRITTEN", hand[rid]))
                continue
            if rid not in shipped:
                c["NOT_IN_C"] += 1
                out.append((os.path.basename(p), rid, "NOT_IN_C", ""))
                continue
            got = shipped[rid][1]
            diff = sorted(k for k in set(exp) | set(got)
                          if k != "id" and exp.get(k) != got.get(k))
            beh = [k for k in diff if k not in PROSE and k not in ANNOT]
            ann = [k for k in diff if k in ANNOT]
            verdict = ("DRIFTED" if beh else "ANNOTATED" if ann
                       else "DESC_ONLY" if diff else "SAME")
            c[verdict] += 1
            for k in beh:
                fhist[k] += 1
            out.append((os.path.basename(p), rid, verdict, ",".join(diff)))
        per[p] = c

    tot = collections.Counter()
    drifted_beats = 0
    for p, c in per.items():
        tot.update(c)
        if c["DRIFTED"]:
            drifted_beats += 1
    print("manifests: %d   beats with a behavioural drift: %d" % (len(per), drifted_beats))
    for k in ("SAME", "DESC_ONLY", "ANNOTATED", "DRIFTED", "HAND_WRITTEN", "NOT_IN_C", "UNRENDERED",
              "UNPARSEABLE_MANIFEST"):
        print("  %-22s %6d" % (k, tot[k]))
    print("fields that drifted (rows):")
    for k, n in fhist.most_common(25):
        print("  %-22s %6d" % (k, n))
    if a.tsv:
        with open(a.tsv, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("manifest\tid\tverdict\tfields\n")
            for row in out:
                fh.write("\t".join(str(x) for x in row) + "\n")
        print("wrote", a.tsv)


if __name__ == "__main__":
    main()
