/* Verified-live europe_data sources (60), part 5.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "_vjson_idkeys.inc"

VJSON(eur_ods_sncf_nuage_points_3d, "eur-ods-sncf-nuage-points-3d", "SNCF open data — Nuage de points 3D des infrastructures ferroviaires", "SNCF open data — Nuage de points 3D des infrastructures ferroviaires",
  "europe_data", "opendata",
  "https://data.sncf.com/api/explore/v2.1/catalog/datasets/nuage-points-3d/records?limit=100",
  "results",
  "fr", "[\"fra\",\"opendata\"]", 86400,
  "Records of the 'Nuage de points 3D des infrastructures ferroviaires' dataset published by SNCF open data.");

VJSON(eur_ods_sncf_paniers_fraicheur, "eur-ods-sncf-paniers-fraicheur", "SNCF open data — Paniers Fraîcheur en gares d'Ile-de-France", "SNCF open data — Paniers Fraîcheur en gares d'Ile-de-France",
  "europe_data", "opendata",
  "https://data.sncf.com/api/explore/v2.1/catalog/datasets/paniers-fraicheur/records?limit=100",
  "results",
  "fr", "[\"fra\",\"opendata\"]", 86400,
  "Records of the 'Paniers Fraîcheur en gares d'Ile-de-France' dataset published by SNCF open data.");

VJSON(eur_ods_sncf_previweb_direction_des_achats_grou, "eur-ods-sncf-previweb-direction-des-achats-grou", "SNCF open data — Achats : prévisions de consultations à 24 mois (previweb)", "SNCF open data — Achats : prévisions de consultations à 24 mois (previweb)",
  "europe_data", "opendata",
  "https://data.sncf.com/api/explore/v2.1/catalog/datasets/previweb-direction-des-achats-groupe-sncf-v4/records?limit=100",
  "results",
  "fr", "[\"fra\",\"opendata\"]", 86400,
  "Records of the 'Achats : prévisions de consultations à 24 mois (previweb)' dataset published by SNCF open data.");

VJSON(eur_ods_sncf_repartition_genre_effectif, "eur-ods-sncf-repartition-genre-effectif", "SNCF open data — ​Répartition par genre de l’effectif", "SNCF open data — ​Répartition par genre de l’effectif",
  "europe_data", "opendata",
  "https://data.sncf.com/api/explore/v2.1/catalog/datasets/repartition-genre-effectif/records?limit=100",
  "results",
  "fr", "[\"fra\",\"opendata\"]", 86400,
  "Records of the '​Répartition par genre de l’effectif' dataset published by SNCF open data.");

VJSON(eur_ods_stras_equipement_sport, "eur-ods-stras-equipement-sport", "Eurometropole de Strasbourg open data — Les équipements sportifs", "Eurometropole de Strasbourg open data — Les équipements sportifs",
  "europe_data", "opendata",
  "https://data.strasbourg.eu/api/explore/v2.1/catalog/datasets/equipement_sport/records?limit=100",
  "results",
  "fr", "[\"fra\",\"opendata\"]", 86400,
  "Records of the 'Les équipements sportifs' dataset published by Eurometropole de Strasbourg open data.");

VJSON(eur_ods_stras_prenom_nouveaux_nes, "eur-ods-stras-prenom-nouveaux-nes", "Eurometropole de Strasbourg open data — Prénom des nouveaux nés à Strasbourg", "Eurometropole de Strasbourg open data — Prénom des nouveaux nés à Strasbourg",
  "europe_data", "opendata",
  "https://data.strasbourg.eu/api/explore/v2.1/catalog/datasets/prenom-nouveaux-nes/exports/json",
  "",
  "fr", "[\"fra\",\"opendata\"]", 86400,
  "Records of the 'Prénom des nouveaux nés à Strasbourg' dataset published by Eurometropole de Strasbourg open data.");

/* Collision queue 2026-12-07: no key declared, and VJSON's fallback
   (hash(title, link, date), an unmatched title being the first scalar) was 11
   distinct over 400 records. The dataset publishes no identifier: read whole
   through /exports/json (77,361 records, 47.5 MB), `id_sous_troncon` is the
   road SECTION (18,196 distinct), geometry alone 77,359, and only the whole
   record reaches 77,361 of 77,361. So the key is `$record` (jo_record_key):
   what it gives up is that a marking the city re-measures arrives as a new
   record. The walk itself is still an unordered offset read of the first
   2,000; that is recorded, not changed here. */
VJSON_IDKEYS(eur_ods_stras_signal_longitudinale, "eur-ods-stras-signal-longitudinale", "Eurometropole de Strasbourg open data — Signalisation longitudinale", "Eurometropole de Strasbourg open data — Signalisation longitudinale",
  "europe_data", "opendata",
  "https://data.strasbourg.eu/api/explore/v2.1/catalog/datasets/signal_longitudinale/records?limit=100",
  "results",
  "fr", "[\"fra\",\"opendata\"]", 86400,
  "Records of the 'Signalisation longitudinale' dataset published by Eurometropole de Strasbourg open data.",
  "$record");


VJSON(eur_ods_strasbourg, "eur-ods-strasbourg", "Eurometropole de Strasbourg open data — dataset catalogue", "Eurometropole de Strasbourg open data — dataset catalogue",
  "europe_data", "opendata",
  "https://data.strasbourg.eu/api/explore/v2.1/catalog/datasets?limit=100&order_by=dataset_id",
  "results",
  "fr", "[\"fra\",\"opendata\",\"catalogue\"]", 86400,
  "Full dataset catalogue of the Eurometropole de Strasbourg open data portal, with dataset ids, themes and record counts.");

VJSON(eur_ods_tg_dek_aa_1, "eur-ods-tg-dek-aa-1", "Kanton Thurgau open data — Archäologische Fundmeldungen ab 1988 im Kanton Thurgau", "Kanton Thurgau open data — Archäologische Fundmeldungen ab 1988 im Kanton Thurgau",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/dek-aa-1/records?limit=100",
  "results",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Archäologische Fundmeldungen ab 1988 im Kanton Thurgau' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_tg_sk_stat_130, "eur-ods-tg-sk-stat-130", "Kanton Thurgau open data — Grossratswahlen 2024: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Münchwilen", "Kanton Thurgau open data — Grossratswahlen 2024: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Münchwilen",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/sk-stat-130/exports/json",
  "",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Grossratswahlen 2024: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Münchwilen' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_tg_sk_stat_28, "eur-ods-tg-sk-stat-28", "Kanton Thurgau open data — Grossratswahlen 2008: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Weinfelden", "Kanton Thurgau open data — Grossratswahlen 2008: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Weinfelden",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/sk-stat-28/records?limit=100",
  "results",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Grossratswahlen 2008: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Weinfelden' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_tg_sk_stat_30, "eur-ods-tg-sk-stat-30", "Kanton Thurgau open data — Grossratswahlen 2012: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Frauenfeld", "Kanton Thurgau open data — Grossratswahlen 2012: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Frauenfeld",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/sk-stat-30/records?limit=100",
  "results",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Grossratswahlen 2012: Kandidatenstimmen nach Herkunft der Stimmen (Panaschierstatistik) Bezirk Frauenfeld' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_tg_sk_stat_5, "eur-ods-tg-sk-stat-5", "Kanton Thurgau open data — Grossratswahlen Kanton Thurgau: Mandatsverteilung nach Parteien auf Ebene Kanton", "Kanton Thurgau open data — Grossratswahlen Kanton Thurgau: Mandatsverteilung nach Parteien auf Ebene Kanton",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/sk-stat-5/records?limit=100",
  "results",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Grossratswahlen Kanton Thurgau: Mandatsverteilung nach Parteien auf Ebene Kanton' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_tg_sk_stat_83, "eur-ods-tg-sk-stat-83", "Kanton Thurgau open data — Sozialhilfebeziehende nach Staatsangehörigkeit und Geschlecht", "Kanton Thurgau open data — Sozialhilfebeziehende nach Staatsangehörigkeit und Geschlecht",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/sk-stat-83/records?limit=100",
  "results",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Sozialhilfebeziehende nach Staatsangehörigkeit und Geschlecht' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_tg_sk_stat_85, "eur-ods-tg-sk-stat-85", "Kanton Thurgau open data — Sozialhilfebeziehende und Sozialhilfequote in % nach Altersklassen", "Kanton Thurgau open data — Sozialhilfebeziehende und Sozialhilfequote in % nach Altersklassen",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/sk-stat-85/records?limit=100",
  "results",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Sozialhilfebeziehende und Sozialhilfequote in % nach Altersklassen' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_tg_sk_stat_96, "eur-ods-tg-sk-stat-96", "Kanton Thurgau open data — Arbeitsstätten und Beschäftigung Kanton Thurgau", "Kanton Thurgau open data — Arbeitsstätten und Beschäftigung Kanton Thurgau",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets/sk-stat-96/records?limit=100",
  "results",
  "de", "[\"che\",\"opendata\"]", 86400,
  "Records of the 'Arbeitsstätten und Beschäftigung Kanton Thurgau' dataset published by Kanton Thurgau open data.");

VJSON(eur_ods_thurgau, "eur-ods-thurgau", "Kanton Thurgau open data — dataset catalogue", "Kanton Thurgau open data — dataset catalogue",
  "europe_data", "opendata",
  "https://data.tg.ch/api/explore/v2.1/catalog/datasets?limit=100&order_by=dataset_id",
  "results",
  "de", "[\"che\",\"opendata\",\"catalogue\"]", 86400,
  "Full dataset catalogue of the Kanton Thurgau open data portal, with dataset ids, themes and record counts.");

/* Keyed on dataset_id — same defect and same repair as eur-ods-paysdelaloire
 * in vsrc13_europe_data_4.c: an ODS v2.1 catalogue record carries no id the
 * jsonlist precedence list knows, so the row hashed (title, link, date).
 * Measured live 2026-09-16 over the full 9-page walk: 844 records, 844 distinct
 * dataset_id and 844 distinct serialisations, but only 833 distinct
 * metas.default.title — this portal republishes eleven titles across different
 * datasets — and the run stored 843 of 844. */
VJSON_KEYED(eur_ods_toulouse, "eur-ods-toulouse", "Toulouse Metropole open data — dataset catalogue", "Toulouse Metropole open data — dataset catalogue",
  "europe_data", "opendata",
  "https://data.toulouse-metropole.fr/api/explore/v2.1/catalog/datasets?limit=100&order_by=dataset_id",
  "results",
  "fr", "[\"fra\",\"opendata\",\"catalogue\"]", 86400,
  "Full dataset catalogue of the Toulouse Metropole open data portal, with dataset ids, themes and record counts.",
  "dataset_id");

VJSON(eur_ods_vendee, "eur-ods-vendee", "Departement de la Vendee open data — dataset catalogue", "Departement de la Vendee open data — dataset catalogue",
  "europe_data", "opendata",
  "https://data.vendee.fr/api/explore/v2.1/catalog/datasets?limit=100&order_by=dataset_id",
  "results",
  "fr", "[\"fra\",\"opendata\",\"catalogue\"]", 86400,
  "Full dataset catalogue of the Departement de la Vendee open data portal, with dataset ids, themes and record counts.");

/* Socrata rows carry no field jsonlist's id precedence knows, so each keyed on
 * a hash of its title and date and same-named rows collapsed. $select=*,:id
 * asks the portal for its own row id alongside every column — nothing is
 * dropped — and $order=:id pins the page order. Verified live 2026-09-07:
 * 324 of 324 distinct. */
/* Keyed on $record since 2026-12-05 (was ":id"): the dataset is replaced
 * wholesale, so every row id is re-minted on each refresh and the whole
 * dataset was stored again; no publisher key reaches the distinct-record
 * ceiling (docs/socrata-semantic-keys-2026-11-16.tsv). Byte-identical rows
 * store once; a row the publisher revises arrives as a new record. */
VJSON_IDKEYS(eur_soc_cat_3gwy_ph5m, "eur-soc-cat-3gwy-ph5m", "Generalitat de Catalunya transparency portal — Plans i programes de la Generalitat de Catalunya", "Generalitat de Catalunya transparency portal — Plans i programes de la Generalitat de Catalunya",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/3gwy-ph5m.json?$limit=1000&$order=:id&$select=*,:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Plans i programes de la Generalitat de Catalunya' dataset published by Generalitat de Catalunya transparency portal.",
  "$record");

/* Socrata row id, as on eur-soc-cat-3gwy-ph5m above. Verified live 2026-09-07:
 * 1,000 of 1,000 distinct. */
VJSON_KEYED(eur_soc_cat_63re_p88u, "eur-soc-cat-63re-p88u", "Generalitat de Catalunya transparency portal — Dades de residus industrials", "Generalitat de Catalunya transparency portal — Dades de residus industrials",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/63re-p88u.json?$limit=1000&$order=:id&$select=*,:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Dades de residus industrials' dataset published by Generalitat de Catalunya transparency portal.",
  ":id");

VJSON(eur_soc_cat_66ws_y4xs, "eur-soc-cat-66ws-y4xs", "Generalitat de Catalunya transparency portal — Pagaments del Fons Europeu Agrícola de Garantia Agrària (FEAGA). Sèrie històrica", "Generalitat de Catalunya transparency portal — Pagaments del Fons Europeu Agrícola de Garantia Agrària (FEAGA). Sèrie històrica",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/66ws-y4xs.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Pagaments del Fons Europeu Agrícola de Garantia Agrària (FEAGA). Sèrie històrica' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_6uq2_k222, "eur-soc-cat-6uq2-k222", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: Capacitat (+) o necessitat (-) de finançament de les comunitats autònomes", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: Capacitat (+) o necessitat (-) de finançament de les comunitats autònomes",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/6uq2-k222.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Estabilitat i sostenibilitat de les finances públiques: Capacitat (+) o necessitat (-) de finançament de les comunitats autònomes' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_6zwt_zrnz, "eur-soc-cat-6zwt-zrnz", "Generalitat de Catalunya transparency portal — Inventari de béns mobles de valor especial", "Generalitat de Catalunya transparency portal — Inventari de béns mobles de valor especial",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/6zwt-zrnz.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Inventari de béns mobles de valor especial' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_7gqm_722r, "eur-soc-cat-7gqm-722r", "Generalitat de Catalunya transparency portal — Municipis rurals", "Generalitat de Catalunya transparency portal — Municipis rurals",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/7gqm-722r.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Municipis rurals' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_8anv_dihv, "eur-soc-cat-8anv-dihv", "Generalitat de Catalunya transparency portal — Ubicació dels edificis de la Generalitat de Catalunya amb infraestructures o sol·licituds de telecomunicacions", "Generalitat de Catalunya transparency portal — Ubicació dels edificis de la Generalitat de Catalunya amb infraestructures o sol·licituds de telecomunicacions",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/8anv-dihv.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Ubicació dels edificis de la Generalitat de Catalunya amb infraestructures o sol·licituds de telecomunicacions' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_8dfw_h858, "eur-soc-cat-8dfw-h858", "Generalitat de Catalunya transparency portal — Llistat d’oficines de la Carta Base de Serveis d’Atenció Ciutadana", "Generalitat de Catalunya transparency portal — Llistat d’oficines de la Carta Base de Serveis d’Atenció Ciutadana",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/8dfw-h858.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Llistat d’oficines de la Carta Base de Serveis d’Atenció Ciutadana' dataset published by Generalitat de Catalunya transparency portal.");

/* Same shape as its sibling above: 15,152 -> 4,615 there, 3,788 -> 1,265 here.
   Measured 2026-10-22: 947 municipalities x 4 variables = 3,788 rows, and
   codi_municipi+variable is distinct on all 3,788 of them. */
VJSON_IDKEYS(eur_soc_cat_9ehv_pmf5, "eur-soc-cat-9ehv-pmf5", "Generalitat de Catalunya transparency portal — Atles Climàtic de mitjanes per municipi", "Generalitat de Catalunya transparency portal — Atles Climàtic de mitjanes per municipi",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/9ehv-pmf5.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Atles Climàtic de mitjanes per municipi' dataset published by Generalitat de Catalunya transparency portal.",
  "codi_municipi+variable");

VJSON(eur_soc_cat_a389_y4d5, "eur-soc-cat-a389-y4d5", "Generalitat de Catalunya transparency portal — Matrícula viva", "Generalitat de Catalunya transparency portal — Matrícula viva",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/a389-y4d5.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Matrícula viva' dataset published by Generalitat de Catalunya transparency portal.");

/* 20,000 emitted / 19,614 stored (registry sweep). MEASURED AND LEFT ALONE,
   2026-10-23, and the arithmetic is why. The dataset exposes no identifier —
   twelve columns, none of them an id — so the only question is whether a
   composite beats the content-hash fallback, and over the engine's whole
   20,000-row read it does not:

       distinct WHOLE records                            19,616
       the fallback actually stores                      19,614
       numero_ens+espai+detall_espai                     19,561
       + via+numvia                                      19,576
       + tipusus+superficie_construida+superficie_terreny 19,604

   A 2,000-row sample said the opposite — 1,978 of an attainable 1,983, which
   reads like a near-perfect key — and shipping on it cost 51 records a run in
   the engine before the full walk was done. That is CLAUDE.md's own "two pages
   can be too few" and "compare the proposed key against the row's CURRENT loss
   and keep the fallback when it wins", both arriving at once. The ~386
   collapsed rows are the portal repeating a row verbatim: 19,616 of 20,000
   are distinct as whole records, and the fallback is within two of that. */
VJSON(eur_soc_cat_b5rw_yz3c, "eur-soc-cat-b5rw-yz3c", "Generalitat de Catalunya transparency portal — Inventari de béns i drets de les entitats del Sector Públic", "Generalitat de Catalunya transparency portal — Inventari de béns i drets de les entitats del Sector Públic",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/b5rw-yz3c.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Inventari de béns i drets de les entitats del Sector Públic' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_b94f_7wk8, "eur-soc-cat-b94f-7wk8", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: deute públic per nivell d’administració", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: deute públic per nivell d’administració",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/b94f-7wk8.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Estabilitat i sostenibilitat de les finances públiques: deute públic per nivell d’administració' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_ceif_iu68, "eur-soc-cat-ceif-iu68", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: deute públic de les comunitats autònomes", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: deute públic de les comunitats autònomes",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/ceif-iu68.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Estabilitat i sostenibilitat de les finances públiques: deute públic de les comunitats autònomes' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_cf9d_y6x4, "eur-soc-cat-cf9d-y6x4", "Generalitat de Catalunya transparency portal — Carnet de persona artesana alimentària", "Generalitat de Catalunya transparency portal — Carnet de persona artesana alimentària",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/cf9d-y6x4.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Carnet de persona artesana alimentària' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_ijf5_uiur, "eur-soc-cat-ijf5-uiur", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: regla de despesa de les comunitats autònomes", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: regla de despesa de les comunitats autònomes",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/ijf5-uiur.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Estabilitat i sostenibilitat de les finances públiques: regla de despesa de les comunitats autònomes' dataset published by Generalitat de Catalunya transparency portal.");

/* id_keys MEASURED 2026-11-16 over the whole dataset (4,229 rows, 4,199 distinct
   whole): the report's own URL, enllac.url, is 4,199 with none missing, and no
   top-level field reaches that (best 4,194). It is nested, so $select lifts it
   to a top-level enllac_url. Not :id: every row was created 2026-11-12. */
VJSON_IDKEYS(eur_soc_cat_jsgs_5iiu, "eur-soc-cat-jsgs-5iiu", "Generalitat de Catalunya transparency portal — Informes d’inspecció ambiental integrada", "Generalitat de Catalunya transparency portal — Informes d’inspecció ambiental integrada",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/jsgs-5iiu.json?$limit=1000&$order=:id&$select=*,enllac.url%20as%20enllac_url",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Informes d’inspecció ambiental integrada' dataset published by Generalitat de Catalunya transparency portal.",
  "enllac_url");

VJSON(eur_soc_cat_jshe_z7mt, "eur-soc-cat-jshe-z7mt", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: Capacitat (+) o necessitat (-) de finançament per nivell d’administració", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: Capacitat (+) o necessitat (-) de finançament per nivell d’administració",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/jshe-z7mt.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Estabilitat i sostenibilitat de les finances públiques: Capacitat (+) o necessitat (-) de finançament per nivell d’administració' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_m7bp_hncj, "eur-soc-cat-m7bp-hncj", "Generalitat de Catalunya transparency portal — Visites diàries a les exposicions del Palau Robert", "Generalitat de Catalunya transparency portal — Visites diàries a les exposicions del Palau Robert",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/m7bp-hncj.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Visites diàries a les exposicions del Palau Robert' dataset published by Generalitat de Catalunya transparency portal.");

/* Socrata row id, as on eur-soc-cat-3gwy-ph5m above. Verified live 2026-09-07:
 * 1,000 of 1,000 distinct. */
VJSON_KEYED(eur_soc_cat_nh2x_3jq4, "eur-soc-cat-nh2x-3jq4", "Generalitat de Catalunya transparency portal — Inventari de béns i drets de la Generalitat de Catalunya", "Generalitat de Catalunya transparency portal — Inventari de béns i drets de la Generalitat de Catalunya",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/nh2x-3jq4.json?$limit=1000&$order=:id&$select=*,:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Inventari de béns i drets de la Generalitat de Catalunya' dataset published by Generalitat de Catalunya transparency portal.",
  ":id");

/* id_keys ":id", MEASURED 2026-11-14 with tools/audit_distinctness.py. This row
   declared no key, so it keyed on hash(title, link, date) —
   1 of 3,000 over the pages read, in a body holding no byte-identical
   records. The in-page guard hid most of that, and every pair split across
   two pages collapsed: different records lost, with rc=0.
   Evidence for this key: every sampled row created 2026-07-08. */
VJSON_IDKEYS(eur_soc_cat_qa4t_5ptr, "eur-soc-cat-qa4t-5ptr", "Generalitat de Catalunya transparency portal — Catàleg de Formació Professional - LOMLOE", "Generalitat de Catalunya transparency portal — Catàleg de Formació Professional - LOMLOE",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/qa4t-5ptr.json?$select=*,:id&$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Catàleg de Formació Professional - LOMLOE' dataset published by Generalitat de Catalunya transparency portal.",
  ":id");

/* id_keys ":id", MEASURED 2026-11-14 (tools/audit_distinctness.py, the TINY pass):
   rows accumulate (created on 2 days, newest 2026-11-14) so a row id survives; the fallback was 3 distinct of 3,000. */
VJSON_IDKEYS(eur_soc_cat_s3uc_x9bq, "eur-soc-cat-s3uc-x9bq", "Generalitat de Catalunya transparency portal — Dictàmens emesos per la Comissió Jurídica Assessora, pel Consell de Garanties Estatutàries i pel Consell Consultiu publicats al Portal Jurídic de Catalunya", "Generalitat de Catalunya transparency portal — Dictàmens emesos per la Comissió Jurídica Assessora, pel Consell de Garanties Estatutàries i pel Consell Consultiu publicats al Portal Jurídic de Catalunya",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/s3uc-x9bq.json?$select=*,:id&$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Dictàmens emesos per la Comissió Jurídica Assessora, pel Consell de Garanties Estatutàries i pel Consell Consultiu publicats al Portal Jurídic de Catalunya' dataset published by Generalitat de Catalunya transparency portal.",
  ":id");

VJSON(eur_soc_cat_tg6d_kufh, "eur-soc-cat-tg6d-kufh", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: regla de despesa per nivell d’administració", "Generalitat de Catalunya transparency portal — Estabilitat i sostenibilitat de les finances públiques: regla de despesa per nivell d’administració",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/tg6d-kufh.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Estabilitat i sostenibilitat de les finances públiques: regla de despesa per nivell d’administració' dataset published by Generalitat de Catalunya transparency portal.");

/* The record is a MUNICIPALITY x CLIMATE VARIABLE, and VJSON's id precedence
   list finds nothing here (codi_municipi, nom_municipi, cap_municipi, variable,
   unitat, valor), so it fell back and collapsed the whole series: the registry
   sweep of 2026-10-22 read 15,152 emitted / 4,615 stored, 10,537 records lost
   every run with rc=0. Measured the same day: the upstream holds 947
   municipalities (Catalonia's own count) x 16 variables = 15,152 rows, and
   codi_municipi+variable is distinct on 5,000 of 5,000 consecutive rows. */
VJSON_IDKEYS(eur_soc_cat_tqdx_tz5i, "eur-soc-cat-tqdx-tz5i", "Generalitat de Catalunya transparency portal — Atles Climàtic d’extrems per municipi", "Generalitat de Catalunya transparency portal — Atles Climàtic d’extrems per municipi",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/tqdx-tz5i.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Atles Climàtic d’extrems per municipi' dataset published by Generalitat de Catalunya transparency portal.",
  "codi_municipi+variable");

VJSON(eur_soc_cat_wrch_dn23, "eur-soc-cat-wrch-dn23", "Generalitat de Catalunya transparency portal — Incompliments de les resolucions de la Comissió de Garantia del Dret d’Accés a la Informació Pública (GAIP)", "Generalitat de Catalunya transparency portal — Incompliments de les resolucions de la Comissió de Garantia del Dret d’Accés a la Informació Pública (GAIP)",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/wrch-dn23.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Incompliments de les resolucions de la Comissió de Garantia del Dret d’Accés a la Informació Pública (GAIP)' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_cat_ygq5_mccp, "eur-soc-cat-ygq5-mccp", "Generalitat de Catalunya transparency portal — Registre d'Entitats de Medi Ambient", "Generalitat de Catalunya transparency portal — Registre d'Entitats de Medi Ambient",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/resource/ygq5-mccp.json?$limit=1000&$order=:id",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Rows of the 'Registre d'Entitats de Medi Ambient' dataset published by Generalitat de Catalunya transparency portal.");

VJSON(eur_soc_catalunya, "eur-soc-catalunya", "Generalitat de Catalunya — open data view index", "Generalitat de Catalunya — open data view index",
  "europe_data", "opendata",
  "https://analisi.transparenciacatalunya.cat/api/views.json?limit=100",
  "",
  "ca", "[\"esp\",\"opendata\"]", 86400,
  "Catalan transparency portal dataset inventory with identifiers and owners.");

VJSON(eur_soc_lomb_3f6i_nxxr, "eur-soc-lomb-3f6i-nxxr", "Regione Lombardia open data — Procedimenti ad istanza di parte Regione Lombardia (aggiornato al 30/04/2026) (Art. 35 D.Lgs 33/2013)", "Regione Lombardia open data — Procedimenti ad istanza di parte Regione Lombardia (aggiornato al 30/04/2026) (Art. 35 D.Lgs 33/2013)",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/3f6i-nxxr.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Procedimenti ad istanza di parte Regione Lombardia (aggiornato al 30/04/2026) (Art. 35 D.Lgs 33/2013)' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_45i7_2vvv, "eur-soc-lomb-45i7-2vvv", "Regione Lombardia open data — Procedimenti d’ufficio di Regione Lombardia (aggiornato al 31/07/2026) (Art. 35 D.Lgs 33/2013)", "Regione Lombardia open data — Procedimenti d’ufficio di Regione Lombardia (aggiornato al 31/07/2026) (Art. 35 D.Lgs 33/2013)",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/45i7-2vvv.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Procedimenti d’ufficio di Regione Lombardia (aggiornato al 31/07/2026) (Art. 35 D.Lgs 33/2013)' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_5gfm_gsfr, "eur-soc-lomb-5gfm-gsfr", "Regione Lombardia open data — Opere d'arte contenute negli istituti culturali nel Comune di Milano", "Regione Lombardia open data — Opere d'arte contenute negli istituti culturali nel Comune di Milano",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/5gfm-gsfr.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Opere d'arte contenute negli istituti culturali nel Comune di Milano' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_5h55_74d7, "eur-soc-lomb-5h55-74d7", "Regione Lombardia open data — Revisori dei conti - Mandato 2026_2029", "Regione Lombardia open data — Revisori dei conti - Mandato 2026_2029",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/5h55-74d7.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Revisori dei conti - Mandato 2026_2029' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_64ew_ksvg, "eur-soc-lomb-64ew-ksvg", "Regione Lombardia open data — Comune di Trezzano sul Naviglio-Canoni locazione immobili SAP", "Regione Lombardia open data — Comune di Trezzano sul Naviglio-Canoni locazione immobili SAP",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/64ew-ksvg.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Comune di Trezzano sul Naviglio-Canoni locazione immobili SAP' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_6rbr_vjip, "eur-soc-lomb-6rbr-vjip", "Regione Lombardia open data — Procedimenti ad istanza di parte Regione Lombardia (aggiornato al 31/07/2026) (Art. 35 D.Lgs 33/2013)", "Regione Lombardia open data — Procedimenti ad istanza di parte Regione Lombardia (aggiornato al 31/07/2026) (Art. 35 D.Lgs 33/2013)",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/6rbr-vjip.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Procedimenti ad istanza di parte Regione Lombardia (aggiornato al 31/07/2026) (Art. 35 D.Lgs 33/2013)' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_7evz_wdcy, "eur-soc-lomb-7evz-wdcy", "Regione Lombardia open data — Procedimenti d’ufficio di Regione Lombardia (Art. 35 D.Lgs 33/2013) – aggiornato al 31 dicembre 2025", "Regione Lombardia open data — Procedimenti d’ufficio di Regione Lombardia (Art. 35 D.Lgs 33/2013) – aggiornato al 31 dicembre 2025",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/7evz-wdcy.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Procedimenti d’ufficio di Regione Lombardia (Art. 35 D.Lgs 33/2013) – aggiornato al 31 dicembre 2025' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_8iff_w3mt, "eur-soc-lomb-8iff-w3mt", "Regione Lombardia open data — Deliberazioni Giunta Regionale della Lombardia - Art 23 d.lgs. 33/2013 - Anno 2026", "Regione Lombardia open data — Deliberazioni Giunta Regionale della Lombardia - Art 23 d.lgs. 33/2013 - Anno 2026",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/8iff-w3mt.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Deliberazioni Giunta Regionale della Lombardia - Art 23 d.lgs. 33/2013 - Anno 2026' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_8qzg_7d93, "eur-soc-lomb-8qzg-7d93", "Regione Lombardia open data — Beni numismatici contenuti negli istituti culturali di Regione Lombardia", "Regione Lombardia open data — Beni numismatici contenuti negli istituti culturali di Regione Lombardia",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/8qzg-7d93.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Beni numismatici contenuti negli istituti culturali di Regione Lombardia' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_8vp9_gj8g, "eur-soc-lomb-8vp9-gj8g", "Regione Lombardia open data — Comune di Trezzano sul Naviglio - Sezioni elettorali", "Regione Lombardia open data — Comune di Trezzano sul Naviglio - Sezioni elettorali",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/8vp9-gj8g.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Comune di Trezzano sul Naviglio - Sezioni elettorali' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_8w97_9wic, "eur-soc-lomb-8w97-9wic", "Regione Lombardia open data — Decreti Dirigenti della Giunta Regionale della Lombardia - Art 23 d.lgs. 33/2013 - Anno 2026", "Regione Lombardia open data — Decreti Dirigenti della Giunta Regionale della Lombardia - Art 23 d.lgs. 33/2013 - Anno 2026",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/8w97-9wic.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Decreti Dirigenti della Giunta Regionale della Lombardia - Art 23 d.lgs. 33/2013 - Anno 2026' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_8wru_ja7m, "eur-soc-lomb-8wru-ja7m", "Regione Lombardia open data — Comune di Trezzano sul Naviglio-Stradario comunale", "Regione Lombardia open data — Comune di Trezzano sul Naviglio-Stradario comunale",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/8wru-ja7m.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Comune di Trezzano sul Naviglio-Stradario comunale' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_9nyr_86xn, "eur-soc-lomb-9nyr-86xn", "Regione Lombardia open data — Anagrafica sensori meteo Olimpiadi MiCo2026", "Regione Lombardia open data — Anagrafica sensori meteo Olimpiadi MiCo2026",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/9nyr-86xn.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'Anagrafica sensori meteo Olimpiadi MiCo2026' dataset published by Regione Lombardia open data.");

VJSON(eur_soc_lomb_9tx2_nfj4, "eur-soc-lomb-9tx2-nfj4", "Regione Lombardia open data — PoliS - Lombardia Tassi di Assenza del Personale Anno 2025", "Regione Lombardia open data — PoliS - Lombardia Tassi di Assenza del Personale Anno 2025",
  "europe_data", "opendata",
  "https://www.dati.lombardia.it/resource/9tx2-nfj4.json?$limit=1000&$order=:id",
  "",
  "it", "[\"ita\",\"opendata\"]", 86400,
  "Rows of the 'PoliS - Lombardia Tassi di Assenza del Personale Anno 2025' dataset published by Regione Lombardia open data.");
