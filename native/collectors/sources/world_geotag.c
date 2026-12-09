/* collectors/sources/world_geotag.c — see world_geotag.inc. */
#include "world_geotag.inc"
#include "core/worldplaces.h"
#include "lib/rss_atom.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int wg_emit(intel_sink *s, const intel_item *it) {
  world_geotag_sink *w = (world_geotag_sink *)s;
  w->seen++;
  if (!it || it->has_geo || it->geometry_geojson ||
      (it->record_type && !strncmp(it->record_type, "collector-", 10)) ||
      !w->ctx || !w->ctx->db)
    return w->inner->emit(w->inner, it);

  /* Title first: a headline names the place a story is about more often than
   * a summary that mentions where a spokesman spoke. */
  size_t tl = it->title ? strlen(it->title) : 0;
  size_t sl = it->summary ? strlen(it->summary) : 0;
  char *text = malloc(tl + sl + 3);
  if (!text) return w->inner->emit(w->inner, it);
  snprintf(text, tl + sl + 3, "%s\n%s", it->title ? it->title : "",
           it->summary ? it->summary : "");
  worldplaces_hit hit;
  memset(&hit, 0, sizeof hit);
  int found = worldplaces_geotag_text(w->ctx->db, text, &hit);
  free(text);
  if (!found) return w->inner->emit(w->inner, it);

  cJSON *p = it->properties_json ? cJSON_Parse(it->properties_json) : NULL;
  if (!cJSON_IsObject(p)) { cJSON_Delete(p); p = cJSON_CreateObject(); }
  char basis[320];
  snprintf(basis, sizeof basis, "place name in text: %s%s%s", hit.name,
           hit.country[0] ? ", " : "", hit.country);
  cJSON_DeleteItemFromObject(p, "geo_basis");
  cJSON_AddStringToObject(p, "geo_basis", basis);
  cJSON_DeleteItemFromObject(p, "geo_precision");
  cJSON_AddStringToObject(p, "geo_precision", hit.kind[0] ? hit.kind : "place");  /* city / region / country centroid */
  cJSON *gp = cJSON_CreateObject();
  cJSON_AddStringToObject(gp, "name", hit.name);
  if (hit.region[0]) cJSON_AddStringToObject(gp, "region", hit.region);
  if (hit.country[0]) cJSON_AddStringToObject(gp, "country", hit.country);
  if (hit.country_code[0]) cJSON_AddStringToObject(gp, "country_code", hit.country_code);
  cJSON_AddStringToObject(gp, "kind", hit.kind);
  if (hit.geonameid > 0) cJSON_AddNumberToObject(gp, "geonameid", (double)hit.geonameid);
  cJSON_AddNumberToObject(gp, "population", (double)hit.population);
  cJSON_AddStringToObject(gp, "source", "GeoNames (CC BY 4.0)");
  cJSON_DeleteItemFromObject(p, "geo_place");
  cJSON_AddItemToObject(p, "geo_place", gp);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);

  intel_item cp = *it;
  cp.has_geo = 1;
  cp.lat = hit.lat;
  cp.lon = hit.lon;
  if (pj) cp.properties_json = pj;
  w->tagged++;
  int rc = w->inner->emit(w->inner, &cp);
  free(pj);
  return rc;
}

void world_geotag_sink_init(world_geotag_sink *w, const source_ctx *ctx,
                            intel_sink *inner) {
  memset(w, 0, sizeof *w);
  w->base.ctx = w;      /* never the inner sink state: intel_sink_flush() keys on it */
  w->base.emit = wg_emit;
  w->inner = inner;
  w->ctx = ctx;
}

int rss_collect_geo(const source_ctx *ctx, intel_sink *sink, const char *url,
                    const char *lang, const char *tags_json) {
  world_geotag_sink w;
  world_geotag_sink_init(&w, ctx, sink);
  int n = rss_collect(ctx, &w.base, url, lang, tags_json);
  fprintf(stderr, "[%s] geotag: %d of %d item(s) placed by a place name\n",
          ctx && ctx->source_id ? ctx->source_id : "rss", w.tagged, w.seen);
  return n;
}
