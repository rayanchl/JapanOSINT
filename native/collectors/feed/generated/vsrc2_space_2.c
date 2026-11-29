/* Verified-live space sources (54), part 2.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

VJSON(sci_nasa_cmr_tools, "sci-nasa-cmr-tools", "NASA CMR tool registry", "NASA CMR ツールレジストリ",
  "space", "repository",
  "https://cmr.earthdata.nasa.gov/search/tools.json?page_size=100",
  "items",
  "en", "[\"nasa\",\"earthdata\",\"metadata\"]", 86400,
  "Registered analysis tools associated with NASA Earth science collections.");

VJSON(sci_nasa_cmr_variables, "sci-nasa-cmr-variables", "NASA CMR variable registry", "NASA CMR 変数レジストリ",
  "space", "repository",
  "https://cmr.earthdata.nasa.gov/search/variables.json?page_size=100",
  "items",
  "en", "[\"nasa\",\"earthdata\",\"variables\"]", 86400,
  "Variable-level metadata across NASA Earth observation collections.");

/* /v2/datasets/ answers a MAP keyed by accession — {"OSD-1":{"REST_URL":…}, …},
 * 316 members live 2026-09-15 — with no array and no scalar at the top, so 0
 * were emitted. Each member becomes a record carrying its accession. */
#include "_vjson_shapes.inc"
static void genelab_prep(cJSON *doc) { vshape_map(doc, "", "accession"); }

VJSON_PREP(sci_nasa_genelab_studies, "sci-nasa-genelab-studies", "NASA GeneLab / OSDR datasets", "NASA GeneLab／OSDR データセット",
  "space", "genomics",
  "https://visualization.osdr.nasa.gov/biodata/api/v2/datasets/",
  "records",
  "en", "[\"nasa\",\"spaceomics\",\"genomics\"]", 86400,
  "Omics datasets from spaceflight experiments, indexed by OSD accession.",
  "accession", genelab_prep);

/* 2026-11-12: `year_start=2025` was frozen at authoring (a floor that only
 * grows). `{date-1y:%Y}` keeps the authoring intent — last year and this —
 * rolling: rendered 2025 it answered total_hits 5,385 (2026 alone: 3,229).
 * The next-page link is at `collection.links` (rel=next), which
 * jo_next_link() does not read (it reads a root `links` array), so this
 * row reads one page of 100 a run. */
VJSON(sci_nasa_images_search, "sci-nasa-images-search", "NASA image and media library", "NASA 画像・映像ライブラリ",
  "space", "spaceflight",
  "https://images-api.nasa.gov/search?q=spacecraft&media_type=image&year_start={date-1y:%Y}",
  "collection.items",
  "en", "[\"nasa\",\"imagery\",\"media\"]", 21600,
  "Keyword search over NASA's public image, audio and video library.");

VJSON(sci_nasa_osdr_studies, "sci-nasa-osdr-studies", "NASA Open Science Data Repository", "NASA オープンサイエンスデータリポジトリ",
  "space", "repository",
  "https://osdr.nasa.gov/osdr/data/search?term=space&size=50",
  "hits.hits",
  "en", "[\"nasa\",\"spaceomics\",\"repository\"]", 86400,
  "Spaceflight biology and physical science studies flown on ISS and other platforms.");

VRSS(sci_nasa_science_feed, "sci-nasa-science-feed", "NASA Science news", "NASA サイエンス ニュース",
  "space", "spaceflight",
  "https://science.nasa.gov/feed/",
  "en", "[\"nasa\",\"science\",\"missions\"]", 7200,
  "NASA Science Mission Directorate results and mission updates.");

VRSS(sci_nasablog_kennedy, "sci-nasablog-kennedy", "NASA Kennedy Space Center blog", "NASA ケネディ宇宙センター ブログ",
  "space", "spaceflight",
  "https://blogs.nasa.gov/kennedy/feed/",
  "en", "[\"nasa\",\"ksc\",\"launch\"]", 3600,
  "Kennedy Space Center launch and processing operations.");

VRSS(sci_nasablog_spacestation, "sci-nasablog-spacestation", "NASA Space Station blog", "NASA 国際宇宙ステーション ブログ",
  "space", "spaceflight",
  "https://blogs.nasa.gov/spacestation/feed/",
  "en", "[\"iss\",\"nasa\",\"operations\"]", 3600,
  "ISS daily operations, spacewalks, visiting vehicles and crew activity.");

VRSS(sci_nrao_news, "sci-nrao-news", "NRAO radio astronomy news", "米国立電波天文台 ニュース",
  "space", "astronomy",
  "https://public.nrao.edu/news/feed/",
  "en", "[\"radio-astronomy\",\"nrao\",\"vla\",\"alma\"]", 21600,
  "National Radio Astronomy Observatory results from VLA, VLBA and ALMA.");

VRSS(sci_planetary_society, "sci-planetary-society", "The Planetary Society articles", "惑星協会 記事",
  "space", "spaceflight",
  "https://www.planetary.org/rss/articles",
  "en", "[\"planetary-science\",\"advocacy\"]", 21600,
  "Planetary Society analysis of planetary missions and space policy.");

VJSON(sci_satnogs_modes, "sci-satnogs-modes", "SatNOGS modulation modes", "SatNOGS 変調方式一覧",
  "space", "spaceflight",
  "https://db.satnogs.org/api/modes/?format=json",
  "",
  "en", "[\"satellite\",\"rf\",\"satnogs\"]", 86400,
  "Reference list of modulation modes used across the SatNOGS network.");

VJSON(sci_satnogs_satellites, "sci-satnogs-satellites", "SatNOGS satellite database", "SatNOGS 衛星データベース",
  "space", "spaceflight",
  "https://db.satnogs.org/api/satellites/?format=json",
  "",
  "en", "[\"satellite\",\"smallsat\",\"satnogs\"]", 86400,
  "Community satellite registry with NORAD ID, status and operator for small satellites.");

VJSON(sci_satnogs_tle, "sci-satnogs-tle", "SatNOGS orbital element sets", "SatNOGS 軌道要素（TLE）",
  "space", "spaceflight",
  "https://db.satnogs.org/api/tle/?format=json",
  "",
  "en", "[\"satellite\",\"tle\",\"orbit\"]", 21600,
  "Current two-line element sets curated by the SatNOGS network.");

VCSV(sci_silso_sunspot_daily, "sci-silso-sunspot-daily", "SILSO daily sunspot number", "SILSO 日別黒点相対数",
  "space", "physics",
  "https://www.sidc.be/SILSO/DATA/SN_d_tot_V2.0.csv",
  "en", "[\"solar\",\"sunspot\",\"silso\"]", 86400,
  "Royal Observatory of Belgium daily international sunspot number, the reference solar activity series.");

VCSV(sci_silso_sunspot_monthly, "sci-silso-sunspot-monthly", "SILSO monthly sunspot number", "SILSO 月別黒点相対数",
  "space", "physics",
  "https://www.sidc.be/SILSO/DATA/SN_m_tot_V2.0.csv",
  "en", "[\"solar\",\"sunspot\",\"silso\"]", 86400,
  "Monthly mean international sunspot number back to 1749.");

/* The ten SIMBAD rows below and the two VizieR rows further down all fetched
 * 200 real objects and stored NONE. A TAP endpoint asked for format=json
 * answers with VOTable-in-JSON — {"metadata":[{name,datatype,…}],
 * "data":[["PSR J2223+0818",335.89,8.30,"Psr",""], …]} — so the declared path
 * "data" resolves to an array of ARRAYS. lib/jsonlist.c derives a row only
 * from an object, so every one of those 200 records was dropped as shape
 * noise with the run reporting success.
 *
 * The same TAP service answers format=csv with a header line and one record
 * per row, which csv_parse_dc turns into exactly the header-keyed objects
 * jsonlist wants — hence VCSV rather than VJSON. `main_id` is additionally
 * aliased to `name` in our own ADQL because the uid/label precedence list has
 * no entry ending in `_id` for a title; the alias renames a column we are
 * already selecting and invents no value. Verified live 2026-09-07: every one
 * of the twelve queries returns HTTP 200 with a header row and 200 (VizieR
 * tables: 300) data rows. */
VCSV(sci_simbad_agn, "sci-simbad-agn", "SIMBAD active galactic nuclei", "SIMBAD 活動銀河核",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27AGN%27",
  "en", "[\"agn\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued active galactic nuclei.");

VCSV(sci_simbad_blazars, "sci-simbad-blazars", "SIMBAD blazars", "SIMBAD ブレーザー",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27Bla%27",
  "en", "[\"blazar\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued blazars, key targets for neutrino and gamma-ray follow-up.");

VCSV(sci_simbad_brown_dwarfs, "sci-simbad-brown-dwarfs", "SIMBAD brown dwarfs", "SIMBAD 褐色矮星",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27BD*%27",
  "en", "[\"brown-dwarf\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued brown dwarf objects.");

VCSV(sci_simbad_gamma_ray_bursts, "sci-simbad-gamma-ray-bursts", "SIMBAD gamma-ray burst objects", "SIMBAD ガンマ線バースト天体",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27gB%27",
  "en", "[\"grb\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued gamma-ray burst sources.");

VCSV(sci_simbad_gravitational_lenses, "sci-simbad-gravitational-lenses", "SIMBAD gravitational lens images", "SIMBAD 重力レンズ像",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27LeI%27",
  "en", "[\"lensing\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued gravitationally lensed images.");

VCSV(sci_simbad_maser, "sci-simbad-maser", "SIMBAD maser sources", "SIMBAD メーザー源",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27Mas%27",
  "en", "[\"maser\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued astrophysical maser sources.");

VCSV(sci_simbad_nova, "sci-simbad-nova", "SIMBAD novae", "SIMBAD 新星",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27No*%27",
  "en", "[\"nova\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued novae.");

VCSV(sci_simbad_pulsars, "sci-simbad-pulsars", "SIMBAD pulsars", "SIMBAD パルサー",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27Psr%27",
  "en", "[\"pulsar\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued pulsars with spectral and positional data.");

VCSV(sci_simbad_supernovae, "sci-simbad-supernovae", "SIMBAD supernova objects", "SIMBAD 超新星天体",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27SN*%27",
  "en", "[\"supernova\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued supernovae with identifiers, coordinates and object type.");

VCSV(sci_simbad_xray_binaries, "sci-simbad-xray-binaries", "SIMBAD X-ray binaries", "SIMBAD X線連星",
  "space", "astronomy",
  "https://simbad.cds.unistra.fr/simbad/sim-tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+main_id+as+name,ra,dec,otype,sp_type+from+basic+where+otype%3D%27XB*%27",
  "en", "[\"xray-binary\",\"simbad\",\"catalogue\"]", 86400,
  "Catalogued X-ray binary systems.");

VRSS(sci_skyandtelescope_news, "sci-skyandtelescope-news", "Sky & Telescope", "スカイ＆テレスコープ",
  "space", "astronomy",
  "https://skyandtelescope.org/feed/",
  "en", "[\"astronomy\",\"observing\"]", 21600,
  "Observational astronomy news and sky events.");

VJSON(sci_ssd_cad_2026_close, "sci-ssd-cad-2026-close", "JPL close approaches — Earth (very close)", "JPL 接近通過 — 地球（超接近）",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/cad.api?dist-max=0.01&date-min=now&date-max=%2B1825&fullname=true",
  "data",
  "en", "[\"neo\",\"close-approach\",\"jpl\"]", 21600,
  "Predicted small-body close approaches to Earth (very close) with distance and relative velocity.");

VJSON(sci_ssd_cad_jupiter, "sci-ssd-cad-jupiter", "JPL close approaches — jupiter", "JPL 接近通過 — jupiter",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/cad.api?body=Juptr&dist-max=0.5&date-min=2026-01-01&date-max=2028-01-01",
  "fields",
  "en", "[\"neo\",\"close-approach\",\"jpl\"]", 21600,
  "Predicted small-body close approaches to jupiter with distance and relative velocity.");

VJSON(sci_ssd_cad_large_objects, "sci-ssd-cad-large-objects", "JPL close approaches — Earth (large objects)", "JPL 接近通過 — 地球（大型天体）",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/cad.api?dist-max=0.2&date-min=now&date-max=%2B1000&diameter=true&h-max=22",
  "data",
  "en", "[\"neo\",\"close-approach\",\"jpl\"]", 21600,
  "Predicted small-body close approaches to Earth (large objects) with distance and relative velocity.");

VJSON(sci_ssd_cad_mars, "sci-ssd-cad-mars", "JPL close approaches — Mars", "JPL 接近通過 — 火星",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/cad.api?body=Mars&dist-max=0.1&date-min=now&date-max=%2B1825",
  "data",
  "en", "[\"neo\",\"close-approach\",\"jpl\"]", 21600,
  "Predicted small-body close approaches to Mars with distance and relative velocity.");

VJSON(sci_ssd_cad_moon, "sci-ssd-cad-moon", "JPL close approaches — the Moon", "JPL 接近通過 — 月",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/cad.api?body=Moon&dist-max=0.05&date-min=now&date-max=%2B1825",
  "data",
  "en", "[\"neo\",\"close-approach\",\"jpl\"]", 21600,
  "Predicted small-body close approaches to the Moon with distance and relative velocity.");

VJSON(sci_ssd_cad_venus, "sci-ssd-cad-venus", "JPL close approaches — Venus", "JPL 接近通過 — 金星",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/cad.api?body=Venus&dist-max=0.1&date-min=now&date-max=%2B1825",
  "data",
  "en", "[\"neo\",\"close-approach\",\"jpl\"]", 21600,
  "Predicted small-body close approaches to Venus with distance and relative velocity.");

VJSON(sci_ssd_fireball_located, "sci-ssd-fireball-located", "JPL fireball atmospheric impacts", "JPL 火球（大気圏突入）観測",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/fireball.api?req-loc=true&limit=200",
  "data",
  "en", "[\"fireball\",\"bolide\",\"impact\"]", 21600,
  "US government sensor detections of bolide airbursts with latitude, longitude, altitude and radiated energy.");

VJSON(sci_ssd_nhats, "sci-ssd-nhats", "JPL NHATS human-accessible NEOs", "JPL NHATS 有人到達可能な地球近傍天体",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/nhats.api",
  "data",
  "en", "[\"neo\",\"mission-design\",\"nasa\"]", 86400,
  "Near-Earth objects assessed as reachable by crewed missions, with delta-v and trip time.");

VJSON(sci_ssd_sbdb_atira, "sci-ssd-sbdb-atira", "JPL SBDB — ATIRA group", "JPL 小天体DB — ATIRA",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=IEO&limit=500",
  "data",
  "en", "[\"asteroid\",\"neo\",\"jpl\",\"atira\"]", 86400,
  "JPL Small-Body Database query for the ATIRA group with MOID and diameter.");

VJSON(sci_ssd_sbdb_class_amo, "sci-ssd-sbdb-class-amo", "JPL SBDB — AMO class small bodies", "JPL 小天体DB — アモール群",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=AMO&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"amo\"]", 86400,
  "Orbital elements and absolute magnitude for AMO-class small bodies.");

VJSON(sci_ssd_sbdb_class_apo, "sci-ssd-sbdb-class-apo", "JPL SBDB — APO class small bodies", "JPL 小天体DB — アポロ群",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=APO&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"apo\"]", 86400,
  "Orbital elements and absolute magnitude for APO-class small bodies.");

VJSON(sci_ssd_sbdb_class_ate, "sci-ssd-sbdb-class-ate", "JPL SBDB — ATE class small bodies", "JPL 小天体DB — アテン群",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=ATE&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"ate\"]", 86400,
  "Orbital elements and absolute magnitude for ATE-class small bodies.");

VJSON(sci_ssd_sbdb_class_cen, "sci-ssd-sbdb-class-cen", "JPL SBDB — CEN class small bodies", "JPL 小天体DB — ケンタウルス族",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=CEN&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"cen\"]", 86400,
  "Orbital elements and absolute magnitude for CEN-class small bodies.");

VJSON(sci_ssd_sbdb_class_imb, "sci-ssd-sbdb-class-imb", "JPL SBDB — IMB class small bodies", "JPL 小天体DB — 内側小惑星帯",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=IMB&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"imb\"]", 86400,
  "Orbital elements and absolute magnitude for IMB-class small bodies.");

VJSON(sci_ssd_sbdb_class_mba, "sci-ssd-sbdb-class-mba", "JPL SBDB — MBA class small bodies", "JPL 小天体DB — 小惑星帯",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=MBA&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"mba\"]", 86400,
  "Orbital elements and absolute magnitude for MBA-class small bodies.");

VJSON(sci_ssd_sbdb_class_omb, "sci-ssd-sbdb-class-omb", "JPL SBDB — OMB class small bodies", "JPL 小天体DB — 外側小惑星帯",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=OMB&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"omb\"]", 86400,
  "Orbital elements and absolute magnitude for OMB-class small bodies.");

VJSON(sci_ssd_sbdb_class_tjn, "sci-ssd-sbdb-class-tjn", "JPL SBDB — TJN class small bodies", "JPL 小天体DB — 木星トロヤ群",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=TJN&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"tjn\"]", 86400,
  "Orbital elements and absolute magnitude for TJN-class small bodies.");

VJSON(sci_ssd_sbdb_class_tno, "sci-ssd-sbdb-class-tno", "JPL SBDB — TNO class small bodies", "JPL 小天体DB — 太陽系外縁天体",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,e,a,i,class&sb-class=TNO&limit=500",
  "data",
  "en", "[\"asteroid\",\"orbit\",\"jpl\",\"tno\"]", 86400,
  "Orbital elements and absolute magnitude for TNO-class small bodies.");

VJSON(sci_ssd_sbdb_comets, "sci-ssd-sbdb-comets", "JPL SBDB — COMETS group", "JPL 小天体DB — COMETS",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,e,a,i,class&sb-kind=c&limit=1000",
  "data",
  "en", "[\"asteroid\",\"neo\",\"jpl\",\"comets\"]", 86400,
  "JPL Small-Body Database query for the COMETS group with MOID and diameter.");

VJSON(sci_ssd_sbdb_group_neo, "sci-ssd-sbdb-group-neo", "JPL SBDB — NEO group", "JPL 小天体DB — 地球近傍天体",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,moid,class&sb-group=neo&limit=1000",
  "data",
  "en", "[\"asteroid\",\"neo\",\"jpl\",\"neo\"]", 86400,
  "JPL Small-Body Database query for the NEO group with MOID and diameter.");

VJSON(sci_ssd_sbdb_group_pha, "sci-ssd-sbdb-group-pha", "JPL SBDB — PHA group", "JPL 小天体DB — 潜在的危険小惑星",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,diameter,moid,class&sb-group=pha&limit=1000",
  "data",
  "en", "[\"asteroid\",\"neo\",\"jpl\",\"pha\"]", 86400,
  "JPL Small-Body Database query for the PHA group with MOID and diameter.");

VJSON(sci_ssd_sbdb_jupiter_trojans, "sci-ssd-sbdb-jupiter-trojans", "JPL SBDB — TROJANS group", "JPL 小天体DB — TROJANS",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=full_name,H,e,a,i,class&sb-class=TJN&limit=500",
  "data",
  "en", "[\"asteroid\",\"neo\",\"jpl\",\"trojans\"]", 86400,
  "JPL Small-Body Database query for the TROJANS group with MOID and diameter.");

VJSON(sci_ssd_scout_unconfirmed, "sci-ssd-scout-unconfirmed", "JPL Scout unconfirmed NEO hazard ratings", "JPL スカウト 未確認NEOの危険度評価",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/scout.api",
  "data",
  "en", "[\"neo\",\"impact-risk\",\"nasa\"]", 3600,
  "Provisional hazard assessment for objects still on the confirmation page.");

VJSON(sci_ssd_sentry_risk, "sci-ssd-sentry-risk", "JPL Sentry impact risk table", "JPL センチリー衝突リスク表",
  "space", "astronomy",
  "https://ssd-api.jpl.nasa.gov/sentry.api",
  "data",
  "en", "[\"neo\",\"impact-risk\",\"nasa\"]", 21600,
  "Asteroids with a non-zero computed Earth impact probability.");

VRSS(sci_universe_today, "sci-universe-today", "Universe Today", "ユニバース・トゥデイ",
  "space", "astronomy",
  "https://www.universetoday.com/rss.xml",
  "en", "[\"astronomy\",\"spaceflight\"]", 7200,
  "Daily astronomy and space exploration reporting.");

/* array_path WAS `summary.properties`, AND THAT IS THE ENVELOPE'S SCHEMA BLOCK,
 * NOT ITS RECORDS. Read 2026-11-07 (the url 307s to pds.mcp.nasa.gov, which
 * libcurl follows): the response is `{summary: {hits, properties, ...}, data:
 * [...]}`, where `summary.properties` is an array of property NAMES —
 * "_package_id", "alternate_ids", "lid", "lidvid", … — so row_derive rejected
 * every one of them for not being an object and the row stored 0 records from
 * 395,932 bytes a day while filing its shape notices.
 *
 * It needs no keyed uid or title override: a `data` record carries exactly
 * three top-level scalars, `id`, `type` and `title`, so VJSON's own uid
 * precedence finds `id` and its title list finds `title`.
 *
 * `sort=lid` IS MEASURED AND NOT ASSUMED, in both directions. The control
 * first: `frobnicate=7` answers HTTP **400**, so this endpoint validates its
 * query string and an accepted parameter is being read rather than discarded
 * (and `sort[]=lid` is a 400 too, so the spelling matters). Then the effect:
 * `sort=lid` returns a different first page from the plain query with the same
 * `hits`, so it is honoured. Without it the 50 records are an arbitrary slice
 * redrawn every run — the `dea-stac` and `geo-copernicus-odata-s2` hazard,
 * where an unordered walk re-stores one set and silently skips others.
 *
 * WHAT THIS ROW IS, STATED RATHER THAN IMPLIED: a 50-record sample of a
 * declared **92,789,260** products, and `summary.hits` is in lib/jsonlist.c's
 * declared-total list now so the row says that in a truncation notice every
 * run instead of looking like a complete read. Reading the archive properly
 * means partitioning it (by node, or by investigation) into rows of their own;
 * that is a new-row decision with a cost, not a repair to this one. */
VJSON(sci_usgs_astro_pds, "sci-usgs-astro-pds", "NASA Planetary Data System products", "NASA 惑星データシステム 製品検索",
  "space", "repository",
  "https://pds.nasa.gov/api/search/1/products?limit=50&sort=lid",
  "data",
  "en", "[\"pds\",\"planetary\",\"nasa\"]", 86400,
  "Planetary mission data products across PDS archives: a 50-record slice, by "
  "logical identifier, of a registry declaring 92.8 million products.");

/* Same VOTable-in-JSON shape as the SIMBAD block above; see the note there.
 * No alias is needed on these two: the GCVS row carries `VarName` and the TAP
 * schema row carries `table_name`, both of which the label rules already
 * recognise. Verified live 2026-09-07. */
VCSV(sci_vizier_gcvs, "sci-vizier-gcvs", "VizieR General Catalogue of Variable Stars", "VizieR 変光星総合カタログ",
  "space", "astronomy",
  "https://tapvizier.cds.unistra.fr/TAPVizieR/tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+200+*+from+%22B/gcvs/gcvs_cat%22",
  "en", "[\"variable-star\",\"catalogue\",\"vizier\"]", 86400,
  "GCVS variable star catalogue served over the VizieR TAP endpoint.");

VCSV(sci_vizier_tables, "sci-vizier-tables", "VizieR TAP table inventory", "VizieR TAP テーブル一覧",
  "space", "astronomy",
  "https://tapvizier.cds.unistra.fr/TAPVizieR/tap/sync?request=doQuery&lang=adql&format=csv&query=select+top+300+*+from+tap_schema.tables",
  "en", "[\"catalogue\",\"vizier\",\"tap\"]", 86400,
  "Inventory of astronomical catalogues queryable through VizieR TAP.");
