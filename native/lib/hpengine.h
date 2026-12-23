/* lib/hpengine.h — the "high-penetrancy" record engine.
 *
 * WHY THIS EXISTS. The registry already had ~2200 sources, but most of them
 * are one HTTP call deep: a search endpoint that answers "does this name
 * appear?" and stops. Penetrancy is the other axis — how far past the search
 * hit a source reaches into the underlying record: the officers behind a
 * company, the persons with significant control behind the officers, the
 * charges filed against the company, the routing history behind an ASN, the
 * inspection detentions behind a ship's IMO number. Those endpoints exist and
 * are public; nobody had wired them because each one needs its own fetch +
 * parse, and 300 bespoke parsers is 30k lines nobody can audit.
 *
 * So: one engine, N declarative rows. A row names a real endpoint, how to
 * build its URL from the pivot entity, and (optionally) the follow-up endpoint
 * that turns a list hit into a full record. Everything emitted is REAL fetched
 * content — the engine has no fixture path, no fallback table, no synthesized
 * row. It cannot fabricate: it only ever forwards fields that came back over
 * the wire. When the fetch fails, the credential is missing, or the shape is
 * not what a row expected, it emits nothing and says so (honest empty), in
 * line with SOURCE_REALITY_REPORT.md's no-fabrication rule.
 *
 * The emitted intel_item keeps EVERY scalar field of the upstream record in
 * properties (flattened, dotted keys), not a hand-picked three. That is the
 * point: the record, not a headline.
 */
#ifndef JO_HPENGINE_H
#define JO_HPENGINE_H

#include "../source.h"

typedef enum {
  HP_JSON = 0,   /* JSON document → record array (or the root object)      */
  HP_HTML = 1,   /* server-rendered listing → real <a> hits                */
  HP_CSV  = 2,   /* CSV/TSV with a header row → one record per row         */
  /* XML document → one record per repeated element. Added because the most
   * authoritative sanctions lists in existence — the UK OFSI consolidated
   * list, the EU financial sanctions file and the Swiss SECO whole list — are
   * published as XML and only as XML, and every one of them was unreachable:
   * hp_run's switch fell through to hp_run_json, cJSON refused the body, and
   * the row emitted nothing forever while still registering as a source.
   * `array_path` names the record element; leave it empty to auto-detect the
   * most repeated one. */
  HP_XML  = 3,
  HP_XLSX = 4,   /* one worksheet -> CSV via lib/xlsx.c, then the csv path */
  /* "Record-jar": `Key: Value` lines, records separated by a line of `%%`,
   * continuation lines indented. This is the format of the IANA registries —
   * the language-subtag registry (RFC 5646 §3.1.2) above all — and it is not
   * CSV, JSON or XML, so before this mode existed the only way to declare such
   * a row was to lie about its shape. IANA_LANGUAGE_SUBTAGS was declared
   * HP_CSV, which made every LINE a "record": 49,312 emitted, 19,461 stored,
   * 29,851 lost per pass, and the rows it did store were fragments like
   * `Description: Afar` rather than subtag records. The real file holds ~9,600
   * subtags. A repeated key inside one record (IANA gives a subtag several
   * `Description:` lines) is JOINED with "; " rather than overwritten, because
   * dropping the later ones would discard real content. */
  HP_RECJAR = 5,
  /* NDJSON / JSON Lines: one complete JSON value per line, no enclosing array
   * and no commas between records. Added because two of the most useful
   * machine-readable feeds in the software-supply-chain space publish only in
   * this shape and were therefore undeclarable:
   *
   *   index.golang.org/index   the GLOBAL Go module publish stream, every
   *                            {Path, Version, Timestamp} since 2019, paged by
   *                            a `since` cursor taken from the last record
   *   index.crates.io/<a>/<b>/<name>
   *                            the crates.io sparse index — one line per
   *                            version with its full dependency list,
   *                            features, yanked flag, checksum and pubtime
   *
   * Declaring either as HP_JSON gets `cJSON_Parse` refusing the body at the
   * second line, so the row emits nothing forever while still registering —
   * the same invisible nothing an EMPTY_RESULTSET source is. Declaring them
   * HP_CSV would make every line one unqueryable cell, which is the mistake
   * IANA_LANGUAGE_SUBTAGS made above.
   *
   * Implemented by rewriting the lines into ONE JSON array and handing that to
   * the HP_JSON path, deliberately rather than as a parallel record loop:
   * array_path, title_keys, id_keys, date_keys, the content-hash collision
   * guard, the detail second hop, record caps, paging and every disclosure
   * notice then apply to an NDJSON row exactly as they do to a JSON one. The
   * cost is holding the body twice while it is converted, which is why this
   * mode is for line-oriented FEEDS and not for bulk dumps.
   *
   * A line that is not valid JSON is a LOST RECORD, not an empty slot: it is
   * counted into `malformed`, reported in the run line, and disclosed as a
   * collector-truncation-notice. Silently skipping it is what would make a
   * feed that half-broke upstream look complete. */
  HP_NDJSON = 6,
} hp_mode;

/* Shape gate: a row that only makes sense for a domain must not burn a request
 * on a person's name. Mismatch = skip (0 emitted), never a fabricated answer. */
typedef enum {
  HP_ANY = 0,
  HP_DOMAIN,     /* has a dot, no spaces (host, or a URL/email we reduce)   */
  HP_IP,         /* dotted-quad                                            */
  HP_EMAIL,
  HP_NUMERIC,    /* contains ≥4 digits (CIK, SIREN, IMO, MMSI, KRS, LEI…)  */
  HP_HASH,       /* 32/40/64 hex (md5/sha1/sha256)                          */
  HP_ICAO24,     /* 6 hex chars — a Mode-S / ICAO24 aircraft address        */
  HP_ETH,        /* 0x + 40 hex                                            */
  HP_BTC,        /* base58/bech32-ish bitcoin address                      */
  HP_ASN,        /* AS1234 / 1234                                          */
} hp_want;

/* One collector. Only `id`, `name`, `url` and the identity fields are
 * mandatory; everything else has a working default.
 *
 * URL / body / header templates expand these tokens (all URL-encoded except
 * {Q}, which is the raw entity for POST-JSON bodies):
 *   {q}      entity, URL-encoded            {Q}       entity, raw
 *   {qd}     digits only (CIK/SIREN/IMO)    {qc}      digits zero-padded to 10
 *   {qh}     host part of a URL/email       {qu}      local part of an email
 *   {ql}/{qU} lower/upper-cased entity      {qn}      spaces stripped
 *   {qlat}/{qlon}  the two numbers of a "lat,lon" coordinate entity; a row
 *            using them does not fire for an entity that is not such a pair
 *   {qa}/{qb}  the halves of a "system:name" or "system/name" entity, split at
 *            the first ':' or '/' ({qa} lower-cased); same no-fire rule
 *   {key}    credential from key_env        {keyb64}  base64("<key>:")
 *   {key1}/{key2}  a key stored "first:second", split at the first ':'
 *            (client id and secret, e-mail and password); the row does not
 *            fire when the key holds no ':'
 *   {keybasic} base64 of the key as stored, for a basic-auth pair kept whole
 *   {token}  the access token token_url exchanged the key for (headers only)
 *   {qptr}   reverse-DNS name of an IP entity (d.c.b.a.in-addr.arpa, or the
 *            ip6.arpa nibbles); the row does not fire for a non-address
 *   {qbin}   at most the first 8 digits of the entity (a card BIN/IIN); a
 *            row using it does not fire for fewer than 6 digits, and never
 *            sends more than 8
 *   {qaddr}  one PUBLIC address the host entity resolves to (IPv4 first);
 *            resolved only for a row that names it, and never a loopback,
 *            private, link-local or CGNAT address — the row does not fire
 *   {qjson}  the entity inside a quoted JSON string in a POST body: '"' and
 *            '\\' backslash-escaped, a control character as \u00XX; not
 *            URL-encoded. Use it where {Q} would end the string
 *   {qsql}   the entity inside a quoted SQL string literal, then URL-encoded
 *   {qpath}  the entity as PATH segments, each encoded and '/' kept
 *            ("gb/00102498"); never fires for an empty, "." or ".." segment
 *   {ago:<seconds>}  RFC 3339 UTC of (now - seconds). NOT entity-derived: it
 *            is for an upstream whose only ordering is "everything at or
 *            after this instant" and which offers no reverse order and no
 *            "latest" — index.golang.org is exactly that, append-only from
 *            2019-04-10, so `since={ago:7200}` is the difference between the
 *            live publish tail and re-reading 2019 on every run. Expanded
 *            once per run, not per page.
 * The detail (second-hop) URL additionally expands {v} — the value picked out
 * of the list record by `detail_key`. */
typedef struct hp_source {
  const char *id;             /* registry id — unique across the whole set  */
  const char *name;
  const char *name_ja;
  const char *collector;      /* NULL → "osint"                            */
  const char *category;       /* NULL → "investigation"                    */
  const char *type;           /* NULL → "api"                              */
  const char *portal;         /* human-facing base URL (source_def.url)    */
  const char *description;
  const char *record_type;    /* stamped on every emitted item             */
  const char *tags;           /* extra JSON array members, e.g. "\"uk\""   */
  /* BCP-47-ish language of the upstream's own text. NULL → "en", which is the
   * only value this engine used to emit: every row was stamped English no
   * matter what it fetched. That is a claim about the content, and it was wrong
   * for a Brazilian transparency portal or a Korean disclosure filing — the
   * translate and search paths downstream read it. */
  const char *lang;

  hp_mode mode;
  hp_want want;

  /* endpoint template (required). Besides the entity tokens ({q} …) it takes
   * {date:FORMAT} / {date:FORMAT:±N}: today's UTC date shifted N days, through
   * strftime — for an upstream that answers one day at a time. */
  const char *url;
  const char *post_body;      /* non-NULL → POST with this body template   */
  const char *content_type;   /* NULL → "application/json" when posting    */
  const char *headers[5];     /* extra header templates, NULL-terminated   */
  const char *key_env;        /* required credential env var; NULL = free  */
  /* A SECOND credential variable, for a service whose credential is two values
   * (a client id and its secret, an account and its password). When set,
   * {key1} is key_env's value and {key2} this one's, and {keybasic} is
   * base64("<key1>:<key2>"); the run is gated until BOTH are set. Without it a
   * row can still take two values from one variable stored "first:second".
   * Two variables match how the tree already names them (flight_adsb.c reads
   * OPENSKY_CLIENT_ID and OPENSKY_CLIENT_SECRET). */
  const char *key_env2;
  /* OAuth: an upstream that refuses the credential itself and wants a token
   * minted from it. Once a run the engine POSTs `token_body` (entity and key
   * tokens expanded; JSON when it starts with '{', else a form) to
   * `token_url`, reads the string at `token_path` (default "access_token")
   * and offers it as {token}, which belongs in a header:
   *   key_env=OPENSKY_CLIENT   (stored "client_id:client_secret")
   *   token_url=https://auth.opensky-network.org/…/openid-connect/token
   *   token_body=grant_type=client_credentials&client_id={key1}&client_secret={key2}
   *   header1=Authorization: Bearer {token}
   * A refused token request is rc=-1 and the run makes no data request. */
  const char *token_url;
  const char *token_body;
  const char *token_path;

  /* JSON shaping. All optional: with no array_path the engine finds the
   * densest array of objects itself, and with no *_keys it falls back to a
   * conventional key list — a row whose upstream changed shape degrades to
   * fewer resolved fields, never to invented ones.
   *
   * `array_path = "."` is THE ROOT of the document, and a row whose upstream
   * answers with a bare JSON array should say so rather than leave the choice
   * to discovery. Discovery picks the DENSEST array of objects, which is not
   * the root whenever a root record carries a longer nested array of its own:
   * hex.pm's `?sort=updated_at` returns 100 package objects, each with its own
   * `releases` array, and on a 60-page walk the engine mined `[33].releases`
   * (133 records) instead of the root (100) on 34 of those pages — 9,643
   * records emitted where the 60 pages hold 6,000, keyed on a field the
   * release entries do not have, 2,881 of them collapsing at the sink
   * (measured 2026-10-04, batch 33). Declaring `array_path = "."` took the
   * same row to 6,000 emitted and 6,000 stored.
   *
   * It is reported, not silent — the engine stamps a shape notice naming the
   * array it mined, the runner-up, and the pages it happened on — but the
   * notice is a record in the database, not a build error, so a row that is
   * never read after its first run keeps doing it. */
  const char *array_path;     /* dotted path ("a.b.c"), "." = the root,
                               * "" / NULL = auto-detect; HP_JSON only:
                               * "a+b+c" emits several sibling arrays of one
                               * response (each part resolved as above)     */
  const char *title_keys;     /* comma-separated candidates, first wins     */
  /* Record identity — the uid the sink upserts on. FIRST-MATCH per record:
   * the engine takes the first listed key that resolves to a non-empty value
   * and never looks at the rest, so the ORDER is the declaration. A feed
   * that points several items at one section page (IPA's newsonly-rss.rdf,
   * three items → one /about/ link) collides on `link`, and the sink keeps
   * one of them; declare `guid` or `title` FIRST in that case, and `link`
   * after as the fallback for items that carry neither. The collision guard
   * disambiguates records that merely share a key within one page, but a
   * key that is not the identity is still the wrong key.
   *
   * `+` COMPOSES, `,` CHOOSES. `"a+b+c"` joins all three parts with '|' into
   * one key; `"a,b,c"` picks whichever of the three appears first. They nest:
   * `"a+b,c"` means "a+b, or else c". Use `+` whenever a record's identity is
   * a TUPLE OF DIMENSIONS — one row per country x week x age group, per firm
   * x period x tier — which is most statistical and regulatory tables.
   *
   * This distinction is the single easiest thing to get wrong here, and it
   * fails silently: 26 rows written in the 2026-09 fix pass declared
   * `"year,quarter,item"` MEANING a composite, and got "key on `year`". They
   * looked correct because the in-page collision guard content-hashes rows
   * that collide within ONE page — the same key recurring on a LATER page
   * still collapsed at the sink. FINRA_OTC_BLOCKS emitted 2,000 and stored
   * 476 (= its distinct first-token values) until it became `+`, then 2,000.
   * A missing part joins as empty rather than failing the whole key (a
   * dimension may legitimately be null); at least one part must be present;
   * an over-long composite becomes its FNV hex rather than being truncated,
   * because truncation would manufacture collisions in the very field meant
   * to prevent them. */
  const char *id_keys;
  /* `a+b` — fields EVERY real record carries. A record missing any of them
   * (absent, or empty, which the flattener drops) is the upstream's
   * placeholder, not a record: counted with the empty slots and not stored.
   * For a dataset that publishes one all-blank row while a period is not out
   * yet (TWSE's t187ap07_X_ci: only the table date filled). Off when NULL. */
  const char *require_keys;
  const char *link_keys;
  const char *link_tmpl;      /* {v} = link_keys value; else the raw value  */
  const char *date_keys;
  const char *body_keys;
  const char *lat_key, *lon_key;
  /* One field holding both coordinates as "a,b" (or "a b"): `latlon_key`
   * reads it as lat,lon; `lonlat_key` as lon,lat. CALIL's library directory
   * ships `geocode: "139.69,35.68"` — 7,606 geocoded branches that
   * lat_key/lon_key, which each name a whole field, could not place. */
  const char *latlon_key, *lonlat_key;

  /* HTML mode */
  const char *href_must;      /* anchor href must contain this (NULL = any) */
  /* Base URL for resolving a relative href. Every href that is not absolute
   * is resolved per RFC 3986 against, in order: this field when set, the
   * page's own `<base href>` when it has one, else the URL the page was
   * fetched from. Before this the engine only ever PREFIXED a root-relative
   * href with `base`, so a listing that links `../profile/x.htm` or
   * `meisai/y.htm` — Sangiin, courts.go.jp, Yamaha's advisories, EC-CUBE —
   * stored an unreachable link, or the row was rejected. Set it only to
   * override the page's own context (a listing served from one host that
   * links into another). */
  const char *base;

  /* Second hop — the actual penetrancy. detail_max 0 (the default) deepens
   * EVERY list record, bounded operationally by $JO_HP_DETAIL_MAX (default
   * 1,000) and by $JO_HP_DETAIL_SEC of detail fetching per run (default 120;
   * the host gate paces each hop, so time is the honest politeness unit).
   * Records that were not deepened carry `_detail_pending: true`, and the run
   * files ONE collector-truncation-notice counting fetched vs pending — an
   * un-fetched detail is reported, not quietly treated as absent. Every mode
   * deepens (JSON, XML, CSV/XLSX columns, HTML anchors' title/url/id), the hop
   * carries the row's own headers ({key} expanded) and is parsed as JSON.
   *
   * THE BUDGET ROTATES (2026-12-13). A scheduled run's hops start where the
   * previous run's budget stopped, not at record 0: the position is stored as
   * `d=<record index>` through source_ctx resume_in / resume_out, and when the
   * hops reach the end of the list the next run starts again at 0. Every run
   * used to start at 0, so a row whose budget ran out part-way deepened the
   * same head for ever and never the tail (vn-admin-districts: 290 of 696
   * every run). Records ahead of a run's start are still emitted, pending, and
   * the sink keeps the detail fields an earlier run stored for them
   * (core/intel.c, DETAIL CARRIED OVER: `_detail_carried_from` names when).
   * The truncation notice's `detail_window` says which records this run's
   * hops read and where the next run starts. It does not rotate on an entity
   * run, nor on a page_resume or window_days row, which own the position and
   * read a different slice every run. A collection whose ORDER changes between
   * runs is still covered, only less evenly. While a `d=` position is stored
   * the scheduler sees a cycle in progress (core/scheduler.c, sched_row_base),
   * as for page_resume: a static-cadence row runs daily until its hops reach
   * the end of the list, then returns to its own cadence. */
  const char *detail_url;     /* template, {v} from detail_key              */
  const char *detail_key;     /* field in the list record holding the id    */
  const char *detail_path;    /* array_path for the detail doc (or NULL)    */
  int         detail_max;     /* 0 = every record (see JO_HP_DETAIL_MAX)    */

  /* Pagination — part of the exhaustive-use rule
   * (docs/SOURCE_EXHAUSTIVENESS.md): a paged endpoint that is read once has
   * silently discarded every page after the first. Set ONE of these and the
   * engine keeps fetching until the upstream stops producing records.
   *   next_path   — dotted path to an absolute "next page" URL in the response
   *   page_param  — query parameter to append/increment ("page", "offset", …)
   *   {page}      — a token IN THE URL, substituted with the page number, for
   *                 an upstream that pages by path segment (kanpou.ai's
   *                 /tosan/p/N). Same page_start / page_zero_based / page_max
   *                 semantics as page_param, and the same stop rules (an
   *                 empty or repeated page ends the walk). Mutually exclusive
   *                 with page_param: gen_hp_batch.py rejects a row with both.
   * page_size is what one page returns (needed for offset-style paging), and
   * page_max bounds the walk (default jo_page_max(), 20 pages, raised or
   * lowered for the whole tree by $JO_PAGE_MAX — lib/pagewalk.c) so a runaway
   * feed cannot spin forever — when that bound bites it is stamped on every record, never
   * silent. $JO_PAGE_MAX brakes a declared page_max too (jo_page_max_for, hptest
   * 40f), which is how tools/audit_cycle_advance.py asks each cycling row
   * what its second page answers without reading a hundred pages. */
  /* Dotted path to the next-page cursor or URL in the response. A segment of
   * `$last` is the final element of an array, for an upstream whose cursor is
   * the last record's own field rather than anything in an envelope: the Go
   * module index publishes no next link and pages by `since=<the Timestamp of
   * the last record it gave you>`, so the row declares
   * `next_path=$last.Timestamp` with a `next_tmpl` that spends it. */
  const char *next_path;
  /* Template for building the next-page URL from the value `next_path`
   * resolved to, with `{v}` standing for that value (URL-encoded).
   *
   * `next_path` alone assumes the upstream hands back an absolute URL. OAI-PMH
   * hands back an opaque `resumptionToken` instead, and the continuation
   * request is `?verb=ListRecords&resumptionToken=<token>` — with
   * metadataPrefix deliberately NOT repeated, which the protocol forbids. A
   * bare token used as a URL simply fails, so before this existed every
   * OAI-PMH row read its first page and stopped: 100 records of a repository
   * holding 69,738, silently, which is precisely what house rule 2 forbids.
   *
   *   next_path=resumptionToken
   *   next_tmpl=https://x.repo.nii.ac.jp/oai?verb=ListRecords&resumptionToken={v}
   */
  const char *next_tmpl;
  /* The continuation request's POST BODY, for an upstream that takes its
   * cursor there instead of in the URL: `{v}` is the value at `next_path`,
   * inserted as sent (not URL-encoded), and the entity tokens expand as in
   * `post_body`. OSV is the case —
   *   post_body={"package":{"purl":"{Q}"}}
   *   next_path=next_page_token
   *   next_body={"package":{"purl":"{Q}"},"page_token":"{v}"}
   * Without it such a row read its first page and stopped, which batch 70
   * shipped with a pagination_ok saying so. Only with `post_body`. */
  const char *next_body;
  const char *page_param;
  int         page_start;     /* first value of page_param (default 1, or 0
                               * when the param name contains "offset")      */
  /* `page_start` cannot express "this API's first page is 0", because 0 is
   * also its unset value and the engine coerces that to 1 for a non-offset
   * param. A 0-based API (CKAN's `start`, opendata.ch's `page`) therefore had
   * its first extra page computed as 2 and page 1 was never fetched — silent
   * data loss on every paged read. Set this instead of hunting for a negative
   * `page_start` that happens to cancel out. */
  int         page_zero_based;/* 1 = the first page is numbered 0, not 1      */
  int         page_size;      /* records per page, for offset-style paging    */
  int         page_max;       /* max pages to walk (default jo_page_max())   */
  /* Walk pages the way a VJSON collector is walked, for a row that declares
   * none of next_path / page_param / {page}: the server's own next link, else
   * the cursor its declared page size pairs with, advanced only while pages
   * come back full (jsonlist_next_page — one decision for both engines).
   * Opt-in, and HP_JSON only: it exists so a verified list collector moved onto
   * this engine to walk its detail hop does not lose every page after the
   * first. The ceiling is page_max when set, else jo_page_max() — 20, under
   * $JO_PAGE_MAX or the legacy $JO_JSONLIST_PAGE_MAX. */
  int         page_walk;

  /* HP_JSON: the path to a sibling array of COLUMN NAMES, for a response whose
   * records are themselves ARRAYS — a JSON "table". Two national parliaments
   * publish exactly this and nothing else could key it:
   *
   *   Eduskunta  {"columnNames":["personId","lastname",…],
   *               "rowData":[["1","Marin",…], …]}
   *     array_path=rowData   row_header_path=columnNames
   *   Austria    {"header":[{"label":"GP_CODE",…},…],
   *               "rows":[["XXII","VER",…], …]}
   *     array_path=rows      row_header_path=header
   *
   * Without it such a record flattens POSITIONALLY (".0", ".1", …), so a row's
   * title_keys and id_keys would be positions whose meaning the upstream can
   * change silently — the hazard this tree records for batch 46's generator and
   * for the ECB workbook's two differently-shaped sheets. A header entry may be
   * a bare string or an object naming the column (`label`, else `feld_name`,
   * else `name`). A cell past the header's end keeps its positional name
   * rather than being dropped (house rule 2). Ignored for every other mode and
   * for records that are not arrays, so it is strictly additive. */
  const char *row_header_path;

  int csv_no_header;          /* CSV mode: file has no header row → col0..colN */
  /* CSV mode: field delimiter, if not a comma. DataPlane.org's feeds are
   * `ASN | AS name | ip | lastseen | category`; parsed on commas the whole line
   * became one cell, so five real fields were stored as one blob nothing could
   * query. Named forms, because the manifest is itself pipe-delimited:
   *   "tab" / "\t"  U+0009        "pipe"  '|'        "semi"  ';'
   *   "ws"          a run of blanks — fixed-width text tables such as JPNIC's
   *                 as-numbers.txt (ruler lines of `-----` are skipped)
   *   "lit:<>"      any literal token of any length — 2ch's subject.txt
   * Anything else: its first character. */
  const char *csv_delim;
  /* CSV mode: lines starting with this prefix are comments, not records. Both
   * DataPlane and URLhaus ship a `#` banner (URLhaus puts its column names
   * there), and emitting those as findings would file documentation as
   * intelligence. */
  const char *csv_comment;
  /* Declared body charset, for an endpoint that serves a legacy Japanese
   * encoding. "sjis" / "shift_jis" / "cp932" / "euc-jp" all transcode to UTF-8
   * before the body is parsed.
   *
   * Why this is not inferred from the host. hpengine transcodes a non-UTF-8
   * body automatically when the host ends in `.jp`, which is the gate
   * lib/feedlib.c uses and the one that keeps a Latin-1 European feed from
   * being read as Shift_JIS ("Z\xfcrich" is valid Shift_JIS). But the
   * 2ch-family boards are Japanese sites on foreign TLDs — machi.to is Tonga,
   * open2ch.net is .net — so the host gate correctly refuses them and their
   * titles stored as mojibake. The encoding is a property of the endpoint, not
   * of its TLD, so the row states it. */
  const char *charset;
  int filter_query;           /* 1 = keep only records mentioning the query */
  /* occurrence_rows=1: THIS FILE IS A REGISTER OF EVENTS, so two byte-identical
   * rows are two different events and must both be stored.
   *
   * The uid collision guard disambiguates records that share a key by hashing
   * their CONTENT, which is exactly right for a catalogue — `sec-nga-tod`
   * serves one product 14 times byte for byte, and storing it once is real
   * dedupe. It is exactly wrong for an occurrence register whose columns are
   * all categorical: Japan Coast Guard's vessel-accident file has 17 columns
   * (year, month, vessel type, accident type, distance from shore, casualties,
   * tonnage band, cause) and NO incident identifier, so 40 separate
   * pleasure-boat drift incidents in September 2018 are one row repeated 40
   * times, and 1,383 of its 19,370 incidents a run collapsed onto each other.
   * The prefectural police crime-occurrence files are the same shape: a
   * bicycle theft is (ward, method, time band, locked?), and two thefts in one
   * ward on one method are two crimes.
   *
   * No record count can tell the two apart, and neither can the engine: it is
   * a statement about what the FILE is, so it belongs to the row's author.
   * Declaring it makes the guard append the record's occurrence number within
   * its byte-identical group — the 2nd, 3rd, … 40th row with that content —
   * and the FIRST keeps the uid it already has, so turning this on adds rows
   * and never re-keys the ones a database already holds.
   *
   * The cost, stated because it is real: an occurrence number is positional
   * within the group, so a publisher who re-sorts the file re-numbers the
   * repeats and the next run stores them alongside the old ones. These files
   * are append-only annual snapshots, which is why that is an acceptable
   * trade here and not a general one. */
  int occurrence_rows;
  /* Cap on emitted records. 0 (the default) means EVERY record the upstream
   * returned — the engine does not invent a limit the caller did not ask for.
   * A non-zero value is the row author's explicit choice and is reported in
   * each record's `_records_truncated` marker when it bites. */
  int max_items;
  /* Per-row HTTP timeout in milliseconds; 0 uses the engine default (20 s).
   *
   * Raising the default globally is not the fix: 20 s is right for the great
   * majority of the registry, and multiplying it would make every genuinely
   * dead host hang proportionally longer on every scheduled sweep. But some
   * endpoints are legitimately slow — a WEKO/JAIRO Cloud OAI-PMH repository
   * renders a 100-record ListRecords page in 20-120 s, so all 95 Japanese
   * institutional repositories failed with `transport failure` at the default
   * despite being live and returning records when asked patiently. Slowness is
   * a property of the endpoint, so the row states it. */
  int timeout_ms;
  int free_tier;              /* 1 = usable without payment                 */
  int interval;               /* 0 = on-demand pivot (the norm here)        */

  /* Map layer id (core/layers.def taxonomy), passed straight through to
   * source_def.layer. OPTIONAL AND APPENDED LAST ON PURPOSE: thousands of
   * existing rows initialize this struct with designated initializers and
   * must keep compiling unchanged, so the field defaults to NULL — which
   * means what it always meant: not a map layer (right for an entity-pivot
   * service). Declare it only on a row whose records belong on the map AND
   * whose layer's modality is known; core/layertab.c can also assign a
   * source by id/category match without any change here. */
  const char *layer;
  /* ── the data URL is published on an index PAGE, not fixed ────────────────
   *
   * Some publishers never serve a stable link: Kawasaki city puts its licence
   * registers at `…/01riyoujo202608.csv` and rolls the stamp monthly (the
   * pharmacy pages use a Japanese era stamp, `yakkyokuR8.8.csv`), and the page
   * says so — "updated monthly", no undated path. A row with the stamp baked
   * into `.url` therefore works until the next refresh and then 404s. Nine
   * rows were repointed by hand on 2026-09-19; all nine had been dead, and one
   * had not merely re-dated but been RENAMED (`03kuri-ninngu` → `03cleaning`),
   * which no date arithmetic would have caught.
   *
   * With `index_url` set, the engine fetches that page FIRST, scans its
   * anchors (lib/htmlparse.c — the one scanner), takes the first href
   * containing `index_href_must`, resolves it against the index URL, and uses
   * the result as the data URL. Everything after that — mode, delimiter,
   * charset, paging, keys — is unchanged, so this is one extra request, not a
   * new code path.
   *
   * `index_href_must` is required alongside it: without a discriminator the
   * first link on a page of nine CSVs is not the one the row wants. If the
   * index cannot be fetched, or no href matches, the row fails honestly (and
   * says which pattern found nothing) rather than falling back to a URL that
   * may be a year stale. Appended last, like `layer` above, so every existing
   * initializer keeps compiling. */
  const char *index_url;
  const char *index_href_must;
  /* CSV mode: physical lines to drop before the header is read. The MEXT
   * school-code files, Kawasaki's pharmacy licences and Saitama's operator
   * lists all put a title line ABOVE the header; the only way to read them
   * used to be csv_no_header=1, which named every column col0..colN and
   * emitted the title and the header as two junk records per file.
   * Appended after  so no existing initializer moves. */
  int csv_skip_lines;
  /* HP_XLSX: which worksheet. `xlsx_sheet` is an exact tab name; when NULL the
   * 0-based tab index is used (default 0 = first sheet). Appended so no
   * existing initializer moves. */
  const char *xlsx_sheet;
  int         xlsx_sheet_index;
  /* HP_XLSX: read EVERY worksheet of the workbook, not one.
   *
   * A workbook is one fetch, so under rule 2 a row that reads one of its four
   * sheets has discarded three at a seam. The ECB's supervised-entity workbook
   * is the measured case for a FIXED set — four sheets, 844 significant
   * institutions and 2,175 less significant ones — and it ships as a
   * deliberate PAIR of rows, which works because the sheet names do not move.
   * PMDA's annual drug-approval workbook is the case this field exists for:
   * its sheets are 承認品目5月分, 6月分, 8月分, 9月分 and a NEW ONE APPEARS EVERY
   * MONTH, so a row pinned to a name goes stale in weeks and a row pinned to
   * index 0 reads May for ever. Neither failure shows in a record count.
   *
   * Each sheet is converted and parsed on its own, so every sheet gets its own
   * header row — which matters because the two sheets of one workbook can have
   * different column geometry (the ECB's do). The records of all sheets land in
   * one page, so the in-page collision guard sees the whole workbook, which is
   * what catches a record repeated across two months. A sheet that will not
   * convert does not fail the run and is not silently dropped either: it is
   * counted and named in a `collector-shape-notice`.
   *
   * It overrides `xlsx_sheet` / `xlsx_sheet_index` rather than combining with
   * them, and the row's `id_keys` must be unique across the WHOLE workbook —
   * a key that is unique within one month and repeats in the next collapses at
   * the sink, which is rule 4b and silent. */
  int         xlsx_sheet_all;
  /* Read EVERY member of a ZIP body, not just the first.
   *
   * The first-entry read is right for a GDELT export — one archive, one CSV —
   * and wrong for a publisher who ships one file PER RECORD. The Assemblée
   * nationale publishes its written questions that way: 19,165 JSON documents,
   * one question each, inside a single 50 MB ZIP. The engine's own shape notice
   * had been naming the loss for as long as the row existed, and the remedies
   * it suggested (a named-entry read, or one row per member) do not reach
   * 19,165 members.
   *
   * HP_JSON and HP_NDJSON only, because they are the modes where one member is
   * self-describing. Concatenating CSV members would read the second member's
   * header as a record, which is a different job (see xlsx_sheet_all, which
   * does it per sheet). Every member is parsed on its own and all of their
   * records land in ONE page, so the in-page collision guard sees the whole
   * archive — which is what catches a publisher whose files repeat an id. A
   * member that will not inflate is counted and disclosed, never passed over.
   *
   * It costs one inflate at a time, not the whole archive in memory. */
  int         zip_all_entries;
  /* ── READ THE WHOLE COLLECTION OVER A CYCLE, one run's pages at a time.
   *
   * A page ceiling answers "how many requests may one run make". It does not
   * answer "how is a collection bigger than that ever read", and for 89
   * scheduled rows the honest answer was "it is not": measured 2026-10-12
   * (docs/measured-page-ceilings-2026-10-12.tsv), they declare totals needing
   * 201 to 55,971 pages — 1.93 billion records between them — so every run
   * re-read the same first 20 pages and the rest was disclosed and never
   * fetched. 534 more page past the ceiling without publishing a total at all.
   * Raising page_max does not serve those rows; 55,971 requests a run against
   * one host is not exhaustiveness, it is an outage.
   *
   * With `page_resume = 1` the walk starts where the previous run stopped and
   * stores where this one stopped (source_ctx's resume_in / resume_out, which
   * core/scheduler.c persists). When the walk reaches the end the position is
   * CLEARED, so the next run starts over and the cycle repeats: the whole
   * collection is read over ceiling-sized slices, and each notice says which
   * slice this run read. collectors/sources/wayback_jp.c has done exactly this
   * by hand since before the field existed — mhlw's 2,064-page index over ~207
   * daily runs — and that row is the worked example.
   *
   * It is ignored, with a line on stderr, when:
   *   - the run carries an ENTITY. "What do we have on X" must answer from the
   *     start of X's results, not from page 37 of the last entity asked about.
   *     The scheduler passes no resume on a pivot run for the same reason.
   *   - the URL or body carries a {date…} or {ago:…} token. The stored
   *     position is a URL, so resuming would re-fetch a stale day forever;
   *     those rows are a live tail and already walk forward by date.
   *   - the stored URL's host is not the row's own host. The token comes from
   *     the database, and a reading position is not a licence to fetch
   *     somewhere else.
   * Appended last, like every field above it, so no existing initializer
   * moves. */
  int         page_resume;
  /* Date tokens. `{date}` in the url, post_body or a header is today's date
   * (YYYY-MM-DD); `{date-1d}`, `{date+2w}`, `{date-3m}`, `{date-1y}` shift it;
   * `{date-1d:%Y%m%d}` formats it (strftime); `{date:@s}` / `{date:@ms}` is
   * the epoch instant. Rendered in UTC+tz_minutes (540 = JST, 480 = China).
   * Before these existed, a daily file or a date-window query could only be
   * registered with the day it was authored frozen into it: 31 scheduled rows
   * re-fetched one past week, month or day forever.
   *
   * date_back: when the FIRST request of a dated row answers 4xx or carries no
   * records (a weekend, a holiday, a file not yet published), step every
   * {date…} token back one day and try again, up to N times. Appended so no
   * existing initializer moves. */
  int         tz_minutes;
  int         date_back;
  /* The unit date_back steps in: "d" (default), "w", "m" or "y". A monthly
   * file not yet out steps back a month; EPA's TRI reporting year is loaded
   * months after it ends, so its rows step back a year. */
  const char *date_step;
  /* date_field=<name>: add the date this run's FIRST {date…} token rendered
   * to (after any date_back step) to every record as field <name>, before it
   * is keyed. A dated file whose rows carry no date of their own — SHFE's
   * daily kx file, CZCE's daily table, SZSE's margin balances — otherwise
   * re-keys every day's rows onto the previous day's uids and overwrites
   * them. id_keys can then name it: `id_keys=trade_date+contract`. */
  const char *date_field;
  /* page_delay_ms: pause before every page after the first. A firewall that
   * answers a burst with 403 (the Palace Museum's after 31 pages of a 9,300-
   * page walk; NFRA after 40) ends the walk; a paced walk can finish. */
  int         page_delay_ms;
  /* HP_HTML table mode: records are the rows of the `table_index`-th <table>
   * whose HTML contains `table_must` (lib/htmlparse.c html_table_parse). The
   * first row after `table_skip_rows` names the columns; each later row is a
   * record, with its first link as `link`. Without table_must, html mode is
   * the anchor scanner it always was. A register published as an HTML table
   * (FSA's money lenders, isms.jp's certified organisations, prefectural
   * water levels) was unreadable before: its rows are cells, not anchors. */
  const char *table_must;
  int         table_index;
  int         table_skip_rows;
  /* ── A COLLECTION WHOSE ONLY SLICING AXIS IS A DATE, read over a cycle.
   *
   * `page_resume` above reads a big collection a ceiling of PAGES at a time.
   * That needs the upstream to page at all, and some do not: EBI's ENA portal
   * API answers `{"message":"Unsupported param offset"}` with HTTP 400 to any
   * offset, so `ENA_PATHOGEN_SARSCOV2_RUNS` read 1,000 records of 7,556,500
   * and — because a failed page deliberately stores no position — read the
   * same 1,000 on every run for ever, at rc=0, records=1000, stored=1000.
   * Measured 2026-10-19. No paging flag can reach the other 7.5 million,
   * because the endpoint has no second page to ask for. What it does have is a
   * date predicate: `first_public>=A AND first_public<=B` with `limit=0`
   * returns that window COMPLETE (5,910 records for a 7-day window, equal to
   * the endpoint's own /count for the same query).
   *
   * So the slice is a date window, and `window_days = N` reads one per run:
   *
   *   url = "…&query=tax_tree(2697049) AND first_public>={wstart} AND "
   *         "first_public<={wend}&limit=0"
   *   window_days = 7, window_from = "2020-01-01"
   *
   * `{wstart}` and `{wend}` render like `{date}` (`{wstart:%Y%m%d}` formats
   * with strftime) in the url, post_body, headers and detail_url.
   *
   * THE WALK GOES FORWARD, from `window_from` toward today, and that direction
   * is the whole design rather than a preference. A backward walk from today
   * would not see a record published this morning until it had finished the
   * history — a year of daily runs for ENA — which is the same mistake as
   * cycling a newest-first collection (see the ascending-sort note under
   * page_resume). Walking forward, the cycle CATCHES UP: once a window reaches
   * today the row pins itself to the trailing window and every later run reads
   * the live tail. One row is therefore both the backfill and the live feed,
   * and nothing is ever read a second time except that trailing window, which
   * must be re-read because records land in it continuously.
   *
   * The position is the next window's start, stored through the same
   * source_ctx resume_in / resume_out that page_resume uses, as `w=<ISO date>`
   * — a form no stored URL can collide with, and one a collector that does not
   * recognise it treats as absent, which is the contract source.h documents.
   *
   * window_from is the earliest date worth asking for; a row that leaves it
   * unset starts at the trailing window, i.e. it is a live tail with no
   * backfill. A window that is wider than its own upstream can answer in one
   * response still pages normally inside the window and still discloses what
   * it did not reach — the remedy there is a narrower window, and the notice
   * says so by naming the window it read.
   *
   * ONE WINDOW A RUN, including an empty one, and that is deliberate. Walking
   * several empty windows inside a run was written and then dropped: an empty
   * window costs ~5 bytes, so skipping through sparse history looks free, and
   * it would have shortened ENA's backfill by about a dozen runs out of 354.
   * But an HTTP 200 carrying an empty result set is indistinguishable from a
   * real empty one — the trap `EMPTY_RESULTSET` exists for — so a transient
   * empty answer would have advanced the cycle past up to 24 windows of real
   * records instead of one, in silence. A 3% faster backfill is not worth
   * multiplying a silent loss by 24. A long backfill is a stated trade with
   * precedent here (a monthly `interval` takes a 500-page collection about two
   * years to come round) and the notice says which window it is on.
   *
   * A DATE PREDICATE IS ONLY EXHAUSTIVE WHERE EVERY RECORD IS DATED, and that
   * is the row author's measurement to make, not something the engine can
   * check. ENA's influenza SAMPLE collection holds 61,537 records of which
   * 1,324 carry no first_public at all, so a first_public window reaches
   * 60,213 of them and no setting of window_days would ever find the rest —
   * that row reads its collection whole instead. Ask the upstream for its own
   * count both with and without the predicate before windowing a row.
   *
   * Ignored, with a line on stderr, when the run carries an ENTITY (a pivot
   * answers from the start of that entity's results, exactly as for
   * page_resume) or when no `{wstart}`/`{wend}` token appears in the url or
   * body — there is nothing to slice, and silently reading one window would be
   * indistinguishable from reading the whole collection. */
  int         window_days;
  const char *window_from;
  /* adaptive_interval=1: the declared `interval` is the cadence MEASURED when
   * the row was authored (batches 43–48 set it from the newest item's age:
   * ≤3 days → hourly, ≤30 → 6-hourly, ≤1 year → daily, else weekly), and a
   * measurement ages. After every successful run core/scheduler.c re-reads
   * the newest ISO `published_at` the row has stored and re-buckets the same
   * way, so a municipal feed that goes quiet drifts to weekly and one that
   * wakes up comes back to hourly — in BOTH directions, bounded by the
   * buckets, never by a number nobody re-measured. A row whose records carry
   * no ISO date keeps its declared interval: no evidence, no change. Off by
   * default: a row's author may have set its cadence for a reason the item
   * dates cannot see (a forecast feed, a window the row exists to be fresh
   * for). Appended last so no existing initializer moves. */
  int         adaptive_interval;
  /* detail_html_kv=1: the detail hop answers an HTML record page, not JSON —
   * the FAA's N-number page, a register's profile page. Its label/value cells
   * are merged under "detail." instead of the hop failing as "not JSON":
   * every cell carrying a non-empty `data-label` attribute (the accessible
   * responsive-table pattern), and in rows without one, each <th> paired with
   * the <td> after it. A label that repeats is indexed (`Expiration Date`,
   * `Expiration Date.1`), as repeated XML children are; nothing is dropped.
   * Opt-in, because a page's navigation and layout tables are cells too.
   * Appended last so no existing initializer moves. */
  int         detail_html_kv;
  /* index_capture: with `index_url`, the found link names an EDITION and the
   * row's own `url` stays a template. The run of [A-Za-z0-9_-] characters that
   * follows the first `index_capture` in the matched href becomes `{idx}`, and
   * `{idx}` expands in url, post_body and next_tmpl. NHSBSA's English
   * Prescribing Data is one table a month (`EPD_202506`), read through a SQL
   * endpoint that names the table twice; the dataset page lists the newest
   * month's file first (`…/epd_202506.csv`), so `index_href_must = "/epd_"`
   * and `index_capture = "/epd_"` give `{idx}` = 202506 whatever month it is.
   * No match fails the row, as index_url always has. Without index_capture,
   * index_url REPLACES the url, as before.
   *
   * snapshot=1 (with page_resume): the row is a MIRROR of one edition, read
   * over a cycle of runs. The stored position carries the instant the cycle
   * began; when a cycle COMPLETES (the walk ended on the upstream's own end of
   * data, no page failed, no ceiling stopped it) the engine asks the caller to
   * delete this source's records not seen since that instant —
   * source_ctx.supersede. So the previous edition stays readable until the
   * new one is whole, and is then replaced. A stored position for another
   * edition ({idx} no longer in it) is dropped and a new cycle starts. A page
   * that fails with a transient status (transport, 408, 409, 429, 5xx) keeps
   * its position instead of clearing it, because re-reading a 900-page cycle
   * from the start for one refused page is the wrong trade. Appended last. */
  const char *index_capture;
  int         snapshot;
  /* `path=value:outcome[,path=value:outcome…]` (2026-12-07) — the record
   * DECLARES its outcome (core/result_judge.h) when the field at `path` (the
   * flattened record's own dotted name, matched exactly) renders exactly as
   * `value` — a JSON number, bool or null as written: `0`, `false`, `null`.
   * `outcome` is `data`, `empty` or `not_obtained`. The record is still
   * stored, whole and unmarked (rule 2; nothing is stamped into it since
   * 2026-12-12); the dispatcher hands this spec to the judge
   * (core/result_judge.c rj_declared), which reads it against the stored
   * record. First matching entry wins; a value cannot contain `,`.
   *
   * For an upstream that answers "nothing" or "error" AS a record, which the
   * judge's structural fallback reads as data: IIJ IHR answers an origin AS
   * that announces nothing with `{"count":0,"results":[]}`, stored as one
   * record (`count=0:empty`); mastersindia answers a value that is not a
   * GSTIN with `{"error":true,"message":"paramter missing"}`
   * (`error=true:not_obtained`). Both are in the recorded pivot sweeps of
   * 2026-12-04 and 12-06. A malformed spec stamps nothing and fails hptest's
   * walk over every registered row (hp_outcome_when_check). Off when NULL.
   * Appended last. */
  const char *outcome_when;
  /* total_path (2026-12-12): the dotted path, in a JSON page's envelope, of
   * the upstream's own count of what exists, for an envelope the shared
   * reader (jo_declared_total, lib/pagewalk.c) does not know. CKAN's
   * datastore_search states it at `result.total`; 228 CKAN rows read a table
   * in one `limit=32000` request with no paging, and a table larger than
   * that was cut there in silence. When the value read here exceeds the
   * records fetched, the run files a collector-truncation-notice (the same
   * trigger the shared reader's total drives). Read on the first page; a
   * value that is not a non-negative integer is ignored. NULL = off.
   * Appended last. */
  const char *total_path;
  /* What an entity pivot accepts (source_def.accepts, core/source_card.h names),
   * for a row whose {q} is bound to no named parameter the card can read:
   * a PATH segment (t.me/s/{qn}). Adds to the derived label, never replaces
   * it. Appended last so no existing initializer moves. */
  const char *accepts;
  /* ── the body is a JavaScript literal, not JSON (lib/json5.h) ─────────────
   * 1 = rewrite the body to strict JSON before it is parsed: unquoted keys,
   * single-quoted strings, trailing commas, comments, a `var x =` in front.
   * Shimane's road cameras are `/data/point.json5` in that spelling and were
   * rejected as UNPARSEABLE_JSON5. The rewrite changes spelling only, so a
   * body that is not a literal (a bot wall, an error page) still fails the
   * parse and is reported as it always was. HP_JSON only. Appended last. */
  int         json_lenient;
  /* ── HP_HTML: the records are the page's IMAGES, not its links ────────────
   * A camera wall is a page of `<img>` stills with no anchor per camera:
   * Yamaguchi's river cameras (58 stills), NEXCO East's motorway cameras.
   * HTML mode reads anchors, so those pages emitted nothing (IMG_ONLY in
   * docs/rejected-sources-batch30.jpcam.tsv).
   *
   * With `img_must` set, every `<img>` whose src (as written, or resolved)
   * contains it is ONE record: `image_url` (resolved src), `alt`, `title_attr`
   * and `context` — the page's own text between this image and the next
   * matching one, which is where such pages put the camera's name. The title
   * is the alt text, else the title attribute, else the context, else the
   * image's file name: an unnamed still is still a record. Anchors are not
   * read in this mode; declare a second row for them if a page has both.
   *
   * `img_id_basename = 1` keys the record on the file name alone. Yamaguchi
   * writes the capture time into the path (`…/20261211/0910/1335…01_M.jpg`),
   * so the resolved URL names a different record every ten minutes while the
   * file name is the camera. Leave it 0 where the whole URL is the identity.
   * Appended last. */
  const char *img_must;
  int         img_id_basename;
  /* ── the built link is also a FIELD of the record ─────────────────────────
   * `link_tmpl` builds the record's link from one of its fields and stores it
   * in the item's link column only. Consumers that read the record itself —
   * core/camera_feed.c resolving a camera's still from its properties — never
   * see it: Shimane's camera points store 121 records whose still is
   * `data/snapshot/<point_id>.jpg`, a URL that exists nowhere in the record.
   * With `link_prop = "snapshot_url"` the built link is stamped into the
   * properties under that name. The name is the row's to choose because it
   * says what the link IS; an upstream field of the same name is never
   * overwritten. Appended last. */
  const char *link_prop;
  /* ── HP_JSON: the records are the MEMBERS of an object, not an array ──────
   * Some publishers key their records by id instead of listing them:
   *
   *   Ibaraki river cameras  http://www.kasen.pref.ibaraki.jp/pc/ajax/itv.json
   *                          {"26":{"an":"高橋","lat":…,"lng":…},"27":{…},…}
   *                          143 cameras, Shift_JIS (measured 2026-12-19)
   *   Toyama road sensors    …/json/camera_master.json {"camera_272":{…},…}
   *                          176 cameras; snow_master 32, freeze_master 26
   *
   * `array_path` names an object (array_path="." alone made the whole map ONE
   * record; no path mined anything, because there is no array), so all of
   * them were rejected as ENGINE_GAP (docs/rejected-sources-batch93.
   * camjpvendor.tsv). And the member's NAME is often the only identity there
   * is: Ibaraki's 143 cameras and Toyama's 176 are keyed by member name only.
   *
   * With `object_map = 1`, the object at `array_path` ("." or unset = the
   * root) is read as a list: ONE record per member, in the upstream's order,
   * each carrying the member's name as the field `_key` — so `id_keys=_key`
   * works. (A still built from the key needs the key verbatim: Toyama's key
   * is `camera_272` but its still is `camimg272.jpg`, and Ibaraki's still
   * zero-pads the number, so link_tmpl cannot build either.) A member that
   * already has a `_key` of its own keeps it, and the name goes into
   * `_member_key` instead (an upstream field is never overwritten). A member
   * that is a scalar or an array beside object members is still a member the
   * upstream sent: it becomes {"_key":<name>,"value":<it>} rather than being
   * dropped (rule 2), and stderr counts them.
   *
   * Rule 1: an object NONE of whose members is an object is not a map of
   * records — `{"status":"ng","message":"…"}` would otherwise become two
   * "records" — so it is filed as the declared path not resolving (shape
   * notice, no records), and a root that is an error or refusal envelope is
   * judged as one before anything is converted. An EMPTY object is the
   * upstream's own empty. A path that resolves to an array is read as the
   * array it is. Not streamed (lib JSON stream reader): the map is converted
   * in the tree. Appended last. */
  int         object_map;
  /* ── HP_JSON: the JSON is inside an HTML ATTRIBUTE of the page ────────────
   * A page can carry its whole dataset as HTML-escaped JSON in one attribute
   * of one element, for a script to read. Hyogo's river monitoring root page
   * (https://hyogo.kasenkanshi.info/, 870,699 bytes, measured 2026-12-19)
   * holds its 375 river cameras in `data-river-cameras="[{&quot;id&quot;:1,…`
   * and its 42 dam cameras in `data-dam-cameras`, each with WGS84, still URL
   * and detail page; there is no standalone JSON endpoint. HTML mode reads
   * anchors, images or tables, and JSON mode cannot parse a page, so both
   * were ENGINE_GAP.
   *
   * `json_attr = "data-river-cameras"` takes the value of every attribute of
   * that name (case-insensitive, on a boundary: `x-data-river-cameras` does
   * not answer), decodes its character references (&quot; &amp; &lt; &gt;
   * &apos; and numeric — hp_xml_decode), and hands the result to the JSON path
   * unchanged: array_path, keys, paging and every notice apply as to any JSON
   * row. Several elements carrying the attribute are ALL read: their arrays
   * are concatenated, or, when they are not all arrays, each value becomes
   * one element of a list. A page with no such attribute is a FAILED fetch
   * (the wall tests run on it, `unreadable body:` names the attribute) — a
   * redesigned or walled page must never read as an empty dataset. The page
   * is requested WITHOUT the `Accept: application/json` every other HP_JSON
   * row sends: Hyogo answers that header with HTTP 500 (836 bytes, no
   * attribute). HP_JSON only. Appended last. */
  const char *json_attr;
  /* ── the records arrive as a STRING inside the JSON ───────────────────────
   * Two shapes, one field: the dotted path of a string member whose CONTENT
   * is the payload.
   *
   *   HP_JSON: the string holds JSON. HKEX's titleSearchServlet answers
   *     {"result":"[{\"NEWS_ID\":\"12460388\",…}]","recordCnt":2252,…} —
   *     the 100 filings of a page serialised into "result" (measured
   *     2026-12-19). The string is parsed and put IN PLACE of itself, so
   *     `string_path=result` + `array_path=result` read the records, and the
   *     envelope beside it (recordCnt for total_path, next_path) is still
   *     there. A string that does not parse is a FAILED fetch (`non-JSON
   *     body`), never an empty one; "" is read as null (the path-missing /
   *     end-of-data rules then decide).
   *   HP_HTML: the string holds an HTML fragment. The jpaas CMS that runs
   *     MOFCOM and SAMR's recall centre renders every column list server-side
   *     into {"success":true,"data":{"html":"<ul><li><a href=…"}} from
   *     /api-gateway/jpaas-publish-server/front/page/build/unit; the column
   *     page itself holds no record link. `string_path=data.html` reads that
   *     fragment with the HTML machinery the row would use on a page —
   *     anchors (href_must), `table_must` tables or `img_must` images —
   *     relative hrefs resolving against `base`, else the API URL. A body that
   *     is not JSON, or whose path is not a string, is a FAILED fetch (an
   *     error/refusal envelope is reported as one); a later page whose path
   *     is null after records were read is the end of data.
   *
   * Not streamed. Appended last. */
  const char *string_path;
  /* DATE SLICING for an entity pivot whose upstream caps one read and honours
   * no offset (2026-12-13, the owner's rule: a source that reaches its limit
   * pages). "YYYY-MM-DD", the earliest issue date worth asking for; the URL
   * carries {wstart}/{wend} (the window tokens) and a page-size parameter the
   * engine reads as its cap (`Count=1000`). An entity run first asks the
   * upstream's declared total for [slice_from, today] with that size set to 1;
   * when the total exceeds the cap the range is halved, each half counted the
   * same way, until every range fits one read, and each range is then read
   * once. A range of ONE day that still exceeds the cap is read as the upstream
   * serves it (its newest), and the run's own truncation notice says how many
   * of how many. Cost: about three requests per cap's worth of results. Rows
   * with a key, a header or a POST body are read unsliced (not supported).
   * Off when NULL. Appended last. */
  const char *slice_from;
  /* ── link_tmpl's {v} is the NUMBER in the value, zero-padded ──────────────
   * A still named after a record's number, spelled differently from the
   * record's own key: Ibaraki's river cameras are keyed "26" and the still is
   * camData/now_026.jpg (now_26.jpg answers 404); Toyama's road cameras are
   * keyed "camera_052" and the still is kl/camimg/camimg052.jpg. link_tmpl
   * substitutes the whole value, so both rows had to declare no still at all.
   *
   * With `link_digits = N` (N >= 1) the value {v} receives is the first run of
   * digits in the link value, left-padded with zeros to N digits; a longer run
   * is kept whole and never cut ("1234" with N=3 stays "1234"), and leading
   * zeros the upstream wrote are kept ("052" with N=1 stays "052"). A value
   * with no digit builds NO link (never a link to a guessed name). 0 = off.
   * Only with link_tmpl. Appended last. */
  int         link_digits;
  /* ── HP_HTML table mode: the list CONTINUES in the page's later tables ────
   * Some pages print one list over many <table>s. The Hong Kong Judiciary's
   * daily cause lists (e-services.judiciary.hk/dcl, measured 2026-12-22):
   *   - High Court (CACFI): the column header is a table of its own and the
   *     hearings are the next table, whose first row is a section banner
   *     ("上訴法庭 The Court of Appeal");
   *   - Masters (HCMC): one table most days, but on 21 Dec a second table with
   *     no header held one of the day's 42 hearings;
   *   - Lands Tribunal: title, header and hearings tables again per courtroom;
   *   - Small Claims Tribunal: 218 tables on 22 Dec — the header once per
   *     courtroom and EVERY hearing a one-row table of its own, with the
   *     courtroom and adjudicator in narrow banner tables between them.
   * Table mode read the one table it was pointed at, so each of these lost
   * hearings or read nothing (docs/rejected-sources-batch93.hkcourts.tsv).
   *
   * With `table_follow = 1`, the table `table_must`/`table_index` picks
   * still names the columns (its row `table_skip_rows`, as always), and then
   * every table of the page is read row by row in page order under those
   * names. Tables BEFORE the chosen one are banner text only (the first
   * courtroom's heading is printed above the column header); the chosen
   * table's rows after its header, and every later table's rows, are read so:
   *   - a row of the header's width is a record — unless `require_keys` is set
   *     and the row lacks one of them (the banner rows inside a hearings
   *     table have no case number);
   *   - a row repeating one of the header table's own rows (the header printed
   *     again for the next courtroom, in either language) is skipped, and so
   *     is a row whose every non-empty cell is the previous record's own (a
   *     rowspan the parser carried down: the Lands Tribunal's second line of
   *     one hearing read as a second hearing on 2026-12-23);
   *   - any other non-empty row — a narrower table's, a row with text past the
   *     header's width, a row lacking a required key — is BANNER text: its
   *     cells, joined, are carried into the field `section` of every record
   *     that follows it, until a new banner block begins. The courtroom, the
   *     judge, the tribunal's heading reach the hearings they head instead of
   *     being dropped (rule 2). Text after the last record (the listing
   *     officer's signature, explanatory notes) heads no record and is not
   *     stored; stderr counts it.
   * A table nested inside the last table read is part of that table's cell
   * (its text is already there) and is not walked again.
   * The chosen table's own rows obey the same rules. 0 = off: table mode reads
   * the one table, exactly as before. Appended last. */
  int         table_follow;
  /* ── three more table_follow rules, for report-layout grids ───────────────
   * The Hong Kong Magistrates' lists (ETNMAG, KCMAG, KTMAG, WKMAG) are one
   * layout grid of 18-23 columns per page, a JasperReports export: the
   * courtroom and magistrate as banner rows, then a header row about 13 rows
   * down, then the cases, each cell spanning several grid columns ("Case No"
   * over three). The Family Court list is a plain table most days, but on
   * 18 Dec every header cell spanned two columns and 22 of 50 rows started one
   * column to the right of their header. And both print the time (the court,
   * the judge) once and leave it blank on the rows below it.
   *
   * `table_header_must`: the header is the first row of the chosen table with
   *   a cell containing this text, not row `table_skip_rows`. The chosen
   *   table's rows above it are banner text, like the tables before it; only
   *   that row counts as the header when it is printed again.
   * `table_span_left = 1`: a cell in a column whose header is empty belongs
   *   to the nearest column to its left that has a name (joined with a space
   *   when that column has text of its own). A wide header cell leaves its
   *   extra grid columns unnamed, and a row printed one column right still
   *   lands under the header that spans it. Off: every column keeps its own
   *   name (colN for an unnamed one), as before.
   * `table_fill_down = "a+b"`: an empty cell in one of these columns takes the
   *   value the same column had in the previous record, until a banner starts
   *   a new block. The page prints a value once for the rows under it; the
   *   record stores what the page means. Use it only for columns the page
   *   really leaves blank that way (time, court, judge), never for an
   *   ordinary optional field.
   * Without table_follow they apply to the chosen table alone (its rows above
   * the header are banner text; no other table is read): the Family Court's
   * main list is one table, followed by attached lists in another format
   * that a second row reads. Appended last. */
  const char *table_header_must;
  int         table_span_left;
  const char *table_fill_down;
  /* SESSIONS AND FORMS (2026-12-21) — for the public search pages that are
   * ASP.NET WebForms or Java portals (sex-offender registries, jail rosters,
   * clerk-of-court searches): the search only answers a POST that carries the
   * session cookie the form's own GET set and the hidden state the form page
   * rendered. That is the one request a person's browser makes when they
   * submit the public form; nothing here solves a challenge or a CAPTCHA.
   *
   * session=1: every request of ONE run of this row — token_url, form_url,
   *   index_url, every page, every detail hop, every date-slice count — goes
   *   through one in-memory cookie jar (core/httpclient.h
   *   http_client_new_session), made when the run starts and discarded when
   *   it ends. Never written to disk, never shared with another row or another
   *   run of this row, never consulted from a response memo. The run's bytes,
   *   requests and hosts are folded into the caller's client afterwards, so
   *   the run line and the fetch-failure disclosure see them as before.
   *
   * form_url: a page to GET before the row's own request (token expansion as
   *   in `url`; implies session=1 — hidden state belongs to the session that
   *   rendered it). Its `<input>` tags are read, and two tokens expand in
   *   url, post_body, next_body, headers and detail_url:
   *     {form:NAME}  the value of the first <input name="NAME"> on the page
   *                  (any type; entities decoded; "" when it has no value
   *                  attribute), URL-encoded — what a browser's
   *                  application/x-www-form-urlencoded submission sends
   *                  (in a HEADER: as written, control characters removed —
   *                  an anti-forgery token sent as a header);
   *     {form}      `name=value&name=value…`, each part URL-encoded: the
   *                  fields named in `form_fields`, in that order (first
   *                  occurrence of each), or, with no `form_fields`, EVERY
   *                  <input type="hidden"> with a name, in page order —
   *                  which is ASP.NET's __VIEWSTATE, __VIEWSTATEGENERATOR,
   *                  __EVENTVALIDATION, __EVENTTARGET/ARGUMENT and the
   *                  anti-forgery __RequestVerificationToken alike.
   *   A form_url with no {form…} token anywhere is a warm-up GET: it only
   *   starts the session.
   * form_fields: comma-separated input names that MUST be on the form page.
   *   Required on the page: every name in form_fields, every NAME a
   *   {form:NAME} token uses, and — for {form} without form_fields — at least
   *   one hidden input. A form page that cannot be fetched (transport failure
   *   or a non-2xx), or lacks a required name, is a DISCLOSED failure: a
   *   `collector-fetch-failure` record naming the form URL, its status and
   *   the missing names, and rc -1 — never an honest empty, and the row's own
   *   request is not sent with a half-built body.
   * With form_url set and no content_type, a POST body goes out as
   *   `Content-Type: application/x-www-form-urlencoded` (the form's), not the
   *   engine's JSON default. The form is read ONCE per run: a postback walk
   *   whose every page needs the previous page's __VIEWSTATE is not modelled.
   * Appended last so no existing initializer moves. */
  int         session;
  const char *form_url;
  const char *form_fields;
  /* empty_when (2026-12-21): the upstream's OWN words for "nothing matched",
   * `text[,text…]` — the literal(s) its no-results page prints (「該当するデータ
   * はありません」, "No results found"). Named after outcome_when, whose
   * `empty` outcome this declares, but read from the BODY rather than from a
   * record: a no-results page has no record to read it from.
   *
   * A page that emitted NO record and whose body contains any alternative
   * (case-sensitive, after the engine's charset decoding; tried again after
   * hp_xml_decode's entity/CDATA decoding) is the upstream saying nothing
   * matched: zero records, rc 0, and NOTHING this page's parse would have
   * filed — no array-path-missing / anchors-unlabelled notice, no
   * unreadable-body or error-document fetch failure. So the result judge sees
   * an honest empty. A page that emitted records is untouched (the text in a
   * footer or a template changes nothing), and a page with neither records
   * nor the text is reported exactly as before. Every mode driver but xlsx;
   * on page 1, an HTTP 404/410 body carrying the text counts too (some
   * search pages answer "no results" with a 404); a 403/429/5xx never does.
   * A REFUSAL wins over the text: a body hp_body_refusal_at reads as a rate
   * limit, bot wall or challenge, maintenance notice or ASN block is a fetch
   * that did not happen even when the site's template also prints its
   * no-results line, so it is filed as before (hptest 101d).
   *
   * `,` separates alternatives (as in outcome_when and id_keys, where `,`
   * CHOOSES); ASCII spaces around each are trimmed, an empty one is ignored,
   * so an alternative cannot hold a comma — declare a comma-free substring.
   * A JSON upstream that backslash-u-escapes its message is matched as served: spell
   * the escape. tools/probe_hp_batch.py reads the same field the same way
   * (a match with no records is EMPTY_RESULTSET, so --check-filter's
   * impossible entity compares). Off when NULL. Appended last. */
  const char *empty_when;
  /* THE ENTITY'S SUFFIX (2026-12-22, batch 95's RDAP servers). A row that only
   * answers for names under one suffix — a TLD registry's RDAP server answers
   * for ".kg" and nothing else — says so here (".kg", leading dot). The entity
   * is reduced to its host (scheme, path, port, trailing dot and case dropped)
   * and must equal the suffix without its dot or end with it; anything else is
   * not asked, like a `want` mismatch. Platform families read the same field
   * to send a domain only to the member that serves it
   * (core/source_family.h, SF_SELECT_SUFFIX). Off when NULL. Appended last. */
  const char *entity_suffix;
} hp_source;

/* Does `entity` (reduced to its host) fall under `suffix` (".kg")? 1/0; a
 * NULL or empty suffix accepts everything. The gate hp_run applies for
 * hp_source.entity_suffix, exported so a family selects members the same way. */
int hp_entity_has_suffix(const char *entity, const char *suffix);

/* Register `n` rows. `defs` must be static storage of at least n entries owned
 * by the caller (source_def pointers live for the process lifetime). */
/* `table` is the registering file's basename without `.c` (HP_REGISTER_TABLE
 * passes __FILE__): it becomes the default `collector` of every row in the
 * table that declares none. It used to be the literal "osint" for all of
 * them, which put 8,445 rows from 183 unrelated tables into one collector —
 * a Japanese media beat, a SCADA beat and a Brazilian registry beat
 * indistinguishable in every client. The beat a row was authored and probed
 * in IS its natural group, and the file name is the one spelling of that
 * beat every gate already uses. A row that names its own collector keeps it.
 * NULL/"" falls back to "osint" (the offline test harness, nothing live). */
void hp_register(const hp_source *specs, int n, source_def *defs,
                 const char *table);

/* Serialise one registered row AS DECLARED, for the source detail API:
 * every non-default field by name, enums as words, plus the derived facts a
 * client would otherwise have to re-derive from the C — `kind`
 * (pivot | scheduled | scheduled-pivot | unreachable), the entity tokens the
 * URL and body use, the paging strategy as one word, whether a detail hop is
 * declared and whether {date…}/{ago:} tokens are rendered. Header templates
 * are shown verbatim: they carry `{env}` tokens, never values. malloc'd JSON,
 * caller frees; NULL for an id this engine does not run. */
char *hp_describe_json(const char *id);
/* The declared row itself (read-only, lives for the process), or NULL when
 * `id` is not an hpengine source. For callers that want one field, not JSON. */
const hp_source *hp_source_get(const char *id);
/* The credential THIS THREAD's next hp_run() uses for key_env `name` instead of
 * getenv(name) (2026-11-12). core/osint_dispatch.c sets it, around one entity
 * pivot dispatched for a workspace, to that workspace's saved key
 * (core/keysapi.c); a scheduled run never sets it, so the shared corpus keeps
 * the environment's key. NULL/NULL clears it. Neither string is copied: the
 * caller keeps both alive across the run and clears before freeing. lib/ holds
 * no database code, so the value is handed down rather than looked up. */
void hp_run_key_set(const char *name, const char *value);
/* A DERIVED PIVOT run (lib/derive_pivot.h, 2026-12-09): THIS THREAD's next
 * hp_run() with an entity reads `url` (a template carrying {q}) instead of the
 * row's own URL, under the row's own id, keys and title rules — except where
 * the derived endpoint answers in another envelope (array_path, id_keys,
 * title_keys; NULL keeps the row's) and pages by its own parameter
 * (page_param, an OFFSET advanced by page_size; NULL keeps the row's paging).
 * The run is an entity run: no page_resume position, no date window, no
 * index_url hop. Set by core/osint_dispatch.c around one call; NULL url
 * clears. Strings are not copied. */
void hp_run_derived_set(const char *url, const char *array_path,
                        const char *id_keys, const char *title_keys,
                        const char *page_param, int page_size);
/* What hp_run_key_set() last set on THIS thread (both NULL when nothing is).
 * For a collector that fans a pivot out to other rows on worker threads
 * (collectors/sources/platform_families.c): the worker re-sets the same pair,
 * so a workspace's key reaches the member row exactly as it would have
 * reached a direct dispatch. */
void hp_run_key_get(const char **name, const char **value);
/* Why THIS THREAD's last hp_run() asked nothing at all, or NULL when it did
 * ask (or was not an hpengine run). A row given an entity of the wrong shape,
 * an entity that yields no value for a required token, or one that cannot be
 * placed in the URL path returns 0 with no request spent: that is "not
 * asked", never an empty answer, and the dispatcher reads this to say so. */
const char *hp_last_not_asked(void);
/* 1 when `id` is an hpengine row whose URL or POST body carries an entity
 * token, or that declares filter_query (a bulk fetch filtered by the entity
 * locally), i.e. it is dispatchable as an entity pivot. 0 for a fixed-endpoint
 * row AND for an id this engine does not run — callers that need to tell
 * those apart ask hp_describe_json(). */
int hp_source_uses_entity(const char *id);

/* The registered row behind source id `id`, or NULL when `id` is not an
 * hpengine row (a hand-written collector). Read-only: for code that
 * describes a row from its declaration (core/source_card.c reads `want` and
 * the entity tokens of `url`/`post_body`). A linear scan; callers that need
 * every row cache the answer. */
const hp_source *hp_spec_get(const char *id);

/* Would a row whose shape gate is `w` fire for `entity`? Exactly the test
 * hp_run applies before spending a request (1 yes, 0 "entity shape mismatch —
 * skipped"). HP_ANY is always 1. And the gate's name ("domain", "ip", …). */
int hp_want_matches(hp_want w, const char *entity);
const char *hp_want_label(hp_want w);

/* 1 when `spec` is a well-formed `outcome_when` (see hp_source), else 0 with
 * the first problem in `why` (may be NULL). NULL and "" are well-formed (off). */
int hp_outcome_when_check(const char *spec, char *why, size_t cap);
/* The outcome ("data", "empty", "not_obtained") `spec` declares for one
 * flattened record, or NULL. What the judge's rj_declared reads; the engine
 * itself stamps nothing. */
struct cJSON;
const char *hp_outcome_when_match(const char *spec, const struct cJSON *flat);

/* XML text → the characters it denotes, in place: unwraps every CDATA section
 * (payload verbatim), decodes the five predefined entities and numeric
 * character references to UTF-8, leaves anything undecodable literal, never
 * writes a NUL and never grows the string. Shared here so lib/rss_atom.c's
 * hand-written feed parser can call the same decoder the XML record path
 * uses. Text with no '&' and no '<' is untouched. */
void hp_xml_decode(char *s);

/* How many JSON pages hp_run_json read as a stream of records instead of one
 * tree (see hp_run_json_stream in hpengine.c). Tests read it to prove which
 * path ran; nothing else should. */
long hp_json_streamed_pages(void);

/* Declare + register a table in one line at the bottom of a collector file. */
#define HP_REGISTER_TABLE(TBL)                                                \
  static source_def TBL##_defs[sizeof(TBL) / sizeof((TBL)[0])];               \
  __attribute__((constructor)) static void hp_reg_##TBL(void) {               \
    hp_register((TBL), (int)(sizeof(TBL) / sizeof((TBL)[0])), TBL##_defs,    \
                __FILE__);                                                    \
  }

#endif
