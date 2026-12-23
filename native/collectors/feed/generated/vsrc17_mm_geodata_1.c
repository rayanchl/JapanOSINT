/* Verified-live mm_geodata sources (4), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

VJSON(mm_mimu_geonode_documents, "mm-mimu-geonode-documents", "Myanmar MIMU GeoNode - Documents", "Myanmar MIMU GeoNode - Documents",
  "mm_geodata", "geodata",
  "https://geonode.themimu.info/api/documents/",
  "objects",
  "en", "[\"mm\",\"geodata\",\"batch17\",\"high-penetrancy\"]", 86400,
  "Documents attached to Myanmar datasets (licences, methodology notes). Fields: id, title, abstract, category__gn_description, date, detail_url, owner__username, uuid.");

VJSON(mm_mimu_geonode_maps, "mm-mimu-geonode-maps", "Myanmar MIMU GeoNode - Maps", "Myanmar MIMU GeoNode - Maps",
  "mm_geodata", "geodata",
  "https://geonode.themimu.info/api/maps/",
  "objects",
  "en", "[\"mm\",\"geodata\",\"batch17\",\"high-penetrancy\"]", 86400,
  "Published Myanmar map compositions (e.g. 'Nay Pyi Taw Villages'). Fields: id, title, abstract, date, detail_url, owner__username, thumbnail_url, uuid.");

VJSON(mm_mimu_geonode_profiles, "mm-mimu-geonode-profiles", "Myanmar MIMU GeoNode - Contributor Profiles", "Myanmar MIMU GeoNode - Contributor Profiles",
  "mm_geodata", "geodata",
  "https://geonode.themimu.info/api/profiles/",
  "objects",
  "en", "[\"mm\",\"geodata\",\"batch17\",\"high-penetrancy\"]", 86400,
  "17 contributor accounts behind the Myanmar layers. Fields: id, username, first_name, last_name, organization, position, city, country, email, date_joined, layers_count, maps_count, documents_count, profile_detail_url, activity_stream_url. Turns each layer's owner__username into a named person/organisation - the person-behind-the-record pivot for this GeoNode.");
