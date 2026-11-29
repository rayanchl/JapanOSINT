/* Verified-live legal sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

VJSON(gov_ar_diputados_ckan, "gov-ar-diputados-ckan", "Cámara de Diputados Argentina — Open Data", "アルゼンチン下院 公開データ",
  "legal", "parliament",
  "https://datos.hcdn.gob.ar/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "es", "[\"argentina\",\"parliament\",\"opendata\",\"latam\"]", 86400,
  "Open datasets published by the Argentine Chamber of Deputies: votes, members, expenses.");

VJSON(gov_br_camara_deputados, "gov-br-camara-deputados", "Câmara dos Deputados — Members", "ブラジル下院 議員",
  "legal", "parliament",
  "https://dadosabertos.camara.leg.br/api/v2/deputados?itens=100&formato=json",
  "dados",
  "pt", "[\"brazil\",\"parliament\",\"members\",\"pep\",\"latam\"]", 86400,
  "All 513 Brazilian federal deputies with party, state and contact details.");

VJSON(gov_br_camara_eventos, "gov-br-camara-eventos", "Câmara dos Deputados — Events", "ブラジル下院 会議日程",
  "legal", "parliament",
  "https://dadosabertos.camara.leg.br/api/v2/eventos?itens=50&formato=json",
  "dados",
  "pt", "[\"brazil\",\"parliament\",\"events\",\"latam\"]", 3600,
  "Scheduled sittings, committee sessions and hearings in the Brazilian Chamber.");

VJSON(gov_br_camara_frentes, "gov-br-camara-frentes", "Câmara dos Deputados — Caucuses", "ブラジル下院 議員連盟",
  "legal", "transparency",
  "https://dadosabertos.camara.leg.br/api/v2/frentes?itens=50&formato=json",
  "dados",
  "pt", "[\"brazil\",\"parliament\",\"caucuses\",\"lobbying\",\"latam\"]", 86400,
  "Registered parliamentary caucuses (frentes) in Brazil — a useful lobbying-influence map.");

VJSON(gov_br_camara_orgaos, "gov-br-camara-orgaos", "Câmara dos Deputados — Bodies", "ブラジル下院 内部機関",
  "legal", "parliament",
  "https://dadosabertos.camara.leg.br/api/v2/orgaos?itens=50&formato=json",
  "dados",
  "pt", "[\"brazil\",\"parliament\",\"committees\",\"latam\"]", 604800,
  "Committees, commissions and internal bodies of the Brazilian Chamber of Deputies.");

VJSON(gov_br_camara_partidos, "gov-br-camara-partidos", "Câmara dos Deputados — Parties", "ブラジル下院 政党",
  "legal", "parliament",
  "https://dadosabertos.camara.leg.br/api/v2/partidos?itens=50&formato=json",
  "dados",
  "pt", "[\"brazil\",\"parliament\",\"parties\",\"latam\"]", 604800,
  "Political parties with representation in the Brazilian Chamber of Deputies.");

VJSON(gov_br_camara_proposicoes, "gov-br-camara-proposicoes", "Câmara dos Deputados — Bills", "ブラジル下院 法案",
  "legal", "parliament",
  "https://dadosabertos.camara.leg.br/api/v2/proposicoes?itens=50&ordem=DESC&ordenarPor=id&formato=json",
  "dados",
  "pt", "[\"brazil\",\"parliament\",\"bills\",\"latam\"]", 3600,
  "Newly filed propositions in the Brazilian Chamber of Deputies with type, number and author.");

VJSON(gov_br_camara_votacoes, "gov-br-camara-votacoes", "Câmara dos Deputados — Votes", "ブラジル下院 採決",
  "legal", "parliament",
  "https://dadosabertos.camara.leg.br/api/v2/votacoes?itens=50&formato=json",
  "dados",
  "pt", "[\"brazil\",\"parliament\",\"votes\",\"latam\"]", 3600,
  "Recorded votes in the Brazilian Chamber of Deputies with subject and outcome.");

/* Senado dadosabertos JSON is an XML mirror: the records sit three levels down
 * (ListaMateriasAtualizadas.Materias.Materia[] — 303 live 2026-09-15 —
 * and ListaParlamentarEmExercicio.Parlamentares.Parlamentar[] — 81) and each
 * carries its identity one wrapper deeper (IdentificacaoMateria /
 * IdentificacaoParlamentar), with no scalar at the top. The "." path found no
 * array: 0 emitted. The hook turns a lone element (the XML mirror's
 * one-child case) into a one-element list and lifts the element's own
 * description / name to `title`; the key is the Senate's own code. */
#include "_vjson_shapes.inc"
static void senado_list_prep(cJSON *doc, const char *parent_path, const char *child,
                             const char *ident, const char *label) {
  cJSON *parent = vshape_at(doc, parent_path);
  cJSON *list = cJSON_GetObjectItemCaseSensitive(parent, child);
  if (cJSON_IsObject(list)) {
    cJSON *one = cJSON_DetachItemViaPointer(parent, list);
    cJSON *arr = cJSON_CreateArray();
    if (!arr) { cJSON_Delete(one); return; }
    cJSON_AddItemToArray(arr, one);
    cJSON_AddItemToObject(parent, child, arr);
    list = arr;
  }
  cJSON *el;
  cJSON_ArrayForEach(el, list) {
    if (!cJSON_IsObject(el) || cJSON_GetObjectItemCaseSensitive(el, "title")) continue;
    const char *t = cJSON_GetStringValue(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(el, ident), label));
    if (t && *t) cJSON_AddStringToObject(el, "title", t);
  }
}
static void senado_materias_prep(cJSON *doc) {
  senado_list_prep(doc, "ListaMateriasAtualizadas.Materias", "Materia",
                   "IdentificacaoMateria", "DescricaoIdentificacaoMateria");
}
static void senado_senadores_prep(cJSON *doc) {
  senado_list_prep(doc, "ListaParlamentarEmExercicio.Parlamentares", "Parlamentar",
                   "IdentificacaoParlamentar", "NomeParlamentar");
}

VJSON_PREP(gov_br_senado_materias, "gov-br-senado-materias", "Senado Federal — Updated Bills", "ブラジル上院 更新議案",
  "legal", "parliament",
  "https://legis.senado.leg.br/dadosabertos/materia/atualizadas.json",
  "ListaMateriasAtualizadas.Materias.Materia",
  "pt", "[\"brazil\",\"parliament\",\"bills\",\"latam\"]", 3600,
  "Brazilian Senate legislative matters updated in the last window, with status changes.",
  "IdentificacaoMateria.CodigoMateria", senado_materias_prep);

VJSON_PREP(gov_br_senado_senadores, "gov-br-senado-senadores", "Senado Federal — Sitting Senators", "ブラジル上院 現職議員",
  "legal", "parliament",
  "https://legis.senado.leg.br/dadosabertos/senador/lista/atual.json",
  "ListaParlamentarEmExercicio.Parlamentares.Parlamentar",
  "pt", "[\"brazil\",\"parliament\",\"members\",\"pep\",\"latam\"]", 86400,
  "All sitting Brazilian federal senators with state, party and mandate details.",
  "IdentificacaoParlamentar.CodigoParlamentar", senado_senadores_prep);

VJSON(gov_ca_legisinfo, "gov-ca-legisinfo", "LEGISinfo — Canadian Bills", "LEGISinfo カナダ法案",
  "legal", "parliament",
  "https://www.parl.ca/legisinfo/en/bills/json",
  "",
  "en", "[\"canada\",\"parliament\",\"bills\",\"legislation\"]", 3600,
  "Every bill before the Parliament of Canada with stage, sponsor and royal assent status.");

/* SPARQL JSON results: every binding is {s:{type,value}, p:{…}, o:{…}} with no
 * scalar, so all 20 were dropped as unlabelled (live 2026-09-15). vshape_sparql
 * lifts each variable's value beside its binding; the triple is the key. */
#include "_vjson_shapes.inc"
static void fedlex_sparql_prep(cJSON *doc) { vshape_sparql(doc, "results.bindings"); }

/* QUERY REPLACED 2026-11-24. The row shipped its authoring probe,
 * `SELECT * WHERE {?s ?p ?o} LIMIT 20`, and those twenty triples are the
 * store's own Virtuoso system triples (virtrdf#QuadMap): it stored database
 * plumbing as Swiss law every day. The endpoint was asked what it holds
 * (370,398 jolux:Act among others) and this reads the 500 newest acts, one row
 * per act (GROUP BY: an act with two German titles came back twice, 475 acts
 * in 500 rows), with its date and German title, keyed on the act's ELI URI.
 * Grouped on (?act ?date) and NOT on ?act with MAX(?date): that form came
 * back with every row dated today and acts from 2000 among "the newest" —
 * this store does not order by an aggregate alias. Measured: 500 rows, 500
 * distinct acts, dates descending from the day of the read. */
VJSON_PREP(gov_ch_fedlex_sparql, "gov-ch-fedlex-sparql", "Fedlex — Swiss Law Linked Data", "Fedlex スイス法令リンクトデータ",
  "legal", "gazette",
  "https://fedlex.data.admin.ch/sparqlendpoint?query=PREFIX%20jolux%3A%20%3Chttp%3A%2F%2Fdata.legilux.public.lu%2Fresource%2Fontology%2Fjolux%23%3E%20SELECT%20%3Fact%20%3Fdate%20%28SAMPLE%28%3Ft%29%20AS%20%3Ftitle%29%20WHERE%20%7B%20%3Fact%20a%20jolux%3AAct%20%3B%20jolux%3AdateDocument%20%3Fdate%20%3B%20jolux%3AisRealizedBy%20%3Fe%20.%20%3Fe%20jolux%3Alanguage%20%3Chttp%3A%2F%2Fpublications.europa.eu%2Fresource%2Fauthority%2Flanguage%2FDEU%3E%20%3B%20jolux%3Atitle%20%3Ft%20.%20FILTER%28%3Fdate%20%3C%3D%20NOW%28%29%29%20%7D%20GROUP%20BY%20%3Fact%20%3Fdate%20ORDER%20BY%20DESC%28%3Fdate%29%20%3Fact%20LIMIT%20500&format=application%2Fsparql-results%2Bjson",
  "results.bindings",
  "de", "[\"switzerland\",\"legislation\",\"sparql\",\"linkeddata\"]", 86400,
  "SPARQL endpoint over Swiss federal law and the Official Compilation published on Fedlex.",
  "act", fedlex_sparql_prep);

VJSON(gov_ch_swissparl_sessions, "gov-ch-swissparl-sessions", "Swiss Parliament — Sessions OData", "スイス連邦議会 会期データ",
  "legal", "parliament",
  "https://ws.parlament.ch/odata.svc/Session?$format=json&$top=50&$filter=Language%20eq%20%27DE%27",
  "d",
  "de", "[\"switzerland\",\"parliament\",\"sessions\"]", 86400,
  "OData feed of Swiss Federal Assembly sessions, used as the key to business and vote records.");

VRSS(gov_cnil_actu, "gov-cnil-actu", "CNIL — Data Protection Decisions", "CNIL フランス個人情報保護",
  "legal", "regulator",
  "https://www.cnil.fr/fr/rss.xml",
  "fr", "[\"france\",\"gdpr\",\"privacy\",\"sanctions\"]", 3600,
  "French data protection authority sanctions, guidance and enforcement decisions.");

VRSS(gov_congress_most_viewed, "gov-congress-most-viewed", "Congress.gov — Most-Viewed Bills", "米国議会 閲覧上位法案",
  "legal", "parliament",
  "https://www.congress.gov/rss/most-viewed-bills.xml",
  "en", "[\"usa\",\"congress\",\"bills\",\"attention\"]", 86400,
  "Weekly ranking of the bills the public is reading most on congress.gov — a cheap attention signal on US legislation.");

VJSON(gov_de_abgeordnetenwatch_parliaments, "gov-de-abgeordnetenwatch-parliaments", "Abgeordnetenwatch — German Parliaments", "Abgeordnetenwatch ドイツ議会一覧",
  "legal", "parliament",
  "https://www.abgeordnetenwatch.de/api/v2/parliaments?range_end=50",
  "data",
  "de", "[\"germany\",\"parliament\",\"reference\"]", 604800,
  "Registry of the German federal, state and European parliaments tracked by Abgeordnetenwatch.");

VJSON(gov_de_abgeordnetenwatch_politicians, "gov-de-abgeordnetenwatch-politicians", "Abgeordnetenwatch — German Politicians", "Abgeordnetenwatch ドイツ政治家DB",
  "legal", "transparency",
  "https://www.abgeordnetenwatch.de/api/v2/politicians?range_end=50",
  "data",
  "de", "[\"germany\",\"parliament\",\"politicians\",\"pep\"]", 86400,
  "Structured records of German federal and state politicians, mandates and party affiliations.");

VJSON(gov_de_abgeordnetenwatch_polls, "gov-de-abgeordnetenwatch-polls", "Abgeordnetenwatch — Bundestag Votes", "Abgeordnetenwatch 連邦議会採決",
  "legal", "parliament",
  "https://www.abgeordnetenwatch.de/api/v2/polls?range_end=50",
  "data",
  "de", "[\"germany\",\"parliament\",\"votes\",\"bundestag\"]", 86400,
  "Recorded Bundestag and Landtag votes with per-member voting behaviour.");

VJSON(gov_de_openlegaldata_cases, "gov-de-openlegaldata-cases", "Open Legal Data — German Court Decisions", "Open Legal Data ドイツ判例",
  "legal", "courts",
  "https://de.openlegaldata.io/api/cases/?limit=50",
  "results",
  "de", "[\"germany\",\"courts\",\"judgments\",\"caselaw\"]", 21600,
  "Full-text German court decisions from federal and state courts in structured form.");

VJSON(gov_de_openlegaldata_laws, "gov-de-openlegaldata-laws", "Open Legal Data — German Statutes", "Open Legal Data ドイツ法令",
  "legal", "parliament",
  "https://de.openlegaldata.io/api/laws/?limit=50",
  "results",
  "de", "[\"germany\",\"legislation\",\"statute\"]", 86400,
  "Structured German federal statutes and individual code sections.");

/* Tweede Kamer / Folketing OData rows: `$orderby=<modified> desc,<key>`
 * (2026-11-07), copied from the sorted siblings (GewijzigdOp desc on TK
 * Besluit, opdateringsdato desc on ft.dk Sag/Sagstrin/Dokument) and made a
 * TOTAL order with the entity key, because many records share one timestamp
 * (TK Stemming/Document, ft.dk Stemme: identical GewijzigdOp/opdateringsdato
 * on consecutive rows). Without an order these $top/$skip walks read an
 * arbitrary slice — TK's default first rows are dated 2008, 2019, 2024 mixed —
 * of collections up to 1,035,132 (TK Stemming) and 1,840,932 (ft.dk Stemme);
 * neither server publishes a nextLink for these requests. With it, the
 * 20-page ceiling is the most recently modified $top x 20, a window. Both
 * servers read the clause: a bogus $orderby is HTTP 400 ("Could not find a
 * property named 'Frobnicate'" on TK). Small entity sets (TK Zaal 64,
 * Fractie 160, Commissie 234; ft.dk Aktørtype 13 …) read whole either way. */
VJSON(gov_dk_ft_afstemning, "gov-dk-ft-afstemning", "Folketinget — Votes", "デンマーク議会 採決",
  "legal", "parliament",
  "https://oda.ft.dk/api/Afstemning?$top=50&$orderby=opdateringsdato%20desc,id",
  "value",
  "da", "[\"denmark\",\"parliament\",\"votes\"]", 3600,
  "Recorded votes in the Danish Folketing with outcome and vote counts.");

VJSON(gov_dk_ft_aktoer, "gov-dk-ft-aktoer", "Folketinget — Actors Registry", "デンマーク議会 関係者登録",
  "legal", "parliament",
  "https://oda.ft.dk/api/Akt%C3%B8r?$top=50&$orderby=opdateringsdato%20desc,id",
  "value",
  "da", "[\"denmark\",\"parliament\",\"members\",\"pep\"]", 86400,
  "Registry of people and bodies in Danish parliamentary records: MPs, ministries, committees.");

VJSON(gov_dk_ft_dokument, "gov-dk-ft-dokument", "Folketinget — Documents", "デンマーク議会 文書",
  "legal", "parliament",
  "https://oda.ft.dk/api/Dokument?$top=50&$orderby=opdateringsdato%20desc",
  "value",
  "da", "[\"denmark\",\"parliament\",\"documents\"]", 3600,
  "Documents filed in the Danish Folketing with type, date and case linkage.");

VJSON(gov_dk_ft_moede, "gov-dk-ft-moede", "Folketinget — Meetings", "デンマーク議会 会議",
  "legal", "parliament",
  "https://oda.ft.dk/api/M%C3%B8de?$top=50&$orderby=opdateringsdato%20desc,id",
  "value",
  "da", "[\"denmark\",\"parliament\",\"meetings\"]", 3600,
  "Danish Folketing sittings and committee meetings with agenda linkage.");

VJSON(gov_dk_ft_sag, "gov-dk-ft-sag", "Folketinget — Parliamentary Cases", "デンマーク議会 議案",
  "legal", "parliament",
  "https://oda.ft.dk/api/Sag?$top=50&$orderby=opdateringsdato%20desc",
  "value",
  "da", "[\"denmark\",\"parliament\",\"bills\"]", 3600,
  "Danish Folketing cases (bills, motions, inquiries) ordered by most recent update.");

/* REMOVED 2026-10-25: gov-echr-hudoc read hudoc.echr.coe.int, whose every
 * record field is nested under "columns", so VJSON had nothing to key or title
 * and stored 0 records while transferring 222 KB over 20 requests a run.
 * Replaced by ECHR_HUDOC_INDEX in collectors/pivot/table/hp_courts_legal.c,
 * beside the entity pivot that has keyed on columns.itemid all along: the whole
 * 232,481-document index read over a cycle in date order. The measurement, and
 * the control that proves the sort is honoured, are in that row's comment. */

VRSS(gov_edpb_news, "gov-edpb-news", "European Data Protection Board — News", "欧州データ保護会議 ニュース",
  "legal", "regulator",
  "https://www.edpb.europa.eu/rss.xml",
  "en", "[\"eu\",\"gdpr\",\"dataprotection\",\"privacy\"]", 3600,
  "EDPB guidelines, binding decisions and statements on EU data protection enforcement.");

VJSON(gov_fbi_wanted, "gov-fbi-wanted", "FBI — Wanted Persons API", "FBI 指名手配リスト",
  "legal", "watchlist",
  "https://api.fbi.gov/wanted/v1/list",
  "items",
  "en", "[\"usa\",\"fbi\",\"wanted\",\"watchlist\"]", 21600,
  "Structured FBI wanted and seeking-information records with aliases, images and field office.");

VJSON(gov_fr_bodacc_ods, "gov-fr-bodacc-ods", "BODACC — French Commercial Gazette", "BODACC フランス商事公告",
  "legal", "gazette",
  "https://bodacc-datadila.opendatasoft.com/api/records/1.0/search/?dataset=annonces-commerciales&rows=50&sort=dateparution",
  "records",
  "fr", "[\"france\",\"gazette\",\"insolvency\",\"companies\"]", 21600,
  "French Bulletin officiel des annonces civiles et commerciales: incorporations, sales and insolvencies.");

VRSS(gov_fr_senat_presse, "gov-fr-senat-presse", "Sénat — Press Releases", "フランス上院 報道発表",
  "legal", "parliament",
  "https://www.senat.fr/rss/presse.xml",
  "fr", "[\"france\",\"parliament\",\"senate\"]", 3600,
  "Press releases and legislative announcements from the French Senate.");

VRSS(gov_govinfo_bills, "gov-govinfo-bills", "GovInfo — Congressional Bills", "米国連邦議会 法案",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/bills.xml",
  "en", "[\"usa\",\"legislation\",\"bills\",\"congress\"]", 3600,
  "Newly published US House and Senate bill texts from the Government Publishing Office.");

VRSS(gov_govinfo_cdoc, "gov-govinfo-cdoc", "GovInfo — Congressional Documents", "米国連邦議会 文書",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/cdoc.xml",
  "en", "[\"usa\",\"congress\",\"documents\"]", 86400,
  "Congressional documents submitted to the House and Senate.");

VRSS(gov_govinfo_cfr, "gov-govinfo-cfr", "GovInfo — Code of Federal Regulations", "米国連邦規則集",
  "legal", "regulator",
  "https://www.govinfo.gov/rss/cfr.xml",
  "en", "[\"usa\",\"regulation\",\"cfr\",\"codified\"]", 86400,
  "Annual and updated titles of the US Code of Federal Regulations.");

VRSS(gov_govinfo_chrg, "gov-govinfo-chrg", "GovInfo — Congressional Hearings", "米国連邦議会 公聴会記録",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/chrg.xml",
  "en", "[\"usa\",\"congress\",\"hearings\",\"transcripts\"]", 86400,
  "Full transcripts of US Congressional committee hearings as published.");

VRSS(gov_govinfo_comps, "gov-govinfo-comps", "GovInfo — Statute Compilations", "米国 法令編纂集",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/comps.xml",
  "en", "[\"usa\",\"statute\",\"compilation\"]", 86400,
  "Compilations of statutes as amended, prepared by the House Office of the Law Revision Counsel.");

VRSS(gov_govinfo_cprt, "gov-govinfo-cprt", "GovInfo — Congressional Committee Prints", "米国議会委員会印刷物",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/cprt.xml",
  "en", "[\"usa\",\"congress\",\"committee\"]", 86400,
  "Committee prints: staff studies and background reports prepared for US Congressional committees.");

VRSS(gov_govinfo_crec, "gov-govinfo-crec", "GovInfo — Congressional Record", "米国連邦議会議事録",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/crec.xml",
  "en", "[\"usa\",\"congress\",\"hansard\",\"debates\"]", 3600,
  "The daily Congressional Record — verbatim proceedings of the US House and Senate.");

VRSS(gov_govinfo_crpt, "gov-govinfo-crpt", "GovInfo — Congressional Reports", "米国連邦議会 報告書",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/crpt.xml",
  "en", "[\"usa\",\"congress\",\"reports\"]", 86400,
  "House and Senate committee reports accompanying legislation.");

VRSS(gov_govinfo_hob, "gov-govinfo-hob", "GovInfo — History of Bills", "米国 法案審議経過",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/hob.xml",
  "en", "[\"usa\",\"congress\",\"legislative-history\"]", 86400,
  "History of Bills: procedural action trail for legislation before the US Congress.");

VRSS(gov_govinfo_plaw, "gov-govinfo-plaw", "GovInfo — Public Laws", "米国 成立法律",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/plaw.xml",
  "en", "[\"usa\",\"legislation\",\"statute\"]", 86400,
  "Public Laws as enacted, published by the US Government Publishing Office.");

VRSS(gov_govinfo_statute, "gov-govinfo-statute", "GovInfo — Statutes at Large", "米国 法令全書",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/statute.xml",
  "en", "[\"usa\",\"statute\",\"statutes-at-large\"]", 86400,
  "United States Statutes at Large, the permanent collection of enacted federal law.");

VRSS(gov_govinfo_uscode, "gov-govinfo-uscode", "GovInfo — United States Code", "米国 合衆国法典",
  "legal", "parliament",
  "https://www.govinfo.gov/rss/uscode.xml",
  "en", "[\"usa\",\"statute\",\"uscode\",\"codified\"]", 86400,
  "Newly released titles and sections of the codified United States Code.");

VJSON(gov_govtrack_bills, "gov-govtrack-bills", "GovTrack — US Bill Status", "GovTrack 米国法案ステータス",
  "legal", "parliament",
  "https://www.govtrack.us/api/v2/bill?limit=50&order_by=-current_status_date",
  "objects",
  "en", "[\"usa\",\"congress\",\"bills\",\"status\"]", 3600,
  "Structured status changes for US federal bills, ordered by most recent action.");

VJSON(gov_govtrack_roles, "gov-govtrack-roles", "GovTrack — Sitting Members of Congress", "GovTrack 現職議員一覧",
  "legal", "parliament",
  "https://www.govtrack.us/api/v2/role?limit=50&current=true",
  "objects",
  "en", "[\"usa\",\"congress\",\"members\",\"pep\"]", 86400,
  "Current US Senators and Representatives with party, state and term dates.");

VJSON(gov_govtrack_votes, "gov-govtrack-votes", "GovTrack — US Congressional Votes", "GovTrack 米国議会採決",
  "legal", "parliament",
  "https://www.govtrack.us/api/v2/vote?limit=50&order_by=-created",
  "objects",
  "en", "[\"usa\",\"congress\",\"votes\",\"rollcall\"]", 3600,
  "Roll-call votes in the US House and Senate with chamber, result and question.");

VRSS(gov_govuk_cma_cases, "gov-govuk-cma-cases", "CMA — Competition Cases", "英国CMA 競争法事件",
  "legal", "regulator",
  "https://www.gov.uk/cma-cases.atom",
  "en", "[\"uk\",\"cma\",\"antitrust\",\"mergers\"]", 3600,
  "UK Competition and Markets Authority merger, cartel and market investigation case updates.");

VRSS(gov_govuk_org_ago, "gov-govuk-org-ago", "Attorney General's Office — Announcements", "英国法務長官府 発表",
  "legal", "courts",
  "https://www.gov.uk/government/organisations/attorney-generals-office.atom",
  "en", "[\"uk\",\"attorneygeneral\",\"prosecution\"]", 3600,
  "UK Attorney General's Office announcements, including unduly lenient sentence referrals.");

VRSS(gov_govuk_org_charity, "gov-govuk-org-charity", "Charity Commission — Announcements", "英国チャリティ委員会 発表",
  "legal", "regulator",
  "https://www.gov.uk/government/organisations/charity-commission.atom",
  "en", "[\"uk\",\"charities\",\"registry\",\"inquiries\"]", 3600,
  "UK Charity Commission statutory inquiries, removals and regulatory alerts.");

VRSS(gov_govuk_org_cma, "gov-govuk-org-cma", "CMA — Announcements", "英国競争・市場庁 発表",
  "legal", "regulator",
  "https://www.gov.uk/government/organisations/competition-and-markets-authority.atom",
  "en", "[\"uk\",\"cma\",\"competition\",\"consumer\"]", 3600,
  "UK Competition and Markets Authority news beyond formal case pages.");

VRSS(gov_govuk_org_cps, "gov-govuk-org-cps", "Crown Prosecution Service — Announcements", "英国検察庁 発表",
  "legal", "courts",
  "https://www.gov.uk/government/organisations/crown-prosecution-service.atom",
  "en", "[\"uk\",\"cps\",\"prosecution\",\"charges\"]", 3600,
  "UK Crown Prosecution Service charging decisions and prosecution outcomes.");

VRSS(gov_govuk_org_gambling, "gov-govuk-org-gambling", "Gambling Commission — Announcements", "英国賭博委員会 発表",
  "legal", "regulator",
  "https://www.gov.uk/government/organisations/gambling-commission.atom",
  "en", "[\"uk\",\"gambling\",\"licensing\",\"enforcement\"]", 3600,
  "UK Gambling Commission licence actions, fines and regulatory decisions.");

VRSS(gov_govuk_org_gld, "gov-govuk-org-gld", "Government Legal Department", "英国政府法務省",
  "legal", "courts",
  "https://www.gov.uk/government/organisations/government-legal-department.atom",
  "en", "[\"uk\",\"legal\",\"litigation\"]", 3600,
  "UK Government Legal Department litigation and legal-service announcements.");

VRSS(gov_govuk_org_hmcts, "gov-govuk-org-hmcts", "HM Courts and Tribunals Service", "英国裁判所・審判所庁",
  "legal", "courts",
  "https://www.gov.uk/government/organisations/hm-courts-and-tribunals-service.atom",
  "en", "[\"uk\",\"courts\",\"tribunals\",\"listings\"]", 3600,
  "UK courts and tribunals service operational notices and listing changes.");

VRSS(gov_govuk_org_moj, "gov-govuk-org-moj", "Ministry of Justice — Announcements", "英国法務省 発表",
  "legal", "courts",
  "https://www.gov.uk/government/organisations/ministry-of-justice.atom",
  "en", "[\"uk\",\"justice\",\"courts\",\"prisons\"]", 3600,
  "UK Ministry of Justice announcements on courts, sentencing and prisons.");

VRSS(gov_govuk_org_nca, "gov-govuk-org-nca", "National Crime Agency — Announcements", "英国国家犯罪対策庁 発表",
  "legal", "watchlist",
  "https://www.gov.uk/government/organisations/national-crime-agency.atom",
  "en", "[\"uk\",\"nca\",\"organisedcrime\",\"lawenforcement\"]", 3600,
  "UK National Crime Agency operations against organised crime, trafficking and money laundering.");

/* gov-hk-legco-bills: removed 2026-10-25: it read the same bills feed as eas-hk-legco-bills at 25 a page (docs/removed-sources-2026-10-25-legco.tsv). */

VRSS(gov_icc_press, "gov-icc-press", "International Criminal Court — News", "国際刑事裁判所 ニュース",
  "legal", "courts",
  "https://www.icc-cpi.int/rss.xml",
  "en", "[\"icc\",\"warcrimes\",\"courts\",\"international\"]", 3600,
  "International Criminal Court press releases, arrest warrants and situation updates.");

VJSON_KEYED(gov_il_knesset_bills, "gov-il-knesset-bills", "Knesset — Israeli Bills", "クネセト イスラエル法案",
  "legal", "parliament",
  "https://knesset.gov.il/Odata/ParliamentInfo.svc/KNS_Bill?$top=50&$format=json",
  "value",
  "he", "[\"israel\",\"parliament\",\"bills\"]", 3600,
  "Bills before the Israeli Knesset with status, initiator and committee, via the official OData service.",
  "BillID");

VJSON_KEYED(gov_il_knesset_committees, "gov-il-knesset-committees", "Knesset — Committees", "クネセト 委員会",
  "legal", "parliament",
  "https://knesset.gov.il/Odata/ParliamentInfo.svc/KNS_Committee?$top=50&$format=json",
  "value",
  "he", "[\"israel\",\"parliament\",\"committees\"]", 604800,
  "Israeli Knesset committees with type and Knesset term.",
  "CommitteeID");

VJSON_KEYED(gov_il_knesset_members, "gov-il-knesset-members", "Knesset — Person Registry", "クネセト 人物登録",
  "legal", "parliament",
  "https://knesset.gov.il/Odata/ParliamentInfo.svc/KNS_Person?$top=50&$format=json",
  "value",
  "he", "[\"israel\",\"parliament\",\"members\",\"pep\"]", 86400,
  "Registry of Knesset members and officials appearing in parliamentary records.",
  "PersonID");
