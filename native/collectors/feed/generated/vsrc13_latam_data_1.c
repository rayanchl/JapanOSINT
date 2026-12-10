/* Verified-live latam_data sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

VJSON(lat_aneel_recent, "lat-aneel-recent", "ANEEL Dados Abertos - recently updated datasets", "ブラジル：オープンデータ - ANEEL Dados Abertos - recently updated datasets",
  "latam_data", "opendata",
  "https://dadosabertos.aneel.gov.br/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_ar_ckan_agro, "lat-ar-ckan-agro", "Datos Argentina - agriculture datasets", "アルゼンチン：オープンデータ - Datos Argentina - agriculture datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=agricultura&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'agricultura': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_ambiente, "lat-ar-ckan-ambiente", "Datos Argentina - environment datasets", "アルゼンチン：オープンデータ - Datos Argentina - environment datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=ambiente&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'ambiente': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_covid, "lat-ar-ckan-covid", "Datos Argentina - budget datasets", "アルゼンチン：オープンデータ - Datos Argentina - budget datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=presupuesto&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'presupuesto': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_economia, "lat-ar-ckan-economia", "Datos Argentina - economy datasets", "アルゼンチン：オープンデータ - Datos Argentina - economy datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=economia&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'economia': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_energia, "lat-ar-ckan-energia", "Datos Argentina - energy datasets", "アルゼンチン：オープンデータ - Datos Argentina - energy datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=energia&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'energia': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_justicia, "lat-ar-ckan-justicia", "Datos Argentina - justice datasets", "アルゼンチン：オープンデータ - Datos Argentina - justice datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=justicia&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'justicia': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_recent, "lat-ar-ckan-recent", "Datos Argentina - recently updated datasets", "アルゼンチン：オープンデータ - Datos Argentina - recently updated datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "es", "[\"arg\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_ar_ckan_salud, "lat-ar-ckan-salud", "Datos Argentina - health datasets", "アルゼンチン：オープンデータ - Datos Argentina - health datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=salud&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'salud': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_seguridad, "lat-ar-ckan-seguridad", "Datos Argentina - public-security datasets", "アルゼンチン：オープンデータ - Datos Argentina - public-security datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=seguridad&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'seguridad': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_ar_ckan_transporte, "lat-ar-ckan-transporte", "Datos Argentina - transport datasets", "アルゼンチン：オープンデータ - Datos Argentina - transport datasets",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?q=transporte&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'transporte': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_bcb_ptax, "lat-bcb-ptax", "Banco Central do Brasil - PTAX currency register", "ブラジル：経済 - Banco Central do Brasil - PTAX currency register",
  "latam_data", "economy",
  "https://olinda.bcb.gov.br/olinda/servico/PTAX/versao/v1/odata/Moedas?%24format=json",
  "value",
  "pt", "[\"bra\",\"economy\",\"data\"]", 21600,
  "Currencies quoted in the BCB PTAX exchange-rate service with symbol, name and type.");

VJSON(lat_br_dados_es, "lat-br-dados-es", "Espirito Santo Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Espirito Santo Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dados.es.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_br_dados_go, "lat-br-dados-go", "Goias Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Goias Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dadosabertos.go.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_br_dados_pbh, "lat-br-dados-pbh", "Belo Horizonte Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Belo Horizonte Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://ckan.pbh.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_br_dados_poa, "lat-br-dados-poa", "Porto Alegre Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Porto Alegre Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dadosabertos.poa.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_br_dados_sc, "lat-br-dados-sc", "Santa Catarina Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Santa Catarina Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dados.sc.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_br_data_rio, "lat-br-data-rio", "Prefeitura do Rio de Janeiro - open data catalogue (DCAT)", "ブラジル：オープンデータ - Prefeitura do Rio de Janeiro - open data catalogue (DCAT)",
  "latam_data", "opendata",
  "https://www.data.rio/api/feed/dcat-us/1.1.json",
  "dataset",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "DCAT-US feed of the Rio de Janeiro ArcGIS Hub: dataset titles, publishers, themes and distribution URLs.");

VJSON(lat_br_tse_ckan, "lat-br-tse-ckan", "Tribunal Superior Eleitoral Dados Abertos - electoral dataset catalogue", "ブラジル：オープンデータ - Tribunal Superior Eleitoral Dados Abertos - electoral dataset catalogue",
  "latam_data", "opendata",
  "https://dadosabertos.tse.jus.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

/* Keyed on ISPB, the central bank's institution identifier. The default
 * precedence took `code` (the COMPE clearing code), which payment institutions
 * without clearing access carry as null (8) or 0 (3): 474 emitted, 472 stored
 * on 2026-09-14. All 474 records carry a distinct ispb (2026-09-15). */
VJSON_KEYED(lat_brasilapi_banks, "lat-brasilapi-banks", "BrasilAPI - Brazilian bank register", "ブラジル：経済 - BrasilAPI - Brazilian bank register",
  "latam_data", "economy",
  "https://brasilapi.com.br/api/banks/v1",
  "",
  "pt", "[\"bra\",\"economy\",\"data\"]", 86400,
  "Every bank and payment institution with COMPE code, ISPB, full name and short name.",
  "ispb");

VJSON(lat_brasilapi_cambio, "lat-brasilapi-cambio", "BrasilAPI - quoted currencies", "ブラジル：経済 - BrasilAPI - quoted currencies",
  "latam_data", "economy",
  "https://brasilapi.com.br/api/cambio/v1/moedas",
  "",
  "pt", "[\"bra\",\"economy\",\"data\"]", 21600,
  "Currency list available from the Brazilian central bank exchange-rate service.");

VJSON(lat_brasilapi_corretoras, "lat-brasilapi-corretoras", "BrasilAPI - CVM registered brokerages", "ブラジル：経済 - BrasilAPI - CVM registered brokerages",
  "latam_data", "economy",
  "https://brasilapi.com.br/api/cvm/corretoras/v1",
  "",
  "pt", "[\"bra\",\"economy\",\"data\"]", 86400,
  "CVM-registered securities brokerages with CNPJ, trade name, address and registration status.");

VJSON(lat_brasilapi_ddd, "lat-brasilapi-ddd", "BrasilAPI - DDD 11 city coverage", "ブラジル：基礎データ - BrasilAPI - DDD 11 city coverage",
  "latam_data", "reference",
  "https://brasilapi.com.br/api/ddd/v1/11",
  ".", /* the answer is {state, cities:[<bare city-name strings>]}; path cities pointed the emitter at strings, not records, so it emitted nothing (2026-09-14). The document is the record: one row with the state and every city */
  "pt", "[\"bra\",\"reference\",\"data\"]", 86400,
  "Cities covered by Brazilian area code 11, used to geolocate phone numbers.");

VJSON(lat_brasilapi_ncm, "lat-brasilapi-ncm", "BrasilAPI - NCM customs tariff codes", "ブラジル：基礎データ - BrasilAPI - NCM customs tariff codes",
  "latam_data", "reference",
  "https://brasilapi.com.br/api/ncm/v1",
  "",
  "pt", "[\"bra\",\"reference\",\"data\"]", 86400,
  "Full Mercosur NCM tariff nomenclature with code, description and validity dates.");

VJSON(lat_brasilapi_pix, "lat-brasilapi-pix", "BrasilAPI - Pix participant directory", "ブラジル：経済 - BrasilAPI - Pix participant directory",
  "latam_data", "economy",
  "https://brasilapi.com.br/api/pix/v1/participants",
  "",
  "pt", "[\"bra\",\"economy\",\"data\"]", 86400,
  "Institutions participating in Brazil's Pix instant-payment scheme with ISPB, name and start date.");

VJSON(lat_brasilapi_taxas, "lat-brasilapi-taxas", "BrasilAPI - Brazilian reference rates", "ブラジル：経済 - BrasilAPI - Brazilian reference rates",
  "latam_data", "economy",
  "https://brasilapi.com.br/api/taxas/v1",
  "",
  "pt", "[\"bra\",\"economy\",\"data\"]", 21600,
  "Current SELIC, CDI and IPCA reference rates as published by BCB and IBGE.");

VJSON(lat_ckan_aneel, "lat-ckan-aneel", "ANEEL Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - ANEEL Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dadosabertos.aneel.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_datos_ar, "lat-ckan-datos-ar", "Datos Argentina - national dataset catalogue", "アルゼンチン：オープンデータ - Datos Argentina - national dataset catalogue",
  "latam_data", "opendata",
  "https://datos.gob.ar/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_datos_cl, "lat-ckan-datos-cl", "Datos.gob.cl - national dataset catalogue", "チリ：オープンデータ - Datos.gob.cl - national dataset catalogue",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_datos_do, "lat-ckan-datos-do", "Datos Abiertos Republica Dominicana - national dataset catalogue", "ドミニカ共和国：オープンデータ - Datos Abiertos Republica Dominicana - national dataset catalogue",
  "latam_data", "opendata",
  "https://datos.gob.do/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"dom\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_datos_pa, "lat-ckan-datos-pa", "Datos Abiertos Panama - national dataset catalogue", "パナマ：オープンデータ - Datos Abiertos Panama - national dataset catalogue",
  "latam_data", "opendata",
  "https://www.datosabiertos.gob.pa/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"pan\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_datos_uy, "lat-ckan-datos-uy", "Catalogo de Datos Abiertos de Uruguay - national dataset catalogue", "ウルグアイ：オープンデータ - Catalogo de Datos Abiertos de Uruguay - national dataset catalogue",
  "latam_data", "opendata",
  "https://catalogodatos.gub.uy/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"ury\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_fortaleza, "lat-ckan-fortaleza", "Prefeitura de Fortaleza Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Prefeitura de Fortaleza Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dados.fortaleza.ce.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_hcdn_ar, "lat-ckan-hcdn-ar", "Camara de Diputados de Argentina Datos Abiertos - dataset catalogue", "アルゼンチン：オープンデータ - Camara de Diputados de Argentina Datos Abiertos - dataset catalogue",
  "latam_data", "opendata",
  "https://datos.hcdn.gob.ar/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"arg\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_ibama, "lat-ckan-ibama", "IBAMA Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - IBAMA Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dadosabertos.ibama.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_mg_br, "lat-ckan-mg-br", "Minas Gerais Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Minas Gerais Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dados.mg.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_mma_cl, "lat-ckan-mma-cl", "Chile RETC (Ministerio del Medio Ambiente) - pollutant-register datasets", "チリ：オープンデータ - Chile RETC (Ministerio del Medio Ambiente) - pollutant-register datasets",
  "latam_data", "opendata",
  "https://datosretc.mma.gob.cl/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_recife, "lat-ckan-recife", "Prefeitura do Recife Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Prefeitura do Recife Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "http://dados.recife.pe.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_rs_br, "lat-ckan-rs-br", "Rio Grande do Sul Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Rio Grande do Sul Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dados.rs.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_ckan_sp_br, "lat-ckan-sp-br", "Prefeitura de Sao Paulo Dados Abertos - dataset catalogue", "ブラジル：オープンデータ - Prefeitura de Sao Paulo Dados Abertos - dataset catalogue",
  "latam_data", "opendata",
  "https://dados.prefeitura.sp.gov.br/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "pt", "[\"bra\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search: dataset titles, publishing organisation, licence, resource URLs and last-modified dates.");

VJSON(lat_cl_ckan_agua, "lat-cl-ckan-agua", "Datos.gob.cl - water datasets", "チリ：オープンデータ - Datos.gob.cl - water datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=agua&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'agua': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_ambiente, "lat-cl-ckan-ambiente", "Datos.gob.cl - environment datasets", "チリ：オープンデータ - Datos.gob.cl - environment datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=medio+ambiente&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'medio ambiente': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_educacion, "lat-cl-ckan-educacion", "Datos.gob.cl - education datasets", "チリ：オープンデータ - Datos.gob.cl - education datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=educacion&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'educacion': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_energia, "lat-cl-ckan-energia", "Datos.gob.cl - energy datasets", "チリ：オープンデータ - Datos.gob.cl - energy datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=energia&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'energia': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_mineria, "lat-cl-ckan-mineria", "Datos.gob.cl - mining datasets", "チリ：オープンデータ - Datos.gob.cl - mining datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=mineria&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'mineria': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_orgs2, "lat-cl-ckan-orgs2", "Datos.gob.cl - COVID datasets", "チリ：オープンデータ - Datos.gob.cl - COVID datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=covid&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'covid': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_recent, "lat-cl-ckan-recent", "Datos.gob.cl - recently updated datasets", "チリ：オープンデータ - Datos.gob.cl - recently updated datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "es", "[\"chl\",\"opendata\",\"data\"]", 21600,
  "CKAN current_package_list_with_resources: most recently modified datasets with their full resource list and download URLs.");

VJSON(lat_cl_ckan_salud, "lat-cl-ckan-salud", "Datos.gob.cl - health datasets", "チリ：オープンデータ - Datos.gob.cl - health datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=salud&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'salud': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_seguridad, "lat-cl-ckan-seguridad", "Datos.gob.cl - public-security datasets", "チリ：オープンデータ - Datos.gob.cl - public-security datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=seguridad&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'seguridad': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_sismo, "lat-cl-ckan-sismo", "Datos.gob.cl - emergency datasets", "チリ：オープンデータ - Datos.gob.cl - emergency datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=emergencia&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'emergencia': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_transporte, "lat-cl-ckan-transporte", "Datos.gob.cl - transport datasets", "チリ：オープンデータ - Datos.gob.cl - transport datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=transporte&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'transporte': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_ckan_vivienda, "lat-cl-ckan-vivienda", "Datos.gob.cl - housing datasets", "チリ：オープンデータ - Datos.gob.cl - housing datasets",
  "latam_data", "opendata",
  "https://datos.gob.cl/api/3/action/package_search?q=vivienda&rows=100&sort=id%20asc",
  "result.results",
  "es", "[\"chl\",\"opendata\",\"data\"]", 43200,
  "CKAN package_search filtered to 'vivienda': matching dataset titles, organisations and resource download URLs.");

VJSON(lat_cl_gael_monedas, "lat-cl-gael-monedas", "Chile - currency and index quotations", "チリ：経済 - Chile - currency and index quotations",
  "latam_data", "economy",
  "https://api.gael.cloud/general/public/monedas",
  "",
  "es", "[\"chl\",\"economy\",\"data\"]", 21600,
  "Daily quotations for currencies and Chilean reference units published by the central bank.");

VJSON(lat_cl_mindicador_dolar, "lat-cl-mindicador-dolar", "Chile - USD observed exchange rate series", "チリ：経済 - Chile - USD observed exchange rate series",
  "latam_data", "economy",
  "https://mindicador.cl/api/dolar",
  "serie",
  "es", "[\"chl\",\"economy\",\"data\"]", 21600,
  "Daily observed CLP/USD rate series for the current year.");

VJSON(lat_cl_mindicador_ipc, "lat-cl-mindicador-ipc", "Chile - consumer price index series", "チリ：経済 - Chile - consumer price index series",
  "latam_data", "economy",
  "https://mindicador.cl/api/ipc",
  "serie",
  "es", "[\"chl\",\"economy\",\"data\"]", 86400,
  "Monthly Chilean CPI variation series.");

VJSON(lat_cl_mindicador_uf, "lat-cl-mindicador-uf", "Chile - Unidad de Fomento series", "チリ：経済 - Chile - Unidad de Fomento series",
  "latam_data", "economy",
  "https://mindicador.cl/api/uf",
  "serie",
  "es", "[\"chl\",\"economy\",\"data\"]", 21600,
  "Daily Unidad de Fomento (inflation-indexed unit) values, the basis for most Chilean contracts.");

VJSON(lat_co_beneficio_animal, "lat-co-beneficio-animal", "Datos Abiertos Colombia - Registered animal slaughter plants", "コロンビア：保健 - Datos Abiertos Colombia - Registered animal slaughter plants",
  "latam_data", "health",
  "https://www.datos.gov.co/resource/g5gy-3pge.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"health\",\"data\"]", 86400,
  "Authorised slaughterhouses with location, species handled and authorisation status.");

VJSON(lat_co_cartera, "lat-co-cartera", "Datos Abiertos Colombia - Loan portfolio by product", "コロンビア：経済 - Datos Abiertos Colombia - Loan portfolio by product",
  "latam_data", "economy",
  "https://www.datos.gov.co/resource/rvii-eis8.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"economy\",\"data\"]", 86400,
  "Aggregate outstanding loan portfolio split by product line across supervised lenders.");

VJSON(lat_co_cobertura_movil, "lat-co-cobertura-movil", "Datos Abiertos Colombia - Mobile coverage by technology and municipality", "コロンビア：政府 - Datos Abiertos Colombia - Mobile coverage by technology and municipality",
  "latam_data", "gov",
  "https://www.datos.gov.co/resource/9mey-c8s8.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"gov\",\"data\"]", 86400,
  "Operator-reported 2G/3G/4G/5G coverage per municipality, useful for connectivity gap analysis.");

/* Collision queue 2026-12-07: no key declared, and VJSON's fallback —
   hash(title, link, date), the title being the first scalar — was 1,999 of
   2,000 over four pages. Read whole (3,681 rows, one request):
   `codigo_postal` is 3,681 distinct of 3,681 distinct whole records, `noid`
   only 3,678. Every row was created on one day, 2025-05-20, and none since,
   so the table is not replaced on a schedule; the publisher's own postal code
   is the identity either way. */
VJSON_KEYED(lat_co_cod_postal, "lat-co-cod-postal", "Datos Abiertos Colombia - National postal codes", "コロンビア：基礎データ - Datos Abiertos Colombia - National postal codes",
  "latam_data", "reference",
  "https://www.datos.gov.co/resource/ixig-z8b5.json?$limit=500&$order=:id",
  "",
  "es", "[\"col\",\"reference\",\"data\"]", 86400,
  "Colombian postal code table mapped to municipalities and urban zones.",
  "codigo_postal");
