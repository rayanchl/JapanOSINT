/* Verified-live vn_geography sources (3), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

VJSON(vn_admin_wards, "vn-admin-wards", "Vietnam Administrative Units - Wards/Communes", "Vietnam Administrative Units - Wards/Communes",
  "vn_geography", "geography",
  "https://provinces.open-api.vn/api/w/",
  "",
  "vi", "[\"vn\",\"geography\",\"batch17\",\"high-penetrancy\"]", 86400,
  "10,051 wards/communes. Fields: name (Vietnamese, e.g. 'Phuong Phuc Xa'), code, division_type, codename, district_code linking up to the district list. Lowest-level resolver for Vietnamese addresses.");
