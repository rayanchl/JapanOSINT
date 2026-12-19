#!/usr/bin/env python3
"""Flag manifest rows whose endpoint pages but which declare no pagination.

House rule 2 (docs/SOURCE_EXHAUSTIVENESS.md): a source that is called must be
used exhaustively. A paged endpoint read once has silently discarded everything
after page 1, and that is invisible in the output -- the response looks complete
because it is a complete *page*.

`make audit-sources` catches this in C, after generation. This catches it in the
manifest, before, where it is one field to fix rather than a regenerated table.

Three signals, in decreasing confidence:

  1. the URL carries a paging parameter (page=, offset=, start=, from=, skip=)
     and the row declares neither `page_param` nor `next_path`;
  2. the URL carries a page-size parameter (limit=, per_page=, rows=, size=,
     count=, maxrecords=) at a value that is plainly a page rather than the
     whole set, and no pagination is declared;
  3. the row's probe returned exactly the page size it asked for -- the classic
     signature of a truncated read, since a result set that happens to be
     exactly `limit` long is far rarer than one that was cut off there.

Signal 3 needs the probe results, so pass --results to enable it.

Usage:
  audit_batch_pagination.py MANIFEST... [--results verified.tsv] [--quiet]
"""
import argparse
import csv
import io
import os
import re
import sys
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
# THE manifest parser. This file used to read the opts field with a bare
# `"page_param=" in o` SUBSTRING test -- which finds the text inside a
# post_body value and calls the row paginated -- and split `pagination_ok` out
# with a naive `.split(";")` that ignores the `\;` escape the format defines
# for header values. Two more ways for two tools to disagree about one line.
from manifest import COLS, parse_opts, iter_rows                       # noqa: E402

PAGE_PARAM = re.compile(
    r"[?&](page|pageNum|pageNumber|offset|start|startIndex|startAt|skip|from|"
    r"resultOffset|\$offset|page%5Bnumber%5D)=([^&]*)", re.I)
# `from=` and `start=` are record offsets on some APIs and *timestamps* on
# others. IODA's /signals/raw takes a mandatory from/until window and ignores
# page and limit entirely; declaring page_param there would make the engine
# refetch one document and emit duplicates. So a from/start whose value parses
# as a date or an epoch is a time window, not an offset, and is not a finding.
TIMESTAMPY = re.compile(
    r"^(\d{8,13}|\d{4}-\d{2}-\d{2}([T ].*)?|-?\d+[dhwmy]|now(-.*)?"
    # The engine's own date tokens ({date-5d}, {date-7d:%Y%m01}, {ago:N},
    # {wstart}/{wend}) expand to an instant: a start= that carries one is a
    # time window by construction (EIDA WFCatalog, NASA POWER).
    r"|\{(date|ago|epoch|wstart|wend)[^}]*\})$", re.I)
SIZE_PARAM = re.compile(
    r"[?&](limit|per_page|per-page|pageSize|page_size|rows|size|count|"
    r"maxrecords|maxCountItem|resultsPerPage|retmax|\$limit|"
    r"page%5Bsize%5D)=(\d+)", re.I)

def rows(paths):
    """-> (rows, malformed) via manifest.iter_rows (THE manifest reader): the
    lines that LOOK like rows and are not come back rather than being
    `continue`d over, so this tool never reports "0 findings" about a file it
    had only partly read."""
    return iter_rows(paths)


def declares_paging(o, r=None):
    """`o` is the PARSED opts. The old test was `"page_param=" in r["opts"]`,
    which is true whenever those nine characters occur anywhere in the field —
    inside a post_body, inside a header, inside a pagination_ok reason — and a
    row that merely mentions paging was thereby excused from declaring it.

    Also paged, exactly as lib/hpengine.c (hp_run) decides it: a `{page}` path
    token in the URL, and `page_walk=1` — but page_walk ONLY on a json row,
    because the engine honours it only when `s->mode == HP_JSON`; on a csv/xml/
    html row it is accepted by the generator and does nothing."""
    if o.get("page_param") or o.get("next_path"):
        return True
    # slice_from: an entity run read in date slices that each fit one read
    # (lib/hpengine.c hp_run_sliced) -- the paging of an upstream with no offset.
    if o.get("slice_from"):
        return True
    if r is not None and "{page}" in (r.get("url") or ""):
        return True
    return bool(r is not None and r.get("mode") == "json"
                and (o.get("page_walk") or "").strip() == "1")


PAGE_TOKENS = ("{page}", "{offset}", "{offset1}", "{offset_end}")


def declares_template_paging(o, r):
    """A {page}/{offset…} token in the url or the post_body IS a paging
    declaration: hp_run re-expands it for every page (lib/hpengine.c)."""
    s = (r.get("url") or "") + " " + (o.get("post_body") or "")
    return any(tok in s for tok in PAGE_TOKENS)


def declares_exception(o):
    """`pagination_ok=<reason>` — the C tree's `exhaustive-ok` marker, in a
    manifest. Some endpoints genuinely cannot be paged: the Wikimedia core
    search API caps `limit` at 100 and has no offset parameter at all, and the
    OSM changesets API refuses limit>100. Those rows would stay flagged forever
    otherwise, and a warning that can never be cleared is a warning nobody
    reads — which is how the real ones get missed. The reason is mandatory."""
    return o.get("pagination_ok") or None


def declares_total(o):
    """`total_path=<dotted path>` (lib/hpengine.h, 2026-12-12): the row names
    where its upstream states how many records exist (CKAN datastore_search:
    `result.total`). The engine reads it on the first page and, when it
    exceeds the records fetched, files a collector-truncation-notice. An
    unpaged read with a declared total is therefore a DISCLOSED bound (house
    rule 2: bounded is allowed when it is stated in-band), not a silent cut.
    It is counted and named in the summary, not passed silently."""
    return (o.get("total_path") or "").strip() or None


UNMEASURED_MAX_DAYS = 60


def read_unmeasured(path, today=None):
    """-> ({row id: (date, reading)}, [problems]).

    `docs/pagination-unmeasured.tsv`: id, date (YYYY-MM-DD), the reading that
    failed, what would settle it. A flagged row whose upstream does not answer
    cannot be judged paged or unpaged; CLAUDE.md rule 1b keeps it registered,
    and 'never decide a row's fate on a reading taken while its publisher is
    down'. The entry expires: after UNMEASURED_MAX_DAYS it must be re-read."""
    import datetime
    today = today or datetime.date.today()
    out, bad = {}, []
    if not os.path.exists(path):
        return out, bad
    for ln, line in enumerate(io.open(path, encoding="utf-8"), 1):
        line = line.rstrip("\n")
        if not line.strip() or line.startswith("#") or line.startswith("id\t"):
            continue
        f = line.split("\t")
        if len(f) < 4 or not all(x.strip() for x in f[:4]):
            bad.append("line %d: want id, date, reading, what settles it" % ln)
            continue
        try:
            d = datetime.date.fromisoformat(f[1].strip())
        except ValueError:
            bad.append("line %d: bad date %r" % (ln, f[1]))
            continue
        if (today - d).days > UNMEASURED_MAX_DAYS:
            bad.append("%s: reading of %s is over %d days old — read the row again"
                       % (f[0], f[1], UNMEASURED_MAX_DAYS))
        out[f[0].strip()] = (f[1].strip(), f[2].strip())
    return out, bad


C_ID = re.compile(r'\.id\s*=\s*"([A-Za-z0-9_]+)"')
C_PAGING = re.compile(r'\.(page_param|next_path|page_walk|window_days|slice_from)\s*=\s*[^0,\s]')
C_OK = re.compile(r'exhaustive-ok|pagination-ok|pagination_ok')
C_TOTAL = re.compile(r'\.total_path\s*=\s*"[^"]+"')


def shipped_paging(root):
    """-> {row id: how the SHIPPED C row declares paging}, for every hpengine
    table row under `root` (native/collectors) that declares any.

    CLAUDE.md: after a beat ships, the C is the maintained copy and the manifest
    is a probe record. Reading only the manifest flagged 44 rows whose C already
    pages (World Bank `page_param`, ...) -- 'fixed in the table' and 'still
    broken' looked identical. A row present in the C is judged by the C; a row
    with no C row (a staged batch) is still judged by its manifest."""
    found = {}
    for dp, _dn, fns in os.walk(root):
        for fn in fns:
            if not fn.endswith(".c"):
                continue
            try:
                t = io.open(os.path.join(dp, fn), encoding="utf-8",
                            errors="replace").read()
            except OSError:
                continue
            ms = list(C_ID.finditer(t))
            for k, m in enumerate(ms):
                end = ms[k + 1].start() if k + 1 < len(ms) else len(t)
                blk = t[m.start():end]
                if "{page}" in blk or "{offset" in blk:
                    found[m.group(1)] = "{page}/{offset} token"
                    continue
                g = C_PAGING.search(blk)
                if g:
                    found[m.group(1)] = g.group(1)
                elif C_OK.search(blk):
                    found[m.group(1)] = "exhaustive-ok marker"
                elif C_TOTAL.search(blk):
                    found[m.group(1)] = "total_path (disclosed bound)"
    return found


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("manifests", nargs="+")
    ap.add_argument("--results", help="verified TSV, enables the items==size check")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--collectors",
                    default=os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                         "..", "collectors"),
                    help="shipped C tree; a row it declares paged is not flagged")
    ap.add_argument("--unmeasured",
                    default=os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                         "..", "..", "docs", "pagination-unmeasured.tsv"),
                    help="ledger of flagged rows that could not be read")
    a = ap.parse_args()
    shipped = shipped_paging(a.collectors)
    unmeasured, ledger_bad = read_unmeasured(a.unmeasured)
    seen_unmeasured = set()

    items = {}
    if a.results:
        for rec in csv.DictReader(io.open(a.results, encoding="utf-8"), delimiter="\t"):
            if rec.get("items", "").isdigit():
                items[rec["id"]] = int(rec["items"])

    n = flagged = excepted = ambiguous = shipped_ok = disclosed = 0
    rs, malformed = rows(a.manifests)
    for at, nf in malformed:
        print("%-38s %-26s %d fields, want %d — NOT CHECKED"
              % (at, "", nf, len(COLS)))
    for r in rs:
        n += 1
        o, dups, _junk = parse_opts(r["opts"])
        if dups:
            ambiguous += 1
            print("%-38s %-26s duplicate opt %r — UNVERIFIABLE"
                  % (r["_at"], r["id"], dups[0]))
            continue
        if declares_paging(o, r) or declares_template_paging(o, r):
            continue
        if declares_exception(o):
            excepted += 1
            continue
        if declares_total(o):
            disclosed += 1
            continue
        if r["id"] in shipped:
            shipped_ok += 1
            continue
        url = urllib.parse.unquote(r["url"])
        why = None
        m = PAGE_PARAM.search(url)
        if m and not (m.group(1).lower() in ("from", "start")
                      and TIMESTAMPY.match(m.group(2).strip())):
            why = "URL carries a page/offset parameter (%s=)" % m.group(1)
        else:
            m = SIZE_PARAM.search(url)
            if m:
                size = int(m.group(2))
                got = items.get(r["id"])
                if got is not None and got >= size:
                    why = ("probe returned %d for a page size of %d — the read was "
                           "cut at the page boundary" % (got, size))
                elif got is None and size >= 50:
                    why = "URL carries a page-size parameter of %d" % size
        if why and r["id"] in unmeasured:
            seen_unmeasured.add(r["id"])
            print("%-38s %-26s UNMEASURED since %s: %s"
                  % (r["_at"], r["id"], unmeasured[r["id"]][0], unmeasured[r["id"]][1]))
        elif why:
            flagged += 1
            if not a.quiet:
                print("%-38s %-26s %s" % (r["_at"], r["id"], why))

    print("\n%d of %d rows declare no pagination but look paged"
          "  (%d declared pagination_ok, %d declare total_path: bounded, disclosed"
          " in-band when cut, %d paged in the shipped C)"
          % (flagged, n, excepted, disclosed, shipped_ok))
    # An unmeasured row is NOT a clean row: it is named on every run with the
    # date of the reading that failed. A ledger line that no longer matches a
    # flagged row (the row was fixed, renamed or measured) or is older than
    # UNMEASURED_MAX_DAYS fails, so the ledger cannot become a place where a
    # finding is parked and forgotten.
    # Judged only for rows these manifests hold: a run over one manifest says
    # nothing about a ledger line for a row in another.
    present = set(r["id"] for r in rs)
    for rid in sorted((set(unmeasured) & present) - seen_unmeasured):
        ledger_bad.append("%s: ledger line matches no flagged row — delete it" % rid)
    if seen_unmeasured:
        print("    UNMEASURED: %d row(s) could not be read (upstream unreachable); "
              "each is named above and in %s — unexamined, not clean."
              % (len(seen_unmeasured), os.path.relpath(a.unmeasured)))
    for msg in ledger_bad:
        print("    LEDGER: %s" % msg)
    if ambiguous or malformed:
        print("    NOT CHECKED: %d row(s) with an ambiguous opt, %d malformed "
              "line(s) — unexamined, not clean." % (ambiguous, len(malformed)))
    return 1 if (flagged or ambiguous or malformed or ledger_bad) else 0


if __name__ == "__main__":
    sys.exit(main())
