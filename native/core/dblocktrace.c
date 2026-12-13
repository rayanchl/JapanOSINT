/* core/dblocktrace.c — see dblocktrace.h. */
#include "dblocktrace.h"
#include "../lib/joclock.h"
#include "../lib/joenv.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define LT_KEYS 1024
#define LT_KEYLEN 32

typedef struct {
  int ms;                    /* print spans at least this long */
  long long t0, sqlms;       /* span start (0 = not holding), SQL time in it */
  char first[160], key[LT_KEYLEN + 1];
  int nst;
} locktr;

static pthread_mutex_t lt_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { char k[LT_KEYLEN + 1]; long long ms, n, commit_ms; } lt_agg[LT_KEYS];
static int lt_nagg;
static long long lt_sum, lt_n, lt_bw_max, lt_bw5, lt_bw20, lt_nb, lt_last, lt_start;

static void oneline(char *dst, size_t n, const char *src) {
  snprintf(dst, n, "%s", src);
  for (char *q = dst; *q; q++) if (*q == '\n' || *q == '\t' || *q == '"') *q = ' ';
}

static void agg_add(const char *k, long long ms, long long cms) {
  pthread_mutex_lock(&lt_mu);
  int i = 0;
  for (; i < lt_nagg; i++) if (!strncmp(lt_agg[i].k, k, LT_KEYLEN)) break;
  if (i == lt_nagg && lt_nagg < LT_KEYS) {
    oneline(lt_agg[i].k, sizeof lt_agg[i].k, k);
    lt_nagg++;
  }
  if (i < LT_KEYS) { lt_agg[i].ms += ms; lt_agg[i].n++; lt_agg[i].commit_ms += cms; }
  pthread_mutex_unlock(&lt_mu);
}

static void summary(long long now) {
  long long last = __atomic_load_n(&lt_last, __ATOMIC_RELAXED);
  if (now - last < 10000) return;
  if (!__atomic_compare_exchange_n(&lt_last, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
  if (!last) { lt_start = now; return; }
  pthread_mutex_lock(&lt_mu);
  fprintf(stderr, "[dblock-sum] t=%llds txn=%lld hold_ms=%lld begins=%lld begin_wait_max=%lld "
          "begin_wait>5s=%lld begin_wait>20s=%lld\n", (now - lt_start) / 1000,
          lt_n, lt_sum, lt_nb, lt_bw_max, lt_bw5, lt_bw20);
  for (int i = 0; i < lt_nagg; i++)
    if (lt_agg[i].ms > 2000)
      fprintf(stderr, "[dblock-agg] ms=%lld n=%lld commit_ms=%lld key=\"%s\"\n",
              lt_agg[i].ms, lt_agg[i].n, lt_agg[i].commit_ms, lt_agg[i].k);
  pthread_mutex_unlock(&lt_mu);
}

static int on_profile(unsigned t, void *c, void *p, void *x) {
  locktr *L = c;
  if (t == SQLITE_TRACE_CLOSE) { free(L); return 0; }   /* the connection is closing: its context goes with it */
  if (t != SQLITE_TRACE_PROFILE) return 0;
  sqlite3_stmt *st = p;
  long long dur = (long long)(*(sqlite3_int64 *)x / 1000000);
  int writing = sqlite3_txn_state(sqlite3_db_handle(st), NULL) == SQLITE_TXN_WRITE;
  const char *sql = sqlite3_sql(st);
  if (!sql) sql = "?";
  long long now = jo_mono_ms();
  summary(now);

  if (!strncmp(sql, "BEGIN", 5)) {           /* a BEGIN IMMEDIATE's time is its wait */
    __atomic_add_fetch(&lt_nb, 1, __ATOMIC_RELAXED);
    if (dur > 5000)  __atomic_add_fetch(&lt_bw5, 1, __ATOMIC_RELAXED);
    if (dur > 20000) __atomic_add_fetch(&lt_bw20, 1, __ATOMIC_RELAXED);
    long long m = __atomic_load_n(&lt_bw_max, __ATOMIC_RELAXED);
    while (dur > m && !__atomic_compare_exchange_n(&lt_bw_max, &m, dur, 0,
                                                   __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
  }
  if (writing) {                              /* holding, or just took it */
    if (!L->t0) {
      L->t0 = now; L->sqlms = 0; L->nst = 0; L->key[0] = 0;
      snprintf(L->first, sizeof L->first, "%s", sql);
    } else L->sqlms += dur;
    if (!L->key[0] && strncmp(sql, "BEGIN", 5)) snprintf(L->key, sizeof L->key, "%s", sql);
    L->nst++;
    return 0;
  }
  long long held = -1, sqlms = dur;
  const char *first = sql;
  int nst = 1, ac = 0;
  if (L->t0) {                                /* the span just ended */
    held = now - L->t0;
    sqlms = L->sqlms + dur;
    first = L->first;
    nst = L->nst + 1;
    __atomic_add_fetch(&lt_sum, held, __ATOMIC_RELAXED);
    __atomic_add_fetch(&lt_n, 1, __ATOMIC_RELAXED);
    agg_add(L->key[0] ? L->key : "(none)", held, !strncmp(sql, "COMMIT", 6) ? dur : 0);
    L->t0 = 0;
  } else if (!sqlite3_stmt_readonly(st) && strncmp(sql, "PRAGMA", 6)) {
    held = dur;                               /* autocommit: includes its own wait */
    ac = 1;
    char k[LT_KEYLEN + 1];
    snprintf(k, sizeof k, "AC:%s", sql);
    agg_add(k, dur, 0);
  }
  if (held >= 0 && held >= L->ms) {
    char a[161], b[161];
    oneline(a, sizeof a, first);
    oneline(b, sizeof b, sql);
    fprintf(stderr, "[dblock] held_ms=%lld sql_ms=%lld autocommit_incl_wait=%d tid=%ld "
            "stmts=%d first=\"%s\" last=\"%s\"\n",
            held, sqlms, ac, (long)syscall(SYS_gettid), nst, a, b);
  }
  return 0;
}

int dblocktrace_make(dblocktrace_fn *fn, void **ctx) {
  const char *e = jo_env_str("JO_DB_LOCK_TRACE_MS", NULL);
  if (!fn || !ctx || !e || !*e) return 0;
  /* One small block per connection, freed by the SQLITE_TRACE_CLOSE event
   * sqlite3_close sends (SQLite gives a trace callback no other destructor). */
  locktr *L = calloc(1, sizeof *L);
  if (!L) return 0;
  int ms = atoi(e);
  L->ms = ms < 0 ? 0 : ms;
  *fn = on_profile;
  *ctx = L;
  return 1;
}

void dblocktrace_install(sqlite3 *h) {
  dblocktrace_fn fn;
  void *ctx;
  if (h && dblocktrace_make(&fn, &ctx))
    sqlite3_trace_v2(h, SQLITE_TRACE_PROFILE | SQLITE_TRACE_CLOSE, fn, ctx);
}

void dblocktrace_totals(long long *txn, long long *hold_ms) {
  if (txn) *txn = __atomic_load_n(&lt_n, __ATOMIC_RELAXED);
  if (hold_ms) *hold_ms = __atomic_load_n(&lt_sum, __ATOMIC_RELAXED);
}
