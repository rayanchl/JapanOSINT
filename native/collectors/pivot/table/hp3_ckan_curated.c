/* collectors/pivot/table/hp3_ckan_curated.c -- eight curated CKAN datastore
 * rows (Izmir, data.gov.il), moved off VJSON onto hpengine.
 *
 * WHY. Each of these resources was registered twice: once as a curated VJSON
 * row (batches 13 and 17, with a name and category that say what the register
 * is) and once as a generated `JO64_CKANDS_*` hp row (batch 64, named after
 * the host). Both rows of each pair were run into one database on
 * 2026-12-01 and stored THE SAME records, `_id` for `_id`
 * (docs/removed-sources-2026-12-01-ckan-twins.tsv), so one row of each pair
 * had to go. Neither was the right one to keep as it stood:
 *
 *   - the curated VJSON row titled every record "<category> <n>" ("transport
 *     1", "ip-registry 10"): no column of these tables is on VJSON's title
 *     list, and the row's own `label-keys-unmatched` notice said so on every
 *     run. It also cannot cycle, so the four large Israeli registers read
 *     their first 2,000 rows and nothing else, ever;
 *   - the generated row titled records from a real column but carried the
 *     host's name, the `open-data` category and a weekly interval, and read
 *     the same first 2,000 with no cycle either.
 *
 * So the curated id, name, category, collector, tags and interval are kept
 * and the read is hpengine's: `title_keys` on a measured name column, a page
 * the host honours, and `page_resume` where the register is larger than one
 * run reads. The eight generated twins are removed.
 *
 * WHAT IT COSTS. A VJSON uid is `<id>|<_id>` and an hpengine uid is
 * `<id>|<id>|<_id>`, so every record of these eight sources is stored under
 * a new uid. In a database that ran the VJSON rows the old rows stay until
 * tools/cleanup_stale_uids.py is run; nothing here deletes them.
 *
 * MEASURED 2026-12-01, each through the engine (the upstream's own `total`
 * beside it; data.gov.il honours limit=5000 and answers offset=1,300,000 in
 * 1.6 s):
 *
 *   afr-izmir-ds-taksi-durak-bilgileri-64a725        461 of 461
 *   afr-izmir-ds-afet-ve-acil-durum-toplanma-e62687  2,380 of 2,380
 *   afr-ilgov-ds-flydata-e83f76                      the whole board (~2,300)
 *   il-databases-registry                            32,110 of 32,110
 *   il-trademarks                                    cycles, of 364,924
 *   il-trademark-holders                             cycles, of 381,000
 *   il-patent-applications                           cycles, of 288,131
 *   il-inheritance-registrar                         cycles, of 1,302,783
 *
 * `_id` is the datastore's own sequential row id and `sort=_id asc` is the
 * stable order the cycle needs (new rows land at the tail). A resource the
 * publisher REPLACES wholesale renumbers `_id`; these tables publish no
 * other per-row identifier that was measured unique, so `_id` stays.
 */
#include "lib/hpengine.h"

static const hp_source HP3_CKAN_CURATED[] = {
  { .id = "afr-izmir-ds-taksi-durak-bilgileri-64a725",
    .name = "Izmir Metropolitan Municipality open data — taxi rank locations",
    .name_ja = "Izmir Metropolitan Municipality open data — taxi rank locations",
    .collector = "mena_gov",
    .category = "transport", .portal = "https://acikveri.bizizmir.com",
    .record_type = "transport",
    .lang = "tr",
    .tags = "\"tur\",\"opendata\",\"ckan\",\"izmir\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://acikveri.bizizmir.com/api/3/action/datastore_search?resource_id=64a72577-5f4c-404c-8842-780d88f351df&limit=1000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    .id_keys = "_id",
    .title_keys = "ADI",
    .lat_key = "ENLEM", .lon_key = "BOYLAM",
    .interval = 21600,
    .page_param = "offset",
    .page_size = 1000,
    .timeout_ms = 40000,
    .description = "Izmir's taxi ranks from the municipal CKAN datastore: rank "
      "name, district, neighbourhood, street and coordinates. 461 "
      "ranks, read whole in one request." },

  { .id = "afr-izmir-ds-afet-ve-acil-durum-toplanma-e62687",
    .name = "Izmir Metropolitan Municipality open data — disaster assembly areas",
    .name_ja = "Izmir Metropolitan Municipality open data — disaster assembly areas",
    .collector = "africa_hazard",
    .category = "hazard", .portal = "https://acikveri.bizizmir.com",
    .record_type = "hazard",
    .lang = "tr",
    .tags = "\"tur\",\"opendata\",\"ckan\",\"izmir\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://acikveri.bizizmir.com/api/3/action/datastore_search?resource_id=e626876b-f121-4101-90c2-b6db03b13d6b&limit=1000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    .id_keys = "_id",
    /* The area name repeats in every district ("1 NO LU AFET VE ACİL DURUM
     * TOPLANMA ALANI"), so the title carries the district and neighbourhood. */
    .title_keys = "ADI+ILCE+MAHALLE,ADI",
    .lat_key = "ENLEM", .lon_key = "BOYLAM",
    .interval = 21600,
    .page_param = "offset",
    .page_size = 1000,
    .timeout_ms = 40000,
    .description = "Izmir's disaster and emergency assembly areas from the "
      "municipal CKAN datastore: area name, district, neighbourhood, "
      "street, the municipality's own area code and coordinates. "
      "2,380 areas, read whole in three pages." },

  { .id = "afr-ilgov-ds-flydata-e83f76",
    .name = "data.gov.il — Israel Airports Authority — flight schedule and status",
    .name_ja = "data.gov.il — Israel Airports Authority — flight schedule and status",
    .collector = "mena_gov",
    .category = "transport", .portal = "https://data.gov.il/dataset/flydata",
    .record_type = "transport",
    .lang = "he",
    .tags = "\"isr\",\"opendata\",\"datastore\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://data.gov.il/api/3/action/datastore_search?resource_id=e83f763b-b7d7-479e-b172-ae981ddc6de5&limit=1000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    /* The board is REPLACED as it rolls forward, so `_id` is a position on
     * today's board and not a flight: carrier + flight number + scheduled
     * time + arrival/departure is the flight. */
    .id_keys = "CHOPER+CHFLTN+CHSTOL+CHAORD",
    .title_keys = "CHOPER+CHFLTN+CHLOC1T+CHRMINE,CHOPER+CHFLTN",
    .date_keys = "CHSTOL",
    .interval = 64800,
    .page_param = "offset",
    .page_size = 1000,
    .timeout_ms = 40000,
    .description = "Live arrivals and departures for Israeli airports: carrier, "
      "flight number, origin or destination, scheduled and actual "
      "times, terminal and status. About 2,300 flights on the board, "
      "read whole in three pages." },

  { .id = "il-databases-registry",
    .name = "Israel Privacy Protection Authority — registry of personal databases",
    .name_ja = "Israel Privacy Protection Authority — registry of personal databases",
    .collector = "il_government",
    .category = "government", .portal = "https://data.gov.il",
    .record_type = "government",
    .lang = "he",
    .tags = "\"il\",\"government\",\"batch17\",\"high-penetrancy\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://data.gov.il/api/3/action/datastore_search?resource_id=fd56bf5b-7918-4906-99e4-b0e5102ae268&limit=5000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    .id_keys = "_id",
    .title_keys = "שם מלא+שם המאגר,שם המאגר,שם מלא",
    .interval = 86400,
    .page_param = "offset",
    .page_size = 5000,
    .timeout_ms = 60000,
    .description = "Registered personal-data databases: database number, OWNER ID "
      "NUMBER (corporate registration number), owner full name, "
      "database name, and the owner's city, street, house number and "
      "postbox. Maps which company holds which personal dataset. "
      "32,110 databases, read whole in seven pages." },

  { .id = "il-trademarks",
    .name = "Israel Trademark Office — trademark register",
    .name_ja = "Israel Trademark Office — trademark register",
    .collector = "il_ip-registry",
    .category = "ip-registry", .portal = "https://data.gov.il",
    .record_type = "ip-registry",
    .lang = "he",
    .tags = "\"il\",\"ip-registry\",\"batch17\",\"high-penetrancy\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://data.gov.il/api/3/action/datastore_search?resource_id=6284d4a9-fdd4-45c9-a1d6-58143c7d8127&limit=1000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    .id_keys = "_id",
    .title_keys = "תיאור סימן אנגלית,שם בעל הסימן באנגלית,מספר הסימן",
    .interval = 86400,
    .page_param = "offset",
    .page_size = 1000,
    .page_resume = 1,
    .timeout_ms = 60000,
    .description = "Trademark records: mark number, figurative flag, link to the "
      "official extract on trademarks.justice.gov.il, legal state, "
      "national vs international, international mark number, and mark "
      "description in Hebrew and English. 364,924 marks, read over a "
      "cycle of 20,000 a run." },

  { .id = "il-trademark-holders",
    .name = "Israel Trademark Office — holders and licensees",
    .name_ja = "Israel Trademark Office — holders and licensees",
    .collector = "il_ip-registry",
    .category = "ip-registry", .portal = "https://data.gov.il",
    .record_type = "ip-registry",
    .lang = "he",
    .tags = "\"il\",\"ip-registry\",\"batch17\",\"high-penetrancy\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://data.gov.il/api/3/action/datastore_search?resource_id=d4a365c7-357a-4172-8815-1a6650e848e2&limit=5000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    .id_keys = "_id",
    .title_keys = "שם לקוח באנגלית,שם לקוח בעברית,מספר לקוח",
    .interval = 86400,
    .page_param = "offset",
    .page_size = 5000,
    .page_resume = 1,
    .timeout_ms = 60000,
    .description = "The owner-behind-the-mark table: national mark number, client "
      "type (individual / foreign corporation), client number, client "
      "name in Hebrew and English, client standing (owner vs "
      "licensee) and lead-client flag. 381,000 rows, read over a "
      "cycle of 100,000 a run." },

  { .id = "il-patent-applications",
    .name = "Israel Patent Office — patent applications",
    .name_ja = "Israel Patent Office — patent applications",
    .collector = "il_ip-registry",
    .category = "ip-registry", .portal = "https://data.gov.il",
    .record_type = "ip-registry",
    .lang = "he",
    .tags = "\"il\",\"ip-registry\",\"batch17\",\"high-penetrancy\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://data.gov.il/api/3/action/datastore_search?resource_id=adca9a88-bf91-462a-8a49-62381af9b588&limit=5000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    .id_keys = "_id",
    .title_keys = "שם האמצאה באנגלית,שם האמצאה בעברית,מספר בקשה",
    .interval = 86400,
    .page_param = "offset",
    .page_size = 5000,
    .page_resume = 1,
    .timeout_ms = 60000,
    .description = "Patent applications back to 1917: application number, request "
      "and filing dates, invention title in Hebrew and English, "
      "international application number and publication number. "
      "288,131 applications, read over a cycle of 100,000 a run." },

  { .id = "il-inheritance-registrar",
    .name = "Israel Registrar of Inheritance — applications filed",
    .name_ja = "Israel Registrar of Inheritance — applications filed",
    .collector = "il_legal",
    .category = "legal", .portal = "https://data.gov.il",
    .record_type = "legal",
    .lang = "he",
    .tags = "\"il\",\"legal\",\"batch17\",\"high-penetrancy\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url = "https://data.gov.il/api/3/action/datastore_search?resource_id=7691b4a2-fe1d-44ec-9f1b-9f2f0a15381b&limit=5000&offset=0&sort=_id%20asc",
    .array_path = "result.records",
    .id_keys = "_id",
    /* The table carries no name (applicants are not published): the title is
     * what kind of application it is, where and when. */
    .title_keys = "סוג בקשה+מחוז+תאריך הגשת בקשה,סוג בקשה",
    .interval = 43200,
    .page_param = "offset",
    .page_size = 5000,
    .page_resume = 1,
    .timeout_ms = 60000,
    .description = "Succession applications: filing date, application type "
      "(succession order vs probate), district, whether represented "
      "by counsel, application status, publication date and the "
      "newspaper that published the notice. 1,302,783 applications, "
      "read over a cycle of 100,000 a run." },
};
HP_REGISTER_TABLE(HP3_CKAN_CURATED)
