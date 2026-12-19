/* tests/unit/test_urlredact.c — the one URL redaction (core/urlredact.c).
 * Pinned: userinfo, query and fragment never survive; scheme, host, port and
 * path do; an elided query is marked; a too-small buffer is cut, marked and
 * never splits a UTF-8 sequence. */
#include "../../core/urlredact.c"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void eq(const char *in, const char *want) {
  char out[URL_REDACT_MAX];
  url_redact(in, out, sizeof out);
  if (strcmp(out, want) != 0) {
    fprintf(stderr, "url_redact(%s) = %s, want %s\n", in ? in : "(null)", out, want);
    assert(0);
  }
}

int main(void) {
  eq(NULL, "");
  eq("", "");
  eq("https://example.org/a/b", "https://example.org/a/b");
  eq("https://example.org:8443/a?key=SECRET&x=1", "https://example.org:8443/a?...");
  eq("rtsp://admin:p@ss@cam.example:554/live#frag", "rtsp://cam.example:554/live");
  eq("http://user@h/x?y#z", "http://h/x?...");
  eq("https://h?token=abc", "https://h?...");
  eq("example.org/path?k=v", "example.org/path?...");
  eq("u:p@example.org/path", "example.org/path");
  /* "not a scheme" (contains '/') is treated as host/path */
  eq("a/b://c?d", "a/b://c?...");

  /* A short buffer is cut, marked, NUL-terminated, never mid-UTF-8. */
  char small[12];
  url_redact("https://example.org/very/long/path?k=v", small, sizeof small);
  assert(strlen(small) == sizeof small - 1);
  assert(strcmp(small + strlen(small) - 3, "...") == 0);
  assert(strstr(small, "k=v") == NULL);

  char u8[10];
  url_redact("https://h/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", u8, sizeof u8);
  /* 'https://h/' is 10 bytes; cut keeps "https:" + "..." */
  assert(strcmp(u8 + strlen(u8) - 3, "...") == 0);
  for (size_t i = 0; u8[i]; i++) assert(((unsigned char)u8[i] & 0x80) == 0);

  char u8b[16];
  url_redact("https://h/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", u8b, sizeof u8b);
  /* 15 bytes room: "https://h/" (10) + 2 bytes would split; must back off. */
  size_t L = strlen(u8b);
  assert(strcmp(u8b + L - 3, "...") == 0);
  size_t i = 0;
  while (i < L - 3) {
    unsigned char c = (unsigned char)u8b[i];
    size_t w = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
    assert(i + w <= L - 3);
    i += w;
  }

  char one[1];
  url_redact("https://h/x", one, 1);
  assert(one[0] == '\0');
  printf("test_urlredact: ok\n");
  return 0;
}
