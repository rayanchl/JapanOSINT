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
  { .id = "JO64_CKANDS_F0804EDB86", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202301",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202301",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/97a34588-b5b0-4c87-9515-34c2796cd9f0/download/scmd_provisional_202301.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202301 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33803610 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_FC86728FC9", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202302",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202302",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/1baf14b1-7213-4f45-a70a-b8f965265976/download/scmd_provisional_202302.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202302 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33459007 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_FF261624A6", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202303",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202303",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/31830d0c-e0bb-4efe-9916-551fb7a9b70a/download/scmd_provisional_202303.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202303 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34555893 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_0AEEF1BE98", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202304",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202304",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/a80422a6-f0fd-40c3-9a1b-93aaba9cdad7/download/scmd_provisional_202304.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202304 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33381883 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_6BA11ABB3B", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202305",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202305",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/cd1740a7-74b5-474b-a3d6-fb8b025f7dcf/download/scmd_provisional_202305.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202305 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34118384 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_66F41910DA", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202306",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202306",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/164beafa-018f-408f-a83b-faad6c0524a7/download/scmd_provisional_202306.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202306 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34232517 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_2512858EC9", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202307",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202307",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/883f610a-d8bc-4c86-83ec-7366da158f19/download/scmd_provisional_202307.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202307 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34038870 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_422D4519A3", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202308",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202308",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/aaba07fa-bec4-436e-8fc6-ca7e756dee42/download/scmd_provisional_202308.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202308 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33979749 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_A1EF006D55", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202309",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202309",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/9ad945bd-c4ca-42e0-b590-9221cdbc2630/download/scmd_provisional_202309.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202309 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33906920 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_C516C8F22D", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202310",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202310",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/3ce28089-9a5f-416d-87f1-b991ad3a6a8e/download/scmd_provisional_202310.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202310 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34646597 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_188A1474B6", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202311",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202311",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/22233dc9-307b-4f78-8c5f-1a0fd0d8bae6/download/scmd_provisional_202311.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202311 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34290817 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_E5161CD473", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202312",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202312",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/e23f3262-0cd8-4c50-b28b-469d66fbf677/download/scmd_provisional_202312.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202312 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33850108 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_AEE5D03088", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202401",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202401",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/062f67bf-eb8e-41e6-84e4-14a3276f1947/download/scmd_provisional_202401.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202401 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34674662 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_A3EE8292B8", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202402",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202402",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/eca8cd61-6afc-4571-b377-5a9c9a56c1a8/download/scmd_provisional_202402.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202402 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34152728 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_0A5CED46D5", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202403",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202403",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/bd34e7b2-67f9-499c-850d-39f64fa96664/download/scmd_provisional_202403.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202403 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34434582 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_D616738B4C", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202404",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202404",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/b65209e0-27c0-4f28-85cf-063737fccd68/download/scmd_provisional_202404.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202404 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34346127 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_B0B6D9328E", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202405",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202405",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/870576ac-8828-4a9c-bd66-6c251f64a49f/download/scmd_provisional_202405.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202405 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34529243 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_48E61316F9", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202406",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202406",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/a39c844f-8b04-4b06-acbb-8293269e260f/download/scmd_provisional_202406.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202406 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33957805 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_DF3D46DB5C", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202407",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202407",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/a8bcace7-602a-4c2c-af12-be49b9763835/download/scmd_provisional_202407.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202407 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35089088 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_CF38A27ADD", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202408",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202408",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/a3b9e83b-4f37-4f73-9821-b8ba8cbf826b/download/scmd_provisional_202408.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202408 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35019887 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_821125CFB9", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202409",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202409",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/12859bea-899a-417d-b7ae-9bb5cf163d9b/download/scmd_provisional_202409.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202409 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35256442 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_0A8FD234BE", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202410",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202410",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/207278a2-aa9c-45d4-a5a6-2bbf484324cb/download/scmd_provisional_202410.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202410 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (36065762 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_A265B5DD23", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202411",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202411",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/6fb9c002-9513-40a0-b5aa-975b989692cd/download/scmd_provisional_202411.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202411 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35811336 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_246936CCA3", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202412",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202412",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/5e3006c1-3ef7-4122-a2aa-1bdfc4d72138/download/scmd_provisional_202412.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202412 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35755460 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_2FE542A900", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202501",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202501",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/0adfaa61-a96a-4ca2-a709-023cd0f96bea/download/scmd_provisional_202501.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202501 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (36093488 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_D74BF63FC0", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202502",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202502",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/d0f1015c-2fa3-48b5-aaa2-76731fde7293/download/scmd_provisional_202502.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202502 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35113394 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_F2C216FCD6", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202503",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202503",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/75fbb008-677c-4905-9223-74aa6739ad5e/download/scmd_provisional_202503.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202503 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35659114 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_F07BE86813", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202504",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202504",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/759e51d7-be49-4aa3-8136-339cc34928e2/download/scmd_provisional_202504.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202504 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35220640 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_802BDB80F3", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202505",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202505",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/a33328db-540d-4a08-a809-d31faf4f3e40/download/scmd_provisional_202505.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202505 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35407120 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_CE1B771AC8", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202506",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202506",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/18c08542-8dba-4ca4-b799-81ac1df496f4/download/scmd_provisional_202506.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202506 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35270924 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_88D683F9A9", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202507",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202507",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/c7aba5b6-274c-4b36-8f7e-9d8467354591/download/scmd_provisional_202507.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202507 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35711745 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_F341E3C79B", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202508",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202508",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/203dbc6b-2c60-4597-9ea4-94897ecb1a4c/download/scmd_provisional_202508.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202508 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34870131 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_5CD06085B2", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202509",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202509",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/59d1da69-b8c6-4532-85c5-a2bf3618dd4e/download/scmd_provisional_202509.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202509 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35596891 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_845C6D6770", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202510",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202510",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/bd3d1360-6916-4b56-8c0e-7daef1a801f5/download/scmd_provisional_202510.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202510 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35884062 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_A09DC8ED96", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202511",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202511",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/e61d571e-bcff-4116-9b4e-42aa2b0579d9/download/scmd_provisional_202511.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202511 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35122117 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_B3783169BF", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202512",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202512",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/aed617d4-0263-4d85-bfb8-3701b6039474/download/scmd_provisional_202512.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202512 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35765300 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_F44FAE057D", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202601",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202601",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/098edebd-eeac-42c5-ae41-a23ad49d26aa/download/scmd_provisional_202601.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202601 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35474540 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_6D270FE2ED", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202602",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202602",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/61dc451f-6cb6-4bc6-b811-52d02dcb33a7/download/scmd_provisional_202602.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202602 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (34932759 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_0AF7ABB6D8", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202603",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202603",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/dd189269-6918-437f-b7af-bd544d5a83a8/download/scmd_provisional_202603.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202603 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35833754 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_177282AE4D", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202604",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202604",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/7a9ee88e-21ed-40d2-bcb9-e7a8adc6be89/download/scmd_provisional_202604.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202604 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35345294 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_F0CD52D6BF", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202605",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202605",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/673cd266-20af-4535-bfaa-08feab0d7ed2/download/scmd_provisional_202605.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202605 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (35021477 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_2D1791D3B2", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202606",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202606",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/5f83f6bf-ee5d-4698-9c50-3ac464a92b11/download/scmd_provisional_202606.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202606 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (42159058 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_4D339A970D", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202607",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202607",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/4112eed6-b93a-4cfd-9582-c216d4416753/download/scmd_provisional_202607.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202607 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (42487411 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO65_CKANDS_1FB30BFD8E", .name = "NHSBSA Open Data - SCMD_PROVISIONAL_202608",
    .name_ja = "NHSBSA Open Data - SCMD_PROVISIONAL_202608",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/891e0993-6a95-44b2-8e7e-c2dae9164b3a/download/scmd_provisional_202608.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (provisional): table SCMD_PROVISIONAL_202608 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (41662279 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_55FCD348FF", .name = "NHSBSA Open Data - SCMD_WIP_202204",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202204",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/11e8ff47-884d-4b9f-b2c1-35b3359d7f47/download/scmd_wip_202204.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202204 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (32964624 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_86FF81D22A", .name = "NHSBSA Open Data - SCMD_WIP_202205",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202205",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/63c6638f-1d1b-4f19-82da-0ffb0092d814/download/scmd_wip_202205.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202205 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33987979 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_1443E6C711", .name = "NHSBSA Open Data - SCMD_WIP_202206",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202206",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/186284b6-444d-4b2a-bf1e-12d0fea413b3/download/scmd_wip_202206.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202206 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33454748 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_EF6D8247C1", .name = "NHSBSA Open Data - SCMD_WIP_202207",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202207",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/bfed8840-ea76-475f-ab4f-0f3cc04e37ff/download/scmd_wip_202207.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202207 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33339250 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_9AFE816ADD", .name = "NHSBSA Open Data - SCMD_WIP_202208",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202208",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/ff070317-a9cd-48e1-9c2e-83bf5c10e69a/download/scmd_wip_202208.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202208 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33461832 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_02332143CF", .name = "NHSBSA Open Data - SCMD_WIP_202209",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202209",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/3858ee0d-b342-4963-bf24-044a6d47e6e9/download/scmd_wip_202209.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202209 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33391858 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_1B45F0C091", .name = "NHSBSA Open Data - SCMD_WIP_202210",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202210",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/707b9d2f-960d-46ad-aa8d-734e95de33f7/download/scmd_wip_202210.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202210 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33412975 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_0A17EFB81A", .name = "NHSBSA Open Data - SCMD_WIP_202211",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202211",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/405a251c-b21c-4365-94bf-cc22aef54c37/download/scmd_wip_202211.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202211 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33681612 bytes when measured). "
                   "The portal's datastore API has no row id and refuses a sort, so it cannot be paged; the file is the complete read. "
                   "Keyed on a hash of each row's own fields.", },
  { .id = "JO64_CKANDS_B215083A37", .name = "NHSBSA Open Data - SCMD_WIP_202212",
    .name_ja = "NHSBSA Open Data - SCMD_WIP_202212",
    .category = "health", .portal = "https://opendata.nhsbsa.net",
    .record_type = "dataset-record",
    .tags = "\"ckan\",\"open-data\",\"nhs\",\"uk\"",
    .mode = HP_CSV, .want = HP_ANY, .free_tier = 1,
    .url = "https://opendata.nhsbsa.net/dataset/74f3e468-095b-44c0-b957-f3766a92514e/resource/6b5d0d41-ab9a-4897-add8-d9b86e0cde26/download/scmd_wip_202212.csv",
    .id_keys = "$record",
    .title_keys = "VMP_PRODUCT_NAME",
    .interval = 2592000,
    .timeout_ms = 600000,
    .description = "Secondary care medicines data (work in progress): table SCMD_WIP_202212 of the NHS Business Services Authority open data portal, "
                   "read whole from the resource's own CSV file in one request (33398178 bytes when measured). "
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
