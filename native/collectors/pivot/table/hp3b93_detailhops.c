/* collectors/pivot/table/hp3b93_detailhops.c -- batch 93: detail hops wired.
 *
 * docs/detail-hops-unwired.tsv listed twelve sources whose per-record detail
 * endpoint had been proven in batches 16-17 but never walked, because the
 * side-car did not record which list field fills the detail URL (or the id was
 * hard-coded into it). Each was re-measured on 2026-12-13: the list fetched,
 * the field that fills {v} named, and the detail fetched for TWO different
 * real records (scratchpad evidence summarised in each description).
 *
 * The rows were VJSON feed collectors, which cannot walk a detail hop, so they
 * move here under the SAME ids (owner rule: ids are never renamed) and their
 * VJSON lines are removed from the vsrc files. page_walk = 1 keeps the paging
 * the VJSON walk gave them. Hops past $JO_HP_DETAIL_MAX are disclosed by the
 * engine as a truncation notice, never dropped silently.
 *
 * Not wired, with the reason in docs/detail-hops-unwired.tsv: bn-mofe-tender-
 * notices, id-jakarta-slf-buildings and sg-acra-entities-master (the detail
 * returns the list record again), de-opensensemap-box-detail (the list is one
 * hard-coded box; the registry that would feed it caps at 20 with no paging,
 * so the new row de-opensensemap-boxes below reads the one scope that fits
 * under the cap, Japan's bounding rectangle, and walks each box's sensors)
 * and us-scotus-slip-opinions-rss (the list itself is wrong data).
 *
 * This file is the maintained copy. */
#include "lib/hpengine.h"

static const hp_source HP3B93_DETAILHOPS[] = {
  { .id = "ae-careem-gbfs-discovery",
    .name = "GBFS v3 auto-discovery (PBSC/Careem BIKE)",
    .name_ja = "GBFS v3 auto-discovery (PBSC/Careem BIKE)",
    .collector = "ae_transport", .category = "transport",
    .record_type = "transport-record",
    .tags = "\"ae\",\"transport\",\"batch16\",\"high-penetrancy\",\"detail-hop\"", .lang = "en",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://careem.publicbikesystem.net/customer/gbfs/v3.0/gbfs.json",
    .array_path = "data.feeds",
    .title_keys = "name", .id_keys = "name",
    .detail_url = "{v}", .detail_key = "url",
    .detail_path = "data",
    .page_walk = 1,
    .interval = 3600,
    .description = "The feed index every GBFS system exposes: named URLs for gbfs_versions, geofencing_zones, "
      "station_information, station_status, system_information, system_pricing_plans, "
      "vehicle_types. One hop yields the whole per-system dataset list. Each of the 8 feed "
      "records ({name,url}) is followed to its own feed: station_information (227 stations with "
      "coordinates, address and capacity), vehicle_types (13), system_information and the rest, "
      "merged under detail.*. Verified 2026-12-13 on station_information, vehicle_types and "
      "system_information. Measured on the first engine run: six feeds merge whole; "
      "station_information and station_status pass the engine's 2,048-field record bound "
      "and are stamped _fields_dropped. Every station is stored whole, one record each, "
      "by gbfs-careem-bike-dubai, which reads those two feeds directly." },

  { .id = "mm-mimu-geonode-layers",
    .name = "Myanmar MIMU GeoNode - Spatial Layers",
    .name_ja = "Myanmar MIMU GeoNode - Spatial Layers",
    .collector = "mm_geodata", .category = "geodata",
    .record_type = "geodata-record",
    .tags = "\"mm\",\"geodata\",\"batch17\",\"high-penetrancy\",\"detail-hop\"", .lang = "en",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://geonode.themimu.info/api/layers/",
    .array_path = "objects",
    .title_keys = "title", .id_keys = "id",
    .detail_url = "https://geonode.themimu.info/api/layers/{v}/", .detail_key = "id",
    .page_walk = 1,
    .interval = 86400,
    .description = "77 Myanmar geospatial layers (village points by region, admin boundaries, forest cover). "
      "Fields: id, title, abstract, category__gn_description, date, detail_url, distribution_url, "
      "owner__username, csw_wkt_geometry bounding polygon, uuid. Detail fetch on id 804 returned "
      "the full metadata record (typename, workspace, store, keywords, regions, temporal extent, "
      "owner) - verified. Each layer is followed to api/layers/<id>/, which adds 38 fields the "
      "list lacks: typename (the WFS/WMS layer name behind the data), workspace, store, bbox, "
      "keywords, regions, temporal extent, purpose, constraints, data-quality statement, "
      "maintenance frequency and owner. Verified 2026-12-13 on ids 804 and 809." },

  { .id = "ph-psgc-regions",
    .name = "Philippine Standard Geographic Code - Regions",
    .name_ja = "Philippine Standard Geographic Code - Regions",
    .collector = "ph_geography", .category = "geography",
    .record_type = "geography-record",
    .tags = "\"ph\",\"geography\",\"batch17\",\"high-penetrancy\",\"detail-hop\"", .lang = "en",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://psgc.cloud/api/regions",
    .title_keys = "name", .id_keys = "code",
    .detail_url = "https://psgc.cloud/api/regions/{v}/provinces", .detail_key = "code",
    .page_walk = 1,
    .interval = 86400,
    .description = "17 regions with name and PSGC code. The detail form expands a region into its provinces, "
      "verified with code 0100000000 (4 provinces returned). Each region is followed to "
      "regions/<code>/provinces, the provinces it contains (name, code). Verified 2026-12-13: "
      "Region I gave 4, BARMM gave 6." },

  { .id = "ph-psgc-provinces",
    .name = "Philippine Standard Geographic Code - Provinces",
    .name_ja = "Philippine Standard Geographic Code - Provinces",
    .collector = "ph_geography", .category = "geography",
    .record_type = "geography-record",
    .tags = "\"ph\",\"geography\",\"batch17\",\"high-penetrancy\",\"detail-hop\"", .lang = "en",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://psgc.cloud/api/provinces",
    .title_keys = "name", .id_keys = "code",
    .detail_url = "https://psgc.cloud/api/provinces/{v}/cities-municipalities", .detail_key = "code",
    .page_walk = 1,
    .interval = 86400,
    .description = "82 provinces with name and 10-digit PSGC code. Detail endpoint returns the single province "
      "record. Each province is followed to provinces/<code>/cities-municipalities, its cities "
      "and municipalities with type, zip code and congressional district. The bare "
      "provinces/<code> endpoint returns only the list record again (measured), so the child "
      "endpoint is the hop. Verified 2026-12-13: Ilocos Norte gave 23, Maguindanao del Sur 32." },

  { .id = "ph-psgc-cities-municipalities",
    .name = "Philippine Standard Geographic Code - Cities and Municipalities",
    .name_ja = "Philippine Standard Geographic Code - Cities and Municipalities",
    .collector = "ph_geography", .category = "geography",
    .record_type = "geography-record",
    .tags = "\"ph\",\"geography\",\"batch17\",\"high-penetrancy\",\"detail-hop\"", .lang = "en",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://psgc.cloud/api/cities-municipalities",
    .title_keys = "name", .id_keys = "code",
    .detail_url = "https://psgc.cloud/api/cities-municipalities/{v}/barangays", .detail_key = "code",
    .page_walk = 1,
    .interval = 86400,
    .description = "1,656 Philippine cities/municipalities from the PSA standard classification. Fields: name, "
      "code (10-digit PSGC), type (City/Mun), zip_code, district. The PSGC code is the join key "
      "used by almost every Philippine government dataset, so this is the resolver for PH place "
      "references. Each city or municipality is followed to its barangays (the lowest Philippine "
      "administrative unit, with 10-digit codes), which no other row reads. The bare "
      "cities-municipalities/<code> endpoint returns only the list record again (measured). "
      "Verified 2026-12-13: Adams gave 1, Pikit Cluster III 8." },

  { .id = "vn-admin-provinces",
    .name = "Vietnam Administrative Units - Provinces",
    .name_ja = "Vietnam Administrative Units - Provinces",
    .collector = "vn_geography", .category = "geography",
    .record_type = "geography-record",
    .tags = "\"vn\",\"geography\",\"batch17\",\"high-penetrancy\",\"detail-hop\"", .lang = "vi",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://provinces.open-api.vn/api/v1/",
    .title_keys = "name", .id_keys = "code",
    .detail_url = "https://provinces.open-api.vn/api/v1/p/{v}?depth=2", .detail_key = "code",
    .page_walk = 1,
    .interval = 86400,
    .description = "63 provinces/centrally-run cities. Fields: name, code, division_type, codename, "
      "phone_code, districts. The detail form with depth=2 returns the province plus its 30 "
      "districts (verified on code 1, Ha Noi). The list's districts arrays are empty; each "
      "province is followed to v1/p/<code>?depth=2, which fills its districts (name, code, "
      "division type). This is the pre-July-2025 structure (63 provinces); the URL is the v1 path "
      "the old /api/ now redirects to. Verified 2026-12-13: Ha Noi gave 30 districts, Ca Mau 9." },

  { .id = "vn-admin-districts",
    .name = "Vietnam Administrative Units - Districts",
    .name_ja = "Vietnam Administrative Units - Districts",
    .collector = "vn_geography", .category = "geography",
    .record_type = "geography-record",
    .tags = "\"vn\",\"geography\",\"batch17\",\"high-penetrancy\",\"detail-hop\"", .lang = "vi",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://provinces.open-api.vn/api/v1/d/",
    .title_keys = "name", .id_keys = "code",
    .detail_url = "https://provinces.open-api.vn/api/v1/d/{v}?depth=2", .detail_key = "code",
    .page_walk = 1,
    .interval = 86400,
    .description = "696 districts. Fields: name, code, division_type, codename, province_code. The detail form "
      "with depth=2 expands a district into its wards (verified on code 1, 'Quan Ba Dinh'). The "
      "list's wards arrays are empty; each district is followed to v1/d/<code>?depth=2, which "
      "fills its wards and communes. Pre-July-2025 structure (696 districts; districts were "
      "abolished in the 2025 reform); the URL is the v1 path the old /api/d/ now redirects to. "
      "Verified 2026-12-13: Ba Dinh gave 13 wards, Ngoc Hien 7." },

  { .id = "vn-admin-provinces-v2",
    .name = "Vietnam Administrative Units - Provinces (two-tier structure since July 2025)",
    .collector = "vn_geography", .category = "geography",
    .record_type = "geography-record",
    .tags = "\"vn\",\"geography\",\"batch93\",\"detail-hop\"", .lang = "vi",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://provinces.open-api.vn/api/v2/",
    .title_keys = "name", .id_keys = "code",
    .detail_url = "https://provinces.open-api.vn/api/v2/p/{v}?depth=2", .detail_key = "code",
    .page_walk = 1,
    .interval = 86400,
    .description = "The current Vietnamese administrative structure: 34 provinces, each directly over its "
      "wards and communes (districts were abolished in the July 2025 reform). The list carries "
      "empty wards arrays; each province is followed to v2/p/<code>?depth=2, which fills them. "
      "Complements vn-admin-provinces, which reads the pre-2025 63-province structure. Verified "
      "2026-12-13: Ha Noi gave 126 wards, Ca Mau 64." },

  /* The box list de-opensensemap-box-detail could not have. /boxes has no
   * cursor at all (offset= and page= are ignored: the same first records come
   * back, measured 2026-12-13) and refuses limit > 20 with HTTP 422, so the
   * only COMPLETE read is a scope that holds fewer than 20 boxes. Japan's
   * extreme-point rectangle holds 17. page_walk = 1 is the guard for the day
   * it holds 20: a full page makes the walk ask offset=20, the upstream
   * re-serves the same records, and the engine files its repeated-page notice
   * instead of passing the cap off as the whole scope. The WHOLE world is read
   * by collectors/sources/eni_opensensemap_world.c (opensensemap-boxes-world),
   * a quadtree of rectangles that each answer fewer than 20, one pass a week;
   * this row stays the daily read of the Japan rectangle, with the per-box
   * detail hop. */
  { .id = "de-opensensemap-boxes",
    .name = "openSenseMap boxes in the Japan bounding rectangle, with their sensors",
    .collector = "de_environment", .category = "environment",
    .record_type = "environment-record",
    .tags = "\"de\",\"jp\",\"environment\",\"batch93\",\"detail-hop\"", .lang = "en",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .portal = "https://opensensemap.org/",
    .url = "https://api.opensensemap.org/boxes?bbox=122.9,20.4,154.0,45.6&limit=20",
    .title_keys = "name", .id_keys = "id",
    .detail_url = "https://api.opensensemap.org/boxes/{v}/sensors", .detail_key = "id",
    .detail_path = "sensors",
    .page_walk = 1,
    .interval = 86400,
    .description = "Every openSenseMap citizen-sensor box inside Japan's extreme-point rectangle "
      "(longitude 122.9-154.0, latitude 20.4-45.6: Yonaguni to Minamitorishima, Okinotorishima "
      "to Soya). The rectangle is the scope, so it also takes in South Korea and part of "
      "north-east China. Measured 2026-12-13: 17 boxes, 3 of them in Japan (Tsukuba, Inzai, "
      "Higashi-Matsuyama), 14 in Korea and China; the platform holds 17,251 (api /stats). "
      "Fields: id, name, model, exposure, description, link, image, createdAt, updatedAt, "
      "latitude, longitude, height. /boxes has no paging (offset and page are ignored) and "
      "refuses limit above 20, so this read is complete only while the rectangle holds fewer "
      "than 20 boxes; at 20 the engine discloses a repeated page. Each box is followed to "
      "boxes/<id>/sensors: every sensor's title, unit, sensor type, status and last "
      "measurement (value and time). Verified 2026-12-13: Tsukuba gave 7 sensors "
      "(temperature, humidity, pressure, light, UV, PM10, PM2.5), Inzai 3." },

};
HP_REGISTER_TABLE(HP3B93_DETAILHOPS)
