/* test_key_store_unreadable.c — a key file that exists and cannot be parsed is
 * not an empty key store: a PUT used to write back "empty plus one key", which
 * erased every key the file held. It is refused and the file is untouched; an
 * absent file is still the first write's business. Offline, scratch files. */
#include "../../core/keysapi.c"
#include <assert.h>
#include <unistd.h>

static void put(const char *p, const char *s) {
  FILE *f = fopen(p, "wb"); assert(f); fputs(s, f); fclose(f);
}
static void get(const char *p, char *b, size_t n) {
  FILE *f = fopen(p, "rb"); assert(f);
  size_t k = fread(b, 1, n - 1, f); b[k] = 0; fclose(f);
}

int main(void) {
  char p[256], b[512];
  snprintf(p, sizeof p, "%s/jo_keys_%ld.json",
           getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (long)getpid());
  setenv("JO_API_KEYS_FILE", p, 1);
  tenant_ctx t; memset(&t, 0, sizeof t);
  snprintf(t.role, sizeof t.role, "owner");
  const char *broken = "{\"SHODAN_API_KEY\":\"keep-me\",}";
  put(p, broken);
  int st = 0;
  char *r = keysapi_platform(NULL, &t, "PUT", "NVD_API_KEY", "{\"value\":\"new\"}", &st);
  printf("  malformed file: %d %s\n", st, r);
  assert(st == 500 && r && strstr(r, "key_store_unreadable"));
  free(r);
  get(p, b, sizeof b);
  assert(!strcmp(b, broken) && "the file is as the operator left it");

  put(p, "{\"SHODAN_API_KEY\":\"keep-me\"}");
  r = keysapi_platform(NULL, &t, "PUT", "NVD_API_KEY", "{\"value\":\"new\"}", &st);
  assert(st == 200); free(r);
  get(p, b, sizeof b);
  assert(strstr(b, "keep-me") && strstr(b, "new"));

  unlink(p);
  r = keysapi_platform(NULL, &t, "PUT", "NVD_API_KEY", "{\"value\":\"new\"}", &st);
  assert(st == 200 && "an absent file is an empty store"); free(r);
  unlink(p);
  printf("test_key_store_unreadable: ok\n");
  return 0;
}
