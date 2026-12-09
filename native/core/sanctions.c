/* core/sanctions.c — OFAC SDN screen. Contract and confidence design in
 * sanctions.h. Ported from OSIRIS src/lib/sanctions.ts via the stale Node
 * port's places/sanctions.js + crosscheck.js (MIT).
 *
 * Lesson carried from OSINTsaas (its AUDIT.md §3.5 and the 2026 sweep): its
 * SANCTIONS_CHECK answered "CLEAR, no significant matches" having reached no
 * list at all. Here a screen with no list loaded is an ERROR (502, "not
 * screened"), never an empty match list; every answer says how many entries
 * were screened and when the list was fetched. */
#include "sanctions.h"
#include "httpclient.h"
#include "layertab.h"
#include "../third_party/sqlite3.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define SDN_TTL_S (24 * 3600)
#define MAX_SUBJECTS_PER_SOURCE 20000

/* ---------------------------------------------------------------- strings */

typedef struct { char **v; int n, cap; } strv;
static void sv_push(strv *s, const char *x) {
  if (s->n == s->cap) {
    int nc = s->cap ? s->cap * 2 : 8;
    char **nv = realloc(s->v, sizeof *nv * (size_t)nc);
    if (!nv) return;
    s->v = nv; s->cap = nc;
  }
  s->v[s->n++] = strdup(x);
}
static void sv_free(strv *s) {
  for (int i = 0; i < s->n; i++) free(s->v[i]);
  free(s->v); s->v = NULL; s->n = s->cap = 0;
}

/* Lower-case, punctuation to space, collapse whitespace, trim. ASCII is
 * folded; any UTF-8 byte (>= 0x80) is kept as a letter, so non-Latin names
 * still compare byte for byte. The three Japanese legal forms are blanked. */
static char *norm_name(const char *s) {
  if (!s) s = "";
  size_t n = strlen(s);
  char *t = malloc(n + 1), *o = malloc(n + 1);
  if (!t || !o) { free(t); free(o); return NULL; }
  memcpy(t, s, n + 1);
  static const char *JP[] = { "\xe6\xa0\xaa\xe5\xbc\x8f\xe4\xbc\x9a\xe7\xa4\xbe", /* 株式会社 */
                              "\xe6\x9c\x89\xe9\x99\x90\xe4\xbc\x9a\xe7\xa4\xbe", /* 有限会社 */
                              "\xe5\x90\x88\xe5\x90\x8c\xe4\xbc\x9a\xe7\xa4\xbe", /* 合同会社 */
                              NULL };
  for (int k = 0; JP[k]; k++)
    for (char *h = strstr(t, JP[k]); h; h = strstr(h, JP[k]))
      memset(h, ' ', strlen(JP[k]));
  size_t j = 0; int sp = 1;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)t[i];
    if (c >= 0x80 || isalnum(c)) { o[j++] = (char)tolower(c); sp = 0; }
    else if (!sp) { o[j++] = ' '; sp = 1; }
  }
  while (j && o[j - 1] == ' ') j--;
  o[j] = 0;
  free(t);
  return o;
}

static int in_set(const char *w, const char *const *set) {
  for (int i = 0; set[i]; i++) if (!strcmp(w, set[i])) return 1;
  return 0;
}

/* Legal-form words: they say what form a company takes, not which company. */
static const char *const LEGAL_FORMS[] = {
  "co", "company", "corp", "corporation", "inc", "incorporated", "ltd", "limited",
  "llc", "llp", "lp", "plc", "gmbh", "ag", "sa", "sarl", "srl", "spa", "bv", "nv",
  "oy", "ab", "as", "jsc", "pjsc", "ojsc", "cjsc", "ooo", "oao", "zao", "fze",
  "fzco", "fzc", "dmcc", "pte", "pty", "sdn", "bhd", "kk", "kabushiki", "kaisha",
  "yugen", "godo", "the", "mv", "mt", NULL };
/* Descriptive words: dropped to find candidates, but a name that only agrees
 * once they are gone ("X Holdings" vs "X Shipping") may be another entity. */
static const char *const DESCRIPTORS[] = {
  "group", "holding", "holdings", "international", "intl", "trading", "shipping",
  "shipmanagement", "management", "industries", "industry", "enterprises",
  "enterprise", "services", "global", "investment", "investments", NULL };

static void tokens_of(const char *s, strv *out) {
  char *n = norm_name(s);
  if (!n) return;
  char *save = NULL;
  for (char *w = strtok_r(n, " ", &save); w; w = strtok_r(NULL, " ", &save))
    sv_push(out, w);
  free(n);
}

static void legal_core(const char *s, strv *out) {
  strv t = {0};
  tokens_of(s, &t);
  for (int i = 0; i < t.n; i++) if (!in_set(t.v[i], LEGAL_FORMS)) sv_push(out, t.v[i]);
  if (!out->n) for (int i = 0; i < t.n; i++) sv_push(out, t.v[i]);
  sv_free(&t);
}

static int is_identifying(const char *w) {
  if (in_set(w, LEGAL_FORMS) || in_set(w, DESCRIPTORS)) return 0;
  if (strlen(w) > 1) return 1;
  return (unsigned char)w[0] >= 0x80;        /* one non-ASCII char is a word */
}

static void core_tokens(const char *s, strv *out) {
  strv t = {0};
  tokens_of(s, &t);
  for (int i = 0; i < t.n; i++) if (is_identifying(t.v[i])) sv_push(out, t.v[i]);
  if (!out->n) for (int i = 0; i < t.n; i++) sv_push(out, t.v[i]);
  sv_free(&t);
}

static int cmp_str(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

/* Sorted, space-joined. Caller frees. */
static char *sorted_join(strv *t) {
  if (t->n) qsort(t->v, (size_t)t->n, sizeof *t->v, cmp_str);
  size_t L = 1;
  for (int i = 0; i < t->n; i++) L += strlen(t->v[i]) + 1;
  char *o = malloc(L);
  if (!o) return NULL;
  o[0] = 0;
  size_t p = 0;
  for (int i = 0; i < t->n; i++) {
    size_t wl = strlen(t->v[i]);
    if (i) o[p++] = ' ';
    memcpy(o + p, t->v[i], wl); p += wl;
  }
  o[p] = 0;
  return o;
}

static int levenshtein(const char *a, const char *b) {
  size_t la = strlen(a), lb = strlen(b);
  if (!la) return (int)lb;
  if (!lb) return (int)la;
  int *prev = malloc(sizeof(int) * (lb + 1)), *cur = malloc(sizeof(int) * (lb + 1));
  if (!prev || !cur) { free(prev); free(cur); return (int)(la > lb ? la : lb); }
  for (size_t j = 0; j <= lb; j++) prev[j] = (int)j;
  for (size_t i = 1; i <= la; i++) {
    cur[0] = (int)i;
    for (size_t j = 1; j <= lb; j++) {
      int d = prev[j] + 1, ins = cur[j - 1] + 1;
      int sub = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
      cur[j] = d < ins ? (d < sub ? d : sub) : (ins < sub ? ins : sub);
    }
    int *t = prev; prev = cur; cur = t;
  }
  int r = prev[lb];
  free(prev); free(cur);
  return r;
}

#define CORE_MATCH_SCORE 0.93
#define WEAK_CORE_CAP    0.85

static int is_weak_core(const strv *t) { return t->n == 1 && strlen(t->v[0]) <= 4; }

double sanctions_name_score(const char *a, const char *b) {
  strv la = {0}, lb = {0};
  legal_core(a, &la); legal_core(b, &lb);
  if (!la.n || !lb.n) { sv_free(&la); sv_free(&lb); return 0; }
  char *ja = sorted_join(&la), *jb = sorted_join(&lb);
  int same = ja && jb && !strcmp(ja, jb);
  free(ja); free(jb); sv_free(&la); sv_free(&lb);
  if (same) return 1;
  strv ta = {0}, tb = {0};
  core_tokens(a, &ta); core_tokens(b, &tb);
  int weak = is_weak_core(&ta) || is_weak_core(&tb);
  /* Distinct-word sets before sorting changes nothing about membership. */
  int common = 0, ua = 0, ub = 0;
  for (int i = 0; i < ta.n; i++) {
    int dup = 0; for (int k = 0; k < i; k++) if (!strcmp(ta.v[k], ta.v[i])) dup = 1;
    if (dup) continue;
    ua++;
    for (int j = 0; j < tb.n; j++) if (!strcmp(ta.v[i], tb.v[j])) { common++; break; }
  }
  for (int i = 0; i < tb.n; i++) {
    int dup = 0; for (int k = 0; k < i; k++) if (!strcmp(tb.v[k], tb.v[i])) dup = 1;
    if (!dup) ub++;
  }
  char *sa = sorted_join(&ta), *sb = sorted_join(&tb);
  sv_free(&ta); sv_free(&tb);
  if (!sa || !sb) { free(sa); free(sb); return 0; }
  if (!strcmp(sa, sb)) { free(sa); free(sb); return weak ? WEAK_CORE_CAP : CORE_MATCH_SCORE; }
  size_t mx = strlen(sa) > strlen(sb) ? strlen(sa) : strlen(sb);
  double lev = mx ? 1.0 - (double)levenshtein(sa, sb) / (double)mx : 0;
  free(sa); free(sb);
  double dice = (ua + ub) ? (2.0 * common) / (ua + ub) : 0;
  double s = lev > dice * 0.97 ? lev : dice * 0.97;
  if (s > CORE_MATCH_SCORE - 0.01) s = CORE_MATCH_SCORE - 0.01;
  if (weak && s > WEAK_CORE_CAP) s = WEAK_CORE_CAP;
  if (s < 0) s = 0;
  return round(s * 1000) / 1000;
}

const char *sanctions_confidence(const char *how, double score, const char *schema) {
  if (how && (!strcmp(how, "imo") || !strcmp(how, "mmsi"))) return "identifier";
  if (schema && !strcmp(schema, "Vessel")) return "possible";
  return score >= 1 ? "exact" : score >= CORE_MATCH_SCORE ? "strong" : "possible";
}

/* ------------------------------------------------------------- the index */

typedef struct {
  char *id, *schema, *name, *sanctions, *first_seen, *last_seen;
  strv aliases, countries, identifiers, programs;
  strv norms;                  /* norm_name of name + aliases */
} sdn_entry;

/* string -> list of entry indices, chained hash. */
typedef struct hnode { char *key; int *ix; int n, cap; struct hnode *next; } hnode;
typedef struct { hnode **b; size_t nb; } hmap;

static size_t h_str(const char *s) {
  size_t h = 1469598103934665603ULL;
  for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
  return h;
}
static void hm_init(hmap *m, size_t nb) { m->nb = nb; m->b = calloc(nb, sizeof *m->b); }
static hnode *hm_get(const hmap *m, const char *k) {
  if (!m->b) return NULL;
  for (hnode *n = m->b[h_str(k) % m->nb]; n; n = n->next) if (!strcmp(n->key, k)) return n;
  return NULL;
}
static void hm_add(hmap *m, const char *k, int e) {
  if (!m->b) return;
  size_t h = h_str(k) % m->nb;
  hnode *n = m->b[h];
  for (; n; n = n->next) if (!strcmp(n->key, k)) break;
  if (!n) {
    n = calloc(1, sizeof *n);
    if (!n) return;
    n->key = strdup(k); n->next = m->b[h]; m->b[h] = n;
  }
  if (n->n && n->ix[n->n - 1] == e) return;       /* same entry, twice in a row */
  if (n->n == n->cap) {
    int nc = n->cap ? n->cap * 2 : 4;
    int *nv = realloc(n->ix, sizeof *nv * (size_t)nc);
    if (!nv) return;
    n->ix = nv; n->cap = nc;
  }
  n->ix[n->n++] = e;
}
static void hm_free(hmap *m) {
  for (size_t i = 0; m->b && i < m->nb; i++)
    for (hnode *n = m->b[i], *nx; n; n = nx) { nx = n->next; free(n->key); free(n->ix); free(n); }
  free(m->b); m->b = NULL;
}

typedef struct sdn_list {
  sdn_entry *e; int n;
  hmap by_norm, by_token, by_imo, by_mmsi;
  time_t fetched;
  int refs, retired;
} sdn_list;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   /* list pointer */
static pthread_mutex_t g_load = PTHREAD_MUTEX_INITIALIZER; /* single flight */
static sdn_list *g_list;
/* The list URL; a test points it at an address the client refuses. */
static const char *g_sdn_url = SANCTIONS_SDN_URL;

static void list_free(sdn_list *L) {
  if (!L) return;
  for (int i = 0; i < L->n; i++) {
    sdn_entry *e = &L->e[i];
    free(e->id); free(e->schema); free(e->name); free(e->sanctions);
    free(e->first_seen); free(e->last_seen);
    sv_free(&e->aliases); sv_free(&e->countries); sv_free(&e->identifiers);
    sv_free(&e->programs); sv_free(&e->norms);
  }
  free(L->e);
  hm_free(&L->by_norm); hm_free(&L->by_token); hm_free(&L->by_imo); hm_free(&L->by_mmsi);
  free(L);
}

/* RFC-4180-ish: quoted fields with embedded commas, newlines and "" escapes.
 * Calls `row(fields, n, ud)` per record. */
void sanctions_csv_each(const char *t, void (*row)(char **, int, void *), void *ud) {
  size_t cap = 4096, fl = 0;
  char *field = malloc(cap);
  char *fields[64]; int nf = 0;
  int inq = 0;
  if (!field) return;
  for (const char *p = t;; p++) {
    char c = *p;
    if (inq && c) {
      if (c == '"') { if (p[1] == '"') { c = '"'; p++; } else { inq = 0; continue; } }
    } else if (c == '"') { inq = 1; continue; }
    else if (c == ',' || c == '\n' || !c) {
      field[fl] = 0;
      if (nf < 64) fields[nf++] = strdup(field);
      fl = 0;
      if (c == '\n' || !c) {
        if (!(nf == 1 && !fields[0][0])) row(fields, nf, ud);
        for (int i = 0; i < nf; i++) free(fields[i]);
        nf = 0;
      }
      if (!c) break;
      continue;
    } else if (c == '\r') continue;
    if (fl + 2 >= cap) {
      cap *= 2;
      char *nfld = realloc(field, cap);
      if (!nfld) break;
      field = nfld;
    }
    field[fl++] = c;
  }
  for (int i = 0; i < nf; i++) free(fields[i]);
  free(field);
}

typedef struct {
  sdn_list *L; int cap, header_seen;
  int c_id, c_schema, c_name, c_aliases, c_countries, c_ident, c_programs,
      c_sanctions, c_first, c_last;
} build_ctx;

static void split_semi(const char *s, strv *out) {
  if (!s) return;
  char *t = strdup(s), *save = NULL;
  if (!t) return;
  for (char *w = strtok_r(t, ";", &save); w; w = strtok_r(NULL, ";", &save)) {
    while (*w == ' ') w++;
    size_t L = strlen(w);
    while (L && w[L - 1] == ' ') w[--L] = 0;
    if (*w) sv_push(out, w);
  }
  free(t);
}

static int all_digits(const char *s, size_t n) {
  if (strlen(s) != n) return 0;
  for (size_t i = 0; i < n; i++) if (!isdigit((unsigned char)s[i])) return 0;
  return 1;
}

static void build_row(char **f, int nf, void *ud) {
  build_ctx *b = ud;
  if (!b->header_seen) {
    b->header_seen = 1;
    b->c_id = b->c_schema = b->c_name = b->c_aliases = b->c_countries = b->c_ident =
      b->c_programs = b->c_sanctions = b->c_first = b->c_last = -1;
    for (int i = 0; i < nf; i++) {
      const char *h = f[i];
      if (!strcmp(h, "id")) b->c_id = i;
      else if (!strcmp(h, "schema")) b->c_schema = i;
      else if (!strcmp(h, "name")) b->c_name = i;
      else if (!strcmp(h, "aliases")) b->c_aliases = i;
      else if (!strcmp(h, "countries")) b->c_countries = i;
      else if (!strcmp(h, "identifiers")) b->c_ident = i;
      else if (!strcmp(h, "program_ids")) b->c_programs = i;
      else if (!strcmp(h, "sanctions")) b->c_sanctions = i;
      else if (!strcmp(h, "first_seen")) b->c_first = i;
      else if (!strcmp(h, "last_seen")) b->c_last = i;
    }
    return;
  }
  if (b->c_name < 0 || b->c_name >= nf || !f[b->c_name][0]) return;
#define F(c) ((c) >= 0 && (c) < nf ? f[c] : "")
  const char *schema = *F(b->c_schema) ? F(b->c_schema) : "LegalEntity";
  /* Wallets and securities are not names to screen (OSIRIS skips them). */
  if (!strcmp(schema, "CryptoWallet") || !strcmp(schema, "Security")) return;
  sdn_list *L = b->L;
  if (L->n == b->cap) {
    int nc = b->cap ? b->cap * 2 : 32768;
    sdn_entry *ne = realloc(L->e, sizeof *ne * (size_t)nc);
    if (!ne) return;
    L->e = ne; b->cap = nc;
  }
  int ix = L->n++;
  sdn_entry *e = &L->e[ix];
  memset(e, 0, sizeof *e);
  e->id = strdup(F(b->c_id)); e->schema = strdup(schema); e->name = strdup(F(b->c_name));
  e->sanctions = strdup(F(b->c_sanctions));
  e->first_seen = strdup(F(b->c_first)); e->last_seen = strdup(F(b->c_last));
  split_semi(F(b->c_aliases), &e->aliases);
  split_semi(F(b->c_countries), &e->countries);
  split_semi(F(b->c_ident), &e->identifiers);
  split_semi(F(b->c_programs), &e->programs);
#undef F
  for (int k = -1; k < e->aliases.n; k++) {
    const char *nm = k < 0 ? e->name : e->aliases.v[k];
    char *n = norm_name(nm);
    if (n && *n) { hm_add(&L->by_norm, n, ix); sv_push(&e->norms, n); }
    free(n);
    strv ct = {0};
    core_tokens(nm, &ct);
    for (int t = 0; t < ct.n; t++) if (strlen(ct.v[t]) >= 2) hm_add(&L->by_token, ct.v[t], ix);
    sv_free(&ct);
  }
  for (int k = 0; k < e->identifiers.n; k++) {
    const char *id = e->identifiers.v[k];
    if (!strncasecmp(id, "IMO", 3)) {
      const char *d = id + 3; while (*d == ' ') d++;
      if (all_digits(d, 7)) hm_add(&L->by_imo, d, ix);
    } else if (!strcmp(e->schema, "Vessel") && all_digits(id, 9)) {
      hm_add(&L->by_mmsi, id, ix);
    }
  }
}

int sanctions_index_set_csv(const char *csv) {
  if (!csv) return -1;
  sdn_list *L = calloc(1, sizeof *L);
  if (!L) return -1;
  hm_init(&L->by_norm, 65536); hm_init(&L->by_token, 65536);
  hm_init(&L->by_imo, 4096); hm_init(&L->by_mmsi, 4096);
  build_ctx b = { .L = L };
  sanctions_csv_each(csv, build_row, &b);
  if (!b.header_seen || b.c_name < 0 || L->n == 0) { list_free(L); return -1; }
  L->fetched = time(NULL);
  pthread_mutex_lock(&g_mu);
  if (g_list) { if (g_list->refs == 0) list_free(g_list); else g_list->retired = 1; }
  g_list = L;
  int n = L->n;
  pthread_mutex_unlock(&g_mu);
  return n;
}

int sanctions_index_size(void) {
  pthread_mutex_lock(&g_mu);
  int n = g_list ? g_list->n : 0;
  pthread_mutex_unlock(&g_mu);
  return n;
}

static sdn_list *list_take(void) {
  pthread_mutex_lock(&g_mu);
  sdn_list *L = g_list;
  if (L) L->refs++;
  pthread_mutex_unlock(&g_mu);
  return L;
}
static void list_give(sdn_list *L) {
  if (!L) return;
  pthread_mutex_lock(&g_mu);
  L->refs--;
  if (L->retired && L->refs == 0) list_free(L);
  pthread_mutex_unlock(&g_mu);
}

/* The list, downloading it when absent or older than a day. One download at
 * a time; a failed refresh keeps the last good list. */
static sdn_list *list_load(void) {
  sdn_list *L = list_take();
  if (L && time(NULL) - L->fetched < SDN_TTL_S) return L;
  list_give(L);
  pthread_mutex_lock(&g_load);
  L = list_take();
  if (!L || time(NULL) - L->fetched >= SDN_TTL_S) {
    list_give(L);
    http_client *h = http_client_new();
    http_response r = {0};
    const char *hdr[] = { "Accept: text/csv", NULL };
    if (h && http_request(h, "GET", g_sdn_url, hdr, NULL, 0, 120000, 1, &r) == 0
        && r.status == 200 && r.body) {
      int n = sanctions_index_set_csv(r.body);
      fprintf(stderr, "[sanctions] OpenSanctions us_ofac_sdn: %d entries indexed\n", n);
    } else {
      fprintf(stderr, "[sanctions] OpenSanctions us_ofac_sdn fetch failed (status %ld)\n",
              r.status);
    }
    http_response_free(&r);
    if (h) http_client_free(h);
    L = list_take();
  }
  pthread_mutex_unlock(&g_load);
  return L;
}

/* --------------------------------------------------------------- matching */

typedef struct { int e; double score; char *matched; const char *how; } hit;
typedef struct { hit *v; int n, cap; } hits;

static void hits_add(hits *H, const sdn_list *L, const char *schema_filter,
                     const char *const *schemas, int e, double score,
                     const char *matched, const char *how) {
  const char *sc = L->e[e].schema;
  if (schema_filter && strcmp(sc, schema_filter)) return;
  if (schemas) { int ok = 0; for (int i = 0; schemas[i]; i++) if (!strcmp(sc, schemas[i])) ok = 1; if (!ok) return; }
  for (int i = 0; i < H->n; i++) if (H->v[i].e == e) {
    if (H->v[i].score < score) {
      H->v[i].score = score; free(H->v[i].matched);
      H->v[i].matched = strdup(matched); H->v[i].how = how;
    }
    return;
  }
  if (H->n == H->cap) {
    int nc = H->cap ? H->cap * 2 : 32;
    hit *nv = realloc(H->v, sizeof *nv * (size_t)nc);
    if (!nv) return;
    H->v = nv; H->cap = nc;
  }
  H->v[H->n++] = (hit){ e, score, strdup(matched), how };
}
static void hits_free(hits *H) {
  for (int i = 0; i < H->n; i++) free(H->v[i].matched);
  free(H->v); H->v = NULL; H->n = H->cap = 0;
}

static double best_score(const char *q, const sdn_entry *e, const char **matched) {
  double best = sanctions_name_score(q, e->name);
  *matched = e->name;
  for (int k = 0; best < 1 && k < e->aliases.n; k++) {
    double s = sanctions_name_score(q, e->aliases.v[k]);
    if (s > best) { best = s; *matched = e->aliases.v[k]; }
  }
  return best;
}

/* Every entry sharing an identifying word with the query (no cap: the
 * fuzzy pass reads all of them). */
static void fuzzy_pass(hits *H, const sdn_list *L, const char *q, double min_score,
                       const char *schema, const char *const *schemas, const char *how) {
  strv ct = {0};
  core_tokens(q, &ct);
  unsigned char *seen = calloc((size_t)L->n + 1, 1);
  for (int t = 0; seen && t < ct.n; t++) {
    if (strlen(ct.v[t]) < 2) continue;
    hnode *n = hm_get(&L->by_token, ct.v[t]);
    for (int i = 0; n && i < n->n; i++) {
      int e = n->ix[i];
      if (seen[e]) continue;
      seen[e] = 1;
      const char *m = NULL;
      double s = best_score(q, &L->e[e], &m);
      if (s >= min_score) hits_add(H, L, schema, schemas, e, s, m, how);
    }
  }
  free(seen);
  sv_free(&ct);
}

static cJSON *strv_json(const strv *s, int max) {
  cJSON *a = cJSON_CreateArray();
  for (int i = 0; i < s->n && (max <= 0 || i < max); i++)
    cJSON_AddItemToArray(a, cJSON_CreateString(s->v[i]));
  return a;
}

static cJSON *sdn_json(const sdn_entry *e, int full) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "id", e->id);
  cJSON_AddStringToObject(o, "name", e->name);
  cJSON_AddStringToObject(o, "type", e->schema);
  cJSON_AddItemToObject(o, "programs", strv_json(&e->programs, 0));
  if (full) {
    cJSON_AddItemToObject(o, "countries", strv_json(&e->countries, 0));
    cJSON_AddItemToObject(o, "aliases", strv_json(&e->aliases, 0));
    cJSON_AddItemToObject(o, "identifiers", strv_json(&e->identifiers, 0));
    cJSON_AddStringToObject(o, "sanctions", e->sanctions);
    if (*e->first_seen) cJSON_AddStringToObject(o, "first_seen", e->first_seen);
    if (*e->last_seen) cJSON_AddStringToObject(o, "last_seen", e->last_seen);
  }
  if (*e->id) {
    char url[256];
    snprintf(url, sizeof url, "https://www.opensanctions.org/entities/%s/", e->id);
    cJSON_AddStringToObject(o, "url", url);
  }
  return o;
}

static int hit_cmp(const void *a, const void *b) {
  const hit *x = a, *y = b;
  return (y->score > x->score) - (y->score < x->score);
}

static cJSON *list_meta(const sdn_list *L) {
  cJSON *m = cJSON_CreateObject();
  cJSON_AddNumberToObject(m, "entries", L->n);
  char ts[32]; struct tm tm;
  gmtime_r(&L->fetched, &tm);
  strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tm);
  cJSON_AddStringToObject(m, "loaded_at", ts);
  cJSON_AddStringToObject(m, "url", SANCTIONS_SDN_URL);
  return m;
}

static const char *const SCHEMAS[] = { "Person", "Organization", "Company", "Vessel",
                                       "Airplane", "LegalEntity", NULL };

cJSON *sanctions_search(const char *q_in, const char *schema, int limit,
                        int *status, const char **err) {
  *status = 200; *err = NULL;
  if (schema && *schema && !in_set(schema, SCHEMAS)) {
    *status = 400;
    *err = "Invalid schema. Allowed: Person, Organization, Company, Vessel, Airplane, LegalEntity";
    return NULL;
  }
  if (schema && !*schema) schema = NULL;
  char q[512];
  snprintf(q, sizeof q, "%s", q_in ? q_in : "");
  char *s = q; while (*s == ' ') s++;
  size_t ql = strlen(s); while (ql && s[ql - 1] == ' ') s[--ql] = 0;
  if (ql < 3) { *status = 400; *err = "Query must be at least 3 characters"; return NULL; }
  if (limit <= 0) limit = 25;
  if (limit > 100) limit = 100;
  sdn_list *L = list_load();
  if (!L) {
    *status = 502;
    *err = "not screened: the OpenSanctions OFAC SDN list could not be fetched "
           "(this is not a clear result)";
    return NULL;
  }
  hits H = {0};
  /* IMO: "IMO 1234567" or seven digits. MMSI: nine digits. */
  const char *d = s;
  if (!strncasecmp(d, "imo", 3)) { d += 3; while (*d == ' ') d++; }
  if (all_digits(d, 7)) {
    hnode *n = hm_get(&L->by_imo, d);
    char m[16]; snprintf(m, sizeof m, "IMO%s", d);
    for (int i = 0; n && i < n->n; i++) hits_add(&H, L, schema, NULL, n->ix[i], 1, m, "imo");
  }
  if (all_digits(s, 9)) {
    hnode *n = hm_get(&L->by_mmsi, s);
    for (int i = 0; n && i < n->n; i++) hits_add(&H, L, schema, NULL, n->ix[i], 1, s, "mmsi");
  }
  char *nq = norm_name(s);
  hnode *ex = nq ? hm_get(&L->by_norm, nq) : NULL;
  for (int i = 0; ex && i < ex->n; i++) hits_add(&H, L, schema, NULL, ex->ix[i], 1, s, "exact");
  fuzzy_pass(&H, L, s, 0.75, schema, NULL, "fuzzy");
  /* Substring probe (OSIRIS's SANCTIONS tab): kept at its REAL score and
   * labelled by confidence — never lifted to the threshold. */
  if (nq && strlen(nq) >= 4) {
    for (int e = 0; e < L->n; e++) {
      const sdn_entry *en = &L->e[e];
      int any = 0;
      for (int k = 0; k < en->norms.n && !any; k++) any = strstr(en->norms.v[k], nq) != NULL;
      if (!any) continue;
      const char *m = NULL;
      double sc = best_score(s, en, &m);
      hits_add(&H, L, schema, NULL, e, sc, m, "substring");
    }
  }
  free(nq);
  if (H.n) qsort(H.v, (size_t)H.n, sizeof *H.v, hit_cmp);
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "query", s);
  if (schema) cJSON_AddStringToObject(out, "schema", schema);
  else cJSON_AddNullToObject(out, "schema");
  cJSON_AddBoolToObject(out, "screened", 1);
  cJSON_AddNumberToObject(out, "total", H.n);
  int ret = H.n < limit ? H.n : limit;
  cJSON_AddNumberToObject(out, "returned", ret);
  cJSON *arr = cJSON_AddArrayToObject(out, "matches");
  for (int i = 0; i < ret; i++) {
    const hit *h = &H.v[i];
    const sdn_entry *e = &L->e[h->e];
    const char *conf = sanctions_confidence(h->how, h->score, e->schema);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemToObject(o, "sdn", sdn_json(e, 1));
    cJSON_AddNumberToObject(o, "score", h->score);
    cJSON_AddStringToObject(o, "matched", h->matched);
    cJSON_AddStringToObject(o, "how", h->how);
    cJSON_AddStringToObject(o, "confidence", conf);
    cJSON_AddBoolToObject(o, "review", strcmp(conf, "identifier") != 0);
    cJSON_AddItemToArray(arr, o);
  }
  cJSON_AddStringToObject(out, "note", SANCTIONS_NOTE);
  cJSON_AddStringToObject(out, "source", SANCTIONS_ATTRIBUTION);
  cJSON_AddItemToObject(out, "list", list_meta(L));
  hits_free(&H);
  list_give(L);
  return out;
}

/* ------------------------------------------------------------ cross-check */

static const char *const VESSEL_SCHEMAS[] = { "Vessel", NULL };
static const char *const ENTITY_SCHEMAS[] = { "Organization", "Company", "LegalEntity",
                                              "Person", NULL };

/* Placeholder names some collectors use when the upstream gave none. */
static int placeholder_name(const char *n) {
  if (!n || !*n) return 1;
  if (!strncasecmp(n, "unknown", 7) || !strcasecmp(n, "n/a") || !strcasecmp(n, "na")) return 1;
  int dash = 1; for (const char *p = n; *p; p++) if (*p != '-') dash = 0;
  return dash;
}

static int digits_only(const char *s, char *out, size_t cap) {
  size_t j = 0;
  for (; s && *s && j + 1 < cap; s++) if (isdigit((unsigned char)*s)) out[j++] = *s;
  out[j] = 0;
  return (int)j;
}

typedef struct { cJSON *matches; cJSON *by; double min; } xc_acc;

static void xc_screen(xc_acc *A, const sdn_list *L, const char *source,
                      const char *name, const char *imo, const char *mmsi,
                      const char *const *schemas) {
  hits H = {0};
  char d[32];
  if (imo && digits_only(imo, d, sizeof d) == 7 && strcmp(d, "0000000")) {
    hnode *n = hm_get(&L->by_imo, d);
    for (int i = 0; n && i < n->n; i++) hits_add(&H, L, NULL, schemas, n->ix[i], 1, d, "imo");
  }
  if (mmsi && digits_only(mmsi, d, sizeof d) == 9) {
    hnode *n = hm_get(&L->by_mmsi, d);
    for (int i = 0; n && i < n->n; i++) hits_add(&H, L, NULL, schemas, n->ix[i], 1, d, "mmsi");
  }
  if (name && *name) {
    char *nn = norm_name(name);
    if (nn && strlen(nn) >= 3) fuzzy_pass(&H, L, name, A->min, NULL, schemas, "name");
    free(nn);
  }
  for (int i = 0; i < H.n; i++) {
    const hit *h = &H.v[i];
    const sdn_entry *e = &L->e[h->e];
    const char *conf = sanctions_confidence(h->how, h->score, e->schema);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "source", source);
    char subj[256];
    if (name && *name) snprintf(subj, sizeof subj, "%s", name);
    else if (imo && *imo) snprintf(subj, sizeof subj, "IMO %s", imo);
    else snprintf(subj, sizeof subj, "MMSI %s", mmsi ? mmsi : "");
    cJSON_AddStringToObject(o, "subject", subj);
    if ((imo && *imo) || (mmsi && *mmsi)) {
      cJSON *ids = cJSON_AddObjectToObject(o, "subject_ids");
      if (imo && *imo) cJSON_AddStringToObject(ids, "imo", imo);
      if (mmsi && *mmsi) cJSON_AddStringToObject(ids, "mmsi", mmsi);
    }
    cJSON_AddItemToObject(o, "sdn", sdn_json(e, 0));
    cJSON_AddNumberToObject(o, "score", h->score);
    cJSON_AddStringToObject(o, "how", h->how);
    cJSON_AddStringToObject(o, "confidence", conf);
    cJSON_AddBoolToObject(o, "review", strcmp(conf, "identifier") != 0);
    cJSON_AddItemToArray(A->matches, o);
    cJSON *c = cJSON_GetObjectItem(A->by, conf);
    if (c) cJSON_SetNumberValue(c, c->valuedouble + 1);
  }
  hits_free(&H);
}

static int want(const char *csv, const char *k) {
  if (!csv || !*csv) return 1;
  size_t kl = strlen(k);
  for (const char *p = csv; (p = strstr(p, k)); p += kl)
    if ((p == csv || p[-1] == ',') && (p[kl] == 0 || p[kl] == ',')) return 1;
  return 0;
}

static int conf_rank(const char *c) {
  return !strcmp(c, "identifier") ? 0 : !strcmp(c, "exact") ? 1 : !strcmp(c, "strong") ? 2 : 3;
}
static int match_cmp(const void *a, const void *b) {
  const cJSON *x = *(cJSON *const *)a, *y = *(cJSON *const *)b;
  int rx = conf_rank(cJSON_GetObjectItem(x, "confidence")->valuestring);
  int ry = conf_rank(cJSON_GetObjectItem(y, "confidence")->valuestring);
  if (rx != ry) return rx - ry;
  double sx = cJSON_GetObjectItem(x, "score")->valuedouble;
  double sy = cJSON_GetObjectItem(y, "score")->valuedouble;
  return (sy > sx) - (sy < sx);
}

cJSON *sanctions_crosscheck(db_handle *db, const char *names_csv,
                            double min_score, const char *sources_csv,
                            int days, int *status, const char **err) {
  *status = 200; *err = NULL;
  if (!(min_score >= 0.75)) min_score = 0.92;
  if (min_score > 1) min_score = 1;
  if (days <= 0) days = 7;
  if (days > 90) days = 90;
  sdn_list *L = list_load();
  if (!L) {
    *status = 502;
    *err = "not screened: the OpenSanctions OFAC SDN list could not be fetched "
           "(this is not a clear result)";
    return NULL;
  }
  xc_acc A = { cJSON_CreateArray(), cJSON_CreateObject(), min_score };
  cJSON_AddNumberToObject(A.by, "identifier", 0);
  cJSON_AddNumberToObject(A.by, "exact", 0);
  cJSON_AddNumberToObject(A.by, "strong", 0);
  cJSON_AddNumberToObject(A.by, "possible", 0);
  cJSON *checked = cJSON_CreateObject(), *skipped = cJSON_CreateObject();
  cJSON *truncated = NULL;
  char since[32];
  {
    time_t t = time(NULL) - (time_t)days * 86400; struct tm tm; gmtime_r(&t, &tm);
    strftime(since, sizeof since, "%Y-%m-%dT%H:%M:%SZ", &tm);
  }

  if (want(sources_csv, "vessels")) {
    int nmem = 0;
    char *in = layertab_members_in("unified-ais-ships", &nmem);
    if (!in || !db || !db->h) { cJSON_AddStringToObject(skipped, "vessels", "no source on the unified-ais-ships layer"); }
    else {
      size_t L2 = strlen(in) + 1024;
      char *sql = malloc(L2);
      snprintf(sql, L2,
        "SELECT source_id,"
        " COALESCE(json_extract(properties,'$.vessel_name'), json_extract(properties,'$.name'),"
        "  json_extract(properties,'$.shipname'), json_extract(properties,'$.ShipName'),"
        "  json_extract(properties,'$.ship_name'), ''),"
        " COALESCE(json_extract(properties,'$.imo'), json_extract(properties,'$.IMO'),"
        "  json_extract(properties,'$.imo_number'), json_extract(properties,'$.imoNumber'), ''),"
        " COALESCE(json_extract(properties,'$.mmsi'), json_extract(properties,'$.MMSI'),"
        "  json_extract(properties,'$.UserID'), '')"
        " FROM intel_items WHERE source_id IN (%s) AND fetched_at >= ?", in);
      sqlite3_stmt *st = NULL;
      int n = 0, read = 0;
      if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, since, -1, SQLITE_TRANSIENT);
        /* subjects deduplicated on (mmsi, imo, name) */
        hmap seen; hm_init(&seen, 65536);
        while (sqlite3_step(st) == SQLITE_ROW) {
          read++;
          const char *nm = (const char *)sqlite3_column_text(st, 1);
          const char *imo = (const char *)sqlite3_column_text(st, 2);
          const char *mmsi = (const char *)sqlite3_column_text(st, 3);
          char *nn = norm_name(nm);
          const char *good = (nm && !placeholder_name(nm) && nn && strlen(nn) >= 4) ? nm : "";
          if (!*good && !(imo && *imo) && !(mmsi && *mmsi)) { free(nn); continue; }
          char key[512];
          snprintf(key, sizeof key, "%s|%s|%s", mmsi ? mmsi : "", imo ? imo : "", *good ? nn : "");
          free(nn);
          if (hm_get(&seen, key)) continue;
          if (n >= MAX_SUBJECTS_PER_SOURCE) { continue; }
          hm_add(&seen, key, 0);
          xc_screen(&A, L, "vessels", good, imo, mmsi, VESSEL_SCHEMAS);
          n++;
        }
        if (n >= MAX_SUBJECTS_PER_SOURCE) {
          truncated = truncated ? truncated : cJSON_CreateObject();
          cJSON_AddStringToObject(truncated, "vessels",
            "more distinct vessels than one cross-check screens; the first were screened");
        }
        hm_free(&seen);
        sqlite3_finalize(st);
      } else cJSON_AddStringToObject(skipped, "vessels", sqlite3_errmsg(db->h));
      cJSON *c = cJSON_AddObjectToObject(checked, "vessels");
      cJSON_AddNumberToObject(c, "rows_read", read);
      cJSON_AddNumberToObject(c, "subjects", n);
      cJSON_AddNumberToObject(c, "sources", nmem);
      free(sql);
    }
    free(in);
  }

  if (want(sources_csv, "edinet")) {
    sqlite3_stmt *st = NULL;
    int n = 0;
    if (db && db->h && sqlite3_prepare_v2(db->h,
        "SELECT DISTINCT author FROM intel_items WHERE source_id = 'edinet-filings'"
        " AND author IS NOT NULL AND author <> '' AND fetched_at >= ?",
        -1, &st, NULL) == SQLITE_OK) {
      sqlite3_bind_text(st, 1, since, -1, SQLITE_TRANSIENT);
      while (sqlite3_step(st) == SQLITE_ROW) {
        const char *nm = (const char *)sqlite3_column_text(st, 0);
        char *nn = norm_name(nm);
        int ok = nn && strlen(nn) >= 4;
        free(nn);
        if (!ok) continue;
        xc_screen(&A, L, "edinet-filings", nm, NULL, NULL, ENTITY_SCHEMAS);
        n++;
      }
      sqlite3_finalize(st);
      cJSON_AddNumberToObject(checked, "edinet-filings", n);
    } else cJSON_AddStringToObject(skipped, "edinet-filings", "not available");
  }

  if (names_csv && *names_csv && want(sources_csv, "names")) {
    char *t = strdup(names_csv), *save = NULL;
    int n = 0;
    for (char *w = strtok_r(t, ",", &save); w; w = strtok_r(NULL, ",", &save)) {
      while (*w == ' ') w++;
      size_t wl = strlen(w); while (wl && w[wl - 1] == ' ') w[--wl] = 0;
      char *nn = norm_name(w);
      int ok = nn && strlen(nn) >= 3;
      free(nn);
      if (!ok || n >= 200) continue;
      xc_screen(&A, L, "names", w, NULL, NULL, NULL);
      n++;
    }
    free(t);
    cJSON_AddNumberToObject(checked, "names", n);
  }

  int nm = cJSON_GetArraySize(A.matches);
  cJSON **arr = nm ? malloc(sizeof *arr * (size_t)nm) : NULL;
  for (int i = 0; arr && i < nm; i++) arr[i] = cJSON_DetachItemFromArray(A.matches, 0);
  if (arr) qsort(arr, (size_t)nm, sizeof *arr, match_cmp);
  for (int i = 0; arr && i < nm; i++) cJSON_AddItemToArray(A.matches, arr[i]);
  free(arr);

  cJSON *out = cJSON_CreateObject();
  cJSON_AddBoolToObject(out, "screened", 1);
  cJSON_AddItemToObject(out, "checked", checked);
  cJSON_AddItemToObject(out, "matches", A.matches);
  cJSON_AddItemToObject(out, "byConfidence", A.by);
  cJSON_AddItemToObject(out, "skipped", skipped);
  if (truncated) cJSON_AddItemToObject(out, "truncated", truncated);
  cJSON_AddNumberToObject(out, "minScore", min_score);
  cJSON_AddNumberToObject(out, "window_days", days);
  cJSON_AddStringToObject(out, "note", SANCTIONS_NOTE);
  cJSON_AddStringToObject(out, "attribution", SANCTIONS_ATTRIBUTION);
  cJSON_AddItemToObject(out, "list", list_meta(L));
  char ts[32]; time_t now = time(NULL); struct tm tm; gmtime_r(&now, &tm);
  strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tm);
  cJSON_AddStringToObject(out, "generated", ts);
  list_give(L);
  return out;
}
