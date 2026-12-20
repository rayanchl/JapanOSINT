/* tests/unit/test_windapi.c — core/windapi.c, the GFS 10 m wind decoder.
 *
 * Builds a GRIB2 file in memory — two messages (UGRD, VGRD) on a 3 x 2
 * lat/lon grid, packed with template 5.3 (complex packing, first-order
 * spatial differencing) exactly as NOMADS packs GFS — and checks that the
 * decoder returns the encoded values in tenths of m/s, with the grid header.
 * Then pins the refusals: another data template, a bitmap, a truncated file
 * and a file with only one component all return NULL with a reason, never a
 * field of zeros. Offline: no NOMADS call. */
#include "../../core/windapi.c"
#include "../../third_party/cJSON.h"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

static void put_u(unsigned char *b, size_t at, uint64_t v, int n) {
  for (int i = n - 1; i >= 0; i--) { b[at + (size_t)i] = (unsigned char)(v & 0xff); v >>= 8; }
}
static void put_sm(unsigned char *b, size_t at, long long v, int n) {
  uint64_t top = (uint64_t)1 << (n * 8 - 1);
  put_u(b, at, v < 0 ? top + (uint64_t)(-v) : (uint64_t)v, n);
}

/* One message: X are the field's integers; value = X / 10 (D = 1). */
static size_t make_msg(unsigned char *b, int param, const long *X, int count,
                       int data_template, int bitmap) {
  size_t p = 0;
  memset(b, 0, 512);
  memcpy(b, "GRIB", 4); b[6] = 0; b[7] = 2; p = 16;
  /* S1 */ put_u(b, p, 21, 4); b[p + 4] = 1; p += 21;
  /* S3 */ put_u(b, p, 72, 4); b[p + 4] = 3; put_u(b, p + 12, 0, 2);
  put_u(b, p + 30, 3, 4); put_u(b, p + 34, 2, 4);
  put_sm(b, p + 46, 90000000LL, 4); put_sm(b, p + 50, 0, 4);
  put_u(b, p + 63, 1000000, 4); put_u(b, p + 67, 1000000, 4); b[p + 71] = 0; p += 72;
  /* S4 */ put_u(b, p, 34, 4); b[p + 4] = 4; b[p + 9] = 2; b[p + 10] = (unsigned char)param; p += 34;
  /* S5: template 5.3, one group, width 7 bits, order 1, 2 extra octets */
  long d[16]; long minsd = 0;
  for (int i = 1; i < count; i++) { d[i] = X[i] - X[i - 1]; if (i == 1 || d[i] < minsd) minsd = d[i]; }
  put_u(b, p, 49, 4); b[p + 4] = 5; put_u(b, p + 5, (uint64_t)count, 4);
  put_u(b, p + 9, (uint64_t)data_template, 2);
  put_u(b, p + 11, 0, 4);                 /* R = 0.0f */
  put_sm(b, p + 15, 0, 2); put_sm(b, p + 17, 1, 2);
  b[p + 19] = 8; b[p + 22] = 0;
  put_u(b, p + 31, 1, 4); b[p + 35] = 7; b[p + 36] = 0;
  put_u(b, p + 37, (uint64_t)count, 4); b[p + 41] = 0;
  put_u(b, p + 42, (uint64_t)count, 4); b[p + 46] = 0; b[p + 47] = 1; b[p + 48] = 2;
  p += 49;
  /* S6 */ put_u(b, p, 6, 4); b[p + 4] = 6; b[p + 5] = bitmap ? 0 : 255; p += 6;
  /* S7 */
  size_t s7 = p; size_t q = p + 5;
  put_sm(b, q, X[0], 2); q += 2;
  put_sm(b, q, minsd, 2); q += 2;
  b[q++] = 0;                              /* group ref (8 bits) = 0 */
  /* widths: 0 bits, lens: 0 bits → nothing; then `count` 7-bit values */
  int bit = 0; unsigned char cur = 0;
  for (int i = 0; i < count; i++) {
    long t = i == 0 ? 0 : d[i] - minsd;
    for (int k = 6; k >= 0; k--) {
      cur = (unsigned char)(cur | (((t >> k) & 1) << (7 - bit)));
      if (++bit == 8) { b[q++] = cur; cur = 0; bit = 0; }
    }
  }
  if (bit) b[q++] = cur;
  put_u(b, s7, q - s7, 4); b[s7 + 4] = 7; p = q;
  memcpy(b + p, "7777", 4); p += 4;
  put_u(b, 8, p, 8);
  return p;
}

int main(void) {
  static const long U[6] = { -15, -5, 0, 12, 30, 7 };
  static const long V[6] = { 3, 3, -40, -41, 0, 25 };
  unsigned char file[2048]; char err[256];
  size_t n = make_msg(file, 2, U, 6, 3, 0);
  n += make_msg(file + n, 3, V, 6, 3, 0);

  printf("-- decode\n");
  err[0] = 0;
  char *j = windapi_grib_to_json(file, n, "2026-12-09T03:00:00.000Z",
                                 "2026-12-09T00:00:00.000Z", 3, err, sizeof err);
  ok(j != NULL, "a 5.3 UGRD+VGRD file decodes");
  if (!j) printf("      err: %s\n", err);
  cJSON *doc = j ? cJSON_Parse(j) : NULL;
  ok(doc != NULL, "the body is JSON");
  if (doc) {
    ok(cJSON_GetObjectItem(doc, "ni")->valueint == 3 && cJSON_GetObjectItem(doc, "nj")->valueint == 2,
       "ni/nj from grid template 3.0");
    ok(cJSON_GetObjectItem(doc, "la1")->valuedouble == 90.0 && cJSON_GetObjectItem(doc, "dx")->valuedouble == 1.0,
       "la1 and dx in degrees");
    ok(cJSON_GetObjectItem(doc, "fh")->valueint == 3, "fh echoed");
    cJSON *u = cJSON_GetObjectItem(doc, "u"), *v = cJSON_GetObjectItem(doc, "v");
    int same = cJSON_GetArraySize(u) == 6 && cJSON_GetArraySize(v) == 6;
    for (int i = 0; same && i < 6; i++)
      same = cJSON_GetArrayItem(u, i)->valueint == U[i] && cJSON_GetArrayItem(v, i)->valueint == V[i];
    ok(same, "u and v are the encoded values, in tenths of m/s");
    cJSON_Delete(doc);
  }
  free(j);

  printf("-- refusals (never a field of zeros)\n");
  size_t m = make_msg(file, 2, U, 6, 0, 0);
  m += make_msg(file + m, 3, V, 6, 0, 0);
  j = windapi_grib_to_json(file, m, "", "", 0, err, sizeof err);
  ok(j == NULL && strstr(err, "5.3") != NULL, "data template 5.0 is refused, named");
  free(j);
  m = make_msg(file, 2, U, 6, 3, 1);
  m += make_msg(file + m, 3, V, 6, 3, 1);
  j = windapi_grib_to_json(file, m, "", "", 0, err, sizeof err);
  ok(j == NULL && strstr(err, "bitmap") != NULL, "a bitmap is refused");
  free(j);
  m = make_msg(file, 2, U, 6, 3, 0);
  j = windapi_grib_to_json(file, m, "", "", 0, err, sizeof err);
  ok(j == NULL && strstr(err, "UGRD/VGRD") != NULL, "one component alone is refused");
  free(j);
  m = make_msg(file, 2, U, 6, 3, 0);
  j = windapi_grib_to_json(file, m - 10, "", "", 0, err, sizeof err);
  ok(j == NULL && strstr(err, "truncated") != NULL, "a truncated file is refused");
  free(j);

  printf("-- time parsing\n");
  ok(iso_parse("2026-12-09T06:00:00.000Z") == 1796796000, "ISO with ms and Z");
  ok(iso_parse("2026-12-09T06:00") == 1796796000, "ISO without seconds");
  ok(iso_parse("yesterday") == -1, "garbage is -1");

  printf("%s\n", g_fail ? "FAILED" : "ALL OK");
  return g_fail ? 1 : 0;
}
