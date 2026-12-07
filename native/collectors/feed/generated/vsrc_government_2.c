/* Verified-live government sources (60), part 2.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

VRSS(gov_govuk_org_cabinet, "gov-govuk-org-cabinet", "Cabinet Office — Announcements", "英国内閣府 発表",
  "uk_gov_departments", "transparency",
  "https://www.gov.uk/government/organisations/cabinet-office.atom",
  "en", "[\"uk\",\"cabinetoffice\",\"procurement\",\"transparency\"]", 3600,
  "UK Cabinet Office announcements on government functions, procurement policy and transparency.");

VRSS(gov_govuk_org_dbt, "gov-govuk-org-dbt", "Department for Business and Trade", "英国ビジネス・貿易省",
  "uk_gov_departments", "regulator",
  "https://www.gov.uk/government/organisations/department-for-business-and-trade.atom",
  "en", "[\"uk\",\"trade\",\"business\",\"exportcontrol\"]", 3600,
  "UK Department for Business and Trade announcements including trade remedies and export controls.");

VRSS(gov_govuk_org_defra, "gov-govuk-org-defra", "Defra — Environment, Food and Rural Affairs", "英国環境・食料・農村地域省",
  "uk_gov_agencies_bodies", "regulator",
  "https://www.gov.uk/government/organisations/department-for-environment-food-rural-affairs.atom",
  "en", "[\"uk\",\"defra\",\"environment\",\"agriculture\"]", 3600,
  "UK Defra announcements on environment, farming, fisheries and biosecurity.");

VRSS(gov_govuk_org_dfe, "gov-govuk-org-dfe", "Department for Education", "英国教育省",
  "uk_gov_departments", "regulator",
  "https://www.gov.uk/government/organisations/department-for-education.atom",
  "en", "[\"uk\",\"education\",\"schools\"]", 3600,
  "UK Department for Education policy and school system announcements.");

VRSS(gov_govuk_org_dft, "gov-govuk-org-dft", "Department for Transport", "英国運輸省",
  "uk_gov_departments", "regulator",
  "https://www.gov.uk/government/organisations/department-for-transport.atom",
  "en", "[\"uk\",\"transport\",\"rail\",\"aviation\"]", 3600,
  "UK Department for Transport policy, funding and safety announcements.");

VRSS(gov_govuk_org_dhsc, "gov-govuk-org-dhsc", "Department of Health and Social Care", "英国保健・社会福祉省",
  "uk_gov_health_social", "regulator",
  "https://www.gov.uk/government/organisations/department-of-health-and-social-care.atom",
  "en", "[\"uk\",\"health\",\"socialcare\"]", 3600,
  "UK Department of Health and Social Care policy and NHS announcements.");

VRSS(gov_govuk_org_dvsa, "gov-govuk-org-dvsa", "Driver and Vehicle Standards Agency", "英国運転者・車両基準庁",
  "uk_gov_regulators", "regulator",
  "https://www.gov.uk/government/organisations/driver-and-vehicle-standards-agency.atom",
  "en", "[\"uk\",\"vehicles\",\"roadsafety\",\"enforcement\"]", 86400,
  "UK DVSA operator licensing, roadworthiness enforcement and vehicle recalls.");

VRSS(gov_govuk_org_dwp, "gov-govuk-org-dwp", "Department for Work and Pensions", "英国雇用年金省",
  "uk_gov_health_social", "regulator",
  "https://www.gov.uk/government/organisations/department-for-work-pensions.atom",
  "en", "[\"uk\",\"welfare\",\"pensions\",\"statistics\"]", 3600,
  "UK DWP benefits policy, fraud enforcement and pension announcements.");

VRSS(gov_govuk_org_ea, "gov-govuk-org-ea", "Environment Agency — Announcements", "英国環境庁 発表",
  "uk_gov_agencies_bodies", "regulator",
  "https://www.gov.uk/government/organisations/environment-agency.atom",
  "en", "[\"uk\",\"environment\",\"pollution\",\"enforcement\"]", 3600,
  "UK Environment Agency prosecutions, permits and pollution incident announcements.");

VRSS(gov_govuk_org_fsa, "gov-govuk-org-fsa", "Food Standards Agency — Announcements", "英国食品基準庁 発表",
  "uk_gov_regulators", "regulator",
  "https://www.gov.uk/government/organisations/food-standards-agency.atom",
  "en", "[\"uk\",\"foodsafety\",\"recalls\",\"regulator\"]", 3600,
  "UK Food Standards Agency food alerts, recalls and enforcement.");

VRSS(gov_govuk_org_homeoffice, "gov-govuk-org-homeoffice", "Home Office — Announcements", "英国内務省 発表",
  "uk_gov_departments", "regulator",
  "https://www.gov.uk/government/organisations/home-office.atom",
  "en", "[\"uk\",\"homeoffice\",\"immigration\",\"policing\"]", 3600,
  "UK Home Office announcements on immigration, policing and counter-terrorism.");

VRSS(gov_govuk_org_mca, "gov-govuk-org-mca", "Maritime and Coastguard Agency", "英国海事沿岸警備庁",
  "uk_gov_justice_police", "regulator",
  "https://www.gov.uk/government/organisations/maritime-and-coastguard-agency.atom",
  "en", "[\"uk\",\"maritime\",\"shipping\",\"safety\"]", 3600,
  "UK Maritime and Coastguard Agency ship detentions, safety bulletins and notices.");

VRSS(gov_govuk_org_mhra, "gov-govuk-org-mhra", "MHRA — Announcements", "英国医薬品庁 発表",
  "uk_gov_other", "regulator",
  "https://www.gov.uk/government/organisations/medicines-and-healthcare-products-regulatory-agency.atom",
  "en", "[\"uk\",\"mhra\",\"medicines\",\"devices\"]", 3600,
  "UK Medicines and Healthcare products Regulatory Agency approvals and enforcement.");

VRSS(gov_govuk_org_mmo, "gov-govuk-org-mmo", "Marine Management Organisation", "英国海洋管理機構",
  "uk_gov_other", "regulator",
  "https://www.gov.uk/government/organisations/marine-management-organisation.atom",
  "en", "[\"uk\",\"marine\",\"fisheries\",\"licensing\"]", 86400,
  "UK Marine Management Organisation fisheries enforcement and marine licensing decisions.");

VRSS(gov_govuk_org_naturalengland, "gov-govuk-org-naturalengland", "Natural England — Announcements", "英国ネイチャー・イングランド 発表",
  "uk_gov_agencies_bodies", "regulator",
  "https://www.gov.uk/government/organisations/natural-england.atom",
  "en", "[\"uk\",\"conservation\",\"licensing\"]", 86400,
  "Natural England conservation designations, licences and enforcement.");

VRSS(gov_govuk_org_ofqual, "gov-govuk-org-ofqual", "Ofqual — Announcements", "英国資格試験規制機関 発表",
  "uk_gov_regulators", "regulator",
  "https://www.gov.uk/government/organisations/ofqual.atom",
  "en", "[\"uk\",\"ofqual\",\"qualifications\"]", 86400,
  "UK Ofqual qualifications regulation decisions and enforcement.");

VRSS(gov_govuk_org_ofsted, "gov-govuk-org-ofsted", "Ofsted — Announcements", "英国教育水準局 発表",
  "uk_gov_regulators", "regulator",
  "https://www.gov.uk/government/organisations/ofsted.atom",
  "en", "[\"uk\",\"ofsted\",\"inspection\",\"education\"]", 3600,
  "UK Ofsted inspection findings and regulatory announcements.");

VRSS(gov_govuk_org_orr, "gov-govuk-org-orr", "Office of Rail and Road", "英国鉄道道路庁",
  "uk_gov_agencies_bodies", "regulator",
  "https://www.gov.uk/government/organisations/office-of-rail-and-road.atom",
  "en", "[\"uk\",\"rail\",\"roads\",\"regulator\"]", 3600,
  "UK Office of Rail and Road safety enforcement, licensing and performance data.");

VRSS(gov_govuk_org_ukhsa, "gov-govuk-org-ukhsa", "UK Health Security Agency", "英国健康安全保障庁",
  "uk_gov_health_social", "regulator",
  "https://www.gov.uk/government/organisations/uk-health-security-agency.atom",
  "en", "[\"uk\",\"health\",\"outbreaks\",\"surveillance\"]", 3600,
  "UKHSA outbreak reports, health protection guidance and surveillance updates.");

VRSS(gov_govuk_org_ukspace, "gov-govuk-org-ukspace", "UK Space Agency — Announcements", "英国宇宙庁 発表",
  "uk_gov_agencies_bodies", "regulator",
  "https://www.gov.uk/government/organisations/uk-space-agency.atom",
  "en", "[\"uk\",\"space\",\"licensing\"]", 86400,
  "UK Space Agency launch licensing, funding and programme announcements.");

VRSS(gov_govuk_policy_atom, "gov-govuk-policy-atom", "GOV.UK — Policy Papers and Consultations", "GOV.UK 政策文書・意見公募",
  "uk_gov_other", "transparency",
  "https://www.gov.uk/search/policy-papers-and-consultations.atom",
  "en", "[\"uk\",\"govuk\",\"policy\",\"consultations\"]", 3600,
  "UK policy papers and open consultations as published.");

VJSON(gov_govuk_search, "gov-govuk-search", "GOV.UK — Whole-Site Content Search", "GOV.UK 全文検索API",
  "uk_gov_other", "transparency",
  "https://www.gov.uk/api/search.json?count=50&order=-public_timestamp",
  "results",
  "en", "[\"uk\",\"govuk\",\"search\",\"announcements\"]", 3600,
  "Every newly published GOV.UK item across all departments, ordered by publication time.");

VRSS(gov_govuk_stats_atom, "gov-govuk-stats-atom", "GOV.UK — Research and Statistics", "GOV.UK 調査・統計",
  "uk_gov_other", "statistics",
  "https://www.gov.uk/search/research-and-statistics.atom",
  "en", "[\"uk\",\"govuk\",\"statistics\"]", 3600,
  "UK official statistics and research publications across all departments.");

VRSS(gov_govuk_transparency_atom, "gov-govuk-transparency-atom", "GOV.UK — Transparency and FOI Releases", "GOV.UK 情報公開・透明性資料",
  "uk_gov_other", "transparency",
  "https://www.gov.uk/search/transparency-and-freedom-of-information-releases.atom",
  "en", "[\"uk\",\"govuk\",\"foi\",\"transparency\"]", 3600,
  "UK transparency data and Freedom of Information disclosure logs.");

VJSON(gov_gr_diavgeia_orgs, "gov-gr-diavgeia-orgs", "Diavgeia — Greek Public Bodies", "Diavgeia ギリシャ公的機関一覧",
  "world_gov_agencies", "registry",
  "https://diavgeia.gov.gr/opendata/organizations.json",
  "organizations",
  "el", "[\"greece\",\"transparency\",\"registry\"]", 604800,
  "Registry of over 5,400 Greek public bodies obliged to publish decisions on Diavgeia.");

VJSON(gov_gr_diavgeia_search, "gov-gr-diavgeia-search", "Diavgeia — Greek Transparency Decisions", "Diavgeia ギリシャ行政決定公開",
  "world_gov_agencies", "transparency",
  "https://diavgeia.gov.gr/opendata/search.json?size=50",
  "decisions",
  "el", "[\"greece\",\"transparency\",\"decisions\",\"spending\"]", 3600,
  "Every administrative decision Greek public bodies must publish, including spending commitments.");

VJSON(gov_hdx_packages, "gov-hdx-packages", "OCHA HDX — Humanitarian Data Catalogue", "OCHA HDX 人道データ目録",
  "world_gov_data_portals", "transparency",
  "https://data.humdata.org/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "en", "[\"un\",\"ocha\",\"humanitarian\",\"opendata\"]", 21600,
  "UN OCHA Humanitarian Data Exchange: newly published crisis, displacement and needs datasets.");

VJSON(gov_hk_data_ckan, "gov-hk-data-ckan", "DATA.GOV.HK — Hong Kong Open Data", "DATA.GOV.HK 香港公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.gov.hk/en-data/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "en", "[\"hongkong\",\"opendata\",\"catalogue\",\"asia\"]", 86400,
  "Newly published datasets on the Hong Kong government open data portal.");

VJSON(gov_iati_registry, "gov-iati-registry", "IATI Registry — Aid Activity Publishers", "IATI 援助活動レジストリ",
  "world_gov_agencies", "transparency",
  "https://iatiregistry.org/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "en", "[\"aid\",\"iati\",\"transparency\",\"development\"]", 86400,
  "International Aid Transparency Initiative registry of donor activity files and publishers.");

VRSS(gov_ice_news, "gov-ice-news", "ICE — Newsroom", "米国ICE 報道発表",
  "world_gov_agencies", "regulator",
  "https://www.ice.gov/rss.xml",
  "en", "[\"usa\",\"ice\",\"immigration\",\"enforcement\"]", 3600,
  "US Immigration and Customs Enforcement news releases and operational announcements.");

VRSS(gov_idea_elections, "gov-idea-elections", "International IDEA — Democracy and Elections", "国際IDEA 民主主義・選挙",
  "world_gov_intergovernmental", "elections",
  "https://www.idea.int/rss.xml",
  "en", "[\"elections\",\"democracy\",\"governance\"]", 86400,
  "International IDEA analysis of electoral processes, constitutions and democratic backsliding.");

VJSON(gov_il_data_ckan, "gov-il-data-ckan", "data.gov.il — Israeli Open Data", "data.gov.il イスラエル公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.gov.il/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "he", "[\"israel\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets on the Israeli national open data portal.");

VJSON(gov_it_dati_ckan, "gov-it-dati-ckan", "dati.gov.it — Italian Open Data", "dati.gov.it イタリア公開データ",
  "world_gov_data_portals", "transparency",
  "https://www.dati.gov.it/opendata/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "it", "[\"italy\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets across the Italian national open data catalogue.");

VRSS(gov_jp_cao_news, "gov-jp-cao-news", "Cabinet Office Japan — News", "内閣府 新着情報",
  "world_gov_agencies", "transparency",
  "https://www.cao.go.jp/rss/news.rdf",
  "ja", "[\"japan\",\"cabinetoffice\",\"policy\"]", 3600,
  "Japanese Cabinet Office announcements, council papers and economic assessments.");

VRSS(gov_jp_mhlw_news, "gov-jp-mhlw-news", "MHLW Japan — New Information", "厚生労働省 新着情報",
  "world_gov_agencies", "regulator",
  "https://www.mhlw.go.jp/stf/news.rdf",
  "ja", "[\"japan\",\"mhlw\",\"health\",\"labour\"]", 3600,
  "Japan Ministry of Health, Labour and Welfare notices, statistics and approvals.");

VRSS(gov_jp_soumu_news, "gov-jp-soumu-news", "MIC Japan — News", "総務省 新着情報",
  "world_gov_agencies", "regulator",
  "https://www.soumu.go.jp/news.rdf",
  "ja", "[\"japan\",\"mic\",\"telecom\",\"localgov\"]", 3600,
  "Japan Ministry of Internal Affairs and Communications releases on telecoms and local government.");

VJSON(gov_kg_data, "gov-kg-data", "data.gov.kg — Kyrgyz Open Data", "data.gov.kg キルギス公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.gov.kg/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "ru", "[\"kyrgyzstan\",\"opendata\",\"centralasia\",\"catalogue\"]", 86400,
  "Newly published datasets on the Kyrgyz Republic national open data portal.");

VJSON(gov_lu_data, "gov-lu-data", "data.public.lu — Luxembourg Open Data", "data.public.lu ルクセンブルク公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.public.lu/api/1/datasets/?page_size=50",
  "data",
  "fr", "[\"luxembourg\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets on the Luxembourg national open data portal.");

VJSON(gov_lv_data, "gov-lv-data", "data.gov.lv — Latvian Open Data", "data.gov.lv ラトビア公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.gov.lv/dati/lv/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "lv", "[\"latvia\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets on the Latvian national open data portal.");

VJSON(gov_ma_data, "gov-ma-data", "data.gov.ma — Moroccan Open Data", "data.gov.ma モロッコ公開データ",
  "world_gov_data_portals", "transparency",
  "https://www.data.gov.ma/data/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "fr", "[\"morocco\",\"opendata\",\"africa\",\"catalogue\"]", 86400,
  "Newly published datasets on the Moroccan national open data portal.");

VJSON(gov_md_mtender, "gov-md-mtender", "MTender — Moldovan Public Procurement", "MTender モルドバ公共調達",
  "world_gov_agencies", "procurement",
  "https://public.mtender.gov.md/tenders",
  "data",
  "ro", "[\"moldova\",\"procurement\",\"tenders\",\"ocds\"]", 1800,
  "Live OCDS tender feed from Moldova's MTender e-procurement platform.");

VRSS(gov_nao_reports, "gov-nao-reports", "National Audit Office — Reports", "英国会計検査院 報告書",
  "world_gov_agencies", "transparency",
  "https://www.nao.org.uk/feed/",
  "en", "[\"uk\",\"audit\",\"oversight\",\"spending\"]", 86400,
  "UK National Audit Office value-for-money reports and investigations.");

/* 2026-11-07: modelYear was frozen at 2025. {date:%Y} reads the current calendar year as the model year:
 * measured 2026-11-07, 2025 answers 207 makes, 2026 160 and 2027 already 55. */
VJSON(gov_nhtsa_recall_makes, "gov-nhtsa-recall-makes", "NHTSA — Vehicle Makes with Open Recalls", "NHTSA リコール対象自動車メーカー",
  "world_gov_agencies", "regulator",
  "https://api.nhtsa.gov/products/vehicle/makes?issueType=r&modelYear={date:%Y}",
  "results",
  "en", "[\"usa\",\"nhtsa\",\"recalls\",\"vehicles\"]", 86400,
  "Vehicle makes with active US safety recalls for a given model year — entry point to NHTSA recall detail.");

VRSS(gov_nireland_news, "gov-nireland-news", "Northern Ireland Executive — News", "北アイルランド行政府 ニュース",
  "world_gov_agencies", "transparency",
  "https://www.northernireland.gov.uk/rss.xml",
  "en", "[\"uk\",\"northernireland\",\"devolved\"]", 3600,
  "Northern Ireland Executive departmental announcements and ministerial statements.");

VJSON(gov_nl_data_overheid, "gov-nl-data-overheid", "data.overheid.nl — Dutch Open Data", "data.overheid.nl オランダ公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.overheid.nl/data/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "nl", "[\"netherlands\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets across Dutch national and municipal government.");

VRSS(gov_nz_beehive, "gov-nz-beehive", "Beehive — New Zealand Government Releases", "ニュージーランド政府 発表",
  "world_gov_agencies", "transparency",
  "https://www.beehive.govt.nz/rss.xml",
  "en", "[\"newzealand\",\"government\",\"press\",\"pacific\"]", 3600,
  "Official New Zealand ministerial releases and speeches from the Beehive.");

VCSV(gov_ofac_alt_csv, "gov-ofac-alt-csv", "OFAC — SDN Alternate Names", "OFAC SDN別名リスト",
  "world_gov_agencies", "sanctions",
  "https://sanctionslistservice.ofac.treas.gov/api/PublicationPreview/exports/ALT.CSV",
  "en", "[\"usa\",\"ofac\",\"sanctions\",\"aliases\"]", 86400,
  "Alternate spellings, a.k.a.s and formerly-known-as names for OFAC SDN entries — essential for name matching.");

VCSV(gov_ofac_cons_csv, "gov-ofac-cons-csv", "OFAC — Consolidated Non-SDN List", "OFAC 非SDN統合リスト",
  "world_gov_agencies", "sanctions",
  "https://sanctionslistservice.ofac.treas.gov/api/PublicationPreview/exports/CONS_PRIM.CSV",
  "en", "[\"usa\",\"ofac\",\"sanctions\",\"consolidated\"]", 86400,
  "US Treasury OFAC consolidated non-SDN sanctions list (SSI, FSE, NS-MBS and related programmes).");

VRSS(gov_ohchr_news, "gov-ohchr-news", "UN Human Rights Office — News", "国連人権高等弁務官事務所 ニュース",
  "world_gov_agencies", "transparency",
  "https://www.ohchr.org/en/rss.xml",
  "en", "[\"un\",\"humanrights\",\"ohchr\"]", 3600,
  "OHCHR statements, special rapporteur communications and country human rights findings.");

VJSON(gov_ons_datasets, "gov-ons-datasets", "ONS — Open Dataset API", "英国国家統計局 データセットAPI",
  "world_gov_data_portals", "statistics",
  "https://api.beta.ons.gov.uk/v1/datasets?limit=50",
  "items",
  "en", "[\"uk\",\"ons\",\"statistics\",\"api\"]", 86400,
  "Machine-readable catalogue of ONS datasets with editions and versions.");

VRSS(gov_ons_releases, "gov-ons-releases", "ONS — Statistical Release Calendar", "英国国家統計局 公表予定",
  "world_gov_statistics", "statistics",
  "https://www.ons.gov.uk/releasecalendar?rss",
  "en", "[\"uk\",\"ons\",\"statistics\",\"calendar\"]", 86400,
  "Forthcoming and just-published UK Office for National Statistics releases.");

VJSON(gov_openfda_device_enforcement, "gov-openfda-device-enforcement", "openFDA — Device Recall Enforcement", "openFDA 医療機器回収",
  "us_health", "regulator",
  "https://api.fda.gov/device/enforcement.json?limit=50",
  "results",
  "en", "[\"usa\",\"fda\",\"recalls\",\"devices\"]", 21600,
  "Structured US medical device recall enforcement reports.");

VJSON(gov_openfda_device_event, "gov-openfda-device-event", "openFDA — Device Adverse Events", "openFDA 医療機器有害事象",
  "us_health", "regulator",
  "https://api.fda.gov/device/event.json?limit=50",
  "results",
  "en", "[\"usa\",\"fda\",\"devices\",\"adverse-events\"]", 21600,
  "MAUDE adverse-event reports for medical devices, with device, manufacturer and event narrative.");

VJSON(gov_openfda_device_recall, "gov-openfda-device-recall", "openFDA — Device Recall Records", "openFDA 医療機器回収記録",
  "us_health", "regulator",
  "https://api.fda.gov/device/recall.json?limit=50",
  "results",
  "en", "[\"usa\",\"fda\",\"devices\",\"recalls\"]", 21600,
  "Device recall records including product codes, root cause and firm action.");

VJSON(gov_openfda_drug_enforcement, "gov-openfda-drug-enforcement", "openFDA — Drug Recall Enforcement", "openFDA 医薬品回収",
  "us_health", "regulator",
  "https://api.fda.gov/drug/enforcement.json?limit=50",
  "results",
  "en", "[\"usa\",\"fda\",\"recalls\",\"drugs\"]", 21600,
  "Structured US drug recall enforcement reports with firm, reason, classification and distribution.");

VJSON(gov_openfda_drug_label, "gov-openfda-drug-label", "openFDA — Structured Drug Labels", "openFDA 医薬品添付文書",
  "us_health", "regulator",
  "https://api.fda.gov/drug/label.json?limit=50",
  "results",
  "en", "[\"usa\",\"fda\",\"drugs\",\"labels\"]", 86400,
  "Structured Product Labeling records for US-marketed drugs, including warnings and ingredients.");

VJSON(gov_openfda_food_enforcement, "gov-openfda-food-enforcement", "openFDA — Food Recall Enforcement", "openFDA 食品回収",
  "us_health", "regulator",
  "https://api.fda.gov/food/enforcement.json?limit=50",
  "results",
  "en", "[\"usa\",\"fda\",\"recalls\",\"food\"]", 21600,
  "Structured US food recall enforcement reports including contamination reason and recall depth.");

VJSON(gov_opensanctions_ch_seco, "gov-opensanctions-ch-seco", "OpenSanctions — Swiss SECO Sanctions", "OpenSanctions スイスSECO制裁リスト",
  "sanctions", "sanctions",
  "https://data.opensanctions.org/datasets/latest/ch_seco_sanctions/index.json",
  "resources",
  "en", "[\"sanctions\",\"switzerland\",\"seco\"]", 86400,
  "OpenSanctions build of the Swiss State Secretariat for Economic Affairs sanctions list.");

/* OpenSanctions collection indexes: `children` is a list of member dataset
 * NAME STRINGS and `resources` the collection's export files, so pointing the
 * emitter at `children` emitted 0 (live 2026-09-15). Same hook as
 * gov-opensanctions-securities (vsrc_finance_1.c): one {dataset, collection}
 * record per child plus each resource object, keyed `dataset,url`. */
#include "_vjson_shapes.inc"
static void osan_index_prep(cJSON *doc) {
  if (!cJSON_IsObject(doc) || cJSON_GetObjectItemCaseSensitive(doc, "records")) return;
  const char *coll = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(doc, "name"));
  cJSON *out = cJSON_AddArrayToObject(doc, "records");
  if (!out) return;
  cJSON *v;
  cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(doc, "children")) {
    if (!cJSON_IsString(v) || !v->valuestring) continue;
    cJSON *o = cJSON_CreateObject();
    if (!o) continue;
    cJSON_AddStringToObject(o, "dataset", v->valuestring);
    if (coll) cJSON_AddStringToObject(o, "collection", coll);
    cJSON_AddItemToArray(out, o);
  }
  cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(doc, "resources")) {
    if (!cJSON_IsObject(v)) continue;
    cJSON *o = cJSON_Duplicate(v, 1);
    if (!o) continue;
    if (coll && !cJSON_GetObjectItemCaseSensitive(o, "collection"))
      cJSON_AddStringToObject(o, "collection", coll);
    cJSON_AddItemToArray(out, o);
  }
}

VJSON_PREP(gov_opensanctions_debarment, "gov-opensanctions-debarment", "OpenSanctions — Debarment Collection", "OpenSanctions 入札排除コレクション",
  "sanctions", "procurement",
  "https://data.opensanctions.org/datasets/latest/debarment/index.json",
  "records",
  "en", "[\"debarment\",\"procurement\",\"global\"]", 86400,
  "Index of procurement debarment and exclusion lists from development banks and national authorities.",
  "dataset,url", osan_index_prep);

VJSON_PREP(gov_opensanctions_default, "gov-opensanctions-default", "OpenSanctions — Default Collection", "OpenSanctions 既定コレクション",
  "sanctions", "sanctions",
  "https://data.opensanctions.org/datasets/latest/default/index.json",
  "records",
  "en", "[\"sanctions\",\"pep\",\"global\"]", 86400,
  "The default OpenSanctions collection index — combined sanctions, PEP and criminal-watchlist sources.",
  "dataset,url", osan_index_prep);
