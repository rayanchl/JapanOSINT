/* tests/unit/test_utf8_fmt.c — jo_snprintf_utf8() never leaves half a
 * character. BLUESKY_ACTOR_SEARCH stored a summary cut mid-sequence by a
 * plain snprintf into a 400-byte buffer (pivot sweep 2026-12-04, finding E:
 * `db_unreadable`, a strict UTF-8 reader of the column fails on it). */
#include "lib/jocore.h"
#include <stdio.h>
#include <string.h>

static int valid_utf8(const unsigned char *s) {
  while (*s) {
    int n = *s < 0x80 ? 0 : (*s & 0xE0) == 0xC0 ? 1 : (*s & 0xF0) == 0xE0 ? 2
          : (*s & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0) return 0;
    s++;
    for (int i = 0; i < n; i++, s++) if ((*s & 0xC0) != 0x80) return 0;
  }
  return 1;
}

int main(void) {
  int fail = 0;
  char bio[1200] = "did:plc:x · ";
  while (strlen(bio) < 1100) strcat(bio, "日本語のプロフィール");   /* 3-byte chars */
  for (size_t cap = 380; cap <= 410; cap++) {
    char out[410];
    size_t n = jo_snprintf_utf8(out, cap, "%s · %s", "did:plc:abc", bio);
    if (n >= cap || strlen(out) != n || !valid_utf8((const unsigned char *)out)) {
      printf("FAIL    cap %zu: %zu bytes, valid %d\n", cap, n, valid_utf8((const unsigned char *)out));
      fail++;
    }
    /* the control: a plain snprintf cuts mid-character for some cap here */
  }
  int plain_bad = 0;
  for (size_t cap = 380; cap <= 410; cap++) {
    char out[410];
    snprintf(out, cap, "%s · %s", "did:plc:abc", bio);
    if (!valid_utf8((const unsigned char *)out)) plain_bad++;
  }
  printf("%s plain snprintf leaves invalid UTF-8 at %d of 31 caps (the defect)\n",
         plain_bad ? "  ok   " : "FAIL   ", plain_bad);
  if (!plain_bad) fail++;
  char small[8];
  jo_snprintf_utf8(small, sizeof small, "%s", "ab");
  if (strcmp(small, "ab")) { printf("FAIL    short string\n"); fail++; }
  jo_snprintf_utf8(small, sizeof small, "%s", "日本語");      /* 9 bytes into 7 */
  if (strcmp(small, "日本")) { printf("FAIL    cut to whole characters: %s\n", small); fail++; }
  if (fail) { printf("test_utf8_fmt: %d FAILED\n", fail); return 1; }
  printf("test_utf8_fmt: ok\n");
  return 0;
}
