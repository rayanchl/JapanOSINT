/* tests/unit/test_host_limit.c — the per-host in-flight limit, end to end
 * through http_request(), against loopback stubs that COUNT the connections
 * they hold open at once.
 *
 * WHAT IS BEING PROTECTED (batch 94 emit audit, 2026-12-22: CourtListener
 * answered 429 to four rows at once and 200 to each alone).
 *   1. A host listed in host_limits.def / JO_HOST_MAX_CONC_OVERRIDES never
 *      sees more requests in flight than its limit, and every request still
 *      gets its answer (it WAITS, it does not fail open or fail).
 *   2. Another host is unaffected: it keeps the global cap, at the same time.
 *   3. A cancelled run waiting for a full host's slot returns at once and
 *      sends nothing.
 *   4. A 429 throttles its host to one in flight; when the window ends, the
 *      host's own cap is back.
 *   5. The scheduler's view (hostgate_host_conc, hostgate_peek_ready_ms)
 *      matches the gate's, so it does not hand a full host another worker.
 *
 * The two "hosts" are 127.0.0.2 and 127.0.0.3: both loopback on Linux (lo
 * owns 127/8), and unlike 127.0.0.1 not exempt from the gate. Includes
 * hostgate.c to reach the test clock. */

#include "../../core/hostgate.c"
#include "../../core/httpclient.h"

#include <assert.h>
#include <unistd.h>

#define HOLD_MS 300

typedef struct {
  const char *ip;
  int fd, port;
  int active, max_active, accepted;     /* __atomic */
} stub;

static void *conn_main(void *arg);

typedef struct { stub *st; int fd; } conn;

static void *accept_main(void *arg) {
  stub *st = arg;
  for (;;) {
    int c = accept(st->fd, NULL, NULL);
    if (c < 0) { if (errno == EINTR) continue; return NULL; }
    conn *k = malloc(sizeof *k);
    k->st = st; k->fd = c;
    pthread_t th;
    pthread_create(&th, NULL, conn_main, k);
    pthread_detach(th);
  }
}

static void *conn_main(void *arg) {
  conn *k = arg;
  stub *st = k->st;
  char buf[4096]; size_t n = 0;
  while (n < sizeof buf - 1) {                      /* read the request head */
    ssize_t r = read(k->fd, buf + n, sizeof buf - 1 - n);
    if (r <= 0) break;
    n += (size_t)r; buf[n] = 0;
    if (strstr(buf, "\r\n\r\n")) break;
  }
  __atomic_add_fetch(&st->accepted, 1, __ATOMIC_SEQ_CST);
  int now = __atomic_add_fetch(&st->active, 1, __ATOMIC_SEQ_CST);
  int m = __atomic_load_n(&st->max_active, __ATOMIC_SEQ_CST);
  while (now > m && !__atomic_compare_exchange_n(&st->max_active, &m, now, 0,
                                                 __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {}
  struct timespec hold = { 0, HOLD_MS * 1000000L };
  nanosleep(&hold, NULL);
  /* Leave the count BEFORE answering: the client releases its slot only
   * after the answer, so the next start can never overlap this one here. */
  __atomic_sub_fetch(&st->active, 1, __ATOMIC_SEQ_CST);
  const char *resp = strstr(buf, "GET /429")
      ? "HTTP/1.1 429 Too Many Requests\r\nContent-Length: 4\r\nConnection: close\r\n\r\nslow"
      : "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
  ssize_t w = write(k->fd, resp, strlen(resp));
  (void)w;
  close(k->fd);
  free(k);
  return NULL;
}

static void stub_start(stub *st, const char *ip) {
  memset(st, 0, sizeof *st);
  st->ip = ip;
  st->fd = socket(AF_INET, SOCK_STREAM, 0);
  assert(st->fd >= 0);
  int one = 1;
  setsockopt(st->fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  inet_pton(AF_INET, ip, &a.sin_addr);
  a.sin_port = 0;
  assert(bind(st->fd, (struct sockaddr *)&a, sizeof a) == 0);
  socklen_t len = sizeof a;
  assert(getsockname(st->fd, (struct sockaddr *)&a, &len) == 0);
  st->port = ntohs(a.sin_port);
  assert(listen(st->fd, 64) == 0);
  pthread_t th;
  pthread_create(&th, NULL, accept_main, st);
  pthread_detach(th);
}

static void stub_reset(stub *st) {
  __atomic_store_n(&st->max_active, 0, __ATOMIC_SEQ_CST);
  __atomic_store_n(&st->accepted, 0, __ATOMIC_SEQ_CST);
}

typedef struct {
  char url[128];
  long status;
  int rc;
  volatile int *cancel;
  long long ms;
} job;

static void *job_main(void *arg) {
  job *j = arg;
  if (j->cancel) hostgate_set_cancel(j->cancel);
  http_client *hc = http_client_new();
  http_response r = {0};
  long long t0 = jo_mono_ms();
  j->rc = http_request(hc, "GET", j->url, NULL, NULL, 0, 10000, 0, &r);
  j->ms = jo_mono_ms() - t0;
  j->status = r.status;
  http_response_free(&r);
  http_client_free(hc);
  if (j->cancel) hostgate_set_cancel(NULL);
  return NULL;
}

#define NJ 4

/* NJ requests to each stub at once; every one answers 200. */
static void burst(stub *a, stub *b) {
  job ja[NJ], jb[NJ];
  pthread_t ta[NJ], tb[NJ];
  memset(ja, 0, sizeof ja); memset(jb, 0, sizeof jb);
  for (int i = 0; i < NJ; i++) {
    snprintf(ja[i].url, sizeof ja[i].url, "http://%s:%d/r%d", a->ip, a->port, i);
    pthread_create(&ta[i], NULL, job_main, &ja[i]);
    if (b) {
      snprintf(jb[i].url, sizeof jb[i].url, "http://%s:%d/r%d", b->ip, b->port, i);
      pthread_create(&tb[i], NULL, job_main, &jb[i]);
    }
  }
  for (int i = 0; i < NJ; i++) {
    pthread_join(ta[i], NULL);
    assert(ja[i].rc == 0 && ja[i].status == 200);
    if (b) { pthread_join(tb[i], NULL); assert(jb[i].rc == 0 && jb[i].status == 200); }
  }
  assert(__atomic_load_n(&a->accepted, __ATOMIC_SEQ_CST) == NJ);
  if (b) assert(__atomic_load_n(&b->accepted, __ATOMIC_SEQ_CST) == NJ);
}

int main(void) {
  /* Before the first gate call: the config is read once. */
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);          /* the stubs are loopback */
  setenv("JO_HOST_MIN_GAP_MS", "0", 1);             /* measure the cap alone  */
  unsetenv("JO_HOST_MAX_CONC");
  setenv("JO_HOST_MAX_CONC_OVERRIDES", "127.0.0.2=1", 1);
  http_client_global_init();

  /* 5. The configured caps, as the scheduler reads them. */
  assert(hostgate_host_conc("www.courtlistener.com") == 1);   /* host_limits.def */
  assert(hostgate_host_conc("CourtListener.COM") == 1);
  assert(hostgate_host_conc("notcourtlistener.com") == 2);
  assert(hostgate_host_conc("127.0.0.2") == 1);
  assert(hostgate_host_conc("127.0.0.3") == 2);

  stub s2, s3;
  stub_start(&s2, "127.0.0.2");
  stub_start(&s3, "127.0.0.3");

  /* 1 + 2. The listed host holds one at a time while the other holds two. */
  burst(&s2, &s3);
  printf("listed host max in flight %d, other host %d\n",
         __atomic_load_n(&s2.max_active, __ATOMIC_SEQ_CST), __atomic_load_n(&s3.max_active, __ATOMIC_SEQ_CST));
  assert(__atomic_load_n(&s2.max_active, __ATOMIC_SEQ_CST) == 1);
  assert(__atomic_load_n(&s3.max_active, __ATOMIC_SEQ_CST) == 2);

  /* 5. The scheduler's dispatch question agrees with the gate. */
  {
    char u2[64], u3[64];
    snprintf(u2, sizeof u2, "http://127.0.0.2:%d/", s2.port);
    snprintf(u3, sizeof u3, "http://127.0.0.3:%d/", s3.port);
    assert(hostgate_acquire(u2, 1000) == 1);
    assert(hostgate_peek_ready_ms("127.0.0.2") > 0);          /* full at 1 */
    assert(hostgate_acquire(u3, 1000) == 1);
    assert(hostgate_peek_ready_ms("127.0.0.3") == 0);         /* 1 of 2   */
    hostgate_release(u3);

    /* 3. Cancel: a request parked on the full host returns once its run is
     * cancelled, and nothing reaches the server. */
    stub_reset(&s2);
    static volatile int cancel_flag;
    job j;
    memset(&j, 0, sizeof j);
    snprintf(j.url, sizeof j.url, "http://127.0.0.2:%d/cancelled", s2.port);
    j.cancel = &cancel_flag;
    pthread_t th;
    pthread_create(&th, NULL, job_main, &j);
    struct timespec nap = { 0, 200 * 1000000L };
    nanosleep(&nap, NULL);                       /* parked behind our slot   */
    __atomic_store_n((int *)&cancel_flag, 1, __ATOMIC_SEQ_CST);
    pthread_join(th, NULL);
    printf("cancelled request returned after %lld ms, rc=%d status=%ld\n",
           j.ms, j.rc, j.status);
    assert(j.status == 0 && j.rc != 0);
    assert(j.ms < 1500);                         /* not the 300 s strict wait */
    assert(__atomic_load_n(&s2.accepted, __ATOMIC_SEQ_CST) == 0);
    hostgate_release(u2);
  }

  /* 4. A 429 throttles the unlisted host to one in flight. */
  {
    char u[64];
    snprintf(u, sizeof u, "http://127.0.0.3:%d/429", s3.port);
    http_client *hc = http_client_new();
    http_response r = {0};
    http_request(hc, "GET", u, NULL, NULL, 0, 5000, 0, &r);
    assert(r.status == 429);
    http_response_free(&r);
    http_client_free(hc);
    hostgate_stats_t st;
    hostgate_stats(&st);
    assert(st.throttles == 1);
    assert(hostgate_host_conc("127.0.0.3") == 2);   /* configured cap unchanged */

    stub_reset(&s3);
    burst(&s3, NULL);
    printf("throttled host max in flight %d\n", __atomic_load_n(&s3.max_active, __ATOMIC_SEQ_CST));
    assert(__atomic_load_n(&s3.max_active, __ATOMIC_SEQ_CST) == 1);

    /* The window ends; the host's own cap is back. */
    pthread_mutex_lock(&g_mu);
    g_clock_skew_ms += g_throttle_ms + 1;
    pthread_mutex_unlock(&g_mu);
    stub_reset(&s3);
    burst(&s3, NULL);
    printf("after the window max in flight %d\n", __atomic_load_n(&s3.max_active, __ATOMIC_SEQ_CST));
    assert(__atomic_load_n(&s3.max_active, __ATOMIC_SEQ_CST) == 2);
  }

  printf("test_host_limit: OK\n");
  return 0;
}
