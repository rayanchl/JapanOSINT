/* collectors/osint/sources/news_archive.c
 * OSINT service — NEWS_ARCHIVE. Once a byte-for-byte copy of
 * news_aggregator.c (both ports of OSINTsaas osint_tools/news_aggregator.c,
 * differing only in the service name they printed and one log line).
 *
 * FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv): the row stays
 * registered under its own id, card and description (rule 1b), and runs the
 * ONE implementation in news_aggregator.c. Both copies returned 0 when GDELT
 * refused and no NewsAPI key was set — "no coverage" for a search that
 * reached nothing; the one implementation returns -1 there, and sends the
 * NewsAPI key in its header rather than the URL.
 */
#include "source.h"

int jo_news_svc(const source_ctx *ctx, intel_sink *sink, const char *svc);  /* news_aggregator.c */

static int run_archive(const source_ctx *ctx, intel_sink *sink) {
  return jo_news_svc(ctx, sink, "NEWS_ARCHIVE");
}

static const source_def news_archive_def = {
  .id = "NEWS_ARCHIVE", .collector = "osint_" "news",
  .name = "News Archive", .name_ja = "ニュースアーカイブ",
  .update_interval_sec = 0, .run = run_archive,
  .category = "news", .type = "api",
  .url = "internal://osint/news-archive",
  .description = "Search archived/older news articles for a query.",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(news_archive_def)
