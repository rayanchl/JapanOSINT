/* collectors/pivot/table/hp_world_osint.c — passive OSIRIS osint tools the
 * catalogue did not already answer (OSIRIS, MIT: src/app/api/osint/leaks,
 * ported in the stale Node clone as server/src/world/osint/identity.js).
 *
 * Every other OSIRIS osint tool (dns, whois/rdap, certs, ip, bgp, shodan,
 * internetdb, threats, tor, hudsonrock, mac, phone, github, username,
 * crypto, fingerprint) already had a pivot here; see the world/engine-intel
 * report for the mapping. Passive only: each row asks a third-party dataset
 * about the subject, never the subject itself. */
#include "lib/hpengine.h"

static const hp_source HP_WORLD_OSINT[] = {
  /* XposedOrNot breach analytics for ONE email address (keyless). The
   * existing `xposedornot-breaches` row reads XON's breach CATALOGUE
   * (/v1/breaches); this is the per-address lookup OSIRIS's "leaks" tool
   * used. An address in no breach answers 404 {"Error":"Not found"} — the
   * upstream's own "nothing matched", an honest empty, not a clean bill:
   * XON only knows the breaches it has loaded. Email only (OSINTsaas's sweep
   * measured that a breach checker answers nothing useful for any other
   * entity type), hence want = HP_EMAIL. */
  { .id = "XON_BREACH_ANALYTICS", .name = "XposedOrNot — breaches for an email",
    .name_ja = "XposedOrNot — メールアドレスの漏洩",
    .category = "breach", .type = "api",
    .portal = "https://xposedornot.com", .record_type = "breach-exposure",
    .tags = "\"breach\",\"email\",\"xposedornot\"", .free_tier = 1,
    .want = HP_EMAIL,
    .url = "https://api.xposedornot.com/v1/breach-analytics?email={q}",
    .array_path = "ExposedBreaches.breaches_details",
    .title_keys = "breach", .id_keys = "breach", .date_keys = "xposed_date",
    .link_keys = "references",
    .description = "Every known breach an email address appears in, per XposedOrNot: "
      "breach name, domain, industry, date, exposed data classes, record count and "
      "password risk. A 404 means XON holds no breach for the address, not that the "
      "address is safe" },
};

HP_REGISTER_TABLE(HP_WORLD_OSINT)
