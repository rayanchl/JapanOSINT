/* core/httpsrv.c — see httpsrv.h. Written from RFC 9110 / 9112 and POSIX;
 * the request head is parsed by picohttpparser (third_party/, MIT). */
#include "httpsrv.h"
#include "../third_party/picohttpparser.h"
#include "../lib/joclock.h"

#include <stdatomic.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define HS_SEND_FLAGS MSG_NOSIGNAL
#else
#define HS_SEND_FLAGS 0          /* macOS: SO_NOSIGPIPE is set at accept */
#endif

enum { PH_HEAD = 0, PH_BODY = 1 };
enum { CS_SIZE = 0, CS_DATA, CS_DATA_END, CS_TRAILER, CS_DONE };

#define HS_READ_BUDGET   (256u * 1024u)   /* bytes read from one socket per pass */
#define HS_FLUSH_BUDGET  (4u * 1024u * 1024u)
#define HS_PIPELINE_HOLD (64u * 1024u)    /* stop reading while a reply is owed */
#define HS_CHUNK_LINE_MAX 4096u
#define HS_TRAILER_MAX    8192u
#define HS_MAX_LISTEN     4

typedef struct hs_wake {
  struct hs_wake *next;
  unsigned long id;
  size_t len;
  char data[];
} hs_wake;

struct hs_mgr {
  hs_handler handler;
  hs_conn **conns;
  size_t nconns, capconns;
  int lfd[HS_MAX_LISTEN];
  int nlisten;
  unsigned long next_id;
  /* limits */
  size_t max_body;
  long read_ms, head_ms, idle_ms, body_ms;
  int max_conns;
  /* Atomic: hs_mgr_peer_cap() may retune them while another thread polls
   * (test_httpsrv does); relaxed is enough, each is read on its own. */
  atomic_int max_per_peer;       /* open connections one non-loopback address may hold */
  atomic_int cap_loopback;       /* apply max_per_peer to loopback peers too */
  long long accept_pause_until;  /* EMFILE/ENFILE: listeners left out of poll until then */
  /* the wakeup queue: the only state another thread touches */
  pthread_mutex_t wmu;
  int wake_open;
  int wake_rd, wake_wr;
  hs_wake *whead, *wtail;
  /* poll scratch */
  struct pollfd *pf;
  size_t cappf;
};

/* ── small string helpers ───────────────────────────────────────────────── */

hs_str hs_cstr(const char *s) { hs_str r = { s, s ? strlen(s) : 0 }; return r; }
hs_str hs_nstr(const char *p, size_t n) { hs_str r = { p, n }; return r; }

int hs_strcmp(hs_str a, hs_str b) {
  size_t n = a.len < b.len ? a.len : b.len;
  int r = n ? memcmp(a.buf, b.buf, n) : 0;
  if (r) return r;
  return a.len < b.len ? -1 : a.len > b.len ? 1 : 0;
}

static int lower(int ch) { return (ch >= 'A' && ch <= 'Z') ? ch + 32 : ch; }

int hs_strcasecmp(hs_str a, hs_str b) {
  size_t n = a.len < b.len ? a.len : b.len;
  for (size_t i = 0; i < n; i++) {
    int d = lower((unsigned char) a.buf[i]) - lower((unsigned char) b.buf[i]);
    if (d) return d;
  }
  return a.len < b.len ? -1 : a.len > b.len ? 1 : 0;
}

char *hs_str_dup(hs_str s) {
  char *o = malloc(s.len + 1);
  if (!o) return NULL;
  if (s.len) memcpy(o, s.buf, s.len);
  o[s.len] = 0;
  return o;
}

static int ci_is(const char *p, size_t n, const char *lit) {
  size_t m = strlen(lit);
  if (n != m) return 0;
  for (size_t i = 0; i < n; i++)
    if (lower((unsigned char) p[i]) != lower((unsigned char) lit[i])) return 0;
  return 1;
}

static hs_str trim_ows(hs_str s) {
  while (s.len && (s.buf[0] == ' ' || s.buf[0] == '\t')) { s.buf++; s.len--; }
  while (s.len && (s.buf[s.len - 1] == ' ' || s.buf[s.len - 1] == '\t')) s.len--;
  return s;
}

uint64_t hs_millis(void) { return (uint64_t) jo_mono_ms(); }

/* ── buffers ────────────────────────────────────────────────────────────── */

/* Make room for `extra` more bytes at the tail. */
static int buf_reserve(hs_buf *b, size_t extra) {
  if (extra > (size_t) -1 - b->len) return 0;
  size_t need = b->len + extra;
  if (need <= b->size) return 1;
  size_t head = b->base ? (size_t) (b->buf - b->base) : 0;   /* consumed slack in front */
  size_t total = head + b->size;
  /* Slide down only when the slack is worth at least half the live bytes, so
   * a buffer that is being nibbled at the front and fed at the back does not
   * memmove its whole content on every append. */
  if (head && need <= total && head >= b->len / 2) {
    memmove(b->base, b->buf, b->len);
    b->buf = b->base;
    b->size = total;
    return 1;
  }
  size_t cap = total ? total : 512;
  while (cap < need) {
    if (cap > ((size_t) -1) / 2) return 0;
    cap *= 2;
  }
  if (head) {                                       /* compact, then grow */
    memmove(b->base, b->buf, b->len);
    b->buf = b->base;
  }
  unsigned char *nb = realloc(b->base, cap);
  if (!nb) return 0;
  b->base = b->buf = nb;
  b->size = cap;
  return 1;
}

int hs_buf_add(hs_buf *b, const void *p, size_t n) {
  if (!n) return 1;
  if (!buf_reserve(b, n)) return 0;
  memcpy(b->buf + b->len, p, n);
  b->len += n;
  return 1;
}

void hs_buf_del(hs_buf *b, size_t ofs, size_t n) {
  if (ofs >= b->len) return;
  if (n > b->len - ofs) n = b->len - ofs;
  if (!n) return;
  if (ofs == 0) {
    b->buf += n;
    b->len -= n;
    b->size -= n;
    if (b->len == 0) { b->size += (size_t) (b->buf - b->base); b->buf = b->base; }
  } else {
    memmove(b->buf + ofs, b->buf + ofs + n, b->len - ofs - n);
    b->len -= n;
  }
}

void hs_buf_free(hs_buf *b) {
  free(b->base);
  memset(b, 0, sizeof *b);
}

/* ── request helpers ────────────────────────────────────────────────────── */

hs_str *hs_get_header(hs_req *r, const char *name) {
  size_t nl = strlen(name);
  for (int i = 0; i < HS_MAX_HEADERS && r->headers[i].name.len; i++)
    if (r->headers[i].name.len == nl && ci_is(r->headers[i].name.buf, nl, name))
      return &r->headers[i].value;
  return NULL;
}

static int hexval(int ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

int hs_url_decode(const char *src, size_t n, char *dst, size_t dn, int is_form) {
  if (!dst || !dn) return -1;
  size_t j = 0;
  for (size_t i = 0; i < n; i++) {
    if (j + 1 >= dn) { dst[j] = 0; return -1; }
    unsigned char ch = (unsigned char) src[i];
    if (ch == '%') {
      int h = -1, l = -1;
      if (i + 2 < n) {
        h = hexval((unsigned char) src[i + 1]);
        l = hexval((unsigned char) src[i + 2]);
      }
      if (h < 0 || l < 0) { dst[j] = 0; return -1; }
      dst[j++] = (char) (h * 16 + l);
      i += 2;
    } else if (ch == '+' && is_form) {
      dst[j++] = ' ';
    } else {
      dst[j++] = (char) ch;
    }
  }
  dst[j] = 0;
  return (int) j;
}

size_t hs_url_encode(const char *src, size_t n, char *dst, size_t dn) {
  static const char hx[] = "0123456789abcdef";   /* lower case, as callers and tests expect */
  size_t j = 0;
  if (!dst || !dn) return 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char ch = (unsigned char) src[i];
    int plain = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                (ch >= '0' && ch <= '9') || ch == '-' || ch == '.' ||
                ch == '_' || ch == '~';
    size_t w = plain ? 1 : 3;
    if (j + w + 1 > dn) { dst[0] = 0; return 0; }
    if (plain) dst[j++] = (char) ch;
    else { dst[j++] = '%'; dst[j++] = hx[ch >> 4]; dst[j++] = hx[ch & 15]; }
  }
  dst[j] = 0;
  return j;
}

int hs_get_var(const hs_str *qs, const char *name, char *dst, size_t dn) {
  if (!dst || !dn) return -2;
  dst[0] = 0;
  if (!name || !qs) return -1;
  if (!qs->buf || !qs->len) return -4;
  size_t nl = strlen(name);
  const char *p = qs->buf, *end = qs->buf + qs->len;
  while (p < end) {
    const char *amp = memchr(p, '&', (size_t) (end - p));
    const char *pe = amp ? amp : end;
    const char *eq = memchr(p, '=', (size_t) (pe - p));
    size_t kl = (size_t) ((eq ? eq : pe) - p);
    if (kl == nl && memcmp(p, name, nl) == 0) {
      if (!eq) return 0;
      int r = hs_url_decode(eq + 1, (size_t) (pe - eq - 1), dst, dn, 1);
      return r < 0 ? -3 : r;
    }
    p = pe + 1;
  }
  return -4;
}

size_t hs_base64_encode(const unsigned char *p, size_t n, char *dst, size_t dn) {
  static const char tb[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t need = 4 * ((n + 2) / 3) + 1;
  if (!dst || dn < need) return 0;
  size_t j = 0, i = 0;
  for (; i + 2 < n; i += 3) {
    unsigned v = ((unsigned) p[i] << 16) | ((unsigned) p[i + 1] << 8) | p[i + 2];
    dst[j++] = tb[v >> 18]; dst[j++] = tb[(v >> 12) & 63];
    dst[j++] = tb[(v >> 6) & 63]; dst[j++] = tb[v & 63];
  }
  if (i + 1 == n) {
    unsigned v = (unsigned) p[i] << 16;
    dst[j++] = tb[v >> 18]; dst[j++] = tb[(v >> 12) & 63];
    dst[j++] = '='; dst[j++] = '=';
  } else if (i + 2 == n) {
    unsigned v = ((unsigned) p[i] << 16) | ((unsigned) p[i + 1] << 8);
    dst[j++] = tb[v >> 18]; dst[j++] = tb[(v >> 12) & 63];
    dst[j++] = tb[(v >> 6) & 63]; dst[j++] = '=';
  }
  dst[j] = 0;
  return j;
}

const char *hs_status_str(int s) {
  switch (s) {
    case 100: return "Continue";
    case 101: return "Switching Protocols";
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 206: return "Partial Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 303: return "See Other";
    case 304: return "Not Modified";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 410: return "Gone";
    case 411: return "Length Required";
    case 413: return "Content Too Large";
    case 414: return "URI Too Long";
    case 415: return "Unsupported Media Type";
    case 422: return "Unprocessable Content";
    case 423: return "Locked";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 499: return "Client Closed Request";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    default: break;
  }
  if (s >= 100 && s < 200) return "Informational";
  if (s >= 200 && s < 300) return "OK";
  if (s >= 300 && s < 400) return "Redirect";
  if (s >= 400 && s < 500) return "Client Error";
  return "Server Error";
}

/* ── writing ────────────────────────────────────────────────────────────── */

int hs_send(hs_conn *c, const void *p, size_t n) { return hs_buf_add(&c->send, p, n); }

static int vappend(hs_conn *c, const char *fmt, va_list ap) {
  va_list ap2;
  va_copy(ap2, ap);
  int n = vsnprintf(NULL, 0, fmt, ap2);
  va_end(ap2);
  if (n < 0) return 0;
  if (!buf_reserve(&c->send, (size_t) n + 1)) return 0;
  vsnprintf((char *) c->send.buf + c->send.len, (size_t) n + 1, fmt, ap);
  c->send.len += (size_t) n;
  return 1;
}

int hs_printf(hs_conn *c, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int ok = vappend(c, fmt, ap);
  va_end(ap);
  return ok;
}

const char *hs_nosniff(const char *headers) {
  return headers && strstr(headers, "X-Content-Type-Options:")
           ? "" : "X-Content-Type-Options: nosniff\r\n";
}

void hs_reply(hs_conn *c, int status, const char *headers, const char *fmt, ...) {
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  int bl = vsnprintf(NULL, 0, fmt, ap2);
  va_end(ap2);
  if (bl < 0) bl = 0;
  size_t keep = c->send.len;
  if (!hs_printf(c, "HTTP/1.1 %d %s\r\n%s%sContent-Length: %d\r\n%s\r\n", status,
                 hs_status_str(status), headers ? headers : "",
                 hs_nosniff(headers), bl,
                 c->close_after ? "Connection: close\r\n" : "") ||
      (!c->req_head && !buf_reserve(&c->send, (size_t) bl + 1))) {
    c->send.len = keep;                       /* never leave half a response */
    va_end(ap);
    c->is_resp = 0;
    c->is_closing = 1;
    return;
  }
  if (!c->req_head) {
    vsnprintf((char *) c->send.buf + c->send.len, (size_t) bl + 1, fmt, ap);
    c->send.len += (size_t) bl;
  }
  va_end(ap);
  c->is_resp = 0;
}

int hs_write_chunk(hs_conn *c, const void *p, size_t n) {
  if (n == 0) {
    int ok = hs_send(c, "0\r\n\r\n", 5);
    c->is_resp = 0;
    return ok;
  }
  char hd[24];
  int hl = snprintf(hd, sizeof hd, "%zx\r\n", n);
  size_t keep = c->send.len;
  if (!hs_send(c, hd, (size_t) hl) || !hs_send(c, p, n) || !hs_send(c, "\r\n", 2)) {
    c->send.len = keep;
    return 0;
  }
  return 1;
}

void hs_peer_str(const hs_conn *c, char *out, size_t n) {
  if (!n) return;
  out[0] = 0;
  if (c->rem.family == 4) {
    snprintf(out, n, "%u.%u.%u.%u", c->rem.ip[0], c->rem.ip[1], c->rem.ip[2], c->rem.ip[3]);
  } else if (c->rem.family == 6) {
    static const unsigned char v4map[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
    if (memcmp(c->rem.ip, v4map, 12) == 0)
      snprintf(out, n, "%u.%u.%u.%u", c->rem.ip[12], c->rem.ip[13], c->rem.ip[14], c->rem.ip[15]);
    else if (!inet_ntop(AF_INET6, c->rem.ip, out, (socklen_t) n))
      out[0] = 0;
  }
}

/* ── the connection state machine ───────────────────────────────────────── */

static void conn_fail(hs_conn *c, int status, const char *code) {
  c->close_after = 1;
  c->req_head = 0;
  hs_reply(c, status, "Content-Type: application/json\r\n",
           "{\"error\":\"%s\"}", code);
  c->is_draining = 1;
  hs_buf_del(&c->recv, 0, c->recv.len);
}

static const char *find_blank_line(const char *p, size_t n) {
  for (size_t i = 0; i + 4 <= n; i++)
    if (p[i] == '\r' && p[i + 1] == '\n' && p[i + 2] == '\r' && p[i + 3] == '\n') return p + i;
  return NULL;
}

static int count_nl(const char *p, size_t n) {
  int k = 0;
  for (size_t i = 0; i < n; i++) if (p[i] == '\n') k++;
  return k;
}

/* Does a Connection header's token list contain `tok`? */
static int has_token(hs_str v, const char *tok) {
  size_t tl = strlen(tok);
  const char *p = v.buf, *end = v.buf + v.len;
  while (p < end) {
    const char *comma = memchr(p, ',', (size_t) (end - p));
    const char *te = comma ? comma : end;
    hs_str t = trim_ows(hs_nstr(p, (size_t) (te - p)));
    if (ci_is(t.buf, t.len, tok) && t.len == tl) return 1;
    p = te + 1;
  }
  return 0;
}

/* Decide how the body is framed. 0 ok, else the HTTP status to refuse with
 * (and *why). Also sets close_after. */
static int frame_head(hs_conn *c, const struct phr_header *ph, size_t nh, int minor,
                      unsigned long long *declared, const char **why) {
  int have_cl = 0, have_te = 0, keepalive = 0, close_tok = 0;
  unsigned long long cl = 0;
  c->chunked = 0;
  c->sent_100 = 0;
  int expect100 = 0;
  for (size_t i = 0; i < nh; i++) {
    const char *n = ph[i].name;
    size_t nl = ph[i].name_len;
    if (!n) { *why = "folded_header"; return 400; }     /* obs-fold continuation */
    hs_str v = trim_ows(hs_nstr(ph[i].value, ph[i].value_len));
    if (ci_is(n, nl, "content-length")) {
      unsigned long long val = 0;
      if (!v.len) { *why = "bad_content_length"; return 400; }
      for (size_t k = 0; k < v.len; k++) {
        if (v.buf[k] < '0' || v.buf[k] > '9') { *why = "bad_content_length"; return 400; }
        if (k < 18) val = val * 10 + (unsigned) (v.buf[k] - '0');
        else val = 1ULL << 62;                           /* absurd: refuse as oversize */
      }
      if (have_cl && val != cl) { *why = "conflicting_content_length"; return 400; }
      have_cl = 1; cl = val;
    } else if (ci_is(n, nl, "transfer-encoding")) {
      if (have_te) { *why = "bad_transfer_encoding"; return 400; }
      have_te = 1;
      if (!ci_is(v.buf, v.len, "chunked")) { *why = "unsupported_transfer_encoding"; return 501; }
      c->chunked = 1;
    } else if (ci_is(n, nl, "connection")) {
      if (has_token(v, "close")) close_tok = 1;
      if (has_token(v, "keep-alive")) keepalive = 1;
    } else if (ci_is(n, nl, "expect")) {
      if (ci_is(v.buf, v.len, "100-continue")) expect100 = 1;
    }
  }
  /* A request that names both framings is the classic smuggling shape. */
  if (have_te && have_cl) { *why = "ambiguous_framing"; return 400; }
  if (have_te && minor == 0) { *why = "bad_transfer_encoding"; return 400; }
  c->close_after = minor == 0 ? !keepalive : close_tok;
  *declared = have_cl ? cl : 0;
  c->content_len = 0;
  if (expect100 && (have_cl ? cl > 0 : have_te)) c->sent_100 = -1;   /* owed */
  return 0;
}

/* Build the handler's view of the head at the front of recv. */
static int build_req(hs_conn *c, hs_req *rq) {
  const char *meth, *path;
  size_t ml, pl, nh = HS_MAX_HEADERS - 1;
  int minor;
  struct phr_header ph[HS_MAX_HEADERS];
  int r = phr_parse_request((const char *) c->recv.buf, c->head_len, &meth, &ml,
                            &path, &pl, &minor, ph, &nh, 0);
  if (r < 0 || (size_t) r != c->head_len) return 0;
  memset(rq, 0, sizeof *rq);
  rq->method = hs_nstr(meth, ml);
  const char *q = memchr(path, '?', pl);
  rq->uri = hs_nstr(path, q ? (size_t) (q - path) : pl);
  rq->query = q ? hs_nstr(q + 1, pl - (size_t) (q - path) - 1) : hs_nstr(path + pl, 0);
  rq->proto = hs_cstr(minor ? "HTTP/1.1" : "HTTP/1.0");
  for (size_t i = 0; i < nh; i++) {
    rq->headers[i].name = hs_nstr(ph[i].name, ph[i].name_len);
    rq->headers[i].value = trim_ows(hs_nstr(ph[i].value, ph[i].value_len));
  }
  return 1;
}

static void conn_oversize(hs_conn *c, size_t got) {
  hs_req rq;
  if (build_req(c, &rq)) {
    rq.body = hs_nstr(NULL, got);
    if (c->mgr->handler) c->mgr->handler(c, HS_EV_OVERSIZE, &rq);
  }
  if (!c->is_draining && !c->is_closing) {
    c->close_after = 1;
    c->req_head = 0;
    hs_reply(c, 413, "Content-Type: application/json\r\n",
             "{\"error\":\"payload_too_large\",\"limit_bytes\":%lu}",
             (unsigned long) c->mgr->max_body);
    c->is_draining = 1;
  }
  hs_buf_del(&c->recv, 0, c->recv.len);
  hs_buf_free(&c->body);
}

/* Advance the chunked decoder over what has arrived. 1 done, 0 need more,
 * -1 malformed, -2 too large. Decoded bytes accumulate in c->body; recv keeps
 * the raw bytes (the head must stay at its front) up to a bound. */
static int chunk_decode(hs_conn *c) {
  size_t max = c->mgr->max_body;
  for (;;) {
    const unsigned char *b = c->recv.buf;
    size_t avail = c->recv.len - c->cpos;
    if (c->chunk_state == CS_DONE) return 1;
    if (c->cpos - c->head_len > 2 * max + HS_MAX_HEAD) return -2;
    if (c->chunk_state == CS_SIZE || c->chunk_state == CS_TRAILER) {
      const unsigned char *s = b + c->cpos;
      const unsigned char *nl = memchr(s, '\n', avail);
      size_t lim = c->chunk_state == CS_SIZE ? HS_CHUNK_LINE_MAX : HS_TRAILER_MAX;
      if (!nl) return avail > lim ? -1 : 0;
      size_t ll = (size_t) (nl - s) + 1;
      if (ll > lim || ll < 2 || s[ll - 2] != '\r') return -1;
      if (c->chunk_state == CS_TRAILER) {
        c->cpos += ll;
        if (ll == 2) { c->chunk_state = CS_DONE; return 1; }
        continue;                                  /* a trailer field: ignored */
      }
      size_t v = 0, nd = 0;
      while (nd < ll - 2 && hexval(s[nd]) >= 0) {
        if (nd >= 15) return -1;
        v = v * 16 + (size_t) hexval(s[nd]);
        nd++;
      }
      if (!nd) return -1;
      if (nd < ll - 2 && s[nd] != ';' && s[nd] != ' ' && s[nd] != '\t') return -1;
      c->cpos += ll;
      if (v > max || c->body.len + v > max) return -2;
      if (v == 0) { c->chunk_state = CS_TRAILER; continue; }
      c->chunk_left = v;
      c->chunk_state = CS_DATA;
      continue;
    }
    if (c->chunk_state == CS_DATA) {
      if (!avail) return 0;
      size_t take = avail < c->chunk_left ? avail : c->chunk_left;
      if (!hs_buf_add(&c->body, b + c->cpos, take)) return -2;
      c->cpos += take;
      c->chunk_left -= take;
      if (!c->chunk_left) c->chunk_state = CS_DATA_END;
      continue;
    }
    /* CS_DATA_END: the CRLF after the data */
    if (avail < 2) return 0;
    if (b[c->cpos] != '\r' || b[c->cpos + 1] != '\n') return -1;
    c->cpos += 2;
    c->chunk_state = CS_SIZE;
  }
}

static void conn_reset_req(hs_conn *c) {
  c->phase = PH_HEAD;
  c->head_len = c->content_len = c->scan_len = c->cpos = c->chunk_left = 0;
  c->chunked = 0;
  c->chunk_state = CS_SIZE;
  c->sent_100 = 0;
  if (c->body.size > (1u << 20)) hs_buf_free(&c->body);
  else hs_buf_del(&c->body, 0, c->body.len);
}

/* Try to dispatch one request from recv. 1: one was delivered. */
static int conn_step(hs_conn *c) {
  hs_mgr *m = c->mgr;
  if (c->phase == PH_HEAD) {
    if (!c->recv.len) return 0;
    const char *meth, *path;
    size_t ml, pl, nh = HS_MAX_HEADERS - 1;
    int minor;
    struct phr_header ph[HS_MAX_HEADERS];
    int r = phr_parse_request((const char *) c->recv.buf, c->recv.len, &meth, &ml,
                              &path, &pl, &minor, ph, &nh, c->scan_len);
    if (r == -2) {
      c->scan_len = c->recv.len;
      if (c->recv.len >= HS_MAX_HEAD) { conn_fail(c, 431, "request_header_fields_too_large"); }
      return 0;
    }
    if (r < 0) {
      /* pico gives one error for "bad syntax" and "more headers than I have
       * room for"; telling them apart is worth the status code. */
      size_t scan = c->recv.len < HS_MAX_HEAD ? c->recv.len : HS_MAX_HEAD;
      const char *end = find_blank_line((const char *) c->recv.buf, scan);
      if (end && count_nl((const char *) c->recv.buf, (size_t) (end - (const char *) c->recv.buf)) > HS_MAX_HEADERS)
        conn_fail(c, 431, "too_many_headers");
      else
        conn_fail(c, 400, "bad_request");
      return 0;
    }
    if ((size_t) r > HS_MAX_HEAD) { conn_fail(c, 431, "request_header_fields_too_large"); return 0; }
    unsigned long long declared = 0;
    const char *why = NULL;
    int bad = frame_head(c, ph, nh, minor, &declared, &why);
    if (bad) { conn_fail(c, bad, why); return 0; }
    c->head_len = (size_t) r;
    c->req_head = ml == 4 && memcmp(meth, "HEAD", 4) == 0;
    c->phase = PH_BODY;
    c->body_start = (long long) hs_millis();
    if (!c->chunked) {
      if (declared > (unsigned long long) m->max_body) {
        conn_oversize(c, declared > (unsigned long long) ((size_t) -1 >> 1)
                           ? (size_t) -1 >> 1 : (size_t) declared);
        return 0;
      }
      c->content_len = (size_t) declared;
    } else {
      c->cpos = c->head_len;
      c->chunk_state = CS_SIZE;
    }
  }
  /* PH_BODY */
  if (!c->chunked) {
    size_t total = c->head_len + c->content_len;
    if (c->recv.len < total) {
      if (c->sent_100 == -1) { hs_send(c, "HTTP/1.1 100 Continue\r\n\r\n", 25); c->sent_100 = 1; }
      return 0;
    }
  } else {
    int d = chunk_decode(c);
    if (d == -2) { conn_oversize(c, c->body.len + 1); return 0; }
    if (d < 0) { conn_fail(c, 400, "bad_chunked_body"); return 0; }
    if (d == 0) {
      if (c->sent_100 == -1) { hs_send(c, "HTTP/1.1 100 Continue\r\n\r\n", 25); c->sent_100 = 1; }
      return 0;
    }
  }
  hs_req rq;
  if (!build_req(c, &rq)) { conn_fail(c, 400, "bad_request"); return 0; }
  size_t consumed;
  if (c->chunked) {
    rq.body = hs_nstr((const char *) c->body.buf, c->body.len);
    consumed = c->cpos;
  } else {
    rq.body = hs_nstr((const char *) c->recv.buf + c->head_len, c->content_len);
    consumed = c->head_len + c->content_len;
  }
  c->in_req = 1;
  c->is_resp = 1;
  if (m->handler) m->handler(c, HS_EV_HTTP_MSG, &rq);
  hs_buf_del(&c->recv, 0, consumed);
  return 1;
}

/* Called after anything that may have moved a connection along: a read, a
 * handler callback, a wakeup. Finishes a completed response, then delivers
 * every complete request that is waiting. */
static void conn_settle(hs_conn *c) {
  for (;;) {
    if (c->is_closing || c->dead) return;
    if (c->in_req && !c->is_resp) {
      c->in_req = 0;
      conn_reset_req(c);
      c->req_start = (long long) hs_millis();
      if (c->close_after) c->is_draining = 1;
    }
    if (c->is_draining) { hs_buf_del(&c->recv, 0, c->recv.len); return; }
    if (c->in_req) return;
    if (!conn_step(c)) return;
  }
}

/* ── detached connections (tests, fuzzing) ──────────────────────────────── */

hs_conn *hs_conn_new_detached(hs_mgr *m) {
  hs_conn *c = calloc(1, sizeof *c);
  if (!c) return NULL;
  c->mgr = m;
  c->fd = -1;
  c->id = ++m->next_id;
  c->chunk_state = CS_SIZE;
  c->req_start = c->last_rx = c->last_io = (long long) hs_millis();
  return c;
}

void hs_conn_free_detached(hs_conn *c) {
  if (!c) return;
  hs_buf_free(&c->send);
  hs_buf_free(&c->recv);
  hs_buf_free(&c->body);
  free(c);
}

static void conn_ingest(hs_conn *c, const void *p, size_t n) {
  long long now = (long long) hs_millis();
  if (c->is_draining) { c->last_rx = now; return; }
  if (c->phase == PH_HEAD && !c->in_req && c->recv.len == 0) c->req_start = now;
  c->last_rx = now;
  if (!hs_buf_add(&c->recv, p, n)) { c->is_closing = 1; return; }
  conn_settle(c);
}

void hs_conn_feed(hs_conn *c, const void *p, size_t n) { conn_ingest(c, p, n); }

/* ── manager ────────────────────────────────────────────────────────────── */

static void set_nonblock(int fd) {
  int fl = fcntl(fd, F_GETFL, 0);
  if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
  int fdfl = fcntl(fd, F_GETFD, 0);
  if (fdfl >= 0) fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC);
}

hs_mgr *hs_mgr_new(hs_handler handler) {
  hs_mgr *m = calloc(1, sizeof *m);
  if (!m) return NULL;
  m->handler = handler;
  m->max_body = 2u * 1024u * 1024u + 512u * 1024u;
  m->read_ms = 15000;
  m->head_ms = 30000;
  m->idle_ms = 120000;
  m->body_ms = 120000;
  m->max_conns = 1024;
  atomic_init(&m->max_per_peer, 64);
  for (int i = 0; i < HS_MAX_LISTEN; i++) m->lfd[i] = -1;
  int pp[2];
  if (pipe(pp) != 0) { free(m); return NULL; }
  set_nonblock(pp[0]);
  set_nonblock(pp[1]);
  m->wake_rd = pp[0];
  m->wake_wr = pp[1];
  pthread_mutex_init(&m->wmu, NULL);
  m->wake_open = 1;
  return m;
}

void hs_mgr_limits(hs_mgr *m, size_t max_body, long read_ms, long head_ms,
                   long idle_ms, int max_conns) {
  if (max_body) m->max_body = max_body;
  if (read_ms > 0) m->read_ms = read_ms;
  if (head_ms > 0) m->head_ms = head_ms;
  if (idle_ms > 0) m->idle_ms = idle_ms;
  if (max_conns > 0) m->max_conns = max_conns;
}

void hs_mgr_body_deadline(hs_mgr *m, long body_ms) {
  if (m && body_ms > 0) m->body_ms = body_ms;
}

void hs_mgr_peer_cap(hs_mgr *m, int max_per_peer, int cap_loopback) {
  if (!m) return;
  if (max_per_peer >= 0) atomic_store_explicit(&m->max_per_peer, max_per_peer, memory_order_relaxed);
  atomic_store_explicit(&m->cap_loopback, cap_loopback ? 1 : 0, memory_order_relaxed);
}

/* Loopback is the reverse proxy every deployment sits behind (docs/deploy/
 * reverse-proxy.md): all its connections share one address, and the proxy
 * enforces its own per-client limits, so loopback is not capped here. */
static int addr_is_loopback(const hs_addr *a) {
  if (a->family == 4) return a->ip[0] == 127;
  if (a->family == 6) {
    static const unsigned char lo6[16] = { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1 };
    static const unsigned char v4m[12] = { 0,0,0,0,0,0,0,0,0,0,0xff,0xff };
    if (!memcmp(a->ip, lo6, 16)) return 1;
    if (!memcmp(a->ip, v4m, 12) && a->ip[12] == 127) return 1;
  }
  return 0;
}

static int addr_eq(const hs_addr *a, const hs_addr *b) {
  return a->family == b->family &&
         !memcmp(a->ip, b->ip, a->family == 4 ? 4 : 16);
}

int hs_listen(hs_mgr *m, const char *url) {
  if (m->nlisten >= HS_MAX_LISTEN || !url) return -1;
  char host[256], port[16];
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  if (*p == '[') {
    const char *rb = strchr(p, ']');
    if (!rb || (size_t) (rb - p) >= sizeof host) return -1;
    memcpy(host, p + 1, (size_t) (rb - p - 1)); host[rb - p - 1] = 0;
    p = rb + 1;
    if (*p == ':') p++; else return -1;
  } else {
    const char *colon = strrchr(p, ':');
    if (!colon || (size_t) (colon - p) >= sizeof host) return -1;
    memcpy(host, p, (size_t) (colon - p)); host[colon - p] = 0;
    p = colon + 1;
  }
  size_t pl = strcspn(p, "/");
  if (!pl || pl >= sizeof port) return -1;
  memcpy(port, p, pl); port[pl] = 0;
  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;
  if (getaddrinfo(host[0] ? host : NULL, port, &hints, &res) != 0 || !res) return -1;
  int fd = -1, bound = -1;
  for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) continue;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, 256) == 0) {
      struct sockaddr_storage ss; socklen_t sl = sizeof ss;
      bound = atoi(port);
      if (getsockname(fd, (struct sockaddr *) &ss, &sl) == 0) {
        if (ss.ss_family == AF_INET) bound = ntohs(((struct sockaddr_in *) &ss)->sin_port);
        else if (ss.ss_family == AF_INET6) bound = ntohs(((struct sockaddr_in6 *) &ss)->sin6_port);
      }
      break;
    }
    close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  if (fd < 0) return -1;
  set_nonblock(fd);
  m->lfd[m->nlisten++] = fd;
  return bound;
}

int hs_wakeup(hs_mgr *m, unsigned long id, const void *buf, size_t len) {
  if (!m) return 0;
  hs_wake *w = malloc(sizeof *w + len + 1);
  if (!w) return 0;
  w->next = NULL;
  w->id = id;
  w->len = len;
  if (len) memcpy(w->data, buf, len);
  w->data[len] = 0;
  pthread_mutex_lock(&m->wmu);
  if (!m->wake_open) { pthread_mutex_unlock(&m->wmu); free(w); return 0; }
  if (m->wtail) m->wtail->next = w; else m->whead = w;
  m->wtail = w;
  /* Inside the lock: hs_mgr_free closes the pipe under it. A full pipe means
   * the loop has plenty of wake-ups pending already. */
  ssize_t wr = write(m->wake_wr, "w", 1);
  (void) wr;
  pthread_mutex_unlock(&m->wmu);
  return 1;
}

static hs_conn *find_conn(hs_mgr *m, unsigned long id) {
  for (size_t i = 0; i < m->nconns; i++) {
    hs_conn *c = m->conns[i];
    if (c->id == id && !c->is_closing && !c->dead) return c;
  }
  return NULL;
}

static void deliver_wakes(hs_mgr *m) {
  char drain[256];
  while (read(m->wake_rd, drain, sizeof drain) > 0) { }
  pthread_mutex_lock(&m->wmu);
  hs_wake *w = m->whead;
  m->whead = m->wtail = NULL;
  pthread_mutex_unlock(&m->wmu);
  while (w) {
    hs_wake *nx = w->next;
    hs_conn *c = find_conn(m, w->id);
    if (c && m->handler) {
      hs_str payload = hs_nstr(w->data, w->len);
      m->handler(c, HS_EV_WAKEUP, &payload);
      conn_settle(c);
    }                                  /* else: the connection is gone — drop */
    free(w);
    w = nx;
  }
}

static void fill_addr(hs_addr *a, const struct sockaddr *sa) {
  memset(a, 0, sizeof *a);
  if (sa->sa_family == AF_INET) {
    const struct sockaddr_in *s4 = (const struct sockaddr_in *) sa;
    a->family = 4;
    memcpy(a->ip, &s4->sin_addr, 4);
    a->port = ntohs(s4->sin_port);
  } else if (sa->sa_family == AF_INET6) {
    const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *) sa;
    a->family = 6;
    memcpy(a->ip, &s6->sin6_addr, 16);
    a->port = ntohs(s6->sin6_port);
  }
}

static void accept_ready(hs_mgr *m, int lfd) {
  for (int k = 0; k < 256; k++) {
    struct sockaddr_storage ss;
    socklen_t sl = sizeof ss;
    int fd = accept(lfd, (struct sockaddr *) &ss, &sl);
    if (fd < 0) {
      /* Out of descriptors: the pending connection stays queued and the
       * listener stays readable, so polling it again would spin. It used to
       * usleep(10 ms) here, ON the event loop, stalling every connection on
       * every pass. Now the listeners sit out of poll for 100 ms and the loop
       * keeps serving (and closing) what it already has. */
      if (errno == EMFILE || errno == ENFILE)
        m->accept_pause_until = (long long) hs_millis() + 100;
      return;
    }
    set_nonblock(fd);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    if ((int) m->nconns >= m->max_conns) { close(fd); continue; }
    /* Per-peer cap: one address holding connections idle up to the global
     * cap starved everyone else. Counted over the live set (<= max_conns). */
    int max_per_peer = atomic_load_explicit(&m->max_per_peer, memory_order_relaxed);
    if (max_per_peer > 0) {
      hs_addr pa;
      fill_addr(&pa, (struct sockaddr *) &ss);
      if (pa.family && (atomic_load_explicit(&m->cap_loopback, memory_order_relaxed) ||
                        !addr_is_loopback(&pa))) {
        int same = 0;
        for (size_t i = 0; i < m->nconns; i++)
          if (!m->conns[i]->is_closing && addr_eq(&m->conns[i]->rem, &pa)) same++;
        if (same >= max_per_peer) { close(fd); continue; }
      }
    }
    hs_conn *c = calloc(1, sizeof *c);
    if (!c) { close(fd); continue; }
    if (m->nconns == m->capconns) {
      size_t nc = m->capconns ? m->capconns * 2 : 64;
      hs_conn **nv = realloc(m->conns, nc * sizeof *nv);
      if (!nv) { free(c); close(fd); continue; }
      m->conns = nv;
      m->capconns = nc;
    }
    c->mgr = m;
    c->fd = fd;
    c->id = ++m->next_id;
    c->chunk_state = CS_SIZE;
    fill_addr(&c->rem, (struct sockaddr *) &ss);
    c->req_start = c->last_rx = c->last_io = (long long) hs_millis();
    m->conns[m->nconns++] = c;
  }
}

static void conn_read(hs_conn *c) {
  size_t got = 0;
  while (got < HS_READ_BUDGET && !c->is_closing) {
    if (!buf_reserve(&c->recv, 16384)) { c->is_closing = 1; return; }
    size_t room = c->recv.size - c->recv.len;
    if (room > HS_READ_BUDGET - got) room = HS_READ_BUDGET - got;
    ssize_t n = recv(c->fd, c->recv.buf + c->recv.len, room, 0);
    if (n > 0) {
      long long now = (long long) hs_millis();
      if (c->is_draining) {                     /* refused: read it and throw it away */
        c->last_rx = c->last_io = now;
      } else {
        if (c->phase == PH_HEAD && !c->in_req && c->recv.len == 0) c->req_start = now;
        c->last_rx = c->last_io = now;
        c->got_bytes = 1;
        c->recv.len += (size_t) n;
      }
      got += (size_t) n;
      if ((size_t) n < room) break;
      continue;
    }
    if (n == 0) { c->is_closing = 1; return; }         /* the peer closed */
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
    c->is_closing = 1;
    return;
  }
  if (!c->is_closing) conn_settle(c);
}

static void conn_flush(hs_conn *c, long long now) {
  if (c->fd < 0 || c->is_closing) return;
  size_t sent = 0;
  while (c->send.len && sent < HS_FLUSH_BUDGET) {
    ssize_t n = send(c->fd, c->send.buf, c->send.len, HS_SEND_FLAGS);
    if (n > 0) { hs_buf_del(&c->send, 0, (size_t) n); sent += (size_t) n; continue; }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
    c->is_closing = 1;                        /* EPIPE, ECONNRESET, ...: gone */
    return;
  }
  if (sent) {
    c->last_io = now;
    c->tx_mark = c->send.len ? now : 0;
    c->wrote = 1;
  } else if (!c->send.len) {
    c->tx_mark = 0;
  } else if (!c->tx_mark) {
    c->tx_mark = now;
  }
}

/* A draining connection whose reply is out: say goodbye politely. Closing a
 * socket that still holds unread input resets it, and a reset can destroy the
 * reply the client has not read yet — so half-close, swallow what is pending,
 * then close. */
static void conn_finish_close(hs_conn *c) {
  if (c->fd >= 0) {
    shutdown(c->fd, SHUT_WR);
    char sink[4096];
    for (int i = 0; i < 64; i++) {
      ssize_t n = recv(c->fd, sink, sizeof sink, 0);
      if (n <= 0) break;
    }
  }
  c->is_closing = 1;
}

static void conn_timers(hs_conn *c, long long now, const hs_mgr *m) {
  if (c->is_closing || c->fd < 0) return;
  if (c->send.len && c->tx_mark && now - c->tx_mark > m->idle_ms) {
    c->is_closing = 1;                         /* a client that never reads */
    return;
  }
  if (c->is_draining || c->in_req) return;
  if (c->recv.len == 0 && c->phase == PH_HEAD) {
    /* A connection that has never sent a byte gets head_ms, not the
     * keep-alive idle_ms: opening sockets and saying nothing held each slot
     * for idle_ms (120 s), which is how max_conns was exhausted cheaply. */
    long lim = c->got_bytes ? m->idle_ms : m->head_ms;
    if (!c->send.len && now - c->last_io > lim) c->is_closing = 1;
    return;
  }
  /* Mid-request: the client owes us bytes. */
  int slow = now - c->last_rx > m->read_ms ||
             (c->phase == PH_HEAD && now - c->req_start > m->head_ms) ||
             (c->phase == PH_BODY && m->body_ms > 0 &&
              now - c->body_start > m->body_ms);
  if (slow) conn_fail(c, 408, "request_timeout");
}

static void reap(hs_mgr *m) {
  size_t w = 0;
  for (size_t i = 0; i < m->nconns; i++) {
    hs_conn *c = m->conns[i];
    if (!c->is_closing) { m->conns[w++] = c; continue; }
    c->dead = 1;
    if (m->handler) m->handler(c, HS_EV_CLOSE, NULL);
    if (c->fd >= 0) close(c->fd);
    hs_buf_free(&c->send);
    hs_buf_free(&c->recv);
    hs_buf_free(&c->body);
    free(c);
  }
  m->nconns = w;
}

void hs_mgr_poll(hs_mgr *m, int timeout_ms) {
  size_t need = 1 + (size_t) m->nlisten + m->nconns;
  if (need > m->cappf) {
    struct pollfd *np = realloc(m->pf, need * 2 * sizeof *np);
    if (!np) return;
    m->pf = np;
    m->cappf = need * 2;
  }
  size_t k = 0;
  m->pf[k].fd = m->wake_rd; m->pf[k].events = POLLIN; m->pf[k].revents = 0; k++;
  /* A negative fd is skipped by poll(): that is how listeners sit out an
   * EMFILE pause (accept_ready) without changing the slot layout. */
  int accept_paused = m->accept_pause_until &&
                      (long long) hs_millis() < m->accept_pause_until;
  for (int i = 0; i < m->nlisten; i++) {
    m->pf[k].fd = accept_paused ? -1 : m->lfd[i];
    m->pf[k].events = POLLIN; m->pf[k].revents = 0; k++;
  }
  if (accept_paused) {
    long long left = m->accept_pause_until - (long long) hs_millis();
    if (timeout_ms < 0 || left < timeout_ms) timeout_ms = left > 0 ? (int) left : 0;
  }
  size_t base = k, snap = m->nconns;
  for (size_t i = 0; i < snap; i++) {
    hs_conn *c = m->conns[i];
    short ev = 0;
    if (!c->is_closing && !(c->in_req && c->recv.len >= HS_PIPELINE_HOLD)) ev |= POLLIN;
    if (c->send.len) ev |= POLLOUT;
    m->pf[k].fd = c->fd; m->pf[k].events = ev; m->pf[k].revents = 0; k++;
  }
  int pr = poll(m->pf, (nfds_t) k, timeout_ms);
  long long now = (long long) hs_millis();
  if (pr > 0) {
    if (m->pf[0].revents) deliver_wakes(m);
    for (int i = 0; i < m->nlisten; i++)
      if (m->pf[1 + (size_t) i].revents & POLLIN) accept_ready(m, m->lfd[i]);
    for (size_t i = 0; i < snap; i++) {
      hs_conn *c = m->conns[i];
      short re = m->pf[base + i].revents;
      if (!re || c->is_closing) continue;
      if (re & (POLLERR | POLLNVAL)) { c->is_closing = 1; continue; }
      if (re & (POLLIN | POLLHUP)) conn_read(c);
      if ((re & POLLHUP) && !(re & POLLIN)) c->is_closing = 1;
    }
  } else {
    deliver_wakes(m);                          /* cheap; covers an EINTR race */
  }
  /* Every connection gets its POLL, then whatever it queued is flushed. A
   * handler may close other connections; closing ones are skipped, and none
   * is freed until reap(). */
  for (size_t i = 0; i < m->nconns; i++) {
    hs_conn *c = m->conns[i];
    if (c->is_closing) continue;
    if (m->handler) m->handler(c, HS_EV_POLL, NULL);
    conn_settle(c);
    conn_flush(c, now);
    if (c->wrote) {
      c->wrote = 0;
      if (m->handler && !c->is_closing) m->handler(c, HS_EV_WRITE, NULL);
    }
    if (c->is_draining && !c->send.len && !c->is_closing) conn_finish_close(c);
    conn_timers(c, now, m);
  }
  reap(m);
}

void hs_mgr_free(hs_mgr *m) {
  if (!m) return;
  pthread_mutex_lock(&m->wmu);
  m->wake_open = 0;
  close(m->wake_rd);
  close(m->wake_wr);
  hs_wake *w = m->whead;
  m->whead = m->wtail = NULL;
  pthread_mutex_unlock(&m->wmu);
  while (w) { hs_wake *nx = w->next; free(w); w = nx; }
  for (int i = 0; i < m->nlisten; i++) close(m->lfd[i]);
  for (size_t i = 0; i < m->nconns; i++) m->conns[i]->is_closing = 1;
  reap(m);
  free(m->conns);
  free(m->pf);
  pthread_mutex_destroy(&m->wmu);
  free(m);
}
