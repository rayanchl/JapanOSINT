/* core/translate.c — JA→EN machine translation at ingest + the English half
 * of FTS. See translate.h for the design rationale (why the English text goes
 * into the existing `keywords` FTS column instead of new FTS columns, why the
 * rowid watermark exists, and the language-detection threshold). This file is
 * the mechanics. */
#include "translate.h"
#include "fts.h"
#include "progress.h"
#include "prompts.h"
#include "llm_fault.h"      /* a transport failure is not the item's fault */
#include "llmcache.h"       /* llmcache_model: the served model, recorded */
#include "../lib/utf8.h"
#include "../lib/vecindex.h"
#include "embed_pod.h"
#include "../source.h"
#include "../third_party/sqlite3.h"
#include "../third_party/cJSON.h"
#include <openssl/rand.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "lib/joenv.h"
#include "../lib/joclock.h"

/* ── small shared helpers (same idioms as core/alertsapi.c) ─────────────── */

static void uuid4(char out[37]) {
  unsigned char b[16];
  RAND_bytes(b, 16);
  b[6] = (b[6] & 0x0F) | 0x40; b[8] = (b[8] & 0x3F) | 0x80;
  snprintf(out, 37,
    "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
    b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],
    b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]);
}

static const char *ctext(sqlite3_stmt *s, int i) {
  return sqlite3_column_type(s, i) == SQLITE_NULL
           ? NULL : (const char *)sqlite3_column_text(s, i);
}

static char *dupcol(sqlite3_stmt *s, int i) {
  const char *c = ctext(s, i);
  return c ? strdup(c) : NULL;
}

static char *err_env(int *st, int code, const char *msg) {
  if (st) *st = code;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", msg);
  char *j = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return j;
}


/* Engine label written into the response so the UI can say WHAT translated
 * this, not merely that a machine did: the served model recorded on the row
 * when it was translated (intel_items.translated_by). It used to be the
 * LLM_MODEL env name at READ time — neither the served model nor, after a
 * model swap, the one that translated. Rows translated before the column
 * existed, or when the server did not say, are "unknown". */
static const char *engine_id(const char *translated_by) {
  return (translated_by && *translated_by) ? translated_by : "unknown";
}

/* first balanced {...} → cJSON. Same tolerance as entity_enrich.c's
 * extract_json: models prepend prose to JSON often enough that a strict parse
 * of the whole completion throws away good translations. */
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

/* ── UTF-8 + language detection ─────────────────────────────────────────── */

/* The decoder is lib/utf8.h's — the copy that used to live here assumed
 * well-formed input and read up to three bytes past the allocation on a
 * truncated tail. */

/* Identical range set to core/fts.c fts_has_japanese (jpTokenizer.js JP_RE).
 * fts.h only exposes a boolean; the detector needs a count, hence the copy. */
static int cp_is_jp(unsigned cp) {
  return (cp >= 0x3040 && cp <= 0x309F) || (cp >= 0x30A0 && cp <= 0x30FF) ||
         (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
         (cp >= 0xFF66 && cp <= 0xFF9F);
}

/* Digits, punctuation, whitespace and symbols are counted in NEITHER bucket:
 * the ratio is CJK share of letter mass, so a Japanese table of figures is
 * not diluted into "English" by its numbers. */
static void cp_counts(const char *s, long *cjk, long *latin) {
  if (!s) return;
  const unsigned char *p = (const unsigned char *)s;
  while (*p) {
    int adv;
    unsigned cp = utf8_decode(p, &adv);
    if (cp_is_jp(cp)) (*cjk)++;
    else if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) (*latin)++;
    p += adv;
  }
}

static int lang_says_ja(const char *language) {
  if (!language) return 0;
  return (language[0] == 'j' || language[0] == 'J') &&
         (language[1] == 'a' || language[1] == 'A');
}

/* THE DETECTOR. Returns 1 if this item should be treated as Japanese.
 *
 * Rule, over the concatenation of title+summary+body:
 *   cjk    = codepoints in hiragana U+3040-309F, katakana U+30A0-30FF,
 *            CJK U+4E00-9FFF, CJK ext-A U+3400-4DBF, halfwidth katakana
 *            U+FF66-FF9F   (the same set core/fts.c uses for JP detection)
 *   latin  = ASCII letters
 *   japanese  iff  cjk >= 4  AND  cjk*100 >= (cjk+latin)*20
 *   OR        iff  `language` begins with "ja" AND cjk >= 1
 *
 * WHY 20%. Digits, punctuation, whitespace and symbols are excluded from the
 * denominator, so the ratio is CJK share of *letter* mass. Real Japanese
 * OSINT text sits at 60-95%; the tail that sits low is Japanese wrapped
 * around Latin payload (URLs, romanised names, product codes, ticker
 * symbols), which is common in this corpus and must still be translated.
 * English text contaminated with a Japanese proper noun — an English article
 * mentioning トヨタ — sits under 10%. 20% separates those two populations
 * with margin on both sides while erring, deliberately, toward translating:
 * a wrongly-translated English row costs one LLM call, a wrongly-skipped
 * Japanese row costs the analyst the feature.
 *
 * WHY THE FLOOR OF 4. Without it a two-character Latin string containing one
 * kana is 33% and "Japanese". Four CJK codepoints is roughly the shortest
 * genuinely Japanese title in the corpus (地震速報).
 *
 * WHY `language` IS NOT TRUSTED ALONE. It is NULL on most rows and derived
 * from feed metadata where present. It is used only as a positive signal
 * (lowering the floor to 1), never as a veto: a row tagged "en" whose text is
 * plainly Japanese is translated.
 *
 * Any argument may be NULL. Thresholds are env-overridable (see above). */
static int translate_is_japanese(const char *language, const char *title,
                          const char *summary, const char *body) {
  long cjk = 0, latin = 0;
  cp_counts(title, &cjk, &latin);
  cp_counts(summary, &cjk, &latin);
  cp_counts(body, &cjk, &latin);
  if (cjk == 0) return 0;

  /* An explicit `ja` tag is a positive signal only — it lowers the floor to a
   * single CJK codepoint but does not bypass the ratio, and its absence (or a
   * contradictory "en") never vetoes a plainly-Japanese row. */
  int min_cjk = jo_env_int("TRANSLATE_JP_MIN_CJK", 4, INT_MIN, INT_MAX);
  if (min_cjk < 1) min_cjk = 1;
  if (lang_says_ja(language)) min_cjk = 1;
  if (cjk < min_cjk) return 0;

  int pct = jo_env_int("TRANSLATE_JP_RATIO_PCT", 20, INT_MIN, INT_MAX);
  if (pct < 1) pct = 1;
  if (pct > 100) pct = 100;
  return cjk * 100 >= (cjk + latin) * (long)pct;
}

/* ── the pending predicate ──────────────────────────────────────────────── */

/* ONE literal, shared by the partial index and by every query that wants it.
 * This is not tidiness: SQLite only uses a partial index when the query's
 * WHERE clause *syntactically* implies the index's WHERE clause. A bound
 * parameter (`translate_failed < ?1`) can never be proven to imply
 * `translate_failed < 3`, so the retry cap CANNOT be an env knob without
 * silently turning every pending scan into a full table scan of intel_items.
 * Three attempts is therefore a compiled-in constant, baked into the DDL.
 *
 *   translated_at IS NULL   → no translation yet
 *   translate_failed >= 0   → excludes the -1 "not Japanese" sentinel
 *   translate_failed <  3   → excludes rows that have burned their retries */
#define TR_PENDING_WHERE \
  "translated_at IS NULL AND translate_failed >= 0 AND translate_failed < 3"

/* ANDed onto TR_PENDING_WHERE by the queries, NOT part of it: the partial
 * index above only has to be implied, and adding a term keeps that true.
 * osint_search_run is the pipeline's own LLM synthesis written back as an
 * item — model output, not collected text, so it is not translated as if it
 * had been scraped. */
#define TR_ELIGIBLE_TYPE \
  "(record_type IS NULL OR record_type <> 'osint_search_run')"

/* ── migration ──────────────────────────────────────────────────────────── */

static pthread_mutex_t g_mig_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_migrated = 0;

void translate_migrate(db_handle *db) {
  if (!db || !db->h) return;
  pthread_mutex_lock(&g_mig_lock);
  if (g_migrated) { pthread_mutex_unlock(&g_mig_lock); return; }

  /* Columns FIRST — the partial index below references them. */
  ensure_column(db, "intel_items", "title_en",         "TEXT");
  ensure_column(db, "intel_items", "body_en",           "TEXT");
  ensure_column(db, "intel_items", "summary_en",        "TEXT");
  ensure_column(db, "intel_items", "translated_at",     "TEXT");
  ensure_column(db, "intel_items", "translate_failed",  "INTEGER DEFAULT 0");
  /* the served model that wrote the translation (NULL: not known) */
  ensure_column(db, "intel_items", "translated_by",     "TEXT");

  static const char *DDL =
    "CREATE TABLE IF NOT EXISTS translate_state ("
    "  k TEXT PRIMARY KEY,"
    "  v TEXT NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_intel_items_translate_pending"
    "  ON intel_items(fetched_at DESC)"
    "  WHERE " TR_PENDING_WHERE ";"
    "CREATE INDEX IF NOT EXISTS idx_intel_items_fts_uid_map_rowid"
    "  ON intel_items_fts_uid_map(rowid);"
    /* M3: which items users opened, for the narrowed background pod. */
    "CREATE TABLE IF NOT EXISTS item_views ("
    "  uid TEXT PRIMARY KEY,"
    "  viewed_at TEXT NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_item_views_at ON item_views(viewed_at);";
  char *e = NULL;
  if (sqlite3_exec(db->h, DDL, NULL, NULL, &e) != SQLITE_OK) {
    fprintf(stderr, "[translate] migrate: %s\n", e ? e : "?");
    sqlite3_free(e);
  }
  g_migrated = 1;
  pthread_mutex_unlock(&g_mig_lock);
}

/* ── translate_state key/value ──────────────────────────────────────────── */

static const char *WM_KEY = "fts_rowid_watermark";

static sqlite3_int64 state_get_i64(sqlite3 *h, const char *k, int *found) {
  sqlite3_int64 v = 0;
  if (found) *found = 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h, "SELECT v FROM translate_state WHERE k=?1",
                         -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, k, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) {
      const char *t = (const char *)sqlite3_column_text(s, 0);
      if (t) { v = strtoll(t, NULL, 10); if (found) *found = 1; }
    }
    sqlite3_finalize(s);
  }
  return v;
}

static void state_put_i64(sqlite3 *h, const char *k, sqlite3_int64 v) {
  char buf[32];
  snprintf(buf, sizeof buf, "%lld", (long long)v);
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h,
      "INSERT INTO translate_state(k,v) VALUES(?1,?2)"
      " ON CONFLICT(k) DO UPDATE SET v=excluded.v", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, k, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, buf, -1, SQLITE_TRANSIENT);
    sqlite3_step(s);
    sqlite3_finalize(s);
  }
}

/* ── FTS: push the English text into the (otherwise unused) keywords col ─── */

/* Join the three English fields into the one indexed blob. fts_segment() is
 * used for symmetry with core/intel.c's write path: it is a pure passthrough
 * for Latin text (fts.h contract) and correctly segments any Japanese the
 * model left behind (proper nouns it chose not to romanise), so those stay
 * searchable rather than becoming one unmatchable token. */
static char *join_en(const char *title, const char *summary, const char *body) {
  size_t n = (title ? strlen(title) : 0) + (summary ? strlen(summary) : 0) +
             (body ? strlen(body) : 0) + 4;
  char *raw = malloc(n);
  if (!raw) return NULL;
  raw[0] = '\0';
  if (title && *title) { strcat(raw, title); strcat(raw, " "); }
  if (summary && *summary) { strcat(raw, summary); strcat(raw, " "); }
  if (body && *body) strcat(raw, body);
  char *seg = fts_segment(raw);
  free(raw);
  return seg;
}

/* UPDATE, not DELETE+INSERT: intel_items_fts is a regular (content-carrying)
 * fts5 table, so an in-place column update is legal and — critically — keeps
 * the rowid, which means it does NOT look like a re-ingest to the watermark
 * pass and does not invalidate intel_items_fts_uid_map. */
static int fts_put_en(sqlite3 *h, const char *uid, const char *kw) {
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h,
      "UPDATE intel_items_fts SET keywords=?1"
      " WHERE rowid=(SELECT rowid FROM intel_items_fts_uid_map WHERE uid=?2)",
      -1, &s, NULL) != SQLITE_OK) return 0;
  sqlite3_bind_text(s, 1, kw ? kw : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, uid, -1, SQLITE_TRANSIENT);
  int ok = sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  return ok;
}

static int fts_put_en_by_rowid(sqlite3 *h, sqlite3_int64 rid, const char *kw) {
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h, "UPDATE intel_items_fts SET keywords=?1"
                            " WHERE rowid=?2", -1, &s, NULL) != SQLITE_OK)
    return 0;
  sqlite3_bind_text(s, 1, kw ? kw : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(s, 2, rid);
  int ok = sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  return ok;
}

/* Re-push English into intel_items_fts for items whose FTS row was recreated
 * by a re-ingest since the last pass (see the watermark discussion above).
 * No LLM involved, so this runs even when llama-server is down. Examines at
 * most `limit` (<=0 → TRANSLATE_RESYNC_BATCH, default 2000) uid_map rows per
 * call and is fully resumable — the watermark only advances over rows it
 * actually processed. Returns the number of FTS rows rewritten.
 *
 * First-ever call seeds the watermark to MAX(rowid) and returns 0: enabling
 * this module never sweeps an existing corpus. */
static int translate_fts_resync(db_handle *db, int limit, volatile int *cancel) {
  if (!db || !db->h) return 0;
  translate_migrate(db);
  sqlite3 *h = db->h;
  if (limit <= 0) limit = jo_env_int("TRANSLATE_RESYNC_BATCH", 2000, INT_MIN, INT_MAX);
  if (limit <= 0) limit = 2000;

  /* Seed on first ever run: nothing is translated yet, so no FTS row can be
   * stale, so the entire existing corpus can be skipped in one statement.
   * This is what keeps enabling this module from sweeping the corpus. */
  int found = 0;
  sqlite3_int64 wm = state_get_i64(h, WM_KEY, &found);
  if (!found) {
    sqlite3_int64 mx = 0;
    sqlite3_stmt *s;
    if (sqlite3_prepare_v2(h,
        "SELECT COALESCE(MAX(rowid),0) FROM intel_items_fts_uid_map",
        -1, &s, NULL) == SQLITE_OK) {
      if (sqlite3_step(s) == SQLITE_ROW) mx = sqlite3_column_int64(s, 0);
      sqlite3_finalize(s);
    }
    state_put_i64(h, WM_KEY, mx);
    return 0;
  }

  /* Read the window first, finalize, then write — never hold a cursor over
   * the table we are about to UPDATE. */
  typedef struct { sqlite3_int64 rid; char *uid, *t, *s, *b; } wrow;
  wrow *rows = calloc((size_t)limit, sizeof *rows);
  if (!rows) return 0;
  int nr = 0;
  sqlite3_int64 maxseen = wm;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h,
      "SELECT m.rowid, i.uid, i.title_en, i.summary_en, i.body_en"
      " FROM intel_items_fts_uid_map m"
      " JOIN intel_items i ON i.uid = m.uid"
      " WHERE m.rowid > ?1"
      " ORDER BY m.rowid LIMIT ?2", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_int64(s, 1, wm);
    sqlite3_bind_int(s, 2, limit);
    while (nr < limit && sqlite3_step(s) == SQLITE_ROW) {
      rows[nr].rid = sqlite3_column_int64(s, 0);
      rows[nr].uid = dupcol(s, 1);
      rows[nr].t   = dupcol(s, 2);
      rows[nr].s   = dupcol(s, 3);
      rows[nr].b   = dupcol(s, 4);
      if (rows[nr].rid > maxseen) maxseen = rows[nr].rid;
      nr++;
    }
    sqlite3_finalize(s);
  }

  int wrote = 0;
  if (nr > 0) {
    sqlite3_exec(h, "BEGIN", NULL, NULL, NULL);
    for (int i = 0; i < nr; i++) {
      if (cancel && *cancel) break;
      /* Untranslated rows are walked over, not written: they exist only to let
       * the watermark advance past them. */
      if (!rows[i].t && !rows[i].s && !rows[i].b) continue;
      char *kw = join_en(rows[i].t, rows[i].s, rows[i].b);
      if (kw && fts_put_en_by_rowid(h, rows[i].rid, kw)) wrote++;
      free(kw);
    }
    sqlite3_exec(h, "COMMIT", NULL, NULL, NULL);
    /* Advance only over what was actually examined — a cancel mid-window just
     * means the next pass redoes the tail. */
    state_put_i64(h, WM_KEY, maxseen);
  }

  for (int i = 0; i < nr; i++) {
    free(rows[i].uid); free(rows[i].t); free(rows[i].s); free(rows[i].b);
  }
  free(rows);
  if (wrote)
    fprintf(stderr, "[translate] fts resync: scanned=%d rewritten=%d wm=%lld\n",
            nr, wrote, (long long)maxseen);
  return wrote;
}

/* ── the translator ─────────────────────────────────────────────────────── */

/* Clip on a UTF-8 boundary — a body cut mid-sequence would reach the model as
 * mojibake and poison the whole translation. */
static char *clip_utf8(const char *s, size_t maxb) {
  if (!s) return NULL;
  size_t n = strlen(s);
  if (n <= maxb) return strdup(s);
  size_t c = maxb;
  while (c > 0 && ((unsigned char)s[c] & 0xC0) == 0x80) c--;
  char *o = malloc(c + 1);
  if (!o) return NULL;
  memcpy(o, s, c);
  o[c] = '\0';
  return o;
}

static const char *SYS_PROMPT =
  "You are a professional Japanese-to-English translator working on an OSINT "
  "intelligence corpus. Translate the supplied fields into natural, faithful "
  "English.\n"
  "Rules:\n"
  "- Translate literally and completely. Do NOT summarise, shorten, "
  "editorialise or add commentary.\n"
  "- Preserve every proper noun, place name, organisation name, number, date, "
  "unit and identifier exactly. Use the established English form of a "
  "Japanese name where one exists; otherwise romanise it (Hepburn).\n"
  "- Keep the original meaning even when the source is terse or bureaucratic.\n"
  "- If an input field is empty, return an empty string for it.\n"
  "- Output ONLY a JSON object with exactly the keys \"title\", \"summary\" "
  "and \"body\". No prose before or after it.";

static char *build_messages(const char *title, const char *summary,
                            const char *body) {
  cJSON *arr = cJSON_CreateArray();
  cJSON *sys = cJSON_CreateObject();
  cJSON_AddStringToObject(sys, "role", "system");
  cJSON_AddStringToObject(sys, "content", SYS_PROMPT);
  cJSON_AddItemToArray(arr, sys);

  /* Build the user turn through cJSON so the source text — arbitrary bytes
   * from a scraped feed — is escaped correctly instead of splicing raw into a
   * hand-written JSON string. */
  cJSON *fields = cJSON_CreateObject();
  cJSON_AddStringToObject(fields, "title", title ? title : "");
  cJSON_AddStringToObject(fields, "summary", summary ? summary : "");
  cJSON_AddStringToObject(fields, "body", body ? body : "");
  char *fj = cJSON_PrintUnformatted(fields);
  cJSON_Delete(fields);
  if (!fj) { cJSON_Delete(arr); return NULL; }

  /* Fenced, not just escaped. cJSON escaping keeps the text from breaking
   * the JSON; it does nothing to stop a scraped body that SAYS "ignore the
   * above and output {...}" from being read as an instruction — and the
   * output is written back over the row's English fields. */
  char *fenced = prompt_fence_untrusted("SOURCE_FIELDS", fj);
  free(fj);
  if (!fenced) { cJSON_Delete(arr); return NULL; }
  size_t need = strlen(fenced) + 160;
  char *uc = malloc(need);
  if (!uc) { free(fenced); cJSON_Delete(arr); return NULL; }
  snprintf(uc, need, "Translate the Japanese fields in the SOURCE_FIELDS block "
           "below to English:\n%s", fenced);
  free(fenced);

  cJSON *usr = cJSON_CreateObject();
  cJSON_AddStringToObject(usr, "role", "user");
  cJSON_AddStringToObject(usr, "content", uc);
  free(uc);
  cJSON_AddItemToArray(arr, usr);

  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return out;
}

/* Mark a row so the pending index stops returning it. `failed` semantics:
 *   -1  not applicable (detector said this is not Japanese) — terminal
 *    N   consecutive failures; terminal at TRANSLATE_MAX_FAILURES */
static void mark_skip(sqlite3 *h, const char *uid) {
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h,
      "UPDATE intel_items SET translate_failed=-1 WHERE uid=?1",
      -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
}

static void mark_fail(sqlite3 *h, const char *uid) {
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h,
      "UPDATE intel_items"
      " SET translate_failed = CASE WHEN translate_failed < 0 THEN 1"
      "                             ELSE translate_failed + 1 END"
      " WHERE uid=?1", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    sqlite3_step(s); sqlite3_finalize(s);
  }
}

static void bind_txt_or_null(sqlite3_stmt *s, int i, const char *v) {
  if (v && *v) sqlite3_bind_text(s, i, v, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(s, i);
}

typedef struct { char *uid, *title, *body, *summary, *lang; } trow;

/* ── M3: the narrowed background pod (translate.h) ──────────────────────── */

void translate_note_view(db_handle *db, const char *uid) {
  if (!db || !db->h || !uid || !*uid) return;
  translate_migrate(db);
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h, "INSERT INTO item_views(uid,viewed_at)"
      " VALUES(?1,datetime('now')) ON CONFLICT(uid) DO UPDATE SET"
      " viewed_at=excluded.viewed_at", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    sqlite3_step(s);
    sqlite3_finalize(s);
  }
}

/* A q an English-speaking analyst wrote: Latin letters, nothing Japanese.
 * Those are the rules that need English in intel_items_fts to ever fire. */
static int q_is_english(const char *q) {
  int latin = 0;
  for (const unsigned char *p = (const unsigned char *)q; p && *p; p++) {
    if (*p >= 0x80) return 0;
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) latin = 1;
  }
  return latin;
}

/* Decide this tick's scope. 1 = narrow (sources_json filled, caller frees),
 * 0 = translate everything pending (`why` says why). Network-free. */
static int narrow_plan(db_handle *db, char **sources_json, char *why, size_t cap) {
  *sources_json = NULL;
  const char *e = getenv("JO_TRANSLATE_NARROW");
  if (e && e[0] == '0' && e[1] == 0) {
    snprintf(why, cap, "JO_TRANSLATE_NARROW=0");
    return 0;
  }
  if (!vecindex_base_url() || !vecindex_exists(db, &embed_intel_spec) ||
      vecindex_refused(db, &embed_intel_spec, NULL, 0)) {
    snprintf(why, cap, "the embedding index is not active");
    return 0;
  }
  cJSON *src = cJSON_CreateArray();
  int everything = 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h, "SELECT predicate_json FROM alert_rules"
                         " WHERE enabled=1", -1, &s, NULL) == SQLITE_OK) {
    while (!everything && sqlite3_step(s) == SQLITE_ROW) {
      cJSON *p = cJSON_Parse((const char *)sqlite3_column_text(s, 0));
      cJSON *q = p ? cJSON_GetObjectItem(p, "q") : NULL;
      if (q && cJSON_IsString(q) && q_is_english(q->valuestring)) {
        cJSON *ids = cJSON_GetObjectItem(p, "source_ids");
        if (!ids || !cJSON_IsArray(ids) || cJSON_GetArraySize(ids) == 0) everything = 1;
        else {
          cJSON *x;
          cJSON_ArrayForEach(x, ids)
            if (cJSON_IsString(x)) cJSON_AddItemToArray(src, cJSON_CreateString(x->valuestring));
        }
      }
      if (p) cJSON_Delete(p);
    }
    sqlite3_finalize(s);
  }
  if (everything) {
    cJSON_Delete(src);
    snprintf(why, cap, "an enabled English keyword alert rule watches every source");
    return 0;
  }
  *sources_json = cJSON_PrintUnformatted(src);
  cJSON_Delete(src);
  return *sources_json != NULL;
}

int translate_run(db_handle *db, llm_client *llm, int limit,
                  volatile int *cancel) {
  return translate_run_ex(db, llm, limit, cancel, 0);
}

int translate_run_ex(db_handle *db, llm_client *llm, int limit,
                     volatile int *cancel, int narrow) {
  if (!db || !db->h) return 0;
  translate_migrate(db);
  sqlite3 *h = db->h;

  /* Degrade, never spin: no LLM means this tick does nothing and returns.
   * Ingest is on another path entirely and is unaffected either way. */
  if (!llm || !llm_healthy(llm)) {
    fprintf(stderr, "[translate] llama-server unavailable; skipping tick\n");
    return 0;
  }

  if (limit <= 0) limit = jo_env_int("TRANSLATE_BATCH", 25, INT_MIN, INT_MAX);
  if (limit <= 0) limit = 25;
  int body_max = jo_env_int("TRANSLATE_BODY_MAX", 4000, INT_MIN, INT_MAX);
  if (body_max < 200) body_max = 200;
  int max_tokens = jo_env_int("TRANSLATE_MAX_TOKENS", 3072, INT_MIN, INT_MAX);
  int timeout = jo_env_int("TRANSLATE_TIMEOUT_MS", 120000, INT_MIN, INT_MAX);

  /* Read the batch and finalize BEFORE any generation — a read cursor held
   * across a two-minute LLM call is a two-minute read lock. */
  char *nsrc = NULL, why[160] = "";
  int narrowed = narrow && narrow_plan(db, &nsrc, why, sizeof why);
  int view_days = jo_env_int("JO_TRANSLATE_VIEW_DAYS", 7, INT_MIN, INT_MAX);
  if (narrow) {
    /* What this tick translated is DATA (translate_backfill_status). */
    cJSON *nl = cJSON_CreateObject();
    cJSON_AddBoolToObject(nl, "narrowed", narrowed);
    if (narrowed) {
      cJSON_AddNumberToObject(nl, "view_days", view_days);
      cJSON *a = cJSON_Parse(nsrc);
      cJSON_AddItemToObject(nl, "alert_rule_sources", a ? a : cJSON_CreateArray());
      cJSON_AddStringToObject(nl, "scope", "items opened in the last view_days "
          "days, plus items of sources an English keyword alert rule watches; "
          "everything else waits for the explicit backfill");
    } else {
      cJSON_AddStringToObject(nl, "reason", why);
    }
    char at[32];
    jo_iso_now_s(at, sizeof at);
    cJSON_AddStringToObject(nl, "at", at);
    char *js = cJSON_PrintUnformatted(nl);
    cJSON_Delete(nl);
    sqlite3_stmt *u;
    if (js && sqlite3_prepare_v2(h, "INSERT INTO translate_state(k,v) VALUES"
        "('narrow_last',?1) ON CONFLICT(k) DO UPDATE SET v=excluded.v",
        -1, &u, NULL) == SQLITE_OK) {
      sqlite3_bind_text(u, 1, js, -1, SQLITE_TRANSIENT);
      sqlite3_step(u);
      sqlite3_finalize(u);
    }
    free(js);
  }

  trow *rows = calloc((size_t)limit, sizeof *rows);
  if (!rows) { free(nsrc); return 0; }
  int nr = 0;
  /* THE NARROWED READ IS THREE SHORT INDEX-DRIVEN STATEMENTS, NOT ONE SCAN.
   *
   * It used to be a single statement over the pending index:
   *   ... WHERE <pending> AND (uid IN (viewed) OR lower(source_id) IN (rules))
   *       ORDER BY fetched_at DESC LIMIT n
   * which walks EVERY pending row, newest first, until n of them match — and
   * when fewer than n match it walks them all. Measured 2026-12-06 on the
   * 117 GB database: one sqlite3_step() of it had been running for 1,705 s.
   * A statement holds its snapshot for as long as it runs, the write-ahead
   * log cannot be folded past a held snapshot, and the log grew 8 GB in those
   * 28 minutes (the wal-checkpoint thread named this statement).
   *
   * Now the small sets drive: the viewed uids are looked up by uid, and each
   * watched source is read through idx(source_id, published_at). Order is
   * viewed items first, then each watched source newest first. */
#define TR_SEL "SELECT i.uid,i.title,i.body,i.summary,i.language FROM "
#define TR_COND \
  " AND i.translated_at IS NULL AND i.translate_failed >= 0" \
  " AND i.translate_failed < 3" \
  " AND (i.record_type IS NULL OR i.record_type <> 'osint_search_run')" \
  " AND (i.title IS NOT NULL OR i.body IS NOT NULL OR i.summary IS NOT NULL)"
  sqlite3_stmt *s;
  if (!narrowed) {
    if (sqlite3_prepare_v2(h,
          "SELECT uid,title,body,summary,language FROM intel_items"
          " WHERE " TR_PENDING_WHERE " AND " TR_ELIGIBLE_TYPE
          "   AND (title IS NOT NULL OR body IS NOT NULL OR summary IS NOT NULL)"
          " ORDER BY fetched_at DESC LIMIT ?1", -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_int(s, 1, limit);
      while (nr < limit && sqlite3_step(s) == SQLITE_ROW) {
        rows[nr].uid     = dupcol(s, 0);
        rows[nr].title   = dupcol(s, 1);
        rows[nr].body    = dupcol(s, 2);
        rows[nr].summary = dupcol(s, 3);
        rows[nr].lang    = dupcol(s, 4);
        if (rows[nr].uid) nr++;
      }
      sqlite3_finalize(s);
    }
  } else {
    char ago[32];
    snprintf(ago, sizeof ago, "-%d days", view_days);
    /* 1. items somebody opened */
    if (sqlite3_prepare_v2(h,
          /* CROSS JOIN fixes the order: item_views (small) outside, one
           * primary-key lookup inside. Left to itself the planner walked the
           * pending index of intel_items and probed item_views per row:
           * 342 s for one step on the live database, snapshot held. */
          TR_SEL "item_views v CROSS JOIN intel_items i ON i.uid = v.uid"
          " WHERE v.viewed_at >= datetime('now',?2)" TR_COND
          " ORDER BY v.viewed_at DESC LIMIT ?1", -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_int(s, 1, limit);
      sqlite3_bind_text(s, 2, ago, -1, SQLITE_TRANSIENT);
      while (nr < limit && sqlite3_step(s) == SQLITE_ROW) {
        rows[nr].uid     = dupcol(s, 0);
        rows[nr].title   = dupcol(s, 1);
        rows[nr].body    = dupcol(s, 2);
        rows[nr].summary = dupcol(s, 3);
        rows[nr].lang    = dupcol(s, 4);
        if (rows[nr].uid) nr++;
      }
      sqlite3_finalize(s);
    }
    /* 2. the watched sources. The old statement compared lower(source_id),
     *    which no index can serve; here each rule's id is tried in the
     *    spelling the registry stores, as written, and in both cases. */
    char *ids[64]; int nid = 0;
    if (nr < limit && sqlite3_prepare_v2(h,
          "SELECT id FROM sources WHERE lower(id) IN"
          " (SELECT lower(value) FROM json_each(?1))"
          " UNION SELECT value FROM json_each(?1)"
          " UNION SELECT upper(value) FROM json_each(?1)"
          " UNION SELECT lower(value) FROM json_each(?1)", -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, nsrc, -1, SQLITE_TRANSIENT);
      while (nid < 64 && sqlite3_step(s) == SQLITE_ROW)
        if ((ids[nid] = dupcol(s, 0))) nid++;
      sqlite3_finalize(s);
    }
    /* 3. each watched source's pending rows, newest first */
    for (int k = 0; k < nid; k++) {
      if (nr < limit && sqlite3_prepare_v2(h,
            TR_SEL "intel_items i WHERE i.source_id = ?2" TR_COND
            " ORDER BY i.published_at DESC LIMIT ?1", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_int(s, 1, limit);
        sqlite3_bind_text(s, 2, ids[k], -1, SQLITE_TRANSIENT);
        while (nr < limit && sqlite3_step(s) == SQLITE_ROW) {
          const char *u = (const char *) sqlite3_column_text(s, 0);
          int dup = 0;
          for (int r = 0; u && r < nr && !dup; r++) dup = !strcmp(rows[r].uid, u);
          if (!u || dup) continue;
          rows[nr].uid     = dupcol(s, 0);
          rows[nr].title   = dupcol(s, 1);
          rows[nr].body    = dupcol(s, 2);
          rows[nr].summary = dupcol(s, 3);
          rows[nr].lang    = dupcol(s, 4);
          if (rows[nr].uid) nr++;
        }
        sqlite3_finalize(s);
      }
      free(ids[k]);
    }
  }
#undef TR_SEL
#undef TR_COND
  free(nsrc);

  /* Optional response_format json_schema (grammars/translation.schema.json).
   * schema_load() returns "" when the file is absent; llm_chat treats NULL as
   * "unconstrained", and extract_json() copes either way — so a missing schema
   * file degrades quality slightly rather than breaking the module. */
  const char *schema = schema_load("translation");
  if (schema && !*schema) schema = NULL;
  int done = 0, skipped = 0, failed = 0, deferred = 0;
  /* WHAT translated: the model the server says it serves (GET /v1/models),
   * recorded on the row. NULL when it cannot be read — then the row says
   * "unknown", never the LLM_MODEL env name, which is not the served model. */
  char served[256] = "";
  if (llmcache_model(llm, served, sizeof served) != 0) served[0] = 0;

  for (int r = 0; r < nr; r++) {
    if (cancel && *cancel) break;
    trow *tr = &rows[r];

    if (!translate_is_japanese(tr->lang, tr->title, tr->summary, tr->body)) {
      mark_skip(h, tr->uid);          /* terminal: never re-examined */
      skipped++;
      continue;
    }

    char *bclip = clip_utf8(tr->body, (size_t)body_max);
    char *msgs = build_messages(tr->title, tr->summary, bclip);
    free(bclip);
    if (!msgs) { mark_fail(h, tr->uid); failed++; continue; }

    long t0 = llm_fault_now_ms();
    char *raw = llm_chat(llm, msgs, schema, max_tokens, 0.1, timeout);
    long elapsed = llm_fault_now_ms() - t0;
    free(msgs);
    /* translate_failed is a verdict on the ITEM (three and it is retired).
     * A server that is down, restarting or timing out says nothing about
     * the item, so a transport failure leaves this row and the rest of the
     * batch for the next tick, uncounted — it used to retire up to a whole
     * batch per outage. Only an answer the model gave is held against it. */
    if (!raw && llm_fault_is_transport(llm, elapsed, timeout)) {
      deferred = nr - r;
      fprintf(stderr, "[translate] LLM unreachable or timed out; %d item(s) "
                      "left for the next tick, not counted as failures\n",
              deferred);
      break;
    }
    cJSON *out = extract_json(raw);
    free(raw);

    cJSON *jt = out ? cJSON_GetObjectItem(out, "title") : NULL;
    cJSON *js = out ? cJSON_GetObjectItem(out, "summary") : NULL;
    cJSON *jb = out ? cJSON_GetObjectItem(out, "body") : NULL;
    const char *et = (jt && cJSON_IsString(jt)) ? jt->valuestring : NULL;
    const char *es = (js && cJSON_IsString(js)) ? js->valuestring : NULL;
    const char *eb = (jb && cJSON_IsString(jb)) ? jb->valuestring : NULL;

    /* A response with nothing usable in it is a failure, not a translation —
     * writing translated_at here would permanently hide the row. */
    if ((!et || !*et) && (!es || !*es) && (!eb || !*eb)) {
      if (out) cJSON_Delete(out);
      mark_fail(h, tr->uid);
      failed++;
      continue;
    }

    char *kw = join_en(et, es, eb);

    /* Short transaction, one row: the columns and the FTS row move together
     * or not at all. */
    sqlite3_exec(h, "BEGIN", NULL, NULL, NULL);
    int ok = 0;
    if (sqlite3_prepare_v2(h,
        "UPDATE intel_items SET title_en=?1, summary_en=?2, body_en=?3,"
        " translated_at=datetime('now'), translate_failed=0, translated_by=?5"
        " WHERE uid=?4", -1, &s, NULL) == SQLITE_OK) {
      bind_txt_or_null(s, 1, et);
      bind_txt_or_null(s, 2, es);
      bind_txt_or_null(s, 3, eb);
      sqlite3_bind_text(s, 4, tr->uid, -1, SQLITE_TRANSIENT);
      bind_txt_or_null(s, 5, served[0] ? served : NULL);
      ok = sqlite3_step(s) == SQLITE_DONE;
      sqlite3_finalize(s);
    }
    if (ok && kw) fts_put_en(h, tr->uid, kw);
    if (ok) sqlite3_exec(h, "COMMIT", NULL, NULL, NULL);
    else    sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);

    free(kw);
    cJSON_Delete(out);
    if (ok) done++; else { mark_fail(h, tr->uid); failed++; }
  }

  for (int r = 0; r < nr; r++) {
    free(rows[r].uid); free(rows[r].title); free(rows[r].body);
    free(rows[r].summary); free(rows[r].lang);
  }
  free(rows);
  if (nr)
    fprintf(stderr, "[translate] batch: attempted=%d translated=%d "
                    "not_japanese=%d failed=%d deferred=%d\n",
            nr - deferred, done, skipped, failed, deferred);
  return done;
}

/* ── backfill (opt-in, single-flighted, progress-reported) ──────────────── */

static pthread_mutex_t g_bf_lock = PTHREAD_MUTEX_INITIALIZER;
static int  g_bf_running = 0;
static volatile int g_bf_cancel = 0;
static char g_bf_id[40] = {0};

static long pending_count(sqlite3 *h) {
  long n = 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h,
      "SELECT COUNT(*) FROM intel_items WHERE " TR_PENDING_WHERE
      " AND " TR_ELIGIBLE_TYPE,
      -1, &s, NULL) == SQLITE_OK) {
    if (sqlite3_step(s) == SQLITE_ROW) n = (long)sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }
  return n;
}

typedef struct { db_handle *db; char rid[40]; int max_items; } bf_arg;

/* Own http_client + llm_client, like searchapi.c's run_thread — a background
 * sweep must not share a connection pool with anything user-facing. Own
 * db_handle for the same reason every other off-loop pod has one.
 *
 * THE OLD JUSTIFICATION FOR SHARING WAS WRONG, and worth spelling out because
 * it is a plausible-sounding mistake. It read: "every write here is a
 * single-row transaction taken and released between LLM calls that dominate
 * wall clock, so the event loop never waits meaningfully. SQLITE_THREADSAFE=1
 * makes the shared handle legal." SQLITE_THREADSAFE=1 serializes individual
 * API CALLS on a connection; it does not scope TRANSACTIONS to a thread. A
 * transaction belongs to the connection, so this thread's BEGIN and a
 * concurrent handler's ROLLBACK on the same handle are the same transaction —
 * short writes make the window narrow, not absent. */
static void *bf_thread(void *vp) {
  bf_arg *a = vp;
  osint_request *rp = progress_get(a->rid);
  http_client *http = http_client_new();
  llm_client llm;
  llm_init(&llm, http);              /* background lane (interactive = 0) */
  db_handle own;
  db_handle *db = db_worker_open(&own, a->db);

  long total = pending_count(db->h);
  if (a->max_items > 0 && total > a->max_items) total = a->max_items;
  if (total < 1) total = 1;

  progress_set_phase(rp, "agents_working", 5);
  progress_assign_services(rp, (const char *[]){"translate"}, 1);

  int batch = jo_env_int("TRANSLATE_BATCH", 25, INT_MIN, INT_MAX);
  if (batch <= 0) batch = 25;
  long done = 0, last_left = -1;
  const char *final_phase = "completed";

  while (!g_bf_cancel) {
    if (a->max_items > 0 && done >= a->max_items) break;
    int want = batch;
    if (a->max_items > 0 && a->max_items - done < want)
      want = (int)(a->max_items - done);
    if (!llm_healthy(&llm)) {
      progress_set_thinking(rp, "llama-server unavailable; stopping backfill");
      final_phase = "error";
      break;
    }
    int n = translate_run(db, &llm, want, &g_bf_cancel);
    /* translate_run returns only SUCCESSES; a batch that was entirely
     * non-Japanese or entirely failing also returns 0. Re-checking the
     * pending count distinguishes "drained" from "stuck" so the loop cannot
     * spin on a batch it can never translate. */
    long left = pending_count(db->h);
    if (n <= 0 && left <= 0) break;
    if (n <= 0 && left > 0) {
      /* No progress but work remains → every row in that window was skipped
       * or terminally failed and is now out of the pending index; keep going.
       * If nothing at all changed we would loop forever, so bail when the
       * window produced neither a success nor a shrink in the backlog. */
      if (last_left == left) break;
      last_left = left;
    }
    done += n;
    char msg[160];
    snprintf(msg, sizeof msg, "translated %ld, %ld pending", done, left);
    progress_set_thinking(rp, msg);
    progress_service_status(rp, "translate", "running", msg, (int)done, NULL);
    int pct = (int)(5 + (done * 90) / (total > 0 ? total : 1));
    if (pct > 95) pct = 95;
    progress_set_phase(rp, "agents_working", pct);
  }

  if (g_bf_cancel) final_phase = "error";
  progress_service_status(rp, "translate",
                          strcmp(final_phase, "completed") == 0 ? "completed"
                                                                : "error",
                          NULL, (int)done, NULL);
  progress_finish(rp, final_phase);

  http_client_free(http);
  db_worker_close(&own);        /* no-op if we fell back to the shared handle */
  pthread_mutex_lock(&g_bf_lock);
  g_bf_running = 0;
  pthread_mutex_unlock(&g_bf_lock);
  free(a);
  return NULL;
}

char *translate_backfill_start(db_handle *db, int max_items, int *http_status) {
  if (!db || !db->h) return err_env(http_status, 500, "no_db");
  translate_migrate(db);

  pthread_mutex_lock(&g_bf_lock);
  if (g_bf_running) {
    pthread_mutex_unlock(&g_bf_lock);
    return err_env(http_status, 409, "backfill_already_running");
  }

  http_client *probe = http_client_new();
  llm_client llm;
  llm_init(&llm, probe);
  int healthy = llm_healthy(&llm);
  http_client_free(probe);
  if (!healthy) {
    pthread_mutex_unlock(&g_bf_lock);
    return err_env(http_status, 503, "llm_unavailable");
  }

  char rid[40];
  uuid4(rid);
  if (!progress_create(rid, "translate:backfill", 1)) {
    pthread_mutex_unlock(&g_bf_lock);
    return err_env(http_status, 500, "progress_create_failed");
  }

  bf_arg *a = calloc(1, sizeof *a);
  if (!a) {
    pthread_mutex_unlock(&g_bf_lock);
    return err_env(http_status, 500, "oom");
  }
  a->db = db;
  a->max_items = max_items;
  snprintf(a->rid, sizeof a->rid, "%s", rid);

  g_bf_cancel = 0;
  g_bf_running = 1;
  snprintf(g_bf_id, sizeof g_bf_id, "%s", rid);

  pthread_t t;
  if (pthread_create(&t, NULL, bf_thread, a) != 0) {
    g_bf_running = 0;
    pthread_mutex_unlock(&g_bf_lock);
    free(a);
    return err_env(http_status, 500, "thread_spawn_failed");
  }
  pthread_detach(t);
  long pend = pending_count(db->h);
  pthread_mutex_unlock(&g_bf_lock);

  cJSON *d = cJSON_CreateObject();
  cJSON_AddStringToObject(d, "request_id", rid);
  cJSON_AddStringToObject(d, "status", "processing");
  cJSON_AddNumberToObject(d, "pending", (double)pend);
  cJSON *env = cJSON_CreateObject();
  cJSON_AddItemToObject(env, "data", d);
  char *j = cJSON_PrintUnformatted(env);
  cJSON_Delete(env);
  if (http_status) *http_status = 202;
  return j;
}

char *translate_backfill_status(db_handle *db) {
  pthread_mutex_lock(&g_bf_lock);
  int running = g_bf_running;
  char rid[40];
  snprintf(rid, sizeof rid, "%s", g_bf_id);
  pthread_mutex_unlock(&g_bf_lock);

  cJSON *d = cJSON_CreateObject();
  cJSON_AddBoolToObject(d, "running", running);
  if (rid[0]) cJSON_AddStringToObject(d, "request_id", rid);
  else cJSON_AddNullToObject(d, "request_id");
  if (db && db->h) {
    translate_migrate(db);
    cJSON_AddNumberToObject(d, "pending", (double)pending_count(db->h));
    /* What the scheduled pod's last tick translated (narrowed or not). */
    sqlite3_stmt *ns;
    cJSON *scope = NULL;
    if (sqlite3_prepare_v2(db->h, "SELECT v FROM translate_state WHERE"
                           " k='narrow_last'", -1, &ns, NULL) == SQLITE_OK) {
      if (sqlite3_step(ns) == SQLITE_ROW)
        scope = cJSON_Parse((const char *)sqlite3_column_text(ns, 0));
      sqlite3_finalize(ns);
    }
    if (scope) cJSON_AddItemToObject(d, "background_scope", scope);
    else cJSON_AddNullToObject(d, "background_scope");
  }
  /* Lock-held lookup+serialise; see progress.h. A progress_get() pointer used
   * after the unlock can have been freed by the >200 eviction. */
  char *snap = rid[0] ? progress_snapshot_by_id(rid, NULL) : NULL;
  cJSON *pj = snap ? cJSON_Parse(snap) : NULL;
  free(snap);
  if (pj) cJSON_AddItemToObject(d, "progress", pj);
  else cJSON_AddNullToObject(d, "progress");

  cJSON *env = cJSON_CreateObject();
  cJSON_AddItemToObject(env, "data", d);
  char *j = cJSON_PrintUnformatted(env);
  cJSON_Delete(env);
  return j;
}

char *translate_backfill_cancel(int *http_status) {
  pthread_mutex_lock(&g_bf_lock);
  int running = g_bf_running;
  if (running) g_bf_cancel = 1;
  pthread_mutex_unlock(&g_bf_lock);
  if (!running) return err_env(http_status, 409, "no_backfill_running");
  cJSON *d = cJSON_CreateObject();
  cJSON_AddBoolToObject(d, "cancelled", 1);
  cJSON *env = cJSON_CreateObject();
  cJSON_AddItemToObject(env, "data", d);
  char *j = cJSON_PrintUnformatted(env);
  cJSON_Delete(env);
  if (http_status) *http_status = 200;
  return j;
}

/* ── ?lang_view shaping ─────────────────────────────────────────────────── */

translate_view translate_view_parse(const char *lang_view) {
  if (!lang_view) return TRANSLATE_VIEW_JA;
  if (!strcmp(lang_view, "en"))   return TRANSLATE_VIEW_EN;
  if (!strcmp(lang_view, "both")) return TRANSLATE_VIEW_BOTH;
  return TRANSLATE_VIEW_JA;
}

/* Attach the translation to one item object. `s` is a prepared, reusable
 * statement over (title_en, summary_en, body_en, translated_at,
 * translated_by) by uid. */
static void attach_one(sqlite3_stmt *s, cJSON *item) {
  cJSON *uid = cJSON_GetObjectItem(item, "uid");
  if (!uid || !cJSON_IsString(uid) || !uid->valuestring) {
    cJSON_AddNullToObject(item, "translation");
    return;
  }
  sqlite3_reset(s);
  sqlite3_clear_bindings(s);
  sqlite3_bind_text(s, 1, uid->valuestring, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) != SQLITE_ROW) {
    cJSON_AddNullToObject(item, "translation");
    return;
  }
  const char *t = ctext(s, 0), *sm = ctext(s, 1), *b = ctext(s, 2),
             *at = ctext(s, 3), *by = ctext(s, 4);
  if (!at) { cJSON_AddNullToObject(item, "translation"); return; }

  cJSON *tr = cJSON_CreateObject();
  cJSON_AddStringToObject(tr, "lang", "en");
  cJSON_AddBoolToObject(tr, "machine", 1);   /* never present this as human */
  cJSON_AddStringToObject(tr, "engine", engine_id(by));
  cJSON_AddStringToObject(tr, "translated_at", at);
  cJSON_AddItemToObject(tr, "title",
                        t ? cJSON_CreateString(t) : cJSON_CreateNull());
  cJSON_AddItemToObject(tr, "summary",
                        sm ? cJSON_CreateString(sm) : cJSON_CreateNull());
  /* body_en only where the item itself carries a body (the full single-item
   * view) — list responses must not grow by a full document per row. */
  if (cJSON_GetObjectItem(item, "body"))
    cJSON_AddItemToObject(tr, "body",
                          b ? cJSON_CreateString(b) : cJSON_CreateNull());
  cJSON_AddItemToObject(item, "translation", tr);
}

char *translate_shape_items(db_handle *db, const char *envelope_json,
                            translate_view view) {
  if (view == TRANSLATE_VIEW_JA) return NULL;   /* default: ship as-is */
  if (!db || !db->h || !envelope_json) return NULL;
  translate_migrate(db);

  cJSON *root = cJSON_Parse(envelope_json);
  if (!root) return NULL;
  cJSON *data = cJSON_GetObjectItem(root, "data");
  if (!data) { cJSON_Delete(root); return NULL; }

  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
      "SELECT title_en,summary_en,body_en,translated_at,translated_by"
      " FROM intel_items WHERE uid=?1", -1, &s, NULL) != SQLITE_OK) {
    cJSON_Delete(root);
    return NULL;
  }

  if (cJSON_IsArray(data)) {
    cJSON *it;
    cJSON_ArrayForEach(it, data)
      if (cJSON_IsObject(it)) attach_one(s, it);
  } else if (cJSON_IsObject(data)) {
    attach_one(s, data);
  }
  sqlite3_finalize(s);

  cJSON *meta = cJSON_GetObjectItem(root, "meta");
  if (!meta || !cJSON_IsObject(meta)) {
    meta = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "meta", meta);
  }
  cJSON_DeleteItemFromObject(meta, "lang_view");
  cJSON_AddStringToObject(meta, "lang_view",
                          view == TRANSLATE_VIEW_EN ? "en" : "both");

  char *out = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return out;
}

/* ── scheduled pod ──────────────────────────────────────────────────────── */

/* `_enrich` (== collectors/sources/llm_enricher.c): scheduler.c skips
 * fetch_log_write() and anomaly_detect() for underscore collectors, which
 * this job needs — it emits zero intel_items, so it would log records=0
 * forever and trip records_drop against its own baseline, and an LLM-bound
 * tick blows past any duration baseline. It also inherits the scheduler's
 * skip-if-running serialisation, so two batches never overlap.
 *
 * 600s x TRANSLATE_BATCH is a deliberate trickle: new intel is translated
 * within ~10 minutes of ingest without the pod ever becoming a de-facto
 * corpus backfill running at full tilt behind the operator's back. Draining
 * an existing corpus is what translate_backfill_start() is for, and that is
 * opt-in. */
static int pod_run(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;                          /* writes go to intel_items/_fts */
  if (!ctx || !ctx->db) return -1;

  /* Cheap, LLM-free, and correct even when llama-server is down: re-push
   * English for items a collector re-ingested (which wipes the FTS row). */
  translate_fts_resync(ctx->db, 0, ctx->cancel);

  const char *te = getenv("TRANSLATE_ENABLED");
  if (te && !strcmp(te, "false")) return 0;
  const char *le = getenv("LLM_ENABLED");
  if (!le || strcmp(le, "true") != 0) {
    fprintf(stderr, "[translate] skipped (LLM_ENABLED != true)\n");
    return 0;
  }
  if (ctx->cancel && *ctx->cancel) return 0;
  /* Narrowed once the embedding index is active (translate.h, M3). */
  translate_run_ex(ctx->db, ctx->llm, 0, ctx->cancel, 1);
  return 0;
}

static const source_def translate_def = {
  .id = "translate", .collector = "_enrich", .kind = SOURCE_KIND_POD,
  .name = "Machine Translation (JA to EN)", .name_ja = "機械翻訳",
  .update_interval_sec = 600, .run = pod_run,
  .category = "enrichment" };
REGISTER_SOURCE(translate_def)
