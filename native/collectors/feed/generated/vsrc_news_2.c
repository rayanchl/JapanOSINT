/* Verified-live news sources (60), part 2.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "world_geotag.inc"  /* eco-sg-cna is an OSIRIS wire row: geotagged */

VRSS(eco_ke_kbc, "eco-ke-kbc", "Kenya Broadcasting Corporation", "ケニア放送公社",
  "news", "wire",
  "https://www.kbc.co.ke/feed/",
  "en", "[\"kenya\",\"state-media\",\"east-africa\"]", 3600,
  "Kenya's public broadcaster, the official state news channel.");

VRSS(eco_ke_standard, "eco-ke-standard", "The Standard Kenya", "ザ・スタンダード ケニア",
  "news", "wire",
  "https://www.standardmedia.co.ke/rss/headlines.php",
  "en", "[\"kenya\",\"east-africa\",\"economy\"]", 1800,
  "Kenyan national daily headlines.");

VRSS(eco_kg_24kg, "eco-kg-24kg", "24.kg Kyrgyzstan", "24.kg キルギス",
  "news", "wire",
  "https://24.kg/rss/",
  "ru", "[\"kyrgyzstan\",\"central-asia\",\"wire\"]", 1800,
  "Kyrgyz national news agency covering politics, economy and regional security.");

VRSS(eco_kg_akipress, "eco-kg-akipress", "AKIpress Kyrgyzstan", "AKIpress キルギス",
  "news", "wire",
  "https://akipress.com/rss/news.rss",
  "en", "[\"kyrgyzstan\",\"central-asia\",\"wire\"]", 1800,
  "Kyrgyz independent news agency with Central Asia regional coverage.");

VRSS(eco_kg_kloop, "eco-kg-kloop", "Kloop Kyrgyzstan", "Kloop キルギス",
  "news", "wire",
  "https://kloop.kg/feed/",
  "ru", "[\"kyrgyzstan\",\"investigative\",\"central-asia\"]", 3600,
  "Kyrgyz investigative outlet covering corruption and public finance.");

VRSS(eco_kp_nknews, "eco-kp-nknews", "NK News", "NKニュース",
  "news", "wire",
  "https://www.nknews.org/feed/",
  "en", "[\"northkorea\",\"sanctions\",\"trade\",\"economy\"]", 1800,
  "Specialist North Korea reporting including sanctions evasion and cross-border trade.");

VRSS(eco_kz_kursiv, "eco-kz-kursiv", "Kursiv Kazakhstan business", "クルシフ カザフスタン経済",
  "news", "wire",
  "https://kz.kursiv.media/feed/",
  "ru", "[\"kazakhstan\",\"business\",\"economy\",\"central-asia\"]", 1800,
  "Kazakh business daily covering banking, oil and macroeconomic policy.");

VRSS(eco_kz_orda, "eco-kz-orda", "Orda.kz Kazakhstan", "Orda.kz カザフスタン",
  "news", "wire",
  "https://orda.kz/feed/",
  "ru", "[\"kazakhstan\",\"investigative\",\"central-asia\"]", 3600,
  "Kazakh independent outlet covering politics and corporate affairs.");

VRSS(eco_la_laotiantimes, "eco-la-laotiantimes", "Laotian Times", "ラオシャン・タイムズ",
  "news", "wire",
  "https://laotiantimes.com/feed/",
  "en", "[\"laos\",\"asean\",\"mekong\",\"debt\"]", 3600,
  "Laos English-language outlet, rare coverage of a very thinly reported economy.");

VRSS(eco_lk_adaderana, "eco-lk-adaderana", "Ada Derana Sri Lanka", "アダ・デラナ スリランカ",
  "news", "wire",
  "https://www.adaderana.lk/rss.php",
  "en", "[\"srilanka\",\"economy\",\"imf\",\"south-asia\"]", 1800,
  "Sri Lankan news service covering economic recovery and politics.");

VRSS(eco_lk_dailymirror, "eco-lk-dailymirror", "Daily Mirror Sri Lanka business", "デイリー・ミラー スリランカ経済",
  "news", "wire",
  "https://www.dailymirror.lk/rss/business/108",
  "en", "[\"srilanka\",\"business\",\"economy\",\"debt\"]", 1800,
  "Sri Lankan business desk covering debt restructuring and trade.");

VRSS(eco_lt_delfi, "eco-lt-delfi", "Delfi Lithuania", "デルフィ リトアニア",
  "news", "wire",
  "https://www.delfi.lt/rss/feeds/daily.xml",
  "lt", "[\"lithuania\",\"baltics\",\"economy\"]", 1800,
  "Lithuania's largest news portal.");

VRSS(eco_lv_lsm, "eco-lv-lsm", "LSM Latvia English", "LSM ラトビア英語版",
  "news", "wire",
  "https://eng.lsm.lv/rss/",
  "en", "[\"latvia\",\"baltics\",\"eu\",\"economy\"]", 1800,
  "Latvian public broadcaster's English service.");

VRSS(eco_me_alaraby, "eco-me-alaraby", "The New Arab English", "ザ・ニュー・アラブ 英語版",
  "news", "wire",
  "https://english.alaraby.co.uk/rss",
  "en", "[\"middle-east\",\"arab\",\"politics\",\"economy\"]", 1800,
  "Pan-Arab English outlet covering the Levant and Gulf.");

VRSS(eco_ml_maliactu, "eco-ml-maliactu", "Mali Actu", "マリ・アクチュ",
  "news", "wire",
  "https://maliactu.net/feed/",
  "fr", "[\"mali\",\"sahel\",\"security\",\"west-africa\"]", 3600,
  "Malian news aggregation covering security and the gold sector.");

VRSS(eco_mw_nyasatimes, "eco-mw-nyasatimes", "Nyasa Times Malawi", "ニャサ・タイムズ マラウイ",
  "news", "wire",
  "https://www.nyasatimes.com/feed/",
  "en", "[\"malawi\",\"southern-africa\",\"economy\"]", 3600,
  "Malawian independent news covering forex shortages and agriculture.");

VRSS(eco_mx_eleconomista, "eco-mx-eleconomista", "El Economista Mexico", "エル・エコノミスタ メキシコ",
  "news", "wire",
  "https://www.eleconomista.com.mx/rss/ultimas-noticias",
  "es", "[\"mexico\",\"economy\",\"nearshoring\",\"latam\"]", 1800,
  "Mexican business daily covering nearshoring, remittances and energy policy.");

VRSS(eco_mx_jornada_economia, "eco-mx-jornada-economia", "La Jornada Mexico economy", "ラ・ホルナダ メキシコ経済",
  "news", "wire",
  "https://www.jornada.com.mx/rss/economia.xml",
  "es", "[\"mexico\",\"economy\",\"labour\",\"latam\"]", 1800,
  "Mexican daily economy desk with a labour focus.");

VRSS(eco_my_fmt, "eco-my-fmt", "Free Malaysia Today", "フリー・マレーシア・トゥデイ",
  "news", "wire",
  "https://www.freemalaysiatoday.com/feed/",
  "en", "[\"malaysia\",\"asean\",\"politics\",\"economy\"]", 1800,
  "Malaysian independent news covering policy and business.");

VRSS(eco_my_malaymail, "eco-my-malaymail", "Malay Mail", "マレー・メール",
  "news", "wire",
  "https://www.malaymail.com/feed/rss",
  "en", "[\"malaysia\",\"asean\",\"politics\",\"economy\"]", 1800,
  "Malaysian daily covering politics, economy and regional trade.");

VRSS(eco_mz_clubofmozambique, "eco-mz-clubofmozambique", "Club of Mozambique", "クラブ・オブ・モザンビーク",
  "news", "wire",
  "https://clubofmozambique.com/feed/",
  "en", "[\"mozambique\",\"lng\",\"cabo-delgado\",\"southern-africa\"]", 3600,
  "Mozambique English-language news covering LNG projects and the Cabo Delgado insurgency.");

VRSS(eco_na_namibian, "eco-na-namibian", "The Namibian", "ザ・ナミビアン",
  "news", "wire",
  "https://www.namibian.com.na/feed/",
  "en", "[\"namibia\",\"mining\",\"uranium\",\"southern-africa\"]", 3600,
  "Namibia's leading daily covering uranium, green hydrogen and offshore oil.");

VRSS(eco_ng_businessday, "eco-ng-businessday", "BusinessDay Nigeria", "ビジネスデイ ナイジェリア",
  "news", "wire",
  "https://businessday.ng/feed/",
  "en", "[\"nigeria\",\"business\",\"economy\",\"banking\"]", 1800,
  "Nigerian business daily covering FX policy, banking and energy.");

VRSS(eco_ng_nairametrics, "eco-ng-nairametrics", "Nairametrics Nigeria", "ナイラメトリクス ナイジェリア",
  "news", "wire",
  "https://nairametrics.com/feed/",
  "en", "[\"nigeria\",\"economy\",\"markets\",\"data\"]", 1800,
  "Nigerian financial and economic data journalism.");

VRSS(eco_ng_vanguard, "eco-ng-vanguard", "Vanguard Nigeria", "ヴァンガード ナイジェリア",
  "news", "wire",
  "https://www.vanguardngr.com/feed/",
  "en", "[\"nigeria\",\"west-africa\",\"oil\",\"economy\"]", 1800,
  "Nigerian national daily covering oil, fuel subsidy and security.");

VRSS(eco_np_onlinekhabar, "eco-np-onlinekhabar", "Onlinekhabar Nepal", "オンラインカバル ネパール",
  "news", "wire",
  "https://english.onlinekhabar.com/feed",
  "en", "[\"nepal\",\"south-asia\",\"hydropower\",\"economy\"]", 3600,
  "Nepali news outlet covering hydropower, remittances and politics.");

VRSS(eco_pa_prensa, "eco-pa-prensa", "La Prensa Panama", "ラ・プレンサ パナマ",
  "news", "wire",
  "https://www.prensa.com/arc/outboundfeeds/rss/?outputType=xml",
  "es", "[\"panama\",\"canal\",\"logistics\",\"latam\"]", 1800,
  "Panamanian daily, closest local source on canal operations and transit economics.");

VRSS(eco_pac_cookislands, "eco-pac-cookislands", "Cook Islands News", "クック諸島ニュース",
  "news", "wire",
  "https://cookislandsnews.com/feed/",
  "en", "[\"cook-islands\",\"pacific\",\"seabed-mining\"]", 3600,
  "Cook Islands national paper, notable for deep-sea mining policy coverage.");

VRSS(eco_pac_fbcnews, "eco-pac-fbcnews", "FBC News Fiji", "FBCニュース フィジー",
  "news", "wire",
  "https://www.fbcnews.com.fj/feed/",
  "en", "[\"fiji\",\"pacific\",\"islands\"]", 3600,
  "Fiji Broadcasting Corporation news, national coverage from a Pacific hub.");

VRSS(eco_pac_matangitonga, "eco-pac-matangitonga", "Matangi Tonga", "マタンギ・トンガ",
  "news", "wire",
  "https://matangitonga.to/rss.xml",
  "en", "[\"tonga\",\"pacific\",\"islands\"]", 3600,
  "Tongan independent news outlet.");

VRSS(eco_pac_pacificislandtimes, "eco-pac-pacificislandtimes", "Pacific Island Times", "パシフィック・アイランド・タイムズ",
  "news", "wire",
  "https://www.pacificislandtimes.com/blog-feed.xml",
  "en", "[\"guam\",\"micronesia\",\"pacific\",\"defence\"]", 3600,
  "Guam and Micronesia regional reporting including US basing and shipping.");

VRSS(eco_pe_elcomercio, "eco-pe-elcomercio", "El Comercio Peru", "エル・コメルシオ ペルー",
  "news", "wire",
  "https://elcomercio.pe/arc/outboundfeeds/rss/?outputType=xml",
  "es", "[\"peru\",\"mining\",\"latam\",\"economy\"]", 1800,
  "Peruvian daily of record, key for copper mining disruption.");

VRSS(eco_pe_gestion, "eco-pe-gestion", "Gestion Peru business", "ヘスティオン ペルー経済",
  "news", "wire",
  "https://gestion.pe/arc/outboundfeeds/rss/?outputType=xml",
  "es", "[\"peru\",\"business\",\"mining\",\"economy\"]", 1800,
  "Peruvian business daily.");

VRSS(eco_pg_postcourier, "eco-pg-postcourier", "Post-Courier Papua New Guinea", "ポスト・クーリエ パプアニューギニア",
  "news", "wire",
  "https://www.postcourier.com.pg/feed/",
  "en", "[\"png\",\"pacific\",\"mining\",\"lng\"]", 3600,
  "Papua New Guinea's daily, key for LNG and mining project news.");

VRSS(eco_ph_inquirer_biz, "eco-ph-inquirer-biz", "Philippine Daily Inquirer business", "フィリピン・デイリー・インクワイアラー ビジネス",
  "news", "wire",
  "https://business.inquirer.net/feed",
  "en", "[\"philippines\",\"business\",\"economy\",\"asean\"]", 1800,
  "Philippine business desk covering inflation, remittances and infrastructure.");

VRSS(eco_ph_philstar, "eco-ph-philstar", "Philippine Star headlines", "フィリピン・スター 見出し",
  "news", "wire",
  "https://www.philstar.com/rss/headlines",
  "en", "[\"philippines\",\"asean\",\"politics\",\"economy\"]", 1800,
  "Philippine national daily headlines.");

VRSS(eco_pk_thenews_biz, "eco-pk-thenews-biz", "The News Pakistan business", "ザ・ニュース パキスタン経済",
  "news", "wire",
  "https://www.thenews.com.pk/rss/1/8",
  "en", "[\"pakistan\",\"economy\",\"business\",\"markets\"]", 1800,
  "Pakistani daily business coverage.");

VRSS(eco_pk_tribune_biz, "eco-pk-tribune-biz", "Express Tribune Pakistan business", "エクスプレス・トリビューン パキスタン経済",
  "news", "wire",
  "https://tribune.com.pk/feed/business",
  "en", "[\"pakistan\",\"economy\",\"imf\",\"business\"]", 1800,
  "Pakistani business desk covering IMF programme, energy circular debt and trade.");

VRSS(eco_pl_biznesalert, "eco-pl-biznesalert", "BiznesAlert Poland energy", "ビズネスアラート ポーランド エネルギー",
  "news", "wire",
  "https://biznesalert.pl/feed/",
  "pl", "[\"poland\",\"energy\",\"gas\",\"nuclear\"]", 1800,
  "Polish energy-sector news covering gas supply, nuclear plans and grid.");

VRSS(eco_pl_wnp, "eco-pl-wnp", "WNP Poland industry", "WNP ポーランド産業",
  "news", "wire",
  "https://www.wnp.pl/rss/serwis_rss.xml",
  "pl", "[\"poland\",\"industry\",\"mining\",\"energy\"]", 1800,
  "Polish industrial economy portal covering mining, steel and energy.");

VRSS(eco_py_abc, "eco-py-abc", "ABC Color Paraguay", "ABCカラー パラグアイ",
  "news", "wire",
  "https://www.abc.com.py/arc/outboundfeeds/rss/?outputType=xml",
  "es", "[\"paraguay\",\"agriculture\",\"latam\",\"economy\"]", 1800,
  "Paraguayan daily covering soy exports and the Parana waterway.");

VRSS(eco_ro_g4media, "eco-ro-g4media", "G4Media Romania", "G4メディア ルーマニア",
  "news", "wire",
  "https://www.g4media.ro/feed",
  "ro", "[\"romania\",\"politics\",\"investigative\"]", 1800,
  "Romanian independent news site.");

VRSS(eco_ro_hotnews, "eco-ro-hotnews", "HotNews Romania", "ホットニュース ルーマニア",
  "news", "wire",
  "https://www.hotnews.ro/rss",
  "ro", "[\"romania\",\"economy\",\"energy\",\"eu\"]", 1800,
  "Romanian news portal covering Black Sea gas and EU funds.");

VRSS(eco_ro_insider, "eco-ro-insider", "Romania Insider", "ルーマニア・インサイダー",
  "news", "wire",
  "https://www.romania-insider.com/feed",
  "en", "[\"romania\",\"business\",\"english\",\"economy\"]", 1800,
  "English-language Romanian business and economy coverage.");

VRSS(eco_ro_mediafax, "eco-ro-mediafax", "Mediafax Romania", "メディアファクス ルーマニア",
  "news", "wire",
  "https://www.mediafax.ro/rss/",
  "ro", "[\"romania\",\"wire\",\"economy\"]", 1800,
  "Romanian news agency wire.");

VRSS(eco_rs_n1, "eco-rs-n1", "N1 Serbia", "N1 セルビア",
  "news", "wire",
  "https://n1info.rs/feed/",
  "sr", "[\"serbia\",\"balkans\",\"politics\",\"mining\"]", 1800,
  "Serbian broadcaster covering politics, lithium mining and EU relations.");

VRSS(eco_sd_dabanga, "eco-sd-dabanga", "Radio Dabanga Sudan", "ラジオ・ダバンガ スーダン",
  "news", "wire",
  "https://www.dabangasudan.org/en/feed",
  "en", "[\"sudan\",\"conflict\",\"humanitarian\",\"horn-of-africa\"]", 1800,
  "Sudan-focused broadcaster reporting on the war, displacement and food security.");

RSS_GEO(eco_sg_cna, "eco-sg-cna", "Channel NewsAsia", "チャンネル・ニュース・アジア",
  "news", "wire",
  "https://www.channelnewsasia.com/api/v1/rss-outbound-feed?_format=xml",
  "en", "[\"singapore\",\"asean\",\"asia\",\"business\"]", 1800,
  "Singapore public broadcaster's Asia-wide news service.");

VRSS(eco_sg_mothership, "eco-sg-mothership", "Mothership Singapore", "マザーシップ シンガポール",
  "news", "wire",
  "https://mothership.sg/feed/",
  "en", "[\"singapore\",\"asean\",\"society\"]", 3600,
  "Singapore digital outlet covering domestic policy and regional affairs.");

VRSS(eco_si_times, "eco-si-times", "The Slovenia Times", "スロベニア・タイムズ",
  "news", "wire",
  "https://sloveniatimes.com/feed/",
  "en", "[\"slovenia\",\"balkans\",\"eu\",\"economy\"]", 3600,
  "Slovenian English-language news.");

VRSS(eco_sn_senego, "eco-sn-senego", "Senego Senegal", "セネゴ セネガル",
  "news", "wire",
  "https://www.senego.com/feed",
  "fr", "[\"senegal\",\"west-africa\",\"oil\",\"economy\"]", 3600,
  "Senegalese news site covering the new oil and gas production ramp.");

VRSS(eco_tj_asiaplus, "eco-tj-asiaplus", "Asia-Plus Tajikistan", "アジア・プラス タジキスタン",
  "news", "wire",
  "https://asiaplustj.info/en/rss",
  "en", "[\"tajikistan\",\"central-asia\",\"wire\"]", 3600,
  "Tajik independent news agency covering economy, migration and security.");

VRSS(eco_tr_dailysabah_biz, "eco-tr-dailysabah-biz", "Daily Sabah business", "デイリー・サバフ ビジネス",
  "news", "wire",
  "https://www.dailysabah.com/rssFeed/business",
  "en", "[\"turkey\",\"economy\",\"lira\",\"trade\"]", 1800,
  "Turkish English-language business desk covering the lira and trade corridors.");

VRSS(eco_tt_newsday, "eco-tt-newsday", "Trinidad and Tobago Newsday", "ニューズデイ トリニダード・トバゴ",
  "news", "wire",
  "https://newsday.co.tt/feed/",
  "en", "[\"trinidad\",\"caribbean\",\"lng\",\"energy\"]", 3600,
  "Trinidadian daily covering LNG and petrochemical operations.");

VRSS(eco_ua_epravda, "eco-ua-epravda", "Ekonomichna Pravda Ukraine", "エコノミチナ・プラウダ ウクライナ",
  "news", "wire",
  "https://www.epravda.com.ua/rss/",
  "uk", "[\"ukraine\",\"economy\",\"business\",\"energy\"]", 1800,
  "Ukrainian economic daily covering grain exports, energy and reconstruction.");

VRSS(eco_ua_interfax, "eco-ua-interfax", "Interfax-Ukraine economic", "インターファクス・ウクライナ 経済",
  "news", "wire",
  "https://interfax.com.ua/news/economic.rss",
  "uk", "[\"ukraine\",\"economy\",\"wire\",\"business\"]", 1800,
  "Interfax-Ukraine economic wire in Ukrainian.");

VRSS(eco_ua_interfax_en, "eco-ua-interfax-en", "Interfax-Ukraine economic English", "インターファクス・ウクライナ 経済英語版",
  "news", "wire",
  "https://en.interfax.com.ua/news/economic.rss",
  "en", "[\"ukraine\",\"economy\",\"wire\",\"business\"]", 1800,
  "Interfax-Ukraine economic wire in English.");

VRSS(eco_ua_pravda, "eco-ua-pravda", "Ukrainska Pravda", "ウクライナ・プラウダ",
  "news", "wire",
  "https://www.pravda.com.ua/rss/",
  "uk", "[\"ukraine\",\"politics\",\"war\",\"investigative\"]", 1800,
  "Ukraine's leading independent outlet.");

VRSS(eco_ua_ukrinform, "eco-ua-ukrinform", "Ukrinform Ukraine", "ウクルインフォルム ウクライナ",
  "news", "wire",
  "https://www.ukrinform.net/rss/block-lastnews",
  "en", "[\"ukraine\",\"state-wire\",\"war\",\"economy\"]", 1800,
  "Ukraine's national news agency English service.");

VRSS(eco_ua_unian, "eco-ua-unian", "UNIAN Ukraine", "UNIAN ウクライナ",
  "news", "wire",
  "https://rss.unian.net/site/news_eng.rss",
  "en", "[\"ukraine\",\"wire\",\"war\",\"energy\"]", 1800,
  "Ukrainian independent news agency covering the war and energy infrastructure.");
