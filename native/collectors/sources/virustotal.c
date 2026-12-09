/* collectors/osint/sources/virustotal.c
 * OSINT service — MALWARE_ANALYSIS, once a port of OSINTsaas
 * osint_tools/virustotal.c (handle_virustotal). On-demand (interval 0);
 * ctx->entity = ip / url / hash / domain.
 *
 * FOLDED, 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The port
 * reproduced OSINTsaas's defect "faithfully", in its own words: it read
 * VIRUSTOTAL_API_KEY / VT_API_KEY and then sent NO x-apikey header
 * ("(void)api_key"), so VirusTotal v3 answered 401 to every request, and the
 * 401 was read as "no real VT verdict for this indicator; emit nothing" —
 * error=no_data for 44d88612… (the EICAR test file, which VirusTotal flags on
 * nearly every engine), measured that day. OSINTsaas's audit lists the class
 * ("auth headers built, then deliberately discarded", §4.1). The row stays
 * registered (rule 1b) and runs VIRUSTOTAL_LOOKUP's implementation
 * (malware_world.c jo_virustotal_lookup): x-apikey sent, a needs-credential
 * notice without the key, -1 on a refusal, the whole object stored, and URLs
 * looked up by their VirusTotal id as this copy did. VT_API_KEY is no longer
 * read: one variable, the one docs/ENVIRONMENT.md names.
 */
#include "source.h"

int jo_virustotal_lookup(const source_ctx *ctx, intel_sink *sink, const char *svc);  /* malware_world.c */

static int run(const source_ctx *ctx, intel_sink *sink) {
  return jo_virustotal_lookup(ctx, sink, "MALWARE_ANALYSIS");
}

static const source_def virustotal_def = {
  .id = "MALWARE_ANALYSIS", .collector = "osint_" "cyber",
  .name = "VirusTotal Malware Analysis", .name_ja = "VirusTotalマルウェア解析",
  .update_interval_sec = 0, .run = run,
  .category = "cyber", .type = "api",
  .url = "internal://osint/malware-analysis",
  .description = "Reputation for a hash/URL/domain/IP (VirusTotal).",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(virustotal_def)
