/* tests/unit/test_status_probe_snip.c — core/statusapi.c probe_snip.
 * The stored probe_response_body is read later on its own (the source page),
 * so a cut snippet must say so IN the stored text, and the cut must not split
 * a UTF-8 character. A body under the bound is stored whole, unmarked. */
#include "../../core/statusapi.c"
#include <assert.h>

int main(void) {
  int tr = -1;
  char *s = probe_snip("short body", 10, &tr);
  assert(s && tr == 0 && !strcmp(s, "short body"));
  free(s);

  /* PROBE_BODY_MAX - 1 ASCII bytes, then a 3-byte character straddling the
   * bound, then more: the cut steps back before the character. */
  size_t len = PROBE_BODY_MAX + 100;
  char *b = malloc(len);
  memset(b, 'a', len);
  b[PROBE_BODY_MAX - 1] = (char)0xE6;
  b[PROBE_BODY_MAX]     = (char)0x97;
  b[PROBE_BODY_MAX + 1] = (char)0xA5;
  s = probe_snip(b, len, &tr);
  assert(s && tr == 1);
  char want[96];
  snprintf(want, sizeof want, " [truncated: first %d of %zu bytes]", PROBE_BODY_MAX - 1, len);
  assert(strstr(s, want));
  assert(strchr(s, (char)0xE6) == NULL);
  free(s); free(b);
  printf("test_status_probe_snip: OK\n");
  return 0;
}
