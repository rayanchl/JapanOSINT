/* core/intel_attr.c — see intel_attr.h. */
#include "intel_attr.h"
#include "../third_party/sqlite3.h"
#include <stdio.h>
#include <string.h>

static const char *SCHEMA =
  "CREATE TABLE IF NOT EXISTS intel_item_tenant ("
  "  uid       TEXT NOT NULL,"
  "  tenant_id TEXT NOT NULL,"
  "  first_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ','now')),"
  "  PRIMARY KEY (uid, tenant_id)"
  ") WITHOUT ROWID;"
  "CREATE INDEX IF NOT EXISTS idx_intel_item_tenant_t"
  "  ON intel_item_tenant(tenant_id, uid)";

static int is_workspace(const char *t) {
  return t && *t && strcmp(t, "legacy") != 0 && strcmp(t, "platform") != 0;
}

int intel_attr_is_workspace(const char *tenant) { return is_workspace(tenant); }

int intel_attr_ensure(db_handle *db) {
  if (!db || !db->h) return -1;
  char *err = NULL;
  if (sqlite3_exec(db->h, SCHEMA, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "[intel_attr] schema: %s\n", err ? err : "?");
    sqlite3_free(err);
    return -1;
  }
  return 0;
}

int intel_attr_add(db_handle *db, const char *uid, const char *tenant) {
  if (!is_workspace(tenant)) return 0;
  if (!db || !db->h || !uid || !*uid) return -1;
  if (intel_attr_ensure(db) != 0) return -1;
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
        "INSERT OR IGNORE INTO intel_item_tenant(uid, tenant_id) VALUES(?1,?2)",
        -1, &s, NULL) != SQLITE_OK) return -1;
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, tenant, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(s) == SQLITE_DONE ? 0 : -1;
  sqlite3_finalize(s);
  return rc;
}

/* TEMP objects live in the connection's own temp schema: invisible to every
 * other connection, dropped with it. The trigger names a MAIN table, which a
 * temp trigger may do. */
int intel_attr_bind(db_handle *db, const char *tenant) {
  if (!is_workspace(tenant)) return 0;
  if (!db || !db->h) return -1;
  if (intel_attr_ensure(db) != 0) return -1;
  static const char *DDL =
    "CREATE TEMP TABLE IF NOT EXISTS jo_attr_ctx (tenant TEXT NOT NULL);"
    "DELETE FROM temp.jo_attr_ctx;"
    "CREATE TEMP TRIGGER IF NOT EXISTS jo_attr_ins AFTER INSERT ON main.intel_items"
    " WHEN NEW.tenant_id = 'legacy' BEGIN"
    "  INSERT OR IGNORE INTO intel_item_tenant(uid, tenant_id)"
    "   SELECT NEW.uid, tenant FROM temp.jo_attr_ctx;"
    " END;"
    /* An UPDATE attributes only a row a search already produced (some
     * workspace's attribution exists). A row the scheduler stored carries
     * none, and a derived pivot (lib/derive_pivot.h) re-stores exactly those
     * uids: attributing it on rewrite would take a scheduled row out of every
     * other workspace's view. */
    "CREATE TEMP TRIGGER IF NOT EXISTS jo_attr_upd AFTER UPDATE ON main.intel_items"
    " WHEN NEW.tenant_id = 'legacy' AND EXISTS (SELECT 1 FROM main.intel_item_tenant"
    "  WHERE uid = NEW.uid) BEGIN"
    "  INSERT OR IGNORE INTO intel_item_tenant(uid, tenant_id)"
    "   SELECT NEW.uid, tenant FROM temp.jo_attr_ctx;"
    " END;";
  char *err = NULL;
  if (sqlite3_exec(db->h, DDL, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "[intel_attr] bind: %s\n", err ? err : "?");
    sqlite3_free(err);
    return -1;
  }
  sqlite3_stmt *s = NULL;
  int rc = -1;
  if (sqlite3_prepare_v2(db->h, "INSERT INTO temp.jo_attr_ctx(tenant) VALUES(?1)",
                         -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, tenant, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_DONE) rc = 1;
  }
  sqlite3_finalize(s);
  if (rc != 1) intel_attr_unbind(db);
  return rc;
}

int intel_attr_visible_sql(char *buf, size_t cap, const char *col_tenant,
                           const char *col_uid, const char *param) {
  if (!buf || !cap || !col_tenant || !col_uid || !param) return -1;
  int n = snprintf(buf, cap,
    "(%s = %s OR (%s = 'legacy' AND ("
    "NOT EXISTS (SELECT 1 FROM intel_item_tenant iat WHERE iat.uid = %s"
    ") OR EXISTS (SELECT 1 FROM intel_item_tenant iat WHERE iat.uid = "
    "%s AND iat.tenant_id = %s))))",
    col_tenant, param, col_tenant, col_uid, col_uid, param);
  if (n < 0 || (size_t)n >= cap) { buf[0] = 0; return -1; }
  return n;
}

void intel_attr_unbind(db_handle *db) {
  if (!db || !db->h) return;
  sqlite3_exec(db->h,
    "DROP TRIGGER IF EXISTS temp.jo_attr_ins;"
    "DROP TRIGGER IF EXISTS temp.jo_attr_upd;"
    "DROP TABLE IF EXISTS temp.jo_attr_ctx;", NULL, NULL, NULL);
}
