/* core/httpsrv.h — the HTTP/1.1 server layer (prefix hs_).
 *
 * A single-threaded, non-blocking, poll()-driven server written for this tree
 * from RFC 9110/9112 and POSIX. Requests are parsed with picohttpparser (MIT,
 * third_party/picohttpparser.{c,h}); everything else — framing, keep-alive,
 * the outbound buffer, the cross-thread wakeup, the timers — is here.
 *
 * ── threading ─────────────────────────────────────────────────────────────
 * Every function in this header runs on the ONE thread that calls
 * hs_mgr_poll(), EXCEPT hs_wakeup() and hs_millis(), which may be called from
 * any thread while the manager is alive. A worker that finishes slow work hands
 * its answer back by connection id:
 *
 *     hs_wakeup(mgr, c->id, payload, len);
 *
 * The payload is COPIED into a mutex-protected queue and the loop is woken
 * through a self-pipe; the loop then delivers HS_EV_WAKEUP to the connection
 * that has that id. A connection that has closed in the meantime no longer
 * has the id, so the wake is DROPPED — a worker never touches a dead
 * connection, because it never holds one, only the id.
 *
 * ── one request at a time per connection ──────────────────────────────────
 * hs_conn.is_resp is 1 from the moment a request is delivered until the
 * handler's response is complete (hs_reply(), hs_write_chunk(c, "", 0), or the
 * handler clearing it after writing a response by hand). The next pipelined
 * request is not parsed until then, so responses cannot interleave and the
 * order of responses is the order of requests.
 *
 * ── limits (set on the hs_mgr before hs_mgr_poll) ─────────────────────────
 *   max_body        a request body larger than this (declared by
 *                   Content-Length, or accumulated from chunks) raises
 *                   HS_EV_OVERSIZE; unanswered, the layer sends 413 itself
 *   HS_MAX_HEAD     request line + headers: over it, 431
 *   read_ms         silence mid-request after which the client gets 408
 *   head_ms         the whole request head must arrive within this
 *   idle_ms         a keep-alive connection that does nothing for this long,
 *                   or whose outbound data a client never reads, is closed
 *   max_conns       connections past it are accepted and closed at once
 *
 * There is no TLS here: TLS is terminated by a proxy in front (see
 * docs/ENVIRONMENT.md, JO_BIND). */
#ifndef JO_HTTPSRV_H
#define JO_HTTPSRV_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── strings and buffers ─────────────────────────────────────────────────── */

typedef struct hs_str { const char *buf; size_t len; } hs_str;

hs_str hs_cstr(const char *s);                    /* NUL-terminated; NULL -> empty */
hs_str hs_nstr(const char *p, size_t n);
int    hs_strcmp(hs_str a, hs_str b);             /* strcmp order, length-aware */
int    hs_strcasecmp(hs_str a, hs_str b);         /* ASCII case-insensitive */
char  *hs_str_dup(hs_str s);                      /* malloc'd, NUL-terminated */

/* A growable byte buffer. `buf` points at the first live byte; consuming from
 * the front (hs_buf_del at offset 0) just advances it, so a response of many
 * megabytes drained in socket-sized bites is not memmoved once per bite. */
typedef struct hs_buf {
  unsigned char *buf;
  size_t len;
  size_t size;               /* usable capacity starting at buf */
  unsigned char *base;       /* private: the allocation */
} hs_buf;

int  hs_buf_add(hs_buf *b, const void *p, size_t n);   /* 1 ok, 0 out of memory */
void hs_buf_del(hs_buf *b, size_t ofs, size_t n);
void hs_buf_free(hs_buf *b);

/* ── a parsed request ────────────────────────────────────────────────────── */

#define HS_MAX_HEADERS 64      /* the array below; the last slot stays empty */
#define HS_MAX_HEAD    (64 * 1024)

typedef struct hs_header { hs_str name, value; } hs_header;

/* All hs_str members point INTO the connection's receive buffer and are valid
 * only inside the handler call. `uri` has no query; `query` has no '?'. The
 * header list ends at the first entry with an empty name. */
typedef struct hs_req {
  hs_str method, uri, query, proto, body;
  hs_header headers[HS_MAX_HEADERS];
} hs_req;

/* The first header called `name` (case-insensitive), or NULL. */
hs_str *hs_get_header(hs_req *r, const char *name);

/* Value of `name` in a query string / form body, URL-decoded ('+' is a space).
 * Returns the decoded length (>= 0, 0 for `name=`), or
 *   -1 bad arguments (NULL name / buffer)   -2 no destination
 *   -3 the value does not fit `dst`         -4 the parameter is absent
 * `dst` is always NUL-terminated when it has room. */
int hs_get_var(const hs_str *qs, const char *name, char *dst, size_t dst_len);

/* Percent-decode src[0..n) into dst (NUL-terminated); `is_form` also turns '+'
 * into ' '. Returns the decoded length, or -1 for a malformed escape or a dst
 * too small (then dst holds the part decoded so far, terminated). */
int hs_url_decode(const char *src, size_t n, char *dst, size_t dst_len, int is_form);
/* Percent-encode (lower-case hex) everything but A-Za-z0-9 - . _ ~ . Returns the encoded length
 * (NUL-terminated), or 0 when it does not fit. */
size_t hs_url_encode(const char *src, size_t n, char *dst, size_t dst_len);
/* Standard base64 with padding, NUL-terminated. Returns the length, or 0 when
 * dst cannot hold 4*ceil(n/3)+1 bytes (nothing is written then). */
size_t hs_base64_encode(const unsigned char *p, size_t n, char *dst, size_t dst_len);

const char *hs_status_str(int status);            /* the reason phrase */
uint64_t    hs_millis(void);                      /* monotonic, any thread */

/* ── the manager and its connections ────────────────────────────────────── */

typedef struct hs_mgr  hs_mgr;
typedef struct hs_conn hs_conn;

enum {
  HS_EV_POLL = 1,    /* every loop pass, for every connection              */
  HS_EV_WRITE,       /* bytes were written to the socket                    */
  HS_EV_CLOSE,       /* the connection is going away; `c` is valid a last time */
  HS_EV_HTTP_MSG,    /* ev_data: hs_req *  — a complete request              */
  HS_EV_WAKEUP,      /* ev_data: hs_str *  — a hs_wakeup() payload           */
  HS_EV_OVERSIZE     /* ev_data: hs_req *  — body.len is the declared (or the
                      * accumulated) size, body.buf is NULL. Answer it (and set
                      * is_draining) or the layer sends 413 and closes.       */
};

typedef void (*hs_handler)(hs_conn *c, int ev, void *ev_data);

typedef struct hs_addr {
  int family;                    /* 4, 6, or 0 when unknown */
  unsigned char ip[16];
  unsigned short port;
} hs_addr;

struct hs_conn {
  unsigned long id;              /* never reused within a manager */
  hs_mgr *mgr;
  hs_buf send;                   /* outbound bytes not yet on the wire */
  hs_buf recv;                   /* inbound bytes not yet consumed */
  hs_addr rem;                   /* the peer */
  unsigned char is_resp;         /* a response is owed (see the header) */
  unsigned char is_draining;     /* close once `send` is empty */
  unsigned char is_closing;      /* close now */
  char data[32];                 /* scratch for the handler, zeroed at accept */
  /* private to httpsrv.c */
  int fd;                        /* -1: no socket (tests, fuzzing) */
  int phase, in_req, close_after, req_head, sent_100, dead, wrote;
  int chunked, chunk_state;
  size_t head_len, content_len, scan_len, cpos, chunk_left;
  hs_buf body;                   /* de-chunked body */
  long long req_start, last_rx, last_io, tx_mark;
  long long body_start;          /* when the head was framed (PH_BODY began) */
  int got_bytes;                 /* the peer has sent at least one byte */
};

hs_mgr *hs_mgr_new(hs_handler handler);           /* NULL on failure */
void    hs_mgr_free(hs_mgr *m);                   /* closes every connection */
/* Tunables, valid before and after hs_listen. */
void hs_mgr_limits(hs_mgr *m, size_t max_body, long read_ms, long head_ms,
                   long idle_ms, int max_conns);
/* TOTAL deadline for a request body, from the end of its head (default 120 s;
 * <= 0 leaves it). read_ms bounds the GAP between two reads, so without this a
 * client dribbling one byte every read_ms - 1 held a connection and up to
 * max_body of buffer for as long as it liked (slow-body DoS). Exceeded: 408. */
void hs_mgr_body_deadline(hs_mgr *m, long body_ms);
/* At most `max_per_peer` open connections per non-loopback peer address
 * (default 64; 0 = no per-peer cap). A connection over it is closed at
 * accept. Loopback is exempt: it is the reverse proxy, whose connections all
 * share one address and which applies its own per-client limits. Separately,
 * a connection that has never sent a byte is closed after head_ms (not the
 * keep-alive idle_ms), and EMFILE pauses the listeners ~100 ms instead of
 * sleeping on the loop. `cap_loopback` 1 caps loopback too (tests; a
 * deployment without a proxy in front). */
void hs_mgr_peer_cap(hs_mgr *m, int max_per_peer, int cap_loopback);

/* "http://host:port" or "host:port". Returns the bound port (useful with
 * port 0), or -1. */
int  hs_listen(hs_mgr *m, const char *url);
/* One loop pass: waits up to timeout_ms for I/O or a wakeup. */
void hs_mgr_poll(hs_mgr *m, int timeout_ms);

/* Thread-safe. Returns 1 if the payload was queued, 0 if the manager is gone
 * or memory ran out. Queued does not mean delivered: a wake for a connection
 * that has closed is dropped when the loop reaches it. */
int hs_wakeup(hs_mgr *m, unsigned long conn_id, const void *buf, size_t len);

/* ── writing ─────────────────────────────────────────────────────────────── */

/* Append raw bytes / formatted text to the outbound buffer. Nothing touches
 * the socket here; the loop flushes. Return 1, or 0 on out of memory. */
int hs_send(hs_conn *c, const void *p, size_t n);
int hs_printf(hs_conn *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* "X-Content-Type-Options: nosniff\r\n", or "" when `headers` already names
 * that header. Every reply carries it: a JSON body holds strings the server
 * obtained from upstreams (scanner probes such as `"><script>` included, read
 * verbatim from published search logs), and nosniff is what keeps a browser
 * from second-guessing application/json as markup. */
const char *hs_nosniff(const char *headers);

/* A complete response: status line, `headers` (zero or more lines, each ending
 * CRLF — may be NULL), X-Content-Type-Options: nosniff (unless `headers` set
 * it), Content-Length, the printf-formatted body. Clears is_resp. A HEAD
 * request gets the headers and no body. */
void hs_reply(hs_conn *c, int status, const char *headers, const char *fmt, ...)
  __attribute__((format(printf, 4, 5)));

/* One chunk of a `Transfer-Encoding: chunked` body whose headers the caller
 * wrote. len == 0 writes the terminating chunk and ends the response
 * (is_resp = 0). */
int hs_write_chunk(hs_conn *c, const void *p, size_t n);

/* Peer address as text ("203.0.113.9", "2001:db8::1"). */
void hs_peer_str(const hs_conn *c, char *out, size_t n);

/* ── tests and fuzzers: drive a connection without a socket ──────────────── */

/* A connection with no socket attached; its output accumulates in `send`. */
hs_conn *hs_conn_new_detached(hs_mgr *m);
void     hs_conn_free_detached(hs_conn *c);
/* Append received bytes and run the parser/dispatcher, exactly as the loop
 * does after a read. */
void hs_conn_feed(hs_conn *c, const void *p, size_t n);

#ifdef __cplusplus
}
#endif
#endif
