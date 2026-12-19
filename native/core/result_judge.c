/* core/result_judge.c — see result_judge.h. */
#include "result_judge.h"
#include "../third_party/cJSON.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *rj_outcome_name(rj_outcome o) {
  switch (o) {
    case RJ_DATA:         return "data";
    case RJ_EMPTY:        return "empty";
    case RJ_NOT_OBTAINED: return "not_obtained";
  }
  return "not_obtained";
}

/* Keys that ECHO THE REQUEST (the list core/relevance.c strips) and keys the
 * ENGINE writes into every record (hpengine's `service`, `source_id`,
 * `real_fetch`; the fetch timestamps). Neither is something the upstream told
 * us about the entity. Deliberately NOT here although the sweep's heuristic
 * has them: `type`, `status`, `description`, `timestamp`, `source` — 1,250 /
 * 400 / 756 / 1,246 recorded records carry them as the upstream's own
 * fields, and a judge that skipped them would demote real answers. */
static const char *const SKIP_KEYS[] = {
  "query", "endpoint", "entity", "entity_type", "request_url", "search_term",
  "searched", "q",
  "service", "source_id", "real_fetch", "fetched_at", "retrieved_at",
  "checked_at", "record_type", "disclaimer",
  /* Records stored before 2026-12-12 carry the engine's own `jo_outcome`
   * stamp. It is no verdict any more (result_judge.h), and it is not
   * something the upstream said either: bookkeeping, skipped like the rest. */
  "jo_outcome", NULL
};

/* PAGING AND TRANSPORT NUMBERS (audit 2026-12-12). `{"total":0,"page":1,
 * "results":[]}` was DATA at confidence 70 because `page:1` is a non-zero
 * number. A number under one of these names says where in a listing the
 * answer sits or how the request went, never anything about the entity. Only
 * NUMBERS are skipped: a string under `start` or `size` is the upstream's
 * own field and is read like any other. */
static const char *const PAGING_NUM_KEYS[] = {
  "page", "pages", "page_number", "pagenumber", "page_no", "pageno",
  "current_page", "currentpage", "page_size", "pagesize", "per_page",
  "perpage", "limit", "offset", "skip", "start", "rows", "took",
  "status_code", "statuscode", "http_status", "httpstatus", NULL
};

/* Booleans that describe the ENVELOPE (did the call work, is there another
 * page), not the entity. Any other boolean is an answer: `{"sanctioned":true}`
 * and `{"valid":false}` each say something the caller did not send, and both
 * read as no content before 2026-12-12. */
static const char *const ENVELOPE_BOOL_KEYS[] = {
  "success", "ok", "found", "error", "status", "cached", "from_cache",
  "truncated", "has_more", "hasmore", "more", "has_next", "hasnext",
  "has_previous", "hasprevious", "is_last", "islast", "is_first", "isfirst",
  "last", "first", "incomplete_results", "timed_out", "partial", NULL
};

/* What an error or status envelope is made of. A top-level `status`, `error`,
 * `result` or `message` decides the record ONLY when nothing outside these
 * names says anything (self_report). */
static const char *const ENVELOPE_KEYS[] = {
  "status", "error", "result", "message", "msg", "code", "detail", "details",
  "reason", "errors", "error_code", "errorcode", "error_message",
  "errormessage", "error_description", "success", "ok", "timestamp", "time",
  "path", "request_id", "requestid", "trace_id", "traceid", "version",
  "documentation_url", "docs", "help", NULL
};

static int key_in(const char *k, const char *const *list) {
  if (!k) return 0;
  for (int i = 0; list[i]; i++)
    if (!strcasecmp(k, list[i])) return 1;
  return 0;
}

static int skip_key(const char *k) {
  if (!k) return 0;
  for (int i = 0; SKIP_KEYS[i]; i++)
    if (!strcasecmp(k, SKIP_KEYS[i])) return 1;
  return 0;
}

/* trimmed, ASCII-case-insensitive equality */
static int same_text(const char *a, const char *b) {
  if (!a || !b) return 0;
  while (isspace((unsigned char)*a)) a++;
  while (isspace((unsigned char)*b)) b++;
  size_t la = strlen(a), lb = strlen(b);
  while (la && isspace((unsigned char)a[la - 1])) la--;
  while (lb && isspace((unsigned char)b[lb - 1])) lb--;
  return la == lb && la > 0 && strncasecmp(a, b, la) == 0;
}

/* A value that is ONLY a link: an http(s) URL with no whitespace in it. The
 * whitespace test is not cosmetic. CONSOB's search hits were stored with the
 * printed link as their title — "https://www.consob.it/…COM_TOYOTA TSUSHO
 * METALS LTD" — and the name after the link is the finding; read as "a URL",
 * the one real hit in that answer was demoted (measured on the 2026-12-06
 * recording, then fixed here). */
static int is_url(const char *s) {
  while (s && isspace((unsigned char)*s)) s++;
  if (!s || (strncasecmp(s, "http://", 7) && strncasecmp(s, "https://", 8))) return 0;
  const char *p = s;
  while (*p && !isspace((unsigned char)*p)) p++;
  while (*p && isspace((unsigned char)*p)) p++;
  return *p == 0;
}

static int blank(const char *s) {
  if (!s) return 1;
  while (isspace((unsigned char)*s)) s++;
  return !*s;
}

/* What leaf values say, collected in one walk. */
typedef struct {
  int substantive;   /* a value the caller did not send                       */
  int links;         /* URL values                                            */
  int echoes;        /* the entity itself, or a skipped key                    */
  int paging;        /* paging / transport numbers, envelope booleans         */
} leaf_count;

/* `key` is the name the value sits under in its parent OBJECT (NULL inside an
 * array or at the root). */
static void walk(const cJSON *v, const char *key, const char *entity,
                 leaf_count *c, int depth) {
  if (!v || depth > 32) return;
  if (cJSON_IsObject(v) || cJSON_IsArray(v)) {
    const cJSON *x;
    cJSON_ArrayForEach(x, v) {
      if (cJSON_IsObject(v) && skip_key(x->string)) { c->echoes++; continue; }
      walk(x, cJSON_IsObject(v) ? x->string : NULL, entity, c, depth + 1);
    }
    return;
  }
  if (cJSON_IsString(v)) {
    const char *s = v->valuestring;
    if (blank(s)) return;
    if (is_url(s)) { c->links++; return; }
    if (entity && same_text(s, entity)) { c->echoes++; return; }
    /* `"error":"none"` is envelope, not an answer. */
    if (key && !strcasecmp(key, "error") && same_text(s, "none")) { c->paging++; return; }
    c->substantive++;
    return;
  }
  /* A number is a finding, except 0: `{"count":0,"results":[]}` is the
   * upstream saying "nothing", and counting its zero would make every empty
   * search answer DATA. Nor is a paging or transport number one
   * (PAGING_NUM_KEYS). A boolean is a finding unless it describes the
   * envelope (ENVELOPE_BOOL_KEYS); null says nothing. */
  if (cJSON_IsNumber(v)) {
    if (v->valuedouble == 0) return;
    if (key_in(key, PAGING_NUM_KEYS)) { c->paging++; return; }
    c->substantive++;
    return;
  }
  if (cJSON_IsBool(v)) {
    if (key_in(key, ENVELOPE_BOOL_KEYS)) c->paging++;
    else c->substantive++;
  }
}

/* 1 when the object says, at top level, that it counted its results and the
 * count is zero: `{"total":0,"page":1,"results":[]}`. Asked only of a record
 * in which nothing substantive was found, so it can turn a "no content" into
 * an honest empty and can never demote a finding. */
static int says_zero_count(const cJSON *doc) {
  static const char *const K[] = { "total", "count", "total_count", "totalcount",
    "total_results", "totalresults", "result_count", "resultcount", "hits",
    "total_hits", "totalhits", "numfound", "num_found", "num_results",
    "numresults", "total_records", "totalrecords", "total_items", "totalitems",
    NULL };
  if (!cJSON_IsObject(doc)) return 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, doc)
    if (cJSON_IsNumber(x) && x->valuedouble == 0 && key_in(x->string, K)) return 1;
  return 0;
}

/* `s` begins with one of the phrases an upstream uses to report that it found
 * nothing ("No results found", "not_found"). "none" counts only as the WHOLE
 * value: "None of the directors resigned" is an answer. */
static int says_not_found(const char *s) {
  static const char *const W[] = { "not found", "not_found", "notfound",
    "no results", "no result", "no records", "no record", "no data",
    "no matches", "no match", "nothing found",
    "0 results", "zero results", NULL };
  if (!s) return 0;
  while (isspace((unsigned char)*s)) s++;
  if (same_text(s, "none")) return 1;          /* the whole value, only */
  for (int i = 0; W[i]; i++) {
    size_t n = strlen(W[i]);
    if (!strncasecmp(s, W[i], n) && !isalnum((unsigned char)s[n])) return 1;
  }
  return 0;
}

static int says_failed(const char *s) {
  static const char *const W[] = { "invalid", "error", "failed", "failure",
    "fail", "unknown", NULL };
  if (!s) return 0;
  while (isspace((unsigned char)*s)) s++;
  for (int i = 0; W[i]; i++) {
    size_t n = strlen(W[i]);
    if (!strncasecmp(s, W[i], n) && !isalnum((unsigned char)s[n])) return 1;
  }
  return 0;
}

/* The record's own report of how the lookup went, read from the four keys
 * upstreams use for it — top level only, because a nested `status` is almost
 * always a field of the thing found (a company's status, a case's status). */
static rj_outcome self_report(const cJSON *doc, const char *entity,
                              const char **why) {
  if (!cJSON_IsObject(doc)) return RJ_DATA;
  const cJSON *f = cJSON_GetObjectItem(doc, "found");
  if (cJSON_IsFalse(f)) { *why = "says_not_found"; return RJ_EMPTY; }
  /* A collector's own failure envelope: `"success":false` beside an `error`
   * string. GSI_HISTORICAL and ADVISORY_COUNCILS emit
   * {"error":"fetch_failed","detail":"no HTTP 200 body …","success":false}
   * as their record; read field by field, `detail` is a sentence, so the
   * live run of 2026-12-07 judged both DATA. Both keys, top level, or it is
   * not this shape. */
  const cJSON *sc = cJSON_GetObjectItem(doc, "success");
  const cJSON *er = cJSON_GetObjectItem(doc, "error");
  if (cJSON_IsFalse(sc) && cJSON_IsString(er) && !blank(er->valuestring)) {
    *why = "says_failed";
    return RJ_NOT_OBTAINED;
  }
  /* THESE FOUR NAMES ARE ALSO ORDINARY FIELDS (audit 2026-12-12). A company
   * record with `"status":"Unknown"` read not_obtained and a full record with
   * `"error":"none"` read empty: the word was taken for the record's verdict
   * although the record went on to describe the entity. So the word decides
   * only when the record is an ENVELOPE — nothing outside ENVELOPE_KEYS says
   * anything. And `error: "none"` is the upstream reporting NO error. */
  static const char *const K[] = { "status", "error", "result", "message", NULL };
  rj_outcome said = RJ_DATA;
  for (int i = 0; K[i] && said == RJ_DATA; i++) {
    const cJSON *x = cJSON_GetObjectItem(doc, K[i]);
    if (!cJSON_IsString(x)) continue;
    if (i == 1 && same_text(x->valuestring, "none")) continue;
    if (says_not_found(x->valuestring)) { *why = "says_not_found"; said = RJ_EMPTY; }
    else if (says_failed(x->valuestring)) { *why = "says_failed"; said = RJ_NOT_OBTAINED; }
  }
  if (said == RJ_DATA) return RJ_DATA;
  leaf_count rest = {0};
  const cJSON *x;
  cJSON_ArrayForEach(x, doc) {
    if (skip_key(x->string) || key_in(x->string, ENVELOPE_KEYS)) continue;
    walk(x, x->string, entity, &rest, 1);
  }
  if (rest.substantive > 0) { *why = NULL; return RJ_DATA; }
  return said;
}

/* ── a row's declaration ──────────────────────────────────────────────────
 * hpengine's `outcome_when` ("path=value:outcome[,…]", lib/hpengine.h) read
 * against the stored record. The engine stores the FLATTENED record, so
 * `path` is a top-level key of the payload, matched exactly; `value` is
 * compared with the field rendered as the engine renders a scalar (a string
 * as it is, an integral number without a fraction, `true`/`false`, `null`).
 * The first matching entry wins; a malformed entry ends the reading with no
 * match (hptest refuses to let one ship: hp_outcome_when_check). */
static const char *scalar_text(const cJSON *v, char *buf, size_t cap) {
  if (cJSON_IsNull(v)) return "null";
  if (cJSON_IsString(v)) return v->valuestring && v->valuestring[0] ? v->valuestring : NULL;
  if (cJSON_IsNumber(v)) {
    double d = v->valuedouble;
    if (d >= -9223372036854775808.0 && d < 9223372036854775808.0 &&
        d == (double)(long long)d)
      snprintf(buf, cap, "%lld", (long long)d);
    else
      snprintf(buf, cap, "%.10g", d);
    return buf;
  }
  if (cJSON_IsBool(v)) return cJSON_IsTrue(v) ? "true" : "false";
  return NULL;
}

int rj_declared(const char *outcome_when, const char *payload, rj_outcome *out) {
  if (!outcome_when || !*outcome_when || blank(payload)) return 0;
  cJSON *doc = cJSON_Parse(payload);
  int hit = 0;
  if (cJSON_IsObject(doc)) {
    for (const char *p = outcome_when; *p && !hit; ) {
      size_t n = strcspn(p, ",");
      const char *eq = memchr(p, '=', n);
      const char *co = NULL;
      for (const char *q = p + n; q > p; q--) if (q[-1] == ':') { co = q - 1; break; }
      if (!eq || eq == p || !co || co < eq) break;            /* malformed */
      size_t pn = (size_t)(eq - p), vn = (size_t)(co - eq - 1);
      size_t on = (size_t)(p + n - (co + 1));
      rj_outcome o;
      if (on == 4 && !strncmp(co + 1, "data", 4)) o = RJ_DATA;
      else if (on == 5 && !strncmp(co + 1, "empty", 5)) o = RJ_EMPTY;
      else if (on == 12 && !strncmp(co + 1, "not_obtained", 12)) o = RJ_NOT_OBTAINED;
      else break;                                             /* malformed */
      char key[256], buf[64];
      if (pn < sizeof key) {
        memcpy(key, p, pn); key[pn] = 0;
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(doc, key);
        const char *txt = v ? scalar_text(v, buf, sizeof buf) : NULL;
        if (txt && strlen(txt) == vn && !strncmp(txt, eq + 1, vn)) {
          if (out) *out = o;
          hit = 1;
        }
      }
      p += n;
      if (*p == ',') p++;
    }
  }
  cJSON_Delete(doc);
  return hit;
}

/* 1 when the query string of URL `u` carries `entity` as a parameter VALUE
 * (`?q=Toyota`, `&keyword=Toyota`; `+` and %20 read as spaces, `&amp;` as a
 * separator). */
static int url_query_has(const char *u, const char *entity) {
  if (!u || !entity || blank(entity)) return 0;
  const char *q = strchr(u, '?');
  if (!q) return 0;
  char val[512];
  for (const char *p = q + 1; *p; ) {
    const char *eq = strchr(p, '=');
    if (!eq) break;
    const char *v = eq + 1;
    size_t n = 0;
    while (v[n] && v[n] != '&' && v[n] != '#' && v[n] != ';' && v[n] != '?' &&
           n < sizeof val - 1) n++;
    size_t o = 0;
    for (size_t i = 0; i < n && o < sizeof val - 1; i++) {
      if (v[i] == '+') val[o++] = ' ';
      else if (v[i] == '%' && i + 2 < n && isxdigit((unsigned char)v[i + 1]) &&
               isxdigit((unsigned char)v[i + 2])) {
        char h[3] = { v[i + 1], v[i + 2], 0 };
        val[o++] = (char)strtol(h, NULL, 16);
        i += 2;
      } else val[o++] = v[i];
    }
    val[o] = 0;
    if (same_text(val, entity)) return 1;
    p = v + n;
    while (*p && *p != '&' && *p != '?') p++;   /* skip to the next separator */
    if (!*p) break;
    p++;
  }
  return 0;
}

static int icontains(const char *hay, const char *needle) {
  if (!hay || !needle || !*needle) return 0;
  size_t n = strlen(needle);
  for (const char *p = hay; *p; p++)
    if (!strncasecmp(p, needle, n)) return 1;
  return 0;
}

/* A LINK BACK INTO THE UPSTREAM'S OWN SEARCH FOR THE ENTITY: every URL in the
 * record carries the entity as a query value, every other string is the
 * record's title, and the title does not name the entity. An HTML row that
 * mines a search page's anchors stores the page's own chrome this way —
 * IBBI's ten category tabs ("Everything", "Orders", … each ?keyword=Toyota),
 * Mongolia's two language switches, Slovakia's "Download", New Zealand's
 * "Supplier log in" (live run of 2026-12-07). Each says only "search for
 * the entity here", which is a link, not a finding. A hit whose title names
 * the entity ("Toyota Central Europe s. r. o.") is never this. */
static int search_link_only(const cJSON *doc, const char *title, const char *entity) {
  if (!cJSON_IsObject(doc) || !entity || blank(entity)) return 0;
  if (title && icontains(title, entity)) return 0;
  int urls = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, doc) {
    if (skip_key(x->string)) continue;
    if (!cJSON_IsString(x)) return 0;            /* a number, a bool: content */
    const char *v = x->valuestring;
    if (blank(v)) continue;
    if (is_url(v)) {
      if (!url_query_has(v, entity)) return 0;
      urls++;
      continue;
    }
    if (title && same_text(v, title)) continue;
    return 0;
  }
  return urls > 0;
}

/* A title is a finding unless it is the entity, a URL, the engine's own
 * service label, or `<record_type> <entity>`. */
static int title_substantive(const intel_item *it, const cJSON *doc,
                             const char *entity) {
  const char *t = it->title;
  if (blank(t) || is_url(t)) return 0;
  if (entity && same_text(t, entity)) return 0;
  if (cJSON_IsObject(doc)) {
    const cJSON *sv = cJSON_GetObjectItem(doc, "service");
    if (cJSON_IsString(sv) && same_text(t, sv->valuestring)) return 0;
    const cJSON *si = cJSON_GetObjectItem(doc, "source_id");
    if (cJSON_IsString(si) && same_text(t, si->valuestring)) return 0;
  }
  if (it->record_type && entity) {
    size_t n = strlen(it->record_type);
    if (!strncmp(t, it->record_type, n) && t[n] == ' ' && same_text(t + n + 1, entity))
      return 0;
  }
  return 1;
}

/* A summary is a finding on the same terms as a title: text that is not
 * blank, not only a link, not the entity handed back, and not the title
 * again (which title_substantive has already judged). */
static int summary_substantive(const intel_item *it, const char *entity) {
  const char *s = it->summary;
  if (blank(s) || is_url(s)) return 0;
  if (entity && same_text(s, entity)) return 0;
  if (it->title && same_text(s, it->title)) return 0;
  return 1;
}

rj_outcome rj_judge_record(const intel_item *it, const char *entity,
                           const char **why) {
  return rj_judge_record_declared(it, entity, NULL, why);
}

rj_outcome rj_judge_record_declared(const intel_item *it, const char *entity,
                                    const char *outcome_when, const char **why) {
  const char *dummy;
  if (!why) why = &dummy;
  *why = NULL;
  if (!it) { *why = "no_content"; return RJ_NOT_OBTAINED; }
  /* the payload dual_emit() captures: body preferred, else properties */
  const char *payload = !blank(it->body) ? it->body : it->properties_json;
  /* A record with NOTHING in it — no title, no summary, no payload — says
   * nothing, and nothing is not a finding (owner's decision 2026-12-12; it
   * was counted as data, "a row we cannot judge"). It stays stored and
   * served; only the verdict changes. */
  if (blank(it->title) && blank(it->summary) && blank(payload)) {
    *why = "blank_record";
    return RJ_NOT_OBTAINED;
  }

  /* The ROW's declared outcome wins over everything below. */
  {
    rj_outcome o = RJ_DATA;
    if (rj_declared(outcome_when, payload, &o)) {
      if (o != RJ_DATA) *why = "declared";
      return o;
    }
  }
  cJSON *doc = payload ? cJSON_Parse(payload) : NULL;
  /* A payload that is not JSON (article text, a cut recording) is read as
   * text: a finding unless it is only the entity or a link. */
  if (!doc && !blank(payload)) {
    if (is_url(payload)) { *why = "link_only"; }
    else if (entity && same_text(payload, entity)) { *why = "echo_only"; }
    else return RJ_DATA;
    return title_substantive(it, NULL, entity) ? RJ_DATA : RJ_NOT_OBTAINED;
  }

  rj_outcome self = self_report(doc, entity, why);
  if (self != RJ_DATA) { cJSON_Delete(doc); return self; }
  if (search_link_only(doc, it->title, entity)) {
    cJSON_Delete(doc);
    *why = "search_link";
    return RJ_NOT_OBTAINED;
  }

  int title_ok = title_substantive(it, doc, entity) ||
                 summary_substantive(it, entity);
  leaf_count c = {0};
  walk(doc, NULL, entity, &c, 0);
  int zero = says_zero_count(doc);
  cJSON_Delete(doc);
  if (title_ok || c.substantive) return RJ_DATA;
  /* nothing substantive, and the upstream's own count is zero: it answered,
   * and the answer is "nothing" */
  if (zero) { *why = "says_not_found"; return RJ_EMPTY; }
  *why = c.links ? "link_only" : c.echoes ? "echo_only" : "no_content";
  return RJ_NOT_OBTAINED;
}

/* ── the answer's shape ─────────────────────────────────────────────────── */
#define RJ_FNV_OFF 1469598103934665603ULL
#define RJ_FNV_PRM 1099511628211ULL

/* Feed `s` into *h with every ASCII-case-insensitive occurrence of `entity`
 * replaced by the byte 0x01, then a 0x00 separator. */
static void shape_feed(unsigned long long *h, const char *s, const char *entity) {
  size_t el = (entity && !blank(entity)) ? strlen(entity) : 0;
  for (const char *p = s; p && *p; ) {
    if (el && !strncasecmp(p, entity, el)) {
      *h = (*h ^ 0x01u) * RJ_FNV_PRM;
      p += el;
      continue;
    }
    *h = (*h ^ (unsigned char)*p) * RJ_FNV_PRM;
    p++;
  }
  *h = (*h ^ 0x00u) * RJ_FNV_PRM;
}

static void shape_walk(const cJSON *v, const char *entity, unsigned long long *h,
                       int depth) {
  if (!v || depth > 32) return;
  if (cJSON_IsObject(v) || cJSON_IsArray(v)) {
    const cJSON *x;
    cJSON_ArrayForEach(x, v) {
      if (cJSON_IsObject(v) && skip_key(x->string)) continue;
      if (cJSON_IsObject(v) && x->string) shape_feed(h, x->string, NULL);
      shape_walk(x, entity, h, depth + 1);
    }
    return;
  }
  if (cJSON_IsString(v)) {
    if (blank(v->valuestring) || is_url(v->valuestring)) return;
    shape_feed(h, v->valuestring, entity);
  } else if (cJSON_IsNumber(v)) {
    char n[48];
    snprintf(n, sizeof n, "%.17g", v->valuedouble);
    shape_feed(h, n, NULL);
  }
}

int rj_record_shape(const intel_item *it, const char *entity, unsigned long long *h) {
  if (!it || !h) return 0;
  const char *payload = !blank(it->body) ? it->body : it->properties_json;
  if (blank(it->title) && blank(it->summary) && blank(payload)) return 0;
  unsigned long long x = RJ_FNV_OFF;
  if (!blank(it->title) && !is_url(it->title)) shape_feed(&x, it->title, entity);
  x = (x ^ 0x02u) * RJ_FNV_PRM;
  if (!blank(it->summary) && !is_url(it->summary)) shape_feed(&x, it->summary, entity);
  x = (x ^ 0x03u) * RJ_FNV_PRM;
  cJSON *doc = payload ? cJSON_Parse(payload) : NULL;
  if (doc) shape_walk(doc, entity, &x, 0);
  else if (payload && !is_url(payload)) shape_feed(&x, payload, entity);
  cJSON_Delete(doc);
  *h = x;
  return 1;
}

void rj_tally_shape_hex(const rj_tally *t, char out[17]) {
  out[0] = 0;
  if (!t || t->shape_n <= 0 || t->shape_unread > 0) return;
  snprintf(out, 17, "%016llx", t->shape);
}

void rj_tally_add(rj_tally *t, const intel_item *it, const char *entity) {
  rj_tally_add_declared(t, it, entity, NULL);
}

void rj_tally_add_declared(rj_tally *t, const intel_item *it, const char *entity,
                           const char *outcome_when) {
  if (!t) return;
  unsigned long long rh;
  if (rj_record_shape(it, entity, &rh)) { t->shape += rh; t->shape_n++; }
  else t->shape_unread++;
  const char *why = NULL;
  switch (rj_judge_record_declared(it, entity, outcome_when, &why)) {
    case RJ_DATA: t->data++; break;
    case RJ_EMPTY:
      t->empty++;
      if (!t->why_empty) t->why_empty = why;
      break;
    case RJ_NOT_OBTAINED:
      t->not_obtained++;
      if (!t->why_not) t->why_not = why;
      break;
  }
}

rj_outcome rj_verdict(const rj_tally *t, int rc, int n_records,
                      const char *notice_status, const char **why) {
  const char *dummy;
  if (!why) why = &dummy;
  *why = NULL;
  if (n_records > 0 && t) {
    if (t->data > 0) return RJ_DATA;
    /* Records, and none of them a finding. If any says "not found", the
     * upstream ANSWERED and the answer was nothing; otherwise nothing was
     * obtained — only links, echoes and errors came back. */
    if (t->empty > 0) { *why = t->why_empty ? t->why_empty : "says_not_found"; return RJ_EMPTY; }
    *why = t->why_not ? t->why_not : "no_content";
    return RJ_NOT_OBTAINED;
  }
  if (n_records > 0) return RJ_DATA;          /* no tally: nothing to judge by */
  if (rc < 0) { *why = "service_error"; return RJ_NOT_OBTAINED; }
  if (notice_status && *notice_status) {
    if (!strcmp(notice_status, "no_data") || !strcmp(notice_status, "not_found")) {
      *why = "declared_empty";
      return RJ_EMPTY;
    }
    if (!strcmp(notice_status, "needs_credential") ||
        !strcmp(notice_status, "no_api_key")) {
      *why = "not_configured";
      return RJ_NOT_OBTAINED;
    }
    if (!strcmp(notice_status, "fetch_failed")) { *why = "refused"; return RJ_NOT_OBTAINED; }
    *why = notice_status;
    return RJ_NOT_OBTAINED;
  }
  *why = "no_records";
  return RJ_EMPTY;
}
