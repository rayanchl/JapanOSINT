/* ArcGIS Hub federated dataset search (Esri).
 * Endpoint: https://hub.arcgis.com/api/v3/datasets?page%5Bsize%5D=20
 * (the page[size] bracket MUST stay percent-encoded). JSON:API, so the payload
 * is data[] with {id, type, attributes}. Emits, per dataset, the attributes
 * the API returned - name, owner, access, source, type, recordCount, modified,
 * tags - plus the machine-queryable service URL taken from
 * attributes.additionalResources[].url when the Hub supplies one. Keyless.
 * Licence: the Hub search API is public and keyless; each dataset carries its
 * publishing agency licence, which is read per record (attributes.license)
 * and never assumed. */
#include "od_shared.inc"

#define SID "arcgis-hub-datasets"
static const char *URL = "https://hub.arcgis.com/api/v3/datasets?page%5Bsize%5D=20&sort=name";

/* The Hub federates every public ArcGIS Online item: 21,593,546 datasets on
 * 2026-12-13 (meta.stats.totalCount). The collector used to read the first
 * 20 and say nothing about the rest. It now follows links.next for up to
 * jo_page_max() pages ($JO_PAGE_MAX) and, because no run can read 21 million
 * records, states the shortfall in a truncation notice against the Hub's own
 * total. A refused later page ends the walk and is named in that notice. */
static int run(const source_ctx *ctx, intel_sink *sink) {
  int page_max = jo_page_max(NULL);
  char *next = strdup(URL);
  if (!next) return od_rc(SID, -1);
  int n = 0, pages = 0;
  long total = -1;
  const char *stop = NULL;
  while (next) {
    if (pages >= page_max) { stop = "the page ceiling ($JO_PAGE_MAX) was reached"; break; }
    if (ctx->cancel && *ctx->cancel) { stop = "the run was cancelled"; break; }
    cJSON *doc = feed_get_json(ctx->http, next, 30000);
    const cJSON *arr = doc ? cJSON_GetObjectItem(doc, "data") : NULL;
    if (!cJSON_IsArray(arr)) {
      cJSON_Delete(doc);
      if (pages == 0) { free(next); return od_rc(SID, -1); }
      stop = "a later Hub page was refused or was not a dataset list";
      break;
    }
    pages++;
    free(next); next = NULL;
    if (total < 0) {
      const cJSON *meta = cJSON_GetObjectItem(doc, "meta");
      const cJSON *st = meta ? cJSON_GetObjectItem(meta, "stats") : NULL;
      const cJSON *tc = st ? cJSON_GetObjectItem(st, "totalCount") : NULL;
      if (cJSON_IsNumber(tc)) total = (long)tc->valuedouble;
    }

    const cJSON *d;
    cJSON_ArrayForEach(d, arr) {
      if (!cJSON_IsObject(d)) continue;
      const cJSON *at = cJSON_GetObjectItem(d, "attributes");
      if (!cJSON_IsObject(at)) continue;
      const char *name = od_s(at, "name");
      if (!name) name = od_s(at, "title");
      if (!name) continue;

      cJSON *props = cJSON_CreateObject();
      if (!props) continue;
      od_copy_scalars(props, at);
      /* Arrays and objects too (tags, categories, extent, every
       * additionalResources entry): od_copy_scalars keeps scalars only, and
       * they were dropped (rule 2). Empty ones say nothing and are skipped. */
      for (const cJSON *c = at->child; c; c = c->next) {
        if (!c->string || c->string[0] == ':') continue;
        if (!(cJSON_IsArray(c) || cJSON_IsObject(c)) || !c->child) continue;
        if (cJSON_GetObjectItem(props, c->string)) continue;
        cJSON *dup = cJSON_Duplicate(c, 1);
        if (dup) cJSON_AddItemToObject(props, c->string, dup);
      }
      od_put_s(props, "dataset_id", od_s(d, "id"));

      /* the queryable service endpoint, when the Hub returns one; every
       * additionalResources URL is in the copied array above */
      const char *svc = od_s(at, "url");
      const cJSON *addl = cJSON_GetObjectItem(at, "additionalResources");
      if (!svc && cJSON_IsArray(addl)) {
        const cJSON *a;
        cJSON_ArrayForEach(a, addl) {
          const char *u = cJSON_IsObject(a) ? od_s(a, "url") : NULL;
          if (u) { od_put_s(props, "service_url", u); svc = u; break; }  /* exhaustive-ok: link pick; additionalResources is copied whole */
        }
      }

      intel_item it = {0};
      it.title = name;
      it.summary = od_s(at, "owner");
      it.remote_key = od_s(d, "id");
      it.published_at = od_s(at, "modified");
      it.link = svc;
      it.record_type = "arcgis-hub-dataset";
      it.tags_json = "[\"opendata\",\"arcgis\",\"gis\"]";
      n += od_emit(sink, &it, props);
    }
    const cJSON *links = cJSON_GetObjectItem(doc, "links");
    const cJSON *nx = links ? cJSON_GetObjectItem(links, "next") : NULL;
    if (cJSON_IsString(nx) && nx->valuestring[0]) next = strdup(nx->valuestring);
    cJSON_Delete(doc);
  }
  free(next);
  if (stop || (total >= 0 && n < total))
    jo_truncation_notice_ex(sink, SID, "hub-datasets", n, total,
      stop ? stop : "the Hub stopped linking a next page before its total",
      "raise $JO_PAGE_MAX, or narrow the search (filter[...]) to the "
      "publishers of interest", NULL);
  return od_rc(SID, n);
}

static const source_def od_arcgis_hub_datasets_def = {
  .id = SID, .collector = "government",
  .name = "ArcGIS Hub dataset search API",
  .update_interval_sec = 86400, .run = run,
  .category = "government", .type = "dataset",
  .url = "https://hub.arcgis.com/api/v3/datasets?page%5Bsize%5D=20&sort=name",
  .description = "Esri ArcGIS Hub federated search across public ArcGIS Open Data sites worldwide, with each hit carrying its queryable service URL",
  .license = "Public keyless search API; per-dataset licence read from the record",
  .free_tier = 1,
};
REGISTER_SOURCE(od_arcgis_hub_datasets_def)
