/* lib/joenv.c — see joenv.h. */
#include "joenv.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Names already complained about. Tiny (a process has at most a few hundred
 * knobs), linear scan under a mutex, grown by realloc. */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static char **g_warned;
static size_t g_nwarned, g_cwarned;

/* 1 the first time `name` is seen, 0 afterwards. */
static int first_time(const char *name) {
  int fresh = 1;
  pthread_mutex_lock(&g_mu);
  for (size_t i = 0; i < g_nwarned; i++)
    if (strcmp(g_warned[i], name) == 0) { fresh = 0; break; }
  if (fresh) {
    if (g_nwarned == g_cwarned) {
      size_t nc = g_cwarned ? g_cwarned * 2 : 64;
      char **nv = realloc(g_warned, nc * sizeof *nv);
      if (nv) { g_warned = nv; g_cwarned = nc; }
    }
    if (g_nwarned < g_cwarned) {
      char *d = strdup(name);
      if (d) g_warned[g_nwarned++] = d;
    }
  }
  pthread_mutex_unlock(&g_mu);
  return fresh;
}

static void warn(const char *name, const char *val, const char *what) {
  if (first_time(name))
    fprintf(stderr, "[env] %s=\"%.64s\" %s\n", name, val, what);
}

/* Read through jo_getenv(): a pivot run for a workspace sees that workspace's
 * saved value first (only a known-credential name resolves there, so a knob
 * is the environment's as before), and a test that setenv()s still sees it. */
const char *jo_getenv(const char *name);

static const char *raw(const char *name) {
  const char *v = jo_getenv(name);
  return (v && *v) ? v : NULL;
}

static int only_space(const char *p) {
  while (*p && isspace((unsigned char)*p)) p++;
  return *p == 0;
}

static long long ll_impl(const char *name, long long def, long long min,
                         long long max, int strict) {
  const char *v = raw(name);
  if (!v) return def;
  char *end = NULL;
  errno = 0;
  long long x = strtoll(v, &end, 10);
  if (end == v || !only_space(end)) {
    warn(name, v, "is not an integer; using the default");
    return def;
  }
  if (errno == ERANGE || x < min || x > max) {
    long long c = (errno == ERANGE) ? (x < 0 ? min : max) : (x < min ? min : max);
    if (strict) {
      warn(name, v, "is out of range; using the default");
      return def;
    }
    warn(name, v, "is out of range; clamped");
    return c;
  }
  return x;
}

long long jo_env_ll(const char *n, long long d, long long lo, long long hi) {
  return ll_impl(n, d, lo, hi, 0);
}
long long jo_env_ll_strict(const char *n, long long d, long long lo, long long hi) {
  return ll_impl(n, d, lo, hi, 1);
}
long jo_env_long(const char *n, long d, long lo, long hi) {
  return (long)ll_impl(n, d, lo, hi, 0);
}
long jo_env_long_strict(const char *n, long d, long lo, long hi) {
  return (long)ll_impl(n, d, lo, hi, 1);
}
int jo_env_int(const char *n, int d, int lo, int hi) {
  return (int)ll_impl(n, d, lo, hi, 0);
}
int jo_env_int_strict(const char *n, int d, int lo, int hi) {
  return (int)ll_impl(n, d, lo, hi, 1);
}

static double dbl_impl(const char *name, double def, double min, double max,
                       int strict) {
  const char *v = raw(name);
  if (!v) return def;
  char *end = NULL;
  double x = strtod(v, &end);
  if (end == v || !only_space(end) || !isfinite(x)) {
    warn(name, v, "is not a number; using the default");
    return def;
  }
  if (x < min || x > max) {
    if (strict) {
      warn(name, v, "is out of range; using the default");
      return def;
    }
    warn(name, v, "is out of range; clamped");
    return x < min ? min : max;
  }
  return x;
}
double jo_env_double(const char *n, double d, double lo, double hi) {
  return dbl_impl(n, d, lo, hi, 0);
}
double jo_env_double_strict(const char *n, double d, double lo, double hi) {
  return dbl_impl(n, d, lo, hi, 1);
}

int jo_env_bool(const char *name, int def) {
  const char *v = raw(name);
  if (!v) return def;
  static const char *const yes[] = {"1", "true", "yes", "on", "y", "t", NULL};
  static const char *const no[]  = {"0", "false", "no", "off", "n", "f", NULL};
  char buf[16];
  size_t n = strlen(v);
  while (n && isspace((unsigned char)v[n - 1])) n--;
  while (n && isspace((unsigned char)*v)) { v++; n--; }
  if (n && n < sizeof buf) {
    memcpy(buf, v, n);
    buf[n] = 0;
    for (int i = 0; yes[i]; i++) if (!strcasecmp(buf, yes[i])) return 1;
    for (int i = 0; no[i]; i++)  if (!strcasecmp(buf, no[i]))  return 0;
  }
  warn(name, v, "is not a boolean (1/0/true/false/yes/no/on/off); using the default");
  return def;
}

const char *jo_env_str(const char *name, const char *def) {
  const char *v = raw(name);
  return v ? v : def;
}

/* ---- jo_getenv(): the per-thread credential resolver (declared in
 * source.h) ---- */
#include "../source.h"

/* jo_getenv() and the per-thread credential resolver (see
 * source.h). Thread-local because the dispatcher runs each pivot on its own
 * thread and a resolver belongs to exactly one run: a workspace's key must
 * never be visible to a run on another thread. No database code here — the
 * resolver itself lives in core/osint_dispatch.c. */

static __thread jo_env_resolver_fn g_fn;
static __thread void *g_ctx;

void jo_env_resolver_set(jo_env_resolver_fn fn, void *ctx) {
  g_fn = fn;
  g_ctx = fn ? ctx : NULL;
}

void jo_env_resolver_get(jo_env_resolver_fn *fn, void **ctx) {
  if (fn)  *fn  = g_fn;
  if (ctx) *ctx = g_ctx;
}

static const char *getenv_one(const char *name) {
  if (g_fn) {
    const char *v = g_fn(g_ctx, name);
    if (v) return v;
  }
  return getenv(name);
}

/* One credential, one name (2026-12-11). abuse.ch issues ONE Auth-Key for
 * ThreatFox, URLhaus, MalwareBazaar and the exports, and the tree read it
 * under three spellings: ABUSECH_AUTH_KEY (threatfeeds_world, world_c2_links,
 * HASH_LOOKUP), ABUSE_CH_AUTH_KEY (lib/threatintel.c, IOC_LOOKUP, the -jp
 * collectors), THREATFOX_AUTH_KEY, URLHAUS_AUTH_KEY and MALWAREBAZAAR_AUTH_KEY
 * (older per-product fallbacks). A collector or an hp
 * row's key_env now names the canonical spelling only; a deployment (or a
 * workspace key) saved under an old spelling still resolves, here, in one
 * place, instead of in a hand-rolled fallback chain per collector. Asked only
 * when the canonical name is unset or empty, and each alias goes through the
 * same per-thread resolver first. */
static const struct { const char *canon; const char *alias[5]; } ENV_ALIASES[] = {
  { "ABUSECH_AUTH_KEY", { "ABUSE_CH_AUTH_KEY", "THREATFOX_AUTH_KEY",
                          "URLHAUS_AUTH_KEY", "MALWAREBAZAAR_AUTH_KEY", NULL } },
};

const char *jo_getenv(const char *name) {
  if (!name || !*name) return NULL;
  const char *v = getenv_one(name);
  if (v && *v) return v;
  for (size_t i = 0; i < sizeof ENV_ALIASES / sizeof ENV_ALIASES[0]; i++) {
    if (strcmp(name, ENV_ALIASES[i].canon) != 0) continue;
    for (int k = 0; ENV_ALIASES[i].alias[k]; k++) {
      const char *a = getenv_one(ENV_ALIASES[i].alias[k]);
      if (a && *a) return a;
    }
  }
  return v;
}
