/* core/jo_codec_hs.c — jo_qs_get_hs(), the HTTP-server-backed half of
 * jo_codec.h (split out so jo_codec.c links without the server layer; see there). */
#include "jo_codec.h"
#include "httpsrv.h"

int jo_qs_get_hs(const char *qs, const char *key, char *out, size_t cap,
                 int *too_long) {
  hs_str s = hs_cstr(qs ? qs : "");
  int n = hs_get_var(&s, key, out, cap);
  if (n <= 0 && out && cap) out[0] = 0;
  if (n == -3) { if (too_long) *too_long = 1; return -1; }
  return n > 0;
}
