#include "../lib/joclock.h"
#include "intel.h"
#include "../lib/jocore.h"
#include "fts.h"
#include "fts_schema.h"
#include "alert_eval.h"
#include "simhash.h"
#include "db.h"
#include "../third_party/sqlite3.h"
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>
#include "../lib/jocore.h"   /* jo_iso_now */

/* ── `stored`: how many DISTINCT rows a run actually left behind ──────────
 *
 * HOUSE RULE 4b. `records=N` in the scheduler's run line counts emit() CALLS.
 * This sink upserts on uid, so a source whose records key onto each other
 * reports a healthy N and leaves ONE row behind. Measured over a 1,197-source
 * sweep: ECDC_RESPIRATORY emitted 12,648 and stored 31; 46 hpengine rows were
 * losing 114,795 records a pass between them. Every check in the tree was
 * blind to it, because emit() really was called 12,648 times and really did
 * return >= 0 every time. Nothing lied — nothing was counting the right thing.
 *
 * WHAT `stored` COUNTS, and why it is this and not something else:
 *
 *     stored = the number of DISTINCT uids this run upserted successfully.
 *
 * The tempting definition is "rows INSERTed", because emit() already works
 * that out for free (`is_new` below). It is also useless. A scheduled source
 * re-fetching an unchanged feed inserts nothing and updates everything, so
 * every ordinary re-run would report `records=948 stored=0` and read as total
 * loss. A metric that cries wolf on every ordinary re-run is one nobody reads
 * when a real discard happens — the same argument docs/SOURCE_EXHAUSTIVENESS
 * makes for reporting truncation as data instead of as a log line.
 *
 * Distinct-uid is stable across re-runs: 948 records keyed on 948 uids report
 * stored=948 on the first pass and on the thousandth. It moves ONLY when a
 * run's own records collapse onto each other, which is exactly the defect —
 * and it is the number `SELECT COUNT(*) FROM intel_items WHERE source_id=…`
 * returns on a fresh database, so the run line and the DB agree by
 * construction rather than by coincidence.
 *
 * Failed upserts are not counted: a row we could not write is not stored.
 * Items skipped for having no uid/remote_key never reach the counter at all
 * (emit returns -1 above it), which is right — they are not stored either.
 *
 * COST. One 64-bit FNV-1a over the uid and one open-addressed probe per emit,
 * against a table that doubles from 1024 slots at 70% load. The largest
 * source in the fleet (IRS exempt-orgs, 278,014 records) peaks at 512K slots
 * = 4 MB, freed with the sink when the run ends. Two distinct uids whose
 * 64-bit hashes collide would under-count by one; at 278K keys that is a
 * ~2e-9 chance, and it errs towards reporting loss that is not there, never
 * towards hiding loss that is.
 *
 * The table stops growing at SEEN_MAX slots (~33 MB, ~2.9M distinct uids) so
 * one runaway source cannot eat the host. Past that the count becomes a FLOOR
 * and SAYS SO (`stored>=N`) rather than quietly becoming wrong — the same
 * discipline as the rest of this tree: never report a number you did not
 * measure. */
#define SEEN_INIT 1024u
#define SEEN_MAX  (1u << 22)

/* `magic` exists so intel_sink_rebind() can prove the sink it was handed is
 * really one of ours before reading ctx as a sink_state. Several sinks in this
 * tree are NOT intel sinks — dataapi.c's capture sink and lib/unified.c's both
 * put an unrelated struct in ctx — and misreading one would be a wild pointer
 * dereference, not a wrong answer. */
#define SINK_MAGIC 0x53494E4Bu   /* 'SINK' */

/* The FTS mirror's statements. Owned by a sink for its lifetime (see
 * PREPARED ONCE below); intel_fts_remirror() uses a stack copy and frees it. */
typedef struct {
  sqlite3_stmt *map_sel, *ins, *del, *map_put;
  const char   *ins_sql;      /* which fts_insert_sql() `ins` was built from */
} fts_stmts;

/* PREPARED ONCE PER SINK. emit() used to sqlite3_prepare_v2 six to eight
 * statements per record — the PK probe, the 20-column upsert, the uid_map
 * lookup, the FTS insert, the FTS delete and the uid_map upsert — and finalize
 * each straight away, so a 20,000-record run parsed and planned ~140,000 SQL
 * statements to execute the same seven texts. They live here now, keyed to the
 * connection they were prepared on (`stmt_db`), and are finalized by
 * intel_sink_free(). Each is RESET immediately after its step: a statement
 * left mid-step holds a read snapshot open, and on this WAL database a
 * snapshot that never closes is a checkpoint that never completes. */
typedef struct {
  unsigned magic;
  db_handle *db; char source_id[128]; char tenant_id[64];
  unsigned long long *seen;   /* open-addressed set of uid hashes, 0 = empty  */
  size_t seen_cap;            /* slots, always a power of two                 */
  size_t seen_n;              /* distinct uids stored this run                */
  size_t seen_notice_n;       /* ...of which collector-*-notice records       */
  int    seen_exact;          /* 0 once the ceiling or an ENOMEM made it a floor */
  sqlite3      *stmt_db;      /* the connection the statements below belong to */
  sqlite3_stmt *q_probe, *q_upsert, *q_touch;
  fts_stmts     fts;
  EVP_MD_CTX   *md;           /* content-hash context, reused across emits */
  /* BATCHED WRITES (intel_sink_set_batch). Items wait here, deep-copied, and
   * are written `batch_cap` to a transaction. Nothing holds a database lock
   * while they wait, so a collector that blocks between emits blocks nobody. */
  int          batch_cap;     /* 0 = one transaction per record, as before */
  int          batch_n;
  intel_item  *batch;         /* batch_cap owned copies */
  long long    batch_t0;      /* jo_mono_ms() of the oldest waiting item */
  long         failed;        /* records a batch could not store */
} sink_state;

static void fts_stmts_free(fts_stmts *f) {
  sqlite3_finalize(f->map_sel); sqlite3_finalize(f->ins);
  sqlite3_finalize(f->del);     sqlite3_finalize(f->map_put);
  memset(f, 0, sizeof *f);
}

static void sink_stmts_free(sink_state *st) {
  sqlite3_finalize(st->q_probe); sqlite3_finalize(st->q_upsert);
  sqlite3_finalize(st->q_touch);
  st->q_probe = st->q_upsert = st->q_touch = NULL;
  fts_stmts_free(&st->fts);
  st->stmt_db = NULL;
}

/* The cached statement in `*slot`, prepared on first use. NULL if it cannot
 * be prepared — every caller treats that exactly as it treated a failed
 * prepare_v2 before the cache existed. */
static sqlite3_stmt *stmt_get(sqlite3 *h, sqlite3_stmt **slot, const char *sql) {
  if (*slot) return *slot;
  if (sqlite3_prepare_v3(h, sql, -1, SQLITE_PREPARE_PERSISTENT, slot, NULL)
      != SQLITE_OK) {
    sqlite3_finalize(*slot);
    *slot = NULL;
  }
  return *slot;
}

int intel_item_is_notice(const intel_item *it) {
  const char *rt = it ? it->record_type : NULL;
  size_t n = rt ? strlen(rt) : 0;
  return n >= 17 && strncmp(rt, "collector-", 10) == 0 &&
         strcmp(rt + n - 7, "-notice") == 0;
}

static unsigned long long uid_hash(const char *s) {
  unsigned long long h = 1469598103934665603ULL;      /* FNV-1a 64 offset */
  for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
  return h ? h : 1ULL;        /* 0 is the empty-slot marker, never a key */
}

static void seen_put(unsigned long long *tab, size_t cap, unsigned long long h) {
  size_t i = (size_t)(h & (cap - 1));
  while (tab[i]) {
    if (tab[i] == h) return;
    i = (i + 1) & (cap - 1);
  }
  tab[i] = h;
}

/* Record `uid` in the run's distinct set. Silent about everything except the
 * one thing that matters: if it cannot grow, seen_exact drops to 0 and the
 * caller reports a floor instead of a wrong number. Returns 1 when `uid` was
 * new to this run, 0 when it was already there (or could not be recorded). */
static int seen_add(sink_state *st, const char *uid) {
  unsigned long long h = uid_hash(uid);
  if (st->seen && st->seen_n * 10 >= st->seen_cap * 7) {
    size_t ncap = st->seen_cap * 2;
    if (ncap > SEEN_MAX) { st->seen_exact = 0; return 0; }
    unsigned long long *nt = calloc(ncap, sizeof *nt);
    if (!nt) { st->seen_exact = 0; return 0; }
    for (size_t i = 0; i < st->seen_cap; i++)
      if (st->seen[i]) seen_put(nt, ncap, st->seen[i]);
    free(st->seen); st->seen = nt; st->seen_cap = ncap;
  } else if (!st->seen) {
    st->seen = calloc(SEEN_INIT, sizeof *st->seen);
    if (!st->seen) { st->seen_exact = 0; return 0; }
    st->seen_cap = SEEN_INIT;
  }
  size_t i = (size_t)(h & (st->seen_cap - 1));
  while (st->seen[i]) {
    if (st->seen[i] == h) return 0;             /* already stored this run */
    i = (i + 1) & (st->seen_cap - 1);
  }
  st->seen[i] = h;
  st->seen_n++;
  return 1;
}

/* ISO-8601 UTC with milliseconds: jo_iso_now_ms() (lib/jocore.h). */

/* Exact Node upsert: INSERT … ON CONFLICT(uid) DO UPDATE, preserving
 * DERIVED geometry across re-runs.
 *
 * 'exif' joined 'llm' here with roadmap 27. Both are coordinates this system
 * worked out for itself — the LLM geocoder from the text, media.c from an
 * image's EXIF GPS block — for items whose collector supplies no geometry of
 * its own. Those collectors emit lat=NULL every run, so without this the very
 * next scheduled refresh would fall through to `ELSE excluded.lat` and erase
 * the coordinate, and the item would silently drop off the map again. A
 * collector that DOES supply geometry still wins: excluded.lat is checked
 * first, because a real upstream coordinate outranks an inferred one. */
/* A re-fetched record whose TRANSLATED text changed must not keep the English
 * rendering of the old text, nor stay marked translated (translate.c selects
 * only rows with translated_at IS NULL, so the stale translation would be
 * shown beside the new Japanese for good). When title, body or summary differ
 * from what is stored, clear the *_en columns and the translation state so
 * the row is pending again (translate_failed back to 0 also lifts the -1
 * "not Japanese" sentinel and a burned retry count, both of which judged the
 * OLD text). Judged on the text itself rather than content_hash: a row
 * stored before the hash existed has none, and a properties-only change leaves
 * the translation valid. fts_write() wipes `keywords` on every rewrite and
 * translate_fts_resync restores it from the *_en columns, which are now empty
 * until the retranslation lands. */
#define TR_TEXT_CHANGED \
  "(intel_items.title IS NOT excluded.title OR intel_items.body IS NOT excluded.body" \
  " OR intel_items.summary IS NOT excluded.summary)"
#define TR_STALE_SET \
 "  title_en=CASE WHEN " TR_TEXT_CHANGED " THEN NULL ELSE intel_items.title_en END,"   \
 "  body_en=CASE WHEN " TR_TEXT_CHANGED " THEN NULL ELSE intel_items.body_en END,"     \
 "  summary_en=CASE WHEN " TR_TEXT_CHANGED " THEN NULL ELSE intel_items.summary_en END," \
 "  translated_at=CASE WHEN " TR_TEXT_CHANGED " THEN NULL ELSE intel_items.translated_at END," \
 "  translate_failed=CASE WHEN " TR_TEXT_CHANGED " THEN 0 ELSE intel_items.translate_failed END,"

static const char *SQL_UPSERT =
 "INSERT INTO intel_items"
 " (uid,source_id,title,body,summary,link,author,language,published_at,"
 "  fetched_at,tags,properties,lat,lon,geom_source,geom_at,record_type,"
 "  sub_source_id,geometry,tenant_id,content_hash,last_seen_at)"
 " VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19,?20,"
 "         ?21,?10)"
 " ON CONFLICT(uid) DO UPDATE SET"
 "  content_hash=excluded.content_hash, last_seen_at=excluded.last_seen_at,"
 "  title=excluded.title, body=excluded.body, summary=excluded.summary,"
 "  link=excluded.link, author=excluded.author, language=excluded.language,"
 "  published_at=excluded.published_at, fetched_at=excluded.fetched_at,"
 "  tags=excluded.tags, properties=excluded.properties,"
 TR_STALE_SET
 "  lat=CASE WHEN excluded.lat IS NOT NULL THEN excluded.lat"
 "          WHEN intel_items.geom_source IN ('llm','exif') THEN intel_items.lat"
 "          ELSE excluded.lat END,"
 "  lon=CASE WHEN excluded.lon IS NOT NULL THEN excluded.lon"
 "          WHEN intel_items.geom_source IN ('llm','exif') THEN intel_items.lon"
 "          ELSE excluded.lon END,"
 "  geom_source=CASE WHEN excluded.geom_source IS NOT NULL THEN excluded.geom_source"
 "          WHEN intel_items.geom_source IN ('llm','exif') THEN intel_items.geom_source"
 "          ELSE excluded.geom_source END,"
 "  geom_at=CASE WHEN excluded.geom_source IS NOT NULL THEN excluded.geom_at"
 "          WHEN intel_items.geom_source IN ('llm','exif') THEN intel_items.geom_at"
 "          ELSE excluded.geom_at END,"
 "  geometry=COALESCE(excluded.geometry,intel_items.geometry),"
 "  record_type=COALESCE(excluded.record_type,intel_items.record_type),"
 "  sub_source_id=COALESCE(excluded.sub_source_id,intel_items.sub_source_id);";

static void bind_txt(sqlite3_stmt *s, int i, const char *v) {
  if (v) sqlite3_bind_text(s, i, v, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(s, i);
}

/* ftsMirror.writeOne: DELETE old fts row via uid_map, INSERT segmented,
 * upsert uid_map(uid,rowid).
 *
 * keywords stays '' here — it is NOT an ingest field. translate.c and media.c
 * UPDATE it later with machine English and OCR text, and translate.c's resync
 * watermark exists precisely because this function re-inserts the row (with a
 * fresh rowid) and wipes their write. Do not "fix" that by carrying keywords
 * over here without reading translate.h first. (emit() no longer calls this
 * for a re-fetch whose content is unchanged — see UNCHANGED RE-FETCH — so the
 * wipe now happens only when the text really changed and the translation is
 * stale anyway.)
 *
 * link/author/tags/props are v2 columns (see fts_schema.h): before them a
 * camera row — camera_store.c writes ONLY title, everything else is properties
 * — was findable by name and by nothing else. Flattening is shared with the
 * rebuild migration so the write path and the backfill cannot drift.
 *
 * `seg_title`/`seg_body` arrive ALREADY SEGMENTED: emit() hands the same two
 * strings to simhash_on_item_segmented() after the commit, which used to run
 * MeCab over title and body a second time to get them. */
static void fts_write(sqlite3 *h, fts_stmts *fs, const char *uid,
                      const char *seg_title, const char *seg_body,
                      const char *summary, const char *link, const char *author,
                      const char *tags_json, const char *props_json) {
  sqlite3_stmt *s;
  sqlite3_int64 old = -1;
  if ((s = stmt_get(h, &fs->map_sel,
         "SELECT rowid FROM intel_items_fts_uid_map WHERE uid=?1"))) {
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) old = sqlite3_column_int64(s, 0);
    sqlite3_reset(s);
  }
  char *ss = fts_segment(summary ? summary : "");
  /* Latin passes fts_segment straight through, so segmenting the URL/author
   * costs nothing on the common case and still tokenizes a Japanese byline. */
  char *sl = fts_segment(link ? link : "");
  char *sa = fts_segment(author ? author : "");
  char *ftags = fts_flatten_json(tags_json);
  char *fprops = fts_flatten_json(props_json);
  char *sg = fts_segment(ftags);
  char *sp = fts_segment(fprops);
  free(ftags); free(fprops);
  /* The rowid must come from THIS insert. Reading last_insert_rowid()
   * unconditionally meant that when the FTS insert failed or was never prepared,
   * the map recorded whatever rowid the preceding intel_items upsert produced —
   * and the delete at the top of the next write then removed a DIFFERENT item's
   * search-index row, evicting it from /api/intel/search with no error. */
  int inserted = 0;
  /* THE DELETE HAPPENS ONLY IF THE INSERT PREPARED. This function used to
   * DELETE the item's existing FTS row first and only then prepare an INSERT
   * naming nine columns. Against a v1 five-column intel_items_fts that
   * prepare_v2 fails, `inserted` stays 0, and the early return below leaves a
   * committed delete with nothing put back. Scheduled collectors re-emit
   * continuously, so every write was a net delete and the index bled rows with
   * no error reaching any API — the single worst defect in the audit.
   *
   * Two independent guards, because either alone still loses data:
   *   1. fts_insert_sql() adapts to the columns the LIVE index actually has,
   *      so a v1 database indexes what it can instead of nothing;
   *   2. the DELETE is ordered after a SUCCESSFUL prepare, so any future
   *      schema drift degrades to a stale row rather than a missing one. A
   *      stale hit is findable and self-heals on the next successful write; a
   *      deleted row is invisible until a full rebuild.
   *
   * The cached INSERT is rebuilt when fts_insert_sql() changes its answer (the
   * boot rebuild widening v1 to v2 while a sink is alive). */
  const char *want = fts_insert_sql(h);
  if (fs->ins && fs->ins_sql != want) { sqlite3_finalize(fs->ins); fs->ins = NULL; }
  fs->ins_sql = want;
  if ((s = stmt_get(h, &fs->ins, want))) {
    if (old >= 0) {
      sqlite3_stmt *d = stmt_get(h, &fs->del,
                                 "DELETE FROM intel_items_fts WHERE rowid=?1");
      if (d) { sqlite3_bind_int64(d, 1, old); sqlite3_step(d); sqlite3_reset(d); }
    }
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, seg_title ? seg_title : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, seg_body ? seg_body : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 4, ss, -1, SQLITE_TRANSIENT);
    /* ?5..?8 exist only in the v2 statement; binding an unused index on the
     * v1 one is a no-op range error, not a failure, but skip it anyway. */
    if (fts_index_is_v2(h)) {
      sqlite3_bind_text(s, 5, sl, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 6, sa, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 7, sg, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 8, sp, -1, SQLITE_TRANSIENT);
    }
    inserted = (sqlite3_step(s) == SQLITE_DONE);
    sqlite3_reset(s);
  } else {
    fprintf(stderr, "[intel] fts insert not preparable for %s (%s) — the "
                    "existing index row is left in place\n",
            uid, sqlite3_errmsg(h));
  }
  free(ss); free(sl); free(sa); free(sg); free(sp);
  if (!inserted) {
    fprintf(stderr, "[intel] fts insert failed for %s: %s\n", uid, sqlite3_errmsg(h));
    return;                       /* leave the existing map row alone */
  }
  sqlite3_int64 rid = sqlite3_last_insert_rowid(h);
  if ((s = stmt_get(h, &fs->map_put,
      "INSERT INTO intel_items_fts_uid_map(uid,rowid) VALUES(?1,?2)"
      " ON CONFLICT(uid) DO UPDATE SET rowid=excluded.rowid"))) {
    sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(s, 2, rid);
    sqlite3_step(s); sqlite3_reset(s);
  }
}

/* See intel.h. Deliberately routed through the same fts_write() the ingest
 * path uses rather than a second, subtly different mirror. */
int intel_fts_remirror(db_handle *db, const char *uid) {
  if (!db || !db->h || !uid || !*uid) return -1;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
        "SELECT title,body,summary,link,author,tags,properties"
        "  FROM intel_items WHERE uid=?1", -1, &s, NULL) != SQLITE_OK)
    return -1;
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  int rc = -1;
  if (sqlite3_step(s) == SQLITE_ROW) {
    /* Copied before fts_write() runs any statement of its own: the column
     * pointers belong to `s` and are invalidated by the next step/finalize. */
    const char *c;
    char *v[7];
    for (int i = 0; i < 7; i++) {
      c = (const char *)sqlite3_column_text(s, i);
      v[i] = c ? strdup(c) : NULL;
    }
    sqlite3_finalize(s);
    char *seg_t = fts_segment(v[0] ? v[0] : "");
    char *seg_b = fts_segment_body(v[1]);
    fts_stmts fs = {0};
    fts_write(db->h, &fs, uid, seg_t, seg_b, v[2], v[3], v[4],
              v[5] ? v[5] : "[]", v[6] ? v[6] : "{}");
    fts_stmts_free(&fs);
    free(seg_t); free(seg_b);
    for (int i = 0; i < 7; i++) free(v[i]);
    rc = 0;
  } else {
    sqlite3_finalize(s);
  }
  return rc;
}

/* ── uid: never truncated into a collision ───────────────────────────────
 *
 * The uid is "<source>|<remote_key>" (or the item's explicit uid) in a
 * 512-byte buffer, and it used to be snprintf'd straight in. A longer key was
 * cut at byte 511, so two records whose keys shared their first ~500 bytes —
 * a URL with a long common query string, a composite id_keys over long text
 * columns — got the SAME uid and the second overwrote the first: rule 4b's
 * silent collapse, produced by the sink itself, with `stored` counting one.
 *
 * Now: a key that fits is stored verbatim, exactly as before (so no existing
 * row's uid changes). One that would not fit keeps a readable prefix, cut on a
 * UTF-8 boundary, plus '#' and the SHA-256 of the WHOLE key — deterministic
 * across runs, so a re-fetch upserts the same row, and distinct for distinct
 * keys. Returns 0, or -1 when the item has neither uid nor remote_key. */
#define UID_CAP 512
#define UID_HASH_HEX 64

static int make_uid(char out[UID_CAP], const char *source_id, const intel_item *it) {
  const char *a, *sep, *b;
  if (it->uid && *it->uid)                  { a = it->uid; sep = ""; b = ""; }
  else if (it->remote_key && *it->remote_key) { a = source_id; sep = "|"; b = it->remote_key; }
  else return -1;
  size_t la = strlen(a), ls = strlen(sep), lb = strlen(b), n = la + ls + lb;
  if (n < UID_CAP) {
    memcpy(out, a, la); memcpy(out + la, sep, ls); memcpy(out + la + ls, b, lb);
    out[n] = '\0';
    return 0;
  }
  unsigned char d[SHA256_DIGEST_LENGTH];
  /* One-shot SHA256() would need the three parts joined into a heap copy of a
   * key that is, by construction, long. EVP keeps it streaming. */
  EVP_MD_CTX *md = EVP_MD_CTX_new();
  unsigned dl = 0;
  if (!md || EVP_DigestInit_ex(md, EVP_sha256(), NULL) != 1 ||
      EVP_DigestUpdate(md, a, la) != 1 || EVP_DigestUpdate(md, sep, ls) != 1 ||
      EVP_DigestUpdate(md, b, lb) != 1 || EVP_DigestFinal_ex(md, d, &dl) != 1) {
    EVP_MD_CTX_free(md);
    return -1;                    /* refuse rather than truncate into a collision */
  }
  EVP_MD_CTX_free(md);
  /* prefix + '#' + 64 hex + NUL == UID_CAP. The prefix is taken from the
   * joined key without materialising it. */
  size_t keep = UID_CAP - 1 - 1 - UID_HASH_HEX, o = 0;
  for (size_t i = 0; i < keep; i++) {
    char ch = i < la ? a[i] : i < la + ls ? sep[i - la] : b[i - la - ls];
    out[o++] = ch;
  }
  /* Back off a split multibyte sequence: a dangling lead/continuation byte
   * would make the uid invalid UTF-8 in every JSON response that carries it. */
  size_t cut = o;
  while (cut > 0 && ((unsigned char)out[cut - 1] & 0xC0) == 0x80) cut--;
  if (cut > 0 && ((unsigned char)out[cut - 1] & 0x80)) {
    unsigned char lead = (unsigned char)out[cut - 1];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (o - (cut - 1) < need) o = cut - 1;     /* incomplete: drop it */
  }
  out[o++] = '#';
  static const char hx[] = "0123456789abcdef";
  for (unsigned i = 0; i < dl && o + 2 < UID_CAP; i++) {
    out[o++] = hx[d[i] >> 4]; out[o++] = hx[d[i] & 15];
  }
  out[o] = '\0';
  return 0;
}

/* ── content hash: what makes a re-fetch "the same record" ──────────────
 *
 * Exactly the fields the upsert's DO UPDATE writes from the item — title,
 * body, summary, link, author, language, published_at, tags, properties,
 * native geometry (presence, lat, lon, GeoJSON), record_type, sub_source_id.
 * fetched_at is not in it (it is the time, not the content); neither are the
 * columns the upsert never overwrites (source_id, tenant_id). Each field is
 * length-prefixed, with NULL distinct from "", so no two different items can
 * produce the same byte stream. The leading version byte retires every stored
 * hash if this list ever changes — a stale hash can only cause a rewrite,
 * never a skipped one.
 *
 * SHA-256 truncated to 128 bits: compared only against the SAME uid's previous
 * content, so a collision would need two versions of one record to meet at
 * 2^-128. 16 bytes a row (~200 MB at 12.9M rows), not 64 of hex. */
#define CONTENT_HASH_LEN 16
#define CONTENT_HASH_VER 1

static void md_field(EVP_MD_CTX *md, const char *v) {
  unsigned char hdr[9];
  unsigned long long n = v ? (unsigned long long)strlen(v) : 0;
  hdr[0] = v ? 1 : 0;
  for (int i = 0; i < 8; i++) hdr[1 + i] = (unsigned char)(n >> (8 * i));
  EVP_DigestUpdate(md, hdr, sizeof hdr);
  if (n) EVP_DigestUpdate(md, v, (size_t)n);
}

/* 1 when `out` holds the hash; 0 when it could not be computed, in which case
 * the caller writes the row in full — the pre-hash behaviour. */
static int content_hash(sink_state *st, const intel_item *it,
                        unsigned char out[CONTENT_HASH_LEN]) {
  if (!st->md && !(st->md = EVP_MD_CTX_new())) return 0;
  EVP_MD_CTX *md = st->md;
  if (EVP_DigestInit_ex(md, EVP_sha256(), NULL) != 1) return 0;
  unsigned char ver = CONTENT_HASH_VER;
  EVP_DigestUpdate(md, &ver, 1);
  md_field(md, it->title);   md_field(md, it->body);  md_field(md, it->summary);
  md_field(md, it->link);    md_field(md, it->author); md_field(md, it->lang);
  md_field(md, it->published_at);
  md_field(md, it->tags_json ? it->tags_json : "[]");
  md_field(md, it->properties_json ? it->properties_json : "{}");
  char geo[64];
  if (it->has_geo) snprintf(geo, sizeof geo, "%.17g,%.17g", it->lat, it->lon);
  md_field(md, it->has_geo ? geo : NULL);
  md_field(md, it->geometry_geojson);
  md_field(md, it->record_type);
  md_field(md, it->sub_source_id);
  unsigned char d[EVP_MAX_MD_SIZE]; unsigned dl = 0;
  if (EVP_DigestFinal_ex(md, d, &dl) != 1 || dl < CONTENT_HASH_LEN) return 0;
  memcpy(out, d, CONTENT_HASH_LEN);
  return 1;
}

/* ── no credential in a stored record ─────────────────────────────────────
 *
 * Rows put API keys in request URLs (23 hp rows with `api_key={key}` /
 * `key={key}`, plus bespoke collectors), and collectors copy URLs into what
 * they store: hpengine's fetch-failure `url`, a notice's `failed_page_url` and
 * `next_run_resumes_at`, a record link the upstream built from the request.
 * Those rows live in the SHARED corpus (tenant legacy), readable by every user
 * through /api/intel and /api/export, so one 401 or timeout on such a row
 * published the platform key (audit 2026-11-07). core/evidence.c redacts its
 * custody record by parameter NAME; this is the net under every collector: the
 * VALUE of every credential-named environment variable that is set (…_KEY,
 * …_TOKEN, …_SECRET, …_PASSWORD, …APIKEY…, ≥ 12 characters so a short common
 * value is never mistaken for one) is replaced by "[redacted]" in each string
 * field before the row is written. Re-read every 60 s, because PUT /api/keys
 * sets a key at runtime. The request itself is untouched. */
#include <pthread.h>
#include <ctype.h>
extern char **environ;
#define SECRET_MAX 128
static pthread_mutex_t g_sec_mu = PTHREAD_MUTEX_INITIALIZER;
static char  *g_sec[SECRET_MAX];
static size_t g_sec_len[SECRET_MAX];
static int    g_nsec;
static time_t g_sec_at;

static int secret_name(const char *n, size_t len) {
  char u[128];
  if (len >= sizeof u) return 0;
  for (size_t i = 0; i < len; i++) u[i] = (char)toupper((unsigned char)n[i]);
  u[len] = 0;
  size_t l = len;
  #define ENDS(x) (l >= sizeof(x) - 1 && !strcmp(u + l - (sizeof(x) - 1), x))
  int hit = ENDS("_KEY") || ENDS("_TOKEN") || ENDS("_SECRET") ||
            ENDS("_PASSWORD") || ENDS("_PASS") || strstr(u, "APIKEY") ||
            strstr(u, "API_KEY") || strstr(u, "ACCESS_TOKEN");
  #undef ENDS
  return hit;
}

static void secrets_refresh_locked(time_t now) {
  for (int i = 0; i < g_nsec; i++) free(g_sec[i]);
  g_nsec = 0;
  for (char **e = environ; e && *e && g_nsec < SECRET_MAX; e++) {
    const char *eq = strchr(*e, '=');
    if (!eq || !secret_name(*e, (size_t)(eq - *e))) continue;
    size_t vl = strlen(eq + 1);
    if (vl < 12) continue;
    char *v = strdup(eq + 1);
    if (!v) continue;
    g_sec[g_nsec] = v; g_sec_len[g_nsec] = vl; g_nsec++;
  }
  g_sec_at = now;
}

/* A malloc'd copy of `v` with every secret value replaced, or NULL when `v`
 * holds none (the common case, which costs one strstr per secret). Caller
 * holds g_sec_mu. */
static char *secrets_scrub_locked(const char *v) {
  if (!v || !*v || g_nsec == 0) return NULL;
  char *cur = NULL;
  for (int i = 0; i < g_nsec; i++) {
    const char *src = cur ? cur : v;
    if (!strstr(src, g_sec[i])) continue;
    size_t n = 0, kl = g_sec_len[i];
    for (const char *p = strstr(src, g_sec[i]); p; p = strstr(p + kl, g_sec[i])) n++;
    static const char RED[] = "[redacted]";
    size_t ol = strlen(src) - n * kl + n * (sizeof RED - 1);
    char *o = malloc(ol + 1), *w = o;
    if (!o) continue;
    const char *r = src;
    for (const char *p = strstr(r, g_sec[i]); p; p = strstr(r, g_sec[i])) {
      memcpy(w, r, (size_t)(p - r)); w += p - r;
      memcpy(w, RED, sizeof RED - 1); w += sizeof RED - 1;
      r = p + kl;
    }
    strcpy(w, r);
    free(cur);
    cur = o;
  }
  return cur;
}

static int emit_raw(struct intel_sink *self, const intel_item *it);
static int emit(struct intel_sink *self, const intel_item *it) {
  pthread_mutex_lock(&g_sec_mu);
  time_t now = time(NULL);
  if (now - g_sec_at >= 60) secrets_refresh_locked(now);
  if (g_nsec == 0) { pthread_mutex_unlock(&g_sec_mu); return emit_raw(self, it); }
  intel_item c = *it;
  const char **f[] = { &c.uid, &c.remote_key, &c.title, &c.body, &c.summary,
                       &c.link, &c.author, &c.properties_json, &c.tags_json,
                       &c.geometry_geojson };
  enum { NF = (int)(sizeof f / sizeof f[0]) };
  char *own[NF] = {0};
  int any = 0;
  for (int i = 0; i < NF; i++) {
    own[i] = secrets_scrub_locked(*f[i]);
    if (own[i]) { *f[i] = own[i]; any = 1; }
  }
  pthread_mutex_unlock(&g_sec_mu);
  int rc = emit_raw(self, any ? &c : it);
  for (int i = 0; i < NF; i++) free(own[i]);
  return rc;
}

/* Test hook: forget the cached secret set so the next emit re-reads the
 * environment (tests set a key and emit within the same second). */
void intel_secrets_reset(void) {
  pthread_mutex_lock(&g_sec_mu);
  g_sec_at = 0;
  pthread_mutex_unlock(&g_sec_mu);
}

/* What emit_row() leaves for after the COMMIT when it runs inside a batch. */
typedef struct {
  char uid[UID_CAP];
  int  ok, notice, changes, is_new;
  char *seg_title, *seg_body;       /* owned; NULL on the unchanged path */
} row_post;

/* One record. `post` NULL: its own transaction and its after-commit work, as
 * always. `post` set: the caller holds one transaction for the whole batch,
 * so this neither begins nor commits, a failed statement undoes only itself,
 * and the after-commit work is handed back in *post. */
static int emit_row(sink_state *st, const intel_item *it, row_post *post) {
  sqlite3 *h = st->db->h;
  /* Statements belong to a connection; a sink re-pointed at another handle
   * (never done today) must not step a statement from the old one. */
  if (st->stmt_db != h) { sink_stmts_free(st); st->stmt_db = h; }

  /* uid: explicit → "<source>|<remote_key>" (see make_uid for the long-key
   * rule). */
  char uid[UID_CAP];
  if (make_uid(uid, st->source_id, it) != 0) {
    fprintf(stderr, "[intel] %s: item without uid/remote_key skipped\n",
            st->source_id);
    return -1;
  }

  char fetched[40]; jo_iso_now_ms(fetched, sizeof fetched);
  int has_geo = it->has_geo;
  const char *geom_src = has_geo ? "native" : NULL;
  unsigned char ch[CONTENT_HASH_LEN];
  int have_hash = content_hash(st, it, ch);

  /* Is this genuinely a new row? source.h documents emit() as "1 if a NEW
   * row, 0 if updated", but that was never true: after
   * "INSERT ... ON CONFLICT(uid) DO UPDATE" sqlite3_changes() is 1 either
   * way, so emit() always returned 1. One indexed PK probe makes the
   * documented contract real.
   *
   * This matters now that alert_eval hangs off ingest: without it, a rule
   * with dedup_window_sec=0 would re-fire on every scheduled refresh of an
   * unchanged item — a collector on a 60s interval would emit an alert a
   * minute, forever. No existing caller branches on the return value
   * (checked across all 569 emit() call sites), so tightening it is safe.
   *
   * The same probe reads the row's content hash and whether it has a search
   * index row, for the unchanged-re-fetch decision below. */
  int is_new = 1, unchanged = 0;
  {
    sqlite3_stmt *ex = stmt_get(h, &st->q_probe,
      "SELECT i.content_hash,"
      "       EXISTS(SELECT 1 FROM intel_items_fts_uid_map m WHERE m.uid=i.uid)"
      "  FROM intel_items i WHERE i.uid=?1");
    if (ex) {
      sqlite3_bind_text(ex, 1, uid, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(ex) == SQLITE_ROW) {
        is_new = 0;
        const void *old = sqlite3_column_blob(ex, 0);
        unchanged = have_hash && old &&
                    sqlite3_column_bytes(ex, 0) == CONTENT_HASH_LEN &&
                    memcmp(old, ch, CONTENT_HASH_LEN) == 0 &&
                    sqlite3_column_int(ex, 1);
      }
      sqlite3_reset(ex);
    }
  }

  /* UNCHANGED RE-FETCH. Most scheduled runs re-read a feed that has not
   * moved, and every one of those records used to be rewritten in full: the
   * row and its ten-plus indexes (fetched_at is in four of them), a DELETE and
   * re-INSERT of its FTS row — which also wiped `keywords` and sent
   * translate.c back to re-sync it — the uid_map upsert, and a MeCab pass for
   * simhash. Measured (tests/bench/bench_sink_rewrite.c, 20,000 records): the
   * second, identical pass appended 2.66 GB to the WAL, 132.9 KB per record.
   *
   * When the stored hash says nothing changed — and the row is in the search
   * index, so a row that lost its FTS row still self-heals here as it always
   * did — the only write is `last_seen_at`, an unindexed column. fetched_at is
   * deliberately NOT moved: it now means "when this content was written", which
   * is what its readers want. The embedding pod re-examines any row whose
   * fetched_at passes its last look (embed_pod.c, DELTA), so bumping it would
   * re-queue every unchanged row of every scheduled feed; the time-window and
   * date-fallback filters (COALESCE(published_at, fetched_at)) would otherwise
   * show an undated, unchanged record as new on every refresh. The one reader
   * that means "last time the source was fetched" — the per-source freshness
   * in intelapi_intel_sources_view() — reads last_seen_at.
   *
   * `stored` counts it exactly as before (distinct uids left behind), and it
   * is not new, so no alert fires — the same answers the full path gives. */
  if (unchanged) {
    sqlite3_stmt *t = stmt_get(h, &st->q_touch,
      "UPDATE intel_items SET last_seen_at=?2 WHERE uid=?1");
    int trc = SQLITE_ERROR;
    if (t) {
      sqlite3_bind_text(t, 1, uid, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(t, 2, fetched, -1, SQLITE_TRANSIENT);
      trc = sqlite3_step(t);
      sqlite3_reset(t);
    }
    if (trc != SQLITE_DONE) {
      fprintf(stderr, "[intel] %s: last_seen_at update failed for %s (%s) — "
                      "row not counted\n", st->source_id, uid, sqlite3_errmsg(h));
      return -1;
    }
    if (post) {
      snprintf(post->uid, sizeof post->uid, "%s", uid);
      post->ok = 1; post->notice = intel_item_is_notice(it);
      return 0;
    }
    if (seen_add(st, uid) && intel_item_is_notice(it)) st->seen_notice_n++;
    return 0;
  }

  /* Segmented once, used twice: the FTS mirror inside the transaction and the
   * simhash fingerprint after it. */
  char *seg_title = fts_segment(it->title ? it->title : "");
  char *seg_body  = fts_segment_body(it->body);

  if (!post) sqlite3_exec(h, "BEGIN", NULL, NULL, NULL);
  sqlite3_stmt *s = stmt_get(h, &st->q_upsert, SQL_UPSERT);
  if (!s) {
    if (!post) sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);
    free(seg_title); free(seg_body);
    return -1;
  }
  bind_txt(s, 1, uid);
  bind_txt(s, 2, st->source_id);
  bind_txt(s, 3, it->title);
  bind_txt(s, 4, it->body);
  bind_txt(s, 5, it->summary);
  bind_txt(s, 6, it->link);
  bind_txt(s, 7, it->author);
  bind_txt(s, 8, it->lang);
  bind_txt(s, 9, it->published_at);
  bind_txt(s, 10, fetched);
  bind_txt(s, 11, it->tags_json ? it->tags_json : "[]");
  bind_txt(s, 12, it->properties_json ? it->properties_json : "{}");
  if (has_geo) { sqlite3_bind_double(s, 13, it->lat); sqlite3_bind_double(s, 14, it->lon); }
  else { sqlite3_bind_null(s, 13); sqlite3_bind_null(s, 14); }
  bind_txt(s, 15, geom_src);
  bind_txt(s, 16, has_geo ? fetched : NULL);
  bind_txt(s, 17, it->record_type);
  bind_txt(s, 18, it->sub_source_id);
  bind_txt(s, 19, it->geometry_geojson);
  bind_txt(s, 20, st->tenant_id[0] ? st->tenant_id : "legacy");
  if (have_hash) sqlite3_bind_blob(s, 21, ch, CONTENT_HASH_LEN, SQLITE_TRANSIENT);
  else           sqlite3_bind_null(s, 21);
  int rc = sqlite3_step(s);
  sqlite3_reset(s);
  if (rc != SQLITE_DONE) {
    if (!post) sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);
    else fprintf(stderr, "[intel] %s: upsert failed for %s (%s) — row not stored\n",
                 st->source_id, uid, sqlite3_errmsg(h));
    free(seg_title); free(seg_body);
    return -1;
  }

  int changes = sqlite3_changes(h); /* 1 insert, or update */
  fts_write(h, &st->fts, uid, seg_title, seg_body, it->summary, it->link,
            it->author, it->tags_json ? it->tags_json : "[]",
            it->properties_json ? it->properties_json : "{}");
  /* THE COMMIT IS THE WRITE. Its return code used to be ignored, so a COMMIT
   * that failed (SQLITE_FULL on a full volume, SQLITE_IOERR, a lock that
   * could not be had) left emit() returning success for a row that was never
   * written, and `stored` counting it. Roll back explicitly — some failures
   * leave the transaction open on this connection, and the next emit's BEGIN
   * would then fail and fold it into an unrelated row's transaction. */
  if (post) {
    snprintf(post->uid, sizeof post->uid, "%s", uid);
    post->ok = 1; post->notice = intel_item_is_notice(it);
    post->changes = changes; post->is_new = is_new;
    post->seg_title = seg_title; post->seg_body = seg_body;
    return (changes && is_new) ? 1 : 0;
  }
  if (sqlite3_exec(h, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
    fprintf(stderr, "[intel] %s: COMMIT failed for %s (%s) — row not stored\n",
            st->source_id, uid, sqlite3_errmsg(h));
    sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);
    free(seg_title); free(seg_body);
    return -1;
  }
  /* Rule 4b (see the block at the top of this file). Counted only once the
   * COMMIT has succeeded, so the set holds exactly the uids that are now
   * rows. */
  if (seen_add(st, uid) && intel_item_is_notice(it)) st->seen_notice_n++;

  /* Alert matching (roadmap P0.1) — AFTER the commit, never inside it. An
   * alert write must not be able to roll back the ingest that produced it,
   * and a rule evaluation must see the row it is evaluating. Only new rows
   * are evaluated; re-ingest of an unchanged item is not news. */
  if (changes && is_new)
    alert_eval_on_item(st->db, st->tenant_id[0] ? st->tenant_id : "legacy", uid);

  /* Near-duplicate clustering (roadmap 25). Deliberately NOT gated on is_new:
   * an UPDATE can change title/body, and a stale fingerprint would cluster the
   * row by text it no longer has. */
  if (changes)
    simhash_on_item_segmented(st->db, st->tenant_id[0] ? st->tenant_id : "legacy",
                              uid, seg_title, seg_body);
  free(seg_title); free(seg_body);

  return (changes && is_new) ? 1 : 0;
}

static char *dupz(const char *x) { return x ? strdup(x) : NULL; }
static void item_free(intel_item *c) {
  free((char *)c->uid); free((char *)c->remote_key); free((char *)c->title);
  free((char *)c->body); free((char *)c->summary); free((char *)c->link);
  free((char *)c->author); free((char *)c->lang); free((char *)c->published_at);
  free((char *)c->geometry_geojson); free((char *)c->record_type);
  free((char *)c->sub_source_id); free((char *)c->properties_json);
  free((char *)c->tags_json);
  memset(c, 0, sizeof *c);
}
static void item_copy(intel_item *c, const intel_item *it) {
  *c = *it;
  c->uid = dupz(it->uid); c->remote_key = dupz(it->remote_key);
  c->title = dupz(it->title); c->body = dupz(it->body);
  c->summary = dupz(it->summary); c->link = dupz(it->link);
  c->author = dupz(it->author); c->lang = dupz(it->lang);
  c->published_at = dupz(it->published_at);
  c->geometry_geojson = dupz(it->geometry_geojson);
  c->record_type = dupz(it->record_type);
  c->sub_source_id = dupz(it->sub_source_id);
  c->properties_json = dupz(it->properties_json);
  c->tags_json = dupz(it->tags_json);
}

/* Write everything waiting, in ONE transaction, then do each row's
 * after-commit work. A row whose statement fails is counted and the rest of
 * the batch still commits; a COMMIT that fails loses the whole batch, and
 * every row of it is counted as failed — nothing is reported stored that is
 * not a row. */
/* WHO HOLDS THE WRITER LOCK. Measured 2026-12-06: 8,604 batches of 64
 * records refused "database is locked" in one ten-hour run, with every
 * scheduled worker waiting 30 s (busy_timeout) for BEGIN IMMEDIATE. That is
 * either one writer holding the lock past 30 s or forty writers queued behind
 * batches that each hold it for a second or more, and the remedies differ.
 * Each batch's wait and hold are timed; once a minute the worst of each is
 * printed, and a refusal names every statement open for 10 s or more
 * (core/db.c's trace registry), at most once every 30 s. */
static long long lock_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static pthread_mutex_t g_lock_mu = PTHREAD_MUTEX_INITIALIZER;
static long long g_lock_win, g_lock_last_diag;
static long long g_lock_max_wait, g_lock_max_hold, g_lock_sum_hold;
static long g_lock_batches, g_lock_refused;
static char g_lock_max_hold_src[96];
static void lock_note(sqlite3 *h, const char *src, int n, long long wait_ms,
                      long long hold_ms, const char *step) {
  long long now = lock_now_ms();
  int refused = strcmp(step, "ok") != 0, diag = 0;
  char line[256] = "";
  pthread_mutex_lock(&g_lock_mu);
  if (!g_lock_win) g_lock_win = now;
  g_lock_batches++;
  if (refused) g_lock_refused++;
  if (wait_ms > g_lock_max_wait) g_lock_max_wait = wait_ms;
  if (hold_ms > 0) g_lock_sum_hold += hold_ms;
  if (hold_ms > g_lock_max_hold) {
    g_lock_max_hold = hold_ms;
    snprintf(g_lock_max_hold_src, sizeof g_lock_max_hold_src, "%s (%d rows)", src ? src : "?", n);
  }
  if (now - g_lock_win >= 60000) {
    snprintf(line, sizeof line, "[intel] write lock, last %llds: %ld batches, %ld refused, "
             "wait max %lld ms, hold mean %lld / max %lld ms by %s",
             (now - g_lock_win) / 1000, g_lock_batches, g_lock_refused, g_lock_max_wait,
             g_lock_batches ? g_lock_sum_hold / g_lock_batches : 0, g_lock_max_hold,
             g_lock_max_hold_src);
    g_lock_win = now; g_lock_batches = g_lock_refused = 0;
    g_lock_max_wait = g_lock_max_hold = g_lock_sum_hold = 0; g_lock_max_hold_src[0] = 0;
  }
  if (refused && now - g_lock_last_diag >= 30000) { g_lock_last_diag = now; diag = 1; }
  pthread_mutex_unlock(&g_lock_mu);
  if (line[0]) fprintf(stderr, "%s\n", line);
  if (diag) {
    char buf[3072];
    if (db_readers_summary(buf, sizeof buf, h, 10) > 0)
      fprintf(stderr, "[intel] %s refused at %s after %lld ms; open 10 s or more: %s\n",
              src ? src : "?", step, wait_ms, buf);
    else
      fprintf(stderr, "[intel] %s refused at %s after %lld ms; no statement open 10 s or more\n",
              src ? src : "?", step, wait_ms);
  }
}

/* ONE QUEUE FOR THE RECORD WRITERS, FIRST COME FIRST SERVED.
 *
 * Every scheduled worker writes its records through its own connection, and
 * SQLite admits one writer at a time. Its busy handler is not a queue: a
 * waiting connection sleeps and polls, a newcomer can take the lock between
 * two polls, and an unlucky waiter loses for its whole busy_timeout. Measured
 * 2026-12-06 on the live 117 GB database with 40 workers: 150-280 batches a
 * minute holding the lock 150-270 ms each (max ~1.8 s), and 4-16 of them a
 * minute refused at BEGIN after the full 30 s - 64 records lost each time,
 * 8,604 batches over one ten-hour run.
 *
 * So the batches queue here, in ticket order, before they ask SQLite. A batch
 * waits as long as the batches ahead of it take and is never overtaken. What
 * still competes for the lock is only the writes outside this queue (run
 * bookkeeping, pods), which are short. */
static pthread_mutex_t g_wq_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_wq_cv = PTHREAD_COND_INITIALIZER;
static unsigned long   g_wq_next, g_wq_serving;
static void wq_enter(void) {
  pthread_mutex_lock(&g_wq_mu);
  unsigned long me = g_wq_next++;
  while (me != g_wq_serving) pthread_cond_wait(&g_wq_cv, &g_wq_mu);
  pthread_mutex_unlock(&g_wq_mu);
}
static void wq_leave(void) {
  pthread_mutex_lock(&g_wq_mu);
  g_wq_serving++;
  pthread_cond_broadcast(&g_wq_cv);
  pthread_mutex_unlock(&g_wq_mu);
}
/* BEGIN IMMEDIATE, asked again when it is refused: nothing has been written
 * yet, so a retry cannot double anything, and a refused BEGIN used to drop the
 * whole batch. Three asks of busy_timeout each. */
static int begin_write(sqlite3 *h) {
  for (int i = 0; i < 3; i++) {
    if (sqlite3_exec(h, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK) return 1;
    int ec = sqlite3_errcode(h);
    if (ec != SQLITE_BUSY && ec != SQLITE_LOCKED) return 0;
  }
  return 0;
}

static void batch_flush(sink_state *st) {
  int n = st->batch_n;
  if (n <= 0) return;
  sqlite3 *h = st->db->h;
  if (st->stmt_db != h) { sink_stmts_free(st); st->stmt_db = h; }
  row_post *post = calloc((size_t)n, sizeof *post);
  if (!post) {                       /* no memory for a batch: row by row */
    for (int i = 0; i < n; i++) {
      if (emit_row(st, &st->batch[i], NULL) < 0) st->failed++;
      item_free(&st->batch[i]);
    }
    st->batch_n = 0;
    return;
  }
  long long tw0 = lock_now_ms();
  wq_enter();
  int began = begin_write(h);
  long long tw1 = lock_now_ms();
  int committed = 0;
  if (began) {
    for (int i = 0; i < n; i++)
      if (emit_row(st, &st->batch[i], &post[i]) < 0) st->failed++;
    committed = sqlite3_exec(h, "COMMIT", NULL, NULL, NULL) == SQLITE_OK;
  }
  if (began && !committed) sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);
  wq_leave();
  lock_note(h, st->source_id, n, tw1 - tw0, began ? lock_now_ms() - tw1 : -1,
            began ? (committed ? "ok" : "COMMIT") : "BEGIN");
  if (!committed) {
    fprintf(stderr, "[intel] %s: batch of %d record(s) not stored (%s)\n",
            st->source_id, n, sqlite3_errmsg(h));
    for (int i = 0; i < n; i++) if (post[i].ok || !began) st->failed++;
  } else {
    const char *ten = st->tenant_id[0] ? st->tenant_id : "legacy";
    for (int i = 0; i < n; i++) {
      if (!post[i].ok) continue;
      if (seen_add(st, post[i].uid) && post[i].notice) st->seen_notice_n++;
      if (post[i].changes && post[i].is_new)
        alert_eval_on_item(st->db, ten, post[i].uid);
    }
    /* The fingerprints are a second write per row; one transaction for the
     * batch's, for the same reason as the rows'. Losing it loses only the
     * near-duplicate clustering of these rows, never the rows. */
    wq_enter();
    int sb = begin_write(h);
    for (int i = 0; i < n; i++)
      if (post[i].ok && post[i].changes && post[i].seg_title)
        simhash_on_item_segmented(st->db, ten, post[i].uid,
                                  post[i].seg_title, post[i].seg_body);
    if (sb && sqlite3_exec(h, "COMMIT", NULL, NULL, NULL) != SQLITE_OK)
      sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);
    wq_leave();
  }
  for (int i = 0; i < n; i++) {
    free(post[i].seg_title); free(post[i].seg_body);
    item_free(&st->batch[i]);
  }
  free(post);
  st->batch_n = 0;
}

/* Items wait at most this long for the batch to fill (a websocket collector
 * can emit one record a minute). Checked on the next emit and at the end of
 * the run; nothing is held open in between. */
#define BATCH_MAX_AGE_MS 2000

static int emit_raw(struct intel_sink *self, const intel_item *it) {
  sink_state *st = self->ctx;
  if (st->batch_cap <= 0) {
    row_post *none = NULL;
    int r = emit_row(st, it, none);
    return r;
  }
  if (st->batch_n == 0) st->batch_t0 = jo_mono_ms();
  item_copy(&st->batch[st->batch_n++], it);
  if (st->batch_n >= st->batch_cap ||
      jo_mono_ms() - st->batch_t0 >= BATCH_MAX_AGE_MS)
    batch_flush(st);
  return 0;
}

void intel_sink_set_batch(intel_sink *k, int n) {
  if (!k || !k->ctx || k->emit != emit) return;
  sink_state *st = k->ctx;
  batch_flush(st);
  if (n > 4096) n = 4096;
  free(st->batch); st->batch = NULL; st->batch_cap = 0;
  if (n > 1 && (st->batch = calloc((size_t)n, sizeof *st->batch)))
    st->batch_cap = n;
}

void intel_sink_flush(intel_sink *k) {
  if (!k || !k->ctx || k->emit != emit) return;
  batch_flush(k->ctx);
}

long intel_sink_failed(const intel_sink *k) {
  if (!k || !k->ctx || k->emit != emit) return 0;
  return ((const sink_state *)k->ctx)->failed;
}

/* emit() for a sink that failed to allocate its state. This runs on every
 * collector/dispatch worker thread once per source per cycle — under real
 * memory pressure an unchecked calloc here would take down the whole run on
 * a NULL sink_state dereference. Refusing every emit is the same "degrade,
 * don't crash" contract intel_sink_stored()/intel_sink_rebind() already give
 * a non-intel-sink ctx (their `k->emit != emit` check makes this sink fail
 * both the same way): the source's records are lost for this run, reported
 * as refused rather than losing the process. */
static int emit_oom(struct intel_sink *self, const intel_item *it) {
  (void)self; (void)it;
  return -1;
}

intel_sink intel_sink_make(db_handle *db, const char *source_id,
                           const char *tenant_id) {
  sink_state *st = calloc(1, sizeof *st);
  if (!st) {
    fprintf(stderr, "[intel] %s: OOM allocating sink state; every emit this "
                    "run will be refused\n", source_id ? source_id : "unknown");
    intel_sink k; k.ctx = NULL; k.emit = emit_oom;
    return k;
  }
  st->magic = SINK_MAGIC;
  st->db = db;
  st->seen_exact = 1;
  snprintf(st->source_id, sizeof st->source_id, "%s", source_id ? source_id : "unknown");
  if (tenant_id) snprintf(st->tenant_id, sizeof st->tenant_id, "%s", tenant_id);
  intel_sink k; k.ctx = st; k.emit = emit;
  return k;
}

/* See intel.h. The `sink->emit == emit` test is not paranoia: the scheduler
 * hands collectors a COUNTING WRAPPER around this sink, and asking the wrapper
 * for its stored count would read a foreign ctx as a sink_state. Refusing is
 * the only safe answer; a caller must pass the sink make() returned. */
long intel_sink_stored(const intel_sink *k, int *exact) {
  if (exact) *exact = 1;
  if (!k || !k->ctx || k->emit != emit) return -1;
  batch_flush((sink_state *)k->ctx);   /* waiting rows are not stored yet */
  const sink_state *st = k->ctx;
  if (exact) *exact = st->seen_exact;
  return (long)st->seen_n;
}

long intel_sink_stored_notices(const intel_sink *k) {
  if (!k || !k->ctx || k->emit != emit) return -1;
  batch_flush((sink_state *)k->ctx);
  const sink_state *st = k->ctx;
  return (long)st->seen_notice_n;
}

/* The db_handle is borrowed; the sink owns the distinct-uid table, the cached
 * statements and the digest context (released by intel_sink_free). */
int intel_sink_rebind(const intel_sink *base, const char *source_id,
                      intel_sink *out) {
  if (!base || !base->ctx || !source_id || !*source_id || !out) return 0;
  const sink_state *b = (const sink_state *)base->ctx;
  if (b->magic != SINK_MAGIC) return 0;    /* not an intel sink — refuse */
  *out = intel_sink_make(b->db, source_id, b->tenant_id[0] ? b->tenant_id : NULL);
  return 1;
}

int intel_sink_rebind_tenant(const intel_sink *base, const char *source_id,
                             const char *tenant_id, intel_sink *out) {
  if (!base || !base->ctx || !source_id || !*source_id || !out ||
      !tenant_id || !*tenant_id) return 0;
  const sink_state *b = (const sink_state *)base->ctx;
  if (b->magic != SINK_MAGIC) return 0;    /* not an intel sink — refuse */
  *out = intel_sink_make(b->db, source_id, tenant_id);
  return 1;
}

void intel_sink_free(intel_sink *k) {
  if (!k || !k->ctx) return;
  sink_state *st = k->ctx;
  if (k->emit == emit) batch_flush(st);   /* never drop what is still waiting */
  free(st->batch);
  /* Before the connection closes: sqlite3_close() refuses (SQLITE_BUSY) a
   * connection that still has prepared statements. */
  sink_stmts_free(st);
  EVP_MD_CTX_free(st->md);
  free(st->seen);
  free(st);
  k->ctx = NULL;
  k->emit = NULL;
}
