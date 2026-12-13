/* lib/ws.c — see header. libcurl CONNECT_ONLY=2 WebSocket client. */
#include "ws.h"
#include "joclock.h"
#include "core/hostgate.h"      /* hostgate_url_check / acquire: the SSRF floor and pacing */
#include "core/httpclient.h"    /* http_easy_harden, http_ua_override: the one transport policy */
#include <stdint.h>
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <poll.h>
#include <strings.h>
#include "joenv.h"

/* One reassembled message may not grow past this (LIB-18). The buffer used to
 * grow without limit until the window closed, so a peer streaming one endless
 * fragmented message could take the process's memory. An over-size message is
 * dropped WHOLE and counted — never delivered truncated, which would hand the
 * callback half a JSON document. */
static size_t ws_max_msg(void) {
  /* Unset means no bound (2026-12-06, "keep all data"): the window_ms every
   * caller passes still ends the read. Set the variable to have one. */
  long long v = jo_env_ll_strict("JO_WS_MAX_MSG_BYTES", 0, 1024, LLONG_MAX);
  return v > 0 ? (size_t)v : SIZE_MAX;
}

size_t ws_message_ceiling(void) { return ws_max_msg(); }

static __thread int    g_oversize_dropped;
static __thread size_t g_oversize_bytes;
int    ws_last_oversize_dropped(void)       { return g_oversize_dropped; }
size_t ws_last_oversize_dropped_bytes(void) { return g_oversize_bytes; }

void ws_asm_init(ws_asm *a, size_t max_msg) {
  memset(a, 0, sizeof *a);
  a->max = max_msg;
}
void ws_asm_free(ws_asm *a) { free(a->msg); a->msg = NULL; a->mlen = a->mcap = 0; }

/* One received frame chunk. `complete` is "the message ends with this chunk".
 * Returns 1 if the callback asked to stop, -1 on allocation failure, else 0.
 * *delivered is incremented once per message handed to `cb`. */
int ws_asm_feed(ws_asm *a, const char *data, size_t got, int complete,
                ws_on_msg cb, void *ud, int *delivered) {
  if (got && !a->discarding && a->mlen + got > a->max) {
    a->discarding = 1;                       /* drop it whole, count it */
    a->dropped++;
    a->dropped_bytes += a->mlen;             /* what was already buffered */
    a->mlen = 0;
    fprintf(stderr, "[ws] message exceeds JO_WS_MAX_MSG_BYTES (%zu) - dropped\n", a->max);
  }
  if (got && a->discarding) a->dropped_bytes += got;
  if (got && !a->discarding) {
    if (a->mlen + got + 1 > a->mcap) {
      size_t nc = (a->mlen + got + 1) * 2;
      char *nm = realloc(a->msg, nc);
      if (!nm) return -1;
      a->msg = nm; a->mcap = nc;
    }
    memcpy(a->msg + a->mlen, data, got);
    a->mlen += got;
  }
  if (complete && a->discarding) {
    a->discarding = 0; a->mlen = 0;
  } else if (complete && a->mlen) {
    a->msg[a->mlen] = 0;
    int stop = cb(a->msg, a->mlen, ud);
    if (delivered) (*delivered)++;
    a->mlen = 0;
    if (stop) return 1;
  } else if (complete) {
    a->mlen = 0;                             /* empty frame */
  }
  return 0;
}

/* "wss://h/p" -> "https://h/p": hostgate and the agent table judge http(s)
 * URLs, and a WebSocket upgrade is an HTTP request to the same host. */
static int ws_http_form(const char *url, char *out, size_t cap) {
  const char *rest;
  const char *scheme;
  if (!strncasecmp(url, "wss://", 6))     { scheme = "https://"; rest = url + 6; }
  else if (!strncasecmp(url, "ws://", 5)) { scheme = "http://";  rest = url + 5; }
  else if (!strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7)) {
    return snprintf(out, cap, "%s", url) < (int)cap ? 0 : -1;
  } else return -1;
  return snprintf(out, cap, "%s%s", scheme, rest) < (int)cap ? 0 : -1;
}

int ws_collect(const char *url, const char *const *headers,
                int window_ms, int max_msgs, ws_on_msg cb, void *ud) {
  return ws_collect_send(url, headers, NULL, window_ms, max_msgs, cb, ud);
}

/* Send one whole text frame, looping over partial sends. 0 ok, -1 failed. */
static int ws_send_text(CURL *c, curl_socket_t sock, const char *msg, long deadline) {
  size_t len = strlen(msg), off = 0;
  while (off < len) {
    size_t sent = 0;
    CURLcode r = curl_ws_send(c, msg + off, len - off, &sent, 0, CURLWS_TEXT);
    if (r == CURLE_AGAIN) {
      long remain = deadline - jo_wall_ms();
      if (remain <= 0 || sock == CURL_SOCKET_BAD) return -1;
      struct pollfd p = { sock, POLLOUT, 0 };
      poll(&p, 1, (int)(remain > 1000 ? 1000 : remain));
      continue;
    }
    if (r != CURLE_OK) return -1;
    off += sent;
  }
  return 0;
}

int ws_collect_send(const char *url, const char *const *headers,
                    const char *first_msg, int window_ms, int max_msgs,
                    ws_on_msg cb, void *ud) {
  if (!url || !cb) return -1;
  if (window_ms <= 0) window_ms = 8000;
  g_oversize_dropped = 0;
  g_oversize_bytes = 0;

  /* The same destination floor every http_request() clears: a blocked or
   * unresolvable target is an explicit failure, never a connect. (Before this
   * the WebSocket path had its own curl handle with none of it.) */
  char hurl[2048];
  if (ws_http_form(url, hurl, sizeof hurl) != 0) {
    fprintf(stderr, "[ws] refused: not a ws/wss/http/https URL, or too long\n");
    return -1;
  }
  int hg = hostgate_url_check(hurl);
  if (hg != HG_URL_OK) {
    fprintf(stderr, "[ws] blocked: %s\n", hostgate_url_reason(hg));
    return -1;
  }

  CURL *c = curl_easy_init();
  if (!c) return -1;
  struct curl_slist *hl = NULL;
  for (int i = 0; headers && headers[i]; i++) hl = curl_slist_append(hl, headers[i]);

  curl_easy_setopt(c, CURLOPT_URL, url);
  curl_easy_setopt(c, CURLOPT_CONNECT_ONLY, 2L);          /* WebSocket mode */
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, (long)(window_ms > 15000 ? 15000 : window_ms));
  /* The shared transport policy: redirect cap, per-connection SSRF re-check,
   * the extra TLS intermediates. It pins the protocol set to http,https, which
   * would refuse a ws:// URL, so the set is widened to the WebSocket schemes
   * AFTER it (a later setopt wins) and nothing else. */
  http_easy_harden(c);
#if LIBCURL_VERSION_NUM >= 0x075500
  curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https,ws,wss");
  curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https,ws,wss");
#endif
  { const char *ua = http_ua_override(hurl);
    curl_easy_setopt(c, CURLOPT_USERAGENT, ua ? ua : JO_USER_AGENT); }
  if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);

  int gated = hostgate_acquire(hurl, window_ms < 30000 ? window_ms : 30000);
  CURLcode rc = curl_easy_perform(c);                     /* WS handshake */
  if (gated) hostgate_release(hurl);
  if (rc != CURLE_OK) {
    if (hl) curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    return -1;
  }

  curl_socket_t sock = CURL_SOCKET_BAD;
  curl_easy_getinfo(c, CURLINFO_ACTIVESOCKET, &sock);

  long deadline = jo_wall_ms() + window_ms;
  /* A subscribe-on-open protocol (aisstream.io wants its APIKey + filters as
   * the first frame within 3 s, or it closes) — a send that fails is a failed
   * connection, not an empty stream. */
  if (first_msg && ws_send_text(c, sock, first_msg, deadline) != 0) {
    if (hl) curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    return -1;
  }
  int delivered = 0;
  ws_asm as;
  ws_asm_init(&as, ws_max_msg());
  char buf[16384];

  while (delivered < (max_msgs > 0 ? max_msgs : 0x7fffffff)) {
    long remain = deadline - jo_wall_ms();
    if (remain <= 0) break;

    size_t got = 0;
    const struct curl_ws_frame *meta = NULL;
    CURLcode r = curl_ws_recv(c, buf, sizeof buf, &got, &meta);
    if (r == CURLE_AGAIN) {                                /* wait for data */
      if (sock == CURL_SOCKET_BAD) break;
      struct pollfd p = { sock, POLLIN, 0 };
      poll(&p, 1, (int)(remain > 1000 ? 1000 : remain));
      continue;
    }
    if (r != CURLE_OK) break;                              /* closed / error */
    if (meta && (meta->flags & CURLWS_CLOSE)) break;

    /* message complete: nothing more pending in this frame and not a
     * fragmented-continuation that expects further frames. */
    int complete = meta && meta->bytesleft == 0 &&
                   !(meta->flags & CURLWS_CONT);
    int fr = ws_asm_feed(&as, buf, got, complete, cb, ud, &delivered);
    if (fr != 0) break;                                    /* stop / OOM */
  }

  g_oversize_dropped = as.dropped;
  g_oversize_bytes   = as.dropped_bytes;
  ws_asm_free(&as);
  if (hl) curl_slist_free_all(hl);
  curl_easy_cleanup(c);
  return delivered;
}
