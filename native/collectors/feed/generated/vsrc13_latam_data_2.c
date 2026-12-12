/* Verified-live latam_data sources (60), part 2.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
/* VJSON_IDKEYS / VJSON_PREP: used from here down, so the include sits at the
 * top. It used to sit beside the first row that needed it, 280 lines below the
 * first row that needs it now. */
#include "_vjson_idkeys.inc"

/* id_keys "id_de_caso", MEASURED 2026-11-14 (tools/audit_distinctness.py, the TINY pass):
   the publisher's own case id, 2,000 of 2,000; the fallback was 37 distinct of 1,500. */
VJSON_IDKEYS(lat_co_covid, "lat-co-covid", "Datos Abiertos Colombia - COVID-19 confirmed cases", "コロンビア：保健 - Datos Abiertos Colombia - COVID-19 confirmed cases",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/gt2j-8ykr.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Case-level national COVID-19 register with date, municipality, age, sex and outcome.",
  "id_de_caso");

VJSON(lat_co_cuadrantes_policia, "lat-co-cuadrantes-policia", "Datos Abiertos Colombia - National Police quadrant directory", "コロンビア：治安 - Datos Abiertos Colombia - National Police quadrant directory",
  "latam_data", "security",
  "https://www.datos.gov.co/resource/jwvi-unqh.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"security\",\"data\"]", 86400,
  "Police quadrant boundaries and contact points for metropolitan and departmental commands.");

/* Scoped Socrata catalogue rows below carry `order=createdAt` (2026-11-07),
 * as their scoped siblings already do. Without it the catalogue answers in
 * relevance order, which promises nothing stable across an offset walk.
 * Measured on api.us.socrata.com: `order=createdAt` is NEWEST FIRST (NYC,
 * 3,032 datasets, first 2026-09-29; `createdAt ASC` answers 2011), the total
 * does not move, offset=3 continues the same order, and `order=frobnicate` is
 * HTTP 400 "not a supported sort". Newest-first means a dataset created during
 * the walk can repeat one record at a page seam, never skip one; the
 * 20-page ceiling is then the newest 2,000 (limit=100) or 1,000 (limit=50). */
VJSON(lat_co_datos_cat, "lat-co-datos-cat", "Datos Abiertos Colombia - Socrata catalogue (page 2)", "コロンビア：オープンデータ - Datos Abiertos Colombia - Socrata catalogue (page 2)",
  "latam_data", "opendata",
  "https://api.us.socrata.com/api/catalog/v1?domains=www.datos.gov.co&limit=100&offset=100&order=createdAt",
  "results",
  "es", "[\"col\",\"opendata\",\"data\"]", 43200,
  "Second page of the Socrata discovery catalogue for datos.gov.co, extending dataset discovery beyond the first 100.");

VJSON(lat_co_datos_cat2, "lat-co-datos-cat2", "Datos Abiertos Colombia - dataset view metadata (page 2)", "コロンビア：オープンデータ - Datos Abiertos Colombia - dataset view metadata (page 2)",
  "latam_data", "opendata",
  "https://www.datos.gov.co/api/views.json?limit=100&page=2",
  "",
  "es", "[\"col\",\"opendata\",\"data\"]", 86400,
  "Second page of Socrata view metadata for datos.gov.co.");

VJSON(lat_co_detenidos_ext, "lat-co-detenidos-ext", "Datos Abiertos Colombia - Colombians detained abroad", "コロンビア：治安 - Datos Abiertos Colombia - Colombians detained abroad",
  "latam_data", "security",
  "https://www.datos.gov.co/resource/e97j-vuf7.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"security\",\"data\"]", 86400,
  "Consular register of Colombian nationals detained overseas, by country and cause category.");

/* LEFT ALONE DELIBERATELY, and the measurement is the result. Ten sibling rows
   on this portal were re-keyed in the 2026-10-20 pass; this one was measured and
   NOT, because no key available reaches the record's granularity: the best
   single field is 961 of 1,000 — no better than the 3.85% the content hash
   already loses — and 1,000 of 1,000 needs NINE fields, of which 539 of 1,000
   rows are missing at least one. That is a key that degrades for half the
   collection, which is worse than the loss it would fix. INVIMA's device
   register repeats a medicine's row per active ingredient and per role and does
   not expose its own record granularity; writing that down IS the outcome.
   A longer key is not automatically a better one. */
VJSON(lat_co_dispositivos_med, "lat-co-dispositivos-med", "Datos Abiertos Colombia - Sanitary registrations of medical devices", "コロンビア：保健 - Datos Abiertos Colombia - Sanitary registrations of medical devices",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/y4qt-w6tk.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "INVIMA sanitary registrations for medical devices and other health technologies.");

VJSON(lat_co_divipola, "lat-co-divipola", "Datos Abiertos Colombia - DIVIPOLA municipality codes", "コロンビア：基礎データ - Datos Abiertos Colombia - DIVIPOLA municipality codes",
  "latam_data", "reference",
  "https://www.datos.gov.co/resource/gdxc-w37w.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"reference\",\"data\"]", 86400,
  "Official Colombian department and municipality codes, the join key for most national datasets.");

VJSON(lat_co_empresas_grandes, "lat-co-empresas-grandes", "Datos Abiertos Colombia - 10,000 largest companies in Colombia", "コロンビア：経済 - Datos Abiertos Colombia - 10,000 largest companies in Colombia",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/6cat-2gcs.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Supersociedades ranking of the largest Colombian companies with revenue, assets and sector.");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   25 of 1,500 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: every sampled row created 2019-11-24 (static since). */
VJSON_IDKEYS(lat_co_eva_agro, "lat-co-eva-agro", "Datos Abiertos Colombia - Municipal agricultural evaluations (EVA)", "コロンビア：環境 - Datos Abiertos Colombia - Municipal agricultural evaluations (EVA)",
  "latam_data", "environment",
  "https://www.datos.gov.co/resource/2pnw-mmge.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"environment\",\"data\"]", 86400,
  "Crop area, production and yield per municipality and crop from the national agricultural survey.",
  ":id");

/* $order=:id already pinned the page order, but the records themselves carried
 * no field jsonlist's id precedence knows, so each row keyed on a hash of its
 * title and date — and these are aggregate rows whose visible columns repeat.
 * $select=*,:id asks Socrata for its own row id alongside every column (nothing
 * is dropped) and the row is keyed on it. Verified live 2026-09-07: 500 of 500
 * distinct. */
VJSON_KEYED(lat_co_extranjeros, "lat-co-extranjeros", "Datos Abiertos Colombia - Foreign national entries to Colombia", "コロンビア：治安 - Datos Abiertos Colombia - Foreign national entries to Colombia",
  "latam_data", "security",
  "https://www.datos.gov.co/resource/96sh-4v8d.json?$limit=500&$order=:id&$select=*,:id",
  "",
  "es", "[\"col\",\"security\",\"data\"]", 86400,
  "Migracion Colombia entry records aggregated by nationality, port of entry and period.",
  ":id");

/* Socrata row id, as on lat-co-extranjeros above: 500 of 500 distinct live. */
VJSON_KEYED(lat_co_fic, "lat-co-fic", "Datos Abiertos Colombia - Collective investment fund returns", "コロンビア：経済 - Datos Abiertos Colombia - Collective investment fund returns",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/qhpu-8ixx.json?$limit=500&$order=:id&$select=*,:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Reported returns for Colombian collective investment funds (FIC) by fund and period.",
  ":id");

/* Registry sweep 2026-10-22: 10,000 / 9,917. VJSON's id precedence
   list finds no field in this Socrata record, so it fell back and collapsed
   the series. Measured over two pages before the key was touched: 1,000 of 1,000; the station register, one row per station code. */
VJSON_IDKEYS(lat_co_ideam_estaciones, "lat-co-ideam-estaciones", "Datos Abiertos Colombia - IDEAM national weather station catalogue", "コロンビア：環境 - Datos Abiertos Colombia - IDEAM national weather station catalogue",
  "latam_data", "environment",
  "https://www.datos.gov.co/resource/hp9r-jxuu.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"environment\",\"data\"]", 86400,
  "IDEAM's national hydro-meteorological station register with coordinates, altitude, status and operator.",
  "codigo");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   12 of 1,500 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: every sampled row created 2023-09-28. */
VJSON_IDKEYS(lat_co_inspeccion_sanitaria, "lat-co-inspeccion-sanitaria", "Datos Abiertos Colombia - Sanitary inspection certificates", "コロンビア：保健 - Datos Abiertos Colombia - Sanitary inspection certificates",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/qu3n-jbd7.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Import/export sanitary inspection certificates issued by INVIMA.",
  ":id");

VJSON(lat_co_ips_nivel, "lat-co-ips-nivel", "Datos Abiertos Colombia - Health institutions by complexity level", "コロンビア：保健 - Datos Abiertos Colombia - Health institutions by complexity level",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/ugc5-acjp.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Colombian IPS health institutions classified by care-complexity level and territory.");

VJSON(lat_co_labs_ambientales, "lat-co-labs-ambientales", "Datos Abiertos Colombia - Accredited environmental laboratories", "コロンビア：環境 - Datos Abiertos Colombia - Accredited environmental laboratories",
  "latam_data", "environment",
  "https://www.datos.gov.co/resource/2waz-acaa.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"environment\",\"data\"]", 86400,
  "IDEAM-accredited environmental testing laboratories with accreditation scope and validity.");

/* Registry sweep 2026-10-22: 10,000 / 6,245. VJSON's id precedence
   list finds no field in this Socrata record, so it fell back and collapsed
   the series. Measured over two pages before the key was touched: 1,000 of 1,000. The natural three-part key reaches only 983: INVIMA repeats a CUM row per ACTIVE INGREDIENT and per role, which is what the 15 remaining groups differ on. */
VJSON_IDKEYS(lat_co_medicamentos, "lat-co-medicamentos", "Datos Abiertos Colombia - Unique code of authorised medicines", "コロンビア：保健 - Datos Abiertos Colombia - Unique code of authorised medicines",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/i7cb-raxc.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "INVIMA's register of medicines with a currently valid unique medicine code (CUM).",
  /* Collision queue 2026-12-07, read WHOLE (156,281 rows in four
     $offset reads, 156,281 distinct whole records): the five-part key above
     was 143,197 — 13,084 short; + viaadministracion 152,419; + tiporol
     154,236; + atc 156,007, every row carrying all eight fields. Adding
     `cantidad` reaches 156,281, and is NOT taken: it is a quantity, and a key
     that only reaches with an amount is the one this tree declines. The 274
     groups left differ in cantidad and are kept apart inside a page by the
     content-hash guard. */
  "expediente+expedientecum+consecutivocum+principioactivo+nombrerol+viaadministracion+tiporol+atc");

VJSON(lat_co_pdet, "lat-co-pdet", "Datos Abiertos Colombia - PDET priority municipalities", "コロンビア：データ - Datos Abiertos Colombia - PDET priority municipalities",
  "latam_data", "conflict",
  "https://www.datos.gov.co/resource/idrk-ba8y.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"conflict\",\"data\"]", 86400,
  "The 170 municipalities designated for post-conflict development programmes.");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   1,230 of 1,500 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: every sampled row created 2026-04-10.
   RE-KEYED 2026-12-07 to `$record`: every one of the 42,678 rows now reads
   :created_at 2026-11-24, so the dataset was replaced wholesale after that
   reading and every :id was minted again — keyed on :id, one replace stores
   the whole register twice. Read whole the same day: 42,673 distinct whole
   records, and the best key short of all seven fields is 42,671
   (name+start+end+post+entity+CV link); the document number is 34,359
   distinct (one person, several posts). No identity is published, so the
   record itself is the key. */
VJSON_IDKEYS(lat_co_pep, "lat-co-pep", "Datos Abiertos Colombia - Politically exposed persons (PEP) register", "コロンビア：治安 - Datos Abiertos Colombia - Politically exposed persons (PEP) register",
  "latam_data", "security",
  "https://www.datos.gov.co/resource/3qxn-uc22.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"security\",\"data\"]", 86400,
  "Colombian officials classified as politically exposed persons, with post and entity.",
  "$record");

VJSON(lat_co_precio_max_medic, "lat-co-precio-max-medic", "Datos Abiertos Colombia - Regulated maximum medicine prices", "コロンビア：保健 - Datos Abiertos Colombia - Regulated maximum medicine prices",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/nauz-qkjw.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Maximum sale price per commercial presentation set by the medicine price regulator.");

VJSON(lat_co_precios_medic, "lat-co-precios-medic", "Datos Abiertos Colombia - Clicsalud medicine price thermometer", "コロンビア：保健 - Datos Abiertos Colombia - Clicsalud medicine price thermometer",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/n4dj-8r7k.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Reported transaction prices for medicines across Colombian purchasers, used to spot price outliers.");

/* Registry sweep 2026-10-22: 4,986 / 4,166. VJSON's id precedence
   list finds no field in this Socrata record, so it fell back and collapsed
   the series. Measured over two pages before the key was touched: 1,000 of 1,000, no part absent (the name composite reaches 1,000 too, but one row is missing a surname). */
VJSON_IDKEYS(lat_co_procuraduria, "lat-co-procuraduria", "Datos Abiertos Colombia - Procuraduria General staff directory", "コロンビア：政府 - Datos Abiertos Colombia - Procuraduria General staff directory",
  "latam_data", "gov",
  "https://www.datos.gov.co/resource/actn-47cb.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"gov\",\"data\"]", 86400,
  "Named officials of Colombia's Inspector General office with post and duty station.",
  "correo_electronico+cargo");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   1,063 of 1,500 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: every sampled row created 2026-04-17. */
VJSON_IDKEYS(lat_co_reps, "lat-co-reps", "Datos Abiertos Colombia - Special register of health providers and sites (REPS)", "コロンビア：保健 - Datos Abiertos Colombia - Special register of health providers and sites (REPS)",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/c36g-9fc2.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Every registered Colombian health provider and service location with services enabled and status.",
  ":id");

/* Registry sweep 2026-10-22: 10,000 emitted / 5,111 stored. VJSON's id precedence
   list finds no field in this Socrata record, so it fell back and collapsed
   the series. Measured over two pages before the key was touched: 1,000 of 1,000, no part ever absent; the record is a company PER MONTH PER ACTOR TYPE, and id_empresa alone is 984 of 1,000. */
VJSON_IDKEYS(lat_co_runt_actores, "lat-co-runt-actores", "Datos Abiertos Colombia - RUNT transport actors by municipality", "コロンビア：交通 - Datos Abiertos Colombia - RUNT transport actors by municipality",
  "latam_data", "transport",
  "https://www.datos.gov.co/resource/epfm-5fhb.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"transport\",\"data\"]", 86400,
  "Registered transport-system actors (drivers, operators, centres) per municipality and department.",
  "id_empresa+a_o+mes_nombre+tipo_actor");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   677 of 1,500 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: every sampled row created 2021-07-26 (static since). */
VJSON_IDKEYS(lat_co_rups, "lat-co-rups", "Datos Abiertos Colombia - Register of public-utility providers (RUPS)", "コロンビア：政府 - Datos Abiertos Colombia - Register of public-utility providers (RUPS)",
  "latam_data", "gov",
  "https://www.datos.gov.co/resource/4qkq-csdn.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"gov\",\"data\"]", 86400,
  "Companies registered as providers of water, energy, gas or waste services, with service and area.",
  ":id");

VJSON(lat_co_secop_integrado, "lat-co-secop-integrado", "Datos Abiertos Colombia - SECOP integrated procurement register", "コロンビア：経済 - Datos Abiertos Colombia - SECOP integrated procurement register",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/rpmr-utcd.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Consolidated view across SECOP I, SECOP II and the Tienda Virtual, one row per procurement operation.");

/* Registry sweep 2026-10-22: 1,716 / 1,619. VJSON's id precedence
   list finds no field in this Socrata record, so it fell back and collapsed
   the series. Measured over two pages before the key was touched: 1,000 of 1,000; the process URL is one per sanction. */
VJSON_IDKEYS(lat_co_secop1_multas, "lat-co-secop1-multas", "Datos Abiertos Colombia - SECOP I fines and sanctions", "コロンビア：司法 - Datos Abiertos Colombia - SECOP I fines and sanctions",
  "latam_data", "legal",
  "https://www.datos.gov.co/resource/4n4q-k399.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"legal\",\"data\"]", 86400,
  "Fines, penalties and sanctions imposed on contractors under SECOP I, with entity and cause.",
  "ruta_de_proceso");

/* Socrata row id, as on lat-co-extranjeros above: 500 of 500 distinct live. */
/* Keyed on $record since 2026-12-05 (was ":id"): the dataset is replaced
 * wholesale, so every row id is re-minted on each refresh and the whole
 * dataset was stored again; no publisher key reaches the distinct-record
 * ceiling (docs/socrata-semantic-keys-2026-11-16.tsv). Byte-identical rows
 * store once; a row the publisher revises arrives as a new record. */
VJSON_IDKEYS(lat_co_secop1_procesos, "lat-co-secop1-procesos", "Datos Abiertos Colombia - SECOP I procurement processes", "コロンビア：経済 - Datos Abiertos Colombia - SECOP I procurement processes",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/f789-7hwg.json?$limit=500&$order=:id&$select=*,:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Legacy SECOP I tender records, still the only source for older Colombian contracting.",
  "$record");

/* Registry sweep 2026-10-22: 10,000 / 6,789. VJSON's id precedence
   list finds no field in this Socrata record, so it fell back and collapsed
   the series. Measured over two pages before the key was touched: 1,000 of 1,000 distinct over two pages; the contract id, which is what the record is. */
VJSON_IDKEYS(lat_co_secop2_contratos, "lat-co-secop2-contratos", "Datos Abiertos Colombia - SECOP II electronic contracts", "コロンビア：経済 - Datos Abiertos Colombia - SECOP II electronic contracts",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/jbjy-vk9h.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Every contract awarded through Colombia's SECOP II e-procurement platform: buying entity, supplier, value, dates and contract object.",
  "id_contrato");

/* Socrata row id, as on lat-co-extranjeros above: 500 of 500 distinct live. */
VJSON_KEYED(lat_co_secop2_procesos, "lat-co-secop2-procesos", "Datos Abiertos Colombia - SECOP II procurement processes", "コロンビア：経済 - Datos Abiertos Colombia - SECOP II procurement processes",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/p6dx-8zbt.json?$limit=500&$order=:id&$select=*,:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Open and closed SECOP II tender processes with entity, estimated value, modality and status.",
  ":id");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   1,497 of 1,500 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: rows created on 10 different days, newest 2026-11-14: the dataset ACCUMULATES, so a row id survives. */
VJSON_IDKEYS(lat_co_secop2_proveedores, "lat-co-secop2-proveedores", "Datos Abiertos Colombia - SECOP II registered suppliers", "コロンビア：経済 - Datos Abiertos Colombia - SECOP II registered suppliers",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/qmzu-gj57.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Suppliers registered on SECOP II with tax id, legal form, size and registration state.",
  ":id");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   6 of 1,499 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: every sampled row created 2026-09-23. */
VJSON_IDKEYS(lat_co_simit, "lat-co-simit", "Datos Abiertos Colombia - SIMIT traffic fines register", "コロンビア：交通 - Datos Abiertos Colombia - SIMIT traffic fines register",
  "latam_data", "transport",
  "https://www.datos.gov.co/resource/72nf-y4v3.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"transport\",\"data\"]", 86400,
  "Traffic fines recorded in the national SIMIT system by infraction code and territory.",
  ":id");

/* 2026-11-09: keyed on Socrata's own row id `:id` (asked for with
 * `$select=*,:id`, since Socrata serves it only when asked). VJSON's id list
 * found nothing on these records and fell back to title+link+date, which
 * merged real rows: measured 10,000 of 10,000 distinct under :id, 3 lost a run under the fallback. `:id` is distinct on every row. */
VJSON_IDKEYS(lat_co_siri, "lat-co-siri", "Datos Abiertos Colombia - SIRI disciplinary records", "コロンビア：司法 - Datos Abiertos Colombia - SIRI disciplinary records",
  "latam_data", "legal",
  "https://www.datos.gov.co/resource/iaeu-rcn6.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"legal\",\"data\"]", 86400,
  "Disciplinary sanctions and disqualifications recorded in the Procuraduria's SIRI system.",
  ":id");

VJSON(lat_co_superfin_vigiladas, "lat-co-superfin-vigiladas", "Datos Abiertos Colombia - Entities supervised by the Superintendencia Financiera", "コロンビア：経済 - Datos Abiertos Colombia - Entities supervised by the Superintendencia Financiera",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/sr9n-792w.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Directory of banks, insurers, funds and other entities under Colombian financial supervision.");

/* Socrata row id, as on lat-co-extranjeros above: 500 of 500 distinct live. */
VJSON_KEYED(lat_co_tarifas_gas, "lat-co-tarifas-gas", "Datos Abiertos Colombia - Applied natural gas tariffs", "コロンビア：経済 - Datos Abiertos Colombia - Applied natural gas tariffs",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/ek3f-5wn4.json?$limit=500&$order=:id&$select=*,:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Natural gas tariffs actually applied by distributor, market and user class.",
  ":id");

VJSON(lat_co_tarjetas, "lat-co-tarjetas", "Datos Abiertos Colombia - Credit and debit card statistics", "コロンビア：経済 - Datos Abiertos Colombia - Credit and debit card statistics",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/h2jg-r3zg.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Card issuance and transaction volumes reported by Colombian financial institutions.");

/* Socrata row id, as on lat-co-extranjeros above: 500 of 500 distinct live. */
VJSON_KEYED(lat_co_tasas_activas, "lat-co-tasas-activas", "Datos Abiertos Colombia - Lending interest rates by credit type", "コロンビア：経済 - Datos Abiertos Colombia - Lending interest rates by credit type",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/w9zh-vetq.json?$limit=500&$order=:id&$select=*,:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Historical lending rates reported by supervised institutions, broken down by credit product.",
  ":id");

VJSON(lat_co_tasas_captacion, "lat-co-tasas-captacion", "Datos Abiertos Colombia - Deposit and money-market rates", "コロンビア：経済 - Datos Abiertos Colombia - Deposit and money-market rates",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/axk9-g2nh.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Deposit-taking rates and money-market operation rates reported to the financial supervisor.");

/* id_keys "identificador_de_la_orden", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   4 of 1,500 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: REPLACED wholesale (every sampled row created 2026-10-28), so `:id` would re-key the dataset on each refresh; this is the publisher's own order identifier and is 2,000 of 2,000. */
VJSON_IDKEYS(lat_co_tienda_virtual, "lat-co-tienda-virtual", "Datos Abiertos Colombia - Tienda Virtual del Estado Colombiano orders", "コロンビア：経済 - Datos Abiertos Colombia - Tienda Virtual del Estado Colombiano orders",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/rgxm-mmea.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Framework-agreement purchase orders placed through the state virtual store.",
  "identificador_de_la_orden");

VJSON(lat_co_trafico_portuario, "lat-co-trafico-portuario", "Datos Abiertos Colombia - Maritime port traffic", "コロンビア：交通 - Datos Abiertos Colombia - Maritime port traffic",
  "latam_data", "transport",
  "https://www.datos.gov.co/resource/5r3g-zv5z.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"transport\",\"data\"]", 86400,
  "Cargo and vessel movements through Colombian ports by port, cargo type and period.");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   1,094 of 1,115 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: rows created on 4 days, newest 2026-10-09. */
VJSON_IDKEYS(lat_co_tratados, "lat-co-tratados", "Datos Abiertos Colombia - International treaties of Colombia", "コロンビア：政府 - Datos Abiertos Colombia - International treaties of Colombia",
  "latam_data", "gov",
  "https://www.datos.gov.co/resource/fdir-hk5z.json?$select=*,:id&$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"gov\",\"data\"]", 86400,
  "Treaty register with counterpart, subject, signature and entry-into-force dates.",
  ":id");

/* Registry sweep 2026-10-22: 8,372 / 8,288. VJSON's id precedence
   list finds no field in this Socrata record, so it fell back and collapsed
   the series. Measured over two pages before the key was touched: 1,000 of 1,000; a daily FX rate IS identified by the day it applies from. */
VJSON_IDKEYS(lat_co_trm, "lat-co-trm", "Datos Abiertos Colombia - Representative market exchange rate (TRM)", "コロンビア：経済 - Datos Abiertos Colombia - Representative market exchange rate (TRM)",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/32sa-8pi3.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Daily COP/USD representative market rate as certified by the Superintendencia Financiera.",
  "vigenciadesde");

VJSON(lat_co_turismo_rnt, "lat-co-turismo-rnt", "Datos Abiertos Colombia - National tourism register (RNT)", "コロンビア：経済 - Datos Abiertos Colombia - National tourism register (RNT)",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/thwd-ivmp.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Registered tourism operators, hotels and agencies with category, municipality and status.");

VJSON(lat_co_vacunas, "lat-co-vacunas", "Datos Abiertos Colombia - Vaccines with valid sanitary registration", "コロンビア：保健 - Datos Abiertos Colombia - Vaccines with valid sanitary registration",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/ctct-gh6w.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Vaccines currently holding a valid Colombian sanitary registration, with holder and expiry.");

/* The worst of this family: the visible columns are departamento, municipio,
 * codigo_dane, clase_bien, fecha_hecho, cantidad — a recovery tally, so many
 * rows are genuinely identical on every column the hash could see while being
 * separate records upstream. Socrata's row id separates them; verified live
 * 2026-09-07, 500 of 500 distinct. */
VJSON_KEYED(lat_co_vehiculos_recuperados, "lat-co-vehiculos-recuperados", "Datos Abiertos Colombia - Vehicles recovered by the National Police", "コロンビア：治安 - Datos Abiertos Colombia - Vehicles recovered by the National Police",
  "latam_data", "security",
  "https://www.datos.gov.co/resource/dhy3-732k.json?$limit=500&$order=:id&$select=*,:id",
  "",
  "es", "[\"col\",\"security\",\"data\"]", 86400,
  "Recovered stolen vehicles with plate, make, place and date of recovery.",
  ":id");

VJSON(lat_co_zonas_militares, "lat-co-zonas-militares", "Datos Abiertos Colombia - Army zones and military districts", "コロンビア：データ - Datos Abiertos Colombia - Army zones and military districts",
  "latam_data", "conflict",
  "https://www.datos.gov.co/resource/ii2p-naes.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"conflict\",\"data\"]", 86400,
  "Colombian Army zone and military district boundaries with headquarters designation.");

/* lat-datos-ar-series: a hit is {field:{id, description, title, frequency,
 * units, …}, dataset:{title, publisher, …}} with no scalar at the top, so all
 * hits were dropped as unlabelled (0 emitted, 2026-09-14). The hook lifts the
 * series' own description (else its title) to a top-level title; the key is
 * field.id. The API pages by `start` and ignores `offset`, and serves up to
 * 1,000 per page (start=0 and start=1000 both full of distinct series of
 * count 33,154, 2026-09-15), so the URL declares both for the page walk. */
#include "_vjson_idkeys.inc"
static void datos_ar_series_prep(cJSON *doc) {
  cJSON *rec;
  cJSON_ArrayForEach(rec, cJSON_GetObjectItemCaseSensitive(doc, "data")) {
    if (!cJSON_IsObject(rec) || cJSON_GetObjectItemCaseSensitive(rec, "title"))
      continue;
    cJSON *f = cJSON_GetObjectItemCaseSensitive(rec, "field");
    const char *t =
        cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f, "description"));
    if (!t || !*t)
      t = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f, "title"));
    if (t && *t) cJSON_AddStringToObject(rec, "title", t);
  }
}

VJSON_PREP(lat_datos_ar_series, "lat-datos-ar-series", "Datos Argentina - time series search", "アルゼンチン：経済 - Datos Argentina - time series search",
  "latam_data", "economy",
  "https://apis.datos.gob.ar/series/api/search/?limit=1000&start=0",
  "data",
  "es", "[\"arg\",\"economy\",\"data\"]", 21600,
  "Searchable index of Argentine official time series with id, title, publisher, frequency and units.",
  "field.id", datos_ar_series_prep);

VJSON(lat_do_ckan_economia, "lat-do-ckan-economia", "Datos Abiertos Republica Dominicana - economy datasets", "ドミニカ共和国：オープンデータ - Datos Abiertos Republica Dominicana - economy datasets",
  "latam_data", "opendata",
  "https://datos.gob.do/api/3/action/package_search?q=economia&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"dom\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'economia': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_do_ckan_educacion, "lat-do-ckan-educacion", "Datos Abiertos Republica Dominicana - education datasets", "ドミニカ共和国：オープンデータ - Datos Abiertos Republica Dominicana - education datasets",
  "latam_data", "opendata",
  "https://datos.gob.do/api/3/action/package_search?q=educacion&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"dom\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'educacion': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_do_ckan_recent, "lat-do-ckan-recent", "Datos Abiertos Republica Dominicana - recently updated datasets", "ドミニカ共和国：オープンデータ - Datos Abiertos Republica Dominicana - recently updated datasets",
  "latam_data", "opendata",
  "https://datos.gob.do/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "es", "[\"dom\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_do_ckan_salud, "lat-do-ckan-salud", "Datos Abiertos Republica Dominicana - health datasets", "ドミニカ共和国：オープンデータ - Datos Abiertos Republica Dominicana - health datasets",
  "latam_data", "opendata",
  "https://datos.gob.do/api/3/action/package_search?q=salud&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"dom\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'salud': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_do_ckan_seguridad, "lat-do-ckan-seguridad", "Datos Abiertos Republica Dominicana - public-security datasets", "ドミニカ共和国：オープンデータ - Datos Abiertos Republica Dominicana - public-security datasets",
  "latam_data", "opendata",
  "https://datos.gob.do/api/3/action/package_search?q=seguridad&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"dom\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'seguridad': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_es_ckan_recent, "lat-es-ckan-recent", "Espirito Santo Dados Abertos - recently updated datasets", "ブラジル：オープンデータ - Espirito Santo Dados Abertos - recently updated datasets",
  "latam_data", "opendata",
  "https://dados.es.gov.br/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_fortaleza_ckan_recent, "lat-fortaleza-ckan-recent", "Prefeitura de Fortaleza Dados Abertos - recently updated datasets", "ブラジル：オープンデータ - Prefeitura de Fortaleza Dados Abertos - recently updated datasets",
  "latam_data", "opendata",
  "https://dados.fortaleza.ce.gov.br/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_fortaleza_ckan_search, "lat-fortaleza-ckan-search", "Prefeitura de Fortaleza Dados Abertos - urban-mobility datasets", "ブラジル：オープンデータ - Prefeitura de Fortaleza Dados Abertos - urban-mobility datasets",
  "latam_data", "opendata",
  "https://dados.fortaleza.ce.gov.br/api/3/action/package_search?q=mobilidade&rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'mobilidade': matching dataset titles, organisations and resource download URLs.");

VGEO(lat_geo_hub_rio2, "lat-geo-hub-rio2", "Prefeitura do Rio de Janeiro - dataset items (OGC)", "ブラジル：地理空間 - Prefeitura do Rio de Janeiro - dataset items (OGC)",
  "latam_data", "geo",
  "https://www.data.rio/api/search/v1/collections/dataset/items?limit=100&sortBy=properties.created",
  "pt", "[\"bra\",\"geo\",\"data\"]", 43200,
  "OGC API Features listing of Rio de Janeiro's open geospatial datasets with metadata records.");

VJSON(lat_go_ckan_recent, "lat-go-ckan-recent", "Goias Dados Abertos - recently updated datasets", "ブラジル：オープンデータ - Goias Dados Abertos - recently updated datasets",
  "latam_data", "opendata",
  "https://dadosabertos.go.gov.br/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_hcdn_recent, "lat-hcdn-recent", "Camara de Diputados de Argentina Datos Abiertos - recently updated datasets", "アルゼンチン：オープンデータ - Camara de Diputados de Argentina Datos Abiertos - recently updated datasets",
  "latam_data", "opendata",
  "https://datos.hcdn.gob.ar/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "es", "[\"arg\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_ibama_recent, "lat-ibama-recent", "IBAMA Dados Abertos - recently updated datasets", "ブラジル：オープンデータ - IBAMA Dados Abertos - recently updated datasets",
  "latam_data", "opendata",
  "https://dadosabertos.ibama.gov.br/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_ibge_agregados, "lat-ibge-agregados", "IBGE - SIDRA aggregate table index", "ブラジル：基礎データ - IBGE - SIDRA aggregate table index",
  "latam_data", "reference",
  "https://servicodados.ibge.gov.br/api/v3/agregados",
  "",
  "pt", "[\"bra\",\"reference\",\"data\"]", 86400,
  "Index of IBGE SIDRA statistical aggregates with table ids and survey linkage, the entry point for Brazilian official statistics.");

VJSON(lat_ibge_calendario, "lat-ibge-calendario", "IBGE - statistical release calendar", "ブラジル：基礎データ - IBGE - statistical release calendar",
  "latam_data", "reference",
  "https://servicodados.ibge.gov.br/api/v3/calendario/?qtd=100",
  "items",
  "pt", "[\"bra\",\"reference\",\"data\"]", 21600,
  "Forthcoming and just-published IBGE statistical releases with product, date and description.");
