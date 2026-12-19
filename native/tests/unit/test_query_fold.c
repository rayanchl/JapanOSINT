/* tests/unit/test_query_fold.c — the query as routing reads it (2026-12-13):
 * pipeline_query_fold(), pipeline_ja_sentence() and the routing text
 * (core/pipeline.c).
 *
 * WHAT IS BEING PROTECTED (audit 2026-12-12, routing):
 *   1. A full-width identifier typed with a Japanese IME has its shape once
 *      folded: ０９０－１２３４－５６７８ is a phone, ８．８．８．８ an IP,
 *      ｊｏｈｎ＠ｅｘａｍｐｌｅ．ｃｏｍ an email — each was guessed a name.
 *   2. The fold is WIDTH only: case is kept (a base58 address is
 *      case-sensitive), kana are kept, ー stays a long-vowel mark except
 *      between digits, and the result is never longer than its input.
 *   3. A Japanese sentence is not a bare name; a Japanese name is not a
 *      sentence.
 *   4. A shape inside a Japanese sentence is found: the routing text splits
 *      ASCII from Japanese, because route_types tokenises on ASCII spaces.
 *
 * Pure: no LLM, no embedding server, no network. Includes pipeline.c to reach
 * the routing-text static. */
#include "../../core/pipeline.c"

#include <assert.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
  printf(__VA_ARGS__); printf("\n"); } } while (0)

static void fold_is(const char *in, const char *want) {
  char *got = pipeline_query_fold(in);
  CHECK(got && !strcmp(got, want), "fold(\"%s\") = \"%s\", want \"%s\"", in,
        got ? got : "(null)", want);
  CHECK(got && strlen(got) <= strlen(in), "fold(\"%s\") grew", in);
  char *again = got ? pipeline_query_fold(got) : NULL;      /* idempotent */
  CHECK(again && got && !strcmp(again, got), "fold not idempotent on \"%s\"", in);
  free(again);
  free(got);
}

static int has_type(const route_query *rq, const char *t) {
  for (int i = 0; i < rq->count; i++) if (!strcmp(rq->types[i], t)) return 1;
  return 0;
}

/* the types routing finds in `query`, the way osint_phase1_menu reads it */
static void route_of(const char *query, route_query *rq) {
  char *f = pipeline_query_fold(query);
  char *rt = q_route_text(f);
  route_query_types(rt, rq);
  free(rt);
  free(f);
}

int main(void) {
  /* 1, 2: the fold */
  fold_is("０９０－１２３４－５６７８", "090-1234-5678");
  fold_is("０３ー１２３４ー５６７８", "03-1234-5678");       /* IME long-vowel dash */
  fold_is("８．８．８．８", "8.8.8.8");
  fold_is("ｊｏｈｎ．ｄｏｅ＠ｅｘａｍｐｌｅ．ｃｏｍ", "john.doe@example.com");
  fold_is("Ｔｏｙｏｔａ　Ｍｏｔｏｒ", "Toyota Motor");          /* case kept, U+3000 */
  fold_is("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa", "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa");
  fold_is("リコール", "リコール");                             /* ー between kana kept */
  fold_is("ｶﾀｶﾅ", "ｶﾀｶﾅ");                                /* no kana fold */
  fold_is("トヨタ自動車", "トヨタ自動車");
  fold_is("+81\xE2\x80\x92" "90\xE2\x88\x92" "1234", "+81-90-1234");  /* U+2012, U+2212 */
  fold_is("", "");
  { char *n = pipeline_query_fold(NULL);
    CHECK(n && !*n, "fold(NULL) is \"\"");
    free(n); }
  printf("  width fold: full-width ASCII, ideographic space, dashes; case and kana kept: %s\n",
         fails ? "FAIL" : "ok");

  /* 1: the folded identifiers have their shapes */
  route_query rq;
  route_of("０９０－１２３４－５６７８", &rq);
  CHECK(has_type(&rq, "phone") && !rq.guessed, "full-width phone has no phone shape");
  route_of("８．８．８．８", &rq);
  CHECK(has_type(&rq, "ip") && !rq.guessed, "full-width IP has no ip shape");
  route_of("ｊｏｈｎ．ｄｏｅ＠ｅｘａｍｐｌｅ．ｃｏｍ", &rq);
  CHECK(has_type(&rq, "email") && !rq.guessed, "full-width email has no email shape");
  printf("  full-width phone, IP and email are routed by shape: %s\n", fails ? "FAIL" : "ok");

  /* 3: sentence or name */
  CHECK(pipeline_ja_sentence("トヨタの最近のリコール情報を調べて"), "sentence not seen");
  CHECK(pipeline_ja_sentence("トヨタ自動車の法人番号は？"), "sentence with ？ not seen");
  CHECK(pipeline_ja_sentence("株式会社日立製作所について。"), "sentence with 。 not seen");
  /* one particle run is enough when it sits between two words or ends the query */
  CHECK(pipeline_ja_sentence("トヨタのリコール"), "kata-の-kata not seen as a sentence");
  CHECK(pipeline_ja_sentence("日立の不祥事"), "kanji-の-kanji not seen as a sentence");
  CHECK(pipeline_ja_sentence("田中太郎について"), "trailing について not seen");
  CHECK(!pipeline_ja_sentence("田中太郎"), "a name read as a sentence");
  CHECK(!pipeline_ja_sentence("山田さん"), "a name with one hiragana run read as a sentence");
  CHECK(!pipeline_ja_sentence("トヨタ自動車"), "a company read as a sentence");
  CHECK(!pipeline_ja_sentence("ほけんの窓口"), "a hiragana-led company read as a sentence");
  CHECK(!pipeline_ja_sentence("who owns example.org?"), "English read as a Japanese sentence");
  printf("  Japanese sentence vs name: %s\n", fails ? "FAIL" : "ok");

  /* 4: a shape inside a Japanese sentence */
  route_of("０９０－１２３４－５６７８の持ち主は誰ですか", &rq);
  CHECK(has_type(&rq, "phone"), "phone inside a Japanese sentence not found");
  route_of("example.orgのドメイン所有者は？", &rq);
  CHECK(has_type(&rq, "domain"), "domain inside a Japanese sentence not found");
  printf("  a shape inside a Japanese sentence is found: %s\n", fails ? "FAIL" : "ok");

  if (fails) { printf("test_query_fold: %d FAILURE(S)\n", fails); return 1; }
  printf("test_query_fold: ok\n");
  return 0;
}
