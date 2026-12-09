/* collectors/sources/world_markets_yahoo.c — OSIRIS "Financial Markets &
 * Commodities" (osirisai.live, MIT: src/app/api/markets/route.ts,
 * src/lib/markets.ts): indices, rates, FX, defence equities, energy,
 * commodities and crypto from Yahoo's v8 chart endpoint.
 *
 * One request per instrument (the endpoint takes one symbol) buys its quote
 * metadata and a month of daily bars. Each instrument is ONE record carrying
 * the whole `meta` object and the whole bar series (timestamps, open, high,
 * low, close, volume) — nothing picked out, nothing dropped. The record's
 * uid is the symbol, so each run refreshes it; the price history lives in
 * the series. Which instruments: OSIRIS's 33, as OSIRIS grouped them
 * (indices, stocks, oil, commodities, crypto, fx).
 *
 * A symbol Yahoo answers with an error object (`chart.error`) or no result is
 * counted and disclosed, not emitted as a quote. Non-spatial: no layer. */
#include "source.h"
#include "third_party/cJSON.h"
#include "lib/jocore.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { const char *symbol, *name, *group; } ym_ticker;

static const ym_ticker YM[] = {
  { "ES=F", "S&P 500", "indices" },       { "NQ=F", "Nasdaq 100", "indices" },
  { "^VIX", "VIX", "indices" },           { "DX-Y.NYB", "Dollar Index", "indices" },
  { "^TNX", "US 10Y", "indices" },        { "^GDAXI", "DAX", "indices" },
  { "^FTSE", "FTSE 100", "indices" },     { "^STOXX50E", "Euro Stoxx 50", "indices" },
  { "^N225", "Nikkei 225", "indices" },   { "^HSI", "Hang Seng", "indices" },
  { "RTX", "RTX", "stocks" },             { "LMT", "LMT", "stocks" },
  { "NOC", "NOC", "stocks" },             { "GD", "GD", "stocks" },
  { "BA", "BA", "stocks" },               { "LHX", "LHX", "stocks" },
  { "PLTR", "PLTR", "stocks" },
  { "CL=F", "WTI Crude", "oil" },         { "BZ=F", "Brent Crude", "oil" },
  { "NG=F", "Natural Gas", "oil" },
  { "GC=F", "Gold", "commodities" },      { "SI=F", "Silver", "commodities" },
  { "HG=F", "Copper", "commodities" },    { "ZW=F", "Wheat", "commodities" },
  { "ZC=F", "Corn", "commodities" },
  { "BTC-USD", "Bitcoin", "crypto" },     { "ETH-USD", "Ethereum", "crypto" },
  { "SOL-USD", "Solana", "crypto" },      { "XRP-USD", "XRP", "crypto" },
  { "EURUSD=X", "EUR/USD", "fx" },        { "USDJPY=X", "USD/JPY", "fx" },
  { "GBPUSD=X", "GBP/USD", "fx" },        { "USDCNY=X", "USD/CNY", "fx" },
};
#define YM_N ((int)(sizeof YM / sizeof YM[0]))

static int run(const source_ctx *ctx, intel_sink *sink) {
  int emitted = 0, failed = 0;
  char failed_list[512] = "";
  for (int i = 0; i < YM_N; i++) {
    if (ctx->cancel && *ctx->cancel) break;
    char enc[64], url[256];
    jo_urlencode_buf(YM[i].symbol, enc, sizeof enc);
    snprintf(url, sizeof url,
             "https://query1.finance.yahoo.com/v8/finance/chart/%s?interval=1d&range=1mo", enc);
    const char *hdrs[] = { "Accept: application/json", NULL };
    char *body = jo_get(ctx, url, hdrs, "world-markets-yahoo");
    cJSON *root = body ? cJSON_Parse(body) : NULL;
    free(body);
    cJSON *chart = root ? cJSON_GetObjectItem(root, "chart") : NULL;
    cJSON *res = chart ? cJSON_GetObjectItem(chart, "result") : NULL;
    /* exhaustive-ok: v8 chart answers ONE result per requested symbol (one symbol is asked per request) */
    cJSON *r0 = cJSON_IsArray(res) ? cJSON_GetArrayItem(res, 0) : NULL;  /* exhaustive-ok: one result per single-symbol request */
    cJSON *meta = r0 ? cJSON_GetObjectItem(r0, "meta") : NULL;
    double price = 0;
    if (!cJSON_IsObject(meta) || !jo_num(meta, "regularMarketPrice", &price)) {
      failed++;
      size_t L = strlen(failed_list);
      snprintf(failed_list + L, sizeof failed_list - L, "%s%s", L ? "," : "", YM[i].symbol);
      cJSON_Delete(root);
      continue;
    }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "symbol", YM[i].symbol);
    cJSON_AddStringToObject(p, "display_name", YM[i].name);
    cJSON_AddStringToObject(p, "group", YM[i].group);
    cJSON_AddItemToObject(p, "meta", cJSON_Duplicate(meta, 1));
    cJSON *ts = cJSON_GetObjectItem(r0, "timestamp");
    if (ts) cJSON_AddItemToObject(p, "timestamp", cJSON_Duplicate(ts, 1));
    cJSON *ind = cJSON_GetObjectItem(r0, "indicators");
    if (ind) cJSON_AddItemToObject(p, "indicators", cJSON_Duplicate(ind, 1));
    double prev = 0;
    if (jo_num(meta, "chartPreviousClose", &prev) && prev != 0)
      cJSON_AddNumberToObject(p, "change_pct_vs_chart_previous_close",
                              jo_round4((price - prev) / prev * 100.0));
    char *pj = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);

    double t = 0;
    char pub[40] = "";
    if (jo_num(meta, "regularMarketTime", &t) && t > 0) {
      time_t tt = (time_t)t;
      struct tm tm;
      gmtime_r(&tt, &tm);
      strftime(pub, sizeof pub, "%Y-%m-%dT%H:%M:%SZ", &tm);
    }
    const char *cur = jo_sv(meta, "currency");
    char title[160], summary[200], link[200];
    snprintf(title, sizeof title, "%s (%s)", YM[i].name, YM[i].symbol);
    snprintf(summary, sizeof summary, "%.4f %s", price, cur ? cur : "");
    snprintf(link, sizeof link, "https://finance.yahoo.com/quote/%s", enc);
    intel_item it = {0};
    it.remote_key = YM[i].symbol;
    it.title = title;
    it.summary = summary;
    it.link = link;
    it.lang = "en";
    it.published_at = pub[0] ? pub : NULL;
    it.record_type = "market-quote";
    it.properties_json = pj ? pj : "{}";
    it.tags_json = "[\"markets\",\"quotes\",\"yahoo\",\"osiris\"]";
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
    cJSON_Delete(root);
  }
  if (failed) {
    char why[700];
    snprintf(why, sizeof why, "Yahoo answered %d instrument(s) with no quote: %s",
             failed, failed_list);
    jo_truncation_notice(sink, ctx->source_id, "instruments", emitted, YM_N, why,
                         "re-run; a symbol Yahoo retired needs replacing in "
                         "world_markets_yahoo.c");
  }
  fprintf(stderr, "[world-markets-yahoo] %d of %d instrument(s) quoted\n", emitted, YM_N);
  return (emitted == 0 && failed) ? -1 : 0;
}

static const source_def world_markets_yahoo_def = {
  .id = "world-markets-yahoo", .collector = "finance",
  .name = "Yahoo Finance quotes (indices, defence equities, energy, commodities, FX, crypto)",
  .name_ja = "Yahoo Finance 相場 (指数・防衛株・エネルギー・商品・為替・暗号資産)",
  .update_interval_sec = 300, .run = run,
  .category = "economy", .type = "api",
  .url = "https://query1.finance.yahoo.com/v8/finance/chart/",
  .description = "OSIRIS's 33 instruments from Yahoo's v8 chart API: quote "
    "metadata (price, previous close, day range, 52-week range, exchange, "
    "session) and a month of daily OHLCV bars each.",
  .license = "Yahoo Finance data, for personal use per Yahoo's terms",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(world_markets_yahoo_def)
