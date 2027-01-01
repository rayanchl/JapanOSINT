#!/usr/bin/env python3
"""lint_sources.py — mechanical checks over the collector tree.

The audit's core finding was not that fixes are missing: it is that *every*
fix already exists somewhere in this tree and the dominant failure mode is
silence — a bad pattern is fixed in one file and left in forty others, and
nothing anywhere notices. Nine of those patterns are mechanically checkable.
This is that checker.

Standard library only (no pip): it has to run in CI, in WSL, and on a
developer box with nothing installed.

Usage:
  tools/lint_sources.py                 # run every check against the baseline
  tools/lint_sources.py --count         # print the real registered-source count
  tools/lint_sources.py --list-ids      # every registered source id, one per line
  tools/lint_sources.py --by-collector  # counts per .collector group
  tools/lint_sources.py --check dup-id  # run one check (repeatable)
  tools/lint_sources.py --verbose       # list every finding, not just the first 20
  tools/lint_sources.py --write-baseline  # re-record the current counts

Exit status: 0 when every check is at or below its recorded baseline,
1 when any check regressed, 2 on a usage/内部 error.

WHY A BASELINE.  These patterns have thousands of pre-existing instances.
A checker that fails on day one gets disabled on day one. So each check
records a known-bad count in tools/lint_baseline.json and only fails when the
count goes UP. The number can only ratchet down; every fix that lands should
be followed by --write-baseline so the new floor is locked in.

WHY MACRO EXPANSION.  A naive `grep -c REGISTER_SOURCE` is wrong and its
wrongness is already enshrined in six tracked documents with six different
source counts. `RSSX()` in collectors/sources/arxiv_feeds.c expands to a full
source_def *plus* its own REGISTER_SOURCE, so one line there is 41 sources.
This tool inlines local `.inc` includes and expands the file's own
function-like and object-like macros before counting, which is why its number
disagrees with every count previously written down.
"""

import argparse
import json
import glob
import multiprocessing
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)                 # native/
REPO = os.path.dirname(NATIVE)                 # repo root
COLLECTORS = os.path.join(NATIVE, "collectors")
SRC_DIR = os.path.join(COLLECTORS, "sources")  # the shared .inc/.h still live here
GEN_REGISTRY = os.path.join(NATIVE, "core", "source_registry.gen.c")
BASELINE_PATH = os.path.join(HERE, "lint_baseline.json")

MAX_EXPANDED = 12 * 1024 * 1024   # per-TU guard against a runaway expansion


# --------------------------------------------------------------------------
# Source reading / comment stripping
# --------------------------------------------------------------------------

def read(path):
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        return fh.read()


_COMMENT_SCAN = re.compile(
    r'"(?:\\.|[^"\\\n])*"'          # string literal
    r"|'(?:\\.|[^'\\\n])*'"         # char literal
    r"|/\*.*?\*/"                   # block comment
    r"|//[^\n]*",                   # line comment
    re.S)


def strip_comments(text):
    """Drop comments, keep line count stable so reported lines stay true."""
    def sub(m):
        s = m.group(0)
        if s.startswith("/*") or s.startswith("//"):
            return "\n" * s.count("\n")
        return s
    text = _COMMENT_SCAN.sub(sub, text)
    # `#ifdef JO_TEST_PODS ... #endif`: test fixtures that the production build
    # does not compile (native/collectors/pod/geojson_file.c). The count must
    # agree with the binary, so a block the build skips is skipped here too.
    return _TEST_POD_BLOCK.sub(lambda m: "\n" * m.group(0).count("\n"), text)


_TEST_POD_BLOCK = re.compile(
    r"^[ \t]*#[ \t]*ifdef[ \t]+JO_TEST_PODS\b.*?^[ \t]*#[ \t]*endif\b[^\n]*",
    re.M | re.S)


def join_continuations(text):
    return re.sub(r"\\\n", " ", text)


# --------------------------------------------------------------------------
# A very small C preprocessor: local #include "*.inc", #define, expansion.
#
# This is deliberately not a real preprocessor. It only has to be right about
# the one construct that matters — a macro whose body contains a source_def
# and a REGISTER_SOURCE — and honest about everything it cannot resolve.
# --------------------------------------------------------------------------

_DEFINE_RE = re.compile(
    r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)(\([^)]*\))?[ \t]*(.*)$", re.M)


def inline_includes(path, seen=None):
    """Textually inline local `#include "…​.inc"` (never compiled standalone)."""
    if seen is None:
        seen = set()
    real = os.path.abspath(path)
    if real in seen:
        return ""
    seen.add(real)
    text = read(path)
    base = os.path.dirname(real)
    out = []
    pos = 0
    # A trailing comment is legal C after the include and the compiler takes
    # the line; the matcher must too. It required end-of-line right after the
    # quote, so `#include "_vjson_idkeys.inc"   /* ... */` was never inlined
    # and six VJSON_IDKEYS rows read as unregistered (2026-11-08: the count
    # fell 61,527 -> 61,521 while the binary still registered all of them).
    for m in re.finditer(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+\.inc)"'
                         r'[ \t]*(?:/\*.*?\*/[ \t]*|//[^\n]*)?$',
                         text, re.M):
        out.append(text[pos:m.start()])
        # Mirror the compiler's -iquote search: the including file's own
        # directory first, then collectors/sources where the shared .inc files
        # live. Without the second path a collector that has MOVED out of
        # sources/ silently fails to inline _verified_macros.inc, its VJSON
        # invocations never expand, and the file reports ZERO sources while
        # compiling and registering all of them correctly. Measured: the count
        # collapsed 9,717 -> 1,801 the moment 181 generated files moved into
        # feed/generated/, with the binary still registering 10,323.
        inc = os.path.join(base, m.group(1))
        if not os.path.exists(inc):
            inc = os.path.join(SRC_DIR, m.group(1))
        out.append(inline_includes(inc, seen) if os.path.exists(inc) else "")
        pos = m.end()
    out.append(text[pos:])
    return "".join(out)


def collect_defines(text):
    """Pull #define out of `text`; return (obj_macros, fn_macros, rest)."""
    obj, fn = {}, {}
    rest = []
    pos = 0
    for m in _DEFINE_RE.finditer(text):
        rest.append(text[pos:m.start()])
        name, params, body = m.group(1), m.group(2), m.group(3).strip()
        if params is None:
            obj[name] = body
        else:
            plist = [p.strip() for p in params[1:-1].split(",") if p.strip()]
            fn[name] = (plist, body)
        pos = m.end()
    rest.append(text[pos:])
    return obj, fn, "".join(rest)


def _split_args(text, open_idx):
    """Parse a macro argument list starting at text[open_idx] == '('.

    Returns (args, index_after_close) or (None, None) when unbalanced.
    Respects nesting, string and char literals — collector macros routinely
    pass JSON tag arrays containing commas inside a string.
    """
    depth = 0
    i = open_idx
    start = open_idx + 1
    args = []
    n = len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            q = c
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == q:
                    break
                i += 1
            i += 1
            continue
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if depth == 0:
                args.append(text[start:i])
                return [a.strip() for a in args], i + 1
        elif c == "," and depth == 1:
            args.append(text[start:i])
            start = i + 1
        i += 1
    return None, None


_TOKEN = re.compile(
    r'"(?:\\.|[^"\\])*"'
    r"|'(?:\\.|[^'\\])*'"
    r"|\b[A-Za-z_]\w*\b")


def _substitute(body, params, args):
    """Substitute macro arguments, honouring `#x` stringify and `a##b` paste."""
    amap = dict(zip(params, args))
    out = []
    pos = 0
    for m in _TOKEN.finditer(body):
        tok = m.group(0)
        out.append(body[pos:m.start()])
        pos = m.end()
        if tok[0] in "\"'":
            out.append(tok)
            continue
        if tok in amap:
            prev = body[:m.start()].rstrip()
            if prev.endswith("#") and not prev.endswith("##"):
                out[-1] = out[-1].rstrip()[:-1]
                out.append('"%s"' % amap[tok].replace("\\", "\\\\")
                           .replace('"', '\\"'))
            else:
                out.append(amap[tok])
        else:
            out.append(tok)
    out.append(body[pos:])
    return re.sub(r"\s*##\s*", "", "".join(out))


def _apply(params, body, args):
    """Bind args to params (handling variadics) and substitute. None on arity
    mismatch — the invocation is then left alone rather than mangled.

    Variadic registration macros are real here: `SOC_SOURCE(sym, ID, …, IVAL,
    ...)` in collectors/sources/reg2_socrata_registries.c registers 14 sources
    that a fixed-arity expander silently misses."""
    variadic = bool(params) and params[-1].endswith("...")
    if not variadic:
        if len(args) != len(params):
            return None
        return _substitute(body, params, args)
    fixed = params[:-1]
    vname = "__VA_ARGS__" if params[-1] == "..." else params[-1][:-3].strip()
    if len(args) < len(fixed):
        return None
    rest = ", ".join(args[len(fixed):])
    if not rest.strip():
        # GNU `, ##__VA_ARGS__` comma elision: drop the comma with the arg.
        body = re.sub(r",\s*##\s*" + re.escape(vname) + r"\b", "", body)
    return _substitute(body, fixed + [vname], args[:len(fixed)] + [rest])


def expand_macros(text, obj, fn, depth=0):
    """Expand the TU's own macros until stable (bounded)."""
    if depth > 10 or len(text) > MAX_EXPANDED:
        return text
    changed = False
    out = []
    i = 0
    n = len(text)
    while i < n:
        m = _TOKEN.search(text, i)
        if not m:
            out.append(text[i:])
            break
        out.append(text[i:m.start()])
        tok = m.group(0)
        if tok[0] in "\"'":
            out.append(tok)
            i = m.end()
            continue
        if tok in fn:
            j = m.end()
            while j < n and text[j] in " \t\r\n":
                j += 1
            if j < n and text[j] == "(":
                args, end = _split_args(text, j)
                params, body = fn[tok]
                sub = _apply(params, body, args) if args is not None else None
                if sub is not None:
                    out.append(sub)
                    i = end
                    changed = True
                    continue
            out.append(tok)
            i = m.end()
            continue
        if tok in obj:
            out.append(obj[tok])
            i = m.end()
            changed = True
            continue
        out.append(tok)
        i = m.end()
    result = "".join(out)
    if changed:
        return expand_macros(result, obj, fn, depth + 1)
    return result


def _relevant_macros(obj, fn):
    """Keep only macros worth expanding.

    Expanding everything is both slow and pointless: we only need macros that
    (transitively) produce a source_def/REGISTER_SOURCE, plus short object-like
    macros, which are how collector files parametrise COLL/INTERVAL/category
    inside those very definitions.
    """
    keep_fn = {}
    for _ in range(4):
        grew = False
        for name, (params, body) in fn.items():
            if name in keep_fn:
                continue
            if ("REGISTER_SOURCE" in body or "source_def" in body
                    or any(k + "(" in body.replace(" ", "") for k in keep_fn)):
                keep_fn[name] = (params, body)
                grew = True
        if not grew:
            break
    keep_obj = {k: v for k, v in obj.items() if len(v) <= 200 and k != v}
    return keep_obj, keep_fn


def preprocess_tu(path):
    """.c file -> macro-expanded, comment-free text."""
    text = join_continuations(strip_comments(inline_includes(path)))
    obj, fn, rest = collect_defines(text)
    obj, fn = _relevant_macros(obj, fn)
    return expand_macros(rest, obj, fn)


# --------------------------------------------------------------------------
# Registration extraction
# --------------------------------------------------------------------------

_STRLIT = re.compile(r'\s*"((?:\\.|[^"\\])*)"')


def _read_string_concat(text, pos):
    """Read one or more adjacent string literals; None if not a literal."""
    parts = []
    while True:
        m = _STRLIT.match(text, pos)
        if not m:
            break
        parts.append(m.group(1))
        pos = m.end()
    return "".join(parts) if parts else None


def _brace_block(text, open_idx):
    depth = 0
    i = open_idx
    n = len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            q = c
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == q:
                    break
                i += 1
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return text[open_idx:i + 1]
        i += 1
    return text[open_idx:]


_DEF_RE = re.compile(r"\bsource_def\s+([A-Za-z_]\w*)\s*=\s*\{")
_REG_RE = re.compile(r"\bREGISTER_SOURCE\s*\(\s*([A-Za-z_]\w*)\s*\)")

# The SECOND registration path. lib/hpengine.h's HP_REGISTER_TABLE(TBL) takes a
# `static const hp_source TBL[]` row table and turns every row into a
# source_def at constructor time (lib/hpengine.c hp_register). There is no
# `source_def X = {` and no REGISTER_SOURCE(X) anywhere in those files, so the
# two regexes above see nothing — which is how 601 registered ids across 29
# hp_*.c files stayed invisible to every check in this tool, and why
# `--count` disagreed with the built binary's --list-sources by exactly that
# number.
_HP_TBL_RE = re.compile(r"\bhp_source\s+([A-Za-z_]\w*)\s*\[\s*\]\s*=\s*\{")
_HP_REG_RE = re.compile(r"\bHP_REGISTER_TABLE\s*\(\s*([A-Za-z_]\w*)\s*\)")


def _hp_rows(block):
    """Split an hp_source[] initialiser into its top-level `{ ... }` rows.

    Brace counting, not a regex: rows nest braces and carry string literals
    holding both braces and escaped quotes."""
    rows, depth, start = [], 0, None
    in_str = esc = False
    for i, ch in enumerate(block):
        if in_str:
            if esc:
                esc = False
            elif ch == "\\":
                esc = True
            elif ch == '"':
                in_str = False
            continue
        if ch == '"':
            in_str = True
        elif ch == "{":
            depth += 1
            if depth == 2:
                start = i
        elif ch == "}":
            if depth == 2 and start is not None:
                rows.append(block[start:i + 1])
                start = None
            depth -= 1
            if depth == 0:
                break
    return rows


def _hp_registrations(text):
    """-> [(id, table_symbol, collector)] for every HP_REGISTER_TABLE row.

    Mirrors hp_register() exactly, including its two skip rules: a row with no
    .id or no .url is never registered, so it must not be counted here."""
    tables = {m.group(1): _brace_block(text, m.end() - 1)
              for m in _HP_TBL_RE.finditer(text)}
    found = []
    for m in _HP_REG_RE.finditer(text):
        block = tables.get(m.group(1))
        if not block:
            continue
        for row in _hp_rows(block):
            idm = re.search(r"\.id\s*=", row)
            if not idm or not re.search(r"\.url\s*=", row):
                continue                      # hp_register skips these rows
            sid = _read_string_concat(row, idm.end())
            if not sid:
                continue
            cm = re.search(r"\.collector\s*=", row)
            coll = _read_string_concat(row, cm.end()) if cm else None
            # hp_register's default when the row does not name one.
            found.append((sid, m.group(1), coll or "osint"))
    return found


def registrations(path):
    """-> (list of (id, symbol, collector), list of unresolved symbols)."""
    text = preprocess_tu(path)
    defs = {}
    for m in _DEF_RE.finditer(text):
        block = _brace_block(text, m.end() - 1)
        idm = re.search(r"\.id\s*=", block)
        cm = re.search(r"\.collector\s*=", block)
        sid = _read_string_concat(block, idm.end()) if idm else None
        coll = _read_string_concat(block, cm.end()) if cm else None
        defs[m.group(1)] = (sid, coll)
    found, unresolved = [], []
    for m in _REG_RE.finditer(text):
        sym = m.group(1)
        sid, coll = defs.get(sym, (None, None))
        if sid:
            found.append((sid, sym, coll))
        else:
            unresolved.append(sym)
    found.extend(_hp_registrations(text))
    return found, unresolved


def source_files():
    """Every TU that can register a source.

    Not just collectors/sources/: core/db.c, core/media.c, core/translate.c and
    core/camera_stills.c each REGISTER_SOURCE an internal maintenance/enrich
    pod. Scanning only the collector directory undercounted the registry by 17
    against what the built binary reports from --list-sources.

    RECURSIVE under collectors/, because a collector organised into a
    subdirectory still registers. A flat listdir() here is the same trap the
    Makefile had: it reported 1,801 sources the moment 221 files moved, while
    the binary went on registering 10,323. The other three roots stay flat --
    core/, lib/ and native/ itself have no collector subtree.
    """
    out = []
    for root, _dirs, names in os.walk(COLLECTORS):
        out.extend(os.path.join(root, f) for f in names if f.endswith(".c"))
    for d in (os.path.join(NATIVE, "core"), os.path.join(NATIVE, "lib"), NATIVE):
        if not os.path.isdir(d):
            continue
        for f in sorted(os.listdir(d)):
            p = os.path.join(d, f)
            if f.endswith(".c") and os.path.isfile(p):
                out.append(p)
    return sorted(out)


def collector_files():
    """Every .c AND .inc under collectors/ — the files that emit intel rows.

    RECURSIVE, and it has to stay that way. This used to list SRC_DIR flatly,
    which is the same trap the Makefile had: once collectors are organised into
    subdirectories a listdir() stops seeing them, --count silently drops, and
    the number every doc quotes (and `make source-floor` asserts) is wrong while
    the binary registers all of them correctly. Walk COLLECTORS, not SRC_DIR.

    .inc as well as .c, and for the same reason of not being blind to code that
    ships. The .inc files are not headers-with-declarations, they are collector
    bodies that happen to be textually included — od_shared.inc alone is 817
    lines ending in an emit(), sanc_common.inc 931, trn_common.inc 770, and
    _verified_macros.inc is the emit path for 144 files. Scanning only *.c meant
    every line-based check below (geo-precision, quarantine-empty,
    snprintf-guard, rowid-unchecked) never saw ~3k lines of exactly the code
    they exist to police.
    """
    out = []
    for root, _dirs, names in os.walk(COLLECTORS):
        for f in names:
            if f.endswith(".c") or f.endswith(".inc"):
                out.append(os.path.join(root, f))
    return sorted(out)


_REG_CACHE = {}


def all_registrations():
    """path -> [(id, symbol)] for the whole collector tree (cached)."""
    if not _REG_CACHE:
        files = source_files()
        for p, got in zip(files, _parallel(registrations, files, chunk=8)):
            _REG_CACHE[p] = got
    return _REG_CACHE


def _jobs():
    """Worker processes: $JO_LINT_JOBS, else one per CPU up to 8."""
    try:
        n = int(os.environ.get("JO_LINT_JOBS", "") or 0)
    except ValueError:
        n = 0
    return max(1, n or min(8, os.cpu_count() or 1))


def _parallel(fn, items, chunk=1):
    """[fn(x) for x in items], in order, over forked workers. The tree is
    hundreds of MB and every file (and every check) is independent, so one
    process spent minutes on what the other cores could share. A worker that
    raises re-raises here; no fork (or one job) runs it in-process."""
    n = min(_jobs(), len(items))
    if n <= 1 or "fork" not in multiprocessing.get_all_start_methods():
        return [fn(x) for x in items]
    with multiprocessing.get_context("fork").Pool(n) as pool:
        return pool.map(fn, items, chunksize=chunk)


def _run_check(name):
    return dict(CHECKS)[name]()


# --------------------------------------------------------------------------
# Checks. Each returns a list of "file:line: message" strings.
# --------------------------------------------------------------------------

def check_dup_id():
    """Duplicate source ids. registry_get() returns the first match, so the
    second definition is scheduled but never dispatchable — a silent failure
    registry.c already warns about at runtime; this catches it at build time."""
    seen = {}
    out = []
    for path, (found, _) in sorted(all_registrations().items()):
        rel = os.path.relpath(path, REPO)
        for sid, _sym, _coll in found:
            if sid in seen:
                out.append("%s: duplicate source id '%s' (also in %s)"
                           % (rel, sid, seen[sid]))
            else:
                seen[sid] = rel
    return out


def check_unresolved_id():
    """REGISTER_SOURCE'd symbols whose .id this tool could not resolve.
    Not a defect by itself — it means the count below is a lower bound, so it
    is reported rather than hidden."""
    out = []
    for path, (_, unresolved) in sorted(all_registrations().items()):
        rel = os.path.relpath(path, REPO)
        for sym in unresolved:
            out.append("%s: REGISTER_SOURCE(%s) — .id not statically resolvable"
                       % (rel, sym))
    return out


def _gen_registry_ids():
    text = strip_comments(read(GEN_REGISTRY))
    ids = []
    for m in re.finditer(r"^\s*\{\s*\"((?:\\.|[^\"\\])*)\"", text, re.M):
        ids.append((m.group(1), text[:m.start()].count("\n") + 1))
    return ids


# Source ids the ENGINE writes under, which therefore have curated metadata in
# source_registry.gen.c but deliberately no source_def. Keep this list to ids
# that a `grep -n '"<id>"' core/*.c` shows being passed to intel_sink_make().
ENGINE_SOURCE_IDS = {
    "osint-search",     # core/pipeline.c:227,358 — the entity-pivot result bucket
}


def check_registry_orphan():
    """Rows in core/source_registry.gen.c with no implementation.

    That table is the curated metadata for the map layers. A row with no
    registered source_def describes a source that cannot ever run, so it
    inflates /api/sources and /api/layers with entries that can never report
    a status — exactly the failure the file's own header comment records
    having cleaned up once for traffic-cameras/public-webcams.

    EXCEPT for a source_id that is written by the engine rather than collected.
    core/pipeline.c builds its sink with intel_sink_make(db, "osint-search"),
    so those rows really are in intel_items and really do need a name, a
    description and a category to render — but there is nothing to schedule or
    dispatch, so a source_def would be wrong in the other direction: it would
    put a non-collector into /api/sources' run lists and the entity-pivot menu.
    Carrying it as a permanent baseline of 1 was the worse option again: a check
    whose output is a constant is a check nobody reads."""
    live = {sid for _, (found, _) in all_registrations().items()
            for sid, _sym, _coll in found}
    rel = os.path.relpath(GEN_REGISTRY, REPO)
    return ["%s:%d: registry row '%s' has no registered source_def"
            % (rel, line, sid)
            for sid, line in _gen_registry_ids()
            if sid not in live and sid not in ENGINE_SOURCE_IDS]


# `return n > 0 ? 0 : -1` and its casted variants. An honest empty fetch
# (upstream had nothing new) returns -1, which the scheduler records as a
# failure and eventually quarantines the source — so a *working* collector
# gets switched off for succeeding quietly.
#
# WHAT THE IDENTIFIER MEANS IS THE WHOLE CHECK.  The shape is only a defect
# when the thing being tested is a ROW count. The identical shape testing a
# *host-success* counter is the documented FIX for this very bug, and it is
# what most of this tree does:
#
#     fprintf(stderr, "[resas-population] emitted %d (%d/47 prefectures …)", …);
#     /* STATUS code, not a row count: a prefecture that returns no series is
#      * an honest empty. Only a total fetch failure is a real error. */
#     return fetched > 0 ? 0 : -1;
#
# Flagging those inverted the check: it reported the cure as the disease, in
# every one of the eleven files it matched. So the name is now part of the
# pattern — it must plausibly mean "rows I emitted", and must not be one of
# the transport-health words.
_QUARANTINE_RE = re.compile(
    r"return\s*\(?\s*(?:\(\s*(?:int|long|size_t|ssize_t|unsigned)"
    r"(?:\s+\w+)?\s*\)\s*)?([A-Za-z_]\w*)\s*\)?\s*>\s*0\s*\?\s*0\s*:\s*-\s*1")

# Names that mean "how many rows did I emit". Zero of these is the honest
# empty the scheduler must not punish.
_ROW_EXACT = {"n", "nn", "cnt", "num", "tot", "total", "rows", "row", "hit",
              "hits", "added", "emitted", "count", "items", "records", "rec",
              "recs", "out", "written", "kept"}
_ROW_SUBSTR = ("count", "cnt", "rows", "emit", "added", "hits", "total",
               "item", "record", "written")

# Names that mean "how many endpoints answered me". Zero of these IS a real
# error — every host was down — and returning -1 is correct.
_HEALTH_EXACT = {"fetched", "ok", "oks", "tok", "done", "transport_ok",
                 "reachable", "live", "alive", "up", "got", "tried", "hosts",
                 "feeds", "pages", "queries", "urls", "success", "successes",
                 "responses", "resp", "http_ok", "any", "seen_ok"}
_HEALTH_SUBSTR = ("fetch", "reachab", "transport", "_ok", "ok_", "alive",
                  "http", "status", "respond", "connect")

# An accumulator legitimately reaches zero; a 0/1 status flag cannot.
# `int n = (sink->emit(sink, &it) >= 0) ? 1 : 0;` in a collector that always
# emits exactly one row is not a row count at all — n==0 means the SINK
# rejected the write, which is a genuine error and must return -1.
_FLAG_ASSIGN = r"\b%s\b\s*=\s*[^;]*\?\s*1\s*:\s*0\s*;"
_ACCUMULATES = r"(?:\b%s\b\s*(?:\+\+|\+=)|\+\+\s*\b%s\b)"


def _is_row_name(name):
    low = name.lower()
    if low in _HEALTH_EXACT or any(s in low for s in _HEALTH_SUBSTR):
        return False
    return low in _ROW_EXACT or any(s in low for s in _ROW_SUBSTR)


def _function_window(text, pos):
    """Text of the enclosing top-level function (a `}` in column 0 ends one)."""
    s = text.rfind("\n}", 0, pos)
    s = s + 2 if s >= 0 else 0
    e = text.find("\n}", pos)
    e = e + 2 if e >= 0 else len(text)
    return text[s:e]


def _scan_lines(paths, regex, message):
    out = []
    for path in paths:
        text = strip_comments(read(path))
        for m in regex.finditer(text):
            line = text[:m.start()].count("\n") + 1
            out.append("%s:%d: %s" % (os.path.relpath(path, REPO), line, message))
    return out


def _tree_c_files():
    roots = [SRC_DIR, os.path.join(NATIVE, "core"), os.path.join(NATIVE, "lib")]
    out = []
    for r in roots:
        if not os.path.isdir(r):
            continue
        for f in sorted(os.listdir(r)):
            if f.endswith(".c") or f.endswith(".inc"):
                out.append(os.path.join(r, f))
    return out


_UNCLASSIFIED = []


def check_quarantine_unclassified():
    """Visible coverage gap for check_quarantine_empty's name vocabulary.

    Reported as its own row so the vocabulary's reach is measured instead of
    assumed. Populated as a side effect of check_quarantine_empty, which the
    CHECKS order guarantees runs first.
    """
    return list(_UNCLASSIFIED)


def check_quarantine_empty():
    del _UNCLASSIFIED[:]
    out = []
    for path in _tree_c_files():
        text = strip_comments(read(path))
        for m in _QUARANTINE_RE.finditer(text):
            var = m.group(1)
            if not _is_row_name(var):
                # Not in the known row-counter vocabulary. That is usually a
                # host-success counter (correct), but it is also how `nrec`,
                # `wrote` and `found` slipped through — so the skip is COUNTED
                # rather than silent. A check reporting 0 must not be read as
                # "the pattern is eradicated" when its own vocabulary is what
                # bounds it; see the quarantine-empty-unclassified row.
                _UNCLASSIFIED.append(
                    "%s:%d: `return %s > 0 ? 0 : -1` — counter name outside the "
                    "known vocabulary, not classified either way"
                    % (os.path.relpath(path, REPO),
                       text[:m.start()].count("\n") + 1, var))
                continue
            fn = _function_window(text, m.start())
            if (re.search(_FLAG_ASSIGN % re.escape(var), fn)
                    and not re.search(_ACCUMULATES % (re.escape(var),
                                                      re.escape(var)), fn)):
                continue                     # 0/1 emit-succeeded flag, not a count
            line = text[:m.start()].count("\n") + 1
            out.append("%s:%d: `return %s > 0 ? 0 : -1` — an honest empty fetch "
                       "is reported as failure and quarantines the source"
                       % (os.path.relpath(path, REPO), line, var))
    return out


# `off += snprintf(buf + off, sizeof buf - off, …)`: snprintf returns the
# length it WOULD have written, so once it truncates, `off` runs past the
# buffer, `buf + off` is out of bounds and `sizeof buf - off` underflows to a
# huge size_t. The fix in this tree is a clamp on the accumulator.
_SNPRINTF_ACC = re.compile(
    r"([A-Za-z_]\w*)\s*\+=\s*(?:\(\s*\w+(?:\s+\w+)?\s*\)\s*)?snprintf\s*\(",
    re.M)


# A guard is any comparison of the accumulator against something that is a
# capacity: sizeof, an ALL_CAPS constant, an identifier that reads like a size
# (cap/len/sz/size/max/lim, or a bare `n`/`avail`/`space`, which is what a
# `(char *out, size_t n)` writer calls its capacity), or a literal.
# `o + 4 < cap`, `j + 4 < n` and `sw + 2 < sizeof summary` are all real guards
# and all appear in this tree.
_GUARD_TMPL = (r"\b%s\b\s*(?:[-+]\s*\w+\s*)?(?:>=|>|<|<=)\s*\(?\s*"
               r"(?:\(\s*\w+(?:\s+\w+)?\s*\)\s*)?"
               r"(?:sizeof\b|[A-Z][A-Z_0-9]{1,}\b"
               r"|\w*(?:cap|len|sz|size|max|lim|room|rem)\w*\b"
               r"|n\b|nn\b|avail\b|space\b|remaining\b|[1-9]\d*)")
_CLAMP_TMPL = r"\b%s\b\s*=\s*\(?\s*(?:\(\s*\w+\s*\)\s*)?(?:sizeof|[A-Z][A-Z_0-9]+)"

# --- proving a sequence of appends cannot overflow -------------------------
#
# The other half of this check's false-positive rate is the append chain that
# needs no runtime guard because it is bounded at compile time:
# core/camera_store.c builds a WHERE clause from three fixed SQL literals whose
# only conversions are `%d` — ~470 bytes worst case into `char w[1200]`. No
# clamp will ever fire there, and demanding one is noise.
#
# So: when every snprintf writing into the buffer has an all-literal format
# whose worst-case expansion is computable, and the sum of those fits the
# declared buffer, the chain is proven safe and is not reported.
#
# `%s` and `%f` are deliberately NOT computable. `%.1f` of a double read from
# an upstream JSON body is up to ~310 characters — a bound that comes from the
# data, not from the code, is not a bound.
_STRING_ARG = re.compile(r'\s*(?:"(?:\\.|[^"\\])*"\s*)+\Z')
_CONV = re.compile(r"%([-+ #0']*)(\d+|\*)?(?:\.(\d+|\*))?(hh|h|ll|l|j|z|t|L)?"
                   r"([diouxXeEfFgGaAcspn%])")


def _literal_len(s):
    """Bytes a C string literal's non-conversion text expands to (escape == 1)."""
    return len(re.sub(r"\\(?:x[0-9A-Fa-f]+|[0-7]{1,3}|.)", "E", s))


def _fmt_bound(fmt):
    """Worst-case bytes `fmt` can produce, or None when it is unbounded."""
    total = 0
    pos = 0
    for m in _CONV.finditer(fmt):
        total += _literal_len(fmt[pos:m.start()])
        pos = m.end()
        width, prec, length, conv = m.group(2), m.group(3), m.group(4), m.group(5)
        if width == "*" or prec == "*":
            return None                       # width supplied at runtime
        if conv == "%":
            b = 1
        elif conv in "diouxX":
            b = 20 if length in ("l", "ll", "j", "z", "t") else 11
        elif conv == "c":
            b = 1
        elif conv == "p":
            b = 20
        elif conv == "n":
            b = 0
        elif conv in "eEgGaA":
            b = int(prec or 6) + 12           # exponent form is bounded
        else:
            return None                       # %s, %f: magnitude/length is data
        total += max(b, int(width or 0))
    total += _literal_len(fmt[pos:])
    return total


def _string_literal_value(arg):
    """Concatenated contents of an all-string-literal argument, else None."""
    if not _STRING_ARG.match(arg):
        return None
    return "".join(re.findall(r'"((?:\\.|[^"\\])*)"', arg))


def _snprintf_calls(region):
    for m in re.finditer(r"\bsnprintf\s*\(", region):
        args, _end = _split_args(region, m.end() - 1)
        if args and len(args) >= 3:
            yield args


def _provably_bounded(region, buf):
    """True when every snprintf into `buf` in `region` is compile-time bounded
    and their total worst case fits `buf`'s declared size."""
    decl = re.search(r"\b%s\s*\[\s*(\d+)\s*\]" % re.escape(buf), region)
    if not decl:
        return False                          # size not visible: prove nothing
    cap = int(decl.group(1))
    total = 0
    for args in _snprintf_calls(region):
        dst = args[0].strip()
        if dst != buf and not re.match(r"^%s\s*\+" % re.escape(buf), dst):
            continue
        fmt = _string_literal_value(args[2])
        if fmt is None:
            return False
        b = _fmt_bound(fmt)
        if b is None:
            return False
        total += b
    return total > 0 and total + 1 <= cap


def _enclosing_conditions(text, pos):
    """Conditions of the if/for/while constructs that ENCLOSE `pos`.

    Walks backwards counting braces. Each time the depth rises (an unmatched
    '{' to our left), the text immediately before that brace is the head of the
    construct we are inside; if it ends in `)` we take the matching
    parenthesised condition. Returns outermost-last. This is what makes the
    difference between a guard that actually protects the call and one that
    merely happens to sit nearby.
    """
    def _cond_ending_at(end):
        """If text[end] is ')' closing an if/for/while head, return (cond, kw_start)."""
        if end <= 0 or text[end] != ')':
            return None, None
        d, j = 0, end
        while j > 0:
            if text[j] == ')':
                d += 1
            elif text[j] == '(':
                d -= 1
                if d == 0:
                    break
            j -= 1
        if j <= 0:
            return None, None
        k = j - 1
        while k > 0 and text[k] in " \t\n\r":
            k -= 1
        kw_end = k + 1
        while k > 0 and (text[k - 1].isalpha() or text[k - 1] == '_'):
            k -= 1
        if text[k:kw_end] not in ("if", "for", "while"):
            return None, None
        return text[j:end + 1], k

    conds = []

    # 1. UNBRACED bodies: `if (has_dc && w < sizeof buf)\n  w += snprintf(...);`
    #    is the dominant idiom in this tree and has no '{' at all, so a
    #    brace-walk alone never sees the guard. Walk back to the start of this
    #    statement, then peel off any chain of unbraced heads above it.
    i, depth = pos, 0
    while i > 0:
        ch = text[i]
        if ch in ')]':
            depth += 1
        elif ch in '([':
            depth -= 1
        elif depth <= 0 and ch in ';{}':
            break
        i -= 1
    j = i
    # Anything between that boundary and the call that is an if/for/while head
    # WITHOUT a following '{' is an unbraced construct enclosing this statement.
    # Scanning forward from the boundary is what makes this correct: walking
    # backwards sails straight past the head and anchors on the previous block's
    # closing brace, which is how the guard on the line directly above the call
    # went unseen.
    for hm in re.finditer(r"\b(if|for|while)\s*\(", text[i + 1:pos]):
        st = i + 1 + hm.end() - 1
        d, e = 0, st
        while e < pos:
            if text[e] == '(':
                d += 1
            elif text[e] == ')':
                d -= 1
                if d == 0:
                    break
            e += 1
        if d == 0 and e < pos:
            tail = text[e + 1:pos]
            if '{' not in tail:
                conds.append(text[st:e + 1])

    # 2. BRACED enclosures, outward.
    depth, i = 0, j
    while i > 0 and len(conds) < 8:
        ch = text[i]
        if ch == '}':
            depth += 1
        elif ch == '{':
            if depth == 0:
                head_end = i - 1
                while head_end > 0 and text[head_end] in " \t\n\r":
                    head_end -= 1
                cond, _ = _cond_ending_at(head_end)
                if cond:
                    conds.append(cond)
            else:
                depth -= 1
        i -= 1
    return conds


def _zero_before_first_append(text, pos, var):
    """True when `var` is provably 0 at `pos`.

    The first append of an accumulator chain is `w += snprintf(buf + w,
    sizeof buf - w, ...)` with `w` freshly initialised to 0, so the size
    argument is the full buffer and no guard is possible or needed. Only the
    APPENDS AFTER it need one.
    """
    head = text[:pos]
    init = list(re.finditer(r"\b(?:int|size_t|long|unsigned)?\s*\b%s\s*=\s*0\s*;"
                            % re.escape(var), head))
    if not init:
        return False
    after = head[init[-1].end():]
    return not re.search(r"\b%s\s*(?:\+=|=|\+\+|--)" % re.escape(var), after)


def check_snprintf_guard():
    out = []
    for path in _tree_c_files():
        text = strip_comments(read(path))
        lines = text.split("\n")
        for m in _SNPRINTF_ACC.finditer(text):
            var = m.group(1)
            ln = text[:m.start()].count("\n")
            # The guard must DOMINATE the call, not merely co-occur near it.
            #
            # This used to scan a +-20 line window, which any incidental
            # comparison of the same variable disarmed:
            #
            #     if (off > 3) { puts("x"); }              /* unrelated */
            #     off += snprintf(buf + off, sizeof buf - off, "%s", junk);
            #
            # went undetected. A real guard is either the condition of the
            # construct ENCLOSING the call (`for (...; w < sizeof buf; ...)`,
            # `if (off < cap)`) or a clamp on the lines immediately after it.
            # Both are checked below; nothing else counts.
            if _zero_before_first_append(text, m.start(), var):
                continue
            guard = None
            for cond in _enclosing_conditions(text, m.start()):
                if re.search(_GUARD_TMPL % re.escape(var), cond):
                    guard = cond
                    break
            # A clamp belongs to this call only if it is right underneath it.
            clamp = re.search(_CLAMP_TMPL % re.escape(var),
                              "\n".join(lines[ln:ln + 4]))
            if guard or clamp:
                continue
            args, _end = _split_args(text, m.end() - 1)   # regex ends at '('
            dst = args[0].strip() if args else ""
            bm = re.match(r"^([A-Za-z_]\w*)\s*(?:\+|$)", dst)
            if bm and _provably_bounded(_function_window(text, m.start()),
                                        bm.group(1)):
                continue
            out.append("%s:%d: `%s += snprintf(...)` with no remaining-space "
                       "guard on %s" % (os.path.relpath(path, REPO),
                                        ln + 1, var, var))
    return out


# sqlite3_last_insert_rowid() returns the rowid of the last SUCCESSFUL insert
# on the connection — which, after an sqlite3_step() whose status was thrown
# away, may be some other statement's row entirely. core/intel.c:109 already
# carries the comment explaining this; everywhere else has to be checked.
# A *statement-position* sqlite3_step(): its status goes nowhere. Steps whose
# result is assigned or compared (`inserted = (sqlite3_step(s) == SQLITE_DONE)`,
# as core/intel.c does) are correct and must not be flagged.
_STEP_UNCHECKED = re.compile(r"(?:^|[;{}])[ \t]*sqlite3_step\s*\([^;)]*\)\s*;", re.M)
_ROWID = re.compile(r"sqlite3_last_insert_rowid\s*\(")


def check_rowid_unchecked():
    out = []
    for path in _tree_c_files():
        text = strip_comments(read(path))
        lines = text.split("\n")
        for m in _ROWID.finditer(text):
            ln = text[:m.start()].count("\n")
            window = "\n".join(lines[max(0, ln - 10):ln])
            if _STEP_UNCHECKED.search(window):
                out.append("%s:%d: last_insert_rowid() read after an unchecked "
                           "sqlite3_step()" % (os.path.relpath(path, REPO), ln + 1))
    return out


# Any row carrying a coordinate has to say how good that coordinate is.
# Without geo_precision the map cannot tell an exact camera fix from a
# prefecture centroid, and the audit's fabricated-geometry findings all look
# identical to real geometry at the API boundary.
#
# TWO WAYS TO EMIT GEOMETRY, and for a long time this check only saw one.
#
#   1. By hand, on the intel_item:  `it.has_geo = 1; it.geometry_geojson = …`.
#   2. Through the library: build `gj_point_feature(lon, lat)`, attach
#      properties, and hand the array to geojson_emit_features() /
#      geojson_emit_doc(); or hand a camera Feature to camera_upsert().
#
# In form (2) `has_geo` is set inside lib/geojson.c (geojson_emit_features →
# `it.has_geo = geo`) and core/camera_store.c, never in the collector file, so
# neither of the two patterns above appears anywhere in the ~225 collectors
# that take that path. They were invisible to this check — which is the whole
# population the check exists for, since a library-emitted Point looks exactly
# as authoritative at the API boundary as a hand-built one. Matching the call
# sites is what makes the reported population the real one.
_EMITS_GEO = re.compile(r"\.has_geo\s*=\s*1|\.geometry_geojson\s*=\s*[^N]|"
                        r"\bhas_geo\s*=\s*1\b|"
                        r"\bgj_point_feature\s*\(|"
                        r"\bgeojson_emit_features\s*\(|"
                        r"\bgeojson_emit_doc\s*\(|"
                        r"\bcamera_upsert\s*\(")


def check_geo_precision():
    """One emit site is exempted by ITS OWN function, not by the whole file.

    A file-wide `if "geo_precision" in text: continue` meant one compliant emit
    hid every other emit in the same file. That matters most exactly where the
    file is shared: _verified_macros.inc is the emit path for 144 collectors,
    and av_common.inc / od_shared.inc / sanc_common.inc are similar.
    """
    out = []
    for path in collector_files():
        text = strip_comments(read(path))
        for m in _EMITS_GEO.finditer(text):
            if "geo_precision" in _function_window(text, m.start()):
                continue
            ln = text[:m.start()].count("\n") + 1
            out.append("%s:%d: emits geometry with no geo_precision property"
                       % (os.path.relpath(path, REPO), ln))
    return out


def _feed_format_key(url):
    """A feed URL with the FORMAT it asks for normalised away.

    Joomla serves one feed as `?format=feed&type=rss` and `&type=atom`;
    WordPress serves one as `/feed/`, `/feed/atom/`, `/feed/rss2/` and `/rss1`.
    Those are serialisations of the same items, not two collections."""
    u = re.sub(r'^http://', 'https://', url)
    u = re.sub(r'://www\.', '://', u)
    u = re.sub(r'[?&]type=(?:rss|rss2|atom)\b', '', u)
    u = re.sub(r'[?&]feed=(?:rss|rss2|atom|rdf)\b', '', u)
    u = re.sub(r'[?&]format=feed\b', '', u)
    u = re.sub(r'/feed/(?:atom|rss2?)/?$', '/feed/', u)
    u = re.sub(r'/(?:feed|rss|rss2|rss\.xml|rss2\.xml|atom\.xml|feed\.xml|'
               r'index\.rss)/?$', '/feed/', u)
    u = re.sub(r'/rss1$', '/feed/', u)
    # a query left starting with `&`, or left empty, after the strip
    u = re.sub(r'\?&', '?', u)
    return u.rstrip('?&/')


def check_feed_format_twin():
    """Two rows reading ONE feed under two format spellings.

    core/intel.c keys every row as uid = "<source_id>|<remote_key>", so two
    rows on one feed do not dedupe: every item is stored once per row and the
    request is spent twice. Measured 2026-11-05 across the whole tree: **693
    groups, 1,391 rows**, and in 689 of the 693 every member stored the
    identical record count. Twelve groups read through the engine held **228
    database rows for 107 distinct titles**, several of them from
    byte-identical responses (`?type=rss` and `?type=atom` answering the same
    25,914 bytes). 698 rows were retired; the evidence is per row in
    docs/removed-sources-2026-11-05-feed-format-twins.tsv.

    THIS IS A CHECK OF ITS OWN BECAUSE dup-endpoint COULD NOT SEE IT, for two
    independent reasons, either of which alone would have been enough: that
    check groups host+path+QUERY textually, so `type=rss` and `type=atom` are
    two endpoints to it; and it only reports an endpoint shared by 2+ FILES,
    while every one of the 693 groups sits inside a single file. It is the same
    blind spot the 2026-10-25 `&amp;` twin note records — "check_dup_endpoint,
    which groups on host + path + query textually, could not group them" — in
    the shape that survived that pass.

    Reported per group rather than per row, and NOT baselined: the population
    is zero now, so any new one is a regression. A publisher that really does
    serve different CONTENT under two spellings says so with a
    `feed-format-twin-ok: <reason>` marker in the row, as `page-offset-ok` and
    `detail-self-hop-ok` do. One group needed that judgement in the retirement
    pass and it was decided by measurement, not by the rule: on
    mairie-saint-christophe-des-bardes.com the `type=rss` spelling answers 0
    bytes twice while `type=atom` stores 20, so the ATOM row is the one that
    survives there."""
    groups = {}
    for path in source_files():
        text = read(path)
        if "hp_source" not in text:
            continue
        for m in _HP_TBL_RE.finditer(text):
            block = _brace_block(text, m.end() - 1)
            if not block:
                continue
            for row in _hp_rows(block):
                if "feed-format-twin-ok" in row:
                    continue
                um = re.search(r"(?<![\w.])\.url\s*=", row)
                idm = re.search(r"\.id\s*=", row)
                if not um or not idm:
                    continue
                url = _read_string_concat(row, um.end())
                sid = _read_string_concat(row, idm.end())
                if not url or not sid:
                    continue
                k = _feed_format_key(url)
                # A row that asked for no format at all still belongs in the
                # group when its path IS a feed: WordPress's commonest pair is
                # `/feed/` beside `/feed/atom/`, and skipping the plain member
                # left one url in the group and reported nothing. Checked
                # against the pre-retirement tree, which is the only way to see
                # it: hp3b44_ukgov.c read 8 groups with the skip and 10 without
                # — the two missing ones were exactly that shape.
                if k == url and not re.search(r"/(?:feed|rss)/?$", url):
                    continue
                groups.setdefault((os.path.relpath(path, REPO), k), {})[url] = sid
    out = []
    for (rel, k), byurl in sorted(groups.items()):
        if len(byurl) < 2:
            continue
        out.append("%s: %s is read under %d format spellings (%s) -- one feed, "
                   "one row; the others store every item a second time"
                   % (rel, k, len(byurl),
                      ", ".join("%s=%s" % (s, u.rsplit("?", 1)[-1][:28])
                                for u, s in sorted(byurl.items()))))
    return out


# CKAN's DataStore reads ONE table per resource_id. Two rows that ask
# `datastore_search?resource_id=X&limit=1000` and `...?resource_id=X&limit=100`
# read the same table; limit/offset/q/sort/filters only bound or order the
# walk. Keyed on the whole query, dup-endpoint saw two endpoints: PR #152
# found three such pairs by hand (its JO92 rows against
# JO64_CKANDS_50B0129707, JO64_CKANDS_C3DBF38444 and JO65_CKANDS_4991E507FF).
# Narrow on purpose: only the `datastore_search` action (not
# `datastore_search_sql`, whose SQL names the table itself), only when the
# query carries exactly one resource_id, and only a STATIC query. A URL with
# an expansion token (`{q}`, `{date}`, ...) is an entity pivot or a dated
# window, run on demand or per window: measured 2026-12-23 on main faa6ddae,
# collapsing those too added 396 groups, every one a full-table feed beside a
# `{q}`-filtered pivot on the same table (hp3b95_usrecords.c alone 300) --
# two services, not one table read twice -- against 37 groups of two static
# rows. Anything else keeps its textual key.
_CKAN_DS_PATH = re.compile(r"/datastore_search$", re.I)


def _endpoint_key(netloc, path, query):
    """dup-endpoint's grouping key: (host, path, query), lowercased host,
    trailing slash dropped; a CKAN datastore_search keeps only its
    resource_id."""
    from urllib.parse import parse_qs
    host, path = netloc.lower(), path.rstrip("/")
    if _CKAN_DS_PATH.search(path) and "{" not in query:
        rid = parse_qs(query, keep_blank_values=True).get("resource_id", [])
        if len(rid) == 1 and rid[0]:
            return (host, path, "resource_id=" + rid[0].strip().lower())
    return (host, path, query)


# (url_a, url_b, same_key)
_ENDPOINT_KEY_FIXTURES = [
    # the PR #152 shape: one table, two limits
    ("https://data.example.jp/api/3/action/datastore_search?resource_id=AbC-1&limit=1000",
     "https://data.example.jp/api/3/action/datastore_search?limit=100&resource_id=abc-1", True),
    # offset, a fixed q and sort do not change the table either
    ("https://data.example.jp/api/3/action/datastore_search?resource_id=abc-1&q=tokyo&sort=_id%20desc",
     "https://data.example.jp/api/3/action/datastore_search/?resource_id=abc-1&offset=0", True),
    # an entity pivot on the table is not the feed that walks it
    ("https://data.example.jp/api/3/action/datastore_search?resource_id=abc-1&limit=100",
     "https://data.example.jp/api/3/action/datastore_search?resource_id=abc-1&q={q}", False),
    # a different table is a different endpoint
    ("https://data.example.jp/api/3/action/datastore_search?resource_id=abc-1",
     "https://data.example.jp/api/3/action/datastore_search?resource_id=abc-2", False),
    # the same resource id on another portal is another table
    ("https://data.example.jp/api/3/action/datastore_search?resource_id=abc-1",
     "https://data.example.org/api/3/action/datastore_search?resource_id=abc-1", False),
    # datastore_search_sql is not collapsed: its SQL is the query
    ("https://data.example.jp/api/3/action/datastore_search_sql?sql=SELECT%201",
     "https://data.example.jp/api/3/action/datastore_search_sql?sql=SELECT%202", False),
    # any other endpoint keeps its whole query
    ("https://api.example.test/v1/items?resource_id=abc-1&limit=10",
     "https://api.example.test/v1/items?resource_id=abc-1&limit=20", False),
]


def _endpoint_key_fixtures_ok():
    from urllib.parse import urlsplit
    bad = []
    for a, b, want in _ENDPOINT_KEY_FIXTURES:
        sa, sb = urlsplit(a), urlsplit(b)
        got = (_endpoint_key(sa.netloc, sa.path, sa.query)
               == _endpoint_key(sb.netloc, sb.path, sb.query))
        if got != want:
            bad.append("  %s vs %s -> %s, expected %s" % (a, b, got, want))
    if bad:
        sys.stderr.write("dup-endpoint key no longer sees its own cases:\n"
                         + "\n".join(bad) + "\n")
        return False
    return True


def check_dup_endpoint():
    """The same upstream endpoint fetched by more than one collector file.

    Why this is a real defect and not just untidiness: core/intel.c keys every
    row as uid = "<source_id>|<remote_key>", so two collectors hitting one
    endpoint do NOT dedupe — the same upstream record is stored twice in
    intel_items and twice in the FTS mirror, and we spend two requests to get
    it. At the time this check was added, 531 endpoints were fetched by 2+
    files. The dominant pattern is cross-batch: a later generated batch
    re-discovered endpoints an earlier one already had (vsrc13 vs vsrc2), plus
    the world_reg_* / reg_* registry families covering the same ground.

    Normalised on host+path+query, lowercased host, trailing slash dropped, so
    a scheme change or a stray slash is not counted as a second endpoint.

    Baselined rather than hard-failing: untangling 531 pairs is a per-pair
    judgement (some are genuinely different query shapes against one base), so
    this ratchets down instead of blocking. Adding a NEW duplicate fails.
    """
    from urllib.parse import urlsplit
    if not _endpoint_key_fixtures_ok():
        sys.exit(2)
    # A comma is LEGAL inside a query value and must not end the match.
    # Excluding it truncated `?from=act,trans&trans_country_code=BW` to
    # `?from=act`, so eleven distinct per-country IATI endpoints collapsed onto
    # one key and were reported as duplicates of each other. The closing quote
    # already terminates a URL in a C string literal, so `,` never needed to.
    url_re = re.compile(r'https?://[^\s"\')\\]+')
    # `.portal` is documentation, not a request. source.h defines it as the
    # "canonical/base" human-facing URL, and the engine never fetches it -- it
    # only ever requests `.url` (and `.detail_url`). Counting it as a fetched
    # endpoint makes two hp_source tables that merely CITE the same portal look
    # like two collectors fetching one endpoint twice. That is a false positive,
    # and it scales with the number of rows: batch 18 added 212 rows and pushed
    # this check 528 -> 559 without introducing a single duplicate request
    # (verified by recomputing over `.url` values alone, which gives 0). Strip
    # the portal assignment before harvesting URLs.
    # `.base` is stripped for the same reason: it is the bare host that
    # page-relative fetches are joined to, not itself a fetched endpoint. Two
    # tables naming the same host in `.base` while fetching different pages
    # were being reported as one duplicated request (batch 25, jc3.or.jp).
    # `.token_url` (2026-12-06) is where a row EXCHANGES its credential for an
    # access token, once a run; the data it reads is `.url`. A bespoke
    # collector that does the same OAuth exchange by hand (flight_adsb.c,
    # OpenSky) names the same token endpoint, and the first build with the
    # field reported that as one source fetched twice.
    # `.href_must` is the same shape again: a prefix a stored link must start
    # with (a filter on what a fetched page links to), never itself requested.
    # The t.me/s/{qn} row's `.href_must = "https://t.me/"` read as the bare
    # endpoint "t.me", shared with world_telegram.c's handle-stripping prefix.
    # `.index_url` is the same: the engine fetches it only to find the
    # current data link (lib/hpengine.h index_url) and stores nothing
    # from it; the row's records come from the page it resolves to, whose
    # last-known address is the row's `.url`, still checked here. Batch
    # 93's MIC political-funds row resolves the newest reports/SD page from
    # the seijishikin index that gov_money.c reads as a list of links:
    # two different record sets, one shared lookup page.
    portal_re = re.compile(r'\.(?:portal|base|token_url|href_must|index_url)\s*=\s*"[^"]*"')
    # A `Referer:` / `Origin:` header VALUE names the site the request claims
    # to come from; it is never fetched. Batch 39 sends `Referer:
    # https://www.sse.com.cn/` from two tables (SSE's query API demands it),
    # and the check reported that as one endpoint fetched by two files.
    # A `User-Agent:` value is the same shape: the 491 feed rows recovered from
    # bot walls on 2026-10-20 declare `Mozilla/5.0 (compatible; JapanOSINT/1.0;
    # +<the project's repository URL>)`, and that contact URL — never
    # fetched, it is who to write to — read as one endpoint shared by six
    # tables and failed this gate.
    header_re = re.compile(r'"(?:Referer|Origin|User-Agent)\s*:\s*[^"]*"', re.I)
    by_url = {}
    for root, _dirs, names in os.walk(COLLECTORS):
        if os.sep + "obj" in root:
            continue
        for f in names:
            if not f.endswith((".c", ".inc")):
                continue
            p = os.path.join(root, f)
            for m in url_re.findall(header_re.sub("", portal_re.sub("", read(p)))):
                u = m.rstrip('".,)\\')
                try:
                    s = urlsplit(u)
                except ValueError:
                    continue
                if not s.netloc:
                    continue
                # A `{v}` template is a PER-RECORD detail route, not an
                # endpoint: it expands to one URL per id drawn from its own
                # row's list, so 24 country rows sharing
                # ".../catalog/{v}" fetch 24 DISJOINT record sets — the
                # opposite of the duplicated work this check looks for.
                # Counting them collapsed every shared platform hop (IHSN,
                # GLEIF, d-portal, UNDP) into a false duplicate.
                #
                # `{v}` specifically, and not the other expansion tokens: two
                # rows sharing a `{q}` SEARCH url really would answer the same
                # query twice, and that is still worth reporting.
                if "{v}" in u:
                    continue
                key = _endpoint_key(s.netloc, s.path, s.query)
                by_url.setdefault(key, set()).add(os.path.relpath(p, REPO))
    out = []
    for (host, path, q), files in sorted(by_url.items()):
        if len(files) < 2:
            continue
        # a URL that only ever appears in shared .inc helpers is one definition
        if all(f.endswith(".inc") for f in files):
            continue
        out.append("%s%s%s: fetched by %d files (%s)"
                   % (host, path, ("?" + q) if q else "", len(files),
                      ", ".join(sorted(files)[:3])))
    return out


_IDX_NAME    = re.compile(r"\bidx_[a-z0-9_]+")
_IDX_CREATE  = re.compile(r"CREATE\s+(?:UNIQUE\s+)?INDEX\s+(?:IF\s+NOT\s+EXISTS\s+)?"
                          r"(idx_[a-z0-9_]+)", re.I)


def check_phantom_index():
    """An index a header PROMISES must actually be created somewhere.

    21 headers name 57 different indexes, usually to explain why a query is
    fast ("this probe hits idx_entities_normkey, never a prefix scan"). That is
    durable, useful knowledge — but it is an assertion about state owned by a
    DIFFERENT file, so nothing stops schema.sql changing underneath it. A header
    that claims an index which no longer exists does not fail a build or a test;
    it just quietly misinforms the next person reasoning about a slow endpoint.

    Creation may legitimately live in schema.sql OR in a .c (several indexes are
    built at runtime by migrations that must run after an ensure_column). Both
    count. Matching must allow CREATE UNIQUE INDEX — omitting that is exactly
    how this check first reported three false phantoms.
    """
    created = set()
    for path in [os.path.join(REPO, "native", "core", "schema.sql")] + _tree_c_files():
        try:
            text = read(path)
        except OSError:
            continue
        created.update(m.group(1) for m in _IDX_CREATE.finditer(text))

    out = []
    hdrs = sorted(glob.glob(os.path.join(REPO, "native", "core", "*.h")) +
                  glob.glob(os.path.join(REPO, "native", "lib", "*.h")))
    for path in hdrs:
        text = read(path)
        lines = text.split("\n")
        for ln, line in enumerate(lines, 1):
            for name in set(_IDX_NAME.findall(line)):
                if name not in created:
                    out.append("%s:%d: header names `%s`, which no CREATE INDEX "
                               "anywhere creates" % (os.path.relpath(path, REPO), ln, name))
    return out


_PAGENUM_NAME = re.compile(
    r"^(?:.*\.)?(?:page|pagina|pagenum|pagenumber|page_number|pageno|page_no|"
    r"pageindex|page_index|pg|side|seite)"
    # JSON:API spells it `page[number]`, and a row writes that parameter
    # PERCENT-ENCODED because it sits in a URL: `page%5Bnumber%5D`. The `$`
    # after the name list rejected both, so this check — added for exactly this
    # family on 2026-10-05 — could not see 63 rows that shipped three days
    # later, every one of them declaring page_size on a page NUMBER. GLEIF
    # answered HTTP 400 to `page[number]=201` on its second request and stored
    # 200 of 13,419 entities; the sixteen US Treasury Fiscal Data rows asked
    # for page 501 and stored one page each. The spelling is a property of the
    # API, so the name list has to carry it rather than the suffix.
    r"(?:(?:%5B|\[)(?:number|no|num|index)(?:%5D|\]))?$", re.I)


def check_page_size_on_page_number():
    """An hp row must not declare `page_size` on a page-NUMBER parameter.

    hp_run treats `page_param` as an OFFSET whenever the row declares
    page_size (lib/hpengine.c, `offset_style`), so a page-number API is asked
    for pages 1, 1+N, 1+2N … and N-1 of every N pages are never fetched, with
    the run reported green. 83 shipped rows were in that state until
    2026-10-05: AP19_CN_SZSE_LISTED stored ~160 of 2,904 listings.

    Some APIs really do take a record offset in a parameter called `page`
    (MapRoulette: page=1 is the list shifted by ONE record). Such a row keeps
    its page_size and says so with a `page-offset-ok: <measurement>` marker
    inside the row."""
    out = []
    for path in source_files():            # _tree_c_files() omits collectors/**
        text = read(path)
        if "hp_source" not in text:
            continue
        for m in _HP_TBL_RE.finditer(text):
            block = _brace_block(text, m.end() - 1)
            if not block:
                continue
            for row in _hp_rows(block):
                pm = re.search(r"\.page_param\s*=", row)
                if not pm or not re.search(r"\.page_size\s*=\s*[1-9]", row):
                    continue
                param = _read_string_concat(row, pm.end()) or ""
                if not _PAGENUM_NAME.match(param) or "page-offset-ok" in row:
                    continue
                idm = re.search(r"\.id\s*=", row)
                sid = _read_string_concat(row, idm.end()) if idm else "?"
                ln = text.count("\n", 0, text.find(row)) + 1
                out.append("%s:%d: %s declares page_size on page-number param `%s` "
                           "-- the engine walks it as an offset and skips pages"
                           % (os.path.relpath(path, REPO), ln, sid, param))
    return out



def check_form_without_form_url():
    """An hp row that uses `{form…}` or `form_fields` must declare `form_url`.

    The engine expands {form} and {form:NAME} only from the page `form_url`
    names (lib/hpengine.h, 2026-12-21). Without it the tokens are not
    expanded at all, and the upstream is sent a body carrying a literal
    `{form:__VIEWSTATE}` — a search that cannot succeed, reported as the
    upstream's refusal. Caught here, before it ships."""
    out = []
    for path in source_files():
        text = read(path)
        if "hp_source" not in text or ("{form" not in text and "form_fields" not in text):
            continue
        for m in _HP_TBL_RE.finditer(text):
            block = _brace_block(text, m.end() - 1)
            if not block:
                continue
            for row in _hp_rows(block):
                uses = "{form}" in row or "{form:" in row or \
                    re.search(r"\.form_fields\s*=", row)
                if not uses or re.search(r"\.form_url\s*=", row):
                    continue
                idm = re.search(r"\.id\s*=", row)
                sid = _read_string_concat(row, idm.end()) if idm else "?"
                ln = text.count("\n", 0, text.find(row)) + 1
                out.append("%s:%d: %s uses {form…}/form_fields with no form_url "
                           "-- the tokens would be sent literally"
                           % (os.path.relpath(path, REPO), ln, sid))
    return out


def check_csv_delim_name():
    """An hp row's `csv_delim` must NAME something the engine knows.

    hp_run_csv resolves the named delimiters (comma, tab, pipe, semi, ws) and
    `lit:<token>`, and a SINGLE character is taken literally. Anything else is
    a word that names nothing, and the engine used to take its FIRST
    CHARACTER: 87 rows declared `csv_delim = "comma"` and split their files on
    the letter **c**. Japanese crime and accident CSVs contain no ASCII c, so
    every line became one field whose NAME was the whole header line — 20
    columns of offence, place, date and victim attributes collapsed into one
    unqueryable cell, with a correct record count on every run and no gate able
    to see it. The engine accepts `comma` now and reads an unknown word as the
    default; this check is what stops the next one shipping."""
    known = {"comma", ",", "tab", "\\t", "pipe", "semi", "ws"}
    out = []
    for path in source_files():
        text = read(path)
        if "hp_source" not in text:
            continue
        for m in _HP_TBL_RE.finditer(text):
            block = _brace_block(text, m.end() - 1)
            if not block:
                continue
            for row in _hp_rows(block):
                dm = re.search(r"\.csv_delim\s*=", row)
                if not dm:
                    continue
                val = _read_string_concat(row, dm.end())
                if val is None or val in known or val.startswith("lit:") \
                   or len(val) == 1:
                    continue
                idm = re.search(r"\.id\s*=", row)
                sid = _read_string_concat(row, idm.end()) if idm else "?"
                ln = text.count("\n", 0, text.find(row)) + 1
                out.append("%s:%d: %s declares csv_delim `%s`, which names "
                           "nothing -- known: comma, tab, pipe, semi, ws, "
                           "lit:<token>, or one literal character"
                           % (os.path.relpath(path, REPO), ln, sid, val))
    return out

def empty_when_findings(val):
    """Why an `empty_when` value (lib/hpengine.h) cannot be trusted, or [].

    The engine ignores an empty alternative and matches every other one as a
    substring of the whole body, so `a,,b` or a trailing comma is a typo, and
    an alternative under four characters ("No", "なし") is found in nearly
    every page — it would read a page that DID fail, or a wall, as the
    upstream's own "nothing matched" and silence its notice. A row on xlsx is
    never read (the engine skips that mode)."""
    out = []
    alts = [a.strip(" ") for a in val.split(",")]
    if any(not a for a in alts):
        out.append("an empty alternative (a stray comma)")
    short = [a for a in alts if a and len(a) < 4]
    if short:
        out.append("alternative(s) under 4 characters, found in nearly any "
                   "page: %s" % ", ".join(repr(a) for a in short))
    return out


def check_empty_when_shape():
    """An hp row's `empty_when` must be a list of specific phrases: see
    empty_when_findings(). Self-tested on fixtures before the tree is read."""
    fx = [("No results found,該当するデータはありません", 0), ("No results,", 1),
          ("なし", 1), ("該当なし", 0), ("a,,b", 2)]
    for i, (v, n) in enumerate(fx):
        if len(empty_when_findings(v)) != n:
            sys.stderr.write("lint-sources: empty-when fixture %d failed\n" % i)
            sys.exit(2)
    out = []
    for path in source_files():
        text = read(path)
        if "empty_when" not in text:
            continue
        for m in _HP_TBL_RE.finditer(text):
            block = _brace_block(text, m.end() - 1)
            if not block:
                continue
            for row in _hp_rows(block):
                em = re.search(r"\.empty_when\s*=", row)
                if not em:
                    continue
                val = _read_string_concat(row, em.end()) or ""
                why = empty_when_findings(val)
                if re.search(r"\.mode\s*=\s*HP_XLSX\b", row):
                    why.append("the row is HP_XLSX, which empty_when never reads")
                if not why:
                    continue
                idm = re.search(r"\.id\s*=", row)
                sid = _read_string_concat(row, idm.end()) if idm else "?"
                ln = text.count("\n", 0, text.find(row)) + 1
                out.append("%s:%d: %s empty_when `%s`: %s"
                           % (os.path.relpath(path, REPO), ln, sid, val,
                              "; ".join(why)))
    return out


_ETOK = re.compile(r"\{(?:q[a-zA-Z]?|Q|v|V)\}")


def _detail_is_same_endpoint(url, detail):
    """Is `detail` the same endpoint as `url`?

    Two shapes, and both were found in the tree rather than imagined:

      * token for token -- `/requests/{q}.json` against `/requests/{v}.json`
        (us-sf-311-open311-request-detail). One endpoint under two spellings
        of "the entity goes here";
      * the row's url carries an id FROZEN at authoring time where the detail
        url has its token -- `/office/19131243000197` against `/office/{v}`
        (br-cnpja-open-office, br-cnpjws-publica, no-brreg-underenhet-detail,
        us-brookline-311-open311-request-detail). The probe URL shipped as the
        row.

    The second shape has to be drawn narrowly, and the first attempt was not:
    comparing the last "/"-separated segment of the whole URL reported 110
    rows, and the first ones read were CKAN `package_search?rows=100` beside
    `package_show?id={v}` -- a correct detail hop, in a defect bucket, which
    is the one thing this repo's verdicts must not do. On a query URL the last
    "/"-segment is `package_search?rows=100`, and its `100` passed a "contains
    four digits" test for an identifier.

    So: the QUERY STRINGS must be identical (a detail that adds a filter is a
    different request, which is what CKAN, ANFR and every search-then-show
    pair do), the difference must be in the last PATH segment, and the url's
    own segment must be DIGIT-DENSE -- at least four digits and at least half
    the characters -- rather than merely containing digits. `/api/items`
    against `/api/{v}` stays unflagged; `24-1234.json`, `SR-138499.json`,
    `973861883` and `19131243000197` are all caught."""
    u, d = _ETOK.sub("{X}", url), _ETOK.sub("{X}", detail)
    if u == d:
        return True
    upath, _, uq = u.partition("?")
    dpath, _, dq = d.partition("?")
    if uq != dq or "/" not in upath or "/" not in dpath:
        return False
    uhead, ulast = upath.rsplit("/", 1)
    dhead, dlast = dpath.rsplit("/", 1)
    if uhead != dhead or "{X}" not in dlast or "{X}" in ulast:
        return False
    stem = ulast.rsplit(".", 1)[0] if "." in ulast else ulast
    digits = sum(c.isdigit() for c in stem)
    return (digits >= 4 and digits * 2 >= len(stem)
            and all(c.isalnum() or c in "-_" for c in stem))


_OP_PARAMS = {"act", "action", "mode", "method", "op", "cmd", "service",
              "request", "function", "fn"}


def _detail_is_query_filter(url, detail):
    """The OTHER self-hop shape: same host and path, and the detail selects the
    record out of that same collection with a query parameter carrying the
    token (`…/datastore_search?resource_id=R&filters={"_id":{v}}` beside
    `…/datastore_search?resource_id=R&limit=100`).

    It is a CANDIDATE shape, not a defect: of the rows measured on 2026-11-16
    (docs/detail-hop-measured-2026-11-16.tsv) 36 returned nothing the list
    record lacks and 33 DO add fields. So a row in this shape must carry a
    reading: `detail-self-hop-ok: <what the hop adds, and the date>`. The check
    was not widened until every candidate had one, because a gate must not put
    a row whose status is unknown in a defect bucket.

    An RPC-style API puts the OPERATION in the query (`act=webGetLines` beside
    `act=webGetRoutes`, `mode=search` beside `mode=event`,
    `action=query_plugins` beside `action=plugin_information`). That is two
    endpoints behind one path, not a collection filtered by its own id."""
    u, d = _ETOK.sub("{X}", url), _ETOK.sub("{X}", detail)
    upath, _, uq = u.partition("?")
    dpath, _, dq = d.partition("?")
    if not (upath.rstrip("/") == dpath.rstrip("/") and "{X}" in dq
            and "{X}" not in upath and "{X}" not in uq):
        return False

    def ops(q):
        out = {}
        for kv in q.split("&"):
            k, _, v = kv.partition("=")
            if k.lower() in _OP_PARAMS:
                out[k.lower()] = v
        return out
    uo, do = ops(uq), ops(dq)
    return not any(k in do and do[k] != v for k, v in uo.items())


_QFILTER_FIXTURES = [
    ("https://data.anfr.fr/d4c/api/records/1.0/search/?dataset=dd11&rows=1000",
     "https://data.anfr.fr/d4c/api/records/1.0/search/?dataset=dd11&q=sup_id%3A{v}&rows=1000",
     True),
    ("https://data.gov.au/data/api/action/datastore_search?resource_id=R&limit=100",
     "https://data.gov.au/data/api/action/datastore_search?resource_id=R&filters={\"_id\":{v}}",
     True),
    # a search beside a show: different path, the ordinary legitimate hop
    ("https://datos.magyp.gob.ar/api/3/action/package_search?rows=100",
     "https://datos.magyp.gob.ar/api/3/action/package_show?id={v}", False),
    # the token in the PATH is the other check's shape, not this one
    ("https://api.ocpf.us/filer/15021", "https://api.ocpf.us/filer/{v}", False),
    # the operation is a query parameter: two endpoints behind one path
    ("https://telematics.oasa.gr/api/?act=webGetLines",
     "https://telematics.oasa.gr/api/?act=webGetRoutes&p1={v}", False),
    ("https://api.wordpress.org/plugins/info/1.2/?action=query_plugins&request[per_page]=100",
     "https://api.wordpress.org/plugins/info/1.2/?action=plugin_information&request[slug]={v}",
     False),
    # same operation, a filter on the record's own id: still this shape
    ("https://example.test/api.php?mode=search&n=10",
     "https://example.test/api.php?mode=search&id={v}", True),
    # an entity pivot whose own url carries a token is not a list beside a hop
    ("https://example.test/api/search?q={q}",
     "https://example.test/api/search?id={v}", False),
]


# Every pair that decided the predicate's shape, both directions, checked on
# each run. The over-broad first version passed the four TRUE cases and also
# claimed the four FALSE ones -- 110 findings, CKAN `package_search` beside
# `package_show?id={v}` among them -- so a fixture set that only proves the
# TRUE cases would have passed it too.
_SELFHOP_FIXTURES = [
    # (url, detail_url, is_the_same_endpoint)
    # token for token: one endpoint, two spellings of "the entity goes here"
    ("https://mobile311.sfgov.org/open311/v2/requests/{q}.json",
     "https://mobile311.sfgov.org/open311/v2/requests/{v}.json", True),
    # the probe URL shipped as the row: a frozen id where the token belongs
    ("https://spot.brooklinema.gov/open311/v2/requests/SR-138499.json",
     "https://spot.brooklinema.gov/open311/v2/requests/{v}.json", True),
    ("https://api.ocpf.us/filer/15021", "https://api.ocpf.us/filer/{v}", True),
    ("https://www.supremecourt.gov/rss/cases/JSON/24-1234.json",
     "https://www.supremecourt.gov/rss/cases/JSON/{v}.json", True),
    # a frozen id with a query, where the query is carried identically
    ("https://api.ocpf.us/reports/reportList/15021?baseReportTypeId=2",
     "https://api.ocpf.us/reports/reportList/{v}?baseReportTypeId=2", True),
    # NOT the same endpoint: a search beside a show, which is what nearly every
    # legitimate detail hop in this tree looks like. The query strings differ.
    ("https://datos.magyp.gob.ar/api/3/action/package_search?rows=100&sort=id%20asc",
     "https://datos.magyp.gob.ar/api/3/action/package_show?id={v}", False),
    # NOT the same endpoint: same path, but the detail adds a filter
    ("https://data.anfr.fr/d4c/api/records/1.0/search/?dataset=dd11&rows=1000",
     "https://data.anfr.fr/d4c/api/records/1.0/search/?dataset=dd11&q=sup_id%3A{v}&rows=1000",
     False),
    # NOT the same endpoint: a real list path beside a real item path. This is
    # the case the digit-density test exists for -- `items` is not an id.
    ("https://example.test/api/items", "https://example.test/api/{v}", False),
    # NOT the same endpoint: a word that merely contains four digits
    ("https://example.test/api/report2024summary",
     "https://example.test/api/{v}", False),
    # NOT the same endpoint: the detail is one path level deeper
    ("https://example.test/api/case/24-1234",
     "https://example.test/api/case/{v}/docket", False),
]


def _selfhop_fixtures_ok():
    bad = []
    for url, detail, want in _SELFHOP_FIXTURES:
        got = _detail_is_same_endpoint(url, detail)
        if got != want:
            bad.append("  %s vs %s -> %s, expected %s"
                       % (url, detail, got, want))
    if bad:
        sys.stderr.write("detail-self-hop predicate no longer sees its own "
                         "cases:\n" + "\n".join(bad) + "\n")
        return False
    bad = ["  %s vs %s" % (u, d) for u, d, want in _QFILTER_FIXTURES
           if _detail_is_query_filter(u, d) != want]
    if bad:
        sys.stderr.write("detail-self-hop query-filter predicate no longer "
                         "sees its own cases:\n" + "\n".join(bad) + "\n")
        return False
    return True


def check_detail_self_hop():
    """A row's `detail_url` must not be the row's own `url`.

    hpengine's second hop exists to fetch the record behind a list hit. When
    the two URLs are one endpoint it re-fetches the response already in hand
    and writes every field a second time under `detail.*` -- a request per
    record, and on a paged row a `_detail_pending` stamp on everything past
    the budget, which says there is more behind the record when there is not.

    Measured 2026-10-25 on the row that started it
    (us-sf-311-open311-requests, whose hop is not a self-hop but was dead for
    the neighbouring reason: Open311 serves ONE representation of a service
    request, so /requests/<id>.json is its single-resource form). Asking the
    same question of the whole tree statically -- no requests at all -- found
    five rows whose detail_url IS their url. One of them, the SF single-case
    pivot, had a comment asserting the opposite: "it re-reads the same case
    under detail.* and is how the row returns the record rather than the
    summary", with `requests=2` for one record on its own run line.

    A row that really means it says so with a `detail-self-hop-ok: <reason>`
    marker inside the row, as `page-offset-ok` does one check over."""
    if not _selfhop_fixtures_ok():
        sys.exit(2)
    out = []
    for path in source_files():
        text = read(path)
        if "hp_source" not in text:
            continue
        for m in _HP_TBL_RE.finditer(text):
            block = _brace_block(text, m.end() - 1)
            if not block:
                continue
            for row in _hp_rows(block):
                dm = re.search(r"\.detail_url\s*=", row)
                if not dm or "detail-self-hop-ok" in row:
                    continue
                um = re.search(r"(?<![\w.])\.url\s*=", row)
                if not um:
                    continue
                url = _read_string_concat(row, um.end())
                detail = _read_string_concat(row, dm.end())
                if not url or not detail:
                    continue
                same = _detail_is_same_endpoint(url, detail)
                if not same and not _detail_is_query_filter(url, detail):
                    continue
                idm = re.search(r"\.id\s*=", row)
                sid = _read_string_concat(row, idm.end()) if idm else "?"
                ln = text.count("\n", 0, text.find(row)) + 1
                out.append("%s:%d: %s declares a detail_url that %s "
                           "(%s vs %s) -- %s"
                           % (os.path.relpath(path, REPO), ln, sid,
                              "is its own url" if same else
                              "filters its own collection",
                              url, detail,
                              "the second hop re-fetches the response already "
                              "in hand" if same else
                              "measure one list record against its hop and "
                              "either remove the hop or mark the row "
                              "detail-self-hop-ok: <what it adds>"))
    return out


# A credential gate: a log line saying the collector has no key, immediately
# followed by a bare `return 0`. The string literal is what identifies it --
# comments are stripped before the scan, so prose about gating cannot trip it.
_GATE_LOG = re.compile(
    r'fprintf\s*\(\s*stderr\s*,[^;]*?"[^"]*?gated[^"]*?'
    r'(?:\(\s*(?:no|needs)\s|:\s*no\s)[^"]*"', re.S)
_BARE_ZERO = re.compile(r"(?:^|[;{}])\s*return\s+0\s*;")

_GATE_FIXTURES = [
    # (source, expected finding count)
    # 1. the shape itself -- the 85 sites this check was written for.
    ('if (!k) { fprintf(stderr, "[x] gated (no X_KEY)\\n"); return 0; }', 1),
    # 2. the same shape spread over two lines, which is how most of them read.
    ('if (!k) {\n  fprintf(stderr, "[x] gated (no X_KEY)\\n");\n'
     '  return 0;\n}', 1),
    # 3. the fprintf's own arguments wrapped, as several of them are.
    ('if (!k) {\n  fprintf(stderr, "[x] gated (no X_KEY, paid tier) for %s\\n",\n'
     '          id);\n  return 0;\n}', 1),
    # 4. CONTROL: already converted -- the helper call is not a bare return,
    #    and the helper prints the same line from inside itself.
    ('if (!k) return jo_needs_credential(sink, "x", "X",\n'
     '                 (const char *[]){"X_KEY", NULL}, URL, "sign up");', 0),
    # 5. CONTROL: a gate that returns -1. Wrong for a credential (it opens an
    #    anomaly every tick) but it is NOT silent, so this check is not its
    #    judge.
    ('if (!k) { fprintf(stderr, "[x] gated (no X_KEY)\\n"); return -1; }', 0),
    # 6. CONTROL: the word "gated" about something else entirely. The tree is
    #    full of quarantine and rate-gate prose; only a key gate counts.
    ('if (q) { fprintf(stderr, "[x] gated by quarantine\\n"); return 0; }', 0),
    # 7. CONTROL: a marker means the author decided. Same escape hatch as
    #    page-offset-ok.
    ('if (!k) { /* gated-without-notice-ok: writes its own notice below */\n'
     '  fprintf(stderr, "[x] gated (no X_KEY)\\n"); return 0; }', 0),
    # 8. CONTROL -- and this one earned its place. The first version of
    #    _BARE_ZERO was a plain `return 0` search, which matched the `0` of a
    #    LATER statement in the same window, so a gate that returns a value
    #    was reported. The boundary class is what fixed it.
    ('if (!k) { fprintf(stderr, "[x] gated (no X_KEY)\\n");\n'
     '  return emitted_before_the_gate; }\nint z = 0;', 0),
]


def _gate_fixtures_ok():
    ok = True
    for i, (src, want) in enumerate(_GATE_FIXTURES, 1):
        got = len(_gate_findings("fixture.c", src, src))
        if got != want:
            sys.stderr.write("lint-sources: gated-without-notice fixture %d "
                             "expected %d finding(s), got %d\n"
                             % (i, want, got))
            ok = False
    return ok


def _gate_findings(path, text, raw):
    """The findings for one file. `text` is comment-stripped, `raw` is not --
    the marker is a comment, so it is looked for in `raw`."""
    out = []
    for m in _GATE_LOG.finditer(text):
        ln = text.count("\n", 0, m.start())
        # The statement can wrap; find its terminating `;` and look at what
        # comes next. A 3-line window is what the 85 measured sites need.
        end = text.find(";", m.end())
        if end < 0:
            continue
        after = "\n".join(text[end + 1:].split("\n")[:3])
        if not _BARE_ZERO.match(after.lstrip("\n")) and \
           not _BARE_ZERO.search(after.split("}")[0]):
            continue
        # The marker is read from the RAW text, within the gate's own lines.
        rawlines = raw.split("\n")
        window = "\n".join(rawlines[max(0, ln - 2):ln + 4])
        if "gated-without-notice-ok" in window:
            continue
        out.append("%s:%d: credential gate logs and returns 0 -- no "
                   "collector-status-notice is stored, so the database cannot "
                   "tell it from a source that ran and found nothing; use "
                   "jo_needs_credential() (collectors/sources/"
                   "_credential_notice.inc)"
                   % (path, ln + 1))
    return out


def check_gated_without_notice():
    """A credential gate must store the notice, not just log a line.

    `collectors/sources/_credential_notice.inc` opens by naming its own
    population: "Twelve credential-gated collectors each degraded to a bare
    fprintf(stderr, "... gated ..."); return 0;". It reached twelve. Measured
    2026-11-07, **85 sites across 74 files still carried that exact shape and
    not one of those files called the helper** -- the fifth time this tree has
    fixed something in one of N parallel copies (the uid guard in three record
    paths, the page ceiling in three places with two knobs, the refusal test
    in one of five hpengine mode drivers, hpengine's fetch-failure record
    without the scheduler's).

    They are the last wholly silent class, and the reason is one line:
    run_status() (core/scheduler.c) returns "ok" on its FIRST test, `if (rc >=
    0)`, and sched_disclose_fetch_failure needs `run_st != "ok" || rc < 0`. A
    gate returns 0, so both triggers are false and nothing is filed --
    `records=0 stored=0`, which is rule 1's invisible nothing. Of the 89
    source ids in those files, 37 appear in the 2026-10-25 registry sweep and
    **37 of 37 read EMITS_NOTHING**, never GATED: that verdict keys on the
    notice being stored, so these rows could not reach the bucket that exists
    for them.

    Unbaselined, because the population is zero after the conversion -- and
    its zero was CHECKED rather than trusted: against the pre-change tree this
    check reports 85 in 74 files.

    A gate whose author means it says so with a `gated-without-notice-ok:
    <reason>` marker, as `page-offset-ok` and `detail-self-hop-ok` do."""
    if not _gate_fixtures_ok():
        sys.exit(2)
    out = []
    for path in source_files():
        raw = read(path)
        if "gated" not in raw:
            continue
        out.extend(_gate_findings(os.path.relpath(path, REPO),
                                  strip_comments(raw), raw))
    return out


# ── use-after-delete ──────────────────────────────────────────────────────
_UAD_FUNC = re.compile(r"^[A-Za-z_].*\)\s*\{\s*$")
_UAD_NODE = re.compile(r"\bcJSON\s*\*\s*(\w+)\s*=\s*(?:cJSON_GetObjectItem(?:CaseSensitive)?"
                       r"|cJSON_GetArrayItem|jo_obj|jo_arr)\(\s*(\w+)\s*,")
_UAD_STR = re.compile(r"\bconst\s+char\s*\*\s*(\w+)\s*=\s*jo_sv\(\s*(\w+)\s*,")
_UAD_ALIAS = re.compile(r"\bconst\s+char\s*\*\s*(\w+)\s*=\s*(\w+)\s*\?\s*(\w+)\s*:")
_UAD_DEL = re.compile(r"\bcJSON_Delete\(\s*(\w+)\s*\)\s*;")


def _uad_findings(path, text):
    """`text` is comment-stripped. A `const char *` bound by jo_sv() points
    INTO the cJSON tree it was read from; a use of it on the lines after that
    tree's cJSON_Delete(), before the function returns, reads freed memory.
    Follows one level of the two indirections the six real sites used: a child
    node (`meta = cJSON_GetObjectItem(doc, …)`) and a string alias
    (`domain = ldh ? ldh : q`)."""
    out = []
    lines = text.split("\n")
    root_of, strs = {}, {}

    def root(n):
        seen = set()
        while n in root_of and n not in seen:
            seen.add(n)
            n = root_of[n]
        return n
    for i, ln in enumerate(lines):
        if _UAD_FUNC.match(ln):
            root_of, strs = {}, {}
        for m in _UAD_NODE.finditer(ln):
            root_of[m.group(1)] = m.group(2)
        for m in _UAD_STR.finditer(ln):
            strs[m.group(1)] = m.group(2)
        for m in _UAD_ALIAS.finditer(ln):
            if m.group(2) == m.group(3) and m.group(2) in strs:
                strs[m.group(1)] = strs[m.group(2)]
        d = _UAD_DEL.search(ln)
        if not d:
            continue
        dead = [v for v, node in strs.items() if root(node) == d.group(1)]
        if not dead:
            continue
        rest = [ln[d.end():]] + lines[i + 1:i + 7]
        for k, t in enumerate(rest):
            if k and re.match(r"^\}", t):
                break
            # a use AFTER the statement that leaves is not on this path
            leaves = re.search(r"\b(return|continue|break|goto)\b", t)
            if leaves and leaves.group(1) != "return":
                t = t[:leaves.start()]
            for v in dead:
                if re.search(r"\b%s\b(?!\s*=[^=])" % re.escape(v), t):
                    out.append("%s:%d: `%s` points into `%s`, used after "
                               "cJSON_Delete(%s)" % (path, i + 1 + k, v, d.group(1),
                                                     d.group(1)))
            # control leaves this path: what follows is another iteration or
            # another branch, where the name is bound again or never used
            if leaves:
                break
    return out


_UAD_FIXTURES = [
    # the three shapes the pivot sweep provoked, and the fixed order of each
    ("static int run(void) {\n  const char *code = jo_sv(doc, \"code\");\n"
     "  cJSON_Delete(doc);\n  fprintf(stderr, \"%s\", code ? code : \"?\");\n"
     "  return 0;\n}\n", 1),
    ("static int run(void) {\n  const cJSON *meta = cJSON_GetObjectItem(doc, \"m\");\n"
     "  const char *sid = jo_sv(meta, \"id\");\n  cJSON_Delete(doc);\n"
     "  fprintf(stderr, \"%s\", sid);\n  return 0;\n}\n", 1),
    ("static int run(void) {\n  const char *ldh = jo_sv(root, \"ldhName\");\n"
     "  const char *domain = ldh ? ldh : q;\n  free(pj);\n  cJSON_Delete(root);\n"
     "  fprintf(stderr, \"%s\", domain);\n  return 0;\n}\n", 1),
    ("static int run(void) {\n  const char *code = jo_sv(doc, \"code\");\n"
     "  fprintf(stderr, \"%s\", code);\n  cJSON_Delete(doc);\n  return 0;\n}\n", 0),
    # a loop that deletes and moves on re-binds the name on the next pass
    ("static int run(void) {\n  for (;;) {\n    const char *vs = jo_sv(doc, \"v\");\n"
     "    if (!vs) { cJSON_Delete(doc); continue; }\n    double v = strtod(vs, 0);\n"
     "    use(vs, v);\n  }\n  return 0;\n}\n", 0),
    # another tree's string, a count, and the next function are not findings
    ("static int run(void) {\n  const char *code = jo_sv(other, \"code\");\n"
     "  cJSON_Delete(doc);\n  fprintf(stderr, \"%s %d\", code, n);\n  return 0;\n}\n"
     "static int two(void) {\n  return use(code);\n}\n", 0),
]


def check_use_after_delete():
    """A string read out of a cJSON tree must not be used after the tree is
    deleted.

    `jo_sv(doc, "id")` returns a pointer INTO `doc`. Six collectors printed
    one in their closing log line, one statement after `cJSON_Delete(doc)`:
    a heap-use-after-free on every successful run, which a plain build never
    shows — the freed block usually still holds the bytes. Found 2026-12-04:
    three by the pivot sweep under ASan (RDAP_LOOKUP, NOAA_COOPS_WATER_LEVEL,
    VN_TAXCODE_LOOKUP), three more by this check written from them
    (aws-ip-ranges and gcp-ip-ranges, which are SCHEDULED — every run of
    each — and SOTA_SUMMIT), each then reproduced under ASan before it was
    fixed (docs/pivot-sweep-2026-12-04.md).

    Unbaselined: the population is zero after those fixes, and the zero was
    checked — against the pre-fix tree this reports six. It is a narrow
    reader, not an analyser: jo_sv() strings, one child-node hop, one alias,
    the six lines after the delete. What it cannot see, the sweep exists for."""
    ok = True
    for i, (src, want) in enumerate(_UAD_FIXTURES, 1):
        got = len(_uad_findings("fixture.c", src))
        if got != want:
            sys.stderr.write("lint-sources: use-after-delete fixture %d expected "
                             "%d finding(s), got %d\n" % (i, want, got))
            ok = False
    if not ok:
        sys.exit(2)
    out = []
    for path in source_files():
        raw = read(path)
        if "cJSON_Delete" not in raw or "jo_sv" not in raw:
            continue
        out.extend(_uad_findings(os.path.relpath(path, REPO), strip_comments(raw)))
    return out


def check_page_param_spelling():
    """An hp row's `page_param` must be spelt exactly as its URL spells it.

    hp_url_set_param REPLACES a parameter it finds by name and APPENDS one it
    does not. 8,282 Socrata rows (batches 66/67) wrote the offset as
    `%24offset=0` in the URL and declared `page_param = "$offset"`, so page 2
    asked for `...%24offset=0&$offset=100`, Socrata answered 400, and every row
    stored its first page only -- with a sweep braked at two pages reading OK."""
    from urllib.parse import unquote
    out = []
    for path in source_files():
        text = read(path)
        if "hp_source" not in text or ".page_param" not in text:
            continue
        for m in _HP_TBL_RE.finditer(text):
            block = _brace_block(text, m.end() - 1)
            if not block:
                continue
            for row in _hp_rows(block):
                pm = re.search(r"\.page_param\s*=", row)
                um = re.search(r"\.url\s*=", row)
                if not pm or not um:
                    continue
                param = _read_string_concat(row, pm.end()) or ""
                url = _read_string_concat(row, um.end()) or ""
                if "?" not in url or not param:
                    continue
                names = [kv.split("=", 1)[0]
                         for kv in url.split("?", 1)[1].split("#")[0].split("&")]
                if param in names:
                    continue
                if unquote(param) not in [unquote(n) for n in names]:
                    continue              # not bound in the URL at all: fine
                idm = re.search(r"\.id\s*=", row)
                sid = _read_string_concat(row, idm.end()) if idm else "?"
                ln = text.count("\n", 0, text.find(row)) + 1
                out.append("%s:%d: %s declares page_param `%s` but its url "
                           "spells that parameter differently -- the engine "
                           "appends a second copy and page 2 is refused"
                           % (os.path.relpath(path, REPO), ln, sid, param))
    return out


_BUSY_CALL = re.compile(r"\bsqlite3_busy_(?:timeout|handler)\s*\(|PRAGMA\s+busy_timeout", re.I)
# core/db.c owns the handler; core/loopdl.c installs the event loop's own,
# deliberately (it replaces the gate-aware one on that one connection).
_BUSY_OWNERS = ("core/db.c", "core/loopdl.c")
_BUSY_FIXTURES = [
    ('sqlite3_busy_timeout(h, 5);', 1),
    ('sqlite3_exec(h, "PRAGMA busy_timeout=30000;", 0, 0, 0);', 1),
    ('sqlite3_busy_handler(h, cb, 0);', 1),
    ('db_set_busy_ms(h, 30000);', 0),
    ('/* never PRAGMA busy_timeout */ db_busy_ms_get(h);', 0),
]


def _busy_findings(path, text):
    return ["%s:%d: busy handler touched outside core/db.c -- "
            "sqlite3_busy_timeout / PRAGMA busy_timeout REPLACE the gate-aware "
            "handler (db_set_busy_ms) and read 0 under it; use db_set_busy_ms "
            "and db_busy_ms_get" % (path, text[:m.start()].count("\n") + 1)
            for m in _BUSY_CALL.finditer(text)]


def check_busy_timeout_outside_db():
    """Only core/db.c may set a connection's busy limit.

    wal_checkpoint_pod saved `PRAGMA busy_timeout` (0 under db_gate_busy) and
    restored it with sqlite3_busy_timeout(h, 0), which cleared the handler on
    the maintenance worker's connection for good."""
    for i, (src, want) in enumerate(_BUSY_FIXTURES, 1):
        if len(_busy_findings("fixture.c", strip_comments(src))) != want:
            sys.stderr.write("lint-sources: busy-timeout fixture %d failed\n" % i)
            sys.exit(2)
    out = []
    for path in source_files():
        rel = os.path.relpath(path, NATIVE)
        if rel in _BUSY_OWNERS:
            continue
        out.extend(_busy_findings(os.path.relpath(path, REPO),
                                  strip_comments(read(path))))
    return out


_AGO_TOK = re.compile(r"\{ago:([^}\"]*)\}")
_AGO_OK = re.compile(r"[+-]?\d+[smhdw]?")
_AGO_FIXTURES = [
    ('"https://x/?since={ago:3600}"', 0),
    ('"https://x/?since={ago:7d}&u={ago:2w}"', 0),
    ('"https://x/?since={ago:7days}"', 1),
    ('"https://x/?since={ago:x}"', 1),
    ('"https://x/?a={ago:}&b={ago:5y}"', 2),
]


def _ago_findings(path, text):
    return ["%s:%d: `{ago:%s}` -- lib/datetok.c reads only a number with an "
            "optional s/m/h/d/w suffix; any other tail is left verbatim in the "
            "URL" % (path, text[:m.start()].count("\n") + 1, m.group(1))
            for m in _AGO_TOK.finditer(text)
            if not _AGO_OK.fullmatch(m.group(1))]


def check_ago_tail():
    """Every `{ago:…}` token is a number plus an optional s/m/h/d/w unit.

    The engine (lib/datetok.c datetok_ago) leaves any other tail verbatim so
    the typo shows in the logged URL, which means the upstream is asked with
    a literal `{ago:7days}`: caught here instead, before it ships."""
    for i, (src, want) in enumerate(_AGO_FIXTURES, 1):
        if len(_ago_findings("fixture.c", src)) != want:
            sys.stderr.write("lint-sources: ago-tail fixture %d failed\n" % i)
            sys.exit(2)
    out = []
    for path in source_files():
        out.extend(_ago_findings(os.path.relpath(path, REPO),
                                 strip_comments(read(path))))
    return out


CHECKS = [
    ("dup-id", check_dup_id),
    ("ago-tail", check_ago_tail),
    ("page-size-on-page-number", check_page_size_on_page_number),
    ("csv-delim-name", check_csv_delim_name),
    ("form-without-form-url", check_form_without_form_url),
    ("empty-when-shape", check_empty_when_shape),
    ("page-param-spelling", check_page_param_spelling),
    ("detail-self-hop", check_detail_self_hop),
    ("feed-format-twin", check_feed_format_twin),
    ("gated-without-notice", check_gated_without_notice),
    ("busy-timeout-outside-db", check_busy_timeout_outside_db),
    ("use-after-delete", check_use_after_delete),
    ("dup-endpoint", check_dup_endpoint),
    ("unresolved-id", check_unresolved_id),
    ("registry-orphan", check_registry_orphan),
    ("quarantine-empty", check_quarantine_empty),
    ("quarantine-empty-unclassified", check_quarantine_unclassified),
    ("snprintf-guard", check_snprintf_guard),
    ("rowid-unchecked", check_rowid_unchecked),
    ("geo-precision", check_geo_precision),
    ("phantom-index", check_phantom_index),
]
CHECK_NAMES = [n for n, _ in CHECKS]


# --------------------------------------------------------------------------
# Counting / driver
# --------------------------------------------------------------------------

def count_sources():
    """-> (total, direct, macro_expanded, unresolved)."""
    total = unresolved = 0
    direct = 0
    for path, (found, unres) in all_registrations().items():
        raw = strip_comments(read(path))
        # A REGISTER_SOURCE written literally in the file (not produced by a
        # macro body) is a "direct" registration; the rest came from expansion.
        literal = len(_REG_RE.findall(
            _DEFINE_RE.sub(lambda m: "", join_continuations(raw))))
        total += len(found)
        direct += min(literal, len(found))
        unresolved += len(unres)
    return total, direct, total - direct, unresolved


def load_baseline():
    if not os.path.exists(BASELINE_PATH):
        return {}
    try:
        with open(BASELINE_PATH, "r", encoding="utf-8") as fh:
            return json.load(fh).get("checks", {})
    except (OSError, ValueError):
        return {}


def _baseline_value(findings):
    """A scalar for a clean check, a per-file map for one with a real floor."""
    if not findings:
        return 0
    per = {}
    for f in findings:
        p = f.split(":", 1)[0]
        per[p] = per.get(p, 0) + 1
    return per


def write_baseline(results):
    total, direct, macro, unres = count_sources()
    doc = {
        "_comment": [
            "Known-bad counts for native/tools/lint_sources.py. CI fails only",
            "when a count goes UP, so the numbers can only ratchet down.",
            "Regenerate with: python3 native/tools/lint_sources.py --write-baseline",
            "Every count here is a defect that still needs fixing, not an",
            "approved exception.",
            "",
            "A check with a NONZERO floor is recorded PER FILE, not as one",
            "number. With a single total, a new offending file lands unnoticed",
            "whenever an unrelated file is fixed — the total stays flat and CI",
            "stays green. Per file, a new offender is a regression regardless.",
            "Checks sitting at 0 stay scalar; there is nothing to mask.",
        ],
        "registered_sources": {
            "total": total, "direct": direct, "macro_expanded": macro,
            "unresolved": unres,
        },
        "checks": {name: _baseline_value(f) for name, f in results},
    }
    with open(BASELINE_PATH, "w", encoding="utf-8") as fh:
        json.dump(doc, fh, indent=2, sort_keys=True, ensure_ascii=False)
        fh.write("\n")


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--count", action="store_true",
                    help="print the registered source count and exit")
    ap.add_argument("--list-ids", action="store_true",
                    help="print every registered source id and exit")
    ap.add_argument("--by-collector", action="store_true",
                    help="print registered source counts per .collector group")
    ap.add_argument("--check", action="append", metavar="NAME",
                    choices=CHECK_NAMES, help="run only this check (repeatable)")
    ap.add_argument("--verbose", action="store_true",
                    help="print every finding, not just the first 20 per check")
    ap.add_argument("--write-baseline", action="store_true",
                    help="record the current counts as the new baseline")
    args = ap.parse_args(argv)

    if not os.path.isdir(SRC_DIR):
        sys.stderr.write("lint_sources: no %s\n" % SRC_DIR)
        return 2

    if args.count:
        total, direct, macro, unres = count_sources()
        print("registered source_defs: %d  (%d direct + %d macro-expanded)"
              % (total, direct, macro))
        if unres:
            print("unresolved registrations (count is a lower bound): %d" % unres)
        return 0

    if args.list_ids:
        for path, (found, _) in sorted(all_registrations().items()):
            for sid, _sym, _coll in found:
                print(sid)
        return 0

    if args.by_collector:
        tally = {}
        for _path, (found, _) in all_registrations().items():
            for _sid, _sym, coll in found:
                key = coll or "(none)"
                tally[key] = tally.get(key, 0) + 1
        for coll, n in sorted(tally.items(), key=lambda kv: (-kv[1], kv[0])):
            print("%6d  %s" % (n, coll))
        print("%6d  TOTAL across %d collectors" % (sum(tally.values()), len(tally)))
        return 0

    selected = [(n, f) for n, f in CHECKS if not args.check or n in args.check]
    if len(selected) > 1:
        all_registrations()          # once, before the fork: the workers share it
    names = [n for n, _ in selected]
    results = list(zip(names, _parallel(_run_check, names)))

    if args.write_baseline:
        if args.check:
            sys.stderr.write("lint_sources: --write-baseline needs the full run\n")
            return 2
        write_baseline(results)
        print("wrote %s" % os.path.relpath(BASELINE_PATH, REPO))
        return 0

    baseline = load_baseline()
    failed = False
    for name, findings in results:
        base = baseline.get(name)
        n = len(findings)

        # PER-FILE for any check with a nonzero floor. A single global counter
        # lets a brand-new offending file land unnoticed whenever an unrelated
        # file is fixed — and geo-precision is the only check not at 0, so it is
        # the only one where that masking is possible. Comparing the set of
        # offending FILES makes a new offender a regression even when the total
        # falls. Checks at a 0 floor need none of this.
        if isinstance(base, dict):
            cur = {}
            for f in findings:
                cur[f.split(":", 1)[0]] = cur.get(f.split(":", 1)[0], 0) + 1
            worse = sorted(p for p, c in cur.items() if c > base.get(p, 0))
            if worse:
                print("%-18s %5d  REGRESSED in %d file(s) (per-file baseline)"
                      % (name, n, len(worse)))
                for p in worse[:20]:
                    print("    %s: %d (baseline %d)" % (p, cur[p], base.get(p, 0)))
                if len(worse) > 20:
                    print("    … %d more" % (len(worse) - 20))
                failed = True
            else:
                total_base = sum(base.values())
                print("%-18s %5d  %s" % (name, n,
                      "at per-file baseline" if n == total_base
                      else "improved (per-file baseline %d — run --write-baseline)"
                           % total_base))
            continue

        if base is None:
            status = "NEW"
            bad = n > 0
        elif n > base:
            status = "REGRESSED (baseline %d)" % base
            bad = True
        elif n < base:
            status = "improved (baseline %d — run --write-baseline)" % base
            bad = False
        else:
            status = "at baseline"
            bad = False
        failed = failed or bad
        print("%-18s %5d  %s" % (name, n, status))
        show = findings if args.verbose else findings[:20]
        for f in show:
            print("    %s" % f)
        if len(findings) > len(show):
            print("    … %d more (--verbose)" % (len(findings) - len(show)))

    total, direct, macro, unres = count_sources()
    print("\nregistered source_defs: %d  (%d direct + %d macro-expanded)"
          % (total, direct, macro))
    if failed:
        print("lint-sources: FAILED — a check went above its baseline")
        return 1
    print("lint-sources: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
