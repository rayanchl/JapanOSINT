/* Batch 73 - Chinese local government homepages, re-probed from a second
 * vantage point.
 *
 * Batch 68 (collectors/pivot/table/hp3b68_asia.c) rejected these hosts after
 * two readings each from a cloud container: "[Errno 104] Connection reset by
 * peer" for most, "Service Unavailable" for Lishi
 * (docs/rejected-sources-batch68.tsv); rss.moa.gov.cn, the agriculture
 * ministry's personnel department, was batch 47's HTTP_000
 * (docs/rejected-sources-batch47.tsv). That container's network was otherwise
 * unrestricted, so the reset was a routing judgement about it, not the hosts.
 * Re-probed 2026-12-06 from the repository owner's own machine (Windows 11,
 * WSL): every row below answered HTTP 200 twice with its own homepage, and its
 * dated article links were counted per CMS URL shape before href_must was set.
 *
 * Shapes, measured on each homepage: Guangdong's TRS sites put articles under
 * /content/post_<n>, Hanweb (Haiyang) under /col/<c>/art/<year>/, the TRS WCM
 * sites (Nanchong, Lishi, the MOA personnel department) under /<yyyymm>/t<date>_,
 * Lixian under /content_<n> and Jinghu under /content/article/<n>.
 *
 * Not here, with the reason: www.wangdu.gov.cn answers but its articles have
 * two URL shapes (/col/<id>/<y>/<m>/<d>/ and article.jsp?id=) and no single
 * substring selects them without also selecting its section index pages;
 * www.furong.gov.cn and www.yuhua.gov.cn answer HTTP 418 (a firewall) from
 * here too. Huidong's homepage links its articles through
 * proxy.huizhou.gov.cn, the city's own link proxy; the links are stored as
 * the page gives them.
 *
 * Per-row readings: docs/verified-sources-batch73.tsv.
 */
#include "lib/hpengine.h"

static const hp_source HP3B73_CNGOV[] = {
  { .id = "JO73_CN_STI_HUIZHOU", .name = "惠州市科学技术局网站 (sti.huizhou.gov.cn) — homepage notices",
    .name_ja = "惠州市科学技术局网站",
    .category = "government", .portal = "https://sti.huizhou.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://sti.huizhou.gov.cn/",
    .base = "https://sti.huizhou.gov.cn",
    .href_must = "/content/post_",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of sti.huizhou.gov.cn, "
      "the site that titles itself '惠州市科学技术局网站'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/content/post_') are the record set." },
  { .id = "JO73_CN_BOLUO", .name = "博罗县人民政府门户网站 (www.boluo.gov.cn) — homepage notices",
    .name_ja = "博罗县人民政府门户网站",
    .category = "government", .portal = "https://www.boluo.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.boluo.gov.cn/",
    .base = "https://www.boluo.gov.cn",
    .href_must = "/content/post_",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.boluo.gov.cn, "
      "the site that titles itself '博罗县人民政府门户网站'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/content/post_') are the record set." },
  { .id = "JO73_CN_BY", .name = "广州市白云区人民政府门户网站 (www.by.gov.cn) — homepage notices",
    .name_ja = "广州市白云区人民政府门户网站",
    .category = "government", .portal = "https://www.by.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.by.gov.cn/",
    .base = "https://www.by.gov.cn",
    .href_must = "/content/post_",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.by.gov.cn, "
      "the site that titles itself '广州市白云区人民政府门户网站'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/content/post_') are the record set." },
  { .id = "JO73_CN_HAIYANG", .name = "海阳市人民政府 (www.haiyang.gov.cn) — homepage notices",
    .name_ja = "海阳市人民政府",
    .category = "government", .portal = "https://www.haiyang.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.haiyang.gov.cn/",
    .base = "https://www.haiyang.gov.cn",
    .href_must = "/art/20",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.haiyang.gov.cn, "
      "the site that titles itself '海阳市人民政府'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/art/20') are the record set." },
  { .id = "JO73_CN_HUIDONG", .name = "惠东县人民政府门户网站 (www.huidong.gov.cn) — homepage notices",
    .name_ja = "惠东县人民政府门户网站",
    .category = "government", .portal = "https://www.huidong.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.huidong.gov.cn/",
    .base = "https://www.huidong.gov.cn",
    .href_must = "/content/post_",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.huidong.gov.cn, "
      "the site that titles itself '惠东县人民政府门户网站'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/content/post_') are the record set." },
  { .id = "JO73_CN_LI_XIAN", .name = "澧县人民政府 (www.li-xian.gov.cn) — homepage notices",
    .name_ja = "澧县人民政府",
    .category = "government", .portal = "https://www.li-xian.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.li-xian.gov.cn/",
    .base = "https://www.li-xian.gov.cn",
    .href_must = "/content_",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.li-xian.gov.cn, "
      "the site that titles itself '澧县人民政府'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/content_') are the record set." },
  { .id = "JO73_CN_NANCHONG", .name = "南充市人民政府 (www.nanchong.gov.cn) — homepage notices",
    .name_ja = "南充市人民政府",
    .category = "government", .portal = "https://www.nanchong.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.nanchong.gov.cn/",
    .base = "https://www.nanchong.gov.cn",
    .href_must = "/t20",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.nanchong.gov.cn, "
      "the site that titles itself '南充市人民政府'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/t20') are the record set." },
  { .id = "JO73_CN_WENGYUAN", .name = "翁源县人民政府网 (www.wengyuan.gov.cn) — homepage notices",
    .name_ja = "翁源县人民政府网",
    .category = "government", .portal = "https://www.wengyuan.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.wengyuan.gov.cn/",
    .base = "https://www.wengyuan.gov.cn",
    .href_must = "/content/post_",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.wengyuan.gov.cn, "
      "the site that titles itself '翁源县人民政府网'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/content/post_') are the record set." },
  { .id = "JO73_CN_WHJHQ", .name = "镜湖区人民政府 (www.whjhq.gov.cn) — homepage notices",
    .name_ja = "镜湖区人民政府",
    .category = "government", .portal = "https://www.whjhq.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://www.whjhq.gov.cn/",
    .base = "https://www.whjhq.gov.cn",
    .href_must = "/content/article/",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.whjhq.gov.cn, "
      "the site that titles itself '镜湖区人民政府'. Rejected by batch 68 from a "
      "cloud container (connection reset, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/content/article/') are the record set." },
  { .id = "JO73_CN_LISHI", .name = "离石区人民政府 (www.lishi.gov.cn) — homepage notices",
    .name_ja = "离石区人民政府",
    .category = "government", .portal = "http://www.lishi.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "http://www.lishi.gov.cn/",
    .base = "http://www.lishi.gov.cn",
    .href_must = "/t20",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of www.lishi.gov.cn, "
      "the site that titles itself '离石区人民政府'. Rejected by batch 68 from a "
      "cloud container (HTTP 503, two readings); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/t20') are the record set." },
  { .id = "JO73_CN_RSS_MOA", .name = "农业农村部人事司 (rss.moa.gov.cn) — homepage notices",
    .name_ja = "农业农村部人事司",
    .category = "government", .portal = "https://rss.moa.gov.cn/",
    .record_type = "government-notice",
    .tags = "\"china\",\"government\",\"cn\",\"notice\"",
    .mode = HP_HTML, .want = HP_ANY, .free_tier = 1,
    .url = "https://rss.moa.gov.cn/",
    .base = "https://rss.moa.gov.cn",
    .href_must = "/t20",
    .interval = 21600,
    .timeout_ms = 30000,
    .description = "Dated notice and news links on the homepage of rss.moa.gov.cn, "
      "the site that titles itself '农业农村部人事司'. Rejected by batch 47 from a "
      "cloud container (no connection, HTTP_000); answered HTTP 200 "
      "twice on 2026-12-06 from a second vantage point. The site declares "
      "no RSS feed, so the homepage's own article links (href containing "
      "'/t20') are the record set. Measured 2026-12-06: 32 records, 17 on rss.moa.gov.cn (civil-service hiring notices, executive pay disclosures, personnel work news) and 15 links into www.moa.gov.cn news that JO59_CN_MOA_8697C may also hold; restricting href_must to this host let in six section-index links as records, which is worse." },
};

HP_REGISTER_TABLE(HP3B73_CNGOV)
