#!/usr/bin/env python3
"""Find the JSON behind a page that only renders in JavaScript.

A candidate row is rejected when its page is an application shell (a DSpace 7
Angular repository, a county jail roster, a court SPA): curl gets the shell,
the records arrive later from an XHR/fetch call. The engine never runs a
browser. This tool runs one, once per page, to NAME that call, so a row can be
authored on the API with the ordinary curl engine; it adds no row itself.

For each page it loads the URL in headless Chromium (Playwright), waits for
network idle (bounded), and records every response whose body is JSON, XML or
CSV (and any HTML fragment an XHR fetched, counted as anchors): method, URL,
request body, status, content type, size, the request's own
non-browser headers (a token the API wants shows up here), and a shape summary
read with tools/hpjson.py (the engine's record path in Python): top-level
keys, the densest record array and its length (hp_find_array), a sample
record's keys, and the title / id fields hp_pick_s would choose
(TITLE_FALLBACK / ID_FALLBACK parsed out of lib/hpengine.c). Endpoints are
ranked by how likely they are "the data": record count, the query term in the
body, first-party host, XHR/fetch over static assets.

--verify replays the top endpoints with curl under the agent the ENGINE would
send to that API's host (tools/jo_http.py: core/host_agents.def, else
JO_USER_AGENT) and tools/jo_tls.py's CA bundle, and reports whether the
records come back: the question an hpengine row asks. A browser reading is
not an engine reading; the curl replay is the one that counts.

Honest limits (rule 1 applies to tools too):
  * The page gets the agent core/host_agents.def assigns its host, else the
    engine default (JO_USER_AGENT, core/httpclient.h), HA_BROWSER's extra
    headers included. Nothing else is disguised: no stealth, no fingerprint
    tricks, no challenge solving. A page whose document is a challenge, bot
    wall or rate-limit page (tools/jo_http.wall_kind, the engine's own word
    lists) is reported as such and skipped.
  * --query only substitutes a term into the URL's entity tokens ({q}, {ql},
    {qU}, {qd}, ...); the tool types nothing and clicks nothing. A search that
    only runs on a click shows up as "no data endpoint".
  * One page at a time; pages on the same host at least --gap seconds apart.
  * Data pushed over a WebSocket (Shiny, SignalR) is not an endpoint a row
    can read: the page note says a socket was opened, nothing more.

What it established on its first cases (2026-12-21, batch 94's rejects):
  * DSpace 7+: the Angular UI calls <rest>/api/discover/search/objects?query=
    &page=&size= (records at _embedded.searchResult._embedded.objects, the
    item under _embedded.indexableObject). <rest> is NOT always /server
    (e-archivo.uc3m.es: /rest); the UI's /assets/config.json `rest.baseUrl`,
    or the REST root's own `dspaceServer`, names it. The densest array can be
    the facet list, so a row declares array_path. Many "DSpace" hosts moved
    (Canadian repositories to <inst>.scholaris.ca, Norwegian ones to NVA,
    api.nva.unit.no) or are still DSpace 6 (server-rendered; no /server/api).
  * Zuercher jail portals: POST /api/portal/inmates/load with a JSON body.

Usage (from native/):
    python3 tools/xhr_discover.py URL [URL ...] [--query TERM] [--verify]
    python3 tools/xhr_discover.py --manifest docs/x.txt --only ID[,ID] --verify
    options: --tsv OUT.tsv  --top N (summary rows per page, 5)
             --verify-top N (endpoints replayed per page, 3)
             --verify-timeout S (curl --max-time, 90)
             --timeout S (page load, 45)  --idle S (network-idle wait, 15)
             --gap S (same-host spacing, 4)  --all (also list non-data
             responses: scripts' JSON configs, i18n, analytics)
A manifest row without --query is loaded at its `probe` URL (the author's
entity already inlined), else its `url` with --query substituted.

SETUP (WSL Ubuntu, user-only; measured 2026-12-21 on Ubuntu 26.04, Python 3.14):
    # pip is not shipped with the system python; bootstrap it for the user
    curl -sSfL -o /tmp/get-pip.py https://bootstrap.pypa.io/get-pip.py
    python3 /tmp/get-pip.py --user --break-system-packages
    python3 -m pip install --user --break-system-packages playwright
    python3 -m playwright install chromium
  Chromium then still needs system libraries. The proper fix needs root:
    sudo apt-get install -y libnss3 libnspr4        # the 3 .so it lacks here
    # (everything Playwright wants, fonts included, is printed by
    #  `python3 -m playwright install-deps --dry-run chromium`: run that apt line with sudo)
  Without sudo, the two packages can be unpacked for the user; this tool puts
  that directory on LD_LIBRARY_PATH for Chromium when it exists:
    mkdir -p /tmp/xhrdebs && cd /tmp/xhrdebs && apt-get download libnss3 libnspr4
    for f in *.deb; do dpkg-deb -x "$f" ~/.local/share/xhr-discover/libs/root; done
  Playwright is imported lazily: without it this tool exits 2 with this text,
  and no other tool imports it.

    python3 tools/xhr_discover.py --self-test      # offline: shape + ranking
"""
import argparse
import csv
import io
import json
import math
import os
import re
import subprocess
import sys
import time
import urllib.parse
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import hpjson                                                    # noqa: E402
import jo_http                                                   # noqa: E402
import jo_tls                                                    # noqa: E402

USER_LIBS = os.path.expanduser(
    "~/.local/share/xhr-discover/libs/root/usr/lib/x86_64-linux-gnu")

# lib/hpengine.c hp_expand()'s entity tokens (tools/probe_hp_batch.TOKEN_RE).
TOKEN_RE = re.compile(r"\{(qlat|qlon|qbin|qaddr|qsql|qjson|q[cdhlnuU]?|Q)\}")

# Responses that are never "the data": analytics, tag managers, fonts, and the
# app's own config / translation bundles. Listed, not hidden, under --all.
NOISE_HOST = re.compile(
    r"(google-analytics|googletagmanager|doubleclick|googleapis\.com/(css|maps)|"
    r"gstatic|fonts\.|hotjar|newrelic|nr-data|sentry|clarity\.ms|segment\.|"
    r"facebook|twitter|cookielaw|onetrust|cookiebot|matomo|piwik|siteimprove|"
    r"recaptcha|hcaptcha|cloudflareinsights|bing\.com|addthis|sharethis|"
    r"monsido|siteimproveanalytics|crazyegg|mouseflow|quantserve|adobedtm|"
    r"omtrdc|demdex|userway|tiktok|linkedin|pinterest|qualtrics)", re.I)
NOISE_PATH = re.compile(
    r"(/assets/i18n/|/i18n/|/locale[s]?/|manifest\.json$|/config\.json|"
    r"\.map$|/translations?/|/sockjs|/__sockjs__/|/hot-update|/env\.json|"
    r"/flagd/|/feature-?flags?)", re.I)
SCRIPT_RE = re.compile(r"<script\b[^>]*>.*?</script\s*>|<script\b[^>]*/>", re.I | re.S)
DATA_CT = re.compile(r"(json|xml|csv|javascript\+json|ld\+json)", re.I)


def die_no_playwright(err):
    sys.stderr.write(
        "xhr_discover: Playwright is not usable here (%s).\n"
        "Install it for the user (see this file's docstring, SETUP):\n"
        "  python3 -m pip install --user --break-system-packages playwright\n"
        "  python3 -m playwright install chromium\n" % err)
    sys.exit(2)


# ── shape summaries ──────────────────────────────────────────────────────
def _keys(d, n=12):
    return ",".join(list(d.keys())[:n]) if isinstance(d, dict) else ""


def shape_json(doc, term=None):
    """-> dict: top_keys, array_path, records, sample_keys, title_field,
    id_field (hp_pick_s's fallback choice on the first record)."""
    out = {"kind": "json", "top_keys": "", "array_path": "", "records": 0,
           "sample_keys": "", "title_field": "", "id_field": "", "fields": 0}
    if isinstance(doc, dict):
        out["top_keys"] = _keys(doc)
    elif isinstance(doc, list):
        out["top_keys"] = "[%d]" % len(doc)
    arr, path, _n = hpjson.find_densest(doc)
    if arr is None:
        return out
    recs = [r for r in arr if isinstance(r, dict)]
    out["array_path"] = path or "."
    out["records"] = len(arr)
    if recs:
        rec = recs[0]
        out["sample_keys"] = _keys(rec, 15)
        flat = hpjson.json_flat(rec)
        out["fields"] = len(flat)
        _t, tk = hpjson.pick(flat, None, hpjson.TITLE_FALLBACK)
        _i, ik = hpjson.pick(flat, None, hpjson.ID_FALLBACK)
        out["title_field"] = tk or ""
        out["id_field"] = ik or ""
    return out


def shape_xml(text):
    out = {"kind": "xml", "top_keys": "", "array_path": "", "records": 0,
           "sample_keys": "", "title_field": "", "id_field": ""}
    try:
        root = ET.fromstring(text.encode("utf-8") if isinstance(text, str) else text)
    except ET.ParseError:
        return None
    tag = lambda e: e.tag.split("}", 1)[-1]                      # noqa: E731
    out["top_keys"] = tag(root)
    best = (0, None, "")
    for parent in root.iter():
        counts = {}
        for ch in parent:
            counts[tag(ch)] = counts.get(tag(ch), 0) + 1
        for t, c in counts.items():
            if c > best[0]:
                best = (c, parent, t)
    if best[1] is not None:
        out["array_path"] = "%s/%s" % (tag(best[1]), best[2])
        out["records"] = best[0]
        first = next(ch for ch in best[1] if tag(ch) == best[2])
        out["fields"] = len(list(first.iter())) - 1 + len(first.attrib)
        out["sample_keys"] = ",".join(dict.fromkeys(tag(c) for c in first))[:200]
    return out


def shape_csv(text):
    try:
        rows = list(csv.reader(io.StringIO(text)))
    except csv.Error:
        return None
    if len(rows) < 2 or len(rows[0]) < 2:
        return None
    return {"kind": "csv", "top_keys": "", "array_path": "(rows)",
            "records": len(rows) - 1, "sample_keys": ",".join(rows[0][:15]),
            "title_field": "", "id_field": "", "fields": len(rows[0])}


ANCHOR_RE = re.compile(r"<a\b[^>]*\bhref\s*=", re.I)


def shape_html(text):
    """An HTML FRAGMENT an XHR fetched (a list rendered server-side and
    injected by script): the engine's HTML mode can read it as anchors."""
    n = len(ANCHOR_RE.findall(text or ""))
    if not n:
        return None
    return {"kind": "html", "top_keys": "", "array_path": "(anchors)",
            "records": n, "sample_keys": "", "title_field": "", "id_field": "",
            "fields": 0}


def summarize(body, ctype):
    """A response body -> shape dict, or None when it is not data."""
    if isinstance(body, bytes):
        text = body.decode("utf-8", "replace")
    else:
        text = body or ""
    t = text.lstrip("﻿ \r\n\t")
    if not t:
        return None
    if t[0] in "{[" or "json" in (ctype or "").lower():
        doc = hpjson.parse_body(t)
        if doc is not hpjson.MISSING:
            return shape_json(doc)
    if t[0] == "<" and ("xml" in (ctype or "").lower() or t.startswith("<?xml")):
        return shape_xml(t)
    if "csv" in (ctype or "").lower():
        return shape_csv(t)
    doc = hpjson.parse_body(t)                                   # JSONP / XSSI
    if doc is not hpjson.MISSING and isinstance(doc, (dict, list)):
        return shape_json(doc)
    return None


def site_of(host):
    parts = (host or "").lower().split(".")
    return ".".join(parts[-2:]) if len(parts) >= 2 else host


def score(ep, page_host, term):
    """How likely an endpoint is the page's data. Higher is better."""
    # Count AND richness: a lookup list (590 agencies of 3 fields on the
    # Zuercher roster) must not outrank the 52 inmates of 20+ fields each.
    s = math.log2(1 + ep["records"]) * 4 + 3 * min(ep.get("fields", 0), 20)
    if term and ep.get("has_query"):
        s += 10
    if term and ep.get("asks_query"):           # the request carries the term
        s += 25
    if ep["rtype"] in ("xhr", "fetch"):
        s += 5
    if site_of(jo_http.host_of(ep["url"])) == site_of(page_host):
        s += 5
    if ep.get("kind") == "html":                 # anchors are not records yet
        s -= 10
    if ep.get("noise"):
        s -= 50
    if not (200 <= (ep["status"] or 0) < 300):
        s -= 30
    return round(s, 1)


# ── the browser reading ──────────────────────────────────────────────────
BROWSER_HDRS = {"accept", "accept-language", "accept-encoding", "user-agent",
                "referer", "origin", "cookie", "content-length", "connection",
                "host", "sec-ch-ua", "sec-ch-ua-mobile", "sec-ch-ua-platform",
                "sec-fetch-dest", "sec-fetch-mode", "sec-fetch-site",
                "sec-fetch-user", "upgrade-insecure-requests", "priority",
                "cache-control", "pragma", "content-type", "dnt"}


def load_page(pw_browser, url, term, timeout, idle, keep_all):
    """-> (page_result dict, [endpoint dicts])."""
    page_host = jo_http.host_of(url)
    try:
        hdrs = jo_http.engine_headers(url)
    except jo_http.NeedsCredential as e:
        return {"url": url, "verdict": "GATED", "note": str(e)}, []
    ua = hdrs.pop("User-Agent")
    extra = {k: v for k, v in hdrs.items()
             if k.lower() not in ("accept", "accept-encoding")}
    ctx = pw_browser.new_context(user_agent=ua, extra_http_headers=extra,
                                 ignore_https_errors=False)
    page = ctx.new_page()
    # Read only requests that FINISHED: Response.body() on a long-poll or a
    # streaming XHR (Shiny's sockjs, cartofriches.cerema.fr 2026-12-21)
    # waits for an end that never comes. One still open is counted instead.
    eps, finished, started = [], [], []
    page.on("requestfinished", lambda req: finished.append(req))
    page.on("request", lambda req: started.append(req)
            if req.resource_type in ("xhr", "fetch") else None)
    sockets = []
    page.on("websocket", lambda ws: sockets.append(ws.url))
    res = {"url": url, "verdict": "", "note": "", "doc_status": 0, "ua": ua}
    doc_bytes = ""
    try:
        # "commit": the document's response is in. The waits after it are
        # bounded and their timeouts are notes, not failures: a page whose
        # third-party scripts (fonts, reCAPTCHA) stall DOMContentLoaded has
        # often made its API call already, and that call is what we read.
        r = page.goto(url, timeout=timeout * 1000, wait_until="commit")
        res["doc_status"] = r.status if r else 0
        try:
            r.finished()
            doc_bytes = r.text() if r else ""
        except Exception:
            doc_bytes = ""
        for state, secs in (("load", timeout), ("networkidle", idle)):
            try:
                page.wait_for_load_state(state, timeout=secs * 1000)
            except Exception:
                res["note"] = "no %s after %ds (read what had arrived)" % (state, secs)
                if state == "load":         # still give its XHRs the idle window
                    page.wait_for_timeout(idle * 1000)
                break
    except Exception as e:
        res["verdict"] = "LOAD_FAILED"
        res["note"] = ("%s: %s" % (type(e).__name__, e)).splitlines()[0][:200]
    # The wall test reads the DOCUMENT AS THE SERVER SENT IT, as the engine
    # would: a rendered SPA carries words like "captcha" (a reCAPTCHA script
    # for one form) in its DOM without the server having refused anything.
    # (Measured 2026-12-21 on the Zuercher roster, whose API answers curl
    # 200: see the BOT_WALL narrowing below.)
    wall = jo_http.wall_kind(doc_bytes, res["doc_status"] or 200)
    if wall == "BOT_WALL":
        # The widest vocabulary ("captcha") also matches an app shell that
        # merely LOADS a reCAPTCHA script for one of its forms (the Zuercher
        # roster's <script src=".../recaptcha/api.js">, 2026-12-21). A wall's
        # words are in its visible text; read the document without scripts.
        if not jo_http.wall_kind(SCRIPT_RE.sub(" ", doc_bytes), res["doc_status"] or 200):
            wall = ""
            res["note"] = "the document loads a captcha script (a form may need it); not a wall"
    if wall and not res["verdict"]:
        res["verdict"] = wall
        res["note"] = "the document is a %s page; not worked around" % wall
    if not wall:
        try:
            dom_wall = jo_http.wall_kind(page.content())
        except Exception:
            dom_wall = ""
        if dom_wall:
            res["note"] = (res["note"] + "; " if res["note"] else "") + \
                "the RENDERED page matches the %s vocabulary (a form may need a captcha)" % dom_wall
    done = set(id(q) for q in finished)
    open_xhr = [q for q in started if id(q) not in done and not q.failure]
    if open_xhr:
        res["note"] = (res["note"] + "; " if res["note"] else "") + \
            "%d XHR still open at the end (long-poll/stream): not read" % len(open_xhr)
    for req in list(finished):
        try:
            resp = req.response()
            if resp is None:
                continue
            ctype = resp.headers.get("content-type", "")
            rtype = req.resource_type
            if rtype in ("image", "media", "font", "stylesheet"):
                continue
            if rtype in ("script", "document") and not DATA_CT.search(ctype):
                continue
            if 300 <= resp.status < 400:
                continue
            try:
                body = resp.body()
            except Exception:
                continue
            shp = summarize(body, ctype)
            if shp is None and rtype in ("xhr", "fetch") and "html" in ctype.lower():
                shp = shape_html(body.decode("utf-8", "replace"))
            if shp is None:
                continue
            text = body.decode("utf-8", "replace")
            rh = req.headers
            ep = dict(shp)
            ep.update({
                "method": req.method, "url": req.url,
                "post": req.post_data or "",
                "req_ctype": rh.get("content-type", ""),
                "status": resp.status, "ctype": ctype.split(";")[0],
                "bytes": len(body), "rtype": rtype,
                "req_headers": ",".join(sorted(k for k in rh
                                               if k.lower() not in BROWSER_HDRS)),
                "has_query": bool(term) and term.lower() in text.lower(),
                "asks_query": bool(term) and term.lower() in urllib.parse.unquote_plus(
                    req.url + " " + (req.post_data or "")).lower(),
                "noise": bool(NOISE_HOST.search(req.url) or NOISE_PATH.search(
                    urllib.parse.urlsplit(req.url).path)),
            })
            ep["score"] = score(ep, page_host, term)
            if ep["noise"] and not keep_all:
                continue
            eps.append(ep)
        except Exception as e:                               # one bad response
            sys.stderr.write("  [skip response] %s\n" % e)
    ctx.close()
    if sockets:
        # A Shiny / SignalR / socket.io app pushes its data over a WebSocket
        # (cartofriches.cerema.fr, 2026-12-21): nothing an HTTP row can read.
        res["note"] = (res["note"] + "; " if res["note"] else "") + \
            "%d WebSocket(s) opened (%s): data may arrive there, which the engine cannot read" % (
                len(sockets), jo_http.host_of(sockets[0]))
    if not res["verdict"]:
        res["verdict"] = "FOUND" if any(e["records"] > 0 and e["score"] > 0
                                        for e in eps) else "NO_DATA_ENDPOINT"
    eps.sort(key=lambda e: (-e["score"], -e["bytes"]))
    seen, uniq = set(), []
    for e in eps:                       # an app that asks twice is one endpoint
        k = (e["method"], e["url"], e["post"])
        if k not in seen:
            seen.add(k)
            uniq.append(e)
    eps = uniq
    return res, eps


# ── the engine's question: does curl get the records? ────────────────────
def curl_verify(ep, term, timeout=40):
    """Replay one endpoint with curl under the engine's agent for its host.
    -> (verdict, http, records, note)."""
    url = ep["url"]
    try:
        hargs = jo_http.curl_header_args(url, mode="json" if ep["kind"] == "json" else None)
    except jo_http.NeedsCredential as e:
        return "GATED", 0, 0, str(e)
    argv = ["curl", "-sS", "--compressed", "-L", "--max-time", str(timeout),
            "-o", "-", "-w", "\n%{http_code}"] + jo_tls.curl_args() + hargs
    if ep["method"] != "GET":
        argv += ["-X", ep["method"]]
        if ep["post"]:
            ct = ep.get("req_ctype") or ("application/json" if ep["post"].lstrip()[:1] in "{["
                                         else "application/x-www-form-urlencoded")
            argv += ["-H", "Content-Type: " + ct, "--data-binary", ep["post"]]
    argv.append(url)
    for attempt in (1, 2):
        try:
            p = subprocess.run(argv, capture_output=True, timeout=timeout + 10)
        except subprocess.TimeoutExpired:
            return "TIMEOUT", 0, 0, ""
        # curl exit 6 = could not resolve host. WSL's resolver drops lookups
        # under load (measured 2026-12-21: the browser had just resolved the
        # same host); ask once more before calling the API unreachable.
        if p.returncode != 6 or attempt == 2:
            break
        time.sleep(5)
    raw, _, code = p.stdout.rpartition(b"\n")
    try:
        http = int(code)
    except ValueError:
        http = 0
    if p.returncode != 0 and not raw:
        return "NET_ERR", http, 0, p.stderr.decode("utf-8", "replace").strip()[:150]
    text = raw.decode("utf-8", "replace")
    if ep["kind"] == "html":
        shp = shape_html(text)
    else:
        shp = summarize(raw, "application/json" if ep["kind"] == "json" else ep["ctype"])
    if shp is None:
        wall = jo_http.wall_kind(text, http)
        return (wall or "NOT_DATA"), http, 0, text[:80].replace("\n", " ").replace("\t", " ")
    n = shp["records"]
    if not (200 <= http < 300):
        return "HTTP_%d" % http, http, n, ""
    same = n == ep["records"]
    note = "same record count as the browser" if same else \
        "browser saw %d records" % ep["records"]
    if term:
        note += "; term %s" % ("present" if term.lower() in text.lower() else "absent")
    return ("CURLABLE" if n > 0 else "EMPTY"), http, n, note


# ── driver ───────────────────────────────────────────────────────────────
def substitute(url, term):
    if not term:
        return url
    def rep(m):
        t = m.group(1)
        v = term.lower() if t == "ql" else term.upper() if t == "qU" else term
        return urllib.parse.quote(v, safe="")
    return TOKEN_RE.sub(rep, url)


def targets(args):
    out = []
    for u in args.urls:
        out.append((None, substitute(u, args.query)))
    if args.manifest:
        import manifest
        rows, problems = manifest.load(args.manifest, strict=False)
        for _w, _k, msg in problems:
            sys.stderr.write("manifest: %s\n" % msg.splitlines()[0])
        only = set(x for s in (args.only or []) for x in s.split(",") if x)
        for r in rows:
            if only and r["id"] not in only:
                continue
            u = r["url"] if args.query else (r.get("probe") or r["url"])
            out.append((r["id"], substitute(u, args.query)))
        missing = only - {r["id"] for r in rows}
        for m in sorted(missing):
            sys.stderr.write("manifest: no row %s\n" % m)
    left = [u for _i, u in out if TOKEN_RE.search(u)]
    for u in left:
        sys.stderr.write("warning: %s still has an entity token (pass --query)\n" % u)
    return out


COLS = ["row_id", "page_url", "page_verdict", "rank", "score", "method", "status",
        "ctype", "bytes", "rtype", "api_url", "post_body", "req_headers", "kind",
        "top_keys", "array_path", "records", "sample_keys", "title_field",
        "id_field", "asks_query", "has_query", "curl_verdict", "curl_http", "curl_records",
        "curl_note"]


def clean(v):
    return str(v).replace("\t", " ").replace("\n", " ")


def run(args):
    try:
        from playwright.sync_api import sync_playwright
    except ImportError as e:
        die_no_playwright(e)
    tg = targets(args)
    if not tg:
        sys.exit("xhr_discover: no URL given")
    env = dict(os.environ)
    if os.path.isdir(USER_LIBS):
        env["LD_LIBRARY_PATH"] = USER_LIBS + (":" + env["LD_LIBRARY_PATH"]
                                              if env.get("LD_LIBRARY_PATH") else "")
    last_seen = {}
    tsv = None
    with sync_playwright() as p:
        try:
            browser = p.chromium.launch(env=env)
        except Exception as e:
            die_no_playwright(str(e).splitlines()[0])
        # Opened once Chromium runs, so the exit above leaves no file open
        # (and no header-only TSV that reads like "nothing found").
        tsv = open(args.tsv, "w", encoding="utf-8", newline="") if args.tsv else None
        if tsv:
            tsv.write("\t".join(COLS) + "\n")
        for rid, url in tg:
            host = jo_http.host_of(url)
            wait = last_seen.get(host, 0) + args.gap - time.monotonic()
            if wait > 0:
                time.sleep(wait)
            print("== %s%s" % (url, "  [%s]" % rid if rid else ""), flush=True)
            res, eps = load_page(browser, url, args.query, args.timeout, args.idle, args.all)
            now = time.monotonic()
            last_seen[host] = now
            for ep in eps:                  # the page called these hosts too
                last_seen[jo_http.host_of(ep["url"])] = now
            print("   page: %s http=%s agent=%s%s" % (
                res["verdict"], res.get("doc_status", ""), res.get("ua", "")[:60],
                ("  (%s)" % res["note"]) if res["note"] else ""))
            if res["verdict"] in ("CHALLENGE", "BOT_WALL", "RATE_LIMITED", "GATED"):
                eps = []                                   # reported, skipped
            for i, ep in enumerate(eps):
                ep["rank"] = i + 1
                ep.update({"cv": "", "ch": "", "cn": "", "cnote": ""})
                if args.verify and i < args.verify_top and ep["records"] > 0 \
                        and not ep["noise"]:
                    # One clock per host for page loads AND replays: the
                    # browser has just called this API, so the replay waits
                    # its --gap like any other request to that host.
                    h = jo_http.host_of(ep["url"])
                    w = last_seen.get(h, 0) + args.gap - time.monotonic()
                    if w > 0:
                        time.sleep(w)
                    ep["cv"], ep["ch"], ep["cn"], ep["cnote"] = curl_verify(
                        ep, args.query, args.verify_timeout)
                    last_seen[h] = time.monotonic()
            for ep in eps[:args.top]:
                print("   #%d score=%-5s %s %s  %s %s %dB  records=%d at %s%s" % (
                    ep["rank"], ep["score"], ep["status"], ep["method"], ep["rtype"],
                    ep["ctype"], ep["bytes"], ep["records"], ep["array_path"] or "-",
                    ("  [asks the term]" if ep.get("asks_query") else "") +
                    ("  [term in body]" if ep["has_query"] else "")))
                print("      %s" % ep["url"][:300])
                if ep["post"]:
                    print("      body (%s): %s" % (ep.get("req_ctype") or "?", ep["post"][:300]))
                if ep["req_headers"]:
                    print("      request headers beyond the browser's: %s" % ep["req_headers"])
                if ep["sample_keys"]:
                    print("      record keys: %s  (title=%s id=%s)" % (
                        ep["sample_keys"][:160], ep["title_field"] or "?", ep["id_field"] or "?"))
                if ep["cv"]:
                    print("      curl (engine agent): %s http=%s records=%s %s" % (
                        ep["cv"], ep["ch"], ep["cn"], ep["cnote"]))
            if not eps:
                print("   (no JSON/XML/CSV response)")
            if tsv:
                base = [rid or "", url, res["verdict"]]
                if not eps:
                    tsv.write("\t".join(clean(x) for x in base + [""] * (len(COLS) - 3)) + "\n")
                for ep in eps:
                    vals = base + [ep["rank"], ep["score"], ep["method"], ep["status"],
                                   ep["ctype"], ep["bytes"], ep["rtype"], ep["url"],
                                   ep["post"][:2000], ep["req_headers"], ep["kind"],
                                   ep["top_keys"], ep["array_path"], ep["records"],
                                   ep["sample_keys"], ep["title_field"], ep["id_field"],
                                   int(ep.get("asks_query", False)),
                                   int(ep["has_query"]), ep["cv"], ep["ch"], ep["cn"],
                                   ep["cnote"]]
                    tsv.write("\t".join(clean(x) for x in vals) + "\n")
                tsv.flush()
        browser.close()
    if tsv:
        tsv.close()


def self_test():
    ok = True

    def check(name, got, want):
        nonlocal ok
        if got != want:
            ok = False
            print("FAIL %s: got %r want %r" % (name, got, want))
    dspace = {"_embedded": {"searchResult": {"_embedded": {"objects": [
        {"_embedded": {"indexableObject": {"uuid": "u1", "name": "Water"}}},
        {"_embedded": {"indexableObject": {"uuid": "u2", "name": "Salt"}}}]},
        "page": {"totalElements": 2}}}, "_links": {}}
    s = summarize(json.dumps(dspace).encode(), "application/hal+json")
    check("dspace array", s["array_path"], "_embedded.searchResult._embedded.objects")
    check("dspace records", s["records"], 2)
    check("dspace id via flatten", s["id_field"], "uuid")
    x = summarize(b"<?xml version='1.0'?><r><i><t>a</t></i><i><t>b</t></i><i/></r>", "text/xml")
    check("xml records", (x["array_path"], x["records"]), ("r/i", 3))
    h = shape_html('<ul><li><a href="/i/1">a</a></li><li><a href="/i/2">b</a></li></ul>')
    check("html fragment anchors", h["records"], 2)
    c = summarize(b"name,id\na,1\nb,2\n", "text/csv")
    check("csv rows", c["records"], 2)
    check("html is not data", summarize(b"<html><body>x</body></html>", "text/html"), None)
    check("substitute", substitute("https://h/s?q={q}&l={ql}", "Ab C"),
          "https://h/s?q=Ab%20C&l=ab%20c")
    a = {"records": 100, "has_query": True, "asks_query": True, "rtype": "xhr", "url": "https://api.x.org/s",
         "status": 200, "noise": False}
    b = dict(a, records=3, has_query=False, url="https://cdn.other.com/c")
    check("ranking", score(a, "www.x.org", "t") > score(b, "www.x.org", "t"), True)
    shell = '<html><script src="https://www.google.com/recaptcha/api.js"></script><div ng-view></div></html>'
    check("captcha script is not a wall", jo_http.wall_kind(SCRIPT_RE.sub(" ", shell)), "")
    check("captcha text is a wall", jo_http.wall_kind(SCRIPT_RE.sub(" ", "<p>Please solve the captcha</p>")), "BOT_WALL")
    # Zuercher, measured: 199 agencies x 3 fields vs 52 inmates x 11+ fields.
    look = {"records": 199, "fields": 3, "rtype": "xhr", "status": 200, "noise": False,
            "url": "https://x.zuercherportal.com/api/portal/inmates/init"}
    rich = dict(look, records=52, fields=11, url="https://x.zuercherportal.com/api/portal/inmates/load")
    check("rich records beat a lookup list",
          score(rich, "x.zuercherportal.com", None) > score(look, "x.zuercherportal.com", None), True)
    print("xhr_discover self-test: %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("urls", nargs="*")
    ap.add_argument("--manifest", nargs="+")
    ap.add_argument("--only", action="append")
    ap.add_argument("--query")
    ap.add_argument("--verify", action="store_true")
    ap.add_argument("--verify-top", type=int, default=3)
    ap.add_argument("--verify-timeout", type=int, default=90)
    ap.add_argument("--top", type=int, default=5)
    ap.add_argument("--timeout", type=int, default=45)
    ap.add_argument("--idle", type=int, default=15)
    ap.add_argument("--gap", type=float, default=4.0)
    ap.add_argument("--tsv")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        sys.exit(self_test())
    run(args)


if __name__ == "__main__":
    main()
