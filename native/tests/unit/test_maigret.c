/* tests/unit/test_maigret.c — a bot wall is not a profile, and a site is
 * probed once.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The Maigret
 * port took "status != 404" as found, so a 403 wall or a 429 stored a profile,
 * and 41 of its 42 sites were probed again by the Sherlock table in the same
 * SOCIAL_USERNAME pass with a control-handle check. Pinned:
 *   1. 403, 429, 500 and 302 are not "found"; 200 is;
 *   2. response_text: the site's not-found text on a 200 is not found;
 *   3. the Sherlock sites are recognised and skipped. */
#include "../../collectors/sources/maigret.c"
#include "_port_audit_helpers.h"

int main(void) {
  printf("test_maigret\n");
  int num_sites = (int)(sizeof sites_database / sizeof sites_database[0]);
  const site_data_t *gh = NULL, *steam = NULL;
  for (int i = 0; i < num_sites; i++) {
    if (!strcmp(sites_database[i].name, "GitHub")) gh = &sites_database[i];
    if (!strcmp(sites_database[i].name, "Steam")) steam = &sites_database[i];
  }
  pa_ok(gh && steam, "fixtures present");
  pa_ok(!maigret_found(gh, 403, "<html>blocked</html>"), "403 is not a profile");
  pa_ok(!maigret_found(gh, 429, "slow down"), "429 is not a profile");
  pa_ok(!maigret_found(gh, 500, "oops"), "500 is not a profile");
  pa_ok(!maigret_found(gh, 302, ""), "a redirect is not a profile");
  pa_ok(maigret_found(gh, 200, "<html>profile</html>"), "200 is");
  pa_ok(!maigret_found(steam, 200, "The specified profile could not be found."),
        "response_text: the site's not-found wording on a 200 is not found");
  pa_ok(in_sherlock_table("https://github.com/{}"), "GitHub is Sherlock's");
  pa_ok(!in_sherlock_table("https://stackoverflow.com/users/0/{}"), "StackOverflow is not");
  int skipped = 0;
  for (int i = 0; i < num_sites; i++) skipped += in_sherlock_table(sites_database[i].url_template);
  printf("  (%d of %d Maigret sites are read by the Sherlock table)\n", skipped, num_sites);
  pa_ok(skipped >= 40, "the duplicated sites are skipped");
  printf("test_maigret: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
