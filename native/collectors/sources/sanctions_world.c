/* collectors/sources/sanctions_world.c
 * OSINT services — global sanctions / debarment screening. On-demand entity
 * pivot (ctx->entity = a person or company name) against the real, publicly
 * downloadable consolidated lists published by the major sanctioning bodies:
 *
 *   OFAC_SDN          US Treasury OFAC — Specially Designated Nationals (SDN)
 *   EU_SANCTIONS      EU consolidated financial-sanctions list
 *   UN_SANCTIONS      UN Security Council consolidated list
 *   UK_OFSI           UK Sanctions List (FCDO; OFSI closed its own export)
 *   WORLDBANK_DEBARRED World Bank debarred/ineligible firms & individuals
 *   CA_SANCTIONS      Canada (SEMA) consolidated autonomous sanctions list
 *   AU_DFAT           Australia DFAT consolidated sanctions list
 *   CH_SECO           Switzerland SECO sanctions list
 *
 * Each list is a REAL bulk export (JSON / CSV / XML). We fetch it, then scan it
 * for records whose name text contains ctx->entity (case-insensitive substring
 * on the raw record), and emit one intel_item per matched record — the emitted
 * name/program/link are extracted from the live file, never synthesized, and
 * every match is emitted: there is no result cap.
 *
 * "No match" is an honest empty (return 0) ONLY when the list was read. A
 * refused fetch, and a 200 whose body is not the list (a maintenance page, an
 * error document, a schema whose name fields were renamed), return -1: in a
 * sanctions screen "not checked" must never read as "not listed". Endpoints
 * that require a subscription/token file a needs-credential notice.
 *
 * One run() dispatches on ctx->source_id. */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "_jp_osint.inc"
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

/* ---- small utils -------------------------------------------------------- */

/* Growable text. The fields of one record were collected into fixed buffers
 * that DROPPED a value which did not fit: measured on the live Swiss list
 * (2027-01-01), 352 targets have more than 512 bytes of names, so an alias
 * past the limit was never screened. */
typedef struct { char *s; size_t n, cap; int oom; } sw_buf;

static void sw_buf_add(sw_buf *b, const char *p, size_t n) {
  if (b->oom) return;
  if (b->n + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->n + n + 1) cap *= 2;
    char *g = realloc(b->s, cap);
    if (!g) { b->oom = 1; return; }
    b->s = g; b->cap = cap;
  }
  memcpy(b->s + b->n, p, n);
  b->n += n;
  b->s[b->n] = 0;
}
static void sw_buf_reset(sw_buf *b) { b->n = 0; if (b->s) b->s[0] = 0; }

/* 1 when the body is markup (an HTML error or maintenance page) where a CSV
 * was asked for. A CSV export never begins with '<'. */
static int sw_is_markup(const char *b) {
  if (!strncmp(b, "\xEF\xBB\xBF", 3)) b += 3;
  while (isspace((unsigned char)*b)) b++;
  return *b == '<';
}

/* ---- name matching ------------------------------------------------------ *
 * A raw case-insensitive SUBSTRING test was doing the screening, and it is
 * wrong in both directions:
 *
 *   FALSE NEGATIVE — the official lists store people surname-first
 *     ("PUTIN, Vladimir Vladimirovich"), so the query "Vladimir Putin" never
 *     matched and OFAC_SDN reported CLEAR for a listed person.
 *   FALSE POSITIVE — "PUTIN" is a substring of "comPUTINg", so the query
 *     "PUTIN" emitted "RANA INTELLIGENCE COMPUTING COMPANY" as a sanctions
 *     hit. Reporting an unlisted entity as sanctioned is the worse half.
 *
 * Replacement: every whitespace-separated token of the query must appear in
 * the candidate text as a WHOLE WORD (delimited by non-alphanumerics), order
 * independent. Nothing is invented — this only decides which real records are
 * echoed back. */
static int sw_word_at(const char *h, const char *tok, size_t tl) {
  for (const char *p = h; *p; p++) {
    if (tolower((unsigned char)*p) != tolower((unsigned char)*tok)) continue;
    size_t k = 1;
    while (k < tl && p[k] &&
           tolower((unsigned char)p[k]) == tolower((unsigned char)tok[k])) k++;
    if (k != tl) continue;
    int lok = (p == h) || !isalnum((unsigned char)p[-1]);
    int rok = !p[tl] || !isalnum((unsigned char)p[tl]);
    if (lok && rok) return 1;
  }
  return 0;
}

/* Does this token carry a letter or a digit? Every non-ASCII byte used to
 * count as punctuation, so a query in Cyrillic, Arabic or Chinese had no token
 * at all and could match nothing, though the Swiss list publishes its names in
 * those scripts. General, Latin-1 and CJK punctuation (dashes, quotes, the
 * ideographic comma) stays punctuation. */
static int sw_has_signal(const char *t, size_t n) {
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)t[i], d = i + 1 < n ? (unsigned char)t[i + 1] : 0;
    if (isalnum(c)) return 1;
    if (c < 0xC2) continue;                         /* ASCII, continuation byte */
    if (c == 0xC2 || (c == 0xE2 && (d == 0x80 || d == 0x81)) ||
        (c == 0xE3 && d == 0x80)) continue;
    return 1;
  }
  return 0;
}

/* 1 if every token of `q` occurs as a whole word in `hay`. */
static int sw_name_match(const char *hay, const char *q) {
  if (!hay || !q || !*q) return 0;
  const char *p = q;
  int tokens = 0;
  while (*p) {
    while (*p && isspace((unsigned char)*p)) p++;
    const char *s = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    size_t tl = (size_t)(p - s);
    if (!tl) break;
    /* punctuation-only fragments ("," in "PUTIN,") carry no signal */
    if (!sw_has_signal(s, tl)) continue;
    tokens++;
    if (!sw_word_at(hay, s, tl)) return 0;
  }
  return tokens > 0;
}

/* decode the handful of XML/HTML entities the official lists actually use */
static void sw_unescape(char *s) {
  char *w = s;
  for (char *r = s; *r; ) {
    if (*r == '&') {
      if      (!strncmp(r, "&amp;",  5)) { *w++ = '&';  r += 5; continue; }
      else if (!strncmp(r, "&lt;",   4)) { *w++ = '<';  r += 4; continue; }
      else if (!strncmp(r, "&gt;",   4)) { *w++ = '>';  r += 4; continue; }
      else if (!strncmp(r, "&quot;", 6)) { *w++ = '"';  r += 6; continue; }
      else if (!strncmp(r, "&apos;", 6)) { *w++ = '\''; r += 6; continue; }
      else if (!strncmp(r, "&#39;",  5)) { *w++ = '\''; r += 5; continue; }
    }
    *w++ = *r++;
  }
  *w = 0;
}

/* trim leading/trailing quotes+spaces in place, collapse into a bounded copy */
static void sw_clean(char *s) {
  if (!s) return;
  size_t n = strlen(s);
  while (n && (s[n-1]=='\r'||s[n-1]=='\n'||s[n-1]==' '||s[n-1]=='"')) s[--n]=0;
  char *p = s; while (*p==' '||*p=='"') p++;
  if (p != s) memmove(s, p, strlen(p)+1);
}

/* Emit one screening hit. name/detail/program/link are all real, extracted
 * bytes from the live list (or NULL). Returns 1 on emit. */
static int sw_emit(intel_sink *sink, const char *service, const char *rectype,
                   const char *query, const char *name, const char *detail,
                   const char *program, const char *link, const char *listing_url,
                   int idx) {
  if (!name || !*name) return 0;

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", name);
  if (program) cJSON_AddStringToObject(data, "program", program);
  if (detail)  cJSON_AddStringToObject(data, "detail", detail);
  cJSON_AddStringToObject(data, "list", service);
  cJSON_AddStringToObject(data, "matched_query", query ? query : "");
  char *bj = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", service);
  cJSON_AddStringToObject(props, "list", service);
  if (program) cJSON_AddStringToObject(props, "program", program);
  if (query)   cJSON_AddStringToObject(props, "query", query);
  cJSON_AddStringToObject(props, "sanctions_hit", "true");
  cJSON_AddBoolToObject(props, "success", 1);
  jo_props_absorb(props, bj); char *pj = cJSON_PrintUnformatted(props);
  cJSON_Delete(props);

  /* stable-ish remote key: service + index + name */
  char key[512];
  snprintf(key, sizeof key, "%s|%d|%.400s", service, idx, name);

  intel_item it = {0};
  it.remote_key      = key;
  it.title           = name;
  it.summary         = program ? program : detail;
  it.body = bj;
  it.lang            = "en";
  it.link            = link ? link : listing_url;
  it.record_type     = rectype;
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"sanctions\",\"screening\"]";
  int rc = sink->emit(sink, &it);
  free(bj); free(pj);
  return rc >= 0 ? 1 : 0;
}

/* ---- OFAC SDN (CSV bulk export) ---------------------------------------- *
 * SDN.CSV columns (fixed, documented OFAC layout):
 *   ent_num, SDN_Name, SDN_Type, Program, Title, Call_Sign, Vess_type, ...
 * We split each matching line on commas honouring "quoted" fields, and use
 * field[1]=name, field[2]=type, field[3]=program.
 * Returns the number emitted, or -1 when no line is an SDN record. */
static int sw_ofac_csv(const source_ctx *ctx, intel_sink *sink,
                       const char *body, const char *q,
                       const char *service, const char *rectype,
                       const char *listing_url) {
  (void)ctx;
  int emitted = 0, idx = 0;
  long recs = 0;                 /* lines with a numeric ent_num and a name */
  const char *line = body;
  while (line && *line) {
    const char *nl = strchr(line, '\n');
    size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    /* No line-level substring prefilter: it could not see past OFAC's
     * "SURNAME, Given" ordering for multi-token queries. Parse the record,
     * then decide on the NAME field alone (see sw_name_match). */
    if (llen) {
      char buf[2048];
      size_t cp = llen < sizeof buf - 1 ? llen : sizeof buf - 1;
      memcpy(buf, line, cp); buf[cp] = 0;
      /* parse up to 4 CSV fields (quote-aware) */
      char *fields[4] = {0}; int nf = 0;
      char *w = buf; char *fs = buf; int inq = 0;
      for (char *r = buf; ; r++) {
        char c = *r;
        if (inq) {
          if (c == '"') { if (r[1] == '"') { *w++ = '"'; r++; } else inq = 0; }
          else if (c == 0) { *w = 0; if (nf < 4) fields[nf++] = fs; break; }
          else *w++ = c;
        } else {
          if (c == '"') inq = 1;
          else if (c == ',' || c == 0) {
            int last = (c == 0);
            *w++ = 0;
            if (nf < 4) fields[nf++] = fs;
            fs = w;
            if (last || nf >= 4) break;
          } else *w++ = c;
        }
      }
      const char *name = nf > 1 ? fields[1] : NULL;
      const char *type = nf > 2 ? fields[2] : NULL;
      const char *prog = nf > 3 ? fields[3] : NULL;
      char nm[512] = {0}, pg[256] = {0};
      char dt[128] = {0};
      if (name) { snprintf(nm, sizeof nm, "%s", name); sw_clean(nm); }
      if (prog) { snprintf(pg, sizeof pg, "%s", prog); sw_clean(pg); }
      if (type) { snprintf(dt, sizeof dt, "%s", type); sw_clean(dt); }
      /* Only an SDN line is screened: a maintenance page's own sentence can
       * hold the name asked for after a comma, and is not a listing. */
      int is_rec = 0;
      if (nf == 4 && nm[0]) {
        const char *d = fields[0];
        while (isdigit((unsigned char)*d)) d++;
        is_rec = d != fields[0] && !*d;
        recs += is_rec;
      }
      /* skip the "-0- " placeholder OFAC uses for empty fields, and header */
      if (is_rec && strcmp(nm, "-0-") != 0 && sw_name_match(nm, q)) {
        emitted += sw_emit(sink, service, rectype, q, nm,
                           dt[0] && strcmp(dt,"-0-") ? dt : NULL,
                           pg[0] && strcmp(pg,"-0-") ? pg : NULL,
                           NULL, listing_url, idx);
      }
    }
    idx++;
    if (!nl) break;
    line = nl + 1;
  }
  fprintf(stderr, "[%s] emitted %d (records scanned %ld)\n", service, emitted, recs);
  if (!recs) {
    fprintf(stderr, "[%s] the 200 body holds no SDN record: not screened\n", service);
    return -1;
  }
  return emitted;
}

/* ---- Generic line/record scan for CSV lists ----------------------------- *
 * For lists whose exact column semantics we don't want to hard-code, we still
 * behave honestly: we only emit records that literally contain the query, and
 * we surface the REAL matched line as the "detail". The record name is the
 * matched fragment's owning line, trimmed. This never fabricates data — it
 * echoes the genuine matched entry from the official file.
 *
 * WHERE the name lives is described by a DELIMITER and a 1-based inclusive
 * COLUMN RANGE. It used to be a single count meaning "how many LEADING
 * COMMA-separated columns are the name", and that could not describe the EU
 * consolidated export at all: verified against the live file on 2026-08-24,
 * it is SEMICOLON-delimited and its name fields (NameAlias_LastName,
 * _FirstName, _MiddleName, _WholeName) are columns 17-20. The only value that
 * field could hold for the EU row was 0 = "screen the whole row", which is the
 * behaviour that made the query "Putin" return 708 UK OFSI records — Abramovich,
 * Abakarov, … — because their free-text Statement of Reasons mentions Putin.
 * Only 10 OFSI records carry Putin/Putina as a NAME. In a sanctions screen a
 * false positive is a person wrongly flagged, so "over-match and let a human
 * sort it out" is not a resting place.
 *
 * A row whose declared name columns are ALL EMPTY is not screened at all. That
 * is a deliberate change from the previous fall-back-to-the-whole-row: when we
 * know which columns hold names, a row with nothing in them holds no name, and
 * screening its narrative columns instead can only produce the false positive
 * this function exists to remove. It cannot cause a miss for either list that
 * declares a range, because both are denormalised one-row-per-name-alias — the
 * EU file repeats the whole entity block for every alias, so every alias is
 * itself a row with populated name columns.
 *
 * `delim` of 0 means comma. `col_lo` of 0 means the layout is unknown, and
 * then the whole row is screened exactly as before — over-matching, never
 * missing, and honest about not knowing.
 *
 * Returns the number emitted, or -1 when the body is not the list: it is
 * markup, or fewer than two lines (a header and one record) have the declared
 * columns — for an undeclared layout, have a delimiter at all. */
static int sw_scan_lines(intel_sink *sink, const char *body, const char *q,
                         const char *service, const char *rectype,
                         const char *listing_url, char delim,
                         int col_lo, int col_hi) {
  if (!delim) delim = ',';
  if (col_hi < col_lo) col_hi = col_lo;
  if (sw_is_markup(body)) {
    fprintf(stderr, "[%s] the 200 body is markup, not a CSV: not screened\n", service);
    return -1;
  }
  int emitted = 0, idx = 0;
  long rows = 0;                 /* lines shaped like this list */
  const char *line = body;
  while (line && *line) {
    const char *nl = strchr(line, '\n');
    size_t llen = nl ? (size_t)(nl - line) : strlen(line);
    if (llen > 1) {
      /* 2048 truncated 64 of the UK OFSI records (their lines run to 4.4 kB),
       * silently dropping the tail of the record from both the match and the
       * emitted detail. */
      char buf[8192];
      size_t cp = llen < sizeof buf - 1 ? llen : sizeof buf - 1;
      memcpy(buf, line, cp); buf[cp] = 0;
      sw_clean(buf);

      /* Concatenate the declared name columns, in order, skipping the empty
       * ones — OFSI's six name parts are usually mostly blank
       * ("MITHOO,Mian,,,,,"), and so are the EU's four. */
      char nm[sizeof buf]; nm[0] = 0;      /* every name column of buf fits */
      if (col_lo <= 0 && strchr(buf, delim)) rows++;
      if (col_lo > 0) {
        size_t o = 0;
        int col = 1, inq = 0;              /* 1-based, like a header row */
        const char *fs = buf;
        for (const char *r2 = buf; ; r2++) {
          if (*r2 == '"') { inq = !inq; continue; }
          if (inq && *r2) continue;
          if (*r2 != delim && *r2 != 0) continue;
          if (col >= col_lo && col <= col_hi) {
            const char *f = fs; size_t fl = (size_t)(r2 - fs);
            while (fl && (*f == ' ' || *f == '"')) { f++; fl--; }
            while (fl && (f[fl-1] == ' ' || f[fl-1] == '"')) fl--;
            if (fl && o + fl + 2 < sizeof nm) {
              if (o) nm[o++] = ' ';
              memcpy(nm + o, f, fl); o += fl; nm[o] = 0;
            }
          }
          if (col >= col_hi) { rows++; break; }
          if (!*r2) break;
          col++;
          fs = r2 + 1;
        }
        sw_unescape(nm);
      }

      /* Screen the NAME columns when the layout is declared, the whole row
       * when it is not. `nm[0] == 0` under a declared range means this row
       * carries no name — see the note above on why it is skipped rather than
       * widened back out to the row. */
      const char *hay = col_lo > 0 ? nm : buf;
      if (hay[0] && sw_name_match(hay, q)) {
        if (!nm[0]) snprintf(nm, sizeof nm, "%.200s", buf);
        emitted += sw_emit(sink, service, rectype, q, nm, buf, NULL,
                           NULL, listing_url, idx);
      }
    }
    idx++;
    if (!nl) break;
    line = nl + 1;
  }
  fprintf(stderr, "[%s] emitted %d (rows scanned %ld)\n", service, emitted, rows);
  if (rows < 2) {
    fprintf(stderr, "[%s] the 200 body does not have this list's columns: "
                    "not screened\n", service);
    return -1;
  }
  return emitted;
}

/* ---- Record-aware XML scan (UN, Canada SEMA) ---------------------------- *
 * The XML lists are pretty-printed ONE FIELD PER LINE:
 *
 *   <INDIVIDUAL>
 *     <FIRST_NAME>ERIC</FIRST_NAME>
 *     <SECOND_NAME>BADEGE</SECOND_NAME>
 *
 * so a per-LINE matcher can never see a full name: "Eric Badege" — a genuinely
 * UN-listed person — has its two tokens on two different lines and the source
 * reported CLEAR. Same for Canada (<LastName>/<GivenName>). That is a false
 * negative in a sanctions screen, so the scan is done per RECORD element: the
 * name + alias fields of one record are concatenated, matched as a unit, and
 * the emitted title is the real name instead of a raw XML fragment. */

/* Does `c` end an element name? Without this test "<target" would also open
 * <targetGroup>. */
static int sw_name_end(char c) {
  return c == '>' || c == '/' || isspace((unsigned char)c);
}

/* Append every value of element `tag` (tl bytes) inside [rec,rec+len) to out,
 * separated by `sep`. Returns the number of values appended.
 *
 * The opening tag may carry ATTRIBUTES: Switzerland writes
 * <spelling-variant lang="rus" script="cyrl">. Only the bare "<tag>" was
 * accepted until 2027-01-01, so no Swiss spelling variant was ever screened:
 * 8,713 of 14,178 targets had a variant word found in none of their <value>s. */
static int sw_xml_collect(const char *rec, size_t len, const char *tag, size_t tl,
                          sw_buf *out, const char *sep) {
  int hits = 0;
  for (size_t i = 0; i + tl + 1 < len; i++) {
    if (rec[i] != '<' || strncmp(rec + i + 1, tag, tl) != 0 ||
        !sw_name_end(rec[i + 1 + tl])) continue;
    size_t vs = i + 1 + tl;
    while (vs < len && rec[vs] != '>') vs++;
    if (vs >= len) break;
    if (rec[vs - 1] == '/') { i = vs; continue; }      /* <tag/>: no value */
    vs++;
    size_t ve = vs;                                    /* up to </tag> */
    while (ve + tl + 3 <= len &&
           !(rec[ve] == '<' && rec[ve + 1] == '/' &&
             strncmp(rec + ve + 2, tag, tl) == 0 && rec[ve + 2 + tl] == '>')) ve++;
    if (ve + tl + 3 > len) break;

    /* some values wrap their content in a further element (UN NATIONALITY
     * holds <VALUE>…</VALUE>); drop nested markup before it reaches the row. */
    char *v = malloc(ve - vs + 1);
    if (!v) { out->oom = 1; break; }
    size_t n = 0; int in = 0;
    for (size_t k = vs; k < ve; k++) {
      if (rec[k] == '<') in = 1;
      else if (rec[k] == '>') in = 0;
      else if (!in) v[n++] = rec[k];
    }
    while (n && isspace((unsigned char)v[n - 1])) n--;
    v[n] = 0;
    char *t = v; while (isspace((unsigned char)*t)) t++;
    sw_unescape(t);
    if (*t) {
      if (out->n) sw_buf_add(out, sep, strlen(sep));
      sw_buf_add(out, t, strlen(t));
      hits++;
    }
    free(v);
    i = ve + tl + 2;
  }
  return hits;
}

/* The next item of a comma-separated tag list: *p moves past it, *n is its
 * length. NULL at the end. Nothing is copied, so a list or a tag of any length
 * is read whole (one Canadian tag is 70 bytes and its list is over 256). */
static const char *sw_next_tag(const char **p, size_t *n) {
  while (*p && **p == ',') (*p)++;
  if (!*p || !**p) return NULL;
  const char *t = *p;
  *n = strcspn(t, ",");
  *p = t + *n;
  return t;
}

/* sw_xml_collect over every tag of a comma-separated list. */
static void sw_xml_collect_list(const char *rec, size_t len, const char *tags,
                                sw_buf *out, const char *sep) {
  size_t tl;
  for (const char *t; (t = sw_next_tag(&tags, &tl)); )
    sw_xml_collect(rec, len, t, tl, out, sep);
}

/* Returns the number emitted, or -1 when the body is not the list: it holds no
 * record element, or none of its records has a name field. The second half is
 * what the Canadian list did: its tags became bilingual
 * (<LastName-NomDeFamille>), 5,830 records were "scanned" with no name in any
 * of them, and every query was reported clear. */
static int sw_scan_xml(intel_sink *sink, const char *body, const char *q,
                       const char *service, const char *rectype,
                       const char *listing_url, const char *rec_tags,
                       const char *name_tags, const char *alias_tags,
                       const char *prog_tag, const char *detail_tags) {
  int emitted = 0, idx = 0;
  long named = 0;
  sw_buf nm = {0}, hay = {0}, lst = {0}, det = {0}, one = {0};
  size_t rl;
  for (const char *rt; (rt = sw_next_tag(&rec_tags, &rl)); ) {
    /* Match the opening tag WITHOUT its '>' so an element carrying attributes
     * is still a record. The UN and Canadian schemas write a bare
     * <INDIVIDUAL>, but Switzerland writes <target ssid="5142"> — matching
     * "<target>" found zero records in a 42 MB file that holds 17,292 of them,
     * and the source reported a clean screen. */
    char open[64], close[64];
    int openl = snprintf(open, sizeof open, "<%.*s", (int)rl, rt);
    snprintf(close, sizeof close, "</%.*s>", (int)rl, rt);
    const char *p = body;
    for (;;) {
      const char *s = strstr(p, open);
      /* reject a longer tag that merely shares the prefix (<targetGroup>) */
      while (s && !sw_name_end(s[openl])) s = strstr(s + 1, open);
      if (!s) break;
      const char *e = strstr(s, close);
      if (!e) break;
      size_t len = (size_t)(e + strlen(close) - s);
      idx++;
      p = e + strlen(close);

      /* the text we screen against: names + aliases only. Matching the whole
       * record (comments, addresses) would resurrect the false positives. */
      sw_buf_reset(&nm); sw_buf_reset(&hay); sw_buf_reset(&lst); sw_buf_reset(&det);
      sw_xml_collect_list(s, len, name_tags, &nm, " ");
      if (nm.n) sw_buf_add(&hay, nm.s, nm.n);
      sw_xml_collect_list(s, len, alias_tags, &hay, " | ");
      if (!hay.n) continue;
      named++;
      if (!sw_name_match(hay.s, q)) continue;

      sw_xml_collect_list(s, len, prog_tag, &lst, ", ");
      size_t tl;
      const char *dt = detail_tags;
      for (const char *t; (t = sw_next_tag(&dt, &tl)); ) {
        sw_buf_reset(&one);
        if (!sw_xml_collect(s, len, t, tl, &one, ", ")) continue;
        if (!one.n) continue;
        if (det.n) sw_buf_add(&det, " | ", 3);
        sw_buf_add(&det, t, tl);
        sw_buf_add(&det, ": ", 2);
        sw_buf_add(&det, one.s, one.n);
      }
      emitted += sw_emit(sink, service, rectype, q, nm.n ? nm.s : hay.s,
                         det.n ? det.s : NULL, lst.n ? lst.s : NULL,
                         NULL, listing_url, idx);
    }
  }
  int oom = nm.oom || hay.oom || lst.oom || det.oom || one.oom;
  free(nm.s); free(hay.s); free(lst.s); free(det.s); free(one.s);
  fprintf(stderr, "[%s] emitted %d (records scanned %d, with a name %ld)\n",
          service, emitted, idx, named);
  if (oom) { fprintf(stderr, "[%s] out of memory: screen incomplete\n", service); return -1; }
  if (!named) {
    fprintf(stderr, "[%s] the 200 body holds no named list record: not screened\n",
            service);
    return -1;
  }
  return emitted;
}

/* ---- World Bank debarred (JSON) ---------------------------------------- *
 * The apigw JSON returns { response: { ZPROCSUPP: [ { SUPP_NAME, DEBAR_FROM_DATE,
 * DEBAR_TO_DATE, GRND, SUPP_ADDR_COUNTRY_NAME, ... }, ... ] } } (field names per
 * the public feed). We filter on SUPP_NAME. Returns the number emitted, or -1
 * when the body holds no named firm (not JSON, an error object, no array). */
static int sw_worldbank(const source_ctx *ctx, intel_sink *sink, const char *body,
                        const char *q, const char *listing_url) {
  (void)ctx;
  cJSON *root = cJSON_Parse(body);
  if (!root) { fprintf(stderr, "[WORLDBANK_DEBARRED] parse fail\n"); return -1; }
  /* locate the firms array regardless of small wrapper differences */
  cJSON *arr = NULL;
  cJSON *resp = cJSON_GetObjectItem(root, "response");
  if (resp) {
    arr = cJSON_GetObjectItem(resp, "ZPROCSUPP");
    if (!cJSON_IsArray(arr)) arr = cJSON_GetObjectItem(resp, "DEBARRED_FIRMS");
  }
  if (!cJSON_IsArray(arr) && cJSON_IsArray(root)) arr = root;
  int emitted = 0, idx = 0;
  long named = 0;
  if (cJSON_IsArray(arr)) {
    cJSON *r;
    cJSON_ArrayForEach(r, arr) {
      const char *name = jo_sv(r, "SUPP_NAME");
      if (!name) name = jo_sv(r, "name");
      if (!name) { idx++; continue; }
      named++;
      /* same whole-word screening rule as the other lists — a raw substring
       * test here would match "PT INDO..." for the query "Indo" etc. */
      if (!sw_name_match(name, q)) { idx++; continue; }
      const char *ctry = jo_sv(r, "SUPP_ADDR_COUNTRY_NAME");
      const char *grnd = jo_sv(r, "GRND");
      const char *from = jo_sv(r, "DEBAR_FROM_DATE");
      const char *to   = jo_sv(r, "DEBAR_TO_DATE");
      char detail[512] = {0};
      snprintf(detail, sizeof detail, "%s%s%s%s%s%s%s",
               ctry ? "Country: " : "", ctry ? ctry : "",
               from ? " | Debarred: " : "", from ? from : "",
               to ? " to " : "", to ? to : "",
               "");
      emitted += sw_emit(sink, "WORLDBANK_DEBARRED", "sanctions-debarment",
                         q, name, detail[0] ? detail : NULL, grnd, NULL,
                         listing_url, idx);
      idx++;
    }
  }
  cJSON_Delete(root);
  fprintf(stderr, "[WORLDBANK_DEBARRED] emitted %d (firms scanned %ld)\n", emitted, named);
  if (!named) {
    fprintf(stderr, "[WORLDBANK_DEBARRED] the 200 body holds no named firm: not screened\n");
    return -1;
  }
  return emitted;
}

/* ---- dispatch table ----------------------------------------------------- */
typedef enum { M_OFAC_CSV, M_WB_JSON, M_SCAN, M_XML } sw_mode;
typedef struct {
  /* token_env: the credential's name; its value, URL-encoded, is appended to
   * `url`, which therefore ends in "?name=". NULL = keyless. */
  const char *id, *service, *rectype, *url, *listing, *token_env;
  sw_mode mode;
  /* M_XML only: which element is one record, which tags carry the name, the
   * aliases, the programme and the extra detail (all comma-separated). */
  const char *xml_rec, *xml_name, *xml_alias, *xml_prog, *xml_detail;
  /* M_SCAN only: where the NAME lives in the CSV.
   *   csv_delim   0 = comma, else the byte that separates the columns.
   *   name_col_lo 1-based first name column; 0 = layout unknown, in which
   *               case the WHOLE ROW is screened (over-matches on narrative
   *               columns, never misses, and says so).
   *   name_col_hi 1-based last name column, inclusive. */
  char csv_delim;
  int  name_col_lo, name_col_hi;
} sw_row;

static const sw_row ROWS[] = {
  /* OFAC SDN — keyless CSV bulk export */
  { "OFAC_SDN", "OFAC_SDN", "sanctions-sdn",
    "https://sanctionslistservice.ofac.treas.gov/api/PublicationPreview/exports/SDN.CSV",
    "https://sanctionssearch.ofac.treas.gov/", NULL, M_OFAC_CSV,
    /* sw_ofac_csv() parses the SDN export's own fixed column layout, so
     * neither the xml_* record description nor the name-column range is
     * consulted in this mode. Spelled out so the zeros read as a decision
     * rather than as a row somebody forgot to finish. */
    .xml_rec = NULL, .name_col_lo = 0 },
  /* EU consolidated — keyless. This was gated behind EU_SANCTIONS_TOKEN, which
   * nobody sets, so the URL was fetched as "...content?token=" and answered 403
   * on every run: a registered sanctions source that has never returned a row.
   * The token is not a credential — `dG9rZW4tMjAxNw` is base64 "token-2017",
   * the fixed value the Commission publishes on its own download page for
   * anonymous access. With it the endpoint returns ~25 MB of CSV, keyless.
   * Verified 2026-08-17: without it 403; with it 25,166,172 bytes. */
  { "EU_SANCTIONS", "EU_SANCTIONS", "sanctions-eu",
    "https://webgate.ec.europa.eu/fsd/fsf/public/files/csvFullSanctionsList_1_1/content?token=dG9rZW4tMjAxNw",
    "https://data.europa.eu/data/datasets/consolidated-list-of-persons-groups-and-entities-subject-to-eu-financial-sanctions",
    NULL, M_SCAN,
    /* SEMICOLON-delimited, names at columns 17-20. Read off the live export
     * rather than assumed — header fetched 2026-08-24, 25,166,172 bytes:
     *
     *   1  fileGenerationDate        …  16 Entity_Regulation_PublicationUrl
     *   17 NameAlias_LastName        18  NameAlias_FirstName
     *   19 NameAlias_MiddleName      20  NameAlias_WholeName
     *   21 NameAlias_NameLanguage    …  113 Citizenship_Regulation_…Url
     *
     * This is the layout the old `csv_name_cols` ("how many LEADING
     * COMMA-separated columns are the name") could not express at ANY value:
     * comma-splitting a semicolon file makes column 1 the whole line, and the
     * name columns are not leading. So the row was pinned at 0 = screen the
     * whole 113-column line, narrative columns (Entity_Remark,
     * Entity_DesignationDetails) included — the same over-match that made the
     * query "Putin" return 708 UK OFSI records. Now that sw_scan_lines takes a
     * delimiter and a range, the layout can simply be stated.
     *
     * Restricting the screen to 17-20 cannot miss an alias: this export is
     * denormalised, one row per NameAlias, repeating the entity block each
     * time — so "Saddam Hussein Al-Tikriti" and "Abu Ali" are two rows of the
     * same entity, each with its own populated name columns. Titles, functions
     * and document names are deliberately NOT in the range: they are not the
     * designated person's name. */
    .xml_rec = NULL, .csv_delim = ';', .name_col_lo = 17, .name_col_hi = 20 },
  /* UN Security Council consolidated — keyless XML, one record per
   * <INDIVIDUAL>/<ENTITY> element */
  { "UN_SANCTIONS", "UN_SANCTIONS", "sanctions-un",
    "https://scsanctions.un.org/resources/xml/en/consolidated.xml",
    "https://www.un.org/securitycouncil/content/un-sc-consolidated-list",
    NULL, M_XML,
    "INDIVIDUAL,ENTITY",
    "FIRST_NAME,SECOND_NAME,THIRD_NAME,FOURTH_NAME",
    "ALIAS_NAME",
    "UN_LIST_TYPE",
    "REFERENCE_NUMBER,LISTED_ON,NATIONALITY,DATE_OF_BIRTH,COMMENTS1",
    .name_col_lo = 0 },        /* M_XML: not a CSV, sw_scan_lines never runs */
  /* UK sanctions — keyless COMMA-separated CSV, one row per name.
   *
   * The OFSI export this row read (ofsistorage.blob.core.windows.net,
   * ConList.csv) is closed: 409 "PublicAccessNotPermitted", read 2027-01-01.
   * The FCDO's UK Sanctions List is the live official list and carries the
   * OFSI group id of each target, so the screen now reads that. Header read
   * 2027-01-01 (line 2; line 1 is a "Report Date" banner): columns 5-10 are
   * "Name 6" (family name) then "Name 1".."Name 5". Column 14, the name in a
   * non-Latin script, is NOT screened: the columns between are not names.
   * 59,076 rows, 6,478 targets, no field holding a line break. */
  { "UK_OFSI", "UK_OFSI", "sanctions-uk",
    "https://sanctionslist.fcdo.gov.uk/docs/UK-Sanctions-List.csv",
    "https://www.gov.uk/government/publications/the-uk-sanctions-list",
    NULL, M_SCAN, .csv_delim = ',', .name_col_lo = 5, .name_col_hi = 10 },
  /* World Bank debarred firms — NOT keyless any more. The gateway now answers
   * 401 "Access denied due to missing subscription key" on this path and on
   * its SANCTIONED_FIRM sibling, so the row was fetching nothing and reporting
   * CLEAR. Declaring the credential makes the failure honest: with no key set
   * the source reports "needs credential" instead of an empty screen, which is
   * the difference between "not debarred" and "not checked".
   * Verified 2026-08-17: 401 on both paths.
   *
   * The key goes in `?apikey=`, the form the sibling row
   * worldbank-debarred-firms uses on this host and was verified with
   * (collectors/pivot/table/hp3_worldbank_sanctions.c). It used to be glued
   * onto the path (".../DEBARRED_FIRMS<key>"), which also put it in the HTTP
   * log, where only query strings are dropped. UNVERIFIED on THIS path: no key
   * is available here, and without one the gateway answers the same 401 for
   * every path, existing or not (read 2027-01-01). */
  { "WORLDBANK_DEBARRED", "WORLDBANK_DEBARRED", "sanctions-debarment",
    "https://apigwext.worldbank.org/dvsvc/v1.0/json/APPLICATION/ADOBE_EXPRT_WS/OFFICIAL/DEBARRED_FIRMS?apikey=",
    "https://www.worldbank.org/en/projects-operations/procurement/debarred-firms",
    "WORLDBANK_API_KEY", M_WB_JSON,
    /* sw_worldbank() reads named JSON keys (SUPP_NAME, GRND, …), so no XML
     * record description and no CSV column range apply in this mode. */
    .xml_rec = NULL, .name_col_lo = 0 },
  /* Canada SEMA consolidated autonomous sanctions — keyless XML, one record
   * per <record> element (person: last + given name, else entity or ship).
   * The tags are bilingual, read off the live file 2027-01-01 (5,830 records);
   * the English-only names this row declared before matched none of them. */
  { "CA_SANCTIONS", "CA_SANCTIONS", "sanctions-ca",
    "https://www.international.gc.ca/world-monde/assets/office_docs/international_relations-relations_internationales/sanctions/sema-lmes.xml",
    "https://www.international.gc.ca/world-monde/international_relations-relations_internationales/sanctions/consolidated-consolide.aspx",
    NULL, M_XML,
    "record",
    "LastName-NomDeFamille,GivenName-Prenom,EntityOrShip-EntiteOuNavire",
    "Aliases-Alias",
    "Country-Pays",
    "Schedule-Annexe,Item-NumeroDarticle,DateOfListing-DateDinscription,"
    "DateOfBirthOrShipBuildDate-DateDeNaissanceOuDateDeConstructionDuNavire,"
    "ShipIMONumber-NumeroOMIDuNavire,TitleOrShipType-TitreOuTypeDeNavire",
    .name_col_lo = 0 },        /* M_XML: not a CSV, sw_scan_lines never runs */
  /* Australia DFAT consolidated list — the authoritative export is XLSX; the
   * open-data CSV mirror is used here. */
  { "AU_DFAT", "AU_DFAT", "sanctions-au",
    "https://www.dfat.gov.au/sites/default/files/regulation8_consolidated.csv",
    "https://www.dfat.gov.au/international-relations/security/sanctions/consolidated-list",
    NULL, M_SCAN,
    /* name_col_lo stays 0 = "layout unknown, screen the whole row", and it
     * stays there UNVERIFIED. dfat.gov.au refused every connection from the
     * build host on 2026-08-24 (curl exit 92 on HTTP/2, exit 28 timeout on
     * HTTP/1.1 and on forced IPv4; the sanctions landing page is unreachable
     * too), and again on the retry that accompanied the EU fix below — so the
     * real header still could not be read. A column range written from memory
     * would be a guess baked into a sanctions screen, which is worse than
     * admitting the layout is unknown, so it keeps the conservative value: it
     * over-matches on narrative columns but never misses a listed name.
     *
     * The EXCUSE for leaving it is gone, though — sw_scan_lines now takes a
     * delimiter and an arbitrary column range, so whatever the header turns
     * out to say can be expressed here. All that is missing is one successful
     * fetch of the file by someone whose network this host is not on. */
    .xml_rec = NULL, .name_col_lo = 0 },
  /* Switzerland SECO sanctions — keyless XML export.
   *
   * The registered action was `downloadXmlGesamtlisteEn`, which is not the
   * export: it answers HTTP 200 with a 3,290-byte XHTML landing page. The
   * fetch succeeded, the scan found no names, and the source reported CLEAR on
   * every run — so the Swiss list has never actually been screened. The export
   * is `downloadXmlGesamtlisteAction`, which returns ~42 MB containing 17,292
   * <target> records. Verified 2026-08-17: 3,290 bytes vs 42,194,880.
   *
   * Also promoted from M_SCAN to M_XML. A text scan of 42 MB cannot see a name
   * whose parts are split across <name-part> elements — the same per-line
   * failure documented above for the UN and Canadian lists, which is why those
   * two are record-aware. Swiss names live in <value> under <name-part>, with
   * transliterations in <spelling-variant>, so both are collected. */
  { "CH_SECO", "CH_SECO", "sanctions-ch",
    "https://www.sesam.search.admin.ch/sesam-search-web/pages/downloadXmlGesamtliste.xhtml?lang=en&action=downloadXmlGesamtlisteAction",
    "https://www.seco.admin.ch/seco/en/home/Aussenwirtschaftspolitik_Wirtschaftliche_Zusammenarbeit/Wirtschaftsbeziehungen/exportkontrollen-und-sanktionen/sanktionen-embargos/sanktionsmassnahmen/suche_sanktionsadressaten.html",
    NULL, M_XML,
    "target",
    "value",
    "spelling-variant",
    "sanctions-set-id",
    "other-information",
    .name_col_lo = 0 },        /* M_XML: not a CSV, sw_scan_lines never runs */
};

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *q = (ctx->entity && *ctx->entity) ? ctx->entity : NULL;
  if (!q) return -1;
  if (strlen(q) < 3) {                    /* too short → nothing but noise */
    fprintf(stderr, "[sanctions] entity too short, skipping\n");
    return 0;
  }

  for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
    if (strcmp(ctx->source_id, ROWS[i].id) != 0) continue;
    const sw_row *r = &ROWS[i];

    /* token-gated lists: no token → a needs-credential notice */
    char url[1200];
    if (r->token_env) {
      const char *tok = jo_env(r->token_env);
      if (!tok) {
        return jo_needs_credential(sink, r->id, r->id,
                                   (const char *const[]){r->token_env, NULL}, NULL, NULL);
      }
      char *enc = jo_urlencode(tok);
      if (!enc) return -1;
      int ul = snprintf(url, sizeof url, "%s%s", r->url, enc);
      free(enc);
      if (ul < 0 || (size_t)ul >= sizeof url) {
        fprintf(stderr, "[%s] %s is too long for a URL\n", r->id, r->token_env);
        return -1;
      }
    } else {
      snprintf(url, sizeof url, "%s", r->url);
    }

    const char *hdrs[] = {
      "Accept: application/json, text/csv, application/xml;q=0.9, */*;q=0.8",
      NULL };
    /* These are whole consolidated registers, not pages: the Swiss list is
     * 42 MB, the EU CSV 25 MB, the UK OFSI list 54 MB. jo_get's 20-second
     * default cannot finish any of them, and a timeout here returns NULL, which
     * this function treats as an honest empty — i.e. the screen reports the
     * name as CLEAR because the download did not complete. For a sanctions
     * check that failure mode is the dangerous one, so these fetches are given
     * the time a bulk register actually needs. */
    char *body = jo_get_t(ctx, url, hdrs, r->id, 120000);
    if (!body) return jo_fail_rc(jo_last_status(), 0);                   /* 2026-11-07: a failed fetch is -1, not an honest empty */

    int emitted = 0;
    switch (r->mode) {
      case M_OFAC_CSV:
        emitted = sw_ofac_csv(ctx, sink, body, q, r->service, r->rectype, r->listing);
        break;
      case M_WB_JSON:
        emitted = sw_worldbank(ctx, sink, body, q, r->listing);
        break;
      case M_XML:
        emitted = sw_scan_xml(sink, body, q, r->service, r->rectype, r->listing,
                              r->xml_rec, r->xml_name, r->xml_alias,
                              r->xml_prog, r->xml_detail);
        break;
      case M_SCAN:
      default:
        emitted = sw_scan_lines(sink, body, q, r->service, r->rectype,
                                r->listing, r->csv_delim,
                                r->name_col_lo, r->name_col_hi);
        break;
    }
    free(body);
    /* No match in a list that was READ is an honest empty. A body that is not
     * the list was not screened, and must not read as CLEAR. */
    return emitted < 0 ? -1 : 0;
  }
  return -1;
}

#define SANCT_DEF(SYM, ID, NAME, NAMEJA, URL, DESC) \
  static const source_def SYM = { .id = ID, .collector = "osint_" "government", .name = NAME, \
    .name_ja = NAMEJA, .update_interval_sec = 0, .run = run, \
    .category = "government", .type = "dataset", .url = URL, .description = DESC, \
    .layer = NULL, .free_tier = 1 }; \
  REGISTER_SOURCE(SYM)

SANCT_DEF(sw_ofac_def, "OFAC_SDN", "OFAC SDN Sanctions", "OFAC SDN 制裁リスト",
  "https://sanctionssearch.ofac.treas.gov/",
  "US Treasury OFAC Specially Designated Nationals list — screen a name against the SDN CSV export");
SANCT_DEF(sw_eu_def, "EU_SANCTIONS", "EU Consolidated Sanctions", "EU 制裁統合リスト",
  "https://data.europa.eu/data/datasets/consolidated-list-of-persons-groups-and-entities-subject-to-eu-financial-sanctions",
  "EU consolidated financial-sanctions list (needs EU_SANCTIONS_TOKEN for the export)");
SANCT_DEF(sw_un_def, "UN_SANCTIONS", "UN Security Council Sanctions", "国連安保理 制裁リスト",
  "https://www.un.org/securitycouncil/content/un-sc-consolidated-list",
  "UN Security Council consolidated sanctions list (keyless XML export)");
SANCT_DEF(sw_uk_def, "UK_OFSI", "UK OFSI Sanctions", "英国 OFSI 制裁リスト",
  "https://www.gov.uk/government/publications/the-uk-sanctions-list",
  "UK Sanctions List (FCDO) — screen a name against every listed name and alias (keyless CSV export)");
SANCT_DEF(sw_wb_def, "WORLDBANK_DEBARRED", "World Bank Debarred Firms", "世界銀行 資格停止企業",
  "https://www.worldbank.org/en/projects-operations/procurement/debarred-firms",
  "World Bank debarred/ineligible firms & individuals (keyless JSON export)");
SANCT_DEF(sw_ca_def, "CA_SANCTIONS", "Canada SEMA Sanctions", "カナダ SEMA 制裁リスト",
  "https://www.international.gc.ca/world-monde/international_relations-relations_internationales/sanctions/consolidated-consolide.aspx",
  "Canada consolidated autonomous sanctions list (SEMA, keyless XML export)");
SANCT_DEF(sw_au_def, "AU_DFAT", "Australia DFAT Sanctions", "豪州 DFAT 制裁リスト",
  "https://www.dfat.gov.au/international-relations/security/sanctions/consolidated-list",
  "Australia DFAT consolidated sanctions list (keyless CSV export)");
SANCT_DEF(sw_ch_def, "CH_SECO", "Switzerland SECO Sanctions", "スイス SECO 制裁リスト",
  "https://www.seco.admin.ch/",
  "Switzerland SECO sanctions list (keyless XML export)");
