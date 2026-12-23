/* Verified-live jp_local sources (60), part 2.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

VJSON(eas_jma_overview_020000, "eas-jma-overview-020000", "Japan Meteorological Agency — Forecast narrative, Aomori Prefecture", "気象庁 — 青森県 天気概況",
  "jp_local", "weather",
  "https://www.jma.go.jp/bosai/forecast/data/overview_forecast/020000.json",
  ".",
  "ja", "[\"jpn\",\"weather\",\"forecast\",\"narrative\"]", 7200,
  "Plain-language forecast overview text issued by the Aomori Local Meteorological Office.");

VJSON(eas_jma_risk_times, "eas-jma-risk-times", "Japan Meteorological Agency — Flood/landslide risk mesh timestamps", "気象庁 — 危険度分布 対象時刻",
  "jp_local", "hazard",
  "https://www.jma.go.jp/bosai/jmatile/data/risk/targetTimes.json",
  "",
  "ja", "[\"jpn\",\"hazard\",\"flood\",\"landslide\"]", 900,
  "Valid times of the JMA real-time flood and landslide risk mesh, the index into the live hazard grid.");

VJSON(eas_jma_snow_times, "eas-jma-snow-times", "Japan Meteorological Agency — Snow depth analysis timestamps", "気象庁 — 現在の積雪深 対象時刻",
  "jp_local", "hazard",
  "https://www.jma.go.jp/bosai/jmatile/data/snow/targetTimes.json",
  "",
  "ja", "[\"jpn\",\"hazard\",\"snow\",\"winter\"]", 1800,
  "Valid times of the JMA snow depth and snowfall analysis mesh.");

VRSS(eas_jpnews_asahi, "eas-jpnews-asahi", "The Asahi Shimbun — headlines", "朝日新聞 — ニュース見出し",
  "jp_local", "news",
  "https://www.asahi.com/rss/asahi/newsheadlines.rdf",
  "ja", "[\"jpn\",\"news\",\"media\"]", 3600,
  "Headline feed from one of Japan's largest national dailies.");

VRSS(eas_jpnews_impress, "eas-jpnews-impress", "Impress Watch — technology headlines", "インプレス Watch — テクノロジー",
  "jp_local", "news",
  "https://www.watch.impress.co.jp/data/rss/1.0/ipw/feed.rdf",
  "ja", "[\"jpn\",\"news\",\"media\"]", 3600,
  "Japanese technology trade press headlines.");

VRSS(eas_jpnews_itmedia, "eas-jpnews-itmedia", "ITmedia NEWS — technology headlines", "ITmedia NEWS — テクノロジー",
  "jp_local", "news",
  "https://rss.itmedia.co.jp/rss/2.0/news_bursts.xml",
  "ja", "[\"jpn\",\"news\",\"media\"]", 3600,
  "Japanese technology and IT-incident reporting, useful for cyber and outage tracking.");

VRSS(eas_jpnews_jetro, "eas-jpnews-jetro", "JETRO — international business news", "日本貿易振興機構 (ジェトロ) — ビジネス短信",
  "jp_local", "news",
  "https://www.jetro.go.jp/rss/biznews.xml",
  "ja", "[\"jpn\",\"news\",\"media\"]", 3600,
  "JETRO business briefs on trade, sanctions and overseas market conditions affecting Japanese firms.");

VRSS(eas_jpnews_jiji, "eas-jpnews-jiji", "Jiji Press — top stories", "時事通信 — ニュース",
  "jp_local", "news",
  "https://www.jiji.com/rss/ranking.rdf",
  "ja", "[\"jpn\",\"news\",\"media\"]", 3600,
  "Japanese wire service headlines covering politics, economy and incidents.");

VRSS(eas_jpnews_kyodo, "eas-jpnews-kyodo", "Kyodo News — corporate and wire news", "共同通信社 — ニュース",
  "jp_local", "news",
  "https://www.kyodo.co.jp/feed/",
  "ja", "[\"jpn\",\"news\",\"media\"]", 3600,
  "Kyodo News feed; Kyodo supplies most Japanese regional newspapers.");

VRSS(eas_kyoto_u_news, "eas-kyoto-u-news", "Kyoto University — news", "京都大学 — ニュース",
  "jp_local", "research",
  "https://www.kyoto-u.ac.jp/ja/rss.xml",
  "ja", "[\"jpn\",\"research\",\"university\"]", 21600,
  "Kyoto University research announcements, a common first publication point for Japanese disaster and seismology work.");

VRSS(eas_nhk_news_cat0, "eas-nhk-news-cat0", "NHK News — main headlines", "NHKニュース — 主要ニュース",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat0.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK top national headlines, the fastest official Japanese wire for major incidents.");

VRSS(eas_nhk_news_cat1, "eas-nhk-news-cat1", "NHK News — Society", "NHKニュース — 社会",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat1.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK national broadcaster news headlines for the society desk.");

VRSS(eas_nhk_news_cat2, "eas-nhk-news-cat2", "NHK News — Lifestyle", "NHKニュース — 暮らし",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat2.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK national broadcaster news headlines for the lifestyle desk (暮らし). Measured 2026-12-24: 48 live items.");

VRSS(eas_nhk_news_cat3, "eas-nhk-news-cat3", "NHK News — Science and culture", "NHKニュース — 科学・文化",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat3.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK national broadcaster news headlines for the science and culture desk.");

VRSS(eas_nhk_news_cat4, "eas-nhk-news-cat4", "NHK News — Politics", "NHKニュース — 政治",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat4.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK national broadcaster news headlines for the politics desk.");

VRSS(eas_nhk_news_cat5, "eas-nhk-news-cat5", "NHK News — Business", "NHKニュース — 経済",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat5.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK national broadcaster news headlines for the business desk.");

VRSS(eas_nhk_news_cat6, "eas-nhk-news-cat6", "NHK News — International", "NHKニュース — 国際",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat6.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK national broadcaster news headlines for the international desk.");

VRSS(eas_nhk_news_cat7, "eas-nhk-news-cat7", "NHK News — Sport", "NHKニュース — スポーツ",
  "jp_local", "news",
  "https://www.nhk.or.jp/rss/news/cat7.xml",
  "ja", "[\"jpn\",\"news\",\"broadcaster\"]", 3600,
  "NHK national broadcaster news headlines for the sport desk.");

VRSS(eas_nict_press, "eas-nict-press", "NICT — press releases", "情報通信研究機構 (NICT) — 報道発表",
  "jp_local", "cyber",
  "https://www.nict.go.jp/rss/press.rdf",
  "ja", "[\"jpn\",\"research\",\"telecom\",\"cyber\"]", 10800,
  "Announcements from Japan's National Institute of Information and Communications Technology, including network security and space weather work.");

VRSS(eas_nied_news, "eas-nied-news", "NIED — news and disaster reports", "防災科学技術研究所 (NIED) — お知らせ",
  "jp_local", "hazard",
  "https://www.bosai.go.jp/rss.xml",
  "ja", "[\"jpn\",\"research\",\"disaster\",\"earthquake\"]", 10800,
  "National Research Institute for Earth Science and Disaster Resilience announcements and post-event reports.");

VJSON(eas_sapporo_od_city, "eas-sapporo-od-city", "Sapporo Open Data — City of Sapporo datasets", "DATA-SMART CITY SAPPORO — 札幌市 公開データセット",
  "jp_local", "opendata",
  "https://ckan.pf-sapporo.jp/api/3/action/package_search?fq=organization:org-0100&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"sapporo\",\"catalog\"]", 43200,
  "Datasets published by the City of Sapporo on the DATA-SMART CITY SAPPORO portal.");

VJSON(eas_sapporo_od_recent, "eas-sapporo-od-recent", "Sapporo Open Data — most recently updated datasets", "DATA-SMART CITY SAPPORO — 最近更新されたデータセット",
  "jp_local", "opendata",
  "https://ckan.pf-sapporo.jp/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"sapporo\",\"catalog\"]", 21600,
  "Newest 100 dataset records on the Sapporo city open data platform.");

VJSON(eas_sapporo_od_sbi, "eas-sapporo-od-sbi", "Sapporo Open Data — Sapporo Foundation for Business Innovation datasets", "DATA-SMART CITY SAPPORO — さっぽろ産業振興財団 公開データセット",
  "jp_local", "opendata",
  "https://ckan.pf-sapporo.jp/api/3/action/package_search?fq=organization:org-0200&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"sapporo\",\"economy\"]", 86400,
  "Business and industry datasets published by the Sapporo Foundation for Business Innovation.");

VJSON(eas_tokyo_od_recent, "eas-tokyo-od-recent", "Tokyo Open Data Catalogue — most recently updated datasets", "東京都オープンデータカタログサイト — 最近更新されたデータセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 21600,
  "Newest 100 dataset records across the Tokyo Metropolitan Government, its 23 wards and the Tama cities.");

VJSON(eas_tokyo_od_t000003, "eas-tokyo-od-t000003", "Tokyo Open Data Catalogue — Tokyo Bureau of General Affairs datasets", "東京都オープンデータカタログサイト — 東京都総務局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000003&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Tokyo Bureau of General Affairs on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000008, "eas-tokyo-od-t000008", "Tokyo Open Data Catalogue — Tokyo Bureau of Urban Development datasets", "東京都オープンデータカタログサイト — 東京都都市整備局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000008&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Tokyo Bureau of Urban Development on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000009, "eas-tokyo-od-t000009", "Tokyo Open Data Catalogue — Tokyo Bureau of Environment datasets", "東京都オープンデータカタログサイト — 東京都環境局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000009&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Tokyo Bureau of Environment on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000012, "eas-tokyo-od-t000012", "Tokyo Open Data Catalogue — Tokyo Bureau of Industrial and Labour Affairs datasets", "東京都オープンデータカタログサイト — 東京都産業労働局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000012&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Tokyo Bureau of Industrial and Labour Affairs on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000013, "eas-tokyo-od-t000013", "Tokyo Open Data Catalogue — Tokyo Metropolitan Central Wholesale Market datasets", "東京都オープンデータカタログサイト — 東京都中央卸売市場 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000013&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Tokyo Metropolitan Central Wholesale Market on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000014, "eas-tokyo-od-t000014", "Tokyo Open Data Catalogue — Tokyo Bureau of Construction datasets", "東京都オープンデータカタログサイト — 東京都建設局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000014&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Tokyo Bureau of Construction on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000015, "eas-tokyo-od-t000015", "Tokyo Open Data Catalogue — Tokyo Bureau of Port and Harbor datasets", "東京都オープンデータカタログサイト — 東京都港湾局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000015&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Tokyo Bureau of Port and Harbor on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000017, "eas-tokyo-od-t000017", "Tokyo Open Data Catalogue — Tokyo Fire Department datasets", "東京都オープンデータカタログサイト — 東京消防庁 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000017&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Tokyo Fire Department on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000018, "eas-tokyo-od-t000018", "Tokyo Open Data Catalogue — Tokyo Bureau of Transportation datasets", "東京都オープンデータカタログサイト — 東京都交通局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000018&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Tokyo Bureau of Transportation on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000019, "eas-tokyo-od-t000019", "Tokyo Open Data Catalogue — Tokyo Bureau of Waterworks datasets", "東京都オープンデータカタログサイト — 東京都水道局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000019&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Tokyo Bureau of Waterworks on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000020, "eas-tokyo-od-t000020", "Tokyo Open Data Catalogue — Tokyo Bureau of Sewerage datasets", "東京都オープンデータカタログサイト — 東京都下水道局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000020&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Tokyo Bureau of Sewerage on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000021, "eas-tokyo-od-t000021", "Tokyo Open Data Catalogue — Tokyo Metropolitan Board of Education datasets", "東京都オープンデータカタログサイト — 東京都教育庁 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000021&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Tokyo Metropolitan Board of Education on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000022, "eas-tokyo-od-t000022", "Tokyo Open Data Catalogue — Tokyo Metropolitan Police Department datasets", "東京都オープンデータカタログサイト — 警視庁 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000022&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Tokyo Metropolitan Police Department on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000023, "eas-tokyo-od-t000023", "Tokyo Open Data Catalogue — Tokyo Election Administration Commission datasets", "東京都オープンデータカタログサイト — 東京都選挙管理委員会事務局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000023&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Tokyo Election Administration Commission on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000029, "eas-tokyo-od-t000029", "Tokyo Open Data Catalogue — Tokyo Bureau of Digital Services datasets", "東京都オープンデータカタログサイト — 東京都デジタルサービス局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000029&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Tokyo Bureau of Digital Services on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000054, "eas-tokyo-od-t000054", "Tokyo Open Data Catalogue — Tokyo Bureau of Social Welfare datasets", "東京都オープンデータカタログサイト — 東京都福祉局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000054&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Tokyo Bureau of Social Welfare on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t000055, "eas-tokyo-od-t000055", "Tokyo Open Data Catalogue — Tokyo Bureau of Public Health datasets", "東京都オープンデータカタログサイト — 東京都保健医療局 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t000055&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Tokyo Bureau of Public Health on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131016, "eas-tokyo-od-t131016", "Tokyo Open Data Catalogue — Chiyoda Ward datasets", "東京都オープンデータカタログサイト — 千代田区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131016&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Chiyoda Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131024, "eas-tokyo-od-t131024", "Tokyo Open Data Catalogue — Chuo Ward datasets", "東京都オープンデータカタログサイト — 中央区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131024&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Chuo Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131032, "eas-tokyo-od-t131032", "Tokyo Open Data Catalogue — Minato Ward datasets", "東京都オープンデータカタログサイト — 港区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131032&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Minato Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131041, "eas-tokyo-od-t131041", "Tokyo Open Data Catalogue — Shinjuku Ward datasets", "東京都オープンデータカタログサイト — 新宿区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131041&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Shinjuku Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131059, "eas-tokyo-od-t131059", "Tokyo Open Data Catalogue — Bunkyo Ward datasets", "東京都オープンデータカタログサイト — 文京区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131059&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Bunkyo Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131067, "eas-tokyo-od-t131067", "Tokyo Open Data Catalogue — Taito Ward datasets", "東京都オープンデータカタログサイト — 台東区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131067&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Taito Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131075, "eas-tokyo-od-t131075", "Tokyo Open Data Catalogue — Sumida Ward datasets", "東京都オープンデータカタログサイト — 墨田区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131075&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Sumida Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131083, "eas-tokyo-od-t131083", "Tokyo Open Data Catalogue — Koto Ward datasets", "東京都オープンデータカタログサイト — 江東区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131083&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Koto Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131091, "eas-tokyo-od-t131091", "Tokyo Open Data Catalogue — Shinagawa Ward datasets", "東京都オープンデータカタログサイト — 品川区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131091&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Shinagawa Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131105, "eas-tokyo-od-t131105", "Tokyo Open Data Catalogue — Meguro Ward datasets", "東京都オープンデータカタログサイト — 目黒区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131105&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Meguro Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131113, "eas-tokyo-od-t131113", "Tokyo Open Data Catalogue — Ota Ward datasets", "東京都オープンデータカタログサイト — 大田区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131113&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Ota Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131121, "eas-tokyo-od-t131121", "Tokyo Open Data Catalogue — Setagaya Ward datasets", "東京都オープンデータカタログサイト — 世田谷区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131121&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Setagaya Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131130, "eas-tokyo-od-t131130", "Tokyo Open Data Catalogue — Shibuya Ward datasets", "東京都オープンデータカタログサイト — 渋谷区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131130&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Shibuya Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131148, "eas-tokyo-od-t131148", "Tokyo Open Data Catalogue — Nakano Ward datasets", "東京都オープンデータカタログサイト — 中野区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131148&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Nakano Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131156, "eas-tokyo-od-t131156", "Tokyo Open Data Catalogue — Suginami Ward datasets", "東京都オープンデータカタログサイト — 杉並区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131156&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Suginami Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131164, "eas-tokyo-od-t131164", "Tokyo Open Data Catalogue — Toshima Ward datasets", "東京都オープンデータカタログサイト — 豊島区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131164&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 86400,
  "All datasets published by Toshima Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131181, "eas-tokyo-od-t131181", "Tokyo Open Data Catalogue — Arakawa Ward datasets", "東京都オープンデータカタログサイト — 荒川区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131181&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 57600,
  "All datasets published by Arakawa Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131199, "eas-tokyo-od-t131199", "Tokyo Open Data Catalogue — Itabashi Ward datasets", "東京都オープンデータカタログサイト — 板橋区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131199&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Itabashi Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131202, "eas-tokyo-od-t131202", "Tokyo Open Data Catalogue — Nerima Ward datasets", "東京都オープンデータカタログサイト — 練馬区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131202&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 72000,
  "All datasets published by Nerima Ward on the Tokyo Metropolitan open data catalogue.");

VJSON(eas_tokyo_od_t131229, "eas-tokyo-od-t131229", "Tokyo Open Data Catalogue — Katsushika Ward datasets", "東京都オープンデータカタログサイト — 葛飾区 公開データセット",
  "jp_local", "opendata",
  "https://catalog.data.metro.tokyo.lg.jp/api/3/action/package_search?fq=organization:t131229&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"tokyo\",\"catalog\"]", 43200,
  "All datasets published by Katsushika Ward on the Tokyo Metropolitan open data catalogue.");
