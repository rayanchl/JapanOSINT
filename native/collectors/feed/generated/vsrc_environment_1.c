/* Verified-live environment sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "_vjson_idkeys.inc"

/* THE ELEVEN BfS ROWS: eight were reading one page of a million records.
 *
 * Measured 2026-10-25 against www.imis.bfs.de, which publishes the total in
 * the same body it serves the page from, so each shortfall below is the
 * service's own arithmetic and not an estimate:
 *
 *     typeName                       read    of         interval
 *     new_gamma_aerosole_24h         1000    670,928    21600
 *     odlinfo_timeseries_odl_1h       500    260,742     3600
 *     new_dwd_iod_24h                1000     97,760    21600
 *     nuklide_boden                   200     95,055    86400
 *     bfg_gesamt_gamma               1000     88,371     3600
 *     eurdep_maxValue                1000*    29,968     3600
 *     bsh_gesamt_gamma_kuenstlich    1000     24,157     3600
 *     eurdep_latestValue             1000*    16,856     3600
 *                                   -----  ---------
 *                                    6700  1,284,847
 *
 * (* those two DECLARED 2000 and were served 1000: the service applies its own
 * cap, so the declared size was above what it will return and every page came
 * back short — and a walk reads a short page as the upstream's end of data.
 * They declare 1000 now, which is what the server gives.)
 *
 * The missing half was only the cursor. geojson_emit_paged()'s mechanism 3
 * advances a cursor when the upstream's own total exceeds what has been read
 * AND THE URL ALREADY NAMES ONE — "the remainder is the server's arithmetic,
 * not ours" — and GeoServer publishes `totalFeatures` in every body. So
 * `startIndex=0` is what these rows lacked, not a code change.
 *
 * `sortBy=id` is a prerequisite, not decoration: GeoServer refuses
 * `startIndex` without a sort on some deployments ("Cannot do natural order
 * without a primary key", recorded in CLAUDE.md from BC's service), and an
 * offset walk with no stable sort skips records on the rest. Verified per
 * typeName before it was written: `startIndex=0` against `startIndex=20` with
 * `sortBy=id` returns 20 + 20 features with overlap 0 on all eight.
 *
 * THREE ROWS ON THE SAME SERVICE ARE DELIBERATELY UNTOUCHED because they are
 * complete: bfs_locations holds 8 features, new_dwd_niederschlag_24h 421 and
 * odlinfo_odl_1h_latest 1,673, each below its declared size. A cursor would
 * buy them nothing and would cost one extra request per run.
 *
 * WHAT IS STILL MISSING, with its arithmetic, because a fix that recovers
 * 20,000 of 670,928 must not be filed as done: the geojson ceiling is 20 pages
 * ($JO_GEOJSON_PAGE_MAX), so a fixed row now reads up to 20,000 a run against
 * 1,000 before. That COMPLETES eurdep_latestValue (17 pages) and discloses a
 * shortfall for the other seven, up to 671 pages for gamma_aerosole. A VGEO
 * row cannot declare `page_max` or `page_resume` — those are hpengine opts —
 * so reading these exhaustively means moving the eight rows into an hp table
 * with `page_param=startIndex`, `page_size=1000`, `page_max=200` and
 * `page_resume=1`, the cycle CLAUDE.md prescribes above 200 pages. The ids and
 * the keys carry over unchanged, because geojson keys a Feature on its own
 * `id` and an hp row with `id_keys="id"` keys on the same field, so no uid
 * moves and nothing needs cleanup_stale_uids.py. That is the next step. */
VGEO(geo_bfs_bfg_gamma, "geo-bfs-bfg-gamma", "BfS Germany — waterway gamma monitoring", "ドイツBfS — 水路ガンマ監視",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:bfg_gesamt_gamma&outputFormat=application/json&maxFeatures=1000&sortBy=id&startIndex=0",
  "en", "[\"germany\",\"radiation\",\"water\"]", 21600,
  "German federal waterway gamma monitoring stations.");

VGEO(geo_bfs_bsh_gamma, "geo-bfs-bsh-gamma", "BfS Germany — marine artificial gamma", "ドイツBfS — 海域人工ガンマ核種",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:bsh_gesamt_gamma_kuenstlich&outputFormat=application/json&maxFeatures=1000&sortBy=id&startIndex=0",
  "en", "[\"germany\",\"radiation\",\"marine\"]", 21600,
  "North Sea and Baltic artificial gamma monitoring by BSH.");

VGEO(geo_bfs_eurdep_latest, "geo-bfs-eurdep-latest", "BfS/EURDEP — European gamma dose rate, latest", "BfS/EURDEP — 欧州空間線量率 最新",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:eurdep_latestValue&outputFormat=application/json&maxFeatures=1000&sortBy=id&startIndex=0",
  "en", "[\"europe\",\"radiation\",\"eurdep\"]", 3600,
  "Latest EURDEP gamma dose rate values across European monitoring networks, with station coordinates.");

VGEO(geo_bfs_eurdep_max, "geo-bfs-eurdep-max", "BfS/EURDEP — European gamma dose rate, maxima", "BfS/EURDEP — 欧州空間線量率 最大値",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:eurdep_maxValue&outputFormat=application/json&maxFeatures=1000&sortBy=id&startIndex=0",
  "en", "[\"europe\",\"radiation\",\"eurdep\"]", 3600,
  "Maximum recent EURDEP dose rate per European station; anomaly screening layer.");

VGEO(geo_bfs_gamma_aerosole, "geo-bfs-gamma-aerosole", "BfS Germany — aerosol gamma nuclides", "ドイツBfS — エアロゾル中ガンマ核種",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:new_gamma_aerosole_24h&outputFormat=application/json&maxFeatures=1000&sortBy=id&startIndex=0",
  "en", "[\"germany\",\"radiation\",\"aerosol\"]", 21600,
  "Airborne particulate gamma nuclide measurements by site.");

VGEO(geo_bfs_iod_24h, "geo-bfs-iod-24h", "BfS Germany — airborne iodine-131", "ドイツBfS — 大気中ヨウ素131",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:new_dwd_iod_24h&outputFormat=application/json&maxFeatures=1000&sortBy=id&startIndex=0",
  "en", "[\"germany\",\"radiation\",\"iodine\"]", 21600,
  "Airborne I-131 measurements, the classic reactor-release indicator.");

VGEO(geo_bfs_locations, "geo-bfs-locations", "BfS Germany — institute locations", "ドイツBfS — 施設所在地",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:bfs_locations&outputFormat=application/json&maxFeatures=2000",
  "en", "[\"germany\",\"radiation\",\"reference\"]", 86400,
  "BfS facility locations; small reference layer.");

VGEO(geo_bfs_niederschlag, "geo-bfs-niederschlag", "BfS Germany — precipitation radioactivity", "ドイツBfS — 降水中放射能",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:new_dwd_niederschlag_24h&outputFormat=application/json&maxFeatures=1000",
  "en", "[\"germany\",\"radiation\",\"precipitation\"]", 21600,
  "Radioactivity in precipitation samples by German site.");

VGEO(geo_bfs_nuklide_boden_small, "geo-bfs-nuklide-boden-small", "BfS Germany — soil nuclide measurements", "ドイツBfS — 土壌核種測定",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:nuklide_boden&outputFormat=application/json&maxFeatures=200&sortBy=id&startIndex=0",
  "en", "[\"germany\",\"radiation\",\"soil\"]", 86400,
  "Soil radionuclide sampling results with site coordinates.");

VGEO(geo_bfs_odl_1h, "geo-bfs-odl-1h", "BfS Germany — gamma dose rate, hourly", "ドイツBfS — 空間線量率(毎時)",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:odlinfo_odl_1h_latest&outputFormat=application/json&maxFeatures=2000",
  "en", "[\"germany\",\"radiation\",\"gammadose\"]", 3600,
  "Roughly 1,700 German ODL probes reporting hourly gamma dose rate with coordinates.");

VGEO(geo_bfs_odl_timeseries, "geo-bfs-odl-timeseries", "BfS Germany — gamma dose rate time series", "ドイツBfS — 空間線量率 時系列",
  "environment", "radiation",
  "https://www.imis.bfs.de/ogc/opendata/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=opendata:odlinfo_timeseries_odl_1h&outputFormat=application/json&maxFeatures=500&sortBy=id&startIndex=0",
  "en", "[\"germany\",\"radiation\",\"timeseries\"]", 3600,
  "Recent hourly dose-rate history per German probe.");

VJSON(geo_defra_ukair_stations, "geo-defra-ukair-stations", "DEFRA UK-AIR — monitoring stations", "英国DEFRA UK-AIR — 観測局",
  "environment", "airquality",
  "https://uk-air.defra.gov.uk/sos-ukair/api/v1/stations",
  "",
  "en", "[\"uk\",\"airquality\",\"stations\"]", 86400,
  "UK air quality monitoring station registry with coordinates.");

VJSON(geo_defra_ukair_timeseries, "geo-defra-ukair-timeseries", "DEFRA UK-AIR — measurement time series", "英国DEFRA UK-AIR — 測定系列",
  "environment", "airquality",
  "https://uk-air.defra.gov.uk/sos-ukair/api/v1/timeseries?expanded=false",
  "",
  "en", "[\"uk\",\"airquality\",\"timeseries\"]", 21600,
  "UK air quality series catalogue linking pollutants to stations.");

VGEO(geo_dwd_biowetter_small, "geo-dwd-biowetter-small", "DWD — biometeorological forecast areas", "ドイツ気象局 — 生気象予報域",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:Biowettervorhersage&outputFormat=application/json&count=30",
  "en", "[\"germany\",\"biometeorology\",\"health\"]", 21600,
  "Health-relevant biometeorological forecast by area polygon.");

/* WFS rows in this file: `startIndex=0` (2026-11-07). geojson_emit_paged()
 * advances a WFS cursor only when the URL already names one AND the body's own
 * numberMatched/totalFeatures exceeds what was read (mechanism 3), so a row
 * without `startIndex` read ONE page of a declared total and stopped. Measured
 * per row (count=5 at startIndex 0 and 5): where the server accepted paging
 * without a sort — GeoServer does that only when it can order by the
 * feature type's primary key — the two pages were disjoint and the row gets
 * `startIndex=0` alone. Where it refused ("Cannot do natural order without a
 * primary key"), the row also gets `sortBy=<a property distinct on the
 * row's first 200 features>`, checked the same way (pages disjoint, total
 * unchanged; a bogus sortBy is HTTP 400 "Illegal property name", so the
 * server reads it). Probe-sized pages (count 2/3/20/50) are 1000 now. The
 * 20-page geojson ceiling still bounds a run; the remainder is disclosed. */
VGEO(geo_dwd_ceilometer, "geo-dwd-ceilometer", "DWD — ceilometer network", "ドイツ気象局 — シーロメータ観測網",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:Ceilometer&outputFormat=application/json&count=500&startIndex=0",
  "en", "[\"germany\",\"cloud\",\"ceilometer\"]", 3600,
  "Cloud base and aerosol backscatter sites across Germany.");

VGEO(geo_dwd_eprofile, "geo-dwd-eprofile", "DWD — E-PROFILE profiler network", "ドイツ気象局 — E-PROFILE 観測網",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:E-PROFILE&outputFormat=application/json&count=500&startIndex=0",
  "en", "[\"europe\",\"profiler\",\"aerosol\"]", 3600,
  "European ceilometer/wind-profiler network stations.");

VGEO(geo_dwd_eucos_gbon, "geo-dwd-eucos-gbon", "DWD — GBON surface station network", "ドイツ気象局 — GBON 地上観測網",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:EUCOS_surface_GBON&outputFormat=application/json&count=1000&sortBy=ID&startIndex=0",
  "en", "[\"global\",\"stations\",\"gbon\"]", 86400,
  "WMO Global Basic Observing Network surface stations.");

VGEO(geo_dwd_eucos_surface, "geo-dwd-eucos-surface", "DWD — EUCOS surface station network", "ドイツ気象局 — EUCOS 地上観測網",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:EUCOS_surface_stations&outputFormat=application/json&count=1000&sortBy=FI_WMO_IDENT&startIndex=0",
  "en", "[\"europe\",\"stations\",\"eucos\"]", 86400,
  "European composite observing system surface stations.");

VGEO(geo_dwd_euro24_poi, "geo-dwd-euro24-poi", "DWD — European city forecast points", "ドイツ気象局 — 欧州都市予報地点",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:euro24_poi&outputFormat=application/json&count=1000&startIndex=0",
  "en", "[\"europe\",\"forecast\",\"cities\"]", 10800,
  "24-hour forecast values at selected European points.");

VGEO(geo_dwd_pollenflug, "geo-dwd-pollenflug", "DWD — pollen forecast areas", "ドイツ気象局 — 花粉飛散予報域",
  "environment", "airquality",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:Pollenflug&outputFormat=application/json&count=200",
  "en", "[\"pollen\",\"germany\",\"health\"]", 21600,
  "German pollen load forecast by region polygon.");

VGEO(geo_dwd_rbsn_ff, "geo-dwd-rbsn-ff", "DWD — WMO RBSN global wind", "ドイツ気象局 — WMO RBSN 全球風",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:RBSN_FF&outputFormat=application/json&count=1000&startIndex=0",
  "en", "[\"global\",\"synop\",\"rbsn\",\"wind\"]", 3600,
  "Global RBSN wind speed/direction reports by station.");

VGEO(geo_dwd_rbsn_rh, "geo-dwd-rbsn-rh", "DWD — WMO RBSN global humidity", "ドイツ気象局 — WMO RBSN 全球湿度",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:RBSN_RH&outputFormat=application/json&count=1000&startIndex=0",
  "en", "[\"global\",\"synop\",\"rbsn\",\"humidity\"]", 3600,
  "Global RBSN relative humidity reports by station.");

VGEO(geo_dwd_rbsn_rr, "geo-dwd-rbsn-rr", "DWD — WMO RBSN global precipitation", "ドイツ気象局 — WMO RBSN 全球降水",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:RBSN_RR&outputFormat=application/json&count=1000&startIndex=0",
  "en", "[\"global\",\"synop\",\"rbsn\",\"precipitation\"]", 3600,
  "Global RBSN precipitation reports by station.");

VGEO(geo_dwd_rbsn_t2m, "geo-dwd-rbsn-t2m", "DWD — WMO RBSN global 2 m temperature", "ドイツ気象局 — WMO RBSN 全球気温",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:RBSN_T2m&outputFormat=application/json&count=1000&startIndex=0",
  "en", "[\"global\",\"synop\",\"rbsn\",\"temperature\"]", 3600,
  "Global WMO Regional Basic Synoptic Network temperature observations with station coordinates.");

VGEO(geo_dwd_uv_stationen, "geo-dwd-uv-stationen", "DWD — UV index stations", "ドイツ気象局 — UV指数観測地点",
  "environment", "weather",
  "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0&request=GetFeature&typeName=dwd:Uv_Stationen&outputFormat=application/json&count=500&sortBy=STATIONS_ID&startIndex=0",
  "en", "[\"uv\",\"germany\",\"health\"]", 21600,
  "UV index measurement sites and current values.");

VGEO(geo_eccc_aqhi_forecasts, "geo-eccc-aqhi-forecasts", "Environment Canada — AQHI forecasts", "カナダ環境省 — 大気質健康指数 予報",
  "environment", "airquality",
  "https://api.weather.gc.ca/collections/aqhi-forecasts-realtime/items?f=json&limit=500",
  "en", "[\"canada\",\"aqhi\",\"forecast\"]", 10800,
  "Canadian AQHI forecast values by community.");

/* 2026-11-07: Unsorted, this collection answers neither order (2026-11-06T11, then 10, then 08 at the head of
 * 7,686), measured 2026-11-07. Newest first, id as the tiebreak, inside a 7-hour window (6 h system
 * cadence plus slack): 790 records, read COMPLETE in two pages (500 + 290, overlap 0). */
VGEO(geo_eccc_aqhi_obs, "geo-eccc-aqhi-obs", "Environment Canada — AQHI observations", "カナダ環境省 — 大気質健康指数 観測",
  "environment", "airquality",
  "https://api.weather.gc.ca/collections/aqhi-observations-realtime/items?f=json&limit=500&sortby=-observation_datetime,id&datetime={ago:25200}/..",
  "en", "[\"canada\",\"aqhi\",\"airquality\"]", 3600,
  "Canadian Air Quality Health Index observations by community.");

VGEO(geo_eccc_aqhi_stations, "geo-eccc-aqhi-stations", "Environment Canada — AQHI stations", "カナダ環境省 — AQHI観測地点",
  "environment", "airquality",
  "https://api.weather.gc.ca/collections/aqhi-stations/items?f=json&limit=500",
  "en", "[\"canada\",\"aqhi\",\"stations\"]", 86400,
  "AQHI reporting community locations.");

VGEO(geo_eccc_citypage_small, "geo-eccc-citypage-small", "Environment Canada — city page weather", "カナダ環境省 — 都市別実況・予報",
  "environment", "weather",
  "https://api.weather.gc.ca/collections/citypageweather-realtime/items?f=json&limit=50",
  "en", "[\"canada\",\"forecast\",\"cities\"]", 3600,
  "Current conditions and forecast per Canadian city location.");

/* 2026-11-07: Unsorted, this collection answers 1897-04-11 first of 184,195,778 (measured 2026-11-07), so 20
 * pages were the 4,000 oldest days of one station. Newest first, ID as the tiebreak (total unchanged,
 * page 1 vs next overlap 0 of 200). No date window: publication lags, so a window anchored on today
 * could read empty; the newest 4,000 a run are disclosed against the whole total. */
VGEO(geo_eccc_climate_daily, "geo-eccc-climate-daily", "Environment Canada — daily climate observations", "カナダ環境省 — 日別気候観測",
  "environment", "weather",
  "https://api.weather.gc.ca/collections/climate-daily/items?f=json&limit=200&sortby=-LOCAL_DATE,ID",
  "en", "[\"canada\",\"climate\",\"daily\"]", 86400,
  "Daily temperature and precipitation by climate station.");

/* 2026-11-07: Unsorted, this collection answers 1972-06-29 first of 278,176,859 (measured 2026-11-07). Newest
 * first, STN_ID as the tiebreak: without one page 1 vs the next link overlapped 25 of 200 (ties on
 * the hour reshuffle); with it 0, total unchanged. `,ID` is an HTTP 500 here. No date window: the
 * newest record was ~12 h behind the clock, so a window anchored on now could read empty. */
VGEO(geo_eccc_climate_hourly, "geo-eccc-climate-hourly", "Environment Canada — hourly climate observations", "カナダ環境省 — 毎時気候観測",
  "environment", "weather",
  "https://api.weather.gc.ca/collections/climate-hourly/items?f=json&limit=200&sortby=-UTC_DATE,STN_ID",
  "en", "[\"canada\",\"climate\",\"hourly\"]", 3600,
  "Hourly climate observations by station.");

VGEO(geo_eccc_climate_stations, "geo-eccc-climate-stations", "Environment Canada — climate stations", "カナダ環境省 — 気候観測所",
  "environment", "weather",
  "https://api.weather.gc.ca/collections/climate-stations/items?f=json&limit=500",
  "en", "[\"canada\",\"climate\",\"stations\"]", 86400,
  "Canadian climate station registry with coordinates and periods of record.");

VJSON(geo_eccc_collections, "geo-eccc-collections", "Environment Canada GeoMet — collection catalogue", "カナダGeoMet — コレクション目録",
  "environment", "earthobs",
  "https://api.weather.gc.ca/collections?f=json",
  "collections",
  "en", "[\"canada\",\"ogcapi\",\"catalog\"]", 86400,
  "Catalogue of all ECCC OGC API Features collections.");

VGEO(geo_eccc_forecast_zones, "geo-eccc-forecast-zones", "Environment Canada — public forecast zones", "カナダ環境省 — 公共予報区",
  "environment", "weather",
  "https://api.weather.gc.ca/collections/public-standard-forecast-zones/items?f=json&limit=300",
  "en", "[\"canada\",\"zones\",\"reference\"]", 86400,
  "Canadian public forecast zone polygons.");

/* 2026-11-07: Unsorted, this collection answers 2010-04-17 first of 69,158,003 (measured 2026-11-07). Newest
 * first, IDENTIFIER as the tiebreak (overlap page 1 vs next 3 of 300 without it, 0 with it, total
 * unchanged). No window: the newest DATE was 2026-06-30, four months behind, and only 358 records
 * fall in the last 200 days, so a window anchored on today would read almost nothing. */
VGEO(geo_eccc_hydro_daily, "geo-eccc-hydro-daily", "Environment Canada — daily mean discharge", "カナダ環境省 — 日平均流量",
  "environment", "flood",
  "https://api.weather.gc.ca/collections/hydrometric-daily-mean/items?f=json&limit=300&sortby=-DATE,IDENTIFIER",
  "en", "[\"canada\",\"hydrology\",\"daily\"]", 86400,
  "Daily mean water level and discharge by Canadian station.");

VGEO(geo_eccc_hydro_stations, "geo-eccc-hydro-stations", "Environment Canada — hydrometric stations", "カナダ環境省 — 水文観測所",
  "environment", "flood",
  "https://api.weather.gc.ca/collections/hydrometric-stations/items?f=json&limit=500",
  "en", "[\"canada\",\"hydrology\",\"stations\"]", 86400,
  "Canadian hydrometric station registry.");

VGEO(geo_eccc_marine_zones, "geo-eccc-marine-zones", "Environment Canada — marine forecast zones", "カナダ環境省 — 海上予報区",
  "environment", "ocean",
  "https://api.weather.gc.ca/collections/marine-standard-forecast-zones/items?f=json&limit=300",
  "en", "[\"canada\",\"marine\",\"zones\"]", 86400,
  "Marine forecast zone polygons for Canadian waters.");

VGEO(geo_eccc_marineweather, "geo-eccc-marineweather", "Environment Canada — marine weather", "カナダ環境省 — 海上気象",
  "environment", "ocean",
  "https://api.weather.gc.ca/collections/marineweather-realtime/items?f=json&limit=300",
  "en", "[\"canada\",\"marine\",\"forecast\"]", 3600,
  "Marine weather bulletins keyed to marine forecast zones.");

VGEO(geo_eccc_swob_marine, "geo-eccc-swob-marine", "Environment Canada — marine SWOB stations", "カナダ環境省 — 海上SWOB観測所",
  "environment", "ocean",
  "https://api.weather.gc.ca/collections/swob-marine-stations/items?f=json&limit=500",
  "en", "[\"canada\",\"marine\",\"stations\"]", 86400,
  "Canadian marine surface observation platforms.");

/* 2026-11-07: Unsorted, this collection answers OLDEST first (2026-10-10T06:05 at the head of 13,918,334),
 * measured 2026-11-07. Newest first now, in a 7-hour window (6 h system cadence plus slack):
 * numberMatched 146,232, the newest 10,000 read and the rest disclosed. The SWOB key keeps its
 * '-value' suffix (plain -date_tm is 400). NO tiebreak exists here: adding any second key (id,
 * msc_id-value, stn_id-value) answers numberMatched 0, a sort read as a filter, so it is not used;
 * ties on the minute reshuffle between requests and page 1 vs the next link overlap 25-42 of 500,
 * a skip inside a read that already discloses most of its window as unread. */
VGEO(geo_eccc_swob_realtime, "geo-eccc-swob-realtime", "Environment Canada — surface observations (SWOB)", "カナダ環境省 — 地上実況(SWOB)",
  "environment", "weather",
  "https://api.weather.gc.ca/collections/swob-realtime/items?f=json&limit=500&sortby=-date_tm-value&datetime={ago:25200}/..",
  "en", "[\"canada\",\"observations\",\"realtime\"]", 900,
  "Real-time Canadian surface weather observations with station coordinates.");

VGEO(geo_eccc_swob_stations, "geo-eccc-swob-stations", "Environment Canada — SWOB station registry", "カナダ環境省 — SWOB観測所一覧",
  "environment", "weather",
  "https://api.weather.gc.ca/collections/swob-stations/items?f=json&limit=500",
  "en", "[\"canada\",\"stations\"]", 86400,
  "Canadian surface observation station metadata.");

VJSON(geo_erddap_aoml_gdp, "geo-erddap-aoml-gdp", "ERDDAP NOAA AOML GDP — drifter catalogue", "ERDDAP NOAA AOML — 漂流ブイ目録",
  "environment", "ocean",
  "https://erddap.aoml.noaa.gov/gdp/erddap/tabledap/allDatasets.json?datasetID%2Ctitle%2Cinstitution",
  "table.rows",
  "en", "[\"erddap\",\"drifter\",\"aoml\"]", 86400,
  "Global Drifter Program dataset catalogue.");

VJSON(geo_erddap_argo_ifremer, "geo-erddap-argo-ifremer", "ERDDAP Ifremer — Argo float profiles", "ERDDAP Ifremer — Argoフロート",
  "environment", "ocean",
  "https://erddap.ifremer.fr/erddap/tabledap/ArgoFloats.json?platform_number%2Clatitude%2Clongitude%2Ctime&time%3E=now-2days",
  "table.rows",
  "en", "[\"argo\",\"float\",\"ocean\",\"profiles\"]", 21600,
  "Recent Argo float positions and profile metadata from the Coriolis centre.");

VJSON(geo_erddap_coastwatch_alldatasets, "geo-erddap-coastwatch-alldatasets", "ERDDAP NOAA CoastWatch — dataset catalogue", "ERDDAP NOAA CoastWatch — データ目録",
  "environment", "ocean",
  "https://coastwatch.pfeg.noaa.gov/erddap/tabledap/allDatasets.json?datasetID%2Ctitle%2Cinstitution",
  "table.rows",
  "en", "[\"erddap\",\"coastwatch\",\"catalog\"]", 86400,
  "NOAA CoastWatch ERDDAP catalogue of satellite and in-situ ocean datasets.");

VJSON(geo_erddap_emodnet, "geo-erddap-emodnet", "ERDDAP EMODnet — dataset catalogue", "ERDDAP EMODnet — データ目録",
  "environment", "ocean",
  "https://erddap.emodnet.eu/erddap/tabledap/allDatasets.json?datasetID%2Ctitle%2Cinstitution",
  "table.rows",
  "en", "[\"erddap\",\"emodnet\",\"catalog\"]", 86400,
  "EMODnet central ERDDAP catalogue.");

VJSON(geo_erddap_emodnet_physics, "geo-erddap-emodnet-physics", "ERDDAP EMODnet Physics — dataset catalogue", "ERDDAP EMODnet Physics — データ目録",
  "environment", "ocean",
  "https://erddap.emodnet-physics.eu/erddap/tabledap/allDatasets.json?datasetID%2Ctitle",
  "table.rows",
  "en", "[\"erddap\",\"emodnet\",\"europe\",\"catalog\"]", 86400,
  "European marine physics dataset catalogue.");

VJSON(geo_erddap_gliders, "geo-erddap-gliders", "ERDDAP IOOS Glider DAC — dataset catalogue", "ERDDAP IOOS グライダー — データ目録",
  "environment", "ocean",
  "https://gliders.ioos.us/erddap/tabledap/allDatasets.json?datasetID%2Ctitle%2CminLongitude%2CminLatitude",
  "table.rows",
  "en", "[\"erddap\",\"glider\",\"catalog\"]", 86400,
  "Catalogue of underwater glider deployments with spatial bounds.");

VJSON(geo_erddap_ioos_sensors, "geo-erddap-ioos-sensors", "ERDDAP IOOS Sensors — dataset catalogue", "ERDDAP IOOS センサー — データ目録",
  "environment", "ocean",
  "https://erddap.sensors.ioos.us/erddap/tabledap/allDatasets.json?datasetID%2Ctitle%2Cinstitution%2CminLongitude%2CminLatitude",
  "table.rows",
  "en", "[\"erddap\",\"ioos\",\"catalog\"]", 86400,
  "Catalogue of tens of thousands of US coastal sensor datasets with bounding boxes.");

/* geo-erddap-ndbc-met: the cwwcNDBCMet dataset renamed its variables to
 * upper case (WTMP, WSPD — see /erddap/info/cwwcNDBCMet/index.json). The
 * lower-case names answered HTTP 400 "Unrecognized variable=wtmp" and the
 * row emitted nothing on every run. Live-verified 2026-09-06: the upper-case
 * query returns 3,106 rows. */
VJSON(geo_erddap_ndbc_met, "geo-erddap-ndbc-met", "ERDDAP — NDBC buoy meteorology, last 2 hours", "ERDDAP — NDBCブイ気象(直近2時間)",
  "environment", "ocean",
  "https://coastwatch.pfeg.noaa.gov/erddap/tabledap/cwwcNDBCMet.json?station%2Clatitude%2Clongitude%2Ctime%2CWTMP%2CWSPD&time%3E=now-2hours",
  "table.rows",
  "en", "[\"buoy\",\"ndbc\",\"ocean\",\"realtime\"]", 1800,
  "Live NDBC buoy sea temperature and wind with latitude/longitude columns.");

VJSON(geo_erddap_osmc_alldatasets, "geo-erddap-osmc-alldatasets", "ERDDAP NOAA OSMC — dataset catalogue", "ERDDAP NOAA OSMC — データ目録",
  "environment", "ocean",
  "https://osmc.noaa.gov/erddap/tabledap/allDatasets.json?datasetID%2Ctitle%2Cinstitution%2CminLongitude%2CminLatitude",
  "table.rows",
  "en", "[\"erddap\",\"osmc\",\"global\",\"catalog\"]", 86400,
  "Global ocean observing system monitoring centre datasets (drifters, Argo, TAO).");

VJSON(geo_gios_v1_stations, "geo-gios-v1-stations", "GIOŚ Poland — air quality stations", "ポーランドGIOŚ — 大気質観測局",
  "environment", "airquality",
  "https://api.gios.gov.pl/pjp-api/v1/rest/station/findAll?size=500",
  "lista stacji pomiarowych",
  "en", "[\"poland\",\"airquality\",\"stations\"]", 86400,
  "Polish national air quality network with WGS84 coordinates per station.");

VJSON(geo_hko_9day, "geo-hko-9day", "Hong Kong Observatory — 9-day forecast", "香港天文台 — 9日間予報",
  "environment", "weather",
  "https://data.weather.gov.hk/weatherAPI/opendata/weather.php?dataType=fnd&lang=en",
  "weatherforecast",
  "en", "[\"hongkong\",\"forecast\"]", 10800,
  "Nine-day Hong Kong forecast including tropical cyclone context.");

VJSON(geo_hko_current, "geo-hko-current", "Hong Kong Observatory — current weather report", "香港天文台 — 現在の気象実況",
  "environment", "weather",
  "https://data.weather.gov.hk/weatherAPI/opendata/weather.php?dataType=rhrread&lang=en",
  "temperature.data",
  "en", "[\"hongkong\",\"observations\"]", 1800,
  "Hong Kong district temperature, rainfall and humidity readings.");

/* 2026-11-07: year was frozen at 2026; the predictions are published a year ahead (year=2027 answers 365
 * daily rows, measured 2026-11-07), so {date:%Y} reads the current year's table every year. */
VJSON(geo_hko_tides, "geo-hko-tides", "Hong Kong Observatory — tidal predictions", "香港天文台 — 潮汐予測",
  "environment", "ocean",
  "https://data.weather.gov.hk/weatherAPI/opendata/opendata.php?dataType=HHOT&lang=en&rformat=json&station=CLK&year={date:%Y}",
  "data",
  "en", "[\"hongkong\",\"tide\",\"sealevel\"]", 86400,
  "Hourly tidal height predictions for a Hong Kong station.");

VJSON(geo_hubeau_hydro_sites, "geo-hubeau-hydro-sites", "Hub'Eau France — hydrometric sites", "Hub'Eau フランス — 水文サイト",
  "environment", "flood",
  "https://hubeau.eaufrance.fr/api/v2/hydrometrie/referentiel/sites?size=500&format=json",
  "data",
  "en", "[\"france\",\"hydrology\",\"sites\"]", 86400,
  "French hydrometric measurement sites (site-level aggregation of stations).");

/* id_keys "code_station", MEASURED 2026-11-14 (tools/audit_distinctness.py, the TINY pass):
   Hub'Eau's own station code, 1,500 of 1,500 over three pages; the fallback hash(title, link, date) was 1,236. */
VJSON_IDKEYS(geo_hubeau_hydro_stations, "geo-hubeau-hydro-stations", "Hub'Eau France — hydrometric stations", "Hub'Eau フランス — 水文観測所",
  "environment", "flood",
  "https://hubeau.eaufrance.fr/api/v2/hydrometrie/referentiel/stations?size=500&format=json",
  "data",
  "en", "[\"france\",\"hydrology\",\"stations\"]", 86400,
  "French hydrometric station registry with coordinates.",
  "code_station");

VJSON(geo_hubeau_hydrobio, "geo-hubeau-hydrobio", "Hub'Eau France — fish population surveys", "Hub'Eau フランス — 魚類調査",
  "environment", "biodiversity",
  "https://hubeau.eaufrance.fr/api/v1/etat_piscicole/observations?size=200",
  "data",
  "en", "[\"france\",\"ecology\",\"fish\"]", 86400,
  "French river fish survey observations with coordinates.");

VJSON(geo_hubeau_piezo, "geo-hubeau-piezo", "Hub'Eau France — real-time groundwater levels", "Hub'Eau フランス — 地下水位リアルタイム",
  "environment", "flood",
  "https://hubeau.eaufrance.fr/api/v1/niveaux_nappes/chroniques_tr?size=200",
  "data",
  "en", "[\"france\",\"groundwater\",\"realtime\"]", 21600,
  "French piezometer readings; groundwater is an under-covered hazard signal.");

VJSON(geo_hubeau_piezo_stations, "geo-hubeau-piezo-stations", "Hub'Eau France — piezometer stations", "Hub'Eau フランス — 地下水観測所",
  "environment", "flood",
  "https://hubeau.eaufrance.fr/api/v1/niveaux_nappes/stations?size=500&format=json",
  "data",
  "en", "[\"france\",\"groundwater\",\"stations\"]", 86400,
  "French groundwater monitoring well registry.");

VJSON(geo_hubeau_prelevements, "geo-hubeau-prelevements", "Hub'Eau France — water abstraction points", "Hub'Eau フランス — 取水地点",
  "environment", "flood",
  "https://hubeau.eaufrance.fr/api/v1/prelevements/referentiel/points_prelevement?size=200",
  "data",
  "en", "[\"france\",\"abstraction\",\"water\"]", 86400,
  "French registered water abstraction points; this view returns attributes only.");
