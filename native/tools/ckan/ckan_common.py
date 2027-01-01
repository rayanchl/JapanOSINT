#!/usr/bin/env python3
"""Shared pieces of the CKAN datastore tooling (batches 75-83). README.md has
the pipeline; this module holds what more than one step needs:

  * the work directory (CKAN_WORKDIR, default ./ckan-work) that every step
    reads and writes, so a run can be resumed or extended later;
  * the one request path: tools/jo_http.py (the engine's agent and Accept for
    the host, tools/jo_tls.py's verifying context) behind a per-host pacer;
  * the registered tables, read back out of the generated C files;
  * the title-column picker, the record digest and the scanner-payload pattern.
"""
import collections
import glob
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
NATIVE = os.path.dirname(TOOLS)
REPO = os.path.dirname(NATIVE)
TABLE_DIR = os.path.join(NATIVE, "collectors", "pivot", "table")
sys.path.insert(0, TOOLS)
import jo_http  # noqa: E402

# Two hostnames that answer for the same portal: the registry keeps the first.
CANON = {"https://www.data.qld.gov.au": "https://data.qld.gov.au",
         "https://ckan.publishing.service.gov.uk": "https://data.gov.uk"}

# One request per host per gap (milliseconds) across all threads; a 429 or a
# Retry-After widens that host's gap (jo_http.Pacer).
PACER = jo_http.Pacer(int(os.environ.get("CKAN_GAP_MS", "250")))


def workdir():
    d = os.environ.get("CKAN_WORKDIR") or os.path.join(os.getcwd(), "ckan-work")
    os.makedirs(d, exist_ok=True)
    return d


def wpath(name):
    return os.path.join(workdir(), name)


def get_result(url, timeout=60):
    """The `result` of a CKAN action. An HTTP error raises
    urllib.error.HTTPError; `success: false` raises RuntimeError: a refusal is
    never read as an empty table."""
    _st, _ct, raw, _h = jo_http.request(url, timeout=timeout, pacer=PACER, mode="json")
    d = json.loads(raw)
    if not isinstance(d, dict) or not d.get("success", False) or "result" not in d:
        raise RuntimeError("CKAN answered without success: %s" % raw[:120])
    return d["result"]


def datastore_url(base, rid, limit=100, offset=0, desc=False):
    return "%s/api/3/action/datastore_search?resource_id=%s&limit=%d&offset=%d&sort=_id%%20%s" % (
        base, rid, limit, offset, "desc" if desc else "asc")


def row_id(batch, base, rid):
    """The registry id of a table: JO<batch>_CKAN_<sha1(host/resource)[:10]>."""
    host = base.split("//", 1)[1]
    return "JO%s_CKAN_%s" % (batch, hashlib.sha1(("%s/%s" % (host, rid)).encode()).hexdigest()[:10].upper())


def read_jsonl_last(path, key="id"):
    """id -> the LAST line for that id, so a later retry overrides an earlier
    failure. Unreadable lines (a run cut mid-write) are skipped."""
    out = {}
    if not os.path.exists(path):
        return out
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            try:
                o = json.loads(line)
            except ValueError:
                continue
            out[o[key]] = o
    return out


_ROW = re.compile(
    r'\{ \.id = "(JO(\d+)_CKAN_[0-9A-F]+)", \.name = "((?:[^"\\]|\\.)*)".*?'
    r'\.portal = "([^"]+)".*?resource_id=([^&"]+).*?'
    r'\.description = "(?:[^"\\]|\\.)*?: ([\d,]+) rows when probed', re.S)


def registered_tables(table_dir=TABLE_DIR):
    """Every registered CKAN datastore row in hp3b*_ckan_*.c:
    dicts with id, batch, name, base, rid, rows (declared when probed), file."""
    out = []
    for f in sorted(glob.glob(os.path.join(table_dir, "hp3b*_ckan_*.c"))):
        with open(f, encoding="utf-8") as fh:
            text = fh.read()
        for m in _ROW.finditer(text):
            i, b, name, portal, rid, rows = m.groups()
            out.append(dict(id=i, batch=int(b), name=name, base=portal.rstrip("/"),
                            rid=rid, rows=int(rows.replace(",", "")), file=f))
    return out


# Any registered row anywhere in the collector tree that names a datastore
# resource: batches 64-67 (`hp3b6*_ckands.c`) and hand-picked tables in other
# files read the same resources with other limits, so the URL lint does not
# see them as the same endpoint. Batch 92 first carried three such tables.
_ANY_RID = re.compile(r'"(https?://[^/"]+)[^"]*?/datastore_search(?:_sql)?\?[^"]*?resource_id=([0-9A-Za-z_-]+)')
COLLECTORS_DIR = os.path.join(NATIVE, "collectors")


def registered_rids_anywhere(root=COLLECTORS_DIR):
    """{(base, rid): [file, ...]} for every datastore resource any collector
    source names, whatever its batch, limit or row shape."""
    out = collections.defaultdict(list)
    for dp, _, fs in os.walk(root):
        for fn in fs:
            if not fn.endswith(".c"):
                continue
            f = os.path.join(dp, fn)
            with open(f, encoding="utf-8", errors="replace") as fh:
                text = fh.read()
            if "datastore_search" not in text:
                continue
            for m in _ANY_RID.finditer(text):
                base = CANON.get(m.group(1).rstrip("/"), m.group(1).rstrip("/"))
                if f not in out[(base, m.group(2))]:
                    out[(base, m.group(2))].append(f)
    return out


NAME = re.compile(r"(name|title|label|descri|nombre|nom$|titre|subject|agency|facility|business"
                  r"|company|organi[sz]ation|street|address|名称|名)", re.I)


def pick_title(recs):
    """The column that best names a record, measured on the records given:
    present on 80% of them, mostly letters, not URLs or dates, median length
    3-160, distinct on 30% or more; a name-like column wins ties. '' if none."""
    if not recs:
        return ""
    keys = [k for k in recs[0].keys() if not k.startswith("_") and not re.search(r'[,+"\;|.]', k)]
    best = None
    for pos, k in enumerate(keys):
        s = [r.get(k).strip() for r in recs if isinstance(r.get(k), str) and r.get(k).strip()]
        if len(s) < 0.8 * len(recs):
            continue
        if sum(1 for v in s if re.search(r"[^\W\d_]", v)) < 0.9 * len(s):
            continue
        if sum(1 for v in s if re.match(r"https?://", v) or re.match(r"^\d{4}-\d\d-\d\d", v)) > 0.2 * len(s):
            continue
        med = sorted(len(v) for v in s)[len(s) // 2]
        if med < 3 or med > 160:
            continue
        d = len(set(s)) / len(s)
        if d < 0.3 and len(recs) >= 5:
            continue
        sc = d + (1.0 if NAME.search(k) else 0) - 0.01 * pos
        if best is None or sc > best[0]:
            best = (sc, k)
    return best[1] if best else ""


_NOT_A_NAME = re.compile(r"都道府県|市区町村|地方公共団体|コード|番号|年月日|日付|(^|[ _])(id|code|cod|url|date|fecha|data|uid)([ _]|$)", re.I)


def fallback_title(fields, rec):
    """For a table where pick_title() finds no column that tells records apart:
    a column that still says what a record is about, read off one record. A
    name-like text column first, else the first text column; '' if the record
    holds no text, and the row is then titled by its _id."""
    cand = [k for k in fields if not k.startswith("_") and not re.search(r'[,+"\;|.\n\r\t]', k) and len(k) < 100
            and isinstance(rec.get(k), str) and re.search(r"[^\W\d_]", rec[k]) and len(rec[k].strip()) <= 160
            and not re.match(r"https?://|^\d{4}-\d\d-\d\d", rec[k].strip())]
    good = [k for k in cand if not _NOT_A_NAME.search(k)]
    return next((k for k in good if NAME.search(k)), "") or (good or cand or [""])[0]


# Strings a web-vulnerability scanner leaves when it writes into a portal's
# datastore (the Santa Monica case) or that a published search log records.
PAYLOAD = re.compile(
    r"bxss\.me|pHqghUme|etc/passwd|etc/shells|win\.ini|system\.ini|response\.write\(\d+\*\d+\)"
    r"|nslookup\$\{IFS\}|<script|acunetix|xpression\(|sleep\(\d+\)\s*#|waitfor delay"
    r"|javascript:|onerror\s*=|\.\./\.\./", re.I)


def digest(result):
    """(sha1 of field list + records without _id, record count, payload hits)."""
    fields = [f["id"] for f in result.get("fields", []) if f.get("id") != "_id"]
    recs = [{k: v for k, v in r.items() if k != "_id"} for r in result.get("records", [])]
    h = hashlib.sha1(json.dumps([fields, recs], sort_keys=True, ensure_ascii=False).encode()).hexdigest()
    hits = [v for r in recs for v in r.values() if isinstance(v, str) and PAYLOAD.search(v)]
    return h, len(recs), hits


def by_host(items, key, lanes=1):
    """Split work into per-host lanes so one slow portal never stalls the rest."""
    g = collections.defaultdict(list)
    for it in items:
        g[key(it)].append(it)
    out = []
    for lst in g.values():
        for k in range(lanes):
            if lst[k::lanes]:
                out.append(lst[k::lanes])
    return out


def run_lanes(lanes, fn, threads=60):
    """Run fn(lane) for every lane on a bounded pool of threads."""
    import queue
    import threading
    q = queue.Queue()
    for lane in lanes:
        q.put(lane)

    def worker():
        while True:
            try:
                lane = q.get_nowait()
            except queue.Empty:
                return
            fn(lane)
    ts = [threading.Thread(target=worker) for _ in range(max(1, min(threads, q.qsize())))]
    for t in ts:
        t.start()
    for t in ts:
        t.join()


class Appender:
    """A JSON-lines file several threads append to, flushed per line."""

    def __init__(self, path):
        import threading
        self.fh = open(path, "a", encoding="utf-8")
        self.lock = threading.Lock()

    def write(self, obj):
        with self.lock:
            self.fh.write(json.dumps(obj, ensure_ascii=False) + "\n")
            self.fh.flush()
