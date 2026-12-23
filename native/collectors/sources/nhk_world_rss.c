/* collectors/news/sources/nhk_world_rss.c
 * NHK World English news. The old RSS endpoint
 * (https://www3.nhk.or.jp/nhkworld/en/news/feeds/) now answers 404; NHK's
 * live English news JSON API is api.nhkworld.jp/nwapi/news/v1/en/articles
 * (type=news, offset/limit paging, pagination.hasNext). Every page is read
 * and every item emitted with its raw JSON preserved in properties_json. */
#include "source.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NHK_WORLD_API \
  "https://api.nhkworld.jp/nwapi/news/v1/en/articles?type=news&limit=100&offset="
#define NHK_WORLD_PAGE_MAX 50   /* exhaustive-ok: 1,578 items = 16 pages at limit=100 on 2026-12-24; a stop is logged */

static const char *sv(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v) && v->valuestring && v->valuestring[0])
           ? v->valuestring : NULL;
}

static int iso_from_epoch_ms(const cJSON *v, char out[32]) {
  out[0] = 0;
  if (!v) return 0;
  long long ms = 0;
  if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
    char *end = NULL;
    ms = strtoll(v->valuestring, &end, 10);
    if (end == v->valuestring) return 0;
  } else if (cJSON_IsNumber(v)) {
    ms = (long long)v->valuedouble;
  } else {
    return 0;
  }
  time_t t = (time_t)(ms / 1000);
  struct tm g;
  if (!gmtime_r(&t, &g)) return 0;
  size_t n = strftime(out, 32, "%Y-%m-%dT%H:%M:%SZ", &g);
  return n > 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int offset = 0, pages = 0, total = 0;
  int rc = 0;

  for (;;) {
    if (pages >= NHK_WORLD_PAGE_MAX) {
      fprintf(stderr, "[nhk-world-rss] page cap %d reached after %d items\n",
              NHK_WORLD_PAGE_MAX, total);
      rc = -1;
      break;
    }
    char url[256];
    snprintf(url, sizeof url, "%s%d", NHK_WORLD_API, offset);
    cJSON *doc = feed_get_json(ctx->http, url, 20000);
    if (!doc) {
      fprintf(stderr, "[nhk-world-rss] fetch failed at offset %d\n", offset);
      rc = -1;
      break;
    }
    cJSON *arr = cJSON_GetObjectItem(doc, "data");
    if (!cJSON_IsArray(arr)) {
      fprintf(stderr, "[nhk-world-rss] response has no data array at offset %d\n",
              offset);
      cJSON_Delete(doc);
      rc = -1;
      break;
    }
    int n = cJSON_GetArraySize(arr);
    if (n == 0) {
      cJSON_Delete(doc);
      break;
    }

    int i = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, arr) {
      const char *title = sv(item, "title");
      const char *desc = sv(item, "description");
      const char *pur = sv(item, "page_url");

      char idbuf[32];
      const char *rk = sv(item, "id");
      if (!rk) {
        snprintf(idbuf, sizeof idbuf, "offset_%d_%d", offset, i);
        rk = idbuf;
      }

      char linkbuf[512];
      const char *link = NULL;
      if (pur) {
        if (!strncmp(pur, "http://", 7) || !strncmp(pur, "https://", 8)) {
          link = pur;
        } else if (pur[0] == '/') {
          snprintf(linkbuf, sizeof linkbuf, "https://www3.nhk.or.jp%s", pur);
          link = linkbuf;
        } else {
          snprintf(linkbuf, sizeof linkbuf, "https://www3.nhk.or.jp/%s", pur);
          link = linkbuf;
        }
      }

      char datebuf[32];
      const cJSON *up = cJSON_GetObjectItem(item, "updated_at");
      if (!iso_from_epoch_ms(up, datebuf)) {
        const cJSON *pub = cJSON_GetObjectItem(item, "public_at");
        if (!iso_from_epoch_ms(pub, datebuf)) datebuf[0] = 0;
      }

      cJSON *props = cJSON_Duplicate(item, 1);
      char *pj = props ? cJSON_PrintUnformatted(props) : NULL;
      if (props) cJSON_Delete(props);

      intel_item it = {0};
      it.remote_key      = rk;
      it.title           = title ? title : (desc ? desc : "NHK World article");
      it.summary         = desc;
      it.link            = link;
      it.lang            = "en";
      it.published_at    = datebuf[0] ? datebuf : NULL;
      it.record_type     = "nhk-world";
      it.properties_json = pj ? pj : "{}";
      it.tags_json       = "[\"news\",\"nhk-world\"]";
      if (sink->emit(sink, &it) >= 0) total++;

      free(pj);
      i++;
    }

    const cJSON *has = cJSON_GetObjectItem(
        cJSON_GetObjectItem(doc, "pagination"), "hasNext");
    int more = has ? cJSON_IsTrue(has) : (n == 100);
    cJSON_Delete(doc);
    pages++;
    offset += n;
    if (!more) break;
  }

  fprintf(stderr, "[nhk-world-rss] emitted %d over %d page(s)\n", total, pages);
  return rc ? -1 : 0;
}

static const source_def nhk_world_rss_def = {
  .id="nhk-world-rss", .collector="news", .name="NHK World",
  .name_ja="NHKワールド",  .update_interval_sec=1800, .run=run };
REGISTER_SOURCE(nhk_world_rss_def)
