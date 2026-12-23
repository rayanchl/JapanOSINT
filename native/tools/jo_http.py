#!/usr/bin/env python3
"""THE request conditions every fetching tool in this directory uses.

Why one module. On 2026-11-07 ten fetchers here sent EIGHT different
User-Agents — `Mozilla/5.0 (compatible; JapanOSINT/1.0)`, `… feed discovery`,
`JapanOSINT-discovery/1.0`, three spellings of the compat agent, verify_feeds'
`… Python-urllib` — and only tools/probe_hp_batch.py read
core/host_agents.def, the engine's per-host agent table. So a host the engine
reaches under its `HA_COMPAT` or `HA_BROWSER` line answered 403 to most of the
tools that measure it, and the row read as dead to the tool and alive to the
engine; and a host that bans the word `collector` answered the tools 200 while
refusing the engine — a sweep's verdict being about the agent it sent, not the
row. CLAUDE.md records both shapes (the UA word filter, found twice on 55
hosts; `www.rakuten-bank.co.jp` judging the engine's Accept headers).

So the engine's resolution, read from the engine's own files, lives here once:

  * the agent:  core/host_agents.def's entry for the host (its agent replaces
    any User-Agent the row declares, plus the HA_BROWSER extra headers), else
    the row's own header, else JO_USER_AGENT from core/httpclient.h;
  * `Accept`:   the row's own, else `application/json` for a JSON row —
    lib/hpengine.c adds that default for `mode == HP_JSON` ONLY — else
    libcurl's `*/*`;
  * `Accept-Encoding`: core/httpclient.c sets CURLOPT_ACCEPT_ENCODING "",
    which is every encoding the linked libcurl decodes (`deflate, gzip, br,
    zstd` on the 8.5.0 build here). This module offers the subset Python can
    decode — `deflate, gzip`, plus `br`/`zstd` when their modules are
    installed — and decodes what comes back, because offering an encoding we
    cannot decode would turn a live body into garbage;
  * TLS:       tools/jo_tls.py, always (verification stays on);
  * pacing:    one request per host per gap across threads, a 429 or
    Retry-After widening that host's gap (probe_hp_batch.py's rule, which
    core/hostgate.c applies to the engine).

`curl_header_args()` gives the same headers as a curl argv for the tools that
shell out (curl's `--compressed` sends exactly libcurl's Accept-Encoding).

    python3 tools/jo_http.py --self-test
"""
import gzip
import http.cookiejar
import os
import re
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import jo_tls                                                    # noqa: E402


def _read(rel):
    try:
        with open(os.path.join(NATIVE, rel), encoding="utf-8") as fh:
            return fh.read()
    except OSError:
        return ""


def engine_user_agent():
    """JO_USER_AGENT, parsed from core/httpclient.h rather than copied (the
    probe's reason: 1,623 of batch 19's rows were once proven against a
    string they never send)."""
    m = re.search(r"#define\s+JO_USER_AGENT\s*((?:\\\s*\n|.)*)", _read("core/httpclient.h"))
    if not m:
        return None
    return "".join(re.findall(r'"([^"]*)"', m.group(1))) or None


DEFAULT_UA = engine_user_agent() or \
    "JapanOSINT/1.0 (+https://github.com/RCorp/OSINTsaas; feed collector; contact via repo issues)"


class NeedsCredential(RuntimeError):
    """A request the engine would refuse to send: the host's agent needs a
    credential (SEC_CONTACT) this environment does not have."""


def sec_contact_ua(template):
    """-> the SEC User-Agent, or None when no valid contact is configured."""
    full = os.environ.get("SEC_CONTACT_UA", "").strip()
    val = full or os.environ.get("SEC_CONTACT", "").strip()
    if not val or len(val) > 256 or any(ord(c) < 32 or ord(c) == 127 for c in val):
        return None
    if not re.search(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.[A-Za-z0-9-]+", val):
        return None
    if not full and not re.search(r"[ \t()/]", val):
        return template.replace("%CONTACT%", val)
    return val


def load_host_agents():
    """core/host_agents.def as {host: (agent, extra_headers)}."""
    src = re.sub(r"/\*.*?\*/", "", _read("core/host_agents.def"), flags=re.S)
    cli = _read("core/httpclient.c")
    if not src:
        return {}
    kinds = dict(re.findall(r'HOST_AGENT_KIND\(\s*(\w+)\s*,\s*"([^"]*)"\s*\)', src))
    m = re.search(r"BROWSER_EXTRA_HEADERS\[\]\s*=\s*\{(.*?)NULL", cli, re.S)
    extra = {}
    for h in re.findall(r'"([^"]+)"', m.group(1) if m else ""):
        k, _, v = h.partition(":")
        extra[k.strip()] = v.strip()
    # HA_SEC's agent is built from the deployment's contact, a CREDENTIAL
    # (SEC_CONTACT; $SEC_CONTACT_UA replaces the whole string), exactly as
    # host_agent_ua()/http_contact_ua() in core/httpclient.c resolve it. Unset
    # or invalid -> None: the engine sends NO request to these hosts
    # (http_credential_refusal), and neither does a tool - engine_headers()
    # raises NeedsCredential, which the probe reports as GATED. No address is
    # built in: none belongs in the tree.
    if "HA_SEC" in kinds:
        kinds["HA_SEC"] = sec_contact_ua(kinds["HA_SEC"])
    out = {}
    for host, kind in re.findall(r'HOST_AGENT\(\s*"([^"]+)"\s*,\s*(\w+)\s*\)', src):
        if kind in kinds:
            out[host.lower()] = (kinds[kind], extra if kind == "HA_BROWSER" else {})
    return out


HOST_AGENTS = load_host_agents()


def host_of(url):
    """The authority without port, lower-cased — host_agent_index()'s match."""
    return (urllib.parse.urlsplit(url).hostname or "").lower()


def host_agent(url):
    """(agent, extra_headers) when core/host_agents.def lists the host."""
    return HOST_AGENTS.get(host_of(url))


def load_host_cookies():
    """core/host_cookies.def as {host: [(name, value), …]} — the engine's
    per-host consent-cookie table (core/httpclient.c host_cookies_apply)."""
    src = re.sub(r"/\*.*?\*/", "", _read("core/host_cookies.def"), flags=re.S)
    out = {}
    for h, n, v in re.findall(
            r'HOST_COOKIE\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*\)', src):
        out.setdefault(h.lower(), []).append((n, v))
    return out


HOST_COOKIES = load_host_cookies()


# ── sessions: the engine's in-memory cookie jar ─────────────────────────
# lib/hpengine.h `session=1` (and `form_url`, which implies it): one cookie jar
# for every request of one run, made at its start and dropped at its end —
# core/httpclient.h http_client_new_session(). A tool mirrors it with one
# Session per probed row. Cookies follow libcurl's rules as closely as
# http.cookiejar allows: a cookie with no Domain attribute is HOST-ONLY
# (DomainStrictNonDomain; the default policy would also send it to any host
# whose name merely ends in it), and it rides redirects hop by hop.
def _cookie_policy():
    return http.cookiejar.DefaultCookiePolicy(
        strict_ns_domain=http.cookiejar.DefaultCookiePolicy.DomainStrictNonDomain)


class Session:
    """One run's cookie jar (memory only, never saved)."""

    def __init__(self):
        self.jar = http.cookiejar.CookieJar(policy=_cookie_policy())


def _host_cookie(host, name, value):
    """A host-only, path-/ session cookie — what the engine writes into the
    transfer's cookie engine for a core/host_cookies.def entry."""
    return http.cookiejar.Cookie(
        0, name, value, None, False, host, False, False, "/", True, False,
        None, True, None, None, {})


def host_cookies(url):
    """[(name, value)] core/host_cookies.def gives `url`'s host."""
    return HOST_COOKIES.get(host_of(url), [])


def _opener(jar):
    return urllib.request.build_opener(
        urllib.request.HTTPSHandler(context=jo_tls.context()),
        urllib.request.HTTPCookieProcessor(jar))


def _decoders():
    names = ["deflate", "gzip"]
    try:
        import brotli  # noqa: F401
        names.append("br")
    except ImportError:
        pass
    try:
        import zstandard  # noqa: F401
        names.append("zstd")
    except ImportError:
        pass
    return names


ACCEPT_ENCODING = ", ".join(_decoders())


def default_accept(mode):
    """lib/hpengine.c: `Accept: application/json` for `mode == HP_JSON` when
    the row declares no Accept; every other mode (ndjson included) gets
    libcurl's own default, `*/*`."""
    m = (mode or "").lower().replace("hp_", "")
    return "application/json" if m == "json" else "*/*"


def parse_header_lines(lines):
    """["Name: value", …] (a C row's .headers) -> [(name, value)]."""
    out = []
    for h in lines or ():
        if not isinstance(h, str):
            continue
        name, _, val = h.partition(":")
        if name.strip():
            out.append((name.strip(), val.strip()))
    return out


def engine_headers(url, row_headers=None, mode=None, content_type=None):
    """The header dict the ENGINE puts on the wire for `url`.

    `row_headers` is the row's own (a dict, or "Name: value" lines);
    `content_type` is the POST body's ("Content-Type: …") when there is one —
    a declared Content-Type wins, as in hp_run. Mirrors do_once() in
    core/httpclient.c: a listed host's agent replaces ANY User-Agent the row
    set; an unlisted host keeps the row's, else JO_USER_AGENT."""
    if isinstance(row_headers, dict):
        pairs = list(row_headers.items())
    else:
        pairs = parse_header_lines(row_headers)
    hdrs = {}
    for k, v in pairs:
        hdrs.setdefault(k, v)                    # a duplicated header is one header here
    low = {k.lower() for k in hdrs}
    if "accept" not in low:
        hdrs["Accept"] = default_accept(mode)
    if content_type and "content-type" not in low:
        n, _, v = content_type.partition(":")
        hdrs[n.strip()] = v.strip()
    ha = host_agent(url)
    if ha:
        if ha[0] is None:
            raise NeedsCredential("needs SEC_CONTACT: no request is sent to SEC "
                                  "without a configured contact address")
        for k in [k for k in hdrs if k.lower() == "user-agent"]:
            del hdrs[k]
        hdrs["User-Agent"] = ha[0]
        for k, v in ha[1].items():
            hdrs.setdefault(k, v)
    elif "user-agent" not in low:
        hdrs["User-Agent"] = DEFAULT_UA
    hdrs["Accept-Encoding"] = ACCEPT_ENCODING
    return hdrs


def curl_header_args(url, row_headers=None, mode=None):
    """The same headers as curl arguments (`-A agent -H …`). Accept-Encoding
    is left to the caller's `--compressed`, which sends exactly what libcurl's
    CURLOPT_ACCEPT_ENCODING "" sends."""
    args = []
    for k, v in engine_headers(url, row_headers, mode).items():
        if k.lower() == "user-agent":
            args += ["-A", v]
        elif k.lower() != "accept-encoding":
            args += ["-H", "%s: %s" % (k, v)]
    return args


def decode_content(raw, encoding):
    """A body as the server's Content-Encoding left it -> its bytes."""
    enc = (encoding or "").strip().lower()
    try:
        if enc in ("gzip", "x-gzip"):
            return gzip.decompress(raw)
        if enc == "deflate":
            try:
                return zlib.decompress(raw)
            except zlib.error:
                return zlib.decompress(raw, -zlib.MAX_WBITS)   # raw deflate
        if enc == "br":
            import brotli
            return brotli.decompress(raw)
        if enc == "zstd":
            import zstandard
            return zstandard.ZstdDecompressor().decompress(raw)
    except Exception:
        return raw
    return raw


# ── per-host pacing ──────────────────────────────────────────────────────
class Pacer:
    """One request per host per `gap_ms`, across threads; a 429 or a
    Retry-After doubles that host's gap (capped at 60 s) for the rest of the
    run. Hosts the rows do not share pay nothing."""

    def __init__(self, gap_ms=1000):
        self.gap_ms = gap_ms
        self._lock = threading.Lock()
        self._next = {}
        self._gap = {}

    def wait(self, url):
        host = urllib.parse.urlsplit(url).netloc.lower()
        if not host or self.gap_ms <= 0:
            return host
        while True:
            with self._lock:
                now = time.monotonic()
                due = self._next.get(host, 0.0)
                if now >= due:
                    self._next[host] = now + self._gap.get(host, self.gap_ms / 1000.0)
                    return host
                wait = due - now
            time.sleep(min(wait, 5.0))

    def throttled(self, host, status, retry_after):
        if not host:
            return
        try:
            ra = float(retry_after) if retry_after else 0.0
        except ValueError:
            ra = 0.0
        with self._lock:
            g = self._gap.get(host, self.gap_ms / 1000.0)
            self._gap[host] = min(max(g * 2, ra, 1.0), 60.0)
            self._next[host] = time.monotonic() + self._gap[host]
        sys.stderr.write("  [pace] %s answered %s; gap now %.1fs\n" % (host, status, self._gap[host]))


PACER = Pacer()


def _encode_url(url):
    """urllib needs an ASCII request line; a CKAN `?q=防災` must not die as a
    UnicodeEncodeError read as a dead endpoint (verify_feeds.encode_url)."""
    p = urllib.parse.urlsplit(url)
    host = p.netloc
    if any(ord(c) > 127 for c in host):
        try:
            host = host.encode("idna").decode("ascii")
        except UnicodeError:
            pass
    q = urllib.parse.quote
    return urllib.parse.urlunsplit((
        p.scheme, host, q(p.path, safe="/%:@!$&'()*+,;=~-._"),
        q(p.query, safe="/%:@!$&'()*+,;=~-._?"),
        q(p.fragment, safe="/%:@!$&'()*+,;=~-._?")))


def request(url, headers=None, timeout=25, body=None, max_bytes=None,
            pacer=PACER, method=None, mode=None, engine=True, session=None):
    """GET/POST `url` -> (status, content_type, body_bytes, response_headers).

    With `engine` (the default) `headers` are the ROW's and the engine's
    resolution is applied (engine_headers); with engine=False they are sent
    as given. `session` (a Session) carries one run's cookies across calls,
    as a `session=1` row's run does. A core/host_cookies.def host gets its
    cookie either way (in the session's jar, else in a jar for this request
    alone). Raises urllib.error.HTTPError for >= 400 like urlopen does — its
    body is still readable — and URLError / socket.timeout on transport."""
    host = pacer.wait(url) if pacer else ""
    hdrs = engine_headers(url, headers, mode) if engine else dict(headers or {})
    hdrs.setdefault("Accept-Encoding", ACCEPT_ENCODING)
    data = body.encode("utf-8") if isinstance(body, str) else body
    req = urllib.request.Request(_encode_url(url), headers=hdrs, data=data,
                                 method=method or ("POST" if data is not None else "GET"))
    hc = host_cookies(url) if engine else []
    jar = session.jar if session is not None else \
        (http.cookiejar.CookieJar(policy=_cookie_policy()) if hc else None)
    for n, v in hc:
        jar.set_cookie(_host_cookie(host_of(url), n, v))
    try:
        if jar is not None:
            cm = _opener(jar).open(req, timeout=timeout)
        else:
            cm = urllib.request.urlopen(req, timeout=timeout, context=jo_tls.context())
    except urllib.error.HTTPError as e:
        if pacer and (e.code == 429 or e.headers.get("Retry-After")):
            pacer.throttled(host, e.code, e.headers.get("Retry-After"))
        raise
    with cm as resp:
        # No default bound (2026-12-02): the engine has had none since
        # 2026-11-30, and a tool that refuses a body the engine reads reports a
        # working row as dead. A caller that samples passes its own max_bytes.
        raw = resp.read() if max_bytes is None else resp.read(max_bytes + 1)
        raw = decode_content(raw, resp.headers.get("Content-Encoding"))
        return resp.status, resp.headers.get("Content-Type", ""), raw, resp.headers


def fetch_any(url, headers=None, timeout=25, body=None, max_bytes=None,
              pacer=PACER, mode=None, engine=True, session=None):
    """Like request(), but never raises: -> (status, content_type, body, err).
    An HTTP error carries its status and (decoded) body; a transport failure
    is status -1 with the error text in `err`."""
    try:
        st, ct, raw, _h = request(url, headers, timeout, body, max_bytes, pacer,
                                  mode=mode, engine=engine, session=session)
        return st, ct, raw, ""
    except urllib.error.HTTPError as e:
        try:
            raw = decode_content(e.read() if max_bytes is None else e.read(max_bytes + 1),
                                 e.headers.get("Content-Encoding"))
        except Exception:
            raw = b""
        return e.code, e.headers.get("Content-Type", "") if e.headers else "", raw, str(e.reason)
    except Exception as e:
        return -1, "", b"", "%s: %s" % (type(e).__name__, e)


# ── forms: lib/hpengine.h `form_url` / `form_fields`, lib/htmlparse.c ──────
# The form page is read in BYTES (latin-1 keeps every byte as one character),
# as the engine reads it, so a value goes back byte for byte; a numeric
# character reference becomes its UTF-8 bytes, as ht_utf8() writes it.
FORM_ACCEPT = "text/html,application/xhtml+xml;q=0.9,*/*;q=0.8"
_FORM_ENT = {"amp": 0x26, "lt": 0x3C, "gt": 0x3E, "quot": 0x22, "apos": 0x27,
             "nbsp": 0xA0}
_SP = " \t\n\r\f"


def _cp_bytes(cp):
    if cp > 0x10FFFF or 0xD800 <= cp <= 0xDFFF:
        cp = 0xFFFD
    return "".join(chr(b) for b in chr(cp).encode("utf-8", "surrogatepass"))


def _attr_decode(s):
    """in_attr_decode(): character references only, nothing collapsed."""
    out, i, n = [], 0, len(s)
    while i < n:
        if s[i] == "&":
            semi = s.find(";", i, i + 12 if n - i > 12 else n)
            if semi > 0:
                e = s[i + 1:semi]
                cp = None
                if len(e) > 1 and e[0] == "#":
                    hx = e[1] in "xX"
                    d = e[2:] if hx else e[1:]
                    if d and all(c in ("0123456789abcdefABCDEF" if hx else "0123456789") for c in d):
                        v = int(d, 16 if hx else 10)
                        if v > 0:
                            cp = v
                elif e in _FORM_ENT:
                    cp = _FORM_ENT[e]
                if cp is not None:
                    out.append(_cp_bytes(cp))
                    i = semi + 1
                    continue
        out.append(s[i])
        i += 1
    return "".join(out)


def form_inputs(page):
    """html_inputs() in lib/htmlparse.c: [(name, value, hidden)] for every
    <input> with a non-empty name, page order, duplicates kept. `page` is the
    body as bytes, or a str of latin-1 code points."""
    s = page.decode("latin-1") if isinstance(page, (bytes, bytearray)) else page
    out, p, n = [], 0, len(s)
    while True:
        p = s.find("<", p)
        if p < 0:
            break
        if s.startswith("<!--", p):
            e = s.find("-->", p + 4)
            if e < 0:
                break
            p = e + 3
            continue
        if s[p + 1:p + 6].lower() != "input" or not (p + 6 < n and (s[p + 6] in _SP or s[p + 6] in "/>")):
            p += 1
            continue
        a = p + 6
        nm = vl = ty = None
        while True:
            while a < n and (s[a] in _SP or s[a] == "/"):
                a += 1
            if a >= n or s[a] == ">":
                break
            an = a
            while a < n and s[a] not in _SP and s[a] not in "=>/":
                a += 1
            aname = s[an:a].lower()
            while a < n and s[a] in _SP:
                a += 1
            av = None
            if a < n and s[a] == "=":
                a += 1
                while a < n and s[a] in _SP:
                    a += 1
                if a < n and s[a] in "\"'":
                    q = s[a]
                    e = s.find(q, a + 1)
                    if e < 0:
                        a = n
                        break
                    av = s[a + 1:e]
                    a = e + 1
                else:
                    v0 = a
                    while a < n and s[a] not in _SP and s[a] != ">":
                        a += 1
                    av = s[v0:a]
            if not aname:
                if a < n and s[a] != ">":
                    a += 1
                continue
            if aname == "name" and nm is None and av is not None:
                nm = av
            elif aname == "value" and vl is None:
                vl = av if av is not None else ""
            elif aname == "type" and ty is None and av is not None:
                ty = av
        p = a + 1 if a < n else a
        if nm:
            out.append((_attr_decode(nm), _attr_decode(vl or ""),
                        (ty or "").lower() == "hidden"))
        if p >= n:
            break
    return out


def _form_enc(v):
    """hp_urlenc(): every byte but [A-Za-z0-9-_.~] as %XX."""
    return urllib.parse.quote(v.encode("latin-1", "replace"), safe="")


_FORM_TOK = re.compile(r"\{form(?::([^{}]+))?\}")


def form_needed(form_fields, templates):
    """(names that must be on the page, in order; does a template use {form}?)
    — hp_form_hop(): form_fields first, then every {form:NAME}."""
    need = []
    for n in (form_fields or "").split(","):
        n = n.strip(" ")
        if n and n not in need:
            need.append(n)
    uses_all = False
    for t in templates:
        for m in _FORM_TOK.finditer(t or ""):
            if m.group(1) is None:
                uses_all = True
            elif m.group(1) not in need:
                need.append(m.group(1))
    return need, uses_all


def form_missing(inputs, form_fields, templates):
    """The required names the page lacks ([] = the form is usable)."""
    need, uses_all = form_needed(form_fields, templates)
    names = {n for n, _v, _h in inputs}
    miss = [n for n in need if n not in names]
    if uses_all and not (form_fields or "").strip(" ,") and not any(h for _n, _v, h in inputs):
        miss.append('(any <input type="hidden">, for {form})')
    return miss


def form_expand(s, inputs, form_fields, header=False):
    """`s` with {form} and {form:NAME} expanded as hp_expand_ctx() does. In a
    header (`header`) {form:NAME} is the value as written, control
    characters removed, not URL-encoded."""
    if not s or "{form" not in s:
        return s
    first = {}
    for n, v, _h in inputs:
        first.setdefault(n, v)
    ff, _u = form_needed(form_fields, [])
    if ff:
        allv = "&".join("%s=%s" % (_form_enc(n), _form_enc(first[n])) for n in ff if n in first)
    else:
        allv = "&".join("%s=%s" % (_form_enc(n), _form_enc(v)) for n, v, h in inputs if h)

    def sub(m):
        if m.group(1) is None:
            return allv
        if m.group(1) not in first:
            return m.group(0)
        v = first[m.group(1)]
        return "".join(c for c in v if " " <= c != "\x7f") if header else _form_enc(v)
    return _FORM_TOK.sub(sub, s)


# ── the wall vocabulary, read from lib/hpengine.c ─────────────────────────
#
# A 200 that is a bot wall, a JS challenge or a rate-limit page is not an
# unparseable body — it is a refusal with a remedy, and naming it UNPARSEABLE
# sends the reader to hunt a shape change that never happened (CLAUDE.md rule
# 1: Archive-It, the Imperva wall). The engine names three shapes in three
# functions; this reads their markers OUT OF THE C so a marker cannot be in one
# copy and missing from the other. `cf_chl_opt` is the challenge's own options
# variable; `cdn-cgi/challenge-platform` is deliberately NOT a marker, because
# Cloudflare injects it into ordinary error pages (measured 2026-11-05: 1 of
# the 6 agent-recoverable hosts carried it).
def _c_markers(fn):
    src = _read("lib/hpengine.c")
    m = re.search(r"static int %s\(const char \*body\)\s*\{(.*?)\n\}" % fn, src, re.S)
    return [s.lower() for s in re.findall(r'jo_strcasestr\(body,\s*"([^"]+)"\)', m.group(1))] if m else []


RATELIMIT_MARKERS = _c_markers("hp_body_is_ratelimit")
BOTWALL_MARKERS = _c_markers("hp_body_is_botwall")
CHALLENGE_MARKERS = _c_markers("hp_body_is_challenge")


def _has(text, markers):
    low = (text or "").lower()
    return any(mk in low for mk in markers)


def wall_kind(text, status=200):
    """'CHALLENGE', 'BOT_WALL', 'RATE_LIMITED' or '' for a body the row could
    not read, in the engine's own order (lib/hpengine.c, hp_body_refusal_at):
    rate-limit words first, then a challenge (the narrower claim, and its own
    marker list), then the wider bot-wall vocabulary. Since the 2026-11-29
    merge the engine runs the one word test on a refusing status as well as on
    a 200 that did not parse, so `status` no longer narrows the vocabulary."""
    if not text:
        return ""
    if _has(text, RATELIMIT_MARKERS):
        return "RATE_LIMITED"
    if _has(text, CHALLENGE_MARKERS):
        return "CHALLENGE"
    if _has(text, BOTWALL_MARKERS):
        return "BOT_WALL"
    return ""


def status_complete(status, resp_headers=None, sent_headers=None):
    """The engine's http_status_complete() (core/httpclient.h): is this a
    complete answer the engine reads as the resource? 200, or a 206 that is
    not a byte-range slice: the request sent no Range and the response carried
    no Content-Range. Hub'Eau answers every page of a multi-page result 206 to
    a plain GET (measured 2026-12-22); any other 2xx/3xx urllib hands back
    (203, 204, a byte-range 206) the engine does NOT read, so a probe that
    passed it would pass a row the engine reads nothing from. Says nothing
    about the body (rule 1: the body is judged on its own)."""
    if status == 200:
        return True
    if status != 206:
        return False
    if any(k.lower() == "range" for k in (sent_headers or {})):
        return False
    return not (resp_headers is not None and resp_headers.get("Content-Range"))


def self_test():
    bad = []

    def check(label, got, want):
        if got != want:
            bad.append("%-52s got=%r want=%r" % (label, got, want))

    # http_status_complete() parity.
    check("200 is complete", status_complete(200, {}), True)
    check("Hub'Eau 206 (no Range, no Content-Range) is complete",
          status_complete(206, {"Link": '<x?page=2>; rel="next"'}, {"Accept": "application/json"}), True)
    check("206 with Content-Range is a slice", status_complete(206, {"Content-Range": "bytes 0-9/99"}), False)
    check("206 to a Range request is a slice", status_complete(206, {}, {"Range": "bytes=0-9"}), False)
    check("204 is not read", status_complete(204, {}), False)
    check("203 is not read", status_complete(203, {}), False)

    # The engine's lists were found at all (a parse that finds nothing reads
    # as "no wall ever", which is the remedy pointing the wrong way).
    check("rate-limit markers parsed from the C", "too many requests" in RATELIMIT_MARKERS, True)
    check("challenge markers parsed from the C", "cf_chl_opt" in CHALLENGE_MARKERS, True)
    check("challenge-platform is NOT a marker",
          any("challenge-platform" in m for m in BOTWALL_MARKERS + CHALLENGE_MARKERS), False)
    check("a cf challenge page", wall_kind("<script>window._cf_chl_opt={}</script>"), "CHALLENGE")
    check("Imperva wall", wall_kind("<title>Pardon Our Interruption</title>"), "BOT_WALL")
    check("Archive-It rate limit", wall_kind("<title>Rate limit reached</title>"), "RATE_LIMITED")
    check("ordinary CF 403 with challenge-platform is not a wall",
          wall_kind('<html>403 Forbidden<script src="/cdn-cgi/challenge-platform/x.js">', 403), "")
    check("a 403 challenge", wall_kind("var _cf_chl_opt = 1", 403), "CHALLENGE")
    check("a 403 carrying 'captcha' is a bot wall (the engine reads a refusing status too)",
          wall_kind("solve the captcha", 403), "BOT_WALL")
    check("'limit=' in a body is not a rate limit", wall_kind('{"limit":100}'), "")
    # Accept / Accept-Encoding mirror the engine.
    check("json row Accept", engine_headers("https://x.example/", None, "json")["Accept"],
          "application/json")
    check("csv row Accept is libcurl's */*", engine_headers("https://x.example/", None, "csv")["Accept"], "*/*")
    check("ndjson is not HP_JSON", engine_headers("https://x.example/", None, "ndjson")["Accept"], "*/*")
    check("a row's own Accept wins",
          engine_headers("https://x.example/", ["Accept: text/csv"], "json")["Accept"], "text/csv")
    check("gzip offered", "gzip" in ACCEPT_ENCODING and "deflate" in ACCEPT_ENCODING, True)
    check("unlisted host: engine agent", engine_headers("https://x.example/")["User-Agent"], DEFAULT_UA)
    check("unlisted host keeps the row's agent",
          engine_headers("https://x.example/", {"User-Agent": "Row/1"})["User-Agent"], "Row/1")
    # SEC contact is a credential: unset -> no request, set -> the template
    # filled; the full-string override wins; control characters are refused.
    tpl = "JapanOSINT/1.0 research (%CONTACT%)"
    saved = {k: os.environ.pop(k, None) for k in ("SEC_CONTACT", "SEC_CONTACT_UA")}
    try:
        check("SEC: no contact -> no agent", sec_contact_ua(tpl), None)
        os.environ["SEC_CONTACT"] = "ops@example.test"
        check("SEC: contact fills the template", sec_contact_ua(tpl),
              "JapanOSINT/1.0 research (ops@example.test)")
        os.environ["SEC_CONTACT"] = "no-at-sign"
        check("SEC: a value without an address is refused", sec_contact_ua(tpl), None)
        os.environ["SEC_CONTACT"] = "ops@example.test\r\nX: y"
        check("SEC: CR/LF is refused", sec_contact_ua(tpl), None)
        os.environ["SEC_CONTACT_UA"] = "Full/1 (ops@example.test)"
        check("SEC: the full string wins", sec_contact_ua(tpl), "Full/1 (ops@example.test)")
    finally:
        for k in ("SEC_CONTACT", "SEC_CONTACT_UA"):
            os.environ.pop(k, None)
            if saved[k] is not None:
                os.environ[k] = saved[k]
    HOST_AGENTS["gated.example"] = (None, {})
    try:
        engine_headers("https://gated.example/x")
        check("SEC: a gated host raises, never sends", "no raise", "NeedsCredential")
    except NeedsCredential:
        pass
    finally:
        del HOST_AGENTS["gated.example"]
    live = [(h, v) for h, v in sorted(HOST_AGENTS.items()) if v[0] is not None]
    if live:
        h, (agent, extra) = live[0]
        got = engine_headers("https://%s:8443/p" % h, {"user-agent": "Row/1"})
        check("listed host: table agent replaces the row's", got.get("User-Agent"), agent)
        check("listed host: row agent dropped", "user-agent" in got, False)
        check("lookalike host does not inherit", host_agent("https://%s.evil.example/" % h), None)
    else:
        bad.append("core/host_agents.def parsed to nothing")
    check("deflate (zlib) decoded", decode_content(zlib.compress(b"abc"), "deflate"), b"abc")
    co = zlib.compressobj(wbits=-zlib.MAX_WBITS)
    check("raw deflate decoded", decode_content(co.compress(b"abc") + co.flush(), "deflate"), b"abc")
    check("gzip decoded", decode_content(gzip.compress(b"abc"), "gzip"), b"abc")
    ca = curl_header_args("https://x.example/", None, "json")
    check("curl args carry the agent", ca[ca.index("-A") + 1] if "-A" in ca else None, DEFAULT_UA)
    # forms: lib/htmlparse.c html_inputs() and hp_expand_ctx()'s {form…}
    page = (b'<!-- <input type="hidden" name="old" value="x"> -->'
            b'<input type="hidden" name="__VIEWSTATE" value="a&amp;b+c/=&#x3042;">'
            b"<INPUT TYPE='HIDDEN' NAME=__EVENTVALIDATION VALUE=ev>"
            b'<input name="q"><input type="submit" name="go" value="Search">'
            b'<input value="noname"><inputx name="no">')
    fi = form_inputs(page)
    check("form: commented input skipped, nameless dropped, order kept",
          [n for n, _v, _h in fi], ["__VIEWSTATE", "__EVENTVALIDATION", "q", "go"])
    check("form: entities decoded, U+3042 as UTF-8 bytes", fi[0][1],
          "a&b+c/=" + "あ".encode("utf-8").decode("latin-1"))
    check("form: unquoted upper-case attributes, hidden", fi[1], ("__EVENTVALIDATION", "ev", True))
    check("form: no value attribute is the empty string", fi[2], ("q", "", False))
    check("form: {form:NAME} URL-encoded",
          form_expand("v={form:__VIEWSTATE}&x={form:nope}", fi, None),
          "v=a%26b%2Bc%2F%3D%E3%81%82&x={form:nope}")
    check("form: {form} is every hidden input",
          form_expand("{form}", fi, None), "__VIEWSTATE=a%26b%2Bc%2F%3D%E3%81%82&__EVENTVALIDATION=ev")
    check("form: {form} is form_fields in their order",
          form_expand("{form}", fi, "go, __EVENTVALIDATION"), "go=Search&__EVENTVALIDATION=ev")
    check("form: a declared field the page lacks is missing",
          form_missing(fi, "__VIEWSTATE,__PREVIOUSPAGE", ["{form:q}"]), ["__PREVIOUSPAGE"])
    check("form: {form} with no hidden input is missing",
          len(form_missing([("q", "", False)], None, ["{form}"])), 1)
    # cookies: host-only, and core/host_cookies.def on the wire
    import http.server
    import threading
    got = {}

    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            got[self.path] = self.headers.get("Cookie")
            self.send_response(200)
            if self.path == "/set":
                self.send_header("Set-Cookie", "SID=abc; Path=/")
            self.send_header("Content-Length", "2")
            self.end_headers()
            self.wfile.write(b"ok")

        def log_message(self, *a):
            pass

    os.environ["no_proxy"] = os.environ["NO_PROXY"] = "127.0.0.1,localhost"
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    base = "http://127.0.0.1:%d" % srv.server_address[1]
    try:
        s1, s2 = Session(), Session()
        request(base + "/set", pacer=None, session=s1)
        request(base + "/a", pacer=None, session=s1)
        check("session: the cookie request 1 set goes on request 2", got.get("/a"), "SID=abc")
        request(base + "/b", pacer=None, session=s2)
        check("session: another session does not see it", got.get("/b"), None)
        request(base + "/c", pacer=None)
        check("no session: no cookie kept", got.get("/c"), None)
        HOST_COOKIES["127.0.0.1"] = [("consent", "refuse")]
        request(base + "/d", pacer=None)
        check("host_cookies: the listed host gets its cookie", got.get("/d"), "consent=refuse")
        request(base + "/e", pacer=None, session=s1)
        check("host_cookies: beside the session's own",
              sorted((got.get("/e") or "").split("; ")), ["SID=abc", "consent=refuse"])
    finally:
        HOST_COOKIES.pop("127.0.0.1", None)
        srv.shutdown()
    j = http.cookiejar.CookieJar(policy=_cookie_policy())
    j.set_cookie(_host_cookie("x.example", "c", "1"))
    rq = urllib.request.Request("https://evilx.example/")
    j.add_cookie_header(rq)
    check("host cookie is host-only (no suffix match)", rq.get_header("Cookie"), None)
    check("core/host_cookies.def parses (empty is a dict)", isinstance(load_host_cookies(), dict), True)
    for b in bad:
        print("jo_http SELF-TEST FAIL  " + b)
    return not bad


if __name__ == "__main__":
    if "--self-test" in sys.argv[1:]:
        ok = self_test()
        print("jo_http fixtures: %s" % ("all pass" if ok else "FAILED"))
        sys.exit(0 if ok else 2)
    print("User-Agent      %s\nAccept-Encoding %s\nhost agents     %d\n"
          "wall markers    ratelimit=%s\n                botwall=%s\n                challenge=%s"
          % (DEFAULT_UA, ACCEPT_ENCODING, len(HOST_AGENTS), RATELIMIT_MARKERS,
             BOTWALL_MARKERS, CHALLENGE_MARKERS))
