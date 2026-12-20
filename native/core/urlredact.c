/* url_redact: see urlredact.h. */
#include "urlredact.h"

#include <string.h>

typedef struct { char *out; size_t cap, n; int cut; } rd_buf;

static void put(rd_buf *b, const char *s, size_t len) {
  if (b->n + 1 >= b->cap) { if (len) b->cut = 1; return; }
  size_t room = b->cap - 1 - b->n;
  if (len > room) { len = room; b->cut = 1; }
  memcpy(b->out + b->n, s, len);
  b->n += len;
  b->out[b->n] = '\0';
}

char *url_redact(const char *url, char *out, size_t cap) {
  if (!out || cap == 0) return out;
  out[0] = '\0';
  if (!url) return out;
  rd_buf b = { out, cap, 0, 0 };
  const char *p = url;
  const char *sep = strstr(url, "://");
  /* A scheme is letters/digits/+-. only, before "://". */
  if (sep) {
    const char *s = url;
    for (; s < sep; s++) {
      char c = *s;
      if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')) break;
    }
    if (s != sep || sep == url) sep = NULL;
  }
  if (sep) {
    put(&b, url, (size_t)(sep - url) + 3);
    p = sep + 3;
  }
  /* Authority ends at the first '/', '?' or '#'. Userinfo is everything up
   * to the LAST '@' inside it (a password may itself contain '@'). */
  size_t alen = strcspn(p, "/?#");
  const char *host = p;
  for (size_t i = 0; i < alen; i++)
    if (p[i] == '@') host = p + i + 1;
  put(&b, host, (size_t)(p + alen - host));
  p += alen;
  size_t plen = strcspn(p, "?#");
  put(&b, p, plen);
  p += plen;
  if (*p == '?') put(&b, "?...", 4);
  if (b.cut && cap >= 4) {
    /* Mark the cut; step back to a UTF-8 lead byte so no sequence is split. */
    size_t k = cap - 4;
    while (k > 0 && ((unsigned char)out[k] & 0xC0) == 0x80) k--;
    memcpy(out + k, "...", 4);
  }
  return out;
}
