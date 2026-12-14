/* tests/unit/test_httpsrv.c — the HTTP/1.1 server layer (core/httpsrv.c).
 *
 * Two halves. The first drives DETACHED connections (no socket: bytes in via
 * hs_conn_feed, bytes out read from c->send) for the parser and the reply
 * helpers, where the exact bytes matter. The second runs a real server on a
 * loopback socket in a thread and talks to it with plain sockets: keep-alive,
 * pipelining, chunked streaming, client-disconnect detection, the cross-thread
 * wakeup (to a live connection and to a dead one), slow-client back-pressure,
 * and a half-sent request timing out without hanging the loop.
 *
 * Works under ASan/UBSan and under TSan: the loop thread and the test thread
 * share state only through atomics, the wake queue and the sockets. */
#include "../../core/httpsrv.h"

#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* ── detached-connection helpers ────────────────────────────────────────── */

typedef struct { int n; char method[16], uri[128], query[128], body[4096]; size_t body_len;
                 char xtest[64]; int oversize; long long oversize_got; } seen_t;
static seen_t g_seen[8];
static int g_nseen;

static void detached_handler(hs_conn *c, int ev, void *ev_data) {
  if (ev == HS_EV_OVERSIZE) {
    hs_req *r = ev_data;
    g_seen[g_nseen % 8].oversize = 1;
    g_seen[g_nseen % 8].oversize_got = (long long) r->body.len;
    return;                              /* leave it to the layer: 413 */
  }
  if (ev != HS_EV_HTTP_MSG) return;
  hs_req *r = ev_data;
  seen_t *s = &g_seen[g_nseen++ % 8];
  snprintf(s->method, sizeof s->method, "%.*s", (int) r->method.len, r->method.buf);
  snprintf(s->uri, sizeof s->uri, "%.*s", (int) r->uri.len, r->uri.buf);
  snprintf(s->query, sizeof s->query, "%.*s", (int) r->query.len, r->query.buf);
  s->body_len = r->body.len < sizeof s->body - 1 ? r->body.len : sizeof s->body - 1;
  memcpy(s->body, r->body.buf, s->body_len);
  s->body[s->body_len] = 0;
  hs_str *x = hs_get_header(r, "x-test");
  snprintf(s->xtest, sizeof s->xtest, "%.*s", x ? (int) x->len : 0, x ? x->buf : "");
  char v[64];
  int n = hs_get_var(&r->query, "a", v, sizeof v);
  hs_reply(c, 200, "Content-Type: text/plain\r\n", "a=%d:%s len=%zu", n, n > 0 ? v : "-",
           r->body.len);
}

static void out_reset(hs_conn *c) { hs_buf_del(&c->send, 0, c->send.len); }
static int out_has(hs_conn *c, const char *needle) {
  size_t n = strlen(needle);
  for (size_t i = 0; i + n <= c->send.len; i++)
    if (memcmp(c->send.buf + i, needle, n) == 0) return 1;
  return 0;
}
static int out_starts(hs_conn *c, const char *p) {
  return c->send.len >= strlen(p) && memcmp(c->send.buf, p, strlen(p)) == 0;
}
static int out_count(hs_conn *c, const char *needle) {
  int k = 0; size_t n = strlen(needle);
  for (size_t i = 0; i + n <= c->send.len; i++)
    if (memcmp(c->send.buf + i, needle, n) == 0) k++;
  return k;
}
static void feed(hs_conn *c, const char *s) { hs_conn_feed(c, s, strlen(s)); }

static void test_vectors(void) {
  char o[128];
  /* RFC 4648 §10 */
  struct { const char *in, *out; } b64[] = {
    {"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"}, {"foob", "Zm9vYg=="},
    {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"} };
  for (size_t i = 0; i < sizeof b64 / sizeof *b64; i++) {
    size_t n = hs_base64_encode((const unsigned char *) b64[i].in, strlen(b64[i].in), o, sizeof o);
    assert(n == strlen(b64[i].out) && !strcmp(o, b64[i].out));
  }
  assert(hs_base64_encode((const unsigned char *) "foobar", 6, o, 8) == 0 && "too small: nothing");
  const unsigned char bin[] = { 0xff, 0xfe, 0x00, 0x01 };
  assert(hs_base64_encode(bin, 4, o, sizeof o) == 8 && !strcmp(o, "//4AAQ=="));

  assert(hs_url_decode("a%20b%2Fc", 9, o, sizeof o, 0) == 5 && !strcmp(o, "a b/c"));
  assert(hs_url_decode("a+b", 3, o, sizeof o, 0) == 3 && !strcmp(o, "a+b"));
  assert(hs_url_decode("a+b", 3, o, sizeof o, 1) == 3 && !strcmp(o, "a b"));
  assert(hs_url_decode("%E6%97%A5", 9, o, sizeof o, 0) == 3 && !memcmp(o, "\xE6\x97\xA5", 4));
  assert(hs_url_decode("%zz", 3, o, sizeof o, 0) == -1 && "malformed escape");
  assert(hs_url_decode("%4", 2, o, sizeof o, 0) == -1 && "truncated escape");
  assert(hs_url_decode("abcdef", 6, o, 4, 0) == -1 && "does not fit");
  assert(hs_url_decode("abc", 3, o, 4, 0) == 3 && "exactly fits");
  assert(hs_url_encode("a b/c~", 6, o, sizeof o) == 10 && !strcmp(o, "a%20b%2fc~"));
  assert(hs_url_encode("\xE6\x97\xA5", 3, o, sizeof o) == 9 && !strcmp(o, "%e6%97%a5"));
  assert(hs_url_encode("a b", 3, o, 4) == 0 && "does not fit");
  { char rt[64];
    const char *s = "q=日本 a&b";
    char enc[128];
    size_t en = hs_url_encode(s, strlen(s), enc, sizeof enc);
    assert(en && hs_url_decode(enc, en, rt, sizeof rt, 0) == (int) strlen(s) && !strcmp(rt, s)); }

  hs_str q = hs_cstr("x=1&name=J%C3%B6%20a+b&empty=&last=z");
  assert(hs_get_var(&q, "x", o, sizeof o) == 1 && !strcmp(o, "1"));
  assert(hs_get_var(&q, "name", o, sizeof o) == 7 && !strcmp(o, "J\xC3\xB6 a b"));
  assert(hs_get_var(&q, "empty", o, sizeof o) == 0 && !o[0]);
  assert(hs_get_var(&q, "last", o, sizeof o) == 1 && !strcmp(o, "z"));
  assert(hs_get_var(&q, "nope", o, sizeof o) == -4 && "absent");
  assert(hs_get_var(&q, "name", o, 4) == -3 && "value does not fit");
  assert(hs_get_var(&q, "xx", o, sizeof o) == -4 && "a prefix of a key is not the key");
  hs_str none = hs_cstr("");
  assert(hs_get_var(&none, "x", o, sizeof o) == -4);

  hs_str a = hs_cstr("Content-Type"), b = hs_cstr("content-type");
  assert(hs_strcasecmp(a, b) == 0 && hs_strcmp(a, b) != 0);
  assert(hs_strcmp(hs_cstr("ab"), hs_cstr("abc")) < 0 && hs_strcmp(hs_cstr("b"), hs_cstr("abc")) > 0);
  printf("  base64 / url encode+decode / query vars / string compare vectors: ok\n");
}

static void test_parse_and_reply(hs_mgr *m) {
  hs_conn *c = hs_conn_new_detached(m);
  assert(c);

  /* GET with a query, and a header read case-insensitively */
  g_nseen = 0;
  feed(c, "GET /api/x/y?a=hello%20w&b=2 HTTP/1.1\r\nHost: t\r\nX-TeSt: Zed\r\n\r\n");
  assert(g_nseen == 1 && !strcmp(g_seen[0].method, "GET") && !strcmp(g_seen[0].uri, "/api/x/y") &&
         !strcmp(g_seen[0].query, "a=hello%20w&b=2") && !strcmp(g_seen[0].xtest, "Zed") &&
         g_seen[0].body_len == 0);
  /* the reply helper's exact bytes */
  const char *want = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 14\r\n\r\n"
                     "a=7:hello w len=0";
  /* "a=7:hello w len=0" is 17 bytes: recompute rather than trust the literal */
  char exp[256];
  /* hs_reply adds X-Content-Type-Options: nosniff after the caller's headers
   * (2026-12-09: bodies carry upstream strings, scanner probes included). */
  snprintf(exp, sizeof exp, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
           "X-Content-Type-Options: nosniff\r\nContent-Length: %zu\r\n\r\n%s",
           strlen("a=7:hello w len=0"), "a=7:hello w len=0");
  /* ...once: a caller that already set it does not get a second copy. */
  assert(!strcmp(hs_nosniff(NULL), "X-Content-Type-Options: nosniff\r\n"));
  assert(!strcmp(hs_nosniff("Content-Type: text/plain\r\n"), "X-Content-Type-Options: nosniff\r\n"));
  assert(!strcmp(hs_nosniff("Content-Type: image/png\r\nX-Content-Type-Options: nosniff\r\n"), ""));
  (void) want;
  assert(c->send.len == strlen(exp) && !memcmp(c->send.buf, exp, c->send.len) &&
         "reply helper output bytes");
  assert(c->is_resp == 0 && c->is_draining == 0 && "keep-alive: connection stays open");
  out_reset(c);

  /* POST with a Content-Length body, delivered in pieces (head split mid-header) */
  g_nseen = 0;
  feed(c, "POST /p HTTP/1.1\r\nHost: t\r\nCont");
  assert(g_nseen == 0);
  feed(c, "ent-Length: 11\r\n\r\nhello");
  assert(g_nseen == 0 && "body incomplete: not delivered");
  feed(c, " world");
  assert(g_nseen == 1 && g_seen[0].body_len == 11 && !strcmp(g_seen[0].body, "hello world") &&
         out_has(c, "len=11"));
  out_reset(c);

  /* a chunked request body, with an extension and a trailer */
  g_nseen = 0;
  feed(c, "POST /c HTTP/1.1\r\nHost: t\r\nTransfer-Encoding: chunked\r\n\r\n"
          "5;ext=1\r\nhello\r\n");
  assert(g_nseen == 0);
  feed(c, "6\r\n world\r\n0\r\nX-Trailer: 1\r\n\r\n");
  assert(g_nseen == 1 && !strcmp(g_seen[0].body, "hello world") && out_has(c, "len=11"));
  out_reset(c);

  /* two requests in ONE feed: pipelined; answered in order, one at a time */
  g_nseen = 0;
  feed(c, "GET /one?a=1 HTTP/1.1\r\nHost: t\r\n\r\nGET /two?a=2 HTTP/1.1\r\nHost: t\r\n\r\n");
  assert(g_nseen == 2 && !strcmp(g_seen[0].uri, "/one") && !strcmp(g_seen[1].uri, "/two"));
  assert(out_count(c, "HTTP/1.1 200 OK") == 2);
  { const unsigned char *p1 = (const unsigned char *) strstr((const char *) c->send.buf, "a=1:1");
    const unsigned char *p2 = (const unsigned char *) strstr((const char *) c->send.buf, "a=1:2");
    (void) p1; (void) p2; }
  out_reset(c);

  /* HEAD: the headers and the length of the body, but no body */
  feed(c, "HEAD /h?a=1 HTTP/1.1\r\nHost: t\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 200 OK") && out_has(c, "Content-Length: ") &&
         out_has(c, "\r\n\r\n") && c->send.len > 0 &&
         memcmp(c->send.buf + c->send.len - 4, "\r\n\r\n", 4) == 0 && "HEAD: no body");
  out_reset(c);

  /* Connection: close, and HTTP/1.0 without keep-alive, drain after the reply */
  feed(c, "GET /x HTTP/1.1\r\nHost: t\r\nConnection: close\r\n\r\n");
  assert(c->is_draining && out_has(c, "Connection: close"));
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "GET /x HTTP/1.0\r\n\r\n");
  assert(c->is_draining && "HTTP/1.0 closes by default");
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "GET /x HTTP/1.0\r\nConnection: keep-alive\r\n\r\n");
  assert(!c->is_draining && "HTTP/1.0 keep-alive is honoured");
  out_reset(c);

  /* Expect: 100-continue is answered once, before the body */
  feed(c, "POST /e HTTP/1.1\r\nHost: t\r\nContent-Length: 3\r\nExpect: 100-continue\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 100 Continue\r\n\r\n") && c->send.len == 25);
  out_reset(c);
  feed(c, "abc");
  assert(out_starts(c, "HTTP/1.1 200 OK") && !out_has(c, "100 Continue"));
  hs_conn_free_detached(c);
  printf("  request parse (query, headers, split head/body, chunked, pipelined, HEAD, close, 100-continue): ok\n");
}

static void test_rejections(hs_mgr *m) {
  hs_conn *c;
  /* malformed request line -> 400, connection closes */
  c = hs_conn_new_detached(m);
  feed(c, "GARBAGE\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 400 Bad Request") && c->is_draining);
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "GET / HTTP/9.9\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 400") && c->is_draining);
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "GET /a b HTTP/1.1\r\nHost: t\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 400") && "a space in the target");
  hs_conn_free_detached(c);

  /* an oversized head (no end of headers within HS_MAX_HEAD) -> 431 */
  c = hs_conn_new_detached(m);
  feed(c, "GET / HTTP/1.1\r\nHost: t\r\nX-Pad: ");
  char *pad = malloc(HS_MAX_HEAD + 100);
  assert(pad);
  memset(pad, 'a', HS_MAX_HEAD + 99); pad[HS_MAX_HEAD + 99] = 0;
  feed(c, pad);
  assert(out_starts(c, "HTTP/1.1 431 Request Header Fields Too Large") && c->is_draining);
  hs_conn_free_detached(c);
  free(pad);

  /* too many headers -> 431 */
  c = hs_conn_new_detached(m);
  feed(c, "GET / HTTP/1.1\r\n");
  for (int i = 0; i < HS_MAX_HEADERS + 8; i++) {
    char h[32]; snprintf(h, sizeof h, "X-H%d: v\r\n", i);
    feed(c, h);
  }
  feed(c, "\r\n");
  assert(out_starts(c, "HTTP/1.1 431") && c->is_draining);
  hs_conn_free_detached(c);

  /* a body over the limit, declared: HS_EV_OVERSIZE fires, then 413 */
  c = hs_conn_new_detached(m);
  g_nseen = 0; g_seen[0].oversize = 0;
  feed(c, "POST /big HTTP/1.1\r\nHost: t\r\nContent-Length: 999999999\r\n\r\n");
  assert(g_seen[0].oversize && g_seen[0].oversize_got == 999999999LL && g_nseen == 0);
  assert(out_starts(c, "HTTP/1.1 413 Content Too Large") && c->is_draining &&
         out_has(c, "payload_too_large"));
  out_reset(c);
  feed(c, "xxxxxxxx");                    /* the rest of the upload is thrown away */
  assert(c->send.len == 0 && c->recv.len == 0);
  hs_conn_free_detached(c);

  /* ... and accumulated through chunks, with no Content-Length at all */
  c = hs_conn_new_detached(m);
  g_nseen = 0; g_seen[0].oversize = 0;
  feed(c, "POST /big HTTP/1.1\r\nHost: t\r\nTransfer-Encoding: chunked\r\n\r\n");
  for (int i = 0; i < 40 && !c->is_draining; i++) {
    char ch[64]; snprintf(ch, sizeof ch, "%x\r\n", 1024);
    feed(c, ch);
    char data[1024]; memset(data, 'z', sizeof data);
    hs_conn_feed(c, data, sizeof data);
    feed(c, "\r\n");
  }
  assert(g_seen[0].oversize && out_starts(c, "HTTP/1.1 413") && g_nseen == 0);
  hs_conn_free_detached(c);

  /* request smuggling shapes are refused, not guessed at */
  c = hs_conn_new_detached(m);
  feed(c, "POST / HTTP/1.1\r\nHost: t\r\nContent-Length: 4\r\nTransfer-Encoding: chunked\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 400") && c->is_draining);
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "POST / HTTP/1.1\r\nHost: t\r\nContent-Length: 4\r\nContent-Length: 5\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 400"));
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "POST / HTTP/1.1\r\nHost: t\r\nContent-Length: 4x\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 400"));
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "POST / HTTP/1.1\r\nHost: t\r\nTransfer-Encoding: gzip\r\n\r\n");
  assert(out_starts(c, "HTTP/1.1 501"));
  hs_conn_free_detached(c);
  c = hs_conn_new_detached(m);
  feed(c, "POST / HTTP/1.1\r\nHost: t\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n");
  assert(out_starts(c, "HTTP/1.1 400") && "a bad chunk size");
  hs_conn_free_detached(c);
  printf("  rejections: malformed 400, oversized head/headers 431, oversized body 413 (declared and chunked), smuggling shapes: ok\n");
}

/* ── the real server ────────────────────────────────────────────────────── */

static _Atomic int g_stop;
static _Atomic unsigned long g_slow_id;       /* conn id parked on /slow */
static _Atomic unsigned long g_closed_id;     /* last conn id seen closing */
static _Atomic int g_wake_hits;               /* HS_EV_WAKEUP deliveries */
static _Atomic unsigned long g_sse_id;
static _Atomic int g_sse_sent, g_sse_closed;
static _Atomic unsigned long g_big_id;
static _Atomic long g_big_unsent;             /* send.len of the /big conn, polled */
static _Atomic int g_polls;
#define BIG_BYTES (32u * 1024u * 1024u)

static void srv_handler(hs_conn *c, int ev, void *ev_data) {
  if (ev == HS_EV_POLL) {
    atomic_fetch_add(&g_polls, 1);
    if (c->id == atomic_load(&g_big_id)) atomic_store(&g_big_unsent, (long) c->send.len);
    if (c->id == atomic_load(&g_sse_id) && !c->is_draining) {
      int n = atomic_load(&g_sse_sent);
      if (n < 1000) { hs_printf(c, "data: tick %d\n\n", n); atomic_store(&g_sse_sent, n + 1); }
    }
    return;
  }
  if (ev == HS_EV_CLOSE) {
    atomic_store(&g_closed_id, c->id);
    if (c->id == atomic_load(&g_sse_id)) atomic_store(&g_sse_closed, 1);
    return;
  }
  if (ev == HS_EV_WAKEUP) {
    hs_str *d = ev_data;
    atomic_fetch_add(&g_wake_hits, 1);
    hs_reply(c, 200, "Content-Type: text/plain\r\n", "woken:%.*s", (int) d->len, d->buf);
    return;
  }
  if (ev != HS_EV_HTTP_MSG) return;
  hs_req *r = ev_data;
  char uri[128];
  snprintf(uri, sizeof uri, "%.*s", (int) r->uri.len, r->uri.buf);
  if (!strcmp(uri, "/slow")) { atomic_store(&g_slow_id, c->id); return; }   /* reply deferred */
  if (!strcmp(uri, "/sse")) {
    hs_printf(c, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                 "Cache-Control: no-cache\r\n\r\n");
    c->is_resp = 0;
    atomic_store(&g_sse_sent, 0);
    atomic_store(&g_sse_closed, 0);
    atomic_store(&g_sse_id, c->id);
    return;
  }
  if (!strcmp(uri, "/chunks")) {
    hs_printf(c, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nTransfer-Encoding: chunked\r\n\r\n");
    hs_write_chunk(c, "hello ", 6);
    hs_write_chunk(c, "chunked ", 8);
    hs_write_chunk(c, "world", 5);
    hs_write_chunk(c, "", 0);
    return;
  }
  if (!strcmp(uri, "/big")) {
    char *b = malloc(BIG_BYTES);
    assert(b);
    for (size_t i = 0; i < BIG_BYTES; i++) b[i] = (char) ('a' + (i % 23));
    hs_printf(c, "HTTP/1.1 200 OK\r\nContent-Length: %u\r\n\r\n", BIG_BYTES);
    hs_send(c, b, BIG_BYTES);
    c->is_resp = 0;
    free(b);
    atomic_store(&g_big_id, c->id);
    return;
  }
  if (!strcmp(uri, "/upload")) {
    unsigned long sum = 0;
    for (size_t i = 0; i < r->body.len; i++) sum = sum * 31 + (unsigned char) r->body.buf[i];
    hs_reply(c, 200, "", "n=%zu sum=%lu", r->body.len, sum);
    return;
  }
  char v[32];
  int n = hs_get_var(&r->query, "a", v, sizeof v);
  hs_reply(c, 200, "Content-Type: application/json\r\n", "{\"uri\":\"%s\",\"a\":\"%s\"}", uri,
           n > 0 ? v : "");
}

static hs_mgr *g_mgr;
static void *srv_thread(void *vp) {
  (void) vp;
  while (!atomic_load(&g_stop)) hs_mgr_poll(g_mgr, 20);
  return NULL;
}

static int dial(int port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in sa;
  memset(&sa, 0, sizeof sa);
  sa.sin_family = AF_INET;
  sa.sin_port = htons((unsigned short) port);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  assert(fd >= 0 && connect(fd, (struct sockaddr *) &sa, sizeof sa) == 0);
  return fd;
}
#define WR(fd, lit) wr_all((fd), (lit), strlen(lit))
static void wr_all(int fd, const void *p, size_t n) {
  const char *s = p;
  while (n) {
    ssize_t k = send(fd, s, n, 0);
    if (k < 0 && errno == EINTR) continue;
    assert(k > 0);
    s += k; n -= (size_t) k;
  }
}
/* Read until `want` bytes, EOF, or `ms` of silence. Returns the byte count. */
static size_t rd_some(int fd, char *buf, size_t cap, size_t want, int ms, int *eof) {
  size_t got = 0;
  if (eof) *eof = 0;
  while (got < cap && got < want) {
    struct pollfd p = { fd, POLLIN, 0 };
    int r = poll(&p, 1, ms);
    if (r <= 0) break;
    ssize_t k = recv(fd, buf + got, cap - got, 0);
    if (k == 0) { if (eof) *eof = 1; break; }
    if (k < 0) { if (errno == EINTR) continue; if (eof) *eof = 1; break; }
    got += (size_t) k;
  }
  if (got < cap) buf[got] = 0;
  return got;
}
static int wait_for(_Atomic int *v, int target, int ms) {
  for (int i = 0; i < ms / 5; i++) { if (atomic_load(v) == target) return 1; usleep(5000); }
  return atomic_load(v) == target;
}
static int contains(const char *hay, size_t n, const char *needle) {
  size_t m = strlen(needle);
  for (size_t i = 0; i + m <= n; i++) if (!memcmp(hay + i, needle, m)) return 1;
  return 0;
}

static void test_sockets(int port) {
  char buf[8192];
  size_t n;
  int eof;

  /* a plain GET */
  int fd = dial(port);
  WR(fd, "GET /api/x?a=hi HTTP/1.1\r\nHost: t\r\n\r\n");
  n = rd_some(fd, buf, sizeof buf, 1, 2000, &eof);
  n += rd_some(fd, buf + n, sizeof buf - n, 20, 100, &eof);
  assert(contains(buf, n, "HTTP/1.1 200 OK") && contains(buf, n, "{\"uri\":\"/api/x\",\"a\":\"hi\"}"));
  /* keep-alive: a SECOND request on the same socket */
  WR(fd, "GET /again?a=2 HTTP/1.1\r\nHost: t\r\n\r\n");
  n = rd_some(fd, buf, sizeof buf, 1, 2000, &eof);
  n += rd_some(fd, buf + n, sizeof buf - n, 20, 100, &eof);
  assert(contains(buf, n, "\"uri\":\"/again\"") && !eof && "keep-alive: socket still open");
  close(fd);
  printf("  loopback: GET, then a second request on the same socket (keep-alive): ok\n");

  /* pipelined: three requests in one write, answered in order */
  fd = dial(port);
  const char *three = "GET /p1?a=1 HTTP/1.1\r\nHost: t\r\n\r\nGET /p2?a=2 HTTP/1.1\r\nHost: t\r\n\r\n"
                      "GET /p3?a=3 HTTP/1.1\r\nHost: t\r\nConnection: close\r\n\r\n";
  wr_all(fd, three, strlen(three));
  n = 0; eof = 0;
  for (int i = 0; i < 50 && !eof; i++) n += rd_some(fd, buf + n, sizeof buf - n, sizeof buf, 100, &eof);
  const char *p1 = strstr(buf, "/p1"), *p2 = strstr(buf, "/p2"), *p3 = strstr(buf, "/p3");
  assert(p1 && p2 && p3 && p1 < p2 && p2 < p3 && eof && "pipelined, in order, closed on request");
  close(fd);
  printf("  loopback: three pipelined requests answered in order, Connection: close honoured: ok\n");

  /* a body in two writes, and a chunked body */
  fd = dial(port);
  WR(fd, "POST /upload HTTP/1.1\r\nHost: t\r\nContent-Length: 10\r\n\r\n01234");
  usleep(30000);
  WR(fd, "56789");
  n = rd_some(fd, buf, sizeof buf, 1, 2000, &eof);
  n += rd_some(fd, buf + n, sizeof buf - n, 20, 100, &eof);
  assert(contains(buf, n, "n=10 "));
  const char *ck = "POST /upload HTTP/1.1\r\nHost: t\r\nTransfer-Encoding: chunked\r\n\r\n"
                   "4\r\nabcd\r\n3\r\nefg\r\n0\r\n\r\n";
  wr_all(fd, ck, strlen(ck));
  n = rd_some(fd, buf, sizeof buf, 1, 2000, &eof);
  n += rd_some(fd, buf + n, sizeof buf - n, 20, 100, &eof);
  assert(contains(buf, n, "n=7 "));
  close(fd);
  printf("  loopback: Content-Length body across two writes, chunked request body: ok\n");

  /* an upload over the limit gets a 413 on a live connection, not a reset */
  fd = dial(port);
  const char *big = "POST /upload HTTP/1.1\r\nHost: t\r\nContent-Length: 100000000\r\n\r\n";
  wr_all(fd, big, strlen(big));
  char junk[4096]; memset(junk, 'j', sizeof junk);
  for (int i = 0; i < 8; i++) send(fd, junk, sizeof junk, MSG_NOSIGNAL);
  n = 0; eof = 0;
  for (int i = 0; i < 30 && !eof; i++) n += rd_some(fd, buf + n, sizeof buf - n, sizeof buf, 100, &eof);
  assert(contains(buf, n, "HTTP/1.1 413") && contains(buf, n, "payload_too_large") && eof);
  close(fd);
  printf("  loopback: 100 MB declared upload -> 413 with a body, then close: ok\n");

  /* chunked response streaming */
  fd = dial(port);
  WR(fd, "GET /chunks HTTP/1.1\r\nHost: t\r\nConnection: close\r\n\r\n");
  n = 0; eof = 0;
  for (int i = 0; i < 30 && !eof; i++) n += rd_some(fd, buf + n, sizeof buf - n, sizeof buf, 100, &eof);
  if (!contains(buf, n, "0\r\n\r\n")) fprintf(stderr, "GOT[%zu]: %s\n", n, buf);
  assert(contains(buf, n, "Transfer-Encoding: chunked") &&
         contains(buf, n, "6\r\nhello \r\n8\r\nchunked \r\n5\r\nworld\r\n0\r\n\r\n"));
  close(fd);
  printf("  loopback: chunked response framing incl. terminator: ok\n");

  /* SSE: events arrive; the client vanishing mid-stream is detected */
  fd = dial(port);
  WR(fd, "GET /sse HTTP/1.1\r\nHost: t\r\n\r\n");
  n = rd_some(fd, buf, sizeof buf, 400, 1500, &eof);
  assert(contains(buf, n, "text/event-stream") && contains(buf, n, "data: tick 0"));
  usleep(100000);
  n += rd_some(fd, buf + n, sizeof buf - n, sizeof buf, 100, &eof);
  assert(contains(buf, n, "data: tick 5") && "events keep arriving");
  assert(atomic_load(&g_sse_closed) == 0);
  close(fd);
  assert(wait_for(&g_sse_closed, 1, 3000) && "server noticed the SSE client leave (HS_EV_CLOSE)");
  int sent_at_close = atomic_load(&g_sse_sent);
  usleep(150000);
  assert(atomic_load(&g_sse_sent) <= sent_at_close + 2 && "and stopped writing to it");
  printf("  loopback: SSE events flow, client disconnect mid-stream detected and the stream stops: ok\n");
  atomic_store(&g_sse_id, 0);

  /* cross-thread wake: live connection gets the deferred reply */
  fd = dial(port);
  atomic_store(&g_slow_id, 0);
  WR(fd, "GET /slow HTTP/1.1\r\nHost: t\r\n\r\n");
  for (int i = 0; i < 400 && !atomic_load(&g_slow_id); i++) usleep(5000);
  unsigned long id = atomic_load(&g_slow_id);
  assert(id);
  n = rd_some(fd, buf, sizeof buf, 1, 150, &eof);
  assert(n == 0 && "no reply until the worker finishes");
  int hits0 = atomic_load(&g_wake_hits);
  assert(hs_wakeup(g_mgr, id, "payload", 7) == 1);
  n = rd_some(fd, buf, sizeof buf, 1, 2000, &eof);
  n += rd_some(fd, buf + n, sizeof buf - n, 20, 100, &eof);
  assert(contains(buf, n, "woken:payload") && atomic_load(&g_wake_hits) == hits0 + 1);
  close(fd);
  printf("  loopback: hs_wakeup() from another thread delivers the deferred reply: ok\n");

  /* a wake for a connection that is gone is dropped, and harms nothing */
  fd = dial(port);
  atomic_store(&g_slow_id, 0);
  WR(fd, "GET /slow HTTP/1.1\r\nHost: t\r\n\r\n");
  for (int i = 0; i < 400 && !atomic_load(&g_slow_id); i++) usleep(5000);
  id = atomic_load(&g_slow_id);
  assert(id);
  close(fd);
  for (int i = 0; i < 400 && atomic_load(&g_closed_id) != id; i++) usleep(5000);
  assert(atomic_load(&g_closed_id) == id && "the loop saw the connection close");
  hits0 = atomic_load(&g_wake_hits);
  assert(hs_wakeup(g_mgr, id, "late", 4) == 1 && "queued: the worker cannot know");
  usleep(150000);
  assert(atomic_load(&g_wake_hits) == hits0 && "never delivered");
  fd = dial(port);                                   /* the loop is fine */
  WR(fd, "GET /ok HTTP/1.1\r\nHost: t\r\nConnection: close\r\n\r\n");
  n = rd_some(fd, buf, sizeof buf, 1, 2000, &eof);
  assert(contains(buf, n, "200 OK"));
  close(fd);
  /* ids are never reused: a wake aimed at an unknown id is also dropped */
  assert(hs_wakeup(g_mgr, 999999UL, "x", 1) == 1);
  usleep(50000);
  assert(atomic_load(&g_wake_hits) == hits0);
  printf("  loopback: hs_wakeup() for a closed / unknown connection id is dropped: ok\n");

  /* many wakers at once (TSan: the queue is the only shared state) */
  { enum { N = 8 };
    int fds[N]; unsigned long ids[N];
    for (int i = 0; i < N; i++) {
      fds[i] = dial(port);
      atomic_store(&g_slow_id, 0);
      WR(fds[i], "GET /slow HTTP/1.1\r\nHost: t\r\n\r\n");
      for (int k = 0; k < 400 && !atomic_load(&g_slow_id); k++) usleep(5000);
      ids[i] = atomic_load(&g_slow_id);
      assert(ids[i]);
    }
    struct warg { unsigned long id; } wa[N];
    pthread_t th[N];
    extern void *wake_thread(void *);
    for (int i = 0; i < N; i++) { wa[i].id = ids[i]; pthread_create(&th[i], NULL, wake_thread, &wa[i]); }
    for (int i = 0; i < N; i++) pthread_join(th[i], NULL);
    for (int i = 0; i < N; i++) {
      n = rd_some(fds[i], buf, sizeof buf, 1, 2000, &eof);
      n += rd_some(fds[i], buf + n, sizeof buf - n, 20, 100, &eof);
      assert(contains(buf, n, "woken:t") && "each waker's reply reached its own connection");
      close(fds[i]);
    } }
  printf("  loopback: eight threads wake eight connections concurrently, each reply to its own: ok\n");

  /* slow-client back-pressure: 32 MiB queued, a client that does not read */
  fd = dial(port);
  atomic_store(&g_big_unsent, -1);
  WR(fd, "GET /big HTTP/1.1\r\nHost: t\r\n\r\n");
  long held = 0;
  for (int i = 0; i < 1000 && held <= 1024 * 1024; i++) {     /* TSan builds 32 MiB slowly */
    usleep(10000);
    held = atomic_load(&g_big_unsent);
  }
  assert(held > 1024 * 1024 && "the unread reply is still queued in the server");
  /* the loop is not stuck behind it */
  int fd2 = dial(port);
  WR(fd2, "GET /quick?a=1 HTTP/1.1\r\nHost: t\r\nConnection: close\r\n\r\n");
  n = rd_some(fd2, buf, sizeof buf, 1, 1000, &eof);
  assert(contains(buf, n, "200 OK") && "other clients are served while one is stalled");
  close(fd2);
  /* now read it all */
  size_t total = 0, hdr_end = 0;
  char *rb = malloc(64 * 1024);
  assert(rb);
  unsigned long ok_bytes = 0;
  int bad = 0;
  for (int i = 0; i < 4000 && total < BIG_BYTES + 256; i++) {
    n = rd_some(fd, rb, 64 * 1024, 64 * 1024, 200, &eof);
    if (!n) { if (eof) break; continue; }
    size_t off = 0;
    if (!hdr_end) {
      char *he = strstr(rb, "\r\n\r\n");
      assert(he);
      off = (size_t) (he - rb) + 4;
      hdr_end = 1;
    }
    for (size_t k = off; k < n; k++) {
      if (rb[k] != (char) ('a' + ((ok_bytes) % 23))) bad++;
      ok_bytes++;
    }
    total += n;
  }
  free(rb);
  assert(ok_bytes == BIG_BYTES && bad == 0 && "every byte of the 32 MiB arrived, in order");
  for (int i = 0; i < 100 && atomic_load(&g_big_unsent) != 0; i++) usleep(10000);
  assert(atomic_load(&g_big_unsent) == 0 && "and the outbound buffer drained to empty");
  close(fd);
  atomic_store(&g_big_id, 0);
  printf("  loopback: 32 MiB reply to a client that stalls then reads: queued, others served, all bytes in order, buffer drains: ok\n");

  /* slow-loris: half a request, then silence */
  int lor = dial(port);
  WR(lor, "GET /api/x HTTP/1.1\r\nHost: t\r\nX-Sl");
  int busy = dial(port);
  double t0 = 0;
  (void) t0;
  WR(busy, "GET /busy?a=1 HTTP/1.1\r\nHost: t\r\nConnection: close\r\n\r\n");
  n = rd_some(busy, buf, sizeof buf, 1, 1000, &eof);
  assert(contains(buf, n, "200 OK") && "the loop answers others while a half-sent request waits");
  close(busy);
  n = rd_some(lor, buf, sizeof buf, 1, 4000, &eof);
  n += rd_some(lor, buf + n, sizeof buf - n, 20, 200, &eof);
  assert(contains(buf, n, "HTTP/1.1 408 Request Timeout") && contains(buf, n, "request_timeout"));
  n = rd_some(lor, buf, sizeof buf, 1, 1000, &eof);
  assert(eof && "and then the connection is closed");
  close(lor);
  printf("  loopback: half-sent request gets 408 and is closed; the loop kept answering meanwhile: ok\n");

  /* slow body: a byte every 300 ms never trips read_ms (500), but the total
   * body deadline (1200 ms) does: 408, closed. */
  {
    int dr = dial(port);
    WR(dr, "POST /upload HTTP/1.1\r\nHost: t\r\nContent-Length: 100\r\n\r\n");
    int got408 = 0;
    for (int i = 0; i < 20 && !got408; i++) {
      usleep(300000);
      if (send(dr, "x", 1, MSG_NOSIGNAL) != 1) break;
      n = rd_some(dr, buf, sizeof buf, 1, 1, &eof);
      if (n > 0 && contains(buf, n, "408")) got408 = 1;
    }
    if (!got408) {
      n = rd_some(dr, buf, sizeof buf, 1, 2000, &eof);
      got408 = n > 0 && contains(buf, n, "HTTP/1.1 408 Request Timeout");
    }
    assert(got408 && "a body dribbled under read_ms still hits the total body deadline");
    close(dr);
    printf("  loopback: slow body (a byte per 300 ms) gets 408 at the body deadline: ok\n");
  }

  /* a client that connects and says nothing is dropped after the idle time */
  /* ...and one that never sent a byte gets head_ms (900), not idle_ms (1500) */
  struct timespec ta, tb;
  clock_gettime(CLOCK_MONOTONIC, &ta);
  int idle = dial(port);
  n = rd_some(idle, buf, sizeof buf, 1, 4000, &eof);
  clock_gettime(CLOCK_MONOTONIC, &tb);
  long el = (tb.tv_sec - ta.tv_sec) * 1000 + (tb.tv_nsec - ta.tv_nsec) / 1000000;
  assert(n == 0 && eof && "a silent connection is closed");
  assert(el < 1450 && "a never-spoken connection is closed at head_ms, before idle_ms");
  close(idle);
  printf("  loopback: never-spoken connection closed at head_ms (%ld ms): ok\n", el);

  /* per-peer cap (loopback capped here only by the test switch): the third
   * connection from one address is closed at accept, others stay. */
  hs_mgr_peer_cap(g_mgr, 2, 1);
  int c1 = dial(port), c2 = dial(port);
  usleep(100000);
  int c3 = dial(port);
  n = rd_some(c3, buf, sizeof buf, 1, 1000, &eof);
  assert(n == 0 && eof && "over the per-peer cap: closed at accept");
  WR(c1, "GET /cap?a=1 HTTP/1.1\r\nHost: t\r\nConnection: close\r\n\r\n");
  n = rd_some(c1, buf, sizeof buf, 1, 1000, &eof);
  assert(contains(buf, n, "200 OK") && "connections under the cap are served");
  close(c1); close(c2); close(c3);
  hs_mgr_peer_cap(g_mgr, 64, 0);
  printf("  loopback: per-peer cap closes the connection over it: ok\n");
}

void *wake_thread(void *vp) {
  struct { unsigned long id; } *a = vp;
  assert(hs_wakeup(g_mgr, a->id, "t", 1) == 1);
  return NULL;
}

int main(void) {
  signal(SIGPIPE, SIG_IGN);
  printf("test_httpsrv\n");
  test_vectors();

  hs_mgr *dm = hs_mgr_new(detached_handler);
  assert(dm);
  hs_mgr_limits(dm, 8192, 0, 0, 0, 0);          /* an 8 KiB body ceiling */
  test_parse_and_reply(dm);
  test_rejections(dm);
  hs_mgr_free(dm);

  g_mgr = hs_mgr_new(srv_handler);
  assert(g_mgr);
  hs_mgr_limits(g_mgr, 1024 * 1024, 500, 900, 1500, 64);
  hs_mgr_body_deadline(g_mgr, 1200);
  int port = hs_listen(g_mgr, "http://127.0.0.1:0");
  assert(port > 0);
  pthread_t th;
  pthread_create(&th, NULL, srv_thread, NULL);
  test_sockets(port);
  atomic_store(&g_stop, 1);
  pthread_join(th, NULL);
  hs_mgr_free(g_mgr);
  assert(hs_wakeup(NULL, 1, "x", 1) == 0);
  printf("\nall passed\n");
  return 0;
}
