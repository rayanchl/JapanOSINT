#include "operatorgate.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdlib.h>

/* ── requirePlatformOperator ──────────────────────────────────────────── */
static int csv_has(const char *csv, const char *needle, int lower) {
  if (!csv || !*csv || !needle || !*needle) return 0;
  char buf[4096]; snprintf(buf, sizeof buf, "%s", csv);
  /* strtok_r: this is an AUTHORIZATION check running on the HTTP thread while
   * collector threads tokenize concurrently. Sharing strtok's global cursor
   * meant a concurrent call could corrupt the operator-list walk. */
  char *save = NULL;
  for (char *p = strtok_r(buf, ",", &save); p; p = strtok_r(NULL, ",", &save)) {
    while (*p == ' ' || *p == '\t') p++;
    size_t n = strlen(p);
    while (n && (p[n-1]==' '||p[n-1]=='\t')) p[--n]=0;
    if (!*p) continue;
    if (lower) { for (char *q=p; *q; q++) *q=tolower((unsigned char)*q); }
    if (strcmp(p, needle) == 0) return 1;
  }
  return 0;
}
/* Operators are recognised by USER ID only (owner's decision 2026-12-12).
 * `sub` is the identity provider's own subject identifier: a sign-up cannot
 * choose it. The former e-mail arm (PLATFORM_OPERATOR_EMAILS) matched a claim
 * whose "verified" flag Supabase mirrors in user-writable `user_metadata`, so
 * it is gone: a deployment that still sets only that variable has NO operator
 * (-1403, "not configured"), and the first check that meets it says so on
 * stderr. There is no break-glass token either; with the identity provider
 * down, nobody is an operator until it is back. */
int opgate_check(const auth_user *u) {
  if (!u || !u->id[0]) return -401;
  const char *em = getenv("PLATFORM_OPERATOR_EMAILS");
  if (em && *em) {
    static int warned;
    if (!__atomic_exchange_n(&warned, 1, __ATOMIC_RELAXED))
      fprintf(stderr, "[operator] PLATFORM_OPERATOR_EMAILS is set but no longer "
                      "read (operators by id only since 2026-12-12): list the "
                      "operators' user ids in PLATFORM_OPERATOR_IDS\n");
  }
  const char *id = getenv("PLATFORM_OPERATOR_IDS");
  if (!id || !*id) return -403 - 1000;         /* not configured */
  if (csv_has(id, u->id, 0)) return 0;
  return -403;
}

/* ── /api/db ──────────────────────────────────────────────────────────── */
