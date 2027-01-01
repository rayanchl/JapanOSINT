#!/usr/bin/env python3
"""Run REGISTERED sources through the real binary and read back what they left.

WHY THIS EXISTS, and why `audit_batch_emit.py` was not enough.

House rule 4 ("fetching is not emitting") has been enforced since batch 18 — by
`tools/audit_batch_emit.py`, which reads rows out of a `docs/candidate-sources-
batch<N>.*.txt` manifest. That is the whole problem: the generated `vsrc*` fleet
in `collectors/feed/generated/` has NO manifest of that shape. It was verified
by fetch-probe alone, and rule 4 was never applied to it. When a sweep finally
ran the scheduled registry through the binary, **260 of 1,197 sources emitted
zero records** — every one of them registered, scheduled, appearing in
/api/status, and producing nothing on every run, forever.

This tool takes its source list from the BINARY (`--list-sources`), not from a
manifest, so nothing registered can hide from it.

It also measures the second number, house rule 4b's:

    emitted  the scheduler's own `records=N` — one per sink->emit() call
    stored   the DISTINCT rows those calls left behind

`records=N` alone cannot see a source whose records key onto each other in the
sink's uid: ECDC_RESPIRATORY called emit 12,648 times and left 31 rows, rc=0,
run reported successful. core/intel.c counts the distinct uids and the run line
now states both.

TWO INDEPENDENT READINGS, DELIBERATELY. `stored=` is what the process SAYS it
stored; `db_rows` is `SELECT COUNT(*) FROM intel_items WHERE source_id=?` on
that run's own database afterwards. They are produced by different code and
they must agree. When they do not, the row is flagged SINK_MISMATCH rather than
quietly trusted — a checker that believes a single self-report is exactly the
kind of check that let 260 silent sources through in the first place. (A
legitimate cause exists: a collector that makes its OWN sink under a different
source_id. That is worth seeing, which is why it is a flag and not a crash.)

EVERY RUN GETS A FRESH COPY OF A WARMED TEMPLATE DB. Two reasons, both learned:
  * `stored` and `db_rows` are meaningless against a shared database — you
    cannot tell this run's rows from the last one's, and the whole point is
    per-run accounting;
  * the host disk is not large. One source in an earlier sweep grew a 14 GB
    SQLite WAL in two minutes and wedged the machine. `--file-limit` caps each
    run's file size, so a runaway dies as one flagged row instead of taking
    the sweep and the host with it.

Usage:
  audit_registry_emit.py --bin ./bin/japanosint --scheduled --out sweep.tsv
  audit_registry_emit.py --bin ./bin/japanosint --match '^vsrc19' --jobs 8
  audit_registry_emit.py --bin ./bin/japanosint --ids-file ids.txt --resume

A maintenance pod (collector name beginning with `_`, the convention source.h
documents) is reported POD and NOT run: it writes its own tables and nothing to
intel_items, so asking it whether it emits records is the confusion the
EMITS_NOTHING verdict exists to expose. The first registry-wide sweep reported
eight of them as dead sources.

Exit status: 1 if any selected source came back EMITS_NOTHING, COLLISION,
SINK_MISMATCH, NO_RUN_LINE, UNREADABLE_DB or UNREGISTERED, or if an --only id
is not registered, or if NOTHING WAS MEASURED: the selection matched no source,
or every source in it came back FETCH_FAILED, SLOW or SIZE_CAPPED (with
--resume, the verdicts already in --out count, so an empty remainder passes);
else 0. SLOW and SIZE_CAPPED do not fail the run on their
own — they are "unmeasured", not "broken". FETCH_FAILED does not fail it either,
deliberately: it is a disclosed state of the UPSTREAM (4,761 of 55,834 rows on
the 2026-10-25 sweep), not a defect in a row, and an exit that failed on it
would make every registry sweep red and so say nothing. It is in the tally and
the TSV. An OK or COLLISION row whose collector returned a NEGATIVE rc after
emitting records carries `RC_NEGATIVE:` in its note and is listed in the
summary; it does not change the verdict or the exit, because rc is not a clean
success bit in this tree (core/scheduler.c, run_status). SLOW and SIZE_CAPPED
are TWO verdicts because
there are two kill lines and they want opposite knobs: SLOW is the clock
(`--timeout`), SIZE_CAPPED is the scratch database passing `--file-limit`
(SIGXFSZ). Measured on the 2026-11-12 SLOW re-read at 600 s: 54 of 73 were the
file ceiling, one of them having stored 210,340 records in 37.8 seconds, so
reporting them as slow sent the reader to a knob that could not move them.
The others used to be in that bucket too and are
not: SINK_MISMATCH is the two independent readings DISAGREEING (the one thing
this tool exists to refuse to paper over), NO_RUN_LINE is a process that died
before its run returned, UNREADABLE_DB means the verdict rests on the process's
own word, and an id the binary does not know was never run at all. A sweep made
entirely of those used to exit 0.
"""
import atexit
import argparse
import io
import signal
import os
import re
import shutil
import json
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jo_registry import list_sources, checkpoint, warm_template, LIST, KIND  # noqa: E402  (one registry/binary helper, OPS-13)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jo_ulimit                                          # noqa: E402

# `[sched] <id> run rc=<rc> records=<n> <ms>ms stored=<s>` — `stored=` is
# appended after the duration (core/scheduler.c explains why it is not next to
# records=), and is absent on a binary built before house rule 4b, so it is
# matched separately rather than as part of this pattern.
SCHED = re.compile(r"\[sched\] (\S+) run rc=(-?\d+) records=(-?\d+) (\d+)ms")
STORED = re.compile(r"\bstored=(\?|>=\d+|\d+)")
# core/scheduler.c trails `notices=N` after stored=. The run line's `stored` is
# a DISTINCT-UID count over everything the run wrote, notices included; the
# database reading below deliberately excludes them (see db_rows_for). Comparing
# the two without subtracting is comparing different things, and it reported
# SINK_MISMATCH for every healthy row that happened to file one notice.
RUN_NOTICES = re.compile(r"\bnotices=(\d+)")
# THE ONE FIELD THAT SEPARATES AN HONEST EMPTY FROM A SILENT FAILURE, and
# this tool was throwing it away. An EMITS_NOTHING verdict on rc=0 reads the
# same for a feed that published nothing today and for a row that fetched
# 131,618 bytes of an OData maintenance page and found no records in it --
# CLAUDE.md records exactly that row (`il-knesset-dates`), and the reason it
# stayed invisible is that every host answered, so run_status() read "ok".
# The byte count is already on the run line; printing it turns an opaque
# class into a ranked list.
RUN_BYTES = re.compile(r"\bbytes=(\d+) requests=(\d+)")
# LIST (the --list-sources line) and KIND (id -> declared kind) live in
# jo_registry now.


def is_pod(src):
    """A maintenance pod or probe: by declared kind when the binary printed
    one, else by the legacy '_' collector spelling."""
    k = KIND.get(src[0])
    return k in ("pod", "probe") if k else src[1].startswith("_")
# hpengine's own line, kept because it separates "the upstream had nothing"
# from "we threw away what it gave us" — a distinction `records=0` cannot make.
HP_EMIT = re.compile(r"\[hp:[^\]]+\] emitted (\d+) of (\d+) available")
# The engine's own stderr when it was refused, so the FETCH_FAILED verdict is
# corroborated by the run output and not inferred from a row count alone.
#
# The `[sched]` alternative is the SCHEDULER's own disclosure (2026-10-22), and
# it exists because this pattern only ever matched hpengine. Until the scheduler
# filed a fetch-failure for collectors that file none themselves, a refused
# VJSON or bespoke row had no notice and no `[hp:…]` line, so it fell through to
# `EMITS_NOTHING` — a verdict about a source that FETCHED and stored none, which
# is a different defect wanting a different fix. Measured on this tool's own
# first registry-wide run: 288 of 3,612 rows were that, 18 of 18 sampled being
# vsrc rows, against 34 that disclosed and were all hp16_*. One more instance of
# the rule this repo keeps relearning — when you fix something, look for the
# other copies — and the tool was the third copy.
#
# `unreadable body:` is the FOURTH copy of the same lesson, found the same way
# — by running this tool against an engine change (2026-11-03). hpengine's
# "a 200 whose body is a refusal" test used to live in hp_run_json alone; once
# the XML, CSV, NDJSON and HTML drivers disclosed it too, 25 of 89 rows in that
# run came back SINK_MISMATCH ("a collector emitting under another id, or a
# bug") because their disclosure's stderr matched nothing here. One phrase
# covers all five drivers deliberately, so a sixth cannot reintroduce this.
FETCH_FAILURE = re.compile(r'\[hp:[^\]]+\]\s+(?:status=\d+|transport failure|'
                           r'non-JSON body|unreadable body:)'
                           r'|\[sched\]\s+\S+\s+fetch-failure:')
# The engine's three ways of saying "this row was never asked a question".
# The third was added 2026-10-11 after the second-largest misreading in this
# tool's history: an on-demand pivot with no entity returned silently, so 268
# of batch 31's 295 rows came back EMITS_NOTHING — a verdict about sources
# that had never been asked anything. Use audit_batch_emit.py with the
# MANIFEST for pivot rows; it supplies each row's probe entity.
NEEDS_ENTITY = re.compile(r"scheduled run but the row needs an entity|"
                          r"entity yields no value|"
                          r"on-demand pivot and no entity was given")

_lock = threading.Lock()

COLUMNS = ["id", "verdict", "shell_rc", "sched_rc", "emitted", "stored",
           "db_rows", "available", "secs", "note"]


def build_cmd(a, sid):
    """The per-source command, with its file-size ceiling.

    With --entities, an id listed there is run as `--run <id> <entity>`: an
    entity pivot asked nothing answers NEEDS_ENTITY, which is a verdict about
    the tool, not the source (rule 3). audit_batch_emit.py recovers the entity
    from a manifest's probe URL; this is the same for rows with no manifest.

    The ceiling is imposed by `ulimit` in a shell that then `exec`s the binary,
    NOT by subprocess's preexec_fn: preexec_fn is documented as unsafe in the
    presence of threads, and this tool is a thread pool. `exec` means the shell
    is REPLACED, so the pid subprocess waits on and kills at --timeout is the
    binary itself and nothing is left orphaned holding a 14 GB WAL."""
    ent = (a.entities or {}).get(sid)
    if a.file_limit_kb:
        # setrlimit in BYTES, then exec. `sh -c 'ulimit -f N'` was wrong on
        # dash (Debian/Ubuntu /bin/sh), whose -f counts 512-byte blocks, not
        # 1 KiB: a 1024 MB ceiling was really 512 MB, and a legitimate
        # 576 MB database (af-dportal-trans-bw: 100,000 records) died with
        # SIGXFSZ (shell_rc -25) and read as SLOW. Measured 2026-11-25.
        lim = int(a.file_limit_kb) * 1024
        py = ("import os,sys,resource;"
              "resource.setrlimit(resource.RLIMIT_FSIZE,(%d,%d));"
              "os.execv(sys.argv[1],sys.argv[1:])" % (lim, lim))
        return [sys.executable, "-c", py, a.bin, "--run", sid] + ([ent] if ent else [])
    return [a.bin, "--run", sid] + ([ent] if ent else [])


# Record types the ENGINE writes about itself. They are real rows and they are
# meant to be stored -- but they are not records FROM the upstream, and counting
# them as such is how a dead source reads as a healthy one. lib/hpengine.c's
# collector-fetch-failure notice made this urgent: a row whose upstream answers
# 429 now stores exactly one row and the run line says `records=1 stored=1`,
# which without this exclusion is indistinguishable from a source that fetched
# one real record.
ENGINE_NOTICES = (
    "collector-fetch-failure",
    "collector-truncation-notice",
    "collector-shape-notice",
)

# ...AND THAT LIST WAS A COPY OF A RULE, so it fell behind the rule. The engine
# decides what a notice is in ONE place, intel_item_is_notice() in core/intel.c:
# a record_type that starts `collector-` and ends `-notice`. The run line's
# `notices=` counter uses it, this tool's three-name tuple did not, and the two
# disagreed about `collector-status-notice` — the "needs credential" note rule 1
# prescribes for a gated source.
#
# The cost was a FALSE ACCUSATION, which is the worst thing a gate can produce.
# A key-gated row stores exactly one status notice, so the run line reads
# `records=0 stored=1 notices=1` while this tool counted that same row as one
# RECORD, the two numbers disagreed, and the verdict was SINK_MISMATCH: "a
# collector emitting under another id, or a bug". Measured 2026-10-23 on
# OPENEI_UTILITY_RATES and worldbank-debarred-firms, both behaving exactly as
# designed. They are the only two in 9,151 rows, which is precisely why nobody
# would have questioned the verdict.
#
# So the SQL mirrors the engine's rule instead of naming kinds: any
# `collector-%-notice`, plus collector-fetch-failure, which is deliberately NOT
# a `-notice` (a dead source reports records=1 so the run line cannot hide it)
# and still is not a record from the upstream. A notice kind added tomorrow is
# covered without touching this file — the tuple above stays only because the
# epilog and the POD note name those three by hand.
_NOTICE_SQL = ("(record_type LIKE 'collector-%-notice' "
               "OR record_type = 'collector-fetch-failure')")


# The two record types that are DISCLOSURES OF A FAILED FETCH and are not
# `collector-*-notice`, so core/scheduler.c's count_emit() counts each into
# `records=` (cs.n) like any upstream record:
#
#   collector-fetch-failure  lib/hpengine.c and sched_disclose_fetch_failure.
#                            Excluded from `rows` by _NOTICE_SQL, so it is the
#                            ONE kind that is in records= and not in `rows` --
#                            the only thing the COLLISION test may add back.
#   collector-fetch-error    jo_emit_anchors_ex (collectors/sources/
#                            _jp_osint.inc), one per URL that gave no 200 body.
#                            It is NOT excluded from `rows` (so records=, stored=
#                            and `rows` keep agreeing), which meant a scheduled
#                            anchor source answered 403 read `records=1 stored=1`
#                            db=1 and verdict OK. Counted here so verdict_for can
#                            say FETCH_FAILED when it is ALL the run stored.
_FF_SQL = "record_type = 'collector-fetch-failure'"
_FE_SQL = "record_type = 'collector-fetch-error'"


def db_disclosures_for(db, sid):
    """-> (fetch_failure_rows, fetch_error_rows); (0, 0) when unreadable (the
    unreadable case is already UNREADABLE_DB through db_rows_for)."""
    try:
        con = sqlite3.connect("file:%s?mode=ro" % db, uri=True)
        ff = con.execute("SELECT COUNT(*) FROM intel_items WHERE source_id=? "
                         "AND %s" % _FF_SQL, (sid,)).fetchone()[0]
        fe = con.execute("SELECT COUNT(*) FROM intel_items WHERE source_id=? "
                         "AND %s" % _FE_SQL, (sid,)).fetchone()[0]
        con.close()
        return ff, fe
    except Exception:
        return 0, 0


def db_rows_for(db, sid):
    """-> (real_rows, notice_rows) or (None, None) when the DB is unreadable.

    Unreadable is NOT zero -- see verdict_for()."""
    try:
        con = sqlite3.connect("file:%s?mode=ro" % db, uri=True)
        real = con.execute(
            "SELECT COUNT(*) FROM intel_items WHERE source_id=? "
            "AND (record_type IS NULL OR NOT %s)" % _NOTICE_SQL,
            (sid,)).fetchone()[0]
        notices = con.execute(
            "SELECT COUNT(*) FROM intel_items WHERE source_id=? "
            "AND %s" % _NOTICE_SQL, (sid,)).fetchone()[0]
        con.close()
        return real, notices
    except Exception:
        return None, None


def run_one(a, tmpl, sid, slot):
    db = os.path.join(a.workdir, "r%d.db" % slot)
    for suf in ("", "-wal", "-shm"):
        try:
            os.unlink(db + suf)
        except OSError:
            pass
    shutil.copyfile(tmpl, db)
    # JO_SHAPE_NOTICES=0: a collector-shape-notice is one emitted record, and
    # this tool judges DROPS_EVERYTHING by that count — a row that stored only
    # its own notice must still read as 0.
    env = dict(os.environ, JO_DB=db, JO_FTS_REBUILD="0", JO_SHAPE_NOTICES="0")
    t0 = time.time()
    timed_out = False
    blob = ""
    rc = None
    try:
        p = subprocess.run(build_cmd(a, sid), capture_output=True,
                           encoding="utf-8", errors="replace",
                           env=env, timeout=a.timeout,
                           stdin=subprocess.DEVNULL)
        rc = p.returncode
        blob = (p.stdout or "") + (p.stderr or "")
    except subprocess.TimeoutExpired as e:
        timed_out = True
        # The partial output is the point: a source killed at the cap has
        # usually already printed its per-page progress, and that is the
        # difference between "slow" and "broken".
        blob = ((e.stdout or b"").decode("utf-8", "replace") if
                isinstance(e.stdout, bytes) else (e.stdout or "")) + \
               ((e.stderr or b"").decode("utf-8", "replace") if
                isinstance(e.stderr, bytes) else (e.stderr or ""))
    secs = round(time.time() - t0, 1)

    rows, notices = db_rows_for(db, sid)
    ff_rows, fe_rows = db_disclosures_for(db, sid)
    # Read the gated reason HERE, while the scratch database still exists: the
    # unlink below is three lines away, and passing the PATH into verdict_for
    # meant opening a file that had already been deleted — which failed
    # silently and left a gated source reading EMITS_NOTHING, the very verdict
    # this is meant to separate it from.
    gated = status_notice_reason(db, sid)
    failcause = fetch_failure_reason(db, sid)
    for suf in ("", "-wal", "-shm"):
        try:
            os.unlink(db + suf)
        except OSError:
            pass

    if a.keep_logs:
        io.open(os.path.join(a.keep_logs, sid + ".log"), "w",
                encoding="utf-8", newline="\n").write(blob[-40000:])

    res = verdict_for(sid, blob, rc, rows, secs, timed_out, notices, gated,
                      failcause, ff_rows=ff_rows, fetch_errors=fe_rows)
    with _lock:
        emit_row(a, res)
    return res


def fetch_failure_reason(db, sid):
    """-> a one-line CAUSE for a refused fetch, read off the engine's own
    collector-fetch-failure record, else None.

    This existed as a fixed sentence for 4,761 of the 55,834 rows the first
    complete registry sweep measured (2026-10-25) -- the largest failure class
    in the tree, and every row of it read "the upstream refused the request or
    served a body that did not parse", which is the verdict restating itself.
    The engine has written the cause as DATA since 2026-10-06 (lib/hpengine.c)
    and 2026-10-22 (core/scheduler.c, every other collector), and since
    2026-10-23 that includes the nine TLS causes named apart -- a missing
    intermediate is fixable and an unrecognized_name is not. Not reading it was
    this tool failing rule 4c against the engine beside it: the disclosure is a
    row in the database, and the gate that reports on it was matching stderr.

    The two writers carry different fields on purpose (the scheduler has no
    http_status to report, because a bespoke collector never measured one), so
    this reads whichever are present rather than assuming a shape."""
    if not db:
        return None
    try:
        con = sqlite3.connect("file:%s?mode=ro" % db, uri=True)
        row = con.execute(
            "SELECT properties FROM intel_items WHERE source_id=? "
            "AND record_type='collector-fetch-failure' LIMIT 1", (sid,)).fetchone()
        con.close()
    except Exception:
        return None
    if not row or not row[0]:
        return None
    try:
        p = json.loads(row[0])
    except Exception:
        return None
    bits = []
    # A status of -1 (or 0) is "nobody measured one", which is a real and
    # deliberate state: core/scheduler.c files no http_status at all because a
    # bespoke collector never reported one, and naming a status nobody measured
    # would be this gate inventing the cause -- the mistake CLAUDE.md records
    # three times over (Archive-It, the Imperva wall, FDSN's nodata=404).
    st = p.get("http_status")
    if isinstance(st, (int, float)) and st > 0:
        bits.append("HTTP %d" % int(st))
    else:
        st = None
    if p.get("body_parsed") is False and st:
        bits.append("body did not parse")
    # A HANDSHAKE REFUSED BEFORE ANY CERTIFICATE WAS JUDGED IS THE ONE CAUSE
    # THIS CONTAINER ITSELF PRODUCES, so it must not read as the source's.
    # CLAUDE.md records it twice: a peer reset here can be OUR egress
    # (`ws_closed_mid_exchange` at $HTTPS_PROXY/__agentproxy/status), and
    # tools/audit_page_two.py reports exactly this as LOCAL_EGRESS "worded so
    # nobody can read one as a finding". Measured 2026-10-25: of the first 103
    # re-classified failures, 51 were a bare handshake and the cluster is
    # dominated by `eur-ods-*` rows, while a plain curl of an OpenDataSoft host
    # from this container answers `Recv failure: Connection reset by peer` and
    # HTTP 000. A named certificate cause (no_local_issuer, expired,
    # hostname_mismatch, ...) is the SOURCE's and keeps its own wording -- the
    # whole point of naming the nine causes apart.
    cause = p.get("tls_cause")
    te = p.get("transport_error")
    bare = (cause in (None, "", "none", "handshake", "other")
            and te in (None, "", "none", "ok", "other", "connect"))
    if cause and cause != "none":
        bits.append("TLS %s" % cause)
        if p.get("tls_detail"):
            bits.append(str(p["tls_detail"])[:60])
    if te and te not in ("none", "ok"):
        bits.append("transport %s" % te)
    if bare and not st:
        bits.append("NO CERTIFICATE WAS JUDGED and no status was measured, "
                    "which is also what this container's own egress looks "
                    "like — check $HTTPS_PROXY/__agentproxy/status and re-read "
                    "from another network before treating this as the "
                    "source's (CLAUDE.md: a peer reset here can be ours)")
    hc, ha = p.get("hosts_contacted"), p.get("hosts_answered")
    if isinstance(hc, (int, float)) and isinstance(ha, (int, float)):
        bits.append("%d of %d hosts answered" % (int(ha), int(hc)))
    nb = p.get("hosts_no_answer")
    if nb:
        bits.append("silent: %s" % str(nb)[:80])
    by = p.get("bytes_fetched")
    if isinstance(by, (int, float)):
        bits.append("%d bytes" % int(by))
    if not bits:
        # No measured field to report, but the record still carries the
        # engine's own sentence about what happened. Prefer it to this tool's
        # generic one: it is the writer's account, and an hpengine row whose
        # transport failed before any status existed has nothing else to give.
        rsn = p.get("outcome") or p.get("reason")
        if rsn:
            bits.append("no status measured; engine: " + str(rsn)[:200])
        else:
            return None
    rem = p.get("remedy") or p.get("tls_remedy")
    out = "; ".join(bits)
    if rem:
        out += " | remedy: " + str(rem)[:200]
    return out


def status_notice_reason(db, sid):
    """-> a one-line reason when this source stored a collector-status-notice
    and nothing else, else None.

    The notice is the engine's "I did not invent a record" record: for a gated
    source it carries status=needs_credential and the env vars that would open
    it, which is the remedy a reader needs. Read from the DATABASE rather than
    matched on stderr, because a notice is data and the run line is not."""
    if not db:
        return None
    try:
        con = sqlite3.connect("file:%s?mode=ro" % db, uri=True)
        row = con.execute(
            "SELECT properties FROM intel_items WHERE source_id=? "
            "AND record_type='collector-status-notice' LIMIT 1", (sid,)).fetchone()
        con.close()
    except Exception:
        return None
    if not row or not row[0]:
        return None
    try:
        p = json.loads(row[0])
    except Exception:
        return "stored a collector-status-notice and no records"
    st = p.get("status") or "status notice"
    envs = p.get("env_vars_required") or []
    if st == "needs_credential":
        return ("waiting for a credential, and said so as data: needs %s "
                "(rule 1's gated note, not a defect)"
                % (", ".join(envs) if envs else "an unnamed credential"))
    return ("stored a collector-status-notice saying %r and no records" % st)


def rc_note(sched_rc, emitted):
    """A NEGATIVE RETURN CODE BESIDE RECORDS, made visible. `sched_rc` was
    parsed, written to its TSV column and read by nothing, so
    `rc=-1 records=500` came back a bare OK. It stays OK -- core/scheduler.c's
    run_status() block is explicit that rc is not a clean success bit (three
    conventions are in circulation) and the records are really stored -- but a
    collector that emitted and then reported failure usually lost a later
    page or a later upstream, and that belongs in the note a human reads."""
    if sched_rc < 0 and emitted > 0:
        return ("RC_NEGATIVE: the collector returned rc=%d after emitting %d "
                "record(s) -- a partial run (a later page or upstream failed) "
                "or a sloppy return code; read the run's stderr"
                % (sched_rc, emitted))
    return ""


def verdict_for(sid, blob, rc, rows, secs, timed_out, notices=0, gated=None,
                failcause=None, ff_rows=0, fetch_errors=0):
    sched = None
    for m in SCHED.finditer(blob):
        if m.group(1) == sid:
            sched = m
    hp = None
    for m in HP_EMIT.finditer(blob):
        hp = m
    available = int(hp.group(2)) if hp else -1

    emitted = int(sched.group(3)) if sched else -1
    sched_rc = int(sched.group(2)) if sched else 0
    stored, stored_note = -1, ""
    if sched:
        sm = STORED.search(blob[sched.end():sched.end() + 240])
        if sm:
            v = sm.group(1)
            if v == "?":
                stored_note = "binary reported stored=? (not an intel sink)"
            elif v.startswith(">="):
                stored, stored_note = int(v[2:]), "stored is a FLOOR (counter capped)"
            else:
                stored = int(v)
        else:
            stored_note = ("no stored= in the run line — binary predates house "
                           "rule 4b; rebuild before trusting this column")

    if timed_out:
        # A distinct verdict, carrying whatever it got to. A fixed cap reported
        # as a defect is how batch 19 spent an afternoon on sources that were
        # merely large.
        note = "hit --timeout %ss" % secs
        if emitted >= 0:
            note += "; partial emitted=%d" % emitted
        elif available >= 0:
            note += "; reached %d available" % available
        # The rows it managed to land before the kill are the useful partial:
        # the engine prints `emitted N of M` only when a run COMPLETES, so on a
        # killed hpengine row the database is the only witness that it was
        # working.
        if rows:
            note += "; %d rows already stored" % rows
        return (sid, "SLOW", rc if rc is not None else -1, sched_rc,
                emitted, stored, rows if rows is not None else -1,
                available, secs, note)

    if "unknown source" in blob:
        return (sid, "UNREGISTERED", rc, 0, -1, -1, -1, -1, secs,
                "the binary does not know this id")
    if sched is None and rc == -int(signal.SIGXFSZ) and rows:
        # THE OTHER KILL LINE, and it is not the clock. `--file-limit` imposes
        # `ulimit -f` on the run (build_cmd), so a row whose scratch database
        # and WAL together pass that ceiling is killed with SIGXFSZ — and until
        # 2026-11-12 that landed in SLOW, whose note says "hit --timeout" and
        # whose remedy everywhere in this tree is to raise the clock. Measured
        # on the 600 s SLOW re-read: 54 of 73 SLOW verdicts were THIS, and the
        # clock had nothing to do with any of them — PACKAGIST_ALL_PACKAGE_NAMES
        # stored 210,340 records in 37.8 SECONDS and was reported as slow.
        # Raising --timeout cannot move a row killed at 37.8 s by a file size,
        # so the verdict has to name the ceiling that actually bit. Same
        # correction as POD, GATED and WINDOW_EMPTY: a source behaving exactly
        # as designed does not belong in a bucket whose remedy is about it.
        #
        # It is NOT a defect verdict. The row was storing when it was killed,
        # and the only honest statement is that this tool could not finish
        # measuring it at this ceiling. Conditioned on `sched is None` so a run
        # that printed its line is never relabelled: that row IS measured, and
        # its numbers stand whatever a later signal did to the scratch file.
        #
        # And conditioned on `rows`, which the self-test is what forced: the
        # first version returned this for a SIGXFSZ kill that stored NOTHING
        # too, which moved the runaway WAL this ceiling exists to catch out of
        # a FAILING verdict and into a non-failing one. Storing is the evidence
        # that the ceiling was reached by a large collection rather than by a
        # loop writing one page for ever, so a zero-row kill stays NO_RUN_LINE
        # — with the signal named in its note, which is the fact that was
        # missing. Same discrimination as the `if rows:` below it, for the same
        # reason.
        return (sid, "SIZE_CAPPED", rc, 0, -1, -1,
                rows if rows is not None else -1, available, secs,
                "killed by SIGXFSZ at the --file-limit ceiling after %.1fs, "
                "having stored %d rows: this is a SIZE, not a duration — "
                "raising --timeout changes nothing. Re-read with a larger "
                "--file-limit (and the disk to back it) to measure it, and "
                "treat a row that stores this much as expensive and working "
                "until something says otherwise."
                % (secs, rows if rows is not None else 0))
    if sched is None:
        # The database is the only witness when the process never printed its
        # run line. A row killed after landing 96,244 records is NOT the same
        # finding as one that died having stored nothing, and reporting both as
        # NO_RUN_LINE buried five working d-portal rows in the batch that
        # prompted this.
        if rows:
            return (sid, "SLOW", rc if rc is not None else -1, 0,
                    -1, -1, rows, available, secs,
                    "no [sched] line — the process was killed before the run "
                    "returned, but the database holds %d rows for it, so it "
                    "was working: unmeasured, not failed" % rows)
        n = "no [sched] line — the process died before the run returned"
        if rc == -int(signal.SIGXFSZ):
            # The one cause we can name. Stored nothing, so this is NOT the
            # SIZE_CAPPED case above; it is the runaway write the ceiling was
            # added for, and saying so beats "the process died".
            n += (" (SIGXFSZ: it passed the --file-limit ceiling having stored "
                  "no rows at all, so the bytes went somewhere other than "
                  "records — read the run by hand before raising the limit)")
        return (sid, "NO_RUN_LINE", rc if rc is not None else -1, 0,
                -1, -1, rows if rows is not None else -1, available, secs, n)
    if rows is None:
        return (sid, "UNREADABLE_DB", rc, sched_rc, emitted, stored, -1,
                available, secs,
                "could not read the run's database back; the numbers above are "
                "the process's own word and are NOT confirmed")

    # The run line's notices, so `stored` and `rows` describe the same set.
    run_notices = 0
    if sched:
        nm = RUN_NOTICES.search(blob[sched.end():sched.end() + 240])
        if nm:
            run_notices = int(nm.group(1))
    stored_records = stored - run_notices if stored >= 0 else stored

    # A refused fetch, judged BEFORE the mismatch test: its one stored row is a
    # notice, so stored_records is 0 and rows is 0 — they agree, and what
    # matters is saying WHY nothing came back rather than calling it empty.
    # `not gated`: a host-level credential refusal (SEC_CONTACT) still prints
    # the engine's `[hp:…] transport failure` line, but the row stored a
    # needs_credential status notice - GATED, below, not a refused fetch.
    if rows == 0 and notices > 0 and not gated and FETCH_FAILURE.search(blob):
        return (sid, "FETCH_FAILED", rc, sched_rc, emitted, stored, rows,
                available, secs,
                failcause or
                "the upstream refused the request or served a body that did "
                "not parse; the engine stored a collector-fetch-failure "
                "notice that carried no cause fields (rule 1)")

    # The same finding read from the DATABASE instead of stderr: the run left
    # no record and at least one collector-fetch-failure row. The rule above
    # needs a stderr line it recognises, and a disclosure whose line it does
    # not know (143 rows of the 2026-12-01 sweep, e.g. an HTTP-200 error
    # document) fell through to OK with db_rows=0 -- a failed fetch in the
    # healthy column.
    if rows == 0 and ff_rows > 0:
        return (sid, "FETCH_FAILED", rc, sched_rc, emitted, stored, rows,
                available, secs,
                failcause or
                "the run stored no record and %d collector-fetch-failure "
                "disclosure(s) (rule 1)" % ff_rows)

    # `rows` excludes collector-fetch-failure (see _NOTICE_SQL); the run
    # line's stored-minus-notices does not, because the engine does not call it
    # a notice. Same set on both sides, or a row that stored records AND a
    # fetch-failure disclosure reads as a mismatch by exactly that row.
    note = stored_note
    if (stored_records >= 0 and rows + ff_rows != stored_records
            and not stored_note):
        return (sid, "SINK_MISMATCH", rc, sched_rc, emitted, stored, rows,
                available, secs,
                "run line says stored=%d (%d of them notices), the database "
                "holds %d records for this source_id — a collector emitting "
                "under another id, or a bug"
                % (stored, run_notices, rows))

    # `rows`, not `stored`, decides the verdict: it is the reading this tool
    # took itself -- and `rows` now EXCLUDES the engine's own notices, so a
    # source that stored nothing but a collector-fetch-failure still reads as
    # storing nothing. Without that split the notice would have made every
    # refused source look like a one-record success.
    # THE ANCHOR HELPER'S OWN DISCLOSURE (jo_emit_anchors_ex): a failed fetch
    # stores one `collector-fetch-error` row per URL, which is neither a
    # `-notice` nor collector-fetch-failure, so it sits in records=, stored=
    # AND `rows`. When those rows are EVERYTHING the run left, the source
    # fetched nothing, and OK would be a dead source read as a healthy one.
    # Judged after the mismatch test, so the two readings still had to agree.
    # db_rows is reported as 0: the column means records from the upstream.
    if fetch_errors > 0 and rows == fetch_errors:
        return (sid, "FETCH_FAILED", rc, sched_rc, emitted, stored, 0,
                available, secs,
                "every row this run stored (%d) is a collector-fetch-error "
                "disclosure: no URL the collector asked gave an HTTP 200 body, "
                "and no record came from the upstream (rule 1; the endpoint "
                "and what is known of the failure are in that row's "
                "properties)" % fetch_errors)

    if emitted <= 0 and rows == 0:
        if NEEDS_ENTITY.search(blob):
            return (sid, "NEEDS_ENTITY", rc, sched_rc, emitted, stored, rows,
                    available, secs,
                    "on-demand pivot: reachable only with an entity (rule 3)")
        # A row that is WAITING FOR A CREDENTIAL stored exactly what rule 1
        # asks of it: a collector-status-notice naming the env vars it needs,
        # and no invented records. Reporting that as EMITS_NOTHING puts a row
        # doing the right thing in the same column as a row whose keys are
        # wrong, and the remedy is not the same — one needs a key, the other
        # needs title_keys/id_keys. Same reasoning as NEEDS_ENTITY above and
        # POD below: a source behaving exactly as designed does not belong in
        # a defect bucket. (Before this it read SINK_MISMATCH, for the
        # notice-definition drift recorded at ENGINE_NOTICES.)
        if gated:
            return (sid, "GATED", rc, sched_rc, emitted, stored, rows,
                    available, secs, gated)
        # A DATE-WINDOW ROW READ AN HONESTLY EMPTY WINDOW AND ADVANCED, which
        # is this tree's own rule 1 (an upstream's "nothing matched" is not a
        # refusal) and not a defect. Reporting it EMITS_NOTHING is this tool
        # making the confusion that verdict exists to expose, exactly as the
        # POD and GATED corrections above were.
        #
        # It matters at scale because of HOW this gate runs: every source gets
        # a FRESH scratch database, so a window row has no stored position and
        # always reads window 1 of N, starting at its declared window_from.
        # The verdict is therefore about the walk's STARTING POINT, never about
        # the source. Measured 2026-10-25: all 47 KKJ prefecture rows read
        # EMITS_NOTHING for exactly that reason — kkj.go.jp answers their first
        # 45-day window with `<SearchHits>0</SearchHits>` in 144 bytes because
        # Japan's procurement corpus begins at fiscal year 2021 (Aomori: 0 in
        # each of 2021-01..03, then 108, 68, 117 from April), while a window
        # near today holds 218 records and 2024 holds 282. Forty-seven healthy
        # sources in a defect bucket, on the one reading a fresh database can
        # take.
        wm = re.search(r"\[hp:%s\] window (\S+)\.\.(\S+)" % re.escape(sid), blob)
        adv = ("the next run reads the window beginning" in blob)
        if wm and adv and rc == 0:
            return (sid, "WINDOW_EMPTY", rc, sched_rc, emitted, stored, rows,
                    available, secs,
                    "date-window row: the window %s..%s is honestly empty and "
                    "the walk advanced (rule 1). This gate gives every source "
                    "a fresh database, so a window row reads window 1 of N "
                    "from its declared window_from — this says where the walk "
                    "STARTS, not whether the source works. Re-read it with a "
                    "window near today before treating it as a finding"
                    % (wm.group(1), wm.group(2)))
        if available > 0:
            return (sid, "EMITS_NOTHING", rc, sched_rc, emitted, stored, rows,
                    available, secs,
                    "fetched %d records and stored none — needs title_keys/"
                    "id_keys, or is not a record source" % available)
        transfer = ""
        if sched:
            bm = RUN_BYTES.search(blob[sched.end():sched.end() + 240])
            if bm:
                nb, nr = int(bm.group(1)), int(bm.group(2))
                if nb > 2048:
                    transfer = (" — but it FETCHED %d bytes over %d request(s) "
                                "and found no records in them, so this is a "
                                "body that is not what the row expects (a "
                                "maintenance or error page, a moved endpoint, "
                                "a changed shape), not an empty upstream: read "
                                "the body" % (nb, nr))
                else:
                    transfer = (" — it transferred %d bytes over %d request(s), "
                                "so the upstream really did hand over nothing"
                                % (nb, nr))
        return (sid, "EMITS_NOTHING", rc, sched_rc, emitted, stored, rows,
                available, secs,
                (note or "no records reached intel_items") + transfer)
    # WHAT IS ON EACH SIDE, read out of core/scheduler.c rather than assumed:
    # `emitted` is the run line's records=, which is cs.n, and count_emit()
    # puts every `collector-*-notice` in cs->notices, NOT cs->n. So records=
    # ALREADY excludes notices, exactly as the database read does, and the two
    # compare directly. Measured 2026-11-29 on uk-govuk-search-cma-cases:
    # `records=200 ... stored=201 notices=1`, the database holding 200
    # legal-record rows and 1 collector-truncation-notice.
    #
    # This test read `rows + notices < emitted` from 2026-11-12, on the
    # belief that records= counted notices. It does not (count_emit has split
    # them since 2026-10-12), so adding the notices back FORGAVE ONE REAL
    # COLLISION PER NOTICE: records=5930 stored=5930 notices=1 with 5,929 rows
    # in the database is one record collapsed -- the scheduler prints
    # UID-COLLISION for it itself -- and this tool said OK. The two "healthy"
    # fixtures that pinned the old line were that very shape.
    #
    # The ONE kind that is in records= and not in `rows` is
    # collector-fetch-failure (deliberately not a `-notice`, so a dead source
    # reports records=1), and that is all that is added back.
    if emitted > 0 and rows + ff_rows < emitted:
        lost = emitted - ff_rows - rows
        return (sid, "COLLISION", rc, sched_rc, emitted, stored, rows,
                available, secs,
                "%d of %d emitted records collapsed onto an already-written "
                "uid (rule 4b; records= and the database read both exclude "
                "the %d engine notice(s), and %d fetch-failure disclosure(s) "
                "are taken out of the emitted side). "
                "EITHER the declared id is a dimension, not a "
                "record key (real loss — fix id_keys) OR the upstream genuinely "
                "repeats identical records (correct dedupe — not a bug). This "
                "tool cannot tell which: fetch the url and compare distinct id "
                "values to record count before treating it as a defect"
                % (lost, emitted - ff_rows, notices, ff_rows)
                + ("; " + rc_note(sched_rc, emitted)
                   if rc_note(sched_rc, emitted) else ""))
    rn = rc_note(sched_rc, emitted)
    if rn:
        note = (note + "; " if note else "") + rn
    if fetch_errors > 0:
        note = ((note + "; " if note else "") +
                "%d of the %d stored rows are collector-fetch-error "
                "disclosures (a URL that gave no 200 body), not upstream "
                "records" % (fetch_errors, rows))
    return (sid, "OK", rc, sched_rc, emitted, stored, rows, available, secs,
            note)


def emit_row(a, res):
    line = "\t".join(str(x) for x in res)
    if a.out_fh:
        a.out_fh.write(line + "\n")
        a.out_fh.flush()       # a 40-minute sweep must survive being killed
    if not a.quiet:
        sys.stderr.write("%-38s %-14s emitted=%-8s stored=%-8s db=%-8s %s\n"
                         % (res[0], res[1], res[4], res[5], res[6], res[9]))


def already_done(path):
    """id -> verdict for every result line already in `path`."""
    done = {}
    if path and os.path.exists(path):
        for line in io.open(path, encoding="utf-8"):
            f = line.split("\t")
            if len(f) >= 2 and f[0] != "id":
                done[f[0]] = f[1]
    return done


# A verdict that says nothing about the row: the upstream refused, or a kill
# line stopped the run.
UNMEASURED = ("FETCH_FAILED", "SLOW", "SIZE_CAPPED")
FAILING = ("EMITS_NOTHING", "COLLISION", "SINK_MISMATCH", "NO_RUN_LINE",
           "UNREADABLE_DB", "UNREGISTERED")


def exit_status(verdicts, missing=(), resumed=()):
    """(exit code, nothing_measured). `verdicts` are this run's, `resumed` the
    ones an earlier run already wrote for sources of this selection."""
    nothing = not any(v not in UNMEASURED
                      for v in list(verdicts) + list(resumed))
    bad = any(v in FAILING for v in verdicts)
    return (1 if (bad or missing or nothing) else 0), nothing


def self_test():
    """The COLLISION arithmetic, the two fetch disclosures, a negative rc and
    the two kill lines. -> 0 ok, 1 broken.

    The run-line shapes are core/scheduler.c's, read from the code and from a
    real run (2026-11-29, uk-govuk-search-cma-cases: `records=200 ...
    stored=201 notices=1`, database 200 records + 1 truncation notice):
    records= is cs.n and EXCLUDES `collector-*-notice` items, stored= is every
    distinct uid and INCLUDES them, and collector-fetch-failure /
    collector-fetch-error are not notices to the engine, so they are in both.

    The first version of this self-test (2026-11-12) pinned the opposite
    belief: its two "healthy" fixtures were records=5930 stored=5930 notices=1
    against 5,929 database rows, which on this run line is ONE RECORD
    COLLAPSED, and it required OK. Those two are kept below with the verdict
    the arithmetic gives. Each fixture marked NEW was confirmed to fail
    against the previous logic (`rows + notices < emitted`, no fetch-error
    verdict, no rc note)."""
    # name, rc, records=, stored=, notices=, db rows, db fetch-failure rows,
    # db fetch-error rows, wanted verdict, substring the note must carry
    cases = [
        ("healthy row, 1 notice",        0, 5929, 5930, 1, 5929, 0, 0,
         "OK", None),
        ("healthy (the measured line)",  0, 200,  201,  1, 200,  0, 0,
         "OK", None),
        ("1 collapse behind 1 notice",   0, 5930, 5930, 1, 5929, 0, 0,   # NEW
         "COLLISION", "1 of 5930"),
        ("3 collapses behind 3 notices", 0, 1106, 1106, 3, 1103, 0, 0,   # NEW
         "COLLISION", "3 of 1106"),
        ("real collision + 1 notice",    0, 9845, 9844, 1, 9843, 0, 0,
         "COLLISION", "2 of 9845"),
        ("real collision, no notice",    0, 2000, 1500, 0, 1500, 0, 0,
         "COLLISION", "500 of 2000"),
        # the one kind that IS in records= and not in db rows: added back
        ("only a fetch-failure row",     -1, 1,   1,    0, 0,    1, 0,
         "FETCH_FAILED", "collector-fetch-failure"),
        ("records + fetch-failure row",  0, 501,  501,  0, 500,  1, 0,   # NEW
         "OK", None),
        ("collapse beside a ff row",     0, 501,  500,  0, 499,  1, 0,   # NEW
         "COLLISION", "1 of 500"),
        # jo_emit_anchors_ex: a 403 leaves one collector-fetch-error row
        ("anchor source, fetch-error",   0, 1,    1,    0, 1,    0, 1,   # NEW
         "FETCH_FAILED", "collector-fetch-error"),
        ("anchors + 1 failed URL",       0, 40,   40,   0, 40,   0, 1,
         "OK", "1 of the 40 stored rows"),
        ("anchors, no failure",          0, 40,   40,   0, 40,   0, 0,
         "OK", None),
        # sched_rc used to be parsed and read by nothing
        ("rc=-1 with records",          -1, 500,  500,  0, 500,  0, 0,   # NEW
         "OK", "RC_NEGATIVE"),
        ("rc=-1 with a collision",      -1, 500,  400,  0, 400,  0, 0,   # NEW
         "COLLISION", "RC_NEGATIVE"),
    ]
    bad = 0
    for name, src, em, st, nt, rows, ff, fe, want, want_note in cases:
        blob = ("[sched] T_ROW run rc=%d records=%d 1000ms stored=%d%s "
                "bytes=900000 requests=20\n"
                % (src, em, st, " notices=%d" % nt if nt else ""))
        res = verdict_for("T_ROW", blob, 0, rows, 1.0, False, notices=nt + ff,
                          ff_rows=ff, fetch_errors=fe)
        got, gnote = res[1], res[9] or ""
        ok = got == want and (want_note is None or want_note in gnote)
        # a control must not carry a note it has no reason to
        if want == "OK" and want_note is None and gnote:
            ok = False
        if not ok:
            bad += 1
        sys.stderr.write("%s  %-29s rc=%-2d e=%-5d s=%-5d n=%-2d rows=%-5d "
                         "ff=%d fe=%d -> %s%s\n"
                         % ("ok  " if ok else "FAIL", name, src, em, st, nt,
                            rows, ff, fe, got,
                            "" if ok else " (want %s%s; note: %s)"
                            % (want, " +'%s'" % want_note if want_note else "",
                               gnote[:90])))
    # Which KILL LINE stopped a run, which is a second thing the verdict could
    # not say. Four cases: the file ceiling (a real reading —
    # PACKAGIST_ALL_PACKAGE_NAMES, 210,340 rows in 37.8 s, shell rc -25), and
    # three controls. The clock control is the one that matters: a timeout kill
    # must stay SLOW, or this fix would empty the verdict it is narrowing. The
    # run-line control pins that a row which PRINTED its line is never
    # relabelled on a signal, because that row is measured.
    SIGX = -int(signal.SIGXFSZ)
    kills = [
        ("file ceiling, rows stored",  SIGX, 210340, 37.8,  False, "",
         "SIZE_CAPPED"),
        ("file ceiling, nothing yet",  SIGX, 0,      9.1,   False, "",
         "NO_RUN_LINE"),
        ("the clock, rows stored",     -9,   77835,  600.1, True,  "",
         "SLOW"),
        ("signal AFTER the run line",  SIGX, 500,    12.0,  False,
         "[sched] T_ROW run rc=0 records=500 10ms stored=500 notices=0 "
         "bytes=90 requests=1\n", "OK"),
    ]
    for name, rc, rows, secs, tmo, blob, want in kills:
        got = verdict_for("T_ROW", blob, rc, rows, secs, tmo)[1]
        if got != want:
            bad += 1
        sys.stderr.write("%s  %-28s rc=%-4d rows=%-7d %5.1fs -> %-12s "
                         "(want %s)\n"
                         % ("ok  " if got == want else "FAIL", name, rc, rows,
                            secs, got, want))
    # The exit. A sweep that measured nothing used to pass.
    exits = [
        ("one healthy row",             (["OK"],), 0),
        ("one dead row",                (["OK", "EMITS_NOTHING"],), 1),
        ("refusals beside a reading",   (["OK", "FETCH_FAILED", "SLOW"],), 0),
        ("nothing selected",            ([],), 1),                       # NEW
        ("every row refused or killed",                                  # NEW
         (["FETCH_FAILED", "SLOW", "SIZE_CAPPED"],), 1),
        ("pods only",                   (["POD"],), 0),
        ("gated only",                  (["GATED"],), 0),
        ("empty --resume remainder",    ([], (), ["OK"]), 0),
        ("refused --resume remainder",  (["FETCH_FAILED"], (), ["OK"]), 0),
        ("an --only id is unknown",     (["OK"], {"x"}), 1),
    ]
    for name, args, want in exits:
        got = exit_status(*args)[0]
        if got != want:
            bad += 1
        sys.stderr.write("%s  exit: %-28s -> %d (want %d)\n"
                         % ("ok  " if got == want else "FAIL", name, got, want))
    sys.stderr.write("self-test: %s\n" % ("%d FAILURES" % bad if bad else "ok"))
    return 1 if bad else 0


def main():
    # Before the parser, because --bin is required for every real run and the
    # self-test needs no binary at all.
    if "--self-test" in sys.argv[1:]:
        raise SystemExit(self_test())

    ap = argparse.ArgumentParser(
        description="Prove registered sources EMIT and STORE, not merely fetch.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="verdicts: OK | EMITS_NOTHING | COLLISION | FETCH_FAILED | "
               "SLOW | SIZE_CAPPED | NEEDS_ENTITY | GATED | POD"
               " | SINK_MISMATCH | UNREADABLE_DB | NO_RUN_LINE | UNREGISTERED")
    ap.add_argument("--bin", required=True, help="path to the japanosint binary")
    sel = ap.add_argument_group("source selection (combined with AND)")
    sel.add_argument("--all", action="store_true",
                     help="every registered source (default if no selector)")
    sel.add_argument("--scheduled", action="store_true",
                     help="only sources with update_interval_sec > 0")
    sel.add_argument("--only", help="comma-separated ids")
    sel.add_argument("--ids-file", help="file of ids, one per line")
    sel.add_argument("--match", help="regex the source id must match")
    sel.add_argument("--collector", help="regex the collector name must match")
    sel.add_argument("--limit", type=int, default=0,
                     help="stop after N selected sources (0 = no limit)")
    ap.add_argument("--entities",
                    help="TSV of <id>\\t<entity>[\\t...]: run those ids as entity "
                         "pivots with that entity (rows with no manifest to "
                         "recover one from)")
    ap.add_argument("--jobs", type=int, default=6, help="parallel runs (6)")
    ap.add_argument("--timeout", type=int, default=220,
                    help="seconds before a run is killed and called SLOW (220)")
    ap.add_argument("--file-limit", type=int, default=1024,
                    help="MB ceiling on any file a run writes; a runaway WAL "
                         "dies here instead of on the host volume. A row that "
                         "legitimately stores more is reported SIZE_CAPPED, "
                         "never SLOW (1024)")
    ap.add_argument("--workdir",
                    help="where per-run databases live (default /dev/shm, else "
                         "a temp dir). Must have room for --jobs of them — and "
                         "/dev/shm is RAM, so it is --jobs x --file-limit of "
                         "MEMORY. Raise --file-limit for a large row and move "
                         "this to disk in the same breath, or the ceiling stops "
                         "protecting the machine it was added for.")
    ap.add_argument("--template",
                    help="reuse this warm template DB instead of building one")
    ap.add_argument("--keep-logs", help="directory to write each run's output to")
    ap.add_argument("--out", help="TSV results file (appended, header written once)")
    ap.add_argument("--resume", action="store_true",
                    help="skip ids already present in --out")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--no-pin", action="store_true",
                    help="run the binary in place instead of a pinned copy "
                         "(only to measure the binary as it changes)")
    ap.add_argument("--self-test", action="store_true",
                    help="check the verdict arithmetic (collision, the two "
                         "fetch disclosures, a negative rc, the kill lines) "
                         "against fixtures and exit; needs no binary and no "
                         "network")
    a = ap.parse_args()    # --self-test already handled above

    a.bin = os.path.abspath(a.bin)
    ents = {}
    if a.entities:
        for line in io.open(a.entities, encoding="utf-8"):
            f = line.rstrip("\n").split("\t")
            if len(f) >= 2 and f[0] and f[1] and not f[0].startswith("#"):
                ents[f[0]] = f[1]
    a.entities = ents
    if not os.access(a.bin, os.X_OK):
        raise SystemExit("not executable: %s" % a.bin)
    # PIN THE BINARY. CLAUDE.md says "never rebuild the binary while an audit
    # runs", and that is a discipline nobody can hold for the two hours a 290-
    # row sweep takes: a `make` in another shell replaces this file underneath
    # the sweep and every remaining row comes back shell rc=126, which the
    # tool reports as NO_RUN_LINE — "the process died before the run returned".
    # Measured 2026-10-20: 229 of 290 batch-49 rows read that way, from a
    # rebuild made in the middle for an unrelated row fix. Those verdicts look
    # exactly like a batch of broken sources.
    #
    # So copy it once, run against the copy, and the footgun is gone rather
    # than remembered.
    if not a.no_pin:
        _pin = os.path.join(tempfile.gettempdir(),
                            "jo-audit-bin-%d" % os.getpid())
        shutil.copy2(a.bin, _pin)
        os.chmod(_pin, 0o755)
        atexit.register(lambda: os.path.exists(_pin) and os.unlink(_pin))
        if not a.quiet:
            print("pinned binary: %s (a rebuild cannot disturb this run)"
                  % _pin, flush=True)
        a.bin = _pin
    # MB -> `ulimit -f` blocks, through the MEASURED block size. This line read
    # `a.file_limit * 1024` under a comment saying "`ulimit -f` counts 1K
    # blocks", which is true of bash and false of the /bin/sh this tool invokes:
    # measured 2026-11-12, dash allows 512 bytes for `ulimit -f 1` and bash
    # 3072 for 3, so the same flag meant 512 MB here and 1 GB on an image where
    # /bin/sh is bash. The ceiling's real size was a property of the host, and
    # the halved one is what capped 54 rows of the SLOW re-read with up to
    # 262,290 records already stored. jo_ulimit measures it once.
    a.file_limit_kb = jo_ulimit.file_limit_blocks(a.file_limit)
    if a.file_limit and not a.quiet:
        print("file ceiling: %d MB (ulimit -f %d, %d-byte blocks, measured)"
              % (a.file_limit, a.file_limit_kb, jo_ulimit.ulimit_block_bytes()),
              flush=True)

    own_tmp = None
    if not a.workdir:
        a.workdir = "/dev/shm" if os.path.isdir("/dev/shm") else tempfile.gettempdir()
    # Unique per invocation. A shared name once let a short test sweep's
    # cleanup delete the directory a long sweep was still allocating databases
    # in — three sources came back unmeasurable for a reason that had nothing
    # to do with the sources.
    a.workdir = os.path.join(a.workdir, "jo_emit_sweep.%d" % os.getpid())
    os.makedirs(a.workdir, exist_ok=True)
    own_tmp = a.workdir
    if a.keep_logs:
        os.makedirs(a.keep_logs, exist_ok=True)

    try:
        tmpl = a.template or warm_template(a.bin,
                                           os.path.join(a.workdir, "warm.db"))
        # List against a COPY: --list-sources opens the database and re-seeds
        # the sources table, which would leave a -wal beside the template that
        # copyfile() does not carry.
        listdb = os.path.join(a.workdir, "list.db")
        shutil.copyfile(tmpl, listdb)
        srcs = list_sources(a.bin, listdb)
        for suf in ("", "-wal", "-shm"):
            try:
                os.unlink(listdb + suf)
            except OSError:
                pass
        sys.stderr.write("registry: %d sources\n" % len(srcs))

        if a.scheduled:
            srcs = [s for s in srcs if s[2] > 0]
        if a.match:
            rx = re.compile(a.match)
            srcs = [s for s in srcs if rx.search(s[0])]
        if a.collector:
            rx = re.compile(a.collector)
            srcs = [s for s in srcs if rx.search(s[1])]
        missing = set()
        if a.only:
            want = set(x.strip() for x in a.only.split(",") if x.strip())
            srcs = [s for s in srcs if s[0] in want]
            missing = want - set(s[0] for s in srcs)
            for m in sorted(missing):
                sys.stderr.write("NOT REGISTERED: %s\n" % m)
        if a.ids_file:
            want = set(x.strip() for x in io.open(a.ids_file, encoding="utf-8")
                       if x.strip() and not x.startswith("#"))
            srcs = [s for s in srcs if s[0] in want]
        # A MAINTENANCE POD IS NOT A RECORD SOURCE, and running one answers a
        # question it was never asked. `source.h`'s convention is a collector
        # name beginning with `_` (_maint, _enrich, _probe, _vec…), and the
        # embedding backfill, the camera stills lane, the translator and the
        # vector indexers all live there: they write their own tables and
        # nothing to intel_items, by design. The first registry-wide sweep
        # reported eight of them as EMITS_NOTHING, which is this tool making the
        # confusion the EMITS_NOTHING verdict exists to expose. They are
        # reported as POD and not run — listed, so nothing registered hides,
        # and never counted as a finding.
        pods = [s for s in srcs if is_pod(s)]
        srcs = [s for s in srcs if not is_pod(s)]
        if pods:
            sys.stderr.write("pods: %d maintenance lane(s) reported POD, not "
                             "run (declared kind pod/probe)\n" % len(pods))
        ids = [s[0] for s in srcs]
        resumed = []                # verdicts of this selection already in --out
        if a.resume and a.out:
            done = already_done(a.out)
            resumed = [done[s[0]] for s in srcs + pods if s[0] in done]
            skipped = len([i for i in ids if i in done])
            ids = [i for i in ids if i not in done]
            sys.stderr.write("resume: %d already in %s\n" % (skipped, a.out))
        if a.limit:
            ids = ids[:a.limit]

        a.out_fh = None
        if a.out:
            exists = os.path.exists(a.out)
            if exists and not a.resume:
                sys.exit("refusing to overwrite existing --out %r without "
                          "--resume (it already has results); pass --resume "
                          "to append/skip, or choose a new --out path" % a.out)
            new = not exists
            a.out_fh = io.open(a.out, "a" if not new else "w",
                               encoding="utf-8", newline="\n")
            if new:
                a.out_fh.write("\t".join(COLUMNS) + "\n")

        sys.stderr.write("running %d sources, jobs=%d timeout=%ds\n"
                         % (len(ids), a.jobs, a.timeout))
        res = []
        done_ids = already_done(a.out) if (a.resume and a.out) else {}
        for pid, pcoll, pival in pods:
            if pid in done_ids:
                continue
            row = (pid, "POD", 0, 0, -1, -1, -1, -1, 0.0,
                   "maintenance pod (collector %s): writes its own tables, not "
                   "intel_items — not run" % pcoll)
            res.append(row)
            if a.out_fh:
                a.out_fh.write("\t".join(str(x) for x in row) + "\n")
                a.out_fh.flush()
        with ThreadPoolExecutor(max_workers=a.jobs) as ex:
            # The slot is the source's INDEX, not index % jobs: two tasks
            # sharing a slot can overlap (the pool does not hand work out in
            # the order it was queued), and two runs writing one database file
            # makes both `stored` readings garbage.
            futs = [ex.submit(run_one, a, tmpl, sid, i)
                    for i, sid in enumerate(ids)]
            for f in futs:
                res.append(f.result())
        if a.out_fh:
            a.out_fh.close()
    finally:
        if own_tmp:
            shutil.rmtree(own_tmp, ignore_errors=True)

    tally = {}
    for r in res:
        tally[r[1]] = tally.get(r[1], 0) + 1
    print("\n%s" % "  ".join("%s=%d" % kv for kv in sorted(tally.items())))
    # Totals over the sources where BOTH numbers are known. Summing `emitted`
    # over one set of rows and `stored` over another produced a nonsense
    # difference the first time this ran: a SLOW row contributes 33,249 stored
    # rows and no emit count, which made the fleet look like it stored 25,582
    # records more than it emitted.
    #
    # A FETCH_FAILED row is excluded from the pair as well, and that is not
    # tidiness: its `emitted` is 1 because the engine's own fetch-failure
    # record goes through emit() and is NOT a `collector-*-notice`, while
    # `db_rows_for` excludes that record_type from the row count by design. So
    # the pair reads 1 emitted against 0 stored and the difference tallies as a
    # record "lost to uid collision" — a disclosure counted as a discard. It
    # was invisible while only hpengine disclosed (34 rows of the first 3,612);
    # the scheduler-side disclosure of 2026-10-22 would have turned it into the
    # headline number, since every refused row in the fleet now files one.
    # Counted and named separately instead.
    failed = [r for r in res if r[1] == "FETCH_FAILED"]
    measured = [r for r in res
                if r[4] >= 0 and r[6] >= 0 and r[1] != "FETCH_FAILED"]
    tot_e = sum(r[4] for r in measured)
    tot_s = sum(r[6] for r in measured)
    # Per-source, and floored at zero: a collector that makes its own sink can
    # legitimately land more rows than the scheduler counted emits for, and
    # that surplus must not cancel out somebody else's loss.
    lost = sum(max(0, r[4] - r[6]) for r in measured)
    print("over the %d sources where both numbers are known — records emitted: "
          "%s, rows stored: %s, records lost to uid collision: %s"
          % (len(measured), f"{tot_e:,}", f"{tot_s:,}", f"{lost:,}"))
    if failed:
        print("(%d source(s) stored a fetch-failure disclosure and no records; "
              "that row is a disclosure, not a discard, so they are not in "
              "those totals)" % len(failed))
    skipped = len(res) - len(measured) - len(failed)
    if skipped > 0:
        print("(%d source(s) contributed no comparable pair — SLOW, "
              "SIZE_CAPPED, NO_RUN_LINE or UNREADABLE_DB — and are excluded "
              "from those totals rather than counted as zero)" % skipped)

    coll = sorted([r for r in res if r[1] == "COLLISION"],
                  key=lambda r: r[6] - r[4])
    if coll:
        print("\nrecords discarded inside our own sink (rule 4b):")
        for r in coll[:40]:
            print("  %-38s emitted %-8d stored %-8d  lost %d"
                  % (r[0], r[4], r[6], r[4] - r[6]))
    dead = [r for r in res if r[1] == "EMITS_NOTHING"]
    if dead:
        print("\nstored nothing (rule 4), worst first by records fetched:")
        for r in sorted(dead, key=lambda x: -x[7])[:40]:
            print("  %-38s %s" % (r[0], r[9]))
    slow = [r for r in res if r[1] == "SLOW"]
    if slow:
        print("\nunmeasured — hit --timeout, NOT judged: %d "
              "(re-run these with a larger --timeout)" % len(slow))
        for r in slow[:20]:
            print("  %-38s %s" % (r[0], r[9]))
    big = [r for r in res if r[1] == "SIZE_CAPPED"]
    if big:
        # Printed apart from SLOW because the remedy is a different knob. A
        # reader handed these under SLOW raises --timeout and measures nothing.
        print("\nunmeasured — hit --file-limit, NOT judged: %d "
              "(re-run these with a larger --file-limit; the clock is not the "
              "ceiling that stopped them)" % len(big))
        for r in sorted(big, key=lambda x: -x[6])[:20]:
            print("  %-38s %d rows stored in %.1fs" % (r[0], r[6], r[8]))
    broken = [r for r in res if r[1] in ("SINK_MISMATCH", "NO_RUN_LINE",
                                         "UNREADABLE_DB", "UNREGISTERED")]
    if broken:
        print("\nnot measured, and that is a failure — the run died, the two "
              "readings disagree, or the id is unknown: %d" % len(broken))
        for r in broken[:40]:
            print("  %-38s %-14s %s" % (r[0], r[1], r[9]))
    rcneg = [r for r in res if "RC_NEGATIVE:" in str(r[9])]
    if rcneg:
        print("\nreturned a NEGATIVE rc after emitting records (verdict "
              "unchanged; read the run): %d" % len(rcneg))
        for r in rcneg[:40]:
            print("  %-38s %-10s sched_rc=%d emitted=%d"
                  % (r[0], r[1], r[3], r[4]))
    if missing:
        print("\n%d --only id(s) are not registered and were never run: %s"
              % (len(missing), ", ".join(sorted(missing))))
    status, nothing = exit_status([r[1] for r in res], missing, resumed)
    if nothing:
        print("\nNOTHING WAS MEASURED: %d source(s) ran and none gave a reading. "
              "That is not a pass." % len(res))
    return status


if __name__ == "__main__":
    sys.exit(main())
