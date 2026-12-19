/* core/entitystore.c — faithful port of server/src/utils/entityStore.js
 * write surface. See header. SQL is verbatim from entityStore.js. */
#include "entitystore.h"
#include "entity_review.h"    /* entity_corp_number: the one 法人番号 reader */
#include "fts.h"
#include "../lib/jpnorm.h"
#include "../third_party/sqlite3.h"
#include "../third_party/cJSON.h"
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/time.h>
#include <pthread.h>

/* ── breach quarantine: schema + one-time backfill ─────────────────────────
 * See entitystore.h for WHY the scope exists. This is the part that has to
 * reach databases that were written BEFORE the scope existed: every breach
 * ingest that has already run left its entities and mentions at tenant_id
 * NULL, i.e. still readable through /api/entities. Stamping only new writes
 * would fix the leak for future ingests and leave the existing corpus exposed.
 *
 * Shape copied from breach_monitor_migrate(): ensure_column then the index
 * over it, behind a process-wide once-guard, called from every entry point.
 * db_open()'s boot-migration block calls it (core/db.c, beside the other
 * ensure_column calls) so the backfill happens at boot rather than being paid
 * for by the first entity request after a deploy. It is ALSO self-healing on
 * purpose: every entry point below calls it behind the once-guard, so a build
 * that ever loses the boot hook degrades to a lazy migration rather than to an
 * exposed corpus.
 *
 * It CANNOT live in schema.sql: schema.sql is generated from the live DB and
 * every statement is CREATE ... IF NOT EXISTS, which silently no-ops on an
 * existing entity_mentions, so a column appended there would never appear on
 * any deployed database (core/db.h says exactly this). */
static pthread_mutex_t g_bscope_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_bscope_done = 0;

static int has_column(sqlite3 *h, const char *table, const char *col) {
  char q[128]; snprintf(q, sizeof q, "PRAGMA table_info(%s)", table);
  sqlite3_stmt *s; int found = 0;
  if (sqlite3_prepare_v2(h, q, -1, &s, NULL) != SQLITE_OK) return 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    const unsigned char *n = sqlite3_column_text(s, 1);
    if (n && strcmp((const char *)n, col) == 0) { found = 1; break; }
  }
  sqlite3_finalize(s);
  return found;
}

void es_breach_scope_migrate(db_handle *db) {
  if (!db || !db->h) return;
  pthread_mutex_lock(&g_bscope_mu);
  if (g_bscope_done) { pthread_mutex_unlock(&g_bscope_mu); return; }
  sqlite3 *h = db->h;

  ensure_column(db, "entity_mentions", "tenant_id", "TEXT");
  if (!has_column(h, "entity_mentions", "tenant_id")) {
    /* Table missing (schema.sql has not run on this handle yet) or the ALTER
     * failed. Do NOT latch the guard: every writer below binds this column, so
     * latching would turn a transient into permanently dropped mentions. */
    pthread_mutex_unlock(&g_bscope_mu);
    return;
  }

  /* Partial index over exactly the rows the backfill has to find. After the
   * backfill it is empty and stays empty (new breach writes are stamped at
   * INSERT), so the probe below costs one seek per boot instead of a scan of a
   * mention table that a bulk ingest can push into the hundreds of millions.
   * It cannot go in schema.sql for the ordering reason above — the column it
   * references does not exist when schema.sql runs. */
  sqlite3_exec(h,
    "CREATE INDEX IF NOT EXISTS idx_em_breach_unscoped"
    " ON entity_mentions(entity_id)"
    " WHERE extractor='breach-ingest' AND tenant_id IS NULL;",
    NULL, NULL, NULL);

  sqlite3_stmt *s; int pending = 0;
  if (sqlite3_prepare_v2(h,
        "SELECT 1 FROM entity_mentions"
        " WHERE extractor='breach-ingest' AND tenant_id IS NULL LIMIT 1",
        -1, &s, NULL) == SQLITE_OK) {
    pending = (sqlite3_step(s) == SQLITE_ROW);
    sqlite3_finalize(s);
  }

  if (pending) {
    /* Order matters, and so does the entity predicate. An entity is
     * quarantined only when breach ingest is its ONLY attestation; one that is
     * also mentioned by the ordinary corpus stays shared, because hiding it
     * would remove intel that has nothing to do with the breach corpus (house
     * rule 2) and would hide nothing — its value is already public. The
     * mention rows are stamped regardless, so "which breach" stays
     * operator-only for shared and quarantined nodes alike. */
    /* SAVEPOINT, not BEGIN. This function is reached from es_upsert_entity,
     * which core/entity_enrich.c calls from INSIDE its own transaction
     * (entity_enrich.c opens BEGIN, then upserts). A nested BEGIN fails, which
     * aborts this multi-statement script — and the ROLLBACK that used to follow
     * was then applied to the CALLER's transaction, silently discarding a whole
     * batch of NER work. A savepoint nests correctly either way, and rolling
     * one back undoes only the statements below. */
    char *err = NULL;
    int rc = sqlite3_exec(h,
      "SAVEPOINT jo_bscope;"
      "UPDATE entities SET tenant_id='" ES_BREACH_TENANT "'"
      " WHERE tenant_id IS NULL"
      "   AND EXISTS (SELECT 1 FROM entity_mentions m"
      "                WHERE m.entity_id=entities.entity_id"
      "                  AND m.extractor='breach-ingest')"
      "   AND NOT EXISTS (SELECT 1 FROM entity_mentions m"
      "                    WHERE m.entity_id=entities.entity_id"
      "                      AND m.extractor<>'breach-ingest');"
      /* Evict the newly quarantined nodes from entity search. Their canonical
       * IS the breached identifier, and entities_fts has no tenant column — a
       * MATCH that forgets to join back to entities.tenant_id would hand it
       * straight back. */
      "DELETE FROM entities_fts WHERE rowid IN"
      " (SELECT rowid FROM entities_fts_uid_map WHERE uid IN"
      "   (SELECT entity_id FROM entities"
      "     WHERE tenant_id='" ES_BREACH_TENANT "'));"
      "DELETE FROM entities_fts_uid_map WHERE uid IN"
      " (SELECT entity_id FROM entities WHERE tenant_id='" ES_BREACH_TENANT "');"
      "UPDATE entity_mentions SET tenant_id='" ES_BREACH_TENANT "'"
      " WHERE extractor='breach-ingest' AND tenant_id IS NULL;"
      "RELEASE jo_bscope;", NULL, NULL, &err);
    if (rc != SQLITE_OK) {
      fprintf(stderr, "[entitystore] breach-scope backfill failed: %s\n",
              err ? err : "?");
      sqlite3_free(err);
      /* Undo only our own statements, then discard the savepoint. Both are
       * needed: ROLLBACK TO rewinds without removing the savepoint from the
       * stack, so omitting the RELEASE would leave the caller's transaction
       * holding a savepoint it never created. */
      sqlite3_exec(h, "ROLLBACK TO jo_bscope", NULL, NULL, NULL);
      sqlite3_exec(h, "RELEASE jo_bscope", NULL, NULL, NULL);
      /* Leave the guard unlatched: the corpus is still exposed, so the next
       * caller must retry rather than run for the life of the process with a
       * half-quarantined graph. */
      pthread_mutex_unlock(&g_bscope_mu);
      return;
    }
    fprintf(stderr, "[entitystore] migrated: breach-derived entities and "
                    "mentions moved to the '%s' scope\n", ES_BREACH_TENANT);
  }

  g_bscope_done = 1;
  pthread_mutex_unlock(&g_bscope_mu);
}

/* The tier-1 identity key. Used to be whitespace collapse only ("NFKC
 * intentionally omitted"), so 「ＮＴＴドコモ㈱」 and 「NTTドコモ株式会社」 were
 * two entities with two mention counts and two graphs. Now the full
 * jpnorm_fold(): width, kana script, Latin case, whitespace. Kanji variants
 * are still NOT folded (see jpnorm.h) — that remains the resolver's job. */
/* v2 (2026-12-13): （株）/(株) and the other parenthesised legal forms are
 * expanded first (jpnorm_corp_expand_dup), as ㈱ always was by the fold. */
void es_norm_key(const char *v, char *out, size_t n) {
  char *x = jpnorm_corp_expand_dup(v ? v : "");
  jpnorm_fold(x ? x : (v ? v : ""), out, n);
  free(x);
}

static char *dup_norm(const char *v) {
  char *x = jpnorm_corp_expand_dup(v ? v : "");
  if (!x) return NULL;
  char *f = jpnorm_fold_dup(x);
  free(x);
  return f;
}

/* The DISPLAY form: whitespace collapsed and trimmed, nothing else. The
 * canonical must stay what the source wrote — folding it would show an
 * analyst "ntt docomo" for an entity the corpus calls "NTT Docomo". */
static char *dup_display(const char *v) {
  size_t L = v ? strlen(v) : 0;
  char *out = malloc(L + 1);
  if (!out) return NULL;
  size_t w = 0; int sp = 0, started = 0;
  for (const char *p = v ? v : ""; *p; p++) {
    unsigned char c = (unsigned char)*p;
    int ws = (c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
              c == '\f' || c == '\v');
    if (ws) { sp = 1; continue; }
    if (sp && started) out[w++] = ' ';
    sp = 0; started = 1;
    out[w++] = (char)c;
  }
  out[w] = 0;
  return out;
}

/* entityStore CJK set: /[぀-ヿ㐀-䶿一-鿿豈-﫿]/ (plus half-width katakana,
 * which folds into that set). Shared with lib/jpnorm.c. */
static int has_cjk(const char *s) { return jpnorm_has_cjk(s); }

/* ── readings ────────────────────────────────────────────────────────────
 *
 * For a CJK canonical, name_ja is its HIRAGANA reading (MeCab-IPADIC 読み,
 * kana-folded) and name_romaji its Hepburn romaji in jpnorm_hepburn()'s one
 * canonical form — both space-separated per morpheme, so 山田太郎 yields
 * 「やまだ たろう」 and "yamada taro". Both are indexed in entities_fts, which
 * is what lets `yamada` find 山田 and `やまだ` find ヤマダ. Before this the
 * two columns held a copy of the canonical, which indexed nothing new.
 *
 * For a non-CJK canonical, name_ja is NULL and name_romaji is the display
 * canonical, as before. Readings are what MeCab said, never a guess; a
 * morpheme it cannot read passes through as its surface (fts_reading). */
static void compute_readings(const char *canon, char **ja, char **ro) {
  *ja = NULL; *ro = NULL;
  if (!has_cjk(canon)) { *ro = strdup(canon); return; }
  char *kata = fts_reading(canon);
  if (!kata) return;
  *ja = jpnorm_fold_dup(kata);            /* katakana → hiragana */
  *ro = jpnorm_hepburn_dup(kata);
  free(kata);
  if (*ja && !**ja) { free(*ja); *ja = NULL; }
  if (*ro && !**ro) { free(*ro); *ro = NULL; }
}

/* Japanese person names are written family-first and typed either way. For
 * a `person` whose romaji is exactly two tokens, the swapped order is also
 * indexed — as a second string in the keywords column, not a second entity.
 * Returns malloc'd "given family" or NULL when the rule does not apply. */
static char *swapped_name(const char *type, const char *romaji) {
  if (!type || strcmp(type, "person") != 0 || !romaji) return NULL;
  const char *sp = strchr(romaji, ' ');
  if (!sp || sp == romaji || !sp[1] || strchr(sp + 1, ' ')) return NULL;
  size_t a = (size_t)(sp - romaji), b = strlen(sp + 1);
  char *out = malloc(a + b + 2);
  if (!out) return NULL;
  memcpy(out, sp + 1, b); out[b] = ' ';
  memcpy(out + b + 1, romaji, a); out[a + b + 1] = 0;
  return out;
}

/* NULL on OOM — the caller must not invent an id it did not allocate. */
static char *new_entity_id(void) {
  unsigned char b[8];
  if (RAND_bytes(b, 8) != 1) for (int i = 0; i < 8; i++) b[i] = (unsigned char)rand();
  char *id = malloc(21);
  if (!id) return NULL;                 /* memcpy through NULL, one line down */
  memcpy(id, "ent_", 4);
  for (int i = 0; i < 8; i++) sprintf(id + 4 + i * 2, "%02x", b[i]);
  id[20] = 0;
  return id;
}

/* aliases_json -> space-joined string of its string elements (== JS
 * joinAliasesForFts), then fts_segment for the keywords FTS column. */
static char *join_aliases(const char *aliases_json) {
  cJSON *a = aliases_json ? cJSON_Parse(aliases_json) : NULL;
  if (!a || !cJSON_IsArray(a)) { if (a) cJSON_Delete(a); return strdup(""); }
  /* `buf[0]=0` on an unchecked malloc, and `buf = realloc(buf, cap)` whose
   * result is written to two lines later: both go through NULL on OOM, and the
   * realloc additionally leaks the old block. On failure keep what has been
   * joined so far — this feeds the FTS keywords column, so a short join costs
   * recall on some aliases, which is better than losing the row (and far
   * better than a crash). */
  size_t cap = 64, len = 0; char *buf = malloc(cap);
  if (!buf) { cJSON_Delete(a); return NULL; }
  buf[0] = 0;
  cJSON *e;
  cJSON_ArrayForEach(e, a) {
    if (!cJSON_IsString(e) || !e->valuestring[0]) continue;
    size_t need = len + strlen(e->valuestring) + 2;
    if (need > cap) {
      size_t ncap = cap;
      while (need > ncap) ncap *= 2;
      char *nb = realloc(buf, ncap);
      if (!nb) break;
      buf = nb; cap = ncap;
    }
    if (len) buf[len++] = ' ';
    strcpy(buf + len, e->valuestring); len += strlen(e->valuestring);
  }
  cJSON_Delete(a);
  return buf;
}

/* writeEntityFts: clone of core/intel.c fts_write for entities_fts
 * (uid UNINDEXED, canonical, name_ja, name_romaji, keywords), all segmented. */
static void write_entity_fts(sqlite3 *h, const char *uid, const char *type,
                             const char *canonical,
                             const char *name_ja, const char *name_romaji,
                             const char *aliases_json) {
  sqlite3_stmt *s; sqlite3_int64 old = -1;
  if (sqlite3_prepare_v2(h, "SELECT rowid FROM entities_fts_uid_map WHERE uid=?1",
                         -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) old = sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }
  char *jk = join_aliases(aliases_json);
  /* keywords = aliases + the given-family order of a person's romaji. */
  char *sw = swapped_name(type, name_romaji);
  if (sw) {
    size_t a = strlen(jk), b = strlen(sw);
    char *j2 = malloc(a + b + 2);
    if (j2) {
      memcpy(j2, jk, a);
      if (a) j2[a++] = ' ';
      memcpy(j2 + a, sw, b + 1);
      free(jk); jk = j2;
    }
    free(sw);
  }
  /* ...and the romaji WITHOUT the long-vowel collapse, when it differs:
   * name_romaji holds 井上 as "inoe" and 大野 as "ono"; with "inoue" and
   * "oono" beside them a typed full spelling finds its entity, and "oono"
   * does not find 小野 (jpnorm_hepburn_long_dup). */
  if (jk && canonical && has_cjk(canonical)) {
    char *kata = fts_reading(canonical);
    char *lr = kata ? jpnorm_hepburn_long_dup(kata) : NULL;
    free(kata);
    if (lr && *lr && (!name_romaji || strcmp(lr, name_romaji))) {
      size_t a = strlen(jk), b = strlen(lr);
      char *j2 = malloc(a + b + 2);
      if (j2) {
        memcpy(j2, jk, a);
        if (a) j2[a++] = ' ';
        memcpy(j2 + a, lr, b + 1);
        free(jk); jk = j2;
      }
    }
    free(lr);
  }
  char *sc = fts_segment(canonical ? canonical : "");
  char *sj = fts_segment(name_ja ? name_ja : "");
  char *sr = fts_segment(name_romaji ? name_romaji : "");
  char *sk = fts_segment(jk ? jk : "");    /* join_aliases: NULL on OOM */
  /* The rowid must come from THIS insert — the unfixed twin of the bug
   * core/intel.c:fts_write documents. Reading last_insert_rowid()
   * unconditionally meant that when this INSERT failed or was never prepared,
   * the map recorded whatever rowid the PRECEDING statement produced (the
   * entities upsert, or another entity's fts insert). The delete at the top of
   * the next write for THAT uid then removed a DIFFERENT entity's index row,
   * evicting it from entity search with no error anywhere. */
  int inserted = 0;
  if (sqlite3_prepare_v2(h,
      "INSERT INTO entities_fts(uid,canonical,name_ja,name_romaji,keywords)"
      " VALUES(?1,?2,?3,?4,?5)", -1, &s, NULL) == SQLITE_OK) {
    /* Delete the old row only once the replacement is known to be preparable
     * — same ordering rule as core/intel.c, for the same reason: a committed
     * delete with no insert behind it is an eviction from search that nothing
     * reports and nothing repairs short of a full rebuild. */
    if (old >= 0) {
      sqlite3_stmt *d;
      if (sqlite3_prepare_v2(h, "DELETE FROM entities_fts WHERE rowid=?1",
                             -1, &d, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(d, 1, old); sqlite3_step(d); sqlite3_finalize(d);
      }
    }
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, sc, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, sj, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 4, sr, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 5, sk, -1, SQLITE_TRANSIENT);
    inserted = (sqlite3_step(s) == SQLITE_DONE);
    sqlite3_finalize(s);
  }
  free(jk); free(sc); free(sj); free(sr); free(sk);
  if (!inserted) {
    fprintf(stderr, "[entitystore] entities_fts insert failed for %s: %s\n",
            uid, sqlite3_errmsg(h));
    return;                       /* leave the existing map row alone */
  }
  sqlite3_int64 rid = sqlite3_last_insert_rowid(h);
  if (sqlite3_prepare_v2(h,
      "INSERT INTO entities_fts_uid_map(uid,rowid) VALUES(?1,?2)"
      " ON CONFLICT(uid) DO UPDATE SET rowid=excluded.rowid",
      -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(s, 2, rid); sqlite3_step(s); sqlite3_finalize(s);
  }
}

/* aliases push + contains, returns malloc'd JSON string. Every distinct
 * surface form is kept: the list was cut at 50 with no notice (audit
 * 2026-12-12), and the 51st spelling of a name is as much something a source
 * wrote as the first. The list is bounded by how many distinct spellings
 * fold to one norm_key. */
static char *aliases_push(const char *cur_json, const char *add) {
  cJSON *a = cur_json ? cJSON_Parse(cur_json) : NULL;
  if (!a || !cJSON_IsArray(a)) { if (a) cJSON_Delete(a); a = cJSON_CreateArray(); }
  int found = 0; cJSON *e;
  cJSON_ArrayForEach(e, a) if (cJSON_IsString(e) && !strcmp(e->valuestring, add)) { found = 1; break; }
  if (!found && add && *add) cJSON_AddItemToArray(a, cJSON_CreateString(add));
  char *s = cJSON_PrintUnformatted(a);
  cJSON_Delete(a);
  return s ? s : strdup("[]");
}

/* 1 when `scope` names the breach quarantine. NULL/"" == the shared graph. */
static int is_breach_scope(const char *scope) {
  return scope && strcmp(scope, ES_BREACH_TENANT) == 0;
}

char *es_upsert_entity(db_handle *db, const char *type, const char *value) {
  return es_upsert_entity_scoped(db, type, value, NULL);
}

char *es_upsert_entity_scoped(db_handle *db, const char *type,
                              const char *value, const char *scope) {
  return es_upsert_entity_ident(db, type, value, NULL, scope);
}

/* ── identity keys (2026-12-13) ─────────────────────────────────────────── */

static int is_company_type(const char *t) {
  return !strcmp(t, "company") || !strcmp(t, "organization") ||
         !strcmp(t, "organisation") || !strcmp(t, "corporation");
}

/* A key that is not the folded name: "jcn:<13 digits>" for a company keyed
 * on its 法人番号, "<folded name>\x1f<folded identifier>" for a person keyed
 * on name AND identifier. es_norm_migrate leaves these alone (a re-fold of
 * the canonical would drop the identifier and merge namesakes again). */
static int is_identity_key(const char *k) {
  return k && (!strncmp(k, "jcn:", 4) || strchr(k, '\x1f') != NULL);
}

/* The stored norm_key of one entity, malloc'd, or NULL. */
static char *es_entity_norm_key(sqlite3 *h, const char *id) {
  sqlite3_stmt *s;
  char *k = NULL;
  if (sqlite3_prepare_v2(h, "SELECT norm_key FROM entities WHERE entity_id=?1",
                         -1, &s, NULL) != SQLITE_OK) return NULL;
  sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW && sqlite3_column_text(s, 0))
    k = strdup((const char *)sqlite3_column_text(s, 0));
  sqlite3_finalize(s);
  return k;
}

int es_identity_key(const char *type, const char *value, const char *ident,
                    char **key_out, char **props_out) {
  *key_out = NULL; *props_out = NULL;
  char t[64]; size_t i = 0;
  for (const char *p = type && *type ? type : "unknown"; *p && i < 63; p++)
    t[i++] = (char)tolower((unsigned char)*p);
  t[i] = 0;
  char jcn[14];
  if (is_company_type(t) &&
      ((ident && *ident && entity_corp_number(ident, jcn)) ||
       entity_corp_number(value, jcn))) {
    size_t n = strlen("jcn:") + 13 + 1;
    *key_out = malloc(n);
    if (!*key_out) return -1;
    snprintf(*key_out, n, "jcn:%s", jcn);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "corporate_number", jcn);
    cJSON_AddStringToObject(p, "identity", "corporate_number");
    *props_out = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    return 2;
  }
  char *name = dup_norm(value);
  if (!name) return -1;
  if (!strcmp(t, "person")) {
    char *id = (ident && *ident) ? dup_norm(ident) : NULL;
    cJSON *p = cJSON_CreateObject();
    if (id && *id) {
      size_t n = strlen(name) + strlen(id) + 2;
      char *k = malloc(n);
      if (!k) { free(name); free(id); cJSON_Delete(p); return -1; }
      snprintf(k, n, "%s\x1f%s", name, id);
      free(name); name = k;
      cJSON_AddStringToObject(p, "identity", "name+identifier");
      cJSON_AddStringToObject(p, "identifier", ident);
    } else {
      /* THE NAME, NOT A PERSON. Two unrelated 田中太郎 are one node here,
       * and that node says so: graph readers must not present its edges as
       * one person's (namesake disambiguation is theirs, and the merge
       * review's — core/entity_review.h). */
      cJSON_AddStringToObject(p, "identity", "name_only");
      cJSON_AddStringToObject(p, "identity_note", "a name, not a resolved "
        "person: every namesake mentioned without an identifier shares this node");
    }
    free(id);
    *props_out = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    *key_out = name;
    return 1;
  }
  *key_out = name;
  return 0;
}

char *es_upsert_entity_ident(db_handle *db, const char *type, const char *value,
                             const char *ident, const char *scope) {
  es_breach_scope_migrate(db);
  const int breach = is_breach_scope(scope);
  char *surface = dup_display(value);       /* what the source wrote, ws-collapsed */
  char *key = NULL, *props = NULL;          /* the identity, see es_identity_key */
  if (es_identity_key(type, value, ident, &key, &props) < 0) key = NULL;
  if (!surface || !key || !*key) { free(surface); free(key); free(props); return NULL; }
  char t[64]; size_t i = 0;
  for (const char *p = type && *type ? type : "unknown"; *p && i < 63; p++)
    t[i++] = (char)tolower((unsigned char)*p);
  t[i] = 0;
  char *canon = strdup(surface);            /* canonical||surface, collapsed */
  sqlite3 *h = db->h; sqlite3_stmt *s;

  /* SELECT * FROM entities WHERE type=? AND norm_key=? */
  char *ex_id = NULL, *ex_canon = NULL, *ex_ja = NULL, *ex_ro = NULL, *ex_al = NULL;
  int ex_quarantined = 0;
  if (sqlite3_prepare_v2(h,
      "SELECT entity_id,canonical,name_ja,name_romaji,aliases_json,tenant_id"
      " FROM entities WHERE type=?1 AND norm_key=?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, t, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, key, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) {
      const char *c;
      ex_id = strdup((const char *)sqlite3_column_text(s, 0));
      c = (const char *)sqlite3_column_text(s, 1); ex_canon = strdup(c ? c : "");
      c = (const char *)sqlite3_column_text(s, 2); ex_ja = c ? strdup(c) : NULL;
      c = (const char *)sqlite3_column_text(s, 3); ex_ro = c ? strdup(c) : NULL;
      c = (const char *)sqlite3_column_text(s, 4); ex_al = strdup(c ? c : "[]");
      c = (const char *)sqlite3_column_text(s, 5);
      ex_quarantined = (c && strcmp(c, ES_BREACH_TENANT) == 0);
    }
    sqlite3_finalize(s);
  }

  if (ex_id) {
    char *aliases = ex_al;
    /* Promotion, and only in this direction — see the header. A NON-breach
     * writer naming this value means the ordinary corpus attests it
     * independently, so the node rejoins the shared graph and gets its first
     * entities_fts row. A breach writer never touches the scope of a node that
     * already exists, in either direction. */
    if (ex_quarantined && !breach) {
      if (sqlite3_prepare_v2(h, "UPDATE entities SET tenant_id=NULL"
          " WHERE entity_id=?1", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_text(s, 1, ex_id, -1, SQLITE_TRANSIENT);
        sqlite3_step(s); sqlite3_finalize(s);
      }
      ex_quarantined = 0;
    }
    if (strcmp(surface, ex_canon) != 0) {
      char *na = aliases_push(ex_al, surface); free(aliases); aliases = na;
    }
    /* Readings are a function of the canonical, so an entity that already
     * has them keeps them; one written before readings existed (or whose
     * MeCab call failed) gets them on its next mention. */
    char *nja = NULL, *nro = NULL;
    if (!ex_ja || !ex_ro) compute_readings(ex_canon, &nja, &nro);
    if (sqlite3_prepare_v2(h,
        "UPDATE entities SET last_seen_at=datetime('now'), aliases_json=?2,"
        " name_ja=COALESCE(name_ja,?3), name_romaji=COALESCE(name_romaji,?4),"
        /* a node written before identity keys gets its identity statement
         * (name_only, …) the first time it is named again */
        " properties=CASE WHEN ?5 IS NOT NULL AND json_valid(COALESCE(properties,'{}'))"
        "   AND json_extract(COALESCE(properties,'{}'),'$.identity') IS NULL"
        "   THEN json_patch(COALESCE(properties,'{}'),?5) ELSE properties END"
        " WHERE entity_id=?1", -1, &s, NULL) == SQLITE_OK) {
      if (props) sqlite3_bind_text(s, 5, props, -1, SQLITE_TRANSIENT);
      else sqlite3_bind_null(s, 5);
      sqlite3_bind_text(s, 1, ex_id, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 2, aliases, -1, SQLITE_TRANSIENT);
      if (nja) sqlite3_bind_text(s, 3, nja, -1, SQLITE_TRANSIENT);
      else sqlite3_bind_null(s, 3);
      if (nro) sqlite3_bind_text(s, 4, nro, -1, SQLITE_TRANSIENT);
      else sqlite3_bind_null(s, 4);
      sqlite3_step(s); sqlite3_finalize(s);
    }
    const char *fja = ex_ja ? ex_ja : nja;
    const char *fro = ex_ro ? ex_ro : nro;
    /* A quarantined node stays out of entities_fts: its canonical is the
     * breached identifier and the FTS table has no tenant column to filter on. */
    if (!ex_quarantined)
      write_entity_fts(h, ex_id, t, ex_canon, fja, fro, aliases);
    char *ret = strdup(ex_id);
    free(aliases); free(ex_id); free(ex_canon); free(ex_ja); free(ex_ro);
    free(nja); free(nro);
    free(surface); free(key); free(canon); free(props);
    return ret;
  }

  char *ja = NULL, *ro = NULL;
  compute_readings(canon, &ja, &ro);
  char *eid = new_entity_id();
  if (!eid) {                                 /* callers skip NULL */
    free(surface); free(canon); free(key); free(props); free(ja); free(ro);
    return NULL;
  }
  if (sqlite3_prepare_v2(h,
      "INSERT INTO entities (entity_id,type,canonical,norm_key,name_ja,"
      "name_romaji,aliases_json,properties,mention_count,first_seen_at,"
      "last_seen_at,tenant_id) VALUES (?1,?2,?3,?4,?5,?6,'[]',?8,0,"
      "datetime('now'),datetime('now'),?7)", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 8, props ? props : "{}", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 1, eid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, t, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, canon, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 4, key, -1, SQLITE_TRANSIENT);       /* norm_key */
    if (ja) sqlite3_bind_text(s, 5, ja, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(s, 5);
    if (ro) sqlite3_bind_text(s, 6, ro, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(s, 6);
    /* The whole fix in one bind: an entity this writer INVENTED from breach
     * material is born outside the shared-graph disjunct instead of inside it. */
    if (breach) sqlite3_bind_text(s, 7, ES_BREACH_TENANT, -1, SQLITE_STATIC);
    else sqlite3_bind_null(s, 7);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  if (!breach)
    write_entity_fts(h, eid, t, canon, ja, ro, "[]");
  free(ja); free(ro);
  free(surface); free(key); free(canon); free(props);
  return eid;
}

void es_add_mention(db_handle *db, const char *eid, const char *item_uid,
                    const char *source_id, const char *surface,
                    const char *field, double confidence,
                    const char *extractor) {
  es_add_mention_scoped(db, eid, item_uid, source_id, surface, field,
                        confidence, extractor, NULL);
}

void es_add_mention_scoped(db_handle *db, const char *eid, const char *item_uid,
                           const char *source_id, const char *surface,
                           const char *field, double confidence,
                           const char *extractor, const char *scope) {
  es_breach_scope_migrate(db);
  if (!eid || !item_uid) return;
  const int breach = is_breach_scope(scope);
  const char *fld = (field && *field) ? field : "body";
  sqlite3 *h = db->h; sqlite3_stmt *s;
  int is_new = 1;
  if (sqlite3_prepare_v2(h, "SELECT 1 FROM entity_mentions"
      " WHERE entity_id=?1 AND item_uid=?2 AND field=?3", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, eid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, item_uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, fld, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) is_new = 0;
    sqlite3_finalize(s);
  }
  char surf[512]; const char *surfp = NULL;
  if (surface) { snprintf(surf, sizeof surf, "%s", surface); surfp = surf; }
  if (sqlite3_prepare_v2(h,
      "INSERT INTO entity_mentions (entity_id,item_uid,source_id,surface,"
      "field,confidence,extractor,created_at,tenant_id) VALUES"
      " (?1,?2,?3,?4,?5,?6,?7,datetime('now'),?8)"
      " ON CONFLICT(entity_id,item_uid,field) DO UPDATE SET"
      " confidence=MAX(confidence,excluded.confidence),"
      " surface=excluded.surface,"
      /* Quarantine is sticky and only ever tightens. `surface` on a breach row
       * is the cleartext identifier, so a later shared write onto the same
       * (entity,item,field) must not be able to un-scope the row it is
       * overwriting — and a breach write onto an existing shared row MUST
       * tighten it, because it has just replaced that surface with breach
       * material. */
      " tenant_id=CASE WHEN entity_mentions.tenant_id='" ES_BREACH_TENANT "'"
      "                THEN entity_mentions.tenant_id"
      "                ELSE excluded.tenant_id END",
      -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, eid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, item_uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, (source_id && *source_id) ? source_id : "unknown", -1, SQLITE_TRANSIENT);
    if (surfp) sqlite3_bind_text(s, 4, surfp, -1, SQLITE_TRANSIENT); else sqlite3_bind_null(s, 4);
    sqlite3_bind_text(s, 5, fld, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(s, 6, (confidence == confidence) ? confidence : 0.5);
    sqlite3_bind_text(s, 7, (extractor && *extractor) ? extractor : "ner-llm", -1, SQLITE_TRANSIENT);
    if (breach) sqlite3_bind_text(s, 8, ES_BREACH_TENANT, -1, SQLITE_STATIC);
    else sqlite3_bind_null(s, 8);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  if (is_new && sqlite3_prepare_v2(h, "UPDATE entities SET"
      " mention_count=mention_count+1, last_seen_at=datetime('now')"
      " WHERE entity_id=?1", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, eid, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
}

/* Edges refused for want of a source, process-wide (es_edges_refused). */
static long g_edges_unsourced;

long es_edges_refused(void) {
  return __atomic_load_n(&g_edges_unsourced, __ATOMIC_RELAXED);
}

/* ── edge weight: noisy-OR over distinct evidence (2026-12-12) ─────────────
 *
 * An edge's weight used to be a RUNNING SUM: every write added its weight, so
 * the same search run twice read 0.75 + 0.75 = 1.5 and ten re-runs made one
 * finding look like 7.5; only the first write's evidence id was kept.
 *
 * Every write is now a row in entity_edge_evidence — (edge, evidence_uid),
 * with the ORIGIN that produced it and its own weight in 0..1 — and the
 * edge's weight is DERIVED from those rows:
 *
 *     weight = 1 − Π over distinct origins (1 − max weight seen from it)
 *
 * so it is bounded 0..1, writing the same evidence again changes nothing,
 * and the same origin saying the same thing in a later run (a new
 * evidence_uid: it is kept) does not count as a second, independent witness.
 * Two different origins do: 0.75 and 0.75 give 0.9375.
 *
 * AN EDGE WRITTEN BEFORE THIS has no evidence rows, one evidence_uid and a
 * summed weight. Nothing rewrites it in place. The first new write to it (or
 * a merge that touches it) records that old evidence_uid as an evidence row:
 * with the edge's old weight when that is within 0..1 (one write is exactly
 * that), with a NULL weight — unknown, counted in nothing — when the sum had
 * passed 1 and its terms cannot be recovered. The weight is then derived
 * like any other. tools/migrate_edge_evidence.py does the same for the whole
 * table, opt-in.
 *
 * The table is created here on first use (a prepare that fails for want of
 * it), so a database opened by a build without the DDL still works. */
static const char EDGE_EV_DDL[] =
  "CREATE TABLE IF NOT EXISTS entity_edge_evidence ("
  " src_entity_id TEXT NOT NULL REFERENCES entities(entity_id) ON DELETE CASCADE,"
  " dst_entity_id TEXT NOT NULL REFERENCES entities(entity_id) ON DELETE CASCADE,"
  " rel_type      TEXT NOT NULL,"
  " evidence_uid  TEXT NOT NULL,"
  " origin        TEXT NOT NULL,"
  " weight        REAL,"
  " first_seen_at TEXT NOT NULL DEFAULT (datetime('now')),"
  " last_seen_at  TEXT NOT NULL DEFAULT (datetime('now')),"
  " PRIMARY KEY (src_entity_id, dst_entity_id, rel_type, evidence_uid));"
  "CREATE INDEX IF NOT EXISTS idx_eee_dst"
  " ON entity_edge_evidence(dst_entity_id);";

/* prepare, creating the evidence table once if that is what is missing */
static int edge_prepare(sqlite3 *h, const char *sql, sqlite3_stmt **s) {
  if (sqlite3_prepare_v2(h, sql, -1, s, NULL) == SQLITE_OK) return 1;
  if (sqlite3_exec(h, EDGE_EV_DDL, NULL, NULL, NULL) != SQLITE_OK) return 0;
  return sqlite3_prepare_v2(h, sql, -1, s, NULL) == SQLITE_OK;
}

double es_noisy_or(const double *w, int n) {
  double q = 1.0;
  for (int i = 0; i < n; i++) {
    double x = w[i];
    if (!(x == x)) continue;                  /* NaN: unknown, counts for nothing */
    if (x < 0) x = 0;
    if (x > 1) x = 1;
    q *= 1.0 - x;
  }
  return 1.0 - q;
}

/* The edge's weight from its evidence rows; *known = how many origins have a
 * known weight (0: nothing to derive from — the caller leaves the stored
 * weight alone). */
static double edge_weight_derive(sqlite3 *h, const char *src, const char *dst,
                                 const char *rel, int *known) {
  sqlite3_stmt *s;
  double q = 1.0;
  *known = 0;
  if (!edge_prepare(h,
      "SELECT MAX(weight) FROM entity_edge_evidence"
      " WHERE src_entity_id=?1 AND dst_entity_id=?2 AND rel_type=?3"
      "   AND weight IS NOT NULL GROUP BY origin", &s)) return 0;
  sqlite3_bind_text(s, 1, src, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, dst, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 3, rel, -1, SQLITE_TRANSIENT);
  while (sqlite3_step(s) == SQLITE_ROW) {
    double x = sqlite3_column_double(s, 0);
    q *= 1.0 - es_noisy_or(&x, 1);            /* the one clamp */
    (*known)++;
  }
  sqlite3_finalize(s);
  return 1.0 - q;
}

/* Store the derived weight on the edge row. 1 written, 0 nothing to derive
 * from (the row is left as it was), -1 failed. */
static int edge_weight_store(sqlite3 *h, const char *src, const char *dst,
                             const char *rel) {
  int known = 0;
  double w = edge_weight_derive(h, src, dst, rel, &known);
  if (!known) return 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h, "UPDATE entity_relationships SET weight=?4"
      " WHERE src_entity_id=?1 AND dst_entity_id=?2 AND rel_type=?3",
      -1, &s, NULL) != SQLITE_OK) return -1;
  sqlite3_bind_text(s, 1, src, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, dst, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 3, rel, -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(s, 4, w);
  int ok = sqlite3_step(s) == SQLITE_DONE ? 1 : -1;
  sqlite3_finalize(s);
  return ok;
}

/* Record the pre-evidence state of every edge matching `where` (which names
 * the edge as `r` and may use ?1, ?2 and ?3) that has an evidence_uid and no
 * evidence rows yet. See the note above for the weight. */
static void edge_seed_legacy(sqlite3 *h, const char *where, const char *a,
                             const char *b, const char *c) {
  char sql[1024];
  snprintf(sql, sizeof sql,
    "INSERT OR IGNORE INTO entity_edge_evidence (src_entity_id,dst_entity_id,"
    "rel_type,evidence_uid,origin,weight,first_seen_at,last_seen_at)"
    " SELECT r.src_entity_id,r.dst_entity_id,r.rel_type,r.evidence_uid,"
    "  r.evidence_uid,"
    "  CASE WHEN r.weight>=0 AND r.weight<=1 THEN r.weight ELSE NULL END,"
    "  r.first_seen_at,r.last_seen_at"
    " FROM entity_relationships r WHERE (%s)"
    "  AND r.evidence_uid IS NOT NULL AND r.evidence_uid<>''"
    "  AND NOT EXISTS (SELECT 1 FROM entity_edge_evidence e"
    "   WHERE e.src_entity_id=r.src_entity_id AND e.dst_entity_id=r.dst_entity_id"
    "     AND e.rel_type=r.rel_type)", where);
  sqlite3_stmt *s;
  if (!edge_prepare(h, sql, &s)) return;
  sqlite3_bind_text(s, 1, a, -1, SQLITE_TRANSIENT);
  if (b) sqlite3_bind_text(s, 2, b, -1, SQLITE_TRANSIENT);
  if (c) sqlite3_bind_text(s, 3, c, -1, SQLITE_TRANSIENT);
  sqlite3_step(s);
  sqlite3_finalize(s);
}

int es_add_relationship(db_handle *db, const char *src, const char *dst,
                        const char *rel_type, double weight,
                        const char *evidence_uid) {
  return es_add_relationship_from(db, src, dst, rel_type, weight, evidence_uid,
                                  NULL);
}

int es_add_relationship_from(db_handle *db, const char *src, const char *dst,
                             const char *rel_type, double weight,
                             const char *evidence_uid, const char *origin) {
  if (!src || !dst || !strcmp(src, dst)) return 0;
  /* AN EDGE WITH NO SOURCE IS REFUSED (2026-12-07). evidence_uid is what an
   * edge can be checked against — the item it was read from, or the run row
   * that recorded the finding. A NULL one was accepted and stored as a fact
   * with nothing behind it: "A relates to B", source unknown, which is a
   * confident claim nobody can audit (rule 1). Counted and logged, never
   * silent; the caller sees -1. */
  if (!evidence_uid || !*evidence_uid) {
    __atomic_add_fetch(&g_edges_unsourced, 1, __ATOMIC_RELAXED);
    fprintf(stderr, "[entity] relationship %s -[%s]-> %s refused: no "
                    "evidence_uid (an edge must name its source)\n", src,
            (rel_type && *rel_type) ? rel_type : "co_mention", dst);
    return -1;
  }
  sqlite3 *h = db->h; sqlite3_stmt *s;
  const char *rel = (rel_type && *rel_type) ? rel_type : "co_mention";
  const char *org = (origin && *origin) ? origin : evidence_uid;
  /* this evidence's own weight, 0..1; NaN is "not known" and stays NULL */
  int w_known = (weight == weight);
  double w = w_known ? es_noisy_or(&weight, 1) : 0;
  int ok = -1;
  /* One unit: the edge row, its evidence row and the derived weight. A
   * savepoint, because callers may already hold a transaction. */
  if (sqlite3_exec(h, "SAVEPOINT es_edge", NULL, NULL, NULL) != SQLITE_OK) return -1;

  /* an edge from before evidence rows existed keeps what it knew */
  edge_seed_legacy(h, "r.src_entity_id=?1 AND r.dst_entity_id=?2 AND r.rel_type=?3",
                   src, dst, rel);

  /* the edge row: created with the first evidence's weight, which the derive
   * step below overwrites; an existing row keeps its first evidence_uid */
  if (sqlite3_prepare_v2(h,
      "INSERT INTO entity_relationships (src_entity_id,dst_entity_id,rel_type,"
      "weight,evidence_uid,first_seen_at,last_seen_at) VALUES"
      " (?1,?2,?3,?4,?5,datetime('now'),datetime('now'))"
      " ON CONFLICT(src_entity_id,dst_entity_id,rel_type) DO UPDATE SET"
      " last_seen_at=datetime('now'),"
      " evidence_uid=COALESCE(entity_relationships.evidence_uid,excluded.evidence_uid)",
      -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, src, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, dst, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, rel, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(s, 4, w);
    sqlite3_bind_text(s, 5, evidence_uid, -1, SQLITE_TRANSIENT);
    ok = sqlite3_step(s) == SQLITE_DONE ? 1 : -1;
    sqlite3_finalize(s);
  }
  /* this evidence: kept under its own id; seen again, it keeps the larger
   * weight and its first origin */
  if (ok > 0) {
    ok = -1;
    if (edge_prepare(h,
        "INSERT INTO entity_edge_evidence (src_entity_id,dst_entity_id,rel_type,"
        "evidence_uid,origin,weight) VALUES (?1,?2,?3,?4,?5,?6)"
        " ON CONFLICT(src_entity_id,dst_entity_id,rel_type,evidence_uid) DO UPDATE SET"
        " weight=CASE WHEN excluded.weight IS NULL THEN entity_edge_evidence.weight"
        "             WHEN entity_edge_evidence.weight IS NULL THEN excluded.weight"
        "             ELSE MAX(entity_edge_evidence.weight,excluded.weight) END,"
        " last_seen_at=datetime('now')", &s)) {
      sqlite3_bind_text(s, 1, src, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 2, dst, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 3, rel, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 4, evidence_uid, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 5, org, -1, SQLITE_TRANSIENT);
      if (w_known) sqlite3_bind_double(s, 6, w); else sqlite3_bind_null(s, 6);
      ok = sqlite3_step(s) == SQLITE_DONE ? 1 : -1;
      sqlite3_finalize(s);
    }
  }
  if (ok > 0 && edge_weight_store(h, src, dst, rel) < 0) ok = -1;
  if (ok > 0) sqlite3_exec(h, "RELEASE es_edge", NULL, NULL, NULL);
  else sqlite3_exec(h, "ROLLBACK TO es_edge; RELEASE es_edge", NULL, NULL, NULL);
  return ok;
}

int es_merge_pair_exists(db_handle *db, const char *a, const char *b) {
  sqlite3_stmt *s; int yes = 0;
  if (sqlite3_prepare_v2(db->h, "SELECT 1 FROM entity_merges"
      " WHERE entity_a=?1 AND entity_b=?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, b, -1, SQLITE_TRANSIENT);
    yes = (sqlite3_step(s) == SQLITE_ROW);
    sqlite3_finalize(s);
  }
  return yes;
}

void es_record_merge(db_handle *db, const char *a, const char *b, int same,
                     double confidence, const char *reason) {
  sqlite3_stmt *s;
  char r[201]; const char *rp = NULL;
  if (reason) { snprintf(r, sizeof r, "%s", reason); rp = r; }
  if (sqlite3_prepare_v2(db->h, "INSERT OR REPLACE INTO entity_merges"
      " (entity_a,entity_b,same,confidence,reason,decided_at)"
      " VALUES (?1,?2,?3,?4,?5,datetime('now'))", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, b, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(s, 3, same ? 1 : 0);
    sqlite3_bind_double(s, 4, confidence);
    if (rp) sqlite3_bind_text(s, 5, rp, -1, SQLITE_TRANSIENT); else sqlite3_bind_null(s, 5);
    sqlite3_step(s); sqlite3_finalize(s);
  }
}

static int get_ent(sqlite3 *h, const char *id, char **canon, char **ja,
                   char **ro, char **al, char type[64], int *quarantined) {
  sqlite3_stmt *s; int ok = 0;
  if (sqlite3_prepare_v2(h, "SELECT canonical,name_ja,name_romaji,aliases_json,"
      "type,tenant_id FROM entities WHERE entity_id=?1", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) {
      const char *c;
      c = (const char *)sqlite3_column_text(s, 0); *canon = strdup(c ? c : "");
      c = (const char *)sqlite3_column_text(s, 1); *ja = c ? strdup(c) : NULL;
      c = (const char *)sqlite3_column_text(s, 2); *ro = c ? strdup(c) : NULL;
      c = (const char *)sqlite3_column_text(s, 3); *al = strdup(c ? c : "[]");
      c = (const char *)sqlite3_column_text(s, 4); snprintf(type, 64, "%s", c ? c : "");
      c = (const char *)sqlite3_column_text(s, 5);
      if (quarantined) *quarantined = (c && strcmp(c, ES_BREACH_TENANT) == 0);
      ok = 1;
    }
    sqlite3_finalize(s);
  }
  return ok;
}

/* WHICH NODE SURVIVES A UNION (2026-12-13). It was the lexically smaller id
 * — an accident of the id hash — so a node keyed on a 法人番号 could be
 * folded into a name-keyed one and lose its key. Now, deterministically:
 *   1. the node with an identity key (法人番号, name+identifier);
 *   2. then the one with more mentions;
 *   3. then the one seen first (first_seen_at);
 *   4. then the smaller id (a total order: never a tie). */
static void union_order(sqlite3 *h, const char *a, const char *b,
                        const char **survivor, const char **loser) {
  int ident[2] = {0, 0};
  long long mc[2] = {0, 0};
  char seen[2][32] = {"", ""};
  const char *ids[2] = {a, b};
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h, "SELECT norm_key,mention_count,first_seen_at"
                         " FROM entities WHERE entity_id=?1", -1, &s, NULL) == SQLITE_OK) {
    for (int k = 0; k < 2; k++) {
      sqlite3_reset(s);
      sqlite3_bind_text(s, 1, ids[k], -1, SQLITE_TRANSIENT);
      if (sqlite3_step(s) == SQLITE_ROW) {
        ident[k] = is_identity_key((const char *)sqlite3_column_text(s, 0));
        mc[k] = sqlite3_column_int64(s, 1);
        const char *f = (const char *)sqlite3_column_text(s, 2);
        snprintf(seen[k], sizeof seen[k], "%s", f ? f : "");
      }
    }
    sqlite3_finalize(s);
  }
  int first_a;
  if (ident[0] != ident[1])      first_a = ident[0] > ident[1];
  else if (mc[0] != mc[1])       first_a = mc[0] > mc[1];
  else if (strcmp(seen[0], seen[1])) first_a = (seen[0][0] && (!seen[1][0] ||
                                                strcmp(seen[0], seen[1]) < 0));
  else                           first_a = strcmp(a, b) < 0;
  *survivor = first_a ? a : b;
  *loser    = first_a ? b : a;
}

int es_union_entities(db_handle *db, const char *idA, const char *idB) {
  es_breach_scope_migrate(db);
  /* With idA == idB, survivor and loser name the SAME row: the aliases update
   * would append the entity's own canonical to itself and the DELETE below
   * would then remove the survivor, taking its mentions and relationships with
   * it via ON DELETE CASCADE. Unreachable today — the only caller's candidate
   * query enforces e1.entity_id < e2.entity_id — but that is one query edit
   * away, and es_add_relationship already refuses its own src==dst for the
   * same reason. Nothing to merge, so this is a no-op, not an error path. */
  if (!idA || !idB || strcmp(idA, idB) == 0) return 0;
  sqlite3 *h = db->h;
  const char *survivor, *loser;
  union_order(h, idA, idB, &survivor, &loser);
  /* What the loser knows about who it is: its identity key (法人番号,
   * name+identifier) and its properties. Both used to go with its row. */
  char *l_key = es_entity_norm_key(h, loser);
  char *s_key = es_entity_norm_key(h, survivor);
  int move_key = is_identity_key(l_key) && !is_identity_key(s_key);
  char *s_can=NULL,*s_ja=NULL,*s_ro=NULL,*s_al=NULL; char s_ty[64];
  char *l_can=NULL,*l_ja=NULL,*l_ro=NULL,*l_al=NULL; char l_ty[64];
  int s_q = 0, l_q = 0;
  if (!get_ent(h, survivor, &s_can,&s_ja,&s_ro,&s_al,s_ty,&s_q) ||
      !get_ent(h, loser, &l_can,&l_ja,&l_ro,&l_al,l_ty,&l_q)) {
    free(s_can);free(s_ja);free(s_ro);free(s_al);
    free(l_can);free(l_ja);free(l_ro);free(l_al);
    free(l_key); free(s_key);
    return 0;
  }
  /* Cross-scope merges are refused, not "handled". A union appends the loser's
   * canonical to the survivor's aliases and rewrites the survivor's FTS row —
   * so folding a quarantined identifier into a shared node would publish that
   * identifier into entity search, and folding a shared node into a
   * quarantined one would delete a shared node out of every tenant's graph.
   * Both directions are the gate being bypassed by the resolver instead of by
   * a route; sameness across that boundary is not ours to assert. */
  if (s_q != l_q) {
    fprintf(stderr, "[entitystore] refusing cross-scope union %s <-> %s "
                    "(one side is '%s'-scoped)\n", survivor, loser,
            ES_BREACH_TENANT);
    free(s_can);free(s_ja);free(s_ro);free(s_al);
    free(l_can);free(l_ja);free(l_ro);free(l_al);
    free(l_key); free(s_key);
    return 0;
  }
  sqlite3_stmt *s;
  sqlite3_exec(h, "BEGIN", 0, 0, 0);
  #define REPOINT(sql) if (sqlite3_prepare_v2(h, sql, -1, &s, NULL)==SQLITE_OK){ \
    sqlite3_bind_text(s,1,survivor,-1,SQLITE_TRANSIENT); \
    sqlite3_bind_text(s,2,loser,-1,SQLITE_TRANSIENT); \
    sqlite3_step(s); sqlite3_finalize(s); }
  /* entity_mentions PK is (entity_id,item_uid,field): an IGNOREd row is the
   * survivor already holding the SAME attestation of the same item and field,
   * so dropping the loser's copy loses nothing. */
  REPOINT("UPDATE OR IGNORE entity_mentions SET entity_id=?1 WHERE entity_id=?2");

  /* entity_relationships is different. Its PK is (src,dst,rel_type), and when
   * the survivor already has an edge to the same neighbour `UPDATE OR IGNORE`
   * skips the loser's row, which ON DELETE CASCADE then takes with the loser.
   * What must not vanish with it is the EVIDENCE. The weight is derived from
   * entity_edge_evidence (es_add_relationship_from), so the merge moves the
   * evidence rows and derives again — it used to ADD the two weights, which
   * counted evidence both edges shared twice.
   *
   *   0. An edge BETWEEN the two becomes survivor→survivor once repointed: a
   *      self-loop, which es_add_relationship refuses to write. It said the
   *      two were related, and they are now one node; it goes, with its
   *      evidence rows.
   *   1. Edges of either side from before evidence rows existed record what
   *      they knew (edge_seed_legacy).
   *   2. Where both sides hold the SAME evidence for the same neighbour, the
   *      survivor's row keeps the larger weight; then every other evidence
   *      row of the loser is repointed. Nothing is dropped but exact twins.
   *   3. Where both sides have an edge to the same neighbour the survivor's
   *      takes the larger stored weight — the value that stands if neither
   *      has evidence of known weight — then the loser's other edges move.
   *   4. Every edge of the survivor is derived again from its evidence. */
  #define FOLD(sql) if (edge_prepare(h, sql, &s)){ \
    sqlite3_bind_text(s,1,survivor,-1,SQLITE_TRANSIENT); \
    sqlite3_bind_text(s,2,loser,-1,SQLITE_TRANSIENT); \
    sqlite3_step(s); sqlite3_finalize(s); }
  FOLD("DELETE FROM entity_edge_evidence WHERE"
       " (src_entity_id=?1 AND dst_entity_id=?2) OR"
       " (src_entity_id=?2 AND dst_entity_id=?1)");
  FOLD("DELETE FROM entity_relationships WHERE"
       " (src_entity_id=?1 AND dst_entity_id=?2) OR"
       " (src_entity_id=?2 AND dst_entity_id=?1)");
  edge_seed_legacy(h, "r.src_entity_id IN (?1,?2) OR r.dst_entity_id IN (?1,?2)",
                   survivor, loser, NULL);
  #define EV_MAX(mine, other) \
    "UPDATE entity_edge_evidence AS r SET weight = (SELECT" \
    "   CASE WHEN l.weight IS NULL THEN r.weight WHEN r.weight IS NULL THEN l.weight" \
    "        ELSE MAX(r.weight,l.weight) END FROM entity_edge_evidence l" \
    "   WHERE l." mine "=?2 AND l." other "=r." other \
    "     AND l.rel_type=r.rel_type AND l.evidence_uid=r.evidence_uid)" \
    " WHERE r." mine "=?1 AND EXISTS (SELECT 1 FROM entity_edge_evidence l" \
    "   WHERE l." mine "=?2 AND l." other "=r." other \
    "     AND l.rel_type=r.rel_type AND l.evidence_uid=r.evidence_uid)"
  #define ED_MAX(mine, other) \
    "UPDATE entity_relationships AS r SET weight = MAX(r.weight, (SELECT l.weight" \
    "   FROM entity_relationships l WHERE l." mine "=?2 AND l." other "=r." other \
    "     AND l.rel_type=r.rel_type))," \
    " last_seen_at = datetime('now')" \
    " WHERE r." mine "=?1 AND EXISTS (SELECT 1 FROM entity_relationships l" \
    "   WHERE l." mine "=?2 AND l." other "=r." other " AND l.rel_type=r.rel_type)"
  FOLD(EV_MAX("src_entity_id", "dst_entity_id"));
  FOLD("UPDATE OR IGNORE entity_edge_evidence SET src_entity_id=?1 WHERE src_entity_id=?2");
  FOLD(EV_MAX("dst_entity_id", "src_entity_id"));
  FOLD("UPDATE OR IGNORE entity_edge_evidence SET dst_entity_id=?1 WHERE dst_entity_id=?2");
  FOLD(ED_MAX("src_entity_id", "dst_entity_id"));
  REPOINT("UPDATE OR IGNORE entity_relationships SET src_entity_id=?1 WHERE src_entity_id=?2");
  FOLD(ED_MAX("dst_entity_id", "src_entity_id"));
  REPOINT("UPDATE OR IGNORE entity_relationships SET dst_entity_id=?1 WHERE dst_entity_id=?2");
  #undef ED_MAX
  #undef EV_MAX
  #undef FOLD
  #undef REPOINT
  { /* 4: derive. Collected first — the UPDATE must not run under the SELECT. */
    char (*edges)[3][96] = NULL; int ne = 0, cap = 0;
    if (sqlite3_prepare_v2(h, "SELECT src_entity_id,dst_entity_id,rel_type"
        " FROM entity_relationships WHERE src_entity_id=?1 OR dst_entity_id=?1",
        -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, survivor, -1, SQLITE_TRANSIENT);
      while (sqlite3_step(s) == SQLITE_ROW) {
        if (ne == cap) {
          int nc = cap ? cap * 2 : 32;
          void *p = realloc(edges, (size_t)nc * sizeof *edges);
          if (!p) break;        /* the rest keep their stored weight this time */
          edges = p; cap = nc;
        }
        for (int k = 0; k < 3; k++) {
          const char *c = (const char *)sqlite3_column_text(s, k);
          snprintf(edges[ne][k], sizeof edges[ne][k], "%s", c ? c : "");
        }
        ne++;
      }
      sqlite3_finalize(s);
    }
    for (int k = 0; k < ne; k++)
      edge_weight_store(h, edges[k][0], edges[k][1], edges[k][2]);
    free(edges);
  }
  char *aliases = aliases_push(s_al, l_can);
  if (sqlite3_prepare_v2(h, "UPDATE entities SET aliases_json=?1"
      " WHERE entity_id=?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, aliases, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, survivor, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  /* The loser's properties join the survivor's (json_patch). The side whose
   * identity the merged node carries wins a conflict: the survivor's, unless
   * the loser's identity key moves over below, so a node keyed on a 法人番号
   * never ends up saying identity "name_only". */
  if (sqlite3_prepare_v2(h, move_key
      ? "UPDATE entities SET properties=json_patch(properties,"
        " (SELECT properties FROM entities WHERE entity_id=?2))"
        " WHERE entity_id=?1 AND json_valid(properties)"
        " AND json_valid((SELECT properties FROM entities WHERE entity_id=?2))"
      : "UPDATE entities SET properties=json_patch("
        " (SELECT properties FROM entities WHERE entity_id=?2), properties)"
        " WHERE entity_id=?1 AND json_valid(properties)"
        " AND json_valid((SELECT properties FROM entities WHERE entity_id=?2))",
      -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, survivor, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, loser, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  if (sqlite3_prepare_v2(h, "DELETE FROM entities WHERE entity_id=?1",
                         -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, loser, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  /* UNIQUE(type,norm_key): the key can only move once the loser is gone. */
  if (move_key && sqlite3_prepare_v2(h, "UPDATE OR IGNORE entities SET norm_key=?1"
      " WHERE entity_id=?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, l_key, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, survivor, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  if (sqlite3_prepare_v2(h, "UPDATE entities SET mention_count="
      "(SELECT COUNT(*) FROM entity_mentions WHERE entity_id=?1)"
      " WHERE entity_id=?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, survivor, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, survivor, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  /* entityMirror.deleteOne(loser): drop its fts row + uid_map entry */
  sqlite3_int64 lrow = -1;
  if (sqlite3_prepare_v2(h, "SELECT rowid FROM entities_fts_uid_map"
      " WHERE uid=?1", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, loser, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) lrow = sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }
  if (lrow >= 0) {
    if (sqlite3_prepare_v2(h, "DELETE FROM entities_fts WHERE rowid=?1",
                           -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_int64(s, 1, lrow); sqlite3_step(s); sqlite3_finalize(s);
    }
    if (sqlite3_prepare_v2(h, "DELETE FROM entities_fts_uid_map WHERE uid=?1",
                           -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, loser, -1, SQLITE_TRANSIENT);
      sqlite3_step(s); sqlite3_finalize(s);
    }
  }
  /* Both sides are quarantined here (cross-scope was refused above), so a
   * quarantined survivor must not gain an FTS row it never had. */
  if (!s_q) write_entity_fts(h, survivor, s_ty, s_can, s_ja, s_ro, aliases);
  sqlite3_exec(h, "COMMIT", 0, 0, 0);
  (void)l_ty;
  free(l_key); free(s_key);
  free(aliases);
  free(s_can);free(s_ja);free(s_ro);free(s_al);
  free(l_can);free(l_ja);free(l_ro);free(l_al);
  return 1;
}

/* ── boot re-key ─────────────────────────────────────────────────────────
 *
 * norm_key, name_ja and name_romaji are derived columns, and the derivation
 * changed (jpnorm_fold, MeCab readings). Every row written by the old
 * derivation is recomputed once, when ENTITY_NORM_VERSION is newer than the
 * version recorded in entity_norm_state. Two entities whose canonicals now
 * fold to the SAME key are the same tier-1 identity, and are merged through
 * es_union_entities — mentions and relationships re-pointed, the loser's
 * canonical kept as an alias, nothing deleted but the duplicate row.
 *
 * Transactions: the per-entity updates run in batches of 500 inside one
 * transaction each; es_union_entities owns its own transaction, so the batch
 * is committed around every merge. The version stamp is written LAST, so an
 * interrupted run simply re-runs next boot — every step is idempotent
 * (recomputing an already-recomputed row is a no-op, and a collision that
 * was already merged no longer exists). Cost is one MeCab call per CJK
 * entity plus one FTS row rewrite per entity: tens of thousands per minute.
 * JO_ENTITY_REKEY=0 defers it for one boot; the stamp stays old, so it
 * re-arms on the next boot without the flag. */

static long long es_scalar(sqlite3 *h, const char *sql) {
  sqlite3_stmt *s; long long v = 0;
  if (sqlite3_prepare_v2(h, sql, -1, &s, NULL) != SQLITE_OK) return 0;
  if (sqlite3_step(s) == SQLITE_ROW) v = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return v;
}

/* The OTHER entity (if any) already holding (type, key). malloc'd or NULL. */
static char *find_collision(sqlite3 *h, const char *type, const char *key,
                            const char *self) {
  sqlite3_stmt *s; char *o = NULL;
  if (sqlite3_prepare_v2(h, "SELECT entity_id FROM entities"
      " WHERE type=?1 AND norm_key=?2 AND entity_id<>?3", -1, &s, NULL) != SQLITE_OK)
    return NULL;
  sqlite3_bind_text(s, 1, type, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, key, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 3, self, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW) {
    const char *c = (const char *)sqlite3_column_text(s, 0);
    if (c) o = strdup(c);
  }
  sqlite3_finalize(s);
  return o;
}

int es_norm_migrate(db_handle *db) {
  if (!db || !db->h) return 0;
  sqlite3 *h = db->h;
  sqlite3_exec(h, "CREATE TABLE IF NOT EXISTS entity_norm_state("
                  "k TEXT PRIMARY KEY, v TEXT NOT NULL)", 0, 0, 0);
  long long ver = es_scalar(h, "SELECT CAST(v AS INTEGER) FROM entity_norm_state"
                               " WHERE k='norm_version'");
  if (ver >= ENTITY_NORM_VERSION) return 0;

  const char *flag = getenv("JO_ENTITY_REKEY");
  if (flag && (strcmp(flag, "0") == 0 || strcmp(flag, "false") == 0)) {
    fprintf(stderr, "[entity] norm_key is v%lld (< v%d) and JO_ENTITY_REKEY=0 — "
                    "skipping re-key; width/kana variants of one name stay "
                    "separate entities and have no readings until a boot "
                    "without the flag\n", ver, ENTITY_NORM_VERSION);
    return 0;
  }

  long long total = es_scalar(h, "SELECT COUNT(*) FROM entities");
  struct timeval tv0; gettimeofday(&tv0, NULL);
  fprintf(stderr, "[entity] re-keying %lld entities v%lld -> v%d (norm_key, "
                  "readings, entities_fts; collisions merged via union)\n",
          total, ver, ENTITY_NORM_VERSION);

  /* Snapshot the id list first: the walk deletes rows (merges) and rewrites
   * the column the UNIQUE index is on, neither of which a live cursor over
   * `entities` should see. */
  size_t nids = 0, cap = total > 0 ? (size_t)total : 16;
  char **ids = malloc(cap * sizeof *ids);
  if (!ids) return 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h, "SELECT entity_id FROM entities ORDER BY entity_id",
                         -1, &s, NULL) == SQLITE_OK) {
    while (sqlite3_step(s) == SQLITE_ROW) {
      const char *c = (const char *)sqlite3_column_text(s, 0);
      if (!c) continue;
      if (nids == cap) {
        char **ni = realloc(ids, cap * 2 * sizeof *ids);
        if (!ni) break;
        ids = ni; cap *= 2;
      }
      ids[nids++] = strdup(c);
    }
    sqlite3_finalize(s);
  }

  long long rekeyed = 0, merged = 0, batch = 0;
  int in_txn = (sqlite3_exec(h, "BEGIN IMMEDIATE", 0, 0, 0) == SQLITE_OK);
  for (size_t i = 0; i < nids; i++) {
    char *target = strdup(ids[i]);
    char *canon = NULL, *ja = NULL, *ro = NULL, *al = NULL; char ty[64];
    if (!get_ent(h, target, &canon, &ja, &ro, &al, ty, NULL)) { free(target); continue; } /* merged away */
    free(ja); free(ro); ja = ro = NULL;
    /* An identity key (法人番号, name+identifier) is not a fold of the
     * canonical: re-folding it would drop the identifier and merge the
     * namesakes it exists to keep apart. Its readings still refresh. */
    char *cur_key = es_entity_norm_key(h, target);
    char *key = is_identity_key(cur_key) ? cur_key : dup_norm(canon);
    if (key != cur_key) free(cur_key);

    /* Collision: the folded key is already held by another entity of the
     * same type. Merge, then carry on with the survivor — whose canonical
     * (and therefore key) may be the other one's, so recompute. Bounded:
     * each pass removes one entity, so it cannot loop. */
    for (int guard = 0; guard < 16; guard++) {
      char *other = key ? find_collision(h, ty, key, target) : NULL;
      if (!other) break;
      if (in_txn) { sqlite3_exec(h, "COMMIT", 0, 0, 0); in_txn = 0; }
      /* es_union_entities picks the survivor (union_order); carry on with
       * whichever of the two is still there. */
      char *surv = NULL;
      if (es_union_entities(db, target, other)) merged++;
      { char *probe = es_entity_norm_key(h, target);
        surv = strdup(probe ? target : other);
        free(probe); }
      free(other);
      free(target); target = surv;
      free(canon); free(al); free(key);
      canon = al = key = NULL;
      if (!get_ent(h, target, &canon, &ja, &ro, &al, ty, NULL)) break;
      free(ja); free(ro); ja = ro = NULL;
      cur_key = es_entity_norm_key(h, target);
      key = is_identity_key(cur_key) ? cur_key : dup_norm(canon);
      if (key != cur_key) free(cur_key);
    }
    if (!in_txn) in_txn = (sqlite3_exec(h, "BEGIN IMMEDIATE", 0, 0, 0) == SQLITE_OK);
    if (!canon || !key) { free(target); free(canon); free(al); free(key); continue; }

    compute_readings(canon, &ja, &ro);
    if (sqlite3_prepare_v2(h, "UPDATE entities SET norm_key=?2, name_ja=?3,"
        " name_romaji=?4 WHERE entity_id=?1", -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, target, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 2, key, -1, SQLITE_TRANSIENT);
      if (ja) sqlite3_bind_text(s, 3, ja, -1, SQLITE_TRANSIENT); else sqlite3_bind_null(s, 3);
      if (ro) sqlite3_bind_text(s, 4, ro, -1, SQLITE_TRANSIENT); else sqlite3_bind_null(s, 4);
      if (sqlite3_step(s) == SQLITE_DONE) rekeyed++;
      else fprintf(stderr, "[entity] re-key of %s failed: %s\n", target, sqlite3_errmsg(h));
      sqlite3_finalize(s);
    }
    write_entity_fts(h, target, ty, canon, ja, ro, al);
    free(target); free(canon); free(ja); free(ro); free(al); free(key);

    if (++batch % 500 == 0 && in_txn) {
      sqlite3_exec(h, "COMMIT", 0, 0, 0);
      in_txn = (sqlite3_exec(h, "BEGIN IMMEDIATE", 0, 0, 0) == SQLITE_OK);
    }
  }
  for (size_t i = 0; i < nids; i++) free(ids[i]);
  free(ids);

  if (!in_txn) in_txn = (sqlite3_exec(h, "BEGIN IMMEDIATE", 0, 0, 0) == SQLITE_OK);
  if (sqlite3_prepare_v2(h, "INSERT INTO entity_norm_state(k,v) VALUES('norm_version',?1)"
      " ON CONFLICT(k) DO UPDATE SET v=excluded.v", -1, &s, NULL) == SQLITE_OK) {
    char v[16]; snprintf(v, sizeof v, "%d", ENTITY_NORM_VERSION);
    sqlite3_bind_text(s, 1, v, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
  if (in_txn) sqlite3_exec(h, "COMMIT", 0, 0, 0);

  struct timeval tv1; gettimeofday(&tv1, NULL);
  double secs = (double)(tv1.tv_sec - tv0.tv_sec) + (double)(tv1.tv_usec - tv0.tv_usec) / 1e6;
  fprintf(stderr, "[entity] re-key done: %lld re-keyed, %lld merged (of %lld) in %.1fs\n",
          rekeyed, merged, total, secs);
  return (int)merged;
}
