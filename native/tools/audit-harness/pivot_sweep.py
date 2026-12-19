#!/usr/bin/env python3
"""Call EVERY entity pivot once, under ASan + UBSan, and keep the answer.

WHY THIS EXISTS. The registry sweep (`tools/audit_registry_emit.py`) proves
rule 4 and 4b for what the SCHEDULER runs. An entity pivot is not run by the
scheduler: it runs when somebody asks about a domain, and the code it then
executes — the entity token expansion, the shape gate, a hand-written
collector's parse of one particular answer — has only ever been executed for
the entities people happened to type. `audit_run.py` beside this file runs
sources live too, but against a plain build, with a database derived from
scratch per call, and what it records cannot be judged again later.

The sibling project did this once (`OSINTsaas/backend/tools/sweep_services.c`,
its AUDIT.md §0g): calling each of 112 handlers ONCE under AddressSanitizer
found four use-after-frees, one of them a crash on any public IP. None had
ever been reported, because a use-after-free does not crash reliably and a
handler nobody calls with that shape of answer does not crash at all.

WHAT IT DOES.

  plan     the work list: one line per (pivot, entity type). The pivots are
           `japanosint --list-pivots` — registry_is_entity_pivot(), the ONE
           definition the dispatcher and the service index use — and the types
           are the ones each pivot's CARD derives (core/source_card.h). A
           pivot the card leaves unlabelled is called once, with a sample
           chosen from its own shape gate, and says so (`type` "unlabelled").

  run      each line is `japanosint-san --dispatch <id> <entity>` in ITS OWN
           PROCESS, with a time limit, a file-size limit, and a fresh copy of
           a warm template database in a scratch directory — never a real
           one. A hang, a crash or a sanitizer abort costs one line. Output is
           JSONL: the dispatcher's own verdict and the numbers it was decided
           from, what the scratch database holds afterwards, every sanitizer
           report with its first frames, and the first rows whole.

  rejudge  replays a recorded sweep through `japanosint --rejudge`
           (osint_rejudge(): the functions the live dispatcher decides with)
           with no network, and prints what changed against the recorded
           verdict. A fix to what counts as a record is then measured against
           every recorded answer in seconds instead of another live sweep.

  summary  the outcome classes, the sanitizer findings by first in-tree
           frame, and the lists a reader wants.

  template (2026-12-11) asks whether a pivot answers a PAGE TEMPLATE: `run
           --impossible` calls each selected pivot twice, with two different
           values that cannot exist (the --check-filter impossible value of
           probe_hp_batch.py and a second one, in the sample's own shape);
           `template` compares the two answers' SHAPE — the dispatcher's
           `shape=` line, every record's text with the entity blanked and links
           dropped (core/result_judge.c rj_record_shape). Records for both and
           the same shape: TEMPLATE, the answer this source gives for ANY
           entity. `--write` puts those in native/data/answer-templates.tsv,
           which the dispatcher reads (core/answer_template.h) to judge exactly
           that answer not_obtained. Then `rejudge` the recorded sweeps to see
           what it changes.

SAMPLE ENTITIES are public infrastructure, documentation values, reserved
test numbers and one globally public figure — never a private individual. See
TYPE_SAMPLE. The email is example.com's and the phone is from the range
reserved for fiction; that they return nothing from most sources is the honest
answer and is recorded as such.

POLITENESS. The engine's per-host gate (core/hostgate.c) lives in ONE process
and this tool starts one process per call, so the gate cannot see across
them. So this tool keeps it: at most ONE call in flight per upstream host,
`--host-gap-ms` (default 1000) between starts on a host, and a host that
answers 429 has its gap doubled for the rest of the run. `--shard i/n` splits
by HOST, not by id, so shards run side by side never share one. The host is
the one in the row's own URL; a hand-written collector that fans out to many
hosts is one call, paced inside the process by the engine's own gate.

A KEY THAT IS NOT SET is not worked around. The call is still made, because
the gate is the code under test and it makes no request: the engine answers a
`collector-status-notice` naming the variable (rule 1) and the line is GATED.

WHAT IT DOES NOT COVER, said here so the summary is not read as more:
  * a paged answer past `--page-max` pages (default 3): the walk is braked
    with the engine's JO_PAGE_MAX and the row discloses the cut;
  * one entity per type — a parser fault that needs a different answer shape
    (an IPv6 address, a 5,000-record result) is not provoked, and most
    unlabelled pivots are asked a WORD: a FETCH_FAILED or NO_DATA on one of
    those is as likely this tool's sample as the source;
  * leaks (`detect_leaks=0`): a one-shot process that exits without freeing
    its registry reports thousands, and none of them is this call's;
  * races — ThreadSanitizer is a different build (`make tsan`);
  * the scheduled path, phase-2 chaining and the HTTP API;
  * relevance: `relevance-suspect` needs an embedding server, so offline only
    the deterministic step is reported, as a count (`lexical`);
  * `link_only`, `says_failed` and `no_fetch` are HEURISTICS over the first
    rows, flags for a human, never a verdict.

Usage (from native/):
  make sweep-san                                   # bin/japanosint-san
  S=tools/audit-harness/pivot_sweep.py
  python3 $S plan    --bin bin/japanosint-san > .run/pivot-plan.tsv
  python3 $S run     --bin bin/japanosint-san --out .run/pivot-sweep.jsonl --jobs 6 --resume
  python3 $S run     ... --shard 1/3            # one of three host-disjoint shards
  python3 $S rejudge --bin bin/japanosint .run/pivot-sweep.jsonl
  python3 $S summary .run/pivot-sweep.jsonl
  python3 $S --self-test                           # offline, in make tools-selftest
"""
import argparse
import collections
import json
import os
import re
import shutil
import signal
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
NATIVE = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
# Built on the registry sweep, not beside it: the warm template database, the
# engine's own definition of a notice, and the measured `ulimit -f` unit are
# each ONE copy (rule 4c).
import audit_registry_emit as are                           # noqa: E402
import jo_ulimit                                            # noqa: E402
# "This side of the wire refused" — the page-two audit's rule, one copy: a
# failure that is the ENVIRONMENT's (a proxy tunnel resetting a connection)
# must never read as a finding about a source.
from audit_page_two import _LOCAL_EGRESS                    # noqa: E402

# ── sample entities ───────────────────────────────────────────────────────
# One per entity type the card vocabulary has (core/source_card.h SC_ET_*).
TYPE_SAMPLE = {
    "person":    "Linus Torvalds",          # a globally public figure
    "company":   "Toyota",
    "domain_ip": "github.com",
    "email":     "test@example.com",        # RFC 2606 documentation domain
    "phone":     "+14155550132",            # 555-01xx: reserved for fiction
    "vessel":    "9074729",                 # an IMO number
    "aircraft":  "3c6444",                  # an airliner's ICAO24 address
    "place":     "Tokyo",
    "document":  "10.1038/nature12373",     # a DOI
    "text":      "Toyota",                  # a free-text search: the word the unlabelled rows were swept with
}
# A more exact sample where the card's PROVENANCE names the parameter the
# entity is bound to: `?imo={qd}` wants a number, `?shipname={q}` a name.
# (type, sample). --self-test checks every key against THE parameter table
# (core/route_types.c RT_PARAMS) mapped to the card by route_card_bits, so
# this cannot quietly disagree with the card.
PARAM_SAMPLE = {
    "ip": ("domain_ip", "8.8.8.8"), "ipaddress": ("domain_ip", "8.8.8.8"),
    "ipaddr": ("domain_ip", "8.8.8.8"), "resource": ("domain_ip", "8.8.8.8"),
    "asn": ("domain_ip", "AS15169"), "autnum": ("domain_ip", "AS15169"),
    "prefix": ("domain_ip", "8.8.8.0/24"),
    "url": ("domain_ip", "https://example.org/"),
    "imo": ("vessel", "9074729"), "mmsi": ("vessel", "431000000"),
    "vesselname": ("vessel", "EVER GIVEN"), "shipname": ("vessel", "EVER GIVEN"),
    "icao24": ("aircraft", "3c6444"),
    "cik": ("company", "320193"),                           # Apple Inc.
    "lei": ("company", "HWUPKR0MPOU8FGXBT394"),             # Apple Inc.
    "ticker": ("company", "7203"),                          # Toyota, TSE
    "houjinbangou": ("company", "1180301018771"),           # Toyota
    "corporatenumber": ("company", "1180301018771"),
    "isbn": ("document", "9780131103627"),
    "issn": ("document", "0028-0836"),
    "arxiv": ("document", "1706.03762"), "arxivid": ("document", "1706.03762"),
    "postcode": ("place", "100-0001"), "postalcode": ("place", "100-0001"),
    "zip": ("place", "100-0001"), "zipcode": ("place", "100-0001"),
    "lat": ("place", "35.6812"), "latitude": ("place", "35.6812"),
    "lon": ("place", "139.7671"), "lng": ("place", "139.7671"),
    "longitude": ("place", "139.7671"),
}
# What satisfies each hpengine shape gate (lib/hpengine.c hp_matches). A row
# that declares one is asked with a value of that shape whatever its type, or
# the call would measure this tool's choice of sample instead of the row.
WANT_SAMPLE = {
    "domain": "github.com", "ip": "8.8.8.8", "asn": "AS15169",
    "email": "test@example.com", "numeric": "320193",
    "hash": "44d88612fea8a8f36de82e1278abb02f",             # the EICAR test file
    "icao24": "3c6444",
    "eth": "0x00000000219ab540356cBB839Cbe05303d7705Fa",    # the deposit contract
    "btc": "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa",            # the genesis address
}
# core/route_types.h's finer vocabulary (`--list-pivots` column route_types).
# A row of core/route_labels.def that names its own sample (route_sample) is
# asked that; otherwise the first of its types that has a sample here. Types
# with no default here (tax_id, package, date, identifier, vehicle) are
# formats per source, so a row of those types carries its own sample or is
# asked as before.
ROUTE_SAMPLE = {
    "ip": "8.8.8.8", "domain": "github.com", "url": "https://example.org/",
    "email": "test@example.com", "phone": "+14155550132", "asn": "AS15169",
    "subnet": "8.8.8.0/24", "hash": "44d88612fea8a8f36de82e1278abb02f",
    "cve": "CVE-2021-44228", "mac": "00:1A:11:00:00:00",   # Google's OUI
    "coordinates": "35.6812,139.7671",                     # Tokyo Station
    "crypto": "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa",
    "person": "Linus Torvalds", "company": "Toyota", "username": "torvalds",
    "address": "Tokyo", "vessel": "9074729", "flight": "3c6444",
    "document": "10.1038/nature12373",
    "security": "US0378331005",                            # Apple Inc. ISIN
    "country": "JP",
}


def route_labels(piv):
    """-> [type, …] primary first, from the route_types column ('' = none)."""
    lab = piv.get("route_types") or ""
    prim, _, acc = lab.partition("|")
    return [t for t in prim.split(",") + acc.split(",") if t and t != "*"]


# An unlabelled pivot with no shape gate: a hint from its own id, else a word.
ID_HINTS = [
    (re.compile(r"CVE|VULN|NVD|EXPLOIT|KEV"), "CVE-2021-44228"),
    # IP as a WORD about addresses: IN_IP_INDIA_PATENTS is intellectual property
    (re.compile(r"(^|_)(IPV4|GEOIP|RDNS|PTR)(_|$)"
                r"|(^|_)IP_(GEO|REP|INFO|LOOKUP|WHOIS|ADDR|INTEL|SCAN)"), "8.8.8.8"),
    (re.compile(r"(^|_)(ASN|BGP)(_|$)"), "AS15169"),
    (re.compile(r"DOMAIN|WHOIS|DNS|SUBDOMAIN|CERT|SSL|TLS|HOST"), "github.com"),
    (re.compile(r"EMAIL|BREACH"), "test@example.com"),
    (re.compile(r"PHONE"), "+14155550132"),
    (re.compile(r"PERSON|PEOPLE|USERNAME|SOCIAL"), "Linus Torvalds"),
]
KEYWORD = "Toyota"
# Which card types a shape gate can be satisfied by at all. A row whose gate
# admits none of the types its card declares is reported gate_conflict.
WANT_TYPES = {
    "domain": {"domain_ip"}, "ip": {"domain_ip"}, "asn": {"domain_ip"},
    "email": {"email"}, "icao24": {"aircraft"},
    "numeric": {"company", "vessel", "document", "phone", "place", "aircraft",
                "domain_ip"},
    "hash": set(), "eth": set(), "btc": set(),
}


# What a hand-written pivot that refused a WORD is then offered, one call per
# shape (`run --probe-shapes`). Which of them it makes a request for is the
# evidence for what its card should say; nothing here decides that.
PROBE_SHAPES = collections.OrderedDict([
    ("ip", "8.8.8.8"), ("domain", "github.com"), ("number", "320193"),
    ("coords", "35.6812,139.7671"), ("email", "test@example.com"),
    ("hash", WANT_SAMPLE["hash"]), ("phone", "+14155550132"),
    ("cve", "CVE-2021-44228"),
])


def want_ok(want, e):
    """lib/hpengine.c hp_matches(), for the gates a sample has to pass."""
    hexd = "0123456789abcdefABCDEF"
    if want in ("any", "-", ""):
        return True
    if want == "domain":
        h = e.split("@")[-1]
        h = re.sub(r"^[a-z]+://", "", h).split("/")[0]
        return "." in h and " " not in h
    if want == "ip":
        return bool(re.fullmatch(r"\d+\.\d+\.\d+\.\d+", e)) or ":" in e
    if want == "email":
        return "@" in e[1:] and "." in e.split("@", 1)[1]
    if want == "numeric":
        return sum(c.isdigit() for c in e) >= 4
    if want == "hash":
        return len(e) in (32, 40, 64) and all(c in hexd for c in e)
    if want == "icao24":
        return len(e) == 6 and all(c in hexd for c in e)
    if want == "eth":
        return len(e) == 42 and e[:2].lower() == "0x" and all(c in hexd for c in e[2:])
    if want == "asn":
        return bool(re.fullmatch(r"(?i)(AS)?\d+", e))
    if want == "btc":
        return bool(re.fullmatch(r"(bc1|[13])[A-Za-z0-9]{20,}", e))
    return True


def sample_for(piv, typ):
    """-> (entity, basis). `basis` says which fact chose it, so a reader can
    tell a call that tested the row from one that tested this table."""
    want = piv["want"]
    digit_token = bool(re.search(r"\{q[dc]\}", piv.get("url") or ""))
    own = piv.get("route_sample") or ""
    if own and want_ok(want, own):
        return own, "label:sample"
    if typ != "unlabelled":
        for fact in piv["provenance"].split(","):
            kind, _, val = fact.partition(":")
            if kind == "param" and val in PARAM_SAMPLE and PARAM_SAMPLE[val][0] == typ:
                e = PARAM_SAMPLE[val][1]
                if want_ok(want, e):
                    return e, "param:" + val
        e = TYPE_SAMPLE[typ]
        # the type's sample is a NAME and the URL takes the entity's digits
        # (`?regon={qd}`): the name expands to nothing and the row is skipped
        if digit_token and not any(c.isdigit() for c in e):
            return WANT_SAMPLE["numeric"], "token:qd"
        if want_ok(want, e):
            return e, "type"
        return WANT_SAMPLE.get(want, e), "want:" + want
    if want in WANT_SAMPLE:
        return WANT_SAMPLE[want], "want:" + want
    for t in route_labels(piv):
        e = ROUTE_SAMPLE.get(t)
        if e and want_ok(want, e) and (not digit_token or any(c.isdigit() for c in e)):
            return e, "label:" + t
    # an unlabelled row whose URL takes the entity's DIGITS ({qd}, {qc}): a
    # word expands to nothing and the engine skips the row unasked
    if digit_token:
        return WANT_SAMPLE["numeric"], "token:qd"
    for rx, e in ID_HINTS:
        if rx.search(piv["id"]):
            return e, "id-hint"
    return KEYWORD, "keyword"


# ── the pivot list ────────────────────────────────────────────────────────
def san_env(base=None, log_path=None, leaks=False):
    """The sanitizer runtime's options. Reports go to a FILE per process
    (log_path.<pid>): stderr is shared with the collector's own logging and a
    report interleaved with it cannot be cut back out."""
    env = dict(base if base is not None else os.environ)
    opts = ["detect_leaks=%d" % (1 if leaks else 0), "abort_on_error=0",
            "halt_on_error=1", "print_summary=1", "symbolize=1"]
    ub = ["print_stacktrace=1", "halt_on_error=0", "print_summary=1"]
    if log_path:
        opts.append("log_path=" + log_path)
        ub.append("log_path=" + log_path)
    env["ASAN_OPTIONS"] = ":".join(opts)
    env["UBSAN_OPTIONS"] = ":".join(ub)
    return env


def list_pivots(binpath):
    p = subprocess.run([binpath, "--list-pivots"], capture_output=True, text=True,
                       timeout=600, env=san_env())
    lines = (p.stdout or "").splitlines()
    if not lines or not lines[0].startswith("id\tcollector"):
        raise SystemExit("--list-pivots printed no header; refusing to sweep a "
                         "list this tool did not get (exit %s)\n%s"
                         % (p.returncode, (p.stderr or "")[-600:]))
    cols = lines[0].split("\t")
    out = []
    for ln in lines[1:]:
        f = ln.split("\t")
        if len(f) != len(cols):
            raise SystemExit("--list-pivots row has %d fields, header has %d: %r"
                             % (len(f), len(cols), ln[:200]))
        out.append(dict(zip(cols, f)))
    return out


def host_of(url):
    """The upstream host a row's URL template names, or '' (a hand-written
    collector with no url, an internal:// sentinel)."""
    if not url or url == "-":
        return ""
    u = url if "://" in url else "https://" + url
    try:
        h = urllib.parse.urlsplit(u.replace("{", "").replace("}", "")).hostname or ""
    except ValueError:
        return ""
    return h.lower() if "." in h else ""


def build_plan(pivots):
    plan = []
    for p in pivots:
        types = [t for t in p["entity_types"].split(",") if t] or ["unlabelled"]
        for t in types:
            e, basis = sample_for(p, t)
            conflict = (t != "unlabelled" and p["want"] in WANT_TYPES
                        and t not in WANT_TYPES[p["want"]])
            plan.append({"id": p["id"], "type": t, "entity": e, "basis": basis,
                         "host": host_of(p["url"]), "want": p["want"],
                         "key_env": p["key_env"], "collector": p["collector"],
                         "engine": p["engine"], "provenance": p["provenance"],
                         "gate_conflict": conflict})
    return plan


def shard_of(item, n):
    """Stable, and by HOST: two shards run side by side never share one."""
    key = item["host"] or item["id"]
    return zlib.crc32(key.encode("utf-8")) % n


# ── sanitizer reports ─────────────────────────────────────────────────────
_ASAN_HEAD = re.compile(r"ERROR: (AddressSanitizer|LeakSanitizer): (\S+)(.*)")
_UBSAN = re.compile(r"^(\S+?):(\d+):(\d+): runtime error: (.*)$")
_FRAME = re.compile(r"^\s*#(\d+) 0x[0-9a-f]+ (?:in )?(\S+)(?: (\S+))?")
_TREE = ("core/", "lib/", "collectors/", "main.c", "registry.c")   # under native/


def parse_sanitizer(text, max_frames=8):
    """-> [{tool, kind, detail, at, frames}] in report order. `at` is the first
    frame inside this tree (file:line), which is what a finding is filed by:
    the first frame of a heap-use-after-free is strlen."""
    out = []
    cur = None
    in_first_stack = False
    for ln in text.splitlines():
        m = _ASAN_HEAD.search(ln)
        u = None if m else _UBSAN.match(ln.strip())
        if m:
            cur = {"tool": m.group(1), "kind": m.group(2),
                   "detail": m.group(3).strip()[:200], "at": None, "frames": []}
            out.append(cur)
            in_first_stack = True
            continue
        if u:
            cur = {"tool": "UndefinedBehaviorSanitizer", "kind": "runtime-error",
                   "detail": u.group(4)[:200],
                   "at": "%s:%s" % (_rel(u.group(1)), u.group(2)), "frames": []}
            out.append(cur)
            in_first_stack = True
            continue
        if cur is None:
            continue
        f = _FRAME.match(ln)
        if f:
            if in_first_stack and len(cur["frames"]) < max_frames:
                loc = _rel(f.group(3) or "")
                cur["frames"].append("%s %s" % (f.group(2), loc))
                # In-tree means a path under native/ — the build passes them
                # RELATIVE (lib/jsonbig.h:88), main.c alone arrives absolute —
                # never one that merely contains "/lib/": libasan's frames do.
                # main.c is skipped: every stack ends there and none starts.
                if cur["at"] is None and loc.startswith(_TREE) \
                        and not loc.startswith("main.c"):
                    cur["at"] = re.sub(r":\d+$", "", loc) if loc.count(":") > 1 else loc
        elif cur["frames"] and not ln.strip():
            in_first_stack = False     # the alloc/free stacks follow; not kept
    return out


def _rel(path):
    i = path.find("/native/")
    return path[i + 8:] if i >= 0 else path


def san_is_ours(s):
    """A report that decides the line's class. A RECOVERABLE UBSan report
    inside vendored code (third_party/sqlite3.c's balance_nonroot) is kept on
    the line and listed in the summary, but the call went on to answer and
    the answer is what the line is about; an ASan report anywhere ended the
    process and always decides."""
    return not (s.get("tool") == "UndefinedBehaviorSanitizer"
                and (s.get("at") or "").startswith("third_party/"))


# ── one call ──────────────────────────────────────────────────────────────
_HEAD = re.compile(r"^service=(\S+) success=(\d) records=(-?\d+) notices=(-?\d+)$", re.M)
_RUNLINE = re.compile(r"^run: rc=(-?\d+) emitted=(\d+) refused=(\d+) hosts=(\d+) "
                      r"hosts_ok=(\d+)$", re.M)
_ERR = re.compile(r"^error=(\S+)$", re.M)
# the answering host's last status, from the --dispatch provenance line; the
# rejudge needs it to replay the refused-vs-empty rule (osint_rejudge)
_STATUS = re.compile(r'^outcome=\S+ provenance=.*?"http_status":(-?\d+)', re.M)
# the answer's shape (2026-12-11): `shape=<records>:<16 hex | ->`, the last line
_SHAPE = re.compile(r"^shape=(\d+):([0-9a-f]{16}|-)$", re.M)
SAMPLE_ROWS = 32          # relevance.h RELEV_SAMPLE_MAX: all the lexical step reads
FIELD_MAX = 6000
ANSWER_HEAD = 2000


def read_scratch(db, sid):
    """What the call left in ITS database: counts by record type, and the
    first rows whole. -> dict; "db_error" is set when the database could not
    be read — unreadable is not zero."""
    out = {"records": 0, "notices": 0, "by_type": {}, "rows": [], "fetch_log": None}
    try:
        con = sqlite3.connect("file:%s?mode=ro" % db, uri=True, timeout=20)
        for rt, n in con.execute(
                "SELECT COALESCE(record_type,''), COUNT(*) FROM intel_items "
                "WHERE source_id=? GROUP BY 1", (sid,)):
            out["by_type"][rt] = n
        out["records"], out["notices"] = are.db_rows_for(db, sid)
        cols = ["record_type", "title", "summary", "body", "properties",
                "sub_source_id", "link"]
        # notices first: there are few, and the verdict reads every one
        for where, lim in (("AND %s" % are._NOTICE_SQL, 12),
                           ("AND (record_type IS NULL OR NOT %s)" % are._NOTICE_SQL,
                            SAMPLE_ROWS)):
            for r in con.execute(
                    "SELECT %s FROM intel_items WHERE source_id=? %s ORDER BY rowid "
                    "LIMIT %d" % (",".join(cols), where, lim), (sid,)):
                row = {}
                for k, v in zip(cols, r):
                    if v is None or v == "":
                        continue
                    if isinstance(v, str) and len(v) > FIELD_MAX:
                        v = v[:FIELD_MAX]
                        row.setdefault("cut", []).append(k)
                    row[k] = v
                out["rows"].append(row)
        fl = con.execute("SELECT status, records_fetched, error FROM fetch_log "
                         "WHERE source_id=? ORDER BY id DESC LIMIT 1", (sid,)).fetchone()
        if fl:
            out["fetch_log"] = {"status": fl[0], "records": fl[1], "why": fl[2]}
        con.close()
    except Exception as e:
        out["db_error"] = "%s: %s" % (type(e).__name__, e)
    return out


def run_one(a, tmpl, item, slot):
    d = os.path.join(a.workdir, "slot%d" % slot)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    db = os.path.join(d, "t.db")
    shutil.copyfile(tmpl, db)
    env = san_env(log_path=os.path.join(d, "san"), leaks=a.leaks)
    env.update(JO_DB=db, JO_FTS_REBUILD="0")
    # The engine's own page brake (jo_page_max_for; audit_cycle_advance.py
    # uses it the same way). A keyword that matches 40,000 repository items is
    # a ninety-second walk under ASan that exercises the page-1 code path
    # forty times over; the row says it was cut, as a truncation notice.
    if a.page_max:
        env["JO_PAGE_MAX"] = str(a.page_max)
    # No embedding server is part of this measurement, and one left in the
    # caller's environment would turn a sweep line into a request to it.
    for k in ("JO_EMBED_URL", "JO_EMBED_QUERY_URL"):
        env.pop(k, None)
    argv = [a.bin, "--dispatch", item["id"], item["entity"]]
    if a.file_limit_blocks and os.path.exists("/bin/sh"):
        # `exec`, so the pid that is timed and killed is the binary itself
        # (audit_registry_emit.build_cmd explains the 14 GB WAL this is for).
        argv = ["/bin/sh", "-c", 'ulimit -f %d; exec "$0" "$@"' % a.file_limit_blocks] + argv
    rec = {k: item[k] for k in ("id", "type", "entity", "basis", "host", "want",
                                "collector", "engine", "provenance")}
    if item.get("asked_for"):
        rec["asked_for"] = item["asked_for"]
    rec["key_env"] = item["key_env"] if item["key_env"] != "-" else None
    rec["key_set"] = bool(rec["key_env"] and os.environ.get(rec["key_env"]))
    rec["gate_conflict"] = item["gate_conflict"]
    rec["page_max"] = a.page_max or None
    t0 = time.time()
    out = err = ""
    rec["timed_out"] = False
    try:
        p = subprocess.run(argv, capture_output=True, timeout=a.timeout, env=env,
                           cwd=NATIVE, stdin=subprocess.DEVNULL)
        out = p.stdout.decode("utf-8", "replace")
        err = p.stderr.decode("utf-8", "replace")
        rec["exit"] = p.returncode if p.returncode >= 0 else None
        rec["signal"] = (signal.Signals(-p.returncode).name if p.returncode < 0 else None)
    except subprocess.TimeoutExpired as e:
        rec["timed_out"] = True
        rec["exit"] = rec["signal"] = None
        out = (e.stdout or b"").decode("utf-8", "replace")
        err = (e.stderr or b"").decode("utf-8", "replace")
    rec["secs"] = round(time.time() - t0, 1)

    m, r, e = _HEAD.search(out), _RUNLINE.search(out), _ERR.search(out)
    rec["dispatch"] = None
    if m:
        rec["dispatch"] = {"success": m.group(2) == "1", "records": int(m.group(3)),
                           "notices": int(m.group(4)), "error": e.group(1) if e else None}
        if r:
            rec["dispatch"].update(rc=int(r.group(1)), emitted=int(r.group(2)),
                                   refused=int(r.group(3)), hosts=int(r.group(4)),
                                   hosts_ok=int(r.group(5)))
        st = _STATUS.search(out)
        if st:
            rec["dispatch"]["http_status"] = int(st.group(1))
        sh = _SHAPE.search(out)
        if sh:
            rec["dispatch"]["shape"] = sh.group(2) if sh.group(2) != "-" else None
            # the template table keys on the records the shape was taken over
            rec["dispatch"]["shape_records"] = int(sh.group(1))
        body = out[m.end():].lstrip("\n")
        rec["answer_head"] = body[:ANSWER_HEAD]
        rec["answer_bytes"] = len(body)
    san_text = ""
    for fn in sorted(os.listdir(d)):
        if fn.startswith("san."):
            san_text += open(os.path.join(d, fn), encoding="utf-8", errors="replace").read()
    # A report the runtime could not put in its log file (it died first) is on
    # stderr; read both rather than trust the option took.
    rec["sanitizer"] = parse_sanitizer(san_text + "\n" + err)
    rec["stored"] = read_scratch(db, item["id"])
    rec["stderr_tail"] = err[-1500:]
    rec["http_429"] = bool(re.search(r"\b429\b", err))
    rec["verdict"] = classify(rec)
    rec["flags"] = flags_for(rec)
    shutil.rmtree(d, ignore_errors=True)
    return rec


# ── the tool's own classes ────────────────────────────────────────────────
ERR_CLASS = {"needs_credential": "GATED", "fetch_failed": "FETCH_FAILED",
             "service_error": "SERVICE_ERROR", "no_data": "NO_DATA",
             "quarantined": "QUARANTINED", "not_a_pivot": "NOT_A_PIVOT",
             "not_implemented": "NOT_IMPLEMENTED",
             # core/result_judge.h (2026-12-07): records came back and none of
             # them was a finding — only links, the entity echoed, an error
             "not_obtained": "NOT_OBTAINED"}


def classify(rec, success=None, error=None):
    """One class per line. The first three are about the PROCESS and are never
    re-judged; the rest restate the dispatcher's verdict (`success`/`error`
    override the recorded one — that is what rejudge passes)."""
    if any(san_is_ours(s) for s in rec.get("sanitizer") or []):
        return "SANITIZER"
    if rec.get("signal"):
        return "CRASH"
    if rec.get("timed_out"):
        return "TIMEOUT"
    dp = rec.get("dispatch")
    if not dp:
        return "NO_ANSWER"           # the process exited before the dispatcher answered
    if success is None:
        success, error = dp["success"], dp.get("error")
    if success:
        return "DATA"
    cls = ERR_CLASS.get(error or "", "OTHER:%s" % error)
    # no_data having contacted NO host: the pivot was never asked. For a type
    # its card declares, that is the card and the handler disagreeing.
    if cls == "NO_DATA" and dp.get("hosts") == 0:
        return "NOT_ASKED"
    return cls


_ECHO = {"query", "endpoint", "entity", "entity_type", "request_url",
         "search_term", "searched", "q"}                    # core/relevance.c
_BOOKKEEPING = {"source", "source_id", "fetched_at", "retrieved_at", "checked_at",
                "timestamp", "note", "notice", "status", "type", "record_type",
                "service", "provider", "method", "disclaimer", "description",
                "success", "real_fetch"}


def _leaves(v, key=""):
    if isinstance(v, dict):
        for k, x in v.items():
            if k.lower() in _ECHO or k.lower() in _BOOKKEEPING:
                continue
            yield from _leaves(x, k)
    elif isinstance(v, list):
        for x in v:
            yield from _leaves(x, key)
    elif v not in (None, "", False, True):
        yield key, str(v)


def _payload(row):
    """body preferred, else properties: the payload dual_emit() captures."""
    try:
        return json.loads(row.get("body") or row.get("properties") or "")
    except ValueError:
        return None                  # not JSON (or cut): cannot say, so do not


def row_is_link_only(row, entity):
    """HEURISTIC. True when, with the request's own echo, bookkeeping keys and
    URLs removed, neither the row's payload nor its title says anything the
    caller did not send."""
    doc = _payload(row)
    if not isinstance(doc, (dict, list)):
        return False
    ent = entity.casefold()
    title = (row.get("title") or "").strip().casefold()
    if title and title != ent and not title.startswith(("http://", "https://")):
        return False                 # the title is the finding (a company name)
    for _, s in _leaves(doc):
        t = s.strip().casefold()
        if t.startswith(("http://", "https://")) or t == ent:
            continue
        return False
    return True


_SAYS_FAILED = re.compile(r"^\s*(invalid|not[ _-]?found|no (results?|records?|data|match(es)?)"
                          r"|error|fail(ed|ure)?|unknown|none)\b", re.I)


def row_says_failed(row):
    """HEURISTIC. The row's own payload reports that the lookup did not
    succeed ({"status":"INVALID"}) — an answer about the request, stored and
    counted as a record about the entity."""
    doc = _payload(row)
    if not isinstance(doc, dict):
        return False
    if doc.get("found") is False:        # {"found":false,"count":0,"breaches":[]}
        return True
    return any(isinstance(doc.get(k), str) and _SAYS_FAILED.match(doc[k])
               for k in ("status", "error", "result", "message"))


def flags_for(rec):
    fl = []
    dp = rec.get("dispatch") or {}
    if rec.get("gate_conflict"):
        fl.append("gate_conflict")
    if dp.get("success"):
        data = [r for r in rec["stored"].get("rows", [])
                if not _is_notice(r.get("record_type"))]
        if data and all(row_is_link_only(r, rec["entity"]) for r in data):
            fl.append("link_only")
        if data and all(row_says_failed(r) for r in data):
            fl.append("says_failed")
        if dp.get("hosts") == 0:
            fl.append("no_fetch")
    if dp and dp.get("refused"):
        fl.append("sink_refused")
    if rec["stored"].get("db_error"):
        fl.append("db_unreadable")
    if not dp.get("success") and _LOCAL_EGRESS.search(rec.get("stderr_tail") or ""):
        fl.append("local_egress")       # unmeasured from here, not a verdict
    if any(not san_is_ours(s) for s in rec.get("sanitizer") or []):
        fl.append("ubsan_vendored")
    return fl


def _is_notice(rt):
    """core/intel.c intel_item_is_notice(), plus the fetch-failure disclosure
    — the same rule audit_registry_emit._NOTICE_SQL states in SQL."""
    rt = rt or ""
    return (rt.startswith("collector-") and rt.endswith("-notice")
            and len(rt) >= 17) or rt == "collector-fetch-failure"


def reclass(recs):
    """The class and flags of every line, recomputed from what was RECORDED:
    they are functions of the line, so a sweep made by an older copy of this
    tool is read by today's rules without calling anything again."""
    for r in recs:
        if "stored" in r:
            r["verdict"], r["flags"] = classify(r), flags_for(r)
    return recs


# ── run ───────────────────────────────────────────────────────────────────
class HostQueue:
    """Hands out work so that one host has at most one call in flight and
    `gap` seconds between starts; a throttled host's gap doubles (cap 60 s)."""

    def __init__(self, items, gap_ms):
        self.gap = gap_ms / 1000.0
        self.q = collections.OrderedDict()
        for it in items:
            # a pivot with no host of its own is its own queue
            self.q.setdefault(it["host"] or "id:" + it["id"], collections.deque()).append(it)
        self.busy, self.next_at, self.gaps = set(), {}, {}
        self.cv = threading.Condition()

    def take(self):
        with self.cv:
            while True:
                if not self.q:
                    return None
                now, soonest = time.monotonic(), None
                for h, dq in self.q.items():
                    if h in self.busy:
                        continue
                    due = self.next_at.get(h, 0.0)
                    if due <= now:
                        it = dq.popleft()
                        if not dq:
                            del self.q[h]
                        self.busy.add(h)
                        return h, it
                    soonest = due if soonest is None else min(soonest, due)
                self.cv.wait(timeout=None if soonest is None
                             else max(0.01, soonest - now))

    def done(self, h, throttled):
        with self.cv:
            g = self.gaps.get(h, self.gap)
            if throttled:
                g = self.gaps[h] = min(max(g * 2, 1.0), 60.0)
            self.busy.discard(h)
            self.next_at[h] = time.monotonic() + g
            self.cv.notify_all()


# ── impossible entities (template probe) ──────────────────────────────────
# The first value of each pair is probe_hp_batch.py's --check-filter one where
# it has one (IMPOSSIBLE, one copy); the second differs in every character
# class a template could echo, so two template answers differ ONLY by the
# entity — which the shape blanks.
sys.path.insert(0, TOOLS)
try:
    from probe_hp_batch import IMPOSSIBLE as _PHB_IMPOSSIBLE   # noqa: E402
except Exception:                                            # pragma: no cover
    _PHB_IMPOSSIBLE = {"q": "zzqx9nonexistent7q", "qd": "99999999999999999",
                       "qn": "Zzqx9NonexistentEntity7Q"}
_IMP_WORD2 = "qzx7vkw2pmj9tfr4lhyd"


def impossible_pair(sample):
    """Two values that cannot exist, in the SHAPE of `sample` (so a shape gate
    that admits the sample admits them): an email stays an email, an IP an
    IP, a number a number of the same length, a name two words."""
    e = (sample or "").strip()
    w1 = _PHB_IMPOSSIBLE["q"]
    if re.fullmatch(r"[^@\s]+@[^@\s]+\.[a-z]{2,}", e, re.I):
        return (w1 + "@example.com", _IMP_WORD2 + "@example.com")
    if re.fullmatch(r"\d{1,3}(\.\d{1,3}){3}", e):
        return ("192.0.2.77", "198.51.100.211")            # RFC 5737 documentation
    if re.fullmatch(r"AS\d+", e, re.I):
        return ("AS4294967001", "AS4294967002")            # RFC 6996 private use
    if re.fullmatch(r"-?\d+(\.\d+)?,\s*-?\d+(\.\d+)?", e):
        return ("-48.8767,-123.3933", "-60.5,-140.25")      # open ocean
    if re.fullmatch(r"\+\d{7,15}", e):
        return ("+14155550199", "+14155550177")            # 555-01xx: fiction
    if re.fullmatch(r"\d+", e):
        n = len(e)
        return ("9" * n, ("8" * (n - 1) + "1") if n > 1 else "8")
    if re.fullmatch(r"10\.\d{4,9}/\S+", e):
        return ("10.99999/" + w1, "10.99999/" + _IMP_WORD2)
    if re.fullmatch(r"[0-9a-f]{6}", e, re.I):
        return ("f99991", "f99992")                         # >= 4 digits, as the gate wants
    if re.fullmatch(r"[0-9a-f]{32,64}", e, re.I):
        return ("f" * (len(e) - 1) + "1", "e" * (len(e) - 1) + "2")
    if re.fullmatch(r"(?=.*\.)[a-z0-9.-]+\.[a-z]{2,}", e, re.I) and " " not in e:
        return (w1 + ".com", _IMP_WORD2 + ".com")
    if " " in e:
        return ("Zzqx Nonexistentperson", "Qzxv Kwpmjtfrlhyd")
    return (w1, _IMP_WORD2)


def impossible_plan(plan, only_data_in=None):
    """Each (pivot, type) item as two calls, type `impossible1:<type>` and
    `impossible2:<type>`. With `only_data_in`, only the (id, type) lines that
    recorded sweep judged DATA — a template is a false finding, and a pivot
    that answered nothing cannot have been one."""
    keep = None
    if only_data_in:
        keep = set()
        for path in only_data_in:
            for r in reclass(load(path)):
                if r.get("verdict") == "DATA":
                    keep.add((r["id"], r["type"]))
    out = []
    for p in plan:
        if keep is not None and (p["id"], p["type"]) not in keep:
            continue
        for k, v in enumerate(impossible_pair(p["entity"]), 1):
            out.append(dict(p, type="impossible%d:%s" % (k, p["type"]), entity=v,
                            basis="impossible", asked_for=p["entity"]))
    return out


# A template answer is shown by records for BOTH impossible values and the
# same shape. Anything else is not one, and says why.
def template_verdict(a, b):
    """(verdict, why) for the two impossible-value lines of one pivot."""
    for r in (a, b):
        if r is None:
            return "UNMEASURED", "one of the two calls is missing"
        if r.get("verdict") in ("SANITIZER", "CRASH", "TIMEOUT", "NO_ANSWER"):
            return "UNMEASURED", "%s answered %s" % (r["entity"], r["verdict"])
    da, db = a["dispatch"], b["dispatch"]
    na, nb = da.get("emitted", 0), db.get("emitted", 0)
    if na == 0 or nb == 0:
        return "HONOURED", "an impossible value -> %s / %s records" % (na, nb)
    sa, sb = da.get("shape"), db.get("shape")
    if not sa or not sb:
        return "UNMEASURED", "a shape could not be taken (an unreadable record)"
    if sa == sb and da.get("shape_records") == db.get("shape_records"):
        return "TEMPLATE", ("%s and %s -> the same %d record(s), shape %s"
                            % (a["entity"], b["entity"], na, sa))
    return "ANSWERS_DIFFER", ("impossible values -> %d / %d records, shapes differ"
                              % (na, nb))


def cmd_template(a):
    recs = load(a.sweep)
    pairs = collections.defaultdict(dict)
    for r in recs:
        m = re.match(r"impossible([12]):(.*)$", r.get("type", ""))
        if m:
            pairs[(r["id"], m.group(2))][m.group(1)] = r
    rows, counts = [], collections.Counter()
    for (sid, typ), pr in sorted(pairs.items()):
        v, why = template_verdict(pr.get("1"), pr.get("2"))
        counts[v] += 1
        a1 = pr.get("1") or {}
        rows.append((sid, typ, v, why, a1.get("asked_for", ""),
                     ((a1.get("dispatch") or {}).get("shape_records") or 0),
                     ((a1.get("dispatch") or {}).get("shape") or "")))
        print("%s\t%s\t%s\t%s" % (sid, typ, v, why))
    sys.stderr.write("template probe: %d pivot(s): %s\n" % (len(rows), dict(counts)))
    if a.write:
        have = {}
        if os.path.exists(a.write):
            for ln in open(a.write, encoding="utf-8"):
                if ln.startswith("#") or ln.startswith("source_id\t") or not ln.strip():
                    continue
                f = ln.rstrip("\n").split("\t")
                have[(f[0], f[1], f[2])] = ln.rstrip("\n")
        for sid, typ, v, why, asked, n, sh in rows:
            if v == "TEMPLATE":
                have[(sid, str(n), sh)] = "\t".join(
                    [sid, str(n), sh, a.measured, "%s (type %s; real sample %s)" % (why, typ, asked)])
        with open(a.write, "w", encoding="utf-8") as fh:
            fh.write("# The answer a source gives for ANY entity, measured by asking two\n"
                     "# impossible entities (tools/audit-harness/pivot_sweep.py template).\n"
                     "# core/answer_template.h: a dispatch with exactly this (source,\n"
                     "# records, shape) is judged not_obtained, why `template`.\n"
                     "source_id\trecords\tshape\tmeasured\tevidence\n")
            for k in sorted(have):
                fh.write(have[k] + "\n")
        sys.stderr.write("wrote %d template(s) to %s\n" % (len(have), a.write))
    return 0


def done_keys(path):
    keys = set()
    if os.path.exists(path):
        for ln in open(path, encoding="utf-8"):
            try:
                r = json.loads(ln)
                keys.add((r["id"], r["type"]))
            except (ValueError, KeyError):
                pass             # a line cut by a kill is re-run, not trusted
    return keys


def cmd_run(a):
    pivots = list_pivots(a.bin)
    plan = build_plan(pivots)
    total = len(plan)
    if a.match:
        rx = re.compile(a.match)
        plan = [p for p in plan if rx.search(p["id"])]
    if a.only:
        want = set(a.only)
        plan = [p for p in plan if p["id"] in want]
        missing = want - {p["id"] for p in plan}
        if missing:
            raise SystemExit("not an entity pivot (per --list-pivots): %s"
                             % ", ".join(sorted(missing)))
    if a.impossible:
        plan = impossible_plan(plan, a.only_data_in)
    if a.probe_shapes:
        # second pass: the unlabelled pivots the recorded sweep never got to
        # ask, offered each shape in turn under type "shape:<name>"
        refused = {r["id"] for r in reclass(load(a.out))
                   if r.get("verdict") == "NOT_ASKED" and r.get("type") == "unlabelled"}
        plan = [dict(p, type="shape:" + name, entity=e, basis="probe")
                for p in plan if p["id"] in refused and p["type"] == "unlabelled"
                for name, e in PROBE_SHAPES.items()
                if want_ok(p["want"], e)]
        a.resume = True
    if a.shard:
        i, n = (int(x) for x in a.shard.split("/"))
        if not 1 <= i <= n:
            raise SystemExit("--shard i/n needs 1 <= i <= n")
        plan = [p for p in plan if shard_of(p, n) == i - 1]
    if a.limit:
        plan = plan[:a.limit]
    if a.resume and a.redo_stale and os.path.exists(a.out):
        asked = {(p["id"], p["type"]): p["entity"] for p in plan}
        keep = [r for r in load(a.out)
                if asked.get((r.get("id"), r.get("type")), r.get("entity")) == r.get("entity")]
        n_all = sum(1 for _ in open(a.out, encoding="utf-8"))
        with open(a.out + ".tmp", "w", encoding="utf-8") as fh:
            for r in keep:
                fh.write(json.dumps(r, ensure_ascii=False) + "\n")
        os.replace(a.out + ".tmp", a.out)
        sys.stderr.write("redo-stale: dropped %d recorded line(s) whose sample changed\n"
                         % (n_all - len(keep)))
    seen = done_keys(a.out) if a.resume else set()
    todo = [p for p in plan if (p["id"], p["type"]) not in seen]
    sys.stderr.write("pivot sweep: %d pivots, %d (pivot,type) calls in the registry; "
                     "%d selected, %d already recorded, %d to make\n"
                     % (len(pivots), total, len(plan), len(plan) - len(todo), len(todo)))
    if not todo:
        return 0
    a.workdir = a.workdir or tempfile.mkdtemp(prefix="jo_pivot_sweep.")
    os.makedirs(a.workdir, exist_ok=True)
    a.file_limit_blocks = jo_ulimit.file_limit_blocks(a.file_limit)
    tmpl = a.template
    if not tmpl:
        t0 = time.time()
        os.environ.update(san_env())            # the template is built by the same binary
        tmpl = are.warm_template(a.bin, os.path.join(a.workdir, "template.db"))
        sys.stderr.write("warm template: %s (%.0f MB, %.0fs)\n"
                         % (tmpl, os.path.getsize(tmpl) / 1e6, time.time() - t0))
    hq = HostQueue(todo, a.host_gap_ms)
    lock = threading.Lock()
    n_done = [0]
    counts = collections.Counter()
    fh = open(a.out, "a" if a.resume else "w", encoding="utf-8")

    def worker(slot):
        while True:
            got = hq.take()
            if got is None:
                return
            h, item = got
            try:
                rec = run_one(a, tmpl, item, slot)
            except Exception as e:               # the tool's fault, said as such
                rec = dict(item, verdict="TOOL_ERROR", flags=[],
                           tool_error="%s: %s" % (type(e).__name__, e))
            hq.done(h, bool(rec.get("http_429")))
            with lock:
                fh.write(json.dumps(rec, ensure_ascii=False) + "\n")
                fh.flush()
                n_done[0] += 1
                counts[rec["verdict"]] += 1
                if not a.quiet:
                    dp = rec.get("dispatch") or {}
                    sys.stderr.write("[%d/%d] %-34s %-10s %-13s rec=%-5s %5.1fs %s\n" % (
                        n_done[0], len(todo), rec["id"][:34], rec["type"], rec["verdict"],
                        dp.get("records", "-"), rec.get("secs", 0),
                        ",".join(rec.get("flags") or [])))

    threads = [threading.Thread(target=worker, args=(i,), daemon=True)
               for i in range(a.jobs)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    fh.close()
    if not a.keep_workdir:
        shutil.rmtree(a.workdir, ignore_errors=True)
    sys.stderr.write("made %d calls: %s\n" % (n_done[0], dict(counts.most_common())))
    return 0


# ── rejudge ───────────────────────────────────────────────────────────────
def load(path):
    out = []
    for ln in open(path, encoding="utf-8"):
        ln = ln.strip()
        if ln:
            try:
                out.append(json.loads(ln))
            except ValueError:
                pass
    return out


def replay_record(rec, key):
    """One osint_rejudge() input from a sweep line, or None when the line has
    no dispatcher answer to replay (a crash, a timeout)."""
    dp = rec.get("dispatch")
    if not dp or "rc" not in dp:
        return None
    items = []
    # A run that emitted nothing can still have left the dispatcher's own
    # after-the-fact disclosure in the database (sched_disclose_if_silent). It
    # was never one of the run's emits and is not replayed as one.
    if dp["emitted"] + dp["notices"] > 0:
        shown = collections.Counter()
        for r in rec["stored"].get("rows", []):
            items.append({k: r[k] for k in ("record_type", "title", "summary", "body",
                                            "properties", "sub_source_id") if k in r})
            shown[r.get("record_type", "")] += 1
        # the rows past the sample: the verdict reads their record type only
        for rt, n in rec["stored"].get("by_type", {}).items():
            if n > shown[rt]:
                items.append({"record_type": rt, "n": n - shown[rt]})
    out = {"key": key, "id": rec.get("id"), "entity": rec["entity"], "rc": dp["rc"],
           "hosts": dp["hosts"], "hosts_ok": dp["hosts_ok"], "items": items}
    if dp.get("http_status") is not None:
        out["http_status"] = dp["http_status"]
    return out


def rejudge(binpath, recs):
    """-> {index: verdict dict} for the lines that could be replayed."""
    inp = []
    for i, r in enumerate(recs):
        rp = replay_record(r, str(i))
        if rp:
            inp.append(json.dumps(rp, ensure_ascii=False))
    env = san_env()
    for k in ("JO_EMBED_URL", "JO_EMBED_QUERY_URL"):
        env.pop(k, None)
    p = subprocess.run([binpath, "--rejudge", "/dev/stdin"], input="\n".join(inp) + "\n",
                       capture_output=True, text=True, env=env, timeout=1800)
    out = {}
    for ln in p.stdout.splitlines():
        try:
            v = json.loads(ln)
            if "rejudge_error" not in v:
                out[int(v["key"])] = v
        except (ValueError, KeyError):
            pass
    if len(out) != len(inp):
        raise SystemExit("--rejudge answered %d of %d lines (exit %s); refusing to "
                         "report 'nothing changed' about answers it did not judge\n%s"
                         % (len(out), len(inp), p.returncode, (p.stderr or "")[-600:]))
    return out


def cmd_rejudge(a):
    recs = reclass(load(a.sweep))
    verdicts = rejudge(a.bin, recs)
    changed = collections.Counter()
    lex_miss = []
    outfh = open(a.out, "w", encoding="utf-8") if a.out else None
    n_fixed = 0
    for i, r in enumerate(recs):
        v = verdicts.get(i)
        if v is None:
            n_fixed += 1
            new = r.get("verdict")
        else:
            new = classify(r, bool(v.get("success")), v.get("error"))
            lx = v.get("lexical")
            if lx and lx["carrying"] == 0:
                lex_miss.append((r["id"], r["type"], r["entity"], lx["sampled"],
                                 v.get("records")))
        if new != r.get("verdict"):
            changed[(r.get("verdict"), new)] += 1
            dp = r.get("dispatch") or {}
            print("CHANGED\t%s\t%s\t%s -> %s\twas success=%s error=%s; now success=%s error=%s"
                  % (r["id"], r["type"], r.get("verdict"), new, dp.get("success"),
                     dp.get("error"), v and v.get("success"), v and v.get("error")))
        if outfh:
            outfh.write(json.dumps(dict(r, rejudged=v, verdict_now=new),
                                   ensure_ascii=False) + "\n")
    if outfh:
        outfh.close()
    if a.lexical:
        for row in lex_miss:
            print("LEXICAL_MISS\t%s\t%s\t%r\tnone of the first %d of %s records carry "
                  "the entity (a count, not relevance-suspect)" % row)
    print("rejudged %d recorded answers (%d lines have no dispatcher answer to replay: "
          "crash, timeout or sanitizer abort); %d changed%s; %d with no sampled record "
          "carrying the entity%s"
          % (len(verdicts), n_fixed, sum(changed.values()),
             "".join(" [%s -> %s: %d]" % (o, n, c) for (o, n), c in changed.most_common()),
             len(lex_miss), "" if a.lexical else " (--lexical lists them)"))
    return 0


# ── summary ───────────────────────────────────────────────────────────────
TSV_COLS = ["id", "type", "entity", "basis", "verdict", "flags", "records", "notices",
            "stored", "hosts", "hosts_ok", "secs", "key_env", "sanitizer_at", "error"]


def write_tsv(recs, path):
    """One row per call — the sweep as a table for docs/, without the rows."""
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\t".join(TSV_COLS) + "\n")
        for r in sorted(recs, key=lambda r: (r["id"], r["type"])):
            dp = r.get("dispatch") or {}
            san = sorted({"%s@%s" % (s["kind"], s.get("at")) for s in r.get("sanitizer") or []})
            row = [r["id"], r["type"], r["entity"], r.get("basis", ""), r.get("verdict", ""),
                   ",".join(r.get("flags") or []), dp.get("records", ""),
                   dp.get("notices", ""), (r.get("stored") or {}).get("records", ""),
                   dp.get("hosts", ""), dp.get("hosts_ok", ""), r.get("secs", ""),
                   r.get("key_env") or "", ";".join(san), dp.get("error") or ""]
            fh.write("\t".join(str(x).replace("\t", " ") for x in row) + "\n")


def cmd_summary(a):
    allrecs = reclass(load(a.sweep))
    if a.tsv:
        write_tsv(allrecs, a.tsv)
    # the shape probes are a second question about pivots already counted
    probes = [r for r in allrecs if r["type"].startswith("shape:")]
    recs = [r for r in allrecs if not r["type"].startswith("shape:")]
    by = collections.Counter(r.get("verdict") for r in recs)
    pivots = {r["id"] for r in recs}
    print("%d calls over %d pivots" % (len(recs), len(pivots)))
    for v, n in by.most_common():
        print("  %-14s %d" % (v, n))
    finds = collections.OrderedDict()
    for r in recs:
        for s in r.get("sanitizer") or []:
            k = (s["tool"], s["kind"], s.get("at") or (s["frames"][0] if s["frames"] else "?"))
            finds.setdefault(k, {"detail": s["detail"], "frames": s["frames"], "ids": []})
            finds[k]["ids"].append("%s(%s)" % (r["id"], r["entity"]))
    print("\nsanitizer findings: %d distinct (by first in-tree frame)" % len(finds))
    for (tool, kind, at), f in finds.items():
        print("  %s %s at %s  x%d  %s" % (tool.replace("Sanitizer", "San"), kind, at,
                                          len(f["ids"]), f["detail"]))
        print("      e.g. %s" % ", ".join(f["ids"][:3]))
        for fr in f["frames"][:5]:
            print("      %s" % fr)
    eg = collections.Counter(r["verdict"] for r in recs
                             if "local_egress" in (r.get("flags") or []))
    print("\nfailed on THIS side of the wire (local_egress; unmeasured, not a "
          "verdict on the source): %d %s" % (sum(eg.values()), dict(eg)))
    lists = [
        ("crashed, hung or died with no sanitizer report",
         lambda r: r.get("verdict") in ("CRASH", "TIMEOUT", "NO_ANSWER", "TOOL_ERROR")),
        ("success, every sampled record link-only (heuristic)",
         lambda r: "link_only" in (r.get("flags") or [])),
        ("success, every sampled record says the lookup failed (heuristic)",
         lambda r: "says_failed" in (r.get("flags") or [])),
        ("success having contacted no HTTP host (heuristic: local, DNS, or static)",
         lambda r: "no_fetch" in (r.get("flags") or [])),
        ("card declares a type its shape gate cannot admit",
         lambda r: "gate_conflict" in (r.get("flags") or [])),
        ("card declares the type; the pivot made no request for it",
         lambda r: r.get("verdict") == "NOT_ASKED" and r.get("type") != "unlabelled"),
        ("unlabelled, and the sample made no request (the card says nothing; "
         "neither did a word or a number)",
         lambda r: r.get("verdict") == "NOT_ASKED" and r.get("type") == "unlabelled"),
    ]
    if probes:
        took = collections.OrderedDict()
        for r in probes:
            took.setdefault(r["id"], [])
            if r.get("verdict") != "NOT_ASKED":
                took[r["id"]].append("%s=%s" % (r["type"][6:], r.get("verdict")))
        some = [(i, t) for i, t in took.items() if t]
        print("\nshape probes: %d unlabelled pivots that refused their sample were offered "
              "%d shapes; %d made a request for at least one, %d for none"
              % (len(took), len(PROBE_SHAPES), len(some), len(took) - len(some)))
        for i, t in some[:a.max_list]:
            print("  %-36s %s" % (i, " ".join(t)))
        none = [i for i, t in took.items() if not t]
        if none:
            print("  none: %s" % ", ".join(none))
        ps = collections.Counter(tuple(sorted({(s["tool"], s["kind"], s.get("at"))
                                 for s in r.get("sanitizer") or [] if san_is_ours(s)}))
                                 for r in probes)
        ps.pop((), None)
        print("  sanitizer findings in the probe pass: %s" % (dict(ps) or "none"))
    for title, pred in lists:
        hit = [r for r in recs if pred(r)]
        print("\n%s: %d" % (title, len(hit)))
        for r in hit[:a.max_list]:
            print("  %-36s %-10s %-22r %s %s" % (r["id"], r["type"], r["entity"],
                                                r.get("verdict"), r.get("provenance", "")))
        if len(hit) > a.max_list:
            print("  … %d more (--max-list)" % (len(hit) - a.max_list))
    return 0


def cmd_plan(a):
    plan = build_plan(list_pivots(a.bin))
    print("id\ttype\tentity\tbasis\thost\twant\tkey_env\tgate_conflict")
    for p in plan:
        print("\t".join([p["id"], p["type"], p["entity"], p["basis"], p["host"],
                         p["want"], p["key_env"], "1" if p["gate_conflict"] else "0"]))
    return 0


# ── self-test (offline) ───────────────────────────────────────────────────
def self_test():
    bad = []

    def check(label, got, want):
        if got != want:
            bad.append("%s: got %r, want %r" % (label, got, want))

    # 1. every sample passes the shape gate it is the sample FOR
    for w, e in WANT_SAMPLE.items():
        check("WANT_SAMPLE[%s] passes its own gate" % w, want_ok(w, e), True)
    check("a name is not a domain", want_ok("domain", "Linus Torvalds"), False)
    check("a name is not numeric", want_ok("numeric", "Toyota"), False)
    # 2. PARAM_SAMPLE agrees with THE parameter table (core/route_types.c
    #    RT_PARAMS) read through the one router -> card mapping
    #    (route_card_bits) — since 2026-12-13 the card has no table of its own
    src = open(os.path.join(NATIVE, "core", "route_types.c"), encoding="utf-8").read()
    body = re.search(r"unsigned route_card_bits\(unsigned rt, int any\) \{(.*?)\n\}", src, re.S)
    to_card = {}
    for rts, et in re.findall(r"if \(rt & \(?([A-Z_ |]+?)\)?\) m \|= SC_ET_([A-Z_]+);",
                              body.group(1) if body else ""):
        for rt in re.findall(r"RT_[A-Z_]+", rts):
            to_card.setdefault(rt, set()).add(et.lower())
    check("the router -> card mapping was found", len(to_card) >= 12, True)
    table = {}
    for name, bits in re.findall(r'\{\s*"([a-z0-9]+)",\s*([A-Z_ |0]+?),\s*(?:0|TXT)\s*\}', src):
        table[name] = set().union(*(to_card.get(rt, set())
                                    for rt in re.findall(r"RT_[A-Z_]+", bits)))
    check("the parameter table was found", len(table) > 100, True)
    for k, (t, _) in PARAM_SAMPLE.items():
        check("PARAM_SAMPLE[%s] maps to %s" % (k, t), t in table.get(k, set()), True)
    card_types = set().union(*to_card.values()) | (
        {"text"} if body and "SC_ET_TEXT" in body.group(1) else set())
    check("every card type has a sample", sorted(TYPE_SAMPLE), sorted(card_types))
    # 2b. ROUTE_SAMPLE speaks core/route_types.c's vocabulary, and each value
    #     passes the gate of the shape it stands for
    rsrc = open(os.path.join(NATIVE, "core", "route_types.c"), encoding="utf-8").read()
    m = re.search(r"RT_NAMES\[RT_COUNT\] = \{(.*?)\};", rsrc, re.S)
    names = set(re.findall(r'"([a-z_]+)"', m.group(1))) if m else set()
    check("route type names found", len(names) >= 26, True)
    for t in ROUTE_SAMPLE:
        check("ROUTE_SAMPLE[%s] is a route type" % t, t in names, True)
    for t in ("ip", "domain", "email", "asn", "hash"):
        check("ROUTE_SAMPLE[%s] passes its gate" % t, want_ok(t, ROUTE_SAMPLE[t]), True)
    # 3. the sample a row is asked with
    piv = {"id": "X", "want": "any", "provenance": "", "url": "https://x.example/{q}",
           "route_types": "package", "route_sample": "serde"}
    check("the row's own sample first", sample_for(piv, "unlabelled"), ("serde", "label:sample"))
    piv = {"id": "X", "want": "ip", "provenance": "", "route_types": "", "route_sample": "serde"}
    check("an own sample that fails the gate is not asked",
          sample_for(piv, "unlabelled"), ("8.8.8.8", "want:ip"))
    piv = {"id": "X", "want": "any", "provenance": "", "url": "https://x.example/{q}",
           "route_types": "ip|domain", "route_sample": ""}
    check("a label's type sample", sample_for(piv, "unlabelled"), ("8.8.8.8", "label:ip"))
    piv = {"id": "X", "want": "numeric", "provenance": "param:imo"}
    check("param beats type", sample_for(piv, "vessel"), ("9074729", "param:imo"))
    piv = {"id": "X", "want": "numeric", "provenance": "param:company"}
    check("gate beats a name", sample_for(piv, "company"), ("320193", "want:numeric"))
    piv = {"id": "X", "want": "any", "provenance": "param:regon",
           "url": "https://x.example/api?regon={qd}"}
    check("a name for a digit token", sample_for(piv, "company"), ("320193", "token:qd"))
    piv = {"id": "X_BY_ORG", "want": "any", "provenance": "",
           "url": "https://x.example/api/org/{qd}/nets"}
    check("digit token", sample_for(piv, "unlabelled"), ("320193", "token:qd"))
    piv = {"id": "NVD_CVE_LOOKUP", "want": "-", "provenance": ""}
    check("id hint", sample_for(piv, "unlabelled"), ("CVE-2021-44228", "id-hint"))
    piv = {"id": "IN_IP_INDIA_PATENTS", "want": "-", "provenance": ""}
    check("IP as intellectual property is a word", sample_for(piv, "unlabelled"),
          (KEYWORD, "keyword"))
    plan = build_plan([{"id": "H", "entity_types": "person", "provenance": "param:author",
                        "want": "hash", "key_env": "-", "collector": "t", "engine": "hpengine",
                        "url": "https://api.example.org/x?author={q}"}])
    check("gate conflict", (plan[0]["gate_conflict"], plan[0]["host"]),
          (True, "api.example.org"))
    # 4. shards are by host, stable, and a partition
    its = [{"id": "A%d" % i, "host": "h%d.example" % (i % 7)} for i in range(50)]
    parts = [[x for x in its if shard_of(x, 3) == k] for k in range(3)]
    check("shards partition", sum(len(p) for p in parts), 50)
    hosts = [set(x["host"] for x in p) for p in parts]
    check("no host in two shards", len(hosts[0] & hosts[1] | hosts[0] & hosts[2]
                                       | hosts[1] & hosts[2]), 0)
    # 5. sanitizer reports: ASan filed by the first IN-TREE frame, UBSan by its line
    asan = """=================================================================
==4242==ERROR: AddressSanitizer: heap-use-after-free on address 0x60300000eff0 at pc 0x7f
READ of size 5 at 0x60300000eff0 thread T0
    #0 0x7f1 in strlen (/usr/lib/libasan.so.8+0x5d0)
    #1 0x55a in cJSON_strdup third_party/cJSON.c:210
    #2 0x55b in run_ip collectors/sources/ip_rep.c:88:7
    #3 0x55c in dispatch_impl core/osint_dispatch.c:1100
    #4 0x55e in main /home/u/jo/native/main.c:435

0x60300000eff0 is located 0 bytes inside of 20-byte region
freed by thread T0 here:
    #0 0x7f2 in free (/usr/lib/libasan.so.8)
    #1 0x55d in cJSON_Delete /home/u/jo/native/third_party/cJSON.c:260
SUMMARY: AddressSanitizer: heap-use-after-free
"""
    rep = parse_sanitizer(asan)
    check("asan: one report", len(rep), 1)
    check("asan: kind", rep[0]["kind"], "heap-use-after-free")
    check("asan: filed at the first in-tree frame", rep[0]["at"],
          "collectors/sources/ip_rep.c:88")
    check("asan: the free stack is not kept", len(rep[0]["frames"]), 5)
    ub = ("/home/u/jo/native/lib/hpengine.c:1203:17: runtime error: left shift of "
          "negative value -1\n    #0 0x55 in hp_x /home/u/jo/native/lib/hpengine.c:1203\n")
    rep = parse_sanitizer(ub)
    check("ubsan", (rep[0]["kind"], rep[0]["at"]), ("runtime-error", "lib/hpengine.c:1203"))
    check("clean log", parse_sanitizer("[osint] X(y) success=1 emit=3\n"), [])
    # 6. classes
    base = {"sanitizer": [], "signal": None, "timed_out": False, "entity": "github.com",
            "stored": {"rows": []}, "gate_conflict": False}

    def rec(**kw):
        return dict(base, **kw)
    dp = {"success": False, "error": "no_data", "hosts": 1, "refused": 0}
    check("no_data", classify(rec(dispatch=dp)), "NO_DATA")
    check("not asked", classify(rec(dispatch=dict(dp, hosts=0))), "NOT_ASKED")
    check("gated", classify(rec(dispatch=dict(dp, error="needs_credential"))), "GATED")
    check("sanitizer outranks data", classify(rec(dispatch=dict(dp, success=True),
          sanitizer=[{"kind": "x"}])), "SANITIZER")
    vend = {"tool": "UndefinedBehaviorSanitizer", "kind": "runtime-error",
            "at": "third_party/sqlite3.c:79460"}
    check("recoverable UBSan in vendored code does not decide the class",
          classify(rec(dispatch=dict(dp, success=True), sanitizer=[vend])), "DATA")
    check("…an ASan report there does", classify(rec(dispatch=None, sanitizer=[
        dict(vend, tool="AddressSanitizer")])), "SANITIZER")
    check("crash", classify(rec(dispatch=None, signal="SIGSEGV")), "CRASH")
    check("no answer", classify(rec(dispatch=None)), "NO_ANSWER")
    check("rejudge overrides", classify(rec(dispatch=dp), True, None), "DATA")
    # 7. link-only is about the payload, never the echo
    ent = "github.com"
    check("link only", row_is_link_only({"properties": json.dumps(
        {"query": ent, "url": "https://x.example/s?q=github.com", "source": "X"})}, ent), True)
    check("a finding", row_is_link_only({"properties": json.dumps(
        {"query": ent, "registrar": "MarkMonitor"})}, ent), False)
    check("a title that is not the entity is the finding", row_is_link_only(
        {"title": "TOYOTA LIMITED", "properties": json.dumps({"href": "https://a.example"})},
        "Toyota"), False)
    check("body outranks properties", row_is_link_only(
        {"body": json.dumps({"registrar": "X"}), "properties": json.dumps({"entity": ent})},
        ent), False)
    check("cut JSON cannot be judged", row_is_link_only({"properties": "{\"a\":"}, ent), False)
    check("says failed", row_says_failed({"properties": json.dumps(
        {"status": "INVALID", "query": "Toyota"})}), True)
    check("found:false says failed", row_says_failed({"body": json.dumps(
        {"found": False, "count": 0, "breaches": []})}), True)
    check("says ok", row_says_failed({"properties": json.dumps(
        {"status": "active", "name": "x"})}), False)
    r = rec(dispatch=dict(dp, success=True, hosts=0), stored={"rows": [
        {"record_type": "collector-truncation-notice", "properties": "{\"n\":1}"},
        {"record_type": "record", "properties": json.dumps({"link": "https://a.example"})}]})
    check("flags", flags_for(r), ["link_only", "no_fetch"])
    r = rec(dispatch=dict(dp, error="service_error"),
            stderr_tail="[http] https://x: Recv failure: Connection reset by peer")
    check("local egress is flagged", flags_for(r), ["local_egress"])
    # 8. a replay: sample rows whole, the rest as a count per type
    r = rec(dispatch={"success": True, "error": None, "rc": 0, "emitted": 40, "notices": 1,
                      "hosts": 1, "hosts_ok": 1},
            stored={"by_type": {"record": 40, "collector-truncation-notice": 1},
                    "rows": [{"record_type": "collector-truncation-notice", "title": "cut"},
                             {"record_type": "record", "title": "a"},
                             {"record_type": "record", "title": "b", "link": "https://x"}]})
    rp = replay_record(r, "7")
    check("replay items", [(i.get("record_type"), i.get("n")) for i in rp["items"]],
          [("collector-truncation-notice", None), ("record", None), ("record", None),
           ("record", 38)])
    check("replay carries no link", "link" in rp["items"][2], False)
    r["dispatch"].update(emitted=0, notices=0)
    check("a silent run's disclosure is not replayed", replay_record(r, "7")["items"], [])
    check("nothing to replay", replay_record(rec(dispatch=None), "1"), None)
    # 9. one call in flight per host, the gap honoured
    hq = HostQueue([{"id": "a", "host": "h"}, {"id": "b", "host": "h"},
                    {"id": "c", "host": ""}], 50)
    h1, i1 = hq.take()
    h2, i2 = hq.take()
    check("second take skips the busy host", (i1["id"], i2["id"]), ("a", "c"))
    t0 = time.monotonic()
    hq.done(h1, False)
    hq.done(h2, False)
    _, i3 = hq.take()
    check("then the host's next", i3["id"], "b")
    check("after its gap", time.monotonic() - t0 >= 0.045, True)

    # 3. the template probe (2026-12-11)
    for smp in ("test@example.com", "8.8.8.8", "AS15169", "35.6812,139.7671",
                "+14155550132", "9074729", "10.1038/nature12373", "3c6444",
                "github.com", "Linus Torvalds", "Toyota"):
        i1, i2 = impossible_pair(smp)
        check("impossible pair for %s differs" % smp, i1 != i2, True)
        for w in WANT_SAMPLE:
            if want_ok(w, smp):
                check("impossible %s keeps %s's gate %s" % (i1, smp, w), want_ok(w, i1), True)
    check("an email stays an email", impossible_pair("test@example.com")[1],
          "qzx7vkw2pmj9tfr4lhyd@example.com")
    def tl(ent, n, sh, verdict="DATA"):
        return {"entity": ent, "verdict": verdict,
                "dispatch": {"emitted": n, "shape": sh, "shape_records": n}}
    check("same shape, records -> TEMPLATE",
          template_verdict(tl("a", 2, "00ff"), tl("b", 2, "00ff"))[0], "TEMPLATE")
    check("no records -> HONOURED",
          template_verdict(tl("a", 0, None, "NO_DATA"), tl("b", 2, "00ff"))[0], "HONOURED")
    check("different shapes -> ANSWERS_DIFFER",
          template_verdict(tl("a", 2, "00ff"), tl("b", 2, "00fe"))[0], "ANSWERS_DIFFER")
    check("a crash -> UNMEASURED",
          template_verdict(tl("a", 2, "00ff", "CRASH"), tl("b", 2, "00ff"))[0], "UNMEASURED")
    check("an unreadable shape -> UNMEASURED",
          template_verdict(tl("a", 2, None), tl("b", 2, None))[0], "UNMEASURED")
    check("the shape line is parsed",
          _SHAPE.search("x\nshape=2:00000000000000ff\n").group(2), "00000000000000ff")

    if bad:
        print("pivot_sweep self-test FAILED:")
        for b in bad:
            print("  " + b)
        return 1
    print("pivot_sweep self-test: ok")
    return 0


def main():
    if "--self-test" in sys.argv[1:]:
        return self_test()
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("plan", help="print the (pivot, type, entity) work list")
    p.add_argument("--bin", required=True)
    p = sub.add_parser("run", help="make the calls")
    p.add_argument("--bin", required=True, help="the sanitized binary (make sweep-san)")
    p.add_argument("--out", required=True)
    p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--timeout", type=int, default=120, help="seconds per call")
    p.add_argument("--host-gap-ms", type=int, default=1000)
    p.add_argument("--shard", help="i/n — by upstream host")
    p.add_argument("--match", help="regex over pivot ids")
    p.add_argument("--only", nargs="+")
    p.add_argument("--limit", type=int, default=0)
    p.add_argument("--resume", action="store_true",
                   help="append, skipping (id,type) already in --out")
    p.add_argument("--template", help="reuse this warm template DB")
    p.add_argument("--workdir", help="scratch directory (default: a new temp dir)")
    p.add_argument("--keep-workdir", action="store_true")
    p.add_argument("--file-limit", type=int, default=512, help="MB a call may write")
    p.add_argument("--page-max", type=int, default=3,
                   help="JO_PAGE_MAX for each call (0 = the row's own ceiling)")
    p.add_argument("--leaks", action="store_true", help="detect_leaks=1 (noisy)")
    p.add_argument("--quiet", action="store_true")
    p.add_argument("--probe-shapes", action="store_true",
                   help="second pass over --out: offer each unlabelled pivot that made "
                        "no request for its sample one value of every PROBE_SHAPES shape")
    p.add_argument("--redo-stale", action="store_true",
                   help="with --resume: call again any (id,type) whose recorded entity "
                        "is not the one today's plan would ask (a changed sample table)")
    p.add_argument("--impossible", action="store_true",
                   help="call each selected pivot with two impossible values in its "
                        "sample's shape (types impossible1:/impossible2:), for `template`")
    p.add_argument("--only-data-in", nargs="+",
                   help="with --impossible: only the (id, type) lines these recorded "
                        "sweeps judged DATA")
    p = sub.add_parser("template", help="which pivots answer a page template")
    p.add_argument("sweep", help="a `run --impossible` output")
    p.add_argument("--write", help="merge the TEMPLATE rows into this table "
                                   "(native/data/answer-templates.tsv)")
    p.add_argument("--measured", default=time.strftime("%Y-%m-%d"),
                   help="the date written beside each row")
    p = sub.add_parser("rejudge", help="replay a recorded sweep offline")
    p.add_argument("sweep")
    p.add_argument("--bin", required=True, help="any current build; it runs no source")
    p.add_argument("--out", help="write each line with its new verdict")
    p.add_argument("--lexical", action="store_true",
                   help="list the answers none of whose sampled records carry the entity")
    p = sub.add_parser("summary", help="outcome classes and findings")
    p.add_argument("sweep")
    p.add_argument("--max-list", type=int, default=40)
    p.add_argument("--tsv", help="also write one row per call to this file")
    a = ap.parse_args()
    return {"plan": cmd_plan, "run": cmd_run, "rejudge": cmd_rejudge,
            "summary": cmd_summary, "template": cmd_template}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
