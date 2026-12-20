/* tests/unit/test_hostgate.c — the per-host politeness table and the camera
 * destination policy in core/hostgate.c. No network (one .invalid lookup).
 *
 * WHAT IS BEING PROTECTED.
 *   1. Capacity. The table held 1,024 hosts and never evicted; past that every
 *      new host was fetched UNGATED and the heartbeat said nothing. The fleet
 *      names ~6,500 hosts. Now >20,000 distinct hosts are all gated, with idle
 *      slots reclaimed.
 *   2. Reclaim safety. acquire() keeps a pointer to its slot across cond
 *      waits, so a slot with a request in flight or a thread parked on it must
 *      never be handed to another host.
 *   3. Fail-open is COUNTED. A table genuinely full of live hosts still fails
 *      open — and shows up in hostgate_counters()' over_budget.
 *   4. release() of a host with no slot does not claim one.
 *   5. hostgate_penalize() delays the next start, capped at 60 s.
 *   6. The camera policy: always strict (the JO_CAMERA_ALLOW_LAN opt-in is
 *      gone and setting it changes nothing); the test seam admits LAN; metadata and
 *      link-local refused regardless; the strict floor (the default) wins
 *      over the seam, so a fixture test sets JO_HTTP_BLOCK_PRIVATE=0.
 *   7. The general floor (2026-11-12): STRICT BY DEFAULT — unset, empty or
 *      any value but "0" refuses loopback/RFC1918 — and "0" restores the old
 *      floor; hostgate_service_scope() gives an operator-configured service
 *      call the lenient floor without the variable, and never metadata.
 *
 * Includes hostgate.c to reach the table and the test clock. */

#include "../../core/hostgate.c"

#include <assert.h>
#include <stdint.h>

static void reset_table(void) {
  pthread_mutex_lock(&g_mu);
  memset(g_slots, 0, sizeof g_slots);
  memset(g_bucket, 0, sizeof g_bucket);
  g_used = 0; g_hand = 0; g_full_until_ms = 0;
  g_waits = g_timeouts = g_inflight = 0;
  g_table_full = g_evictions = g_penalties = g_hosts = 0;
  pthread_mutex_unlock(&g_mu);
}

static void host_url(char *out, size_t cap, const char *tag, int i) {
  snprintf(out, cap, "https://h%d.%s.example/path?q=1", i, tag);
}

static hg_slot *lookup(const char *host) {
  pthread_mutex_lock(&g_mu);
  hg_slot *s = slot_lookup(host);
  pthread_mutex_unlock(&g_mu);
  return s;
}

/* 1. 20,000+ distinct hosts, each acquired and released, the clock moving
 * 10 ms per host: every single one is gated, and slots get reclaimed. */
static void test_many_hosts_all_gated(void) {
  reset_table();
  char u[256];
  const int N = 40000;
  for (int i = 0; i < N; i++) {
    host_url(u, sizeof u, "many", i);
    int got = hostgate_acquire(u, 1000);
    assert(got == 1);
    hostgate_release(u);
    g_clock_skew_ms += 10;
  }
  hostgate_stats_t st;
  hostgate_stats(&st);
  assert(st.table_full == 0);
  assert(st.timeouts == 0);
  assert(st.inflight == 0);
  assert(st.capacity == HG_SLOTS);
  assert(st.hosts <= HG_SLOTS);
  assert(st.evictions >= N - HG_SLOTS);
  /* The most recent host is still findable and its slot intact. */
  host_url(u, sizeof u, "many", N - 1);
  char h[HG_HOSTLEN];
  assert(hostgate_url_host(u, h, sizeof h));
  assert(lookup(h) != NULL);
  printf("  %d distinct hosts gated, %ld evictions, %ld resident\n",
         N, st.evictions, st.hosts);
}

/* 2. In-flight and waited-on slots survive any amount of churn. */
static void test_reclaim_never_takes_live_slot(void) {
  reset_table();
  const char *held = "https://held.example/x";
  const char *parked = "https://parked.example/x";
  assert(hostgate_acquire(held, 1000) == 1);              /* stays in flight */
  assert(hostgate_acquire(parked, 1000) == 1);
  hostgate_release(parked);
  hg_slot *ps = lookup("parked.example");
  assert(ps);
  pthread_mutex_lock(&g_mu); ps->waiters = 1; pthread_mutex_unlock(&g_mu);
  hg_slot *hs = lookup("held.example");
  assert(hs && hs->in_flight == 1);

  char u[256];
  for (int i = 0; i < 3 * HG_SLOTS; i++) {
    host_url(u, sizeof u, "churn", i);
    assert(hostgate_acquire(u, 1000) == 1);
    hostgate_release(u);
    g_clock_skew_ms += 10;
  }
  /* Same slot, same host, still in flight / still pinned. */
  assert(lookup("held.example") == hs);
  assert(strcmp(hs->host, "held.example") == 0 && hs->in_flight == 1);
  assert(lookup("parked.example") == ps);
  assert(strcmp(ps->host, "parked.example") == 0 && ps->waiters == 1);
  pthread_mutex_lock(&g_mu); ps->waiters = 0; pthread_mutex_unlock(&g_mu);
  hostgate_release(held);
  assert(hs->in_flight == 0);
}

/* 3. A table full of LIVE hosts fails open — counted, and cheaply. */
static void test_full_table_fail_open_counted(void) {
  reset_table();
  char u[256];
  for (int i = 0; i < HG_SLOTS; i++) {
    host_url(u, sizeof u, "live", i);
    assert(hostgate_acquire(u, 1000) == 1);               /* never released */
  }
  long w0, t0, f0;
  hostgate_counters(&w0, &t0, &f0);
  assert(t0 == 0 && f0 == HG_SLOTS);

  assert(hostgate_acquire("https://one-too-many.example/", 1000) == 0);
  assert(hostgate_acquire("https://two-too-many.example/", 1000) == 0);
  hostgate_stats_t st;
  hostgate_stats(&st);
  assert(st.table_full == 2);
  long w, t, f;
  hostgate_counters(&w, &t, &f);
  assert(t == 2);                     /* over_budget on the heartbeat sees it */
  /* The second refusal did not sweep: the rescan holdoff was armed. */
  assert(g_full_until_ms > mono_ms());

  /* 4. release() for a host that never got a slot must not claim one. */
  long hosts_before = st.hosts;
  hostgate_release("https://one-too-many.example/");
  hostgate_stats(&st);
  assert(st.hosts == hosts_before);
  assert(lookup("one-too-many.example") == NULL);

  for (int i = 0; i < HG_SLOTS; i++) {
    host_url(u, sizeof u, "live", i);
    hostgate_release(u);
  }
  hostgate_stats(&st);
  assert(st.inflight == 0);
}

/* 5. Penalties delay the next start and are capped. */
static void test_penalize(void) {
  reset_table();
  const char *u = "https://busy.example/api";
  hostgate_penalize(u, 200);
  struct timespec a, b;
  clock_gettime(CLOCK_MONOTONIC, &a);
  assert(hostgate_acquire(u, 50) == 1);   /* waits the penalty, not 50 ms   */
  clock_gettime(CLOCK_MONOTONIC, &b);
  long el = (long)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
  assert(el >= 150);
  hostgate_release(u);

  hostgate_penalize(u, 3600L * 1000L);    /* an hour asked → a minute kept  */
  hg_slot *s = lookup("busy.example");
  assert(s);
  long long left = s->penalty_until_ms - mono_ms();
  assert(left > 0 && left <= HG_PENALTY_MAX_MS);
  /* A penalised slot is not reclaimable while the penalty runs. */
  assert(!slot_evictable(s, mono_ms() + HG_PENALTY_MAX_MS));
  hostgate_stats_t st;
  hostgate_stats(&st);
  assert(st.penalties == 2);
  /* Loopback is exempt from the gate, so it is never penalised either. */
  hostgate_penalize("http://127.0.0.1:8080/v1", 1000);
  hostgate_stats(&st);
  assert(st.penalties == 2);
}

/* 7. A penalty that lands while a thread is ALREADY parked is honoured: the
 * waiter's deadline was computed before the 429 arrived and used to fail open
 * inside the back-off. */
static int g_late_started;                 /* __atomic: read by the main thread */
static long long g_late_done_ms;
static void *late_waiter(void *arg) {
  __atomic_store_n(&g_late_started, 1, __ATOMIC_SEQ_CST);
  int got = hostgate_acquire((const char *)arg, 300);
  __atomic_store_n(&g_late_done_ms, mono_ms(), __ATOMIC_SEQ_CST);
  if (got) hostgate_release((const char *)arg);
  return NULL;
}
static void test_penalty_reaches_a_parked_waiter(void) {
  const char *u = "https://late.example/api";
  /* The scenario needs the penalty to land WHILE the waiter is parked, and
   * the waiter's budget is a real clock. Twice now a slow runner broke the
   * setup rather than the gate: macOS started the thread late (2026-11-27),
   * and under TSan the main thread's own nap outlasted the waiter's 100 ms
   * budget, so the waiter had failed open before the penalty existed
   * (2026-11-29). So: a 300 ms budget against a 1,000 ms penalty, and an
   * attempt in which the waiter was already gone when the penalty landed is
   * not a reading of the gate at all — it is retried, and only a setup that
   * cannot be established in five attempts fails. */
  int established = 0;
  for (int attempt = 0; attempt < 5 && !established; attempt++) {
    reset_table();
    assert(g_max_conc == 2);
    assert(hostgate_acquire(u, 1000) == 1);
    assert(hostgate_acquire(u, 1000) == 1);   /* host now at its concurrency cap */
    pthread_t th;
    __atomic_store_n(&g_late_started, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_late_done_ms, 0, __ATOMIC_SEQ_CST);
    pthread_create(&th, NULL, late_waiter, (void *)u);
    struct timespec tick = { 0, 1000000L };
    for (int i = 0; i < 5000 && !__atomic_load_n(&g_late_started, __ATOMIC_SEQ_CST); i++)
      nanosleep(&tick, NULL);
    assert(__atomic_load_n(&g_late_started, __ATOMIC_SEQ_CST));
    struct timespec nap = { 0, 30 * 1000000L };
    nanosleep(&nap, NULL);                    /* the waiter is parked, budget 300 ms */
    int gone = __atomic_load_n(&g_late_done_ms, __ATOMIC_SEQ_CST) != 0;
    long long penalised_at = mono_ms();
    hostgate_penalize(u, 1000);
    pthread_join(th, NULL);
    long long done = __atomic_load_n(&g_late_done_ms, __ATOMIC_SEQ_CST);
    if (gone || done - penalised_at < 5) {    /* it left before the penalty landed */
      hostgate_release(u); hostgate_release(u);
      continue;
    }
    established = 1;
    /* It waited out the PENALTY (measured from when the penalty landed), not
     * its own 300 ms budget, which had at most ~270 ms left by then. */
    assert(done - penalised_at >= 900);
    /* It failed open at the cap, and that start is stamped. */
    hg_slot *s = lookup("late.example");
    assert(s && mono_ms() - s->last_start_ms < 200);
    hostgate_release(u); hostgate_release(u);
  }
  assert(established);
}

/* 8. An override is a gap BETWEEN starts: the first request to a 30 s host
 * must not wait for process uptime to reach 30 s (a fresh slot's last start
 * was 0 on a monotonic clock that itself starts near 0 in a new container). */
static void test_first_request_never_waits(void) {
  reset_table();
  long long saved = g_clock_skew_ms;
  g_clock_skew_ms = 0;
  g_clock_skew_ms = 5 - mono_ms();          /* "5 ms after boot" */
  struct timespec a, b;
  clock_gettime(CLOCK_MONOTONIC, &a);
  assert(hostgate_acquire("https://old.reddit.com/r/x.json", 0) == 1);
  clock_gettime(CLOCK_MONOTONIC, &b);
  long el = (long)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
  assert(el < 500);
  hg_slot *s = lookup("old.reddit.com");
  assert(s && s->gap_ms == 30000);
  /* ...and the SECOND one does wait for the gap. */
  assert(slot_ready_at(s) - mono_ms() > 29000);
  hostgate_release("https://old.reddit.com/r/x.json");
  g_clock_skew_ms = saved;
}

/* 8b. A cancelled run does not sit in the gate. The second request to a
 * 30 s-gap host would wait ~30 s (and up to HG_OVERRIDE_MAX_WAIT_MS); with the
 * thread's cancel flag raised it returns at once and takes no slot, and with
 * the flag cleared the thread waits again as before. */
static void test_cancel_leaves_the_gate(void) {
  reset_table();
  long long saved = g_clock_skew_ms;
  g_clock_skew_ms = 0;
  g_clock_skew_ms = 5 - mono_ms();
  assert(hostgate_acquire("https://old.reddit.com/r/x.json", 0) == 1);
  hostgate_release("https://old.reddit.com/r/x.json");
  volatile int cancel = 1;
  hostgate_set_cancel(&cancel);
  assert(hostgate_cancelled());
  struct timespec a, b;
  clock_gettime(CLOCK_MONOTONIC, &a);
  assert(hostgate_acquire("https://old.reddit.com/r/y.json", 30000) == 0);
  clock_gettime(CLOCK_MONOTONIC, &b);
  long el = (long)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
  assert(el < 500);
  hg_slot *s = lookup("old.reddit.com");
  assert(s && s->in_flight == 0 && s->waiters == 0);
  cancel = 0;
  assert(!hostgate_cancelled());
  hostgate_set_cancel(NULL);
  assert(!hostgate_cancelled());
  g_clock_skew_ms = saved;
}

/* 9. hostgate_pace_ms answers from the configured table even when it is the
 * first hostgate call of the process (main calls it before anything else),
 * and JO_HOST_MIN_GAP_OVERRIDES entries are trimmed and lowercased. */
static void test_pace_ms_and_env_overrides(void) {
  assert(hostgate_pace_ms("reddit.com") == 30000);
  assert(hostgate_pace_ms("OLD.Reddit.com") == 30000);
  assert(hostgate_pace_ms("notreddit.com") == g_min_gap_ms);
  assert(hostgate_pace_ms("api.padded.example") == 700);
  assert(hostgate_pace_ms("tabbed.example") == 900);
  assert(hostgate_pace_ms("plain.example") == 300);
}

/* 6. Camera destination policy. */
static void test_camera_policy(void) {
  unsetenv("JO_HTTP_BLOCK_PRIVATE");
  assert(hostgate_camera_url_check("rtsp://127.0.0.1:554/live", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://192.168.1.10/snap.jpg", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://10.0.0.5:8080/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://[::1]/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://localhost/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://cam.localhost/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://169.254.169.254/latest/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://metadata.google.internal/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://8.8.8.8/x.jpg", 0) == HG_URL_OK);
  assert(hostgate_camera_url_check("rtsps://93.184.216.34/s", 0) == HG_URL_OK);
  assert(hostgate_camera_url_check("8.8.8.8/x.jpg", 0) == HG_URL_BAD_SCHEME);
  assert(hostgate_camera_url_check("ht tp://8.8.8.8/", 0) == HG_URL_BAD_SCHEME);
  assert(hostgate_camera_url_check("http:///nohost", 0) == HG_URL_BAD_HOST);
  /* resolve=1: a name that does not resolve is refused, never waved through */
  assert(hostgate_camera_url_check("rtsp://cam.invalid/s", 1) == HG_URL_BAD_HOST);
  assert(hostgate_camera_addr_check("10.1.2.3") == HG_URL_PRIVATE);
  assert(hostgate_camera_addr_check("127.0.0.1") == HG_URL_PRIVATE);
  assert(hostgate_camera_addr_check("8.8.8.8") == HG_URL_OK);
  /* The general floor refuses loopback by default since 2026-11-12 (7.). */
  assert(hostgate_url_check("http://127.0.0.1:8080/v1") == HG_URL_PRIVATE);

  /* The removed operator opt-in opens nothing. */
  setenv("JO_CAMERA_ALLOW_LAN", "1", 1);
  assert(hostgate_camera_url_check("http://192.168.1.10/snap.jpg", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("rtsp://127.0.0.1:554/live", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_addr_check("10.1.2.3") == HG_URL_PRIVATE);
  unsetenv("JO_CAMERA_ALLOW_LAN");

  /* The seam opens the LAN only under a lowered floor: the default (strict)
   * floor beats it, which is why every fixture test sets "0". */
  hostgate_camera_test_allow_lan(1);
  assert(hostgate_camera_url_check("http://192.168.1.10/snap.jpg", 0) == HG_URL_PRIVATE);
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);
  assert(hostgate_camera_url_check("http://192.168.1.10/snap.jpg", 0) == HG_URL_OK);
  assert(hostgate_camera_url_check("rtsp://127.0.0.1:554/live", 0) == HG_URL_OK);
  assert(hostgate_camera_addr_check("10.1.2.3") == HG_URL_OK);
  /* the seam is LAN, never metadata / link-local */
  assert(hostgate_camera_url_check("http://169.254.169.254/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_url_check("http://metadata.google.internal/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_addr_check("169.254.169.254") == HG_URL_PRIVATE);
  assert(hostgate_camera_addr_check("fe80::1") == HG_URL_PRIVATE);

  /* JO_HTTP_BLOCK_PRIVATE=1 beats even the seam. */
  setenv("JO_HTTP_BLOCK_PRIVATE", "1", 1);
  assert(hostgate_camera_url_check("http://192.168.1.10/", 0) == HG_URL_PRIVATE);
  assert(hostgate_camera_addr_check("192.168.1.10") == HG_URL_PRIVATE);
  unsetenv("JO_HTTP_BLOCK_PRIVATE");
  hostgate_camera_test_allow_lan(0);
  assert(hostgate_camera_url_check("http://192.168.1.10/", 0) == HG_URL_PRIVATE);
}

/* 7. hostgate_peek_ready_ms: the scheduler's non-blocking "is this host ready?"
 * (host-aware dispatch). It must answer without taking a slot, claiming one,
 * or waiting - and agree with what acquire() would do. */
static void test_peek_ready(void) {
  reset_table();
  hostgate_stats_t st0, st1;
  /* unknown host: nothing to wait for, and asking creates nothing */
  hostgate_stats(&st0);
  assert(hostgate_peek_ready_ms("peek-unknown.example") == 0);
  assert(hostgate_peek_ready_ms("") == 0 && hostgate_peek_ready_ms(NULL) == 0);
  assert(hostgate_peek_ready_ms("localhost") == 0 && hostgate_peek_ready_ms("127.0.0.1") == 0);
  hostgate_stats(&st1);
  assert(st1.hosts == st0.hosts && "a peek claimed a slot");
  assert(lookup("peek-unknown.example") == NULL);

  /* a granted start opens the gap: the peek reports it, then it closes */
  const char *u = "https://peek-a.example/x";
  assert(hostgate_acquire(u, 1000) == 1);
  long ms = hostgate_peek_ready_ms("peek-a.example");
  assert(ms > 0 && ms <= g_min_gap_ms && "gap not reported");
  hostgate_release(u);
  assert(hostgate_peek_ready_ms("peek-a.example") > 0 && "release does not reopen the gap");
  g_clock_skew_ms += g_min_gap_ms + 1;
  assert(hostgate_peek_ready_ms("peek-a.example") == 0);
  hostgate_stats(&st1);
  assert(st1.inflight == 0 && "peeking left something in flight");

  /* the in-flight cap alone blocks: no duration is knowable, a short one is given */
  const char *v = "https://peek-b.example/x";
  for (int k = 0; k < g_max_conc; k++) {
    assert(hostgate_acquire(v, 1000) == 1);
    g_clock_skew_ms += g_min_gap_ms + 1;
  }
  assert(hostgate_peek_ready_ms("peek-b.example") == HG_PEEK_BUSY_MS);
  hostgate_release(v);
  assert(hostgate_peek_ready_ms("peek-b.example") == 0);
  for (int k = 1; k < g_max_conc; k++) hostgate_release(v);

  /* a server-requested penalty is reported as time remaining */
  hostgate_penalize("https://peek-c.example/x", 5000);
  ms = hostgate_peek_ready_ms("peek-c.example");
  assert(ms > 4000 && ms <= 5000);

  /* an override host (reddit.com, 30 s) reports its long gap */
  assert(hostgate_acquire("https://old.reddit.com/r/x", 1000) == 1);
  hostgate_release("https://old.reddit.com/r/x");
  ms = hostgate_peek_ready_ms("old.reddit.com");
  assert(ms > 25000 && ms <= 30000);
  printf("  peek: unknown 0, gap, in-flight cap, penalty, override - nothing claimed\n");
}

/* 7b. The general outbound floor and the service scope. */
static void test_general_floor(void) {
  const char *priv[] = { "http://127.0.0.1:8080/v1", "http://10.0.0.5/",
                         "http://192.168.1.10/", "http://[::1]/",
                         "http://localhost:8080/", "http://100.64.0.1/", NULL };
  /* default: unset, empty, "1", "yes" are all strict */
  const char *strict_vals[] = { NULL, "", "1", "yes" };
  for (int v = 0; v < 4; v++) {
    if (strict_vals[v]) setenv("JO_HTTP_BLOCK_PRIVATE", strict_vals[v], 1);
    else unsetenv("JO_HTTP_BLOCK_PRIVATE");
    for (int i = 0; priv[i]; i++)
      assert(hostgate_url_check(priv[i]) == HG_URL_PRIVATE);
    assert(hostgate_addr_check_floor("127.0.0.1") == HG_URL_PRIVATE);
    assert(hostgate_addr_check_floor("172.16.3.4") == HG_URL_PRIVATE);
    assert(hostgate_url_check("https://93.184.216.34/x") == HG_URL_OK);
    assert(hostgate_addr_check_floor("8.8.8.8") == HG_URL_OK);
  }
  /* the service scope: lenient floor, restored on exit, metadata still out */
  unsetenv("JO_HTTP_BLOCK_PRIVATE");
  int prev = hostgate_service_scope(1);
  assert(prev == 0);
  assert(hostgate_url_check("http://127.0.0.1:8080/v1") == HG_URL_OK);
  assert(hostgate_url_check("http://localhost:8080/") == HG_URL_OK);
  assert(hostgate_addr_check_floor("127.0.0.1") == HG_URL_OK);
  assert(hostgate_addr_check_floor("10.0.0.5") == HG_URL_OK);
  assert(hostgate_url_check("http://169.254.169.254/latest/") == HG_URL_PRIVATE);
  assert(hostgate_url_check("http://metadata.google.internal/") == HG_URL_PRIVATE);
  assert(hostgate_addr_check_floor("169.254.169.254") == HG_URL_PRIVATE);
  assert(hostgate_addr_check_floor("fe80::1") == HG_URL_PRIVATE);
  /* a camera is never a service: the scope does not touch the camera policy */
  assert(hostgate_camera_url_check("rtsp://127.0.0.1:554/live", 0) == HG_URL_PRIVATE);
  assert(hostgate_service_scope(prev) == 1);
  assert(hostgate_url_check("http://127.0.0.1:8080/v1") == HG_URL_PRIVATE);
  /* "0" is the operator's opt-out: the old floor for every fetch */
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);
  for (int i = 0; priv[i]; i++) assert(hostgate_url_check(priv[i]) == HG_URL_OK);
  assert(hostgate_url_check("http://169.254.169.254/") == HG_URL_PRIVATE);
  unsetenv("JO_HTTP_BLOCK_PRIVATE");
}

/* ENG-15: the metadata ranges and the IPv6 forms that embed an IPv4 address
 * are judged at the FLOOR (non-strict), by the address they embed. */
static void test_floor_address_classes(void) {
  unsetenv("JO_HTTP_BLOCK_PRIVATE");
  /* floor: blocked even when not strict */
  assert(hostgate_addr_check("100.100.100.200", 0) == HG_URL_PRIVATE);
  /* the rest of CGNAT (Tailscale's range) is strict-only, like RFC1918 */
  assert(hostgate_addr_check("100.64.0.1", 0) == HG_URL_OK);
  assert(hostgate_addr_check("100.127.255.254", 0) == HG_URL_OK);
  assert(hostgate_addr_check("100.63.0.1", 0) == HG_URL_OK);
  assert(hostgate_addr_check("100.128.0.1", 0) == HG_URL_OK);
  assert(hostgate_addr_check("192.0.0.192", 0) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("192.0.1.1", 0) == HG_URL_OK);
  assert(hostgate_addr_check("64:ff9b::a9fe:a9fe", 0) == HG_URL_PRIVATE);   /* 169.254.169.254 */
  assert(hostgate_addr_check("2002:a9fe:a9fe::1", 0) == HG_URL_PRIVATE);   /* 6to4 of it */
  assert(hostgate_addr_check("::a9fe:a9fe", 0) == HG_URL_PRIVATE);         /* v4-compatible */
  assert(hostgate_addr_check("::ffff:169.254.169.254", 0) == HG_URL_PRIVATE);
  /* embedded private address: strict only, like the bare v4 */
  assert(hostgate_addr_check("64:ff9b::a00:5", 0) == HG_URL_OK);           /* 10.0.0.5 */
  assert(hostgate_addr_check("64:ff9b::a00:5", 1) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("2002:7f00:1::", 1) == HG_URL_PRIVATE);       /* 127.0.0.1 */
  assert(hostgate_addr_check("2002:7f00:1::", 0) == HG_URL_OK);
  /* embedded PUBLIC address stays reachable */
  assert(hostgate_addr_check("64:ff9b::808:808", 1) == HG_URL_OK);         /* 8.8.8.8 */
  assert(hostgate_addr_check("2002:808:808::1", 1) == HG_URL_OK);
  assert(hostgate_addr_check("2606:4700:4700::1111", 1) == HG_URL_OK);
  /* unchanged: loopback v6 is strict-only, unspecified is floor */
  assert(hostgate_addr_check("::1", 0) == HG_URL_OK);
  assert(hostgate_addr_check("::1", 1) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("::", 0) == HG_URL_PRIVATE);
}

/* Review 2026-12-13: the IPv4 spellings inet_pton does not read, Teredo and
 * the other new ranges, and scoped IPv6 (which failed OPEN). */
static void test_literal_forms_and_scopes(void) {
  unsetenv("JO_HTTP_BLOCK_PRIVATE");
  /* every non-dotted-quad spelling of 127.0.0.1 / 169.254.169.254 */
  assert(hostgate_addr_check("2130706433", 1) == HG_URL_PRIVATE);     /* decimal */
  assert(hostgate_addr_check("0177.0.0.1", 1) == HG_URL_PRIVATE);     /* octal   */
  assert(hostgate_addr_check("0x7f.1", 1) == HG_URL_PRIVATE);         /* hex     */
  assert(hostgate_addr_check("127.1", 1) == HG_URL_PRIVATE);          /* short   */
  assert(hostgate_addr_check("0xa9fea9fe", 0) == HG_URL_PRIVATE);     /* metadata, floor */
  assert(hostgate_url_check_strict_nodns("http://2130706433/") == HG_URL_PRIVATE);
  assert(hostgate_url_check_strict_nodns("http://0x7f.1:8080/x") == HG_URL_PRIVATE);
  /* a host NAME is not a literal and is judged on what it resolves to */
  assert(hostgate_addr_check("example.org", 1) == HG_URL_OK);
  assert(hostgate_addr_check("8.8.8.8", 1) == HG_URL_OK);
  /* Teredo, site-local, local-use NAT64 */
  assert(hostgate_addr_check("2001:0:4136:e378:8000:63bf:3fff:fdd2", 0) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("fec0::1", 1) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("fec0::1", 0) == HG_URL_OK);
  assert(hostgate_addr_check("64:ff9b:1::808:808", 1) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("64:ff9b:1::a9fe:a9fe", 0) == HG_URL_PRIVATE);
  /* a global 2001:db8-style address outside Teredo is untouched */
  assert(hostgate_addr_check("2001:4860:4860::8888", 1) == HG_URL_OK);
  /* scoped IPv6 and an unparseable v6 literal fail CLOSED */
  assert(hostgate_addr_check("fe80::1%2", 0) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("fe80::1%eth0", 0) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("2606:4700::1%3", 1) == HG_URL_PRIVATE);
  assert(hostgate_addr_check("fe80::zz", 0) == HG_URL_PRIVATE);
  assert(hostgate_url_check_strict_nodns("http://[fe80::1%25eth0]/") == HG_URL_PRIVATE);
}

int main(void) {
  setenv("JO_HOST_MIN_GAP_OVERRIDES",
         " Padded.Example = 700 ,\tTABBED.example\t=900,plain.example=300", 1);
  assert(hostgate_pace_ms("reddit.com") == 30000);   /* before any fetch */
  test_pace_ms_and_env_overrides();
  /* Shrink nothing: the real TTL and the real capacity, with a fake clock. */
  test_many_hosts_all_gated();
  test_reclaim_never_takes_live_slot();
  test_full_table_fail_open_counted();
  test_penalize();
  test_penalty_reaches_a_parked_waiter();
  test_first_request_never_waits();
  test_peek_ready();
  test_cancel_leaves_the_gate();
  test_camera_policy();
  test_general_floor();
  test_floor_address_classes();
  test_literal_forms_and_scopes();
  printf("test_hostgate: OK\n");
  return 0;
}
