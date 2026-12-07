/* libFuzzer harness: core/httpsrv.c — the request path of the HTTP server.
 *
 * The bytes are fed to a socketless connection exactly as the event loop feeds
 * what it reads: whole, and again in small pieces split at a position the input
 * itself chooses, so the incremental head/body/chunk state machines are
 * exercised across read boundaries. The handler answers every request, as
 * httpd.c does, using the query/header/URL helpers on whatever was parsed; a
 * second pass pipelines the same bytes. Nothing here may crash, leak, read out
 * of bounds, or leave a connection owing a response it will never send. */
#include "../../core/httpsrv.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static void handler(hs_conn *c, int ev, void *ev_data) {
  if (ev == HS_EV_OVERSIZE) return;                 /* the layer answers 413 */
  if (ev != HS_EV_HTTP_MSG) return;
  hs_req *r = ev_data;
  char v[64], dec[256];
  (void) hs_get_var(&r->query, "a", v, sizeof v);
  (void) hs_get_var(&r->query, "q", v, sizeof v);
  (void) hs_get_header(r, "Content-Type");
  (void) hs_get_header(r, "X-Forwarded-For");
  (void) hs_url_decode(r->uri.buf, r->uri.len, dec, sizeof dec, 0);
  for (int i = 0; i < HS_MAX_HEADERS && r->headers[i].name.len; i++)
    (void) hs_strcasecmp(r->headers[i].name, hs_cstr("Cookie"));
  if (r->body.len % 7 == 3) { c->is_resp = 1; return; }         /* a deferred reply */
  hs_reply(c, 200, "Content-Type: application/json\r\n", "{\"n\":%zu,\"u\":%zu}",
           r->body.len, r->uri.len);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static hs_mgr *m;
  if (!m) {
    m = hs_mgr_new(handler);
    if (!m) abort();
    hs_mgr_limits(m, 64 * 1024, 0, 0, 0, 0);        /* a small body ceiling: reachable */
  }
  hs_conn *c = hs_conn_new_detached(m);
  if (!c) return 0;
  size_t step = size ? (size_t) (data[0] % 31) + 1 : 1;
  for (size_t off = 0; off < size; off += step) {
    size_t n = size - off < step ? size - off : step;
    hs_conn_feed(c, data + off, n);
    if (c->is_draining || c->is_closing) break;
    if (c->send.len > (1u << 20)) hs_buf_del(&c->send, 0, c->send.len);
  }
  hs_conn_free_detached(c);

  /* whole, twice over: pipelined */
  c = hs_conn_new_detached(m);
  if (!c) return 0;
  hs_conn_feed(c, data, size);
  hs_conn_feed(c, data, size);
  hs_conn_free_detached(c);

  /* the standalone helpers on raw bytes */
  char out[128];
  hs_str s = hs_nstr((const char *) data, size);
  (void) hs_get_var(&s, "k", out, sizeof out);
  (void) hs_url_decode((const char *) data, size, out, sizeof out, 1);
  (void) hs_url_encode((const char *) data, size, out, sizeof out);
  (void) hs_base64_encode(data, size < 64 ? size : 64, out, sizeof out);
  return 0;
}
