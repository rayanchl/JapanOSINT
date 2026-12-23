#!/usr/bin/env python3
"""Generate hpengine collector tables from a pipe-delimited source manifest.

Why this exists. The `vsrc*` path (collectors/gen_verified_sources.py) emits
scheduled FEED collectors from a TSV. It has no way to express the things an
hpengine row is for: an entity-pivot URL template, a shape gate, a detail
second hop, or a pagination rule. Authoring those by hand is ~25 lines of C per
source, which does not scale to a batch of several hundred and cannot be
audited by eye.

So: one manifest line per source, one generated table per manifest file. The
manifest carries the endpoint, the pivot template and the prose; this script
carries the C. Nothing here invents a source -- it only reformats rows a human
wrote and that collectors/verify_feeds.py has already proven fetch and emit.

Manifest columns, pipe-delimited (a description may contain commas, never a pipe):

   1 id            registry id, unique across the whole tree
   2 mode          json | csv | html | xml | xlsx | ndjson
   3 want          shape gate: any|domain|ip|email|numeric|hash|icao24|eth|btc|asn
   4 category      source_def.category
   5 record_type   stamped on every emitted item
   6 tags          comma-separated, bare words
   7 portal        human-facing base URL
   8 name          English name
   9 name_ja       Japanese name (may be empty)
  10 url           endpoint template, with {q}/{qd}/{qh}/... tokens
  11 probe         concrete URL used for proof-of-life (template with a real entity)
  12 description   prose: what the record contains and why it is worth a request
  13 opts          k=v;k=v -- any other hp_source field

Opts worth knowing, because each one closes a gap a batch hit for real
(lib/hpengine.h documents every field; these are the ones that were added
after a verified source could not be expressed):

  collector=<key>         the row's collector. WITHOUT it an hpengine row takes
                          its TABLE's file name, so a beat that mixes kinds of
                          thing (ArcGIS layers: parcels, hydrants, flood zones,
                          schools; a register of every public body) is ONE
                          collector on every Collectors page. 2026-11-16: the
                          ~25,800 rows of hp3b44/46/47/48/53/58-64 had to be
                          split afterwards (tools/split_beats_by_theme.py).
                          Declare it per row, or let --auto-collector derive it
                          from the layer's name (below). The key needs a line in
                          tools/gen_collectors_def.py; `<region>_gis_<theme>`
                          keys are derived there and need none.

  id_keys=a,b,c           FIRST-MATCH per record: the engine takes the first
                          listed key that resolves to a non-empty value and
                          ignores the rest, so the order IS the identity. An
                          RSS/RDF feed that points several items at one
                          section page collides on `link` (IPA newsonly-rss:
                          three items, one /about/ URL) and stores one of
                          them — declare `guid` or `title` first and `link`
                          last as the fallback. XML text is decoded before
                          keying (CDATA unwrapped, &#x...; to UTF-8), so a
                          `title` key on an NDL feed keys on the kanji, not
                          on its escape sequence
  csv_delim=ws            a run of blanks is the separator (fixed-width text
                          tables — JPNIC as-numbers.txt); ruler lines skipped
  csv_delim=lit:<>        any literal token, any length (2ch subject.txt)
  csv_skip_lines=N        drop N physical lines before the header is read: the
                          "title line above the header" files (MEXT school
                          codes, Kawasaki 薬事, Saitama) no longer need
                          csv_no_header=1 and no longer emit two junk records
  base=URL                override for relative-href resolution in html mode.
                          Without it every relative href (../x, ./x, x, //h/x,
                          ?q, #f) is resolved RFC 3986-style against the page's
                          <base href>, else the fetched URL — so it is only
                          needed when the page lies about where it lives
  {page} in the URL       path-segment paging (https://kanpou.ai/tosan/p/{page}):
                          substituted with the page number, page_start /
                          page_zero_based / page_max as for page_param, and the
                          walk stops on an empty, missing or repeated page.
                          MUTUALLY EXCLUSIVE with page_param — a row declaring
                          both is rejected here
  next_path + next_tmpl   OAI-PMH resumptionToken continuation. The token is an
                          opaque cursor, not a URL, and the continuation request
                          must NOT repeat metadataPrefix, so the row states
                          both where the token is and how to spend it:

    ...|https://repository.kulib.kyoto-u.ac.jp/dspace-oai/request?verb=ListRecords&metadataPrefix=oai_dc|...|
    interval=86400;array_path=record;title_keys=metadata.oai_dc:dc.dc:title;
    id_keys=header.identifier;date_keys=header.datestamp;
    next_path=resumptionToken;
    next_tmpl=https://repository.kulib.kyoto-u.ac.jp/dspace-oai/request?verb=ListRecords&resumptionToken={v};
    page_max=2600;timeout_ms=60000

                          An empty <resumptionToken/> ends the walk; page_max
                          must cover completeListSize / 100 or the ceiling
                          bites (stamped as a truncation notice, never silent).

Usage:
  gen_hp_batch.py MANIFEST... --probe-out probes.tsv
  gen_hp_batch.py MANIFEST... --outdir DIR --pass-ids ids.txt --group G:blurb
"""
import os
import sys
import argparse
import re

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
# ONE manifest parser for the seven tools that read these files. See
# tools/manifest.py for the incident that made a shared one non-negotiable:
# this generator resolved a duplicated opt last-wins while
# audit_batch_reachable.py resolved it first-wins, and the auditor therefore
# reported a row that runs daily as one that can never run.
from manifest import (COLS, split_opts, parse_opts,          # noqa: E402
                      load as _manifest_load)

# Every hp_mode in lib/hpengine.h. HP_RECJAR (IANA's `Key: Value` / `%%`
# record-jar) was missing, so a record-jar row could only be written in a
# manifest by lying about its shape — the exact IANA_LANGUAGE_SUBTAGS mistake
# (declared csv, 49,312 "records" that were lines) that mode exists to end.
# self_test() checks this table against the enum.
MODE = {"json": "HP_JSON", "csv": "HP_CSV", "html": "HP_HTML", "xml": "HP_XML",
        "xlsx": "HP_XLSX", "ndjson": "HP_NDJSON", "recjar": "HP_RECJAR"}
WANT = {"any": "HP_ANY", "domain": "HP_DOMAIN", "ip": "HP_IP",
        "email": "HP_EMAIL", "numeric": "HP_NUMERIC", "hash": "HP_HASH",
        "icao24": "HP_ICAO24", "eth": "HP_ETH", "btc": "HP_BTC",
        "asn": "HP_ASN"}

# --auto-collector state (set in main): derive a row's collector from its layer name.
AUTO = {"mode": None, "region": "world"}

STR_OPTS = {"array_path", "title_keys", "id_keys", "require_keys", "outcome_when", "link_keys", "link_tmpl",
            # where a JSON envelope states the upstream's total (CKAN
            # datastore_search: result.total); hpengine.h total_path
            "total_path",
            # the upstream's own "nothing matched" text, `a,b` alternatives
            # (hpengine.h empty_when; probe_hp_batch reads it the same way)
            "empty_when",
            "charset", "next_tmpl", "next_body",
            # OAuth token exchange (2026-12-06): the token_* fields mint {token}.
            "token_url", "token_body", "token_path", "key_env2",
            # A JSON "table": records that are ARRAYS, with the column names in
            # a sibling array this names. Without it such rows key on POSITIONS.
            # Added here in the same change as the engine field, because this
            # table is the third place an hp_source field has to reach and the
            # one that gets forgotten -- page_resume and page_walk were both
            # missed this way, and batch 46 had every page_resume row rejected
            # as an unknown opt because of it.
            "row_header_path",
            "csv_delim", "csv_comment", "xlsx_sheet",
            # HP_HTML: the records are the page's <img> stills (hpengine.h img_must)
            "img_must",
            # the link built by link_tmpl, stamped into the record (hpengine.h link_prop)
            "link_prop",
            # HP_JSON whose JSON is HTML-escaped in this attribute of the page
            # (Hyogo's data-river-cameras); hpengine.h json_attr
            "json_attr",
            # the records are a STRING at this path holding JSON (HP_JSON:
            # HKEX "result") or an HTML fragment (HP_HTML: jpaas data.html);
            # hpengine.h string_path
            "string_path",
            # table_follow on report grids: the header row by its text, and
            # the columns printed once for the rows below (hpengine.h)
            "table_header_must", "table_fill_down",
            "date_keys", "body_keys", "lat_key", "lon_key",
            "latlon_key", "lonlat_key", "href_must",
            "base", "detail_url", "detail_key", "detail_path", "next_path",
            "page_param", "post_body", "content_type", "key_env", "type",
            "collector",
            # what an entity pivot accepts (source_def.accepts), for a {q} in a path
            "accepts",
            # The data URL is published on a landing page that re-links it
            # each edition (monthly attachment ids): hp_run fetches index_url
            # first and follows its first href containing index_href_must.
            "index_url", "index_href_must",
            # the edition the matched link names becomes {idx} (hpengine.h)
            "index_capture",
            # the unit date_back steps in: d (default), w, m, y
            "date_step",
            # the field each record gets the rendered {date…} in, for keying
            "date_field",
            # html table mode: the <table> whose HTML contains this text
            "table_must",
            # the earliest date a window_days cycle asks for; unset makes the
            # row a live tail with no backfill
            "window_from",
            # an entity pivot read in date slices that each fit one read
            # (hp_source.slice_from: the earliest day; the URL carries
            # {wstart}/{wend} and a size parameter)
            "slice_from",
            # the suffix a row serves (hpengine.h entity_suffix; the RDAP TLD servers)
            "entity_suffix",
            # hp_source.lang (the language the records are written in) and
            # .layer (the map layer the records feed): both are fields of the
            # struct, both were rejected here as unknown opts (2026-11-07), and
            # self_test() now fails on the next field that misses this table.
            "lang", "layer",
            # SESSIONS AND FORMS (hpengine.h, 2026-12-21): the search form page
            # GOT first, its inputs read into {form} / {form:NAME}, and the
            # input names that must be on it
            "form_url", "form_fields"}
# page_walk (an INT opt below): CLAUDE.md tells authors to use it ("page_walk=1
# (HP_JSON only) walks it the way a VJSON collector is walked"), and this set
# used to reject it as an unknown opt, so the documented way to page a row could
# not be written in a manifest at all.
INT_OPTS = {"detail_max", "page_start", "page_size", "page_max", "max_items",
            "timeout_ms",
            # one in-memory cookie jar for the whole run (hpengine.h session)
            "session",
            "page_zero_based", "csv_skip_lines", "xlsx_sheet_index",
            # a JavaScript-literal body re-spelled as JSON (lib/json5.h); the
            # img record keyed on its file name (hpengine.h img_id_basename)
            "json_lenient", "img_id_basename",
            # HP_JSON: the object at array_path is a MAP whose members are the
            # records, each with its name as `_key` (hpengine.h object_map)
            "object_map",
            # link_tmpl {v} = the value's digits, zero-padded to N
            # (hpengine.h link_digits)
            "link_digits",
            # HP_HTML table mode: the list continues in the page's later
            # tables (hpengine.h table_follow)
            "table_follow",
            # an unnamed grid column's text joins the named one to its left
            "table_span_left",
            "xlsx_sheet_all", "zip_all_entries",
            "filter_query", "csv_no_header", "free_tier", "interval",
            # this file is a register of EVENTS, so two byte-identical rows are
            # two events and both are stored (hpengine.h occurrence_rows)
            "occurrence_rows",
            # the scheduler re-buckets the cadence from the newest stored
            # item's age after every run (hpengine.h adaptive_interval)
            "adaptive_interval",
            # the detail hop answers an HTML record page: merge its
            # label/value cells (hpengine.h detail_html_kv)
            "detail_html_kv",
            # {date…} tokens: rendered in UTC+tz_minutes; a dated row whose
            # first page is a 4xx or empty steps the date back up to date_back.
            "tz_minutes", "date_back",
            # pause before every page after the first (burst-403 firewalls)
            "page_delay_ms",
            # html table mode: which matching table; banner rows above the header
            "table_index", "table_skip_rows",
            "page_walk",
            # A collection larger than one run's page budget, read over a
            # CYCLE: the walk starts where the last run stopped. 533 rows carry
            # it in the C and none of them could have been written in a
            # manifest — it landed in the engine without landing here, so the
            # first batch to need it had every such row rejected as an unknown
            # opt. The same gap, found the same way, as page_walk above.
            "page_resume",
            # a mirror of one edition, replaced when a new one is read whole
            "snapshot",
            # The other cycle axis: a collection whose only slice is a date
            # window (window_days wide, walked forward from window_from). Its
            # {wstart}/{wend} tokens go in the url, so a manifest must be able
            # to declare the width that makes them mean anything.
            "window_days"}
# hp_source.headers is `const char *headers[5]`, so it cannot be set by the
# generic scalar path above. A row declares them as header1/header2/header3 and
# they are emitted as an initialiser list. tools/probe_hp_batch.py sends the
# same headers when proving the row, so a row is never verified under different
# request conditions than the ones its collector will actually use.
HDR_OPTS = ("header1", "header2", "header3")

# Documentation-only opts. They are parsed, validated and then NOT emitted --
# they carry a statement about the row for another tool to read, exactly as the
# inline  marker does in C.
#
#   pagination_ok=<reason>   this endpoint genuinely cannot be paged, and here
#                            is what was measured. Without it a row like the
#                            Wikimedia search API -- whose limit is capped at
#                            100 with no offset parameter at all -- stays
#                            flagged by audit_batch_pagination forever, and a
#                            permanent warning is one nobody reads.
#   probe_entity=<entity>   the entity a POST-BODY pivot is proven with. A GET
#                            pivot's entity is recovered from its `probe` URL;
#                            a row whose only token sits in `post_body` has
#                            nowhere to state one, so probe_hp_batch.py asked
#                            every such row about the fixed word "tokyo" and
#                            audit_batch_emit.py ran it with no entity at all
#                            (NO_ENTITY_RECOVERED). Batch 70's OSV package
#                            row is the case: no package URL is "tokyo", so a
#                            live endpoint read as an error. Both gates read
#                            this opt; the engine never sees it.
DOC_OPTS = {"pagination_ok", "probe_entity"}

# An opt value that CONTAINS `;<known opt>=` was not written that way on
# purpose: an escaped `\;` ate the separator and the opt that followed it was
# absorbed into the previous value. Three rows in the tree are in that state
# right now and the shape is always the same --
#
#   ...;detail_key=id\;pagination_ok=from= is not an offset — measured...
#
# which generates `.detail_key = "id;pagination_ok=from= is not an offset…"`.
# The row is not merely missing its pagination_ok: it carries a WRONG detail
# key, silently, in committed C. The duplicate-opt check does not see this
# (there is only one key) and the integer check does not either (these are all
# string opts), so it needs its own.
#
# `post_body` is exempt: a form body legitimately contains `k=v` pairs and a
# semicolon is a legal separator in one.
def _swallowed_re():
    known = sorted(STR_OPTS | INT_OPTS | DOC_OPTS | set(HDR_OPTS))
    return re.compile(r";\s*(%s)=" % "|".join(re.escape(k) for k in known))


SWALLOWED = _swallowed_re()


def load(paths):
    """Parse manifests, failing loudly on any malformed or duplicated row.

    Line splitting, field count, duplicate ids and required fields are
    manifest.load()'s job — shared, so no two tools can read the same line
    differently. What stays here is the half only the generator can check:
    that `mode` and `want` name real hp_source enums, because only this file
    knows what those enums are."""
    rows = _manifest_load(paths, strict=True)
    for r in rows:
        if r["mode"] not in MODE:
            raise SystemExit("%s: bad mode %r" % (r["_src"], r["mode"]))
        if r["want"] not in WANT:
            raise SystemExit("%s: bad want %r" % (r["_src"], r["want"]))
        validate_opts(r)
    return rows


def validate_opts(r):
    """-> the resolved opts dict, or SystemExit naming the row.

    Called from load(), not only from emit_row(), because probe_hp_batch.py and
    diagnose_emit_keys.py import THIS load() and then send requests built from
    these opts. A row whose `header1` has had a pagination_ok reason glued onto
    it by a stray `\\;` gets probed with a corrupted User-Agent — verified under
    request conditions the engine will never reproduce, which is the exact
    failure a previous fix to probe_hp_batch was about."""
    parsed, dups, junk = parse_opts(r["opts"])
    for k in dups:
        raise SystemExit("%s: %s: duplicate opt %r -- there is no correct way "
                         "to resolve it, so nothing tries: manifest.parse_opts "
                         "reports duplicates and every reader refuses to guess"
                         % (r["_src"], r["id"], k))
    for tok in junk:
        raise SystemExit("%s: %s: opts token %r has no '=' -- a mistyped "
                         "separator silently swallows the opt that follows it"
                         % (r["_src"], r["id"], tok))
    # Two ways of saying "page N" on one row have no agreed meaning: the engine
    # would let {page} win and warn on stderr, which is a log line nobody reads.
    if "page_param" in parsed and "{page}" in r["url"]:
        raise SystemExit("%s: %s: declares page_param AND a {page} token in the "
                         "URL -- they are mutually exclusive; keep the one the "
                         "upstream honours" % (r["_src"], r["id"]))
    # page_walk is honoured by lib/hpengine.c ONLY on an HP_JSON row
    # (`s->page_walk && s->mode == HP_JSON`). On any other mode it generates,
    # compiles, and does nothing — a row that reads as walked and makes one
    # request. Refuse it where it cannot work instead.
    pw = parsed.get("page_walk")
    if pw is not None:
        if pw not in ("0", "1"):
            raise SystemExit("%s: %s: page_walk=%r -- it is a flag, 0 or 1"
                             % (r["_src"], r["id"], pw))
        if pw == "1" and r["mode"] != "json":
            raise SystemExit("%s: %s: page_walk=1 on a %s row -- the engine "
                             "walks only HP_JSON rows, so this would make ONE "
                             "request; declare page_param / next_path / {page}"
                             % (r["_src"], r["id"], r["mode"]))
    # object_map and json_attr are read only by the HP_JSON path, string_path
    # by the HP_JSON and HP_HTML paths: on another mode each would generate,
    # compile and be ignored -- a row that reads as declared and is not.
    for k, modes in (("object_map", ("json",)), ("json_attr", ("json",)),
                     ("string_path", ("json", "html"))):
        if k in parsed and r["mode"] not in modes:
            raise SystemExit("%s: %s: %s on a %s row -- the engine reads it on "
                             "%s rows only" % (r["_src"], r["id"], k, r["mode"],
                                               "/".join(modes)))
    if parsed.get("object_map") not in (None, "0", "1"):
        raise SystemExit("%s: %s: object_map=%r -- it is a flag, 0 or 1"
                         % (r["_src"], r["id"], parsed.get("object_map")))
    for k, v in parsed.items():
        m = SWALLOWED.search(v) if k != "post_body" else None
        # `Content-Type: application/json;charset=utf-8` is a header written
        # correctly, not a swallowed `charset` opt: in a media type, `;charset=`
        # is the parameter syntax (RFC 9110 §8.3.1). PY_AIP_SOLICITUDES carries
        # exactly that and was rejected by this check.
        if (m and k in HDR_OPTS and m.group(1) == "charset" and
                re.match(r"\s*content-type\s*:", v, re.I)):
            m = None
        if m:
            raise SystemExit(
                "%s: %s: opt %s=... swallowed %r -- a `\\;` escaped the "
                "separator, so %r is part of this VALUE instead of being its "
                "own opt. The generated C would carry the wrong %s.\n  %s=%s"
                % (r["_src"], r["id"], k, m.group(1), m.group(1), k, k, v[:160]))
    return parsed


# Bidirectional-control characters. A publisher's own name can carry them
# (Wikidata's label for Q3809312 opens with three LEFT-TO-RIGHT MARKs); written
# raw into a C source they are what -Wbidi-chars (gcc 12+) reports, six
# warnings in a tree held at zero. As universal character names the compiled
# string is byte-for-byte the same and the source holds no invisible control.
BIDI_CONTROLS = "\u200e\u200f\u202a\u202b\u202c\u202d\u202e\u2066\u2067\u2068\u2069"


def cstr(s, indent="      "):
    """A C string literal, wrapped so no generated line runs long."""
    s = s.replace("\\", "\\\\").replace('"', '\\"')
    for ch in BIDI_CONTROLS:
        s = s.replace(ch, "\\u%04X" % ord(ch))
    out, line = [], ""
    for word in s.split(" "):
        if line and len(line) + len(word) + 1 > 64:
            out.append(line)
            line = word
        else:
            line = (line + " " + word) if line else word
    if line:
        out.append(line)
    if len(out) == 1:
        return '"%s"' % out[0]
    body = ("\n" + indent).join('"%s "' % x for x in out[:-1])
    return body + "\n" + indent + '"%s"' % out[-1]



def emit_row(r):
    """One hp_source initialiser."""
    o = {}
    # WHY THE TWO CHECKS BELOW EXIST.
    #
    # `o[k] = v` is last-wins, and it used to be the only thing here. That made
    # two different failures invisible at generation time:
    #
    #   1. A DUPLICATED KEY. OSM_API_CHANGESETS_BLACKSEA carried
    #      `interval=86400\;pagination_ok=...;interval=86400`. The stray
    #      backslash escaped the separator, so the FIRST token parsed as the
    #      key `interval` with the value `86400;pagination_ok=OSM refuses...`,
    #      and the trailing duplicate then overwrote it with a clean 86400.
    #      The generated C was correct -- purely by accident of ordering -- so
    #      nothing downstream complained, while `pagination_ok` was swallowed
    #      into the bad value and never registered at all.
    #
    #      Worse, tools/audit_batch_reachable.py reads the same manifest with a
    #      FIRST-wins `opt()` lookup, so it saw interval="86400;pagination_ok=…",
    #      failed `.isdigit()`, and reported the row as "static URL and no
    #      interval -- never runs" (house rule 3) about a row that in fact runs
    #      daily. Two tools disagreeing about the same manifest line is the real
    #      defect; rejecting the duplicate outright removes the ambiguity
    #      instead of trying to keep two parsers in agreement forever.
    #
    #   2. A NON-INTEGER INT OPT. Those are emitted unquoted as
    #      `.interval = <v>,`, so a malformed value does not become a wrong
    #      number -- it becomes a C syntax error several hundred lines into a
    #      generated file, blamed on the table rather than on the manifest row
    #      that caused it. Checking here names the row.
    parsed = validate_opts(r)
    for k, v in parsed.items():
        if k in DOC_OPTS:
            if not v:
                raise SystemExit("%s: %s needs a reason" % (r["_src"], k))
            continue
        if k not in STR_OPTS and k not in INT_OPTS and k not in HDR_OPTS:
            raise SystemExit("%s: unknown opt %r" % (r["_src"], k))
        if k in INT_OPTS:
            body = v[1:] if v[:1] == "-" else v
            if not body.isdigit():
                raise SystemExit("%s: %s: opt %s=%r is not an integer"
                                 % (r["_src"], r["id"], k, v))
        o[k] = v
    if AUTO["mode"] == "gis" and "collector" not in o:
        # An ArcGIS/WFS layer row: `<region>_gis_<theme>` from the LAYER's own
        # name by the ordered rules of tools/split_beats_by_theme.py (the same
        # rules that split the shipped beats); `_other` when none matches.
        import split_beats_by_theme as _S
        _layer = r["name"].split(" \u2014 ", 1)[-1]
        _theme, _how = _S.theme_of(_layer, _S.service_of(r["url"]), r["category"])
        o["collector"] = "%s_gis_%s" % (AUTO["region"], _theme)
    hdrs = [o.pop(h) for h in HDR_OPTS if h in o]
    L = ['  { .id = "%s", .name = %s,' % (r["id"], cstr(r["name"]))]
    if r["name_ja"]:
        # escaped like .name: a feed title carrying a double quote (Medina NY's
        # alerts feed is titled "Village of Medina") broke the build of batch 44
        L.append('    .name_ja = "%s",' % r["name_ja"].replace("\\", "\\\\").replace('"', '\\"'))
    L.append('    .category = "%s", .portal = "%s",'
             % (r["category"], r["portal"]))
    L.append('    .record_type = "%s",' % r["record_type"])
    tags = ",".join('\\"%s\\"' % t.strip()
                    for t in r["tags"].split(",") if t.strip())
    if tags:
        L.append('    .tags = "%s",' % tags)
    L.append('    .mode = %s, .want = %s, .free_tier = %s,'
             % (MODE[r["mode"]], WANT[r["want"]], o.pop("free_tier", "1")))
    L.append('    .url = "%s",' % r["url"].replace('"', '\\"'))
    if hdrs:
        L.append('    .headers = { %s },'
                 % ", ".join('"%s"' % h.replace('"', '\\"') for h in hdrs))
    for k in sorted(o):
        if k in STR_OPTS:
            # backslash first: a JSON post_body carries \" inside its strings (batch 95 Mass511)
            L.append('    .%s = "%s",' % (k, o[k].replace("\\", "\\\\").replace('"', '\\"')))
        else:
            L.append('    .%s = %s,' % (k, o[k]))
    L.append('    .description = %s },' % cstr(r["description"]))
    return "\n".join(L)


HEADER = '''/* collectors/pivot/table/%(pfx)s_%(g)s.c -- batch %(batch)s: %(blurb)s
 *
 * Every row here names a machine-readable endpoint that was proof-of-life
 * verified before it was written: fetched over the wire by
 * collectors/verify_feeds.py, parsed in its declared mode, and confirmed to
 * yield at least one real record. Rows whose endpoint answered but produced
 * an empty result set were rejected rather than shipped -- a source that is
 * structurally guaranteed to emit nothing on every run is the exact failure
 * the no-fabrication rule exists to prevent.
 *
 * The observed shape and record count for each row are recorded in
 * docs/verified-sources-batch%(batch)s.tsv; the candidates that failed are kept as
 * data in docs/rejected-sources-batch%(batch)s.tsv rather than silently dropped.
 *
 * Generated by tools/gen_hp_batch.py from
 * docs/candidate-sources-batch%(batch)s.%(g)s.txt — scaffolded from it ONCE.
 * This file is the maintained copy from here on: repairs carry the live counts
 * that justify them, which the manifest has nowhere to put. Regenerating over
 * it reverts them, so the generator refuses to without --force. See CLAUDE.md,
 * "Batch tooling".
 */
#include "lib/hpengine.h"

static const hp_source %(tbl)s[] = {
'''


# hp_source fields a manifest sets through a COLUMN (manifest.COLS) or a
# dedicated opt rather than the generic STR_OPTS/INT_OPTS path, so the
# struct-coverage check below does not expect them in those tables.
#   headers      header1..header3 (HDR_OPTS), emitted as an initialiser list
#   free_tier    an INT opt, but emitted beside mode/want, not in the loop
#   mode, want   columns, mapped through MODE / WANT
COLUMN_FIELDS = {"id", "name", "name_ja", "category", "record_type", "tags",
                 "portal", "url", "description", "mode", "want", "headers"}


def struct_fields(header=None):
    """Field names of `struct hp_source` in lib/hpengine.h (comments
    stripped; `const char *a, *b;` gives both; `headers[5]` gives headers)."""
    header = header or os.path.join(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__))), "lib", "hpengine.h")
    src = open(header, encoding="utf-8").read()
    m = re.search(r"typedef struct[^{]*\{(.*?)\}\s*hp_source\s*;", src, re.S)
    if not m:
        return set()
    body = re.sub(r"/\*.*?\*/|//[^\n]*", " ", m.group(1), flags=re.S)
    out = set()
    for decl in body.split(";"):
        decl = " ".join(decl.split())
        if not decl or "(" in decl:
            continue
        for part in decl.split(","):
            nm = re.search(r"([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*$", part)
            if nm:
                out.add(nm.group(1))
    return out


def enum_modes(header=None):
    header = header or os.path.join(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__))), "lib", "hpengine.h")
    src = re.sub(r"/\*.*?\*/", " ", open(header, encoding="utf-8").read(), flags=re.S)
    m = re.search(r"typedef enum\s*\{([^}]*HP_JSON[^}]*)\}\s*hp_mode\s*;", src, re.S)
    return set(re.findall(r"\b(HP_[A-Z]+)\s*=", m.group(1))) if m else set()


def self_test():
    """Every hp_source field reachable from a manifest, every hp_mode
    nameable. page_resume, page_walk and lang/layer each reached the engine
    without reaching this generator, and the first batch to need one had
    every such row rejected as an unknown opt."""
    # a bidi control reaches the C as a universal character name, never raw
    assert cstr("Ale - \u200e\u200eX") == '"Ale - \\u200E\\u200EX"', cstr("Ale - \u200e\u200eX")
    fields = struct_fields()
    bad = []
    if len(fields) < 40:
        bad.append("parsed only %d hp_source fields from lib/hpengine.h" % len(fields))
    missing = sorted(fields - STR_OPTS - INT_OPTS - COLUMN_FIELDS - {"free_tier"})
    if missing:
        bad.append("hp_source fields no manifest can set: %s (add them to "
                   "STR_OPTS/INT_OPTS, or to COLUMN_FIELDS with a reason)" % ", ".join(missing))
    stale = sorted((STR_OPTS | INT_OPTS) - fields)
    if stale:
        bad.append("opts that name no hp_source field: %s" % ", ".join(stale))
    modes = enum_modes()
    if not modes:
        bad.append("parsed no hp_mode values from lib/hpengine.h")
    unmapped = sorted(modes - set(MODE.values()))
    if unmapped:
        bad.append("hp_mode values no manifest mode maps to: %s" % ", ".join(unmapped))
    for b in bad:
        print("gen_hp_batch SELF-TEST FAIL  " + b)
    return not bad


def main():
    if "--self-test" in sys.argv[1:]:
        ok = self_test()
        print("gen_hp_batch fixtures: %s" % ("all pass" if ok else "FAILED"))
        return 0 if ok else 2
    ap = argparse.ArgumentParser()
    ap.add_argument("manifests", nargs="+")
    ap.add_argument("--probe-out",
                    help="write id<TAB>probe_url for collectors/verify_feeds.py")
    ap.add_argument("--outdir")
    ap.add_argument("--pass-ids",
                    help="file of ids proven to emit; every other row is skipped")
    ap.add_argument("--group", action="append", default=[],
                    help="GROUP:blurb -- group is the manifest file stem")
    # Batches reuse beat names: batch 18 and batch 19 both have a `sigint`
    # group, and without a per-batch prefix both would generate hp3_sigint.c --
    # the later batch silently overwriting the earlier one's table. Namespace
    # the output file, never the group name.
    ap.add_argument("--batch", default="18", help="batch number used in the file header")
    ap.add_argument("--prefix", default="hp3",
                    help="output filename prefix, e.g. hp3b19 (default hp3)")
    ap.add_argument("--force", action="store_true",
                    help="overwrite a table file that already exists. Without "
                         "it an existing file is left alone and the number of "
                         "lines that would have changed is reported: a shipped "
                         "table is hand-maintained after its first generation, "
                         "and regenerating reverts repairs the manifest never "
                         "learned about")
    ap.add_argument("--auto-collector", choices=["none", "gis"], default="none",
                    help="gis: a row with no collector= opt gets "
                         "<region>_gis_<theme>, the theme read from the layer "
                         "name by tools/split_beats_by_theme.py. Default none: "
                         "the collector is the table's file name, which is "
                         "wrong for any beat that mixes kinds of thing")
    ap.add_argument("--region", default="world", choices=["us", "eu", "jp", "world"],
                    help="region part of an --auto-collector key")
    a = ap.parse_args()
    AUTO["mode"] = None if a.auto_collector == "none" else a.auto_collector
    AUTO["region"] = a.region

    rows = load(a.manifests)
    sys.stderr.write("%d manifest rows\n" % len(rows))

    if a.probe_out:
        with open(a.probe_out, "w", encoding="utf-8", newline="\n") as fh:
            for r in rows:
                fh.write("%s\t%s\n" % (r["id"], r["probe"]))
        sys.stderr.write("wrote %s\n" % a.probe_out)
        return

    if a.pass_ids:
        keep = set(x.strip() for x in open(a.pass_ids, encoding="utf-8")
                   if x.strip())
        before = len(rows)
        rows = [r for r in rows if r["id"] in keep]
        sys.stderr.write("proof-of-life filter: %d of %d rows kept\n"
                         % (len(rows), before))

    if not a.outdir:
        return

    blurbs = dict(g.split(":", 1) for g in a.group)
    groups = {}
    for r in rows:
        # Derive the group from the manifest filename, for any batch number.
        # This used to strip a hardcoded "candidate-sources-batch18." prefix, so
        # a batch-19 manifest produced a group of
        # "candidate-sources-batch19.energyenv" -- which became an array name
        # containing '-' and '.' and would not compile.
        stem = os.path.basename(r["_src"].rsplit(":", 1)[0])
        stem = re.sub(r"^candidate-sources-batch\d+\.", "", stem)
        stem = re.sub(r"\.txt$", "", stem)
        groups.setdefault(stem, []).append(r)

    total = 0
    refused = 0
    for g, rs in sorted(groups.items()):
        tbl = a.prefix.upper() + "_" + g.upper()
        path = os.path.join(a.outdir, "%s_%s.c" % (a.prefix, g))
        # A generated table stops being generated the moment someone repairs a
        # row in it, and every repair round in this repo's history has done
        # exactly that: fixed the C, left the manifest behind. Measured
        # 2026-09-11 across all batch manifests: 48 of 79 beats already differ
        # from what their manifest produces — 62,461 lines, and the direction is
        # always the same. The C carries `id_keys = "公司代號+姓名+職稱"` with
        # the live counts that proved it; the manifest still says `公司代號`.
        # Regenerating would revert verified repairs and silently re-break the
        # sources, which is why writing over an existing file now needs to be
        # asked for. `--force` is the answer when the manifest really is ahead
        # (a whole beat re-authored); a diff is the answer the rest of the time.
        if os.path.exists(path) and not a.force:
            try:
                old = open(path, encoding="utf-8").read().splitlines()
            except OSError:
                old = []
            new = (HEADER % {"g": g, "blurb": blurbs.get(g, g), "tbl": tbl,
                             "pfx": a.prefix, "batch": a.batch}
                   + "\n\n".join(emit_row(r) for r in rs)
                   + "\n};\n\nHP_REGISTER_TABLE(%s)\n" % tbl).splitlines()
            import difflib
            ndiff = sum(1 for l in difflib.unified_diff(old, new, n=0)
                        if l[:1] in "+-" and l[:3] not in ("+++", "---"))
            sys.stderr.write(
                "%-46s EXISTS — refusing to overwrite (%d line(s) would change).\n"
                "%s  diff it first; pass --force only if the manifest is the newer copy.\n"
                % (path, ndiff, " " * 46))
            refused += 1
            continue
        with open(path, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(HEADER % {"g": g, "blurb": blurbs.get(g, g), "tbl": tbl, "pfx": a.prefix, "batch": a.batch})
            fh.write("\n\n".join(emit_row(r) for r in rs))
            fh.write("\n};\n\nHP_REGISTER_TABLE(%s)\n" % tbl)
        sys.stderr.write("%-46s %4d rows\n" % (path, len(rs)))
        total += len(rs)
    sys.stderr.write("total %d rows\n" % total)
    if refused:
        sys.stderr.write(
            "%d existing table(s) left untouched. The C is the maintained copy "
            "once a batch has shipped; the manifest is the record of how it was "
            "probed. See CLAUDE.md, \"Batch tooling\".\n" % refused)


if __name__ == "__main__":
    sys.exit(main())
