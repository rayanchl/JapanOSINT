/* core/layer_country.c — see layer_country.h. */
#include "layer_country.h"
#include "countrygeo.h"
#include "../lib/jocore.h"        /* jo_iso_now */
#include "../third_party/sqlite3.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── decide ─────────────────────────────────────────────────────────────── */

typedef struct { char cc[4]; long long n; } acc_t;

static int acc_cmp(const void *a, const void *b) {
  const acc_t *x = a, *y = b;
  if (x->n != y->n) return x->n > y->n ? -1 : 1;
  return strcmp(x->cc, y->cc);           /* deterministic tie order */
}

void layer_country_decide(const lc_count *counts, int n, lc_scope *out) {
  memset(out, 0, sizeof *out);
  if (!counts || n <= 0) return;
  acc_t *a = calloc((size_t)n, sizeof *a);
  if (!a) return;
  int na = 0;
  long long total = 0, sea = 0;
  for (int i = 0; i < n; i++) {
    if (counts[i].n <= 0) continue;
    total += counts[i].n;
    if (!counts[i].cc[0]) { sea += counts[i].n; continue; }
    int k = 0;
    while (k < na && strcmp(a[k].cc, counts[i].cc) != 0) k++;
    if (k == na) { snprintf(a[na].cc, sizeof a[na].cc, "%s", counts[i].cc); na++; }
    a[k].n += counts[i].n;
  }
  out->total = total;
  if (total <= 0) { free(a); return; }
  qsort(a, (size_t)na, sizeof *a, acc_cmp);
  int reaching = 0;
  for (int k = 0; k < na; k++) {
    if ((double)a[k].n / (double)total < LC_MIN_SHARE) continue;
    reaching++;
    if (out->ncountries < LC_MAX_COUNTRIES) {
      snprintf(out->countries[out->ncountries], 4, "%s", a[k].cc);
      out->ncountries++;
    }
  }
  out->global = reaching >= LC_GLOBAL_MIN_COUNTRIES ||
                (double)sea / (double)total >= LC_GLOBAL_SEA_SHARE;
  free(a);
}

/* ── id prefix ──────────────────────────────────────────────────────────── */

/* Two-letter English words / registry abbreviations ids begin with. An id
 * "is-…", "no-…", "it-…" names a thing, not Iceland, Norway or Italy. */
static const char *PREFIX_STOP[] = {
  "am", "an", "as", "at", "be", "by", "do", "go", "id", "in", "is", "it",
  "me", "my", "no", "on", "or", "so", "to", "tv", "eu", "un", "ai", "ad",
  "ag", "ar", "bi", "ci", "co", "cv", "fm", "gi", "ip", "ma", "mo", "ms",
  "nu", "pe", "pr", "ps", "re", "sa", "sd", "sg", "sh", "sm", "st", "tc",
  "td", "tm", "tt", "ws", NULL
};

/* Batch / family prefixes that come before the jurisdiction token:
 * ^(jo|ap|vs|cs|hp|vsrc|csrc)[0-9]*[a-z]?$ (JO58_, JO29B_, hp3_ …). */
static int batch_token(const char *t, size_t n) {
  static const char *B[] = { "vsrc", "csrc", "jo", "ap", "vs", "cs", "hp", NULL };
  for (int i = 0; B[i]; i++) {
    size_t bl = strlen(B[i]);
    if (n < bl || strncmp(t, B[i], bl)) continue;
    size_t k = bl;
    while (k < n && t[k] >= '0' && t[k] <= '9') k++;
    if (k < n && k > bl && t[k] >= 'a' && t[k] <= 'z') k++;   /* JO29B */
    if (k == n) return 1;
  }
  return 0;
}

/* The jurisdiction token this registry's ids carry, read by the SAME
 * convention tools/batch_exclusions.py country_of() uses for its coverage
 * report: split on _ - . :, drop batch tokens, look at the first two tokens;
 * an ISO alpha-2 token (uk -> GB) or a token beginning "jp" (JPKEIZAI_,
 * JPBBS_, jp-ndl-) names the country. Stricter than that tool on purpose:
 * two-letter English words are never countries here, and an upper-case
 * alpha-3 first token (JPN_ESTAT_) is read too. */
const char *layer_country_id_prefix(const char *id) {
  if (!id || !id[0]) return NULL;
  char low[192];
  size_t L = strlen(id);
  if (L >= sizeof low) L = sizeof low - 1;
  for (size_t i = 0; i < L; i++) low[i] = (char)tolower((unsigned char)id[i]);
  low[L] = 0;
  /* alpha-3, upper case only, first token */
  if (L > 4 && id[3] == '_' && isupper((unsigned char)id[0]) &&
      isupper((unsigned char)id[1]) && isupper((unsigned char)id[2])) {
    char a3[4] = { id[0], id[1], id[2], 0 };
    const char *cc = countrygeo_from_a3(a3);
    if (cc) return cc;
  }
  const char *p = low;
  int seen = 0;
  while (*p && seen < 2) {
    while (*p && strchr("_-.:", *p)) p++;
    if (!*p) break;
    const char *e = p;
    while (*e && !strchr("_-.:", *e)) e++;
    size_t n = (size_t)(e - p);
    if (!seen && batch_token(p, n)) { p = e; continue; }
    seen++;
    if (n == 2) {
      char t[3] = { p[0], p[1], 0 };
      int stop = 0;
      for (int i = 0; PREFIX_STOP[i]; i++) if (!strcmp(PREFIX_STOP[i], t)) stop = 1;
      if (!stop) {
        if (!strcmp(t, "uk")) return countrygeo_canon("GB");
        char cc[3] = { (char)toupper((unsigned char)t[0]), (char)toupper((unsigned char)t[1]), 0 };
        const char *k = countrygeo_canon(cc);
        if (k) return k;
      }
    }
    if (n >= 2 && p[0] == 'j' && p[1] == 'p') return countrygeo_canon("JP");
    p = e;
  }
  return NULL;
}

/* ── refresh ────────────────────────────────────────────────────────────── */

/* cell -> country index memo (open addressing). value -2 = empty slot,
 * -1 = high seas, >=0 = index into a small cc string table. */
typedef struct { int64_t key; int v; } memo_slot;
typedef struct { memo_slot *s; size_t cap, n; } memo_t;

static int memo_grow(memo_t *m) {
  size_t nc = m->cap ? m->cap * 2 : 1 << 14;
  memo_slot *ns = malloc(nc * sizeof *ns);
  if (!ns) return -1;
  for (size_t i = 0; i < nc; i++) ns[i].v = -2;
  for (size_t i = 0; i < m->cap; i++) {
    if (m->s[i].v == -2) continue;
    size_t h = (size_t)((uint64_t)m->s[i].key * 0x9E3779B97F4A7C15ull) & (nc - 1);
    while (ns[h].v != -2) h = (h + 1) & (nc - 1);
    ns[h] = m->s[i];
  }
  free(m->s); m->s = ns; m->cap = nc;
  return 0;
}
static memo_slot *memo_find(memo_t *m, int64_t key) {
  if ((m->n + 1) * 2 > m->cap && memo_grow(m) != 0) return NULL;
  size_t h = (size_t)((uint64_t)key * 0x9E3779B97F4A7C15ull) & (m->cap - 1);
  while (m->s[h].v != -2 && m->s[h].key != key) h = (h + 1) & (m->cap - 1);
  return &m->s[h];
}

typedef struct { char *src; char *rt; const char *cc; long long n; } tally_t;

int layer_country_refresh(db_handle *db, long *cells, long *rows) {
  if (cells) *cells = 0;
  if (rows) *rows = 0;
  if (!db || !db->h) return -1;
  sqlite3_stmt *s = NULL;
  /* One pass; 0.01° cells (~1 km) — a record within ~1 km of a border may be
   * credited to the neighbour, the bounded error this cache trades for not
   * running a polygon test per row. The tally feeds the SHARED layer listing
   * (core/miscapi.c), so it counts the shared corpus only: 'legacy' rows no
   * workspace's search produced (core/intel_attr.h). A workspace's own rows
   * must not put a country on a layer another workspace sees. */
  if (sqlite3_prepare_v2(db->h,
        "SELECT source_id, COALESCE(record_type,''),"
        "       CAST(round(lat*100) AS INTEGER), CAST(round(lon*100) AS INTEGER),"
        "       COUNT(*)"
        "  FROM intel_items WHERE lat IS NOT NULL AND lon IS NOT NULL"
        "   AND tenant_id = 'legacy' AND NOT EXISTS (SELECT 1 FROM intel_item_tenant"
        "       iat WHERE iat.uid = intel_items.uid)"
        " GROUP BY 1,2,3,4", -1, &s, NULL) != SQLITE_OK) {
    fprintf(stderr, "[layer-country] tally query failed: %s\n", sqlite3_errmsg(db->h));
    return -1;
  }
  memo_t memo = {0};
  const char *ccs[512]; int ncc = 0;   /* index -> static cc string */
  tally_t *t = NULL; size_t nt = 0, ct = 0;
  long ncell = 0;
  int rc = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    const char *sid = (const char *)sqlite3_column_text(s, 0);
    const char *rt  = (const char *)sqlite3_column_text(s, 1);
    int64_t la = sqlite3_column_int64(s, 2), lo = sqlite3_column_int64(s, 3);
    long long n = sqlite3_column_int64(s, 4);
    if (!sid) continue;
    int64_t key = (la + 9100) * 100000 + (lo + 54000);
    memo_slot *ms = memo_find(&memo, key);
    if (!ms) { rc = -1; break; }
    if (ms->v == -2) {
      cg_hit h;
      int v = -1;
      if (countrygeo_at((double)la / 100.0, (double)lo / 100.0, &h) && h.cc) {
        int k = 0;
        while (k < ncc && ccs[k] != h.cc) k++;
        if (k == ncc && ncc < 512) ccs[ncc++] = h.cc;
        v = k < ncc ? k : -1;
      }
      ms->key = key; ms->v = v; memo.n++; ncell++;
    }
    const char *cc = ms->v >= 0 ? ccs[ms->v] : "";
    /* rows arrive grouped by (source, rt): merge with the tail run */
    size_t k = nt;
    for (size_t j = nt; j > 0; j--) {
      tally_t *q = &t[j - 1];
      if (strcmp(q->src, sid) || strcmp(q->rt, rt ? rt : "")) break;
      if (q->cc == cc) { k = j - 1; break; }
    }
    if (k < nt) { t[k].n += n; continue; }
    if (nt == ct) {
      size_t nc2 = ct ? ct * 2 : 1024;
      tally_t *nt2 = realloc(t, nc2 * sizeof *t);
      if (!nt2) { rc = -1; break; }
      t = nt2; ct = nc2;
    }
    t[nt].src = strdup(sid); t[nt].rt = strdup(rt ? rt : "");
    t[nt].cc = cc; t[nt].n = n;
    if (!t[nt].src || !t[nt].rt) { free(t[nt].src); free(t[nt].rt); rc = -1; break; }
    nt++;
  }
  sqlite3_finalize(s);
  free(memo.s);

  if (rc == 0) {
    char now[40]; jo_iso_now(now, sizeof now);
    sqlite3_exec(db->h, "BEGIN IMMEDIATE", NULL, NULL, NULL);
    if (sqlite3_exec(db->h, "DELETE FROM geo_country_tally", NULL, NULL, NULL) != SQLITE_OK)
      rc = -1;
    sqlite3_stmt *ins = NULL;
    if (rc == 0 && sqlite3_prepare_v2(db->h,
          "INSERT INTO geo_country_tally(source_id,record_type,cc,n,computed_at)"
          " VALUES(?1,?2,?3,?4,?5)"
          " ON CONFLICT(source_id,record_type,cc) DO UPDATE SET n=n+excluded.n",
          -1, &ins, NULL) != SQLITE_OK) rc = -1;
    for (size_t i = 0; rc == 0 && i < nt; i++) {
      sqlite3_bind_text(ins, 1, t[i].src, -1, SQLITE_STATIC);
      sqlite3_bind_text(ins, 2, t[i].rt, -1, SQLITE_STATIC);
      sqlite3_bind_text(ins, 3, t[i].cc, -1, SQLITE_STATIC);
      sqlite3_bind_int64(ins, 4, t[i].n);
      sqlite3_bind_text(ins, 5, now, -1, SQLITE_STATIC);
      if (sqlite3_step(ins) != SQLITE_DONE) rc = -1;
      sqlite3_reset(ins);
    }
    sqlite3_finalize(ins);
    sqlite3_exec(db->h, rc == 0 ? "COMMIT" : "ROLLBACK", NULL, NULL, NULL);
    if (rc != 0)
      fprintf(stderr, "[layer-country] write failed: %s\n", sqlite3_errmsg(db->h));
  }
  for (size_t i = 0; i < nt; i++) { free(t[i].src); free(t[i].rt); }
  free(t);
  if (rc == 0) {
    if (cells) *cells = ncell;
    if (rows) *rows = (long)nt;
  }
  return rc;
}
