/* collectors/sources/world_newsroom.c — the OSIRIS wire and newsroom feeds
 * (osirisai.live, MIT: src/app/api/news WIRE_FEEDS, src/lib/oi/newsroom.ts)
 * that the catalogue did not already hold.
 *
 * Every other URL on those two lists was already registered and is reused as
 * it is (bbc-world, guardian-world, nyt-world, aljazeera, africanews,
 * scmp-topnews, tass, times-israel-2, eco-sg-cna and the newsroom desks — see
 * the port report). Each row below was fetched on 2026-12-09: HTTP 200 and at
 * least one <item>. Items are geotagged by the place they name
 * (world_geotag.inc): a derived point, labelled as one, or no point at all. */
#include "source.h"
#include "world_geotag.inc"

#define WN_TAGS(desk) "[\"news\",\"world\",\"osiris-newsroom\",\"desk:" desk "\"]"

RSS_GEO(wnr_anadolu_world, "anadolu-world", "Anadolu Agency (World desk)",
  "アナドル通信 (国際)", "news", "news",
  "https://www.aa.com.tr/en/rss/default?cat=world", "en", WN_TAGS("world"), 900,
  "Anadolu Agency's English world desk (Turkish state agency); the catalogue's "
  "`anadolu` row reads the cat=guncel desk");

RSS_GEO(wnr_bbc_sport, "bbc-sport", "BBC Sport", "BBC スポーツ", "news", "news",
  "https://feeds.bbci.co.uk/sport/rss.xml", "en", WN_TAGS("sports"), 900,
  "BBC Sport headlines");

RSS_GEO(wnr_marketwatch_top, "marketwatch-topstories", "MarketWatch (Top stories)",
  "マーケットウォッチ", "news", "news",
  "https://feeds.content.dowjones.io/public/rss/mw_topstories", "en",
  WN_TAGS("markets"), 900, "MarketWatch (Dow Jones) top stories");

RSS_GEO(wnr_yahoo_fin_gspc, "yahoo-finance-gspc-headlines",
  "Yahoo Finance headlines (S&P 500)", "Yahoo Finance ヘッドライン (S&P500)",
  "news", "news",
  "https://feeds.finance.yahoo.com/rss/2.0/headline?s=%5EGSPC&region=US&lang=en-US",
  "en", WN_TAGS("markets"), 900, "Yahoo Finance headline feed for ^GSPC");

RSS_GEO(wnr_npr_news, "npr-news", "NPR News (Top)", "NPR ニュース", "news", "news",
  "https://feeds.npr.org/1001/rss.xml", "en", WN_TAGS("world"), 900,
  "NPR top news (topic 1001); the catalogue's npr-world row reads topic 1004");

RSS_GEO(wnr_politico, "politico-politics", "Politico (Politics)", "ポリティコ",
  "news", "news", "https://rss.politico.com/politics-news.xml", "en",
  WN_TAGS("politics"), 900, "Politico politics news");

RSS_GEO(wnr_thehill, "thehill-news", "The Hill", "ザ・ヒル", "news", "news",
  "https://thehill.com/feed/", "en", WN_TAGS("politics"), 900,
  "The Hill news feed (US politics)");

RSS_GEO(wnr_economist_fin, "economist-finance", "The Economist (Finance & economics)",
  "エコノミスト (金融・経済)", "news", "news",
  "https://www.economist.com/finance-and-economics/rss.xml", "en",
  WN_TAGS("markets"), 900, "The Economist finance-and-economics section");

RSS_GEO(wnr_espn, "espn-news", "ESPN (Top news)", "ESPN ニュース", "news", "news",
  "https://www.espn.com/espn/rss/news", "en", WN_TAGS("sports"), 900,
  "ESPN top headlines");

RSS_GEO(wnr_guardian_climate, "guardian-climate", "The Guardian (Climate crisis)",
  "ガーディアン 気候危機", "news", "news",
  "https://www.theguardian.com/environment/climate-crisis/rss", "en",
  WN_TAGS("climate"), 900, "The Guardian climate-crisis section");

RSS_GEO(wnr_guardian_energy, "guardian-energy", "The Guardian (Energy)",
  "ガーディアン エネルギー", "news", "news",
  "https://www.theguardian.com/environment/energy/rss", "en",
  WN_TAGS("energy"), 900, "The Guardian energy section");

RSS_GEO(wnr_guardian_sport, "guardian-sport", "The Guardian (Sport)",
  "ガーディアン スポーツ", "news", "news",
  "https://www.theguardian.com/uk/sport/rss", "en", WN_TAGS("sports"), 900,
  "The Guardian sport section");
