/* Batch 72 - NHS England prescribing: the English Prescribing Data (EPD),
 * read through the NHS Business Services Authority portal's SQL endpoint.
 *
 * The EPD is one table a month (EPD_201401 .. the newest), each about 18
 * million lines and 6.3 GB as a CSV file - too large for one response, which
 * is why batch 71 left the files out. The portal answers BigQuery SQL against
 * one table per request (`resource_id` must name the table the SQL reads; a
 * wildcard or a second table is refused with HTTP 400), so:
 *
 *  - the newest month is read whole, in order of a SHA-256 of each line
 *    (`TO_HEX(SHA256(TO_JSON_STRING(t)))`, 18,028,354 distinct of 18,028,356
 *    lines in EPD_202506 - byte-identical lines collapse, nothing else), as a
 *    keyset walk of 20,000 lines a request (30,000 answers, 40,000 is refused
 *    by BigQuery), over a cycle of runs, and replaces the previous month once
 *    it is whole (hpengine.h `snapshot`);
 *  - every month's totals per prescriber and per substance walk BACKWARDS one
 *    month a request, each record carrying the month before it (PREV_MONTH,
 *    NULL at January 2014, which ends the walk);
 *  - two lookups answer for the newest month by prescriber and by drug.
 *
 * The newest month is the first `/epd_` link of the dataset page
 * (index_capture), which lists the files newest first. Columns differ across
 * the series (STP_NAME until mid-2022, ICB_NAME after), so the totals read
 * only the columns every month has. Measured 2026-12-06.
 *
 * SIZE, measured 2026-12-07 through the engine (three runs of one 20,000-line
 * request against one scratch database): 115.4 and 115.1 MB of growth a
 * request, 5.8 KB a stored line (intel_items 2.0 KB, FTS content and data
 * 2.0 KB, indexes the rest). A month of 18,028,354 lines is therefore about
 * 104 GB, and `snapshot` keeps the old month until the new one is whole, so
 * the peak is about 208 GB; supersede frees pages to SQLite's freelist
 * (auto_vacuum is off) and the file never shrinks. The rows are excluded from
 * the embedding pod's default set (core/embed_pod.c SEL_TYPE). Read
 * docs/infra-lock-and-batch72-2026-12-07.md before enabling this row on a
 * disk smaller than that.
 */
#include "lib/hpengine.h"

static const hp_source HP3B72_NHSBSA_EPD[] = {
  { .id = "UK_NHSBSA_EPD_LATEST_MONTH", .name = "NHSBSA English Prescribing Data - every row of the newest month",
    .name_ja = "NHSBSA English Prescribing Data - every row of the newest month",
    .category = "health", .portal = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .record_type = "prescribing-line",
    .tags = "\"nhs\",\"prescribing\",\"open-data\",\"uk\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .index_url = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .index_href_must = "/epd_", .index_capture = "/epd_",
    .url = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20TO_"
           "HEX(SHA256(TO_JSON_STRING(t)))%20AS%20ROW_KEY,%20CONCAT(t.PRACTICE_NAME,%20%27%20-%20%27,%20t.BNF_DE"
           "SCRIPTION)%20AS%20TITLE,%20t.*%20FROM%20%60EPD_{idx}%60%20t%20ORDER%20BY%20ROW_KEY%20LIMIT%2020000",
    .next_tmpl = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20TO_"
           "HEX(SHA256(TO_JSON_STRING(t)))%20AS%20ROW_KEY,%20CONCAT(t.PRACTICE_NAME,%20%27%20-%20%27,%20t.BNF_DE"
           "SCRIPTION)%20AS%20TITLE,%20t.*%20FROM%20%60EPD_{idx}%60%20t%20WHERE%20TO_HEX(SHA256(TO_JSON_STRING(t"
           ")))%20%3E%20%27{v}%27%20ORDER%20BY%20ROW_KEY%20LIMIT%2020000",
    .array_path = "result.result.records",
    .next_path = "result.result.records.$last.ROW_KEY",
    .id_keys = "ROW_KEY", .title_keys = "TITLE",
    .timeout_ms = 120000,
    .page_max = 100, .page_resume = 1, .snapshot = 1, .interval = 86400,
    .description = "Every line of the newest month of NHS England's English Prescribing Data: for each GP practice, clin"
           "ic or other prescribing organisation, each BNF presentation prescribed and dispensed in the month, w"
           "ith items, quantity, net ingredient cost and actual cost (about 18 million lines a month, 9,249 pres"
           "cribing organisations and 21,430 presentations in June 2025). The month is the newest file the datas"
           "et page lists; it is read through the portal's SQL endpoint 20,000 lines a request in order of a SHA"
           "-256 of each line, 100 requests a run, resuming where the last run stopped. When a month has been re"
           "ad whole the previous month's lines are deleted, so the store holds one month, and two while the next"
           " is read. Measured 2026-12-06 on EPD_202506: 18,028,356 lines, 18,028,354 distinct, so two byte-iden"
           "tical lines collapse. Measured 2026-12-07 over 60,000 lines: 5.8 KB of database a stored line with i"
           "ts full-text index, so a month is about 104 GB and the two-month peak about 208 GB; deleted pages ar"
           "e reused, not returned to the disk. Not embedded for semantic search by default.", },
  { .id = "UK_NHSBSA_EPD_PRACTICE_MONTHLY", .name = "NHSBSA English Prescribing Data - monthly totals per prescriber, every month",
    .name_ja = "NHSBSA English Prescribing Data - monthly totals per prescriber, every month",
    .category = "health", .portal = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .record_type = "prescribing-practice-month",
    .tags = "\"nhs\",\"prescribing\",\"open-data\",\"uk\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .index_url = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .index_href_must = "/epd_", .index_capture = "/epd_",
    .url = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20CON"
           "CAT(CAST(YEAR_MONTH%20AS%20STRING),%20%27%7C%27,%20PRACTICE_CODE)%20AS%20ROW_KEY,%20CONCAT(ANY_VALUE"
           "(PRACTICE_NAME),%20%27%20(%27,%20PRACTICE_CODE,%20%27)%20%27,%20CAST(YEAR_MONTH%20AS%20STRING))%20AS"
           "%20TITLE,%20YEAR_MONTH,%20PRACTICE_CODE,%20ANY_VALUE(PRACTICE_NAME)%20AS%20PRACTICE_NAME,%20ANY_VALU"
           "E(ADDRESS_1)%20AS%20ADDRESS_1,%20ANY_VALUE(ADDRESS_2)%20AS%20ADDRESS_2,%20ANY_VALUE(ADDRESS_3)%20AS%"
           "20ADDRESS_3,%20ANY_VALUE(ADDRESS_4)%20AS%20ADDRESS_4,%20ANY_VALUE(POSTCODE)%20AS%20POSTCODE,%20ANY_V"
           "ALUE(PCO_NAME)%20AS%20PCO_NAME,%20ANY_VALUE(PCO_CODE)%20AS%20PCO_CODE,%20ANY_VALUE(REGIONAL_OFFICE_N"
           "AME)%20AS%20REGIONAL_OFFICE_NAME,%20SUM(ITEMS)%20AS%20ITEMS,%20SUM(TOTAL_QUANTITY)%20AS%20TOTAL_QUAN"
           "TITY,%20ROUND(SUM(NIC),%202)%20AS%20NIC,%20ROUND(SUM(ACTUAL_COST),%202)%20AS%20ACTUAL_COST,%20COUNT("
           "*)%20AS%20LINES,%20COUNT(DISTINCT%20BNF_CODE)%20AS%20PRESENTATIONS,%20COUNT(DISTINCT%20BNF_CHEMICAL_"
           "SUBSTANCE)%20AS%20SUBSTANCES,%20IF(YEAR_MONTH%20%3E%20201401,%20FORMAT_DATE(%27%25Y%25m%27,%20DATE_S"
           "UB(PARSE_DATE(%27%25Y%25m%27,%20CAST(YEAR_MONTH%20AS%20STRING)),%20INTERVAL%201%20MONTH)),%20NULL)%2"
           "0AS%20PREV_MONTH%20FROM%20%60EPD_{idx}%60%20GROUP%20BY%20YEAR_MONTH,%20PRACTICE_CODE%20ORDER%20BY%20"
           "PRACTICE_CODE%20LIMIT%2030000",
    .next_tmpl = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{v}&sql=SELECT%20CONCA"
           "T(CAST(YEAR_MONTH%20AS%20STRING),%20%27%7C%27,%20PRACTICE_CODE)%20AS%20ROW_KEY,%20CONCAT(ANY_VALUE(P"
           "RACTICE_NAME),%20%27%20(%27,%20PRACTICE_CODE,%20%27)%20%27,%20CAST(YEAR_MONTH%20AS%20STRING))%20AS%2"
           "0TITLE,%20YEAR_MONTH,%20PRACTICE_CODE,%20ANY_VALUE(PRACTICE_NAME)%20AS%20PRACTICE_NAME,%20ANY_VALUE("
           "ADDRESS_1)%20AS%20ADDRESS_1,%20ANY_VALUE(ADDRESS_2)%20AS%20ADDRESS_2,%20ANY_VALUE(ADDRESS_3)%20AS%20"
           "ADDRESS_3,%20ANY_VALUE(ADDRESS_4)%20AS%20ADDRESS_4,%20ANY_VALUE(POSTCODE)%20AS%20POSTCODE,%20ANY_VAL"
           "UE(PCO_NAME)%20AS%20PCO_NAME,%20ANY_VALUE(PCO_CODE)%20AS%20PCO_CODE,%20ANY_VALUE(REGIONAL_OFFICE_NAM"
           "E)%20AS%20REGIONAL_OFFICE_NAME,%20SUM(ITEMS)%20AS%20ITEMS,%20SUM(TOTAL_QUANTITY)%20AS%20TOTAL_QUANTI"
           "TY,%20ROUND(SUM(NIC),%202)%20AS%20NIC,%20ROUND(SUM(ACTUAL_COST),%202)%20AS%20ACTUAL_COST,%20COUNT(*)"
           "%20AS%20LINES,%20COUNT(DISTINCT%20BNF_CODE)%20AS%20PRESENTATIONS,%20COUNT(DISTINCT%20BNF_CHEMICAL_SU"
           "BSTANCE)%20AS%20SUBSTANCES,%20IF(YEAR_MONTH%20%3E%20201401,%20FORMAT_DATE(%27%25Y%25m%27,%20DATE_SUB"
           "(PARSE_DATE(%27%25Y%25m%27,%20CAST(YEAR_MONTH%20AS%20STRING)),%20INTERVAL%201%20MONTH)),%20NULL)%20A"
           "S%20PREV_MONTH%20FROM%20%60EPD_{v}%60%20GROUP%20BY%20YEAR_MONTH,%20PRACTICE_CODE%20ORDER%20BY%20PRAC"
           "TICE_CODE%20LIMIT%2030000",
    .array_path = "result.result.records",
    .next_path = "result.result.records.$last.PREV_MONTH",
    .id_keys = "ROW_KEY", .title_keys = "TITLE",
    .timeout_ms = 120000,
    .page_max = 20, .page_resume = 1, .interval = 86400,
    .description = "Monthly prescribing totals for every GP practice, clinic and other prescribing organisation in Engla"
           "nd, for every month the English Prescribing Data publishes (January 2014 to the newest): items, tota"
           "l quantity, net ingredient cost, actual cost, and how many lines, presentations and chemical substan"
           "ces it prescribed, with its address and commissioning organisation. One request per month, computed "
           "by the portal's SQL endpoint, walking back from the newest month 20 months a run and starting over a"
           "t the newest when it reaches January 2014. Measured 2026-12-06: 9,249 organisations in June 2025, on"
           "e request of 2.7 MB in 4.6 s.", },
  { .id = "UK_NHSBSA_EPD_SUBSTANCE_MONTHLY", .name = "NHSBSA English Prescribing Data - monthly totals per drug, every month",
    .name_ja = "NHSBSA English Prescribing Data - monthly totals per drug, every month",
    .category = "health", .portal = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .record_type = "prescribing-substance-month",
    .tags = "\"nhs\",\"prescribing\",\"open-data\",\"uk\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .index_url = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .index_href_must = "/epd_", .index_capture = "/epd_",
    .url = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20CON"
           "CAT(CAST(YEAR_MONTH%20AS%20STRING),%20%27%7C%27,%20BNF_CHEMICAL_SUBSTANCE)%20AS%20ROW_KEY,%20CONCAT("
           "ANY_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR),%20%27%20%27,%20CAST(YEAR_MONTH%20AS%20STRING))%20AS%20TITLE"
           ",%20YEAR_MONTH,%20BNF_CHEMICAL_SUBSTANCE,%20ANY_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR)%20AS%20CHEMICAL_"
           "SUBSTANCE_BNF_DESCR,%20ANY_VALUE(BNF_CHAPTER_PLUS_CODE)%20AS%20BNF_CHAPTER_PLUS_CODE,%20SUM(ITEMS)%2"
           "0AS%20ITEMS,%20SUM(TOTAL_QUANTITY)%20AS%20TOTAL_QUANTITY,%20ROUND(SUM(NIC),%202)%20AS%20NIC,%20ROUND"
           "(SUM(ACTUAL_COST),%202)%20AS%20ACTUAL_COST,%20COUNT(DISTINCT%20PRACTICE_CODE)%20AS%20PRESCRIBERS,%20"
           "COUNT(DISTINCT%20BNF_CODE)%20AS%20PRESENTATIONS,%20IF(YEAR_MONTH%20%3E%20201401,%20FORMAT_DATE(%27%2"
           "5Y%25m%27,%20DATE_SUB(PARSE_DATE(%27%25Y%25m%27,%20CAST(YEAR_MONTH%20AS%20STRING)),%20INTERVAL%201%2"
           "0MONTH)),%20NULL)%20AS%20PREV_MONTH%20FROM%20%60EPD_{idx}%60%20GROUP%20BY%20YEAR_MONTH,%20BNF_CHEMIC"
           "AL_SUBSTANCE%20ORDER%20BY%20BNF_CHEMICAL_SUBSTANCE%20LIMIT%2030000",
    .next_tmpl = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{v}&sql=SELECT%20CONCA"
           "T(CAST(YEAR_MONTH%20AS%20STRING),%20%27%7C%27,%20BNF_CHEMICAL_SUBSTANCE)%20AS%20ROW_KEY,%20CONCAT(AN"
           "Y_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR),%20%27%20%27,%20CAST(YEAR_MONTH%20AS%20STRING))%20AS%20TITLE,%"
           "20YEAR_MONTH,%20BNF_CHEMICAL_SUBSTANCE,%20ANY_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR)%20AS%20CHEMICAL_SU"
           "BSTANCE_BNF_DESCR,%20ANY_VALUE(BNF_CHAPTER_PLUS_CODE)%20AS%20BNF_CHAPTER_PLUS_CODE,%20SUM(ITEMS)%20A"
           "S%20ITEMS,%20SUM(TOTAL_QUANTITY)%20AS%20TOTAL_QUANTITY,%20ROUND(SUM(NIC),%202)%20AS%20NIC,%20ROUND(S"
           "UM(ACTUAL_COST),%202)%20AS%20ACTUAL_COST,%20COUNT(DISTINCT%20PRACTICE_CODE)%20AS%20PRESCRIBERS,%20CO"
           "UNT(DISTINCT%20BNF_CODE)%20AS%20PRESENTATIONS,%20IF(YEAR_MONTH%20%3E%20201401,%20FORMAT_DATE(%27%25Y"
           "%25m%27,%20DATE_SUB(PARSE_DATE(%27%25Y%25m%27,%20CAST(YEAR_MONTH%20AS%20STRING)),%20INTERVAL%201%20M"
           "ONTH)),%20NULL)%20AS%20PREV_MONTH%20FROM%20%60EPD_{v}%60%20GROUP%20BY%20YEAR_MONTH,%20BNF_CHEMICAL_S"
           "UBSTANCE%20ORDER%20BY%20BNF_CHEMICAL_SUBSTANCE%20LIMIT%2030000",
    .array_path = "result.result.records",
    .next_path = "result.result.records.$last.PREV_MONTH",
    .id_keys = "ROW_KEY", .title_keys = "TITLE",
    .timeout_ms = 120000,
    .page_max = 40, .page_resume = 1, .interval = 86400,
    .description = "Monthly national prescribing totals for every BNF chemical substance in England, for every month the"
           " English Prescribing Data publishes: items, total quantity, net ingredient cost, actual cost, how ma"
           "ny prescribers prescribed it and in how many presentations. One request per month, walking back from"
           " the newest month 40 months a run and starting over at the newest when it reaches January 2014.", },
  { .id = "UK_NHSBSA_EPD_PRESCRIBER_LOOKUP", .name = "NHSBSA English Prescribing Data - what a prescriber prescribed (newest month)",
    .name_ja = "NHSBSA English Prescribing Data - what a prescriber prescribed (newest month)",
    .category = "health", .portal = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .record_type = "prescribing-line",
    .tags = "\"nhs\",\"prescribing\",\"open-data\",\"uk\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .index_url = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .index_href_must = "/epd_", .index_capture = "/epd_",
    .url = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20TO_"
           "HEX(SHA256(TO_JSON_STRING(t)))%20AS%20ROW_KEY,%20CONCAT(t.PRACTICE_NAME,%20%27%20-%20%27,%20t.BNF_DE"
           "SCRIPTION)%20AS%20TITLE,%20t.*%20FROM%20%60EPD_{idx}%60%20t%20WHERE%20(t.PRACTICE_CODE%20%3D%20UPPER"
           "(%27{qsql}%27)%20OR%20UPPER(t.PRACTICE_NAME)%20LIKE%20CONCAT(%27%25%27,%20UPPER(%27{qsql}%27),%20%27"
           "%25%27)%20OR%20t.POSTCODE%20%3D%20UPPER(%27{qsql}%27))%20ORDER%20BY%20ROW_KEY%20LIMIT%2020000",
    .next_tmpl = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20TO_"
           "HEX(SHA256(TO_JSON_STRING(t)))%20AS%20ROW_KEY,%20CONCAT(t.PRACTICE_NAME,%20%27%20-%20%27,%20t.BNF_DE"
           "SCRIPTION)%20AS%20TITLE,%20t.*%20FROM%20%60EPD_{idx}%60%20t%20WHERE%20(t.PRACTICE_CODE%20%3D%20UPPER"
           "(%27{qsql}%27)%20OR%20UPPER(t.PRACTICE_NAME)%20LIKE%20CONCAT(%27%25%27,%20UPPER(%27{qsql}%27),%20%27"
           "%25%27)%20OR%20t.POSTCODE%20%3D%20UPPER(%27{qsql}%27))%20AND%20TO_HEX(SHA256(TO_JSON_STRING(t)))%20%"
           "3E%20%27{v}%27%20ORDER%20BY%20ROW_KEY%20LIMIT%2020000",
    .array_path = "result.result.records",
    .next_path = "result.result.records.$last.ROW_KEY",
    .id_keys = "ROW_KEY", .title_keys = "TITLE",
    .timeout_ms = 120000,
    .page_max = 10, .interval = 0,
    .description = "Every prescribing line of the newest month for a GP practice or other prescriber, found by its ODS p"
           "ractice code (A81001), its postcode, or any part of its name: each BNF presentation it prescribed, w"
           "ith items, quantity and cost. Read through the portal's SQL endpoint; a name that matches many presc"
           "ribers is read 20,000 lines a request up to 10 requests, and the rest is disclosed.", },
  { .id = "UK_NHSBSA_EPD_DRUG_LOOKUP", .name = "NHSBSA English Prescribing Data - who prescribed a drug (newest month)",
    .name_ja = "NHSBSA English Prescribing Data - who prescribed a drug (newest month)",
    .category = "health", .portal = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .record_type = "prescribing-practice-substance",
    .tags = "\"nhs\",\"prescribing\",\"open-data\",\"uk\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .index_url = "https://opendata.nhsbsa.net/dataset/english-prescribing-data-epd",
    .index_href_must = "/epd_", .index_capture = "/epd_",
    .url = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20CON"
           "CAT(PRACTICE_CODE,%20%27%7C%27,%20BNF_CHEMICAL_SUBSTANCE)%20AS%20ROW_KEY,%20CONCAT(ANY_VALUE(PRACTIC"
           "E_NAME),%20%27%20-%20%27,%20ANY_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR))%20AS%20TITLE,%20ANY_VALUE(YEAR_"
           "MONTH)%20AS%20YEAR_MONTH,%20PRACTICE_CODE,%20ANY_VALUE(PRACTICE_NAME)%20AS%20PRACTICE_NAME,%20ANY_VA"
           "LUE(POSTCODE)%20AS%20POSTCODE,%20ANY_VALUE(PCO_NAME)%20AS%20PCO_NAME,%20BNF_CHEMICAL_SUBSTANCE,%20AN"
           "Y_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR)%20AS%20CHEMICAL_SUBSTANCE_BNF_DESCR,%20SUM(ITEMS)%20AS%20ITEMS"
           ",%20SUM(TOTAL_QUANTITY)%20AS%20TOTAL_QUANTITY,%20ROUND(SUM(NIC),%202)%20AS%20NIC,%20ROUND(SUM(ACTUAL"
           "_COST),%202)%20AS%20ACTUAL_COST,%20STRING_AGG(DISTINCT%20BNF_DESCRIPTION,%20%27%3B%20%27)%20AS%20PRE"
           "SENTATIONS%20FROM%20%60EPD_{idx}%60%20WHERE%20(UPPER(CHEMICAL_SUBSTANCE_BNF_DESCR)%20LIKE%20CONCAT(%"
           "27%25%27,%20UPPER(%27{qsql}%27),%20%27%25%27)%20OR%20BNF_CHEMICAL_SUBSTANCE%20%3D%20UPPER(%27{qsql}%"
           "27))%20GROUP%20BY%20PRACTICE_CODE,%20BNF_CHEMICAL_SUBSTANCE%20ORDER%20BY%20ROW_KEY%20LIMIT%2020000",
    .next_tmpl = "https://opendata.nhsbsa.net/api/3/action/datastore_search_sql?resource_id=EPD_{idx}&sql=SELECT%20CON"
           "CAT(PRACTICE_CODE,%20%27%7C%27,%20BNF_CHEMICAL_SUBSTANCE)%20AS%20ROW_KEY,%20CONCAT(ANY_VALUE(PRACTIC"
           "E_NAME),%20%27%20-%20%27,%20ANY_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR))%20AS%20TITLE,%20ANY_VALUE(YEAR_"
           "MONTH)%20AS%20YEAR_MONTH,%20PRACTICE_CODE,%20ANY_VALUE(PRACTICE_NAME)%20AS%20PRACTICE_NAME,%20ANY_VA"
           "LUE(POSTCODE)%20AS%20POSTCODE,%20ANY_VALUE(PCO_NAME)%20AS%20PCO_NAME,%20BNF_CHEMICAL_SUBSTANCE,%20AN"
           "Y_VALUE(CHEMICAL_SUBSTANCE_BNF_DESCR)%20AS%20CHEMICAL_SUBSTANCE_BNF_DESCR,%20SUM(ITEMS)%20AS%20ITEMS"
           ",%20SUM(TOTAL_QUANTITY)%20AS%20TOTAL_QUANTITY,%20ROUND(SUM(NIC),%202)%20AS%20NIC,%20ROUND(SUM(ACTUAL"
           "_COST),%202)%20AS%20ACTUAL_COST,%20STRING_AGG(DISTINCT%20BNF_DESCRIPTION,%20%27%3B%20%27)%20AS%20PRE"
           "SENTATIONS%20FROM%20%60EPD_{idx}%60%20WHERE%20(UPPER(CHEMICAL_SUBSTANCE_BNF_DESCR)%20LIKE%20CONCAT(%"
           "27%25%27,%20UPPER(%27{qsql}%27),%20%27%25%27)%20OR%20BNF_CHEMICAL_SUBSTANCE%20%3D%20UPPER(%27{qsql}%"
           "27))%20GROUP%20BY%20PRACTICE_CODE,%20BNF_CHEMICAL_SUBSTANCE%20HAVING%20ROW_KEY%20%3E%20%27{v}%27%20O"
           "RDER%20BY%20ROW_KEY%20LIMIT%2020000",
    .array_path = "result.result.records",
    .next_path = "result.result.records.$last.ROW_KEY",
    .id_keys = "ROW_KEY", .title_keys = "TITLE",
    .timeout_ms = 120000,
    .page_max = 10, .interval = 0,
    .description = "Every GP practice and other prescriber in England that prescribed a drug in the newest month, found "
           "by any part of the chemical substance name (amoxicillin, methadone) or its BNF code: per prescriber,"
           " the items, quantity and cost of that substance, and the presentations prescribed. Read through the "
           "portal's SQL endpoint, 20,000 prescribers a request.", },
};
HP_REGISTER_TABLE(HP3B72_NHSBSA_EPD)
