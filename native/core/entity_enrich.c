/* core/entity_enrich.c — faithful port of entityExtractor.js (entities scope
 * of llmEnricher.js). SQL/constants verbatim. */
#include "entity_enrich.h"
#include "entitystore.h"
#include "entity_vec.h"
#include "entity_review.h"
#include "thresholds.h"
#include "prompts.h"
#include "llm_fault.h"
#include "../lib/jpnorm.h"
#include "../lib/vecindex.h"      /* vecindex_served_model: the judge's model */
#include "../third_party/sqlite3.h"
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lib/joenv.h"

/* ── grounding ───────────────────────────────────────────────────────────
 *
 * The model's values used to be stored as written, with a confidence mapped
 * from the model's own high/medium/low: nothing checked that the item said
 * them. With the grammar now admitting any script (grammars/
 * entity_extraction.gbnf), a translated, romanised or invented value would go
 * straight into the graph. A value is kept only if the item's own text holds
 * it (both sides folded the same way). */
static long g_ungrounded;

long entity_enrich_ungrounded(void) {
  return __atomic_load_n(&g_ungrounded, __ATOMIC_RELAXED);
}

/* copy without the separators a phone number is written with */
static char *phone_compact(const char *s) {
  char *o = malloc(strlen(s) + 1);
  if (!o) return NULL;
  size_t w = 0;
  for (; *s; s++)
    if (!strchr(" -.()", *s)) o[w++] = *s;
  o[w] = 0;
  return o;
}

int entity_value_grounded(const char *folded_text, const char *value,
                          const char *type) {
  if (!folded_text || !value) return 0;
  char *fv = jpnorm_fold_dup(value);
  if (!fv) return 0;
  int ok = 0;
  if (fv[0]) {
    ok = strstr(folded_text, fv) != NULL;
    if (!ok && type && !strcmp(type, "phone")) {
      char *ct = phone_compact(folded_text), *cv = phone_compact(fv);
      ok = ct && cv && cv[0] && strstr(ct, cv) != NULL;
      free(ct); free(cv);
    }
  }
  free(fv);
  return ok;
}

/* the item's whole text, folded: title, body and summary */
static char *item_text_folded(const char *title, const char *body,
                              const char *summary) {
  size_t L = (title ? strlen(title) : 0) + (body ? strlen(body) : 0) +
             (summary ? strlen(summary) : 0) + 4;
  char *raw = malloc(L);
  if (!raw) return NULL;
  snprintf(raw, L, "%s\n%s\n%s", title ? title : "", body ? body : "",
           summary ? summary : "");
  char *f = jpnorm_fold_dup(raw);
  free(raw);
  return f;
}


/* first balanced {...} -> cJSON (== llmClient completeJSON tolerance). */
static cJSON *extract_json(const char *raw) {
  if (!raw) return NULL;
  const char *s = strchr(raw, '{');
  if (!s) return NULL;
  int d = 0;
  for (const char *p = s; *p; p++) {
    if (*p == '{') d++;
    else if (*p == '}' && --d == 0) {
      char *sub = strndup(s, (size_t)(p - s + 1));
      cJSON *j = sub ? cJSON_Parse(sub) : NULL;
      free(sub);
      return j;
    }
  }
  return NULL;
}

/* entity_resolve_state (defined with the resolver below): the extractor's
 * oldest-first keyset lives in the same small table. */
static void  resolve_state_ensure(sqlite3 *h);
static char *state_get(sqlite3 *h, const char *k);
static void  state_set(sqlite3 *h, const char *k, const char *v);

/* MENTION CONFIDENCE FROM THE GROUNDING (2026-12-13), not from the model's
 * own high/medium/low label (a self-assessment nothing checked): a value the
 * item holds byte for byte is mention_prior_exact; one found only after
 * width/kana/case folding (or, for a phone, without its separators) is
 * mention_prior_folded. Both are priors in core/thresholds.c, not
 * measurements. */
static double mention_conf(const char *title, const char *body,
                           const char *summary, const char *value) {
  int exact = value && *value &&
              ((title && strstr(title, value)) || (body && strstr(body, value)) ||
               (summary && strstr(summary, value)));
  return threshold_get(exact ? "mention_prior_exact" : "mention_prior_folded");
}

static char *dupcol(sqlite3_stmt *s, int i) {
  const char *c = (const char *)sqlite3_column_text(s, i);
  return c ? strdup(c) : NULL;
}

/* The item's own 法人番号, when its properties state one (a corporate
 * registry record does): the identifier es_upsert_entity_ident keys the
 * company on. Only for a company named exactly as the item's title — the
 * record ABOUT that company — never for every company the text mentions. */
static int item_corp_number(const char *props_json, const char *title,
                            const char *value, char out[14]) {
  if (!props_json || !title || !value) return 0;
  char *ft = jpnorm_fold_dup(title), *fv = jpnorm_fold_dup(value);
  int same = ft && fv && fv[0] && !strcmp(ft, fv);
  free(ft); free(fv);
  if (!same) return 0;
  cJSON *p = cJSON_Parse(props_json);
  if (!cJSON_IsObject(p)) { cJSON_Delete(p); return 0; }
  static const char *const KEYS[] = { "corporate_number", "corporateNumber",
                                      "houjin_bangou", "法人番号", NULL };
  int ok = 0;
  for (int k = 0; KEYS[k] && !ok; k++) {
    const cJSON *v = cJSON_GetObjectItem(p, KEYS[k]);
    char num[32];
    if (cJSON_IsString(v)) ok = entity_corp_number(v->valuestring, out);
    else if (cJSON_IsNumber(v) && v->valuedouble >= 1e12 && v->valuedouble < 1e13) {
      snprintf(num, sizeof num, "%.0f", v->valuedouble);
      ok = entity_corp_number(num, out);
    }
  }
  cJSON_Delete(p);
  return ok;
}

typedef struct { char *uid,*src,*title,*body,*summary,*lang,*props,*fetched; } prow;

/* Every other call takes the OLDEST pending items instead of the newest, from
 * a persisted keyset (entity_resolve_state 'extract_old_at'/'extract_old_uid')
 * that wraps when it reaches the end. Newest-first alone meant a corpus that
 * grows faster than the extractor drains it never reached an old item. */
static unsigned g_extract_calls;

#define EXTRACT_SELECT \
  "SELECT i.uid,i.source_id,i.title,i.body,i.summary,i.language," \
  "i.properties,i.fetched_at" \
  " FROM intel_items i" \
  " LEFT JOIN entity_extraction_state st ON st.item_uid=i.uid" \
  " WHERE (st.item_uid IS NULL OR (st.extracted_at='' AND st.failed_count<5))" \
  "   AND (i.title IS NOT NULL OR i.body IS NOT NULL OR i.summary IS NOT NULL)" \
  /* The pipeline's own synthesis row: entities the MODEL wrote, which      \
   * extracted here would enter the entity graph as mentions in a           \
   * collected record. The run's real entities are already linked to it    \
   * by pipeline.c with their own provenance. */                            \
  "   AND (i.record_type IS NULL OR i.record_type <> 'osint_search_run')"

static long g_cliques_skipped;
long entity_enrich_cliques_skipped(void) {
  return __atomic_load_n(&g_cliques_skipped, __ATOMIC_RELAXED);
}
static long g_lists_at_cap;
long entity_enrich_lists_at_cap(void) {
  return __atomic_load_n(&g_lists_at_cap, __ATOMIC_RELAXED);
}

int entity_enrich_extract(db_handle *db, llm_client *llm, int batch) {
  sqlite3 *h = db->h;
  int TIMEOUT = jo_env_int_strict("LLM_TIMEOUT_MS", 30000, 1, INT_MAX);
  if (batch <= 0) batch = jo_env_int_strict("ENTITY_BACKFILL_BATCH", 50, 1, INT_MAX);
  /* The grammar admits ENTITY_EXTRACT_MAX entities; an object is up to ~120
   * tokens, so 1024 tokens cut a long list mid-object and the unparseable
   * answer was held against the item (retired after 5). */
  int max_tokens = jo_env_int_strict("JO_ENTITY_EXTRACT_MAX_TOKENS",
                                     ENTITY_EXTRACT_MAX_TOKENS, 256, 65536);

  /* fetch the pending batch first (== JS stmtPending.all), then close it
   * before doing the per-item writes. */
  prow *rows = calloc((size_t)batch, sizeof(prow));
  if (!rows) return 0;
  int nr = 0;
  sqlite3_stmt *s;
  int oldest = (__atomic_fetch_add(&g_extract_calls, 1, __ATOMIC_RELAXED) & 1u) != 0;
  char *wm_at = NULL, *wm_uid = NULL;
  if (oldest) {
    resolve_state_ensure(h);
    wm_at = state_get(h, "extract_old_at");
    wm_uid = state_get(h, "extract_old_uid");
  }
  int keyset = oldest && wm_at && wm_uid;
  /* (fetched_at, uid) > (?2, ?3) as a range on fetched_at the index can
   * seek to, so a lap does not rescan the items it already passed. */
  const char *sql = !oldest
    ? EXTRACT_SELECT " ORDER BY i.fetched_at DESC LIMIT ?1"
    : keyset
    ? EXTRACT_SELECT "   AND i.fetched_at >= ?2"
                     "   AND (i.fetched_at > ?2 OR i.uid > ?3)"
                     " ORDER BY i.fetched_at ASC, i.uid ASC LIMIT ?1"
    : EXTRACT_SELECT " ORDER BY i.fetched_at ASC, i.uid ASC LIMIT ?1";
  if (sqlite3_prepare_v2(h, sql, -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_int(s, 1, batch);
    if (keyset) {
      sqlite3_bind_text(s, 2, wm_at, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 3, wm_uid, -1, SQLITE_TRANSIENT);
    }
    while (nr < batch && sqlite3_step(s) == SQLITE_ROW) {
      rows[nr].uid     = dupcol(s, 0);
      rows[nr].src     = dupcol(s, 1);
      rows[nr].title   = dupcol(s, 2);
      rows[nr].body    = dupcol(s, 3);
      rows[nr].summary = dupcol(s, 4);
      rows[nr].lang    = dupcol(s, 5);
      rows[nr].props   = dupcol(s, 6);
      rows[nr].fetched = dupcol(s, 7);
      if (rows[nr].uid) nr++;
    }
    sqlite3_finalize(s);
  } else {
    /* A query that does not prepare read as "nothing pending" (attempted=0)
     * every tick; say why instead. */
    fprintf(stderr, "[entity-enrich] pending-items query failed: %s\n",
            sqlite3_errmsg(h));
  }
  free(wm_at); free(wm_uid);

  const char *grammar = grammar_load("entity_extraction");
  int processed = 0, failed = 0, deferred = 0;
  long grounded = 0, ungrounded = 0;
  int lists_capped = 0, cliques_skipped = 0;

  for (int r = 0; r < nr; r++) {
    prow *pr = &rows[r];
    char *prompt = prompt_entity_extraction(pr->title, pr->body, pr->summary,
                                            pr->lang, pr->src);
    long t0 = llm_fault_now_ms();
    char *raw = llm_complete(llm, prompt, grammar && *grammar ? grammar : NULL,
                             max_tokens, 0.1, TIMEOUT);
    long elapsed = llm_fault_now_ms() - t0;
    free(prompt);
    /* failed_count is a verdict on the ITEM, and an item at 5 is never
     * retried. A server that is down or timing out says nothing about the
     * item — counting it used to retire every item a llama-server restart
     * happened to be asked about — so a transport failure leaves this item
     * and the rest of the batch untouched for the next tick, and only an
     * answer the model actually gave (empty, unparseable, no entities array)
     * is held against the item. */
    if (!raw && llm_fault_is_transport(llm, elapsed, TIMEOUT)) {
      deferred = nr - r;
      fprintf(stderr, "[entity-enrich] LLM unreachable or timed out; %d item(s) "
                      "left for the next tick, not counted as failures\n",
              deferred);
      break;
    }
    cJSON *out = extract_json(raw);
    free(raw);
    cJSON *list = out ? cJSON_GetObjectItem(out, "entities") : NULL;
    if (!list || !cJSON_IsArray(list)) {
      if (out) cJSON_Delete(out);
      if (sqlite3_prepare_v2(h,
          "INSERT INTO entity_extraction_state"
          " (item_uid,extracted_at,extractor_version,failed_count)"
          " VALUES (?1,'',1,1) ON CONFLICT(item_uid) DO UPDATE SET"
          " failed_count=failed_count+1, extracted_at=''",
          -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_text(s, 1, pr->uid, -1, SQLITE_TRANSIENT);
        sqlite3_step(s); sqlite3_finalize(s);
      }
      failed++;
      continue;
    }

    char *folded = item_text_folded(pr->title, pr->body, pr->summary);
    if (!folded) {                  /* out of memory: try the item next tick */
      cJSON_Delete(out);
      deferred = nr - r;
      fprintf(stderr, "[entity-enrich] out of memory folding %s; %d item(s) "
                      "left for the next tick\n", pr->uid, deferred);
      break;
    }
    /* The grammar's ceiling reached: the model may have had more to name.
     * Counted and logged, never silent (entity_enrich_lists_at_cap). */
    if (cJSON_GetArraySize(list) >= ENTITY_EXTRACT_MAX) {
      lists_capped++;
      __atomic_add_fetch(&g_lists_at_cap, 1, __ATOMIC_RELAXED);
      fprintf(stderr, "[entity-enrich] %s: the model named %d entities, the "
                      "grammar's maximum; any further ones were not extracted\n",
              pr->uid, ENTITY_EXTRACT_MAX);
    }
    sqlite3_exec(h, "BEGIN", 0, 0, 0);
    char **ids = NULL; int nids = 0, cids = 0;
    cJSON *ent;
    cJSON_ArrayForEach(ent, list) {
      cJSON *ev = cJSON_GetObjectItem(ent, "value");
      cJSON *et = cJSON_GetObjectItem(ent, "type");
      if (!cJSON_IsString(ev) || !ev->valuestring[0] ||
          !cJSON_IsString(et) || !et->valuestring[0]) continue;
      if (!entity_value_grounded(folded, ev->valuestring, et->valuestring)) {
        ungrounded++;
        __atomic_add_fetch(&g_ungrounded, 1, __ATOMIC_RELAXED);
        continue;
      }
      grounded++;
      char jcn[14];
      int has_jcn = item_corp_number(pr->props, pr->title, ev->valuestring, jcn);
      char *id = es_upsert_entity_ident(db, et->valuestring, ev->valuestring,
                                        has_jcn ? jcn : NULL, NULL);
      if (!id) continue;
      es_add_mention(db, id, pr->uid, pr->src, ev->valuestring, "body",
                     mention_conf(pr->title, pr->body, pr->summary, ev->valuestring),
                     "ner-llm");
      int dup = 0;
      for (int k = 0; k < nids; k++) if (!strcmp(ids[k], id)) { dup = 1; break; }
      if (dup) { free(id); continue; }
      /* `ids = realloc(ids, ...)` followed by `ids[nids++]` on the next line
       * leaks the old block and writes through NULL when the grow fails.
       * Realloc into a temp, and on failure stop collecting rather than
       * corrupting: the entity itself is already upserted and its mention
       * already recorded, only the co_mention edges below are affected. */
      if (nids == cids) {
        int ncap = cids ? cids * 2 : 16;
        char **nv = realloc(ids, sizeof(char *) * (size_t)ncap);
        if (!nv) {
          fprintf(stderr, "[entity-enrich] out of memory after %d entit(ies) "
                          "on %s; co_mention edges for the rest are skipped\n",
                  nids, pr->uid);
          free(id);
          break;
        }
        ids = nv; cids = ncap;
      }
      ids[nids++] = id;
    }
    /* co_mention edges among distinct entities in the same item: ONE edge per
     * unordered pair, written in canonical order (smaller id first) so A-B
     * and B-A are one edge, at the co_mention prior (weight below 1: being
     * named in the same text is weak evidence; a second item raises it by
     * noisy-OR, the item being the origin). An item naming more than
     * co_mention_max_entities gets no clique at all — a directory or a list
     * page would otherwise tie every name on it to every other — and that is
     * counted (entity_enrich_cliques_skipped) and logged. */
    int clique_max = jo_env_int_strict("JO_CO_MENTION_MAX_ENTITIES",
                                       CO_MENTION_MAX_ENTITIES, 2, 10000);
    if (nids > clique_max) {
      cliques_skipped++;
      __atomic_add_fetch(&g_cliques_skipped, 1, __ATOMIC_RELAXED);
      fprintf(stderr, "[entity-enrich] %s: %d entities, over %d; no co_mention "
                      "edges written for this item\n", pr->uid, nids, clique_max);
    } else {
      double w = threshold_get("edge_prior_co_mention");
      for (int a = 0; a < nids; a++)
        for (int b = a + 1; b < nids; b++) {
          int lo = strcmp(ids[a], ids[b]) < 0;
          es_add_relationship_from(db, lo ? ids[a] : ids[b], lo ? ids[b] : ids[a],
                                   "co_mention", w, pr->uid, pr->uid);
        }
    }
    for (int k = 0; k < nids; k++) free(ids[k]);
    free(ids);
    free(folded);
    if (sqlite3_prepare_v2(h,
        "INSERT OR REPLACE INTO entity_extraction_state"
        " (item_uid,extracted_at,extractor_version,failed_count)"
        " VALUES (?1,datetime('now'),1,0)", -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, pr->uid, -1, SQLITE_TRANSIENT);
      sqlite3_step(s); sqlite3_finalize(s);
    }
    /* `processed` is this function's return value and its log line. Everything
     * counted by it — the entities, the mentions, the co_mention edges and the
     * extraction-state row — is inside this transaction, so a discarded COMMIT
     * result meant counting an item whose work rolled back. It will be picked
     * up again next pass (extracted_at was never written), which is correct;
     * claiming it now is not. */
    if (sqlite3_exec(h, "COMMIT", 0, 0, 0) != SQLITE_OK) {
      fprintf(stderr, "[entity-enrich] COMMIT failed for %s: %s — the "
                      "extraction was discarded and will be retried\n",
              pr->uid, sqlite3_errmsg(h));
      sqlite3_exec(h, "ROLLBACK", 0, 0, 0);
      cJSON_Delete(out);
      failed++;
      continue;
    }
    cJSON_Delete(out);
    processed++;
  }

  /* The oldest-first keyset moves past every item this call reached (a
   * deferred tail is met again next lap or by a newest-first call), and wraps
   * to the start when a window came back short: the end was reached. */
  if (oldest) {
    int reached = nr - deferred;
    if (nr < batch && deferred == 0) {
      state_set(h, "extract_old_at", NULL);
      state_set(h, "extract_old_uid", NULL);
    } else if (reached > 0 && rows[reached - 1].fetched) {
      state_set(h, "extract_old_at", rows[reached - 1].fetched);
      state_set(h, "extract_old_uid", rows[reached - 1].uid);
    }
  }
  for (int r = 0; r < nr; r++) {
    free(rows[r].uid); free(rows[r].src); free(rows[r].title);
    free(rows[r].body); free(rows[r].summary); free(rows[r].lang);
    free(rows[r].props); free(rows[r].fetched);
  }
  free(rows);
  /* ungrounded: values the model gave that the item's text does not hold,
   * dropped (see entity_value_grounded) */
  fprintf(stderr, "[entity-enrich] extract (%s): attempted=%d processed=%d "
                  "failed=%d deferred=%d values_kept=%ld values_ungrounded=%ld "
                  "lists_at_cap=%d cliques_skipped=%d\n",
          oldest ? "oldest-first" : "newest-first",
          nr - deferred, processed, failed, deferred, grounded, ungrounded,
          lists_capped, cliques_skipped);
  return processed;
}

/* ── candidate pairs ─────────────────────────────────────────────────────
 *
 * The port's candidate SQL was a bare self-join on substr(norm_key,1,4) with
 * LIMIT and no ORDER BY and no exclusion of pairs already decided. Three
 * consequences, all silent:
 *   - every tick re-read the SAME first batch*4 pairs (SQLite's join order),
 *     and es_merge_pair_exists() then skipped the decided ones — so once those
 *     were decided the tick attempted nothing, forever, while undecided pairs
 *     further down the join were never reached;
 *   - which pairs came first was whatever the planner chose, not the entities
 *     that matter (the most-mentioned);
 *   - a pair the model could not answer stayed at the head and was re-asked
 *     every tick.
 *
 * Now: the walk is driven by e1 in (mention_count DESC, entity_id) order and,
 * within one e1, by e2.entity_id; decided pairs are excluded IN the query
 * (NOT EXISTS entity_merges); and a keyset (e1's mention_count + id, the last
 * e2 id) persisted in entity_resolve_state advances past every pair ATTEMPTED,
 * answered or not, and wraps to the top when the walk reaches the end. An
 * unanswered pair is therefore re-asked on the next lap, not the next tick.
 * mention_count moves between ticks, so the order is a lap's order, not an
 * invariant: an entity whose count crosses the cursor is met next lap.
 *
 * Each unordered pair is met once per lap, from the side the walk reaches
 * first (e2 is restricted to entities later in the walk order), and is
 * oriented (min id, max id) — the orientation entity_merges has always been
 * written in. */
#define RESOLVE_TYPES "('person','company','address')"
/* e1 rows looked at per tick, paired or not, so a tick over a graph where
 * nothing pairs is bounded; the cursor keeps the remainder for next tick. */
#define RESOLVE_MAX_E1_WALK 5000

/* cos is the vector arm's similarity (-1 for a prefix pair); vsave is the
 * vector-arm cursor that is safe to persist once this pair was attempted. */
typedef struct { char *a,*b,*ty,*ca,*cb; double cos; char *vsave; } pair;
typedef struct { pair *v; int n, cap; } pairs;

static void resolve_state_ensure(sqlite3 *h) {
  sqlite3_exec(h, "CREATE TABLE IF NOT EXISTS entity_resolve_state"
                  " (k TEXT PRIMARY KEY, v TEXT)", 0, 0, 0);
  /* The walk's ORDER BY; without it every tick sorts the whole table. */
  sqlite3_exec(h, "CREATE INDEX IF NOT EXISTS idx_entities_resolve_walk"
                  " ON entities(mention_count DESC, entity_id)", 0, 0, 0);
}

static char *state_get(sqlite3 *h, const char *k) {
  sqlite3_stmt *s; char *v = NULL;
  if (sqlite3_prepare_v2(h, "SELECT v FROM entity_resolve_state WHERE k=?1",
                         -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, k, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) v = dupcol(s, 0);
    sqlite3_finalize(s);
  }
  return v;
}

static void state_set(sqlite3 *h, const char *k, const char *v) {
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h, "INSERT INTO entity_resolve_state(k,v) VALUES(?1,?2)"
      " ON CONFLICT(k) DO UPDATE SET v=excluded.v", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, k, -1, SQLITE_TRANSIENT);
    if (v) sqlite3_bind_text(s, 2, v, -1, SQLITE_TRANSIENT);
    else   sqlite3_bind_null(s, 2);
    sqlite3_step(s);
    sqlite3_finalize(s);
  }
}

/* Self-assigning realloc dereferenced two lines later: on failure the old
 * block leaks and the write goes through NULL. NULL = out of memory. */
static pair *pairs_push(pairs *p) {
  if (p->n == p->cap) {
    int ncap = p->cap ? p->cap * 2 : 64;
    pair *nv = realloc(p->v, sizeof(pair) * (size_t)ncap);
    if (!nv) return NULL;
    p->v = nv; p->cap = ncap;
  }
  pair *x = &p->v[p->n++];
  memset(x, 0, sizeof *x);
  return x;
}

static int pairs_has(const pairs *p, const char *a, const char *b) {
  for (int i = 0; i < p->n; i++)
    if (!strcmp(p->v[i].a, a) && !strcmp(p->v[i].b, b)) return 1;
  return 0;
}

static void pairs_free(pairs *p) {
  for (int i = 0; i < p->n; i++) {
    free(p->v[i].a); free(p->v[i].b); free(p->v[i].ty);
    free(p->v[i].ca); free(p->v[i].cb); free(p->v[i].vsave);
  }
  free(p->v);
  p->v = NULL; p->n = p->cap = 0;
}

/* Where a pair sits in the walk: the cursor value that, once saved, means
 * "everything up to and including this pair was attempted". */
typedef struct { long long mc; char *e1, *after; } walk_pos;
static void pos_free(walk_pos *w) { free(w->e1); free(w->after); w->e1 = w->after = NULL; }

/* Up to `want` undecided prefix-sharing pairs from the cursor on. pos[i] is
 * pair i's walk position. Returns 1 when the walk reached the end of the
 * entities (the caller wraps the cursor), else 0. */
static int collect_prefix_pairs(sqlite3 *h, int want, pairs *out, walk_pos *pos) {
  char *cmc = state_get(h, "prefix_mc"), *cid = state_get(h, "prefix_e1"),
       *caf = state_get(h, "prefix_after");
  long long mc = cmc ? atoll(cmc) : -1;
  int have_cursor = (cmc && cid);
  int reached_end = 0;
  sqlite3_stmt *e1 = NULL, *e2 = NULL;
  if (sqlite3_prepare_v2(h,
      "SELECT entity_id,type,canonical,norm_key,mention_count FROM entities"
      " WHERE type IN " RESOLVE_TYPES
      "   AND (?1=0 OR mention_count<?2 OR (mention_count=?2 AND entity_id>=?3))"
      " ORDER BY mention_count DESC, entity_id LIMIT ?4", -1, &e1, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
      "SELECT e2.entity_id,e2.canonical FROM entities e2"
      " WHERE e2.type=?1 AND e2.entity_id<>?2"
      /* the range rides idx (type, norm_key); the substr equality keeps the
       * port's exact semantics for a norm_key shorter than 4 characters */
      "   AND e2.norm_key>=substr(?3,1,4) AND e2.norm_key<substr(?3,1,4)||char(1114111)"
      "   AND substr(e2.norm_key,1,4)=substr(?3,1,4)"
      "   AND e2.entity_id>?4"
      /* only partners LATER in the walk order, so an unordered pair is met
       * once per lap, from its higher-ranked side — an unanswered pair met
       * again from the other side would be re-asked within the same lap */
      "   AND (e2.mention_count<?6 OR (e2.mention_count=?6 AND e2.entity_id>?2))"
      "   AND NOT EXISTS (SELECT 1 FROM entity_merges m"
      "        WHERE m.entity_a=min(?2,e2.entity_id) AND m.entity_b=max(?2,e2.entity_id))"
      " ORDER BY e2.entity_id LIMIT ?5", -1, &e2, NULL) != SQLITE_OK) {
    fprintf(stderr, "[entity-enrich] candidate SQL: %s\n", sqlite3_errmsg(h));
    sqlite3_finalize(e1); sqlite3_finalize(e2);
    free(cmc); free(cid); free(caf);
    return 0;
  }
  sqlite3_bind_int(e1, 1, have_cursor);
  sqlite3_bind_int64(e1, 2, mc);
  sqlite3_bind_text(e1, 3, cid ? cid : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(e1, 4, RESOLVE_MAX_E1_WALK);
  int walked = 0, rc = SQLITE_ROW;
  while (out->n < want && (rc = sqlite3_step(e1)) == SQLITE_ROW) {
    walked++;
    const char *id = (const char *)sqlite3_column_text(e1, 0);
    long long emc = sqlite3_column_int64(e1, 4);
    /* only the cursor's own e1 resumes after an e2; every later e1 starts
     * from its first partner */
    const char *after = (have_cursor && cid && !strcmp(id, cid) && caf) ? caf : "";
    sqlite3_reset(e2);
    sqlite3_bind_text(e2, 1, (const char *)sqlite3_column_text(e1, 1), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(e2, 2, id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(e2, 3, (const char *)sqlite3_column_text(e1, 3), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(e2, 4, after, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(e2, 5, want - out->n);
    sqlite3_bind_int64(e2, 6, emc);
    while (out->n < want && sqlite3_step(e2) == SQLITE_ROW) {
      const char *bid = (const char *)sqlite3_column_text(e2, 0);
      const char *bca = (const char *)sqlite3_column_text(e2, 1);
      const char *eca = (const char *)sqlite3_column_text(e1, 2);
      int lo = strcmp(id, bid) < 0;
      const char *a = lo ? id : bid, *b = lo ? bid : id;
      /* met from both sides in one tick: once is enough, but the position
       * still advances past it */
      int dup = pairs_has(out, a, b);
      pair *p = dup ? NULL : pairs_push(out);
      if (!dup && !p) {
        fprintf(stderr, "[entity-enrich] out of memory after %d candidate "
                        "pair(s); resolving only those\n", out->n);
        goto done;
      }
      if (p) {
        p->a = strdup(a); p->b = strdup(b);
        p->ty = dupcol(e1, 1);
        p->ca = strdup(lo ? eca : bca); p->cb = strdup(lo ? bca : eca);
        p->cos = -1;
        walk_pos *w = &pos[out->n - 1];
        w->mc = emc; w->e1 = strdup(id); w->after = strdup(bid);
      }
    }
  }
  /* `while (step() == ROW)` cannot tell DONE from IOERR/CORRUPT/BUSY/
   * INTERRUPT. A short candidate list is not wrong output — the cursor has
   * not moved past what was not read — but it is less work than claimed. */
  if (out->n < want) {
    if (rc == SQLITE_DONE && walked < RESOLVE_MAX_E1_WALK) reached_end = 1;
    else if (rc != SQLITE_DONE && rc != SQLITE_ROW)
      fprintf(stderr, "[entity-enrich] candidate pair scan interrupted after "
                      "%d pair(s): %s\n", out->n, sqlite3_errmsg(h));
  }
done:
  sqlite3_finalize(e1); sqlite3_finalize(e2);
  free(cmc); free(cid); free(caf);
  return reached_end;
}

static void save_prefix_cursor(sqlite3 *h, const walk_pos *w) {
  char mc[32];
  snprintf(mc, sizeof mc, "%lld", w->mc);
  state_set(h, "prefix_mc", mc);
  state_set(h, "prefix_e1", w->e1);
  state_set(h, "prefix_after", w->after);
}

static void reset_prefix_cursor(sqlite3 *h) {
  sqlite3_exec(h, "DELETE FROM entity_resolve_state WHERE k LIKE 'prefix_%'", 0, 0, 0);
}

/* ── the vector arm ──────────────────────────────────────────────────────
 *
 * A prefix never pairs トヨタ自動車 with "Toyota Motor". entity_vec (core/
 * entity_vec.h) holds each entity's "canonical (romaji)" vector; an entity's
 * stored neighbours of the same type and scope with cosine >=
 * entity_vec_cos_floor() become candidates for the SAME judge. Nothing about
 * the decision changes: a vector neighbour is a question, recorded as same=0
 * when the judge says so, and merged only by entity_merge_decide()
 * (core/entity_review.h): a shared exact identifier, else the review queue.
 *
 * Its own keyset (entity_resolve_state 'vec_after', by entity_id) walks the
 * entities that have a vector. An entity's candidates are taken whole or not
 * at all (except the first of a tick, so a tick always progresses), and the
 * cursor moves past an entity only once its last pair was attempted.
 * Neighbour lists are not symmetric, so an undecided pair can be met from
 * both sides in one lap — at most twice, and only while the judge has not
 * answered it. */
#define RESOLVE_VEC_MAX_WALK 500

static char *canonical_of(sqlite3 *h, const char *id) {
  sqlite3_stmt *s; char *c = NULL;
  if (sqlite3_prepare_v2(h, "SELECT canonical FROM entities WHERE entity_id=?1",
                         -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) c = dupcol(s, 0);
    sqlite3_finalize(s);
  }
  return c;
}

/* Appends up to `want` vector pairs to `out`. *walk_last gets the last entity
 * whose candidates were all handed over (malloc'd, NULL if none); returns 1
 * when the walk reached the end of the index. */
static int collect_vector_pairs(db_handle *db, int want, pairs *out,
                                char **walk_last) {
  sqlite3 *h = db->h;
  *walk_last = NULL;
  char *after = state_get(h, "vec_after");
  char *prev = strdup(after ? after : "");
  double floor = entity_vec_cos_floor();
  int reached_end = 0, walked = 0, rc = SQLITE_ROW, start = out->n;
  want += out->n;
  sqlite3_stmt *q;
  if (sqlite3_prepare_v2(h,
      "SELECT e.entity_id,e.type,COALESCE(e.tenant_id,''),e.canonical"
      " FROM entity_vec_done d JOIN entities e ON e.entity_id=d.entity_id"
      " WHERE e.type IN " RESOLVE_TYPES " AND d.entity_id>?1"
      " ORDER BY d.entity_id LIMIT ?2", -1, &q, NULL) != SQLITE_OK) {
    free(after); free(prev);
    return 0;
  }
  sqlite3_bind_text(q, 1, after ? after : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(q, 2, RESOLVE_VEC_MAX_WALK);
  while (out->n < want && (rc = sqlite3_step(q)) == SQLITE_ROW) {
    walked++;
    const char *id  = (const char *)sqlite3_column_text(q, 0);
    const char *ty  = (const char *)sqlite3_column_text(q, 1);
    const char *eca = (const char *)sqlite3_column_text(q, 3);
    entity_nb *nb = NULL;
    int nn = entity_vec_neighbours(db, id, ty,
                                   (const char *)sqlite3_column_text(q, 2),
                                   ENTITY_VEC_K, floor, &nb);
    int fresh[ENTITY_VEC_K], nf = 0;
    for (int i = 0; i < nn && nf < ENTITY_VEC_K; i++) {
      int lo = strcmp(id, nb[i].entity_id) < 0;
      const char *a = lo ? id : nb[i].entity_id, *b = lo ? nb[i].entity_id : id;
      if (es_merge_pair_exists(db, a, b) || pairs_has(out, a, b)) continue;
      fresh[nf++] = i;
    }
    if (nf > 0 && out->n > start && out->n + nf > want) {
      entity_nb_free(nb, nn > 0 ? nn : 0);
      break;                            /* this entity waits for next tick */
    }
    for (int j = 0; j < nf && out->n < want; j++) {
      entity_nb *x = &nb[fresh[j]];
      int lo = strcmp(id, x->entity_id) < 0;
      char *cb = canonical_of(h, x->entity_id);
      if (!cb) continue;                /* folded away since it was indexed */
      pair *p = pairs_push(out);
      if (!p) { free(cb); break; }
      p->a  = strdup(lo ? id : x->entity_id);
      p->b  = strdup(lo ? x->entity_id : id);
      p->ty = strdup(ty);
      p->ca = lo ? strdup(eca) : cb;
      p->cb = lo ? cb : strdup(eca);
      p->cos = x->cos;
      /* the entity's last pair carries the entity as the cursor; the others
       * carry the cursor from before it */
      p->vsave = strdup((j == nf - 1 || out->n == want) ? id : prev);
    }
    entity_nb_free(nb, nn > 0 ? nn : 0);
    free(prev);
    prev = strdup(id);
    free(*walk_last);
    *walk_last = strdup(id);
  }
  if (out->n < want && rc == SQLITE_DONE && walked < RESOLVE_VEC_MAX_WALK)
    reached_end = 1;
  sqlite3_finalize(q);
  free(after); free(prev);
  return reached_end;
}

int entity_enrich_resolve(db_handle *db, llm_client *llm, int batch) {
  sqlite3 *h = db->h;
  int TIMEOUT = jo_env_int_strict("LLM_TIMEOUT_MS", 30000, 1, INT_MAX);
  if (batch <= 0) batch = jo_env_int_strict("ENTITY_RESOLVE_BATCH", 40, 1, INT_MAX);
  resolve_state_ensure(h);

  pairs ps = {0};
  walk_pos *pos = calloc((size_t)batch, sizeof *pos);
  if (!pos) return 0;
  /* Vector pairs first, up to half the judge budget, so a graph with a long
   * prefix backlog still gets its cross-script pairs asked; the prefix arm
   * takes everything the vector arm left. pos[] is indexed by pair index. */
  char *vec_walk_last = NULL;
  int vec_end = 0;
  if (entity_vec_ready(db))
    vec_end = collect_vector_pairs(db, batch / 2 > 0 ? batch / 2 : 1, &ps,
                                   &vec_walk_last);
  int n_vec = ps.n;
  int reached_end = collect_prefix_pairs(h, batch, &ps, pos);
  int n_prefix = ps.n - n_vec;

  sqlite3_stmt *s;
  /* The verdict is constrained ({same, confidence, reason}); it used to be a
   * raw completion whose first {...} was parsed. */
  const char *dgram = grammar_load("entity_dedup");
  /* Which model gave the verdicts: kept with every queued pair, so verdicts
   * of two models are never read as one. "" when it cannot be read. */
  char model[256] = "";
  if (ps.n > 0 &&
      vecindex_served_model(llm->http, llm->base_url, model, sizeof model) != 0)
    model[0] = 0;
  double vmin = threshold_get("entity_merge_verdict_min");
  int queued = 0, rejected = 0, merged = 0;
  int attempted = 0, decided = 0, deferred = 0, last_attempted = -1;
  for (int i = 0; i < ps.n && attempted < batch; i++) {
    if (es_merge_pair_exists(db, ps.v[i].a, ps.v[i].b)) { last_attempted = i; continue; }
    if (merged > 0) {           /* folded away by a merge earlier this tick */
      char *ca = canonical_of(h, ps.v[i].a), *cb = canonical_of(h, ps.v[i].b);
      int gone = !ca || !cb;
      free(ca); free(cb);
      if (gone) { last_attempted = i; continue; }
    }
    char *pr = prompt_entity_dedup(ps.v[i].ty, ps.v[i].ca, ps.v[i].cb);
    long t0 = llm_fault_now_ms();
    char *raw = llm_complete(llm, pr, dgram && *dgram ? dgram : NULL, 512, 0.2,
                             TIMEOUT);
    long elapsed = llm_fault_now_ms() - t0;
    free(pr);
    /* An outage says nothing about the pair: stop, and leave the cursor
     * BEFORE it so the next tick asks it again (extract does the same). */
    if (!raw && llm_fault_is_transport(llm, elapsed, TIMEOUT)) {
      deferred = ps.n - i;
      break;
    }
    attempted++;
    last_attempted = i;
    cJSON *out = extract_json(raw);
    free(raw);
    cJSON *sm = out ? cJSON_GetObjectItem(out, "same") : NULL;
    cJSON *cf = out ? cJSON_GetObjectItem(out, "confidence") : NULL;
    if (sm && cJSON_IsBool(sm) && cf && cJSON_IsNumber(cf)) {
      cJSON *rs = cJSON_GetObjectItem(out, "reason");
      const char *reason = (rs && cJSON_IsString(rs)) ? rs->valuestring : NULL;
      es_record_merge(db, ps.v[i].a, ps.v[i].b, cJSON_IsTrue(sm),
                      cf->valuedouble, reason);
      decided++;
      /* decided now, with the model that answered */
      if (cJSON_IsTrue(sm) && cf->valuedouble >= vmin) {
        entity_decision d = entity_merge_decide(db, ps.v[i].a, ps.v[i].b,
                                                cf->valuedouble, reason, model);
        if (d == ENTITY_DECIDE_MERGED) merged++;
        else if (d == ENTITY_DECIDE_QUEUED) queued++;
        else if (d == ENTITY_DECIDE_REJECTED) rejected++;
      }
    }
    if (out) cJSON_Delete(out);
  }
  /* Advance past every pair attempted (answered or not). The walk wraps only
   * when it reached the end AND every pair it handed over was attempted.
   * Pairs are attempted in index order: vector pairs [0,n_vec), then prefix
   * pairs [n_vec, ps.n). */
  if (last_attempted >= n_vec) {
    if (reached_end && last_attempted == ps.n - 1) reset_prefix_cursor(h);
    else save_prefix_cursor(h, &pos[last_attempted]);
  } else if (reached_end && n_prefix == 0) {
    reset_prefix_cursor(h);
  }
  if (n_vec == 0 || last_attempted >= n_vec - 1) {
    /* every vector pair handed over was attempted (or there were none and
     * the walk only passed entities without candidates) */
    if (vec_end) state_set(h, "vec_after", NULL);
    else if (vec_walk_last) state_set(h, "vec_after", vec_walk_last);
  } else if (last_attempted >= 0) {
    state_set(h, "vec_after", ps.v[last_attempted].vsave);
  }
  for (int i = 0; i < batch; i++) pos_free(&pos[i]);
  free(pos);
  free(vec_walk_last);
  pairs_free(&ps);
  if (deferred)
    fprintf(stderr, "[entity-enrich] LLM unreachable or timed out; %d candidate "
                    "pair(s) left for the next tick\n", deferred);
  if (n_vec)
    fprintf(stderr, "[entity-enrich] candidates: %d by name vector (cos >= %.2f), "
                    "%d by norm_key prefix\n", n_vec, entity_vec_cos_floor(),
            n_prefix);

  /* The other confident verdicts: ones recorded before this rule (the union
   * pass used to merge every same=1 at >= 0.7 on the judge's word alone) and
   * pairs still pending review, whose corroboration may have arrived since.
   * Each goes through the same decision; a pair a person (or the 法人番号
   * check) has closed is not revisited. A verdict from before the queue
   * carries no model: it is queued with model "" (unknown). Collected first,
   * because a merge rewrites entity_merges' neighbourhood. */
  entity_review_ensure(db);
  if (sqlite3_prepare_v2(h,
      "SELECT m.entity_a,m.entity_b,m.confidence,m.reason,r.model"
      " FROM entity_merges m LEFT JOIN entity_merge_review r"
      "   ON r.entity_a=m.entity_a AND r.entity_b=m.entity_b"
      " WHERE m.same=1 AND m.confidence>=?1"
      "   AND (r.status IS NULL OR r.status='pending')", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_double(s, 1, vmin);
    typedef struct { char *a, *b, *reason, *model; double conf; } cand;
    cand *cv = NULL; int nc = 0, cc = 0;
    while (sqlite3_step(s) == SQLITE_ROW) {
      if (nc == cc) {
        int ncap = cc ? cc * 2 : 16;
        cand *nv = realloc(cv, (size_t)ncap * sizeof *cv);
        if (!nv) {
          fprintf(stderr, "[entity-enrich] out of memory after %d stored "
                          "verdict(s); the rest are decided next tick\n", nc);
          break;
        }
        cv = nv; cc = ncap;
      }
      cv[nc].a = dupcol(s, 0);
      cv[nc].b = dupcol(s, 1);
      cv[nc].conf = sqlite3_column_double(s, 2);
      cv[nc].reason = dupcol(s, 3);
      cv[nc].model = dupcol(s, 4);
      nc++;
    }
    sqlite3_finalize(s);
    for (int k = 0; k < nc; k++) {
      if (cv[k].a && cv[k].b) {
        entity_decision d = entity_merge_decide(db, cv[k].a, cv[k].b, cv[k].conf,
                                                cv[k].reason, cv[k].model);
        if (d == ENTITY_DECIDE_MERGED) merged++;
        else if (d == ENTITY_DECIDE_REJECTED) rejected++;
      }
      free(cv[k].a); free(cv[k].b); free(cv[k].reason); free(cv[k].model);
    }
    free(cv);
  }
  fprintf(stderr, "[entity-enrich] resolve: attempted=%d decided=%d merged=%d "
                  "(shared identifier) queued_for_review=%d rejected=%d "
                  "(different 法人番号)\n",
          attempted, decided, merged, queued, rejected);
  return merged;
}

int entity_enrich_run(db_handle *db, llm_client *llm) {
  entity_enrich_extract(db, llm, 0);
  entity_enrich_resolve(db, llm, 0);
  return 0;
}
