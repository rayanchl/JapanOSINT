/* collectors/sources/public_cameras.c — port of
 * server/src/collectors/publicCameras.js. Primary live path = tryLive()
 * Overpass man_made=surveillance; the curated CAMERAS seed list is
 * intentionally not ported (rule 7).
 *
 * Emits through camera_upsert(), NOT the default geojson path, so its rows land
 * in the camera keyspace (record_type='camera', uid "camera-discovery|<uid>")
 * alongside the fourteen cam_* channels. It used to emit plain intel rows under
 * uid "public-cameras|h:<hash>" with record_type='public-cameras', which
 * camera_fc_json cannot see — so its geocoded OSM surveillance cameras were
 * collected and then never rendered on the cameras layer. Same makeFeature
 * shape and property order as every other channel (camera_uid, name,
 * camera_type, discovery_channel, country, then extras), so the merge
 * semantics — discovery_channels[] union, existing-non-null-wins, seen_count++,
 * first_seen_at preservation — apply here identically.
 * discovery_channel = 'osm_webcam' for a node whose mapper published its image,
 * else 'osm_surveillance' (see map() below). */
#include "source.h"
#include "core/camera_store.h"
#include "lib/camfeature.h"
#include "lib/overpass.h"
#include "lib/seenset.h"
#include <math.h>
#include <stdio.h>

/* ── Overpass element → camera Feature ─────────────────────────────────────*/
/* A camera's uid is its point (4 decimals) plus its url, else its name
 * (lib/camfeature.c). Two OSM nodes at one point with one name, such as the
 * two directions of an "Nシステム" plate reader, therefore got ONE uid and the
 * store merged them: 3 of 2,116 nodes on 2026-12-13, each losing its own
 * osm_id and tags. The set below holds the uid keys this run has built; a
 * repeat is named with its OSM node id, which is a fact about it, so each node
 * keeps its own record. A repeat that shares a webcam url IS one camera mapped
 * twice and still merges. */
static double r4(double v) { return floor(v * 1e4 + 0.5) / 1e4; }

static cJSON *map(cJSON *el, int i, double lon, double lat, void *ud) {
  (void)i;
  seen_set *seen = ud;

  cJSON *id = cJSON_GetObjectItem(el, "id");
  long long oid = id && cJSON_IsNumber(id) ? (long long)id->valuedouble : 0;

  char namebuf[64];
  const char *nm = ov_tag(el, "name");
  if (!nm) nm = ov_tag(el, "name:en");
  if (!nm) {
    snprintf(namebuf, sizeof namebuf, "Camera %lld", oid);
    nm = namebuf;
  }

  /* OSM surveillance=<value> is the closest thing it carries to the
   * aggregators camera_type, so it maps straight through behind an
   * osm_surveillance_ prefix that keeps the provenance legible. A node with no
   * surveillance= value is `unspecified`: it used to be labelled `public`,
   * which was harmless while the query only returned public|traffic|webcam and
   * would be an invented fact now that untagged cameras are read too. */
  const char *sv = ov_tag(el, "surveillance");
  char typebuf[64];
  snprintf(typebuf, sizeof typebuf, "osm_surveillance_%s", sv ? sv : "unspecified");

  char oidbuf[32];
  snprintf(oidbuf, sizeof oidbuf, "%lld", oid);

  /* Every camera tag the mapper recorded, not a pick of three. contact:webcam
   * is where OSM keeps the live image or stream of a published webcam; `url`
   * the camera's own page. `website` is usually the OPERATOR's site, shared by
   * every camera it runs, so it is kept as its own field and never used as
   * the camera's url (camera_feed.c would try to read it as a still). */
  const char *url = ov_tag(el, "contact:webcam");
  if (!url) url = ov_tag(el, "url");

  char key[512], named[320];
  snprintf(key, sizeof key, "%.4f:%.4f:%s", r4(lat), r4(lon), url ? url : nm);
  if (seen && !url && seen_has(seen, key)) {
    snprintf(named, sizeof named, "%s (OSM node %lld)", nm, oid);
    nm = named;
    snprintf(key, sizeof key, "%.4f:%.4f:%s", r4(lat), r4(lon), nm);
  }
  if (seen) seen_add(seen, key);
  cam_kv ex[] = {
    { .k = "url",               .sv = url                                },
    { .k = "surveillance_type", .sv = ov_tag(el, "surveillance:type")    },
    { .k = "surveillance_zone", .sv = ov_tag(el, "surveillance:zone")    },
    { .k = "camera_kind",       .sv = ov_tag(el, "camera:type")          },
    { .k = "camera_mount",      .sv = ov_tag(el, "camera:mount")         },
    { .k = "camera_direction",  .sv = ov_tag(el, "camera:direction")     },
    { .k = "operator",          .sv = ov_tag(el, "operator")             },
    { .k = "description",       .sv = ov_tag(el, "description")          },
    { .k = "website",           .sv = ov_tag(el, "website")              },
    { .k = "image",             .sv = ov_tag(el, "image")                },
    { .k = "osm_id",            .sv = oidbuf                             },
  };
  /* The discovery channel decides whether a camera's imagery may be indexed
   * (core/camera_privacy.h). A node whose mapper published the camera's own
   * image or stream (contact:webcam / url) is a published webcam: channel
   * osm_webcam, indexable. Every other node is a mapped position with no feed:
   * osm_surveillance, which the deny list keeps out of indexing (there is no
   * image to index for it anyway). Measured 2026-12-13: 81 of 2,116 Japanese
   * nodes carry such a URL. */
  return cam_make_feature(lat, lon, nm, typebuf, url ? "osm_webcam" : "osm_surveillance", ex,
                          (int)(sizeof ex / sizeof ex[0]));
}

typedef struct { db_handle *db; intel_sink *sink; } emit_ctx;

static int emit_camera(cJSON *f, void *ud) {
  emit_ctx *e = ud;
  /* the channel cam_make_feature stamped, so the store records the same one */
  const cJSON *pr = cJSON_GetObjectItemCaseSensitive(f, "properties");
  const cJSON *ch = pr ? cJSON_GetObjectItemCaseSensitive(pr, "discovery_channel") : NULL;
  return camera_upsert(e->db, e->sink, f,
                       cJSON_IsString(ch) ? ch->valuestring : "osm_surveillance");
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  emit_ctx e = { .db = ctx->db, .sink = sink };
  seen_set seen = {0};
  int n = overpass_collect_via(ctx,
    /* Every mapped camera except the ones inside premises. The filter was
     * surveillance~public|traffic|webcam, which left out a camera whose mapper
     * gave no surveillance= value and every `outdoor` one. Counted on
     * overpass-api.de, 2026-12-12, Japan: 297 matched the old filter; 852
     * carry no value, 940 are outdoor, 95 are indoor (not read: a camera
     * inside a shop is not public infrastructure). Nodes only: Japan has no
     * way and one relation tagged man_made=surveillance. */
    "node[\"man_made\"=\"surveillance\"]"
    "[\"surveillance\"!=\"indoor\"](area.jp);",
    /* The HTTP wait must outlast the query's own 180 s budget: the widened
     * query took 56.8 s on overpass-api.de (2026-12-13, 2,116 nodes, 545 KB)
     * and a 60 s wait timed out on it. */
    180, 200000, map, &seen, emit_camera, &e);
  seen_free(&seen);
  if (n >= 0) fprintf(stderr, "[public-cameras] upserted %d cameras\n", n);
  return n >= 0 ? 0 : -1;
}

static const source_def public_cameras_def = {
  .id = "public-cameras", .collector = "camera-discovery",
  .name = "Public Cameras", .name_ja = "公開カメラ",
   .layer = "cameras",
   .update_interval_sec = 3600, .run = run,
  .category = "infrastructure" };
REGISTER_SOURCE(public_cameras_def)
