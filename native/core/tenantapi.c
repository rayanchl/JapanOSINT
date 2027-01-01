#include "tenantapi.h"
#include "audit.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <pthread.h>

static const char *ctext(sqlite3_stmt *s, int i) {
  return sqlite3_column_type(s, i) == SQLITE_NULL
           ? NULL : (const char *)sqlite3_column_text(s, i);
}
static void add_str_or_null(cJSON *o, const char *k, const char *v) {
  cJSON_AddItemToObject(o, k, v ? cJSON_CreateString(v) : cJSON_CreateNull());
}

/* RFC-4122 v4 UUID (values need only be valid+unique, not Node-identical). */
static void uuid4(char out[37]) {
  unsigned char b[16];
  RAND_bytes(b, 16);
  b[6] = (b[6] & 0x0F) | 0x40;
  b[8] = (b[8] & 0x3F) | 0x80;
  snprintf(out, 37,
    "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
    b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],
    b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]);
}

/* slugify(email) === middleware/tenant.js: lower, drop @…, [^a-z0-9]+→-,
 * trim -, cap 40, fallback "user"; on tenants.slug collision append -<6hex>. */
static void slugify(sqlite3 *h, const char *email, char *out, size_t cap) {
  char base[64]; size_t bi = 0;
  int prev_dash = 0;
  for (const char *p = email ? email : "user"; *p && bi < sizeof base - 1; p++) {
    char c = *p;
    if (c == '@') break;
    if (c >= 'A' && c <= 'Z') c += 32;
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      base[bi++] = c; prev_dash = 0;
    } else if (!prev_dash) {
      base[bi++] = '-'; prev_dash = 1;
    }
  }
  base[bi] = 0;
  /* trim leading/trailing '-' */
  char *s = base; while (*s == '-') s++;
  size_t sl = strlen(s); while (sl && s[sl-1] == '-') s[--sl] = 0;
  if (sl > 40) { s[40] = 0; sl = 40; }
  if (!*s) { s = (char *)"user"; }

  sqlite3_stmt *st;
  int taken = 0;
  if (sqlite3_prepare_v2(h, "SELECT 1 FROM tenants WHERE slug=?1", -1, &st, NULL)
      == SQLITE_OK) {
    sqlite3_bind_text(st, 1, s, -1, SQLITE_TRANSIENT);
    taken = sqlite3_step(st) == SQLITE_ROW;
  }
  sqlite3_finalize(st);
  if (!taken) { snprintf(out, cap, "%s", s); return; }
  char u[37]; uuid4(u); u[6] = 0;
  snprintf(out, cap, "%s-%s", s, u);
}

/* users.email is refreshed from the token on every login, but `users` carries
 * no verified flag, so which addresses an account has PROVEN is recorded here:
 * one row per (account, address) the first time a token carried that address
 * with email_verified. Created lazily — the schema file is not this module's. */
static void verified_table(sqlite3 *h) {
  sqlite3_exec(h, "CREATE TABLE IF NOT EXISTS user_verified_emails ("
               "user_id TEXT NOT NULL, email TEXT NOT NULL, "
               "PRIMARY KEY(user_id,email))", NULL, NULL, NULL);
}
static int email_is_verified(sqlite3 *h, const char *user_id, const char *mail) {
  sqlite3_stmt *st; int ok = 0;
  verified_table(h);
  if (sqlite3_prepare_v2(h, "SELECT 1 FROM user_verified_emails "
        "WHERE user_id=?1 AND email=lower(?2)", -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, user_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, mail, -1, SQLITE_TRANSIENT);
    ok = sqlite3_step(st) == SQLITE_ROW;
  }
  sqlite3_finalize(st);
  return ok;
}
static void record_verified_email(sqlite3 *h, const char *user_id, const char *mail) {
  if (email_is_verified(h, user_id, mail)) return;      /* no write per request */
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(h, "INSERT OR IGNORE INTO user_verified_emails "
        "(user_id,email) VALUES (?1,lower(?2))", -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, user_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, mail, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
  }
  sqlite3_finalize(st);
}

/* ---- personal workspaces ---------------------------------------------
 *
 * tenant_resolve() gives every first-time user a workspace of their own and
 * makes them its `owner`, so "owner" proves nothing about a platform-level
 * resource: any account can mint one. `tenants.personal` marks those
 * auto-provisioned rows. The column is added lazily (the schema file is not
 * this module's) and existing rows are backfilled by the one name the
 * provisioner has always used ("<email>'s workspace"). A workspace is treated
 * as personal while the flag is set AND it still has a single member: once a
 * second person joins it is a team workspace, whoever created it. */
static pthread_mutex_t g_personal_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_personal_ready;

static int tenants_has_personal(sqlite3 *h) {
  sqlite3_stmt *st; int has = 0;
  if (sqlite3_prepare_v2(h, "PRAGMA table_info(tenants)", -1, &st, NULL) != SQLITE_OK)
    return 0;
  while (sqlite3_step(st) == SQLITE_ROW) {
    const char *n = (const char *)sqlite3_column_text(st, 1);
    if (n && !strcmp(n, "personal")) { has = 1; break; }
  }
  sqlite3_finalize(st);
  return has;
}

static int ensure_personal_column(db_handle *db) {
  int ok;
  pthread_mutex_lock(&g_personal_mu);
  if (g_personal_ready) { pthread_mutex_unlock(&g_personal_mu); return 1; }
  ok = tenants_has_personal(db->h);
  if (!ok) {
    char *em = NULL;
    sqlite3_exec(db->h, "ALTER TABLE tenants ADD COLUMN personal "
                        "INTEGER NOT NULL DEFAULT 0", NULL, NULL, &em);
    sqlite3_free(em);
    ok = tenants_has_personal(db->h);
    if (ok)
      sqlite3_exec(db->h, "UPDATE tenants SET personal=1 "
                          "WHERE name LIKE '%''s workspace'", NULL, NULL, NULL);
  }
  if (ok) g_personal_ready = 1;
  pthread_mutex_unlock(&g_personal_mu);
  return ok;
}

int tenant_is_personal(db_handle *db, const char *tenant_id) {
  if (!db || !db->h || !tenant_id || !*tenant_id) return 1;      /* fail closed */
  if (!ensure_personal_column(db)) return 1;
  sqlite3_stmt *st; int personal = 1;
  if (sqlite3_prepare_v2(db->h,
        "SELECT t.personal, (SELECT COUNT(*) FROM memberships m "
        "WHERE m.tenant_id=t.id) FROM tenants t WHERE t.id=?1",
        -1, &st, NULL) != SQLITE_OK) return 1;
  sqlite3_bind_text(st, 1, tenant_id, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(st) == SQLITE_ROW)
    personal = sqlite3_column_int(st, 0) != 0 && sqlite3_column_int(st, 1) <= 1;
  sqlite3_finalize(st);
  return personal;
}

/* ---- per-request memo ---------------------------------------------------
 *
 * The HTTP layer enforces a route's gate before the handler runs, and most
 * handlers then resolve the same workspace again. tenant_resolve() writes (it
 * provisions, and refreshes the token's email), so doing it twice per request
 * is waste. Between tenant_resolve_scope_begin() and the next begin, on THIS
 * thread, a successful resolution for the same (user, X-Tenant-Id) is returned
 * from memory. Outside a scope — every worker thread, every test — nothing is
 * cached and the behaviour is exactly what it was. */
static __thread int  t_scope;
static __thread int  t_memo_ok;
static __thread char t_memo_uid[128];
static __thread char t_memo_xt[128];
static __thread int  t_memo_len;      /* strict and lenient answers differ */
static __thread tenant_ctx t_memo_ctx;

void tenant_resolve_scope_begin(void) { t_scope = 1; t_memo_ok = 0; }
void tenant_resolve_scope_end(void)   { t_scope = 0; t_memo_ok = 0; }

static int tenant_resolve_uncached(db_handle *db, const auth_user *u,
                                   const char *x_tenant_id, tenant_ctx *out,
                                   int lenient);

static int resolve_impl(db_handle *db, const auth_user *u,
                        const char *x_tenant_id, tenant_ctx *out,
                        int lenient) {
  if (!u || !u->id[0]) return -401;
  const char *xt = x_tenant_id ? x_tenant_id : "";
  if (t_scope && t_memo_ok && t_memo_len == lenient &&
      !strcmp(t_memo_uid, u->id) && !strcmp(t_memo_xt, xt)) {
    *out = t_memo_ctx;
    return 0;
  }
  int rc = tenant_resolve_uncached(db, u, x_tenant_id, out, lenient);
  if (t_scope && rc == 0 && strlen(xt) < sizeof t_memo_xt) {
    snprintf(t_memo_uid, sizeof t_memo_uid, "%s", u->id);
    snprintf(t_memo_xt, sizeof t_memo_xt, "%s", xt);
    t_memo_ctx = *out;
    t_memo_len = lenient;
    t_memo_ok = 1;
  }
  return rc;
}

static int tenant_resolve_uncached(db_handle *db, const auth_user *u,
                                   const char *x_tenant_id, tenant_ctx *out,
                                   int lenient) {
  if (!u || !u->id[0]) return -401;
  sqlite3 *h = db->h;
  sqlite3_stmt *st;

  /* ensureUser */
  if (sqlite3_prepare_v2(h,
        "SELECT id,email,display_name FROM users WHERE supabase_user_id=?1",
        -1, &st, NULL) != SQLITE_OK) return -500;
  sqlite3_bind_text(st, 1, u->id, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(st) != SQLITE_ROW) {
    sqlite3_finalize(st);
    char lid[37]; uuid4(lid);
    char mail[256];
    if (u->email[0]) snprintf(mail, sizeof mail, "%s", u->email);
    else snprintf(mail, sizeof mail, "%s@unknown.local", u->id);
    if (sqlite3_prepare_v2(h,
          "INSERT INTO users (id,supabase_user_id,email) VALUES (?1,?2,?3) "
          "ON CONFLICT(supabase_user_id) DO NOTHING", -1, &st, NULL) != SQLITE_OK)
      return -500;
    sqlite3_bind_text(st, 1, lid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, u->id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, mail, -1, SQLITE_TRANSIENT);
    sqlite3_step(st); sqlite3_finalize(st);
    if (sqlite3_prepare_v2(h,
          "SELECT id,email,display_name FROM users WHERE supabase_user_id=?1",
          -1, &st, NULL) != SQLITE_OK) return -500;
    sqlite3_bind_text(st, 1, u->id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_ROW) { sqlite3_finalize(st); return -500; }
  }
  snprintf(out->user_id, sizeof out->user_id, "%s",
           (const char *)sqlite3_column_text(st, 0));
  snprintf(out->email, sizeof out->email, "%s",
           ctext(st,1) ? (const char *)sqlite3_column_text(st,1) : "");
  const char *dn = ctext(st, 2);
  out->has_display = dn != NULL;
  snprintf(out->display_name, sizeof out->display_name, "%s", dn ? dn : "");
  sqlite3_finalize(st);

  /* The token's own `email` claim is the identity for everything below. The
   * STORED users.email is whatever the first request carried: matching invites
   * against it while trusting THIS token's email_verified flag let an account
   * that signed up unverified as victim@corp, then verified a different
   * address, claim victim@corp's invites. So the stored address is refreshed
   * from the token (API-04), and the invite match uses the claim, which the
   * verified flag is a statement about. */
  extern int auth_email_verified(void);
  const char *claim = u->email[0] ? u->email : NULL;
  if (claim) {
    if (strcasecmp(claim, out->email) != 0) {
      if (sqlite3_prepare_v2(h, "UPDATE users SET email=?1 WHERE id=?2",
            -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, claim, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, out->user_id, -1, SQLITE_TRANSIENT);
        sqlite3_step(st);
      }
      sqlite3_finalize(st);
      snprintf(out->email, sizeof out->email, "%s", claim);
    }
    if (auth_email_verified()) record_verified_email(h, out->user_id, claim);
  }

  /* Claim any pending invites addressed to the (verified) claimed address: a
   * freshly-invited user becomes a member of the inviting workspace on their
   * first authenticated request, and the invite is consumed. Unverified users
   * are not rejected — they simply do not consume the invite, which stays
   * pending until they confirm and come back. Nothing is deleted on that
   * path, so a retry is lossless. auth_email_verified() reads the thread-local
   * auth.c set while verifying THIS request's token. */
  if (claim && auth_email_verified()) {
    char itids[16][64], iroles[16][32]; int nv = 0;
    if (sqlite3_prepare_v2(h,
          "SELECT tenant_id,role FROM tenant_invites WHERE lower(email)=lower(?1)",
          -1, &st, NULL) == SQLITE_OK) {
      sqlite3_bind_text(st, 1, claim, -1, SQLITE_TRANSIENT);
      while (sqlite3_step(st) == SQLITE_ROW && nv < 16) {
        snprintf(itids[nv], sizeof itids[nv], "%s",
                 (const char *)sqlite3_column_text(st, 0));
        snprintf(iroles[nv], sizeof iroles[nv], "%s",
                 (const char *)sqlite3_column_text(st, 1));
        nv++;
      }
    }
    sqlite3_finalize(st);
    int granted[16] = {0};
    for (int i = 0; i < nv; i++) {
      if (sqlite3_prepare_v2(h,
            "INSERT OR IGNORE INTO memberships (user_id,tenant_id,role) "
            "VALUES (?1,?2,?3)", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, out->user_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, itids[i], -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, iroles[i], -1, SQLITE_TRANSIENT);
        granted[i] = sqlite3_step(st) == SQLITE_DONE;
      }
      sqlite3_finalize(st);
    }
    /* Scoped to the tenants actually granted above, not to the email.
     * The read caps at 16 rows; the old DELETE was keyed on email alone, so a
     * user invited to 17+ workspaces was added to 16 of them and ALL 17 invite
     * rows were destroyed — the remainder unrecoverable, with the inviting
     * admin's invite gone from /api/members too. Per-tenant deletes leave the
     * surplus invites in place, and the next sign-in claims the next batch. */
    for (int i = 0; i < nv; i++) {
      if (!granted[i]) continue;      /* keep it: the next sign-in claims it */
      if (sqlite3_prepare_v2(h,
            "DELETE FROM tenant_invites WHERE lower(email)=lower(?1)"
            " AND tenant_id=?2", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, claim, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, itids[i], -1, SQLITE_TRANSIENT);
        sqlite3_step(st);
      }
      sqlite3_finalize(st);
    }
  }

  /* listMemberships; provision personal tenant on first sign-in */
  int has_membership = 0;
  if (sqlite3_prepare_v2(h,
        "SELECT tenant_id,role FROM memberships WHERE user_id=?1 "
        "ORDER BY created_at ASC", -1, &st, NULL) != SQLITE_OK) return -500;
  sqlite3_bind_text(st, 1, out->user_id, -1, SQLITE_TRANSIENT);
  char first_tid[64] = {0}, first_role[32] = {0}, picked_tid[64] = {0},
       picked_role[32] = {0};
  int mrc;
  while ((mrc = sqlite3_step(st)) == SQLITE_ROW) {
    const char *tid = (const char *)sqlite3_column_text(st, 0);
    const char *role = (const char *)sqlite3_column_text(st, 1);
    if (!has_membership) {
      snprintf(first_tid, sizeof first_tid, "%s", tid);
      snprintf(first_role, sizeof first_role, "%s", role);
    }
    if (x_tenant_id && *x_tenant_id && strcmp(tid, x_tenant_id) == 0) {
      snprintf(picked_tid, sizeof picked_tid, "%s", tid);
      snprintf(picked_role, sizeof picked_role, "%s", role);
    }
    has_membership = 1;
  }
  sqlite3_finalize(st);
  /* A read that failed is not "no membership": it must not provision a second
   * personal workspace. */
  if (mrc != SQLITE_DONE) return -500;

  if (!has_membership) {
    char tid[37]; uuid4(tid);
    char slug[160]; slugify(h, out->email, slug, sizeof slug);
    char name[400]; snprintf(name, sizeof name, "%s's workspace", out->email);
    if (sqlite3_prepare_v2(h,
          "INSERT INTO tenants (id,slug,name,plan) VALUES (?1,?2,?3,'free')",
          -1, &st, NULL) != SQLITE_OK) return -500;
    sqlite3_bind_text(st,1,tid,-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(st,2,slug,-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(st,3,name,-1,SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); return -500; }
    sqlite3_finalize(st);
    if (sqlite3_prepare_v2(h,
          "INSERT OR IGNORE INTO memberships (user_id,tenant_id,role) "
          "VALUES (?1,?2,'owner')", -1, &st, NULL) != SQLITE_OK) return -500;
    sqlite3_bind_text(st,1,out->user_id,-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(st,2,tid,-1,SQLITE_TRANSIENT);
    int orc = sqlite3_step(st); sqlite3_finalize(st);
    if (orc != SQLITE_DONE) {          /* no workspace without its owner */
      if (sqlite3_prepare_v2(h, "DELETE FROM tenants WHERE id=?1", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st,1,tid,-1,SQLITE_TRANSIENT);
        sqlite3_step(st);
      }
      sqlite3_finalize(st);
      return -500;
    }
    /* Mark it as the auto-provisioned personal workspace (tenant_is_personal). */
    if (ensure_personal_column(db) &&
        sqlite3_prepare_v2(h, "UPDATE tenants SET personal=1 WHERE id=?1",
                           -1, &st, NULL) == SQLITE_OK) {
      sqlite3_bind_text(st,1,tid,-1,SQLITE_TRANSIENT);
      sqlite3_step(st); sqlite3_finalize(st);
    }
    snprintf(first_tid, sizeof first_tid, "%s", tid);
    snprintf(first_role, sizeof first_role, "owner");
  }


  /* An X-Tenant-Id naming a workspace the caller is NOT a member of used to
   * fall back silently to their FIRST workspace (probed 2026-11-07:
   * `X-Tenant-Id: platform` answered 200 with the operator's own data, and a
   * write aimed at another workspace landed in the personal one). A header
   * the caller cannot use is an error (TENANT_NOT_MEMBER, -403) — except on
   * the lenient path, which GET /api/me alone takes, so a client holding a
   * stale id can learn the workspace it actually has and recover.
   * Provisioning above has already run either way. An ABSENT or empty header
   * keeps the first-workspace pick. */
  if (x_tenant_id && *x_tenant_id && !picked_tid[0] && !lenient)
    return TENANT_NOT_MEMBER;

  const char *use_tid  = picked_tid[0]  ? picked_tid  : first_tid;
  const char *use_role = picked_tid[0]  ? picked_role : first_role;

  if (sqlite3_prepare_v2(h,
        "SELECT id,slug,name,plan,require_sso FROM tenants WHERE id=?1",
        -1, &st, NULL) != SQLITE_OK) return -500;
  sqlite3_bind_text(st, 1, use_tid, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(st) != SQLITE_ROW) { sqlite3_finalize(st); return -500; }
  snprintf(out->tenant_id, sizeof out->tenant_id, "%s",
           (const char *)sqlite3_column_text(st,0));
  snprintf(out->slug, sizeof out->slug, "%s",
           (const char *)sqlite3_column_text(st,1));
  snprintf(out->tname, sizeof out->tname, "%s",
           (const char *)sqlite3_column_text(st,2));
  snprintf(out->plan, sizeof out->plan, "%s",
           (const char *)sqlite3_column_text(st,3));
  out->require_sso = sqlite3_column_int(st,4);
  sqlite3_finalize(st);
  snprintf(out->role, sizeof out->role, "%s", use_role);
  return 0;
}

int tenant_resolve(db_handle *db, const auth_user *u,
                   const char *x_tenant_id, tenant_ctx *out) {
  return resolve_impl(db, u, x_tenant_id, out, 0);
}

int tenant_resolve_lenient(db_handle *db, const auth_user *u,
                           const char *x_tenant_id, tenant_ctx *out) {
  return resolve_impl(db, u, x_tenant_id, out, 1);
}

char *tenantapi_me(db_handle *db, const tenant_ctx *t) {
  cJSON *user = cJSON_CreateObject();
  cJSON_AddStringToObject(user, "id", t->user_id);
  cJSON_AddStringToObject(user, "email", t->email);
  cJSON_AddItemToObject(user, "display_name",
    t->has_display ? cJSON_CreateString(t->display_name) : cJSON_CreateNull());

  cJSON *tn = cJSON_CreateObject();
  cJSON_AddStringToObject(tn, "id", t->tenant_id);
  cJSON_AddStringToObject(tn, "slug", t->slug);
  cJSON_AddStringToObject(tn, "name", t->tname);
  cJSON_AddStringToObject(tn, "plan", t->plan);
  cJSON_AddItemToObject(tn, "role",
    t->role[0] ? cJSON_CreateString(t->role) : cJSON_CreateNull());

  cJSON *ms = cJSON_CreateArray();
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(db->h,
        "SELECT t.id,t.slug,t.name,t.plan,m.role FROM memberships m "
        "JOIN tenants t ON t.id=m.tenant_id WHERE m.user_id=?1 "
        "ORDER BY m.created_at ASC", -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, t->user_id, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
      cJSON *r = cJSON_CreateObject();
      cJSON_AddStringToObject(r, "id",   (const char *)sqlite3_column_text(st,0));
      cJSON_AddStringToObject(r, "slug", (const char *)sqlite3_column_text(st,1));
      cJSON_AddStringToObject(r, "name", (const char *)sqlite3_column_text(st,2));
      cJSON_AddStringToObject(r, "plan", (const char *)sqlite3_column_text(st,3));
      cJSON_AddStringToObject(r, "role", (const char *)sqlite3_column_text(st,4));
      cJSON_AddItemToArray(ms, r);
    }
  }
  sqlite3_finalize(st);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "user", user);
  cJSON_AddItemToObject(o, "tenant", tn);
  cJSON_AddItemToObject(o, "memberships", ms);
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}

char *tenantapi_audit_list(db_handle *db, const char *tenant_id,
                           int limit, int offset) {
  int lim = limit; if (lim < 1) lim = 1; if (lim > 500) lim = 500;
  if (offset < 0) offset = 0;
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
        "SELECT id,user_id,action,target,ts,ip,ua,prev_hash,row_hash,chain_seq "
        "FROM audit_events WHERE tenant_id=?1 "
        "ORDER BY chain_seq DESC LIMIT ?2 OFFSET ?3", -1, &s, NULL) != SQLITE_OK)
    return NULL;
  sqlite3_bind_text(s, 1, tenant_id, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(s, 2, lim);
  sqlite3_bind_int(s, 3, offset);
  static const char *K[] = {"id","user_id","action","target","ts","ip","ua",
                            "prev_hash","row_hash","chain_seq"};
  cJSON *arr = cJSON_CreateArray();
  int count = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    cJSON *r = cJSON_CreateObject();
    for (int i = 0; i < 10; i++) {
      if (sqlite3_column_type(s, i) == SQLITE_NULL)
        cJSON_AddNullToObject(r, K[i]);
      else if (i == 9)
        cJSON_AddNumberToObject(r, K[i], (double)sqlite3_column_int64(s, i));
      else
        cJSON_AddStringToObject(r, K[i],
          (const char *)sqlite3_column_text(s, i));
    }
    cJSON_AddItemToArray(arr, r);
    count++;
  }
  sqlite3_finalize(s);

  cJSON *page = cJSON_CreateObject();
  cJSON_AddNumberToObject(page, "limit", lim);
  cJSON_AddNumberToObject(page, "offset", offset);
  cJSON_AddNumberToObject(page, "count", count);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "data", arr);
  cJSON_AddItemToObject(o, "page", page);
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}

/* See tenantapi.h. Pure, so the gate is unit-testable without the router. */
int tenantapi_audit_chain(const char *scope, int is_operator,
                          const char *tenant_id, const char **chain) {
  if (chain) *chain = NULL;
  if (!scope || !*scope || !strcmp(scope, "workspace")) {
    if (chain) *chain = tenant_id;
    return 0;
  }
  if (!strcmp(scope, TENANTAPI_PLATFORM_CHAIN)) {
    if (!is_operator) return 403;
    if (chain) *chain = TENANTAPI_PLATFORM_CHAIN;
    return 0;
  }
  return 400;
}

/* ── auditChain.verifyAuditChain ──────────────────────────────────────────
 * Re-walks the tenant's chain with audit_row_hash() (core/audit.c), the same
 * function audit_write() chains with. Rows with no row_hash — written before
 * the writer chained, or kept unchained because the tail could not be locked —
 * cannot be verified, and are COUNTED in the reply ("unchained") rather than
 * passed over: a verifier that skips what it cannot check and says ok:true is
 * how this answered "ok" over zero rows for every tenant.
 *
 * "ok" covers alteration, insertion and removal INSIDE the chain. It cannot
 * see the newest rows being deleted: the reply's "tip" (last row_hash) and
 * "count" are what an operator records elsewhere to notice that. */
static long count_unchained(sqlite3 *h, const char *tenant_id) {
  sqlite3_stmt *s; long n = 0;
  if (sqlite3_prepare_v2(h,
        "SELECT COUNT(*) FROM audit_events WHERE tenant_id=?1 "
        "AND row_hash IS NULL", -1, &s, NULL) != SQLITE_OK) return -1;
  sqlite3_bind_text(s, 1, tenant_id, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW) n = (long)sqlite3_column_int64(s, 0);
  else n = -1;
  sqlite3_finalize(s);
  return n;
}

/* Walks the WHOLE chain, streamed. It used to materialise the oldest 100,000
 * rows (`LIMIT 100000`) and answer ok:true over them, so tampering past the
 * 100,000th row was invisible and the answer did not say it had stopped —
 * the one check an operator reaches for when something looks wrong reporting
 * a partial reading as a clean one. Streaming needs only the previous row's
 * hash, so memory is constant at any length; the route runs on a worker
 * (core/httpd.c) so a long walk never holds the event loop. */
char *tenantapi_audit_verify(db_handle *db, const char *tenant_id) {
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(db->h,
        "SELECT id,tenant_id,user_id,action,target,payload_json,ts,ip,ua,"
        "prev_hash,row_hash,chain_seq FROM audit_events "
        "WHERE tenant_id=?1 AND row_hash IS NOT NULL "
        "ORDER BY chain_seq ASC", -1, &s, NULL) != SQLITE_OK)
    return NULL;
  sqlite3_bind_text(s, 1, tenant_id, -1, SQLITE_TRANSIENT);

  #define COL(idx) ((const char *)sqlite3_column_text(s, idx))
  /* Keyed or not (core/audit.h). With a key in force a row verifies under the
   * HMAC; a row that only verifies under the plain hash is one written before
   * the key existed, which is legitimate ONLY ahead of the first keyed row.
   * After it, an unkeyed row is what a rewrite without the key looks like. */
  const int key_state = audit_chain_key_state(NULL);
  const int keyed = key_state == AUDIT_KEY_SET;
  long keyed_rows = 0, unkeyed_rows = 0;
  char expected_prev[80] = "GENESIS";
  long expected_seq = 1, n = 0, broken = -1;
  const char *reason = NULL; char rbuf[96];
  char *broken_id = NULL;
  int rc;
  while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
    if (broken >= 0) { n++; continue; }      /* count = every chained row */
    long seq = (long)sqlite3_column_int64(s, 11);
    const char *ph = COL(9), *rhs = COL(10);
    if (seq != expected_seq) {
      snprintf(rbuf, sizeof rbuf, "chain_seq gap (expected %ld, got %ld)",
               expected_seq, seq);
      reason = rbuf;
    } else if (strcmp(ph ? ph : "", expected_prev) != 0) {
      reason = "prev_hash linkage mismatch (row inserted/removed)";
    } else {
      char rh[65];
      int match = 0;
      if (keyed && audit_row_hash_keyed(COL(0), COL(1), COL(2), COL(3), COL(4),
                     COL(5), COL(6), COL(7), COL(8), ph, seq, rh) &&
          strcmp(rh, rhs ? rhs : "") == 0) { match = 1; keyed_rows++; }
      if (!match) {
        audit_row_hash_unkeyed(COL(0), COL(1), COL(2), COL(3), COL(4), COL(5),
                               COL(6), COL(7), COL(8), ph, seq, rh);
        /* Without the key in force a keyed row cannot be told from an
         * altered one; the reply says both are possible rather than guess. */
        if (strcmp(rh, rhs ? rhs : "") != 0)
          reason = keyed ? "row_hash mismatch (row altered)"
                         : "row_hash mismatch (row altered, or written under "
                           "a chain key this server does not have)";
        else if (keyed_rows > 0)
          reason = "unkeyed row after a keyed row (rewritten without the chain key)";
        else unkeyed_rows++;
      }
    }
    if (reason) {
      broken = n;
      broken_id = COL(0) ? strdup(COL(0)) : NULL;
      n++;
      continue;
    }
    snprintf(expected_prev, sizeof expected_prev, "%s", rhs ? rhs : "");
    expected_seq += 1;
    n++;
  }
  #undef COL
  /* A step that failed mid-walk is not a clean chain: say it was unreadable. */
  int read_error = rc != SQLITE_DONE;
  sqlite3_finalize(s);
  if (read_error) { free(broken_id); return NULL; }

  cJSON *o = cJSON_CreateObject();
  /* What kind of proof this answer is. An unkeyed chain is disclosed as one in
   * every reply, never passed off as the stronger thing. */
  cJSON_AddBoolToObject(o, "keyed", keyed);
  cJSON_AddNumberToObject(o, "keyed_rows", (double)keyed_rows);
  cJSON_AddNumberToObject(o, "unkeyed_rows", (double)unkeyed_rows);
  if (!keyed)
    cJSON_AddStringToObject(o, "integrity_note",
      key_state == AUDIT_KEY_TOO_SHORT
        ? AUDIT_HMAC_KEY_ENV " is set but too short and is not used: this is "
          "an unkeyed hash chain, which anyone able to write the database can "
          "recompute after an edit"
        : AUDIT_HMAC_KEY_ENV " is not set: this is an unkeyed hash chain, "
          "which anyone able to write the database can recompute after an edit");
  else if (unkeyed_rows > 0)
    cJSON_AddStringToObject(o, "integrity_note",
      "the oldest rows predate the chain key and are protected only by the "
      "unkeyed hash");
  long unchained = count_unchained(db->h, tenant_id);
  if (unchained < 0) cJSON_AddNullToObject(o, "unchained");    /* unmeasured */
  else cJSON_AddNumberToObject(o, "unchained", (double)unchained);
  if (broken >= 0) {
    cJSON_AddBoolToObject(o, "ok", 0);
    cJSON_AddNumberToObject(o, "count", (double)n);
    cJSON_AddNumberToObject(o, "brokenAt", (double)broken);
    add_str_or_null(o, "brokenId", broken_id);
    cJSON_AddStringToObject(o, "reason", reason);
  } else {
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddNumberToObject(o, "count", (double)n);
    cJSON_AddItemToObject(o, "tip",
      strcmp(expected_prev, "GENESIS") == 0 ? cJSON_CreateNull()
                                            : cJSON_CreateString(expected_prev));
  }
  free(broken_id);
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}

/* ── /api/members — member roster + pending-invite management ───────────────
 * Tenant-scoped; writes require owner/admin role in the active tenant (NOT
 * the platform-operator gate). Routes (seg/act = path tail after
 * /api/members/, parsed in httpd.c):
 *   GET    (seg="")              → { members:[…], invites:[…] }
 *   POST   invite                → invite by email (or add now if user exists)
 *   PATCH  :userId/role          → change a member's role
 *   DELETE :userId               → remove a member
 *   DELETE invite/:id            → revoke a pending invite                  */

static int member_can_manage(const tenant_ctx *t) {
  return strcmp(t->role, "owner") == 0 || strcmp(t->role, "admin") == 0;
}
static int valid_role(const char *r) {
  return r && (!strcmp(r,"owner") || !strcmp(r,"admin") ||
               !strcmp(r,"analyst") || !strcmp(r,"viewer"));
}
/* Only an owner may create another owner.
 *
 * member_can_manage() lets admins run every membership route, and valid_role()
 * accepts "owner" — so without this an admin could PATCH their OWN membership
 * to owner (or invite a second account as owner) and then demote the original
 * owner, because the last-owner guard only fires when the TARGET is currently
 * an owner. That is a full workspace takeover from the lower of the two
 * privileged roles, and owner is a real boundary: keysapi.c reserves the
 * credential write-policy to it. Granting a role you do not hold is the one
 * thing role management must refuse. */
static int may_grant_role(const tenant_ctx *t, const char *role) {
  return strcmp(role, "owner") != 0 || strcmp(t->role, "owner") == 0;
}
static char *merr(int *status, int code, const char *msg) {
  *status = code;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", msg);
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}
static char *mok(int *status, int code, cJSON *o) {
  *status = code;
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}
/* Through the shared chained writer (core/audit.c). This used to be its own
 * raw INSERT that left row_hash/chain_seq NULL, so member and invite changes —
 * the events a tenant most needs tamper evidence for — were outside the chain. */
static void member_audit(sqlite3 *h, const tenant_ctx *t, const char *action,
                         const char *target, const char *payload_json) {
  db_handle d = { h };
  audit_write(&d, t->tenant_id, t->user_id, action, target, payload_json);
}
/* Count owners in the active tenant — used to block losing the last owner. */
static int owner_count(sqlite3 *h, const char *tenant_id) {
  sqlite3_stmt *s; int n = 0;
  if (sqlite3_prepare_v2(h,
        "SELECT COUNT(*) FROM memberships WHERE tenant_id=?1 AND role='owner'",
        -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, tenant_id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int(s, 0);
  }
  sqlite3_finalize(s);
  return n;
}
/* Current role of a member, or NULL if not a member (buf must be ≥32). */
static const char *member_role(sqlite3 *h, const char *tenant_id,
                               const char *user_id, char *buf) {
  sqlite3_stmt *s; const char *out = NULL;
  if (sqlite3_prepare_v2(h,
        "SELECT role FROM memberships WHERE tenant_id=?1 AND user_id=?2",
        -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, tenant_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, user_id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) {
      snprintf(buf, 32, "%s", (const char *)sqlite3_column_text(s, 0));
      out = buf;
    }
  }
  sqlite3_finalize(s);
  return out;
}

char *tenantapi_members(db_handle *db, const tenant_ctx *t,
                        const char *method, const char *seg,
                        const char *act, const char *body, int *status) {
  sqlite3 *h = db->h;

  /* GET /api/members — roster + pending invites (any member may read) */
  if (!seg[0] && strcmp(method, "GET") == 0) {
    cJSON *members = cJSON_CreateArray();
    sqlite3_stmt *s;
    if (sqlite3_prepare_v2(h,
          "SELECT u.id,u.email,m.role FROM memberships m JOIN users u "
          "ON u.id=m.user_id WHERE m.tenant_id=?1 ORDER BY m.created_at ASC",
          -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, t->tenant_id, -1, SQLITE_TRANSIENT);
      while (sqlite3_step(s) == SQLITE_ROW) {
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "user_id", (const char *)sqlite3_column_text(s,0));
        cJSON_AddStringToObject(r, "email",   (const char *)sqlite3_column_text(s,1));
        cJSON_AddStringToObject(r, "role",    (const char *)sqlite3_column_text(s,2));
        cJSON_AddItemToArray(members, r);
      }
    }
    sqlite3_finalize(s);
    cJSON *invites = cJSON_CreateArray();
    if (sqlite3_prepare_v2(h,
          "SELECT id,email,role,created_at FROM tenant_invites "
          "WHERE tenant_id=?1 ORDER BY created_at ASC", -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, t->tenant_id, -1, SQLITE_TRANSIENT);
      while (sqlite3_step(s) == SQLITE_ROW) {
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "id",         (const char *)sqlite3_column_text(s,0));
        cJSON_AddStringToObject(r, "email",      (const char *)sqlite3_column_text(s,1));
        cJSON_AddStringToObject(r, "role",       (const char *)sqlite3_column_text(s,2));
        cJSON_AddStringToObject(r, "created_at", (const char *)sqlite3_column_text(s,3));
        cJSON_AddItemToArray(invites, r);
      }
    }
    sqlite3_finalize(s);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemToObject(o, "members", members);
    cJSON_AddItemToObject(o, "invites", invites);
    return mok(status, 200, o);
  }

  /* All remaining routes mutate membership → owner/admin only. */
  if (!member_can_manage(t))
    return merr(status, 403, "Workspace owner or admin role required");

  /* POST /api/members/invite { email, role } */
  if (strcmp(seg, "invite") == 0 && !act[0] && strcmp(method, "POST") == 0) {
    cJSON *jb = (body && *body) ? cJSON_Parse(body) : NULL;
    cJSON *je = jb ? cJSON_GetObjectItem(jb, "email") : NULL;
    cJSON *jr = jb ? cJSON_GetObjectItem(jb, "role") : NULL;
    const char *em = (je && cJSON_IsString(je)) ? je->valuestring : NULL;
    const char *role = (jr && cJSON_IsString(jr)) ? jr->valuestring : "analyst";
    if (!em || !strchr(em, '@')) { if (jb) cJSON_Delete(jb);
      return merr(status, 400, "valid email required"); }
    if (!valid_role(role)) { if (jb) cJSON_Delete(jb);
      return merr(status, 400, "invalid role"); }
    if (!may_grant_role(t, role)) { if (jb) cJSON_Delete(jb);
      return merr(status, 403, "only a workspace owner can grant the owner role"); }
    char mail[256]; int mi = 0;
    for (const char *p = em; *p && mi < 255; p++) mail[mi++] = (char)tolower((unsigned char)*p);
    mail[mi] = 0;

    /* Already a user? Add membership immediately rather than queue an invite. */
    sqlite3_stmt *s; char existing_uid[64] = {0};
    /* Only an account that has PROVEN the address (a token carrying it with
     * email_verified) is added at once; a squatter who merely claimed it is
     * not, and the invite is queued for the verified sign-in to claim. */
    verified_table(h);
    if (sqlite3_prepare_v2(h,
          "SELECT u.id FROM users u JOIN user_verified_emails v "
          "ON v.user_id=u.id AND v.email=?1 WHERE lower(u.email)=?1 "
          "ORDER BY u.created_at ASC LIMIT 1",
          -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, mail, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(s) == SQLITE_ROW)
        snprintf(existing_uid, sizeof existing_uid, "%s",
                 (const char *)sqlite3_column_text(s, 0));
    }
    sqlite3_finalize(s);

    cJSON *o = cJSON_CreateObject();
    if (existing_uid[0]) {
      char rb[32];
      if (member_role(h, t->tenant_id, existing_uid, rb)) {
        if (jb) cJSON_Delete(jb);
        cJSON_AddBoolToObject(o, "ok", 1);
        cJSON_AddStringToObject(o, "status", "already_member");
        return mok(status, 200, o);
      }
      if (sqlite3_prepare_v2(h,
            "INSERT OR IGNORE INTO memberships (user_id,tenant_id,role) "
            "VALUES (?1,?2,?3)", -1, &s, NULL) == SQLITE_OK) {
        sqlite3_bind_text(s, 1, existing_uid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(s, 2, t->tenant_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(s, 3, role, -1, SQLITE_TRANSIENT);
        sqlite3_step(s);
      }
      sqlite3_finalize(s);
      member_audit(h, t, "member.add", mail, NULL);
      cJSON_AddBoolToObject(o, "ok", 1);
      cJSON_AddStringToObject(o, "status", "added");
      cJSON_AddStringToObject(o, "user_id", existing_uid);
      cJSON_AddStringToObject(o, "role", role);
      if (jb) cJSON_Delete(jb);
      return mok(status, 200, o);
    }

    /* Otherwise queue / refresh a pending invite. */
    char id[37]; uuid4(id);
    if (sqlite3_prepare_v2(h,
          "INSERT INTO tenant_invites (id,tenant_id,email,role,invited_by) "
          "VALUES (?1,?2,?3,?4,?5) ON CONFLICT(tenant_id,email) "
          "DO UPDATE SET role=excluded.role, invited_by=excluded.invited_by",
          -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 2, t->tenant_id, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 3, mail, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 4, role, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 5, t->user_id, -1, SQLITE_TRANSIENT);
      sqlite3_step(s);
    }
    sqlite3_finalize(s);
    member_audit(h, t, "invite.create", mail, NULL);
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "status", "invited");
    cJSON_AddStringToObject(o, "email", mail);
    cJSON_AddStringToObject(o, "role", role);
    if (jb) cJSON_Delete(jb);
    return mok(status, 200, o);
  }

  /* DELETE /api/members/invite/:id — revoke a pending invite */
  if (strcmp(seg, "invite") == 0 && act[0] && strcmp(method, "DELETE") == 0) {
    sqlite3_stmt *s;
    if (sqlite3_prepare_v2(h,
          "DELETE FROM tenant_invites WHERE id=?1 AND tenant_id=?2",
          -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, act, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 2, t->tenant_id, -1, SQLITE_TRANSIENT);
      sqlite3_step(s);
    }
    sqlite3_finalize(s);
    member_audit(h, t, "invite.revoke", act, NULL);
    cJSON *o = cJSON_CreateObject(); cJSON_AddBoolToObject(o, "ok", 1);
    return mok(status, 200, o);
  }

  /* PATCH /api/members/:userId/role { role } */
  if (seg[0] && strcmp(act, "role") == 0 && strcmp(method, "PATCH") == 0) {
    cJSON *jb = (body && *body) ? cJSON_Parse(body) : NULL;
    cJSON *jr = jb ? cJSON_GetObjectItem(jb, "role") : NULL;
    const char *role = (jr && cJSON_IsString(jr)) ? jr->valuestring : NULL;
    if (!valid_role(role)) { if (jb) cJSON_Delete(jb);
      return merr(status, 400, "invalid role"); }
    if (!may_grant_role(t, role)) { if (jb) cJSON_Delete(jb);
      return merr(status, 403, "only a workspace owner can grant the owner role"); }
    char cur[32];
    if (!member_role(h, t->tenant_id, seg, cur)) { if (jb) cJSON_Delete(jb);
      return merr(status, 404, "member not found"); }
    /* Owner is a real boundary: only an owner (or the member themself) may
     * change an owner membership, or an admin could demote the owners. */
    if (strcmp(cur, "owner") == 0 && strcmp(t->role, "owner") != 0 &&
        strcmp(seg, t->user_id) != 0) {
      if (jb) cJSON_Delete(jb);
      return merr(status, 403, "only a workspace owner can change an owner");
    }
    if (strcmp(cur, "owner") == 0 && strcmp(role, "owner") != 0 &&
        owner_count(h, t->tenant_id) <= 1) {
      if (jb) cJSON_Delete(jb);
      return merr(status, 400, "cannot demote the last owner");
    }
    /* The step result decides whether the audit row is written. Discarding it
     * and auditing unconditionally is how you get a hash-chained
     * `member.role` entry for a change that never landed — the same fabricated
     * record alertsapi.c:387-392 was rewritten to prevent. */
    sqlite3_stmt *s = NULL;
    int changed = 0;
    if (sqlite3_prepare_v2(h,
          "UPDATE memberships SET role=?1 WHERE tenant_id=?2 AND user_id=?3",
          -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, role, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 2, t->tenant_id, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 3, seg, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(s) == SQLITE_DONE) changed = sqlite3_changes(h);
    }
    sqlite3_finalize(s);
    if (!changed) { if (jb) cJSON_Delete(jb);
      return merr(status, 500, "role update failed"); }
    member_audit(h, t, "member.role", seg, NULL);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "user_id", seg);
    cJSON_AddStringToObject(o, "role", role);
    if (jb) cJSON_Delete(jb);
    return mok(status, 200, o);
  }

  /* DELETE /api/members/:userId — remove a member */
  if (seg[0] && !act[0] && strcmp(method, "DELETE") == 0) {
    char cur[32];
    if (!member_role(h, t->tenant_id, seg, cur))
      return merr(status, 404, "member not found");
    if (strcmp(cur, "owner") == 0 && strcmp(t->role, "owner") != 0 &&
        strcmp(seg, t->user_id) != 0)
      return merr(status, 403, "only a workspace owner can remove an owner");
    if (strcmp(cur, "owner") == 0 && owner_count(h, t->tenant_id) <= 1)
      return merr(status, 400, "cannot remove the last owner");
    sqlite3_stmt *s;
    if (sqlite3_prepare_v2(h,
          "DELETE FROM memberships WHERE tenant_id=?1 AND user_id=?2",
          -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, t->tenant_id, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(s, 2, seg, -1, SQLITE_TRANSIENT);
      sqlite3_step(s);
    }
    sqlite3_finalize(s);
    member_audit(h, t, "member.remove", seg, NULL);
    cJSON *o = cJSON_CreateObject(); cJSON_AddBoolToObject(o, "ok", 1);
    return mok(status, 200, o);
  }

  return merr(status, 404, "not_found");
}
