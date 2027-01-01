#!/usr/bin/env python3
"""Prove each row EMITS, not merely that its endpoint fetches.

This is the check the rest of the batch tooling does not do, and the difference
is not academic. `tools/probe_hp_batch.py` proves an endpoint answers and that
its body parses into records. It says nothing about whether the *engine* turns
those records into intel_items — and the engine drops a record that has neither
a resolvable title nor a resolvable id:

    lib/hpengine.c:633
    /* A record with neither a title nor an id is shape noise, not a finding. */
    if (!title) { if (!rkey) return; ... }

`hp_pick` falls back to a conventional key list ("name", "title", "id", "uid",
…). An upstream that names its fields differently matches none of them, so
every record is dropped and the run reports:

    [hp:CELESTRAK_GP_STARLINK] emitted 0 of 10926 available across 1 page(s)

Ten thousand records fetched, zero stored, exit code 0. That is precisely the
"looks alive and emits nothing" failure the no-fabrication rule exists to catch,
and it is invisible to a fetch-only probe. The fix is per-row: declare
`title_keys` and `id_keys` naming the fields the upstream actually uses.

The row's own probe URL supplies the pivot entity, recovered by diffing the URL
template against it, so entity-gated rows are exercised too rather than skipped.

SLOW IS NOT BROKEN. The timeout used to be a fixed 180 s with no flag, and a
run that hit it came back `TIMEOUT` — reported in the same list, at the same
weight, as `DROPS_EVERYTHING`. They want opposite responses: one is a row whose
identity or keys are wrong, the other is a bulk file that is simply large.
Batch 19 spent an afternoon on rows that only needed a bigger number. `SLOW`
is now its own verdict, it carries whatever partial `emitted N of M` the engine
had printed before the kill, and `--timeout` moves the line. A SLOW row is
UNMEASURED — it does not fail the run, because this tool did not establish
anything about it.

A RUN THAT MEASURED NOTHING DOES NOT PASS. This tool used to exit 0 unless it
saw DROPS_EVERYTHING, so a manifest whose every row came back UNREGISTERED (the
binary was stale, or the ids were typed wrong), UNPARSEABLE or NO_RUN_LINE
printed a tally and passed — "no row drops everything" because no row ran. Now:

  exit 1  any DROPS_EVERYTHING, UNREGISTERED, UNPARSEABLE or NO_RUN_LINE row,
          any UID-COLLISION (records emitted, fewer stored: rule 4b), any
          malformed manifest line, or a run in which NO row was measured
  exit 0  otherwise

HTTP_<code> and TRANSPORT_FAIL are the UPSTREAM's answer, not a verdict on the
row's keys, so they are listed in a section of their own rather than mixed into
the tally — a dead endpoint is probe_hp_batch.py's finding to make. SLOW,
SIZE_CAPPED, NEEDS_KEY, NEEDS_ENTITY, ENTITY_SHAPE and NO_ENTITY_RECOVERED are
unmeasured, and say so.

THERE ARE TWO KILL LINES AND THEY WANT OPPOSITE KNOBS. SLOW is the clock
(`--timeout`); SIZE_CAPPED is `--file-limit`, the ceiling on any file a run
writes, which this tool had none of until 2026-11-12 although its registry-wide
twin has had one since a single row filled a 14 GB WAL and wedged the machine.
Without a verdict of its own such a kill read as NO_RUN_LINE, which is FATAL
and blames the batch for a limit this tool imposed. Measured on the 2026-11-12
SLOW re-read: 54 of 73 SLOW verdicts in the twin were the file ceiling, one of
them having stored 210,340 records in 37.8 SECONDS, so the clock was never what
stopped them.

EVERY RUN GETS ITS OWN SCRATCH DATABASE. Runs used to inherit JO_DB, and with
it unset the binary wrote every audited row into the developer's live
data/japanmap.db. Each run now gets a fresh copy of one warm template DB
(schema applied, migrations run, sources seeded) in a private temp dir that is
removed afterwards — the same arrangement as tools/audit_registry_emit.py.

Usage:
  audit_batch_emit.py MANIFEST... --bin PATH_TO_japanosint [--only ID,ID]
                                  [--jobs N] [--timeout S] [--out results.tsv]
                                  [--workdir DIR]
"""
import argparse
import io
import signal
import os
import re
import urllib.parse
import shutil
import sqlite3
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from manifest import COLS, iter_lines, opt, parse_opts                       # noqa: E402
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jo_registry import unlink_db, warm_template  # noqa: E402  (one registry/binary helper, OPS-13)
import jo_ulimit                                            # noqa: E402

# Every entity token hp_uses_entity() recognises starts "{q" EXCEPT the raw
# POST form "{Q}" -- see lib/hpengine.c. Without it, entity_of() cannot find
# the token on a row whose only entity reference is {Q}, so this tool invokes
# `--run <id>` with no entity at all and the row comes back NO_ENTITY_RECOVERED
# (unmeasured, not a false pass) instead of actually being exercised.
# {quarter} starts "{q" too and is a DATE token (lib/datetok.c), not the
# entity: hp_uses_entity() skips it, so this must as well.
TOKEN = re.compile(r"\{q(?!uarter\})[a-zA-Z]*\}|\{Q\}")


def self_test():
    """{quarter} is not an entity token; {q}, {qd} and {Q} are."""
    cases = (("https://e.example/{date:%Y}/QTR{quarter}/i.json", False),
             ("https://e.example/?q={q}", True),
             ("https://e.example/{date:%Y}/QTR{quarter}/?q={qd}", True),
             ("https://e.example/post", False))
    bad = [u for u, want in cases if bool(TOKEN.search(u)) != want]
    probe = {"url": "https://e.example/QTR{quarter}/?q={q}&x=1",
             "probe": "https://e.example/QTR{quarter}/?q=tokyo&x=1", "opts": ""}
    if entity_of(probe) != "tokyo":
        bad.append("entity_of across {quarter}: %r" % entity_of(probe))
    for b in bad:
        print("audit_batch_emit SELF-TEST FAIL  %s" % b)
    return not bad
EMITTED = re.compile(r"\[hp:([^\]]+)\] emitted (\d+) of (\d+) available")

# When the engine prints no `emitted` line it has still said WHY, and the first
# version of this tool threw that away: 84 rows of batch 19 came back as one
# opaque NO_RUN_LINE covering at least four unrelated situations — a 404, an
# entity pivot invoked with no entity, a body that would not parse, and a source
# that is simply empty right now (the CVE delta feed's `new` array legitimately
# holds 0 entries between publications). Only two of those are defects, and a
# verdict that cannot tell them apart sends you to read 84 rows by hand.
#
# Ordered: the first pattern that matches wins, most specific first.
REASONS = [
    (re.compile(r"\[hp:[^\]]+\] status=(\d+)"),                 "HTTP_%s"),
    (re.compile(r"\[hp:[^\]]+\] transport failure"),            "TRANSPORT_FAIL"),
    (re.compile(r"\[hp:[^\]]+\] non-JSON body"),                "UNPARSEABLE"),
    # `non-XML body` matches a line the engine has never printed — kept because
    # removing a pattern is not free and it costs nothing, but it is worth
    # knowing it has never fired. The line the XML, CSV, NDJSON and HTML
    # drivers DO print, since 2026-11-03, is the one below: ONE phrase for all
    # five, so a sixth driver cannot arrive undisclosed here (the same mistake
    # this very pattern represents, from the gate's side).
    (re.compile(r"\[hp:[^\]]+\] non-XML body"),                 "UNPARSEABLE"),
    (re.compile(r"\[hp:[^\]]+\] unreadable body:"),             "UNPARSEABLE"),
    (re.compile(r"\[hp:[^\]]+\] entity shape mismatch"),        "ENTITY_SHAPE"),
    (re.compile(r"\[hp:[^\]]+\] scheduled run but the row needs an entity"),
                                                                "NEEDS_ENTITY"),
    (re.compile(r"\[hp:[^\]]+\] entity yields no value"),        "NEEDS_ENTITY"),
    (re.compile(r"\[hp:[^\]]+\] missing key"),                   "NEEDS_KEY"),
]
# `[sched] <id> run rc=0 records=0 0ms` with no [hp:] line at all: the engine
# returned before making a request. For an on-demand pivot that is rule 3 doing
# its job, and it means THIS TOOL failed to recover an entity, not that the row
# is broken.
SCHED_ZERO = re.compile(r"\[sched\] \S+ run rc=(-?\d+) records=(\d+) (\d+)ms")

# Verdicts that carry a real emitted/available reading.
MEASURED = ("OK", "PARTIAL", "DROPS_EVERYTHING", "NO_RECORDS", "EMPTY_UPSTREAM")
# Verdicts that mean the row never ran as a record source at all.
FATAL_UNRUN = {
    "UNREGISTERED": "the binary does not know this id (stale binary, or the "
                    "row was never generated)",
    "UNPARSEABLE":  "the engine could not parse the body in the row's mode",
    "NO_RUN_LINE":  "the process printed no run line — it died, or the row "
                    "never reached hp_run",
}


def rows(paths):
    """-> (rows, malformed). Malformed lines used to be skipped in silence,
    which made "no DROPS_EVERYTHING" cover rows this tool never ran."""
    out, bad = [], []
    for p in paths:
        for lno, raw, kind, r in iter_lines(p):
            if kind == "row":
                # Stripped exactly as manifest.load() strips them (rule 4c: two
                # readers of one manifest read it the same way). iter_lines()
                # hands back the raw cells, so an id written `FOO ` was run as
                # "FOO " -- an id the binary does not know, reported
                # UNREGISTERED and blamed on the batch -- and padding on only
                # one of url/probe defeats entity_of()'s prefix match.
                out.append(dict((k, v.strip()) for k, v in r.items()))
            elif kind == "bad":
                bad.append(("%s:%d" % (os.path.basename(p), lno),
                            raw.count("|") + 1))
    return out, bad


# What a pivot whose entity token lives ONLY in its POST body is run with. The
# manifest's `probe` column is a URL, so it cannot carry the author's entity
# for such a row; tools/probe_hp_batch.py fills the body's tokens with this
# same fixed term (its PROBE_ENTITY), and the two gates must ask the same
# question. Kept as a literal rather than imported: importing the probe pulls
# in its network stack for one string.
BODY_PROBE_ENTITY = "tokyo"


def entity_of(r):
    """Recover the pivot entity by diffing the URL template against the probe.

    The template and the probe differ only where the token was substituted, so
    the common prefix and suffix bracket the entity exactly.

    A POST pivot can carry its token in `post_body` and nowhere in the URL.
    This used to look at the URL alone, so such a row was run with NO entity,
    the engine returned at once ("scheduled run but the row needs an entity")
    and it was reported NEEDS_ENTITY / NO_ENTITY_RECOVERED -- a verdict about a
    row that was never asked anything. It gets BODY_PROBE_ENTITY now.
    """
    url, probe = r["url"], r["probe"]
    # A row that states its entity is believed: a two-token URL ({qlat} and
    # {qlon}) cannot be recovered by diffing, which finds the first token only.
    if opt(r, "probe_entity", ""):
        return opt(r, "probe_entity", "")
    m = TOKEN.search(url)
    if not m:
        # A POST pivot carries its token in the BODY and its probe URL is the
        # bare endpoint, so there is nothing to diff. A row that states its
        # entity (`probe_entity`, gen_hp_batch.py DOC_OPTS) is asked that;
        # otherwise BODY_PROBE_ENTITY.
        if TOKEN.search(opt(r, "post_body", "") or ""):
            return BODY_PROBE_ENTITY
        return None
    pre, suf = url[:m.start()], url[m.end():]
    # the suffix may itself contain further tokens; cut at the next one
    m2 = TOKEN.search(suf)
    if m2:
        suf = suf[:m2.start()]
    # ...and at any other runtime token ({offset}, {size}, {page}, {date}):
    # the probe holds its value, not its name, so a suffix that still carried
    # `{offset}` was never found and the whole tail became the "entity"
    # (batch 95: 93 CKAN datastore_search_sql rows read HTTP 409, asked for
    # `Crete%' ORDER BY "_id" LIMIT 1000 OFFSET 0`).
    if "{" in suf:
        suf = suf[:suf.index("{")]
    if not probe.startswith(pre):
        return None
    rest = probe[len(pre):]
    if suf:
        i = rest.find(suf)
        if i >= 0:
            rest = rest[:i]
    # The probe holds the entity as it appears ON THE WIRE. Every token but the
    # raw {Q} is URL-encoded by the engine (lib/hpengine.h), so handing the
    # wire form to `--run` encoded it a second time: batch 93 measured 13
    # pivots EMPTY_UPSTREAM or UNPARSEABLE with entities like %E3%82%BD... that
    # emitted 13 to 5,206 records each when run with the decoded entity
    # (ソニー, 黃國昌, "secours populaire"), 2026-12-14; batch 95 measured 33
    # MediaWiki rows NO_RUN_LINE (an error document) and the MLIT
    # negative-information and address pivots NO_RECORDS / EMPTY_UPSTREAM that
    # answer records for the decoded entity. A recovered entity with no `%` is
    # unchanged by the decode.
    if rest and m.group(0) != "{Q}":
        rest = urllib.parse.unquote(rest)
    return rest or None


def partial_of(blob):
    """The last `emitted N of M` the engine managed to print. On a killed run
    this is the whole difference between "slow" and "drops everything": a row
    that had emitted 40,000 of 900,000 when the axe fell is working."""
    last = None
    for m in EMITTED.finditer(blob or ""):
        last = m
    return (int(last.group(2)), int(last.group(3))) if last else (0, 0)


def _run_one(args):
    binpath, r, timeout, tmpl, workdir, slot, file_limit_kb = args
    ent = entity_of(r)
    cmd = [binpath, "--run", r["id"]] + ([ent] if ent else [])
    # A FILE-SIZE ceiling, which this tool had none of until 2026-11-12 while
    # its registry-wide twin has had one since the day a single row filled a
    # 14 GB SQLite WAL in two minutes and wedged the machine. Same binary, same
    # kind of row, no protection — and the 2026-11-12 SLOW re-read measured the
    # exposure rather than supposing it: `ua-police-stolen-phones` passes 1 GB
    # in 107 seconds, and 54 rows of that re-read pass it at all. Imposed with
    # `ulimit` in a shell that then `exec`s the binary, NOT preexec_fn, which is
    # documented as unsafe in a thread pool and this is one; `exec` replaces the
    # shell, so the pid subprocess waits on and kills at --timeout is the binary.
    if file_limit_kb and os.path.exists("/bin/sh"):
        sh = 'ulimit -f %d; exec "$0" --run "$1"%s' % (
            file_limit_kb, ' "$2"' if ent else "")
        cmd = ["/bin/sh", "-c", sh, binpath, r["id"]] + ([ent] if ent else [])
    # The slot is the row's index, never index % jobs: the pool does not hand
    # work out in queue order, and two runs sharing a file corrupt both.
    db = os.path.join(workdir, "r%d.db" % slot)
    unlink_db(db)
    shutil.copyfile(tmpl, db)
    try:
        # JO_SHAPE_NOTICES=0: a collector-shape-notice is itself one emitted
        # record; a row that stored only its own notice must still read as 0.
        env = dict(os.environ, JO_SHAPE_NOTICES="0", JO_DB=db,
                   JO_FTS_REBUILD="0")
        p = subprocess.run(cmd, capture_output=True, text=True, env=env,
                           timeout=timeout, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired as e:
        # Keep whatever it printed before the kill. TimeoutExpired carries the
        # output captured so far; it is bytes or str depending on how the pipe
        # was drained, so normalise both.
        def s(x):
            return x.decode("utf-8", "replace") if isinstance(x, bytes) else (x or "")
        em, av = partial_of(s(e.stdout) + s(e.stderr))
        return (r["id"], "SLOW", em, av, ent or ""), s(e.stdout) + s(e.stderr)
    finally:
        unlink_db(db)
    blob = (p.stdout or "") + (p.stderr or "")
    if p.returncode == -int(signal.SIGXFSZ):
        # OUR ceiling, not the row's defect. This tool reads no database, so
        # with no verdict of its own such a run would fall through to
        # NO_RUN_LINE — which is FATAL and means "the process died before the
        # run returned (a defect in the batch, or in the binary it was pointed
        # at)". That sentence is false for a row killed by a limit this tool
        # set, and charging our ceiling to the batch is exactly the mistake
        # this pass is about. Unmeasured, named by cause, and not fatal; the
        # partial counts the engine printed before the kill are kept.
        em, av = partial_of(blob)
        return (r["id"], "SIZE_CAPPED", em, av, ent or ""), blob
    if "unknown source" in blob:
        return (r["id"], "UNREGISTERED", 0, 0, ent or ""), blob
    m = EMITTED.search(blob)
    if not m:
        for pat, label in REASONS:
            hit = pat.search(blob)
            if hit:
                return (r["id"],
                        label % hit.group(1) if "%s" in label else label,
                        0, 0, ent or ""), blob
        s = SCHED_ZERO.search(blob)
        if s and s.group(2) == "0":
            # No [hp:] line at all. Either the engine never fetched (0ms — an
            # on-demand pivot with no entity, so the tool is at fault), or it
            # fetched and the upstream had nothing (the emitted line is
            # suppressed when both counts are zero), which is an honest empty.
            if s.group(3) == "0":
                return (r["id"], "NO_ENTITY_RECOVERED", 0, 0, ent or ""), blob
            return (r["id"], "EMPTY_UPSTREAM", 0, 0, ent or ""), blob
        return (r["id"], "NO_RUN_LINE", 0, 0, ent or ""), blob
    emitted, avail = int(m.group(2)), int(m.group(3))
    if avail == 0:
        verdict = "NO_RECORDS"          # fetched nothing this run
    elif emitted == 0:
        verdict = "DROPS_EVERYTHING"    # the defect this tool exists for
    elif emitted < avail:
        verdict = "PARTIAL"
    else:
        verdict = "OK"
    return (r["id"], verdict, emitted, avail, ent or ""), blob


# Rule 4b: `records=` counts emit() calls, `stored=` the distinct uids they
# left. The run line carries both and flags UID-COLLISION; this tool used to
# read only the `emitted N of M` line, so a row whose identity collapsed its
# records read OK. Appended as two trailing columns (stored, uid_collision),
# -1 / 0 when the process printed no run line.
STORED = re.compile(r"\[sched\] \S+ run rc=-?\d+ records=-?\d+ \d+ms stored=>?=?(\d+)")


def run_one(args):
    res, blob = _run_one(args)
    m = STORED.search(blob or "")
    return res + (int(m.group(1)) if m else -1,
                  1 if "UID-COLLISION" in (blob or "") else 0)


def exit_status(res, malformed, missing):
    """The process exit for these result tuples. A UID-COLLISION used to be
    printed and then ignored here, so a row that emitted 1,000 records and
    stored 1 passed."""
    bad = any(x[1] == "DROPS_EVERYTHING" or x[1] in FATAL_UNRUN or x[6]
              for x in res)
    measured = any(x[1] in MEASURED for x in res)
    return 1 if (bad or malformed or missing or not measured) else 0


def self_test_rows():
    """entity_of() and rows(), no binary and no network. -> 0 ok, 1 broken.

    The two marked NEW were confirmed to fail against the code before them:
    a body-only pivot got no entity, and rows() returned unstripped cells."""
    def row(url, probe, opts=""):
        r = dict((c, "x") for c in COLS)
        r.update(id="T_ROW", url=url, probe=probe, opts=opts)
        return r
    bad = 0

    def check(name, got, want):
        nonlocal bad
        ok = got == want
        bad += 0 if ok else 1
        sys.stderr.write("%s  %-34s -> %r%s\n" % ("ok  " if ok else "FAIL",
                         name, got, "" if ok else " (want %r)" % (want,)))

    check("token in the url",
          entity_of(row("https://h/s?q={q}&n=5", "https://h/s?q=toyota&n=5")),
          "toyota")
    check("token only in post_body",                                  # NEW
          entity_of(row("https://h/api/search", "https://h/api/search",
                        'interval=0;post_body={"query":"{q}","limit":50}')),
          BODY_PROBE_ENTITY)
    check("url token wins over a body token",
          entity_of(row("https://h/{q}/x", "https://h/sony/x",
                        'post_body={"k":"{qd}"}')), "sony")
    check("post_body without a token (control)",
          entity_of(row("https://h/api/list", "https://h/api/list",
                        'interval=900;post_body={"limit":100}')), None)
    check("no token anywhere (control)",
          entity_of(row("https://h/bulk.csv", "https://h/bulk.csv")), None)
    check("the suffix stops at a non-entity runtime token",
          entity_of(row("https://h/s?sql=A%27{qsql}%27%20OFFSET%20{offset}",
                        "https://h/s?sql=A%27Crete%27%20OFFSET%200")), "Crete")
    check("a percent-encoded probe entity is decoded",
          entity_of(row("https://h/s?u={q}&n=5",
                        "https://h/s?u=Mighty%20Wire&n=5")), "Mighty Wire")
    check("a UTF-8 percent-encoded probe entity is decoded",
          entity_of(row("https://h/s?u={q}", "https://h/s?u=%E7%94%B0%E4%B8%AD")),
          "\u7530\u4e2d")

    good = ("a", "OK", 5, 5, "", 5, 0)
    check("exit: all stored", exit_status([good], [], []), 0)
    check("exit: 1,000 emitted, 1 stored",                            # NEW
          exit_status([good, ("b", "OK", 1000, 1000, "", 1, 1)], [], []), 1)
    check("exit: nothing measured",
          exit_status([("c", "SLOW", 0, 0, "", -1, 0)], [], []), 1)

    d = tempfile.mkdtemp(prefix="jo-batch-selftest-")
    try:
        p = os.path.join(d, "m.txt")
        cells = ["x"] * len(COLS)
        cells[COLS.index("id")] = " T_PAD "
        cells[COLS.index("url")] = " https://h/s?q={q} "
        cells[COLS.index("probe")] = " https://h/s?q=nissan "
        cells[COLS.index("opts")] = " interval=0 "
        with io.open(p, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("# comment\n" + "|".join(cells) + "\n" + "a|b|c\n")
        got, malformed = rows([p])
        check("rows(): one row, one malformed", (len(got), len(malformed)),
              (1, 1))
        check("rows(): id stripped", got[0]["id"] if got else None,   # NEW
              "T_PAD")
        check("rows(): padded url still yields entity",
              entity_of(got[0]) if got else None, "nissan")
    finally:
        shutil.rmtree(d, ignore_errors=True)
    sys.stderr.write("self-test: %s\n" % ("%d FAILURES" % bad if bad else "ok"))
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv[1:]:
        ok = self_test() and self_test_rows() == 0
        print("audit_batch_emit fixtures: %s" % ("all pass" if ok else "FAILED"))
        return 0 if ok else 1
    ap = argparse.ArgumentParser()
    ap.add_argument("manifests", nargs="+")
    ap.add_argument("--bin", required=True)
    ap.add_argument("--only")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--file-limit", type=int, default=1024,
                    help="MB ceiling on any file a run writes, so one large row "
                         "cannot fill the disk with a scratch WAL (1024; 0 "
                         "disables). A row that legitimately stores more is "
                         "reported SIZE_CAPPED, which is unmeasured and not a "
                         "failure")
    ap.add_argument("--timeout", type=int, default=180,
                    help="seconds before a run is killed and called SLOW "
                         "(180). SLOW is unmeasured, not failed — raise this "
                         "and re-run the SLOW rows to measure them.")
    ap.add_argument("--out")
    ap.add_argument("--workdir",
                    help="parent directory for the per-run scratch databases "
                         "(default: the system temp dir)")
    a = ap.parse_args()

    rs, malformed = rows(a.manifests)
    for at, nf in malformed:
        print("%s MALFORMED %d fields, want %d — NOT CHECKED"
              % (at, nf, len(COLS)))
    missing = set()
    if a.only:
        want = set(x.strip() for x in a.only.split(",") if x.strip())
        rs = [r for r in rs if r["id"] in want]
        missing = want - set(r["id"] for r in rs)
        for m in sorted(missing):
            print("%s NOT IN ANY MANIFEST — NOT CHECKED" % m)
    sys.stderr.write("running %d rows through the engine, timeout=%ds\n"
                     % (len(rs), a.timeout))

    a.bin = os.path.abspath(a.bin)
    if not os.access(a.bin, os.X_OK):
        raise SystemExit("not executable: %s" % a.bin)
    workdir = tempfile.mkdtemp(prefix="jo_batch_emit.", dir=a.workdir)
    try:
        tmpl = warm_template(a.bin, os.path.join(workdir, "warm.db"))
        with ThreadPoolExecutor(max_workers=a.jobs) as ex:
            res = list(ex.map(run_one, [(a.bin, r, a.timeout, tmpl, workdir, i,
                                         jo_ulimit.file_limit_blocks(
                                             a.file_limit))
                                        for i, r in enumerate(rs)]))
    finally:
        shutil.rmtree(workdir, ignore_errors=True)

    if a.out:
        with io.open(a.out, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("id\tverdict\temitted\tavailable\tentity\tstored\tuid_collision\n")
            for x in res:
                fh.write("%s\t%s\t%d\t%d\t%s\t%d\t%d\n" % x)

    tally = {}
    for x in res:
        tally[x[1]] = tally.get(x[1], 0) + 1
    total_emitted = sum(x[2] for x in res)
    print("\n%s" % "  ".join("%s=%d" % kv for kv in sorted(tally.items())))
    print("records emitted across the run: %s" % f"{total_emitted:,}")
    bad = [x for x in res if x[1] == "DROPS_EVERYTHING"]
    if bad:
        print("\nfetched records but emitted none — needs title_keys/id_keys:")
        for x in sorted(bad, key=lambda y: -y[3])[:40]:
            print("  %-34s %7d available" % (x[0], x[3]))
    coll = [x for x in res if x[6]]
    if coll:
        print("\nUID-COLLISION — emitted records collapsed onto fewer stored "
              "uids (rule 4b; identity or walk):")
        for x in sorted(coll, key=lambda y: y[5] - y[2]):
            print("  %-34s emitted %d stored %d" % (x[0], x[2], x[5]))
    slow = [x for x in res if x[1] == "SLOW"]
    if slow:
        print("\nUNMEASURED — killed at --timeout %ds, NOT judged (re-run "
              "these with a larger --timeout):" % a.timeout)
        for x in sorted(slow, key=lambda y: -y[2]):
            print("  %-34s %s" % (x[0], "reached emitted %d of %d" % (x[2], x[3])
                                  if x[3] else "printed no progress at all"))
    big = [x for x in res if x[1] == "SIZE_CAPPED"]
    if big:
        # Apart from SLOW because the remedy is a different knob: a reader
        # handed these under SLOW raises --timeout and measures nothing.
        print("\nUNMEASURED — killed at --file-limit %dMB, NOT judged. This is "
              "a SIZE and not a duration, so raise --file-limit (and have the "
              "disk for it), not --timeout:" % a.file_limit)
        for x in sorted(big, key=lambda y: -y[2]):
            print("  %-34s %s" % (x[0], "reached emitted %d of %d" % (x[2], x[3])
                                  if x[3] else "printed no progress at all"))
    upstream = [x for x in res if x[1].startswith("HTTP_")
                or x[1] == "TRANSPORT_FAIL"]
    if upstream:
        print("\nUPSTREAM ERROR — the endpoint did not answer, so this row's "
              "keys were NOT measured (probe_hp_batch.py's finding to make):")
        for x in sorted(upstream, key=lambda y: (y[1], y[0])):
            print("  %-34s %s" % (x[0], x[1]))
    # Rows this tool could not even run. Each is a defect in the batch (or in
    # the binary it was pointed at), never a pass.
    broken = [x for x in res if x[1] in FATAL_UNRUN]
    if broken:
        print("\nNOT RUN — fails the audit:")
        for x in sorted(broken, key=lambda y: (y[1], y[0])):
            print("  %-34s %s  %s" % (x[0], x[1], FATAL_UNRUN[x[1]]))
    measured = [x for x in res if x[1] in MEASURED]
    if malformed:
        print("\nNOT CHECKED: %d malformed manifest line(s)." % len(malformed))
    if not measured:
        print("\nNOTHING WAS MEASURED: %d row(s) ran and none produced an "
              "emitted/available reading. That is not a pass." % len(res))
    if missing:
        print("\nNOT CHECKED: %d --only id(s) named no manifest row." % len(missing))
    return exit_status(res, malformed, missing)


if __name__ == "__main__":
    sys.exit(main())
