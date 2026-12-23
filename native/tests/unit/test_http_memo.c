/* tests/unit/test_http_memo.c — the per-run response memo (core/httpclient.c)
 * that lets a fused platform family fetch one endpoint once.
 *
 * WHAT IS BEING PROTECTED.
 *   1. Only a COMPLETED 2xx answer is kept: a 403, a 429 or a 5xx must be
 *      asked again, exactly as without a memo.
 *   2. The key is every byte of the request: a different header (a different
 *      credential), body or method is a different request.
 *   3. A hit hands back an independent copy (the caller frees it) and is
 *      counted as a hit; a miss leaves `out` untouched.
 *
 * Includes httpclient.c directly for the static memo_get/memo_put, so run.sh
 * links every object EXCEPT obj/core/httpclient.o and obj/main.o. */

#include "../../core/httpclient.c"

#include <assert.h>

static http_response resp(long status, const char *body) {
  http_response r = { status, strdup(body), strlen(body) };
  return r;
}

int main(void) {
  http_memo *m = http_memo_new();
  assert(m && http_memo_hits(m) == 0);
  const char *h1[] = { "Accept: application/json", NULL };
  const char *h2[] = { "Accept: application/json", "X-Key: other", NULL };

  http_response ok = resp(200, "{\"a\":1}");
  memo_put(m, "GET", "https://x.example/a", h1, NULL, 0, &ok);

  http_response out = {0};
  assert(memo_get(m, "GET", "https://x.example/a", h1, NULL, 0, &out));
  assert(out.status == 200 && out.body_len == 7 && !strcmp(out.body, "{\"a\":1}"));
  assert(out.body != ok.body);                  /* a copy, caller-owned */
  http_response_free(&out);
  assert(http_memo_hits(m) == 1);

  /* every byte is the key */
  http_response miss = {0};
  assert(!memo_get(m, "GET", "https://x.example/a", h2, NULL, 0, &miss));
  assert(!memo_get(m, "POST", "https://x.example/a", h1, NULL, 0, &miss));
  assert(!memo_get(m, "GET", "https://x.example/a", h1, "b", 1, &miss));
  assert(!memo_get(m, "GET", "https://x.example/b", h1, NULL, 0, &miss));
  assert(miss.status == 0 && miss.body == NULL);
  assert(http_memo_hits(m) == 1);

  /* refusals are not remembered */
  long refused[] = { 403, 429, 500, 503, 304 };
  for (size_t i = 0; i < sizeof refused / sizeof *refused; i++) {
    http_response r = resp(refused[i], "no");
    memo_put(m, "GET", "https://x.example/r", h1, NULL, 0, &r);
    http_response_free(&r);
    assert(!memo_get(m, "GET", "https://x.example/r", h1, NULL, 0, &miss));
  }

  /* a body with an embedded NUL survives intact */
  http_response bin = { 200, malloc(4), 4 };
  memcpy(bin.body, "a\0bc", 4);
  memo_put(m, "POST", "https://x.example/p", NULL, "q=1", 3, &bin);
  http_response got = {0};
  assert(memo_get(m, "POST", "https://x.example/p", NULL, "q=1", 3, &got));
  assert(got.body_len == 4 && !memcmp(got.body, "a\0bc", 4));
  http_response_free(&got);
  http_response_free(&bin);

  /* A remembered 206 keeps whether it was a byte-range slice: a paging
   * server's whole-page 206 stays complete, a slice stays a slice. */
  http_response page = resp(206, "{\"p\":1}");
  http_response slice = resp(206, "{\"p\"");
  slice.range_slice = 1;
  memo_put(m, "GET", "https://x.example/page", h1, NULL, 0, &page);
  memo_put(m, "GET", "https://x.example/slice", h1, NULL, 0, &slice);
  http_response gp = {0}, gs = {0};
  assert(memo_get(m, "GET", "https://x.example/page", h1, NULL, 0, &gp));
  assert(memo_get(m, "GET", "https://x.example/slice", h1, NULL, 0, &gs));
  assert(http_status_complete(&gp) && !http_status_complete(&gs));
  http_response_free(&gp); http_response_free(&gs);
  http_response_free(&page); http_response_free(&slice);

  /* http_status_complete(): 200 and a non-slice 206 only */
  http_response c200 = { .status = 200 }, c206 = { .status = 206 },
                c206r = { .status = 206, .range_slice = 1 },
                c204 = { .status = 204 }, c203 = { .status = 203 };
  assert(http_status_complete(&c200) && http_status_complete(&c206));
  assert(!http_status_complete(&c206r) && !http_status_complete(&c204) &&
         !http_status_complete(&c203) && !http_status_complete(NULL));

  http_response_free(&ok);
  http_memo_free(m);
  printf("test_http_memo: OK\n");
  return 0;
}
