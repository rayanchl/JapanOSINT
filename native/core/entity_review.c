/* core/entity_review.c — see entity_review.h. */
#include "entity_review.h"
#include "entitystore.h"
#include "intel_attr.h"   /* a member sees only the pairs whose entities it can */
#include "../lib/jpnorm.h"
#include "../third_party/sqlite3.h"
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char REVIEW_DDL[] =
  "CREATE TABLE IF NOT EXISTS entity_merge_review ("
  " entity_a      TEXT NOT NULL,"
  " entity_b      TEXT NOT NULL,"
  " type          TEXT,"
  " canonical_a   TEXT,"
  " canonical_b   TEXT,"
  " tenant_a      TEXT,"
  " tenant_b      TEXT,"
  " confidence    REAL,"
  " reason        TEXT,"
  " model         TEXT NOT NULL DEFAULT '',"
  " corroboration TEXT,"
  " status        TEXT NOT NULL DEFAULT 'pending'"
  "               CHECK(status IN ('pending','approved','rejected')),"
  " created_at    TEXT NOT NULL DEFAULT (datetime('now')),"
  " decided_at    TEXT,"
  " decided_by    TEXT,"
  " PRIMARY KEY (entity_a, entity_b));"
  "CREATE INDEX IF NOT EXISTS idx_emr_status"
  " ON entity_merge_review(status, created_at DESC);";

void entity_review_ensure(db_handle *db) {
  if (db && db->h) sqlite3_exec(db->h, REVIEW_DDL, NULL, NULL, NULL);
}

/* (a, b) in entity_merges' orientation: lexically smaller first */
static void order_pair(const char **a, const char **b) {
  if (strcmp(*a, *b) > 0) { const char *t = *a; *a = *b; *b = t; }
}

/* ── 法人番号 ──────────────────────────────────────────────────────────── */

/* The check digit of a 法人番号 (法人番号の指定等に関する省令 第2条): the
 * first digit is 9 − (Σ Pn·Qn mod 9) over the twelve base digits, Pn the n-th
 * digit counted from the RIGHT, Qn 1 for odd n and 2 for even n. A
 * thirteen-digit string that fails it is some other number (a JAN code, a
 * phone number with a prefix) and is not treated as a corporate number. */
static int corp_check_ok(const char d[13]) {
  int sum = 0;
  for (int n = 1; n <= 12; n++) {
    int p = d[13 - n] - '0';
    sum += p * ((n & 1) ? 1 : 2);
  }
  return (d[0] - '0') == 9 - (sum % 9);
}

int entity_corp_number(const char *value, char out[14]) {
  if (!value) return 0;
  char *f = jpnorm_fold_dup(value);          /* full-width digits → ASCII */
  if (!f) return 0;
  char d[14]; int n = 0, ok = 1;
  const char *p = f;
  if (*p == 't') p++;                        /* T + 13 digits: 登録番号 */
  for (; *p && ok; p++) {
    if (*p >= '0' && *p <= '9') { if (n < 13) d[n] = *p; n++; }
    else if (*p == '-' || *p == ' ') continue;
    else ok = 0;
  }
  free(f);
  if (!ok || n != 13 || !corp_check_ok(d)) return 0;
  memcpy(out, d, 13);
  out[13] = 0;
  return 1;
}

/* ── corroboration ─────────────────────────────────────────────────────── */

/* Exact identifiers. A url counts only with a path: a site's home page is
 * shared by everyone the site mentions. */
#define CORROB_TYPES "('email','phone','url','tax_id','identifier'," \
                     "'national_id','passport','license','ssn')"

static int url_specific(const char *norm) {
  const char *p = strstr(norm, "://");
  p = p ? p + 3 : norm;
  const char *slash = strchr(p, '/');
  if (!slash) return 0;
  return slash[1] != 0;
}

typedef struct { char *owner, *xid, *xtype, *xnorm; } att;

int entity_corroboration(db_handle *db, const char *a, const char *b,
                         char *why, size_t why_cap) {
  if (why && why_cap) snprintf(why, why_cap, "no shared identifier");
  if (!db || !a || !b || !strcmp(a, b)) return 0;
  sqlite3 *h = db->h;
  sqlite3_stmt *s;
  /* Every identifier read beside a or b: in an item where the owner is the
   * only entity of its type and the identifier the only one of its type. */
  if (sqlite3_prepare_v2(h,
      "SELECT DISTINCT ma.entity_id, x.entity_id, x.type, x.norm_key"
      " FROM entity_mentions ma"
      " JOIN entities eo ON eo.entity_id = ma.entity_id"
      " JOIN entity_mentions mx ON mx.item_uid = ma.item_uid"
      " JOIN entities x ON x.entity_id = mx.entity_id"
      " LEFT JOIN intel_items it ON it.uid = ma.item_uid"
      " WHERE ma.entity_id IN (?1, ?2)"
      "   AND x.type IN " CORROB_TYPES
      "   AND x.entity_id NOT IN (?1, ?2)"
      "   AND COALESCE(x.tenant_id,'') <> '" ES_BREACH_TENANT "'"
      /* never another workspace's private identifier, nor one read in
       * another workspace's own item (entity_review.h) */
      "   AND (x.tenant_id IS NULL OR x.tenant_id = eo.tenant_id)"
      "   AND (it.uid IS NULL OR it.tenant_id = 'legacy'"
      "        OR it.tenant_id = eo.tenant_id)"
      "   AND (SELECT COUNT(DISTINCT m2.entity_id) FROM entity_mentions m2"
      "        JOIN entities e2 ON e2.entity_id = m2.entity_id"
      "        WHERE m2.item_uid = ma.item_uid AND e2.type = eo.type) = 1"
      "   AND (SELECT COUNT(DISTINCT m3.entity_id) FROM entity_mentions m3"
      "        JOIN entities e3 ON e3.entity_id = m3.entity_id"
      "        WHERE m3.item_uid = ma.item_uid AND e3.type = x.type) = 1",
      -1, &s, NULL) != SQLITE_OK) {
    fprintf(stderr, "[entity-review] corroboration query: %s\n", sqlite3_errmsg(h));
    return 0;
  }
  sqlite3_bind_text(s, 1, a, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, b, -1, SQLITE_TRANSIENT);
  att *v = NULL; int n = 0, cap = 0, oom = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    if (n == cap) {
      int nc = cap ? cap * 2 : 16;
      att *nv = realloc(v, (size_t)nc * sizeof *v);
      if (!nv) { oom = 1; break; }
      v = nv; cap = nc;
    }
    const char *c[4];
    for (int k = 0; k < 4; k++) c[k] = (const char *)sqlite3_column_text(s, k);
    v[n].owner = strdup(c[0] ? c[0] : "");
    v[n].xid   = strdup(c[1] ? c[1] : "");
    v[n].xtype = strdup(c[2] ? c[2] : "");
    v[n].xnorm = strdup(c[3] ? c[3] : "");
    if (!v[n].owner || !v[n].xid || !v[n].xtype || !v[n].xnorm) {
      free(v[n].owner); free(v[n].xid); free(v[n].xtype); free(v[n].xnorm);
      oom = 1;
      break;
    }
    n++;
  }
  sqlite3_finalize(s);

  int verdict = 0;
  if (!oom) {
    /* 1. a shared identifier */
    for (int i = 0; i < n && verdict == 0; i++) {
      if (strcmp(v[i].owner, a)) continue;
      if (!strcmp(v[i].xtype, "url") && !url_specific(v[i].xnorm)) continue;
      for (int j = 0; j < n; j++)
        if (!strcmp(v[j].owner, b) && !strcmp(v[j].xid, v[i].xid)) {
          if (why && why_cap)
            snprintf(why, why_cap, "%s %s", v[i].xtype, v[i].xnorm);
          verdict = 1;
          break;
        }
    }
    /* 2. no shared one: for two companies, compare their 法人番号. Only when
     * each side carries exactly one — an entity with two numbers beside it is
     * already ambiguous, and ambiguity is a person's call. */
    if (verdict == 0) {
      char na[14] = "", nb[14] = "", t[14];
      int ca = 0, cb = 0, companies = 0;
      sqlite3_stmt *q;
      if (sqlite3_prepare_v2(h, "SELECT COUNT(*) FROM entities"
          " WHERE entity_id IN (?1,?2) AND type='company'", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, a, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 2, b, -1, SQLITE_TRANSIENT);
        companies = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0) == 2;
        sqlite3_finalize(q);
      }
      for (int i = 0; companies && i < n; i++) {
        if (!entity_corp_number(v[i].xnorm, t)) continue;
        int mine = !strcmp(v[i].owner, a);
        char *slot = mine ? na : nb;
        int *cnt = mine ? &ca : &cb;
        if (!*cnt || strcmp(slot, t)) { (*cnt)++; memcpy(slot, t, 14); }
      }
      if (companies && ca == 1 && cb == 1) {
        if (strcmp(na, nb)) {
          if (why && why_cap)
            snprintf(why, why_cap, "different 法人番号 %s and %s", na, nb);
          verdict = -1;
        } else {
          /* the same number under two identifier entities (tax_id vs
           * identifier, or a T-prefixed form): still the same number */
          if (why && why_cap) snprintf(why, why_cap, "法人番号 %s", na);
          verdict = 1;
        }
      }
    }
  } else {
    fprintf(stderr, "[entity-review] out of memory reading identifiers for "
                    "%s / %s; treated as uncorroborated\n", a, b);
  }
  for (int i = 0; i < n; i++) {
    free(v[i].owner); free(v[i].xid); free(v[i].xtype); free(v[i].xnorm);
  }
  free(v);
  return verdict;
}

/* ── the queue ─────────────────────────────────────────────────────────── */

static int entity_exists(sqlite3 *h, const char *id) {
  sqlite3_stmt *q; int yes = 0;
  if (sqlite3_prepare_v2(h, "SELECT 1 FROM entities WHERE entity_id=?1",
                         -1, &q, NULL) == SQLITE_OK) {
    sqlite3_bind_text(q, 1, id, -1, SQLITE_TRANSIENT);
    yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
  }
  return yes;
}

/* the visibility predicate for a tenant caller: ?9 the tenant, ?10 1 when a
 * tenant is given (0 = platform operator, every row).
 *
 * A SHARED side (tenant NULL) is visible only as its entity is: it still
 * exists and is not solely the extraction of another workspace's search
 * (INTEL_ATTR_ENTITY_MENTIONED, core/intel_attr.h). A pair whose shared
 * entity was folded away is hidden from a member (fail closed: its mentions
 * now belong to the survivor, which this row does not name). */
#define VISIBLE_SIDE(col_t, col_e)                                            \
  "((" col_t " = ?9) OR (" col_t " IS NULL AND EXISTS (SELECT 1 FROM entities" \
  " ve WHERE ve.entity_id = " col_e ") AND "                                  \
  INTEL_ATTR_ENTITY_MENTIONED(col_e, "?9") "))"
#define VISIBLE "(?10 = 0 OR (" VISIBLE_SIDE("tenant_a", "entity_a")         \
                " AND " VISIBLE_SIDE("tenant_b", "entity_b") "))"

/* The pair's status into `st` (16 bytes) if the caller may see it.
 * 1 found, 0 not found / not visible, -1 database error. */
static int review_status(sqlite3 *h, const char *a, const char *b,
                         const char *tenant, char st[16]) {
  sqlite3_stmt *q; int found = 0;
  st[0] = 0;
  if (sqlite3_prepare_v2(h, "SELECT status FROM entity_merge_review"
      " WHERE entity_a=?1 AND entity_b=?2 AND " VISIBLE,
      -1, &q, NULL) != SQLITE_OK) return -1;
  sqlite3_bind_text(q, 1, a, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 2, b, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 9, tenant ? tenant : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(q, 10, tenant ? 1 : 0);
  if (sqlite3_step(q) == SQLITE_ROW) {
    const char *c = (const char *)sqlite3_column_text(q, 0);
    snprintf(st, 16, "%s", c ? c : "");
    found = 1;
  }
  sqlite3_finalize(q);
  return found;
}

/* Insert the pair (snapshotting both entities) or, when it exists, update
 * its status/corroboration. decided_by NULL = still pending. */
static int review_put(sqlite3 *h, const char *a, const char *b,
                      double confidence, const char *reason, const char *model,
                      const char *corrob, const char *status,
                      const char *decided_by) {
  sqlite3_stmt *q;
  if (sqlite3_prepare_v2(h,
      "INSERT INTO entity_merge_review (entity_a,entity_b,type,canonical_a,"
      " canonical_b,tenant_a,tenant_b,confidence,reason,model,corroboration,"
      " status,decided_at,decided_by)"
      " SELECT ?1, ?2, ea.type, ea.canonical, eb.canonical, ea.tenant_id,"
      "  eb.tenant_id, ?3, ?4, COALESCE(?5,''), ?6, ?7,"
      "  CASE WHEN ?8 IS NULL THEN NULL ELSE datetime('now') END, ?8"
      " FROM entities ea, entities eb WHERE ea.entity_id=?1 AND eb.entity_id=?2"
      " ON CONFLICT(entity_a,entity_b) DO UPDATE SET"
      "  corroboration=excluded.corroboration, status=excluded.status,"
      "  decided_at=excluded.decided_at, decided_by=excluded.decided_by",
      -1, &q, NULL) != SQLITE_OK) return -1;
  sqlite3_bind_text(q, 1, a, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 2, b, -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(q, 3, confidence);
  if (reason) sqlite3_bind_text(q, 4, reason, -1, SQLITE_TRANSIENT);
  else        sqlite3_bind_null(q, 4);
  if (model) sqlite3_bind_text(q, 5, model, -1, SQLITE_TRANSIENT);
  else       sqlite3_bind_null(q, 5);
  sqlite3_bind_text(q, 6, corrob ? corrob : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 7, status, -1, SQLITE_TRANSIENT);
  if (decided_by) sqlite3_bind_text(q, 8, decided_by, -1, SQLITE_TRANSIENT);
  else            sqlite3_bind_null(q, 8);
  int rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
  sqlite3_finalize(q);
  return rc;
}

/* Close an existing row. An UPDATE, not review_put(): after a union the
 * loser's entity row is gone and review_put's SELECT finds nothing. */
static int review_set(sqlite3 *h, const char *a, const char *b,
                      const char *corrob, const char *status,
                      const char *decided_by) {
  sqlite3_stmt *q;
  if (sqlite3_prepare_v2(h, "UPDATE entity_merge_review SET corroboration=?3,"
      " status=?4, decided_at=datetime('now'), decided_by=?5"
      " WHERE entity_a=?1 AND entity_b=?2", -1, &q, NULL) != SQLITE_OK) return -1;
  sqlite3_bind_text(q, 1, a, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 2, b, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 3, corrob ? corrob : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 4, status, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 5, decided_by, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
  sqlite3_finalize(q);
  return rc;
}

entity_decision entity_merge_decide(db_handle *db, const char *a,
                                    const char *b, double confidence,
                                    const char *reason, const char *model) {
  if (!db || !a || !b || !strcmp(a, b)) return ENTITY_DECIDE_SKIPPED;
  sqlite3 *h = db->h;
  entity_review_ensure(db);
  order_pair(&a, &b);
  char st[16];
  int has_row = review_status(h, a, b, NULL, st);
  if (has_row < 0) return ENTITY_DECIDE_SKIPPED;
  if (has_row && strcmp(st, "pending")) return ENTITY_DECIDE_SKIPPED;
  if (!entity_exists(h, a) || !entity_exists(h, b)) return ENTITY_DECIDE_SKIPPED;

  char why[256];
  int c = entity_corroboration(db, a, b, why, sizeof why);
  if (c > 0) {
    /* queued first, approved only once the union has happened: a refused
     * union (cross-scope) leaves it for a person */
    if (review_put(h, a, b, confidence, reason, model, why, "pending", NULL) != 0)
      return ENTITY_DECIDE_SKIPPED;
    if (es_union_entities(db, a, b) != 1) return ENTITY_DECIDE_QUEUED;
    review_set(h, a, b, why, "approved", "auto:corroboration");
    return ENTITY_DECIDE_MERGED;
  }
  if (c < 0) {
    review_put(h, a, b, confidence, reason, model, why, "rejected",
               "auto:corp-number");
    return ENTITY_DECIDE_REJECTED;
  }
  if (review_put(h, a, b, confidence, reason, model, why, "pending", NULL) != 0)
    return ENTITY_DECIDE_SKIPPED;
  return ENTITY_DECIDE_QUEUED;
}

char *merge_review_list(db_handle *db, const char *status, const char *tenant,
                        int limit, int offset) {
  if (limit <= 0) limit = 50;
  /* One page is at most MERGE_REVIEW_LIMIT_MAX rows; the rest is reached with
   * offset, and meta says the asked limit was lowered (never a silent cut). */
  int limit_asked = limit;
  if (limit > MERGE_REVIEW_LIMIT_MAX) limit = MERGE_REVIEW_LIMIT_MAX;
  if (offset < 0) offset = 0;
  entity_review_ensure(db);
  sqlite3 *h = db->h;
  const char *where = " WHERE (?8 IS NULL OR status=?8) AND " VISIBLE;
  char sql[8192];
  cJSON *root = cJSON_CreateObject();
  if (!root) return NULL;
  cJSON *arr = cJSON_AddArrayToObject(root, "data");
  long long total = 0;
  int ok = 0;          /* both reads answered: a failed read is an error, never an empty queue */
  sqlite3_stmt *q;
  snprintf(sql, sizeof sql, "SELECT COUNT(*) FROM entity_merge_review%s", where);
  if (sqlite3_prepare_v2(h, sql, -1, &q, NULL) == SQLITE_OK) {
    if (status) sqlite3_bind_text(q, 8, status, -1, SQLITE_TRANSIENT);
    else        sqlite3_bind_null(q, 8);
    sqlite3_bind_text(q, 9, tenant ? tenant : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(q, 10, tenant ? 1 : 0);
    if (sqlite3_step(q) == SQLITE_ROW) { total = sqlite3_column_int64(q, 0); ok = 1; }
    sqlite3_finalize(q);
  }
  if (!ok) {
    fprintf(stderr, "[entity-review] list count: %s\n", sqlite3_errmsg(h));
    cJSON_Delete(root);
    return NULL;
  }
  ok = 0;
  snprintf(sql, sizeof sql,
    "SELECT entity_a,entity_b,type,canonical_a,canonical_b,confidence,reason,"
    " model,corroboration,status,created_at,decided_at,decided_by"
    " FROM entity_merge_review%s"
    " ORDER BY created_at DESC, entity_a, entity_b LIMIT ?11 OFFSET ?12", where);
  if (sqlite3_prepare_v2(h, sql, -1, &q, NULL) == SQLITE_OK) {
    if (status) sqlite3_bind_text(q, 8, status, -1, SQLITE_TRANSIENT);
    else        sqlite3_bind_null(q, 8);
    sqlite3_bind_text(q, 9, tenant ? tenant : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(q, 10, tenant ? 1 : 0);
    sqlite3_bind_int(q, 11, limit);
    sqlite3_bind_int(q, 12, offset);
    static const char *const K[] = { "entity_a", "entity_b", "type",
      "canonical_a", "canonical_b", "confidence", "reason", "model",
      "corroboration", "status", "created_at", "decided_at", "decided_by" };
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
      cJSON *o = cJSON_CreateObject();
      for (int k = 0; k < 13; k++) {
        if (sqlite3_column_type(q, k) == SQLITE_NULL)
          cJSON_AddNullToObject(o, K[k]);
        else if (k == 5)
          cJSON_AddNumberToObject(o, K[k], sqlite3_column_double(q, k));
        else
          cJSON_AddStringToObject(o, K[k], (const char *)sqlite3_column_text(q, k));
      }
      cJSON_AddItemToArray(arr, o);
    }
    ok = rc == SQLITE_DONE;
    sqlite3_finalize(q);
  }
  if (!ok) {
    fprintf(stderr, "[entity-review] list page: %s\n", sqlite3_errmsg(h));
    cJSON_Delete(root);
    return NULL;
  }
  cJSON *meta = cJSON_AddObjectToObject(root, "meta");
  if (status) cJSON_AddStringToObject(meta, "status", status);
  else        cJSON_AddNullToObject(meta, "status");
  cJSON_AddNumberToObject(meta, "total", (double)total);
  cJSON_AddNumberToObject(meta, "limit", limit);
  if (limit_asked != limit) {
    cJSON_AddNumberToObject(meta, "limit_asked", limit_asked);
    cJSON_AddNumberToObject(meta, "limit_max", MERGE_REVIEW_LIMIT_MAX);
  }
  cJSON_AddNumberToObject(meta, "offset", offset);
  /* Whether rows remain past this page (total counts every visible row). */
  cJSON_AddBoolToObject(meta, "has_more", (long long)offset + limit < total);
  char *out = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return out;
}

static int review_close(sqlite3 *h, const char *a, const char *b,
                        const char *status, const char *user) {
  sqlite3_stmt *q;
  if (sqlite3_prepare_v2(h, "UPDATE entity_merge_review SET status=?3,"
      " decided_at=datetime('now'), decided_by=?4"
      " WHERE entity_a=?1 AND entity_b=?2 AND status='pending'",
      -1, &q, NULL) != SQLITE_OK) return -4;
  sqlite3_bind_text(q, 1, a, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 2, b, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 3, status, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(q, 4, (user && *user) ? user : "(unknown)", -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(q) == SQLITE_DONE ? (sqlite3_changes(h) ? 0 : -2) : -4;
  sqlite3_finalize(q);
  return rc;
}

int merge_review_approve(db_handle *db, const char *a, const char *b,
                         const char *user, const char *tenant,
                         char *err, size_t err_cap) {
  if (err && err_cap) err[0] = 0;
  if (!db || !a || !b) return -1;
  entity_review_ensure(db);
  sqlite3 *h = db->h;
  order_pair(&a, &b);
  char st[16];
  int f = review_status(h, a, b, tenant, st);
  if (f < 0) return -4;
  if (!f) return -1;
  if (strcmp(st, "pending")) return -2;
  if (!entity_exists(h, a) || !entity_exists(h, b)) {
    if (err && err_cap) snprintf(err, err_cap, "an entity of this pair no "
                                 "longer exists (folded into another)");
    return -3;
  }
  if (es_union_entities(db, a, b) != 1) {
    if (err && err_cap) snprintf(err, err_cap, "the union was refused "
                                 "(cross-scope pair or database error)");
    return -3;
  }
  return review_close(h, a, b, "approved", user);
}

int merge_review_reject(db_handle *db, const char *a, const char *b,
                        const char *user, const char *tenant) {
  if (!db || !a || !b) return -1;
  entity_review_ensure(db);
  sqlite3 *h = db->h;
  order_pair(&a, &b);
  char st[16];
  int f = review_status(h, a, b, tenant, st);
  if (f < 0) return -4;
  if (!f) return -1;
  if (strcmp(st, "pending")) return -2;
  return review_close(h, a, b, "rejected", user);
}
