/* Batch 71 - NHS Business Services Authority open data, read from each
 * resource's own CSV file.
 *
 * These ids were registered in batches 64-66 as CKAN datastore rows and
 * removed on 2026-11-29 (docs/removed-sources-2026-11-23-batch68.tsv): the
 * portal's datastore is BigQuery-backed, publishes no _id and answers a sort
 * with HTTP 400, so an offset walk had no stable order and a record had no
 * identity. Each resource also publishes its table as one CSV file
 * (resource_show -> url, a 302 to object storage). Measured 2026-12-05 on
 * SCMD_WIP_202204: 32,964,624 bytes, 303,427 data rows, 303,427 distinct -
 * the datastore's own `total` for that resource. The file is a single
 * request, so there is no page seam and no order to depend on.
 *
 * NOT here: the EPD_YYYYMM resources of the same portal (English Prescribing
 * Data). Each file is about 6.3 GB and the engine holds a response in memory
 * before parsing it, so they are read through the portal's SQL endpoint
 * instead, 20,000 lines a request: hp3b72_nhsbsa_epd.c.
 *
 * REMOVED 2026-12-06: the 53 SCMD tables (secondary care medicines data,
 * provisional and work in progress). Each row is a hospital trust's ODS code,
 * a medicine, a month, a quantity and an indicative cost: about 300,000 rows a
 * month with no named person, company or contract. That is a public-health
 * statistic, not an OSINT record (SCMD_WIP_202204 alone was 303,427 rows).
 * The dental contractor tables (named providers, contract numbers, contract
 * values, practice postcodes) and the commercial pipeline (procurement titles,
 * values, dates) are entity-level and stay.
 * docs/removed-sources-2026-12-06-statistics.tsv.
 */
#include "lib/hpengine.h"

static const hp_source HP3B71_NHSBSA[] = {
  { .id = "JO65_CKANDS_33F6980817", .name = "NHSBSA Open Data - CONTRACT_ANNUAL_202404",
    .name_ja = "NHSBSA Open Data - CONTRACT_ANNUAL_202404",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/05a34fb8-b726-436c-b18b-5a60f98e7fc4/resource/51fe0f5a-7210-4747-a3f3-4e386520ddd1/download/contract_annual_202404.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental contracts, annual values: table CONTRACT_ANNUAL_202404 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (2036214 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_285A00BEE3", .name = "NHSBSA Open Data - CONTRACT_ANNUAL_202604",
    .name_ja = "NHSBSA Open Data - CONTRACT_ANNUAL_202604",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/05a34fb8-b726-436c-b18b-5a60f98e7fc4/resource/85a9e6a7-854f-4f67-9b3f-1410b35d48fb/download/contract_annual_202604.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental contracts, annual values: table CONTRACT_ANNUAL_202604 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (5189397 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_54152A5E01", .name = "NHSBSA Open Data - CONTRACT_ANNUAL_202605",
    .name_ja = "NHSBSA Open Data - CONTRACT_ANNUAL_202605",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/05a34fb8-b726-436c-b18b-5a60f98e7fc4/resource/1f4a2b42-2472-4176-8370-43496ff66f3b/download/contract_annual_202605.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental contracts, annual values: table CONTRACT_ANNUAL_202605 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (5323238 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_85AB7ED33C", .name = "NHSBSA Open Data - CONTRACT_ANNUAL_202606",
    .name_ja = "NHSBSA Open Data - CONTRACT_ANNUAL_202606",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/05a34fb8-b726-436c-b18b-5a60f98e7fc4/resource/142ec434-fdc0-4168-805e-9728c9c20c6b/download/contract_annual_202606.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental contracts, annual values: table CONTRACT_ANNUAL_202606 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (5355067 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_830E1A55E3", .name = "NHSBSA Open Data - CONTRACT_ANNUAL_202607",
    .name_ja = "NHSBSA Open Data - CONTRACT_ANNUAL_202607",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/05a34fb8-b726-436c-b18b-5a60f98e7fc4/resource/5f096cd0-e551-4087-ac72-f12cbe607f37/download/contract_annual_202607.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental contracts, annual values: table CONTRACT_ANNUAL_202607 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (5375749 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_4D76FEAFC0", .name = "NHSBSA Open Data - NHSBSA_COMMERCIAL_PIPELINE_2425_Q1",
    .name_ja = "NHSBSA Open Data - NHSBSA_COMMERCIAL_PIPELINE_2425_Q1",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/0198f311-2864-4252-9d48-104430163b36/resource/7ab831a6-6aca-4dca-861d-3d1b70a81ede/download/nhsbsa_commercial_pipeline_2425_q1.csv",
    .id_keys = "$record",
    .title_keys = "CONTRACT_TITLE",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "NHSBSA commercial pipeline: table NHSBSA_COMMERCIAL_PIPELINE_2425_Q1 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (46682 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_100A16854C", .name = "NHSBSA Open Data - UDA_CONTRACTOR_202404",
    .name_ja = "NHSBSA Open Data - UDA_CONTRACTOR_202404",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/9621bedf-c03c-4af6-9e8f-5f4afb5b780c/resource/828c0dc7-1eb1-4017-8be9-c9dfc581c901/download/uda_contractor_202404.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental activity by contractor: table UDA_CONTRACTOR_202404 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (1022508 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_60DE8BF9D9", .name = "NHSBSA Open Data - UDA_CONTRACTOR_202604",
    .name_ja = "NHSBSA Open Data - UDA_CONTRACTOR_202604",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/9621bedf-c03c-4af6-9e8f-5f4afb5b780c/resource/84c6efd6-fc03-4526-9542-a3696be3cde0/download/uda_contractor_202604.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental activity by contractor: table UDA_CONTRACTOR_202604 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (1334272 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_72A4888BF9", .name = "NHSBSA Open Data - UDA_CONTRACTOR_202605",
    .name_ja = "NHSBSA Open Data - UDA_CONTRACTOR_202605",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/9621bedf-c03c-4af6-9e8f-5f4afb5b780c/resource/354c2bbb-b8db-4df5-90d9-998ffd3efceb/download/uda_contractor_202605.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental activity by contractor: table UDA_CONTRACTOR_202605 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (1341722 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_53A086936A", .name = "NHSBSA Open Data - UDA_CONTRACTOR_202606",
    .name_ja = "NHSBSA Open Data - UDA_CONTRACTOR_202606",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/9621bedf-c03c-4af6-9e8f-5f4afb5b780c/resource/7fdf3897-166d-4231-8905-1c4094aae238/download/uda_contractor_202606.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental activity by contractor: table UDA_CONTRACTOR_202606 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (1343968 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_E4AC5177AE", .name = "NHSBSA Open Data - UDA_CONTRACTOR_202607",
    .name_ja = "NHSBSA Open Data - UDA_CONTRACTOR_202607",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/9621bedf-c03c-4af6-9e8f-5f4afb5b780c/resource/3691af09-5827-4f38-a079-5461be276238/download/uda_contractor_202607.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Dental activity by contractor: table UDA_CONTRACTOR_202607 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (1330853 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_A4E063454C", .name = "NHSBSA Open Data - UOA_CONTRACTOR_202404",
    .name_ja = "NHSBSA Open Data - UOA_CONTRACTOR_202404",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/699c9dda-e3e9-48ae-adb2-ff7fb4f9c027/resource/213bed05-bebc-415f-8f9a-3ef8a547950c/download/uoa_contractor_202404.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Orthodontic activity by contractor: table UOA_CONTRACTOR_202404 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (82633 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_495C0F81E6", .name = "NHSBSA Open Data - UOA_CONTRACTOR_202604",
    .name_ja = "NHSBSA Open Data - UOA_CONTRACTOR_202604",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/699c9dda-e3e9-48ae-adb2-ff7fb4f9c027/resource/40b505d0-a1b7-49a9-840a-e19fb4004b70/download/uoa_contractor_202604.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Orthodontic activity by contractor: table UOA_CONTRACTOR_202604 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (101244 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_0A3555A9B0", .name = "NHSBSA Open Data - UOA_CONTRACTOR_202605_FINAL",
    .name_ja = "NHSBSA Open Data - UOA_CONTRACTOR_202605_FINAL",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/699c9dda-e3e9-48ae-adb2-ff7fb4f9c027/resource/53bfc0d1-66b6-42ec-8785-cfb3c95cee15/download/uoa_contractor_202605_final.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Orthodontic activity by contractor: table UOA_CONTRACTOR_202605_FINAL of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (84017 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_F346D6FB31", .name = "NHSBSA Open Data - UOA_CONTRACTOR_202606",
    .name_ja = "NHSBSA Open Data - UOA_CONTRACTOR_202606",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/699c9dda-e3e9-48ae-adb2-ff7fb4f9c027/resource/dfebda8b-fcf9-455f-9d10-97a2ace9bdbc/download/uoa_contractor_202606.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Orthodontic activity by contractor: table UOA_CONTRACTOR_202606 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (104458 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO66_CKANDS_B6254F3D22", .name = "NHSBSA Open Data - UOA_CONTRACTOR_202607",
    .name_ja = "NHSBSA Open Data - UOA_CONTRACTOR_202607",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/699c9dda-e3e9-48ae-adb2-ff7fb4f9c027/resource/631abe8d-7675-431b-8a5c-2a782b4c577c/download/uoa_contractor_202607.csv",
    .id_keys = "$record",
    .title_keys = "PROVIDER_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Orthodontic activity by contractor: table UOA_CONTRACTOR_202607 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (104366 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
};

HP_REGISTER_TABLE(HP3B71_NHSBSA)
