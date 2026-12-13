/* core/reqcancel.c — see reqcancel.h. */
#include "reqcancel.h"
#include "hostgate.h"
#include <pthread.h>
#include <stdlib.h>

typedef struct rc_tok {
  unsigned long cid;
  volatile int fired;
  struct rc_tok *next;
} rc_tok;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static rc_tok *g_live;
static long long g_fired_total;

/* Connection ids that closed recently. A worker binds on its own thread, a
 * moment after the loop spawned it, so a close can land in between; mongoose
 * ids only ever increase, so an id found here is that same connection. */
#define RC_RECENT 128
static unsigned long g_recent[RC_RECENT];
static unsigned g_recent_n;

static __thread rc_tok *t_tok;

void reqcancel_bind(unsigned long cid) {
  if (t_tok) reqcancel_unbind();
  if (!cid) return;
  rc_tok *t = calloc(1, sizeof *t);
  if (!t) return;                       /* unbound: the work simply runs out */
  t->cid = cid;
  pthread_mutex_lock(&g_mu);
  unsigned n = g_recent_n < RC_RECENT ? g_recent_n : RC_RECENT;
  for (unsigned i = 0; i < n; i++)
    if (g_recent[i] == cid) { t->fired = 1; g_fired_total++; break; }
  t->next = g_live;
  g_live = t;
  pthread_mutex_unlock(&g_mu);
  t_tok = t;
  hostgate_set_cancel(&t->fired);
}

void reqcancel_unbind(void) {
  rc_tok *t = t_tok;
  if (!t) return;
  hostgate_set_cancel(NULL);
  t_tok = NULL;
  pthread_mutex_lock(&g_mu);
  for (rc_tok **p = &g_live; *p; p = &(*p)->next)
    if (*p == t) { *p = t->next; break; }
  pthread_mutex_unlock(&g_mu);
  free(t);
}

void reqcancel_fire(unsigned long cid) {
  if (!cid) return;
  pthread_mutex_lock(&g_mu);
  g_recent[g_recent_n++ % RC_RECENT] = cid;
  if (g_recent_n >= 2 * RC_RECENT) g_recent_n -= RC_RECENT;   /* keep "full" */
  for (rc_tok *t = g_live; t; t = t->next)
    if (t->cid == cid && !t->fired) {
      __atomic_store_n((int *)&t->fired, 1, __ATOMIC_RELEASE);
      g_fired_total++;
    }
  pthread_mutex_unlock(&g_mu);
}

int reqcancel_cancelled(void) {
  rc_tok *t = t_tok;
  return t && __atomic_load_n((int *)&t->fired, __ATOMIC_ACQUIRE);
}

long long reqcancel_fired_total(void) {
  pthread_mutex_lock(&g_mu);
  long long n = g_fired_total;
  pthread_mutex_unlock(&g_mu);
  return n;
}
