/* collectors/pivot/table/hp_world_markets.c -- OSIRIS markets group (MIT,
 * osirisai.live: src/app/api/crypto, src/lib/oi/markets.ts,
 * src/app/api/oi/trending) as scheduled feeds.
 *
 * What the catalogue already had and is reused, not duplicated: DefiLlama
 * hacks (LLAMA_HACKS), chain TVL (DEFILLAMA_CHAINS) and stablecoins
 * (LLAMA_STABLECOINS) -- the three DefiLlama endpoints OSIRIS reads, all
 * already scheduled. Yahoo's v8 chart quotes are one request per instrument
 * and live in collectors/sources/world_markets_yahoo.c.
 *
 * Rows here, each probed 2026-12-09:
 *   WORLD_COINGECKO_MARKETS   OSIRIS asked simple/price for 8 coins; the
 *                             markets list carries the same price, 24 h
 *                             change, market cap and volume for EVERY coin,
 *                             paged, so it is read instead (rule 2).
 *   WORLD_MANIFOLD_MARKETS    open binary markets by 24 h volume, every page.
 *   WORLD_POLYMARKET_EVENTS   open events by 24 h volume, every page. On
 *                             2026-12-08 and again 2026-12-09 the host's TLS
 *                             certificate was EXPIRED (SEC_E_CERT_EXPIRED):
 *                             the row is registered, its fetch fails and is
 *                             disclosed as a failure, and it is listed in
 *                             docs/down-sources.tsv. Verification is never
 *                             turned off to read it.
 * Non-spatial: no layer. */
#include "lib/hpengine.h"

static const hp_source HP_WORLD_MARKETS[] = {
  { .id = "WORLD_COINGECKO_MARKETS", .name = "CoinGecko -- every coin's market data (USD)",
    .name_ja = "CoinGecko 全銘柄の市場データ (USD)",
    .collector = "finance", .category = "economy",
    .portal = "https://www.coingecko.com", .record_type = "crypto-market",
    .tags = "\"crypto\",\"markets\",\"prices\",\"osiris\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://api.coingecko.com/api/v3/coins/markets?vs_currency=usd"
           "&order=id_asc&per_page=250&price_change_percentage=1h%2C24h%2C7d",
    .array_path = ".", .id_keys = "id", .title_keys = "name",
    .date_keys = "last_updated",
    .page_param = "page", .page_start = 1,
    /* keyless CoinGecko answered page 6 with 429 when walked unpaced
     * (measured 2026-12-09); pace the walk instead of losing the tail. */
    .page_delay_ms = 4000,
    .interval = 600,
    .description = "Price, market cap, fully diluted valuation, 24 h volume, "
      "1 h / 24 h / 7 d change, supply and all-time high/low for every coin "
      "CoinGecko lists, largest first (keyless; OSIRIS's crypto ticker read "
      "eight of these)" },

  { .id = "WORLD_MANIFOLD_MARKETS", .name = "Manifold -- open binary prediction markets",
    .name_ja = "Manifold 予測市場 (公開中の二択市場)",
    .collector = "finance", .category = "economy",
    .portal = "https://manifold.markets", .record_type = "prediction-market",
    .tags = "\"prediction-markets\",\"manifold\",\"osiris\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://api.manifold.markets/v0/search-markets?term=&sort=24-hour-vol"
           "&filter=open&contractType=BINARY&limit=1000",
    .array_path = ".", .id_keys = "id", .title_keys = "question",
    .link_keys = "url", .date_keys = "createdTime",
    /* page-offset-ok: `offset` is a record offset (measured 2026-12-09:
     * offset=1000 returns the second thousand, not page 1000). */
    .page_param = "offset", .page_size = 1000, .page_start = 0,
    .interval = 600,
    .description = "Every open binary Manifold market (play money) by 24 h "
      "volume: question, probability, volume, liquidity, creator, close "
      "time and URL" },

  { .id = "WORLD_POLYMARKET_EVENTS", .name = "Polymarket -- open events by 24 h volume",
    .name_ja = "Polymarket 予測市場 (公開中のイベント)",
    .collector = "finance", .category = "economy",
    .portal = "https://polymarket.com", .record_type = "prediction-market",
    .tags = "\"prediction-markets\",\"polymarket\",\"osiris\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://gamma-api.polymarket.com/events?active=true&closed=false"
           "&order=volume24hr&ascending=false&limit=500",
    .array_path = ".", .id_keys = "id", .title_keys = "title",
    .date_keys = "startDate",
    .link_keys = "slug", .link_tmpl = "https://polymarket.com/event/{v}",
    /* page-offset-ok: gamma's `offset` is a record offset (its own docs;
     * unmeasured here because the host's TLS certificate is expired). */
    .page_param = "offset", .page_size = 500, .page_start = 0,
    .interval = 600,
    .description = "Every open Polymarket event, busiest first: title, its "
      "markets and outcome prices, volume, liquidity and dates. The gamma "
      "API host served an EXPIRED TLS certificate on 2026-12-08/09; the row "
      "fails honestly until it is renewed" },
};

HP_REGISTER_TABLE(HP_WORLD_MARKETS)
