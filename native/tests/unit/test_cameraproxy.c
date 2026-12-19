/* tests/unit/test_cameraproxy.c — /api/camera-proxy may not be turned into an
 * internal-network fetcher or an oracle (core/cameraproxy.c). No network: the
 * only dials are to 127.0.0.1:9, and only under the test-only LAN seam.
 *
 * WHAT IS BEING PROTECTED. Camera URLs are written by discovery collectors from
 * whatever their upstream reported, and any signed-in user picks the uid. The
 * route checked only the floor, which admits loopback and RFC1918, and its
 * errors echoed "upstream <status>" — so a poisoned record made it a port and
 * status probe of the server's own network.
 *   1. loopback / RFC1918 / metadata camera URLs are refused by default;
 *   2. every upstream-side failure answers with ONE generic body (502), with
 *      nothing about the upstream in it — refused, unreachable, or not an
 *      image all read the same;
 *   3. the removed JO_CAMERA_ALLOW_LAN=1 opens nothing; under the test-only
 *      seam a loopback camera is dialled and its failure still reads generic.
 *
 * Includes cameraproxy.c to share its statics (none needed; it keeps run.sh
 * from linking a duplicate object). */

#include "../../core/cameraproxy.c"

#include <assert.h>

static db_handle g_db;

static void put_camera(const char *id, const char *url) {
  char uid[128], props[512];
  snprintf(uid, sizeof uid, "camera-discovery|%s", id);
  snprintf(props, sizeof props, "{\"url\":\"%s\"}", url);
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(g_db.h,
    "INSERT OR REPLACE INTO intel_items(uid,source_id,title,fetched_at,"
    "record_type,properties) VALUES(?1,'camera-discovery','cam',"
    "'2026-10-06T00:00:00Z','camera',?2)", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_STATIC);
  sqlite3_bind_text(s, 2, props, -1, SQLITE_STATIC);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}

static void expect_generic(const char *id) {
  unsigned char *img = NULL; size_t n = 0; char ct[64] = {0}; int st = 0;
  char *ej = camera_proxy_fetch(&g_db, id, &img, &n, ct, sizeof ct, &st);
  assert(ej && !img);
  assert(st == 502);
  assert(strcmp(ej, "{\"error\":\"" CAM_PROXY_GENERIC_ERR "\"}") == 0);
  assert(!strstr(ej, "private") && !strstr(ej, "status") && !strstr(ej, "127."));
  free(ej);
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  assert(db_open(&g_db, dbp, NULL) == 0);
  /* The strict outbound floor is the default since 2026-11-12 and beats the
   * camera test seam; this test's fixtures are on 127.0.0.1, so it lowers the
   * floor explicitly (the camera policy itself stays strict without the seam). */
  setenv("JO_HTTP_BLOCK_PRIVATE", "0", 1);

  put_camera("loop", "http://127.0.0.1:9/snap.jpg");
  put_camera("lan", "http://192.168.1.20/snap.jpg");
  put_camera("meta", "http://169.254.169.254/latest/meta-data/");
  put_camera("name", "http://localhost:9/snap.jpg");
  put_camera("scheme", "file:///etc/passwd");

  expect_generic("loop");
  expect_generic("lan");
  expect_generic("meta");
  expect_generic("name");
  expect_generic("scheme");

  /* Unknown uid is a DB answer, not an upstream one, and stays a 404. */
  { unsigned char *img = NULL; size_t n = 0; char ct[64]; int st = 0;
    char *ej = camera_proxy_fetch(&g_db, "nope", &img, &n, ct, sizeof ct, &st);
    assert(ej && st == 404); free(ej); }

  /* API-17: only camera records are proxied. A news item that carries an
   * image URL, addressed by its full uid or by a bare id, is a 404 and its URL
   * is never dialled; a row of the other camera record_type name is still
   * served (it reaches the upstream refusal, a 502, not a 404). */
  { sqlite3_stmt *s;
    assert(sqlite3_prepare_v2(g_db.h,
      "INSERT OR REPLACE INTO intel_items(uid,source_id,title,fetched_at,"
      "record_type,properties) VALUES('news-feed|a1','news-feed','n',"
      "'2026-10-06T00:00:00Z','article',"
      "'{\"image\":\"http://127.0.0.1:9/x.jpg\"}')", -1, &s, NULL) == SQLITE_OK);
    assert(sqlite3_step(s) == SQLITE_DONE); sqlite3_finalize(s);
    assert(sqlite3_prepare_v2(g_db.h,
      "INSERT OR REPLACE INTO intel_items(uid,source_id,title,fetched_at,"
      "record_type,properties) VALUES('camera-discovery|cd1','camera-discovery',"
      "'n','2026-10-06T00:00:00Z','camera-discovery',"
      "'{\"url\":\"http://127.0.0.1:9/x.jpg\"}')", -1, &s, NULL) == SQLITE_OK);
    assert(sqlite3_step(s) == SQLITE_DONE); sqlite3_finalize(s); }
  { unsigned char *img = NULL; size_t n = 0; char ct[64]; int st = 0;
    char *ej = camera_proxy_fetch(&g_db, "news-feed|a1", &img, &n, ct, sizeof ct, &st);
    assert(ej && st == 404 && strstr(ej, "camera not found")); free(ej);
    st = 0;           /* a bare id is prefixed with camera-discovery| */
    ej = camera_proxy_fetch(&g_db, "a1", &img, &n, ct, sizeof ct, &st);
    assert(ej && st == 404); free(ej); }
  expect_generic("cd1");

  /* 2026-12-11: a row the `cameras` LAYER serves is proxied whatever its
   * record_type (the bridged hpengine camera tables, layers.def), through the
   * same SSRF gate — a loopback or metadata still is refused with the generic
   * 502, not dialled. A row of a source that is NOT a member of the layer,
   * with the very same properties, stays a 404. */
  { sqlite3_stmt *s;
    assert(layertab_layer_for_source("JO29A_CAM_511IDAHO_MAPICONS") &&
           !strcmp(layertab_layer_for_source("JO29A_CAM_511IDAHO_MAPICONS"), "cameras"));
    assert(sqlite3_prepare_v2(g_db.h,
      "INSERT OR REPLACE INTO intel_items(uid,source_id,title,fetched_at,"
      "record_type,properties) VALUES(?1,?2,'b','2026-12-11T00:00:00Z',"
      "'camera-location',?3)", -1, &s, NULL) == SQLITE_OK);
    const char *rows[][3] = {
      { "JO29A_CAM_511IDAHO_MAPICONS|b1", "JO29A_CAM_511IDAHO_MAPICONS",
        "{\"itemId\":\"b1\",\"snapshot_url\":\"http://127.0.0.1:9/b1.jpg\"}" },
      { "JO29A_CAM_511IDAHO_MAPICONS|b2", "JO29A_CAM_511IDAHO_MAPICONS",
        "{\"itemId\":\"b2\",\"image_url\":\"http://169.254.169.254/latest/meta-data/\"}" },
      { "news-feed|b3", "news-feed",
        "{\"snapshot_url\":\"http://127.0.0.1:9/b3.jpg\"}" },
    };
    for (int i = 0; i < 3; i++) {
      sqlite3_reset(s);
      sqlite3_bind_text(s, 1, rows[i][0], -1, SQLITE_STATIC);
      sqlite3_bind_text(s, 2, rows[i][1], -1, SQLITE_STATIC);
      sqlite3_bind_text(s, 3, rows[i][2], -1, SQLITE_STATIC);
      assert(sqlite3_step(s) == SQLITE_DONE);
    }
    sqlite3_finalize(s); }
  expect_generic("JO29A_CAM_511IDAHO_MAPICONS|b1");
  expect_generic("JO29A_CAM_511IDAHO_MAPICONS|b2");
  { unsigned char *img = NULL; size_t n = 0; char ct[64]; int st = 0;
    char *ej = camera_proxy_fetch(&g_db, "news-feed|b3", &img, &n, ct, sizeof ct, &st);
    assert(ej && st == 404 && strstr(ej, "camera not found")); free(ej); }

  /* The removed env opt-in is ignored: still refused, still generic. */
  setenv("JO_CAMERA_ALLOW_LAN", "1", 1);
  expect_generic("loop");
  expect_generic("lan");
  unsetenv("JO_CAMERA_ALLOW_LAN");

  /* Test seam: the loopback camera is now DIALLED (port 9 is closed, so the
   * connect fails) — and the failure is still the generic body. */
  hostgate_camera_test_allow_lan(1);
  expect_generic("loop");
  expect_generic("meta");                 /* metadata stays refused */
  hostgate_camera_test_allow_lan(0);

  db_close(&g_db);
  printf("test_cameraproxy: OK\n");
  return 0;
}
