/* tests/unit/test_http_download_cap.c — http_download_cap_set() in
 * core/httpclient.c. No network.
 *
 * WHAT IS BEING PROTECTED. Since 2026-12-02 (the owner's decision) no
 * response FROM A SOURCE has a size limit. Three reads are not source
 * responses — a webhook's reply, a media file and a camera still, whose URL a
 * tenant or an upstream chose — and they keep a bound through a thread-local
 * cap set around one call. So:
 *   1. with no cap (the default, every source read) any amount is accepted;
 *   2. with a cap, the write that would cross it is refused (curl then fails
 *      the transfer) and nothing past the cap is held;
 *   3. set returns the previous value, so a caller restores it;
 *   4. the cap is per THREAD: a worker reading a source at the same moment
 *      never sees another thread's cap.
 *
 * Includes httpclient.c to reach the static write callback. */

#include "../../core/httpclient.c"

#include <assert.h>
#include <pthread.h>

static size_t feed(sbuf *b, size_t n) {
  static char chunk[4096];
  memset(chunk, 'x', sizeof chunk);
  assert(n <= sizeof chunk);
  return on_data(chunk, 1, n, b);
}

static void test_no_cap_is_unbounded(void) {
  sbuf b = { 0 };
  assert(http_download_cap_set(0) == 0);
  for (int i = 0; i < 1000; i++) assert(feed(&b, 4096) == 4096);
  assert(b.len == 4096u * 1000u);
  free(b.buf);
}

static void test_cap_refuses_the_crossing_write(void) {
  sbuf b = { 0 };
  size_t prev = http_download_cap_set(10000);
  assert(prev == 0);
  assert(feed(&b, 4096) == 4096);
  assert(feed(&b, 4096) == 4096);           /* 8192, under the cap  */
  assert(feed(&b, 4096) == 0);              /* would be 12288: refused */
  assert(b.len == 8192);                    /* nothing past the cap held */
  assert(http_download_cap_set(prev) == 10000);
  assert(feed(&b, 4096) == 4096);           /* restored: unbounded again */
  free(b.buf);
}

static void *other_thread(void *arg) {
  (void) arg;
  sbuf b = { 0 };
  /* the main thread holds a 1-byte cap right now; this thread must not */
  for (int i = 0; i < 10; i++) if (feed(&b, 4096) != 4096) { free(b.buf); return (void *) 1; }
  free(b.buf);
  return NULL;
}

static void test_cap_is_per_thread(void) {
  size_t prev = http_download_cap_set(1);
  pthread_t t;
  void *rv = (void *) 2;
  assert(pthread_create(&t, NULL, other_thread, NULL) == 0);
  assert(pthread_join(t, &rv) == 0);
  assert(rv == NULL);
  http_download_cap_set(prev);
}

int main(void) {
  test_no_cap_is_unbounded();
  test_cap_refuses_the_crossing_write();
  test_cap_is_per_thread();
  printf("http_download_cap: ok\n");
  return 0;
}
