/* tests/unit/test_service_vec.c — semantic service routing (core/service_vec.c)
 * against a stub embedding server, with no model and no network beyond
 * loopback.
 *
 * WHAT IS BEING PROTECTED. This module decides WHICH services a
 * natural-language query is routed to. Every way it can fail is quiet:
 *
 *   1. It must be completely INERT with no JO_EMBED_URL — no table created, no
 *      query attempted, NULL returned so the caller keeps the registry-order
 *      path. A module that half-activates would replace a bounded-but-honest
 *      menu with an empty one.
 *   2. A build must be all-or-nothing. A partial index answers confidently
 *      from whatever fraction embedded before the failure, which is the
 *      "confident wrong answer" rule 4d is about.
 *   3. The catalogue must STATE that it is a subset (rule 2: a bounded view
 *      announces its bound) and must carry descriptions — dropping them is the
 *      thing the registry-order path had to do and this exists to avoid.
 *   4. The ids handed back must be exactly the ids listed, because the caller
 *      builds the model's permitted enum from them. Briefing and vocabulary
 *      diverging means the model reads about a service it cannot name.
 *   5. Ranking must actually depend on the query — a router that returns the
 *      same K for every question is registry order wearing a hat.
 *   6. A model or dimension change must REBUILD rather than compare vectors
 *      across two embedding spaces (embed_pod.h's rule, restated here).
 *
 * The stub server is a hashed bag-of-words, not a model: it makes ranking
 * DETERMINISTIC and query-dependent, which is what these invariants need. It
 * says nothing about embedding quality and is not claimed to.
 *
 * Includes service_vec.c directly to reach its statics, so run.sh links every
 * object EXCEPT obj/core/service_vec.o and obj/main.o. */

#include "../../core/service_vec.c"

#include <assert.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t g_stub = 0;
static int   g_port = 0;

/* The stub, inline, so the test needs no external file. */
static const char *STUB_PY =
  "import hashlib,json,os,re\n"
  "from http.server import BaseHTTPRequestHandler,HTTPServer\n"
  "D=int(os.environ.get('D','64'));M=os.environ.get('M','stub-a')\n"
  "def vec(t):\n"
  " v=[0.0]*D\n"
  " for w in re.findall(r'[a-z0-9]+',(t or '').lower()):\n"
  "  v[int(hashlib.sha1(w.encode()).hexdigest()[:8],16)%D]+=1.0\n"
  " n=sum(x*x for x in v)**0.5\n"
  " return [x/n for x in v] if n else v\n"
  "class H(BaseHTTPRequestHandler):\n"
  " def s(self,o,c=200):\n"
  "  b=json.dumps(o).encode();self.send_response(c)\n"
  "  self.send_header('Content-Type','application/json')\n"
  "  self.send_header('Content-Length',str(len(b)));self.end_headers()\n"
  "  self.wfile.write(b)\n"
  " def do_GET(self):\n"
  "  self.s({'data':[{'id':M}]}) if '/v1/models' in self.path else self.s({'ok':1})\n"
  " def do_POST(self):\n"
  "  n=int(self.headers.get('Content-Length',0))\n"
  "  b=json.loads(self.rfile.read(n) or b'{}');i=b.get('input',[])\n"
  "  i=[i] if isinstance(i,str) else i\n"
  "  self.s({'data':[{'index':k,'embedding':vec(t)} for k,t in enumerate(i)]})\n"
  " def log_message(self,*a):pass\n"
  "HTTPServer(('127.0.0.1',int(os.environ['P'])),H).serve_forever()\n";

static void stub_stop(void) {
  if (g_stub > 0) { kill(g_stub, SIGKILL); waitpid(g_stub, NULL, 0); g_stub = 0; }
}

/* Is anything already answering on `port`? Used to refuse a port we do not own.
 *
 * WHY THIS EXISTS. The stub used to bind a FIXED 18099. When a run of this
 * test aborted (an assert, or TSan halting it) its python child outlived the
 * process, and the next run's stub then failed to bind while the poll below
 * happily succeeded against the ORPHAN — a server nobody could stop, possibly
 * left at a different dimension by the test case that had crashed. The visible
 * symptoms were "indexed 1838 of 1846" and a `failed build` case that passed
 * because the stub it thought it had killed was still answering. Both are
 * environment, not product, and both look exactly like a real regression at
 * 2 a.m. Own the port or fail. */
static int port_busy(int port) {
  char url[128];
  snprintf(url, sizeof url, "http://127.0.0.1:%d", port);
  llm_client c = { .http = NULL, .base_url = url, .interactive = 1 };
  const char *t[1] = { "ping" };
  float *v = NULL; int d = 0; llm_status st;
  int ok = (llm_embed(&c, t, 1, &v, &d, 500, &st) == 0);
  free(v);
  return ok;
}

/* Start the stub on `port` with dimension `dim` and model name `model`.
 * `port` is a starting point: if it is occupied the next free one is used, so
 * two runs of this suite (or one run plus a leaked child) cannot collide. */
static int stub_start(int port, int dim, const char *model) {
  stub_stop();
  for (int tries = 0; tries < 40 && port_busy(port); tries++) port++;
  if (port_busy(port)) return -1;                 /* nothing free nearby */
  char path[256];
  snprintf(path, sizeof path, "/tmp/jo_svec_stub_%d.py", (int)getpid());
  FILE *f = fopen(path, "w");
  if (!f) return -1;
  fputs(STUB_PY, f);
  fclose(f);
  pid_t p = fork();
  if (p < 0) return -1;
  if (p == 0) {
    char ds[16], ps[16];
    snprintf(ds, sizeof ds, "%d", dim);
    snprintf(ps, sizeof ps, "%d", port);
    setenv("D", ds, 1); setenv("P", ps, 1); setenv("M", model, 1);
    if (!freopen("/dev/null", "w", stderr)) { /* stub noise is harmless */ }
    execlp("python3", "python3", path, (char *)NULL);
    _exit(127);
  }
  g_stub = p; g_port = port;
  /* Wait for it to answer rather than sleeping a guess. */
  char url[128];
  snprintf(url, sizeof url, "http://127.0.0.1:%d", port);
  for (int i = 0; i < 100; i++) {
    llm_client c = { .http = NULL, .base_url = url, .interactive = 1 };
    const char *t[1] = { "ping" };
    float *v = NULL; int d = 0; llm_status st;
    if (llm_embed(&c, t, 1, &v, &d, 2000, &st) == 0 && d == dim) { free(v); return 0; }
    free(v);
    usleep(100000);
  }
  return -1;
}

static void use_stub(int port) {
  char url[128];
  snprintf(url, sizeof url, "http://127.0.0.1:%d", port);
  setenv("JO_EMBED_URL", url, 1);
}

/* 1: inert with no embedding server. */
static void test_inert(db_handle *db) {
  unsetenv("JO_EMBED_URL");
  assert(service_vec_build(db) == 0);
  osint_catalogue_note n = {0};
  char **ids = NULL; int cnt = -1;
  char *cat = service_vec_catalogue(db, "who owns example.com", 0, &n, &ids, &cnt);
  assert(cat == NULL);          /* caller must fall back */
  assert(ids == NULL && cnt == 0);
  /* and nothing was created on the way */
  sqlite3_stmt *s = NULL;
  int found = 0;
  if (sqlite3_prepare_v2(db->h,
        "SELECT count(*) FROM sqlite_master WHERE name LIKE 'service_vec%'",
        -1, &s, NULL) == SQLITE_OK) {
    if (sqlite3_step(s) == SQLITE_ROW) found = sqlite3_column_int(s, 0);
    sqlite3_finalize(s);
  }
  assert(found == 0);
  printf("  inert without JO_EMBED_URL: ok\n");
}

/* 2 + 3 + 4: build, then a catalogue that discloses its bound, keeps
 * descriptions, and hands back exactly the ids it listed. */
static void test_build_and_catalogue(db_handle *db) {
  use_stub(g_port);
  int n = service_vec_build(db);
  assert(n > 0);
  printf("  indexed %d source cards\n", n);

  /* idempotent: an unchanged registry must not re-embed */
  int again = service_vec_build(db);
  assert(again == n);

  osint_catalogue_note note = {0};
  char **ids = NULL; int cnt = 0;
  char *cat = service_vec_catalogue(db, "who owns this domain name registrar whois",
                                    12, &note, &ids, &cnt);
  assert(cat != NULL);
  assert(cnt > 0 && cnt <= 12);
  assert(note.shown == cnt);
  assert(note.total >= note.shown);
  assert(note.descriptions == 1);            /* descriptions survive */
  /* the bound is stated in-band, and says HOW the subset was chosen */
  assert(strstr(cat, "registered entity-pivot services") != NULL);
  assert(strstr(cat, "embedding similarity") != NULL);
  /* every id handed back appears in the text the model will read */
  for (int i = 0; i < cnt; i++) {
    assert(ids[i] && *ids[i]);
    assert(strstr(cat, ids[i]) != NULL);
    assert(registry_get(ids[i]) != NULL);    /* and is really registered */
  }
  printf("  catalogue: %d of %d, descriptions kept, bound stated: ok\n",
         note.shown, note.total);
  service_vec_free_ids(ids, cnt);
  free(cat);
}

/* 5: the ranking depends on the query. */
static void test_query_dependent(db_handle *db) {
  use_stub(g_port);
  char **a = NULL, **b = NULL; int an = 0, bn = 0;
  char *ca = service_vec_catalogue(db, "domain whois registrar ownership lookup",
                                   10, NULL, &a, &an);
  char *cb = service_vec_catalogue(db, "earthquake seismic magnitude tsunami",
                                   10, NULL, &b, &bn);
  assert(ca && cb && an > 0 && bn > 0);
  int same = 0;
  for (int i = 0; i < an; i++)
    for (int j = 0; j < bn; j++)
      if (!strcmp(a[i], b[j])) { same++; break; }
  /* Two unrelated questions must not produce the same menu; if they did, the
   * router is not routing. */
  assert(same < an);
  printf("  ranking is query-dependent (%d of %d shared between two "
         "unrelated queries): ok\n", same, an);
  service_vec_free_ids(a, an); service_vec_free_ids(b, bn);
  free(ca); free(cb);
}

/* 6: a different model/dimension rebuilds instead of mixing spaces. */
static void test_model_change_rebuilds(db_handle *db) {
  char *dim_before = svec_meta_get(db, "dim");
  assert(dim_before && atoi(dim_before) == 64);

  assert(stub_start(g_port + 1, 96, "stub-b") == 0);
  use_stub(g_port);                          /* g_port updated by stub_start */
  int n = service_vec_build(db);
  assert(n > 0);
  char *dim_after = svec_meta_get(db, "dim");
  assert(dim_after && atoi(dim_after) == 96);

  /* and the index is queryable in the NEW space, not a mix */
  char **ids = NULL; int cnt = 0;
  char *cat = service_vec_catalogue(db, "domain whois", 5, NULL, &ids, &cnt);
  assert(cat && cnt > 0);
  service_vec_free_ids(ids, cnt);
  free(cat);
  printf("  model/dim change rebuilt %s-d -> %s-d, no mixing: ok\n",
         dim_before, dim_after);
  free(dim_before); free(dim_after);
}

/* 2 (negative): a server that dies mid-build must never leave a QUERYABLE
 * half-index. Rows may remain on disk — what matters is that nothing answers
 * from them, because a partial catalogue routes confidently from an arbitrary
 * fraction of the registry. */
static void test_failed_build_is_not_queryable(db_handle *db) {
  stub_stop();                                /* nothing answers now */
  use_stub(g_port);
  svec_meta_set(db, "registry_sig", "0");     /* force a rebuild */
  /* The model is STATED, so identity does not need the dead server and the
   * build really starts — and then dies on its first embedding request.
   * (Without a stated model, an unanswerable /v1/models stops the build
   * before it touches anything: test_unreachable_leaves_index.) */
  setenv("JO_EMBED_MODEL", "stub-a", 1);
  int rc = service_vec_build(db);
  unsetenv("JO_EMBED_MODEL");
  assert(rc < 0);                             /* honest failure */

  char *state = svec_meta_get(db, "state");
  assert(state && !strcmp(state, "building")); /* never promoted to ready */
  free(state);

  /* and the query path refuses rather than answering from the fragment */
  char **ids = NULL; int cnt = 0;
  char *cat = service_vec_catalogue(db, "domain whois", 10, NULL, &ids, &cnt);
  assert(cat == NULL && cnt == 0);
  char *err = svec_meta_get(db, "last_error");
  assert(err && *err);                        /* the reason is data */
  printf("  failed build is not queryable (state=building, catalogue NULL, "
         "reason recorded): ok\n");
  free(err);
}

/* 8: a server that cannot answer right now must not cost a good index. The
 * old build fell through from a failed probe into the rebuild: state=building
 * and DROP TABLE on one 503. */
static void test_unreachable_leaves_index(db_handle *db) {
  use_stub(g_port);
  assert(service_vec_build(db) > 0);
  char *cnt_before = svec_meta_get(db, "count");
  stub_stop();                                /* down: /v1/models fails */
  assert(service_vec_build(db) < 0);
  setenv("JO_EMBED_MODEL", "stub-a", 1);      /* identity known, probe fails */
  assert(service_vec_build(db) < 0);
  unsetenv("JO_EMBED_MODEL");
  char *state = svec_meta_get(db, "state");
  assert(state && !strcmp(state, "ready"));  /* never demoted */
  free(state);
  sqlite3_stmt *s = NULL;
  int rows = -1;
  if (sqlite3_prepare_v2(db->h, "SELECT count(*) FROM " SVEC_TABLE, -1, &s, NULL) == SQLITE_OK) {
    if (sqlite3_step(s) == SQLITE_ROW) rows = sqlite3_column_int(s, 0);
    sqlite3_finalize(s);
  }
  assert(cnt_before && rows == atoi(cnt_before));   /* never dropped */
  /* back up, same model: current again, no rebuild needed */
  assert(stub_start(18099, 64, "stub-a") == 0);
  use_stub(g_port);
  assert(service_vec_build(db) > 0);
  char *cnt_after = svec_meta_get(db, "count");
  assert(cnt_after && !strcmp(cnt_after, cnt_before));
  printf("  unreachable server leaves a ready index ready (%s rows kept): ok\n",
         cnt_before);
  free(cnt_before); free(cnt_after);
}

/* 6 (routing side): a model swapped for another of the SAME width used to be
 * invisible here unless JO_EMBED_MODEL was set. Identity now comes from
 * /v1/models: the query side refuses at once, and the build rebuilds. */
static void test_same_dim_swap(db_handle *db) {
  use_stub(g_port);
  assert(service_vec_build(db) > 0);
  char *m0 = svec_meta_get(db, "model");
  assert(m0 && !strcmp(m0, "stub-a"));
  free(m0);
  assert(stub_start(g_port + 1, 64, "stub-c") == 0);   /* 64-d, other model */
  use_stub(g_port);
  char **ids = NULL; int cnt = 0;
  char *cat = service_vec_catalogue(db, "domain whois", 5, NULL, &ids, &cnt);
  assert(cat == NULL && cnt == 0);            /* no ranking across spaces */
  assert(service_vec_build(db) > 0);          /* rebuilt in the new space */
  char *m1 = svec_meta_get(db, "model");
  assert(m1 && !strcmp(m1, "stub-c"));
  free(m1);
  cat = service_vec_catalogue(db, "domain whois", 5, NULL, &ids, &cnt);
  assert(cat && cnt > 0);
  service_vec_free_ids(ids, cnt);
  free(cat);
  printf("  same-dimension model swap: catalogue refused, index rebuilt: ok\n");
}

/* 9: the semantic menu obeys a prompt byte budget and says it was cut. */
static void test_byte_budget(db_handle *db) {
  use_stub(g_port);
  osint_catalogue_note full = {0}, cut = {0};
  char **a = NULL, **b = NULL; int an = 0, bn = 0;
  char *ca = service_vec_catalogue_bounded(db, "domain whois registrar", 40, 0,
                                           &full, &a, &an);
  char *cb = service_vec_catalogue_bounded(db, "domain whois registrar", 40, 2500,
                                           &cut, &b, &bn);
  assert(ca && cb && an > 0 && bn > 0 && bn < an);
  assert(strlen(cb) <= 2500);
  assert(strstr(cb, "cut to fit the model's context"));
  assert(!strstr(ca, "cut to fit"));
  assert(cut.shown == bn && cut.truncated);
  for (int i = 0; i < bn; i++) assert(strstr(cb, b[i]));   /* ids == listing */
  printf("  byte budget: %d of %d cards in %zu bytes (budget 2500), cut "
         "disclosed: ok\n", bn, an, strlen(cb));
  service_vec_free_ids(a, an); service_vec_free_ids(b, bn);
  free(ca); free(cb);
}

static long meta_long(db_handle *db, const char *k) {
  char *v = svec_meta_get(db, k);
  long n = v ? atol(v) : -1;
  free(v);
  return n;
}

static void exec_sql(db_handle *db, const char *sql) {
  char *err = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "sql failed: %s: %s\n", sql, err ? err : "?");
    assert(0);
  }
}

/* TYPE-FIRST (2026-12-04). A pivot the query's SHAPE calls for must be on
 * the menu even when similarity ranks it nowhere — which for a bare entity is
 * the ordinary case. The candidates here are chosen to be exactly that: pivots
 * the plain (similarity-only) menu for the query does NOT list. So their
 * presence below is the old behaviour failing, by construction, and the rest
 * is what replaced it:
 *   - every candidate up to the typed share is listed, in the caller's order
 *     (by_similarity = 0: the query IS the entity);
 *   - the share is a ceiling, and the similarity part is still there;
 *   - typed and similar entries are INTERLEAVED, so a byte budget that cuts
 *     the list short still leaves both kinds — a concatenation would let a
 *     small context delete the similarity share whole;
 *   - no id twice; ids == what the text lists; the in-band bound names both
 *     selection rules and both counts;
 *   - control: no candidates, or a zero share, is byte-for-byte the plain
 *     catalogue. */
static void test_typed_menu(db_handle *db) {
  use_stub(g_port);
  const char *q = "8.8.8.8";
  const int K = 12;
  char **plain = NULL; int np = 0;
  char *pt = service_vec_catalogue(db, q, K, NULL, &plain, &np);
  assert(pt && np == K);

  /* 6 pivots the plain menu does not list, in registry order */
  const source_card *c = NULL;
  int nc = source_cards_all(&c);
  const char *cand[6]; int ncand = 0;
  for (int i = 0; i < nc && ncand < 6; i++) {
    if (c[i].kind != SC_KIND_PIVOT) continue;
    int in = 0;
    for (int j = 0; j < np && !in; j++) in = !strcmp(plain[j], c[i].def->id);
    if (!in) cand[ncand++] = c[i].def->id;
  }
  assert(ncand == 6);

  service_vec_typed ty = { .ids = cand, .n = ncand, .n_primary = 3,
                           .share_num = 1, .share_den = 3, .by_similarity = 0,
                           .why = "ip, by shape" };
  osint_catalogue_note note;
  char **ids = NULL; int n = 0, nt = 0;
  char *t = service_vec_catalogue_typed(db, q, K, 0, &ty, &note, &ids, &n, &nt);
  assert(t && n == K && note.shown == K);
  assert(nt == K / 3 && "the typed share is a ceiling: 4 of 12");
  int pos[4], seen_sim = 0;
  for (int i = 0; i < nt; i++) {
    pos[i] = -1;
    for (int j = 0; j < n; j++) if (!strcmp(ids[j], cand[i])) pos[i] = j;
    assert(pos[i] >= 0 && "a typed candidate within the share is on the menu");
    if (i) assert(pos[i] > pos[i - 1] && "typed entries keep the caller's order");
  }
  assert(pos[0] == 0 && "the first entry is the first typed candidate");
  assert(pos[nt - 1] > nt - 1 && "interleaved, not concatenated");
  for (int j = 0; j < n; j++) {
    for (int m = j + 1; m < n; m++) assert(strcmp(ids[j], ids[m]) && "no id twice");
    char line[200];
    snprintf(line, sizeof line, "%s: ", ids[j]);
    assert(strstr(t, line) && "ids are exactly what the text lists");
    for (int p2 = 0; p2 < np; p2++) if (!strcmp(ids[j], plain[p2])) seen_sim++;
  }
  assert(seen_sim == K - nt && "the rest is the plain ranking's head");
  assert(strstr(t, "4 listed because they take the entity type") &&
         strstr(t, "ip, by shape") && strstr(t, "in a fixed order") &&
         strstr(t, "the other 8 as the closest matches") &&
         "the bound names both rules and both counts");

  /* a budget that fits only six lines still leaves both kinds */
  size_t small = 0;
  for (int j = 0; j < 6; j++) {
    const source_def *d = registry_get(ids[j]);
    small += strlen(ids[j]) + strlen(d && d->description ? d->description : "") + 8;
  }
  char **bi = NULL; int bn = 0, bt = 0;
  char *b = service_vec_catalogue_typed(db, q, K, small + 421, &ty, NULL, &bi, &bn, &bt);
  assert(b && bn >= 3 && bn < K && bt >= 1 && bt < bn &&
         "cut by the budget, typed and similar entries both survive");
  assert(strstr(b, "cut to fit the model's context"));
  free(b); service_vec_free_ids(bi, bn);

  /* by_similarity: a candidate the ranking puts higher comes first */
  const char *two[2] = { cand[0], plain[0] };
  service_vec_typed ts = { .ids = two, .n = 2, .n_primary = 2, .share_num = 2,
                           .share_den = 3, .by_similarity = 1, .why = "x" };
  char **si = NULL; int sn = 0, st = 0;
  char *sv = service_vec_catalogue_typed(db, q, K, 0, &ts, NULL, &si, &sn, &st);
  assert(sv && st == 2 && !strcmp(si[0], plain[0]) &&
         "in a sentence the typed part is ordered by similarity");
  assert(strstr(sv, "most similar first"));
  free(sv); service_vec_free_ids(si, sn);

  /* controls */
  service_vec_typed zero = ty; zero.share_num = 0;
  char *z = service_vec_catalogue_typed(db, q, K, 0, &zero, NULL, NULL, NULL, NULL);
  char *nul = service_vec_catalogue_typed(db, q, K, 0, NULL, NULL, NULL, NULL, NULL);
  assert(z && nul && !strcmp(z, pt) && !strcmp(nul, pt) &&
         "no typed share is exactly the similarity catalogue");
  free(z); free(nul);

  free(t); service_vec_free_ids(ids, n);
  free(pt); service_vec_free_ids(plain, np);
  printf("  ok: typed menu — candidates listed in order within the share, "
         "interleaved, bound stated, plain path unchanged\n");
}

/* 10 (widening): every registered source is a card with a kind, the default
 * catalogue still lists pivots ONLY (the pipeline builds its dispatch enum
 * from it), and an explicit kind lists that kind only. */
static void test_kinds(db_handle *db) {
  use_stub(g_port);
  int cards = 0;
  svec_kind_sig(-1, &cards);
  assert(cards == registry_count() || cards == registry_count() - registry_duplicate_count());
  long rows = vecindex_count(db, SVEC_DONE_TABLE) + vecindex_count(db, SVEC_FAIL_TABLE);
  assert(rows == cards);                      /* every card is settled */
  char **ids = NULL; int cnt = 0;
  char *cat = service_vec_catalogue(db, "earthquake seismic intensity feed", 20,
                                    NULL, &ids, &cnt);
  assert(cat && cnt > 0);
  for (int i = 0; i < cnt; i++)
    assert(source_kind_of(registry_get(ids[i])) == SC_KIND_PIVOT);
  service_vec_free_ids(ids, cnt); free(cat);
  service_vec_filter f = { .kind = "scheduled" };
  osint_catalogue_note note = {0};
  cat = service_vec_catalogue_filtered(db, "earthquake seismic intensity feed", 20,
                                       0, &f, &note, &ids, &cnt);
  assert(cat && cnt > 0);
  for (int i = 0; i < cnt; i++)
    assert(source_kind_of(registry_get(ids[i])) == SC_KIND_SCHEDULED);
  assert(strstr(cat, "registered scheduled sources"));
  printf("  kinds: %d cards; default catalogue pivots only, kind=scheduled "
         "lists %d of %d scheduled: ok\n", cards, cnt, note.total);
  service_vec_free_ids(ids, cnt); free(cat);
}

/* 11: INCREMENTAL. A steady registry embeds nothing; a changed card is the
 * only one re-embedded; a budget-cut tick leaves its kind refusing queries
 * until the kind is complete; a retired id's rows go. */
static void test_incremental(db_handle *db) {
  use_stub(g_port);
  exec_sql(db, "UPDATE " SVEC_META_TABLE " SET v='0' WHERE k='registry_sig'");
  assert(service_vec_build(db) > 0);
  assert(meta_long(db, "last_embedded") == 0);   /* nothing changed: no embeds */

  /* One card "changed" (its stored hash no longer matches). */
  exec_sql(db, "UPDATE " SVEC_DONE_TABLE " SET text_hash=1 WHERE id='DOMAIN_WHOIS'");
  exec_sql(db, "UPDATE " SVEC_META_TABLE " SET v='0' WHERE k IN ('registry_sig','sig_pivot')");
  assert(service_vec_build(db) > 0);
  assert(meta_long(db, "last_embedded") == 1);
  printf("  incremental: steady registry embeds 0, one changed card embeds 1: ok\n");

  /* 150 pivot cards changed, budget 100: the pivot kind is NOT ready after the
   * first tick (the catalogue refuses), and is after the second. */
  exec_sql(db, "UPDATE " SVEC_DONE_TABLE " SET text_hash=1 WHERE id IN ("
               "SELECT id FROM " SVEC_TABLE " WHERE kind='pivot' LIMIT 150)");
  exec_sql(db, "UPDATE " SVEC_META_TABLE " SET v='0' WHERE k IN ('registry_sig','sig_pivot')");
  setenv("JO_SVEC_MAX_PER_RUN", "100", 1);
  assert(service_vec_build(db) > 0);
  assert(meta_long(db, "last_embedded") == 100);
  char *st = svec_meta_get(db, "state");
  assert(st && !strcmp(st, "building"));
  free(st);
  char **ids = NULL; int cnt = 0;
  char *cat = service_vec_catalogue(db, "domain whois", 5, NULL, &ids, &cnt);
  assert(cat == NULL && cnt == 0);            /* a partial kind never answers */
  assert(service_vec_build(db) > 0);
  assert(meta_long(db, "last_embedded") == 50);
  setenv("JO_SVEC_MAX_PER_RUN", "0", 1);
  st = svec_meta_get(db, "state");
  assert(st && !strcmp(st, "ready"));
  free(st);
  cat = service_vec_catalogue(db, "domain whois", 5, NULL, &ids, &cnt);
  assert(cat && cnt > 0);
  service_vec_free_ids(ids, cnt); free(cat);
  printf("  budget: 150 changed pivots over two ticks (100 + 50), kind refused "
         "until complete: ok\n");

  /* A retired source's rows are dropped. */
  exec_sql(db, "INSERT INTO " SVEC_DONE_TABLE "(id,text_hash,embedded_at) "
               "VALUES('NO_SUCH_SOURCE_X',1,'x')");
  exec_sql(db, "UPDATE " SVEC_META_TABLE " SET v='0' WHERE k='registry_sig'");
  assert(service_vec_build(db) > 0);
  sqlite3_stmt *s = NULL;
  int left = -1;
  if (sqlite3_prepare_v2(db->h, "SELECT count(*) FROM " SVEC_DONE_TABLE
                         " WHERE id='NO_SUCH_SOURCE_X'", -1, &s, NULL) == SQLITE_OK) {
    if (sqlite3_step(s) == SQLITE_ROW) left = sqlite3_column_int(s, 0);
    sqlite3_finalize(s);
  }
  assert(left == 0);
  printf("  a retired id's index rows are dropped: ok\n");
}

/* 12: an index from before the widening (no `kind` column) starts over rather
 * than being written into with a shape it does not have. */
static void test_old_schema(db_handle *db) {
  use_stub(g_port);
  exec_sql(db, "DROP TABLE IF EXISTS " SVEC_TABLE);
  exec_sql(db, "CREATE VIRTUAL TABLE " SVEC_TABLE " USING vec0("
               "id TEXT PRIMARY KEY, embedding float[64])");
  assert(service_vec_build(db) > 0);
  assert(svec_schema_current(db));
  char **ids = NULL; int cnt = 0;
  char *cat = service_vec_catalogue(db, "domain whois", 5, NULL, &ids, &cnt);
  assert(cat && cnt > 0);
  service_vec_free_ids(ids, cnt); free(cat);
  printf("  a pivots-only index without `kind` is rebuilt: ok\n");
}

int main(void) {
  /* The outbound floor refuses loopback by default (2026-11-12); this test's
   * stub servers are on 127.0.0.1, so it opts out before any request. */
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  db_handle db;
  if (db_open(&db, dbp, NULL) != 0) {
    fprintf(stderr, "test_service_vec: cannot open db\n");
    return 2;
  }
  /* The query path caches the server's model name for a few seconds; these
   * cases swap stubs faster than that. */
  setenv("JO_EMBED_MODEL_CHECK_TTL_MS", "0", 1);
  unsetenv("JO_EMBED_MODEL");
  /* The whole registry per build: the per-tick cap is exercised on its own
   * (test_incremental), every other case wants a complete index. */
  setenv("JO_SVEC_MAX_PER_RUN", "0", 1);

  test_inert(&db);

  if (stub_start(18099, 64, "stub-a") != 0) {
    /* No python3 here is not a test failure: the inert path — the one that
     * matters on a host with no embedding server — has already been proven. */
    printf("test_service_vec: stub unavailable, active-path tests skipped\n");
    stub_stop();
    db_close(&db);
    return 0;
  }

  test_build_and_catalogue(&db);
  test_query_dependent(&db);
  test_failed_build_is_not_queryable(&db);
  /* stub_start() moves to a free port when the suggested one is taken, and
   * records it in g_port — so the restart and the use_stub() that follows must
   * both read g_port rather than repeating the number. */
  assert(stub_start(18099, 64, "stub-a") == 0);
  use_stub(g_port);
  svec_meta_set(&db, "registry_sig", "0");
  assert(service_vec_build(&db) > 0);
  test_unreachable_leaves_index(&db);
  test_byte_budget(&db);
  test_typed_menu(&db);
  test_kinds(&db);
  test_incremental(&db);
  test_old_schema(&db);
  test_same_dim_swap(&db);
  assert(stub_start(18099, 64, "stub-a") == 0);
  use_stub(g_port);
  assert(service_vec_build(&db) > 0);
  test_model_change_rebuilds(&db);

  stub_stop();
  db_close(&db);
  printf("test_service_vec: ok\n");
  return 0;
}
