/* tests/unit/test_fewshot.c — phase-1 routing examples, from a file and by
 * retrieval (core/fewshot.c, prompt_analysis_with in core/prompts.c).
 *
 * WHAT IS BEING PROTECTED.
 *   1. The move out of prompts.c was lossless: the static block is every
 *      example of grammars/fewshot_analysis.jsonl, in file order, in the exact
 *      "Query: q\nresponse\n\n" shape, and prompt_analysis() is
 *      prompt_analysis_with(…, NULL) — the old prompt.
 *   2. INERT: no JO_EMBED_URL → fewshot_select() is NULL and sends nothing.
 *   3. With a server: the fixed examples (core + spine) first, in file order,
 *      then up to FEWSHOT_RETRIEVED of the nearest not already fixed; a
 *      fraction of the bytes; a second search re-embeds no example. (Until
 *      2026-12-11 nearest + spine were merged into file order, so the block
 *      opened with whatever was retrieved; test_prompt_prefix pins why.)
 *
 * FEWSHOT_DUMP_PROMPT=<path> writes the inert analysis prompt there, for a
 * byte comparison against a build from before the move.
 *
 * Includes fewshot.c directly, so run.sh links every object EXCEPT
 * obj/core/fewshot.o and obj/main.o. */

#include "../../core/fewshot.c"
#include "../../core/prompts.h"
#include "embed_stub.h"

#include <assert.h>

static const char *Q_VIN = "decode vin 1HGBH41JXMN109186 recalls";

int main(void) {
  /* The outbound floor refuses loopback by default (2026-11-12); this test's
   * stub servers are on 127.0.0.1, so it opts out before any request. */
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);
  unsetenv("JO_EMBED_URL"); unsetenv("JO_EMBED_QUERY_URL"); unsetenv("JO_EMBED_MODEL");
  db_handle db;
  assert(db_open(&db, getenv("JO_DB"), NULL) == 0);

  /* 1. lossless */
  int n = fewshot_count();
  assert(n == 90);                       /* 76 until 2026-12-07: wrong routes fixed, the reference types taught */
  const char *blk = fewshot_static_block();
  size_t off = 0;
  for (int i = 0; i < g_n; i++) {
    char head[600];
    snprintf(head, sizeof head, "Query: %s\n", g_ex[i].query);
    assert(!strncmp(blk + off, head, strlen(head)));
    off += strlen(head);
    assert(!strncmp(blk + off, g_ex[i].response, strlen(g_ex[i].response)));
    off += strlen(g_ex[i].response);
    assert(!strncmp(blk + off, "\n\n", 2));
    off += 2;
  }
  assert(off == strlen(blk));
  assert(strlen(blk) == 30180);          /* measured; 30238 before EARTHQUAKE_MONITOR left the coordinates example (a feed, #145); 27163 while the file held what prompts.c had */
  char *a = prompt_analysis("who owns example.com", "X: y");
  char *b = prompt_analysis_with("who owns example.com", "X: y", NULL);
  assert(strlen(a) == strlen(b) && strstr(a, blk));
  const char *dump = getenv("FEWSHOT_DUMP_PROMPT");
  if (dump) {
    char *d = prompt_analysis("who owns example.com", "SVC_A: a\nSVC_B: b");
    FILE *f = fopen(dump, "w");
    if (f) { fputs(d, f); fclose(f); }
    free(d);
  }
  free(b);
  printf("  %d examples, static block %zu bytes in file order: ok\n", n, strlen(blk));

  /* 2. inert */
  fewshot_note note;
  assert(fewshot_select(&db, Q_VIN, &note) == NULL && note.chosen == 0);
  printf("  inert: no selection without an embedding server: ok\n");

  if (estub_start(18380, 256, "stub-bow") != 0) {
    printf("test_fewshot: stub unavailable, retrieval cases skipped\n");
    free(a); db_close(&db); estub_stop();
    return 0;
  }
  estub_use();

  /* 3. retrieval */
  char *sel = fewshot_select(&db, Q_VIN, &note);
  assert(sel);
  assert(note.total == 90 && note.by_similarity == FEWSHOT_RETRIEVED);
  assert(note.spine == 8 && note.chosen == FEWSHOT_RETRIEVED + 8);   /* 6 core + 2 spine */
  assert(strstr(sel, "Query: decode vin 1HGBH41JXMN109186\n"));
  assert(strstr(sel, "Query: recalls for vin JH4KA8260MC000000\n"));
  assert(strstr(sel, "Query: can u find info on the email addy"));   /* spine */
  assert(strstr(sel, "Query: john barker, 0782327674"));             /* spine */
  assert(strstr(sel, "Query: 8.8.8.8\n") == sel);                   /* core, first */
  /* file order within the fixed part; the retrieved ones follow it */
  assert(strstr(sel, "Query: john barker") < strstr(sel, "Query: can u find"));
  assert(strstr(sel, "Query: can u find") < strstr(sel, "Query: decode vin"));
  char *c = prompt_analysis_with(Q_VIN, "X: y", sel);
  char *full = prompt_analysis(Q_VIN, "X: y");
  printf("  phase-1 prompt %zu bytes with all %d examples, %zu with %d "
         "retrieved (%zu-byte example block vs %zu)\n",
         strlen(full), n, strlen(c), note.chosen, strlen(sel), strlen(blk));
  assert(strlen(c) < strlen(full) / 2);
  free(c); free(full); free(sel);

  int posts = estub_posts();
  sel = fewshot_select(&db, "track flight NH205 status", &note);
  assert(sel && strstr(sel, "Query: track flight NH205\n"));
  assert(estub_posts() == posts + 1);        /* the query only */
  free(sel);
  assert(vecindex_count(&db, "fewshot_vec") == 90);
  printf("  retrieval: fixed core + spine first, then the nearest; second search embeds "
         "only the query: ok\n");

  /* a vector whose example left the file is removed (it took a KNN slot) */
  assert(sqlite3_exec(db.h, "INSERT INTO fewshot_vec(key, embedding)"
         " SELECT 'deadbeefdeadbeef', embedding FROM fewshot_vec LIMIT 1;"
         "INSERT INTO fewshot_vec_done(key,text_hash,embedded_at)"
         " VALUES('deadbeefdeadbeef',1,'x')", NULL, NULL, NULL) == SQLITE_OK);
  assert(vecindex_count(&db, "fewshot_vec") == 91);
  assert(prune_stale(&db) == 1);
  assert(vecindex_count(&db, "fewshot_vec") == 90);
  assert(vecindex_count(&db, "fewshot_vec_done") == 90);
  assert(prune_stale(&db) == 0);
  printf("  stale example vectors removed after sync: ok\n");

  free(a);
  db_close(&db);
  estub_stop();
  printf("test_fewshot: ok\n");
  return 0;
}
