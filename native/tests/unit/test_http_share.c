/* tests/unit/test_http_share.c — connections outlive a run (core/httpclient.c).
 *
 * Every scheduled run makes an http_client, and every client used to make its
 * own curl share, so a run's connection, DNS answer and TLS session died with
 * it: a worker running row after row on one CKAN host connected afresh each
 * time. The share now belongs to the thread that makes the request. Against a
 * local keep-alive stub that counts the connections it accepts:
 *   1. two runs (client made, used, freed, twice) on one thread: ONE
 *      connection, the second run reuses the first run's;
 *   2. a request from another thread does not use this thread's connection
 *      (libcurl does not support one cache across concurrent threads): one
 *      more connection;
 *   3. one client handed from one thread to another uses each thread's own
 *      share. Handed, not shared: a client is not used from two threads at
 *      once (core/httpclient.h, http_client_absorb), so thread B takes it
 *      only after thread A is done;
 *   4. $JO_HTTP_SHARE_PER_RUN=1 puts back the share per client: each run
 *      connects again (the control). */
#include "../../core/httpclient.h"
#include "free_port.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)

static atomic_int g_accepts;
static int g_port;

static void *conn_thread(void *arg) {
  int fd = (int)(long)arg;
  char buf[4096];
  size_t have = 0;
  for (;;) {
    ssize_t n = read(fd, buf + have, sizeof buf - 1 - have);
    if (n <= 0) break;
    have += (size_t)n;
    buf[have] = 0;
    char *end;
    while ((end = strstr(buf, "\r\n\r\n")) != NULL) {     /* one request (no body) */
      static const char R[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n"
                              "Connection: keep-alive\r\n\r\nok";
      if (write(fd, R, sizeof R - 1) < 0) { close(fd); return NULL; }
      size_t used = (size_t)(end + 4 - buf);
      memmove(buf, buf + used, have - used + 1);
      have -= used;
    }
    if (have >= sizeof buf - 1) break;
  }
  close(fd);
  return NULL;
}

static void *server(void *arg) {
  int s = (int)(long)arg;
  for (;;) {
    int c = accept(s, NULL, NULL);
    if (c < 0) continue;
    atomic_fetch_add(&g_accepts, 1);
    pthread_t t;
    if (pthread_create(&t, NULL, conn_thread, (void *)(long)c) == 0) pthread_detach(t);
    else close(c);
  }
  return NULL;
}

static int start_server(void) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t len = sizeof a;
  if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, 16) != 0 ||
      getsockname(s, (struct sockaddr *)&a, &len) != 0) return -1;
  g_port = ntohs(a.sin_port);
  pthread_t t;
  if (pthread_create(&t, NULL, server, (void *)(long)s) != 0) return -1;
  pthread_detach(t);
  return 0;
}

static long get(http_client *hc) {
  char url[96];
  snprintf(url, sizeof url, "http://127.0.0.1:%d/x", g_port);
  http_response r = {0};
  int rc = http_request(hc, "GET", url, NULL, NULL, 0, 3000, 0, &r);
  long st = rc == 0 ? r.status : -1;
  http_response_free(&r);
  return st;
}

/* One "run": a client of its own, one request, freed. */
static long run_once(void) {
  http_client *hc = http_client_new();
  long st = hc ? get(hc) : -1;
  http_client_free(hc);
  return st;
}

static void *run_thread(void *arg) {
  long *st = arg;
  *st = run_once();
  return NULL;
}

static http_client *g_shared_client;
static void *shared_client_thread(void *arg) {
  long *st = arg;
  st[0] = get(g_shared_client);
  st[1] = get(g_shared_client);
  return NULL;
}

int main(void) {
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);   /* the stub is on loopback */
  unsetenv("JO_HTTP_SHARE_PER_RUN");
  http_client_global_init();
  if (start_server() != 0) { printf("  FAIL  could not start the stub\n"); return 1; }

  /* 1 */
  int a0 = atomic_load(&g_accepts);
  long s1 = run_once(), s2 = run_once();
  int a1 = atomic_load(&g_accepts);
  printf("    two runs on one thread: %d connection(s)\n", a1 - a0);
  CHECK(s1 == 200 && s2 == 200 && a1 - a0 == 1,
        "1: the second run on a thread reuses the first run's connection");

  /* 2 */
  long st = 0;
  pthread_t t;
  pthread_create(&t, NULL, run_thread, &st);
  pthread_join(t, NULL);
  int a2 = atomic_load(&g_accepts);
  CHECK(st == 200 && a2 - a1 == 1, "2: another thread connects on its own share");

  /* 3: one client, two threads */
  g_shared_client = http_client_new();
  long sa[2] = {0}, sb[2] = {0};
  pthread_t ta, tb;
  pthread_create(&ta, NULL, shared_client_thread, sa);
  pthread_join(ta, NULL);                    /* A is done with it before B */
  pthread_create(&tb, NULL, shared_client_thread, sb);
  pthread_join(tb, NULL);
  http_client_free(g_shared_client);
  int a3 = atomic_load(&g_accepts);
  CHECK(sa[0] == 200 && sa[1] == 200 && sb[0] == 200 && sb[1] == 200 && a3 - a2 == 2,
        "3: one client handed from thread to thread: each thread's own share (2 connections for 4 requests)");

  /* 4: the control */
  setenv("JO_HTTP_SHARE_PER_RUN", "1", 1);
  s1 = run_once(); s2 = run_once();
  int a4 = atomic_load(&g_accepts);
  CHECK(s1 == 200 && s2 == 200 && a4 - a3 == 2,
        "4: JO_HTTP_SHARE_PER_RUN=1: a share per client, each run connects again");
  unsetenv("JO_HTTP_SHARE_PER_RUN");

  printf(fails ? "\n%d FAILURES\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
